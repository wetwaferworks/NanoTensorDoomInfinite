/* doom_gen.c - seeded random level generator for NanoTensor
 * Doom: Infinite. Pure C, no dependencies beyond libc.
 *
 * Every emitted level is guaranteed by construction AND by proof:
 *
 *   Construction: the interior is split by one full wall spine
 *   (a complete row or column of '#' cells) whose single gap is
 *   the locked door D. The spine makes D provably the only
 *   passage between the start region and the exit region. The
 *   key K is placed in the start region, the exit X behind the
 *   door. Interior clutter walls are added one at a time, and a
 *   tentative wall is kept only if a flood fill proves its region
 *   is still fully connected afterwards, so clutter can never
 *   trap the start, the key, or the exit. The two doorstep cells
 *   beside the door are never walled, so the door always opens
 *   onto open floor on both sides.
 *
 *   Proof: before anything is written, the finished grid must
 *   pass an internal copy of the doom_verify checks (structure
 *   counts, two-phase BFS: key reachable with doors closed, exit
 *   reachable with doors open) plus the generator's stricter
 *   load-bearing rule (exit NOT reachable with doors closed).
 *   After writing, the file is re-read from disk and verified
 *   again on the final bytes. A level that fails any check is
 *   discarded, never emitted; generation retries on the same
 *   PRNG stream a bounded number of times.
 *
 * Determinism: the PRNG is splitmix64 (pure uint64 arithmetic,
 * identical on every platform). Level i of a batch is seeded
 * only from (master seed, i), so one level's stream never
 * depends on another level's fate. No rand(), no time seeds.
 * The same seed and flags produce byte-identical files anywhere.
 *
 * Palette: wall, door and enemy names are drawn by seed from
 * fixed tables whose every entry was verified against the
 * wadtool inventory of Freedoom 0.13.0 freedoom2.wad (963
 * textures, sprite A1 frames), and all wall/door picks are
 * 128 units tall, the height the prototype renderer treats
 * exactly. See GEN.md for the lists.
 *
 * Usage:
 *   doom_gen --seed N [--count K] [--outdir DIR]
 *            [--size WxH] [--max-tries T]
 *   --seed is required (decimal or 0x-prefixed). Without --size,
 *   each level's W and H are drawn from the stream in [10,16].
 *
 * Build: cc -O2 -std=gnu11 -o doom_gen doom_gen.c
 * Direction by JD. Lab implementation, Dec 4, 2026. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <sys/stat.h>

#define MAXDIM 16
#define MAXCELLS (MAXDIM * MAXDIM)
#define DEF_TRIES 1000

/* ---------------- PRNG: splitmix64 ---------------- */

typedef struct { uint64_t s; } rng_t;

