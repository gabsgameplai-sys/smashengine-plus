// frontend_uisnd — the menus' sounds (FRONTEND §3.19; uisnd.h, uiplayer.h).
//
//   frontend_uisnd [--rom smash_64.z64]
//
//   A. the map (ui_sounds.toml): every form of an entry (a game's sound, an own file, a table with a volume, "none"),
//      the top-level keys, errors with their line, unknown actions and keys ignored; the user's file over the
//      shipped one action by action; data/ui_sounds.toml parses and names a game's sound for every action.
//   B. the player: an own WAV plays at its volume (a rendered RMS), "none" is silent and stops the fallback, an
//      unset action falls back (css_costume -> cursor -> stage_move), `players = "local"` keeps others' silent, an
//      action's new sound cuts its last one, a cancel stops it, sound off (master 0) renders silence.
//   C. the triggers (uisnd_diff) on hand-made states: a join, a hover, a lock (and its hover the same tick: one
//      sound), a costume, START, the stage cursor and pick, backing out, the popups; a content switch makes none.
//   D. a real session (SSB64's content; SKIPs without the ROM) with the audio's rollback queue (au_fx.h) as its
//      presenter: a scripted character select and stage select make each action's sound once, on the tick it
//      changes; a rollback resimulated with the same inputs replays none and cancels none; resimulated with other
//      inputs, the mispredicted sound is cancelled and the real one spawned.
//   E. the narrators' live effects on the name calls (the extracted clips are dry; claims brawl.audio.aux-*): Brawl's rings on past the clip, another game's (Melee's) stops with it;
//      the renders go to /tmp/smashengine/reverb/uiplayer_<game>_name.wav. SKIPs a game whose name call isn't in the
//      cache (sysaudio extracts them).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_clip.h"
#include "au_fx.h"
#include "au_wav.h"
#include "fsession.h"
#include "sm_cache.h"
#include "manifest.h"
#include "sm_cache.h"
#include "sm_path.h"
#include "ssb64_rom.h"
#include "uiplayer.h"
#include "uisnd.h"
#include "sm_imagepath.h"

static int s_fail;

static void check(bool ok, const char *what)
{
    printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) s_fail++;
}

#define TMP "/tmp/smashengine/uisounds/test"

static bool write_text(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    if (!f) return false;
    fputs(text, f);
    fclose(f);
    return true;
}

// --- A. the map --------------------------------------------------------------------------------------------

