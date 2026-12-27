// rhythm_take.c — the rhythm mode's hits and takes: see rhythm_take.h.
#include "rhythm_take.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *rh_lane_name(s32 l)
{
    static const char *const n[RH_LANES] = { "A", "B", "X", "Y", "L", "R", "Z", "STICK", "CSTICK", "DPAD" };
    return l >= 0 && l < RH_LANES ? n[l] : "?";
}

// --- the tunables ------------------------------------------------------------------------------------------------------------------

RhStickCfg rh_stick_default(void)
{
    return (RhStickCfg){ .travel = 0.45F, .neutral = 0.35F, .rest_ms = 50.0F, .rest_radius = 0.08F, .reverse = 0.25F, .trigger = 80.0F, .dpad_merge_ms = RH_DPAD_PAD_MS,
                         .hold_angle = 25.0F, .hold_min = 0.5F, .play_hold_angle = 40.0F, .play_hold_min = 0.35F, .hold_link_ms = 100.0F };
}

static const struct { const char *key; size_t off; } kKeys[] = {
    { "travel", offsetof(RhStickCfg, travel) },           { "neutral", offsetof(RhStickCfg, neutral) },
    { "rest_ms", offsetof(RhStickCfg, rest_ms) },         { "rest_radius", offsetof(RhStickCfg, rest_radius) },
    { "reverse", offsetof(RhStickCfg, reverse) },         { "trigger", offsetof(RhStickCfg, trigger) },
    { "dpad_merge_ms", offsetof(RhStickCfg, dpad_merge_ms) },
    { "hold_angle", offsetof(RhStickCfg, hold_angle) },   { "hold_min", offsetof(RhStickCfg, hold_min) },
    { "play_hold_angle", offsetof(RhStickCfg, play_hold_angle) }, { "play_hold_min", offsetof(RhStickCfg, play_hold_min) },
    { "hold_link_ms", offsetof(RhStickCfg, hold_link_ms) },
};

s32 rh_stick_apply(RhStickCfg *c, const char *text)
{
    s32 set = 0;
    for (const char *p = text; p && *p;) {
        const size_t n = strcspn(p, ",\n");
        char item[128];
        snprintf(item, sizeof item, "%.*s", (int)(n < sizeof item - 1 ? n : sizeof item - 1), p);
        p += n + (p[n] ? 1 : 0);
        char *h = strchr(item, '#');
        if (h) *h = 0;
        char *eq = strchr(item, '=');
        if (!eq) continue;
        *eq = 0;
        char *k = item, *e = eq;
        while (isspace((unsigned char)*k)) k++;
        while (e > k && isspace((unsigned char)e[-1])) *--e = 0;
        char *end;
        const double v = strtod(eq + 1, &end);
        if (end == eq + 1) continue;
        for (size_t i = 0; i < sizeof kKeys / sizeof kKeys[0]; i++)
            if (!strcmp(k, kKeys[i].key)) *(f32 *)((char *)c + kKeys[i].off) = (f32)v, set++;
    }
    return set;
}

char *rh_stick_text(const RhStickCfg *c)
{
    char *t = malloc(2048);
    if (!t) return NULL;
    snprintf(t, 2048,
             "# The rhythm mode's hit feel (rhythm_take.h; FRONTEND.md \"The rhythm studio\"): distances in full stick throws, times in ms.\n"
             "travel = %.3f          # a stick hit: this far from where the motion started\n"
             "neutral = %.3f         # ... ending outside this circle (a return to the centre is never a hit)\n"
             "rest_ms = %.1f          # the stick rests when it moved less than rest_radius over rest_ms\n"
             "rest_radius = %.3f     # (the slowest motion that counts: rest_radius / rest_ms)\n"
             "reverse = %.3f         # turning back this far from the motion's farthest point starts a new motion\n"
             "trigger = %.0f            # L / R analog (0..255) that counts as a press\n"
             "dpad_merge_ms = %.1f    # the D-pad padding: a new D-pad direction this soon after the last D-pad hit is that hit\n"
             "hold_angle = %.1f       # a stick hold (recording): within this many degrees of where the flick settled ...\n"
             "hold_min = %.3f        # ... and at least this far out\n"
             "play_hold_angle = %.1f  # judging a stick hold: the same, looser\n"
             "play_hold_min = %.3f\n"
             "hold_link_ms = %.1f    # a stick hit this soon after the stick left its hold ends the hold there (gapless)\n",
             (double)c->travel, (double)c->neutral, (double)c->rest_ms, (double)c->rest_radius, (double)c->reverse, (double)c->trigger, (double)c->dpad_merge_ms,
             (double)c->hold_angle, (double)c->hold_min, (double)c->play_hold_angle, (double)c->play_hold_min, (double)c->hold_link_ms);
    return t;
}

RhStickCfg rh_stick_load(const char *path)
{
    RhStickCfg c = rh_stick_default();
    FILE *f = path ? fopen(path, "rb") : NULL;
    if (f) {
        char buf[4096];
        const size_t n = fread(buf, 1, sizeof buf - 1, f);
        buf[n] = 0;
        fclose(f);
        rh_stick_apply(&c, buf);
    }
    const char *e = getenv("SM_RH_STICK");
    if (e) rh_stick_apply(&c, e);
    return c;
}

// --- the detector ------------------------------------------------------------------------------------------------------------------

static f32 dist(f32 ax, f32 ay, f32 bx, f32 by)
{
    const f32 dx = ax - bx, dy = ay - by;
    return sqrtf(dx * dx + dy * dy);
}

