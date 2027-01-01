// brawl_script.h — Brawl move scripts ("PSA" / AnimCmd events) as core scripts (ARCHITECTURE §2.5).
//
// Format (tier 3: brawllib_rs src/script.rs, script_ast/, script_runner.rs; BrawlCrate MoveDefNode
// event dictionary; PSA-Compressor Events.txt; claims brawl.fmt.psa.*): a script is a list of 8-byte
// events {u8 module, u8 code, u8 argc, u8 unk, u32 args} ended by an all-zero word; `args` points
// at argc 8-byte {s32 type, s32 value} pairs. Types: 0 value, 1 scalar (value / 60000), 2 pointer
// (a script offset, relocated by the archive's lookup table, or an external call), 3 bool, 4 file,
// 5 variable (mem << 28 | type << 24 | index; mem 0 IC, 1 LA, 2 RA; type 0 int, 1 float, 2 bit),
// 6 requirement (bit 31 = NOT, low 16 bits = id). An event with module 0 and code 0 ends the script
// (vanilla ends are all-zero words; edited files leave argc/unk bytes set). Its length is fixed (8 bytes); "correct length"
// means argc matches the dictionary entry for (module, code) and the arguments lie in the archive.
//
// Translation (brawl_script_translate) turns one script and everything it reaches (subroutines,
// gotos, thread bodies, external calls into Fighter.pac) into IR, following melee_script's style:
//
//   Brawl                                 IR
//   0000xxxx end                          SOP_RETURN (a called script ending returns to its caller;
//                                         with nothing to return to the thread stops, like SOP_END)
//   00 01 synchronous timer n             SOP_WAIT_REL n        (n = scalar frames)
//   00 02 asynchronous timer n            SOP_WAIT_ABS n        (00 02 with no argument: nothing)
//   00 04 set loop n / 00 05 exec loop    SOP_LOOP_BEGIN n (-1 -> 0 = forever) / SOP_LOOP_END
//   00 07 subroutine / 00 08 return       SOP_CALL / SOP_RETURN (external calls resolved by name in
//   00 09 goto                            SOP_GOTO               Fighter.pac and translated inline)
//   00 06 loop break                      SOP_LOOP_BREAK (to just after the loop's SOP_LOOP_END)
//   00 03 frame clear                     SOP_CLOCK_CLEAR (the script's clock restarts at 0)
//   00 18 break                           SOP_GOTO past the innermost Switch's End Switch, or
//                                         SOP_LOOP_BREAK when the innermost block is a loop
//   01 01 loop rest                       SOP_GAME BRAWL_SOP_REST then SOP_YIELD (see BRAWL_SOP_REST)
//   If / And / Or / Case                  SOP_GAME BRAWL_SOP_* with a resolved branch target (below)
//   gameplay events                       SOP_GAME BRAWL_SOP_<kind>
//   cosmetic events (sound, effects,      SOP_GAME BRAWL_SOP_COSMETIC
//   camera, colour, rumble, voice, model
//   visibility, aesthetic wind)
//
// Every SOP_GAME op has the same argument layout:
//   a0 BRAWL_SOP_*, a1 the raw event word (module << 24 | code << 16 | argc << 8 | unk),
//   a2 branch target (IR word index; BRAWL_NO_TARGET when the op doesn't branch), then argc pairs
//   (type, value) as stored, except pointer arguments, whose value is the IR word index of the
//   translated target (BRAWL_NO_TARGET if it could not be resolved).
//
// If/And/Or/Else (brawllib_rs script_runner.rs, the only executable model of them): If starts a
// block; an And (anywhere in the block, at the block's own level) that fails disables the rest of
// the branch; an Or met while the branch is disabled re-enables it when true (an Or met while
// executing does nothing); Else runs iff the then-branch ended disabled; Else If = Else + a nested
// If closed by the same End If. They are translated into branches: IF/AND/OR ops branch to a2 when
// their requirement is false; a2 is the next Or check at the same level, else the branch's end.
// An Or reached by falling through is jumped over (SOP_GOTO) so it stays a no-op. The game module
// takes a branch by returning a2 from GameModule.script_flow (sm_script.h SM_SOP_NEXT).
#pragma once
#include <stdio.h>

#include "brawl_inject.h"
#include "brawl_moveset.h"
#include "sm_script.h"

#define BRAWL_NO_TARGET 0xFFFFFFFFu

