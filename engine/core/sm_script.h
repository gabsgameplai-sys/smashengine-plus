// sm_script.h — the move-script VM (ARCHITECTURE §2.5).
//
// Importers translate each game's move scripts into this instruction set. Scripts run on the
// animation clock: each frame the timer drops by the animation rate, and instructions execute
// while it is <= 0, carrying the negative remainder over. Flow, flags and waits are core.
// Anything else is an extension op that the entity's game module handles.
#pragma once
#include "sm_types.h"

// Threads per entity. A game uses the first GameModule.script_threads of them (0 = the default
// SM_SCRIPT_THREADS: [0] game (affects the sim), [1] cosmetic (effects/sound)). Brawl runs four
// subaction threads, its action script and the concurrent loops those start.
#define SM_SCRIPT_THREADS 2
#define SM_SCRIPT_THREADS_MAX 10
#define SM_SCRIPT_STACK 4

typedef enum ScriptOp {
    SOP_END,          // stop the thread
    SOP_WAIT_REL,     // a0 = frames (f32 bits): timer += a0
    SOP_WAIT_ABS,     // a0 = frame (f32 bits): timer = a0 - (current anim frame - clock_off); a1 (optional) = 1: one frame later on an endless loop's later passes
    SOP_WAIT_LOOP,    // wait until the animation wraps; a0 (optional) bits: 1 = end this step here even
                      // if it already has (Melee's command 08); 2 = the wrap is the one the game
                      // reports (script_anim_wrapped), not inferred from the frame (below)
    SOP_LOOP_BEGIN,   // a0 = count (0 = forever)
    SOP_LOOP_END,
    SOP_CALL,         // a0 = target word index
    SOP_RETURN,
    SOP_GOTO,         // a0 = target word index
    SOP_SET_FLAG,     // a0 = flag index (0..3), a1 = value
    SOP_GAME,         // a0 = game op id, a1.. = args; handled by GameModule.script_flow if the game
                      // has it (and may branch, see SM_SOP_NEXT), else GameModule.script_op
    SOP_YIELD,        // end this step; carry on with the next instruction on the next step
    SOP_LOOP_BREAK,   // a0 = target word index: leave the innermost loop and jump there
    SOP_EXEC_AT,      // a0 = frame (f32 bits): turn the thread's execute flag on if the animation's
                      // current frame is >= a0 (Ultimate's execute(N), which a script calls once
                      // frame(N) has let it through, so the commands after it run even while the
                      // script fast-forwards; claim ult.acmd.execute)
    SOP_IF_EXEC,      // a0 = target word index: jump there unless the thread executes, i.e. it
                      // isn't fast-forwarding or SOP_EXEC_AT turned it on (script_executes);
                      // optional a1 bit 0: negated, jump if it does. Ultimate's is_excute guard
    SOP_IF_LOCAL,     // a0 = local slot, a1 = test (SM_LTEST), a2 = target word index, a3 = the
                      // constant compared with (bits): jump to a2 when the test fails. The game
                      // writes locals (script_set_local) from the ops that compute them
    SOP_SET_LOCAL,    // a0 = local slot, a1 = value (bits)
    SOP_CLOCK_CLEAR,  // the script's own clock restarts at 0 here: later SOP_WAIT_ABS frames count from the
                      // animation frame of this step (Brawl's Frame Clear, 00 03; claim brawl.psa.frame-clear)
    SOP_COUNT
} ScriptOp;

// SOP_IF_LOCAL tests: bits 0..7 the comparison, bit 8 the operands are f32 (else s32), bit 9
// negate the result. SM_LTEST_TRUE tests local != 0 (as bits; ignores a3).
enum { SM_LTEST_TRUE, SM_LTEST_EQ, SM_LTEST_NE, SM_LTEST_LT, SM_LTEST_LE, SM_LTEST_GT, SM_LTEST_GE };
#define SM_LTEST_F32 0x100u
#define SM_LTEST_NOT 0x200u

// Script locals per thread (values a script computed and tests later, Ultimate's `let`).
#define SM_SCRIPT_LOCALS 8

