// netplay.c — two SSB64 peers through the real rollback session (engine/session) over an
// in-memory lossy channel: M0's World on SessionSimIface, with real content (FRONTEND §3.8 M0/M2).
//
//   ssb64_netplay [ROM]
//
// Each peer builds its own MatchAssets from the ROM (two Marios on Dream Land) and its own Sim,
// and plays scripted pads with the stock rules on. Claims:
//   - both builds of the assets hash the same (the handshake's content hash);
//   - honest run: confirmed checksums agree on every tick, rollbacks happened, the latch stays
//     clear, and the final confirmed snapshots are byte-identical;
//   - peer 0's recording replays clean on a third Sim rebuilt from its header (ReplayRebuild);
//   - negative control: peer 1 flips a button from tick 400 on (inside its step, resims too); the
//     checksums diverge there and the desync latch fires on both peers.
// It also prints the adapter a session needs (iface_*), which is all the glue there is.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "replay.h"
#include "session.h"
#include "lossy_chan.h"
#include "sm_sim.h"
#include "ssb64_game.h"
#include "ssb64_stage.h"
#include "sm_imagepath.h"

#define TICKS 1500
#define CORRUPT_AT 400
#define SEED 0x5eed64u

_Static_assert(sizeof(SmPad) == sizeof(PadFrame), "SmPad and PadFrame are the same 8-byte frame");

// --- the adapter: a Sim behind SessionSimIface ------------------------------------------------------

typedef struct PeerSim {
    Sim sim;             // first: the iface's void* is a Sim* too
    bool corrupt;        // negative control
} PeerSim;

static void iface_save(void *sim, void *buf) { sim_save((const Sim *)sim, buf); }
static void iface_load(void *sim, const void *buf) { sim_load((Sim *)sim, buf); }
static void iface_step(void *sim, const PadFrame *in, s32 n)
{
    PeerSim *p = sim;
    SmPad pads[NET_MAX_STREAMS];
    memcpy(pads, in, sizeof(SmPad) * (size_t)n);   // same layout; copied, not cast
    if (p->corrupt && p->sim.world.tick >= CORRUPT_AT) pads[0].buttons ^= SM_PAD_CU;
    sim_step_pads(&p->sim, pads, n);
}
static u64 iface_checksum(void *sim) { return sim_checksum((const Sim *)sim); }

// --- the match -------------------------------------------------------------------------------------

static MatchAssets *build_assets(void)
{
    char err[256];
    MatchAssets *a = malloc(sizeof *a);
    match_assets_init(a);
    ssb64_match_begin(a);
    if (ssb64_match_add_char(a, 0) != 0 || ssb64_match_set_stage(a, SSB64_GR_PUPUPU, err, sizeof err)) {
        fprintf(stderr, "netplay: match setup failed\n");
        exit(1);
    }
    ssb64_match_end(a);
    return a;
}

// Tick 0 of the match: also the ReplayRebuild (user = the assets).
static void rebuild(void *user, const ReplayHeader *h, void *sim)
{
    PeerSim *p = sim;
    memset(p, 0, sizeof *p);
    sim_init(&p->sim, (const MatchAssets *)user, (u32)h->seed, 2);
    SimSlot slots[2] = { { 0, 0 }, { 0, 1 } };
    sim_start_match(&p->sim, slots, 2);
    sim_rules_enable(&p->sim, 4);
}

// Scripted pads, per (stream, tick): walks, dashes, jumps, drops.
static PadFrame script(s32 stream, u64 t)
{
    PadFrame f;
    memset(&f, 0, sizeof f);
    u64 phase = t / (u64)(7 + stream * 4) + (u64)stream;
    f.sx = (s8)(phase % 4 == 0 ? 127 : phase % 4 == 1 ? -127 : phase % 4 == 2 ? 50 : 0);
    f.sy = (s8)(phase % 9 == 5 ? -127 : 0);
    f.buttons = (u16)((phase % 5 == 2 ? PAD_CUP : 0) | (phase % 11 == 3 ? PAD_Z : 0));
    return f;
}

