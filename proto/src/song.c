/* song.c - event list plumbing. */
#include <stdlib.h>
#include <string.h>
#include "song.h"

int song_init(song *s)
{
    memset(s, 0, sizeof *s);
    s->tpq = 96;
    s->perc_chan = 9;
    return 0;
}

int song_add(song *s, uint32_t tick, int kind, int chan, int a, int b, int32_t val)
{
    sng_event *e;
    if (s->nev == s->cap) {
        int ncap = s->cap ? s->cap * 2 : 1024;
        sng_event *ne = (sng_event *)realloc(s->ev, (size_t)ncap * sizeof *ne);
        if (!ne) return -1;
        s->ev = ne;
        s->cap = ncap;
    }
    e = &s->ev[s->nev];
    e->tick = tick;
    e->seq = (uint32_t)s->nev;
    e->kind = (uint8_t)kind;
    e->chan = (uint8_t)chan;
    e->a = (uint8_t)a;
    e->b = (uint8_t)b;
    e->val = val;
    s->nev++;
    if (tick > s->total_ticks) s->total_ticks = tick;
    return 0;
}

static int ev_cmp(const void *pa, const void *pb)
{
    const sng_event *a = (const sng_event *)pa;
    const sng_event *b = (const sng_event *)pb;
    if (a->tick != b->tick) return a->tick < b->tick ? -1 : 1;
    if (a->seq != b->seq) return a->seq < b->seq ? -1 : 1;
    return 0;
}

void song_sort(song *s)
{
    if (s->nev > 1) qsort(s->ev, (size_t)s->nev, sizeof(sng_event), ev_cmp);
}

void song_free(song *s)
{
    free(s->ev);
    s->ev = NULL;
    s->nev = s->cap = 0;
}
