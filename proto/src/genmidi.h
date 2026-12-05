/* genmidi.h - the DMX GENMIDI instrument bank: 175 OPL patches
   (128 melodic + 47 percussion) carried inside the WAD itself.
   Layout per the Doom Wiki GENMIDI article (verified against the
   Freedoom 0.13 lump byte by byte in gmstat.c):
     "#OPL_II#" magic, then 175 records of 36 bytes:
       u16 flags (1 = fixed pitch, 4 = double voice)
       u8  fine tuning for voice 2 (128 = center)
       u8  fixed note (percussion)
       two 16-byte voices:
         [0]  modulator AM/VIB/EG/KSR/MULT   (OPL reg 0x20)
         [1]  modulator attack/decay         (OPL reg 0x60)
         [2]  modulator sustain/release      (OPL reg 0x80)
         [3]  modulator waveform select      (OPL reg 0xE0)
         [4]  modulator key scale level      (OPL reg 0x40 bits 7-6)
         [5]  modulator output level         (OPL reg 0x40 bits 5-0)
         [6]  feedback/connection            (OPL reg 0xC0)
         [7]  carrier AM/VIB/EG/KSR/MULT
         [8]  carrier attack/decay
         [9]  carrier sustain/release
         [10] carrier waveform select
         [11] carrier key scale level
         [12] carrier output level
         [13] unused
         [14..15] base note offset, signed 16-bit LE (semitones)
     Freedoom appends 175 x 32-byte ASCII instrument names. */
#ifndef GENMIDI_H
#define GENMIDI_H

typedef struct {
    unsigned char am_vib_eg_ksr_mult; /* reg 0x20 */
    unsigned char atk_dec;            /* reg 0x60 */
    unsigned char sus_rel;            /* reg 0x80 */
    unsigned char wave;               /* reg 0xE0 (masked to 0..3 by OPL2) */
    unsigned char ksl;                /* reg 0x40 bits 7-6 */
    unsigned char level;              /* reg 0x40 bits 5-0 (attenuation) */
} gm_op;

typedef struct {
    gm_op mod, car;
    unsigned char feedback;           /* 0..7 */
    unsigned char conn;               /* 0 = FM, 1 = additive */
    short note_offset;                /* semitones */
} gm_voice;

typedef struct {
    unsigned short flags;
    unsigned char finetune;           /* voice 2 tuning, 128 = center */
    unsigned char fixed_note;
    gm_voice v[2];
    char name[33];
} gm_inst;

#define GM_FLAG_FIXED  0x0001
#define GM_FLAG_2VOICE 0x0004
#define GM_COUNT 175

typedef struct {
    gm_inst inst[GM_COUNT];
    int have;      /* 1 = loaded from a GENMIDI lump, 0 = fallback bank */
} gm_bank;

/* Parse a GENMIDI lump. Returns 0 on success. */
int gm_load(const unsigned char *data, int size, gm_bank *out);

/* Fill the bank with a small built-in set (insurance for WADs with no
   GENMIDI lump; the Freedoom WAD carries the full bank). */
void gm_fallback(gm_bank *out);

#endif
