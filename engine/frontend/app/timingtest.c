// timingtest.c — see timingtest.h.
#include "timingtest.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "au_clip.h"
#include "melee_game.h"
#include "rhythm_highway.h"

#define TT_REC_MAX 36000u   // ticks of saved inputs (ten minutes at 60 Hz)

// --- play mode's constants (FRONTEND.md "The timing test"): every threshold and weight of the judging and the highway --------------------------------
#define TT_WIN_EXCELLENT 2.0    // a press within this many ticks of its note is EXCELLENT (2 ticks = 33 ms at regular speed)
#define TT_WIN_GREAT 4.0        // GREAT (66 ms)
#define TT_WIN_GOOD 7.0         // GOOD (116 ms); a press matched beyond this, up to TT_MAX_WINDOW, is a MISS shown with its early/late offset
#define TT_MAX_WINDOW 12.0      // the most a press may be from a note of its lane to be matched with it (200 ms); a note nobody matched by then is a MISS
#define TT_EXTRA_PENALTY 0.0    // score taken off for a press that matched nothing (an EXTRA: shown small, not a miss)
#define TT_COMBO_CAP 40         // the combo multiplier: 1 + min(combo, CAP) / DIV (so x3 at the cap)
#define TT_COMBO_DIV 20.0
static const f64 kTtPoints[TTJ_COUNT] = { 0.0, 1000.0, 700.0, 400.0, 0.0 };   // by TtJudgment
static const f64 kTtAccW[TTJ_COUNT] = { 0.0, 1.0, 0.75, 0.5, 0.0 };           // the accuracy weights
#define TT_GRADE_S 95.0         // accuracy % for each letter (below TT_GRADE_C: D)
#define TT_GRADE_A 85.0
#define TT_GRADE_B 70.0
#define TT_GRADE_C 50.0

struct TimingTest {
    TtConfig cfg;
    f64 bpm, tpb, off_ticks;
    bool estimated;
    s16 *pcm;
    u32 frames, rate, channels;
    // the attempt
    bool started;
    u8 *snap;
    size_t snap_n;
    u64 snap_sum;       // the checksum of the attempt's start (a restore must find it again)
    s64 t0;
    s8 init_stocks[2];
    PadFrame *rec;
    u32 rec_n;
    TtMode mode;
    u32 play_i, play_end;
    u64 press_sum;
    s64 press_tick;
    PadFrame prev;
    f32 prev_vic;
    bool prev_up, prev_dn;
    bool ko_pending;
    // what the app reads
    bool restored, music_restart;
    f32 speed;
    // feedback
    TtStats st;
    TtEvent ev[TT_EVENTS];
    s32 nev;
    s64 last_idx;
    bool logged_playback_ok;
    // play mode (the playback as a rhythm chart)
    TtJudge *judge;
    bool play_on;        // the highway is up (PLAYBACK)
    bool panel_on;       // the result panel is up (from a playback's end until the next restart or playback)
    s32 trig_fb[2], trig_play[2];   // the last L / R press tick (the merge of a soft and a hard press): the feedback's, the play mode's
    PadFrame live_prev;  // the player's last live frame in the playback (the presses are its edges)
};

// --- the music ----------------------------------------------------------------------------------------------------------------

static u8 *read_file(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) {
        fclose(f);
        return NULL;
    }
    u8 *b = malloc((size_t)sz);
    if (b && fread(b, 1, (size_t)sz, f) != (size_t)sz) {
        free(b);
        b = NULL;
    }
    fclose(f);
    *n = b ? (size_t)sz : 0;
    return b;
}

// Formats the vendored decoders don't have (FLAC, AAC, M4A...): macOS's afconvert writes a WAV first, when it exists (documented fallback).
static u8 *convert_with_afconvert(const char *path, size_t *n)
{
    char tmp[256], cmd[1400], q[1024];
    snprintf(tmp, sizeof tmp, "/tmp/smashengine_tt_%d.wav", (int)getpid());
    size_t o = 0;
    for (const char *p = path; *p && o + 5 < sizeof q; p++) {   // single-quote the path for the shell
        if (*p == '\'') o += (size_t)snprintf(q + o, sizeof q - o, "'\\''");
        else q[o++] = *p;
    }
    q[o] = 0;
    snprintf(cmd, sizeof cmd, "afconvert -f WAVE -d LEI16 '%s' '%s' >/dev/null 2>&1", q, tmp);
    if (system(cmd) != 0) return NULL;
    u8 *b = read_file(tmp, n);
    remove(tmp);
    return b;
}

// --- tempo and first-beat estimate ----------------------------------------------------------------------------------------------

static f32 env_at(const f32 *e, u32 n, f64 x)
{
    if (x < 0.0 || x >= (f64)(n - 1)) return 0.0F;
    u32 i = (u32)x;
    f32 t = (f32)(x - (f64)i);
    return e[i] * (1.0F - t) + e[i + 1] * t;
}

// A comb at period P frames: the best phase and its score (the envelope summed at phase + k P).
static f64 comb(const f32 *e, u32 n, f64 P, f64 *phase)
{
    f64 best = -1.0, bp = 0.0;
    for (f64 ph = 0.0; ph < P; ph += 0.5) {
        f64 sum = 0.0;
        u32 cnt = 0;
        for (f64 x = ph; x < (f64)(n - 1); x += P, cnt++) sum += env_at(e, n, x);
        sum /= cnt ? (f64)cnt : 1.0;
        if (sum > best) best = sum, bp = ph;
    }
    if (phase) *phase = bp;
    return best;
}

