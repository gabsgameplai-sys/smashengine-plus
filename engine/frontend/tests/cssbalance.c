// frontend_cssbalance — the character select's level balance (vicnorm.h, au_lufs.h, uiplayer.h UiPlayerBalance; FRONTEND
// §3.19 "The balance"). Offline, on made-up clips in a scratch cache: nothing audible, no game data.
//
//   frontend_cssbalance
//
//   A. the meter: a full-scale 997 Hz sine on both channels reads 0 LUFS (BS.1770's -3.01 per channel), -20 dB of it -20,
//      silence the floor, a burst followed by silence the burst's level (the gates), a mono signal like stereo at the
//      mixer's centre pan.
//   B. the policy: a gain to the target, held under the peak ceiling, a boost capped, silence untouched; a set's mix
//      (events at their times, gains, pitches) measured as the mixer would play it.
//   C. the cache: a game's victory sets measured from its index once and read back (the same levels), measured again when
//      the index changes.
//   D. the player: two fighters 20 dB apart land within 0.5 LU of each other at VN_FIGHTER_LUFS (the sets' gains past the
//      mixer's unit level through the headroom), the narrator's call at VN_NARRATOR_LUFS; off, they play as extracted.
//   E. the duck: a fighter's long sound dips UIPLAYER_DUCK_DB while the call is heard and comes back after, the gain moving
//      smoothly (no step); off, no dip.
//   F. the room: a fighter's burst leaves a quiet tail (well under the dry sound); off, none; the narrator's call takes
//      no room.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_lufs.h"
#include "au_mix.h"
#include "au_wav.h"
#include "manifest.h"
#include "sm_cache.h"
#include "uiplayer.h"
#include "uisnd.h"
#include "victory.h"
#include "vicnorm.h"

static int s_fail;

static void check(bool ok, const char *what)
{
    printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) s_fail++;
}

#define TMP "/tmp/smashengine/cssbalance/test"
#define HDR VIC_INDEX_MAGIC " 2 melee\n"
#define SEC 48000u

static bool write_text(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    if (!f) return false;
    fputs(text, f);
    fclose(f);
    return true;
}

static f32 *sine(u32 frames, u32 ch, f64 hz, f64 amp)
{
    f32 *b = malloc(sizeof(f32) * frames * ch);
    for (u32 i = 0; i < frames; i++)
        for (u32 c = 0; c < ch; c++) b[i * ch + c] = (f32)(amp * sin(2.0 * 3.14159265358979 * hz * i / 48000.0));
    return b;
}

static void tone(const char *path, f64 hz, f64 amp, f64 secs)
{
    u32 n = (u32)(secs * 48000.0);
    s16 *d = malloc(n * sizeof(s16));
    for (u32 i = 0; i < n; i++) d[i] = (s16)(amp * 32767.0 * sin(2.0 * 3.14159265 * hz * i / 48000.0));
    au_wav_write_s16(path, d, n, 1, 48000);
    free(d);
}

static bool within(f32 a, f32 b, f32 tol) { return fabsf(a - b) <= tol; }

// --- A. the meter ------------------------------------------------------------------------------------------------------

