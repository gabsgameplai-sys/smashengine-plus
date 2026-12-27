// app_rhythm — the rhythm mode's chart and play rules (rhythm_chart.h): the chart parser (format 2, and format 1 read), pad scripts, the time
// remap, and the judge with whiffs (a MISS in a span cuts on the miss's tick or at the span's fixed tick; the broken scene's notes die; a whiff
// ends at the next scene). And rhythm_take.h: the hit detector (stick motion), takes, the take time mapping, combine, the latency calibration.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rhythm_chart.h"
#include "rhythm_take.h"

static int fails;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); fails++; } else printf("ok: %s\n", msg); } while (0)

static const char *kChart =
    "# two combo scenes, one whiff\n"
    "music = \"song.wav\"\n"
    "end = 400\n"
    "[[scene]]\n"
    "name = \"jab\"\n"
    "start = 0\n"
    "p1 = \"10:A;12:-;30:-:0:127\"\n"
    "remap = \"0:0;60:60;120:90\"\n"
    "[[scene]]\n"
    "name = \"smash\"\n"
    "start = 200\n"
    "p2_percent = 50\n"
    "p1_x = -30\n"
    "[[whiff]]\n"
    "name = \"punish\"\n"
    "p2 = \"0:A:-127\"\n"
    "[[note]]\n"
    "t = 100\n"
    "lane = \"A\"\n"
    "whiff = \"punish\"\n"
    "[[note]]\n"
    "t = 60\n"
    "lane = \"STICK\"\n"
    "dir = \"R\"\n"
    "whiff = \"punish\"\n"
    "[[note]]\n"
    "t = 150\n"
    "lane = \"B\"\n"
    "[[note]]\n"
    "t = 250\n"
    "lane = \"A\"\n";

static RhChart C;
static RhPlay P;

// Step song ticks lo..hi with the presses (tick, lane) given; returns the whiff fire (ev -1: none) of the first cut.
static RhFire run(const RhChart *c, RhPlay *p, s32 hi, const s32 (*pr)[2], s32 npr)
{
    RhFire f = { -1, -1, -1 }, o;
    for (s32 t = 0; t <= hi; t++) {
        for (s32 k = 0; k < npr; k++)
            if (pr[k][0] == t && rh_play_press(p, c, pr[k][1], (f64)t, t, &o) && f.ev < 0) f = o;
        if (rh_play_advance(p, c, t, &o) && f.ev < 0) f = o;
    }
    return f;
}

// --- format 2 -----------------------------------------------------------------------------------------------------------------------

static void test_format2(void)
{
    char err[400];
    static RhChart F, G;
    // top-level notes at absolute times, every lane
    const char *k2 = "format = 2\ntitle = \"t\"\n[beats]\nbpm = 120\noffset_ms = 0\n";
    const char *k2n = "format = 2\nnotes = [\"500ms A\", \"1b B\", \"1000.5ms X\", \"1250ms Y\", \"90 L\", \"1600ms R\", \"1700ms Z\", \"1800ms STICK\", \"1900ms CSTICK\", \"2000ms DPAD\"]\n"
                      "[beats]\nbpm = 120\n";
    int rc = rh_chart_parse(&F, k2n, err, sizeof err);
    CHECK(rc == 0 && F.format == 2 && F.nnote == 10, "format 2: top-level notes parse (ten lanes, times in ms, beats and ticks)");
    if (rc) printf("    %s\n", err);
    bool lanes = true;
    static const s32 want[10] = { TTL_A, TTL_B, TTL_X, TTL_Y, TTL_L, TTL_R, TTL_Z, TTL_STICK, TTL_CSTICK, TTL_DPAD };
    for (s32 i = 0; i < 10 && i < F.nnote; i++) lanes = lanes && F.note[i].lane == want[i] && F.note[i].src == RH_NOTE_TOP && F.note[i].whiff == -1;
    CHECK(lanes && F.note[0].t == 30 && fabs(F.note[2].ms - 1000.5) < 1e-6 && F.note[2].t == 60 && F.note[4].t == 90 && fabs(F.note[4].ms - 1500.0) < 1e-6,
          "format 2: lanes in order, exact ms kept, the tick rounded");
    CHECK(rh_chart_parse(&F, k2, err, sizeof err) == 0 && F.nnote == 0 && F.nscene == 0, "format 2: a chart with a beat map alone");
    // the round trip: a format-1 chart (scene notes, a [[note]] whiff table, comments) written as format 2 with one note added
    const char *k1 =
        "# my chart\n"
        "format = 1\n"
        "title = \"Old\"   # its title\n"
        "\n"
        "[beats]\n"
        "bpm = 120\n"
        "\n"
        "# the jab\n"
        "[[scene]]\n"
        "name = \"jab\"\n"
        "start = \"0b\"\n"
        "notes = [\n"
        "  \"1b A\",\n"
        "  \"2b STICK R\",   # a flick\n"
        "]\n"
        "p1 = [\"27:A\", \"29:-\"]\n"
        "[[whiff]]\n"
        "name = \"w\"\n"
        "[[note]]\n"
        "t = \"3b\"\n"
        "lane = \"JUMP\"\n"
        "whiff = \"w\"\n";
    rc = rh_chart_parse(&F, k1, err, sizeof err);
    CHECK(rc == 0 && F.nnote == 3 && F.format == 1, "round trip: the format-1 source parses");
    if (rc) printf("    %s\n", err);
    RhNoteDef keep[8];
    s32 nk = 0;
    for (s32 i = 0; i < F.nnote; i++)
        if (F.note[i].src != RH_NOTE_TABLE) keep[nk++] = F.note[i];
    keep[nk++] = (RhNoteDef){ .t = 0, .ms = 1234.5, .lane = TTL_DPAD, .src = RH_NOTE_TOP, .whiff = -1 };
    char *t = rh_chart_notes_text(k1, keep, nk);
    rc = t ? rh_chart_parse(&G, t, err, sizeof err) : -1;
    CHECK(rc == 0 && G.format == 2 && G.nnote == 4, "round trip: written as format 2, it parses back with every note");
    if (rc) printf("    %s\n%s\n", err, t ? t : "");
    bool same = rc == 0;
    for (s32 i = 0; same && i < G.nnote; i++) {
        const RhNoteDef *n = &G.note[i];
        if (n->src == RH_NOTE_TABLE) same = n->lane == TTL_X && n->whiff == 0 && n->t == 90;
        else {
            bool found = false;
            for (s32 k = 0; k < nk; k++) found = found || (keep[k].lane == n->lane && fabs(keep[k].ms - n->ms) < 0.05 && n->src == RH_NOTE_TOP);
            same = found;
        }
    }
    CHECK(same, "round trip: the notes' lanes and times (to 0.1 ms) come back; the whiff table's note stays its own");
    CHECK(t && strstr(t, "# my chart\nformat = 2\ntitle = \"Old\"   # its title\n") && strstr(t, "\"1234.5ms DPAD\"") && strstr(t, "\n# the jab\n[[scene]]") &&
              !strstr(t, "a flick") && strstr(t, "p1 = [\"27:A\", \"29:-\"]") && strstr(t, "lane = \"JUMP\""),
          "round trip: format 2, the notes at the top, the scene's notes key gone, the rest as written");
    // a second write of the format-2 text replaces its notes (none left: an empty list)
    char *t2 = t ? rh_chart_notes_text(t, NULL, 0) : NULL;
    rc = t2 ? rh_chart_parse(&G, t2, err, sizeof err) : -1;
    CHECK(rc == 0 && G.nnote == 1 && G.note[0].src == RH_NOTE_TABLE && t2 && strstr(t2, "notes = []") && !strstr(t2, "1234.5"), "round trip: written again, the list replaced");
    free(t), free(t2);
    // no format line: one is added with the notes
    const char *nof = "title = \"x\"\n[beats]\nbpm = 100\n";
    RhNoteDef one = { .ms = 600.0, .lane = TTL_A, .whiff = -1 };
    t = rh_chart_notes_text(nof, &one, 1);
    rc = t ? rh_chart_parse(&G, t, err, sizeof err) : -1;
    CHECK(rc == 0 && G.format == 2 && G.nnote == 1 && G.note[0].t == 36 && G.bpm == 100.0, "notes text: no format line: format 2 added, the beat map kept");
    if (rc) printf("    %s\n%s\n", err, t ? t : "");
    free(t);

    // --- contest areas (format 4: [[contest]]) ---
    const char *k4 = "format = 4\nnotes = [\"1000ms A\", \"2000ms B\"]\n[beats]\nbpm = 120\n"
                     "[[contest]]\nstart = \"500ms\"\nfinalize = \"2500ms\"\nblow = \"3500ms\"\n"
                     "# the second\n[[contest]]\nstart = \"8b\"\nend = 360\nfinalize = 330\nblow = \"7000ms\"\nko = true\n";
    rc = rh_chart_parse(&F, k4, err, sizeof err);
    CHECK(rc == 0 && F.ncontest == 2 && F.contest[0].start == 30 && F.contest[0].end == 150 && F.contest[0].finalize == 150 && F.contest[0].blow == 210 && !F.contest[0].ko &&
              F.contest[1].start == 240 && F.contest[1].end == 360 && F.contest[1].finalize == 330 && F.contest[1].blow == 420 && F.contest[1].ko,
          "contest areas: start / end (default: finalize) / finalize / blow / ko read, in ticks and ms or beats");
    if (rc) printf("    %s\n", err);
    static const struct { const char *text, *why; } kBad[] = {
        { "format = 2\n[[contest]]\nstart = 0\nfinalize = 60\nblow = 120\n", "a [[contest]] in a format 2 chart is refused (it needs format 4)" },
        { "format = 4\n[[contest]]\nstart = 0\nfinalize = 60\nblow = 60\n", "a blow on its finalize point is refused (strictly after)" },
        { "format = 4\n[[contest]]\nstart = 0\nend = 50\nfinalize = 60\nblow = 120\n", "a finalize point past the span's end is refused" },
        { "format = 4\n[[contest]]\nstart = 100\nfinalize = 60\nblow = 120\n", "a finalize point before the start is refused" },
        { "format = 4\n[[contest]]\nstart = 0\nfinalize = 60\n", "an area without a blow is refused" },
        { "format = 4\n[[contest]]\nstart = 0\nfinalize = 60\nblow = 120\n[[contest]]\nstart = 30\nfinalize = 90\nblow = 200\n", "overlapping areas are refused" },
        { "format = 5\n", "a format past this build's is refused" },
    };
    for (size_t i = 0; i < sizeof kBad / sizeof kBad[0]; i++) CHECK(rh_chart_parse(&G, kBad[i].text, err, sizeof err) != 0, kBad[i].why);
    // written back: a format-2 chart gets its areas at the end and format 4; written with none, the tables go and the rest stays
    RhContest two[2] = { F.contest[1], F.contest[0] };   // (out of order: written in time order)
    char *k2w = rh_chart_notes_text(k1, keep, nk);   // (the studio writes the notes first: format 2)
    char *t4 = k2w ? rh_chart_contests_text(k2w, two, 2) : NULL;
    free(k2w);
    rc = t4 ? rh_chart_parse(&G, t4, err, sizeof err) : -1;
    CHECK(rc == 0 && G.format == 4 && G.ncontest == 2 && G.contest[0].start == F.contest[0].start && G.contest[0].blow == F.contest[0].blow && G.contest[1].end == 360 &&
              G.contest[1].finalize == 330 && G.contest[1].ko && fabs(G.contest[1].blow_ms - 7000.0) < 0.05 && G.nnote == 4 && G.nscene == 1,
          "contests text: the areas written (time order, ms) and read back, format raised to 4, the rest of the chart as it was");
    if (rc) printf("    %s\n%s\n", err, t4 ? t4 : "");
    char *t5 = t4 ? rh_chart_contests_text(t4, NULL, 0) : NULL;
    rc = t5 ? rh_chart_parse(&G, t5, err, sizeof err) : -1;
    CHECK(rc == 0 && G.ncontest == 0 && t5 && !strstr(t5, "[[contest]]") && strstr(t5, "lane = \"JUMP\"") && G.nscene == 1, "contests text: written with none, every [[contest]] table is gone");
    char *t6 = t4 ? rh_chart_contests_text(t4, two, 2) : NULL;
    CHECK(t6 && t4 && !strcmp(t6, t4), "contests text: written again with the same areas, the text is the same (no drift)");
    free(t4), free(t5), free(t6);
    bool warn = false;
    RhContest a = { .start = 0, .end = 60, .finalize = 60, .blow = 90, .start_ms = 0.0, .end_ms = 1000.0, .finalize_ms = 1000.0, .blow_ms = 1500.0 };
    CHECK(rh_contest_check(&a, RH_CONTEST_GAP_MS, &warn) == NULL && warn, "a 500 ms finalize-to-blow gap is accepted with a warning (under RH_CONTEST_GAP_MS)");
    a.blow = 130, a.blow_ms = 2166.7;
    CHECK(rh_contest_check(&a, RH_CONTEST_GAP_MS, &warn) == NULL && !warn, "a gap of RH_CONTEST_GAP_MS or more is fine");
}

// --- the hit detector ---------------------------------------------------------------------------------------------------------------

// The STICK hits of a main-stick x trace sampled every `dt` ms (y 0).
static s32 stick_hits(const f32 *x, s32 n, f64 dt)
{
    RhDetect d;
    rh_detect_init(&d, NULL);
    s32 hits = 0;
    for (s32 i = 0; i < n; i++) {
        PadFrame p = { 0 };
        p.sx = (s8)lrintf(x[i] * 127.0F);
        RhLaneHit h[RH_LANES];
        const s32 k = rh_detect_feed(&d, p, (f64)i * dt, h);
        for (s32 j = 0; j < k; j++) hits += h[j].lane == TTL_STICK;
    }
    return hits;
}

// A trace from (ms, x) keyframes, linear between them, sampled every dt ms.
static s32 keyed(const f64 (*kf)[2], s32 nk, f64 dt, f32 *out, s32 max)
{
    s32 n = 0;
    for (f64 t = 0.0; t <= kf[nk - 1][0] && n < max; t += dt) {
        s32 i = 0;
        while (i + 1 < nk && kf[i + 1][0] < t) i++;
        const f64 a = kf[i][0], b = i + 1 < nk ? kf[i + 1][0] : a;
        const f64 u = b > a ? (t - a) / (b - a) : 0.0;
        out[n++] = (f32)(kf[i][1] + (i + 1 < nk ? (kf[i + 1][1] - kf[i][1]) * u : 0.0));
    }
    return n;
}