typedef struct Ctx { Chan *ch; u64 now; u64 *sums; ReplayWriter rec; bool record; } Ctx;

static void hook_send(void *user, s32 src, s32 dest, const u8 *buf, u32 len)
{
    Ctx *c = user;
    (void)src;
    chan_push(c->ch, c->now, dest, buf, len);
}

static void hook_confirmed(void *user, u64 tick, u64 sum, const PadFrame *in, s32 lanes)
{
    Ctx *c = user;
    if (tick <= TICKS) c->sums[tick] = sum;
    if (c->record) replay_tick(&c->rec, tick, sum, in, lanes);
}

static int check(const char *what, bool ok)
{
    printf("netplay: %-66s %s\n", what, ok ? "ok" : "FAIL");
    return ok ? 0 : 1;
}

// Two peers for TICKS ticks. Returns the tick the confirmed sums first differ at (0 = never).
static u64 run(MatchAssets *const a[2], bool corrupt, int *fails, ReplayWriter *rec_out)
{
    Chan *ch = calloc(1, sizeof *ch);
    ch->rng = 0x6e657470ULL;
    ch->latency = 4;
    ch->jitter = 4;
    ch->loss_pct = 20;
    ch->dup_pct = 5;
    PeerSim *sim[2];
    Session *s[2];
    Ctx ctx[2];
    SessionSimIface iface[2];
    ReplayHeader rh = { 0 };
    for (int i = 0; i < 2; i++) {
        sim[i] = malloc(sizeof *sim[i]);
        rh.seed = SEED;
        rebuild(a[i], &rh, sim[i]);
        sim[i]->corrupt = corrupt && i == 1;
        iface[i] = (SessionSimIface){ sim_state_size(&sim[i]->sim), iface_save, iface_load, iface_step, iface_checksum };
        memset(&ctx[i], 0, sizeof ctx[i]);
        ctx[i].ch = ch;
        ctx[i].sums = calloc(TICKS + 1, sizeof(u64));
        SessionConfig c;
        session_config_defaults(&c);
        c.lanes = 2;
        c.streams = 2;
        c.local_stream = i;
        SessionHooks h = { .user = &ctx[i], .send = hook_send, .confirmed = hook_confirmed };
        s[i] = session_create(&c, &iface[i], sim[i], &h);
        if (i == 0 && rec_out) {
            ReplayHeader hdr = { .lanes = 2, .seed = SEED, .build_id = 1, .assets_hash = match_assets_hash(a[0]),
                                 .tick0_checksum = s[0]->tick0_sum, .desc_len = 0, .desc = NULL };
            replay_begin(&ctx[0].rec, &hdr, NULL);
            ctx[0].record = true;
        }
    }
    for (u64 now = 1; now < TICKS * 4; now++) {
        for (int i = 0; i < 2; i++) {
            ctx[i].now = now;
            u8 buf[CHAN_PKT];
            u32 len;
            while (chan_pull(ch, now, i, buf, &len)) session_recv(s[i], buf, len);
            PadFrame local[NET_MAX_STREAMS];
            memset(local, 0, sizeof local);
            local[i] = script(i, net_next_local_tick(&s[i]->net, i));
            session_frame(s[i], local, s[i]->tick < TICKS);
        }
        if (s[0]->net.ck_noted_thru >= TICKS && s[1]->net.ck_noted_thru >= TICKS) break;
        if (corrupt && s[0]->net.desynced && s[1]->net.desynced) break;
    }
    u64 noted = s[0]->net.ck_noted_thru < s[1]->net.ck_noted_thru ? s[0]->net.ck_noted_thru : s[1]->net.ck_noted_thru;
    u64 diverged = 0;
    for (u64 t = 1; t <= noted && t <= TICKS && !diverged; t++)
        if (ctx[0].sums[t] != ctx[1].sums[t]) diverged = t;
    printf("netplay: %s run: %llu ticks confirmed, rollbacks %llu/%llu, resim ticks %llu, max depth %llu, "
           "state %zu B, packets %llu/%llu (%llu lost)\n", corrupt ? "corrupt" : "honest", (unsigned long long)noted,
           (unsigned long long)s[0]->net.st_rollbacks, (unsigned long long)s[1]->net.st_rollbacks,
           (unsigned long long)(s[0]->st_resim_ticks + s[1]->st_resim_ticks),
           (unsigned long long)(s[0]->st_max_depth > s[1]->st_max_depth ? s[0]->st_max_depth : s[1]->st_max_depth),
           iface[0].state_size, (unsigned long long)ch->delivered, (unsigned long long)ch->sent,
           (unsigned long long)ch->dropped);
    if (!corrupt) {
        *fails += check("confirmed every tick on both peers, latch clear",
                        noted >= TICKS && !s[0]->net.desynced && !s[1]->net.desynced && !diverged);
        *fails += check("rollbacks happened", s[0]->net.st_rollbacks + s[1]->net.st_rollbacks > 0);
        *fails += check("no failed restores or stale inputs",
                        !s[0]->st_restore_fail && !s[1]->st_restore_fail && !s[0]->st_used_stale && !s[1]->st_used_stale);
        u8 *x = malloc(iface[0].state_size), *y = malloc(iface[1].state_size);
        u64 fin = s[0]->tick < s[1]->tick ? s[0]->tick : s[1]->tick;
        if (fin > noted) fin = noted;
        *fails += check("final confirmed snapshots are byte-identical",
                        session_snapshot(s[0], fin, x) && session_snapshot(s[1], fin, y) &&
                            memcmp(x, y, iface[0].state_size) == 0);
        const World *w = &sim[0]->sim.world;
        printf("netplay: KOs p0=%u p1=%u, stocks %d/%d\n", w->rules.kos[0], w->rules.kos[1], w->rules.stocks[0],
               w->rules.stocks[1]);
        free(x);
        free(y);
        if (rec_out) {
            replay_end(&ctx[0].rec);
            *rec_out = ctx[0].rec;
        }
    } else {
        *fails += check("corrupted peer: checksums diverge at the corrupt tick or after",
                        diverged >= CORRUPT_AT);
        *fails += check("desync latch fires on both peers", s[0]->net.desynced && s[1]->net.desynced);
    }
    for (int i = 0; i < 2; i++) {
        session_destroy(s[i]);
        free(ctx[i].sums);
        free(sim[i]);
    }
    free(ch);
    return diverged;
}

