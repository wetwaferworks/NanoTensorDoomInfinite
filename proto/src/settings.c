/* settings.c - the DoomInfinite.ini parser. See settings.h
   for the contract. Pure C, libc only. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "settings.h"

#define MAX_NOTES 16   /* unknown keys / bad lines remembered */
#define NOTE_LEN 80

/* Notes collected while parsing, reported after the parse
   when (and only when) the diagnostics end up on: an unknown
   key early in the file cannot know yet whether a later line
   turns the diagnostics on. */
static char g_notes[MAX_NOTES][NOTE_LEN];
static int g_note_count = 0;

static void note(const char *fmt, const char *arg, long num)
{
    if (g_note_count >= MAX_NOTES) return;
    if (arg)
        snprintf(g_notes[g_note_count], NOTE_LEN, fmt, arg);
    else
        snprintf(g_notes[g_note_count], NOTE_LEN, fmt, num);
    g_note_count++;
}

/* The default DoomInfinite.ini, byte for byte the sample
   that ships in play/: the text settings_ensure_file
   writes beside the executable on a first run. Keep the
   two in step; the round that introduced the generation
   verified them identical by diff. */
static const char DEFAULT_INI_TEXT[] =
    "# DoomInfinite.ini: settings for NanoTensor Doom: Infinite.\n"
    "#\n"
    "# This file lives next to DoomInfinite.exe. The game reads it\n"
    "# once, at startup, before the window opens; nothing re-reads\n"
    "# it while you play.\n"
    "#\n"
    "# If no DoomInfinite.ini exists when the game starts, the\n"
    "# game writes one itself: this exact text, every key at its\n"
    "# default, beside the executable, and then reads it. It only\n"
    "# ever writes the file when there is none; an existing file,\n"
    "# even an empty one, is never overwritten. (If the write\n"
    "# cannot be done, the game quietly plays on the defaults.) Every key is optional, and every key is\n"
    "# commented out below, so the file as shipped changes nothing:\n"
    "# the defaults are the game's shipped behavior. To change a\n"
    "# setting, copy its line, remove the leading #, and edit the\n"
    "# value. Lines starting with # or ; are comments. Where a\n"
    "# command line option exists for the same thing, the command\n"
    "# line wins over this file.\n"
    "#\n"
    "# The headless test driver ignores this file completely, by\n"
    "# design: test runs are the same with or without it.\n"
    "\n"
    "# audio_debug: the sound module's diagnostics. With this on,\n"
    "# the console behind the game narrates what the sound module\n"
    "# finds in the WAD (the instrument bank, the effect samples)\n"
    "# and, for every level, which music lump it tried and how the\n"
    "# parse went. This is the switch for hunting sound problems;\n"
    "# it used to need the DOOM_AUDIO_DEBUG environment variable,\n"
    "# which still works and, when set, wins over this key.\n"
    "#audio_debug = 0\n"
    "\n"
    "# seed: the endless-mode seed for a double-click launch (the\n"
    "# --seed command line wins when one is given). Same seed,\n"
    "# same endless chain of levels, every time.\n"
    "#seed = 1337\n"
    "\n"
    "# renderer: the view the game starts in. 3d is the true-3D\n"
    "# view; raycast is the older DDA raycaster (the --raycast\n"
    "# command line wins when given). Either way, a level the 3D\n"
    "# view cannot serve falls back to the raycaster for that\n"
    "# level, as always.\n"
    "#renderer = 3d\n"
    "\n"
    "# mute: start with the sound muted. M in the game mutes and\n"
    "# unmutes either way.\n"
    "#mute = 0\n"
    "\n"
    "# wad: a WAD file to load instead of the folder scan\n"
    "# (double-click launches only; a WAD named on the command\n"
    "# line wins). The path is used exactly as written, so a bare\n"
    "# filename means \"the folder the game was launched from\".\n"
    "# The scan it replaces is: DOOM2.WAD, doom2.wad, DOOM.WAD,\n"
    "# doom.wad, freedoom2.wad, assets\\freedoom2.wad.\n"
    "#wad =\n"
    "\n"
    "# record: write a tick-indexed input record of the session\n"
    "# to this path, the same record the --record command line\n"
    "# writes (which wins when given). A record replays tick for\n"
    "# tick through the headless driver's --replay mode. There is\n"
    "# no replay key here on purpose: replay is a headless mode,\n"
    "# and headless ignores this file.\n"
    "#record =\n"
    "\n"
    "# difficulty: how hard the endless run is. A preset name\n"
    "# (gentle, standard, relentless) or the four numbers below\n"
    "# for a custom mix; the menu in the game edits these same\n"
    "# keys and writes them back here. standard is the game as\n"
    "# it shipped: damage 1.0, density 1.0, pickups 1.0, ramp 0.\n"
    "# The ramp grows the damage and density scales by that\n"
    "# fraction again on every new level (0.02 is +2% a level,\n"
    "# compounding), computed from the level number alone.\n"
    "#difficulty = standard\n"
    "#enemy_damage_scale = 1.0\n"
    "#enemy_density_scale = 1.0\n"
    "#pickup_scale = 1.0\n"
    "#ramp_per_level = 0.0\n"
    ;

