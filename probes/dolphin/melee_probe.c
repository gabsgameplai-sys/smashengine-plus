// melee_probe.c — Super Smash Bros. Melee (NTSC 1.02, GALE01 rev 2) probe for Dolphin.
//
// Boots straight into a scripted VS match and logs per-tick fighter state (probes/TRACE.md).
// All addresses, offsets and names come from melee_layout.h, generated from the decomp.
//
// Hooks (Dolphin HLE start-hooks, run right before the instruction executes):
//  - runGameMode entry, first call: r3 (the mode to run) := GM_DEBUG_VS. The boot/memcard/
//    title/menu modes never run. GM_DEBUG_VS's only state enters the VS scene with
//    gmVsMelee_StartData, which its on_enter (onEnterDebugVs) fills with defaults.
//  - gm_801A4BD4 entry, first call after that: the scene system calls it between the state's
//    on_enter and the scene's on_enter, so this is where we overwrite gmVsMelee_StartData with
//    the scripted fighters/stage, 4 stocks, no timer, items off, and PlayerInitData.xC_b1 (the
//    entrance flag, gmvs.c:fn_8016D8AC -> Player_SetFlagsBit3 -> fighter.c:ftCo_800C61B0)
//    cleared, so fighters spawn in Wait/Fall. We also set the HSD RNG seed here.
//  - HSD_PadRenewMasterStatus, right after its OSDisableInterrupts call: this pops one entry
//    of the raw pad queue per game tick (gmscene.c:gm_801A4D34 -> lb_800198E0), just before
//    the tick's game logic and HSD_GObj_RunProcs. It is our tick boundary: we log the state the
//    previous tick left, then overwrite the queue entry about to be consumed with this tick's
//    scripted PADStatus. The game then applies its own clamp/scale/deadzones to it
//    (HSD_PadClamp, HSD_PadScale, Fighter_procInput), exactly as for a real controller.
//  - Fighter_ChangeMotionState entry: remembers the tick each fighter entered its state
//    (Melee keeps no state timer; see state_frame below).
//  - HSD_Rand/HSD_Randf/HSD_Randi returns (+ HSD_Randi entry for its argument): every draw from
//    the global LCG, with its caller.
//
// Hits (probes/TRACE.md §2.1). Per fighter: hitboxes/grabboxes (Fighter.x914, element Catch =
// grab box), hurtboxes (hurt_capsules), body state/timers, shield, and the player's stale queue.
// Events come from start-hooks on the decomp's hit pipeline (entry, and every blr for "return"):
//  - ftColl_80076ED8(attacker fp, hitbox, victim fp, hurt capsule): hitbox touches a hurtbox
//    ("hit"; also phantom hits, flagged by coll_distance >= ftCommonData.x7A8)
//  - ftColl_8007699C(fp0, hit0, fp1, hit1): two hitboxes meet ("clank")
//  - ftColl_80076CBC(attacker fp, hitbox, shielder fp): hitbox touches a shield ("shield")
//  - ftColl_80078A2C(gobj) return with Fighter.victim_gobj set: catch box found a target ("grab")
//  - Fighter_procCollResolve(gobj) entry/return: the per-fighter resolution of everything above.
//    Knockback taken -> "damage" (percent added, raw and final knockback, angle, hitlag,
//    hitstun, launch velocity); clank damage taken -> "rebound".
//  - ftCo_8008DCE0 (enter a damage state) entry/return, and the instruction after its call to
//    ftCo_Damage_CalcAngle (f1 = launch angle in radians): the launch itself. Outside a
//    procCollResolve (throw releases) it makes its own "damage" event with "source":"throw".
//  - ftCo_Damage_OnExitHitlag entry/return: DI and ASDI, applied when hitlag ends ("di").
//  - ftCo_Damage_OnEveryHitlag entry/return: an SDI nudge during hitlag ("sdi").
//
// Camera (probes/TRACE.md §2.4): game_camera's transform, its targets and quake translation, every
// CmSubject of the camera's list, and at tick 0 the stage's StageInfo.cam_info (dump_camera).
//
// Sound (probes/TRACE.md §2.5). Start-hooks on the AX driver's entry points, which every sound in
// the game goes through (lbaudio_ax.c:fn_80023750 -> HSD_AudioSFXStartParam):
//  - HSD_AudioSFXStartParam(id, vol, pan, track, channel) entry and every blr (the voice id it
//    returns, -1 when refused): a sound starts. Its owner is found by walking the caller chain to
//    the first fighter-side wrapper (ft_PlaySFX, ft_800881D8, ..., ftColl_80078384, the sound
//    object constructor lbAudioAx_800263E8), whose entry hook kept its Fighter* / GObj argument.
//  - lbAudioAx_80024B94(voice, cents): the pitch set right after (ft_PlaySFX's roll).
//  - HSD_AudioSFXKeyOffTrack(track), HSD_AudioSFXKeyOff(voice), HSD_AudioSFXKeyOffAll(): a stop,
//    logged only when it cuts a sound still active on the driver's voice list (with its ids).
//
// Script extensions: "percent <port> <value> [<tick>]" writes Fighter.dmg.x1830_percent and
// the HUD copy (StaticPlayer.staminas, as Player_SetHPByIndex does) at the start of that tick;
// "dummy <port>" is a human slot whose pad is held neutral (dprobe.c rejects input lines for it).
// Match options (TRACE.md §1): "stocks N" (PlayerInitData.stocks, default 4), "time M" (the stock
// match's timer, StartMeleeRules.time_limit in seconds), "cpu <port> [<level>]" (slot type Gm_PKind_Cpu,
// cpu_level), "costume <port> <n>" (PlayerInitData.color), "items on" (the debug VS mode's own items).
//
// Music off (--no-music, play mode only): the music (BGM) volume, lbAudioAx's lbl_804D3884 (the int 0..0x7F the sound test's
// L trigger sets through lbAudioAx_80024614, default 0x7F), is written 0 at the entry of fn_80024654, the per-frame mix
// update that turns it into the volume of the music's SFX group 1 (lbl_804D3888 = lbl_804D38AC * 2 * lbl_804D3884) and
// pushes it to the AX driver. Sound effects (groups 2-8) and voices have their own variables. Presentation only: nothing
// the simulation reads. ref: melee src/melee/lb/lbaudio_ax.c:fn_80024654, lbAudioAx_80024614.
//
// Play mode (--play; tools/emu_match.sh, TRACE.md §4): only runGameMode, gm_801A4BD4, the pad hook (a
// tick count for --frames) and GXCopyDisp are hooked; the match is set up as above and then left to
// the controllers: no trace file, no pad writes, no stop when the mode ends, no watchdog.
//
// The CPUs in a verify session (play mode; docs/PLAYTEST.md §2, research/melee/claims.toml melee.cpu.*): the game
// acts for a CPU by its CPU kind (ftCo_800B2AFC switches on Fighter.cpu.kind every frame). Kind 0 is training
// mode's "Stop" (gmtrainingmode.c:gm_801B1C24 starts its CPUs on it, gm_1884.c:fn_801891F4 sets it while the menu
// is up): the fighter goes back to the floor under it and stands, a fighter that can be hit like any other. Kind 4
// is the VS CPU (gmvsmode.c:onEnterDebugVs, gm_1601.c:gm_SetupPlayerDefaults), acting at Fighter.cpu.level.
// --cpu-idle starts the scripted CPUs on kind 0 (PlayerInitData.cpu_kind, which gmvs.c:fn_8016D8AC hands to
// Player_SetPlayerAndEntityCpuType); --cpu-router PORT takes tools/padrouter's CPU commands (tools/padrouter/prcpu.h:
// the chord + B / X / Y / A, `padrouter bot`) and at the next tick switches a CPU's kind between 0 and 4 the way
// Player_SetPlayerAndEntityCpuType does (StaticPlayer.cpu_type, which a respawn reads: fighter.c:Fighter_Spawn ->
// ftCo_800A101C; and each of the player's fighters' Fighter.cpu.kind, Nana's excepted), dropping the command the
// CPU was running (ftCo_800A101C's own reset of csP / write_pos / the CPU's pad). --cpulog logs the CPUs' state.
//
// Frame capture (--frames SPEC --frames-out DIR; needs a real video backend, see run_probe.py):
//  - GXCopyDisp entry (the EFB->XFB copy that ends every rendered frame: gmscene.c's main loop
//    runs the pending logic ticks, draws, then HSD_VICopyXFBAsync -> HSD_VICopyEFB2XFBPtr ->
//    GXCopyDisp(xfb, clear)): remember (xfb address r3, s_tick). s_tick is the last tick whose
//    logic ran, so that XFB holds the picture of the state trace line s_tick describes.
//  - on_present(xfb) (Dolphin presents a new XFB at a VI field): if the oldest remembered copy to
//    that address is for a requested tick T, save it as DIR/tick_T.png. Copies older than it that
//    were never presented are dropped (logged). A tick whose logic ran without a render after it
//    (a lag frame: several logic ticks before one draw) has no frame of its own (logged).
//  Every present is logged to DIR/frames.log. The hook is installed whether or not frames are
//  captured and changes nothing in the game, so the trace is the same with capture on or off.
//
// Menu mode (--menu, --menu-bare; research/ui_backdrops.md): the game boots as on a console (no mode is changed: the
// menus need what GM_BOOT and the title set up), port 1 tapping A and Start until the main menu opens (the memory card
// prompt, with no card "continue without saving", the opening movie, the title); no pad is written after that. The
// menu's backdrop proc (mnmain.c mn_8022EAE0: HSD_JObjAnimAll; mn_80229B2C made its GObj and requested the animation
// from frame 0) first runs in tick 0 and every pad hook after it starts the next tick, so --frames saves the menu's
// frames by those ticks; each run (before its AnimAll) logs the backdrop's animation frame (the first joint down from
// the root that has an AObj) to frames.log, pairing a frame with the backdrop's own clock. --menu-bare draws only the
// backdrop: the menu camera's GX links cut to 0-2 and the text camera's to none each tick. No fighters, no trace
// lines; it stops at --ticks. (mn_8022EAE0 and the cameras are named by their address in the decomp.)
//
// Trace semantics: line `tick: t` is written at the start of tick t+1 and describes the state
// tick t left; tick t's inputs are the script lines with tick <= t. Tick 0 is the first tick in
// which the scripted fighters exist (the Ready/GO countdown is included).

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "dlock.h"
#include "dprobe.h"
#include "melee_layout.h"
#include "prcpu.h"

#define MAX_RNG 4096
#define MAX_FT 8
#define PPC_BLR 0x4E800020u

enum { RNG_RAND, RNG_RANDF, RNG_RANDI };
static const char *const k_rng_fn[] = { "HSD_Rand", "HSD_Randf", "HSD_Randi" };

typedef struct { uint32_t site; uint8_t fn; int32_t max; uint32_t ival; float fval; } rng_rec;

static probe_args s_args;
static script s_script;
static FILE *s_out;
static int s_ckind[SCRIPT_MAX_PORTS] = { -1, -1, -1, -1 };
static int s_stkind = -1;
// (static in the decomp, so not in melee_layout.h) the music mix update and the music volume it reads
#define SYM_lbAudioAx_fn_80024654   0x80024654u
#define ADDR_lbAudioAx_music_volume 0x804D3884u
static uint32_t s_hooks[256];
static uint32_t s_hook_pad;                 // inside HSD_PadRenewMasterStatus
static uint32_t s_rand_blr, s_randf_blr[4], s_randi_blr;
static int s_nrandf_blr;
static int s_forced_mode, s_setup_done, s_done;
static long s_tick = -1;                    // index of the tick now running
static long s_max_ticks;
static int s_next_event;
static script_held s_held[SCRIPT_MAX_PORTS];
static rng_rec s_rng[MAX_RNG];
static int s_nrng, s_rng_dropped;
static int32_t s_randi_max;
static struct { uint32_t fp; long enter_tick; } s_ft_state[MAX_FT];
static int s_next_percent;
static void apply_percent(long tick);
static int capture_pending(void);
static int on_hit_hook(uint32_t pc);
static int on_sfx_hook(uint32_t pc);
static void dump_sfx(FILE *o);
static int s_nsfx;

// --- hit events (TRACE.md §2.1) ---

#define MAX_EVENTS 64
#define MAX_BLR 16
typedef struct {
    char json[1024];          // without the closing brace
    uint32_t attacker_fp;     // nonzero: append the attacker's hitlag at dump time
} hit_event;
static hit_event s_events[MAX_EVENTS];
static int s_nevents, s_events_dropped;
static uint32_t s_hook_calcangle;           // after ftCo_8008DCE0's call to ftCo_Damage_CalcAngle
static uint32_t s_blr_grab[MAX_BLR], s_blr_resolve[MAX_BLR], s_blr_launch[MAX_BLR], s_blr_exit[MAX_BLR],
                s_blr_every[MAX_BLR];
static int s_nblr_grab, s_nblr_resolve, s_nblr_launch, s_nblr_exit, s_nblr_every;
static uint32_t s_grab_fp;
// Fighter_procCollResolve snapshot at entry
static struct {
    uint32_t fp;
    float percent, percent_temp, kb_raw, shield;
    int32_t kb_angle, applied, clank_dmg, dealt;
    uint32_t element, source;
    int launched;             // ftCo_8008DCE0 ran inside this resolve
} s_res;
// ftCo_8008DCE0 in progress
static struct { uint32_t fp; float kb, angle_rad; int has_angle; int32_t kb_angle; float percent_temp; uint32_t source; } s_launch;
static struct { uint32_t fp; float kb[2], pos[2], stick[2], cstick[2]; } s_exit, s_every;

static int find_name(const char *const *table, int n, const char *name)
{
    for (int i = 0; i < n; i++)
        if (table[i][0] && !strcmp(table[i], name)) return i;
    return -1;
}

static int ctz8(uint8_t m) { int s = 0; while (!(m & 1)) { m >>= 1; s++; } return s; }

static void set_field8(uint32_t addr, uint8_t mask, unsigned v)
{
    uint8_t b = mem_r8(addr);
    mem_w8(addr, (uint8_t)((b & ~mask) | ((v << ctz8(mask)) & mask)));
}

// --- match setup ---

static void setup_match(void)
{
    const uint32_t smd = SYM_gmVsMelee_StartData;
    mem_w16(smd + RULES_STKIND, (uint16_t)s_stkind);
    if (s_script.items_off) {
        mem_w8(smd + RULES_ITEM_FREQ, 0xFF);        // -1: no items
        mem_w32(smd + RULES_ITEM_MASK, 0);
        mem_w32(smd + RULES_ITEM_MASK + 4, 0);
    } else {
        // "items freq N" / "items only K ...": the rules' frequency and item switch (StartMeleeRules.item_freq, x20: a u64 whose
        // bit k is ItemKind k, read by itspawn.c:it_8026D018 / it_8026D324)
        if (s_script.item_freq >= 0) mem_w8(smd + RULES_ITEM_FREQ, (uint8_t)s_script.item_freq);
        if (s_script.item_mask_set) {
            mem_w32(smd + RULES_ITEM_MASK, (uint32_t)(s_script.item_mask >> 32));
            mem_w32(smd + RULES_ITEM_MASK + 4, (uint32_t)s_script.item_mask);
        }
    }
    set_field8(smd + RULES_MATCH_KIND_BYTE, RULES_MATCH_KIND_MASK, K_MATCHKIND_STOCK);
    set_field8(smd + RULES_IS_STOCK_BYTE, RULES_IS_STOCK_MASK, 1);
    // "time M": the stock match's timer, in seconds as gm_1601.c's VS setup stores it (minutes * 60)
    int timed = s_script.time_min > 0;
    set_field8(smd + RULES_TIMER_ENABLED_BYTE, RULES_TIMER_ENABLED_MASK, (unsigned)timed);
    if (timed) mem_w32(smd + RULES_TIME_LIMIT, (uint32_t)s_script.time_min * 60u);
    for (int i = 0; i < K_GM_MAX_PLAYERS; i++) {
        uint32_t pl = smd + SMD_PLAYERS + (uint32_t)i * PID_SIZE;
        if (i >= SCRIPT_MAX_PORTS || s_ckind[i] < 0) {
            mem_w8(pl + PID_SLOT_TYPE, K_PKIND_NA);
            continue;
        }
        mem_w8(pl + PID_CKIND, (uint8_t)s_ckind[i]);
        mem_w8(pl + PID_SLOT_TYPE, s_script.cpu_level[i] ? K_PKIND_CPU : K_PKIND_HUMAN);
        if (s_script.cpu_level[i]) mem_w8(pl + PID_CPU_LEVEL, (uint8_t)s_script.cpu_level[i]);
        if (s_script.cpu_level[i] && s_args.play && (s_args.cpu_idle || s_args.cpu_router))   // (a trace keeps the mode's own)
            mem_w8(pl + PID_CPU_KIND, (uint8_t)(s_args.cpu_idle ? K_CPUKIND_STOP : K_CPUKIND_VS));
        mem_w8(pl + PID_STOCKS, (uint8_t)(s_script.stocks ? s_script.stocks : 4));
        mem_w8(pl + PID_COLOR, (uint8_t)s_script.costume[i]);
        mem_w8(pl + PID_SLOT, 0);                   // 0: pad port = player index
        mem_w8(pl + PID_TEAM, (uint8_t)i);
        set_field8(pl + PID_ENTRY_BYTE, PID_ENTRY_MASK, s_script.skip_entry ? 0 : 1);
        set_field8(pl + PID_RUMBLE_BYTE, PID_RUMBLE_MASK, 0);
    }
    // The seed the game stores at boot (OSGetTick) depends on emulated boot timing; replace it.
    // Default: the static initializer in baselib/random.c.
    mem_w32(mem_r32(SYM_HSD_RandSeedPtr), s_script.has_seed ? s_script.seed : 1);
}

