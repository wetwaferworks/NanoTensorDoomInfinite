#include "pngw.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* CRC32 (PNG polynomial) and Adler32 (zlib trailer), table free. */
static unsigned long crc_table[256];
static int crc_table_done = 0;

static void make_crc_table(void)
{
    unsigned long c;
    int n, k;
    for (n = 0; n < 256; n++) {
        c = (unsigned long)n;
        for (k = 0; k < 8; k++)
            c = (c & 1) ? (0xEDB88320UL ^ (c >> 1)) : (c >> 1);
        crc_table[n] = c;
    }
    crc_table_done = 1;
}

static unsigned long png_crc(const unsigned char *buf, size_t len)
{
    unsigned long c = 0xFFFFFFFFUL;
    size_t i;
    if (!crc_table_done) make_crc_table();
    for (i = 0; i < len; i++)
        c = crc_table[(c ^ buf[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFUL;
}

static unsigned long adler32_of(const unsigned char *buf, size_t len)
{
    unsigned long a = 1, b = 0;
    size_t i;
    for (i = 0; i < len; i++) {
        a = (a + buf[i]) % 65521UL;
        b = (b + a) % 65521UL;
    }
    return (b << 16) | a;
}

static int write_u32(FILE *f, unsigned long v)
{
    unsigned char b[4];
    b[0] = (unsigned char)(v >> 24);
    b[1] = (unsigned char)(v >> 16);
    b[2] = (unsigned char)(v >> 8);
    b[3] = (unsigned char)(v);
    return fwrite(b, 1, 4, f) == 4 ? 0 : -1;
}

/* Write one PNG chunk: length, type, data, crc(type+data). */
static int write_chunk(FILE *f, const char *type, const unsigned char *data, size_t len)
{
    unsigned char *tc;
    unsigned long crc;
    if (write_u32(f, (unsigned long)len)) return -1;
    if (fwrite(type, 1, 4, f) != 4) return -1;
    if (len && fwrite(data, 1, len, f) != len) return -1;
    tc = (unsigned char *)malloc(len + 4);
    if (!tc) return -1;
    memcpy(tc, type, 4);
    if (len) memcpy(tc + 4, data, len);
    crc = png_crc(tc, len + 4);
    free(tc);
    return write_u32(f, crc);
}

int png_write(const char *path, const image *im)
{
    static const unsigned char sig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    FILE *f;
    unsigned char ihdr[13];
    unsigned char *raw;      /* scanlines with filter byte 0 per row */
    unsigned char *z;        /* zlib stream: header + stored blocks + adler */
    size_t rawlen, zcap, zp = 0, off;
    int x, y;

    f = fopen(path, "wb");
    if (!f) return -1;
    if (fwrite(sig, 1, 8, f) != 8) { fclose(f); return -1; }

    ihdr[0] = (unsigned char)(im->w >> 24);
    ihdr[1] = (unsigned char)(im->w >> 16);
    ihdr[2] = (unsigned char)(im->w >> 8);
    ihdr[3] = (unsigned char)(im->w);
    ihdr[4] = (unsigned char)(im->h >> 24);
    ihdr[5] = (unsigned char)(im->h >> 16);
    ihdr[6] = (unsigned char)(im->h >> 8);
    ihdr[7] = (unsigned char)(im->h);
    ihdr[8] = 8;  /* bit depth */
    ihdr[9] = 2;  /* color type RGB */
    ihdr[10] = 0; /* compression */
    ihdr[11] = 0; /* filter */
    ihdr[12] = 0; /* interlace */
    if (write_chunk(f, "IHDR", ihdr, 13)) { fclose(f); return -1; }

    rawlen = (size_t)im->h * ((size_t)im->w * 3u + 1u);
    raw = (unsigned char *)malloc(rawlen);
    if (!raw) { fclose(f); return -1; }
    for (y = 0; y < im->h; y++) {
        unsigned char *row = raw + (size_t)y * ((size_t)im->w * 3u + 1u);
        row[0] = 0; /* filter: none */
        for (x = 0; x < im->w; x++) {
            const unsigned char *s = im->rgb + ((size_t)y * (size_t)im->w + (size_t)x) * 3u;
            row[1 + x * 3 + 0] = s[0];
            row[1 + x * 3 + 1] = s[1];
            row[1 + x * 3 + 2] = s[2];
        }
    }

    /* zlib stream with stored blocks of at most 65535 bytes. */
    zcap = rawlen + (rawlen / 65535u + 1u) * 5u + 6u;
    z = (unsigned char *)malloc(zcap);
    if (!z) { free(raw); fclose(f); return -1; }
    z[zp++] = 0x78; /* CMF: deflate, 32K window */
    z[zp++] = 0x01; /* FLG: check bits, fastest */
    off = 0;
    if (rawlen == 0) {
        /* A valid zlib stream needs at least one final block. */
        z[zp++] = 1; /* BFINAL, BTYPE=00, LEN=0 */
        z[zp++] = 0;
        z[zp++] = 0;
        z[zp++] = 0xFF;
        z[zp++] = 0xFF;
    }
    while (off < rawlen) {
        size_t block = rawlen - off;
        int last;
        if (block > 65535u) block = 65535u;
        last = (off + block == rawlen);
        z[zp++] = (unsigned char)(last ? 1 : 0); /* BFINAL, BTYPE=00 */
        z[zp++] = (unsigned char)(block & 0xFF);
        z[zp++] = (unsigned char)((block >> 8) & 0xFF);
        z[zp++] = (unsigned char)(~block & 0xFF);
        z[zp++] = (unsigned char)(((~block) >> 8) & 0xFF);
        memcpy(z + zp, raw + off, block);
        zp += block;
        off += block;
    }
    {
        unsigned long ad = adler32_of(raw, rawlen);
        z[zp++] = (unsigned char)(ad >> 24);
        z[zp++] = (unsigned char)(ad >> 16);
        z[zp++] = (unsigned char)(ad >> 8);
        z[zp++] = (unsigned char)(ad);
    }
    if (write_chunk(f, "IDAT", z, zp)) { free(z); free(raw); fclose(f); return -1; }
    free(z);
    free(raw);
    if (write_chunk(f, "IEND", NULL, 0)) { fclose(f); return -1; }
    if (fclose(f) != 0) return -1;
    return 0;
}
