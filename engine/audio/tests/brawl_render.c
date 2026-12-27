// audio_brawl_render — Brawl's sound through the shared mixer, offline (no speakers): the sim's sound
// events (brawl_sound.h) into the adapter (brawl_audio.c), the mix written to
// /tmp/smashengine/audio2/brawl_render.wav for listening.
//
//   audio_brawl_render [--iso GAME_FOLDER] (SKIPs, and passes, without the game)
//
// Checks:
//   1. a jump (0A 00), a raw main-thread sound event, an attack voice (0C 0B: Mario's list 2), a hit
//      sound (a punch hitbox's type and level) and Final Destination's music all make sound;
//   2. a cancelled sound (a misprediction) is silent within 2.5 ms; a predicted stop (0A 03) ducks its
//      sound, which comes back when the stop is cancelled; a final stop releases it; a stop only reaches
//      sounds older than itself;
//   3. a subaction change (BSTOP_MOTION) leaves a status sound (0A 02) and a plain one; a status change (BSTOP_STATUS) ends the
//      status sound once final and leaves the plain one;
//   4. the chara player's cap: 20 sounds at once leave 16 playing;
//   5. the mixer's safety stage never tripped and saw no bad sample.
#include "sm_imagepath.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_wav.h"
#include "brawl_audio.h"
#include "brawl_game.h"
#include "brawl_script.h"
#include "brawl_sound.h"
#include "sm_cache.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

#define FRAME (AU_RATE / 60)
#define SECONDS 5
static f32 s_out[AU_RATE * SECONDS * 2];

static FxInst ev(u64 tick, s32 entity, u32 seq, u32 kind, u32 nargs, const u32 *args)
{
    FxInst fi;
    memset(&fi, 0, sizeof fi);
    fi.alive = fi.confirmed = 1;
    fi.tick = tick;
    fi.ev = (SimEvent){ (u32)tick, entity, seq, SM_GAME_BRAWL, kind, nargs, { 0 } };
    memcpy(fi.ev.args, args, sizeof(u32) * nargs);
    return fi;
}

static FxInst ev_sfx(u64 tick, s32 entity, u32 seq, u32 id, u32 flags, u32 status)
{
    u32 a[BSFX_NARGS] = { id, flags, flags & BSFX_F_TRANSIENT ? 0x0A02 : 0x0A00, 0, 0, status };
    return ev(tick, entity, seq, BRAWL_EV_SFX, BSFX_NARGS, a);
}

static FxInst ev_stop(u64 tick, s32 entity, u32 seq, u32 mode, u32 arg)
{
    u32 a[2] = { mode, arg };
    return ev(tick, entity, seq, BRAWL_EV_SFX_STOP, 2, a);
}

static f32 rms(const f32 *buf, u32 from, u32 to)
{
    f64 e = 0;
    for (u32 i = from; i < to; i++) e += (f64)buf[2 * i] * buf[2 * i] + (f64)buf[2 * i + 1] * buf[2 * i + 1];
    return to > from ? (f32)sqrt(e / (2.0 * (to - from))) : 0.0F;
}

