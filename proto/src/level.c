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
           c == 'D' || c == 'E' || c == 'H';
}

int level_load(const char *path, level *lv)
{
    FILE *f;
    char line[512];
    char **rows = NULL;
    int nrows = 0, cap = 0, w = 0, x, y;

    memset(lv, 0, sizeof(*lv));
    strcpy(lv->wall_tex, "STARTAN3");
    strcpy(lv->door_tex, "BIGDOOR2");
    strcpy(lv->enemy_sprite, "TROO");

    f = fopen(path, "r");
    if (!f) {
        fprintf(stderr, "level: cannot open %s\n", path);
        return -1;
    }
    while (fgets(line, sizeof(line), f)) {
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
                int j;
                for (j = 0; j < nrows; j++) free(rows[j]);
                free(rows);
                fclose(f);
                return -1;
            }
            rows = grown;
        }
        rows[nrows] = (char *)malloc(len + 1);
        if (!rows[nrows]) {
            int j;
            for (j = 0; j < nrows; j++) free(rows[j]);
            free(rows);
            fclose(f);
            return -1;
        }
        strcpy(rows[nrows], line);
        if ((int)len > w) w = (int)len;
        nrows++;
    }
    fclose(f);

    if (nrows == 0 || w == 0) {
        fprintf(stderr, "level: no grid found in %s\n", path);
        free(rows);
        return -1;
    }
    lv->w = w;
    lv->h = nrows;
    lv->cells = (char *)malloc((size_t)w * (size_t)nrows);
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
            if (c == 'E' || c == 'K' || c == 'H') {
                entity *grown = (entity *)realloc(
                    lv->ents, sizeof(entity) * (size_t)(lv->nents + 1));
                if (!grown) { level_free(lv); return -1; }
                lv->ents = grown;
                lv->ents[lv->nents].x = x + 0.5;
                lv->ents[lv->nents].y = y + 0.5;
                lv->ents[lv->nents].kind = c;
                lv->nents++;
            }
        }
        free(rows[y]);
    }
    free(rows);
    return 0;
}

void level_free(level *lv)
{
    free(lv->cells);
    free(lv->ents);
    lv->cells = NULL;
    lv->ents = NULL;
}

char level_at(const level *lv, int cx, int cy)
{
    if (cx < 0 || cy < 0 || cx >= lv->w || cy >= lv->h) return '#';
    return lv->cells[cy * lv->w + cx];
}

int level_solid(const level *lv, int cx, int cy)
{
    char c = level_at(lv, cx, cy);
    return c == '#' || c == 'D';
}
