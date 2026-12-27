// ult_tune.h — lab-mode parameter commits for Ultimate (research/ui/modes_and_transitions.md "Balance config and lab mode";
// the model is melee_tune.c).
//
// Three key spaces (sm_param.h), owner = the fighter's kind (FIGHTER_KIND_*, or SM_PARAM_OWNER_ALL):
//
//   SM_PK_ULT_FP    a fighter_param_table value (walk / dash / jump / gravity / weight ...). The index is the value's position in
//                   kFp (ult_tune.c), an allow-list of the physics and timing values: never reordered, entries only appended.
//                   Each has its own range and is a float or a whole number.
//   SM_PK_ULT_VL    a value of the fighter's own vl.prc (param_special_n's speeds, a projectile's life ...), the numbers WorkModule::
//                   get_param_float / int reads with a group hash. The index is a 24-bit fold of ult_vl_key(group, name) (a list's
//                   row k is the group's own hash mixed with k, ult_vl_row). Any index is accepted (a key nothing reads changes
//                   nothing); the value is clamped to +-1000 (the panel offers ranges around the shipped value).
//   SM_PK_ULT_MOVE  an argument of a move script's macros::ATTACK (damage, angle, knockback, size, offsets, hitlag and SDI
//                   multipliers, shield damage; a throw's ATTACK_ABS: damage, angle, knockback): index = (the event's ordinal in the fighter's list) << 4 | slot (ULT_MV_*). The
//                   ordinal counts the ATTACK events of every game script the fighter's motions and weapons run, in the order of
//                   (script name, script id, position); the same event run by several moves is one parameter.
//
// Every read goes through one accessor per kind (ult_tune_fp / _vl / _move): it hands back the data's value unless the World's
// commit table (or the match's pack) holds one for that key, so the data is never written and a restored World table restores
// what every read sees. With neither, an accessor is two compares and returns its argument untouched.
#pragma once
#include "ult_game.h"

// ATTACK's tunable arguments, in the key's slot order.
enum {
    ULT_MV_DAMAGE, ULT_MV_ANGLE, ULT_MV_KBG, ULT_MV_WKB, ULT_MV_BKB, ULT_MV_SIZE, ULT_MV_X, ULT_MV_Y, ULT_MV_Z, ULT_MV_X2, ULT_MV_Y2, ULT_MV_Z2,
    ULT_MV_HITLAG, ULT_MV_SDI, ULT_MV_SHIELD, ULT_MV_TRIP, ULT_MV_SLOTS
};

void ult_tune_register(void);
void ult_tune_action(const World *w, const Entity *e, s32 status);   // the recorder's "fighter entered this status" (lab mode's grouped list); off unless the panel records
void ult_tune_free(UltChar *c);   // the char's event table (char_free)   // the key spaces for sm_param_commit; idempotent (the loader calls it with the first fighter)

// --- the accessors (sim) ---
// A fighter_param value: `hash` is the name's hash40, `v` what the table holds. `c` is the char whose table it came from (Kirby's
// donor, not always the entity's own); `e` gives the lab recorder its player and action.
f32 ult_tune_fp(const World *w, const Entity *e, const UltChar *c, u64 hash, f32 v);
// A vl.prc value: `key` is ult_vl_key (with the row's group hash for a row) of the entry, `v` what the table holds.
f32 ult_tune_vl(const World *w, const Entity *e, const UltChar *c, u64 key, f32 v);
// An argument of the ATTACK event whose arguments start at `args` (the pointer the script's op hands to its handler): `base` is
// the script's literal.
f32 ult_tune_move(const World *w, const Entity *e, const u32 *args, u32 slot, f32 base);
// vl.prc entries as the loader builds them: remembers the group / row / name behind each key for names (the registry is
// presentation: never read by a step).
void ult_tune_vl_note(u64 group, u32 row, u64 name, u64 key);

// --- names and browsing (presentation) ---
bool ult_tune_fighter_info(const World *w, const Entity *e, u32 *kind, const char **name);   // false for a non-Ultimate entity
u32 ult_tune_fp_count(void);
bool ult_tune_fp_info(u32 i, const char **name, bool *whole, f32 *lo, f32 *hi);
f32 ult_tune_fp_shipped(const World *w, const Entity *e, u32 i);   // the table's value (0 when this fighter has none)
f32 ult_tune_fp_now(const World *w, const Entity *e, u32 i);       // with the commits and pack applied
bool ult_tune_fp_has(const World *w, const Entity *e, u32 i);
u32 ult_tune_vl_count(const World *w, const Entity *e);
bool ult_tune_vl_entry(const World *w, const Entity *e, u32 i, char *name, size_t cap, u32 *index, f32 *shipped, f32 *now);
u32 ult_tune_ev_count(const World *w, const Entity *e);
typedef struct UltTuneEv {
    const char *script;       // the script's name as the module holds it ("0x<hash40>" when it has none)
    char label[80];           // the same with the label list's text when it has one ("game_attack11")
    u32 pc;                   // the event's position in it (words)
    u32 hitbox;               // ATTACK's id
    bool abs;                 // an ATTACK_ABS (a throw's hit): only damage, angle and the three knockback slots
    u8 has[ULT_MV_SLOTS];     // the slot is a literal number in the script (a variable's cannot be shown)
    f32 base[ULT_MV_SLOTS];
} UltTuneEv;
bool ult_tune_ev_info(const World *w, const Entity *e, u32 ordinal, UltTuneEv *out);
f32 ult_tune_ev_now(const World *w, const Entity *e, u32 ordinal, u32 slot);
const char *ult_tune_mv_name(u32 slot);
bool ult_tune_mv_range(u32 slot, f32 *lo, f32 *hi, bool *whole);
// The shipped value of a recorded parameter (the Recent list's default column): the fighter of that kind in the match, the key space and index.
bool ult_tune_shipped(const World *w, u32 kind, u32 space, u32 index, f32 *out);
// The commit key of a fighter_param entry / a move slot / a vl entry.
u32 ult_tune_fp_key(u32 i);
u32 ult_tune_move_key(u32 ordinal, u32 slot);
u32 ult_tune_vl_key(u32 index);
