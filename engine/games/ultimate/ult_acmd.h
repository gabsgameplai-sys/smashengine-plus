// ult_acmd.h — Ultimate ACMD (move scripts) -> core IR. UNVERIFIED against a trace.
//
// In Ultimate the move scripts are not data files. They were written in Lua and compiled to C++
// ("lua2cpp") into per-fighter code modules (prebuilt:/nro/release/lua2cpp_<fighter>.nro; the
// shared ones in lua2cpp_common.nro). Two inputs give the same IR:
//
// PRIMARY: the game's own code. tools/ultimate_acmd_extract.py runs every compiled script body of a
// module through a small symbolic AArch64 interpreter and writes the calls it makes, their constant
// arguments and the control flow as text (cache/ultimate/acmd/<module>.acmd; the format is in the
// tool's docstring). ult_acmd_translate_ext turns that into IR. Tier 3 (DESIGN §3): the game's
// executable data, read mechanically; what the commands do is still the engine's reading
// (claims ult.acmd.*).
//
// CROSS-CHECK: the community's decompiled text, WuBoytH/SSBU-Dumped-Scripts branch `beta` (pinned
// 45cbaf728c, 2026-09-04), smashline/<fighter>/<agent>/<Motion>.txt, one
// `unsafe extern "C" fn {game,effect,sound,expression}_<motion>(agent: &mut L2CAgentBase)` per
// script (ult_acmd_translate). Tier 4: decompiler output, hand-fixed; `ultimatetool acmdcmp`
// compares it with the extracted scripts (claim ult.acmd.dump). No dump text, module or
// disassembly enters the repo: both translators read from paths the user gives.
//
// Accepted dump subset (all of Fox's 392 files; a construct outside it cuts the script, counted):
//   frame(agent.lua_state_agent, N);        SOP_WAIT_ABS N-1  (the Smash 4 convention: frame N runs
//                                           on 0-based motion frame N-1; claim ult.acmd.frame)
//   wait(agent.lua_state_agent, N);         SOP_WAIT_REL N
//   execute(agent.lua_state_agent, N);      SOP_EXEC_AT N-1 (the thread's execute flag goes on once
//                                           the animation reaches frame(N)'s frame; claim
//                                           ult.acmd.execute)
//   wait_loop_clear / wait_loop_sync_mot    SOP_WAIT_LOOP (wait for the animation to wrap)
//   for _ in 0..N { }                       SOP_LOOP_BEGIN N / SOP_LOOP_END
//   loop { }                                SOP_LOOP_BEGIN 0 / SOP_LOOP_END
//   if [!]macros::is_excute(agent) { }      SOP_IF_EXEC, a0 = end of the block (a1 = 1 when negated):
//                                           skipped while the thread fast-forwards, until execute(N)
//                                           turns it back on (script_executes; claim ult.acmd.excute)
//   if [!]CALL(args) [op VALUE] { } else if … else { }
//                                           SOP_GAME ULT_SOP_IF, a2 = false target; the then block
//                                           ends in SOP_GOTO past the else chain
//   let NAME = CALL(args);                  SOP_GAME ULT_SOP_LOCAL (a3 = local slot, < SM_SCRIPT_LOCALS),
//                                           then the call; the game stores its result in the thread's
//                                           local (script_set_local)
//   if [!]NAME [op CONSTANT] { }            SOP_IF_LOCAL on the local's slot (a constant the core can
//                                           compare: int, bool, f32, a 32-bit lua constant); other
//                                           right-hand sides stay SOP_GAME ULT_SOP_IF
//   // TODO: game_XCommon();               SOP_GAME ULT_SOP_COMMON (a call into a lua2cpp_common
//                                           script; the extracted common.acmd has them all)
//   CALL(args); / NAME!(args);              SOP_GAME <class by name>
// The dump's enum casts (AttackHeight(*K)) and vector literals (&Vector3f{x: .., ..}) are read as
// the constant and the floats' bits, and a 40-bit hex literal as a hash40, as the extracted form has
// them.
// SOP_GAME layout: a0 ULT_SOP_*, a1 CRC-32 of the call's name ("macros::ATTACK"), a2 branch
// target (ULT_NO_TARGET if none), a3 flags (IF: bit 0 negated, bits 8..15 compare op; LOCAL: the
// slot), then the arguments, two words each: (tag << 24 | high byte, low word), ULT_ARG_*.
// ULT_ARG_HASH40 carries the hash40 (length in the high byte); ULT_ARG_CONST a lua constant by
// value when the constant table (skyline-smash lua_const.rs) has it, else ULT_ARG_CONSTNAME with
// the CRC-32 of its name. A compare's right-hand side follows the call's arguments.
#pragma once
#include <stdio.h>

