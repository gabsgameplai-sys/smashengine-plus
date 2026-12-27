// frontend_victory — the victory motions' sounds on the character select (victory.h, uiplayer.h; FRONTEND §3.19).
//
//   frontend_victory
//
//   A. the index: its header (another version or none: stale), rows by time, a motion's "plays nothing" row, the clamps,
//      a later read of a game replacing its sets; the motion names ("win_2" -> "win2", "appeal_hi_r" -> "appeal_hi"), a
//      fighter's set for its motion and the live model's fallbacks (another win from the next one round, the tail), none
//      for a fighter the index doesn't list.
//   B. select_sounds.toml's top-level keys: source = "victory" | "picks", victory_start = "after_call" | "lock" (unset by
//      default; a bad value named), still version 2 (its fighters' picks read as before), a later file's over an earlier's.
//   C. the player, on its own mixer rendered offline (nothing audible): by default a locked fighter with victory sounds
//      plays the announcer's call and the motion's events from the lock-in (no shift: the model unwaited), instead of
//      its picks, while picks still start after the call; "lock" is the same; with victory_start = "after_call" the
//      events start from the call's end (its length + UIPLAYER_PICK_GAP; the select motion's shift, uiplayer_select_delay);
//      the motion the app names (motion_fn) chooses the set, a motion the fighter lacks its fallback; a fighter whose
//      motion plays nothing keeps its picks; source = "picks" plays the picks; an unlock, the screen moving on and a
//      rollback's cancel take the pending events (and the shift), a new lock-in cuts the last one's.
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
#include "victory.h"

static int s_fail;

static void check(bool ok, const char *what)
{
    printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) s_fail++;
}

#define TMP "/tmp/smashengine/victory/test"

static bool write_text(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    if (!f) return false;
    fputs(text, f);
    fclose(f);
    return true;
}

static bool near(f32 a, f32 b) { return fabsf(a - b) < 1e-4F; }

#define HDR VIC_INDEX_MAGIC " 2 melee\n"

// --- A. the index ----------------------------------------------------------------------------------------------

