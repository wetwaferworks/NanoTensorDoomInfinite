/* audio.c - the sound module. See audio.h for the contract.
   Pure C, libc + libm + C11 atomics for the three cross-thread
   hand-offs (the track request, the effect queue, the ring);
   no other synchronization anywhere, and no lock at all. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include "audio.h"
#include "song.h"
#include "genmidi.h"
#include "opl.h"

/* Diagnostics (see audio.h): enabled once, at audio_init, by
   the settings file's audio_debug key (the front end presets
   it below, before audio_init) or by the DOOM_AUDIO_DEBUG
   environment variable, which when present forces them on
   over the file. stderr only, and only from the audio thread
   and setup, never from the sim's atomic calls. Off by
   default, and when off the module's behavior and output are
   exactly as before. */
static int g_audio_debug = 0;
static int g_audio_debug_preset = 0;
#define ADBG(...) do { if (g_audio_debug) { \
    fprintf(stderr, __VA_ARGS__); fflush(stderr); } } while (0)

void audio_debug_preset(int on)
{
    g_audio_debug_preset = on ? 1 : 0;
}

/* The Doom II music rotation, in map order. Level N starts at
   slot (N-1) mod 32 and walks forward to the first lump the
   loaded WAD carries. */
static const char *const TRACKS[32] = {
    "D_RUNNIN", "D_STALKS", "D_COUNTD", "D_BETWEE",
    "D_DOOM",   "D_THE_DA", "D_SHAWN",  "D_DDTBLU",
    "D_IN_CIT", "D_DEAD",   "D_STLKS2", "D_THEDA2",
    "D_DOOM2",  "D_DDTBL2", "D_RUNNI2", "D_DEAD2",
    "D_STLKS3", "D_ROMERO", "D_SHAWN2", "D_MESSAG",
    "D_COUNT2", "D_DDTBL3", "D_AMPIE",  "D_THEDA3",
    "D_ADRIAN", "D_MESSG2", "D_ROMER2", "D_TENSE",
    "D_SHAWN3", "D_OPENIN", "D_EVIL",   "D_ULTIMA"
};

/* One decoded DMX sample lump. */
typedef struct {
    unsigned char *data; /* 8-bit unsigned samples, owned */
    long count;
    int rate;            /* samples per second in the lump */
    int ok;
} sfx_sample;

/* One playing effect voice (audio thread only). */
typedef struct {
    const sfx_sample *smp;
    double pos;          /* source sample position */
    int active;
} sfx_voice;

#define SFX_VOICES 8
#define SFX_QUEUE 32 /* power of two */
#define PRODUCE_CHUNK 4096

struct audio_engine {
    const wadfile *wad;
    gm_bank bank;
    sfx_sample sfx[AUDIO_SFX_COUNT];

    /* sim -> audio hand-offs */
    atomic_int track_seq;        /* bumped per request */
    atomic_int track_level;      /* level of the latest request */
    atomic_int sfx_head;         /* producer-owned pop index */
    atomic_int sfx_tail;         /* sim-owned push index */
    int sfx_queue[SFX_QUEUE];
    atomic_int muted;
    atomic_int volume;           /* percent 0..100 */

    /* audio thread only */
    int applied_seq;
    song cur_song;
    int have_song;
    opl_stream *stream;
    char cur_track[16];
    sfx_voice voices[SFX_VOICES];
    /* debug: rendered-peak watch for the current track's
       first second (audio thread only, debug flag only) */
    long dbg_frames;
    int dbg_peak;
    int dbg_reported;

    /* the ring: producer writes, consumer reads, indices are
       monotonic frame counters; the slot is index mod capacity */
    short ring[AUDIO_RING_FRAMES * 2];
    atomic_long ring_w;          /* frames written (producer) */
    atomic_long ring_r;          /* frames read (consumer) */
    atomic_long produced;        /* total frames rendered */
    atomic_long underrun;        /* total silence frames served */
};

/* ---------------------------------------------------------------- */
/* Setup                                                            */
/* ---------------------------------------------------------------- */

