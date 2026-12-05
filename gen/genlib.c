/* genlib.c - seeded random level generation for NanoTensor
 * Doom: Infinite, as a callable library. Pure C, no dependencies
 * beyond libc. Extracted from doom_gen.c (Dec 4, 2026) so the
 * game can generate the next level at run time with the exact
 * same stream discipline as the batch tool; the extraction is
 * mechanical and the batch tool's output is byte-identical
 * before and after (verified by regenerating the shipped batch).
 *
 * Every produced level is guaranteed by construction AND by
 * proof:
 *
 *   Construction (Phase D: three layout families, drawn per
 *   level from the level's stream; see GEN.md):
 *   - SPINE: the interior is split by one full wall spine
 *     (a complete row or column of '#' cells) whose single gap
 *     is the locked door D. The spine makes D provably the only
 *     passage between the start region and the exit region.
 *   - LOOP: a ring corridor around a central core (a carved
 *     chamber when the core is big enough, solid rock when it
 *     is not) gives two routes around the start region; the
 *     same spine and door still separate start from exit.
 *   - ROOMS: rectangular rooms stacked in a start zone and an
 *     exit zone, joined by corridors; the only crossing
 *     between the zones is the corridor through the door.
 *   In every family the key K is placed on the start side, the
 *   exit X behind the door, and any clutter walls are added
 *   one at a time and kept only if a flood fill proves the
 *   affected region is still fully connected afterwards, so
 *   clutter can never trap the start, the key, or the exit.
 *   The two doorstep cells beside the door are never walled,
 *   so the door always opens onto open floor on both sides.
 *   After the layout verifies, a secret nook may be carved
 *   into thick rock: a dead-end pocket whose every neighbour
 *   but the entrance is wall, so it can never become a passage
 *   or touch the door's guarantee.
 *
 *   Proof: before a level is returned, the finished grid must
 *   pass the doom_verify checks (structure counts, two-phase
 *   BFS: key reachable with doors closed, exit reachable with
 *   doors open) plus the stricter load-bearing rule (exit NOT
 *   reachable with doors closed). A level that fails any check
 *   is discarded; generation retries on the same PRNG stream a
 *   bounded number of times.
 *
 * Determinism: the PRNG is splitmix64 (pure uint64 arithmetic,
 * identical on every platform). Level index i of a batch is
 * seeded only from (seed, i), so one level's stream never
 * depends on another level's fate. No rand(), no time seeds.
 *
 * Palette: wall, door and enemy names are drawn by seed from
 * fixed tables whose every entry was verified against the
 * wadtool inventory of Freedoom 0.13.0 freedoom2.wad (963
 * textures, sprite A1 frames), and all wall/door picks are
 * 128 units tall, the height the prototype renderer treats
 * exactly. See GEN.md for the lists.
 *
 * Direction by JD. Lab implementation, Dec 4, 2026. */
#include "genlib.h"
#include <stdio.h>
#include <string.h>

/* ---------------- PRNG: splitmix64 ---------------- */