static void test_detector(void)
{
    static f32 tr[4000];
    const f64 F = 1000.0 / 60.0;
    // 60 Hz frames, as the rhythm mode samples them
    {
        static const f32 flick[] = { 0, 0, 0, 0, 0, 0, -0.5F, -1, -1, -0.4F, 0.15F, 0, 0, 0, 0, 0, 0, 0 };
        CHECK(stick_hits(flick, (s32)(sizeof flick / sizeof flick[0]), F) == 1, "stick: flick and release (spring back with an overshoot) = 1");
        static const f32 snap[] = { 0, 0, 0, 0, -1, 0, 0, 0, 0 };
        CHECK(stick_hits(snap, 9, F) == 1, "stick: a one-frame snap out and back = 1");
        s32 n = 0;
        for (s32 i = 0; i < 5; i++) tr[n++] = 0;
        for (s32 i = 0; i < 20; i++) tr[n++] = -1;
        tr[n++] = -0.3F, tr[n++] = 0.4F;
        for (s32 i = 0; i < 20; i++) tr[n++] = 1;
        CHECK(stick_hits(tr, n, F) == 2, "stick: left, hold, right = 2");
        n = 0;
        for (s32 i = 0; i < 5; i++) tr[n++] = 0;
        for (s32 i = 0; i < 20; i++) tr[n++] = -1;
        for (s32 i = 0; i < 20; i++) tr[n++] = 0;
        CHECK(stick_hits(tr, n, F) == 1, "stick: left, hold, back to the centre = 1 (a return to the centre is no hit)");
        n = 0;
        for (s32 i = 0; i <= 120; i++) tr[n++] = -(f32)i / 120.0F;   // two seconds to the rim
        for (s32 i = 0; i <= 120; i++) tr[n++] = -1.0F + 2.0F * (f32)i / 120.0F;
        CHECK(stick_hits(tr, n, F) == 0, "stick: a slow drift across = 0");
        u32 seed = 12345;
        n = 0;
        RhDetect d;
        rh_detect_init(&d, NULL);
        s32 hits = 0;
        for (s32 i = 0; i < 600; i++) {   // ten seconds of +-0.12 noise on both axes of both sticks
            PadFrame p = { 0 };
            s8 *ax[4] = { &p.sx, &p.sy, &p.cx, &p.cy };
            for (s32 k = 0; k < 4; k++) {
                seed = seed * 1664525u + 1013904223u;
                *ax[k] = (s8)((s32)(seed >> 24) % 31 - 15);
            }
            RhLaneHit h[RH_LANES];
            hits += rh_detect_feed(&d, p, (f64)i * F, h);
        }
        CHECK(hits == 0, "stick: jitter at neutral (both sticks) = 0");
        static const f32 lrl[] = { 0, 0, 0, 0, 0, -0.6F, -1, -0.2F, 0.5F, 1, 0.3F, -0.5F, -1, -0.4F, 0, 0, 0, 0 };
        CHECK(stick_hits(lrl, (s32)(sizeof lrl / sizeof lrl[0]), F) == 3, "stick: rapid left-right-left = 3");
        static const f32 lrl2[] = { 0, 0, 0, 0, -1, 1, -1, 0, 0, 0 };
        CHECK(stick_hits(lrl2, 10, F) == 3, "stick: rapid left-right-left, one frame each = 3");
    }
    // 1 kHz samples (a studio polling faster): the same answers
    {
        static const f64 flick[][2] = { { 0, 0 }, { 100, 0 }, { 130, -1 }, { 140, -1 }, { 165, 0.12 }, { 180, 0 }, { 400, 0 } };
        CHECK(stick_hits(tr, keyed(flick, 7, 1.0, tr, 4000), 1.0) == 1, "stick 1 kHz: flick and release = 1");
        static const f64 lhr[][2] = { { 0, 0 }, { 100, 0 }, { 125, -1 }, { 400, -1 }, { 440, 1 }, { 700, 1 } };
        CHECK(stick_hits(tr, keyed(lhr, 6, 1.0, tr, 4000), 1.0) == 2, "stick 1 kHz: left, hold, right = 2");
        static const f64 drift[][2] = { { 0, 0 }, { 2000, -1 }, { 3500, 0.8 } };
        CHECK(stick_hits(tr, keyed(drift, 3, 1.0, tr, 4000), 1.0) == 0, "stick 1 kHz: a slow drift = 0");
        static const f64 lrl[][2] = { { 0, 0 }, { 100, 0 }, { 125, -1 }, { 175, 1 }, { 225, -1 }, { 260, 0 }, { 500, 0 } };
        CHECK(stick_hits(tr, keyed(lrl, 7, 1.0, tr, 4000), 1.0) == 3, "stick 1 kHz: rapid left-right-left = 3");
    }
    // the other lanes: a held button is one hit, a trigger's analog and click one press, the D-pad's diagonal one hit, the C-stick as the stick
    {
        RhDetect d;
        rh_detect_init(&d, NULL);
        PadFrame seq[12];
        memset(seq, 0, sizeof seq);
        seq[1].buttons = PAD_A | PAD_Y;
        seq[2].buttons = PAD_A;
        seq[3].l = 100;                          // L's analog past 80 ...
        seq[4].l = 255, seq[4].buttons = PAD_L;  // ... then its click: the same press
        seq[5].buttons = PAD_DUP;
        seq[6].buttons = PAD_DUP | PAD_DRIGHT;   // (the diagonal a frame later: the same hit)
        seq[9].buttons = PAD_DLEFT;              // (a new press past the 60 ms D-pad padding: a new hit)
        seq[8].cx = -127;
        seq[10].buttons = PAD_X | PAD_B | PAD_Z | PAD_R;
        s32 count[RH_LANES] = { 0 };
        for (s32 i = 0; i < 12; i++) {
            RhLaneHit h[RH_LANES];
            const s32 k = rh_detect_feed(&d, seq[i], (f64)i * F, h);
            for (s32 j = 0; j < k; j++) count[h[j].lane]++;
        }
        CHECK(count[TTL_A] == 1 && count[TTL_Y] == 1 && count[TTL_L] == 1 && count[TTL_DPAD] == 2 && count[TTL_CSTICK] == 1 && count[TTL_X] == 1 &&
                  count[TTL_B] == 1 && count[TTL_Z] == 1 && count[TTL_R] == 1 && count[TTL_STICK] == 0,
              "buttons: a held A once, L's analog + click once, a D-pad diagonal once (then left again), the C-stick flick");
    }
    // the tunables: one file / string sets them; the text written reads back
    {
        RhStickCfg c = rh_stick_default();
        CHECK(rh_stick_apply(&c, "travel=0.6, neutral = 0.2,bogus=1") == 2 && fabsf(c.travel - 0.6F) < 1e-6F && fabsf(c.neutral - 0.2F) < 1e-6F,
              "tunables: key=value pairs set, unknown keys skipped");
        char *t = rh_stick_text(&c);
        RhStickCfg b = rh_stick_default();
        CHECK(t && rh_stick_apply(&b, t) == 12 && fabsf(b.travel - 0.6F) < 1e-6F && fabsf(b.rest_ms - c.rest_ms) < 1e-6F, "tunables: stick.toml's text reads back");
        free(t);
        static const f32 small[] = { 0, 0, 0, 0, 0, -0.5F, -0.5F, -0.5F, 0, 0, 0 };   // half a throw
        RhDetect d;
        rh_detect_init(&d, &c);
        s32 hits = 0;
        for (s32 i = 0; i < 11; i++) {
            PadFrame p = { 0 };
            p.sx = (s8)lrintf(small[i] * 127.0F);
            RhLaneHit h[RH_LANES];
            hits += rh_detect_feed(&d, p, (f64)i * F, h);
        }
        CHECK(hits == 0 && stick_hits(small, 11, F) == 1, "tunables: a half-throw tilt is a hit at travel 0.45, none at 0.6");
    }
}

// --- takes ----------------------------------------------------------------------------------------------------------------------------

// (holds: a sample's song ms when the song started at 0 with the sample clock, at the map's speed, no latency)
static f64 take_song_08(void *u, f64 ms) { return ms * *(const f64 *)u; }

static void test_takes(void)
{
    char err[200];
    RhTake a = { 0 }, b = { 0 };
    a.id = 3, a.speed = 0.8F, a.latency_ms = 32.0F;
    snprintf(a.date, sizeof a.date, "2026-12-03 14:05");
    rh_take_add(&a, 2000.25, TTL_B);
    rh_take_add(&a, 1000.0, TTL_STICK);
    rh_take_add(&a, 1000.0, TTL_A);
    rh_take_add(&a, 3000.0, TTL_DPAD);
    CHECK(a.n == 4 && a.note[0].lane == TTL_A && a.note[1].lane == TTL_STICK && a.note[3].lane == TTL_DPAD, "take: notes kept in time (then lane) order");
    char *t = rh_take_text(&a);
    const int rc = t ? rh_take_parse(&b, t, err, sizeof err) : -1;
    bool same = rc == 0 && b.n == a.n && b.id == 3 && fabsf(b.speed - 0.8F) < 1e-6F && fabsf(b.latency_ms - 32.0F) < 1e-6F && !strcmp(b.date, a.date);
    for (s32 i = 0; same && i < a.n; i++) same = b.note[i].lane == a.note[i].lane && fabs(b.note[i].ms - a.note[i].ms) < 0.05;
    CHECK(same, "take: the file's text reads back (id, speed, latency, date, notes)");
    if (rc) printf("    %s\n%s\n", err, t ? t : "");
    free(t);
    rh_take_free(&a), rh_take_free(&b);
    // the time mapping at 0.8x: the song from 2000 ms at player time 10000 ms; the player hears song time S at 10000 + (S - 2000) / 0.8 + latency
    // and presses then (sampled every ms); each hit is put back at S
    CHECK(fabs(rh_take_clock(2000.0, 10000.0, 0.8F, 11000.0) - 2800.0) < 1e-4 && fabs(rh_take_song_ms(2800.0, 40.0F, 0.8F) - 2768.0) < 1e-4,
          "take time: the clock at 0.8x, the latency at 0.8x");
    {
        static const f64 song[] = { 2500.0, 3000.0, 3333.3, 4100.0 };
        const f32 sp = 0.8F, lat = 40.0F;
        RhDetect d;
        rh_detect_init(&d, NULL);
        s32 k = 0, got = 0;
        f64 worst = 0.0;
        for (f64 w = 10000.0; w < 13000.0; w += 1.0) {
            PadFrame p = { 0 };
            for (s32 i = 0; i < 4; i++) {
                const f64 press = 10000.0 + (song[i] - 2000.0) / sp + lat;
                if (w >= press && w < press + 60.0) p.buttons = PAD_A;
            }
            RhLaneHit h[RH_LANES];
            const s32 n = rh_detect_feed(&d, p, w, h);
            for (s32 j = 0; j < n && k < 4; j++, k++) {
                const f64 s = rh_take_song_ms(rh_take_clock(2000.0, 10000.0, sp, h[j].ms), lat, sp);
                worst = fmax(worst, fabs(s - song[k]));
                got++;
            }
        }
        CHECK(got == 4 && worst <= 0.8 + 1e-9, "take time: presses on what's heard at 0.8x land on their song times (within a sample)");
    }
}

// --- time-stamped input --------------------------------------------------------------------------------------------------------------

static u32 lcg(u32 *s) { return *s = *s * 1664525u + 1013904223u; }

// The STICK hits of an x trace from (ms, x) keyframes as an EVENT source sends it: read at irregular times (gaps of 0.2 .. `gap` ms, seeded),
// a sample only when the pad's value changes (so none while it's held), fed as changes (RhDetect.changes).
static s32 stick_events(const f64 (*kf)[2], s32 nk, f64 gap, u32 seed, s32 *nsamples)
{
    RhDetect d;
    rh_detect_init(&d, NULL);
    d.changes = true;
    s32 hits = 0, ns = 0;
    s8 last = 0;
    RhLaneHit h[RH_LANES];
    rh_detect_feed(&d, (PadFrame){ 0 }, 0.0, h);   // (primed: neutral)
    for (f64 t = 0.0; t <= kf[nk - 1][0];) {
        s32 i = 0;
        while (i + 1 < nk && kf[i + 1][0] < t) i++;
        const f64 a = kf[i][0], b = i + 1 < nk ? kf[i + 1][0] : a, u = b > a ? (t - a) / (b - a) : 0.0;
        const f64 x = kf[i][1] + (i + 1 < nk ? (kf[i + 1][1] - kf[i][1]) * u : 0.0);
        const s8 v = (s8)lrint(x * 127.0);
        if (v != last) {
            PadFrame p = { 0 };
            p.sx = v, last = v, ns++;
            const s32 k = rh_detect_feed(&d, p, t, h);
            for (s32 j = 0; j < k; j++) hits += h[j].lane == TTL_STICK;
        }
        t += 0.2 + (gap - 0.2) * (f64)(lcg(&seed) >> 8) / (f64)(1u << 24);
    }
    if (nsamples) *nsamples = ns;
    return hits;
}

