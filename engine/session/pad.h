// pad.h — the canonical pad on the wire (FRONTEND §3.2).
//
// One PadFrame per stream per tick, 8 bytes, integers only. A GameCube-superset pad: sticks as
// signed bytes, analog triggers as unsigned bytes, 16 digital buttons. Integers make a prediction
// check an exact compare and keep floats off the wire (slosh used 28 B of f32).
//
// Local remapping (keyboard or any pad -> PadFrame, deadzone *hardware* calibration) happens before
// this; each fighter's GameModule interprets a PadFrame into its native InputRaw after it, inside
// the sim (ARCHITECTURE §4.1). Nothing here knows which game reads it.
#pragma once
#include "ss_base.h"

typedef struct PadFrame {
    s8 sx, sy;   // main stick, -128..127 (+x right, +y up)
    s8 cx, cy;   // C-stick
    u8 l, r;     // analog triggers, 0..255
    u16 buttons; // PAD_* bits
} PadFrame;

_Static_assert(sizeof(PadFrame) == 8, "PadFrame is the 8-byte wire frame");

#define PAD_WIRE_SIZE 8

// Buttons. Bits 0..11 are the GameCube set; 12..15 are the N64 C-buttons, kept digital because an
// N64 player can hold two at once, which a C-stick position can't say. Whether a fighter reads the
// C-stick *as* C-buttons is a synced per-player MatchDesc choice (FRONTEND §3.2), not a remap here.
// All 16 bits are spoken for: a later console's extra button (Switch ZL, Wii 1/2) means widening
// `buttons` under a protocol version bump.
enum {
    PAD_A = 1u << 0,
    PAD_B = 1u << 1,
    PAD_X = 1u << 2,
    PAD_Y = 1u << 3,
    PAD_Z = 1u << 4,
    PAD_L = 1u << 5, // digital click
    PAD_R = 1u << 6,
    PAD_START = 1u << 7,
    PAD_DUP = 1u << 8,
    PAD_DDOWN = 1u << 9,
    PAD_DLEFT = 1u << 10,
    PAD_DRIGHT = 1u << 11,
    PAD_CUP = 1u << 12,
    PAD_CDOWN = 1u << 13,
    PAD_CLEFT = 1u << 14,
    PAD_CRIGHT = 1u << 15,
};

