/* raycast.c - grid DDA raycaster for NanoTensor Doom: Infinite levels.
 * Pure C, libc + libm only.
 *
 * Renders a first-person view of a small text level (see ENCODING.md:
 * '#' wall, 'D' locked door, '.' floor, 'S' start, 'X' exit, 'K' key,
 * 'E' enemy, 'H' health) at 320x240 CHARACTER resolution: one DDA ray
 * per character column, 320 columns by 240 rows. Generation stays on
 * the small grid; 320x240 is purely the render resolution.
 *
 * Method: classic grid DDA (Digital Differential Analyzer) traversal,
 * the Wolfenstein-style algorithm (Lode Vandevenne's formulation).
 * Per column: step cell by cell along the ray, always crossing the
 * nearest grid boundary next, until a solid cell ('#' or 'D') is hit.
 * The perpendicular (fisheye-corrected) distance sets the wall slice
 * height. Wall glyphs shade by distance band; faces perpendicular to
 * the Y axis (north/south faces) shade one band darker than faces
 * perpendicular to the X axis. Door cells render as 'D' (near) or 'd'
 * (far), never as wall glyphs, so the locked door reads distinctly.
 * Ceiling is blank, floor is '.'. Sprites (X/K/E/H markers) are NOT
 * projected in this round; only walls and the door are drawn.
 *
 * Outputs: a plain-text frame (320 chars x 240 rows) and a PPM raster
 * of the same frame (each character cell becomes a 4x4 pixel block,
 * 1280x960, door in amber, walls in grays). Convert PPM to PNG with
 * any external tool, e.g. ffmpeg.
 *
 * The render is a pure function of (level, angle): no time, no random,
 * no environment input, so identical inputs give byte-identical
 * frames across runs.
 *
 * Usage: raycast LEVELFILE ANGLE_DEG OUT_TXT OUT_PPM
 *   ANGLE_DEG: compass in map coordinates, 0 = east (+x),
 *   90 = south (+y, down the text rows), 180 = west, 270 = north.
 *   The camera stands at the center of the level's S cell.
 *
 * Build: cc -O2 -std=gnu11 -o raycast raycast.c -lm
 * Direction by JD. Lab implementation, Dec 4, 2026. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define FW 320            /* frame width, character columns */
#define FH 240            /* frame height, character rows */
#define CELLPX 4          /* raster block per character cell */
#define MAXDIM 64
#define MAXLINE 8192
#define PLANE 0.66        /* camera plane half-length: FOV = 2*atan(0.66) ~= 66.8 deg */

static char grid[MAXDIM][MAXDIM + 1];
static int W, H;

static int is_sym(char c) {
    return c == '#' || c == '.' || c == 'S' || c == 'X' || c == 'K' ||
           c == 'D' || c == 'E' || c == 'H';
}

static int row_len(const char *s) {
    int n = (int)strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t')) n--;
    if (n == 0) return -1;
    for (int i = 0; i < n; i++) if (!is_sym(s[i])) return -1;
    return n;
}

/* extract the first maximal run of >= 4 equal-length symbol rows,
 * same rule as doom_verify.c */
static int load_level(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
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
    if (best_start < 0 || best_rows < 4 || best_w > MAXDIM || best_rows > MAXDIM) return -1;
    W = best_w; H = best_rows;
    for (int y = 0; y < H; y++) {
        memcpy(grid[y], lines[best_start + y], W);
        grid[y][W] = 0;
    }
    return 0;
}

static int solid(int x, int y) {
    if (x < 0 || y < 0 || x >= W || y >= H) return 1;   /* out of bounds is wall */
    return grid[y][x] == '#' || grid[y][x] == 'D';
}

/* distance band 0 (near) .. 5 (far) */
static int band_of(double d) {
    if (d < 1.5) return 0;
    if (d < 2.5) return 1;
    if (d < 4.0) return 2;
    if (d < 6.0) return 3;
    if (d < 9.0) return 4;
    return 5;
}
static const char RAMP[6] = {'@', '#', '*', '+', '=', '-'};

static void color_of(char c, unsigned char *r, unsigned char *g, unsigned char *b) {
    switch (c) {
        case ' ': *r = 10;  *g = 10;  *b = 18;  return;   /* ceiling */
        case '.': *r = 46;  *g = 38;  *b = 32;  return;   /* floor */
        case '@': *r = 215; *g = 215; *b = 215; return;
        case '#': *r = 178; *g = 178; *b = 178; return;
        case '*': *r = 142; *g = 142; *b = 142; return;
        case '+': *r = 110; *g = 110; *b = 110; return;
        case '=': *r = 82;  *g = 82;  *b = 82;  return;
        case '-': *r = 58;  *g = 58;  *b = 58;  return;
        case 'D': *r = 232; *g = 164; *b = 32;  return;   /* door, near: amber */
        case 'd': *r = 168; *g = 116; *b = 26;  return;   /* door, far: dark amber */
        default:  *r = 255; *g = 0;   *b = 255; return;
    }
}

