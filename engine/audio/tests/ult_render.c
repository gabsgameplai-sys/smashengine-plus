// audio_ult_render — Ultimate's sound through the shared mixer, offline (no speakers): events as the sim
// emits them (ult_sound.h) -> the adapter (ult_audio.c) -> the mixer, written to
// /tmp/smashengine/audio2/ult_render.wav for listening.
//
//   audio_ult_render [--arc data.arc]      (SKIPs, and passes, without the game's files)
//
// Checks:
//   1. a little match: Final Destination's song on its own, then a jump (se_mario), a voice
//      (vc_mario), a PLAY_SEQUENCE (seq_mario_rnd_attack: a voice or silence), a hit sound (se_common's
//      punch_hit_l), each heard over what was playing;
//   2. rollback: a cancelled sound (a misprediction) is silent within 2.5 ms; a predicted STOP_SE ducks
//      its sound, the stop's cancel brings it back, a final one releases it; a stop reaches only sounds
//      older than itself; a status change's stop ends PLAY_STATUS sounds and not PLAY_SE ones;
//   3. a fighter's new voice cuts its last one; SET_PLAY_INHIVIT drops a replay within its frames; a stop reaches only the sounds it
//      found (not a younger one in a reused slot); stop_all ends every sound of its owner;
//   4. the mixer's safety stage never tripped and saw no bad sample;
//   5. a tone's .nus3bank volume, pitch, fade-in and release (Piranha Plant's Piranhacopter loop and its fall variant); a status
//      code's play guarded by is_playing doesn't stack its loop.
#include "sm_imagepath.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_wav.h"
#include "sm_cache.h"
#include "ult_audio.h"
#include "ult_fighter.h"
#include "ult_fighters.h"
#include "ult_game.h"
#include "ult_hash.h"
#include "ult_sound.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

#define FRAME (AU_RATE / 60)
#define SECONDS 6
static f32 s_out[AU_RATE * SECONDS * 2];

static FxInst ev(u64 tick, s32 entity, u32 seq, u32 kind, const u32 *args, u32 n)
{
    FxInst fi;
    memset(&fi, 0, sizeof fi);
    fi.alive = fi.confirmed = 1;
    fi.tick = tick;
    fi.ev = (SimEvent){ (u32)tick, entity, seq, SM_GAME_ULTIMATE, kind, n, { 0 } };
    memcpy(fi.ev.args, args, sizeof(u32) * n);
    return fi;
}

static FxInst se(u64 tick, s32 entity, u32 seq, const char *label, u32 flags)
{
    u64 h = ult_hash40(label);
    u32 a[USE_NARGS] = { (u32)h, (u32)(h >> 32), flags, 0, 0 };
    return ev(tick, entity, seq, ULT_EV_SE, a, USE_NARGS);
}

static FxInst stop(u64 tick, s32 entity, u32 seq, const char *label, u32 flags)
{
    u64 h = label ? ult_hash40(label) : 0;
    u32 a[3] = { (u32)h, (u32)(h >> 32), flags };
    return ev(tick, entity, seq, ULT_EV_SE_STOP, a, 3);
}

static f32 rms(const f32 *buf, u32 from, u32 to)
{
    f64 e = 0;
    for (u32 i = from; i < to; i++) e += (f64)buf[2 * i] * buf[2 * i] + (f64)buf[2 * i + 1] * buf[2 * i + 1];
    return to > from ? (f32)sqrt(e / (2.0 * (to - from))) : 0.0F;
}

