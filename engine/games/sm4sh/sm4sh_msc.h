// sm4sh_msc.h — an interpreter for Smash 4's MSC bytecode (script/msc/*.mscsb), the game's status
// logic, run straight from the imported files (claims sm4sh.msc.*).
//
// Smash 4 keeps every status of a fighter (and of each of its weapons) as MSC: a stack VM whose
// scripts register themselves in status tables and call the game's natives through `sys N` (N a
// module, the first argument usually a method selector). The engine runs its common statuses in C
// (sm4sh_status.c and friends, ported from the same MSC); this runs the rest from the bytecode:
// Fox's specials and his blaster bullet so far. What runs where:
//   - the file (Sm4shMscFile) is an asset: its bytes, its script table, and what its entry script
//     set up when run once at load (the status tables sys 3 fills, the callbacks sys 0 registers,
//     the globals' initial values). MatchAssets owns it; the sim only reads it.
//   - each entity running MSC keeps a Sm4shMscState (POD, in Entity.game_ext): its globals and its
//     callback slots. Locals and the value stack live on the C stack for one call and are gone when it
//     returns, as in the game (MSC scripts don't yield), so a snapshot needs nothing else.
//   - the natives are bound in sm4sh_msc_sys.c to the Smash 4 module's state (kinetics, motion,
//     status, work variables, articles, attacks, the reflector, ground, control).
// The game's own dispatch runs as bytecode too: its status-end, status-shift and system-control
// callbacks (sys 0 slots 2, 3, 4) keep the globals the status scripts read (the status now, the
// situation, the status frame, the command flags) and call the status table's lines, exactly as the
// probe's syscall trace shows them (probes/cemu sm4sh_probe.c systrace=).
#pragma once
#include <stdio.h>

#include "sm4sh_game.h"

struct Sm4shMscCtx;

// (SM4SH_MSC_GLOBALS, SM4SH_MSC_SLOTS and Sm4shMscState are in sm4sh_game.h: a fighter's ext holds one)
#define SM4SH_MSC_LINES 9        // status table lines 0..8 (0 pre, 1 main, 2 end, 3 init, 4 exec, 5 exec in a stop, ...)
#define SM4SH_MSC_COMMON 2239     // the common status library: scripts 0..2238, the same in every fighter file (1.1.7)
#define SM4SH_SHF_MAX 32          // a fighter's scripts the shared code stands in for (sm4sh_shf.c)

// Callback slots (sys 0's first argument; slot 0 is the entry's system line).
enum { S4MSC_SLOT_SYSTEM = 0, S4MSC_SLOT_END = 2, S4MSC_SLOT_SHIFT = 3, S4MSC_SLOT_CONTROL = 4, S4MSC_SLOT_MAIN = 5, S4MSC_SLOT_POST = 6 };
// Status table lines.
enum { S4MSC_PRE = 0, S4MSC_MAIN = 1, S4MSC_END = 2, S4MSC_INIT = 3, S4MSC_EXEC = 4, S4MSC_EXEC_STOP = 5 };

// A Mii fighter's special variant (claim sm4sh.mii.variant-tables): the status table lines its file's variant callback (global 22) registers
// for one slot and variant, in the order it registers them (a line set to 0 is in the list too: the callback clears its slot's lines first).
typedef struct Sm4shMscReg {
    u16 status;
    u8 line;
    u8 _pad;
    u32 fn;
} Sm4shMscReg;
#define SM4SH_MSC_MII_SETS 12    // 4 slots x 3 variants: the callback's id 4 x slot + variant
typedef struct Sm4shMscRegs {
    Sm4shMscReg *v;
    u32 n, cap;
} Sm4shMscRegs;

