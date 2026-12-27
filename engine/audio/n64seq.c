// n64seq.c — an N64 sequence player (see n64seq.h). Presentation only (audio): libm is used.
#include "n64seq.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "au_vadpcm.h"

// --- constants and helpers ----------------------------------------------------------------------------------

#define MAX_INST 256
#define MAX_SOUNDS_PER_INST 256
#define MAX_WAVES 1024
#define MAX_EVENTS 256
#define MAX_VSTATES 32
#define MAX_PVOICES 24
#define MAX_GHOSTS 24
#define MAX_OSCS 32            // SYAUDIO_OSC_STATES_NUM
#define USEC_PER_FRAME 16000   // AL_USEC_PER_FRAME
#define KILL_TIME 50000
#define EVTQ_END 0x7FFFFFFFFFFFLL
#define MAX_RATIO 1.99996F     // the resampler's limit (n_resample.c)
#define STEAL_DELAY 512        // a stolen voice's replacement starts this many samples later
#define FX_SCALE 16384.0F

enum { PH_NOTEON = 0, PH_DECAY = 1, PH_SUSTAIN = 2, PH_RELEASE = 3, PH_SUSTREL = 4 };   // the voice state's `phase` (AL_PHASE_*)
enum { ENV_ATTACK = 0, ENV_DECAY = 1, ENV_RELEASE = 3 };                                 // and its `envPhase`
enum { ST_STOPPED, ST_PLAYING, ST_STOPPING };

static u32 rd32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static u32 rd16(const u8 *p) { return (u32)p[0] << 8 | p[1]; }

static f32 cents_ratio(s32 cents) { return exp2f((f32)cents / 1200.0F); }   // alCents2Ratio

// n_eqpower: the equal-power table (pan and the dry / wet split), 32767 .. 0 over 128 entries
static const s16 kEqPower[128] = {
    32767, 32764, 32757, 32744, 32727, 32704, 32677, 32644, 32607, 32564, 32517, 32464, 32407, 32344, 32277, 32205, 32127, 32045, 31958, 31866, 31770,
    31668, 31561, 31450, 31334, 31213, 31087, 30957, 30822, 30682, 30537, 30388, 30234, 30075, 29912, 29744, 29572, 29395, 29214, 29028, 28838, 28643,
    28444, 28241, 28033, 27821, 27605, 27385, 27160, 26931, 26698, 26461, 26220, 25975, 25726, 25473, 25216, 24956, 24691, 24423, 24151, 23875, 23596,
    23313, 23026, 22736, 22442, 22145, 21845, 21541, 21234, 20924, 20610, 20294, 19974, 19651, 19325, 18997, 18665, 18331, 17993, 17653, 17310, 16965,
    16617, 16266, 15913, 15558, 15200, 14840, 14477, 14113, 13746, 13377, 13006, 12633, 12258, 11881, 11503, 11122, 10740, 10357, 9971,  9584,  9196,
    8806,  8415,  8023,  7630,  7235,  6839,  6442,  6044,  5646,  5246,  4845,  4444,  4042,  3640,  3237,  2833,  2429,  2025,  1620,  1216,  810,
    405,   0,
};

// --- the bank ----------------------------------------------------------------------------------------------

typedef struct Wave {
    s16 *pcm;
    u32 frames;
    u32 loop_start, loop_end, loop_count;
    bool loop;
} Wave;

typedef struct Sound {
    s32 atk, dec, rel;   // the envelope's times in microseconds
    u8 atk_vol, dec_vol;
    u8 vmin, vmax, kmin, kmax, kbase;
    s8 detune;
    u8 pan, vol;
    s32 wave;
} Sound;

typedef struct Inst {
    u8 vol, pan, prio;
    u8 trem[4], vib[4];   // type, rate, depth, delay
    s16 bend;
    u16 nsnd;
    u32 snd0;             // its sounds are Bank.snd[snd0 .. snd0 + nsnd)
} Inst;

struct N64Bank {
    u32 rate;
    u32 ninst;
    Inst *inst;           // [ninst]; has[i] says whether the slot holds an instrument
    u8 *has;
    Inst perc;
    bool has_perc;
    Wave *wave;
    u32 nwave;
    Sound *snd;
    u32 nsnd, csnd;
    N64BankInfo info;
};

static bool parse_inst(N64Bank *b, const u8 *c, u32 n, u32 off, u32 *wt_offs, u32 *nwt, Inst *out)
{
#define OK(o, len) ((u64)(o) + (len) <= n)
    if (!OK(off, 16)) return false;
    memset(out, 0, sizeof *out);
    out->vol = c[off], out->pan = c[off + 1], out->prio = c[off + 2];
    for (u32 k = 0; k < 4; k++) out->trem[k] = c[off + 4 + k], out->vib[k] = c[off + 8 + k];
    out->bend = (s16)rd16(c + off + 12);
    u32 cnt = rd16(c + off + 14);
    if (cnt > MAX_SOUNDS_PER_INST || !OK(off + 16, 4 * cnt)) return false;
    if (b->nsnd + cnt > b->csnd) {
        b->csnd = (b->nsnd + cnt) * 2;
        b->snd = realloc(b->snd, b->csnd * sizeof *b->snd);
        if (!b->snd) return false;
    }
    out->snd0 = b->nsnd;
    out->nsnd = (u16)cnt;
    for (u32 i = 0; i < cnt; i++) {
        u32 so = rd32(c + off + 16 + 4 * i);
        if (!OK(so, 16)) return false;
        u32 eo = rd32(c + so), ko = rd32(c + so + 4), wo = rd32(c + so + 8);
        if (!OK(eo, 14) || !OK(ko, 6) || !OK(wo, 20)) return false;
        Sound *s = &b->snd[b->nsnd++];
        s->atk = (s32)rd32(c + eo), s->dec = (s32)rd32(c + eo + 4), s->rel = (s32)rd32(c + eo + 8);
        s->atk_vol = c[eo + 12], s->dec_vol = c[eo + 13];
        s->vmin = c[ko], s->vmax = c[ko + 1], s->kmin = c[ko + 2], s->kmax = c[ko + 3], s->kbase = c[ko + 4], s->detune = (s8)c[ko + 5];
        s->pan = c[so + 12], s->vol = c[so + 13];
        s32 wi = -1;
        for (u32 w = 0; w < *nwt; w++)
            if (wt_offs[w] == wo) wi = (s32)w;
        if (wi < 0) {
            if (*nwt >= MAX_WAVES) return false;
            wt_offs[*nwt] = wo;
            wi = (s32)(*nwt)++;
        }
        s->wave = wi;
    }
    return true;
#undef OK
}

