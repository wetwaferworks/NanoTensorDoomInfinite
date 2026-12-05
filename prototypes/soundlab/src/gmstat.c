/* gmstat.c - byte-position statistics over GENMIDI records. */
#include <stdio.h>
#include <string.h>
#include "wad.h"
int main(int argc, char **argv) {
    wadfile w; int idx, sz = 0, i, v, b;
    const unsigned char *d;
    if (argc < 2) return 2;
    if (wad_load(argv[1], &w) != 0) return 1;
    idx = wad_find(&w, "GENMIDI");
    d = wad_lump(&w, idx, &sz);
    printf("GENMIDI size %d; records assumed: hdr 4 + 2 voices x16, stride 36, count 175\n", sz);
    for (b = 0; b < 4; b++) {
        int mn = 255, mx = 0, nz = 0;
        for (i = 0; i < 175; i++) { int x = d[8 + i*36 + b]; if (x<mn) mn=x; if (x>mx) mx=x; if (x) nz++; }
        printf("hdr byte %d: min %02x max %02x nonzero %d/175\n", b, mn, mx, nz);
    }
    for (v = 0; v < 2; v++)
        for (b = 0; b < 16; b++) {
            int mn = 255, mx = 0, nz = 0, small = 0;
            for (i = 0; i < 175; i++) {
                int x = d[8 + i*36 + 4 + v*16 + b];
                if (x<mn) mn=x; if (x>mx) mx=x; if (x) nz++; if (x<=3) small++;
            }
            printf("voice%d byte %2d: min %02x max %02x nonzero %3d  <=3: %3d /175\n", v, b, mn, mx, nz, small);
        }
    wad_free(&w);
    return 0;
}