static void test_events(void)
{
    // irregular change-only stick samples through the detector: the same answers as the polled traces
    {
        static const f64 flick[][2] = { { 0, 0 }, { 100, 0 }, { 130, -1 }, { 140, -1 }, { 165, 0.12 }, { 180, 0 }, { 400, 0 } };
        static const f64 lhr[][2] = { { 0, 0 }, { 100, 0 }, { 125, -1 }, { 400, -1 }, { 440, 1 }, { 700, 1 } };
        static const f64 lhr_fast[][2] = { { 0, 0 }, { 100, 0 }, { 104, -1 }, { 600, -1 }, { 606, 1 }, { 900, 1 } };   // (snaps: few samples each)
        static const f64 drift[][2] = { { 0, 0 }, { 2000, -1 }, { 3500, 0.8 } };
        static const f64 lrl[][2] = { { 0, 0 }, { 100, 0 }, { 125, -1 }, { 175, 1 }, { 225, -1 }, { 260, 0 }, { 500, 0 } };
        static const f64 flick_hold[][2] = { { 0, 0 }, { 100, 0 }, { 110, 1 }, { 900, 1 }, { 912, 0 }, { 1300, 0 }, { 1310, -1 }, { 1500, -1 } };
        bool ok = true;
        s32 nsamp = 0, total = 0;
        for (u32 seed = 1; seed <= 40; seed++) {   // (40 sample timings, gaps up to 1 .. 12 ms)
            const f64 gap = 1.0 + (f64)(seed % 12);
            ok &= stick_events(flick, 7, gap, seed, &nsamp) == 1;
            total += nsamp;
            ok &= stick_events(lhr, 6, gap, seed, NULL) == 2;
            ok &= stick_events(lhr_fast, 6, gap, seed, NULL) == 2;
            ok &= stick_events(drift, 3, gap, seed, NULL) == 0;
            ok &= stick_events(lrl, 7, gap, seed, NULL) == 3;
            ok &= stick_events(flick_hold, 8, gap, seed, NULL) == 2;
        }
        CHECK(ok, "events: irregular change-only stick samples: flick = 1, left-hold-right = 2 (snapped too), drift = 0, left-right-left = 3, "
                  "flick-hold-release-flick = 2");
        printf("    (the flick came as %.1f samples on average)\n", (double)total / 40.0);
        // the held place is judged at the move: held left 500 ms with no samples, then one sample on the right is a new motion's hit
        RhDetect d;
        rh_detect_init(&d, NULL);
        d.changes = true;
        RhLaneHit h[RH_LANES];
        PadFrame p = { 0 };
        rh_detect_feed(&d, p, 0.0, h);
        p.sx = -127;
        s32 a = rh_detect_feed(&d, p, 100.0, h);
        p.sx = 20;   // (one sample: the stick at the right of the centre already: a turn, outward from where it rested)
        rh_detect_feed(&d, p, 600.0, h);
        p.sx = 127;
        const s32 b = rh_detect_feed(&d, p, 600.5, h);
        p.sx = -127;   // (and a sample older than the newest is taken at the newest)
        const s32 c = rh_detect_feed(&d, p, 599.0, h);
        CHECK(a == 1 && b == 1 && c == 1 && d.last_ms == 600.5, "events: a stick held with no samples rests there; a late sample is taken at the newest time");
        // jitter at neutral as change events (+-15 on both axes, a change every 0.5 .. 4 ms): no hits
        rh_detect_init(&d, NULL);
        d.changes = true;
        u32 s = 99;
        s32 hits = 0;
        f64 t = 0.0;
        for (s32 i = 0; i < 4000; i++) {
            PadFrame q = { 0 };
            s8 *ax[4] = { &q.sx, &q.sy, &q.cx, &q.cy };
            for (s32 k = 0; k < 4; k++) *ax[k] = (s8)((s32)(lcg(&s) >> 24) % 31 - 15);
            t += 0.5 + 3.5 * (f64)(lcg(&s) >> 8) / (f64)(1u << 24);
            hits += rh_detect_feed(&d, q, t, h);
        }
        CHECK(hits == 0, "events: jitter at neutral as irregular change events = 0");
    }
    // the clock map: an output at 0.8x whose heard position steps (512-frame blocks at 48 kHz) and runs 2.1 % slow (a dummy driver's), read
    // once a frame (16.7 ms, jittered): the map's position at any instant between readings is the true one within 2 ms after a second
    {
        const f32 sp = 0.8F;
        const f64 drift = 0.979, block = 512.0 / 48.0;   // (output ms per block)
        RhClock c = { 0 };
        u64 t0 = 10000000000ull;
        rh_clock_start(&c, 2000.0, t0, sp);
        u32 s = 7;
        f64 worst = 0.0, w = 0.0, worst_poll = 0.0;
        for (s32 f = 1; f < 600; f++) {
            w += 1000.0 / 60.0 + ((f64)(lcg(&s) >> 8) / (f64)(1u << 24) - 0.5) * 3.0;
            const f64 out_ms = (floor(w * drift / block) + 0.5) * block;   // (what the output has played, by blocks: centred, a constant offset is the latency field's)
            const f64 heard = 2000.0 + out_ms * sp;
            const u64 ns = t0 + (u64)(w * 1e6);
            for (s32 k = 0; k < 4 && f > 60; k++) {   // events in the frame before this reading
                const f64 e = w - 16.0 * (f64)(lcg(&s) >> 8) / (f64)(1u << 24);
                const f64 truth = 2000.0 + e * drift * sp;
                worst = fmax(worst, fabs(rh_clock_at(&c, t0 + (u64)(e * 1e6)) - truth));
                worst_poll = fmax(worst_poll, fabs(rh_clock_at(&c, ns) - truth));   // (the frame's time instead: per-frame polling)
            }
            rh_clock_observe(&c, heard, ns);
        }
        CHECK(worst < 2.0 && fabs(c.rate - 0.8 * drift) < 0.004, "clock: at 0.8x, an event's song position within 2 ms of the truth (a stepping, 2 % slow output)");
        printf("    (clock: worst %.2f ms at the event's time; %.2f ms at the frame's; rate %.4f for %.4f)\n", worst, worst_poll, c.rate, 0.8 * drift);
        // a seek (the reading 3 s off): taken at once
        rh_clock_observe(&c, 9000.0, t0 + (u64)((w + 16.0) * 1e6));
        CHECK(fabs(rh_clock_at(&c, t0 + (u64)((w + 16.0) * 1e6)) - 9000.0) < 1e-6 && fabs(c.rate - 0.8) < 1e-6, "clock: a reading far off is a seek");
    }
    // sub-frame offsets survive into a take: presses at sub-ms instants at 0.8x, as change events, with the clock read once a frame (jittered;
    // the heard position stepping by 512-frame blocks): each hit's song time is within 2 ms of the truth (the clock map's residual, common to
    // hits close together) and the spacing of neighbouring hits within 1 ms; frame-polled, the same presses land up to a frame of the
    // player's time late (13 ms of song)
    {
        const f32 sp = 0.8F, lat = 40.0F;
        static const f64 song[] = { 2500.0, 2777.7, 3000.37, 3333.3, 3500.05, 4100.9, 4400.44, 4888.8 };
        const s32 N = (s32)(sizeof song / sizeof song[0]);
        const u64 t0 = 50000000000ull;
        f64 press[8];
        for (s32 i = 0; i < N; i++) press[i] = (song[i] - 2000.0) / sp + lat;   // (player ms from t0: hears song[i] then, presses)
        RhClock c = { 0 };
        rh_clock_start(&c, 2000.0, t0, sp);
        RhDetect ev, poll;
        rh_detect_init(&ev, NULL), rh_detect_init(&poll, NULL);
        ev.changes = true;
        RhLaneHit h[RH_LANES];
        rh_detect_feed(&ev, (PadFrame){ 0 }, (f64)t0 / 1e6, h), rh_detect_feed(&poll, (PadFrame){ 0 }, (f64)t0 / 1e6, h);
        s32 got_e = 0, got_p = 0, next = 0;
        f64 worst_e = 0.0, worst_p = 0.0, mean_p = 0.0, got[8];
        const f64 F = 1000.0 / 60.0, block = 512.0 / 48.0;
        u32 sd = 3;
        for (f64 w = F; w < 4000.0; w += F + ((f64)(lcg(&sd) >> 8) / (f64)(1u << 24) - 0.5) * 4.0) {
            const u64 ns = t0 + (u64)llround(w * 1e6);
            rh_clock_observe(&c, 2000.0 + (floor(w / block) + 0.5) * block * sp, ns);   // (the heard position, stepping by blocks)
            // the events of this frame (press, and release 50 ms on), in time order, then the frame's poll
            while (next < 2 * N) {
                const s32 i = next / 2;
                const f64 at = press[i] + (next % 2 ? 50.0 : 0.0);
                if (at > w) break;
                PadFrame p = { 0 };
                p.buttons = next % 2 ? 0 : PAD_A;
                const u64 ens = t0 + (u64)llround(at * 1e6);
                const s32 k = rh_detect_feed(&ev, p, (f64)ens / 1e6, h);
                for (s32 j = 0; j < k; j++, got_e++) {
                    const f64 at_song = rh_take_song_ms(rh_clock_at(&c, ens), lat, sp);
                    if (got_e < N) got[got_e] = at_song;
                    worst_e = fmax(worst_e, fabs(at_song - song[got_e < N ? got_e : N - 1]));
                }
                next++;
            }
            PadFrame p = { 0 };
            for (s32 i = 0; i < N; i++)
                if (w >= press[i] && w < press[i] + 50.0) p.buttons = PAD_A;
            const s32 k = rh_detect_feed(&poll, p, (f64)ns / 1e6, h);
            for (s32 j = 0; j < k; j++, got_p++) {
                const f64 e = rh_take_song_ms(rh_clock_at(&c, ns), lat, sp) - song[got_p < N ? got_p : N - 1];
                worst_p = fmax(worst_p, fabs(e)), mean_p += e;
            }
        }
        f64 worst_gap = 0.0;
        for (s32 i = 1; i < N && got_e == N; i++) worst_gap = fmax(worst_gap, fabs((got[i] - got[i - 1]) - (song[i] - song[i - 1])));
        CHECK(got_e == N && got_p == N && worst_e < 2.0 && worst_gap < 1.0, "events: sub-frame press times survive into the take at 0.8x (2 ms of song time, spacing 1 ms)");
        printf("    (take: event times worst %.2f ms of song, spacing %.2f ms; frame-polled worst %.2f ms, mean %+.2f ms late)\n", worst_e, worst_gap, worst_p,
               mean_p / N);
    }
    // two pads (adapter ports 1 and 2) into one take, each with its own detector: port 1 holds its stick left, presses A at 300 ms and moves
    // its stick right at 500; port 2 flicks its stick at 400 and presses B at 600; their samples interleave. The take: A, STICK, STICK, B
    // at their song times (0.8x from song 2000 ms). One detector for both would see port 1's stick jump between left and port 2's place.
    {
        const u64 t0 = 70000000000ull;
        RhClock c;
        rh_clock_start(&c, 2000.0, t0, 0.8F);
        RhTake t = { 0 };
        t.speed = 0.8F;
        RhDetect d[2], one;
        rh_detect_init(&d[0], NULL), rh_detect_init(&d[1], NULL), rh_detect_init(&one, NULL);
        d[0].changes = d[1].changes = one.changes = true;
        typedef struct { f64 ms; s32 port; s8 sx; u16 buttons; } Ev;
        static const Ev ev[] = {
            { 0.0, 0, -127, 0 },   { 0.4, 1, 0, 0 },        // (the first sample of each primes its detector)
            { 300.25, 0, -127, PAD_A }, { 340.0, 0, -127, 0 },
            { 400.5, 1, -60, 0 }, { 401.5, 1, -127, 0 }, { 420.0, 1, -30, 0 }, { 425.0, 1, 0, 0 },
            { 500.75, 0, 0, 0 },   { 501.75, 0, 127, 0 },
            { 600.1, 1, 0, PAD_B }, { 650.0, 1, 0, 0 },
        };
        s32 shared = 0;
        for (size_t i = 0; i < sizeof ev / sizeof ev[0]; i++) {
            PadFrame p = { 0 };
            p.sx = ev[i].sx, p.buttons = ev[i].buttons;
            RhLaneHit h[RH_LANES];
            rh_clock_observe(&c, 2000.0 + (ev[i].ms + 5.0) * 0.8, t0 + (u64)llround(ev[i].ms * 1e6) + 5000000ull);   // (the frame's reading, after)
            rh_take_feed(&t, &d[ev[i].port], &c, p, t0 + (u64)llround(ev[i].ms * 1e6), h);
            shared += rh_take_feed(NULL, &one, NULL, p, t0 + (u64)llround(ev[i].ms * 1e6), h);
        }
        static const u8 lanes[] = { TTL_A, TTL_STICK, TTL_STICK, TTL_B };
        static const f64 at[] = { 300.25, 400.5, 501.75, 600.1 };   // (port 2's flick hits at -60: half a throw out)
        bool ok = t.n == 4;
        for (s32 i = 0; ok && i < 4; i++) ok = t.note[i].lane == lanes[i] && fabs(t.note[i].ms - (2000.0 + at[i] * 0.8)) < 0.01;
        CHECK(ok, "two pads: hits from both ports in one take, in time order, at their own instants (A, STICK, STICK, B)");
        printf("    (one detector shared by both pads: %d hits for the 4)\n", (int)shared);
        for (s32 i = 0; !ok && i < t.n; i++) printf("    note %.2f %s\n", t.note[i].ms, rh_lane_name(t.note[i].lane));
        rh_take_free(&t);
    }
    // a take keeps how it was timed
    {
        RhTake a = { 0 }, b = { 0 };
        char err[200];
        a.id = 1, a.speed = 0.8F;
        snprintf(a.timing, sizeof a.timing, "events");
        rh_take_add(&a, 1000.37, TTL_A);
        char *t = rh_take_text(&a);
        CHECK(t && rh_take_parse(&b, t, err, sizeof err) == 0 && !strcmp(b.timing, "events") && b.n == 1 && fabs(b.note[0].ms - 1000.4) < 0.05,
              "take: its timing source reads back");
        free(t);
        rh_take_free(&a), rh_take_free(&b);
    }
    // holds: a press lane's release time from the same samples (A 120 ms, an L analog press 300 ms, the D-pad through a diagonal, X still
    // held at the stop), a stick hit none; at 0.8x the hold is in song ms (0.8 of the wall time)
    {
        RhDetect d;
        RhStickCfg cfg = rh_stick_default();
        rh_detect_init(&d, &cfg);
        RhTake t = { 0 };
        t.id = 1, t.speed = 0.8F;
        f64 m = 0.8;   // (the speed)
        typedef struct { f64 ms; u16 buttons; u8 l; s8 sx; } Ev;
        static const Ev ev[] = {
            { 0.0, 0, 0, 0 },
            { 100.0, PAD_A, 0, 0 }, { 220.0, 0, 0, 0 },
            { 300.0, 0, 200, 0 }, { 600.0, 0, 40, 0 },                       // (L by its analog alone, past the 80 threshold)
            { 700.0, PAD_DUP, 0, 0 }, { 720.0, PAD_DUP | PAD_DRIGHT, 0, 0 }, { 760.0, PAD_DRIGHT, 0, 0 }, { 800.0, 0, 0, 0 },
            { 820.0, PAD_DUP, 0, 0 }, { 890.0, PAD_DUP | PAD_DLEFT, 0, 0 }, { 899.0, 0, 0, 0 },   // (a second direction past the 60 ms padding: a new hit, the first's hold ends at it)
            { 900.0, 0, 0, 0 }, { 901.0, 0, 0, 127 }, { 1100.0, 0, 0, 127 }, // (a stick flick held out: a stick hold, cut at the stop too)
            { 1200.0, PAD_X, 0, 127 },
        };
        for (size_t i = 0; i < sizeof ev / sizeof ev[0]; i++) {
            PadFrame p = { 0 };
            p.buttons = ev[i].buttons, p.l = ev[i].l, p.sx = ev[i].sx;
            RhLaneHit h[RH_LANES];
            rh_take_feed_at(&t, &d, p, ev[i].ms, take_song_08, &m, h);
        }
        rh_take_close_holds(&t, &d, take_song_08(&m, 1500.0));   // (the recording stopped at 1500 ms: X cut there)
        static const u8 lanes[] = { TTL_A, TTL_L, TTL_DPAD, TTL_DPAD, TTL_DPAD, TTL_STICK, TTL_X };
        static const f64 hold[] = { 120.0 * 0.8, 300.0 * 0.8, 100.0 * 0.8, 70.0 * 0.8, 9.0 * 0.8, 599.0 * 0.8, 300.0 * 0.8 };
        bool ok = t.n == 7;
        for (s32 i = 0; ok && i < 7; i++) ok = t.note[i].lane == lanes[i] && fabs(t.note[i].hold_ms - hold[i]) < 0.01;
        CHECK(ok, "holds: A, L (analog), the D-pad through a diagonal (and a second direction later: two hits, two holds), X cut at the stop; the stick held out, cut there too; song ms at 0.8x");
        for (s32 i = 0; !ok && i < t.n; i++) printf("    note %.2f %s hold %.2f\n", t.note[i].ms, rh_lane_name(t.note[i].lane), t.note[i].hold_ms);
        RhTake b = { 0 };
        char err[200];
        char *txt = rh_take_text(&t);
        bool rt = txt && rh_take_parse(&b, txt, err, sizeof err) == 0 && b.n == t.n;
        for (s32 i = 0; rt && i < b.n; i++) rt = b.note[i].lane == t.note[i].lane && fabs(b.note[i].hold_ms - t.note[i].hold_ms) < 0.05;
        CHECK(rt && txt && strstr(txt, " A 96.0\"") && strstr(txt, " STICK 479.2\""), "holds: the take file's \"MS LANE HOLD_MS\" reads back (a stick hold too)");
        free(txt);
        rh_take_free(&b);
        // an old take (no holds) still loads, with none
        const char *old = "format = 1\ntake = 2\nspeed = 1.00\nnotes = [\n  \"1000.0 A\", \"1500.5 STICK\"\n]\n";
        CHECK(rh_take_parse(&b, old, err, sizeof err) == 0 && b.n == 2 && b.note[0].hold_ms == 0.0 && b.note[1].hold_ms == 0.0, "holds: an older take without them loads (none)");
        rh_take_free(&b), rh_take_free(&t);
    }
}

// --- combine ------------------------------------------------------------------------------------------------------------------------

// --- the studio's preview: a notes-only chart played through the judge, and its report ----------------------------------------------

// A play of a notes-only chart: presses (song ms, lane; the latency already off) fed as the preview feeds them (each press at its song tick,
// the judge advanced every song tick), then finished; the report.
static void play_chart(const RhChart *c, const f64 (*pr)[2], s32 np, RhReport *rep)
{
    static RhPlay p;
    rh_play_init(&p, c);
    RhFire f;
    s32 k = 0;
    for (s32 t = 0; t <= c->end; t++) {
        for (; k < np && pr[k][0] * 0.06 < (f64)t + 1.0; k++) rh_play_press(&p, c, (s32)pr[k][1], pr[k][0] * 0.06, t, &f);
        rh_play_advance(&p, c, t, &f);
    }
    timingtest_judge_finish(&p.judge, c->end);
    rh_play_report(&p, rep);
}

