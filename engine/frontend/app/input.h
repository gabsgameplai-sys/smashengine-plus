// input.h — local devices -> one PadFrame per local stream (the pre-wire half of FRONTEND §3.2).
//
// The keyboard and gamepads are merged per stream as settings.h binds them (fixed: the select screen seats whoever presses);
// each device first goes through its own layout, then the C-stick remap, all before the wire. Hardware calibration never enters
// the sim.
//
// The keyboard is one player's (P1's stream; two players on one keyboard went on 2026-12-31). Its default keys (settings.c, a
// player's scheme): IJKL stick, WASD C-stick, Z A, X B, Space jump (X), Left Shift grab (Z), C shield, semicolon walk, Return
// start, N MOD X, M MOD Y. A layout sets the stick's angles and strengths with and without the modifiers (ctlprofile.h CTLA_*,
// HayBox's Melee mode by default); the frame is still one s8 per axis as before (nothing about the wire changed).
// Each device has a POSITION (ctlpos.h: the 2nd connected generic pad, adapter 1's port 3,
// the keyboard) and a position may carry a controller NAME (FRONTEND §3.10 "Controller names"); the name's layout for
// the device's type (ctlname.h: its keys for a keyboard, its button actions, deadzone and options; input_set_layout_source) maps
// the canonical buttons to actions and applies its stick deadzone (ctlmap.h), per device, before the devices of a stream merge.
// A position without a name plays with the defaults. Opposed D-pad directions are cleared (pad_sanitize): local
// input is never a system frame.
// Shield and grab are the game's own buttons for the player's game (FRONTEND §4 decision 5: a
// local remap): SSB64 shield = L (its Z), grab = R; Melee shield = L (walk + shield: a light
// analog shield), grab = Z; Brawl shield = L (full), grab = Z. A gamepad is a GameCube layout
// either way (triggers L/R analog, right shoulder Z), which is what Melee and Brawl expect.
// The C-stick remap (settings.h) applies to SSB64 fighters only; Melee and Brawl read the C-stick
// as their own. Brawl's tap jump is on (the game's default, held by its module): a synced
// per-player toggle would ride MatchDesc (FRONTEND §3.2), not this file.
//
// GameCube controllers (FRONTEND §3.9): on the Wii U adapter they are read directly (gcadapter.h)
// as the console's PAD library reports them, with the triggers' real digital clicks, and mapped per
// game by gcpad.h (the same policy every other device's triggers go through). An adapter port takes
// a gamepad slot like an SDL gamepad does.
#pragma once
#include <SDL3/SDL.h>

#include "ctlname.h"
#include "ctlprofile.h"
#include "gcpad.h"
#include "pad.h"
#include "settings.h"

// gc_direct: read the GameCube adapter directly (LocalSettings.gc_direct). Call before SDL_Init.
void input_init(bool gc_direct);
void input_set_gc_direct(bool on);
// The pad router's input (prclient.h; LocalSettings.padrouter or --padrouter): its ports take pad slots, port p
// slot p when free. On, the adapter is left to the router (neither the direct reader nor SDL's driver opens it).
void input_set_padrouter(bool on, u16 port);
void input_shutdown(void);
// Feed SDL events (gamepad hotplug).
void input_event(const SDL_Event *ev);

// Once per display frame: reads the adapter (hotplug, slots) and reports the adapter pads' menu
// navigation edges (the overlay; SDL gamepads navigate by their button events).
typedef struct InputNav { s32 dy, dx; bool accept, back, start; } InputNav;
void input_frame(u64 now_ns, InputNav *nav);

// Sample every local stream for one tick, from the devices' newest state. The smash remap keeps a
// little local memory (the last C-stick direction, for edge detection); it is device state, not
// sim state. games[i]: the game local player i plays (ManifestGame; fsession_player_game).
void input_poll(const LocalSettings *s, const u8 games[LOCAL_PLAYERS], PadFrame out[LOCAL_PLAYERS]);
// The input log (--input-log; inputlog.h, FRONTEND §3.9 "The input log"): from here on the app's log gets each player's pad
// before and after its controls layout (and an SDL gamepad's SDL buttons and triggers) as input_poll reads it, and the adapter's
// report bytes per port (gcadapter_set_log), each when it changes.
void input_set_log(bool on);
bool input_log_on(void);
// The controller names (FRONTEND §3.10 "Controller names"): every device reads its POSITION's name and that name's layout for
// its type (ctlpos.h, ctlname.h) through `fn` when it appears at a position, and again after input_layouts_reload (a name assigned,
// a layout saved). Its local part (button actions, deadzone, Brawl's trigger shield, a keyboard's keys and walk lean) is applied
// to that device's frame before it is merged into its player's; nothing here reaches the sim. `fn` fills *out (ctlp_init'ed: the
// defaults) and name ("" none); false: the defaults.
typedef bool (*InputLayoutFn)(void *user, CtlPos pos, CtlProfile *out, char name[CTLN_LEN]);
void input_set_layout_source(InputLayoutFn fn, void *user);
void input_layouts_reload(void);
// A device's layout was (re)read since the last call: a device connected at a position, or a reload (the app re-resolves the
// players' sim options then).
bool input_take_layouts_changed(void);
// Local player `player`'s layout as a whole (its GAMEPLAY options are what their stream stamps): the layout of their pad when one
// is connected and named, else their keyboard's, else the pad's (unnamed: the defaults). name: the name ("" none). True when
// named.
bool input_player_layout(const LocalSettings *s, s32 player, CtlProfile *out, char name[CTLN_LEN]);
// Name of gamepad slot i, or NULL if empty.
const char *input_pad_name(int i);