bool timingtest_estimate_beat(const s16 *pcm, u32 frames, u32 channels, u32 rate, f64 *bpm_out, f64 *first_out)
{
    const u32 hop = rate / 100u;   // 10 ms frames
    if (!hop || channels < 1 || frames < hop * 400u) return false;
    u32 n = frames / hop;
    if (n > 12000u) n = 12000u;   // the first two minutes are plenty
    f32 *env = calloc(n, sizeof(f32)), *eh = calloc(n, sizeof(f32)), *el = calloc(n, sizeof(f32));
    if (!env || !eh || !el) {
        free(env), free(eh), free(el);
        return false;
    }
    f32 prev = 0.0F, lp = 0.0F;
    for (u32 i = 0; i < n; i++) {
        f64 sh = 0.0, sl = 0.0;
        for (u32 k = 0; k < hop; k++) {
            const u32 fi = i * hop + k;
            f32 x = 0.0F;
            for (u32 c = 0; c < channels; c++) x += (f32)pcm[(size_t)fi * channels + c];
            x /= (f32)channels * 32768.0F;
            const f32 d = x - prev;
            prev = x;
            lp += 0.02F * (x - lp);
            sh += (f64)d * d, sl += (f64)lp * lp;
        }
        eh[i] = logf(1.0F + 100.0F * sqrtf((f32)(sh / hop)));
        el[i] = logf(1.0F + 100.0F * sqrtf((f32)(sl / hop)));
    }
    for (u32 i = 1; i < n; i++) {   // the half-wave-rectified rise of each band, summed
        const f32 a = eh[i] - eh[i - 1], b = el[i] - el[i - 1];
        env[i] = (a > 0.0F ? a : 0.0F) + (b > 0.0F ? b : 0.0F);
    }
    free(eh), free(el);
    // minus a moving mean, clipped; then unit mean square
    f32 *flat = calloc(n, sizeof(f32));
    if (!flat) {
        free(env);
        return false;
    }
    f64 run = 0.0;
    const u32 W = 30;
    u32 lo = 0, hi = 0;
    for (u32 i = 0; i < n; i++) {
        while (hi < n && hi <= i + W) run += env[hi++];
        while (lo + W < i) run -= env[lo++];
        const f32 m = (f32)(run / (f64)(hi - lo));
        flat[i] = env[i] > m ? env[i] - m : 0.0F;
    }
    free(env);
    f64 ms = 0.0;
    for (u32 i = 0; i < n; i++) ms += (f64)flat[i] * flat[i];
    ms = sqrt(ms / n);
    if (ms < 1e-6) {
        free(flat);
        return false;
    }
    for (u32 i = 0; i < n; i++) flat[i] = (f32)(flat[i] / ms);
    // the autocorrelation over 60..180 BPM (lags 33..100 frames), its multiples helping, a broad tempo prior
    f64 acf[512];
    const u32 maxlag = 4u * 100u + 2u;
    for (u32 lag = 1; lag < maxlag && lag < 500; lag++) {
        f64 s = 0.0;
        for (u32 i = 0; i + lag < n; i++) s += (f64)flat[i] * flat[i + lag];
        acf[lag] = s / (f64)(n - lag);
    }
    f64 best = -1.0;
    u32 bl = 50;
    for (u32 lag = 33; lag <= 100; lag++) {
        f64 sc = acf[lag] + 0.5 * acf[2 * lag] + 0.25 * acf[4 * lag > 499 ? 499 : 4 * lag];
        const f64 bpm = 6000.0 / lag, l2 = log2(bpm / 120.0), prior = exp(-0.5 * l2 * l2 / (0.8 * 0.8));
        sc *= prior;
        if (sc > best) best = sc, bl = lag;
    }
    // refine the period with the comb (a fraction of a frame matters over a whole song)
    f64 bestP = bl, bestS = -1.0, bestPh = 0.0;
    for (f64 P = (f64)bl - 1.0; P <= (f64)bl + 1.0; P += 0.02) {
        f64 ph;
        f64 sc = comb(flat, n, P, &ph);
        if (sc > bestS) bestS = sc, bestP = P, bestPh = ph;
    }
    free(flat);
    *bpm_out = 6000.0 / bestP;
    *first_out = bestPh * 10.0;
    return true;
}

// --- create / destroy -------------------------------------------------------------------------------------------------------

TimingTest *timingtest_create(const TtConfig *cfg, char *err, size_t errlen)
{
    TimingTest *tt = calloc(1, sizeof *tt);
    if (tt) tt->trig_fb[0] = tt->trig_fb[1] = tt->trig_play[0] = tt->trig_play[1] = -1000;
    if (!tt) return NULL;
    tt->cfg = *cfg;
    if (tt->cfg.speed < 0.1F) tt->cfg.speed = tt->cfg.speed <= 0.0F ? 0.5F : 0.1F;
    if (tt->cfg.speed > 1.0F) tt->cfg.speed = 1.0F;
    if (tt->cfg.subdiv < 1) tt->cfg.subdiv = 2;
    if (tt->cfg.subdiv > 2) tt->cfg.subdiv = 2;
    if (tt->cfg.visual_lead > TT_VISUAL_LEAD_MAX) tt->cfg.visual_lead = TT_VISUAL_LEAD_MAX;
    if (tt->cfg.visual_lead < -TT_VISUAL_LEAD_MAX) tt->cfg.visual_lead = -TT_VISUAL_LEAD_MAX;
    if (!cfg->music || !cfg->music[0]) {
        snprintf(err, errlen, "--timing-test needs --music FILE");
        free(tt);
        return NULL;
    }
    size_t n = 0;
    u8 *b = read_file(cfg->music, &n);
    if (!b) {
        snprintf(err, errlen, "can't read the music file %s", cfg->music);
        free(tt);
        return NULL;
    }
    if (au_clip_format(b, n) == AU_CLIP_UNKNOWN) {   // FLAC, AAC, M4A...: macOS can convert them
        size_t n2 = 0;
        u8 *b2 = convert_with_afconvert(cfg->music, &n2);
        if (b2) free(b), b = b2, n = n2;
    }
    u32 ch = 0;
    tt->pcm = au_clip_decode(b, n, &tt->frames, &ch, &tt->rate);
    free(b);
    tt->channels = ch;
    if (!tt->pcm || !tt->frames) {
        snprintf(err, errlen, "can't decode %s (WAV, Ogg Vorbis and MP3 are supported; others need macOS's afconvert)", cfg->music);
        free(tt->pcm);
        free(tt);
        return NULL;
    }
    // the same level as a theme's files (au_clip.h), so the music's loudness is predictable
    f32 peak = 0.0F;
    const f32 loud = au_clip_loudness(tt->pcm, tt->frames, tt->channels, tt->rate, &peak);
    au_clip_apply_gain(tt->pcm, (size_t)tt->frames * tt->channels, au_clip_norm_gain(loud, peak, AU_CLIP_TARGET_DB, AU_CLIP_PEAK_CEILING));
    if (cfg->bpm >= 30.0F && cfg->bpm <= 400.0F) {
        tt->bpm = cfg->bpm;
        tt->off_ticks = (cfg->offset_given ? cfg->offset_ms : 0.0F) * 0.06;
    } else {
        f64 bpm, first;
        if (!timingtest_estimate_beat(tt->pcm, tt->frames, tt->channels, tt->rate, &bpm, &first)) {
            snprintf(err, errlen, "can't estimate the tempo of %s: pass --bpm N (and --offset-ms N)", cfg->music);
            free(tt->pcm);
            free(tt);
            return NULL;
        }
        tt->bpm = bpm;
        tt->off_ticks = (cfg->offset_given ? cfg->offset_ms : (f32)first) * 0.06;
        tt->estimated = true;
    }
    tt->tpb = 3600.0 / tt->bpm;
    tt->speed = 1.0F;   // (the countdown and the drop to the floor at regular speed; the attempt begins at the live speed)
    tt->snap_n = fsession_state_size();
    tt->snap = malloc(tt->snap_n);
    tt->rec = malloc(sizeof(PadFrame) * TT_REC_MAX);
    tt->judge = calloc(1, sizeof(TtJudge));
    if (!tt->snap || !tt->rec || !tt->judge) {
        timingtest_destroy(tt);
        snprintf(err, errlen, "out of memory");
        return NULL;
    }
    return tt;
}

