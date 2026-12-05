#include "level.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

static void set_name(char dst[9], const char *src)
{
    int i = 0;
    while (src[i] && !isspace((unsigned char)src[i]) && i < 8) {
        dst[i] = (char)toupper((unsigned char)src[i]);
        i++;
    }
    dst[i] = 0;
}

static int is_grid_char(char c)
{
    return c == '#' || c == '.' || c == 'S' || c == 'X' || c == 'K' ||
           c == 'D' || c == 'd' || c == 'E' || c == 'H' || c == 'A' ||
           c == 'R' || c == '*';
}

/* Parse an array of text lines into a level. The line strings
   are borrowed: trailing newlines are stripped in place, and
   they must outlive the call (both loaders own their copies
   and free them afterwards). */
static int level_parse(char **lines, int nlines, level *lv)
{
    char **rows = NULL;
    int nrows = 0, cap = 0, w = 0, x, y, li;

    memset(lv, 0, sizeof(*lv));
    strcpy(lv->wall_tex, "STARTAN3");
    strcpy(lv->door_tex, "BIGDOOR2");
    strcpy(lv->enemy_sprite, "TROO");

    for (li = 0; li < nlines; li++) {
        char *line = lines[li];
        size_t len = strlen(line);
        while (len && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = 0;
        if (line[0] == '@') {
            /* palette header: @key value */
            char key[16];
            int ki = 0;
            const char *p = line + 1;
            while (*p && !isspace((unsigned char)*p) && ki < 15)
                key[ki++] = (char)tolower((unsigned char)*p++);
            key[ki] = 0;
            while (*p && isspace((unsigned char)*p)) p++;
            if (strcmp(key, "wall") == 0) set_name(lv->wall_tex, p);
            else if (strcmp(key, "door") == 0) set_name(lv->door_tex, p);
            else if (strcmp(key, "enemy") == 0) set_name(lv->enemy_sprite, p);
            else fprintf(stderr, "level: ignoring unknown header key @%s\n", key);
            continue;
        }
        if (len == 0) continue;
        /* a grid row consists only of grid characters */
        {
            size_t j;
            int ok = 1;
            for (j = 0; j < len; j++)
                if (!is_grid_char(line[j])) { ok = 0; break; }
            if (!ok) continue;
        }
        if (nrows == cap) {
            char **grown;
            cap = cap ? cap * 2 : 16;
            grown = (char **)realloc(rows, sizeof(char *) * (size_t)cap);
            if (!grown) {
                free(rows);
                return -1;
            }
            rows = grown;
        }
        rows[nrows] = line;
        if ((int)len > w) w = (int)len;
        nrows++;
    }

    if (nrows == 0 || w == 0) {
        fprintf(stderr, "level: no grid found\n");
        free(rows);
        return -1;
    }
    lv->w = w;
    lv->h = nrows;
    lv->cells = (char *)malloc((size_t)w * (size_t)nrows);
    if (!lv->cells) {
        free(rows);
        return -1;
    }
    lv->startx = lv->starty = 1.5;
    for (y = 0; y < nrows; y++) {
        int rl = (int)strlen(rows[y]);
        for (x = 0; x < w; x++) {
            char c = x < rl ? rows[y][x] : '#';
            lv->cells[y * w + x] = c;
            if (c == 'S') {
                lv->startx = x + 0.5;
                lv->starty = y + 0.5;
            }
            if (c == 'X') {
                lv->exitx = x + 0.5;
                lv->exity = y + 0.5;
                lv->has_exit = 1;
            }
            if (c == 'E' || c == 'K' || c == 'H' || c == 'A' ||
                c == 'R') {
                entity *grown = (entity *)realloc(
                    lv->ents, sizeof(entity) * (size_t)(lv->nents + 1));
                if (!grown) { level_free(lv); free(rows); return -1; }
                lv->ents = grown;
                lv->ents[lv->nents].x = x + 0.5;
                lv->ents[lv->nents].y = y + 0.5;
                lv->ents[lv->nents].kind = c;
                lv->ents[lv->nents].taken = 0;
                lv->ents[lv->nents].cooldown = 0;
                lv->ents[lv->nents].health = 0;
                lv->ents[lv->nents].step_timer = 0;
                lv->ents[lv->nents].hit_flash = 0;
                lv->nents++;
            }
        }
    }
    free(rows);
    return 0;
}

static char *xstrdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *p = (char *)malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

int level_load(const char *path, level *lv)
{
    FILE *f;
    char buf[512];
    char **lines = NULL;
    int nlines = 0, cap = 0, rc;

    f = fopen(path, "r");
    if (!f) {
        fprintf(stderr, "level: cannot open %s\n", path);
        memset(lv, 0, sizeof(*lv));
        return -1;
    }
    while (fgets(buf, sizeof(buf), f)) {
        if (nlines == cap) {
            char **grown;
            cap = cap ? cap * 2 : 32;
            grown = (char **)realloc(lines, sizeof(char *) * (size_t)cap);
            if (!grown) {
                int j;
                for (j = 0; j < nlines; j++) free(lines[j]);
                free(lines);
                fclose(f);
                memset(lv, 0, sizeof(*lv));
                return -1;
            }
            lines = grown;
        }
        lines[nlines] = xstrdup(buf);
        if (!lines[nlines]) {
            int j;
            for (j = 0; j < nlines; j++) free(lines[j]);
            free(lines);
            fclose(f);
            memset(lv, 0, sizeof(*lv));
            return -1;
        }
        nlines++;
    }
    fclose(f);
    rc = level_parse(lines, nlines, lv);
    {
        int j;
        for (j = 0; j < nlines; j++) free(lines[j]);
    }
    free(lines);
    return rc;
}

int level_load_mem(const char *text, level *lv)
{
    char **lines = NULL;
    int nlines = 0, cap = 0, rc;
    const char *p = text;

    while (*p) {
        const char *eol = strchr(p, '\n');
        size_t len = eol ? (size_t)(eol - p) : strlen(p);
        char *line = (char *)malloc(len + 1);
        if (!line) {
            int j;
            for (j = 0; j < nlines; j++) free(lines[j]);
            free(lines);
            memset(lv, 0, sizeof(*lv));
            return -1;
        }
        memcpy(line, p, len);
        line[len] = 0;
        if (nlines == cap) {
            char **grown;
            cap = cap ? cap * 2 : 32;
            grown = (char **)realloc(lines, sizeof(char *) * (size_t)cap);
            if (!grown) {
                int j;
                free(line);
                for (j = 0; j < nlines; j++) free(lines[j]);
                free(lines);
                memset(lv, 0, sizeof(*lv));
                return -1;
            }
            lines = grown;
        }
        lines[nlines++] = line;
        p = eol ? eol + 1 : p + len;
    }
    rc = level_parse(lines, nlines, lv);
    {
        int j;
        for (j = 0; j < nlines; j++) free(lines[j]);
    }
    free(lines);
    return rc;
}

int level_clone(level *dst, const level *src)
{
    memset(dst, 0, sizeof(*dst));
    dst->w = src->w;
    dst->h = src->h;
    dst->startx = src->startx;
    dst->starty = src->starty;
    dst->exitx = src->exitx;
    dst->exity = src->exity;
    dst->has_exit = src->has_exit;
    strcpy(dst->wall_tex, src->wall_tex);
    strcpy(dst->door_tex, src->door_tex);
    strcpy(dst->enemy_sprite, src->enemy_sprite);
    dst->nents = src->nents;
    if (src->cells) {
        dst->cells = (char *)malloc((size_t)src->w * (size_t)src->h);
        if (!dst->cells) return -1;
        memcpy(dst->cells, src->cells, (size_t)src->w * (size_t)src->h);
    }
    if (src->nents > 0) {
        dst->ents = (entity *)malloc(sizeof(entity) * (size_t)src->nents);
        if (!dst->ents) {
            free(dst->cells);
            dst->cells = NULL;
            return -1;
        }
        memcpy(dst->ents, src->ents, sizeof(entity) * (size_t)src->nents);
    }
    return 0;
}

void level_free(level *lv)
{
    free(lv->cells);
    free(lv->ents);
    lv->cells = NULL;
    lv->ents = NULL;
    lv->nents = 0;
}

char level_at(const level *lv, int cx, int cy)
{
    if (!lv->cells) return '#';
    if (cx < 0 || cy < 0 || cx >= lv->w || cy >= lv->h) return '#';
    return lv->cells[cy * lv->w + cx];
}

int level_solid(const level *lv, int cx, int cy)
{
    char c = level_at(lv, cx, cy);
    return c == '#' || c == 'D';
}
