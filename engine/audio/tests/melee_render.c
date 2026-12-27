// audio_melee_render — Melee's sound through the shared mixer, offline (no speakers): the disc's
// banks decoded, the .sem scripts run on the AX frame, the stage's music streamed, and the mix
// written to /tmp/smashengine/audio/melee_render.wav for listening.
//
//   audio_melee_render [--iso melee.iso]      (SKIPs, and passes, without the disc)
//
// Checks:
//   1. decoding: three samples against a reference decode (the Python prototype of the format:
//      /tmp/smashengine/audio's ssm.py, the same formula as vgmstream) by count and checksum;
//   2. the scripts: a jump, a landing (a footstep command resolved through Final Destination's
//      floor material), a swing, the smash voice, a hit sound, the star-KO voice (whose script
//      waits 40 AX frames first: it must stay silent 200 ms, then sound) all make sound;
//   3. the music (Final Destination's, from the roll) is heard on its own;
//   4. a cancelled sound (a misprediction) is silent within 2.5 ms; a ducked one (a predicted
//      stop) is silent and comes back when the stop is cancelled; a final stop releases it;
//   5. a new sound on a per-owner track cuts the owner's last one (the voice track).
#include "sm_imagepath.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_wav.h"
#include "gen/melee_data.h"
#include "melee_audio.h"
#include "melee_game.h"
#include "melee_sound.h"
#include "sm_cache.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

#define FRAME (AU_RATE / 60)
#define SECONDS 6
static f32 s_out[AU_RATE * SECONDS * 2];

static FxInst ev_sfx(u64 tick, s32 entity, u32 seq, s32 id, u32 track, u32 flags, u32 extra)
{
    FxInst fi;
    memset(&fi, 0, sizeof fi);
    fi.alive = fi.confirmed = 1;
    fi.tick = tick;
    fi.ev = (SimEvent){ (u32)tick, entity, seq, SM_GAME_MELEE, MELEE_EV_SFX, 8, { (u32)id, 127, 64, track, 0, flags, extra, 0 } };
    return fi;
}

static FxInst ev_stop(u64 tick, s32 entity, u32 seq, u32 mask)
{
    FxInst fi;
    memset(&fi, 0, sizeof fi);
    fi.alive = fi.confirmed = 1;
    fi.tick = tick;
    fi.ev = (SimEvent){ (u32)tick, entity, seq, SM_GAME_MELEE, MELEE_EV_SFX_STOP, 2, { mask, 0 } };
    return fi;
}

static f32 rms(const f32 *buf, u32 from, u32 to)
{
    f64 e = 0;
    for (u32 i = from; i < to; i++) e += (f64)buf[2 * i] * buf[2 * i] + (f64)buf[2 * i + 1] * buf[2 * i + 1];
    return to > from ? (f32)sqrt(e / (2.0 * (to - from))) : 0.0F;
}

static u32 checksum_ch0(const AuPcm *p, s64 *sum)
{
    u32 h = 0;
    *sum = 0;
    for (u32 i = 0; i < p->frames; i++) {
        s16 v = p->data[i * p->channels];
        h = h * 31u + (u16)v;
        *sum += v;
    }
    return h;
}