void timingtest_destroy(TimingTest *tt)
{
    if (!tt) return;
    free(tt->pcm), free(tt->snap), free(tt->rec), free(tt->judge);
    free(tt);
}

// --- the grid ---------------------------------------------------------------------------------------------------------------

f64 timingtest_slot_offset(const TimingTest *tt, f64 m)
{
    const f64 step = tt->tpb / (f64)tt->cfg.subdiv;
    const f64 k = floor((m - tt->off_ticks) / step + 0.5);
    return m - (tt->off_ticks + k * step);
}

f64 timingtest_tpb(const TimingTest *tt) { return tt->tpb; }
f64 timingtest_bpm(const TimingTest *tt) { return tt->bpm; }
f64 timingtest_first_beat_ms(const TimingTest *tt) { return tt->off_ticks / 0.06; }
bool timingtest_estimated(const TimingTest *tt) { return tt->estimated; }
bool timingtest_restored(const TimingTest *tt) { return tt->restored; }
bool timingtest_music_restart(const TimingTest *tt) { return tt->music_restart; }
f32 timingtest_speed(const TimingTest *tt) { return tt->speed; }
u32 timingtest_play_pos(const TimingTest *tt) { return tt->mode == TT_PLAYBACK ? tt->play_i : 0; }

const s16 *timingtest_pcm(const TimingTest *tt, u32 *frames, u32 *rate, u32 *channels)
{
    *frames = tt->frames, *rate = tt->rate, *channels = tt->channels;
    return tt->pcm;
}

// (in a playback the music follows the notes, `visual_lead` ticks behind the sim: negative before it starts, the mixer waits)
static s32 media_lead(const TimingTest *tt) { return tt->mode == TT_PLAYBACK ? tt->cfg.visual_lead : 0; }
f64 timingtest_media_s(const TimingTest *tt, const FSession *s)
{
    return tt->started ? (f64)((s64)(s->sim.world.tick - (u64)tt->t0) - media_lead(tt)) / 60.0 : 0.0;
}

// --- feedback ---------------------------------------------------------------------------------------------------------------

static f32 vic_percent(const FSession *s)
{
    const Entity *v = player_active_c(&s->sim.world, 1);
    return v ? v->fighter.percent : 0.0F;
}

static void push_event(TimingTest *tt, s32 idx, f64 off, f64 ms, bool hit, const char *label)
{
    if (tt->nev == TT_EVENTS) memmove(tt->ev, tt->ev + 1, sizeof(TtEvent) * (TT_EVENTS - 1)), tt->nev--;
    TtEvent *e = &tt->ev[tt->nev++];
    e->tick = idx;
    e->off = (s16)lround(off);
    e->ms = (f32)ms;
    e->hit = hit;
    snprintf(e->label, sizeof e->label, "%s", label);
    if (tt->cfg.log) fprintf(stderr, "timing-test: %s %s at attempt tick %d: %+d ticks (%+.1f ms)%s\n", hit ? "hit" : "input", label, (int)idx, (int)e->off, ms, tt->mode == TT_PLAYBACK ? " [playback]" : "");
}

static void note_input(TimingTest *tt, s32 idx, const char *label)
{
    const f64 off = timingtest_slot_offset(tt, (f64)idx);
    const f64 ms = off * (1000.0 / 60.0) - (f64)tt->cfg.audio_offset_ms;
    TtStats *st = &tt->st;
    st->inputs++;
    if (fabs(off) <= 3.0) st->in3++;
    if (fabs(off) <= 1.0) st->in1++;
    st->in_abs_ms += fabs(ms);
    push_event(tt, idx, off, ms, false, label);
}

static void note_hit(TimingTest *tt, s32 idx)
{
    const f64 off = timingtest_slot_offset(tt, (f64)idx);
    const f64 ms = off * (1000.0 / 60.0);
    TtStats *st = &tt->st;
    st->hits++;
    const bool on3 = fabs(off) <= 3.0;
    if (on3) st->h3++, st->streak++;
    else st->streak = 0;
    if (fabs(off) <= 1.0) st->h1++;
    if (st->streak > st->best_streak) st->best_streak = st->streak;
    st->hit_abs_ms += fabs(ms);
    push_event(tt, idx, off, ms, true, "HIT");
}

