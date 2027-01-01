// rbbench — what a rollback costs, headless (research/perf/rollback_pacing.md, "PERF-RESIM").
//
//   rbbench [GAMEDATA_USAGE] --players G:F,G:F[,G:F,G:F] [--stage-game G] [--stage LABEL] [--ticks T] [--seed S]
//           [--level L] [--latency FRAMES] [--jitter FRAMES] [--delay D] [--max-predict P] [--change N] [--worst K]
//           [--frames-out FILE] [--eager] [--no-prewarm-weapons] [--before]
//
// The real session (engine/session/session.c) over the real FSession (fsession_iface: the save, load, step and checksum a
// netplay peer runs), with every port but port 2 a CPU player (cpu.c at --level, 9 by default). Port 2 is a remote player:
// a second session in this process (on stream 1, its sim a stub) sends it pads that change every 1..--change ticks (8 by
// default), and its packets reach this session --latency frames later (+ 0..--jitter), as a peer's do across a network. Each
// frame advances one tick, so every remote change this session predicted wrong is a rollback of about latency - delay ticks:
// load, then resimulate (step, save, checksum per tick), all within that frame, as in the app.
//
// Measured per frame: the frame's whole cost (session_frame), and inside it the steps, saves, checksums and loads, the
// rollback's depth. Printed: percentiles (p50, p95, p99, max) of each over the frames, the worst frames (--worst K, 5 by
// default) and a JSON line. The fold of every confirmed tick's checksum is printed too (`confirmed_fold`): the run is
// deterministic (the wire counts frames, not wall time), so two builds that compute the same match print the same fold.
//
// Ultimate's fighters' status modules and their weapons' agents are loaded during LOADING, as the app does
// (ult_lua_prewarm, ult_lua_prewarm_weapons); --no-prewarm-weapons leaves the weapons' to their first use, as before.
//
// --eager hashes every simulated tick as it is saved (the session without SessionSimIface.checksum_state), for a before/after
// on one binary. --before is the release before PERF-RESIM: --eager, --no-prewarm-weapons, and the whole World copied by every
// save and load (the ring's extent, FSession.snap_hw, ignored).
//
// The stub peer's sums don't match this session's, so the session's desync latch trips at the first exchange: harmless here
// (nothing reads it), and it changes nothing in what the session runs.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "assetcache.h"
#include "fsession.h"
#include "gamedata.h"
#include "manifest.h"
#include "session.h"
#include "ult_fighters.h"
#include "ult_lua.h"

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e3 + (double)ts.tv_nsec * 1e-6;
}

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

static s32 mgame_by_name(const char *n)
{
    for (s32 g = 0; g < MGAME_COUNT; g++)
        if (!strcmp(kManifestGameKeys[g], n)) return g;
    return -1;
}

