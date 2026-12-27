// app_timingtest — the timing-test mode's beat grid and tempo estimate (timingtest.h): synthetic tracks (a click track, a kick/hat pattern with noise) at
// several tempos and first-beat offsets must be estimated within a small error, and the grid's slot offsets must be what the mode shows.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "timingtest.h"

#define RATE 44100u

static s16 *click_track(f64 bpm, f64 first_s, f64 seconds, bool drums, u32 *frames)
{
    const u32 n = (u32)(seconds * RATE);
    f32 *mix = calloc(n, sizeof(f32));
    const f64 beat = 60.0 / bpm;
    u32 seed = 12345;
    for (f64 t = first_s; t < seconds - 0.2; t += beat) {
        const u32 i0 = (u32)(t * RATE);
        for (u32 k = 0; k < RATE / 10 && i0 + k < n; k++) {   // a decaying tone burst (the click or the kick)
            const f32 x = (f32)k / RATE;
            mix[i0 + k] += (f32)(sin(6.2831853 * (drums ? 70.0 : 1500.0) * x) * exp(-x * (drums ? 25.0 : 90.0)) * 0.8);
        }
        if (drums) {   // an off-beat hat (noise) and a quiet one on the beat
            for (s32 h = 0; h < 2; h++) {
                const u32 i1 = (u32)((t + h * beat * 0.5) * RATE);
                for (u32 k = 0; k < RATE / 40 && i1 + k < n; k++) {
                    seed = seed * 1664525u + 1013904223u;
                    mix[i1 + k] += ((f32)(seed >> 16) / 32768.0F - 1.0F) * expf(-(f32)k / RATE * 200.0F) * (h ? 0.35F : 0.15F);
                }
            }
        }
    }
    s16 *pcm = malloc(sizeof(s16) * n);
    for (u32 i = 0; i < n; i++) pcm[i] = (s16)(fmaxf(-1.0F, fminf(1.0F, mix[i])) * 30000.0F);
    free(mix);
    *frames = n;
    return pcm;
}

#define CHECK(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); fails++; } else printf("ok: %s\n", msg); } while (0)

