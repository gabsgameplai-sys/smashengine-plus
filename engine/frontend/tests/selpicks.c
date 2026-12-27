// frontend_selpicks — the character select's own sounds (data/css/select_sounds.toml; selpicks.h, uiplayer.h).
//
//   frontend_selpicks
//
//   A. the file: version 2 and 1, several picks, multi-line arrays, comments, the clamps (at 0..20, gain 0..1, pitch
//      -24..24), bad entries skipped with the first problem named by its line, an unknown version unusable, a missing file
//      read as none, a later file over an earlier one fighter by fighter, the shipped data/css/select_sounds.toml parses.
//   B. the player, on its own mixer rendered offline (no device, nothing audible): a locked fighter's announcer call plays
//      at once (once, even if "name" is picked), its picks start when it ends (its length + UIPLAYER_PICK_GAP) + their `at` later (a 20 s one
//      too; a fighter without a call: at their `at`), at their gain, a pitch playing faster, replace the map's css_select layers for that fighter only (another
//      fighter, a fighter none of whose clips exist, keep the layers); a fighter that picked only "name" gets the call
//      alone; an unlock (back) of that player cancels its pending picks (not another player's), the screen moving on
//      (confirm) cancels all, a rollback's cancel (the handle) takes them, a new lock-in cuts the player's last picks.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_wav.h"
#include "manifest.h"
#include "selpicks.h"
#include "sm_cache.h"
#include "uiplayer.h"
#include "uisnd.h"

static int s_fail;

static void check(bool ok, const char *what)
{
    printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) s_fail++;
}

#define TMP "/tmp/smashengine/selpicks/test"

static bool write_text(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    if (!f) return false;
    fputs(text, f);
    fclose(f);
    return true;
}

static bool near(f32 a, f32 b) { return fabsf(a - b) < 1e-4F; }

// --- A. the file -----------------------------------------------------------------------------------------------