uint64_t gen_rng_next(gen_rng_t *r)
{
    uint64_t z = (r->s += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

uint32_t gen_rand_below(gen_rng_t *r, uint32_t n)
{
    uint64_t limit = UINT64_MAX - (UINT64_MAX % (uint64_t)n);
    uint64_t x;
    do { x = gen_rng_next(r); } while (x >= limit);
    return (uint32_t)(x % (uint64_t)n);
}

/* ---------------- palette tables (all proven in the WAD) ---- */

static const char *const WALL_TEX[] = {
    "STARTAN3", "COMPBLUE", "COMPSTA1", "COMPTILE",
    "TEKWALL1", "TEKWALL4", "TEKWALL5", "TEKWALL6",
    "BROWN1",   "BROWN96",  "CEMENT1",  "CEMENT5",
    "GRAY1",    "GRAY4",    "METAL",    "BRICK1",
    "BRICK5",   "STONE2",   "STONE3",   "MARBLE1",
    "MARBLE2",  "BSTONE1",  "ICKWALL1", "ICKWALL3",
    "WOOD1",    "WOOD3",    "WOOD5",    "ASHWALL2",
    "STARG1",   "SHAWN1",   "ZIMMER1",  "SKIN2"
};
static const char *const DOOR_TEX[] = {
    "BIGDOOR2", "BIGDOOR3", "BIGDOOR4",
    "SPCDOOR1", "SPCDOOR2", "SPCDOOR3", "SPCDOOR4",
    "ZDOORF1",  "ZDOORB1",  "ZELDOOR"
};
static const char *const ENEMY_SPR[] = {
    "TROO", "POSS", "SPOS", "SARG", "HEAD", "SKUL", "FATT",
    "CPOS", "PAIN", "CYBR", "BOSS", "BOS2", "SPID"
};
#define N_WALL  (sizeof WALL_TEX  / sizeof WALL_TEX[0])
#define N_DOOR  (sizeof DOOR_TEX  / sizeof DOOR_TEX[0])
#define N_ENEMY (sizeof ENEMY_SPR / sizeof ENEMY_SPR[0])

/* ---------------- grid helpers ----------------
 * Grids are char arrays of GEN_MAXDIM*GEN_MAXDIM, row major,
 * cell (x,y) at g[y*W+x]. W and H are always in [10, GEN_MAXDIM]. */

/* BFS from (sx,sy) over cells that are not '#', with 'D' treated
 * as blocked when door_open is 0. Fills vis (GEN_MAXCELLS bytes)
 * and returns the number of cells reached. Caller guarantees the
 * start cell itself is passable. */
static int bfs_reach(const char *g, int W, int H, int sx, int sy,
                     int door_open, unsigned char *vis)
{
    static const int DX[4] = {1, -1, 0, 0};
    static const int DY[4] = {0, 0, 1, -1};
    int qx[GEN_MAXCELLS], qy[GEN_MAXCELLS];
    int qh = 0, qt = 0, n = 0;
    memset(vis, 0, (size_t)(W * H));
    vis[sy * W + sx] = 1;
    qx[qt] = sx; qy[qt] = sy; qt++;
    while (qh < qt) {
        int x = qx[qh], y = qy[qh]; qh++; n++;
        int d;
        for (d = 0; d < 4; d++) {
            int nx = x + DX[d], ny = y + DY[d];
            char c;
            if (nx < 0 || ny < 0 || nx >= W || ny >= H) continue;
            if (vis[ny * W + nx]) continue;
            c = g[ny * W + nx];
            if (c == '#') continue;
            if (c == 'D' && !door_open) continue;
            vis[ny * W + nx] = 1;
            qx[qt] = nx; qy[qt] = ny; qt++;
        }
    }
    return n;
}

static int cell_reachable(const char *g, int W, int H,
                          int sx, int sy, int tx, int ty, int door_open)
{
    unsigned char vis[GEN_MAXCELLS];
    bfs_reach(g, W, H, sx, sy, door_open, vis);
    return vis[ty * W + tx] != 0;
}

/* Is every open (non-'#') cell in columns [x0,x1] reachable from
 * the region's first open cell? The spine column is outside both
 * regions, so doors never enter this check. */
static int region_connected(const char *g, int W, int H, int x0, int x1)
{
    unsigned char vis[GEN_MAXCELLS];
    int open = 0, ax = -1, ay = -1, x, y;
    for (y = 0; y < H; y++)
        for (x = x0; x <= x1; x++)
            if (g[y * W + x] != '#') {
                open++;
                if (ax < 0) { ax = x; ay = y; }
            }
    if (open == 0) return 0;
    bfs_reach(g, W, H, ax, ay, 1, vis);
    /* BFS roams the whole grid (it may cross the door into the
     * other region), but crossing back is only possible through
     * the same door cell, so the set of THIS region's cells it
     * can visit is exactly this region's connected component of
     * the anchor. Count only in-region visited cells. */
    {
        int in_region = 0;
        for (y = 0; y < H; y++)
            for (x = x0; x <= x1; x++)
                if (vis[y * W + x]) in_region++;
        return in_region == open;
    }
}

/* ---------------- verifier (mirrors doom_verify.c) ---------- */

int gen_verify_grid(const char *g, int W, int H, int strict)
{
    int ns = 0, nx = 0, nk = 0, nd = 0;
    int sx = -1, sy = -1, ex = -1, ey = -1, x, y;
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++) {
            char c = g[y * W + x];
            if (c == 'S') { ns++; sx = x; sy = y; }
            else if (c == 'X') { nx++; ex = x; ey = y; }
            else if (c == 'K') nk++;
            else if (c == 'D') nd++;
        }
    if (ns == 0) return GEN_V_NO_START;
    if (ns > 1)  return GEN_V_MULTI_START;
    if (nx == 0) return GEN_V_NO_EXIT;
    if (nx > 1)  return GEN_V_MULTI_EXIT;
    if (nk == 0) return GEN_V_NO_KEY;
    if (nd == 0) return GEN_V_NO_DOOR;

    /* phase 1, doors locked: some key must be reachable */
    {
        int key_ok = 0;
        for (y = 0; y < H && !key_ok; y++)
            for (x = 0; x < W; x++)
                if (g[y * W + x] == 'K' &&
                    cell_reachable(g, W, H, sx, sy, x, y, 0))
                    key_ok = 1;
        if (!key_ok) return GEN_V_KEY_LOCKED_AWAY;
    }
    /* phase 2, doors open: exit must be reachable */
    if (!cell_reachable(g, W, H, sx, sy, ex, ey, 1))
        return GEN_V_EXIT_UNREACHABLE;
    /* generator-strict: the door must be load-bearing */
    if (strict && cell_reachable(g, W, H, sx, sy, ex, ey, 0))
        return GEN_V_DOOR_NOT_LOADBEARING;
    return GEN_V_OK;
}

const char *gen_verify_name(int v)
{
    switch (v) {
    case GEN_V_OK:                  return "PASS";
    case GEN_V_NO_START:            return "NO_START";
    case GEN_V_MULTI_START:         return "MULTI_START";
    case GEN_V_NO_EXIT:             return "NO_EXIT";
    case GEN_V_MULTI_EXIT:          return "MULTI_EXIT";
    case GEN_V_NO_KEY:              return "NO_KEY";
    case GEN_V_NO_DOOR:             return "NO_DOOR";
    case GEN_V_KEY_LOCKED_AWAY:     return "KEY_LOCKED_AWAY";
    case GEN_V_EXIT_UNREACHABLE:    return "EXIT_UNREACHABLE";
    case GEN_V_DOOR_NOT_LOADBEARING: return "DOOR_NOT_LOADBEARING";
    default:                        return "UNKNOWN";
    }
}

const char *gen_family_name(int f)
{
    switch (f) {
    case GEN_FAM_SPINE: return "SPINE";
    case GEN_FAM_LOOP:  return "LOOP";
    case GEN_FAM_ROOMS: return "ROOMS";
    default:            return "UNKNOWN";
    }
}

/* ---------------- generation ---------------- */

typedef struct {
    const char *wall;
    const char *door;
    const char *enemy;
} palette_t;

/* Add up to `target` clutter walls inside columns [x0,x1],
 * keeping only walls that leave the region fully connected.
 * The cell (keepx,keepy) is never walled: the caller passes the
 * region's doorstep cell, which must stay open or the door
 * would open into a wall. Pass keepx < 0 to protect nothing. */
static void clutter(gen_rng_t *r, char *g, int W, int H,
                    int x0, int x1, int target, int keepx, int keepy)
{
    int placed = 0, attempts = 0, max_attempts = target * 6 + 12;
    while (placed < target && attempts < max_attempts) {
        int x, y;
        attempts++;
        x = x0 + (int)gen_rand_below(r, (uint32_t)(x1 - x0 + 1));
        y = 1 + (int)gen_rand_below(r, (uint32_t)(H - 2));
        if (g[y * W + x] != '.') continue;
        if (x == keepx && y == keepy) continue;
        g[y * W + x] = '#';
        if (region_connected(g, W, H, x0, x1)) placed++;
        else g[y * W + x] = '.';
    }
}

static void shuffle(int *a, int n, gen_rng_t *r)
{
    int i;
    for (i = n - 1; i > 0; i--) {
        int j = (int)gen_rand_below(r, (uint32_t)(i + 1));
        int t = a[i]; a[i] = a[j]; a[j] = t;
    }
}

/* Difficulty scaling of dealt counts (see genlib.h). The
   defaults are 1.0 and the helper returns its input untouched
   at 1.0, so the unscaled generator is byte-identical. */
static double g_density_scale = 1.0;
static double g_pickup_scale = 1.0;

void gen_set_scales(double density_scale, double pickup_scale)
{
    g_density_scale = density_scale;
    g_pickup_scale = pickup_scale;
}

static int scale_count(int n, double s)
{
    int v;
    if (s == 1.0 || n <= 0) return n;
    v = (int)(n * s + 0.5);
    return v < 0 ? 0 : v;
}

/* Quality gate for the carved families (LOOP, ROOMS): with
 * doors open, EVERY open (non-'#') cell of the grid must be
 * reachable from (sx,sy). The strict verifier only requires
 * the key and the exit to be reachable; this stronger rule
 * keeps pickups, enemies and secret nooks out of sealed
 * pockets the construction did not intend. The SPINE family
 * does not need it (its per-region clutter rule already
 * proves the same property region by region) and does not
 * call it, so the spine path is untouched. */
static int all_open_connected(const char *g, int W, int H, int sx, int sy)
{
    unsigned char vis[GEN_MAXCELLS];
    int open = 0, seen = 0, i;
    for (i = 0; i < W * H; i++) if (g[i] != '#') open++;
    bfs_reach(g, W, H, sx, sy, 1, vis);
    for (i = 0; i < W * H; i++) if (vis[i]) seen++;
    return seen == open;
}

/* Deal the standard dressing onto a shuffled list of leftover
 * floor cells: enemies, health, then the Phase C combat
 * pickups (ammo modest, armor rare), with the same count
 * formulas the SPINE family has always used. Cells are dealt
 * in list order; the caller shuffles. Returns nothing; cells
 * beyond the dealt counts stay '.'. */
static void deal_dressing(gen_rng_t *r, char *g, const int *rest,
                          int nR, int W, int H)
{
    int ne, nh, na, nr, i;
    ne = 2 + (int)gen_rand_below(r, 4);                 /* 2..5 enemies */
    if (W * H >= 200) ne += (int)gen_rand_below(r, 3);  /* up to 7, big grids */
    nh = 1 + (int)gen_rand_below(r, 3);                 /* 1..3 health */
    ne = scale_count(ne, g_density_scale);   /* difficulty: density */
    nh = scale_count(nh, g_pickup_scale);    /* difficulty: pickups */
    if (ne > nR) ne = nR;
    if (nh > nR - ne) nh = nR - ne;
    for (i = 0; i < ne; i++) g[rest[i]] = 'E';
    for (i = 0; i < nh; i++) g[rest[ne + i]] = 'H';
    na = 1 + (int)gen_rand_below(r, 2);                 /* 1..2 ammo */
    nr = gen_rand_below(r, 4) == 0 ? 1 : 0;             /* armor: 1 in 4 */
    na = scale_count(na, g_pickup_scale);
    nr = scale_count(nr, g_pickup_scale);
    if (na > nR - ne - nh) na = nR - ne - nh;
    if (nr > nR - ne - nh - na) nr = nR - ne - nh - na;
    for (i = 0; i < na; i++) g[rest[ne + nh + i]] = 'A';
    for (i = 0; i < nr; i++) g[rest[ne + nh + na + i]] = 'R';
}

/* One generation attempt in canonical orientation (vertical
 * spine). Fills g (W*H) and returns gen_verify_grid's strict
 * verdict on the result. The palette and size are chosen by
 * the caller; this function consumes stream only for layout. */
static int gen_attempt(gen_rng_t *r, char *g, int W, int H)
{
    int x, y, i;
    int sx, dy;                 /* spine column, door row */
    int ax0, ax1, bx0, bx1;     /* region A / B column ranges */
    int cellsA[GEN_MAXCELLS], cellsB[GEN_MAXCELLS], rest[GEN_MAXCELLS];
    int nA = 0, nB = 0, nR = 0;
    int targetA, targetB, ne, nh, na, nr;

    for (i = 0; i < W * H; i++) g[i] = '#';
    for (y = 1; y < H - 1; y++)
        for (x = 1; x < W - 1; x++)
            g[y * W + x] = '.';

    /* the spine: a full wall column; both regions at least two
     * columns wide, so sx in [3, W-4] */
    sx = 3 + (int)gen_rand_below(r, (uint32_t)(W - 6));
    for (y = 1; y < H - 1; y++) g[y * W + sx] = '#';
    dy = 1 + (int)gen_rand_below(r, (uint32_t)(H - 2));
    g[dy * W + sx] = 'D';

    ax0 = 1; ax1 = sx - 1;
    bx0 = sx + 1; bx1 = W - 2;

    /* clutter, connectivity preserving, per region; the two
     * doorstep cells (sx-1,dy) and (sx+1,dy) are protected, so
     * the door always opens onto open floor on both sides */
    targetA = (ax1 - ax0 + 1) * (H - 2) *
              (8 + (int)gen_rand_below(r, 9)) / 100;   /* 8..16 percent */
    targetB = (bx1 - bx0 + 1) * (H - 2) *
              (8 + (int)gen_rand_below(r, 9)) / 100;
    clutter(r, g, W, H, ax0, ax1, targetA, sx - 1, dy);
    clutter(r, g, W, H, bx0, bx1, targetB, sx + 1, dy);

    /* collect open floor per region */
    for (y = 1; y < H - 1; y++) {
        for (x = ax0; x <= ax1; x++)
            if (g[y * W + x] == '.') cellsA[nA++] = y * W + x;
        for (x = bx0; x <= bx1; x++)
            if (g[y * W + x] == '.') cellsB[nB++] = y * W + x;
    }
    if (nA < 2 || nB < 1) return GEN_V_NO_KEY; /* cannot happen; gate anyway */

    shuffle(cellsA, nA, r);
    shuffle(cellsB, nB, r);
    g[cellsA[0]] = 'S';
    g[cellsA[1]] = 'K';
    g[cellsB[0]] = 'X';
    for (i = 2; i < nA; i++) rest[nR++] = cellsA[i];
    for (i = 1; i < nB; i++) rest[nR++] = cellsB[i];
    shuffle(rest, nR, r);

    ne = 2 + (int)gen_rand_below(r, 4);                 /* 2..5 enemies */
    if (W * H >= 200) ne += (int)gen_rand_below(r, 3);  /* up to 7, big grids */
    nh = 1 + (int)gen_rand_below(r, 3);                 /* 1..3 health */
    ne = scale_count(ne, g_density_scale);   /* difficulty: density */
    nh = scale_count(nh, g_pickup_scale);    /* difficulty: pickups */
    if (ne > nR) ne = nR;
    if (nh > nR - ne) nh = nR - ne;
    for (i = 0; i < ne; i++) g[rest[i]] = 'E';
    for (i = 0; i < nh; i++) g[rest[ne + i]] = 'H';

    /* Phase C dressings, drawn after E and H so the placement
     * of everything above is untouched: ammo is modest (one or
     * two boxes), armor is rare (one level in four gets a
     * single suit). Both land on leftover open floor and count
     * as floor for every verifier, so the construction
     * guarantee is unaffected. */
    na = 1 + (int)gen_rand_below(r, 2);                 /* 1..2 ammo */
    nr = gen_rand_below(r, 4) == 0 ? 1 : 0;             /* armor: 1 in 4 */
    na = scale_count(na, g_pickup_scale);
    nr = scale_count(nr, g_pickup_scale);
    if (na > nR - ne - nh) na = nR - ne - nh;
    if (nr > nR - ne - nh - na) nr = nR - ne - nh - na;
    for (i = 0; i < na; i++) g[rest[ne + nh + i]] = 'A';
    for (i = 0; i < nr; i++) g[rest[ne + nh + na + i]] = 'R';

    return gen_verify_grid(g, W, H, 1);
}

/* ---------------- LOOP family ----------------
 * Canonical orientation (vertical spine), like the spine
 * family. The start region is not open floor but a ring: the
 * corridor rectangle (x0..x1, y0..y1) wrapped around a solid
 * core, so the player can circle the core clockwise or
 * counter-clockwise (two routes to anything on the ring).
 * When the core is at least 3x3 it is hollowed into a chamber
 * with a single doorway onto the ring, and the chamber gets
 * its own guard. The spine still separates start from exit
 * and the door is still its only gap, so the key-and-door
 * dependency is exactly the spine family's; the ring lives
 * entirely on the start side and cannot bypass it. */
static int gen_attempt_loop(gen_rng_t *r, char *g, int W, int H)
{
    int x, y, i;
    int sx, dy;                 /* spine column, door row */
    int x0, x1, y0, y1;         /* ring corridor rectangle */
    int ring[GEN_MAXCELLS], rest[GEN_MAXCELLS], cellsB[GEN_MAXCELLS];
    int nRing = 0, nR = 0, nB = 0;
    int chamber = 0, chx0, chx1, chy0, chy1;

    for (i = 0; i < W * H; i++) g[i] = '#';

    /* the spine column; the start side needs room for the
     * ring (corridor, core, corridor), so sx >= 6 */
    if (W < 10) return GEN_V_NO_KEY; /* cannot happen; gate anyway */
    sx = 6 + (int)gen_rand_below(r, (uint32_t)(W - 9));
    x0 = 2; x1 = sx - 2;
    y0 = 2; y1 = H - 3;
    dy = (y0 + 1) + (int)gen_rand_below(r, (uint32_t)(y1 - y0 - 1));
    g[dy * W + sx] = 'D';

    /* carve the ring corridor: the border of the rectangle */
    for (x = x0; x <= x1; x++) {
        g[y0 * W + x] = '.';
        g[y1 * W + x] = '.';
    }
    for (y = y0; y <= y1; y++) {
        g[y * W + x0] = '.';
        g[y * W + x1] = '.';
    }
    /* the start-side doorstep, opening off the ring's east
     * corridor column */
    g[dy * W + (sx - 1)] = '.';

    /* the central chamber, when the core is big enough */
    chx0 = x0 + 2; chx1 = x1 - 2;
    chy0 = y0 + 2; chy1 = y1 - 2;
    if (chx1 - chx0 + 1 >= 1 && chy1 - chy0 + 1 >= 1 &&
        (x1 - x0 + 1) - 2 >= 3 && (y1 - y0 + 1) - 2 >= 3) {
        int side, pos;
        chamber = 1;
        for (y = chy0; y <= chy1; y++)
            for (x = chx0; x <= chx1; x++)
                g[y * W + x] = '.';
        /* one doorway through the core's wall band, opening
         * onto the ring corridor */
        side = (int)gen_rand_below(r, 4);
        if (side == 0 || side == 1) {           /* north / south */
            pos = chx0 + (int)gen_rand_below(r, (uint32_t)(chx1 - chx0 + 1));
            g[(side == 0 ? (y0 + 1) : (y1 - 1)) * W + pos] = '.';
        } else {                                /* west / east */
            pos = chy0 + (int)gen_rand_below(r, (uint32_t)(chy1 - chy0 + 1));
            g[pos * W + (side == 2 ? (x0 + 1) : (x1 - 1))] = '.';
        }
    }

    /* the exit region: open floor with connectivity-preserving
     * clutter, exactly as the spine family treats its regions */
    for (y = 1; y < H - 1; y++)
        for (x = sx + 1; x <= W - 2; x++)
            g[y * W + x] = '.';
    {
        int targetB = (W - 2 - sx) * (H - 2) *
                      (8 + (int)gen_rand_below(r, 9)) / 100;
        clutter(r, g, W, H, sx + 1, W - 2, targetB, sx + 1, dy);
    }

    /* placement: S and K on the ring (the two routes around
     * the core both lead to the key), X in the exit region */
    for (y = 1; y < H - 1; y++)
        for (x = 1; x < W - 1; x++) {
            char c = g[y * W + x];
            if (c != '.') continue;
            if (x > sx)
                cellsB[nB++] = y * W + x;
            else if (y >= y0 && y <= y1 && x >= x0 && x <= x1 &&
                     (x == x0 || x == x1 || y == y0 || y == y1))
                ring[nRing++] = y * W + x;
            else
                rest[nR++] = y * W + x;
        }
    if (nRing < 2 || nB < 1) return GEN_V_NO_KEY; /* gate anyway */
    shuffle(ring, nRing, r);
    g[ring[0]] = 'S';
    g[ring[1]] = 'K';
    shuffle(cellsB, nB, r);
    g[cellsB[0]] = 'X';
    /* the ring's and the exit region's leftover cells join
     * the dressing pool */
    for (i = 2; i < nRing; i++) rest[nR++] = ring[i];
    for (i = 1; i < nB; i++) rest[nR++] = cellsB[i];
    shuffle(rest, nR, r);
    {
        /* the chamber's guard: one enemy inside, when the
         * chamber was carved and still holds plain floor */
        if (chamber) {
            int cells[GEN_MAXCELLS], nc = 0;
            for (y = chy0; y <= chy1; y++)
                for (x = chx0; x <= chx1; x++)
                    if (g[y * W + x] == '.') cells[nc++] = y * W + x;
            if (nc > 0) {
                int pick = cells[gen_rand_below(r, (uint32_t)nc)];
                int w = 0;
                g[pick] = 'E';
                for (i = 0; i < nR; i++)
                    if (rest[i] != pick) rest[w++] = rest[i];
                nR = w;
            }
        }
        deal_dressing(r, g, rest, nR, W, H);
    }

    if (gen_verify_grid(g, W, H, 1) != GEN_V_OK)
        return GEN_V_EXIT_UNREACHABLE; /* construction missed; retry */
    {
        int sidx = -1;
        for (i = 0; i < W * H; i++) if (g[i] == 'S') sidx = i;
        if (sidx < 0 || !all_open_connected(g, W, H, sidx % W, sidx / W))
            return GEN_V_EXIT_UNREACHABLE;
    }
    return GEN_V_OK;
}

/* ---------------- ROOMS family ----------------
 * Canonical orientation (vertical spine). Each side of the
 * spine is stacked with rectangular rooms (heights >= 2)
 * separated by wall bands (>= 1 row); a corridor column joins
 * each side's rooms through its bands. Rooms are carved, not
 * opened: the grid starts solid and only room floors,
 * corridors and the door path are cut, so no accidental
 * connection can exist. The door path crosses the spine only
 * at the door cell: a stub on the start side at the door row,
 * and on the exit side a link along the doorstep column to
 * the exit room. S in the first start room, K in the last
 * start room (the side room at the end of the corridor), X
 * in the last exit room (the far room). */

typedef struct { int x0, x1, y0, y1; } rect_t;

/* Stack k rooms over rows [1, H-2] of one zone: fills the
 * rooms' row ranges, drawing heights and band thicknesses
 * from the stream. Returns 0 when the rows cannot fit k
 * rooms (needs H - 2 >= 3k - 1 + slack). */
static int stack_rooms(gen_rng_t *r, int H, int k, rect_t *rooms)
{
    int ih = H - 2, extra, i, y;
    int heights[3], bands[2];
    if (k < 1 || k > 3) return -1;
    extra = ih - (3 * k - 1);
    if (extra < 0) return -1;
    for (i = 0; i < k; i++) heights[i] = 2;
    for (i = 0; i < k - 1; i++) bands[i] = 1;
    while (extra > 0) {
        int pick = (int)gen_rand_below(r, (uint32_t)(2 * k - 1));
        if (pick < k) heights[pick]++;
        else bands[pick - k]++;
        extra--;
    }
    y = 1;
    for (i = 0; i < k; i++) {
        rooms[i].y0 = y;
        rooms[i].y1 = y + heights[i] - 1;
        y += heights[i];
        if (i < k - 1) y += bands[i];
    }
    return 0;
}

/* Draw a room's column range inside zone [zx0, zx1] so that
 * it contains the corridor column cx and is at least two
 * columns wide. */
static void room_cols(gen_rng_t *r, int zx0, int zx1, int cx, rect_t *rm)
{
    int lo = zx0 + (int)gen_rand_below(r, (uint32_t)(cx - zx0 + 1));
    int hi = cx + (int)gen_rand_below(r, (uint32_t)(zx1 - cx + 1));
    if (hi - lo + 1 < 2) {
        if (lo > zx0) lo--;
        else hi++;
    }
    rm->x0 = lo;
    rm->x1 = hi;
}

static int gen_attempt_rooms(gen_rng_t *r, char *g, int W, int H)
{
    int x, y, i;
    int sx, dy;
    int kw, ke;                 /* room counts per zone */
    rect_t wr[3], er[2];
    int cxA, cxB;
    int rest[GEN_MAXCELLS], nR = 0;
    int six, kix, xix;          /* S, K, X cell indices */

    if (W < 10) return GEN_V_NO_KEY; /* cannot happen; gate anyway */
    for (i = 0; i < W * H; i++) g[i] = '#';

    sx = 4 + (int)gen_rand_below(r, (uint32_t)(W - 8));

    /* room counts: the start zone gets a side room always,
     * a third room when the grid is tall; the exit zone gets
     * a second room half the time */
    kw = (H >= 12 && gen_rand_below(r, 2) == 0) ? 3 : 2;
    ke = gen_rand_below(r, 2) == 0 ? 2 : 1;
    if (stack_rooms(r, H, kw, wr) != 0) return GEN_V_NO_KEY;
    if (stack_rooms(r, H, ke, er) != 0) return GEN_V_NO_KEY;

    /* corridor columns, then room column ranges containing
     * them */
    cxA = 1 + (int)gen_rand_below(r, (uint32_t)(sx - 1));
    cxB = (sx + 1) + (int)gen_rand_below(r, (uint32_t)(W - 2 - sx));
    for (i = 0; i < kw; i++) room_cols(r, 1, sx - 1, cxA, &wr[i]);
    for (i = 0; i < ke; i++) room_cols(r, sx + 1, W - 2, cxB, &er[i]);

    /* the door row: inside the first start room's rows, so
     * the start side of the door path is short */
    dy = wr[0].y0 + (int)gen_rand_below(r, (uint32_t)(wr[0].y1 - wr[0].y0 + 1));
    g[dy * W + sx] = 'D';

    /* carve the rooms */
    for (i = 0; i < kw; i++)
        for (y = wr[i].y0; y <= wr[i].y1; y++)
            for (x = wr[i].x0; x <= wr[i].x1; x++)
                g[y * W + x] = '.';
    for (i = 0; i < ke; i++)
        for (y = er[i].y0; y <= er[i].y1; y++)
            for (x = er[i].x0; x <= er[i].x1; x++)
                g[y * W + x] = '.';

    /* pillars: at most one per room, never on the door row;
     * the connectivity gate below judges the result */
    {
        const rect_t *all[5];
        int na = 0;
        for (i = 0; i < kw; i++) all[na++] = &wr[i];
        for (i = 0; i < ke; i++) all[na++] = &er[i];
        for (i = 0; i < na; i++) {
            const rect_t *rm = all[i];
            int rw = rm->x1 - rm->x0 + 1, rh = rm->y1 - rm->y0 + 1;
            int cells[GEN_MAXCELLS], nc = 0;
            if (rw < 3 || rh < 3) continue;
            if (gen_rand_below(r, 2) != 0) continue;
            for (y = rm->y0; y <= rm->y1; y++)
                for (x = rm->x0; x <= rm->x1; x++)
                    if (y != dy && g[y * W + x] == '.')
                        cells[nc++] = y * W + x;
            if (nc > 0)
                g[cells[gen_rand_below(r, (uint32_t)nc)]] = '#';
        }
    }

    /* carve the corridors through the wall bands */
    for (i = 0; i + 1 < kw; i++)
        for (y = wr[i].y1 + 1; y < wr[i + 1].y0; y++)
            g[y * W + cxA] = '.';
    for (i = 0; i + 1 < ke; i++)
        for (y = er[i].y1 + 1; y < er[i + 1].y0; y++)
            g[y * W + cxB] = '.';

    /* the door path: start-side stub at the door row, from
     * the first start room's east edge to the doorstep; then
     * the exit-side link down (or up) the doorstep column to
     * the far room's rows, and a stub into that room */
    for (x = wr[0].x1; x <= sx - 1; x++) g[dy * W + x] = '.';
    {
        const rect_t *xr = &er[ke - 1];
        int ylo = dy < xr->y0 ? dy : xr->y0;
        int yhi = dy > xr->y1 ? dy : xr->y1;
        int linkrow;
        for (y = ylo; y <= yhi; y++) g[y * W + (sx + 1)] = '.';
        linkrow = dy < xr->y0 ? xr->y0 : (dy > xr->y1 ? xr->y1 : dy);
        for (x = sx + 1; x <= xr->x0; x++) g[linkrow * W + x] = '.';
    }

    /* placement: S in the first start room, K in the last
     * start room (the side room), X in the far exit room */
    {
        int cells[GEN_MAXCELLS], nc;
        nc = 0;
        for (y = wr[0].y0; y <= wr[0].y1; y++)
            for (x = wr[0].x0; x <= wr[0].x1; x++)
                if (g[y * W + x] == '.') cells[nc++] = y * W + x;
        if (nc < 1) return GEN_V_NO_KEY;
        six = cells[gen_rand_below(r, (uint32_t)nc)];
        nc = 0;
        for (y = wr[kw - 1].y0; y <= wr[kw - 1].y1; y++)
            for (x = wr[kw - 1].x0; x <= wr[kw - 1].x1; x++)
                if (g[y * W + x] == '.') cells[nc++] = y * W + x;
        if (nc < 1) return GEN_V_NO_KEY;
        kix = cells[gen_rand_below(r, (uint32_t)nc)];
        nc = 0;
        for (y = er[ke - 1].y0; y <= er[ke - 1].y1; y++)
            for (x = er[ke - 1].x0; x <= er[ke - 1].x1; x++)
                if (g[y * W + x] == '.') cells[nc++] = y * W + x;
        if (nc < 1) return GEN_V_NO_KEY;
        xix = cells[gen_rand_below(r, (uint32_t)nc)];
    }
    g[six] = 'S';
    g[kix] = 'K';
    g[xix] = 'X';

    /* dressing over every other open floor cell */
    for (i = 0; i < W * H; i++)
        if (g[i] == '.') rest[nR++] = i;
    shuffle(rest, nR, r);
    deal_dressing(r, g, rest, nR, W, H);

    if (gen_verify_grid(g, W, H, 1) != GEN_V_OK)
        return GEN_V_EXIT_UNREACHABLE; /* construction missed; retry */
    if (!all_open_connected(g, W, H, six % W, six / W))
        return GEN_V_EXIT_UNREACHABLE;
    return GEN_V_OK;
}

/* ---------------- secrets (all families) ----------------
 * With a stream-drawn chance (three levels in five), attach
 * one secret nook: a dead-end pocket of one to three cells
 * carved into solid rock off some floor cell, holding one
 * bonus pickup (health usually, ammo often, armor rarely).
 * A nook cell is carved only when every orthogonal neighbour
 * except the way in is '#', which proves the pocket cannot
 * connect two floor areas, cannot pierce the spine (the far
 * side of the spine is floor, never '#'), and cannot touch
 * the door. Carving only ever adds floor, so no reachability
 * the layout proved can be lost; gen_produce still re-runs
 * the strict gate on the final grid and falls back to the
 * un-secreted grid if the gate ever objected. Nook floor
 * cells are written '*'; the pickup sits on the deepest cell
 * under its usual letter. Returns the number of nooks (0/1). */
static int add_secrets(gen_rng_t *r, char *g, int W, int H)
{
    static const int DX[4] = {1, -1, 0, 0};
    static const int DY[4] = {0, 0, 1, -1};
    int cand[GEN_MAXCELLS * 4], ncand = 0;
    int x, y, d, i;

    if (gen_rand_below(r, 5) >= 3) return 0;    /* 3 in 5 try */

    /* collect every (entrance, direction) whose first rock
     * cell is a provable dead end */
    for (y = 1; y < H - 1; y++)
        for (x = 1; x < W - 1; x++) {
            char c = g[y * W + x];
            if (c == '#' || c == 'D') continue;
            for (d = 0; d < 4; d++) {
                int nx = x + DX[d], ny = y + DY[d];
                int ok = 1, e;
                if (nx < 1 || ny < 1 || nx > W - 2 || ny > H - 2)
                    continue;
                if (g[ny * W + nx] != '#') continue;
                for (e = 0; e < 4; e++) {
                    int mx = nx + DX[e], my = ny + DY[e];
                    if (mx == x && my == y) continue;
                    if (g[my * W + mx] != '#') { ok = 0; break; }
                }
                if (ok) cand[ncand++] = (y * W + x) * 4 + d;
            }
        }
    if (ncand == 0) return 0;

    /* try candidates in shuffled order until one carves */
    {
        int order[GEN_MAXCELLS * 4];
        for (i = 0; i < ncand; i++) order[i] = cand[i];
        /* Fisher-Yates by hand: shuffle() works on plain cell
         * lists; the candidate list can exceed GEN_MAXCELLS,
         * so shuffle the encoded list directly */
        for (i = ncand - 1; i > 0; i--) {
            int jj = (int)gen_rand_below(r, (uint32_t)(i + 1));
            int t = order[i]; order[i] = order[jj]; order[jj] = t;
        }
        for (i = 0; i < ncand; i++) {
            int cell = order[i] / 4, dd = order[i] % 4;
            int cx = cell % W + DX[dd], cy = cell / W + DY[dd];
            int depth = 0, roll;
            /* the first cell was proven above, but later
             * candidates were collected before any carving;
             * carving only turns '#' into '*', and a previous
             * failed attempt in this loop changed nothing, so
             * the proof still holds for every candidate */
            while (depth < 3) {
                int ok = 1, e;
                if (depth > 0) {
                    if (cx < 1 || cy < 1 || cx > W - 2 || cy > H - 2)
                        break;
                    if (g[cy * W + cx] != '#') break;
                    for (e = 0; e < 4; e++) {
                        int mx = cx + DX[e], my = cy + DY[e];
                        if (mx == cx - DX[dd] && my == cy - DY[dd])
                            continue;
                        if (g[my * W + mx] != '#' &&
                            g[my * W + mx] != '*') { ok = 0; break; }
                    }
                    if (!ok) break;
                }
                g[cy * W + cx] = '*';
                depth++;
                cx += DX[dd];
                cy += DY[dd];
            }
            if (depth == 0) continue;
            /* the bonus pickup on the deepest carved cell */
            cx -= DX[dd];
            cy -= DY[dd];
            roll = (int)gen_rand_below(r, 100);
            g[cy * W + cx] = roll < 50 ? 'H' : (roll < 85 ? 'A' : 'R');
            return 1;
        }
    }
    return 0;
}

static void transpose(char *g, int W, int H)
{
    char t[GEN_MAXCELLS];
    int x, y;
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++)
            t[x * H + y] = g[y * W + x];
    memcpy(g, t, (size_t)(W * H));
}