// System frames (FRONTEND §3.10): a frame whose D-pad holds all four directions is a message from the
// driver, not a pad. No controller sends one: a D-pad can't press opposite directions, and local input
// clears opposed pairs (pad_sanitize) before the wire. The code rides in cx; everything else is zero.
// The session reads them (the all-ready barrier, a player leaving) and treats the frame as neutral.
#define PAD_SYS_MASK (PAD_DUP | PAD_DDOWN | PAD_DLEFT | PAD_DRIGHT)
enum {
    PAD_SYS_READY = 1, // this stream's side has what the current phase loads (the barrier); cy 1: it can't show the special event's screen
    PAD_SYS_GONE = 2,  // the stream left the room: every peer retires it to this frame at one tick
    PAD_SYS_SEAT = 3,  // (the host) a spectator takes lane `cy` at the next character select (FRONTEND §3.11)
    PAD_SYS_PACK = 4,  // (the host) half of the room's param pack hash: `cy` 0 the high 32 bits, 1 the low (in sx, sy, l, r), at a character select
    PAD_SYS_NIGHT = 5, // (the host, stream 0 only: any other stream's is ignored) the room's day / night: cy 0 day, 1 night (RoomState.night;
                       // from LOADING to the match's end held to the results, RoomState.night_req)
    PAD_SYS_OPTS = 6,  // (any stream, its own player) 4 bytes of its sim input options (FsState.inopts): cy = game * 2 + half, the
                       // bytes in sx, sy, l, r (fsession_opts_frame)
    PAD_SYS_INRULE = 7,// (the host, stream 0 only) one option's room rule (FsState.inrule): cy the option, sx its mode, sy the forced value
    PAD_SYS_THEMES = 8,// (the host, stream 0 only) the room's theme rotation (PartyState.rot_*): cy bit 0 repeat, sx / sy the themes it may
                       // draw (bit per content theme, low byte / high byte)
    PAD_SYS_THEME = 9, // (the host, stream 0 only) the room's theme becomes content theme `cy` now (PartyState.theme; the shell's
                       // theme list, daynight.h); from LOADING to the match's end held to the results (RoomState.theme_req); ignored
                       // for an index the content lacks (party_theme_select)
};
static inline PadFrame pad_sys(u8 code) {
    PadFrame f = { (s8)0, (s8)0, (s8)code, (s8)0, 0, 0, (u16)PAD_SYS_MASK };
    return f;
}
// The ready frame of a machine that can't show the special event's screen (FRONTEND §3.12 "Special events"): the room skips it.
static inline PadFrame pad_sys_ready_cant(void) {
    PadFrame f = pad_sys(PAD_SYS_READY);
    f.cy = (s8)1;
    return f;
}
// The ready frame of a machine that can't load LOADING's match (its game's files or cache): the room goes back to the select
// screen. Its own marker (cy 2), so an event's late skip frame, confirmed once the room is already loading, isn't read as one.
static inline PadFrame pad_sys_ready_noload(void) {
    PadFrame f = pad_sys(PAD_SYS_READY);
    f.cy = (s8)2;
    return f;
}
static inline PadFrame pad_sys_seat(u8 lane) {
    PadFrame f = pad_sys(PAD_SYS_SEAT);
    f.cy = (s8)lane;
    return f;
}
static inline PadFrame pad_sys_night(bool night) {
    PadFrame f = pad_sys(PAD_SYS_NIGHT);
    f.cy = (s8)(night ? 1 : 0);
    return f;
}
static inline PadFrame pad_sys_theme(u8 theme) {
    PadFrame f = pad_sys(PAD_SYS_THEME);
    f.cy = (s8)theme;
    return f;
}
static inline PadFrame pad_sys_themes(u32 allow, bool repeat) {
    PadFrame f = pad_sys(PAD_SYS_THEMES);
    f.cy = (s8)(repeat ? 1 : 0);
    f.sx = (s8)(u8)allow;
    f.sy = (s8)(u8)(allow >> 8);
    f.l = (u8)(allow >> 16);
    return f;
}
// The pack hash travels as two frames (high half, then low) on consecutive ticks of the host's stream; the session latches the
// high half and sets the room's pack when the low one follows (fsession.c room_frames).
static inline PadFrame pad_sys_pack(u8 half, u32 v) {
    PadFrame f = pad_sys(PAD_SYS_PACK);
    f.cy = (s8)half;
    f.sx = (s8)(u8)(v >> 24);
    f.sy = (s8)(u8)(v >> 16);
    f.l = (u8)(v >> 8);
    f.r = (u8)v;
    return f;
}
static inline u32 pad_sys_pack_value(const PadFrame *f) {
    return ((u32)(u8)f->sx << 24) | ((u32)(u8)f->sy << 16) | ((u32)f->l << 8) | (u32)f->r;
}
static inline s32 pad_sys_code(const PadFrame *f) {
    return (f->buttons & PAD_SYS_MASK) == PAD_SYS_MASK ? (s32)(u8)f->cx : 0;
}
// Clear opposed D-pad pairs (a worn pad, a keyboard binding both): local input is never a system frame.
static inline void pad_sanitize(PadFrame *f) {
    if ((f->buttons & (PAD_DUP | PAD_DDOWN)) == (PAD_DUP | PAD_DDOWN)) f->buttons &= (u16)~(PAD_DUP | PAD_DDOWN);
    if ((f->buttons & (PAD_DLEFT | PAD_DRIGHT)) == (PAD_DLEFT | PAD_DRIGHT)) f->buttons &= (u16)~(PAD_DLEFT | PAD_DRIGHT);
}

static inline void pad_write(u8 *p, const PadFrame *f) {
    p[0] = (u8)f->sx; p[1] = (u8)f->sy; p[2] = (u8)f->cx; p[3] = (u8)f->cy;
    p[4] = f->l; p[5] = f->r;
    ss_w16(p + 6, f->buttons);
}

static inline void pad_read(const u8 *p, PadFrame *f) {
    f->sx = (s8)p[0]; f->sy = (s8)p[1]; f->cx = (s8)p[2]; f->cy = (s8)p[3];
    f->l = p[4]; f->r = p[5];
    f->buttons = ss_r16(p + 6);
}

// Field compare, not memcmp: PadFrame has no padding today, but equality is a protocol decision.
static inline bool pad_eq(const PadFrame *a, const PadFrame *b) {
    return a->sx == b->sx && a->sy == b->sy && a->cx == b->cx && a->cy == b->cy && a->l == b->l &&
           a->r == b->r && a->buttons == b->buttons;
}
