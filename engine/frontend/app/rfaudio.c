// rfaudio.c — see rfaudio.h.
#include "rfaudio.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "au_mix.h"
#include "rhythmfight_game.h"
#include "sm_cache.h"

// (a game's sound events through its table: RfGameOps.sfx, the id and the RF_SFX_F_* flags)
enum { RFA_CAP = 32768, RFA_TICKS = 1 << 18, RFA_SETTLE = 40, RFA_F_VOICE = RF_SFX_F_VOICE, RFA_F_STEP = RF_SFX_F_STEP };
enum { RFA_BIN = AU_RATE / 2000, RFA_BINS = 600, RFA_POOL = 4096 };   // a voice's level in 0.5 ms bins, 300 ms of them
#define RFA_FILE "rhythmfight_sounds.txt"        // (in the game's cache folder: <cache>/<RfGameOps.id>/)
#define RFA_BLOB_FILE "rhythmfight_blobs.txt"

static const RfGameOps *game_of(const RfAudio *r) { return r->game ? r->game : &rf_game_melee; }
// the game's script clock (RfGameOps.sfx_slot_ms; Melee's melee_audio.c 5 ms): a sound's first voice starts up to this long after its tick's first frame
#define RFA_SLOT_MS (game_of(r)->sfx_slot_ms)

void rfaudio_set_game(RfAudio *r, const RfGameOps *g) { r->game = g; }

static void on_event(void *user, const AppAudioEvent *e)
{
    RfAudio *r = user;
    u32 id, flags;
    if (r->nev >= r->cap || !game_of(r)->sfx(e->kind, e->args, (u32)(sizeof e->args / sizeof e->args[0]), &id, &flags)) return;
    r->ev[r->nev++] = (RfaEvent){ e->tick, e->cause, id, flags, 0, 0, 0, 0.0F, 0.0F, false, false, false };
}

static void on_capture(void *user, u8 game, u32 cause, u64 order, u32 delay, bool shaped, const f32 *frames, u32 n, u64 at)
{
    (void)game;
    RfAudio *r = user;
    RfaVoice *v = NULL;
    for (u32 i = r->nvo; i-- > 0 && i + 96 >= r->nvo;)   // (the recent voices: a voice's chunks come while it plays)
        if (r->vo[i].order == order) {
            v = &r->vo[i];
            break;
        }
    if (!v) {
        if (r->nvo >= r->cap) return;
        v = &r->vo[r->nvo++];
        *v = (RfaVoice){ cause, order, at, (u64)-1, 0, 0.0F, delay, -1, shaped };
        if (r->pool) {
            v->bins = (s32)(r->pool_next++ % RFA_POOL);
            r->pool_owner[v->bins] = (u32)(v - r->vo) + 1u;
            memset(r->pool + (size_t)v->bins * RFA_BINS, 0, sizeof(f32) * RFA_BINS);
        }
    }
    v->cause = cause;   // (a voice handed to a reused instance takes its new cause; its first frame tells it apart)
    f32 *bins = v->bins >= 0 ? r->pool + (size_t)v->bins * RFA_BINS : NULL;
    const u64 audible = v->first + v->delay;
    for (u32 k = 0; k < n; k++) {
        const f32 x = fmaxf(fabsf(frames[2 * k]), fabsf(frames[2 * k + 1]));
        if (x > 1e-4F && v->onset == (u64)-1) v->onset = at + k;
        if (x > v->peak) v->peak = x, v->peak_at = at + k;
        if (bins && at + k >= audible && (at + k - audible) / RFA_BIN < RFA_BINS) bins[(at + k - audible) / RFA_BIN] += frames[2 * k] * frames[2 * k] + frames[2 * k + 1] * frames[2 * k + 1];
    }
}

