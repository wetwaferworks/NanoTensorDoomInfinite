/* opl.c - a small two-operator FM synthesizer in the spirit of the
   Yamaha OPL2 (the AdLib / Sound Blaster music chip the original
   game shipped with), driven by the WAD's own GENMIDI bank.
 *
 * Model per GENMIDI voice: two operators (modulator, carrier), each
   with waveform (OPL2 set 0..3), ADSR envelope from the patch rates,
   output level and key-scale level; feedback on the modulator;
   FM or additive connection. Envelope timings use smooth exponential
   curves fitted to the chip's rate behaviour: a musical
   approximation, not cycle-accurate emulation.
 *
 * Determinism: fixed-order float arithmetic, no fast-math, a
   precomputed sine table. Same song + bank + rate = same bytes.
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "opl.h"

#define PI 3.14159265358979323846
#define MAX_VOICES 96
#define SINE_BITS 13
#define SINE_SIZE (1 << SINE_BITS)

static float sine_tab[SINE_SIZE];
static int sine_ready = 0;

static void sine_init(void)
{
    int i;
    if (sine_ready) return;
    for (i = 0; i < SINE_SIZE; i++)
        sine_tab[i] = (float)sin(2.0 * PI * (double)i / (double)SINE_SIZE);
    sine_ready = 1;
}

/* phase in cycles [0,1) */
static double wave_sample(int wave, double ph)
{
    long idx;
    double frac, a, b, s;
    ph -= floor(ph);
    if ((wave & 3) == 1 && ph >= 0.5) return 0.0;   /* half sine */
    if ((wave & 3) == 3 && ph >= 0.25) return 0.0;  /* quarter sine */
    idx = (long)(ph * SINE_SIZE);
    frac = ph * SINE_SIZE - (double)idx;
    a = sine_tab[idx & (SINE_SIZE - 1)];
    b = sine_tab[(idx + 1) & (SINE_SIZE - 1)];
    s = a + (b - a) * frac;
    if ((wave & 3) == 2) return s < 0 ? -s : s;     /* abs sine */
    return s;
}

static const double mult_tab[16] = {
    0.5, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 10, 12, 12, 15, 15
};

/* Full-scale time (ms) for an envelope phase at the given rate. */
static double atk_ms(double rate)
{
    if (rate < 1.0) return 4500.0;
    return 4500.0 * pow(2.0, -(rate - 1.0) * 0.72);
}
static double dec_ms(double rate)
{
    if (rate < 1.0) return 24000.0;
    return 24000.0 * pow(2.0, -(rate - 1.0) * 0.55);
}

enum { ES_OFF = 0, ES_ATK, ES_DEC, ES_SUS, ES_REL };

typedef struct {
    double phase;      /* cycles */
    double inc;        /* cycles per sample */
    double env;        /* 0..1 */
    int state;
    double coef_a, coef_d, coef_r;   /* per-sample exponential steps */
    double sus_amp;                  /* sustain target amplitude */
    int eg_hold;                     /* EGT bit: hold at sustain */
    double tl_amp;                   /* output level + KSL amplitude */
    double fb1, fb2;                 /* feedback history (modulator) */
} oper;

typedef struct {
    int active;
    int chan, note;
    const gm_voice *patch;
    oper mod, car;
    double gain;         /* velocity * channel gain */
    double pan_l, pan_r;
    double semis;        /* note + patch offset + finetune (no bend) */
    int held;            /* note off received while sustain pedal down */
} voice;

typedef struct {
    int program;
    double vol, expr, pan;   /* 0..1 */
    double bend_semis;
    int sustain;
} chan_state;

static double note_freq(double semis)
{
    return 440.0 * pow(2.0, (semis - 69.0) / 12.0);
}