// The action inputs of a pad frame against the last one (the feedback's, the chart's and the judge's one definition): button presses (A B X Y Z L R, triggers
// crossing 80) and either stick crossing 64 in a direction. Lanes: A, B, X, Y, L, R, Z, STICK, CSTICK (the D-pad is the mode's transport).
s32 timingtest_edges(PadFrame p, PadFrame cur, TtEdge out[16])
{
    s32 n = 0;
#define TT_EDGE(l, name) do { if (n < 16) { out[n].lane = (u8)(l); out[n].dirs = 0; snprintf(out[n].label, sizeof out[n].label, "%s", name); n++; } } while (0)
    if ((cur.buttons & PAD_A) && !(p.buttons & PAD_A)) TT_EDGE(TTL_A, "A");
    if ((cur.buttons & PAD_B) && !(p.buttons & PAD_B)) TT_EDGE(TTL_B, "B");
    if ((cur.buttons & PAD_X) && !(p.buttons & PAD_X)) TT_EDGE(TTL_X, "X");
    if ((cur.buttons & PAD_Y) && !(p.buttons & PAD_Y)) TT_EDGE(TTL_Y, "Y");
    if ((cur.buttons & PAD_Z) && !(p.buttons & PAD_Z)) TT_EDGE(TTL_Z, "Z");
    // a trigger is ONE press however it is pushed: the analog crossing 80 and the digital click (at the bottom of the travel) are the same press, so the
    // click is not a new press when the analog was already past 80 (and the other way round), where each used to count and make two notes
    if (((cur.buttons & PAD_L) && !(p.buttons & PAD_L) && p.l < 80) || (cur.l >= 80 && p.l < 80 && !(p.buttons & PAD_L))) TT_EDGE(TTL_L, "L");
    if (((cur.buttons & PAD_R) && !(p.buttons & PAD_R) && p.r < 80) || (cur.r >= 80 && p.r < 80 && !(p.buttons & PAD_R))) TT_EDGE(TTL_R, "R");
    const s32 T = 64;
    // dirs: the crossing direction alone (four-way: up, down, left, right; no diagonals for either stick)
#define TT_STICK_EDGE(lane, name, major, minor, dmaj, dmin_pos, dmin_neg) do { \
        (void)(major), (void)(minor); TT_EDGE(lane, name); if (n > 0 && n <= 16) out[n - 1].dirs = (u8)(dmaj); } while (0)
    if (cur.sx >= T && p.sx < T) TT_STICK_EDGE(TTL_STICK, "STICK R", cur.sx, cur.sy, TT_DIR_R, TT_DIR_U, TT_DIR_D);
    if (cur.sx <= -T && p.sx > -T) TT_STICK_EDGE(TTL_STICK, "STICK L", cur.sx, cur.sy, TT_DIR_L, TT_DIR_U, TT_DIR_D);
    if (cur.sy >= T && p.sy < T) TT_STICK_EDGE(TTL_STICK, "STICK U", cur.sy, cur.sx, TT_DIR_U, TT_DIR_R, TT_DIR_L);
    if (cur.sy <= -T && p.sy > -T) TT_STICK_EDGE(TTL_STICK, "STICK D", cur.sy, cur.sx, TT_DIR_D, TT_DIR_R, TT_DIR_L);
    if (cur.cx >= T && p.cx < T) TT_STICK_EDGE(TTL_CSTICK, "C R", cur.cx, cur.cy, TT_DIR_R, TT_DIR_U, TT_DIR_D);
    if (cur.cx <= -T && p.cx > -T) TT_STICK_EDGE(TTL_CSTICK, "C L", cur.cx, cur.cy, TT_DIR_L, TT_DIR_U, TT_DIR_D);
    if (cur.cy >= T && p.cy < T) TT_STICK_EDGE(TTL_CSTICK, "C U", cur.cy, cur.cx, TT_DIR_U, TT_DIR_R, TT_DIR_L);
    if (cur.cy <= -T && p.cy > -T) TT_STICK_EDGE(TTL_CSTICK, "C D", cur.cy, cur.cx, TT_DIR_D, TT_DIR_R, TT_DIR_L);
#undef TT_STICK_EDGE
#undef TT_EDGE
    return n;
}

#define TT_TRIGGER_MERGE 8   // ticks: a second L (or R) press this soon after the last one is the same press (a soft squeeze that wobbles past 80 and clicks)
// True when `e` is a trigger press within TT_TRIGGER_MERGE ticks of the last of its side (`last[0]` L, `last[1]` R): drop it. Records the kept ones.
static bool trigger_dup(s32 last[2], const TtEdge *e, s32 idx)
{
    if (e->lane != TTL_L && e->lane != TTL_R) return false;
    s32 *l = &last[e->lane == TTL_R];
    const bool dup = idx - *l <= TT_TRIGGER_MERGE;
    if (!dup) *l = idx;   // (a merged press doesn't extend the window)
    return dup;
}

static void pad_edges(TimingTest *tt, s32 idx, PadFrame cur)
{
    TtEdge e[16];
    const s32 n = timingtest_edges(tt->prev, cur, e);
    for (s32 i = 0; i < n; i++)
        if (!trigger_dup(tt->trig_fb, &e[i], idx)) note_input(tt, idx, e[i].label);
}

// --- the chart and the judge ----------------------------------------------------------------------------------------------------

s32 timingtest_chart(const PadFrame *rec, u32 nrec, TtNote *notes, s32 max)
{
    PadFrame prev;
    memset(&prev, 0, sizeof prev);
    s32 n = 0, trig[2] = { -1000, -1000 };
    for (u32 i = 0; i < nrec; i++) {
        TtEdge e[16];
        const s32 ne = timingtest_edges(prev, rec[i], e);
        prev = rec[i];
        for (s32 k = 0; k < ne && n < max; k++) {
            if (trigger_dup(trig, &e[k], (s32)i)) continue;
            TtNote *nt = &notes[n++];
            memset(nt, 0, sizeof *nt);
            nt->tick = (s32)i, nt->lane = e[k].lane, nt->dirs = e[k].dirs;
            snprintf(nt->label, sizeof nt->label, "%s", e[k].label);
        }
    }
    return n;
}

s32 timingtest_chart_shift(TtNote *notes, s32 n, s32 lead, u32 len)
{
    s32 k = 0;
    for (s32 i = 0; i < n; i++) {
        const s32 t = notes[i].tick + lead;
        if (t < 0 || t >= (s32)len) continue;
        notes[k] = notes[i];
        notes[k++].tick = t;
    }
    return k;
}

const char *timingtest_judgment_name(s32 j)
{
    static const char *const names[TTJ_COUNT] = { "-", "EXCELLENT", "GREAT", "GOOD", "MISS" };
    return j >= 0 && j < TTJ_COUNT ? names[j] : "?";
}

void timingtest_judge_init(TtJudge *j, const TtNote *notes, s32 n)
{
    if (n > TT_NOTES_MAX) n = TT_NOTES_MAX;
    if (notes != j->notes) memmove(j->notes, notes, sizeof(TtNote) * (size_t)n);
    j->n = n;
    for (s32 i = 0; i < n; i++) j->notes[i].judgment = TTJ_NONE, j->notes[i].off = 0.0F, j->notes[i].judged_at = 0, j->notes[i].points = 0.0F;
    memset(j->counts, 0, sizeof j->counts);
    j->extras = j->combo = j->max_combo = j->judged = 0;
    j->score = j->acc_sum = 0.0;
    j->finished = false;
    j->last_tick = -1000, j->last_note = -1, j->extra_tick = -1000, j->extra_lane = 0;
}