// The ops that carry their event's source in a2 (they never branch, so a2 is free): the event's byte offset in the
// archive it was read from, divided by 8 (BRAWL_SRC_SLOT bits), and BRAWL_SRC_COMMON when that archive is Fighter.pac.
// It names the parameters in the event's literal arguments (sm_param.h "move-level parameters"); BRAWL_NO_TARGET: none.
#define BRAWL_SRC_SLOT 0x3FFFFFu
#define BRAWL_SRC_COMMON 0x400000u

enum {
    BRAWL_SOP_COSMETIC = 0,       // 0A sound, 0B model changer, 11 effects, 14 aesthetic wind, 1A camera,
                                  // 21 colour overlay, 07 07/0B rumble, 0C voice clips
    BRAWL_SOP_OTHER = 1,          // a gameplay-module event not given its own op yet (raw)
    // --- control flow (branching: a2, taken by returning it from GameModule.script_flow) ---
    BRAWL_SOP_IF = 2,             // 00 0A: branch to a2 if the requirement (+ args) is false
    BRAWL_SOP_AND = 3,            // 00 0B
    BRAWL_SOP_OR = 4,             // 00 0C (only reached by branches; see above)
    BRAWL_SOP_SWITCH = 5,         // 00 10 (raw; a2 unused)
    BRAWL_SOP_CASE = 6,           // 00 11: a2 = next case / default / end switch
    BRAWL_SOP_DEFAULT = 7,        // 00 12
    BRAWL_SOP_END_SWITCH = 8,     // 00 13
    BRAWL_SOP_WAIT_VAR = 9,       // 00 01 / 00 02 whose frame count is a variable (raw)
    // --- threads (0D) ---
    BRAWL_SOP_THREAD = 10,        // 0D 00 concurrent infinite loop / 0D 05 independent subroutine:
                                  // arg 1 is the body (word index); 0D 01/06 remove, 0D 07 thread type
    // --- action / interrupt control (02, 64) ---
    BRAWL_SOP_INTERRUPT = 11,     // 02 xx: create (00/01), add requirement (04/05), enable (06),
                                  // disable (08), toggle (09), group enable/disable/clear (0A/0B/0C)
    BRAWL_SOP_IASA = 12,          // 64 00 allow interrupts / 64 01 disallow
    // --- motion (04) ---
    BRAWL_SOP_MOTION = 13,        // 04 00 change subaction, 04 06 set frame, 04 07 frame speed,
                                  // 04 14 set frame + timer, ...
    BRAWL_SOP_POSTURE = 14,       // 05 xx (05 00 reverse direction)
    // --- collision (06) ---
    BRAWL_SOP_HITBOX = 15,        // 06 00 offensive collision, 06 15 special, 06 2B thrown
    BRAWL_SOP_HITBOX_MOD = 16,    // 06 01 damage, 06 02 size, 06 03 remove, 06 04 remove all,
                                  // 06 14 add damage, 06 1B move
    BRAWL_SOP_GRAB = 17,          // 06 0A catch box, 06 0C/0D remove, 06 0E throw spec, 06 0F throw
    BRAWL_SOP_HURTBOX = 18,       // 06 05 all, 06 06 reset, 06 08 per bone
    BRAWL_SOP_COLLISION = 19,     // other 06 xx (06 17 defensive collision, ...)
    // --- movement ---
    BRAWL_SOP_KINETIC = 20,       // 0E xx: 00 air/ground, 01 add velocity, 02 reset vertical,
                                  // 06/07 disable movement, 08 set velocity; 17 00 normalize physics
    BRAWL_SOP_GROUND = 21,        // 08 xx (08 00 edge slide)
    BRAWL_SOP_SLOPE = 22,         // 18 xx slope contour
    BRAWL_SOP_CONTROLLER = 23,    // 07 00..06 (buffer clear etc.)
    BRAWL_SOP_FIGHTER = 24,       // 0C xx other than voice (0C 09 ledge grab, 0C 06/07 final smash...)
    BRAWL_SOP_DAMAGE = 25,        // 1E xx armor / self damage
    BRAWL_SOP_ARTICLE = 26,       // 10 xx
    BRAWL_SOP_VARIABLE = 27,      // 12 xx
    BRAWL_SOP_ITEM = 28,          // 1F xx
    BRAWL_SOP_LOOP_REST = 29,     // 01 00 / 01 02, the "loop rest for Goto" events that close
                                  // looping-animation scripts before "Goto start". Unverified (claim
                                  // brawl.psa.loop-rest-goto): most likely "wait for the animation to loop"
    BRAWL_SOP_RAM_REF = 30,       // 00 07 / 00 09 whose target is a console-RAM address (a script a code patch
                                  // injects; never in Brawl's own files); args raw
    BRAWL_SOP_REST = 31,          // 01 01 Loop Rest, followed by a SOP_YIELD; a2 = past the yield. The
                                  // module branches over the yield when the thread already waited since
                                  // the last rest (claim brawl.psa.loop-rest: the Wait loop restarts its
                                  // animation on the tick it ends)
    BRAWL_SOP_COUNT
};

