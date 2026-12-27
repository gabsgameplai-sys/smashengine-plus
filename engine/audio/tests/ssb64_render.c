// audio_ssb64_render — SSB64's sound through the shared mixer, offline (no speakers): SSB64_EV_*
// events -> the adapter's FGM player (ssb64_audio.c) -> the mixer, written to
// /tmp/smashengine/audio2/ssb64_render.wav for listening.
//
//   audio_ssb64_render [--rom smash_64.z64]      (SKIPs, and passes, without the ROM; $SSB64_ROM)
//
// Checks:
//   1. a little match's worth of sounds (a footstep, a jump voice, a swing and its hit sound panned
//      by the attacker's x, the shield, a KO) each make sound, the scripts end on their own and the
//      mix is silent after them;
//   2. a cancelled play (a misprediction) is silent within 2.5 ms, and its player is gone;
//   3. a predicted stop ducks the handle's sound (silent, still running); its cancel brings it
//      back; a final stop releases it (silent, the player gone);
//   4. the 24-player cap: 30 plays at once start 24, refuse 6 (no stealing);
//   5. an exclusion group (op 0xDE): a second crowd chant while one plays stops itself;
//   6. the mixer's safety counters: no faults, no trips.
#include "sm_imagepath.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_wav.h"
#include "sm_cache.h"
#include "ssb64_audio.h"
#include "ssb64_rom.h"
#include "ssb64_sound.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

#define FRAME (AU_RATE / 60)
#define SECONDS 6
static f32 s_out[AU_RATE * SECONDS * 2];

static FxInst play(u64 tick, s32 entity, u32 seq, u32 id, u32 slot, u32 flags, u32 balance)
{
    FxInst fi;
    memset(&fi, 0, sizeof fi);
    fi.alive = fi.confirmed = 1;
    fi.tick = tick;
    fi.ev = (SimEvent){ (u32)tick, entity, seq, SM_GAME_SSB64, SSB64_EV_SFX, 4, { id, slot, flags, balance } };
    return fi;
}

static FxInst stop(u64 tick, s32 entity, u32 seq, u32 mask)
{
    FxInst fi;
    memset(&fi, 0, sizeof fi);
    fi.alive = fi.confirmed = 1;
    fi.tick = tick;
    fi.ev = (SimEvent){ (u32)tick, entity, seq, SM_GAME_SSB64, SSB64_EV_SFX_STOP, 1, { mask } };
    return fi;
}

static f32 rms(const f32 *buf, u32 from, u32 to)
{
    f64 e = 0;
    for (u32 i = from; i < to; i++) e += (f64)buf[2 * i] * buf[2 * i] + (f64)buf[2 * i + 1] * buf[2 * i + 1];
    return to > from ? (f32)sqrt(e / (2.0 * (to - from))) : 0.0F;
}

// The left and right energy over a span (the pan's direction).
static void lr(const f32 *buf, u32 from, u32 to, f64 *l, f64 *r)
{
    *l = *r = 0.0;
    for (u32 i = from; i < to; i++) *l += (f64)buf[2 * i] * buf[2 * i], *r += (f64)buf[2 * i + 1] * buf[2 * i + 1];
}

