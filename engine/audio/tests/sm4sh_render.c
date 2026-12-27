// audio_sm4sh_render — Smash 4's sound through the shared mixer, offline (no speakers): events as the sim
// emits them (sm4sh_sound.h) -> the adapter (sm4sh_audio.c) -> the mixer, written to
// /tmp/smashengine/audio2/sm4sh_render.wav for listening.
//
//   audio_sm4sh_render [--img IMG]      (SKIPs, and passes, without the image)
//
// Checks:
//   1. a little match: Final Destination's song on its own, then Mario's jump, a voice, a Low_Voice_Clip
//      sequence (a voice or silence) and the hit sound (the common bank's punch_hit_l), each heard over
//      what was playing;
//   2. rollback: a cancelled sound is silent within 2.5 ms; a predicted Stop_Sound_Effect ducks its
//      sound, the stop's cancel brings it back, a final one releases it; a motion change's stop ends the
//      transient sounds (Transient_Sound_Effect) older than itself and nothing else;
//   3. a fighter's new voice cuts its last one; the inhibit command drops a replay within its frames;
//   4. the TONE's play-once flag (R.O.B.'s step_l_oneshot: step_l's looping wave, played through) and pitch (Game & Watch's Wave10_Hi,
//      +702 cents: done in 2^(-702/1200) of Wave10_Mi's time); the MSC's held sound (0x2717) asked again plays on, once, and a status
//      change ends it; leaving the specials ends the loops but PLAY_SE_REMAIN's; the unique test's play is dropped while its id sounds;
//   5. the mixer's safety stage never tripped and saw no bad sample.
#include "sm_imagepath.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_wav.h"
#include "sm4sh_audio.h"
#include "sm4sh_game.h"
#include "sm4sh_sound.h"
#include "sm_cache.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

#define FRAME (AU_RATE / 60)
#define SECONDS 6
#define MARIO 3   // kSm4shKindNamesV117
#define FOX 9
#define GW 19
#define ROB 31
static f32 s_out[AU_RATE * SECONDS * 2];

static FxInst ev(u64 tick, s32 entity, u32 seq, u32 kind, u32 a0, u32 a1, u32 a2, u32 a3)
{
    FxInst fi;
    memset(&fi, 0, sizeof fi);
    fi.alive = fi.confirmed = 1;
    fi.tick = tick;
    fi.ev = (SimEvent){ (u32)tick, entity, seq, SM_GAME_SM4SH, kind, 4, { a0, a1, a2, a3 } };
    return fi;
}

static FxInst se(u64 tick, s32 entity, u32 seq, u32 id, u32 flags)
{
    return ev(tick, entity, seq, S4_EV_SE, id, flags, 0, entity == 1 ? FOX : MARIO);
}

static f32 rms(const f32 *buf, u32 from, u32 to)
{
    f64 e = 0;
    for (u32 i = from; i < to; i++) e += (f64)buf[2 * i] * buf[2 * i] + (f64)buf[2 * i + 1] * buf[2 * i + 1];
    return to > from ? (f32)sqrt(e / (2.0 * (to - from))) : 0.0F;
}

// The id of a tone by its name, in soundlabeltable row `row` (a fighter's bank): 0 none.
static u32 id_of(Sm4shAudio *sa, u32 row, const char *name)
{
    for (u32 k = 0; k < 0x400; k++) {
        const char *nm = NULL;
        if (sm4sh_audio_sound(sa, row << 16 | k, &nm) && nm && !strcmp(nm, name)) return row << 16 | k;
    }
    return 0;
}

static s32 live_voices(const AuMixer *m)
{
    s32 n = 0;
    for (u32 i = 0; i < AU_MAX_VOICES; i++) n += m->v[i].active && !m->v[i].releasing;
    return n;
}

