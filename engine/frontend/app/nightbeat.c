// nightbeat.c — see nightbeat.h.
#include "nightbeat.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "rhythm_beats.h"
#include "sm_path.h"
#include "ui/results_pool.h"

#define TICK_MS (1000.0 / 60.0)
#define JINGLE_TICK 1   // (audio.c NV_JINGLE_AT: the jingle starts at results tick 1)
#define DETECT_CACHE 8

static NbSong *s_cur;                 // the playing song's beats (NULL: none), a copy
static NbSong *s_det[DETECT_CACHE];   // songs detected this run (not written)
static s32 s_det_next;
static s32 s_logged[NB_KEYS];

const char *nightbeat_dir(void)
{
    static char b[1100];
    char d[1024];
    snprintf(b, sizeof b, "%s/beats", sm_night_path("victory/night", d, sizeof d));   // (the night pack's: sm_path.h)
    return b;
}

static void file_of(const char *ref, char *out, size_t n)
{
    char safe[NB_REF_MAX];
    snprintf(safe, sizeof safe, "%s", ref);
    for (char *c = safe; *c; c++)
        if (*c == ':' || *c == '/' || *c == '\\') *c = '_';
    snprintf(out, n, "%s/%s.toml", nightbeat_dir(), safe);
}

bool nightbeat_has_file(const char *ref)
{
    char p[1400];
    file_of(ref, p, sizeof p);
    SDL_PathInfo pi;
    return SDL_GetPathInfo(p, &pi);
}

bool nightbeat_remove(const char *ref)
{
    char p[1400];
    file_of(ref, p, sizeof p);
    return SDL_RemovePath(p);
}

static s32 parse_nums(const char *l, f64 *out, s32 max)
{
    const char *b = strchr(l, '[');
    s32 n = 0;
    if (!b) return 0;
    for (const char *p = b + 1; *p && *p != ']' && n < max;) {
        char *e;
        const f64 v = strtod(p, &e);
        if (e == p) p++;
        else out[n++] = v, p = e;
    }
    return n;
}

bool nightbeat_load(const char *ref, NbSong *out)
{
    char p[1400];
    file_of(ref, p, sizeof p);
    size_t len = 0;
    char *t = (char *)SDL_LoadFile(p, &len);
    if (!t) return false;
    memset(out, 0, sizeof *out);
    snprintf(out->ref, sizeof out->ref, "%s", ref);
    static f64 cues[NB_MAX];
    s32 nc = 0;
    for (char *l = t; l && *l;) {
        char *nl = strchr(l, '\n');
        if (nl) *nl = 0;
        if (!strncmp(l, "bpm", 3)) out->bpm = atof(strchr(l, '=') ? strchr(l, '=') + 1 : "0");
        else if (!strncmp(l, "offset_ms", 9)) out->offset_ms = atof(strchr(l, '=') ? strchr(l, '=') + 1 : "0");
        else if (!strncmp(l, "length_ms", 9)) out->length_ms = atof(strchr(l, '=') ? strchr(l, '=') + 1 : "0");
        else if (!strncmp(l, "beats", 5)) out->n = parse_nums(l, out->ms, NB_MAX);
        else if (!strncmp(l, "cues", 4)) nc = parse_nums(l, cues, NB_MAX);
        l = nl ? nl + 1 : NULL;
    }
    SDL_free(t);
    for (s32 i = 0; i < nc; i++)
        if (cues[i] >= 0 && cues[i] < out->n) out->cue[(s32)cues[i]] = 1;
    for (s32 i = 1; i < out->n; i++)
        if (out->ms[i] < out->ms[i - 1]) out->ms[i] = out->ms[i - 1];   // (hand-edited out of order: kept ascending)
    out->from_file = true;
    return true;
}

