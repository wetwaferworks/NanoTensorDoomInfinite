#include "wad.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

static int rd16(const unsigned char *p)
{
    return (int)(p[0] | (p[1] << 8));
}

static int rd16s(const unsigned char *p)
{
    int v = rd16(p);
    return v > 32767 ? v - 65536 : v;
}

static long rd32(const unsigned char *p)
{
    return (long)((unsigned long)p[0] | ((unsigned long)p[1] << 8) |
                  ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24));
}

static void name_copy(char dst[9], const char *src)
{
    int i;
    for (i = 0; i < 8 && src[i]; i++)
        dst[i] = (char)toupper((unsigned char)src[i]);
    dst[i] = 0;
}

static void lump_name_copy(char dst[9], const unsigned char *src)
{
    int i;
    for (i = 0; i < 8 && src[i]; i++)
        dst[i] = (char)toupper(src[i]);
    dst[i] = 0;
}

int wad_find(const wadfile *w, const char *name)
{
    char want[9];
    int i;
    name_copy(want, name);
    /* search from the end: later lumps override earlier ones */
    for (i = w->numlumps - 1; i >= 0; i--)
        if (strcmp(w->lumps[i].name, want) == 0)
            return i;
    return -1;
}

const unsigned char *wad_lump(const wadfile *w, int idx, int *size)
{
    if (idx < 0 || idx >= w->numlumps) return NULL;
    if (size) *size = w->lumps[idx].size;
    return w->data + w->lumps[idx].offset;
}

/* Parse one TEXTUREx lump, appending names to the texture directory. */
static void parse_texture_lump(wadfile *w, const unsigned char *tl, int size)
{
    long ntex, i;
    const unsigned char *offs;
    if (size < 4) return;
    ntex = rd32(tl);
    if (4 + ntex * 4 > size) ntex = (size - 4) / 4;
    offs = tl + 4;
    for (i = 0; i < ntex; i++) {
        long off = rd32(offs + i * 4);
        char (*grown)[9];
        if (off + 22 > size) continue;
        grown = (char (*)[9])realloc(w->texnames,
                                     sizeof(char[9]) * (size_t)(w->ntextures + 1));
        if (!grown) return;
        w->texnames = grown;
        lump_name_copy(w->texnames[w->ntextures], tl + off);
        w->ntextures++;
    }
}

int wad_load(const char *path, wadfile *w)
{
    FILE *f;
    long fsize;
    int i, dirofs, idx, sz;
    const unsigned char *p;

    memset(w, 0, sizeof(*w));
    f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    fsize = ftell(f);
    fseek(f, 0, SEEK_SET);
    w->data = (unsigned char *)malloc((size_t)fsize);
    if (!w->data) { fclose(f); return -1; }
    if (fread(w->data, 1, (size_t)fsize, f) != (size_t)fsize) {
        fclose(f); free(w->data); w->data = NULL; return -1;
    }
    fclose(f);
    w->datasize = (int)fsize;

    if (fsize < 12 || (memcmp(w->data, "IWAD", 4) != 0 &&
                       memcmp(w->data, "PWAD", 4) != 0)) {
        free(w->data); w->data = NULL; return -1;
    }
    /* Validate the directory against the file size before trusting
       any of it: a malformed WAD must not send us out of bounds. */
    {
        long nl = rd32(w->data + 4);
        long dofs = rd32(w->data + 8);
        if (nl < 0 || nl > 1000000 || dofs < 12 || dofs + nl * 16 > fsize) {
            free(w->data); w->data = NULL; return -1;
        }
        w->numlumps = (int)nl;
        dirofs = (int)dofs;
    }
    w->lumps = (lumpinfo *)calloc((size_t)w->numlumps, sizeof(lumpinfo));
    if (!w->lumps) { free(w->data); w->data = NULL; return -1; }
    for (i = 0; i < w->numlumps; i++) {
        const unsigned char *e = w->data + dirofs + i * 16;
        long off = rd32(e), szl = rd32(e + 4);
        /* Clamp every lump to the file so later decoders can trust
           the size they are handed. */
        if (off < 0) off = 0;
        if (off > fsize) off = fsize;
        if (szl < 0) szl = 0;
        if (off + szl > fsize) szl = fsize - off;
        w->lumps[i].offset = (int)off;
        w->lumps[i].size = (int)szl;
        lump_name_copy(w->lumps[i].name, e + 8);
    }

    /* PLAYPAL: palette 0 is the normal one. */
    idx = wad_find(w, "PLAYPAL");
    p = wad_lump(w, idx, &sz);
    if (p && sz >= 256 * 3)
        memcpy(w->palette, p, 256 * 3);

    /* COLORMAP: 256 indices per light level, brightest first. */
    idx = wad_find(w, "COLORMAP");
    p = wad_lump(w, idx, &sz);
    if (p && sz >= 256) {
        w->colormap_levels = sz / 256;
        w->colormap = (unsigned char *)malloc((size_t)sz);
        if (w->colormap) memcpy(w->colormap, p, (size_t)sz);
    }

    /* Texture directory. */
    idx = wad_find(w, "TEXTURE1");
    p = wad_lump(w, idx, &sz);
    if (p) parse_texture_lump(w, p, sz);
    idx = wad_find(w, "TEXTURE2");
    p = wad_lump(w, idx, &sz);
    if (p) parse_texture_lump(w, p, sz);
    return 0;
}

