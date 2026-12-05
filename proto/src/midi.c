/* midi.c - parser for Standard MIDI Files (the format Freedoom 0.13
   actually ships in its music lumps), decoding into the common song
   events. Handles format 0 and 1, running status, tempo meta events,
   SysEx skipping, and SMPTE time divisions. */
#include <stdio.h>
#include <string.h>
#include "song.h"

static uint32_t rd32(const unsigned char *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}
static int rd16b(const unsigned char *p) { return (p[0] << 8) | p[1]; }

/* Read a variable-length quantity; advances *pos. Returns -1 on overrun. */
static long rdvar(const unsigned char *d, int size, int *pos)
{
    long v = 0;
    int i;
    for (i = 0; i < 4; i++) {
        int b;
        if (*pos >= size) return -1;
        b = d[(*pos)++];
        v = (v << 7) | (long)(b & 0x7F);
        if (!(b & 0x80)) return v;
    }
    return v; /* 4 bytes max per spec; extra bits ignored */
}

int midi_load(const unsigned char *data, int size, song *out,
              char *err, int errsz)
{
    int ntrk, division, t;
    if (size < 14 || memcmp(data, "MThd", 4) != 0) {
        snprintf(err, (size_t)errsz, "not a MIDI file (bad magic)");
        return -1;
    }
    song_init(out);
    ntrk = rd16b(data + 10);
    division = rd16b(data + 12);
    if (division & 0x8000) {
        /* SMPTE: high byte is negative frames/sec, low byte ticks/frame */
        int fps = 256 - ((division >> 8) & 0xFF);
        int tpf = division & 0xFF;
        if (fps == 29) fps = 30; /* drop-frame approximated as 30 */
        out->fixed_tps = fps * tpf;
        out->tpq = tpf;
    } else {
        out->tpq = division > 0 ? division : 96;
        out->fixed_tps = 0;
    }
    out->perc_chan = 9;

    {
        int pos = 8 + (int)rd32(data + 4); /* skip header chunk */
        for (t = 0; t < ntrk; t++) {
            int tlen, tend, status = 0;
            uint32_t tick = 0;
            if (pos + 8 > size || memcmp(data + pos, "MTrk", 4) != 0) {
                snprintf(err, (size_t)errsz, "MIDI: track %d header missing", t);
                return -1;
            }
            tlen = (int)rd32(data + pos + 4);
            pos += 8;
            tend = pos + tlen;
            if (tend > size) tend = size;
            while (pos < tend) {
                long delta = rdvar(data, tend, &pos);
                int b, type, chan;
                if (delta < 0) { snprintf(err, (size_t)errsz, "MIDI: bad delta"); return -1; }
                tick += (uint32_t)delta;
                if (pos >= tend) break;
                b = data[pos];
                if (b & 0x80) { status = b; pos++; }
                else if (!status) { snprintf(err, (size_t)errsz, "MIDI: running status without status"); return -1; }
                type = status & 0xF0;
                chan = status & 0x0F;
                if (status == 0xFF) { /* meta event */
                    int mtype;
                    long mlen, i;
                    if (pos >= tend) break;
                    mtype = data[pos++];
                    mlen = rdvar(data, tend, &pos);
                    if (mlen < 0) return -1;
                    if (mtype == 0x51 && mlen == 3 && pos + 3 <= tend) {
                        int us = (data[pos] << 16) | (data[pos + 1] << 8) | data[pos + 2];
                        song_add(out, tick, EV_TEMPO, 0, 0, 0, us);
                    }
                    for (i = 0; i < mlen && pos < tend; i++) pos++;
                    status = 0; /* meta events cancel running status */
                } else if (status == 0xF0 || status == 0xF7) {
                    long slen = rdvar(data, tend, &pos), i;
                    if (slen < 0) return -1;
                    for (i = 0; i < slen && pos < tend; i++) pos++;
                    status = 0;
                } else if (type == 0x80 || type == 0x90) {
                    int note, vel;
                    if (pos + 1 >= tend) break;
                    note = data[pos] & 0x7F; vel = data[pos + 1] & 0x7F;
                    pos += 2;
                    if (type == 0x90 && vel > 0)
                        song_add(out, tick, EV_NOTE_ON, chan, note, vel, 0);
                    else
                        song_add(out, tick, EV_NOTE_OFF, chan, note, 0, 0);
                } else if (type == 0xA0 || type == 0xB0 || type == 0xE0) {
                    int a, b2;
                    if (pos + 1 >= tend) break;
                    a = data[pos] & 0x7F; b2 = data[pos + 1] & 0x7F;
                    pos += 2;
                    if (type == 0xB0)
                        song_add(out, tick, EV_CTRL, chan, a, b2, 0);
                    else if (type == 0xE0) {
                        int bend14 = (b2 << 7) | a; /* lsb in a, msb in b2 */
                        /* semitones = (bend14-8192)/8192*2, stored *1024 */
                        song_add(out, tick, EV_BEND, chan, 0, 0,
                                 (int32_t)((bend14 - 8192) / 4));
                    }
                    /* aftertouch parsed and ignored */
                } else if (type == 0xC0 || type == 0xD0) {
                    int a;
                    if (pos >= tend) break;
                    a = data[pos++] & 0x7F;
                    if (type == 0xC0)
                        song_add(out, tick, EV_PROGRAM, chan, a, 0, 0);
                } else {
                    snprintf(err, (size_t)errsz, "MIDI: bad status %02x", status);
                    return -1;
                }
            }
            pos = tend;
        }
    }
    song_add(out, out->total_ticks, EV_END, 0, 0, 0, 0);
    song_sort(out);
    return 0;
}