// --- per-tick input injection ---

static void inject_inputs(void)
{
    const uint32_t lib = SYM_HSD_PadLibData;
    if (mem_r8(lib + PADLIB_QCOUNT) == 0) return;   // nothing will be consumed
    uint32_t entry = mem_r32(lib + PADLIB_QUEUE) + (uint32_t)mem_r8(lib + PADLIB_QREAD) * PADDATA_SIZE;
    for (int p = 0; p < SCRIPT_MAX_PORTS; p++) {
        if (s_ckind[p] < 0) continue;
        const script_held *h = &s_held[p];
        uint16_t b = 0;
        if (h->buttons & SCRIPT_BTN_A) b |= K_PAD_A;
        if (h->buttons & SCRIPT_BTN_B) b |= K_PAD_B;
        if (h->buttons & SCRIPT_BTN_X) b |= K_PAD_X;
        if (h->buttons & SCRIPT_BTN_Y) b |= K_PAD_Y;
        if (h->buttons & SCRIPT_BTN_Z) b |= K_PAD_Z;
        if (h->buttons & SCRIPT_BTN_R) b |= K_PAD_R;
        if (h->buttons & SCRIPT_BTN_L) b |= K_PAD_L;
        if (h->buttons & SCRIPT_BTN_START) b |= K_PAD_START;
        if (h->buttons & SCRIPT_BTN_DDOWN) b |= K_PAD_DDOWN;
        if (h->buttons & SCRIPT_BTN_DUP) b |= K_PAD_DUP;
        uint32_t st = entry + (uint32_t)p * PADSTATUS_SIZE;
        mem_w16(st + PADSTATUS_BUTTON, b);
        mem_w8(st + PADSTATUS_STICK_X, (uint8_t)h->sx);
        mem_w8(st + PADSTATUS_STICK_Y, (uint8_t)h->sy);
        mem_w8(st + PADSTATUS_SUBSTICK_X, (uint8_t)h->cx);
        mem_w8(st + PADSTATUS_SUBSTICK_Y, (uint8_t)h->cy);
        mem_w8(st + PADSTATUS_TRIGGER_L, h->la);
        mem_w8(st + PADSTATUS_TRIGGER_R, h->ra);
        mem_w8(st + PADSTATUS_ANALOG_A, 0);
        mem_w8(st + PADSTATUS_ANALOG_B, 0);
        mem_w8(st + PADSTATUS_ERR, 0);
    }
}

// --- trace output ---

static uint32_t fighter_gobj(int port, int sub)
{
    return mem_r32(SYM_player_slots + (uint32_t)port * PLAYER_SIZE + PLAYER_ENTITY + 4u * (uint32_t)sub);
}

// --- the CPUs in a verify session (see the header comment) ---

static PrCpu s_cpu = { .fd = -1 };
static uint8_t s_cpu_lanes, s_cpu_applied;   // the scripted CPU ports (bit per port), those set to fight in the game

static void cpu_set(int port, int fight)
{
    uint32_t kind = fight ? K_CPUKIND_VS : K_CPUKIND_STOP, level = (uint32_t)s_script.cpu_level[port];
    uint32_t pl = SYM_player_slots + (uint32_t)port * PLAYER_SIZE;
    mem_w8(pl + PLAYER_CPU_TYPE, (uint8_t)kind);   // ref: melee src/melee/pl/player.c:Player_SetPlayerAndEntityCpuType
    mem_w8(pl + PLAYER_CPU_LEVEL, (uint8_t)level);
    for (int sub = 0; sub < K_PL_MAX_SUB_FIGHTERS; sub++) {
        uint32_t g = fighter_gobj(port, sub), fp = g ? mem_r32(g + GOBJ_USER_DATA) : 0;
        if (!fp || mem_r32(fp + FT_KIND) == K_FT_KIND_NANA) continue;   // (Nana follows Popo: her own kind)
        // ref: melee src/melee/ft/kinds/ftCommon/ftCo_0A01.c:ftCo_800A101C (kind, level, the command and pad reset)
        mem_w32(fp + FT_CPU_KIND, kind);
        mem_w32(fp + FT_CPU_LEVEL, level);
        mem_w32(fp + FT_CPU_CSP, 0);
        mem_w32(fp + FT_CPU_CMD_DURATION, 0);
        mem_w32(fp + FT_CPU_WRITE_POS, fp + FT_CPU_BUFFER);
        mem_w32(fp + FT_CPU_BUTTONS, 0);
        mem_w16(fp + FT_CPU_LSTICK, 0);
        mem_w16(fp + FT_CPU_CSTICK, 0);
        mem_w8(fp + FT_CPU_LTRIGGER, 0);
        mem_w8(fp + FT_CPU_RTRIGGER, 0);
    }
}

// --- the playtest's place (docs/PLAYTEST.md "place"; research/melee/claims.toml melee.playtest.place) ---
//
// The router's place command (prcpu_place_pending) puts every fighter at its --marks position. At the next tick's
// start (before the tick's logic) each fighter's position is written (Fighter.cur_pos and prev_pos, and the collision
// data's cur / prev / last positions, so the collision step sees no movement from where it was), every velocity and
// the ground speeds are zeroed (self, knockback, shield-knockback, the unknown ones, the nudge), the facing set, and
// Fighter.input_cb (the callback the input pass calls each tick: fighter.c:Fighter_procInput) is pointed at
// ftCo_Fall_Enter, which the game runs for the fighter in that pass with the fighter's own pointer: for a grounded
// fighter it enters Fall and ftCommon_8007D5D4 makes it airborne (a one-shot: Fighter_ChangeMotionState puts the
// next state's own callbacks back). The fighter, on the floor's height with no speed, lands in the same tick's collision
// step, on whichever floor line is under it. The landing state that follows (Landing, LandingFallSpecial: a fighter
// that was hit lands with the long lag) is then ended into Wait the same way, through ft_8008A2BC (the game's "end
// many actions if no frames are remaining": the common transition to Wait, which the game calls with the gobj alone):
// a fighter the game itself put there, standing, within a few ticks.
// A fighter in hitlag waits for it to end (its input pass is skipped), up to PLACE_WAIT_TICKS; the dead and the
// reviving (motion ids below Wait) are left alone.
static int bit(uint32_t fp, uint32_t byte, uint8_t mask);
#define PLACE_WAIT_TICKS 120
#define K_MS_WAIT 14   // ftCo_MS_Wait (kMeleeCommonMotionNames)
static struct { float x, y; int facing; } s_mark[SCRIPT_MAX_PORTS];
static int s_nmarks;
static uint8_t s_place_want;           // ports waiting to be placed
static uint8_t s_place_land;           // ports placed whose landing is still to be ended into Wait
static long s_place_land_until;
#define K_MS_LANDING 42                // ftCo_MS_Landing, LandingFallSpecial (kMeleeCommonMotionNames)
#define K_MS_LANDING_FALL_SPECIAL 43
static long s_place_since, s_place_log_until = -1;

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

// 1: placed; 0: not yet (hitlag); -1: nothing to place
static int place_fighter(int port)
{
    uint32_t g = fighter_gobj(port, 0), fp = g ? mem_r32(g + GOBJ_USER_DATA) : 0;
    if (!fp || port >= s_nmarks || (int32_t)mem_r32(fp + FT_MOTION_ID) < K_MS_WAIT) return -1;
    if (bit(fp, FT_IN_HITLAG_BYTE, FT_IN_HITLAG_MASK) && s_tick - s_place_since < PLACE_WAIT_TICKS) return 0;
    float x = s_mark[port].x, y = s_mark[port].y;
    int f = s_mark[port].facing;
    for (uint32_t o = 0x74; o < 0xB0; o += 4) mem_w32(fp + o, 0);   // accel, self, knockback, shield knockback, unknown velocities
    for (uint32_t o = 0; o < 12; o += 4) mem_w32(fp + 0xD4 + o, 0);   // xD4_unk_vel
    for (uint32_t o = 0xE4; o < 0x100; o += 4) mem_w32(fp + o, 0);    // the ground accelerations and speeds, the nudge
    for (uint32_t o = 0; o < 12; o += 4) mem_w32(fp + 0xC8 + o, 0);   // pos_delta
    const uint32_t pos[] = { FT_CUR_POS, 0xBC, FT_COLL_CUR_POS, FT_COLL_PREV_POS, FT_COLL_LAST_POS };
    for (int i = 0; i < 5; i++) {
        mem_wf32(fp + pos[i], x), mem_wf32(fp + pos[i] + 4, y), mem_wf32(fp + pos[i] + 8, 0.0f);
    }
    mem_wf32(fp + FT_FACING_DIR, (float)f);
    mem_w16(fp + FT_COLL_FACING, (uint16_t)(int16_t)f);
    mem_w32(fp + FT_HITLAG_FRAMES, 0);
    mem_w32(fp + FT_INPUT_CB, SYM_ftCo_Fall_Enter);   // the game runs it in this tick's input pass
    s_place_land |= (uint8_t)(1u << port);
    s_place_land_until = s_tick + PLACE_WAIT_TICKS;
    return 1;
}

static void place_tick(void)
{
    if (s_cpu.fd >= 0 && prcpu_place_pending(&s_cpu)) {
        s_place_want = 0;
        for (int p = 0; p < SCRIPT_MAX_PORTS; p++)
            if (s_ckind[p] >= 0 && p < s_nmarks) s_place_want |= (uint8_t)(1u << p);
        s_place_since = s_tick;
        probe_log("melee: tick %ld: place command (lanes %x%s)", s_tick, s_place_want, s_nmarks ? "" : "; no --marks, nothing to do");
        if (s_args.placelog) s_place_log_until = s_tick + 40;
    }
    for (int p = 0; p < SCRIPT_MAX_PORTS && s_place_want; p++) {
        if (!(s_place_want >> p & 1u)) continue;
        int r = place_fighter(p);
        if (r == 0) continue;
        s_place_want &= (uint8_t)~(1u << p);
        if (r > 0)
            probe_log("melee: tick %ld: P%d placed at (%g, %g) facing %d", s_tick, p + 1, (double)s_mark[p].x, (double)s_mark[p].y,
                      s_mark[p].facing);
    }
    for (int p = 0; p < SCRIPT_MAX_PORTS && s_place_land; p++) {   // the landing after the fall: into Wait
        if (!(s_place_land >> p & 1u)) continue;
        uint32_t g = fighter_gobj(p, 0), fp = g ? mem_r32(g + GOBJ_USER_DATA) : 0;
        int32_t m = fp ? (int32_t)mem_r32(fp + FT_MOTION_ID) : K_MS_WAIT;
        if (s_tick > s_place_land_until || m == K_MS_WAIT || (m > K_MS_WAIT && m != 29 && m != K_MS_LANDING && m != K_MS_LANDING_FALL_SPECIAL &&
                                                          mem_r32(fp + FT_GROUND_OR_AIR) == 0)) {
            s_place_land &= (uint8_t)~(1u << p);   // (done, or it is doing something of its own now)
        } else if ((m == K_MS_LANDING || m == K_MS_LANDING_FALL_SPECIAL) && mem_r32(fp + FT_GROUND_OR_AIR) == 0) {
            mem_w32(fp + FT_INPUT_CB, SYM_ft_8008A2BC);
            s_place_land &= (uint8_t)~(1u << p);
        }
    }
    if (s_place_log_until >= s_tick)   // (tests) the fighters' state each tick after
        for (int p = 0; p < SCRIPT_MAX_PORTS; p++) {
            uint32_t g = s_ckind[p] >= 0 ? fighter_gobj(p, 0) : 0, fp = g ? mem_r32(g + GOBJ_USER_DATA) : 0;
            if (fp)
                probe_log("placelog tick %ld: P%d motion %d pos %.3f %.3f facing %.0f air %d vel %.3f %.3f grvel %.3f floor %d hitlag %d", s_tick,
                          p + 1, (int32_t)mem_r32(fp + FT_MOTION_ID), (double)mem_rf32(fp + FT_CUR_POS), (double)mem_rf32(fp + FT_CUR_POS + 4),
                          (double)mem_rf32(fp + FT_FACING_DIR), (int)mem_r32(fp + FT_GROUND_OR_AIR), (double)mem_rf32(fp + FT_SELF_VEL),
                          (double)mem_rf32(fp + FT_SELF_VEL + 4), (double)mem_rf32(fp + FT_GR_VEL), (int)mem_r32(fp + FT_COLL_FLOOR_INDEX),
                          bit(fp, FT_IN_HITLAG_BYTE, FT_IN_HITLAG_MASK));
        }
}

// At a tick's start (the pad hook, before the tick's logic): the router's newest wish into the game.
static void cpu_tick(void)
{
    if (!s_cpu_lanes) return;
    uint8_t want = s_cpu.fd >= 0 ? s_cpu.live : s_cpu_applied;
    for (int p = 0; p < SCRIPT_MAX_PORTS; p++) {
        uint8_t bit = (uint8_t)(1u << p);
        if (!(s_cpu_lanes & bit) || (want & bit) == (s_cpu_applied & bit)) continue;
        cpu_set(p, (want & bit) != 0);
        probe_log("melee: tick %ld: P%d CPU %s (kind %d, level %d)", s_tick, p + 1, want & bit ? "fighting" : "idle",
                  want & bit ? K_CPUKIND_VS : K_CPUKIND_STOP, s_script.cpu_level[p]);
    }
    s_cpu_applied = want;
    if (s_args.cpulog && s_tick % 30 == 0)
        for (int p = 0; p < SCRIPT_MAX_PORTS; p++) {
            uint32_t g = (s_cpu_lanes >> p & 1u) ? fighter_gobj(p, 0) : 0, fp = g ? mem_r32(g + GOBJ_USER_DATA) : 0;
            if (fp)
                probe_log("cpulog tick %ld: P%d kind %d level %d motion %d pos %.3f %.3f percent %.1f", s_tick, p + 1,
                          (int32_t)mem_r32(fp + FT_CPU_KIND), (int32_t)mem_r32(fp + FT_CPU_LEVEL),
                          (int32_t)mem_r32(fp + FT_MOTION_ID), (double)mem_rf32(fp + FT_CUR_POS),
                          (double)mem_rf32(fp + FT_CUR_POS + 4), (double)mem_rf32(fp + FT_PERCENT));
        }
}

static void put_f(FILE *o, uint32_t a) { fprintf(o, "%.9g", mem_rf32(a)); }
static void put_v2(FILE *o, uint32_t a) { fprintf(o, "[%.9g,%.9g]", mem_rf32(a), mem_rf32(a + 4)); }
static void put_v3(FILE *o, uint32_t a) { fprintf(o, "[%.9g,%.9g,%.9g]", mem_rf32(a), mem_rf32(a + 4), mem_rf32(a + 8)); }
static int bit(uint32_t fp, uint32_t byte, uint8_t mask) { return (mem_r8(fp + byte) & mask) != 0; }

// Port of a Fighter* (and whether it's the sub-fighter, Nana), or -1.
static int port_of_fp(uint32_t fp, int *sub)
{
    if (!fp) return -1;
    for (int p = 0; p < SCRIPT_MAX_PORTS; p++) {
        if (s_ckind[p] < 0) continue;
        for (int s = 0; s < K_PL_MAX_SUB_FIGHTERS; s++) {
            uint32_t g = fighter_gobj(p, s);
            if (g && mem_r32(g + GOBJ_USER_DATA) == fp) {
                if (sub) *sub = s;
                return p;
            }
        }
    }
    return -1;
}

static int port_of_gobj(uint32_t gobj, int *sub)
{
    for (int p = 0; gobj && p < SCRIPT_MAX_PORTS; p++) {
        if (s_ckind[p] < 0) continue;
        for (int s = 0; s < K_PL_MAX_SUB_FIGHTERS; s++)
            if (fighter_gobj(p, s) == gobj) {
                if (sub) *sub = s;
                return p;
            }
    }
    return -1;
}

// Fighter.parts index of a joint (the bone id the move scripts use), or -1.
static int bone_index(uint32_t fp, uint32_t jobj)
{
    uint32_t parts = mem_r32(fp + FT_PARTS);
    for (int i = 0; parts && jobj && i < K_MAX_FT_PARTS; i++)
        if (mem_r32(parts + (uint32_t)i * FTBONE_SIZE) == jobj) return i;
    return -1;
}

