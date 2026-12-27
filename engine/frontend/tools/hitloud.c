// hitloud — every game's common hit sounds, rendered alone through its own adapter and the shared mixer (offline, nothing
// audible), measured: peak and RMS by game, kind and level. The numbers behind the per-game hit levels of a mixed match
// (app/audio.c kHitLevel; research/crossgame.md §2.13 "Loudness").
//
//   hitloud [--wav DIR]      (a game whose files aren't here is skipped; the paths are the usual $SSB64_ROM, $MELEE_ISO,
//                             $BRAWL_ISO, $SM4SH_WUA / $SM4SH_IMG, $ULT_ARC)
//
// Each sound is one event as its game's sim emits it (the hit sounds of ssb64_sound.c, melee_sound.c, brawl_sound.c,
// sm4sh_sound.c, ult_sound.c), on a fresh mixer at unity buses, rendered for 1.5 s. RMS is over the sound's first 250 ms (its
// body: what a hit sounds like against the music; the tails differ a lot and say little about loudness), the K-weighted loudness over its
// first 400 ms (the gain table's measure: au_lufs.h), peak over all of it. The means are over the levels S, M and L (SSB64 and Melee have no LL).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_game.h"
#include "au_lufs.h"
#include "au_mix.h"
#include "au_wav.h"
#include "brawl_audio.h"
#include "brawl_game.h"
#include "brawl_sound.h"
#include "melee_audio.h"
#include "melee_game.h"
#include "melee_sound.h"
#include "sm4sh_audio.h"
#include "sm4sh_game.h"
#include "sm4sh_sound.h"
#include "ssb64_audio.h"
#include "ssb64_rom.h"
#include "ssb64_sound.h"
#include "ult_audio.h"
#include "ult_game.h"
#include "ult_sound.h"

#define LEN (AU_RATE * 3 / 2)
static f32 s_buf[LEN * 2];

// One sound: the kind's name, the level, and the event's kind and words
typedef struct Snd { const char *kind; u32 level; u32 ev; u32 n; u32 a[8]; } Snd;

static const char *s_wav;

static void measure(const char *game, AuMixer *mix, AuGame *g, GameId id, const Snd *s, f64 *sum_db, u32 *count)
{
    FxInst fi;
    memset(&fi, 0, sizeof fi);
    fi.alive = fi.confirmed = 1;
    fi.ev.game = id;
    fi.ev.kind = s->ev;
    fi.ev.nargs = s->n;
    fi.ev.entity = -1;
    memcpy(fi.ev.args, s->a, sizeof s->a);
    if (!g->want || !g->want(g->self, &fi.ev)) {
        printf("%-9s %-9s %u  (not wanted)\n", game, s->kind, s->level);
        return;
    }
    g->spawn(g->self, &fi);
    for (u32 at = 0; at < LEN; at += AU_RATE / 60) au_mix_render(mix, s_buf + 2 * at, AU_RATE / 60);
    f32 peak = 0.0F;
    f64 e = 0.0;
    const u32 body = AU_RATE / 4;
    for (u32 i = 0; i < 2 * LEN; i++) {
        const f32 x = fabsf(s_buf[i]);
        if (x > peak) peak = x;
        if (i < 2 * body) e += (f64)s_buf[i] * s_buf[i];
    }
    const f64 rms = sqrt(e / (2.0 * body));
    if (peak <= 0.0F) {
        printf("%-9s %-9s %u  silent\n", game, s->kind, s->level);
        return;
    }
    // the loudness of its first 400 ms (BS.1770's K-weighted gating block; au_lufs.h)
    const f32 lufs = au_lufs_f32(s_buf, AU_RATE * 2 / 5, 2, AU_RATE, NULL);
    printf("%-9s %-9s %u  peak %6.1f dBFS  rms(250 ms) %6.1f dBFS  loudness(400 ms) %6.1f LUFS\n", game, s->kind, s->level, 20.0 * log10((double)peak),
           20.0 * log10(rms), (double)lufs);
    *sum_db += lufs;
    (*count)++;
    if (s_wav) {
        char path[512];
        snprintf(path, sizeof path, "%s/%s_%s_%u.wav", s_wav, game, s->kind, s->level);
        au_wav_write_f32(path, s_buf, LEN, 2, AU_RATE);
    }
}

static void run(const char *game, AuMixer *mix, AuGame g, GameId id, const Snd *s, u32 n)
{
    f64 sum = 0.0;
    u32 count = 0;
    for (u32 i = 0; i < n; i++) measure(game, mix, &g, id, &s[i], &sum, &count);
    if (count) printf("%-9s mean loudness over %u sounds: %.1f LUFS\n\n", game, count, sum / count);
    if (g.destroy) g.destroy(g.self);
}

static AuSetup plain_setup(void)
{
    AuSetup st;
    memset(&st, 0, sizeof st);
    st.stage = -1;
    for (int i = 0; i < AU_SETUP_FIGHTERS; i++) st.fighter_kinds[i] = -1;
    return st;
}

