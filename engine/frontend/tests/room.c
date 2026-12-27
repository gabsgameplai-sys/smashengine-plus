// frontend_room — the room's synced flow (FRONTEND §3.10): the all-ready barrier, the stage select's
// draw and players leaving, through the shipped rollback Session over the in-memory lossy channel
// (engine/session/tests/lossy_chan.h), each machine a real FSession played by bot.h with the netplay
// driver's barrier rule (netplay.c barrier_frame: ready once the phase's tick is confirmed and, for
// LOADING, the match's assets are present).
//
//   frontend_room [--rom smash_64.z64]
//
// Runs:
//   A. three machines, three SSB64 players, each bot locking a different stage. Machine 2 is slow to
//      load: it holds its ready frame 90 frames after the others. Checks: confirmed checksums agree
//      tick for tick; every machine starts the match on the same tick, no earlier than machine 2's
//      first ready frame lands; the drawn stage is the same everywhere and one of the three picks.
//      Then machine 2 vanishes 150 ticks into the match; the other two agree on its last tick (the
//      leave agreement netplay.c runs over "SMLV" reports, done here in-process: the frames one lacks
//      are injected from the other, net_inject) and retire its stream at max + 1 (net_retire). Checks:
//      both remove its fighter (out, its bodies gone, MatchStats.gone) and still agree tick for tick;
//      the match goes on with two fighters until the bot quits it.
//   B. two machines; machine 1 vanishes in the match: machine 0's match ends (it started with two
//      fighters) and its results mark P2 DISCONNECTED.
//   C. one player alone (local): the match starts and runs until the pause menu quits it (practice).
//   D. the draw itself: over many seeds, each of three picks is drawn.
//   F. machine 2 leaves on the stage select or its LOADING (16 tick offsets): the other two start the match and agree.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bot.h"
#include "lossy_chan.h"
#include "session.h"
#include "ssb64_rom.h"
#include "sm_imagepath.h"

#define MACH 3
#define MAX_ITERS 6000
#define SLOW_FRAMES 90

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static int s_fail;

static void check(bool ok, const char *what)
{
    if (!ok) {
        printf("  FAIL  %s\n", what);
        s_fail++;
    }
}

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

typedef struct Peer {
    s32 me;
    Session *s;
    FSession *fs;
    Bot bot;
    u64 sums[MAX_ITERS + 64];
    bool vanished;
    u64 slow_seen, release_tick, match_start, match_stage;
    bool saw_match, saw_results, saw_out2, decided;
    u8 results_gone;
    u8 results_place0;
} Peer;

static Chan s_ch;
static Peer s_pr[MACH];
static s32 s_np;
static u64 s_now;

static void hook_send(void *user, s32 src, s32 dest, const u8 *buf, u32 len)
{
    (void)user, (void)src;
    if (dest >= 0 && dest < s_np && !s_pr[dest].vanished) chan_push(&s_ch, s_now, dest, buf, len);
}

static void hook_confirmed(void *user, u64 tick, u64 sum, const PadFrame *in, s32 lanes)
{
    (void)in, (void)lanes;
    Peer *p = user;
    if (tick < MAX_ITERS + 64) p->sums[tick] = sum;
}

static SessionSimIface s_iface;

static void peer_init(Peer *p, s32 me, s32 n, u32 seed)
{
    memset(p, 0, sizeof *p);
    p->me = me;
    p->fs = calloc(1, sizeof *p->fs);
    fsession_init(p->fs, &s_content, (FSessionAssets){ get_assets, &s_cache }, seed);
    fsession_set_room(p->fs, (u8)((1u << n) - 1u));
    SessionConfig c;
    session_config_defaults(&c);
    c.lanes = n;
    c.streams = n;
    c.local_stream = me;
    SessionHooks h = { .user = p, .send = hook_send, .confirmed = hook_confirmed };
    p->s = session_create(&c, &s_iface, p->fs, &h);
    bot_init(&p->bot, me);
    p->bot.fighter = "mario";
    p->bot.rounds = 1;
    p->bot.match_ticks = 0;
}

