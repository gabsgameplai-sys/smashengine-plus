// ssb64_audio_music.c — SSB64's music over the N64 sequence player (see ssb64_audio_music.h). Presentation only (audio): never touches a World.
//
// Data (ROM offsets of US 1.0, smashbrothers.us.yaml; src/sys/audio.c syAudioLoadAssets), read through the import cache like the
// effects' sound files (<root>/ssb64/sound/):
//   S1_music.sbk   0xB277B0  159248   ALSeqFile: 47 compressed-MIDI sequences, one per gmMusicID
//   B1_sounds1.ctl 0xB4E5C0   26400   the music bank (43 instruments and a percussion kit, 117 VADPCM waves at 32 kHz)
//   B1_sounds1.tbl 0xB54CE0 1141104   its wave data
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "n64seq.h"
#include "sm_cache.h"
#include "sm_lock.h"
#include "ssb64_audio_music.h"
#include "ssb64_rom.h"

enum { F_SBK, F_CTL, F_TBL, F_COUNT };
static const struct { const char *name; u32 off, size; } kFiles[F_COUNT] = {
    { "S1_music.sbk", 0xB277B0u, 159248u },
    { "B1_sounds1.ctl", 0xB4E5C0u, 26400u },
    { "B1_sounds1.tbl", 0xB54CE0u, 1141104u },
};

// A match plays the BGM at 0x7800 of the player's 0x7FFF (scvsbattle.c: syAudioSetBGMVolume(0, 0x7800)).
#define MATCH_VOLUME 0x7800u

// The names, gmMusicID order (src/gm/gmsound.h).
static const char *const kBgmName[SSB64_BGM_COUNT] = {
    "Dream Land", "Planet Zebes", "Mushroom Kingdom", "Mushroom Kingdom (hurry)", "Sector Z", "Kongo Jungle", "Peach's Castle", "Saffron City",
    "Yoshi's Island", "Hyrule Castle", "Character Select", "Default Victory", "Mario Victory", "Samus Victory", "Donkey Kong Victory",
    "Kirby Victory", "Fox Victory", "Ness Victory", "Yoshi Victory", "Captain Falcon Victory", "Pokemon Victory", "Link Victory", "VS Results",
    "Master Hand Stage", "Master Hand Appears", "Final Destination", "Bonus Stage", "Stage Cleared", "Bonus Stage Cleared", "Game Cleared",
    "Bonus Stage Failed", "Continue", "Game Over", "Opening", "How to Play", "1P Stage Cards", "Duel Zone", "Meta Crystal", "Ending", "Credits",
    "Secret Found", "Challenger Approaching", "Training Mode", "Data", "Main Menu", "Hammer", "Star",
};

// The ids the victory table (data/victory/themes.toml) and the picks use: the decomp's names without nSYAudioBGM.
static const char *const kBgmId[SSB64_BGM_COUNT] = {
    "Pupupu", "Zebes", "Inishie", "InishieHurry", "Sector", "Jungle", "Castle", "Yamabuki", "Yoster", "Hyrule", "BattleSelect", "WinDefault",
    "WinMario", "WinMetroid", "WinDonkey", "WinKirby", "WinFox", "WinMother", "WinYoshi", "WinFZero", "WinPMonsters", "WinZelda", "Results",
    "BossStage", "BossEntry", "Last", "1PBonusStage", "1PStageClear", "1PBonusStageClear", "1PGameClear", "1PBonusStageFailure",
    "1PGameEndChoice", "1PGameOver", "Opening", "Explain", "1PIntro", "Zako", "Metal", "Ending", "Staffroll", "Message", "1PChallenger",
    "TrainingMode", "Data", "ModeSelect", "Hammer", "Star",
};

s32 ssb64_bgm_by_name(const char *song)
{
    if (!song || !*song) return -1;
    char *end;
    long v = strtol(song, &end, 10);
    if (!*end && end != song) return v >= 0 && v < SSB64_BGM_COUNT ? (s32)v : -1;   // a number
    for (s32 i = 0; i < SSB64_BGM_COUNT; i++)
        if (!strcmp(song, kBgmId[i]) || !strcmp(song, kBgmName[i])) return i;
    return -1;
}