static void run_a(void)
{
    printf("A: the meter\n");
    f32 *b = sine(3 * SEC, 2, 997.0, 1.0), pk = 0;
    f32 l0 = au_lufs_f32(b, 3 * SEC, 2, 48000, &pk);
    check(within(l0, 0.0F, 0.1F) && within(pk, 1.0F, 1e-3F), "a full-scale 997 Hz sine on both channels: 0 LUFS, peak 1");
    for (u32 i = 0; i < 6 * SEC; i++) b[i] *= 0.1F;
    check(within(au_lufs_f32(b, 3 * SEC, 2, 48000, NULL), -20.0F, 0.1F), "-20 dB of it: -20 LUFS");
    free(b);
    f32 *z = calloc(2 * SEC, sizeof(f32));
    check(au_lufs_f32(z, SEC, 2, 48000, NULL) == AU_LUFS_SILENT, "silence: the floor");
    f32 *burst = calloc(2 * 10 * SEC, sizeof(f32)), *s = sine(SEC, 2, 997.0, 0.5);
    memcpy(burst, s, sizeof(f32) * 2 * SEC);
    check(within(au_lufs_f32(burst, 10 * SEC, 2, 48000, NULL), au_lufs_f32(s, SEC, 2, 48000, NULL), 1.5F),
          "a 1 s burst then 9 s of silence: about the burst's level (the gates; not 10 dB under)");
    f32 *m = sine(SEC, 1, 997.0, 0.5), *c = sine(SEC, 2, 997.0, 0.5 * 0.70710678);
    check(within(au_lufs_f32(m, SEC, 1, 48000, NULL), au_lufs_f32(c, SEC, 2, 48000, NULL), 0.05F), "mono: as stereo at the centre pan");
    f32 *sh = sine(SEC / 5, 2, 997.0, 0.5);
    check(within(au_lufs_f32(sh, SEC / 5, 2, 48000, NULL), au_lufs_f32(s, SEC, 2, 48000, NULL), 0.2F), "a 0.2 s shout: one block of its own length");
    free(z), free(burst), free(s), free(m), free(c), free(sh);
}

// --- B. the policy -------------------------------------------------------------------------------------------------------

static void run_b(void)
{
    printf("B: the policy\n");
    check(within(20.0F * log10f(vn_gain((VnLevel){ -16.0F, 0.1F }, -22.0F, 0.7F)), -6.0F, 0.01F), "a cut to the target");
    check(within(20.0F * log10f(vn_gain((VnLevel){ -28.0F, 0.1F }, -22.0F, 0.7F)), 6.0F, 0.01F), "a boost to the target");
    check(within(vn_gain((VnLevel){ -28.0F, 0.5F }, -22.0F, 0.7F), 1.4F, 0.01F), "held so the peak stays under the ceiling");
    check(within(vn_gain((VnLevel){ -60.0F, 0.01F }, -22.0F, 0.7F), VN_MAX_BOOST, 1e-4F), "a boost at most VN_MAX_BOOST");
    check(vn_gain((VnLevel){ AU_LUFS_SILENT, 0.0F }, -22.0F, 0.7F) == 1.0F, "silence: 1");
    u32 n = SEC / 2;
    s16 *pcm = malloc(sizeof(s16) * n);
    for (u32 i = 0; i < n; i++) pcm[i] = (s16)(16384.0 * sin(2.0 * 3.14159265 * 997.0 * i / 48000.0));
    VnEvent one = { pcm, n, 48000, 1, 0.0F, 1.0F, 1.0F }, half = { pcm, n, 48000, 1, 0.0F, 0.5F, 1.0F };
    VnLevel a = vn_measure(&one, 1), b = vn_measure(&half, 1);
    check(within(a.lufs - b.lufs, 6.02F, 0.05F) && within(a.peak, 0.5F * 0.7071F, 0.01F), "an event's gain counts (centre pan: the peak x 0.707)");
    VnEvent two[2] = { one, { pcm, n, 48000, 1, 0.5F, 1.0F, 1.0F } };
    VnLevel t = vn_measure(two, 2);
    check(within(t.lufs, a.lufs, 0.3F), "two events in turn: the level of one (their mix as played, not their sum)");
    VnEvent fast = { pcm, n, 24000, 1, 0.0F, 1.0F, 2.0F };
    check(within(vn_measure(&fast, 1).lufs, a.lufs, 0.2F), "a clip's rate x its pitch resampled to the mixer's");
    free(pcm);
}

// --- C. the cache ----------------------------------------------------------------------------------------------------------

