// ult_work.h — WorkModule's variables by the game's ids, for the interpreted status code (ult_lua.c) and anything else that names a
// variable the way the game does: instance ints (0x10000000 | n), floats (0x00000000 | n), flags (0x20000000 | n); status ints
// (0x11000000 | n), floats (0x01000000 | n), flags (0x21000000 | n). The banks are the entity's POD (UltExt), so snapshots and rollback
// see them; where the engine already owns the state in a field of its own (the jump count, the stick-jump life, the jostle rate ...) the
// id is an alias onto that field. An id outside the banks is unknown: the caller stops loudly.
#pragma once
#include "ult_game.h"

bool ult_wk_get_int(const UltExt *x, u32 id, s32 *out);
void ult_wk_defaults(UltExt *x);   // a spawned fighter's starting instance variables
bool ult_wk_written(const UltExt *x, u32 id);   // an instance variable written since the spawn (aliased ones count as written)
bool ult_wk_set_int(UltExt *x, u32 id, s32 v);
// WorkModule's int64 (a hash40): an int id's 64-bit value, the low word in the int bank and the high word beside it (UltExt.si_hi / wi_hi), so an
// int64 id never touches another id's value; set_int stores the value sign-extended (claim ult.work.int64-bank)
bool ult_wk_set_int64(UltExt *x, u32 id, u64 v);
bool ult_wk_get_int64(const UltExt *x, u32 id, u64 *out);
bool ult_wk_get_float(const UltExt *x, u32 id, f32 *out);
bool ult_wk_set_float(UltExt *x, u32 id, f32 v);
bool ult_wk_get_flag(const UltExt *x, u32 id, bool *out);
bool ult_wk_set_flag(UltExt *x, u32 id, bool v);

// A status change: the status work is cleared but for what the new status's init_settings keeps (bit n of a mask keeps variable n).
void ult_wk_status_change(UltExt *x, u32 keep_flags, u32 keep_ints, u32 keep_floats);

// Transition terms (ids 0x1E000000 | n) and their groups (0x1F000000 | g; claim ult.work.term-groups). A forbidden term can't be enabled.
// enable / unable act on the group's terms; the _ex forms are the forbid kind (unable_ex forbids, enable_ex lifts the forbid).
bool ult_term_enable(UltExt *x, u32 id);
bool ult_term_unable(UltExt *x, u32 id);
bool ult_term_is(const UltExt *x, u32 id);
void ult_term_forbid(UltExt *x, u32 id, bool on);
bool ult_term_is_forbidden(const UltExt *x, u32 id);
bool ult_term_script_blocked(const UltExt *x, u32 id);   // a motion script's enable of this term does nothing (forbidden by the status itself)
bool ult_term_turned_off(const UltExt *x, u32 id);   // the status unabled it itself
enum { ULT_TG_ENABLE, ULT_TG_UNABLE, ULT_TG_CLEAR };
bool ult_term_group_op(UltExt *x, u32 group, int op, bool ex);
bool ult_term_group_is(const UltExt *x, u32 group);
bool ult_term_in_cancel_groups(u32 id, bool air);   // the term is in a group a cancel opens (ground / air)

// Which engine-owned ids are aliased, for the claims check and the tools (name, id).
typedef struct UltWkAlias { u32 id; const char *name; } UltWkAlias;

// the status work a game script's GROUND_CLIFF_CHECK_KIND_ALWAYS* command and GroundModule::select_cliff_hangdata set (ult_game.c, ult_lua_nat.c; read by ult_cliff.c)
enum { ULT_WK_CLIFF = 0x1100001F };   // (a status int no script names: bit 0 the ALWAYS kinds are on, bits 1 .. 7 the ledge box set select_cliff_hangdata picked)
// bit 8 and bits 10 .. 16: a box a game script selected, pending until the next record's start (ult_cliff.c ult_tether_frame_start)
#define ULT_CW_BOX(cw) (((cw) >> 1) & 0x7F)
#define ULT_CW_PENDING 0x100
#define ULT_CW_PBOX(cw) (((cw) >> 10) & 0x7F)
#define ULT_CW_NONE_BEFORE 0x20000   // (bit 17: the status before asked GROUND_CLIFF_CHECK_KIND_NONE in its pre: no catch in this status's first record, ult_cliff.c ult_cliff_pre_kind)