static void sfx_load(audio_engine *e, int id, const char *lumpname)
{
    int idx, sz = 0;
    const unsigned char *d;
    sfx_sample *s = &e->sfx[id];
    idx = wad_find(e->wad, lumpname);
    if (idx < 0) {
        ADBG("audio: sfx %s: lump not found\n", lumpname);
        return;
    }
    d = wad_lump(e->wad, idx, &sz);
    /* DMX format: u16 format (3), u16 rate, u32 count, then the
       samples. The first and last 16 samples of a DMX lump are
       alignment padding of near-zero bytes; playing them is a
       few inaudible milliseconds, so they are kept as-is. */
    if (!d || sz < 8) {
        ADBG("audio: sfx %s: lump too small (%d bytes)\n", lumpname, sz);
        return;
    }
    if (d[0] != 3 || d[1] != 0) {
        ADBG("audio: sfx %s: not a DMX sample (format %d)\n",
             lumpname, d[0] | (d[1] << 8));
        return;
    }
    s->rate = d[2] | (d[3] << 8);
    s->count = (long)(d[4] | (d[5] << 8) | (d[6] << 16) |
                      ((long)d[7] << 24));
    if (s->rate < 1000 || s->rate > 48000) return;
    if (s->count <= 0 || 8 + s->count > sz) return;
    s->data = (unsigned char *)malloc((size_t)s->count);
    if (!s->data) return;
    memcpy(s->data, d + 8, (size_t)s->count);
    s->ok = 1;
    ADBG("audio: sfx %s: %ld samples at %d Hz\n",
         lumpname, s->count, s->rate);
}

audio_engine *audio_init(const wadfile *wad)
{
    audio_engine *e;
    int idx, sz = 0;
    const unsigned char *d;
    e = (audio_engine *)calloc(1, sizeof(audio_engine));
    if (!e) return NULL;
    e->wad = wad;
    g_audio_debug = g_audio_debug_preset;
    if (getenv("DOOM_AUDIO_DEBUG")) g_audio_debug = 1;
    idx = wad_find(wad, "GENMIDI");
    if (idx >= 0) {
        d = wad_lump(wad, idx, &sz);
        if (!d || gm_load(d, sz, &e->bank) != 0) {
            ADBG("audio: GENMIDI lump (%d bytes) did not parse;"
                 " fallback bank\n", sz);
            gm_fallback(&e->bank);
        } else {
            ADBG("audio: GENMIDI bank loaded from WAD (%d bytes)\n", sz);
        }
    } else {
        ADBG("audio: no GENMIDI lump; fallback bank\n");
        gm_fallback(&e->bank);
    }
    sfx_load(e, AUDIO_SFX_PISTOL, "DSPISTOL");
    sfx_load(e, AUDIO_SFX_DOOR, "DSDOROPN");
    sfx_load(e, AUDIO_SFX_ITEMUP, "DSITEMUP");
    sfx_load(e, AUDIO_SFX_PAIN, "DSPLPAIN");
    sfx_load(e, AUDIO_SFX_DIE, "DSPLDIE");
    sfx_load(e, AUDIO_SFX_ENEMY_PAIN, "DSPOPAIN");
    sfx_load(e, AUDIO_SFX_ENEMY_DIE, "DSSGTDTH");
    sfx_load(e, AUDIO_SFX_ENEMY_ATTACK, "DSSGTATK");
    sfx_load(e, AUDIO_SFX_GETPOW, "DSGETPOW");
    sfx_load(e, AUDIO_SFX_TELEPT, "DSTELEPT");
    atomic_init(&e->track_seq, 0);
    atomic_init(&e->track_level, 0);
    atomic_init(&e->sfx_head, 0);
    atomic_init(&e->sfx_tail, 0);
    atomic_init(&e->muted, 0);
    atomic_init(&e->volume, 80);
    atomic_init(&e->ring_w, 0);
    atomic_init(&e->ring_r, 0);
    atomic_init(&e->produced, 0);
    atomic_init(&e->underrun, 0);
    return e;
}

void audio_shutdown(audio_engine *e)
{
    int i;
    if (!e) return;
    if (e->stream) opl_stream_close(e->stream);
    if (e->have_song) song_free(&e->cur_song);
    for (i = 0; i < AUDIO_SFX_COUNT; i++) free(e->sfx[i].data);
    free(e);
}

/* ---------------------------------------------------------------- */
/* Sim-side calls: atomics only                                     */
/* ---------------------------------------------------------------- */

void audio_request_track(audio_engine *e, int level_no)
{
    if (!e) return;
    atomic_store_explicit(&e->track_level, level_no,
                          memory_order_relaxed);
    atomic_fetch_add_explicit(&e->track_seq, 1, memory_order_release);
}