static const char *hurt_state_name(uint32_t s)
{
    // HurtCapsuleState (lb/forward.h): Enabled takes hits; Disabled registers the hit but takes
    // no damage (ftColl_80076ED8 requires state == Enabled to log damage); Intangible is skipped.
    return s == K_HURT_ENABLED ? "normal" : s == K_HURT_DISABLED ? "invincible"
         : s == K_HURT_INTANGIBLE ? "intangible" : "unknown";
}

static void put_hitbox_bone(FILE *o, int bone, int id, uint32_t h, int first)
{
    fprintf(o, "%s{\"id\":%d,\"group\":%u,\"bone\":%d", first ? "" : ",", id, mem_r32(h + HIT_GROUP), bone);
    fputs(",\"pos\":", o); put_v3(o, h + HIT_POS);
    fputs(",\"pos_prev\":", o); put_v3(o, h + HIT_POS_PREV);
    fputs(",\"size\":", o); put_f(o, h + HIT_SCALE);
    fputs(",\"damage\":", o); put_f(o, h + HIT_DAMAGE);
    fprintf(o, ",\"angle\":%d,\"kbg\":%u,\"bkb\":%u,\"wkb\":%u,\"element\":%u,\"shield_damage\":%d",
            (int32_t)mem_r32(h + HIT_KB_ANGLE), mem_r32(h + HIT_KBG), mem_r32(h + HIT_BKB), mem_r32(h + HIT_WKB),
            mem_r32(h + HIT_ELEMENT), (int32_t)mem_r32(h + HIT_SHIELD_DMG));
    uint8_t fl = mem_r8(h + HIT_CLANK_BYTE);   // x40_b0..b3 share one byte
    int nf = 0;
    fputs(",\"flags\":[", o);
    if (fl & HIT_GROUND_MASK) fprintf(o, "%s\"ground\"", nf++ ? "," : "");
    if (fl & HIT_AIR_MASK) fprintf(o, "%s\"air\"", nf++ ? "," : "");
    if (fl & HIT_CLANK_MASK) fprintf(o, "%s\"clank\"", nf++ ? "," : "");
    if (fl & HIT_REBOUND_MASK) fprintf(o, "%s\"rebound\"", nf++ ? "," : "");
    fputs("],\"hit\":[", o);
    int nh = 0;
    for (int v = 0; v < HIT_NVICTIMS; v++) {
        uint32_t victim = mem_r32(h + HIT_VICTIMS + (uint32_t)v * HITVICTIM_SIZE);
        if (!victim) continue;
        int port = port_of_fp(victim, NULL);   // victims are Fighter* (or items: -1)
        fprintf(o, "%s%d", nh++ ? "," : "", port);
    }
    fprintf(o, "],\"x\":{\"melee\":{\"state\":%u,\"unstaled\":%u,\"sfx\":[%d,%d],\"offset\":", mem_r32(h + HIT_STATE),
            mem_r32(h + HIT_UNSTALED), (int32_t)mem_r32(h + HIT_SFX_SEVERITY), (int32_t)mem_r32(h + HIT_SFX_KIND));
    put_v3(o, h + HIT_OFFSET);
    fputs("}}}", o);
}

static void put_hitbox(FILE *o, uint32_t fp, int id, uint32_t h, int first)
{
    put_hitbox_bone(o, bone_index(fp, mem_r32(h + HIT_JOBJ)), id, h, first);
}

// TRACE.md §2.1 per-fighter hit state.
static void dump_hit_state(FILE *o, uint32_t fp, int port, int sub)
{
    for (int pass = 0; pass < 2; pass++) {   // 0: hitboxes, 1: grab boxes (element Catch)
        fputs(pass ? ",\"grabboxes\":[" : ",\"hitboxes\":[", o);
        int first = 1;
        for (int i = 0; i < 4; i++) {
            uint32_t h = fp + FT_HITBOXES + (uint32_t)i * HIT_SIZE;
            if (mem_r32(h + HIT_STATE) == K_HIT_DISABLED) continue;
            if ((mem_r32(h + HIT_ELEMENT) == K_ELEMENT_CATCH) != pass) continue;
            put_hitbox(o, fp, i, h, first);
            first = 0;
        }
        fputs("]", o);
    }
    fputs(",\"hurtboxes\":[", o);
    int n = mem_r8(fp + FT_HURT_LEN);
    for (int i = 0; i < n && i < 15; i++) {
        uint32_t c = fp + FT_HURT + (uint32_t)i * FHURT_SIZE;
        fprintf(o, "%s{\"id\":%d,\"bone\":%d,\"shape\":\"capsule\",\"a\":", i ? "," : "", i,
                (int32_t)mem_r32(c + HURT_BONE_IDX));
        put_v3(o, c + HURT_A_POS);
        fputs(",\"b\":", o); put_v3(o, c + HURT_B_POS);
        fputs(",\"size\":", o); put_f(o, c + HURT_SCALE);
        fprintf(o, ",\"state\":\"%s\",\"x\":{\"melee\":{\"height\":%d,\"grabbable\":%d}}}",
                hurt_state_name(mem_r32(c + HURT_STATE)), (int32_t)mem_r32(c + FHURT_HEIGHT),
                (int32_t)mem_r32(c + FHURT_GRABBABLE));
    }
    fputs("]", o);
    // ftColl_GetHitStatus: the fighter-wide state is the max of x221D_b6, x1988 (set by the move
    // script, ftColl_8007B62C) and x198C (timed: ftColl_8007B760 intangible x1990, B7A4 invincible x1994).
    int32_t body_sub = (int32_t)mem_r32(fp + FT_BODY_STATE), body_timed = (int32_t)mem_r32(fp + FT_BODY_TIMED);
    int immune = bit(fp, FT_HIT_IMMUNE_BYTE, FT_HIT_IMMUNE_MASK);
    int st = immune;
    if (body_sub > st) st = body_sub;
    if (body_timed > st) st = body_timed;
    fprintf(o, ",\"body\":{\"state\":\"%s\",\"intangible\":%d,\"invincible\":%d,\"x\":{\"melee\":{\"script\":%d,"
               "\"timed\":%d,\"x221D_b6\":%d}}}",
            hurt_state_name((uint32_t)st), (int32_t)mem_r32(fp + FT_INTANGIBLE_TIMER),
            (int32_t)mem_r32(fp + FT_INVINCIBLE_TIMER), body_sub, body_timed, immune);
    fprintf(o, ",\"shield\":{\"active\":%s,\"health\":", bit(fp, FT_SHIELD_ON_BYTE, FT_SHIELD_ON_MASK) ? "true" : "false");
    put_f(o, fp + FT_SHIELD_HEALTH);
    fputs(",\"size\":", o); put_f(o, fp + FT_SHIELD_SIZE);
    fputs(",\"x\":{\"melee\":{\"lightshield\":", o); put_f(o, fp + FT_LIGHTSHIELD);
    fputs(",\"pos\":", o); put_v3(o, fp + FT_SHIELD_POS);
    fputs("}}}", o);
    // The reflector (ftColl_CreateReflectHit): its bubble's size and last computed centre.
    fprintf(o, ",\"reflect\":{\"active\":%s,\"size\":", bit(fp, FT_REFLECTING_BYTE, FT_REFLECTING_MASK) ? "true" : "false");
    put_f(o, fp + FT_REFLECT_HIT + HITRES_SIZE);
    fputs(",\"x\":{\"melee\":{\"pos\":", o); put_v3(o, fp + FT_REFLECT_HIT + HITRES_POS);
    fputs("}}}", o);
    if (sub == 0) {
        // pl/types.h StaleMoveTable; ft_0881.c:ft_80089118 reads backwards from current_index - 1.
        uint32_t t = SYM_player_slots + (uint32_t)port * PLAYER_SIZE + PLAYER_STALE;
        fputs(",\"stale\":{\"queue\":[", o);
        for (int i = 0; i < STALE_NMOVES; i++)
            fprintf(o, "%s{\"move\":%u,\"instance\":%u}", i ? "," : "", mem_r16(t + STALE_MOVES + 4u * (uint32_t)i),
                    mem_r16(t + STALE_MOVES + 4u * (uint32_t)i + 2));
        fprintf(o, "],\"next\":%d}", (int32_t)mem_r32(t + STALE_INDEX));
    }
}

static long state_enter_tick(uint32_t fp)
{
    for (int i = 0; i < MAX_FT; i++)
        if (s_ft_state[i].fp == fp) return s_ft_state[i].enter_tick;
    return -2;
}

static int is_item_gobj(uint32_t gobj);
static uint32_t item_serial(uint32_t ip);

static void dump_fighter(FILE *o, int port, int sub, uint32_t gobj, int first)
{
    uint32_t fp = mem_r32(gobj + GOBJ_USER_DATA);
    int kind = (int32_t)mem_r32(fp + FT_KIND);
    int msid = (int32_t)mem_r32(fp + FT_MOTION_ID);
    const char *kname = kind >= 0 && kind < (int)(sizeof kMeleeFighterKindNames / sizeof *kMeleeFighterKindNames)
                            ? kMeleeFighterKindNames[kind] : "";
    fprintf(o, "%s{\"port\":%d,\"char\":\"%s\",\"state\":%d", first ? "" : ",", port, kname, msid);
    const char *sname = NULL;
    if (msid >= 0 && msid < K_FTCO_MS_COUNT) {
        sname = kMeleeCommonMotionNames[msid];
    } else if (kind >= 0 && kind < (int)(sizeof kMeleeKindMotionNames / sizeof *kMeleeKindMotionNames)) {
        int i = msid - K_FTCO_MS_COUNT;
        if (i >= 0 && i < kMeleeKindMotionNames[kind].count) sname = kMeleeKindMotionNames[kind].names[i];
    }
    if (sname && *sname) fprintf(o, ",\"state_name\":\"%s\"", sname);
    long enter = state_enter_tick(fp);
    if (enter > -2) fprintf(o, ",\"state_frame\":%ld", s_tick - enter);
    fputs(",\"anim_frame\":", o); put_f(o, fp + FT_CUR_ANIM_FRAME);
    fputs(",\"anim_rate\":", o); put_f(o, fp + FT_FRAME_SPEED_MUL);
    fputs(",\"pos\":", o); put_v3(o, fp + FT_CUR_POS);
    fputs(",\"facing\":", o); put_f(o, fp + FT_FACING_DIR);
    fprintf(o, ",\"ground\":%s", (int32_t)mem_r32(fp + FT_GROUND_OR_AIR) == K_GA_GROUND ? "true" : "false");
    // Every velocity channel Fighter keeps (fighter.c:Fighter_procUpdate sums them).
    fputs(",\"vel\":{\"self\":", o); put_v3(o, fp + FT_SELF_VEL);
    fputs(",\"self_accel\":", o); put_v3(o, fp + FT_SELF_ACCEL);
    fputs(",\"knockback\":", o); put_v3(o, fp + FT_KB_VEL);
    fputs(",\"attacker_shield_knockback\":", o); put_v3(o, fp + FT_ATK_SHIELD_KB);
    fputs(",\"xA4\":", o); put_v3(o, fp + FT_XA4_UNK_VEL);
    fputs(",\"xD4\":", o); put_v3(o, fp + FT_XD4_UNK_VEL);
    fputs(",\"ground\":", o); put_f(o, fp + FT_GR_VEL);
    fputs(",\"ground_accel_1\":", o); put_f(o, fp + FT_GROUND_ACCEL_1);
    fputs(",\"ground_accel_2\":", o); put_f(o, fp + FT_GROUND_ACCEL_2);
    fputs(",\"ground_knockback\":", o); put_f(o, fp + FT_GROUND_KB_VEL);
    fputs(",\"ground_attacker_shield_knockback\":", o); put_f(o, fp + FT_GROUND_ATK_SHIELD_KB_VEL);
    fputs(",\"nudge\":", o); put_v2(o, fp + FT_NUDGE_VEL);
    fputs("}", o);
    fprintf(o, ",\"jumps_used\":%u", mem_r8(fp + FT_JUMPS_USED));
    fputs(",\"percent\":", o); put_f(o, fp + FT_PERCENT);
    fputs(",\"hitlag\":", o); put_f(o, fp + FT_HITLAG_FRAMES);
    int in_hitstun = bit(fp, FT_HITSTUN_FLAG_BYTE, FT_HITSTUN_FLAG_MASK);
    // Remaining hitstun lives in the Damage states' motion vars (ftCo_Damage.c: mv.co.damage.x0)
    // and only means something while the hitstun flag is set.
    fputs(",\"hitstun\":", o);
    if (in_hitstun) put_f(o, fp + FT_MV_DAMAGE_HITSTUN); else fputs("0", o);
    fputs(",\"stick\":", o); put_v2(o, fp + FT_LSTICK);
    fprintf(o, ",\"buttons\":%u", mem_r32(fp + FT_HELD_BUTTONS));
    uint32_t ecb = fp + FT_COLL_ECB;
    fputs(",\"ecb\":{\"top\":", o); put_v2(o, ecb + FTECB_TOP);
    fputs(",\"bottom\":", o); put_v2(o, ecb + FTECB_BOTTOM);
    fputs(",\"left\":", o); put_v2(o, ecb + FTECB_LEFT);
    fputs(",\"right\":", o); put_v2(o, ecb + FTECB_RIGHT);
    fputs("}", o);
    dump_hit_state(o, fp, port, sub);
    fprintf(o, ",\"x\":{\"melee\":{\"sub\":%d,\"anim_id\":%d", sub, (int32_t)mem_r32(fp + FT_ANIM_ID));
    fputs(",\"cstick\":", o); put_v2(o, fp + FT_CSTICK);
    fputs(",\"trigger\":", o); put_f(o, fp + FT_TRIGGERS);
    fprintf(o, ",\"walljump_used\":%u,\"fall_fast\":%d,\"allow_interrupt\":%d,\"in_hitlag\":%d,\"hitstun_flag\":%d",
            mem_r8(fp + FT_WALLJUMP_USED), bit(fp, FT_FALL_FAST_BYTE, FT_FALL_FAST_MASK),
            bit(fp, FT_ALLOW_INTERRUPT_BYTE, FT_ALLOW_INTERRUPT_MASK), bit(fp, FT_IN_HITLAG_BYTE, FT_IN_HITLAG_MASK),
            in_hitstun);
    fprintf(o, ",\"ecb_lock\":%d,\"env_flags\":%u,\"floor_line\":%d", (int32_t)mem_r32(fp + FT_ECB_LOCK),
            mem_r32(fp + FT_COLL_ENV_FLAGS), (int32_t)mem_r32(fp + FT_COLL_FLOOR_INDEX));
    fprintf(o, ",\"attack_id\":%d,\"attack_instance\":%u", (int32_t)mem_r32(fp + FT_ATTACK_ID),
            mem_r16(fp + FT_ATTACK_INSTANCE));
    fprintf(o, ",\"input_disabled\":%d", bit(fp, FT_INPUT_DISABLED_BYTE, FT_INPUT_DISABLED_MASK));
    if (sub) {   // a second fighter's CPU (Nana's AI: Fighter.cpu, ft/types.h CpuFighter): its behaviour, destination, counters
        uint32_t c = fp + FT_CPU_KIND - 0xC;
        fprintf(o, ",\"cpu\":{\"x18\":%d,\"x1C\":%d,\"level\":%d,\"x7C\":%d,\"x80\":%d,\"dur\":%u,\"flags\":%u,\"x54\":",
                (int32_t)mem_r32(c + 0x18), (int32_t)mem_r32(c + 0x1C), (int32_t)mem_r32(c + 0x10), (int32_t)mem_r32(c + 0x7C),
                (int32_t)mem_r32(c + 0x80), mem_r32(c + 0x44C), mem_r32(c + 0xF8));
        put_v2(o, c + 0x54);
        fputs("}", o);
    }
    {   // the held item's id (Fighter.item_gobj: Item.x1C), -1 none
        uint32_t ig = mem_r32(fp + FT_ITEM_GOBJ);
        fprintf(o, ",\"item\":%d", ig && is_item_gobj(ig) ? (int)item_serial(mem_r32(ig + GOBJ_USER_DATA)) : -1);
        if (ig) {   // research: the item throw's hand place and timer (ftCo_80095EFC)
            fputs(",\"throw_prev\":", o);
            put_v3(o, fp + FT_MV_ITEMTHROW_X8);
            fputs(",\"cmd_timer\":", o);
            put_f(o, fp + FT_CMD_TIMER);
        }
    }
    fputs("}}}", o);
}