static void judge_apply(TtJudge *j, s32 ni, s32 judgment, f32 off, s32 now)
{
    TtNote *nt = &j->notes[ni];
    nt->judgment = (u8)judgment, nt->off = off, nt->judged_at = now;
    j->counts[judgment]++, j->judged++;
    j->acc_sum += kTtAccW[judgment];
    if (judgment == TTJ_MISS) j->combo = 0;
    else {
        const s32 c = j->combo < TT_COMBO_CAP ? j->combo : TT_COMBO_CAP;
        const f64 pts = kTtPoints[judgment] * (1.0 + (f64)c / TT_COMBO_DIV);
        j->score += pts;
        nt->points = (f32)pts;
        if (++j->combo > j->max_combo) j->max_combo = j->combo;
    }
    j->last_tick = now, j->last_note = ni;
}

s32 timingtest_judge_press(TtJudge *j, s32 lane, u32 dirs, f64 tick, s32 now)
{
    s32 best = -1;
    f64 bd = TT_MAX_WINDOW + 1e-9;
    for (s32 i = 0; i < j->n; i++) {
        const TtNote *nt = &j->notes[i];
        if (nt->judgment != TTJ_NONE || nt->lane != lane) continue;
        if (dirs && nt->dirs && !(dirs & nt->dirs)) continue;   // a stick note wants its direction (the masks carry the diagonal wiggle room)
        const f64 d = fabs(tick - (f64)nt->tick);
        if (d < bd) bd = d, best = i;
    }
    if (best < 0) {   // an EXTRA: shown small, not a miss
        j->extras++;
        j->extra_tick = now, j->extra_lane = (u8)lane;
        j->score -= TT_EXTRA_PENALTY;
        return -1;
    }
    const f64 off = tick - (f64)j->notes[best].tick, a = fabs(off);
    judge_apply(j, best, a <= TT_WIN_EXCELLENT ? TTJ_EXCELLENT : a <= TT_WIN_GREAT ? TTJ_GREAT : a <= TT_WIN_GOOD ? TTJ_GOOD : TTJ_MISS, (f32)off, now);
    return best;
}

void timingtest_judge_advance(TtJudge *j, f64 tick, s32 now)
{
    for (s32 i = 0; i < j->n; i++) {
        if (j->notes[i].judgment != TTJ_NONE) continue;
        if (tick > (f64)j->notes[i].tick + TT_MAX_WINDOW) judge_apply(j, i, TTJ_MISS, 0.0F, now);
        else if ((f64)j->notes[i].tick > tick + TT_MAX_WINDOW) break;   // (sorted: the rest are ahead)
    }
}

void timingtest_judge_kill(TtJudge *j, s32 ni, s32 now)
{
    if (ni >= 0 && ni < j->n && j->notes[ni].judgment == TTJ_NONE) judge_apply(j, ni, TTJ_MISS, 0.0F, now);
}

f64 timingtest_max_window(void) { return TT_MAX_WINDOW; }

void timingtest_judge_finish(TtJudge *j, s32 now)
{
    for (s32 i = 0; i < j->n; i++)
        if (j->notes[i].judgment == TTJ_NONE) judge_apply(j, i, TTJ_MISS, 0.0F, now);
    j->finished = true;
}

void timingtest_judge_run(TtJudge *j, const TtNote *notes, s32 n, const TtPress *presses, s32 np)
{
    timingtest_judge_init(j, notes, n);
    s32 last = 0;
    for (s32 i = 0; i < np; i++) {
        const s32 now = (s32)floor(presses[i].tick + 0.5);
        timingtest_judge_advance(j, presses[i].tick, now);
        timingtest_judge_press(j, presses[i].lane, presses[i].dirs, presses[i].tick, now);
        last = now;
    }
    timingtest_judge_finish(j, last);
}

f64 timingtest_accuracy(const TtJudge *j)
{
    const s32 den = j->finished ? j->n : j->judged;
    return den > 0 ? 100.0 * j->acc_sum / (f64)den : 0.0;
}

char timingtest_grade(const TtJudge *j) { return timingtest_grade_of(timingtest_accuracy(j)); }

f64 timingtest_judgment_weight(s32 judgment) { return judgment >= 0 && judgment < TTJ_COUNT ? kTtAccW[judgment] : 0.0; }

char timingtest_grade_of(f64 a)
{
    return a >= TT_GRADE_S ? 'S' : a >= TT_GRADE_A ? 'A' : a >= TT_GRADE_B ? 'B' : a >= TT_GRADE_C ? 'C' : 'D';
}

const TtJudge *timingtest_judge(const TimingTest *tt) { return tt->judge && (tt->play_on || tt->panel_on) ? tt->judge : NULL; }
bool timingtest_play_active(const TimingTest *tt) { return tt->play_on; }

void timingtest_report(const TimingTest *tt, FILE *f)
{
    const TtStats *st = &tt->st;
    fprintf(f, "timing-test: %g BPM%s, first beat %.0f ms, grid 1/%d, game speed x%.2f\n", tt->bpm, tt->estimated ? " (ESTIMATED)" : "", timingtest_first_beat_ms(tt),
            tt->cfg.subdiv * 4, (double)tt->cfg.speed);
    fprintf(f, "  inputs %u: within +-3 ticks %u (%u%%), within +-1 tick %u (%u%%), mean |error| %.1f ms of music time\n", (unsigned)st->inputs, (unsigned)st->in3,
            st->inputs ? (unsigned)(100u * st->in3 / st->inputs) : 0u, (unsigned)st->in1, st->inputs ? (unsigned)(100u * st->in1 / st->inputs) : 0u,
            st->inputs ? st->in_abs_ms / st->inputs : 0.0);
    fprintf(f, "  hits %u: within +-3 ticks %u (%u%%), within +-1 tick %u (%u%%), mean |error| %.1f ms, best streak %u\n", (unsigned)st->hits, (unsigned)st->h3,
            st->hits ? (unsigned)(100u * st->h3 / st->hits) : 0u, (unsigned)st->h1, st->hits ? (unsigned)(100u * st->h1 / st->hits) : 0u,
            st->hits ? st->hit_abs_ms / st->hits : 0.0, (unsigned)st->best_streak);
    fprintf(f, "  attempts %u, restarts %u, playbacks %u, KO restarts %u\n", (unsigned)st->attempts, (unsigned)st->restarts, (unsigned)st->playbacks, (unsigned)st->kos);
}

// --- the state machine ------------------------------------------------------------------------------------------------------

static void clear_feedback(TimingTest *tt)
{
    const u32 attempts = tt->st.attempts, restarts = tt->st.restarts, playbacks = tt->st.playbacks, kos = tt->st.kos;
    memset(&tt->st, 0, sizeof tt->st);
    tt->st.attempts = attempts, tt->st.restarts = restarts, tt->st.playbacks = playbacks, tt->st.kos = kos;
    tt->nev = 0;
    memset(&tt->prev, 0, sizeof tt->prev);
}