static void run_c(void)
{
    printf("C: the cache\n");
    sm_cache_set_root(TMP "/cache");
    sm_cache_mkdirs(TMP "/cache/melee/sysaudio/victory/fox");
    sm_cache_mkdirs(TMP "/cache/melee/sysaudio/victory/falco");
    tone(TMP "/cache/melee/sysaudio/victory/fox/0.wav", 440, 0.5, 0.6);
    tone(TMP "/cache/melee/sysaudio/victory/falco/0.wav", 440, 0.05, 0.6);
    write_text(TMP "/cache/melee/sysaudio/victory/index.tsv", HDR "fox\twin1\t0.0\tfox/0.wav\t1\t0\ts0\t0\tscript\n"
                                                               "falco\twin1\t0.0\tfalco/0.wav\t1\t0\ts1\t0\tscript\n");
    {   // (a table an earlier run left in the scratch cache)
        SmCacheKey k = { "melee", "vicloud", "index", sm_cache_fingerprint_content(TMP "/cache/melee/sysaudio/victory/index.tsv"), VN_VERSION };
        sm_cache_remove(&k);
    }
    VnTable t;
    vn_init(&t);
    bool hit = true;
    s32 r = vn_level_game(MGAME_MELEE, &t, &hit, NULL);
    const VnRow *fox = vn_find(&t, MGAME_MELEE, "fox", "win1"), *falco = vn_find(&t, MGAME_MELEE, "falco", "win1");
    check(r == 2 && !hit && fox && falco, "the index's sets measured (not in the cache yet)");
    check(fox && falco && within(fox->lv.lufs - falco->lv.lufs, 20.0F, 0.1F), "... 20 dB apart, as their clips are");
    VnTable u;
    vn_init(&u);
    r = vn_level_game(MGAME_MELEE, &u, &hit, NULL);
    const VnRow *fox2 = vn_find(&u, MGAME_MELEE, "fox", "win1");
    check(r == 2 && hit && fox && fox2 && within(fox2->lv.lufs, fox->lv.lufs, 0.01F), "read back from the cache, the same level");
    write_text(TMP "/cache/melee/sysaudio/victory/index.tsv", HDR "fox\twin1\t0.0\tfox/0.wav\t0.5\t0\ts0\t0\tscript\n");
    {
        SmCacheKey k = { "melee", "vicloud", "index", sm_cache_fingerprint_content(TMP "/cache/melee/sysaudio/victory/index.tsv"), VN_VERSION };
        sm_cache_remove(&k);
    }
    vn_free(&u);
    vn_init(&u);
    r = vn_level_game(MGAME_MELEE, &u, &hit, NULL);
    fox2 = vn_find(&u, MGAME_MELEE, "fox", "win1");
    check(r == 1 && !hit && fox && fox2 && within(fox->lv.lufs - fox2->lv.lufs, 6.0F, 0.1F), "a changed index: measured again");
    vn_free(&t), vn_free(&u);
}

// --- D/E/F. the player ------------------------------------------------------------------------------------------------------

// Render `frames` of the player into the menus' (narrator) and the fighters' stems; min duck gain and the largest change of it
// between successive 128-frame reads (dB).
typedef struct Stems {
    f32 *nar, *fig;
    u32 frames;
    f32 duck_min, duck_step;
} Stems;

static Stems render(UiPlayer *p, u32 frames)
{
    Stems s = { calloc(2 * (size_t)frames, sizeof(f32)), calloc(2 * (size_t)frames, sizeof(f32)), frames, 1.0F, 0.0F };
    f32 last = uiplayer_duck_gain(p);
    for (u32 at = 0; at < frames; at += 128) {
        u32 n = frames - at < 128 ? frames - at : 128;
        uiplayer_render_parts(p, s.nar + 2 * at, s.fig + 2 * at, n);
        f32 d = uiplayer_duck_gain(p);
        if (d < s.duck_min) s.duck_min = d;
        f32 step = fabsf(20.0F * log10f(d / last));
        if (step > s.duck_step) s.duck_step = step;
        last = d;
    }
    return s;
}

static void stems_free(Stems *s) { free(s->nar), free(s->fig); }