// -v: the movement attributes each fighter actually uses (Fighter.co_attrs, copied from its
// Pl*.dat at spawn), so a trace can be checked against them.
static void log_attrs(void)
{
    static const struct { const char *name; uint32_t off; } k[] = {
        { "walk_max_vel", ATTR_WALK_MAX_VEL }, { "ground_friction", ATTR_GROUND_FRICTION },
        { "dash_initial_velocity", ATTR_DASH_INITIAL_VELOCITY }, { "dash_max_velocity", ATTR_DASH_MAX_VELOCITY },
        { "jump_startup_time", ATTR_JUMP_STARTUP_TIME }, { "jump_v_initial_velocity", ATTR_JUMP_V_INITIAL_VELOCITY },
        { "hop_v_initial_velocity", ATTR_HOP_V_INITIAL_VELOCITY }, { "air_jump_v_multiplier", ATTR_AIR_JUMP_V_MULTIPLIER },
        { "gravity", ATTR_GRAVITY }, { "terminal_velocity", ATTR_TERMINAL_VELOCITY },
        { "air_drift_max", ATTR_AIR_DRIFT_MAX }, { "fast_fall_velocity", ATTR_FAST_FALL_VELOCITY },
    };
    for (int p = 0; p < SCRIPT_MAX_PORTS; p++) {
        uint32_t gobj = s_ckind[p] >= 0 ? fighter_gobj(p, 0) : 0;
        if (!gobj) continue;
        uint32_t attrs = mem_r32(gobj + GOBJ_USER_DATA) + FT_CO_ATTRS;
        char buf[1024];
        int n = 0;
        for (size_t i = 0; i < sizeof k / sizeof *k; i++)
            n += snprintf(buf + n, sizeof buf - (size_t)n, " %s=%.9g", k[i].name, mem_rf32(attrs + k[i].off));
        probe_log("melee: port %d attrs:%s weight=%.9g", p, buf, mem_rf32(mem_r32(gobj + GOBJ_USER_DATA) + FT_ATTR_WEIGHT));
    }
    // PlCo.dat constants of the hit formulas (ftColl_80079AB0 knockback, ftCo_8008DCE0 hitstun and
    // launch speed, ftCo_8008E5A4 DI, ftCo_Damage_OnExitHitlag ASDI), for research/melee/claims.toml.
    static const struct { const char *name; uint32_t off; } cd[] = {
        { "xF4", CD_KB_XF4 }, { "xF8", CD_KB_XF8 }, { "x110", CD_KB_X110 }, { "x114", CD_KB_X114 },
        { "x118", CD_KB_X118 }, { "x11C", CD_KB_X11C }, { "x120", CD_KB_X120 }, { "kb_max", CD_KB_MAX },
        { "kb_speed_x100", CD_KB_SPEED }, { "hitstun_x154", CD_HITSTUN_MUL }, { "di_deg_x1A8", CD_DI_DEGREES },
        { "asdi_x4BC", CD_ASDI_MUL }, { "sdi_pos_scale", CD_SDI_MUL }, { "phantom_x7A8", CD_PHANTOM_DIST },
        { "kb_squat_mul", CD_KB_SQUAT_MUL },
    };
    char buf[1024];
    int n = 0;
    uint32_t base = mem_r32(SYM_p_ftCommonData);
    for (size_t i = 0; i < sizeof cd / sizeof *cd; i++)
        n += snprintf(buf + n, sizeof buf - (size_t)n, " %s=%.9g", cd[i].name, mem_rf32(base + cd[i].off));
    probe_log("melee: ftCommonData:%s clank_range=%d", buf, (int32_t)mem_r32(base + CD_CLANK_RANGE));
}

// --- items (probes/TRACE.md §2.2): Melee's projectiles and articles are items ---

static uint32_t item_head(void) { return mem_r32(mem_r32(SYM_HSD_GObjPLinkHead) + 4u * K_PLINK_ITEM); }

static int is_item_gobj(uint32_t gobj)
{
    for (uint32_t g = item_head(); gobj && g; g = mem_r32(g + GOBJ_NEXT))
        if (g == gobj) return 1;
    return 0;
}

// An item's id: its spawn serial (Item.x1C, it_804D6D10++ in Item_80267AA8), stable for its life.
static uint32_t item_serial(uint32_t ip) { return mem_r32(ip + IT_SERIAL); }

static void dump_item(FILE *o, uint32_t gobj, int first)
{
    uint32_t ip = mem_r32(gobj + GOBJ_USER_DATA);
    int kind = (int32_t)mem_r32(ip + IT_KIND);
    const char *kname = kind >= 0 && kind < (int)(sizeof kMeleeItemKindNames / sizeof *kMeleeItemKindNames)
                            ? kMeleeItemKindNames[kind] : "";
    int owner = port_of_gobj(mem_r32(ip + IT_OWNER), NULL);
    fprintf(o, "%s{\"id\":%u,\"kind\":%d,\"kind_name\":\"%s\",\"owner\":%d,\"state\":%d", first ? "" : ",",
            item_serial(ip), kind, kname, owner, (int32_t)mem_r32(ip + IT_MSID));
    fputs(",\"anim_frame\":", o); put_f(o, ip + IT_ANIM_FRAME);
    fputs(",\"pos\":", o); put_v3(o, ip + IT_POS);
    fputs(",\"vel\":", o); put_v3(o, ip + IT_VEL);
    fputs(",\"facing\":", o); put_f(o, ip + IT_FACING);
    fprintf(o, ",\"ground\":%s", (int32_t)mem_r32(ip + IT_GA) == K_GA_GROUND ? "true" : "false");
    fputs(",\"lifetime\":", o); put_f(o, ip + IT_LIFETIME);
    fputs(",\"hitlag\":", o); put_f(o, ip + IT_HITLAG);
    fputs(",\"hitboxes\":[", o);
    int f = 1;
    for (int i = 0; i < 4; i++) {
        uint32_t h = ip + IT_HITBOXES + (uint32_t)i * IT_HITBOX_SIZE;
        if (mem_r32(h + HIT_STATE) == K_HIT_DISABLED) continue;
        put_hitbox_bone(o, 0, i, h, f);
        f = 0;
    }
    // x.melee.vars: the item's own variables (Item.xDD4_itemVar) as raw 32-bit words (each kind
    // keeps floats, ints and pointers there), for debugging
    fputs("],\"x\":{\"melee\":{\"vars\":[", o);
    for (int i = 0; i < 12; i++) fprintf(o, "%s%u", i ? "," : "", mem_r32(ip + IT_VARS + 4u * (uint32_t)i));
    fprintf(o, "],\"damage_dealt\":%d,\"damage_taken\":%d", (int32_t)mem_r32(ip + IT_DMG_DEALT),
            (int32_t)mem_r32(ip + IT_DMG_TAKEN));
    {   // research: the item's hurtboxes (Item.xACC_itemHurtbox, HurtCapsule): state, offsets, scale and the world ends as last
        // placed (a_pos / b_pos: the frame's first test against it)
        uint32_t n = mem_r8(ip + 0xAC8);
        fputs(",\"hurt\":[", o);
        for (uint32_t i = 0; i < n && i < 2; i++) {
            uint32_t h = ip + 0xACC + i * 0x44;
            fprintf(o, "%s[%d,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g]", i ? "," : "", (int32_t)mem_r32(h),
                    mem_rf32(h + 4), mem_rf32(h + 8), mem_rf32(h + 12), mem_rf32(h + 16), mem_rf32(h + 20), mem_rf32(h + 24),
                    mem_rf32(h + 0x1C), mem_rf32(h + 0x28), mem_rf32(h + 0x2C), mem_rf32(h + 0x30), mem_rf32(h + 0x34),
                    mem_rf32(h + 0x38), mem_rf32(h + 0x3C));
        }
        fputs("]", o);
        // research: the collision's ECB (Item.x378_itemColl.ecb: top, bottom, right, left points) and its prev_ecb
        uint32_t c = ip + 0x378;
        fputs(",\"ecb\":[", o);
        for (int k = 0; k < 16; k++) fprintf(o, "%s%.9g", k ? "," : "", mem_rf32(c + (k < 8 ? 0xA4u : 0xC4u - 0x20u) + 4u * (uint32_t)k));
        fputs("]", o);
    }
    {   // research: the world position of the model's root and its first child (a held item's attach bone),
        // as of the last matrix setup (HSD_JObj.mtx)
        uint32_t root = mem_r32(gobj + GOBJ_HSD_OBJ), child = root ? mem_r32(root + JOBJ_CHILD) : 0;
        if (root) fprintf(o, ",\"jroot\":[%.9g,%.9g,%.9g]", mem_rf32(root + JOBJ_MTX + 12), mem_rf32(root + JOBJ_MTX + 28),
                          mem_rf32(root + JOBJ_MTX + 44));
        if (child) fprintf(o, ",\"jattach\":[%.9g,%.9g,%.9g]", mem_rf32(child + JOBJ_MTX + 12), mem_rf32(child + JOBJ_MTX + 28),
                           mem_rf32(child + JOBJ_MTX + 44));
    }
    fputs("}}}", o);
}

static void dump_items(FILE *o)
{
    fputs(",\"items\":[", o);
    int first = 1;
    for (uint32_t g = item_head(); g; g = mem_r32(g + GOBJ_NEXT)) {
        dump_item(o, g, first);
        first = 0;
    }
    fputc(']', o);
}

// x.melee.stage (probes/TRACE.md §2.6): the collision joints mpLib moves with a map GObj's joint
// (CollJoint.x20, set by Ground_InitMapColl / mpLib_800552B0): `on`, a bit per such joint that is
// enabled and not hidden, and per joint on (keyed by its id) every vertex's position (CollVtx.pos,
// flattened x, y, x, y, ...) and the bound joint's animation frame; the raw CollJoint flags go in
// `flags`. Then the stages' own logic from their map GObjs' Ground.u: Fountain of Dreams' two
// platform pillars (`iz`, in their GObjs' order: left, right), Pokemon Stadium's transformation
// controller (`ps`), Randall's puff timer (`randall`).
#define K_PLINK_STAGE 5u               // GObj_Create(HSD_GOBJ_CLASS_STAGE, 5, 0): ground.c
#define K_CJ_ENABLED (1u << 16)        // CollJoint_Enabled (mp/forward.h)
#define K_CJ_HIDDEN (1u << 18)         // CollJoint_Hidden
static void dump_stage(FILE *o)
{
    uint32_t cd = mem_r32(SYM_mpLib_804D64B4), cj = mem_r32(SYM_groundCollJoint), cv = mem_r32(SYM_groundCollVtx);
    if (!cd || !cj || !cv) return;
    int n = (int32_t)mem_r32(cd + MCD_JOINT_COUNT);
    uint32_t on = 0;
    for (int j = 0; j < n && j < 32; j++) {
        uint32_t jp = cj + (uint32_t)j * CJ_SIZE;
        uint32_t flags = mem_r32(jp + CJ_FLAGS);
        if (mem_r32(jp + CJ_JOBJ) && (flags & K_CJ_ENABLED) && !(flags & K_CJ_HIDDEN)) on |= 1u << j;
    }
    fprintf(o, ",\"stage\":{\"on\":%u,\"joints\":{", on);
    int first = 1;
    for (int j = 0; j < n && j < 32; j++) {
        if (!(on & (1u << j))) continue;
        uint32_t jp = cj + (uint32_t)j * CJ_SIZE;
        uint32_t jobj = mem_r32(jp + CJ_JOBJ);
        fprintf(o, "%s\"%d\":{\"flags\":%u", first ? "" : ",", j, mem_r32(jp + CJ_FLAGS));
        first = 0;
        uint32_t aobj = mem_r32(jobj + JOBJ_AOBJ);
        if (aobj) { fputs(",\"frame\":", o); put_f(o, aobj + AOBJ_CURR_FRAME); }
        uint32_t inner = mem_r32(jp + CJ_INNER);
        int v0 = (int16_t)mem_r16(inner + MJ_VTX_START), nv = (int16_t)mem_r16(inner + MJ_VTX_COUNT);
        fputs(",\"v\":[", o);
        for (int k = 0; k < nv; k++) {
            uint32_t a = cv + (uint32_t)(v0 + k) * CV_SIZE + CV_POS;
            fprintf(o, "%s%.9g,%.9g", k ? "," : "", mem_rf32(a), mem_rf32(a + 4));
        }
        fputs("]}", o);
    }
    fputc('}', o);
    int niz = 0;
    for (uint32_t g = mem_r32(mem_r32(SYM_HSD_GObjPLinkHead) + 4u * K_PLINK_STAGE); g; g = mem_r32(g + GOBJ_NEXT)) {
        uint32_t gp = mem_r32(g + GOBJ_USER_DATA);
        if (!gp) continue;
        int map = (int32_t)mem_r32(gp + GR_MAP_ID);
        if (s_stkind == 2 && map == 4) {   // Fountain of Dreams: a platform pillar (grIzumi_801CC358)
            fprintf(o, "%s{\"state\":%d,\"timer\":%d,\"height\":%.9g,\"target\":%.9g}", niz++ ? "," : ",\"iz\":[",
                    (int16_t)mem_r16(gp + GR_IZ3_STATE), (int16_t)mem_r16(gp + GR_IZ3_TIMER),
                    mem_rf32(gp + GR_IZ3_HEIGHT), mem_rf32(gp + GR_IZ3_TARGET));
        } else if (s_stkind == 3 && map == 2) {   // Pokemon Stadium: the controller (grStadium_801D4548)
            fprintf(o, ",\"ps\":{\"state\":%d,\"timer\":%d,\"kind\":%d,\"prev\":%d,\"prev2\":%d}",
                    (int16_t)mem_r16(gp + GR_PS_STATE), (int32_t)mem_r32(gp + GR_PS_TIMER),
                    (int16_t)mem_r16(gp + GR_PS_KIND), (int16_t)mem_r16(gp + GR_PS_PREV), (int16_t)mem_r16(gp + GR_PS_PREV2));
        } else if (s_stkind == 8 && map == 2) {   // Yoshi's Story: Randall (grStory_801E366C's puff timer)
            fprintf(o, ",\"randall\":{\"timer\":%d}", (int16_t)mem_r16(gp + GR_RANDALL_TIMER));
        }
    }
    if (niz) fputc(']', o);
    fputc('}', o);
}

// The match camera (TRACE.md §2.4; cm/camera.c game_camera and its CmSubject list). Read at the
// tick boundary, so it is what the camera's own proc (priority 18, after the fighters') left.
static void put_ext(FILE *o, uint32_t a)
{
    // CmSubjectExtents: h (left, right), v (up, down, forward)
    fprintf(o, "[%.9g,%.9g,%.9g,%.9g,%.9g]", mem_rf32(a), mem_rf32(a + 4), mem_rf32(a + 8), mem_rf32(a + 12),
            mem_rf32(a + 16));
}

static int subject_owner(uint32_t sub)
{
    for (int p = 0; p < SCRIPT_MAX_PORTS; p++) {
        if (s_ckind[p] < 0) continue;
        for (int k = 0; k < K_PL_MAX_SUB_FIGHTERS; k++) {
            uint32_t g = fighter_gobj(p, k), fp = g ? mem_r32(g + GOBJ_USER_DATA) : 0;
            if (fp && mem_r32(fp + FT_CAMERA_BOX) == sub) return p;
        }
    }
    return -1;
}

static void dump_camera(FILE *o, long tick)
{
    const uint32_t c = SYM_game_camera;
    fputs(",\"camera\":{\"eye\":", o); put_v3(o, c + CAM_POSITION);
    fputs(",\"interest\":", o); put_v3(o, c + CAM_INTEREST);
    fputs(",\"fov\":", o); put_f(o, c + CAM_FOV);
    fprintf(o, ",\"x\":{\"melee\":{\"mode\":%d", (int32_t)mem_r32(c + CAM_MODE));
    fputs(",\"target_eye\":", o); put_v3(o, c + CAM_TARGET_POSITION);
    fputs(",\"target_interest\":", o); put_v3(o, c + CAM_TARGET_INTEREST);
    fputs(",\"target_fov\":", o); put_f(o, c + CAM_TARGET_FOV);
    fputs(",\"translation\":", o); put_v2(o, c + CAM_TRANSLATION);
    // every subject, newest first (the order Camera_8002958C walks them), with its owner's port
    // and its flag byte (on_ledge 0x80, force_inactive 0x40, was_framed 0x20)
    fputs(",\"subjects\":[", o);
    int n = 0;
    for (uint32_t sub = mem_r32(SYM_cm_804D6468); sub && n < 64; sub = mem_r32(sub + CMSUB_PREV), n++) {
        fprintf(o, "%s{\"state\":%d,\"owner\":%d,\"flags\":%u,\"pos\":", n ? "," : "",
                (int32_t)mem_r32(sub + CMSUB_STATE), subject_owner(sub), mem_r8(sub + CMSUB_STATE + 4));
        put_v3(o, sub + CMSUB_POS);
        fputs(",\"ext\":", o); put_ext(o, sub + CMSUB_EXT);
        fputs(",\"target_ext\":", o); put_ext(o, sub + CMSUB_TARGET_EXT);
        fputc('}', o);
    }
    fputc(']', o);
    if (tick == 0) {
        // the stage's camera info (StageInfo.cam_info as Ground_801C0800 and the general points
        // left it), blast zone and camera floor (x724, Ground_801C4368)
        fputs(",\"stage\":{\"cam_info\":[", o);
        for (uint32_t i = 0; i < STINFO_CAM_INFO_SIZE / 4; i++)
            fprintf(o, "%s%.9g", i ? "," : "", mem_rf32(SYM_stage_info + STINFO_CAM_INFO + 4 * i));
        fputs("],\"blast\":[", o);
        for (uint32_t i = 0; i < 4; i++) fprintf(o, "%s%.9g", i ? "," : "", mem_rf32(SYM_stage_info + STINFO_BLAST + 4 * i));
        fputs("],\"floor\":", o);
        put_f(o, SYM_stage_info + STINFO_FLOOR);
        fputc('}', o);
    }
    fputs("}}}", o);
}