static int ci_equal(const char *a, const char *b)
{
    while (*a && *b) {
        char ca = *a, cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb) return 0;
        a++;
        b++;
    }
    return *a == *b;
}

/* Parse a boolean value: 1 on success and *out set. */
static int parse_bool(const char *v, int *out)
{
    if (ci_equal(v, "1") || ci_equal(v, "on") ||
        ci_equal(v, "true") || ci_equal(v, "yes")) {
        *out = 1;
        return 1;
    }
    if (ci_equal(v, "0") || ci_equal(v, "off") ||
        ci_equal(v, "false") || ci_equal(v, "no")) {
        *out = 0;
        return 1;
    }
    return 0;
}

static char *trim(char *p)
{
    char *end;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
        p++;
    end = p + strlen(p);
    while (end > p && (end[-1] == ' ' || end[-1] == '\t' ||
                       end[-1] == '\r' || end[-1] == '\n'))
        *--end = 0;
    return p;
}

static void apply_line(settings_t *s, char *line, long lineno)
{
    char *p = trim(line);
    char *eq, *key, *val;
    if (*p == 0 || *p == '#' || *p == ';') return;
    if (*p == '[') return; /* a section header: tolerated, unused */
    eq = strchr(p, '=');
    if (!eq) {
        note("settings: line %ld has no '='; skipped", NULL, lineno);
        return;
    }
    *eq = 0;
    key = trim(p);
    val = trim(eq + 1);
    if (ci_equal(key, "audio_debug")) {
        int b;
        if (parse_bool(val, &b)) s->audio_debug = b;
        else note("settings: line %ld: bad audio_debug value; skipped",
                  NULL, lineno);
    } else if (ci_equal(key, "mute")) {
        int b;
        if (parse_bool(val, &b)) s->mute = b;
        else note("settings: line %ld: bad mute value; skipped",
                  NULL, lineno);
    } else if (ci_equal(key, "seed")) {
        char *end = NULL;
        unsigned long long v;
        if (val[0] == '-') {
            note("settings: line %ld: bad seed value; skipped",
                 NULL, lineno);
            return;
        }
        v = strtoull(val, &end, 0);
        if (end == val || *end != 0) {
            note("settings: line %ld: bad seed value; skipped",
                 NULL, lineno);
        } else {
            s->seed = (uint64_t)v;
            s->have_seed = 1;
        }
    } else if (ci_equal(key, "renderer")) {
        if (ci_equal(val, "3d")) s->renderer = SETTINGS_RENDERER_3D;
        else if (ci_equal(val, "raycast"))
            s->renderer = SETTINGS_RENDERER_RAYCAST;
        else note("settings: line %ld: bad renderer value; skipped",
                  NULL, lineno);
    } else if (ci_equal(key, "wad")) {
        strncpy(s->wad, val, SETTINGS_PATH_MAX - 1);
        s->wad[SETTINGS_PATH_MAX - 1] = 0;
    } else if (ci_equal(key, "record")) {
        strncpy(s->record, val, SETTINGS_PATH_MAX - 1);
        s->record[SETTINGS_PATH_MAX - 1] = 0;
    } else if (ci_equal(key, "difficulty")) {
        if (ci_equal(val, "gentle"))
            s->diff = difficulty_preset_values(DIFF_PRESET_GENTLE);
        else if (ci_equal(val, "standard"))
            s->diff = difficulty_preset_values(DIFF_PRESET_STANDARD);
        else if (ci_equal(val, "relentless"))
            s->diff = difficulty_preset_values(DIFF_PRESET_RELENTLESS);
        else if (ci_equal(val, "custom")) {
            /* the name alone changes nothing: the parameter
               keys carry the custom values */
        } else
            note("settings: line %ld: bad difficulty value; skipped",
                 NULL, lineno);
    } else if (ci_equal(key, "enemy_damage_scale") ||
               ci_equal(key, "enemy_density_scale") ||
               ci_equal(key, "pickup_scale") ||
               ci_equal(key, "ramp_per_level")) {
        char *end = NULL;
        double v = strtod(val, &end);
        if (end == val || *end != 0) {
            char buf[NOTE_LEN];
            snprintf(buf, sizeof(buf),
                     "settings: line %ld: bad %s value; skipped",
                     lineno, key);
            note("%s", buf, 0);
        } else if (ci_equal(key, "enemy_damage_scale")) {
            s->diff.enemy_damage_scale = v;
        } else if (ci_equal(key, "enemy_density_scale")) {
            s->diff.enemy_density_scale = v;
        } else if (ci_equal(key, "pickup_scale")) {
            s->diff.pickup_scale = v;
        } else {
            s->diff.ramp_per_level = v;
        }
    } else {
        char buf[NOTE_LEN];
        snprintf(buf, sizeof(buf), "settings: unknown key '%s'; ignored",
                 key);
        note("%s", buf, 0);
    }
}