// An event's sound measured: its voices that began on or after its tick's first frame f0 (all share its delay), their bins summed from the first
// one's audible start; the anchor (the first bin whose level, smoothed over three bins, reaches half the loudest) and the loudest bin.
static void measure(RfAudio *r, RfaEvent *e, u64 f0)
{
    e->done = true;
    if (!r->pool) return;
    static f32 sum[RFA_BINS];
    memset(sum, 0, sizeof sum);
    u64 ref = (u64)-1;
    const u32 i0 = r->nvo > 512 ? r->nvo - 512 : 0;   // (its voices are recent ones)
    for (u32 i = i0; i < r->nvo; i++)
        if (r->vo[i].cause == e->cause && r->vo[i].first >= f0 && r->vo[i].first + r->vo[i].delay < ref) ref = r->vo[i].first + r->vo[i].delay;
    if (ref == (u64)-1) return;
    bool any = false;
    for (u32 i = i0; i < r->nvo; i++) {
        const RfaVoice *v = &r->vo[i];
        if (v->cause != e->cause || v->first < f0 || v->bins < 0 || r->pool_owner[v->bins] != i + 1u) continue;   // (a slot taken by a later voice: lost)
        const u32 off = (u32)((v->first + v->delay - ref + RFA_BIN / 2) / RFA_BIN);
        const f32 *b = r->pool + (size_t)v->bins * RFA_BINS;
        for (u32 k = 0; k + off < RFA_BINS; k++) sum[k + off] += b[k];
        e->shaped |= v->shaped;
        any = true;
    }
    if (!any) return;
    for (u32 k = 0; k < RFA_BINS; k++) e->energy += sum[k];
    static f32 lv[RFA_BINS];
    f32 top = 0.0F;
    u32 at_top = 0;
    for (u32 k = 0; k < RFA_BINS; k++) {
        f32 m = 0.0F;
        u32 c = 0;
        for (u32 q = k > 0 ? k - 1 : 0; q <= k + 1 && q < RFA_BINS; q++) m += sqrtf(sum[q] / (f32)RFA_BIN), c++;
        lv[k] = m / (f32)c;
        if (lv[k] > top) top = lv[k], at_top = k;
    }
    if (top < 1e-4F) return;
    u32 an = 0;
    while (an < at_top && lv[an] < 0.5F * top) an++;
    e->audible = true;
    e->start = ref, e->level = top;
    e->anchor = ref + (u64)an * RFA_BIN + RFA_BIN / 2, e->peak = ref + (u64)at_top * RFA_BIN + RFA_BIN / 2;
}

static RfaBlob *blob_of(RfAudio *r, u32 id, bool add)
{
    for (u32 i = 0; i < r->nblob; i++)
        if (r->blob[i].id == id) return &r->blob[i];
    if (!add || r->nblob >= sizeof r->blob / sizeof r->blob[0]) return NULL;
    RfaBlob *b = &r->blob[r->nblob++];
    memset(b, 0, sizeof *b);
    b->id = id;
    return b;
}

static int cmp_f32(const void *x, const void *y) { const f32 p = *(const f32 *)x, q = *(const f32 *)y; return (p > q) - (p < q); }

static f32 median(const f32 *v, u32 n)
{
    f32 t[RFA_BLOB_PLAYS];
    memcpy(t, v, sizeof(f32) * n);
    qsort(t, n, sizeof t[0], cmp_f32);
    return n & 1 ? t[n / 2] : 0.5F * (t[n / 2 - 1] + t[n / 2]);
}

static void blob_add(RfAudio *r, u32 id, f32 anchor_ms, f32 peak_ms)
{
    RfaBlob *b = blob_of(r, id, true);
    if (!b) return;
    b->p[b->k % RFA_BLOB_PLAYS] = peak_ms;
    b->a[b->k++ % RFA_BLOB_PLAYS] = anchor_ms;
    if (b->n < RFA_BLOB_PLAYS) b->n++;
    b->med = median(b->a, b->n), b->med_peak = median(b->p, b->n);
    b->fresh = true;
    r->refeed = true;
}

f32 rfaudio_blob_anchor(const RfAudio *r, u32 id)
{
    for (u32 i = 0; i < r->nblob; i++)
        if (r->blob[i].id == id) return r->blob_peak ? r->blob[i].med_peak : r->blob[i].med;
    return RFA_BLOB_DEFAULT_MS;
}

void rfaudio_set_blob(RfAudio *r, bool on, f32 slack_ms, u32 shift)
{
    r->blob_mode = on, r->blob_slack_ms = slack_ms, r->shift = shift;
    r->refeed = true;
}