static void dump_tick(long tick)
{
    if (tick == 0 && s_args.verbose) log_attrs();
    FILE *o = s_out;
    fprintf(o, "{\"tick\":%ld,\"game\":\"melee\",\"rng\":[", tick);
    for (int i = 0; i < s_nrng; i++) {
        const rng_rec *r = &s_rng[i];
        fprintf(o, "%s{\"site\":\"0x%08x\"", i ? "," : "", r->site);
        uint32_t off;
        const char *fn = symbols_lookup(r->site, &off);
        if (fn) fprintf(o, ",\"caller\":\"%s+0x%x\"", fn, off);
        fprintf(o, ",\"fn\":\"%s\"", k_rng_fn[r->fn]);
        if (r->fn == RNG_RANDI) fprintf(o, ",\"max\":%d", r->max);
        if (r->fn == RNG_RANDF) fprintf(o, ",\"value\":%.9g}", r->fval);
        else fprintf(o, ",\"value\":%d}", (int32_t)r->ival);
    }
    const uint32_t vss = SYM_controller;   // VsSceneController.state
    fprintf(o, "],\"game_status\":%u,\"x\":{\"melee\":{\"match_frame\":%u,\"seed\":%u",
            mem_r8(vss + VSS_UNK_0), mem_r32(vss + VSS_FRAME_COUNT), mem_r32(mem_r32(SYM_HSD_RandSeedPtr)));
    if (s_rng_dropped) fprintf(o, ",\"rng_dropped\":%d", s_rng_dropped);
    // items on: the random spawner's countdown (itspawn.c it_804A0E30.x0, the frames to the next spawn as the tick left it), the
    // frequency and the item switch (StartMeleeRules.item_freq / x20) the match runs with
    if (!s_script.items_off)
        fprintf(o, ",\"item_timer\":%d,\"item_freq\":%d,\"item_mask\":\"0x%08x%08x\"", (int32_t)mem_r32(SYM_it_804A0E30),
                (int8_t)mem_r8(SYM_gmVsMelee_StartData + RULES_ITEM_FREQ), mem_r32(SYM_gmVsMelee_StartData + RULES_ITEM_MASK),
                mem_r32(SYM_gmVsMelee_StartData + RULES_ITEM_MASK + 4));
    if (s_events_dropped) fprintf(o, ",\"events_dropped\":%d", s_events_dropped);
    dump_stage(o);
    fputs("}}", o);
    if (s_nevents) {
        fputs(",\"events\":[", o);
        for (int i = 0; i < s_nevents; i++) {
            fprintf(o, "%s%s", i ? "," : "", s_events[i].json);
            // The attacker's hitlag is set by its own procCollResolve, which may run after the
            // victim's; read it at the end of the tick.
            if (s_events[i].attacker_fp)
                fprintf(o, ",\"hitlag_attacker\":%.9g", mem_rf32(s_events[i].attacker_fp + FT_HITLAG_FRAMES));
            fputc('}', o);
        }
        fputc(']', o);
    }
    dump_sfx(o);
    fputs(",\"fighters\":[", o);
    int first = 1;
    for (int p = 0; p < SCRIPT_MAX_PORTS; p++) {
        if (s_ckind[p] < 0) continue;
        for (int sub = 0; sub < K_PL_MAX_SUB_FIGHTERS; sub++) {
            uint32_t gobj = fighter_gobj(p, sub);
            if (!gobj) continue;
            // the inactive half of Zelda / Sheik (is_sleeping): not in the match
            uint32_t fp = mem_r32(gobj + GOBJ_USER_DATA);
            if (fp && (mem_r8(fp + FT_IS_SLEEPING_BYTE) & FT_IS_SLEEPING_MASK)) continue;
            dump_fighter(o, p, sub, gobj, first);
            first = 0;
        }
    }
    fputc(']', o);
    dump_items(o);
    dump_camera(o, tick);
    fputs("}\n", o);
    s_nrng = 0;
    s_rng_dropped = 0;
    s_nevents = s_events_dropped = 0;
}

static void finish(const char *why)
{
    if (s_done) return;
    s_done = 1;
    if (s_out) { fclose(s_out); s_out = NULL; }
    probe_log("melee: done (%s) after %ld ticks", why, s_tick);
    if (capture_pending()) return;   // on_present/on_field stop once the last frames are out
    g_host->request_stop();
}

// The tick lock (play mode with --lock-router; dlock.h, docs/PLAYTEST.md §10): this tick's pads from the router, written
// over the raw pad queue entry the game is about to take, exactly where trace mode writes its script's. The human ports
// only (a CPU port's pad is the game's own CPU's; the router's pads there are the emulator's idle controllers).
// A queue that is empty at this hook (the 60.000 Hz alarm hasn't pushed a sample yet) would make the game repeat the last
// pad for this tick; the entry is taken from it anyway (qcount 1), so every tick has its row.
static void lock_inject(long tick)
{
    PlPad pads[PL_PORTS];
    memset(pads, 0, sizeof pads);
    int r = dlock_tick(tick, pads);   // (may wait: the other side's arrival at tick 0, the router's pacing)
    if (r == DLOCK_OFF) return;
    const uint32_t lib = SYM_HSD_PadLibData;
    int forced = mem_r8(lib + PADLIB_QCOUNT) == 0;
    if (forced) mem_w8(lib + PADLIB_QCOUNT, 1);
    uint32_t entry = mem_r32(lib + PADLIB_QUEUE) + (uint32_t)mem_r8(lib + PADLIB_QREAD) * PADDATA_SIZE;
    for (int p = 0; p < SCRIPT_MAX_PORTS; p++) {
        uint32_t st = entry + (uint32_t)p * PADSTATUS_SIZE;
        if (s_ckind[p] < 0 || s_script.cpu_level[p]) {
            if (forced) {   // (not read from the queue, but the entry is consumed now)
                for (uint32_t k = 0; k < PADSTATUS_SIZE; k += 2) mem_w16(st + k, 0);
                mem_w8(st + PADSTATUS_ERR, s_ckind[p] < 0 ? 0xFF : 0);
            }
            continue;
        }
        GcStatus n = { 0 };
        const GcStatus *g = r == DLOCK_ROW && pads[p].connected ? &pads[p].st : &n;   // (neutral, but connected)
        mem_w16(st + PADSTATUS_BUTTON, pl_pad_hw_buttons(g));
        mem_w8(st + PADSTATUS_STICK_X, (uint8_t)g->sx);
        mem_w8(st + PADSTATUS_STICK_Y, (uint8_t)g->sy);
        mem_w8(st + PADSTATUS_SUBSTICK_X, (uint8_t)g->cx);
        mem_w8(st + PADSTATUS_SUBSTICK_Y, (uint8_t)g->cy);
        mem_w8(st + PADSTATUS_TRIGGER_L, g->buttons & PAD_L ? 255 : g->l);   // (a click is the end of the travel)
        mem_w8(st + PADSTATUS_TRIGGER_R, g->buttons & PAD_R ? 255 : g->r);
        mem_w8(st + PADSTATUS_ANALOG_A, g->buttons & PAD_A ? 255 : 0);       // (Dolphin's pad sets these with the digital A / B)
        mem_w8(st + PADSTATUS_ANALOG_B, g->buttons & PAD_B ? 255 : 0);
        mem_w8(st + PADSTATUS_ERR, 0);
    }
}

#define MENU_BACK_PROC 0x8022EAE0u     // mn_8022EAE0: its proc, HSD_JObjAnimAll every tick
#define GOBJ_GXLINK_PRIOS 0x20u        // HSD_GObj.gxlink_prios (u64): a camera's GX links
#define ADDR_MENU_CAMERA 0x804D6BACu   // mn_804D6BAC: the menu's camera (mn_8022BE34; links 0x7F: lights, fog, backdrop 2, panels)
#define ADDR_MENU_TEXT_CAMERA 0x804D6BB0u   // mn_804D6BB0: its text camera (mn_8022BEDC; link 7)

// --menu-bare: the backdrop's camera draws GX links 0-2 only (lights, fog, the backdrop), the text camera nothing
static void menu_bare(void)
{
    if (s_args.menu != 2) return;
    uint32_t cam = mem_r32(ADDR_MENU_CAMERA), text = mem_r32(ADDR_MENU_TEXT_CAMERA);
    if (cam) mem_w32(cam + GOBJ_GXLINK_PRIOS, 0), mem_w32(cam + GOBJ_GXLINK_PRIOS + 4, 0x7);
    if (text) mem_w32(text + GOBJ_GXLINK_PRIOS, 0), mem_w32(text + GOBJ_GXLINK_PRIOS + 4, 0);
}

static void on_tick(void)
{
    if (s_args.menu) {   // menu mode: only count the ticks (frame capture)
        if (!s_setup_done && !s_forced_mode) {   // until the menu: port 1 taps A, then Start (the memory card prompt, the movie, the title)
            static long boot_ticks;
            const uint32_t lib = SYM_HSD_PadLibData;
            if (mem_r8(lib + PADLIB_QCOUNT) == 0) return;
            uint32_t st = mem_r32(lib + PADLIB_QUEUE) + (uint32_t)mem_r8(lib + PADLIB_QREAD) * PADDATA_SIZE;
            static const uint16_t taps[4] = { K_PAD_A, 0, K_PAD_START, 0 };
            mem_w16(st + PADSTATUS_BUTTON, taps[(boot_ticks++ / 8) % 4]);
            mem_w8(st + PADSTATUS_ERR, 0);
            return;
        }
        if (!s_setup_done) return;
        menu_bare();
        if (++s_tick >= s_max_ticks) finish("tick limit");
        return;
    }
    if (!s_setup_done) return;
    int any = 0;
    for (int p = 0; p < SCRIPT_MAX_PORTS; p++)
        if (s_ckind[p] >= 0 && fighter_gobj(p, 0)) any = 1;
    if (!any) {
        s_nrng = 0;   // draws before the first tick (scene load) aren't attributed to a tick
        s_nevents = 0;
        s_nsfx = 0;
        return;
    }
    if (s_args.play) {   // count ticks (for --frames); the pads are the controllers' (or the router's tick lock's)
        probe_play_tick(++s_tick);
        if (s_args.padlog) {   // port 1 as the game read it: HSD_PadGameStatus[0] (button, sticks, triggers)
            // This hook is inside HSD_PadRenewMasterStatus, before this tick's pad is popped, and HSD_PadRenewGameStatus
            // copies the popped pad into HSD_PadGameStatus after it (lb_80019900): what is there now is the PREVIOUS tick's
            // pad, so it is logged as tick s_tick - 1 (it was logged as s_tick before 2026-10-14: one tick late).
            static uint32_t last[3] = { 0xFFFFFFFFu, 0, 0 };
            uint32_t b = mem_r32(SYM_HSD_PadGameStatus), st = mem_r32(SYM_HSD_PadGameStatus + 0x18), tr = mem_r32(SYM_HSD_PadGameStatus + 0x1C);
            if (b != last[0] || st != last[1] || tr != last[2])
                probe_log("padlog tick %ld: button %08x stick %d %d c-stick %d %d L %u R %u", s_tick - 1, b, (int8_t)(st >> 24),
                          (int8_t)(st >> 16), (int8_t)(st >> 8), (int8_t)st, tr >> 24, (tr >> 16) & 0xFFu);
            last[0] = b, last[1] = st, last[2] = tr;
        }
        lock_inject(s_tick);
        place_tick();
        cpu_tick();
        return;
    }
    if (s_tick >= 0) {
        dump_tick(s_tick);
        if (s_tick + 1 >= s_max_ticks) { finish("tick limit"); return; }
    }
    s_tick++;
    apply_percent(s_tick);
    script_advance(&s_script, &s_next_event, s_tick, s_held);
    inject_inputs();
}

static void rng_push(uint8_t fn, uint32_t site, int32_t max, uint32_t ival, float fval)
{
    if (!s_setup_done || s_done) return;
    if (s_nrng == MAX_RNG) { s_rng_dropped++; return; }
    s_rng[s_nrng++] = (rng_rec){ site, fn, max, ival, fval };
}

// --- hit events ---

static hit_event *event_new(void)
{
    if (!s_setup_done || s_done || s_tick < 0) return NULL;
    if (s_nevents == MAX_EVENTS) { s_events_dropped++; return NULL; }
    hit_event *e = &s_events[s_nevents++];
    e->json[0] = 0;
    e->attacker_fp = 0;
    return e;
}

static void ev_add(hit_event *e, const char *fmt, ...)
{
    size_t n = strlen(e->json);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(e->json + n, sizeof e->json - n, fmt, ap);
    va_end(ap);
}

// "attacker"/"victim" as ports; a sub-fighter (Nana) or a non-fighter goes under x.
static void ev_who(hit_event *e, const char *key, uint32_t fp)
{
    int sub = 0, p = port_of_fp(fp, &sub);
    if (p >= 0) ev_add(e, ",\"%s\":%d", key, p);
    if (sub) ev_add(e, ",\"%s_sub\":%d", key, sub);
}

static int hitbox_id(uint32_t fp, uint32_t h)
{
    uint32_t base = fp + FT_HITBOXES;
    return h >= base && h < base + 4 * HIT_SIZE ? (int)((h - base) / HIT_SIZE) : -1;
}

// ftColl_80076ED8(fp0, hit0, fp1, hurt): a hitbox touched a hurtbox.
static void on_hit(void)
{
    uint32_t fp0 = g_host->get_gpr(3), h = g_host->get_gpr(4), fp1 = g_host->get_gpr(5), hurt = g_host->get_gpr(6);
    hit_event *e = event_new();
    if (!e) return;
    float dist = mem_rf32(h + HIT_COLL_DIST);
    float phantom = mem_rf32(mem_r32(SYM_p_ftCommonData) + CD_PHANTOM_DIST);
    ev_add(e, "{\"type\":\"hit\"");
    ev_who(e, "attacker", fp0);
    ev_who(e, "victim", fp1);
    ev_add(e, ",\"hitbox\":%d,\"hurtbox\":%d,\"damage\":%.9g,\"x\":{\"melee\":{\"phantom\":%s,\"coll_distance\":%.9g,"
              "\"hurt_state\":\"%s\",\"unstaled\":%u}}",
           hitbox_id(fp0, h), (int)((hurt - (fp1 + FT_HURT)) / FHURT_SIZE), mem_rf32(h + HIT_DAMAGE),
           dist < phantom ? "true" : "false", dist, hurt_state_name(mem_r32(hurt + HURT_STATE)),
           mem_r32(h + HIT_UNSTALED));
}

// ftColl_8007699C(fp0, hit0, fp1, hit1): two hitboxes met.
static void on_clank(void)
{
    uint32_t fp0 = g_host->get_gpr(3), h0 = g_host->get_gpr(4), fp1 = g_host->get_gpr(5), h1 = g_host->get_gpr(6);
    hit_event *e = event_new();
    if (!e) return;
    ev_add(e, "{\"type\":\"clank\"");
    ev_who(e, "attacker", fp0);
    ev_who(e, "victim", fp1);
    ev_add(e, ",\"hitbox\":%d,\"victim_hitbox\":%d,\"damage\":%.9g,\"x\":{\"melee\":{\"victim_damage\":%.9g}}",
           hitbox_id(fp0, h0), hitbox_id(fp1, h1), mem_rf32(h0 + HIT_DAMAGE), mem_rf32(h1 + HIT_DAMAGE));
}

// ftColl_80076CBC(fp0, hit0, fp1): a hitbox touched fp1's shield.
static void on_shield(void)
{
    uint32_t fp0 = g_host->get_gpr(3), h = g_host->get_gpr(4), fp1 = g_host->get_gpr(5);
    hit_event *e = event_new();
    if (!e) return;
    ev_add(e, "{\"type\":\"shield\"");
    ev_who(e, "attacker", fp0);
    ev_who(e, "victim", fp1);
    ev_add(e, ",\"hitbox\":%d,\"damage\":%.9g,\"x\":{\"melee\":{\"shield_damage\":%d,\"shield_health\":%.9g}}",
           hitbox_id(fp0, h), mem_rf32(h + HIT_DAMAGE), (int32_t)mem_r32(h + HIT_SHIELD_DMG),
           mem_rf32(fp1 + FT_SHIELD_HEALTH));
}

