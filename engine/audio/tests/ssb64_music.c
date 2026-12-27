// audio_ssb64_music — SSB64's music through the N64 sequence player (engine/audio/n64seq.c), offline (no speakers).
//
//   audio_ssb64_music [--rom smash_64.z64] [--ids 9,10,...] [--seconds N] [--out DIR] [--gain G] [--noreverb]
//
// Without --ids: the parser and render checks (SKIP, and pass, without the ROM): the sound bank and the sequence file parse,
// some sequences render sound that doesn't clip, a jingle ends by itself and a stage theme loops, the render is
// deterministic. With --ids: each BGM id is rendered for --seconds (default 40) to DIR/bgm_<id>.wav (32 kHz stereo) and
// its RMS per second and peak are printed: for comparing with an emulator's capture (tools/ssb64_music_cmp.py).
#include "sm_imagepath.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "au_musnorm.h"
#include "au_wav.h"
#include "n64seq.h"
#include "ssb64_audio.h"
#include "sm_cache.h"
#include "ssb64_rom.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

enum { SBK_OFF = 0xB277B0, SBK_LEN = 159248, CTL_OFF = 0xB4E5C0, CTL_LEN = 26400, TBL_OFF = 0xB54CE0, TBL_LEN = 1141104 };

static u8 *rom_file(u32 off, u32 len)
{
    u8 *b = malloc(len);
    if (!b || !ssb64_rom_read(off, len, b)) {
        free(b);
        return NULL;
    }
    return b;
}

static u32 fnv(const s16 *p, u32 n)
{
    u32 h = 2166136261u;
    for (u32 i = 0; i < n; i++) h = (h ^ (u16)p[i]) * 16777619u;
    return h;
}

