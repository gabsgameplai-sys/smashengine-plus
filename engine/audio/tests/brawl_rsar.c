// audio_brawl_rsar — Brawl's sound data readers (brawl_audio_rsar.h) on the game's own archive:
//
//   audio_brawl_rsar [--iso GAME_FOLDER] (SKIPs, and passes, without the game)
//
// Checks:
//   1. sound/smashbros_sound.brsar parses: its counts (10,348 sounds, 325 groups, 7 players), the
//      players' caps, names (sounds, groups), a wave sound's details and where its file lives;
//   2. four wave sounds decode (RWSD + raw DSP ADPCM) to a reference decode's frame count, sum and hash
//      of channel 0 (/tmp/smashengine/audio2's refdecode.py: a Python prototype written from the format
//      notes, with the DSP formula as vgmstream has it);
//   3. the adapter (brawl_audio.c) finds the same through the import cache, with Mario's Misc Sound
//      Lists (the attack voices, list 2) and the hit sounds by name;
//   4. the stage music: snd_bgm.dat's list 1 is Final Destination's (X05_SYUUTEN), its BRSTM opens and
//      streams, and loops past its end.
#include "sm_imagepath.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_audio.h"
#include "brawl_audio_rsar.h"
#include "brawl_disc.h"
#include "brawl_game.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

static u8 *read_file(const char *path, u32 *size)
{
    return brawl_fs() ? brawl_fs_read(brawl_fs(), path, size) : NULL;
}