void audio_request_title(audio_engine *e)
{
    if (!e) return;
    /* level 0 is the title request: track_apply resolves it
       against the title candidates, not the rotation */
    atomic_store_explicit(&e->track_level, 0,
                          memory_order_relaxed);
    atomic_fetch_add_explicit(&e->track_seq, 1, memory_order_release);
}

void audio_sfx(audio_engine *e, int sfx_id)
{
    int tail, head;
    if (!e || sfx_id < 0 || sfx_id >= AUDIO_SFX_COUNT) return;
    tail = atomic_load_explicit(&e->sfx_tail, memory_order_relaxed);
    head = atomic_load_explicit(&e->sfx_head, memory_order_acquire);
    if (tail - head >= SFX_QUEUE) return; /* full: drop, never wait */
    e->sfx_queue[tail & (SFX_QUEUE - 1)] = sfx_id;
    atomic_store_explicit(&e->sfx_tail, tail + 1, memory_order_release);
}

void audio_set_muted(audio_engine *e, int muted)
{
    if (e) atomic_store_explicit(&e->muted, muted ? 1 : 0,
                                 memory_order_relaxed);
}

int audio_muted(const audio_engine *e)
{
    return e ? atomic_load_explicit(&e->muted, memory_order_relaxed) : 1;
}

void audio_set_volume(audio_engine *e, int percent)
{
    if (!e) return;
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    atomic_store_explicit(&e->volume, percent, memory_order_relaxed);
}

int audio_volume(const audio_engine *e)
{
    return e ? atomic_load_explicit(&e->volume, memory_order_relaxed) : 0;
}

/* ---------------------------------------------------------------- */
/* Audio thread                                                     */
/* ---------------------------------------------------------------- */

/* Try one named lump as the current track. Returns 1 when a
   stream is open on it. Audio thread only. */
static int track_try(audio_engine *e, const char *name)
{
    int idx = wad_find(e->wad, name);
    int sz = 0;
    const unsigned char *d;
    char err[128];
    song s;
    if (idx < 0) {
        ADBG("audio:   %s: not in WAD\n", name);
        return 0;
    }
    d = wad_lump(e->wad, idx, &sz);
    if (!d || sz < 4) {
        ADBG("audio:   %s: lump unreadable (%d bytes)\n", name, sz);
        return 0;
    }
    if (memcmp(d, "MUS\x1a", 4) == 0) {
        if (mus_load(d, sz, &s, err, (int)sizeof err) != 0) {
            ADBG("audio:   %s: %d bytes, MUS parse failed: %s\n",
                 name, sz, err);
            return 0;
        }
    } else if (memcmp(d, "MThd", 4) == 0) {
        if (midi_load(d, sz, &s, err, (int)sizeof err) != 0) {
            ADBG("audio:   %s: %d bytes, MIDI parse failed: %s\n",
                 name, sz, err);
            return 0;
        }
    } else {
        ADBG("audio:   %s: %d bytes, unknown magic %02x %02x %02x %02x\n",
             name, sz, d[0], d[1], d[2], d[3]);
        return 0;
    }
    e->cur_song = s;
    e->have_song = 1;
    e->stream = opl_stream_open(&e->cur_song, &e->bank, AUDIO_SR);
    if (!e->stream) {
        ADBG("audio:   %s: parsed (%d events) but the stream"
             " would not open\n", name, s.nev);
        song_free(&e->cur_song); e->have_song = 0;
        return 0;
    }
    strncpy(e->cur_track, name, sizeof(e->cur_track) - 1);
    e->cur_track[sizeof(e->cur_track) - 1] = 0;
    e->dbg_frames = 0;
    e->dbg_peak = 0;
    e->dbg_reported = 0;
    ADBG("audio:   %s: %d bytes, parsed %d events, stream open,"
         " %ld frames (%.1f s)\n",
         name, sz, s.nev, opl_stream_total(e->stream),
         (double)opl_stream_total(e->stream) / (double)AUDIO_SR);
    return 1;
}

/* The title (menu) music candidates, in order. */
static const char *const TITLE_TRACKS[2] = { "D_DM2TTL", "D_INTRO" };

/* Resolve and open the track for a level. Audio thread only:
   the parsing cost lands here, never on the sim. Level 0 is
   the title request (the launch menu): the first title
   candidate the WAD carries, or silence. */