static bool exists(const char *p)
{
    FILE *f = fopen(p, "rb");
    if (f) fclose(f);
    return f != NULL;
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
    static AuMixer mix;
    au_mix_init(&mix);
    AuSetup st = { true, 0, "fd", 2, { 0, 6, -1, -1, -1, -1, -1, -1 }, { 0 }, NULL, NULL, NULL };   // Mario and Fox on Final Destination
    UltAudio *ua = ult_audio_create(&mix, &st);
    if (!ua) {
        printf("SKIP: no Ultimate sound data\n");
        return 0;
    }
    AuGame g = ult_audio_game(ua);
    const char *nm = "";
    CHECK(ult_audio_label(ua, ult_hash40("se_mario_jump01"), &nm) && !strcmp(nm, "se_mario_jump01"), "se_mario_jump01 resolves");
    CHECK(ult_audio_label(ua, ult_audio_hit_label(1, 2), &nm) && !strcmp(nm, "se_common_punch_hit_l"), "the hit sound: %s", nm);
    printf("  song: %s\n", ult_audio_song(ua));
    bool have_song = ult_audio_song(ua)[0] != 0;

    // 1. a little match's worth of sounds (entity 0 Mario, 1 Fox), 60 ticks a second
    u32 hit_args[4] = { 1, 2, 0, 0 };
    struct { u64 tick; FxInst fi; const char *what; } script[] = {
        { 60, se(60, 0, 0, "se_mario_jump01", 0), "jump" },
        { 100, se(100, 0, 0, "vc_mario_attack05", 0), "voice" },
        { 140, se(140, 0, 0, "seq_mario_rnd_attack", USE_F_SEQUENCE), "sequence" },
        { 180, ev(180, 1, 0, ULT_EV_HIT_SE, hit_args, 4), "hit sound" },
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
    CHECK(au_wav_write_f32("/tmp/smashengine/audio2/ult_render.wav", s_out, at, 2, AU_RATE), "wav written");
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
    ult_audio_destroy(ua);

    // 2-3. rollback, one sound at a time, no song
    au_mix_init(&mix);
    st.music = false;
    ua = ult_audio_create(&mix, &st);
    g = ult_audio_game(ua);
    static f32 buf[AU_RATE * 2];
    {   // a mispredicted sound, cancelled 20 ms in: silent 2.5 ms later
        FxInst fi = se(1000, 0, 0, "se_mario_smash_s01", 0);
        g.spawn(g.self, &fi);
        au_mix_render(&mix, buf, AU_RATE / 50);
        f32 playing = rms(buf, AU_RATE / 100, AU_RATE / 50);
        g.cancel(g.self, &fi);
        au_mix_render(&mix, buf, AU_RATE / 100);
        f32 after = rms(buf, AU_RATE / 400, AU_RATE / 100);
        CHECK(playing > 0.005F && after < 1e-6F, "cancel: %.4f then %.6f", playing, after);
        CHECK(ult_audio_active(ua) == 0, "no sound left: %d", ult_audio_active(ua));
    }
    {   // a predicted STOP_SE ducks the sound; its cancel brings it back; a final stop releases it
        FxInst v = se(2000, 0, 0, "se_mario_smash_s01", 0);
        g.spawn(g.self, &v);
        au_mix_render(&mix, buf, AU_RATE / 20);
        f32 on = rms(buf, AU_RATE / 40, AU_RATE / 20);
        FxInst s1 = stop(2003, 0, 0, "se_mario_smash_s01", 0);
        g.spawn(g.self, &s1);
        au_mix_render(&mix, buf, AU_RATE / 50);
        f32 ducked = rms(buf, AU_RATE / 200, AU_RATE / 50);
        g.cancel(g.self, &s1);
        au_mix_render(&mix, buf, AU_RATE / 50);
        f32 back = rms(buf, AU_RATE / 200, AU_RATE / 50);
        FxInst s2 = stop(2006, 0, 0, "se_mario_smash_s01", 0);
        g.spawn(g.self, &s2);
        g.final(g.self, &s2);
        au_mix_render(&mix, buf, AU_RATE / 5);
        f32 released = rms(buf, AU_RATE / 10, AU_RATE / 5);
        CHECK(on > 0.005F, "on: %.4f", on);
        CHECK(ducked < 1e-5F, "ducked: %.6f", ducked);
        CHECK(back > 0.3F * on, "back after the stop's cancel: %.4f (was %.4f)", back, on);
        CHECK(released < 1e-5F, "released by the final stop: %.6f", released);
    }
    {   // a status change's stop: the PLAY_STATUS sound ends, the PLAY_SE one and a younger one play on
        FxInst a = se(3000, 0, 0, "se_mario_smash_s01", USE_F_STATUS);
        FxInst b = se(3000, 1, 0, "se_fox_final02", 0);
        g.spawn(g.self, &a);
        g.spawn(g.self, &b);
        au_mix_render(&mix, buf, AU_RATE / 20);
        FxInst s = stop(3003, 0, 0, NULL, USTOP_STATUS), s_fox = stop(3003, 1, 0, NULL, USTOP_STATUS);
        FxInst c = se(3003, 0, 1, "se_mario_jump01", USE_F_STATUS);   // the new status's first sound
        g.spawn(g.self, &s), g.spawn(g.self, &s_fox), g.spawn(g.self, &c);
        g.final(g.self, &s), g.final(g.self, &s_fox);
        au_mix_render(&mix, buf, AU_RATE / 10);
        s32 voices = 0;
        for (u32 i = 0; i < AU_MAX_VOICES; i++) voices += mix.v[i].active && !mix.v[i].releasing;
        CHECK(voices == 2, "after the status stop: Fox's PLAY_SE and the new status's sound play (%d voices)", voices);
        au_voice_stop_all(&mix);
        au_mix_render(&mix, buf, AU_RATE / 10);
    }
    {   // 3. the next voice cuts the last one; a replay within SET_PLAY_INHIVIT's frames is dropped
        FxInst v1 = se(4000, 0, 0, "vc_mario_attack05", 0), v2 = se(4005, 0, 0, "vc_mario_attack01", 0);
        g.spawn(g.self, &v1);
        au_mix_render(&mix, buf, AU_RATE / 20);
        g.spawn(g.self, &v2);
        au_mix_render(&mix, buf, AU_RATE / 10);
        s32 voices = 0;
        for (u32 i = 0; i < AU_MAX_VOICES; i++) voices += mix.v[i].active && !mix.v[i].releasing;
        CHECK(voices == 1, "one voice for the fighter: %d", voices);
        au_voice_stop_all(&mix);
        au_mix_render(&mix, buf, AU_RATE / 10);
        u64 h = ult_hash40("se_mario_dash_start");
        u32 ia[3] = { (u32)h, (u32)(h >> 32), 20 };
        FxInst p1 = se(5000, 0, 0, "se_mario_dash_start", 0), in = ev(5000, 0, 1, ULT_EV_SE_INHIBIT, ia, 3);
        FxInst p2 = se(5010, 0, 0, "se_mario_dash_start", 0), p3 = se(5021, 0, 0, "se_mario_dash_start", 0);
        g.spawn(g.self, &p1), g.spawn(g.self, &in);
        u32 started = mix.started;
        g.spawn(g.self, &p2);
        CHECK(mix.started == started, "a replay 10 frames in is dropped");
        g.spawn(g.self, &p3);
        CHECK(mix.started == started + 1, "one 21 frames in plays");
        au_voice_stop_all(&mix);
        au_mix_render(&mix, buf, AU_RATE / 10);
    }
    {   // a stop reaches the sounds it found, not a younger one that took a slot freed before the stop became final (PB-U-SOUND)
        FxInst a = se(6000, 0, 0, "se_mario_smash_s01", 0);
        g.spawn(g.self, &a);
        FxInst s = stop(6002, 0, 0, "se_mario_smash_s01", 0);
        g.spawn(g.self, &s);              // predicted: a ducked
        g.cancel(g.self, &a);             // a was mispredicted: its slot is free
        FxInst b = se(6004, 0, 1, "se_mario_smash_s01", 0);
        g.spawn(g.self, &b);              // b takes that slot
        g.final(g.self, &s);              // the stop becomes final: b is younger than it and plays on
        au_mix_render(&mix, buf, AU_RATE / 10);
        CHECK(ult_audio_active(ua) == 1, "the younger sound plays on after the old stop: %d", ult_audio_active(ua));
        au_voice_stop_all(&mix);
        au_mix_render(&mix, buf, AU_RATE / 10);
    }
    {   // stop_all (0/0, no flags: ult_sound_stop_all) ends every sound of its owner, REMAIN ones too, and no one else's
        FxInst a = se(7000, 0, 0, "se_mario_smash_s01", USE_F_REMAIN), b = se(7000, 0, 1, "se_mario_jump01", 0), c = se(7000, 1, 0, "se_fox_final02", 0);
        g.spawn(g.self, &a), g.spawn(g.self, &b), g.spawn(g.self, &c);
        FxInst s = stop(7002, 0, 0, NULL, 0);
        g.spawn(g.self, &s);
        g.final(g.self, &s);
        au_mix_render(&mix, buf, AU_RATE / 10);
        s32 voices = 0;
        for (u32 i = 0; i < AU_MAX_VOICES; i++) voices += mix.v[i].active && !mix.v[i].releasing;
        CHECK(voices == 1, "stop_all: only Fox's sound plays on (%d voices)", voices);
        au_voice_stop_all(&mix);
        au_mix_render(&mix, buf, AU_RATE / 10);
    }
    CHECK(mix.trips == 0 && mix.faults == 0, "safety: %u trips, %u faults", mix.trips, mix.faults);
    ult_audio_destroy(ua);
    {   // 5. the tones' bank parameters (claim ult.audio.nus3bank-tone-params; PB-U-BUG-PACKUN): Piranhacopter's loop H01 fades over its
        // 500 ms release at the status end, and H04 (the same recording, -8.4 against -2.8 dB, -600 cents) rises over 300 ms, quieter
        s32 kp = -1;
        for (s32 k = 0; k < ULT_NKINDS; k++)
            if (!strcmp(kUltKindNames[k], "packun")) kp = k;
        static AuMixer pm;
        au_mix_init(&pm);
        AuSetup ps = { false, 0, "fd", 1, { kp, -1, -1, -1, -1, -1, -1, -1 }, { 0 }, NULL, NULL, NULL };
        UltAudio *pa = kp >= 0 ? ult_audio_create(&pm, &ps) : NULL;
        { const char *pn = ""; CHECK(pa && ult_audio_label(pa, ult_hash40("se_packun_special_h04"), &pn), "Piranha Plant's banks (kind %d)", kp); }
        if (pa) {
            AuGame pg = ult_audio_game(pa);
            const u32 f = AU_RATE / 60;   // one tick
            FxInst h1 = se(100, 0, 0, "se_packun_special_h01", USE_F_STATUS);
            pg.spawn(pg.self, &h1);
            au_mix_render(&pm, buf, 30 * f);
            const f32 loud = rms(buf, 20 * f, 30 * f);
            FxInst sst = stop(130, 0, 0, NULL, USTOP_STATUS);
            pg.spawn(pg.self, &sst);
            pg.final(pg.self, &sst);
            au_mix_render(&pm, buf, 30 * f);
            const f32 tail = rms(buf, 6 * f, 12 * f), gone = rms(buf, 28 * f, 30 * f);
            FxInst h4 = se(160, 0, 1, "se_packun_special_h04", USE_F_STATUS);
            pg.spawn(pg.self, &h4);
            au_mix_render(&pm, buf, 60 * f);
            const f32 rise = rms(buf, 0, 3 * f), held = rms(buf, 40 * f, 60 * f);
            CHECK(loud > 0.01F, "H01 heard: %.4f", loud);
            CHECK(tail > 0.25F * loud && tail < 0.95F * loud, "H01 fading over its release 100 .. 200 ms after the stop: %.4f (was %.4f)", tail, loud);
            CHECK(gone < 0.1F * loud, "H01 all but gone 470 .. 500 ms after the stop: %.5f", gone);
            CHECK(rise < 0.6F * held, "H04 rises over its fade-in: %.4f, then %.4f", rise, held);
            CHECK(held > 0.2F * loud && held < 0.75F * loud, "H04 quieter than H01 (-5.6 dB): %.4f against %.4f", held, loud);
            // `if !is_playing_status(label) { play_status_se(label) }` every frame (USE_F_UNLESS_PLAYING; claim ult.audio.is-playing, Kirby's full-charge
            // Hammer Flip): the loop starts once and is not stacked; once stopped, the next asks again and starts it
            const u32 ask = USE_F_STATUS | USE_F_LUA | USE_F_UNLESS_PLAYING;
            u32 started = pm.started;
            for (u32 k = 0; k < 30; k++) {
                FxInst q = se(300 + k, 0, 10 + k, "se_packun_special_h04", ask);
                pg.spawn(pg.self, &q);
                au_mix_render(&pm, buf, f);
            }
            CHECK(pm.started == started, "asked while H04 plays: no new start (%u)", pm.started - started);
            FxInst st2 = stop(340, 0, 0, NULL, USTOP_STATUS);
            pg.spawn(pg.self, &st2);
            pg.final(pg.self, &st2);
            FxInst q2 = se(341, 0, 50, "se_packun_special_h04", ask);
            pg.spawn(pg.self, &q2);
            CHECK(pm.started == started + 1, "asked after the stop: started again (%u)", pm.started - started);
            CHECK(ult_audio_live_loops(pa, NULL) == 1, "one loop playing: %u", ult_audio_live_loops(pa, NULL));
            ult_audio_destroy(pa);
        }
    }
    if (s_fail) {
        printf("audio_ult_render: %d failure(s)\n", s_fail);
        return 1;
    }
    printf("audio_ult_render: ok (/tmp/smashengine/audio2/ult_render.wav)\n");
    return 0;
}