// The devices the shell lists (FRONTEND §3.10): the keyboard, then every gamepad slot in use.
typedef enum InputDevKind { INPUT_DEV_KEYBOARD, INPUT_DEV_PAD } InputDevKind;
typedef struct InputDevice {
    s32 kind;        // InputDevKind
    s32 index;       // the keyboard (0) or gamepad slot 0..3
    s32 gc_port;     // the adapter port behind a pad slot read directly, -1 otherwise
    s32 rt_port;     // the pad router's port behind a pad slot, -1 otherwise
    char name[48];
    CtlPos pos;      // its position (ctlpos.h): the identity its name sits on
} InputDevice;
s32 input_devices(InputDevice *out, s32 cap);
// The local stream (0..3) a device feeds, -1 none. Not the player's choice (no "port" is shown anywhere since 2026-12-17): the
// keyboard feeds stream 1, pad slot i stream i+1 (LocalSettings.player, fixed); the select screen seats whoever
// presses a button on a stream.
s32 input_device_player(const LocalSettings *s, s32 kind, s32 index);
// A device's live state as `game` (ManifestGame) would get it, its own layout applied, for the device screen: false if it isn't
// connected.
bool input_device_state(const LocalSettings *s, s32 kind, s32 index, s32 game, PadFrame *out);
// Which of a keyboard layout's keys that shape the stick are held on the keyboard now (ctlprofile.h CTLK_*: the stick's four, walk,
// MOD X, MOD Y, the shield key, the C-stick's four), for the keyboard page's preview (ctlp_key_stick gives what they make).
u32 input_keys_held(const CtlProfile *lay);

// --- Time-stamped samples (the rhythm studio's takes, the rhythm mode's judge; FRONTEND.md "Input timing") ---------------------------
// A gamepad slot's state at each instant it CHANGED, on SDL's clock (SDL_GetTicksNS), instead of once a display frame:
//   - an SDL gamepad: its own events (SDL_EVENT_GAMEPAD_AXIS_MOTION / BUTTON_*: `timestamp`, ns on SDL's clock). SDL stamps a joystick
//     event when it reads the device (SDL_UpdateJoysticks), which the event loop does once a frame, so while stamping is on a sampler
//     thread calls SDL_UpdateJoysticks every millisecond: the events then carry their report's time within ~1 ms;
//   - a GameCube adapter port read directly (gcadapter.h): every report, stamped as the same thread reads it (within ~1 ms);
//   - a pad router port (prclient.h): every datagram, with the kernel's receive stamp (SO_TIMESTAMP) where the socket gives one.
// Each sample is the slot's whole state then, as `game` reads it (the slot's remap and deadzone applied, no keyboard), the way
// input_device_state builds it. Changes only: a held pad sends nothing (RhDetect.changes). A source with no times (stamping off, a
// router socket without receive stamps) is INPUT_TIMING_FRAME: poll input_device_state once a frame then, as before.
typedef enum InputTiming { INPUT_TIMING_FRAME, INPUT_TIMING_EVENTS, INPUT_TIMING_ADAPTER, INPUT_TIMING_ROUTER, INPUT_TIMING_COUNT } InputTiming;
typedef struct InputStamped {
    u64 ns;
    PadFrame pad;
} InputStamped;
// Stamping on / off (counted: each begin wants an end). On starts the sampler thread and clears every slot's queue.
void input_stamp_begin(void);
void input_stamp_end(void);
// Where slot `slot`'s samples come from now (FRAME: no times; poll).
InputTiming input_stamp_timing(s32 slot);
// "events", "adapter", "router", "frame" (a take's `timing`); a short label for a bar ("SDL events, 1 ms" ...).
const char *input_timing_key(InputTiming t);
const char *input_timing_label(InputTiming t);
// The slot's samples since the last call (or since stamping began), oldest first, up to `cap` (older ones beyond the queue's 512 are
// dropped); returns the count (0 when its timing is FRAME).
s32 input_stamp_drain(const LocalSettings *s, s32 slot, s32 game, InputStamped *out, s32 cap);
// The sampler thread's measured period (ms; 0 when it isn't running).
f64 input_stamp_period_ms(void);

// (dev, $SM_VPAD: a scripted SDL virtual gamepad, for headless checks of the real event path) "MS:KEYS[:SX];..." with MS from the
// attach, KEYS the buttons held from then (A B X Y Z L R S=Start, '-' none), SX the stick's x (-127..127). A thread applies each at its
// time (sub-millisecond: SDL_DelayPrecise), logs "vpad: MS applied at NS" to stderr, and pushes a quit `quit_ms` after the last (0: never).
// Call after SDL_Init(SDL_INIT_GAMEPAD). False: no script or no virtual joystick.
bool input_dev_vpad(const char *script, u32 quit_ms);