// At rest at (x, y) at time `ms`: every kept sample back to the last one at or before ms - rest_ms (which held over the span's start) within
// rest_radius of it. `from` 1 skips the newest kept sample (the one being judged); 0 judges a place held since the newest.
static bool at_rest(const RhStickState *s, const RhStickCfg *c, f32 x, f32 y, f64 ms, s32 from)
{
    for (s32 k = from; k < s->hn; k++) {
        const s32 i = (s->hi - 1 - k + 2 * RH_HIST) % RH_HIST;
        if (dist(s->hx[i], s->hy[i], x, y) > c->rest_radius) return false;
        if (s->ht[i] <= ms - (f64)c->rest_ms) return true;
    }
    return false;   // (not enough history yet)
}

bool rh_stick_feed_held(RhStickState *s, const RhStickCfg *c, f32 x, f32 y, f64 ms, bool first, bool held)
{
    if (first) memset(s, 0, sizeof *s);
    s->rested = s->turned = false;
    if (!first && held && s->hn) {   // the place held since the last sample, judged now, before the move: a rest there starts the motion there
        const s32 i = (s->hi - 1 + RH_HIST) % RH_HIST;
        const f32 hx = s->hx[i], hy = s->hy[i];
        if (ms > s->ht[i] && (hx != x || hy != y) && at_rest(s, c, hx, hy, ms, 0)) {
            s->ax = s->fx = hx, s->ay = s->fy = hy;
            s->fired = false;
        }
    }
    s->hx[s->hi] = x, s->hy[s->hi] = y, s->ht[s->hi] = ms;
    s->hi = (s->hi + 1) % RH_HIST;
    if (s->hn < RH_HIST) s->hn++;
    if (first || at_rest(s, c, x, y, ms, 1)) {   // the motion's start follows a resting stick
        s->ax = s->fx = x, s->ay = s->fy = y;
        s->fired = false;
        s->rested = !first;
        return false;
    }
    const f32 d = dist(x, y, s->ax, s->ay);
    if (d > dist(s->fx, s->fy, s->ax, s->ay)) s->fx = x, s->fy = y;
    else if (dist(x, y, s->fx, s->fy) >= c->reverse) {   // turned back: a new motion from the farthest point
        s->ax = s->fx, s->ay = s->fy;
        s->fx = x, s->fy = y;
        s->fired = false;
        s->turned = true;
    }
    if (s->fired) return false;
    const f32 mx = x - s->ax, my = y - s->ay;
    const bool outward = x * mx + y * my > 0.0F;   // (moving away from the centre where it is)
    if (dist(x, y, s->ax, s->ay) >= c->travel && sqrtf(x * x + y * y) >= c->neutral && outward) {
        s->fired = true;
        return true;
    }
    return false;
}

// Within the hold's tolerance: at least `minr` out and within `cos_tol` (the cosine of the angle) of the hold's direction (rx, ry: a unit vector).
static bool in_hold(const RhStickState *s, f32 x, f32 y, f32 minr, f32 cos_tol)
{
    const f32 r = sqrtf(x * x + y * y);
    return r >= minr && r > 0.0F && (x * s->rx + y * s->ry) >= cos_tol * r;
}

// A stick's hold after this sample (rhythm_take.h "Stick holds"): true when it ended, at *end. `hit`: this sample is a hit of the stick.
static bool stick_hold(RhStickState *s, const RhStickCfg *c, bool judging, f32 x, f32 y, f64 ms, bool hit, f64 *end)
{
    const f32 deg = judging ? c->play_hold_angle : c->hold_angle, minr = judging ? c->play_hold_min : c->hold_min;
    const f32 cos_tol = cosf(deg * 0.017453292F);
    const f32 r = sqrtf(x * x + y * y);
    if (hit) {   // a new hit ends the hold before it here (a flick on from the held place, left in the link window or still inside): gapless
        bool ended = false;
        if (s->hphase != RH_SH_NONE) ended = true, *end = s->hphase == RH_SH_LEFT && ms - s->hleft > (f64)c->hold_link_ms ? s->hleft : ms;
        s->hphase = RH_SH_SETTLE, s->ht0 = ms;
        s->rx = r > 0.0F ? x / r : 1.0F, s->ry = r > 0.0F ? y / r : 0.0F;
        return ended;
    }
    switch (s->hphase) {
    case RH_SH_SETTLE:
        if (r < c->neutral || s->turned) {   // sprung back while settling: a flick let go (a tap)
            s->hphase = RH_SH_NONE, *end = ms;
            return true;
        }
        if (r > 0.0F) s->rx = x / r, s->ry = y / r;   // (the direction follows it until it settles)
        if (s->rested || ms - s->ht0 >= RH_STICK_SETTLE_MS) {   // settled: held from here, or already outside (resting under hold_min: ended)
            if (in_hold(s, x, y, minr, cos_tol)) s->hphase = RH_SH_HOLD;
            else {
                s->hphase = RH_SH_NONE, *end = ms;
                return true;
            }
        }
        return false;
    case RH_SH_HOLD:
        if (!in_hold(s, x, y, minr, cos_tol)) s->hphase = RH_SH_LEFT, s->hleft = ms;
        return false;
    case RH_SH_LEFT:
        if (in_hold(s, x, y, minr, cos_tol)) s->hphase = RH_SH_HOLD;   // (back inside before anything else: it goes on)
        else if (s->rested || ms - s->hleft > (f64)c->hold_link_ms) {   // (rested outside, or no hit came in time: it ended where it left)
            s->hphase = RH_SH_NONE, *end = s->hleft;
            return true;
        }
        return false;
    default: return false;
    }
}

void rh_detect_init(RhDetect *d, const RhStickCfg *cfg)
{
    memset(d, 0, sizeof *d);
    d->cfg = cfg ? *cfg : rh_stick_default();
    d->dpad_t = -1e18;
    d->dpad_note = RH_MS_NONE;
    for (s32 l = 0; l < RH_LANES; l++) d->hold_from[l] = RH_MS_NONE;
}

