// gcpad.h — a GameCube controller as the console's PAD library reports it, and each game's local
// pad policy over it (FRONTEND §3.2 "Local remapping happens before the wire"; the input path is
// written up in FRONTEND §3.9). SDL-free, so the mapping is unit-tested headless
// (engine/frontend/tests/gcpad.c); input.c feeds it from the Wii U adapter (gcadapter.c) or SDL.
//
// The console path this reproduces, for a pad on the official adapter (WUP-028):
//   adapter report byte  ->  PADStatus (libs/dolphin pad.c SPEC2_MakeStatus: stick byte - 128, then
//   ClampS8 / ClampU8 against the origin the controller reported when it was connected)  ->  the
//   game's own pad code (Melee: controller.c HSD_PadClamp / HSD_PadADConvert, clamps 80 and 140).
// Dolphin (InputCommon/GCAdapter.cpp) hands the game the same raw bytes and takes the origin from
// the first report after a controller is plugged in (SI_DeviceGCAdapter.cpp: PAD_GET_ORIGIN ->
// SetOrigin), which is what gcpad_port_update does; X+Y+Start held 3 s takes a new origin, as the
// controller (and Dolphin's COMBO_ORIGIN) does.
//
// PadFrame units: a GameCube pad's PADStatus values are the PadFrame's for the games that read a
// GameCube pad natively (Melee, Brawl, Smash 4: 80 = the game's full tilt, triggers 0..255 above
// the origin). SSB64 reads the stick as ±127 = full (ssb64_game.c input_from_pad scales to ±80), so a
// GameCube stick is scaled for it with 80 = full tilt, as it is in the other three. Ultimate's PadFrame
// axis is a Switch stick (±127 = the Pro Controller's full 32767, which the game then puts through its
// own curve to its axis byte: ult_game.c ult_pad_axis_byte), and the Switch reads a GameCube stick with
// GC_ULT_STICK_FULL as its full deflection, so that is scaled to 127 (claim ult.input.gc-stick-range).
#pragma once
#include "pad.h"

#define GC_ULT_STICK_FULL 100   // the GameCube stick (PADStatus units about the origin) a Switch reads as a full tilt

// One port of an adapter report (the 37-byte packet: 0x21, then 9 bytes per port).
typedef struct GcRaw {
    u8 type;         // 0 none, 1 wired, 2 wireless (a WaveBird)
    u8 b1, b2;       // buttons: b1 A B X Y left right down up; b2 start Z R L (the L/R bits are the triggers' clicks)
    u8 sx, sy, cx, cy, l, r;   // raw bytes, 128 = centre for the sticks
} GcRaw;

#define GC_REPORT_SIZE 37
#define GC_PORTS 4

// Parses an adapter input report; false if it is not one (wrong size or id).
bool gcpad_parse_report(const u8 *pkt, s32 n, GcRaw out[GC_PORTS]);

// PADStatus: sticks signed about the origin, triggers above it, the digital buttons.
typedef struct GcStatus {
    s8 sx, sy, cx, cy;
    u8 l, r;
    u16 buttons;     // PAD_* (PAD_L / PAD_R: the triggers' digital clicks)
} GcStatus;

// One port's origin and its X+Y+Start recalibration.
typedef struct GcPort {
    bool connected, has_origin;
    GcRaw origin;
    u64 combo_ns;    // when X+Y+Start began to be held (0: not held)
    bool combo_done; // this hold already recalibrated
} GcPort;

#define GC_RECAL_NS 3000000000ull   // X+Y+Start held this long takes a new origin

// Feeds one report's port state at `now_ns`: a newly connected controller's first report is its
// origin; X+Y+Start held GC_RECAL_NS takes the current state as the origin. Returns whether the
// port is connected.
bool gcpad_port_update(GcPort *p, const GcRaw *raw, u64 now_ns);
// The console's PADStatus for a raw state against an origin (pad.c SPEC2_MakeStatus, ClampS8/ClampU8).
GcStatus gcpad_status(const GcRaw *raw, const GcRaw *origin);

// The digital click of a trigger for a pad that reports none (an XInput or other SDL pad), per game:
// Melee's and Brawl's full press sits at the end of the travel (Melee has an analog light shield below it; Brawl reads
// no analog trigger at all, only the pad's L/R button bits: claim brawl.input.shield-digital); the others shield
// past ~30% of the travel (SSB64's shield is digital; Smash 4 and Ultimate have no light shield).
// Brawl's partial-press shield (default on: gcpad_set_brawl_partial_shield, per player from the controls profile's Brawl tab, BRAWL SHIELD;
// input.c sets it per device read) shields past PAD_CLICK_ANALOG as Smash 4 does, against the game (divergence brawl.input.partial-shield).
#define PAD_CLICK_ANALOG_MELEE 230
#define PAD_CLICK_ANALOG_BRAWL 230
#define PAD_CLICK_ANALOG 77

// One device's contribution to a local stream, in PadFrame units before the per-stream clamp.
typedef struct PadContrib {
    s32 sx, sy, cx, cy;   // ±127 = full for "full-scale" sources (keyboard, generic pads)
    s32 l, r;
    u16 buttons;
} PadContrib;

// A GameCube pad's status as the local player's game (ManifestGame) takes it: sticks in the game's
// PadFrame units, triggers and the L/R bits by gcpad_triggers.
void gcpad_contrib(const GcStatus *st, s32 game, PadContrib *out);
// The trigger policy shared by every source: analog l/r (0..255 above rest) and each trigger's
// digital click (1 pressed, 0 released, -1 the device has no click: derived from the analog value).
// Sets out->l/r and ORs PAD_L/PAD_R into out->buttons.
void gcpad_triggers(s32 game, s32 l, s32 r, s32 lclick, s32 rclick, PadContrib *out);
// Brawl's shield on a partial press (true, the default) or on the click alone as the game does (false).
void gcpad_set_brawl_partial_shield(bool on);

// Melee's analog light shield off, a local remap (a controls profile's light_shield, SM_INV_OFF; research/ui/controls_plan.md
// §4.2; ctlmap_apply runs it for a Melee fighter, after the button remap): a trigger's analog travel that Melee reads as a
// press (over PlCo's analog_shoulder_deadzone, 0.3 of HSD's 140: 43 and up, FRONTEND §3.9; claim
// melee.input.light-shield-travel; frontend_gcpad checks the number against the disc) goes on the wire as the full travel,
// so every shield is a full shield, as a press to the end of the travel gives. Nothing else changes: an analog press does
// on the same frame what it did (the shield, the shield grab, the tech, the item throw, all on HSD_PAD_LR), the powershield
// window still opens on that frame (shield_press_threshold, 0.25, sits under the dead zone), and the air dodge still takes
// the click (PAD_L / PAD_R), which this leaves alone. Travel under 43 reads 0 in Melee either way and is kept. (Reading a
// partial press as no press instead was not chosen: it would take the analog tech and shield grab away and open the
// powershield's window at the click, an easier powershield than the controller gives.)
#define GC_MELEE_TRIGGER_PRESSED 43
static inline void gcpad_light_shield_off(PadFrame *f)
{
    if (f->l >= GC_MELEE_TRIGGER_PRESSED) f->l = 255;
    if (f->r >= GC_MELEE_TRIGGER_PRESSED) f->r = 255;
}
