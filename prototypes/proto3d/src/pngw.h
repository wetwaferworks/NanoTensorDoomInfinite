#ifndef PNGW_H
#define PNGW_H

#include "img.h"

/* Write an RGB image as a PNG file. Self contained: the IDAT stream is
   a zlib stream made of stored (uncompressed) deflate blocks, so the
   encoder needs no external library. Returns 0 on success. */
int png_write(const char *path, const image *im);

#endif