N64Bank *n64bank_new(const u8 *ctl, u32 ctl_size, const u8 *tbl, u32 tbl_size)
{
#define OK(o, len) ((u64)(o) + (len) <= ctl_size)
    if (!ctl || !tbl || !OK(0, 8) || rd16(ctl + 2) < 1) return NULL;
    u32 bank = rd32(ctl + 4);
    if (!OK(bank, 16)) return NULL;
    N64Bank *b = calloc(1, sizeof *b);
    if (!b) return NULL;
    b->rate = rd32(ctl + bank + 4);
    u32 ninst = rd16(ctl + bank);
    u32 perc = rd32(ctl + bank + 8);
    u32 *wt = calloc(MAX_WAVES, sizeof *wt), nwt = 0;
    bool ok = ninst <= MAX_INST && OK(bank + 12, 4 * ninst) && wt;
    if (ok) {
        b->ninst = ninst;
        b->inst = calloc(ninst ? ninst : 1, sizeof *b->inst);
        b->has = calloc(ninst ? ninst : 1, 1);
        ok = b->inst && b->has;
    }
    for (u32 i = 0; ok && i < ninst; i++) {
        u32 io = rd32(ctl + bank + 12 + 4 * i);
        if (!io) continue;
        ok = parse_inst(b, ctl, ctl_size, io, wt, &nwt, &b->inst[i]);
        b->has[i] = 1;
        b->info.ninst_used++;
    }
    if (ok && perc) {
        ok = parse_inst(b, ctl, ctl_size, perc, wt, &nwt, &b->perc);
        b->has_perc = ok;
    }
    // the waves: VADPCM decoded once
    if (ok) {
        b->wave = calloc(nwt ? nwt : 1, sizeof *b->wave);
        b->nwave = nwt;
        ok = b->wave != NULL;
    }
    for (u32 w = 0; ok && w < nwt; w++) {
        u32 wo = wt[w];
        u32 base = rd32(ctl + wo), len = rd32(ctl + wo + 4), type = ctl[wo + 8], loop = rd32(ctl + wo + 12), book = rd32(ctl + wo + 16);
        if (type != 0 || !book || !OK(book, 8) || (u64)base + len > tbl_size || len < AU_VADPCM_FRAME_BYTES) continue;   // (an empty wave: silent)
        AuVadpcmBook bk;
        if (!au_vadpcm_book_read(&bk, ctl + book, ctl_size - book)) continue;
        u32 frames = len / AU_VADPCM_FRAME_BYTES * AU_VADPCM_FRAME_SAMPLES;
        s16 *pcm = malloc(sizeof(s16) * (frames + 4));
        if (!pcm) {
            ok = false;
            break;
        }
        s16 hist[AU_VADPCM_MAX_ORDER] = { 0 };
        frames = au_vadpcm_decode(&bk, tbl + base, len, hist, pcm, frames);
        for (u32 k = 0; k < 4; k++) pcm[frames + k] = 0;
        Wave *wv = &b->wave[w];
        wv->pcm = pcm;
        wv->frames = frames;
        if (loop && OK(loop, 12)) {
            wv->loop_start = rd32(ctl + loop), wv->loop_end = rd32(ctl + loop + 4), wv->loop_count = rd32(ctl + loop + 8);
            wv->loop = wv->loop_end > wv->loop_start && wv->loop_end <= frames;
            b->info.nloops += wv->loop;
        }
    }
    free(wt);
    if (!ok) {
        n64bank_free(b);
        return NULL;
    }
    b->info.rate = b->rate;
    b->info.ninst = ninst;
    b->info.nsounds = b->nsnd;
    b->info.nwaves = b->nwave;
    b->info.percussion = b->has_perc;
    return b;
#undef OK
}

void n64bank_free(N64Bank *b)
{
    if (!b) return;
    for (u32 w = 0; w < b->nwave; w++) free(b->wave[w].pcm);
    free(b->wave);
    free(b->snd);
    free(b->inst);
    free(b->has);
    free(b);
}

N64BankInfo n64bank_info(const N64Bank *b) { return b->info; }

u32 n64sbk_count(const u8 *sbk, u32 size)
{
    if (!sbk || size < 4 || rd16(sbk) != 0x5331) return 0;
    u32 n = rd16(sbk + 2);
    return 4 + 8 * (u64)n <= size ? n : 0;
}

bool n64sbk_seq(const u8 *sbk, u32 size, u32 index, u32 *off, u32 *len)
{
    if (index >= n64sbk_count(sbk, size)) return false;
    u32 o = rd32(sbk + 4 + 8 * index), l = rd32(sbk + 8 + 8 * index);
    if ((u64)o + l > size || l < 0x44) return false;
    *off = o, *len = l;
    return true;
}

// --- the compressed sequence (n_csq) --------------------------------------------------------------------------

enum { E_NONE, E_MIDI, E_TEMPO, E_TRACK_END, E_SEQ_END, E_LOOPSTART, E_LOOPEND };

typedef struct SeqEvt {
    s32 type;
    bool jumped;   // a loop end that went back
    u8 status, b1, b2;
    u32 dur;
    u8 t[3];
} SeqEvt;

typedef struct CSeq {
    u8 *d;
    u32 len;
    u32 valid;
    u32 cur[16], bu_ptr[16], bu_len[16];
    u8 last_status[16];
    u32 evt_delta[16];
    u32 last_delta, last_ticks;
    bool delta_flag, bad;
    f32 qnpt;
} CSeq;

static u8 seq_byte_raw(CSeq *s, u32 *p)
{
    if (*p >= s->len) {
        s->bad = true;
        return 0;
    }
    return s->d[(*p)++];
}

// __getTrackByte: the track's next byte, following the backup references (0xFE a b L: L bytes from `backup` before)
static u8 seq_byte(CSeq *s, u32 t)
{
    if (s->bu_len[t]) {
        u8 b = s->bu_ptr[t] < s->len ? s->d[s->bu_ptr[t]] : (s->bad = true, 0);
        s->bu_ptr[t]++, s->bu_len[t]--;
        return b;
    }
    u8 b = seq_byte_raw(s, &s->cur[t]);
    if (b == 0xFE) {
        u8 next = seq_byte_raw(s, &s->cur[t]);
        if (next != 0xFE) {
            u8 hi = next, lo = seq_byte_raw(s, &s->cur[t]), l = seq_byte_raw(s, &s->cur[t]);
            u32 backup = ((u32)hi << 8) + lo;
            s->bu_ptr[t] = s->cur[t] - (backup + 4);
            s->bu_len[t] = l;
            if (s->bu_ptr[t] >= s->len) {
                s->bad = true;
                s->bu_len[t] = 0;
                return 0;
            }
            b = s->d[s->bu_ptr[t]];
            s->bu_ptr[t]++, s->bu_len[t]--;
        }
    }
    return b;
}

static u32 seq_varlen(CSeq *s, u32 t)
{
    u32 v = seq_byte(s, t);
    if (v & 0x80) {
        v &= 0x7F;
        u32 c;
        do {
            c = seq_byte(s, t);
            v = (v << 7) + (c & 0x7F);
        } while ((c & 0x80) && !s->bad);
    }
    return v;
}

static bool seq_init(CSeq *s, const u8 *src, u32 len)
{
    memset(s, 0, sizeof *s);
    if (len < 0x44) return false;
    s->d = malloc(len);
    if (!s->d) return false;
    memcpy(s->d, src, len);
    s->len = len;
    s->delta_flag = true;
    u32 division = rd32(s->d + 0x40);
    if (!division) return false;
    for (u32 i = 0; i < 16; i++) {
        u32 off = rd32(s->d + 4 * i);
        if (off) {
            if (off >= len) return false;
            s->valid |= 1u << i;
            s->cur[i] = off;
            s->evt_delta[i] = seq_varlen(s, i);
        }
    }
    s->qnpt = 1.0F / (f32)division;
    return s->valid != 0 && !s->bad;
}

// __n_alCSeqGetTrackEvent
static void seq_track_event(CSeq *s, u32 t, SeqEvt *e)
{
    memset(e, 0, sizeof *e);
    u8 status = seq_byte(s, t);
    if (status == 0xFF) {   // a meta event
        u8 type = seq_byte(s, t);
        if (type == 0x51) {   // tempo
            e->type = E_TEMPO;
            e->status = status;
            e->t[0] = seq_byte(s, t), e->t[1] = seq_byte(s, t), e->t[2] = seq_byte(s, t);
            s->last_status[t] = 0;
        } else if (type == 0x2F) {   // end of track
            s->valid ^= 1u << t;
            e->type = s->valid ? E_TRACK_END : E_SEQ_END;
        } else if (type == 0x2E) {   // loop start: two bytes ignored
            seq_byte(s, t), seq_byte(s, t);
            s->last_status[t] = 0;
            e->type = E_LOOPSTART;
        } else if (type == 0x2D) {   // loop end: count, current count, offset back from its end
            u32 p = s->cur[t];
            u8 loop_ct = seq_byte_raw(s, &p), cur_ct = p < s->len ? s->d[p] : (s->bad = true, 0);
            if (cur_ct == 0) {   // done looping: reset the counter, move past the event
                if (p < s->len) s->d[p] = loop_ct;
                s->cur[t] = p + 5;
            } else {
                if (cur_ct != 0xFF && p < s->len) s->d[p] = (u8)(cur_ct - 1);
                p++;
                u32 off = (u32)seq_byte_raw(s, &p) << 24;
                off += (u32)seq_byte_raw(s, &p) << 16;
                off += (u32)seq_byte_raw(s, &p) << 8;
                off += seq_byte_raw(s, &p);
                s->cur[t] = p - off;
                e->jumped = true;
                if (s->cur[t] >= s->len) {
                    s->bad = true;
                    s->cur[t] = 0;
                }
            }
            s->last_status[t] = 0;
            e->type = E_LOOPEND;
        } else {
            s->bad = true;   // (the lib faults on an unknown meta type)
            e->type = E_TRACK_END;
        }
        return;
    }
    e->type = E_MIDI;
    if (status & 0x80) {
        e->status = status;
        e->b1 = seq_byte(s, t);
        s->last_status[t] = status;
    } else {   // running status
        e->status = s->last_status[t];
        e->b1 = status;
    }
    u8 hi = e->status & 0xF0;
    if (hi != 0xC0 && hi != 0xD0) {
        e->b2 = seq_byte(s, t);
        if (hi == 0x90) e->dur = seq_varlen(s, t);
    }
}