int main(int argc, char **argv)
{
    const char *iso = getenv("BRAWL_ISO");
    if (!iso) iso = SM_IMAGE_BRAWL();
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--iso") && i + 1 < argc) iso = argv[++i];
    char err[256];
    if (brawl_open(iso, err, sizeof err)) {
        printf("SKIP: no Brawl game folder (%s)\n", err);
        return 0;
    }
    static AuMixer mix;
    au_mix_init(&mix);
    AuSetup st;
    memset(&st, 0, sizeof st);
    st.stage = 1;
    st.stage_name = "FINAL";
    st.music = true;
    st.nfighters = 2;
    st.fighter_kinds[0] = 0;   // Mario
    st.fighter_kinds[1] = 6;   // Fox
    BrawlAudio *ba = brawl_audio_create(&mix, &st);
    CHECK(ba != NULL, "brawl_audio_create");
    if (!ba) return 1;
    AuGame g = brawl_audio_game(ba);

    // 1. a little match's worth of sounds, 60 ticks a second; Mario is entity 0, Fox 1
    u32 voice[4] = { 2, 0, 0, 0x0C0B };                        // list 2, roll 0 -> snd_vc_mario_Attack01
    u32 hit[4] = { 1, 1, 0, (1u << 9) | (1u << 6) };           // punch, level 1 -> snd_se_common_punch_hit_m
    u32 raw[4] = { 0x0A000100u, BRAWL_NO_TARGET, 0, 3159 };    // a main thread's 0A 00 (snd_se_fox_019)
    struct { u64 tick; FxInst fi; const char *what; } script[] = {
        { 20, ev_sfx(20, 0, 0, 291, 0, 11), "jump (0A 00)" },
        { 60, ev(60, 1, 0, 0x0A00, 4, raw), "raw 0A 00" },
        { 110, ev(110, 0, 0, BRAWL_EV_VOICE, 4, voice), "attack voice (0C 0B)" },
        { 160, ev(160, 1, 0, BRAWL_EV_HIT_SFX, 4, hit), "hit sound" },
    };
    u32 at = 0, next = 0, nscript = (u32)(sizeof script / sizeof *script);
    for (u64 tick = 0; tick < 60 * SECONDS; tick++) {
        while (next < nscript && script[next].tick == tick) {
            g.spawn(g.self, &script[next].fi);
            g.final(g.self, &script[next].fi);
            next++;
        }
        au_mix_render(&mix, s_out + 2 * at, FRAME);
        at += FRAME;
    }
    sm_cache_mkdirs("/tmp/smashengine/audio2");
    CHECK(au_wav_write_f32("/tmp/smashengine/audio2/brawl_render.wav", s_out, at, 2, AU_RATE), "wav written");
    f32 music = rms(s_out, AU_RATE * 4, AU_RATE * 5);   // 4..5 s: only the music is left
    CHECK(music > 0.01F, "music heard: rms %.4f", music);
    CHECK(mix.trips == 0 && mix.faults == 0, "safety: %u trips, %u faults", mix.trips, mix.faults);
    brawl_audio_destroy(ba);
    // each sound on its own (no music): heard over its first 150 ms
    st.music = false;
    for (u32 i = 0; i < nscript; i++) {
        au_mix_init(&mix);
        ba = brawl_audio_create(&mix, &st);
        g = brawl_audio_game(ba);
        static f32 one[AU_RATE / 4 * 2];
        g.spawn(g.self, &script[i].fi);
        g.final(g.self, &script[i].fi);
        au_mix_render(&mix, one, AU_RATE * 3 / 20);
        f32 level = rms(one, 0, AU_RATE * 3 / 20);
        printf("  %-22s rms %.4f over 150 ms\n", script[i].what, level);
        CHECK(level > 0.003F, "%s: heard (rms %.4f)", script[i].what, level);
        brawl_audio_destroy(ba);
    }

    // 2-4. rollback and stops: no music, one sound at a time
    st.music = false;
    au_mix_init(&mix);
    ba = brawl_audio_create(&mix, &st);
    g = brawl_audio_game(ba);
    static f32 buf[AU_RATE * 2];
    {   // a mispredicted sound, cancelled 20 ms in: silent 2.5 ms later
        FxInst fi = ev_sfx(1000, 0, 0, 59, 0, 0);
        g.spawn(g.self, &fi);
        au_mix_render(&mix, buf, AU_RATE / 50);
        f32 playing = rms(buf, AU_RATE / 100, AU_RATE / 50);
        g.cancel(g.self, &fi);
        au_mix_render(&mix, buf, AU_RATE / 100);
        f32 after = rms(buf, AU_RATE / 400, AU_RATE / 100);
        CHECK(playing > 0.005F && after < 1e-6F, "cancel: %.4f then %.6f", playing, after);
        CHECK(brawl_audio_active(ba) == 0, "no sound left: %d", brawl_audio_active(ba));
    }
    {   // a predicted stop (0A 03) ducks the sound; its cancel brings it back; a final stop releases it
        FxInst v = ev_sfx(2000, 0, 0, 59, 0, 0);
        g.spawn(g.self, &v);
        au_mix_render(&mix, buf, AU_RATE / 20);
        f32 on = rms(buf, AU_RATE / 40, AU_RATE / 20);
        FxInst s1 = ev_stop(2003, 0, 0, BSTOP_ID, 59);
        g.spawn(g.self, &s1);
        au_mix_render(&mix, buf, AU_RATE / 50);
        f32 ducked = rms(buf, AU_RATE / 200, AU_RATE / 50);
        g.cancel(g.self, &s1);
        au_mix_render(&mix, buf, AU_RATE / 50);
        f32 back = rms(buf, AU_RATE / 200, AU_RATE / 50);
        FxInst s2 = ev_stop(2006, 0, 0, BSTOP_ID, 59);
        g.spawn(g.self, &s2);
        g.final(g.self, &s2);
        au_mix_render(&mix, buf, AU_RATE / 5);
        f32 released = rms(buf, AU_RATE / 10, AU_RATE / 5);
        CHECK(on > 0.005F, "sound on: %.4f", on);
        CHECK(ducked < 1e-5F, "ducked: %.6f", ducked);
        CHECK(back > 0.3F * on, "back after the stop's cancel: %.4f (was %.4f)", back, on);
        CHECK(released < 1e-5F, "released by the final stop: %.6f", released);
        CHECK(brawl_audio_active(ba) == 0, "no sound left: %d", brawl_audio_active(ba));
    }
    {   // a stop only reaches sounds older than itself
        FxInst s = ev_stop(3000, 0, 0, BSTOP_ID, 59);
        FxInst v = ev_sfx(3000, 0, 1, 59, 0, 0);
        g.spawn(g.self, &s);
        g.spawn(g.self, &v);
        g.final(g.self, &s);
        au_mix_render(&mix, buf, AU_RATE / 20);
        CHECK(rms(buf, AU_RATE / 40, AU_RATE / 20) > 0.005F, "a younger sound survives the stop");
        au_voice_kill_all(&mix);
    }
    {   // 3. a subaction change ends neither a status sound (0A 02) nor a plain one; a status change ends the status sound
        FxInst t = ev_sfx(4000, 0, 0, 59, BSFX_F_TRANSIENT, 5);
        FxInst p = ev_sfx(4000, 1, 0, 59, 0, 5);
        g.spawn(g.self, &t);
        g.spawn(g.self, &p);
        au_mix_render(&mix, buf, AU_RATE / 50);
        FxInst m0 = ev_stop(4002, 0, 0, BSTOP_MOTION, 5), m1 = ev_stop(4002, 1, 0, BSTOP_MOTION, 5);
        g.spawn(g.self, &m0);
        g.spawn(g.self, &m1);
        g.final(g.self, &m0);
        g.final(g.self, &m1);
        au_mix_render(&mix, buf, AU_RATE / 100);
        CHECK(brawl_audio_active(ba) == 2, "a subaction change ends neither: %d", brawl_audio_active(ba));
        FxInst s0 = ev_stop(4003, 0, 0, BSTOP_STATUS, 6), s1 = ev_stop(4003, 1, 0, BSTOP_STATUS, 6);
        g.spawn(g.self, &s0);
        g.spawn(g.self, &s1);
        g.final(g.self, &s0);
        g.final(g.self, &s1);
        au_mix_render(&mix, buf, AU_RATE / 10);
        CHECK(brawl_audio_active(ba) == 1, "the status sound ended with its status, the plain one plays on: %d", brawl_audio_active(ba));
        au_voice_kill_all(&mix);
    }
    {   // 4. the chara player's cap (16)
        for (u32 i = 0; i < 20; i++) {
            FxInst fi = ev_sfx(5000 + i, 0, 0, 3159, 0, 0);
            g.spawn(g.self, &fi);
            g.final(g.self, &fi);
        }
        au_mix_render(&mix, buf, AU_RATE / 100);
        CHECK(brawl_audio_active(ba) == 16, "16 of 20 playing: %d", brawl_audio_active(ba));
    }
    CHECK(mix.trips == 0 && mix.faults == 0, "safety: %u trips, %u faults", mix.trips, mix.faults);
    brawl_audio_destroy(ba);
    if (s_fail) {
        printf("audio_brawl_render: %d failure(s)\n", s_fail);
        return 1;
    }
    printf("audio_brawl_render: ok (/tmp/smashengine/audio2/brawl_render.wav)\n");
    return 0;
}