static void oper_setup(oper *o, const gm_op *p, double freq, int note, int sr)
{
    int mult = p->am_vib_eg_ksr_mult & 0x0F;
    int ksr = (p->am_vib_eg_ksr_mult & 0x10) != 0;
    int ar = (p->atk_dec >> 4) & 0x0F;
    int dr = p->atk_dec & 0x0F;
    int sl = (p->sus_rel >> 4) & 0x0F;
    int rr = p->sus_rel & 0x0F;
    double rate_adj = ksr ? (note / 12 > 4 ? (note / 12 - 4) * 0.25 : 0.0) : 0.0;
    double ksl_db;
    o->phase = 0.0;
    o->inc = freq * mult_tab[mult] / (double)sr;
    o->env = 0.0;
    o->state = ES_ATK;
    o->coef_a = 1.0 - exp(-1.0 / ((atk_ms(ar + rate_adj) / 3.5) * 0.001 * sr));
    o->coef_d = 1.0 - exp(-1.0 / ((dec_ms(dr + rate_adj) / 4.5) * 0.001 * sr));
    o->coef_r = 1.0 - exp(-1.0 / ((dec_ms(rr + rate_adj) / 4.5) * 0.001 * sr));
    if (ar == 0) { o->env = 0.0; o->state = ES_OFF; }
    if (ar == 15) { o->env = 1.0; o->state = ES_DEC; }
    o->sus_amp = pow(10.0, -(double)sl * 3.0 / 20.0);
    o->eg_hold = (p->am_vib_eg_ksr_mult & 0x20) != 0;
    ksl_db = (double)(p->ksl >> 6) * 1.5 *
             (note > 36 ? ((double)note - 36.0) / 12.0 : 0.0);
    o->tl_amp = pow(10.0, -((double)p->level * 0.75 + ksl_db) / 20.0);
    o->fb1 = o->fb2 = 0.0;
}

static void oper_release(oper *o)
{
    if (o->state != ES_OFF) o->state = ES_REL;
}

static void oper_step(oper *o)
{
    switch (o->state) {
    case ES_ATK:
        o->env += (1.0 - o->env) * o->coef_a;
        if (o->env > 0.995) { o->env = 1.0; o->state = ES_DEC; }
        break;
    case ES_DEC: {
        double target = o->eg_hold ? o->sus_amp : 0.0;
        o->env += (target - o->env) * o->coef_d;
        if (o->eg_hold) {
            if (fabs(o->env - o->sus_amp) < 0.004) { o->env = o->sus_amp; o->state = ES_SUS; }
        } else if (o->env < 0.004) {
            o->env = 0.0; o->state = ES_OFF;   /* percussive: decayed away */
        }
        break;
    }
    case ES_SUS:
        break;
    case ES_REL:
        o->env += (0.0 - o->env) * o->coef_r;
        if (o->env < 0.004) { o->env = 0.0; o->state = ES_OFF; }
        break;
    default:
        break;
    }
}

/* One sample of one voice (before gain/pan). */
static double voice_sample(voice *v)
{
    oper *m = &v->mod, *c = &v->car;
    double fb_avg, m_out, out;
    /* modulator with self-feedback */
    fb_avg = (m->fb1 + m->fb2) * 0.5;
    {
        double fb_amt = v->patch->feedback == 0 ? 0.0
                        : (double)(v->patch->feedback * v->patch->feedback) * 0.06;
        double ph = m->phase + fb_avg * fb_amt;
        m_out = wave_sample(v->patch->mod.wave, ph) * m->env * m->tl_amp;
    }
    m->fb2 = m->fb1;
    m->fb1 = m_out;
    m->phase += m->inc;
    if (v->patch->conn == 0) { /* FM */
        double ph = c->phase + m_out * (2.0 * PI);
        out = wave_sample(v->patch->car.wave, ph) * c->env * c->tl_amp;
    } else {                    /* additive */
        out = (m_out + wave_sample(v->patch->car.wave, c->phase) *
               c->env * c->tl_amp) * 0.6;
    }
    c->phase += c->inc;
    oper_step(m);
    oper_step(c);
    return out;
}