int main(int argc, char **argv)
{
    const char *rom = argc > 1 ? argv[1] : SM_IMAGE_SSB64();
    char err[256];
    if (ssb64_rom_open(rom, err, sizeof err)) {
        fprintf(stderr, "netplay: %s\n", err);
        return 1;
    }
    int fails = 0;
    MatchAssets *a[2] = { build_assets(), build_assets() };   // two machines' own imports
    u64 h0 = match_assets_hash(a[0]), h1 = match_assets_hash(a[1]);
    printf("netplay: assets hash %016llx / %016llx\n", (unsigned long long)h0, (unsigned long long)h1);
    fails += check("independent builds of the match's assets hash the same", h0 == h1 && h0 != 0);

    ReplayWriter rec;
    memset(&rec, 0, sizeof rec);
    run(a, false, &fails, &rec);

    PeerSim *third = malloc(sizeof *third);
    rebuild(a[0], &(ReplayHeader){ .seed = SEED }, third);
    SessionSimIface iface = { sim_state_size(&third->sim), iface_save, iface_load, iface_step, iface_checksum };
    ReplayResult r = replay_verify(rec.data, rec.len, &iface, third, NULL, rebuild, a[0]);
    printf("netplay: replay %llu ticks, %zu bytes, status %s\n", (unsigned long long)r.ticks_replayed, rec.len,
           replay_status_name(r.status));
    fails += check("peer 0's recording replays clean on a rebuilt Sim", r.status == REPLAY_OK && r.ticks_replayed == TICKS);
    replay_free(&rec);
    free(third);

    run(a, true, &fails, NULL);

    for (int i = 0; i < 2; i++) {
        match_assets_free(a[i]);
        free(a[i]);
    }
    printf("netplay: %s\n", fails ? "FAIL" : "PASS");
    return fails ? 1 : 0;
}