static void track_apply(audio_engine *e, int level_no)
{
    int start, k;
    if (e->stream) { opl_stream_close(e->stream); e->stream = NULL; }
    if (e->have_song) { song_free(&e->cur_song); e->have_song = 0; }
    e->cur_track[0] = 0;
    if (level_no <= 0) {
        ADBG("audio: track request: title (menu) music\n");
        for (k = 0; k < 2; k++)
            if (track_try(e, TITLE_TRACKS[k])) return;
        ADBG("audio: track request: title: no title lump in the"
             " WAD; the menu is silent\n");
        return;
    }
    start = (level_no - 1) % 32;
    ADBG("audio: track request: level %d, rotation starts at %s\n",
         level_no, TRACKS[start]);
    for (k = 0; k < 32; k++)
        if (track_try(e, TRACKS[(start + k) % 32])) return;
    ADBG("audio: track request: level %d: NO playable lump in the"
         " whole rotation; this level is silent\n", level_no);
    /* no playable lump: this level is silent (documented) */
}

static void sfx_start(audio_engine *e, int sfx_id)
{
    int i, slot = -1;
    if (!e->sfx[sfx_id].ok) return;
    for (i = 0; i < SFX_VOICES; i++)
        if (!e->voices[i].active) { slot = i; break; }
    if (slot < 0) slot = 0; /* steal the oldest slot's place */
    e->voices[slot].smp = &e->sfx[sfx_id];
    e->voices[slot].pos = 0.0;
    e->voices[slot].active = 1;
}

/* Render one frame of effects into l/r (added to the music). */
static void sfx_mix_frame(audio_engine *e, double *l, double *r)
{
    int i;
    for (i = 0; i < SFX_VOICES; i++) {
        sfx_voice *v = &e->voices[i];
        long i0, i1;
        double frac, s0, s1, val;
        if (!v->active) continue;
        if (v->pos >= (double)v->smp->count - 1.0) {
            v->active = 0;
            continue;
        }
        i0 = (long)v->pos;
        i1 = i0 + 1;
        if (i1 >= v->smp->count) i1 = v->smp->count - 1;
        frac = v->pos - (double)i0;
        s0 = (double)v->smp->data[i0] - 128.0;
        s1 = (double)v->smp->data[i1] - 128.0;
        val = (s0 + (s1 - s0) * frac) * (200.0 / 128.0);
        *l += val;
        *r += val;
        v->pos += (double)v->smp->rate / (double)AUDIO_SR;
    }
}

