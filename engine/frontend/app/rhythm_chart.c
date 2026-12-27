// rhythm_chart.c — see rhythm_chart.h.
#include "rhythm_chart.h"
#include "rhythm_take.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// --- pad scripts and remaps -----------------------------------------------------------------------------------------

static s8 clamp_s8(long v) { return (s8)(v < -127 ? -127 : v > 127 ? 127 : v); }

s32 rh_script_parse(RhScript *s, const char *spec)
{
    memset(s, 0, sizeof *s);
    for (const char *p = spec; p && *p && s->n < RH_PADEV;) {
        while (*p == ' ' || *p == ';') p++;
        if (!*p) break;
        char *end;
        const u32 t = (u32)strtoul(p, &end, 10);
        if (*end != ':') break;
        p = end + 1;
        PadFrame f;
        memset(&f, 0, sizeof f);
        for (; *p && *p != ':' && *p != ';'; p++)
            switch (*p) {
            case 'A': f.buttons |= PAD_A; break;
            case 'B': f.buttons |= PAD_B; break;
            case 'X': f.buttons |= PAD_X; break;
            case 'Y': f.buttons |= PAD_Y; break;
            case 'Z': f.buttons |= PAD_Z; break;
            case 'L': f.buttons |= PAD_L, f.l = 255; break;
            case 'R': f.buttons |= PAD_R, f.r = 255; break;
            case 'u': f.buttons |= PAD_DUP; break;
            case 'd': f.buttons |= PAD_DDOWN; break;
            case 'l': f.buttons |= PAD_DLEFT; break;
            case 'r': f.buttons |= PAD_DRIGHT; break;
            default: break;
            }
        s8 *axes[4] = { &f.sx, &f.sy, &f.cx, &f.cy };
        for (s32 k = 0; k < 4 && *p == ':'; k++) {
            *axes[k] = clamp_s8(strtol(p + 1, &end, 10));
            p = end;
        }
        s->ev[s->n].t = t, s->ev[s->n].pad = f;
        s->n++;
        while (*p && *p != ';') p++;
    }
    return s->n;
}

PadFrame rh_script_at(const RhScript *s, u32 t)
{
    PadFrame f;
    memset(&f, 0, sizeof f);
    for (s32 i = 0; i < s->n && s->ev[i].t <= t; i++) f = s->ev[i].pad;
    return f;
}

s32 rh_remap_parse(RhRemap *r, const char *spec)
{
    memset(r, 0, sizeof *r);
    for (const char *p = spec; p && *p && r->n < RH_REMAP;) {
        while (*p == ' ' || *p == ';') p++;
        if (!*p) break;
        char *end;
        const long a = strtol(p, &end, 10);
        if (*end != ':') break;
        const long b = strtol(end + 1, &end, 10);
        r->song[r->n] = (s32)a, r->scene[r->n] = (s32)b;
        r->n++;
        p = end;
        while (*p && *p != ';') p++;
    }
    return r->n;
}

s32 rh_remap(const RhRemap *r, s32 j)
{
    if (!r || r->n == 0) return j;
    if (j <= r->song[0]) return r->scene[0] - (r->song[0] - j);   // (before the first point: slope 1)
    for (s32 i = 0; i + 1 < r->n; i++)
        if (j < r->song[i + 1]) {
            const s32 ds = r->song[i + 1] - r->song[i];
            const s32 dv = r->scene[i + 1] - r->scene[i];
            const s32 num = (j - r->song[i]) * dv;   // floor division, either sign
            const s32 q = ds > 0 ? (num >= 0 ? num / ds : -((-num + ds - 1) / ds)) : 0;
            return r->scene[i] + q;
        }
    return r->scene[r->n - 1] + (j - r->song[r->n - 1]);
}

// --- the chart --------------------------------------------------------------------------------------------------------

s32 rh_lane_parse(const char *n)
{
    for (s32 i = 0; i < RH_LANES; i++)
        if (!strcmp(n, rh_lane_name(i))) return i;
    // format 1's lanes: JUMP was X or Y (X, the default jump), SHIELD L or R (R, the usual shield finger)
    if (!strcmp(n, "JUMP")) return TTL_X;
    if (!strcmp(n, "SHIELD")) return TTL_R;
    return -1;
}

#define LANES_TEXT "A B X Y L R Z STICK CSTICK DPAD"

s32 rh_scene_at(const RhChart *c, s32 t)
{
    s32 k = -1;
    for (s32 i = 0; i < c->nscene && c->scene[i].start <= t; i++) k = i;
    return k;
}

s32 rh_scene_end(const RhChart *c, s32 i) { return i + 1 < c->nscene ? c->scene[i + 1].start : c->end; }

// --- the beat map and times ------------------------------------------------------------------------------------------

bool rh_has_beats(const RhChart *c) { return c->nbeat >= 2 || c->bpm > 0.0; }

static f64 beat_ms(const RhChart *c, f64 b)
{
    if (c->nbeat >= 2) {   // between two tapped beats, or the nearest interval carried on past either end
        const s32 n = c->nbeat;
        const s32 i = b <= 0.0 ? 0 : b >= (f64)(n - 1) ? n - 2 : (s32)b;
        return c->beat_ms[i] + (b - (f64)i) * (c->beat_ms[i + 1] - c->beat_ms[i]);
    }
    return c->bpm > 0.0 ? c->beat_offset_ms + b * 60000.0 / c->bpm : 0.0;
}

f64 rh_beat_tick(const RhChart *c, f64 beat) { return beat_ms(c, beat) * 0.06; }

f64 rh_tick_beat(const RhChart *c, f64 tick)
{
    const f64 ms = tick / 0.06;
    if (c->nbeat >= 2) {
        s32 lo = 0, hi = c->nbeat - 2;   // the interval: the last i (up to n - 2) with beat_ms[i] <= ms
        while (lo < hi) {
            const s32 m = (lo + hi + 1) / 2;
            if (c->beat_ms[m] <= ms) lo = m;
            else hi = m - 1;
        }
        return (f64)lo + (ms - c->beat_ms[lo]) / (c->beat_ms[lo + 1] - c->beat_ms[lo]);
    }
    return c->bpm > 0.0 ? (ms - c->beat_offset_ms) * c->bpm / 60000.0 : 0.0;
}

s32 rh_beat_lines(const RhChart *c, f64 t0, f64 t1, f64 *tick, u8 *bar, s32 max)
{
    if (!rh_has_beats(c)) return 0;
    const s32 pb = c->per_bar > 0 ? c->per_bar : 4;
    s32 n = 0;
    for (s32 b = (s32)ceil(rh_tick_beat(c, t0)), b1 = (s32)floor(rh_tick_beat(c, t1)); b <= b1 && n < max; b++)
        tick[n] = rh_beat_tick(c, (f64)b), bar[n++] = (u8)(((b % pb) + pb) % pb == 0);
    return n;
}

bool rh_time_parse(const RhChart *c, const char *s, const f64 *scene_start, f64 *tick, char *err, size_t errlen)
{
    while (isspace((unsigned char)*s)) s++;
    char *end;
    const f64 v = strtod(s, &end);
    if (end == s) return snprintf(err, errlen, "\"%s\" isn't a time (ticks, \"N ms\" or \"N b\")", s), false;
    while (isspace((unsigned char)*end)) end++;
    const f64 base = scene_start ? *scene_start : 0.0;
    if (!*end) *tick = base + v;
    else if (!strcmp(end, "ms")) *tick = base + v * 0.06;
    else if (!strcmp(end, "b")) {
        if (!rh_has_beats(c)) return snprintf(err, errlen, "\"%s\" is in beats, and the chart has no beat map ([beats] bpm or ms)", s), false;
        *tick = rh_beat_tick(c, (scene_start ? rh_tick_beat(c, *scene_start) : 0.0) + v);
    } else
        return snprintf(err, errlen, "\"%s\" isn't a time (ticks, \"N ms\" or \"N b\")", s), false;
    return true;
}

static char *trim(char *s);

// --- writing the beat map back ----------------------------------------------------------------------------------------

static bool blank_or_comment(const char *a, const char *b)   // the line [a, b)
{
    while (a < b && isspace((unsigned char)*a)) a++;
    return a == b || *a == '#';
}

static bool table_line(const char *a, const char *b)
{
    while (a < b && isspace((unsigned char)*a)) a++;
    return a < b && *a == '[';
}

