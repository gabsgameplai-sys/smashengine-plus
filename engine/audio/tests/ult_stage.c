// audio_ult_stage — Ultimate's stage sounds (ult_audio_stage.h): Final Destination's schedule against the game's own sound requests
// over a whole match, then the schedule played through the adapter's stage hook into the mixer, offline, written to
// /tmp/smashengine/audio2/ult_stage.wav for listening (the song muted).
//
//   audio_ult_stage [--arc data.arc]      (SKIPs, and passes, without the game's files)
//
// The expected events are the game's (PB-FD-SND: run_probe.py --headless --soundlog over a 9400-tick match, the stage sound hooks of
// probes/switch/plugin/src/soundlog.rs; research/ultimate/stage_exe.md section 10): the tick is the stage's frame count (the
// probe's trace tick + 2), which is the engine's match tick (claim ult.stage.exe-world-start). Checks:
//   1. every key-on and key-off the game made up to the match's end (tick 9216) is in the schedule at the same tick, and nothing else;
//   2. the thunder's positions (the bone locatorSE_thunderA of the dark world's set at the strike's clip frame) and the cubes'
//      first positions are the game's within 1 unit;
//   3. played through the stage hook, each sound is heard at its tick, a loop stops at its key-off, a tick going back resynchronises
//      the loops without replaying one-shots; the mixer's safety stage never trips.
#include "sm_imagepath.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_wav.h"
#include "sm_cache.h"
#include "ult_audio.h"
#include "ult_audio_stage.h"
#include "ult_fighter.h"
#include "ult_game.h"
#include "ult_hash.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

#define FRAME (AU_RATE / 60)
#define END_TICK 9216   // the game's match end (every stage sound stopped by the stage's teardown)

typedef struct Want { s32 t; const char *label; char what; } Want;   // what: 'n' key on, 'f' key off
static const Want kGame[] = {
    { 23, "thunder", 'n' }, { 159, "thunder", 'n' }, { 293, "thunder", 'n' }, { 429, "thunder", 'n' }, { 544, "thunder", 'n' },
    { 778, "thunder", 'n' }, { 893, "thunder", 'n' }, { 1023, "thunder", 'n' }, { 1159, "thunder", 'n' }, { 1293, "thunder", 'n' },
    { 1429, "thunder", 'n' }, { 1544, "thunder", 'n' }, { 1778, "thunder", 'n' }, { 1780, "transition_into_middle", 'n' },
    { 2581, "cube_big_loop", 'n' }, { 2680, "cube_snake_loop", 'n' }, { 2710, "amb02_loop", 'f' }, { 2710, "amb03_loop", 'n' },
    { 2780, "cube_snake_loop", 'n' }, { 2880, "cube_big_loop", 'n' }, { 2910, "cube_deformation_loop", 'n' }, { 2980, "cube_snake_loop", 'n' },
    { 4380, "cube_big_loop", 'f' }, { 4480, "cube_snake_loop", 'f' }, { 4580, "cube_snake_loop", 'f' }, { 4580, "cube_deformation_loop", 'f' },
    { 4680, "cube_big_loop", 'f' }, { 4710, "transition_into_light", 'n' }, { 4780, "cube_snake_loop", 'f' }, { 5520, "amb03_loop", 'f' },
    { 5520, "amb01_loop", 'n' }, { 7410, "transition_into_dark", 'n' }, { 8410, "amb01_loop", 'f' }, { 8410, "amb02_loop", 'n' },
    { 8418, "thunder", 'n' }, { 8533, "thunder", 'n' }, { 8663, "thunder", 'n' }, { 8799, "thunder", 'n' }, { 8933, "thunder", 'n' },
    { 9069, "thunder", 'n' }, { 9184, "thunder", 'n' },
};
// the game's emitter positions (the stage's world controller's, main+0x3736340 called from main+0x2839000 / 0x28390A8)
static const struct { s32 t; f32 p[3]; } kPos[] = {
    { 23, { -11266.801F, -9667.03F, -27004.0F } }, { 159, { -13461.0F, -9764.751F, -25895.8F } }, { 293, { -16337.699F, 2678.5107F, -30298.5F } },
    { 429, { 10076.3F, -6737.9106F, -29756.1F } }, { 544, { -10253.899F, -9552.841F, -28132.5F } }, { 778, { -7424.1597F, 1541.2194F, -34138.3F } },
    { 2581, { 425.47403F, 233.93304F, -2396.7F } }, { 2680, { -1305.94F, -280.84195F, -2726.93F } }, { 2880, { -1550.92F, 465.727F, -3757.1F } },
};

static u64 lab(const char *tone)
{
    char b[96];
    snprintf(b, sizeof b, "se_stage_end_%s", tone);
    return ult_hash40(b);
}

static bool exists(const char *p)
{
    FILE *f = fopen(p, "rb");
    if (f) fclose(f);
    return f != NULL;
}

