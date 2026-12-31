// brawl_probe.c — Super Smash Bros. Brawl (NTSC-U 1.02, RSBE01 rev 2) probe for Dolphin.
//
// There is no Brawl decomp. Addresses come from the Brawl function map and BrawlHeaders
// (brawl_layout.py → brawl_layout.h); structure offsets were read off the game's own accessors
// (see the comments there). Fields whose meaning isn't pinned down are left out or put under x.
//
// Match setup (no savestate, no menus driven by the script):
//  1. Boot runs normally. A fresh NAND has no Brawl save, so scBoot asks whether to create one;
//     until step 2 the probe presses A every 6 pad reads (written into the PADStatus buffer right
//     after PADRead in gfPadSystem::updateLowGC), which answers that prompt.
//  2. After the boot sequences, sqPrizeCheck asks for sqTitle next; the probe swaps the name for
//     sqVsMelee (gfSceneManager::setNextSequence). No title screen or main menu.
//  3. sqVsMelee's own state machine loads the character select scene (and with it the modules
//     and memory layout the match needs). 30 scene frames after it starts, the probe ends it with
//     result 1 (gfSceneManager result/step fields, as a scene ends itself).
//  4. At the next sqVsMelee::setNext dispatch (state 6, "go to stage select"), the probe writes
//     the scripted fighters into GameGlobal's character-select data and the stage into its
//     stage-select data, and moves the sequence to state 7 with result 1: the game's own
//     setupMelee builds gmGlobalModeMelee from them, then the sequence changes memory layout
//     and starts scMelee.
//  5. When setupMelee returns, the probe sets stock rules (3 stocks), item frequency None and
//     every item switch off in gmGlobalModeMelee, gives player i controller i (m_controllerNo,
//     which scMelee turns into the ipPadConfig pad assignment; the CSS would set it when a
//     controller joins), and seeds g_mtRand (script "seed", default 1).
//
// Project+ (no route boots it since run_probe.py's --variant pplus left, 2026-12-08; kept until decided): P+'s launcher DOL starts the
// disc, so Dolphin opens this module at ES_DIVerify, before main.dol is in memory: the code-derived hook
// points are then rev 2 constants, checked against the code at the first updateGame (s_late_open). P+
// boots straight into sqVsMelee (no sqTitle to redirect, no save prompt: the run brings P+'s save), and
// its "Controller Input Lag Fix" makes the fighters read the pads PADRead returned this frame, so the
// script is written there (s_low_pads) as well as into the queue rows. Everything else is unchanged.
//
// Per tick: gfPadSystem::updateGame runs once per game frame before any task (it feeds ipSwitch
// and the fighters' controllers). At its entry the probe logs the state the previous tick left;
// right after its gfPadStatusQueue::pop the probe overwrites the popped row with this tick's
// scripted raw pad data (and forces the pop to succeed), so the game's own gfPadStatus::update,
// ipSwitch and soController processing run on exactly these values this tick.
//
// Script extensions (TRACE.md §1): "percent <port> <value> [<tick>]" writes ftOwner's damage and the
// damage module's soDamage[0].m_damage (knockback reads the latter); a match-start directive waits
// until the port's fighter exists (port 1 is created ~89 ticks in). "dummy <port>": the port gets a
// neutral pad row every tick, like any unscripted port; every scripted port is a human unless a
// "cpu" line (match options, below) makes it a CPU.
//
// Hits (TRACE.md §2.1; hooks and registers in the "hits" section below). Verified live on the
// tests/brawl/hits_* scenarios:
//  - hitboxes: the attack part array (5 slots) with id, group, bone, size, damage, angle, kbg/bkb/wkb,
//    element, shield damage and flags decoded from soCollisionAttackData. Checked: Marth's jab lists
//    ids 0-2 at 4% 361 50/20 and the tipper id 3 at 6% 70/30; the hit event's attack data sits in the
//    attacker's slot whose id equals the collision log's index; knockback computed from the logged
//    kbg/bkb matches the game's to 1e-8 at 0/50/100/150%.
//  - events: hit (attacker, victim, hitbox, hurtbox, damage incl. the 1.05 freshness bonus, contact
//    point), shield, clank (one per side), grab, damage (knockback, launch speed = kb x 0.03, hitstun =
//    kb x 0.4, launch angle, victim/attacker hitlag; throws marked "source": "throw"), di (stick and
//    the corrected launch vector when hitlag ends; four directions give four vectors).
//  - shield: health (Float_Guard_Shield, 50 max; drops 14.7 x 0.7 on a shield hit); "active" is
//    derived from the status (Guard_On, Guard, Guard_Damage).
//  - body/hurtbox state: 2 = intangible (Fox's spot dodge, frames 2-20), 1 = invincible (Marth's
//    throw, 8 frames of the hit module's timer); hurtbox list with bone, size and bone-local capsule
//    ends (Fox 13 parts, Marth 11), and their world ends (the collision group's clCapsule, cl_shape).
//  - hitbox world positions: the attack part's clSphere this frame and last (pos / pos_prev); the
//    engine reproduces both from the model pose (brawl_hit.c), which checks the decoding.
// Not found or not verified: which hitbox the clank log indexes name (both 0 in the test),
// per-hitbox "already hit" lists, SDI events
// (visible only as the position jump), the stale queue, shield size. Damage events read the victim's
// soDamageLog at the end of the tick, so two hits on one victim in one tick share the last log.
//
// Articles (TRACE.md §2.2, the top-level "items" list; the "articles" section below): every live Weapon
// (a fighter's article: Fox's blaster gun and bullets) from Weapon::activate to Weapon::deactivate, but
// the entrance's wnSimple, with its kind, owner (the team module's owner task: a reflect hands it over),
// status, frame, position, velocity (the enabled energies' sum), lr, life (Int_Life), hitlag and
// hitboxes. Hit, shield and clank events whose attacker is an article name it (attacker_item) and
// credit its owner; Weapon::reflect logs a "reflect" event (the article, its owner before, the
// reflecting fighter). A fighter's reflector sphere is its "reflect" field while a part is on.
//
// Match options (TRACE.md §1): "stocks N" (m_stockCount, default 3), "time M" (m_timeLimitFrames),
// "cpu <port> [<level>]" (m_state 1 and m_cpuRank in the character-select data, no controller),
// "costume <port> <n>" (m_colorFileNo), "items on" (the rules' own items).
//
// Play mode (--play; tools/emu_match.sh, TRACE.md §4): only the boot redirect, the setup hooks and
// gfPadSystem::updateGame (a tick count) are hooked; no trace, no pad rows written, no watchdog once
// set up. --frames T --frames-out DIR saves the first frame presented once tick T is reached
// (on_present; coarser than Melee's XFB-copy pairing, for a look at the match only).
//
// Known gaps: no entrance skip (fighters play Entry during Ready/GO); the ECB is only the raw
// rhombus under x.brawl (no top/bottom/left/right); hitstun only as the raw work variable
// Int_Damage_Reaction_Frame (and "hitstun" in damage events).

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_layout.h"
#include "dlock.h"
#include "dprobe.h"
#include "prcpu.h"

#define MAX_RNG 4096
#define MAX_FT 8
#define PPC_BLR 0x4E800020u
#define OS_MODULE_LIST 0x800030C8u   // __OSModuleInfoList head (Wii/GC OS ABI)
#define SND_PLAY_SE_FN 0x800742B0u    // sndSystem::playSE (BrawlFuncMap)
#define SND_STOP_SE_FN 0x80075F1Cu    // sndSystem::stopSE
#define LWZ_R0_8_R15 0x800F0008u     // sqVsMelee::setNext state switch: lwz r0,8(r15)

enum { RNG_GENERATE, RNG_MT_RANDF, RNG_RANDF, RNG_RANDAF, RNG_RANDI };
static const char *const k_rng_fn[] = { "mtRand::generate", "mtRand::randf", "randf", "randaf", "randi" };
static const uint32_t k_rng_wrapper[][2] = {
    { 0, 0 }, { MT_RAND_RANDF, MT_RAND_RANDF_SIZE }, { MT_RANDF, MT_RANDF_SIZE },
    { MT_RANDAF, MT_RANDAF_SIZE }, { MT_RANDI, MT_RANDI_SIZE },
};

// The code-derived hook points of RSBE01 rev 2's main.dol (what brawl_probe_open finds with
// find_call / find_insns when the DOL is loaded), for a module opened before it is (s_late_open).
#define K_REV2_PADREAD_CALL 0x80029598u   // updateLowGC's bl PADRead
#define K_REV2_POP_CALL     0x8002A59Cu   // updateGame's bl gfPadStatusQueue::pop
#define K_REV2_GEN_BLR      0x8003FAE4u   // mtRand::generate's blr
static const uint32_t k_rev2_wrapper_blr[5] = { 0, 0x8003FB48u, 0x8003FBE4u, 0x8003FC78u, 0x8003FD30u };
static int s_late_open;   // 1 = opened before main.dol was loaded, addresses not checked yet; 2 = checked
// Project+'s "Controller Input Lag Fix [Magus]" (ProjectM/DirectionalInput.asm) makes
// gfPadSystem::getGamePadStatus read the pads updateLowGC just converted (this+0x40) instead of
// the queued ones (this+0x444): scripts are then written at PADRead (s_low_pads).
#define GET_GAME_PAD_STATUS_INDEX_ADD 0x8002AD8Cu   // getGamePadStatus: add r3,r3,r0 (the pad's row)
#define PADSTATUS_SIZE 12u
static int s_low_pads;
static int s_next_event_low;
static long s_padreads, s_padreads_seen;
static script_held s_held_low[SCRIPT_MAX_PORTS];

typedef struct { uint32_t site, stream, raw; uint8_t fn; int32_t max; int is_float; uint32_t ival; float fval; } rng_rec;

static probe_args s_args;
static script s_script;
static FILE *s_out;
static void fxl_finish(void);
static void fxl_scan(long tick);
static FILE *s_fxout;      // effect-spawn probe sidecar (BRAWL_PROBE_FX)
static FILE *s_camout;     // camera probe sidecar (BRAWL_PROBE_CAM)
static int s_fx;           // 0 off, 1 modules, 2 modules + ecMgr
static long s_adv_frames;   // --adventure: the trace rows written (their "frame")
#define FX_TICK (s_setup_done ? s_tick : s_adv_level_on ? s_adv_frames : -1L)   // (the effect rows' tick: an adventure level's is its trace row's)
static int s_ckind[SCRIPT_MAX_PORTS] = { -1, -1, -1, -1 };  // gmCharacterKind
static int s_stkind = -1;
// The Subspace Emissary (--adventure; research/brawl/subspace.md section 18). Read with tools/brawl_lift.py from a match dump (sora_scene and
// sora_melee load at the same places at every boot), not in brawl_layout.py's generated list.
#define GG_ADVENTURE                     0x30u       // g_GameGlobal + 0x30: the adventure's global data (its +0x620: the level id AABBCCDD, which
                                                     // stLoaderStageAdventure::buildFileName 0x8094B0B4 makes the file name /STAGE/ADVENTURE/AABBCC[DD].PAC of)
#define ADV_LEVEL_ID                     0x620u
#define SQ_ADV_SET_NEXT                  0x806E69D8u // sqAdventure::setNext (the sequence's step: its movies, scenes and level from the step index)
#define SQ_ADV_INDEX                     0x10u       // sqAdventure +0x10: the step index (setAdventureCondition 0x806EAD28 reads [tbl[index]])
#define SQ_ADV_LEVEL_TABLE               0x806F9E8Cu // the step table, 8 bytes a step: {pointer to the step's id (a level's AABBCCDD), type}
#define SQ_ADV_STEPS_MAX                 600u        // steps searched (the last levels are past index 256: The Great Maze's 2a000101 / 2a000102 at 394 / 397, Tabuu's 420101 at 406)

static uint32_t s_hooks[128];
static int s_adv_level_on;   // --adventure: the current scene is the level (scMelee)
static int s_adv_jumped;     // --adventure-level: the step index was moved

// Music off (--no-music, play mode only). sndSystem (g_sndSystem, 0x805A01D0; no decomp, found in the map and the code)
// keeps the BGM level as floats: +0x700 the volume the game sets (setBGMVol), +0x704 and +0x714 the BGM share of the
// volume balance (setVolBalance; +0x718 is the SE's), +0x708 a fade factor. Every place that applies the music's volume
// to its nw4r sound handle (BasicSound vtable +0x38, SetVolume(float, frames)) computes
// +0x714 * (+0x704 * (+0x700 * +0x708)) with the same `lfs fD, 0x714(rA)`: setBGMVol, setVolBalance, pause, resume,
// playBGM, startBGM (BGM_VOL_SITES). The hook at each writes 0.0 into [rA+0x714] first, so every volume the music gets
// is 0; sound effects (playSE, their own handles and the SE balance +0x718) are untouched. Presentation only.
static const uint32_t k_bgm_vol_sites[] = { 0x80073F28, 0x8007426C, 0x8007709C, 0x80076F90, 0x80076908, 0x80076B0C };
static uint32_t s_hook_padread, s_hook_pop, s_hook_dispatch, s_hook_setup_ret;
static uint32_t s_gen_blr, s_wrapper_blr[5][4];
static int s_nwrapper_blr[5];
static uint32_t s_r13;
static int s_redirected, s_css_ended, s_sel_written, s_setup_done, s_done;
static long s_css_frames, s_boot_reads, s_pop_writes;
static long s_tick = -1;
static long s_max_ticks;
static int s_next_event;
static script_held s_held[SCRIPT_MAX_PORTS];
static rng_rec s_rng[MAX_RNG];
static int s_nrng, s_rng_dropped;

#define MAX_EVENTS 32
enum { EV_HIT, EV_SHIELD, EV_CLANK, EV_GRAB, EV_DAMAGE, EV_DI, EV_REFLECT };
static const char *const k_ev_type[] = { "hit", "shield", "clank", "grab", "damage", "di", "reflect" };
typedef struct {
    int type, attacker, victim, hitbox, hurtbox, victim_hitbox;
    int attacker_item, victim_item;   // article ids (TRACE.md §2.2), -1 none
    float damage, knockback, pos[3], stick[2], before[2];
    int has_pos, throw_;
    uint32_t log_ci, log_di;
} hit_event;
static hit_event s_events[MAX_EVENTS];
static int s_nevents, s_events_dropped;
static int s_hitstop[SCRIPT_MAX_PORTS];   // setHitStopFrame this tick, -1 = none
static int s_next_percent, s_pct_pending[SCRIPT_MAX_PORTS];
static float s_pct_value[SCRIPT_MAX_PORTS];
static struct { int active; rng_rec r; } s_pending;
static uint32_t s_gen_this;
static int32_t s_randi_max;
static struct { uint32_t fighter; long enter_tick; } s_ft_state[MAX_FT];

// --- helpers ---

static void rstr(uint32_t a, char *buf, int n)
{
    int i = 0;
    for (; a && i < n - 1; i++) {
        buf[i] = (char)mem_r8(a + (uint32_t)i);
        if (!buf[i]) break;
    }
    buf[i] = 0;
}

static int in_ram(uint32_t a) { return (a >= 0x80000000u && a < 0x81800000u) || (a >= 0x90000000u && a < 0x94000000u); }


// Name pointer of a registered scene or sequence, so we can pass the game its own string.
static uint32_t find_named(uint32_t sm, uint32_t list, uint32_t count_off, const char *name)
{
    int n = (int)mem_r32(sm + count_off);
    for (int i = 0; i < n && i < 100; i++) {
        uint32_t obj = mem_r32(sm + list + 4u * (uint32_t)i);
        char buf[64];
        rstr(mem_r32(obj), buf, sizeof buf);
        if (!strcmp(buf, name)) return mem_r32(obj);
    }
    return 0;
}

static uint32_t find_call(uint32_t fn, uint32_t size, uint32_t target)
{
    for (uint32_t a = fn; a < fn + size; a += 4) {
        uint32_t op = mem_r32(a);
        if ((op & 0xFC000003u) == 0x48000001u) {
            int32_t off = (int32_t)(op & 0x03FFFFFCu);
            if (off & 0x02000000) off -= 0x04000000;
            if (a + (uint32_t)off == target) return a;
        }
    }
    return 0;
}

static int find_insns(uint32_t fn, uint32_t size, uint32_t insn, uint32_t *out, int max)
{
    int n = 0;
    for (uint32_t a = fn; a < fn + size && n < max; a += 4)
        if (mem_r32(a) == insn) out[n++] = a;
    return n;
}

// Base address of a loaded REL module's section (OSModuleInfo list).
static uint32_t module_section(uint32_t id, uint32_t section)
{
    for (uint32_t m = mem_r32(OS_MODULE_LIST); in_ram(m); m = mem_r32(m + 4)) {
        if (mem_r32(m) != id) continue;
        if (section >= mem_r32(m + 12)) return 0;
        return mem_r32(mem_r32(m + 16) + 8 * section) & ~1u;
    }
    return 0;
}

static uint32_t ft_manager(void)
{
    uint32_t base = module_section(G_FT_MANAGER_MODULE, G_FT_MANAGER_SECTION);
    return base ? mem_r32(base + G_FT_MANAGER_OFFSET) : 0;
}

// --- match setup ---

static void write_selection(void)
{
    uint32_t gg = mem_r32(G_GAME_GLOBAL);
    uint32_t sel = mem_r32(gg + GG_SEL_CHAR), stg = mem_r32(gg + GG_SEL_STAGE);
    for (int i = 0; i < SCRIPT_MAX_PORTS; i++) {
        uint32_t pl = sel + SEL_CHAR_PLAYERS + (uint32_t)i * PLAYER_INIT_SIZE;
        if (s_ckind[i] < 0) { mem_w8(pl + PID_STATE, 3); continue; }
        int cpu = s_script.cpu_level[i];
        mem_w8(pl + PID_KIND, (uint8_t)s_ckind[i]);
        mem_w8(pl + PID_STATE, cpu ? 1 : 0);        // human / CPU
        if (cpu) mem_w8(pl + PID_CPU_RANK, (uint8_t)cpu);
        mem_w8(pl + PID_COLOR_FILE, (uint8_t)s_script.costume[i]);
        mem_w8(pl + PID_TEAM, (uint8_t)i);
        mem_w8(pl + PID_CONTROLLER, (uint8_t)(cpu ? 0 : i + 1));
        mem_w8(pl + PID_PAD_PLUS_ONE, (uint8_t)(cpu ? 0 : i + 1));
    }
    mem_w16(stg + SEL_STAGE_KIND, (uint16_t)s_stkind);
}

static void patch_rules(void)
{
    uint32_t mm = mem_r32(mem_r32(G_GAME_GLOBAL) + GG_MODE_MELEE);
    uint32_t init = mm + MODE_MELEE_INIT;
    uint8_t b = mem_r8(init + MID_RULE_BYTE);
    mem_w8(init + MID_RULE_BYTE, (uint8_t)((b & 0x1F) | (1u << 5)));   // m_gameRule:3 = Stock
    if (s_script.items_off) {
        mem_w8(init + MID_ITEM_FREQ, 0);                                // Frequency_None
        for (uint32_t i = 0; i < 16; i += 4) mem_w32(init + MID_ITEM_SWITCH + i, s_script.item_switch ? 0xFFFFFFFFu : 0);
    }
    if (s_script.time_min > 0) mem_w32(init + MID_TIME_LIMIT_FRAMES, (uint32_t)s_script.time_min * 3600u);
    for (int i = 0; i < SCRIPT_MAX_PORTS; i++)
        if (s_ckind[i] >= 0)
            mem_w8(mm + MODE_MELEE_PLAYERS + (uint32_t)i * PLAYER_INIT_SIZE + PID_STOCK,
                   (uint8_t)(s_script.stocks ? s_script.stocks : 3));
    mem_w32(G_MT_RAND + 4, s_script.has_seed ? s_script.seed : 1);     // mtRand.m_seed
    // Route pad i to player i. scMelee's stSetBottonConfig assigns pads from these two bytes;
    // the character select screen fills them when a controller joins, which we skip.
    for (int i = 0; i < SCRIPT_MAX_PORTS; i++) {
        if (s_ckind[i] < 0 || s_script.cpu_level[i]) continue;
        uint32_t pl = mm + MODE_MELEE_PLAYERS + (uint32_t)i * PLAYER_INIT_SIZE;
        mem_w8(pl + PID_CONTROLLER, (uint8_t)(i + 1));
        mem_w8(pl + PID_PAD_PLUS_ONE, (uint8_t)(i + 1));
    }
}

// --- pads ---

static uint16_t pad_buttons(const script_held *h)   // PAD_BUTTON_* (gfPadStatus uses the same bits)
{
    uint16_t b = 0;
    if (h) {
        if (h->buttons & SCRIPT_BTN_A) b |= 0x0100;
        if (h->buttons & SCRIPT_BTN_B) b |= 0x0200;
        if (h->buttons & SCRIPT_BTN_X) b |= 0x0400;
        if (h->buttons & SCRIPT_BTN_Y) b |= 0x0800;
        if (h->buttons & SCRIPT_BTN_START) b |= 0x1000;
        if (h->buttons & SCRIPT_BTN_Z) b |= 0x0010;
        if (h->buttons & SCRIPT_BTN_R) b |= 0x0020;
        if (h->buttons & SCRIPT_BTN_L) b |= 0x0040;
        if (h->buttons & SCRIPT_BTN_DUP) b |= 0x0008;
        if (h->buttons & SCRIPT_BTN_DDOWN) b |= 0x0004;
        if (h->buttons & SCRIPT_BTN_DLEFT) b |= 0x0001;
        if (h->buttons & SCRIPT_BTN_DRIGHT) b |= 0x0002;
    }
    return b;
}

// A PADStatus as PADRead returns it (12 bytes: buttons, stick, substick, triggers, analog A/B, error).
// NULL = neutral and connected.
static void write_padstatus(uint32_t st, const script_held *h)
{
    mem_w16(st, pad_buttons(h));
    mem_w8(st + 2, (uint8_t)(h ? h->sx : 0));
    mem_w8(st + 3, (uint8_t)(h ? h->sy : 0));
    mem_w8(st + 4, (uint8_t)(h ? h->cx : 0));
    mem_w8(st + 5, (uint8_t)(h ? h->cy : 0));
    mem_w8(st + 6, h ? h->la : 0);
    mem_w8(st + 7, h ? h->ra : 0);
    mem_w8(st + 8, 0);
    mem_w8(st + 9, 0);
    mem_w8(st + 10, 0);   // PAD_ERR_NONE
}

// A queue row (one of the 8 pads of gfPadStatusQueue's entry): `b` the hardware buttons, NULL sticks = no controller.
static void write_pad_row_raw(uint32_t row, uint16_t b, const int8_t st[4], uint8_t la, uint8_t ra)
{
    for (uint32_t k = 0; k < PAD_STATUS_SIZE; k += 4) mem_w32(row + k, 0);   // floats 0.0, fields 0
    mem_w32(row + PADST_BUTTONS, b);
    mem_w32(row + PADST_BUTTONS2, b);
    if (st) {
        mem_w8(row + PADST_STICK_X, (uint8_t)st[0]);
        mem_w8(row + PADST_STICK_Y, (uint8_t)st[1]);
        mem_w8(row + PADST_SUBSTICK_X, (uint8_t)st[2]);
        mem_w8(row + PADST_SUBSTICK_Y, (uint8_t)st[3]);
        mem_w8(row + PADST_TRIGGER_L, la);
        mem_w8(row + PADST_TRIGGER_R, ra);
        mem_w8(row + PADST_ERR, 0);
    } else {
        mem_w8(row + PADST_ERR, 0xFF);   // PAD_ERR_NO_CONTROLLER
    }
    mem_w32(row + PADST_TYPE, 0);        // GameCube controller
}

static void write_pad_row(uint32_t row, const script_held *h)
{
    const int8_t st[4] = { h ? h->sx : 0, h ? h->sy : 0, h ? h->cx : 0, h ? h->cy : 0 };
    write_pad_row_raw(row, pad_buttons(h), h ? st : NULL, h ? h->la : 0, h ? h->ra : 0);
}

// The tick lock (play mode with --lock-router; dlock.h, docs/PLAYTEST.md §10): this tick's pads from the router, written
// into the popped row exactly where trace mode writes its script's. Brawl's vanilla pop hands the game the row that
// was queued a frame earlier (the queue is one deep); writing the tick's pad here removes that frame: during a verify
// session the fighters respond on the tick the router fixed the pad for, as our app's do (research/brawl/claims.toml
// brawl.input.verify-no-queue-lag). `ok`: the pop produced a row (else the buffer is garbage and the rest is written too).
static void lock_pop_inject(uint32_t buf, int ok)
{
    PlPad pads[PL_PORTS];
    memset(pads, 0, sizeof pads);
    int r = dlock_tick(s_tick, pads);   // (may wait: the other side's arrival at tick 0, the router's pacing)
    if (r == DLOCK_OFF) return;
    for (uint32_t i = 0; i < PAD_ROWS; i++) {
        uint32_t row = buf + i * PAD_STATUS_SIZE;
        if (i < SCRIPT_MAX_PORTS && s_ckind[i] >= 0 && !s_script.cpu_level[i]) {   // a human port: the router's pad
            GcStatus n = { 0 };
            const GcStatus *g = r == DLOCK_ROW && pads[i].connected ? &pads[i].st : &n;   // (neutral, but connected)
            const int8_t st[4] = { g->sx, g->sy, g->cx, g->cy };
            write_pad_row_raw(row, pl_pad_hw_buttons(g), st, g->buttons & PAD_L ? 255 : g->l, g->buttons & PAD_R ? 255 : g->r);
        } else if (!ok) {
            write_pad_row(row, i < SCRIPT_MAX_PORTS && s_ckind[i] >= 0 ? &s_held[i] : NULL);   // (s_held: neutral in play)
        }
    }
    g_host->set_gpr(3, 1);
}

// --- trace output ---

typedef struct { uint32_t entry, fighter, modules; int player; } ft_ref;

