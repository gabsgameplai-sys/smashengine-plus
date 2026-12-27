// sm4sh_audio_music.c — Smash 4's stage music (see sm4sh_audio_music.h).
//
// The chain (claims sm4sh.audio.mymusic, sm4sh.audio.bgm-file):
//   - sound/config/bgm_mymusic.mmb (tier 4: Sm4shExplorer Sm4shMusic MyMusicFile.cs; little-endian):
//     "MMB", u32 at 4, u32 n at 8, n u32 offsets, 0x20 bytes, then per My Music list at its offset: u32 count,
//     count x 0x3C {s32 BGM id, s16 index, s16 sub-index, s32 rarity (the pick's weight), ...}. The list of
//     a stage is its My Music index (BGMStageDB.cs: BattleField_f 0, End_f 2). Entries with a sub-index
//     >= 0 are an index's variants (not picked here).
//   - sound/config/bgm_property.mpb (PropertyFile.cs): "MPB", u32, u32 n, n u32 offsets (0xFFFFFFFF none)
//     from the table's end, each 0x74 bytes {char title[0x3C], s32 x 8, s32 loop start / end ms, loop start
//     / end sample, duration ms, total samples}.
//   - the song's file: content/sound/bgm/snd_bgm_<title>.nus3bank on the image (the update's first). The
//     titles aren't in the game's data (the MPB's are empty; Sm4shExplorer carries a hand table), so the
//     file is the one whose IDSP has the entry's total samples: every BGM bank's header is read, which
//     identifies each list entry of the two legal stages uniquely.
// The pick: the list's rarity weights, rolled once from the stage's name (the game's own roll isn't
// reproduced: divergence sm4sh.audio.bgm-pick). The song loops as its IDSP says.
#include "sm4sh_audio_music.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_idsp.h"
#include "sm4sh_audio_data.h"
#include "sm4sh_disc.h"
#include "sm4sh_fs.h"
#include "sm4sh_game.h"
#include "sm_lock.h"

#define MUSIC_LEVEL 0.40F   // the songs are mastered near full scale; the game plays them under the effects

struct Sm4shMusic {
    char name[128];
    u8 *file;
    u32 size;
    Sm4shBank bk;
    AuIdspStream st;
};

static u32 le32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }

// A stage's My Music list (claim sm4sh.audio.mymusic-stages: Battlefield and Final Destination from Sm4shExplorer's
// BGMStageDB, the others matched by content, tier 4). An Omega form ("end/<Name>") plays its stage's list, keyed by
// <Name>: there is no Omega list of its own (claim sm4sh.audio.omega-music).
static const struct { const char *stage; u32 list; } kStageList[] = {
    { "BattleField_f", 0 }, { "End_f", 2 }, { "MarioU", 3 }, { "Galaxy", 4 }, { "XDolpic", 5 }, { "MarioKart", 6 },
    { "XKart", 7 }, { "XMansion", 8 }, { "DKReturns", 9 }, { "64Jungle", 10 }, { "Skyward", 11 }, { "XOldin", 12 },
    { "DxShrine", 13 }, { "Metroid", 14 }, { "XNorfair", 15 }, { "XFzero", 16 }, { "YoshiU", 17 }, { "DxYorster", 18 },
    { "Cave", 19 }, { "XHalberd", 20 }, { "Assault", 21 }, { "XStarfox", 22 }, { "Kalos", 23 }, { "XStadium", 24 },
    { "DxOnett", 25 }, { "Colloseum_f", 26 }, { "XEmblem", 27 }, { "Gw3", 28 }, { "Angeland", 29 }, { "XPalutena", 30 },
    { "Gamer", 31 }, { "PikminU", 32 }, { "Village2", 33 }, { "XVillage", 34 }, { "WiiFit", 35 }, { "PunchOut", 36 },
    { "PunchOut2", 37 }, { "XenoBlade", 38 }, { "DuckHunt", 39 }, { "XDonkey", 40 }, { "Wrecking", 41 },
    { "Pilotwings", 42 }, { "Wufu", 43 }, { "Windyhill", 44 }, { "Wily", 45 }, { "Pacland", 46 }, { "Miiverse", 85 },
    { "StreetFighter_f", 86 }, { "Pupupuland64_f", 87 }, { "PeachCastle64_f", 88 }, { "Hyrule64_f", 89 },
    { "XPirates_f", 90 }, { "MarioMaker_f", 91 }, { "Midgar_f", 92 }, { "Umbra_f", 93 },
};