// Encoding: word 0 = (op << 24) | nargs, followed by nargs 32-bit words.
#define SM_SCRIPT_HDR(op, nargs) (((u32)(op) << 24) | (u32)(nargs))
#define SM_SCRIPT_OP(w) ((w) >> 24)
#define SM_SCRIPT_NARGS(w) ((w) & 0xFFFFFF)

typedef struct Script {
    const char *name;
    u32 nwords;
    const u32 *words;
} Script;

// What GameModule.script_flow returns for a SOP_GAME op: carry on with the next instruction, stop
// executing this thread for this step because the op replaced or stopped it (a script change),
// or any other value: the word index to jump to (a branch the game decided, e.g. Brawl's
// If/And/Or/Case and Smash 4's True/False, whose translators put the target in the op's args).
#define SM_SOP_NEXT 0xFFFFFFFFu
#define SM_SOP_STOP 0xFFFFFFFEu

// A script in a match is named by its index in MatchAssets.scripts (sm_assets.h). 0 = none.
typedef u32 ScriptId;

typedef struct World World;
typedef struct Entity Entity;

typedef struct ScriptThread {
    ScriptId script;        // 0 = idle
    u32 pc;                 // word index
    f32 timer;
    f32 clock_off;          // the animation frame at the last SOP_CLOCK_CLEAR (0: none): SOP_WAIT_ABS counts from it
    u8 sp;
    u8 exec_on;             // SOP_EXEC_AT turned execution on (script_executes)
    u8 rel_wait;            // the wait being waited on is a relative one (WAIT_REL): its count runs on the script's own clock (Ultimate's entry tick)
    u8 residue_late;        // (Smash 4, set by the game per step) a wait the float sum overshoots by under 1e-5 runs on the next update
    u32 ret[SM_SCRIPT_STACK];
    u32 loop_pc[SM_SCRIPT_STACK];
    s32 loop_count[SM_SCRIPT_STACK];
    u8 lsp;
    bool fast_forward;      // applying flags only, skipping cosmetic ops (§2.5)
    u8 wait_reported;       // the SOP_WAIT_LOOP being waited on has a0 bit 2 (game-reported wrap)
    u8 wrapped;             // the game reported a wrap since the last step (script_anim_wrapped)
    u8 abs_wait;            // (Smash 4) the last wait run was an absolute one (WAIT_ABS): a WAIT_REL right after it drops its overshoot
    u8 _pad[3];             // explicit, always zero
    u32 local[SM_SCRIPT_LOCALS];   // script locals (SOP_IF_LOCAL), as bits
} ScriptThread;

// Start a thread on an animation that begins at frame_begin with the given rate.
void script_start(ScriptThread *th, ScriptId s, f32 anim_rate, f32 frame_begin, bool fast_forward);
// The same, from word `pc` of the script (a thread a script starts on one of its own blocks).
void script_start_at(ScriptThread *th, ScriptId s, u32 pc, f32 anim_rate, f32 frame_begin, bool fast_forward);
// The thread's animation wrapped (looped) this frame: releases a SOP_WAIT_LOOP with a0 bit 2 on
// the next step. Games whose wrap can't be read off the frame (it may land on frame 0, which the
// default test takes as already wrapped) report it this way.
static inline void script_anim_wrapped(ScriptThread *th) { th->wrapped = 1; }
// Whether the thread executes its guarded commands (SOP_IF_EXEC): always unless it
// fast-forwards, and then once SOP_EXEC_AT has turned it on.
static inline bool script_executes(const ScriptThread *th) { return !th->fast_forward || th->exec_on; }
// Store a local a game op computed (slots past SM_SCRIPT_LOCALS are dropped).
static inline void script_set_local(ScriptThread *th, u32 slot, u32 bits) { if (slot < SM_SCRIPT_LOCALS) th->local[slot] = bits; }
// One animation step: timer -= rate, then execute while due. anim_frame is the animation's
// current frame as the game reports it (SOP_WAIT_ABS and resume-after-loop use it). Without a
// reported wrap (SOP_WAIT_LOOP a0 bit 2), the animation counts as wrapped once
// anim_frame < anim_rate (SSB64's test).
void script_step(World *w, Entity *e, ScriptThread *th, f32 anim_rate, f32 anim_frame);