static int list_fighters(ft_ref *out, int max)
{
    uint32_t ftm = ft_manager();
    if (!in_ram(ftm)) return 0;
    uint32_t em = mem_r32(ftm + FTM_ENTRY_MANAGER);
    if (!in_ram(em)) return 0;
    uint32_t ents = mem_r32(em + ENTRY_MGR_ENTRIES);
    int n = 0, count = (int)mem_r32(em + ENTRY_MGR_COUNT);
    for (int i = 0; i < count && i < 16 && n < max; i++) {
        uint32_t e = ents + (uint32_t)i * ENTRY_SIZE;
        if (mem_r32(e + 4) == 0xFFFFFFFFu) continue;              // unused entry (entry id -1)
        int idx = (int8_t)mem_r8(e + ENTRY_ACTIVE_INSTANCE);
        if (idx < 0 || idx > 3) continue;
        uint32_t ft = mem_r32(e + ENTRY_INSTANCES + 8u * (uint32_t)idx + 4);
        if (!in_ram(ft)) continue;
        uint32_t ma = mem_r32(ft + SO_MODULE_ACCESSER);
        if (!in_ram(ma)) continue;
        out[n].entry = e;
        out[n].fighter = ft;
        out[n].modules = mem_r32(ma + MA_ENUMERATION);
        out[n].player = (int)mem_r32(e + ENTRY_PLAYER_NO);
        n++;
    }
    return n;
}

static void put_f(FILE *o, uint32_t a) { fprintf(o, "%.9g", mem_rf32(a)); }
static uint32_t module(const ft_ref *f, uint32_t slot) { return mem_r32(f->modules + slot); }

static uint32_t work_ptr(const ft_ref *f, uint32_t id, int is_float)
{
    uint32_t gw = mem_r32(module(f, MOD_WORK) + WORK_GENERAL_WORKS + 4 * (id >> 28));
    return mem_r32(gw + (is_float ? GENERAL_WORK_FLOATS : GENERAL_WORK_INTS)) + 4 * (id & 0xFFFFFF);
}

static void dump_kinetic(FILE *o, const ft_ref *f)
{
    uint32_t mgr = mem_r32(module(f, MOD_KINETIC) + KINETIC_ENERGIES);
    int first = 1;
    fputs(",\"vel\":{", o);
    for (uint32_t i = 0; i < KE_COUNT; i++) {
        uint32_t en = mem_r32(mgr + KE_UNITS + i * KE_UNIT_SIZE);
        if (!in_ram(en)) continue;
        uint32_t get_speed = mem_r32(mem_r32(en) + 16);   // vtable slot soKineticModuleImpl::getSumSpeed calls
        float x, y;
        if (get_speed == KE_NORMAL_GET_SPEED || get_speed == KE_JOSTLE_GET_SPEED || i == 4) {
            // the damage energy's class isn't in the map, but its getSpeed reads (+8, +12) too
            x = mem_rf32(en + KE_NORMAL_SPEED); y = mem_rf32(en + KE_NORMAL_SPEED + 4);
        } else if (get_speed == KE_GRAVITY_GET_SPEED) {
            x = 0; y = mem_rf32(en + KE_GRAVITY_SPEED_Y);
        } else if (get_speed == KE_GROUND_MOVEMENT_GET_SPEED) {
            x = mem_rf32(en + KE_GROUND_MOVEMENT_SPEED); y = mem_rf32(en + KE_GROUND_MOVEMENT_SPEED + 4);
        } else {
            continue;   // unknown energy class: omit rather than guess
        }
        fprintf(o, "%s\"%s\":[%.9g,%.9g]", first ? "" : ",", kBrawlKineticNames[i], x, y);
        first = 0;
    }
    fputs("}", o);
    // Which energies are enabled (getSumSpeed skips the rest).
    fputs(",\"x\":{\"brawl\":{\"energy_enabled\":[", o);
    for (uint32_t i = 0; i < KE_COUNT; i++) {
        uint32_t en = mem_r32(mgr + KE_UNITS + i * KE_UNIT_SIZE);
        fprintf(o, "%s%d", i ? "," : "", in_ram(en) ? (mem_r8(en + KE_ENABLE_BYTE) >> 7) & 1 : 0);
    }
    fputs("]", o);
}

static long state_enter_tick(uint32_t fighter)
{
    for (int i = 0; i < MAX_FT; i++)
        if (s_ft_state[i].fighter == fighter) return s_ft_state[i].enter_tick;
    return -2;
}

static void dump_hit_state(FILE *o, const ft_ref *f);
static void dump_events(FILE *o);
static void dump_items(FILE *o);
static void wn_snapshot_owners(void);
static void research_peek(void);
static void research_watch(void);
static void research_code(void);
static void research_dump(void);
static void research_poke(void);

static void dump_fighter(FILE *o, const ft_ref *f, int first, int sub)
{
    uint32_t e = f->entry;
    int idx = sub ? 1 : (int8_t)mem_r8(e + ENTRY_ACTIVE_INSTANCE);   // (sub: the Ice Climbers' Nana, instance 1 of Popo's entry)
    int kind = (int)mem_r32(e + ENTRY_INSTANCES + 8u * (uint32_t)idx);
    int nk = (int)(sizeof kBrawlFtKindNames / sizeof *kBrawlFtKindNames);
    uint32_t st = module(f, MOD_STATUS), mo = module(f, MOD_MOTION), po = module(f, MOD_POSTURE);
    int status = (int)mem_r32(st + STATUS_KIND);
    fprintf(o, "%s{\"port\":%d,\"char\":\"%s\",\"state\":%d", first ? "" : ",", f->player,
            kind >= 0 && kind < nk ? kBrawlFtKindNames[kind] : "", status);
    int ns = (int)(sizeof kBrawlStatusNames / sizeof *kBrawlStatusNames);
    if (status >= 0 && status < ns && kBrawlStatusNames[status][0]) fprintf(o, ",\"state_name\":\"%s\"", kBrawlStatusNames[status]);
    long enter = state_enter_tick(f->fighter);
    if (enter > -2) fprintf(o, ",\"state_frame\":%ld", s_tick - enter);
    fputs(",\"anim_frame\":", o); put_f(o, mo + MOTION_FRAME);
    fputs(",\"anim_rate\":", o); put_f(o, mo + MOTION_RATE);
    fprintf(o, ",\"pos\":[%.9g,%.9g,%.9g]", mem_rf32(po + POSTURE_POS), mem_rf32(po + POSTURE_POS + 4), mem_rf32(po + POSTURE_POS + 8));
    fputs(",\"facing\":", o); put_f(o, po + POSTURE_LR);
    int situation = (int)mem_r32(module(f, MOD_SITUATION) + SITUATION_KIND);
    dump_kinetic(o, f);   // "vel" and opens x.brawl
    if (sub) fputs(",\"sub\":1", o);   // (still inside x.brawl; dump_kinetic ends with the energy_enabled list)
    fprintf(o, ",\"situation\":%d,\"motion_kind\":%d,\"hit_stop_real_frame\":%d,\"damage_reaction_frame\":%d",
            situation, (int32_t)mem_r32(mo + MOTION_KIND), (int32_t)mem_r32(module(f, MOD_STOP) + STOP_HIT_STOP_REAL_FRAME),
            (int32_t)mem_r32(work_ptr(f, WORK_INT_DAMAGE_REACTION_FRAME, 0)));
    // the regrab lockout (Int_Cliff_No_Catch_Frame: a ledge catch needs it at 0)
    fprintf(o, ",\"cliff_no_catch_frame\":%d", (int32_t)mem_r32(work_ptr(f, WORK_INT_CLIFF_NO_CATCH_FRAME, 0)));
    fputs(",\"shield\":", o); put_f(o, work_ptr(f, WORK_FLOAT_GUARD_SHIELD, 1));
    // the Pokemon Trainer's Pokemon: their stamina (ftPokemonStaminaModule; Float 19 of the fighter's work, the module's current value, Float 20 the 40 under which they tire)
    // (the module's activate sets Float 20 to 40: a Pokemon the game made without it has no stamina to show)
    if (kind >= 0x1D && kind <= 0x1F && mem_rf32(work_ptr(f, 0x11000014, 1)) == 40.0f) { fputs(",\"stamina\":", o); put_f(o, work_ptr(f, 0x11000013, 1)); }
    fprintf(o, ",\"stick_reverse_x\":%d", mem_r32(module(f, MOD_CONTROLLER) + FT_CONTROLLER_REVERSE_X) != 0);
    // The ground-collision shape (Brawl's ECB "rhombus"), raw. Identified from traces: center
    // (soGroundShapeImpl.m_savePos) minus height/2 is the fighter's y in 1328 of 1331 samples
    // (the rest are landing/takeoff frames), i.e. the rhombus sits on the feet. x18 moves like a
    // width but whether it is half or full width is not known, so it keeps its offset as name.
    uint32_t shape = mem_r32(module(f, MOD_GROUND) + GROUND_SHAPES) + SHAPE_ARRAY_FIRST;
    fprintf(o, ",\"ecb_rhombus\":{\"center\":[%.9g,%.9g],\"offset\":[%.9g,%.9g],\"x18\":%.9g,\"height\":%.9g}",
            mem_rf32(shape + SHAPE_SAVE_POS), mem_rf32(shape + SHAPE_SAVE_POS + 4), mem_rf32(shape + SHAPE_OFFSET),
            mem_rf32(shape + SHAPE_OFFSET + 4), mem_rf32(shape + SHAPE_24), mem_rf32(shape + SHAPE_24 + 4));
    // The fighter's soDamageLog: the last hit it resolved (kept until the next one).
    uint32_t dl = module(f, MOD_DAMAGE) + DAMAGE_LOG;
    fprintf(o, ",\"damage_log\":{\"reaction\":%.9g,\"level\":%d,\"height\":%d,\"speed\":[%.9g,%.9g],\"angle\":%.9g,"
               "\"lr\":%.9g,\"frame\":%.9g,\"hit_stop_frame\":%d,\"attribute\":%d,\"damage_add\":%.9g}",
            mem_rf32(dl + DL_REACTION), (int32_t)mem_r32(dl + DL_LEVEL), (int32_t)mem_r32(dl + DL_HEIGHT),
            mem_rf32(dl + DL_SPEED), mem_rf32(dl + DL_SPEED + 4), mem_rf32(dl + DL_ANGLE), mem_rf32(dl + DL_LR),
            mem_rf32(dl + DL_FRAME), (int32_t)mem_r32(dl + DL_HIT_STOP_FRAME), (int32_t)mem_r32(dl + DL_ATTRIBUTE),
            mem_rf32(dl + DL_DAMAGE_ADD));
    fputs("}}", o);
    fprintf(o, ",\"jumps_used\":%d", (int32_t)mem_r32(work_ptr(f, WORK_INT_JUMP_COUNT, 0)));
    // (the owner's damage is the HUD's; Nana, who shares Popo's owner, logs her own damage module's soDamage[0].m_damage, which her knockback reads)
    uint32_t pct = mem_r32(mem_r32(e + ENTRY_OWNER) + OWNER_DATA) + OWNER_DATA_DAMAGE;
    if (sub) {
        uint32_t darr = mem_r32(module(f, MOD_DAMAGE) + DAMAGE_ARRAY);
        if (in_ram(darr) && ((int32_t)mem_r32(darr + ARRAY_RING_WORD) >> 28) == 0) pct = darr + ARRAY_ELEMS + SO_DAMAGE_DAMAGE;
    }
    fputs(",\"percent\":", o); put_f(o, pct);
    fprintf(o, ",\"hitlag\":%d", (int32_t)mem_r32(module(f, MOD_STOP) + STOP_HIT_STOP_REAL_FRAME));
    // The controller the fighter reads (ftControllerModuleImpl's current soController). Raw values;
    // ftControllerModuleImpl::getStickX negates x while x.brawl.stick_reverse_x is set.
    uint32_t ctl = mem_r32(module(f, MOD_CONTROLLER) + FT_CONTROLLER_CURRENT);
    if (in_ram(ctl))
        fprintf(o, ",\"stick\":[%.9g,%.9g],\"buttons\":%u", mem_rf32(ctl + CONTROLLER_STICK), mem_rf32(ctl + CONTROLLER_STICK + 4),
                mem_r32(ctl + CONTROLLER_BUTTON));
    dump_hit_state(o, f);
    fputs("}", o);
}

static void dump_tick(long tick)
{
    FILE *o = s_out;
    fprintf(o, "{\"tick\":%ld,\"game\":\"brawl\",\"rng\":[", tick);
    for (int i = 0; i < s_nrng; i++) {
        const rng_rec *r = &s_rng[i];
        fprintf(o, "%s{\"site\":\"0x%08x\"", i ? "," : "", r->site);
        uint32_t off;
        const char *fn = symbols_lookup(r->site, &off);
        if (fn) fprintf(o, ",\"caller\":\"%s+0x%x\"", fn, off);
        fprintf(o, ",\"fn\":\"%s\"", k_rng_fn[r->fn]);
        if (r->stream == G_MT_RAND) fputs(",\"stream\":\"g_mtRand\"", o);
        else fprintf(o, ",\"stream\":\"0x%08x\"", r->stream);
        fprintf(o, ",\"raw\":%u", r->raw);
        if (r->fn == RNG_RANDI) fprintf(o, ",\"max\":%d", r->max);
        if (r->is_float) fprintf(o, ",\"value\":%.9g}", r->fval);
        else fprintf(o, ",\"value\":%d}", (int32_t)r->ival);
    }
    uint32_t app = mem_r32(mem_r32(G_GAME_GLOBAL) + GG_APP_DATA);
    fprintf(o, "],\"x\":{\"brawl\":{\"game_frame\":%u,\"seed\":%u", mem_r32(app + APP_GAME_FRAME), mem_r32(G_MT_RAND + 4));
    if (s_rng_dropped) fprintf(o, ",\"rng_dropped\":%d", s_rng_dropped);
    fputs("}}", o);
    dump_events(o);
    dump_items(o);
    fputs(",\"fighters\":[", o);
    ft_ref f[MAX_FT];
    int n = list_fighters(f, MAX_FT);
    int first = 1;
    for (int i = 0; i < n; i++) {
        dump_fighter(o, &f[i], first, 0);
        first = 0;
        // Nana (ftManager::getSubFighter): gm kind 16 (the Ice Climbers) keeps her in instance 1; she is listed after Popo with "sub":1
        // and left out while her instance is gone (ftManager::isSubFighterDead is a different thing: a dead Nana is listed in Dead)
        uint32_t nf = mem_r32(f[i].entry + 0x5c) == 16 ? mem_r32(f[i].entry + ENTRY_INSTANCES + 8 + 4) : 0;
        uint32_t nma = in_ram(nf) ? mem_r32(nf + SO_MODULE_ACCESSER) : 0;
        if (in_ram(nma) && in_ram(mem_r32(nma + MA_ENUMERATION))) {
            ft_ref s = f[i];
            s.fighter = nf;
            s.modules = mem_r32(nma + MA_ENUMERATION);
            dump_fighter(o, &s, 0, 1);
        }
    }
    fputs("]", o);
    // The Pokemon Trainer himself (ftKind 0x1C: the fourth instance of his player's entry): "trainer":[{port, status, motion, frame, pos, lr, situation,
    // LA-Float 19..33, LA-Basic 64..74}], logged for research (tools read it; the engine's trace compare ignores the key)
    {
        int tfirst = 1;
        for (int i = 0; i < n; i++) {
            for (int k = 0; k < 4; k++) {
                if ((int)mem_r32(f[i].entry + ENTRY_INSTANCES + 8u * (uint32_t)k) != 0x1C) continue;
                uint32_t tf = mem_r32(f[i].entry + ENTRY_INSTANCES + 8u * (uint32_t)k + 4);
                uint32_t tma = in_ram(tf) ? mem_r32(tf + SO_MODULE_ACCESSER) : 0;
                if (!in_ram(tma) || !in_ram(mem_r32(tma + MA_ENUMERATION))) continue;
                ft_ref t = f[i];
                t.fighter = tf;
                t.modules = mem_r32(tma + MA_ENUMERATION);
                uint32_t mo = module(&t, MOD_MOTION), po = module(&t, MOD_POSTURE);
                if (!in_ram(mo) || !in_ram(po)) continue;
                fprintf(o, "%s{\"port\":%d,\"status\":%d,\"motion\":%d,\"frame\":%.9g,\"pos\":[%.9g,%.9g,%.9g],\"lr\":%.9g,\"situation\":%d",
                        tfirst ? ",\"trainer\":[" : ",", f[i].player, (int)mem_r32(module(&t, MOD_STATUS) + STATUS_KIND), (int32_t)mem_r32(mo + MOTION_KIND),
                        mem_rf32(mo + MOTION_FRAME), mem_rf32(po + POSTURE_POS), mem_rf32(po + POSTURE_POS + 4), mem_rf32(po + POSTURE_POS + 8),
                        mem_rf32(po + POSTURE_LR), (int)mem_r32(module(&t, MOD_SITUATION) + SITUATION_KIND));
                fputs(",\"laf\":[", o);
                for (uint32_t q = 19; q <= 33; q++) fprintf(o, "%s%.9g", q > 19 ? "," : "", mem_rf32(work_ptr(&t, 0x11000000u + q, 1)));
                fputs("],\"lab\":[", o);
                for (uint32_t q = 64; q <= 74; q++) fprintf(o, "%s%d", q > 64 ? "," : "", (int32_t)mem_r32(work_ptr(&t, 0x10000000u + q, 0)));
                fputs("]}", o);
                tfirst = 0;
                break;
            }
        }
        if (!tfirst) fputs("]", o);
    }
    fputs("}\n", o);
    s_nrng = 0;
    s_rng_dropped = 0;
}

static void finish(const char *why)
{
    if (s_done) return;
    s_done = 1;
    if (s_out) { fclose(s_out); s_out = NULL; }
    if (s_fxout) { fxl_finish(); fclose(s_fxout); s_fxout = NULL; }
    if (s_camout) { fclose(s_camout); s_camout = NULL; }
    probe_log("brawl: done (%s) after %ld ticks (%ld pad rows written)", why, s_tick, s_pop_writes);
    g_host->request_stop();
}

// --- hooks ---

static void rng_push(const rng_rec *r)
{
    if (!s_setup_done || s_done) return;
    if (s_nrng == MAX_RNG) { s_rng_dropped++; return; }
    s_rng[s_nrng++] = *r;
}

static int wrapper_of(uint32_t addr)
{
    for (int k = 1; k < 5; k++)
        if (addr - k_rng_wrapper[k][0] < k_rng_wrapper[k][1]) return k;
    return 0;
}

static void on_generate_return(void)
{
    uint32_t lr = g_host->get_lr();
    rng_rec r = { lr - 4, s_gen_this, g_host->get_gpr(3), RNG_GENERATE, 0, 0, g_host->get_gpr(3), 0 };
    int w = wrapper_of(lr);
    if (!w) { rng_push(&r); return; }
    // Called from a wrapper that has its own stack frame: attribute to the wrapper's caller,
    // found through the back chain (generate is a leaf, so r1 is still the wrapper's frame).
    r.fn = (uint8_t)w;
    r.site = mem_r32(mem_r32(g_host->get_gpr(1)) + 4) - 4;
    if (w == RNG_RANDI) r.max = s_randi_max;
    s_pending.active = 1;
    s_pending.r = r;
}

static void on_wrapper_return(int w)
{
    if (!s_pending.active || s_pending.r.fn != w) return;
    s_pending.active = 0;
    if (w == RNG_RANDI) { s_pending.r.ival = g_host->get_gpr(3); }
    else { s_pending.r.is_float = 1; s_pending.r.fval = (float)g_host->get_fpr(1); }
    rng_push(&s_pending.r);
}

// --- the playtest's place (docs/PLAYTEST.md "place"; research/brawl/claims.toml brawl.playtest.place-*) ---
//
// The router's place command (prcpu_place_pending) puts every fighter at its --marks position. At the start of the next
// tick (the updateGame hook, before the tick's logic; play mode only, so traces never come here) each fighter's
// position is written (soPostureModule pos and prevPos, and the ground shape's savePos moved by the same delta so the
// collision step sees no movement), every kinetic energy is zeroed, the facing set, the hitstun counter cleared, and
// the game is asked for Fall through its own status request queue (soStatusModuleImpl+0x4c, an soArrayVector<long, 8>:
// soStatusModuleImpl::processFixPosition drains it in the same tick's fix-position step and runs changeStatus, so the
// exit of the old status, the kinetic type, the situation change to air and the ground module all go through the game's
// own code). The fighter, on the floor's height with no speed, lands in the next collision step on whichever floor
// line is under it; the Landing status that follows is replaced by a Wait request (the same queue), as the game ends
// a landing itself: a fighter the game put there, standing, within a few ticks. A fighter in hitlag waits for it to
// end; the dead, reviving, entering and posing are left alone.
#define PLACE_WAIT_TICKS 120
#define BST_WAIT 0
#define BST_FALL 14
#define BST_LANDING 22
#define BST_LANDING_LIGHT 23
#define BST_LANDING_FALL_SPECIAL 25
#define BST_DEAD 189
#define BST_REBIRTH 190
#define BST_STANDBY 267
#define BST_APPEAL 268
#define BST_ENTRY 270
#define BST_WIN 271
#define BST_LOSE 272
#define STATUS_QUEUE 0x4c   // soStatusModuleImpl.m_requests: soArrayVector<long, 8> (vptr, +4 calculator, +8 ring word, +0xc elements)
static PrCpu s_cpu = { .fd = -1 };
static struct { float x, y; int facing; } s_mark[SCRIPT_MAX_PORTS];
static int s_nmarks;
static uint8_t s_place_want;     // ports waiting to be placed
static uint8_t s_place_land;     // ports placed whose landing is still to be ended into Wait
static long s_place_land_until, s_place_since, s_place_log_until = -1;

static void marks_parse(const char *s)
{
    for (; s && *s && s_nmarks < SCRIPT_MAX_PORTS;) {
        char *e;
        double x = strtod(s, &e);
        if (*e != ',') break;
        double y = strtod(e + 1, &e);
        if (*e != ',') break;
        long f = strtol(e + 1, &e, 10);
        s_mark[s_nmarks].x = (float)x, s_mark[s_nmarks].y = (float)y, s_mark[s_nmarks].facing = f < 0 ? -1 : 1;
        s_nmarks++;
        if (*e != ';') break;
        s = e + 1;
    }
}

static void mem_wf32(uint32_t a, float f) { union { float f; uint32_t u; } v = { f }; mem_w32(a, v.u); }

// Ask the status module for `status` as the game's own queued request: the ring word (+8) holds the top index in bits
// 31..27, the WRITE CURSOR in 26..22, the size in 21..17 and the full flag in bit 16 (soArrayVector<long,8>::getTopIndex,
// setLastIndex, setSize, onFull). A push writes the element at the cursor and moves the cursor one on (an untouched queue is
// 0x0000cccc; after the game's own push and drain 0x0840cccc: top 1, cursor 1, size 0, the old element left in slot 0);
// a pop moves top and size only. The first version took "last" for the slot just written (cursor = slot, not slot + 1): after one
// place the cursor lagged the top by one, so the game's NEXT own request (an egg's escape, Samus's bomb, Pit's Wings of Icarus
// ending) was written to a slot the drain did not read, and the fighter changed to status 0xCCCCCCCC (research/brawl/claims.toml
// brawl.playtest.place-queue, docs/PLAYTEST.md 2.1.1).
static int status_request(const ft_ref *f, int32_t status)
{
    uint32_t q = module(f, MOD_STATUS) + STATUS_QUEUE, w = mem_r32(q + 8);
    uint32_t cursor = (w >> 22) & 0x1f, size = (w >> 17) & 0x1f;
    if (size >= 8) return 0;
    mem_w32(q + 0xc + 4 * (cursor & 7), (uint32_t)status);
    w = (w & ~(0x1fu << 17)) | ((size + 1) << 17);   // size
    w = (w & ~(0x1fu << 22)) | (((cursor + 1) & 7) << 22);   // the write cursor, one past the slot just written
    mem_w32(q + 8, w);
    return 1;
}

// The eight energies' speeds (the classes dump_kinetic knows), zeroed or summed.
static void kinetic_speed(const ft_ref *f, int zero, float sum[2])
{
    uint32_t mgr = mem_r32(module(f, MOD_KINETIC) + KINETIC_ENERGIES);
    sum[0] = sum[1] = 0;
    for (uint32_t i = 0; i < KE_COUNT; i++) {
        uint32_t en = mem_r32(mgr + KE_UNITS + i * KE_UNIT_SIZE);
        if (!in_ram(en)) continue;
        uint32_t get_speed = mem_r32(mem_r32(en) + 16);
        uint32_t ox, oy;
        if (get_speed == KE_NORMAL_GET_SPEED || get_speed == KE_JOSTLE_GET_SPEED || i == 4) ox = KE_NORMAL_SPEED, oy = KE_NORMAL_SPEED + 4;
        else if (get_speed == KE_GRAVITY_GET_SPEED) ox = 0, oy = KE_GRAVITY_SPEED_Y;
        else if (get_speed == KE_GROUND_MOVEMENT_GET_SPEED) ox = KE_GROUND_MOVEMENT_SPEED, oy = KE_GROUND_MOVEMENT_SPEED + 4;
        else continue;
        if (zero) {
            if (ox) mem_wf32(en + ox, 0.0f);
            mem_wf32(en + oy, 0.0f);
        } else {
            if (ox) sum[0] += mem_rf32(en + ox);
            sum[1] += mem_rf32(en + oy);
        }
    }
}

