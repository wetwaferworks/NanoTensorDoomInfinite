#include "engine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ------------------------------------------------------------------ */
/* Scene construction                                                  */
/* ------------------------------------------------------------------ */

static int flat_color(const wadfile *wad, const char *const *names,
                      unsigned char rgb[3])
{
    int i;
    for (i = 0; names[i]; i++)
        if (wad_flat_average(wad, names[i], rgb) == 0)
            return 0;
    return -1;
}

int scene_build(const wadfile *wad, const level *lv, scene_t *sc)
{
    static const char *floor_names[] = { "FLOOR4_8", "FLOOR5_1", "FLAT5_1", NULL };
    static const char *ceil_names[] = { "CEIL3_5", "CEIL1_2", "FLAT1_1", NULL };
    char sprname[16];

    memset(sc, 0, sizeof(*sc));

    if (wad_composite_texture(wad, lv->wall_tex, &sc->wall) != 0) {
        fprintf(stderr, "scene: wall texture %s not in WAD, using STARTAN3\n",
                lv->wall_tex);
        if (wad_composite_texture(wad, "STARTAN3", &sc->wall) != 0) {
            fprintf(stderr, "scene: no wall texture available at all\n");
            return -1;
        }
    }
    if (wad_composite_texture(wad, lv->door_tex, &sc->door) != 0) {
        fprintf(stderr, "scene: door texture %s not in WAD, using wall texture\n",
                lv->door_tex);
        if (wad_composite_texture(wad, lv->wall_tex, &sc->door) != 0 &&
            wad_composite_texture(wad, "STARTAN3", &sc->door) != 0) {
            /* The renderer divides by the texture height; never let
               a zero sized texture through. */
            fprintf(stderr, "scene: no door texture available at all\n");
            doom_tex_free(&sc->wall);
            return -1;
        }
    }

    snprintf(sprname, sizeof(sprname), "%sA1", lv->enemy_sprite);
    sc->has_enemy = wad_decode_picture(wad, sprname, &sc->enemy) == 0;
    if (!sc->has_enemy)
        fprintf(stderr, "scene: enemy sprite %s not in WAD\n", sprname);
    sc->has_key = wad_decode_picture(wad, "BKEYA0", &sc->key) == 0;
    sc->has_health = wad_decode_picture(wad, "MEDIA0", &sc->health) == 0;
    sc->has_ammo = wad_decode_picture(wad, "AMMOA0", &sc->ammo) == 0;
    sc->has_armor = wad_decode_picture(wad, "ARM1A0", &sc->armor) == 0;
    sc->has_weapon = wad_decode_picture(wad, "PISGA0", &sc->weapon) == 0;
    sc->has_weapon_flash =
        wad_decode_picture(wad, "PISGE0", &sc->weapon_flash) == 0;

    if (flat_color(wad, floor_names, sc->floor_rgb) != 0) {
        sc->floor_rgb[0] = 76; sc->floor_rgb[1] = 64; sc->floor_rgb[2] = 52;
    }
    if (flat_color(wad, ceil_names, sc->ceil_rgb) != 0) {
        sc->ceil_rgb[0] = 48; sc->ceil_rgb[1] = 44; sc->ceil_rgb[2] = 44;
    }
    /* the exit pad's flat: Doom's teleporter GATE flats
       first, FLAT14 after (same preference as render3d.c) */
    {
        static const char *exit_names[] = {
            "GATE1", "GATE2", "GATE3", "GATE4", "FLAT14", NULL
        };
        int i;
        for (i = 0; exit_names[i] && !sc->has_exit_flat; i++) {
            int li = wad_find(wad, exit_names[i]);
            int sz = 0;
            const unsigned char *d;
            if (li < 0) continue;
            d = wad_lump(wad, li, &sz);
            if (d && sz >= 64 * 64) {
                memcpy(sc->exit_flat, d, 64 * 64);
                sc->has_exit_flat = 1;
            }
        }
        if (!sc->has_exit_flat) {
            /* No teleporter flat in this WAD: synthesize a
               plate in palette space (gray field, gray rim,
               green center diamond, Doom palette ranges) so
               the exit is never invisible. */
            int u, v;
            for (v = 0; v < 64; v++)
                for (u = 0; u < 64; u++) {
                    int border = u < 5 || u > 58 || v < 5 || v > 58;
                    int diamond = abs(u - 32) + abs(v - 32) < 10;
                    sc->exit_flat[v * 64 + u] = (unsigned char)
                        (border ? 104 : diamond ? 121 : 100);
                }
            sc->has_exit_flat = 1;
        }
    }
    return 0;
}