char *rh_chart_beats_text(const char *text, const RhChart *c)
{
    // the new table
    const size_t cap = 128 + (size_t)c->nbeat * 16;
    char *tb = malloc(cap);
    if (!tb) return NULL;
    size_t o = (size_t)snprintf(tb, cap, "[beats]\n");
    if (c->nbeat >= 2) {
        o += (size_t)snprintf(tb + o, cap - o, "per_bar = %d\nms = [", (int)c->per_bar);
        for (s32 i = 0; i < c->nbeat; i++)
            o += (size_t)snprintf(tb + o, cap - o, "%s%.1f%s", i % 8 ? " " : "\n  ", c->beat_ms[i], i + 1 < c->nbeat ? "," : "");
        o += (size_t)snprintf(tb + o, cap - o, "\n]\n");
    } else
        o += (size_t)snprintf(tb + o, cap - o, "bpm = %.4g\noffset_ms = %.1f\nper_bar = %d\n", c->bpm, c->beat_offset_ms, (int)c->per_bar);
    // where it goes: [cut0, cut1) of the old text
    const size_t n = strlen(text);
    size_t cut0 = SIZE_MAX, cut1 = SIZE_MAX, first_table = SIZE_MAX, keep = SIZE_MAX;   // keep: the start of the comment run before a table
    bool in_beats = false;
    for (size_t p = 0; p < n;) {
        const char *ln = text + p;
        const size_t len = strcspn(ln, "\n"), next = p + len + (ln[len] ? 1 : 0);
        if (table_line(ln, ln + len)) {
            const size_t head = keep != SIZE_MAX ? keep : p;
            if (in_beats) {
                cut1 = head;
                in_beats = false;
            }
            char nm[32];
            snprintf(nm, sizeof nm, "%.*s", (int)(len < 31 ? len : 31), ln);
            if (!strcmp(trim(nm), "[beats]")) cut0 = p, in_beats = true;
            else if (first_table == SIZE_MAX && cut0 == SIZE_MAX) first_table = head;
        }
        if (blank_or_comment(ln, ln + len)) {
            if (keep == SIZE_MAX) keep = p;
        } else
            keep = SIZE_MAX;
        p = next;
    }
    if (in_beats) cut1 = n;
    const char *pre_sep = "", *post_sep = "";
    if (cut0 == SIZE_MAX) {   // no [beats]: before the first table, or at the end
        cut0 = cut1 = first_table != SIZE_MAX ? first_table : n;
        post_sep = first_table != SIZE_MAX ? "\n" : "";
        pre_sep = cut0 > 0 && text[cut0 - 1] != '\n' ? "\n\n" : cut0 > 0 ? "\n" : "";
    } else if (cut1 < n && text[cut1] != '\n')
        post_sep = "\n";
    char *out = malloc(n + o + 8);
    if (!out) return free(tb), NULL;
    snprintf(out, n + o + 8, "%.*s%s%s%s%s", (int)cut0, text, pre_sep, tb, post_sep, text + cut1);
    free(tb);
    return out;
}

// --- a scene's keys in the text ---------------------------------------------------------------------------------------

static bool value(char *v, char *out, size_t n);
static s32 depth(const char *s, s32 d);

typedef struct KeySpan { size_t a, b; } KeySpan;   // [a, b): the key's lines (a multi-line array's included), their newline

// The scene table's span [*t0, *t1) (from its header line to the next table, less the comments just above that) and the key's span in it.
static bool scene_spans(const char *text, s32 scene, const char *key, size_t *t0, size_t *t1, size_t *last_key_end, KeySpan *ks)
{
    const size_t n = strlen(text);
    s32 seen = -1;
    bool in = false;
    size_t keep = SIZE_MAX;
    *t0 = *t1 = *last_key_end = SIZE_MAX;
    ks->a = ks->b = SIZE_MAX;
    for (size_t p = 0; p < n;) {
        const char *ln = text + p;
        size_t len = strcspn(ln, "\n");
        size_t next = p + len + (ln[len] ? 1 : 0);
        if (table_line(ln, ln + len)) {
            if (in) {
                *t1 = keep != SIZE_MAX ? keep : p;
                return true;
            }
            char nm[32];
            snprintf(nm, sizeof nm, "%.*s", (int)(len < 31 ? len : 31), ln);
            if (!strcmp(trim(nm), "[[scene]]") && ++seen == scene) in = true, *t0 = p, *last_key_end = next;
            keep = SIZE_MAX;
            p = next;
            continue;
        }
        if (blank_or_comment(ln, ln + len)) {
            if (keep == SIZE_MAX) keep = p;
            p = next;
            continue;
        }
        keep = SIZE_MAX;
        // a key line: its name, and the lines an open array takes
        const char *eq = memchr(ln, '=', len);
        size_t end = next;
        if (eq) {
            char tmp[4096];
            snprintf(tmp, sizeof tmp, "%.*s", (int)(len - (size_t)(eq + 1 - ln)), eq + 1);
            for (s32 d = depth(tmp, 0); d > 0 && end < n;) {
                const char *l2 = text + end;
                const size_t len2 = strcspn(l2, "\n");
                snprintf(tmp, sizeof tmp, "%.*s", (int)(len2 < sizeof tmp - 1 ? len2 : sizeof tmp - 1), l2);
                d = depth(tmp, d);
                end += len2 + (l2[len2] ? 1 : 0);
            }
        }
        if (in && eq) {
            char k[64];
            snprintf(k, sizeof k, "%.*s", (int)(eq - ln < 63 ? eq - ln : 63), ln);
            if (!strcmp(trim(k), key)) ks->a = p, ks->b = end;
            *last_key_end = end;
        }
        p = end;
    }
    if (in) *t1 = keep != SIZE_MAX ? keep : n;
    return in;
}

bool rh_chart_scene_get(const char *text, s32 scene, const char *key, char *out, size_t n)
{
    size_t t0, t1, lk;
    KeySpan ks;
    if (!scene_spans(text, scene, key, &t0, &t1, &lk, &ks) || ks.a == SIZE_MAX) return false;
    const size_t len = ks.b - ks.a;
    char *buf = malloc(len + 1), *v = malloc(len + 1 > 64 ? len + 1 : 64);
    if (!buf || !v) return free(buf), free(v), false;
    memcpy(buf, text + ks.a, len), buf[len] = 0;
    char *eq = strchr(buf, '=');
    bool ok = eq && value(trim(eq + 1), v, len + 1);
    if (ok) snprintf(out, n, "%s", v);
    free(buf), free(v);
    return ok;
}

char *rh_chart_scene_set(const char *text, s32 scene, const char *key, const char *val)
{
    size_t t0, t1, lk;
    KeySpan ks;
    if (!scene_spans(text, scene, key, &t0, &t1, &lk, &ks)) return NULL;
    const size_t n = strlen(text), add = strlen(key) + strlen(val) + 8;
    char *out = malloc(n + add);
    if (!out) return NULL;
    size_t a = ks.a, b = ks.b;
    if (a == SIZE_MAX) a = b = lk;   // (a new key: after the scene's last)
    const bool nl_before = a > 0 && text[a - 1] != '\n';
    snprintf(out, n + add, "%.*s%s%s = %s\n%s", (int)a, text, nl_before ? "\n" : "", key, val, text + b);
    return out;
}

// --- writing the notes back (format 2) --------------------------------------------------------------------------------

static int def_cmp(const void *a, const void *b)
{
    const RhNoteDef *x = a, *y = b;
    return x->ms < y->ms ? -1 : x->ms > y->ms ? 1 : (int)x->lane - (int)y->lane;
}

static f64 round1(f64 ms)   // (a time as the chart writes it: "%.1f")
{
    char b[48];
    snprintf(b, sizeof b, "%.1f", ms);
    return strtod(b, NULL);
}