static f32 throw_of(s8 v) { return v <= -127 ? -1.0F : (f32)v / 127.0F; }

s32 rh_detect_feed(RhDetect *d, PadFrame cur, f64 ms, RhLaneHit out[RH_LANES])
{
    const bool first = !d->primed;
    if (!first && ms < d->last_ms) ms = d->last_ms;
    d->last_ms = ms;
    d->released = 0, d->dpad_merged = false;
    s32 n = 0;
#define HIT(l) (out[n].lane = (u8)(l), out[n].ms = ms, n++)
    const bool s0 = rh_stick_feed_held(&d->st[0], &d->cfg, throw_of(cur.sx), throw_of(cur.sy), ms, first, d->changes);
    const bool s1 = rh_stick_feed_held(&d->st[1], &d->cfg, throw_of(cur.cx), throw_of(cur.cy), ms, first, d->changes);
    for (s32 k = 0; k < 2 && !first; k++) {   // the sticks' holds: an end is a release of the stick's lane (before a hit in this sample)
        f64 end;
        const f32 x = throw_of(k ? cur.cx : cur.sx), y = throw_of(k ? cur.cy : cur.sy);
        if (stick_hold(&d->st[k], &d->cfg, d->judging, x, y, ms, k ? s1 : s0, &end)) d->released |= (u16)(1u << (k ? TTL_CSTICK : TTL_STICK)), d->stick_rel_ms[k] = end;
    }
    if (first) {
        d->primed = true;
        d->prev = cur;
        return 0;
    }
    const PadFrame p = d->prev;
    d->prev = cur;
    static const struct { u16 bit; u8 lane; } kB[] = { { PAD_A, TTL_A }, { PAD_B, TTL_B }, { PAD_X, TTL_X }, { PAD_Y, TTL_Y }, { PAD_Z, TTL_Z } };
    for (size_t i = 0; i < sizeof kB / sizeof kB[0]; i++)
        if ((cur.buttons & kB[i].bit) && !(p.buttons & kB[i].bit)) HIT(kB[i].lane);
    // a trigger is one press however it's pushed: the click when the analog wasn't already past the threshold, or the analog crossing it unclicked
    const f32 T = d->cfg.trigger;
    if (((cur.buttons & PAD_L) && !(p.buttons & PAD_L) && (f32)p.l < T) || ((f32)cur.l >= T && (f32)p.l < T && !(p.buttons & PAD_L))) HIT(TTL_L);
    if (((cur.buttons & PAD_R) && !(p.buttons & PAD_R) && (f32)p.r < T) || ((f32)cur.r >= T && (f32)p.r < T && !(p.buttons & PAD_R))) HIT(TTL_R);
    if (s0) HIT(TTL_STICK);
    if (s1) HIT(TTL_CSTICK);
    const u16 DP = PAD_DUP | PAD_DDOWN | PAD_DLEFT | PAD_DRIGHT;
    const u16 newly = (u16)(cur.buttons & DP & ~p.buttons);
    if (newly && ms - d->dpad_t >= (f64)d->cfg.dpad_merge_ms) {   // (within the padding of the last D-pad hit, held or released since: that hit)
        HIT(TTL_DPAD);
        d->dpad_t = ms;
    } else if (newly)
        d->dpad_merged = true;
    for (s32 l = 0; l < RH_LANES; l++)
        if (rh_lane_holdable(l) && rh_lane_held(p, l, &d->cfg) && !rh_lane_held(cur, l, &d->cfg)) d->released |= (u16)(1u << l);
#undef HIT
    return n;
}

static void hold_close(RhTake *t, RhDetect *d, s32 l, f64 end);

bool rh_detect_idle(RhDetect *d, f64 ms)
{
    d->released = 0, d->dpad_merged = false;
    if (!d->primed) return false;
    for (s32 k = 0; k < 2; k++) {
        RhStickState *s = &d->st[k];
        if (s->hphase == RH_SH_LEFT && ms - s->hleft > (f64)d->cfg.hold_link_ms)
            s->hphase = RH_SH_NONE, d->released |= (u16)(1u << (k ? TTL_CSTICK : TTL_STICK)), d->stick_rel_ms[k] = s->hleft;
    }
    return d->released != 0;
}

s32 rh_take_idle(RhTake *t, RhDetect *d, f64 ms, f64 (*song)(void *u, f64 ms), void *u)
{
    if (!rh_detect_idle(d, ms)) return 0;
    for (s32 l = 0; t && l < RH_LANES; l++)
        if (RH_MS_SET(d->hold_from[l]) && (d->released & (1u << l))) hold_close(t, d, l, song(u, rh_detect_release_ms(d, l)));
    return 1;
}

f64 rh_detect_release_ms(const RhDetect *d, s32 lane) { return lane == TTL_STICK ? d->stick_rel_ms[0] : lane == TTL_CSTICK ? d->stick_rel_ms[1] : d->last_ms; }

// --- takes -------------------------------------------------------------------------------------------------------------------------

void rh_take_free(RhTake *t)
{
    free(t->note);
    memset(t, 0, sizeof *t);
}

bool rh_take_add(RhTake *t, f64 ms, u8 lane) { return rh_take_add_hold(t, ms, lane, 0.0); }