// The schedule's key-ons ('n') and key-offs ('f') in [0, END_TICK], as the stage hook plays them (a sound's copies every period; the first
// cycle's before tick 0 not played; a loop that started before the match keys on at 0, which the game did at the stage's start).
static u32 events(const UltStageSnd *s, Want *out, u64 *labels, u32 cap)
{
    u32 n = 0;
    for (u32 i = 0; i < s->n; i++) {
        const UltStageSound *e = &s->s[i];
        for (s32 k = 0; k < 3; k++) {
            if ((e->cycles == 1 && k != 0) || (e->cycles == 2 && k == 0)) continue;
            const s32 on = ult_stage_snd_at(s, e->on, k), off = on + (e->off - e->on);
            if (on > 0 && on <= END_TICK && n < cap) labels[n] = e->label, out[n++] = (Want){ on, NULL, 'n' };
            if (e->kind == ULT_SSND_LOOP && off > 0 && off <= END_TICK && n < cap) labels[n] = e->label, out[n++] = (Want){ off, NULL, 'f' };
        }
    }
    return n;
}

static u32 playing(const AuMixer *m)
{
    u32 n = 0;
    for (u32 i = 0; i < AU_MAX_VOICES; i++) n += m->v[i].active && !m->v[i].releasing;
    return n;
}

static f32 rms(const f32 *buf, u32 from, u32 to)
{
    f64 e = 0;
    for (u32 i = from; i < to; i++) e += (f64)buf[2 * i] * buf[2 * i] + (f64)buf[2 * i + 1] * buf[2 * i + 1];
    return to > from ? (f32)sqrt(e / (2.0 * (to - from))) : 0.0F;
}