static void run_a(void)
{
    printf("A: the map\n");
    UiSndMap m;
    uisnd_map_init(&m);
    const char *text = "# a comment\n"
                       "version = 1\n"
                       "volume = 0.5   # every UI sound\n"
                       "players = \"local\"\n"
                       "\n"
                       "[sounds]\n"
                       "css_hover = \"melee:sfx_174\"\n"
                       "css_select = { sound = \"brawl:snd_se_system_fixed\", volume = 0.8 }\n"
                       "confirm = 'sounds/ready.ogg'\n"
                       "back = \"none\"\n"
                       "wobble = \"melee:sfx_1\"   # no such action: ignored\n"
                       "stage_move = { volume = 3, sound = \"sm4sh:swap\", colour = 2 }\n";
    char err[200] = "";
    int r = uisnd_map_parse(&m, text, strlen(text), "/content", err, sizeof err);
    check(r == 0, "a map with every form parses");
    if (r) printf("  (%s)\n", err);
    check(m.volume == 0.5F && m.local_only, "volume and players");
    s32 g;
    char name[UISND_REF_MAX];
    check(uisnd_ref_parse(&m.e[UISND_CSS_HOVER], &g, name, sizeof name) == UISND_REF_GAME && g == MGAME_MELEE && !strcmp(name, "sfx_174"),
          "\"melee:sfx_174\": Melee's sfx_174");
    check(uisnd_ref_parse(&m.e[UISND_CSS_SELECT], &g, name, sizeof name) == UISND_REF_GAME && g == MGAME_BRAWL &&
              !strcmp(name, "snd_se_system_fixed") && fabsf(m.e[UISND_CSS_SELECT].volume - 0.8F) < 1e-6F,
          "a table: Brawl's snd_se_system_fixed at 0.8");
    check(uisnd_ref_parse(&m.e[UISND_CONFIRM], &g, name, sizeof name) == UISND_REF_FILE && !strcmp(name, "/content/sounds/ready.ogg"),
          "an own file, relative to the map's folder");
    check(m.e[UISND_BACK].set && uisnd_ref_parse(&m.e[UISND_BACK], &g, name, sizeof name) == UISND_REF_NONE, "\"none\": set, silent");
    check(m.e[UISND_STAGE_MOVE].volume == 2.0F && uisnd_ref_parse(&m.e[UISND_STAGE_MOVE], &g, name, sizeof name) == UISND_REF_GAME &&
              g == MGAME_SM4SH,
          "a volume over 2 is held at 2; an unknown table key is ignored");
    check(!m.e[UISND_FORWARD].set && uisnd_ref_parse(&m.e[UISND_FORWARD], &g, name, sizeof name) == UISND_REF_NONE, "an action not named: unset");
    check(uisnd_ref_parse_ref("nonsense", "/content", &g, name, sizeof name) == UISND_REF_NONE, "neither a game's sound nor an audio file: nothing");
    check(uisnd_ref_parse_ref("/abs/x.WAV", "/content", &g, name, sizeof name) == UISND_REF_FILE && !strcmp(name, "/abs/x.WAV"), "an absolute path stays");
    check(uisnd_ref_parse_ref("name", "/content", &g, name, sizeof name) == UISND_REF_NAME, "\"name\": the fighter's narrator call");
    // layers: a list of strings and tables, each with its volume and delay
    UiSndMap lm;
    uisnd_map_init(&lm);
    const char *lt = "[sounds]\nconfirm = [\"brawl:a\", { sound = \"brawl:b\", volume = 0.5, delay = 0.25 }, \"name\"]\n";
    check(uisnd_map_parse(&lm, lt, strlen(lt), "/content", err, sizeof err) == 0, "a list of layers parses");
    UiSndLayer ly[UISND_LAYERS];
    s32 nl = uisnd_layers(&lm.e[UISND_CONFIRM], ly);
    check(nl == 3 && !strcmp(ly[0].ref, "brawl:a") && ly[0].delay == 0.0F && !strcmp(ly[1].ref, "brawl:b") && ly[1].volume == 0.5F &&
              ly[1].delay == 0.25F && !strcmp(ly[2].ref, "name"),
          "three layers: their sounds, volumes and delays");
    static const struct { const char *text; s32 line; } kBad[] = {
        { "version = 2\n", 1 },
        { "[sounds]\ncss_hover = melee:sfx_1\n", 2 },
        { "[sounds]\n\nconfirm = \"x.wav\n", 3 },
        { "[sounds]\nback = { volume = 1 }\n", 2 },
        { "players = \"some\"\n", 1 },
        { "[sounds]\nconfirm = \"x.wav\" junk\n", 2 },
        { "[sounds]\nconfirm = [\"a.wav\", \"b.wav\", \"c.wav\", \"d.wav\", \"e.wav\"]\n", 2 },
        { "[sounds]\nconfirm = [{ sound = \"a.wav\", delay = 9 }]\n", 2 },
        { "[sounds]\nconfirm = []\n", 2 },
    };
    for (u32 i = 0; i < SM_ARRAY_COUNT(kBad); i++) {
        UiSndMap b;
        uisnd_map_init(&b);
        char want[16];
        snprintf(want, sizeof want, "line %d:", (int)kBad[i].line);
        err[0] = 0;
        bool bad = uisnd_map_parse(&b, kBad[i].text, strlen(kBad[i].text), "", err, sizeof err) == -1 && !strncmp(err, want, strlen(want));
        printf("    %s\n", err);
        check(bad, "a malformed map fails with its line");
    }
    // the user's over the shipped, action by action
    sm_cache_mkdirs(TMP "/data"), sm_cache_mkdirs(TMP "/user");   // (portable: no shell)
    write_text(TMP "/data/ui_sounds.toml", "version = 1\n[sounds]\ncss_hover = \"ultimate:se_system_cursor\"\nback = \"ultimate:se_system_cancel\"\n");
    write_text(TMP "/user/ui_sounds.toml", "[sounds]\nback = \"my_back.wav\"\n");
    UiSndMap mm;
    uisnd_map_init(&mm);
    check(uisnd_map_load_dir(&mm, TMP "/data", err, sizeof err) == 1 && uisnd_map_load_dir(&mm, TMP "/user", err, sizeof err) == 1 &&
              uisnd_map_load_dir(&mm, TMP "/nowhere", err, sizeof err) == 0,
          "the shipped map, the user's over it, a folder without one");
    check(!strcmp(mm.e[UISND_CSS_HOVER].ref, "ultimate:se_system_cursor") && !strcmp(mm.e[UISND_BACK].ref, "my_back.wav") &&
              !strcmp(mm.e[UISND_BACK].dir, TMP "/user"),
          "the user's back replaces the shipped one (and resolves in the user's folder); the hover stays");
    // the shipped default
    UiSndMap d;
    uisnd_map_init(&d);
    err[0] = 0;
    r = uisnd_map_load_dir(&d, SM_SOURCE_DIR "/data", err, sizeof err);
    check(r == 1, "data/ui_sounds.toml parses");
    if (r != 1) printf("  (%s)\n", err);
    bool all = true;
    for (s32 a = 0; a < UISND_COUNT; a++)
        if (a != UISND_PAUSE && a != UISND_UNPAUSE) all &= uisnd_ref_parse(&d.e[a], &g, name, sizeof name) == UISND_REF_GAME;
    check(all, "it names a game's sound for every menu action");
    check(!d.e[UISND_PAUSE].set && !d.e[UISND_UNPAUSE].set, "pause and unpause unset: the paused game's own sound");
    check(uisnd_layers(&d.e[UISND_CONFIRM], ly) == 2 && uisnd_layers(&d.e[UISND_CSS_SELECT], ly) == 2 && !strcmp(ly[1].ref, "name"),
          "Brawl's layers: the confirm with the crowd, the select with the fighter's name");
}