void settings_defaults(settings_t *s)
{
    memset(s, 0, sizeof(*s));
    s->audio_debug = 0;
    s->mute = 0;
    s->have_seed = 0;
    s->seed = 1337;
    s->renderer = SETTINGS_RENDERER_UNSET;
    s->diff = difficulty_defaults();
    s->diff_preset = DIFF_PRESET_STANDARD;
}

/* Write the default settings file at `path`, creating it
   exclusively: the "x" mode makes the open fail when the
   file already exists, so an existing file (even an empty
   one) can never be overwritten by a first run. Returns 1
   when the file was written whole. Any failure is silent
   by design: the caller proceeds on the defaults. */
static int settings_write_default(const char *path)
{
    FILE *fp = fopen(path, "wx");
    int ok;
    if (!fp) return 0;
    ok = fputs(DEFAULT_INI_TEXT, fp) != EOF;
    if (fclose(fp) != 0) ok = 0;
    return ok;
}

int settings_load(settings_t *s, const char *dir)
{
    char path[SETTINGS_PATH_MAX + 32];
    FILE *fp = NULL;
    char line[2048];
    long lineno = 0;
    int i;

    g_note_count = 0;
    if (dir && dir[0]) {
        snprintf(path, sizeof(path), "%sDoomInfinite.ini", dir);
        fp = fopen(path, "r");
    }
    if (!fp) {
        snprintf(path, sizeof(path), "DoomInfinite.ini");
        fp = fopen(path, "r");
    }
    if (!fp) {
        /* First run (JD's direction): no settings file
           anywhere the loader looks, so the game writes
           one itself, beside the executable when a
           directory was given, holding every key at its
           default, and then reads it like any other file.
           A failed write changes nothing: defaults. */
        char target[SETTINGS_PATH_MAX + 32];
        if (dir && dir[0])
            snprintf(target, sizeof(target), "%sDoomInfinite.ini", dir);
        else
            snprintf(target, sizeof(target), "DoomInfinite.ini");
        if (settings_write_default(target)) {
            fp = fopen(target, "r");
            if (fp) {
                strncpy(path, target, sizeof(path) - 1);
                path[sizeof(path) - 1] = 0;
                s->created = 1;
            }
        }
        if (!fp) return 0;
    }
    strncpy(s->source, path, SETTINGS_PATH_MAX - 1);
    s->source[SETTINGS_PATH_MAX - 1] = 0;

    while (fgets(line, sizeof(line), fp)) {
        size_t len = strlen(line);
        lineno++;
        if (len == sizeof(line) - 1 && line[len - 1] != '\n') {
            int c;
            while ((c = fgetc(fp)) != EOF && c != '\n') { }
            note("settings: line %ld is too long; skipped", NULL, lineno);
            continue;
        }
        apply_line(s, line, lineno);
    }
    fclose(fp);

    /* Difficulty settles here, once: the parameters clamp to
       the slider ranges and the preset is whatever the four
       numbers match (CUSTOM when they match nothing). */
    difficulty_sanitize(&s->diff);
    s->diff_preset = difficulty_matching_preset(&s->diff);

    /* The notes speak only when the diagnostics are on, by
       the INI's own word or the environment override (the
       same rule audio_init applies; see audio.h). */
    if (s->audio_debug || getenv("DOOM_AUDIO_DEBUG")) {
        for (i = 0; i < g_note_count; i++)
            fprintf(stderr, "%s\n", g_notes[i]);
        if (g_note_count == MAX_NOTES)
            fprintf(stderr, "settings: further notes suppressed\n");
    }
    return 1;
}