static void run_a(void)
{
    printf("A: the index\n");
    VicTable t;
    vic_init(&t);
    const char *idx = HDR
        "# fighter\tmotion\ttime_s\tclip\tgain\tpitch\tsound\tvoice\torigin\n"
        "fox\twin1\t0.5\tfox/1.wav\t0.5\t0\tsfx_2\t1\tscript\n"
        "fox\twin1\t0.25\tfox/0.wav|fox/2.wav\t1.5\t30\tsfx_1|sfx_3\t0\tscript\n"
        "fox\twin_2\t1.0\tfox/3.wav\t1\t0\tsfx_4\t0\tfallback:name\n"
        "fox\tselected\t-1\t-\t0\t0\t-\t0\tscript\n"
        "falco\twin1\t-1\t-\t0\t0\t-\t0\tscript\n"
        "bad line\n";
    check(vic_parse(&t, MGAME_MELEE, idx, strlen(idx)) == 4, "an index: four sets (fox win1, win2, selected; falco win1)");
    const VicSet *s = vic_find(&t, MGAME_MELEE, "fox", "win1");
    check(s && s->n == 2, "fox's win1 has its two events");
    if (s && s->n == 2) {
        const VicSound *a = &t.ev[s->first], *b = &t.ev[s->first + 1];
        check(near(a->at, 0.25F) && near(b->at, 0.5F), "by time (the file's order isn't)");
        check(!strcmp(a->clip, "fox/0.wav|fox/2.wav"), "a random sound's choices kept");
        check(near(a->gain, 1.0F) && near(a->pitch, 24.0F) && near(b->gain, 0.5F) && b->voice && !a->voice, "gain, pitch clamped; the voice flag");
    }
    s = vic_find(&t, MGAME_MELEE, "fox", "win2");
    check(s && s->n == 1 && t.ev[s->first].fallback, "\"win_2\" is win2; a fallback row is marked");
    s = vic_find(&t, MGAME_MELEE, "fox", "selected");
    check(s && s->n == 0, "a motion that plays nothing: a set with no events");
    check(vic_find(&t, MGAME_MELEE, "fox", "win_1") == vic_find(&t, MGAME_MELEE, "fox", "win1"), "Ultimate's spelling asks for the same set");
    s = vic_find(&t, MGAME_MELEE, "fox", "win3");
    check(s && !strcmp(s->motion, "win1"), "win3 (missing) -> win1 (the next one round)");
    s = vic_find(&t, MGAME_MELEE, "fox", "appeal_hi_r");
    check(s && !strcmp(s->motion, "win1"), "a missing taunt -> the wins first (the model's tail)");
    s = vic_find(&t, MGAME_MELEE, "fox", NULL);
    check(s && !strcmp(s->motion, "win1"), "no motion named: the game's default (win1; SSB64 \"selected\")");
    check(!vic_find(&t, MGAME_MELEE, "mewtwo", "win1"), "a fighter the index doesn't list: none");
    check(!vic_find(&t, MGAME_BRAWL, "fox", "win1"), "another game's: none");
    // a costume's own set (its own voice bank: "<fighter>@c<NN>"), else the fighter's
    const char *idxc = HDR "fox\twin1\t0.1\tfox/0.wav\t1\t0\tvc\t1\tscript\n"
                           "fox@c03\twin1\t0.1\tfox/5.wav\t1\t0\tvc\t1\tscript\n";
    VicTable tc;
    vic_init(&tc);
    check(vic_parse(&tc, MGAME_MELEE, idxc, strlen(idxc)) == 2, "a costume's set: a set of its own");
    s = vic_find_costume(&tc, MGAME_MELEE, "fox", 3, "win1");
    check(s && s->n == 1 && !strcmp(tc.ev[s->first].clip, "fox/5.wav"), "costume 3: its own set");
    s = vic_find_costume(&tc, MGAME_MELEE, "fox", 3, "win2");
    check(s && !strcmp(s->fighter, "fox@c03") && !strcmp(s->motion, "win1"), "costume 3, a motion it lacks: its own set's fallback");
    s = vic_find_costume(&tc, MGAME_MELEE, "fox", 2, "win1");
    check(s && !strcmp(tc.ev[s->first].clip, "fox/0.wav"), "costume 2 (no set of its own): the fighter's");
    check(vic_find_costume(&tc, MGAME_MELEE, "fox", -1, "win1") == vic_find(&tc, MGAME_MELEE, "fox", "win1"), "no costume: the fighter's");
    vic_free(&tc);
    char m[24];
    vic_norm_motion("appeal_lw_r", m, sizeof m);
    check(!strcmp(m, "appeal_lw"), "appeal_lw_r -> appeal_lw");
    vic_norm_motion("win_3_wait", m, sizeof m);
    check(!strcmp(m, "win3_wait"), "win_3_wait -> win3_wait");
    check(!strcmp(vic_default_motion(MGAME_SSB64), "selected") && !strcmp(vic_default_motion(MGAME_ULTIMATE), "win1"), "the defaults");
    const char *idx2 = HDR "fox\twin1\t0.1\tfox/9.wav\t1\t0\tx\t0\tscript\n";
    check(vic_parse(&t, MGAME_MELEE, idx2, strlen(idx2)) == 1, "a game read again ...");
    s = vic_find(&t, MGAME_MELEE, "fox", "win1");
    check(s && s->n == 1 && !strcmp(t.ev[s->first].clip, "fox/9.wav") && !vic_find(&t, MGAME_MELEE, "falco", "win1"), "... replaces its sets");
    const char *old = VIC_INDEX_MAGIC " 0 melee\nfox\twin1\t0.1\tfox/9.wav\t1\t0\tx\t0\tscript\n";
    check(vic_parse(&t, MGAME_MELEE, old, strlen(old)) < 0, "another version: stale");
    check(vic_parse(&t, MGAME_MELEE, "fox\twin1\n", 9) < 0, "no header: stale");
    check(vic_load(&t, MGAME_MELEE, TMP "/none.tsv") == 0, "a missing file: none");
    vic_free(&t);
}