typedef struct Sm4shMscFile {
    char name[32];
    u8 *code;                     // the file from its code start (header + 0x30): every offset is relative to it
    u32 ncode;
    u32 nscripts;
    u32 *script;                  // script start offsets, in table order
    u32 entry;                    // the entry script's offset
    u32 nstatus;                  // status kinds the tables cover (the entry's G7)
    u32 *table;                   // [nstatus * SM4SH_MSC_LINES]: a line's script offset, 0 = none
    u32 slot0[SM4SH_MSC_SLOTS];   // the callback slots after the entry ran
    u32 glob0[SM4SH_MSC_GLOBALS]; // the globals after the entry ran
    u32 nglobals;
    u8 weapon;                    // a weapon's file (else a fighter's)
    u8 nshf;                      // scripts the shared code runs in place of the bytecode (sm4sh_shf.c), 0 none
    u8 _pad[2];
    const struct Sm4shShfFighter *shf;   // whose (the fighter's shared-code table), NULL none
    u32 shf_fn[SM4SH_SHF_MAX];    // those scripts' offsets, and what each one is (the table's entry)
    u8 shf_entry[SM4SH_SHF_MAX];
    u8 mii;                       // a Mii fighter's file: mii_sets hold its variants' lines
    Sm4shMscRegs mii_sets[SM4SH_MSC_MII_SETS];
} Sm4shMscFile;

// Load a .mscsb (bytes as the archive has them) and run its entry script once, as the game does when
// the fighter or weapon is created, recording what it registers. `kind` is what sys 7 selector 1 reports
// (the fighter or weapon kind), `category` sys 7 selector 0's (0 fighter, 1 weapon). NULL with err.
Sm4shMscFile *sm4sh_msc_load(const u8 *data, u32 size, const char *name, s32 category, s32 kind, char *err, size_t errlen);
void sm4sh_msc_free(Sm4shMscFile *f);
// A status table line (0 = none).
u32 sm4sh_msc_line(const Sm4shMscFile *f, s32 status, u32 line);
// The same for a fighter: a Mii's lines are its file's table with the lines of its loadout's variants over it (sm_mii.h; slot order, as the
// game registers them when the fighter is made). Every other fighter's (and a weapon's) is sm4sh_msc_line's.
u32 sm4sh_msc_line_of(const World *w, const Entity *e, const Sm4shMscFile *f, s32 status, u32 line);
// A fresh entity's VM state: the file's initial globals and slots.
void sm4sh_msc_state_init(Sm4shMscState *s, const Sm4shMscFile *f);

// Run the script at `fn` (a code offset) for entity e as callback slot `slot` (callFunc2 / callFunc3 in
// it replace that slot's function). Returns the script's result (0 if none). A script that runs away
// (an instruction budget per call) or breaks the VM's limits stops with a warning.
u32 sm4sh_msc_run(World *w, Entity *e, u32 slot, u32 fn, const u32 *args, u32 nargs);
// Run a callback slot if set; false when empty.
bool sm4sh_msc_slot(World *w, Entity *e, u32 slot);
// Inside a native or a shared script (sm4sh_shf.c): run the script at `fn` in the caller's context (its
// entity, file and slot), as a call from the bytecode would.
u32 sm4sh_msc_call(struct Sm4shMscCtx *c, u32 fn, const u32 *args, u32 nargs);

// The MSC side of an entity (fighter or weapon): its file and its state (NULL when it runs none).
const Sm4shMscFile *sm4sh_msc_file_of(const World *w, const Entity *e);
Sm4shMscState *sm4sh_msc_state_of(Entity *e);

// A measurement hook for tools (never set in a sim): called after each sm4sh_msc_run with the
// instructions and native calls it ran and its wall time (ns, the natives' included). Load-time state, like
// the loader's.
extern void (*g_sm4sh_msc_profile)(u32 instructions, u32 syscalls, u64 ns);
// A debugging aid for tools (sm4shsim --msc-trace): every native call, in the probe's systrace= format with
// the entity index and the file's name for its context and code base.
extern FILE *g_sm4sh_msc_trace;