// --- B. the player -----------------------------------------------------------------------------------------

static f32 rms(UiPlayer *p, u32 frames)
{
    f32 *buf = calloc((size_t)frames * 2, sizeof(f32));
    uiplayer_render_add(p, buf, frames);
    f64 s = 0;
    for (u32 i = 0; i < frames * 2; i++) s += (f64)buf[i] * buf[i];
    free(buf);
    return (f32)sqrt(s / (frames * 2));
}

static void run_b(void)
{
    printf("B: the player\n");
    // a 0.2 s 440 Hz tone at half scale
    enum { N = 9600 };
    static s16 tone[N];
    for (u32 i = 0; i < N; i++) tone[i] = (s16)(16384.0 * sin(2.0 * 3.14159265 * 440.0 * i / 48000.0));
    check(au_wav_write_s16(TMP "/user/tone.wav", tone, N, 1, 48000), "an own WAV written");
    UiPlayer *p = uiplayer_create();
    uiplayer_volumes(p, 1.0F, 1.0F);
    rms(p, 4096);   // (the mixer's start-up fade)
    UiSndMap m;
    uisnd_map_init(&m);
    const char *text = "[sounds]\nconfirm = \"tone.wav\"\nstage_move = { sound = \"tone.wav\", volume = 0.5 }\nback = \"none\"\n"
                       "css_hover = \"melee:no_such_clip_anywhere\"\n";
    char err[200];
    check(uisnd_map_parse(&m, text, strlen(text), TMP "/user", err, sizeof err) == 0, "a map with an own file");
    uiplayer_set_map(p, &m);
    UiPlayerStatus st = uiplayer_status(p);
    check(st.clips == 1 && st.missing == 1, "one clip loaded (shared by two actions), one game sound missing");
    check(uiplayer_play(p, UISND_CONFIRM, -1) != 0, "confirm plays");
    f32 full = rms(p, 4800);
    check(full > 0.2F, "and is heard");
    rms(p, 9600);
    check(uiplayer_play(p, UISND_STAGE_MOVE, 0) != 0, "stage_move plays the same clip at its volume");
    f32 half = rms(p, 4800);
    printf("    rms %.3f, at volume 0.5 %.3f\n", (double)full, (double)half);
    check(fabsf(half / full - 0.5F) < 0.05F, "half as loud");
    rms(p, 9600);
    check(uiplayer_play(p, UISND_BACK, 0) == 0 && !strcmp(uiplayer_source(p, UISND_CSS_COSTUME), TMP "/user/tone.wav"),
          "\"none\" is silent; css_costume (unset) falls back through cursor to stage_move's clip");
    check(uiplayer_source(p, UISND_BACK) == NULL && uiplayer_play(p, UISND_CSS_HOVER, 0) == 0,
          "a game's sound nothing has is silent (and doesn't fall back)");
    u32 h = uiplayer_play(p, UISND_CONFIRM, 1);
    uiplayer_cancel(p, h);
    rms(p, 480);
    check(rms(p, 4800) < 1e-4F, "a cancelled sound stops (a rollback's)");
    u32 h1 = uiplayer_play(p, UISND_CONFIRM, 0);
    rms(p, 960);
    u32 h2 = uiplayer_play(p, UISND_CONFIRM, 0);
    rms(p, 960);
    check(h1 && h2 && h1 != h2 && rms(p, 2400) < full * 1.3F, "an action's new sound cuts its last one");
    rms(p, 9600);
    m.local_only = true;
    uiplayer_set_map(p, &m);
    uiplayer_set_local(p, 0x01);
    check(uiplayer_play(p, UISND_CONFIRM, 1) == 0 && uiplayer_play(p, UISND_CONFIRM, 0) != 0 && uiplayer_play(p, UISND_CONFIRM, -1) != 0,
          "players = \"local\": another machine's player is silent; this one's and the screen's play");
    rms(p, 9600);
    uiplayer_volumes(p, 0.0F, 1.0F);
    uiplayer_play(p, UISND_CONFIRM, 0);
    check(rms(p, 4800) < 1e-6F, "sound off: silence");
    // layers: two at once (louder than one), a delayed one starting at its time, a cancel taking the waiting one too
    uiplayer_volumes(p, 1.0F, 1.0F);
    m.local_only = false;
    const char *lt = "[sounds]\nconfirm = [\"tone.wav\", \"tone.wav\"]\nforward = [{ sound = \"tone.wav\", delay = 0.5 }]\n"
                     "css_select = [\"tone.wav\", \"name\"]\n";
    check(uisnd_map_parse(&m, lt, strlen(lt), TMP "/user", err, sizeof err) == 0, "a map with layers");
    uiplayer_set_map(p, &m);
    rms(p, 9600);
    uiplayer_play(p, UISND_CONFIRM, 0);
    f32 two = rms(p, 4800);
    printf("    one layer %.3f, two %.3f\n", (double)full, (double)two);
    check(two > full * 1.8F, "two layers together");
    rms(p, 9600);
    check(uiplayer_play(p, UISND_FORWARD, 0) != 0 && rms(p, 19200) < 1e-4F && rms(p, 9600) > 0.1F, "a delayed layer: silent for 0.5 s, then heard");
    rms(p, 9600);
    u32 hd = uiplayer_play(p, UISND_FORWARD, 0);
    rms(p, 4800);
    uiplayer_cancel(p, hd);
    check(rms(p, 24000) < 1e-4F, "a cancel takes the layer still waiting too");
    check(uiplayer_play_fighter(p, UISND_CSS_SELECT, 0, MGAME_MELEE, "no_such_fighter_anywhere") != 0 && rms(p, 4800) > 0.2F,
          "a name call nothing has: the other layers still play");
    uiplayer_destroy(p);
}

