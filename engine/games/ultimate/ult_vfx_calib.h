// ult_vfx_calib.h — weapon model calibration. Presentation only.
//
// Several Ultimate weapons are not simulated yet (the sim keeps them at their spawn: the scenarios ignore `items.*.pos` while state is 0), so their
// models cannot be compared with the game's frames at the game's places. SM_W33B_PIN=FILE ("TICK X Y Z" per line, the game trace's tick is
// the world tick it applies to) puts every weapon model's root at the recorded place for that tick, so pose, size and rotation can be
// judged by eye. Unset in play: no effect.
#pragma once
#include "sm_types.h"

// Move a weapon root (translation column) to the pinned place of `tick`, when SM_W33B_PIN is set and holds that tick. Returns true when moved.
bool ult_vfx_calib_pin(u32 tick, f32 root[3][4]);

// Turn a weapon model about its own vertical axis (degrees, positive turns the model's +x toward the root's -z) by the kind's fitted yaw; SM_W33B_YAW=DEG
// overrides every kind (calibration). Applied to the root's 3x3 block.
void ult_vfx_calib_turn(s32 kind, f32 root[3][4]);
