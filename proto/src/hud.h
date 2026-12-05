/* hud.h: the heads-up display, shared by every interactive
   front end (Win32 and X11). Two forms:
 *
 * The status bar (the requirement): a strip across the
 * bottom of the screen in the WAD's own texture language,
 * modeled on Doom's classic status bar. The bar background,
 * the tall red digits, the percent sign, the key icon and
 * the hero's face all come from the WAD's ST* lumps (STBAR,
 * STTNUM, STTPRCNT, STKEYS, STFST and friends; Freedoom
 * ships the full set). The face sits in its recess in the
 * center: it bloodies through five health bands as health
 * falls, glances left and right on a fixed cycle, and
 * grimaces (STFKILL0) just after the player takes damage.
 * Big red numerals for AMMO, HEALTH and ARMOR stand in the
 * wells the bar art was drawn around (the placement is
 * derived from the STBAR lump's own panel geometry; see
 * hud.c), and the key icon takes the classic key slot when
 * the key is held. The debug readouts (the build stamp,
 * level and deaths) live at the TOP of the screen, stamp
 * at the left, level and deaths at the right: nothing
 * debug-related is drawn at the bottom.
 *
 * The fallback (when a WAD carries no ST* art): the older
 * drawn bar, flat colors and the built-in glyph font, one
 * row of vitals; the debug readouts sit at the top of the
 * screen exactly as in the status bar form.
 *
 * Presentation only: the headless front ends never draw the
 * HUD, and nothing here reaches the event log. */
#ifndef DOOM_HUD_H
#define DOOM_HUD_H

#include "img.h"
#include "game.h"
#include "wad.h"

/* The decoded ST* art for one WAD. Loaded once by the front
   ends at startup; the level never changes it. */
typedef struct {
    doom_pic bar;          /* STBAR: the bar background */
    doom_pic face[5][3];   /* STFST<band><dir>: band = health
                              (0 healthiest), dir = 0 front,
                              1 left glance, 2 right glance */
    int has_face[5][3];
    doom_pic face_kill;    /* STFKILL0: the damage grimace */
    int has_face_kill;
    doom_pic digit[10];    /* STTNUM0..9: tall red digits */
    int has_digit[10];
    doom_pic prcnt;        /* STTPRCNT */
    int has_prcnt;
    doom_pic keyicon;      /* STKEYS0: the blue keycard */
    int has_keyicon;
    int ok;                /* bar and digits decoded: the
                              status bar can be drawn */
} hud_art_t;

/* Decode the ST* art from a WAD. Returns 0 when the status
   bar can be drawn (art->ok set); a WAD without the lumps
   leaves art->ok clear and hud_draw falls back. */
int hud_art_load(const wadfile *wad, hud_art_t *art);
void hud_art_free(hud_art_t *art);

/* Height of the bar hud_draw will paint, in framebuffer
   pixels: the front ends rest the weapon view model on top
   of it, the way the classic view sits above its bar. */
int hud_bar_height(const hud_art_t *art);

/* Draw the HUD into fb. grimace != 0 shows the damage face
   while it lasts (the front ends hold it for a few frames
   after EV_DAMAGE). anim is the front end's rendered-frame
   counter and drives the face's glance cycle. stamp is the
   build identification line (game, renderer, sim rate,
   build), or NULL. */
void hud_draw(image *fb, const game_t *g, const wadfile *wad,
              const hud_art_t *art, int grimace,
              unsigned long anim, const char *stamp);

/* Draw the "LEVEL N" banner. Presentation only; the
   interactive front ends show it briefly at each level
   start. Never called by the headless front ends, so it
   cannot reach the canonical event log. */
void hud_draw_banner(image *fb, int level_no);

/* Draw text in the built-in 3x5 glyph font (uppercase, digits
   and a few marks; anything else draws as a space), `scale`
   framebuffer pixels per glyph pixel. The launch menu uses
   it as its last-resort font, under the WAD's patches and
   STCFN font. */
void hud_draw_text(image *fb, int x, int y, const char *s,
                   int scale, unsigned char r, unsigned char g,
                   unsigned char b);

#endif