static void voice_retune(voice *v, const chan_state *cs, int sr)
{
    double f = note_freq(v->semis + cs->bend_semis);
    int mm = v->patch->mod.am_vib_eg_ksr_mult & 0x0F;
    int cm = v->patch->car.am_vib_eg_ksr_mult & 0x0F;
    v->mod.inc = f * mult_tab[mm] / (double)sr;
    v->car.inc = f * mult_tab[cm] / (double)sr;
}


/* ---------------------------------------------------------------- */
/* Streaming renderer (P2, Dec 4, 2026).                            */
/*                                                                  */
/* The same renderer as opl_render below, restructured as a         */
/* pull stream: opl_stream_fill renders the next N frames into      */
/* the caller's buffer, so the game's audio thread can render a     */
/* song a chunk at a time forever (the front end reopens the         */
/* stream to loop) instead of rendering twelve minutes into RAM     */
/* before the first note. The per-frame arithmetic is the           */
/* original loop body, unchanged: the offline render is now a       */
/* wrapper over the stream, and a bench test renders D_RUNNIN       */
/* both ways and compares every byte.                               */
/* ---------------------------------------------------------------- */

struct opl_stream {
    chan_state cs[16];
    voice voices[MAX_VOICES];
    int nvoices, voices_peak;
    const song *s;
    const gm_bank *bank;
    int sr;
    double pos;          /* sample position of the next event */
    double spt;          /* samples per tick */
    long ev_frame;
    int evi;
    long frame, total_frames;
    long note_ons;
    double peak;
};

opl_stream *opl_stream_open(const song *s, const gm_bank *bank, int sr)
{
    opl_stream *st;
    int i;
    const double tail_seconds = 2.0;
    const double max_seconds = 12.0 * 60.0;

    sine_init();
    st = (opl_stream *)calloc(1, sizeof(opl_stream));
    if (!st) return NULL;
    st->s = s;
    st->bank = bank;
    st->sr = sr;
    for (i = 0; i < 16; i++) {
        st->cs[i].program = 0;
        st->cs[i].vol = 100.0 / 127.0;
        st->cs[i].expr = 1.0;
        st->cs[i].pan = 0.5;
        st->cs[i].bend_semis = 0.0;
        st->cs[i].sustain = 0;
    }
    /* Total length: integrate the tempo map over the event list. */
    {
        double tpos = 0.0, tspt;
        uint32_t prev_tick = 0;
        if (s->fixed_tps > 0) tspt = (double)sr / (double)s->fixed_tps;
        else tspt = 500000.0 / (double)s->tpq / 1000000.0 * (double)sr;
        for (i = 0; i < s->nev; i++) {
            tpos += (double)(s->ev[i].tick - prev_tick) * tspt;
            prev_tick = s->ev[i].tick;
            if (!s->fixed_tps && s->ev[i].kind == EV_TEMPO && s->ev[i].val > 0)
                tspt = (double)s->ev[i].val / (double)s->tpq / 1000000.0 * (double)sr;
        }
        st->total_frames = (long)(tpos + 0.5) + (long)(tail_seconds * sr);
        if (st->total_frames > (long)(max_seconds * sr))
            st->total_frames = (long)(max_seconds * sr);
    }
    if (s->fixed_tps > 0) st->spt = (double)sr / (double)s->fixed_tps;
    else st->spt = 500000.0 / (double)s->tpq / 1000000.0 * (double)sr;
    return st;
}

void opl_stream_close(opl_stream *st)
{
    free(st);
}

long opl_stream_total(const opl_stream *st)
{
    return st ? st->total_frames : 0;
}

int opl_stream_done(const opl_stream *st)
{
    return !st || st->frame >= st->total_frames;
}

/* Apply one song event to the stream state. The body is the
   event switch of the original whole-song render, verbatim. */