// Puts a fighter at (x, y): the posture's position, its ground shape's saved position and the collision status's sweep, so the next collision
// step starts there (place_fighter; --adventure's BRAWL_PROBE_ADVWARP). Returns how far it moved.
static void put_fighter(const ft_ref *f, float x, float y, float *mdx, float *mdy)
{
    uint32_t po = module(f, MOD_POSTURE), shape = mem_r32(module(f, MOD_GROUND) + GROUND_SHAPES) + SHAPE_ARRAY_FIRST;
    float dx = x - mem_rf32(po + POSTURE_POS), dy = y - mem_rf32(po + POSTURE_POS + 4);
    mem_wf32(po + POSTURE_POS, x), mem_wf32(po + POSTURE_POS + 4, y);
    mem_wf32(po + POSTURE_PREV_POS, x), mem_wf32(po + POSTURE_PREV_POS + 4, y);
    mem_wf32(shape + SHAPE_SAVE_POS, mem_rf32(shape + SHAPE_SAVE_POS) + dx);
    mem_wf32(shape + SHAPE_SAVE_POS + 4, mem_rf32(shape + SHAPE_SAVE_POS + 4) + dy);
    // The shape's collision status (soGroundShapeImpl+4, a grCollStatus): the foot position of the last tick (+0x14) and
    // of this one (+0x1c) the collision step sweeps between, and the previous tick's rhombus (the shape object at
    // status+0x5c: seven x,y pairs from +4). All moved to the mark, or the sweep runs from where the fighter was.
    uint32_t cs = mem_r32(shape + 4);
    if (in_ram(cs)) {
        uint32_t pv = mem_r32(cs + 0x5c);
        float pdx = x - mem_rf32(cs + 0x14), pdy = y - mem_rf32(cs + 0x18);
        if (in_ram(pv))
            for (uint32_t k = 0; k < 7; k++) {
                mem_wf32(pv + 4 + 8 * k, mem_rf32(pv + 4 + 8 * k) + pdx);
                mem_wf32(pv + 8 + 8 * k, mem_rf32(pv + 8 + 8 * k) + pdy);
            }
        mem_wf32(cs + 0x14, x), mem_wf32(cs + 0x18, y), mem_wf32(cs + 0x1c, x), mem_wf32(cs + 0x20, y);
    }
    *mdx = dx, *mdy = dy;
}

// 1: placed; 0: not yet (hitlag); -1: nothing to place
static int place_fighter(const ft_ref *f)
{
    int port = f->player, status = (int)mem_r32(module(f, MOD_STATUS) + STATUS_KIND);
    if (port < 0 || port >= s_nmarks || status == BST_DEAD || status == BST_REBIRTH || status == BST_ENTRY || status == BST_STANDBY ||
        status == BST_APPEAL || status == BST_WIN || status == BST_LOSE)
        return -1;
    if ((int32_t)mem_r32(module(f, MOD_STOP) + STOP_HIT_STOP_REAL_FRAME) > 0 && s_tick - s_place_since < PLACE_WAIT_TICKS) return 0;
    uint32_t po = module(f, MOD_POSTURE), shape = mem_r32(module(f, MOD_GROUND) + GROUND_SHAPES) + SHAPE_ARRAY_FIRST;
    if (getenv("BRAWL_PLACE_DEBUG")) {
        uint32_t cs = mem_r32(shape + 4), pv = mem_r32(cs + 0x5c);
        probe_log("dbg P%d pos %.3f %.3f shape %.3f %.3f cs=%08x pv=%08x", port + 1, (double)mem_rf32(po + POSTURE_POS), (double)mem_rf32(po + POSTURE_POS + 4),
                  (double)mem_rf32(shape + 8), (double)mem_rf32(shape + 12), cs, pv);
        for (uint32_t o = 0; o < 0x80; o += 16)
            probe_log("dbg cs+%02x %12.4f %12.4f %12.4f %12.4f | %08x %08x %08x %08x", o, (double)mem_rf32(cs + o), (double)mem_rf32(cs + o + 4), (double)mem_rf32(cs + o + 8), (double)mem_rf32(cs + o + 12), mem_r32(cs + o), mem_r32(cs + o + 4), mem_r32(cs + o + 8), mem_r32(cs + o + 12));
        for (uint32_t o = 0; o < 0x40; o += 16)
            probe_log("dbg pv+%02x %12.4f %12.4f %12.4f %12.4f", o, (double)mem_rf32(pv + o), (double)mem_rf32(pv + o + 4), (double)mem_rf32(pv + o + 8), (double)mem_rf32(pv + o + 12));
    }
    float x = s_mark[port].x, y = s_mark[port].y, dx, dy;
    put_fighter(f, x, y, &dx, &dy);
    mem_wf32(po + POSTURE_LR, (float)s_mark[port].facing);
    float z[2];
    kinetic_speed(f, 1, z);
    mem_w32(work_ptr(f, WORK_INT_DAMAGE_REACTION_FRAME, 0), 0);
    probe_log("brawl: tick %ld: P%d was in status %d, situation %d, at (%.3f, %.3f)", s_tick, port + 1, status,
              (int)mem_r32(module(f, MOD_SITUATION) + SITUATION_KIND), (double)(x - dx), (double)(y - dy));
    if (!status_request(f, BST_FALL)) probe_log("brawl: place: P%d status queue full", port + 1);
    s_place_land |= (uint8_t)(1u << port);
    s_place_land_until = s_tick + PLACE_WAIT_TICKS;
    return 1;
}

static void place_tick(const ft_ref *f, int nf)
{
    if (s_cpu.fd >= 0 && prcpu_place_pending(&s_cpu)) {
        s_place_want = 0;
        for (int p = 0; p < SCRIPT_MAX_PORTS; p++)
            if (s_ckind[p] >= 0 && p < s_nmarks) s_place_want |= (uint8_t)(1u << p);
        s_place_since = s_tick;
        probe_log("brawl: tick %ld: place command (lanes %x%s)", s_tick, s_place_want, s_nmarks ? "" : "; no --marks, nothing to do");
        if (s_args.placelog) s_place_log_until = s_tick + 40;
    }
    for (int i = 0; i < nf; i++) {
        int p = f[i].player;
        if (p < 0 || p >= SCRIPT_MAX_PORTS) continue;
        if (s_place_want >> p & 1u) {
            int r = place_fighter(&f[i]);
            if (r == 0) continue;
            s_place_want &= (uint8_t)~(1u << p);
            if (r > 0)
                probe_log("brawl: tick %ld: P%d placed at (%g, %g) facing %d", s_tick, p + 1, (double)s_mark[p].x, (double)s_mark[p].y,
                          s_mark[p].facing);
        } else if (s_place_land >> p & 1u) {   // the landing after the fall: into Wait
            int st = (int)mem_r32(module(&f[i], MOD_STATUS) + STATUS_KIND), sit = (int)mem_r32(module(&f[i], MOD_SITUATION) + SITUATION_KIND);
            if (s_tick > s_place_land_until || st == BST_WAIT ||
                (st != BST_FALL && st != BST_LANDING && st != BST_LANDING_LIGHT && st != BST_LANDING_FALL_SPECIAL))
                s_place_land &= (uint8_t)~(1u << p);   // (done, or it is doing something of its own now)
            else if (st != BST_FALL && sit == 0) {
                status_request(&f[i], BST_WAIT);
                s_place_land &= (uint8_t)~(1u << p);
            }
        }
    }
    if (s_args.placelog)   // (tests) every status change of every fighter, with the tick, whether or not a place was made
        for (int i = 0; i < nf; i++) {
            static int last[SCRIPT_MAX_PORTS];
            int p = f[i].player, st = (int)mem_r32(module(&f[i], MOD_STATUS) + STATUS_KIND);
            if (p < 0 || p >= SCRIPT_MAX_PORTS || st == last[p]) continue;
            last[p] = st;
            uint32_t po = module(&f[i], MOD_POSTURE);
            probe_log("statuslog tick %ld: P%d status %d situation %d pos %.3f %.3f", s_tick, p + 1, st,
                      (int)mem_r32(module(&f[i], MOD_SITUATION) + SITUATION_KIND), (double)mem_rf32(po + POSTURE_POS), (double)mem_rf32(po + POSTURE_POS + 4));
        }
    if (s_place_log_until >= s_tick)   // (tests) the fighters' state each tick after
        for (int i = 0; i < nf; i++) {
            float v[2];
            kinetic_speed(&f[i], 0, v);
            uint32_t po = module(&f[i], MOD_POSTURE);
            probe_log("placelog tick %ld: P%d status %d pos %.3f %.3f facing %.0f situation %d vel %.3f %.3f hitlag %d queue %08x", s_tick, f[i].player + 1,
                      (int)mem_r32(module(&f[i], MOD_STATUS) + STATUS_KIND), (double)mem_rf32(po + POSTURE_POS), (double)mem_rf32(po + POSTURE_POS + 4),
                      (double)mem_rf32(po + POSTURE_LR), (int)mem_r32(module(&f[i], MOD_SITUATION) + SITUATION_KIND), (double)v[0], (double)v[1],
                      (int)mem_r32(module(&f[i], MOD_STOP) + STOP_HIT_STOP_REAL_FRAME), mem_r32(module(&f[i], MOD_STATUS) + STATUS_QUEUE + 8));
        }
}

// Research / tests: a place inside a scripted trace, at a tick of the script (tick-exact, unlike the router's wall-clock command).
// BRAWL_PLACE_AT="T" with BRAWL_PLACE_MARKS="x,y,facing;x,y,facing" (the --marks format): at the start of tick T every fighter is
// placed as the router's place command does, and the same code finishes the landing into Wait. A trace taken with it is no test's.
static void place_trace_tick(const ft_ref *f, int nf)
{
    static long at = -2;
    if (at == -2) {
        const char *e = getenv("BRAWL_PLACE_AT"), *m = getenv("BRAWL_PLACE_MARKS");
        at = e && m ? atol(e) : -1;
        if (at >= 0) marks_parse(m);
    }
    if (at < 0 || s_tick < at) return;
    if (s_tick == at) {
        s_place_want = 0;
        for (int p = 0; p < SCRIPT_MAX_PORTS; p++)
            if (s_ckind[p] >= 0 && p < s_nmarks) s_place_want |= (uint8_t)(1u << p);
        s_place_since = s_tick;
        probe_log("brawl: tick %ld: place (script) lanes %x", s_tick, s_place_want);
    }
    place_tick(f, nf);
}

// --- camera probe (opt-in: BRAWL_PROBE_CAM=1; sidecar <out minus .jsonl>.cam.jsonl) ---
// docs/porting/brawl-facts.md "Camera". Reads memory only, at the tick boundary (the state tick N left): one row per tick with raw
// big-endian words (hex) of the game's camera objects: "m0"/"m1" the gfCameraManager's two gfCamera (+0x000 / +0x134: eye +0x6C, target
// +0x60, fovy +0xD0, aspect +0xE4, near +0xDC, far +0xE0, quake offset +0x9C), "mg" the manager's +0x700..0x748 (aspect values), "ai" the
// cmAIController ([0x805A0288], 0x198 bytes), "cc" the CameraController ([0x805A0278] +0x40..0x1A0: mode, stage parameters +0x84, ranges
// +0x128/+0x148), "sj" the cmSubject list (0x8049DEE0: nodes of 0x88 bytes, next pointer first).
#define CAM_GFMGR_PTR 0x8059FFC0u
#define CAM_CC_PTR 0x805A0278u
#define CAM_AI_PTR 0x805A0288u
#define CAM_SUBJ_HEAD 0x8049DEE0u

static void cam_hex(const char *key, uint32_t a, uint32_t len)
{
    fprintf(s_camout, ",\"%s\":\"", key);
    for (uint32_t o = 0; o < len; o += 4) fprintf(s_camout, "%08x", mem_r32(a + o));
    fputc('"', s_camout);
}

static void cam_scan(long tick)
{
    if (!s_camout) return;
    uint32_t mgr = mem_r32(CAM_GFMGR_PTR), cc = mem_r32(CAM_CC_PTR), ai = mem_r32(CAM_AI_PTR);
    if (!in_ram(mgr) || !in_ram(cc) || !in_ram(ai)) return;
    fprintf(s_camout, "{\"tick\":%ld", tick);
    cam_hex("m0", mgr, 0x134);
    cam_hex("m1", mgr + 0x134, 0x134);
    cam_hex("mg", mgr + 0x700, 0x48);
    cam_hex("ai", ai, 0x198);
    cam_hex("cc", cc + 0x40, 0x160);
    fputs(",\"sj\":[", s_camout);
    uint32_t n = mem_r32(CAM_SUBJ_HEAD), k = 0;
    for (int guard = 0; in_ram(n) && n != CAM_SUBJ_HEAD && guard < 16; guard++, n = mem_r32(n)) {
        fprintf(s_camout, "%s\"%08x", k++ ? "," : "", n);
        for (uint32_t o = 0; o < 0x88; o += 4) fprintf(s_camout, "%08x", mem_r32(n + o));
        fputc('"', s_camout);
    }
    fputs("]}\n", s_camout);
}

static void cam_open(void)
{
    const char *e = getenv("BRAWL_PROBE_CAM");
    if (!e || !*e || !strcmp(e, "0")) return;
    char path[1024];
    snprintf(path, sizeof path, "%s", s_args.out);
    size_t n = strlen(path);
    if (n > 6 && !strcmp(path + n - 6, ".jsonl")) path[n - 6] = 0;
    strncat(path, ".cam.jsonl", sizeof path - strlen(path) - 1);
    s_camout = fopen(path, "w");
    if (!s_camout) { probe_log("brawl: cam: cannot open %s", path); return; }
    setvbuf(s_camout, NULL, _IOFBF, 1 << 16);
    probe_log("brawl: cam: camera probe on, writing %s", path);
}

static void on_tick(void)
{
    if (!s_setup_done) return;
    ft_ref f[MAX_FT];
    int nf0 = list_fighters(f, MAX_FT);
    if (nf0 == 0) { s_nrng = 0; return; }
    if (s_args.play) {   // count ticks (for --frames); the pads are the player's
        probe_play_tick(++s_tick);
        place_tick(f, nf0);
        return;
    }
    if (s_tick >= 0) fxl_scan(s_tick);
    if (s_tick >= 0) cam_scan(s_tick);
    if (s_tick >= 0) {
        dump_tick(s_tick);
        research_peek();
        research_watch();
        research_code();
        research_dump();
        research_poke();
        if (s_tick + 1 >= s_max_ticks) { finish("tick limit"); return; }
    }
    s_nevents = s_events_dropped = 0;
    for (int p = 0; p < SCRIPT_MAX_PORTS; p++) s_hitstop[p] = -1;
    wn_snapshot_owners();
    if (s_low_pads && s_tick >= 0) {
        if (s_padreads - s_padreads_seen != 1)
            probe_log("brawl: %ld PADReads before tick %ld (expected 1): its inputs may be off by a tick", s_padreads - s_padreads_seen, s_tick + 1);
    }
    s_padreads_seen = s_padreads;
    s_tick++;
    script_advance(&s_script, &s_next_event, s_tick, s_held);
    // "percent": ftOwner's damage (what ftOwner::getDamage returns, the HUD shows and knockback uses),
    // written before the tick runs. Brawl creates each port's fighter during the entrances (port 1 about
    // 89 ticks in) and ftEntry::startGame then sets its damage, so a match-start directive (tick 0) waits
    // until the port's fighter exists and applies at the start of the next tick.
    for (const script_percent *pc; (pc = script_percent_due(&s_script, &s_next_percent, s_tick));)
        if (pc->port >= 0 && pc->port < SCRIPT_MAX_PORTS) { s_pct_pending[pc->port] = 1; s_pct_value[pc->port] = pc->value; }
    int nf = list_fighters(f, MAX_FT);
    place_trace_tick(f, nf);
    for (int i = 0; i < nf; i++) {
        int p = f[i].player;
        if (p < 0 || p >= SCRIPT_MAX_PORTS || !s_pct_pending[p]) continue;
        union { float f; uint32_t u; } v = { s_pct_value[p] };
        mem_w32(mem_r32(mem_r32(f[i].entry + ENTRY_OWNER) + OWNER_DATA) + OWNER_DATA_DAMAGE, v.u);
        // ...and the damage module's own copy (soDamage[0].m_damage), which knockback reads -- the Ice Climbers' Nana's too (instance 1 of the
        // entry, as the trace lists her): she has her own damage module, and the sim's directive sets every body of the port
        for (int b = 0; b < 2; b++) {
            ft_ref s = f[i];
            if (b == 1) {
                uint32_t nfp = mem_r32(f[i].entry + 0x5c) == 16 ? mem_r32(f[i].entry + ENTRY_INSTANCES + 8 + 4) : 0;
                uint32_t nma = in_ram(nfp) ? mem_r32(nfp + SO_MODULE_ACCESSER) : 0;
                if (!in_ram(nma) || !in_ram(mem_r32(nma + MA_ENUMERATION))) break;
                s.fighter = nfp;
                s.modules = mem_r32(nma + MA_ENUMERATION);
            }
            uint32_t darr = mem_r32(module(&s, MOD_DAMAGE) + DAMAGE_ARRAY);
            if (in_ram(darr) && ((int32_t)mem_r32(darr + ARRAY_RING_WORD) >> 28) == 0)
                mem_w32(darr + ARRAY_ELEMS + SO_DAMAGE_DAMAGE, v.u);
            else
                probe_log("brawl: percent: unexpected soDamage array for port %d", p);
        }
        s_pct_pending[p] = 0;
    }
}

// --- hits ---
//
// Events come from entry hooks on the game's own hit notifications; the register meanings were read
// off live calls (BRAWL_PROBE_TRACEFN) in the tests/brawl/hits_* scenarios:
//  - soDamageModuleImpl::notifyEventCollisionHit: r3 = victim's damage module, f1 = damage as applied
//    (after the 1.05 freshness bonus/staling), r4 = the attacker's soCollisionAttackData (inside its
//    attack part array, which gives attacker and hitbox slot), r6 = victim hurtbox part,
//    r8 = soCollisionLog (m_taskId = attacker task, m_pos = contact point).
//  - soDamageTransactorActor::setupDamageStatusNormal: r4 = victim's module accesser, f1 = knockback,
//    f2 = damage. The rest of the resolution is read from the victim's soDamageLog at the end of the tick.
//  - Fighter::notifyEventCollisionShield: r3 = shielding Fighter, r4 = attacker's attack module,
//    r5 = log, f1 = damage.
//  - soCollisionAttackModuleImpl::checkRebound: r3 = own attack module, r5 = opponent Fighter,
//    r6 = log, f1 = own damage. Called once per side when two hitboxes meet.
//  - soCatchModuleImpl::notifyEventCollisionCatch: r3 = grabber's catch module, r4 = log (m_taskId =
//    the grabbed fighter's task).
//  - soStopModuleImpl::setHitStopFrame: r3 = stop module, r4 = hitlag frames.
//  - ftStatusUniqProcessDamageFly::correctDamageVector: r4 = victim's accesser; DI is applied here
//    when hitlag ends.

static int s_status_throw = -1, s_status_guard[4] = { -1, -1, -1, -1 };

static int status_by_name(const char *name)
{
    for (int i = 0; i < (int)(sizeof kBrawlStatusNames / sizeof *kBrawlStatusNames); i++)
        if (!strcmp(kBrawlStatusNames[i], name)) return i;
    return -1;
}

static int port_of_ptr(uint32_t p)
{
    ft_ref f[MAX_FT];
    int nf = list_fighters(f, MAX_FT);
    for (int i = 0; i < nf; i++) {
        if (p == f[i].fighter || p == mem_r32(f[i].fighter + SO_MODULE_ACCESSER)) return f[i].player;
        for (uint32_t s = 0; s < 52; s++)
            if (p == mem_r32(f[i].modules + 4 * s)) return f[i].player;
    }
    return -1;
}

static int port_of_task(uint32_t task)
{
    ft_ref f[MAX_FT];
    int nf = list_fighters(f, MAX_FT);
    for (int i = 0; i < nf; i++)
        if (mem_r32(f[i].fighter + TASK_ID) == task) return f[i].player;
    return -1;
}

static const ft_ref *fighter_of_port(int port, ft_ref *buf)
{
    int nf = list_fighters(buf, MAX_FT);
    for (int i = 0; i < nf; i++)
        if (buf[i].player == port) return &buf[i];
    return NULL;
}

// The attack part array of a fighter and its capacity: the 5-slot class this layout is for, or another capacity read from the code as a
// weapon's is (soArrayVector<soCollisionAttackPart, N>::capacity() is `li r3,N; blr`, compiled right before the size() slot; Peach's is 7,
// from her own module), or 0.
static uint32_t attack_parts_cap(const ft_ref *f, int *cap)
{
    uint32_t arr = mem_r32(module(f, MOD_ATTACK) + ATK_PARTS);
    if (!in_ram(arr)) return 0;
    uint32_t size_fn = mem_r32(mem_r32(arr) + ATK_PARTS_VT_SIZE);
    if (size_fn == ATK_PARTS5_SIZE) {
        *cap = ATK_PARTS_CAP;
        return arr;
    }
    uint32_t fn = size_fn - 8;
    if (!in_ram(fn) || (mem_r32(fn) & 0xFFFF0000u) != 0x38600000u || mem_r32(fn + 4) != 0x4E800020u) return 0;
    *cap = (int)(mem_r32(fn) & 0xFFFF);
    return *cap > 0 && *cap <= 16 ? arr : 0;
}

static uint32_t attack_part_cap(uint32_t arr, int cap, int id)
{
    int top = (int32_t)mem_r32(arr + ARRAY_RING_WORD) >> 28;
    int slot = ((top + id) % cap + cap) % cap;
    return arr + ARRAY_ELEMS + (uint32_t)slot * ATK_PART_SIZE;
}

// Which fighter's attack part (port, hitbox id) holds this soCollisionAttackData.
static int find_attack_data(uint32_t data, int *hitbox)
{
    ft_ref f[MAX_FT];
    int nf = list_fighters(f, MAX_FT);
    for (int i = 0; i < nf; i++) {
        int cap;
        uint32_t arr = attack_parts_cap(&f[i], &cap);
        for (int id = 0; arr && id < cap; id++)
            if (attack_part_cap(arr, cap, id) + ATK_PART_DATA == data) { *hitbox = id; return f[i].player; }
    }
    return -1;
}

// --- articles (TRACE.md §2.2): Brawl's Weapons (fighters' articles: Fox's blaster and its bullets) ---
//
// Weapon::activate / Weapon::deactivate (entry hooks, r3 = the weapon) keep the live list; a weapon's id
// is the probe's count of activations since the match was set up (the game pools its instances, so no
// field of the object is a spawn serial). A weapon is a StageObject with the fighters' module
// accesser, so the same module slots (posture, motion, status, kinetic, attack, work, stop) apply.

#define MAX_WN 32
typedef struct { uint32_t wn, id; int owner; int is_item; } wn_rec;   // owner: its port as the tick began; is_item: a BaseItem (Snake's grenade)
static wn_rec s_wn[MAX_WN];
static int s_nwn;
static uint32_t s_wn_serial, s_it_serial;
static int s_reflector = -1;   // the port whose reflector the next Weapon::reflect is for (this tick)

static int wn_find(uint32_t wn)
{
    for (int i = 0; i < s_nwn; i++)
        if (s_wn[i].wn == wn) return i;
    return -1;
}

static ft_ref wn_ref(uint32_t wn)
{
    ft_ref r = { 0, wn, 0, -1 };
    uint32_t ma = mem_r32(wn + SO_MODULE_ACCESSER);
    if (in_ram(ma)) r.modules = mem_r32(ma + MA_ENUMERATION);
    return r;
}

// The fighter port a weapon belongs to now: its team module's owner task (a reflect makes it the
// reflector's), else its founder (Int_Activate_Founder_Id); when that task is itself a weapon's, that one's.
static int wn_owner_port(uint32_t wn)
{
    for (int depth = 0; depth < 4; depth++) {
        ft_ref r = wn_ref(wn);
        if (!in_ram(r.modules)) return -1;
        uint32_t task = mem_r32(module(&r, MOD_TEAM) + TEAM_OWNER_TASK);
        if (task == 0xFFFFFFFFu) task = mem_r32(work_ptr(&r, WORK_INT_WN_FOUNDER, 0));
        int p = port_of_task(task);
        if (p >= 0) return p;
        int k = -1;
        for (int i = 0; i < s_nwn; i++)
            if (mem_r32(s_wn[i].wn + TASK_ID) == task) k = i;
        if (k < 0) return -1;
        wn = s_wn[k].wn;
    }
    return -1;
}

// A weapon's attack part array and its capacity (soArrayVector<soCollisionAttackPart, N>: capacity() is
// `li r3,N; blr`, compiled right before size(), the vtable slot the fighters' check reads), or 0.
static uint32_t wn_attack_parts(const ft_ref *r, int *cap)
{
    uint32_t arr = mem_r32(module(r, MOD_ATTACK) + ATK_PARTS);
    if (!in_ram(arr)) return 0;
    uint32_t fn = mem_r32(mem_r32(arr) + ATK_PARTS_VT_SIZE) - 8;
    if (!in_ram(fn) || (mem_r32(fn) & 0xFFFF0000u) != 0x38600000u || mem_r32(fn + 4) != 0x4E800020u) return 0;
    *cap = (int)(mem_r32(fn) & 0xFFFF);
    return *cap > 0 && *cap <= 16 ? arr : 0;
}

static uint32_t wn_attack_part(uint32_t arr, int cap, int id)
{
    int top = (int32_t)mem_r32(arr + ARRAY_RING_WORD) >> 28;
    int slot = ((top + id) % cap + cap) % cap;
    return arr + ARRAY_ELEMS + (uint32_t)slot * ATK_PART_SIZE;
}

// Which live weapon's attack part holds this soCollisionAttackData (its index in s_wn, hitbox slot).
static int wn_find_attack_data(uint32_t data, int *hitbox)
{
    for (int i = 0; i < s_nwn; i++) {
        ft_ref r = wn_ref(s_wn[i].wn);
        int cap;
        uint32_t arr = in_ram(r.modules) ? wn_attack_parts(&r, &cap) : 0;
        for (int id = 0; arr && id < cap; id++)
            if (wn_attack_part(arr, cap, id) + ATK_PART_DATA == data) { *hitbox = id; return i; }
    }
    return -1;
}

// The live weapon a module pointer (attack module, accesser, ...) or task id belongs to, or -1.
static int wn_of_ptr(uint32_t p)
{
    for (int i = 0; i < s_nwn; i++) {
        uint32_t wn = s_wn[i].wn;
        if (p == wn || p == mem_r32(wn + SO_MODULE_ACCESSER)) return i;
        ft_ref r = wn_ref(wn);
        for (uint32_t k = 0; in_ram(r.modules) && k < 52; k++)
            if (p == mem_r32(r.modules + 4 * k)) return i;
    }
    return -1;
}