static void run_a(void)
{
    printf("A: the file\n");
    SelPicks t;
    char err[200];
    selpicks_init(&t);
    const char *v2 =
        "# a comment\n"
        "version = 2\n"
        "\n"
        "[melee.fox]\n"
        "sounds = [\n"
        "  { id = \"name\", at = 0.0 },   # the call\n"
        "  { id = \"melee:sfx_110058\", at = 0.35, gain = 0.8, pitch = -2.0 },\n"
        "]\n"
        "[ultimate.mario]\n"
        "sounds = [ { id = \"ultimate:vc_mario_appeal02\" } ]\n"
        "[brawl.link]\n"
        "sounds = [ { id = \"brawl:snd_vc_link_Appeal01\", at = 99, gain = 7, pitch = -80 } ]\n";
    int n = selpicks_parse(&t, v2, strlen(v2), err, sizeof err);
    check(n == 3 && t.n == 3 && !err[0], "version 2: three fighters read, nothing to report");
    const SelPickSet *fox = selpicks_find(&t, "melee", "fox");
    check(fox && fox->n == 2 && !strcmp(fox->pick[0].id, "name") && near(fox->pick[0].gain, 1.0F) && near(fox->pick[0].at, 0.0F),
          "the picks in order, gain 1 and pitch 0 by default");
    check(fox && !strcmp(fox->pick[1].id, "melee:sfx_110058") && near(fox->pick[1].at, 0.35F) && near(fox->pick[1].gain, 0.8F) &&
              near(fox->pick[1].pitch, -2.0F),
          "at, gain and pitch read");
    const SelPickSet *mario = selpicks_find(&t, "ultimate", "mario");
    check(mario && mario->n == 1 && near(mario->pick[0].at, 0.0F), "an entry with only an id: at 0");
    const SelPickSet *link = selpicks_find(&t, "brawl", "link");
    check(link && near(link->pick[0].at, 20.0F) && near(link->pick[0].gain, 1.0F) && near(link->pick[0].pitch, -24.0F), "at 99, gain 7, pitch -80 clamp to 20, 1, -24");
    check(!selpicks_find(&t, "melee", "falco") && !selpicks_find(&t, "brawl", "fox"), "another fighter or game has none");
    selpicks_free(&t);

    selpicks_init(&t);
    const char *v1 = "version = 1\n[melee]\nfox = [\"name\", \"melee:sfx_110058\"]\n[ssb64]\nmario = [\"ssb64:fgm_121\"]\n";
    n = selpicks_parse(&t, v1, strlen(v1), err, sizeof err);
    fox = selpicks_find(&t, "melee", "fox");
    check(n == 2 && fox && fox->n == 2 && near(fox->pick[1].at, 0.0F) && near(fox->pick[1].gain, 1.0F) && selpicks_find(&t, "ssb64", "mario"), "version 1: bare ids, at 0");
    selpicks_free(&t);

    selpicks_init(&t);
    const char *bad =
        "version = 2\n"
        "[melee.fox]\n"
        "sounds = [ { at = 1.0 }, { id = \"melee:sfx_1\", at = \"x\" }, { id = \"nogame:x\" }, { id = \"melee:sfx_2\", pitch = 3 }, { id = \"melee:ok\", colour = 1 } ]\n"
        "[nothere.fox]\n"
        "sounds = [ { id = \"melee:sfx_9\" } ]\n"
        "[melee.bad id]\n"
        "sounds = [ { id = \"melee:sfx_9\" } ]\n";
    n = selpicks_parse(&t, bad, strlen(bad), err, sizeof err);
    fox = selpicks_find(&t, "melee", "fox");
    printf("    first problem: %s\n", err);
    check(n >= 0 && fox && fox->n == 1 && !strcmp(fox->pick[0].id, "melee:sfx_2") && near(fox->pick[0].pitch, 3.0F), "bad entries skipped, the good one kept");
    check(!strncmp(err, "line 3:", 7), "the first problem is named by its line");
    check(t.n == 1, "an unknown game's table and a bad fighter id are skipped whole");
    selpicks_free(&t);

    selpicks_init(&t);
    char big[4096] = "version = 2\n[melee.fox]\nsounds = [";
    for (int i = 0; i < 20; i++) {
        char one[64];
        snprintf(one, sizeof one, " { id = \"melee:sfx_%d\" },", i + 1);
        strcat(big, one);
    }
    strcat(big, " ]\n");
    selpicks_parse(&t, big, strlen(big), err, sizeof err);
    fox = selpicks_find(&t, "melee", "fox");
    check(fox && fox->n == SELP_MAX && err[0], "more than 16 picks: 16 kept, the rest reported");
    selpicks_free(&t);

    selpicks_init(&t);
    check(selpicks_parse(&t, "version = 3\n", 12, err, sizeof err) == -1 && err[0], "an unknown version is unusable");
    check(selpicks_load(&t, TMP "/nothing.toml", err, sizeof err) == 0, "a missing file reads as none");
    check(write_text(TMP "/a.toml", "version = 2\n[melee.fox]\nsounds = [ { id = \"name\" } ]\n[melee.falco]\nsounds = [ { id = \"name\" } ]\n") &&
              write_text(TMP "/b.toml", "version = 2\n[melee.fox]\nsounds = [ { id = \"melee:sfx_5\", at = 1 } ]\n"),
          "two files written");
    check(selpicks_load(&t, TMP "/a.toml", err, sizeof err) == 1 && selpicks_load(&t, TMP "/b.toml", err, sizeof err) == 1, "both read");
    fox = selpicks_find(&t, "melee", "fox");
    check(t.n == 2 && fox && fox->n == 1 && !strcmp(fox->pick[0].id, "melee:sfx_5") && selpicks_find(&t, "melee", "falco"), "a later file replaces a fighter's picks, leaves the others");
    selpicks_free(&t);

    char shipped[1100];
    snprintf(shipped, sizeof shipped, "%s/data/css/select_sounds.toml", SM_SOURCE_DIR);
    selpicks_init(&t);
    int r = selpicks_load(&t, shipped, err, sizeof err);
    check(r == 1 && !err[0], "the shipped data/css/select_sounds.toml parses");
    selpicks_free(&t);
}

// --- B. the player ---------------------------------------------------------------------------------------------

static f32 rms(UiPlayer *p, u32 frames)
{
    if (!frames) return 0.0F;
    f32 *buf = calloc((size_t)frames * 2, sizeof(f32));
    uiplayer_render_add(p, buf, frames);
    f64 s = 0;
    for (u32 i = 0; i < frames * 2; i++) s += (f64)buf[i] * buf[i];
    free(buf);
    return (f32)sqrt(s / (frames * 2));
}

