/* song.h - common event representation shared by the MUS and MIDI
   parsers and consumed by the OPL renderer. Pure C99. */
#ifndef SONG_H
#define SONG_H

#include <stdint.h>

enum {
    EV_NOTE_OFF = 0,
    EV_NOTE_ON  = 1,
    EV_PROGRAM  = 2,
    EV_CTRL     = 3,   /* a = MIDI controller number, b = value */
    EV_BEND     = 4,   /* val = semitone offset * 1024 (signed) */
    EV_TEMPO    = 5,   /* val = microseconds per quarter note */
    EV_END      = 6
};

/* Normalized controller numbers (MIDI numbering). */
#define CTL_VOLUME    7
#define CTL_PAN       10
#define CTL_EXPR      11
#define CTL_SUSTAIN   64
#define CTL_ALL_SOUND_OFF 120
#define CTL_ALL_NOTES_OFF 123

typedef struct {
    uint32_t tick;   /* absolute tick in the song's own tick units */
    uint32_t seq;    /* insertion order, stable sort tiebreak */
    uint8_t  kind;
    uint8_t  chan;   /* 0..15 */
    uint8_t  a;      /* note number / program / controller */
    uint8_t  b;      /* velocity / value */
    int32_t  val;    /* bend (semitones*1024) or tempo (us per quarter) */
} sng_event;

typedef struct {
    sng_event *ev;
    int nev, cap;
    int tpq;            /* ticks per quarter note (MIDI PPQ). For MUS: 140. */
    int fixed_tps;      /* >0: ticks run at this many per second, tempo
                           events do not apply (MUS = 140, SMPTE MIDI). */
    int perc_chan;      /* percussion channel: 15 for MUS, 9 for MIDI */
    uint32_t total_ticks;
} song;

int  song_init(song *s);
int  song_add(song *s, uint32_t tick, int kind, int chan, int a, int b, int32_t val);
void song_sort(song *s);
void song_free(song *s);

/* Parse a MUS lump into a song. Returns 0 on success. */
int mus_load(const unsigned char *data, int size, song *out,
             char *err, int errsz);

/* Parse a Standard MIDI File into a song. Returns 0 on success. */
int midi_load(const unsigned char *data, int size, song *out,
              char *err, int errsz);

#endif