// --- natives (sm4sh_msc_sys.c) -------------------------------------------------------------------------
typedef struct Sm4shMscCtx {
    World *w;                     // NULL while a file's entry runs at load
    Entity *e;
    const Sm4shMscFile *f;
    Sm4shMscState *s;
    u32 slot;
    s32 category, kind;           // load time: what sys 7 reports
    bool init;                    // the entry at load: sys 3 fills the tables
    u8 fx_n;                      // the effect requests this run made so far: each answers its own handle (sm4sh_msc_fx.c)
    u8 _pad[2];
    u32 se_unique;                // SoundModule 0x271E's id (is it playing?), for the play of it after (sm4sh_msc_sys_art.c); this run only
    Sm4shMscFile *fw;             // load time: the file being built
    Sm4shMscRegs *ov;             // load time, a Mii's variant callback: sys 3 records its lines here instead (sm4sh_msc.c mii_bind)
    s32 mii_status, mii_id;       // and what it reads as its instance ints 0x10000046 (the slot's status) and 0x10000047 (its id)
} Sm4shMscCtx;
// One native call: sys `id` with its arguments (the selector first); the result (0 when it has none).
u32 sm4sh_msc_sys(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n);
// A common-library script run natively instead (the MSC's ground and air transition groups, which the
// C statuses implement: sm4sh_status.c); true with *ret when `fn` is one.
bool sm4sh_msc_native(Sm4shMscCtx *c, u32 fn, u32 *ret);

// --- the shared code (sm4sh_shf.c; engine/games/shared, research/crossgame.md §16) ---------------------------
// Fighter behaviour written once for Smash 4 and Ultimate runs in place of the fighter's own status scripts:
// the MSC runtime (the common library's status shift, control and system callbacks, the globals, the
// natives) stays, and a call of one of those scripts (from the bytecode or as a callback slot) runs the shared
// C instead, whose module calls are the natives. Attached at load to a file whose scripts are the ones the
// shared code was written from (the status table lines and a hash of their bytecode; a modded file runs its
// own bytecode). SM4SH_MSC_BYTECODE=1 in the environment at load leaves every file on its bytecode: the
// oracle the shared code is checked against (tests/sm4sh/shf/oracle.sh).
void sm4sh_shf_attach(Sm4shMscFile *f, const char *name, s32 category);
// A call of `fn` the shared code runs: true, with the script's result in *ret.
bool sm4sh_shf_call(struct Sm4shMscCtx *c, u32 fn, u32 *ret);

// --- the fighter side (sm4sh_msc_sys.c) ------------------------------------------------------------------
// Whether a status of this fighter runs from its MSC (its specials: statuses from SpecialN, 0x152, on that
// the file's tables define and the fighter has enabled).
bool sm4sh_msc_status(const World *w, const Entity *e, s32 status);
// A common status the fighter's own MSC replaces with a status of its own (Mega Man's jab, tilt and aerial: his pre line of the common status asks for it), or `status`.
s32 sm4sh_msc_own_status(const World *w, const Entity *e, s32 status);
// Whether the fighter's own MSC runs `status` as its own (Mega Man's normals).
bool sm4sh_msc_own(const World *w, const Entity *e, s32 status);
// SM4SH_COMMON_MSC is set: a diagnostic that runs common statuses from their bytecode (research/sm4sh/common_audit.md);
// the file of every fighter is loaded then, not only the ones that run specials.
bool sm4sh_msc_common_env(void);
// A fighter's status change as the game runs it: the MSC's end callback (the old status's end line),
// then (after the C side's reset) its shift callback (the new status's pre, its main registered).
void sm4sh_msc_status_end(World *w, Entity *e, s32 next);
void sm4sh_msc_status_shift(World *w, Entity *e);
// Bayonetta's line of the air jump's end (script_2304), as the status changes from old to status (sm4sh_game.c)
void sm4sh_msc_bayonetta_jump_end(World *w, Entity *e, s32 old, s32 status);
// Per tick: the exec (the system line: the status's exec line) and the main (the system control
// callback, then the status's main).
void sm4sh_msc_exec(World *w, Entity *e);
void sm4sh_msc_robot_charge(World *w, Entity *e);   // (R.O.B.'s Gyro charge count, the game's code: sm4sh_msc_sys.c)
void sm4sh_msc_robot_tick(World *w, Entity *e);     // (R.O.B.'s Robo Beam charge, every tick: sm4sh_msc_sys.c)
void sm4sh_start_turn_tick(World *w, Entity *e);   // the B-reverse (sm4sh_msc_sys.c)
void sm4sh_msc_main(World *w, Entity *e);
// Set a fighter's VM up (spawn).
void sm4sh_msc_fighter_init(World *w, Entity *e);