// One frame of one machine: deliver, build what its view is loading, then its stream's frame (the pad,
// or while its view shows the barrier open, the netplay driver's ready rule) and session_frame.
static void peer_frame(Peer *p, u64 slow)
{
    u8 buf[CHAN_PKT];
    u32 len;
    while (chan_pull(&s_ch, s_now, p->me, buf, &len)) session_recv(p->s, buf, len);
    FSession *fs = p->fs;
    MatchKey k;
    if (fsession_pending_key(fs, &k)) asset_cache_get(&s_cache, &k, true);
    PadFrame pad = bot_pad(&p->bot, fs), f;
    memset(&f, 0, sizeof f);
    s32 kind = fsession_barrier_kind(fs);
    if (kind) {
        bool ready = net_confirmed(&p->s->net) >= fs->st.phase_tick + 1;
        if (kind == 2) {
            ready = ready && fsession_pending_key(fs, &k) && get_assets(&s_cache, &k);
            if (ready && slow) {
                if (!p->slow_seen) p->slow_seen = s_now;
                ready = s_now >= p->slow_seen + slow;
            }
            if (ready && !p->release_tick) p->release_tick = p->s->tick;
        }
        if (ready) f = pad_sys(PAD_SYS_READY);
    } else {
        f = pad;
        pad_sanitize(&f);
    }
    PadFrame local[NET_MAX_STREAMS];
    memset(local, 0, sizeof local);
    local[p->me] = f;
    session_frame(p->s, local, true);
    // what this view shows (the last value written stands: rollbacks rewrite it before it's confirmed)
    if (fs->st.phase == SESSION_MATCH) {
        p->saw_match = true;
        p->match_start = fs->st.phase_tick;
        p->match_stage = (u64)fs->st.desc.stage;
        p->decided = fs->st.timer > 0;   // (GAME!: the match decided, not quit)
        if (fs->st.room.gone & 4u) p->saw_out2 = fs->sim.world.rules.out[2] != 0;
    }
    // the match's end: its results, or (no victory screen of today's: a lone winner, by day) straight back to the select screen, the stats kept
    if (fs->st.phase == SESSION_RESULTS || (p->decided && fs->st.phase == SESSION_CSS)) {
        p->saw_results = true;
        p->results_gone = fs->st.stats.gone;
        p->results_place0 = fs->st.stats.place[0];
    }
}

// The leave agreement for stream g among the machines still here (netplay.c's REPORT exchange, in
// process): each holds the leaver's input through have_thru; the one short takes the other's frames;
// the stream is retired at max + 1 everywhere.
static u64 agree_leave(s32 g)
{
    u64 mx = 0;
    for (s32 i = 0; i < s_np; i++)
        if (!s_pr[i].vanished && s_pr[i].s->net.have_thru[g] > mx) mx = s_pr[i].s->net.have_thru[g];
    const NetState *src = NULL;
    for (s32 i = 0; i < s_np; i++)
        if (!s_pr[i].vanished && s_pr[i].s->net.have_thru[g] == mx) src = &s_pr[i].s->net;
    PadFrame gone = pad_sys(PAD_SYS_GONE);
    for (s32 i = 0; i < s_np; i++) {
        Peer *p = &s_pr[i];
        if (p->vanished) continue;
        NetState *n = &p->s->net;
        for (u64 t = n->have_thru[g] + 1; t <= mx; t++) net_inject(n, g, t, &src->ring[g][t % NET_RING], 1);
        check(net_retire(n, g, mx + 1, &gone), "net_retire accepts the agreed tick");
    }
    return mx + 1;
}

static void run_setup(s32 n, u32 seed)
{
    memset(&s_ch, 0, sizeof s_ch);
    s_ch.rng = 0x1234567ull + seed;
    s_ch.latency = 3;
    s_ch.jitter = 3;
    s_ch.loss_pct = 5;
    s_np = n;
    s_now = 0;
    for (s32 i = 0; i < n; i++) peer_init(&s_pr[i], i, n, seed);
}

static void run_free(void)
{
    for (s32 i = 0; i < s_np; i++) {
        session_destroy(s_pr[i].s);
        free(s_pr[i].fs);
    }
}

static bool sums_agree(s32 a, s32 b, u64 *upto)
{
    u64 lim = s_pr[a].s->net.ck_noted_thru < s_pr[b].s->net.ck_noted_thru ? s_pr[a].s->net.ck_noted_thru : s_pr[b].s->net.ck_noted_thru;
    if (lim > MAX_ITERS) lim = MAX_ITERS;
    *upto = lim;
    for (u64 t = 1; t <= lim; t++)
        if (s_pr[a].sums[t] != s_pr[b].sums[t]) {
            printf("  sums of machines %d and %d differ at tick %llu\n", (int)a, (int)b, (unsigned long long)t);
            return false;
        }
    return lim > 0;
}