// the cache file: $SM_RF_SOUNDS, else <cache>/<game>/rhythmfight_sounds.txt (Melee's: <cache>/melee/rhythmfight_sounds.txt)
static bool cache_file(const RfAudio *r, char *path, size_t n)
{
    const char *env = getenv("SM_RF_SOUNDS");
    if (env && *env) return snprintf(path, n, "%s", env) < (int)n;
    char rel[96];
    snprintf(rel, sizeof rel, "%s/" RFA_FILE, game_of(r)->id);
    return sm_cache_path(path, n, rel) != NULL;
}

// the blob anchors: $SM_RF_BLOBS, else <cache>/<game>/rhythmfight_blobs.txt
static bool blob_file(const RfAudio *r, char *path, size_t n)
{
    const char *env = getenv("SM_RF_BLOBS");
    if (env && *env) return snprintf(path, n, "%s", env) < (int)n;
    char rel[96];
    snprintf(rel, sizeof rel, "%s/" RFA_BLOB_FILE, game_of(r)->id);
    return sm_cache_path(path, n, rel) != NULL;
}

static RfaSound *sound(RfAudio *r, u32 id, bool add)
{
    for (u32 i = 0; i < r->nsnd; i++)
        if (r->snd[i].id == id) return &r->snd[i];
    if (!add || r->nsnd >= sizeof r->snd / sizeof r->snd[0]) return NULL;
    RfaSound *s = &r->snd[r->nsnd++];
    memset(s, 0, sizeof *s);
    s->id = id;
    return s;
}

void rfaudio_load(RfAudio *r)
{
    char path[1024];
    if (!cache_file(r, path, sizeof path)) return;
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        unsigned id;
        float lead, onset, amp;
        if (line[0] == '#' || sscanf(line, "%u %f %f %f", &id, &lead, &onset, &amp) != 4) continue;
        RfaSound *s = sound(r, id, true);
        if (s) s->lead_ms = lead, s->onset_ms = onset, s->amp = amp, s->fresh = false;
    }
    fclose(f);
    if (!blob_file(r, path, sizeof path) || !(f = fopen(path, "r"))) return;
    while (fgets(line, sizeof line, f)) {   // "id n a1 p1 a2 p2 ...": the plays' anchors (attack, peak), oldest first
        unsigned id, n;
        int used = 0;
        if (line[0] == '#' || sscanf(line, "%u %u%n", &id, &n, &used) != 2) continue;
        const char *q = line + used;
        for (unsigned k = 0; k < n && k < RFA_BLOB_PLAYS; k++) {
            float v, pv;
            int m = 0;
            if (sscanf(q, " %f %f%n", &v, &pv, &m) != 2) break;
            q += m;
            blob_add(r, id, v, pv);
        }
        RfaBlob *b = blob_of(r, id, false);
        if (b) b->fresh = false;
    }
    fclose(f);
}

void rfaudio_attach(RfAudio *r, AppAudio *a)
{
    if (!a) return;
    r->cap = RFA_CAP;
    r->ev = calloc(r->cap, sizeof *r->ev);
    r->vo = calloc(r->cap, sizeof *r->vo);
    r->tick_frame = calloc(RFA_TICKS, sizeof *r->tick_frame);
    r->pool = calloc((size_t)RFA_POOL * RFA_BINS, sizeof *r->pool);
    r->pool_owner = calloc(RFA_POOL, sizeof *r->pool_owner);
    if (!r->ev || !r->vo || !r->tick_frame || !r->pool || !r->pool_owner) return;
    r->nticks = RFA_TICKS;
    r->on = true;
    app_audio_set_event_log(a, on_event, r);
    app_audio_set_capture_voice(a, on_capture, r);
}

// the event's sound: its cause's voices that began on or after the event's tick (a voice that was playing before it was another sound's), merged
static bool voice_of(const RfAudio *r, u32 cause, u64 f0, RfaVoice *out)
{
    bool any = false;
    for (u32 i = 0; i < r->nvo; i++) {
        const RfaVoice *v = &r->vo[i];
        if (v->cause != cause || v->first < f0 || v->onset == (u64)-1) continue;
        if (!any) *out = *v, any = true;
        else {
            if (v->onset < out->onset) out->onset = v->onset;
            if (v->peak > out->peak) out->peak = v->peak, out->peak_at = v->peak_at;
        }
    }
    return any;
}

