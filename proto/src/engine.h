#ifndef ENGINE_H
#define ENGINE_H

#include "wad.h"
#include "level.h"
#include "img.h"

/* Player state: position in cell units (1.0 = one grid cell), angle
   in radians. Angle 0 faces east (+x); positive angles rotate toward
   south (+y), which is a right turn on screen. Pitch is the view
   pitch in radians (positive looks up), used only by the true 3D
   renderer: it is presentation state that lives with the view, is
   reset with the view at every level install, and no game rule,
   event or outcome ever reads it. The DDA raycaster ignores it. */
typedef struct {
    double x, y;
    double angle;
    double pitch;
} player_t;

/* Decoded art for one level, built once from the WAD. */
typedef struct {
    doom_tex wall;
    doom_tex door;
    doom_pic enemy;  /* sprite named by the level @enemy prefix, A1 frame */
    doom_pic key;    /* BKEYA0 */
    doom_pic health; /* MEDIA0 */
    doom_pic ammo;   /* AMMOA0 */
    doom_pic armor;  /* ARM1A0 */
    doom_pic weapon;       /* PISGA0: the pistol, idle frame */
    doom_pic weapon_flash; /* PISGE0: the pistol, firing flash */
    int has_enemy, has_key, has_health, has_ammo, has_armor;
    int has_weapon, has_weapon_flash;
    unsigned char ceil_rgb[3];
    unsigned char floor_rgb[3];
    /* the exit teleporter pad's GATE flat (64x64 palette
       indices), drawn on the exit cell's floor */
    unsigned char exit_flat[64 * 64];
    int has_exit_flat;
} scene_t;

/* Build the scene for a level. Texture and sprite names that do not
   resolve in the WAD produce a warning on stderr and a fallback.
   Returns 0 on success (fallbacks still count as success). */
int scene_build(const wadfile *wad, const level *lv, scene_t *sc);
void scene_free(scene_t *sc);

/* Render one frame. fb must already be allocated at the desired
   resolution. fov_deg is the horizontal field of view (66 classic). */
void scene_render(const wadfile *wad, const level *lv, const scene_t *sc,
                  const player_t *pl, image *fb, double fov_deg);

/* Draw the first-person overlay into fb, after scene_render: a
   small crosshair at the exact center of the view (the pistol
   resolves along that ray) and the pistol view sprite anchored
   to the bottom center. flash != 0 selects the firing frame.
   Presentation only: nothing here feeds the game. */
void scene_draw_weapon(const wadfile *wad, const scene_t *sc,
                       image *fb, int flash);

/* The same overlay with the crosshair at a caller-chosen row
   instead of the vertical center, and the pistol resting on
   a caller-chosen bottom edge. The 3D renderer pitches the
   camera, which moves where the (unpitched) shot ray crosses
   the screen; the front end passes that row so the crosshair
   still marks where the pistol points. aim_y is clamped to
   the framebuffer. ybase is the framebuffer height, or the
   top of the status bar when the HUD is up, so the view
   model sits above the bar like the classic view. */
void scene_draw_weapon_at(const wadfile *wad, const scene_t *sc,
                          image *fb, int flash, int aim_y, int ybase);

/* Move the player with circle collision (radius 0.2) against solid
   cells, axis separated so the player slides along walls.
   vx, vy are world-space velocity in cells per second. */
void player_step(const level *lv, player_t *pl, double vx, double vy, double dt);

/* Move relative to facing: fwd and strafe are distances in cells,
   applied in small substeps at walking pace so collision stays
   stable. strafe > 0 moves right. */
void player_walk(const level *lv, player_t *pl, double fwd, double strafe);

#endif