// Whether an op's a2 holds the event's source (above): the ops whose events carry tunable literals, none of which branch.
static inline bool brawl_sop_has_src(u32 op)
{
    switch (op) {
    case BRAWL_SOP_HITBOX: case BRAWL_SOP_HITBOX_MOD: case BRAWL_SOP_GRAB: case BRAWL_SOP_MOTION: case BRAWL_SOP_KINETIC:
    case BRAWL_SOP_ARTICLE: case BRAWL_SOP_DAMAGE: case BRAWL_SOP_ITEM:
        return true;
    default:
        return false;
    }
}

// The arguments of an event that are values a player could tune (sm_param.h "move-level parameters"): by event
// (module << 8 | code) and argument position, BRAWL_MA_PLAIN (a value or scalar), BRAWL_MA_PACKED (two signed 16-bit
// halves in one word: two parameters) or BRAWL_MA_NONE.
enum { BRAWL_MA_NONE, BRAWL_MA_PLAIN, BRAWL_MA_PACKED };
u8 brawl_move_arg_kind(u32 fc, u32 i);

typedef struct BrawlScriptDiag {
    u32 commands;
    u32 unknown;             // (module, code, argc) not in the dictionary
    u32 argc_mismatch;       // (module, code) known with a different argc
    u32 bad_args;            // argument block outside the archive, or a type > 6
    u32 bad_ptrs;            // pointer arguments / targets that resolve nowhere
    u32 null_targets;        // pointer 0 or -1: a goto stops the thread, a call is skipped
    u32 ram_refs;            // pointers into console RAM (code-injected scripts)
    u32 external_calls;      // calls resolved into Fighter.pac
    u32 external_unresolved;
    u32 unterminated;        // ran past the archive without an end
    u32 and_or_late;         // And/Or not directly after their If (brawllib's leaky semantics apply)
    u32 unbalanced;          // Else/End If/Case/End Switch/Exec Loop without their opener
    u32 open_at_end;         // Loops/Ifs/Switches still open at the script's end (it stops there)
    u32 fade;                // PSA filler words (FADEF00D / FADE0D8A) skipped
    u32 op_count[BRAWL_SOP_COUNT];
    DataAddr first_bad_at;
    u32 first_bad_event;
} BrawlScriptDiag;

// Unknown-event tally shared across calls (e.g. across all fighters).
typedef struct BrawlUnknownTally {
    u32 n;
    struct { u32 event, count; char where[64]; } e[512];
} BrawlUnknownTally;

typedef struct BrawlScriptCtx {
    const DataArena *a;
    const BrawlMoveset *ms;       // the archive the script lives in
    const BrawlMoveset *common;   // Fighter.pac's archive (external calls), may be NULL
    BrawlUnknownTally *tally;     // may be NULL
    const char *where;            // label for the tally ("fox sub 0x14 main")
    u32 tally_ops;                // also tally known events translated to these ops (bit = BRAWL_SOP_*)
    const BrawlInject *mod;       // installed mod's injected Wii memory (NULL without one)
} BrawlScriptCtx;

// Translate the script at `entry` (arena address). 0 gives NULL. Never fails on bad data: it ends
// the stream and counts the problem in diag. The name is kept by pointer.
const Script *brawl_script_translate(const BrawlScriptCtx *ctx, DataAddr entry, const char *name, BrawlScriptDiag *diag);
void brawl_script_free(const Script *s);

// Dictionary lookups (gen/brawl_data.h): the entry for a full event word (argc included), or for
// (module, code) with any argc; NULL if none.
const char *brawl_event_name(u32 event);
bool brawl_event_known(u32 event, bool *argc_ok);
const char *brawl_sop_name(u32 op);
void brawl_script_dump(FILE *out, const Script *s);