static void test_preview(void)
{
    static RhChart c;
    char err[200];
    const char *text = "format = 2\ntitle = \"notes only\"\nnotes = [\"1000ms A\", \"1500ms B\", \"2000ms A\", \"2500ms STICK\", \"3000ms A\", \"3500ms X\", "
                       "\"4000ms A\", \"4500ms B\"]\n";
    CHECK(rh_chart_parse(&c, text, err, sizeof err) == 0 && c.nscene == 0 && c.nnote == 8, "preview: a notes-only chart parses (no [[scene]])");
    printf("    (its end: song tick %d; the preview plays to the song's end)\n", (int)c.end);
    c.end = 360;   // (as the preview sets it: the song's length; 6 s here)
    static const f64 lane_of[8] = { TTL_A, TTL_B, TTL_A, TTL_STICK, TTL_A, TTL_X, TTL_A, TTL_B };
    f64 pr[8][2];
    RhReport r;
    for (s32 i = 0; i < 8; i++) pr[i][0] = 1000.0 + 500.0 * i, pr[i][1] = lane_of[i];
    play_chart(&c, (const f64 (*)[2])pr, 8, &r);
    CHECK(r.counts[TTJ_EXCELLENT] == 8 && r.grade == 'S' && fabs(r.accuracy - 100.0) < 1e-9 && r.max_combo == 8 && fabs(r.mean_ms) < 1e-9,
          "preview: every note hit on time: 8 EXCELLENT, grade S, 100 %, combo 8, mean offset 0");
    // late by 50 ms (3 ticks: GREAT) on all; then two notes missed (no press), one early by 100 ms (GOOD) and an extra press
    for (s32 i = 0; i < 8; i++) pr[i][0] = 1050.0 + 500.0 * i;
    play_chart(&c, (const f64 (*)[2])pr, 8, &r);
    CHECK(r.counts[TTJ_GREAT] == 8 && fabs(r.mean_ms - 50.0) < 1e-6 && r.late == 8 && r.early == 0 && r.grade < 'S' + 0 && r.grade != 'S',
          "preview: all 50 ms late: 8 GREAT, mean +50 ms, 8 late, below S");
    f64 pm[7][2];
    s32 n = 0;
    for (s32 i = 0; i < 8; i++) {
        if (i == 2 || i == 5) continue;   // (missed)
        pm[n][0] = 1000.0 + 500.0 * i - (i == 6 ? 100.0 : 0.0), pm[n][1] = lane_of[i], n++;
    }
    pm[n][0] = 4250.0, pm[n][1] = TTL_Z, n++;   // (an extra)
    play_chart(&c, (const f64 (*)[2])pm, n, &r);
    CHECK(r.counts[TTJ_MISS] == 2 && r.counts[TTJ_GOOD] == 1 && r.counts[TTJ_EXCELLENT] == 5 && r.extras == 1 && r.early == 1 && r.max_combo == 2 &&
              r.lane[TTL_A].notes == 4 && r.lane[TTL_A].counts[TTJ_MISS] == 1 && r.lane[TTL_X].counts[TTJ_MISS] == 1 && r.lane[TTL_A].mean_ms < -30.0,
          "preview: two misses, one early GOOD, an extra: the counts, the combo, early 1, per lane (A: a miss and the early one)");
    printf("    (the play with misses: grade %c, accuracy %.1f %%, mean %+.1f ms)\n", r.grade, r.accuracy, r.mean_ms);
    CHECK(r.grade != 'S' && r.accuracy < 80.0, "preview: misses lower the grade");
}

// --- the lead-in (PB-RH-LEADIN): song time before 0 ------------------------------------------------------------------------------------

// (a take's song time when a recording started at song ms `from` with the sample clock (wall ms from 0), at 1x, no latency)
static f64 lead_song(void *u, f64 ms) { return *(const f64 *)u + ms; }

static void test_leadin(void)
{
    char err[200];
    // where a start begins, the song's silence before its frame 0, the setting
    CHECK(rh_lead_start(0.0, 3000.0) == -3000.0 && rh_lead_start(0.3, 3000.0) == -3000.0 && rh_lead_start(-1500.0, 3000.0) == -1500.0 &&
              rh_lead_start(-5000.0, 3000.0) == -3000.0 && rh_lead_start(5000.0, 3000.0) == 5000.0 && rh_lead_start(0.0, 0.0) == 0.0,
          "lead-in: from 0 at -3000; a negative playhead as it is (not before -3000); later than 0 as it is; lead 0: none");
    CHECK(rh_lead_frames(-3000.0, 1.0F, 48000) == 144000 && rh_lead_frames(-3000.0, 0.8F, 48000) == 180000 && rh_lead_frames(-1.0, 1.0F, 48000) == 48 &&
              rh_lead_frames(0.0, 1.0F, 48000) == 0 && rh_lead_frames(250.0, 1.0F, 48000) == 0,
          "lead-in: the song's frame 0 after 3 s of output frames at 1x (3.75 s at 0.8x: the song's time runs slower), 1 ms = 48 frames, none from 0 on");
    CHECK(rh_lead_parse(NULL) == RH_LEAD_MS && rh_lead_parse("hold_min_ms = 250\n") == RH_LEAD_MS && rh_lead_parse("hold_min_ms = 250\nlead_in_ms = 1500   # x\n") == 1500.0 &&
              rh_lead_parse("lead_in_ms = 99999\n") == RH_LEAD_MAX_MS && rh_lead_parse("lead_in_ms = -5\n") == 0.0,
          "lead-in: studio.toml's lead_in_ms (default 3000 ms; clamped 0..10000)");
    // the clock through 0: started at -3000 ms, the heard position read every 10 ms, a 10 ms block behind the start's line (the output's queue)
    {
        RhClock c;
        const u64 ns0 = 5000000000ull;
        rh_clock_start(&c, -3000.0, ns0, 1.0F);
        const bool start_ok = fabs(rh_clock_at(&c, ns0 + 1000000000ull / 5) - (-2800.0)) < 1e-6;   // (no reading yet: the start's line; within 200 ms)
        f64 worst = 0.0;
        for (s32 k = 1; k <= 320; k++) {   // (to +190 ms of song time)
            const u64 ns = ns0 + (u64)k * 10000000ull;
            rh_clock_observe(&c, -3000.0 + (f64)(k - 1) * 10.0, ns);   // (the heard position a block behind)
            if (k > 2) worst = fmax(worst, fabs(rh_clock_at(&c, ns) - (-3010.0 + (f64)k * 10.0)));
        }
        const f64 at0 = rh_clock_at(&c, ns0 + 3010000000ull);   // (song 0 heard 3010 ms in: the readings' line, not the start's)
        CHECK(start_ok && worst < 1e-6 && fabs(at0) < 1e-6 && fabs(c.rate - 1.0) < 1e-6,
              "lead-in clock: started at -3000 ms, its line through the negative readings into the song without a snap (song 0 where heard), rate 1");
        printf("    (the clock's worst |error| %.2f ms, at song 0: %+.2f ms)\n", worst, at0);
        rh_clock_start(&c, -3000.0, ns0, 0.8F);
        CHECK(fabs(rh_clock_at(&c, ns0 + 200000000ull) - (-2840.0)) < 1e-3, "lead-in clock: at 0.8x, 200 ms of the player's time is 160 song ms (negative too)");
    }
    // a take with hits in the lead-in: kept (min_ms), negative in the file, read back; a hold pressed before 0 and let go after it
    {
        RhTake t = { 0 }, b = { 0 };
        t.id = 9, t.speed = 1.0F;
        f64 from = -3000.0;
        t.min_ms = from;
        RhDetect d;
        rh_detect_init(&d, NULL);
        RhLaneHit h[RH_LANES];
        for (f64 w = 0.0; w <= 4000.0; w += 1.0) {   // A pressed at song -2000 (60 ms), X held from -100 to +150, B at +500
            PadFrame p = { 0 };
            if (w >= 1000.0 && w < 1060.0) p.buttons |= PAD_A;
            if (w >= 2900.0 && w < 3150.0) p.buttons |= PAD_X;
            if (w >= 3500.0 && w < 3560.0) p.buttons |= PAD_B;
            rh_take_feed_at(&t, &d, p, w, lead_song, &from, h);
        }
        rh_take_close_holds(&t, &d, lead_song(&from, 4000.0));
        const bool kept = t.n == 3 && t.note[0].lane == TTL_A && fabs(t.note[0].ms + 2000.0) < 1.01 && t.note[1].lane == TTL_X && fabs(t.note[1].ms + 100.0) < 1.01 &&
                          fabs(t.note[1].hold_ms - 250.0) < 1.01 && t.note[2].lane == TTL_B && fabs(t.note[2].ms - 500.0) < 1.01;
        CHECK(kept, "lead-in take: hits at -2000 and -100 ms kept with negative times, X's hold from before 0 to after it (250 ms), B at +500");
        char *txt = rh_take_text(&t);
        const bool neg_text = txt && strstr(txt, "\"-2000.0 A") && strstr(txt, "\"-100.0 X 250.0\"");
        const int rc = txt ? rh_take_parse(&b, txt, err, sizeof err) : -1;
        bool same = rc == 0 && b.n == t.n;
        for (s32 i = 0; same && i < t.n; i++) same = b.note[i].lane == t.note[i].lane && fabs(b.note[i].ms - t.note[i].ms) < 0.05 && fabs(b.note[i].hold_ms - t.note[i].hold_ms) < 0.05;
        CHECK(neg_text && same, "lead-in take: the file writes the negative song ms (\"-2000.0 A\", \"-100.0 X 250.0\") and reads them back");
        free(txt);
        rh_take_free(&t), rh_take_free(&b);
        // the same pad from the song's start (min_ms 0, as every recording before the lead-in): the lead-in's hits dropped, as before
        RhTake z = { 0 };
        z.speed = 1.0F;
        rh_detect_init(&d, NULL);
        for (f64 w = 0.0; w <= 4000.0; w += 1.0) {
            PadFrame p = { 0 };
            if (w >= 1000.0 && w < 1060.0) p.buttons |= PAD_A;
            if (w >= 3500.0 && w < 3560.0) p.buttons |= PAD_B;
            rh_take_feed_at(&z, &d, p, w, lead_song, &from, h);
        }
        CHECK(z.n == 1 && z.note[0].lane == TTL_B, "lead-in take: min_ms 0 (no lead-in) drops hits before the song, as before");
        rh_take_free(&z);
    }
    // the preview from the lead-in: a note at 200 ms hit at 200 ms; the judge advanced from the start's tick (-180), paused at -100 ms and
    // resumed across 0 (lv_build / lv_advance's arithmetic)
    {
        static RhChart c;
        static RhPlay p;
        CHECK(rh_chart_parse(&c, "format = 2\nnotes = [\"200ms A\", \"1000ms B\"]\n", err, sizeof err) == 0 && c.nnote == 2, "lead-in preview: a two-note chart");
        c.end = 120;
        const f64 from = rh_lead_start(0.0, 3000.0);
        rh_play_init(&p, &c);
        RhFire f;
        s32 adv = (s32)floor(from * 0.06) - 1;
        bool early_judged = false;
        const f64 pause = -100.0;   // (paused in the lead-in, then resumed: the judge carries on from the tick it reached)
        for (s32 t = adv + 1; t <= (s32)floor(pause * 0.06); t++) rh_play_advance(&p, &c, t, &f), adv = t, early_judged |= p.judge.judged > 0;
        for (s32 t = adv + 1; t <= 70; t++) {
            if (t == 12) rh_play_press(&p, &c, TTL_A, 200.0 * 0.06, t, &f);
            if (t == 60) rh_play_press(&p, &c, TTL_B, 1000.0 * 0.06, t, &f);
            rh_play_advance(&p, &c, t, &f), adv = t;
        }
        rh_play_finish(&p, 120);
        RhReport r;
        rh_play_report(&p, &r);
        CHECK(adv == 70 && !early_judged && r.notes == 2 && r.counts[TTJ_EXCELLENT] == 2 && r.counts[TTJ_MISS] == 0 && r.extras == 0 && fabs(r.mean_ms) < 1e-9,
              "lead-in preview: from -3000 ms (tick -180), paused at -100 ms, resumed: the note at 200 ms hit at 200 ms EXCELLENT, nothing judged in the lead-in");
    }
}

// --- hold notes and the D-pad padding (PB-RH-HOLDS) ---------------------------------------------------------------------------------

// A pad event for the judge: song ms, lane, let go (else pressed).
typedef struct HEv { f64 ms; u8 lane; bool up; } HEv;

static void play_events(const RhChart *c, const HEv *ev, s32 n, RhPlay *p, RhReport *rep)
{
    rh_play_init(p, c);
    RhFire f;
    s32 k = 0;
    for (s32 t = 0; t <= c->end; t++) {
        for (; k < n && ev[k].ms * 0.06 < (f64)t + 1.0; k++) {
            if (ev[k].up) rh_play_release(p, c, ev[k].lane, ev[k].ms * 0.06, t);
            else rh_play_press(p, c, ev[k].lane, ev[k].ms * 0.06, t, &f);
        }
        rh_play_advance(p, c, t, &f);
    }
    rh_play_finish(p, c->end);
    rh_play_report(p, rep);
}