// The list's pick: a BGM id, -1 none.
static s32 pick_bgm(const u8 *m, u32 n, u32 list, u32 roll)
{
    if (n < 12 || memcmp(m, "MMB", 3)) return -1;
    u32 count = le32(m + 8);
    if (list >= count || 12 + 4 * (u64)count > n) return -1;
    u32 start = 12 + 4 * count + 0x20, o = start + le32(m + 12 + 4 * list);
    if ((u64)o + 4 > n) return -1;
    u32 k = le32(m + o), total = 0;
    for (u32 j = 0; j < k && (u64)o + 4 + 0x3C * (j + 1) <= n; j++) {
        const u8 *e = m + o + 4 + 0x3C * j;
        if ((s16)(e[6] | e[7] << 8) < 0) total += le32(e + 8);
    }
    if (!total) return -1;
    u32 r = roll % total;
    for (u32 j = 0; j < k && (u64)o + 4 + 0x3C * (j + 1) <= n; j++) {
        const u8 *e = m + o + 4 + 0x3C * j;
        if ((s16)(e[6] | e[7] << 8) >= 0) continue;
        u32 w = le32(e + 8);
        if (r < w) return (s32)le32(e);
        r -= w;
    }
    return -1;
}

// The BGM id's total samples (bgm_property.mpb), 0 if absent.
static u32 bgm_samples(const u8 *p, u32 n, s32 id)
{
    if (n < 12 || memcmp(p, "MPB", 3) || id < 0) return 0;
    u32 count = le32(p + 8);
    if ((u32)id >= count || 12 + 4 * (u64)count > n) return 0;
    u32 off = le32(p + 12 + 4 * (u32)id);
    u32 e = 12 + 4 * count + off;
    if (off == 0xFFFFFFFFu || (u64)e + 0x74 > n) return 0;
    return le32(p + e + 0x70);
}

typedef struct Find {
    Sm4shDisc *d;
    Sm4shTitle title;
    u32 samples;
    char path[160];
    const char *name;   // a song chosen by name: the bank whose file is snd_bgm_<name>.nus3bank (samples unused)
} Find;

// A BGM bank whose first IDSP has the samples (its header only: the first 128 KB hold it), or the named one.
static void find_walk(const char *path, u64 size, bool is_dir, void *user)
{
    Find *f = user;
    if (f->path[0] || is_dir || !strstr(path, "sound/bgm/snd_bgm_") || !strstr(path, ".nus3bank")) return;
    if (f->name) {
        const char *b = strstr(path, "sound/bgm/snd_bgm_") + strlen("sound/bgm/snd_bgm_");
        size_t l = strlen(f->name);
        if (!strncmp(b, f->name, l) && !strcmp(b + l, ".nus3bank")) snprintf(f->path, sizeof f->path, "%s", path);
        return;
    }
    u64 n = size < 0x20000 ? size : 0x20000;
    u8 *b = malloc(n);
    if (b && sm4sh_disc_tread(f->d, f->title, path, 0, b, n))
        for (u64 o = 0; o + 0x30 < n; o += 4)
            if (!memcmp(b + o, "IDSP", 4)) {
                u32 s = (u32)b[o + 16] << 24 | (u32)b[o + 17] << 16 | (u32)b[o + 18] << 8 | b[o + 19];
                if (s == f->samples) snprintf(f->path, sizeof f->path, "%s", path);
                break;
            }
    free(b);
}

static u32 song_read(void *user, s16 *out, u32 frames)
{
    Sm4shMusic *m = user;
    return au_idsp_stream_read(&m->st, out, frames);
}

