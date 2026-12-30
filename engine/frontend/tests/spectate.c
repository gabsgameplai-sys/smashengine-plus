// frontend_spectate — spectators and late joiners (FRONTEND §3.11), in process: real netplay drivers
// (netplay.c + spectate.c, NP_LOOP) over a router that stands where the relay stands (DATA to a stream,
// or to a spectator's address), with netplay's own artificial conditions (40 +- 30 ms, 5% loss) on a
// fake clock. Each machine a real FSession played by bot.h, on SSB64.
//
//   frontend_spectate [--rom smash_64.z64]
//
// Runs:
//   A. two players (3 lanes); a spectator joins in the match, catches up from a snapshot (stream 1's:
//      the lowest non-host), and steps the confirmed ticks: its checksum equals the players' at every
//      tick from the snapshot on. It asks for a seat in the match; it is seated at the next character
//      select (the same tick on every machine, its stream admitted FSESSION_SEAT_TICKS later), plays the
//      second match with the other two, and all three agree tick for tick.
//      Lab-mode parameter commits (sm_param.h, research/ui/lab_commit_wire.md) are made by both players, one before the
//      spectator joins and two after; the spectator gets them in the snapshot and the FEED, and its checks against the
//      feed's checksums (which cover the committed table) all pass.
//   B. three players; a spectator's snapshot source (stream 1) vanishes in the middle of the transfer: the
//      spectator asks the next one (stream 2), catches up, and agrees with the players; the two left retire
//      stream 1 as players do.
//   C. a full room (two players, two lanes): a spectator asking for a seat is told so, and keeps watching.
//   D. the room's day / night (RoomState.night): the host's content flag seeds it everywhere (the guest's own flag is not used); the host's
//      request reaches the guest at the same tick (checksums agree through the rollbacks of the lossy link); the guest's request is
//      refused; a spectator joining later reads the host's current value from the snapshot, then follows the next change from the feed.
//   E. the night pack (netplay.h "The night pack"): a night room on a night-only theme (two themes: DEFAULT and a night-only one);
//      a spectator without the pack joins in a match and asks for a seat: at the next tick outside the match the room is at day on
//      every machine (the host's night frame) and on the first day theme (its theme frame), the host's NIGHT is blocked naming the
//      spectator, then P3 once seated; it plays, then leaves: night and the night-only theme come back on the two left. Checksums
//      agree at every confirmed tick throughout.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bot.h"
#include "netplay.h"
#include "spectate.h"
#include "sm_param.h"
#include "ssb64_rom.h"
#include "sm_imagepath.h"

#define MACH 4           // machines: up to three players and a spectator
#define MAX_FRAMES 9000
#define SUMS (MAX_FRAMES + 256)
#define SPEC_ADDR NET_SPEC_BASE

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static SessionContent s_part;                     // this machine's SSB64 part (the content rounds)
static const SessionContent *s_parts[MGAME_COUNT];
static SessionContent s_contents[MACH];           // each machine's agreed content (netplay writes round 0's)
static int s_fail;

static void check(bool ok, const char *what)
{
    printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) s_fail++;
}

typedef struct Mail { s32 len; u8 buf[NET_MAX_PACKET]; } Mail;
typedef struct Mach {
    Netplay *np;
    Bot bot;
    s32 bot_stream;
    bool vanished, live;
    Mail *box;
    u32 nbox, capbox;
    u64 sums[SUMS];
    bool have[SUMS];
} Mach;

static Mach s_m[MACH];
static s32 s_nm;
static u64 s_now;
static const SessionThemeSet *s_cfg_themes;   // (run E: each new machine's UI themes, and whether it lacks the night pack)
static bool s_cfg_no_night;