// --- B. select_sounds.toml's keys --------------------------------------------------------------------------------

static void run_b(void)
{
    printf("B: source and victory_start\n");
    SelPicks t;
    char err[200];
    selpicks_init(&t);
    const char *v = "version = 2\n[melee.fox]\nsounds = [ { id = \"melee:sfx_1\" } ]\n";
    check(selpicks_parse(&t, v, strlen(v), err, sizeof err) == 1 && t.source == SELP_SOURCE_UNSET && t.start == SELP_START_UNSET,
          "no key: unset (victory, after the call)");
    selpicks_free(&t);
    const char *k = "version = 2\nsource = \"picks\"\nvictory_start = \"lock\"\n[melee.fox]\nsounds = [ { id = \"melee:sfx_1\" } ]\n";
    check(selpicks_parse(&t, k, strlen(k), err, sizeof err) == 1 && t.source == SELP_SOURCE_PICKS && t.start == SELP_START_LOCK && !err[0],
          "source = \"picks\", victory_start = \"lock\"; the fighters' picks still read");
    const char *k2 = "source = \"victory\"\n";
    check(selpicks_parse(&t, k2, strlen(k2), err, sizeof err) == 0 && t.source == SELP_SOURCE_VICTORY && t.start == SELP_START_LOCK &&
              selpicks_find(&t, "melee", "fox"), "a later file's source over the earlier's (its picks and other key kept)");
    SelPicks c;
    selpicks_copy(&c, &t);
    check(c.source == SELP_SOURCE_VICTORY && c.start == SELP_START_LOCK, "copied with the keys");
    selpicks_free(&c);
    const char *bad = "source = \"both\"\n";
    selpicks_parse(&t, bad, strlen(bad), err, sizeof err);
    check(strstr(err, "line 1") && strstr(err, "source") && t.source == SELP_SOURCE_VICTORY, "a bad value: named, the setting kept");
    const char *intable = "[melee.fox]\nsource = \"picks\"\nsounds = [ { id = \"melee:sfx_1\" } ]\n";
    selpicks_parse(&t, intable, strlen(intable), err, sizeof err);
    check(t.source == SELP_SOURCE_VICTORY && strstr(err, "unknown key"), "source in a fighter's table: not the top-level key");
    selpicks_free(&t);
}

// --- C. the player ----------------------------------------------------------------------------------------------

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

static void tone(const char *path, double hz, double amp, double secs)
{
    u32 n = (u32)(secs * 48000.0);
    s16 *d = malloc(n * sizeof(s16));
    for (u32 i = 0; i < n; i++) d[i] = (s16)(amp * 32767.0 * sin(2.0 * 3.14159265 * hz * i / 48000.0));
    au_wav_write_s16(path, d, n, 1, 48000);
    free(d);
}

#define SEC 48000u
#define NAME_SEC 0.3
#define D (NAME_SEC + UIPLAYER_PICK_GAP)
#define F(t) ((u32)((t) * 48000.0 + 0.5))

static const char *s_motion;   // what motion_fn answers (NULL: nothing)
static s32 s_asked_port = -9;
static bool motion_fn(void *u, s32 port, s32 game, const char *fighter, char *out, size_t n)
{
    (void)u, (void)game, (void)fighter;
    s_asked_port = port;
    if (!s_motion) return false;
    snprintf(out, n, "%s", s_motion);
    return true;
}

static void picks_file(const char *head)
{
    char b[600];
    snprintf(b, sizeof b, "%sversion = 2\n[melee.fox]\nsounds = [ { id = \"melee:sfx_9\", at = 0.0 } ]\n[melee.falco]\nsounds = [ { id = \"melee:sfx_9\", at = 0.0 } ]\n", head);
    write_text(TMP "/select_sounds.toml", b);
}