// ftColl_80078A2C return: Fighter.victim_gobj is the nearest grabbable fighter a catch box touched.
static void on_grab_return(void)
{
    uint32_t fp = s_grab_fp, vg = fp ? mem_r32(fp + FT_VICTIM_GOBJ) : 0;
    s_grab_fp = 0;
    if (!vg) return;
    uint32_t vfp = mem_r32(vg + GOBJ_USER_DATA);
    int id = -1;
    for (int i = 0; i < 4 && id < 0; i++) {
        uint32_t h = fp + FT_HITBOXES + (uint32_t)i * HIT_SIZE;
        if (mem_r32(h + HIT_STATE) == K_HIT_DISABLED || mem_r32(h + HIT_ELEMENT) != K_ELEMENT_CATCH) continue;
        for (int v = 0; v < HIT_NVICTIMS; v++)
            if (mem_r32(h + HIT_VICTIMS + (uint32_t)v * HITVICTIM_SIZE) == vfp) { id = i; break; }
    }
    hit_event *e = event_new();
    if (!e) return;
    ev_add(e, "{\"type\":\"grab\"");
    ev_who(e, "attacker", fp);
    ev_who(e, "victim", vfp);
    ev_add(e, ",\"hitbox\":%d", id);
}

static void launch_fields(hit_event *e, uint32_t fp)
{
    if (s_launch.has_angle) ev_add(e, ",\"launch_angle\":%.9g", s_launch.angle_rad);
    ev_add(e, ",\"launch\":[%.9g,%.9g]", mem_rf32(fp + FT_KB_VEL), mem_rf32(fp + FT_KB_VEL + 4));
    if (bit(fp, FT_HITSTUN_FLAG_BYTE, FT_HITSTUN_FLAG_MASK)) ev_add(e, ",\"hitstun\":%.9g", mem_rf32(fp + FT_MV_DAMAGE_HITSTUN));
}

// Fighter_procCollResolve entry: snapshot what the tick's collisions left in Fighter.dmg.
static void on_resolve_entry(void)
{
    uint32_t fp = mem_r32(g_host->get_gpr(3) + GOBJ_USER_DATA);
    s_res.fp = fp;
    s_res.percent = mem_rf32(fp + FT_PERCENT);
    s_res.percent_temp = mem_rf32(fp + FT_DMG_PERCENT_TEMP);
    s_res.kb_raw = mem_rf32(fp + FT_DMG_KB_APPLIED);
    s_res.shield = mem_rf32(fp + FT_SHIELD_HEALTH);
    s_res.kb_angle = (int32_t)mem_r32(fp + FT_DMG_KB_ANGLE);
    s_res.applied = (int32_t)mem_r32(fp + FT_DMG_APPLIED);
    s_res.clank_dmg = (int32_t)mem_r32(fp + FT_DMG_CLANK_DMG);
    s_res.dealt = (int32_t)mem_r32(fp + FT_DMG_DEALT);
    s_res.element = mem_r32(fp + FT_DMG_ELEMENT);
    s_res.source = mem_r32(fp + FT_DMG_SOURCE);
    s_res.launched = 0;
    // An inert hitbox of ours touched a fighter this frame (ftColl_80078C70 sets unk_gobj, read by
    // hurtbox_detect_cb in this resolve): "detect", attacker us.
    uint32_t touched = mem_r32(fp + FT_UNK_GOBJ);
    int vsub = 0;
    if (touched && port_of_gobj(touched, &vsub) >= 0) {
        hit_event *e = event_new();
        if (e) {
            ev_add(e, "{\"type\":\"detect\"");
            ev_who(e, "attacker", fp);
            ev_who(e, "victim", mem_r32(touched + GOBJ_USER_DATA));
        }
    }
}

static void on_resolve_return(void)
{
    uint32_t fp = s_res.fp;
    s_res.fp = 0;
    if (!fp) return;
    if (s_res.kb_raw != 0 || s_res.percent_temp != 0) {
        hit_event *e = event_new();
        if (!e) return;
        int src_sub = 0, src = port_of_gobj(s_res.source, &src_sub);
        ev_add(e, "{\"type\":\"damage\"");
        if (s_res.kb_raw != 0 && src >= 0) ev_add(e, ",\"attacker\":%d", src);
        if (s_res.kb_raw != 0 && src < 0 && is_item_gobj(s_res.source)) {
            // an item's hit: the item and its owner (dmg.x1868_source is the item's GObj)
            uint32_t ip = mem_r32(s_res.source + GOBJ_USER_DATA);
            int owner = port_of_gobj(mem_r32(ip + IT_OWNER), NULL);
            ev_add(e, ",\"attacker_item\":%u", item_serial(ip));
            if (owner >= 0) ev_add(e, ",\"attacker\":%d", owner);
        }
        ev_who(e, "victim", fp);
        ev_add(e, ",\"damage\":%.9g", mem_rf32(fp + FT_PERCENT) - s_res.percent);
        if (s_res.kb_raw != 0) {
            // kb_applied as ftCo_8008DCE0 read it: after ftCo_Damage_CalcKnockback (crouch, charge, armor).
            if (s_res.launched) ev_add(e, ",\"knockback\":%.9g", s_launch.kb);
            ev_add(e, ",\"angle\":%d", s_res.kb_angle);
            if (s_res.launched) launch_fields(e, fp);
        }
        ev_add(e, ",\"hitlag\":%.9g,\"x\":{\"melee\":{\"knockback_raw\":%.9g,\"percent_temp\":%.9g,\"element\":%u,"
                  "\"hitlag_damage\":%d,\"launched\":%s,\"state\":%d%s}}",
               mem_rf32(fp + FT_HITLAG_FRAMES), s_res.kb_raw, s_res.percent_temp, s_res.element, s_res.applied,
               s_res.launched ? "true" : "false",
               (int32_t)mem_r32(fp + FT_MOTION_ID), src_sub ? ",\"attacker_sub\":1" : "");
        if (s_res.kb_raw != 0 && src >= 0) e->attacker_fp = mem_r32(s_res.source + GOBJ_USER_DATA);
    } else if (s_res.clank_dmg) {
        // dmg.int_value: this fighter's hitbox lost a clank (ftColl_8007699C:updateClankDamage)
        hit_event *e = event_new();
        if (!e) return;
        ev_add(e, "{\"type\":\"rebound\"");
        ev_who(e, "victim", fp);
        ev_add(e, ",\"hitlag\":%.9g,\"x\":{\"melee\":{\"clank_damage\":%d,\"state\":%d}}", mem_rf32(fp + FT_HITLAG_FRAMES),
               s_res.clank_dmg, (int32_t)mem_r32(fp + FT_MOTION_ID));
    }
}

// ftCo_8008DCE0: the damage-state entry that sets launch velocity and hitstun.
static void on_launch_entry(void)
{
    uint32_t fp = mem_r32(g_host->get_gpr(3) + GOBJ_USER_DATA);
    s_launch.fp = fp;
    s_launch.kb = mem_rf32(fp + FT_DMG_KB_APPLIED);
    s_launch.kb_angle = (int32_t)mem_r32(fp + FT_DMG_KB_ANGLE);
    s_launch.percent_temp = mem_rf32(fp + FT_DMG_PERCENT_TEMP);
    s_launch.source = mem_r32(fp + FT_DMG_SOURCE);
    s_launch.has_angle = 0;
    if (fp == s_res.fp) s_res.launched = 1;
}

static void on_launch_return(void)
{
    uint32_t fp = s_launch.fp;
    if (!fp || fp == s_res.fp) return;   // inside procCollResolve: its damage event reports it
    s_launch.fp = 0;
    // Outside collision resolution: a throw release (ftCo_Thrown) or another scripted launch.
    hit_event *e = event_new();
    if (!e) return;
    int src = port_of_gobj(s_launch.source, NULL);
    ev_add(e, "{\"type\":\"damage\",\"source\":\"throw\"");
    if (src >= 0) ev_add(e, ",\"attacker\":%d", src);
    ev_who(e, "victim", fp);
    ev_add(e, ",\"knockback\":%.9g,\"angle\":%d", s_launch.kb, s_launch.kb_angle);
    launch_fields(e, fp);
    ev_add(e, ",\"x\":{\"melee\":{\"knockback_raw\":%.9g,\"percent_temp\":%.9g,\"state\":%d}}", s_launch.kb,
           s_launch.percent_temp, (int32_t)mem_r32(fp + FT_MOTION_ID));
}

static void snap_input(uint32_t fp, float kb[2], float pos[2], float stick[2], float cstick[2])
{
    kb[0] = mem_rf32(fp + FT_KB_VEL); kb[1] = mem_rf32(fp + FT_KB_VEL + 4);
    pos[0] = mem_rf32(fp + FT_CUR_POS); pos[1] = mem_rf32(fp + FT_CUR_POS + 4);
    stick[0] = mem_rf32(fp + FT_LSTICK); stick[1] = mem_rf32(fp + FT_LSTICK + 4);
    cstick[0] = mem_rf32(fp + FT_CSTICK); cstick[1] = mem_rf32(fp + FT_CSTICK + 4);
}

// ftCo_Damage_OnExitHitlag: ASDI (pos nudge) and DI (ftCo_8008E5A4 rotates x8c_kb_vel).
static void on_exit_return(void)
{
    uint32_t fp = s_exit.fp;
    s_exit.fp = 0;
    if (!fp) return;
    hit_event *e = event_new();
    if (!e) return;
    ev_add(e, "{\"type\":\"di\"");
    ev_who(e, "victim", fp);
    ev_add(e, ",\"di\":[%.9g,%.9g],\"launch\":[%.9g,%.9g],\"asdi\":[%.9g,%.9g],\"x\":{\"melee\":{\"cstick\":[%.9g,%.9g],"
              "\"launch_before\":[%.9g,%.9g]}}",
           s_exit.stick[0], s_exit.stick[1], mem_rf32(fp + FT_KB_VEL), mem_rf32(fp + FT_KB_VEL + 4),
           mem_rf32(fp + FT_CUR_POS) - s_exit.pos[0], mem_rf32(fp + FT_CUR_POS + 4) - s_exit.pos[1],
           s_exit.cstick[0], s_exit.cstick[1], s_exit.kb[0], s_exit.kb[1]);
}

// ftCo_Damage_OnEveryHitlag: one SDI nudge when the stick qualifies.
static void on_every_return(void)
{
    uint32_t fp = s_every.fp;
    s_every.fp = 0;
    if (!fp) return;
    float dx = mem_rf32(fp + FT_CUR_POS) - s_every.pos[0], dy = mem_rf32(fp + FT_CUR_POS + 4) - s_every.pos[1];
    if (dx == 0 && dy == 0) return;
    hit_event *e = event_new();
    if (!e) return;
    ev_add(e, "{\"type\":\"sdi\"");
    ev_who(e, "victim", fp);
    ev_add(e, ",\"sdi\":[%.9g,%.9g],\"x\":{\"melee\":{\"stick\":[%.9g,%.9g]}}", dx, dy, s_every.stick[0], s_every.stick[1]);
}

// --- item contacts (TRACE.md §2.2): "attacker_item" is the item's id, "attacker" its owner's port ---

static int item_hitbox_id(uint32_t ip, uint32_t h)
{
    uint32_t base = ip + IT_HITBOXES;
    return h >= base && h < base + 4 * IT_HITBOX_SIZE ? (int)((h - base) / IT_HITBOX_SIZE) : -1;
}

static void ev_item(hit_event *e, const char *type, uint32_t ip, uint32_t h, uint32_t fp)
{
    ev_add(e, "{\"type\":\"%s\",\"attacker_item\":%u", type, item_serial(ip));
    int owner = port_of_gobj(mem_r32(ip + IT_OWNER), NULL);
    if (owner >= 0) ev_add(e, ",\"attacker\":%d", owner);
    ev_who(e, "victim", fp);
    ev_add(e, ",\"hitbox\":%d", item_hitbox_id(ip, h));
}

// ftColl_80077C60(item, hit, fp, hurt capsule): an item's hitbox touched a hurtbox
static void on_item_hit(void)
{
    uint32_t ip = g_host->get_gpr(3), h = g_host->get_gpr(4), fp = g_host->get_gpr(5), hurt = g_host->get_gpr(6);
    hit_event *e = event_new();
    if (!e) return;
    float dist = mem_rf32(h + HIT_COLL_DIST);
    float phantom = mem_rf32(mem_r32(SYM_p_ftCommonData) + CD_PHANTOM_DIST);
    ev_item(e, "hit", ip, h, fp);
    ev_add(e, ",\"hurtbox\":%d,\"damage\":%.9g,\"x\":{\"melee\":{\"phantom\":%s,\"coll_distance\":%.9g,\"unstaled\":%u}}",
           (int)((hurt - (fp + FT_HURT)) / FHURT_SIZE), mem_rf32(h + HIT_DAMAGE), dist < phantom ? "true" : "false", dist,
           mem_r32(h + HIT_UNSTALED));
}

// ftColl_80077688(item, hit, fp, pos, dist): an item's hitbox touched a shield
static void on_item_shield(void)
{
    uint32_t ip = g_host->get_gpr(3), h = g_host->get_gpr(4), fp = g_host->get_gpr(5);
    hit_event *e = event_new();
    if (!e) return;
    ev_item(e, "shield", ip, h, fp);
    ev_add(e, ",\"damage\":%.9g,\"x\":{\"melee\":{\"shield_damage\":%d,\"shield_health\":%.9g}}", mem_rf32(h + HIT_DAMAGE),
           (int32_t)mem_r32(h + HIT_SHIELD_DMG), mem_rf32(fp + FT_SHIELD_HEALTH));
}

// ftColl_80077464(item, hit, fp): an item's hitbox touched a reflector
static void on_item_reflect(void)
{
    uint32_t ip = g_host->get_gpr(3), h = g_host->get_gpr(4), fp = g_host->get_gpr(5);
    hit_event *e = event_new();
    if (!e) return;
    ev_item(e, "reflect", ip, h, fp);
    ev_add(e, ",\"damage\":%.9g", mem_rf32(h + HIT_DAMAGE));
}

// it_8026FAC4(item, hit, mode, fp, chk) with mode 6: ftColl_8007925C's absorb branch, a fighter's absorber
// took the item (its other modes are the item's own victim records)
static void on_item_absorb(void)
{
    if (g_host->get_gpr(5) != 6) return;
    uint32_t ip = g_host->get_gpr(3), h = g_host->get_gpr(4), fp = g_host->get_gpr(6);
    hit_event *e = event_new();
    if (!e) return;
    ev_item(e, "absorb", ip, h, fp);
    ev_add(e, ",\"damage\":%.9g", mem_rf32(h + HIT_DAMAGE));
}

// ftColl_80077970(item, item hit, fp, fighter hit): an item's hitbox met a fighter's hitbox
static void on_item_clank(void)
{
    uint32_t ip = g_host->get_gpr(3), h = g_host->get_gpr(4), fp = g_host->get_gpr(5), h1 = g_host->get_gpr(6);
    hit_event *e = event_new();
    if (!e) return;
    ev_item(e, "clank", ip, h, fp);
    ev_add(e, ",\"victim_hitbox\":%d,\"damage\":%.9g,\"x\":{\"melee\":{\"victim_damage\":%.9g}}", hitbox_id(fp, h1),
           mem_rf32(h + HIT_DAMAGE), mem_rf32(h1 + HIT_DAMAGE));
}

static int in_list(uint32_t pc, const uint32_t *l, int n)
{
    for (int i = 0; i < n; i++)
        if (l[i] == pc) return 1;
    return 0;
}

// Returns 1 if pc was a hit-pipeline hook.
static int on_hit_hook(uint32_t pc)
{
    if (pc == SYM_ftColl_80076ED8) on_hit();
    else if (pc == SYM_ftColl_8007699C) on_clank();
    else if (pc == SYM_ftColl_80076CBC) on_shield();
    else if (pc == SYM_ftColl_80078A2C) s_grab_fp = mem_r32(g_host->get_gpr(3) + GOBJ_USER_DATA);
    else if (in_list(pc, s_blr_grab, s_nblr_grab)) on_grab_return();
    else if (pc == SYM_Fighter_procCollResolve) on_resolve_entry();
    else if (in_list(pc, s_blr_resolve, s_nblr_resolve)) on_resolve_return();
    else if (pc == SYM_ftCo_8008DCE0) on_launch_entry();
    else if (pc == s_hook_calcangle) { s_launch.angle_rad = (float)g_host->get_fpr(1); s_launch.has_angle = 1; }
    else if (in_list(pc, s_blr_launch, s_nblr_launch)) on_launch_return();
    else if (pc == SYM_ftCo_Damage_OnExitHitlag) {
        s_exit.fp = mem_r32(g_host->get_gpr(3) + GOBJ_USER_DATA);
        snap_input(s_exit.fp, s_exit.kb, s_exit.pos, s_exit.stick, s_exit.cstick);
    } else if (in_list(pc, s_blr_exit, s_nblr_exit)) on_exit_return();
    else if (pc == SYM_ftCo_Damage_OnEveryHitlag) {
        s_every.fp = mem_r32(g_host->get_gpr(3) + GOBJ_USER_DATA);
        snap_input(s_every.fp, s_every.kb, s_every.pos, s_every.stick, s_every.cstick);
    } else if (in_list(pc, s_blr_every, s_nblr_every)) on_every_return();
    else if (pc == SYM_ftColl_80077C60) on_item_hit();
    else if (pc == SYM_ftColl_80077688) on_item_shield();
    else if (pc == SYM_ftColl_80077464) on_item_reflect();
    else if (pc == SYM_ftColl_80077970) on_item_clank();
    else if (pc == SYM_it_8026FAC4) on_item_absorb();
    else return 0;
    return 1;
}