static void stream_apply(opl_stream *st, const sng_event *e)
{
    chan_state *cs = st->cs;
    voice *voices = st->voices;
    const song *s = st->s;
    const gm_bank *bank = st->bank;
    int sr = st->sr;
    switch (e->kind) {
    case EV_PROGRAM:
        cs[e->chan].program = e->a;
        break;
    case EV_CTRL: {
        chan_state *c = &cs[e->chan];
        if (e->a == CTL_VOLUME) c->vol = e->b / 127.0;
        else if (e->a == CTL_EXPR) c->expr = e->b / 127.0;
        else if (e->a == CTL_PAN) c->pan = e->b / 127.0;
        else if (e->a == CTL_SUSTAIN) {
            c->sustain = e->b >= 64;
            if (!c->sustain) {
                int k;
                for (k = 0; k < st->nvoices; k++)
                    if (voices[k].chan == e->chan && voices[k].held) {
                        voices[k].held = 0;
                        oper_release(&voices[k].mod);
                        oper_release(&voices[k].car);
                    }
            }
        } else if (e->a == CTL_ALL_NOTES_OFF || e->a == CTL_ALL_SOUND_OFF) {
            int k;
            for (k = 0; k < st->nvoices; k++)
                if (voices[k].chan == e->chan) {
                    if (e->a == CTL_ALL_SOUND_OFF) {
                        voices[k].mod.state = ES_OFF;
                        voices[k].car.state = ES_OFF;
                        voices[k].active = 0;
                    } else {
                        oper_release(&voices[k].mod);
                        oper_release(&voices[k].car);
                    }
                }
        }
        break;
    }
    case EV_BEND: {
        int k;
        cs[e->chan].bend_semis = e->val / 1024.0;
        for (k = 0; k < st->nvoices; k++)
            if (voices[k].chan == e->chan)
                voice_retune(&voices[k], &cs[e->chan], sr);
        break;
    }
    case EV_NOTE_ON: {
        int is_perc = (e->chan == s->perc_chan);
        int inst_idx = is_perc ? 128 + (e->a - 35) : cs[e->chan].program;
        const gm_inst *in;
        int nv, k;
        if (inst_idx < 0) inst_idx = 0;
        if (inst_idx >= GM_COUNT) inst_idx = GM_COUNT - 1;
        in = &bank->inst[inst_idx];
        nv = (in->flags & GM_FLAG_2VOICE) ? 2 : 1;
        for (k = 0; k < nv; k++) {
            voice *v;
            int slot = -1, j;
            double semis, f0;
            if (st->nvoices < MAX_VOICES) slot = st->nvoices++;
            else {
                /* steal the quietest voice */
                double best = 1e30;
                for (j = 0; j < st->nvoices; j++) {
                    double lvl = voices[j].mod.env + voices[j].car.env;
                    if (lvl < best) { best = lvl; slot = j; }
                }
            }
            v = &voices[slot];
            memset(v, 0, sizeof *v);
            v->active = 1;
            v->chan = e->chan;
            v->note = e->a;
            v->patch = &in->v[k];
            semis = (double)e->a + (double)in->v[k].note_offset;
            if (in->flags & GM_FLAG_FIXED)
                semis = (double)in->fixed_note + (double)in->v[k].note_offset;
            if (k == 1)
                semis += ((double)in->finetune - 128.0) / 32.0;
            v->semis = semis;
            f0 = note_freq(semis + cs[e->chan].bend_semis);
            oper_setup(&v->mod, &in->v[k].mod, f0, e->a, sr);
            oper_setup(&v->car, &in->v[k].car, f0, e->a, sr);
            v->gain = (e->b / 127.0) * cs[e->chan].vol * cs[e->chan].expr;
            {
                double ang = cs[e->chan].pan * (PI / 2.0);
                v->pan_l = cos(ang);
                v->pan_r = sin(ang);
            }
            st->note_ons++;
        }
        if (st->nvoices > st->voices_peak) st->voices_peak = st->nvoices;
        break;
    }
    case EV_NOTE_OFF: {
        int k;
        for (k = 0; k < st->nvoices; k++) {
            voice *v = &voices[k];
            if (v->active && v->chan == e->chan && v->note == e->a) {
                /* match both GENMIDI voices of the note: they
                   share chan+note, so release all matches */
                if (cs[e->chan].sustain) v->held = 1;
                else {
                    oper_release(&v->mod);
                    oper_release(&v->car);
                }
            }
        }
        break;
    }
    default:
        break;
    }
}