static bool seq_next_delta(CSeq *s, s32 *delta)
{
    if (!s->valid) return false;
    u32 first = 0xFFFFFFFFu;
    for (u32 i = 0; i < 16; i++) {
        if (!((s->valid >> i) & 1)) continue;
        if (s->delta_flag) s->evt_delta[i] -= s->last_delta;
        if (s->evt_delta[i] < first) first = s->evt_delta[i];
    }
    s->delta_flag = false;
    *delta = (s32)first;
    return true;
}

static void seq_next_event(CSeq *s, SeqEvt *e)
{
    u32 first = 0xFFFFFFFFu, track = 0;
    for (u32 i = 0; i < 16; i++) {
        if (!((s->valid >> i) & 1)) continue;
        if (s->delta_flag) s->evt_delta[i] -= s->last_delta;
        if (s->evt_delta[i] < first) first = s->evt_delta[i], track = i;
    }
    if (first == 0xFFFFFFFFu) {   // (no valid track: the sequence is over)
        memset(e, 0, sizeof *e);
        e->type = E_SEQ_END;
        return;
    }
    seq_track_event(s, track, e);
    s->last_ticks += first;
    s->last_delta = first;
    if (e->type != E_TRACK_END) s->evt_delta[track] += seq_varlen(s, track);
    s->delta_flag = true;
}

// --- the synth: voices, envelopes, the effect unit ----------------------------------------------------------------

typedef struct PVoice {
    bool active;
    const Wave *w;
    f64 pos;
    f32 ratio;
    u32 loops_left;
    s32 volume, pan;       // em_volume (squared), em_pan
    f32 dry, wet;          // 0..1
    f32 cl, cr, lt, rt, lrate, rrate;   // current and target amplitude (32767 = 1), the per-sample factors
    s32 delta, seg_end;
    bool first, started;
    s32 start_delay;
    u8 prio;
    s32 vs;                // the sequence player's voice state, -1 none
    u32 gen;
} PVoice;

typedef struct Ghost {   // a stolen voice ramping out
    bool active;
    const Wave *w;
    f64 pos;
    f32 ratio;
    u32 loops_left;
    f32 cl, cr, rate;
    s32 left;
    f32 dry, wet;
} Ghost;

// SSB64's AL_FX_CUSTOM (dSYAudioCustomFXParams): 14 sections over a 19200-sample line
#define FX_SECTIONS 14
#define FX_LEN 19200
static const s32 kFxParams[2 + 8 * FX_SECTIONS] = {
    14, 19200,
    0, 640, 9830, -9830, 0, 0, 0, 0,
    960, 1280, 3276, -3276, 8191, 0, 0, 0,
    1920, 2560, 3276, -3276, 5631, 0, 0, 0,
    2560, 3520, 3276, -3276, 4351, 0, 0, 0,
    3200, 4800, 3276, -3276, 4351, 0, 0, 0,
    3840, 6400, 3276, -3276, 4095, 0, 0, 0,
    5760, 7680, 3276, -3276, 4095, 0, 0, 0,
    8000, 9600, 3276, -3276, 2559, 0, 0, 0,
    9600, 11200, 3276, -3276, 2559, 0, 0, 0,
    11200, 12800, 3276, -3276, 1535, 0, 0, 0,
    12800, 14400, 3276, -3276, 1535, 0, 0, 0,
    14400, 16000, 3276, -3276, 255, 0, 0, 0,
    16000, 17600, 3276, -3276, 255, 0, 0, 0,
    0, 9600, 5000, 0, 0, 0, 0, 20480,
};

typedef struct Fx {
    f32 *line;
    u32 w;
    f32 lp_prev[FX_SECTIONS];
    f32 lp_a[FX_SECTIONS], lp_g[FX_SECTIONS];
} Fx;

// --- the player ---------------------------------------------------------------------------------------------------

typedef struct Osc {
    bool used;
    u8 type, flags;
    s32 count, max;
    f32 a, b, c, d;   // per type
} Osc;

typedef struct VState {
    bool used;
    u32 serial;
    s32 pv;            // physical voice, -1 none
    u8 key, chan, vel;
    u8 phase, env_phase;
    const Sound *snd;
    f32 pitch;
    u8 env_gain;
    s64 env_end;
    u8 tremolo;
    f32 vibrato;
    s32 osc_trem, osc_vib;   // Osc slots, -1 none
} VState;

typedef struct ChanState {
    const Inst *inst;
    u8 pan, vol, vol2, prio, sustain;
    s16 bend;
    f32 pitch_bend;
    u8 fxmix, press, wet12, dry13;
} ChanState;

enum { EV_NONE, EV_SEQ_REF, EV_NOTE_OFF, EV_ENV, EV_NOTE_END, EV_TREM, EV_VIB, EV_STOP, EV_PRIO };

typedef struct Ev {
    s64 t;
    u32 order;
    u8 type;
    s32 a, b, c;
    u32 serial;
} Ev;

struct N64Seq {
    const N64Bank *bank;
    CSeq seq;
    // the player
    s32 state;
    u32 vol, master_vol;
    s64 cur_time;   // microseconds: the time of the event being handled
    s32 uspt;
    f32 speed;
    ChanState ch[N64SEQ_MAX_CHANNELS];
    VState vs[MAX_VSTATES];
    u32 max_vs;
    u32 serial;
    Osc osc[MAX_OSCS];
    Ev q[MAX_EVENTS];
    u32 nq, order;
    Ev nxt;          // the event waiting for its time
    bool have_nxt;
    // the synth
    PVoice pv[MAX_PVOICES];
    u32 max_pv;
    Ghost ghost[MAX_GHOSTS];
    Fx *fx;
    f32 gain;
    s64 now;          // output frames rendered
    s64 loop_start_us, loop_end_us;   // the sequence time of the first loop start seen and of the first loop end that went back (-1 none)
    bool ended;
    u32 refused, dropped;
};

// --- the event queue ---

static void q_post(N64Seq *s, u8 type, s32 a, s32 b, s32 c, u32 serial, s64 delta)
{
    if (s->nq >= MAX_EVENTS) {
        s->dropped++;
        return;
    }
    Ev e = { s->cur_time + delta, s->order++, type, a, b, c, serial };
    if (delta == EVTQ_END) e.t = s->nq ? s->q[s->nq - 1].t : s->cur_time;
    u32 i = s->nq;
    while (i > 0 && s->q[i - 1].t > e.t) i--;   // after the events at the same time
    memmove(&s->q[i + 1], &s->q[i], (s->nq - i) * sizeof *s->q);
    s->q[i] = e;
    s->nq++;
}

static bool q_pop(N64Seq *s, Ev *out)
{
    if (!s->nq) return false;
    *out = s->q[0];
    memmove(&s->q[0], &s->q[1], (s->nq - 1) * sizeof *s->q);
    s->nq--;
    return true;
}

// --- oscillators (syAudioInitOsc / syAudioUpdateOsc) ---

enum { TREM_SIN = 1, TREM_SQR, TREM_DSC, TREM_ASC, VIB_SIN = 128, VIB_SQR, VIB_DSC, VIB_ASC };

static f32 depth_cents(u8 depth)
{
    f32 x = 1.03099303F, cents = 1.0F;
    while (depth) {
        if (depth & 1) cents *= x;
        x *= x;
        depth >>= 1;
    }
    return cents;
}