// --- C. the triggers ---------------------------------------------------------------------------------------

static FsState s_a, s_b;

static void css_base(void)
{
    memset(&s_a, 0, sizeof s_a);
    s_a.phase = SESSION_CSS;
    MenuState *m = &s_a.menus;
    for (s32 p = 0; p < UI_MAX_PLAYERS; p++) m->pick[p] = 3, m->costume[p] = CSS_COSTUME_DEFAULT;
    m->active[0] = 1;
    m->hover = 1;
    m->stocks = 3;
    s_a.party.picker = -1;
    s_a.party.chooser = -1;
    s_b = s_a;
}

static bool diff_is(s32 n_want, const s32 *actions, const s32 *ports, const char *what)
{
    UiSndTrig t[UISND_MAX_TRIGS];
    s32 n = uisnd_diff(&s_a, &s_b, t);
    bool ok = n == n_want;
    for (s32 i = 0; ok && i < n; i++) ok = t[i].action == actions[i] && t[i].port == (ports[i] < 0 ? UISND_NOBODY : (u32)ports[i]);
    if (!ok) {
        printf("    got %d:", (int)n);
        for (s32 i = 0; i < n; i++) printf(" %s/%d", kUiSndActionNames[t[i].action], (int)t[i].port);
        printf("\n");
    }
    check(ok, what);
    return ok;
}
#define ONE(a, p, what) diff_is(1, (const s32[]){ a }, (const s32[]){ p }, what)