static void run_c(void)
{
    printf("C: the player\n");
    sm_cache_set_root(TMP "/cache");
    const char *vd = TMP "/cache/melee/sysaudio/victory";
    sm_cache_mkdirs(TMP "/cache/melee/sysaudio/victory/fox");
    sm_cache_mkdirs(TMP "/cache/melee/sysaudio/picks");
    sm_cache_mkdirs(TMP "/cache/melee/sysaudio/names");
    sm_cache_mkdirs(TMP "/user");
    (void)vd;
    tone(TMP "/cache/melee/sysaudio/victory/fox/0.wav", 440, 0.5, 0.2);
    tone(TMP "/cache/melee/sysaudio/victory/fox/1.wav", 440, 0.5, 0.2);
    tone(TMP "/cache/melee/sysaudio/picks/sfx_9.wav", 550, 0.5, 0.2);
    tone(TMP "/cache/melee/sysaudio/names/fox.wav", 330, 0.5, NAME_SEC);
    tone(TMP "/cache/melee/sysaudio/names/falco.wav", 330, 0.5, NAME_SEC);
    tone(TMP "/user/default.wav", 220, 0.8, 0.2);
    write_text(TMP "/cache/melee/sysaudio/victory/index.tsv", HDR
               "fox\twin1\t0.0\tfox/0.wav\t1\t0\ts0\t0\tscript\n"
               "fox\twin1\t0.5\tfox/0.wav|fox/1.wav\t1\t0\ts0|s1\t1\tscript\n"
               "fox\twin2\t1.0\tfox/1.wav\t1\t0\ts1\t0\tscript\n"
               "fox@c03\twin2\t0.2\tfox/1.wav\t1\t0\ts1\t1\tscript\n"
               "fox\tselected\t-1\t-\t0\t0\t-\t0\tscript\n"
               "falco\twin1\t-1\t-\t0\t0\t-\t0\tscript\n");
    picks_file("victory_start = \"after_call\"\n");   // (the old timeline first: the opt-in)
    UiPlayer *p = uiplayer_create();
    uiplayer_set_balance(p, (UiPlayerBalance){ false, false, false });   // (the timing at the clips' own levels: the balance is checked by frontend_cssbalance)
    uiplayer_volumes(p, 1.0F, 1.0F);
    rms(p, 4096);
    UiSndMap m;
    uisnd_map_init(&m);
    char err[200];
    const char *mt = "[sounds]\ncss_select = \"default.wav\"\n";
    uisnd_map_parse(&m, mt, strlen(mt), TMP "/user", err, sizeof err);
    uiplayer_set_map(p, &m);
    uiplayer_load_picks(p, NULL, TMP);
    uiplayer_set_motion_fn(p, motion_fn, NULL);
    check(uiplayer_victory(p) && vic_find(uiplayer_victory(p), MGAME_MELEE, "fox", "win1"), "the cache's index read with the picks");
    uiplayer_play_fighter(p, UISND_CSS_SELECT, 0, MGAME_MELEE, "mewtwo");   // (the map's layers: the reference level)
    f32 def = rms(p, 4800);
    rms(p, SEC);

    // fox, motion win1: the call at once, then the motion's events at D + 0 and D + 0.5 (not his pick)
    s_motion = "win1";
    u32 h = uiplayer_play_fighter(p, UISND_CSS_SELECT, 1, MGAME_MELEE, "fox");
    check(h != 0 && s_asked_port == 1, "a lock-in asks for the player's select motion (motion_fn, its port)");
    f32 r0 = rms(p, 4800) / def;
    check(r0 > 0.5F && r0 < 0.8F, "the announcer's call at once (alone)");
    check(near(uiplayer_select_delay(p, 1), (f32)D) && uiplayer_victory_after_call(p), "after_call: the select motion's shift is the call's end (+ the gap)");
    rms(p, F(NAME_SEC) - 4800);
    check(rms(p, F(D) - F(NAME_SEC)) < 1e-4F, "silent until the call has ended");
    f32 r1 = rms(p, 4800) / def;
    check(r1 > 0.5F && r1 < 0.8F, "the motion's first event (0 s) at the call's end, not the pick (one tone, the pick would add)");
    rms(p, F(D + 0.2) - F(D) - 4800);
    check(rms(p, F(D + 0.5) - F(D + 0.2)) < 1e-4F, "silent until the next event");
    check(rms(p, 4800) / def > 0.5F, "the second event (a random one of two clips) at D + 0.5 s");
    rms(p, SEC);
    check(uiplayer_status(p).victory == 1, "counted as a victory play");

    // the motion the app names: win2 (its event at 1.0 s); a missing one falls back (win3 -> win1)
    s_motion = "win2";
    uiplayer_play_fighter(p, UISND_CSS_SELECT, 1, MGAME_MELEE, "fox");
    rms(p, F(NAME_SEC));
    check(rms(p, F(D + 0.95) - F(NAME_SEC)) < 1e-4F, "win2: nothing after the call before its 1.0 s event (not win1's 0 s one)");
    check(rms(p, F(0.1)) > 0.05F, "win2's event at D + 1.0 s");
    rms(p, SEC);
    // a costume with a set of its own (fox@c03: win2's event at 0.2 s) plays it; another costume the fighter's
    uiplayer_play_fighter_costume(p, UISND_CSS_SELECT, 1, MGAME_MELEE, "fox", 3);
    rms(p, F(NAME_SEC));
    check(rms(p, F(D + 0.15) - F(NAME_SEC)) < 1e-4F, "costume 3: nothing after the call before its own 0.2 s event");
    check(rms(p, F(0.1)) > 0.05F, "costume 3: its own set's event at D + 0.2 s (not the fighter's at 1.0 s)");
    rms(p, SEC);
    uiplayer_play_fighter_costume(p, UISND_CSS_SELECT, 1, MGAME_MELEE, "fox", 2);
    rms(p, F(NAME_SEC));
    check(rms(p, F(D + 0.95) - F(NAME_SEC)) < 1e-4F, "costume 2 (no set of its own): the fighter's win2, nothing before 1.0 s");
    rms(p, SEC);
    s_motion = "win3";
    uiplayer_play_fighter(p, UISND_CSS_SELECT, 1, MGAME_MELEE, "fox");
    rms(p, F(D));
    check(rms(p, 4800) / def > 0.5F, "win3 (the fighter lacks it): its fallback win1 plays (its 0 s event)");
    rms(p, SEC);

    // a motion that plays nothing: the picks
    s_motion = "selected";
    uiplayer_play_fighter(p, UISND_CSS_SELECT, 1, MGAME_MELEE, "fox");
    check(near(uiplayer_select_delay(p, 1), 0.0F), "a motion with no sounds: no shift (the picks play)");
    rms(p, F(D));
    check(rms(p, 4800) / def > 0.5F, "... its pick at the call's end");
    rms(p, SEC);
    s_motion = NULL;
    uiplayer_play_fighter(p, UISND_CSS_SELECT, 1, MGAME_MELEE, "falco");
    check(near(uiplayer_select_delay(p, 1), 0.0F), "falco (his win1 plays nothing): his picks");
    rms(p, SEC);

    // cancels: an unlock, the screen moving on, a rollback's handle, a new lock-in
    s_motion = "win2";
    uiplayer_play_fighter(p, UISND_CSS_SELECT, 2, MGAME_MELEE, "fox");
    rms(p, 4800);
    uiplayer_play_fighter(p, UISND_BACK, 2, -1, NULL);
    check(near(uiplayer_select_delay(p, 2), 0.0F), "an unlock: no shift");
    rms(p, 480);
    check(rms(p, F(D + 1.3)) < 1e-4F, "an unlock takes the call and the pending event");
    uiplayer_play_fighter(p, UISND_CSS_SELECT, 2, MGAME_MELEE, "fox");
    uiplayer_play_fighter(p, UISND_CSS_SELECT, 3, MGAME_MELEE, "fox");
    rms(p, 4800);
    uiplayer_play_fighter(p, UISND_CONFIRM, -1, -1, NULL);
    rms(p, 480);
    check(rms(p, F(D + 1.3)) < 1e-4F && near(uiplayer_select_delay(p, 3), 0.0F), "the screen moving on takes everyone's");
    u32 hr = uiplayer_play_fighter(p, UISND_CSS_SELECT, 2, MGAME_MELEE, "fox");
    rms(p, 4800);
    uiplayer_cancel(p, hr);
    rms(p, 480);
    check(hr && rms(p, F(D + 1.3)) < 1e-4F && near(uiplayer_select_delay(p, 2), 0.0F), "a rollback's cancel takes them (and the shift)");
    s_motion = "win1";
    uiplayer_play_fighter(p, UISND_CSS_SELECT, 2, MGAME_MELEE, "fox");
    rms(p, F(D) - F(0.05));
    uiplayer_play_fighter(p, UISND_CSS_SELECT, 2, MGAME_MELEE, "fox");   // locked again before the first event
    f32 one = rms(p, F(D) + 4800 - F(0.05));                            // the new call + its 0 s event (the first's cut)
    rms(p, SEC);
    uiplayer_play_fighter(p, UISND_CSS_SELECT, 2, MGAME_MELEE, "fox");
    f32 ref = rms(p, F(D) + 4800 - F(0.05));
    check(fabsf(one - ref) < ref * 0.2F, "a new lock-in cuts the last one's pending events");
    rms(p, SEC);

    // the default (victory_start unset): the timeline from the lock-in with the call, no shift, the model unwaited
    picks_file("");
    uiplayer_load_picks(p, NULL, TMP);
    check(!uiplayer_victory_after_call(p), "the default: no after_call (the model's select motion starts at the lock-in)");
    s_motion = "win1";
    uiplayer_play_fighter(p, UISND_CSS_SELECT, 1, MGAME_MELEE, "fox");
    check(near(uiplayer_select_delay(p, 1), 0.0F), "the default: no shift");
    check(rms(p, 4800) / def > r0 * 1.2F, "its 0 s event sounds with the call (louder than the call alone)");
    rms(p, F(0.2) - 4800);
    check(rms(p, F(0.3) - F(0.2)) / def > 0.5F, "the call alone after the 0.2 s event");
    check(rms(p, F(0.5) - F(0.3)) < 1e-4F, "then silence until 0.5 s (not D + 0.5)");
    check(rms(p, 4800) / def > 0.5F, "the second event at 0.5 s from the lock-in");
    rms(p, SEC);
    s_motion = "selected";
    uiplayer_play_fighter(p, UISND_CSS_SELECT, 1, MGAME_MELEE, "fox");
    rms(p, 4800);
    check(rms(p, F(D) - 4800 - 480) / def < 0.8F, "the default: a fighter's picks still wait for the call (the call alone first)");
    rms(p, 480);
    check(rms(p, 4800) / def > 0.5F, "... and start at its end");
    rms(p, SEC);
    // "lock": the same as the default
    picks_file("victory_start = \"lock\"\n");
    uiplayer_load_picks(p, NULL, TMP);
    s_motion = "win1";
    uiplayer_play_fighter(p, UISND_CSS_SELECT, 1, MGAME_MELEE, "fox");
    check(near(uiplayer_select_delay(p, 1), 0.0F) && !uiplayer_victory_after_call(p), "victory_start = \"lock\": no shift (the default's synonym)");
    check(rms(p, 4800) / def > r0 * 1.2F, "its 0 s event sounds with the call");
    rms(p, SEC);

    // source = "picks": the picks only
    picks_file("source = \"picks\"\n");
    uiplayer_load_picks(p, NULL, TMP);
    const u32 nv = uiplayer_status(p).victory;
    uiplayer_play_fighter(p, UISND_CSS_SELECT, 1, MGAME_MELEE, "fox");
    check(near(uiplayer_select_delay(p, 1), 0.0F) && uiplayer_status(p).victory == nv, "source = \"picks\": no victory play");
    rms(p, F(D));
    check(rms(p, 4800) / def > 0.5F, "... his pick at the call's end");
    rms(p, SEC);
    uiplayer_destroy(p);
}

int main(void)
{
    sm_cache_mkdirs(TMP);
    run_a();
    run_b();
    run_c();
    printf(s_fail ? "FAIL: %d\n" : "ok\n", s_fail);
    return s_fail ? 1 : 0;
}
