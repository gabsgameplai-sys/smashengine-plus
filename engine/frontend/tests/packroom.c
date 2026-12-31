// frontend_packroom — a room's param pack (packlib.h; research/ui/modes_and_transitions.md "Param packs"), in process: two
// real netplay drivers (netplay.c, NP_LOOP) over a router with netplay's artificial conditions (40 +- 30 ms, 5% loss) on a
// fake clock, each a real FSession played by bot.h on SSB64, each with its own PackStore (its own folders).
//
//   frontend_packroom [--rom smash_64.z64]
//
// Runs:
//   A. the host holds a pack the other player lacks. The content round carries the host's choice, the host sends the pack,
//      the player verifies it against the hash the host named and keeps it, and the room plays: both bind the pack in the
//      match (the descriptor names its hash, and the pack each Sim bound hashes to it), and every confirmed checksum agrees.
//      (The scripted players of an SSB64-only room never hit each other, so this does not show the pack changing play; that is
//      the engine's, core_pack's and melee_attr_tune's job, and a room of mixed fighters' once the lab panel can set a pack.)
//   B. both already hold the pack (the identical file): nothing needs sending, the room plays the same.
//   C. the host names a pack it does not hold: the room plays without one, everywhere.
//   E. a spectator that lacks the pack joins in the middle of a match: it is told which pack the room plays (the content blob),
//      asks a seated player for it by hash, keeps it after checking, and steps the match with it: its checks against the
//      feed's checksums all pass.
//   F. the host changes the pack between two matches of one room (a system-frame choice every session latches); the player
//      receives it from the host and both bind it in the second match.
//   D. the host's pack file is not what its hash says (damaged on its disk after it was listed): the round ends instead of
//      starting a match whose peers would disagree.
//   P. the games' picked tracks (FRONTEND §3.12 "Picked tracks by day"): the host's 128 track picks (long ids: ~6 KB, more than the
//      4 chunks the content round had before) reach the player; both agreed contents hold the same list (each in SSB64's), and a
//      match on the room's stage draws the same music at both by day (party_music_pick: the game's or one of the first 64 picks).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "bot.h"
#include "netplay.h"
#include "gamedata.h"
#include "packlib.h"
#include "picks.h"
#include "sm_cache.h"
#include "ssb64_rom.h"
#include "sm_imagepath.h"

#define MACH 3           // two players and, in run E, a spectator
#define MAX_FRAMES 9000
#define SUMS (MAX_FRAMES + 256)

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static SessionContent s_part;
static const SessionContent *s_parts[MGAME_COUNT];
static SessionContent s_contents[MACH];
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
    Mail *box;
    u32 nbox, capbox;
    u64 sums[SUMS];
    bool have[SUMS];
    PackStore *store;
    bool bound;       // the pack was bound in a match
    u64 bound_hash;   // the descriptor's
    u64 pack_hash;    // the hash of the pack the Sim actually bound
    u64 seen[4];      // the distinct packs bound in a match, in order
    u32 nseen;
} Mach;

static Mach s_m[MACH];
static u64 s_now;