void scene_free(scene_t *sc)
{
    doom_tex_free(&sc->wall);
    doom_tex_free(&sc->door);
    doom_pic_free(&sc->enemy);
    doom_pic_free(&sc->key);
    doom_pic_free(&sc->health);
    doom_pic_free(&sc->ammo);
    doom_pic_free(&sc->armor);
    doom_pic_free(&sc->weapon);
    doom_pic_free(&sc->weapon_flash);
}

/* ------------------------------------------------------------------ */
/* Movement                                                            */
/* ------------------------------------------------------------------ */

#define PLAYER_RADIUS 0.2

static int box_hits_solid(const level *lv, double cx, double cy)
{
    int x0 = (int)floor(cx - PLAYER_RADIUS), x1 = (int)floor(cx + PLAYER_RADIUS);
    int y0 = (int)floor(cy - PLAYER_RADIUS), y1 = (int)floor(cy + PLAYER_RADIUS);
    int x, y;
    for (y = y0; y <= y1; y++)
        for (x = x0; x <= x1; x++)
            if (level_solid(lv, x, y)) return 1;
    return 0;
}

void player_step(const level *lv, player_t *pl, double vx, double vy, double dt)
{
    double nx = pl->x + vx * dt;
    double ny;
    if (!box_hits_solid(lv, nx, pl->y)) pl->x = nx;
    ny = pl->y + vy * dt;
    if (!box_hits_solid(lv, pl->x, ny)) pl->y = ny;
}

void player_walk(const level *lv, player_t *pl, double fwd, double strafe)
{
    const double speed = 3.2; /* cells per second */
    double dist, dx, dy, rx, ry, vx, vy, len;
    int steps, i;
    /* Clamp a single walk command so a bad script value cannot turn
       into an effectively endless substep loop. */
    if (fwd > 64.0) fwd = 64.0;
    if (fwd < -64.0) fwd = -64.0;
    if (strafe > 64.0) strafe = 64.0;
    if (strafe < -64.0) strafe = -64.0;
    dist = fabs(fwd) + fabs(strafe);
    dx = cos(pl->angle); dy = sin(pl->angle);
    rx = -dy; ry = dx; /* right vector */
    vx = dx * fwd + rx * strafe;
    vy = dy * fwd + ry * strafe;
    len = sqrt(vx * vx + vy * vy);
    if (len < 1e-9) return;
    vx = vx / len * speed;
    vy = vy / len * speed;
    steps = (int)(dist / speed * 240.0) + 1;
    for (i = 0; i < steps; i++)
        player_step(lv, pl, vx, vy, 1.0 / 240.0);
}

/* ------------------------------------------------------------------ */
/* Rendering                                                           */
/* ------------------------------------------------------------------ */

typedef struct {
    const entity *ent;
    double dist2;
} sprite_job;

static int cmp_sprite_desc(const void *a, const void *b)
{
    double da = ((const sprite_job *)a)->dist2;
    double db = ((const sprite_job *)b)->dist2;
    return da < db ? 1 : (da > db ? -1 : 0);
}