// Returns the osc slot (-1: none left) and its first value; *delay the time before the first update (µs).
static s32 osc_init(N64Seq *s, u8 type, u8 rate, u8 depth, u8 delay, f32 *init, s64 *dt)
{
    s32 slot = -1;
    for (u32 i = 0; i < MAX_OSCS; i++)
        if (!s->osc[i].used) {
            slot = (s32)i;
            break;
        }
    if (slot < 0) {
        *dt = 0;
        return -1;
    }
    Osc *o = &s->osc[slot];
    memset(o, 0, sizeof *o);
    o->used = true;
    o->type = type;
    *dt = (s64)delay * 0x4000;
    switch (type) {
    case TREM_SIN: o->count = 0, o->max = 259 - rate, o->a = (f32)(depth >> 1), o->b = 127.0F - o->a, *init = o->b; break;
    case TREM_SQR: o->max = 256 - rate, o->count = o->max, o->flags = 0, o->a = (f32)(127 - depth), o->b = 127.0F, *init = 127.0F; break;
    case TREM_DSC: o->max = 256 - rate, o->count = 0, o->a = (f32)depth, o->b = 127.0F, *init = o->b; break;
    case TREM_ASC: o->max = 256 - rate, o->count = 0, o->a = (f32)depth, o->b = 127.0F - depth, *init = o->b; break;
    case VIB_SIN: o->a = depth_cents(depth), o->count = 0, o->max = 259 - rate, *init = 1.0F; break;
    case VIB_SQR: {
        o->max = 256 - rate, o->count = o->max, o->flags = 0;
        f32 c = depth_cents(depth);
        o->a = cents_ratio(-(s32)c), o->b = cents_ratio((s32)c);
        *init = o->b;
    } break;
    case VIB_DSC: {
        o->max = 256 - rate, o->count = o->max;
        f32 c = (f32)(s32)depth_cents(depth);
        o->a = c, o->b = 2 * c;
        *init = cents_ratio((s32)o->a);
    } break;
    case VIB_ASC: {
        o->max = 256 - rate, o->count = o->max;
        f32 c = (f32)(s32)depth_cents(depth);
        o->a = -c, o->b = 2 * c;
        *init = cents_ratio((s32)o->a);
    } break;
    default: o->used = false; *dt = 0; return -1;
    }
    if (o->max <= 0) o->max = 1;
    return slot;
}

static s64 osc_update(Osc *o, f32 *val)
{
    s64 dt = USEC_PER_FRAME;
    switch (o->type) {
    case TREM_SIN:
        if (++o->count >= o->max) o->count = 0;
        *val = o->b + sinf((f32)o->count / (f32)o->max * 6.2831853F) * o->a;
        break;
    case TREM_SQR:
        if (o->flags == 0) *val = o->a, o->flags = 1;
        else *val = o->b, o->flags = 0;
        dt *= o->max;
        break;
    case TREM_DSC:
        if (++o->count > o->max) o->count = 0;
        *val = o->b - (f32)o->count / (f32)o->max * o->a;
        break;
    case TREM_ASC:
        if (++o->count > o->max) o->count = 0;
        *val = o->b + (f32)o->count / (f32)o->max * o->a;
        break;
    case VIB_SIN:
        if (++o->count >= o->max) o->count = 0;
        *val = cents_ratio((s32)(sinf((f32)o->count / (f32)o->max * 6.2831853F) * o->a));
        break;
    case VIB_SQR:
        if (o->flags == 0) *val = o->a, o->flags = 1;
        else *val = o->b, o->flags = 0;
        dt *= o->max;
        break;
    case VIB_DSC:
        if (++o->count > o->max) o->count = 0;
        *val = cents_ratio((s32)(o->a - (f32)o->count / (f32)o->max * o->b));
        break;
    case VIB_ASC:
        if (++o->count > o->max) o->count = 0;
        *val = cents_ratio((s32)(o->a + (f32)o->count / (f32)o->max * o->b));
        break;
    default: *val = 1.0F; break;
    }
    return dt;
}

// --- the synth's voice parameters (n_alSyn* -> the envmixer's updates, applied at once at the event's time) ---

struct N64Seq;
static s64 us_to_samples(s64 us) { return (s64)((f64)us * N64SEQ_RATE / 1000000.0 + 0.5); }
static s32 time_samples(s64 us) { return (s32)(us_to_samples(us) & ~0xF); }   // _n_timeToSamples
// when an event falls, in output frames: the sequence's time, divided by the tempo multiplier (D_8003D318: the handler's return value is)
static s64 ev_sample(const N64Seq *s, s64 us) { return (s64)((f64)us * N64SEQ_RATE / 1000000.0 / (f64)s->speed + 0.5); }

// _getRate: the per-sample factor that takes `vol` to `tgt` in `count` samples (0 count: at once)
static f32 ramp_rate(f32 vol, f32 tgt, s32 count)
{
    if (count <= 0) return tgt >= vol ? 1e9F : 0.0F;
    if (tgt < 1.0F) tgt = 1.0F;
    if (vol <= 0.0F) vol = 1.0F;
    return powf(tgt / vol, 1.0F / (f32)count);
}

static void pv_recompute(PVoice *v)
{
    v->lt = (f32)((v->volume * kEqPower[v->pan]) >> 15);
    v->rt = (f32)((v->volume * kEqPower[127 - v->pan]) >> 15);
    v->lrate = ramp_rate(v->cl, v->lt, v->seg_end);
    v->rrate = ramp_rate(v->cr, v->rt, v->seg_end);
    v->first = false;
}

// before an update: the segment's progress (the lib pulls the sub-frame up to the update)
static void pv_pre_update(PVoice *v)
{
    if (v->first) pv_recompute(v);
    if (v->delta >= v->seg_end) {   // the target is reached
        v->lt = (f32)((v->volume * kEqPower[v->pan]) >> 15);
        v->rt = (f32)((v->volume * kEqPower[127 - v->pan]) >> 15);
        v->delta = v->seg_end;
        v->cl = v->lt, v->cr = v->rt;
    }
    if (v->cl < 1.0F) v->cl = 1.0F;
    if (v->cr < 1.0F) v->cr = 1.0F;
}

static PVoice *vs_pv(N64Seq *s, const VState *vs) { return vs->pv >= 0 ? &s->pv[vs->pv] : NULL; }

static void syn_set_vol(N64Seq *s, VState *vs, s32 vol, s64 us)
{
    PVoice *v = vs_pv(s, vs);
    if (!v || !v->active) return;
    pv_pre_update(v);
    v->delta = 0;
    v->volume = (s32)(((s32)(s16)vol * (s32)(s16)vol) >> 15);
    v->seg_end = time_samples(us);
    v->first = true;
}

static void syn_set_pan(N64Seq *s, VState *vs, u8 pan)
{
    PVoice *v = vs_pv(s, vs);
    if (!v || !v->active) return;
    pv_pre_update(v);
    v->pan = pan & 0x7F;
    v->first = true;
}

static void syn_set_pitch(N64Seq *s, VState *vs, f32 pitch)
{
    PVoice *v = vs_pv(s, vs);
    if (v && v->active) v->ratio = pitch > MAX_RATIO ? MAX_RATIO : pitch;
}

static void syn_set_fx(N64Seq *s, VState *vs, u8 fx)
{
    PVoice *v = vs_pv(s, vs);
    if (!v || !v->active) return;
    pv_pre_update(v);
    v->dry = kEqPower[fx & 0x7F] / 32768.0F, v->wet = kEqPower[127 - (fx & 0x7F)] / 32768.0F;
    v->first = true;
}

static void syn_set_fx_alt(N64Seq *s, VState *vs, u8 wet, u8 dry)
{
    PVoice *v = vs_pv(s, vs);
    if (!v || !v->active) return;
    pv_pre_update(v);
    v->dry = kEqPower[(128 - dry) & 0x7F] / 32768.0F, v->wet = kEqPower[127 - (wet & 0x7F)] / 32768.0F;
    v->first = true;
}

static void syn_stop(N64Seq *s, VState *vs)
{
    PVoice *v = vs_pv(s, vs);
    if (v) v->active = false, v->vs = -1;
    vs->pv = -1;
}