static int wn_of_task(uint32_t task)
{
    for (int i = 0; i < s_nwn; i++)
        if (mem_r32(s_wn[i].wn + TASK_ID) == task) return i;
    return -1;
}

static hit_event *new_event(int type);

// Each live article's owner as the tick begins (a reflect event names the owner before the reflect).
static void wn_snapshot_owners(void)
{
    for (int i = 0; i < s_nwn; i++) s_wn[i].owner = wn_owner_port(s_wn[i].wn);
}

#define WN_KIND_SIMPLE 133   // wnSimple: the entrance's articles (Fox's Arwing), presentation only

static void wn_on_hook(uint32_t pc)
{
    uint32_t wn = g_host->get_gpr(3);
    int k = wn_find(wn);
    if (pc == BI_ACTIVATE) {   // an item (Snake's grenade): its own id count, kind 1000 + its itKind
        if (k >= 0 || s_nwn == MAX_WN) return;
        s_wn[s_nwn].wn = wn;
        s_wn[s_nwn].id = s_it_serial++;
        s_wn[s_nwn].owner = -2;
        s_wn[s_nwn].is_item = 1;
        s_nwn++;
    } else if (pc == BI_DEACTIVATE) {
        if (k < 0) return;
        memmove(&s_wn[k], &s_wn[k + 1], sizeof *s_wn * (size_t)(s_nwn - k - 1));
        s_nwn--;
    } else if (pc == WN_ACTIVATE) {
        // wnSimple is left out (and takes no id), so ids count the articles a fighter's moves make. research: BRAWL_PROBE_SIMPLE=1
        // keeps them (the entrance props: with BRAWL_PROBE_NODES=133:N their nodes' world places, to check a prop's pose against ours)
        static int keep_simple = -1;
        if (keep_simple < 0) keep_simple = getenv("BRAWL_PROBE_SIMPLE") != NULL;
        if (k >= 0 || s_nwn == MAX_WN || (mem_r32(wn + WN_KIND) == WN_KIND_SIMPLE && !keep_simple)) return;
        s_wn[s_nwn].wn = wn;
        s_wn[s_nwn].id = s_wn_serial++;
        s_wn[s_nwn].owner = -2;
        s_wn[s_nwn].is_item = 0;
        s_nwn++;
    } else if (pc == WN_DEACTIVATE) {
        if (k < 0) return;
        memmove(&s_wn[k], &s_wn[k + 1], sizeof *s_wn * (size_t)(s_nwn - k - 1));
        s_nwn--;
    } else if (pc == WN_REFLECT && k >= 0) {
        // Weapon::reflect (entry: before it turns the article or changes its team): the article, the
        // owner it had and the fighter whose reflector it met (Fighter::notifyEventCollisionReflector)
        hit_event *e = new_event(EV_REFLECT);
        if (!e) return;
        e->attacker_item = (int)s_wn[k].id;
        e->attacker = s_wn[k].owner >= -1 ? s_wn[k].owner : wn_owner_port(wn);   // before this tick's changes
        e->victim = s_reflector;
        s_reflector = -1;
    } else if (pc == FT_NOTIFY_REFLECTOR) {
        s_reflector = port_of_ptr(wn);
    }
}

// research: BRAWL_PROBE_NODES="kind[:count]" adds "nodes" (the world positions of the model's first `count` (16) nodes, from the model module's world
// matrix array: scnmdl [model+0xc], matrices at +0xec, 48 bytes each) to the items of that weapon kind (Sheik's Chain, 70)
static void dump_nodes(FILE *o, const ft_ref *r, int kind)
{
    const char *spec = getenv("BRAWL_PROBE_NODES");
    int want = -1, cnt = 16;
    if (spec) sscanf(spec, "%d:%d", &want, &cnt);
    if (want != kind || !in_ram(r->modules)) return;
    for (uint32_t slot = 0; slot < 52; slot++) {
        uint32_t m = mem_r32(r->modules + 4 * slot);
        if (!in_ram(m) || !in_ram(mem_r32(m)) || mem_r32(mem_r32(m) + 0x138) != 0x80718b1c) continue;
        uint32_t scn = mem_r32(m + 0xc);
        if (!in_ram(scn)) return;
        uint32_t arr = mem_r32(scn + 0xec);
        if (!in_ram(arr)) return;
        fputs(",\"nodes\":[", o);
        for (int i = 0; i < cnt; i++) {
            uint32_t a = arr + 48u * (uint32_t)i;
            fprintf(o, "%s[%.9g,%.9g,%.9g]", i ? "," : "", mem_rf32(a + 12), mem_rf32(a + 28), mem_rf32(a + 44));
        }
        fputs("]", o);
        return;
    }
}

static void put_v3(FILE *o, const char *key, uint32_t a);
static void dump_attack_parts(FILE *o, uint32_t arr, int cap, uint32_t attack_module);

static void dump_items(FILE *o)
{
    if (!s_nwn) return;
    fputs(",\"items\":[", o);
    for (int i = 0; i < s_nwn; i++) {
        uint32_t wn = s_wn[i].wn;
        ft_ref r = wn_ref(wn);
        int is_item = s_wn[i].is_item;
        int kind = is_item ? 1000 + (int32_t)mem_r32(wn + BI_KIND) : (int32_t)mem_r32(wn + WN_KIND);
        int nk = (int)(sizeof kBrawlWeaponKindNames / sizeof *kBrawlWeaponKindNames);
        fprintf(o, "%s{\"id\":%u,\"kind\":%d", i ? "," : "", s_wn[i].id, kind);
        if (!is_item && kind >= 0 && kind < nk && kBrawlWeaponKindNames[kind][0]) fprintf(o, ",\"kind_name\":\"%s\"", kBrawlWeaponKindNames[kind]);
        fprintf(o, ",\"owner\":%d", wn_owner_port(wn));
        if (!in_ram(r.modules)) { fputs("}", o); continue; }
        uint32_t st = module(&r, MOD_STATUS), mo = module(&r, MOD_MOTION), po = module(&r, MOD_POSTURE);
        fprintf(o, ",\"state\":%d", (int32_t)mem_r32(st + STATUS_KIND));
        fputs(",\"anim_frame\":", o); put_f(o, mo + MOTION_FRAME);
        fprintf(o, ",\"pos\":[%.9g,%.9g,%.9g]", mem_rf32(po + POSTURE_POS), mem_rf32(po + POSTURE_POS + 4), mem_rf32(po + POSTURE_POS + 8));
        if (getenv("DPROBE_ITEM_POSTURE")) {   // (research) the posture module's floats from m_pos on: the item's rotation
            fputs(",\"po_raw\":[", o);
            for (uint32_t k = 0x0c; k < 0x5c; k += 4) fprintf(o, "%s%.9g", k > 0x0c ? "," : "", mem_rf32(po + k));
            fputs("]", o);
        }
        // the enabled energies' sum (soKineticModuleImpl::getSumSpeed), each energy under x
        uint32_t mgr = mem_r32(module(&r, MOD_KINETIC) + KINETIC_ENERGIES);
        float sum[2] = { 0, 0 };
        char en[512];
        int nen = 0;
        en[0] = 0;
        for (uint32_t u = 0; in_ram(mgr) && u < KE_COUNT; u++) {
            uint32_t e = mem_r32(mgr + KE_UNITS + u * KE_UNIT_SIZE);
            if (!in_ram(e)) continue;
            uint32_t gs = mem_r32(mem_r32(e) + 16);
            float x, y;
            if (gs == KE_NORMAL_GET_SPEED || gs == KE_JOSTLE_GET_SPEED) { x = mem_rf32(e + KE_NORMAL_SPEED); y = mem_rf32(e + KE_NORMAL_SPEED + 4); }
            else if (gs == KE_GRAVITY_GET_SPEED) { x = 0; y = mem_rf32(e + KE_GRAVITY_SPEED_Y); }
            else if (gs == KE_GROUND_MOVEMENT_GET_SPEED) { x = mem_rf32(e + KE_GROUND_MOVEMENT_SPEED); y = mem_rf32(e + KE_GROUND_MOVEMENT_SPEED + 4); }
            else continue;
            int on = (mem_r8(e + KE_ENABLE_BYTE) >> 7) & 1;
            if (on) { sum[0] += x; sum[1] += y; }
            nen += snprintf(en + nen, sizeof en - (size_t)nen, "%s{\"unit\":%u,\"on\":%d,\"get_speed\":\"0x%08x\",\"speed\":[%.9g,%.9g]}",
                            nen ? "," : "", u, on, gs, x, y);
            if (nen >= (int)sizeof en) break;
        }
        fprintf(o, ",\"vel\":[%.9g,%.9g,0]", sum[0], sum[1]);
        fputs(",\"facing\":", o); put_f(o, po + POSTURE_LR);
        int situation = (int32_t)mem_r32(module(&r, MOD_SITUATION) + SITUATION_KIND);
        fprintf(o, ",\"ground\":%s", situation == 0 ? "true" : "false");
        dump_nodes(o, &r, kind);
        fprintf(o, ",\"lifetime\":%d", is_item ? 0 : (int32_t)mem_r32(work_ptr(&r, WORK_INT_WN_LIFE, 0)));
        // (a weapon with the null stop module, Pikachu's Thunder Jolt: what lies past it isn't a frame count; 0 then)
        int32_t hl = (int32_t)mem_r32(module(&r, MOD_STOP) + STOP_HIT_STOP_REAL_FRAME);
        fprintf(o, ",\"hitlag\":%d", hl >= -1 && hl < 1000 ? hl : 0);
        int cap;
        uint32_t arr = wn_attack_parts(&r, &cap);
        if (arr) dump_attack_parts(o, arr, cap, module(&r, MOD_ATTACK));
        fprintf(o, ",\"x\":{\"brawl\":{\"task\":%u,\"article\":%d,\"motion_kind\":%d,\"situation\":%d,\"init_life\":%d,"
                   "\"founder\":%u,\"anim_rate\":%.9g,\"energies\":[%s]}}}",
                mem_r32(wn + TASK_ID), is_item ? -1 : (int32_t)mem_r32(wn + WN_ARTICLE_ID), (int32_t)mem_r32(mo + MOTION_KIND), situation,
                is_item ? 0 : (int32_t)mem_r32(work_ptr(&r, WORK_INT_WN_INIT_LIFE, 0)), is_item ? 0u : mem_r32(work_ptr(&r, WORK_INT_WN_FOUNDER, 0)),
                mem_rf32(mo + MOTION_RATE), en);
    }
    fputs("]", o);
}

static hit_event *new_event(int type)
{
    if (!s_setup_done || s_tick < 0) return NULL;
    if (s_nevents == MAX_EVENTS) { s_events_dropped++; return NULL; }
    hit_event *e = &s_events[s_nevents++];
    memset(e, 0, sizeof *e);
    e->type = type;
    e->attacker = e->victim = e->hitbox = e->hurtbox = e->victim_hitbox = -1;
    e->attacker_item = e->victim_item = -1;
    return e;
}

// An event whose attacker pointer isn't a fighter's: if it is a live article's, name the article and
// credit its owner.
static void wn_attacker(hit_event *e, uint32_t p)
{
    if (e->attacker >= 0) return;
    int k = wn_of_ptr(p);
    if (k >= 0) { e->attacker_item = (int)s_wn[k].id; e->attacker = wn_owner_port(s_wn[k].wn); }
}

static void read_log(hit_event *e, uint32_t log)
{
    e->log_ci = mem_r8(log + CLOG_COLLISION_INDEX);
    e->log_di = mem_r8(log + CLOG_DAMAGE_INDEX);
    for (int k = 0; k < 3; k++) e->pos[k] = mem_rf32(log + CLOG_POS + 4u * (uint32_t)k);
    e->has_pos = 1;
}

static void hits_on_hook(uint32_t pc)
{
    hit_event *e;
    if (pc == DMG_NOTIFY_HIT) {
        if (!(e = new_event(EV_HIT))) return;
        e->victim = port_of_ptr(g_host->get_gpr(3));
        e->attacker = find_attack_data(g_host->get_gpr(4), &e->hitbox);
        e->hurtbox = (int)g_host->get_gpr(6);
        e->damage = (float)g_host->get_fpr(1);
        read_log(e, g_host->get_gpr(8));
        if (e->attacker < 0) {   // an article's hitbox: the article, credited to its owner
            int k = wn_find_attack_data(g_host->get_gpr(4), &e->hitbox);
            if (k >= 0) { e->attacker_item = (int)s_wn[k].id; e->attacker = wn_owner_port(s_wn[k].wn); }
        }
        if (e->attacker < 0 && e->attacker_item < 0) e->attacker = port_of_task(mem_r32(g_host->get_gpr(8) + CLOG_TASK_ID));
    } else if (pc == DMG_SETUP_STATUS_NORMAL) {
        if (!(e = new_event(EV_DAMAGE))) return;
        e->victim = port_of_ptr(g_host->get_gpr(4));
        e->knockback = (float)g_host->get_fpr(1);
        e->damage = (float)g_host->get_fpr(2);
    } else if (pc == FT_NOTIFY_SHIELD) {
        if (!(e = new_event(EV_SHIELD))) return;
        e->victim = port_of_ptr(g_host->get_gpr(3));
        e->attacker = port_of_ptr(g_host->get_gpr(4));
        wn_attacker(e, g_host->get_gpr(4));
        e->damage = (float)g_host->get_fpr(1);
        read_log(e, g_host->get_gpr(5));
        e->hitbox = (int)e->log_ci;
    } else if (pc == ATK_CHECK_REBOUND) {
        if (!(e = new_event(EV_CLANK))) return;
        e->attacker = port_of_ptr(g_host->get_gpr(3));
        e->victim = port_of_ptr(g_host->get_gpr(5));
        wn_attacker(e, g_host->get_gpr(3));
        if (e->victim < 0) {
            int k = wn_of_ptr(g_host->get_gpr(5));
            if (k >= 0) { e->victim_item = (int)s_wn[k].id; e->victim = wn_owner_port(s_wn[k].wn); }
        }
        e->damage = (float)g_host->get_fpr(1);
        read_log(e, g_host->get_gpr(6));
        e->hitbox = (int)e->log_ci;
        e->victim_hitbox = (int)e->log_di;
    } else if (pc == CATCH_NOTIFY_CATCH) {
        if (!(e = new_event(EV_GRAB))) return;
        e->attacker = port_of_ptr(g_host->get_gpr(3));
        e->victim = port_of_task(mem_r32(g_host->get_gpr(4) + CLOG_TASK_ID));
        read_log(e, g_host->get_gpr(4));
        e->hitbox = (int)e->log_ci;
    } else if (pc == STOP_SET_HIT_STOP_FRAME) {
        int p = port_of_ptr(g_host->get_gpr(3));
        if (p >= 0 && p < SCRIPT_MAX_PORTS) s_hitstop[p] = (int)g_host->get_gpr(4);
    } else if (pc == DAMAGE_FLY_CORRECT_VECTOR) {
        ft_ref buf[MAX_FT];
        if (!(e = new_event(EV_DI))) return;
        e->victim = port_of_ptr(g_host->get_gpr(4));
        const ft_ref *f = fighter_of_port(e->victim, buf);
        if (!f) return;
        uint32_t ctl = mem_r32(module(f, MOD_CONTROLLER) + FT_CONTROLLER_CURRENT);
        if (in_ram(ctl)) { e->stick[0] = mem_rf32(ctl + CONTROLLER_STICK); e->stick[1] = mem_rf32(ctl + CONTROLLER_STICK + 4); }
        uint32_t en = mem_r32(mem_r32(module(f, MOD_KINETIC) + KINETIC_ENERGIES) + KE_UNITS + 4 * KE_UNIT_SIZE);
        e->before[0] = mem_rf32(en + KE_NORMAL_SPEED);
        e->before[1] = mem_rf32(en + KE_NORMAL_SPEED + 4);
    }
}

static void put_port(FILE *o, const char *key, int port)
{
    if (port >= 0) fprintf(o, ",\"%s\":%d", key, port);
}

// The tick's events. Damage events are completed from the victim's soDamageLog here, at the end of
// the tick ("read": "tick_end"); DI events from the victim's damage energy after the correction.
static void dump_events(FILE *o)
{
    if (!s_nevents && !s_events_dropped) return;
    fputs(",\"events\":[", o);
    for (int i = 0; i < s_nevents; i++) {
        const hit_event *e = &s_events[i];
        fprintf(o, "%s{\"type\":\"%s\"", i ? "," : "", k_ev_type[e->type]);
        put_port(o, "attacker", e->attacker);
        put_port(o, "victim", e->victim);
        if (e->attacker_item >= 0) fprintf(o, ",\"attacker_item\":%d", e->attacker_item);
        if (e->victim_item >= 0) fprintf(o, ",\"victim_item\":%d", e->victim_item);
        if (e->hitbox >= 0) fprintf(o, ",\"hitbox\":%d", e->hitbox);
        if (e->hurtbox >= 0) fprintf(o, ",\"hurtbox\":%d", e->hurtbox);
        if (e->victim_hitbox >= 0) fprintf(o, ",\"victim_hitbox\":%d", e->victim_hitbox);
        ft_ref buf[MAX_FT], buf2[MAX_FT];
        const ft_ref *v = fighter_of_port(e->victim, buf);
        if (e->type == EV_DAMAGE && v) {
            uint32_t dl = module(v, MOD_DAMAGE) + DAMAGE_LOG;
            int attacker = port_of_task(mem_r32(dl + DL_ATTACKER_TASK));
            int wk = attacker < 0 ? wn_of_task(mem_r32(dl + DL_ATTACKER_TASK)) : -1;   // an article's hit (if still live)
            if (wk >= 0) attacker = wn_owner_port(s_wn[wk].wn);
            put_port(o, "attacker", attacker);
            if (wk >= 0) fprintf(o, ",\"attacker_item\":%u", s_wn[wk].id);
            const ft_ref *a = fighter_of_port(attacker, buf2);
            int throw_ = a && (int)mem_r32(module(a, MOD_STATUS) + STATUS_KIND) == s_status_throw;
            fprintf(o, ",\"damage\":%.9g,\"knockback\":%.9g,\"launch_angle\":%.9g,\"launch\":[%.9g,%.9g],\"hitstun\":%.9g",
                    e->damage, mem_rf32(dl + DL_REACTION), mem_rf32(dl + DL_ANGLE), mem_rf32(dl + DL_SPEED),
                    mem_rf32(dl + DL_SPEED + 4), mem_rf32(dl + DL_FRAME));
            if (e->victim < SCRIPT_MAX_PORTS && s_hitstop[e->victim] >= 0) fprintf(o, ",\"hitlag\":%d", s_hitstop[e->victim]);
            if (attacker >= 0 && attacker < SCRIPT_MAX_PORTS && s_hitstop[attacker] >= 0)
                fprintf(o, ",\"hitlag_attacker\":%d", s_hitstop[attacker]);
            if (throw_) fputs(",\"source\":\"throw\"", o);
            // setup_f1: setupDamageStatusNormal's f1, the knockback for hits but not for throws (Marth's
            // forward throw passes 10 while the log, hitstun and launch speed all agree on 79.01).
            fprintf(o, ",\"x\":{\"brawl\":{\"read\":\"tick_end\",\"level\":%d,\"attribute\":%d,\"lr\":%.9g,\"log_hit_stop_frame\":%d,"
                       "\"setup_f1\":%.9g}}",
                    (int32_t)mem_r32(dl + DL_LEVEL), (int32_t)mem_r32(dl + DL_ATTRIBUTE), mem_rf32(dl + DL_LR),
                    (int32_t)mem_r32(dl + DL_HIT_STOP_FRAME), e->knockback);
        } else if (e->type == EV_DI && v) {
            uint32_t en = mem_r32(mem_r32(module(v, MOD_KINETIC) + KINETIC_ENERGIES) + KE_UNITS + 4 * KE_UNIT_SIZE);
            fprintf(o, ",\"di\":[%.9g,%.9g],\"launch\":[%.9g,%.9g],\"x\":{\"brawl\":{\"read\":\"tick_end\",\"launch_before\":[%.9g,%.9g]}}",
                    e->stick[0], e->stick[1], mem_rf32(en + KE_NORMAL_SPEED), mem_rf32(en + KE_NORMAL_SPEED + 4),
                    e->before[0], e->before[1]);
        } else {
            if (e->type != EV_GRAB && e->type != EV_REFLECT) fprintf(o, ",\"damage\":%.9g", e->damage);
            fputs(",\"x\":{\"brawl\":{", o);
            if (e->has_pos) fprintf(o, "\"pos\":[%.9g,%.9g,%.9g],\"log_index\":[%u,%u]", e->pos[0], e->pos[1], e->pos[2], e->log_ci, e->log_di);
            fputs("}}", o);
        }
        fputs("}", o);
    }
    fputs("]", o);
    if (s_events_dropped) fprintf(o, ",\"events_dropped\":%d", s_events_dropped);
}

// The world shape (clSphere / clCapsule) of part `n` in group `g` of a collision module's soCollision
// (brawl_layout.py: soCollision::getCollision), or 0.
static uint32_t cl_shape(uint32_t coll, int g, int n)
{
    uint32_t arr = mem_r32(coll + COLL_GROUPS);
    if (!in_ram(arr) || ((int32_t)mem_r32(arr + ARRAY_RING_WORD) >> 28) != 0 || g < 0 || g > 7) return 0;
    uint32_t list = arr + ARRAY_ELEMS + (uint32_t)g * COLL_GROUP_SIZE + COLL_GROUP_LIST;
    int count = mem_r16(list + UT_LIST_COUNT);
    uint32_t link = mem_r16(list + UT_LIST_OFFSET), obj = mem_r32(list);
    if (n >= count) return 0;
    for (int i = 0; i < n && in_ram(obj); i++) obj = mem_r32(obj + link + 4);
    return in_ram(obj) ? obj : 0;
}

static void put_v3(FILE *o, const char *key, uint32_t a)
{
    fprintf(o, ",\"%s\":[%.9g,%.9g,%.9g]", key, mem_rf32(a), mem_rf32(a + 4), mem_rf32(a + 8));
}

// A hitbox list (TRACE.md §2.1) from an attack part array of `cap` slots (fighters and articles).
static void dump_attack_parts(FILE *o, uint32_t arr, int cap, uint32_t attack_module)
{
    fputs(",\"hitboxes\":[", o);
    int first = 1;
    for (int id = 0; id < cap; id++) {
        uint32_t part = wn_attack_part(arr, cap, id);
        uint32_t status = mem_r32(part + ATK_PART_STATUS);
        if (status == 0) continue;
        uint32_t d = part + ATK_PART_DATA;
        uint32_t b0 = mem_r32(d + AD_BITS0), b1 = mem_r32(d + AD_BITS1), b2 = mem_r32(d + AD_BITS2);
        fprintf(o, "%s{\"id\":%d,\"group\":%d,\"bone\":%u,\"size\":%.9g,\"damage\":%d,\"angle\":%d,\"kbg\":%d,\"bkb\":%d,"
                   "\"wkb\":%d,\"element\":%u,\"shield_damage\":%u,\"flags\":[",
                first ? "" : ",", id, (int32_t)mem_r32(part + ATK_PART_GROUP), b0 >> 23, mem_rf32(d + AD_SIZE),
                (int32_t)mem_r32(d + AD_POWER), (int32_t)mem_r32(d + AD_VECTOR), (int32_t)mem_r32(d + AD_KBG),
                (int32_t)mem_r32(d + AD_BKB), (int32_t)mem_r32(d + AD_FKB), b0 & 0x1F, (b1 >> 10) & 0x1FF);
        static const struct { int word, shift; const char *name; } k_flags[] = {
            { 1, 23, "clank" }, { 1, 21, "shieldable" }, { 1, 20, "reflectable" }, { 1, 19, "absorbable" },
            { 2, 15, "direct" }, { 2, 14, "ignore_invincible" }, { 2, 13, "ignore_intangible" },
            { 2, 9, "catch_only" }, { 2, 7, "no_hitlag" }, { 2, 5, "flinchless" },
        };
        int ff = 1;
        for (size_t k = 0; k < sizeof k_flags / sizeof *k_flags; k++) {
            uint32_t w = k_flags[k].word == 1 ? b1 : b2;
            // setOff is 2 bits (3 = clank); the rest are single bits
            int on = k_flags[k].shift == 23 ? ((w >> 23) & 3) == 3 : (w >> k_flags[k].shift) & 1;
            if (on) { fprintf(o, "%s\"%s\"", ff ? "" : ",", k_flags[k].name); ff = 0; }
        }
        fputs("]", o);
        // world centres tested this tick and last tick (the swept pair), from the part's clSphere
        uint32_t cl = cl_shape(attack_module + ATK_COLLISION, (int32_t)mem_r32(part + ATK_PART_GROUP), id);
        if (cl && mem_r32(cl + CL_POS) != 0xCCCCCCCCu) { put_v3(o, "pos", cl + CL_POS); put_v3(o, "pos_prev", cl + CL_POS2); }
        fprintf(o, ",\"x\":{\"brawl\":{\"status\":%u,\"offset\":[%.9g,%.9g,%.9g],\"situation\":%u,\"part\":%u,"
                   "\"category\":%u,\"trip\":%.9g,\"hitlag_mul\":%.9g,\"sdi_mul\":%.9g,\"region\":%u,\"sound\":[%u,%u]}}}",
                status, mem_rf32(d + AD_OFFSET), mem_rf32(d + AD_OFFSET + 4), mem_rf32(d + AD_OFFSET + 8),
                (b0 >> 10) & 7, (b0 >> 5) & 0xF, (b0 >> 13) & 0x3FF, mem_rf32(d + AD_TRIP),
                mem_rf32(d + AD_HITLAG_MUL), mem_rf32(d + AD_SDI_MUL), b2 & 0x1F, b1 >> 30, (b1 >> 25) & 0x1F);
        first = 0;
    }
    fputs("]", o);
}

