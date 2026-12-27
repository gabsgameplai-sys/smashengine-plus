// audio_ult_data — Ultimate's sound formats on the game's own files (ult_audio_data.h, au_idsp.h,
// ult_audio_opus.h), offline:
//   1. se_mario.nus3audio / .tonelabel: the entry count, a label -> entry, and three IDSP sounds (a mono
//      one, a longer one, a stereo one: both channels) against an independent decode (the Python
//      prototype of the format, /tmp/smashengine/audio2/idsp_ref.py: vgmstream's DSP formula) by frame
//      count, sum and hash; a looping one's loop points;
//   2. mario.sqb: PLAY_SEQUENCE's seq_mario_rnd_attack: five choices at 20 each;
//   3. a song (Final Destination's bgm_crs2_03_shuuten, Opus): the header, a second decoded (not
//      silence, not noise), and the loop: the samples after the loop end are the loop start's.
//
//   audio_ult_data [--arc data.arc]      (SKIPs, and passes, without the game's files)
#include "sm_imagepath.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_idsp.h"
#include "sm_cache.h"
#include "ult_audio_data.h"
#include "ult_audio_opus.h"
#include "ult_fighter.h"
#include "ult_fs.h"
#include "ult_game.h"
#include "ult_hash.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

static u32 hash31(const s16 *p, u32 frames, u32 ch, u32 c, s64 *sum)
{
    u32 h = 0;
    *sum = 0;
    for (u32 i = 0; i < frames; i++) {
        s16 v = p[(size_t)i * ch + c];
        h = h * 31u + (u16)v;
        *sum += v;
    }
    return h;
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
    UltFs *fs = ult_loader()->fs;
    u32 na, nl;
    u8 *fa = ult_fs_read(fs, "sound/bank/fighter/se_mario.nus3audio", &na);
    u8 *fl = ult_fs_read(fs, "sound/bank/fighter/se_mario.tonelabel", &nl);
    if (!fa || !fl) {
        printf("SKIP: no se_mario bank (neither in the cache nor data.arc)\n");
        return 0;
    }

    // 1. the bank
    UltNus3Audio au;
    UltToneLabel tl;
    CHECK(ult_nus3audio_parse(fa, na, &au) && au.n == 44, "se_mario.nus3audio: %u entries", au.n);
    CHECK(ult_tonelabel_parse(fl, nl, &tl) && tl.n == 44, "se_mario.tonelabel: %u labels", tl.n);
    s32 jump = ult_tonelabel_find(&tl, ult_hash40("se_mario_jump01"));
    CHECK(jump == 6 && !strcmp(au.name[6], "se_mario_jump01"), "se_mario_jump01 -> entry %d (%s)", jump, jump >= 0 ? au.name[jump] : "");
    CHECK(ult_tonelabel_find(&tl, ult_hash40("se_mario_no_such_sound")) < 0, "an absent label");
    static const struct { const char *name; u32 frames; s64 sum; u32 hash; } kMario[] = {
        { "se_mario_jump01", 22064, 3615, 0x522963fdu },
        { "se_mario_smash_s01", 38435, 657953, 0xe2add859u },
    };
    for (u32 k = 0; k < 2; k++) {
        s32 e = ult_tonelabel_find(&tl, ult_hash40(kMario[k].name));
        AuIdsp h;
        bool ok = e >= 0 && au_idsp_parse(au.file + au.off[e], au.len[e], &h);
        CHECK(ok && h.channels == 1 && h.rate == 48000, "%s: IDSP header", kMario[k].name);
        if (!ok) continue;
        u32 frames, ch;
        s16 *pcm = au_idsp_decode_all(&h, &frames, &ch);
        s64 sum = 0;
        u32 hh = pcm ? hash31(pcm, frames, ch, 0, &sum) : 0;
        CHECK(pcm && frames == kMario[k].frames && sum == kMario[k].sum && hh == kMario[k].hash, "%s: %u frames sum %lld hash %08x",
              kMario[k].name, frames, (long long)sum, hh);
        free(pcm);
    }
    ult_nus3audio_free(&au);
    ult_tonelabel_free(&tl);
    free(fa);
    free(fl);
    // a stereo sound and a looping one (se_fox)
    u8 *ff = ult_fs_read(fs, "sound/bank/fighter/se_fox.nus3audio", &na);
    if (ff && ult_nus3audio_parse(ff, na, &au)) {
        s32 st = -1, lp = -1;
        for (u32 i = 0; i < au.n; i++) {
            if (!strcmp(au.name[i], "se_fox_final02")) st = (s32)i;
            if (!strcmp(au.name[i], "se_fox_attack100")) lp = (s32)i;
        }
        AuIdsp h;
        CHECK(st >= 0 && au_idsp_parse(au.file + au.off[st], au.len[st], &h) && h.channels == 2, "se_fox_final02: stereo");
        if (st >= 0 && h.channels == 2) {
            u32 frames, ch;
            s16 *pcm = au_idsp_decode_all(&h, &frames, &ch);
            s64 s0 = 0, s1 = 0;
            u32 h0 = pcm ? hash31(pcm, frames, ch, 0, &s0) : 0, h1 = pcm ? hash31(pcm, frames, ch, 1, &s1) : 0;
            CHECK(pcm && ch == 2 && frames == 110098 && s0 == -216364 && h0 == 0x7ec66052u && s1 == -336040 && h1 == 0x619efa0cu,
                  "se_fox_final02: %u frames, %lld %08x / %lld %08x", frames, (long long)s0, h0, (long long)s1, h1);
            free(pcm);
        }
        CHECK(lp >= 0 && au_idsp_parse(au.file + au.off[lp], au.len[lp], &h) && h.loop && h.loop_start == 28 && h.loop_end == 20663,
              "se_fox_attack100: loop %u..%u", h.loop_start, h.loop_end);
        ult_nus3audio_free(&au);
    } else {
        CHECK(false, "se_fox.nus3audio");
    }
    free(ff);

    // 2. the sequences
    u8 *fq = ult_fs_read(fs, "sound/sequence/fighter/mario.sqb", &nl);
    UltSeq *seq = NULL;
    u32 nseq = 0;
    CHECK(fq && ult_sqb_parse(fq, nl, &seq, &nseq) == 5, "mario.sqb: %u sequences", nseq);
    const UltSeq *att = NULL;
    for (u32 i = 0; i < nseq; i++)
        if (seq[i].hash == 0x14791def08ull) att = &seq[i];   // Mario's jab/tilt voice sequence (PLAY_SEQUENCE)
    CHECK(att && att->n == 5 && att->weight[0] == 20 && att->weight[4] == 20 &&
              att->choice[0] == ult_hash40("vc_mario_attack01"),
          "seq_mario_rnd_attack: %u choices", att ? att->n : 0);
    free(seq);
    free(fq);

    // 2b. the .nus3bank's container tones (claim ult.audio.nus3bank-containers): Joker's voice groups pick by weight, Link's landing
    // layers his foot with a random gear clink
    u8 *fj = ult_fs_read(fs, "sound/bank/fighter_voice/vc_jack.nus3bank", &nl);
    UltToneTree tt;
    CHECK(fj && ult_nus3bank_tree(fj, nl, &tt) && tt.n == 70, "vc_jack.nus3bank: %u tones", tt.n);
    if (tt.n == 70) {
        // VC_JACK_RND_ATTACK_S (tone 0): vc_jack_attack01 .. 03 (11 .. 13) weight 1, vc_jack_silent_01 / 02 (8, 9) weight 2
        CHECK(tt.kind[0] == ULT_TONE_RANDOM && tt.nchild[0] == 5 && tt.child[tt.first[0]] == 11 && tt.weight[tt.first[0]] == 1 &&
                  tt.child[tt.first[0] + 3] == 8 && tt.weight[tt.first[0] + 3] == 2 && tt.kind[11] == 0,
              "VC_JACK_RND_ATTACK_S: kind %u, %u children", tt.kind[0], tt.nchild[0]);
        u32 hist[70] = { 0 }, out[8];
        for (u32 r = 0; r < 7000; r++) {
            u32 n = ult_tonetree_resolve(&tt, 0, r * 2654435761u, out, 8);
            if (n == 1 && out[0] < 70) hist[out[0]]++;
        }
        CHECK(hist[11] > 700 && hist[11] < 1300 && hist[8] > 1600 && hist[8] < 2400 && hist[11] + hist[12] + hist[13] + hist[8] + hist[9] == 7000,
              "VC_JACK_RND_ATTACK_S picks: attack01 %u, silent_01 %u", hist[11], hist[8]);
        CHECK(ult_tonetree_resolve(&tt, 11, 5, out, 8) == 1 && out[0] == 11, "a stream tone resolves to itself");
    }
    ult_tonetree_free(&tt);
    free(fj);
    u8 *fk = ult_fs_read(fs, "sound/bank/fighter/se_link.nus3bank", &nl);
    if (fk && ult_nus3bank_tree(fk, nl, &tt) && tt.n > 59) {
        u32 out[8];
        u32 n = ult_tonetree_resolve(&tt, 54, 1, out, 8);   // se_link_landing02 -> _ft (55) + one of _soubi_01 .. 03 (57 .. 59)
        CHECK(tt.kind[54] == ULT_TONE_LAYERED && tt.kind[56] == ULT_TONE_RANDOM && n == 2 && out[0] == 55 && out[1] >= 57 && out[1] <= 59,
              "se_link_landing02: kind %u, %u tones (%u, %u)", tt.kind[54], n, n ? out[0] : 0, n > 1 ? out[1] : 0);
    } else {
        CHECK(false, "se_link.nus3bank");
    }
    ult_tonetree_free(&tt);
    free(fk);

    // 3. a song
    u8 *fb = ult_fs_read(fs, "stream:/sound/bgm/bgm_crs2_03_shuuten.nus3audio", &na);
    UltOpusHead oh;
    if (!fb || !ult_nus3audio_parse(fb, na, &au)) {
        CHECK(false, "stream:/sound/bgm/bgm_crs2_03_shuuten.nus3audio");
    } else {
        const u8 *e = au.file + au.off[0];
        CHECK(ult_opus_head(e, au.len[0], &oh) && oh.samples == 7487921 && oh.channels == 2 && oh.rate == 48000 && oh.loop &&
                  oh.loop_start == 636237 && oh.loop_end == 7487920,
              "OPUS header: %u samples, %u ch, %u Hz, loop %u..%u", oh.samples, oh.channels, oh.rate, oh.loop_start, oh.loop_end);
        if (!ult_opus_available()) {
            printf("  (built without libopus: the decode checks skipped)\n");
        } else {
            UltOpusStream *s = ult_opus_open(e, au.len[0]);
            CHECK(s != NULL, "ult_opus_open");
            static s16 buf[48000 * 2 * 4];
            // 10..11 s: music (loud enough, and not noise: a music signal crosses zero far less often
            // than white noise's ~24000 times a second)
            u32 got = 0;
            for (int i = 0; i < 10 && s; i++) got += ult_opus_read(s, buf, 48000);
            u32 g1 = s ? ult_opus_read(s, buf, 48000) : 0;
            f64 e2 = 0;
            u32 zc = 0;
            for (u32 i = 1; i < g1; i++) {
                e2 += (f64)buf[2 * i] * buf[2 * i];
                zc += (buf[2 * i] >= 0) != (buf[2 * i - 2] >= 0);
            }
            f32 r = g1 ? (f32)sqrt(e2 / g1) / 32768.0F : 0.0F;
            printf("  song 10..11 s: rms %.4f, %u zero crossings, %u packets\n", r, zc, s ? ult_opus_packets(s) : 0);
            CHECK(got == 480000 && g1 == 48000 && r > 0.02F && zc < 12000, "the song decodes to music: rms %.4f, %u crossings", r, zc);
            ult_opus_close(s);
            // the loop: a fresh stream's samples from the loop start, against what follows the loop end
            s = ult_opus_open(e, au.len[0]);
            static s16 at_start[2048 * 2], after_end[2048 * 2];
            u32 pos = 0;
            while (s && pos < oh.loop_start) {
                u32 k = oh.loop_start - pos < 48000 * 4 ? oh.loop_start - pos : 48000 * 4;
                u32 n = ult_opus_read(s, buf, k);
                if (!n) break;
                pos += n;
            }
            CHECK(s && ult_opus_tell(s) == (s64)oh.loop_start, "at the loop start");
            if (s) ult_opus_read(s, at_start, 2048);
            // on to the jump back: the loop end, or the last packet's end if that comes first (the
            // header's loop end is 41 samples past this song's last packet)
            s64 last = 0, t = s ? ult_opus_tell(s) : 0;
            while (s && t >= last && t < (s64)oh.loop_end - 48000) {
                last = t;
                s64 k = (s64)oh.loop_end - 48000 - t;
                if (!ult_opus_read(s, buf, k < 48000 * 4 ? (u32)k : 48000 * 4)) break;
                t = ult_opus_tell(s);
            }
            while (s && t >= last) {
                last = t;
                if (!ult_opus_read(s, buf, 1)) break;
                t = ult_opus_tell(s);
            }
            printf("  loop: jumped from %lld to %lld\n", (long long)last, (long long)t);
            CHECK(t == (s64)oh.loop_start + 1 && last >= (s64)oh.loop_end - 64, "the jump: %lld -> %lld", (long long)last, (long long)t);
            memcpy(after_end, buf, 4);   // the loop start's own sample, then the rest
            u32 n2 = s ? ult_opus_read(s, after_end + 2, 2047) : 0;
            CHECK(n2 == 2047 && !memcmp(at_start, after_end, sizeof at_start), "the loop comes back to the loop start's samples");
            ult_opus_close(s);
        }
        ult_nus3audio_free(&au);
    }
    free(fb);

    if (s_fail) {
        printf("audio_ult_data: %d failure(s)\n", s_fail);
        return 1;
    }
    printf("audio_ult_data: ok\n");
    return 0;
}