char *rh_chart_notes_text(const char *text, const RhNoteDef *notes, s32 n)
{
    // every scene's notes key out (its notes are in the list, at absolute times)
    char *t = strdup(text);
    if (!t) return NULL;
    for (s32 sc = 0;; sc++) {
        size_t t0, t1, lk;
        KeySpan ks;
        if (!scene_spans(t, sc, "notes", &t0, &t1, &lk, &ks)) break;
        if (ks.a == SIZE_MAX) continue;
        memmove(t + ks.a, t + ks.b, strlen(t + ks.b) + 1);
    }
    // the top level: up to the first table (less the comments just above it)
    const size_t len = strlen(t);
    size_t top_end = len, keep = SIZE_MAX, fmt_a = SIZE_MAX, fmt_b = 0, nt_a = SIZE_MAX, nt_b = 0, last_key = SIZE_MAX;
    for (size_t p = 0; p < len;) {
        const char *ln = t + p;
        const size_t ll = strcspn(ln, "\n");
        size_t next = p + ll + (ln[ll] ? 1 : 0);
        if (table_line(ln, ln + ll)) {
            top_end = keep != SIZE_MAX ? keep : p;
            break;
        }
        if (blank_or_comment(ln, ln + ll)) {
            if (keep == SIZE_MAX) keep = p;
            p = next;
            continue;
        }
        keep = SIZE_MAX;
        const char *eq = memchr(ln, '=', ll);
        if (eq) {   // (an open array runs on)
            char tmp[4096];
            snprintf(tmp, sizeof tmp, "%.*s", (int)(ll - (size_t)(eq + 1 - ln) < sizeof tmp - 1 ? ll - (size_t)(eq + 1 - ln) : sizeof tmp - 1), eq + 1);
            for (s32 d = depth(tmp, 0); d > 0 && next < len;) {
                const char *l2 = t + next;
                const size_t len2 = strcspn(l2, "\n");
                snprintf(tmp, sizeof tmp, "%.*s", (int)(len2 < sizeof tmp - 1 ? len2 : sizeof tmp - 1), l2);
                d = depth(tmp, d);
                next += len2 + (l2[len2] ? 1 : 0);
            }
            char k[64];
            snprintf(k, sizeof k, "%.*s", (int)(eq - ln < 63 ? eq - ln : 63), ln);
            if (!strcmp(trim(k), "format")) fmt_a = p, fmt_b = next;
            else if (!strcmp(trim(k), "notes")) nt_a = p, nt_b = next;
            last_key = next;
        }
        p = next;
    }
    // the new block
    RhNoteDef *s = malloc(sizeof *s * (size_t)(n > 0 ? n : 1));
    const size_t cap = 64 + (size_t)n * 40;
    char *blk = malloc(cap);
    if (!s || !blk) return free(s), free(blk), free(t), NULL;
    memcpy(s, notes, sizeof *s * (size_t)n);
    qsort(s, (size_t)n, sizeof *s, def_cmp);
    bool holds = false;   // (format 3 only when a note is a hold: a chart of taps stays format 2, which builds from before holds read)
    for (s32 i = 0; i < n; i++) holds = holds || s[i].hold_ms > 0.0;
    // (a chart with contest areas stays format 4: its [[contest]] tables need it)
    const char *fmt_line = strstr(t, "\n[[contest]]") || !strncmp(t, "[[contest]]", 11) ? "format = 4\n" : holds ? "format = 3\n" : "format = 2\n";
    size_t o = (size_t)snprintf(blk, cap, "notes = [");
    for (s32 i = 0; i < n; i++) {
        char hb[32] = "";
        if (s[i].hold_ms > 0.0) {
            f64 hold = s[i].hold_ms;
            if (s[i].lane == TTL_STICK || s[i].lane == TTL_CSTICK)   // (a gapless stick hold: written as the next note's written time less its own)
                for (s32 k = i + 1; k < n; k++) {
                    if (s[k].lane != s[i].lane) continue;
                    if (fabs(s[k].ms - (s[i].ms + hold)) <= RH_LINK_TOL_MS) hold = round1(s[k].ms) - round1(s[i].ms);
                    break;
                }
            snprintf(hb, sizeof hb, " %.1fms", hold);
        }
        o += (size_t)snprintf(blk + o, cap - o, "%s\"%.1fms %s%s\"%s", i % 6 ? " " : "\n  ", s[i].ms, rh_lane_name(s[i].lane), hb, i + 1 < n ? "," : "");
    }
    snprintf(blk + o, cap - o, "%s]\n", n ? "\n" : "");
    free(s);
    // the pieces: [0, cut) the text before the notes go, then the format line, the notes, the rest. The old notes / format lines are skipped.
    size_t at = nt_a != SIZE_MAX ? nt_a : last_key != SIZE_MAX ? last_key : top_end;
    const size_t outcap = len + strlen(blk) + 64;
    char *out = malloc(outcap);
    if (!out) return free(blk), free(t), NULL;
    size_t w = 0;
    for (size_t p = 0; p <= len; p++) {
        if (p == at) {
            if (w && out[w - 1] != '\n') out[w++] = '\n';
            if (fmt_a == SIZE_MAX) w += (size_t)snprintf(out + w, outcap - w, "%s", fmt_line);
            w += (size_t)snprintf(out + w, outcap - w, "%s", blk);
            if (at == top_end && at < len && t[at] != '\n') out[w++] = '\n';
        }
        if (p == len) break;
        if (p == fmt_a) {
            w += (size_t)snprintf(out + w, outcap - w, "%s", fmt_line);
            p = fmt_b - 1;
            continue;
        }
        if (p == nt_a) {
            p = nt_b - 1;
            continue;
        }
        out[w++] = t[p];
    }
    out[w] = 0;
    free(blk), free(t);
    return out;
}

const char *rh_contest_check(const RhContest *a, f64 gap_ms, bool *warn)
{
    if (warn) *warn = false;
    if (a->start < 0) return "it starts before the song";
    if (a->end <= a->start) return "its span is empty (its end isn't after its start)";
    if (a->finalize <= a->start || a->finalize > a->end) return "its finalize point isn't inside its span (after the start, at the end at the latest)";
    if (a->blow <= a->finalize) return "its blow isn't after its finalize point";
    if (warn && a->blow_ms - a->finalize_ms < gap_ms) *warn = true;
    return NULL;
}

static int contest_cmp(const void *a, const void *b)
{
    const RhContest *x = a, *y = b;
    return x->start_ms < y->start_ms ? -1 : x->start_ms > y->start_ms;
}

char *rh_chart_contests_text(const char *text, const RhContest *areas, s32 n)
{
    // the text without its [[contest]] tables (each from its header to the next table, the comments just above that one kept)
    const size_t len = strlen(text);
    char *t = malloc(len + 1);
    if (!t) return NULL;
    size_t w = 0;
    bool skip = false;
    s32 fmt = 1;
    size_t fmt_a = SIZE_MAX, fmt_b = 0;
    bool top = true;
    for (size_t p = 0; p < len;) {
        const char *ln = text + p;
        const size_t ll = strcspn(ln, "\n");
        const size_t next = p + ll + (ln[ll] ? 1 : 0);
        if (table_line(ln, ln + ll)) {
            char h[64];
            snprintf(h, sizeof h, "%.*s", (int)(ll < 63 ? ll : 63), ln);
            skip = !strcmp(trim(h), "[[contest]]");
            top = false;
        } else if (top && !blank_or_comment(ln, ln + ll)) {
            const char *eq = memchr(ln, '=', ll);
            char k[32];
            snprintf(k, sizeof k, "%.*s", (int)(eq && eq - ln < 31 ? eq - ln : 0), ln);
            if (eq && !strcmp(trim(k), "format")) fmt = atoi(eq + 1), fmt_a = w, fmt_b = w + (next - p);
        }
        if (!skip) memcpy(t + w, ln, next - p), w += next - p;
        p = next;
    }
    while (w > 1 && t[w - 1] == '\n' && t[w - 2] == '\n') w--;   // (the blank lines the removed tables left at the end)
    t[w] = 0;
    // the new tables
    RhContest *s = malloc(sizeof *s * (size_t)(n > 0 ? n : 1));
    const size_t cap = w + 256 + (size_t)n * 200;
    char *out = malloc(cap);
    if (!s || !out) return free(s), free(out), free(t), NULL;
    memcpy(s, areas, sizeof *s * (size_t)n);
    qsort(s, (size_t)n, sizeof *s, contest_cmp);
    size_t o = 0;
    if (n > 0 && fmt < 4) {   // (format 4: older builds refuse the chart by its number instead of failing on the table)
        if (fmt_a != SIZE_MAX) o += (size_t)snprintf(out, cap, "%.*sformat = 4\n%s", (int)fmt_a, t, t + fmt_b);
        else o += (size_t)snprintf(out, cap, "format = 4\n%s", t);
    } else
        o += (size_t)snprintf(out, cap, "%s", t);
    for (s32 i = 0; i < n; i++) {
        if (o && out[o - 1] != '\n') out[o++] = '\n';
        o += (size_t)snprintf(out + o, cap - o, "\n[[contest]]\nstart = \"%.1fms\"\n", s[i].start_ms);
        if (fabs(s[i].end_ms - s[i].finalize_ms) > 0.05) o += (size_t)snprintf(out + o, cap - o, "end = \"%.1fms\"\n", s[i].end_ms);
        o += (size_t)snprintf(out + o, cap - o, "finalize = \"%.1fms\"\nblow = \"%.1fms\"\n%s", s[i].finalize_ms, s[i].blow_ms, s[i].ko ? "ko = true\n" : "");
    }
    free(s), free(t);
    return out;
}