// The fighter's reflector (TRACE.md §2.1 "reflect"): the first clSphere of the reflector module's soCollision
// whose shield part is on this frame (CL_ACTIVE). Omitted while no reflector part is up.
static void dump_shield_sphere(FILE *o, const ft_ref *f, uint32_t modoff, const char *key)
{
    uint32_t coll = module(f, modoff) + SHIELD_COLLISION;
    uint32_t arr = mem_r32(coll + COLL_GROUPS);
    if (!in_ram(arr) || ((int32_t)mem_r32(arr + ARRAY_RING_WORD) >> 28) != 0) return;
    for (int g = 0; g < 8; g++) {
        uint32_t grp = arr + ARRAY_ELEMS + (uint32_t)g * COLL_GROUP_SIZE;
        if (mem_r16(grp + COLL_GROUP_LIST + UT_LIST_OFFSET) != 0x28) break;   // past the groups
        uint32_t cl = cl_shape(coll, g, 0);
        if (!cl || mem_r8(cl + CL_ACTIVE) != 1) continue;
        fprintf(o, ",\"%s\":{\"active\":true,\"size\":%.9g,\"x\":{\"brawl\":{\"group\":%d", key, fabsf(mem_rf32(cl + CL_RADIUS) * mem_rf32(cl + CL_SCALE)), g);
        put_v3(o, "pos", cl + CL_POS);
        fputs("}}}", o);
        return;
    }
}

static void dump_reflector(FILE *o, const ft_ref *f)
{
    dump_shield_sphere(o, f, MOD_REFLECTOR, "reflect");
    dump_shield_sphere(o, f, MOD_REFLECTOR + 4, "absorb");   // (module 11, the absorber: Ness's and Lucas's PSI Magnet)
    // module 9, the shield: the first live part (group 0 is the guard bubble; group 1 Link's and Toon Link's passive shield,
    // which their processFixPosition raises outside a guard: claim brawl.link.passive-shield). Not compared by tracediff.
    dump_shield_sphere(o, f, MOD_REFLECTOR - 4, "shield_part");
    // BRAWL_PROBE_SHIELD_SHAPES=1: every shape of every group of module 9, live or not, as [group, shape, on, radius, scale,
    // end 1 xyz, end 2 xyz] (research: Toon Link's capsule, divergence brawl.toonlink.passive-shield-shape)
    if (getenv("BRAWL_PROBE_SHIELD_SHAPES")) {
        uint32_t coll = module(f, MOD_REFLECTOR - 4) + SHIELD_COLLISION;
        uint32_t arr = mem_r32(coll + COLL_GROUPS);
        if (!in_ram(arr) || ((int32_t)mem_r32(arr + ARRAY_RING_WORD) >> 28) != 0) return;
        fputs(",\"shield_shapes\":[", o);
        int first = 1;
        for (int g = 0; g < 8; g++) {
            uint32_t grp = arr + ARRAY_ELEMS + (uint32_t)g * COLL_GROUP_SIZE;
            if (mem_r16(grp + COLL_GROUP_LIST + UT_LIST_OFFSET) != 0x28) break;
            for (int k = 0; k < 8; k++) {
                uint32_t cl = cl_shape(coll, g, k);
                if (!cl) break;
                fprintf(o, "%s[%d,%d,%d,%.6g,%.6g,%.6g,%.6g,%.6g,%.6g,%.6g,%.6g]", first ? "" : ",", g, k, mem_r8(cl + CL_ACTIVE), mem_rf32(cl + CL_RADIUS),
                        mem_rf32(cl + CL_SCALE), mem_rf32(cl + CL_POS), mem_rf32(cl + CL_POS + 4), mem_rf32(cl + CL_POS + 8), mem_rf32(cl + CL_POS2),
                        mem_rf32(cl + CL_POS2 + 4), mem_rf32(cl + CL_POS2 + 8));
                first = 0;
            }
        }
        fputs("]", o);
    }
}

// The fighter's catch boxes (PSA 06 0A): the clSphere of each part of the catch collision module's soCollision
// (group 0), with the world centre the grab test uses. Only spheres that were moved this frame (centre set).
static void dump_catch(FILE *o, const ft_ref *f)
{
    uint32_t coll = module(f, MOD_CATCHCOLL) + CATCH_COLLISION;
    uint32_t garr = mem_r32(coll + COLL_GROUPS);
    if (!in_ram(garr) || ((int32_t)mem_r32(garr + ARRAY_RING_WORD) >> 28) != 0) return;
    int n = mem_r16(garr + ARRAY_ELEMS + COLL_GROUP_LIST + UT_LIST_COUNT), first = 1;
    for (int i = 0; i < n && i < 8; i++) {
        uint32_t cl = cl_shape(coll, 0, i);
        if (!cl || mem_r32(cl + CL_POS) == 0xCCCCCCCCu || mem_r8(cl + CL_ACTIVE) != 1) continue;
        fprintf(o, "%s{\"id\":%d,\"size\":%.9g", first ? ",\"catch\":[" : ",", i, mem_rf32(cl + CL_RADIUS));
        put_v3(o, "pos", cl + CL_POS);
        fputs("}", o);
        first = 0;
    }
    if (!first) fputs("]", o);
}

// Per-fighter hit state (TRACE.md §2.1).
static void dump_hit_state(FILE *o, const ft_ref *f)
{
    int cap;
    uint32_t arr = attack_parts_cap(f, &cap);
    if (arr) dump_attack_parts(o, arr, cap, module(f, MOD_ATTACK));
    dump_reflector(o, f);
    dump_catch(o, f);
    int status = (int)mem_r32(module(f, MOD_STATUS) + STATUS_KIND);
    int guarding = status == s_status_guard[0] || status == s_status_guard[1] || status == s_status_guard[2];
    fprintf(o, ",\"shield\":{\"active\":%s,\"health\":%.9g}", guarding ? "true" : "false",
            mem_rf32(work_ptr(f, WORK_FLOAT_GUARD_SHIELD, 1)));
    // Hurtbox state: soCollisionHitModuleImpl::getStatus(i) = max(part status, group total), and
    // getTotalStatus = max(m_whole, m_global). 2 is intangible (Fox's spot dodge sets m_whole = 2 on
    // exactly frames 2-20); 1 = invincible follows the header's order and hasn't been seen yet.
    static const char *const k_hurt_state[] = { "normal", "invincible", "intangible" };
    uint32_t groups = mem_r32(module(f, MOD_HIT) + HIT_GROUPS);
    int total = -1;
    if (in_ram(groups) && ((int32_t)mem_r32(groups + ARRAY_RING_WORD) >> 28) == 0) {
        uint32_t g = groups + ARRAY_ELEMS;   // group 0 (top index 0); fighters have one
        int whole = (int32_t)mem_r32(g + HG_WHOLE), global = (int32_t)mem_r32(g + HG_GLOBAL);
        total = whole > global ? whole : global;
        if (total >= 0 && total <= 2)
            fprintf(o, ",\"body\":{\"state\":\"%s\",\"intangible\":%d,\"invincible\":%d}", k_hurt_state[total],
                    (int32_t)mem_r32(g + HG_XLU_FRAME), (int32_t)mem_r32(g + HG_INVINCIBLE_FRAME));
    }
    // Hurtbox parts. The part array is a soArrayVector<soCollisionHitPart, N> with a per-fighter N
    // (Fox 13, Marth 20: its size() is the capacity, the unused tail holding node 511), so the count
    // is the hit group's list of clCapsules (one per part the fighter's data defines: Fox 13, Marth
    // 11, as its misc section lists them). Offsets are bone-local; the world ends come from the
    // capsules (cl_shape).
    uint32_t parts = mem_r32(module(f, MOD_HIT) + HIT_PARTS);
    if (total >= 0 && in_ram(parts) && ((int32_t)mem_r32(parts + ARRAY_RING_WORD) >> 27) == 0) {
        uint32_t garr = mem_r32(module(f, MOD_HIT) + HIT_COLLISION + COLL_GROUPS);
        int n = in_ram(garr) ? mem_r16(garr + ARRAY_ELEMS + COLL_GROUP_LIST + UT_LIST_COUNT) : 0;
        fputs(",\"hurtboxes\":[", o);
        for (int i = 0; i < n; i++) {
            uint32_t hp = parts + ARRAY_ELEMS + (uint32_t)i * HIT_PART_SIZE;
            uint32_t bits = mem_r32(hp + HP_BITS);
            int st = (int32_t)mem_r32(hp + HP_STATUS);
            if (st < total) st = total;
            fprintf(o, "%s{\"id\":%d,\"bone\":%u,\"shape\":\"capsule\",\"size\":%.9g", i ? "," : "", i, bits >> 23,
                    mem_rf32(hp + HP_SIZE));
            // world ends from the part's clCapsule (the bone matrix applied to the bone-local start/end)
            uint32_t cl = cl_shape(module(f, MOD_HIT) + HIT_COLLISION, 0, i);
            if (cl && mem_r32(cl + CL_POS) != 0xCCCCCCCCu) { put_v3(o, "a", cl + CL_POS); put_v3(o, "b", cl + CL_POS2); }
            // (research) the capsule's own radius, the one the hit test reads: x.brawl.radius below
            float cl_r = cl && mem_r32(cl + CL_POS) != 0xCCCCCCCCu ? mem_rf32(cl + CL_RADIUS) : -1.0f;
            float cl_s = cl && mem_r32(cl + CL_POS) != 0xCCCCCCCCu ? mem_rf32(cl + CL_SCALE) : -1.0f;
            // (research) the capsule's scale vector, the bone matrix's column lengths (clCapsule::update): clCapsule::check takes
            // chkCapsuleScale's directional path when its parts differ by 0.001 or more, else chkCapsuleSameScale with the x part
            bool cl_ok = cl && mem_r32(cl + CL_POS) != 0xCCCCCCCCu;
            if (st >= 0 && st <= 2) fprintf(o, ",\"state\":\"%s\"", k_hurt_state[st]);
            fprintf(o, ",\"x\":{\"brawl\":{\"start\":[%.9g,%.9g,%.9g],\"end\":[%.9g,%.9g,%.9g],\"part\":%u,\"height\":%u,\"status\":%d,"
                       "\"radius\":%.9g,\"scale\":%.9g,\"svec\":[%.9g,%.9g,%.9g]}}}",
                    mem_rf32(hp + HP_START), mem_rf32(hp + HP_START + 4), mem_rf32(hp + HP_START + 8), mem_rf32(hp + HP_END),
                    mem_rf32(hp + HP_END + 4), mem_rf32(hp + HP_END + 8), (bits >> 21) & 3, (bits >> 19) & 3,
                    (int32_t)mem_r32(hp + HP_STATUS), cl_r, cl_s, cl_ok ? mem_rf32(cl + CL_SVEC) : -1.0f,
                    cl_ok ? mem_rf32(cl + CL_SVEC + 4) : -1.0f, cl_ok ? mem_rf32(cl + CL_SVEC + 8) : -1.0f);
        }
        fputs("]", o);
    }
}

// --- research: BRAWL_PROBE_TRACEFN="addr,addr,..." (hex) logs r3-r8, f1-f3 and LR at those addresses,
// naming pointers into live fighters ("p1.mod14+0" = port 1's module 14). This is how the hit hooks
// above were identified; it reads registers only.

#define MAX_TRACEFN 16
static uint32_t s_tracefn[MAX_TRACEFN];
static int s_ntracefn;

// "p<port>.<what>" for a pointer into a live fighter (object, accesser or module), else hex.
static const char *describe_ptr(uint32_t p, char *buf, size_t n)
{
    ft_ref f[MAX_FT];
    int nf = list_fighters(f, MAX_FT);
    for (int i = 0; i < nf; i++) {
        uint32_t ma = mem_r32(f[i].fighter + SO_MODULE_ACCESSER);
        if (p - f[i].fighter < 0x100) { snprintf(buf, n, "p%d.ft+%x", f[i].player, p - f[i].fighter); return buf; }
        if (p - ma < 0x100) { snprintf(buf, n, "p%d.ma+%x", f[i].player, p - ma); return buf; }
        for (uint32_t s = 0; s < 52; s++) {
            uint32_t m = mem_r32(f[i].modules + 4 * s);
            if (in_ram(m) && p - m < 0x40) { snprintf(buf, n, "p%d.mod%u+%x", f[i].player, s, p - m); return buf; }
        }
    }
    snprintf(buf, n, "%08x", p);
    return buf;
}

static void trace_fn(uint32_t pc)
{
    char b[8][32];
    for (int i = 0; i < 6; i++) describe_ptr(g_host->get_gpr(3 + i), b[i], sizeof b[i]);
    probe_log("brawl: t%ld %08x lr=%08x r3=%s r4=%s r5=%s r6=%s r7=%s r8=%s f1=%.9g f2=%.9g f3=%.9g f4=%.9g f5=%.9g f6=%.9g",
              FX_TICK, pc, g_host->get_lr(), b[0], b[1], b[2], b[3], b[4], b[5], g_host->get_fpr(1), g_host->get_fpr(2),
              g_host->get_fpr(3), g_host->get_fpr(4), g_host->get_fpr(5), g_host->get_fpr(6));
}

// --- research: BRAWL_PROBE_PEEK="tick,port,path;..." dumps memory at the start of that tick (before
// it runs, i.e. the state the previous tick left). A path starts at "m<slot>" (module slot, decimal),
// "ft" (the Fighter) or "@<hex>" (an address), then "+<hex>" adds, "*" dereferences, and ":<hex>"
// ends it with the byte count to dump (words, with floats). BRAWL_PROBE_CODE="addr:len,..." dumps
// code words once (for disassembly with llvm-mc). Research only; reads memory.

static void peek_path(const ft_ref *f, const char *path)
{
    uint32_t a = 0, len = 0x40;
    const char *p = path;
    if (!strncmp(p, "ft", 2)) { a = f->fighter; p += 2; }
    else if (*p == 'm') { a = module(f, 4 * (uint32_t)strtoul(p + 1, (char **)&p, 10)); }
    else if (*p == '@') { a = (uint32_t)strtoul(p + 1, (char **)&p, 16); }
    while (*p) {
        if (*p == '+') a += (uint32_t)strtoul(p + 1, (char **)&p, 16);
        else if (*p == '*') { a = mem_r32(a); p++; }
        else if (*p == ':') { len = (uint32_t)strtoul(p + 1, (char **)&p, 16); break; }
        else break;
    }
    if (!in_ram(a)) { probe_log("brawl: peek t%ld p%d %s: %08x not in RAM", s_tick, f->player, path, a); return; }
    for (uint32_t o = 0; o < len; o += 16) {
        char line[256];
        int n = snprintf(line, sizeof line, "brawl: peek t%ld p%d %s %08x +%03x:", s_tick, f->player, path, a + o, o);
        for (uint32_t k = 0; k < 16 && o + k < len; k += 4) {
            uint32_t w = mem_r32(a + o + k);
            union { uint32_t u; float f; } v = { w };
            n += snprintf(line + n, sizeof line - (size_t)n, " %08x(%.6g)", w, v.f);
        }
        probe_log("%s", line);
    }
}

static void research_peek(void)
{
    // the spec is parsed once (it may list thousands of peeks: one item per tick and address)
    typedef struct { long t; int port; char path[64]; } peek_item;
    static peek_item *items;
    static int nitems = -1;
    if (nitems < 0) {
        nitems = 0;
        const char *spec = getenv("BRAWL_PROBE_PEEK");
        if (!spec) return;
        size_t n = strlen(spec);
        char *buf = malloc(n + 1);
        items = malloc(sizeof *items * (n / 6 + 1));
        if (!buf || !items) { free(buf); return; }
        memcpy(buf, spec, n + 1);
        for (char *item = strtok(buf, ";"); item; item = strtok(NULL, ";")) {
            peek_item *it = &items[nitems];
            if (sscanf(item, "%ld,%d,%63s", &it->t, &it->port, it->path) == 3) nitems++;
        }
        free(buf);
    }
    for (int i = 0; i < nitems; i++) {
        if (items[i].t != s_tick) continue;
        ft_ref fb[MAX_FT];
        const ft_ref *f = fighter_of_port(items[i].port, fb);
        if (f) peek_path(f, items[i].path);
    }
}

// BRAWL_PROBE_WATCH="addr:words,addr:words,..." (hex) logs those words every tick ("brawl: watch t<tick> <addr> w w .."): a
// stage gimmick's fields over time (research/brawl/stages.md), read only. The heap is laid out the same way on every boot of
// the same script, so addresses read off a dump of one run hold for the next.
static void research_watch(void)
{
    const char *spec = getenv("BRAWL_PROBE_WATCH");
    if (!spec) return;
    for (const char *p = spec; *p;) {
        char *end;
        uint32_t a = (uint32_t)strtoul(p, &end, 16), n = 1;
        if (end == p) break;
        if (*end == ':') n = (uint32_t)strtoul(end + 1, &end, 16);
        char line[1024];
        int k = snprintf(line, sizeof line, "brawl: watch t%ld %08x", s_tick, a);
        for (uint32_t i = 0; i < n && k < (int)sizeof line - 12; i++) k += snprintf(line + k, sizeof line - (size_t)k, " %08x", in_ram(a + 4 * i) ? mem_r32(a + 4 * i) : 0u);
        probe_log("%s", line);
        p = *end == ',' ? end + 1 : end;
    }
}

static void research_code(void)
{
    static int done;
    const char *spec = getenv("BRAWL_PROBE_CODE");
    if (!spec || done) return;
    done = 1;
    for (const char *p = spec; *p;) {
        char *end;
        uint32_t a = (uint32_t)strtoul(p, &end, 16), n = 0x40;
        if (end == p) break;
        if (*end == ':') n = (uint32_t)strtoul(end + 1, &end, 16);
        for (uint32_t o = 0; o < n; o += 4) probe_log("brawl: code %08x %08x", a + o, mem_r32(a + o));
        p = *end == ',' ? end + 1 : end;
    }
}

// BRAWL_PROBE_POKE="tick:addr=word,..." (hex address and word; "tick!:" for that tick only) writes those words at the start of that tick and of
// every later one, e.g. sndSystem's music volume (+0x700, the float setBGMVol stores) to 0 for a dump of the
// match's other sounds alone. Research only: it changes the game's state, so a trace taken with it isn't a test's.
static void research_poke(void)
{
    const char *spec = getenv("BRAWL_PROBE_POKE");
    if (!spec) return;
    char *end;
    long t = strtol(spec, &end, 10);
    bool once = *end == '!';   // "tick!:..." writes at that tick only (a stage timer cut once: research/brawl/stages.md)
    if (once) end++;
    if (*end != ':' || s_tick < t || (once && s_tick != t)) return;
    for (const char *p = end + 1; *p;) {
        uint32_t a = (uint32_t)strtoul(p, &end, 16);
        if (end == p || *end != '=') break;
        uint32_t w = (uint32_t)strtoul(end + 1, &end, 16);
        if (in_ram(a)) mem_w32(a, w);
        p = *end == ',' ? end + 1 : end;
    }
}

// BRAWL_PROBE_DUMP="tick:path" writes MEM1 (path.mem1, 0x80000000, 24 MB) and MEM2 (path.mem2,
// 0x90000000, 64 MB) raw at the start of that tick, for offline disassembly (tools/brawl_disasm.py:
// the fighter and article code lives in modules loaded during the match). In an adventure level
// (--adventure-level) the tick is the trace's level frame ("frame"). Research only.
static void research_dump_at(long now)
{
    static int done;
    const char *spec = getenv("BRAWL_PROBE_DUMP");
    if (!spec || done) return;
    char *end;
    long t = strtol(spec, &end, 10);
    if (*end != ':' || t != now) return;
    done = 1;
    static const struct { const char *ext; uint32_t base, size; } k_mem[] = {
        { "mem1", 0x80000000u, 0x01800000u }, { "mem2", 0x90000000u, 0x04000000u } };
    for (int m = 0; m < 2; m++) {
        char path[1024];
        snprintf(path, sizeof path, "%s.%s", end + 1, k_mem[m].ext);
        FILE *f = fopen(path, "wb");
        if (!f) { probe_log("brawl: dump: cannot open %s", path); return; }
        for (uint32_t o = 0; o < k_mem[m].size; o += 4) {
            uint32_t w = mem_r32(k_mem[m].base + o);
            uint8_t b[4] = { (uint8_t)(w >> 24), (uint8_t)(w >> 16), (uint8_t)(w >> 8), (uint8_t)w };
            fwrite(b, 1, 4, f);
        }
        fclose(f);
        probe_log("brawl: dump t%ld %s", now, path);
    }
}
static void research_dump(void) { research_dump_at(s_tick); }

// --- effect-spawn probe (opt-in: BRAWL_PROBE_FX=1, or "ec" to add the ecMgr::setEffect chokepoint) ---
// docs/porting/brawl-facts.md "Effect-spawn probe". One JSONL line per effect/shake/quake request in the sidecar file
// <out minus .jsonl>.fx.jsonl (nothing is added to the trace rows). Every hook only READS registers and memory, at
// function entry. `tick` is the same counter the trace rows' `tick` use (an event of row T has tick T).
// Argument registers follow the BrawlHeaders prototypes (this = r3, ints/pointers r4.., floats f1..); the raw
// registers are logged too ("r": r4..r10, "f": f1..f3) so a mis-read argument can be checked against them.
// Effect id = (ef file << 16) | index (ecMgr::setEffect: `srawi r5, r4, 16`).
#define FX_EFFECT_MODULE_ACCESSER 0x44u   // soEffectModuleImpl+0x44: the owner's soModuleAccesser
typedef struct { uint32_t addr; const char *name; int idreg, nodereg, posreg, rotreg; uint32_t skip_lo, skip_hi; } fx_hook;
// idreg: GPR holding the effect id (0 = none); nodereg/posreg/rotreg: GPR (0 = none). Scale = f1.
// skip_lo/hi: return-address range of a wrapper that is itself hooked (not logged twice).
static const fx_hook k_fx[] = {
    { 0x807A30C4u, "req",              4, 0, 5, 6, 0, 0 },   // req(id, pos*, rot*, scale, u32, int)
    { 0x807A3230u, "req2D",            4, 0, 5, 6, 0, 0 },   // req2D(id, pos*, rot*, scale, u32)
    { 0x807A32CCu, "reqNode",          4, 5, 6, 7, 0, 0 },   // req(id, node, pos*, rot*, scale, posRange*, rotRange*, bool, u32); calls the next
    { 0x807A3338u, "reqNodeRef",       4, 5, 7, 8, 0x807A32CCu, 0x807A3338u },   // req(id, node, int*, pos*, rot*, scale, ...)
    { 0x807A3BD8u, "reqAttachGround",  4, 0, 6, 7, 0, 0 },   // (id, int*, pos*, rot*, scale, rotRange*, u32)
    { 0x807A3DC0u, "reqFollow",        4, 5, 6, 7, 0, 0 },   // (id, node, pos*, rot*, scale, bool, u32, idAdd, int)
    { 0x807A41D8u, "reqContinual",     4, 5, 0, 0, 0, 0 },   // (id, float, node, bool, index)
    { 0x807A43D0u, "reqTime",          4, 0, 6, 7, 0, 0 },   // (id, time, pos*, rot*, scale, u32)
    { 0x807A4484u, "reqTimeFollow",    4, 6, 7, 8, 0, 0 },   // (id, time, node, pos*, rot*, scale, u32)
    { 0x807A479Cu, "reqEmit",          4, 0, 0, 0, 0, 0 },   // (id, u32)
    { 0x807A4D94u, "reqCommon",        0, 0, 0, 0, 0, 0 },   // (float, index): the owner's own common-effect script
    { 0x807A5380u, "reqScreen",        0, 0, 0, 0, 0, 0 },   // (index)
    { 0x807A491Cu, "reqAfterImage",    0, 0, 0, 0, 0, 0 },   // sword trace
    { 0x807734A4u, "shakeReq",         0, 0, 0, 0, 0, 0 },   // soShakeModuleImpl::req(kind, frames, bool, ?, vec*)
    { 0x8085BB54u, "dmgReqShake",      0, 0, 0, 0, 0, 0 },   // ftDamageEffectorImpl::reqShake
    { 0x8085BDCCu, "dmgReqUniqEffect", 0, 0, 0, 0, 0, 0 },
    { 0x8085BC9Cu, "dmgReqCommonEffect", 0, 0, 0, 0, 0, 0 },
    { 0x8085BEB0u, "dmgReqEffectScreen", 0, 0, 0, 0, 0, 0 },
    { 0x8085BFECu, "dmgReqQuake",      0, 0, 0, 0, 0, 0 },
    { 0x8076B6F0u, "dmgReqCommonEffectParam", 0, 0, 0, 0, 0, 0 },
    { 0x8076BBFCu, "dmgReqInvincibleEffect", 0, 0, 0, 0, 0, 0 },
    { 0x8076BB50u, "dmgReqBeatDownEffect", 0, 0, 0, 0, 0, 0 },
    { 0x807612C8u, "sndModPlay",       4, 0, 0, 0, 0, 0 },   // soSoundModuleImpl::playSE(sndId, ...): the owner's logical sound id
    { 0x807613B8u, "sndModPlayNo3d",   4, 0, 0, 0, 0, 0 },
    { 0x807614DCu, "sndModPlayStatus", 4, 0, 0, 0, 0, 0 },
    { 0x80079718u, "sndPlay3d",       4, 0, 0, 0, 0, 0 },   // snd3DGenerator::playSE(id, ...): positioned sounds
    { 0x800742B0u, "sndPlay",         4, 0, 0, 0, 0, 0 },   // sndSystem::playSE(id, ...): every sound start (the chain field has the callers' return addresses)
    { 0x8009D564u, "cmReqQuake",       0, 0, 0, 0, 0, 0 },   // cmQuake::reqQuake (camera)
};
#define FX_EC_SET_EFFECT 0x8005F814u   // ecMgr::setEffect: every request ends here (BRAWL_PROBE_FX=ec)
static long s_fx_n;

static void fx_num(FILE *o, double v)   // JSON has no inf/nan
{
    if (v == v && v - v == 0) fprintf(o, "%.9g", v);
    else fputs("null", o);
}

