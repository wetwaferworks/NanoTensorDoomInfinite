#include "img.h"
#include <stdlib.h>
#include <string.h>

image *img_new(int w, int h)
{
    image *im = (image *)malloc(sizeof(image));
    if (!im) return NULL;
    im->w = w;
    im->h = h;
    im->rgb = (unsigned char *)calloc((size_t)w * (size_t)h * 3u, 1);
    if (!im->rgb) { free(im); return NULL; }
    return im;
}

void img_free(image *im)
{
    if (!im) return;
    free(im->rgb);
    free(im);
}

void img_fill(image *im, unsigned char r, unsigned char g, unsigned char b)
{
    long i, n = (long)im->w * (long)im->h;
    for (i = 0; i < n; i++) {
        im->rgb[i * 3 + 0] = r;
        im->rgb[i * 3 + 1] = g;
        im->rgb[i * 3 + 2] = b;
    }
}

void img_put(image *im, int x, int y, unsigned char r, unsigned char g, unsigned char b)
{
    unsigned char *p;
    if (x < 0 || y < 0 || x >= im->w || y >= im->h) return;
    p = im->rgb + ((size_t)y * (size_t)im->w + (size_t)x) * 3u;
    p[0] = r; p[1] = g; p[2] = b;
}