#include "sm_script.h"
#include "ult_hash.h"

#define ULT_NO_TARGET 0xFFFFFFFFu

enum {
    ULT_SOP_COSMETIC = 0, // EFFECT*, PLAY_*, rumble, camera, slope!, visibility...
    ULT_SOP_OTHER,        // not in the class table (raw)
    ULT_SOP_IF,           // condition: a2 false target
    ULT_SOP_EXCUTE,       // is_excute: the class of the call; guards are the core's SOP_IF_EXEC
    ULT_SOP_LOCAL,        // let: a3 slot; the call follows as its own op
    ULT_SOP_COMMON,       // call into a lua2cpp_common script (unresolved: no source)
    ULT_SOP_MOTION,       // FT_MOTION_RATE, MotionModule::*
    ULT_SOP_HITBOX,       // ATTACK, ATTACK_ABS
    ULT_SOP_HITBOX_MOD,   // AttackModule::*, ATK_*, attack!
    ULT_SOP_GRAB,         // CATCH, GrabModule::*, grab!
    ULT_SOP_HURTBOX,      // HIT_NODE, HIT_NO, WHOLE_HIT, HitModule::*
    ULT_SOP_DAMAGE,       // DamageModule, SEARCH, shield!, damage!, search!, Reflector/Shield modules
    ULT_SOP_TRANSITION,   // enable/unable_transition_term, CancelModule
    ULT_SOP_VARIABLE,     // WorkModule::*
    ULT_SOP_KINETIC,      // KineticModule, SET_SPEED_EX, ADD_SPEED*, physics!
    ULT_SOP_GROUND,       // GroundModule
    ULT_SOP_FIGHTER,      // REVERSE_LR, PostureModule, SlowModule, JostleModule, ...
    ULT_SOP_ARTICLE,      // ArticleModule, IS_EXIST_ARTICLE, article!
    ULT_SOP_ITEM,         // ItemModule, SHOOT_ITEM*, THROW_ITEM*
    ULT_SOP_COUNT
};

enum {
    ULT_ARG_NONE = 0, ULT_ARG_INT, ULT_ARG_FLOAT, ULT_ARG_BOOL, ULT_ARG_HASH40, ULT_ARG_CONST, ULT_ARG_CONSTNAME,
    ULT_ARG_SELF,       // agent / agent.module_accessor / agent.lua_state_agent
    ULT_ARG_LOCAL,      // a let-bound local (low word = slot)
    ULT_ARG_EXPR,       // anything else (nested call, struct literal): CRC-32 of its text
};

enum { ULT_CMP_NONE, ULT_CMP_EQ, ULT_CMP_NE, ULT_CMP_LT, ULT_CMP_LE, ULT_CMP_GT, ULT_CMP_GE };

enum { ULT_CAT_GAME, ULT_CAT_EFFECT, ULT_CAT_SOUND, ULT_CAT_EXPRESSION, ULT_NCAT };

// Lua constants by name (skyline-smash src/lib/lua_const.rs: "    NAME: 0x...,").
typedef struct UltConsts UltConsts;
UltConsts *ult_consts_load(const char *path);   // NULL if unreadable
UltConsts *ult_consts_parse(const char *text);  // the same from the file's text
void ult_consts_free(UltConsts *c);
bool ult_consts_get(const UltConsts *c, const char *name, s64 *out);
u32 ult_consts_count(const UltConsts *c);
const char *ult_consts_name(const UltConsts *c, u32 i);   // the i-th constant's name (NULL past the end)

