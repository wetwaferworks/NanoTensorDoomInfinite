/* wadls.c - list WAD lumps, flagging music candidates.
   Soundlab inspection tool. Pure C, uses the copied wad reader. */
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include "wad.h"

static int starts_d(const char *n) { return n[0] == 'D' && n[1] == '_'; }

int main(int argc, char **argv)
{
    wadfile w;
    int i, music = 0;
    if (argc < 2) { fprintf(stderr, "usage: wadls <file.wad>\n"); return 2; }
    if (wad_load(argv[1], &w) != 0) { fprintf(stderr, "cannot load %s\n", argv[1]); return 1; }
    printf("lumps: %d\n", w.numlumps);
    for (i = 0; i < w.numlumps; i++) {
        const char *n = w.lumps[i].name;
        if (starts_d(n) || strcmp(n, "GENMIDI") == 0) {
            int sz = 0;
            const unsigned char *d = wad_lump(&w, i, &sz);
            char magic[5] = {0,0,0,0,0};
            if (d && sz >= 4) memcpy(magic, d, 4);
            printf("%-8s %8d bytes  magic=%02x %02x %02x %02x \"%c%c%c%c\"\n",
                   n, w.lumps[i].size,
                   d?d[0]:0, d?d[1]:0, d?d[2]:0, d?d[3]:0,
                   isprint(magic[0])?magic[0]:'.', isprint(magic[1])?magic[1]:'.',
                   isprint(magic[2])?magic[2]:'.', isprint(magic[3])?magic[3]:'.');
            music++;
        }
    }
    printf("music/genmidi candidates: %d\n", music);
    wad_free(&w);
    return 0;
}