// n_alSynAllocVoice: a free physical voice, else the lowest priority at or below this one's (the last found) is stolen
static s32 syn_alloc(N64Seq *s, u8 prio, s32 vs_idx)
{
    s32 pick = -1;
    for (u32 i = 0; i < s->max_pv; i++)
        if (!s->pv[i].active) {
            pick = (s32)i;
            break;
        }
    bool stolen = false;
    if (pick < 0) {
        u8 best = prio;
        for (u32 i = 0; i < s->max_pv; i++) {
            PVoice *v = &s->pv[i];
            if (v->prio <= best && v->start_delay == 0) pick = (s32)i, best = v->prio, stolen = true;
        }
        if (pick < 0) return -1;
    }
    PVoice *v = &s->pv[pick];
    if (stolen) {   // ramp the old voice out as a ghost, the new one starts later
        for (u32 g = 0; g < MAX_GHOSTS; g++) {
            if (s->ghost[g].active) continue;
            Ghost *gh = &s->ghost[g];
            gh->active = true, gh->w = v->w, gh->pos = v->pos, gh->ratio = v->ratio, gh->loops_left = v->loops_left;
            gh->cl = v->cl, gh->cr = v->cr, gh->dry = v->dry, gh->wet = v->wet;
            gh->left = STEAL_DELAY - 64;
            gh->rate = powf(1.0F / (gh->cl > gh->cr ? gh->cl : gh->cr > 1.0F ? gh->cr : 1.0F), 1.0F / (f32)gh->left);
            break;
        }
        if (v->vs >= 0) s->vs[v->vs].pv = -1;
    }
    memset(v, 0, sizeof *v);
    v->active = true;
    v->prio = prio;
    v->vs = vs_idx;
    v->start_delay = stolen ? STEAL_DELAY : 0;
    v->cl = v->cr = 1.0F;
    return pick;
}

static void syn_start(N64Seq *s, VState *vs, const Wave *w, f32 pitch, s32 vol, u8 pan, u8 fxmix, u8 wet12, u8 dry13, s64 attack_us)
{
    PVoice *v = vs_pv(s, vs);
    if (!v || !v->active) return;
    v->w = w;
    v->pos = 0.0;
    v->loops_left = w ? w->loop_count : 0;
    v->ratio = pitch > MAX_RATIO ? MAX_RATIO : pitch;
    v->seg_end = time_samples(attack_us);
    v->volume = (s32)(((s32)(s16)vol * (s32)(s16)vol) >> 15);
    v->pan = pan & 0x7F;
    if (wet12 != 0 || dry13 != 0x5F) {
        v->wet = kEqPower[127 - (wet12 & 0x7F)] / 32768.0F;
        v->dry = kEqPower[(127 - dry13) & 0x7F] / 32768.0F;
    } else {
        v->dry = kEqPower[fxmix & 0x7F] / 32768.0F;
        v->wet = kEqPower[127 - (fxmix & 0x7F)] / 32768.0F;
    }
    v->delta = 0;
    if (v->seg_end > 0) {
        v->cl = v->cr = 1.0F;
    } else {   // no attack: the volume at once
        v->cl = (f32)((v->volume * kEqPower[v->pan]) >> 15);
        v->cr = (f32)((v->volume * kEqPower[127 - v->pan]) >> 15);
    }
    v->first = true;
    v->started = true;
}

// --- the sequence player (n_csplayer / n_seqplayer) ---

static u8 cs_chl_vol(const N64Seq *s, u8 ch) { return (u8)(((u32)s->ch[ch].vol * s->ch[ch].vol2) / 127); }
static s32 cs_vol(const N64Seq *s) { return (s32)(s16)((s->vol * s->master_vol) >> 7); }

static s32 vs_vol(const N64Seq *s, const VState *vs)   // __n_vsVol
{
    u32 t1 = ((u32)vs->tremolo * vs->vel * vs->env_gain) >> 6;
    u32 t2 = ((u32)vs->snd->vol * (u32)cs_vol(s) * cs_chl_vol(s, vs->chan)) >> 14;
    t1 *= t2;
    t1 >>= 15;
    return (s16)t1;
}

static u8 vs_pan(const N64Seq *s, const VState *vs)   // __n_vsPan
{
    s32 t = (s32)s->ch[vs->chan].pan - 64 + vs->snd->pan;
    return (u8)(t < 0 ? 0 : t > 127 ? 127 : t);
}

static s64 vs_delta(const VState *vs, s64 now)   // __n_vsDelta
{
    s64 d = vs->env_end - now;
    return d >= 0 ? d : 1000;
}

static s32 vs_index(const N64Seq *s, const VState *vs) { return (s32)(vs - s->vs); }

static VState *vs_lookup(N64Seq *s, u8 key, u8 chan)   // __n_lookupVoice
{
    for (u32 i = 0; i < s->max_vs; i++) {
        VState *v = &s->vs[i];
        if (v->used && v->key == key && v->chan == chan && v->phase != PH_RELEASE && v->phase != PH_SUSTREL) return v;
    }
    return NULL;
}

static const Sound *lookup_sound(const N64Seq *s, u8 key, u8 vel, u8 chan)   // __n_lookupSoundQuick
{
    const Inst *inst = s->ch[chan].inst;
    if (!inst) return NULL;
    s32 l = 1, r = inst->nsnd;
    while (r >= l) {
        s32 i = (l + r) / 2;
        const Sound *k = &s->bank->snd[inst->snd0 + (u32)(i - 1)];
        if (key >= k->kmin && key <= k->kmax && vel >= k->vmin && vel <= k->vmax) return k;
        if (key < k->kmin || (vel < k->vmin && key <= k->kmax)) r = i - 1;
        else l = i + 1;
    }
    return NULL;
}

static void vs_free(N64Seq *s, VState *vs)
{
    if (vs->osc_trem >= 0) s->osc[vs->osc_trem].used = false;
    if (vs->osc_vib >= 0) s->osc[vs->osc_vib].used = false;
    vs->used = false;
    vs->serial = 0;
}

// __n_seqpStopOsc: the voice's pending oscillator events go
static void stop_osc(N64Seq *s, VState *vs)
{
    s32 idx = vs_index(s, vs);
    u32 j = 0;
    for (u32 i = 0; i < s->nq; i++) {
        const Ev *e = &s->q[i];
        if ((e->type == EV_TREM || e->type == EV_VIB) && e->a == idx && e->serial == vs->serial) continue;
        s->q[j++] = s->q[i];
    }
    s->nq = j;
}

// __n_seqpReleaseVoice
static void release_voice(N64Seq *s, VState *vs, s64 delta)
{
    s32 idx = vs_index(s, vs);
    if (vs->env_phase == ENV_ATTACK) {   // the pending envelope events of the voice go
        u32 j = 0;
        for (u32 i = 0; i < s->nq; i++) {
            const Ev *e = &s->q[i];
            if (e->type == EV_ENV && e->a == idx && e->serial == vs->serial) continue;
            s->q[j++] = s->q[i];
        }
        s->nq = j;
    }
    vs->vel = 0;
    vs->env_phase = ENV_RELEASE;
    vs->env_gain = 0;
    vs->env_end = s->cur_time + delta;
    PVoice *v = vs_pv(s, vs);
    if (v) v->prio = 0;   // a candidate for stealing
    syn_set_vol(s, vs, 0, delta);
    q_post(s, EV_NOTE_END, idx, 0, 0, vs->serial, delta);
}

static void post_next_seq_event(N64Seq *s)
{
    if (s->state != ST_PLAYING) return;
    s32 ticks;
    if (!seq_next_delta(&s->seq, &ticks)) return;
    q_post(s, EV_SEQ_REF, 0, 0, 0, 0, (s64)ticks * s->uspt);
}

static void set_inst(N64Seq *s, const Inst *inst, u32 chan, bool full)
{
    ChanState *c = &s->ch[chan];
    c->inst = inst;
    if (full) c->pan = inst->pan, c->vol = 127;
    c->prio = inst->prio;
    c->bend = inst->bend;
    c->vol2 = inst->vol;
}

static void reset_chan(ChanState *c)
{
    c->fxmix = 0, c->pan = 64, c->vol = 127, c->prio = 5, c->sustain = 0, c->bend = 200, c->pitch_bend = 1.0F;
    c->wet12 = 0, c->dry13 = 95;
}

