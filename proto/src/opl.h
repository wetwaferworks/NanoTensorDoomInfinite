/* opl.h - software OPL2-style FM renderer. */
#ifndef OPL_H
#define OPL_H

#include "song.h"
#include "genmidi.h"

typedef struct {
    short *pcm;          /* interleaved stereo 16-bit, owned */
    long frames;
    int sr;
    double seconds;
    long note_ons;
    double peak;         /* pre-clip peak amplitude */
    int voices_peak;
} opl_result;

/* Render the whole song to a stereo PCM buffer. Returns 0 on success. */
int opl_render(const song *s, const gm_bank *bank, int sr,
               opl_result *out, char *err, int errsz);

void opl_result_free(opl_result *r);

/* Streaming renderer (P2): the same synth as a pull stream.
   opl_stream_fill renders the next frames into the caller's
   buffer and returns how many it wrote; it returns short at
   the end of the song (after the decay tail), and the caller
   reopens the stream to loop. The offline opl_render above is
   a wrapper over this stream and produces identical bytes. */
typedef struct opl_stream opl_stream;
opl_stream *opl_stream_open(const song *s, const gm_bank *bank, int sr);
void opl_stream_close(opl_stream *st);
long opl_stream_fill(opl_stream *st, short *out, long want);
long opl_stream_total(const opl_stream *st);
int opl_stream_done(const opl_stream *st);

#endif
