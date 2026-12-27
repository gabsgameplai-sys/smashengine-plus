// melee_script.h — Melee subaction (action) scripts as core scripts (ARCHITECTURE §2.5).
//
// A fighter action's script is Fighter_WaitAnimData.xC in Pl<Xx>.dat: big-endian 32-bit words,
// opcode in the top 6 bits (ref: melee src/melee/lb/lbcommand.c:Command_Execute for 0x00-0x09,
// src/melee/ft/ftaction.c:ftAction_803C06E8 for fighter ops 0x0A-0x3A; research/survey/melee.md §D).
// melee_script_translate turns one script, and every subroutine/goto target it reaches, into IR:
//
//   Melee                          IR
//   00 end                         SOP_END
//   01 synchronous timer n         SOP_WAIT_REL n
//   02 asynchronous timer n        SOP_WAIT_ABS n
//   03 set loop n / 04 exec loop   SOP_LOOP_BEGIN n (0 = forever, as in the game) / SOP_LOOP_END
//   05 subroutine / 06 return      SOP_CALL / SOP_RETURN
//   07 goto                        SOP_GOTO
//   08 wait for animation end      SOP_WAIT_LOOP, a0 = 1 ("yield first"; see melee_script.c)
//   13 set cmd_vars[i] = v         SOP_SET_FLAG i v 0 (the game applies it while fast-forwarding)
//   gameplay ops                   SOP_GAME MELEE_SOP_* with decoded arguments (below)
//   cosmetic ops                   SOP_GAME MELEE_SOP_COSMETIC with the command's raw words
//
// Cosmetic ops are kept, not dropped: Melee's GFX spawns (0A), random SFX (26) and the smash voice
// (12) draw from the one global LCG that gameplay also uses (survey §M), so a game module that
// reproduces the RNG stream needs to see them. The Melee module ignores the rest.
//
// Argument conventions: integers exactly as the command stores them, sign-extended where the
// decomp's field is signed. Fields marked /256 are fixed point; the game converts them with
// `0.003906f * raw` (not exactly 1/256), which the module should reproduce.
//
// Running: start a thread with script_start(th, s, 0.0F, anim_start, ff) (Melee's entry timer is
// -anim_start, not SSB64's rate - anim_start) and step it on the entry frame too; pass the game's
// frame_count (cur_anim_frame + fp->x898_unk) as anim_frame. Details in melee_script.c.
#pragma once
#include <stdbool.h>
#include <stdio.h>

#include "sm_data.h"
#include "sm_script.h"