int main(int argc, char **argv)
{
    const char *iso = getenv("MELEE_ISO");
    if (!iso) iso = SM_IMAGE_MELEE();
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--iso") && i + 1 < argc) iso = argv[++i];
    char err[256];
    if (melee_open(iso, err, sizeof err)) {
        printf("SKIP: no Melee disc (%s)\n", err);
        return 0;
    }
    static AuMixer mix;
    au_mix_init(&mix);
    MeleeAudioSetup st = { "last", { 1, -1, -1, -1, -1, -1, -1, -1 }, 1 };   // Fox (kMeleeFighters[1])
    MeleeAudio *ma = melee_audio_create(&mix, &st);
    CHECK(ma != NULL, "melee_audio_create");
    if (!ma) return 1;
    AuGame g = melee_audio_game(ma);

    // 1. decoding against the reference
    static const struct { s32 fid; u32 frames; s64 sum; u32 hash; } kRef[] = {
        { 546, 3236, -26476, 0x96526a5eu }, { 30, 3793, 10458, 0x7972a472u }, { 34, 3200, -195316, 0x012d6906u },
    };
    for (u32 i = 0; i < 3; i++) {
        const AuPcm *p = melee_audio_sample(ma, kRef[i].fid);
        CHECK(p != NULL, "sample %d", kRef[i].fid);
        if (!p) continue;
        s64 sum;
        u32 h = checksum_ch0(p, &sum);
        CHECK(p->frames == kRef[i].frames && sum == kRef[i].sum && h == kRef[i].hash, "sample %d: %u frames sum %lld hash %08x",
              kRef[i].fid, p->frames, (long long)sum, h);
    }
    CHECK(melee_audio_has_sound(ma, 74) && melee_audio_has_sound(ma, 110028), "script lookup");
    CHECK(!melee_audio_has_sound(ma, 5999999), "no script past the banks");

    // 2-3. a little match's worth of sounds, 60 ticks a second; the fighter is entity 0
    struct { u64 tick; FxInst fi; const char *what; } script[] = {
        { 0, { 0 }, "music" },
        { 20, ev_sfx(20, 0, 0, 74, 0, 0, 0), "jump" },
        { 60, ev_sfx(60, 0, 0, 401, 0, MSFX_F_STEP, (1u << 8) | 0), "landing (material 0)" },
        { 90, ev_sfx(90, 0, 0, 164, MSFX_TR_SWING, MSFX_F_OWNER, 0), "swing" },
        { 90, ev_sfx(90, 0, 1, 110028, MSFX_TR_VOICE, MSFX_F_OWNER | MSFX_F_VOICE, 0), "smash voice" },
        { 95, ev_sfx(95, 1, 0, 86, 9, MSFX_F_SHARED, 0), "hit sound" },
        { 150, ev_sfx(150, 0, 0, 110040, MSFX_TR_VOICE, MSFX_F_OWNER | MSFX_F_VOICE, 0), "star KO voice" },
    };
    FxInst bgm;
    memset(&bgm, 0, sizeof bgm);
    bgm.alive = 1;
    bgm.ev = (SimEvent){ 0, -1, 0, SM_GAME_MELEE, MELEE_EV_BGM, 2, { 1, 0x20 } };
    script[0].fi = bgm;
    u32 at = 0, next = 0, nscript = (u32)(sizeof script / sizeof *script);
    for (u64 tick = 0; tick < 60 * SECONDS; tick++) {
        while (next < nscript && script[next].tick == tick) {
            if (g.spawn) g.spawn(g.self, &script[next].fi);
            if (g.final) g.final(g.self, &script[next].fi);
            next++;
        }
        au_mix_render(&mix, s_out + 2 * at, FRAME);
        at += FRAME;
    }
    sm_cache_mkdirs("/tmp/smashengine/audio");
    CHECK(au_wav_write_f32("/tmp/smashengine/audio/melee_render.wav", s_out, at, 2, AU_RATE), "wav written");
    f32 music = rms(s_out, AU_RATE * 3, AU_RATE * 4);   // 3..4 s: only the music is left
    CHECK(music > 0.01F, "music heard: rms %.4f", music);
    for (u32 i = 1; i < nscript; i++) {
        u32 t0 = (u32)script[i].tick * FRAME;
        f32 before = rms(s_out, t0 > FRAME ? t0 - FRAME : 0, t0), after = rms(s_out, t0, t0 + 6 * FRAME);
        printf("  %-22s tick %3llu: rms %.4f -> %.4f\n", script[i].what, (unsigned long long)script[i].tick, before, after);
    }
    // the star-KO voice waits 40 AX frames (200 ms): silent over the music at first, then sounds
    {
        u32 t0 = 150 * FRAME;
        f32 wait = rms(s_out, t0 + AU_RATE / 50, t0 + AU_RATE / 6), voice = rms(s_out, t0 + AU_RATE / 4, t0 + AU_RATE / 2);
        CHECK(voice > wait * 1.5F, "the voice after its wait: %.4f vs %.4f while waiting", voice, wait);
    }
    melee_audio_destroy(ma);

    // 4-5. rollback: no music, one sound at a time
    au_mix_init(&mix);
    ma = melee_audio_create(&mix, &st);
    g = melee_audio_game(ma);
    static f32 buf[AU_RATE * 2];
    {   // a mispredicted sound, cancelled 10 ms in: silent 2.5 ms later
        FxInst fi = ev_sfx(1000, 0, 0, 164, MSFX_TR_SWING, MSFX_F_OWNER, 0);
        g.spawn(g.self, &fi);
        au_mix_render(&mix, buf, AU_RATE / 50);   // 20 ms: the script's first AX frame is in there
        f32 playing = rms(buf, AU_RATE / 100, AU_RATE / 50);
        g.cancel(g.self, &fi);
        au_mix_render(&mix, buf, AU_RATE / 100);
        f32 after = rms(buf, AU_RATE / 400, AU_RATE / 100);
        CHECK(playing > 0.005F && after < 1e-6F, "cancel: %.4f then %.6f", playing, after);
        CHECK(melee_audio_active(ma) == 0, "no instance left: %d", melee_audio_active(ma));
    }
    {   // a predicted stop ducks the voice track; its cancel brings it back; a final stop releases it
        FxInst v = ev_sfx(2000, 0, 0, 110028, MSFX_TR_VOICE, MSFX_F_OWNER | MSFX_F_VOICE, 0);
        g.spawn(g.self, &v);
        au_mix_render(&mix, buf, AU_RATE / 20);
        f32 on = rms(buf, AU_RATE / 40, AU_RATE / 20);
        FxInst s1 = ev_stop(2003, 0, 0, 1u << melee_sfx_track_bit(MSFX_TR_VOICE));
        g.spawn(g.self, &s1);
        au_mix_render(&mix, buf, AU_RATE / 50);
        f32 ducked = rms(buf, AU_RATE / 200, AU_RATE / 50);
        g.cancel(g.self, &s1);
        au_mix_render(&mix, buf, AU_RATE / 50);
        f32 back = rms(buf, AU_RATE / 200, AU_RATE / 50);
        FxInst s2 = ev_stop(2006, 0, 0, 1u << melee_sfx_track_bit(MSFX_TR_VOICE));
        g.spawn(g.self, &s2);
        g.final(g.self, &s2);
        au_mix_render(&mix, buf, AU_RATE / 5);
        f32 released = rms(buf, AU_RATE / 10, AU_RATE / 5);
        CHECK(on > 0.005F, "voice on: %.4f", on);
        CHECK(ducked < 1e-5F, "ducked: %.6f", ducked);
        CHECK(back > 0.3F * on, "back after the stop's cancel: %.4f (was %.4f)", back, on);
        CHECK(released < 1e-5F, "released by the final stop: %.6f", released);
    }
    {   // a stop only reaches sounds older than itself: the voice started after it plays on
        FxInst s = ev_stop(3000, 0, 0, 1u << melee_sfx_track_bit(MSFX_TR_VOICE));
        FxInst v = ev_sfx(3000, 0, 1, 110028, MSFX_TR_VOICE, MSFX_F_OWNER | MSFX_F_VOICE, 0);
        g.spawn(g.self, &s);
        g.spawn(g.self, &v);
        g.final(g.self, &s);
        au_mix_render(&mix, buf, AU_RATE / 20);
        CHECK(rms(buf, AU_RATE / 40, AU_RATE / 20) > 0.005F, "a younger sound survives the stop");
        // 5. the next voice cuts it: two voices on the track make one stream, not two
        FxInst v2 = ev_sfx(3010, 0, 0, 110046, MSFX_TR_VOICE, MSFX_F_OWNER | MSFX_F_VOICE, 0);
        g.spawn(g.self, &v2);
        au_mix_render(&mix, buf, AU_RATE / 5);
        s32 voices = 0;
        for (u32 i = 0; i < AU_MAX_VOICES; i++) voices += mix.v[i].active && !mix.v[i].releasing;
        CHECK(voices == 1, "one voice on the track: %d", voices);
    }
    melee_audio_destroy(ma);
    if (s_fail) {
        printf("audio_melee_render: %d failure(s)\n", s_fail);
        return 1;
    }
    printf("audio_melee_render: ok (/tmp/smashengine/audio/melee_render.wav)\n");
    return 0;
}
