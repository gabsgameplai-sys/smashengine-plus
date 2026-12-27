// audio_sm4sh_data — Smash 4's sound formats on the game's own files (sm4sh_audio_data.h, au_idsp.h),
// offline:
//   1. soundlabeltable.bin: sound ids -> bank and tone (Mario's jump, his fifth attack voice);
//   2. snd_se_Mario / snd_vc_Mario / snd_se_joucyu .nus3bank: bank ids, tone names, and IDSP sounds (mono,
//      stereo: both channels) against an independent decode (the Python prototype of the format,
//      /tmp/smashengine/audio2/idsp_ref.py: vgmstream's DSP formula) by frame count, sum and hash. Mario's
//      jump is the same recording as Ultimate's (the same frames, sum and hash as audio_ult_data's);
//   3. soundseq_Mario.sqb: sequence 7 (Low_Voice_Clip 0x80000007): four voices and silence at 20 each;
//   4. a song (Final Destination's snd_bgm_CRS03_Shuuten, 47,999 Hz, on the image outside the archive): its IDSP
//      header against bgm_property.mpb (total samples, loop), a second decoded (music), and the loop
//      (the samples after the loop end are the loop start's).
//
//   audio_sm4sh_data [--img IMG]      (SKIPs, and passes, without the image)
#include "sm_imagepath.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_idsp.h"
#include "sm4sh_audio_data.h"
#include "sm4sh_disc.h"
#include "sm4sh_fs.h"
#include "sm4sh_game.h"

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

typedef struct Ref { u32 frames; s64 sum[2]; u32 hash[2]; } Ref;

static void check_tone(const Sm4shBank *bk, u32 t, const char *name, u32 channels, const Ref *r)
{
    CHECK(t < bk->ntones && !strcmp(bk->tone[t].name, name), "%s: tone %u is %s", bk->name, t, t < bk->ntones ? bk->tone[t].name : "?");
    if (t >= bk->ntones) return;
    AuIdsp h;
    bool ok = bk->tone[t].size && au_idsp_parse(bk->file + bk->tone[t].off, bk->tone[t].size, &h);
    CHECK(ok && h.channels == channels && h.rate == 48000, "%s: IDSP header", name);
    if (!ok) return;
    u32 frames, ch;
    s16 *pcm = au_idsp_decode_all(&h, &frames, &ch);
    for (u32 c = 0; pcm && c < ch; c++) {
        s64 sum;
        u32 hh = hash31(pcm, frames, ch, c, &sum);
        CHECK(frames == r->frames && sum == r->sum[c] && hh == r->hash[c], "%s ch%u: %u frames sum %lld hash %08x", name, c, frames,
              (long long)sum, hh);
    }
    CHECK(pcm != NULL, "%s: decoded", name);
    free(pcm);
}