static void init_from_bank(N64Seq *s)
{
    const N64Bank *b = s->bank;
    const Inst *first = NULL;
    for (u32 i = 0; i < b->ninst && !first; i++)
        if (b->has[i]) first = &b->inst[i];
    for (u32 c = 0; c < N64SEQ_MAX_CHANNELS; c++) {
        reset_chan(&s->ch[c]);
        if (first) set_inst(s, first, c, true);
    }
    if (b->has_perc) set_inst(s, &b->perc, 9, true);
}

static void handle_midi(N64Seq *s, const SeqEvt *e)
{
    u8 status = e->status & 0xF0, chan = e->status & 0x0F, key = e->b1, vel = e->b2;
    switch (status) {
    case 0x90:
        if (vel != 0) {
            if (s->state != ST_PLAYING) break;
            const Sound *snd = lookup_sound(s, key, vel, chan);
            if (!snd) break;
            u8 prio = s->ch[chan].prio;
            // __n_mapVoice
            s32 vi = -1;
            for (u32 i = 0; i < s->max_vs; i++)
                if (!s->vs[i].used) {
                    vi = (s32)i;
                    break;
                }
            if (vi < 0) {
                s->refused++;
                break;
            }
            VState *vs = &s->vs[vi];
            memset(vs, 0, sizeof *vs);
            vs->used = true;
            vs->serial = ++s->serial;
            vs->chan = chan, vs->key = key, vs->vel = vel;
            vs->pv = syn_alloc(s, prio, vi);
            if (vs->pv < 0) s->refused++;
            vs->snd = snd;
            vs->env_phase = ENV_ATTACK;
            vs->phase = s->ch[chan].sustain > 63 ? PH_SUSTAIN : PH_NOTEON;
            s32 cents = ((s32)key - snd->kbase) * 100 + snd->detune;
            vs->pitch = cents_ratio(cents);
            vs->env_gain = snd->atk_vol;
            vs->env_end = s->cur_time + snd->atk;
            vs->osc_trem = vs->osc_vib = -1;
            const Inst *inst = s->ch[chan].inst;
            f32 osc_val = 127.0F;
            s64 dt = 0;
            if (inst->trem[0]) {
                vs->osc_trem = osc_init(s, inst->trem[0], inst->trem[1], inst->trem[2], inst->trem[3], &osc_val, &dt);
                if (vs->osc_trem >= 0 && dt) q_post(s, EV_TREM, vi, vs->osc_trem, 0, vs->serial, dt);
                else if (vs->osc_trem >= 0) s->osc[vs->osc_trem].used = false, vs->osc_trem = -1;   // (no delay: not run)
            }
            vs->tremolo = (u8)osc_val;
            osc_val = 1.0F;
            if (inst->vib[0]) {
                vs->osc_vib = osc_init(s, inst->vib[0], inst->vib[1], inst->vib[2], inst->vib[3], &osc_val, &dt);
                if (vs->osc_vib >= 0 && dt) q_post(s, EV_VIB, vi, vs->osc_vib, chan, vs->serial, dt);
                else if (vs->osc_vib >= 0) s->osc[vs->osc_vib].used = false, vs->osc_vib = -1;
            }
            vs->vibrato = osc_val;
            f32 pitch = vs->pitch * s->ch[chan].pitch_bend * vs->vibrato;
            u8 fxmix = s->ch[chan].fxmix;
            s32 vol = vs_vol(s, vs);
            u8 pan = vs_pan(s, vs);
            if (vs->pv >= 0) {
                const Wave *w = snd->wave >= 0 && (u32)snd->wave < s->bank->nwave ? &s->bank->wave[snd->wave] : NULL;
                syn_start(s, vs, w && w->pcm ? w : NULL, pitch, vol, pan, fxmix, s->ch[chan].wet12, s->ch[chan].dry13, snd->atk);
            }
            q_post(s, EV_ENV, vi, snd->dec_vol, snd->dec, vs->serial, snd->atk);
            if (e->dur) q_post(s, EV_NOTE_OFF, chan, key, 0, 0, (s64)s->uspt * e->dur);
            break;
        }
        /* fall through: a note on with no velocity is a note off */
    case 0x80: {
        VState *vs = vs_lookup(s, key, chan);
        if (!vs) break;
        if (vs->phase == PH_SUSTAIN) vs->phase = PH_SUSTREL;
        else {
            vs->phase = PH_RELEASE;
            release_voice(s, vs, vs->snd->rel);
        }
    } break;
    case 0xA0: {   // polyphonic pressure: the voice's velocity
        VState *vs = vs_lookup(s, key, chan);
        if (!vs) break;
        vs->vel = vel;
        syn_set_vol(s, vs, vs_vol(s, vs), vs_delta(vs, s->cur_time));
    } break;
    case 0xD0: s->ch[chan].press = key; break;   // channel pressure: SSB64 scales the vibrato by it
    case 0xB0:
        switch (key) {
        case 10:   // pan
            s->ch[chan].pan = vel;
            for (u32 i = 0; i < s->max_vs; i++)
                if (s->vs[i].used && s->vs[i].chan == chan) syn_set_pan(s, &s->vs[i], vs_pan(s, &s->vs[i]));
            break;
        case 7:   // volume
            s->ch[chan].vol = vel;
            for (u32 i = 0; i < s->max_vs; i++) {
                VState *vs = &s->vs[i];
                if (vs->used && vs->chan == chan && vs->env_phase != ENV_RELEASE) syn_set_vol(s, vs, vs_vol(s, vs), vs_delta(vs, s->cur_time));
            }
            break;
        case 16: s->ch[chan].prio = vel; break;
        case 64:   // sustain
            s->ch[chan].sustain = vel;
            for (u32 i = 0; i < s->max_vs; i++) {
                VState *vs = &s->vs[i];
                if (!vs->used || vs->chan != chan || vs->phase == PH_RELEASE) continue;
                if (vel > 63) {
                    if (vs->phase == PH_NOTEON) vs->phase = PH_SUSTAIN;
                } else if (vs->phase == PH_SUSTAIN) {
                    vs->phase = PH_NOTEON;
                } else if (vs->phase == PH_SUSTREL) {
                    vs->phase = PH_RELEASE;
                    release_voice(s, vs, vs->snd->rel);
                }
            }
            break;
        case 91:   // effect send
            s->ch[chan].fxmix = vel;
            for (u32 i = 0; i < s->max_vs; i++)
                if (s->vs[i].used && s->vs[i].chan == chan) syn_set_fx(s, &s->vs[i], vel);
            break;
        case 20: s->ch[chan].bend = vel >= 0x79 ? 0x4B0 : (s16)(vel * 10); break;   // the bend range
        case 21: s->master_vol = vel; break;
        case 22:
            s->ch[chan].wet12 = vel;
            for (u32 i = 0; i < s->max_vs; i++)
                if (s->vs[i].used && s->vs[i].chan == chan) syn_set_fx_alt(s, &s->vs[i], vel, s->ch[chan].dry13);
            break;
        case 23:
            s->ch[chan].dry13 = vel;
            for (u32 i = 0; i < s->max_vs; i++)
                if (s->vs[i].used && s->vs[i].chan == chan) syn_set_fx_alt(s, &s->vs[i], s->ch[chan].wet12, vel);
            break;
        case 25: s->ch[chan].prio = vel; break;
        default: break;   // (24 selects another bank: there is only one)
        }
        break;
    case 0xC0:   // program change
        if (key < s->bank->ninst && s->bank->has[key]) set_inst(s, &s->bank->inst[key], chan, false);
        break;
    case 0xE0: {   // pitch bend
        s32 bend = (((s32)vel << 7) + key) - 8192;
        s32 cents = (s->ch[chan].bend * bend) / 8192;
        f32 ratio = cents_ratio(cents);
        s->ch[chan].pitch_bend = ratio;
        for (u32 i = 0; i < s->max_vs; i++) {
            VState *vs = &s->vs[i];
            if (vs->used && vs->chan == chan) syn_set_pitch(s, vs, (((f32)s->ch[chan].press * (vs->vibrato - 1.0F)) / 127.0F + 1.0F) * (vs->pitch * ratio));
        }
    } break;
    default: break;
    }
}

