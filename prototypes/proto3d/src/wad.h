#ifndef WAD_H
#define WAD_H

/* Minimal reader for Doom WAD files, covering what the prototype
   needs: lump directory lookup, PLAYPAL, COLORMAP, Doom picture
   (patch) decoding, and TEXTURE1/PNAMES texture compositing. */

typedef struct {
    char name[9]; /* NUL terminated lump name */
    int offset;
    int size;
} lumpinfo;

typedef struct {
    int w, h;
    int leftoffset, topoffset;
    unsigned char *idx;   /* w*h palette indices */
    unsigned char *alpha; /* w*h, 1 = opaque, 0 = transparent */
} doom_pic;

typedef struct {
    int w, h;
    unsigned char *idx; /* w*h palette indices (opaque) */
} doom_tex;

typedef struct {
    unsigned char *data; /* whole file, owned */
    int datasize;
    int numlumps;
    lumpinfo *lumps;
    unsigned char palette[256 * 3]; /* PLAYPAL palette 0, RGB */
    unsigned char *colormap;        /* owned copy, levels*256 */
    int colormap_levels;
    /* texture directory, parsed from TEXTURE1 (and TEXTURE2 if any) */
    int ntextures;
    char (*texnames)[9];
} wadfile;

int wad_load(const char *path, wadfile *w);
void wad_free(wadfile *w);

/* Lump index by name (case insensitive), or -1. */
int wad_find(const wadfile *w, const char *name);
const unsigned char *wad_lump(const wadfile *w, int idx, int *size);

/* Decode a picture lump (patch or sprite) by name. Returns 0 on ok. */
int wad_decode_picture(const wadfile *w, const char *name, doom_pic *out);
void doom_pic_free(doom_pic *p);

/* Composite a wall texture by name from TEXTURE1 + PNAMES. 0 on ok. */
int wad_composite_texture(const wadfile *w, const char *name, doom_tex *out);
void doom_tex_free(doom_tex *t);

/* Texture size lookup without compositing. Returns 0 on ok. */
int wad_texture_size(const wadfile *w, const char *name, int *tw, int *th);

/* Average RGB color of a 64x64 flat lump, for flat floor/ceiling
   colors. Returns 0 on ok. */
int wad_flat_average(const wadfile *w, const char *name, unsigned char rgb[3]);

/* Map a palette index through a COLORMAP light level to RGB. */
void wad_shade(const wadfile *w, int level, unsigned char palidx,
               unsigned char rgb[3]);

#endif