void scene_render(const wadfile *wad, const level *lv, const scene_t *sc,
                  const player_t *pl, image *fb, double fov_deg)
{
    const int W = fb->w, H = fb->h;
    /* Work on a clamped copy of the camera. A script file can
       put the camera at positions no game can reach (the
       scripted front end takes pos verbatim), and the DDA's
       int casts and cell steps overflow there. Any position a
       game can produce sits far inside this range, so real
       renders are bit-for-bit unaffected. */
    player_t plv = *pl;
    if (!(plv.x >= -512.0 && plv.x <= 512.0)) plv.x = 0.5;
    if (!(plv.y >= -512.0 && plv.y <= 512.0)) plv.y = 0.5;
    if (!(plv.angle >= -1e6 && plv.angle <= 1e6)) plv.angle = 0.0;
    double dirx = cos(plv.angle), diry = sin(plv.angle);
    double t = tan(fov_deg * 0.5 * M_PI / 180.0);
    double planex = -diry * t, planey = dirx * t;
    double *zbuf;
    int x, y;

    zbuf = (double *)malloc(sizeof(double) * (size_t)W);
    if (!zbuf) return;

    /* Ceiling and floor: flat colors with a mild vertical gradient
       (fixed point scale, deterministic). */
    for (y = 0; y < H; y++) {
        unsigned char r, g, b;
        if (y < H / 2) {
            int f = 1024 - (H / 2 - y) * 256 / (H / 2 + 1); /* 768..1024 */
            r = (unsigned char)(sc->ceil_rgb[0] * f / 1024);
            g = (unsigned char)(sc->ceil_rgb[1] * f / 1024);
            b = (unsigned char)(sc->ceil_rgb[2] * f / 1024);
        } else {
            int f = 768 + (y - H / 2) * 256 / (H / 2 + 1); /* 768..1024 */
            r = (unsigned char)(sc->floor_rgb[0] * f / 1024);
            g = (unsigned char)(sc->floor_rgb[1] * f / 1024);
            b = (unsigned char)(sc->floor_rgb[2] * f / 1024);
        }
        for (x = 0; x < W; x++)
            img_put(fb, x, y, r, g, b);
    }

    /* Walls: one DDA ray per column. */
    for (x = 0; x < W; x++) {
        double camx = 2.0 * x / (double)W - 1.0;
        double rdx = dirx + planex * camx;
        double rdy = diry + planey * camx;
        int mapx = (int)plv.x, mapy = (int)plv.y;
        double ddx = rdx == 0 ? 1e30 : fabs(1.0 / rdx);
        double ddy = rdy == 0 ? 1e30 : fabs(1.0 / rdy);
        int stepx, stepy, side = 0, hit = 0, guard = 0;
        double sdx, sdy, perp;
        double doorperp = -1.0; /* nearest opened door crossed */
        int doorside = 0;
        char cell = '#';
        const doom_tex *tex;
        int lineh, y0, y1, levelshade;
        double wallx, step, texpos;

        if (rdx < 0) { stepx = -1; sdx = (plv.x - mapx) * ddx; }
        else         { stepx = 1;  sdx = (mapx + 1.0 - plv.x) * ddx; }
        if (rdy < 0) { stepy = -1; sdy = (plv.y - mapy) * ddy; }
        else         { stepy = 1;  sdy = (mapy + 1.0 - plv.y) * ddy; }

        /* level_at returns '#' out of bounds, so the walk always
           terminates; the guard is a belt-and-braces cap so no
           malformed state can ever spin here. */
        while (!hit) {
            if (sdx < sdy) { sdx += ddx; mapx += stepx; side = 0; }
            else           { sdy += ddy; mapy += stepy; side = 1; }
            cell = level_at(lv, mapx, mapy);
            if (cell == '#' || cell == 'D') hit = 1;
            else if (cell == 'd' && doorperp < 0.0) {
                /* Remember the first opened door this ray passes
                   through; its raised leaf is drawn below. */
                doorperp = side == 0 ? sdx - ddx : sdy - ddy;
                doorside = side;
            }
            if (++guard > 8192) { cell = '#'; hit = 1; }
        }
        perp = side == 0 ? sdx - ddx : sdy - ddy;
        if (perp < 1e-6) perp = 1e-6;
        zbuf[x] = perp;

        tex = (cell == 'D') ? &sc->door : &sc->wall;
        lineh = (int)(H / perp);
        y0 = H / 2 - lineh / 2;
        y1 = H / 2 + lineh / 2;

        wallx = side == 0 ? plv.y + perp * rdy : plv.x + perp * rdx;
        wallx -= floor(wallx);
        {
            int texx = (int)(wallx * tex->w);
            if (side == 0 && rdx > 0) texx = tex->w - texx - 1;
            if (side == 1 && rdy < 0) texx = tex->w - texx - 1;
            if (texx < 0) texx = 0;
            if (texx >= tex->w) texx = tex->w - 1;

            levelshade = (int)(perp * 3.0) + (side == 1 ? 5 : 0);
            if (levelshade > 31) levelshade = 31;
            step = (double)tex->h / (double)lineh;
            {
                /* Sample from the first VISIBLE row: when the slice
                   is taller than the screen (y0 < 0) the texture
                   coordinate must start partway down the texture,
                   not at its top. */
                int ys = y0 < 0 ? 0 : y0;
                int ye = y1 > H ? H : y1;
                texpos = (ys - y0) * step;
                for (y = ys; y < ye; y++) {
                    int texy = (int)texpos % tex->h;
                    unsigned char c, rgb[3];
                    if (texy < 0) texy += tex->h;
                    c = tex->idx[texy * tex->w + texx];
                    wad_shade(wad, levelshade, c, rgb);
                    img_put(fb, x, y, rgb[0], rgb[1], rgb[2]);
                    texpos += step;
                }
            }
        }

        /* Opened door crossed by this ray: draw the raised leaf,
           the top quarter of the door texture hanging at the top
           of the doorway, over whatever wall stands behind it.
           (Sprites between the door plane and that wall can
           overdraw the leaf; a rare, physically plausible
           overlap, accepted in this prototype.) */
        if (doorperp > 0.0) {
            const doom_tex *dtex = &sc->door;
            double dperp = doorperp < 1e-6 ? 1e-6 : doorperp;
            int dlineh = (int)(H / dperp);
            if (dlineh > 0) {
                int dy0 = H / 2 - dlineh / 2;
                int band = dlineh / 4;
                double dwallx = doorside == 0 ? plv.y + dperp * rdy
                                              : plv.x + dperp * rdx;
                int dtexx, dshade, dys, dye;
                double dstep, dtexpos;
                dwallx -= floor(dwallx);
                dtexx = (int)(dwallx * dtex->w);
                if (doorside == 0 && rdx > 0) dtexx = dtex->w - dtexx - 1;
                if (doorside == 1 && rdy < 0) dtexx = dtex->w - dtexx - 1;
                if (dtexx < 0) dtexx = 0;
                if (dtexx >= dtex->w) dtexx = dtex->w - 1;
                dshade = (int)(dperp * 3.0) + (doorside == 1 ? 5 : 0);
                if (dshade > 31) dshade = 31;
                dstep = (double)dtex->h / (double)dlineh;
                dys = dy0 < 0 ? 0 : dy0;
                dye = dy0 + band > H ? H : dy0 + band;
                dtexpos = (dys - dy0) * dstep;
                for (y = dys; y < dye; y++) {
                    int dtexy = (int)dtexpos % dtex->h;
                    unsigned char c, rgb[3];
                    if (dtexy < 0) dtexy += dtex->h;
                    c = dtex->idx[dtexy * dtex->w + dtexx];
                    wad_shade(wad, dshade, c, rgb);
                    img_put(fb, x, y, rgb[0], rgb[1], rgb[2]);
                    dtexpos += dstep;
                }
            }
        }
    }

    /* Sprites: billboards, farthest first, per column depth test. */
    if (lv->nents > 0) {
        sprite_job *jobs = (sprite_job *)malloc(sizeof(sprite_job) * (size_t)lv->nents);
        if (jobs) {
            int i, n = 0;
            double invdet;
            for (i = 0; i < lv->nents; i++) {
                double dx, dy;
                if (lv->ents[i].taken) continue; /* consumed pickup */
                dx = lv->ents[i].x - plv.x;
                dy = lv->ents[i].y - plv.y;
                jobs[n].ent = &lv->ents[i];
                jobs[n].dist2 = dx * dx + dy * dy;
                n++;
            }
            qsort(jobs, (size_t)n, sizeof(sprite_job), cmp_sprite_desc);
            invdet = 1.0 / (planex * diry - dirx * planey);
            for (i = 0; i < n; i++) {
                const entity *e = jobs[i].ent;
                const doom_pic *pic = NULL;
                double relx = e->x - plv.x, rely = e->y - plv.y;
                double trx = invdet * (diry * relx - dirx * rely);
                double depth = invdet * (-planey * relx + planex * rely);
                int screenx, sprh, sprw, x0, x1, yy0, yy1, stripe;
                int levelshade;
                if (e->kind == 'E' && sc->has_enemy) pic = &sc->enemy;
                else if (e->kind == 'K' && sc->has_key) pic = &sc->key;
                else if (e->kind == 'H' && sc->has_health) pic = &sc->health;
                else if (e->kind == 'A' && sc->has_ammo) pic = &sc->ammo;
                else if (e->kind == 'R' && sc->has_armor) pic = &sc->armor;
                if (!pic || depth <= 0.1) continue;

                screenx = (int)((W / 2.0) * (1.0 + trx / depth));
                sprh = (int)((H / depth) * (pic->h / 64.0));
                sprw = (int)((H / depth) * (pic->w / 64.0));
                if (sprh <= 0 || sprw <= 0) continue;
                yy1 = H / 2 + (int)((H / depth) / 2.0); /* floor line */
                yy0 = yy1 - sprh;
                x0 = screenx - sprw / 2 +
                     (int)((pic->w / 2 - pic->leftoffset) * (sprw / (double)pic->w));
                x1 = x0 + sprw;
                levelshade = (int)(depth * 3.0);
                if (levelshade > 31) levelshade = 31;
                for (stripe = x0 < 0 ? 0 : x0; stripe < (x1 > W ? W : x1); stripe++) {
                    int texx;
                    if (depth >= zbuf[stripe]) continue;
                    texx = (int)(((long)(stripe - x0) * pic->w) / sprw);
                    if (texx < 0 || texx >= pic->w) continue;
                    for (y = yy0 < 0 ? 0 : yy0; y < (yy1 > H ? H : yy1); y++) {
                        int texy = (int)(((long)(y - yy0) * pic->h) / sprh);
                        unsigned char c, rgb[3];
                        if (texy < 0 || texy >= pic->h) continue;
                        if (!pic->alpha[texy * pic->w + texx]) continue;
                        c = pic->idx[texy * pic->w + texx];
                        wad_shade(wad, levelshade, c, rgb);
                        /* A freshly hit enemy flashes: its shaded
                           color is blended half way to white for
                           a few ticks, a brightening in every
                           channel by construction. Presentation
                           only: hit_flash is written where the
                           hit lands and read nowhere but here. */
                        if (e->kind == 'E' && e->hit_flash > 0) {
                            int ch;
                            for (ch = 0; ch < 3; ch++)
                                rgb[ch] = (unsigned char)(rgb[ch] +
                                          (255 - rgb[ch]) / 2);
                        }
                        img_put(fb, stripe, y, rgb[0], rgb[1], rgb[2]);
                    }
                }
            }
            free(jobs);
        }
    }

    /* Exit marker: the exit is a grid character, not an entity
       (level.c), so nothing else in this renderer ever draws
       it: without a marker it reads as plain floor, and
       stepping onto it swaps the level with no visible cause,
       which players experience as a random teleport. The
       marker is a teleporter pad on the exit cell's floor,
       Doom's own level-exit device: the WAD's GATE flat,
       floor-cast per column with the same depth test as the
       sprites, lit brighter than the floor around it so it
       stays unmistakably findable. The first marker here was
       a tall sign on a post; JD's review was that it did not
       look like Doom, and the sign was retired in the same
       round that restyled the 3D renderer's pad. Presentation
       only: nothing here feeds the game, and the trigger is
       game.c's center-distance test. */
    if (lv->has_exit && sc->has_exit_flat) {
        double relx = lv->exitx - plv.x, rely = lv->exity - plv.y;
        double invdet = 1.0 / (planex * diry - dirx * planey);
        double depth = invdet * (-planey * relx + planex * rely);
        if (depth > 0.1) {
            /* the pad's floor footprint: the exit cell inset
               by a small margin, like the 3D renderer's
               raised platform */
            double px0 = lv->exitx - 0.45, px1 = lv->exitx + 0.45;
            double py0 = lv->exity - 0.45, py1 = lv->exity + 0.45;
            int sx;
            for (sx = 0; sx < W; sx++) {
                double camx = 2.0 * sx / W - 1.0;
                double rdx = dirx + planex * camx;
                double rdy = diry + planey * camx;
                double t0 = 0.0, t1 = 1e30, ta, tb;
                int ytop, ybot, sy;
                /* slab test: the t range (t = perpendicular
                   distance, as ray . dir = 1) where this
                   column's ray crosses the pad footprint */
                if (fabs(rdx) > 1e-9) {
                    ta = (px0 - plv.x) / rdx; tb = (px1 - plv.x) / rdx;
                    if (ta > tb) { double q = ta; ta = tb; tb = q; }
                    if (ta > t0) t0 = ta;
                    if (tb < t1) t1 = tb;
                } else if (plv.x < px0 || plv.x > px1) continue;
                if (fabs(rdy) > 1e-9) {
                    ta = (py0 - plv.y) / rdy; tb = (py1 - plv.y) / rdy;
                    if (ta > tb) { double q = ta; ta = tb; tb = q; }
                    if (ta > t0) t0 = ta;
                    if (tb < t1) t1 = tb;
                } else if (plv.y < py0 || plv.y > py1) continue;
                if (t0 >= t1 || t1 <= 0.05) continue;
                if (t0 < 0.05) t0 = 0.05;
                if (t0 >= zbuf[sx]) continue; /* wall in front */
                if (t1 > zbuf[sx]) t1 = zbuf[sx];
                /* rows: y = H/2 + (H/2)/t, so the far edge
                   (t1) is the higher row, the near edge (t0)
                   the lower one */
                ytop = H / 2 + (int)((H * 0.5) / t1);
                ybot = H / 2 + (int)((H * 0.5) / t0);
                if (ytop < H / 2 + 1) ytop = H / 2 + 1;
                if (ybot > H - 1) ybot = H - 1;
                for (sy = ytop; sy <= ybot; sy++) {
                    double t = (H * 0.5) / (sy - H / 2);
                    double wx, wy;
                    int u, v, lvl;
                    unsigned char c, rgb[3];
                    if (t < t0 || t > t1) continue;
                    wx = plv.x + rdx * t;
                    wy = plv.y + rdy * t;
                    u = ((int)(wx * 64.0)) & 63;
                    v = ((int)(wy * 64.0)) & 63;
                    c = sc->exit_flat[v * 64 + u];
                    lvl = (int)(t * 3.0) - 6; /* machinery glow */
                    if (lvl < 0) lvl = 0;
                    if (lvl > 31) lvl = 31;
                    wad_shade(wad, lvl, c, rgb);
                    img_put(fb, sx, sy, rgb[0], rgb[1], rgb[2]);
                }
            }
        }
    }
    free(zbuf);
}