bool rh_take_add_hold(RhTake *t, f64 ms, u8 lane, f64 hold_ms)
{
    if (t->n >= t->cap) {
        const s32 nc = t->cap ? t->cap * 2 : 256;
        RhTakeNote *nn = realloc(t->note, (size_t)nc * sizeof *nn);
        if (!nn) return false;
        t->note = nn, t->cap = nc;
    }
    s32 i = t->n++;
    for (; i > 0 && (t->note[i - 1].ms > ms || (t->note[i - 1].ms == ms && t->note[i - 1].lane > lane)); i--) t->note[i] = t->note[i - 1];
    t->note[i] = (RhTakeNote){ ms, lane, hold_ms > 0.0 ? hold_ms : 0.0 };
    return true;
}

static int note_cmp(const void *a, const void *b)
{
    const RhTakeNote *x = a, *y = b;
    return x->ms < y->ms ? -1 : x->ms > y->ms ? 1 : (int)x->lane - (int)y->lane;
}

s32 rh_lane_parse(const char *name);   // (rhythm_chart.c)

int rh_take_parse(RhTake *t, const char *text, char *err, size_t errlen)
{
    rh_take_free(t);
    t->speed = 1.0F;
    s32 line = 0;
    bool in_notes = false;
    for (const char *p = text; *p;) {
        const size_t n = strcspn(p, "\n");
        char l[512];
        snprintf(l, sizeof l, "%.*s", (int)(n < sizeof l - 1 ? n : sizeof l - 1), p);
        p += n + (p[n] ? 1 : 0);
        line++;
        // strings first (a '#' inside one is not a comment), then the comment
        char *s = l;
        while (isspace((unsigned char)*s)) s++;
        if (!*s || *s == '#') continue;
        char *v = s;
        if (!in_notes) {
            char *eq = strchr(s, '=');
            if (!eq) return snprintf(err, errlen, "line %d: not key = value", (int)line), -1;
            *eq = 0;
            char *k = s, *e = eq;
            while (e > k && isspace((unsigned char)e[-1])) *--e = 0;
            v = eq + 1;
            while (isspace((unsigned char)*v)) v++;
            if (!strcmp(k, "notes")) {
                if (*v != '[') return snprintf(err, errlen, "line %d: notes isn't an array", (int)line), -1;
                in_notes = true, v++;
            } else {
                char val[256];
                if (*v == '"') {
                    char *q = strchr(v + 1, '"');
                    snprintf(val, sizeof val, "%.*s", (int)(q ? q - v - 1 : (long)strlen(v + 1)), v + 1);
                } else {
                    snprintf(val, sizeof val, "%s", v);
                    char *h = strchr(val, '#');
                    if (h) *h = 0;
                }
                if (!strcmp(k, "take")) t->id = atoi(val);
                else if (!strcmp(k, "speed")) t->speed = (f32)atof(val);
                else if (!strcmp(k, "latency_ms")) t->latency_ms = (f32)atof(val);
                else if (!strcmp(k, "date")) snprintf(t->date, sizeof t->date, "%s", val);
                else if (!strcmp(k, "timing")) snprintf(t->timing, sizeof t->timing, "%s", val);
                // (format, song and anything later: read past)
                continue;
            }
        }
        // inside notes = [ ... ]: "MS LANE" strings, up to the closing bracket
        for (char *q = v; *q;) {
            while (isspace((unsigned char)*q) || *q == ',') q++;
            if (!*q || *q == '#') break;
            if (*q == ']') {
                in_notes = false;
                break;
            }
            if (*q != '"') return snprintf(err, errlen, "line %d: a note is a string \"MS LANE\"", (int)line), -1;
            char *z = strchr(q + 1, '"');
            if (!z) return snprintf(err, errlen, "line %d: an unclosed string", (int)line), -1;
            *z = 0;
            char tm[48] = "", ln[16] = "", hd[48] = "";
            if (sscanf(q + 1, " %47s %15s %47s", tm, ln, hd) < 2) return snprintf(err, errlen, "line %d: note \"%s\" isn't \"MS LANE [HOLD_MS]\"", (int)line, q + 1), -1;
            const s32 lane = rh_lane_parse(ln);
            if (lane < 0) return snprintf(err, errlen, "line %d: unknown lane %s", (int)line, ln), -1;
            const f64 hold = hd[0] ? atof(hd) : 0.0;   // (optional: older takes have none)
            if (!rh_take_add_hold(t, atof(tm), (u8)lane, hold)) return snprintf(err, errlen, "out of memory"), -1;
            q = z + 1;
        }
    }
    if (in_notes) return snprintf(err, errlen, "notes = [ isn't closed"), -1;
    return 0;
}

char *rh_take_text(const RhTake *t)
{
    const size_t cap = 512 + (size_t)t->n * 40;
    char *o = malloc(cap);
    if (!o) return NULL;
    size_t k = (size_t)snprintf(o, cap,
                                "# A take: hits recorded playing along in the rhythm studio, in song ms (FRONTEND.md \"The rhythm studio\").\n"
                                "format = 1\ntake = %d\nspeed = %.2f\nlatency_ms = %.1f\ndate = \"%s\"\n%s%s%snotes = [",
                                (int)t->id, (double)t->speed, (double)t->latency_ms, t->date, t->timing[0] ? "timing = \"" : "", t->timing,
                                t->timing[0] ? "\"\n" : "");
    for (s32 i = 0; i < t->n; i++) {
        char hold[32] = "";
        if (t->note[i].hold_ms > 0.0) snprintf(hold, sizeof hold, " %.1f", t->note[i].hold_ms);   // (the hold, song ms: optional)
        k += (size_t)snprintf(o + k, cap - k, "%s\"%.1f %s%s\"%s", i % 6 ? " " : "\n  ", t->note[i].ms, rh_lane_name(t->note[i].lane), hold, i + 1 < t->n ? "," : "");
    }
    snprintf(o + k, cap - k, "\n]\n");
    return o;
}