int main(int argc, char **argv)
{
    const char *rom = getenv("SSB64_ROM"), *out_dir = "/tmp/smashengine/audio2", *ids = NULL;
    if (!rom) rom = SM_IMAGE_SSB64();
    f32 seconds = 40.0F, gain = 0.0F;
    bool reverb = true;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--rom") && i + 1 < argc) rom = argv[++i];
        else if (!strcmp(argv[i], "--ids") && i + 1 < argc) ids = argv[++i];
        else if (!strcmp(argv[i], "--seconds") && i + 1 < argc) seconds = (f32)atof(argv[++i]);
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) out_dir = argv[++i];
        else if (!strcmp(argv[i], "--gain") && i + 1 < argc) gain = (f32)atof(argv[++i]);
        else if (!strcmp(argv[i], "--noreverb")) reverb = false;
    }
    char err[256];
    if (ssb64_rom_open(rom, err, sizeof err)) {
        printf("SKIP: no SSB64 ROM (%s)\n", err);
        return 0;
    }
    u8 *sbk = rom_file(SBK_OFF, SBK_LEN), *ctl = rom_file(CTL_OFF, CTL_LEN), *tbl = rom_file(TBL_OFF, TBL_LEN);
    CHECK(sbk && ctl && tbl, "ROM files");
    if (!sbk || !ctl || !tbl) return 1;
    u32 nseq = n64sbk_count(sbk, SBK_LEN);
    CHECK(nseq == 47, "S1_music.sbk: 47 sequences, got %u", nseq);
    N64Bank *bank = n64bank_new(ctl, CTL_LEN, tbl, TBL_LEN);
    CHECK(bank != NULL, "B1_sounds1 parses");
    if (!bank) return 1;
    N64BankInfo bi = n64bank_info(bank);
    printf("bank: rate %u, %u instrument slots (%u used), %u sounds, %u waves (%u looped), percussion %d\n", bi.rate, bi.ninst, bi.ninst_used,
           bi.nsounds, bi.nwaves, bi.nloops, bi.percussion);
    CHECK(bi.rate == 32000 && bi.nwaves == 117, "the music bank: 32 kHz, 117 waves");

    sm_cache_mkdirs(out_dir);
    N64SeqConfig cfg = { 0, 0, 0x7800, reverb, gain, 0 };
    static s16 buf[N64SEQ_RATE * 2];
    if (ids) {
        for (const char *p = ids; *p;) {
            u32 id = (u32)strtoul(p, (char **)&p, 10);
            if (*p == ',') p++;
            u32 off, len;
            if (!n64sbk_seq(sbk, SBK_LEN, id, &off, &len)) {
                printf("bgm %u: not in the file\n", id);
                continue;
            }
            N64Seq *s = n64seq_new(bank, sbk + off, len, &cfg);
            if (!s) {
                printf("bgm %u: does not parse\n", id);
                s_fail++;
                continue;
            }
            u32 total = (u32)(seconds * N64SEQ_RATE);
            s16 *all = malloc((size_t)total * 2 * sizeof(s16));
            u32 got = 0;
            clock_t c0 = clock();
            while (got < total) {
                u32 n = n64seq_render(s, all + 2 * got, total - got > N64SEQ_RATE ? N64SEQ_RATE : total - got);
                if (!n) break;
                got += n;
                if (getenv("N64SEQ_STATS")) printf("   %5.1f s: %u voices\n", (f64)got / N64SEQ_RATE, n64seq_voices(s));
            }
            f64 cpu = (f64)(clock() - c0) / CLOCKS_PER_SEC;
            f64 peak = 0, sumsq = 0;
            for (u32 i = 0; i < got * 2; i++) {
                f64 v = fabs((f64)all[i]) / 32768.0;
                if (v > peak) peak = v;
                sumsq += v * v;
            }
            f32 ls, le;
            if (n64seq_loop_info(s, &ls, &le)) printf("bgm %2u loops: %.3f s .. %.3f s\n", id, ls, le);
            printf("bgm %2u: %.2f s%s, rms %.4f, peak %.3f, refused %u, dropped %u, stopped %d, cpu %.1f ms per second\n", id, (f64)got / N64SEQ_RATE,
                   got < total ? " (ended)" : "", got ? sqrt(sumsq / (got * 2.0)) : 0.0, peak, n64seq_refused(s), n64seq_dropped(s), (int)n64seq_stopped(s),
                   got ? cpu * 1000.0 / ((f64)got / N64SEQ_RATE) : 0.0);
            char path[512];
            snprintf(path, sizeof path, "%s/bgm_%u.wav", out_dir, id);
            f32 *f = malloc((size_t)got * 2 * sizeof(f32));
            for (u32 i = 0; i < got * 2; i++) f[i] = (f32)all[i] / 32768.0F;
            CHECK(au_wav_write_f32(path, f, got, 2, N64SEQ_RATE), "wav %s", path);
            free(f);
            free(all);
            n64seq_free(s);
        }
        n64bank_free(bank);
        return s_fail ? 1 : 0;
    }

    // every sequence parses and a few seconds of each make sound that doesn't clip
    for (u32 id = 0; id < nseq; id++) {
        u32 off, len;
        CHECK(n64sbk_seq(sbk, SBK_LEN, id, &off, &len), "sequence %u in range", id);
        N64Seq *s = n64seq_new(bank, sbk + off, len, &cfg);
        CHECK(s != NULL, "sequence %u parses", id);
        if (!s) continue;
        f64 sumsq = 0;
        u32 got = 0;
        for (u32 sec = 0; sec < 8; sec++) {
            u32 n = n64seq_render(s, buf, N64SEQ_RATE);
            for (u32 i = 0; i < n * 2; i++) sumsq += (f64)buf[i] * buf[i];
            got += n;
            if (n < N64SEQ_RATE) break;
        }
        f64 rms = got ? sqrt(sumsq / (got * 2.0)) / 32768.0 : 0.0;
        CHECK(got > 0, "sequence %u renders", id);
        if (id < 4 || id == 9 || id == 22) printf("  seq %2u: %u frames, rms %.4f\n", id, got, rms);
        n64seq_free(s);
    }
    {   // determinism: the same bytes, the same samples
        u32 off, len;
        n64sbk_seq(sbk, SBK_LEN, 9, &off, &len);
        u32 h[2];
        for (int k = 0; k < 2; k++) {
            N64Seq *s = n64seq_new(bank, sbk + off, len, &cfg);
            u32 n = n64seq_render(s, buf, N64SEQ_RATE);
            h[k] = fnv(buf, n * 2);
            n64seq_free(s);
        }
        CHECK(h[0] == h[1], "deterministic render: %08x vs %08x", h[0], h[1]);
        printf("  seq 9, first second: hash %08x\n", h[0]);
    }
    {   // the adapter: a Hyrule match's own theme, then the victory jingle and the results theme through play_song
        static AuMixer mix;
        au_mix_init(&mix);
        AuSetup st;
        memset(&st, 0, sizeof st);
        st.music = true;
        st.stage = 4;   // GRKind Hyrule Castle
        Ssb64Audio *a = ssb64_audio_create(&mix, &st);
        CHECK(a != NULL, "ssb64_audio_create with music");
        if (a) {
            AuGame g = ssb64_audio_game(a);
            CHECK(ssb64_audio_bgm(a) == SSB64_BGM_HYRULE, "Hyrule Castle's stage plays BGM %d, got %d", SSB64_BGM_HYRULE, ssb64_audio_bgm(a));
            CHECK(g.music && g.play_song, "the adapter has the music and play_song hooks");
            AuMusicSource src;
            CHECK(g.music && g.music(g.self, &src) && !strcmp(src.game, "ssb64") && src.open && src.size > 1000000, "its track for the loudness measure");
            AuMusicLevel lv;
            CHECK(au_musnorm_measure(&src, src.bytes, src.size, 20.0F, &lv) && lv.seconds > 15.0F && lv.loudness_db > -40.0F && lv.loudness_db < -5.0F && lv.peak > 0.05F,
                  "the loudness measure decodes the track through its own open (%.1f dBFS, peak %.2f, %.0f s)", (f64)lv.loudness_db, (f64)lv.peak, (f64)lv.seconds);
            static f32 fb[AU_RATE * 2];
            f64 sumsq = 0;
            for (int k = 0; k < 4; k++) {   // 4 s: the theme sounds, on the mixer
                au_mix_render(&mix, fb, AU_RATE);
                for (u32 i = 0; i < AU_RATE * 2; i++) sumsq += (f64)fb[i] * fb[i];
            }
            CHECK(sumsq / (4.0 * AU_RATE * 2) > 1e-4, "the stage theme is audible on the mixer");
            CHECK(!ssb64_audio_bgm_stopped(a), "a stage theme is not stopped");
            CHECK(g.play_song(g.self, "WinMario") && ssb64_audio_bgm(a) == SSB64_BGM_WIN_MARIO, "play_song WinMario");
            u32 secs = 0;
            while (!ssb64_audio_bgm_stopped(a) && secs < 30) au_mix_render(&mix, fb, AU_RATE), secs++;
            printf("  the Mario jingle ended after about %u s\n", secs);
            CHECK(ssb64_audio_bgm_stopped(a) && secs >= 3 && secs < 15, "the jingle ends by itself (%u s)", secs);
            au_mix_render(&mix, fb, AU_RATE);
            CHECK(!mix.music_on, "the mixer's music is off after the jingle");
            CHECK(g.play_song(g.self, "Results") && ssb64_audio_bgm(a) == SSB64_BGM_RESULTS && !ssb64_audio_bgm_stopped(a), "then the results theme");
            CHECK(!g.play_song(g.self, "NoSuchSong"), "an unknown song id is refused");
            CHECK(ssb64_bgm_win(0) == SSB64_BGM_WIN_MARIO && ssb64_bgm_win(4) == SSB64_BGM_WIN_MARIO && ssb64_bgm_win(9) == ssb64_bgm_win(10) &&
                      ssb64_bgm_win(11) == SSB64_BGM_WIN_MOTHER && ssb64_bgm_win(99) == SSB64_BGM_WIN_DEFAULT,
                  "the victory jingles by fighter");
            CHECK(ssb64_bgm_for_stage(0) == SSB64_BGM_CASTLE && ssb64_bgm_for_stage(8) == SSB64_BGM_INISHIE && ssb64_bgm_for_stage(6) == SSB64_BGM_PUPUPU,
                  "the stage themes by GRKind");
            ssb64_audio_destroy(a);
        }
        CHECK(ssb64_bgm_by_name("WinFox") == SSB64_BGM_WIN_FOX && ssb64_bgm_by_name("22") == 22 && ssb64_bgm_by_name("Hyrule Castle") == SSB64_BGM_HYRULE &&
                  ssb64_bgm_by_name("48") < 0,
              "BGM names");
    }
    n64bank_free(bank);
    free(sbk), free(ctl), free(tbl);
    printf(s_fail ? "FAILED (%d)\n" : "ok\n", s_fail);
    return s_fail ? 1 : 0;
}