/* ---------------------------------------------------------------- */
/* Writing the difficulty back (the menu round)                     */
/* ---------------------------------------------------------------- */

static int is_difficulty_key_line(const char *line)
{
    static const char *const keys[5] = {
        "difficulty", "enemy_damage_scale", "enemy_density_scale",
        "pickup_scale", "ramp_per_level"
    };
    char key[64];
    const char *p = line;
    size_t n = 0;
    int i;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '#' || *p == ';' || *p == 0 || *p == '\n') return 0;
    while (p[n] && p[n] != '=' && p[n] != ' ' && p[n] != '\t' &&
           p[n] != '\r' && p[n] != '\n') {
        if (n >= sizeof(key) - 1) return 0;
        key[n] = p[n];
        n++;
    }
    key[n] = 0;
    if (n == 0) return 0;
    for (i = 0; i < 5; i++)
        if (ci_equal(key, keys[i])) return 1;
    return 0;
}

int settings_save_difficulty(const char *path,
                             const difficulty_t *diff, int preset)
{
    FILE *fp;
    char line[2048];
    char **kept = NULL;
    size_t nkept = 0, cap = 0;
    int ok = 1;

    fp = fopen(path, "r");
    if (!fp) {
        /* No file yet: create it with the default text first
           (the first-run rule), then rewrite it below. */
        if (!settings_write_default(path)) return 0;
        fp = fopen(path, "r");
        if (!fp) return 0;
    }
    while (fgets(line, sizeof(line), fp)) {
        size_t len = strlen(line);
        if (len == sizeof(line) - 1 && line[len - 1] != '\n') {
            int c; /* an over-long line: kept whole regardless */
            while ((c = fgetc(fp)) != EOF && c != '\n') { }
        }
        if (is_difficulty_key_line(line)) continue;
        if (nkept == cap) {
            size_t ncap = cap ? cap * 2 : 128;
            char **nk = (char **)realloc(kept, ncap * sizeof(*nk));
            if (!nk) { ok = 0; break; }
            kept = nk;
            cap = ncap;
        }
        kept[nkept] = (char *)malloc(strlen(line) + 1);
        if (!kept[nkept]) { ok = 0; break; }
        strcpy(kept[nkept], line);
        nkept++;
    }
    fclose(fp);
    if (ok) {
        size_t i;
        fp = fopen(path, "w");
        if (!fp) {
            ok = 0;
        } else {
            for (i = 0; i < nkept; i++)
                if (fputs(kept[i], fp) == EOF) ok = 0;
            if (ok && nkept > 0 &&
                kept[nkept - 1][0] &&
                kept[nkept - 1][strlen(kept[nkept - 1]) - 1] != '\n')
                if (fputc('\n', fp) == EOF) ok = 0;
            if (ok) {
                char buf[512];
                snprintf(buf, sizeof(buf),
                         "\n# difficulty: written by the game's menu.\n"
                         "difficulty = %s\n"
                         "enemy_damage_scale = %.10g\n"
                         "enemy_density_scale = %.10g\n"
                         "pickup_scale = %.10g\n"
                         "ramp_per_level = %.10g\n",
                         difficulty_preset_name(preset),
                         diff->enemy_damage_scale,
                         diff->enemy_density_scale,
                         diff->pickup_scale,
                         diff->ramp_per_level);
                if (fputs(buf, fp) == EOF) ok = 0;
            }
            if (fclose(fp) != 0) ok = 0;
        }
    }
    {
        size_t i;
        for (i = 0; i < nkept; i++) free(kept[i]);
        free(kept);
    }
    return ok;
}