static f32 rms_db(const f32 *b, u32 from, u32 to)
{
    f64 acc = 0;
    for (u32 i = 2 * from; i < 2 * to; i++) acc += (f64)b[i] * b[i];
    return acc > 0 ? (f32)(10.0 * log10(acc / (2.0 * (to - from)))) : -200.0F;
}

static UiPlayer *player(UiPlayerBalance b)
{
    UiPlayer *p = uiplayer_create();
    uiplayer_set_balance(p, b);
    uiplayer_volumes(p, 1.0F, 1.0F);
    uiplayer_load_picks(p, NULL, NULL);   // (no picks: the cache's victory index)
    Stems w = render(p, SEC / 10);        // (the mixers' fade-in)
    stems_free(&w);
    return p;
}

static void run_d(void)
{
    printf("D: the player's levels\n");
    sm_cache_mkdirs(TMP "/cache/melee/sysaudio/names");
    tone(TMP "/cache/melee/sysaudio/names/fox.wav", 300, 0.9, 0.8);     // a loud call ...
    tone(TMP "/cache/melee/sysaudio/names/falco.wav", 300, 0.05, 0.8);  // ... and a quiet one
    write_text(TMP "/cache/melee/sysaudio/victory/index.tsv", HDR "fox\twin1\t1.0\tfox/0.wav\t1\t0\ts0\t0\tscript\n"
                                                               "falco\twin1\t1.0\tfalco/0.wav\t1\t0\ts1\t0\tscript\n");
    f32 nl[2][2], fl[2][2];
    static const char *const kWho[2] = { "fox", "falco" };
    for (s32 on = 0; on < 2; on++)
        for (s32 w = 0; w < 2; w++) {
            UiPlayer *p = player((UiPlayerBalance){ on != 0, false, false });
            uiplayer_play_fighter(p, UISND_CSS_SELECT, 0, MGAME_MELEE, kWho[w]);
            Stems s = render(p, 2 * SEC);
            nl[on][w] = au_lufs_f32(s.nar, SEC * 8 / 10, 2, 48000, NULL);                 // (the call: 0 .. 0.8 s)
            fl[on][w] = au_lufs_f32(s.fig, SEC * 16 / 10, 2, 48000, NULL);                // (the set as measured: 0 .. its end)
            stems_free(&s);
            uiplayer_destroy(p);
        }
    check(within(fl[0][0] - fl[0][1], 20.0F, 0.3F) && within(nl[0][0] - nl[0][1], 25.1F, 0.3F), "off: the clips' own levels (20 and 25 dB apart)");
    check(within(fl[1][0], VN_FIGHTER_LUFS, 0.3F) && within(fl[1][1], VN_FIGHTER_LUFS, 0.3F), "on: both fighters at VN_FIGHTER_LUFS (the quiet one +12 dB: past unit level)");
    check(within(nl[1][0], VN_NARRATOR_LUFS, 0.3F), "on: the loud call at VN_NARRATOR_LUFS");
    check(nl[1][1] < VN_NARRATOR_LUFS - 1.0F && within(nl[1][1] - nl[0][1], 20.0F * log10f(VN_MAX_BOOST), 0.3F),
          "on: the near-silent call lifted at most VN_MAX_BOOST");
    printf("    (fighters %.1f / %.1f LUFS off, %.1f / %.1f on; calls %.1f / %.1f off, %.1f / %.1f on)\n", (double)fl[0][0], (double)fl[0][1],
           (double)fl[1][0], (double)fl[1][1], (double)nl[0][0], (double)nl[0][1], (double)nl[1][0], (double)nl[1][1]);
}