int main(int argc, char **argv)
{
    const char *rom = getenv("SSB64_ROM");
    if (!rom) rom = SM_IMAGE_SSB64();
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--rom") && i + 1 < argc) rom = argv[++i];
    char err[256];
    if (ssb64_rom_open(rom, err, sizeof err)) {
        printf("SKIP: no SSB64 ROM (%s)\n", err);
        return 0;
    }
    static AuMixer mix;
    au_mix_init(&mix);
    AuSetup st;
    memset(&st, 0, sizeof st);
    st.stage = -1;
    Ssb64Audio *a = ssb64_audio_create(&mix, &st);
    CHECK(a != NULL, "ssb64_audio_create");
    if (!a) return 1;
    AuGame g = ssb64_audio_game(a);
    CHECK(g.want && g.want(g.self, &(SimEvent){ 0, 0, 0, SM_GAME_SSB64, SSB64_EV_SFX, 0, { 0 } }), "wants its plays");
    CHECK(!g.want(g.self, &(SimEvent){ 0, 0, 0, SM_GAME_MELEE, SSB64_EV_SFX, 0, { 0 } }), "not another game's");

    // 1. a little match, 60 ticks a second: Mario (entity 0) at the left, Fox (1)
    struct { u64 tick; FxInst fi; const char *what; } script[] = {
        { 20, play(20, 0, 0, 110, SSB64_SLOT_NONE, 0, SSB64_BALANCE_NONE), "footstep (110)" },
        { 50, play(50, 0, 0, 435, SSB64_SLOT_VOICE, SSB64_SFX_F_VOICE, SSB64_BALANCE_NONE), "jump voice (435)" },
        { 90, play(90, 0, 0, 41, SSB64_SLOT_SWING, 0, SSB64_BALANCE_NONE), "swing (41)" },
        { 96, play(96, 0, 2, 37, SSB64_SLOT_NONE, SSB64_SFX_F_HIT, 64 + 60), "hit sound (37), balance 124" },
        { 180, play(180, 1, 0, 13, SSB64_SLOT_NONE, 0, SSB64_BALANCE_NONE), "shield on (13)" },
        { 200, play(200, 1, 0, 154, SSB64_SLOT_NONE, 0, SSB64_BALANCE_NONE), "KO blast (154)" },
    };
    FxInst swing_stop = stop(96, 0, 1, 1u << SSB64_SLOT_SWING);   // the hit cuts the swing
    u32 at = 0, next = 0, nscript = (u32)(sizeof script / sizeof *script);
    for (u64 tick = 0; tick < 60 * SECONDS; tick++) {
        while (next < nscript && script[next].tick == tick) {
            if (tick == 96) {
                g.spawn(g.self, &swing_stop);
                g.final(g.self, &swing_stop);
            }
            g.spawn(g.self, &script[next].fi);
            g.final(g.self, &script[next].fi);
            next++;
        }
        au_mix_render(&mix, s_out + 2 * at, FRAME);
        at += FRAME;
    }
    sm_cache_mkdirs("/tmp/smashengine/audio2");
    CHECK(au_wav_write_f32("/tmp/smashengine/audio2/ssb64_render.wav", s_out, at, 2, AU_RATE), "wav written");
    for (u32 i = 0; i < nscript; i++) {
        u32 t0 = (u32)script[i].tick * FRAME;
        f32 before = rms(s_out, t0 > FRAME ? t0 - FRAME : 0, t0), after = rms(s_out, t0, t0 + 6 * FRAME);
        printf("  %-30s tick %3llu: rms %.4f -> %.4f\n", script[i].what, (unsigned long long)script[i].tick, before, after);
        CHECK(after > 0.003F && after > 2.0F * before, "%s sounds", script[i].what);
    }
    {   // the hit sound's balance 124: the synth's pan 124 of 127 (the right)
        f64 l, r;
        lr(s_out, 96 * FRAME + FRAME / 2, 99 * FRAME, &l, &r);
        printf("  hit sound: left %.3g, right %.3g\n", l, r);
        CHECK(r > 4.0 * l, "the balance pans it right");
    }
    f32 tail = rms(s_out, AU_RATE * (SECONDS - 1), AU_RATE * SECONDS);
    CHECK(tail < 1e-5F && ssb64_audio_players(a) == 0 && ssb64_audio_voices(a) == 0, "silent at the end: rms %.6f, %d players, %d voices",
          tail, ssb64_audio_players(a), ssb64_audio_voices(a));

    static f32 buf[AU_RATE * 2];
    {   // 2. a mispredicted play, cancelled 30 ms in: silent 2.5 ms later
        FxInst fi = play(1000, 0, 0, 154, SSB64_SLOT_NONE, 0, SSB64_BALANCE_NONE);
        g.spawn(g.self, &fi);
        au_mix_render(&mix, buf, AU_RATE * 3 / 100);
        f32 playing = rms(buf, AU_RATE / 100, AU_RATE * 3 / 100);
        g.cancel(g.self, &fi);
        au_mix_render(&mix, buf, AU_RATE / 50);
        f32 after = rms(buf, AU_RATE / 400, AU_RATE / 50);
        CHECK(playing > 0.01F && after < 1e-6F, "cancel: %.4f then %.6f", playing, after);
        CHECK(ssb64_audio_players(a) == 0, "no player left: %d", ssb64_audio_players(a));
    }
    {   // 3. a long sound on the loop handle: a predicted stop ducks it, its cancel brings it back,
        //    a final stop releases it
        FxInst p = play(2000, 1, 0, 154, SSB64_SLOT_LOOP, 0, SSB64_BALANCE_NONE);
        g.spawn(g.self, &p);
        au_mix_render(&mix, buf, AU_RATE / 10);
        f32 on = rms(buf, AU_RATE / 20, AU_RATE / 10);
        FxInst s1 = stop(2006, 1, 0, 1u << SSB64_SLOT_LOOP);
        g.spawn(g.self, &s1);
        au_mix_render(&mix, buf, AU_RATE / 20);
        f32 ducked = rms(buf, AU_RATE / 200, AU_RATE / 20);
        s32 held = ssb64_audio_players(a);
        g.cancel(g.self, &s1);
        au_mix_render(&mix, buf, AU_RATE / 20);
        f32 back = rms(buf, AU_RATE / 200, AU_RATE / 20);
        FxInst s2 = stop(2012, 1, 0, 1u << SSB64_SLOT_LOOP);
        g.spawn(g.self, &s2);
        g.final(g.self, &s2);
        au_mix_render(&mix, buf, AU_RATE / 10);
        f32 released = rms(buf, AU_RATE / 50, AU_RATE / 10);
        printf("  handle: on %.4f, ducked %.6f (%d player held), back %.4f, released %.6f\n", on, ducked, held, back, released);
        CHECK(on > 0.01F, "on: %.4f", on);
        CHECK(ducked < 1e-5F && held >= 1, "ducked: %.6f, players %d", ducked, held);
        CHECK(back > 0.3F * on, "back after the stop's cancel: %.4f (was %.4f)", back, on);
        CHECK(released < 1e-5F && ssb64_audio_players(a) == 0, "released by the final stop: %.6f, players %d", released,
              ssb64_audio_players(a));
    }
    {   // 4. 30 plays at once: 24 players, 6 refused
        u32 before = ssb64_audio_refused(a);
        FxInst fi[30];
        for (u32 k = 0; k < 30; k++) {
            fi[k] = play(3000, 0, k, 154, SSB64_SLOT_NONE, 0, SSB64_BALANCE_NONE);
            g.spawn(g.self, &fi[k]);
        }
        s32 n = ssb64_audio_players(a);
        u32 refused = ssb64_audio_refused(a) - before;
        au_mix_render(&mix, buf, AU_RATE / 10);
        s32 voices = ssb64_audio_voices(a);
        printf("  30 plays at once: %d players, %u refused, %d voices sounding (16 physical)\n", n, refused, voices);
        CHECK(n == 24 && refused == 6, "the cap: %d players, %u refused", n, refused);
        CHECK(voices <= 16, "the synth's 16 voices: %d", voices);
        for (u32 k = 0; k < 30; k++) g.cancel(g.self, &fi[k]);
        au_mix_render(&mix, buf, AU_RATE / 10);
        CHECK(ssb64_audio_players(a) == 0, "all cancelled: %d", ssb64_audio_players(a));
    }
    {   // 5. two crowd chants of one exclusion group: the second (priority still the default when its
        //    0xDE runs) gives way to the playing one's 127
        FxInst c1 = play(4000, -1, 0, 603, SSB64_SLOT_NONE, SSB64_SFX_F_VOICE, SSB64_BALANCE_NONE);
        g.spawn(g.self, &c1);
        au_mix_render(&mix, buf, AU_RATE / 10);
        FxInst c2 = play(4006, -1, 0, 604, SSB64_SLOT_NONE, SSB64_SFX_F_VOICE, SSB64_BALANCE_NONE);
        g.spawn(g.self, &c2);
        s32 both = ssb64_audio_players(a);
        au_mix_render(&mix, buf, AU_RATE / 20);
        s32 after = ssb64_audio_players(a);
        printf("  exclusion group 4: %d players, then %d\n", both, after);
        CHECK(both == 2 && after == 1 && rms(buf, 0, AU_RATE / 20) > 0.003F, "one chant plays on: %d -> %d", both, after);
        g.cancel(g.self, &c1);
        g.cancel(g.self, &c2);
    }
    // 6. safety
    printf("  mixer: %u voices started, %u stolen, %u refused; %u faults, %u trips, %llu limited frames\n", mix.started, mix.stolen,
           mix.refused, mix.faults, mix.trips, (unsigned long long)mix.limited_frames);
    CHECK(mix.faults == 0 && mix.trips == 0, "safety: %u faults, %u trips", mix.faults, mix.trips);
    ssb64_audio_destroy(a);
    ssb64_rom_close();
    if (s_fail) {
        printf("audio_ssb64_render: %d failure(s)\n", s_fail);
        return 1;
    }
    printf("audio_ssb64_render: ok (/tmp/smashengine/audio2/ssb64_render.wav)\n");
    return 0;
}