/* The first-person overlay: crosshair and pistol view sprite.
   The pistol pictures are authored for the classic 200-line
   view, so the draw scale follows the framebuffer height; the
   sprite is anchored to the bottom center, unshaded (a view
   model sits at the camera, not in the world's light). The
   crosshair is a small plus at the exact center with a dark
   shadow pass, so it reads against bright and dark walls
   alike: the pistol resolves along that center ray, and the
   player should be able to see where it points. */
void scene_draw_weapon(const wadfile *wad, const scene_t *sc,
                       image *fb, int flash)
{
    scene_draw_weapon_at(wad, sc, fb, flash, fb->h / 2, fb->h);
}

void scene_draw_weapon_at(const wadfile *wad, const scene_t *sc,
                          image *fb, int flash, int aim_y, int ybase)
{
    static const int arm[4][2] = { { -3, 0 }, { 3, 0 }, { 0, -3 }, { 0, 3 } };
    const doom_pic *pic = NULL;
    double scale;
    int dw, dh, x0, x, y, i, cx, cy;

    cx = fb->w / 2;
    cy = aim_y;
    if (cy < 4) cy = 4;
    if (cy > fb->h - 5) cy = fb->h - 5;
    for (i = 0; i < 4; i++) {
        img_put(fb, cx + arm[i][0] + 1, cy + arm[i][1] + 1, 16, 16, 16);
        img_put(fb, cx + arm[i][0], cy + arm[i][1], 235, 235, 235);
    }

    if (flash && sc->has_weapon_flash) pic = &sc->weapon_flash;
    else if (sc->has_weapon) pic = &sc->weapon;
    if (!pic) return;

    scale = fb->h / 200.0;
    dw = (int)(pic->w * scale + 0.5);
    dh = (int)(pic->h * scale + 0.5);
    if (dw <= 0 || dh <= 0) return;
    x0 = (fb->w - dw) / 2;
    if (ybase > fb->h) ybase = fb->h; /* grip at the view's
        bottom edge: the full framebuffer height, or the top
        of the status bar when the HUD is up */
    for (y = 0; y < dh; y++) {
        int sy = ybase - dh + y;
        int texy;
        if (sy < 0 || sy >= fb->h) continue;
        texy = (int)(((long)y * pic->h) / dh);
        for (x = 0; x < dw; x++) {
            int sx = x0 + x;
            int texx;
            unsigned char c, rgb[3];
            if (sx < 0 || sx >= fb->w) continue;
            texx = (int)(((long)x * pic->w) / dw);
            if (!pic->alpha[texy * pic->w + texx]) continue;
            c = pic->idx[texy * pic->w + texx];
            wad_shade(wad, 0, c, rgb);
            img_put(fb, sx, sy, rgb[0], rgb[1], rgb[2]);
        }
    }
}