void rfaudio_tick(RfAudio *r, const AppAudio *a, RhythmFight *rf, u32 tick)
{
    if (r->on && tick < r->nticks && !r->tick_frame[tick]) r->tick_frame[tick] = app_audio_mix_frames(a) + 1;   // (+1: 0 is "not seen")
    const f64 ms = 1000.0 / (f64)AU_RATE;
    while (r->on && r->ev_done < r->nev && r->ev[r->ev_done].tick + RFA_SETTLE < tick) {   // a sound that has played out: its lead, the first time its id is heard
        RfaEvent *e = &r->ev[r->ev_done++];
        if (e->tick >= r->nticks || !r->tick_frame[e->tick]) continue;
        const u64 f0 = r->tick_frame[e->tick] - 1;
        measure(r, e, f0);
        if (e->audible && e->shaped && !(e->flags & (RFA_F_VOICE | RFA_F_STEP))) blob_add(r, e->id, (f32)((f64)(e->anchor - e->start) * ms), (f32)((f64)(e->peak - e->start) * ms));   // (a blob)
        if (sound(r, e->id, false)) continue;
        RfaVoice v;
        if (!voice_of(r, e->cause, f0, &v)) continue;
        RfaSound *s = sound(r, e->id, true);
        if (!s) continue;
        s->lead_ms = (f32)(((f64)v.peak_at - (f64)f0) * ms);
        s->onset_ms = (f32)(((f64)v.onset - (f64)f0) * ms);
        s->amp = v.peak;
        s->fresh = true;
    }
    if (rf && r->refeed) r->fed = 0, r->refeed = false;
    for (; rf && r->fed < r->nsnd; r->fed++) {
        const RfaSound *s = &r->snd[r->fed];
        // (blob: the contact goes as many ticks before its target as the blob's anchor, from the tick's first frame, needs beyond the slack)
        const f32 lead = r->blob_mode ? rfaudio_blob_anchor(r, s->id) + RFA_SLOT_MS - r->blob_slack_ms : s->lead_ms;
        rhythmfight_set_sound(rf, s->id, lead, s->amp);
    }
}

static void save_blobs(const RfAudio *r)
{
    bool any = false;
    for (u32 i = 0; i < r->nblob; i++) any |= r->blob[i].fresh;
    char path[1024];
    if (!any || !blob_file(r, path, sizeof path)) return;
    char tmp[1100];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "# the rhythm fight's blob anchors (rfaudio.c; research/ui/rhythm_fight.md 13): id, plays, each play's anchors (ms after the sound's first voice starts: the attack, the loudest 0.5 ms), oldest first\n");
    for (u32 i = 0; i < r->nblob; i++) {
        const RfaBlob *b = &r->blob[i];
        fprintf(f, "%u %u", (unsigned)b->id, (unsigned)b->n);
        for (u32 k = 0; k < b->n; k++) fprintf(f, " %.2f %.2f", (double)b->a[(b->k - b->n + k) % RFA_BLOB_PLAYS], (double)b->p[(b->k - b->n + k) % RFA_BLOB_PLAYS]);
        fprintf(f, "\n");
    }
    fclose(f);
    rename(tmp, path);
}

static void save(const RfAudio *r)
{
    save_blobs(r);
    bool any = false;
    for (u32 i = 0; i < r->nsnd; i++) any |= r->snd[i].fresh;
    char path[1024];
    if (!any || !cache_file(r, path, sizeof path)) return;
    char tmp[1100];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "# the rhythm fight's Melee sound leads (rfaudio.c): id, peak ms after its tick's first frame, onset ms, peak amplitude\n");
    for (u32 i = 0; i < r->nsnd; i++) fprintf(f, "%u %.2f %.2f %.4f\n", (unsigned)r->snd[i].id, (double)r->snd[i].lead_ms, (double)r->snd[i].onset_ms, (double)r->snd[i].amp);
    fclose(f);
    rename(tmp, path);
}

static int cmp_f64(const void *x, const void *y) { const f64 p = *(const f64 *)x, q = *(const f64 *)y; return (p > q) - (p < q); }