static void run_c(void)
{
    printf("C: the triggers\n");
    css_base();
    diff_is(0, NULL, NULL, "nothing changed: no sound");
    s_b.menus.active[1] = 1;
    ONE(UISND_FORWARD, 1, "P2 joins: forward");
    css_base();
    s_b.menus.active[0] = 0;
    ONE(UISND_BACK, 0, "P1 leaves: back");
    css_base();
    s_b.menus.pick[0] = 4;
    ONE(UISND_CSS_HOVER, 0, "P1 onto another fighter: css_hover");
    css_base();
    s_b.menus.game[0] = MGAME_MELEE;
    ONE(UISND_CSS_HOVER, 0, "the same cell in another game: css_hover");
    css_base();
    s_a.menus.hover = 0;
    ONE(UISND_CSS_HOVER, 0, "back onto the fighter from nowhere: css_hover");
    css_base();
    s_b.menus.hover = 0;
    diff_is(0, NULL, NULL, "off every fighter: no sound");
    css_base();
    s_b.menus.pick[0] = 4, s_b.menus.ready[0] = 1;
    ONE(UISND_CSS_SELECT, 0, "a hover and a lock on one tick: the lock alone");
    css_base();
    s_b.menus.costume[0] = 2;
    ONE(UISND_CSS_COSTUME, 0, "X: css_costume");
    css_base();
    s_b.menus.pick[0] = 4, s_b.menus.costume[0] = 1;
    ONE(UISND_CSS_HOVER, 0, "another fighter resets the costume: the hover only");
    css_base();
    s_a.menus.ready[0] = s_b.menus.ready[0] = 1;
    s_b.menus.costume[0] = 1;
    ONE(UISND_CSS_COSTUME, 0, "a locked player's costume: css_costume");
    css_base();
    s_a.menus.ready[0] = 1;
    ONE(UISND_BACK, 0, "B unlocks: back");
    // Half n Half: each of a player's two locks and unlocks sounds as a normal pick's does
    css_base();
    s_a.menus.hnh = s_b.menus.hnh = 1;
    s_b.menus.second = 1;
    ONE(UISND_CSS_SELECT, 0, "Half n Half: the first fighter locked: css_select");
    s_a.menus = s_b.menus;
    s_b.menus.ready[0] = 1;
    ONE(UISND_CSS_SELECT, 0, "Half n Half: the second fighter locked: css_select");
    s_a.menus = s_b.menus;
    s_b.menus.ready[0] = 0;
    ONE(UISND_BACK, 0, "Half n Half: the second unlocked (B): back");
    s_a.menus = s_b.menus;
    s_b.menus.second = 0;
    ONE(UISND_BACK, 0, "Half n Half: the first taken back (B on the unlocked second): back");
    css_base();
    s_b.menus.second = 1;
    diff_is(0, NULL, NULL, "outside Half n Half the first-lock bit alone makes no sound");
    // the Random button (FRONTEND §3.13 "Random")
    css_base();
    s_b.menus.hover = 0, s_b.menus.rnd_hover = 1;
    ONE(UISND_CSS_HOVER, 0, "onto the Random button: css_hover");
    s_a.menus = s_b.menus;
    diff_is(0, NULL, NULL, "resting on the Random button: no sound");
    s_b.menus.rnd_hover = 0;
    diff_is(0, NULL, NULL, "off the Random button onto nothing: no sound");
    css_base();
    s_a.menus.hover = 0, s_a.menus.rnd_hover = s_b.menus.rnd_hover = 1;
    s_b.menus.hover = 0, s_b.menus.pick[0] = 9, s_b.menus.ready[0] = 1, s_b.menus.rnd_pick = 1;
    ONE(UISND_CSS_SELECT, 0, "A on the Random button: css_select (the event carries the picked fighter)");
    s_a.menus = s_b.menus;
    s_b.menus.pick[0] = 11;
    ONE(UISND_CSS_SELECT, 0, "A on it again while locked: another fighter, css_select");
    s_a.menus = s_b.menus;
    s_b.menus.ready[0] = 0, s_b.menus.rnd_pick = 0, s_b.menus.hover = 1, s_b.menus.rnd_hover = 0;
    ONE(UISND_BACK, 0, "B after a random pick: back");
    css_base();
    s_a.menus.ready[0] = s_b.menus.ready[0] = 1;
    s_b.menus.rnd_hover = 1;
    ONE(UISND_CSS_HOVER, 0, "a locked player's cursor onto the Random button: css_hover");
    css_base();
    s_b.menus.stocks = 4;
    ONE(UISND_CURSOR, -1, "the stock count: cursor");
    css_base();
    s_b.menus.pick[0] = 5, s_b.menus.active[1] = 1, s_b.menus.pick[1] = 7;
    diff_is(2, (const s32[]){ UISND_FORWARD, UISND_CSS_HOVER }, (const s32[]){ 1, 0 }, "two players at once: each one's");
    css_base();
    s_a.menus.active[1] = s_b.menus.active[1] = 1, s_a.menus.hover = s_b.menus.hover = 3;
    s_b.menus.pick[0] = 5, s_b.menus.pick[1] = 6;
    diff_is(1, (const s32[]){ UISND_CSS_HOVER }, (const s32[]){ 0 }, "two hovers on one tick: one sound");
    css_base();
    s_a.menus.ready[0] = s_b.menus.ready[0] = 1;
    s_a.menus.css_phase = CSS_READY;
    s_b.phase = SESSION_STAGE;
    s_b.menus.css_phase = CSS_START;
    s_b.party.picker = 0;
    ONE(UISND_CONFIRM, -1, "START: confirm (the stage select opens)");
    // the stage select
    css_base();
    s_a.phase = s_b.phase = SESSION_STAGE;
    s_a.party.picker = s_b.party.picker = 0;
    s_a.stagesel.pick[0] = 2, s_b.stagesel.pick[0] = 3;
    ONE(UISND_STAGE_MOVE, 0, "the picker's cursor onto another stage: stage_move");
    s_b.stagesel.pick[0] = 2, s_b.party.page = 1;
    ONE(UISND_STAGE_MOVE, 0, "another page: stage_move");
    s_a.party.page = 1, s_b.party.page = 1, s_b.stagesel.swipe = STAGESEL_SWIPE_TICKS - 1, s_b.stagesel.pick[0] = 4;
    diff_is(0, NULL, NULL, "the tiles swiping past the cursor after a page: no stage_move");
    s_a.stagesel.swipe = 1, s_b.stagesel.swipe = 0, s_b.stagesel.pick[0] = 5;
    ONE(UISND_STAGE_MOVE, 0, "after the swipe: stage_move again");
    s_a.party.page = 0, s_a.stagesel.swipe = 0, s_a.stagesel.pick[0] = 2, s_b.stagesel.pick[0] = 2;
    s_b.party.page = 0, s_b.stagesel.locked[0] = 1, s_b.phase = SESSION_LOADING;
    ONE(UISND_STAGE_SELECT, 0, "a stage picked: stage_select");
    s_b.phase = SESSION_STAGE, s_b.party.popup = PARTY_POPUP_TRACK, s_b.party.chooser = 0;
    ONE(UISND_STAGE_PICK, 0, "a stage picked that opens the music choice: stage_pick (not the popup's forward)");
    s_b.party.popup = PARTY_POPUP_NONE, s_b.party.chooser = -1;
    s_b.stagesel.locked[0] = 0, s_b.phase = SESSION_CSS;
    ONE(UISND_BACK, 0, "B: back to the character select");
    // the popups
    css_base();
    s_a.phase = s_b.phase = SESSION_STAGE;
    s_a.party.picker = s_b.party.picker = 0;
    s_a.stagesel.locked[0] = 1, s_b.stagesel.locked[0] = 1;
    s_b.party.popup = PARTY_POPUP_TRACK, s_b.party.chooser = 0, s_b.party.seq = 1;
    ONE(UISND_FORWARD, 0, "the track popup opens: forward");
    s_a.party = s_b.party;
    s_b.party.cursor = 1;
    ONE(UISND_CURSOR, 0, "its cursor: cursor");
    s_b.party.cursor = 0, s_b.party.locked = 1;
    ONE(UISND_CONFIRM, 0, "its choice: confirm");
    s_b.party.locked = 0, s_b.party.popup = PARTY_POPUP_NONE;
    ONE(UISND_BACK, 0, "B closes it: back");
    s_a.party.locked = 1;
    s_b.phase = SESSION_LOADING;
    diff_is(0, NULL, NULL, "it closes after its choice, the flow going on: no sound");
    // the results
    css_base();
    s_a.phase = SESSION_RESULTS;
    ONE(UISND_FORWARD, -1, "the results go on: forward");
    // the match's pause
    css_base();
    s_a.phase = s_b.phase = SESSION_MATCH;
    s_b.menus.paused = 1, s_b.menus.pause_owner = 2;
    ONE(UISND_PAUSE, 2, "START pauses: pause, the owner's");
    s_a.menus = s_b.menus;
    s_b.menus.paused = 0, s_b.menus.pause_owner = -1;
    ONE(UISND_UNPAUSE, 2, "resumed: unpause");
    s_b.phase = SESSION_CSS;
    diff_is(0, NULL, NULL, "quit to the character select: no unpause");
    css_base();
    s_b.menus.pick[0] = 4;
    s_b.content_epoch = 1;
    diff_is(0, NULL, NULL, "a content switch: no sounds");
}