bool nightbeat_save(const NbSong *s)
{
    SDL_CreateDirectory(nightbeat_dir());
    char p[1400];
    file_of(s->ref, p, sizeof p);
    size_t cap = 256 + (size_t)s->n * 24;
    char *b = malloc(cap), *w = b;
    if (!b) return false;
    w += snprintf(w, cap, "# beats of %s (night victory screen, FRONTEND §3.10): changes may land on the cues (indices into beats)\n", s->ref);
    w += snprintf(w, cap - (size_t)(w - b), "ref = \"%s\"\nbpm = %.3f\noffset_ms = %.2f\nlength_ms = %.1f\nbeats = [", s->ref, s->bpm, s->offset_ms, s->length_ms);
    for (s32 i = 0; i < s->n; i++) w += snprintf(w, cap - (size_t)(w - b), "%s%.1f", i ? ", " : "", s->ms[i]);
    w += snprintf(w, cap - (size_t)(w - b), "]\ncues = [");
    bool first = true;
    for (s32 i = 0; i < s->n; i++)
        if (s->cue[i]) w += snprintf(w, cap - (size_t)(w - b), "%s%d", first ? "" : ", ", i), first = false;
    w += snprintf(w, cap - (size_t)(w - b), "]\n");
    const bool ok = SDL_SaveFile(p, b, (size_t)(w - b));
    free(b);
    if (ok) SDL_Log("nightbeat: saved %s (%d beats)", p, s->n);
    return ok;
}

void nightbeat_recount(NbSong *s)
{
    s->offset_ms = s->n ? s->ms[0] : 0.0;
    s->bpm = s->n >= 2 && s->ms[s->n - 1] > s->ms[0] ? 60000.0 * (s->n - 1) / (s->ms[s->n - 1] - s->ms[0]) : 0.0;
}

void nightbeat_cues_every(NbSong *s, s32 per_bar, s32 phase)
{
    memset(s->cue, 0, sizeof s->cue);
    if (per_bar <= 0) return;
    for (s32 i = ((phase % per_bar) + per_bar) % per_bar; i < s->n; i += per_bar) s->cue[i] = 1;
}

bool nightbeat_detect(const s16 *pcm, u32 frames, u32 channels, u32 rate, NbSong *out)
{
    RhOnsets o;
    if (!rh_onsets(pcm, frames, channels, rate, &o)) return false;
    const f64 period = rh_tempo_period(&o);
    char ref[NB_REF_MAX];
    snprintf(ref, sizeof ref, "%s", out->ref);
    memset(out, 0, sizeof *out);
    snprintf(out->ref, sizeof out->ref, "%s", ref);
    out->n = period > 0.0 ? rh_track_beats(&o, period, out->ms, NB_MAX) : 0;
    if (out->n < 4) {
        rh_onsets_free(&o);
        out->n = 0;
        return false;
    }
    out->length_ms = rate ? frames * 1000.0 / rate : 0.0;
    nightbeat_recount(out);
    // the bar's downbeat: of the four phases of a 4-beat bar, the one whose beats sit on the strongest attacks
    f64 sum[4] = { 0, 0, 0, 0 };
    for (s32 i = 0; i < out->n; i++) {
        f32 st = 0.0F;
        rh_onset_peak(&o, out->ms[i], 25.0, &st);
        sum[i & 3] += st;
    }
    s32 ph = 0;
    for (s32 k = 1; k < 4; k++)
        if (sum[k] > sum[ph]) ph = k;
    nightbeat_cues_every(out, 4, ph);
    rh_onsets_free(&o);
    return true;
}

// --- the playing song ----------------------------------------------------------------------------------------------------------------

static void log_beats(const NbSong *s)
{
    char b[400] = "";
    size_t w = 0;
    for (s32 i = 0; i < s->n && i < 24 && w + 24 < sizeof b; i++) w += (size_t)snprintf(b + w, sizeof b - w, "%s%.0f%s", i ? " " : "", s->ms[i], s->cue[i] ? "*" : "");
    SDL_Log("nightbeat: %s: %d beats, %.1f bpm, first at %.0f ms (%s); beats in ms (* cue): %s%s", s->ref, s->n, s->bpm, s->offset_ms,
            s->from_file ? "sidecar" : "detected, unsaved", b, s->n > 24 ? " ..." : "");
}