// GRKind (src/gr/grdef.h) -> the map's bgm_id (relocData/2xx_GR*Map.c)
s32 ssb64_bgm_for_stage(s32 gkind)
{
    static const s8 kStage[] = {
        SSB64_BGM_CASTLE,      // 0 nGRKindCastle
        SSB64_BGM_SECTOR,      // 1 Sector Z
        SSB64_BGM_JUNGLE,      // 2 Kongo Jungle
        SSB64_BGM_ZEBES,       // 3 Planet Zebes
        SSB64_BGM_HYRULE,      // 4 Hyrule Castle
        SSB64_BGM_YOSTER,      // 5 Yoshi's Island
        SSB64_BGM_PUPUPU,      // 6 Dream Land
        SSB64_BGM_YAMABUKI,    // 7 Saffron City
        SSB64_BGM_INISHIE,     // 8 Mushroom Kingdom
        SSB64_BGM_PUPUPU,      // 9 Beta Dream Land
        SSB64_BGM_PUPUPU,      // 10 Test Stage
        SSB64_BGM_EXPLAIN,     // 11 How to Play
        SSB64_BGM_YOSTER,      // 12 Small Yoshi's Island
        SSB64_BGM_METAL,       // 13 Meta Crystal
        SSB64_BGM_ZAKO,        // 14 Duel Zone
        SSB64_BGM_1P_BONUS_STAGE,   // 15 Race to the Finish
        SSB64_BGM_BOSS_ENTRY,  // 16 Final Destination (GRLastMap: bgm_id = BossEntry)
    };
    if (gkind >= 0 && gkind < (s32)(sizeof kStage / sizeof kStage[0])) return kStage[gkind];
    if (gkind >= 17 && gkind <= 40) return SSB64_BGM_1P_BONUS_STAGE;   // the target tests and platform stages
    return -1;
}

// nFTKind: Mario 0, Fox 1, Donkey Kong 2, Samus 3, Luigi 4, Link 5, Yoshi 6, Captain Falcon 7, Kirby 8, Pikachu 9, Jigglypuff 10, Ness 11
s32 ssb64_bgm_win(s32 kind)
{
    switch (kind) {
    case 0: case 4: return SSB64_BGM_WIN_MARIO;
    case 1: return SSB64_BGM_WIN_FOX;
    case 2: return SSB64_BGM_WIN_DONKEY;
    case 3: return SSB64_BGM_WIN_METROID;
    case 5: return SSB64_BGM_WIN_ZELDA;
    case 6: return SSB64_BGM_WIN_YOSTER;
    case 7: return SSB64_BGM_WIN_FZERO;
    case 9: case 10: return SSB64_BGM_WIN_PMONSTERS;
    case 8: return SSB64_BGM_WIN_KIRBY;
    case 11: return SSB64_BGM_WIN_MOTHER;
    default: return SSB64_BGM_WIN_DEFAULT;
    }
}

// --- the data ------------------------------------------------------------------------------------------

struct Ssb64Music {
    AuMixer *mix;
    u8 *file[F_COUNT];
    u32 size[F_COUNT];
    bool tried, ok;
    N64Bank *bank;
    N64Seq *seq;
    s32 id;
    bool mine;           // the mixer's music stream is ours
    bool started;
    u8 *blob;            // the playing track for the loudness measure: header, ctl, tbl, the sequence
    size_t blob_size;
    char key[32];
    f32 level;
};

static bool build_file(void *user, SmWriter *out, char *err, size_t errlen)
{
    u32 k = (u32)(uintptr_t)user;
    u8 *b = malloc(kFiles[k].size);
    sm_lock(SM_GAME_SSB64);
    bool ok = b && ssb64_rom_read(kFiles[k].off, kFiles[k].size, b);
    sm_unlock(SM_GAME_SSB64);
    if (!ok) {
        free(b);
        snprintf(err, errlen, "%s not in the ROM (yet)", kFiles[k].name);
        return false;
    }
    sm_put_bytes(out, b, kFiles[k].size);
    free(b);
    return true;
}

static u8 *load(u32 k, u32 *size)
{
    SmCacheKey key = { "ssb64", "sound", kFiles[k].name, ssb64_rom_source(), 1 };
    u8 *b = NULL;
    size_t n = 0;
    char err[128];
    if (!sm_cache_get_or_build(&key, build_file, (void *)(uintptr_t)k, &b, &n, NULL, err, sizeof err)) return NULL;
    if (n != kFiles[k].size) {
        free(b);
        return NULL;
    }
    *size = (u32)n;
    return b;
}

Ssb64Music *ssb64_music_new(AuMixer *mix)
{
    Ssb64Music *m = calloc(1, sizeof *m);
    if (m) m->mix = mix, m->id = -1;
    return m;
}

static void detach(Ssb64Music *m)
{
    if (m->mine && m->mix) {
        m->mix->music.read = NULL;   // our stream goes with us
        m->mix->music_on = false;
    }
    m->mine = false;
}

void ssb64_music_free(Ssb64Music *m)
{
    if (!m) return;
    detach(m);
    n64seq_free(m->seq);
    n64bank_free(m->bank);
    for (u32 k = 0; k < F_COUNT; k++) free(m->file[k]);
    free(m->blob);
    free(m);
}