static void run_a(void)
{
    printf("A: three machines, a slow loader, three stage picks, machine 2 leaves in the match\n");
    run_setup(3, 42);
    for (s32 i = 0; i < 3; i++) {
        s_pr[i].bot.own_stage = true;
        s_pr[i].bot.stages[0] = i;   // Castle, Sector Z, Jungle: three different picks
        s_pr[i].bot.nstages = 1;
    }
    s_pr[0].bot.match_ticks = 700;
    u64 gone_at = 0, left_tick = 0;
    for (u64 it = 0; it < MAX_ITERS; it++) {
        s_now++;
        for (s32 i = 0; i < 3; i++)
            if (!s_pr[i].vanished) peer_frame(&s_pr[i], i == 2 ? SLOW_FRAMES : 0);
        const FsState *v0 = &s_pr[0].fs->st;
        if (!s_pr[2].vanished && v0->phase == SESSION_MATCH && s_pr[0].s->net.ck_noted_thru > v0->phase_tick + 150) {
            s_pr[2].vanished = true;   // no BYE: the others notice the silence
            gone_at = it;
        }
        if (gone_at && !left_tick && it == gone_at + 20) left_tick = agree_leave(2);
        bool done = left_tick && bot_done(&s_pr[0].bot, s_pr[0].fs) && bot_done(&s_pr[1].bot, s_pr[1].fs);
        for (s32 i = 0; i < 2 && done; i++) done = s_pr[i].s->net.ck_noted_thru + 12 >= s_pr[i].s->tick;
        if (done) break;
    }
    for (s32 i = 0; i < 2; i++)
        printf("  machine %d: tick %llu noted %llu phase %u matches %u done %d\n", (int)i, (unsigned long long)s_pr[i].s->tick,
               (unsigned long long)s_pr[i].s->net.ck_noted_thru, s_pr[i].fs->st.phase, s_pr[i].fs->st.match_count,
               bot_done(&s_pr[i].bot, s_pr[i].fs));
    u64 upto = 0;
    check(sums_agree(0, 1, &upto), "machines 0 and 1 confirm the same checksums");
    u64 upto2 = 0;
    check(sums_agree(0, 2, &upto2), "machine 2 agreed until it vanished");
    bool same_start = s_pr[0].match_start == s_pr[1].match_start && s_pr[0].match_start == s_pr[2].match_start;
    check(same_start, "the match began on the same tick on every machine");
    u64 delay = (u64)s_pr[0].s->net.delay;
    check(s_pr[2].release_tick && s_pr[0].match_start + 1 >= s_pr[2].release_tick + delay, "the match waited for machine 2's ready frame");
    check(s_pr[2].release_tick > s_pr[0].release_tick + SLOW_FRAMES / 2, "machine 2 really was the slow one");
    bool same_stage = s_pr[0].match_stage == s_pr[1].match_stage && s_pr[0].match_stage == s_pr[2].match_stage;
    s32 picks[3];
    for (s32 i = 0; i < 3; i++) picks[i] = bot_stage_index(&s_content, MGAME_SSB64, i);
    bool a_pick = (s32)s_pr[0].match_stage == picks[0] || (s32)s_pr[0].match_stage == picks[1] || (s32)s_pr[0].match_stage == picks[2];
    check(same_stage && a_pick, "the drawn stage is one of the picks, the same everywhere");
    for (s32 i = 0; i < 2; i++) {
        const FSession *fs = s_pr[i].fs;
        check(fs->st.room.gone == 4u && !(fs->st.room.present & 4u), "stream 2 left the room");
        check(s_pr[i].saw_out2, "its fighter was put out");
        check((fs->st.stats.gone & 4u) != 0, "the match's stats mark it gone");
        check(!s_pr[i].saw_results, "the match went on with two fighters (no results until quit)");
        check(s_pr[i].s->net.gone_from[2] == left_tick, "retired at the agreed tick");
    }
    printf("  match at tick %llu on stage %s (picks %s/%s/%s); machine 2 ready at %llu (machine 0 at %llu); "
           "stream 2 retired at tick %llu; %llu ticks compared, rollbacks %llu/%llu\n",
           (unsigned long long)s_pr[0].match_start, s_content.stages[s_pr[0].match_stage].label, s_content.stages[picks[0]].label,
           s_content.stages[picks[1]].label, s_content.stages[picks[2]].label, (unsigned long long)s_pr[2].release_tick,
           (unsigned long long)s_pr[0].release_tick, (unsigned long long)left_tick, (unsigned long long)upto,
           (unsigned long long)s_pr[0].s->net.st_rollbacks, (unsigned long long)s_pr[1].s->net.st_rollbacks);
    run_free();
}

