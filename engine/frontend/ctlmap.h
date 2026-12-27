// ctlmap.h — a controls profile's LOCAL part applied before the wire (research/ui/controls_plan.md §2, §5; FRONTEND §3.2).
//
// Devices (keyboard halves, SDL pads, GameCube adapter ports) are first read into the canonical pad (input.c, gcpad.h); this
// layer then maps each canonical button to the action the player's profile gives it for the game of their fighter, and applies
// the stick deadzone, all on the local PadFrame, so peers and replays only ever see the result (nothing here is synced).
// SDL-free, so it is unit-tested headless (frontend_ctlmap).
//
// An action's buttons, in the canonical (GameCube) pad every game reads: ATTACK A, SPECIAL B, JUMP X, SHIELD the L trigger
// (click and full analog), GRAB Z (SSB64: the N64 R, its grab macro, unless the profile's SSB64 layout is GameCube), TAUNT
// D-pad up, NONE nothing. SMASH (Smash 4's "Smash Attack" button) is a press-edge macro: on the press the main stick is pushed
// fully along its dominant axis and A is pressed for that frame (a neutral stick: A alone), as the SSB64 C-stick smash remap
// does. A button left at its default (0) keeps its own bit (and an L / R its analog travel).
#pragma once
#include "ctlprofile.h"
#include "pad.h"

// One player's local controls for one game, resolved from the profile (ctlp_resolve_field: the game tab's, else All games').
typedef struct CtlLocalMap {
    u8 act[11];        // per canonical button A B X Y Z L R D-up D-down D-left D-right: CTL_ACT_* (0 its own)
    u8 deadzone;       // main-stick square deadzone in PadFrame units (0 none)
    u8 light_shield;   // Melee's analog light shield, SM_INV_* (resolved; applied by PB-CTL-MELEE's rule: see ctlmap_apply)
    u8 rumble;         // SM_INV_* (stored; no pad rumble output yet)
    u8 layout;         // SSB64's SM_LAYOUT_* (which button its GRAB action presses)
    bool brawl_click;  // Brawl shields only on the trigger's click (CTL_F_BRAWL_SHIELD; read by input.c before gcpad_triggers)
    bool identity;     // nothing to do (every act 0, no deadzone)
} CtlLocalMap;

// Edge memory for the SMASH macro (device-side state, like input.c's C-stick flick memory; never synced).
typedef struct CtlMapState {
    u16 held;          // the canonical buttons held last frame
} CtlMapState;

CtlLocalMap ctlmap_resolve(const CtlProfile *p, s32 mgame);
// The identity map (a player with no profile).
CtlLocalMap ctlmap_identity(void);
// Map one player's canonical PadFrame in place (mgame: the game of their fighter, ManifestGame).
void ctlmap_apply(const CtlLocalMap *m, s32 mgame, CtlMapState *st, PadFrame *p);
// The PadFrame buttons an action presses in `mgame` (SSB64's grab follows `layout`); SMASH and DEFAULT give 0.
u16 ctlmap_action_bits(s32 mgame, u8 layout, s32 act);

// The old device screen's per-pad-slot remap (LocalSettings.pad_map: for PadFrame buttons A B X Y Z L R START, the button each
// sends, -1 nothing) and deadzone, written into a profile's All games tab (the one-time migration to the profiles). Fields the
// tab already sets (non-zero) are kept. Returns how many fields it set; START (and a button sent to START) has no field and is
// skipped (counted in *skipped when given).
s32 ctlmap_from_padmap(const s32 map[8], s32 deadzone, CtlProfile *p, s32 *skipped);