// --- the approximate specials (sm4sh_msc_sys.c; data/fighters.toml specials = "approximate") -----------------
// A fighter's special k runs from its own MSC like Fox's traced ones, but on natives bound by guesswork (the
// common module methods, the specials' vl rows, simple weapons), with a watchdog that ends a status whose
// motion is over and nothing changes it, command grabs that don't connect, and FallSpecial after an up
// special: bit 4 + k of Sm4shChar.msc_specials. None of it is trace-checked (research/sm4sh/divergences.toml).
#define SM4SH_MSC_APPROX 4
// The fighter is in an MSC status of an approximate special.
bool sm4sh_msc_approx(const World *w, const Entity *e);
u32 sm4sh_cmd_cat(const Sm4shExt *x, u32 cat);
void sm4sh_cmdwords_age(Sm4shPad *p);
void sm4sh_cmdwords_update(World *w, Entity *e);
void sm4sh_cmdwords_s4(Sm4shPad *p, u32 set, u8 life);
void sm4sh_cmdwords_clear(Sm4shPad *p);
void sm4sh_cmdwords_flick_reset(Sm4shPad *p, u32 axis);   // the command word of category 0..3, in the game's bit layout
// The natives the approximate specials add (only reached from one): the result, *done false if unbound.
u32 sm4sh_msc_sys_approx(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, bool *done);
// The natives verified against Fox's systrace (sm4sh_msc_sys_s47.c, task S4-7): true with *ret when bound there.
bool sm4sh_msc_sys_s47(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret);
// Their subset that holds for any fighter (the same common-library call sites), for the roster-wide fallback below.
bool sm4sh_msc_sys_s47_wide(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret);
// The natives bound for every fighter (sm4sh_msc_sys_wide.c, task PB-S-MSC): tried last, where a call would be unbound.
bool sm4sh_msc_sys_wide(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret);
// The presentation-only natives (sm4sh_msc_sys_wide.c): an effect, sound, joint or body rotation request no gameplay reads, for a
// fighter or a weapon, that nothing else bound. True when (id, selector) is one; the answer is the game's (or 0).
bool sm4sh_msc_sys_presentation(u32 id, const u32 *a, u32 n, u32 *ret);
// The transition terms (0x1E000000 | n) that read enabled in a fresh status without a script's enabling them (claim sm4sh.s47.term-groups).
void sm4sh_msc_terms_default(u32 terms[8], u32 *groups);
// An instance float an approximate special's script stored (any status later reads it).
f32 sm4sh_msc_ifloat(const Entity *e, u32 id);
// The natives of the sword fighters' specials (sm4sh_msc_sys_s4l.c), tried before the shared table: true if bound.
bool sm4sh_msc_sys_s4l(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret);
bool sm4sh_msc_s4l_fighter(const World *w, const Entity *e);   // Marth, Lucina, Roy
// The natives of Little Mac, Jigglypuff and Peach (sm4sh_msc_sys_s4m.c): tried after the sword fighters', before the shared table;
// the _post form may replace the result the shared table gave.
bool sm4sh_msc_sys_s4m(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret);
#define SM4SH_S4M_MAC_COUNTER_STOP 0
bool sm4sh_msc_s4m_fighter(const World *w, const Entity *e);
bool sm4sh_msc_s4m_roll_full(World *w, Entity *e);
void sm4sh_msc_s4m_pound_air(World *w, Entity *e);   // Jigglypuff's air Pound: its lunge and end by the script's phase
void sm4sh_msc_s4m_roll_spin(World *w, Entity *e);   // Jigglypuff's Rollout: the ball's spin (its pose: sm4sh_skel.c)
void sm4sh_msc_s4m_roll_hit(World *w, Entity *e);    // ... and its bounce off a fighter it hit   // Jigglypuff's Rollout at full charge: its box at twice the damage
// Peach's float (status msc_first + 0xC) from the common air jump check: her G43 hook (after_jumps false) or G44; -1 none.
s32 sm4sh_msc_s4m_float(World *w, Entity *e, bool after_jumps);
void sm4sh_msc_s4m_float_reset(World *w, Entity *e);   // (a status begun on the ground gives Peach's float back)
// Lucario, Mewtwo and Meta Knight (sm4sh_msc_sys_s4p.c, task S4-27): tried after s4m, before the shared table.
bool sm4sh_msc_s4p_fighter(const World *w, const Entity *e);
bool sm4sh_s4p_intangible(const World *w, const Entity *e);   // Mewtwo's Teleport move
bool sm4sh_s4p_double_team(const World *w, const Entity *e);   // Lucario: its Double Team is a counter the script itself completes
bool sm4sh_msc_sys_s4p(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret);
void sm4sh_msc_s4p_cape_move(World *w, Entity *e, f32 carried_x);   // kinetic type 0x6A, Meta Knight's Dimensional Cape
bool sm4sh_msc_s4p_acmd_kinetic(World *w, Entity *e, u32 opcode, const u32 *args, u32 nargs);
void sm4sh_msc_s4p_rush_turn(World *w, Entity *e, f32 *mx, f32 *my);
f32 sm4sh_msc_s4p_rush_lean(const World *w, const Entity *e);   // (degrees; 0 outside the rush)
void sm4sh_msc_s4p_tornado_rise(World *w, Entity *e);   // (Mach Tornado's mash, before the gravity step)
s32 sm4sh_msc_s4p_tick(World *w, Entity *e);   // after the main: Drill Rush meeting the floor   // Drill Rush's steering (kinetic type 0x68)
void sm4sh_msc_sys_s4m_post(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret);
// The natives of Mario and Dr. Mario (sm4sh_msc_sys_s4n.c): tried after the s4m file's, before the shared table.
bool sm4sh_msc_sys_s4n(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret);
bool sm4sh_msc_s4n_fighter(const World *w, const Entity *e);
f32 sm4sh_msc_s4n_reflect(const World *w, const Entity *e, u32 col);   // a column of the Cape's reflect row (vl group 16, row 0; Reversal Slash's 20)
bool sm4sh_msc_s4n_cape(const World *w, const Entity *e);   // the Cape's reflector is this fighter's now (Mario, Dr. Mario, the Swordfighter's Reversal Slash)
void sm4sh_msc_s4n_reflector(World *w, Entity *e, bool on);   // the Cape's reflector, from its game script's SHIELD_ON / Shield_Off2
f32 sm4sh_msc_s4n_reflect_life(const World *w, const Entity *e);   // a reflect's multiplier on the turned shot's life (the Cape's, the Guardian Orbitars'; 0: whole)
bool sm4sh_msc_s4n_orbitars(World *w, Entity *e, bool on);   // Pit's and Dark Pit's Guardian Orbitars' reflector (false: not his)
bool sm4sh_msc_s4n_pk_bat_has(const World *w, const Entity *e);
bool sm4sh_msc_s4n_pk_bat(World *w, Entity *e, bool on);   // Ness's bat and Lucas's stick in their forward smash (false: not theirs)
void sm4sh_msc_sys_s4n_post(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret);