static void restore(TimingTest *tt, FSession *s)
{
    tt->trig_fb[0] = tt->trig_fb[1] = tt->trig_play[0] = tt->trig_play[1] = -1000;
    fsession_load(s, tt->snap);
    if (fsession_checksum(s) != tt->snap_sum) fprintf(stderr, "timing-test: WARNING: the restored state's checksum differs from the attempt's start\n");
    else fprintf(stderr, "timing-test: restored the attempt's start (checksum %016llx matches)\n", (unsigned long long)tt->snap_sum);
    tt->restored = true;
    tt->music_restart = true;
    tt->prev_vic = vic_percent(s);
    clear_feedback(tt);
}

static void take_snapshot(TimingTest *tt, FSession *s)
{
    fsession_save(s, tt->snap);
    tt->snap_sum = fsession_checksum(s);
    tt->t0 = (s64)s->sim.world.tick;
    tt->init_stocks[0] = s->sim.world.rules.stocks[0], tt->init_stocks[1] = s->sim.world.rules.stocks[1];
    tt->started = true;
    tt->rec_n = 0;
    tt->mode = TT_LIVE;
    tt->speed = tt->cfg.speed;
    tt->prev_vic = vic_percent(s);
    tt->st.attempts = 1;
    tt->music_restart = true;
    fprintf(stderr, "timing-test: the attempt begins at match tick %llu (session tick %llu): music time 0\n", (unsigned long long)s->sim.world.tick, (unsigned long long)s->st.tick);
    clear_feedback(tt);
}

PadFrame timingtest_step(TimingTest *tt, FSession *s, PadFrame live, bool key_up, bool key_down)
{
    PadFrame neutral;
    memset(&neutral, 0, sizeof neutral);
    World *w = &s->sim.world;
    tt->restored = false;
    tt->music_restart = false;
    if (!w->go_tick || w->tick <= w->go_tick) return neutral;   // the countdown
    if (!tt->started) {   // the attempt begins when both fighters stand actionable on the floor (the drop from the spawn has landed), at the latest 400 ticks after GO
        const Entity *a = player_active_c(w, 0), *v = player_active_c(w, 1);
        const bool ready = a && v && a->sm.id == MS_WAIT && v->sm.id == MS_WAIT && a->situation == SM_GROUND && v->situation == SM_GROUND;
        if (!ready && w->tick < w->go_tick + 400) return neutral;
        take_snapshot(tt, s);
    }
    // the D-pad's up and down are the mode's; left and right pass through to the fighter (the side taunts)
    const bool up = ((live.buttons & PAD_DUP) != 0) || key_up, dn = ((live.buttons & PAD_DDOWN) != 0) || key_down;
    const bool up_edge = up && !tt->prev_up, dn_edge = dn && !tt->prev_dn;
    tt->prev_up = up, tt->prev_dn = dn;
    live.buttons &= (u16) ~(PAD_DUP | PAD_DDOWN);
    // the playback's end: the next live tick; the state must be the one the press found
    if (tt->mode == TT_PLAYBACK && tt->play_i >= tt->play_end) {
        const u64 sum = fsession_checksum(s);
        fprintf(stderr, "timing-test: playback of %u ticks ended at match tick %lld: state %s the live run's at the press (checksum %016llx vs %016llx)\n", (unsigned)tt->play_end,
                (long long)(s64)(w->tick - (u64)tt->t0), sum == tt->press_sum && (s64)w->tick == tt->press_tick ? "MATCHES" : "DIFFERS FROM", (unsigned long long)sum,
                (unsigned long long)tt->press_sum);
        tt->logged_playback_ok = sum == tt->press_sum && (s64)w->tick == tt->press_tick;
        timingtest_report(tt, stderr);
        if (tt->play_on) {   // the play mode's result: the panel stays up until the next restart or playback
            timingtest_judge_finish(tt->judge, (s32)tt->play_end);
            tt->play_on = false, tt->panel_on = true;
            const TtJudge *j = tt->judge;
            fprintf(stderr, "timing-test: play mode result: %s %d, %s %d, %s %d, %s %d (%d extra presses), max combo %d, accuracy %.1f%%, grade %c, score %.0f\n",
                    timingtest_judgment_name(TTJ_EXCELLENT), (int)j->counts[TTJ_EXCELLENT], timingtest_judgment_name(TTJ_GREAT), (int)j->counts[TTJ_GREAT],
                    timingtest_judgment_name(TTJ_GOOD), (int)j->counts[TTJ_GOOD], timingtest_judgment_name(TTJ_MISS), (int)j->counts[TTJ_MISS], (int)j->extras,
                    (int)j->max_combo, timingtest_accuracy(j), timingtest_grade(j), j->score);
        }
        tt->mode = TT_LIVE;
        tt->speed = tt->cfg.speed;
    }
    // a KO (either fighter lost a stock): the attempt restarts
    if (tt->ko_pending || w->rules.stocks[0] < tt->init_stocks[0] || w->rules.stocks[1] < tt->init_stocks[1]) {
        tt->ko_pending = false;
        tt->play_on = tt->panel_on = false;
        tt->st.kos++, tt->st.restarts++;
        fprintf(stderr, "timing-test: a KO: the attempt restarts\n");
        tt->rec_n = 0;
        tt->mode = TT_LIVE;
        tt->speed = tt->cfg.speed;
        restore(tt, s);
    } else if (dn_edge) {   // D-pad down: restart, the saved inputs thrown away
        fprintf(stderr, "timing-test: restart (D-pad down): the %u saved ticks of input are thrown away\n", (unsigned)tt->rec_n);
        if (tt->st.inputs || tt->st.hits) timingtest_report(tt, stderr);
        tt->play_on = tt->panel_on = false;
        tt->st.restarts++;
        tt->rec_n = 0;
        tt->mode = TT_LIVE;
        tt->speed = tt->cfg.speed;
        restore(tt, s);
    } else if (up_edge && tt->mode == TT_LIVE && tt->rec_n > 0) {   // D-pad up: the inputs so far, at regular speed, from the attempt's start
        tt->press_sum = fsession_checksum(s);
        tt->press_tick = (s64)w->tick;
        tt->play_end = tt->rec_n;
        tt->play_i = 0;
        tt->mode = TT_PLAYBACK;
        tt->speed = 1.0F;
        tt->st.playbacks++;
        {   // the play mode: the recording's notes are the chart; the player's own presses are judged against it (they move nothing)
            TtNote *notes = malloc(sizeof(TtNote) * TT_NOTES_MAX);
            if (notes) {
                const s32 n0 = timingtest_chart(tt->rec, tt->play_end, notes, TT_NOTES_MAX);
                const s32 nn = timingtest_chart_shift(notes, n0, tt->cfg.visual_lead, tt->play_end);
                timingtest_judge_init(tt->judge, notes, nn);
                tt->play_on = true, tt->panel_on = false;
                memset(&tt->live_prev, 0, sizeof tt->live_prev);
                fprintf(stderr, "timing-test: play mode: %d notes in %u ticks", (int)nn, (unsigned)tt->play_end);
                if (tt->cfg.visual_lead)
                    fprintf(stderr, " (visual lead %+d ticks: the playback runs %s the notes and the music; %d notes past the recording's %s dropped)", (int)tt->cfg.visual_lead,
                            tt->cfg.visual_lead > 0 ? "ahead of" : "behind", (int)(n0 - nn), tt->cfg.visual_lead > 0 ? "end" : "start");
                fprintf(stderr, "\n");
                free(notes);
            }
        }
        fprintf(stderr, "timing-test: playback (D-pad up): %u ticks of input at regular speed\n", (unsigned)tt->play_end);
        restore(tt, s);
    }
    w = &s->sim.world;
    const s32 idx = (s32)(w->tick - (u64)tt->t0);
    PadFrame pad;
    if (tt->mode == TT_PLAYBACK) {
        pad = tt->rec[tt->play_i++];   // (the sim consumes the recording: the live frame below moves nothing)
        if (tt->play_on) {
            TtEdge e[16];
            const s32 ne = timingtest_edges(tt->live_prev, live, e);
            tt->live_prev = live;
            const f64 t_in = (f64)idx - (f64)tt->cfg.audio_offset_ms * 0.06;   // (a late-heard song makes late presses: the latency comes off)
            for (s32 k = 0; k < ne; k++) {
                if (trigger_dup(tt->trig_play, &e[k], idx)) continue;
                const s32 ni = timingtest_judge_press(tt->judge, e[k].lane, e[k].dirs, t_in, idx);
                if (tt->cfg.log) {
                    if (ni >= 0) fprintf(stderr, "timing-test: note %s (tick %d): press at %+.1f ticks: %s\n", tt->judge->notes[ni].label, (int)tt->judge->notes[ni].tick,
                                         (double)tt->judge->notes[ni].off, timingtest_judgment_name(tt->judge->notes[ni].judgment));
                    else fprintf(stderr, "timing-test: extra press %s at playback tick %d (no note of its lane and direction within %.0f ticks)\n", e[k].label, (int)idx, (double)TT_MAX_WINDOW);
                }
            }
            const s32 before = tt->judge->judged;
            timingtest_judge_advance(tt->judge, (f64)idx, idx);
            if (tt->cfg.log && tt->judge->judged != before)
                for (s32 i = 0; i < tt->judge->n; i++)
                    if (tt->judge->notes[i].judged_at == idx && tt->judge->notes[i].judgment == TTJ_MISS && tt->judge->notes[i].off == 0.0F)
                        fprintf(stderr, "timing-test: note %s (tick %d): no press: MISS\n", tt->judge->notes[i].label, (int)tt->judge->notes[i].tick);
        }
    }
    else {
        pad = live;
        if ((u32)idx == tt->rec_n && tt->rec_n < TT_REC_MAX) tt->rec[tt->rec_n++] = pad;
    }
    pad_edges(tt, idx, pad);
    tt->prev = pad;
    tt->last_idx = idx;
    return pad;
}

