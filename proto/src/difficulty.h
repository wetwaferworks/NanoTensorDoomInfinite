/* difficulty.h - the difficulty model (Dec 4, 2026, the
   menu round): continuous parameters, not just labels.
 *
 * JD's direction: if the game has a difficulty setting it
 * should have difficulty sliders and AI difficulty ramps in
 * the code. So the model is four continuous parameters,
 * latched once at run start the way settings and input
 * latch, printed in the run's log header, and settable three
 * ways that all land on the same four numbers: the menu's
 * presets, the menu's sliders, and DoomInfinite.ini keys.
 *
 *   enemy_damage_scale   contact damage is GAME_ENEMY_DAMAGE
 *                        times this, rounded to the nearest
 *                        integer (half up, deterministically).
 *   enemy_density_scale  the generator's dealt enemy count
 *                        scales by this (see genlib).
 *   pickup_scale         the generator's dealt pickup counts
 *                        (health, ammo, armor) scale by this,
 *                        so combat feasibility tracks density.
 *   ramp_per_level       when nonzero, the damage and density
 *                        scales grow by this fraction per
 *                        level, compounding: the effective
 *                        scale on level N is the base scale
 *                        times (1 + ramp)^(N-1), computed from
 *                        the level number alone by repeated
 *                        multiplication, so a record or replay
 *                        of level N sees exactly the scales
 *                        the live run saw. Pickups do not
 *                        ramp: the ramp is the game leaning
 *                        in, not the supplies drying up.
 *
 * STANDARD is all defaults with ramp 0: the game exactly as
 * it shipped before this round, and the headless battery's
 * definition of a run. The presets:
 *   GENTLE      damage 0.5, density 0.7, pickups 1.3, ramp 0
 *   STANDARD    damage 1.0, density 1.0, pickups 1.0, ramp 0
 *   RELENTLESS  damage 1.5, density 1.3, pickups 1.0,
 *               ramp 0.02
 *   CUSTOM      whatever the sliders (or the INI parameter
 *               keys) say; the name for "not a preset".
 *
 * The valid ranges are the slider ranges in menu.c; the
 * settings parser clamps to them, and game.c trusts values
 * inside them. */
#ifndef DIFFICULTY_H
#define DIFFICULTY_H

typedef struct {
    double enemy_damage_scale;  /* 1.0 */
    double enemy_density_scale; /* 1.0 */
    double pickup_scale;        /* 1.0 */
    double ramp_per_level;      /* 0.0 */
} difficulty_t;

enum {
    DIFF_PRESET_GENTLE = 0,
    DIFF_PRESET_STANDARD,
    DIFF_PRESET_RELENTLESS,
    DIFF_PRESET_CUSTOM,
    DIFF_PRESET_COUNT
};

/* The slider ranges: every path that sets a parameter
   (menu sliders, the INI, a record header) clamps to them. */
#define DIFF_DAMAGE_MIN 0.1
#define DIFF_DAMAGE_MAX 3.0
#define DIFF_DENSITY_MIN 0.1
#define DIFF_DENSITY_MAX 2.0
#define DIFF_PICKUP_MIN 0.5
#define DIFF_PICKUP_MAX 2.0
#define DIFF_RAMP_MIN 0.0
#define DIFF_RAMP_MAX 0.10

static inline difficulty_t difficulty_defaults(void)
{
    difficulty_t d;
    d.enemy_damage_scale = 1.0;
    d.enemy_density_scale = 1.0;
    d.pickup_scale = 1.0;
    d.ramp_per_level = 0.0;
    return d;
}

static inline difficulty_t difficulty_preset_values(int preset)
{
    difficulty_t d = difficulty_defaults();
    switch (preset) {
    case DIFF_PRESET_GENTLE:
        d.enemy_damage_scale = 0.5;
        d.enemy_density_scale = 0.7;
        d.pickup_scale = 1.3;
        break;
    case DIFF_PRESET_RELENTLESS:
        d.enemy_damage_scale = 1.5;
        d.enemy_density_scale = 1.3;
        d.pickup_scale = 1.0;
        d.ramp_per_level = 0.02;
        break;
    default: /* STANDARD, CUSTOM, out of range: the defaults */
        break;
    }
    return d;
}

static inline const char *difficulty_preset_name(int preset)
{
    switch (preset) {
    case DIFF_PRESET_GENTLE:     return "GENTLE";
    case DIFF_PRESET_STANDARD:   return "STANDARD";
    case DIFF_PRESET_RELENTLESS: return "RELENTLESS";
    default:                     return "CUSTOM";
    }
}

/* 1 when d is exactly the STANDARD numbers: the shipped
   game, and the only difficulty the headless battery runs. */
static inline int difficulty_is_standard(const difficulty_t *d)
{
    return d->enemy_damage_scale == 1.0 &&
           d->enemy_density_scale == 1.0 &&
           d->pickup_scale == 1.0 &&
           d->ramp_per_level == 0.0;
}

/* The preset d matches exactly, or DIFF_PRESET_CUSTOM. */
static inline int difficulty_matching_preset(const difficulty_t *d)
{
    int p;
    for (p = 0; p < DIFF_PRESET_CUSTOM; p++) {
        difficulty_t pv = difficulty_preset_values(p);
        if (d->enemy_damage_scale == pv.enemy_damage_scale &&
            d->enemy_density_scale == pv.enemy_density_scale &&
            d->pickup_scale == pv.pickup_scale &&
            d->ramp_per_level == pv.ramp_per_level)
            return p;
    }
    return DIFF_PRESET_CUSTOM;
}

static inline double difficulty_clamp(double v, double lo, double hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static inline void difficulty_sanitize(difficulty_t *d)
{
    d->enemy_damage_scale = difficulty_clamp(
        d->enemy_damage_scale, DIFF_DAMAGE_MIN, DIFF_DAMAGE_MAX);
    d->enemy_density_scale = difficulty_clamp(
        d->enemy_density_scale, DIFF_DENSITY_MIN, DIFF_DENSITY_MAX);
    d->pickup_scale = difficulty_clamp(
        d->pickup_scale, DIFF_PICKUP_MIN, DIFF_PICKUP_MAX);
    d->ramp_per_level = difficulty_clamp(
        d->ramp_per_level, DIFF_RAMP_MIN, DIFF_RAMP_MAX);
}

/* The ramp factor for a 1-based level number: (1+ramp)^(N-1)
   by repeated multiplication from the level number alone.
   Level 1 is always the base scales, ramp or not. */
static inline double difficulty_ramp_factor(const difficulty_t *d,
                                            int level_no)
{
    double f = 1.0;
    int i;
    if (level_no < 1) level_no = 1;
    for (i = 1; i < level_no; i++)
        f *= 1.0 + d->ramp_per_level;
    return f;
}

/* Effective scales on a 1-based level number. */
static inline double difficulty_eff_damage(const difficulty_t *d,
                                           int level_no)
{
    return d->enemy_damage_scale *
           difficulty_ramp_factor(d, level_no);
}

static inline double difficulty_eff_density(const difficulty_t *d,
                                            int level_no)
{
    return d->enemy_density_scale *
           difficulty_ramp_factor(d, level_no);
}

#endif