int main(int argc, char **argv)
{
    const char *img = getenv("SM4SH_IMG");
    if (!img) img = SM_IMAGE_SM4SH();
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--img") && i + 1 < argc) img = argv[++i];
    char err[256];
    if (sm4sh_open(img, err, sizeof err)) {
        printf("SKIP: no Smash 4 image (%s)\n", err);
        return 0;
    }
    static AuMixer mix;
    au_mix_init(&mix);
    AuSetup st = { true, 0, "End_f", 4, { MARIO, FOX, ROB, GW, -1, -1, -1, -1 }, { 0 }, NULL, NULL, NULL };
    Sm4shAudio *sa = sm4sh_audio_create(&mix, &st);
    if (!sa) {
        printf("SKIP: no Smash 4 sound data\n");
        return 0;
    }
    AuGame g = sm4sh_audio_game(sa);
    const char *nm = "";
    CHECK(sm4sh_audio_sound(sa, 0x00020019u, &nm) && !strcmp(nm, "snd_se_Mario_jump01"), "0x00020019: %s", nm);
    u32 hit = sm4sh_audio_hit_sound(sa, 1, 2);
    CHECK(hit != 0xFFFFFFFFu && sm4sh_audio_sound(sa, hit, &nm) && !strcmp(nm, "snd_se_common_punch_hit_l"), "the hit sound: %s", nm);
    CHECK(sm4sh_audio_seq_pick(sa, FOX, 0x80010009u, 0) == 0x0040001Cu, "Fox's sequence 9 (file 1): its voice first");
    printf("  song: %s\n", sm4sh_audio_song(sa));
    bool have_song = sm4sh_audio_song(sa)[0] != 0;

    // 1. a little match (entity 0 Mario, 1 Fox), 60 ticks a second
    struct { u64 tick; FxInst fi; const char *what; } script[] = {
        { 60, se(60, 0, 0, 0x00020019u, S4SE_F_TRANSIENT), "jump" },
        { 100, se(100, 0, 0, 0x005E0007u, 0), "voice" },
        { 140, se(140, 0, 0, 0x80000007u, 0), "sequence" },
        { 180, ev(180, 1, 0, S4_EV_HIT_SE, 1, 2, 0, 0), "hit sound" },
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
    CHECK(au_wav_write_f32("/tmp/smashengine/audio2/sm4sh_render.wav", s_out, at, 2, AU_RATE), "wav written");
    f32 music = rms(s_out, AU_RATE / 4, AU_RATE * 3 / 4);
    printf("  song alone: rms %.4f\n", music);
    CHECK(!have_song || music > 0.01F, "the song is heard: %.4f", music);
    for (u32 i = 0; i < nscript; i++) {
        u32 t0 = (u32)script[i].tick * FRAME;
        f32 before = rms(s_out, t0 - FRAME * 6, t0), after = rms(s_out, t0 + FRAME, t0 + 7 * FRAME);
        printf("  %-10s tick %3llu: rms %.4f -> %.4f\n", script[i].what, (unsigned long long)script[i].tick, before, after);
        if (i != 2) CHECK(after > before * 1.05F, "%s is heard over the song", script[i].what);
    }
    CHECK(mix.trips == 0 && mix.faults == 0, "safety: %u trips, %u faults", mix.trips, mix.faults);
    printf("  safety: %u trips, %u faults, %llu limited frames\n", mix.trips, mix.faults, (unsigned long long)mix.limited_frames);
    sm4sh_audio_destroy(sa);

    // 2-3. rollback, one sound at a time, no song
    au_mix_init(&mix);
    st.music = false;
    sa = sm4sh_audio_create(&mix, &st);
    g = sm4sh_audio_game(sa);
    static f32 buf[AU_RATE * 2];
    {   // a mispredicted sound, cancelled 20 ms in: silent 2.5 ms later
        FxInst fi = se(1000, 0, 0, 0x00020027u, 0);
        g.spawn(g.self, &fi);
        au_mix_render(&mix, buf, AU_RATE / 50);
        f32 playing = rms(buf, AU_RATE / 100, AU_RATE / 50);
        g.cancel(g.self, &fi);
        au_mix_render(&mix, buf, AU_RATE / 100);
        f32 after = rms(buf, AU_RATE / 400, AU_RATE / 100);
        CHECK(playing > 0.005F && after < 1e-6F, "cancel: %.4f then %.6f", playing, after);
        CHECK(sm4sh_audio_active(sa) == 0, "no sound left: %d", sm4sh_audio_active(sa));
    }
    {   // a predicted Stop_Sound_Effect ducks the sound; its cancel brings it back; a final stop releases it
        FxInst v = se(2000, 0, 0, 0x00020027u, 0);
        g.spawn(g.self, &v);
        au_mix_render(&mix, buf, AU_RATE / 20);
        f32 on = rms(buf, AU_RATE / 40, AU_RATE / 20);
        FxInst s1 = ev(2003, 0, 0, S4_EV_SE_STOP, 0x00020027u, 0, 0, 0);
        g.spawn(g.self, &s1);
        au_mix_render(&mix, buf, AU_RATE / 50);
        f32 ducked = rms(buf, AU_RATE / 200, AU_RATE / 50);
        g.cancel(g.self, &s1);
        au_mix_render(&mix, buf, AU_RATE / 50);
        f32 back = rms(buf, AU_RATE / 200, AU_RATE / 50);
        FxInst s2 = ev(2006, 0, 0, S4_EV_SE_STOP, 0x00020027u, 0, 0, 0);
        g.spawn(g.self, &s2);
        g.final(g.self, &s2);
        au_mix_render(&mix, buf, AU_RATE / 5);
        f32 released = rms(buf, AU_RATE / 10, AU_RATE / 5);
        CHECK(on > 0.005F, "on: %.4f", on);
        CHECK(ducked < 1e-5F, "ducked: %.6f", ducked);
        CHECK(back > 0.3F * on, "back after the stop's cancel: %.4f (was %.4f)", back, on);
        CHECK(released < 1e-5F, "released by the final stop: %.6f", released);
    }
    {   // a motion change's stop: the transient sound ends; the plain one and the new motion's play on
        FxInst a = se(3000, 0, 0, 0x00020027u, S4SE_F_TRANSIENT), b = se(3000, 1, 0, 0x000B0073u, 0);
        g.spawn(g.self, &a), g.spawn(g.self, &b);
        au_mix_render(&mix, buf, AU_RATE / 20);
        FxInst s = ev(3003, 0, 0, S4_EV_SE_STOP, 0, S4STOP_TRANSIENT, 0, 0);
        FxInst c = se(3003, 0, 1, 0x00020019u, S4SE_F_TRANSIENT);   // the new motion's first sound
        g.spawn(g.self, &s), g.spawn(g.self, &c);
        g.final(g.self, &s);
        au_mix_render(&mix, buf, AU_RATE / 10);
        CHECK(live_voices(&mix) == 2, "after the motion's stop: Fox's sound and the new motion's (%d voices)", live_voices(&mix));
        au_voice_stop_all(&mix);
        au_mix_render(&mix, buf, AU_RATE / 10);
    }
    {   // 3. the next voice cuts the last one; a replay within the inhibit's frames is dropped
        FxInst v1 = se(4000, 0, 0, 0x005E0007u, 0), v2 = se(4005, 0, 0, 0x005E0003u, 0);
        g.spawn(g.self, &v1);
        au_mix_render(&mix, buf, AU_RATE / 20);
        g.spawn(g.self, &v2);
        au_mix_render(&mix, buf, AU_RATE / 10);
        CHECK(live_voices(&mix) == 1, "one voice for the fighter: %d", live_voices(&mix));
        au_voice_stop_all(&mix);
        au_mix_render(&mix, buf, AU_RATE / 10);
        FxInst p1 = se(5000, 0, 0, 0x00020012u, 0), in = ev(5000, 0, 1, S4_EV_SE_INHIBIT, 0x00020012u, 20, 0, 0);
        FxInst p2 = se(5010, 0, 0, 0x00020012u, 0), p3 = se(5021, 0, 0, 0x00020012u, 0);
        g.spawn(g.self, &p1), g.spawn(g.self, &in);
        u32 started = mix.started;
        g.spawn(g.self, &p2);
        CHECK(mix.started == started, "a replay 10 frames in is dropped");
        g.spawn(g.self, &p3);
        CHECK(mix.started == started + 1, "one 21 frames in plays");
    }
    au_voice_stop_all(&mix);
    au_mix_render(&mix, buf, AU_RATE / 10);
    {   // 4. the TONE's play-once flag and pitch (claims sm4sh.audio.tone-once, sm4sh.audio.tone-pitch)
        const char *nm = NULL;
        const u32 once = id_of(sa, 0x25, "snd_se_Robot_step_l_oneshot"), looped = id_of(sa, 0x25, "snd_se_Robot_step_l");
        const AuPcm *po = once ? sm4sh_audio_sound(sa, once, &nm) : NULL, *pl = looped ? sm4sh_audio_sound(sa, looped, &nm) : NULL;
        CHECK(po && pl && !po->loop && pl->loop && po->frames == pl->frames, "step_l_oneshot plays step_l's wave once (%d, %d)", po ? po->loop : -1, pl ? pl->loop : -1);
        const u32 hi = id_of(sa, 0x6DF, "snd_se_GW_Wave10_Hi"), mi = id_of(sa, 0x6DF, "snd_se_GW_Wave10_Mi");
        u32 len[2] = { 0, 0 };
        for (int k = 0; k < 2 && hi && mi; k++) {
            FxInst a = ev(6000 + 100 * (u64)k, 2, 0, S4_EV_SE, k ? mi : hi, 0, 0, GW);
            g.spawn(g.self, &a);
            while (live_voices(&mix) && len[k] < AU_RATE) au_mix_render(&mix, buf, 64), len[k] += 64;
        }
        CHECK(hi && mi && len[1] > 0 && fabsf((f32)len[0] / (f32)len[1] - 0.667F) < 0.08F, "Wave10_Hi in 2/3 of Wave10_Mi's time: %u / %u frames", len[0], len[1]);
        au_voice_stop_all(&mix);
        au_mix_render(&mix, buf, AU_RATE / 10);
    }
    {   // the MSC's held sound (claim sm4sh.audio.msc-slot-status): asked every frame, one plays; the status's end ends it
        const u32 loop = id_of(sa, 0x0B, "snd_se_Fox_Attack100");
        u32 started = mix.started;
        for (u64 t = 7000; t < 7010 && loop; t++) {
            FxInst a = se(t, 1, 0, loop, S4SE_F_SLOT);
            g.spawn(g.self, &a);
            au_mix_render(&mix, buf, AU_RATE / 60);
        }
        CHECK(loop && mix.started == started + 1 && live_voices(&mix) == 1, "the held loop asked 10 times: %u started, %d live", mix.started - started, live_voices(&mix));
        FxInst s = ev(7010, 1, 0, S4_EV_SE_STOP, 0, S4STOP_STATUS, 0, 0);
        g.spawn(g.self, &s), g.final(g.self, &s);
        au_mix_render(&mix, buf, AU_RATE / 10);
        CHECK(live_voices(&mix) == 0, "the status's end ends the held loop: %d live", live_voices(&mix));
        // leaving the specials (claim sm4sh.audio.special-end-loops): the loops end, a PLAY_SE_REMAIN one plays on
        const u32 rem = id_of(sa, 0x0B, "snd_se_Fox_Special_L02");
        FxInst a = se(7100, 1, 0, loop, 0), b = se(7100, 1, 1, rem, S4SE_F_REMAIN);
        g.spawn(g.self, &a), g.spawn(g.self, &b);
        au_mix_render(&mix, buf, AU_RATE / 20);
        FxInst e = ev(7103, 1, 0, S4_EV_SE_STOP, 0, S4STOP_SPECIAL_END, 0, 0);
        g.spawn(g.self, &e), g.final(g.self, &e);
        au_mix_render(&mix, buf, AU_RATE / 10);
        CHECK(rem && live_voices(&mix) == 1, "the specials left: the REMAIN loop only (%d live)", live_voices(&mix));
        au_voice_stop_all(&mix);
        au_mix_render(&mix, buf, AU_RATE / 10);
        // the unique test's play (claim sm4sh.audio.se-unique-test): not again while the id sounds
        FxInst u1 = ev(7200, 1, 0, S4_EV_SE, loop, S4SE_F_TRANSIENT | S4SE_F_UNIQUE, loop, FOX);
        FxInst u2 = ev(7210, 1, 0, S4_EV_SE, loop, S4SE_F_TRANSIENT | S4SE_F_UNIQUE, loop, FOX);
        started = mix.started;
        g.spawn(g.self, &u1);
        au_mix_render(&mix, buf, AU_RATE / 20);
        g.spawn(g.self, &u2);
        CHECK(mix.started == started + 1, "the unique play while its loop sounds: dropped (%u started)", mix.started - started);
        au_voice_stop_all(&mix);
        au_mix_render(&mix, buf, AU_RATE / 10);
    }
    CHECK(mix.trips == 0 && mix.faults == 0, "safety: %u trips, %u faults", mix.trips, mix.faults);
    sm4sh_audio_destroy(sa);
    if (s_fail) {
        printf("audio_sm4sh_render: %d failure(s)\n", s_fail);
        return 1;
    }
    printf("audio_sm4sh_render: ok (/tmp/smashengine/audio2/sm4sh_render.wav)\n");
    return 0;
}