int main(int argc, char **argv)
{
    const char *arc = getenv("ULT_ARC");
    if (!arc) arc = SM_IMAGE_ULT();
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--arc") && i + 1 < argc) arc = argv[++i];
    char err[256];
    if (ult_open(exists(arc) ? arc : NULL, NULL, NULL, err, sizeof err)) {
        printf("SKIP: Ultimate isn't available (%s)\n", err);
        return 0;
    }
    static UltStageSnd ss;
    if (!ult_stage_snd_load("fd", &ss)) {
        printf("SKIP: no Final Destination stage data\n");
        return 0;
    }
    printf("  schedule: %u sounds, period %u from %d\n", ss.n, ss.period, ss.cycle0);
    CHECK(ss.period == 8640, "the world cycle's period: %u", ss.period);

    // 1. the game's key-ons and key-offs
    static Want ours[512];
    static u64 olab[512];
    static bool used[512];
    const u32 no = events(&ss, ours, olab, 512);
    const u32 ng = (u32)(sizeof kGame / sizeof kGame[0]);
    u32 matched = 0;
    for (u32 g = 0; g < ng; g++) {
        bool hit = false;
        for (u32 i = 0; i < no && !hit; i++)
            if (!used[i] && ours[i].t == kGame[g].t && ours[i].what == kGame[g].what && olab[i] == lab(kGame[g].label)) used[i] = hit = true;
        CHECK(hit, "the game's %s of %s at %d is in the schedule", kGame[g].what == 'n' ? "key-on" : "key-off", kGame[g].label, kGame[g].t);
        matched += hit;
    }
    for (u32 i = 0; i < no; i++) CHECK(used[i], "the schedule's %c of 0x%010llx at %d isn't the game's", ours[i].what, (unsigned long long)olab[i], ours[i].t);
    printf("  game events matched: %u of %u (schedule: %u)\n", matched, ng, no);

    // 2. positions
    for (u32 q = 0; q < sizeof kPos / sizeof kPos[0]; q++) {
        bool hit = false;
        for (u32 i = 0; i < ss.n && !hit; i++) {
            const UltStageSound *e = &ss.s[i];
            if (!e->pos3d || e->on != kPos[q].t) continue;
            f32 p[3];
            CHECK(ult_stage_snd_pos(&ss, e, e->on, p), "a position");
            const f32 d = fabsf(p[0] - kPos[q].p[0]) + fabsf(p[1] - kPos[q].p[1]) + fabsf(p[2] - kPos[q].p[2]);
            CHECK(d < 1.0F, "tick %d: (%.1f %.1f %.1f), the game's (%.1f %.1f %.1f)", kPos[q].t, p[0], p[1], p[2], kPos[q].p[0], kPos[q].p[1], kPos[q].p[2]);
            hit = true;
        }
        CHECK(hit, "a positional sound at %d", kPos[q].t);
    }

    // Battlefield: one ambience loop from the stage's start (the game's play at the probe's tick 2 of a 600-tick match, nothing after)
    static UltStageSnd bf;
    if (ult_stage_snd_load("battlefield", &bf))
        CHECK(bf.n == 1 && bf.s[0].kind == ULT_SSND_LOOP && bf.s[0].on < 0 && bf.s[0].off > 100000 &&
                  bf.s[0].label == ult_hash40("se_stage_battlefield_amb01_loop"), "Battlefield's ambience: %u sounds", bf.n);
    // Dream Land (N64): the same, its amb1 loop (the game's play at the probe's tick 2; the breaths with Whispy's random blows are not scheduled)
    static UltStageSnd dl;
    if (ult_stage_snd_load("dreamland", &dl))
        CHECK(dl.n == 1 && dl.s[0].kind == ULT_SSND_LOOP && dl.s[0].on < 0 && dl.s[0].off > 100000 &&
                  dl.s[0].label == ult_hash40("se_stage_kirby_pupupu64_amb1_loop"), "Dream Land's ambience: %u sounds", dl.n);

    // Lylat Cruise, Yoshi's Island, Boxing Ring (PB-U-STGBX): the ambience loop their banks name, from the start (the bank's tone names; the game's own
    // play of them was not logged: claim ult.stage.bx-sounds)
    static const struct { const char *stage, *label; } kBx[] = { { "lylat", "se_stage_fox_lylatcruise_amb1_loop" }, { "yoshis_island", "se_stage_yoshi_island_amb1_loop" },
                                                                 { "boxing", "se_stage_punchoutsb_amb1_loop" } };
    static UltStageSnd bx[3];
    for (u32 i = 0; i < 3; i++)
        if (ult_stage_snd_load(kBx[i].stage, &bx[i]))
            CHECK(bx[i].n == 1 && bx[i].s[0].kind == ULT_SSND_LOOP && bx[i].s[0].on < 0 && bx[i].s[0].label == ult_hash40(kBx[i].label), "%s's ambience: %u sounds", kBx[i].stage, bx[i].n);

    // 3. played: the whole match through the stage hook, the song muted
    static AuMixer mix;
    au_mix_init(&mix);
    AuSetup st = { true, 0, "fd", 1, { 0, -1, -1, -1, -1, -1, -1, -1 }, { 0 }, NULL, NULL, NULL };
    UltAudio *ua = ult_audio_create(&mix, &st);
    if (!ua) {
        printf("SKIP: no Ultimate sound data\n");
        return s_fail ? 1 : 0;
    }
    mix.music_mute = true;
    AuGame g = ult_audio_game(ua);
    CHECK(g.stage != NULL, "the adapter has a stage hook");
    const AuView view = { 0.0F, 20.0F, 100.0F, 56.25F, tanf(15.0F * 3.14159265F / 180.0F), true };
    const u32 frames = (u32)(END_TICK + 150) * FRAME;
    f32 *out = calloc((size_t)frames * 2, sizeof(f32));
    if (!out) return 1;
    for (s32 t = 0; t < END_TICK + 150; t++) {
        g.stage(g.self, t < END_TICK ? t : END_TICK, &view);
        au_mix_render(&mix, out + 2 * (size_t)t * FRAME, FRAME);
    }
    sm_cache_mkdirs("/tmp/smashengine/audio2");
    CHECK(au_wav_write_f32("/tmp/smashengine/audio2/ult_stage.wav", out, frames, 2, AU_RATE), "wav written");
    f32 amb = rms(out, FRAME * 70, FRAME * 150);
    printf("  ambience (dark): rms %.4f\n", amb);
    CHECK(amb > 0.002F, "the dark world's ambience is heard from the start: %.4f", amb);
    for (u32 q = 0; q < 6; q++) {   // the first thunders over the ambience
        const u32 t0 = (u32)kPos[q].t * FRAME;
        const f32 before = rms(out, t0 - FRAME * 4, t0), after = rms(out, t0 + FRAME, t0 + 9 * FRAME);
        printf("  thunder %4d: rms %.4f -> %.4f\n", kPos[q].t, before, after);
        CHECK(after > before * 1.2F, "the thunder at %d is heard", kPos[q].t);
    }
    CHECK(mix.trips == 0 && mix.faults == 0, "safety: %u trips, %u faults", mix.trips, mix.faults);
    // a tick that goes back (a new match at tick 0, a far rollback): the loops resynchronise, no one-shot replays
    static f32 scratch[FRAME * 2 * 8];
    g.stage(g.self, 3000, &view);   // (the median world: its ambience and six cube loops)
    au_mix_render(&mix, scratch, FRAME * 8);
    const u32 at3000 = playing(&mix);
    g.stage(g.self, 100, &view);    // (back in the dark world: its ambience alone)
    au_mix_render(&mix, scratch, FRAME * 8);
    const u32 at100 = playing(&mix);
    printf("  resync: %u voices at 3000, %u back at 100\n", at3000, at100);
    CHECK(at3000 == 7 && at100 == 1, "the loops the tick is inside: %u at 3000 (7), %u at 100 (1)", at3000, at100);
    g.stage(g.self, -1, NULL);      // (the match's end: every stage sound stops)
    au_mix_render(&mix, scratch, FRAME * 8);
    CHECK(playing(&mix) == 0, "the match's end stops the stage's sounds: %u playing", playing(&mix));
    free(out);
    ult_audio_destroy(ua);
    printf(s_fail ? "audio_ult_stage: %d FAILED\n" : "audio_ult_stage: ok\n", s_fail);
    return s_fail ? 1 : 0;
}
