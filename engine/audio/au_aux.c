// au_aux.c — the aux buses' effects (see au_aux.h). Presentation code: libm is fine here.
#include "au_aux.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "au_mix.h"

// A delay line: `len` samples, read and written at `pos`.
typedef struct Line {
    f32 *buf;
    u32 len, pos;
} Line;

static f32 line_out(const Line *l) { return l->buf[l->pos]; }
static void line_put(Line *l, f32 v)
{
    l->buf[l->pos] = v;
    if (++l->pos >= l->len) l->pos = 0;
}

// --- the stages -------------------------------------------------------------------------------------------

// AXFXReverbHi (early reflections off: AXFXReverbHi's earlyGain is 0).
typedef struct AxReverb {
    Line pre[2], comb[2][3], ap[2][2], last[2];
    f32 comb_coef[3], ap_coef, lpf, lpf_prev[2], xtalk, out;
    bool has_pre;
} AxReverb;

typedef struct AxDelay {
    Line line[2];
    f32 fb, out;
} AxDelay;

typedef struct Stage {
    u8 kind;
    union { AxReverb axr; AxDelay axd; } u;
    u32 tail;
} Stage;

struct AuAux {
    Stage st[AU_AUX_STAGES];
    u32 nst;
    f32 gain;
    f32 *mem;                // every delay line, one block
    u32 used, cap;
};

#define AX_RATE 32000.0F
// ref: Brawl's live AXFX_REVERBHI_EXP (claim brawl.audio.aux-reverb): the SDK's delay lengths at 32 kHz
static const u32 kAxComb[3] = { 1789, 1999, 2333 };
static const u32 kAxAllpass[2] = { 433, 149 };
static const u32 kAxLast[2] = { 47, 73 };   // L, R (the surround channel's 67 is unused: no surround here)
static u32 at_rate(u32 n32k) { return (u32)lroundf((f32)n32k * ((f32)AU_RATE / AX_RATE)); }

static f32 clampf(f32 x, f32 lo, f32 hi) { return !(x >= lo) ? lo : x > hi ? hi : x; }

// Lines are carved from one block: a sizing pass (mem NULL) counts, the second hands them out.
static void line_init(AuAux *a, Line *l, u32 len)
{
    if (!len) len = 1;
    l->len = len;
    l->pos = 0;
    l->buf = a->mem ? a->mem + a->used : NULL;
    a->used += len;
}

// -100 dB for a feedback loop of gain `g` per `period` samples: the passes it takes, times the period.
static u32 decay_frames(f32 g, u32 period)
{
    if (!(g > 1e-6F)) return period;
    if (g >= 0.999F) g = 0.999F;
    f32 passes = -5.0F / log10f(g);
    f32 f = (passes + 1.0F) * (f32)period;
    return f > (f32)(AU_RATE * 30) ? (u32)(AU_RATE * 30) : (u32)f;
}

static void stage_setup(AuAux *a, Stage *s, const AuAuxStage *d)
{
    const f32 *p = d->p;
    s->kind = d->kind;
    switch (d->kind) {
    case AU_AUX_AX_REVERB: {
        AxReverb *r = &s->u.axr;
        f32 pre = clampf(p[0], 0.0F, 0.1F), time = clampf(p[1], 0.01F, 10.0F);
        u32 pre_len = (u32)lroundf(pre * (f32)AU_RATE);
        r->has_pre = pre_len > 0;
        for (int c = 0; c < 2; c++) {
            line_init(a, &r->pre[c], pre_len);
            for (int k = 0; k < 3; k++) line_init(a, &r->comb[c][k], at_rate(kAxComb[k]));
            for (int k = 0; k < 2; k++) line_init(a, &r->ap[c][k], at_rate(kAxAllpass[k]));
            line_init(a, &r->last[c], at_rate(kAxLast[c]));
        }
        // ref: the live struct's combCoef (0.6095 for 1789 samples, time 0.78 s): 10^(-3 len / (time x 32000))
        u32 longest = 0;
        for (int k = 0; k < 3; k++) {
            r->comb_coef[k] = powf(10.0F, -3.0F * (f32)kAxComb[k] / (time * AX_RATE));
            if (r->comb[0][k].len > longest) longest = r->comb[0][k].len;
        }
        r->ap_coef = clampf(p[2], 0.0F, 1.0F);
        // the lowpass y = (1 - a) x + a y' with a = 1 - damping per 32 kHz sample: the same time constant here
        f32 a32 = 1.0F - clampf(p[3], 0.0F, 1.0F);
        r->lpf = a32 > 0.0F ? powf(a32, AX_RATE / (f32)AU_RATE) : 0.0F;
        r->xtalk = 0.5F * clampf(p[4], 0.0F, 1.0F);
        r->out = clampf(p[5], 0.0F, 1.0F);
        f32 worst = r->comb_coef[0];   // (the shortest comb decays fastest; the longest sets the tail)
        for (int k = 1; k < 3; k++)
            if (r->comb_coef[k] > worst) worst = r->comb_coef[k];
        s->tail = pre_len + decay_frames(worst, longest) + at_rate(433 + 149 + 73);
        break;
    }
    case AU_AUX_AX_DELAY: {
        AxDelay *dl = &s->u.axd;
        f32 ms = clampf(p[0], 1.0F, 5000.0F);
        u32 len = (u32)lroundf(ms * (f32)AU_RATE / 1000.0F);
        for (int c = 0; c < 2; c++) line_init(a, &dl->line[c], len);
        // ref: AXFXDelay __InitParams: the gains are integers over 128 (feedback percent x 128 / 100, truncated)
        dl->fb = (f32)(s32)(128.0F * (f32)(u32)(100.0F * clampf(p[1], 0.0F, 0.99F)) / 100.0F) / 128.0F;
        dl->out = (f32)(s32)(128.0F * (f32)(u32)(100.0F * clampf(p[2], 0.0F, 1.0F)) / 100.0F) / 128.0F;
        s->tail = decay_frames(dl->fb, len) + len;
        break;
    }
    default: s->kind = AU_AUX_NONE; s->tail = 0; break;
    }
}