static void handle_tempo(N64Seq *s, const SeqEvt *e)
{
    s32 old = s->uspt;
    s32 tempo = (e->t[0] << 16) | (e->t[1] << 8) | e->t[2];
    s->uspt = (s32)((f32)tempo * s->seq.qnpt);
    // the pending note-offs keep their length in ticks
    for (u32 i = 0; i < s->nq; i++) {
        Ev *q = &s->q[i];
        if (q->type != EV_NOTE_OFF || !old) continue;
        s64 rem = q->t - s->cur_time;
        q->t = s->cur_time + (rem / old) * s->uspt;
    }
    // (the list stays ordered: re-sort, stable)
    for (u32 i = 1; i < s->nq; i++) {
        Ev x = s->q[i];
        u32 j = i;
        while (j > 0 && s->q[j - 1].t > x.t) s->q[j] = s->q[j - 1], j--;
        s->q[j] = x;
    }
}

static void handle_next_seq_event(N64Seq *s)
{
    SeqEvt e;
    seq_next_event(&s->seq, &e);
    if (s->seq.bad) {   // a broken sequence ends
        s->state = ST_STOPPING;
        q_post(s, EV_STOP, 0, 0, 0, 0, EVTQ_END);
        s->seq.valid = 0;
        return;
    }
    switch (e.type) {
    case E_MIDI:
        handle_midi(s, &e);
        post_next_seq_event(s);
        break;
    case E_TEMPO:
        handle_tempo(s, &e);
        post_next_seq_event(s);
        break;
    case E_SEQ_END:
        s->state = ST_STOPPING;
        q_post(s, EV_STOP, 0, 0, 0, 0, EVTQ_END);
        break;
    case E_LOOPSTART:
        if (s->loop_start_us < 0) s->loop_start_us = s->cur_time;
        post_next_seq_event(s);
        break;
    case E_LOOPEND:
        if (e.jumped && s->loop_end_us < 0) s->loop_end_us = s->cur_time;
        post_next_seq_event(s);
        break;
    case E_TRACK_END: post_next_seq_event(s); break;
    default: break;
    }
}

static void note_end(N64Seq *s, VState *vs)
{
    syn_stop(s, vs);
    if (vs->osc_trem >= 0 || vs->osc_vib >= 0) stop_osc(s, vs);
    vs_free(s, vs);
}

// the voice handler: runs the event now due and every event that follows at the same time
static void run_handler(N64Seq *s)
{
    u32 guard = 0;
    do {
        Ev ev = s->nxt;
        VState *vs = ev.a >= 0 && (u32)ev.a < MAX_VSTATES ? &s->vs[ev.a] : NULL;
        bool live = vs && vs->used && vs->serial == ev.serial;
        switch (ev.type) {
        case EV_SEQ_REF: handle_next_seq_event(s); break;
        case EV_NOTE_OFF: {
            SeqEvt e = { .type = E_MIDI, .status = (u8)(0x80 | ev.a), .b1 = (u8)ev.b };
            handle_midi(s, &e);
        } break;
        case EV_NOTE_END:
            if (live) note_end(s, vs);
            break;
        case EV_ENV:
            if (!live) break;
            if (vs->env_phase == ENV_ATTACK) vs->env_phase = ENV_DECAY;
            vs->env_end = s->cur_time + ev.c;
            vs->env_gain = (u8)ev.b;
            syn_set_vol(s, vs, vs_vol(s, vs), ev.c);
            break;
        case EV_TREM:
            if (!live || vs->osc_trem < 0) break;
            {
                f32 val;
                s64 dt = osc_update(&s->osc[vs->osc_trem], &val);
                vs->tremolo = (u8)val;
                syn_set_vol(s, vs, vs_vol(s, vs), vs_delta(vs, s->cur_time));
                q_post(s, EV_TREM, ev.a, ev.b, 0, vs->serial, dt);
            }
            break;
        case EV_VIB:
            if (!live || vs->osc_vib < 0) break;
            {
                f32 val;
                s64 dt = osc_update(&s->osc[vs->osc_vib], &val);
                vs->vibrato = val;
                syn_set_pitch(s, vs, vs->pitch * (((vs->vibrato - 1.0F) * (f32)s->ch[ev.c].press) / 127.0F + 1.0F) * s->ch[ev.c].pitch_bend);
                q_post(s, EV_VIB, ev.a, ev.b, ev.c, vs->serial, dt);
            }
            break;
        case EV_STOP:
            if (s->state == ST_STOPPING) {
                for (u32 i = 0; i < s->max_vs; i++)
                    if (s->vs[i].used) note_end(s, &s->vs[i]);
                for (u32 c = 0; c < N64SEQ_MAX_CHANNELS; c++) s->ch[c].press = 0;
                s->state = ST_STOPPED;
            }
            break;
        default: break;
        }
        if (!q_pop(s, &s->nxt)) {
            s->have_nxt = false;
            return;
        }
        s64 d = s->nxt.t - s->cur_time;
        s->cur_time = s->nxt.t;
        s->have_nxt = true;
        if (d != 0) return;
    } while (++guard < 100000);
    s->state = ST_STOPPED;   // (a sequence that never lets time pass: give up)
}

// --- mixing -------------------------------------------------------------------------------------------------------

// the wave's sample k, a loop's end wrapping to its start (and the lead-in clamped)
static inline f32 wave_at(const Wave *w, s32 k)
{
    if (k < 0) k = 0;
    if (w->loop && (u32)k >= w->loop_end) k = (s32)(w->loop_start + ((u32)k - w->loop_end));
    return (u32)k < w->frames ? (f32)w->pcm[k] : 0.0F;
}

// 4-point cubic (Catmull-Rom): near the response of the RSP's 4-tap polyphase resampler, and brighter than linear
static f32 wave_sample(const Wave *w, f64 pos)
{
    s32 i = (s32)pos;
    f32 t = (f32)(pos - (f64)i);
    if ((u32)i >= w->frames) return 0.0F;
    f32 p0 = wave_at(w, i - 1), p1 = (f32)w->pcm[i], p2 = wave_at(w, i + 1), p3 = wave_at(w, i + 2);
    return p1 + 0.5F * t * (p2 - p0 + t * (2.0F * p0 - 5.0F * p1 + 4.0F * p2 - p3 + t * (3.0F * (p1 - p2) + p3 - p0)));
}

static void wave_advance(const Wave *w, f64 *pos, f32 ratio, u32 *loops_left)
{
    *pos += ratio;
    if (w->loop && *loops_left != 0 && *pos >= w->loop_end) {
        *pos -= (f64)(w->loop_end - w->loop_start);
        if (*loops_left != 0xFFFFFFFFu) (*loops_left)--;
    }
}

static f32 fx_process(Fx *fx, f32 in)
{
    f32 *L = fx->line;
    u32 w = fx->w;
    L[w] = in;
    f32 out = 0.0F;
    for (u32 i = 0; i < FX_SECTIONS; i++) {
        const s32 *p = &kFxParams[2 + 8 * i];
        u32 in_idx = (w + FX_LEN - (u32)p[0]) % FX_LEN, out_idx = (w + FX_LEN - (u32)p[1]) % FX_LEN;
        f32 b1 = L[in_idx], b2 = L[out_idx];
        f32 ff = (f32)p[3] / 32768.0F, fb = (f32)p[2] / 32768.0F, gain = (f32)p[4] / 32768.0F;
        if (p[3]) b2 += ff * b1;
        if (p[2]) {
            b1 += fb * b2;
            L[in_idx] = b1;
        }
        if (p[7]) {
            fx->lp_prev[i] = fx->lp_g[i] * b2 + fx->lp_a[i] * fx->lp_prev[i];
            b2 = fx->lp_prev[i];
        }
        L[out_idx] = b2;
        if (p[4]) out += gain * b2;
    }
    fx->w = (w + 1) % FX_LEN;
    return out;
}

