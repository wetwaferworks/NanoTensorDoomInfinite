/* game.h - the gameplay loop for NanoTensor Doom: Infinite.
 *
 * game_t wraps a mutable copy of a level and advances it in
 * fixed steps (game_tick). The step rate is 256 ticks per
 * second (the Timing Handshake integration, Dec 4, 2026; it
 * was 60 before): every duration below is stated in seconds
 * and converted to ticks at that rate, so the game's timing
 * means the same thing it always meant. No wall clock and no
 * randomness anywhere in the loop; the front ends latch input
 * and the sim consumes only the latch at tick boundaries.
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
 *     Ammo boxes and armor follow the same classic rule
 *     against their own caps.
 *   - Combat (Phase C). The player carries a hitscan pistol:
 *     game_fire() resolves one shot instantly along the
 *     facing, 10 damage, 0.25 s between shots, 1 ammo per
 *     shot from a pool that starts at 50 (cap 200). An ammo
 *     box restores 20. Armor (cap 100, a suit restores 50)
 *     absorbs half of every contact hit, rounding down, and
 *     depletes by what it absorbed.
 *   - Enemies have 30 health. An enemy with line of sight to
 *     the player (grid DDA, at most 8 cells) steps one cell
 *     toward the player along a BFS path every 0.5 s; with
 *     no line of sight, or no path, it holds position. Contact
 *     (centers within 0.5 cells) deals 10 damage, with a
 *     per-enemy cooldown of 1.0 s between hits from the
 *     same enemy. A shot enemy at 0 health dies and is
 *     removed.
 *   - Death (health reaches 0) restores health to 100, clears
 *     armor (ammo is kept), resets the current level to its
 *     pristine state, and counts.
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
#include "difficulty.h"

enum {
    EV_LEVEL_START = 1, /* a: level number, b: generator index or -1 */
    EV_KEY,             /* key picked up */
    EV_DOOR_OPEN,       /* a, b: door cell x, y */
    EV_HEAL,            /* a: health after the heal */
    EV_DAMAGE,          /* a: health after the damage, b: armor after */
    EV_DEATH,           /* a: death count */
    EV_LEVEL_COMPLETE,  /* a: level number completed */
    EV_GEN_SKIP,        /* a: generator index skipped, b: verdict */
    EV_SHOT,            /* a: ammo after the shot */
    EV_DRYFIRE,         /* fired with no ammo: nothing happened */
    EV_ENEMY_HIT,       /* a: enemy index, b: enemy health after */
    EV_ENEMY_DOWN,      /* a: enemy index */
    EV_AMMO_PICKUP,     /* a: ammo after */
    EV_ARMOR_PICKUP     /* a: armor after */
};

typedef void (*game_event_fn)(void *ctx, int ev, int a, int b);

#define GAME_TICK_RATE 256 /* ticks per second */
#define GAME_TICK_DT (1.0 / 256.0)
#define GAME_MAX_HEALTH 100
#define GAME_HEAL_AMOUNT 25
#define GAME_ENEMY_DAMAGE 10
#define GAME_ENEMY_COOLDOWN 256 /* ticks: 1.0 s per enemy */
#define GAME_TOUCH_RADIUS 0.5  /* cells, center to center */
#define GAME_EXIT_RADIUS 0.30  /* cells: the exit fires only
                                  when the player's center is
                                  this close to the exit cell's
                                  center, so grazing the cell's
                                  edge or corner never completes
                                  a level by accident */

/* Combat (Phase C). All fixed numbers, durations converted
   to ticks at GAME_TICK_RATE; no randomness anywhere in
   resolution. */
#define GAME_START_AMMO 50
#define GAME_MAX_AMMO 200
#define GAME_AMMO_PICKUP 20     /* one ammo box */
#define GAME_MAX_ARMOR 100
#define GAME_ARMOR_PICKUP 50    /* one armor suit */
#define GAME_WEAPON_DAMAGE 10   /* one pistol hit */
#define GAME_WEAPON_COOLDOWN 64 /* ticks: 0.25 s between shots */
#define GAME_ENEMY_HEALTH 30    /* three pistol hits */
#define GAME_ENEMY_STEP_TICKS 128 /* ticks: one cell per 0.5 s, with LOS */
#define GAME_ENEMY_LOS_RANGE 8.0 /* cells, center to center */
#define GAME_SHOT_RADIUS 0.5    /* ray to enemy center, cells */

/* Presentation timers (ticks). These counters exist only so
   the renderer can show the muzzle flash and the enemy hit
   flash; they are written at the same moments the matching
   events fire and decayed per tick, and nothing in the game
   ever reads them back. */
#define GAME_SHOT_FLASH_TICKS 13 /* 0.05 s of muzzle flash */
#define GAME_HIT_FLASH_TICKS 26  /* 0.1 s of enemy flash */

typedef struct {
    level lv;       /* mutable working copy */
    level pristine; /* untouched copy, the death reset source */
    player_t pl;
    int health;
    int armor;
    int ammo;
    int weapon_cooldown; /* ticks until the pistol may fire again */
    int shot_flash; /* presentation only: ticks of muzzle flash
                       left; set by a successful shot, never by
                       a dry fire; read only by front ends */
    int deaths;
    int has_key;
    int level_no;   /* 1-based count of levels started */
    int completed;  /* fixed mode only: exit reached at least once */
    int chain;      /* 1: endless generated levels */
    uint64_t seed;  /* chain mode: generator seed */
    int gen_index;  /* chain mode: next generator index to try */
    /* Generation lookahead (chain mode): the next level is
       produced and verified the moment the current one starts,
       so the exit transition never waits on the generator. */
    level next_lv;  /* the pre-generated next level */
    int next_gen;   /* generator index that produced next_lv */
    int has_next;   /* next_lv holds a verified level */
    /* Difficulty (the menu round): the four continuous
       parameters of difficulty.h, latched at init before the
       first level is produced. The defaults are STANDARD:
       the shipped game. Contact damage scales per level
       (with the ramp), generation scales per produced level. */
    difficulty_t diff;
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
/* The same two inits with an explicit difficulty latched
   before the first level is produced or played. A NULL
   difficulty means the STANDARD defaults. */
int game_init_fixed_d(game_t *g, const level *src,
                      const difficulty_t *diff,
                      game_event_fn cb, void *ctx);
int game_init_chain_d(game_t *g, uint64_t seed,
                      const difficulty_t *diff,
                      game_event_fn cb, void *ctx);
void game_free(game_t *g);

/* Advance one fixed step. vx, vy are world-space velocity in
   cells per second. Movement uses the engine's radius and
   axis-separated collision, plus the door opening hook. */
void game_tick(game_t *g, double vx, double vy);

/* Fire the pistol once, resolved instantly along the facing.
   Front ends call this between ticks (a held trigger simply
   calls it every frame; the cooldown inside gates the rate).
   A call during the cooldown is ignored entirely. With no
   ammo, the call reports EV_DRYFIRE and starts the cooldown,
   so a held trigger clicks at the firing rate, not per tick. */
void game_fire(game_t *g);

#endif
