/* headless: render PNG frames from a movement script.
   Usage: headless <wad> <level> <script> <outdir> [width height]

   Script commands, one per line (# starts a comment):
     snap NAME     render the current view to <outdir>/NAME.png
     turn DEG      rotate in place (positive = right turn)
     face DEG      set absolute facing (0 = east, 90 = south)
     fwd D         walk forward D cells (collision applies)
     back D        walk backward D cells
     left D        strafe left D cells
     right D       strafe right D cells
     pos X Y       teleport to cell coordinates X, Y
   Angles in degrees, distances in cells. Deterministic: the same
   script always produces byte-identical frames. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "wad.h"
#include "level.h"
#include "engine.h"
#include "img.h"
#include "pngw.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

int main(int argc, char **argv)
{
    wadfile wad;
    level lv;
    scene_t sc;
    player_t pl;
    image *fb;
    FILE *sf;
    char line[512];
    int W = 640, H = 400;

    if (argc < 5) {
        fprintf(stderr, "usage: headless <wad> <level> <script> <outdir> [w h]\n");
        return 2;
    }
    if (argc >= 7) { W = atoi(argv[5]); H = atoi(argv[6]); }
    if (W < 16 || W > 8192 || H < 16 || H > 8192) {
        fprintf(stderr, "headless: bad resolution %dx%d\n", W, H);
        return 2;
    }

    if (wad_load(argv[1], &wad) != 0) {
        fprintf(stderr, "headless: cannot load WAD %s\n", argv[1]);
        return 1;
    }
    if (level_load(argv[2], &lv) != 0) return 1;
    if (scene_build(&wad, &lv, &sc) != 0) return 1;

    pl.x = lv.startx;
    pl.y = lv.starty;
    pl.angle = 0.0; /* east */

    fb = img_new(W, H);
    if (!fb) { fprintf(stderr, "headless: out of memory\n"); return 1; }

    sf = fopen(argv[3], "r");
    if (!sf) {
        fprintf(stderr, "headless: cannot open script %s\n", argv[3]);
        return 1;
    }
    while (fgets(line, sizeof(line), sf)) {
        char cmd[32], arg[128];
        double v1, v2;
        char *hash = strchr(line, '#');
        if (hash) *hash = 0;
        arg[0] = 0;
        if (sscanf(line, "%31s", cmd) != 1) continue;
        if (strcmp(cmd, "snap") == 0) {
            char path[1024];
            if (sscanf(line, "%*s %127s", arg) != 1) continue;
            scene_render(&wad, &lv, &sc, &pl, fb, 66.0);
            snprintf(path, sizeof(path), "%s/%s.png", argv[4], arg);
            if (png_write(path, fb) != 0) {
                fprintf(stderr, "headless: cannot write %s\n", path);
                return 1;
            }
            printf("snap %s (pos %.2f %.2f angle %.1f)\n", path, pl.x, pl.y,
                   pl.angle * 180.0 / M_PI);
        } else if (strcmp(cmd, "turn") == 0 && sscanf(line, "%*s %lf", &v1) == 1) {
            pl.angle += v1 * M_PI / 180.0;
        } else if (strcmp(cmd, "face") == 0 && sscanf(line, "%*s %lf", &v1) == 1) {
            pl.angle = v1 * M_PI / 180.0;
        } else if (strcmp(cmd, "fwd") == 0 && sscanf(line, "%*s %lf", &v1) == 1) {
            player_walk(&lv, &pl, v1, 0);
        } else if (strcmp(cmd, "back") == 0 && sscanf(line, "%*s %lf", &v1) == 1) {
            player_walk(&lv, &pl, -v1, 0);
        } else if (strcmp(cmd, "left") == 0 && sscanf(line, "%*s %lf", &v1) == 1) {
            player_walk(&lv, &pl, 0, -v1);
        } else if (strcmp(cmd, "right") == 0 && sscanf(line, "%*s %lf", &v1) == 1) {
            player_walk(&lv, &pl, 0, v1);
        } else if (strcmp(cmd, "pos") == 0 && sscanf(line, "%*s %lf %lf", &v1, &v2) == 2) {
            pl.x = v1;
            pl.y = v2;
        } else {
            fprintf(stderr, "headless: ignoring script line: %s", line);
        }
    }
    fclose(sf);
    img_free(fb);
    scene_free(&sc);
    level_free(&lv);
    wad_free(&wad);
    return 0;
}