static void stat_line(FILE *f, const char *what, f64 *v, u32 n)
{
    if (!n) return;
    qsort(v, n, sizeof *v, cmp_f64);
    f64 abs_sum = 0.0;
    u32 in5 = 0, in10 = 0;
    for (u32 i = 0; i < n; i++) abs_sum += fabs(v[i]), in5 += fabs(v[i]) <= 5.0, in10 += fabs(v[i]) <= 10.0;
    fprintf(f, "  %-7s vs the note: median %+.1f ms, mean |offset| %.1f ms, %u of %u within 5 ms, %u within 10 ms (range %+.1f..%+.1f)\n", what, n & 1 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]),
            abs_sum / n, (unsigned)in5, (unsigned)n, (unsigned)in10, v[0], v[n - 1]);
}

// Each exchange's NOTE (its target's tick + the shift: the tick the note's frame starts) against its blob sound (RfExchange.blob_sfx: the hit
// sound, else a dodge's swing; the first event of that id on its tick): the sound's anchor and loudest bin, measured alone (research/ui/rhythm_fight.md §13). $SM_RF_NOTES: a file
// of the notes' output frames for the waveform tools (frame, has a hit sound, contact tick, target tick, the sound's id, the contact's kind).
static void notes(RfAudio *r, RhythmFight *rf, FILE *f)
{
    u32 n = 0;
    const RfExchange *x = rhythmfight_exchanges(rf, &n);
    const f64 ms = 1000.0 / (f64)AU_RATE;
    const char *np = getenv("SM_RF_NOTES");
    FILE *nf = np && *np ? fopen(np, "w") : NULL;
    f64 *an = calloc(n + 1, sizeof *an), *pk = calloc(n + 1, sizeof *pk);
    u32 got = 0, voices = 0, voices_heard = 0, other = 0, other_heard = 0;
    f64 e_hit = 0.0, e_voice = 0.0, e_other = 0.0;
    fprintf(f, "rhythm-fight sound vs the notes (each note: its target's tick + %u; the hit sound's anchor and peak, measured alone, in ms after the note's first frame)\n", (unsigned)r->shift);
    for (u32 i = 0; i < n; i++) {
        if (x[i].offset == RF_NO_CONTACT || x[i].idle) continue;
        const u32 T = x[i].beat + r->shift, C = x[i].contact;
        if (T >= r->nticks || !r->tick_frame[T]) continue;
        const u64 note = r->tick_frame[T] - 1;
        const RfaEvent *he = NULL;
        for (u32 k = 0; k < r->nev && x[i].blob_sfx; k++)   // (the blob's sound: the hit sound, else a dodge's swing; rhythmfight_blob_pick)
            if (r->ev[k].tick == C + x[i].blob_dt && r->ev[k].id == x[i].blob_sfx) {
                he = &r->ev[k];
                break;
            }
        if (nf) fprintf(nf, "%llu %d %u %u %u %s\n", (unsigned long long)note, he != NULL, (unsigned)C, (unsigned)x[i].beat, (unsigned)x[i].blob_sfx, rhythmfight_kind_name(x[i].seen));
        if (he) e_hit += he->energy;
        if (!he || !he->audible) continue;
        an[got] = ((f64)he->anchor - (f64)note) * ms, pk[got] = ((f64)he->peak - (f64)note) * ms;
        if (getenv("RFA_DEBUG")) fprintf(f, "    note %u tick %u: sfx %u anchor %+.1f peak %+.1f (start %+.1f)\n", (unsigned)i, (unsigned)T, (unsigned)he->id, an[got], pk[got], ((f64)he->start - (f64)note) * ms);
        got++;
    }
    for (u32 k = 0; k < r->nev; k++) {   // the voice lines and the other sounds: how many were heard at all
        const RfaEvent *e = &r->ev[k];
        if (!e->done) continue;
        if (e->flags & RFA_F_VOICE) voices++, voices_heard += e->audible, e_voice += e->energy;
        else other++, other_heard += e->audible, e_other += e->energy;
    }
    e_other -= e_hit;   // (the hit sounds are among the others)
    stat_line(f, "anchor", an, got);
    stat_line(f, "peak", pk, got);
    fprintf(f, "  game sounds heard: %u of %u voice lines, %u of %u others (the hit sounds among them)\n", (unsigned)voices_heard, (unsigned)voices, (unsigned)other_heard, (unsigned)other);
    const f64 et = e_hit + e_voice + e_other;
    if (et > 0.0)
        fprintf(f, "  the game sounds' energy (each sound's first 300 ms): the notes' hit sounds %.1f %%, voice lines %.1f %%, every other sound %.1f %%\n", 100.0 * e_hit / et, 100.0 * e_voice / et,
                100.0 * e_other / et);
    free(an), free(pk);
    if (nf) fclose(nf);
}

