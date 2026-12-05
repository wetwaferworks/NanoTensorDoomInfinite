/* doom_verify.c - deterministic verifier for NanoTensor Doom: Infinite
 * text levels. Pure C, no dependencies beyond libc.
 *
 * Reads a text file (a bare level, or raw model output containing a
 * level), extracts the first candidate grid, and checks:
 *   (a) structure: rectangular grid of legal symbols, exactly one S,
 *       exactly one X, at least one K, at least one D;
 *   (b) solvability: two-phase BFS from S. Phase 1 treats D as a wall:
 *       the key must be reachable there. Phase 2 treats D as floor
 *       (key in hand): the exit must be reachable there.
 * E (enemy), H (health), A (ammo) and R (armor) count as passable
 * floor: a Doom level is completable with enemies alive and
 * pickups uncollected. '*' is secret-nook floor (Phase D): also
 * passable, never required for completion.
 *
 * Output: one verdict line, "PASS" or "FAIL <REASON>", plus detail
 * lines. Exit code 0 on PASS, 1 on FAIL, 2 on usage/IO error.
 *
 * Build: cc -O2 -std=gnu11 -o doom_verify doom_verify.c
 * Direction by JD. Lab implementation for the Dec 4, 2026 exploration. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAXDIM 64
#define MAXLINE 8192

static int is_sym(char c) {
    return c == '#' || c == '.' || c == 'S' || c == 'X' || c == 'K' ||
           c == 'D' || c == 'E' || c == 'H' || c == 'A' || c == 'R' ||
           c == '*';
}

/* a line is a grid row if, after trimming trailing whitespace/CR, it is
 * non-empty and consists only of grid symbols */
static int row_len(const char *s) {
    int n = (int)strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t')) n--;
    if (n == 0) return -1;
    for (int i = 0; i < n; i++) if (!is_sym(s[i])) return -1;
    return n;
}

static char grid[MAXDIM][MAXDIM + 1];
static int W, H;

static int bfs(int sx, int sy, int tx, int ty, int door_open) {
    static unsigned char vis[MAXDIM][MAXDIM];
    static int qx[MAXDIM * MAXDIM], qy[MAXDIM * MAXDIM];
    memset(vis, 0, sizeof vis);
    int qh = 0, qt = 0;
    qx[qt] = sx; qy[qt] = sy; qt++; vis[sy][sx] = 1;
    while (qh < qt) {
        int x = qx[qh], y = qy[qh]; qh++;
        if (x == tx && y == ty) return 1;
        const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
        for (int d = 0; d < 4; d++) {
            int nx = x + dx[d], ny = y + dy[d];
            if (nx < 0 || ny < 0 || nx >= W || ny >= H || vis[ny][nx]) continue;
            char c = grid[ny][nx];
            if (c == '#') continue;
            if (c == 'D' && !door_open) continue;
            vis[ny][nx] = 1; qx[qt] = nx; qy[qt] = ny; qt++;
        }
    }
    return 0;
}

static int fail(const char *reason, const char *detail) {
    printf("FAIL %s\n", reason);
    if (detail) printf("detail: %s\n", detail);
    return 1;
}

int main(int argc, char **argv) {
    if (argc != 2) { fprintf(stderr, "usage: doom_verify FILE\n"); return 2; }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { fprintf(stderr, "cannot open %s\n", argv[1]); return 2; }

    /* extract the first maximal run of >= 4 equal-length symbol rows */
    static char lines[4096][MAXLINE];
    int nl = 0;
    while (nl < 4096 && fgets(lines[nl], MAXLINE, f)) nl++;
    fclose(f);

    int best_start = -1, best_rows = 0, best_w = 0;
    for (int i = 0; i < nl; i++) {
        int w = row_len(lines[i]);
        if (w < 4) continue;
        int j = i;
        while (j < nl && row_len(lines[j]) == w) j++;
        if (j - i > best_rows) { best_rows = j - i; best_start = i; best_w = w; }
        i = j - 1;
    }
    if (best_start < 0 || best_rows < 4 || best_w > MAXDIM || best_rows > MAXDIM)
        return fail("PARSE_NO_GRID", "no run of >=4 equal-length symbol-only rows found");

    W = best_w; H = best_rows;
    for (int y = 0; y < H; y++) {
        memcpy(grid[y], lines[best_start + y], W);
        grid[y][W] = 0;
    }
    printf("grid: %d rows x %d cols, first row at input line %d\n", H, W, best_start + 1);
    for (int y = 0; y < H; y++) printf("  %s\n", grid[y]);

    int ns = 0, nx = 0, nk = 0, nd = 0;
    int sx = -1, sy = -1, ex = -1, ey = -1, kx = -1, ky = -1;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            char c = grid[y][x];
            if (c == 'S') { ns++; sx = x; sy = y; }
            else if (c == 'X') { nx++; ex = x; ey = y; }
            else if (c == 'K') { nk++; if (kx < 0) { kx = x; ky = y; } }
            else if (c == 'D') nd++;
        }
    printf("counts: S=%d X=%d K=%d D=%d\n", ns, nx, nk, nd);
    if (ns == 0) return fail("NO_START", "no S cell in grid");
    if (ns > 1)  return fail("MULTI_START", "more than one S cell");
    if (nx == 0) return fail("NO_EXIT", "no X cell in grid");
    if (nx > 1)  return fail("MULTI_EXIT", "more than one X cell");
    if (nk == 0) return fail("NO_KEY", "no K cell in grid");
    if (nd == 0) return fail("NO_DOOR", "no D cell in grid");

    /* phase 1: doors locked. the key (nearest reachable one is enough:
     * test every K cell) must be reachable */
    int key_ok = 0;
    for (int y = 0; y < H && !key_ok; y++)
        for (int x = 0; x < W; x++)
            if (grid[y][x] == 'K' && bfs(sx, sy, x, y, 0)) key_ok = 1;
    if (!key_ok)
        return fail("KEY_LOCKED_AWAY", "no key reachable from S without crossing a locked door");

    /* phase 2: key in hand, doors open. exit must be reachable */
    if (!bfs(sx, sy, ex, ey, 1))
        return fail("EXIT_UNREACHABLE", "exit not reachable from S even with doors open");

    /* report whether the door is actually load-bearing: exit reachable
     * in phase 1 too means the lock can be bypassed on foot */
    if (bfs(sx, sy, ex, ey, 0))
        printf("note: exit is ALSO reachable without the key (door not load-bearing)\n");
    printf("PASS\n");
    return 0;
}
