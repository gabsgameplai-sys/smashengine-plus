// sm4sh_msc_fx.h — the status code's effect requests (the MSC's sys 0x1C, EffectModule) as presentation events (sm4sh_msc_fx.c).
//
// The event (SimEvent.kind S4_EV_CODE_FX, the entity the one whose script asked; sm4sh_vfx.h plays it as S4VFX_EV_CODE):
//   args[0] S4CODE_*; for PLACE / FOLLOW: [1] the effect id, [2] the joint (S4CODE_JOINT_WORLD: a world point), [3..5] the offset,
//   [6..8] the rotation in degrees, [9] the size, [10] S4CODE_FL_*, [11] the handle the native answered;
//   for OFF_KIND: [1] the effect id, [10] S4CODE_FL_KILL; for HANDLE_OFF: [1] the handle, [10] S4CODE_FL_KILL;
//   for HANDLE_SET: [1] the handle, [3..5] a new offset, [6..8] a new rotation (degrees), [9] a new size, [10] which (S4CODE_SET_*).
#pragma once
#include "sm4sh_msc.h"

enum { S4_EV_CODE_FX = 0x7E63 };
enum { S4CODE_PLACE = 0, S4CODE_FOLLOW = 1, S4CODE_OFF_KIND = 2, S4CODE_HANDLE_OFF = 16, S4CODE_HANDLE_SET = 17 };
enum { S4CODE_JOINT_WORLD = -1 };
// S4CODE_FL_BANK_ID (PLACE / FOLLOW): the effect is in the bank of the fighter kind the id names ((id >> 16) & 0xFF), not the requester's
// (Bayonetta's Witch Time effects on the fighter it slows: sm4sh_slow.c). S4CODE_FL_WORLD_AXES (FOLLOW): on the joint's place with the
// world's axes (Witch Time's clock stands upright on a leaning attacker: the FX sweep's frames, claim sm4sh.bayonetta.witch-time-fx)
enum { S4CODE_FL_JOINT_FRAME = 1, S4CODE_FL_TERMINATE = 2, S4CODE_FL_KILL = 4, S4CODE_FL_BANK_ID = 8, S4CODE_FL_WORLD_AXES = 16,
       S4CODE_FL_LOOP = 32 };   // (PLACE / FOLLOW: its model runs again until the effect is ended: Witch Time's 61-frame clock through a 180-tick slow)
// S4CODE_FL_SPAN (PLACE / FOLLOW, with a model): its animation runs once over the ticks in [10] >> S4CODE_SPAN_SHIFT (at most 0xFFFF), at
// its frames / that rate: Witch Time's clock, whose hand turns once over the slow it shows (claim sm4sh.bayonetta.witch-time-clock-turn)
enum { S4CODE_FL_SPAN = 64, S4CODE_SPAN_SHIFT = 16 };
// A request's handle with this bit (S4CODE_H_OTHER) is one the requester asked for another body (a fighter of another game that has no
// Smash 4 joints: Witch Time's effects on the fighter it slowed, sm4sh_slow.c): the requester's own kind kills (OFF_KIND) leave it, its
// handle alone ends it. Apart from sm4sh_code_fx_handle's 0x02000000 range.
enum { S4CODE_H_OTHER = 0x04000000u };
enum { S4CODE_SET_POS = 1, S4CODE_SET_ROT = 2, S4CODE_SET_SIZE = 4 };

// The handle a request native answers for a request made on `tick` by entity `ent` (never 0). The effects layer finds the request's
// instances by it (the tick and the entity), so it needs no state: two requests of one entity in one tick share it.
static inline u32 sm4sh_code_fx_handle(u32 tick, s32 ent) { return 0x02000000u | (tick & 0x7FFFFu) << 5 | ((u32)ent & 0x1Fu); }

// One sys 0x1C call (`a` from its selector on): emits the request it makes, if any. *answer: the handle a request answers (0: the
// call is not a request; the native's other answers are sm4sh_msc_sys's).
void sm4sh_msc_fx(Sm4shMscCtx *c, const u32 *a, u32 n, u32 *answer);