#define SEC 48000u
#define NAME_SEC 0.3   // the fixture announcer call's length (fox, mewtwo)
#define D (NAME_SEC + UIPLAYER_PICK_GAP)   // when a fighter with a call has its picks start (+ at)
#define F(t) ((u32)((t) * 48000.0 + 0.5))   // seconds to frames


static void tone(const char *path, double hz, double amp, double secs)
{
    u32 n = (u32)(secs * 48000.0);
    s16 *d = malloc(n * sizeof(s16));
    for (u32 i = 0; i < n; i++) d[i] = (s16)(amp * 32767.0 * sin(2.0 * 3.14159265 * hz * i / 48000.0));
    au_wav_write_s16(path, d, n, 1, 48000);
    free(d);
}

#define LONG F(2.5)   // a window long enough for the latest pick of the cancel tests (pichu's at 2 s)

static void run_b(void)
{
    printf("B: the player\n");
    remove(TMP "/select_sounds.toml");
    sm_cache_set_root(TMP "/cache");
    sm_cache_mkdirs(TMP "/cache/melee/sysaudio/picks");
    sm_cache_mkdirs(TMP "/cache/melee/sysaudio/names");
    sm_cache_mkdirs(TMP "/user");
    tone(TMP "/cache/melee/sysaudio/picks/sfx_1.wav", 440, 0.5, 0.2);   // 0.2 s
    tone(TMP "/cache/melee/sysaudio/picks/sfx_2.wav", 440, 0.5, 0.4);   // 0.4 s: at pitch +12 it takes 0.2 s
    tone(TMP "/cache/melee/sysaudio/picks/sfx_3.wav", 440, 0.5, 0.2);
    tone(TMP "/cache/melee/sysaudio/names/fox.wav", 330, 0.5, NAME_SEC);
    tone(TMP "/cache/melee/sysaudio/names/mewtwo.wav", 330, 0.5, NAME_SEC);
    tone(TMP "/user/default.wav", 220, 0.8, 0.2);                       // the map's css_select
    UiPlayer *p = uiplayer_create();
    uiplayer_set_balance(p, (UiPlayerBalance){ false, false, false });   // (the timing at the clips' own levels: the balance is checked by frontend_cssbalance)
    uiplayer_volumes(p, 1.0F, 1.0F);
    rms(p, 4096);   // (the mixer's start-up fade)
    UiSndMap m;
    uisnd_map_init(&m);
    char err[200];
    const char *mt = "[sounds]\ncss_select = \"default.wav\"\n";
    check(uisnd_map_parse(&m, mt, strlen(mt), TMP "/user", err, sizeof err) == 0, "a map whose css_select is an own clip");
    uiplayer_set_map(p, &m);
    uiplayer_load_picks(p, NULL, TMP);   // (no select_sounds.toml there yet)
    check(selpicks_find(uiplayer_picks(p), "melee", "fox") == NULL, "no select_sounds.toml in the folder: the feature is off");
    check(write_text(TMP "/select_sounds.toml",
                     "version = 2\n"
                     "[melee.fox]\nsounds = [ { id = \"name\", at = 0.0, gain = 0.5 }, { id = \"melee:sfx_1\", at = 0.0 },\n"
                     "  { id = \"melee:sfx_2\", at = 0.5, pitch = 12 }, { id = \"melee:sfx_3\", at = 20.0 } ]\n"
                     "[melee.pichu]\nsounds = [ { id = \"melee:sfx_3\", at = 2.0 } ]\n"
                     "[melee.ness]\nsounds = [ { id = \"melee:sfx_404\", at = 0.0 } ]\n"
                     "[melee.mewtwo]\nsounds = [ { id = \"name\" } ]\n"),
          "a select_sounds.toml written");
    uiplayer_load_picks(p, NULL, TMP);
    check(selpicks_find(uiplayer_picks(p), "melee", "fox") != NULL, "loaded (the clips are in the cache's picks/ already)");

    // the default: a fighter without picks plays the map's css_select (a 220 Hz tone at 0.8)
    check(uiplayer_play_fighter(p, UISND_CSS_SELECT, 0, MGAME_MELEE, "falco") != 0, "a fighter without picks plays the map's css_select layers");
    f32 def = rms(p, 4800);
    check(def > 0.2F, "and it is heard");
    rms(p, 9600);
    // Fox: his picks replace it. The announcer's call at once (his "name" pick is that call: it doesn't sound twice), then
    // D + at: sfx_1 at D, sfx_2 up an octave at D + 0.5 s, sfx_3 at D + 20 s. D = the fixture call (0.3 s) + the gap.
    u32 h = uiplayer_play_fighter(p, UISND_CSS_SELECT, 0, MGAME_MELEE, "fox");
    f32 r0 = rms(p, 4800) / def;                  // 0 .. 0.1 s
    printf("    the announcer's call at once: %.2f of the default's level\n", (double)r0);
    check(h != 0 && r0 > 0.5F && r0 < 0.8F, "his picks play instead of the layers; the announcer's name call sounds at once, once (his \"name\" pick is not a second one)");
    f32 rcall = rms(p, F(NAME_SEC) - 4800) / def;   // 0.1 s .. the call's end: the call alone (a pick over it would be louder)
    check(rcall > 0.5F && rcall < 0.8F, "the first pick doesn't start while the call is sounding");
    check(rms(p, F(D) - F(NAME_SEC)) < 1e-4F, "then it is silent until the call has ended (+ the gap)");
    f32 r1 = rms(p, 4800) / def;                  // D .. D + 0.1
    check(r1 > 0.5F && r1 < 0.8F, "the first pick (at 0) starts when the call ends (full gain)");
    rms(p, F(D + 0.2) - F(D) - 4800);
    check(rms(p, F(D + 0.5) - F(D + 0.2)) < 1e-4F, "and it is silent again before the next (D + 0.2 .. D + 0.5 s)");
    f32 early = rms(p, 4800), mid = rms(p, 4800);
    rms(p, 2400);
    f32 late = rms(p, 4800);
    printf("    pitch +12: D+0.5 s %.3f, D+0.6 s %.3f, D+0.75 s %.3f\n", (double)early, (double)mid, (double)late);
    check(early > 0.1F && mid > 0.1F && late < 1e-3F, "pitch +12 plays the 0.4 s clip in 0.2 s (at D + 0.5 s)");
    rms(p, F(D + 1.0) - F(D + 0.85));
    check(rms(p, F(D + 19.9) - F(D + 1.0)) < 1e-4F, "nothing until the 20 s pick");
    rms(p, F(D + 20.0) - F(D + 19.9));
    f32 r20 = rms(p, 4800);
    check(r20 > 0.05F, "a pick at 20 s sounds at D + 20 s");
    rms(p, SEC);

    // a fighter that picked only the call gets the call alone (not the layers' 220 Hz tone)
    check(uiplayer_play_fighter(p, UISND_CSS_SELECT, 0, MGAME_MELEE, "mewtwo") != 0, "picking only \"name\" plays");
    f32 rn = rms(p, 4800) / def;
    check(rn > 0.5F && rn < 0.8F, "the announcer's call alone, once (not the map's layers)");
    rms(p, SEC);
    // a costume with a call of its own (costname.h: names/<id>_c<NN>.wav, a louder fixture here) is named by it; one without, by the fighter's
    tone(TMP "/cache/melee/sysaudio/names/mewtwo_c02.wav", 330, 0.25, NAME_SEC);
    check(uiplayer_play_fighter_costume(p, UISND_CSS_SELECT, 0, MGAME_MELEE, "mewtwo", 2) != 0, "a costume's own call plays");
    f32 rc = rms(p, 4800) / def;
    rms(p, SEC);
    check(uiplayer_play_fighter_costume(p, UISND_CSS_SELECT, 0, MGAME_MELEE, "mewtwo", 3) != 0, "a costume without one plays the fighter's");
    f32 rb = rms(p, 4800) / def;
    printf("    costume 2's own call %.2f, costume 3 (the fighter's) %.2f of the default's level\n", (double)rc, (double)rb);
    check(rc > 0.2F && rc < 0.45F && rb > 0.5F && rb < 0.8F, "costume 2 says its own call (half the level), costume 3 the fighter's");
    rms(p, SEC);

    // none of his picks' clips exist: the layers play
    check(uiplayer_play_fighter(p, UISND_CSS_SELECT, 0, MGAME_MELEE, "ness") != 0 && rms(p, 4800) / def > 0.9F, "a fighter none of whose clips exist keeps the layers");
    rms(p, SEC);

    // a fighter without a call (pichu): his pick (at 2.0) starts at 2.0 s, not after any call
    check(uiplayer_play_fighter(p, UISND_CSS_SELECT, 0, MGAME_MELEE, "pichu") != 0, "a fighter without a name call plays his picks");
    check(rms(p, F(1.95)) < 1e-4F, "and nothing sounds before them");
    rms(p, F(2.0) - F(1.95));
    check(rms(p, 4800) > 0.05F, "his pick at 2.0 s starts at 2.0 s (delay 0 without a call)");
    rms(p, SEC);

    // cancel: an unlock of the player, another player's lock, the screen moving on, a rollback, a new lock-in
    uiplayer_play_fighter(p, UISND_CSS_SELECT, 0, MGAME_MELEE, "pichu");    // a pick at 2 s (no call: it starts then)
    uiplayer_play_fighter(p, UISND_CSS_SELECT, 1, MGAME_MELEE, "pichu");
    rms(p, 4800);
    uiplayer_play_fighter(p, UISND_BACK, 0, -1, NULL);
    f32 single = rms(p, LONG);                                            // through 2 s: only player 1's remains
    check(single > 0.03F, "an unlock of player 0 leaves player 1's pending pick");
    rms(p, SEC);
    uiplayer_play_fighter(p, UISND_CSS_SELECT, 0, MGAME_MELEE, "pichu");
    uiplayer_play_fighter(p, UISND_CSS_SELECT, 1, MGAME_MELEE, "pichu");
    rms(p, 4800);
    uiplayer_play_fighter(p, UISND_CONFIRM, -1, -1, NULL);
    check(rms(p, LONG) < 1e-4F, "the select screen being over (confirm) cancels everyone's");
    u32 hr = uiplayer_play_fighter(p, UISND_CSS_SELECT, 2, MGAME_MELEE, "pichu");
    rms(p, 4800);
    uiplayer_cancel(p, hr);
    check(hr != 0 && rms(p, LONG) < 1e-4F, "a rollback's cancel (the handle) takes the pending pick");
    u32 hf = uiplayer_play_fighter(p, UISND_CSS_SELECT, 2, MGAME_MELEE, "fox");   // (the announcer's call, then picks)
    rms(p, 480);
    uiplayer_cancel(p, hf);
    rms(p, 480);   // (the 2 ms fade)
    check(hf != 0 && rms(p, LONG) < 1e-4F, "a rollback's cancel takes the announcer's call (still sounding) and the pending picks");
    rms(p, SEC);
    uiplayer_play_fighter(p, UISND_CSS_SELECT, 3, MGAME_MELEE, "pichu");
    rms(p, 4800);
    uiplayer_play_fighter(p, UISND_CSS_SELECT, 3, MGAME_MELEE, "pichu");     // locked again: the first one's pick is cut
    f32 one = rms(p, LONG);
    check(one > single * 0.8F && one < single * 1.25F, "a new lock-in of the player cuts its last picks (one pick sounds, not two)");
    rms(p, SEC);

    // settings: sound off, the effects volume
    uiplayer_volumes(p, 0.0F, 1.0F);
    uiplayer_play_fighter(p, UISND_CSS_SELECT, 0, MGAME_MELEE, "fox");
    check(rms(p, 4800) < 1e-6F, "sound off: the picks are silent too");
    uiplayer_volumes(p, 1.0F, 0.5F);
    rms(p, 9600);
    uiplayer_play_fighter(p, UISND_CSS_SELECT, 0, MGAME_MELEE, "fox");
    f32 half = rms(p, 4800);
    check(half > 0.02F && half < def * r0 * 0.7F, "the effects volume applies");
    uiplayer_destroy(p);
}

int main(void)
{
    sm_cache_mkdirs(TMP);
    run_a();
    run_b();
    printf(s_fail ? "FAIL: %d\n" : "ok\n", s_fail);
    return s_fail ? 1 : 0;
}
