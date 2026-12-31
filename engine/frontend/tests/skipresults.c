// frontend_skipresults — START leaves a decided match for the character select at once (FRONTEND §3.10 "The victory screen"): from the
// step after the decision (the GAME! window's first tick) through the whole victory screen, one fresh press by any player in the room goes
// straight to the character select, on the same tick on every peer. SSB64 data (SKIPs without it): Mario vs Mario, P1 runs off the edge
// every stock (four self-destructs), P2 stands still and wins.
//   A. A local session on the room's match descriptor: its own reference run finds the decision's step D and the step that opens the
//      results, O (match ticks from the match's first), and local runs check the exact ticks: START by P2 on D + 1 (the match's last tick
//      + 1), by P1 (the loser) on O + 1 (the results' first tick) and in the middle of the GAME! window each put the session on the
//      character select on that very tick; a START held from a pause opened on D (the decision then made on the resume's tick) through
//      the GAME! window and 60 ticks into the results does not skip, a fresh press after the release does, on its tick.
//   B. Two netplay peers over a lossy loopback (NP_LOOP: 40 +- 30 ms, 5% loss, so a press reaches the other peer late and rolls it back),
//      each peer's pad stamped for a tick worked out from the match's first. B0, nobody pressing, measures the room's own D and O (the
//      room's match is not the local one to the tick: the room carries each player's input options), then the same cases:
//        1. P2's START on D + 1; 2. P1's START on O + 1; 3. the held START, then the fresh press;
//      each: both peers on the character select from the press's tick, their checksums equal at every tick both have.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assetcache.h"
#include "bot.h"
#include "fsession.h"
#include "manifest.h"
#include "netplay.h"
#include "ssb64_rom.h"
#include "sm_imagepath.h"

static int s_fail;
static void check(bool ok, const char *what)
{
    printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    s_fail += !ok;
}

static Manifest s_mf;
static SessionContent s_c, s_part;
static const SessionContent *s_parts[MGAME_COUNT];
static AssetCache s_cache;

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

// P1's pad m ticks into the match: right at full tilt, a B now and then (off the edge, every stock).
static PadFrame runner(s64 m)
{
    PadFrame p;
    memset(&p, 0, sizeof p);
    if (m > 20) p.sx = 127;
    if (m > 20 && m % 40 == 0) p.buttons = PAD_B;
    return p;
}

// --- A: the local runs ----------------------------------------------------------------------------------------------------------

static s64 s_dec = -1, s_open = -1;   // the decision's step and the results' opening step, from the match's first tick

// The cases: who presses START on which match tick (REF: nobody).
enum { REF = -1, NET_GAME1, NET_RESULTS0, NET_HELD, LOCAL_MID };
static s64 held_to(void) { return s_dec + 10 + (s_open - s_dec) + 60; }
static bool case_press(s32 kase, s32 port, s64 m)
{
    switch (kase) {
    case NET_GAME1: return port == 1 && m == s_dec + 1;
    case NET_RESULTS0: return port == 0 && m == s_open + 1;
    case NET_HELD: return port == 1 && (m == s_dec || (m >= s_dec + 10 && m <= held_to()) || m == held_to() + 5);
    case LOCAL_MID: return port == 1 && m == s_dec + 2 + (s_open - s_dec) / 2;
    default: return false;
    }
}
// The match tick each case should be back on the character select on.
static s64 case_want(s32 kase)
{
    return kase == NET_GAME1 ? s_dec + 1 : kase == NET_RESULTS0 ? s_open + 1 : kase == NET_HELD ? held_to() + 5 : s_dec + 2 + (s_open - s_dec) / 2;
}