// The router: a stream's DATA to the machine playing it, a spectator address's to the machine holding it
// (seated or not, as the relay keeps it), the log (-1) nowhere.
static void route(void *user, s32 dest, const u8 *buf, u32 len)
{
    (void)user;
    if (dest < 0 || len > NET_MAX_PACKET) return;
    for (s32 i = 0; i < s_nm; i++) {
        Mach *m = &s_m[i];
        if (!m->live || m->vanished || !m->np) continue;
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

static void mach_new(s32 i, s32 me, u8 streams, u8 lanes, u64 seed, bool seat)
{
    Mach *m = &s_m[i];
    memset(m, 0, sizeof *m);
    NetplayConfig c;
    memset(&c, 0, sizeof c);
    c.mode = NP_LOOP;
    c.loop_send = route;
    c.loop_me = me;
    c.loop_addr = SPEC_ADDR;
    c.loop_streams = streams;
    c.loop_seed = seed;
    c.slots = lanes;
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
    c.want_seat = seat;
    c.themes = s_cfg_themes;
    c.no_night_pack = s_cfg_no_night;
    char err[256];
    m->live = true;
    m->bot_stream = -2;
    m->np = netplay_create(&c, err, sizeof err);
    if (!m->np) {
        printf("  netplay_create: %s\n", err);
        s_fail++;
        m->live = false;
    }
}

static void mach_frame(Mach *m, bool wait_room)
{
    if (!m->live || m->vanished) return;
    Netplay *np = m->np;
    for (u32 k = 0; k < m->nbox; k++) netplay_deliver(np, m->box[k].buf, (u32)m->box[k].len);
    m->nbox = 0;
    FSession *fs = netplay_fsession(np);
    PadFrame pad;
    memset(&pad, 0, sizeof pad);
    if (fs && np->me >= 0) {
        if (m->bot_stream != np->me) { // (a spectator seated: its bot starts playing its lane)
            bot_init(&m->bot, np->me);
            m->bot.rounds = 0;
            m->bot.match_ticks = 700;
            m->bot.wait_room = wait_room;
            m->bot_stream = np->me;
        }
        pad = bot_pad(&m->bot, fs);
    }
    netplay_frame(np, &pad, true, s_now);
}

static bool agree(Mach *a, Mach *b, u64 from, u64 *compared, u64 *last)
{
    *compared = 0;
    *last = 0;
    for (u64 t = from; t < SUMS; t++) {
        if (!a->have[t] || !b->have[t]) continue;
        if (a->sums[t] != b->sums[t]) {
            printf("  checksums differ at tick %llu\n", (unsigned long long)t);
            return false;
        }
        (*compared)++;
        *last = t;
    }
    return *compared > 0;
}

static void run_free(void)
{
    for (s32 i = 0; i < s_nm; i++) {
        if (s_m[i].np) netplay_destroy(s_m[i].np);
        free(s_m[i].box);
        s_m[i].np = NULL;
    }
    s_nm = 0;
}

static void run_a(void)
{
    printf("A: two players, a spectator joins in the match, then takes a seat and plays the next one\n");
    s_now = 1000;
    s_nm = 3;
    mach_new(0, 0, 2, 3, 0x5eedA11ull, false);
    mach_new(1, 1, 2, 3, 0x5eedA11ull, false);
    s_m[2].live = false;
    bool spawned = false;
    u64 join_tick = 0, seat_c = 0, watch_from = 0;
    bool c1 = false, c2 = false, c3 = false;
    u32 spec_params_max = 0, host_params_max = 0;
    const u32 pair = sm_param_pair(SM_GAME_SSB64, SM_GAME_SSB64);
    for (u32 f = 0; f < MAX_FRAMES; f++) {
        s_now += f % 3 == 0 ? 17 : 16;
        for (s32 i = 0; i < 3; i++) mach_frame(&s_m[i], true);
        Netplay *h = s_m[0].np;
        FSession *hfs = netplay_fsession(h);
        // the commits: player 1 early (the spectator's snapshot carries it), then the host and player 1 once it is watching
        if (hfs && hfs->st.phase == SESSION_MATCH) {
            u64 since = h->s->tick - hfs->st.phase_tick;
            if (!c1 && since > 100) c1 = netplay_commit(s_m[1].np, SM_P_XG_HIT_KB_MUL, pair, 1.5F);
            if (spawned && !c2 && since > 320) c2 = netplay_commit(h, SM_P_XG_HIT_HITLAG_MUL, pair, 0.75F);
            if (spawned && c2 && !c3 && since > 340) c3 = netplay_commit(s_m[1].np, SM_P_XG_HIT_DAMAGE_MUL, pair, 2.0F);
            FSession *sf = s_m[2].live ? netplay_fsession(s_m[2].np) : NULL;
            if (sf && sf->st.phase == SESSION_MATCH && sf->sim.world.params.n > spec_params_max) spec_params_max = sf->sim.world.params.n;
            if (hfs->sim.world.params.n > host_params_max) host_params_max = hfs->sim.world.params.n;
        }
        // the spectator arrives some way into the first match, and asks for a seat at once
        if (!spawned && hfs && hfs->st.phase == SESSION_MATCH && h->s->tick > hfs->st.phase_tick + 240) {
            mach_new(2, -1, 0, 3, 0, true);
            spawned = true;
            join_tick = h->s->tick;
        }
        Netplay *sp = s_m[2].live ? s_m[2].np : NULL;
        if (sp && !watch_from && sp->phase == NP_PLAYING) watch_from = sp->last_confirmed_tick;
        if (sp && !seat_c && sp->w.seated_tick) seat_c = sp->w.seated_tick;
        // done: the second match played by three and back on the select screen, everything confirmed
        FSession *sfs = sp ? netplay_fsession(sp) : NULL;
        if (sfs && hfs && hfs->st.match_count >= 2 && hfs->st.phase == SESSION_CSS && sp->me >= 0 &&
            sp->last_confirmed_tick + 4 >= sp->s->tick && h->last_confirmed_tick >= sp->last_confirmed_tick)
            break;
        if (sp && (sp->phase == NP_FAILED || sp->phase == NP_CLOSED)) break;
    }
    Netplay *h = s_m[0].np, *p1 = s_m[1].np, *sp = s_m[2].live ? s_m[2].np : NULL;
    check(sp && sp->phase == NP_PLAYING, "the spectator caught up");
    if (!sp) return;
    FSession *hfs = netplay_fsession(h), *sfs = netplay_fsession(sp);
    printf("  joined at the host's tick %llu, watching from tick %llu; checksums checked against the feed %llu, mismatches %llu\n",
           (unsigned long long)join_tick, (unsigned long long)watch_from, (unsigned long long)sp->w.checked,
           (unsigned long long)sp->w.mismatches);
    u64 n01, n02, n12, l01, l02, l12;
    check(agree(&s_m[0], &s_m[1], 1, &n01, &l01), "the players agree at every confirmed tick");
    bool a02 = agree(&s_m[0], &s_m[2], watch_from, &n02, &l02);
    check(a02 && n02 + 20 >= l02 - watch_from, "the spectator (then player) agrees with the host at every tick from its snapshot on");
    check(agree(&s_m[1], &s_m[2], watch_from, &n12, &l12), "and with the other player");
    check(sp->w.checked > 100 && sp->w.mismatches == 0, "its own checks against the feed's checksums all pass");
    check(c1 && c2 && c3 && host_params_max == 3, "the three commits were made and all applied on the host");
    check(spec_params_max == 3, "the spectator's match held all three (one from the snapshot, two from the FEED)");
    for (s32 i = 0; i < 3; i++) {
        const NetState *n = s_m[i].np->s ? &s_m[i].np->s->net : NULL;
        if (n && n->desynced)
            printf("  machine %d: desync at tick %llu (ours %016llx, stream %d's %016llx)\n", (int)i, (unsigned long long)n->desync_tick,
                   (unsigned long long)n->desync_local, (int)n->desync_stream, (unsigned long long)n->desync_remote);
    }
    check(!h->st.desynced && !p1->st.desynced && !sp->st.desynced, "no desync latched anywhere");
    printf("  compared: players %llu ticks (to %llu); host/spectator %llu (to %llu); player 1/spectator %llu\n",
           (unsigned long long)n01, (unsigned long long)l01, (unsigned long long)n02, (unsigned long long)l02, (unsigned long long)n12);
    check(watch_from > join_tick - 60 && sp->w.source == 1, "the snapshot was recent and came from stream 1 (the lowest non-host)");
    check(sp->me == 2 && seat_c > 0, "the spectator was seated in lane 2");
    // every machine admitted lane 2 at the same tick, C + FSESSION_SEAT_TICKS
    bool occ = h->s->net.occupied[2] && p1->s->net.occupied[2] && sp->s->net.occupied[2];
    check(occ, "lane 2's stream is occupied on every machine");
    check(h->admitted_at[2] == seat_c + FSESSION_SEAT_TICKS && p1->admitted_at[2] == h->admitted_at[2] && sp->admitted_at[2] == h->admitted_at[2],
          "every machine admitted it at the same tick, C + FSESSION_SEAT_TICKS");
    check(sp->w.seated_phase == SESSION_CSS && hfs->st.match_count >= 2, "seated on the character select after the first match; the second match played");
    printf("  seated at tick %llu (its stream from tick %llu); matches %u; the second match's players: %d%d%d\n", (unsigned long long)seat_c,
           (unsigned long long)(seat_c + FSESSION_SEAT_TICKS), hfs->st.match_count, hfs->st.desc.slot[0].active, hfs->st.desc.slot[1].active,
           hfs->st.desc.slot[2].active);
    check(hfs->st.desc.slot[2].active && sfs->st.desc.slot[2].active, "the new player played the second match");
    check(h->s->net.have_thru[2] > seat_c + FSESSION_SEAT_TICKS + 300, "its input reached the host (hundreds of ticks of it)");
    run_free();
}

static void run_b(void)
{
    printf("B: three players; the spectator's snapshot source vanishes mid-transfer\n");
    s_now = 1000;
    s_nm = 4;
    for (s32 i = 0; i < 3; i++) mach_new(i, i, 3, 3, 0xB0B0ull, false);
    s_m[3].live = false;
    bool spawned = false, killed = false;
    u64 kill_tick = 0, watch_from = 0;
    for (u32 f = 0; f < MAX_FRAMES; f++) {
        s_now += f % 3 == 0 ? 17 : 16;
        for (s32 i = 0; i < 4; i++) mach_frame(&s_m[i], false);
        Netplay *h = s_m[0].np;
        FSession *hfs = netplay_fsession(h);
        if (!spawned && hfs && hfs->st.phase == SESSION_MATCH && h->s->tick > hfs->st.phase_tick + 120) {
            mach_new(3, -1, 0, 3, 0, false);
            spawned = true;
        }
        // stream 1 vanishes once its snapshot transfer to the spectator is under way
        Netplay *p1 = s_m[1].np;
        const NpSpecOut *o = &p1->spec[0];
        if (!killed && o->tx && o->what == NP_XFER_SNAP && o->tx->tx[SPEC_ADDR].st_chunks_sent >= 3) {
            s_m[1].vanished = true;
            killed = true;
            kill_tick = p1->s->tick;
            printf("  stream 1 vanishes at its tick %llu, %llu chunks of the snapshot sent\n", (unsigned long long)kill_tick,
                   (unsigned long long)o->tx->tx[SPEC_ADDR].st_chunks_sent);
        }
        Netplay *sp = s_m[3].live ? s_m[3].np : NULL;
        if (sp && !watch_from && sp->phase == NP_PLAYING) watch_from = sp->last_confirmed_tick;
        if (sp && watch_from && sp->last_confirmed_tick > watch_from + 900) break;
        if (sp && (sp->phase == NP_FAILED || sp->phase == NP_CLOSED)) break;
    }
    Netplay *h = s_m[0].np, *p2 = s_m[2].np, *sp = s_m[3].live ? s_m[3].np : NULL;
    check(killed, "the source vanished during the transfer");
    check(sp && sp->phase == NP_PLAYING, "the spectator caught up anyway");
    if (!sp) return;
    printf("  watching from tick %llu, snapshot from stream %d; feed checks %llu, mismatches %llu\n", (unsigned long long)watch_from,
           (int)sp->w.source, (unsigned long long)sp->w.checked, (unsigned long long)sp->w.mismatches);
    check(sp->w.source == 2 && sp->w.peer[1].bad, "it asked the next source (stream 2)");
    u64 n, l, n2, l2;
    check(agree(&s_m[0], &s_m[3], watch_from, &n, &l) && n + 20 >= l - watch_from, "the spectator agrees with the host at every tick after");
    check(agree(&s_m[2], &s_m[3], watch_from, &n2, &l2), "and with stream 2");
    check(sp->w.mismatches == 0 && !sp->st.desynced, "no mismatch against the feed");
    check(h->gone_tick[1] && h->gone_tick[1] == p2->gone_tick[1], "the players retired stream 1 at the same tick");
    printf("  compared %llu ticks (to %llu); stream 1 retired at %llu\n", (unsigned long long)n, (unsigned long long)l,
           (unsigned long long)h->gone_tick[1]);
    run_free();
}

static void run_c(void)
{
    printf("C: a full room: the seat is refused, the spectator keeps watching\n");
    s_now = 1000;
    s_nm = 3;
    mach_new(0, 0, 2, 2, 0xC0C0ull, false);
    mach_new(1, 1, 2, 2, 0xC0C0ull, false);
    s_m[2].live = false;
    u64 watch_from = 0;
    for (u32 f = 0; f < MAX_FRAMES; f++) {
        s_now += f % 3 == 0 ? 17 : 16;
        for (s32 i = 0; i < 3; i++) mach_frame(&s_m[i], false);
        FSession *hfs = netplay_fsession(s_m[0].np);
        if (!s_m[2].live && hfs && hfs->st.phase == SESSION_MATCH) mach_new(2, -1, 0, 2, 0, true);
        Netplay *sp = s_m[2].live ? s_m[2].np : NULL;
        if (sp && !watch_from && sp->phase == NP_PLAYING) watch_from = sp->last_confirmed_tick;
        if (sp && watch_from && sp->last_confirmed_tick > watch_from + 300) break;
    }
    Netplay *sp = s_m[2].live ? s_m[2].np : NULL;
    check(sp && sp->phase == NP_PLAYING && sp->watching, "the spectator watches");
    check(sp && sp->w.seat_full && sp->w.seat_lane < 0, "its seat was refused: the room is full");
    u64 n = 0, l = 0;
    check(sp && agree(&s_m[0], &s_m[2], watch_from, &n, &l), "and it still agrees with the players");
    run_free();
}

static bool night_of(const Mach *m)
{
    const FSession *fs = m->live && m->np ? netplay_fsession(m->np) : NULL;
    return fs && session_night(&fs->st);
}

static void run_d(void)
{
    printf("D: day / night: seeded by the host, changed only by the host, a late spectator reads it\n");
    s_now = 1000;
    s_nm = 3;
    const u32 flags0 = s_content.flags;
    s_content.flags = flags0 | SESSION_CONTENT_NIGHT;   // (the host's content starts at night ...)
    mach_new(0, 0, 2, 3, 0xD0D0ull, false);
    s_content.flags = flags0;                           // (... the guest's own does not: the host's flags are the room's)
    mach_new(1, 1, 2, 3, 0xD0D0ull, false);
    s_m[2].live = false;
    u32 stage = 0;   // 0 start, 1 asked for day, 2 spectator watching, 3 asked for night again
    u64 watch_from = 0, night_tick = 0;
    bool seeded = false, guest_refused = false, guest_never_night = true, guest_day = false, spec_day = false, spec_night = false;
    for (u32 f = 0; f < MAX_FRAMES && !spec_night; f++) {
        s_now += f % 3 == 0 ? 17 : 16;
        for (s32 i = 0; i < 3; i++) mach_frame(&s_m[i], false);
        Netplay *h = s_m[0].np, *g = s_m[1].np;
        FSession *hfs = netplay_fsession(h), *gfs = netplay_fsession(g);
        if (!hfs || !gfs) continue;
        if (!seeded && h->s->tick > 5) seeded = night_of(&s_m[0]) && night_of(&s_m[1]);
        if (stage == 0 && h->s->tick > 30 && hfs->st.phase != SESSION_MATCH) {
            guest_refused = !netplay_request_night(g, true);   // the guest asks for night (it already is): and for day below
            guest_refused &= !netplay_request_night(g, false);
            stage = netplay_request_night(h, false) ? 1 : 0;   // the host asks for day
        }
        if (stage == 1 && !night_of(&s_m[0]) && !night_of(&s_m[1]) && s_m[0].np->last_confirmed_tick > 0 && !s_m[2].live) {
            mach_new(2, -1, 0, 3, 0, false);   // a spectator joins (the host's value is day now, its own content's seed night)
            stage = 2;
        }
        if (stage >= 1 && stage < 3 && !night_of(&s_m[1])) guest_day = true;
        if (guest_day && stage < 3 && night_of(&s_m[1])) guest_never_night = false;   // (once the host's day reached it: no flipping back)
        Netplay *sp = s_m[2].live ? s_m[2].np : NULL;
        FSession *sfs = sp ? netplay_fsession(sp) : NULL;
        if (sp && sfs && !watch_from && sp->phase == NP_PLAYING) {
            watch_from = sp->last_confirmed_tick;
            spec_day = !night_of(&s_m[2]);   // its first view is the snapshot's
        }
        if (stage == 2 && spec_day && sp && sp->phase == NP_PLAYING && sp->last_confirmed_tick > watch_from + 60 && hfs->st.phase != SESSION_MATCH)
            stage = netplay_request_night(h, true) ? 3 : 2;   // night again, with the spectator watching
        // (the host's tick once its own view shows night: the change is stamped at or before it. The spectator steps confirmed ticks only,
        // so night on it at a confirmed tick past that one came from the feed; how far it trails the host is the link's timing, not checked)
        if (stage == 3 && !night_tick && night_of(&s_m[0])) night_tick = h->s->tick;
        if (night_tick && night_of(&s_m[0]) && night_of(&s_m[1]) && night_of(&s_m[2]) && sp->last_confirmed_tick >= night_tick) spec_night = true;
    }
    check(seeded, "the host's content flag seeded night on both machines (the guest's own flag unused)");
    check(guest_refused, "the guest's request is refused");
    check(guest_day && guest_never_night, "the host's day request reached the guest and it never flipped back (no night from the guest's own request)");
    check(spec_day, "a spectator joining after the change read day from the snapshot (its table's seed is night)");
    check(spec_night, "and followed the host's next request (night) from the feed");
    Netplay *h = s_m[0].np;
    u64 n01 = 0, l01 = 0, n02 = 0, l02 = 0;
    check(agree(&s_m[0], &s_m[1], 1, &n01, &l01), "host and guest agree at every confirmed tick through both changes");
    check(agree(&s_m[0], &s_m[2], watch_from, &n02, &l02), "and the spectator agrees with the host from its snapshot on");
    printf("  compared %llu / %llu ticks, rollbacks host %llu guest %llu\n", (unsigned long long)n01, (unsigned long long)n02,
           (unsigned long long)h->s->net.st_rollbacks, (unsigned long long)s_m[1].np->s->net.st_rollbacks);
    run_free();
}

static s32 theme_of(const Mach *m)
{
    const FSession *fs = m->live && m->np ? netplay_fsession(m->np) : NULL;
    return fs ? (s32)fs->st.party.theme : -1;
}

static void run_e(void)
{
    printf("E: the night pack: a spectator without it joins a night room, is seated, plays, leaves\n");
    static SessionThemeSet set;
    memset(&set, 0, sizeof set);
    set.n = 2;
    for (s32 i = 0; i < 2; i++) {
        SessionTheme *t = &set.t[i];
        t->id = 0x7E57A000ull + (u64)i;
        snprintf(t->label, sizeof t->label, "%s", i ? "NIGHTY" : "DEFAULT");
        t->menu = t->menu_alt = -1;
        t->night_only = (u8)i;
    }
    set.first = set.t[1].id;   // (the host's first theme: the night-only one)
    s_now = 1000;
    s_nm = 3;
    const u32 flags0 = s_content.flags;
    s_content.flags = flags0 | SESSION_CONTENT_NIGHT;
    s_cfg_themes = &set;
    mach_new(0, 0, 2, 3, 0xE0E0ull, false);
    mach_new(1, 1, 2, 3, 0xE0E0ull, false);
    s_content.flags = flags0;
    s_m[2].live = false;
    bool pre = false, spawned = false, blocked_spec = false, blocked_p3 = false, day_all = false, left = false, back_all = false;
    bool day_seen = false;
    u32 day_phase = 0;
    u64 watch_from = 0, leave_frame = 0;
    u32 f = 0;
    char who[64];
    for (; f < MAX_FRAMES && !back_all; f++) {
        s_now += f % 3 == 0 ? 17 : 16;
        for (s32 i = 0; i < 3; i++) mach_frame(&s_m[i], false);
        Netplay *h = s_m[0].np;
        FSession *hfs = netplay_fsession(h);
        if (!hfs) continue;
        if (!pre && h->s->tick > 30) pre = night_of(&s_m[0]) && night_of(&s_m[1]) && theme_of(&s_m[0]) == 1 && theme_of(&s_m[1]) == 1;
        if (pre && !spawned && hfs->st.phase == SESSION_MATCH && h->s->tick > hfs->st.phase_tick + 120) {
            s_cfg_no_night = true;   // (this one lacks the pack)
            mach_new(2, -1, 0, 3, 0, true);
            s_cfg_no_night = false;
            spawned = true;
        }
        Netplay *sp = s_m[2].live ? s_m[2].np : NULL;
        if (sp && !watch_from && sp->phase == NP_PLAYING) watch_from = sp->last_confirmed_tick;
        if (netplay_night_blocked(h, who, sizeof who)) {
            if (strstr(who, "SPECTATOR")) blocked_spec = true;
            if (strstr(who, "P3")) blocked_p3 = true;
        }
        if (spawned && !day_seen && !night_of(&s_m[0])) day_seen = true, day_phase = hfs->st.phase;   // (the host's view when day came)
        if (spawned && !day_all && watch_from && !night_of(&s_m[0]) && !night_of(&s_m[1]) && !night_of(&s_m[2]) &&
            theme_of(&s_m[0]) == 0 && theme_of(&s_m[1]) == 0 && theme_of(&s_m[2]) == 0)
            day_all = true;
        // seated and through a match of its own, back on the select screen: it leaves
        if (day_all && sp && !left && sp->me == 2 && hfs->st.match_count >= 3 && hfs->st.phase == SESSION_CSS) {
            netplay_leave(sp);
            left = true;
            leave_frame = f;
        }
        if (left && !s_m[2].vanished && f > leave_frame + 20) s_m[2].vanished = true;   // (said BYE: silent from here)
        if (left && night_of(&s_m[0]) && night_of(&s_m[1]) && theme_of(&s_m[0]) == 1 && theme_of(&s_m[1]) == 1 &&
            s_m[1].np->last_confirmed_tick + 4 >= s_m[1].np->s->tick)
            back_all = true;
    }
    s_cfg_themes = NULL;
    Netplay *h = s_m[0].np;
    check(pre, "the room starts at night on its night-only theme on both players");
    check(spawned && watch_from, "the spectator without the pack joined in a match and caught up");
    check(blocked_spec, "the host's NIGHT is blocked naming a spectator while it watches");
    check(day_all, "the room went to day and to the first day theme (DEFAULT) on every machine");
    check(day_seen && day_phase != SESSION_MATCH, "not in the middle of the match: at the next tick outside it");
    check(blocked_p3, "once seated the block names it as P3");
    check(left, "it played a match and left");
    check(back_all && !netplay_night_blocked(h, NULL, 0), "night and the night-only theme came back on the two left");
    u64 n01 = 0, l01 = 0, n02 = 0, l02 = 0;
    check(agree(&s_m[0], &s_m[1], 1, &n01, &l01), "host and guest agree at every confirmed tick through both changes");
    check(watch_from && agree(&s_m[0], &s_m[2], watch_from, &n02, &l02), "the spectator (then player) agrees with the host from its snapshot on");
    printf("  %u frames; compared %llu / %llu ticks; matches %u\n", f, (unsigned long long)n01, (unsigned long long)n02,
           netplay_fsession(h) ? netplay_fsession(h)->st.match_count : 0u);
    run_free();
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
    session_content_part_load(&s_part, &s_manifest, MGAME_SSB64);
    s_parts[MGAME_SSB64] = &s_part;
    printf("snapshot: %zu bytes (fsession_state_size)\n", fsession_state_size());
    run_a();
    run_b();
    run_c();
    run_d();
    run_e();
    asset_cache_free(&s_cache);
    printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
    return s_fail != 0;
}