/* ---------------- output ---------------- */

/* Render header + grid into buf; returns length or -1. */
static int render_level(char *buf, size_t bufsz, const palette_t *pal,
                        const char *g, int W, int H)
{
    int n = snprintf(buf, bufsz, "@wall %s\n@door %s\n@enemy %s\n",
                     pal->wall, pal->door, pal->enemy);
    int y;
    if (n < 0 || (size_t)n >= bufsz) return -1;
    for (y = 0; y < H; y++) {
        if ((size_t)n + (size_t)W + 1 >= bufsz) return -1;
        memcpy(buf + n, g + (size_t)y * W, (size_t)W);
        n += W;
        buf[n++] = '\n';
    }
    buf[n] = 0;
    return n;
}

/* ---------------- the producer ---------------- */

int gen_produce(uint64_t seed, int index, int fw, int fh,
                int max_tries, gen_level_t *out)
{
    gen_rng_t lr;
    palette_t pal;
    char g[GEN_MAXCELLS];
    int W, H, attempts = 0, verdict = GEN_V_OK, horiz;
    int family, secrets = 0;
    int fixed_size = fw > 0 && fh > 0;

    memset(out, 0, sizeof(*out));
    if (max_tries < 1) max_tries = GEN_DEF_TRIES;

    /* per-level stream: depends only on (seed, index). This is
     * the doom_gen batch tool's discipline, verbatim. */
    lr.s = seed + 0x9E3779B97F4A7C15ULL * (uint64_t)(index + 1);
    (void)gen_rng_next(&lr); /* splitmix warm-up: decorrelate */

    if (fixed_size) { W = fw; H = fh; }
    else {
        W = 10 + (int)gen_rand_below(&lr, 7);
        H = 10 + (int)gen_rand_below(&lr, 7);
    }
    pal.wall  = WALL_TEX[gen_rand_below(&lr, (uint32_t)N_WALL)];
    pal.door  = DOOR_TEX[gen_rand_below(&lr, (uint32_t)N_DOOR)];
    pal.enemy = ENEMY_SPR[gen_rand_below(&lr, (uint32_t)N_ENEMY)];
    horiz = (int)gen_rand_below(&lr, 2);
    /* Phase D: the layout family joins the per-level draws.
     * This draw changes the stream for every level, so Phase D
     * batches differ from Phase C batches at the same seeds;
     * within this build the mapping (seed, index) -> level is
     * exact, as always. */
    family = (int)gen_rand_below(&lr, GEN_NFAM);

    do {
        char cg[GEN_MAXCELLS];
        int cw = W, ch = H;
        attempts++;
        if (family == GEN_FAM_LOOP)
            verdict = gen_attempt_loop(&lr, cg, cw, ch);
        else if (family == GEN_FAM_ROOMS)
            verdict = gen_attempt_rooms(&lr, cg, cw, ch);
        else
            verdict = gen_attempt(&lr, cg, cw, ch);
        if (verdict == GEN_V_OK) {
            if (horiz) { transpose(cg, cw, ch); cw = H; ch = W; }
            memcpy(g, cg, (size_t)(cw * ch));
            W = cw; H = ch;
        }
    } while (verdict != GEN_V_OK && attempts < max_tries);

    out->attempts = attempts;
    out->family = family;
    if (verdict != GEN_V_OK) return verdict;

    /* Secrets ride on the finished, verified layout. The
     * carve is proof-shaped (dead-end pockets only), and the
     * strict gate re-runs on the final grid regardless; if it
     * ever objected, the un-secreted grid stands. */
    {
        char sg[GEN_MAXCELLS];
        memcpy(sg, g, (size_t)(W * H));
        secrets = add_secrets(&lr, sg, W, H);
        if (secrets > 0) {
            int sidx = -1, i;
            for (i = 0; i < W * H; i++) if (sg[i] == 'S') sidx = i;
            if (sidx >= 0 &&
                gen_verify_grid(sg, W, H, 1) == GEN_V_OK &&
                all_open_connected(sg, W, H, sidx % W, sidx / W))
                memcpy(g, sg, (size_t)(W * H));
            else
                secrets = 0;
        }
    }
    out->secrets = secrets;

    out->len = render_level(out->text, sizeof out->text, &pal, g, W, H);
    if (out->len < 0) return -1;
    out->w = W;
    out->h = H;
    snprintf(out->wall, sizeof out->wall, "%s", pal.wall);
    snprintf(out->door, sizeof out->door, "%s", pal.door);
    snprintf(out->enemy, sizeof out->enemy, "%s", pal.enemy);
    return GEN_V_OK;
}
