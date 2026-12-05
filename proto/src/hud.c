/* hud.c: see hud.h. Pure framebuffer drawing; no platform
   code, no dependencies beyond the image, game and WAD
   types. */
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
    { 'A', { 2, 5, 7, 5, 5 } }, { 'B', { 6, 5, 6, 5, 6 } },
    { 'C', { 7, 4, 4, 4, 7 } }, { 'D', { 6, 5, 5, 5, 6 } },
    { 'E', { 7, 4, 7, 4, 7 } }, { 'F', { 7, 4, 6, 4, 4 } },
    { 'G', { 7, 4, 5, 5, 7 } }, { 'H', { 5, 5, 7, 5, 5 } },
    { 'I', { 7, 2, 2, 2, 7 } }, { 'J', { 1, 1, 1, 5, 7 } },
    { 'K', { 5, 5, 6, 5, 5 } }, { 'L', { 4, 4, 4, 4, 7 } },
    { 'M', { 5, 7, 5, 5, 5 } }, { 'N', { 5, 7, 7, 5, 5 } },
    { 'O', { 7, 5, 5, 5, 7 } }, { 'P', { 7, 5, 7, 4, 4 } },
    { 'Q', { 7, 5, 5, 7, 1 } }, { 'R', { 7, 5, 6, 5, 5 } },
    { 'S', { 7, 4, 7, 1, 7 } }, { 'T', { 7, 2, 2, 2, 2 } },
    { 'U', { 5, 5, 5, 5, 7 } }, { 'V', { 5, 5, 5, 5, 2 } },
    { 'W', { 5, 5, 5, 7, 5 } }, { 'X', { 5, 5, 2, 5, 5 } },
    { 'Y', { 5, 5, 2, 2, 2 } }, { 'Z', { 7, 1, 2, 4, 7 } },
    { ':', { 0, 2, 0, 2, 0 } }, { '.', { 0, 0, 0, 0, 2 } },
    { '-', { 0, 0, 7, 0, 0 } }, { '/', { 1, 1, 2, 4, 4 } },
    { '+', { 0, 2, 7, 2, 0 } }, { ' ', { 0, 0, 0, 0, 0 } }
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

/* Draw one WAD picture at an integer scale, palette indices
   through PLAYPAL unshaded (light level 0), alpha tested.
   This is how the classic status bar art is drawn: raw, at
   the light it was authored in. */
static void fb_pic(image *fb, const wadfile *wad, const doom_pic *pic,
                   int x0, int y0, int scale)
{
    int x, y;
    for (y = 0; y < pic->h * scale; y++) {
        int sy = y0 + y;
        int ty;
        if (sy < 0 || sy >= fb->h) continue;
        ty = y / scale;
        for (x = 0; x < pic->w * scale; x++) {
            int sx = x0 + x;
            int tx;
            unsigned char c, rgb[3];
            if (sx < 0 || sx >= fb->w) continue;
            tx = x / scale;
            if (!pic->alpha[ty * pic->w + tx]) continue;
            c = pic->idx[ty * pic->w + tx];
            wad_shade(wad, 0, c, rgb);
            img_put(fb, sx, sy, rgb[0], rgb[1], rgb[2]);
        }
    }
}

/* ---------------------------------------------------------------- */
/* The ST* art                                                     */
/* ---------------------------------------------------------------- */

int hud_art_load(const wadfile *wad, hud_art_t *art)
{
    char name[32];
    int band, dir, d;
    memset(art, 0, sizeof(*art));
    if (wad_decode_picture(wad, "STBAR", &art->bar) != 0)
        return -1; /* no bar, no status bar */
    for (d = 0; d < 10; d++) {
        snprintf(name, sizeof(name), "STTNUM%d", d);
        art->has_digit[d] =
            wad_decode_picture(wad, name, &art->digit[d]) == 0;
        if (!art->has_digit[d]) return -1;
    }
    art->has_prcnt = wad_decode_picture(wad, "STTPRCNT", &art->prcnt) == 0;
    art->has_keyicon = wad_decode_picture(wad, "STKEYS0", &art->keyicon) == 0;
    art->has_face_kill =
        wad_decode_picture(wad, "STFKILL0", &art->face_kill) == 0;
    for (band = 0; band < 5; band++)
        for (dir = 0; dir < 3; dir++) {
            snprintf(name, sizeof(name), "STFST%d%d", band, dir);
            art->has_face[band][dir] =
                wad_decode_picture(wad, name, &art->face[band][dir]) == 0;
        }
    art->ok = 1;
    return 0;
}

void hud_art_free(hud_art_t *art)
{
    int band, dir, d;
    doom_pic_free(&art->bar);
    doom_pic_free(&art->face_kill);
    doom_pic_free(&art->prcnt);
    doom_pic_free(&art->keyicon);
    for (d = 0; d < 10; d++)
        if (art->has_digit[d]) doom_pic_free(&art->digit[d]);
    for (band = 0; band < 5; band++)
        for (dir = 0; dir < 3; dir++)
            if (art->has_face[band][dir])
                doom_pic_free(&art->face[band][dir]);
    memset(art, 0, sizeof(*art));
}

