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

#endif
