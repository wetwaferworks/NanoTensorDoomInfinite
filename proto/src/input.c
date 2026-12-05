/* input.c - see input.h for the design. Pure C, libc + libm. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "input.h"

int32_t input_quantize(double v)
{
    return (int32_t)lrint(v * 1000.0);
}

double input_unquantize(int32_t m)
{
    return (double)m / 1000.0;
}

void input_latch_reset(input_latch_t *l)
{
    memset(&l->cur, 0, sizeof(l->cur));
}

void input_latch_sample(input_latch_t *l, const tick_input_t *keys,
                        long acc_dx, long acc_dy)
{
    l->cur.fwd_m = keys->fwd_m;
    l->cur.strafe_m = keys->strafe_m;
    l->cur.turn_m = keys->turn_m;
    l->cur.speed_m = keys->speed_m;
    l->cur.fire = keys->fire;
    l->cur.mdx += (int32_t)acc_dx;
    l->cur.mdy += (int32_t)acc_dy;
}

tick_input_t input_latch_consume(input_latch_t *l)
{
    tick_input_t eff = l->cur;
    l->cur.mdx = 0;
    l->cur.mdy = 0;
    return eff;
}

void input_apply_tick(game_t *g, const tick_input_t *in)
{
    double dx, dy, vx, vy;
    if (in->fire) game_fire(g);
    if (in->mdx != 0 || in->mdy != 0) {
        g->pl.angle += (double)in->mdx * INPUT_MOUSE_SENS;
        g->pl.pitch -= (double)in->mdy * INPUT_MOUSE_SENS;
        if (g->pl.pitch > INPUT_PITCH_LIMIT) g->pl.pitch = INPUT_PITCH_LIMIT;
        if (g->pl.pitch < -INPUT_PITCH_LIMIT) g->pl.pitch = -INPUT_PITCH_LIMIT;
    }
    g->pl.angle += input_unquantize(in->turn_m) * 2.4 * GAME_TICK_DT;
    dx = cos(g->pl.angle);
    dy = sin(g->pl.angle);
    vx = (dx * input_unquantize(in->fwd_m) -
          dy * input_unquantize(in->strafe_m)) * input_unquantize(in->speed_m);
    vy = (dy * input_unquantize(in->fwd_m) +
          dx * input_unquantize(in->strafe_m)) * input_unquantize(in->speed_m);
    game_tick(g, vx, vy);
}

/* ---------------------------------------------------------------- */
/* The record                                                       */
/* ---------------------------------------------------------------- */

int input_record_header_d(FILE *fp, int seed_mode, uint64_t seed,
                          const char *level_path,
                          const difficulty_t *diff)
{
    if (fprintf(fp, "# NanoTensor Doom: Infinite input record v1\n") < 0)
        return -1;
    if (fprintf(fp, "# rate %d\n", GAME_TICK_RATE) < 0) return -1;
    /* The difficulty rides in a comment line: a reader that
       predates the menu round skips it and replays at
       STANDARD, and a current reader restores the run's own
       settings exactly (%.17g round-trips a double). At
       STANDARD nothing is written: the header is the shipped
       one, byte for byte. */
    if (diff && !difficulty_is_standard(diff)) {
        if (fprintf(fp, "# difficulty dmg=%.17g den=%.17g"
                    " pick=%.17g ramp=%.17g\n",
                    diff->enemy_damage_scale,
                    diff->enemy_density_scale,
                    diff->pickup_scale,
                    diff->ramp_per_level) < 0)
            return -1;
    }
    if (seed_mode) {
        if (fprintf(fp, "seed %llu\n", (unsigned long long)seed) < 0)
            return -1;
    } else {
        if (fprintf(fp, "level %s\n", level_path) < 0) return -1;
    }
    return 0;
}

int input_record_header(FILE *fp, int seed_mode, uint64_t seed,
                        const char *level_path)
{
    return input_record_header_d(fp, seed_mode, seed, level_path,
                                 NULL);
}

int input_record_tick(FILE *fp, long tick, const tick_input_t *in)
{
    if (fprintf(fp, "%ld %d %d %d %d %d %d %d\n", tick,
                (int)in->fwd_m, (int)in->strafe_m, (int)in->turn_m,
                (int)in->speed_m, (int)in->fire,
                (int)in->mdx, (int)in->mdy) < 0)
        return -1;
    return 0;
}

/* Read one line, skipping comments and blanks. Returns 1 when a
   content line was read into buf, 0 at end of file. */
static int record_line(FILE *fp, char *buf, int cap)
{
    for (;;) {
        char *p;
        if (!fgets(buf, cap, fp)) return 0;
        p = buf;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == '\n' || *p == '\r' || *p == 0) continue;
        if (p != buf) memmove(buf, p, strlen(p) + 1);
        return 1;
    }
}

int input_record_read_header_d(FILE *fp, int *seed_mode,
                               uint64_t *seed, char *level_path,
                               int cap, difficulty_t *diff)
{
    char buf[1024];
    if (diff) *diff = difficulty_defaults();
    /* Read raw lines: comment lines are scanned for the
       difficulty line before the seed/level content line
       ends the header. */
    for (;;) {
        char *p;
        if (!fgets(buf, (int)sizeof(buf), fp)) return -1;
        p = buf;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#') {
            if (diff && strncmp(p, "# difficulty ", 13) == 0) {
                double dmg, den, pick, ramp;
                if (sscanf(p + 13, "dmg=%lf den=%lf pick=%lf"
                           " ramp=%lf",
                           &dmg, &den, &pick, &ramp) == 4) {
                    diff->enemy_damage_scale = dmg;
                    diff->enemy_density_scale = den;
                    diff->pickup_scale = pick;
                    diff->ramp_per_level = ramp;
                    difficulty_sanitize(diff);
                }
            }
            continue;
        }
        if (*p == '\n' || *p == '\r' || *p == 0) continue;
        break;
    }
    {
        char *p = buf;
        char *nl;
        while (*p == ' ' || *p == '\t') p++;
        if (strncmp(p, "seed ", 5) == 0) {
            char *end = NULL;
            unsigned long long v = strtoull(p + 5, &end, 0);
            if (end == p + 5) return -1;
            *seed_mode = 1;
            *seed = (uint64_t)v;
            return 0;
        }
        if (strncmp(p, "level ", 6) != 0) return -1;
        p += 6;
        nl = strchr(p, '\n');
        if (nl) *nl = 0;
        nl = strchr(p, '\r');
        if (nl) *nl = 0;
        if ((int)strlen(p) >= cap) return -1;
        strcpy(level_path, p);
        *seed_mode = 0;
        return 0;
    }
}

int input_record_read_header(FILE *fp, int *seed_mode, uint64_t *seed,
                             char *level_path, int cap)
{
    return input_record_read_header_d(fp, seed_mode, seed,
                                      level_path, cap, NULL);
}

int input_record_read_tick(FILE *fp, long *tick, tick_input_t *in)
{
    char buf[1024];
    long t;
    int fwd, strafe, turn, speed, fire, mdx, mdy;
    if (!record_line(fp, buf, (int)sizeof(buf))) return 0;
    if (sscanf(buf, "%ld %d %d %d %d %d %d %d",
               &t, &fwd, &strafe, &turn, &speed, &fire, &mdx, &mdy) != 8)
        return -1;
    *tick = t;
    in->fwd_m = fwd;
    in->strafe_m = strafe;
    in->turn_m = turn;
    in->speed_m = speed;
    in->fire = fire;
    in->mdx = mdx;
    in->mdy = mdy;
    return 1;
}