static const char *env(const char *k) { return getenv(k) && *getenv(k) ? getenv(k) : NULL; }

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--wav") && i + 1 < argc) s_wav = argv[++i];
    char err[256];
    static AuMixer mix;

    // SSB64: dFTMainHitCollisionFGMs (ssb64_sound.c kHitFGM): punch, kick, slash, shock, burn
    if (env("SSB64_ROM") && !ssb64_rom_open(env("SSB64_ROM"), err, sizeof err)) {
        au_mix_init(&mix);
        AuSetup st = plain_setup();
        Ssb64Audio *a = ssb64_audio_create(&mix, &st);
        static const struct { const char *k; u16 id[3]; } kRows[] = {
            { "punch", { 40, 38, 37 } }, { "kick", { 34, 32, 31 } }, { "slash", { 263, 262, 261 } }, { "electric", { 24, 23, 22 } }, { "fire", { 28, 27, 25 } },
        };
        Snd s[15];
        u32 n = 0;
        for (u32 r = 0; r < 5; r++)
            for (u32 l = 0; l < 3; l++)
                s[n++] = (Snd){ kRows[r].k, l, SSB64_EV_SFX, SSB64_SFX_NARGS, { kRows[r].id[l], SSB64_SLOT_NONE, SSB64_SFX_F_HIT, SSB64_BALANCE_NONE } };
        if (a) run("ssb64", &mix, ssb64_audio_game(a), SM_GAME_SSB64, s, n);
    } else {
        printf("ssb64: skipped (no ROM)\n");
    }

    // Melee: lbColl_803B9880 (melee_sound.c kHit): punch, kick, slash, electric, fire
    if (env("MELEE_ISO") && !melee_open(env("MELEE_ISO"), err, sizeof err)) {
        au_mix_init(&mix);
        MeleeAudioSetup st = { NULL, { -1, -1, -1, -1, -1, -1, -1, -1 }, 0 };
        MeleeAudio *a = melee_audio_create(&mix, &st);
        static const struct { const char *k; u16 id[3]; } kRows[] = {
            { "punch", { 0x5B, 0x5A, 0x59 } }, { "kick", { 0x58, 0x57, 0x56 } }, { "slash", { 0x6F, 0x70, 0x71 } }, { "electric", { 0x62, 0x63, 0x64 } }, { "fire", { 0x65, 0x66, 0x67 } },
        };
        Snd s[15];
        u32 n = 0;
        for (u32 r = 0; r < 5; r++)
            for (u32 l = 0; l < 3; l++) s[n++] = (Snd){ kRows[r].k, l, MELEE_EV_SFX, MSFX_NARGS, { kRows[r].id[l], 0x7F, 0x40, 0, 0, MSFX_F_HIT, 0, 0 } };
        if (a) run("melee", &mix, melee_audio_game(a), SM_GAME_MELEE, s, n);
    } else {
        printf("melee: skipped (no disc)\n");
    }

    // Brawl: playDamageSE's rows (brawl_audio.c hit_table): types 1 punch, 2 kick, 3 sword, 7 electric, 8 fire; levels 0..2
    if (env("BRAWL_ISO") && !brawl_open(env("BRAWL_ISO"), err, sizeof err)) {
        au_mix_init(&mix);
        AuSetup st = plain_setup();
        BrawlAudio *a = brawl_audio_create(&mix, &st);
        static const struct { const char *k; u32 type; } kRows[] = { { "punch", 1 }, { "kick", 2 }, { "slash", 3 }, { "electric", 7 }, { "fire", 8 } };
        Snd s[20];
        u32 n = 0;
        for (u32 r = 0; r < 5; r++)
            for (u32 l = 0; l < 3; l++) s[n++] = (Snd){ kRows[r].k, l, BRAWL_EV_HIT_SFX, 5, { kRows[r].type, l, (u32)-1, kRows[r].type << 9 | l << 6, 0 } };
        if (a) run("brawl", &mix, brawl_audio_game(a), SM_GAME_BRAWL, s, n);
    } else {
        printf("brawl: skipped (no disc)\n");
    }

    // Smash 4 and Ultimate: COLLISION_SOUND_ATTR_* 1 punch, 2 kick, 3 cut, 7 electric, 8 fire; ATTACK_SOUND_LEVEL_S .. L
    const char *img = env("SM4SH_WUA") ? env("SM4SH_WUA") : env("SM4SH_IMG");
    if (img && !sm4sh_open(img, err, sizeof err)) {
        au_mix_init(&mix);
        AuSetup st = plain_setup();
        Sm4shAudio *a = sm4sh_audio_create(&mix, &st);
        static const struct { const char *k; u32 type; } kRows[] = { { "punch", 1 }, { "kick", 2 }, { "slash", 3 }, { "electric", 7 }, { "fire", 8 } };
        Snd s[20];
        u32 n = 0;
        for (u32 r = 0; r < 5; r++)
            for (u32 l = 0; l < 3; l++) s[n++] = (Snd){ kRows[r].k, l, S4_EV_HIT_SE, 4, { kRows[r].type, l, (u32)-1, 0 } };
        if (a) run("sm4sh", &mix, sm4sh_audio_game(a), SM_GAME_SM4SH, s, n);
    } else {
        printf("sm4sh: skipped (no image)\n");
    }
    if (env("ULT_ARC") && !ult_open(env("ULT_ARC"), NULL, NULL, err, sizeof err)) {
        au_mix_init(&mix);
        AuSetup st = plain_setup();
        UltAudio *a = ult_audio_create(&mix, &st);
        static const struct { const char *k; u32 attr; } kRows[] = { { "punch", 1 }, { "kick", 2 }, { "slash", 3 }, { "electric", 7 }, { "fire", 8 } };
        Snd s[20];
        u32 n = 0;
        for (u32 r = 0; r < 5; r++)
            for (u32 l = 0; l < 3; l++) s[n++] = (Snd){ kRows[r].k, l, ULT_EV_HIT_SE, 4, { kRows[r].attr, l, (u32)-1, 0 } };
        if (a) run("ultimate", &mix, ult_audio_game(a), SM_GAME_ULTIMATE, s, n);
    } else {
        printf("ultimate: skipped (no data.arc)\n");
    }
    return 0;
}