Sm4shMusic *sm4sh_music_start_song(AuMixer *mix, const char *stage, const char *song)
{
    Sm4shFs *fs = sm4sh_loader_fs();
    Sm4shDisc *d = sm4sh_loader_disc();
    s32 list = -1;
    for (u32 i = 0; i < sizeof kStageList / sizeof *kStageList; i++)
        if (stage && !strcmp(stage + (!strncmp(stage, "end/", 4) ? 4 : 0), kStageList[i].stage)) list = (s32)kStageList[i].list;
    if (!fs || !d || (list < 0 && !song)) return NULL;
    u32 mn = 0, pn = 0;
    u8 *mm = NULL, *mp = NULL;
    sm_lock(SM_GAME_SM4SH);
    s32 bgm = -1;
    Find f = { d, SM4SH_TITLE_UPDATE, 0, "", song };
    if (!song) {
        mm = sm4sh_fs_read(fs, "sound/config/bgm_mymusic.mmb", &mn);
        mp = sm4sh_fs_read(fs, "sound/config/bgm_property.mpb", &pn);
        u32 roll = 0;
        for (const char *c = stage; *c; c++) roll = roll * 31u + (u8)*c;
        bgm = mm ? pick_bgm(mm, mn, (u32)list, roll * 2654435761u) : -1;
        f.samples = mp ? bgm_samples(mp, pn, bgm) : 0;
    }
    if (f.samples || song) {
        if (sm4sh_disc_has_title(d, SM4SH_TITLE_UPDATE)) sm4sh_disc_twalk(d, SM4SH_TITLE_UPDATE, find_walk, &f);
        if (!f.path[0]) {
            f.title = SM4SH_TITLE_GAME;
            sm4sh_disc_twalk(d, SM4SH_TITLE_GAME, find_walk, &f);
        }
    }
    Sm4shMusic *m = NULL;
    u64 size = 0;
    u8 *file = f.path[0] ? sm4sh_disc_tread_all(d, f.title, f.path, &size) : NULL;
    sm_unlock(SM_GAME_SM4SH);
    free(mm);
    free(mp);
    if (!file) {
        fprintf(stderr, "sm4sh audio: no song for %s (%s %d)\n", stage ? stage : "?", song ? song : "BGM", (int)bgm);
        return NULL;
    }
    m = calloc(1, sizeof *m);
    m->file = file;
    m->size = (u32)size;
    AuIdsp h;
    if (!sm4sh_nus3bank_parse(file, m->size, &m->bk) || !m->bk.ntones || !m->bk.tone[0].size ||
        !au_idsp_parse(file + m->bk.tone[0].off, m->bk.tone[0].size, &h)) {
        fprintf(stderr, "sm4sh audio: %s isn't a song bank\n", f.path);
        sm4sh_music_free(m);
        return NULL;
    }
    const char *base = strrchr(f.path, '/');
    snprintf(m->name, sizeof m->name, "%s", base ? base + 1 : f.path);
    au_idsp_stream_init(&m->st, &h);
    AuStream s = { m, h.rate, song_read };
    au_music_play(mix, &s, MUSIC_LEVEL, AU_RATE / 20);
    return m;
}

const char *sm4sh_music_name(const Sm4shMusic *m) { return m ? m->name : ""; }

// A fresh reader of the bank's song (its first tone's IDSP), unlooped, over the caller's copy (au_musnorm.h).
typedef struct Measure {
    Sm4shBank bk;
    AuIdspStream st;
} Measure;

static u32 measure_read(void *user, s16 *out, u32 frames) { return au_idsp_stream_read(&((Measure *)user)->st, out, frames); }

static void *measure_open(const u8 *b, size_t n, AuStream *s)
{
    Measure *ms = calloc(1, sizeof *ms);
    AuIdsp h;
    if (!ms || n > 0xFFFFFFFFu || !sm4sh_nus3bank_parse(b, (u32)n, &ms->bk) || !ms->bk.ntones || !ms->bk.tone[0].size ||
        !au_idsp_parse(b + ms->bk.tone[0].off, ms->bk.tone[0].size, &h)) {
        if (ms) sm4sh_nus3bank_free(&ms->bk);
        free(ms);
        return NULL;
    }
    h.loop = false;
    au_idsp_stream_init(&ms->st, &h);
    *s = (AuStream){ ms, h.rate, measure_read };
    return ms;
}

static void measure_close(void *h)
{
    Measure *ms = h;
    sm4sh_nus3bank_free(&ms->bk);
    free(ms);
}

bool sm4sh_music_source(Sm4shMusic *m, const AuMixer *mix, AuMusicSource *out)
{
    if (!m || !m->file || !mix || !mix->music_on || mix->music.user != m) return false;
    *out = (AuMusicSource){ "sm4sh", m->name, sm4sh_source(), m->file, m->size, mix->music_vol, measure_open, measure_close };
    return true;
}

void sm4sh_music_free(Sm4shMusic *m)
{
    if (!m) return;
    sm4sh_nus3bank_free(&m->bk);
    free(m->file);
    free(m);
}