static bool ensure(Ssb64Music *m)
{
    if (m->tried) return m->ok;
    m->tried = true;
    bool ok = true;
    for (u32 k = 0; k < F_COUNT && ok; k++) ok = (m->file[k] = load(k, &m->size[k])) != NULL;
    if (ok) ok = n64sbk_count(m->file[F_SBK], m->size[F_SBK]) == SSB64_BGM_COUNT;
    if (ok) ok = (m->bank = n64bank_new(m->file[F_CTL], m->size[F_CTL], m->file[F_TBL], m->size[F_TBL])) != NULL;
    if (!ok) fprintf(stderr, "ssb64 audio: the music data can't be read; SSB64's music stays silent\n");
    m->ok = ok;
    return ok;
}

// the mixer's pull: stereo s16 at 32 kHz
static u32 stream_read(void *user, s16 *out, u32 frames)
{
    Ssb64Music *m = user;
    return m->seq ? n64seq_render(m->seq, out, frames) : 0;
}

bool ssb64_music_play(Ssb64Music *m, s32 bgm, f32 level)
{
    if (!m || bgm < 0 || bgm >= SSB64_BGM_COUNT || !ensure(m)) return false;
    u32 off, len;
    if (!n64sbk_seq(m->file[F_SBK], m->size[F_SBK], (u32)bgm, &off, &len)) return false;
    N64SeqConfig cfg = { 0, 0, MATCH_VOLUME, true, 0.0F, 0.0F };
    N64Seq *seq = n64seq_new(m->bank, m->file[F_SBK] + off, len, &cfg);
    if (!seq) return false;
    detach(m);
    n64seq_free(m->seq);
    m->seq = seq;
    m->id = bgm;
    m->started = true;
    m->level = level > 0.0F ? level : 1.0F;
    // the track as the loudness measure will read it: a packed copy (header, bank, sequence)
    free(m->blob);
    m->blob_size = 12 + (size_t)m->size[F_CTL] + m->size[F_TBL] + len;
    m->blob = malloc(m->blob_size);
    if (m->blob) {
        u32 hdr[3] = { m->size[F_CTL], m->size[F_TBL], len };
        memcpy(m->blob, hdr, 12);
        memcpy(m->blob + 12, m->file[F_CTL], m->size[F_CTL]);
        memcpy(m->blob + 12 + m->size[F_CTL], m->file[F_TBL], m->size[F_TBL]);
        memcpy(m->blob + 12 + m->size[F_CTL] + m->size[F_TBL], m->file[F_SBK] + off, len);
    }
    snprintf(m->key, sizeof m->key, "bgm%d", bgm);
    AuStream s = { m, N64SEQ_RATE, stream_read };
    au_music_play(m->mix, &s, m->level, AU_RATE / 20);
    m->mine = true;
    return true;
}

bool ssb64_music_stopped(const Ssb64Music *m) { return m && m->started && (!m->seq || n64seq_stopped(m->seq)); }

s32 ssb64_music_id(const Ssb64Music *m) { return m && m->started ? m->id : -1; }

// --- the loudness measure (au_musnorm.h): a fresh player over the packed copy --------------------------------

typedef struct NormDec {
    N64Bank *bank;
    N64Seq *seq;
} NormDec;

static u32 norm_read(void *user, s16 *out, u32 frames)
{
    NormDec *d = user;
    return n64seq_render(d->seq, out, frames);
}

static void *norm_open(const u8 *b, size_t n, AuStream *s)
{
    u32 hdr[3];
    if (n < 12) return NULL;
    memcpy(hdr, b, 12);
    if (12 + (u64)hdr[0] + hdr[1] + hdr[2] > n) return NULL;
    NormDec *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    d->bank = n64bank_new(b + 12, hdr[0], b + 12 + hdr[0], hdr[1]);
    N64SeqConfig cfg = { 0, 0, MATCH_VOLUME, true, 0.0F, 0.0F };
    if (d->bank) d->seq = n64seq_new(d->bank, b + 12 + hdr[0] + hdr[1], hdr[2], &cfg);
    if (!d->seq) {
        n64bank_free(d->bank);
        free(d);
        return NULL;
    }
    *s = (AuStream){ d, N64SEQ_RATE, norm_read };
    return d;
}

static void norm_close(void *h)
{
    NormDec *d = h;
    if (!d) return;
    n64seq_free(d->seq);
    n64bank_free(d->bank);
    free(d);
}

bool ssb64_music_source(Ssb64Music *m, AuMusicSource *out)
{
    if (!m || !m->seq || !m->blob || m->id < 0) return false;
    *out = (AuMusicSource){ "ssb64", m->key, ssb64_rom_source(), m->blob, m->blob_size, m->level, norm_open, norm_close };
    return true;
}
