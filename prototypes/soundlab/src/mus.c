/* mus.c - parser for id Software's MUS format (the music format of
   the original Doom WADs), decoding into the common song events.
 *
 * MUS layout (per the published MUS spec):
 *   header: "MUS" 0x1A, u16 scoreLen, u16 scoreStart, u16 channels,
 *           u16 secondaryChannels, u16 instrCnt, u16 reserved,
 *           then instrCnt u16 patch numbers (informational).
 *   event byte: bit7 "delay follows", bits 6..4 type, bits 3..0 channel.
 *     type 0: release note      (1 byte: note)
 *     type 1: play note         (1 byte: note, bit7 set means a volume
 *                                byte follows; otherwise the channel's
 *                                last volume is reused)
 *     type 2: pitch wheel       (1 byte: 0..255, 128 = center,
 *                                maps to a 14-bit bend of value<<6)
 *     type 3: system event      (1 byte: 10 all sound off, 11 all notes
 *                                off, 12 mono, 13 poly, 14 reset ctrls)
 *     type 4: change controller (2 bytes: controller, value;
 *                                controller 0 is a program change)
 *     type 5: score end
 *   delay: variable length, 7 bits per byte, high bit = continue.
 *   Ticks run at a fixed 140 per second. Channel 15 is percussion.
 */
#include <stdio.h>
#include <string.h>
#include "song.h"

static int rd16(const unsigned char *p) { return p[0] | (p[1] << 8); }

/* MUS controller number -> normalized (MIDI) controller number.
   -1 = parse and ignore.  -2 = program change. */
static int mus_ctrl_map(int c)
{
    switch (c) {
    case 0: return -2;            /* program change */
    case 1: return 1;             /* modulation (parsed, unused by synth) */
    case 2: return CTL_VOLUME;
    case 3: return CTL_PAN;
    case 4: return CTL_EXPR;
    case 5: return 91;            /* reverb (parsed, unused) */
    case 6: return 93;            /* chorus (parsed, unused) */
    case 7: return CTL_SUSTAIN;
    case 8: return 67;            /* soft pedal (parsed, unused) */
    default: return -1;
    }
}

int mus_load(const unsigned char *data, int size, song *out,
             char *err, int errsz)
{
    int score_len, score_start, pos, end;
    uint32_t tick = 0;
    int last_vol[16];
    int i, done = 0;

    song_init(out);
    if (size < 16 || memcmp(data, "MUS\x1a", 4) != 0) {
        snprintf(err, (size_t)errsz, "not a MUS lump (bad magic)");
        return -1;
    }
    score_len   = rd16(data + 4);
    score_start = rd16(data + 6);
    if (score_start >= size || score_len < 0) {
        snprintf(err, (size_t)errsz, "MUS header out of range");
        return -1;
    }
    end = score_start + score_len;
    if (end > size) end = size;
    pos = score_start;
    for (i = 0; i < 16; i++) last_vol[i] = 127;

    out->tpq = 140;        /* MUS ticks are 1/140 s; tpq unused with fixed_tps */
    out->fixed_tps = 140;
    out->perc_chan = 15;

    while (pos < end && !done) {
        int ev = data[pos++];
        int last = (ev & 0x80) != 0;
        int type = (ev >> 4) & 0x07;
        int chan = ev & 0x0F;
        switch (type) {
        case 0: { /* release note */
            int note;
            if (pos >= end) goto trunc;
            note = data[pos++] & 0x7F;
            song_add(out, tick, EV_NOTE_OFF, chan, note, 0, 0);
            break;
        }
        case 1: { /* play note */
            int nb, note, vol;
            if (pos >= end) goto trunc;
            nb = data[pos++];
            note = nb & 0x7F;
            if (nb & 0x80) {
                if (pos >= end) goto trunc;
                vol = data[pos++] & 0x7F;
                last_vol[chan] = vol;
            } else {
                vol = last_vol[chan];
            }
            song_add(out, tick, EV_NOTE_ON, chan, note, vol, 0);
            break;
        }
        case 2: { /* pitch wheel: 0..255 -> semitones (v-128)/64 */
            int v;
            if (pos >= end) goto trunc;
            v = data[pos++];
            song_add(out, tick, EV_BEND, chan, 0, 0,
                     (int32_t)((v - 128) * 16)); /* semitones*1024: (v-128)/64*1024 */
            break;
        }
        case 3: { /* system event */
            int sys;
            if (pos >= end) goto trunc;
            sys = data[pos++];
            if (sys == 10)
                song_add(out, tick, EV_CTRL, chan, CTL_ALL_SOUND_OFF, 0, 0);
            else if (sys == 11)
                song_add(out, tick, EV_CTRL, chan, CTL_ALL_NOTES_OFF, 0, 0);
            else if (sys == 14) {
                /* reset all controllers: restore defaults */
                song_add(out, tick, EV_CTRL, chan, CTL_VOLUME, 100, 0);
                song_add(out, tick, EV_CTRL, chan, CTL_EXPR, 127, 0);
                song_add(out, tick, EV_CTRL, chan, CTL_PAN, 64, 0);
                song_add(out, tick, EV_BEND, chan, 0, 0, 0);
            }
            /* 12 mono / 13 poly: no effect on this synth */
            break;
        }
        case 4: { /* change controller */
            int ctrl, value, mapped;
            if (pos + 1 >= end) goto trunc;
            ctrl = data[pos++];
            value = data[pos++] & 0x7F;
            mapped = mus_ctrl_map(ctrl);
            if (mapped == -2)
                song_add(out, tick, EV_PROGRAM, chan, value, 0, 0);
            else if (mapped >= 0)
                song_add(out, tick, EV_CTRL, chan, mapped, value, 0);
            break;
        }
        case 5: /* score end */
            done = 1;
            break;
        default:
            snprintf(err, (size_t)errsz,
                     "MUS: reserved event type %d at offset %d", type, pos - 1);
            return -1;
        }
        if (last && !done) {
            uint32_t delay = 0;
            int b;
            do {
                if (pos >= end) goto trunc;
                b = data[pos++];
                delay = (delay << 7) | (uint32_t)(b & 0x7F);
            } while (b & 0x80);
            tick += delay;
        }
    }
    song_add(out, tick, EV_END, 0, 0, 0, 0);
    out->total_ticks = tick;
    song_sort(out);
    return 0;

trunc:
    snprintf(err, (size_t)errsz, "MUS stream truncated at offset %d", pos);
    return -1;
}