// --- D. a real session, rolled back ------------------------------------------------------------------------

typedef struct Count {
    u32 spawned[UISND_COUNT], cancelled[UISND_COUNT];
    u64 first[UISND_COUNT];
} Count;
static Count s_count;

static bool w_want(void *u, const SimEvent *ev)
{
    (void)u;
    return ev->kind == SM_EV_UI;
}
static void w_spawn(void *u, FxInst *fi)
{
    (void)u;
    u32 a = fi->ev.args[0];
    if (a < UISND_COUNT) {
        if (!s_count.spawned[a]) s_count.first[a] = fi->tick;
        s_count.spawned[a]++;
    }
}
static void w_cancel(void *u, FxInst *fi)
{
    (void)u;
    if (fi->ev.args[0] < UISND_COUNT) s_count.cancelled[fi->ev.args[0]]++;
}

static FxQueue s_fx;
static void hk_begin(void *u, u64 t) { fx_step_begin(u, t); }
static void hk_event(void *u, const SimEvent *ev) { fx_event(u, ev); }
static void hk_end(void *u, u64 t) { fx_step_end(u, t); }
static void hk_loaded(void *u, u64 t) { fx_rollback(u, t); }

// The script: P1 joins, wanders over the roster, changes costume, locks, P2 joins and leaves, START, the stage
// select's cursor, a pick.
static PadFrame script(u64 t, s32 p, bool alt)
{
    PadFrame f;
    memset(&f, 0, sizeof f);
    if (p == 0) {
        if (t == 2 || t == 60 || t == 120) f.buttons = PAD_A;
        if (t >= 10 && t < 24) f.sx = 127;   // (across the first cells: the roster is as wide as the cells are, and the lock below needs the cursor on one)
        if (t >= 40 && t < 50 && !alt) f.sx = -127;   // (alt: the cursor stays: a mispredicted hover)
        if (t == 55) f.buttons = PAD_X;
        if (t == 100) f.buttons = PAD_B;
        if (t == 130) f.buttons = PAD_START;
        if (t >= 150 && t < 170) f.sx = 127, f.sy = 50;
        if (t == 200) f.buttons = PAD_A;
    } else if (p == 1) {
        if (t == 70) f.buttons = PAD_A;
        if (t == 80) f.buttons = PAD_B;
    }
    return f;
}