// --- sound (TRACE.md §2.5) ---

#define MAX_SFX 256
#define SFX_VIA 4
#define SFX_STOP_IDS 8
enum { SFX_PLAY, SFX_STOP_TRACK, SFX_STOP_VOICE, SFX_STOP_ALL };
typedef struct {
    uint8_t kind;
    int32_t id, vol, pan, track, channel, vid, pitch;
    int has_pitch, port, sub;
    uint32_t via[SFX_VIA];
    int32_t ids[SFX_STOP_IDS];
    int nids;
} sfx_rec;
static sfx_rec s_sfx[MAX_SFX];
static int s_sfx_dropped;
static uint32_t s_blr_sfx[MAX_BLR];
static int s_nblr_sfx;
static int s_sfx_pending = -1;              // StartParam entered, its blr not reached yet

// Callers whose argument names a sound's owner: a Fighter* in r3, or (gobj = 1) a GObj in r3.
static struct { uint32_t fn, size; int gobj; uint32_t arg; } k_sfx_owner[] = {
    { SYM_ft_PlaySFX, SYM_ft_PlaySFX_SIZE, 0, 0 },
    { SYM_ft_800881D8, SYM_ft_800881D8_SIZE, 0, 0 },
    { SYM_ft_80088328, SYM_ft_80088328_SIZE, 0, 0 },
    { SYM_ft_80088478, SYM_ft_80088478_SIZE, 0, 0 },
    { SYM_ft_80088510, SYM_ft_80088510_SIZE, 0, 0 },
    { SYM_ft_800885A8, SYM_ft_800885A8_SIZE, 0, 0 },
    { SYM_ft_80088640, SYM_ft_80088640_SIZE, 0, 0 },
    { SYM_ftCo_800886D8, SYM_ftCo_800886D8_SIZE, 0, 0 },
    { SYM_ft_800889F4, SYM_ft_800889F4_SIZE, 0, 0 },
    { SYM_ftColl_80078384, SYM_ftColl_80078384_SIZE, 0, 0 },
    { SYM_ftColl_800784B4, SYM_ftColl_800784B4_SIZE, 0, 0 },
    { SYM_lbAudioAx_800263E8, SYM_lbAudioAx_800263E8_SIZE, 1, 0 },
};
#define SFX_NOWNERS ((int)(sizeof k_sfx_owner / sizeof *k_sfx_owner))

static sfx_rec *sfx_new(uint8_t kind)
{
    if (!s_setup_done || s_done || s_tick < 0) return NULL;
    if (s_nsfx == MAX_SFX) { s_sfx_dropped++; return NULL; }
    sfx_rec *r = &s_sfx[s_nsfx++];
    memset(r, 0, sizeof *r);
    r->kind = kind;
    r->port = -1;
    r->vid = -1;
    r->track = -1;
    return r;
}

// Return addresses at a function's entry: LR, then the saved LRs up the stack's back chain.
static int caller_chain(uint32_t *ra, int max)
{
    int n = 0;
    uint32_t sp = g_host->get_gpr(1);
    if (max > 0) ra[n++] = g_host->get_lr();
    for (int i = 0; n < max && i < 16; i++) {
        uint32_t up = mem_r32(sp);
        if (!up || up <= sp || up - sp > 0x10000) break;
        ra[n++] = mem_r32(up + 4);
        sp = up;
    }
    return n;
}

static void on_sfx_start(void)
{
    sfx_rec *r = sfx_new(SFX_PLAY);
    s_sfx_pending = r ? (int)(r - s_sfx) : -1;
    if (!r) return;
    r->id = (int32_t)g_host->get_gpr(3);
    r->vol = (int32_t)(g_host->get_gpr(4) & 0xFF);
    r->pan = (int32_t)(g_host->get_gpr(5) & 0xFF);
    r->track = (int32_t)g_host->get_gpr(6);
    r->channel = (int32_t)g_host->get_gpr(7);
    uint32_t ra[12];
    int n = caller_chain(ra, 12), nv = 0;
    for (int i = 0; i < n && nv < SFX_VIA; i++) {   // "via" skips lbaudio_ax's own plumbing
        uint32_t off;
        const char *fn = symbols_lookup(ra[i] - 4, &off);
        if (fn && (!strncmp(fn, "fn_80023", 8) || !strncmp(fn, "lbAudioAx_8002", 14))) continue;
        r->via[nv++] = ra[i] - 4;
    }
    for (int i = 0; i < n && r->port < 0; i++)
        for (int k = 0; k < SFX_NOWNERS; k++)
            if (ra[i] - 4 - k_sfx_owner[k].fn < k_sfx_owner[k].size && k_sfx_owner[k].arg) {
                r->port = k_sfx_owner[k].gobj ? port_of_gobj(k_sfx_owner[k].arg, &r->sub)
                                              : port_of_fp(k_sfx_owner[k].arg, &r->sub);
                break;
            }
}

// Ids of the active driver voices that match (track >= 0: on that track; vid >= 0: that voice).
static int active_ids(int track, int32_t vid, int32_t *ids, int max)
{
    int n = 0;
    uint32_t v = mem_r32(SYM_AXDriver_804D7794);
    for (int guard = 0; v && guard < 0x60; guard++, v = mem_r32(v + SM_NEXT)) {
        if (!(mem_r32(v + SM_FLAGS) & ((uint32_t)SM_STATE_MASK_HI << 16))) continue;
        if (track >= 0 && mem_r8(v + SM_TRACK) != (uint32_t)track) continue;
        if (vid >= 0 && (int32_t)mem_r32(v + SM_VID) != vid) continue;
        if (n < max) ids[n] = mem_r16(v + SM_SOUND_ID);
        n++;
    }
    return n;
}

static void sfx_stop(uint8_t kind, int track, int32_t vid)
{
    if (!s_setup_done || s_done || s_tick < 0) return;
    int32_t ids[SFX_STOP_IDS];
    int n = active_ids(track, vid, ids, SFX_STOP_IDS);
    if (!n) return;
    sfx_rec *r = sfx_new(kind);
    if (!r) return;
    r->track = track;
    r->vid = vid;
    r->nids = n < SFX_STOP_IDS ? n : SFX_STOP_IDS;
    memcpy(r->ids, ids, sizeof(int32_t) * (size_t)r->nids);
}

// Returns 1 if pc was a sound hook.
static int on_sfx_hook(uint32_t pc)
{
    for (int k = 0; k < SFX_NOWNERS; k++)
        if (pc == k_sfx_owner[k].fn) {
            k_sfx_owner[k].arg = g_host->get_gpr(3);
            return 1;
        }
    if (pc == SYM_HSD_AudioSFXStartParam) on_sfx_start();
    else if (in_list(pc, s_blr_sfx, s_nblr_sfx)) {
        if (s_sfx_pending >= 0 && s_sfx_pending < s_nsfx) s_sfx[s_sfx_pending].vid = (int32_t)g_host->get_gpr(3);
        s_sfx_pending = -1;
    } else if (pc == SYM_lbAudioAx_80024B94) {
        int32_t vid = (int32_t)g_host->get_gpr(3);
        for (int i = s_nsfx - 1; i >= 0 && vid != -1; i--)
            if (s_sfx[i].kind == SFX_PLAY && s_sfx[i].vid == vid) {
                s_sfx[i].pitch = (int32_t)g_host->get_gpr(4);
                s_sfx[i].has_pitch = 1;
                break;
            }
    } else if (pc == SYM_HSD_AudioSFXKeyOffTrack) sfx_stop(SFX_STOP_TRACK, (int)g_host->get_gpr(3), -1);
    else if (pc == SYM_HSD_AudioSFXKeyOff) sfx_stop(SFX_STOP_VOICE, -1, (int32_t)g_host->get_gpr(3));
    else if (pc == SYM_HSD_AudioSFXKeyOffAll) sfx_stop(SFX_STOP_ALL, -1, -1);
    else return 0;
    return 1;
}

static void dump_sfx(FILE *o)
{
    static const char *const kind[] = { "play", "stop_track", "stop_voice", "stop_all" };
    if (s_nsfx) {
        fputs(",\"sfx\":[", o);
        for (int i = 0; i < s_nsfx; i++) {
            const sfx_rec *r = &s_sfx[i];
            fprintf(o, "%s{\"type\":\"%s\"", i ? "," : "", kind[r->kind]);
            if (r->kind == SFX_PLAY) {
                fprintf(o, ",\"id\":%d,\"vol\":%d,\"pan\":%d,\"track\":%d,\"channel\":%d,\"voice\":%d", r->id, r->vol,
                        r->pan, r->track, r->channel, r->vid);
                if (r->has_pitch) fprintf(o, ",\"pitch\":%d", r->pitch);
                if (r->port >= 0) fprintf(o, ",\"port\":%d,\"sub\":%d", r->port, r->sub);
                fputs(",\"via\":[", o);
                for (int k = 0; k < SFX_VIA && r->via[k]; k++) {
                    uint32_t off;
                    const char *fn = symbols_lookup(r->via[k], &off);
                    if (fn) fprintf(o, "%s\"%s+0x%x\"", k ? "," : "", fn, off);
                    else fprintf(o, "%s\"0x%08x\"", k ? "," : "", r->via[k]);
                }
                fputc(']', o);
            } else {
                if (r->track >= 0) fprintf(o, ",\"track\":%d", r->track);
                if (r->vid >= 0) fprintf(o, ",\"voice\":%d", r->vid);
                fputs(",\"ids\":[", o);
                for (int k = 0; k < r->nids; k++) fprintf(o, "%s%d", k ? "," : "", r->ids[k]);
                fputc(']', o);
            }
            fputc('}', o);
        }
        fputc(']', o);
    }
    if (s_sfx_dropped) fprintf(o, ",\"sfx_dropped\":%d", s_sfx_dropped);
    s_nsfx = s_sfx_dropped = 0;
    s_sfx_pending = -1;
}

// --- percent directive ---

// --- frame capture (see the header comment) ---

#define MAX_COPIES 8
static tickset s_frames;
static uint8_t s_frames_saved[TICKSET_MAX / 8];
static int s_capture;
static FILE *s_frames_log;
static struct { uint32_t addr; long tick; } s_copies[MAX_COPIES];   // XFB copies not yet presented, oldest first
static int s_ncopies;
static long s_last_copy_tick = -1, s_presents, s_stop_wait;

static int capture_pending(void)
{
    if (!s_capture) return 0;
    for (int i = 0; i < s_ncopies; i++)
        if (tickset_has(&s_frames, s_copies[i].tick)) return 1;
    return 0;
}

static void on_copy_disp(void)
{
    if (!s_capture || !s_setup_done || s_tick < 0) return;
    uint32_t addr = g_host->get_gpr(3) & 0x1FFFFFFFu;
    for (long t = s_last_copy_tick + 1; s_last_copy_tick >= 0 && t < s_tick; t++)
        fprintf(s_frames_log, "tick %ld: not rendered (lag: several logic ticks before one draw)\n", t);
    if (s_tick == s_last_copy_tick) fprintf(s_frames_log, "tick %ld: rendered again\n", s_tick);
    s_last_copy_tick = s_tick;
    if (s_ncopies == MAX_COPIES) {
        fprintf(s_frames_log, "tick %ld: copy to 0x%08x never presented\n", s_copies[0].tick, s_copies[0].addr);
        memmove(&s_copies[0], &s_copies[1], (MAX_COPIES - 1) * sizeof s_copies[0]);
        s_ncopies--;
    }
    s_copies[s_ncopies].addr = addr;
    s_copies[s_ncopies].tick = s_tick;
    s_ncopies++;
}

static void on_present(uint32_t xfb)
{
    if (!s_capture) return;
    xfb &= 0x1FFFFFFFu;
    long n = s_presents++;
    int k = 0;
    while (k < s_ncopies && s_copies[k].addr != xfb) k++;
    if (k == s_ncopies) {   // after the trace ended, copies aren't tracked any more
        if (!s_done) fprintf(s_frames_log, "present %ld: xfb 0x%08x (no matching copy)\n", n, xfb);
        return;
    }
    for (int i = 0; i < k; i++)
        fprintf(s_frames_log, "tick %ld: copy to 0x%08x never presented\n", s_copies[i].tick, s_copies[i].addr);
    long t = s_copies[k].tick;
    memmove(&s_copies[0], &s_copies[k + 1], (size_t)(s_ncopies - k - 1) * sizeof s_copies[0]);
    s_ncopies -= k + 1;
    fprintf(s_frames_log, "present %ld: xfb 0x%08x tick %ld", n, xfb, t);
    if (tickset_has(&s_frames, t) && !(s_frames_saved[t >> 3] >> (t & 7) & 1)) {
        char path[1024];
        snprintf(path, sizeof path, "%s/tick_%ld.png", s_args.frames_out, t);
        if (g_host->save_frame(path) == 0) {
            s_frames_saved[t >> 3] |= (uint8_t)(1u << (t & 7));
            fprintf(s_frames_log, " -> tick_%ld.png", t);
        } else {
            fprintf(s_frames_log, " -> FAILED to write %s", path);
            probe_log("melee: cannot save frame %s", path);
        }
    }
    fputc('\n', s_frames_log);
    if (s_done && !capture_pending()) g_host->request_stop();
}

static void capture_summary(void)
{
    if (!s_capture || !s_frames_log) return;
    long missing = 0, saved = 0;
    for (long t = s_frames.lo; t <= s_frames.hi; t++) {
        if (!tickset_has(&s_frames, t)) continue;
        if (s_frames_saved[t >> 3] >> (t & 7) & 1) { saved++; continue; }
        missing++;
        fprintf(s_frames_log, "tick %ld: requested, no frame saved%s\n", t,
                t >= s_max_ticks ? " (past the traced ticks; raise --ticks)" : "");
    }
    fprintf(s_frames_log, "summary: %ld frames saved, %ld requested ticks missing\n", saved, missing);
    fclose(s_frames_log);
    s_frames_log = NULL;
    probe_log("melee: %ld frames saved to %s, %ld requested ticks missing", saved, s_args.frames_out, missing);
}

static void apply_percent(long tick)
{
    const script_percent *pc;
    while ((pc = script_percent_due(&s_script, &s_next_percent, tick))) {
        if (s_ckind[pc->port] < 0) continue;
        uint32_t pl = SYM_player_slots + (uint32_t)pc->port * PLAYER_SIZE;
        for (int sub = 0; sub < K_PL_MAX_SUB_FIGHTERS; sub++) {
            uint32_t g = fighter_gobj(pc->port, sub);
            if (!g) continue;
            union { float f; uint32_t u; } v = { pc->value };
            mem_w32(mem_r32(g + GOBJ_USER_DATA) + FT_PERCENT, v.u);
            // HUD copy, as Fighter_TakeDamage_8006CC7C -> Player_SetHPByIndex writes it
            uint8_t idx = mem_r8(pl + PLAYER_TRANSFORMED + (uint32_t)sub);
            mem_w16(pl + PLAYER_STAMINAS + 2u * idx, (uint16_t)(int16_t)pc->value);
        }
        probe_log("melee: tick %ld: port %d percent := %g", tick, pc->port, (double)pc->value);
    }
}