static u32 le32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }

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
    Sm4shFs *fs = sm4sh_loader_fs();
    u32 n;

    // 1. the label table
    u8 *lt = sm4sh_fs_read(fs, "sound/config/soundlabeltable.bin", &n);
    Sm4shLabelTable t;
    CHECK(lt && sm4sh_labeltable_parse(lt, n, &t) && t.nrows == 3252, "soundlabeltable.bin: %u rows", t.nrows);
    u32 bank = 0, tone = 0;
    CHECK(sm4sh_labeltable_find(&t, 0x00020019u, &bank, &tone) && bank == 2004 && tone == 6, "0x00020019 -> bank %u tone %u", bank, tone);
    CHECK(sm4sh_labeltable_find(&t, 0x005E0007u, &bank, &tone) && bank == 6001 && tone == 7, "0x005E0007 -> bank %u tone %u", bank, tone);
    CHECK(!sm4sh_labeltable_find(&t, 0x00020000u, &bank, &tone), "0x00020000: no tone");
    CHECK(!sm4sh_labeltable_find(&t, 0x80000007u, &bank, &tone), "a sequence id isn't a label");
    sm4sh_labeltable_free(&t);
    free(lt);

    // 2. the banks
    static const struct { const char *path; u32 id, ntones, tone, channels; const char *name; Ref ref; } kBanks[] = {
        { "fighter/mario/sound/snd_se_Mario.nus3bank", 2004, 86, 6, 1, "snd_se_Mario_jump01", { 22064, { 3615, 0 }, { 0x522963fdu, 0 } } },
        { "fighter/mario/sound/snd_vc_Mario.nus3bank", 6001, 0, 7, 1, "snd_vc_mario_Attack05", { 10772, { -22577, 0 }, { 0xdb71aeffu, 0 } } },
        { "sound/se/snd_se_joucyu.nus3bank", 2000, 404, 61, 1, "snd_se_common_punch_hit_l", { 44373, { -912428, 0 }, { 0xe7ef084eu, 0 } } },
        { "sound/se/snd_se_joucyu.nus3bank", 2000, 404, 22, 2, "snd_se_audience_suddendeath",
          { 146834, { -140679, 882252 }, { 0x56f48013u, 0x0b0601feu } } },
    };
    for (u32 i = 0; i < sizeof kBanks / sizeof *kBanks; i++) {
        u8 *b = sm4sh_fs_read(fs, kBanks[i].path, &n);
        Sm4shBank bk;
        bool ok = b && sm4sh_nus3bank_parse(b, n, &bk);
        CHECK(ok && bk.id == kBanks[i].id && (!kBanks[i].ntones || bk.ntones == kBanks[i].ntones), "%s: bank %u, %u tones",
              kBanks[i].path, ok ? bk.id : 0, ok ? bk.ntones : 0);
        if (ok) check_tone(&bk, kBanks[i].tone, kBanks[i].name, kBanks[i].channels, &kBanks[i].ref);
        if (ok) sm4sh_nus3bank_free(&bk);
        free(b);
    }

    // 3. the sequences
    u8 *q = sm4sh_fs_read(fs, "fighter/mario/sound/soundseq_Mario.sqb", &n);
    u32 nseq = 0, file = 99;
    Sm4shSeq *seq = q ? sm4sh_sqb_parse(q, n, &nseq, &file) : NULL;
    CHECK(seq && nseq == 11 && file == 0 && seq[7].present && seq[7].n == 5, "soundseq_Mario: %u sequences, file %u", nseq, file);
    if (seq && nseq > 7) {
        const Sm4shSeq *s = &seq[7];
        CHECK(s->id[0] == 0x005E0003u && s->id[4] == 0xFFFFFFFFu && s->weight[0] == 20 && s->weight[4] == 20,
              "sequence 7: %08x .. %08x", s->id[0], s->id[4]);
        u32 silent = 0;
        for (u32 r = 0; r < 100; r++) silent += sm4sh_seq_pick(s, r) == 0xFFFFFFFFu;
        CHECK(silent == 20, "sequence 7: 20 rolls of 100 are silence (%u)", silent);
    }
    free(seq);
    free(q);

    // 4. a song
    Sm4shDisc *d = sm4sh_loader_disc();
    u64 sz = 0;
    u8 *song = d ? sm4sh_disc_read_all(d, "content/sound/bgm/snd_bgm_CRS03_Shuuten.nus3bank", &sz) : NULL;
    u8 *mpb = sm4sh_fs_read(fs, "sound/config/bgm_property.mpb", &n);
    Sm4shBank bk;
    AuIdsp h;
    bool ok = song && sm4sh_nus3bank_parse(song, (u32)sz, &bk) && bk.ntones && bk.tone[0].size &&
              au_idsp_parse(song + bk.tone[0].off, bk.tone[0].size, &h);
    CHECK(ok, "snd_bgm_CRS03_Shuuten.nus3bank");
    if (ok && mpb) {
        // BGM 1490 (0x5D2, Final Destination's first): its property entry's loop and total samples
        u32 cnt = le32(mpb + 8), e = 12 + 4 * cnt + le32(mpb + 12 + 4 * 1490);
        u32 ls = le32(mpb + e + 0x64), le = le32(mpb + e + 0x68), tot = le32(mpb + e + 0x70);
        printf("  song: %u ch, %u Hz, %u samples, loop %u..%u (bgm_property: %u..%u of %u)\n", h.channels, h.rate, h.samples,
               h.loop_start, h.loop_end, ls, le, tot);
        CHECK(h.channels == 2 && h.rate == 47999 && h.samples == tot && h.loop, "the song's header against bgm_property");
        CHECK(h.loop_start >= ls - 14 && h.loop_start <= ls + 14 && h.loop_end >= le - 14 && h.loop_end <= le + 14,
              "the loop: %u..%u against %u..%u", h.loop_start, h.loop_end, ls, le);
        static s16 buf[48000 * 2], at_start[2048 * 2], after[2048 * 2];
        AuIdspStream st;
        au_idsp_stream_init(&st, &h);
        u32 got = 0;
        for (int i = 0; i < 10; i++) got += au_idsp_stream_read(&st, buf, 48000);
        u32 g1 = au_idsp_stream_read(&st, buf, 48000);
        f64 e2 = 0;
        u32 zc = 0;
        for (u32 i = 1; i < g1; i++) {
            e2 += (f64)buf[2 * i] * buf[2 * i];
            zc += (buf[2 * i] >= 0) != (buf[2 * i - 2] >= 0);
        }
        f32 r = g1 ? (f32)sqrt(e2 / g1) / 32768.0F : 0.0F;
        printf("  song 10..11 s: rms %.4f, %u zero crossings\n", r, zc);
        CHECK(got == 480000 && g1 == 48000 && r > 0.02F && zc < 12000, "the song decodes to music: rms %.4f, %u crossings", r, zc);
        // the loop: from the start of a fresh stream to the loop start, 2048 frames; then on through the
        // loop end: the 2048 after it
        au_idsp_stream_init(&st, &h);
        u32 pos = 0;
        while (pos < h.loop_start) {
            u32 k = h.loop_start - pos < 48000 ? h.loop_start - pos : 48000;
            u32 m = au_idsp_stream_read(&st, buf, k);
            if (!m) break;
            pos += m;
        }
        au_idsp_stream_read(&st, at_start, 2048);
        pos += 2048;
        while (pos <= h.loop_end) {
            u32 k = h.loop_end + 1 - pos < 48000 ? h.loop_end + 1 - pos : 48000;
            u32 m = au_idsp_stream_read(&st, buf, k);
            if (!m) break;
            pos += m;
        }
        u32 n2 = au_idsp_stream_read(&st, after, 2048);
        CHECK(pos == h.loop_end + 1 && n2 == 2048 && !memcmp(at_start, after, sizeof at_start), "the loop comes back to the loop start's samples");
        sm4sh_nus3bank_free(&bk);
    }
    free(song);
    free(mpb);

    if (s_fail) {
        printf("audio_sm4sh_data: %d failure(s)\n", s_fail);
        return 1;
    }
    printf("audio_sm4sh_data: ok\n");
    return 0;
}
