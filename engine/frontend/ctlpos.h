// ctlpos.h — a controller's POSITION and the NAME assigned to it on this machine (FRONTEND §3.10 "Controller names"; the user's
// design, 2026-12-17). SDL-free, unit-tested (frontend_ctlpos).
//
// There is no "port" here. A position is a stable identity for a connected device, by its type and its place among the devices
// of that type, never a player number:
//   - a keyboard half: "the keyboard's left half" (half 0) or right half (1);
//   - a generic gamepad (an SDL gamepad): "the Nth connected gamepad". N is the lowest index no connected gamepad holds when it
//     connects, and the pad keeps it until it disconnects (CtlPosAlloc): A, B connected are 1 and 2; A unplugged, B stays 2; A (or
//     any pad) plugged in again takes 1. At start-up the OS's enumeration order connects them, so the same pads in the same USB
//     sockets come back in the same order;
//   - a GameCube controller on an adapter: "adapter A's port K". Adapters take indices as gamepads do (lowest free on connect);
//     the port is the adapter's printed port, so a gap stays a gap (ports 1 and 3 plugged in: positions 1.1 and 1.3);
//   - a pad router port (tools/padrouter, playtests): "router port K".
// A position's NAME (1..4 characters, ctlname.h) is this machine's: assigned from the devices strip, saved in settings.ini as
// `name.<position key> = NAME`, never synced. One name can sit on many positions; a position has at most one.
#pragma once
#include <stddef.h>

#include "sm_types.h"

typedef enum CtlPosKind { CPOS_NONE, CPOS_KEYS, CPOS_PAD, CPOS_GC, CPOS_ROUTER, CPOS_KINDS } CtlPosKind;

// The controller types a name keeps a layout for (one each): what the position's device is read as.
typedef enum CtlDevType { CTLD_GC, CTLD_KEYS, CTLD_PAD, CTLD_TYPES } CtlDevType;

typedef struct CtlPos {
    u8 kind;   // CtlPosKind
    u8 a;      // KEYS: the half (0 left, 1 right); PAD: the index (0-based); GC: the adapter (0-based); ROUTER: the port (0-based)
    u8 b;      // GC: the adapter's port (0..3); else 0
} CtlPos;

#define CTLPOS_KEY_LEN 16   // "gamecube.1.4", "gamepad.12", "keyboard.2", "router.4"

static inline CtlPos ctlpos_keys(s32 half) { return (CtlPos){ CPOS_KEYS, (u8)half, 0 }; }
static inline CtlPos ctlpos_pad(s32 index) { return (CtlPos){ CPOS_PAD, (u8)index, 0 }; }
static inline CtlPos ctlpos_gc(s32 adapter, s32 port) { return (CtlPos){ CPOS_GC, (u8)adapter, (u8)port }; }
static inline CtlPos ctlpos_router(s32 port) { return (CtlPos){ CPOS_ROUTER, (u8)port, 0 }; }
static inline bool ctlpos_eq(CtlPos x, CtlPos y) { return x.kind == y.kind && x.a == y.a && x.b == y.b; }
static inline bool ctlpos_valid(CtlPos p) { return p.kind > CPOS_NONE && p.kind < CPOS_KINDS; }

// The layout type a position's device uses (a router port carries a GameCube pad).
CtlDevType ctlpos_type(CtlPos p);
const char *ctld_type_name(CtlDevType t);    // "gamecube", "keyboard", "gamepad" (file names)
const char *ctld_type_title(CtlDevType t);   // "GAMECUBE", "KEYBOARD", "GAMEPAD" (the screen)
// The position's key ("keyboard.1", "gamepad.2", "gamecube.1.2", "router.3": 1-based) and back (false: not a key).
const char *ctlpos_key(CtlPos p, char *out, size_t n);
bool ctlpos_parse(const char *key, CtlPos *out);
// For the screen: "KEYBOARD (LEFT)", "GAMEPAD 2", "GAMECUBE: ADAPTER 1, PORT 2", "PAD ROUTER PORT 3".
const char *ctlpos_title(CtlPos p, char *out, size_t n);

// --- the index allocator (gamepads, adapters): the lowest free index on connect, kept until disconnect --------------------
#define CTLPOS_ALLOC_MAX 16
typedef struct CtlPosAlloc {
    u64 id[CTLPOS_ALLOC_MAX];   // the device's own id (an SDL joystick id, an adapter's) holding each index
    bool used[CTLPOS_ALLOC_MAX];
} CtlPosAlloc;
void ctlpos_alloc_init(CtlPosAlloc *al);
// The index of device `id`: its own if it holds one, else the lowest free one (-1: all taken).
s32 ctlpos_alloc_connect(CtlPosAlloc *al, u64 id);
// The device leaves: its index is free again (no-op when it holds none).
void ctlpos_alloc_disconnect(CtlPosAlloc *al, u64 id);
// The index `id` holds, -1 none.
s32 ctlpos_alloc_find(const CtlPosAlloc *al, u64 id);

// --- the names on positions (settings.ini `name.<key> = NAME`) ---------------------------------------------------------------
#define CTLN_LEN 5             // a name: 1..4 characters and the NUL
#define CTLPOS_ASSIGN_MAX 32
typedef struct CtlAssign {
    CtlPos pos;
    char name[CTLN_LEN];   // "" a free entry
} CtlAssign;
typedef struct CtlAssignments {
    CtlAssign e[CTLPOS_ASSIGN_MAX];
} CtlAssignments;
// The name on a position ("" none).
const char *ctlpos_name(const CtlAssignments *as, CtlPos p);
// Put `name` on a position (NULL / "": unset it). False: the table is full (or the name is not one: ctln_ok).
bool ctlpos_set_name(CtlAssignments *as, CtlPos p, const char *name);
// Every position holding `from` holds `to` instead (NULL / "": unset): a name renamed or deleted. Returns how many.
s32 ctlpos_rename_all(CtlAssignments *as, const char *from, const char *to);
// One settings line: key "name.<position key>", its value the name. True when the key was one (a bad value is ignored).
bool ctlpos_load_kv(CtlAssignments *as, const char *key, const char *val);
// Each assignment as "name.<position key>" and its name, through `put` (settings_save).
void ctlpos_save_each(const CtlAssignments *as, void (*put)(void *user, const char *key, const char *val), void *user);
