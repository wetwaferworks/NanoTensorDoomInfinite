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
    if (!fp) return 0;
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