// Sonic's specials (sm4sh_msc_sys_s4s.c): the natives before the shared table, the kinetic types after it, the per-tick rules.
bool sm4sh_msc_sys_s4s(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret);
void sm4sh_msc_sys_s4s_post(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret);
bool sm4sh_msc_s4s_fighter(const World *w, const Entity *e);
void sm4sh_msc_s4s_exec(World *w, Entity *e);
void sm4sh_msc_s4s_kinetics(World *w, Entity *e);
// Spring Jump's air time: special k (0 N .. 3 Lw) or the air jump shut, the landings giving them back (claim sm4sh.sonic.spring-once).
bool sm4sh_msc_s4s_special_off(World *w, Entity *e, s32 k);
bool sm4sh_msc_s4s_jump_off(World *w, Entity *e);
void sm4sh_msc_s4s_status_shift(World *w, Entity *e, s32 status);
// A special's use per air time (sm4sh_msc_sys.c, claim sm4sh.special.air-use): the fighter's air check (G35) shuts special k (0 N .. 3 Lw) while
// its flag is up; touching the ground or a ledge lowers it.
bool sm4sh_msc_air_use_off(World *w, Entity *e, s32 k);
void sm4sh_msc_air_use_reset(World *w, Entity *e);

// Pac-Man's natives (sm4sh_msc_sys_s4q.c, task PB-S4-PACMAN): tried after the Mario file's, before the shared table.
bool sm4sh_msc_sys_s4q(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret);
bool sm4sh_msc_s4q_fighter(const World *w, const Entity *e);
void sm4sh_msc_s4q_status(World *w, Entity *e, s32 status);   // Pac-Man's lines of the common statuses: his up special's marks put down (sm4sh_msc_sys_s4q.c)
// The Mii fighters' natives (sm4sh_msc_sys_mii.c, task PT-S4-MIIS): tried before the shared table.
bool sm4sh_msc_sys_mii(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret);
void sm4sh_msc_mii_move(World *w, Entity *e);
void sm4sh_msc_mii_kinetic_after(World *w, Entity *e, s32 type);   // a Mii variant's own changes to a common kinetic type set up
bool sm4sh_msc_mii_kinetic(World *w, Entity *e, s32 type);   // a Mii's own kinetic type, set up (sm4sh_msc_sys_mii.c)
f32 sm4sh_msc_mii_power(World *w, Entity *e);   // the damage multiplier of a Mii's special (sm4sh_msc_sys_mii.c)   // the Miis' own code before the kinetics' update (sm4sh_msc_sys_mii.c)
bool sm4sh_msc_mii_fighter(const World *w, const Entity *e);
void sm4sh_msc_mii_inflict(World *w, Entity *e);
// A veteran's attack hit a fighter this tick (sm4sh_damage.c's attacker side): the flags the game's code raises then (sm4sh_msc_sys_s4x.c)
void sm4sh_msc_s4x_inflict(World *w, Entity *e);
// Charizard in Flare Blitz's blown-back status (0x159; sm4sh_msc_sys_s4x.c)
bool sm4sh_msc_s4x_blitz_blown(const World *w, const Entity *e);
bool sm4sh_msc_s4x_blitz_rush(const World *w, const Entity *e);   // (its rush, 0x157)
s32 sm4sh_msc_s4x_blitz_status(const World *w, const Entity *e, s32 status);   // Charizard's status relative to his first special one, -1 another fighter
bool sm4sh_msc_mii_air_creep(World *w, Entity *e);
bool sm4sh_msc_mii_plain_stop(World *w, Entity *e);
bool sm4sh_msc_mii_search(World *w, Entity *atk, Entity *vic);
bool sm4sh_msc_mii_ground_creep(World *w, Entity *e);   // a Mii ground special creeping by its stop energy in its hit stop   // a Mii's MSC-made search against vic (sm4sh_msc_sys_mii.c)   // a Mii special whose hit stop holds its frame (sm4sh_msc_sys_mii.c)   // a Mii air special whose hit stop creeps as an aerial's (sm4sh_msc_sys_mii.c)   // a Mii's attack met a fighter or a shield this tick (sm4sh_msc_sys_mii.c)
// Yoshi's Egg Roll (sm4sh_msc_sys_s4y.c, R2-S4-YOSHIZELDA): tried after Villager's, before the shared table.
bool sm4sh_msc_sys_s4y(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret);