char *rh_script_toml(const PadFrame *fr, u32 n, s32 per_line)
{
    static const struct { u32 bit; char c; } kB[] = { { PAD_A, 'A' }, { PAD_B, 'B' }, { PAD_X, 'X' }, { PAD_Y, 'Y' }, { PAD_Z, 'Z' }, { PAD_L, 'L' }, { PAD_R, 'R' },
                                                      { PAD_DUP, 'u' }, { PAD_DDOWN, 'd' }, { PAD_DLEFT, 'l' }, { PAD_DRIGHT, 'r' } };
    const u32 mask = PAD_A | PAD_B | PAD_X | PAD_Y | PAD_Z | PAD_L | PAD_R | PAD_DUP | PAD_DDOWN | PAD_DLEFT | PAD_DRIGHT;
    size_t cap = 64, o = 0;
    char *s = malloc(cap);
    if (!s) return NULL;
    s32 k = 0;
    PadFrame prev;
    memset(&prev, 0, sizeof prev);
    o += (size_t)snprintf(s + o, cap - o, "[");
    for (u32 t = 0; t < n; t++) {
        const PadFrame f = fr[t];
        if ((f.buttons & mask) == (prev.buttons & mask) && f.sx == prev.sx && f.sy == prev.sy && f.cx == prev.cx && f.cy == prev.cy) continue;
        prev = f;
        char e[64], b[16];
        s32 bn = 0;
        for (size_t i = 0; i < sizeof kB / sizeof kB[0]; i++)
            if (f.buttons & kB[i].bit) b[bn++] = kB[i].c;
        if (!bn) b[bn++] = '-';
        b[bn] = 0;
        const s32 ax = f.cx || f.cy ? 4 : f.sx || f.sy ? 2 : 0;
        if (ax == 4) snprintf(e, sizeof e, "%u:%s:%d:%d:%d:%d", (unsigned)t, b, f.sx, f.sy, f.cx, f.cy);
        else if (ax == 2) snprintf(e, sizeof e, "%u:%s:%d:%d", (unsigned)t, b, f.sx, f.sy);
        else snprintf(e, sizeof e, "%u:%s", (unsigned)t, b);
        if (o + strlen(e) + 16 >= cap) {
            cap = cap * 2 + strlen(e) + 16;
            char *g = realloc(s, cap);
            if (!g) return free(s), NULL;
            s = g;
        }
        o += (size_t)snprintf(s + o, cap - o, "%s\"%s\",", k % (per_line > 0 ? per_line : 4) == 0 ? "\n  " : " ", e);
        k++;
    }
    if (o + 4 >= cap) {
        char *g = realloc(s, cap + 8);
        if (!g) return free(s), NULL;
        s = g, cap += 8;
    }
    snprintf(s + o, cap - o, "%s]", k ? "\n" : "");
    return s;
}

static s32 round_tick(f64 t) { return (s32)floor(t + 0.5); }

// --- the chart --------------------------------------------------------------------------------------------------------

