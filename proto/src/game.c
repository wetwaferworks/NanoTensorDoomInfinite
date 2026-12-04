#include "game.h"
#include "genlib.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define PLAYER_RADIUS 0.2 /* matches engine.c */

static void emit(game_t *g, int ev, int a, int b)
{
    if (g->cb) g->cb(g->cb_ctx, ev, a, b);
}

/* Install src as the current level: a pristine copy is kept
   for death resets, the working copy is what play mutates. */
static int install_level(game_t *g, const level *src)
{
    level_free(&g->lv);
    level_free(&g->pristine);
    if (level_clone(&g->pristine, src) != 0) return -1;
    if (level_clone(&g->lv, &g->pristine) != 0) return -1;
    g->pl.x = g->lv.startx;
    g->pl.y = g->lv.starty;
    g->pl.angle = 0.0;
    g->has_key = 0;
    return 0;
}

static void reset_level(game_t *g)
{
    level_free(&g->lv);
    if (level_clone(&g->lv, &g->pristine) != 0) {
        /* Only reachable on allocation failure; leave the level
           zeroed rather than playing a half copy. */
        fprintf(stderr, "game: level reset failed (out of memory)\n");
        return;
    }
    g->pl.x = g->lv.startx;
    g->pl.y = g->lv.starty;
    g->pl.angle = 0.0;
    g->has_key = 0;
}

/* Generate, parse and re-verify the next chain level, then
   install it. A candidate that fails any stage is skipped
   (EV_GEN_SKIP) and the next generator index is tried; the
   generator's own attempts already passed the strict internal
   gate, so a skip here means something is deeply wrong, and
   the bound keeps the loop honest rather than endless. */
static int chain_load_next(game_t *g)
{
    int tries;
    for (tries = 0; tries < 1000; tries++) {
        gen_level_t gl;
        level tmp;
        int v = gen_produce(g->seed, g->gen_index, 0, 0,
                            GEN_DEF_TRIES, &gl);
        if (v != GEN_V_OK) {
            emit(g, EV_GEN_SKIP, g->gen_index, v);
            g->gen_index++;
            continue;
        }
        if (level_load_mem(gl.text, &tmp) != 0) {
            emit(g, EV_GEN_SKIP, g->gen_index, -1);
            g->gen_index++;
            continue;
        }
        /* re-verify the parsed grid, strict, before play */
        if (tmp.w > GEN_MAXDIM || tmp.h > GEN_MAXDIM ||
            gen_verify_grid(tmp.cells, tmp.w, tmp.h, 1) != GEN_V_OK) {
            level_free(&tmp);
            emit(g, EV_GEN_SKIP, g->gen_index, -2);
            g->gen_index++;
            continue;
        }
        if (install_level(g, &tmp) != 0) {
            level_free(&tmp);
            return -1;
        }
        level_free(&tmp);
        g->gen_index++;
        g->level_no++;
        emit(g, EV_LEVEL_START, g->level_no, g->gen_index - 1);
        return 0;
    }
    return -1;
}

int game_init_fixed(game_t *g, const level *src,
                    game_event_fn cb, void *ctx)
{
    memset(g, 0, sizeof(*g));
    g->cb = cb;
    g->cb_ctx = ctx;
    g->health = GAME_MAX_HEALTH;
    g->chain = 0;
    if (install_level(g, src) != 0) return -1;
    g->level_no = 1;
    emit(g, EV_LEVEL_START, 1, -1);
    return 0;
}

int game_init_chain(game_t *g, uint64_t seed,
                    game_event_fn cb, void *ctx)
{
    memset(g, 0, sizeof(*g));
    g->cb = cb;
    g->cb_ctx = ctx;
    g->health = GAME_MAX_HEALTH;
    g->chain = 1;
    g->seed = seed;
    g->gen_index = 0;
    return chain_load_next(g);
}

void game_free(game_t *g)
{
    level_free(&g->lv);
    level_free(&g->pristine);
}

/* ---------------------------------------------------------------- */
/* Movement: the engine's axis-separated box test, plus the door   */
/* hook. A move blocked by a locked door opens that door when the  */
/* player holds the key, then the move is retried.                 */
/* ---------------------------------------------------------------- */