AuAux *au_aux_create(const AuAuxDesc *d)
{
    if (!d) return NULL;
    for (int k = 0; k < AU_AUX_STAGES; k++)
        for (int i = 0; i < AU_AUX_PARAMS; i++)
            if (!isfinite(d->stage[k].p[i])) return NULL;
    if (!isfinite(d->gain)) return NULL;
    AuAux *a = calloc(1, sizeof *a);
    if (!a) return NULL;
    a->gain = clampf(d->gain, 0.0F, 4.0F);
    for (int pass = 0; pass < 2; pass++) {   // count the lines, then carve them
        a->used = 0;
        a->nst = 0;
        for (int k = 0; k < AU_AUX_STAGES; k++)
            if (d->stage[k].kind > AU_AUX_NONE && d->stage[k].kind <= AU_AUX_AX_DELAY) stage_setup(a, &a->st[a->nst++], &d->stage[k]);
        if (pass == 0) {
            if (!a->nst || !a->used) {
                free(a);
                return NULL;
            }
            a->cap = a->used;
            a->mem = calloc(a->cap, sizeof(f32));
            if (!a->mem) {
                free(a);
                return NULL;
            }
        }
    }
    return a;
}

void au_aux_destroy(AuAux *a)
{
    if (!a) return;
    free(a->mem);
    free(a);
}

void au_aux_clear(AuAux *a)
{
    if (!a) return;
    memset(a->mem, 0, sizeof(f32) * a->cap);
    for (u32 k = 0; k < a->nst; k++) {
        Stage *s = &a->st[k];
        if (s->kind == AU_AUX_AX_REVERB) s->u.axr.lpf_prev[0] = s->u.axr.lpf_prev[1] = 0.0F;
    }
}

u32 au_aux_tail(const AuAux *a)
{
    u64 t = 0;
    for (u32 k = 0; a && k < a->nst; k++) t += a->st[k].tail;
    return t > 0x7FFFFFFFu ? 0x7FFFFFFFu : (u32)t;
}

// ref: AXFXReverbHiExpCallback 0x80202a58 (Brawl): per channel the pre-delay, the 3 combs (out = the line,
// line = in + out x coef, the outputs summed), 2 allpasses (w = x + g d, line = w, y = d - g w), the lowpass, the
// last allpass; then each channel x 0.6 x fusedGain, L += xt (R + S), R += xt (L + S) (xt = crosstalk / 2), x outGain.
static void ax_reverb(AxReverb *r, f32 *io, u32 frames)
{
    for (u32 i = 0; i < frames; i++) {
        f32 y[2];
        for (int c = 0; c < 2; c++) {
            f32 x = io[2 * i + c];
            if (r->has_pre) {
                f32 d = line_out(&r->pre[c]);
                line_put(&r->pre[c], x);
                x = d;
            }
            f32 acc = 0.0F;
            for (int k = 0; k < 3; k++) {
                f32 d = line_out(&r->comb[c][k]);
                acc += d;
                line_put(&r->comb[c][k], x + d * r->comb_coef[k]);
            }
            for (int k = 0; k < 2; k++) {
                f32 d = line_out(&r->ap[c][k]);
                f32 w = acc + d * r->ap_coef;
                line_put(&r->ap[c][k], w);
                acc = d - w * r->ap_coef;
            }
            f32 lp = (1.0F - r->lpf) * acc + r->lpf * r->lpf_prev[c];
            r->lpf_prev[c] = lp;
            f32 d = line_out(&r->last[c]);
            f32 w = lp + d * r->ap_coef;
            line_put(&r->last[c], w);
            y[c] = (d - w * r->ap_coef) * 0.6F;
        }
        io[2 * i] = (y[0] + r->xtalk * y[1]) * r->out;
        io[2 * i + 1] = (y[1] + r->xtalk * y[0]) * r->out;
    }
}

static void ax_delay(AxDelay *dl, f32 *io, u32 frames)
{
    for (u32 i = 0; i < frames; i++)
        for (int c = 0; c < 2; c++) {
            f32 d = line_out(&dl->line[c]);
            line_put(&dl->line[c], d * dl->fb + io[2 * i + c]);
            io[2 * i + c] = d * dl->out;
        }
}

void au_aux_process(AuAux *a, f32 *io, u32 frames)
{
    if (!a) return;
    for (u32 k = 0; k < a->nst; k++) {
        Stage *s = &a->st[k];
        switch (s->kind) {
        case AU_AUX_AX_REVERB: ax_reverb(&s->u.axr, io, frames); break;
        case AU_AUX_AX_DELAY: ax_delay(&s->u.axd, io, frames); break;
        default: break;
        }
    }
    if (a->gain != 1.0F)
        for (u32 i = 0; i < 2 * frames; i++) io[i] *= a->gain;
}
