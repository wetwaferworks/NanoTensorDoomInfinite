/* menu.h - the launch menu (Dec 4, 2026, the menu round).
 *
 * JD's direction: the game opens on a menu that emulates
 * Doom's own menu as closely as the loaded WAD allows,
 * because the WAD is the wardrobe: the title picture, the
 * M_DOOM banner, the entry patches and the animated skull
 * cursor all come from whichever WAD is loaded, and the
 * title music plays while it is up. Where a lump is missing
 * the menu degrades in steps (menu patch, then the WAD's
 * STCFN font, then the HUD's built-in glyph font) and never
 * crashes: a WAD with no menu lumps at all gets a plain,
 * working text menu.
 *
 * The menu is a self-contained state machine over a
 * framebuffer: the front end feeds it discrete key events
 * (its own edge detection) and draws it at the render rate.
 * It owns no game state. Its outputs are the difficulty
 * configuration (difficulty.h) and three actions: start the
 * run, quit, and "the configuration changed" (the front end
 * then writes the difficulty back into DoomInfinite.ini and
 * applies the mute). The sim never sees the menu; no tick
 * runs while it is up.
 *
 * Screens:
 *   MAIN       NEW GAME, OPTIONS, DIFFICULTY, QUIT
 *   DIFFICULTY the preset list (GENTLE, STANDARD,
 *              RELENTLESS, CUSTOM). Reached from NEW GAME
 *              (choosing starts the run, Doom's manner) or
 *              from DIFFICULTY (choosing sets the preset and
 *              returns to MAIN).
 *   OPTIONS    the sliders: enemy damage, enemy density,
 *              pickups, ramp per level, plus the sound
 *              toggle. Moving a slider off a preset's values
 *              makes the difficulty CUSTOM.
 * Keys: Up/Down move, Left/Right work a slider, Enter
 * selects, Esc backs out (and quits from MAIN). Keyboard is
 * the Doom way and is the whole input story here. */
#ifndef MENU_H
#define MENU_H

#include "img.h"
#include "wad.h"
#include "difficulty.h"

enum {
    MENU_KEY_NONE = 0,
    MENU_KEY_UP,
    MENU_KEY_DOWN,
    MENU_KEY_LEFT,
    MENU_KEY_RIGHT,
    MENU_KEY_ENTER,
    MENU_KEY_ESC
};

enum {
    MENU_ACT_NONE = 0,
    MENU_ACT_START,   /* start the run with m->diff */
    MENU_ACT_QUIT,    /* leave the game */
    MENU_ACT_CHANGED  /* diff or mute changed: front end,
                         write the INI back and apply mute */
};

enum {
    MENU_SCR_MAIN = 0,
    MENU_SCR_DIFFICULTY,
    MENU_SCR_OPTIONS
};

typedef struct {
    /* art, decoded once from the WAD; has_* clear = absent */
    doom_pic titlepic;  int has_titlepic;
    doom_pic m_doom;    int has_m_doom;
    doom_pic m_ngame;   int has_m_ngame;
    doom_pic m_option;  int has_m_option;
    doom_pic m_quitg;   int has_m_quitg;
    doom_pic skull[2];  int has_skull[2];
    doom_pic stcfn[128]; int has_stcfn[128];

    int screen;         /* MENU_SCR_* */
    int sel;            /* selection on the current screen */
    int diff_for_start; /* DIFFICULTY was entered from NEW
                           GAME: choosing starts the run */
    difficulty_t diff;  /* the configuration being edited */
    int preset;         /* DIFF_PRESET_* the values match */
    int mute;           /* the sound toggle (OPTIONS) */
    int dirty;          /* diff/mute changed since the front
                           end last saved */
    unsigned long anim; /* rendered frames, skull clock */
} menu_t;

/* Load the menu art from a WAD and set the opening state.
   diff/preset/mute are the starting configuration (from the
   settings file). Never fails: missing lumps just clear
   their has_* flags. */
void menu_init(menu_t *m, const wadfile *wad,
               const difficulty_t *diff, int preset, int mute);
void menu_free(menu_t *m);

/* Feed one key event. Returns a MENU_ACT_*. */
int menu_key(menu_t *m, int key);

/* How many STCFN glyphs the WAD carried (0 = the menu text
   falls back to the built-in glyph font). */
int menu_stcfn_count(const menu_t *m);

/* Draw the menu into fb (any size; the layout is computed
   in Doom's 320x200 and scaled by fb->w / 320). */
void menu_draw(menu_t *m, image *fb, const wadfile *wad);

#endif
