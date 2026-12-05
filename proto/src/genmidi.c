/* genmidi.c - GENMIDI lump parser plus a small fallback bank. */
#include <string.h>
#include "genmidi.h"

static void parse_voice(const unsigned char *b, gm_voice *v)
{
    v->mod.am_vib_eg_ksr_mult = b[0];
    v->mod.atk_dec = b[1];
    v->mod.sus_rel = b[2];
    v->mod.wave = b[3];
    v->mod.ksl = b[4];
    v->mod.level = b[5];
    v->feedback = (unsigned char)((b[6] >> 1) & 0x07);
    v->conn = (unsigned char)(b[6] & 0x01);
    v->car.am_vib_eg_ksr_mult = b[7];
    v->car.atk_dec = b[8];
    v->car.sus_rel = b[9];
    v->car.wave = b[10];
    v->car.ksl = b[11];
    v->car.level = b[12];
    /* b[13] unused */
    v->note_offset = (short)(b[14] | (b[15] << 8));
}

int gm_load(const unsigned char *data, int size, gm_bank *out)
{
    int i;
    const unsigned char *names = NULL;
    if (size < 8 + GM_COUNT * 36) return -1;
    if (memcmp(data, "#OPL_II#", 8) != 0) return -1;
    if (size >= 8 + GM_COUNT * 36 + GM_COUNT * 32)
        names = data + 8 + GM_COUNT * 36;
    for (i = 0; i < GM_COUNT; i++) {
        const unsigned char *r = data + 8 + i * 36;
        gm_inst *in = &out->inst[i];
        in->flags = (unsigned short)(r[0] | (r[1] << 8));
        in->finetune = r[2];
        in->fixed_note = r[3];
        parse_voice(r + 4, &in->v[0]);
        parse_voice(r + 20, &in->v[1]);
        if (names) {
            memcpy(in->name, names + i * 32, 32);
            in->name[32] = 0;
        } else {
            in->name[0] = 0;
        }
    }
    out->have = 1;
    return 0;
}

/* Fallback patches: one generic FM voice per slot with mild variety by
   program number, plus percussive envelopes on the drum slots. Only
   used when a WAD has no GENMIDI lump. */
void gm_fallback(gm_bank *out)
{
    int i;
    for (i = 0; i < GM_COUNT; i++) {
        gm_inst *in = &out->inst[i];
        gm_voice *v = &in->v[0];
        in->flags = 0;
        in->finetune = 128;
        in->fixed_note = 0;
        in->name[0] = 0;
        memset(&in->v[1], 0, sizeof in->v[1]);
        v->mod.am_vib_eg_ksr_mult = 0x21; /* EG on, mult 1 */
        v->mod.atk_dec = 0x8A;
        v->mod.sus_rel = 0x46;
        v->mod.wave = 0;
        v->mod.ksl = 0;
        v->mod.level = 24;
        v->feedback = 4;
        v->conn = 0;
        v->car.am_vib_eg_ksr_mult = 0x21;
        v->car.atk_dec = 0xA6;
        v->car.sus_rel = (i >= 128) ? 0x28 : 0x46; /* drums decay away */
        v->car.wave = 0;
        v->car.ksl = 0;
        v->car.level = 8;
        v->note_offset = 0;
        if (i >= 128) in->flags = GM_FLAG_FIXED, in->fixed_note = (unsigned char)(i - 128 + 35);
    }
    out->have = 0;
}