static void test_holds(void)
{
    char err[200];
    // the chart format: holds round trip (format 3), a chart of taps stays format 2 byte for byte, the refusals
    {
        static RhChart c, d;
        RhNoteDef nd[4] = { { 0 } };
        nd[0].ms = 1000.0, nd[0].lane = TTL_A, nd[0].hold_ms = 400.0;
        nd[1].ms = 1500.0, nd[1].lane = TTL_B;
        nd[2].ms = 2000.0, nd[2].lane = TTL_DPAD, nd[2].hold_ms = 333.3;
        nd[3].ms = 2500.0, nd[3].lane = TTL_STICK, nd[3].hold_ms = 500.0;   // (a stick hold: since 2026-12-05)
        const char *base = "format = 2\ntitle = \"holds\"\nnotes = [\"100ms A\"]\n[beats]\nbpm = 120\n";
        char *t = rh_chart_notes_text(base, nd, 4);
        CHECK(t && strstr(t, "format = 3\n") && strstr(t, "\"1000.0ms A 400.0ms\"") && strstr(t, "\"1500.0ms B\"") && strstr(t, "\"2000.0ms DPAD 333.3ms\"") &&
                  strstr(t, "\"2500.0ms STICK 500.0ms\""),
              "holds: written as \"MS LANE HOLDms\" under format = 3 (a stick hold too)");
        CHECK(t && rh_chart_parse(&c, t, err, sizeof err) == 0 && c.format == 3 && c.nnote == 4 && fabs(c.note[0].hold_ms - 400.0) < 1e-9 && c.note[1].hold_ms == 0.0 &&
                  fabs(c.note[2].hold_ms - 333.3) < 1e-9 && fabs(c.note[3].hold_ms - 500.0) < 1e-9,
              "holds: read back (lengths, taps without)");
        char *t2 = t ? rh_chart_notes_text(t, c.note, c.nnote) : NULL;
        CHECK(t2 && !strcmp(t, t2), "holds: written again unchanged");
        free(t2);
        RhNoteDef taps[2] = { { 0 } };
        taps[0].ms = 1000.0, taps[0].lane = TTL_A, taps[1].ms = 1500.0, taps[1].lane = TTL_DPAD;
        char *o2 = rh_chart_notes_text(t, taps, 2);   // (the holds gone: back to format 2)
        CHECK(o2 && strstr(o2, "format = 2\n") && !strstr(o2, "format = 3"), "holds: none left: format = 2 again");
        CHECK(o2 && rh_chart_parse(&d, o2, err, sizeof err) == 0 && d.format == 2 && d.note[0].hold_ms == 0.0 && d.note[1].hold_ms == 0.0,
              "holds: an old format-2 chart reads as taps");
        char *o3 = o2 ? rh_chart_notes_text(o2, d.note, d.nnote) : NULL;
        CHECK(o3 && !strcmp(o2, o3), "holds: a format-2 chart of taps is written back byte for byte");
        free(t), free(o2), free(o3);
        CHECK(rh_chart_parse(&d, "format = 3\nnotes = [\"1000ms A 30\", \"2s B\"]\n", err, sizeof err) != 0, "holds: a bad time still refused");
        CHECK(rh_chart_parse(&d, "format = 3\nnotes = [\"1000ms A 30\"]\n", err, sizeof err) == 0 && fabs(d.note[0].hold_ms - 500.0) < 1e-9,
              "holds: a length in ticks (30 = 500 ms)");
        CHECK(rh_chart_parse(&d, "format = 3\nnotes = [\"1000ms A 250 ms\"]\n", err, sizeof err) == 0 && fabs(d.note[0].hold_ms - 250.0) < 1e-9,
              "holds: \"250 ms\" with a space");
        CHECK(rh_chart_parse(&d, "format = 3\nnotes = [\"1000ms STICK 250ms\", \"1100ms CSTICK 300ms\"]\n", err, sizeof err) == 0 && fabs(d.note[0].hold_ms - 250.0) < 1e-9 &&
                  fabs(d.note[1].hold_ms - 300.0) < 1e-9,
              "holds: stick and C-stick holds read (refused before 2026-12-05)");
        CHECK(rh_chart_parse(&d, "format = 3\nnotes = [\"1000ms A 0ms\"]\n", err, sizeof err) != 0, "holds: a length of 0 is refused");
        CHECK(rh_chart_parse(&d, "format = 3\nnotes = [\"1000ms A 2b\"]\n", err, sizeof err) != 0, "holds: a length in beats is refused");
        CHECK(rh_chart_parse(&d, "format = 2\nnotes = [\"1000ms A 250ms\"]\n", err, sizeof err) != 0 && strstr(err, "format = 3"), "holds: format 2 refuses a hold");
    }
    // from takes: the threshold on one take's hit, and Combine's vote (more than half held that long: the median of them all)
    {
        const f32 one_long[1] = { 300.0F }, one_short[1] = { 200.0F };
        CHECK(fabs(rh_hold_decide(one_long, 1, 250.0) - 300.0) < 1e-6 && rh_hold_decide(one_short, 1, 250.0) == 0.0 && rh_hold_decide(one_long, 1, 0.0) == 0.0,
              "hold threshold: a hit held 300 ms is a hold at 250, one of 200 a tap; threshold 0: taps");
        RhTake t1 = { 0 }, t2 = { 0 }, t3 = { 0 };
        rh_take_add_hold(&t1, 1000.0, TTL_A, 300.0), rh_take_add_hold(&t2, 1010.0, TTL_A, 340.0), rh_take_add_hold(&t3, 990.0, TTL_A, 90.0);
        rh_take_add_hold(&t1, 2000.0, TTL_B, 400.0), rh_take_add_hold(&t2, 2005.0, TTL_B, 100.0), rh_take_add_hold(&t3, 1995.0, TTL_B, 120.0);
        rh_take_add(&t1, 3000.0, TTL_STICK), rh_take_add(&t2, 3004.0, TTL_STICK);
        const RhTake *all[3] = { &t1, &t2, &t3 };
        RhTakeNote o[8];
        RhCombineVotes v[8];
        RhCombineCfg cfg = { 2, 30.0, 0, 250.0 };
        const s32 n = rh_combine_votes(all, 3, &cfg, NULL, 0, o, v, 8);
        CHECK(n == 3 && o[0].lane == TTL_A && fabs(o[0].hold_ms - 300.0) < 1e-6 && o[1].lane == TTL_B && o[1].hold_ms == 0.0 && o[2].lane == TTL_STICK && o[2].hold_ms == 0.0 &&
                  v[0].n == 3 && v[1].n == 3 && v[2].n == 2,
              "combine: A held 300/340/90 ms: a hold of 300 (the median); B 400/100/120: a tap (one of three); the stick a tap; the votes kept");
        CHECK(fabs(rh_hold_decide(v[1].hold, v[1].n, 90.0) - 120.0) < 1e-6 && rh_hold_decide(v[0].hold, v[0].n, 350.0) == 0.0,
              "combine: the threshold changed: B is a hold of 120 at 90 ms; A a tap at 350 ms (the votes decided again)");
        cfg.hold_min_ms = 0.0;
        RhTakeNote q[8];
        CHECK(rh_combine(all, 3, &cfg, NULL, 0, q, 8) == 3 && q[0].hold_ms == 0.0, "combine: no threshold: taps (as before holds)");
        rh_take_free(&t1), rh_take_free(&t2), rh_take_free(&t3);
        // the chart's D-pad padding: D-pad notes closer than 60 ms merge into the one before (its hold reaching on); others untouched
        RhTakeNote m[6] = { { 1000.0, TTL_DPAD, 0.0 }, { 1012.0, TTL_A, 0.0 }, { 1020.0, TTL_DPAD, 300.0 }, { 1100.0, TTL_DPAD, 0.0 }, { 1300.0, TTL_DPAD, 0.0 },
                            { 1340.0, TTL_DPAD, 0.0 } };
        s32 merged = 0;
        const s32 mn = rh_notes_merge_dpad(m, 6, 60.0, 250.0, &merged);
        CHECK(mn == 4 && merged == 2 && m[0].lane == TTL_DPAD && fabs(m[0].hold_ms - 320.0) < 1e-9 && m[1].lane == TTL_A && fabs(m[2].ms - 1100.0) < 1e-9 &&
                  fabs(m[3].ms - 1300.0) < 1e-9 && m[3].hold_ms == 0.0,
              "chart D-pad padding: a D-pad note 20 ms after another merges (its hold carried: 320 ms), one 100 ms after stays, a tap 40 ms after a tap merges");
    }
    // the judge: press and release of holds (rhythm_chart.h "HOLD NOTES"), the D-pad padding
    {
        static RhChart c;
        static RhPlay p;
        RhReport r;
        const char *text = "format = 3\nnotes = [\"1000ms A 500ms\", \"2000ms B 500ms\", \"3000ms X 500ms\", \"4000ms DPAD 500ms\", \"5000ms Y 500ms\", "
                           "\"6000ms Z 500ms\", \"7000ms DPAD\", \"7100ms DPAD\", \"8000ms DPAD\", \"8100ms DPAD\"]\n";
        CHECK(rh_chart_parse(&c, text, err, sizeof err) == 0 && c.nnote == 10, "judge: a chart of holds and D-pad taps parses");
        c.end = 600;
        const HEv ev[] = {
            { 1000.0, TTL_A, false }, { 1510.0, TTL_A, true },                                // let go 10 ms late: EXCELLENT
            { 2000.0, TTL_B, false }, { 2200.0, TTL_B, true },                                // let go 300 ms early: BROKEN
            { 3000.0, TTL_X, false },                                                         // held well past the end (let go at 4900): done by itself
            { 4000.0, TTL_DPAD, false }, { 4010.0, TTL_DPAD, true }, { 4022.0, TTL_DPAD, false }, { 4505.0, TTL_DPAD, true },   // a roll inside the padding
            { 4900.0, TTL_X, true },
            { 5000.0, TTL_Y, false }, { 5590.0, TTL_Y, true },                                // 90 ms late: GREAT
            // Z: never pressed (dropped: its release isn't judged); a stray release of Z after it means nothing
            { 6600.0, TTL_Z, true },
            { 7000.0, TTL_DPAD, false }, { 7040.0, TTL_DPAD, true }, { 7100.0, TTL_DPAD, false }, { 7140.0, TTL_DPAD, true },   // a deliberate double tap
            { 8000.0, TTL_DPAD, false }, { 8020.0, TTL_DPAD, false }, { 8060.0, TTL_DPAD, true }, { 8100.0, TTL_DPAD, false },  // a diagonal, then the next
        };
        play_events(&c, ev, (s32)(sizeof ev / sizeof ev[0]), &p, &r);
        CHECK(p.hold[0].state == TT_HOLD_DONE && p.hold[0].rel == TTJ_EXCELLENT && fabs(p.hold[0].rel_off - 0.6F) < 1e-3, "judge: a hold let go 10 ms late: RELEASE EXCELLENT, +0.6 ticks");
        CHECK(p.hold[1].state == TT_HOLD_BROKEN && p.hold[1].rel == TTJ_MISS && p.judge.notes[1].judgment == TTJ_EXCELLENT, "judge: let go 300 ms early: BROKEN (its press still EXCELLENT)");
        CHECK(p.hold[2].state == TT_HOLD_AUTO && p.hold[2].rel == RH_REL_AUTO && p.hold[2].rel_at == 3500 * 6 / 100 + 11,
              "judge: held past the end: done by itself at the end + the GOOD window (tick 221), as GOOD");
        CHECK(p.hold[3].state == TT_HOLD_DONE && p.hold[3].rel == TTJ_EXCELLENT, "judge: a D-pad hold rolled to another direction inside the padding goes on: released on time");
        CHECK(p.hold[4].state == TT_HOLD_DONE && p.hold[4].rel == TTJ_GREAT && p.hold[4].rel_off > 5.3F, "judge: let go 90 ms late: RELEASE GREAT (late)");
        CHECK(p.hold[5].state == TT_HOLD_DROPPED && p.judge.notes[5].judgment == TTJ_MISS, "judge: a hold never pressed: its press a MISS, the hold DROPPED");
        CHECK(p.judge.notes[6].judgment == TTJ_EXCELLENT && p.judge.notes[7].judgment == TTJ_EXCELLENT, "judge: a deliberate D-pad double tap 100 ms apart: two hits");
        CHECK(p.judge.notes[8].judgment == TTJ_EXCELLENT && p.judge.notes[9].judgment == TTJ_EXCELLENT && p.dpad_ignored == 2 && r.extras == 0,
              "judge: a diagonal's second direction (20 ms) is ignored: no extra, the next D-pad note still hit");
        CHECK(r.holds == 6 && r.rel_counts[TTJ_EXCELLENT] == 2 && r.rel_counts[TTJ_GREAT] == 1 && r.rel_counts[TTJ_GOOD] == 1 && r.rel_auto == 1 && r.broken == 1 &&
                  r.dropped == 1 && r.rel_hit == 3 && r.rel_late == 3 && r.rel_early == 0,
              "report: 6 holds, releases 2 EXCELLENT 1 GREAT 1 GOOD (held past), 1 broken, 1 dropped; 3 let go in the window, all late");
        printf("    (release mean %+.1f ms, size %.1f; accuracy %.1f %% (the presses alone %.1f %%), grade %c, max combo %d)\n", r.rel_mean_ms, r.rel_mean_abs_ms,
               r.accuracy, timingtest_accuracy(&p.judge), r.grade, (int)r.max_combo);
        // accuracy: 9 presses EXCELLENT + Z's MISS (9 of 10) and the 6 releases 1 + 1 + 0.5 + 0.75 + 0 + 0: (9 + 3.25) / 16
        CHECK(fabs(r.accuracy - 100.0 * 12.25 / 16.0) < 1e-6 && fabs(r.rel_mean_ms - (10.0 + 5.0 + 90.0) / 3.0) < 1.0, "report: the releases count in the accuracy; their mean offset");
        // the combo: a break ends it, a judged release adds one
        const HEv ev2[] = { { 1000.0, TTL_A, false }, { 1500.0, TTL_A, true }, { 2000.0, TTL_B, false }, { 2100.0, TTL_B, true }, { 3000.0, TTL_X, false } };
        static RhChart c2;
        CHECK(rh_chart_parse(&c2, "format = 3\nnotes = [\"1000ms A 500ms\", \"2000ms B 500ms\", \"3000ms X\"]\n", err, sizeof err) == 0, "judge: a second chart");
        c2.end = 300;
        play_events(&c2, ev2, 5, &p, &r);
        CHECK(r.max_combo == 3 && p.judge.combo == 1, "judge combo: A's press and release, B's press (3), B broken (0), X (1)");
        // the D-pad padding is one value: 0 turns it off (the diagonal's second direction is then an extra)
        rh_play_init(&p, &c);
        rh_play_set_dpad_padding(&p, 0.0);
        RhFire f;
        rh_play_press(&p, &c, TTL_DPAD, 8000.0 * 0.06, 480, &f);
        rh_play_press(&p, &c, TTL_DPAD, 8020.0 * 0.06, 481, &f);
        CHECK(p.dpad_ignored == 0 && p.judge.notes[9].judgment == TTJ_GOOD, "judge: padding 0: a second direction 20 ms later takes the next D-pad note (a GOOD 80 ms early)");
    }
    // recording: the detector's D-pad padding (a diagonal, a roll inside it, a deliberate double tap outside it) and the take's holds
    {
        RhDetect d;
        RhStickCfg cfg = rh_stick_default();
        CHECK(cfg.dpad_merge_ms == RH_DPAD_PAD_MS && RH_DPAD_PAD_MS == 60.0F, "D-pad padding: 60 ms by default (stick.toml dpad_merge_ms)");
        rh_detect_init(&d, &cfg);
        RhTake t = { 0 };
        t.speed = 1.0F;
        f64 m = 1.0;
        typedef struct { f64 ms; u16 b; } Ev;
        static const Ev ev[] = {
            { 0.0, 0 },
            { 100.0, PAD_DUP }, { 105.0, PAD_DUP | PAD_DRIGHT }, { 300.0, 0 },             // a diagonal: one hit, held 200 ms
            { 500.0, PAD_DUP }, { 509.0, 0 }, { 524.0, PAD_DRIGHT }, { 800.0, 0 },          // a roll: up let go 9 ms in, right 24 ms after: one hit, held 300
            { 1000.0, PAD_DLEFT }, { 1040.0, 0 }, { 1100.0, PAD_DLEFT }, { 1140.0, 0 },     // a deliberate double tap 100 ms apart: two hits
            { 1300.0, PAD_DDOWN }, { 1320.0, 0 }, { 1361.0, PAD_DUP }, { 1400.0, 0 },       // a second press 61 ms after: past the padding, a new hit
        };
        s32 hits = 0, merged = 0;
        for (size_t i = 0; i < sizeof ev / sizeof ev[0]; i++) {
            PadFrame p = { 0 };
            p.buttons = ev[i].b;
            RhLaneHit h[RH_LANES];
            hits += rh_take_feed_at(&t, &d, p, ev[i].ms, take_song_08, &m, h);
            merged += d.dpad_merged;
        }
        static const f64 at[] = { 100.0, 500.0, 1000.0, 1100.0, 1300.0, 1361.0 }, hold[] = { 200.0, 300.0, 40.0, 40.0, 20.0, 39.0 };
        bool ok = t.n == 6 && hits == 6 && merged == 2;
        for (s32 i = 0; ok && i < 6; i++) ok = t.note[i].lane == TTL_DPAD && fabs(t.note[i].ms - at[i]) < 1e-9 && fabs(t.note[i].hold_ms - hold[i]) < 1e-9;
        for (s32 i = 0; i < t.n; i++) printf("    note %.1f %s hold %.1f\n", t.note[i].ms, rh_lane_name(t.note[i].lane), t.note[i].hold_ms);
        CHECK(ok, "recording D-pad padding: a diagonal one hit; a roll inside the padding one hit whose hold goes on; a double tap 100 ms apart two; 61 ms apart two");
        rh_take_free(&t);
    }
}
static void test_combine(void)
{
    RhTake t1 = { 0 }, t2 = { 0 }, t3 = { 0 };
    rh_take_add(&t1, 1000.0, TTL_A), rh_take_add(&t1, 2003.0, TTL_A), rh_take_add(&t1, 1500.0, TTL_B);
    rh_take_add(&t2, 1010.0, TTL_A), rh_take_add(&t2, 1990.0, TTL_A), rh_take_add(&t2, 3000.0, TTL_STICK);
    rh_take_add(&t3, 995.0, TTL_A), rh_take_add(&t3, 1520.0, TTL_B), rh_take_add(&t3, 2600.0, TTL_A);
    const RhTake *all[3] = { &t1, &t2, &t3 };
    RhTakeNote o[16];
    RhCombineCfg cfg = { 2, 30.0, 0, 0.0 };
    s32 n = rh_combine(all, 3, &cfg, NULL, 0, o, 16);
    CHECK(n == 3 && o[0].lane == TTL_A && fabs(o[0].ms - (1000.0 + 1010.0 + 995.0) / 3.0) < 1e-9 && o[1].lane == TTL_B && fabs(o[1].ms - 1510.0) < 1e-9 &&
              o[2].lane == TTL_A && fabs(o[2].ms - 1996.5) < 1e-9,
          "combine: notes in 2 of 3 takes within 30 ms, at their mean (a note in one take, or on another lane, is left out)");
    cfg.min_takes = 3;
    n = rh_combine(all, 3, &cfg, NULL, 0, o, 16);
    CHECK(n == 1 && o[0].lane == TTL_A, "combine: in all 3 takes: one note");
    cfg.min_takes = 2, cfg.snap_div = 2;
    const f64 beats[] = { 0.0, 500.0, 1000.0, 1500.0, 2000.0 };
    n = rh_combine(all, 3, &cfg, beats, 5, o, 16);
    CHECK(n == 3 && o[0].ms == 1000.0 && o[1].ms == 1500.0 && o[2].ms == 2000.0, "combine: snapped to the beat map's half beats");
    cfg.snap_div = 0, cfg.win_ms = 4.0;
    n = rh_combine(all, 3, &cfg, NULL, 0, o, 16);
    CHECK(n == 0, "combine: a window of 4 ms: nothing agrees");
    // a double tap in one take is one take's vote, not two
    RhTake d1 = { 0 }, d2 = { 0 };
    rh_take_add(&d1, 1000.0, TTL_X), rh_take_add(&d1, 1015.0, TTL_X), rh_take_add(&d2, 1005.0, TTL_X);
    const RhTake *dd[2] = { &d1, &d2 };
    cfg = (RhCombineCfg){ 2, 30.0, 0, 0.0 };
    n = rh_combine(dd, 2, &cfg, NULL, 0, o, 16);
    CHECK(n == 1 && fabs(o[0].ms - 1002.5) < 1e-9, "combine: a double tap in one take counts once (its nearest)");
    const RhTake *one[1] = { &d1 };
    cfg.min_takes = 2;
    CHECK(rh_combine(one, 1, &cfg, NULL, 0, o, 16) == 0, "combine: one take can't make 2");
    // the grid
    const f64 b2[] = { 1000.0, 1500.0 };
    CHECK(rh_grid_snap(b2, 2, 4, 700.0) == 750.0 && rh_grid_snap(b2, 2, 4, 2010.0) == 2000.0 && rh_grid_snap(b2, 2, 1, 1240.0) == 1000.0 &&
              rh_grid_snap(b2, 1, 4, 1234.0) == 1234.0,
          "grid snap: quarter beats carried on past both ends; whole beats; no beat map: as it is");
    rh_take_free(&t1), rh_take_free(&t2), rh_take_free(&t3), rh_take_free(&d1), rh_take_free(&d2);
}

