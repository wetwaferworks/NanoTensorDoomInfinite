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
   K key, D locked door, E enemy, H health. The game layer adds
   one runtime-only cell: d, an opened door (never in files the
   generator emits; level files containing it load fine). */

typedef struct {
    double x, y; /* cell center coordinates */
    char kind;   /* 'E', 'K' or 'H' */
    int taken;   /* game layer: pickup consumed (K, H) */
    int cooldown;/* game layer: ticks until an enemy may hit again */
} entity;

typedef struct {
    int w, h;
    char *cells; /* w*h */
    double startx, starty;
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