static void run_b(void)
{
    printf("B: two machines; machine 1 leaves in the match, which ends with P2 DISCONNECTED (no day scene without it: back to the select screen)\n");
    run_setup(2, 7);
    u64 gone_at = 0, left_tick = 0;
    for (u64 it = 0; it < MAX_ITERS; it++) {
        s_now++;
        for (s32 i = 0; i < 2; i++)
            if (!s_pr[i].vanished) peer_frame(&s_pr[i], 0);
        const FsState *v0 = &s_pr[0].fs->st;
        if (!s_pr[1].vanished && v0->phase == SESSION_MATCH && s_pr[0].s->net.ck_noted_thru > v0->phase_tick + 100) {
            s_pr[1].vanished = true;
            gone_at = it;
        }
        if (gone_at && !left_tick && it == gone_at + 20) left_tick = agree_leave(1);
        if (left_tick && s_pr[0].saw_results && (s_pr[0].fs->st.phase == SESSION_CSS || s_pr[0].fs->st.timer > 30)) break;
    }
    check(s_pr[0].saw_results, "machine 0's match ended");
    check(s_pr[0].results_gone == 2u, "its results mark P2 disconnected");
    check(s_pr[0].results_place0 == 0, "P1 is first");
    printf("  retired at tick %llu; results: gone %02x, P1 place %u\n", (unsigned long long)left_tick, (unsigned)s_pr[0].results_gone,
           (unsigned)s_pr[0].results_place0 + 1u);
    run_free();
}