// --- stick holds (rhythm_take.h "Stick holds", rhythm_chart.h "STICK HOLDS") ---------------------------------------------------------
// A stick path: key places (ms, x, y in throws), straight between them; sampled every 8 ms (a 125 Hz pad). `rattle`: +-2 degrees on alternate
// samples while the stick is at a key's place (a stick held against the gate).
typedef struct SKey { f64 ms; f32 x, y; bool rattle; } SKey;
#define SK_STEP 8.0

static void sk_at(const SKey *k, s32 n, f64 ms, f32 *x, f32 *y)
{
    s32 i = 0;
    while (i + 1 < n && k[i + 1].ms <= ms) i++;
    if (i + 1 >= n || ms <= k[i].ms) {
        *x = k[i].x, *y = k[i].y;
    } else {
        const f32 a = (f32)((ms - k[i].ms) / (k[i + 1].ms - k[i].ms));
        *x = k[i].x + (k[i + 1].x - k[i].x) * a, *y = k[i].y + (k[i + 1].y - k[i].y) * a;
    }
    if (k[i].rattle && (i + 1 >= n || (*x == k[i + 1].x && *y == k[i + 1].y))) {   // (held at the place: +-2 degrees)
        const f32 c = 0.99939F, s = ((s32)(ms / SK_STEP) & 1) ? 0.0349F : -0.0349F, ox = *x, oy = *y;
        *x = ox * c - oy * s, *y = ox * s + oy * c;
    }
}

static s8 sk_byte(f32 v) { return (s8)(v >= 1.0F ? 127 : v <= -1.0F ? -127 : (s32)lroundf(v * 127.0F)); }
static f64 sk_song(void *u, f64 ms) { (void)u; return ms; }

// A take recorded from a stick path (main stick, or the C-stick with `c`), to `until` ms; stopped there.
static void sk_take(RhTake *t, const SKey *k, s32 n, f64 until, bool c)
{
    RhDetect d;
    RhStickCfg cfg = rh_stick_default();
    rh_detect_init(&d, &cfg);
    memset(t, 0, sizeof *t);
    t->speed = 1.0F;
    for (f64 ms = 0.0; ms <= until; ms += SK_STEP) {
        f32 x, y;
        sk_at(k, n, ms, &x, &y);
        PadFrame p = { 0 };
        if (c) p.cx = sk_byte(x), p.cy = sk_byte(y);
        else p.sx = sk_byte(x), p.sy = sk_byte(y);
        RhLaneHit h[RH_LANES];
        rh_take_feed_at(t, &d, p, ms, sk_song, NULL, h);
    }
    rh_take_close_holds(t, &d, until);
}

// The judge over a stick path through the detector (judging: the play tolerance), every sample's releases then hits, as the callers do.
static void sk_play(const RhChart *c, RhPlay *p, const SKey *k, s32 n, f64 until, RhReport *rep)
{
    rh_play_init(p, c);
    RhDetect d;
    RhStickCfg cfg = rh_stick_default();
    rh_detect_init(&d, &cfg);
    d.judging = true;
    rh_play_set_stick_link(p, cfg.hold_link_ms);
    RhFire f;
    s32 adv = -1;
    for (f64 ms = 0.0; ms <= until; ms += SK_STEP) {
        const s32 now = (s32)floor(ms * 0.06);
        while (adv + 1 < now) rh_play_advance(p, c, ++adv, &f);
        f32 x, y;
        sk_at(k, n, ms, &x, &y);
        PadFrame pf = { 0 };
        pf.sx = sk_byte(x), pf.sy = sk_byte(y);
        RhLaneHit h[RH_LANES];
        const s32 nh = rh_detect_feed(&d, pf, ms, h);
        for (s32 l = 0; l < RH_LANES; l++)
            if (d.released & (1u << l)) rh_play_release(p, c, l, rh_detect_release_ms(&d, l) * 0.06, now);
        for (s32 i = 0; i < nh; i++) rh_play_press(p, c, h[i].lane, h[i].ms * 0.06, now, &f);
    }
    rh_play_finish(p, (s32)floor(until * 0.06));
    rh_play_report(p, rep);
}

static void test_stick_holds(void)
{
    char err[200];
    // recording: centre, a flick right (held, rattling against the gate), a flick on to up from there (straight across, not round the rim),
    // held, back to the centre: two hits, the first hold ending exactly on the second hit, the second where the stick went under hold_min
    {
        static const SKey k[] = { { 0, 0, 0, false }, { 496, 0, 0, false }, { 520, 1, 0, true }, { 1000, 1, 0, false }, { 1024, 0, 1, true },
                                  { 1500, 0, 1, false }, { 1524, 0, 0, false } };
        for (s32 c = 0; c < 2; c++) {
            RhTake t;
            sk_take(&t, k, (s32)(sizeof k / sizeof k[0]), 2000.0, c != 0);
            const u8 L = c ? TTL_CSTICK : TTL_STICK;
            const bool ok = t.n == 2 && t.note[0].lane == L && t.note[1].lane == L && fabs(t.note[0].ms - 512.0) < 1e-9 && fabs(t.note[1].ms - 1016.0) < 1e-9;
            CHECK(ok, c ? "stick holds: the C-stick's flick, hold, flick on: two hits" : "stick holds: flick right, hold, flick on to up: two hits (512, 1016 ms)");
            CHECK(ok && t.note[0].ms + t.note[0].hold_ms == t.note[1].ms && rh_take_linked(&t, 0),
                  c ? "stick holds: the C-stick's chain is gapless too" : "stick holds: the first hold ends exactly at the next hit (gapless; rh_take_linked)");
            CHECK(ok && fabs(t.note[1].hold_ms - (1520.0 - 1016.0)) < 1e-9 && !rh_take_linked(&t, 1),
                  "stick holds: the last hold ends where the stick went under hold_min on its way back to the centre (the 1520 ms sample)");
            for (s32 i = 0; !ok && i < t.n; i++) printf("    note %.1f %s hold %.1f\n", t.note[i].ms, rh_lane_name(t.note[i].lane), t.note[i].hold_ms);
            rh_take_free(&t);
        }
    }
    // a hold ended by drifting back to the centre slowly (600 ms: no hit, the stick rests all the way); a flick let go (a spring back) is
    // a short hold (a tap in the chart); a flick from a held left to the right, through the centre, is a new hit and the left hold ends on it
    {
        static const SKey k[] = { { 0, 0, 0, false }, { 496, 0, 0, false }, { 520, 1, 0, false }, { 1000, 1, 0, false }, { 1600, 0, 0, false },
                                  { 2000, 0, 0, false }, { 2024, 1, 0, false }, { 2048, 0, 0, false },
                                  { 3000, 0, 0, false }, { 3024, -1, 0, false }, { 3500, -1, 0, false }, { 3532, 1, 0, false }, { 4000, 1, 0, false } };
        RhTake t;
        sk_take(&t, k, (s32)(sizeof k / sizeof k[0]), 4500.0, false);
        const bool ok = t.n == 4 && fabs(t.note[0].ms - 512.0) < 1e-9 && fabs(t.note[1].ms - 2016.0) < 1e-9 && fabs(t.note[2].ms - 3016.0) < 1e-9;
        CHECK(ok, "stick holds: a slow drift back makes no hit; a flick let go one; a flick from held left to right one more (4 hits)");
        // the drift: under hold_min (0.5) at 1300 ms (1000 + 0.5 of 600)
        CHECK(ok && fabs(t.note[0].ms + t.note[0].hold_ms - 1304.0) <= SK_STEP + 1e-9 && !rh_take_linked(&t, 0),
              "stick holds: a drift back to the centre ends the hold where it went under hold_min (about 1300 ms)");
        CHECK(ok && t.note[1].hold_ms > 0.0 && t.note[1].hold_ms < 60.0, "stick holds: a flick let go (sprung back) is a short hold: a tap at the hold threshold");
        CHECK(ok && t.note[2].ms + t.note[2].hold_ms == t.note[3].ms && rh_take_linked(&t, 2) && t.note[3].ms > 3500.0 && t.note[3].ms < 3532.0,
              "stick holds: a flick from a held place (left, through the centre to the right) is a new hit; the left hold ends on it");
        for (s32 i = 0; !ok && i < t.n; i++) printf("    note %.1f %s hold %.1f\n", t.note[i].ms, rh_lane_name(t.note[i].lane), t.note[i].hold_ms);
        char *txt = rh_take_text(&t);
        RhTake b = { 0 };
        CHECK(txt && rh_take_parse(&b, txt, err, sizeof err) == 0 && b.n == 4 && rh_take_linked(&b, 2) && !rh_take_linked(&b, 0),
              "stick holds: a take file keeps them (gapless within its 0.1 ms rounding)");
        free(txt), rh_take_free(&b), rh_take_free(&t);
    }
    // a hold back inside the tolerance before it settled elsewhere goes on (held at 0.9, a slip under hold_min to 0.48 for a sample and back:
    // too small a motion to hit). (A dip that does travel `travel` and back out is a re-flick: a hit, which ends the hold there.)
    {
        static const SKey k[] = { { 0, 0, 0, false }, { 496, 0, 0, false }, { 520, 0.9F, 0, false }, { 800, 0.9F, 0, false }, { 808, 0.48F, 0, false },
                                  { 816, 0.9F, 0, false }, { 1200, 0.9F, 0, false }, { 1224, 0, 0, false } };
        RhTake t;
        sk_take(&t, k, (s32)(sizeof k / sizeof k[0]), 1600.0, false);
        CHECK(t.n == 1 && t.note[0].ms + t.note[0].hold_ms > 1200.0, "stick holds: a slip out of the tolerance and back (16 ms) doesn't end the hold");
        rh_take_free(&t);
    }
    // the chart: stick holds round trip; a gapless one is written ending exactly on the next note's written time
    {
        static RhChart c;
        RhNoteDef nd[3] = { { 0 } };
        nd[0].ms = 1000.06, nd[0].lane = TTL_STICK, nd[0].hold_ms = 499.99;   // (its end 1500.05: the next note's time)
        nd[1].ms = 1500.05, nd[1].lane = TTL_STICK, nd[1].hold_ms = 300.0;
        nd[2].ms = 2000.0, nd[2].lane = TTL_CSTICK, nd[2].hold_ms = 250.0;
        const char *base = "format = 2\ntitle = \"stick holds\"\nnotes = []\n";
        char *t = rh_chart_notes_text(base, nd, 3);
        CHECK(t && strstr(t, "format = 3\n") && strstr(t, "\"1500.0ms STICK 300.0ms\"") && strstr(t, "\"2000.0ms CSTICK 250.0ms\""),
              "stick holds: written under format = 3");
        CHECK(t && rh_chart_parse(&c, t, err, sizeof err) == 0 && c.nnote == 3 && fabs(c.note[0].ms + c.note[0].hold_ms - c.note[1].ms) < 1e-6 &&
                  fabs(c.note[2].hold_ms - 250.0) < 1e-9,
              "stick holds: read back; the gapless one ends exactly on the next note (written as its time less its own, after rounding)");
        char *t2 = t ? rh_chart_notes_text(t, c.note, c.nnote) : NULL;
        CHECK(t2 && !strcmp(t, t2), "stick holds: written again unchanged");
        free(t), free(t2);
    }
    // Combine and picking: the hold threshold decides stick holds as buttons'; most takes ending a stick hold at their next stick hit make the
    // proposal's hold end on the next proposed stick note (gapless)
    {
        RhTake t1 = { 0 }, t2 = { 0 }, t3 = { 0 };
        rh_take_add_hold(&t1, 1000.0, TTL_STICK, 500.0), rh_take_add_hold(&t1, 1500.0, TTL_STICK, 80.0);    // linked
        rh_take_add_hold(&t2, 1020.0, TTL_STICK, 470.0), rh_take_add_hold(&t2, 1490.0, TTL_STICK, 60.0);    // linked
        rh_take_add_hold(&t3, 990.0, TTL_STICK, 300.0), rh_take_add_hold(&t3, 1500.0, TTL_STICK, 400.0);    // drifted off at 1290: not linked
        rh_take_add_hold(&t1, 3000.0, TTL_CSTICK, 100.0), rh_take_add_hold(&t2, 3010.0, TTL_CSTICK, 120.0), rh_take_add_hold(&t3, 3005.0, TTL_CSTICK, 90.0);
        CHECK(rh_take_linked(&t1, 0) && rh_take_linked(&t2, 0) && !rh_take_linked(&t3, 0) && !rh_take_linked(&t1, 1), "stick holds: rh_take_linked");
        const RhTake *all[3] = { &t1, &t2, &t3 };
        RhTakeNote o[8];
        RhCombineVotes v[8];
        RhCombineCfg cfg = { 2, 40.0, 0, 250.0 };
        const s32 n = rh_combine_votes(all, 3, &cfg, NULL, 0, o, v, 8);
        CHECK(n == 3 && o[0].lane == TTL_STICK && v[0].linked == 2 && fabs(o[0].ms + o[0].hold_ms - o[1].ms) < 1e-9 && o[1].hold_ms == 0.0 && o[2].lane == TTL_CSTICK &&
                  o[2].hold_ms == 0.0,
              "combine: a stick hold two of three takes ended at the next flick ends on the next proposed note (gapless); short ones taps");
        printf("    (proposal: %.2f STICK hold %.2f, %.2f STICK, %.2f CSTICK)\n", o[0].ms, o[0].hold_ms, o[1].ms, o[2].ms);
        cfg.hold_min_ms = 600.0;
        CHECK(rh_combine_votes(all, 3, &cfg, NULL, 0, o, v, 8) == 3 && o[0].hold_ms == 0.0, "combine: the threshold above the holds: the stick note a tap");
        // picking: a linked hold whose next note is picked too ends on it (rh_notes_link within a tolerance); one whose next isn't stays
        RhTakeNote pk[3] = { { 1000.0, TTL_STICK, 500.04 }, { 1500.0, TTL_STICK, 0.0 }, { 2000.0, TTL_STICK, 400.0 } };
        const u8 lk[3] = { 1, 0, 1 };
        CHECK(rh_notes_link(pk, 3, lk, 1.0) == 1 && pk[0].hold_ms == 500.0 && pk[2].hold_ms == 400.0, "pick: a linked stick hold ends exactly on the next note picked");
        rh_take_free(&t1), rh_take_free(&t2), rh_take_free(&t3);
    }
    // the judge (the play tolerance, through the detector): a gapless chain kept (1000 -> 1500 -> held), a hold broken by drifting back
    // early, a hold kept by flicking on to the next note 76 ms before its end (the next note's press judged on time), a missed head dropped
    {
        static RhChart c;
        static RhPlay p;
        RhReport r;
        const char *text = "format = 3\nnotes = [\"1000ms STICK 500ms\", \"1500ms STICK 500ms\", \"3000ms STICK 600ms\", \"5000ms STICK 500ms\", \"5500ms STICK\", "
                           "\"7000ms STICK 500ms\"]\n";
        CHECK(rh_chart_parse(&c, text, err, sizeof err) == 0 && c.nnote == 6, "judge: a chart of stick holds parses");
        c.end = 8000 * 6 / 100;
        static const SKey k[] = {
            { 0, 0, 0, false }, { 984, 0, 0, false }, { 1008, 1, 0, true }, { 1480, 1, 0, false }, { 1504, 0, 1, true }, { 2008, 0, 1, false }, { 2032, 0, 0, false },
            { 2976, 0, 0, false }, { 3000, 1, 0, true }, { 3152, 1, 0, false }, { 3352, 0, 0, false },                // (left at ~3280: 320 ms before the end)
            { 4984, 0, 0, false }, { 5008, 1, 0, true }, { 5400, 1, 0, false }, { 5432, -1, 0, true }, { 5800, -1, 0, false }, { 5824, 0, 0, false },
        };
        sk_play(&c, &p, k, (s32)(sizeof k / sizeof k[0]), 8000.0, &r);
        CHECK(p.judge.notes[0].judgment == TTJ_EXCELLENT && p.hold[0].stick && p.hold[0].state == TT_HOLD_DONE && p.hold[0].rel == RH_STICK_KEPT,
              "judge: a stick hold's head (the flick) EXCELLENT; flicked on to the next note at its end: KEPT");
        CHECK(p.judge.notes[1].judgment == TTJ_EXCELLENT && p.hold[1].state == TT_HOLD_DONE, "judge: the next note (the flick on) judged on time; its hold kept");
        CHECK(p.hold[2].state == TT_HOLD_BROKEN && p.hold[2].rel_off < -RH_STICK_GRACE, "judge: drifted back to the centre 320 ms before the end: BROKEN");
        CHECK(p.hold[3].state == TT_HOLD_DONE && p.judge.notes[4].judgment != TTJ_MISS && p.judge.notes[4].off < 0.0F,
              "judge: flicked on to the next note 76 ms before the hold's end (inside the grace): KEPT, and that flick is the next note's press (early)");
        CHECK(p.hold[5].state == TT_HOLD_DROPPED && p.judge.notes[5].judgment == TTJ_MISS, "judge: a stick hold never flicked: DROPPED");
        CHECK(r.stick_holds == 5 && r.stick_kept == 3 && r.stick_broken == 1 && r.stick_dropped == 1 && r.holds == 0 && r.broken == 0 && r.extras == 0,
              "report: 5 stick holds, 3 kept, 1 broken, 1 dropped (apart from the button holds)");
        // accuracy: presses 5 of 6 (notes[4] by its tier), stick holds 3 kept (1 each) of 5
        const f64 want = 100.0 * (p.judge.acc_sum + 3.0) / 11.0;
        CHECK(fabs(r.accuracy - want) < 1e-6, "report: a kept stick hold counts as one EXCELLENT judgment in the accuracy, broken / dropped 0");
        printf("    (stick holds: accuracy %.1f %%, grade %c, max combo %d; notes[4] off %+.1f ticks)\n", r.accuracy, r.grade, (int)r.max_combo, (double)p.judge.notes[4].off);
    }
    // the grace window: at most half the hold (a 250 ms hold breaks when left more than 125 ms before its end)
    {
        static RhChart c;
        static RhPlay p;
        CHECK(rh_chart_parse(&c, "format = 3\nnotes = [\"1000ms STICK 250ms\"]\n", err, sizeof err) == 0, "judge: a short stick hold parses");
        c.end = 120;
        rh_play_init(&p, &c);
        CHECK(fabs(rh_stick_grace(&p, 0) - 7.5) < 1e-9, "judge: a 250 ms stick hold's grace is half of it (7.5 ticks), not 12");
        RhFire f;
        rh_play_press(&p, &c, TTL_STICK, 60.0, 60, &f);
        rh_play_release(&p, &c, TTL_STICK, 69.0, 69);   // (left 150 ms in: 100 ms before the end, inside 125)
        CHECK(p.hold[0].state == TT_HOLD_DONE, "judge: left 100 ms before a 250 ms hold's end: kept");
        rh_play_init(&p, &c);
        rh_play_press(&p, &c, TTL_STICK, 60.0, 60, &f);
        rh_play_release(&p, &c, TTL_STICK, 63.0, 63);   // (left 50 ms in: 200 ms before the end)
        CHECK(p.hold[0].state == TT_HOLD_BROKEN, "judge: left 200 ms before a 250 ms hold's end: broken");
    }
}