static int fx_ptr3(uint32_t a, float *v)
{
    if (!in_ram(a) || (a & 3)) return 0;
    for (int i = 0; i < 3; i++) {
        v[i] = mem_rf32(a + 4u * (uint32_t)i);
        if (!(v[i] > -1e7f && v[i] < 1e7f)) return 0;   // also false for NaN
    }
    return 1;
}

static void fx_put3(FILE *o, const char *key, uint32_t a)
{
    float v[3];
    if (fx_ptr3(a, v)) fprintf(o, ",\"%s\":[%.9g,%.9g,%.9g]", key, v[0], v[1], v[2]);
}

// "name@Class" of the function an address is in, or "" (code in a relocatable module without map names).
static const char *fx_fname(uint32_t a, char *buf, size_t n)
{
    uint32_t off;
    const char *s = symbols_lookup(a, &off);
    buf[0] = 0;
    if (!s) return buf;
    size_t k = 0;
    for (; s[k] && s[k] != '/' && k + 1 < n; k++) buf[k] = s[k];
    buf[k] = 0;
    const char *cls = strchr(s, '[');
    const char *e = cls ? strchr(cls, ']') : NULL;
    if (e && k + (size_t)(e - cls) + 2 < n) {
        buf[k++] = '@';
        memcpy(buf + k, cls + 1, (size_t)(e - cls - 1));
        k += (size_t)(e - cls - 1);
        buf[k] = 0;
    }
    return buf;
}

// --- effect lifetimes (BRAWL_PROBE_FX contains "life"; implies "ec"): ecMgr's slot array ([mgr+0x60], [mgr+0x64] slots of 132 bytes = ecEffectWork;
// a slot is live while its handle [slot+0x7c] is nonzero). Scanned at every tick boundary: a handle first seen is logged "ecNew" (slot pos/rot/scale,
// parent [+0x50], node [+0x54], flags [+0x56], state [+0x58]); a handle gone is "ecEnd" (tick = the first tick it was absent, with its last seen
// counters [+0x24]/[+0x28]/[+0x3c], state); handles live when the run stops are "ecAlive". The setEffect rows carry "handle" = the handle the
// request gets (matches ecNew). The scan only reads memory.
#define FXL_MAX 1024
#define FX_ECMGR_SLOTS 0x60u
#define FX_ECMGR_NSLOTS 0x64u
#define FX_ECMGR_HANDLE 0x7Cu
#define FX_SLOT_SIZE 132u
static uint32_t s_ecmgr;
static int s_fx_life;
static struct { uint32_t h, slot; long born; uint32_t c24, c28, c3c, st; uint32_t pe, pa, pp; } s_fxl[FXL_MAX];
static int s_fx_ptcl;
static int s_nfxl;

static void fxl_row(const char *fn, long tick, uint32_t slot, uint32_t h, long born)
{
    FILE *o = s_fxout;
    uint32_t res = mem_r32(slot + 0x30);
    uint32_t file = in_ram(res) ? mem_r32(res + 0x10) : 0xFFFFu;
    fprintf(o, "{\"tick\":%ld,\"fn\":\"%s\",\"handle\":%u,\"idx\":%u,\"file\":%u,\"born\":%ld", tick, fn, h, mem_r32(slot + 0x2c), file, born);
    fprintf(o, ",\"pos\":[%.9g,%.9g,%.9g],\"rot\":[%.9g,%.9g,%.9g],\"scl\":[%.9g,%.9g,%.9g]", mem_rf32(slot), mem_rf32(slot + 4), mem_rf32(slot + 8),
            mem_rf32(slot + 0xc), mem_rf32(slot + 0x10), mem_rf32(slot + 0x14), mem_rf32(slot + 0x18), mem_rf32(slot + 0x1c), mem_rf32(slot + 0x20));
    fprintf(o, ",\"parent\":%u,\"node\":%u,\"flags\":%u,\"state\":%u,\"c24\":%u,\"c28\":%u,\"c3c\":%d,\"nptcl\":%u,\"model\":%u}\n", mem_r32(slot + 0x50),
            mem_r16(slot + 0x54), mem_r16(slot + 0x56), mem_r8(slot + 0x58), mem_r32(slot + 0x24), mem_r32(slot + 0x28), (int32_t)mem_r32(slot + 0x3c),
            mem_r32(slot + 0x38), mem_r32(slot + 0x44));
}

// Sword/weapon traces (ecTraceMgr at ecMgr+0x98: list head [+0], next [trace+0x20]; ecTrace fields from the lifted ecTrace::update_just / renderXlu):
// one "ecTrace" row per live trace per tick with the ring buffer ([trace+0] -> count entries of 24 bytes = two points).
static float fx_fin(float v) { return v == v && v - v == 0.0f ? v : 0.0f; }
static void fxl_traces(long tick)
{
    uint32_t t = mem_r32(s_ecmgr + 0x98);
    for (int guard = 0; in_ram(t) && guard < 64; guard++, t = mem_r32(t + 0x20)) {
        FILE *o = s_fxout;
        uint32_t ring = mem_r32(t), n = mem_r16(t + 8);
        fprintf(o, "{\"tick\":%ld,\"fn\":\"ecTrace\",\"id\":%u,\"group\":%u,\"n\":%u,\"filled\":%u,\"cur\":%u,\"flags\":%u,\"state\":%u,\"age\":%u,\"fade\":%.9g,\"fadeStep\":%.9g,"
                "\"hold\":%d,\"fadeLen\":%d,\"tex\":%u,\"node\":[%u,%u],\"tube\":%u,\"radius\":%.9g,\"col\":[%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u],"
                "\"off1\":[%.9g,%.9g,%.9g],\"off2\":[%.9g,%.9g,%.9g],\"half\":%.9g,\"attach\":%u",
                tick, mem_r32(t + 0x24), mem_r32(t + 0x28), n, mem_r16(t + 0xa), mem_r16(t + 0xc), mem_r8(t + 0xe), mem_r8(t + 0xf), mem_r32(t + 0x10),
                fx_fin(mem_rf32(t + 0x14)), fx_fin(mem_rf32(t + 0x78)), (int32_t)mem_r32(t + 0x7c), (int32_t)mem_r32(t + 0x80), mem_r32(t + 0x40), mem_r16(t + 0x48), mem_r16(t + 0x4a),
                mem_r8(t + 0x70), mem_rf32(t + 0x74), mem_r8(t + 0x30), mem_r8(t + 0x31), mem_r8(t + 0x32), mem_r8(t + 0x33), mem_r8(t + 0x34), mem_r8(t + 0x35),
                mem_r8(t + 0x36), mem_r8(t + 0x37), mem_r8(t + 0x38), mem_r8(t + 0x39), mem_r8(t + 0x3a), mem_r8(t + 0x3b), mem_r8(t + 0x3c), mem_r8(t + 0x3d),
                mem_r8(t + 0x3e), mem_r8(t + 0x3f), mem_rf32(t + 0x4c), mem_rf32(t + 0x50), mem_rf32(t + 0x54), mem_rf32(t + 0x58), mem_rf32(t + 0x5c),
                mem_rf32(t + 0x60), mem_rf32(t + 0x18), mem_r32(t + 0x2c));
        fputs(",\"ring\":[", o);
        if (in_ram(ring) && n > 0 && n < 64)
            for (uint32_t i = 0; i < n * 6; i++) { float fv = mem_rf32(ring + 4 * i); fprintf(o, "%s%.7g", i ? "," : "", fv == fv && fv - fv == 0.0f ? fv : 0.0f); }
        fputs("]}\n", o);
    }
}

// BRAWL_PROBE_FX containing "ptcl": a row "ecPt" whenever a live slot's nw4r effect changes its (emitters, active emitters, particles) counts: the efParticle
// ([slot+0x34] array, [slot+0x38] count) holds a HandleBase at +0x4c ([+0] serial, [+4] the Effect); the Effect lists its emitters at +0x24 (nw4r ut::List:
// head [+0], offset u16 [+0xa], next of obj = [obj+offset+4]), each emitter its particle managers at +0xc0; PM particle count u16 [+0x40]; state [+0xc] 1 = active.
static void fxl_ptcl(long tick, uint32_t slot, uint32_t h, int k)
{
    uint32_t arr = mem_r32(slot + 0x34), cnt = mem_r32(slot + 0x38), ne = 0, na = 0, np = 0;
    if (!in_ram(arr) || cnt > 8) return;
    for (uint32_t i = 0; i < cnt; i++) {
        uint32_t ep = mem_r32(arr + 4 * i);
        if (!in_ram(ep)) continue;
        uint32_t hb = ep + 0x4c, fx = mem_r32(hb + 4);
        if (!in_ram(fx) || mem_r32(fx + 8) != mem_r32(hb)) continue;
        uint32_t eoff = mem_r16(fx + 0x24 + 0xa), em = mem_r32(fx + 0x24);
        for (int ei = 0; in_ram(em) && ei < 256; ei++, em = mem_r32(em + eoff + 4)) {
            ne++;
            if (mem_r32(em + 0xc) == 1) na++;
            uint32_t poff = mem_r16(em + 0xc0 + 0xa), pm = mem_r32(em + 0xc0);
            for (int pi = 0; in_ram(pm) && pi < 64; pi++, pm = mem_r32(pm + poff + 4)) np += mem_r16(pm + 0x40);
        }
    }
    if (ne == s_fxl[k].pe && na == s_fxl[k].pa && np == s_fxl[k].pp) return;
    s_fxl[k].pe = ne, s_fxl[k].pa = na, s_fxl[k].pp = np;
    fprintf(s_fxout, "{\"tick\":%ld,\"fn\":\"ecPt\",\"handle\":%u,\"idx\":%u,\"file\":%u,\"age\":%ld,\"nem\":%u,\"nact\":%u,\"npt\":%u}\n", tick, h,
            mem_r32(slot + 0x2c), in_ram(mem_r32(slot + 0x30)) ? mem_r32(mem_r32(slot + 0x30) + 0x10) : 0xFFFFu, tick - s_fxl[k].born, ne, na, np);
}

static void fxl_scan(long tick)
{
    if (!s_fx_life || !s_fxout || !in_ram(s_ecmgr)) return;
    fxl_traces(tick);
    uint32_t arr = mem_r32(s_ecmgr + FX_ECMGR_SLOTS), n = mem_r32(s_ecmgr + FX_ECMGR_NSLOTS);
    if (!in_ram(arr) || n > 4096) return;
    uint32_t seen[FXL_MAX]; int ns = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t slot = arr + i * FX_SLOT_SIZE, h = mem_r32(slot + FX_ECMGR_HANDLE);
        if (!h) continue;
        if (ns < FXL_MAX) seen[ns++] = h;
        int k = 0;
        while (k < s_nfxl && s_fxl[k].h != h) k++;
        if (k == s_nfxl) {
            if (s_nfxl >= FXL_MAX) continue;
            s_fxl[s_nfxl].h = h, s_fxl[s_nfxl].born = tick, s_fxl[s_nfxl].pe = s_fxl[s_nfxl].pa = s_fxl[s_nfxl].pp = 0xFFFFFFFFu;
            s_nfxl++;
            fxl_row("ecNew", tick, slot, h, tick);
        }
        if (s_fx_ptcl) fxl_ptcl(tick, slot, h, k);
        s_fxl[k].slot = slot, s_fxl[k].c24 = mem_r32(slot + 0x24), s_fxl[k].c28 = mem_r32(slot + 0x28), s_fxl[k].c3c = mem_r32(slot + 0x3c), s_fxl[k].st = mem_r8(slot + 0x58);
    }
    for (int k = 0; k < s_nfxl;) {
        int alive = 0;
        for (int j = 0; j < ns; j++) alive |= seen[j] == s_fxl[k].h;
        if (alive) { k++; continue; }
        // the slot's fields are as at the last scan except the handle (cleared)
        fxl_row("ecEnd", tick, s_fxl[k].slot, s_fxl[k].h, s_fxl[k].born);
        s_fxl[k] = s_fxl[--s_nfxl];
    }
}

static void fxl_finish(void)
{
    if (!s_fx_life || !s_fxout) return;
    for (int k = 0; k < s_nfxl; k++) fxl_row("ecAlive", s_tick, s_fxl[k].slot, s_fxl[k].h, s_fxl[k].born);
    s_nfxl = 0;
}

// One-off memory chase for reverse engineering a module's data: the words at `addr`, then (to `depth`) the words at each RAM pointer among them.
static void fx_chase(FILE *o, uint32_t addr, int depth, int *budget)
{
    if (depth < 0 || *budget <= 0 || !in_ram(addr)) return;
    (*budget)--;
    fprintf(o, "{\"tick\":%ld,\"fn\":\"chase\",\"addr\":%u,\"w\":[", s_tick, addr);
    uint32_t w[24];
    for (int i = 0; i < 24; i++) { w[i] = mem_r32(addr + 4u * (uint32_t)i); fprintf(o, "%s%u", i ? "," : "", w[i]); }
    fputs("]}\n", o);
    for (int i = 0; i < 24; i++)
        if (w[i] >= 0x80c00000u && w[i] < 0x81800000u && (w[i] & 3) == 0 && w[i] != addr) fx_chase(o, w[i], depth - 1, budget);
}

static void fx_open(void)
{
    const char *e = getenv("BRAWL_PROBE_FX");
    if (!e || !*e || !strcmp(e, "0")) return;
    s_fx_ptcl = strstr(e, "ptcl") != NULL;
    s_fx_life = strstr(e, "life") != NULL || s_fx_ptcl;
    s_fx = strstr(e, "ec") || s_fx_life ? 2 : 1;
    char path[1024];
    snprintf(path, sizeof path, "%s", s_args.out);
    size_t n = strlen(path);
    if (n > 6 && !strcmp(path + n - 6, ".jsonl")) path[n - 6] = 0;
    strncat(path, ".fx.jsonl", sizeof path - strlen(path) - 1);
    s_fxout = fopen(path, "w");
    if (!s_fxout) { probe_log("brawl: fx: cannot open %s", path); s_fx = 0; return; }
    setvbuf(s_fxout, NULL, _IOFBF, 1 << 16);
    probe_log("brawl: fx: effect-spawn probe on, writing %s", path);
}

static int fx_is_hook(uint32_t pc)
{
    if (!s_fx) return 0;
    if (pc == FX_EC_SET_EFFECT) return s_fx == 2;
    for (size_t i = 0; i < sizeof k_fx / sizeof *k_fx; i++)
        if (pc == k_fx[i].addr) return 1;
    return 0;
}

static void fx_on_hook(uint32_t pc)
{
    if ((!s_setup_done && !s_adv_level_on) || FX_TICK < 0 || !s_fxout) return;   // (an adventure level has no versus setup: its own flag and row counter)
    static const fx_hook ec = { FX_EC_SET_EFFECT, "ecSetEffect", 4, 0, 0, 0, 0, 0 };
    const fx_hook *h = pc == FX_EC_SET_EFFECT ? &ec : NULL;
    for (size_t i = 0; !h && i < sizeof k_fx / sizeof *k_fx; i++)
        if (pc == k_fx[i].addr) h = &k_fx[i];
    if (!h) return;
    uint32_t md_t = 0, md_lo = 0, md_n = 0;
    uint32_t md_chase = 0;
    uint32_t lr = g_host->get_lr();
    if (h->skip_lo && lr >= h->skip_lo && lr < h->skip_hi) {   // the wrapper logged it; the inner call shows the random ranges it adds
        if (h->addr == 0x807A3338u) {
            fprintf(s_fxout, "{\"tick\":%ld,\"fn\":\"reqNodeIn\"", FX_TICK);
            fx_put3(s_fxout, "p7", g_host->get_gpr(7));
            fx_put3(s_fxout, "p8", g_host->get_gpr(8));
            fx_put3(s_fxout, "p9", g_host->get_gpr(9));
            fx_put3(s_fxout, "p10", g_host->get_gpr(10));
            fprintf(s_fxout, ",\"id\":%u}\n", g_host->get_gpr(4));
        }
        return;
    }
    FILE *o = s_fxout;
    uint32_t r3 = g_host->get_gpr(3);
    fprintf(o, "{\"tick\":%ld,\"game_frame\":%ld,\"fn\":\"%s\"", FX_TICK, FX_TICK + 3, h->name);
    // Owner: the effect module's accesser (+0x44) for soEffectModuleImpl methods; the effector methods are
    // handed the victim's accesser or module in r4/r5.
    int port = -1, art = -1;
    int in_effect = h->addr >= 0x807A0000u && h->addr < 0x807A6000u;
    uint32_t cand[3] = { in_effect && in_ram(r3) ? mem_r32(r3 + FX_EFFECT_MODULE_ACCESSER) : r3, g_host->get_gpr(4), g_host->get_gpr(5) };
    for (int c = 0; c < 3 && port < 0 && art < 0; c++) {
        if (!in_ram(cand[c])) continue;
        port = port_of_ptr(cand[c]);
        if (port < 0) art = wn_of_ptr(cand[c]);
    }
    if (art >= 0) {
        uint32_t wn = s_wn[art].wn;
        int is_item = s_wn[art].is_item;
        int kind = is_item ? 1000 + (int32_t)mem_r32(wn + BI_KIND) : (int32_t)mem_r32(wn + WN_KIND);
        int nk = (int)(sizeof kBrawlWeaponKindNames / sizeof *kBrawlWeaponKindNames);
        port = wn_owner_port(wn);
        fprintf(o, ",\"art\":%u,\"art_kind\":%d", s_wn[art].id, kind);
        if (!is_item && kind >= 0 && kind < nk && kBrawlWeaponKindNames[kind][0]) fprintf(o, ",\"art_name\":\"%s\"", kBrawlWeaponKindNames[kind]);
    }
    fprintf(o, ",\"owner\":%d", port);
    if (pc == FX_EC_SET_EFFECT && in_ram(r3)) {
        s_ecmgr = r3;
        fprintf(o, ",\"handle\":%u", mem_r32(r3 + FX_ECMGR_HANDLE) + 1);
    }
    if (h->idreg) {
        uint32_t id = g_host->get_gpr(h->idreg);
        fprintf(o, ",\"id\":%u,\"file\":%u,\"idx\":%u", id, id >> 16, id & 0xFFFF);
    }
    if (h->nodereg) fprintf(o, ",\"node\":%d", (int32_t)g_host->get_gpr(h->nodereg));
    if (h->posreg) fx_put3(o, "pos", g_host->get_gpr(h->posreg));
    if (h->rotreg) fx_put3(o, "rot", g_host->get_gpr(h->rotreg));
    if (h->addr == 0x807A32CCu) {   // reqNode: random ranges added to the pos / rot (r8 / r9; the int-ref variant is logged through this one)
        fx_put3(o, "prange", g_host->get_gpr(8));
        fx_put3(o, "rrange", g_host->get_gpr(9));
    }
    if (h->idreg && pc != FX_EC_SET_EFFECT && h->addr != 0x807A41D8u && h->addr != 0x807A479Cu) {
        fputs(",\"scale\":", o);
        fx_num(o, g_host->get_fpr(1));
    }
    if (h->addr == 0x807A4D94u && in_ram(r3)) {   // reqCommon: the owner's effect-module data (table [+0x6c], script area [+0x70], body points [+0x60])
        uint32_t t = mem_r32(r3 + 0x6c), bp = mem_r32(r3 + 0x60), sc = in_ram(t) ? mem_r32(t + 8u * g_host->get_gpr(4)) : 0;
        fprintf(o, ",\"mod\":{\"p6c\":%u,\"p70\":%u,\"p60\":%u", t, sc, bp);
        if (in_ram(t)) { fputs(",\"tab\":[", o); for (int i = 0; i < 40; i++) fprintf(o, "%s%u", i ? "," : "", mem_r32(t + 4u * (uint32_t)i)); fputc(']', o); }
        if (in_ram(sc)) { fputs(",\"scr\":[", o); for (int i = 0; i < 160; i++) fprintf(o, "%s%u", i ? "," : "", mem_r32(sc + 4u * (uint32_t)i)); fputc(']', o); }
        if (in_ram(bp)) {
            uint32_t e = mem_r32(bp), n = mem_r32(bp + 4);
            fprintf(o, ",\"bp_n\":%u", n);
            if (in_ram(e) && n <= 64) { fputs(",\"bp\":[", o); for (uint32_t i = 0; i < n * 5; i++) fprintf(o, "%s%u", i ? "," : "", mem_r32(e + 4u * i)); fputc(']', o); }
        }
        fputc('}', o);
        static uint32_t dumped[8]; static int ndumped;
        int seen = 0;
        for (int i = 0; i < ndumped; i++) seen |= dumped[i] == t;
        if (!seen && ndumped < 8 && in_ram(t)) {   // once per module table: the region the scripts live in, written after this row
            dumped[ndumped++] = t;
            uint32_t lo = 0xFFFFFFFFu, n = mem_r32(r3 + 0x70);
            for (uint32_t i = 0; i < n && i < 64; i++) { uint32_t q = mem_r32(t + 8u * i); if (in_ram(q) && q < lo) lo = q; }
            if (lo != 0xFFFFFFFFu && t > lo && t - lo < 0x10000) { md_t = t, md_lo = lo - 0x1000, md_n = n; }
        }
    }
    static int shake_chased;
    if (h->addr == 0x807734A4u && !shake_chased && in_ram(r3)) {   // soShakeModuleImpl::req: dump the module's term table once
        shake_chased = 1;
        md_chase = r3 + 0x14;
    }
    char nb[160];
    const char *from = fx_fname(lr, nb, sizeof nb);
    int script = lr >= 0x807A552Cu && lr < 0x807A90E4u;   // soEffectModuleImpl::notifyEventAnimCmd: the anim-cmd (PSA) interpreter
    fprintf(o, ",\"script\":%s,\"lr\":\"0x%08x\",\"from\":\"%s\"", script ? "true" : "false", lr, from);
    if (h->addr == 0x800742B0u || h->addr == 0x80079718u) {   // the callers: LR chain through the stack backchain
        uint32_t sp = g_host->get_gpr(1);
        fputs(",\"chain\":[", o);
        for (int i = 0; i < 6 && in_ram(sp); i++) {
            uint32_t back = mem_r32(sp), ra = in_ram(back) ? mem_r32(back + 4) : 0;
            if (!ra) break;
            fprintf(o, "%s\"0x%08x\"", i ? "," : "", ra);
            sp = back;
        }
        fputc(']', o);
    }
    fputs(",\"r\":[", o);
    for (int i = 4; i <= 10; i++) fprintf(o, "%s%u", i > 4 ? "," : "", g_host->get_gpr(i));
    fputs("],\"f\":[", o);
    for (int i = 1; i <= 3; i++) { if (i > 1) fputc(',', o); fx_num(o, g_host->get_fpr(i)); }
    fputs("]}\n", o);
    if (md_t) {
        fprintf(o, "{\"tick\":%ld,\"fn\":\"modData\",\"owner\":%d,\"base\":%u,\"table\":%u,\"n\":%u,\"words\":[", FX_TICK, port, md_lo, md_t, md_n);
        for (uint32_t a2 = md_lo; a2 < md_t + 8u * 48u; a2 += 4) fprintf(o, "%s%u", a2 > md_lo ? "," : "", mem_r32(a2));   // (the table's first 48 entries: the heal flash is 31)
        fputs("]}\n", o);
    }
    if (md_chase) { int budget = 60; fx_chase(o, mem_r32(md_chase), 4, &budget); }
    s_fx_n++;
}


// research: BRAWL_PROBE_NODEHOOK=addr (hex): at that function's entry with r3 = a model module of a live weapon (kind BRAWL_PROBE_NODES), log the
// world positions of its first nodes ("brawl: nodes t<tick> x,y,z;..." in the probe log): the matrices as the game has them at that
// point of the tick, which the end-of-tick items row does not show.
static uint32_t s_nodehook;
static void node_hook(void)
{
    uint32_t m = g_host->get_gpr(3);
    int k = wn_of_ptr(m);
    const char *spec = getenv("BRAWL_PROBE_NODES");
    int want = -1, cnt = 16;
    if (spec) sscanf(spec, "%d:%d", &want, &cnt);
    if (k < 0 || (int32_t)mem_r32(s_wn[k].wn + WN_KIND) != want) return;
    uint32_t scn = mem_r32(m + 0xc), arr = in_ram(scn) ? mem_r32(scn + 0xec) : 0;
    if (!in_ram(arr)) return;
    char b[4096];
    int n = 0;
    for (int i = 0; i < cnt && n < (int)sizeof b - 64; i++) {
        uint32_t a = arr + 48u * (uint32_t)i;
        n += snprintf(b + n, sizeof b - (size_t)n, "%.4g,%.4g;", mem_rf32(a + 12), mem_rf32(a + 28));
    }
    probe_log("brawl: nodes t%ld %s", s_tick, b);
}

// --- the adventure's enemies (--adventure: one trace line per game frame in the level; research/brawl/subspace_audit.md F1) ---
//
// The Subspace enemies are StageObjects whose class vtables (gfTask's, at +0x3C) lie in sora_enemy.rel (module 41). They are found by
// walking gfTaskScheduler's process lists at the entry of gfTaskScheduler::process (r3 = the scheduler; lists at +0x14 + 4 i for 17
// priorities, a task's next at +0x8: the loop in gfTaskScheduler::process 0x8002E578), i.e. the state after the previous frame's
// phases. Each enemy's module table is at +0x1B4 with the fighters' soModuleEnumeration slots (m41:3e50 writes its work module, slot
// 0x64, LA-Float 1 = the hit points), so the fighters' readers apply.
#define GF_TASK_SCHED_PROCESS 0x8002E578u   // gfTaskScheduler::process (r3 = this)
#define GF_TASK_SCHED_LISTS   0x14u         // the 17 process-list heads
#define GF_TASK_NEXT          0x8u
#define GF_TASK_VTABLE        0x3Cu
#define EM_MODULES            0x1B4u        // Enemy: the module table (soModuleEnumeration layout)
#define EM_MODULE_ID          41u           // sora_enemy.rel
// Enemy +0xAC: the enemy kind (live: 23 on every emPrim of level 030001, 15 on the emSpar; the m41:3e50 count check reads it)
#define EM_KIND               0xACu
#define EM_MAX                64
// Enemy +0x52E0: the four frame counters, 12 bytes each (gfGameFrameCounter {start frame, stop frame or 0, frames paused}: m41:a3c4 starts counter n, m41:a468 reads
// it; IC-Basic 21000 / 21001 / 21002 / 21008)
#define EM_COUNTERS           0x52E0u
// soModuleEnumeration slot 38: TargetSearch (soTargetSearchModuleImpl: units at +0x24, their number at +0x2c; a soTargetSearchUnit is 24 bytes: +0x8 its interval
// counter (gfGameFrameCounter), +0x14 its interval: soTargetSearchUnit::__ct 0x807B3A6C, initInterval 0x807B3B6C, isFoundTarget 0x807B4090)
#define MOD_TARGET_SEARCH     0x98u