void wad_free(wadfile *w)
{
    free(w->data);
    free(w->lumps);
    free(w->colormap);
    free(w->texnames);
    memset(w, 0, sizeof(*w));
}

int wad_decode_picture(const wadfile *w, const char *name, doom_pic *out)
{
    int idx, sz, x;
    const unsigned char *p;
    memset(out, 0, sizeof(*out));
    idx = wad_find(w, name);
    p = wad_lump(w, idx, &sz);
    if (!p || sz < 8) return -1;
    out->w = rd16s(p);
    out->h = rd16s(p + 2);
    out->leftoffset = rd16s(p + 4);
    out->topoffset = rd16s(p + 6);
    if (out->w <= 0 || out->h <= 0 || out->w > 4096 || out->h > 4096) return -1;
    /* The column offset table itself must fit inside the lump. */
    if (sz < 8 + out->w * 4) return -1;
    out->idx = (unsigned char *)calloc((size_t)out->w * (size_t)out->h, 1);
    out->alpha = (unsigned char *)calloc((size_t)out->w * (size_t)out->h, 1);
    if (!out->idx || !out->alpha) { doom_pic_free(out); return -1; }
    for (x = 0; x < out->w; x++) {
        long cofs = rd32(p + 8 + x * 4);
        const unsigned char *col;
        if (cofs < 0 || cofs >= sz) continue;
        col = p + cofs;
        for (;;) {
            int top, len, i;
            if (col >= p + sz) break;
            top = *col++;
            if (top == 0xFF) break;
            if (col >= p + sz) break;
            len = *col++;
            col++; /* pad byte before the post data */
            for (i = 0; i < len; i++) {
                int y = top + i;
                if (col < p + sz && y >= 0 && y < out->h) {
                    out->idx[y * out->w + x] = *col;
                    out->alpha[y * out->w + x] = 1;
                }
                col++;
            }
            col++; /* pad byte after the post data */
        }
    }
    return 0;
}

void doom_pic_free(doom_pic *p)
{
    free(p->idx);
    free(p->alpha);
    p->idx = p->alpha = NULL;
}

/* Find a texture definition inside TEXTURE1/TEXTURE2. On success
   returns a pointer to the definition and optionally reports the
   texture size, the definition's offset within its lump, and the
   lump size (the compositor needs both for bounds checking). */
static const unsigned char *find_texture_def(const wadfile *w, const char *name,
                                             int *tw, int *th,
                                             long *def_off, int *lump_size)
{
    static const char *lumpnames[2] = { "TEXTURE1", "TEXTURE2" };
    char want[9];
    int li;
    name_copy(want, name);
    for (li = 0; li < 2; li++) {
        int idx, sz;
        const unsigned char *tl;
        long ntex, i;
        idx = wad_find(w, lumpnames[li]);
        tl = wad_lump(w, idx, &sz);
        if (!tl || sz < 4) continue;
        ntex = rd32(tl);
        if (4 + ntex * 4 > sz) ntex = (sz - 4) / 4;
        for (i = 0; i < ntex; i++) {
            long off = rd32(tl + 4 + i * 4);
            char nm[9];
            if (off + 22 > sz) continue;
            lump_name_copy(nm, tl + off);
            if (strcmp(nm, want) == 0) {
                if (tw) *tw = rd16s(tl + off + 12);
                if (th) *th = rd16s(tl + off + 14);
                if (def_off) *def_off = off;
                if (lump_size) *lump_size = sz;
                return tl + off;
            }
        }
    }
    return NULL;
}