// One local session from the descriptor, stepped (P1 the runner, the case's presses) until the character select or `limit` match ticks.
// Returns the match tick the session went back to the character select on (-1 never); the reference (REF) records D and O.
static s64 local_run(const SessionContent *c, const MatchDesc *d, s32 kase, s64 limit)
{
    FSession *fs = calloc(1, sizeof *fs);
    fsession_init(fs, c, (FSessionAssets){ get_assets, &s_cache }, 99);
    fsession_start_loading(fs, d);
    s64 m0 = -1, back = -1;
    for (s32 guard = 0; guard < 20000 && back < 0; guard++) {
        const u64 x = fs->st.tick;
        if (m0 < 0 && fs->st.phase == SESSION_MATCH) m0 = (s64)x;
        const s64 m = m0 >= 0 ? (s64)x - m0 : -1;
        if (m0 >= 0 && m > limit) break;
        PadFrame in[SESSION_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        if (m0 >= 0) in[0] = runner(m);
        for (s32 p = 0; p < 2; p++)
            if (m0 >= 0 && case_press(kase, p, m)) in[p].buttons |= PAD_START;
        MatchKey k;
        if (fsession_pending_key(fs, &k)) asset_cache_get(&s_cache, &k, true);
        const SessionPhase before = fs->st.phase;
        fsession_step(fs, in);
        if (kase == REF && before == SESSION_MATCH && fs->st.phase == SESSION_MATCH && fs->st.timer == 1 && s_dec < 0) s_dec = m;
        if (kase == REF && before == SESSION_MATCH && fs->st.phase == SESSION_RESULTS && s_open < 0) s_open = m;
        if (m0 >= 0 && before != SESSION_CSS && fs->st.phase == SESSION_CSS) back = fs->st.phase_tick == x ? m : -2;
        if (kase == REF && s_open >= 0 && m > s_open + 5) break;
    }
    free(fs);
    return back;
}

// --- B: two netplay peers ----------------------------------------------------------------------------------------------------------

#define FRAMES 9000
#define SUMS (FRAMES + 512)
typedef struct Mail { s32 len; u8 buf[NET_MAX_PACKET]; } Mail;
typedef struct Mach {
    Netplay *np;
    Bot bot;
    bool bot_on;
    Mail *box;
    u32 nbox, cap;
    u64 sums[SUMS];
    bool have[SUMS];
} Mach;
static Mach s_m[2];
static SessionContent s_mc[2];

static void route(void *user, s32 dest, const u8 *buf, u32 len)
{
    (void)user;
    if (dest < 0 || dest > 1 || len > NET_MAX_PACKET) return;
    Mach *m = &s_m[dest];
    if (m->nbox == m->cap) m->cap = m->cap ? m->cap * 2 : 256, m->box = realloc(m->box, sizeof *m->box * m->cap);
    m->box[m->nbox].len = (s32)len;
    memcpy(m->box[m->nbox++].buf, buf, len);
}

static void on_sum(void *user, u64 tick, u64 sum)
{
    Mach *m = user;
    if (tick < SUMS) m->sums[tick] = sum, m->have[tick] = true;
}


// Part A on the room's match descriptor (stage, seed), once, when the reference case's match begins: its own reference (a local session has
// no room, so no player options: its match is not the peers' to the tick), then the cases.
static bool s_local_done;
static void local_cases(const FSession *view)
{
    if (s_local_done) return;
    s_local_done = true;
    const MatchDesc d = view->st.desc;
    const s64 nd = s_dec, no = s_open;   // (the peers' values, if known: kept)
    s_dec = s_open = -1;
    local_run(view->content, &d, REF, 6000);
    printf("A: local runs of the room's match (decided on its match tick %lld, the results open on %lld)\n", (long long)s_dec, (long long)s_open);
    check(s_dec > 0 && s_open > s_dec, "the local match is decided and its results open");
    static const char *const what[] = { "START on the match's last tick + 1 (P2): the character select on that tick",
                                        "START on the results' first tick (P1, the loser): the character select on that tick",
                                        "a START held from a pause on the decision's tick does not skip; a fresh press after it does, on its tick",
                                        "START in the middle of the GAME! window: the character select on that tick" };
    if (s_dec > 0 && s_open > s_dec)
        for (s32 k = NET_GAME1; k <= LOCAL_MID; k++) check(local_run(view->content, &d, k, 6000) == case_want(k), what[k]);
    s_dec = nd, s_open = no;
}

// The pad for the tick this peer stamps next (T): the bot's on the select screens; in the match (its first tick M as this peer's view has
// it) P1 the runner, and the case's presses on T relative to M.
static PadFrame net_pad(Mach *mc, FSession *fs, s32 me, s32 kase, s64 *m0)
{
    if (!mc->bot_on) bot_init(&mc->bot, me), mc->bot.rounds = 1, mc->bot.match_ticks = 0, mc->bot_on = true;
    PadFrame p = bot_pad(&mc->bot, fs);
    // (the match's first tick as the view has it now: a view that predicted the other peer's ready frame may have begun it a tick early,
    // and the rollback moves it)
    if (fs->st.phase == SESSION_MATCH && *m0 != (s64)fs->st.phase_tick) *m0 = (s64)fs->st.phase_tick;
    if (kase == REF && fs->st.phase == SESSION_MATCH) local_cases(fs);
    if (*m0 < 0 || (fs->st.phase != SESSION_MATCH && fs->st.phase != SESSION_RESULTS)) return p;
    // the reference case: P1's own view (its input its own, P2's neutral, so never mispredicted) marks the decision and the results' opening
    const s64 v = (s64)fs->st.tick - 1 - *m0;   // (the match tick this view last stepped)
    if (kase == REF && me == 0 && fs->st.phase == SESSION_MATCH && fs->st.timer == 1) s_dec = v;
    if (kase == REF && me == 0 && fs->st.phase == SESSION_RESULTS && fs->st.timer == 0 && s_open < 0) s_open = v;
    // (the frame stamped for session tick T is the pad of the session's T-th step: the FSession's tick T - 1)
    const s64 t = (s64)net_next_local_tick(&mc->np->s->net, me) - 1, m = t - *m0;
    memset(&p, 0, sizeof p);
    if (me == 0) p = runner(m);
    if (kase != REF && case_press(kase, me, m)) p.buttons |= PAD_START;
    return p;
}

// Runs the case; *back: each peer's match tick of its return to the character select (its CSS phase_tick less its match's first tick).
static void run_net(s32 kase, const char *what)
{
    printf("B%d: two netplay peers, %s\n", kase + 1, what);
    if (kase == REF) s_dec = s_open = -1;
    char err[256];
    for (s32 i = 0; i < 2; i++) {
        Mach *m = &s_m[i];
        memset(m, 0, sizeof *m);
        NetplayConfig c;
        memset(&c, 0, sizeof c);
        c.mode = NP_LOOP, c.loop_send = route, c.loop_me = i, c.loop_addr = NET_SPEC_BASE, c.loop_streams = 2, c.loop_seed = 0x5c1full + (u64)kase;
        c.slots = 2, c.latency_ms = 40, c.jitter_ms = 30, c.loss_pct = 5;
        c.manifest = &s_mf, c.content = &s_mc[i], c.parts = s_parts, c.cache = &s_cache, c.on_sum = on_sum, c.sum_user = m;
        s_mc[i] = s_c;
        m->np = netplay_create(&c, err, sizeof err);
        if (!m->np) { check(false, err); return; }
    }
    s64 m0[2] = { -1, -1 };
    u64 now = 1000;
    s32 settle = 0;
    for (u32 f = 0; f < FRAMES && settle < 90; f++) {
        now += f % 3 == 0 ? 17 : 16;
        for (s32 i = 0; i < 2; i++) {
            Mach *m = &s_m[i];
            for (u32 k = 0; k < m->nbox; k++) netplay_deliver(m->np, m->box[k].buf, (u32)m->box[k].len);
            m->nbox = 0;
            FSession *fs = netplay_fsession(m->np);
            PadFrame p;
            memset(&p, 0, sizeof p);
            if (fs && m->np->me >= 0) p = net_pad(m, fs, m->np->me, kase, &m0[i]);
            netplay_frame(m->np, &p, true, now);
        }
        const FSession *a = netplay_fsession(s_m[0].np), *b = netplay_fsession(s_m[1].np);
        const bool both = a && b && m0[0] >= 0 && a->st.phase == SESSION_CSS && b->st.phase == SESSION_CSS && a->st.match_count >= 1 && b->st.match_count >= 1;
        settle += both && s_m[0].np->last_confirmed_tick > a->st.phase_tick + 30 && s_m[1].np->last_confirmed_tick > b->st.phase_tick + 30;
        if (kase == REF && s_open >= 0 && a && a->st.phase == SESSION_RESULTS && a->st.timer > 60) break;
    }
    const FSession *a = netplay_fsession(s_m[0].np), *b = netplay_fsession(s_m[1].np);
    if (kase == REF) {
        printf("  the peers' match: decided on its match tick %lld, the results open on %lld\n", (long long)s_dec, (long long)s_open);
        check(s_dec > 0 && s_open > s_dec, "the peers' match is decided and its results open");
        for (s32 i = 0; i < 2; i++) netplay_destroy(s_m[i].np), free(s_m[i].box);
        return;
    }
    const s64 want = case_want(kase);
    s64 back[2] = { -1, -1 };
    for (s32 i = 0; i < 2; i++) {
        const FSession *fs = i ? b : a;
        if (fs && fs->st.phase == SESSION_CSS && m0[i] >= 0 && fs->st.match_count >= 1) back[i] = (s64)fs->st.phase_tick - m0[i];
    }
    s32 cmp = 0, bad = 0;
    for (u32 t = 0; t < SUMS; t++)
        if (s_m[0].have[t] && s_m[1].have[t]) cmp++, bad += s_m[0].sums[t] != s_m[1].sums[t];
    printf("  rollbacks %llu / %llu\n", (unsigned long long)s_m[0].np->s->net.st_rollbacks, (unsigned long long)s_m[1].np->s->net.st_rollbacks);
    printf("  the match from tick %lld / %lld; back on the character select at match tick %lld / %lld (want %lld); %d ticks compared, %d differ\n",
           (long long)m0[0], (long long)m0[1], (long long)back[0], (long long)back[1], (long long)want, (int)cmp, (int)bad);
    check(m0[0] >= 0 && m0[0] == m0[1], "both peers played the match from the same tick");
    check(back[0] == want && back[1] == want, "both peers are on the character select from the press's tick");
    check(cmp > 500 && !bad, "every checksum agrees");
    for (s32 i = 0; i < 2; i++) netplay_destroy(s_m[i].np), free(s_m[i].box);
}

int main(void)
{
    char err[256];
    if (ssb64_rom_open(SM_IMAGE_SSB64(), err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 0;
    }
    if (manifest_load(&s_mf, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err) ||
        session_content_load(&s_c, &s_mf, 1u << MGAME_SSB64, err, sizeof err)) {
        printf("FAIL: %s\n", err);
        return 1;
    }
    session_content_part_load(&s_part, &s_mf, MGAME_SSB64);
    s_parts[MGAME_SSB64] = &s_part;
    asset_cache_init(&s_cache, true);

    // the reference: the peers' match with nobody pressing START (part A runs on its descriptor when it begins)
    run_net(REF, "the reference: nobody presses START");
    check(s_local_done, "the local runs ran");
    if (s_dec <= 0 || s_open <= s_dec) goto out;
    run_net(NET_GAME1, "P2's START on the match's last tick + 1");
    run_net(NET_RESULTS0, "P1's START on the results' first tick");
    run_net(NET_HELD, "a START held from a pause on the decision's tick, then a fresh press");
out:
    asset_cache_free(&s_cache);
    printf(s_fail ? "%d FAILED\n" : "ok\n", s_fail);
    return s_fail != 0;
}
