/* audio.h - the sound module (P2, Dec 4, 2026): real-time
   audio that never blocks a tick.
 *
 * The module is the soundlab engine (song.c, midi.c, mus.c,
 * genmidi.c, opl.c: the WAD's own GENMIDI bank through a
 * two-operator FM synth in the OPL2 spirit) behind the front
 * ends' seam, plus the WAD's DS* digital samples for effects.
 *
 * THE NON-BLOCKING CONTRACT, stated plainly:
 *   - The simulation thread never calls into the synth, never
 *     parses a song, and never waits on anything in this file.
 *     It makes exactly three kinds of call, all of them a few
 *     instructions: audio_request_track (one atomic store and
 *     one atomic increment), audio_sfx (one atomic claim of a
 *     queue slot, dropped if the queue is full), and
 *     audio_set_muted / audio_set_volume (one atomic store).
 *   - A dedicated audio thread owns everything expensive: it
 *     watches the track counter, parses the level's song from
 *     the WAD itself, renders music and effects into a
 *     lock-free single-producer/single-consumer ring buffer,
 *     and idles when it has rendered as far ahead as it is
 *     allowed to (see the lead bound below).
 *   - The output side (waveOut on Windows, a drain loop in the
 *     headless audio test) consumes the ring. When it asks for
 *     more than the ring holds, it gets what there is plus
 *     silence, and an underrun is counted, never waited out.
 *
 * THE LEAD BOUND (the Dec 4 audio fix round): the producer may
 * render at most AUDIO_LEAD_FRAMES frames ahead of the
 * consumer's read position. An effect is mixed at the
 * producer's write position, so its latency is the rendered-
 * ahead distance plus whatever the output side has queued.
 * The first shipped build let the producer fill the whole
 * 65,536-frame ring (about 1.49 s at 44.1 kHz) and JD measured
 * about a second of pistol latency on real hardware: the
 * effect was being mixed up to a second and a half into the
 * listener's future. The budget now, worst case, in frames at
 * 44100 Hz: lead 1024 (23 ms) + the Win32 output queue of
 * 3 x 1024 (70 ms) = 4096 frames, about 93 ms, plus whatever
 * the OS audio stack itself adds. The ring's capacity stays
 * 65,536 frames; the bound, not the capacity, is the policy.
 *
 * DIAGNOSTICS: with the settings file's audio_debug key on
 * (DoomInfinite.ini, see settings.h), or the environment
 * variable DOOM_AUDIO_DEBUG set (its presence forces the
 * diagnostics on over the file), the module logs to stderr:
 * what audio_init found in the WAD (GENMIDI, effect samples),
 * and for every track request each lump tried (name, size,
 * magic, parse result) and the first second's rendered peak
 * of the chosen track. Off by default; the log never touches
 * the game's event log.
 *   Nothing in the game core knows this module exists: the
 *   front ends hook it to the same event callback that prints
 *   the log, and the battery proves the point (event logs with
 *   audio on and audio off are byte-identical).
 *
 * MUSIC: one track per level, from the loaded WAD. The track
 * table is the Doom II rotation (D_RUNNIN first); level N
 * starts at rotation slot (N-1) mod 32 and walks forward to
 * the first lump the WAD actually carries, so a partial WAD
 * still gets music. A lump is parsed by its magic: "MUS\x1a"
 * goes to the MUS parser (an owned DOOM2.WAD), "MThd" to the
 * MIDI parser (Freedoom). The track loops; the 10 ms end fade
 * of the offline renderer is not applied to the loop (the
 * stream is the raw synth), and the loop point is the song's
 * end plus its two-second decay tail.
 *
 * EFFECTS: the pistol (DSPISTOL), the door (DSDOROPN), and
 * the pickup (DSITEMUP) samples from the WAD, decoded from
 * the DMX lump format (8-bit unsigned samples with a rate
 * header), resampled by linear interpolation to the output
 * rate and mixed under the music. A WAD missing a lump simply
 * has no such effect.
 *
 * Output format everywhere: 44100 Hz, stereo, 16-bit. */