void rfaudio_finish(RfAudio *r, RhythmFight *rf, FILE *f)
{
    if (!r->on) return;
    rfaudio_tick(r, NULL, NULL, 0xFFFFFFF0u);   // (every sound that played)
    u32 n = 0;
    const RfExchange *x = rhythmfight_exchanges(rf, &n);
    const f64 ms = 1000.0 / (f64)AU_RATE;
    fprintf(f, "rhythm-fight sound: each exchange's hit sound (the loudest game sound started at its contact tick) against its beat's click (ms after the click's first frame)\n");
    fprintf(f, "  #    beat   contact kind        sfx      onset    peak   onset->peak\n");
    f64 sum = 0.0, sum_abs = 0.0, worst = 0.0;
    u32 got = 0;
    for (u32 i = 0; i < n; i++) {
        if (x[i].offset == RF_NO_CONTACT || x[i].seen == RFK_SPOT || x[i].seen == RFK_ROLL || x[i].seen == RFK_COUNT) continue;   // (a dodge has no hit sound)
        const u32 B = x[i].beat, C = x[i].contact;
        if (B >= r->nticks || !r->tick_frame[B]) continue;
        const u64 click = r->tick_frame[B] - 1;
        RfaVoice bv, *best = NULL;
        const RfaEvent *be = NULL;
        for (u32 k = 0; k < r->nev; k++) {
            const RfaEvent *e = &r->ev[k];
            RfaVoice v;
            if (e->tick != C || C >= r->nticks || !r->tick_frame[C] || !voice_of(r, e->cause, r->tick_frame[C] - 1, &v)) continue;
            if (!best || v.peak > best->peak) bv = v, best = &bv, be = e;
            if (getenv("RFA_DEBUG"))
                for (u32 q = 0; q < r->nvo; q++)
                    if (r->vo[q].cause == e->cause)
                        fprintf(f, "    (tick %u id %u cause %u: voice order %llu first %+lld onset %+lld peak %+lld amp %.3f)\n", (unsigned)C, (unsigned)e->id, (unsigned)e->cause,
                                (unsigned long long)r->vo[q].order, (long long)r->vo[q].first - (long long)(r->tick_frame[C] - 1), (long long)r->vo[q].onset - (long long)(r->tick_frame[C] - 1),
                                (long long)r->vo[q].peak_at - (long long)(r->tick_frame[C] - 1), (double)r->vo[q].peak);
        }
        if (!best) {
            fprintf(f, "  %-4u %-6u %-7u %-11s (no sound at the contact)\n", (unsigned)i, (unsigned)B, (unsigned)C, rhythmfight_kind_name(x[i].seen));
            continue;
        }
        const f64 on = ((f64)best->onset - (f64)click) * ms, pk = ((f64)best->peak_at - (f64)click) * ms;
        fprintf(f, "  %-4u %-6u %-7u %-11s %-8u %+6.1f  %+6.1f   %6.1f\n", (unsigned)i, (unsigned)B, (unsigned)C, rhythmfight_kind_name(x[i].seen), (unsigned)be->id, on, pk, pk - on);
        rhythmfight_note_peak(rf, B, (f32)pk, be->id);
        sum += pk, sum_abs += fabs(pk), got++;
        if (fabs(pk) > worst) worst = fabs(pk);
    }
    if (got) fprintf(f, "  %u hit sounds: the peak %+.1f ms from the click on average (mean |offset| %.1f ms, largest %.1f ms; a tick is 16.7 ms)\n", (unsigned)got, sum / got, sum_abs / got, worst);
    notes(r, rf, f);
    save(r);
}

void rfaudio_free(RfAudio *r)
{
    free(r->ev);
    free(r->vo);
    free(r->tick_frame);
    free(r->pool);
    free(r->pool_owner);
    memset(r, 0, sizeof *r);
}