// SOP_GAME op ids for Melee (a0). Arguments follow in the listed order.
enum {
    // raw words of one cosmetic command (opcode in a1's top 6 bits): 09 0A 11 12 1F 20 21 26 27 28
    // 2B 2C 2E 2F 30 31 32 35 36 37 39 3A
    MELEE_SOP_COSMETIC = 0,
    // 0B create hitbox (ftAction_8007121C). id, group, bone, common_bone, damage, size/256,
    // off_x/256, off_y/256, off_z/256 (signed; into HitCapsule.b_offset x,y,z; the decomp's struct
    // calls x "z_offset" and z "x_offset"), angle, kbg, wkb, bkb, element, shield_damage (signed),
    // sfx_severity, sfx_kind, hit_ground, hit_air, hit_items (x43_b0), if_thrown (hitbox is skipped
    // unless fp->x1064_thrownHitbox has an owner), ignore_scale (x43_b1), clank (x40_b0),
    // rebound (x40_b1), grabbed_only, w0_grabbed_bit, and last (argument 26) the command's own address (DataAddr), which names the
    // command for the lab mode's move parameters (melee_game.h; 0C and 0D carry it as their third argument).
    // grabbed_only is what the game stores in hit_grabbed_victim_only: bit 12 of the word AFTER the
    // command (the handler reads create_hitbox_5.x1_b4 after advancing five words). w0_grabbed_bit
    // is the same bit of the command's own first word, which the fighter handler never reads.
    // A new group, or a disabled slot, resets the hitbox's victim list.
    MELEE_SOP_HITBOX = 1,
    MELEE_SOP_HITBOX_DAMAGE = 2,    // 0C: id, damage
    MELEE_SOP_HITBOX_SIZE = 3,      // 0D: id, size/256
    MELEE_SOP_HITBOX_FLAG = 4,      // 0E: id, which (0 = x42_b5, gates hitting fighters and items;
                                    //     1 = x42_b7, read by item collision), value
    MELEE_SOP_HITBOX_REMOVE = 5,    // 0F: id
    MELEE_SOP_HITBOX_CLEAR = 6,     // 10: (none)
    // 14/15/16/18: set fp->throw_flags bit `bit` (0..4). record_timer = 1 (op 14, bit 3) also stores
    // the script timer in fp->cmd_timer (item-throw release sub-frame, ftCo_ItemThrow.c).
    // 14 with an index other than 0/1 does nothing and is emitted with bit = -1.
    MELEE_SOP_THROW_FLAG = 7,       // bit (signed), record_timer
    MELEE_SOP_IASA = 8,             // 17: fp->allow_interrupt = 1
    MELEE_SOP_GROUND_AIR = 9,       // 19: state (0 ground, 1 air with jumps = 1, 2 air all jumps used)
    MELEE_SOP_BODY_STATE = 10,      // 1A: state (0 normal, 1 invincible, 2 intangible) -> fp->x1988
    MELEE_SOP_HURTBOX_ALL = 11,     // 1B: state (HurtCapsuleState) for every hurtbox
    MELEE_SOP_HURTBOX_BONE = 12,    // 1C: bone, state (one hurtbox, partial intangibility)
    MELEE_SOP_JAB_COMBO = 13,       // 1D: disabled (sets x2218_b1 if !disabled or fp->x197C)
    MELEE_SOP_JAB_RAPID = 14,       // 1E: state -> x2218_b2
    MELEE_SOP_THROW_HITBOX = 15,    // 22: idx (xDF4[idx]), damage, angle, kbg, wkb, bkb, element,
                                    //     sfx_severity, sfx_kind
    MELEE_SOP_VISIBILITY = 16,      // 23/24/25: what (0 held item, 1 article x221E_b4,
                                    //     2 fighter x221E_b5), value
    MELEE_SOP_PART_ANIM = 17,       // 29: part, anim, frame (fast-forward applies it at frame 0)
    MELEE_SOP_ITEM_ANIM_RATE = 18,  // 2A: table index, divisor (parasol item anim rate)
    MELEE_SOP_SWORD_ITEM = 19,      // 2D: mode (0 extend: frames, length/256; 1 retract: frames), a, b
    MELEE_SOP_SELF_DAMAGE = 20,     // 33: amount (signed)
    MELEE_SOP_JOINT_FLAGS = 21,     // 34: flags -> x221C_u16_y (bit 2 clear: zero part 0's rot x)
    MELEE_SOP_SMASH_CHARGE = 22,    // 38: frames, damage_rate/256, colour_anim
    // Item command scripts (ref: it/itanimlist.c it_803F22A8, opcodes 0x0A-0x19; see
    // melee_item_script_translate). 0B create hitbox (it_802790C0): id, group, bone, damage,
    // size/256, off_x/256, off_y/256, off_z/256 (signed; b_offset x y z), angle, kbg, wkb, bkb,
    // element, x40_b0 (clank), shield_damage (signed), sfx_severity, sfx_kind, x40_b2 (air),
    // x40_b3 (ground), x40_b4, then the bits x41_b4..x41_b7, x42_b0..x42_b7, x43_b0 and x138
    // (ItemHitbox) packed in one word, bit 0 = x41_b4 .. bit 12 = x43_b0, bit 13 = x138.
    MELEE_SOP_IT_HITBOX = 23,
    MELEE_SOP_IT_HITBOX_DAMAGE = 24,   // 0C (it_80279544): idx, damage (13 bits)
    MELEE_SOP_IT_HITBOX_SIZE = 25,     // 0D (it_802795EC): idx, size/256
    MELEE_SOP_IT_HITBOX_REMOVE = 26,   // 0E (it_80279680): idx
    MELEE_SOP_IT_HITBOX_CLEAR = 27,    // 0F (it_802796C4)
    MELEE_SOP_IT_CMD_VAR = 28,         // 11/12/13 (it_802796FC..80279744): which (0..2), value
    MELEE_SOP_IT_CMD_FLAG = 29,        // 14 (it_80279768): xDBC_itcmd_var4 bit 0
    MELEE_SOP_COUNT
};