int wad_texture_size(const wadfile *w, const char *name, int *tw, int *th)
{
    return find_texture_def(w, name, tw, th, NULL, NULL) ? 0 : -1;
}

int wad_composite_texture(const wadfile *w, const char *name, doom_tex *out)
{
    const unsigned char *def;
    int tw = 0, th = 0, npatch, pi;
    int pidx_lump, psz, pcount;
    long doff = 0;
    int lsz = 0;
    const unsigned char *pn;
    memset(out, 0, sizeof(*out));
    def = find_texture_def(w, name, &tw, &th, &doff, &lsz);
    if (!def || tw <= 0 || th <= 0 || tw > 4096 || th > 4096) return -1;
    npatch = rd16s(def + 20);
    /* The patch list must fit in what is left of the TEXTURE lump. */
    {
        long maxpatch = (lsz - doff - 22) / 10;
        if (npatch > maxpatch) npatch = (int)maxpatch;
        if (npatch < 0) npatch = 0;
    }
    out->w = tw;
    out->h = th;
    out->idx = (unsigned char *)calloc((size_t)tw * (size_t)th, 1);
    if (!out->idx) return -1;

    pidx_lump = wad_find(w, "PNAMES");
    pn = wad_lump(w, pidx_lump, &psz);
    if (!pn || psz < 4) { doom_tex_free(out); return -1; }
    pcount = (int)rd32(pn);
    /* The PNAMES table itself must fit inside its lump. */
    if (4 + (long)pcount * 8 > psz) pcount = (psz - 4) / 8;
    if (pcount < 0) pcount = 0;

    for (pi = 0; pi < npatch; pi++) {
        const unsigned char *pe = def + 22 + pi * 10;
        int ox = rd16s(pe), oy = rd16s(pe + 2), pnum = rd16s(pe + 4);
        char pname[9];
        doom_pic pic;
        int x, y;
        if (pnum < 0 || pnum >= pcount) continue;
        lump_name_copy(pname, pn + 4 + pnum * 8);
        if (wad_decode_picture(w, pname, &pic) != 0) continue;
        for (y = 0; y < pic.h; y++) {
            int dy = oy + y;
            if (dy < 0 || dy >= th) continue;
            for (x = 0; x < pic.w; x++) {
                int dx = ox + x;
                if (dx < 0 || dx >= tw) continue;
                if (pic.alpha[y * pic.w + x])
                    out->idx[dy * tw + dx] = pic.idx[y * pic.w + x];
            }
        }
        doom_pic_free(&pic);
    }
    return 0;
}

void doom_tex_free(doom_tex *t)
{
    free(t->idx);
    t->idx = NULL;
}

int wad_flat_average(const wadfile *w, const char *name, unsigned char rgb[3])
{
    int idx, sz, i;
    const unsigned char *p;
    unsigned long r = 0, g = 0, b = 0;
    idx = wad_find(w, name);
    p = wad_lump(w, idx, &sz);
    if (!p || sz < 64 * 64) return -1;
    for (i = 0; i < 64 * 64; i++) {
        r += w->palette[p[i] * 3 + 0];
        g += w->palette[p[i] * 3 + 1];
        b += w->palette[p[i] * 3 + 2];
    }
    rgb[0] = (unsigned char)(r / (64 * 64));
    rgb[1] = (unsigned char)(g / (64 * 64));
    rgb[2] = (unsigned char)(b / (64 * 64));
    return 0;
}

void wad_shade(const wadfile *w, int level, unsigned char palidx,
               unsigned char rgb[3])
{
    unsigned char mapped = palidx;
    if (w->colormap && w->colormap_levels > 0) {
        if (level < 0) level = 0;
        if (level > w->colormap_levels - 1) level = w->colormap_levels - 1;
        mapped = w->colormap[level * 256 + palidx];
    }
    rgb[0] = w->palette[mapped * 3 + 0];
    rgb[1] = w->palette[mapped * 3 + 1];
    rgb[2] = w->palette[mapped * 3 + 2];
}
