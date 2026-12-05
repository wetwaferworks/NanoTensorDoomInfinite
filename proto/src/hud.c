/* hud.c: see hud.h. Pure framebuffer drawing; no platform
   code, no dependencies beyond the image and game types. */
#include <stdio.h>
#include <string.h>
#include "hud.h"

static void fb_rect(image *fb, int x, int y, int w, int h,
                    unsigned char r, unsigned char g, unsigned char b)
{
    int xx, yy;
    for (yy = y; yy < y + h; yy++) {
        if (yy < 0 || yy >= fb->h) continue;
        for (xx = x; xx < x + w; xx++) {
            if (xx < 0 || xx >= fb->w) continue;
            img_put(fb, xx, yy, r, g, b);
        }
    }
}

/* 3x5 glyphs, rows top to bottom, bits 2..0 left to right. */
typedef struct { char ch; unsigned char rows[5]; } glyph_t;
static const glyph_t GLYPHS[] = {
    { '0', { 7, 5, 5, 5, 7 } }, { '1', { 2, 6, 2, 2, 7 } },
    { '2', { 7, 1, 7, 4, 7 } }, { '3', { 7, 1, 7, 1, 7 } },
    { '4', { 5, 5, 7, 1, 1 } }, { '5', { 7, 4, 7, 1, 7 } },
    { '6', { 7, 4, 7, 5, 7 } }, { '7', { 7, 1, 2, 2, 2 } },
    { '8', { 7, 5, 7, 5, 7 } }, { '9', { 7, 5, 7, 1, 7 } },
    { 'A', { 2, 5, 7, 5, 5 } }, { 'D', { 6, 5, 5, 5, 6 } },
    { 'E', { 7, 4, 7, 4, 7 } }, { 'H', { 5, 5, 7, 5, 5 } },
    { 'K', { 5, 5, 6, 5, 5 } }, { 'L', { 4, 4, 4, 4, 7 } },
    { 'M', { 5, 7, 5, 5, 5 } }, { 'O', { 7, 5, 5, 5, 7 } },
    { 'P', { 7, 5, 7, 4, 4 } }, { 'R', { 7, 5, 6, 5, 5 } },
    { 'S', { 7, 4, 7, 1, 7 } }, { 'T', { 7, 2, 2, 2, 2 } },
    { 'V', { 5, 5, 5, 5, 2 } }, { 'Y', { 5, 5, 2, 2, 2 } },
    { ':', { 0, 2, 0, 2, 0 } }, { ' ', { 0, 0, 0, 0, 0 } }
};

#define HUD_SCALE 2
#define HUD_ADV (3 * HUD_SCALE + 2)

static void fb_text_s(image *fb, int x, int y, const char *s, int scale,
                      unsigned char r, unsigned char g, unsigned char b)
{
    int cx = x;
    int adv = 3 * scale + 2;
    for (; *s; s++) {
        const glyph_t *gl = NULL;
        size_t i;
        int row, col;
        for (i = 0; i < sizeof(GLYPHS) / sizeof(GLYPHS[0]); i++)
            if (GLYPHS[i].ch == *s) { gl = &GLYPHS[i]; break; }
        if (!gl) gl = &GLYPHS[sizeof(GLYPHS) / sizeof(GLYPHS[0]) - 1];
        for (row = 0; row < 5; row++)
            for (col = 0; col < 3; col++)
                if (gl->rows[row] & (4 >> col))
                    fb_rect(fb, cx + col * scale, y + row * scale,
                            scale, scale, r, g, b);
        cx += adv;
    }
}

static void fb_text(image *fb, int x, int y, const char *s,
                    unsigned char r, unsigned char g, unsigned char b)
{
    fb_text_s(fb, x, y, s, HUD_SCALE, r, g, b);
}

/* Two rows in a 26 px bar. Row 1: health bar and number, ammo,
   armor, key. Row 2: level and deaths. */
void hud_draw(image *fb, const game_t *g)
{
    char buf[32];
    unsigned char hr, hg, hb;
    int W = fb->w, H = fb->h;
    /* bar background */
    fb_rect(fb, 0, H - 26, W, 26, 12, 12, 16);
    /* health bar: 100 px wide at full health */
    fb_rect(fb, 8, H - 24, 104, 10, 60, 60, 60);
    if (g->health > 50)      { hr = 70;  hg = 200; hb = 70; }
    else if (g->health > 25) { hr = 220; hg = 200; hb = 60; }
    else                     { hr = 220; hg = 60;  hb = 50; }
    if (g->health > 0)
        fb_rect(fb, 10, H - 22, g->health, 6, hr, hg, hb);
    snprintf(buf, sizeof(buf), "HP %d", g->health);
    fb_text(fb, 120, H - 24, buf, 230, 230, 230);
    /* ammo and armor (Phase C) */
    snprintf(buf, sizeof(buf), "AMMO %d", g->ammo);
    fb_text(fb, 196, H - 24, buf, 230, 230, 230);
    snprintf(buf, sizeof(buf), "ARM %d", g->armor);
    fb_text(fb, 288, H - 24, buf, 230, 230, 230);
    /* key indicator: filled gold box with the key, hollow without */
    fb_text(fb, 364, H - 24, "KEY", 230, 230, 230);
    if (g->has_key)
        fb_rect(fb, 396, H - 24, 10, 10, 240, 200, 60);
    else {
        fb_rect(fb, 396, H - 24, 10, 1, 120, 120, 120);
        fb_rect(fb, 396, H - 15, 10, 1, 120, 120, 120);
        fb_rect(fb, 396, H - 24, 1, 10, 120, 120, 120);
        fb_rect(fb, 405, H - 24, 1, 10, 120, 120, 120);
    }
    /* level and deaths */
    snprintf(buf, sizeof(buf), "LV %d", g->level_no);
    fb_text(fb, 8, H - 12, buf, 230, 230, 230);
    snprintf(buf, sizeof(buf), "DEATHS %d", g->deaths);
    fb_text(fb, 120, H - 12, buf, 230, 230, 230);
}

/* "LEVEL N" across the upper view, on a dark plate. Drawn by
   the interactive front ends for about two seconds whenever a
   level starts, so a chained transition never arrives without
   an announcement. Presentation only: the headless front ends
   never call this, and nothing about it reaches the event
   log. */
void hud_draw_banner(image *fb, int level_no)
{
    char buf[32];
    const int scale = 6;
    int adv = 3 * scale + 4;
    int tw, th = 5 * scale;
    int x, y;
    snprintf(buf, sizeof(buf), "LEVEL %d", level_no);
    tw = adv * (int)strlen(buf) - 4;
    x = (fb->w - tw) / 2;
    y = fb->h / 5;
    fb_rect(fb, x - 14, y - 10, tw + 28, th + 20, 10, 10, 14);
    fb_text_s(fb, x, y, buf, scale, 240, 220, 120);
}