// Item hitbox flag word (MELEE_SOP_IT_HITBOX's last-but-one argument), bit per HitCapsule field.
enum {
    MELEE_IHB_X41B4 = 1u << 0, MELEE_IHB_X41B5 = 1u << 1, MELEE_IHB_X41B6 = 1u << 2,
    MELEE_IHB_REFLECTABLE = 1u << 3,   // x41_b7
    MELEE_IHB_ABSORBABLE = 1u << 4,    // x42_b0
    MELEE_IHB_SHIELDABLE = 1u << 5,    // x42_b1: can hit a shield
    MELEE_IHB_FACING = 1u << 6,        // x42_b2: misses a victim facing the item's way
    MELEE_IHB_BOUNCE = 1u << 7,        // x42_b3: bounces off shields
    MELEE_IHB_X42B4 = 1u << 8,         // x42_b4: meets reflectors and absorbers
    MELEE_IHB_FIGHTERS = 1u << 9,      // x42_b5: hits fighters
    MELEE_IHB_GRABBABLE = 1u << 10,    // x42_b6: only grabbable hurtboxes
    MELEE_IHB_ITEMS = 1u << 11,        // x42_b7: hits items
    MELEE_IHB_X43B0 = 1u << 12,
    MELEE_IHB_X138 = 1u << 13,         // ItemHitbox.x138
};

// Decode statistics for one translation (accumulate across calls by passing the same struct).
typedef struct MeleeScriptDiag {
    u32 commands;                // commands decoded
    u32 op_count[64];            // by opcode
    u32 unknown_ops;             // opcode > 0x3A (the game would index past its handler table)
    u32 bad_ptrs;                // call/goto target outside the arena
    u32 null_targets;            // call/goto NULL: the game stops the script there (-> SOP_END)
    u32 overruns;                // a command runs past the end of the arena
    u32 unterminated;            // a straight-line run hit the guard without End/Return/Goto
    u32 sfx_len_mismatch;        // 11 with a behaviour the executing handler reads as 1 word (the
                                 // skip handlers always take 3)
    u32 first_bad_op;            // for the first unknown/overrun: opcode and address
    DataAddr first_bad_at;
} MeleeScriptDiag;

// Translate the script at `entry` (arena address) into IR. `entry` 0 gives NULL. The name is
// kept by pointer. Never fails on bad data: it ends the stream with SOP_END and counts it in diag.
const Script *melee_script_translate(const DataArena *a, DataAddr entry, const char *name, MeleeScriptDiag *diag);
// The same for an item command script (ItemStateDesc.xC_script): the flow commands of
// lbcommand.c and the item commands 0x0A-0x19 (it/itanimlist.c it_803F22A8); GFX, SFX and colour
// commands are kept as cosmetic.
const Script *melee_item_script_translate(const DataArena *a, DataAddr entry, const char *name, MeleeScriptDiag *diag);
void melee_script_free(const Script *s);

// Whether a SOP_GAME op (a0 = op, args = a1..) takes effect while fast-forwarding into an action
// started past frame 0. ftAction_80073354 runs the skip table ftAction_803C07AC: hitboxes, throw
// hitboxes, self-damage, smash charge, item sword and GFX/SFX/rumble/colour are skipped; throw
// flags, IASA, ground/air, body and hurtbox state, jab flags, visibility, item anim rate and joint
// flags are applied, as are the cosmetic model-variant (1F-21), texture-anim (28) and flag (30, 35)
// commands; part-anim (29) is applied at frame 0 instead of its frame argument.
bool melee_sop_runs_in_ff(u32 op, const u32 *args);

const char *melee_sop_name(u32 op);          // "HITBOX", ...
const char *melee_cmd_name(u32 opcode);      // Melee command name for opcode 0x00..0x3A
// Print a translated script, one IR instruction per line with op names and named arguments.
void melee_script_dump(FILE *out, const Script *s);
// Print one instruction at word index pc (no newline); returns the next pc.
u32 melee_script_dump_insn(FILE *out, const Script *s, u32 pc);