void timingtest_after(TimingTest *tt, const FSession *s)
{
    if (!tt->started) return;
    const f32 pv = vic_percent(s);
    if (pv > tt->prev_vic + 0.001F) note_hit(tt, (s32)tt->last_idx);
    tt->prev_vic = pv;
}

// --- the overlay ------------------------------------------------------------------------------------------------------------

// --- the play mode's highway (rhythm_highway.c: the one drawing, at its play layout) and result panel ----------------------------------

#define kJudgeCol rhw_judge_rgb

void timingtest_draw_highway(const TtJudge *j, s32 idx, UiDrawList *dl) { timingtest_draw_highway_grid(j, idx, dl, NULL); }

f64 timingtest_highway_span(f64 *ahead)
{
    const RhwLayout L = rhw_layout_play();
    return rhw_span(&L, ahead);
}

void timingtest_draw_highway_grid(const TtJudge *j, s32 idx, UiDrawList *dl, const TtGrid *grid)
{
    const RhwLayout L = rhw_layout_play();
    const RhwView v = { j, grid ? grid->holds : NULL, grid ? grid->last_rel : -1, 0 };
    rhw_draw(dl, &L, &v, 1, (f64)idx, idx, grid ? grid->tick : NULL, grid ? grid->bar : NULL, grid ? grid->n : 0);
}

static void draw_panel(const TimingTest *tt, UiDrawList *dl)
{
    const TtJudge *j = tt->judge;
    const f32 w = 124.0F, hh = 84.0F, x = 160.0F - w * 0.5F, y = 52.0F;
    uidl_rect(dl, x, y, w, hh, ui_rgba(8, 10, 22, 225));
    uidl_border_w(dl, x, y, w, hh, ui_rgba(120, 130, 170, 255), 0.6F);
    uidl_text(dl, x + w * 0.5F - uidl_text_w("RESULT", 4.0F) * 0.5F, y + 3.0F, 4.0F, ui_rgba(190, 200, 225, 255), "RESULT");
    const char g = timingtest_grade(j);
    char buf[96];
    snprintf(buf, sizeof buf, "%c", g);
    const u32 gc = g == 'S' ? ui_rgba(255, 224, 90, 255) : g == 'A' ? ui_rgba(110, 235, 130, 255) : g == 'B' ? ui_rgba(110, 200, 255, 255) : g == 'C' ? ui_rgba(245, 170, 90, 255) : ui_rgba(240, 90, 90, 255);
    uidl_text(dl, x + 6.0F, y + 9.0F, 20.0F, gc, buf);
    for (s32 k = TTJ_EXCELLENT; k <= TTJ_MISS; k++) {
        snprintf(buf, sizeof buf, "%-9s %d", timingtest_judgment_name(k), (int)j->counts[k]);
        uidl_text(dl, x + 32.0F, y + 9.0F + (f32)(k - 1) * 5.2F, 4.2F, ui_rgba(kJudgeCol[k][0], kJudgeCol[k][1], kJudgeCol[k][2], 255), buf);
    }
    snprintf(buf, sizeof buf, "EXTRA PRESSES %d", (int)j->extras);
    uidl_text(dl, x + 6.0F, y + 32.0F, 3.4F, ui_rgba(170, 175, 195, 255), buf);
    snprintf(buf, sizeof buf, "MAX COMBO   %d", (int)j->max_combo);
    uidl_text(dl, x + 6.0F, y + 40.0F, 4.2F, ui_rgba(215, 220, 235, 255), buf);
    snprintf(buf, sizeof buf, "ACCURACY    %.1f%%", timingtest_accuracy(j));
    uidl_text(dl, x + 6.0F, y + 47.5F, 4.2F, ui_rgba(215, 220, 235, 255), buf);
    snprintf(buf, sizeof buf, "SCORE       %.0f", j->score);
    uidl_text(dl, x + 6.0F, y + 55.0F, 4.2F, ui_rgba(255, 224, 90, 255), buf);
    uidl_text(dl, x + 6.0F, y + 66.0F, 2.8F, ui_rgba(130, 140, 165, 255), "UP: PLAY AGAIN   DOWN: RESTART");
}