static int em_vtable(uint32_t vt)
{
    static uint32_t lo[16], hi[16];
    static int n = -1;
    static uint32_t list_head;
    if (n <= 0 || mem_r32(OS_MODULE_LIST) != list_head) n = -1;   // (modules are linked and unlinked between scenes; module 41 may come after the cache was made)
    if (n < 0) {
        n = 0;
        list_head = mem_r32(OS_MODULE_LIST);
        for (uint32_t m = list_head; in_ram(m); m = mem_r32(m + 4)) {
            if (mem_r32(m) != EM_MODULE_ID) continue;
            uint32_t ns = mem_r32(m + 12), tbl = mem_r32(m + 16);
            for (uint32_t s = 0; s < ns && n < 16; s++) {
                uint32_t a = mem_r32(tbl + 8 * s) & ~1u, len = mem_r32(tbl + 8 * s + 4);
                if (a && len) { lo[n] = a; hi[n] = a + len; n++; }
            }
        }
    }
    for (int i = 0; i < n; i++)
        if (vt >= lo[i] && vt < hi[i]) return 1;
    return 0;
}

static void adv_enemies(uint32_t sched)
{
    if (!s_out || !s_adv_level_on || !in_ram(sched)) return;
    uint32_t found[EM_MAX];
    int ne = 0;
    for (uint32_t i = 0; i < 17; i++)
        for (uint32_t t = mem_r32(sched + GF_TASK_SCHED_LISTS + 4 * i), guard = 0; in_ram(t) && guard < 4096; t = mem_r32(t + GF_TASK_NEXT), guard++) {
            uint32_t vt = mem_r32(t + GF_TASK_VTABLE);
            if (!in_ram(vt) || !em_vtable(vt) || !in_ram(mem_r32(t + EM_MODULES))) continue;
            int dup = 0;
            for (int k = 0; k < ne; k++) dup |= found[k] == t;
            if (!dup && ne < EM_MAX) found[ne++] = t;
        }
    research_dump_at(s_adv_frames);
    uint32_t app = mem_r32(mem_r32(G_GAME_GLOBAL) + GG_APP_DATA);
    fprintf(s_out, "{\"frame\":%ld,\"game_frame\":%u,\"fighters\":[", s_adv_frames++, in_ram(app) ? mem_r32(app + APP_GAME_FRAME) : 0);
    ft_ref f[MAX_FT];
    int nf = list_fighters(f, MAX_FT), ffirst = 1;
    // BRAWL_PROBE_ADVWARP=F:X,Y[;X,Y..]: from the level's frame F the fighters are carried in the air along these points, 2 units a frame or BRAWL_PROBE_ADVWARP_SPEED
    // (the camera keeps up; faster and the camera's blast zone takes them: 240001's shaft needs 0.8 going down), then let fall to the floor under the last: a level whose enemies stand far from its start (the Bytans of
    // 220003 at x 480..670, behind a pit and a staircase) is reached without a fight through it. Pick the points in the open (brawltool adventure --svg); the
    // fighter is moved as place_fighter does and held in Fall, its speeds zeroed. A jump of hundreds of units in one frame is undone by the game.
    const char *warp = getenv("BRAWL_PROBE_ADVWARP");
    long wf = -1;
    int wn = 0;
    if (warp && sscanf(warp, "%ld:", &wf) == 1 && s_adv_frames - 1 >= wf) {
        float wp[32][2];
        for (const char *q = strchr(warp, ':'); q && wn < 32 && sscanf(q + 1, "%f,%f", &wp[wn][0], &wp[wn][1]) == 2; q = strchr(q + 1, ';')) wn++;
        static uint8_t seg[8], done;
        for (int i = 0; i < nf && wn; i++) {
            int pl = f[i].player;
            uint32_t po = module(&f[i], MOD_POSTURE);
            if (!in_ram(po) || pl < 0 || pl > 7 || (done >> pl & 1)) continue;
            float x = mem_rf32(po + POSTURE_POS), y = mem_rf32(po + POSTURE_POS + 4), left = getenv("BRAWL_PROBE_ADVWARP_SPEED") ? (float)atof(getenv("BRAWL_PROBE_ADVWARP_SPEED")) : 2.0f, dx, dy, z[2];
            while (left > 0.0f && seg[pl] < wn) {   // (along the points, the speed's units this frame)
                float ex = wp[seg[pl]][0] - x, ey = wp[seg[pl]][1] - y, d = sqrtf(ex * ex + ey * ey);
                if (d <= left) { x += ex, y += ey, left -= d, seg[pl]++; continue; }
                x += ex / d * left, y += ey / d * left, left = 0.0f;
            }
            put_fighter(&f[i], x, y, &dx, &dy);
            kinetic_speed(&f[i], 1, z);
            if ((int)mem_r32(module(&f[i], MOD_STATUS) + STATUS_KIND) != BST_FALL) status_request(&f[i], BST_FALL);   // (in the air: a grounded one keeps to its floor)
            if (seg[pl] >= wn) {
                done |= (uint8_t)(1u << pl);
                probe_log("brawl: adventure: frame %ld: player %d carried to (%g, %g)", s_adv_frames - 1, pl, (double)x, (double)y);
            }
        }
    }
    // BRAWL_PROBE_ADVHEAL=1 (research: changes the game's state): the fighters' damage is set to 0 at every level frame (ftOwner's and the damage module's
    // soDamage[0], as the "percent" directive writes them), so a boss fight is not lost to its attacks (each hit's knockback then reads that hit's damage alone)
    // BRAWL_PROBE_ADVBOX=L,R,B (research, the same): a fighter outside x L..R or below y B (thrown off the stage: Tabuu's chain) is put back at x 0, y 30
    // in Fall, its speeds zeroed (the probe's player does not recover; BRAWL_PROBE_ADVKEEP, below, keeps one within a circle and zeroes its damage)
    if (getenv("BRAWL_PROBE_ADVHEAL"))
        for (int i = 0; i < nf; i++) {
            mem_w32(mem_r32(mem_r32(f[i].entry + ENTRY_OWNER) + OWNER_DATA) + OWNER_DATA_DAMAGE, 0);
            uint32_t darr = mem_r32(module(&f[i], MOD_DAMAGE) + DAMAGE_ARRAY);
            if (in_ram(darr) && ((int32_t)mem_r32(darr + ARRAY_RING_WORD) >> 28) == 0) mem_w32(darr + ARRAY_ELEMS + SO_DAMAGE_DAMAGE, 0);
        }
    float kl, kr, kb;
    const char *box = getenv("BRAWL_PROBE_ADVBOX");
    if (box && sscanf(box, "%f,%f,%f", &kl, &kr, &kb) == 3)
        for (int i = 0; i < nf; i++) {
            uint32_t po = module(&f[i], MOD_POSTURE);
            if (!in_ram(po)) continue;
            float x = mem_rf32(po + POSTURE_POS), y = mem_rf32(po + POSTURE_POS + 4), dx, dy, z[2];
            if (x >= kl && x <= kr && y >= kb) continue;
            put_fighter(&f[i], 0.0f, 30.0f, &dx, &dy);
            kinetic_speed(&f[i], 1, z);
            if ((int)mem_r32(module(&f[i], MOD_STATUS) + STATUS_KIND) != BST_FALL) status_request(&f[i], BST_FALL);
            probe_log("brawl: adventure: frame %ld: player %d put back from (%g, %g)", s_adv_frames - 1, f[i].player, (double)x, (double)y);
        }
    for (int i = 0; i < nf; i++) {
        uint32_t po = module(&f[i], MOD_POSTURE), st = module(&f[i], MOD_STATUS);
        if (!in_ram(po) || !in_ram(st)) continue;
        // "pct": the damage module's soDamage[0].m_damage (what knockback reads; the adventure's fighters have it as the versus ones do)
        uint32_t darr = mem_r32(module(&f[i], MOD_DAMAGE) + DAMAGE_ARRAY);
        uint32_t pct = in_ram(darr) && ((int32_t)mem_r32(darr + ARRAY_RING_WORD) >> 28) == 0 ? darr + ARRAY_ELEMS + SO_DAMAGE_DAMAGE : 0;
        fprintf(s_out, "%s{\"player\":%d,\"task\":%d,\"pos\":[%.9g,%.9g],\"lr\":%.9g,\"status\":%d,\"pct\":%.9g}", ffirst ? "" : ",", f[i].player,
                (int)mem_r32(f[i].fighter + TASK_ID), mem_rf32(po + POSTURE_POS), mem_rf32(po + POSTURE_POS + 4), mem_rf32(po + POSTURE_LR),
                (int)mem_r32(st + STATUS_KIND), pct ? mem_rf32(pct) : -1.0f);
        ffirst = 0;
        // BRAWL_PROBE_ADVKEEP=X,Y,R: a fighter more than R units from (X, Y) is put back there in Fall, its speeds zeroed, and its damage (both
        // copies) is set to 0 once logged, so a boss fight goes on past the fighter's first KO (the boss's attacks and their order are what is
        // recorded; the damage a hit does is the "pct" of the frame it lands, from 0)
        const char *keep = getenv("BRAWL_PROBE_ADVKEEP");
        float kx, ky, kr;
        if (keep && sscanf(keep, "%f,%f,%f", &kx, &ky, &kr) == 3) {
            float px = mem_rf32(po + POSTURE_POS), py = mem_rf32(po + POSTURE_POS + 4), dx, dy, z[2];
            if ((px - kx) * (px - kx) + (py - ky) * (py - ky) > kr * kr) {
                put_fighter(&f[i], kx, ky, &dx, &dy);
                kinetic_speed(&f[i], 1, z);
                if ((int)mem_r32(st + STATUS_KIND) != BST_FALL) status_request(&f[i], BST_FALL);
            }
            if (pct && mem_rf32(pct) != 0.0f) {
                mem_wf32(pct, 0.0f);
                uint32_t ow = in_ram(f[i].entry) ? mem_r32(mem_r32(f[i].entry + ENTRY_OWNER) + OWNER_DATA) : 0;
                if (in_ram(ow)) mem_wf32(ow + OWNER_DATA_DAMAGE, 0.0f);
            }
        }
    }
    fputs("],\"enemies\":[", s_out);
    int first = 1;
    for (int k = 0; k < ne; k++) {
        uint32_t e = found[k];
        ft_ref r = { 0, e, mem_r32(e + EM_MODULES), -1 };
        uint32_t po = module(&r, MOD_POSTURE), st = module(&r, MOD_STATUS), mo = module(&r, MOD_MOTION), si = module(&r, MOD_SITUATION);
        if (!in_ram(po) || !in_ram(st) || !in_ram(mo)) continue;
        char cls[48] = "";
        uint32_t rtti = mem_r32(mem_r32(e + GF_TASK_VTABLE));
        if (in_ram(rtti) && in_ram(mem_r32(rtti))) rstr(mem_r32(rtti), cls, sizeof cls);
        for (char *c = cls; *c; c++) if (*c == '"' || *c == '\\' || (unsigned char)*c < 32) *c = '?';
        if (!strncmp(cls, "wnem", 4) && getenv("BRAWL_PROBE_EMWEAPONS")) {   // BRAWL_PROBE_EMWEAPONS=1: their weapons too, as {"task","class","pos"} rows
            // (a weapon's modules: its StageObject's accesser +0x60, the enumeration at +0xD8: the lift's [wn+0x6c]->Posture, the StageObject at wnemSimple +12)
            uint32_t ma = mem_r32(e + SO_MODULE_ACCESSER), mods = in_ram(ma) ? mem_r32(ma + MA_ENUMERATION) : 0;
            po = in_ram(mods) ? mem_r32(mods + MOD_POSTURE) : 0;
            if (!in_ram(po)) continue;
            fprintf(s_out, "%s{\"task\":%d,\"class\":\"%s\",\"pos\":[%.9g,%.9g]}", first ? "" : ",", (int)mem_r32(e + TASK_ID), cls, mem_rf32(po + POSTURE_POS),
                    mem_rf32(po + POSTURE_POS + 4));
            first = 0;
            continue;
        }
        if (strncmp(cls, "em", 2)) continue;   // (the enemies' weapons, wnem*, are other StageObjects of the module: not enemies)
        // BRAWL_PROBE_EMHP=F:HP[;F:HP..]: at the level's frame F every enemy's hit points (LA-Float 1) are set to HP (a boss's lower HP tiers without a fight
        // to them: Tabuu picks his attack tables by his HP percent)
        const char *hs = getenv("BRAWL_PROBE_EMHP");
        for (const char *q = hs; q && *q;) {
            long hf;
            float hv;
            if (sscanf(q, "%ld:%f", &hf, &hv) != 2) break;
            if (hf == s_adv_frames - 1) mem_wf32(work_ptr(&r, 0x11000001u, 1), hv);
            q = strchr(q, ';');
            q = q ? q + 1 : NULL;
        }
        // BRAWL_PROBE_EMSET=F:K:ID=V[,ID=V..] (research: changes the game's state): at the level's frame F, enemies of kind K have those work variables
        // (as BRAWL_PROBE_EMVARS names them: 0x10.. ints, 0x11.. floats, 0x12.. bits) set to V -- a boss's lower HP tiers (Tabuu's hit points, 0x11000001)
        // and his defeat (LA-Bit 0, 0x12000000, the death flag his AI record 3 reads), reached without a fight
        const char *es = getenv("BRAWL_PROBE_EMSET");
        long esf;
        int esk, esn = 0;
        if (es && sscanf(es, "%ld:%d:%n", &esf, &esk, &esn) == 2 && esn && s_adv_frames - 1 == esf && (int)mem_r32(e + EM_KIND) == esk) {
            for (const char *q = es + esn; *q;) {
                char *end;
                uint32_t id = (uint32_t)strtoul(q, &end, 0);
                if (end == q || *end != '=') break;
                float v = strtof(end + 1, &end);
                uint32_t bank = id >> 24;
                if (bank == 0x11) mem_wf32(work_ptr(&r, id, 1), v);
                else if (bank == 0x12) {   // (the bit as BRAWL_PROBE_EMVARS reads it)
                    uint32_t gw = mem_r32(module(&r, MOD_WORK) + WORK_GENERAL_WORKS + 4 * (id >> 28)), wa = mem_r32(gw + 0x1c) + 4 * ((id & 0xFFFFFF) >> 5);
                    uint32_t w = mem_r32(wa), b = 1u << (id & 31);
                    mem_w32(wa, v != 0.0f ? w | b : w & ~b);
                } else mem_w32(work_ptr(&r, id, 0), (uint32_t)(int32_t)v);
                probe_log("brawl: adventure: frame %ld: enemy kind %d's 0x%08x set to %g", s_adv_frames - 1, esk, id, (double)v);
                q = *end == ',' ? end + 1 : end;
            }
        }
        fprintf(s_out, "%s{\"task\":%d,\"addr\":\"0x%08x\",\"class\":\"%s\",\"kind\":%d,\"pos\":[%.9g,%.9g],\"lr\":%.9g,\"status\":%d,\"motion\":%d,"
                "\"mframe\":%.9g,\"situation\":%d,\"hp\":%.9g", first ? "" : ",", (int)mem_r32(e + TASK_ID), e, cls, (int)mem_r32(e + EM_KIND),
                mem_rf32(po + POSTURE_POS), mem_rf32(po + POSTURE_POS + 4), mem_rf32(po + POSTURE_LR), (int)mem_r32(st + STATUS_KIND),
                (int32_t)mem_r32(mo + MOTION_KIND), mem_rf32(mo + MOTION_FRAME), in_ram(si) ? (int)mem_r32(si + SITUATION_KIND) : -1,
                mem_rf32(work_ptr(&r, 0x11000001u, 1)));
        uint32_t gf = in_ram(app) ? mem_r32(app + APP_GAME_FRAME) : 0;
        fputs(",\"ctr\":[", s_out);
        for (uint32_t n = 0; n < 4; n++) {   // (gfGameFrameCounter::getCounter 0x80024278)
            uint32_t c = e + EM_COUNTERS + 12 * n, st = mem_r32(c), sp = mem_r32(c + 4);
            fprintf(s_out, "%s%d", n ? "," : "", (int)((sp ? sp : gf) - st - mem_r32(c + 8)));
        }
        fputs("]", s_out);
        uint32_t ts = module(&r, MOD_TARGET_SEARCH);   // "su": each search unit's [interval, counter]
        uint32_t units = in_ram(ts) ? mem_r32(ts + 0x24) : 0, nu = in_ram(ts) ? mem_r32(ts + 0x2c) : 0;
        if (in_ram(units) && nu <= 16) {
            fputs(",\"su\":[", s_out);
            for (uint32_t u = 0; u < nu; u++) {
                uint32_t c = units + 24 * u + 8, st = mem_r32(c), sp = mem_r32(c + 4);
                fprintf(s_out, "%s[%d,%d]", u ? "," : "", (int)mem_r32(units + 24 * u + 0x14), (int)((sp ? sp : gf) - st - mem_r32(c + 8)));
            }
            fputs("]", s_out);
        }
        // BRAWL_PROBE_EMVARS=ID,ID..: work variables of each enemy (0x10.. ints, 0x11.. floats, 0x12.. bits), as "vars":[..] in that order
        const char *vs = getenv("BRAWL_PROBE_EMVARS");
        if (vs && *vs) {
            fputs(",\"vars\":[", s_out);
            int vfirst = 1;
            for (const char *q = vs; *q;) {
                char *end;
                uint32_t id = (uint32_t)strtoul(q, &end, 0);
                if (end == q) break;
                uint32_t bank = id >> 24;
                if (bank == 0x11) fprintf(s_out, "%s%.9g", vfirst ? "" : ",", mem_rf32(work_ptr(&r, id, 1)));
                else if (bank == 0x12) {   // (a bit: word id / 32 of soGeneralWorkSimple.m_flagWorks, bit id % 32 from the low end: the order is inferred)
                    uint32_t gw = mem_r32(module(&r, MOD_WORK) + WORK_GENERAL_WORKS + 4 * (id >> 28));
                    uint32_t w = mem_r32(mem_r32(gw + 0x1c) + 4 * ((id & 0xFFFFFF) >> 5));
                    fprintf(s_out, "%s%u", vfirst ? "" : ",", (unsigned)(w >> (id & 31)) & 1);
                } else fprintf(s_out, "%s%d", vfirst ? "" : ",", (int32_t)mem_r32(work_ptr(&r, id, 0)));
                vfirst = 0;
                q = *end == ',' ? end + 1 : end;
            }
            fputs("]", s_out);
        }
        // BRAWL_PROBE_EMHITS=1: its attack parts as the fighters' ("hitboxes": data size, offset, knockback words, world centres; the enemies' soCollisionAttackModule
        // sits in the same module slot)
        if (getenv("BRAWL_PROBE_EMHITS")) {
            int cap = 0;
            uint32_t arr = wn_attack_parts(&r, &cap);
            if (arr) dump_attack_parts(s_out, arr, cap, module(&r, MOD_ATTACK));
        }
        // BRAWL_PROBE_EMNODES=N: the model's first N nodes as drawn (N no more than the model has: the rows past its last are other memory), "nodes":[[x, y, z, sx, sy, sz],..] (the world matrices of the model module's ScnMdl,
        // module slot 1: [model+0xc] +0xec, 48 bytes each, as dump_nodes reads them; s* the lengths of the matrix's columns: the node's world scale)
        const char *en = getenv("BRAWL_PROBE_EMNODES");
        int nn = en ? atoi(en) : 0;
        uint32_t mm = nn > 0 ? mem_r32(r.modules + 4) : 0, scn = in_ram(mm) ? mem_r32(mm + 0xc) : 0, arr = in_ram(scn) ? mem_r32(scn + 0xec) : 0;
        if (in_ram(arr)) {
            fputs(",\"nodes\":[", s_out);
            for (int i = 0; i < nn && i < 64; i++) {
                uint32_t a = arr + 48u * (uint32_t)i;
                float c[3];
                for (int col = 0; col < 3; col++) {
                    float x = mem_rf32(a + 4u * (uint32_t)col), y = mem_rf32(a + 16u + 4u * (uint32_t)col), z = mem_rf32(a + 32u + 4u * (uint32_t)col);
                    c[col] = sqrtf(x * x + y * y + z * z);
                }
                float v[6] = { mem_rf32(a + 12), mem_rf32(a + 28), mem_rf32(a + 44), c[0], c[1], c[2] };
                fputs(i ? ",[" : "[", s_out);
                for (int q = 0; q < 6; q++) {   // (past the model's last node: whatever follows the array; a non-number is null)
                    if (isfinite(v[q])) fprintf(s_out, "%s%.6g", q ? "," : "", v[q]);
                    else fprintf(s_out, "%snull", q ? "," : "");
                }
                fputs("]", s_out);
            }
            fputs("]", s_out);
        }
        fputs("}", s_out);
        first = 0;
    }
    fputs("]}\n", s_out);
}

