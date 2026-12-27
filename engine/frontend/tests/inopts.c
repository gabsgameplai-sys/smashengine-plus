// frontend_inopts — the players' sim-side input options and the room's rules from the profile to the Sim (sm_inopts.h,
// fsession.h, research/ui/controls_plan.md §2, §6), on SSB64:
//
//   frontend_inopts [--rom smash_64.z64]
//
// Runs:
//   U. SSB64's pad conversion (GameModule.input_from_pad with the port's options): the C-stick mode (with the layout, the
//      options a pad conversion reads); NULL / zero options are the game's own. L, P, N and R below each show the port's
//      options reaching input_from_pad through the Sim (P1 and P2 given different C-stick modes, the fighters' raw input
//      differs: C-buttons, the C-stick passed on for the C-stick smash, or nothing). frontend_ssb64ctl tests what they do.
//   L. one local session: each stream's PAD_SYS_OPTS frames (fsession_opts_frame) stage its player's options per game; the
//      descriptor made at the start takes the one of each player's fighter's game, a CPU's are the defaults, and the room's
//      rules (the host's PAD_SYS_INRULE frames) go over them; the match binds them to the Sim per port. A frame from a guest
//      stream claiming to be a room rule is ignored. The state saved and loaded into another session (the snapshot a spectator
//      gets) holds the same descriptor and checksum; with every option at its default the descriptor's options are all zero,
//      as before this work.
//   P. a local session played by two bots with the options and rules as system frames, written as a replay (replay.h) and
//      verified from tick 0 (replay_verify: every tick's checksum), the replayed descriptor the same.
//   N. two real netplay drivers (NP_LOOP over netplay's artificial conditions, as frontend_packroom), each played by bot.h:
//      each player's options (netplay_set_input_opts) arrive at both peers identically in the descriptor and in each Sim;
//      every confirmed checksum agrees.
//   R. the same with the host's forced room rules (netplay_set_input_rule): the forced value and the defaulted option apply to
//      both players everywhere, the options the room leaves alone stay each player's; a spectator joining mid-match gets the
//      same descriptor and binds the same options.
//   K. lock-in timing, locally: P2's profile changes on the very tick P1 presses START with both locked in. The change takes a
//      piece a tick (RoomState.opts_pending marks it), the select screen holds START until the last piece, and the descriptor
//      holds all of P2's new options; an unlock during the hold cancels the START.
//   J. the same between two netplay peers: the guest's profile changes once both are locked in, the host presses START as soon
//      as its session shows the guest's options arriving; both descriptors hold the guest's new options, every checksum agrees.
//   The input delay (SmInputOpts.delay, 2026-12-18) rides along: P2's SSB64 options in L / P hold delay=6, the peers' in N / R
//   delay=4 and delay=7, so the replay's and the rollbacks' checksums cover each port's delay line (World.indelay).
//   B. (no game data; runs first) a pack's controller rules over a slot (fsession_slot_apply_pack, research/ui/controls_plan.md
//      §4.3.1): no pack, or a pack without [controls], leaves BUFFER FRAMES; under data/packs/pm_lite.toml (it takes the buffer
//      over) a Brawl slot's buffer is its buffer in a pack (default OFF: 1; the game's own: 0; N), a CPU's is OFF, another
//      game's slot keeps its own; a room's forced or defaulted buffer still wins; applying it twice is the same; the pack's
//      hash changes with [controls], and the pack sent as text and received against its hash keeps them.
//      (frontend_brawlrules part 5 plays it: the buffer a Brawl match binds under such a pack and under pm_lite.)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "bot.h"
#include "brawl_game.h"
#include "netplay.h"
#include "packlib.h"
#include "replay.h"
#include "sm_cache.h"
#include "sm_imagepath.h"
#include "ssb64_game.h"
#include "ssb64_rom.h"

#define MACH 3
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

static SmInputOpts opts(const char *text)
{
    SmInputOpts o;
    memset(&o, 0, sizeof o);
    char err[200];
    if (sm_inopts_parse(&o, text, err, sizeof err)) printf("  (bad test options %s: %s)\n", text, err);
    return o;
}

static bool same(const SmInputOpts *a, const SmInputOpts *b) { return !memcmp(a, b, sizeof *a); }

// What the C-stick left in a port's fighter's raw input this tick: SSB64's input_from_pad makes it C-buttons (the C-BUTTONS
// mode), passes it on for the C-stick smash (SMASH: CSMASH here) or ignores it (OFF), by the port's options (SmInputOpts.cstick,
// passed by the Sim per port), so this shows the port's options reaching it. The tests push the C-stick right and look for
// C-right or CSMASH (SSB64's bots press C-up, the jump, as a button of their own).
#define CBTNS (SM_BTN_CU | SM_BTN_CD | SM_BTN_CL | SM_BTN_CR)
#define CSMASH (1u << 31)
static u32 cbtns(const FSession *fs, s32 port)
{
    const Entity *e = player_active_c(&fs->sim.world, port);
    return e ? (e->input.raw.buttons & CBTNS) | (e->input.raw.cstick_x > 0 ? CSMASH : 0u) : 0;
}

