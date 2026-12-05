/* Headless driver for the Phase E 3D prototype: renders a fixed
   script of camera shots to PNG files and measures frame time.
   The script is fully deterministic: same inputs, byte-identical
   frames.

   Usage: doom3d_headless <wad> <level> <outprefix> [width height]
   Writes <outprefix>1.png .. <outprefix>4.png and prints timing. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "img.h"
#include "level.h"
#include "pngw.h"
#include "render3d.h"
#include "wad.h"

#define PI 3.14159265358979323846

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

int main(int argc, char **argv)
{
    wadfile wad;
    level lv;
    scene3d *sc;
    image *fb;
    int W = 640, H = 480, i, reps = 300;
    char path[1024];
    double t0, t1;

    /* The script: position (x, eye, z), yaw, pitch.
       Level gen_s1337_i000: start (1.5, 6.5), open corridor on
       row 8, south room rows 12..14 with two CYBR enemies and the
       exit pad at (1.5, 12.5). */
    static const struct { double x, y, z, yaw, pitch; const char *what; } shots[] = {
        { 1.6, 0.5, 8.5, 0.0, 0.0,
          "corridor run east from the start room, level view" },
        { 8.6, 0.5, 13.5, PI, 0.0,
          "south room looking west: two enemies, exit pad beyond" },
        { 8.6, 0.5, 13.5, PI, 0.52,
          "same spot, pitched UP (freelook proof)" },
        { 4.6, 0.5, 12.6, PI - 0.35, -0.55,
          "pitched DOWN at the floor and exit pad (freelook proof)" },
    };

    if (argc < 4) {
        fprintf(stderr, "usage: %s <wad> <level> <outprefix> [w h]\n", argv[0]);
        return 2;
    }
    if (argc >= 6) { W = atoi(argv[4]); H = atoi(argv[5]); }

    if (wad_load(argv[1], &wad) != 0) {
        fprintf(stderr, "cannot load WAD %s\n", argv[1]);
        return 1;
    }
    if (level_load(argv[2], &lv) != 0) {
        fprintf(stderr, "cannot load level %s\n", argv[2]);
        return 1;
    }
    sc = scene3d_build(&lv, &wad);
    if (!sc) {
        fprintf(stderr, "scene build failed\n");
        return 1;
    }
    fb = img_new(W, H);
    if (!fb) return 1;

    for (i = 0; i < 4; i++) {
        camera3d cam;
        cam.px = shots[i].x; cam.py = shots[i].y; cam.pz = shots[i].z;
        cam.yaw = shots[i].yaw; cam.pitch = shots[i].pitch;
        cam.fov_y = 66.0 * PI / 180.0;
        render3d(sc, &cam, fb);
        snprintf(path, sizeof path, "%s%d.png", argv[3], i + 1);
        if (png_write(path, fb) != 0) {
            fprintf(stderr, "cannot write %s\n", path);
            return 1;
        }
        printf("shot %d: %s -> %s\n", i + 1, shots[i].what, path);
    }

    /* timing: render shot 1 repeatedly */
    {
        camera3d cam;
        cam.px = shots[0].x; cam.py = shots[0].y; cam.pz = shots[0].z;
        cam.yaw = shots[0].yaw; cam.pitch = shots[0].pitch;
        cam.fov_y = 66.0 * PI / 180.0;
        render3d(sc, &cam, fb); /* warm up */
        t0 = now_ms();
        for (i = 0; i < reps; i++) render3d(sc, &cam, fb);
        t1 = now_ms();
        printf("frame time at %dx%d: %.3f ms avg over %d renders (%.1f fps)\n",
               W, H, (t1 - t0) / reps, reps, 1000.0 * reps / (t1 - t0));
    }

    img_free(fb);
    scene3d_free(sc);
    level_free(&lv);
    wad_free(&wad);
    return 0;
}
