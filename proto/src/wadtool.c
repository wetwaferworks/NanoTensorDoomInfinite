/* wadtool: inspect a Doom WAD and test the decoding paths.
   Usage:
     wadtool <wad> info
     wadtool <wad> textures            list texture names and sizes
     wadtool <wad> flats               list 64x64 flat lumps
     wadtool <wad> sprites             list sprite front frames (??A1)
     wadtool <wad> texture NAME out.png   composite a wall texture to PNG
     wadtool <wad> pic NAME out.png       decode a picture lump to PNG
   Transparent pixels in pic output are written as magenta. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wad.h"
#include "img.h"
#include "pngw.h"

static int ends_with(const char *s, const char *suf)
{
    size_t a = strlen(s), b = strlen(suf);
    return a >= b && strcmp(s + a - b, suf) == 0;
}

int main(int argc, char **argv)
{
    wadfile w;
    const char *cmd;
    int i;

    if (argc < 3) {
        fprintf(stderr, "usage: wadtool <wad> <command> [args]\n");
        return 2;
    }
    if (wad_load(argv[1], &w) != 0) {
        fprintf(stderr, "wadtool: cannot load %s\n", argv[1]);
        return 1;
    }
    cmd = argv[2];

    if (strcmp(cmd, "info") == 0) {
        printf("lumps: %d\n", w.numlumps);
        printf("textures: %d\n", w.ntextures);
        printf("colormap levels: %d\n", w.colormap_levels);
        printf("palette[0]: %d %d %d\n", w.palette[0], w.palette[1], w.palette[2]);
    } else if (strcmp(cmd, "textures") == 0) {
        for (i = 0; i < w.ntextures; i++) {
            int tw = 0, th = 0;
            wad_texture_size(&w, w.texnames[i], &tw, &th);
            printf("%s %d %d\n", w.texnames[i], tw, th);
        }
    } else if (strcmp(cmd, "flats") == 0) {
        int inflat = 0;
        for (i = 0; i < w.numlumps; i++) {
            const char *n = w.lumps[i].name;
            if (strcmp(n, "F_START") == 0 || strcmp(n, "FF_START") == 0) inflat = 1;
            else if (strcmp(n, "F_END") == 0 || strcmp(n, "FF_END") == 0) inflat = 0;
            else if (inflat && w.lumps[i].size == 64 * 64) printf("%s\n", n);
        }
    } else if (strcmp(cmd, "sprites") == 0) {
        for (i = 0; i < w.numlumps; i++)
            if (ends_with(w.lumps[i].name, "A1"))
                printf("%s %d\n", w.lumps[i].name, w.lumps[i].size);
    } else if (strcmp(cmd, "texture") == 0 && argc == 5) {
        doom_tex t;
        image *im;
        int x, y;
        if (wad_composite_texture(&w, argv[3], &t) != 0) {
            fprintf(stderr, "wadtool: texture %s not found\n", argv[3]);
            return 1;
        }
        im = img_new(t.w, t.h);
        for (y = 0; y < t.h; y++)
            for (x = 0; x < t.w; x++) {
                unsigned char c = t.idx[y * t.w + x];
                img_put(im, x, y, w.palette[c * 3], w.palette[c * 3 + 1],
                        w.palette[c * 3 + 2]);
            }
        if (png_write(argv[4], im) != 0) { fprintf(stderr, "wadtool: png failed\n"); return 1; }
        printf("wrote %s (%dx%d)\n", argv[4], t.w, t.h);
        img_free(im);
        doom_tex_free(&t);
    } else if (strcmp(cmd, "pic") == 0 && argc == 5) {
        doom_pic p;
        image *im;
        int x, y;
        long opaque = 0;
        if (wad_decode_picture(&w, argv[3], &p) != 0) {
            fprintf(stderr, "wadtool: picture %s not found\n", argv[3]);
            return 1;
        }
        im = img_new(p.w, p.h);
        for (y = 0; y < p.h; y++)
            for (x = 0; x < p.w; x++) {
                if (p.alpha[y * p.w + x]) {
                    unsigned char c = p.idx[y * p.w + x];
                    img_put(im, x, y, w.palette[c * 3], w.palette[c * 3 + 1],
                            w.palette[c * 3 + 2]);
                    opaque++;
                } else {
                    img_put(im, x, y, 255, 0, 255);
                }
            }
        if (png_write(argv[4], im) != 0) { fprintf(stderr, "wadtool: png failed\n"); return 1; }
        printf("wrote %s (%dx%d, opaque %ld of %ld)\n", argv[4], p.w, p.h,
               opaque, (long)p.w * (long)p.h);
        img_free(im);
        doom_pic_free(&p);
    } else {
        fprintf(stderr, "wadtool: unknown or malformed command\n");
        wad_free(&w);
        return 2;
    }
    wad_free(&w);
    return 0;
}