long opl_stream_fill(opl_stream *st, short *out, long want)
{
    long n = 0;
    if (!st || !out || want <= 0) return 0;
    while (n < want && st->frame < st->total_frames) {
        long f = st->frame;
        const song *s = st->s;
        /* apply every event scheduled at or before this frame */
        while (st->evi < s->nev) {
            const sng_event *e;
            e = &s->ev[st->evi];
            if (f < st->ev_frame && st->evi > 0) break;
            if (st->evi == 0) {
                st->pos = (double)e->tick * st->spt;
                st->ev_frame = (long)(st->pos + 0.5);
                if (f < st->ev_frame) break;
            }
            stream_apply(st, e);
            /* tempo change affects the interval after this event */
            if (!s->fixed_tps && e->kind == EV_TEMPO && e->val > 0)
                st->spt = (double)e->val / (double)s->tpq / 1000000.0 * (double)st->sr;
            st->evi++;
            if (st->evi < s->nev) {
                st->pos += (double)(s->ev[st->evi].tick - e->tick) * st->spt;
                st->ev_frame = (long)(st->pos + 0.5);
            }
        }
        /* mix one frame */
        {
            double l = 0.0, r = 0.0;
            int k = 0;
            while (k < st->nvoices) {
                voice *v = &st->voices[k];
                double smp;
                if (!v->active ||
                    (v->mod.state == ES_OFF && v->car.state == ES_OFF)) {
                    st->voices[k] = st->voices[--st->nvoices];
                    continue;
                }
                smp = voice_sample(v) * v->gain * 0.30;
                l += smp * v->pan_l;
                r += smp * v->pan_r;
                k++;
            }
            if (fabs(l) > st->peak) st->peak = fabs(l);
            if (fabs(r) > st->peak) st->peak = fabs(r);
            l = tanh(l);
            r = tanh(r);
            out[n * 2] = (short)(l * 32000.0);
            out[n * 2 + 1] = (short)(r * 32000.0);
        }
        st->frame++;
        n++;
    }
    return n;
}

int opl_render(const song *s, const gm_bank *bank, int sr,
               opl_result *out, char *err, int errsz)
{
    opl_stream *st;
    short *pcm;
    long total_frames, done = 0;

    memset(out, 0, sizeof *out);
    st = opl_stream_open(s, bank, sr);
    if (!st) { snprintf(err, (size_t)errsz, "out of memory for stream state"); return -1; }
    total_frames = st->total_frames;
    pcm = (short *)calloc((size_t)(total_frames > 0 ? total_frames : 1) * 2, sizeof(short));
    if (!pcm) {
        opl_stream_close(st);
        snprintf(err, (size_t)errsz, "out of memory for PCM buffer");
        return -1;
    }
    while (done < total_frames) {
        long got = opl_stream_fill(st, pcm + done * 2, total_frames - done);
        if (got <= 0) break;
        done += got;
    }
    /* 10 ms fade at the very end to avoid a click */
    {
        long fade = sr / 100, k;
        if (fade > total_frames) fade = total_frames;
        for (k = 0; k < fade; k++) {
            double g = (double)(fade - k) / (double)fade;
            long idx = total_frames - fade + k;
            pcm[idx * 2] = (short)(pcm[idx * 2] * g);
            pcm[idx * 2 + 1] = (short)(pcm[idx * 2 + 1] * g);
        }
    }
    out->pcm = pcm;
    out->frames = total_frames;
    out->sr = sr;
    out->seconds = (double)total_frames / (double)sr;
    out->note_ons = st->note_ons;
    out->peak = st->peak;
    out->voices_peak = st->voices_peak;
    opl_stream_close(st);
    return 0;
}

void opl_result_free(opl_result *r)
{
    free(r->pcm);
    r->pcm = NULL;
}