// U: SSB64's pad conversion itself (kSSB64Game.input_from_pad): C-BUTTONS (and the classic N64 layout's own) make the C-stick's
// dominant axis past half its C-button; SMASH (and the GameCube layout's own, NULL or zero options) passes it on, OFF ignores it.
static void run_unit(void)
{
    printf("U: SSB64's input_from_pad and the C-stick mode\n");
    SmInputOpts zero, cb = opts("cstick=cbuttons"), sm = opts("cstick=smash"), off = opts("cstick=off"), n64 = opts("layout=n64");
    memset(&zero, 0, sizeof zero);
    static const struct { s8 cx, cy; u32 want; } kCase[] = {
        { 0, 0, 0 }, { 127, 0, SM_BTN_CR }, { -128, 0, SM_BTN_CL }, { 0, 127, SM_BTN_CU }, { 0, -127, SM_BTN_CD }, { 63, -63, 0 },
        { 64, 0, SM_BTN_CR }, { 100, 90, SM_BTN_CR }, { 90, 100, SM_BTN_CU }, { -100, -100, SM_BTN_CL }, { 30, -70, SM_BTN_CD },
    };
    bool ok = true, smok = true, offok = true;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kCase); i++) {
        SmPad p;
        memset(&p, 0, sizeof p);
        p.cx = kCase[i].cx, p.cy = kCase[i].cy, p.sx = 40, p.buttons = SM_PAD_B;
        InputRaw rn, rz, rc, rs, ro, r6;
        kSSB64Game.input_from_pad(&p, NULL, &rn);
        kSSB64Game.input_from_pad(&p, &zero, &rz);
        kSSB64Game.input_from_pad(&p, &cb, &rc);
        kSSB64Game.input_from_pad(&p, &sm, &rs);
        kSSB64Game.input_from_pad(&p, &off, &ro);
        kSSB64Game.input_from_pad(&p, &n64, &r6);
        ok &= (rc.buttons & CBTNS) == kCase[i].want && !memcmp(&rc, &r6, sizeof rc) && !rc.cstick_x && !rc.cstick_y;
        smok &= !memcmp(&rn, &rz, sizeof rn) && !memcmp(&rn, &rs, sizeof rn) && !(rn.buttons & CBTNS) && rn.cstick_x == p.cx && rn.cstick_y == p.cy;
        offok &= !(ro.buttons & CBTNS) && !ro.cstick_x && !ro.cstick_y && (ro.buttons & SM_BTN_B) && ro.stick_x == rn.stick_x;
    }
    check(ok, "C-BUTTONS and the classic N64 layout's own: the C-stick's dominant axis past half is its C-button");
    check(smok, "SMASH and the game's own (NULL or zero: the GameCube layout): the C-stick passed on, no C-buttons");
    check(offok, "OFF: the C-stick ignored, the rest as before");
}

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

// --- L: one local session -------------------------------------------------------------------------------------------------

static void local_step(FSession *fs, PadFrame *in, ReplayWriter *rw)
{
    MatchKey k;
    if (fsession_pending_key(fs, &k)) asset_cache_get(&s_cache, &k, true);
    fsession_step(fs, in);
    if (rw) replay_tick(rw, fs->st.tick, fsession_checksum(fs), in, SESSION_MAX_PLAYERS);
}

// P1's options (SSB64 differs from its other games), P2's, and the host's room rule.
static SmInputOpts s_want0[MGAME_COUNT], s_want1[MGAME_COUNT];
static SmInputRule s_rule;

static void local_wants(void)
{
    for (s32 g = 0; g < MGAME_COUNT; g++) s_want0[g] = opts("buffer=4,ucf=on"), s_want1[g] = opts("tapjump=off");
    s_want0[MGAME_SSB64] = opts("tapjump=off,cstick_hold=on,layout=n64,buffer=7,cstick=off");
    s_want1[MGAME_SSB64] = opts("hold=off,cstick=smash,sensitivity=high,delay=6");   // (P2 plays 6 ticks late: World.indelay in every checksum)
    sm_inrule_init(&s_rule, SM_INRULE_CHOOSE);
    sm_inrule_parse(&s_rule, "buffer=force:2,sensitivity=default", NULL, 0);
}

// One tick's frames: what each stream owes of its options (the host's rule first), else `pads`. True when anything was owed.
static bool owed_frames(FSession *fs, FsOptStamp *st, PadFrame *in)
{
    PadFrame f;
    bool any = false;
    if (fsession_inrule_frame(fs, &s_rule, &st[2], &f)) in[0] = f, any = true;
    else if (fsession_opts_frame(fs, 0, s_want0, &st[0], &f)) in[0] = f, any = true;
    if (fsession_opts_frame(fs, 1, s_want1, &st[1], &f)) in[1] = f, any = true;
    return any;
}

static void rebuild(void *user, const ReplayHeader *h, void *sim)
{
    (void)user;
    FSession *fs = sim;
    fsession_free(fs);
    fsession_init(fs, &s_content, (FSessionAssets){ get_assets, &s_cache }, (u32)h->seed);
    fsession_set_room(fs, 0);
}