int hud_bar_height(const hud_art_t *art)
{
    return (art && art->ok) ? 64 : 26;
}

/* One tall red number, right-aligned so its ink ends at
   right_x (framebuffer pixels). With percent != 0 the
   percent sign follows the digits, its own ink ending at
   right_x. All metrics come from the loaded pics, never
   from constants: a digit cell is the STTNUM pic's width,
   and the advance is the cell plus a one-unit gap, which
   is the spacing the classic bar's wells are built around
   (see hud_draw_bar for the measured geometry). */
static void draw_tall(image *fb, const wadfile *wad,
                      const hud_art_t *art, int value,
                      int right_x, int y, int percent)
{
    char buf[16];
    int n, i, end = right_x;
    int dw = art->digit[0].w, adv = (dw + 1) * 2;
    if (value < 0) value = 0;
    snprintf(buf, sizeof(buf), "%d", value);
    n = (int)strlen(buf);
    if (percent && art->has_prcnt) {
        fb_pic(fb, wad, &art->prcnt, right_x - art->prcnt.w * 2, y, 2);
        end = right_x - adv;
    }
    for (i = n - 1; i >= 0; i--) {
        int d = buf[i] - '0';
        end -= dw * 2;
        if (d >= 0 && d <= 9 && art->has_digit[d])
            fb_pic(fb, wad, &art->digit[d], end, y, 2);
        end -= 2;
    }
}

/* The debug strip, shared by both HUD forms and always at
   the TOP of the screen (JD's order, Dec 4, 2026, late):
   the build stamp at the top left, level and deaths at the
   top right, each with a one-pixel dark shadow so it stays
   readable over bright walls. Nothing debug-related is
   drawn at the bottom of the screen anymore. */
static void hud_draw_debug(image *fb, const game_t *g,
                           const char *stamp)
{
    char buf[40];
    int W = fb->w;
    if (stamp) {
        fb_text_s(fb, 7, 6, stamp, 1, 16, 16, 16);
        fb_text_s(fb, 6, 5, stamp, 1, 200, 198, 188);
    }
    snprintf(buf, sizeof(buf), "LV %d", g->level_no);
    fb_text_s(fb, W - 5 - 5 * (int)strlen(buf), 6, buf, 1, 16, 16, 16);
    fb_text_s(fb, W - 6 - 5 * (int)strlen(buf), 5, buf, 1, 200, 198, 188);
    snprintf(buf, sizeof(buf), "DEATHS %d", g->deaths);
    fb_text_s(fb, W - 5 - 5 * (int)strlen(buf), 15, buf, 1, 16, 16, 16);
    fb_text_s(fb, W - 6 - 5 * (int)strlen(buf), 14, buf, 1, 200, 198, 188);
}

/* The status bar: STBAR across the bottom at 2x (the classic
   bar is 320x32 at 320x200; our frame is 640x400), the face
   in its recess, and the tall red numbers in the wells the
   bar art was drawn around.
 *
 * The placement is DERIVED, not eyeballed (measured from
 * Freedoom's STBAR with a bench probe, Dec 4, 2026; the
 * classic layout Freedoom's art mirrors). In the bar's own
 * 320x32 space, the panel interiors are:
 *   AMMO well    x 1..44    (divider at 45)
 *   HEALTH well  x 46..104  (divider at 105)
 *   FRAGS panel  x 106..140 (the face recess frame at 141)
 *   face recess  x 145..174 (frame dividers 141..144, 175..177)
 *   ARMOR well   x 178..235 (divider at 236)
 *   key column   x 237..247 (the arms grid follows)
 * The labels baked into the art sit under their wells (AMMO
 * at x 8..35, HEALTH at 55..91, FRAGS at 109..138), and the
 * number row is y 3..18, above the label strip: the classic
 * ST_AMMOY/ST_HEALTHY/ST_ARMORY all sit 3 px below the bar's
 * top edge. So, in the frame's 640 space (everything x2):
 *   AMMO    digits end at x 88   (the well's right edge)
 *   HEALTH  percent ends at x 208, digits one advance left
 *   ARMOR   percent ends at x 470, digits one advance left
 *   numbers all at bar top + 6
 * The face hangs on the classic anchor (143, bar top) by
 * its own patch offsets: a pic is placed so the point its
 * leftoffset/topoffset names lands on the anchor, which for
 * Freedoom's STFST (offsets -5,-2) puts the 24 px face at
 * x 148..171, centered in the recess (145..174). The key
 * icon takes the classic blue-key slot (239, 3). */
