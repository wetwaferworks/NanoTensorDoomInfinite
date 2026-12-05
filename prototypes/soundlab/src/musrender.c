/* musrender.c - soundlab CLI: inspect a music lump and render it
   through the OPL synth to a 16-bit stereo WAV.
   usage:
     musrender <file.wad> <lump>            info only
     musrender <file.wad> <lump> <out.wav>  render at 44100 Hz
     musrender <file.wad> <lump> <out.wav> <samplerate>
*/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "wad.h"
#include "song.h"
#include "genmidi.h"
#include "opl.h"

static int write_wav(const char *path, const short *pcm, long frames, int sr)
{
    FILE *fp = fopen(path, "wb");
    unsigned char h[44];
    long data = frames * 4;
    if (!fp) return -1;
    memset(h, 0, sizeof h);
    memcpy(h, "RIFF", 4);
    h[4] = (unsigned char)((36 + data) & 0xFF);
    h[5] = (unsigned char)(((36 + data) >> 8) & 0xFF);
    h[6] = (unsigned char)(((36 + data) >> 16) & 0xFF);
    h[7] = (unsigned char)(((36 + data) >> 24) & 0xFF);
    memcpy(h + 8, "WAVEfmt ", 8);
    h[16] = 16;
    h[20] = 1;                    /* PCM */
    h[22] = 2;                    /* stereo */
    h[24] = (unsigned char)(sr & 0xFF);
    h[25] = (unsigned char)((sr >> 8) & 0xFF);
    h[26] = (unsigned char)((sr >> 16) & 0xFF);
    h[27] = (unsigned char)((sr >> 24) & 0xFF);
    h[28] = (unsigned char)((sr * 4) & 0xFF);
    h[29] = (unsigned char)(((sr * 4) >> 8) & 0xFF);
    h[30] = (unsigned char)(((sr * 4) >> 16) & 0xFF);
    h[31] = (unsigned char)(((sr * 4) >> 24) & 0xFF);
    h[32] = 4;                    /* block align */
    h[34] = 16;                   /* bits */
    memcpy(h + 36, "data", 4);
    h[40] = (unsigned char)(data & 0xFF);
    h[41] = (unsigned char)((data >> 8) & 0xFF);
    h[42] = (unsigned char)((data >> 16) & 0xFF);
    h[43] = (unsigned char)((data >> 24) & 0xFF);
    if (fwrite(h, 1, 44, fp) != 44) { fclose(fp); return -1; }
    if (frames > 0 && fwrite(pcm, 4, (size_t)frames, fp) != (size_t)frames) {
        fclose(fp); return -1;
    }
    fclose(fp);
    return 0;
}

/* Load a music lump from a WAD into a song, auto-detecting MUS vs MIDI. */
int soundlab_load_song(const char *wadpath, const char *lumpname,
                       song *out, gm_bank *bank, char *err, int errsz)
{
    wadfile w;
    int idx, sz = 0;
    const unsigned char *d;
    if (wad_load(wadpath, &w) != 0) {
        snprintf(err, (size_t)errsz, "cannot load WAD %s", wadpath);
        return -1;
    }
    idx = wad_find(&w, lumpname);
    if (idx < 0) {
        snprintf(err, (size_t)errsz, "no lump %s in %s", lumpname, wadpath);
        wad_free(&w);
        return -1;
    }
    d = wad_lump(&w, idx, &sz);
    if (sz >= 4 && memcmp(d, "MUS\x1a", 4) == 0) {
        if (mus_load(d, sz, out, err, errsz) != 0) { wad_free(&w); return -1; }
    } else if (sz >= 4 && memcmp(d, "MThd", 4) == 0) {
        if (midi_load(d, sz, out, err, errsz) != 0) { wad_free(&w); return -1; }
    } else {
        snprintf(err, (size_t)errsz, "lump %s is neither MUS nor MIDI", lumpname);
        wad_free(&w);
        return -1;
    }
    /* GENMIDI bank from the same WAD when present */
    idx = wad_find(&w, "GENMIDI");
    if (idx >= 0) {
        d = wad_lump(&w, idx, &sz);
        if (gm_load(d, sz, bank) != 0) gm_fallback(bank);
    } else {
        gm_fallback(bank);
    }
    wad_free(&w);
    return 0;
}

#ifndef SOUNDLAB_NO_MAIN
int main(int argc, char **argv)
{
    song s;
    gm_bank bank;
    char err[256];
    int i;
    long notes = 0;
    int chan_notes[16] = {0};
    int progs[128] = {0};
    int cur_prog[16] = {0};

    if (argc < 3) {
        fprintf(stderr, "usage: musrender <wad> <lump> [out.wav] [samplerate]\n");
        return 2;
    }
    if (soundlab_load_song(argv[1], argv[2], &s, &bank, err, sizeof err) != 0) {
        fprintf(stderr, "error: %s\n", err);
        return 1;
    }
    for (i = 0; i < s.nev; i++) {
        const sng_event *e = &s.ev[i];
        if (e->kind == EV_PROGRAM) { cur_prog[e->chan] = e->a; progs[e->a] = 1; }
        if (e->kind == EV_NOTE_ON) {
            notes++;
            chan_notes[e->chan]++;
            progs[cur_prog[e->chan]] = 1;
        }
    }
    printf("lump %s: %d events, %ld note-ons, total ticks %u (%s timing)\n",
           argv[2], s.nev, notes, s.total_ticks,
           s.fixed_tps > 0 ? "fixed rate" : "tempo map");
    printf("GENMIDI bank: %s\n", bank.have ? "from WAD" : "fallback (no GENMIDI lump)");
    printf("channels used:");
    for (i = 0; i < 16; i++) if (chan_notes[i]) printf(" %d(%d)", i, chan_notes[i]);
    printf("\nprograms used:");
    for (i = 0; i < 128; i++) if (progs[i]) printf(" %d", i);
    printf("\n");

    if (argc >= 4) {
        int sr = argc >= 5 ? atoi(argv[4]) : 44100;
        opl_result r;
        clock_t t0 = clock();
        if (opl_render(&s, &bank, sr, &r, err, sizeof err) != 0) {
            fprintf(stderr, "render error: %s\n", err);
            return 1;
        }
        printf("rendered %.2f s at %d Hz in %.2f s CPU: %ld note-ons, "
               "peak %.3f, peak voices %d\n",
               r.seconds, sr, (double)(clock() - t0) / CLOCKS_PER_SEC,
               r.note_ons, r.peak, r.voices_peak);
        if (write_wav(argv[3], r.pcm, r.frames, sr) != 0) {
            fprintf(stderr, "cannot write %s\n", argv[3]);
            return 1;
        }
        printf("wrote %s (%ld frames)\n", argv[3], r.frames);
        opl_result_free(&r);
    }
    song_free(&s);
    return 0;
}
#endif