int main(void)
{
    int fails = 0;
    static const struct { f64 bpm, first; bool drums; } cases[] = {
        { 120.0, 0.30, false }, { 100.0, 0.12, false }, { 150.0, 0.45, false }, { 174.0, 0.05, false }, { 128.0, 0.20, true }, { 90.0, 0.33, true }, { 140.0, 0.10, true },
    };
    for (size_t c = 0; c < sizeof cases / sizeof cases[0]; c++) {
        u32 frames;
        s16 *pcm = click_track(cases[c].bpm, cases[c].first, 40.0, cases[c].drums, &frames);
        f64 bpm = 0.0, first = 0.0;
        const bool ok = timingtest_estimate_beat(pcm, frames, 1, RATE, &bpm, &first);
        const f64 period_ms = 60000.0 / cases[c].bpm;
        f64 pe = fmod(first - cases[c].first * 1000.0, period_ms);   // the phase error, folded into +-half a period
        if (pe > period_ms / 2) pe -= period_ms;
        if (pe < -period_ms / 2) pe += period_ms;
        printf("  %s %g BPM first %.0f ms: estimated %.2f BPM, first beat %.0f ms (phase error %.0f ms)\n", cases[c].drums ? "drums" : "clicks", cases[c].bpm, cases[c].first * 1000.0, bpm, first, pe);
        char msg[160];
        snprintf(msg, sizeof msg, "%s at %g BPM: the tempo is within 0.5 BPM (or its half: the same grid with eighth notes)", cases[c].drums ? "drums" : "clicks", cases[c].bpm);
        CHECK(ok && (fabs(bpm - cases[c].bpm) < 0.5 || fabs(bpm - cases[c].bpm * 0.5) < 0.5), msg);   // (a very fast tempo may come out an octave down: --bpm sets it)
        snprintf(msg, sizeof msg, "%s at %g BPM: the first beat is within 25 ms", cases[c].drums ? "drums" : "clicks", cases[c].bpm);
        CHECK(ok && fabs(pe) < 25.0, msg);
        free(pcm);
    }
    // the grid's offsets, through a created mode with a known tempo (the music is a click track written to a temporary WAV)
    {
        u32 frames;
        s16 *pcm = click_track(120.0, 0.25, 8.0, false, &frames);
        FILE *f = fopen("tt_test_music.wav", "wb");
        const u32 bytes = frames * 2u, rate = RATE, br = RATE * 2u;
        const u16 fmt = 1, ch = 1, align = 2, bits = 16;
        const u32 fmtlen = 16, riff = 36 + bytes;
        fwrite("RIFF", 1, 4, f), fwrite(&riff, 4, 1, f), fwrite("WAVEfmt ", 1, 8, f), fwrite(&fmtlen, 4, 1, f), fwrite(&fmt, 2, 1, f), fwrite(&ch, 2, 1, f);
        fwrite(&rate, 4, 1, f), fwrite(&br, 4, 1, f), fwrite(&align, 2, 1, f), fwrite(&bits, 2, 1, f), fwrite("data", 1, 4, f), fwrite(&bytes, 4, 1, f), fwrite(pcm, 2, frames, f);
        fclose(f);
        free(pcm);
        TtConfig cfg;
        memset(&cfg, 0, sizeof cfg);
        cfg.music = "tt_test_music.wav", cfg.bpm = 120.0F, cfg.offset_ms = 250.0F, cfg.offset_given = true, cfg.speed = 0.5F, cfg.subdiv = 2;
        char err[200];
        TimingTest *tt = timingtest_create(&cfg, err, sizeof err);
        CHECK(tt != NULL, "a mode is created from a WAV with a given tempo");
        if (tt) {
            CHECK(fabs(timingtest_tpb(tt) - 30.0) < 1e-9, "120 BPM is 30 ticks a beat");
            CHECK(fabs(timingtest_first_beat_ms(tt) - 250.0) < 1e-6, "the first beat is where it was given");
            // 250 ms = 15 ticks; slots every 15 ticks (half beats): tick 15 is a slot, 17 is +2, 28 is -2 (to 30), 22.5 is the farthest
            CHECK(fabs(timingtest_slot_offset(tt, 15.0)) < 1e-9 && fabs(timingtest_slot_offset(tt, 17.0) - 2.0) < 1e-9 && fabs(timingtest_slot_offset(tt, 28.0) + 2.0) < 1e-9,
                  "slot offsets: on a slot 0, 2 ticks after +2, 2 before the next -2");
            CHECK(fabs(timingtest_slot_offset(tt, 60.0)) < 1e-9, "a later beat (tick 60 = 15 + 3 x 15) is on a slot too");
            timingtest_destroy(tt);
        }
        remove("tt_test_music.wav");
    }
    // a given tempo of 128 has a fractional tick count a beat
    {
        TtConfig cfg;
        memset(&cfg, 0, sizeof cfg);
        cfg.music = "tt_test_music2.wav";
        u32 frames;
        s16 *pcm = click_track(128.0, 0.0, 6.0, false, &frames);
        FILE *f = fopen("tt_test_music2.wav", "wb");
        const u32 bytes = frames * 2u, rate = RATE, br = RATE * 2u;
        const u16 fmt = 1, ch = 1, align = 2, bits = 16;
        const u32 fmtlen = 16, riff = 36 + bytes;
        fwrite("RIFF", 1, 4, f), fwrite(&riff, 4, 1, f), fwrite("WAVEfmt ", 1, 8, f), fwrite(&fmtlen, 4, 1, f), fwrite(&fmt, 2, 1, f), fwrite(&ch, 2, 1, f);
        fwrite(&rate, 4, 1, f), fwrite(&br, 4, 1, f), fwrite(&align, 2, 1, f), fwrite(&bits, 2, 1, f), fwrite("data", 1, 4, f), fwrite(&bytes, 4, 1, f), fwrite(pcm, 2, frames, f);
        fclose(f);
        free(pcm);
        cfg.bpm = 128.0F, cfg.speed = 0.5F, cfg.subdiv = 1;
        char err[200];
        TimingTest *tt = timingtest_create(&cfg, err, sizeof err);
        CHECK(tt && fabs(timingtest_tpb(tt) - 28.125) < 1e-9, "128 BPM is 28.125 ticks a beat");
        if (tt) {
            CHECK(fabs(timingtest_slot_offset(tt, 28.0) + 0.125) < 1e-9 && fabs(timingtest_slot_offset(tt, 56.0) - (56.0 - 56.25)) < 1e-9, "fractional beats: the slot of beat 2 is tick 56.25");
            timingtest_destroy(tt);
        }
        remove("tt_test_music2.wav");
    }
    // the play mode's chart: one note per action-input edge, by lane (A, B, JUMP for X or Y, SHIELD for L or R, Z, STICK, CSTICK); no D-pad, no releases
    {
        PadFrame rec[80];
        memset(rec, 0, sizeof rec);
        for (s32 t = 2; t < 5; t++) rec[t].buttons = PAD_A;                         // A held 2..4: one note at 2
        rec[10].buttons = PAD_X;                                                    // X at 10
        rec[12].buttons = PAD_Y;                                                    // Y at 12
        for (s32 t = 20; t < 30; t++) rec[t].sx = 127;                              // a flick right held 20..29: one note at 20
        rec[25].cy = -127;                                                          // C down at 25
        rec[40].buttons = PAD_L;                                                    // L at 40
        rec[41].r = 255;                                                            // R's trigger at 41
        rec[50].buttons = PAD_DUP;                                                  // a D-pad taunt: not a note
        rec[60].buttons = PAD_Z;                                                    // Z at 60
        rec[70].sx = 40;                                                            // a stick below the threshold: not a note
        TtNote notes[32];
        const s32 n = timingtest_chart(rec, 80, notes, 32);
        static const struct { s32 tick; u8 lane; const char *label; } want[] = {
            { 2, TTL_A, "A" }, { 10, TTL_X, "X" }, { 12, TTL_Y, "Y" }, { 20, TTL_STICK, "STICK R" }, { 25, TTL_CSTICK, "C D" }, { 40, TTL_L, "L" }, { 41, TTL_R, "R" }, { 60, TTL_Z, "Z" },
        };
        bool same = n == 8;
        for (s32 i = 0; same && i < n; i++) same = notes[i].tick == want[i].tick && notes[i].lane == want[i].lane && !strcmp(notes[i].label, want[i].label);
        CHECK(same, "chart: a scripted recording gives the expected notes (A, X, Y, a held flick once, C stick, L, R, Z; no D-pad, no releases, no weak stick)");
        if (!same) for (s32 i = 0; i < n; i++) printf("    note %d: tick %d lane %d %s\n", (int)i, (int)notes[i].tick, (int)notes[i].lane, notes[i].label);
    }
    // the visual lead: notes move by the lead, the ones leaving [0, len) are dropped
    {
        TtNote sh[4];
        memset(sh, 0, sizeof sh);
        sh[0].tick = 2, sh[1].tick = 10, sh[2].tick = 70, sh[3].tick = 76;
        TtNote a[4], b[4];
        memcpy(a, sh, sizeof sh), memcpy(b, sh, sizeof sh);
        const s32 na = timingtest_chart_shift(a, 4, 6, 80), nb = timingtest_chart_shift(b, 4, -6, 80);
        CHECK(na == 3 && a[0].tick == 8 && a[1].tick == 16 && a[2].tick == 76, "chart shift: a lead of +6 moves the notes 6 later and drops the one past the end");
        CHECK(nb == 3 && b[0].tick == 4 && b[1].tick == 64 && b[2].tick == 70, "chart shift: a lead of -6 moves the notes 6 earlier and drops the one before the start");
        CHECK(timingtest_chart_shift(sh, 4, 0, 80) == 4 && sh[0].tick == 2, "chart shift: a lead of 0 changes nothing");
    }
    // the judge: offsets against one note of lane A at tick 100
    {
        static const struct { f64 off; s32 want; bool matched; } cases[] = {
            { 0, TTJ_EXCELLENT, true }, { 2, TTJ_EXCELLENT, true }, { -2, TTJ_EXCELLENT, true }, { 3, TTJ_GREAT, true }, { -3, TTJ_GREAT, true }, { 4, TTJ_GREAT, true },
            { -4, TTJ_GREAT, true }, { 6, TTJ_GOOD, true }, { -6, TTJ_GOOD, true }, { 7, TTJ_GOOD, true }, { 8, TTJ_MISS, true }, { -8, TTJ_MISS, true }, { 12, TTJ_MISS, true },
            { 13, TTJ_MISS, false }, { -13, TTJ_MISS, false },
        };
        bool all = true;
        for (size_t c = 0; c < sizeof cases / sizeof cases[0]; c++) {
            TtNote nt;
            memset(&nt, 0, sizeof nt);
            nt.tick = 100, nt.lane = TTL_A;
            snprintf(nt.label, sizeof nt.label, "A");
            TtPress pr = { 100.0 + cases[c].off, TTL_A, 0 };
            static TtJudge j;
            timingtest_judge_run(&j, &nt, 1, &pr, 1);
            const bool ok = j.notes[0].judgment == cases[c].want && (cases[c].matched ? (j.extras == 0 && fabs(j.notes[0].off - (f32)cases[c].off) < 1e-4) : (j.extras == 1 && j.notes[0].off == 0.0F));
            if (!ok) printf("    offset %+g: note judged %d (want %d), extras %d\n", cases[c].off, (int)j.notes[0].judgment, (int)cases[c].want, (int)j.extras);
            all &= ok;
        }
        CHECK(all, "judge: offsets 0, +-2 EXCELLENT, +-3 and +-4 GREAT, +-6 and 7 GOOD, +-8 and 12 MISS (matched, offset kept), +-13 an EXTRA with the note MISSed");
        static TtJudge j;
        TtNote nt[2];
        memset(nt, 0, sizeof nt);
        nt[0].tick = 100, nt[0].lane = TTL_A, nt[1].tick = 130, nt[1].lane = TTL_B;
        timingtest_judge_run(&j, nt, 2, NULL, 0);
        CHECK(j.counts[TTJ_MISS] == 2 && j.combo == 0 && j.finished && timingtest_grade(&j) == 'D', "judge: no inputs at all: every note a MISS, grade D");
        TtPress two[2] = { { 100.0, TTL_A, 0 }, { 101.0, TTL_A, 0 } };
        timingtest_judge_run(&j, nt, 1, two, 2);
        CHECK(j.counts[TTJ_EXCELLENT] == 1 && j.extras == 1 && j.counts[TTJ_MISS] == 0, "judge: two presses for one note: the first judges it, the second is an EXTRA");
        TtPress wrong[1] = { { 100.0, TTL_B, 0 } };
        timingtest_judge_run(&j, nt, 1, wrong, 1);
        CHECK(j.extras == 1 && j.counts[TTJ_MISS] == 1 && j.counts[TTJ_EXCELLENT] == 0, "judge: a press in the wrong lane matches nothing (an EXTRA) and the note is a MISS");
        {   // stick directions: a note wants its direction, a near-diagonal press counts for both of its neighbours
            TtNote sn[1];
            memset(sn, 0, sizeof sn);
            sn[0].tick = 100, sn[0].lane = TTL_STICK, sn[0].dirs = TT_DIR_R;
            TtPress sp[1] = { { 100.0, TTL_STICK, TT_DIR_L } };
            timingtest_judge_run(&j, sn, 1, sp, 1);
            CHECK(j.extras == 1 && j.counts[TTJ_MISS] == 1, "judge: a stick press in the opposite direction is an EXTRA and the note a MISS");
            sp[0].dirs = TT_DIR_U | TT_DIR_R;
            timingtest_judge_run(&j, sn, 1, sp, 1);
            CHECK(j.counts[TTJ_EXCELLENT] == 1 && j.extras == 0, "judge: a stick press leaning diagonally matches either neighbouring direction");
            PadFrame z, up, diag;
            memset(&z, 0, sizeof z), up = z, diag = z;
            up.sy = 100, up.sx = 10, diag.sx = 70, diag.sy = 50;
            TtEdge e[16];
            CHECK(timingtest_edges(z, up, e) == 1 && e[0].dirs == TT_DIR_U, "edges: a stick up with a little x is just UP");
            CHECK(timingtest_edges(z, diag, e) == 1 && e[0].dirs == TT_DIR_R, "edges: four-way: a stick right-and-up is just RIGHT (no diagonals)");
            PadFrame cdiag = z;
            cdiag.cx = 70, cdiag.cy = -50;
            CHECK(timingtest_edges(z, cdiag, e) == 1 && e[0].lane == TTL_CSTICK && e[0].dirs == TT_DIR_R, "edges: four-way: the C-stick too");
        }
        {   // one trigger press: the analog crossing 80 and the click are one note; a wobble that re-crosses soon after is merged, a later press is a new note
            TtEdge e[16];
            PadFrame f[40], z;
            memset(&z, 0, sizeof z);
            for (s32 i = 0; i < 40; i++) f[i] = z;
            for (s32 i = 5; i < 40; i++) f[i].r = 120;                    // soft: past 80 at tick 5
            for (s32 i = 9; i < 40; i++) f[i].r = 255, f[i].buttons = PAD_R;   // hard: the click at tick 9
            TtNote nn[8];
            CHECK(timingtest_chart(f, 40, nn, 8) == 1, "chart: a soft then a hard R press is one note");
            CHECK(timingtest_edges(f[8], f[9], e) == 0, "edges: the click after the analog crossing is not a new press");
            for (s32 i = 0; i < 40; i++) f[i] = z;
            for (s32 i = 5; i < 7; i++) f[i].r = 120;
            for (s32 i = 10; i < 12; i++) f[i].r = 120;                   // a wobble: back under 80 and over again 5 ticks later
            for (s32 i = 25; i < 28; i++) f[i].r = 120;                   // a real second press
            CHECK(timingtest_chart(f, 40, nn, 8) == 2, "chart: R presses 5 ticks apart merge, 20 ticks apart are two notes");
        }
        TtPress extra[1] = { { 500.0, TTL_A, 0 } };
        timingtest_judge_run(&j, nt, 0, extra, 1);
        CHECK(j.extras == 1 && j.score == 0.0 && j.n == 0, "judge: a press with no notes is an EXTRA and costs nothing");
        // a run of four EXCELLENT: the combo multiplier 1, 1.05, 1.1, 1.15
        TtNote four[4];
        TtPress p4[4];
        memset(four, 0, sizeof four);
        for (s32 i = 0; i < 4; i++) four[i].tick = 20 + i * 15, four[i].lane = TTL_A, p4[i] = (TtPress){ 20.0 + i * 15 + (i & 1 ? 1.0 : -1.0), TTL_A, 0 };
        timingtest_judge_run(&j, four, 4, p4, 4);
        CHECK(j.counts[TTJ_EXCELLENT] == 4 && j.max_combo == 4 && fabs(j.score - 4300.0) < 1e-6 && timingtest_accuracy(&j) == 100.0 && timingtest_grade(&j) == 'S',
              "judge: four EXCELLENT in a row: combo 4, score 4300 (the multiplier), accuracy 100, grade S");
        // a miss breaks the combo: E, miss (late 9), E
        TtNote m3[3];
        TtPress p3[3];
        memset(m3, 0, sizeof m3);
        for (s32 i = 0; i < 3; i++) m3[i].tick = 20 + i * 30, m3[i].lane = TTL_A;
        p3[0] = (TtPress){ 20.0, TTL_A, 0 }, p3[1] = (TtPress){ 59.0, TTL_A, 0 }, p3[2] = (TtPress){ 80.0, TTL_A, 0 };
        timingtest_judge_run(&j, m3, 3, p3, 3);
        CHECK(j.counts[TTJ_EXCELLENT] == 2 && j.counts[TTJ_MISS] == 1 && j.max_combo == 1 && fabs(j.score - 2000.0) < 1e-6, "judge: a MISS breaks the combo (max combo 1, the multiplier restarts)");
    }
    printf(fails ? "FAILED (%d)\n" : "PASSED\n", fails);
    return fails != 0;
}
