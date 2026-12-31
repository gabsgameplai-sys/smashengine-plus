// frontend_party — the party flow (research/ui/party_flow.md; ui/party.c, ui/stagesel.c, theme.h), in process.
//
//   frontend_party [--rom smash_64.z64]
//
// Runs (SSB64; the tests' theme fixtures, CMake's test_themes: tools/themes/make_samples.py --fixtures, the five
// themes data/themes shipped until 2026-10-03; A and D SKIP without them):
//   A. themes agreed between peers with different content folders: the host has the three samples; the other
//      peer's folder (made by the test) has the same song library, lacks Grid Minimal and a file Sine Party no longer names,
//      and holds a Night Drive whose blip.wav differs. Real netplay drivers (NP_LOOP, 40 +- 30 ms, 5% loss): both agree on
//      Sine Party alone, Night Drive left out with a note. Then the room plays: the stage select's picker picks Dream Land (featured), the track popup opens
//      with the menu music and the library's song there, and nobody chooses, a spectator joins while it is up, catches up and agrees at
//      every tick it steps (it sees the popup), and the timer's default (keep the menu music) is taken on every
//      machine. The match is quit from the pause menu: no theme popup after it.
//   B. the popups' defaults, the choosers leaving and the no contest, on a local session (three players, the
//      game decided for P1 by fsession_debug_popup): no popup over GAME! and the transition; the results' theme popup goes to a loser, who leaves (passes to the other loser), who
//      leaves too (passes to the one still here); the timer's default theme becomes the room's. Then two players,
//      one leaving in the match: the match ends, and no popup opens (a no contest).
//   E. backing out of the track popup: its chooser's B closes it and the stage select is back (not the
//      character select); the popup opens again, and its timer then goes on to LOADING.
//   F. the results' narrator: after a match P1 won (SSB64's stage), "the winner is..." (SM_CALL_WINNER_IS) on the
//      results screen's tick 81 and P1's name (SM_CALL_NAME, its game and kind) on 210, as SM_EV_NARRATE events of
//      SSB64; the same with a winner of another game than the stage's: that game's narrator and ticks; nothing after a no contest.
//   G. the winner's D-pad taunt record on the results screen (PartyState.rtaunt, for the pose-by-name box; synced: the winner's port only, not a
//      loser's, not a system frame; SSB64 has the up taunt only), the fighter boxes' draw-list commands and the snapshot round trip.
//   H. the winner fully controllable (resactor.h): a loser's input and an open theme popup don't reach the fighter (START leaves the screen); the stick walks it, X jumps it;
//      a rollback re-stepped with the corrected pads equals the straight run (state, camera, events); a load from past the ring or a late joiner gets a fresh actor;
//      PartyState is back to 32 bytes.
//   C. the picker draw: every player picks now and then; a player who left never does.
//   W3 (run_menu_song): the menu song's draw: odds near 80 / 20, the same song through select, LOADING, the match and results, a missing file, the wire.
//   W. weird themes (data/themes/README.md "Weird themes"): the shipped Downward Spiral DMCA and the keys' errors parse (no game
//      data); a night-only theme with a set stage the room lacks falls back to an alternative, START at night goes straight to
//      its LOADING with its track (no stage select), the content table carries it, and by day it isn't offered.
//   S. theme switching in a room (FRONTEND §5.22 "The theme switch"; real netplay, NP_LOOP, 40 +- 30 ms, 5% loss, two matches): the host's
//      pick at the character select and at the stage select is the room's at once on both peers; a pick and a day / night change landing in
//      LOADING are held by both (RoomState.theme_req, night_req) through the match, a spectator joining then has them from its snapshot, and
//      every machine takes them on the next character select; a pick in the second match waits for its end; every checksum agrees.
//   D. the sound map (themesnd.h): Sine Party's hit = boop.wav takes SSB64's and Melee's hit sounds, not their
//      voices; a file outside the agreed bits never plays; a malformed definition fails with its line.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bot.h"
#include "resactor.h"
#include "sm_start.h"
#include "netplay.h"
#include "sm_cache.h"
#include "sm_path.h"
#include "spectate.h"
#include "ssb64_rom.h"
#include "melee_sound.h"
#include "ssb64_sound.h"
#include "theme.h"
#include "themesnd.h"
#include "sm_imagepath.h"

#ifndef SM_TEST_THEMES
#define SM_TEST_THEMES "test_themes"   // (CMake's sm_test_themes names the build tree's)
#endif

#define MACH 3
#define MAX_FRAMES 6000
#define SUMS (MAX_FRAMES + 256)

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static SessionContent s_part;
static const SessionContent *s_parts[MGAME_COUNT];
static SessionContent s_contents[MACH];
static ThemeLib s_lib_a, s_lib_b;
static SessionThemeSet s_set_a, s_set_b;
static int s_fail;

static void check(bool ok, const char *what)
{
    printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) s_fail++;
}

// --- peer B's content folder -------------------------------------------------------------------------

