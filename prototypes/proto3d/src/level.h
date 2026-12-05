#ifndef LEVEL_H
#define LEVEL_H

/* Grid level with an optional palette header.

   A level file is the lab grid format (see the exploration memo),
   optionally preceded by header lines that select art from the WAD
   library by name:

       @wall STARTAN3
       @door BIGDOOR2
       @enemy TROO

   wall:  TEXTURE1 texture name for '#' cells.
   door:  TEXTURE1 texture name for 'D' cells.
   enemy: sprite prefix for 'E' cells (the A1 front frame is used).

   Defaults when a line is absent: STARTAN3, BIGDOOR2, TROO.
   The grid itself is unchanged: # wall, . floor, S start, X exit,
   K key, D locked door, E enemy, H health, A ammo box, R armor.
   The exit is NOT an entity: it stays a grid character (so enemy
   indices in the event log never shift), and the parser records
   its center in exitx/exity (has_exit) purely so the renderer
   can mark it in the world.
   '*' is secret-nook floor (Phase D): plain passable floor with
   no entity and no special rendering; it only marks, in the
   text, that the cell belongs to a hidden bonus pocket.
   The game layer adds one runtime-only cell: d, an opened door
   (never in files the generator emits; level files containing
   it load fine). A and R are dressings like H: the verifier
   counts them as passable floor, and the game layer turns them
   into pickups (ammo and armor). */

typedef struct {
    double x, y; /* cell center coordinates */
    char kind;   /* 'E', 'K', 'H', 'A' or 'R' */
    int taken;   /* game layer: pickup consumed (K, H, A, R) or
                    enemy dead (E) */
    int cooldown;/* game layer: ticks until an enemy may hit again */
    int health;  /* game layer: enemy hit points (E only) */
    int step_timer; /* game layer: ticks until an enemy's next
                       step (E only) */
    int hit_flash;  /* presentation only: ticks the enemy sprite
                       still renders full bright after a hit.
                       Written where EV_ENEMY_HIT fires, decayed
                       per tick, read only by the renderer; it
                       feeds no rule, event or outcome */
} entity;

typedef struct {
    int w, h;
    char *cells; /* w*h */
    double startx, starty;
    double exitx, exity; /* center of the 'X' cell, when has_exit */
    int has_exit;
    char wall_tex[9];
    char door_tex[9];
    char enemy_sprite[9]; /* 4 letter prefix, e.g. "TROO" */
    entity *ents;
    int nents;
} level;

/* Load a level file. Returns 0 on success, prints why on failure. */
int level_load(const char *path, level *lv);
/* Load a level from an in-memory text buffer (same format).
   Returns 0 on success, prints why on failure. */
int level_load_mem(const char *text, level *lv);
/* Deep copy a level (cells and entities). Returns 0 on success. */
int level_clone(level *dst, const level *src);
void level_free(level *lv);

/* Solid for movement and rays: walls and closed doors, plus
   anything out of bounds. An opened door ('d') is not solid. */
int level_solid(const level *lv, int cx, int cy);
char level_at(const level *lv, int cx, int cy);

#endif