void nightbeat_set_song(const char *ref, const s16 *pcm, u32 frames, u32 channels, u32 rate)
{
    free(s_cur);
    s_cur = NULL;
    memset(s_logged, 0, sizeof s_logged);
    results_night_warp(NULL);
    if (!ref || !ref[0]) return;
    NbSong *s = calloc(1, sizeof *s);
    if (!s) return;
    bool ok = nightbeat_load(ref, s);
    if (!ok) {
        for (s32 i = 0; i < DETECT_CACHE && !ok; i++)
            if (s_det[i] && !strcmp(s_det[i]->ref, ref)) *s = *s_det[i], ok = true;
        if (!ok && pcm) {
            snprintf(s->ref, sizeof s->ref, "%s", ref);
            if (nightbeat_detect(pcm, frames, channels, rate, s)) {
                ok = true;
                NbSong **slot = &s_det[s_det_next++ % DETECT_CACHE];
                free(*slot);
                *slot = malloc(sizeof **slot);
                if (*slot) **slot = *s;
            }
        }
    }
    if (!ok || s->n < 2) {
        free(s);
        SDL_Log("nightbeat: %s: no beats (the cuts keep their timing)", ref);
        return;
    }
    s_cur = s;
    log_beats(s);
    results_night_warp(nightbeat_picture_t);
}

void nightbeat_invalidate(const char *ref)
{
    for (s32 i = 0; i < DETECT_CACHE; i++)
        if (s_det[i] && !strcmp(s_det[i]->ref, ref)) free(s_det[i]), s_det[i] = NULL;
    if (s_cur && !strcmp(s_cur->ref, ref)) {
        NbSong *n = calloc(1, sizeof *n);
        if (n && nightbeat_load(ref, n)) free(s_cur), s_cur = n;
        else free(n);
    }
}

bool nightbeat_have(void) { return s_cur && s_cur->n >= 2; }
f64 nightbeat_song_ms(u32 t) { return ((f64)t - JINGLE_TICK) * TICK_MS; }

// The beat (a cue first) nearest to a song time within [lo, hi]: its index, or -1.
static s32 nearest(f64 ms, f64 lo, f64 hi, bool cues_only)
{
    s32 best = -1;
    for (s32 i = 0; i < s_cur->n; i++) {
        if (s_cur->ms[i] < lo || s_cur->ms[i] > hi || (cues_only && !s_cur->cue[i])) continue;
        if (best < 0 || fabs(s_cur->ms[i] - ms) < fabs(s_cur->ms[best] - ms)) best = i;
    }
    return best;
}

f32 nightbeat_warp(s32 key, f32 t, const f32 *durs, s32 n)
{
    if (!nightbeat_have() || t <= 0.0F || n <= 0) return t;
    f64 pos = 0.0, base = 0.0;   // (real ticks, content ticks at the segment's start)
    for (s32 i = 0; i < 4096; i++) {
        const f64 d = durs[i % n] >= 1.0F ? durs[i % n] : 1.0;
        const f64 nom = pos + d;
        f64 end = nom;
        s32 bi = -1;
        const f64 ms = nightbeat_song_ms((u32)nom + 0u) + (nom - floor(nom)) * TICK_MS;
        const f64 lo = ms - 0.25 * d * TICK_MS, hi = ms + 0.4 * d * TICK_MS;
        bool cue = true;
        if ((bi = nearest(ms, lo, hi, true)) < 0) bi = nearest(ms, lo, hi, false), cue = false;
        if (bi >= 0) {
            end = floor(s_cur->ms[bi] / TICK_MS + 0.5) + JINGLE_TICK;
            if (end < pos + 1.0) end = nom;
        }
        if (i >= s_logged[key] && key < NB_KEYS) {
            s_logged[key] = i + 1;
            static const char *const kn[NB_KEYS] = { "picture", "scenes", "windows" };
            if (i < 16)
                SDL_Log("nightbeat: %s cut %d: nominal results tick %.0f (song %.0f ms) -> tick %.0f (song %.0f ms)%s", kn[key], i + 1, nom, ms, end,
                        nightbeat_song_ms((u32)end), bi < 0 ? ", no beat in reach" : cue ? ", cue" : ", beat");
        }
        if ((f64)t < end) {
            const f64 c = base + ((f64)t - pos) * d / (end - pos);
            return (f32)(c < 1.0 ? 1.0 : c);
        }
        base += d, pos = end;
    }
    return (f32)(base + ((f64)t - pos));
}

u32 nightbeat_picture_t(u32 t)
{
    static const f32 hold[1] = { 180.0F };   // (VICTORY_FRAME_HOLD_TICKS: killframe.h)
    return (u32)nightbeat_warp(NB_KEY_PICTURE, (f32)t, hold, 1);
}
