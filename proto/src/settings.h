/* settings.h - the DoomInfinite.ini settings file (Dec 4,
   2026, late night): the game's few knobs as plain text next
   to the executable, instead of environment variables and
   command lines JD has to remember.
 *
 * JD's direction: settings like the audio debug flag live in
 * an INI file beside the exe. This module is the whole of it:
 * a small hand-written parser (no third-party code, like
 * everything else here) that reads `key = value` lines once
 * at startup, in the interactive front ends only.
 *
 * THE RULES:
 *   - Latched once, at startup, before the window opens and
 *     before the first tick. Nothing in the sim ever reads
 *     this file, and nothing re-reads it mid-game: the
 *     settings latch the way input latches, once, at a
 *     boundary, and the game runs on the latched values.
 *   - No file, no change: with no DoomInfinite.ini present,
 *     every value below is exactly the behavior the game
 *     shipped with before this module existed. (Present,
 *     since the first-run rule below, means the game starts
 *     once and writes the file itself; that first start
 *     still runs on the whole defaults, because the file it
 *     writes holds nothing but defaults in comments.)
 *   - First run (JD's direction): when no DoomInfinite.ini
 *     exists anywhere the loader looks, the loader writes
 *     one, beside the executable when a directory is given:
 *     the shipped sample's exact text, every key commented
 *     at its default, and then reads it. The write is
 *     create-exclusive: an existing file, even an empty
 *     one, is never overwritten, and a failed write is
 *     silent (the game proceeds on the defaults). The
 *     front ends note the creation on the console the same
 *     way they note reading a settings file, and
 *     s->created says it happened.
 *   - The headless driver never loads settings at all. A
 *     stray INI in a folder cannot reach a solve, a test or
 *     a replay: those runs are byte-identical with or without
 *     one, and the gate battery proves it.
 *   - Precedence, per key: the command line wins over the
 *     INI, and the INI wins over the built-in default. The
 *     one exception is audio_debug, where the DOOM_AUDIO_DEBUG
 *     environment variable, when present at all, forces the
 *     diagnostics on over both (it is the older switch, kept
 *     working as an override; see audio.h).
 *
 * THE KEYS (all optional; unknown keys are ignored):
 *   audio_debug = 0|1   the sound module's stderr diagnostics
 *   seed        = N     endless-mode seed for the no-argument
 *                       (double-click) launch; default 1337
 *   renderer    = 3d|raycast
 *                       the view the game starts in; default 3d
 *   mute        = 0|1   start with the sound muted; default 0
 *   wad         = path  a WAD to load instead of the folder
 *                       scan (double-click mode only; a path
 *                       is used exactly as written)
 *   record      = path  write a tick-indexed input record of
 *                       the session (Win32 front end; the
 *                       --record command line wins). There is
 *                       no replay key: replay is a headless
 *                       driver mode, and headless ignores this
 *                       file by design.
 *   difficulty  = gentle|standard|relentless
 *                       a difficulty preset (see difficulty.h)
 *   enemy_damage_scale, enemy_density_scale, pickup_scale,
 *   ramp_per_level = number
 *                       the four continuous difficulty
 *                       parameters; each clamps to its slider
 *                       range, and any of them present makes
 *                       the difficulty CUSTOM unless the four
 *                       together match a preset exactly.
 *                       The menu's edits write these keys back
 *                       (settings_save_difficulty), preserving
 *                       every other line of the file.
 *
 * Format: one `key = value` per line; `#` and `;` start a
 * comment line; whitespace around keys and values is ignored;
 * key names and the renderer value are case-insensitive;
 * booleans accept 0/1, on/off, true/false, yes/no. A line
 * that cannot be understood is skipped, and when the audio
 * diagnostics are on, the module says so on stderr, naming
 * the line and any unknown keys it stepped over. */
#ifndef SETTINGS_H
#define SETTINGS_H

#include <stdint.h>
#include "difficulty.h"

#define SETTINGS_PATH_MAX 1024

enum {
    SETTINGS_RENDERER_UNSET = 0,
    SETTINGS_RENDERER_3D,
    SETTINGS_RENDERER_RAYCAST
};

typedef struct {
    int audio_debug;              /* 0 */
    int mute;                     /* 0 */
    int have_seed;                /* seed key was present */
    uint64_t seed;                /* 1337 when unset */
    int renderer;                 /* SETTINGS_RENDERER_* */
    char wad[SETTINGS_PATH_MAX];  /* "" = the folder scan */
    char record[SETTINGS_PATH_MAX]; /* "" = no record */
    /* Difficulty (the menu round): the preset name and the
       four continuous parameters of difficulty.h. The
       parameter keys win over the preset name when both are
       present (they are applied in file order, the preset
       first by convention of the written file). diff_preset
       is the preset the values match, or CUSTOM. */
    difficulty_t diff;
    int diff_preset;              /* DIFF_PRESET_* */
    char source[SETTINGS_PATH_MAX]; /* the file read, "" = none */
    int created;                  /* 1 when this load wrote the
                                     file first (a first run) */
} settings_t;

/* Fill `s` with the built-in defaults: the shipped behavior. */
void settings_defaults(settings_t *s);

/* Read DoomInfinite.ini: first <dir>DoomInfinite.ini (dir is
   a directory prefix ending in a separator, or ""), then the
   working directory's DoomInfinite.ini. Values found override
   the defaults in `s`. Returns 1 when a file was found and
   read (s->source names it), 0 when no file exists anywhere
   it looked, in which case `s` keeps the defaults whole.
   When no file exists, a first run writes the default file
   first (see the rules in the header) and then reads it, so
   a return of 1 with s->created set is the first-run case;
   0 then means the write could not be done either. */
int settings_load(settings_t *s, const char *dir);

/* Write the difficulty back into the settings file at
   `path` (the menu's slider and preset edits land here):
   every line that is not one of the five difficulty keys is
   preserved verbatim (comments, unknown keys, the player's
   own notes), the five keys are written fresh at the end.
   When the file does not exist it is first created with the
   default text, as on a first run. Returns 1 on success.
   The game reads the result on its next launch; nothing
   re-reads it mid-run. */
int settings_save_difficulty(const char *path,
                             const difficulty_t *diff, int preset);

#endif
