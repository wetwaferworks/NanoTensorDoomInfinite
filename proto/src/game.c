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

/* Fresh combat state for the working level: enemies at full
   health with their step clocks at the full interval, every
   cooldown cleared, the pistol ready. Called after every
   install and every reset, because the pristine copy carries
   parser defaults (zeroes), not combat state. */
static void combat_reset(game_t *g)
{
    int i;
    g->weapon_cooldown = 0;
    g->shot_flash = 0;
    for (i = 0; i < g->lv.nents; i++) {
        entity *e = &g->lv.ents[i];
        e->cooldown = 0;
        e->hit_flash = 0;
        if (e->kind == 'E') {
            e->health = GAME_ENEMY_HEALTH;
            e->step_timer = GAME_ENEMY_STEP_TICKS;
        } else {
            e->health = 0;
            e->step_timer = 0;
        }
    }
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
    g->pl.pitch = 0.0;
    g->has_key = 0;
    combat_reset(g);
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
    g->pl.pitch = 0.0;
    g->has_key = 0;
    combat_reset(g);
}

/* Generate, parse and re-verify the next chain level, then
   install it. A candidate that fails any stage is skipped
   (EV_GEN_SKIP) and the next generator index is tried; the
   generator's own attempts already passed the strict internal
   gate, so a skip here means something is deeply wrong, and
   the bound keeps the loop honest rather than endless. */
/* Produce one verified level into the lookahead slot,
   starting at g->gen_index and advancing it past every index
   tried. Indices that fail production, parsing or the strict
   re-verification are logged as EV_GEN_SKIP, exactly as
   before; with lookahead they are simply logged when the
   production happens (at the previous level's start) rather
   than at the transition. The level sequence, the indices and
   the skip set are unchanged: production is a pure function
   of (seed, index), so only the timing moved. Returns 0 when
   the slot holds a level. */
static int chain_produce(game_t *g)
{
    int tries;
    /* The level this production will become is always
       level_no + 1 (level 1 during init, the next level at
       every refill): set the generator's difficulty scales
       for exactly that level, ramp included, before any
       production. At STANDARD both scales are 1.0 and the
       produced bytes are the shipped generator's. */
    gen_set_scales(
        difficulty_eff_density(&g->diff, g->level_no + 1),
        g->diff.pickup_scale);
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
        level_free(&g->next_lv);
        g->next_lv = tmp;
        g->next_gen = g->gen_index;
        g->has_next = 1;
        g->gen_index++;
        return 0;
    }
    return -1;
}

/* Start the next chain level. The level installed is the
   lookahead slot's, produced and verified when the previous
   level started; the slot is then refilled immediately, so
   generation and verification never sit on the exit
   transition. When the slot is empty (the very first load, or
   a refill that exhausted its tries), production happens
   here, on the spot, exactly as it did before lookahead. */
static int chain_load_next(game_t *g)
{
    int gen_used;
    if (!g->has_next && chain_produce(g) != 0) return -1;
    gen_used = g->next_gen;
    if (install_level(g, &g->next_lv) != 0) return -1;
    level_free(&g->next_lv);
    memset(&g->next_lv, 0, sizeof(g->next_lv));
    g->has_next = 0;
    g->level_no++;
    emit(g, EV_LEVEL_START, g->level_no, gen_used);
    chain_produce(g); /* refill the lookahead; failure is fine */
    return 0;
}

int game_init_fixed_d(game_t *g, const level *src,
                      const difficulty_t *diff,
                      game_event_fn cb, void *ctx)
{
    memset(g, 0, sizeof(*g));
    g->cb = cb;
    g->cb_ctx = ctx;
    g->diff = diff ? *diff : difficulty_defaults();
    difficulty_sanitize(&g->diff);
    g->health = GAME_MAX_HEALTH;
    g->ammo = GAME_START_AMMO;
    g->chain = 0;
    if (install_level(g, src) != 0) return -1;
    g->level_no = 1;
    emit(g, EV_LEVEL_START, 1, -1);
    return 0;
}

int game_init_fixed(game_t *g, const level *src,
                    game_event_fn cb, void *ctx)
{
    return game_init_fixed_d(g, src, NULL, cb, ctx);
}

int game_init_chain_d(game_t *g, uint64_t seed,
                      const difficulty_t *diff,
                      game_event_fn cb, void *ctx)
{
    memset(g, 0, sizeof(*g));
    g->cb = cb;
    g->cb_ctx = ctx;
    g->diff = diff ? *diff : difficulty_defaults();
    difficulty_sanitize(&g->diff);
    g->health = GAME_MAX_HEALTH;
    g->ammo = GAME_START_AMMO;
    g->chain = 1;
    g->seed = seed;
    g->gen_index = 0;
    return chain_load_next(g);
}