static void step(FSession *fs, bool alt)
{
    PadFrame in[SESSION_MAX_PLAYERS];
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++) {
        in[p] = script(fs->st.tick, p, alt);
        if (fsession_barrier_waiting(fs)) in[p] = pad_sys(PAD_SYS_READY);
    }
    fsession_step(fs, in);
}

static void run_d(const char *rom)
{
    printf("D: a session's menu sounds under rollback\n");
    char err[256];
    if (ssb64_rom_open(rom, err, sizeof err)) {
        printf("  SKIP: %s\n", err);
        return;
    }
    static Manifest man;
    static SessionContent c;
    if (manifest_load(&man, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) printf("  (no manifest: %s)\n", err);
    if (session_content_load_ssb64(&c, &man, err, sizeof err)) {
        printf("  FAIL: %s\n", err);
        s_fail++;
        return;
    }
    FSession *fs = calloc(1, sizeof *fs);
    fsession_init(fs, &c, (FSessionAssets){ NULL, NULL }, 7);
    fsession_set_room(fs, 0x03);
    FxHooks h = { NULL, w_want, w_spawn, w_cancel, NULL, NULL };
    fx_init(&s_fx, &h);
    fs->present[FSESSION_PRESENT_AUDIO] = (FSessionPresent){ &s_fx, hk_begin, hk_event, hk_end, hk_loaded , NULL};
    memset(&s_count, 0, sizeof s_count);
    // straight through, to tick 220
    size_t sz = fsession_state_size();
    u8 *snap = malloc(sz);
    u64 snap_tick = 0;
    while (fs->st.tick < 220) {
        if (fs->st.tick == 35) fsession_save(fs, snap), snap_tick = fs->st.tick;
        step(fs, false);
        fx_finalize(&s_fx, fs->st.tick > 30 ? fs->st.tick - 30 : 0);   // (a netplay-like confirmation lag)
    }
    printf("   ");
    for (s32 a = 0; a < UISND_COUNT; a++) printf(" %s %u@%llu", kUiSndActionNames[a], s_count.spawned[a], (unsigned long long)s_count.first[a]);
    printf("\n    phase %u, picker %d, locked %d\n", fs->st.phase, (int)fs->st.party.picker, fs->st.party.picker >= 0 ? fs->st.stagesel.locked[fs->st.party.picker] : -1);
    check(s_count.spawned[UISND_FORWARD] >= 2 && s_count.first[UISND_FORWARD] == 2, "the joins: forward, P1's on tick 2");
    check(s_count.spawned[UISND_CSS_HOVER] >= 2, "the roster crossed: css_hover each time the fighter changes");
    check(s_count.spawned[UISND_CSS_COSTUME] == 1 && s_count.first[UISND_CSS_COSTUME] == 55, "X: one css_costume on tick 55");
    check(s_count.spawned[UISND_CSS_SELECT] == 2 && s_count.first[UISND_CSS_SELECT] == 60, "the locks on ticks 60 and 120: css_select");
    check(s_count.spawned[UISND_BACK] == 2, "P2 leaving and P1 unlocking: back");
    check(s_count.spawned[UISND_CONFIRM] == 1 && s_count.first[UISND_CONFIRM] == 130, "START on tick 130: one confirm");
    check(s_count.spawned[UISND_STAGE_MOVE] >= 1, "the stage cursor: stage_move");
    check(s_count.spawned[UISND_STAGE_SELECT] == 1 && s_count.first[UISND_STAGE_SELECT] >= 200, "the pick: stage_select");
    u32 total0 = 0, cancelled0 = 0;
    for (s32 a = 0; a < UISND_COUNT; a++) total0 += s_count.spawned[a], cancelled0 += s_count.cancelled[a];
    check(cancelled0 == 0, "no rollback: nothing cancelled");
    // a rollback to tick 35 (within FX_LIFE of nothing final... the queue keeps 24 ticks): resimulate 36..55 alike
    FSession *rs = calloc(1, sizeof *rs);
    *rs = *fs;
    fx_clear(&s_fx);
    memset(&s_count, 0, sizeof s_count);
    rs->present[FSESSION_PRESENT_AUDIO] = (FSessionPresent){ &s_fx, hk_begin, hk_event, hk_end, hk_loaded , NULL};
    fsession_load(rs, snap);
    while (rs->st.tick < 50) step(rs, false);   // the predicted run (the cursor goes back left from 40)
    Count pred = s_count;
    u8 *snap2 = malloc(sz);
    memcpy(snap2, snap, sz);
    fsession_load(rs, snap2);   // roll back to 35, resimulate with the same inputs
    while (rs->st.tick < 50) step(rs, false);
    u32 again = 0, canc = 0;
    for (s32 a = 0; a < UISND_COUNT; a++) again += s_count.spawned[a] - pred.spawned[a], canc += s_count.cancelled[a];
    check(pred.spawned[UISND_CSS_HOVER] >= 1, "the predicted ticks 36..49 hover");
    check(again == 0 && canc == 0, "resimulated with the same inputs: nothing replayed, nothing cancelled");
    fsession_load(rs, snap2);   // roll back again: the real inputs were others (the cursor stayed)
    while (rs->st.tick < 50) step(rs, true);
    u32 canc2 = 0;
    for (s32 a = 0; a < UISND_COUNT; a++) canc2 += s_count.cancelled[a];
    printf("    mispredicted: %u cancelled\n", canc2);
    check(canc2 >= 1 && s_count.cancelled[UISND_CSS_HOVER] == canc2, "resimulated with other inputs: the mispredicted hovers are cancelled");
    free(snap);
    free(snap2);
    free(rs);
    free(fs);
    (void)snap_tick;
    (void)total0;
}

// --- E. the narrators' effects on the name calls --------------------------------------------------------------

static void run_e(void)
{
    printf("E: the name calls through their narrators' effects\n");
    UiSndMap m;
    uisnd_map_init(&m);
    char err[256];
    const char *lt = "[sounds]\ncss_select = \"name\"\n";
    check(uisnd_map_parse(&m, lt, strlen(lt), TMP, err, sizeof err) == 0, "a map with the name call alone");
    static const struct { s32 game; bool fx; } kGames[] = { { MGAME_BRAWL, true }, { MGAME_MELEE, false } };
    enum { FRAMES = AU_RATE * 4 };
    f32 *buf = calloc((size_t)FRAMES * 2, sizeof(f32));
    for (u32 g = 0; g < sizeof kGames / sizeof kGames[0]; g++) {
        const char *key = kManifestGameKeys[kGames[g].game];
        char rel[128], path[1200];
        snprintf(rel, sizeof rel, "%s/sysaudio/names/mario.wav", key);
        FILE *f = sm_cache_path(path, sizeof path, rel) ? fopen(path, "rb") : NULL;
        if (!f) {
            printf("  SKIP %s: no %s in the cache\n", key, rel);
            continue;
        }
        fclose(f);
        UiPlayer *p = uiplayer_create();
        uiplayer_set_map(p, &m);
        uiplayer_volumes(p, 1.0F, 1.0F);
        rms(p, 2048);   // (past the mixer's start-up fade)
        memset(buf, 0, sizeof(f32) * 2 * FRAMES);
        check(uiplayer_play_fighter(p, UISND_CSS_SELECT, 0, kGames[g].game, "mario") != 0, "Mario's name call plays");
        uiplayer_render_add(p, buf, FRAMES);
        // the clip's own end (the extracted dry clip's length) and the last audible frame of the render
        u32 end = 0, nf = 0, nch = 0, rate = 0;
        f = fopen(path, "rb");
        fseek(f, 0, SEEK_END);
        long len = ftell(f);
        fseek(f, 0, SEEK_SET);
        u8 *bytes = malloc((size_t)len);
        bool rd = fread(bytes, 1, (size_t)len, f) == (size_t)len;
        fclose(f);
        s16 *clip = rd ? au_clip_decode(bytes, (u32)len, &nf, &nch, &rate) : NULL;
        free(bytes);
        if (clip && rate) end = (u32)((u64)nf * AU_RATE / rate);
        free(clip);
        u32 last = 0;
        f64 tail = 0.0;
        for (u32 i = 0; i < FRAMES; i++) {
            if (fabsf(buf[2 * i]) > 1e-4F || fabsf(buf[2 * i + 1]) > 1e-4F) last = i;
            if (i > end + AU_RATE / 20 && i < end + AU_RATE * 3 / 10) tail += (f64)buf[2 * i] * buf[2 * i];
        }
        tail = sqrt(tail / (AU_RATE / 4));
        printf("    %s: clip %.2f s, sound until %.2f s, tail %.1f dB (+0.05..0.3 s)\n", key, (double)end / AU_RATE, (double)last / AU_RATE,
               tail > 0 ? 20.0 * log10(tail) : -200.0);
        char out[256];
        snprintf(out, sizeof out, "/tmp/smashengine/reverb/uiplayer_%s_name.wav", key);
        sm_cache_mkdirs("/tmp/smashengine/reverb");
        au_wav_write_f32(out, buf, FRAMES, 2, AU_RATE);
        if (kGames[g].fx) check(clip && last > end + AU_RATE / 4 && tail > 1e-3, "it rings on past the clip (its game's effects, live)");
        else check(clip && last <= end + AU_RATE / 100 && tail == 0.0, "another game's stops with the clip (no effects)");
        uiplayer_destroy(p);
    }
    free(buf);
}

int main(int argc, char **argv)
{
    const char *rom = SM_IMAGE_SSB64();
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--rom") && i + 1 < argc) rom = argv[++i];
    sm_cache_mkdirs(TMP);
    run_a();
    run_b();
    run_c();
    run_d(rom);
    run_e();
    printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
    return s_fail != 0;
}