typedef struct UltAcmdDiag {
    u32 functions, statements, calls;
    u32 unparsed;            // statements outside the subset (the script is cut there)
    u32 complex_conds;       // && / || conditions (only the first term is encoded)
    u32 expr_args;           // arguments kept as ULT_ARG_EXPR
    u32 const_unresolved;    // constants not in the table
    u32 common_calls;
    u32 unbalanced;          // braces that don't close
    // extracted form (ult_acmd_translate_ext)
    u32 unknown_ops;         // ops the extractor could not express (`unknown`), or unreadable
    u32 fused_conds;         // conditions folded into their call (IF op, or SOP_IF_EXEC)
    u32 local_conds;         // conditions on a result kept in a local (SOP_IF_LOCAL, or a game IF on a LOCAL)
    u32 local_conds_game;    // of those, left as a game IF (the right-hand side isn't a constant)
    u32 executes;            // execute(N) -> SOP_EXEC_AT
    u32 max_locals;          // most local slots one script needed
    u32 locals_over;         // lets past SM_SCRIPT_LOCALS (they share the last slot)
    u32 loop_exits;          // jumps out of a loop (LOOP_BREAK)
    u32 inlined;             // callscript: another script of the agent inlined
    u32 common_inlined;      // common NAME: a lua2cpp_common script inlined
    u32 op_count[ULT_SOP_COUNT];
    char first_unparsed[96];
} UltAcmdDiag;

typedef struct UltAcmdScript {
    char name[96];           // "game_attackairn"
    char agent[48];          // extracted form: "fox", "fox_blaster", "common" ("" from a dump file)
    int category;            // ULT_CAT_*
    Script *script;          // core IR (name points at `name`)
} UltAcmdScript;

typedef struct UltAcmdFile {
    u32 n;
    UltAcmdScript *s;
} UltAcmdFile;

// Translate every function in a dump file's text. consts may be NULL.
// The first two floats of a vector argument (an ULT_ARG_EXPR made from a Vector2f / Vector3f literal), by its CRC; false when it is not one.
bool ult_acmd_vec(u32 crc, f32 *x, f32 *y);
bool ult_acmd_translate(const char *text, const UltConsts *consts, UltAcmdFile *out, UltAcmdDiag *diag);
// Translate an extracted file (cache/ultimate/acmd/<module>.acmd, written by
// tools/ultimate_acmd_extract.py from the game's own lua2cpp module): every script of every agent.
// The IR is the same as ult_acmd_translate's for the same script, so the two can be compared:
//   frame F / wait F                 SOP_WAIT_ABS F-1 / SOP_WAIT_REL F
//   call wait_loop_clear|_sync_mot   SOP_WAIT_LOOP
//   call NAME ARGS                   SOP_GAME <class>; a result used later is bound first by an
//                                    ULT_SOP_LOCAL op, and used as ULT_ARG_LOCAL
//   call X + jmp_if (not (r X)) T    one IF op, a2 = T (SOP_IF_EXEC, a0 = T, for is_excute): the
//                                    dump's `if X(...) {`; compare forms fold the same way
//   call execute self f:N            SOP_EXEC_AT N-1
//   jmp_if C T / goto T              SOP_IF_LOCAL (or a game IF) on a local / SOP_GOTO; out of a
//                                    loop: SOP_LOOP_BREAK
//   loop N / endloop / break         SOP_LOOP_BEGIN N / SOP_LOOP_END / SOP_LOOP_BREAK
//   common NAME                      that lua2cpp_common script inlined, when common_text (the
//                                    extracted common.acmd) has it; else ULT_SOP_COMMON
//   callscript NAME                  that script of the same agent, inlined
// common_text may be NULL (acmdcmp passes NULL: the dump writes the calls, not their bodies).
bool ult_acmd_translate_ext(const char *text, const char *common_text, const UltConsts *consts, UltAcmdFile *out,
                            UltAcmdDiag *diag);
// The script of agent (NULL: any) named name.
const UltAcmdScript *ult_acmd_find_agent(const UltAcmdFile *f, const char *agent, const char *name);
void ult_acmd_file_free(UltAcmdFile *f);
const UltAcmdScript *ult_acmd_find(const UltAcmdFile *f, const char *name);

const char *ult_sop_name(u32 op);
// Class of a call by name (the table in ult_acmd.c).
u32 ult_acmd_class(const char *call);
// Print the IR; names resolves call CRCs back to names seen while translating (may be NULL).
void ult_acmd_dump(FILE *o, const Script *s, const UltLabels *names);
// The call names seen by every translation so far, keyed by their CRC-32 as a hash40 of length 0
// (so ult_label works on them). Owned by the module.
const UltLabels *ult_acmd_names(void);