void timingtest_overlay(const TimingTest *tt, const FSession *s, UiDrawList *dl)
{
    const s32 idx = tt->started ? (s32)(s->sim.world.tick - (u64)tt->t0) : 0;
    const s32 midx = idx - media_lead(tt);   // (the beat boxes follow the music)
    const f64 bpos = ((f64)midx - tt->off_ticks) / tt->tpb;
    const s64 n = (s64)floor(bpos);
    const f64 since = (f64)midx - (tt->off_ticks + (f64)n * tt->tpb);
    const s32 in_bar = (s32)(((n % 4) + 4) % 4);
    const f32 pulse = since < 12.0 && tt->started ? 1.0F - (f32)since / 12.0F : 0.0F;
    const f32 bw = 12.0F, bh = 4.0F, gap = 2.0F, x0 = 160.0F - (4.0F * bw + 3.0F * gap) * 0.5F, y0 = 4.0F;
    for (s32 i = 0; i < 4; i++) {
        const bool on = i == in_bar && tt->started;
        u8 base = on ? (u8)(120 + 135.0F * pulse) : 40;
        u32 col = i == 0 ? ui_rgba(base, (u8)(base * 0.8F), 60, 255) : ui_rgba((u8)(base * 0.8F), (u8)(base * 0.9F), base, 255);
        uidl_rect(dl, x0 + (f32)i * (bw + gap), y0, bw, bh, col);
    }
    char buf[200];
    snprintf(buf, sizeof buf, "%g BPM%s  1/%d  SPEED X%.2f", tt->bpm, tt->estimated ? " (ESTIMATED)" : "", tt->cfg.subdiv * 4, (double)tt->speed);
    uidl_text(dl, 160.0F - uidl_text_w(buf, 3.0F) * 0.5F, y0 + bh + 2.0F, 3.0F, tt->estimated ? ui_rgba(255, 200, 120, 255) : ui_rgba(200, 205, 225, 255), buf);
    if (!tt->started) snprintf(buf, sizeof buf, "GET READY");
    else if (tt->mode == TT_PLAYBACK && tt->cfg.visual_lead) snprintf(buf, sizeof buf, "PLAYBACK X1   %u / %u   LEAD %+dF", (unsigned)tt->play_i, (unsigned)tt->play_end, (int)tt->cfg.visual_lead);
    else if (tt->mode == TT_PLAYBACK) snprintf(buf, sizeof buf, "PLAYBACK X1   %u / %u", (unsigned)tt->play_i, (unsigned)tt->play_end);
    else snprintf(buf, sizeof buf, "LIVE X%.2f   RECORDING %uF", (double)tt->cfg.speed, (unsigned)tt->rec_n);
    uidl_text(dl, 160.0F - uidl_text_w(buf, 3.6F) * 0.5F, y0 + bh + 6.5F, 3.6F, tt->mode == TT_PLAYBACK ? ui_rgba(255, 170, 90, 255) : ui_rgba(120, 255, 150, 255), buf);
    // the last inputs and hits, newest last, fading
    const TtStats *st = &tt->st;
    for (s32 i = 0; i < tt->nev && !tt->play_on; i++) {   // (the play mode's judgments replace the list)
        const TtEvent *e = &tt->ev[i];
        const s32 age = idx - e->tick;
        if (age < 0 || age > 420) continue;
        const f32 a = age < 180 ? 1.0F : 1.0F - (f32)(age - 180) / 240.0F;
        const bool good = abs(e->off) <= 3;
        const u32 col = e->hit ? ui_rgba(good ? 120 : 255, good ? 255 : 190, good ? 150 : 90, (u8)(255.0F * a)) : ui_rgba(good ? 190 : 255, good ? 235 : 190, good ? 255 : 120, (u8)(255.0F * a));
        snprintf(buf, sizeof buf, "%-8s %+dF %+.0fMS", e->label, (int)e->off, (double)e->ms);
        uidl_text(dl, 6.0F, 30.0F + (f32)i * 4.4F, 3.4F, col, buf);
    }
    snprintf(buf, sizeof buf, "INPUTS %u  +-3F %u  +-1F %u  AVG %.0fMS   HITS %u  +-3F %u  +-1F %u  STREAK %u (BEST %u)", (unsigned)st->inputs, (unsigned)st->in3, (unsigned)st->in1,
             st->inputs ? st->in_abs_ms / st->inputs : 0.0, (unsigned)st->hits, (unsigned)st->h3, (unsigned)st->h1, (unsigned)st->streak, (unsigned)st->best_streak);
    uidl_text(dl, 160.0F - uidl_text_w(buf, 2.6F) * 0.5F, y0 + bh + 12.5F, 2.6F, ui_rgba(160, 170, 195, 255), buf);
    uidl_text(dl, 6.0F, 4.0F, 2.4F, ui_rgba(130, 140, 165, 255), "D-PAD DOWN OR DOWN ARROW: RESTART");
    uidl_text(dl, 6.0F, 7.6F, 2.4F, ui_rgba(130, 140, 165, 255), "D-PAD UP OR UP ARROW: PLAYBACK");
    if (tt->play_on) timingtest_draw_highway(tt->judge, idx, dl);
    else if (tt->panel_on) draw_panel(tt, dl);
}