static char *trim(char *s)
{
    while (isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

// A value's text: a string's contents; an array's items joined with ';' (strings unquoted, comments skipped); else the bare text up to a
// comment. false: too long for `out`.
static bool value(char *v, char *out, size_t n)
{
    if (*v == '[') {
        size_t o = 0;
        out[0] = 0;
        for (const char *p = v + 1; *p;) {
            while (isspace((unsigned char)*p) || *p == ',') p++;
            if (!*p || *p == ']') break;
            if (*p == '#') {
                while (*p && *p != '\n') p++;
                continue;
            }
            const char *a, *b;
            if (*p == '"') {
                a = ++p;
                while (*p && *p != '"') p++;
                b = p;
                if (*p) p++;
            } else {
                a = p;
                while (*p && *p != ',' && *p != ']' && *p != '\n' && *p != '#') p++;
                b = p;
                while (b > a && isspace((unsigned char)b[-1])) b--;
            }
            const int w = snprintf(out + o, n - o, "%s%.*s", o ? ";" : "", (int)(b - a), a);
            if (w < 0 || (size_t)w >= n - o) return false;
            o += (size_t)w;
        }
        return true;
    }
    if (*v == '"') {
        char *e = strchr(v + 1, '"');
        if (e) *e = 0;
        return (size_t)snprintf(out, n, "%s", v + 1) < n;
    }
    char *h = strchr(v, '#');
    if (h) *h = 0;
    return (size_t)snprintf(out, n, "%s", trim(v)) < n;
}

// The bracket depth after a line's text (strings and comments skipped): an array still open runs on to the next line.
static s32 depth(const char *s, s32 d)
{
    bool str = false;
    for (; *s; s++) {
        if (*s == '"') str = !str;
        else if (!str && *s == '#') break;
        else if (!str && *s == '[') d++;
        else if (!str && *s == ']') d--;
    }
    return d;
}

enum { SEC_TOP, SEC_MATCH, SEC_BEATS, SEC_SCENE, SEC_WHIFF, SEC_NOTE, SEC_CONTEST };

#define RH_VAL (1 << 18)   // the longest value (a long pad script or note list, over its lines)

// What the parse keeps until the end: times need the beat map, which can come anywhere in the file.
typedef struct Pend {
    char (*nw)[RH_NAME];        // each [[note]]'s whiff name
    char (*nt)[48];             // each [[note]]'s time
    char end[48];
    char start[RH_SCENES][48];
    char *remap[RH_SCENES], *notes[RH_SCENES];
    char *top_notes;            // format 2's top-level notes (absolute times)
    char ct[RH_CONTESTS][4][48];   // each [[contest]]'s start, end, finalize, blow as written ("" not given)
} Pend;

// A note's text: "TIME LANE [HOLD]" (format 3; HOLD a hold's length: "Nms" / "N ms" or a number of ticks), "TIME LANE" (format 2) or format
// 1's "TIME LANE [DIR]" (the direction dropped: the sticks have none now). `where` prefixes an error. *hold_ms: 0 for a tap.
static bool note_parse(const RhChart *c, char *e, const f64 *scene_start, const char *where, f64 *t, s32 *lane, f64 *hold_ms, char *err, size_t errlen)
{
    char tm[48] = "", ln[16] = "";
    char terr[200];
    int used = 0;
    *hold_ms = 0.0;
    if (sscanf(e, " %47s %15s%n", tm, ln, &used) < 2)
        return snprintf(err, errlen, "%snote \"%s\" isn't \"TIME LANE\" (a time is one word: 4b, 1500ms, 120)", where, trim(e)), false;
    const char *more = e + used;
    while (isspace((unsigned char)*more)) more++;
    if (more[0] && c->format == 2)
        return snprintf(err, errlen, "%snote \"%s\": \"%s\" after the lane (format 2 notes are taps: \"TIME LANE\"; a hold needs format = 3)", where, trim(e), more), false;
    if (!rh_time_parse(c, tm, scene_start, t, terr, sizeof terr)) return snprintf(err, errlen, "%snote: %s", where, terr), false;
    *lane = rh_lane_parse(ln);
    if (*lane < 0) return snprintf(err, errlen, "%snote \"%s\": unknown lane %s (" LANES_TEXT ")", where, trim(e), ln), false;
    if (more[0] && c->format >= 3) {   // the hold's length
        char *end;
        const double v = strtod(more, &end);
        while (isspace((unsigned char)*end)) end++;
        const bool ms = (end[0] == 'm' || end[0] == 'M') && (end[1] == 's' || end[1] == 'S');
        if (ms) end += 2;
        while (isspace((unsigned char)*end)) end++;
        if (end == more || *end || !(v > 0.0))
            return snprintf(err, errlen, "%snote \"%s\": hold \"%s\" isn't a length > 0 (\"250ms\", or ticks)", where, trim(e), more), false;
        *hold_ms = ms ? v : v / 0.06;
    }
    return true;
}

static bool note_add(RhChart *c, Pend *pd, f64 t, s32 lane, f64 hold_ms, u8 src, char *err, size_t errlen)
{
    if (c->nnote >= RH_NOTES) return snprintf(err, errlen, "more than %d notes", RH_NOTES), false;
    RhNoteDef *nd = &c->note[c->nnote];
    pd->nw[c->nnote][0] = 0, pd->nt[c->nnote][0] = 0;
    memset(nd, 0, sizeof *nd);
    nd->t = round_tick(t), nd->ms = t / 0.06, nd->lane = (u8)lane, nd->src = src, nd->hold_ms = hold_ms;
    c->nnote++;
    return true;
}

static int finish(RhChart *c, Pend *pd, char *err, size_t errlen)
{
    char terr[200];
    if (c->format > RH_FORMAT) return snprintf(err, errlen, "format %d: this build reads charts up to format %d", (int)c->format, RH_FORMAT), -1;
    if (c->nbeat == 1) return snprintf(err, errlen, "[beats] ms has one beat: a beat map needs two or more (or bpm)"), -1;
    if (c->nbeat >= 2 && c->bpm > 0.0) return snprintf(err, errlen, "[beats] has both bpm and ms: one or the other"), -1;
    if (c->bpm < 0.0) return snprintf(err, errlen, "[beats] bpm %g: not positive", c->bpm), -1;
    for (s32 i = 1; i < c->nbeat; i++)
        if (c->beat_ms[i] <= c->beat_ms[i - 1])
            return snprintf(err, errlen, "[beats] ms: beat %d (%g ms) isn't after beat %d (%g ms)", (int)i, c->beat_ms[i], (int)i - 1, c->beat_ms[i - 1]), -1;
    for (s32 i = 0; i < c->nscene; i++) {
        f64 t = 0.0;
        if (pd->start[i][0] && !rh_time_parse(c, pd->start[i], NULL, &t, terr, sizeof terr))
            return snprintf(err, errlen, "scene %s: start: %s", c->scene[i].name, terr), -1;
        c->scene[i].start = round_tick(t);
        if (c->scene[i].start < 0) return snprintf(err, errlen, "scene %s starts at tick %d: before the song", c->scene[i].name, (int)c->scene[i].start), -1;
    }
    for (s32 i = 1; i < c->nscene; i++)
        if (c->scene[i].start <= c->scene[i - 1].start) {
            snprintf(err, errlen, "scene %s starts at %d, not after scene %s (%d): scenes go in time order", c->scene[i].name, (int)c->scene[i].start,
                     c->scene[i - 1].name, (int)c->scene[i - 1].start);
            return -1;
        }
    const s32 last = c->nscene ? c->scene[c->nscene - 1].start : -1;   // (a chart with no scenes yet: its beat map alone)
    c->end = c->nscene ? last + 300 : 0;
    if (pd->end[0]) {
        f64 t;
        if (!rh_time_parse(c, pd->end, NULL, &t, terr, sizeof terr)) return snprintf(err, errlen, "end: %s", terr), -1;
        c->end = round_tick(t);
        if (c->end <= last) return snprintf(err, errlen, "end (tick %d) isn't after the last scene's start (%d)", (int)c->end, (int)last), -1;
    }
    // each scene's remap (song side: a time from the scene's start) and notes (times from its start)
    for (s32 i = 0; i < c->nscene; i++) {
        RhScene *sc = &c->scene[i];
        const f64 st = (f64)sc->start;
        const s32 s1 = rh_scene_end(c, i);
        memset(&sc->remap, 0, sizeof sc->remap);
        for (char *e = pd->remap[i] ? strtok(pd->remap[i], ";") : NULL; e; e = strtok(NULL, ";")) {
            char *colon = strchr(e, ':');
            if (!colon) return snprintf(err, errlen, "scene %s: remap point \"%s\" isn't song:scene", sc->name, trim(e)), -1;
            *colon = 0;
            f64 t;
            if (!rh_time_parse(c, e, &st, &t, terr, sizeof terr)) return snprintf(err, errlen, "scene %s: remap: %s", sc->name, terr), -1;
            if (sc->remap.n >= RH_REMAP) return snprintf(err, errlen, "scene %s: more than %d remap points", sc->name, RH_REMAP), -1;
            sc->remap.song[sc->remap.n] = round_tick(t - st), sc->remap.scene[sc->remap.n] = (s32)strtol(colon + 1, NULL, 10);
            if (sc->remap.n && sc->remap.song[sc->remap.n] <= sc->remap.song[sc->remap.n - 1])
                return snprintf(err, errlen, "scene %s: remap point %d isn't after the one before", sc->name, (int)sc->remap.n + 1), -1;
            sc->remap.n++;
        }
        char where[RH_NAME + 16];
        snprintf(where, sizeof where, "scene %s: ", sc->name);
        for (char *e = pd->notes[i] ? strtok(pd->notes[i], ";") : NULL; e; e = strtok(NULL, ";")) {
            f64 t;
            s32 lane;
            f64 hold;
            if (!note_parse(c, e, &st, where, &t, &lane, &hold, err, errlen)) return -1;
            const s32 tk = round_tick(t);
            if (tk < sc->start || tk >= s1)
                return snprintf(err, errlen, "scene %s: note \"%s\" is at tick %d, outside the scene (%d..%d)", sc->name, trim(e), (int)tk, (int)sc->start, (int)s1 - 1), -1;
            if (!note_add(c, pd, t, lane, hold, RH_NOTE_SCENE, err, errlen)) return -1;
        }
    }
    // format 2's top-level notes (absolute times)
    for (char *e = pd->top_notes ? strtok(pd->top_notes, ";") : NULL; e; e = strtok(NULL, ";")) {
        f64 t;
        s32 lane;
        f64 hold;
        if (!note_parse(c, e, NULL, "", &t, &lane, &hold, err, errlen)) return -1;
        if (t < 0.0) return snprintf(err, errlen, "note \"%s\" is before the song", trim(e)), -1;
        if (!note_add(c, pd, t, lane, hold, RH_NOTE_TOP, err, errlen)) return -1;
    }
    // the [[note]] tables' times (absolute)
    for (s32 i = 0; i < c->nnote; i++) {
        if (!pd->nt[i][0]) continue;
        f64 t;
        if (!rh_time_parse(c, pd->nt[i], NULL, &t, terr, sizeof terr)) return snprintf(err, errlen, "[[note]] %d: t: %s", (int)i + 1, terr), -1;
        c->note[i].t = round_tick(t), c->note[i].ms = t / 0.06;
    }
    // the notes in time order (stable), their whiff names resolved
    char (*nw)[RH_NAME] = pd->nw;
    for (s32 i = 1; i < c->nnote; i++)
        for (s32 k = i; k > 0 && c->note[k].t < c->note[k - 1].t; k--) {
            RhNoteDef t = c->note[k];
            c->note[k] = c->note[k - 1], c->note[k - 1] = t;
            char tn[RH_NAME];
            memcpy(tn, nw[k], RH_NAME), memcpy(nw[k], nw[k - 1], RH_NAME), memcpy(nw[k - 1], tn, RH_NAME);
        }
    for (s32 i = 0; i < c->nnote; i++) {
        c->note[i].whiff = -1;
        if (!nw[i][0]) continue;
        for (s32 e = 0; e < c->nwhiff; e++)
            if (!strcmp(c->whiff[e].name, nw[i])) c->note[i].whiff = (s16)e;
        if (c->note[i].whiff < 0) {
            snprintf(err, errlen, "note at %d names whiff \"%s\", which no [[whiff]] has", (int)c->note[i].t, nw[i]);
            return -1;
        }
    }
    // the contest areas (absolute times; format 4)
    if (c->ncontest && c->format < 4) return snprintf(err, errlen, "[[contest]] needs format = 4 (this chart says %d)", (int)c->format), -1;
    for (s32 i = 0; i < c->ncontest; i++) {
        RhContest *a = &c->contest[i];
        static const char *const kKey[4] = { "start", "end", "finalize", "blow" };
        f64 t[4] = { 0 };
        for (s32 q = 0; q < 4; q++) {
            if (!pd->ct[i][q][0]) {
                if (q == 1) continue;   // (no end: the finalize point)
                return snprintf(err, errlen, "contest area %d has no %s", (int)i + 1, kKey[q]), -1;
            }
            if (!rh_time_parse(c, pd->ct[i][q], NULL, &t[q], terr, sizeof terr)) return snprintf(err, errlen, "contest area %d: %s: %s", (int)i + 1, kKey[q], terr), -1;
        }
        if (!pd->ct[i][1][0]) t[1] = t[2];
        a->start = round_tick(t[0]), a->end = round_tick(t[1]), a->finalize = round_tick(t[2]), a->blow = round_tick(t[3]);
        a->start_ms = t[0] / 0.06, a->end_ms = t[1] / 0.06, a->finalize_ms = t[2] / 0.06, a->blow_ms = t[3] / 0.06;
        const char *why = rh_contest_check(a, 0.0, NULL);
        if (why) return snprintf(err, errlen, "contest area %d: %s", (int)i + 1, why), -1;
        if (i > 0 && (a->start < c->contest[i - 1].end || a->blow <= c->contest[i - 1].blow))
            return snprintf(err, errlen, "contest area %d: starts before area %d ends, or its blow isn't after that one's (areas go in time order)", (int)i + 1, (int)i), -1;
    }
    const s32 close = (s32)timingtest_max_window() + 1;   // (a note nobody pressed is a MISS on this tick past it)
    for (s32 e = 0; e < c->nwhiff; e++) {
        RhWhiff *w = &c->whiff[e];
        w->scene = -1, w->fixed_at = -1;
        for (s32 i = 0; i < c->nnote; i++) {
            if (c->note[i].whiff != e) continue;
            const s32 sc = rh_scene_at(c, c->note[i].t);
            if (w->scene < 0) w->scene = sc;
            else if (sc != w->scene) {
                snprintf(err, errlen, "whiff %s's notes are in two scenes (%s and %s): a span stays in one", w->name, c->scene[w->scene].name, sc >= 0 ? c->scene[sc].name : "none");
                return -1;
            }
            if (c->note[i].t + close > w->fixed_at) w->fixed_at = c->note[i].t + close;
        }
        if (w->timing < 0) w->timing = c->whiff_timing;
    }
    return 0;
}

static int parse(RhChart *c, Pend *pd, const char *text, char *line, char *raw, char *v, char *err, size_t errlen)
{
    s32 sec = SEC_TOP, lineno = 0;
    for (const char *p = text; *p;) {
        size_t n = strcspn(p, "\n");
        snprintf(line, RH_VAL, "%.*s", (int)(n < RH_VAL - 1 ? n : RH_VAL - 1), p);
        p += n + (p[n] ? 1 : 0);
        lineno++;
        char *l = trim(line);
        if (!*l || *l == '#') continue;
        if (*l == '[') {
            if (!strcmp(l, "[[scene]]")) {
                if (c->nscene >= RH_SCENES) return snprintf(err, errlen, "line %d: more than %d scenes", lineno, RH_SCENES), -1;
                RhScene *s = &c->scene[c->nscene++];
                s->x[0] = -22.0F, s->x[1] = 22.0F;
                snprintf(s->name, sizeof s->name, "scene%d", (int)c->nscene);
                sec = SEC_SCENE;
            } else if (!strcmp(l, "[[whiff]]")) {
                if (c->nwhiff >= RH_WHIFFS) return snprintf(err, errlen, "line %d: more than %d whiffs", lineno, RH_WHIFFS), -1;
                c->whiff[c->nwhiff++].timing = -1;
                sec = SEC_WHIFF;
            } else if (!strcmp(l, "[[note]]")) {
                if (c->nnote >= RH_NOTES) return snprintf(err, errlen, "line %d: more than %d notes", lineno, RH_NOTES), -1;
                memset(&c->note[c->nnote], 0, sizeof c->note[0]);
                c->note[c->nnote++].src = RH_NOTE_TABLE;
                sec = SEC_NOTE;
            } else if (!strcmp(l, "[[contest]]")) {
                if (c->ncontest >= RH_CONTESTS) return snprintf(err, errlen, "line %d: more than %d contest areas", lineno, RH_CONTESTS), -1;
                memset(&c->contest[c->ncontest++], 0, sizeof c->contest[0]);
                sec = SEC_CONTEST;
            } else if (!strcmp(l, "[match]")) sec = SEC_MATCH;
            else if (!strcmp(l, "[beats]")) sec = SEC_BEATS;
            else return snprintf(err, errlen, "line %d: unknown table %s", lineno, l), -1;
            continue;
        }
        char *eq = strchr(l, '=');
        if (!eq) return snprintf(err, errlen, "line %d: not key = value", lineno), -1;
        *eq = 0;
        const char *k = trim(l);
        const s32 at = lineno;
        snprintf(raw, RH_VAL, "%s", trim(eq + 1));
        for (s32 d = depth(raw, 0); d > 0 && *p;) {   // an array open over several lines
            n = strcspn(p, "\n");
            const size_t o = strlen(raw);
            if (o + n + 2 >= RH_VAL) return snprintf(err, errlen, "line %d: %s is too long", at, k), -1;
            raw[o] = '\n';
            memcpy(raw + o + 1, p, n), raw[o + 1 + n] = 0;
            d = depth(raw + o + 1, d);
            p += n + (p[n] ? 1 : 0);
            lineno++;
        }
        if (!value(raw, v, RH_VAL)) return snprintf(err, errlen, "line %d: %s is too long", at, k), -1;
        bool known = true;
        if (sec == SEC_TOP) {
            if (!strcmp(k, "format")) c->format = atoi(v);
            else if (!strcmp(k, "title")) snprintf(c->title, sizeof c->title, "%s", v);
            else if (!strcmp(k, "music")) snprintf(c->music, sizeof c->music, "%s", v);
            else if (!strcmp(k, "song")) snprintf(c->song, sizeof c->song, "%s", v);
            else if (!strcmp(k, "end")) snprintf(pd->end, sizeof pd->end, "%s", v);
            else if (!strcmp(k, "whiff_timing")) c->whiff_timing = !strcmp(v, "fixed") ? RH_WHIFF_FIXED : RH_WHIFF_MISS;
            else if (!strcmp(k, "notes")) free(pd->top_notes), pd->top_notes = strdup(v);
            else known = false;
        } else if (sec == SEC_MATCH) {
            RhMatch *m = &c->match;
            if (!strcmp(k, "game")) snprintf(m->game, sizeof m->game, "%s", v);
            else if (!strcmp(k, "p1")) snprintf(m->fighter[0], sizeof m->fighter[0], "%s", v);
            else if (!strcmp(k, "p2")) snprintf(m->fighter[1], sizeof m->fighter[1], "%s", v);
            else if (!strcmp(k, "stage")) snprintf(m->stage, sizeof m->stage, "%s", v);
            else if (!strcmp(k, "p1_costume")) m->costume[0] = atoi(v);
            else if (!strcmp(k, "p2_costume")) m->costume[1] = atoi(v);
            else known = false;
        } else if (sec == SEC_BEATS) {
            if (!strcmp(k, "bpm")) c->bpm = atof(v);
            else if (!strcmp(k, "offset_ms")) c->beat_offset_ms = atof(v);
            else if (!strcmp(k, "per_bar")) c->per_bar = atoi(v);
            else if (!strcmp(k, "ms")) {
                c->nbeat = 0;
                for (char *e = strtok(v, ";"); e; e = strtok(NULL, ";")) {
                    if (c->nbeat >= RH_BEATS) return snprintf(err, errlen, "line %d: more than %d beats", at, RH_BEATS), -1;
                    c->beat_ms[c->nbeat++] = atof(e);
                }
            } else known = false;
        } else if (sec == SEC_SCENE) {
            const s32 i = c->nscene - 1;
            RhScene *s = &c->scene[i];
            if (!strcmp(k, "name")) snprintf(s->name, sizeof s->name, "%s", v);
            else if (!strcmp(k, "start")) snprintf(pd->start[i], sizeof pd->start[i], "%s", v);
            else if (!strcmp(k, "p1_x")) s->x[0] = (f32)atof(v);
            else if (!strcmp(k, "p2_x")) s->x[1] = (f32)atof(v);
            else if (!strcmp(k, "p1_percent")) s->percent[0] = (f32)atof(v);
            else if (!strcmp(k, "p2_percent")) s->percent[1] = (f32)atof(v);
            else if (!strcmp(k, "p1") || !strcmp(k, "p2")) {
                if (rh_script_parse(&s->pad[k[1] - '1'], v) >= RH_PADEV)
                    return snprintf(err, errlen, "line %d: %s reaches %d entries (the most a pad script holds)", at, k, RH_PADEV), -1;
            } else if (!strcmp(k, "remap")) free(pd->remap[i]), pd->remap[i] = strdup(v);
            else if (!strcmp(k, "notes")) free(pd->notes[i]), pd->notes[i] = strdup(v);
            else if (!strcmp(k, "sounds")) {
                s->nclip = 0;
                for (char *e = strtok(v, ";"); e; e = strtok(NULL, ";")) {
                    if (s->nclip >= RH_CLIPS) return snprintf(err, errlen, "line %d: more than %d sounds", at, RH_CLIPS), -1;
                    RhClip *c = &s->clip[s->nclip];
                    memset(c, 0, sizeof *c);
                    char *f[7] = { 0 };
                    s32 nf = 0;
                    for (char *q = e; nf < 7;) {
                        f[nf++] = q;
                        char *bar = strchr(q, '|');
                        if (!bar) break;
                        *bar = 0, q = bar + 1;
                    }
                    if (nf < 2) return snprintf(err, errlen, "line %d: a sound is \"FILE|T|IN|OUT|PORT|ID|MUTE\"", at), -1;
                    snprintf(c->file, sizeof c->file, "%s", trim(f[0]));
                    c->T = (f32)atof(f[1]);
                    c->in_ms = nf > 2 ? (f32)atof(f[2]) : 0.0F, c->out_ms = nf > 3 ? (f32)atof(f[3]) : 0.0F;
                    c->port = (s8)(nf > 4 ? atoi(f[4]) : -1), c->id = nf > 5 ? (u32)strtoul(f[5], NULL, 10) : 0, c->mute = nf > 6 && atoi(f[6]) != 0;
                    s->nclip++;
                }
            }
            else known = false;
        } else if (sec == SEC_WHIFF) {
            RhWhiff *w = &c->whiff[c->nwhiff - 1];
            if (!strcmp(k, "name")) snprintf(w->name, sizeof w->name, "%s", v);
            else if (!strcmp(k, "p1")) rh_script_parse(&w->pad[0], v);
            else if (!strcmp(k, "p2")) rh_script_parse(&w->pad[1], v);
            else if (!strcmp(k, "timing")) w->timing = !strcmp(v, "fixed") ? RH_WHIFF_FIXED : RH_WHIFF_MISS;
            else known = false;
        } else if (sec == SEC_CONTEST) {
            const s32 i = c->ncontest - 1;
            static const char *const kKey[4] = { "start", "end", "finalize", "blow" };
            known = false;
            for (s32 q = 0; q < 4; q++)
                if (!strcmp(k, kKey[q])) snprintf(pd->ct[i][q], sizeof pd->ct[i][q], "%s", v), known = true;
            if (!strcmp(k, "ko")) {
                if (strcmp(v, "true") && strcmp(v, "false")) return snprintf(err, errlen, "line %d: ko is true or false", at), -1;
                c->contest[i].ko = !strcmp(v, "true"), known = true;
            }
        } else {
            RhNoteDef *nd = &c->note[c->nnote - 1];
            if (!strcmp(k, "t")) snprintf(pd->nt[c->nnote - 1], sizeof pd->nt[0], "%s", v);
            else if (!strcmp(k, "lane")) {
                const s32 ln = rh_lane_parse(v);
                if (ln < 0) return snprintf(err, errlen, "line %d: unknown lane %s (" LANES_TEXT ")", at, v), -1;
                nd->lane = (u8)ln;
            } else if (!strcmp(k, "dir")) {   // (format 1's stick direction: dropped)
                if (c->format >= 2) return snprintf(err, errlen, "line %d: dir: format 2 notes have no direction", at), -1;
            }
            else if (!strcmp(k, "whiff")) snprintf(pd->nw[c->nnote - 1], RH_NAME, "%s", v);
            else known = false;
        }
        if (!known) return snprintf(err, errlen, "line %d: unknown key %s", at, k), -1;
    }
    return 0;
}

int rh_chart_parse(RhChart *c, const char *text, char *err, size_t errlen)
{
    memset(c, 0, sizeof *c);
    c->format = 1;
    c->whiff_timing = RH_WHIFF_MISS;
    c->match.costume[0] = c->match.costume[1] = -1;
    c->per_bar = 4;
    Pend *pd = calloc(1, sizeof *pd);
    char *line = malloc(RH_VAL), *raw = malloc(RH_VAL), *v = malloc(RH_VAL);
    if (pd) pd->nw = calloc(RH_NOTES, sizeof *pd->nw), pd->nt = calloc(RH_NOTES, sizeof *pd->nt);
    int rc = -1;
    if (!pd || !pd->nw || !pd->nt || !line || !raw || !v) snprintf(err, errlen, "out of memory");
    else {
        rc = parse(c, pd, text, line, raw, v, err, errlen);
        if (rc == 0) rc = finish(c, pd, err, errlen);
    }
    if (pd) {
        for (s32 i = 0; i < RH_SCENES; i++) free(pd->remap[i]), free(pd->notes[i]);
        free(pd->top_notes);
        free(pd->nw), free(pd->nt);
    }
    free(pd), free(line), free(raw), free(v);
    return rc;
}

int rh_chart_load(RhChart *c, const char *path, char *err, size_t errlen)
{
    FILE *f = fopen(path, "rb");
    if (!f) return snprintf(err, errlen, "%s: can't open", path), -1;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = n >= 0 ? malloc((size_t)n + 1) : NULL;
    if (!buf || fread(buf, 1, (size_t)n, f) != (size_t)n) {
        free(buf);
        fclose(f);
        return snprintf(err, errlen, "%s: can't read", path), -1;
    }
    buf[n] = 0;
    fclose(f);
    char perr[400];
    int rc = rh_chart_parse(c, buf, perr, sizeof perr);
    free(buf);
    if (rc) return snprintf(err, errlen, "%s: %s", path, perr), -1;
    if (c->music[0] && c->music[0] != '/') {   // relative to the chart's folder
        const char *slash = strrchr(path, '/');
        if (slash) {
            char m[sizeof c->music];
            snprintf(m, sizeof m, "%.*s/%s", (int)(slash - path), path, c->music);
            snprintf(c->music, sizeof c->music, "%s", m);
        }
    }
    return 0;
}

// --- play ------------------------------------------------------------------------------------------------------------

void rh_play_init(RhPlay *p, const RhChart *c)
{
    memset(p, 0, sizeof *p);
    static TtNote notes[RH_NOTES];
    for (s32 i = 0; i < c->nnote; i++) {
        memset(&notes[i], 0, sizeof notes[i]);
        notes[i].tick = c->note[i].t, notes[i].lane = c->note[i].lane;
        snprintf(notes[i].label, sizeof notes[i].label, "%s", c->note[i].lane == TTL_CSTICK ? "C" : c->note[i].lane == TTL_DPAD ? "+" : rh_lane_name(c->note[i].lane));
    }
    timingtest_judge_init(&p->judge, notes, c->nnote);
    p->whiff_ev = p->whiff_scene = p->pend_ev = -1;
    p->whiff_at = p->pend_at = -1;
    for (s32 i = 0; i < c->nnote && i < RH_NOTES; i++) {
        const RhNoteDef *d = &c->note[i];
        if (d->hold_ms <= 0.0 || !rh_lane_holdable(d->lane)) continue;
        s32 end = round_tick((d->ms + d->hold_ms) * 0.06);
        if (end <= d->t) end = d->t + 1;
        p->hold[i] = (TtHold){ .end = (f32)end, .state = TT_HOLD_WAIT, .rel = TTJ_NONE, .stick = d->lane == TTL_STICK || d->lane == TTL_CSTICK };
        p->nhold++;
    }
    p->last_rel = p->dpad_pend_note = -1;
    p->dpad_pad = (f64)RH_DPAD_PAD_MS * 0.06;
    p->dpad_last = -1e9;
    p->stick_link = 100.0 * 0.06;
}

void rh_play_set_dpad_padding(RhPlay *p, f64 ms) { p->dpad_pad = (ms > 0.0 ? ms : 0.0) * 0.06; }
void rh_play_set_stick_link(RhPlay *p, f64 ms) { p->stick_link = (ms > 0.0 ? ms : 0.0) * 0.06; }

f64 rh_stick_grace(const RhPlay *p, s32 i)
{
    const f64 half = ((f64)p->hold[i].end - (f64)p->judge.notes[i].tick) * 0.5;
    return half < RH_STICK_GRACE ? half : RH_STICK_GRACE;
}

// A stick hold still held: kept once it is past its end, and past where an end before the grace window could still be reported (the
// detector decides a stick's end up to hold_link_ms after it).
static bool stick_kept_at(const RhPlay *p, s32 i, f64 now)
{
    const f64 e = (f64)p->hold[i].end, late = e - rh_stick_grace(p, i) + p->stick_link;
    return now >= (late > e ? late : e);
}

s32 rh_play_last_tick(const RhPlay *p)
{
    s32 last = 0;
    for (s32 i = 0; i < p->judge.n; i++) {
        s32 t = p->judge.notes[i].tick + (s32)timingtest_max_window() + 1;
        if (p->hold[i].state != TT_HOLD_NONE) {
            const s32 e = (s32)ceil((f64)p->hold[i].end + RH_REL_GOOD) + 1;
            if (e > t) t = e;
        }
        if (t > last) last = t;
    }
    return last;
}

// A hold's release decided: DONE / AUTO add one to the combo, BROKEN / DROPPED end it (DROPPED: its press's MISS already did).
static void hold_decide(RhPlay *p, s32 i, u8 state, u8 rel, f32 off, s32 now)
{
    TtHold *h = &p->hold[i];
    h->state = state, h->rel = rel, h->rel_off = off, h->rel_at = now;
    if (p->dpad_pend_note == i) p->dpad_pend_note = -1;
    if (state == TT_HOLD_DROPPED) return;
    p->last_rel = i;
    TtJudge *j = &p->judge;
    if (state == TT_HOLD_BROKEN) j->combo = 0;
    else if (++j->combo > j->max_combo) j->max_combo = j->combo;
}

// A release of hold i at song tick `tick`: judged by its offset from the end (rhythm_chart.h "HOLD NOTES").
static void hold_release(RhPlay *p, s32 i, f64 tick, s32 now)
{
    const f64 off = tick - (f64)p->hold[i].end, a = fabs(off);
    if (p->hold[i].stick) {   // a stick hold: kept when it ended inside the grace window before its end (or after), else broken
        if (off < -rh_stick_grace(p, i)) hold_decide(p, i, TT_HOLD_BROKEN, TTJ_MISS, (f32)off, now);
        else hold_decide(p, i, TT_HOLD_DONE, RH_STICK_KEPT, (f32)(off < 0.0 ? off : 0.0), now);
        return;
    }
    if (off < -RH_REL_GOOD) hold_decide(p, i, TT_HOLD_BROKEN, TTJ_MISS, (f32)off, now);
    else if (off > RH_REL_GOOD) hold_decide(p, i, TT_HOLD_AUTO, RH_REL_AUTO, 0.0F, now);   // (the advance hadn't come to it yet)
    else hold_decide(p, i, TT_HOLD_DONE, a <= RH_REL_EXCELLENT ? TTJ_EXCELLENT : a <= RH_REL_GREAT ? TTJ_GREAT : TTJ_GOOD, (f32)off, now);
}

static void holds_heads(RhPlay *p, s32 now);

static void fire(RhPlay *p, const RhChart *c, s32 ev, s32 sc, s32 at, RhFire *out)
{
    p->whiff_ev = ev, p->whiff_at = at, p->whiff_scene = sc;
    p->pend_ev = -1, p->pend_at = -1;
    p->fired++;
    const s32 s0 = c->scene[sc].start, s1 = rh_scene_end(c, sc);
    for (s32 i = 0; i < p->judge.n; i++)   // the scene's notes left are dead
        if (p->judge.notes[i].judgment == TTJ_NONE && p->judge.notes[i].tick >= s0 && p->judge.notes[i].tick < s1) {
            timingtest_judge_kill(&p->judge, i, at);
            p->dead++;
        }
    holds_heads(p, at);
    *out = (RhFire){ ev, at, sc };
}

static bool whiff_live(const RhPlay *p, s32 sc) { return p->whiff_ev >= 0 && p->whiff_scene == sc; }

// The notes judged MISS at `now` (not dead ones): the first that is in a whiff span of the scene playing starts its whiff (MISS timing) or schedules it (FIXED).
static bool misses(RhPlay *p, const RhChart *c, s32 now, RhFire *out)
{
    const s32 sc_now = rh_scene_at(c, now);
    for (s32 i = 0; i < p->judge.n; i++) {
        const TtNote *nt = &p->judge.notes[i];
        if (nt->judgment != TTJ_MISS || nt->judged_at != now) continue;
        const s32 e = c->note[i].whiff;
        if (e < 0) continue;
        const RhWhiff *w = &c->whiff[e];
        if (w->scene != sc_now || whiff_live(p, sc_now)) continue;   // (a span whose scene is over, or a scene already broken)
        if (w->timing == RH_WHIFF_FIXED) {
            if (p->pend_ev < 0) p->pend_ev = e, p->pend_at = w->fixed_at > now ? w->fixed_at : now;
            continue;
        }
        fire(p, c, e, sc_now, now, out);
        return true;
    }
    return false;
}

// The holds whose press was judged (a press, an advance's MISS, a whiff's dead note): ON when hit, DROPPED when a MISS.
static void holds_heads(RhPlay *p, s32 now)
{
    for (s32 i = 0; i < p->judge.n; i++) {
        if (p->hold[i].state != TT_HOLD_WAIT || p->judge.notes[i].judgment == TTJ_NONE) continue;
        if (p->judge.notes[i].judgment == TTJ_MISS) hold_decide(p, i, TT_HOLD_DROPPED, TTJ_MISS, 0.0F, now);
        else p->hold[i].state = TT_HOLD_ON;
    }
}

bool rh_play_press(RhPlay *p, const RhChart *c, s32 lane, f64 tick, s32 now, RhFire *out)
{
    if (lane == TTL_DPAD) {   // the D-pad padding: a press this soon after the last is that one (a diagonal, a roll): ignored, its hold goes on
        if (tick - p->dpad_last < p->dpad_pad) {
            p->dpad_ignored++;
            p->dpad_pend_note = -1;
            return false;
        }
        p->dpad_last = tick;
        if (p->dpad_pend_note >= 0) hold_release(p, p->dpad_pend_note, p->dpad_pend, now);   // (a let-go D-pad hold, its padding over)
    }
    const s32 judged = p->judge.judged;
    const s32 ni = timingtest_judge_press(&p->judge, lane, 0, tick, now);
    if (ni >= 0 && p->hold[ni].state == TT_HOLD_WAIT) {
        if (p->judge.notes[ni].judgment == TTJ_MISS) hold_decide(p, ni, TT_HOLD_DROPPED, TTJ_MISS, 0.0F, now);
        else p->hold[ni].state = TT_HOLD_ON;
    }
    return p->judge.judged != judged && misses(p, c, now, out);
}

void rh_play_release(RhPlay *p, const RhChart *c, s32 lane, f64 tick, s32 now)
{
    (void)c;
    s32 hi = -1;   // the hold of this lane being held (the latest pressed, should there be two)
    for (s32 i = 0; i < p->judge.n; i++)
        if (p->hold[i].state == TT_HOLD_ON && p->judge.notes[i].lane == lane) hi = i;
    if (hi < 0) return;
    if (lane == TTL_DPAD && tick - p->dpad_last < p->dpad_pad) {   // (inside the padding: a direction may follow, which keeps it held)
        p->dpad_pend_note = hi, p->dpad_pend = tick;
        return;
    }
    hold_release(p, hi, tick, now);
}

bool rh_play_advance(RhPlay *p, const RhChart *c, s32 now, RhFire *out)
{
    const s32 judged = p->judge.judged;
    timingtest_judge_advance(&p->judge, (f64)now, now);
    if (p->judge.judged != judged) holds_heads(p, now);
    if (p->dpad_pend_note >= 0 && (f64)now >= p->dpad_last + p->dpad_pad) hold_release(p, p->dpad_pend_note, p->dpad_pend, now);
    for (s32 i = 0; i < p->judge.n; i++) {   // held past the end and the release window: done by itself (a stick hold: kept at its end)
        if (p->hold[i].state != TT_HOLD_ON) continue;
        if (p->hold[i].stick) {
            if (stick_kept_at(p, i, (f64)now)) hold_decide(p, i, TT_HOLD_DONE, RH_STICK_KEPT, 0.0F, now);
        } else if ((f64)now > (f64)p->hold[i].end + RH_REL_GOOD) hold_decide(p, i, TT_HOLD_AUTO, RH_REL_AUTO, 0.0F, now);
    }
    if (p->judge.judged != judged && misses(p, c, now, out)) return true;
    if (p->pend_ev >= 0 && now >= p->pend_at) {
        const s32 sc = c->whiff[p->pend_ev].scene;
        if (rh_scene_at(c, now) != sc) {   // (its scene ended first)
            p->pend_ev = -1;
            return false;
        }
        fire(p, c, p->pend_ev, sc, now, out);
        return true;
    }
    return false;
}

void rh_play_report(const RhPlay *p, RhReport *o)
{
    const TtJudge *j = &p->judge;
    memset(o, 0, sizeof *o);
    o->notes = j->n, o->judged = j->judged, o->extras = j->extras, o->combo = j->combo, o->max_combo = j->max_combo;
    memcpy(o->counts, j->counts, sizeof o->counts);
    o->accuracy = timingtest_accuracy(j), o->score = j->score, o->grade = timingtest_grade(j);
    f64 sum = 0.0, abs_sum = 0.0;
    for (s32 i = 0; i < j->n; i++) {
        const TtNote *nt = &j->notes[i];
        const u8 l = nt->lane < TTL_COUNT ? nt->lane : 0;
        o->lane[l].notes++;
        if (nt->judgment < TTJ_COUNT) o->lane[l].counts[nt->judgment]++;
        if (nt->judgment < TTJ_EXCELLENT || nt->judgment > TTJ_GOOD) continue;
        const f64 ms = (f64)nt->off / 0.06;   // (ticks: 60 a second)
        sum += ms, abs_sum += fabs(ms), o->hit++;
        o->early += ms < -1.0, o->late += ms > 1.0;
        o->lane[l].hit++, o->lane[l].mean_ms += ms;
    }
    if (o->hit) o->mean_ms = sum / o->hit, o->mean_abs_ms = abs_sum / o->hit;
    for (s32 l = 0; l < TTL_COUNT; l++)
        if (o->lane[l].hit) o->lane[l].mean_ms /= o->lane[l].hit;
    // the holds' releases: one more judgment each in the accuracy (broken / dropped: 0)
    f64 rsum = 0.0, rabs = 0.0, wsum = 0.0;
    s32 decided = 0;
    for (s32 i = 0; i < j->n; i++) {
        const TtHold *h = &p->hold[i];
        if (h->state == TT_HOLD_NONE) continue;
        h->stick ? o->stick_holds++ : o->holds++;
        if (h->state == TT_HOLD_WAIT || h->state == TT_HOLD_ON) continue;
        decided++;
        wsum += timingtest_judgment_weight(h->rel);
        if (h->stick) {   // (the stick holds apart: kept, broken, dropped)
            if (h->state == TT_HOLD_DONE) o->stick_kept++;
            else if (h->state == TT_HOLD_BROKEN) o->stick_broken++;
            else if (h->state == TT_HOLD_DROPPED) o->stick_dropped++;
        } else if (h->state == TT_HOLD_BROKEN) o->broken++;
        else if (h->state == TT_HOLD_DROPPED) o->dropped++;
        else {
            o->rel_counts[h->rel]++;
            if (h->state == TT_HOLD_AUTO) o->rel_auto++;
            else {
                const f64 ms = (f64)h->rel_off / 0.06;
                rsum += ms, rabs += fabs(ms), o->rel_hit++;
                o->rel_early += ms < -1.0, o->rel_late += ms > 1.0;
            }
        }
    }
    if (o->rel_hit) o->rel_mean_ms = rsum / o->rel_hit, o->rel_mean_abs_ms = rabs / o->rel_hit;
    o->dpad_ignored = p->dpad_ignored;
    if (o->holds || o->stick_holds) {   // (as timingtest_accuracy: over what's judged, or all of it once finished)
        const s32 den = (j->finished ? j->n : j->judged) + (j->finished ? o->holds + o->stick_holds : decided);
        o->accuracy = den > 0 ? 100.0 * (j->acc_sum + wsum) / (f64)den : 0.0;
        o->grade = timingtest_grade_of(o->accuracy);
    }
}

s32 rh_play_whiff(const RhPlay *p, const RhChart *c, s32 t)
{
    if (p->whiff_ev < 0 || t < p->whiff_at || t >= rh_scene_end(c, p->whiff_scene)) return -1;
    return p->whiff_ev;
}

void rh_play_finish(RhPlay *p, s32 now)
{
    timingtest_judge_finish(&p->judge, now);
    holds_heads(p, now);
    if (p->dpad_pend_note >= 0) hold_release(p, p->dpad_pend_note, p->dpad_pend, now);
    for (s32 i = 0; i < p->judge.n; i++)   // (a hold still held when it all stops: let go now)
        if (p->hold[i].state == TT_HOLD_ON) hold_release(p, i, (f64)now, now);
}
