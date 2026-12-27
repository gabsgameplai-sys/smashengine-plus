// ssb64_tune.h — lab-mode parameter commits for SSB64: the fighters' attributes and the hit values of moves, weapons and
// throws (research/ui/modes_and_transitions.md "Balance config and lab mode"; the model is melee_tune.c).
//
// Two key spaces (sm_param.h), owner = the fighter's nFTKind or SM_PARAM_OWNER_ALL:
//   SM_PK_SSB64_ATTR  index = a byte offset in FTAttributes (the fighter's physics, timing, jumps, weight, item handling).
//   SM_PK_SSB64_MOVE  index = SSB64_MOVE_FILE / SSB64_MOVE_WEAPON: one argument of
//       - a motion-script event (MakeAttackColl / MakeAttackCollScaled, SetAttackCollOffset / Damage / Size): the event's
//         byte offset in the fighter's MainMotion file (the file never changes, so it names the event on every machine)
//         and the argument's slot (damage, size, offsets, angle, knockback growth / weight-set / base, shield damage);
//       - a throw's FTThrowHitDesc (damage, angle, knockback growth / weight-set / base), by the desc's offset in that file;
//       - a weapon's or fighter-made item's attack (WPAttributes / ITAttributes): the weapon kind and the slot.
//
// Reads go through accessors, never a copy kept: ssb64_attr() (every FTAttributes read) hands back a patched copy of the
// block while a commit or the match's pack names this fighter, ssb64_move_arg() for each hitbox event as it runs,
// ssb64_throw_desc() for each throw read, ssb64_wp_arg() when a weapon is made. Each is derived from the World's
// commit table (and the match's static pack) alone, so a rollback that restores the table restores what the reads see,
// and the game's data is never written. With nothing committed and no pack each is one branch and the data itself.
//
// When an edit takes effect: attributes on the tick it commits, except the body (size, collision diamond, ledge reach)
// which a fighter takes when it is made (a pack applies; a mid-match edit reaches the next fighter made). A hitbox
// event, a throw: the next time the event runs / the throw is read; a hitbox already out keeps its values until its
// move ends. A weapon: the weapon made after the commit (one in flight keeps its values).
//
// Not covered, deliberately: hitlag and SDI multipliers (SSB64 has no per-hitbox ones: the shared formulas are in
// sm_params.def), the damage collisions (hurtboxes: built once at match start from the data), an element or sound kind
// (categorical), and a hit the engine computes from constants rather than reading from a script.
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "sm_param.h"
#include "sm_world.h"

// A tunable FTAttributes field's storage.
enum { SSB64_AK_F32, SSB64_AK_S32, SSB64_AK_U16 };

// A move argument's slot.
enum {
    SSB64_MV_DAMAGE, SSB64_MV_SIZE, SSB64_MV_X, SSB64_MV_Y, SSB64_MV_Z, SSB64_MV_ANGLE, SSB64_MV_KBG, SSB64_MV_KBW, SSB64_MV_KBB,
    SSB64_MV_SHIELD,                                                  // 0..9: a hitbox event (a weapon's first attack position too)
    SSB64_MV_X1, SSB64_MV_Y1, SSB64_MV_Z1,                            // a weapon's second attack position
    SSB64_MV_TH_DAMAGE = 16, SSB64_MV_TH_ANGLE, SSB64_MV_TH_KBG, SSB64_MV_TH_KBW, SSB64_MV_TH_KBB,   // a throw's FTThrowHitDesc
    SSB64_MV_SLOTS = 21,
};

// The key's index: a script event or throw desc at `off` bytes in the MainMotion file (word aligned, below 1 MB), or a weapon.
#define SSB64_MOVE_WP_FLAG (1u << 23)
#define SSB64_MOVE_FILE(off, slot) (((u32)(off) >> 2) << 5 | ((u32)(slot) & 31u))
#define SSB64_MOVE_WEAPON(kind, slot) (SSB64_MOVE_WP_FLAG | ((u32)(kind) & 0xFFu) << 5 | ((u32)(slot) & 31u))
#define SSB64_MOVE_NO_OFFSET 0xFFFFFFFFu   // an event whose file offset the translator could not give (not tunable)

void ssb64_tune_register(void);   // the key spaces for sm_param_commit; idempotent

// --- the accessors ---
// FTAttributes of fighter e: its data block, or while a commit / the pack names its kind a patched copy (one block per
// entity, rewritten identically on every read, so a pointer held across another fighter's read stays valid).
const u8 *ssb64_attr_patched(const World *w, const Entity *e, const u8 *base);
// The same, noting the field `field` (a generator name: "walk_speed_mul") for the recorder. ATTR's route while it is on.
const u8 *ssb64_attr_noted(const World *w, const Entity *e, const char *field);
// A hitbox event's argument: `off` the event's file offset (SSB64_MOVE_NO_OFFSET: untunable), `base` the data's value.
s32 ssb64_move_arg(const World *w, const Entity *e, u32 off, u32 slot, s32 base);
// A throw's FTThrowHitDesc at `desc` (an arena address): the data, or a patched copy. `thrower` made the throw.
const u8 *ssb64_throw_desc(const World *w, const Entity *thrower, u32 desc);
// A weapon's attack argument at the moment it is made by `owner`.
s32 ssb64_wp_arg(const World *w, const Entity *owner, u32 wkind, u32 slot, s32 base);
// Anything to apply or record: a commit, a pack, or the recorder on (the guard of the paths that rebuild values).
bool ssb64_tune_active(const World *w);
// The data's value of a weapon's attack slot for fighter `owner` (ssb64_weapon.c); false when it makes no such weapon.
bool ssb64_wp_shipped(const World *w, const Entity *owner, u32 wkind, u32 slot, s32 *out);

// --- the browser's view (lab panel; presentation only) ---
u32 ssb64_attr_tunable_count(void);
bool ssb64_attr_tunable(u32 i, const char **name, u32 *offset, u8 *kind, bool *at_spawn);
f32 ssb64_attr_read(const u8 *block, u32 offset, u8 kind);
bool ssb64_fighter_info(const World *w, const Entity *e, u32 *kind, const char **name);
const u8 *ssb64_attr_shipped(const World *w, const Entity *e);   // the data's block
const u8 *ssb64_attr_now(const World *w, const Entity *e);       // what the sim reads now

typedef struct Ssb64MoveBox {
    u32 off;               // the event's (or throw desc's) file offset
    u8 op;                 // the motion event (3, 4, 7, 8, 9) or 12 (a throw)
    bool has[SSB64_MV_SLOTS];
    s32 base[SSB64_MV_SLOTS];   // the data's value of each slot
} Ssb64MoveBox;
u32 ssb64_move_count(const World *w, const Entity *e);   // motions
const char *ssb64_move_name(const World *w, const Entity *e, u32 motion);
u32 ssb64_move_boxes(const World *w, const Entity *e, u32 motion, Ssb64MoveBox *out, u32 cap);
const char *ssb64_move_slot_name(u32 slot);

// The slider range of a move argument around its shipped value (within the slot's limits).
void ssb64_int_range(s32 shipped, u32 slot, s32 *lo, s32 *hi);
// The editor range and shipped value of a Recent-list key (a lab key of either space) for a fighter kind present in `w`.
bool ssb64_tune_range(const World *w, u32 key, u32 owner, f32 *lo, f32 *hi, f32 *ship, bool *whole);