f64 rh_take_song_ms(f64 clock_ms, f32 latency_ms, f32 speed) { return clock_ms - (f64)latency_ms * (f64)speed; }
f64 rh_take_clock(f64 from, f64 t0, f32 speed, f64 t) { return from + (t - t0) * (f64)speed; }

f64 rh_lead_start(f64 from, f64 lead_ms)
{
    if (lead_ms < 0.0) lead_ms = 0.0;
    if (fabs(from) <= 0.5) return -lead_ms;
    return from < -lead_ms ? -lead_ms : from;
}

u64 rh_lead_frames(f64 start_ms, f32 pitch, u32 rate)
{
    if (start_ms >= 0.0) return 0;
    return (u64)llround(-start_ms / 1000.0 * (f64)rate / (f64)(pitch > 0.0F ? pitch : 1.0F));
}

f64 rh_lead_parse(const char *text)
{
    f64 v = RH_LEAD_MS;
    for (const char *p = text; p && *p;) {
        const size_t n = strcspn(p, "\n");
        f64 x;
        char l[160];
        snprintf(l, sizeof l, "%.*s", (int)(n < sizeof l - 1 ? n : sizeof l - 1), p);
        if (sscanf(l, " lead_in_ms = %lf", &x) == 1) v = x;
        p += n + (p[n] ? 1 : 0);
    }
    return v < 0.0 ? 0.0 : v > RH_LEAD_MAX_MS ? RH_LEAD_MAX_MS : v;
}

bool rh_latency_parse(const char *text, f32 *out)
{
    bool got = false;
    for (const char *p = text; p && *p;) {
        const size_t n = strcspn(p, "\n");
        f32 x;
        char l[160];
        snprintf(l, sizeof l, "%.*s", (int)(n < sizeof l - 1 ? n : sizeof l - 1), p);
        if (sscanf(l, " latency_ms = %f", &x) == 1 && x == x)
            *out = x < RH_LATENCY_MIN_MS ? RH_LATENCY_MIN_MS : x > RH_LATENCY_MAX_MS ? RH_LATENCY_MAX_MS : x, got = true;
        p += n + (p[n] ? 1 : 0);
    }
    return got;
}

// --- the song clock ----------------------------------------------------------------------------------------------------------------

void rh_clock_start(RhClock *c, f64 song_ms, u64 ns, f32 speed)
{
    memset(c, 0, sizeof *c);
    c->on = true;
    c->speed = speed > 0.0F ? speed : 1.0F;
    c->ns0 = ns;
    c->n = 0, c->next = 0;   // (the start is the line until the first reading; then the readings alone: the output's queue makes them lag it)
    c->tm = 0.0, c->hm = song_ms, c->rate = (f64)c->speed;
}

static f64 wall_ms(const RhClock *c, u64 ns) { return (f64)(s64)(ns - c->ns0) / 1e6; }

// The line through the readings: their mean, and the least-squares slope (with few readings, or past +-5 %, `speed`'s nearest).
static void clock_fit(RhClock *c)
{
    f64 tm = 0.0, hm = 0.0;
    for (s32 i = 0; i < c->n; i++) tm += c->t[i], hm += c->h[i];
    tm /= c->n, hm /= c->n;
    f64 rate = (f64)c->speed;
    if (c->n >= RH_CLOCK_MIN) {
        f64 sxy = 0.0, sxx = 0.0;
        for (s32 i = 0; i < c->n; i++) sxy += (c->t[i] - tm) * (c->h[i] - hm), sxx += (c->t[i] - tm) * (c->t[i] - tm);
        if (sxx > 0.0) rate = sxy / sxx;
        const f64 lo = (f64)c->speed * 0.95, hi = (f64)c->speed * 1.05;
        rate = rate < lo ? lo : rate > hi ? hi : rate;
    }
    c->tm = tm, c->hm = hm, c->rate = rate;
}

void rh_clock_observe(RhClock *c, f64 heard_ms, u64 ns)
{
    if (!c->on) {
        rh_clock_start(c, heard_ms, ns, 1.0F);
        return;
    }
    const f64 t = wall_ms(c, ns);
    if (t <= c->last_t || (c->n && t - c->last_t < RH_CLOCK_GAP_MS)) return;   // (a faster frame rate: one reading in RH_CLOCK_GAP_MS)
    if (fabs(heard_ms - (c->hm + (t - c->tm) * c->rate)) > RH_CLOCK_SNAP_MS) {   // a stall or a seek: the line starts again here
        rh_clock_start(c, heard_ms, ns, c->speed);
        return;
    }
    c->t[c->next] = t, c->h[c->next] = heard_ms;
    c->next = (c->next + 1) % RH_CLOCK_N;
    if (c->n < RH_CLOCK_N) c->n++;
    c->last_t = t;
    clock_fit(c);
}

f64 rh_clock_at(const RhClock *c, u64 ns)
{
    f64 t = wall_ms(c, ns);
    t = t < c->last_t - 200.0 ? c->last_t - 200.0 : t > c->last_t + 200.0 ? c->last_t + 200.0 : t;
    return c->hm + (t - c->tm) * c->rate;
}

bool rh_lane_holdable(s32 lane) { return lane >= 0 && lane < RH_LANES; }

bool rh_lane_held(PadFrame p, s32 lane, const RhStickCfg *cfg)
{
    const f32 T = cfg ? cfg->trigger : 80.0F;
    switch (lane) {
    case TTL_A: return (p.buttons & PAD_A) != 0;
    case TTL_B: return (p.buttons & PAD_B) != 0;
    case TTL_X: return (p.buttons & PAD_X) != 0;
    case TTL_Y: return (p.buttons & PAD_Y) != 0;
    case TTL_Z: return (p.buttons & PAD_Z) != 0;
    case TTL_L: return (p.buttons & PAD_L) || (f32)p.l >= T;
    case TTL_R: return (p.buttons & PAD_R) || (f32)p.r >= T;
    case TTL_DPAD: return (p.buttons & (PAD_DUP | PAD_DDOWN | PAD_DLEFT | PAD_DRIGHT)) != 0;
    default: return false;
    }
}