static void run_c(void)
{
    printf("C: one player alone: a practice match runs until the pause menu quits it\n");
    FSession *fs = calloc(1, sizeof *fs);
    fsession_init(fs, &s_content, (FSessionAssets){ get_assets, &s_cache }, 3);
    fsession_set_room(fs, 1u);
    Bot b;
    bot_init(&b, 0);
    b.rounds = 1;
    b.match_ticks = 900;
    u64 match_ticks = 0;
    bool decided = false;
    for (u64 t = 0; t < 3000 && !bot_done(&b, fs); t++) {
        MatchKey k;
        if (fsession_pending_key(fs, &k)) asset_cache_get(&s_cache, &k, true);
        PadFrame in[SESSION_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        in[0] = fsession_barrier_waiting(fs) ? pad_sys(PAD_SYS_READY) : bot_pad(&b, fs);
        fsession_step(fs, in);
        if (fs->st.phase == SESSION_MATCH) {
            match_ticks++;
            decided |= fs->st.timer > 0;
        }
    }
    check(bot_done(&b, fs) && fs->st.match_count == 1, "the match was played and quit back to the character select");
    check(match_ticks >= 900 && !decided, "one fighter is never a decided game");
    printf("  %llu match ticks, back on the select screen at tick %llu\n", (unsigned long long)match_ticks, (unsigned long long)fs->st.tick);
    free(fs);
}

static void run_d(void)
{
    printf("D: the draw names each player the stage select's picker over many matches\n");
    FsState st;
    memset(&st, 0, sizeof st);
    for (s32 p = 0; p < 3; p++) st.menus.active[p] = 1;
    s32 hits[4] = { 0 };
    for (u32 seed = 1; seed <= 64; seed++) {
        st.seed = seed * 7919u;
        for (u32 m = 0; m < 4; m++) {
            st.match_count = m;
            s32 d = party_draw(&st);
            if (d >= 0 && d <= 2) hits[d]++;
            check(d == party_draw(&st), "the draw is a function of the state");
        }
    }
    check(hits[0] > 30 && hits[1] > 30 && hits[2] > 30, "every player picks now and then");
    st.room.gone = 2u;   // a player who left is never drawn
    bool never = true;
    for (u32 m = 0; m < 64; m++) st.match_count = m, never &= party_draw(&st) != 1;
    check(never, "a player who left is never the picker");
    printf("  %d / %d / %d of 256\n", hits[0], hits[1], hits[2]);
}

static void run_e(void)
{
    printf("E: the room's day / night: seeded by the content flag, set only by stream 0's night frame, kept by a snapshot\n");
    SessionContent c = s_content;
    c.flags |= SESSION_CONTENT_NIGHT;
    FSession *fs = calloc(1, sizeof *fs), *fs2 = calloc(1, sizeof *fs2);
    fsession_init(fs, &c, (FSessionAssets){ get_assets, &s_cache }, 5);
    fsession_set_room(fs, 3u);
    check(session_night(&fs->st), "a content that starts at night seeds RoomState.night");
    PadFrame in[SESSION_MAX_PLAYERS];
    memset(in, 0, sizeof in);
    in[1] = pad_sys_night(false);   // stream 1 (a guest) asks for day: ignored
    fsession_step(fs, in);
    check(session_night(&fs->st), "a guest's night frame is ignored");
    memset(in, 0, sizeof in);
    in[0] = pad_sys_night(false);
    fsession_step(fs, in);
    check(!session_night(&fs->st), "the host's night frame sets day");
    memset(in, 0, sizeof in);
    fsession_step(fs, in);
    check(!session_night(&fs->st), "and it stays (no frame, no change)");
    void *snap = malloc(fsession_state_size());
    fsession_save(fs, snap);
    fsession_init(fs2, &c, (FSessionAssets){ get_assets, &s_cache }, 5);   // (a fresh session seeded at night)
    fsession_load(fs2, snap);
    check(!session_night(&fs2->st), "a snapshot carries the value (not the content's seed)");
    in[0] = pad_sys_night(true);
    fsession_step(fs, in);
    fsession_step(fs2, in);
    check(session_night(&fs->st) && session_night(&fs2->st) && fsession_checksum(fs) == fsession_checksum(fs2), "both then take the same night frame and agree");
    free(snap);
    free(fs2);
    free(fs);
}

// F: machine 2 leaves on the stage select or its LOADING, at each tick offset from the stage select's opening: the two left
// must start the match (its fighter out from the start) and agree. (The netplay driver's match-assets handshake, which once
// waited for the leaver forever, is not run here: room_e2e covers it, engine/session/tests/assets.c its hs_forget.)
static void run_f(void)
{
    printf("F: machine 2 leaves on the stage select / LOADING, at each tick from its opening\n");
    s32 stuck = 0, runs = 0;
    for (u64 off = 0; off < 48; off += 3) {
        run_setup(3, 77 + (u32)off);
        s_pr[0].bot.match_ticks = 120;
        u64 open_tick = 0, gone_at = 0, left_tick = 0;
        bool started = false;
        u32 leave_phase = 0;
        for (u64 it = 0; it < 3000; it++) {
            s_now++;
            for (s32 i = 0; i < 3; i++)
                if (!s_pr[i].vanished) peer_frame(&s_pr[i], 0);
            const Peer *p0 = &s_pr[0];
            const FsState *v0 = &p0->fs->st;
            if (!open_tick && v0->phase == SESSION_STAGE && p0->s->net.ck_noted_thru > v0->phase_tick) open_tick = v0->phase_tick;
            // machine 2 stops once the others confirmed `off` ticks past the stage select's opening
            if (open_tick && !s_pr[2].vanished && p0->s->net.ck_noted_thru >= open_tick + off) {
                s_pr[2].vanished = true;
                gone_at = it;
                leave_phase = s_pr[2].fs->st.phase;
            }
            if (gone_at && !left_tick && it == gone_at + 20) left_tick = agree_leave(2);
            if (left_tick && s_pr[0].fs->st.phase == SESSION_MATCH && s_pr[1].fs->st.phase == SESSION_MATCH &&
                s_pr[0].s->net.ck_noted_thru > s_pr[0].fs->st.phase_tick + 30) {
                started = true;
                break;
            }
        }
        runs++;
        u64 upto = 0;
        bool agree = sums_agree(0, 1, &upto);
        if (!started || !agree) {
            stuck++;
            const FsState *v = &s_pr[0].fs->st;
            printf("  offset %llu (machine 2 left in phase %u, retired at %llu): phase %u picker %d present %02x ready %02x barrier %u%s\n",
                   (unsigned long long)off, leave_phase, (unsigned long long)left_tick, v->phase, (int)v->party.picker, (unsigned)v->room.present,
                   (unsigned)v->room.ready, (unsigned)v->room.barrier, agree ? "" : " (checksums differ)");
        }
        run_free();
    }
    printf("  %d of %d offsets reached the match with the two left\n", runs - stuck, runs);
    check(stuck == 0, "a leave on the stage select or its LOADING never holds the room there");
}

int main(int argc, char **argv)
{
    const char *rom = SM_IMAGE_SSB64();
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--rom") && i + 1 < argc) rom = argv[++i];
    char err[256];
    if (ssb64_rom_open(rom, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 0;
    }
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) printf("(no manifest: %s)\n", err);
    if (session_content_load_ssb64(&s_content, &s_manifest, err, sizeof err)) {
        printf("FAIL: %s\n", err);
        return 1;
    }
    asset_cache_init(&s_cache, true);
    s_iface = fsession_iface();
    run_d();
    run_e();
    run_c();
    run_b();
    run_a();
    run_f();
    asset_cache_free(&s_cache);
    printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
    return s_fail != 0;
}