// a stage's label against a name, case, spaces and punctuation ignored
static bool label_has(const char *label, const char *name)
{
    char a[64], b[64];
    size_t na = 0, nb = 0;
    for (const char *c = label; *c && na < sizeof a - 1; c++)
        if ((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9')) a[na++] = (char)(*c | 0x20);
    for (const char *c = name; *c && nb < sizeof b - 1; c++)
        if ((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9')) b[nb++] = (char)(*c | 0x20);
    a[na] = b[nb] = 0;
    return nb && strstr(a, b) != NULL;
}

// --- the timed FSession ------------------------------------------------------------------------------------------------

typedef struct Acc { double step, save, sum, load; u32 nstep, nload; } Acc;
static FSession *s_fs;
static Acc s_acc;
static SessionSimIface s_real;

static bool s_full;   // (--before: the whole World copied by every save and load, as the ring did before FSession.snap_hw)
static void t_save(void *sim, void *buf)
{
    const double t = now_ms();
    if (s_full) fsession_save((const FSession *)sim, buf);   // (the same bytes: the slots past snap_hw are zeros on both sides)
    else s_real.save(sim, buf);
    s_acc.save += now_ms() - t;
}
static void t_load(void *sim, const void *buf)
{
    const double t = now_ms();
    if (s_full) {   // the copy the whole load made (of zeros over zeros past snap_hw), then the ring's load
        FSession *fs = sim;
        const size_t w0 = offsetof(World, entities) + (size_t)fs->snap_hw * sizeof(Entity);
        memcpy((u8 *)&fs->sim.world + w0, (const u8 *)buf + sizeof(FsState) + w0, fsession_world_bytes() - w0);
    }
    s_real.load(sim, buf);
    s_acc.load += now_ms() - t;
    s_acc.nload++;
}
static u64 t_sum(void *sim) { const double t = now_ms(); const u64 h = s_real.checksum(sim); s_acc.sum += now_ms() - t; return h; }
static u64 t_sum_state(void *sim, const void *st) { const double t = now_ms(); const u64 h = s_real.checksum_state(sim, st); s_acc.sum += now_ms() - t; return h; }
static void t_step(void *sim, const PadFrame *in, s32 n) { const double t = now_ms(); s_real.step(sim, in, n); s_acc.step += now_ms() - t; s_acc.nstep++; }

// --- the stub peer: stream 1's pads, no sim ------------------------------------------------------------------------------

static u64 stub_tick;
static void stub_save(void *sim, void *buf) { (void)sim; memcpy(buf, &stub_tick, sizeof stub_tick); }
static void stub_load(void *sim, const void *buf) { (void)sim; memcpy(&stub_tick, buf, sizeof stub_tick); }
static void stub_step(void *sim, const PadFrame *in, s32 n) { (void)sim, (void)in, (void)n; stub_tick++; }
static u64 stub_sum(void *sim) { (void)sim; return stub_tick; }

// --- the wire: packets delivered some frames later ----------------------------------------------------------------------

#define WIRE_MAX 8192
typedef struct Pkt { u64 at; s32 to; u32 len; u8 buf[NET_MAX_PACKET]; } Pkt;
static Pkt *s_wire;
static u32 s_nwire;
static u64 s_frame;
static s32 s_latency = 4, s_jitter = 0;
static u32 s_rng = 12345;
static u32 rnd(void) { s_rng = s_rng * 1664525u + 1013904223u; return s_rng >> 8; }

static void send_to(void *user, s32 src, s32 dest, const u8 *buf, u32 len)
{
    (void)src;
    if (dest < 0 || s_nwire >= WIRE_MAX || len > NET_MAX_PACKET) return;
    Pkt *p = &s_wire[s_nwire++];
    p->at = s_frame + (u64)s_latency + (s_jitter > 0 ? rnd() % (u32)(s_jitter + 1) : 0);
    p->to = (s32)(intptr_t)user;   // the session the packet is for: 0 this one, 1 the stub
    p->len = len;
    memcpy(p->buf, buf, len);
}

static void deliver(Session *a, Session *b)
{
    u32 k = 0;
    for (u32 i = 0; i < s_nwire; i++) {
        if (s_wire[i].at <= s_frame) session_recv(s_wire[i].to == 0 ? a : b, s_wire[i].buf, s_wire[i].len);
        else if (k != i) s_wire[k++] = s_wire[i];
        else k++;
    }
    s_nwire = k;
}

// --- the confirmed ticks' checksums, folded ------------------------------------------------------------------------------

static u64 s_fold = 0xcbf29ce484222325ull, s_nconf;
static void on_confirmed(void *user, u64 tick, u64 sum, const PadFrame *in, s32 lanes)
{
    (void)user, (void)tick, (void)in, (void)lanes;
    s_fold = (s_fold ^ sum) * 0x100000001b3ull, s_nconf++;
}

typedef struct Frame { double total, step, save, sum, load; u32 depth, nstep; u64 tick; } Frame;

static int cmpd(const void *a, const void *b) { const double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }
static double pct(double *v, size_t n, double p)
{
    if (!n) return 0;
    size_t i = (size_t)(p * (double)(n - 1) + 0.5);
    return v[i];
}

int main(int argc, char **argv)
{
    GameDataPaths gp = { { 0 } };
    const char *plist = NULL, *stage_game = NULL, *stage_label = NULL, *frames_out = NULL;
    long ticks = 3600;
    u32 seed = 1;
    bool eager = false, prewarm_wpn = true;   // (--eager: every simulated tick hashed as it is saved, the session before lazy checksums)
    s32 level = 9, delay = NET_DEFAULT_DELAY, max_predict = NET_DEFAULT_MAX_PREDICT, change = 8, nworst = 5;
    for (int i = 1; i < argc; i++) {
        if (gamedata_arg(&gp, argc, argv, &i)) continue;
        if (!strcmp(argv[i], "--players") && i + 1 < argc) plist = argv[++i];
        else if (!strcmp(argv[i], "--stage-game") && i + 1 < argc) stage_game = argv[++i];
        else if (!strcmp(argv[i], "--stage") && i + 1 < argc) stage_label = argv[++i];
        else if (!strcmp(argv[i], "--ticks") && i + 1 < argc) ticks = atol(argv[++i]);
        else if (!strcmp(argv[i], "--seed") && i + 1 < argc) seed = (u32)atol(argv[++i]);
        else if (!strcmp(argv[i], "--level") && i + 1 < argc) level = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--latency") && i + 1 < argc) s_latency = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--jitter") && i + 1 < argc) s_jitter = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--delay") && i + 1 < argc) delay = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--max-predict") && i + 1 < argc) max_predict = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--change") && i + 1 < argc) change = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--worst") && i + 1 < argc) nworst = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--frames-out") && i + 1 < argc) frames_out = argv[++i];
        else if (!strcmp(argv[i], "--eager")) eager = true;
        else if (!strcmp(argv[i], "--before")) eager = s_full = true, prewarm_wpn = false;
        else if (!strcmp(argv[i], "--no-prewarm-weapons")) prewarm_wpn = false;
        else {
            fprintf(stderr, "usage: rbbench " GAMEDATA_USAGE " --players G:F,G:F[,...] [--stage-game G] [--stage LABEL] [--ticks T] [--seed S] [--level L] "
                            "[--latency FRAMES] [--jitter FRAMES] [--delay D] [--max-predict P] [--change N] [--worst K] [--frames-out FILE] [--eager] [--no-prewarm-weapons] [--before]\n");
            return 2;
        }
    }
    if (!plist) {
        fprintf(stderr, "rbbench: --players is needed (e.g. ultimate:mario,melee:fox,ssb64:link,sm4sh:pikachu)\n");
        return 2;
    }
    s32 pg[4], np = 0;
    char pf[4][32];
    {
        char buf[256];
        snprintf(buf, sizeof buf, "%s", plist);
        for (char *sv = NULL, *tk = strtok_r(buf, ",", &sv); tk && np < 4; tk = strtok_r(NULL, ",", &sv)) {
            char *c = strchr(tk, ':');
            if (!c) { fprintf(stderr, "rbbench: %s: want GAME:FIGHTER\n", tk); return 2; }
            *c = 0;
            if ((pg[np] = mgame_by_name(tk)) < 0) { fprintf(stderr, "rbbench: no game %s\n", tk); return 2; }
            snprintf(pf[np], sizeof pf[np], "%s", c + 1);
            np++;
        }
    }
    if (np < 2) { fprintf(stderr, "rbbench: 2 to 4 players\n"); return 2; }
    const s32 sg = stage_game ? mgame_by_name(stage_game) : pg[0];
    if (sg < 0) { fprintf(stderr, "rbbench: no game %s\n", stage_game); return 2; }
    u32 want = 1u << sg;
    for (s32 p = 0; p < np; p++) want |= 1u << pg[p];
    if ((gamedata_open(&gp, want) & want) != want) { fprintf(stderr, "rbbench: SKIP (game data missing)\n"); return 77; }
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err) || session_content_load(&s_content, &s_manifest, want, err, sizeof err)) {
        fprintf(stderr, "rbbench: content: %s\n", err);
        return 1;
    }
    asset_cache_init(&s_cache, true);
    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;

    // the match: through LOADING as chartfight's make_match
    FSession *fs = s_fs = calloc(1, sizeof *fs);
    fsession_init(fs, &s_content, (FSessionAssets){ get_assets, &s_cache }, seed);
    fsession_set_room(fs, 3);
    MenuState *m = &fs->st.menus;
    for (s32 p = 0; p < np; p++) {
        m->active[p] = m->ready[p] = 1, m->game[p] = (u8)pg[p];
        m->pick[p] = (s16)session_cell_find_in(&s_content, pf[p], pg[p]);
        if (m->pick[p] < 0) { fprintf(stderr, "rbbench: no fighter %s in %s\n", pf[p], kManifestGameKeys[pg[p]]); return 1; }
        if (p != 1) m->cpu |= (u8)(1u << p), m->cpu_level[p] = (u8)level;
    }
    s32 stage = -1;
    for (s32 i = 0; i < s_content.nstages && stage < 0; i++)
        if (s_content.stages[i].game == sg && s_content.stages[i].ok && (!stage_label || label_has(s_content.stages[i].label, stage_label))) stage = i;
    if (stage < 0) { fprintf(stderr, "rbbench: no stage %s in %s\n", stage_label ? stage_label : "(any)", kManifestGameKeys[sg]); return 1; }
    m->stage = (s16)stage;
    m->stocks = 99;
    MatchDesc d = fsession_desc_from_menus(fs);
    const double tl = now_ms();
    fsession_start_loading(fs, &d);
    // Ultimate's status modules and their weapons' agents, loaded during LOADING as the app does (main.c)
    double warm_ms = now_ms();
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++)
        if (d.slot[p].active && d.slot[p].game == MGAME_ULTIMATE && d.slot[p].kind >= 0 && d.slot[p].kind < ULT_NKINDS) {
            ult_lua_prewarm(kUltKindNames[d.slot[p].kind]);
            if (prewarm_wpn) ult_lua_prewarm_weapons(kUltKindNames[d.slot[p].kind]);
        }
    warm_ms = now_ms() - warm_ms;
    for (s32 i = 0; i < 4000 && fs->st.phase != SESSION_MATCH; i++) {
        MatchKey k;
        if (fsession_pending_key(fs, &k)) asset_cache_get(&s_cache, &k, true);
        PadFrame in[SESSION_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++)
            if (fsession_barrier_waiting(fs)) in[p] = pad_sys(PAD_SYS_READY);
        fsession_step(fs, in);
    }
    if (fs->st.phase != SESSION_MATCH) { fprintf(stderr, "rbbench: the match didn't start\n"); return 1; }
    const double load_ms = now_ms() - tl;

    // the two sessions
    s_real = fsession_iface();
    SessionSimIface timed = s_real;
    timed.save = t_save, timed.load = t_load, timed.checksum = t_sum, timed.step = t_step;
    timed.checksum_state = s_real.checksum_state && !eager ? t_sum_state : NULL;
    SessionSimIface stub = { sizeof stub_tick, stub_save, stub_load, stub_step, stub_sum, NULL, NULL };
    SessionConfig c;
    session_config_defaults(&c);
    c.lanes = np, c.streams = 2, c.delay = delay, c.max_predict = max_predict;
    if (c.ring_slots < (u32)max_predict + 2) c.ring_slots = (u32)max_predict + 2;
    c.local_stream = 0;
    SessionHooks ha = { .user = (void *)(intptr_t)1, .send = send_to, .confirmed = on_confirmed };
    Session *a = session_create(&c, &timed, fs, &ha);
    c.local_stream = 1;
    SessionHooks hb = { .user = (void *)(intptr_t)0, .send = send_to };
    Session *b = session_create(&c, &stub, NULL, &hb);
    if (!a || !b) { fprintf(stderr, "rbbench: session_create failed\n"); return 1; }
    s_wire = calloc(WIRE_MAX, sizeof *s_wire);
    Frame *fr = calloc((size_t)ticks * 2 + 16, sizeof *fr);
    size_t nfr = 0;
    PadFrame local[NET_MAX_STREAMS], remote[NET_MAX_STREAMS];
    memset(local, 0, sizeof local), memset(remote, 0, sizeof remote);
    s32 next_change = 1;
    const size_t ss = fsession_state_size();
    u64 stalls = 0;
    const double t_run = now_ms();
    for (s_frame = 0; a->tick < (u64)ticks && nfr < (size_t)ticks * 2; s_frame++) {
        deliver(a, b);
        if (--next_change <= 0) {   // the remote player: a new stick and buttons
            const u32 r = rnd();
            remote[1].sx = (s8)((s32)(r % 3) * 127 - 127), remote[1].sy = (s8)((s32)((r >> 2) % 3) * 127 - 127);
            remote[1].buttons = (u16)((r >> 4) & (PAD_A | PAD_B | PAD_X | PAD_R | PAD_Z));
            next_change = 1 + (s32)((r >> 12) % (u32)(change > 0 ? change : 1));
        }
        session_frame(b, remote, true);
        memset(&s_acc, 0, sizeof s_acc);
        const u64 resim0 = a->st_resim_ticks;
        const double t0 = now_ms();
        const SessionStep st = session_frame(a, local, true);
        const double t1 = now_ms();
        if (st == SESSION_STALLED) stalls++;
        Frame *f = &fr[nfr++];
        *f = (Frame){ t1 - t0, s_acc.step, s_acc.save, s_acc.sum, s_acc.load, (u32)(a->st_resim_ticks - resim0), s_acc.nstep, a->tick };
    }
    const double run_ms = now_ms() - t_run;
    (void)ss;

    // the per-frame numbers, the first 60 frames left out (the match's opening)
    const size_t skip = nfr > 120 ? 60 : 0, n = nfr - skip;
    double *v = malloc(sizeof *v * (n ? n : 1));
    const char *names[] = { "frame", "step", "save", "checksum", "load" };
    double q[5][4];
    for (s32 k = 0; k < 5; k++) {
        for (size_t i = 0; i < n; i++) {
            const Frame *f = &fr[skip + i];
            v[i] = k == 0 ? f->total : k == 1 ? f->step : k == 2 ? f->save : k == 3 ? f->sum : f->load;
        }
        qsort(v, n, sizeof *v, cmpd);
        q[k][0] = pct(v, n, 0.50), q[k][1] = pct(v, n, 0.95), q[k][2] = pct(v, n, 0.99), q[k][3] = n ? v[n - 1] : 0;
    }
    // per simulated tick (a tick's step, save and checksum: the unit a rollback multiplies)
    double steps = 0, saves = 0, sums = 0, loads = 0;
    u64 nsteps = 0, nloads = 0, depth_hist[17] = { 0 }, rb_frames = 0;
    for (size_t i = skip; i < nfr; i++) {
        steps += fr[i].step, saves += fr[i].save, sums += fr[i].sum, loads += fr[i].load, nsteps += fr[i].nstep;
        nloads += fr[i].depth > 0;
        depth_hist[fr[i].depth > 16 ? 16 : fr[i].depth]++;
        rb_frames += fr[i].depth > 0;
    }
    printf("rbbench: %s on %s, %ld ticks, latency %d (+%d) frames, delay %d, max predict %d; state %zu bytes; loading %.0f ms (Ultimate's agents %.0f ms, %d loaded); run %.0f ms\n", plist,
           s_content.stages[stage].label, ticks, s_latency, s_jitter, delay, max_predict, ss, load_ms, warm_ms, ult_lua_agents(), run_ms);
    for (s32 k = 0; k < 5; k++) printf("  %-8s ms/frame  p50 %7.3f  p95 %7.3f  p99 %7.3f  max %7.3f\n", names[k], q[k][0], q[k][1], q[k][2], q[k][3]);
    printf("  per tick: step %.3f ms, save %.3f ms, checksum %.3f ms; per load %.3f ms; %.2f ticks simulated a frame\n", nsteps ? steps / (double)nsteps : 0,
           nsteps ? saves / (double)nsteps : 0, nsteps ? sums / (double)nsteps : 0, nloads ? loads / (double)nloads : 0, n ? (double)nsteps / (double)n : 0);
    printf("  rollbacks: %llu of %zu frames; depth:", (unsigned long long)rb_frames, n);
    for (s32 i = 1; i <= 16; i++)
        if (depth_hist[i]) printf(" %d%s:%llu", i, i == 16 ? "+" : "", (unsigned long long)depth_hist[i]);
    printf("; stalls %llu; confirmed %llu ticks, fold %016llx\n", (unsigned long long)stalls, (unsigned long long)s_nconf, (unsigned long long)s_fold);
    // the worst frames
    for (s32 w = 0; w < nworst; w++) {
        size_t bi = (size_t)-1;
        for (size_t i = skip; i < nfr; i++)
            if (fr[i].total >= 0 && (bi == (size_t)-1 || fr[i].total > fr[bi].total)) bi = i;
        if (bi == (size_t)-1) break;
        printf("  worst %d: tick %llu, %.2f ms (step %.2f over %u ticks, save %.2f, checksum %.2f, load %.2f), depth %u\n", w + 1, (unsigned long long)fr[bi].tick,
               fr[bi].total, fr[bi].step, fr[bi].nstep, fr[bi].save, fr[bi].sum, fr[bi].load, fr[bi].depth);
        fr[bi].total = -fr[bi].total - 1;
    }
    for (size_t i = 0; i < nfr; i++)
        if (fr[i].total < 0) fr[i].total = -fr[i].total - 1;
    if (frames_out) {
        FILE *o = fopen(frames_out, "w");
        if (o) {
            fprintf(o, "tick total step save checksum load depth nstep\n");
            for (size_t i = 0; i < nfr; i++)
                fprintf(o, "%llu %.4f %.4f %.4f %.4f %.4f %u %u\n", (unsigned long long)fr[i].tick, fr[i].total, fr[i].step, fr[i].save, fr[i].sum, fr[i].load, fr[i].depth, fr[i].nstep);
            fclose(o);
        }
    }
    printf("{\"players\":\"%s\",\"stage\":\"%s\",\"ticks\":%ld,\"latency\":%d,\"delay\":%d,\"state_bytes\":%zu,\"frame_p50\":%.3f,\"frame_p95\":%.3f,\"frame_p99\":%.3f,"
           "\"frame_max\":%.3f,\"step_tick_ms\":%.4f,\"save_tick_ms\":%.4f,\"checksum_tick_ms\":%.4f,\"load_ms\":%.4f,\"ticks_per_frame\":%.3f,\"rollback_frames\":%llu,"
           "\"frames\":%zu,\"confirmed\":%llu,\"confirmed_fold\":\"%016llx\",\"entities\":%d}\n",
           plist, s_content.stages[stage].label, ticks, s_latency, delay, ss, q[0][0], q[0][1], q[0][2], q[0][3], nsteps ? steps / (double)nsteps : 0,
           nsteps ? saves / (double)nsteps : 0, nsteps ? sums / (double)nsteps : 0, nloads ? loads / (double)nloads : 0, n ? (double)nsteps / (double)n : 0,
           (unsigned long long)rb_frames, n, (unsigned long long)s_nconf, (unsigned long long)s_fold, fs->sim.world.nentities);
    printf("  players (percent, stocks lost):");
    for (s32 p = 0; p < np; p++) {
        const Entity *e = player_active_c(&fs->sim.world, p);
        printf(" %s:%s %.0f%% %d", kManifestGameKeys[pg[p]], pf[p], e ? (double)e->fighter.percent : -1.0, 99 - fs->sim.world.rules.stocks[p]);
    }
    printf("\n");
    session_destroy(a);
    session_destroy(b);
    return 0;
}