// The open hold of lane l closed at song ms `end`: its note (the newest of that lane at its press's time) gets the hold.
static void hold_close(RhTake *t, RhDetect *d, s32 l, f64 end)
{
    const f64 from = d->hold_from[l];
    d->hold_from[l] = RH_MS_NONE;
    if (!t || !RH_MS_SET(from)) return;
    for (s32 i = t->n - 1; i >= 0; i--)
        if (t->note[i].lane == l && t->note[i].ms == from) {
            t->note[i].hold_ms = end > from ? end - from : 0.0;
            return;
        }
}

s32 rh_take_feed_at(RhTake *t, RhDetect *d, PadFrame pad, f64 ms, f64 (*song)(void *u, f64 ms), void *u, RhLaneHit out[RH_LANES])
{
    const s32 n = rh_detect_feed(d, pad, ms, out);
    if (t)   // releases first (a press lane's release and a new press can't share a sample; a stick hold's end comes before the hit that ended it)
        for (s32 l = 0; l < RH_LANES; l++)
            if (RH_MS_SET(d->hold_from[l]) && (d->released & (1u << l))) hold_close(t, d, l, song(u, rh_detect_release_ms(d, l)));
    // a D-pad direction merged by the padding after the D-pad was let go: its last note's hold goes on (closed again at the next release)
    if (t && d->dpad_merged && !RH_MS_SET(d->hold_from[TTL_DPAD]) && RH_MS_SET(d->dpad_note)) d->hold_from[TTL_DPAD] = d->dpad_note;
    for (s32 k = 0; t && song && k < n; k++) {
        const f64 s = song(u, out[k].ms);   // (its time: the sample's, or the newest's)
        if (s < t->min_ms) continue;   // (before the recording: 0, or its start in the lead-in)
        if (RH_MS_SET(d->hold_from[out[k].lane])) hold_close(t, d, out[k].lane, s);   // (a new hit on a lane still held, as a D-pad direction past the padding: the last one's hold ends here)
        rh_take_add(t, s, out[k].lane);
        if (out[k].lane == TTL_DPAD) d->dpad_note = s;
        const bool stick = out[k].lane == TTL_STICK || out[k].lane == TTL_CSTICK;   // (a stick hit always starts its stick hold)
        if (stick || rh_lane_held(pad, out[k].lane, &d->cfg)) d->hold_from[out[k].lane] = s;
    }
    return n;
}

typedef struct ClockSong { const RhClock *c; const RhTake *t; } ClockSong;
static f64 clock_song(void *u, f64 ms)
{
    const ClockSong *cs = u;
    return rh_take_song_ms(rh_clock_at(cs->c, (u64)llround(ms * 1e6)), cs->t->latency_ms, cs->t->speed);
}

s32 rh_take_feed(RhTake *t, RhDetect *d, const RhClock *c, PadFrame pad, u64 ns, RhLaneHit out[RH_LANES])
{
    ClockSong cs = { c, t };
    return rh_take_feed_at(t && c ? t : NULL, d, pad, (f64)ns / 1e6, clock_song, &cs, out);
}

void rh_take_close_holds(RhTake *t, RhDetect *d, f64 song_ms)
{
    for (s32 l = 0; l < RH_LANES; l++)
        if (RH_MS_SET(d->hold_from[l])) hold_close(t, d, l, song_ms);
}

// --- combining ---------------------------------------------------------------------------------------------------------------------

f64 rh_grid_snap(const f64 *b, s32 n, s32 div, f64 ms)
{
    if (n < 2 || div < 1) return ms;
    s32 i = 0;   // the interval [b[i], b[i+1]) holding ms (the first / last carried on past the ends)
    if (ms >= b[n - 1]) i = n - 2;
    else if (ms > b[0]) {
        s32 lo = 0, hi = n - 1;
        while (hi - lo > 1) {
            const s32 m = (lo + hi) / 2;
            if (b[m] <= ms) lo = m;
            else hi = m;
        }
        i = lo;
    }
    const f64 step = (b[i + 1] - b[i]) / (f64)div;
    const f64 snapped = b[i] + floor((ms - b[i]) / step + 0.5) * step;
    return snapped;
}

typedef struct CNote { f64 ms, hold; s32 take; bool used, linked; } CNote;

static int cnote_cmp(const void *a, const void *b)
{
    const CNote *x = a, *y = b;
    return x->ms < y->ms ? -1 : x->ms > y->ms ? 1 : x->take - y->take;
}

s32 rh_combine(const RhTake *const *takes, s32 nt, const RhCombineCfg *cfg, const f64 *beats, s32 nbeats, RhTakeNote *out, s32 max)
{
    return rh_combine_votes(takes, nt, cfg, beats, nbeats, out, NULL, max);
}

typedef struct VNote { RhTakeNote n; RhCombineVotes v; } VNote;
static int vnote_cmp(const void *a, const void *b) { return note_cmp(&((const VNote *)a)->n, &((const VNote *)b)->n); }