static void hud_draw_bar(image *fb, const game_t *g,
                         const wadfile *wad, const hud_art_t *art,
                         int grimace, unsigned long anim,
                         const char *stamp)
{
    int W = fb->w, H = fb->h;
    int top = H - 64;
    int band, phase, dir;
    const doom_pic *face = NULL;
    int x;

    /* bar background, tiled if the frame is wider than 640 */
    for (x = 0; x < W; x += 640)
        fb_pic(fb, wad, &art->bar, x, top, 2);

    /* the face: five health bands, bloodier as health falls
       (Doom's own thresholds), a glance cycle on the frame
       counter (front, left, front, right, about 0.2 s per
       phase at 30 fps), and the grimace while a recent hit
       is still fresh. The direction a hit came FROM is not
       shown: the game reports damage without a direction,
       and inventing one would be a lie in the HUD. Placed
       by patch offsets on the classic anchor, above. */
    band = g->health >= 80 ? 0 : g->health >= 60 ? 1 :
           g->health >= 40 ? 2 : g->health >= 20 ? 3 : 4;
    phase = (int)((anim / 6) % 4);
    dir = phase == 1 ? 1 : phase == 3 ? 2 : 0;
    if (grimace && art->has_face_kill)
        face = &art->face_kill;
    else if (art->has_face[band][dir])
        face = &art->face[band][dir];
    else if (art->has_face[band][0])
        face = &art->face[band][0];
    if (face)
        fb_pic(fb, wad, face, (143 - face->leftoffset) * 2,
               top + (0 - face->topoffset) * 2, 2);

    /* tall red numbers in their wells: AMMO left, HEALTH
       left of the face, ARMOR right of the face (the
       classic field order) */
    draw_tall(fb, wad, art, g->ammo, 88, top + 6, 0);
    draw_tall(fb, wad, art, g->health, 208, top + 6, 1);
    draw_tall(fb, wad, art, g->armor, 470, top + 6, 1);

    /* the key, in the key column right of the armor well,
       when held: the classic blue-key slot */
    if (g->has_key && art->has_keyicon)
        fb_pic(fb, wad, &art->keyicon, 478, top + 6, 2);

    /* level, deaths and the build stamp: the debug strip,
       at the top of the screen */
    hud_draw_debug(fb, g, stamp);
}

/* The fallback bar (a WAD with no ST* art): one row of
   vitals in a 26 px strip (health bar and number, ammo,
   armor, key). Level, deaths and the build stamp live in
   the shared debug strip at the top of the screen, as in
   the status bar form. */
static void hud_draw_fallback(image *fb, const game_t *g,
                              const char *stamp)
{
    char buf[48];
    unsigned char hr, hg, hb;
    int W = fb->w, H = fb->h;
    /* bar background */
    fb_rect(fb, 0, H - 26, W, 26, 12, 12, 16);
    /* health bar: 100 px wide at full health */
    fb_rect(fb, 8, H - 18, 104, 10, 60, 60, 60);
    if (g->health > 50)      { hr = 70;  hg = 200; hb = 70; }
    else if (g->health > 25) { hr = 220; hg = 200; hb = 60; }
    else                     { hr = 220; hg = 60;  hb = 50; }
    if (g->health > 0)
        fb_rect(fb, 10, H - 16, g->health, 6, hr, hg, hb);
    snprintf(buf, sizeof(buf), "HP %d", g->health);
    fb_text(fb, 120, H - 18, buf, 230, 230, 230);
    /* ammo and armor (Phase C) */
    snprintf(buf, sizeof(buf), "AMMO %d", g->ammo);
    fb_text(fb, 196, H - 18, buf, 230, 230, 230);
    snprintf(buf, sizeof(buf), "ARM %d", g->armor);
    fb_text(fb, 288, H - 18, buf, 230, 230, 230);
    /* key indicator: filled gold box with the key, hollow without */
    fb_text(fb, 364, H - 18, "KEY", 230, 230, 230);
    if (g->has_key)
        fb_rect(fb, 396, H - 18, 10, 10, 240, 200, 60);
    else {
        fb_rect(fb, 396, H - 18, 10, 1, 120, 120, 120);
        fb_rect(fb, 396, H - 9, 10, 1, 120, 120, 120);
        fb_rect(fb, 396, H - 18, 1, 10, 120, 120, 120);
        fb_rect(fb, 405, H - 18, 1, 10, 120, 120, 120);
    }
    /* the debug strip: stamp top left, level and deaths
       top right */
    hud_draw_debug(fb, g, stamp);
}

void hud_draw(image *fb, const game_t *g, const wadfile *wad,
              const hud_art_t *art, int grimace,
              unsigned long anim, const char *stamp)
{
    if (art && art->ok)
        hud_draw_bar(fb, g, wad, art, grimace, anim, stamp);
    else
        hud_draw_fallback(fb, g, stamp);
}

/* "LEVEL N" across the upper view, on a dark plate. Drawn by
   the interactive front ends for about two seconds whenever a
   level starts, so a chained transition never arrives without
   an announcement. Presentation only: the headless front ends
   never call this, and nothing about it reaches the event
   log. */
void hud_draw_text(image *fb, int x, int y, const char *s,
                   int scale, unsigned char r, unsigned char g,
                   unsigned char b)
{
    fb_text_s(fb, x, y, s, scale, r, g, b);
}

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