// --- latency calibration (PB-RH-CALIB): taps on a metronome against its clicks, and the estimate used as the latency field ----------------
// A simulated output: the song started at wall ns0 at `speed`; the heard clock (what rh_clock_observe reads once a frame) is the song's
// position less the output queue Q, and the player hears a click D ms of their own time after the heard clock reaches it (the device's
// own latency past the queue), then taps `jit` ms after that. Each tap goes through the same functions a take's hit does: rh_clock_at at
// its instant, then rh_calib_tap; the estimate then recorded with as the take's latency (rh_take_feed) must put the hits on the clicks.
static u32 cal_rng = 12345u;
static f64 cal_jit(f64 amp)   // (deterministic, uniform in -amp..amp)
{
    cal_rng = cal_rng * 1664525u + 1013904223u;
    return amp * (2.0 * (f64)(cal_rng >> 8) / (f64)(1u << 24) - 1.0);
}

// The clock's readings (a reading a frame: the heard position Q behind the render position) from wall ms *t up to `until_ms`.
typedef struct CalOut { RhClock c; u64 ns0; f32 speed; f64 q_ms, t; } CalOut;
static void cal_start(CalOut *o, u64 ns0, f32 speed, f64 q_ms)
{
    o->ns0 = ns0, o->speed = speed, o->q_ms = q_ms, o->t = 0.0;
    rh_clock_start(&o->c, 0.0, ns0, speed);
}
static void cal_run(CalOut *o, f64 until_ms)
{
    for (; o->t <= until_ms; o->t += 1000.0 / 60.0) {
        const f64 heard = (o->t - o->q_ms) * (f64)o->speed;
        if (heard >= 0.0) rh_clock_observe(&o->c, heard, o->ns0 + (u64)llround(o->t * 1e6));
    }
}

static void test_calib(void)
{
    // the estimator alone: count-in ignored, a second tap on one click ignored, outliers out of the median and mean
    {
        RhCalib c;
        rh_calib_init(&c, 1000.0, 600.0, 4, 24);
        f64 off = 0.0;
        s32 k = -1;
        CHECK(rh_calib_tap(&c, 1000.0 + 600.0 * 2 + 40.0, NULL, NULL) == 0 && c.ignored == 1 && c.n == 0, "calib: a tap on the count-in is ignored");
        CHECK(rh_calib_tap(&c, 1000.0 + 600.0 * 5 + 42.0, &off, &k) == 1 && fabs(off - 42.0) < 1e-9 && k == 5, "calib: a tap 42 ms after click 5 is +42 (late)");
        CHECK(rh_calib_tap(&c, 1000.0 + 600.0 * 5 + 90.0, NULL, NULL) == 0 && c.n == 1, "calib: a second tap on the same click is ignored");
        CHECK(rh_calib_tap(&c, 1000.0 + 600.0 * 7 - 250.0, &off, &k) == 1 && k == 7 && fabs(off + 250.0) < 1e-9,
              "calib: a tap 350 ms after click 6 (more than half a beat) is the next click's, 250 ms early");
        rh_calib_init(&c, 1000.0, 600.0, 4, 24);
        for (s32 i = 4; i < 24; i++) rh_calib_tap(&c, 1000.0 + 600.0 * i + 40.0 + cal_jit(10.0), NULL, NULL);
        rh_calib_tap(&c, 1000.0 + 600.0 * 24 + 180.0, NULL, NULL);   // (two wild taps)
        rh_calib_tap(&c, 1000.0 + 600.0 * 25 - 200.0, NULL, NULL);
        RhCalibResult r;
        const bool ok = rh_calib_result(&c, &r);
        CHECK(ok && r.n == 22 && r.outliers == 2 && r.used == 20 && fabs(r.median - 40.0) < 5.0 && fabs(r.mean - 40.0) < 4.0 && r.sd > 2.0 && r.sd < 8.0,
              "calib: 20 taps at +40 +-10 ms and 2 wild ones: the wild ones are outliers, median and mean ~40, sd ~6");
        CHECK(rh_calib_outlier(&c, 20) && rh_calib_outlier(&c, 21) && !rh_calib_outlier(&c, 0), "calib: the wild taps flagged");
        printf("    (median %.2f, mean %.2f, sd %.2f, MAD %.2f, band %.1f)\n", r.median, r.mean, r.sd, r.mad, r.band);
        CHECK(!rh_calib_done(&c), "calib: 22 of 24 wanted: not done");
        rh_calib_init(&c, 0.0, 500.0, 0, 3);
        CHECK(!rh_calib_result(&c, &r) && r.n == 0, "calib: no estimate under 3 taps");
        rh_calib_tap(&c, 480.0, NULL, NULL), rh_calib_tap(&c, 985.0, NULL, NULL), rh_calib_tap(&c, 1490.0, NULL, NULL);
        CHECK(rh_calib_result(&c, &r) && fabs(r.median + 15.0) < 1e-9 && rh_calib_done(&c), "calib: taps early by 20 / 15 / 10 ms: -15 (negative = early)");
    }
    // the setting: studio.toml's latency_ms (the field, "Use N ms"), absent, clamped
    {
        f32 v = 7.0F;
        CHECK(rh_latency_parse("hold_min_ms = 250\nlead_in_ms = 3000\nlatency_ms = 38   # the output's latency\n", &v) && v == 38.0F,
              "calib setting: studio.toml's latency_ms = 38 read");
        v = 7.0F;
        CHECK(!rh_latency_parse("hold_min_ms = 250\n", &v) && v == 7.0F && !rh_latency_parse(NULL, &v), "calib setting: none in the file: not set (the command line's or 0 stays)");
        CHECK(rh_latency_parse("latency_ms = -12.5\n", &v) && v == -12.5F && rh_latency_parse("latency_ms = 900\n", &v) && v == RH_LATENCY_MAX_MS,
              "calib setting: negative kept, past the field's range clamped");
    }
    // the metronome: each click's first sample at round(ms * rate / 1000), silence before it, the length
    {
        const u32 rate = 48000, n = rh_calib_metronome_frames(rate, 1000.0, 600.0, 10);
        s16 *pcm = (s16 *)malloc((size_t)n * sizeof *pcm);
        const u32 got = rh_calib_metronome(pcm, n, rate, 1000.0, 600.0, 10, 4);
        bool on = got == n && n == (u32)(48000 * 6.4 + 48000);
        for (s32 k = 0; k < 10 && on; k++) {
            const u32 s0 = (u32)llround((1000.0 + 600.0 * k) * 48.0);
            on = pcm[s0 - 1] == 0 && pcm[s0 - 2] == 0 && (pcm[s0 + 2] != 0 || pcm[s0 + 3] != 0);
        }
        CHECK(on, "calib metronome: 10 clicks, each starting on its exact sample (1000 + 600 k ms at 48 kHz), the song 1 s past the last");
        free(pcm);
    }
    // the whole path at 1x and at 0.8x: the latency it measures, recorded with, puts a take's hits on the clicks (the sign and the scale)
    const f32 speeds[2] = { 1.0F, 0.8F };
    for (s32 si = 0; si < 2; si++) {
        const f32 sp = speeds[si];
        const f64 Q = 45.0, D = 37.0, beat = 600.0, first = 1000.0;   // (D: the latency to find)
        const u64 ns0 = 2000000000ull;
        CalOut clk;
        cal_start(&clk, ns0, sp, Q);
        RhCalib c;
        rh_calib_init(&c, first, beat, 4, 24);
        cal_rng = 777u;
        for (s32 k = 0; k < 30; k++) {
            const f64 click = first + beat * k;
            const f64 heard_wall = click / (f64)sp + Q;                  // (wall ms when the heard clock reaches the click)
            const f64 tap_wall = heard_wall + D + cal_jit(8.0);          // (heard D ms later, tapped with the player's jitter)
            const u64 ns = ns0 + (u64)llround(tap_wall * 1e6);
            cal_run(&clk, tap_wall);   // (the frames up to the tap's: read at the next frame, as the studio does)
            rh_calib_tap(&c, rh_take_song_ms(rh_clock_at(&clk.c, ns), 0.0F, 1.0F), NULL, NULL);   // (the tap's song ms, nothing taken off)
        }
        RhCalibResult r;
        rh_calib_result(&c, &r);
        // at speed s the heard clock moves s x D while the sound is on its way, so a calibration at 0.8x reads 0.8 D: the studio calibrates at 1x
        const f64 want = D * (f64)sp;
        char m[200];
        snprintf(m, sizeof m, "calib at %.1fx: 26 taps D = 37 ms (+-8) after each click is heard (output queue 45 ms on the heard clock): estimate %.1f (want %.1f)",
                 (double)sp, r.median, want);
        CHECK(r.n == 26 && fabs(r.median - want) < 3.0, m);
        if (sp != 1.0F) continue;
        // recorded with that latency (rh_take_feed: the take's own path), at 1x and at 0.8x (a new clock), the hits land on their clicks
        const f32 L = (f32)r.median;
        for (s32 ti = 0; ti < 2; ti++) {
            const f32 tsp = speeds[ti];
            CalOut rc;
            cal_start(&rc, ns0, tsp, Q);
            RhTake t = { 0 };
            t.speed = tsp, t.latency_ms = L, t.min_ms = 0.0;
            RhDetect d;
            const RhStickCfg cfg = rh_stick_default();
            rh_detect_init(&d, &cfg);
            RhLaneHit out[RH_LANES];
            PadFrame idle = { 0 }, a = { 0 };
            a.buttons = PAD_A;
            rh_take_feed(&t, &d, &rc.c, idle, ns0, out);
            cal_rng = 999u;
            f64 worst = 0.0;
            for (s32 k = 4; k < 30; k++) {
                const f64 click = first + beat * k, tap_wall = click / (f64)tsp + Q + D + cal_jit(1.0);
                const u64 ns = ns0 + (u64)llround(tap_wall * 1e6);
                cal_run(&rc, tap_wall);
                rh_take_feed(&t, &d, &rc.c, a, ns, out);
                cal_run(&rc, tap_wall + 80.0);
                rh_take_feed(&t, &d, &rc.c, idle, ns + 80000000ull, out);
            }
            for (s32 i = 0; i < t.n; i++) worst = fmax(worst, fabs(t.note[i].ms - (first + beat * (i + 4))));
            snprintf(m, sizeof m, "calib: a take at %.1fx recorded with the measured %.1f ms: its 26 hits on their clicks (worst %.2f ms; +-1 ms tap jitter x speed)",
                     (double)tsp, (double)L, worst);
            CHECK(t.n == 26 && worst < 4.0, m);
            rh_take_free(&t);
        }
    }
}

