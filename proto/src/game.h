/* game.h - the gameplay loop for NanoTensor Doom: Infinite.
 *
 * game_t wraps a mutable copy of a level and advances it in
 * fixed steps (game_tick, 1/60 s). All timing is in ticks: no
 * wall clock, no randomness anywhere in the loop.
 *
 * Rules (see PROTO.md for the full statement):
 *   - Walking onto the key cell picks up the key.
 *   - A locked door cell blocks movement until the player has
 *     the key; with the key, moving into the door opens it
 *     (the cell becomes 'd', permanently passable, and renders
 *     as a raised leaf: the top quarter of the door texture).
 *   - Health starts at 100 and persists across levels. A
 *     medikit restores 25, up to 100, and is consumed, but
 *     only when it would actually heal: at full health the
 *     player walks past and leaves it (the classic rule).
 *   - An enemy is a static sprite, but contact (centers within
 *     0.5 cells) deals 10 damage, with a per-enemy cooldown of
 *     60 ticks between hits from the same enemy.
 *   - Death (health reaches 0) restores health to 100, resets
 *     the current level to its pristine state, and counts.
 *   - Stepping onto the exit completes the level. In chain
 *     mode the game generates the next level from the next
 *     generator index (genlib, the same stream discipline as
 *     the batch tool), re-verifies it before play, and goes on
 *     forever. A generated level that somehow fails
 *     verification is skipped and logged, never played.
 *
 * Events are reported through a callback so front ends can log
 * or react; the callback must not call game_tick reentrantly. */
#ifndef GAME_H
#define GAME_H

#include <stdint.h>
#include "level.h"
#include "engine.h" /* player_t */

enum {
    EV_LEVEL_START = 1, /* a: level number, b: generator index or -1 */
    EV_KEY,             /* key picked up */
    EV_DOOR_OPEN,       /* a, b: door cell x, y */
    EV_HEAL,            /* a: health after the heal */
    EV_DAMAGE,          /* a: health after the damage */
    EV_DEATH,           /* a: death count */
    EV_LEVEL_COMPLETE,  /* a: level number completed */
    EV_GEN_SKIP         /* a: generator index skipped, b: verdict */
};

typedef void (*game_event_fn)(void *ctx, int ev, int a, int b);

#define GAME_TICK_DT (1.0 / 60.0)
#define GAME_MAX_HEALTH 100
#define GAME_HEAL_AMOUNT 25
#define GAME_ENEMY_DAMAGE 10
#define GAME_ENEMY_COOLDOWN 60 /* ticks: one hit per second per enemy */
#define GAME_TOUCH_RADIUS 0.5  /* cells, center to center */

typedef struct {
    level lv;       /* mutable working copy */
    level pristine; /* untouched copy, the death reset source */
    player_t pl;
    int health;
    int deaths;
    int has_key;
    int level_no;   /* 1-based count of levels started */
    int completed;  /* fixed mode only: exit reached at least once */
    int chain;      /* 1: endless generated levels */
    uint64_t seed;  /* chain mode: generator seed */
    int gen_index;  /* chain mode: next generator index to try */
    game_event_fn cb;
    void *cb_ctx;
} game_t;

/* Fixed level mode: play one level; the exit resets it fresh
   (health persists) and sets g->completed. */
int game_init_fixed(game_t *g, const level *src,
                    game_event_fn cb, void *ctx);
/* Chain mode: endless generated levels from (seed, index 0). */
int game_init_chain(game_t *g, uint64_t seed,
                    game_event_fn cb, void *ctx);
void game_free(game_t *g);

/* Advance one fixed step. vx, vy are world-space velocity in
   cells per second. Movement uses the engine's radius and
   axis-separated collision, plus the door opening hook. */
void game_tick(game_t *g, double vx, double vy);

#endif