static void run_local(void)
{
    printf("L: a local session: staged by system frames, copied at the descriptor, ruled by the room, bound to the Sim\n");
    local_wants();
    FSession *fs = calloc(1, sizeof *fs);
    fsession_init(fs, &s_content, (FSessionAssets){ get_assets, &s_cache }, 0x1234567u);
    fsession_set_room(fs, 0);
    check(sm_inrule_sets(&fs->st.inrule, SM_INOPT_BUFFER) == (SM_INRULE_NEW_ROOM != SM_INRULE_CHOOSE), "a new room's rules are SM_INRULE_NEW_ROOM");
    FsOptStamp st[3];
    memset(st, 0, sizeof st);
    u32 frames = 0, guest_tried = 0;
    for (s32 t = 0; t < 200; t++) {
        PadFrame in[SESSION_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        bool any = owed_frames(fs, st, in);
        if (!any && guest_tried < 3) {   // a guest's PAD_SYS_INRULE: ignored
            in[1] = pad_sys(PAD_SYS_INRULE);
            in[1].cy = (s8)SM_INOPT_UCF;
            in[1].sx = SM_INRULE_FORCE;
            in[1].sy = SM_INV_OFF;
            guest_tried++, any = true;
        }
        frames += any;
        local_step(fs, in, NULL);
        if (!any) break;
    }
    printf("  %u ticks of system frames\n", frames);
    check(frames <= FS_OPT_PIECES + SM_INOPT_COUNT, "the frames converged");
    bool staged = true;
    for (s32 g = 0; g < MGAME_COUNT; g++) staged &= same(&fs->st.inopts[0][g], &s_want0[g]) && same(&fs->st.inopts[1][g], &s_want1[g]);
    check(staged, "every game's options are staged for both players, as their streams said");
    check(fs->st.inrule.mode[SM_INOPT_BUFFER] == SM_INRULE_FORCE && fs->st.inrule.value[SM_INOPT_BUFFER] == 2 &&
              fs->st.inrule.mode[SM_INOPT_SENS] == SM_INRULE_DEFAULT && fs->st.inrule.mode[SM_INOPT_UCF] == SM_INRULE_CHOOSE,
          "the host's rule is the room's; the guest's frame changed nothing");
    check(fsession_inrule_sets(fs, SM_INOPT_BUFFER) && fsession_inrule_sets(fs, SM_INOPT_SENS) && !fsession_inrule_sets(fs, SM_INOPT_TAP_JUMP),
          "\"set by room\": the buffer and the sensitivity only");

    // three players on the select screen (P3 a CPU), as the app's quick match sets them, and the descriptor
    MenuState *m = &fs->st.menus;
    s32 cell = session_cell_find_in(&s_content, "mario", MGAME_SSB64), cell2 = session_cell_find_in(&s_content, "fox", MGAME_SSB64);
    for (s32 i = 0; i < 3; i++) m->active[i] = m->ready[i] = 1, m->pick[i] = (s16)(i == 1 ? cell2 : cell), m->game[i] = MGAME_SSB64;
    m->cpu |= 1u << 2;
    m->cpu_level[2] = 3;
    MatchDesc d = fsession_desc_from_menus(fs);
    SmInputOpts e0 = s_want0[MGAME_SSB64], e1 = s_want1[MGAME_SSB64], e2;
    memset(&e2, 0, sizeof e2);
    sm_inopts_apply_rule(&e0, &fs->st.inrule), sm_inopts_apply_rule(&e1, &fs->st.inrule), sm_inopts_apply_rule(&e2, &fs->st.inrule);
    e2.set |= SM_INF_UCF, e2.on &= (u8)~SM_INF_UCF;   // (UCF is always off for a CPU)
    char t0[200], t1[200], t2[200];
    printf("  P1 %s | P2 %s | P3 (CPU) %s\n", sm_inopts_format(&d.slot[0].input, t0, sizeof t0), sm_inopts_format(&d.slot[1].input, t1, sizeof t1),
           sm_inopts_format(&d.slot[2].input, t2, sizeof t2));
    check(d.slot[0].active && same(&d.slot[0].input, &e0) && d.slot[0].input.buffer == 2 && sm_inopts_get(&d.slot[0].input, SM_INOPT_TAP_JUMP) == SM_INV_OFF,
          "P1's slot: its SSB64 options (not its other games'), the room's forced buffer over its own");
    check(same(&d.slot[1].input, &e1) && d.slot[1].input.sens == 0 && d.slot[1].input.cstick == SM_CSTICK_SMASH && sm_inopts_get(&d.slot[1].input, SM_INOPT_HOLD_BUFFER) == SM_INV_OFF,
          "P2's slot: its own, the room's DEFAULT sensitivity over its choice");
    check(mslot_cpu(&d.slot[2]) && same(&d.slot[2].input, &e2), "the CPU's slot: the game's defaults under the room's rules, UCF off");
    check(!d.slot[3].active && sm_inopts_is_default(&d.slot[3].input), "an empty slot's options are zero");

    // the match binds them
    fsession_start_loading(fs, &d);
    for (s32 t = 0; t < 600 && fs->st.phase != SESSION_MATCH; t++) {
        PadFrame in[SESSION_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        local_step(fs, in, NULL);
    }
    check(fs->st.phase == SESSION_MATCH, "the match began");
    bool bound = true;
    for (s32 p = 0; p < SM_MAX_PORTS; p++) bound &= same(&fs->sim.input_opts[p], &fs->st.desc.slot[p].input);
    check(bound, "the Sim holds each port's slot options");
    const Entity *f0 = player_active_c(&fs->sim.world, 0), *f1 = player_active_c(&fs->sim.world, 1);
    check(f0 && f1 && same(sm_entity_input_opts(&fs->sim.world, f0), &e0) && same(sm_entity_input_opts(&fs->sim.world, f1), &e1),
          "each fighter reads its player's (sm_entity_input_opts)");
    for (s32 t = 0; t < 60; t++) {
        PadFrame in[SESSION_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        in[0].sx = (s8)(t % 40 < 20 ? 80 : -80);
        local_step(fs, in, NULL);
    }
    // the C-stick through each port's options (the Sim passes its port's to input_from_pad): P1's off, P2's smash (passed on)
    u32 seen0 = 0, seen1 = 0;
    for (s32 t = 0; t < 600 && fs->sim.world.game_status == SM_GS_COUNTDOWN; t++) {   // (the countdown holds the pads neutral)
        PadFrame in[SESSION_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        local_step(fs, in, NULL);
    }
    for (s32 t = 0; t < 40; t++) {
        PadFrame in[SESSION_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        in[0].cx = in[1].cx = (s8)(t % 8 < 4 ? 127 : 0);
        local_step(fs, in, NULL);
        seen0 |= cbtns(fs, 0), seen1 |= cbtns(fs, 1);
    }
    check(!seen0 && seen1 == CSMASH, "the same C-stick on both ports: P1's (off) ignored, P2's (smash) passed on for the C-stick smash");

    // the snapshot a spectator gets
    size_t n = fsession_state_size();
    u8 *buf = malloc(n);
    fsession_save(fs, buf);
    FSession *g = calloc(1, sizeof *g);
    fsession_init(g, &s_content, (FSessionAssets){ get_assets, &s_cache }, 1);
    fsession_load(g, buf);
    check(!memcmp(&g->st.desc, &fs->st.desc, sizeof fs->st.desc) && fsession_checksum(g) == fsession_checksum(fs),
          "saved and loaded: the same descriptor, slot options included, and the same checksum");
    check(!memcmp(g->st.inopts, fs->st.inopts, sizeof fs->st.inopts) && !memcmp(&g->st.inrule, &fs->st.inrule, sizeof fs->st.inrule),
          "...and the same staged options and room rules");
    free(buf);
    fsession_free(fs), fsession_free(g);
    free(fs), free(g);

    // with every option at its default: zero options, as before
    FSession *z = calloc(1, sizeof *z);
    fsession_init(z, &s_content, (FSessionAssets){ get_assets, &s_cache }, 0x1234567u);
    for (s32 i = 0; i < 2; i++) z->st.menus.active[i] = z->st.menus.ready[i] = 1, z->st.menus.pick[i] = (s16)cell, z->st.menus.game[i] = MGAME_SSB64;
    MatchDesc zd = fsession_desc_from_menus(z);
    SmInputOpts zero[MGAME_COUNT];
    memset(zero, 0, sizeof zero);
    PadFrame zf;
    check(sm_inopts_is_default(&zd.slot[0].input) && sm_inopts_is_default(&zd.slot[1].input), "no options given: the slots' are all zero");
    check(!fsession_opts_frame(z, 0, zero, NULL, &zf) && !fsession_inrule_frame(z, &z->st.inrule, NULL, &zf), "...and nothing to stamp");
    fsession_free(z);
    free(z);
}

// A whole local session played by two bots, every option and rule carried by system frames inside it, recorded as a replay and
// verified from tick 0 (replay_verify: every tick's checksum).
static void run_replay(void)
{
    printf("P: a local session played by bots, recorded and replayed from tick 0\n");
    local_wants();
    FSession *fs = calloc(1, sizeof *fs);
    fsession_init(fs, &s_content, (FSessionAssets){ get_assets, &s_cache }, 0x7654321u);
    fsession_set_room(fs, 0);
    ReplayWriter rw;
    memset(&rw, 0, sizeof rw);
    ReplayHeader rh = { .lanes = SESSION_MAX_PLAYERS, .seed = 0x7654321u, .build_id = NETPLAY_BUILD_ID, .tick0_checksum = fsession_checksum(fs),
                        .start_tick = fs->st.tick, .desc_len = 4, .desc = (const u8 *)"test" };
    check(replay_begin(&rw, &rh, NULL), "a replay writer (memory)");
    Bot bots[2];
    for (s32 i = 0; i < 2; i++) {
        bot_init(&bots[i], i);
        bots[i].rounds = 1;
        bots[i].match_ticks = 600;
        bots[i].fighter = i ? "fox" : "mario";
    }
    FsOptStamp st[3];
    memset(st, 0, sizeof st);
    MatchDesc seen;
    bool matched = false;
    u32 cseen[2] = { 0, 0 };
    for (s32 t = 0; t < 6000 && !(matched && fs->st.phase == SESSION_CSS); t++) {
        PadFrame in[SESSION_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        for (s32 i = 0; i < 2; i++) {
            in[i] = bot_pad(&bots[i], fs);
            if (fs->st.phase == SESSION_MATCH && t % 16 < 3) in[i].cx = 127;   // (the C-stick, through each port's options)
            pad_sanitize(&in[i]);
        }
        owed_frames(fs, st, in);
        local_step(fs, in, &rw);
        if (fs->st.phase == SESSION_MATCH && !matched) seen = fs->st.desc, matched = true;
        if (fs->st.phase == SESSION_MATCH) cseen[0] |= cbtns(fs, 0), cseen[1] |= cbtns(fs, 1);
    }
    check(matched, "the bots played a match");
    check(!(cseen[0] & (SM_BTN_CR | CSMASH)) && (cseen[1] & CSMASH) && !(cseen[1] & SM_BTN_CR),
          "the C-stick in the bots' play: P1's (off) ignored, P2's (smash) passed on (each port's options in input_from_pad)");
    SmInputOpts e0 = s_want0[MGAME_SSB64], e1 = s_want1[MGAME_SSB64];
    sm_inopts_apply_rule(&e0, &s_rule), sm_inopts_apply_rule(&e1, &s_rule);
    check(matched && same(&seen.slot[0].input, &e0) && same(&seen.slot[1].input, &e1), "its descriptor: each player's SSB64 options under the room's rules");
    replay_end(&rw);
    ReplayHeader ph;
    size_t off = 0;
    check(replay_parse_header(rw.data, rw.len, &ph, &off) && ph.ticks == fs->st.tick, "the replay's header parses and counts every tick");
    FSession *r = calloc(1, sizeof *r);
    SessionSimIface iface = fsession_iface();
    u8 *scratch = malloc(iface.state_size);
    ReplayResult res = replay_verify(rw.data, rw.len, &iface, r, scratch, rebuild, NULL);
    printf("  replay: %s, %llu ticks\n", replay_status_name(res.status), (unsigned long long)res.ticks_replayed);
    check(res.status == REPLAY_OK && res.ticks_replayed == ph.ticks, "replayed from tick 0: every tick's checksum matches");
    check(!memcmp(&r->st.desc, &fs->st.desc, sizeof fs->st.desc), "...and the replayed descriptor is the same, slot options included");
    free(scratch);
    fsession_free(fs), fsession_free(r);
    free(fs), free(r);
    replay_free(&rw);
}

// --- N, R: netplay ---------------------------------------------------------------------------------------------------------

typedef struct Mail { s32 len; u8 buf[NET_MAX_PACKET]; } Mail;
typedef struct Mach {
    Netplay *np;
    Bot bot;
    s32 bot_stream;
    Mail *box;
    u32 nbox, capbox;
    u64 sums[SUMS];
    bool have[SUMS];
    bool in_match;          // seen a match
    MatchDesc desc;         // its descriptor, as this machine's session had it
    SmInputOpts bound[SM_MAX_PORTS];   // the Sim's options in it
    u32 match_ticks;
    u32 cseen[2];           // what the C-stick left in P1's and P2's fighters' raw input in it (cbtns)
} Mach;

static Mach s_m[MACH];
// J: the lock-in run's hooks in mach_frame (off in N and R)
static struct {
    bool on, set, seen_pending, started, held;
    SmInputOpts b[MGAME_COUNT];
} s_lk;
static u64 s_now;
static char s_root[200];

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

static void mach_new_as(s32 i, s32 me, u8 streams, u64 seed)
{
    Mach *m = &s_m[i];
    memset(m, 0, sizeof *m);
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
    char err[256];
    m->bot_stream = -2;
    m->np = netplay_create(&c, err, sizeof err);
    if (!m->np) {
        printf("  netplay_create: %s\n", err);
        s_fail++;
    }
}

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
            m->bot.match_ticks = 900;
            m->bot_stream = np->me;
        }
        pad = bot_pad(&m->bot, fs);
        if (fs->st.phase == SESSION_MATCH && fs->st.tick % 16 < 3) pad.cx = 127;   // (the C-stick, through each port's options)
    }
    if (s_lk.on && fs && fs->st.phase == SESSION_CSS && fs->st.match_count == 0 && np->me >= 0) {
        const MenuState *mm = &fs->st.menus;
        if (np->me == 1 && !s_lk.set && mm->css_phase == CSS_READY) netplay_set_input_opts(np, s_lk.b), s_lk.set = true;   // (locked in: the profile changes)
        if (np->me == 0) {   // START only once the guest's options are seen arriving, then at once (inside the window)
            s_lk.seen_pending |= (fs->st.room.opts_pending & 2u) != 0;
            pad.buttons &= (u16)~PAD_START;
            if (s_lk.seen_pending && mm->css_phase == CSS_READY && !(m->bot.frame & 1u)) pad.buttons |= PAD_START, s_lk.started = true;
            if (mm->css_phase == CSS_START && fsession_opts_pending(fs)) s_lk.held = true;
        }
    }
    if (fs && fs->st.phase == SESSION_MATCH && fs->st.timer == 0) {
        if (!m->in_match) m->desc = fs->st.desc;
        m->in_match = true;
        memcpy(m->bound, fs->sim.input_opts, sizeof m->bound);
        m->cseen[0] |= cbtns(fs, 0), m->cseen[1] |= cbtns(fs, 1);
        m->match_ticks++;
    }
    netplay_frame(np, &pad, true, s_now);
}

static void run_free(void)
{
    for (s32 i = 0; i < MACH; i++) {
        if (s_m[i].np) netplay_destroy(s_m[i].np);
        free(s_m[i].box);
        memset(&s_m[i], 0, sizeof s_m[i]);
    }
}

static u64 compare_sums(s32 a, s32 b, u64 from)
{
    u64 n = 0;
    for (u64 t = from ? from : 1; t < SUMS; t++)
        if (s_m[a].have[t] && s_m[b].have[t]) {
            if (s_m[a].sums[t] != s_m[b].sums[t]) {
                printf("  checksums differ at tick %llu\n", (unsigned long long)t);
                return 0;
            }
            n++;
        }
    return n;
}

static void run_net(bool rules)
{
    printf(rules ? "R: two peers under the host's forced room rules, and a spectator joining mid-match\n"
                 : "N: two peers, each player's options arrive at both identically\n");
    s_now = 1000;
    mach_new_as(0, 0, 2, 0x5eedB02ull);
    mach_new_as(1, 1, 2, 0x5eedB02ull);
    SmInputOpts a[MGAME_COUNT], b[MGAME_COUNT];
    for (s32 g = 0; g < MGAME_COUNT; g++) a[g] = opts("buffer=5"), b[g] = opts("ucf=on");
    a[MGAME_SSB64] = opts("tapjump=off,cstick=smash,buffer=3,layout=gamecube,delay=4");   // (each with an input delay of its own: the
    b[MGAME_SSB64] = opts("hold=off,cstick_hold=on,sensitivity=low,cstick=off,delay=7");   //  rollbacks resimulate the delay lines)
    check(netplay_set_input_opts(s_m[0].np, a) && netplay_set_input_opts(s_m[1].np, b), "each machine's player's options given to its driver");
    SmInputRule rule;
    sm_inrule_init(&rule, SM_INRULE_CHOOSE);
    sm_inrule_parse(&rule, "buffer=force:1,hold=default,sensitivity=force:medium", NULL, 0);
    if (rules) {
        check(netplay_set_input_rule(s_m[0].np, &rule), "the host's room rules given to its driver");
        netplay_set_input_rule(s_m[1].np, &rule);   // (a guest's are never stamped)
    }
    bool spawned = false, done = false, failed = false;
    u64 watch_from = 0;
    SmInputOpts spec_bound[SM_MAX_PORTS];
    MatchDesc spec_desc;
    bool spec_match = false;
    memset(&spec_desc, 0, sizeof spec_desc);
    for (u32 f = 0; f < MAX_FRAMES && !done && !failed; f++) {
        s_now += f % 3 == 0 ? 17 : 16;
        for (s32 i = 0; i < MACH; i++) mach_frame(&s_m[i]);
        Netplay *h = s_m[0].np, *p = s_m[1].np;
        failed = h->phase == NP_FAILED || p->phase == NP_FAILED || h->phase == NP_CLOSED || p->phase == NP_CLOSED;
        FSession *hfs = netplay_fsession(h), *pfs = netplay_fsession(p);
        if (rules && !spawned && hfs && hfs->st.phase == SESSION_MATCH && h->s->tick > hfs->st.phase_tick + 240) {
            mach_new_as(2, -1, 0, 0);
            spawned = true;
        }
        Netplay *sp = s_m[2].np;
        if (sp && !watch_from && sp->phase == NP_PLAYING) watch_from = sp->last_confirmed_tick;
        FSession *sfs = sp ? netplay_fsession(sp) : NULL;
        if (sfs && sfs->st.phase == SESSION_MATCH && sfs->st.timer == 0) {
            spec_desc = sfs->st.desc;
            memcpy(spec_bound, sfs->sim.input_opts, sizeof spec_bound);
            spec_match = true;
        }
        if (hfs && pfs && hfs->st.match_count >= 1 && hfs->st.phase == SESSION_CSS && pfs->st.phase == SESSION_CSS && h->last_confirmed_tick + 4 >= h->s->tick &&
            (!rules || (sp && sp->phase == NP_PLAYING && sfs && sfs->st.phase == SESSION_CSS)))
            done = true;
    }
    check(!failed && done, "the room played a match");
    printf("  statuses: \"%s\" | \"%s\"\n", s_m[0].np->status, s_m[1].np->status);
    SmInputOpts e0 = a[MGAME_SSB64], e1 = b[MGAME_SSB64];
    if (rules) sm_inopts_apply_rule(&e0, &rule), sm_inopts_apply_rule(&e1, &rule);
    char t0[200], t1[200];
    printf("  host's descriptor: P1 %s | P2 %s\n", sm_inopts_format(&s_m[0].desc.slot[0].input, t0, sizeof t0),
           sm_inopts_format(&s_m[0].desc.slot[1].input, t1, sizeof t1));
    check(s_m[0].in_match && s_m[1].in_match, "both stepped the match");
    check(same(&s_m[0].desc.slot[0].input, &e0) && same(&s_m[0].desc.slot[1].input, &e1),
          rules ? "the host's descriptor: each player's SSB64 options under the room's rules" : "the host's descriptor: each player's SSB64 options");
    check(!memcmp(&s_m[0].desc, &s_m[1].desc, sizeof s_m[0].desc), "the guest's descriptor is the same bytes");
    check(same(&s_m[0].bound[0], &e0) && same(&s_m[0].bound[1], &e1) && same(&s_m[1].bound[0], &e0) && same(&s_m[1].bound[1], &e1),
          "both Sims bound the same options per port");
    check((s_m[0].cseen[0] & CSMASH) && !(s_m[0].cseen[1] & (SM_BTN_CR | CSMASH)) && (s_m[1].cseen[0] & CSMASH) && !(s_m[1].cseen[1] & (SM_BTN_CR | CSMASH)),
          "on both peers the C-stick in the bots' play: P1's (smash) passed on, P2's (off) ignored");
    if (rules)
        check(e0.buffer == 1 && e1.buffer == 1 && e0.sens == SM_SENS_MEDIUM && e1.sens == SM_SENS_MEDIUM &&
                  sm_inopts_get(&e1, SM_INOPT_HOLD_BUFFER) == 0 && sm_inopts_get(&e0, SM_INOPT_TAP_JUMP) == SM_INV_OFF &&
                  sm_inopts_get(&e1, SM_INOPT_CSTICK_HOLD) == SM_INV_ON,
              "forced: buffer 1 and medium sensitivity for both; P2's hold buffer back to the game's; what the room leaves alone stays");
    u64 n = compare_sums(0, 1, 0);
    check(n > 300, "every confirmed checksum agrees");
    printf("  compared %llu ticks\n", (unsigned long long)n);
    check(!s_m[0].np->st.desynced && !s_m[1].np->st.desynced, "no desync latched");
    if (rules) {
        Netplay *sp = s_m[2].np;
        check(sp && sp->phase == NP_PLAYING && spec_match, "the spectator caught up mid-match and stepped it");
        check(!memcmp(&spec_desc, &s_m[0].desc, sizeof spec_desc), "its descriptor is the host's, slot options included");
        check(same(&spec_bound[0], &e0) && same(&spec_bound[1], &e1), "its Sim bound the same options per port");
        u64 sn = compare_sums(0, 2, watch_from);
        check(sp && sp->w.checked > 100 && sp->w.mismatches == 0 && sn > 100, "its checks against the feed and the host's checksums all pass");
    }
    run_free();
}

// --- K, J: lock-in timing ----------------------------------------------------------------------------------------------------

static void run_lockin_local(void)
{
    printf("K: a local session: P2's profile changes on the tick P1 presses START, both locked in\n");
    SmInputOpts want1[MGAME_COUNT];
    for (s32 g = 0; g < MGAME_COUNT; g++) want1[g] = opts("tapjump=off,buffer=6");
    want1[MGAME_SSB64] = opts("tapjump=off,cstick=smash,cstick_hold=on,sensitivity=low,layout=n64");
    SmInputOpts none[MGAME_COUNT];
    memset(none, 0, sizeof none);
    s32 cell = session_cell_find_in(&s_content, "mario", MGAME_SSB64), cell2 = session_cell_find_in(&s_content, "fox", MGAME_SSB64);
    for (s32 pass = 0; pass < 2; pass++) {   // 0: START waits for the options; 1: an unlock during the hold cancels it
        FSession *fs = calloc(1, sizeof *fs);
        fsession_init(fs, &s_content, (FSessionAssets){ get_assets, &s_cache }, 0x2468ACEu);
        fsession_set_room(fs, 0);
        MenuState *m = &fs->st.menus;
        for (s32 i = 0; i < 2; i++) m->active[i] = m->ready[i] = 1, m->pick[i] = (s16)(i ? cell2 : cell), m->game[i] = MGAME_SSB64;
        PadFrame in[SESSION_MAX_PLAYERS];
        for (s32 t = 0; t < 3; t++) memset(in, 0, sizeof in), local_step(fs, in, NULL);   // (the select screen settles: READY)
        check(m->css_phase == CSS_READY, "both locked in: READY");
        FsOptStamp st;
        memset(&st, 0, sizeof st);
        const u64 t0 = fs->st.tick;
        u64 opened = 0, pieces = 0;
        bool pending_at_start = false, cancelled = false;
        for (s32 t = 0; t < 40 && fs->st.phase == SESSION_CSS; t++) {
            memset(in, 0, sizeof in);
            PadFrame f;
            if (fsession_opts_frame(fs, 1, want1, &st, &f)) in[1] = f, pieces++;   // (P2's stream: its new profile, a piece a tick)
            if (t == 0) in[0].buttons = PAD_START;                                   // (P1: START on the same tick)
            if (pass == 1 && t == 3) m->ready[1] = 0;                                // (P2 unlocks while START waits)
            local_step(fs, in, NULL);
            if (t == 0) pending_at_start = fsession_opts_pending(fs) && m->css_phase == CSS_START;
            if (pass == 1 && t >= 3 && m->css_phase == CSS_SELECT) cancelled = true;
            if (fs->st.phase != SESSION_CSS) opened = fs->st.tick;
        }
        if (pass == 0) {
            printf("  START on tick %llu, %llu pieces, the stage select on tick %llu\n", (unsigned long long)t0, (unsigned long long)pieces,
                   (unsigned long long)opened);
            check(pending_at_start, "START on the change's first tick: held (P2's options pending)");
            check(opened > t0 + 1 && opened == t0 + pieces, "the stage select opened on the tick the last piece landed");
            check(!fs->st.room.opts_pending, "nothing pending after");
            check(fs->st.phase == SESSION_STAGE && same(&fs->st.desc.slot[1].input, &want1[MGAME_SSB64]),
                  "the descriptor holds all of P2's new SSB64 options");
            check(sm_inopts_is_default(&fs->st.desc.slot[0].input), "P1's are untouched (the game's defaults)");
        } else {
            check(pending_at_start && cancelled && fs->st.phase == SESSION_CSS && !opened, "an unlock during the hold cancels START");
        }
        fsession_free(fs);
        free(fs);
    }
    // a stream marked pending whose state already holds everything (its last piece went out marked "more": netplay's lag)
    // owes a done frame, which clears the mark
    FSession *fs = calloc(1, sizeof *fs);
    fsession_init(fs, &s_content, (FSessionAssets){ get_assets, &s_cache }, 0x13579u);
    fsession_set_room(fs, 0);
    fs->st.room.opts_pending = 2u;
    PadFrame f, in[SESSION_MAX_PLAYERS];
    memset(in, 0, sizeof in);
    check(fsession_opts_frame(fs, 1, none, NULL, &f) && (u8)f.cy == FS_OPT_DONE, "a stale pending mark: the stream owes a done frame");
    in[1] = f;
    local_step(fs, in, NULL);
    check(!fs->st.room.opts_pending && !fsession_opts_frame(fs, 1, none, NULL, &f), "...which clears it, and nothing more is owed");
    fsession_free(fs);
    free(fs);
}

static void run_lockin_net(void)
{
    printf("J: two peers: the guest's profile changes once both are locked in, the host's START lands while it arrives\n");
    s_now = 1000;
    memset(&s_lk, 0, sizeof s_lk);
    s_lk.on = true;
    for (s32 g = 0; g < MGAME_COUNT; g++) s_lk.b[g] = opts("buffer=9");
    s_lk.b[MGAME_SSB64] = opts("tapjump=off,cstick=smash,cstick_hold=on,sensitivity=high,layout=gamecube");
    mach_new_as(0, 0, 2, 0x5eedC03ull);
    mach_new_as(1, 1, 2, 0x5eedC03ull);
    bool done = false, failed = false;
    for (u32 f = 0; f < MAX_FRAMES && !done && !failed; f++) {
        s_now += f % 3 == 0 ? 17 : 16;
        for (s32 i = 0; i < 2; i++) mach_frame(&s_m[i]);
        Netplay *h = s_m[0].np, *p = s_m[1].np;
        failed = h->phase == NP_FAILED || p->phase == NP_FAILED || h->phase == NP_CLOSED || p->phase == NP_CLOSED;
        FSession *hfs = netplay_fsession(h), *pfs = netplay_fsession(p);
        if (hfs && pfs && hfs->st.match_count >= 1 && hfs->st.phase == SESSION_CSS && pfs->st.phase == SESSION_CSS && h->last_confirmed_tick + 4 >= h->s->tick)
            done = true;
    }
    s_lk.on = false;
    check(!failed && done, "the room played a match");
    printf("  guest's change made: %d, seen arriving by the host: %d, START pressed: %d, START held for it: %d\n", s_lk.set, s_lk.seen_pending,
           s_lk.started, s_lk.held);
    check(s_lk.set && s_lk.seen_pending && s_lk.started, "the guest changed its profile locked in; the host pressed START as it arrived");
    check(s_lk.held, "the host's session held START while the guest's options were pending");
    const SmInputOpts e1 = s_lk.b[MGAME_SSB64];
    char t1[200];
    printf("  host's descriptor: P2 %s\n", sm_inopts_format(&s_m[0].desc.slot[1].input, t1, sizeof t1));
    check(same(&s_m[0].desc.slot[1].input, &e1) && same(&s_m[0].bound[1], &e1), "the host's descriptor and Sim: all of the guest's new options");
    check(!memcmp(&s_m[0].desc, &s_m[1].desc, sizeof s_m[0].desc) && same(&s_m[1].bound[1], &e1), "the guest's: the same bytes");
    u64 n = compare_sums(0, 1, 0);
    check(n > 300 && !s_m[0].np->st.desynced && !s_m[1].np->st.desynced, "every confirmed checksum agrees, no desync");
    run_free();
}

// --- B: a pack's controller rules over a slot (no game data) ------------------------------------------------------------------

static MatchSlot slot_of(s32 game, const char *opts_text, bool cpu)
{
    MatchSlot sl;
    memset(&sl, 0, sizeof sl);
    sl.active = 1, sl.game = (u8)game;
    if (cpu) sl.flags = MSLOT_CPU;
    else sl.input = opts(opts_text);
    return sl;
}

// The buffer a slot binds: the room's rule `rule` (NULL: players choose) over its options, then the pack.
static s32 bound_buffer(MatchSlot sl, const char *rule, const SmPack *pack)
{
    SmInputRule r;
    sm_inrule_init(&r, SM_INRULE_CHOOSE);
    char err[200];
    if (rule && sm_inrule_parse(&r, rule, err, sizeof err)) printf("  (bad test rule %s: %s)\n", rule, err);
    fsession_slot_apply_inrule(&sl, &r);
    fsession_slot_apply_pack(&sl, pack);
    MatchSlot again = sl;
    fsession_slot_apply_pack(&again, pack);
    return memcmp(&again, &sl, sizeof sl) ? -100 : (s32)sl.input.buffer;   // (applying it twice must give the same)
}

static void run_pack(void)
{
    printf("B: a pack's controller rules over the players' buffer (no game data)\n");
    brawl_tune_register();   // (pm_lite.toml's fighter keys)
    SmPack pml, plain;
    memset(&pml, 0, sizeof pml), memset(&plain, 0, sizeof plain);
    char err[300];
    FILE *f = fopen(SM_SOURCE_DIR "/data/packs/pm_lite.toml", "rb");
    static char text[1 << 20];
    size_t len = f ? fread(text, 1, sizeof text - 1, f) : 0;
    if (f) fclose(f);
    check(len && sm_pack_parse(&pml, text, len, err, sizeof err) == 0 && pml.controls == SM_INOPT_BIT(SM_INOPT_BUFFER) && pml.skipped == 0,
          "pm_lite.toml: [controls] takes the buffer over");
    const char *plain_text = "version = 1\n[values]\n\"rule.trip.chance@brawl\" = 0\n";
    check(sm_pack_parse(&plain, plain_text, strlen(plain_text), err, sizeof err) == 0 && !plain.controls, "a pack without [controls]");

    const MatchSlot human = slot_of(MGAME_BRAWL, "buffer=7", false);
    check(bound_buffer(human, NULL, NULL) == 7, "no pack: BUFFER FRAMES (7)");
    check(bound_buffer(human, NULL, &plain) == 7, "a pack without [controls]: BUFFER FRAMES (7)");
    check(bound_buffer(human, NULL, &pml) == 1, "pm_lite, BUFFER IN A PACK at its default (OFF): 1, no buffer");
    check(bound_buffer(slot_of(MGAME_BRAWL, "buffer=7,pack_buffer=game", false), NULL, &pml) == 0, "pm_lite, THE GAME'S OWN: 0 (Brawl's log)");
    check(bound_buffer(slot_of(MGAME_BRAWL, "buffer=7,pack_buffer=4", false), NULL, &pml) == 4, "pm_lite, 4 FRAMES: 4");
    check(bound_buffer(slot_of(MGAME_BRAWL, "pack_buffer=4", false), NULL, &plain) == 0, "a pack without [controls]: the buffer in a pack unread");
    check(bound_buffer(human, "buffer=force:3", &pml) == 3, "a room forcing buffer 3 wins over pm_lite");
    check(bound_buffer(slot_of(MGAME_BRAWL, "pack_buffer=4", false), "buffer=default", &pml) == 0, "a room's game default wins over pm_lite: 0");
    check(bound_buffer(slot_of(MGAME_BRAWL, "pack_buffer=4", false), "buffer=force:0", &pml) == 0, "a room forcing buffer 0 (the game's own) too");
    check(bound_buffer(slot_of(MGAME_BRAWL, NULL, true), NULL, &pml) == 1, "a CPU under pm_lite: OFF (its defaults), 1");
    check(bound_buffer(slot_of(MGAME_ULTIMATE, "buffer=7", false), NULL, &pml) == 7, "another game's fighter under pm_lite keeps its BUFFER FRAMES");
    MatchSlot idle;
    memset(&idle, 0, sizeof idle);
    fsession_slot_apply_pack(&idle, &pml);
    check(sm_inopts_is_default(&idle.input), "an inactive slot stays zero");

    // the hash, and the pack as a room sends it
    SmPack bare;
    memset(&bare, 0, sizeof bare);
    check(sm_pack_copy(&bare, &pml), "copy");
    bare.controls = 0;
    check(sm_pack_hash(&bare) != sm_pack_hash(&pml), "pm_lite's hash covers its [controls]");
    static char out[1 << 20];
    const size_t olen = sm_pack_write(&pml, out, sizeof out);
    char dir[] = "/tmp/sm_inopts_pack_XXXXXX";
    SmPack got;
    memset(&got, 0, sizeof got);
    if (mkdtemp(dir)) {
        check(!packlib_cache_received(dir, (const u8 *)out, olen, sm_pack_hash(&bare), NULL, err, sizeof err),
              "received against the hash without [controls]: refused");
        check(packlib_cache_received(dir, (const u8 *)out, olen, sm_pack_hash(&pml), &got, err, sizeof err) && got.controls == pml.controls &&
                  sm_pack_hash(&got) == sm_pack_hash(&pml),
              "written, sent and received against its hash: [controls] kept, the same hash");
        char cmd[200];
        snprintf(cmd, sizeof cmd, "rm -rf '%s'", dir);
        if (system(cmd) != 0) printf("  (could not remove %s)\n", dir);
    } else check(false, "a temporary folder");
    sm_pack_free(&got);
    sm_pack_free(&bare);
    sm_pack_free(&plain);
    sm_pack_free(&pml);
}

int main(int argc, char **argv)
{
    run_pack();
    const char *rom = SM_IMAGE_SSB64();
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--rom") && i + 1 < argc) rom = argv[++i];
    char err[256];
    if (ssb64_rom_open(rom, err, sizeof err)) {
        printf("SKIP the session parts: %s\n", err);
        printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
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
    (void)s_root;
    run_unit();
    run_local();
    run_replay();
    run_net(false);
    run_net(true);
    run_lockin_local();
    run_lockin_net();
    asset_cache_free(&s_cache);
    printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
    return s_fail != 0;
}