static void on_hook(uint32_t pc)
{
    if (s_done) return;
    if (s_nodehook && pc == s_nodehook && s_tick >= 0) { node_hook(); return; }
    if (s_fx && fx_is_hook(pc)) { fx_on_hook(pc); return; }
    for (int i = 0; i < s_ntracefn; i++)
        if (pc == s_tracefn[i] && (s_tick >= 0 || s_adv_level_on || getenv("BRAWL_PROBE_TRACEFN_ALL"))) trace_fn(pc);   // (an adventure level's too; _ALL: from boot)
    if (pc == WN_ACTIVATE || pc == WN_DEACTIVATE || pc == WN_REFLECT || pc == FT_NOTIFY_REFLECTOR || pc == BI_ACTIVATE || pc == BI_DEACTIVATE) {
        if (s_setup_done) wn_on_hook(pc);
        return;
    }
    if (pc == DMG_NOTIFY_HIT || pc == DMG_SETUP_STATUS_NORMAL || pc == FT_NOTIFY_SHIELD || pc == ATK_CHECK_REBOUND ||
        pc == CATCH_NOTIFY_CATCH || pc == STOP_SET_HIT_STOP_FRAME || pc == DAMAGE_FLY_CORRECT_VECTOR) {
        if (s_setup_done) hits_on_hook(pc);
        return;
    }
    if (s_args.no_music) {
        for (size_t i = 0; i < sizeof k_bgm_vol_sites / sizeof *k_bgm_vol_sites; i++)
            if (pc == k_bgm_vol_sites[i]) {
                uint32_t insn = mem_r32(pc);   // (P+ patches nothing here, but never write through a register of other code)
                if ((insn & 0xFC00FFFF) == 0xC0000714) mem_w32(g_host->get_gpr((int)(insn >> 16 & 31)) + 0x714, 0);
                return;
            }
    }
    if (!s_r13) s_r13 = g_host->get_gpr(13);

    if (pc == GF_PAD_UPDATE_GAME) {
        if (s_late_open == 1) {   // the code is there now: the precomputed hook points must be what it has
            uint32_t blr[4];
            int ok = find_call(GF_PAD_UPDATE_LOW_GC, GF_PAD_UPDATE_LOW_GC_SIZE, PAD_READ) == K_REV2_PADREAD_CALL &&
                     find_call(GF_PAD_UPDATE_GAME, GF_PAD_UPDATE_GAME_SIZE, GF_PAD_QUEUE_POP) == K_REV2_POP_CALL &&
                     find_insns(MT_RAND_GENERATE, MT_RAND_GENERATE_SIZE, PPC_BLR, blr, 4) == 1 && blr[0] == K_REV2_GEN_BLR;
            for (int w = 1; w < 5; w++)
                ok &= find_insns(k_rng_wrapper[w][0], k_rng_wrapper[w][1], PPC_BLR, blr, 4) == 1 && blr[0] == k_rev2_wrapper_blr[w];
            if (!ok) { probe_log("brawl: loaded code doesn't match the rev 2 hook points (patched?)"); finish("setup failed"); return; }
            s_late_open = 2;
            probe_log("brawl: rev 2 hook points match the loaded code");
        }
        on_tick();
        return;
    }
    if (pc == s_hook_pop) {
        // r3 = pop() result, r1+72 = the popped row (8 gfPadStatus). Only once the match runs.
        if (s_args.play) {   // the tick lock's pads (a hook only with --lock-router); otherwise the game's own
            if (s_setup_done && s_tick >= 0 && dlock_enabled() && !s_low_pads)   // (Project+'s fighters read PADRead's pads: not locked)
                lock_pop_inject(g_host->get_gpr(1) + UPDATE_GAME_POP_BUF, g_host->get_gpr(3) != 0);
            return;
        }
        if (s_setup_done && s_tick >= 0) {
            s_pop_writes++;
            uint32_t buf = g_host->get_gpr(1) + UPDATE_GAME_POP_BUF;
            for (uint32_t i = 0; i < PAD_ROWS; i++)
                write_pad_row(buf + i * PAD_STATUS_SIZE, i < SCRIPT_MAX_PORTS && s_ckind[i] >= 0 ? &s_held[i] : NULL);
            g_host->set_gpr(3, 1);
        }
        return;
    }
    if (pc == s_hook_padread) {
        uint32_t st = g_host->get_gpr(1) + PADREAD_BUF;
        if (s_args.adventure && s_redirected) {   // --adventure: A every 48 reads, D-pad up between (the cursor starts on the
            // empty "Previous Data"), Start every 240 (movies)
            s_boot_reads++;
            uint16_t b = s_boot_reads % 48 < 4 ? 0x0100 : s_boot_reads % 48 >= 24 && s_boot_reads % 48 < 28 ? 0x0008 : 0;
            if (s_boot_reads % 240 >= 120 && s_boot_reads % 240 < 124) b = 0x1000;
            if (s_adv_level_on) b = s_boot_reads % 48 < 4 ? 0x0100 : 0;   // (in the level: a jab now and then, no pause, no jump)
            mem_w16(st, b);
            mem_w8(st + 2, s_adv_level_on ? (uint8_t)(int8_t)s_args.adventure_stick : 0);   // (--adventure-stick X: the stick held in the level)
            mem_w8(st + 3, b == 0x0008 ? 0x64 : 0);   // (the control stick up with the D-pad: the menus may read either)
            mem_w8(st + 10, 0);
            return;
        }
        if (s_args.challenger && s_redirected) {   // --challenger: nothing held but A at the asked frame (both rows the screen may read)
            mem_w16(st, s_args.challenger_press && s_css_frames >= s_args.challenger_press && s_css_frames < s_args.challenger_press + 4 ? 0x0100 : 0);
            mem_w8(st + 10, 0);
            return;
        }
        if (!s_redirected) {   // boot: press A to answer the save-data prompt (a loader's run brings its save)
            s_boot_reads++;
            if (!s_late_open) {
                mem_w16(st, (s_boot_reads / 6) % 2 ? 0x0100 : 0);
                mem_w8(st + 10, 0);
            }
        } else if (s_low_pads && s_setup_done && !s_args.play) {
            // The fighters read the pads PADRead just returned (Project+'s input lag fix), so the
            // script goes in here, as the hardware's PADStatus: the next tick's inputs (one PADRead
            // per tick, before that tick's updateGame; counted, see on_tick).
            s_padreads++;
            if (s_tick >= 0) script_advance(&s_script, &s_next_event_low, s_tick + 1, s_held_low);
            for (uint32_t i = 0; i < SCRIPT_MAX_PORTS; i++)
                if (s_ckind[i] >= 0) write_padstatus(st + i * PADSTATUS_SIZE, s_tick >= 0 ? &s_held_low[i] : NULL);
        }
        return;
    }
    if (pc == MT_RAND_GENERATE) { s_gen_this = g_host->get_gpr(3); return; }
    if (pc == s_gen_blr) { on_generate_return(); return; }
    if (pc == MT_RANDI) { s_randi_max = (int32_t)g_host->get_gpr(3); return; }
    for (int w = 1; w < 5; w++)
        for (int k = 0; k < s_nwrapper_blr[w]; k++)
            if (pc == s_wrapper_blr[w][k]) { on_wrapper_return(w); return; }
    if (pc == FT_NOTIFY_CHANGE_STATUS) {   // r3 = Fighter*, r4 = new status kind
        uint32_t ft = g_host->get_gpr(3);
        int slot = -1;
        for (int i = 0; i < MAX_FT; i++) {
            if (s_ft_state[i].fighter == ft) { slot = i; break; }
            if (slot < 0 && s_ft_state[i].fighter == 0) slot = i;
        }
        if (slot >= 0) { s_ft_state[slot].fighter = ft; s_ft_state[slot].enter_tick = s_tick; }
        return;
    }
    if (pc == GF_TASK_SCHED_PROCESS) { if (s_args.adventure) adv_enemies(g_host->get_gpr(3)); return; }
    if (pc == SQ_ADV_SET_NEXT && s_args.adventure && s_args.adventure_level && !s_adv_jumped) {
        // --adventure-level: sqAdventure's step index (+0x10; the step table holds {pointer to the step's id, type} 8 bytes a step: movies and levels,
        // read by setAdventureCondition as [tbl[index]]) jumps once, when a new game reaches its first level's step, to the step of the level asked for,
        // so the sequence sets that level up as its own (movie, fighters, conditions, the stage file from its id)
        uint32_t sq = g_host->get_gpr(3);
        uint32_t cur = mem_r32(sq + SQ_ADV_INDEX), rec0 = mem_r32(SQ_ADV_LEVEL_TABLE + 8 * cur);
        // (a new game: step 0 the name, 1 the opening movie (05010000), then two steps on, 3, the first level 010001; the step is moved while the
        // movie's step ends, to two before the level's)
        if (cur == 1 && in_ram(rec0) && mem_r32(rec0) == 0x05010000u) {
            for (uint32_t i = 2; i < SQ_ADV_STEPS_MAX; i++) {   // (the table runs past 300: The Great Maze and Tabuu are near its end)
                uint32_t rec = mem_r32(SQ_ADV_LEVEL_TABLE + 8 * i);
                if (in_ram(rec) && mem_r32(rec) == (uint32_t)s_args.adventure_level) {
                    probe_log("brawl: adventure: step %u -> %u (level %08lx at step %u)", cur, i - 2, s_args.adventure_level, i);
                    mem_w32(sq + SQ_ADV_INDEX, i - 2);
                    s_adv_jumped = 1;
                    break;
                }
            }
            if (!s_adv_jumped) {   // (not a step: the levels that are, so a run can pick one; a level file that is no step is reached only by a door)
                char line[8192];
                int o = 0;
                for (uint32_t i = 2; i < SQ_ADV_STEPS_MAX && o < (int)sizeof line - 16; i++) {
                    uint32_t rec = mem_r32(SQ_ADV_LEVEL_TABLE + 8 * i);
                    if (!in_ram(rec)) continue;
                    o += snprintf(line + o, sizeof line - (size_t)o, " %u:%08x", i, mem_r32(rec));
                }
                probe_log("brawl: adventure: level %08lx is no step; the steps:%s", s_args.adventure_level, line);
                s_adv_jumped = 1;
            }
        }
        return;
    }
    if (pc == GF_SCENE_SET_NEXT_SEQUENCE) {
        char name[32];
        rstr(g_host->get_gpr(4), name, sizeof name);
        if (s_args.verbose) probe_log("brawl: setNextSequence %s (pad read %ld)", name, s_boot_reads);
        if (!s_redirected && !strcmp(name, "sqVsMelee")) {
            // Project+ boots to the character select itself (its boot-to-CSS code): nothing to redirect
            s_redirected = 1;
            probe_log("brawl: the game starts sqVsMelee itself (boot took %ld pad reads)", s_boot_reads);
            return;
        }
        if (s_args.adventure) {   // --adventure: the Subspace Emissary instead of the title screen; its own flow afterwards
            probe_log("brawl: adventure: setNextSequence %s (pad read %ld)", name, s_boot_reads);
            if (!s_redirected && !strcmp(name, "sqTitle")) {
                uint32_t sq = find_named(g_host->get_gpr(3), SCENE_MGR_SEQUENCES, SCENE_MGR_SEQUENCE_COUNT, "sqAdventure");
                if (!sq) { probe_log("brawl: sqAdventure not registered"); finish("setup failed"); return; }
                g_host->set_gpr(4, sq);
                s_redirected = 1;
                probe_log("brawl: next sequence sqAdventure instead of sqTitle (boot took %ld pad reads)", s_boot_reads);
            }
            return;
        }
        if (s_args.challenger) {   // --challenger: sqChallenger, its step argument the hidden fighter (sqChallenger::start reads it)
            if (!s_redirected && !strcmp(name, "sqTitle")) {
                uint32_t sq = find_named(g_host->get_gpr(3), SCENE_MGR_SEQUENCES, SCENE_MGR_SEQUENCE_COUNT, "sqChallenger");
                if (!sq) { probe_log("brawl: sqChallenger not registered"); finish("setup failed"); return; }
                g_host->set_gpr(4, sq);
                g_host->set_gpr(5, (uint32_t)(s_args.challenger - 1));
                uint32_t sel = mem_r32(mem_r32(G_GAME_GLOBAL) + 0xC);   // (player 1's selection: a CPU makes setupChallenger take pad 1)
                if (in_ram(sel)) mem_w8(sel + 1, 1);
                s_redirected = 1;
                probe_log("brawl: next sequence sqChallenger %ld instead of sqTitle", s_args.challenger - 1);
            }
            return;
        }
        if (!s_redirected && !strcmp(name, "sqTitle")) {
            uint32_t vs = find_named(g_host->get_gpr(3), SCENE_MGR_SEQUENCES, SCENE_MGR_SEQUENCE_COUNT, "sqVsMelee");
            if (!vs) { probe_log("brawl: sqVsMelee not registered"); finish("setup failed"); return; }
            g_host->set_gpr(4, vs);
            s_redirected = 1;
            probe_log("brawl: next sequence sqVsMelee instead of sqTitle (boot took %ld pad reads)", s_boot_reads);
        }
        return;
    }
    if (s_args.challenger && (pc == SND_PLAY_SE_FN || pc == SND_STOP_SE_FN)) {
        if (s_css_frames) probe_log("brawl: challenger: %s 0x%x at scene frame %ld (lr %08x)", pc == SND_PLAY_SE_FN ? "playSE" : "stopSE", g_host->get_gpr(4), s_css_frames, g_host->get_lr());
        return;
    }
    if (pc == GF_SCENE_PROCESS) {
        uint32_t sm = g_host->get_gpr(3);
        uint32_t cur = mem_r32(sm + SCENE_MGR_CURRENT_SCENE);
        char name[32];
        rstr(in_ram(cur) ? mem_r32(cur) : 0, name, sizeof name);
        static char last[32];
        if ((s_args.verbose || s_args.adventure) && strcmp(last, name)) {
            uint32_t adv0 = in_ram(mem_r32(G_GAME_GLOBAL)) ? mem_r32(mem_r32(G_GAME_GLOBAL) + GG_ADVENTURE) : 0;
            probe_log("brawl: scene %s (pad read %ld; adventure level %08x)", name, s_boot_reads, in_ram(adv0) ? mem_r32(adv0 + ADV_LEVEL_ID) : 0);
            snprintf(last, sizeof last, "%s", name);
        }
        if (s_args.adventure) {
            s_adv_level_on = !strcmp(name, "scMelee");
            return;
        }
        if (s_args.challenger) {
            static long after;
            if (!strcmp(name, "scChallenger")) s_css_frames++;
            else if (s_css_frames) s_css_frames++, after++;
            if (after == 1) probe_log("brawl: challenger: the scene ended at frame %ld (then %s)", s_css_frames, name);
            if (after == 40 || s_css_frames == 600) finish("challenger screen done");
            return;
        }
        if (!s_redirected || s_css_ended) return;
        if (!strcmp(name, "scSelctCharacter") && mem_r32(sm + SCENE_MGR_STEP) == 1 && ++s_css_frames == (s_args.css_hold ? s_args.css_hold : 30)) {
            if (s_args.css_hold) { finish("character select held"); return; }   // --css-hold: the run ends on the menu
            mem_w32(sm + SCENE_MGR_RESULT, 1);
            mem_w32(sm + SCENE_MGR_STEP, 2);
            s_css_ended = 1;
        }
        return;
    }
    if (pc == s_hook_dispatch) {
        uint32_t sq = g_host->get_gpr(15);
        // Project+ puts a Gecko insert here (Community/MusicSelect.asm "hook for transitioning to a match":
        // a branch to its code, which runs the original lwz r0,8(r15) unless its My Music flag is set).
        uint32_t op = mem_r32(pc);
        if (op != LWZ_R0_8_R15 && (op & 0xFC000003u) != 0x48000000u) { probe_log("brawl: sqVsMelee::setNext isn't the expected code (%08x at %08x, lr %08x)", mem_r32(pc), pc, g_host->get_lr()); finish("setup failed"); return; }
        if (s_css_ended && !s_sel_written && mem_r32(sq + SQ_STATE) == 6) {
            write_selection();
            mem_w32(sq + SQ_STATE, 7);
            mem_w32(mem_r32(sq + SQ_SCENE_MGR) + SCENE_MGR_RESULT, 1);
            s_sel_written = 1;
        }
        return;
    }
    if (pc == s_hook_setup_ret) {
        if (s_sel_written && !s_setup_done) {
            patch_rules();
            s_setup_done = 1;
            // a branch where getGamePadStatus adds the pad's row offset = Project+'s input lag fix
            s_low_pads = (mem_r32(GET_GAME_PAD_STATUS_INDEX_ADD) & 0xFC000003u) == 0x48000000u;
            if (s_low_pads) probe_log("brawl: the game reads PADRead's pads directly (input lag fix): scripts go in at PADRead");
            probe_log("brawl: match set up (stage %s)", s_script.stage);
        }
        return;
    }
}

static long s_adv_save;   // --adventure: the field whose frame the next present saves (0: none)

// Watchdog: once set up, a tick should come every field or two.
static void on_field(void)
{
    static long last_tick = -2, idle, fields;
    fields++;
    if (s_cpu.fd >= 0) prcpu_poll(&s_cpu, prcpu_now_ns());   // (play mode: the router's place command, menus too)
    if (s_args.adventure && !s_done) {   // --adventure: a frame every adventure_every fields, the run's end after N
        if (s_args.frames_out && (s_adv_level_on || !s_args.adventure_level) && fields % (s_args.adventure_every ? s_args.adventure_every : 300) == 0) s_adv_save = fields;
        if (fields >= s_args.adventure) finish("adventure run done");
        return;
    }
    if (s_done || (s_args.play && s_setup_done)) return;   // play: menus and pauses are the player's
    if (!s_setup_done) {
        if (fields == 60 * 120) finish("match not set up after 120 s of fields");
        return;
    }
    if (s_tick != last_tick) { last_tick = s_tick; idle = 0; return; }
    if (++idle == 1200) finish("no game tick for 1200 fields");
}

static void shutdown(void)
{
    dlock_close();
    prcpu_close(&s_cpu);
    if (s_out) { fflush(s_out); fclose(s_out); s_out = NULL; }
    if (s_fxout) { fclose(s_fxout); s_fxout = NULL; }
    if (s_camout) { fclose(s_camout); s_camout = NULL; }
}

// Frame capture (--frames SPEC --frames-out DIR; play mode and, since 2026-10-13, scripted runs): the first frame presented once the
// match reaches each requested tick, as DIR/tick_<T>.png. Coarser than Melee's (no XFB-copy pairing):
// for a look at the match, not for comparing frames.
static tickset s_frames;
static long s_frames_next = -1;
// With --css-hold the clock is the character select's scene frame instead (css_<F>.png).
static void on_present(uint32_t xfb)
{
    (void)xfb;
    if (s_args.adventure) {
        if (s_adv_save > 0) {
            char path[1024];
            snprintf(path, sizeof path, "%s/adv_%ld.png", s_args.frames_out, s_adv_save);
            if (g_host->save_frame(path)) probe_log("brawl: could not save %s", path);
            s_adv_save = 0;
        }
        return;
    }
    long now = s_args.css_hold || s_args.challenger ? s_css_frames : s_tick;
    if (s_frames_next < 0 || now < s_frames_next) return;
    char path[1024];
    snprintf(path, sizeof path, "%s/%s_%ld.png", s_args.frames_out, s_args.challenger ? "chal" : s_args.css_hold ? "css" : "tick", s_frames_next);
    if (g_host->save_frame(path)) probe_log("brawl: could not save %s", path);
    else probe_log("brawl: frame at %s %ld saved", s_args.css_hold ? "css frame" : "tick", now);
    long t = now + 1;   // requested ticks already passed are covered by this frame
    while (t <= s_frames.hi && !tickset_has(&s_frames, t)) t++;
    s_frames_next = t <= s_frames.hi ? t : -1;
}

static dprobe_module s_module = { DPROBE_ABI_VERSION, "brawl", s_hooks, on_hook, on_field, shutdown, on_present };

static int lookup_alias(const brawl_alias *t, const char *name)
{
    for (; t->name; t++)
        if (!strcmp(t->name, name)) return t->value;
    return -1;
}

const dprobe_module *brawl_probe_open(const char *args)
{
    if (parse_args(args, &s_args) || parse_script(s_args.inputs, &s_script)) return NULL;
    int any = 0;
    for (int p = 0; p < SCRIPT_MAX_PORTS; p++) {
        if (!s_script.fighters[p][0]) continue;
        s_ckind[p] = lookup_alias(kBrawlCharacterKinds, s_script.fighters[p]);
        if (s_ckind[p] < 0) {   // the engine's Pokemon names (pokezenigame...): the Pokemon with its Trainer, as in a match
            char alt[64];
            const char *n = !strcmp(s_script.fighters[p], "poketrainer") ? "pokezenigame" : s_script.fighters[p];
            snprintf(alt, sizeof alt, "%s_trainer", n);
            s_ckind[p] = lookup_alias(kBrawlCharacterKinds, alt);
        }
        if (s_ckind[p] < 0) { probe_log("brawl: unknown fighter %s", s_script.fighters[p]); return NULL; }
        any = 1;
    }
    if (!any) { probe_log("brawl: script needs a 'fighters' line"); return NULL; }
    s_stkind = lookup_alias(kBrawlStageKinds, s_script.stage[0] ? s_script.stage : "final");
    if (s_stkind < 0) { probe_log("brawl: unknown stage %s", s_script.stage); return NULL; }
    s_max_ticks = s_args.max_ticks ? s_args.max_ticks
                                   : (s_script.nevents ? s_script.events[s_script.nevents - 1].tick : 0) + 60;

    // Code-derived hook points. The DOL is loaded; sqVsMelee lives in a REL loaded at boot, so its
    // hook addresses are only checked when it runs (HLE hooks don't need the code present yet).
    // A title started by a loader (Project+'s launcher; Dolphin's ProbeHost then opens the module
    // late, at ES_DIVerify) has no main.dol in memory yet: take the rev 2 addresses (computed from
    // the DOL the same way) and check them against the code at the first tick hook instead.
    if (mem_r32(GF_PAD_UPDATE_GAME) == 0) {
        s_late_open = 1;
        s_hook_padread = K_REV2_PADREAD_CALL + 4;
        s_hook_pop = K_REV2_POP_CALL + 4;
        s_gen_blr = K_REV2_GEN_BLR;
        for (int w = 1; w < 5; w++) { s_wrapper_blr[w][0] = k_rev2_wrapper_blr[w]; s_nwrapper_blr[w] = 1; }
        probe_log("brawl: opened before the game's code is loaded (started by a loader); rev 2 hook addresses, checked at the first tick");
    } else {
        uint32_t a = find_call(GF_PAD_UPDATE_LOW_GC, GF_PAD_UPDATE_LOW_GC_SIZE, PAD_READ);
        uint32_t b = find_call(GF_PAD_UPDATE_GAME, GF_PAD_UPDATE_GAME_SIZE, GF_PAD_QUEUE_POP);
        uint32_t blr[4];
        if (!a || !b || find_insns(MT_RAND_GENERATE, MT_RAND_GENERATE_SIZE, PPC_BLR, blr, 4) != 1) {
            probe_log("brawl: code doesn't match the function map (not RSBE01 rev 2?)");
            return NULL;
        }
        s_hook_padread = a + 4;
        s_hook_pop = b + 4;
        s_gen_blr = blr[0];
        for (int w = 1; w < 5; w++)
            s_nwrapper_blr[w] = find_insns(k_rng_wrapper[w][0], k_rng_wrapper[w][1], PPC_BLR, s_wrapper_blr[w], 4);
    }
    // Module code isn't loaded yet at boot, so these two are fixed offsets checked on first use.
    s_hook_dispatch = SQ_VS_MELEE_SET_NEXT + 0x60;
    s_hook_setup_ret = SQ_VS_MELEE_SETUP_MELEE + SQ_VS_MELEE_SETUP_MELEE_SIZE - 4;

    int n = 0;
    s_hooks[n++] = s_hook_padread;
    s_hooks[n++] = GF_PAD_UPDATE_GAME;
    s_hooks[n++] = s_hook_pop;
    s_hooks[n++] = GF_SCENE_SET_NEXT_SEQUENCE;
    if (s_args.challenger) { s_hooks[n++] = SND_PLAY_SE_FN; s_hooks[n++] = SND_STOP_SE_FN; }
    if (s_args.adventure) { s_hooks[n++] = SQ_ADV_SET_NEXT; s_hooks[n++] = GF_TASK_SCHED_PROCESS; }
    if (s_args.adventure && s_args.no_music)   // (the adventure's recordings: the enemies' sounds without the level's music)
        for (size_t i = 0; i < sizeof k_bgm_vol_sites / sizeof *k_bgm_vol_sites; i++) s_hooks[n++] = k_bgm_vol_sites[i];
    s_hooks[n++] = GF_SCENE_PROCESS;
    s_hooks[n++] = s_hook_dispatch;
    s_hooks[n++] = s_hook_setup_ret;
    s_hooks[n++] = FT_NOTIFY_CHANGE_STATUS;
    s_hooks[n++] = MT_RAND_GENERATE;
    s_hooks[n++] = s_gen_blr;
    s_hooks[n++] = MT_RANDI;
    for (int w = 1; w < 5; w++)
        for (int k = 0; k < s_nwrapper_blr[w]; k++) s_hooks[n++] = s_wrapper_blr[w][k];
    static const uint32_t k_hit_hooks[] = { DMG_NOTIFY_HIT, DMG_SETUP_STATUS_NORMAL, FT_NOTIFY_SHIELD, ATK_CHECK_REBOUND,
                                            CATCH_NOTIFY_CATCH, STOP_SET_HIT_STOP_FRAME, DAMAGE_FLY_CORRECT_VECTOR };
    for (size_t i = 0; i < sizeof k_hit_hooks / sizeof *k_hit_hooks; i++) s_hooks[n++] = k_hit_hooks[i];
    s_hooks[n++] = WN_ACTIVATE;
    s_hooks[n++] = WN_DEACTIVATE;
    s_hooks[n++] = WN_REFLECT;
    s_hooks[n++] = BI_ACTIVATE;
    s_hooks[n++] = BI_DEACTIVATE;
    s_hooks[n++] = FT_NOTIFY_REFLECTOR;
    s_status_throw = status_by_name("Throw");
    s_status_guard[0] = status_by_name("Guard_On");
    s_status_guard[1] = status_by_name("Guard");
    s_status_guard[2] = status_by_name("Guard_Damage");
    for (int p = 0; p < SCRIPT_MAX_PORTS; p++) s_hitstop[p] = -1;
    if (getenv("BRAWL_PROBE_FX") && !s_args.play) {   // the effect-spawn probe (fx_open decides whether it is on)
        for (size_t i = 0; i < sizeof k_fx / sizeof *k_fx; i++) s_hooks[n++] = k_fx[i].addr;
        s_hooks[n++] = FX_EC_SET_EFFECT;
    }
    const char *tf = getenv("BRAWL_PROBE_TRACEFN");
    for (const char *p = tf; p && *p && s_ntracefn < MAX_TRACEFN;) {
        char *end;
        uint32_t a = (uint32_t)strtoul(p, &end, 16);
        if (end == p) break;
        int dup = 0;
        for (int i = 0; i < n; i++) dup |= s_hooks[i] == a;
        s_tracefn[s_ntracefn++] = a;
        if (!dup) s_hooks[n++] = a;
        p = *end == ',' ? end + 1 : end;
    }
    if (getenv("BRAWL_PROBE_NODEHOOK")) {
        s_nodehook = (uint32_t)strtoul(getenv("BRAWL_PROBE_NODEHOOK"), NULL, 16);
        s_hooks[n++] = s_nodehook;
    }
    s_hooks[n] = 0;

    if (s_args.play) {   // the boot redirect, the match setup and the tick count only
        n = 0;
        s_hooks[n++] = s_hook_padread;
        s_hooks[n++] = GF_PAD_UPDATE_GAME;
        s_hooks[n++] = GF_SCENE_SET_NEXT_SEQUENCE;
        s_hooks[n++] = GF_SCENE_PROCESS;
        s_hooks[n++] = s_hook_dispatch;
        s_hooks[n++] = s_hook_setup_ret;
        if (s_args.lock_router) {   // the tick lock: the popped row (Project+ reads PADRead's pads directly: not locked there)
            if (dlock_open(s_args.lock_router, s_args.locklog) == 0) s_hooks[n++] = s_hook_pop;
        }
        if (s_args.no_music)
            for (size_t i = 0; i < sizeof k_bgm_vol_sites / sizeof *k_bgm_vol_sites; i++) s_hooks[n++] = k_bgm_vol_sites[i];
        s_hooks[n] = 0;
        if (s_args.frames) {
            if (tickset_parse(s_args.frames, &s_frames)) { probe_log("brawl: bad --frames %s", s_args.frames); return NULL; }
            s_frames_next = s_frames.lo;
        }
        if (s_args.marks) marks_parse(s_args.marks);
        if (s_args.cpu_router) {   // the router's place command (no CPU lanes of the probe's); play mode only, never in a trace
            if (prcpu_open(&s_cpu, (u16)s_args.cpu_router, 0, 0)) {
                probe_speed_attach(&s_cpu, s_args.speedlog);   // (the router's speed, pause and step: dprobe.c's speed gate)
                probe_log("brawl: router commands from 127.0.0.1:%d (place, speed)", s_args.cpu_router);
            } else probe_log("brawl: cannot reach the router at port %d", s_args.cpu_router);
        }
        probe_log("brawl: play mode, %d hooks", n);
        return &s_module;
    }
    if (s_args.frames) {   // trace mode too: the frames of a scripted run (set --ticks past the last one)
        if (tickset_parse(s_args.frames, &s_frames)) { probe_log("brawl: bad --frames %s", s_args.frames); return NULL; }
        s_frames_next = s_frames.lo;
    }

    char def[1024];
    const char *sym = s_args.symbols;
    if (!sym) {
        snprintf(def, sizeof def, "%s/decomps/brawl_refs/BrawlFuncMap.map", getenv("HOME"));
        sym = def;
    }
    if (symbols_load(sym)) probe_log("brawl: no call-site names (%s unreadable)", sym);

    s_out = fopen(s_args.out, "w");
    if (!s_out) { probe_log("brawl: cannot open %s", s_args.out); return NULL; }
    setvbuf(s_out, NULL, _IOFBF, 1 << 20);
    fx_open();
    cam_open();
    probe_log("brawl: %d hooks, %d script events, max %ld ticks", n, s_script.nevents, s_max_ticks);
    return &s_module;
}