// Zelda's Farore's Wind (sm4sh_msc_sys_s4z.c, R2-S4-YOSHIZELDA)
bool sm4sh_msc_sys_s4z(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret);
bool sm4sh_msc_s4z_fighter(const World *w, const Entity *e);
s32 sm4sh_msc_s4z_hi_status(const World *w, const Entity *e);
void sm4sh_msc_s4z_hi_kinetic(World *w, Entity *e);
void sm4sh_msc_s4z_tick(World *w, Entity *e);
bool sm4sh_msc_s4y_fighter(const World *w, const Entity *e);
bool sm4sh_msc_s4y_bomb(const World *w, const Entity *e);
bool sm4sh_msc_s4y_bomb_drop_status(const World *w, const Entity *e);
void sm4sh_msc_s4y_bomb_drop(World *w, Entity *e);
void sm4sh_msc_s4y_roll_bounce(World *w, Entity *e);
void sm4sh_msc_s4y_roll_bounce_land(World *w, Entity *e);
void sm4sh_msc_s4y_roll_hit(World *w, Entity *e);
void sm4sh_msc_s4y_roll_ramp(World *w, Entity *e, bool in_stop);
void sm4sh_msc_s4y_roll_damage(World *w, Entity *e, f32 speed);
void sm4sh_msc_s4y_roll_air(World *w, Entity *e, bool leaving);
// Yoshi's egg shield leaving: his guard statuses' end (yoshi.mscsb script_2339 / 2343 / 2347 / 2348 / 2349) calls his native 0x3EA unless the next
// status is another of them (GuardOn, Guard, GuardDamage, the rolls), and that asks the shell's burst (claim sm4sh.yoshi.guard-egg). From the status change.
void sm4sh_msc_s4y_guard_leave(World *w, Entity *e, s32 old, s32 status);
s32 sm4sh_msc_s4y_roll_status(const World *w, const Entity *e);   // 1 the start, 7 the roll, 8 its end, 9 its turn, 10 the fall; -1 otherwise
void sm4sh_msc_s4y_roll_main(World *w, Entity *e);                // the roll's and the turn's own transitions (before the MSC main)
void sm4sh_msc_s4y_roll_turn_step(World *w, Entity *e);           // the turn's brake (the kinetic step)
// Villager's specials (sm4sh_msc_sys_s4v.c, PB-S4-VILLAGER): tried after the Mario file's, before the shared table.
bool sm4sh_msc_sys_s4v(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret);
bool sm4sh_msc_s4v_fighter(const World *w, const Entity *e);
bool sm4sh_msc_s4v_xlu_off(World *w, Entity *e);   // Villager's Pocket caught something: its motion's intangibility is over (sm4sh_msc_sys_s4v.c)
// The specials of PB-S4-SPECIALS (sm4sh_msc_sys_s4x.c): Robin's, Palutena's Warp, Bowser Jr.'s Abandon Ship, Villager's Balloon Trip, Wii Fit
// Trainer's Deep Breathing; the natives are tried before the shared table. _init sets the fighter's instance work at spawn.
bool sm4sh_msc_sys_s4x(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret);
bool sm4sh_msc_s4x_robin(const World *w, const Entity *e);
bool sm4sh_msc_s4x_vet(const World *w, const Entity *e);   // the veterans of PB-S4-SPECIALS2 (Link, Samus, Kirby, Luigi, Ness, Bowser, Wario, Ike, Charizard, Lucas)
void sm4sh_msc_s4x_init(World *w, Entity *e);
bool sm4sh_msc_s4x_long_hold(World *w, Entity *e);    // a hold the game keeps while the button is (Flamethrower): no 300-frame cap
bool sm4sh_msc_s4x_own_end(const World *w, const Entity *e);      // its main alone ends it (Mr. Game & Watch's Parachute, bucket): no watchdog
bool sm4sh_msc_s4x_bound(const World *w, const Entity *e);        // its specials end by their own counters (the watchdog waits 300 frames)
bool sm4sh_msc_s4x_intangible(const World *w, const Entity *e);   // Palutena's Warp
void sm4sh_msc_sys_s4x_post(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret);   // after the shared table (the kinetic types)
void sm4sh_msc_s4x_enter(World *w, Entity *e);
s32 sm4sh_msc_s4x_redirect(World *w, Entity *e, s32 status);   // a status change's target (Robin: Wait -> the tome drop 0x8C)
void sm4sh_msc_s4x_common(World *w, Entity *e, s32 old, s32 status);   // after a common status's set-up (Robin's Levin Sword lines)   // after a status change's shift (sm4sh_msc_status_shift)
void sm4sh_msc_s4x_exec(World *w, Entity *e);   // each tick, before the motion advances (sm4sh_msc_exec)
void sm4sh_msc_s4x_main(World *w, Entity *e);   // after the status's main (sm4sh_msc_main)
s32 sm4sh_msc_s4x_tick(World *w, Entity *e);   // each frame after the status's main, any status (Robin's books' recharge): the revival status to go to, or -1
void sm4sh_msc_s4x_kinetics(World *w, Entity *e);
// Bowser Jr.'s kart power by its speed (AttackModule 0x2728 of his side special's mains; 1 for anything else)
f32 sm4sh_msc_s4x_power(World *w, Entity *e);
bool sm4sh_msc_s4x_absorber_keeps(const World *w, const Entity *e, s32 status);   // a status change that keeps the absorber (PSI Magnet, Oil Panic)
s32 sm4sh_msc_s4x_absorbed(World *w, Entity *e, f32 dmg);   // an absorb taken (heal / the bucket's fill); the status to go to or -1   // before the energies move (sm4sh_kinetics_update)
// Ryu's specials (sm4sh_msc_sys_s4r.c, PB-S4-RYU2): tried before the shared table.
bool sm4sh_msc_sys_s4r(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret);
bool sm4sh_msc_s4r_fighter(const World *w, const Entity *e);
// The Focus Attack's charge (SpecialLw, msc_first + 3): its armour takes one hit (claim sm4sh.ryu.focus-armor)
bool sm4sh_msc_s4r_focus_status(const World *w, const Entity *e, s32 status);
void sm4sh_msc_s4r_exec(World *w, Entity *e);
f32 sm4sh_msc_s4r_rise_scale(World *w, Entity *e);
void sm4sh_msc_s4r_kinetics(World *w, Entity *e);
void sm4sh_msc_s4r_kinetic_type(World *w, Entity *e, s32 type);
// The Counter of the sword fighters (sm4sh_msc_sys_s4l.c): its counter-hit status (-1: no counter), whether it is up this
// tick, and taking an attack (the stop and the hit status; returns the stop frames).
s32 sm4sh_counter_status(const World *w, const Entity *e);
void sm4sh_counter_init(World *w, Entity *e);   // (at the fighter's making: Shulk's Vision window)
s32 sm4sh_counter_gekkouga_stop(const World *w, const Entity *e);   // (Substitute: the attacker's stop, -1 another fighter)
void sm4sh_counter_from(World *w, Entity *e, Vec3 p);   // (where the attacker stood at the contact: Substitute's status floats)
bool sm4sh_counter_shulk(const World *w, const Entity *e);   // (Vision: Corrin's form of the take, his attack's own damage)
void sm4sh_counter_vision_slow(World *w, Entity *e, Entity *atk, bool foreign, s32 stop);   // (Vision taken: the attacker slowed)
void sm4sh_counter_vision_hit(World *w, const Entity *atk, Entity *vic);   // (a hit by Shulk on the slowed attacker ends its slow)
void sm4sh_counter_tick(World *w, Entity *e);   // (each main: the Vision's slow ends with its statuses)
s32 sm4sh_counter_special(const World *w, const Entity *e);   // the special (0 N .. 3 Lw) the counter is
bool sm4sh_counter_ready(World *w, Entity *e);
bool sm4sh_counter_kamui(const World *w, const Entity *e);   // Corrin's Counter Surge: no stop of her own, the attacker's hit hitlag
s32 sm4sh_counter_enter(World *w, Entity *e, f32 dealt, f32 from_x);   // from_x: where the attack came from (Corrin turns to it)
// The damage a counter-hit status's hitboxes get (-1: not one).
f32 sm4sh_counter_damage(World *w, Entity *e);
// The damage multiplier of the hitboxes a charged special creates now (Shield Breaker's End: 1 + 0.02 per charge frame; else 1).
f32 sm4sh_msc_s4l_power(World *w, Entity *e);
// The running special's hit stop on its attacker is a plain stop (sm4sh_msc_sys_s4l.c).
bool sm4sh_msc_s4l_plain_stop(const World *w, const Entity *e);
// Yoshi's up special (Egg Throw, 0x154): its turn and air rise are the game code's, fitted (claims sm4sh.yoshi.hi-*); its game script's
// speed command takes effect an advance later than the other approximate specials' (sm4sh_game.c motion_update).
bool sm4sh_msc_yoshi_hi(const World *w, const Entity *e);
// After an approximate special's main: the watchdog (the motion over and no change for a while: leave to Fall,
// FallSpecial or Wait).
void sm4sh_msc_approx_watchdog(World *w, Entity *e);

// R.O.B.'s Arm Rotor: the upper body's turn so far, in degrees (a status float of 0x157 no MSC uses; sm4sh_msc_sys.c sm4sh_msc_robot_charge)
#define S4_ROBOT_SPIN_FLOAT 0x0100001Fu
