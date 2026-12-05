/* waddump.c - hexdump a lump region for format inspection. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wad.h"
int main(int argc, char **argv) {
    wadfile w; int idx, sz = 0, off, len, i, j;
    const unsigned char *d;
    if (argc < 5) { fprintf(stderr, "usage: waddump wad lump off len\n"); return 2; }
    if (wad_load(argv[1], &w) != 0) return 1;
    idx = wad_find(&w, argv[2]);
    if (idx < 0) { fprintf(stderr, "no lump %s\n", argv[2]); return 1; }
    d = wad_lump(&w, idx, &sz);
    off = atoi(argv[3]); len = atoi(argv[4]);
    if (off + len > sz) len = sz - off;
    for (i = 0; i < len; i += 16) {
        printf("%6d  ", off + i);
        for (j = 0; j < 16 && i + j < len; j++) printf("%02x ", d[off+i+j]);
        printf(" ");
        for (j = 0; j < 16 && i + j < len; j++) {
            unsigned char c = d[off+i+j];
            putchar(c >= 32 && c < 127 ? c : '.');
        }
        putchar('\n');
    }
    wad_free(&w);
    return 0;
}