static int box_blocker(const level *lv, double cx, double cy,
                       int *bx, int *by)
{
    int x0 = (int)floor(cx - PLAYER_RADIUS);
    int x1 = (int)floor(cx + PLAYER_RADIUS);
    int y0 = (int)floor(cy - PLAYER_RADIUS);
    int y1 = (int)floor(cy + PLAYER_RADIUS);
    int x, y;
    for (y = y0; y <= y1; y++)
        for (x = x0; x <= x1; x++)
            if (level_solid(lv, x, y)) {
                *bx = x;
                *by = y;
                return 1;
            }
    return 0;
}

/* Try to move the box center to (nx, ny) along one axis (the
   other coordinate already holds its final value). Returns 1
   if the position was accepted. */
static int try_axis(game_t *g, double nx, double ny)
{
    int bx = 0, by = 0, guard = 0;
    while (box_blocker(&g->lv, nx, ny, &bx, &by)) {
        if (guard++ < 8 && g->has_key &&
            level_at(&g->lv, bx, by) == 'D') {
            g->lv.cells[by * g->lv.w + bx] = 'd';
            emit(g, EV_DOOR_OPEN, bx, by);
            continue; /* retest: the way may be clear now */
        }
        return 0;
    }
    g->pl.x = nx;
    g->pl.y = ny;
    return 1;
}

static void game_move(game_t *g, double vx, double vy)
{
    double nx = g->pl.x + vx * GAME_TICK_DT;
    double ny;
    if (vx != 0.0) try_axis(g, nx, g->pl.y);
    ny = g->pl.y + vy * GAME_TICK_DT;
    if (vy != 0.0) try_axis(g, g->pl.x, ny);
}

/* ---------------------------------------------------------------- */
/* Interactions, checked once per tick after movement, in a fixed  */
/* order: key, then pickups and damage, then the exit.             */
/* ---------------------------------------------------------------- */

static void die(game_t *g)
{
    g->deaths++;
    g->health = GAME_MAX_HEALTH;
    emit(g, EV_DEATH, g->deaths, 0);
    reset_level(g);
}

static void complete_level(game_t *g)
{
    emit(g, EV_LEVEL_COMPLETE, g->level_no, 0);
    if (g->chain) {
        if (chain_load_next(g) != 0) {
            /* No next level could be produced; replay this one
               rather than re-firing the exit every tick. */
            fprintf(stderr, "game: could not generate a next level\n");
            g->completed = 1;
            reset_level(g);
        }
    } else {
        g->completed = 1;
        reset_level(g);
    }
}

static void interactions(game_t *g)
{
    int pcx = (int)g->pl.x, pcy = (int)g->pl.y;
    int i;

    /* the key: walking onto its cell */
    for (i = 0; i < g->lv.nents; i++) {
        entity *e = &g->lv.ents[i];
        if (e->kind == 'K' && !e->taken &&
            (int)e->x == pcx && (int)e->y == pcy) {
            e->taken = 1;
            g->has_key = 1;
            emit(g, EV_KEY, 0, 0);
        }
    }

    /* medikits and enemy contact: center distance */
    for (i = 0; i < g->lv.nents; i++) {
        entity *e = &g->lv.ents[i];
        double dx, dy, d2;
        if (e->taken) continue;
        dx = e->x - g->pl.x;
        dy = e->y - g->pl.y;
        d2 = dx * dx + dy * dy;
        if (d2 >= GAME_TOUCH_RADIUS * GAME_TOUCH_RADIUS) continue;
        if (e->kind == 'H') {
            /* Classic rule: a medikit is only consumed when it
               would actually heal; at full health the player
               walks past and leaves it for later. */
            if (g->health >= GAME_MAX_HEALTH) continue;
            e->taken = 1;
            g->health += GAME_HEAL_AMOUNT;
            if (g->health > GAME_MAX_HEALTH) g->health = GAME_MAX_HEALTH;
            emit(g, EV_HEAL, g->health, 0);
        } else if (e->kind == 'E' && e->cooldown == 0) {
            e->cooldown = GAME_ENEMY_COOLDOWN;
            g->health -= GAME_ENEMY_DAMAGE;
            emit(g, EV_DAMAGE, g->health, 0);
            if (g->health <= 0) {
                die(g);
                return; /* the level was reset under us */
            }
        }
    }

    /* the exit: stepping onto its cell */
    if (level_at(&g->lv, pcx, pcy) == 'X')
        complete_level(g);
}

void game_tick(game_t *g, double vx, double vy)
{
    int i;
    for (i = 0; i < g->lv.nents; i++)
        if (g->lv.ents[i].cooldown > 0)
            g->lv.ents[i].cooldown--;
    game_move(g, vx, vy);
    interactions(g);
}
