/* hud.h: the heads-up display, shared by every interactive
   front end (Win32 and X11). Drawn into the software
   framebuffer with a tiny built-in 3x5 glyph font (source
   data, no font assets): health bar and number, ammo, armor,
   key indicator, level number, death count. */
#ifndef DOOM_HUD_H
#define DOOM_HUD_H

#include "img.h"
#include "game.h"

/* Draw the HUD as a bar across the bottom of fb. */
void hud_draw(image *fb, const game_t *g);

#endif
