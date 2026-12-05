#ifndef IMG_H
#define IMG_H

/* Simple RGB image buffer shared by the PNG writer, the WAD picture
   decoder (via palette expansion) and the raycaster framebuffer. */
typedef struct {
    int w, h;
    unsigned char *rgb; /* w*h*3, row major, top row first */
} image;

image *img_new(int w, int h);
void img_free(image *im);
void img_fill(image *im, unsigned char r, unsigned char g, unsigned char b);
void img_put(image *im, int x, int y, unsigned char r, unsigned char g, unsigned char b);

#endif