s32 rh_combine_votes(const RhTake *const *takes, s32 nt, const RhCombineCfg *cfg, const f64 *beats, s32 nbeats, RhTakeNote *out_n, RhCombineVotes *out_v, s32 max)
{
    s32 total = 0, no = 0;
    VNote *out = malloc((size_t)(max > 0 ? max : 1) * sizeof *out);
    if (!out) return 0;
    for (s32 k = 0; k < nt; k++) total += takes[k]->n;
    CNote *cn = malloc((size_t)(total ? total : 1) * sizeof *cn);
    s32 *pick = malloc((size_t)(nt ? nt : 1) * sizeof *pick);
    if (!cn || !pick) return free(cn), free(pick), free(out), 0;
    const s32 need = cfg->min_takes < 1 ? 1 : cfg->min_takes;
    for (s32 lane = 0; lane < RH_LANES; lane++) {
        s32 m = 0;
        for (s32 k = 0; k < nt; k++)
            for (s32 i = 0; i < takes[k]->n; i++)
                if (takes[k]->note[i].lane == lane) cn[m++] = (CNote){ takes[k]->note[i].ms, takes[k]->note[i].hold_ms, k, false, rh_take_linked(takes[k], i) };
        qsort(cn, (size_t)m, sizeof *cn, cnote_cmp);
        for (s32 s = 0; s < m; s++) {
            if (cn[s].used) continue;
            f64 mean = cn[s].ms;
            s32 got = 0;
            for (s32 pass = 0; pass < 2; pass++) {   // each take's nearest unused note within the window, the mean moved
                for (s32 k = 0; k < nt; k++) pick[k] = -1;
                for (s32 i = s; i < m && cn[i].ms <= mean + cfg->win_ms; i++) {
                    if (cn[i].used || fabs(cn[i].ms - mean) > cfg->win_ms) continue;
                    const s32 k = cn[i].take;
                    if (pick[k] < 0 || fabs(cn[i].ms - mean) < fabs(cn[pick[k]].ms - mean)) pick[k] = i;
                }
                if (pick[cn[s].take] < 0) pick[cn[s].take] = s;   // (the seed stays in)
                f64 sum = 0.0;
                got = 0;
                for (s32 k = 0; k < nt; k++)
                    if (pick[k] >= 0) sum += cn[pick[k]].ms, got++;
                mean = sum / (f64)got;
            }
            if (got < need) {
                cn[s].used = true;
                continue;
            }
            RhCombineVotes v = { 0 };
            for (s32 k = 0; k < nt; k++)
                if (pick[k] >= 0) {
                    cn[pick[k]].used = true;
                    if (v.n < RH_VOTES) v.hold[v.n++] = (f32)cn[pick[k]].hold, v.linked += cn[pick[k]].linked;
                }
            const f64 t = cfg->snap_div > 0 ? rh_grid_snap(beats, nbeats, cfg->snap_div, mean) : mean;
            bool dup = false;
            for (s32 j = 0; j < no && !dup; j++) dup = out[j].n.lane == lane && fabs(out[j].n.ms - t) < 0.5;
            if (!dup && no < max) out[no].n = (RhTakeNote){ t, (u8)lane, rh_hold_decide(v.hold, v.n, cfg->hold_min_ms) }, out[no].v = v, no++;
        }
    }
    free(cn), free(pick);
    qsort(out, (size_t)no, sizeof *out, vnote_cmp);
    u8 *lk = calloc((size_t)(no ? no : 1), 1);
    for (s32 i = 0; i < no; i++) {
        out_n[i] = out[i].n;
        if (out_v) out_v[i] = out[i].v;
        if (lk) lk[i] = out[i].v.linked * 2 > out[i].v.n;
    }
    if (lk) rh_notes_link(out_n, no, lk, -1.0);   // (gapless stick holds: most takes ended them at the next hit)
    free(lk);
    free(out);
    return no;
}

static int f32_cmp(const void *a, const void *b)
{
    const f32 x = *(const f32 *)a, y = *(const f32 *)b;
    return x < y ? -1 : x > y ? 1 : 0;
}

f64 rh_hold_decide(const f32 *holds, s32 n, f64 min_ms)
{
    if (min_ms <= 0.0 || n <= 0) return 0.0;
    f32 s[RH_VOTES];
    if (n > RH_VOTES) n = RH_VOTES;
    s32 held = 0;
    for (s32 i = 0; i < n; i++) s[i] = holds[i], held += (f64)holds[i] >= min_ms;
    if (held * 2 <= n) return 0.0;
    qsort(s, (size_t)n, sizeof s[0], f32_cmp);
    return n & 1 ? (f64)s[n / 2] : ((f64)s[n / 2 - 1] + (f64)s[n / 2]) * 0.5;
}

bool rh_take_linked(const RhTake *t, s32 i)
{
    const RhTakeNote *a = &t->note[i];
    if ((a->lane != TTL_STICK && a->lane != TTL_CSTICK) || a->hold_ms <= 0.0) return false;
    for (s32 k = i + 1; k < t->n; k++)
        if (t->note[k].lane == a->lane) return fabs(t->note[k].ms - (a->ms + a->hold_ms)) <= RH_LINK_TOL_MS;
    return false;
}

s32 rh_notes_link(RhTakeNote *v, s32 n, const u8 *linked, f64 tol)
{
    s32 ch = 0;
    for (s32 i = 0; i < n; i++) {
        if (!linked[i] || v[i].hold_ms <= 0.0 || (v[i].lane != TTL_STICK && v[i].lane != TTL_CSTICK)) continue;
        for (s32 k = i + 1; k < n; k++) {
            if (v[k].lane != v[i].lane) continue;
            if (v[k].ms > v[i].ms && (tol < 0.0 || fabs(v[k].ms - (v[i].ms + v[i].hold_ms)) <= tol)) v[i].hold_ms = v[k].ms - v[i].ms, ch++;
            break;
        }
    }
    return ch;
}