static bool copy_file(const char *from, const char *to, bool alter)
{
    FILE *f = fopen(from, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8 *b = malloc((size_t)n + 1);
    bool ok = fread(b, 1, (size_t)n, f) == (size_t)n;
    fclose(f);
    if (alter && n > 100) b[n - 50] ^= 0x55;   // one sample changed: another copy of the "same" file
    FILE *o = ok ? fopen(to, "wb") : NULL;
    ok = o && fwrite(b, 1, (size_t)n, o) == (size_t)n;
    if (o) fclose(o);
    free(b);
    return ok;
}

static const char *tmp_root(void)
{
#if defined(SM_PARTY_SCRATCH)
    return SM_PARTY_SCRATCH;   // (CMake: this build tree's own, so another worktree's run can't leave its files in it)
#elif defined(_WIN32)
    static char p[512];
    snprintf(p, sizeof p, "%s/smashengine_party_test", getenv("TEMP") ? getenv("TEMP") : ".");
    return p;
#else
    return "/tmp/smashengine/themes/party_test";
#endif
}

// The other peer's folder: the same song library (songs.toml, playlist.toml and the files: every theme's), Sine Party without wobble.ogg (a file
// it doesn't name), Night Drive with blip.wav (its voice sound) changed, no Grid Minimal.
static bool make_folder_b(char *dir, size_t n)
{
    const char *samples = SM_TEST_THEMES;
    snprintf(dir, n, "%s", tmp_root());
    static const struct { const char *theme, *file; bool skip, alter; } k[] = {
        { ".", "songs.toml", 0, 0 }, { ".", "playlist.toml", 0, 0 }, { "songs", "dream_arp.ogg", 0, 0 }, { "songs", "pulse_march.mp3", 0, 0 },
        { "sine_party", "theme.toml", 0, 0 }, { "sine_party", "menu_loop.ogg", 0, 0 }, { "sine_party", "fanfare_up.wav", 0, 0 },
        { "sine_party", "triad_hit.mp3", 0, 0 }, { "sine_party", "wobble.ogg", 1, 0 }, { "sine_party", "boop.wav", 0, 0 },
        { "night_drive", "theme.toml", 0, 0 }, { "night_drive", "cruise.mp3", 0, 0 }, { "night_drive", "drift.ogg", 0, 0 },
        { "night_drive", "chime.wav", 0, 0 }, { "night_drive", "low_sweep.wav", 0, 0 }, { "night_drive", "blip.wav", 0, 1 },
        { "night_drive", "tick.wav", 0, 0 },
    };
    for (size_t i = 0; i < SM_ARRAY_COUNT(k); i++) {
        char d[600], from[700], to[700];
        snprintf(d, sizeof d, "%s/%s", dir, k[i].theme);
        if (!sm_cache_mkdirs(d)) return false;
        snprintf(to, sizeof to, "%s/%s", d, k[i].file);
        remove(to);
        if (k[i].skip) continue;
        snprintf(from, sizeof from, "%s/%s/%s", samples, k[i].theme, k[i].file);
        if (!copy_file(from, to, k[i].alter)) return false;
    }
    return true;
}

// --- netplay machines (frontend_spectate's harness) ----------------------------------------------------

typedef struct Mail { s32 len; u8 buf[NET_MAX_PACKET]; } Mail;
typedef struct Mach {
    Netplay *np;
    Bot bot;
    s32 bot_stream;
    bool live;
    Mail *box;
    u32 nbox, capbox;
    u64 sums[SUMS];
    bool have[SUMS];
    bool saw_popup;   // a view with the track popup up
} Mach;
static Mach s_m[MACH];
static s32 s_nm;
static u64 s_now;
static s32 s_rounds = 1;   // the bots' matches (run_s: two)

static void route(void *user, s32 dest, const u8 *buf, u32 len)
{
    (void)user;
    if (dest < 0 || len > NET_MAX_PACKET) return;
    for (s32 i = 0; i < s_nm; i++) {
        Mach *m = &s_m[i];
        if (!m->live || !m->np) continue;
        bool to = dest < NET_MAX_STREAMS ? m->np->me == dest : m->np->w.addr == (u8)dest;
        if (!to) continue;
        if (m->nbox == m->capbox) {
            m->capbox = m->capbox ? m->capbox * 2 : 256;
            m->box = realloc(m->box, sizeof *m->box * m->capbox);
        }
        m->box[m->nbox].len = (s32)len;
        memcpy(m->box[m->nbox].buf, buf, len);
        m->nbox++;
        return;
    }
}

static void on_sum(void *user, u64 tick, u64 sum)
{
    Mach *m = user;
    if (tick < SUMS) m->sums[tick] = sum, m->have[tick] = true;
}

static void mach_new(s32 i, s32 me, const SessionThemeSet *themes)
{
    Mach *m = &s_m[i];
    memset(m, 0, sizeof *m);
    NetplayConfig c;
    memset(&c, 0, sizeof c);
    c.mode = NP_LOOP;
    c.loop_send = route;
    c.loop_me = me;
    c.loop_addr = NET_SPEC_BASE;
    c.loop_streams = 2;
    c.loop_seed = 0x9a27ull;
    c.slots = 3;
    c.latency_ms = 40;
    c.jitter_ms = 30;
    c.loss_pct = 5;
    c.manifest = &s_manifest;
    s_contents[i] = s_content;
    c.content = &s_contents[i];
    c.parts = s_parts;
    c.cache = &s_cache;
    c.on_sum = on_sum;
    c.sum_user = m;
    c.themes = themes;
    char err[256];
    m->live = true;
    m->bot_stream = -2;
    m->np = netplay_create(&c, err, sizeof err);
    if (!m->np) printf("  netplay_create: %s\n", err), s_fail++, m->live = false;
}

static void mach_frame(Mach *m)
{
    if (!m->live) return;
    Netplay *np = m->np;
    for (u32 k = 0; k < m->nbox; k++) netplay_deliver(np, m->box[k].buf, (u32)m->box[k].len);
    m->nbox = 0;
    FSession *fs = netplay_fsession(np);
    PadFrame pad;
    memset(&pad, 0, sizeof pad);
    if (fs && np->me >= 0) {
        if (m->bot_stream != np->me) {
            bot_init(&m->bot, np->me);
            m->bot.rounds = s_rounds;
            m->bot.match_ticks = 400;   // quit from the pause menu: no popups after it
            m->bot.popup_pick = -1;     // nobody chooses: the timer's default
            m->bot_stream = np->me;
        }
        pad = bot_pad(&m->bot, fs);
    }
    netplay_frame(np, &pad, true, s_now);
    if (fs && fs->st.party.popup == PARTY_POPUP_TRACK) m->saw_popup = true;
}

static void run_a(void)
{
    printf("A: themes agreed between different folders; the track popup's default, a spectator joining in it\n");
    s_now = 1000;
    s_nm = 3;
    mach_new(0, 0, &s_set_a);
    mach_new(1, 1, &s_set_b);
    s_m[2].live = false;
    bool spawned = false, track_default = false, loading_seen = false;
    u64 popup_tick = 0, closed_tick = 0;
    u8 seq_after_track = 0;
    for (u32 f = 0; f < MAX_FRAMES; f++) {
        s_now += f % 3 == 0 ? 17 : 16;
        for (s32 i = 0; i < 3; i++) mach_frame(&s_m[i]);
        FSession *h = netplay_fsession(s_m[0].np);
        if (!h) continue;
        const PartyState *pa = &h->st.party;
        if (!popup_tick && pa->popup == PARTY_POPUP_TRACK) popup_tick = h->st.tick;
        // the spectator arrives just after the popup opens (it has 12 s)
        if (!spawned && popup_tick && h->st.tick > popup_tick + 30) {
            mach_new(2, -1, NULL);
            spawned = true;
        }
        if (popup_tick && !closed_tick && h->st.phase == SESSION_LOADING) {
            closed_tick = h->st.tick;
            track_default = pa->track == PARTY_TRACK_MENU;
            seq_after_track = pa->seq;
        }
        loading_seen |= h->st.phase == SESSION_MATCH;
        if (loading_seen && bot_done(&s_m[0].bot, h) && s_m[0].np->last_confirmed_tick > h->st.tick - 10) break;
    }
    const SessionContent *c0 = s_m[0].np->cfg.content, *c1 = s_m[1].np->cfg.content;
    printf("  agreed: %d theme(s)%s%s; note: %s\n", (int)c0->nthemes, c0->nthemes ? ": " : "", c0->nthemes ? c0->themes[0].label : "",
           s_m[0].np->cnote);
    check(c0->nthemes == 1 && c1->nthemes == 1 && !strcmp(c0->themes[0].label, "SINE PARTY"), "only Sine Party is every peer's, with the same files");
    check(strstr(s_m[0].np->cnote, "NIGHT DRIVE") != NULL, "the theme whose file differs is left out, with a note");
    u8 t0[SESSION_TABLE_MAX], t1[SESSION_TABLE_MAX];
    size_t n0 = session_content_table(c0, t0, sizeof t0), n1 = session_content_table(c1, t1, sizeof t1);
    check(n0 == n1 && !memcmp(t0, t1, n0), "both peers' content tables (themes included) are byte-identical");
    printf("  track popup at tick %llu, closed at %llu (%.1f s), track %s\n", (unsigned long long)popup_tick, (unsigned long long)closed_tick,
           (double)(closed_tick - popup_tick) / 60.0, track_default ? "the menu music" : "other");
    check(popup_tick && closed_tick >= popup_tick + PARTY_POPUP_TICKS, "nobody chose: the popup ran its timer");
    check(track_default, "its default: keep the menu music");
    FSession *h = netplay_fsession(s_m[0].np), *sp = s_m[2].live ? netplay_fsession(s_m[2].np) : NULL;
    check(h && h->st.party.seq == seq_after_track, "no theme popup after a match quit from the pause menu");
    check(s_m[2].saw_popup, "the spectator saw the popup up");
    u64 cmp = 0, cmp1 = 0, first = 0;
    bool same = true;
    for (u64 t = 0; t < SUMS; t++) {
        if (s_m[0].have[t] && s_m[1].have[t]) {
            cmp1++;
            if (s_m[0].sums[t] != s_m[1].sums[t]) same = false;
        }
        if (!s_m[0].have[t] || !s_m[2].have[t]) continue;
        if (!first) first = t;
        cmp++;
        if (s_m[0].sums[t] != s_m[2].sums[t]) same = false;
    }
    printf("  players agree at %llu ticks; the spectator steps from tick %llu: %llu ticks compared\n", (unsigned long long)cmp1,
           (unsigned long long)first, (unsigned long long)cmp);
    check(same && cmp > 0 && first < closed_tick, "every checksum agrees (the spectator's from within the popup)");
    check(sp && sp->content->nthemes == 1 && sp->content->themes[0].id == c0->themes[0].id, "the spectator has the agreed theme set");
    for (s32 i = 0; i < s_nm; i++) {
        if (s_m[i].np) netplay_destroy(s_m[i].np);
        free(s_m[i].box);
    }
    s_nm = 0;
}

// S. Theme switching in a room (FRONTEND §5.22 "The theme switch"): the host's picks and day / night under real netplay (NP_LOOP,
// 40 +- 30 ms, 5% loss), with a spectator joining while a pick is held.
static const FSession *mach_fs(s32 i) { return s_m[i].live && s_m[i].np ? netplay_fsession(s_m[i].np) : NULL; }
static void run_s(void)
{
    printf("S: theme switching in a room: picks at the character select, the stage select, LOADING and the match; day / night\n");
    s_now = 1000;
    s_nm = 3;
    s_rounds = 2;
    mach_new(0, 0, &s_set_a);
    mach_new(1, 1, &s_set_a);
    s_m[2].live = false;
    enum { S_CSS, S_CSS_WAIT, S_STAGE, S_STAGE_WAIT, S_LOADING, S_HELD, S_AFTER, S_MATCH2, S_SPEC2, S_DONE };
    s32 stage = S_CSS;
    u8 want[4] = { 0 };
    bool css_now = false, stage_now = false, held_seen = false, held_kept = true, spec_held = false, after_ok = false, match2_ok = false;
    bool night0 = false, never_in_match = true, spec2_ok = false;
    u64 held_from = 0, css_at = 0, css2_at = 0;
    s32 css_phase = 0, spec_after = 0;
    u32 frames = 0;
    for (; frames < 3 * MAX_FRAMES && stage != S_DONE; frames++) {
        const u32 f = frames;
        // LOADING waits for the asset workers, in real time: while a machine's are still building, each frame also waits a millisecond of
        // it (a busy machine would otherwise race the fake clock through LOADING and the room's timers)
        bool building = false;
        for (s32 i = 0; i < 3; i++) {
            const FSession *m = mach_fs(i);
            building |= m && s_m[i].np->me >= 0 && fsession_barrier_kind(m) == 2 && !s_m[i].np->assets_ready;
        }
        for (const u64 t = building ? netplay_now_ms() : 0; building && netplay_now_ms() - t < 1;) {}
        s_now += f % 3 == 0 ? 17 : 16;
        for (s32 i = 0; i < 3; i++) mach_frame(&s_m[i]);
        Netplay *h = s_m[0].np;
        const FSession *hs = mach_fs(0), *gs = mach_fs(1), *ss = mach_fs(2);
        if (!hs || !gs || !hs->content || hs->content->nthemes < 4) continue;
        const SessionContent *c = hs->content;
        const u8 cur = hs->st.party.theme;
        // (both views confirmed to within two ticks: what they show is what every peer has there)
    const bool settled = h->last_confirmed_tick + 2 >= hs->st.tick && s_m[1].np->last_confirmed_tick + 2 >= gs->st.tick;
        // (a theme of the room's that isn't `a`, `b`: the next pick)
#define S_OTHER(a, b) ((u8)(((a) + 1 == (b) ? (a) + 2 : (a) + 1) % (u32)c->nthemes))
        switch (stage) {
        case S_CSS:   // the character select: applied at once on both peers
            if (hs->st.phase == SESSION_CSS && hs->st.tick > 40) {
                want[0] = S_OTHER(cur, cur);
                netplay_request_theme(h, want[0]);
                stage = S_CSS_WAIT;
            }
            break;
        case S_CSS_WAIT:   // (the host's own view: its frame is never predicted)
            if (hs->st.party.theme == want[0] && !css_phase) css_phase = (s32)hs->st.phase + 1;
            if (settled && hs->st.party.theme == want[0] && gs->st.party.theme == want[0]) css_now = css_phase == SESSION_CSS + 1, stage = S_STAGE;
            break;
        case S_STAGE:   // the stage select: at once too
            if (hs->st.phase == SESSION_STAGE && !fsession_barrier_waiting(hs)) {
                want[1] = S_OTHER(cur, cur);
                netplay_request_theme(h, want[1]);
                stage = S_STAGE_WAIT;
            }
            break;
        case S_STAGE_WAIT:
            if (settled && hs->st.party.theme == want[1] && gs->st.party.theme == want[1]) stage_now = true, stage = S_LOADING;
            break;
        case S_LOADING:   // LOADING, its barrier done (the frame lands inside its window): held to the match's end, with the night frame
            if (hs->st.phase == SESSION_LOADING && !fsession_barrier_waiting(hs) && hs->st.timer > 12) {
                want[2] = S_OTHER(cur, cur);
                night0 = session_night(&hs->st);
                netplay_request_theme(h, want[2]);
                netplay_request_night(h, !night0);
                stage = S_HELD;
            }
            break;
        case S_HELD:
            if (hs->st.phase == SESSION_MATCH && settled) {
                const bool both = hs->st.room.theme_req == want[2] + 1 && gs->st.room.theme_req == want[2] + 1 && hs->st.room.night_req && gs->st.room.night_req;
                if (both && !held_from) held_from = hs->st.tick, held_seen = true;
                if (held_from) held_kept &= hs->st.party.theme == want[1] && gs->st.party.theme == want[1] && session_night(&hs->st) == night0;
                if (held_from && !s_m[2].live && hs->st.tick > held_from + 20) mach_new(2, -1, NULL);   // a spectator joins while it is held
                if (ss && ss->st.phase == SESSION_MATCH && ss->st.room.theme_req == want[2] + 1 && ss->st.room.night_req) spec_held = true;
            }
            if (held_from && hs->st.phase == SESSION_CSS && gs->st.tick > hs->st.phase_tick + 3 && settled) stage = S_AFTER;   // (applied on its first tick)   // (the bots quit the match from the pause menu)
            break;
        case S_AFTER:   // back on the character select: the held pick and day / night are the room's, on both peers
            after_ok = true;
            for (s32 i = 0; i < 2; i++) {
                const FSession *m = mach_fs(i);
                after_ok &= m && m->st.party.theme == want[2] && session_night(&m->st) != night0 && !m->st.room.theme_req && !m->st.room.night_req;
            }
            css_at = hs->st.phase_tick;
            stage = S_MATCH2;
            break;
        case S_MATCH2:   // a pick in the second match: the host's own stays unstamped until it is over, then the room's (its input delay later)
            if (hs->st.phase == SESSION_MATCH && !want[3]) {
                want[3] = S_OTHER(cur, cur);
                netplay_request_theme(h, want[3]);
            }
            if (want[3] && hs->st.phase == SESSION_MATCH) never_in_match &= hs->st.party.theme != want[3];
            if (want[3] && hs->st.phase == SESSION_CSS && gs->st.tick > hs->st.phase_tick + 12 && settled && bot_done(&s_m[0].bot, hs)) {
                match2_ok = hs->st.party.theme == want[3] && gs->st.party.theme == want[3];
                css2_at = hs->st.phase_tick;
                stage = S_SPEC2;
            }
            break;
        case S_SPEC2:   // (the spectator, behind: on that character select too)
            if (ss && ss->st.tick > css2_at + 12) spec2_ok = ss->st.party.theme == want[3], stage = S_DONE;
            break;
        }
#undef S_OTHER
        // the spectator (it steps confirmed ticks only, behind the players): on that character select, the same
        if (css_at && !spec_after && ss && ss->st.tick > css_at + 3 && ss->st.tick < css_at + 30)
            spec_after = 1 + (ss->st.party.theme == want[2] && session_night(&ss->st) != night0 && !ss->st.room.theme_req && !ss->st.room.night_req);
    }
    if (stage != S_DONE) printf("  (ran out of frames at step %d)\n", (int)stage);
    printf("  themes %u (css), %u (stage select), %u (LOADING, held from tick %llu), %u (second match)\n", (unsigned)want[0], (unsigned)want[1],
           (unsigned)want[2], (unsigned long long)held_from, (unsigned)want[3]);
    check(css_now, "a pick at the character select is the room's at once, on both peers");
    check(stage_now, "a pick at the stage select too");
    check(held_seen, "a pick and a day / night change landing in LOADING are held by both peers (RoomState.theme_req, night_req)");
    check(held_kept, "... and the match keeps its theme and its day / night");
    check(spec_held, "a spectator joining while they are held has them (its snapshot)");
    check(after_ok, "after the match both peers are on the held theme and day / night, nothing held");
    check(spec_after == 2, "the spectator too, on the same character select");
    if (!match2_ok || !never_in_match) printf("  (second match: %s; host on %u)\n", never_in_match ? "never applied in it" : "APPLIED in it", (unsigned)(mach_fs(0) ? mach_fs(0)->st.party.theme : 255));
    check(match2_ok && never_in_match, "a pick in the second match waits for its end, then is both peers'");
    check(spec2_ok, "and the spectator's");
    bool same = true;
    u64 n01 = 0, n02 = 0;
    for (u64 t = 0; t < SUMS; t++) {
        if (s_m[0].have[t] && s_m[1].have[t]) n01++, same &= s_m[0].sums[t] == s_m[1].sums[t];
        if (s_m[0].have[t] && s_m[2].have[t]) n02++, same &= s_m[0].sums[t] == s_m[2].sums[t];
    }
    printf("  compared %llu ticks (guest), %llu (spectator)\n", (unsigned long long)n01, (unsigned long long)n02);
    check(same && n01 > 0 && n02 > 0, "every checksum agrees through every switch");
    for (s32 i = 0; i < s_nm; i++) {
        if (s_m[i].np) netplay_destroy(s_m[i].np);
        free(s_m[i].box);
        s_m[i].box = NULL;
    }
    s_nm = 0;
    s_rounds = 1;
}

// --- local sessions ------------------------------------------------------------------------------------

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

static SessionContent s_local;

static FSession *local_match(s32 players, u32 seed)
{
    FSession *fs = calloc(1, sizeof *fs);
    fsession_init(fs, &s_local, (FSessionAssets){ get_assets, &s_cache }, seed);
    fsession_set_room(fs, (u8)((1u << players) - 1u));
    MenuState *m = &fs->st.menus;
    for (s32 p = 0; p < players; p++) m->active[p] = m->ready[p] = 1, m->pick[p] = (s16)session_cell_find_in(&s_local, "mario", MGAME_SSB64), m->game[p] = MGAME_SSB64;
    m->stage = (s16)s_local.default_stage[MGAME_SSB64];
    MatchDesc d = fsession_desc_from_menus(fs);
    fsession_start_loading(fs, &d);
    return fs;
}

// Steps with neutral pads (ready frames on a barrier); `gone` streams send their gone frame once.
static void steps(FSession *fs, s32 n, u8 gone, const PadFrame *press)
{
    for (s32 i = 0; i < n; i++) {
        MatchKey k;
        if (fsession_pending_key(fs, &k)) asset_cache_get(&s_cache, &k, true);
        PadFrame in[SESSION_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++) {
            if (fsession_barrier_waiting(fs)) in[p] = pad_sys(PAD_SYS_READY);
            if (press && i == 0) in[p].buttons |= press[p].buttons;
            if ((gone >> p) & 1u) in[p] = pad_sys(PAD_SYS_GONE);
        }
        fsession_step(fs, in);
    }
}

static void run_b(void)
{
    printf("B: the theme popup's default and its choosers leaving; a no contest\n");
    s_local.flags |= SESSION_CONTENT_PARTY_CHOOSE;   // (the popup; without it the next theme is drawn, part B2)
    FSession *fs = local_match(3, 77);
    steps(fs, 60, 0, NULL);
    check(fs->st.phase == SESSION_MATCH, "the match runs");
    check(!fsession_debug_popup(fs, PARTY_POPUP_NONE) && fs->st.timer == 1, "the game decided for P1: GAME!");
    const PartyState *pa = &fs->st.party;
    steps(fs, FSESSION_GAME_TICKS, 0, NULL);
    check(fs->st.phase == SESSION_MATCH && pa->popup == PARTY_POPUP_NONE, "no popup over GAME! and the transition");
    steps(fs, 1, 0, NULL);
    check(fs->st.phase == SESSION_RESULTS && pa->popup == PARTY_POPUP_THEME, "then the results, with the next theme's popup");
    s32 c1 = pa->chooser;
    check(c1 == 1 || c1 == 2, "a loser chooses the next theme");
    steps(fs, 30, (u8)(1u << c1), NULL);
    s32 c2 = pa->chooser;
    check(c2 == 3 - c1, "its chooser left: the other loser chooses");
    steps(fs, 30, (u8)(1u << c2), NULL);
    check(pa->chooser == 0 && pa->popup == PARTY_POPUP_THEME, "both losers left: the one still here chooses");
    u8 theme_before = pa->theme, def = pa->opt[party_hash(&fs->st, 5u + (u32)pa->seq * 16u) % pa->nopt];
    PadFrame start[SESSION_MAX_PLAYERS];
    memset(start, 0, sizeof start);
    start[0].buttons = PAD_START;
    steps(fs, 1, 0, start);
    check(fs->st.phase == SESSION_RESULTS, "START waits for the popup");
    steps(fs, PARTY_POPUP_TICKS + PARTY_LOCK_TICKS, 0, NULL);
    check(pa->popup == PARTY_POPUP_NONE && pa->next_theme == def && pa->theme == theme_before,
          "the timer's default theme is the next one; the results stay on the match's");
    steps(fs, 1, 0, start);
    check(fs->st.phase == SESSION_CSS && pa->theme == def && pa->next_theme == PARTY_NONE, "leaving the results: it becomes the room's");
    printf("  theme %u -> %u (%s)\n", (unsigned)theme_before, (unsigned)pa->theme,
           s_local.themes[pa->theme].label);
    free(fs);

    fs = local_match(2, 5);
    steps(fs, 60, 0, NULL);
    u8 seq = fs->st.party.seq;
    steps(fs, 10, 2u, NULL);
    steps(fs, FSESSION_GAME_TICKS + 30, 0, NULL);
    check(fs->st.phase == SESSION_RESULTS, "two players, one left: the match ended");
    check(fs->st.party.seq == seq && fs->st.party.popup == PARTY_POPUP_NONE, "a no contest: no theme popup");
    free(fs);
    s_local.flags &= ~(u32)SESSION_CONTENT_PARTY_CHOOSE;

    printf("B2: without choosing, the next theme is drawn with no popup\n");
    fs = local_match(3, 77);
    steps(fs, 60, 0, NULL);
    pa = &fs->st.party;
    u8 seq0 = pa->seq;
    check(!fsession_debug_popup(fs, PARTY_POPUP_NONE), "the game decided for P1");
    steps(fs, FSESSION_GAME_TICKS + 30, 0, NULL);
    check(fs->st.phase == SESSION_RESULTS && pa->popup == PARTY_POPUP_NONE && pa->seq == seq0, "the results, with no theme popup");
    check(pa->next_theme < s_local.nthemes, "a next theme is drawn");
    printf("  drawn: theme %u (%s)\n", (unsigned)pa->next_theme, s_local.themes[pa->next_theme].label);
    free(fs);

    // The results keep the match's theme even when the drawn next theme is another: a seed whose draw differs.
    printf("B3: the results keep the match's theme; the drawn one takes over on leaving them\n");
    bool found = false;
    for (u32 seed = 1; seed < 400 && !found; seed++) {
        fs = local_match(3, seed);
        steps(fs, 60, 0, NULL);
        pa = &fs->st.party;
        const SessionTheme *mt = party_theme(&fs->st, &s_local);
        fsession_debug_popup(fs, PARTY_POPUP_NONE);
        steps(fs, FSESSION_GAME_TICKS + 30, 0, NULL);
        if (!mt || fs->st.phase != SESSION_RESULTS || pa->next_theme == PARTY_NONE || pa->next_theme == pa->theme) {
            free(fs);
            continue;
        }
        found = true;
        u64 match_id = mt->id;
        u8 next = pa->next_theme;
        const SessionTheme *rt = party_theme(&fs->st, &s_local);
        check(rt && rt->id == match_id, "over the results the room's theme is still the match's (the presentation's music, background)");
        check(s_local.themes[next].id != match_id, "the drawn next theme is another");
        steps(fs, 400, 0, NULL);
        check(fs->st.phase == SESSION_RESULTS && party_theme(&fs->st, &s_local)->id == match_id, "the results stay on it");
        PadFrame st2[SESSION_MAX_PLAYERS];
        memset(st2, 0, sizeof st2);
        st2[0].buttons = PAD_START;
        steps(fs, 1, 0, st2);
        check(fs->st.phase == SESSION_CSS && pa->theme == next && pa->next_theme == PARTY_NONE, "START: the select screen, on the next theme");
        printf("  seed %u: match theme %s, next %s\n", (unsigned)seed, rt->label, s_local.themes[next].label);
        free(fs);
    }
    check(found, "a seed drew another theme");
}

static void run_e(void)
{
    printf("E: B on the track popup goes back to the stage select\n");
    FSession *fs = calloc(1, sizeof *fs);
    fsession_init(fs, &s_local, (FSessionAssets){ get_assets, &s_cache }, 11);
    fsession_set_room(fs, 3u);
    MenuState *m = &fs->st.menus;
    for (s32 p = 0; p < 2; p++) m->active[p] = m->ready[p] = 1, m->pick[p] = (s16)session_cell_find_in(&s_local, "mario", MGAME_SSB64), m->game[p] = MGAME_SSB64;
    m->stage = (s16)s_local.default_stage[MGAME_SSB64];
    MatchDesc d = fsession_desc_from_menus(fs);
    fsession_open_stage_select(fs, &d);
    steps(fs, 30, 0, NULL);
    const PartyState *pa = &fs->st.party;
    check(fs->st.phase == SESSION_STAGE && fsession_debug_popup(fs, PARTY_POPUP_TRACK), "the stage select: the track popup opens");
    s32 ch = pa->chooser;
    PadFrame b[SESSION_MAX_PLAYERS];
    memset(b, 0, sizeof b);
    b[ch].buttons = PAD_B;
    steps(fs, 1, 0, b);
    check(pa->popup == PARTY_POPUP_TRACK, "B in the grace ticks does nothing");
    steps(fs, PARTY_GRACE_TICKS, 0, NULL);
    b[ch].buttons = 0, b[1 - ch].buttons = PAD_B;
    steps(fs, 1, 0, b);
    check(pa->popup == PARTY_POPUP_TRACK, "another player's B does nothing");
    steps(fs, 2, 0, NULL);
    b[ch].buttons = PAD_B, b[1 - ch].buttons = 0;
    steps(fs, 1, 0, b);
    check(pa->popup == PARTY_POPUP_NONE && fs->st.phase == SESSION_STAGE, "the chooser's B: back to the stage select");
    check(!fs->st.stagesel.locked[pa->picker] && pa->track == PARTY_TRACK_MENU, "the stage is unpicked, the track the default");
    steps(fs, 30, 0, NULL);
    check(fs->st.phase == SESSION_STAGE, "the stage select stays (the B wasn't its own too)");
    check(fsession_debug_popup(fs, PARTY_POPUP_TRACK), "the popup opens again");
    steps(fs, PARTY_POPUP_TICKS + PARTY_LOCK_TICKS + 2, 0, NULL);
    check(fs->st.phase == SESSION_LOADING || fs->st.phase == SESSION_MATCH, "its timer's default goes on to LOADING");
    free(fs);
}

static struct { u64 tick; u32 call, game, a1, a2; } s_narr[8];
static u32 s_nnarr;
static void narr_sink(void *u, const SimEvent *ev)
{
    (void)u;
    if (ev->kind != SM_EV_NARRATE || s_nnarr >= 8) return;
    s_narr[s_nnarr].tick = ev->tick, s_narr[s_nnarr].call = ev->args[0], s_narr[s_nnarr].game = ev->game;
    s_narr[s_nnarr].a1 = ev->nargs > 1 ? ev->args[1] : 0, s_narr[s_nnarr].a2 = ev->nargs > 2 ? ev->args[2] : 0;
    s_nnarr++;
}

static void run_f(void)
{
    printf("F: the results' narrator\n");
    FSession *fs = local_match(2, 31);
    steps(fs, 60, 0, NULL);
    fs->present[FSESSION_PRESENT_VISUAL].event = narr_sink;
    s_nnarr = 0;
    check(!fsession_debug_popup(fs, PARTY_POPUP_NONE), "the game decided for P1");
    steps(fs, FSESSION_GAME_TICKS + 2, 0, NULL);
    u64 t0 = fs->st.phase_tick + 1;   // (the screen's tic 0: its first step, the tick after it opened)
    check(fs->st.phase == SESSION_RESULTS && fs->st.stats.winner == 0, "the results, P1 the winner");
    steps(fs, 260, 0, NULL);
    u32 n = 0, wi = 9, nm = 9;
    for (u32 i = 0; i < s_nnarr; i++)
        if (s_narr[i].tick >= t0) {
            n++;
            if (s_narr[i].call == SM_CALL_WINNER_IS) wi = i;
            if (s_narr[i].call == SM_CALL_NAME) nm = i;
        }
    printf("  %u calls; the results' tic 0 at tick %llu\n", n, (unsigned long long)t0);
    if (n != 2) for (u32 i = 0; i < s_nnarr; i++) printf("    call %u: tick %llu call %u game %u\n", i, (unsigned long long)s_narr[i].tick, s_narr[i].call, s_narr[i].game);
    check(n == 2 && wi < 8 && nm < 8, "two calls: the winner is, the name");
    check(wi < 8 && s_narr[wi].tick == t0 + 81 && s_narr[wi].game == SM_GAME_SSB64, "\"the winner is\" on tick 81, SSB64's");
    check(nm < 8 && s_narr[nm].tick == t0 + 210 && s_narr[nm].a1 == SM_GAME_SSB64 && (s32)s_narr[nm].a2 == fs->st.desc.slot[0].kind,
          "P1's name on tick 210, its game and kind");
    free(fs);

    // a mixed match: the winner's fighter is from another game than the stage's (here the winner's slot is relabelled Melee at the results):
    // both calls are Melee's, on Melee's ticks (2, 154), not the stage game's
    fs = local_match(2, 31);
    steps(fs, 60, 0, NULL);
    fs->present[FSESSION_PRESENT_VISUAL].event = narr_sink;
    s_nnarr = 0;
    check(!fsession_debug_popup(fs, PARTY_POPUP_NONE), "mixed: the game decided for P1");
    steps(fs, FSESSION_GAME_TICKS + 2, 0, NULL);
    t0 = fs->st.phase_tick + 1;
    check(fs->st.phase == SESSION_RESULTS && fs->st.stats.winner == 0, "mixed: the results, P1 the winner");
    fs->st.desc.slot[0].game = MGAME_MELEE;
    steps(fs, 260, 0, NULL);
    wi = 9, nm = 9;
    for (u32 i = 0; i < s_nnarr; i++)
        if (s_narr[i].tick >= t0) {
            if (s_narr[i].call == SM_CALL_WINNER_IS) wi = i;
            if (s_narr[i].call == SM_CALL_NAME) nm = i;
        }
    check(wi < 8 && s_narr[wi].tick == t0 + 2 && s_narr[wi].game == SM_GAME_MELEE, "mixed: \"the winner is\" is the winner's game's (Melee's), on its tick 2");
    check(nm < 8 && s_narr[nm].tick == t0 + 154 && s_narr[nm].game == SM_GAME_MELEE && s_narr[nm].a1 == SM_GAME_MELEE, "mixed: the name is Melee's, on its tick 154");
    free(fs);

    fs = local_match(2, 5);
    steps(fs, 60, 0, NULL);
    fs->present[FSESSION_PRESENT_VISUAL].event = narr_sink;
    s_nnarr = 0;
    steps(fs, 10, 2u, NULL);
    steps(fs, FSESSION_GAME_TICKS + 300, 0, NULL);
    bool any = false;
    for (u32 i = 0; i < s_nnarr; i++) any |= s_narr[i].call == SM_CALL_WINNER_IS || s_narr[i].call == SM_CALL_NAME;
    check(fs->st.phase == SESSION_RESULTS && !any, "a no contest: no winner called");
    free(fs);
}

// The results screen's fighter box for `port` in the session's last draw list (NULL: none).
static const UiCmd *res_box(const FSession *fs, s32 port)
{
    for (s32 i = 0; i < fs->dl.count; i++) {
        const UiCmd *c = &fs->dl.cmd[i];
        if (c->kind == UI_CMD_MODEL && c->id == UI_MODEL_RESULT_FIGHTER && (s32)((c->arg[0] >> 16) & 0xFF) == port) return c;
    }
    return NULL;
}

static u32 s_nev, s_nsound;
static void cnt_sink(void *u, const SimEvent *ev)
{
    (void)u;
    if (ev->kind == SM_EV_NARRATE) return;
    s_nev++;
}

static void run_g(void)
{
    printf("G: the winner's taunt on the results screen (synced), the fighter boxes, the real fighter (the sandbox winner: the live path's fallback)\n");
    fsession_debug_results_sandbox(1);
    FSession *fs = local_match(3, 41);
    steps(fs, 60, 0, NULL);
    check(!fsession_debug_popup(fs, PARTY_POPUP_NONE), "the game decided for P1");
    steps(fs, FSESSION_GAME_TICKS + 2, 0, NULL);
    check(fs->st.phase == SESSION_RESULTS && fs->st.stats.winner == 0, "the results, P1 the winner");
    u32 age = 99;
    check(party_results_taunt(&fs->st.party, fs->st.timer, &age) == RTAUNT_NONE, "no taunt yet");
    check(!res_box(fs, 0), "no box before its entrance tick");
    steps(fs, 40, 0, NULL);
    check(res_box(fs, 0) && ((res_box(fs, 0)->arg[1] >> 12) & 0xF) == RTAUNT_NONE, "the boxes are in the draw list, P1's with no taunt");
    // the real fighter: the winner's actor exists and stands; its game's own taunt status runs on the press (and its events leave)
    s32 aport = -1;
    const Sim *as_sim = resactor_sim(fs, &aport);
    check(as_sim && aport == 0 && as_sim->world.nentities >= 1 && as_sim->world.entities[0].kind == SM_KIND_FIGHTER, "the winner's actor: a real fighter body, P1's");
    const s32 idle_state = as_sim ? as_sim->world.entities[0].sm.id : -1;
    s_nev = 0;
    fs->present[FSESSION_PRESENT_VISUAL].event = cnt_sink;
    // a D-pad press of P2 (not the winner): ignored
    PadFrame press[SESSION_MAX_PLAYERS];
    memset(press, 0, sizeof press);
    press[1].buttons = PAD_DUP;
    steps(fs, 1, 0, press);
    check(party_results_taunt(&fs->st.party, fs->st.timer, &age) == RTAUNT_NONE, "a loser's D-pad up is no taunt");
    steps(fs, 3, 0, NULL);
    // P1's D-pad up: the up taunt from this results tick; the box says so, from that tick on
    press[1].buttons = 0, press[0].buttons = PAD_DUP;
    steps(fs, 1, 0, press);
    const u32 at = fs->st.timer - 1u;   // (the tick the press was read: results_taunt runs before the timer advances)
    check(party_results_taunt(&fs->st.party, fs->st.timer, &age) == RTAUNT_UP, "the winner's D-pad up: the up taunt");
    check(age == 1 && (fs->st.party.rtaunt_at[0] | fs->st.party.rtaunt_at[1] << 8) == (s32)at, "it began at the press's results tick");
    steps(fs, 6, 0, NULL);
    as_sim = resactor_sim(fs, &aport);
    printf("  state %d -> %d\n", (int)idle_state, as_sim ? (int)as_sim->world.entities[0].sm.id : -1);
    check(as_sim && as_sim->world.entities[0].sm.id != idle_state, "the real taunt status runs: the fighter's state left its Wait");
    printf("  events from the real taunt: %u\n", s_nev);
    s_nsound = s_nev;
    steps(fs, 1, 0, NULL);
    const UiCmd *b = res_box(fs, 0);
    check(b && ((b->arg[1] >> 12) & 0xF) == RTAUNT_UP, "the winner's box carries the up taunt");
    const UiCmd *b2 = res_box(fs, 1);
    check(b2 && ((b2->arg[1] >> 12) & 0xF) == RTAUNT_NONE, "P2's box plays none");
    check(b && ((b->arg[1] >> 8) & 0xF) == UI_RESF_WAIT && b2 && ((b2->arg[1] >> 8) & 0xF) == UI_RESF_LOSE, "the winner waits, the others applaud");
    // a snapshot round trip: the taunt rides it; the next tick's draw list is the same on both
    void *snap = malloc(fsession_state_size());
    fsession_save(fs, snap);
    FSession *fs2 = calloc(1, sizeof *fs2);
    fsession_init(fs2, &s_local, (FSessionAssets){ get_assets, &s_cache }, 41);
    fsession_load(fs2, snap);
    check(!memcmp(&fs2->st.party, &fs->st.party, sizeof fs->st.party), "the snapshot carries the taunt");
    steps(fs, 3, 0, NULL);
    steps(fs2, 3, 0, NULL);
    check(fs->dl.count == fs2->dl.count && !memcmp(fs->dl.cmd, fs2->dl.cmd, sizeof fs->dl.cmd[0] * (size_t)fs->dl.count), "after it, the two draw lists are the same");
    // another press restarts it (SSB64 has the up taunt only: a side press is the up taunt too)
    press[0].buttons = PAD_DLEFT;
    steps(fs, 1, 0, press);
    party_results_taunt(&fs->st.party, fs->st.timer, &age);
    check(fs->st.party.rtaunt == RTAUNT_UP && age == 1, "a second press is recorded again (SSB64's side press is its up taunt)");
    // a system frame is no press
    PadFrame sys[SESSION_MAX_PLAYERS];
    memset(sys, 0, sizeof sys);
    sys[0] = pad_sys(PAD_SYS_READY);
    steps(fs, 100, 0, NULL);
    const u8 keep = fs->st.party.rtaunt;
    fsession_step(fs, sys);
    check(fs->st.party.rtaunt == keep && (fs->st.timer - ((u32)fs->st.party.rtaunt_at[0] | (u32)fs->st.party.rtaunt_at[1] << 8)) > 100, "a system frame starts no taunt");
    free(snap), free(fs2);
    // a loser P1: with P2 the winner, P1's press does nothing and P2's does
    fs->st.party.rtaunt = 0, fs->st.stats.winner = 1, fs->st.stats.place[1] = 0, fs->st.stats.place[0] = 1;
    steps(fs, 2, 0, NULL);
    memset(press, 0, sizeof press);
    press[0].buttons = PAD_DUP;
    steps(fs, 1, 0, press);
    check(fs->st.party.rtaunt == RTAUNT_NONE, "P1 isn't the winner: its D-pad up is no taunt");
    press[0].buttons = 0, press[1].buttons = PAD_DUP;
    steps(fs, 1, 0, press);
    check(fs->st.party.rtaunt == RTAUNT_UP, "P2, the winner: its D-pad up is the taunt");
    as_sim = resactor_sim(fs, &aport);
    check(as_sim && aport == 1, "the actor follows the winner (P2)");
    free(fs);
    // a new match starts clean
    fs = local_match(2, 43);
    steps(fs, 60, 0, NULL);
    fsession_debug_popup(fs, PARTY_POPUP_NONE);
    steps(fs, FSESSION_GAME_TICKS + 2, 0, NULL);
    check(party_results_taunt(&fs->st.party, fs->st.timer, &age) == RTAUNT_NONE, "a fresh results screen: no taunt");
    free(fs);
    fsession_debug_results_sandbox(-1);
}


// One step with the given pads (the results screen: no barrier).
static void step1(FSession *fs, const PadFrame *in)
{
    MatchKey k;
    if (fsession_pending_key(fs, &k)) asset_cache_get(&s_cache, &k, true);
    fsession_step(fs, in);
}

// An event recorder: what the sandbox's fighter sounded, tick by tick.
typedef struct Rec { u32 tick, kind; s32 entity; u32 seq, a0; } Rec;
typedef struct RecBuf { Rec r[4096]; u32 n; } RecBuf;
static void rec_sink(void *u, const SimEvent *ev)
{
    RecBuf *b = u;
    if (ev->kind == SM_EV_NARRATE || b->n >= 4096) return;
    b->r[b->n++] = (Rec){ ev->tick, ev->kind, ev->entity, ev->seq, ev->nargs ? ev->args[0] : 0 };
}

// A session on its results screen (the winner P1) 20 ticks in, its events going to `rb`.
static FSession *results_session(u32 seed, s32 players, RecBuf *rb)
{
    FSession *fs = local_match(players, seed);
    steps(fs, 60, 0, NULL);
    fsession_debug_popup(fs, PARTY_POPUP_NONE);
    steps(fs, FSESSION_GAME_TICKS + 2, 0, NULL);
    if (rb) fs->present[FSESSION_PRESENT_VISUAL].user = rb, fs->present[FSESSION_PRESENT_VISUAL].event = rec_sink;
    steps(fs, 20, 0, NULL);
    return fs;
}

static u64 actor_sum(const FSession *fs)
{
    const Sim *a = resactor_sim(fs, NULL);
    return a ? sim_checksum(a) : 0;
}

static const Entity *actor_fighter(const FSession *fs)
{
    const Sim *a = resactor_sim(fs, NULL);
    return a && a->world.nentities >= 1 ? &a->world.entities[0] : NULL;
}

static void hold(FSession *fs, s32 n, const PadFrame *p)
{
    for (s32 i = 0; i < n; i++) step1(fs, p);
}

static void run_h(void)
{
    printf("H: the sandbox winner is fully controllable on the results screen: gating, the real fighter, the rollback ring, a fresh actor after a load\n");
    fsession_debug_results_sandbox(1);
    PadFrame none[SESSION_MAX_PLAYERS], right[SESSION_MAX_PLAYERS], loser[SESSION_MAX_PLAYERS], jump[SESSION_MAX_PLAYERS], start[SESSION_MAX_PLAYERS];
    memset(none, 0, sizeof none), memset(right, 0, sizeof right), memset(loser, 0, sizeof loser), memset(jump, 0, sizeof jump), memset(start, 0, sizeof start);
    right[0].sx = 100;
    loser[1].sx = 100, loser[1].sy = -100, loser[1].buttons = PAD_A | PAD_X | PAD_DDOWN | PAD_B;
    jump[0].buttons = PAD_X;
    start[0].buttons = PAD_START;

    // the controls and the gates: the same results screen, the same ticks, the pads differing in one way
    FSession *ref = results_session(61, 2, NULL), *lo = results_session(61, 2, NULL), *st = results_session(61, 2, NULL), *wk = results_session(61, 2, NULL);
    check(ref->st.phase == SESSION_RESULTS && ref->st.stats.winner == 0, "the results, P1 the winner");
    check(actor_fighter(ref) && actor_sum(ref) == actor_sum(lo) && actor_sum(ref) == actor_sum(st) && actor_sum(ref) == actor_sum(wk), "the same actor to begin with");
    hold(ref, 30, none), hold(lo, 30, loser), hold(st, 3, start), hold(st, 27, none), hold(wk, 30, right);
    check(actor_sum(ref) == actor_sum(lo), "a loser's stick, buttons and D-pad do nothing to the winner's fighter");
    check(st->st.phase == SESSION_CSS, "START leaves the results for the character select (it never reaches the fighter)");
    const Entity *e0 = actor_fighter(ref), *e1 = actor_fighter(wk);
    printf("  walking x %.1f, standing x %.1f\n", e1 ? (double)e1->posture.pos.x : 0.0, e0 ? (double)e0->posture.pos.x : 0.0);
    check(e0 && e1 && e1->posture.pos.x - e0->posture.pos.x > 5.0F, "the winner's stick walks the fighter");
    check(actor_sum(ref) != actor_sum(wk), "the winner's input changes the actor");
    // a jump leaves the floor, then it lands back on the long floor
    hold(ref, 1, jump);
    hold(ref, 14, none);
    check(actor_fighter(ref) && actor_fighter(ref)->posture.pos.y > 1.0F, "the winner's X jumps: the fighter is in the air");
    hold(ref, 150, none);
    check(actor_fighter(ref) && fabsf(actor_fighter(ref)->posture.pos.y) < 0.5F, "and it lands on the floor again");
    // the camera: centred on nothing here (the renderer's), but the actor's yaw moves with input: a boost to the profile, no second one at once
    f32 yaw0 = 0.0F, yaw1 = 0.0F;
    u32 ser = 0;
    resactor_camera(wk, &yaw0, &ser);
    check(wk->actor && yaw0 >= -180.0F && yaw0 <= 180.0F, "the actor has a camera yaw");
    free(ref), free(lo), free(st), free(wk);

    // the fighter's real sounds: the winner's A press makes its attack's sound events from the press on (a control that pressed nothing makes none)
    {
        RecBuf *ea = calloc(1, sizeof *ea), *eb = calloc(1, sizeof *eb);
        FSession *Sa = results_session(63, 2, ea), *Sb = results_session(63, 2, eb);
        PadFrame abtn[SESSION_MAX_PLAYERS];
        memset(abtn, 0, sizeof abtn);
        abtn[0].buttons = PAD_A;
        hold(Sa, 14, none);
        hold(Sb, 2, none);
        const u32 press_tick = (u32)Sb->st.tick;
        hold(Sb, 1, abtn), hold(Sb, 11, none);
        u32 first_new = 0xFFFFFFFFu;
        for (u32 i = ea->n; i < eb->n; i++)
            if (eb->r[i].tick < first_new) first_new = eb->r[i].tick;
        printf("  the attack: %u events against %u, the first new one on session tick %u (the press: %u)\n", (unsigned)eb->n, (unsigned)ea->n, (unsigned)first_new, (unsigned)press_tick);
        check(eb->n > ea->n && first_new >= press_tick && first_new <= press_tick + 6u, "the winner's A press: the attack's real sound events leave from the press tick");
        free(Sa), free(Sb), free(ea), free(eb);
    }

    // the next theme's popup is open (a loser's chooser; the D-pad is its menu): the winner's pad doesn't reach the fighter; after it, it does
    s_local.flags |= SESSION_CONTENT_PARTY_CHOOSE;
    FSession *p0 = local_match(3, 77), *p1 = local_match(3, 77);
    FSession *pp[2] = { p0, p1 };
    for (s32 i = 0; i < 2; i++) {
        steps(pp[i], 60, 0, NULL);
        fsession_debug_popup(pp[i], PARTY_POPUP_NONE);
        steps(pp[i], FSESSION_GAME_TICKS + 5, 0, NULL);
    }
    check(p0->st.phase == SESSION_RESULTS && p0->st.party.popup == PARTY_POPUP_THEME, "the results with the next theme's popup open");
    hold(p0, 20, none), hold(p1, 20, right);
    check(actor_fighter(p0) && actor_sum(p0) == actor_sum(p1), "while the popup is open the winner's pad is not the fighter's");
    steps(p0, PARTY_POPUP_TICKS + PARTY_LOCK_TICKS, 0, NULL), steps(p1, PARTY_POPUP_TICKS + PARTY_LOCK_TICKS, 0, NULL);
    check(p0->st.party.popup == PARTY_POPUP_NONE, "the popup ran out");
    hold(p0, 20, none), hold(p1, 20, right);
    check(actor_sum(p0) != actor_sum(p1), "and then the stick walks the fighter");
    free(p0), free(p1);
    s_local.flags &= ~(u32)SESSION_CONTENT_PARTY_CHOOSE;

    // the rollback ring: A predicts neutral for 6 ticks, then is rolled back (a snapshot load) and re-steps with the corrected input (stick right, an attack
    // button); B steps the corrected input right away. They end in the same actor state, and A's re-emitted events are B's.
    RecBuf *ra = calloc(1, sizeof *ra), *rb = calloc(1, sizeof *rb);
    FSession *A = results_session(62, 2, ra), *B = results_session(62, 2, rb);
    check(actor_sum(A) == actor_sum(B), "A and B start from the same actor");
    hold(A, 10, none), hold(B, 10, none);
    void *snap = malloc(fsession_state_size());
    fsession_save(A, snap);
    const u32 ra_before = ra->n;
    PadFrame fix[SESSION_MAX_PLAYERS];
    memset(fix, 0, sizeof fix);
    fix[0].sx = 100;
    hold(A, 6, none);
    fsession_load(A, snap);   // (the rollback: the results tick before the 6 predicted ones)
    ra->n = ra_before;        // (what the first pass emitted is superseded: the audio queue drops it on the load, here the recorder starts the second pass)
    hold(A, 6, fix);
    hold(B, 6, fix);
    fix[0].buttons = PAD_A;
    hold(A, 1, fix), hold(B, 1, fix);
    fix[0].buttons = 0;
    hold(A, 40, fix), hold(B, 40, fix);
    check(actor_sum(A) == actor_sum(B), "a rolled-back-and-corrected actor ends in the state of one stepped right the first time");
    f32 ya = 0, yb = 0;
    resactor_camera(A, &ya, NULL), resactor_camera(B, &yb, NULL);
    check(ya == yb, "and so does its camera");
    u32 same = 0;
    for (u32 i = ra_before, j = 0; i < ra->n && j < rb->n; i++, j++) same += ra->r[i].tick == rb->r[j].tick && ra->r[i].kind == rb->r[j].kind && ra->r[i].entity == rb->r[j].entity && ra->r[i].a0 == rb->r[j].a0;
    printf("  events after the rollback: A %u, B %u (since the first pass's end: B's total %u), %u matching\n", (unsigned)(ra->n - ra_before), (unsigned)rb->n, (unsigned)rb->n, (unsigned)same);
    check(ra->n - ra_before >= 1 && same >= ra->n - ra_before - 0 && ra->n - ra_before <= rb->n, "the re-emitted events are the corrected input's alone: none twice");
    // a load from further back than the ring holds, or into a new session: a fresh actor, idle
    f32 y2 = 0;
    u32 ser_a = 0, ser_f = 0;
    resactor_camera(A, NULL, &ser_a);
    hold(A, RA_RING + 8, none);
    fsession_load(A, snap);
    hold(A, 1, none);
    resactor_camera(A, &y2, &ser_f);
    const Entity *fa = actor_fighter(A);
    printf("  serial %u -> %u, x %.1f\n", (unsigned)ser_a, (unsigned)ser_f, fa ? (double)fa->posture.pos.x : 0.0);
    check(ser_f != ser_a && fa && fabsf(fa->posture.pos.x) < 20.0F, "a load from past the ring: a fresh actor, back at its spawn");
    FSession *fs2 = calloc(1, sizeof *fs2);
    fsession_init(fs2, &s_local, (FSessionAssets){ get_assets, &s_cache }, 62);
    fsession_load(fs2, snap);
    hold(fs2, 2, none);
    const Entity *f2 = actor_fighter(fs2);
    check(f2 && fabsf(f2->posture.pos.x) < 20.0F && resactor_sim(fs2, NULL), "a late joiner (a snapshot into a new session) gets a fresh actor too");
    (void)yaw1;
    free(snap), free(fs2), free(A), free(B), free(ra), free(rb);

    // the party state is back to its 32 bytes: no timeline in the synced state
    check(sizeof(PartyState) == 40, "PartyState is 40 bytes (the timeline is gone: the winner's pad frames are what the sandbox steps)");
    // a new results screen starts clean
    FSession *fs = local_match(2, 53);
    steps(fs, 60, 0, NULL);
    fsession_debug_popup(fs, PARTY_POPUP_NONE);
    steps(fs, FSESSION_GAME_TICKS + 2, 0, NULL);
    check(fs->st.party.rtaunt == 0, "a fresh results screen: no taunt record");
    free(fs);
    fsession_debug_results_sandbox(-1);
}

static void run_c(void)
{
    printf("C: the stage select's picker draw\n");
    FsState st;
    memset(&st, 0, sizeof st);
    for (s32 p = 0; p < 4; p++) st.menus.active[p] = 1;
    s32 hits[4] = { 0 };
    for (u32 seed = 1; seed <= 100; seed++)
        for (u32 mc = 0; mc < 4; mc++) {
            st.seed = seed * 104729u;
            st.match_count = mc;
            s32 d = party_draw(&st);
            if (d >= 0) hits[d]++;
        }
    check(hits[0] > 50 && hits[1] > 50 && hits[2] > 50 && hits[3] > 50, "each of four players picks about a quarter of the time");
    st.room.gone = 1u;
    bool never = true;
    for (u32 mc = 0; mc < 100; mc++) st.match_count = mc, never &= party_draw(&st) != 0;
    check(never, "a player who left never picks");
    printf("  %d / %d / %d / %d of 400\n", hits[0], hits[1], hits[2], hits[3]);
}

static void run_d(void)
{
    printf("D: the sound replacement map and the definition's errors\n");
    const Theme *sp = NULL;
    for (s32 i = 0; i < s_lib_a.n; i++)
        if (!strcmp(s_lib_a.t[i]->folder, "sine_party")) sp = s_lib_a.t[i];
    check(sp != NULL, "Sine Party loads");
    if (!sp) return;
    s32 boop = -1;
    for (s32 f = 0; f < sp->def.nfiles; f++)
        if (!strcmp(sp->def.files[f], "boop.wav")) boop = f;
    SimEvent hit, voice, mhit;
    memset(&hit, 0, sizeof hit);
    hit.game = SM_GAME_SSB64, hit.kind = SSB64_EV_SFX, hit.args[SSB64_SFX_FLAGS] = SSB64_SFX_F_HIT;
    voice = hit, voice.args[SSB64_SFX_FLAGS] = SSB64_SFX_F_VOICE;
    mhit = hit, mhit.game = SM_GAME_MELEE, mhit.kind = MELEE_EV_SFX, mhit.args[MSFX_FLAGS] = MSFX_F_SHARED;
    u64 all = ~0ull;
    check(boop >= 0 && theme_sound_lookup(&sp->def, all, &hit) == boop && theme_sound_lookup(&sp->def, all, &mhit) == boop, "hits play boop.wav");
    check(theme_sound_lookup(&sp->def, all, &voice) == -1, "voices keep their own sound");
    check(theme_sound_lookup(&sp->def, all & ~(1ull << boop), &hit) == -1, "a file not every peer has never plays");
    ThemeDef *d = malloc(sizeof *d);
    char err[160];
    check(theme_parse(d, "name = \"x\"\nbackground = \"plaid\"\n", err, sizeof err) != 0 && strstr(err, "line 2"), "an unknown preset fails at its line");
    check(theme_parse(d, "name = \"x\"\nmenu_music = \"../up.wav\"\n", err, sizeof err) != 0, "a path out of the folder is refused");
    check(theme_parse(d, "name = \"x\"\nvictory = [\"win.wav\"]\n", err, sizeof err) == 0 && d->nfiles == 0,
          "the removed victory pool's key is read and ignored (older themes still load)");
    check(theme_parse(d, "name = \"x\"\n[sounds]\n\"melee:0x2710\" = \"a.wav\"\n[costume]\ntargets = [\"clothing\"]\ncolor = \"#ff70c0\"\n[[props]]\nkind = \"sunglasses\"\n", err,
                      sizeof err) == 0 && d->ncostume == 1 && d->nprops == 1 && d->nsounds == 1,
          "a costume rule and props are kept; a game's sound id is a key");
    // [[costume]] rules (FRONTEND §3.18)
    const char *rules = "name = \"x\"\n"
                        "[[costume]]\ntargets = [\"skin\", \"body\"]\ncolor = \"#2f6bff\"\nmode = \"force\"\nkeep_shading = true\nexclude = [\"mark.*\"]\n"
                        "[[costume]]\ntargets = [\"clothing.top\", \"clothing.*\"]\ncolor = \"#FF70C0\"\nkeep_shading = false\n";
    check(theme_parse(d, rules, err, sizeof err) == 0 && d->ncostume == 2, "two [[costume]] rules parse");
    if (d->ncostume == 2) {
        const ThemeCostume *a = &d->costume[0], *b = &d->costume[1];
        check(a->ntargets == 2 && !strcmp(a->targets[1], "body") && !strcmp(a->color, "#2f6bff") && !strcmp(a->mode, "force") && a->keep_shading &&
                  a->nexclude == 1 && !strcmp(a->exclude[0], "mark.*"),
              "rule 1: targets, colour, force, shading kept, exclude");
        check(b->ntargets == 2 && !strcmp(b->mode, "natural") && !b->keep_shading && !strcmp(b->color, "#FF70C0"),
              "rule 2: natural by default, keep_shading false, upper-case hex");
    }
    check(theme_parse(d, "name = \"x\"\n[[costume]]\ntargets = [\"skin\"]\ncolor = \"blue\"\n", err, sizeof err) != 0 && strstr(err, "line 4"),
          "a colour that isn't #rrggbb fails at its line");
    check(theme_parse(d, "name = \"x\"\n[[costume]]\ntargets = [\"skin\"]\ncolor = \"#000000\"\nmode = \"wild\"\n", err, sizeof err) != 0,
          "an unknown mode fails");
    check(theme_parse(d, "name = \"x\"\n[[costume]]\ntargets = [\"Skin!\"]\ncolor = \"#000000\"\n", err, sizeof err) != 0,
          "a malformed tag fails");
    check(theme_parse(d, "name = \"x\"\n[[costume]]\ncolor = \"#000000\"\n", err, sizeof err) != 0 && strstr(err, "targets"),
          "a rule without targets fails");
    check(theme_parse(d, "name = \"x\"\n[[costume]]\ntargets = [\"skin\"]\ncolor = \"#000000\"\nstrength = 2\n", err, sizeof err) != 0,
          "an unknown costume key fails");
    free(d);
}

// theme.toml `requires` (no game image needed): parsed as game bits; a content without those games leaves the theme out, and a
// room whose first pick is left out starts on the Default theme, not on whichever sorts first
static void run_requires(void)
{
    ThemeDef *d = malloc(sizeof *d);
    char err[160];
    check(theme_parse(d, "name = \"x\"\nbackground = \"brawl_subspace\"\nrequires = [\"brawl\"]\n", err, sizeof err) == 0 && d->requires == (1u << MGAME_BRAWL) &&
              d->games == 0 && d->bg == THEME_BG_BRAWL_SUBSPACE,
          "requires = [\"brawl\"] parses to Brawl's bit and leaves games alone");
    check(theme_parse(d, "name = \"x\"\nrequires = [\"brawl\", \"wii\"]\n", err, sizeof err) != 0 && strstr(err, "line 2"), "an unknown game in requires fails at its line");
    free(d);
    SessionThemeSet *set = calloc(1, sizeof *set);
    SessionContent *c = calloc(1, sizeof *c);
    const char *labels[3] = { "ALPHA", "DEFAULT", "SUBSPACE" };
    for (s32 i = 0; i < 3; i++) {
        SessionTheme *t = &set->t[set->n++];
        t->id = 100 + (u64)i, t->menu = -1;
        snprintf(t->label, sizeof t->label, "%s", labels[i]);
        t->bg = i == 2 ? THEME_BG_BRAWL_SUBSPACE : i == 0 ? THEME_BG_RAINBOW : THEME_BG_DEFAULT;
        t->requires = i == 2 ? 1u << MGAME_BRAWL : 0;
    }
    set->first = 102;
    c->games = (1u << MGAME_SSB64) | (1u << MGAME_BRAWL);
    session_content_attach_themes(c, set);
    check(c->nthemes == 3 && !strcmp(c->themes[c->theme_first].label, "SUBSPACE"), "a content with Brawl offers the Brawl theme and starts on it");
    c->games = (1u << MGAME_SSB64) | (1u << MGAME_MELEE);
    session_content_attach_themes(c, set);
    bool listed = false;
    for (s32 i = 0; i < c->nthemes; i++) listed |= c->themes[i].id == 102;
    check(c->nthemes == 2 && !listed, "a content without Brawl leaves it out");
    check(c->nthemes == 2 && !strcmp(c->themes[c->theme_first].label, "DEFAULT"), "... and starts on Default (not the first by name)");
    check(c->games == ((1u << MGAME_SSB64) | (1u << MGAME_MELEE)), "requires never narrows the content's games");
    free(c);
    free(set);
}

// The default themes (data/themes/<game>, research/ui/ship_plan.md "Default themes"; no game image needed): `menu_track` and the
// game backdrop backgrounds parse, and each shipped one is its game's backdrop, menu track and requires, found by its old name too
static void run_default_themes(void)
{
    ThemeDef *d = malloc(sizeof *d);
    char err[160];
    check(theme_parse(d, "name = \"x\"\n", err, sizeof err) == 0 && d->menu_track_game == -1 && !d->menu_track[0], "no menu_track: none");
    check(theme_parse(d, "name = \"x\"\nmenu_track = \"brawl:X02\"\n", err, sizeof err) == 0 && d->menu_track_game == MGAME_BRAWL &&
              !strcmp(d->menu_track, "X02") && d->menu == -1 && d->nfiles == 0,
          "menu_track = \"brawl:X02\": Brawl's X02, no file of the theme's");
    check(theme_parse(d, "name = \"x\"\nmenu_track = \"wii:X02\"\n", err, sizeof err) != 0 && strstr(err, "line 2"), "an unknown game fails");
    check(theme_parse(d, "name = \"x\"\nmenu_track = \"melee:\"\n", err, sizeof err) != 0, "an empty id fails");
    check(theme_parse(d, "name = \"x\"\nmenu_track = \"melee:../a\"\n", err, sizeof err) != 0, "an id with a path in it fails");
    check(theme_parse(d, "name = \"x\"\nbackground = \"ssb64_css\"\n", err, sizeof err) == 0 && d->bg == THEME_BG_SSB64_CSS &&
              theme_parse(d, "name = \"x\"\nbackground = \"sm4sh_flame\"\n", err, sizeof err) == 0 && d->bg == THEME_BG_SM4SH_FLAME &&
              theme_parse(d, "name = \"x\"\nbackground = \"ultimate_flame\"\n", err, sizeof err) == 0 && d->bg == THEME_BG_ULTIMATE_FLAME,
          "the SSB64, Smash 4 and Ultimate backdrops are backgrounds");
    check(theme_parse(d, "name = \"x\"\nbackground = \"roster_spin:ssb64\"\n", err, sizeof err) == 0 && d->bg == THEME_BG_ROSTER_SSB64,
          "roster_spin:ssb64 (the SSB64 roster wall) is a background");
    check(theme_parse(d, "name = \"x\"\nbackground = \"ultimate_smash\"\n", err, sizeof err) == 0 && d->bg == THEME_BG_ULTIMATE_SMASH,
          "ultimate_smash (Ultimate's Smash-mode triangles) is a background");
    check(theme_parse(d, "name = \"x\"\nbackground = \"ultimate_smash\"\ncell_window = \"ultimate_flame\"\n", err, sizeof err) == 0 && !strcmp(d->cell_window, "ultimate_flame") &&
              theme_parse(d, "name = \"x\"\ncell_window = \"nope\"\n", err, sizeof err) != 0,
          "cell_window takes a game backdrop's name");
    check(theme_parse(d, "name = \"x\"\nbackground = \"sm4sh_css\"\n", err, sizeof err) == 0 && d->bg == THEME_BG_SM4SH_CSS,
          "sm4sh_css (Smash 4's select sky and flame) is a background");
    check(theme_parse(d, "name = \"x\"\nbackground = \"sm4sh_sky\"\ncell_window = \"sm4sh_flame\"\n", err, sizeof err) == 0 && d->bg == THEME_BG_SM4SH_SKY && !strcmp(d->cell_window, "sm4sh_flame"),
          "sm4sh_sky (Smash 4's select sky alone) is a background, with the flame in the cells");
    check(theme_parse(d, "name = \"x\"\nbackground = \"ultimate_css\"\n", err, sizeof err) == 0 && d->bg == THEME_BG_ULTIMATE_CSS,
          "ultimate_css (Ultimate's whole select backdrop) is a background");
    free(d);
    char dir[1024];
    theme_sample_dir(dir, sizeof dir);
    ThemeLib *lib = calloc(1, sizeof *lib);
    char ndir[1024];
    const char *dirs[2] = { dir, theme_night_dir(ndir, sizeof ndir) };   // (the night-only themes are the night pack's: data_night/themes)
    theme_lib_scan(lib, dirs, 2);
    static const struct { const char *folder, *name; s32 game; u8 bg; const char *track; } kGames[] = {
        { "ssb64", "SSB64", MGAME_SSB64, THEME_BG_ROSTER_SSB64, "BattleSelect" },
        { "melee", "Melee", MGAME_MELEE, THEME_BG_MELEE_MENU, "menu01" },
        { "brawl", "Brawl", MGAME_BRAWL, THEME_BG_BRAWL_CSS, "X02" },
        { "sm4sh", "Smash 4", MGAME_SM4SH, THEME_BG_SM4SH_SKY, "CRS01_Menu" },
        { "ultimate", "Ultimate", MGAME_ULTIMATE, THEME_BG_ULTIMATE_CSS, "crs2_01_menu" },
    };
    for (size_t i = 0; i < sizeof kGames / sizeof kGames[0]; i++) {
        const Theme *t = theme_lib_find(lib, theme_lib_named(lib, kGames[i].folder));
        char what[96];
        snprintf(what, sizeof what, "data/themes/%s: %s, its game's backdrop, menu track and requires", kGames[i].folder, kGames[i].name);
        // (Melee's plays its menu song or the alternate, drawn per visit: menu_music + menu_alt, both its own tracks)
        s32 mg = -1;
        char mt[64] = "";
        const bool by_track = t && t->def.menu_track_game == kGames[i].game && !strcmp(t->def.menu_track, kGames[i].track) && t->def.menu < 0;
        const bool by_music = t && t->def.menu >= 0 && theme_game_ref(t->def.files[t->def.menu], &mg, mt, sizeof mt) && mg == kGames[i].game &&
                              !strcmp(mt, kGames[i].track) && (kGames[i].game != MGAME_MELEE || t->def.menu_alt >= 0);
        check(t && !strcmp(t->def.name, kGames[i].name) && t->def.bg == kGames[i].bg && (kGames[i].game == MGAME_MELEE ? by_music : by_track) &&
                  t->def.requires == 1u << kGames[i].game && !t->def.games,
              what);
    }
    check(theme_lib_named(lib, "Melee Menu") && theme_lib_named(lib, "Melee Menu") == theme_lib_named(lib, "melee") &&
              theme_lib_named(lib, "brawl_select") == theme_lib_named(lib, "Brawl"),
          "the old names (Melee Menu, brawl_select) still find Melee's and Brawl's");
    SessionThemeSet *set = calloc(1, sizeof *set);
    theme_lib_set(lib, set, 0);
    s32 unlisted = 0;
    for (s32 i = 0; i < lib->n; i++) unlisted += lib->t[i]->def.unlisted;
    check(set->n == lib->n - unlisted, "every shipped theme that is listed is in the room's set (SESSION_MAX_THEMES)");
    // the release's list (research/ui/ship_plan.md "Themes"): the default themes (Default first, the fallback), then the weird
    // ones, then the special modes, each night only; the planned ones not made yet are placeholders; the rest are unlisted
    static const char *const kShipped[] = { "DEFAULT", "SSB64", "MELEE", "BRAWL", "SMASH 4", "ULTIMATE", "MELEE TROPHY RAIN",
                                            "BRAWL TROPHY RAIN", "SMASH 4 TROPHY RAIN", "DOWNWARD SPIRAL DMCA", "WEEB TRASH",
                                            "MLG 420 BLAZE IT", "HALF N HALF", "SUBSPACE ARMY", "RHYTHM GAME" };
    theme_lib_set(lib, set, 0);
    bool same = set->n == (s32)(sizeof kShipped / sizeof kShipped[0]);
    for (s32 i = 0; same && i < set->n; i++) same = !strcmp(set->t[i].label, kShipped[i]);
    check(same, "the shipped list: the plan's themes in the plan's order (default, weird, special), every one offered");
    s32 bad_night = 0, soon = 0;
    for (s32 i = 0; i < set->n; i++) {
        const Theme *t = theme_lib_find(lib, set->t[i].id);
        if (!t) continue;
        const bool day_too = t->def.group == THEME_GROUP_DEFAULT || t->def.mode == THEME_MODE_HALF || t->def.mode == THEME_MODE_PVE;   // (Half n Half and the Subspace Army: day and night, 2026-12-21)
        bad_night += day_too == (bool)t->def.night_only;
        soon += t->def.placeholder && t->def.description[0] && !t->def.nset && !t->def.cine && t->def.bg == THEME_BG_DEFAULT;
    }
    check(!bad_night && soon == 0, "the default themes, Half n Half and the Subspace Army day and night, the weird themes and the rhythm game night only; no placeholder left (the one, Steam Summer Sale, was cut 2026-12-17)");
    {   // the wide rule (theme.toml `wide`): WEEB TRASH turns it on, the factor rides SessionTheme, a bad value is an error
        const Theme *wt = NULL;
        for (s32 i = 0; i < set->n; i++)
            if (!strcmp(set->t[i].label, "WEEB TRASH")) {
                wt = theme_lib_find(lib, set->t[i].id);
                check(set->t[i].wide == 160, "WEEB TRASH: SessionTheme.wide is 160");
            }
        check(wt && wt->def.wide == 160, "WEEB TRASH: wide = 1.6");
        ThemeDef *g = malloc(sizeof *g);
        check(theme_parse(g, "name = \"x\"\nwide = 1.25\n", err, sizeof err) == 0 && g->wide == 125, "wide = 1.25 is 125 hundredths");
        check(theme_parse(g, "name = \"x\"\nwide = 3\n", err, sizeof err) != 0, "wide = 3 is out of range");
        check(theme_parse(g, "name = \"x\"\nwide = 0.9\n", err, sizeof err) != 0, "wide = 0.9 is out of range");
        free(g);
    }
    {   // Half n Half is a playable mode now: day and night, no placeholder, and it offers the two-fighter two-stage flow
        const Theme *hh = NULL;
        for (s32 i = 0; i < set->n; i++)
            if (!strcmp(set->t[i].label, "HALF N HALF")) hh = theme_lib_find(lib, set->t[i].id);
        check(hh && !hh->def.placeholder && !hh->def.night_only && hh->def.mode == THEME_MODE_HALF, "Half n Half: a mode, day and night, not a placeholder");
    }
    {   // the Subspace Army: the PvE mode (game_mode = "subspace"), day and night, Brawl only, on Brawl's Final Destination; SessionTheme.mode rides the content
        const Theme *sa = NULL;
        for (s32 i = 0; i < set->n; i++)
            if (!strcmp(set->t[i].label, "SUBSPACE ARMY")) {
                sa = theme_lib_find(lib, set->t[i].id);
                check(set->t[i].mode == THEME_MODE_PVE, "Subspace Army: SessionTheme.mode is the PvE mode");
            }
        check(sa && !sa->def.placeholder && !sa->def.night_only && sa->def.mode == THEME_MODE_PVE && sa->def.nset > 0, "Subspace Army: a mode, day and night, with a set stage");
        ThemeDef *g = malloc(sizeof *g);
        check(theme_parse(g, "name = \"x\"\ngame_mode = \"subspace\"\n", err, sizeof err) == 0 && g->mode == THEME_MODE_PVE && !g->rhythm, "game_mode = \"subspace\" parses");
        check(theme_parse(g, "name = \"x\"\ngame_mode = \"horde\"\n", err, sizeof err) != 0, "an unknown game_mode is refused");
        free(g);
    }
    {
        ThemeDef *g = malloc(sizeof *g);
        check(theme_parse(g, "name = \"x\"\n", err, sizeof err) == 0 && g->group == THEME_GROUP_USER && g->order == 500 && !g->placeholder,
              "no group: the user's own, order 500");
        check(theme_parse(g, "name = \"x\"\ngroup = \"weird\"\norder = 7\nplaceholder = true\ndescription = \"Soon.\"\n", err, sizeof err) == 0 &&
                  g->group == THEME_GROUP_WEIRD && g->order == 7 && g->placeholder && !strcmp(g->description, "Soon."),
              "group, order, placeholder and description parse");
        check(theme_parse(g, "name = \"x\"\ngroup = \"odd\"\n", err, sizeof err) != 0 && theme_parse(g, "name = \"x\"\norder = 1000\n", err, sizeof err) != 0,
              "an unknown group or an order past 999 is refused");
        free(g);
    }
    free(set);
    theme_lib_free(lib);
    free(lib);
}

// The room's theme rotation (ship plan "Day and night mode"; party_rot_*, no game image needed): shuffle draws no theme twice until
// every one that may appear has played (and never the room's own while another may), repeat stays, the host's ticks narrow the
// draw, night-only themes appear only at night, and theme.toml `night_only` parses.
static void run_rotation(void)
{
    ThemeDef *d = malloc(sizeof *d);
    char err[160];
    check(theme_parse(d, "name = \"x\"\nnight_only = true\n", err, sizeof err) == 0 && d->night_only, "night_only = true parses");
    check(theme_parse(d, "name = \"x\"\n", err, sizeof err) == 0 && !d->night_only, "... and defaults to false");
    check(theme_parse(d, "name = \"x\"\nnight_only = \"yes\"\n", err, sizeof err) != 0, "night_only takes only true or false");
    free(d);
    SessionContent *c = calloc(1, sizeof *c);
    static FsState st;
    memset(&st, 0, sizeof st);
    c->nthemes = 5;
    for (s32 i = 0; i < c->nthemes; i++) c->themes[i].id = 200 + (u64)i, c->themes[i].menu = -1;
    c->themes[3].night_only = 1;   // (theme 3: night only)
    st.party.theme = 0;
    // day, before the host's frame: every day theme may appear
    check(party_rot_candidates(&st, c) == 0x17, "day: the rotation offers every theme but the night-only one");
    bool ok_cycles = true, ok_night = true, ok_seq = true;
    for (s32 cyc = 0; cyc < 10; cyc++) {   // 4 themes may appear: each cycle draws the 3 the room isn't on, once each
        const u8 start = st.party.theme;
        u32 seen = 0;
        for (s32 k = 0; k < 3; k++) {
            st.match_count++;
            const u8 nx = party_rot_next(&st, c);
            ok_night &= nx != 3;
            ok_seq &= nx != st.party.theme;
            ok_cycles &= nx < 5 && nx != start && !((seen >> nx) & 1u);
            seen |= 1u << nx;
            st.party.theme = nx;
        }
    }
    check(ok_cycles, "shuffle: no theme again until every one has played (each cycle draws the others once)");
    check(ok_seq, "shuffle: never the room's own theme again at once");
    check(ok_night, "day: the night-only theme is never drawn");
    // night: the night-only theme joins the shuffle
    st.room.night = 1;
    check(party_rot_candidates(&st, c) == 0x1F, "night: the night-only theme is offered too");
    u32 seen = 0;
    for (s32 k = 0; k < 8; k++) st.match_count++, st.party.theme = party_rot_next(&st, c), seen |= 1u << st.party.theme;
    check((seen >> 3) & 1u, "night: the night-only theme is drawn");
    // the host's ticks (a PAD_SYS_THEMES frame): only themes 1 and 4
    PadFrame f = pad_sys_themes(0x12, false);
    check(pad_sys_code(&f) == PAD_SYS_THEMES, "the rotation's frame is a system frame");
    party_rot_apply(&st, &f);
    check((st.party.rot_flags & PARTY_ROT_SET) && party_rot_u32(st.party.rot_allow) == 0x12 && party_rot_candidates(&st, c) == 0x12, "the host's ticks narrow the rotation");
    bool only = true;
    for (s32 k = 0; k < 12; k++) {
        st.match_count++;
        const u8 nx = party_rot_next(&st, c);
        only &= nx == 1 || nx == 4;
        if (k > 0) only &= nx != st.party.theme;   // (two themes: they take turns)
        st.party.theme = nx;
    }
    check(only, "shuffle over the ticked themes only, taking turns");
    // repeat: the room stays on its theme
    f = pad_sys_themes(0x1F, true);
    party_rot_apply(&st, &f);
    st.party.theme = 3;
    bool stays = true;
    for (s32 k = 0; k < 5; k++) st.match_count++, stays &= party_rot_next(&st, c) == 3;
    check(stays && (st.party.rot_flags & PARTY_ROT_REPEAT), "repeat: the room stays on its theme");
    // ... unless that theme can't appear now (a night-only one by day): the shuffle moves it off
    st.room.night = 0;
    st.match_count++;
    const u8 off = party_rot_next(&st, c);
    check(off != 3 && off < 5, "repeat by day on a night-only theme: the room moves to a day one");
    // ticks of night-only themes alone by day: every day theme instead (the rotation never runs dry)
    f = pad_sys_themes(1u << 3, false);
    party_rot_apply(&st, &f);
    check(party_rot_candidates(&st, c) == 0x17, "no ticked theme may appear: every one that may");
    // at the results: party_open_theme draws through the rotation (two players, P1 won, nobody chooses)
    f = pad_sys_themes(0x05, false);
    party_rot_apply(&st, &f);
    for (s32 p = 0; p < 2; p++) st.desc.slot[p].active = 1, st.menus.active[p] = 1;
    st.stats.nplayers = 2;
    st.stats.out_order[0] = 0, st.stats.out_order[1] = 1;
    st.party.theme = 0;
    st.match_count++;
    check(!party_open_theme(&st, c) && st.party.next_theme == 2, "the results draw the next theme from the rotation (ticked 0 and 2, on 0: 2)");
    // the host picks a theme in the shell's list (a PAD_SYS_THEME frame): the room's theme now, over the one drawn for after the results
    f = pad_sys_theme(4);
    check(pad_sys_code(&f) == PAD_SYS_THEME && (u8)f.cy == 4, "the theme pick's frame is a system frame carrying the theme");
    check(st.phase != SESSION_MATCH && party_theme_select(&st, c, (u8)f.cy) && st.party.theme == 4 && st.party.next_theme == 4,
          "a picked theme is the room's at once, and the one drawn for after the results gives way to it");
    check((party_rot_u32(st.party.rot_played) >> 4) & 1u, "... and counts as played for the shuffle");
    check(!party_theme_select(&st, c, 3) && st.party.theme == 4, "by day a night-only theme can't be picked");
    check(!party_theme_select(&st, c, 7) && st.party.theme == 4, "nor a theme the content lacks");
    const u32 ph = st.phase;
    st.phase = SESSION_MATCH;
    check(!party_theme_select(&st, c, 0) && st.party.theme == 4, "in a match the pick is ignored");
    st.phase = SESSION_LOADING;
    check(!party_theme_select(&st, c, 0) && st.party.theme == 4, "in LOADING too (the match was set up on the theme it has: room_frames holds it)");
    st.phase = ph;
    // DAY on a night-only theme (FRONTEND §5.22): the room goes to its first theme when that is a day one, else the Default theme, else the
    // first day one
    c->theme_first = 3;   // (a room started on the night-only theme)
    st.room.night = 1;
    check(party_theme_select(&st, c, 3) && st.party.theme == 3, "at night the night-only theme can be picked");
    st.party.next_theme = 3;
    party_night_set(&st, c, false);
    check(!session_night(&st) && st.party.theme == 0 && st.party.next_theme == 0, "day on it: the first day theme (no DEFAULT here), the one drawn for after the results too");
    snprintf(c->themes[2].label, sizeof c->themes[2].label, "DEFAULT");
    party_night_set(&st, c, true);
    party_theme_select(&st, c, 3);
    st.party.next_theme = 1;
    party_night_set(&st, c, false);
    check(st.party.theme == 2 && st.party.next_theme == 1, "with a DEFAULT theme: that one; a day theme drawn for after the results stays");
    party_night_set(&st, c, true);
    check(session_night(&st) && st.party.theme == 2, "night again: the room stays where it is");
    c->theme_first = 4;
    party_theme_select(&st, c, 3);
    party_night_set(&st, c, false);
    check(st.party.theme == 4, "a room started on a day theme: back to that one");
    c->themes[0].night_only = c->themes[1].night_only = c->themes[2].night_only = c->themes[4].night_only = 1;
    check(party_day_theme(c) == PARTY_NONE, "no day theme at all: none");
    free(c);
}

// Weird themes (data/themes/README.md "Weird themes"), no game data: the shipped Downward Spiral DMCA parses (night only, a set
// stage and its alternatives, a set track from the user's song library, the stage changes, a suit and the glasses), and the
// keys' errors fail at their line.
static void run_weird_parse(void)
{
    printf("W1: the weird theme keys parse\n");
    ThemeDef *d = malloc(sizeof *d);
    char err[200];
    FILE *f = fopen(SM_SOURCE_DIR "/data_night/themes/downward_spiral_dmca/theme.toml", "rb");
    static char text[8192];
    size_t n = f ? fread(text, 1, sizeof text - 1, f) : 0;
    if (f) fclose(f);
    text[n] = 0;
    int r = theme_parse(d, text, err, sizeof err);
    if (r) printf("  %s\n", err);
    bool suit = false, glasses = false;
    for (s32 i = 0; !r && i < d->nprops; i++)
        for (s32 k = 0; k < d->props[i].n; k++)
            if (!strcmp(d->props[i].kv[k].key, "kind")) suit |= !strcmp(d->props[i].kv[k].value, "suit"), glasses |= !strcmp(d->props[i].kv[k].value, "sunglasses");
    check(n > 0 && r == 0 && d->night_only && d->nset >= 2 && !strcmp(d->set[0], "melee:last") && d->nmusic == 1 && d->music[0] == THEME_MUSIC_MENU &&
              d->menu >= 0 && d->menu_alt >= 0 && d->menu_alt != d->menu && d->menu_alt_chance > 0.19F && d->menu_alt_chance < 0.21F &&
              d->stage_mod.on && d->stage_mod.silhouette && d->stage_mod.has_rim && d->stage_mod.rim[1] > d->stage_mod.rim[0] &&
              d->bg == THEME_BG_DMCA && suit && glasses && d->nsongs == 2,
          "Downward Spiral DMCA: night only, a set stage with alternatives, two menu songs (the second 1 in 5) that the match goes on with, the silhouette with a green rim, the vortex, a suit and the glasses");
    check(theme_parse(d, "name = \"x\"\nmenu_alt = \"a.ogg\"\n", err, sizeof err) != 0 && strstr(err, "menu_alt without a menu_music"), "menu_alt needs a menu_music");
    check(theme_parse(d, "name = \"x\"\nmenu_music = \"m.ogg\"\nmenu_alt = \"a.ogg\"\nmenu_alt_chance = 1.5\n", err, sizeof err) != 0 && strstr(err, "line 4"),
          "menu_alt_chance past 1 fails at its line");
    check(theme_parse(d, "name = \"x\"\nstage = \"melee:last\"\nmusic = [\"menu\"]\n", err, sizeof err) != 0 && strstr(err, "without a menu_music"),
          "music = [\"menu\"] needs a menu song");
    check(theme_parse(d, "name = \"x\"\nmenu_music = \"m.ogg\"\nmenu_alt = \"a.ogg\"\n", err, sizeof err) == 0 && d->menu_alt_chance == 0.5F,
          "menu_alt alone: half and half");
    check(theme_parse(d, "name = \"x\"\n[stage_mod]\nrim = \"green\"\n", err, sizeof err) != 0 && strstr(err, "line 3"), "a bad rim colour fails at its line");
    check(theme_parse(d, "name = \"x\"\nko_cinematic = \"mlg\"\nsound_pack = \"pack.toml\"\n", err, sizeof err) == 0 && d->cine == THEME_CINE_MLG &&
              !strcmp(d->sound_pack, "pack.toml") && d->nfiles == 0, "ko_cinematic and sound_pack parse, the pack not one of the agreed files");
    check(theme_parse(d, "name = \"x\"\nnarrator = \"Daniel\"\n", err, sizeof err) == 0 && !strcmp(d->narrator, "Daniel") && d->nfiles == 0,
          "narrator parses, not one of the agreed files");
    check(theme_parse(d, "name = \"x\"\nnarrator = \"../x\"\n", err, sizeof err) != 0 && strstr(err, "line 2"), "a narrator path fails");
    check(theme_parse(d, "name = \"x\"\n", err, sizeof err) == 0 && !d->narrator[0], "no narrator by default");
    // the theme's own victory screen (app/weeb_victor.h): the dance, its library song and tempo; local presentation, none of the agreed files
    check(theme_parse(d, "name = \"x\"\nvictory_screen = \"dance\"\nvictory_song = \"song:capirinha\"\nvictory_bpm = 85.5\nvictory_beat = 0.07\n", err, sizeof err) == 0 &&
              d->victory_screen == THEME_VICTORY_DANCE && !strcmp(d->victory_song, "song:capirinha") && d->victory_bpm == 85.5F && d->victory_beat == 0.07F &&
              d->nfiles == 0, "victory_screen, victory_song, victory_bpm and victory_beat parse, the song not one of the agreed files");
    check(theme_parse(d, "name = \"x\"\nvictory_screen = \"disco\"\n", err, sizeof err) != 0 && strstr(err, "line 2"), "an unknown victory screen fails");
    check(theme_parse(d, "name = \"x\"\nvictory_song = \"a.ogg\"\n", err, sizeof err) != 0 && strstr(err, "line 2"), "a victory song not in the library fails");
    check(theme_parse(d, "name = \"x\"\nvictory_bpm = 400\n", err, sizeof err) != 0 && strstr(err, "line 2"), "a tempo out of range fails");
    check(theme_parse(d, "name = \"x\"\n", err, sizeof err) == 0 && d->victory_screen == THEME_VICTORY_DEFAULT && !d->victory_song[0], "no own victory screen by default");
    check(theme_parse(d, "name = \"x\"\nko_cinematic = \"no\"\n", err, sizeof err) != 0 && strstr(err, "line 2"), "an unknown cinematic fails at its line");
    check(theme_parse(d, "name = \"x\"\nsound_pack = \"../p.toml\"\n", err, sizeof err) != 0 && strstr(err, "line 2"), "a pack outside the folder fails");
    check(theme_parse(d, "name = \"x\"\nmusic = [\"a.ogg\"]\n", err, sizeof err) != 0 && strstr(err, "music without a stage"), "music without a stage fails");
    check(theme_parse(d, "name = \"x\"\nstage_alt = [\"melee:last\"]\n", err, sizeof err) != 0 && strstr(err, "stage_alt without a stage"),
          "stage_alt without a stage fails");
    check(theme_parse(d, "name = \"x\"\nstage = \"wii:last\"\n", err, sizeof err) != 0 && strstr(err, "line 2"), "a stage of an unknown game fails at its line");
    check(theme_parse(d, "name = \"x\"\nnight_only = \"yes\"\n", err, sizeof err) != 0 && strstr(err, "line 2"), "night_only takes true or false");
    check(theme_parse(d, "name = \"x\"\n[stage_mod]\nhide = [\"sky\"]\n", err, sizeof err) != 0 && strstr(err, "line 3"), "an unknown hidden part fails");
    check(theme_parse(d, "name = \"x\"\n[stage_mod]\nlight = 3\n", err, sizeof err) != 0 && strstr(err, "line 3"), "light out of range fails");
    // [chaos] (app/mlgchaos.h): 1 each once the table is there, 0..2, unknown keys and a second table fail
    check(theme_parse(d, "name = \"x\"\n[chaos]\nhue = 0.5\n", err, sizeof err) == 0 && d->chaos.on && d->chaos.shake == 1.0F && d->chaos.hue == 0.5F &&
              d->chaos.blasts == 1.0F, "[chaos]: its defaults and a strength");
    check(theme_parse(d, "name = \"x\"\n", err, sizeof err) == 0 && !d->chaos.on, "no [chaos]: off");
    check(theme_parse(d, "name = \"x\"\n[chaos]\nshake = 3\n", err, sizeof err) != 0 && strstr(err, "line 3"), "[chaos]: a strength out of range fails");
    check(theme_parse(d, "name = \"x\"\n[chaos]\nwobble = 1\n", err, sizeof err) != 0 && strstr(err, "line 3"), "[chaos]: an unknown key fails");
    check(theme_parse(d, "name = \"x\"\nstage_alt = [\"ssb64:metal\"]\nstage = \"melee:last\"\n[stage_mod]\ntint = \"#102030\"\nhide = [\"stage\"]\n", err,
                      sizeof err) == 0 &&
              d->nset == 2 && !strcmp(d->set[0], "melee:last") && !strcmp(d->set[1], "ssb64:metal") && d->stage_mod.tint[2] == 0x30 &&
              (d->stage_mod.hide & THEME_HIDE_STAGE) && d->stage_mod.light == 1.0F,
          "stage_alt before stage: the set stage still first; [stage_mod]'s tint, hide and its light's default");
    check(theme_parse(d, "name = \"x\"\n[stage_mod]\nsfx_pitch = 0.8\n", err, sizeof err) == 0 && d->stage_mod.sfx_pitch == 0.8F,
          "[stage_mod] sfx_pitch read");
    check(theme_parse(d, "name = \"x\"\n[stage_mod]\nrim = \"#ffffff\"\n", err, sizeof err) == 0 && d->stage_mod.sfx_pitch == 0.0F,
          "[stage_mod] without sfx_pitch: 0 (the games' own pitch)");
    check(theme_parse(d, "name = \"x\"\n[stage_mod]\nsfx_pitch = 0.2\n", err, sizeof err) != 0 && strstr(err, "sfx_pitch"),
          "[stage_mod] sfx_pitch out of range fails");

    // MLG 420 BLAZE IT: the shipped theme.toml parses, and loads without its media (the files are named, never read here).
    f = fopen(SM_SOURCE_DIR "/data_night/themes/mlg/theme.toml", "rb");
    n = f ? fread(text, 1, sizeof text - 1, f) : 0;
    if (f) fclose(f);
    text[n] = 0;
    r = n ? theme_parse(d, text, err, sizeof err) : -1;
    if (r) printf("  %s\n", err);
    check(r == 0 && d->night_only && d->nset >= 5 && !strcmp(d->set[0], "melee:last") && d->nmusic == 6 && d->cine == THEME_CINE_MLG &&
              !strcmp(d->sound_pack, "pack.toml") && d->stage_mod.on && d->stage_mod.silhouette && d->bg == THEME_BG_MLG && d->nsongs >= 6,
          "MLG 420 BLAZE IT: night only, the set stage and four alternatives, six stage tracks, the cinematic, the pack, [[song]] blocks");
    bool menu_start = false;
    for (s32 i = 0; !r && i < d->nsongs; i++) menu_start |= d->songs[i].file == d->menu && d->songs[i].has_start && d->songs[i].start == 90.0F;
    check(menu_start, "MLG: the menu track starts at 1:30");
    f = fopen(SM_SOURCE_DIR "/data_night/themes/mlg/pack.toml", "rb");
    n = f ? fread(text, 1, sizeof text - 1, f) : 0;
    if (f) fclose(f);
    text[n] = 0;
    s32 cues = 0;
    for (const char *c = text; (c = strstr(c, "[[cue]]")); c += 7) cues++;
    check(cues >= 20 && strstr(text, "[music]") && strstr(text, "hit_marker"), "MLG: the sound pack file is there with its cues (its TOML is checked by tools_mlg_pack)");
    free(d);
}

// The skip-to-stage flow on the SSB64 content: a weird theme whose set stage (Melee's) and first alternative (Brawl's) the room
// lacks falls back to its next one (SSB64's Metal Cavern); at night START on the character select goes straight to that stage's
// LOADING with the theme's track, no stage select; the content table carries it; by day the theme isn't offered and the stage
// select opens.
static SessionContent s_weird;
static void run_weird_flow(void)
{
    printf("W2: a weird theme skips the stage select (night only)\n");
    char dir[600], path[700];
    snprintf(dir, sizeof dir, "%s/weird/spiral", tmp_root());
    check(sm_cache_mkdirs(dir), "the weird theme's folder");
    snprintf(path, sizeof path, "%s/theme.toml", dir);
    FILE *f = fopen(path, "wb");
    if (f) {
        fputs("name = \"Spiral\"\nnight_only = true\nstage = \"melee:last\"\nstage_alt = [\"brawl:final\", \"ssb64:metal\"]\n"
              "music = [\"spiral.wav\", \"gone.wav\"]\n[stage_mod]\nlight = 0.6\n[[props]]\nkind = \"suit\"\n",
              f);
        fclose(f);
    }
    snprintf(path, sizeof path, "%s/spiral.wav", dir);
    f = fopen(path, "wb");
    if (f) fputs("not a real wave: the flow only hashes it", f), fclose(f);
    Theme *t = calloc(1, sizeof *t);
    char err[200];
    check(theme_load(t, dir, err, sizeof err) == 0, "it loads");
    SessionThemeSet *set = calloc(1, sizeof *set);
    theme_session(t, &set->t[set->n++]);
    SessionTheme *dt = &set->t[set->n++];   // a plain Default beside it
    dt->id = 7, dt->menu = -1;
    for (s32 k = 0; k < THEME_MAX_SET; k++) dt->set_stages[k] = -1;
    snprintf(dt->label, sizeof dt->label, "DEFAULT");
    for (s32 k = 0; k < THEME_SET_TRACKS; k++) dt->music[k] = -1;
    set->first = t->id;
    s_weird = s_content;
    session_content_attach_themes(&s_weird, set);
    s32 wi = -1, di = -1;
    for (s32 i = 0; i < s_weird.nthemes; i++) {
        if (s_weird.themes[i].id == t->id) wi = i;
        if (s_weird.themes[i].id == 7) di = i;
    }
    const SessionTheme *w = wi >= 0 ? &s_weird.themes[wi] : NULL;
    const s32 metal = w ? w->set_stages[2] : -1;
    check(w && w->night_only && w->nset == 3 && w->set_stages[0] == -1 && w->set_stages[1] == -1 && metal >= 0 && s_weird.stages[metal].game == MGAME_SSB64,
          "no Melee or Brawl here: only the SSB64 alternative resolves");
    if (metal >= 0) printf("  set stage %d: %s\n", (int)metal, s_weird.stages[metal].label);
    const s32 wav = 0;   // (spiral.wav: the definition's first file)
    check(w && w->music[0] == wav && w->music[1] == -1, "its tracks: the file that is there, not the missing one");
    // the content table carries it
    static u8 tab[SESSION_TABLE_MAX];
    size_t tn = session_content_table(&s_weird, tab, sizeof tab);
    SessionContent *back = calloc(1, sizeof *back);
    check(session_content_from_table(back, &s_manifest, tab, tn, err, sizeof err) == 0 && wi >= 0 && di >= 0 && back->themes[wi].night_only &&
              back->themes[wi].set_stages[2] == metal && back->themes[wi].set_stages[0] == -1 && back->themes[wi].music[0] == wav &&
              back->themes[wi].nset == 3 && !back->themes[di].night_only && back->themes[di].nset == 0,
          "the content table round trip keeps night_only, the set stage and its tracks");
    free(back);
    for (s32 night = 1; night >= 0 && wi >= 0; night--) {
        FSession *fs = calloc(1, sizeof *fs);
        fsession_init(fs, &s_weird, (FSessionAssets){ get_assets, &s_cache }, 31);
        fs->st.room.night = (u8)night;
        fs->st.party.theme = (u8)wi;
        fsession_set_room(fs, 3u);
        MenuState *m = &fs->st.menus;
        for (s32 p = 0; p < 2; p++) m->active[p] = m->ready[p] = 1, m->pick[p] = (s16)session_cell_find_in(&s_weird, "mario", MGAME_SSB64), m->game[p] = MGAME_SSB64;
        steps(fs, 2, 0, NULL);
        PadFrame st[SESSION_MAX_PLAYERS];
        memset(st, 0, sizeof st);
        st[0].buttons = PAD_START;
        steps(fs, 1, 0, st);
        if (night) {
            check(session_theme_offered(&fs->st, &s_weird, wi) && party_weird_stage(&fs->st, &s_weird) == metal, "at night the theme is offered with its stage");
            check(fs->st.phase == SESSION_LOADING && fs->st.desc.stage == metal && fs->st.desc.stage_game == MGAME_SSB64,
                  "START: straight to the set stage's LOADING, no stage select");
            check(fs->st.party.track == (u8)(PARTY_TRACK_THEME | wav), "with the theme's track");
            steps(fs, FSESSION_LOAD_TICKS + 30, 0, NULL);
            check(fs->st.phase == SESSION_MATCH && (s32)fs->st.desc.stage == metal, "the match plays on it");
        } else {
            check(!session_theme_offered(&fs->st, &s_weird, wi) && session_theme_offered(&fs->st, &s_weird, di) && party_weird_stage(&fs->st, &s_weird) < 0,
                  "by day the night-only theme isn't offered (the Default is)");
            check(fs->st.phase == SESSION_STAGE, "START by day: the stage select as usual");
            // the host's NIGHT there (FRONTEND §5.22): the room's theme may appear now, with its set stage: the match's shape changed, so the
            // room goes back to the character select, everyone still locked; START goes to its LOADING
            PadFrame sys[SESSION_MAX_PLAYERS];
            memset(sys, 0, sizeof sys);
            sys[0] = pad_sys_night(true);
            fsession_step(fs, sys);
            check(session_night(&fs->st) && fs->st.phase == SESSION_CSS && fs->st.menus.css_phase == CSS_READY,
                  "night at the stage select on a weird theme: back to the character select, still locked");
            steps(fs, 1, 0, st);
            check(fs->st.phase == SESSION_LOADING && fs->st.desc.stage == metal, "START: the set stage's LOADING");
            // a pick of the weird theme at the stage select does the same (by night, from the Default)
            FSession *f2 = calloc(1, sizeof *f2);
            fsession_init(f2, &s_weird, (FSessionAssets){ get_assets, &s_cache }, 31);
            f2->st.room.night = 1;
            f2->st.party.theme = (u8)di;
            fsession_set_room(f2, 3u);
            for (s32 p = 0; p < 2; p++) f2->st.menus.active[p] = f2->st.menus.ready[p] = 1, f2->st.menus.pick[p] = m->pick[p], f2->st.menus.game[p] = MGAME_SSB64;
            steps(f2, 2, 0, NULL);
            steps(f2, 1, 0, st);
            const bool at_stage = f2->st.phase == SESSION_STAGE;
            memset(sys, 0, sizeof sys);
            sys[0] = pad_sys_theme((u8)di);   // (the theme it is on: nothing changes)
            fsession_step(f2, sys);
            const bool stays = f2->st.phase == SESSION_STAGE;
            sys[0] = pad_sys_theme((u8)wi);
            fsession_step(f2, sys);
            check(at_stage && stays && f2->st.party.theme == wi && f2->st.phase == SESSION_CSS && f2->st.menus.css_phase == CSS_READY,
                  "a pick of the weird theme at the stage select: back to the character select too (the same theme again: no)");
            free(f2);
        }
        free(fs);
    }
    // a weird theme none of whose stages this content has: the stage select as usual
    SessionThemeSet *s2 = calloc(1, sizeof *s2);
    *s2 = *set;
    s2->t[0].nset = 1;   // (Melee's stage alone)
    s_weird = s_content;
    session_content_attach_themes(&s_weird, s2);
    s32 wi2 = -1;
    for (s32 i = 0; i < s_weird.nthemes; i++)
        if (s_weird.themes[i].id == t->id) wi2 = i;
    check(wi2 >= 0 && s_weird.themes[wi2].set_stages[0] == -1, "only a Melee stage set, no Melee here: it doesn't resolve");
    FSession *fs = calloc(1, sizeof *fs);
    fsession_init(fs, &s_weird, (FSessionAssets){ get_assets, &s_cache }, 31);
    fs->st.room.night = 1;
    fs->st.party.theme = (u8)(wi2 >= 0 ? wi2 : 0);
    fs->st.menus.active[0] = 1, fs->st.menus.pick[0] = (s16)session_cell_find_in(&s_weird, "mario", MGAME_SSB64), fs->st.menus.game[0] = MGAME_SSB64;
    check(party_weird_stage(&fs->st, &s_weird) < 0, "... so the stage select opens");
    free(fs);
    free(s2);
    free(set);
    free(t);
}

// The menu song's draw (theme.toml menu_music / menu_alt / menu_alt_chance, music = ["menu"]): one draw per visit to the select, from the session
// seed and the match count; odds near 80 / 20; the same song through select, LOADING and the match (the count moves when the match starts), and
// the results; a song a peer lacks is never drawn; the choice rides the content table.
static void run_menu_song(void)
{
    printf("W3: the menu song's draw\n");
    char dir[600], path[700];
    snprintf(dir, sizeof dir, "%s/weird/menusong", tmp_root());
    check(sm_cache_mkdirs(dir), "the theme's folder");
    snprintf(path, sizeof path, "%s/theme.toml", dir);
    FILE *f = fopen(path, "wb");
    if (f) {
        fputs("name = \"Menu Song\"\nnight_only = true\nmenu_music = \"a.wav\"\nmenu_alt = \"b.wav\"\nmenu_alt_chance = 0.2\nstage = \"ssb64:metal\"\nmusic = [\"menu\"]\n", f);
        fclose(f);
    }
    const char *const names[2] = { "a.wav", "b.wav" };
    for (s32 i = 0; i < 2; i++) {
        snprintf(path, sizeof path, "%s/%s", dir, names[i]);
        f = fopen(path, "wb");
        if (f) fputs(i ? "second song stand-in" : "first song stand-in", f), fclose(f);
    }
    Theme *t = calloc(1, sizeof *t);
    char err[200];
    check(theme_load(t, dir, err, sizeof err) == 0, "it loads");
    SessionThemeSet *set = calloc(1, sizeof *set);
    theme_session(t, &set->t[set->n++]);
    set->first = t->id;
    SessionContent *c = calloc(1, sizeof *c);
    *c = s_content;
    session_content_attach_themes(c, set);
    const SessionTheme *w = c->nthemes ? &c->themes[0] : NULL;
    for (s32 i = 0; i < c->nthemes; i++)
        if (c->themes[i].id == t->id) w = &c->themes[i];
    const s32 fa = 0, fb = 1;   // (the definition's file order: menu_music, then menu_alt)
    check(w && w->menu == fa && w->menu_alt == fb && w->menu_alt_pm == 200 && w->music[0] == THEME_MUSIC_MENU, "the table has the two songs, 200 / 1000 and the set track \"menu\"");
    FsState *st = calloc(1, sizeof *st);
    st->party.theme = (u8)(w - c->themes);
    s32 alt = 0, same = 0;
    const s32 seeds = 20000;
    for (s32 i = 0; i < seeds; i++) {
        st->seed = (u32)i * 2654435761u + 17u;
        st->match_count = (u32)(i % 7);
        st->phase = SESSION_CSS;
        const s32 sel = party_menu_file(st, c);
        alt += sel == fb;
        st->phase = SESSION_STAGE;
        bool ok = party_menu_file(st, c) == sel;
        st->phase = SESSION_LOADING;
        ok &= party_menu_file(st, c) == sel;
        st->match_count++;   // (the match begins: the count of matches begun moves on)
        st->phase = SESSION_MATCH;
        ok &= party_menu_file(st, c) == sel;
        st->phase = SESSION_RESULTS;
        ok &= party_menu_file(st, c) == sel;
        same += ok;
    }
    const f32 share = (f32)alt / (f32)seeds;
    printf("  the second song drawn in %.2f%% of %d seeds\n", (double)(share * 100.0F), (int)seeds);
    check(share > 0.19F && share < 0.21F, "the odds come out near 80 / 20");
    check(same == seeds, "the same song through the select, LOADING, the match and its results (the match count moving on doesn't change it)");
    s32 flips = 0;   // successive visits draw again
    for (s32 i = 0; i < 2000; i++) {
        st->seed = 99u, st->phase = SESSION_CSS;
        st->match_count = (u32)i;
        const s32 a = party_menu_file(st, c);
        st->match_count = (u32)i + 1u;
        flips += a != party_menu_file(st, c);
    }
    check(flips > 100 && flips < 900, "each visit to the select draws again");
    u8 tr = 0xFF;
    check(party_weird_track(st, c, &tr) && tr == PARTY_TRACK_MENU, "the set stage's track is the menu's own song");
    // a song a peer lacks: the room plays the other
    SessionContent *c2 = calloc(1, sizeof *c2);
    *c2 = *c;
    SessionTheme *w2 = &c2->themes[w - c->themes];
    w2->files &= ~(1ull << fb);
    s32 nb = 0;
    for (s32 i = 0; i < 2000; i++) st->seed = (u32)i * 7919u, st->match_count = (u32)i, nb += party_menu_file(st, c2) == fb;
    check(nb == 0, "the second song's file missing: never drawn");
    w2->files = (w2->files | (1ull << fb)) & ~(1ull << fa);
    nb = 0;
    for (s32 i = 0; i < 2000; i++) st->seed = (u32)i * 7919u, st->match_count = (u32)i, nb += party_menu_file(st, c2) == fb;
    check(nb == 2000 && party_weird_track(st, c2, &tr) && tr == PARTY_TRACK_MENU, "the first song's file missing: the room plays the second");
    // the wire
    static u8 tab[SESSION_TABLE_MAX];
    const size_t tn = session_content_table(c, tab, sizeof tab);
    SessionContent *back = calloc(1, sizeof *back);
    check(session_content_from_table(back, &s_manifest, tab, tn, err, sizeof err) == 0 && back->themes[w - c->themes].menu_alt == fb &&
              back->themes[w - c->themes].menu_alt_pm == 200 && back->themes[w - c->themes].music[0] == THEME_MUSIC_MENU,
          "the content table round trip keeps menu_alt, its share and the set track \"menu\"");
    free(back);
    free(c2);
    free(st);
    free(c);
    free(set);
    free(t);
}

int main(int argc, char **argv)
{
    party_track_popup = true;
    run_requires();
    run_default_themes();
    run_rotation();
    run_weird_parse();
    const char *rom = SM_IMAGE_SSB64();
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--rom") && i + 1 < argc) rom = argv[++i];
    run_c();
    char err[256];
    if (ssb64_rom_open(rom, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return s_fail != 0;
    }
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) printf("(no manifest: %s)\n", err);
    if (session_content_load_ssb64(&s_content, &s_manifest, err, sizeof err)) {
        printf("FAIL: %s\n", err);
        return 1;
    }
    asset_cache_init(&s_cache, true);
    session_content_part_load(&s_part, &s_manifest, MGAME_SSB64);
    s_parts[MGAME_SSB64] = &s_part;
    // the two folders: the fixtures (the host's), and the other peer's
    FILE *probe = fopen(SM_TEST_THEMES "/sine_party/theme.toml", "rb");
    if (!probe) {
        printf("SKIP A, B, D, E, F: no theme fixtures at %s (make_samples.py --fixtures, CMake's test_themes)\n", SM_TEST_THEMES);
        return s_fail != 0;
    }
    fclose(probe);
    char bd[512];
    const char *da[1] = { SM_TEST_THEMES };
    theme_lib_scan(&s_lib_a, da, 1);
    if (!make_folder_b(bd, sizeof bd)) {
        printf("FAIL: can't make the second folder under %s\n", tmp_root());
        return 1;
    }
    const char *db[1] = { bd };
    theme_lib_scan(&s_lib_b, db, 1);
    u64 sine = 0;
    for (s32 i = 0; i < s_lib_a.n; i++)
        if (!strcmp(s_lib_a.t[i]->folder, "sine_party")) sine = s_lib_a.t[i]->id;
    theme_lib_set(&s_lib_a, &s_set_a, sine);
    theme_lib_set(&s_lib_b, &s_set_b, 0);
    printf("folders: %d sample themes; the other peer's %d (%s)\n", (int)s_lib_a.n, (int)s_lib_b.n, bd);
    check(s_lib_a.n == 5 && s_lib_b.n == 2, "the folders load");
    s_local = s_content;
    session_content_attach_themes(&s_local, &s_set_a);
    run_d();
    run_weird_flow();
    run_menu_song();
    run_b();
    run_e();
    run_f();
    run_g();
    run_h();
    run_a();
    run_s();
    theme_lib_free(&s_lib_a);
    theme_lib_free(&s_lib_b);
    asset_cache_free(&s_cache);
    printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
    return s_fail != 0;
}