// n frames of the voices into out (stereo s16), the effect unit over their wet sends
static void mix(N64Seq *s, s16 *out, u32 n)
{
    for (u32 k = 0; k < n; k++) {
        f32 dl = 0.0F, dr = 0.0F, wl = 0.0F, wr = 0.0F;
        for (u32 i = 0; i < s->max_pv; i++) {
            PVoice *v = &s->pv[i];
            if (!v->active || !v->started) continue;
            if (v->start_delay > 0) {
                v->start_delay--;
                continue;
            }
            if (v->first) pv_recompute(v);
            f32 smp = v->w ? wave_sample(v->w, v->pos) : 0.0F;
            if (v->w) wave_advance(v->w, &v->pos, v->ratio, &v->loops_left);
            f32 l = smp * (v->cl / 32768.0F) * (1.0F / 32768.0F), r = smp * (v->cr / 32768.0F) * (1.0F / 32768.0F);
            dl += l * v->dry, dr += r * v->dry;
            wl += l * v->wet, wr += r * v->wet;
            // the envelope's ramp, clamped at its target
            if (v->lrate != 1.0F) {
                v->cl *= v->lrate;
                if ((v->lrate > 1.0F && v->cl > v->lt) || (v->lrate < 1.0F && (v->cl < v->lt || (v->lt < 1.0F && v->cl <= 1.0F)))) v->cl = v->lt, v->lrate = 1.0F;
            }
            if (v->rrate != 1.0F) {
                v->cr *= v->rrate;
                if ((v->rrate > 1.0F && v->cr > v->rt) || (v->rrate < 1.0F && (v->cr < v->rt || (v->rt < 1.0F && v->cr <= 1.0F)))) v->cr = v->rt, v->rrate = 1.0F;
            }
            if (v->delta < v->seg_end) v->delta++;
        }
        for (u32 g = 0; g < MAX_GHOSTS; g++) {
            Ghost *gh = &s->ghost[g];
            if (!gh->active) continue;
            f32 smp = gh->w ? wave_sample(gh->w, gh->pos) : 0.0F;
            if (gh->w) wave_advance(gh->w, &gh->pos, gh->ratio, &gh->loops_left);
            f32 l = smp * (gh->cl / 32768.0F) * (1.0F / 32768.0F), r = smp * (gh->cr / 32768.0F) * (1.0F / 32768.0F);
            dl += l * gh->dry, dr += r * gh->dry, wl += l * gh->wet, wr += r * gh->wet;
            gh->cl *= gh->rate, gh->cr *= gh->rate;
            if (--gh->left <= 0) gh->active = false;
        }
        f32 fo = 0.0F;
        if (s->fx) fo = fx_process(s->fx, 0.70709F * (wl + wr));
        f32 ol = (dl + fo) * s->gain * 32768.0F, or_ = (dr + fo) * s->gain * 32768.0F;
        out[2 * k] = (s16)(ol > 32767.0F ? 32767 : ol < -32768.0F ? -32768 : (s32)ol);
        out[2 * k + 1] = (s16)(or_ > 32767.0F ? 32767 : or_ < -32768.0F ? -32768 : (s32)or_);
    }
    s->now += n;
}

// --- the API ------------------------------------------------------------------------------------------------------

N64Seq *n64seq_new(const N64Bank *bank, const u8 *cseq, u32 len, const N64SeqConfig *cfg)
{
    if (!bank) return NULL;
    N64Seq *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->bank = bank;
    s->loop_start_us = s->loop_end_us = -1;
    if (!seq_init(&s->seq, cseq, len)) {
        free(s->seq.d);
        free(s);
        return NULL;
    }
    s->max_vs = cfg && cfg->max_voices ? (cfg->max_voices > MAX_VSTATES ? MAX_VSTATES : cfg->max_voices) : 24;
    s->max_pv = cfg && cfg->max_pvoices ? (cfg->max_pvoices > MAX_PVOICES ? MAX_PVOICES : cfg->max_pvoices) : 16;
    s->vol = cfg && cfg->volume ? (cfg->volume > N64SEQ_VOLUME_FULL ? N64SEQ_VOLUME_FULL : cfg->volume) : N64SEQ_VOLUME_FULL;
    s->gain = cfg && cfg->gain > 0.0F ? cfg->gain : N64SEQ_DEFAULT_GAIN;
    s->speed = cfg && cfg->speed > 0.0F ? cfg->speed : 1.0F;
    if (!cfg || cfg->reverb) {
        s->fx = calloc(1, sizeof *s->fx);
        if (s->fx) {
            s->fx->line = calloc(FX_LEN, sizeof(f32));
            if (!s->fx->line) {
                free(s->fx);
                s->fx = NULL;
            }
        }
        for (u32 i = 0; s->fx && i < FX_SECTIONS; i++) {
            s32 fc = kFxParams[2 + 8 * i + 7];
            if (!fc) continue;
            s32 f = (s32)((f32)fc * FX_SCALE) >> 15;   // _init_lpfilter
            s->fx->lp_a[i] = (f32)f / FX_SCALE;
            s->fx->lp_g[i] = (FX_SCALE - (f32)f) / FX_SCALE;
        }
    }
    for (u32 i = 0; i < MAX_VSTATES; i++) s->vs[i].osc_trem = s->vs[i].osc_vib = -1;
    // n_alCSPSetBank, n_alCSPSetSeq (the tempo before its first tempo event: 120 bpm), n_alCSPPlay and the channel priorities
    s->uspt = (s32)(500000.0F * s->seq.qnpt);
    s->master_vol = 0x64;
    init_from_bank(s);
    for (u32 c = 0; c < N64SEQ_MAX_CHANNELS; c++) s->ch[c].prio = 20;   // gSYAudioGlobalBGMPriority
    s->state = ST_PLAYING;
    post_next_seq_event(s);
    if (!q_pop(s, &s->nxt)) {
        n64seq_free(s);
        return NULL;
    }
    s->cur_time = s->nxt.t;
    s->have_nxt = true;
    return s;
}

void n64seq_free(N64Seq *s)
{
    if (!s) return;
    if (s->fx) free(s->fx->line);
    free(s->fx);
    free(s->seq.d);
    free(s);
}

u32 n64seq_render(N64Seq *s, s16 *out, u32 frames)
{
    if (!s || s->ended) return 0;
    u32 done = 0;
    while (done < frames) {
        // the events due now (at their 16-sample boundary)
        while (s->have_nxt && s->state != ST_STOPPED && (ev_sample(s, s->nxt.t) & ~0xF) <= s->now) run_handler(s);
        if (s->state == ST_STOPPED && !s->have_nxt) {
            s->ended = true;
            break;
        }
        if (s->state == ST_STOPPED) {
            // (stopped with events left: they cannot matter; the voices are gone)
            s->ended = true;
            break;
        }
        u32 n = frames - done;
        if (s->have_nxt) {
            s64 until = (ev_sample(s, s->nxt.t) & ~0xF) - s->now;
            if (until < 1) until = 1;
            if ((s64)n > until) n = (u32)until;
        }
        mix(s, out + 2 * done, n);
        done += n;
    }
    return done;
}

bool n64seq_stopped(const N64Seq *s) { return s && (s->ended || s->state == ST_STOPPED); }

void n64seq_set_volume(N64Seq *s, u32 volume)
{
    if (!s) return;
    s->vol = volume > N64SEQ_VOLUME_FULL ? N64SEQ_VOLUME_FULL : volume;
    for (u32 i = 0; i < s->max_vs; i++)
        if (s->vs[i].used) syn_set_vol(s, &s->vs[i], vs_vol(s, &s->vs[i]), vs_delta(&s->vs[i], s->cur_time));
}

bool n64seq_loop_info(const N64Seq *s, f32 *start_s, f32 *end_s)
{
    if (!s || s->loop_start_us < 0 || s->loop_end_us < 0) return false;
    *start_s = (f32)((f64)s->loop_start_us / 1e6), *end_s = (f32)((f64)s->loop_end_us / 1e6);
    return true;
}

u32 n64seq_voices(const N64Seq *s)
{
    u32 n = 0;
    for (u32 i = 0; s && i < s->max_pv; i++) n += s->pv[i].active;
    return n;
}

u32 n64seq_refused(const N64Seq *s) { return s ? s->refused : 0; }
u32 n64seq_dropped(const N64Seq *s) { return s ? s->dropped : 0; }