s32 rh_notes_merge_dpad(RhTakeNote *v, s32 n, f64 pad_ms, f64 min_hold_ms, s32 *merged)
{
    s32 o = 0, keep = -1, m = 0;
    for (s32 i = 0; i < n; i++) {
        if (v[i].lane == TTL_DPAD && keep >= 0 && pad_ms > 0.0 && v[i].ms - v[keep].ms < pad_ms) {
            const f64 end = v[i].ms + v[i].hold_ms;   // (its hold reaching past the kept one's: the kept one's goes on to there)
            if (end > v[keep].ms + v[keep].hold_ms && (v[keep].hold_ms > 0.0 || (min_hold_ms > 0.0 && end - v[keep].ms >= min_hold_ms))) v[keep].hold_ms = end - v[keep].ms;
            m++;
            continue;
        }
        v[o] = v[i];
        if (v[o].lane == TTL_DPAD) keep = o;
        o++;
    }
    if (merged) *merged = m;
    return o;
}

// --- latency calibration ---------------------------------------------------------------------------------------------------------------
void rh_calib_init(RhCalib *c, f64 first_ms, f64 beat_ms, s32 count_in, s32 want)
{
    memset(c, 0, sizeof *c);
    c->first_ms = first_ms, c->beat_ms = beat_ms > 1.0 ? beat_ms : 1.0;
    c->count_in = count_in < 0 ? 0 : count_in;
    c->want = want < 1 ? 1 : want > RH_CAL_MAX ? RH_CAL_MAX : want;
}

s32 rh_calib_tap(RhCalib *c, f64 tap_ms, f64 *off, s32 *click)
{
    const f64 k = floor((tap_ms - c->first_ms) / c->beat_ms + 0.5);   // (the nearest click)
    if (k < (f64)c->count_in || c->n >= RH_CAL_MAX) return c->ignored++, 0;
    const s32 ki = (s32)k;
    for (s32 i = 0; i < c->n; i++)
        if (c->click[i] == ki) return c->ignored++, 0;
    const f64 o = tap_ms - (c->first_ms + k * c->beat_ms);
    c->off[c->n] = o, c->click[c->n] = ki, c->n++;
    if (off) *off = o;
    if (click) *click = ki;
    return 1;
}

static int f64_cmp(const void *a, const void *b)
{
    const f64 x = *(const f64 *)a, y = *(const f64 *)b;
    return x < y ? -1 : x > y;
}

static f64 f64_median(f64 *v, s32 n)   // (sorts v)
{
    qsort(v, (size_t)n, sizeof *v, f64_cmp);
    return n % 2 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}

// The kept taps' median, their MAD and the outlier band around the median.
static void calib_band(const RhCalib *c, f64 *med, f64 *mad, f64 *band)
{
    f64 s[RH_CAL_MAX];
    memcpy(s, c->off, (size_t)c->n * sizeof *s);
    *med = f64_median(s, c->n);
    for (s32 i = 0; i < c->n; i++) s[i] = fabs(c->off[i] - *med);
    *mad = f64_median(s, c->n);
    *band = RH_CAL_BAND_MADS * 1.4826 * *mad;
    if (*band < RH_CAL_BAND_MIN_MS) *band = RH_CAL_BAND_MIN_MS;
}

bool rh_calib_result(const RhCalib *c, RhCalibResult *r)
{
    memset(r, 0, sizeof *r);
    if (c->n < 3) return false;
    f64 med0;
    calib_band(c, &med0, &r->mad, &r->band);
    f64 u[RH_CAL_MAX], sum = 0.0;
    s32 m = 0;
    for (s32 i = 0; i < c->n; i++)
        if (fabs(c->off[i] - med0) <= r->band) u[m++] = c->off[i], sum += c->off[i];
    r->n = c->n, r->used = m, r->outliers = c->n - m;
    r->mean = sum / m;   // (m >= 1: the median's own tap is within the band)
    f64 ss = 0.0;
    for (s32 i = 0; i < m; i++) ss += (u[i] - r->mean) * (u[i] - r->mean);
    r->sd = m > 1 ? sqrt(ss / (m - 1)) : 0.0;
    r->median = f64_median(u, m);
    return true;
}

bool rh_calib_done(const RhCalib *c) { return c->n >= c->want; }

bool rh_calib_outlier(const RhCalib *c, s32 i)
{
    if (i < 0 || i >= c->n || c->n < 3) return false;
    f64 med, mad, band;
    calib_band(c, &med, &mad, &band);
    return fabs(c->off[i] - med) > band;
}

u32 rh_calib_metronome_frames(u32 rate, f64 first_ms, f64 beat_ms, s32 nclicks)
{
    const f64 last = first_ms + (nclicks > 0 ? nclicks - 1 : 0) * beat_ms;
    return (u32)llround(last * rate / 1000.0) + rate;
}

u32 rh_calib_metronome(s16 *out, u32 cap, u32 rate, f64 first_ms, f64 beat_ms, s32 nclicks, s32 count_in)
{
    u32 n = rh_calib_metronome_frames(rate, first_ms, beat_ms, nclicks);
    if (n > cap) n = cap;
    memset(out, 0, (size_t)n * sizeof *out);
    const u32 len = rate * 30 / 1000;   // a 30 ms click: a sine with a fast decay, its attack on its first sample
    for (s32 k = 0; k < nclicks; k++) {
        const u32 s0 = (u32)llround((first_ms + k * beat_ms) * rate / 1000.0);
        const f64 f = k < count_in ? 1000.0 : 2000.0, amp = k < count_in ? 0.30 : 0.40;
        for (u32 i = 0; i < len && s0 + i < n; i++) {
            const f64 v = amp * sin(2.0 * M_PI * f * i / rate) * exp(-(f64)i / (len * 0.25));
            out[s0 + i] = (s16)lrint(v * 32767.0);
        }
    }
    return n;
}