static void route(void *user, s32 dest, const u8 *buf, u32 len)
{
    (void)user;
    if (dest < 0 || len > NET_MAX_PACKET) return;
    for (s32 i = 0; i < MACH; i++) {
        Mach *m = &s_m[i];
        if (!m->np) continue;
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

static char s_root[200];

static void put_file(const char *dir, const char *name, const char *text)
{
    sm_cache_mkdirs(dir);
    char p[400];
    snprintf(p, sizeof p, "%s/%s", dir, name);
    FILE *f = fopen(p, "wb");
    fputs(text, f);
    fclose(f);
}

static const char *kPackText =
    "version = 1\n"
    "name = \"Room test pack\"\n"
    "game = \"ssb64\"\n"
    "[values]\n"
    "\"ssb64.hitlag.add\" = 12.0\n"
    "\"ssb64.hitstun.div\" = 0.9\n";

static void mach_new_as(s32 i, s32 me, u8 streams, u64 pack_hash, u64 seed)
{
    Mach *m = &s_m[i];
    memset(m, 0, sizeof *m);
    char user[300], cache[300];
    snprintf(user, sizeof user, "%s/m%d/user", s_root, (int)i);
    snprintf(cache, sizeof cache, "%s/m%d/cache", s_root, (int)i);
    NetplayConfig c;
    memset(&c, 0, sizeof c);
    c.mode = NP_LOOP;
    c.loop_send = route;
    c.loop_me = me;
    c.loop_addr = NET_SPEC_BASE;
    c.loop_streams = streams;
    c.loop_seed = seed;
    c.slots = 2;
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
    m->store = packstore_new(user, NULL, cache);
    c.packs = m->store;
    c.pack_hash = me == 0 ? pack_hash : 0;   // only the host's choice counts
    char err[256];
    m->bot_stream = -2;
    m->np = netplay_create(&c, err, sizeof err);
    if (!m->np) {
        printf("  netplay_create: %s\n", err);
        s_fail++;
    }
}

static void mach_new(s32 i, u64 pack_hash, u64 seed) { mach_new_as(i, i, 2, pack_hash, seed); }

static void mach_frame(Mach *m)
{
    Netplay *np = m->np;
    if (!np) return;
    for (u32 k = 0; k < m->nbox; k++) netplay_deliver(np, m->box[k].buf, (u32)m->box[k].len);
    m->nbox = 0;
    FSession *fs = netplay_fsession(np);
    PadFrame pad;
    memset(&pad, 0, sizeof pad);
    if (fs && np->me >= 0) {
        if (m->bot_stream != np->me) {
            bot_init(&m->bot, np->me);
            m->bot.rounds = 0;
            m->bot.match_ticks = 2400;
            m->bot_stream = np->me;
        }
        pad = bot_pad(&m->bot, fs);
        if (fs->st.phase == SESSION_MATCH && fs->sim.pack) m->bound = true, m->bound_hash = fs->st.desc.pack, m->pack_hash = sm_pack_hash(fs->sim.pack);
        if (fs->st.phase == SESSION_MATCH && fs->sim.pack && (!m->nseen || m->seen[m->nseen - 1] != m->pack_hash) && m->nseen < 4) m->seen[m->nseen++] = m->pack_hash;
    }
    netplay_frame(np, &pad, true, s_now);
}

static void run_free(void)
{
    for (s32 i = 0; i < MACH; i++) {
        if (s_m[i].np) netplay_destroy(s_m[i].np);
        packstore_free(s_m[i].store);
        free(s_m[i].box);
        memset(&s_m[i], 0, sizeof s_m[i]);
    }
    char cmd[300];
    snprintf(cmd, sizeof cmd, "rm -rf %s", s_root);
    if (system(cmd)) {}
}

typedef struct Outcome {
    bool played, failed;
    u64 compared;
    char note[200];
} Outcome;

static Outcome play(u64 pack_hash)
{
    Outcome o;
    memset(&o, 0, sizeof o);
    s_now = 1000;
    mach_new(0, pack_hash, 0x5eedB01ull);
    mach_new(1, pack_hash, 0x5eedB01ull);
    for (u32 f = 0; f < MAX_FRAMES; f++) {
        s_now += f % 3 == 0 ? 17 : 16;
        for (s32 i = 0; i < MACH; i++) mach_frame(&s_m[i]);
        Netplay *h = s_m[0].np, *p = s_m[1].np;
        if (h->phase == NP_FAILED || p->phase == NP_FAILED || h->phase == NP_CLOSED || p->phase == NP_CLOSED) {
            o.failed = true;
            snprintf(o.note, sizeof o.note, "%s | %s", h->status, p->status);
            break;
        }
        FSession *hfs = netplay_fsession(h), *pfs = netplay_fsession(p);
        if (hfs && pfs && hfs->st.match_count >= 1 && hfs->st.phase == SESSION_CSS && pfs->st.phase == SESSION_CSS &&
            h->last_confirmed_tick + 4 >= h->s->tick) {
            o.played = true;
            break;
        }
    }
    for (u64 t = 1; t < SUMS; t++)
        if (s_m[0].have[t] && s_m[1].have[t]) {
            if (s_m[0].sums[t] != s_m[1].sums[t]) {
                printf("  checksums differ at tick %llu\n", (unsigned long long)t);
                o.compared = 0;
                return o;
            }
            o.compared++;
        }
    return o;
}

static void run_a(void)
{
    printf("A: the host holds a pack the other player lacks\n");
    snprintf(s_root, sizeof s_root, "/tmp/sm_packroom_%d", (int)getpid());
    char host_user[300];
    snprintf(host_user, sizeof host_user, "%s/m0/user", s_root);
    put_file(host_user, "room-test.toml", kPackText);
    SmPack p;
    char err[200];
    sm_pack_parse(&p, kPackText, strlen(kPackText), err, sizeof err);
    u64 H = sm_pack_hash(&p);
    sm_pack_free(&p);
    Outcome o = play(H);
    check(o.played, "the room played a match");
    check(s_m[1].store && packstore_has(s_m[1].store, H), "the player received the pack and keeps it");
    const PackEntry *e = s_m[1].store ? packlib_find_hash(packstore_lib(s_m[1].store), H) : NULL;
    check(e && e->cached, "...in its cache folder, listed as received");
    check(s_m[0].bound && s_m[1].bound && s_m[0].bound_hash == H && s_m[1].bound_hash == H, "both bound the pack in the match, and the descriptor names its hash");
    check(s_m[0].pack_hash == H && s_m[1].pack_hash == H, "the pack each Sim bound hashes to the named one (the player's is the one it received)");
    check(o.compared > 300, "every confirmed checksum agrees, over hundreds of ticks");
    check(!s_m[0].np->st.desynced && !s_m[1].np->st.desynced, "no desync latched");
    printf("  compared %llu ticks\n", (unsigned long long)o.compared);
    run_free();
}

static void run_b(void)
{
    printf("B: both already hold the pack\n");
    snprintf(s_root, sizeof s_root, "/tmp/sm_packroom_%d", (int)getpid());
    for (int i = 0; i < 2; i++) {
        char d[300];
        snprintf(d, sizeof d, "%s/m%d/user", s_root, i);
        put_file(d, "room-test.toml", kPackText);
    }
    SmPack p;
    char err[200];
    sm_pack_parse(&p, kPackText, strlen(kPackText), err, sizeof err);
    u64 H = sm_pack_hash(&p);
    sm_pack_free(&p);
    Outcome o = play(H);
    check(o.played && o.compared > 300, "the room played, checksums agree");
    check(s_m[0].bound && s_m[1].bound, "both bound it");
    run_free();
}

static void run_c(void)
{
    printf("C: the host names a pack it does not hold\n");
    snprintf(s_root, sizeof s_root, "/tmp/sm_packroom_%d", (int)getpid());
    Outcome o = play(0x1234567890abcdefull);
    check(o.played && o.compared > 300, "the room played without one, checksums agree");
    check(!s_m[0].bound && !s_m[1].bound, "no pack was bound anywhere");
    run_free();
}

static void run_e(void)
{
    printf("E: a spectator that lacks the pack joins mid-match\n");
    snprintf(s_root, sizeof s_root, "/tmp/sm_packroom_%d", (int)getpid());
    char host_user[300], p1_user[300];
    snprintf(host_user, sizeof host_user, "%s/m0/user", s_root);
    snprintf(p1_user, sizeof p1_user, "%s/m1/user", s_root);
    put_file(host_user, "room-test.toml", kPackText);
    put_file(p1_user, "room-test.toml", kPackText);   // (the player holds it: the spectator will ask a seated peer)
    SmPack p;
    char err[200];
    sm_pack_parse(&p, kPackText, strlen(kPackText), err, sizeof err);
    u64 H = sm_pack_hash(&p);
    sm_pack_free(&p);
    s_now = 1000;
    mach_new(0, H, 0x5eedB01ull);
    mach_new(1, H, 0x5eedB01ull);
    bool spawned = false, done = false;
    u64 watch_from = 0, spec_bound_ticks = 0, spec_pack_hash = 0;
    for (u32 f = 0; f < MAX_FRAMES && !done; f++) {
        s_now += f % 3 == 0 ? 17 : 16;
        for (s32 i = 0; i < MACH; i++) mach_frame(&s_m[i]);
        Netplay *h = s_m[0].np;
        FSession *hfs = netplay_fsession(h);
        if (!spawned && hfs && hfs->st.phase == SESSION_MATCH && h->s->tick > hfs->st.phase_tick + 240) {
            mach_new_as(2, -1, 0, 0, 0);
            spawned = true;
        }
        Netplay *sp = s_m[2].np;
        if (sp && !watch_from && sp->phase == NP_PLAYING) watch_from = sp->last_confirmed_tick;
        FSession *sfs = sp ? netplay_fsession(sp) : NULL;
        if (sfs && sfs->st.phase == SESSION_MATCH && sfs->sim.pack) spec_bound_ticks++, spec_pack_hash = sm_pack_hash(sfs->sim.pack);
        if (sp && (sp->phase == NP_FAILED || sp->phase == NP_CLOSED)) break;
        if (sfs && hfs && hfs->st.match_count >= 1 && hfs->st.phase == SESSION_CSS && sfs->st.phase == SESSION_CSS && sp->last_confirmed_tick + 4 >= sfs->st.tick) done = true;
    }
    Netplay *sp = s_m[2].np;
    check(sp && sp->phase == NP_PLAYING, "the spectator caught up");
    if (sp) {
        printf("  status: \"%s\"\n", sp->status);
        check(s_m[2].store && packstore_has(s_m[2].store, H), "it asked for the pack, received it, and keeps it");
        check(spec_bound_ticks > 100 && spec_pack_hash == H, "it stepped the match with the pack bound, and the one it bound is the named pack");
        check(sp->w.checked > 100 && sp->w.mismatches == 0, "its checks against the feed's checksums all pass");
        u64 n = 0;
        for (u64 t = watch_from; t < SUMS; t++)
            if (s_m[0].have[t] && s_m[2].have[t]) {
                if (s_m[0].sums[t] != s_m[2].sums[t]) {
                    printf("  checksums differ at tick %llu\n", (unsigned long long)t);
                    n = 0;
                    break;
                }
                n++;
            }
        check(n > 100, "and its checksums equal the host's at every tick it stepped");
        check(!sp->st.desynced, "no desync latched");
    }
    run_free();
}

static const char *kPackTextB =
    "version = 1\n"
    "name = \"Room test pack B\"\n"
    "game = \"ssb64\"\n"
    "[values]\n"
    "\"ssb64.hitlag.add\" = 5.0\n";

static u64 hash_of(const char *text)
{
    SmPack p;
    char err[200];
    sm_pack_parse(&p, text, strlen(text), err, sizeof err);
    u64 h = sm_pack_hash(&p);
    sm_pack_free(&p);
    return h;
}

// F: the host changes the pack between two matches of one room.
static void run_f(void)
{
    printf("F: the host changes the room's pack at the character select between matches\n");
    snprintf(s_root, sizeof s_root, "/tmp/sm_packroom_%d", (int)getpid());
    char host_user[300];
    snprintf(host_user, sizeof host_user, "%s/m0/user", s_root);
    put_file(host_user, "a.toml", kPackText);
    put_file(host_user, "b.toml", kPackTextB);
    const u64 A = hash_of(kPackText), B = hash_of(kPackTextB);
    s_now = 1000;
    mach_new(0, A, 0x5eedB01ull);
    mach_new(1, A, 0x5eedB01ull);
    bool asked = false, ok_set = false, failed = false, done = false;
    u64 compared = 0;
    for (u32 f = 0; f < MAX_FRAMES && !failed && !done; f++) {
        s_now += f % 3 == 0 ? 17 : 16;
        for (s32 i = 0; i < 2; i++) mach_frame(&s_m[i]);
        Netplay *h = s_m[0].np, *p = s_m[1].np;
        failed = h->phase == NP_FAILED || p->phase == NP_FAILED;
        FSession *hfs = netplay_fsession(h), *pfs = netplay_fsession(p);
        if (!hfs || !pfs) continue;
        if (!asked && hfs->st.match_count >= 1 && hfs->st.phase == SESSION_CSS) {
            ok_set = netplay_set_pack(h, B);
            asked = ok_set;
        }
        if (asked && hfs->st.match_count >= 2 && hfs->st.phase == SESSION_CSS && pfs->st.phase == SESSION_CSS && h->last_confirmed_tick + 4 >= h->s->tick) done = true;
    }
    for (u64 t = 1; t < SUMS; t++)
        if (s_m[0].have[t] && s_m[1].have[t]) {
            if (s_m[0].sums[t] != s_m[1].sums[t]) {
                printf("  checksums differ at tick %llu\n", (unsigned long long)t);
                compared = 0;
                break;
            }
            compared++;
        }
    check(asked && ok_set, "the host changed the pack back at the character select after the first match");
    check(!failed && done, "the room played a second match");
    printf("  statuses: \"%s\" | \"%s\"\n", s_m[0].np->status, s_m[1].np->status);
    check(s_m[1].store && packstore_has(s_m[1].store, B), "the player received the new pack and keeps it");
    check(s_m[0].nseen == 2 && s_m[0].seen[0] == A && s_m[0].seen[1] == B, "the host bound the first pack, then the new one");
    check(s_m[1].nseen == 2 && s_m[1].seen[0] == A && s_m[1].seen[1] == B, "the player bound the first pack, then the new one");
    check(compared > 600, "every confirmed checksum agrees across both matches");
    check(!s_m[0].np->st.desynced && !s_m[1].np->st.desynced, "no desync latched");
    printf("  compared %llu ticks\n", (unsigned long long)compared);
    run_free();
}

static void run_d(void)
{
    printf("D: the host's file changes after the round began (what it sends is not what it named)\n");
    snprintf(s_root, sizeof s_root, "/tmp/sm_packroom_%d", (int)getpid());
    char host_user[300];
    snprintf(host_user, sizeof host_user, "%s/m0/user", s_root);
    put_file(host_user, "room-test.toml", kPackText);
    SmPack p;
    char err[200];
    sm_pack_parse(&p, kPackText, strlen(kPackText), err, sizeof err);
    u64 H = sm_pack_hash(&p);
    sm_pack_free(&p);
    s_now = 1000;
    mach_new(0, H, 0x5eedB01ull);
    mach_new(1, H, 0x5eedB01ull);
    bool changed = false, failed = false, started = false;
    for (u32 f = 0; f < 3000 && !failed && !started; f++) {
        s_now += f % 3 == 0 ? 17 : 16;
        for (s32 i = 0; i < MACH; i++) mach_frame(&s_m[i]);
        if (!changed && s_m[0].np->cpack == H && s_m[0].np->cstage < 4) {   // the round named it; the transfer has not begun
            put_file(host_user, "room-test.toml", "version = 1\nname = \"Room test pack\"\n[values]\n\"ssb64.hitlag.add\" = 3.0\n");
            changed = true;
        }
        failed = s_m[0].np->phase == NP_FAILED || s_m[1].np->phase == NP_FAILED;
        FSession *hfs = netplay_fsession(s_m[0].np), *pfs = netplay_fsession(s_m[1].np);
        started = (hfs && hfs->st.phase != SESSION_CSS) || (pfs && pfs->st.phase != SESSION_CSS);
    }
    check(changed, "the file was changed between the round naming the pack and the transfer");
    check(failed && !started, "the round ended and no match started");
    const char *why = s_m[1].np->status[0] ? s_m[1].np->status : s_m[0].np->status;
    printf("  statuses: \"%s\" | \"%s\"\n", s_m[0].np->status, s_m[1].np->status);
    check(strstr(s_m[0].np->status, "pack") || strstr(s_m[1].np->status, "pack"), "and says why: the pack");
    (void)why;
    check(!packstore_has(s_m[1].store, H), "the player did not keep a pack that is not the one named");
    run_free();
}

static void run_p(void)
{
    printf("P: the host's track picks ride the content round\n");
    snprintf(s_root, sizeof s_root, "/tmp/sm_packroom_%d", (int)getpid());
    char *txt = malloc(16384);
    size_t at = (size_t)snprintf(txt, 16384, "version = 1\n[ssb64]\nstages = []\ntracks = [");
    for (s32 k = 0; k < 128; k++) at += (size_t)snprintf(txt + at, 16384 - at, "%s\"t%03d_a_long_track_id_for_the_chunks_test\"", k ? ", " : "", (int)k);
    snprintf(txt + at, 16384 - at, "]\n");
    Picks *pk = malloc(sizeof *pk);
    char err[200];
    check(picks_parse(pk, txt, strlen(txt), err, sizeof err) == 0, "the host's picks parse");
    gamedata_set_picks(pk);
    Outcome o = play(0);
    check(o.played, "the room played a match");
    FSession *hfs = netplay_fsession(s_m[0].np), *pfs = netplay_fsession(s_m[1].np);
    const SessionContent *hc = hfs ? hfs->content : NULL, *pc = pfs ? pfs->content : NULL;
    check(hc && pc && hc->ncss_picks == 128 && pc->ncss_picks == 128 && !memcmp(hc->css_picks, pc->css_picks, sizeof hc->css_picks),
          "both agreed contents hold the host's 128 picks, alike");
    bool same = hfs && pfs && hc && pc, listed = same;
    for (s32 i = 0; listed && i < hc->ncss_picks; i++) listed = hc->css_picks[i].list == MGAME_SSB64;
    check(listed, "each pick in SSB64's list");
    s32 drawn = 0;
    // (an SSB64 room has no theme here: both copies get the same plain one, as a room's agreed themes would be)
    SessionContent *hx = malloc(sizeof *hx), *px = malloc(sizeof *px);
    if (same) {
        *hx = *hc, *px = *pc;
        hx->nthemes = px->nthemes = 1;
        memset(&hx->themes[0], 0, sizeof hx->themes[0]);
        hx->themes[0].menu = hx->themes[0].menu_alt = -1;
        px->themes[0] = hx->themes[0];
    }
    const s32 stage = same ? hfs->st.desc.stage : -1;
    check(stage >= 0 && hx->stages[stage].game == MGAME_SSB64 && party_stage_picks(&hfs->st, hx, stage, true) == 64,
          "the room's SSB64 stage draws among the first 64 picks");
    for (u32 v = 0; same && v < 400; v++) {
        FsState a = hfs->st, b = pfs->st;
        a.match_count = b.match_count = v;
        a.room.night = b.room.night = 0;
        a.party.theme = b.party.theme = 0;
        const u8 ka = party_music_pick(&a, hx, stage), kb = party_music_pick(&b, px, stage);
        same = ka == kb;
        drawn += PARTY_TRACK_KIND(ka) == PARTY_TRACK_PICK;
    }
    check(same && drawn > 150 && drawn < 250, "party_music_pick draws alike at both over 400 matches by day, about half of them a pick");
    printf("  %d of 400 matches drew a pick; %llu ticks compared\n", (int)drawn, (unsigned long long)o.compared);
    gamedata_set_picks(NULL);
    free(hx);
    free(px);
    free(pk);
    free(txt);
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
    run_a();
    run_b();
    run_c();
    run_d();
    run_e();
    run_f();
    run_p();
    asset_cache_free(&s_cache);
    printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
    return s_fail != 0;
}