static uint64_t rng_next(rng_t *r)
{
    uint64_t z = (r->s += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/* uniform in [0, n), n >= 1, rejection sampled (deterministic) */
static uint32_t rand_below(rng_t *r, uint32_t n)
{
    uint64_t limit = UINT64_MAX - (UINT64_MAX % (uint64_t)n);
    uint64_t x;
    do { x = rng_next(r); } while (x >= limit);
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
 * Grids are char arrays of MAXDIM*MAXDIM, row major, cell (x,y)
 * at g[y*W+x]. W and H are always in [10, MAXDIM]. */

/* BFS from (sx,sy) over cells that are not '#', with 'D' treated
 * as blocked when door_open is 0. Fills vis (MAXCELLS bytes) and
 * returns the number of cells reached. Caller guarantees the
 * start cell itself is passable. */
static int bfs_reach(const char *g, int W, int H, int sx, int sy,
                     int door_open, unsigned char *vis)
{
    static const int DX[4] = {1, -1, 0, 0};
    static const int DY[4] = {0, 0, 1, -1};
    int qx[MAXCELLS], qy[MAXCELLS];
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
    unsigned char vis[MAXCELLS];
    bfs_reach(g, W, H, sx, sy, door_open, vis);
    return vis[ty * W + tx] != 0;
}

/* Is every open (non-'#') cell in columns [x0,x1] reachable from
 * the region's first open cell? The spine column is outside both
 * regions, so doors never enter this check. */
static int region_connected(const char *g, int W, int H, int x0, int x1)
{
    unsigned char vis[MAXCELLS];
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

/* ---------------- verifier (mirrors doom_verify.c) ----------
 * Returns 0 on PASS, or a nonzero code naming the failure.
 * strict != 0 adds the generator's load-bearing rule: the exit
 * must NOT be reachable with doors closed. */
enum {
    V_OK = 0, V_NO_START, V_MULTI_START, V_NO_EXIT, V_MULTI_EXIT,
    V_NO_KEY, V_NO_DOOR, V_KEY_LOCKED_AWAY, V_EXIT_UNREACHABLE,
    V_DOOR_NOT_LOADBEARING
};

static int verify_grid(const char *g, int W, int H, int strict)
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
    if (ns == 0) return V_NO_START;
    if (ns > 1)  return V_MULTI_START;
    if (nx == 0) return V_NO_EXIT;
    if (nx > 1)  return V_MULTI_EXIT;
    if (nk == 0) return V_NO_KEY;
    if (nd == 0) return V_NO_DOOR;

    /* phase 1, doors locked: some key must be reachable */
    {
        int key_ok = 0;
        for (y = 0; y < H && !key_ok; y++)
            for (x = 0; x < W; x++)
                if (g[y * W + x] == 'K' &&
                    cell_reachable(g, W, H, sx, sy, x, y, 0))
                    key_ok = 1;
        if (!key_ok) return V_KEY_LOCKED_AWAY;
    }
    /* phase 2, doors open: exit must be reachable */
    if (!cell_reachable(g, W, H, sx, sy, ex, ey, 1))
        return V_EXIT_UNREACHABLE;
    /* generator-strict: the door must be load-bearing */
    if (strict && cell_reachable(g, W, H, sx, sy, ex, ey, 0))
        return V_DOOR_NOT_LOADBEARING;
    return V_OK;
}

static const char *verify_name(int v)
{
    switch (v) {
    case V_OK:                  return "PASS";
    case V_NO_START:            return "NO_START";
    case V_MULTI_START:         return "MULTI_START";
    case V_NO_EXIT:             return "NO_EXIT";
    case V_MULTI_EXIT:          return "MULTI_EXIT";
    case V_NO_KEY:              return "NO_KEY";
    case V_NO_DOOR:             return "NO_DOOR";
    case V_KEY_LOCKED_AWAY:     return "KEY_LOCKED_AWAY";
    case V_EXIT_UNREACHABLE:    return "EXIT_UNREACHABLE";
    case V_DOOR_NOT_LOADBEARING: return "DOOR_NOT_LOADBEARING";
    default:                    return "UNKNOWN";
    }
}

/* Verify a level file on disk, on its final bytes: extract the
 * grid the same way doom_verify does (the first maximal run of
 * >= 4 equal-length rows made only of grid symbols), then run
 * the same checks. Returns V_OK, or -1 on IO/parse failure, or
 * a V_ code. */
#define VF_MAXLINES 512
#define VF_MAXLINE  1024
static char vf_lines[VF_MAXLINES][VF_MAXLINE];

static int vf_is_sym(char c)
{
    return c == '#' || c == '.' || c == 'S' || c == 'X' || c == 'K' ||
           c == 'D' || c == 'E' || c == 'H';
}

static int vf_row_len(const char *s)
{
    int n = (int)strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' ||
                     s[n - 1] == ' ' || s[n - 1] == '\t')) n--;
    if (n == 0) return -1;
    {
        int i;
        for (i = 0; i < n; i++) if (!vf_is_sym(s[i])) return -1;
    }
    return n;
}

static int verify_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    int nl = 0, i, best_start = -1, best_rows = 0, best_w = 0;
    char g[MAXCELLS];
    if (!f) return -1;
    while (nl < VF_MAXLINES && fgets(vf_lines[nl], VF_MAXLINE, f)) nl++;
    fclose(f);
    for (i = 0; i < nl; i++) {
        int w = vf_row_len(vf_lines[i]);
        int j;
        if (w < 4) continue;
        j = i;
        while (j < nl && vf_row_len(vf_lines[j]) == w) j++;
        if (j - i > best_rows) { best_rows = j - i; best_start = i; best_w = w; }
        i = j - 1;
    }
    if (best_start < 0 || best_rows < 4 || best_w > MAXDIM ||
        best_rows > MAXDIM)
        return -1;
    {
        int x, y;
        for (y = 0; y < best_rows; y++)
            for (x = 0; x < best_w; x++)
                g[y * best_w + x] = vf_lines[best_start + y][x];
    }
    return verify_grid(g, best_w, best_rows, 1);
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
static void clutter(rng_t *r, char *g, int W, int H,
                    int x0, int x1, int target, int keepx, int keepy)
{
    int placed = 0, attempts = 0, max_attempts = target * 6 + 12;
    while (placed < target && attempts < max_attempts) {
        int x, y;
        attempts++;
        x = x0 + (int)rand_below(r, (uint32_t)(x1 - x0 + 1));
        y = 1 + (int)rand_below(r, (uint32_t)(H - 2));
        if (g[y * W + x] != '.') continue;
        if (x == keepx && y == keepy) continue;
        g[y * W + x] = '#';
        if (region_connected(g, W, H, x0, x1)) placed++;
        else g[y * W + x] = '.';
    }
}

static void shuffle(int *a, int n, rng_t *r)
{
    int i;
    for (i = n - 1; i > 0; i--) {
        int j = (int)rand_below(r, (uint32_t)(i + 1));
        int t = a[i]; a[i] = a[j]; a[j] = t;
    }
}

/* One generation attempt in canonical orientation (vertical
 * spine). Fills g (W*H) and returns verify_grid's strict verdict
 * on the result. The palette and size are chosen by the caller;
 * this function consumes stream only for layout. */
static int gen_attempt(rng_t *r, char *g, int W, int H)
{
    int x, y, i;
    int sx, dy;                 /* spine column, door row */
    int ax0, ax1, bx0, bx1;     /* region A / B column ranges */
    int cellsA[MAXCELLS], cellsB[MAXCELLS], rest[MAXCELLS];
    int nA = 0, nB = 0, nR = 0;
    int targetA, targetB, ne, nh;

    for (i = 0; i < W * H; i++) g[i] = '#';
    for (y = 1; y < H - 1; y++)
        for (x = 1; x < W - 1; x++)
            g[y * W + x] = '.';

    /* the spine: a full wall column; both regions at least two
     * columns wide, so sx in [3, W-4] */
    sx = 3 + (int)rand_below(r, (uint32_t)(W - 6));
    for (y = 1; y < H - 1; y++) g[y * W + sx] = '#';
    dy = 1 + (int)rand_below(r, (uint32_t)(H - 2));
    g[dy * W + sx] = 'D';

    ax0 = 1; ax1 = sx - 1;
    bx0 = sx + 1; bx1 = W - 2;

    /* clutter, connectivity preserving, per region; the two
     * doorstep cells (sx-1,dy) and (sx+1,dy) are protected, so
     * the door always opens onto open floor on both sides */
    targetA = (ax1 - ax0 + 1) * (H - 2) *
              (8 + (int)rand_below(r, 9)) / 100;   /* 8..16 percent */
    targetB = (bx1 - bx0 + 1) * (H - 2) *
              (8 + (int)rand_below(r, 9)) / 100;
    clutter(r, g, W, H, ax0, ax1, targetA, sx - 1, dy);
    clutter(r, g, W, H, bx0, bx1, targetB, sx + 1, dy);

    /* collect open floor per region */
    for (y = 1; y < H - 1; y++) {
        for (x = ax0; x <= ax1; x++)
            if (g[y * W + x] == '.') cellsA[nA++] = y * W + x;
        for (x = bx0; x <= bx1; x++)
            if (g[y * W + x] == '.') cellsB[nB++] = y * W + x;
    }
    if (nA < 2 || nB < 1) return V_NO_KEY; /* cannot happen; gate anyway */

    shuffle(cellsA, nA, r);
    shuffle(cellsB, nB, r);
    g[cellsA[0]] = 'S';
    g[cellsA[1]] = 'K';
    g[cellsB[0]] = 'X';
    for (i = 2; i < nA; i++) rest[nR++] = cellsA[i];
    for (i = 1; i < nB; i++) rest[nR++] = cellsB[i];
    shuffle(rest, nR, r);

    ne = 2 + (int)rand_below(r, 4);                 /* 2..5 enemies */
    if (W * H >= 200) ne += (int)rand_below(r, 3);  /* up to 7, big grids */
    nh = 1 + (int)rand_below(r, 3);                 /* 1..3 health */
    if (ne > nR) ne = nR;
    if (nh > nR - ne) nh = nR - ne;
    for (i = 0; i < ne; i++) g[rest[i]] = 'E';
    for (i = 0; i < nh; i++) g[rest[ne + i]] = 'H';

    return verify_grid(g, W, H, 1);
}

static void transpose(char *g, int W, int H)
{
    char t[MAXCELLS];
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

static int write_file(const char *path, const char *buf, int len)
{
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    if (len > 0 && fwrite(buf, 1, (size_t)len, f) != (size_t)len) {
        fclose(f);
        return -1;
    }
    if (fclose(f) != 0) return -1;
    return 0;
}

/* ---------------- main ---------------- */

static void usage(const char *argv0)
{
    fprintf(stderr,
        "usage: %s --seed N [--count K] [--outdir DIR]\n"
        "          [--size WxH] [--max-tries T]\n", argv0);
}

/* Strict whole-string integer parse: 0 ok, -1 on any junk. */
static int parse_u64(const char *s, uint64_t *out)
{
    char *end = NULL;
    unsigned long long v;
    if (!s || !*s) return -1;
    v = strtoull(s, &end, 0);
    if (end == s || *end != 0) return -1;
    *out = (uint64_t)v;
    return 0;
}

static int parse_pos(const char *s, int *out)
{
    uint64_t v;
    if (parse_u64(s, &v) != 0 || v < 1 || v > 1000000) return -1;
    *out = (int)v;
    return 0;
}

int main(int argc, char **argv)
{
    uint64_t seed = 0;
    int have_seed = 0, count = 1, max_tries = DEF_TRIES;
    int fixed_size = 0, fw = 0, fh = 0;
    const char *outdir = "levels";
    int i, produced = 0;
    long total_attempts = 0;
    int size_counts[MAXDIM + 1][MAXDIM + 1];

    memset(size_counts, 0, sizeof size_counts);

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--seed") == 0 && i + 1 < argc) {
            if (parse_u64(argv[++i], &seed) != 0) {
                fprintf(stderr, "doom_gen: bad --seed value\n");
                return 2;
            }
            have_seed = 1;
        } else if (strcmp(argv[i], "--count") == 0 && i + 1 < argc) {
            if (parse_pos(argv[++i], &count) != 0) {
                fprintf(stderr, "doom_gen: bad --count value\n");
                return 2;
            }
        } else if (strcmp(argv[i], "--outdir") == 0 && i + 1 < argc) {
            outdir = argv[++i];
        } else if (strcmp(argv[i], "--size") == 0 && i + 1 < argc) {
            const char *s = argv[++i];
            char *end = NULL, *end2 = NULL;
            long w = strtol(s, &end, 10);
            long h = 0;
            if (end && *end == 'x') h = strtol(end + 1, &end2, 10);
            if (!end2 || *end2 != 0 ||
                w < 10 || w > MAXDIM || h < 10 || h > MAXDIM) {
                fprintf(stderr, "doom_gen: --size must be WxH with both in [10,%d]\n",
                        MAXDIM);
                return 2;
            }
            fixed_size = 1; fw = (int)w; fh = (int)h;
        } else if (strcmp(argv[i], "--max-tries") == 0 && i + 1 < argc) {
            if (parse_pos(argv[++i], &max_tries) != 0) {
                fprintf(stderr, "doom_gen: bad --max-tries value\n");
                return 2;
            }
        } else {
            usage(argv[0]);
            return 2;
        }
    }
    if (!have_seed) { usage(argv[0]); return 2; }
    if (count < 1) { fprintf(stderr, "doom_gen: --count must be >= 1\n"); return 2; }
    if (max_tries < 1) { fprintf(stderr, "doom_gen: --max-tries must be >= 1\n"); return 2; }

    if (mkdir(outdir, 0777) != 0) {
        /* fine if it already exists; write errors will surface */
    }

    for (i = 0; i < count; i++) {
        rng_t lr;
        palette_t pal;
        char g[MAXCELLS];
        int W, H, attempts = 0, verdict = V_OK, horiz;
        char text[4096];
        int len;
        char path[1024];

        /* per-level stream: depends only on (seed, i) */
        lr.s = seed + 0x9E3779B97F4A7C15ULL * (uint64_t)(i + 1);
        (void)rng_next(&lr); /* splitmix warm-up: decorrelate */

        if (fixed_size) { W = fw; H = fh; }
        else {
            W = 10 + (int)rand_below(&lr, 7);
            H = 10 + (int)rand_below(&lr, 7);
        }
        pal.wall  = WALL_TEX[rand_below(&lr, (uint32_t)N_WALL)];
        pal.door  = DOOR_TEX[rand_below(&lr, (uint32_t)N_DOOR)];
        pal.enemy = ENEMY_SPR[rand_below(&lr, (uint32_t)N_ENEMY)];
        horiz = (int)rand_below(&lr, 2);

        do {
            char cg[MAXCELLS];
            int cw = W, ch = H;
            attempts++;
            verdict = gen_attempt(&lr, cg, cw, ch);
            if (verdict == V_OK) {
                if (horiz) { transpose(cg, cw, ch); cw = H; ch = W; }
                memcpy(g, cg, (size_t)(cw * ch));
                W = cw; H = ch;
            }
        } while (verdict != V_OK && attempts < max_tries);
        total_attempts += attempts;

        if (verdict != V_OK) {
            fprintf(stderr,
                "doom_gen: level %d failed after %d attempts (last verdict %s); "
                "batch aborted, %d levels already written\n",
                i, attempts, verify_name(verdict), produced);
            return 1;
        }

        len = render_level(text, sizeof text, &pal, g, W, H);
        if (len < 0) { fprintf(stderr, "doom_gen: render overflow\n"); return 1; }
        if (snprintf(path, sizeof path, "%s/gen_s%llu_i%03d_%dx%d.txt",
                     outdir, (unsigned long long)seed, i, W, H) >= (int)sizeof path) {
            fprintf(stderr, "doom_gen: path too long\n");
            return 1;
        }
        if (write_file(path, text, len) != 0) {
            fprintf(stderr, "doom_gen: cannot write %s\n", path);
            return 1;
        }
        /* proof on the final bytes */
        {
            int fv = verify_file(path);
            if (fv != V_OK) {
                fprintf(stderr,
                    "doom_gen: POST-WRITE VERIFICATION FAILED for %s (%s); "
                    "removing it\n", path, fv < 0 ? "PARSE/IO" : verify_name(fv));
                remove(path);
                return 1;
            }
        }
        size_counts[W][H]++;
        produced++;
        printf("level %d: %s (%dx%d, %d attempt%s)\n",
               i, path, W, H, attempts, attempts == 1 ? "" : "s");
    }

    printf("batch report\n");
    printf("  seed: %llu\n", (unsigned long long)seed);
    printf("  requested: %d\n", count);
    printf("  produced: %d\n", produced);
    printf("  total attempts: %ld (discards: %ld)\n",
           total_attempts, total_attempts - produced);
    printf("  sizes:");
    {
        int w, h, any = 0;
        for (w = 10; w <= MAXDIM; w++)
            for (h = 10; h <= MAXDIM; h++)
                if (size_counts[w][h]) {
                    printf(" %dx%d:%d", w, h, size_counts[w][h]);
                    any = 1;
                }
        if (!any) printf(" none");
        printf("\n");
    }
    return 0;
}