static char frame[FH][FW];

int main(int argc, char **argv) {
    if (argc != 5) {
        fprintf(stderr, "usage: raycast LEVELFILE ANGLE_DEG OUT_TXT OUT_PPM\n");
        return 2;
    }
    if (load_level(argv[1]) != 0) {
        fprintf(stderr, "raycast: no grid found in %s\n", argv[1]);
        return 2;
    }
    int sx = -1, sy = -1;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            if (grid[y][x] == 'S') { sx = x; sy = y; }
    if (sx < 0) { fprintf(stderr, "raycast: no S cell in level\n"); return 2; }

    double posX = sx + 0.5, posY = sy + 0.5;
    double rad = atof(argv[2]) * acos(-1.0) / 180.0;
    double dirX = cos(rad), dirY = sin(rad);            /* y axis points south */
    double planeX = -dirY * PLANE, planeY = dirX * PLANE;

    for (int col = 0; col < FW; col++) {
        double cameraX = 2.0 * col / FW - 1.0;
        double rdx = dirX + planeX * cameraX;
        double rdy = dirY + planeY * cameraX;

        int mapX = (int)posX, mapY = (int)posY;
        double ddx = (rdx == 0.0) ? 1e30 : fabs(1.0 / rdx);
        double ddy = (rdy == 0.0) ? 1e30 : fabs(1.0 / rdy);
        int stepX, stepY, side = 0;
        double sdx, sdy;
        if (rdx < 0) { stepX = -1; sdx = (posX - mapX) * ddx; }
        else         { stepX =  1; sdx = (mapX + 1.0 - posX) * ddx; }
        if (rdy < 0) { stepY = -1; sdy = (posY - mapY) * ddy; }
        else         { stepY =  1; sdy = (mapY + 1.0 - posY) * ddy; }

        char hit = '#';
        for (;;) {                                       /* DDA traversal */
            if (sdx < sdy) { sdx += ddx; mapX += stepX; side = 0; }
            else           { sdy += ddy; mapY += stepY; side = 1; }
            if (solid(mapX, mapY)) {
                if (mapX >= 0 && mapY >= 0 && mapX < W && mapY < H) hit = grid[mapY][mapX];
                else hit = '#';
                break;
            }
        }
        double perp = (side == 0) ? (sdx - ddx) : (sdy - ddy);
        if (perp <= 0.0) perp = 1e-6;

        int line_h = (int)(FH / perp);
        int draw_lo = FH / 2 - line_h / 2; if (draw_lo < 0) draw_lo = 0;
        int draw_hi = FH / 2 + line_h / 2; if (draw_hi > FH) draw_hi = FH;

        char wc;
        if (hit == 'D') {
            wc = (perp < 4.0) ? 'D' : 'd';
        } else {
            int band = band_of(perp) + (side == 1 ? 1 : 0);   /* N/S faces one band darker */
            if (band > 5) band = 5;
            wc = RAMP[band];
        }
        for (int row = 0; row < FH; row++) {
            if (row < draw_lo) frame[row][col] = ' ';
            else if (row < draw_hi) frame[row][col] = wc;
            else frame[row][col] = '.';
        }
    }

    FILE *tf = fopen(argv[3], "wb");
    if (!tf) { fprintf(stderr, "raycast: cannot write %s\n", argv[3]); return 2; }
    for (int row = 0; row < FH; row++) {
        fwrite(frame[row], 1, FW, tf);
        fputc('\n', tf);
    }
    fclose(tf);

    FILE *pf = fopen(argv[4], "wb");
    if (!pf) { fprintf(stderr, "raycast: cannot write %s\n", argv[4]); return 2; }
    fprintf(pf, "P6\n%d %d\n255\n", FW * CELLPX, FH * CELLPX);
    for (int row = 0; row < FH; row++)
        for (int py = 0; py < CELLPX; py++)
            for (int col = 0; col < FW; col++) {
                unsigned char r, g, b;
                color_of(frame[row][col], &r, &g, &b);
                for (int px = 0; px < CELLPX; px++) {
                    fputc(r, pf); fputc(g, pf); fputc(b, pf);
                }
            }
    fclose(pf);
    return 0;
}