#ifndef AUDIO_H
#define AUDIO_H

#include "wad.h"

#define AUDIO_SR 44100
#define AUDIO_RING_FRAMES 65536 /* ring capacity (power of two) */
/* How far ahead of the consumer the producer may render. An
   effect mixed at the write position is heard after this many
   frames plus the output side's queue: see the lead bound in
   the contract above. 1024 frames is about 23 ms. */
#define AUDIO_LEAD_FRAMES 1024

enum {
    AUDIO_SFX_PISTOL = 0,
    AUDIO_SFX_DOOR,
    AUDIO_SFX_ITEMUP,
    AUDIO_SFX_PAIN,         /* DSPLPAIN: the marine's hurt grunt */
    AUDIO_SFX_DIE,          /* DSPLDIE: the marine's death cry */
    AUDIO_SFX_ENEMY_PAIN,   /* DSPOPAIN: an enemy takes a hit */
    AUDIO_SFX_ENEMY_DIE,    /* DSSGTDTH: an enemy goes down */
    AUDIO_SFX_ENEMY_ATTACK, /* DSSGTATK: the bite that lands */
    AUDIO_SFX_GETPOW,       /* DSGETPOW: key and armor pickups */
    AUDIO_SFX_TELEPT,       /* DSTELEPT: the exit teleport */
    AUDIO_SFX_COUNT
};

typedef struct audio_engine audio_engine;

/* Create an engine bound to a loaded WAD (the WAD must outlive
   the engine; it is read, never modified). Loads the GENMIDI
   bank (built-in fallback when the WAD has none) and indexes
   the effect samples. Returns NULL on allocation failure.
   No thread is started here: the front end owns the thread
   and calls audio_produce from it. */
audio_engine *audio_init(const wadfile *wad);
void audio_shutdown(audio_engine *e);

/* Preset the diagnostics flag from the settings file (see
   settings.h), before audio_init. The DOOM_AUDIO_DEBUG
   environment variable, when present, still forces the
   diagnostics on at audio_init over this preset. */
void audio_debug_preset(int on);

/* --- sim-side calls: atomics only, never blocking --- */

/* Ask for the music of a 1-based level number. Cheap enough
   to call from inside the event callback, mid-tick. */
void audio_request_track(audio_engine *e, int level_no);
/* Ask for the title (menu) music: the first of D_DM2TTL and
   D_INTRO the WAD carries, through the same machinery. The
   front ends call this when the launch menu opens; the next
   level request takes over when the game starts. */
void audio_request_title(audio_engine *e);
/* Queue one effect. Dropped silently when the queue is full. */
void audio_sfx(audio_engine *e, int sfx_id);
void audio_set_muted(audio_engine *e, int muted);
int  audio_muted(const audio_engine *e);
void audio_set_volume(audio_engine *e, int percent); /* 0..100 */
int  audio_volume(const audio_engine *e);

/* --- audio-thread calls (one producer thread only) --- */

/* One producer pass: apply any pending track request (parse
   and open the stream here, on this thread), start any queued
   effects, and render into the ring until the lead bound
   (AUDIO_LEAD_FRAMES ahead of the consumer) or one chunk
   (4096 frames) has been produced. Returns the number of
   frames rendered this pass; 0 means the producer is already
   as far ahead as it may go (the caller should sleep
   briefly). */
long audio_produce(audio_engine *e);

/* --- consumer calls (the output side) --- */

/* Copy up to `frames` stereo frames out of the ring into out
   (interleaved int16), zero-filling whatever the ring could
   not provide. Returns the number of real (non-silence)
   frames. Never blocks. */
long audio_drain(audio_engine *e, short *out, long frames);

/* Diagnostics for the front ends and the audio test: total
   frames produced, total underrun frames (silence served). */
long audio_produced_frames(const audio_engine *e);
long audio_underrun_frames(const audio_engine *e);
/* Name of the track currently playing ("" when none). */
const char *audio_current_track(const audio_engine *e);

#endif