long audio_produce(audio_engine *e)
{
    long space, want, n, i;
    long w, r;
    short chunk[PRODUCE_CHUNK * 2];
    int seq, muted, volume;
    double gain;

    if (!e) return 0;
    /* pending track request? apply it here, on this thread */
    seq = atomic_load_explicit(&e->track_seq, memory_order_acquire);
    if (seq != e->applied_seq) {
        e->applied_seq = seq;
        track_apply(e, atomic_load_explicit(&e->track_level,
                                            memory_order_relaxed));
    }
    /* queued effects */
    for (;;) {
        int head = atomic_load_explicit(&e->sfx_head, memory_order_relaxed);
        int tail = atomic_load_explicit(&e->sfx_tail, memory_order_acquire);
        int id;
        if (head >= tail) break;
        id = e->sfx_queue[head & (SFX_QUEUE - 1)];
        atomic_store_explicit(&e->sfx_head, head + 1, memory_order_release);
        sfx_start(e, id);
    }

    w = atomic_load_explicit(&e->ring_w, memory_order_relaxed);
    r = atomic_load_explicit(&e->ring_r, memory_order_acquire);
    /* The lead bound (see audio.h): never render more than
       AUDIO_LEAD_FRAMES ahead of the consumer. An effect is
       mixed at the write position, so this bound is what sets
       the effect latency; the ring's capacity only has to
       exceed it. */
    space = AUDIO_LEAD_FRAMES - (w - r);
    if (space <= 0) return 0;
    if (space > AUDIO_RING_FRAMES - (w - r))
        space = AUDIO_RING_FRAMES - (w - r);
    if (space <= 0) return 0;
    want = space < PRODUCE_CHUNK ? space : PRODUCE_CHUNK;

    muted = atomic_load_explicit(&e->muted, memory_order_relaxed);
    volume = atomic_load_explicit(&e->volume, memory_order_relaxed);
    gain = muted ? 0.0 : (double)volume / 100.0;

    /* music for this chunk (the stream renders raw; the loop
       reopens at the end of the song plus its decay tail) */
    n = 0;
    if (e->stream) {
        while (n < want) {
            long got = opl_stream_fill(e->stream, chunk + n * 2, want - n);
            if (got <= 0) {
                opl_stream_close(e->stream);
                e->stream = opl_stream_open(&e->cur_song, &e->bank,
                                            AUDIO_SR);
                if (!e->stream) break;
                if (opl_stream_total(e->stream) <= 0) break;
                continue;
            }
            n += got;
        }
    }
    for (; n < want; n++) { chunk[n * 2] = 0; chunk[n * 2 + 1] = 0; }

    /* debug: watch the music itself (the stream-filled frames,
       before effects and gain) for the track's first second,
       then report its peak once. This separates "the stream
       renders silence" from "the stream renders and the output
       side loses it" in a debug transcript. */
    if (g_audio_debug && e->stream && !e->dbg_reported) {
        long j;
        for (j = 0; j < n * 2; j++) {
            int v = chunk[j];
            if (v < 0) v = -v;
            if (v > e->dbg_peak) e->dbg_peak = v;
        }
        e->dbg_frames += n;
        if (e->dbg_frames >= AUDIO_SR) {
            e->dbg_reported = 1;
            ADBG("audio: track %s: first second rendered peak %d"
                 " (%.1f%% of full scale)\n",
                 e->cur_track, e->dbg_peak,
                 100.0 * (double)e->dbg_peak / 32768.0);
        }
    }

    /* effects over the music, then the master gain */
    for (i = 0; i < want; i++) {
        double l = chunk[i * 2], rgt = chunk[i * 2 + 1];
        sfx_mix_frame(e, &l, &rgt);
        l *= gain;
        rgt *= gain;
        if (l > 32767.0) l = 32767.0;
        if (l < -32768.0) l = -32768.0;
        if (rgt > 32767.0) rgt = 32767.0;
        if (rgt < -32768.0) rgt = -32768.0;
        chunk[i * 2] = (short)l;
        chunk[i * 2 + 1] = (short)rgt;
    }

    /* publish into the ring */
    for (i = 0; i < want; i++) {
        long slot = (w + i) & (AUDIO_RING_FRAMES - 1);
        e->ring[slot * 2] = chunk[i * 2];
        e->ring[slot * 2 + 1] = chunk[i * 2 + 1];
    }
    atomic_store_explicit(&e->ring_w, w + want, memory_order_release);
    atomic_fetch_add_explicit(&e->produced, want, memory_order_relaxed);
    return want;
}

/* ---------------------------------------------------------------- */
/* Consumer                                                         */
/* ---------------------------------------------------------------- */

long audio_drain(audio_engine *e, short *out, long frames)
{
    long w, r, avail, take, i;
    if (!e || !out || frames <= 0) return 0;
    r = atomic_load_explicit(&e->ring_r, memory_order_relaxed);
    w = atomic_load_explicit(&e->ring_w, memory_order_acquire);
    avail = w - r;
    if (avail < 0) avail = 0;
    take = avail < frames ? avail : frames;
    for (i = 0; i < take; i++) {
        long slot = (r + i) & (AUDIO_RING_FRAMES - 1);
        out[i * 2] = e->ring[slot * 2];
        out[i * 2 + 1] = e->ring[slot * 2 + 1];
    }
    for (i = take; i < frames; i++) {
        out[i * 2] = 0;
        out[i * 2 + 1] = 0;
    }
    if (take > 0)
        atomic_store_explicit(&e->ring_r, r + take, memory_order_release);
    if (take < frames)
        atomic_fetch_add_explicit(&e->underrun, frames - take,
                                  memory_order_relaxed);
    return take;
}

long audio_produced_frames(const audio_engine *e)
{
    return e ? atomic_load_explicit(&e->produced, memory_order_relaxed) : 0;
}

long audio_underrun_frames(const audio_engine *e)
{
    return e ? atomic_load_explicit(&e->underrun, memory_order_relaxed) : 0;
}

const char *audio_current_track(const audio_engine *e)
{
    return e ? e->cur_track : "";
}