static void run_e(void)
{
    printf("E: the duck\n");
    tone(TMP "/cache/melee/sysaudio/victory/fox/1.wav", 440, 0.5, 4.0);   // a fighter's sound through and past the call
    write_text(TMP "/cache/melee/sysaudio/victory/index.tsv", HDR "fox\twin1\t0.0\tfox/1.wav\t1\t0\ts0\t0\tscript\n");
    for (s32 on = 0; on < 2; on++) {
        UiPlayer *p = player((UiPlayerBalance){ true, on != 0, false });
        uiplayer_play_fighter(p, UISND_CSS_SELECT, 0, MGAME_MELEE, "fox");   // (the call 0.8 s)
        Stems s = render(p, 4 * SEC);
        f32 dip = rms_db(s.fig, SEC * 4 / 10, SEC * 7 / 10) - rms_db(s.fig, SEC * 25 / 10, SEC * 35 / 10);
        if (on) {
            check(within(dip, -UIPLAYER_DUCK_DB, 0.3F), "the fighter dips UIPLAYER_DUCK_DB while the call is heard");
            check(within(20.0F * log10f(s.duck_min), -UIPLAYER_DUCK_DB, 0.1F) && s.duck_step < 0.6F,
                  "the gain moves smoothly (under 0.6 dB per 2.7 ms read)");
            f32 back = rms_db(s.fig, SEC * 25 / 10, SEC * 26 / 10) - rms_db(s.fig, SEC * 34 / 10, SEC * 35 / 10);
            check(within(back, 0.0F, 0.2F), "back up after the call (its hold and release)");
            f32 mid = rms_db(s.fig, SEC * 9 / 10, SEC * 10 / 10);
            check(mid > rms_db(s.fig, SEC * 4 / 10, SEC * 7 / 10) - 0.1F, "held through the call's end, then released (not cut)");
            printf("    (dip %.2f dB, largest step %.2f dB)\n", (double)dip, (double)s.duck_step);
        } else
            check(within(dip, 0.0F, 0.2F) && s.duck_min == 1.0F, "off: no dip");
        stems_free(&s);
        uiplayer_destroy(p);
    }
}

static void run_f(void)
{
    printf("F: the room\n");
    tone(TMP "/cache/melee/sysaudio/victory/fox/2.wav", 440, 0.5, 0.25);   // a short burst, well after the call
    write_text(TMP "/cache/melee/sysaudio/victory/index.tsv", HDR "fox\twin1\t1.5\tfox/2.wav\t1\t0\ts0\t0\tscript\n");
    f32 tail[2], dry[2], ntail[2];
    for (s32 on = 0; on < 2; on++) {
        UiPlayer *p = player((UiPlayerBalance){ true, true, on != 0 });
        uiplayer_play_fighter(p, UISND_CSS_SELECT, 0, MGAME_MELEE, "fox");
        Stems s = render(p, 3 * SEC);
        dry[on] = rms_db(s.fig, SEC * 3 / 2, SEC * 3 / 2 + SEC / 4);
        tail[on] = rms_db(s.fig, SEC * 3 / 2 + SEC / 4 + SEC / 50, SEC * 3 / 2 + SEC / 4 + SEC * 3 / 10);
        ntail[on] = rms_db(s.nar, SEC * 8 / 10 + SEC / 50, SEC);
        stems_free(&s);
        uiplayer_destroy(p);
    }
    check(tail[0] < -150.0F, "off: the burst stops dead");
    check(tail[1] > dry[1] - 40.0F && tail[1] < dry[1] - 12.0F, "on: a tail, 12 dB or more under the dry sound");
    check(within(dry[1], dry[0], 0.5F), "the dry sound itself unchanged");
    check(ntail[0] < -150.0F && ntail[1] < -150.0F, "the narrator's call takes no room (Melee's: dry)");
    printf("    (dry %.1f dB, tail %.1f dB RMS)\n", (double)dry[1], (double)tail[1]);
}

int main(void)
{
    sm_cache_mkdirs(TMP);
    run_a();
    run_b();
    run_c();
    run_d();
    run_e();
    run_f();
    printf(s_fail ? "FAIL: %d\n" : "ok\n", s_fail);
    return s_fail ? 1 : 0;
}