// Decode sound `id` straight from the archive's bytes (no cache).
static bool decode(const Brsar *r, const u8 *arc, u32 arc_size, u32 id, BrsarWave *w)
{
    BrsarSound s;
    u32 g, idx, file, off, size, woff, wsize, goff, gsize, gwoff, gwsize, n;
    if (!brsar_sound(r, id, &s) || !brsar_file_pos(r, s.file, 0, &g, &idx)) return false;
    if (!brsar_group(r, g, &goff, &gsize, &gwoff, &gwsize, &n) || !brsar_group_item(r, g, idx, &file, &off, &size, &woff, &wsize))
        return false;
    if ((u64)goff + off + size > arc_size || (u64)gwoff + woff + wsize > arc_size) return false;
    return brsar_rwsd_decode(arc + goff + off, size, arc + gwoff + woff, wsize, s.wsd, w);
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
    u32 arc_size = 0;
    u8 *arc = read_file("sound/smashbros_sound.brsar", &arc_size);
    CHECK(arc && arc_size == 106836224u, "the archive: %u bytes", arc_size);
    if (!arc) return 1;

    // 1. the archive's tables
    Brsar r;
    u32 meta = brsar_meta_size(arc, arc_size);
    u8 *m = malloc(meta);
    memcpy(m, arc, meta);
    CHECK(brsar_parse(&r, m, meta), "RSAR parses");
    CHECK(r.nsounds == 10348 && r.ngroups == 325 && r.nplayers == 7 && r.nfiles == 814, "counts: %u sounds, %u groups, %u players, %u files",
          r.nsounds, r.ngroups, r.nplayers, r.nfiles);
    static const u8 kCap[7] = { 8, 16, 16, 16, 16, 16, 2 };
    for (u32 p = 0; p < 7; p++) CHECK(brsar_player_max(&r, p) == kCap[p], "player %u plays %u at once", p, brsar_player_max(&r, p));
    BrsarSound s;
    CHECK(brsar_sound(&r, 291, &s) && s.name && !strcmp(s.name, "snd_se_mario_jump01") && s.type == BRSAR_WAVE && s.player == 2 &&
              s.volume == 49 && s.wsd == 25 && s.file == 813,
          "sound 291: %s type %u player %u volume %u wsd %d file %u", s.name ? s.name : "?", s.type, s.player, s.volume, s.wsd, s.file);
    CHECK(brsar_find_sound(&r, "snd_se_common_punch_hit_s") == 59, "find by name");
    CHECK(brsar_find_group(&r, "snd_group_chara_fox", true) == 10 && brsar_find_group(&r, "snd_group_joucyu", false) == 0, "groups by name");
    u32 g, idx;
    CHECK(brsar_file_pos(&r, 813, 0, &g, &idx) && g == 1 && idx == 0, "file 813 in group 1 item 0");
    CHECK(brsar_sound(&r, 9981, &s) && s.type == BRSAR_STRM && brsar_file_path(&r, s.file) && !strcmp(brsar_file_path(&r, s.file), "strm/X05.brstm"),
          "Final Destination's stream");

    // 2. decoding against the reference
    static const struct { u32 id, rate, frames; s64 sum; u32 hash; } kRef[] = {
        { 291, 32000, 14710, -23926, 174305886u },      // snd_se_mario_jump01
        { 380, 22050, 5800, -116793, 4145599831u },     // snd_vc_mario_Attack01
        { 59, 32000, 9472, 731894, 2252099854u },       // snd_se_common_punch_hit_s
        { 3159, 24000, 34880, 1131757, 1505158873u },   // snd_se_fox_019
    };
    for (u32 i = 0; i < 4; i++) {
        BrsarWave w;
        bool ok = decode(&r, arc, arc_size, kRef[i].id, &w);
        CHECK(ok, "sound %u decodes", kRef[i].id);
        if (!ok) continue;
        s64 sum = 0;
        u32 h = 0;
        for (u32 k = 0; k < w.frames; k++) {
            s16 v = w.pcm[k * w.channels];
            sum += v;
            h = h * 31u + (u16)v;
        }
        CHECK(w.rate == kRef[i].rate && w.frames == kRef[i].frames && sum == kRef[i].sum && h == kRef[i].hash,
              "sound %u: %u Hz %u frames sum %lld hash %u", kRef[i].id, w.rate, w.frames, (long long)sum, h);
        free(w.pcm);
    }

    // 3. the adapter, through the cache
    static AuMixer mix;
    au_mix_init(&mix);
    AuSetup st;
    memset(&st, 0, sizeof st);
    st.stage = -1;
    st.nfighters = 1;
    st.fighter_kinds[0] = 0;   // Mario
    BrawlAudio *ba = brawl_audio_create(&mix, &st);
    CHECK(ba != NULL, "brawl_audio_create");
    if (ba) {
        u32 frames = 0, rate = 0;
        CHECK(brawl_audio_sound_info(ba, 291, &frames, &rate, NULL) == 1 && frames == 14710 && rate == 32000, "the adapter's 291: %u frames %u Hz",
              frames, rate);
        CHECK(brawl_audio_sound_info(ba, 9981, NULL, NULL, NULL) == 0, "a stream isn't a wave sound");
        s32 v[5];
        for (u32 k = 0; k < 5; k++) v[k] = brawl_audio_voice_id(ba, 0, 2, k);
        CHECK(v[0] == 380 && v[1] == 381 && v[2] == 382 && v[3] == 383 && v[4] == 426, "Mario's attack voices: %d %d %d %d %d", v[0], v[1], v[2],
              v[3], v[4]);
        CHECK(brawl_audio_voice_id(ba, 0, 5, 0) == -1, "Mario's list 5 is empty (-1 entries)");
        CHECK(brawl_audio_hit_id(ba, 1, 0) == 59 && brawl_audio_hit_id(ba, 3, 3) == 67 && brawl_audio_hit_id(ba, 7, 3) == 124,
              "hit sounds: punch s %d, slash ll -> l %d, shock ll %d", brawl_audio_hit_id(ba, 1, 0), brawl_audio_hit_id(ba, 3, 3),
              brawl_audio_hit_id(ba, 7, 3));
        CHECK(brawl_audio_stage_song(ba, "FINAL") == 9981 && brawl_audio_stage_song(ba, "BATTLEFIELD") == 9980 &&
                  brawl_audio_stage_song(ba, "VILLAGE_00_en") == 10163,
              "stage songs: %d %d %d", brawl_audio_stage_song(ba, "FINAL"), brawl_audio_stage_song(ba, "BATTLEFIELD"),
              brawl_audio_stage_song(ba, "VILLAGE_00_en"));
        brawl_audio_destroy(ba);
    }

    // 4. the stream
    u32 fsize = 0;
    u8 *f = read_file("sound/strm/X05.brstm", &fsize);
    BrstmStream bs;
    CHECK(f && brstm_open(&bs, f, fsize), "X05.brstm opens");
    if (f && bs.buf) {
        CHECK(bs.rate == 32000 && bs.channels == 2 && bs.loop, "X05: %u Hz, %u channels, loop %u", bs.rate, bs.channels, bs.loop);
        static s16 pcm[4096 * 2];
        u64 total = 0, e = 0;
        u32 end = bs.end + bs.rate;   // a second past the end: the loop took it
        while (total < end) {
            u32 n = brstm_read(&bs, pcm, 4096);
            if (!n) break;
            for (u32 i = 0; i < 2 * n; i++) e += (u64)((s64)pcm[i] * pcm[i]);
            total += n;
        }
        CHECK(total >= end, "streamed %llu of %u frames", (unsigned long long)total, end);
        CHECK(e / (2 * total + 1) > 1000, "the song has sound (mean square %llu)", (unsigned long long)(e / (2 * total + 1)));
        brstm_close(&bs);
    }
    free(f);
    brsar_free(&r);
    free(arc);
    if (s_fail) {
        printf("audio_brawl_rsar: %d failure(s)\n", s_fail);
        return 1;
    }
    printf("audio_brawl_rsar: ok\n");
    return 0;
}