int game_init_chain(game_t *g, uint64_t seed,
                    game_event_fn cb, void *ctx)
{
    return game_init_chain_d(g, seed, NULL, cb, ctx);
}

void game_free(game_t *g)
{
    level_free(&g->lv);
    level_free(&g->pristine);
    level_free(&g->next_lv);
    g->has_next = 0;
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
/* Combat (Phase C): line of sight, the shot ray, enemy steps,     */
/* and firing. One grid traversal (Amanatides and Woo DDA) serves  */
/* both sight and shooting; it is the same walk the renderer      */
/* performs per column, so the wall a shot stops at is the wall   */
/* the player sees at the center column. Distances are the        */
/* boundary crossing distances, exactly as in engine.c.            */
/* ---------------------------------------------------------------- */

/* Walk the segment from (x0, y0) to (x1, y1) cell by cell.
   Returns 1 when every cell entered before the target point is
   non-solid (the target cell itself is the player's and is
   never solid). A corner graze counts as blocked only when the
   walk actually enters the wall cell. */
static int los_clear(const level *lv, double x0, double y0,
                     double x1, double y1)
{
    double dx = x1 - x0, dy = y1 - y0;
    double dist = sqrt(dx * dx + dy * dy);
    int mapx, mapy, stepx, stepy, guard = 0;
    double ddx, ddy, sdx, sdy;
    if (dist < 1e-9) return 1;
    dx /= dist;
    dy /= dist;
    mapx = (int)x0;
    mapy = (int)y0;
    ddx = dx == 0 ? 1e30 : fabs(1.0 / dx);
    ddy = dy == 0 ? 1e30 : fabs(1.0 / dy);
    if (dx < 0) { stepx = -1; sdx = (x0 - mapx) * ddx; }
    else        { stepx = 1;  sdx = (mapx + 1.0 - x0) * ddx; }
    if (dy < 0) { stepy = -1; sdy = (y0 - mapy) * ddy; }
    else        { stepy = 1;  sdy = (mapy + 1.0 - y0) * ddy; }
    for (;;) {
        double t;
        if (sdx < sdy) { t = sdx; sdx += ddx; mapx += stepx; }
        else           { t = sdy; sdy += ddy; mapy += stepy; }
        if (t >= dist) return 1;
        if (level_solid(lv, mapx, mapy)) return 0;
        if (++guard > 8192) return 0;
    }
}

/* Distance from (x, y) along the unit ray (rdx, rdy) to the
   first solid cell, by the same DDA. Out-of-bounds cells are
   solid, so the walk always terminates. */
static double cast_ray_wall(const level *lv, double x, double y,
                            double rdx, double rdy)
{
    int mapx = (int)x, mapy = (int)y, stepx, stepy, guard = 0;
    double ddx = rdx == 0 ? 1e30 : fabs(1.0 / rdx);
    double ddy = rdy == 0 ? 1e30 : fabs(1.0 / rdy);
    double sdx, sdy;
    if (rdx < 0) { stepx = -1; sdx = (x - mapx) * ddx; }
    else         { stepx = 1;  sdx = (mapx + 1.0 - x) * ddx; }
    if (rdy < 0) { stepy = -1; sdy = (y - mapy) * ddy; }
    else         { stepy = 1;  sdy = (mapy + 1.0 - y) * ddy; }
    for (;;) {
        double t;
        if (sdx < sdy) { t = sdx; sdx += ddx; mapx += stepx; }
        else           { t = sdy; sdy += ddy; mapy += stepy; }
        if (level_solid(lv, mapx, mapy)) return t;
        if (++guard > 8192) return t;
    }
}

/* One enemy step: BFS from the enemy's cell to the player's
   cell over non-solid cells, then move to the first cell of
   the path. Neighbors are explored in the fixed order east,
   west, south, north, so the BFS tree (and therefore the
   chosen step) is a deterministic function of the grid: ties
   between equal-length routes are broken by that order, never
   by chance. Enemies may share cells with each other and with
   pickups; only walls and closed doors block the path. */
static void enemy_step(game_t *g, entity *e)
{
    const level *lv = &g->lv;
    int W = lv->w, H = lv->h, N = W * H;
    int ex = (int)e->x, ey = (int)e->y;
    int pcx = (int)g->pl.x, pcy = (int)g->pl.y;
    static const int DX[4] = {1, -1, 0, 0};
    static const int DY[4] = {0, 0, 1, -1};
    int *parent, *queue, qh = 0, qt = 0, i;
    if (ex == pcx && ey == pcy) return; /* already on the player */
    parent = (int *)malloc(sizeof(int) * (size_t)N);
    queue = (int *)malloc(sizeof(int) * (size_t)N);
    if (!parent || !queue) { free(parent); free(queue); return; }
    for (i = 0; i < N; i++) parent[i] = -1;
    parent[ey * W + ex] = ey * W + ex;
    queue[qt++] = ey * W + ex;
    while (qh < qt && parent[pcy * W + pcx] == -1) {
        int cur = queue[qh++];
        int cx = cur % W, cy = cur / W, d;
        for (d = 0; d < 4; d++) {
            int nx = cx + DX[d], ny = cy + DY[d];
            if (nx < 0 || ny < 0 || nx >= W || ny >= H) continue;
            if (parent[ny * W + nx] != -1) continue;
            if (level_solid(lv, nx, ny)) continue;
            parent[ny * W + nx] = cur;
            queue[qt++] = ny * W + nx;
        }
    }
    if (parent[pcy * W + pcx] != -1) {
        /* walk the parent chain back to the cell beside the
           enemy: that is the step */
        int cur = pcy * W + pcx;
        while (parent[cur] != ey * W + ex) cur = parent[cur];
        e->x = (cur % W) + 0.5;
        e->y = (cur / W) + 0.5;
    }
    free(parent);
    free(queue);
}

/* Every living enemy runs its step clock down once per tick.
   When the clock reaches zero the enemy attempts one step if
   it can see the player (within range, line of sight clear);
   the clock resets either way, so step opportunities land on
   ticks GAME_ENEMY_STEP_TICKS, 2x, 3x, ... of the level, for
   every enemy alike. Enemies act in entity index order. */
static void enemies_step(game_t *g)
{
    int i;
    for (i = 0; i < g->lv.nents; i++) {
        entity *e = &g->lv.ents[i];
        double dx, dy;
        if (e->kind != 'E' || e->taken) continue;
        if (e->step_timer > 0) e->step_timer--;
        if (e->step_timer != 0) continue;
        e->step_timer = GAME_ENEMY_STEP_TICKS;
        dx = g->pl.x - e->x;
        dy = g->pl.y - e->y;
        if (dx * dx + dy * dy >
            GAME_ENEMY_LOS_RANGE * GAME_ENEMY_LOS_RANGE)
            continue; /* too far to see the player: hold */
        if (!los_clear(&g->lv, e->x, e->y, g->pl.x, g->pl.y))
            continue; /* no line of sight: hold */
        enemy_step(g, e);
    }
}

void game_fire(game_t *g)
{
    double rdx, rdy, walld;
    int i, best = -1;
    double bestt = 0.0;
    if (g->weapon_cooldown > 0) return; /* ignored entirely */
    g->weapon_cooldown = GAME_WEAPON_COOLDOWN;
    if (g->ammo <= 0) {
        emit(g, EV_DRYFIRE, 0, 0);
        return;
    }
    g->ammo--;
    emit(g, EV_SHOT, g->ammo, 0);
    g->shot_flash = GAME_SHOT_FLASH_TICKS; /* presentation only */
    rdx = cos(g->pl.angle);
    rdy = sin(g->pl.angle);
    walld = cast_ray_wall(&g->lv, g->pl.x, g->pl.y, rdx, rdy);
    /* The first enemy along the ray: project each living
       enemy's center onto the ray; a center passing within
       GAME_SHOT_RADIUS of the ray, in front of the player and
       nearer than the wall, is a candidate; the nearest
       candidate is hit. Center based, like the touch rule. */
    for (i = 0; i < g->lv.nents; i++) {
        entity *e = &g->lv.ents[i];
        double ex, ey, t, px, py, d2;
        if (e->kind != 'E' || e->taken) continue;
        ex = e->x - g->pl.x;
        ey = e->y - g->pl.y;
        t = ex * rdx + ey * rdy;
        if (t < 0.0 || t >= walld) continue;
        px = g->pl.x + rdx * t;
        py = g->pl.y + rdy * t;
        d2 = (e->x - px) * (e->x - px) + (e->y - py) * (e->y - py);
        if (d2 >= GAME_SHOT_RADIUS * GAME_SHOT_RADIUS) continue;
        if (best < 0 || t < bestt) { best = i; bestt = t; }
    }
    if (best >= 0) {
        entity *e = &g->lv.ents[best];
        e->health -= GAME_WEAPON_DAMAGE;
        e->hit_flash = GAME_HIT_FLASH_TICKS; /* presentation only */
        emit(g, EV_ENEMY_HIT, best, e->health);
        if (e->health <= 0) {
            e->taken = 1; /* dead: sprite gone, contact gone */
            emit(g, EV_ENEMY_DOWN, best, 0);
        }
    }
}

/* ---------------------------------------------------------------- */
/* Interactions, checked once per tick after movement and enemy    */
/* steps, in a fixed order: key, then pickups and damage, then     */
/* the exit.                                                       */
/* ---------------------------------------------------------------- */

static void die(game_t *g)
{
    g->deaths++;
    g->health = GAME_MAX_HEALTH;
    g->armor = 0; /* armor is lost on death; ammo is kept */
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

    /* pickups and enemy contact: center distance */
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
        } else if (e->kind == 'A') {
            /* Same classic rule against the ammo cap. */
            if (g->ammo >= GAME_MAX_AMMO) continue;
            e->taken = 1;
            g->ammo += GAME_AMMO_PICKUP;
            if (g->ammo > GAME_MAX_AMMO) g->ammo = GAME_MAX_AMMO;
            emit(g, EV_AMMO_PICKUP, g->ammo, 0);
        } else if (e->kind == 'R') {
            /* Same classic rule against the armor cap. */
            if (g->armor >= GAME_MAX_ARMOR) continue;
            e->taken = 1;
            g->armor += GAME_ARMOR_PICKUP;
            if (g->armor > GAME_MAX_ARMOR) g->armor = GAME_MAX_ARMOR;
            emit(g, EV_ARMOR_PICKUP, g->armor, 0);
        } else if (e->kind == 'E' && e->cooldown == 0) {
            /* Contact damage: the base hit scaled by the
               difficulty's damage scale at this level (the
               ramp included), rounded half up. STANDARD is
               the base 10, exactly as shipped. */
            int dmg = (int)(GAME_ENEMY_DAMAGE *
                            difficulty_eff_damage(&g->diff,
                                                  g->level_no) +
                            0.5);
            int absorbed;
            if (dmg < 1) dmg = 1;
            e->cooldown = GAME_ENEMY_COOLDOWN;
            /* Armor absorbs half the hit, rounding down (10
               damage absorbs exactly 5), limited by the armor
               left, and depletes by what it absorbed. */
            absorbed = dmg / 2;
            if (absorbed > g->armor) absorbed = g->armor;
            g->armor -= absorbed;
            dmg -= absorbed;
            g->health -= dmg;
            emit(g, EV_DAMAGE, g->health, g->armor);
            if (g->health <= 0) {
                die(g);
                return; /* the level was reset under us */
            }
        }
    }

    /* The exit: standing on it, not just touching its cell.
       The trigger is a center distance, not cell membership:
       entering the exit cell at its edge leaves the player's
       center a full half cell from the middle, and a corner
       graze leaves it about 0.71 away, so the old on-cell
       check completed levels the player had only brushed
       past (in seed 1337's first level the exit sits right
       behind the door, and stepping through the doorway
       nearly finished the level). GAME_EXIT_RADIUS (0.30) is
       inside the player's own radius plus a small margin:
       the player's disc (radius 0.2) must actually cover the
       pad's center. Backing onto the pad still counts, on
       purpose: standing on the exit is standing on it,
       whichever way the player faces. The headless solver
       walks cell centers, so its completions are unchanged. */
    if (g->lv.has_exit) {
        double dx = g->pl.x - g->lv.exitx;
        double dy = g->pl.y - g->lv.exity;
        if (dx * dx + dy * dy <=
            GAME_EXIT_RADIUS * GAME_EXIT_RADIUS)
            complete_level(g);
    }
}

void game_tick(game_t *g, double vx, double vy)
{
    int i;
    for (i = 0; i < g->lv.nents; i++) {
        if (g->lv.ents[i].cooldown > 0)
            g->lv.ents[i].cooldown--;
        if (g->lv.ents[i].hit_flash > 0)
            g->lv.ents[i].hit_flash--;
    }
    if (g->weapon_cooldown > 0) g->weapon_cooldown--;
    if (g->shot_flash > 0) g->shot_flash--;
    game_move(g, vx, vy);
    enemies_step(g);
    interactions(g);
}