static void on_hook(uint32_t pc)
{
    if (s_done) return;
    if (pc == s_hook_pad) {
        on_tick();
    } else if (pc == SYM_GXCopyDisp) {
        on_copy_disp();
    } else if (on_hit_hook(pc)) {
    } else if (on_sfx_hook(pc)) {
    } else if (pc == SYM_Item_8026AD20 || pc == SYM_Item_8026AC74) {
        // research (melee_helditem.c): a held item's throw or drop, its place, velocity and speed scale
        uint32_t pos = g_host->get_gpr(4), vel = g_host->get_gpr(5);
        probe_log("melee: tick %ld: item %s pos %.9g %.9g %.9g vel %.9g %.9g %.9g mul %.9g", s_tick,
                  pc == SYM_Item_8026AD20 ? "throw" : "drop", (double)mem_rf32(pos), (double)mem_rf32(pos + 4),
                  (double)mem_rf32(pos + 8), (double)mem_rf32(vel), (double)mem_rf32(vel + 4), (double)mem_rf32(vel + 8),
                  g_host->get_fpr(1));
    } else if (pc == SYM_efSync_Spawn || pc == SYM_efAsync_Spawn) {
        // research (effects): every effect request, to the probe log as "fx sync|async id gobj a b c" where a..c are the first
        // three argument registers after the id (a position pointer reads as floats: p=ptr x y z when it points at RAM)
        bool sync = pc == SYM_efSync_Spawn;
        uint32_t id = sync ? g_host->get_gpr(3) : g_host->get_gpr(6);
        uint32_t gobj = sync ? g_host->get_gpr(4) : g_host->get_gpr(3);
        uint32_t a = sync ? g_host->get_gpr(5) : g_host->get_gpr(7);
        if (a >= 0x80000000u && a < 0x81800000u)
            probe_log("melee: tick %ld: fx %s %u gobj %08x p=%08x %.9g %.9g %.9g", s_tick, sync ? "sync" : "async", id, gobj, a,
                      (double)mem_rf32(a), (double)mem_rf32(a + 4), (double)mem_rf32(a + 8));
        else
            probe_log("melee: tick %ld: fx %s %u gobj %08x a=%08x", s_tick, sync ? "sync" : "async", id, gobj, a);
    } else if (pc == SYM_Fighter_ChangeMotionState) {
        uint32_t fp = mem_r32(g_host->get_gpr(3) + GOBJ_USER_DATA);
        int slot = -1;
        for (int i = 0; i < MAX_FT; i++) {
            if (s_ft_state[i].fp == fp) { slot = i; break; }
            if (slot < 0 && s_ft_state[i].fp == 0) slot = i;
        }
        if (slot >= 0) { s_ft_state[slot].fp = fp; s_ft_state[slot].enter_tick = s_tick; }
    } else if (pc == s_rand_blr) {
        uint32_t lr = g_host->get_lr();
        if (lr - SYM_HSD_Randi >= SYM_HSD_Randi_SIZE)   // HSD_Randi logs its own draw
            rng_push(RNG_RAND, lr - 4, 0, g_host->get_gpr(3), 0);
    } else if (pc == SYM_HSD_Randi) {
        s_randi_max = (int32_t)g_host->get_gpr(3);
    } else if (pc == s_randi_blr) {
        rng_push(RNG_RANDI, g_host->get_lr() - 4, s_randi_max, g_host->get_gpr(3), 0);
    } else if (s_args.menu && (pc == SYM_runGameMode || pc == MENU_BACK_PROC)) {
        if (pc == SYM_runGameMode) {
            probe_log("melee: runGameMode(%u)", g_host->get_gpr(3));
            if (g_host->get_gpr(3) == 1u) s_forced_mode = 1;   // GM_MENU: no more taps
        } else if (pc == MENU_BACK_PROC && !s_setup_done) {   // its first run: tick 0
            s_setup_done = 1;
            s_tick = 0;
            menu_bare();
            probe_log("melee: the main menu's backdrop runs");
        }
        if (pc == MENU_BACK_PROC && s_frames_log && s_tick >= 0) {
            // the first joint down the first-child chain that has an animation (the root has none of its own)
            uint32_t jobj = mem_r32(g_host->get_gpr(3) + GOBJ_HSD_OBJ), aobj = 0;
            for (int depth = 0; jobj && !aobj && depth < 8; depth++, jobj = mem_r32(jobj + JOBJ_CHILD)) aobj = mem_r32(jobj + JOBJ_AOBJ);
            if (aobj) fprintf(s_frames_log, "tick %ld: backdrop frame %.3f (before this tick's HSD_JObjAnimAll)\n", s_tick,
                              (double)mem_rf32(aobj + AOBJ_CURR_FRAME));
        }
    } else if (pc == SYM_runGameMode) {
        if (!s_forced_mode) {
            probe_log("melee: runGameMode(%u) -> GM_DEBUG_VS", g_host->get_gpr(3));
            g_host->set_gpr(3, K_GM_DEBUG_VS);
            s_forced_mode = 1;
        } else if (s_setup_done && !s_args.play) {
            finish("match mode ended");
        }
    } else if (pc == SYM_lbAudioAx_fn_80024654) {   // --no-music: the music volume, as the sound test's lbAudioAx_80024614 sets it
        mem_w32(ADDR_lbAudioAx_music_volume, 0);
    } else if (pc == SYM_gm_801A4BD4) {
        if (s_forced_mode && !s_setup_done) {
            setup_match();
            s_setup_done = 1;
            probe_log("melee: match set up (stage %s)", s_script.stage);
        }
    } else {
        for (int i = 0; i < s_nrandf_blr; i++)
            if (pc == s_randf_blr[i]) rng_push(RNG_RANDF, g_host->get_lr() - 4, 0, 0, (float)g_host->get_fpr(1));
    }
}

static void shutdown(void)
{
    prcpu_close(&s_cpu);
    dlock_close();
    if (s_out) { fflush(s_out); fclose(s_out); s_out = NULL; }
    capture_summary();
}

// Addresses inside a function whose instruction matches.
static int find_insns(uint32_t fn, uint32_t size, uint32_t insn, uint32_t *out, int max)
{
    int n = 0;
    for (uint32_t a = fn; a < fn + size && n < max; a += 4)
        if (mem_r32(a) == insn) out[n++] = a;
    return n;
}

static uint32_t find_call(uint32_t fn, uint32_t size, uint32_t target)
{
    for (uint32_t a = fn; a < fn + size; a += 4) {
        uint32_t op = mem_r32(a);
        if ((op & 0xFC000003u) == 0x48000001u) {   // bl
            int32_t off = (int32_t)(op & 0x03FFFFFCu);
            if (off & 0x02000000) off -= 0x04000000;
            if (a + (uint32_t)off == target) return a;
        }
    }
    return 0;
}

// Watchdog: once the match is set up, a tick should come every field or two. If none comes for
// 10 seconds of fields, the game is stuck; stop instead of spinning forever.
static void on_field(void)
{
    static long last_tick = -2, idle;
    if (s_done && capture_pending() && ++s_stop_wait == 30) {
        probe_log("melee: last frames not presented after 30 fields; stopping");
        g_host->request_stop();
    }
    if (s_cpu.fd >= 0) prcpu_poll(&s_cpu, prcpu_now_ns());   // (every field: the router's CPU commands, menus too)
    if (!s_setup_done || s_done || s_args.play) return;   // play: menus and pauses are the player's
    if (s_tick != last_tick) { last_tick = s_tick; idle = 0; return; }
    if (++idle == 600) finish("no game tick for 600 fields");
}

static dprobe_module s_module = { DPROBE_ABI_VERSION, "melee", s_hooks, on_hook, on_field, shutdown, on_present };

const dprobe_module *melee_probe_open(const char *args)
{
    if (parse_args(args, &s_args) || parse_script(s_args.inputs, &s_script)) return NULL;
    int nk = (int)(sizeof kMeleeCharacterKindNames / sizeof *kMeleeCharacterKindNames);
    int any = 0;
    for (int p = 0; p < SCRIPT_MAX_PORTS; p++) {
        const char *name = s_script.fighters[p];
        if (!*name) continue;
        // Community names for the two characters whose internal names differ most.
        if (!strcmp(name, "marth")) name = "mars";
        if (!strcmp(name, "roy")) name = "emblem";
        if (!strcmp(name, "sheik")) name = "seak";
        s_ckind[p] = find_name(kMeleeCharacterKindNames, nk, name);
        if (s_ckind[p] < 0) { probe_log("melee: unknown fighter %s", name); return NULL; }
        any = 1;
    }
    if (!any && !s_args.menu) { probe_log("melee: script needs a 'fighters' line"); return NULL; }
    s_stkind = find_name(kMeleeStageKindNames, (int)(sizeof kMeleeStageKindNames / sizeof *kMeleeStageKindNames),
                         s_script.stage[0] ? s_script.stage : "last");
    if (s_stkind < 0) { probe_log("melee: unknown stage %s", s_script.stage); return NULL; }
    s_max_ticks = s_args.max_ticks ? s_args.max_ticks
                                   : (s_script.nevents ? s_script.events[s_script.nevents - 1].tick : 0) + 60;

    // Code-derived hook points (the DOL is loaded when we're opened).
    s_hook_pad = find_call(SYM_HSD_PadRenewMasterStatus, SYM_HSD_PadRenewMasterStatus_SIZE, SYM_OSDisableInterrupts);
    uint32_t blr[4];
    if (!s_hook_pad || find_insns(SYM_HSD_Rand, SYM_HSD_Rand_SIZE, PPC_BLR, blr, 4) != 1) goto bad_code;
    s_hook_pad += 4;
    s_rand_blr = blr[0];
    if (find_insns(SYM_HSD_Randi, SYM_HSD_Randi_SIZE, PPC_BLR, blr, 4) != 1) goto bad_code;
    s_randi_blr = blr[0];
    s_nrandf_blr = find_insns(SYM_HSD_Randf, SYM_HSD_Randf_SIZE, PPC_BLR, s_randf_blr, 4);
    if (s_nrandf_blr < 1) goto bad_code;

    int n = 0;
    s_hooks[n++] = SYM_runGameMode;
    s_hooks[n++] = SYM_gm_801A4BD4;
    s_hooks[n++] = s_hook_pad;
    s_hooks[n++] = SYM_Fighter_ChangeMotionState;
    s_hooks[n++] = SYM_Item_8026AD20;
    s_hooks[n++] = SYM_efSync_Spawn;
    s_hooks[n++] = SYM_efAsync_Spawn;
    s_hooks[n++] = SYM_Item_8026AC74;
    s_hooks[n++] = s_rand_blr;
    s_hooks[n++] = SYM_HSD_Randi;
    s_hooks[n++] = s_randi_blr;
    for (int i = 0; i < s_nrandf_blr; i++) s_hooks[n++] = s_randf_blr[i];

    // Hit pipeline (see the header comment): entries, every blr of the functions we need a
    // "return" for, and the instruction after ftCo_8008DCE0's call to ftCo_Damage_CalcAngle.
    s_hook_calcangle = find_call(SYM_ftCo_8008DCE0, SYM_ftCo_8008DCE0_SIZE, SYM_ftCo_Damage_CalcAngle);
    if (!s_hook_calcangle) goto bad_code;
    s_hook_calcangle += 4;
    s_nblr_grab = find_insns(SYM_ftColl_80078A2C, SYM_ftColl_80078A2C_SIZE, PPC_BLR, s_blr_grab, MAX_BLR);
    s_nblr_resolve = find_insns(SYM_Fighter_procCollResolve, SYM_Fighter_procCollResolve_SIZE, PPC_BLR, s_blr_resolve, MAX_BLR);
    s_nblr_launch = find_insns(SYM_ftCo_8008DCE0, SYM_ftCo_8008DCE0_SIZE, PPC_BLR, s_blr_launch, MAX_BLR);
    s_nblr_exit = find_insns(SYM_ftCo_Damage_OnExitHitlag, SYM_ftCo_Damage_OnExitHitlag_SIZE, PPC_BLR, s_blr_exit, MAX_BLR);
    s_nblr_every = find_insns(SYM_ftCo_Damage_OnEveryHitlag, SYM_ftCo_Damage_OnEveryHitlag_SIZE, PPC_BLR, s_blr_every, MAX_BLR);
    if (!s_nblr_grab || !s_nblr_resolve || !s_nblr_launch || !s_nblr_exit || !s_nblr_every) goto bad_code;
    static const uint32_t entries[] = { SYM_ftColl_80076ED8, SYM_ftColl_8007699C, SYM_ftColl_80076CBC,
                                        SYM_ftColl_80078A2C, SYM_Fighter_procCollResolve, SYM_ftCo_8008DCE0,
                                        SYM_ftCo_Damage_OnExitHitlag, SYM_ftCo_Damage_OnEveryHitlag,
                                        SYM_ftColl_80077C60, SYM_ftColl_80077688, SYM_ftColl_80077464,
                                        SYM_ftColl_80077970, SYM_it_8026FAC4 };
    for (size_t i = 0; i < sizeof entries / sizeof *entries; i++) s_hooks[n++] = entries[i];
    s_hooks[n++] = s_hook_calcangle;
    const uint32_t *lists[] = { s_blr_grab, s_blr_resolve, s_blr_launch, s_blr_exit, s_blr_every };
    const int counts[] = { s_nblr_grab, s_nblr_resolve, s_nblr_launch, s_nblr_exit, s_nblr_every };
    for (int l = 0; l < 5; l++)
        for (int i = 0; i < counts[l]; i++) s_hooks[n++] = lists[l][i];
    // Sound: the driver's entry points, every blr of StartParam, and the owner-naming callers.
    s_nblr_sfx = find_insns(SYM_HSD_AudioSFXStartParam, SYM_HSD_AudioSFXStartParam_SIZE, PPC_BLR, s_blr_sfx, MAX_BLR);
    if (!s_nblr_sfx) goto bad_code;
    for (int i = 0; i < s_nblr_sfx; i++) s_hooks[n++] = s_blr_sfx[i];
    s_hooks[n++] = SYM_HSD_AudioSFXStartParam;
    s_hooks[n++] = SYM_HSD_AudioSFXKeyOff;
    s_hooks[n++] = SYM_HSD_AudioSFXKeyOffTrack;
    s_hooks[n++] = SYM_HSD_AudioSFXKeyOffAll;
    s_hooks[n++] = SYM_lbAudioAx_80024B94;
    for (int i = 0; i < SFX_NOWNERS; i++) s_hooks[n++] = k_sfx_owner[i].fn;
    s_hooks[n++] = SYM_GXCopyDisp;   // frame capture; installed either way (see the header comment)
    s_hooks[n] = 0;
    if (s_args.play) {   // the match setup, the tick count and frame capture only
        n = 0;
        s_hooks[n++] = SYM_runGameMode;
        s_hooks[n++] = SYM_gm_801A4BD4;
        s_hooks[n++] = s_hook_pad;
        s_hooks[n++] = SYM_GXCopyDisp;
        if (s_args.no_music) s_hooks[n++] = SYM_lbAudioAx_fn_80024654;
        s_hooks[n] = 0;
    }

    if (s_args.menu) {   // the menu, the tick count and frame capture only
        n = 0;
        s_hooks[n++] = SYM_runGameMode;
        s_hooks[n++] = s_hook_pad;
        s_hooks[n++] = SYM_GXCopyDisp;
        s_hooks[n++] = MENU_BACK_PROC;
        s_hooks[n] = 0;
    }

    if (s_args.frames) {
        if (tickset_parse(s_args.frames, &s_frames)) { probe_log("melee: bad --frames %s", s_args.frames); return NULL; }
        char path[1024];
        snprintf(path, sizeof path, "%s/frames.log", s_args.frames_out);
        s_frames_log = fopen(path, "w");
        if (!s_frames_log) { probe_log("melee: cannot open %s", path); return NULL; }
        s_capture = 1;
    }

    const char *sym = s_args.symbols;
    char def[1024];
    if (!sym) {
        snprintf(def, sizeof def, "%s/decomps/melee/config/GALE01/symbols.txt", getenv("HOME"));
        sym = def;
    }
    if (s_args.play) {
        for (int p = 0; p < SCRIPT_MAX_PORTS; p++)
            if (s_ckind[p] >= 0 && s_script.cpu_level[p]) s_cpu_lanes |= (uint8_t)(1u << p);
        // the CPUs as the match starts them (setup_match): idle (kind 0) with --cpu-idle, else fighting
        s_cpu_applied = s_args.cpu_idle ? 0 : s_cpu_lanes;
        if (s_args.marks) marks_parse(s_args.marks);
        if (s_args.cpu_router) {   // (also with no CPU of the probe's: the place command needs the subscription)
            if (prcpu_open(&s_cpu, (u16)s_args.cpu_router, s_cpu_lanes, s_cpu_applied)) {
                probe_speed_attach(&s_cpu, s_args.speedlog);   // (the router's speed, pause and step: dprobe.c's speed gate)
                probe_log("melee: CPU commands from 127.0.0.1:%d (CPU lanes %x, %s)", s_args.cpu_router, s_cpu_lanes,
                          s_cpu_applied ? "fighting" : "idle");
            } else
                probe_log("melee: no socket for the router's CPU commands");
        }
        if (s_args.lock_router) dlock_open(s_args.lock_router, s_args.locklog);
        probe_log("melee: play mode, %d hooks", n);
        return &s_module;
    }
    if (symbols_load(sym)) probe_log("melee: no call-site names (%s unreadable)", sym);

    s_out = fopen(s_args.out, "w");
    if (!s_out) { probe_log("melee: cannot open %s", s_args.out); return NULL; }
    setvbuf(s_out, NULL, _IOFBF, 1 << 20);
    probe_log("melee: %d hooks, %d script events, max %ld ticks", n, s_script.nevents, s_max_ticks);
    return &s_module;

bad_code:
    probe_log("melee: code doesn't match the decomp (not NTSC 1.02?)");
    return NULL;
}