int main(void)
{
    char err[400];
    CHECK(rh_chart_parse(&C, kChart, err, sizeof err) == 0, "chart: parses");
    if (fails) printf("    %s\n", err);
    CHECK(C.nscene == 2 && C.nwhiff == 1 && C.nnote == 4 && C.end == 400 && !strcmp(C.music, "song.wav"), "chart: 2 scenes, 1 whiff, 4 notes, end, music");
    CHECK(C.note[0].t == 60 && C.note[1].t == 100 && C.note[0].lane == TTL_STICK && C.note[0].src == RH_NOTE_TABLE, "chart: notes sorted by time, lane (format 1's dir dropped)");
    CHECK(C.note[0].whiff == 0 && C.note[1].whiff == 0 && C.note[2].whiff == -1, "chart: whiff names resolved");
    CHECK(C.whiff[0].scene == 0 && C.whiff[0].fixed_at == 100 + 13 && C.whiff[0].timing == RH_WHIFF_MISS, "chart: the whiff's scene and fixed tick (the last note's window closing)");
    CHECK(C.scene[1].percent[1] == 50.0F && C.scene[1].x[0] == -30.0F && C.scene[1].x[1] == 22.0F && C.scene[0].x[0] == -22.0F, "chart: places and percents, defaults");
    CHECK(rh_scene_at(&C, 0) == 0 && rh_scene_at(&C, 199) == 0 && rh_scene_at(&C, 200) == 1 && rh_scene_end(&C, 1) == 400, "chart: scene at a tick, scene end");
    {
        const RhScript *s = &C.scene[0].pad[0];
        PadFrame a = rh_script_at(s, 9), b = rh_script_at(s, 10), d = rh_script_at(s, 12), e = rh_script_at(s, 40);
        CHECK(s->n == 3 && a.buttons == 0 && b.buttons == PAD_A && d.buttons == 0 && e.sx == 0 && e.sy == 127, "pad script: neutral before, A at 10, released at 12, stick up from 30");
    }
    {
        const RhRemap *r = &C.scene[0].remap;
        CHECK(rh_remap(r, 0) == 0 && rh_remap(r, 59) == 59 && rh_remap(r, 60) == 60 && rh_remap(r, 80) == 70 && rh_remap(r, 120) == 90 && rh_remap(r, 130) == 100,
              "remap: identity, then half speed, then slope 1 past the last point");
        RhRemap rw;
        rh_remap_parse(&rw, "0:0;10:10;20:0;30:0");
        CHECK(rh_remap(&rw, 15) == 5 && rh_remap(&rw, 20) == 0 && rh_remap(&rw, 25) == 0 && rh_remap(&rw, 40) == 10, "remap: a rewind, a pause");
        CHECK(rh_remap(NULL, 17) == 17, "remap: none is the identity");
    }
    // all hit: no whiff
    {
        rh_play_init(&P, &C);
        static const s32 pr[][2] = { { 60, TTL_STICK }, { 101, TTL_A }, { 150, TTL_B }, { 250, TTL_A } };
        RhFire f = run(&C, &P, 400, pr, 4);
        CHECK(f.ev < 0 && P.judge.counts[TTJ_EXCELLENT] == 4 && P.fired == 0 && rh_play_whiff(&P, &C, 120) < 0, "play: every note hit: no whiff");
    }
    // the stick note missed (no press): MISS on tick 73, the whiff cuts there, the scene's other notes die (100 A, 150 B), the next scene's live
    {
        rh_play_init(&P, &C);
        static const s32 pr[][2] = { { 101, TTL_A }, { 250, TTL_A } };
        RhFire f = run(&C, &P, 400, pr, 2);
        CHECK(f.ev == 0 && f.at == 73 && f.scene == 0, "play (miss timing): an unpressed note cuts to its whiff on its MISS tick (note + 13)");
        CHECK(P.dead == 2 && P.judge.notes[1].judgment == TTJ_MISS && P.judge.notes[2].judgment == TTJ_MISS && P.judge.notes[3].judgment == TTJ_EXCELLENT,
              "play: the broken scene's remaining notes are dead; the next scene's notes still score");
        CHECK(rh_play_whiff(&P, &C, 72) < 0 && rh_play_whiff(&P, &C, 73) == 0 && rh_play_whiff(&P, &C, 199) == 0 && rh_play_whiff(&P, &C, 200) < 0,
              "play: the whiff plays from its cut until the next scene starts");
    }
    // an early press 10 ticks before the stick note: a MISS on the press's tick, the cut right then
    {
        rh_play_init(&P, &C);
        static const s32 pr[][2] = { { 50, TTL_STICK } };
        RhFire f = run(&C, &P, 400, pr, 1);
        CHECK(f.ev == 0 && f.at == 50, "play (miss timing): an early press 8..12 ticks off cuts on the press's tick");
    }
    // a note outside any span missed: nothing fires
    {
        rh_play_init(&P, &C);
        static const s32 pr[][2] = { { 60, TTL_STICK }, { 101, TTL_A } };
        RhFire f = run(&C, &P, 199, pr, 2);
        CHECK(f.ev < 0 && P.judge.counts[TTJ_MISS] == 1, "play: a missed note in no span fires no whiff");
    }
    // fixed timing: the stick note missed, the A note still hit, the cut at the span's fixed tick (113)
    {
        C.whiff[0].timing = RH_WHIFF_FIXED;
        rh_play_init(&P, &C);
        static const s32 pr[][2] = { { 100, TTL_A } };
        RhFire f = run(&C, &P, 400, pr, 1);
        CHECK(f.ev == 0 && f.at == 113, "play (fixed timing): the cut waits for the span's fixed tick");
        CHECK(P.judge.notes[1].judgment == TTJ_EXCELLENT && P.judge.notes[2].judgment == TTJ_MISS && P.dead == 1, "play (fixed timing): notes before the cut still score; the rest die");
        C.whiff[0].timing = RH_WHIFF_MISS;
    }
    // format 1: a beat map, times in beats and ms, scene-relative notes and remaps, multi-line arrays, [match]
    {
        static RhChart F;
        static const char *k1 =
            "format = 1\n"
            "title = \"Demo\"\n"
            "end = \"16b\"\n"
            "[match]\n"
            "game = \"melee\"\n"
            "p1 = \"fox\"\n"
            "p2 = \"marth\"\n"
            "stage = \"fd\"\n"
            "p2_costume = 2\n"
            "[beats]\n"
            "bpm = 120\n"
            "offset_ms = 100   # beat 0 at 100 ms: tick 6\n"
            "[[scene]]\n"
            "name = \"a\"\n"
            "start = \"0b\"\n"
            "p1 = [\n"
            "  \"27:A\",   # jab\n"
            "  \"29:-\",\n"
            "]\n"
            "remap = [\"0:0\", \"3b:90\", \"5b:120\"]\n"
            "notes = [\n"
            "  \"1b A\", \"2b A\",\n"
            "  \"3b CSTICK R\",\n"
            "  \"1250ms SHIELD\",\n"
            "]\n"
            "[[scene]]\n"
            "name = \"b\"\n"
            "start = \"8b\"\n"
            "notes = [\"1.5b JUMP\"]\n";
        const int rc = rh_chart_parse(&F, k1, err, sizeof err);
        CHECK(rc == 0, "format 1: parses");
        if (rc) printf("    %s\n", err);
        CHECK(!strcmp(F.title, "Demo") && !strcmp(F.match.game, "melee") && !strcmp(F.match.fighter[0], "fox") && !strcmp(F.match.fighter[1], "marth") &&
                  !strcmp(F.match.stage, "fd") && F.match.costume[0] == -1 && F.match.costume[1] == 2, "format 1: title and [match]");
        CHECK(F.scene[0].start == 6 && F.scene[1].start == 6 + 240 && F.end == 6 + 480, "format 1: scene starts and the end in beats (beat 0 at 100 ms)");
        CHECK(F.scene[0].pad[0].n == 2 && rh_script_at(&F.scene[0].pad[0], 27).buttons == PAD_A, "format 1: a pad script as a multi-line array, comments in it");
        CHECK(F.scene[0].remap.n == 3 && F.scene[0].remap.song[1] == 90 && F.scene[0].remap.song[2] == 150 && F.scene[0].remap.scene[2] == 120,
              "format 1: remap song side in beats from the scene's start");
        CHECK(F.nnote == 5 && F.note[0].t == 36 && F.note[1].t == 66 && F.note[2].t == 81 && F.note[2].lane == TTL_R && F.note[3].t == 96 &&
                  F.note[3].lane == TTL_CSTICK && F.note[4].t == 246 + 45 && F.note[4].lane == TTL_X && F.note[0].src == RH_NOTE_SCENE,
              "format 1: scene notes from the scene's start (beats, ms), in time order; JUMP -> X, SHIELD -> R, the direction dropped");
        CHECK(fabs(F.note[2].ms - 1350.0) < 1e-6, "format 1: a note's exact ms (1250 ms from a scene at 100 ms)");
        CHECK(F.note[0].whiff == -1, "format 1: scene notes are in no whiff span");
    }
    // a tapped beat map: between taps, and the nearest interval carried on past either end
    {
        static RhChart F;
        const int rc = rh_chart_parse(&F, "[beats]\nms = [1000, 1500, 2100]\n[[scene]]\nstart = \"1b\"\nnotes = [\"0.5b A\", \"2b A\"]\n", err, sizeof err);
        CHECK(rc == 0, "tapped beats: parses");
        if (rc) printf("    %s\n", err);
        CHECK(F.nbeat == 3 && F.scene[0].start == 90 && F.note[0].t == 108 && F.note[1].t == 162, "tapped beats: a scene on beat 1, notes between and past the taps");
        CHECK(fabs(rh_beat_tick(&F, -1.0) - 30.0) < 1e-9 && fabs(rh_tick_beat(&F, 108.0) - 1.5) < 1e-9 && fabs(rh_tick_beat(&F, 30.0) + 1.0) < 1e-9,
              "tapped beats: before the first tap, and the inverse");
    }
    // writing the beat map back: the [beats] table replaced, the rest as written
    {
        static RhChart F, G;
        const char *src = "# my chart\nformat = 1\n\n[beats]\nbpm = 100   # old\n\n# the jab scene\n[[scene]]\nstart = \"1b\"\nnotes = [\"1b A\"]\n";
        CHECK(rh_chart_parse(&F, src, err, sizeof err) == 0, "beats text: the source parses");
        F.bpm = 0.0, F.nbeat = 4, F.per_bar = 3;
        F.beat_ms[0] = 0.0, F.beat_ms[1] = 500.0, F.beat_ms[2] = 1000.0, F.beat_ms[3] = 1500.0;
        char *t = rh_chart_beats_text(src, &F);
        const int rc = t ? rh_chart_parse(&G, t, err, sizeof err) : -1;
        CHECK(rc == 0 && G.nbeat == 4 && G.bpm == 0.0 && G.per_bar == 3 && G.scene[0].start == 30 && G.note[0].t == 60, "beats text: the new map parses back and moves the beat times");
        CHECK(t && strstr(t, "# my chart\nformat = 1\n\n[beats]\n") && strstr(t, "\n# the jab scene\n[[scene]]") && !strstr(t, "old"),
              "beats text: comments kept, the old table gone, the next table's comment stays with it");
        if (rc) printf("    %s\n%s\n", err, t ? t : "");
        free(t);
        const char *nob = "format = 1\n# a scene\n[[scene]]\nstart = 0\n";
        CHECK(rh_chart_parse(&F, nob, err, sizeof err) == 0, "beats text: a chart with no beat map parses");
        F.bpm = 120.0, F.beat_offset_ms = 250.0;
        t = rh_chart_beats_text(nob, &F);
        CHECK(t && rh_chart_parse(&G, t, err, sizeof err) == 0 && G.bpm == 120.0 && G.beat_offset_ms == 250.0 && strstr(t, "format = 1\n\n[beats]") &&
                  strstr(t, "\n# a scene\n[[scene]]"), "beats text: no [beats]: a new one before the first table (and its comment)");
        free(t);
    }
    // a scene's keys in the text: get, replace (a multi-line array), add; the pad script written back from frames
    {
        static RhChart F, G;
        const char *src = "format = 1\n[beats]\nbpm = 120\n\n# one\n[[scene]]\nname = \"one\"\nstart = 0\np1 = [\n  \"10:A\",   # jab\n  \"12:-\",\n]\nremap = [\"0.5b:20\"]\n\n"
                          "# two\n[[scene]]\nname = \"two\"\nstart = \"4b\"\n";
        char v[256];
        CHECK(rh_chart_scene_get(src, 0, "p1", v, sizeof v) && !strcmp(v, "10:A;12:-"), "scene keys: get a multi-line array (comments dropped)");
        CHECK(rh_chart_scene_get(src, 0, "remap", v, sizeof v) && !strcmp(v, "0.5b:20"), "scene keys: get the remap as written (beats kept)");
        CHECK(!rh_chart_scene_get(src, 1, "p1", v, sizeof v) && !rh_chart_scene_get(src, 2, "name", v, sizeof v), "scene keys: a missing key or scene");
        PadFrame fr[40];
        memset(fr, 0, sizeof fr);
        for (int t = 20; t < 23; t++) fr[t].buttons = PAD_A;
        for (int t = 30; t < 34; t++) fr[t].sx = 127, fr[t].cy = -60;
        char *pt = rh_script_toml(fr, 40, 4);
        CHECK(pt && !strcmp(pt, "[\n  \"20:A\", \"23:-\", \"30:-:127:0:0:-60\", \"34:-\",\n]"), "pad script: frames to entries (a change each)");
        char *t1 = pt ? rh_chart_scene_set(src, 0, "p1", pt) : NULL;
        char *t2 = t1 ? rh_chart_scene_set(t1, 1, "p2", "[\"5:B\"]") : NULL;
        const int rc = t2 ? rh_chart_parse(&F, t2, err, sizeof err) : -1;
        if (rc) printf("    %s\n%s\n", err, t2 ? t2 : "");
        CHECK(rc == 0 && F.scene[0].pad[0].n == 4 && rh_script_at(&F.scene[0].pad[0], 21).buttons == PAD_A && rh_script_at(&F.scene[0].pad[0], 31).cy == -60 &&
                  F.scene[1].pad[1].n == 1 && F.scene[0].remap.n == 1, "scene keys: replaced and added, the chart still parses with them");
        CHECK(t2 && strstr(t2, "# one\n[[scene]]") && strstr(t2, "# two\n[[scene]]") && strstr(t2, "name = \"two\"\nstart = \"4b\"\np2 = [\"5:B\"]") && !strstr(t2, "# jab"),
              "scene keys: the rest of the file as written, the new key after the scene's last");
        char *t3 = t2 ? rh_chart_scene_set(t2, 0, "remap", "[\"0.5b:24\"]") : NULL;
        CHECK(t3 && rh_chart_parse(&G, t3, err, sizeof err) == 0 && G.scene[0].remap.scene[0] == 24 && G.scene[0].pad[0].n == 4, "scene keys: a one-line key replaced");
        free(pt), free(t1), free(t2), free(t3);
    }
    // errors
    {
        static RhChart bad;
        CHECK(rh_chart_parse(&bad, "[[scene]]\nstart = 10\n[[scene]]\nstart = 5\n", err, sizeof err) != 0, "chart: scenes out of order are refused");
        CHECK(rh_chart_parse(&bad, "[[scene]]\nstart = 0\n[[note]]\nt = 5\nlane = \"A\"\nwhiff = \"nope\"\n", err, sizeof err) != 0, "chart: an unknown whiff name is refused");
        CHECK(rh_chart_parse(&bad, "[[scene]]\nstart = 0\nbogus = 1\n", err, sizeof err) != 0, "chart: an unknown key is refused");
        CHECK(rh_chart_parse(&bad, "[[scene]]\nstart = 0\n", err, sizeof err) == 0 && bad.end == 300, "chart: no end: the last scene's start + 300");
        CHECK(rh_chart_parse(&bad, "[[scene]]\nstart = \"4b\"\n", err, sizeof err) != 0 && strstr(err, "no beat map"), "chart: beats with no beat map are refused");
        CHECK(rh_chart_parse(&bad, "format = 5\n[[scene]]\nstart = 0\n", err, sizeof err) != 0, "chart: a later format is refused");
        CHECK(rh_chart_parse(&bad, "format = 2\nnotes = [\"100ms STICK R\"]\n", err, sizeof err) != 0 && strstr(err, "after the lane"),
              "format 2: a direction (or anything) after the lane is refused");
        CHECK(rh_chart_parse(&bad, "format = 2\nnotes = [\"100ms JUMPY\"]\n", err, sizeof err) != 0 && strstr(err, "unknown lane"), "format 2: an unknown lane is refused");
        CHECK(rh_chart_parse(&bad, "[beats]\nbpm = 120\n[[scene]]\nstart = 0\n[[scene]]\nstart = \"2b\"\nnotes = [\"-1b A\"]\n", err, sizeof err) != 0 &&
                  strstr(err, "outside the scene"), "chart: a scene's note outside the scene is refused");
        CHECK(rh_chart_parse(&bad, "[beats]\nms = [0, 500, 400]\n[[scene]]\nstart = 0\n", err, sizeof err) != 0, "chart: tapped beats out of order are refused");
        CHECK(rh_chart_parse(&bad, "[beats]\nbpm = 120\nms = [0, 500]\n[[scene]]\nstart = 0\n", err, sizeof err) != 0, "chart: bpm and ms both are refused");
        CHECK(rh_chart_parse(&bad, "end = 10\n[[scene]]\nstart = 20\n", err, sizeof err) != 0, "chart: an end before the last scene is refused");
    }
    test_format2();
    test_detector();
    test_takes();
    test_events();
    test_preview();
    test_leadin();
    test_combine();
    test_holds();
    test_stick_holds();
    test_calib();
    printf(fails ? "FAILED (%d)\n" : "PASSED\n", fails);
    return fails != 0;
}
