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
 *   Construction: the interior is split by one full wall spine
 *   (a complete row or column of '#' cells) whose single gap is
 *   the locked door D. The spine makes D provably the only
 *   passage between the start region and the exit region. The
 *   key K is placed in the start region, the exit X behind the
 *   door. Interior clutter walls are added one at a time, and a
 *   tentative wall is kept only if a flood fill proves its
 *   region is still fully connected afterwards, so clutter can
 *   never trap the start, the key, or the exit. The two
 *   doorstep cells beside the door are never walled, so the
 *   door always opens onto open floor on both sides.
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
    if (na > nR - ne - nh) na = nR - ne - nh;
    if (nr > nR - ne - nh - na) nr = nR - ne - nh - na;
    for (i = 0; i < na; i++) g[rest[ne + nh + i]] = 'A';
    for (i = 0; i < nr; i++) g[rest[ne + nh + na + i]] = 'R';

    return gen_verify_grid(g, W, H, 1);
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

    do {
        char cg[GEN_MAXCELLS];
        int cw = W, ch = H;
        attempts++;
        verdict = gen_attempt(&lr, cg, cw, ch);
        if (verdict == GEN_V_OK) {
            if (horiz) { transpose(cg, cw, ch); cw = H; ch = W; }
            memcpy(g, cg, (size_t)(cw * ch));
            W = cw; H = ch;
        }
    } while (verdict != GEN_V_OK && attempts < max_tries);

    out->attempts = attempts;
    if (verdict != GEN_V_OK) return verdict;

    out->len = render_level(out->text, sizeof out->text, &pal, g, W, H);
    if (out->len < 0) return -1;
    out->w = W;
    out->h = H;
    snprintf(out->wall, sizeof out->wall, "%s", pal.wall);
    snprintf(out->door, sizeof out->door, "%s", pal.door);
    snprintf(out->enemy, sizeof out->enemy, "%s", pal.enemy);
    return GEN_V_OK;
}
