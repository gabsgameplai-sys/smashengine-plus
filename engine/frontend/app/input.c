// input.c — keyboard and gamepads to PadFrames (see input.h).
#include "input.h"

#include <stdio.h>
#include <string.h>

#include "ctlmap.h"
#include "ctlname.h"
#include "gcadapter.h"
#include "inputlog.h"
#include "manifest.h"
#include "prclient.h"

#define MAX_PADS 4

// A gamepad slot: an SDL gamepad, a port of the GameCube adapter read directly (gcadapter.h), or a port of the
// pad router (prclient.h: tools/padrouter holds the adapter during a playtest).
typedef struct Slot {
    SDL_Gamepad *g;
    s8 gc;          // adapter port, -1 for an SDL gamepad
    s8 rt;          // pad router port, -1 otherwise
} Slot;

static Slot s_pad[MAX_PADS];

// An SDL gamepad's state as its events left it (input_event), for the time-stamped samples: SDL's own state is the newest pump's.
typedef struct SdlRaw {
    s16 axis[SDL_GAMEPAD_AXIS_COUNT];
    u32 buttons;   // a bit per SDL_GamepadButton
} SdlRaw;
_Static_assert(SDL_GAMEPAD_BUTTON_COUNT <= 32, "SdlRaw.buttons holds every SDL gamepad button");
static SdlRaw s_shadow[MAX_PADS];
static void stamp_sdl(int slot, u64 ns);
static void shadow_fill(int slot);
static void stamp_shutdown(void);
// Each device's layout: the name on its position (ctlpos.h) and that name's layout for the device's type (ctlname.h), read through
// the app's InputLayoutFn when the device appears at a position (or input_layouts_reload); its local part per game (ctlmap.h) and
// its press-edge memory (input_poll's). The keyboard halves, then the pad slots.
typedef struct DevLayout {
    CtlPos pos;
    bool loaded;
    char name[CTLN_LEN];
    CtlProfile prof;
    CtlLocalMap map[MGAME_COUNT];
    CtlMapState st;
} DevLayout;
static DevLayout s_lay_keys, s_lay_pad[MAX_PADS];
static InputLayoutFn s_layout_fn;
static void *s_layout_user;
static bool s_layouts_changed;
static CtlPosAlloc s_sdl_alloc;     // the SDL gamepads' indices (ctlpos.h: lowest free on connect, kept until disconnect)
static CtlPosAlloc s_sdlgc_alloc;   // the adapter's ports under SDL's own driver (adapter 1, by the same rule: SDL doesn't say the port)
static bool sdl_has_gc_clicks(SDL_Gamepad *g);
static bool sdl_is_adapter_port(SDL_Gamepad *g);
static void to_frame(const PadContrib *a, PadFrame *p);
static u16 s_nav_prev;                     // the adapter pads' buttons last frame (overlay navigation)
static bool s_gc_direct;                   // the setting as last applied (the reader may have given up since)
static bool s_padrouter;                   // the pad router's input is on (the adapter is the router's then)
// The input log (input_set_log, inputlog.h): each player's pad before and after its layout, written when it changes.
static bool s_log;
static PadFrame s_log_last[LOCAL_PLAYERS];
static bool s_log_have[LOCAL_PLAYERS];
static PadFrame s_pre_layout;              // device_frame's last frame before the layout (the log's "device" half)
static u32 s_pre_sdl_buttons;              // and, for an SDL gamepad, its SDL buttons (a bit per SDL_GamepadButton) and trigger axes
static s16 s_pre_sdl_lt, s_pre_sdl_rt;

static void clear_slots(void)
{
    memset(s_pad, 0, sizeof s_pad);
    for (int i = 0; i < MAX_PADS; i++) s_pad[i].gc = s_pad[i].rt = -1;
    ctlpos_alloc_init(&s_sdl_alloc);
    ctlpos_alloc_init(&s_sdlgc_alloc);
}

static bool slot_used(int i) { return s_pad[i].g || s_pad[i].gc >= 0 || s_pad[i].rt >= 0; }

// Presses shorter than a frame (research/perf/render_decouple.md "Inputs"). input_poll reads each device's state as it is at the
// tick, and a frame's ticks run back to back, so on a slow machine (a frame of two or three refreshes: two or three ticks) a button
// pressed and released between two frames would never be seen. Every key and gamepad button press is latched as SDL queues it (an
// event watch: called as each event is pushed, on the thread that pumps), and the adapter's reports are all read in order
// (gcadapter_status_take): the next input_poll's frame holds the press, for its first tick; the next tick reads the device as it is.
// Buttons only (a stick flick that short isn't kept), and the pad router's datagrams are its newest state (not latched). A latch
// older than LATCH_MS is dropped: typing into the shell, or presses while nothing ticks (a pause), don't arrive later as a press.
#define LATCH_MS 250u
static u32 s_key_latch[SDL_SCANCODE_COUNT];    // the press's time (SDL_GetTicks ms, 0 none) (keyboard events: the main thread's pump only)
static SDL_AtomicInt s_btn_latch[MAX_PADS];    // (gamepad events: the stamp sampler's thread pumps the joysticks too)
static SDL_AtomicU32 s_btn_latch_ms[MAX_PADS]; // the newest latched press's time
static bool s_latch_watch;
static bool s_poll_take;                       // in input_poll: device_frame takes the latches

static bool SDLCALL latch_watch(void *user, SDL_Event *ev)
{
    (void)user;
    if (ev->type == SDL_EVENT_KEY_DOWN && !ev->key.repeat && (u32)ev->key.scancode < SDL_SCANCODE_COUNT) {
        const u32 t = (u32)SDL_GetTicks();
        s_key_latch[ev->key.scancode] = t ? t : 1;
    } else if (ev->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && ev->gbutton.button < 32) {
        for (int i = 0; i < MAX_PADS; i++)
            if (s_pad[i].g && SDL_GetGamepadID(s_pad[i].g) == ev->gbutton.which) {
                for (int v = SDL_GetAtomicInt(&s_btn_latch[i]); !SDL_CompareAndSwapAtomicInt(&s_btn_latch[i], v, v | (int)(1u << ev->gbutton.button));)
                    v = SDL_GetAtomicInt(&s_btn_latch[i]);
                SDL_SetAtomicU32(&s_btn_latch_ms[i], (u32)SDL_GetTicks());
                break;
            }
    }
    return true;
}

void input_init(bool gc_direct)
{
    clear_slots();
    s_gc_direct = gc_direct;
    gcadapter_enable(gc_direct);
}

void input_set_gc_direct(bool on)
{
    if (on == s_gc_direct) return;
    s_gc_direct = on;
    for (int i = 0; i < MAX_PADS; i++) s_pad[i].gc = -1;
    if (!s_padrouter) gcadapter_enable(on);
}

void input_set_padrouter(bool on, u16 port)
{
    if (on == s_padrouter && on == prclient_enabled()) return;
    s_padrouter = on;
    prclient_enable(on, port);
    for (int i = 0; i < MAX_PADS; i++) s_pad[i].rt = -1;
    if (on) {
        // the router holds the adapter: neither our direct reader nor SDL's GameCube driver may claim it
        for (int i = 0; i < MAX_PADS; i++) s_pad[i].gc = -1;
        gcadapter_enable(false);
        SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_GAMECUBE, "0");
    } else {
        gcadapter_enable(s_gc_direct);
    }
}

void input_shutdown(void)
{
    stamp_shutdown();   // (the sampler thread first)
    prclient_enable(false, 0);
    for (int i = 0; i < MAX_PADS; i++)
        if (s_pad[i].g) SDL_CloseGamepad(s_pad[i].g);
    clear_slots();
    gcadapter_shutdown();
}

void input_event(const SDL_Event *ev)
{
    if (ev->type == SDL_EVENT_GAMEPAD_ADDED) {
        SDL_JoystickID id = ev->gdevice.which;
        for (int i = 0; i < MAX_PADS; i++)
            if (s_pad[i].g && SDL_GetGamepadID(s_pad[i].g) == id) return;
        for (int i = 0; i < MAX_PADS; i++)
            if (!slot_used(i)) {
                s_pad[i].g = SDL_OpenGamepad(id);
                if (s_pad[i].g) {
                    const s32 at = ctlpos_alloc_connect(sdl_is_adapter_port(s_pad[i].g) ? &s_sdlgc_alloc : &s_sdl_alloc, (u64)id);
                    const char *type = SDL_GetGamepadStringForType(SDL_GetGamepadType(s_pad[i].g));
                    SDL_Log("input: pad %d = %s (%s %d; %04x:%04x, %s; trigger clicks %s)", i + 1, SDL_GetGamepadName(s_pad[i].g),
                            sdl_is_adapter_port(s_pad[i].g) ? "adapter port" : "gamepad", (int)at + 1, (unsigned)SDL_GetGamepadVendor(s_pad[i].g),
                            (unsigned)SDL_GetGamepadProduct(s_pad[i].g), type ? type : "unknown type",
                            sdl_has_gc_clicks(s_pad[i].g) ? "misc3/misc4" : "from the analog travel");
                    char *map = SDL_GetGamepadMapping(s_pad[i].g);   // (which SDL button and axis each of ours comes from: FRONTEND §3.9 "The input log")
                    SDL_Log("input: pad %d mapping: %s", i + 1, map ? map : "(none)");
                    SDL_free(map);
                    shadow_fill(i);
                }
                return;
            }
    } else if (ev->type == SDL_EVENT_GAMEPAD_REMOVED) {
        for (int i = 0; i < MAX_PADS; i++)
            if (s_pad[i].g && SDL_GetGamepadID(s_pad[i].g) == ev->gdevice.which) {
                ctlpos_alloc_disconnect(&s_sdl_alloc, (u64)ev->gdevice.which);
                ctlpos_alloc_disconnect(&s_sdlgc_alloc, (u64)ev->gdevice.which);
                SDL_CloseGamepad(s_pad[i].g);
                s_pad[i].g = NULL;
                SDL_Log("input: pad %d disconnected", i + 1);
            }
    } else if (ev->type == SDL_EVENT_GAMEPAD_AXIS_MOTION || ev->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || ev->type == SDL_EVENT_GAMEPAD_BUTTON_UP) {
        // the slot's state as of this event, at its time (time-stamped samples)
        const SDL_JoystickID id = ev->type == SDL_EVENT_GAMEPAD_AXIS_MOTION ? ev->gaxis.which : ev->gbutton.which;
        for (int i = 0; i < MAX_PADS; i++) {
            if (!s_pad[i].g || s_pad[i].gc >= 0 || s_pad[i].rt >= 0 || SDL_GetGamepadID(s_pad[i].g) != id) continue;
            SdlRaw *r = &s_shadow[i];
            if (ev->type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
                if (ev->gaxis.axis < SDL_GAMEPAD_AXIS_COUNT) r->axis[ev->gaxis.axis] = ev->gaxis.value;
            } else if (ev->gbutton.button < SDL_GAMEPAD_BUTTON_COUNT) {
                const u32 bit = 1u << ev->gbutton.button;
                r->buttons = ev->gbutton.down ? r->buttons | bit : r->buttons & ~bit;
            }
            stamp_sdl(i, ev->common.timestamp);
        }
    }
}

// The adapter's ports take free slots as controllers are plugged in, and leave them when unplugged.
static void sync_gc_slots(void)
{
    GcStatus st;
    for (int i = 0; i < MAX_PADS; i++)
        if (s_pad[i].gc >= 0 && !gcadapter_status(s_pad[i].gc, &st)) {
            SDL_Log("input: pad %d (adapter port %d) disconnected", i + 1, (int)s_pad[i].gc + 1);
            s_pad[i].gc = -1;
        }
    for (s8 p = 0; p < GC_PORTS; p++) {
        if (!gcadapter_status(p, &st)) continue;
        bool have = false;
        for (int i = 0; i < MAX_PADS; i++) have |= s_pad[i].gc == p;
        for (int i = 0; i < MAX_PADS && !have; i++)
            if (!slot_used(i)) {
                s_pad[i].gc = p;
                have = true;
                SDL_Log("input: pad %d = GameCube adapter port %d", i + 1, (int)p + 1);
            }
    }
}

// The router's ports likewise; port p prefers slot p (so --padrouter's port 1 is P1's pad 1 by default).
static void sync_rt_slots(void)
{
    GcStatus st;
    for (int i = 0; i < MAX_PADS; i++)
        if (s_pad[i].rt >= 0 && !prclient_status(s_pad[i].rt, &st)) {
            SDL_Log("input: pad %d (padrouter port %d) gone", i + 1, (int)s_pad[i].rt + 1);
            s_pad[i].rt = -1;
        }
    for (s8 p = 0; p < PL_PORTS; p++) {
        if (!prclient_status(p, &st)) continue;
        bool have = false;
        for (int i = 0; i < MAX_PADS; i++) have |= s_pad[i].rt == p;
        if (!have && p < MAX_PADS && !slot_used(p)) {
            s_pad[p].rt = p;
            have = true;
            SDL_Log("input: pad %d = padrouter port %d", (int)p + 1, (int)p + 1);
        }
        for (int i = 0; i < MAX_PADS && !have; i++)
            if (!slot_used(i)) {
                s_pad[i].rt = p;
                have = true;
                SDL_Log("input: pad %d = padrouter port %d", i + 1, (int)p + 1);
            }
    }
}

void input_frame(u64 now_ns, InputNav *nav)
{
    gcadapter_poll(now_ns);
    sync_gc_slots();
    prclient_poll(now_ns);
    sync_rt_slots();
    // The overlay's pad navigation for adapter and router pads (SDL gamepads send button events instead)
    u16 held = 0;
    GcStatus st;
    for (int i = 0; i < MAX_PADS; i++) {
        if (s_pad[i].gc >= 0 && gcadapter_status(s_pad[i].gc, &st)) held |= st.buttons;
        if (s_pad[i].rt >= 0 && prclient_status(s_pad[i].rt, &st)) held |= st.buttons;
    }
    u16 down = held & (u16)~s_nav_prev;
    s_nav_prev = held;
    memset(nav, 0, sizeof *nav);
    nav->dy = (down & PAD_DUP) ? -1 : (down & PAD_DDOWN) ? 1 : 0;
    nav->dx = (down & PAD_DLEFT) ? -1 : (down & PAD_DRIGHT) ? 1 : 0;
    nav->accept = (down & PAD_A) != 0;
    nav->back = (down & PAD_B) != 0;
    nav->start = (down & PAD_START) != 0;
}

const char *input_pad_name(int i)
{
    static char name[40];
    if (i < 0 || i >= MAX_PADS) return NULL;
    if (s_pad[i].gc >= 0) {
        snprintf(name, sizeof name, "GC ADAPTER PORT %d", (int)s_pad[i].gc + 1);
        return name;
    }
    if (s_pad[i].rt >= 0) {
        snprintf(name, sizeof name, "PADROUTER PORT %d", (int)s_pad[i].rt + 1);
        return name;
    }
    return s_pad[i].g ? SDL_GetGamepadName(s_pad[i].g) : NULL;
}

static s8 clamp127(s32 v) { return (s8)(v > 127 ? 127 : v < -127 ? -127 : v); }

static s32 axis127(Sint16 v) { return v >= 0 ? (s32)v * 127 / 32767 : (s32)v * 127 / 32768; }

// The keys of a layout held now, as ctlp_key_stick takes them (CTLK_*), from the keyboard state k and the keys m.
static u32 keys_bits(const bool *k, const s32 *m)
{
    static const s8 kBit[KEY_BINDS] = { 0, 1, 2, 3, 4, -1, -1, -1, 7, -1, 8, 9, 10, 11, -1, 5, 6 };   // (action -> CTLK bit)
    u32 held = 0;
    for (s32 a = 0; a < KEY_BINDS; a++)
        if (kBit[a] >= 0 && k[m[a]]) held |= 1u << kBit[a];
    return held;
}

// A full tilt in the frame's bytes for `game`: Melee and Brawl read the pad's byte as the GameCube's (80 a full tilt: Melee's
// clamp to 80, Brawl's raw x 0.0125), the others as a fraction of 127 (SSB64 x 80 / 127, Smash 4 / 127.5, Ultimate its own
// curve). So a key's strength (a fraction of a full tilt, ctlprofile.h CTLA_*) is the same tilt in every game; HayBox's Melee
// values give HayBox's bytes exactly. Outside a match (menus): 127.
static f32 keys_full(s32 game) { return game == MGAME_MELEE || game == MGAME_BRAWL ? 80.0F : 127.0F; }
static s32 keys_byte(f32 v) { return v >= 0.0F ? (s32)(v + 0.5F) : -(s32)(-v + 0.5F); }

// The keyboard names actions (shield, grab); which pad buttons they are depends on the game the
// player plays: SSB64 reads L as its Z shield and, in its GameCube layout (the default; ssb64_game.c
// input_from_pad), Z as its grab (the N64 R; the classic N64 layout grabs with R, which this key doesn't
// follow: the controls profile's layout is not known here), Melee grabs with Z and shields with
// L/R (the walk key with shield is an analog light shield, no digital click), Brawl grabs with Z
// (its attack + guard) and shields with L/R, analog or not (it has no light shield); Smash 4 reads a
// GameCube pad the same way (Z grab, L/R shield past 30% of the trigger, no light shield), and so does
// Ultimate.
static void keys(const bool *k, const s32 *m, const CtlProfile *lay, s32 game, PadContrib *a)
{
    // m: scancodes by KEY_BINDS (stick L R D U, walk, A, B, jump, shield, grab, C L R D U, start, MOD X, MOD Y), the layout's
    // (settings.c's default where unset)
    const u32 held = keys_bits(k, m);
    f32 fx, fy;
    ctlp_key_stick(lay, held, &fx, &fy);   // (the angles, the modifiers, neutral SOCD, the walk lean)
    a->sx += keys_byte(fx * keys_full(game)), a->sy += keys_byte(fy * keys_full(game));
    if (k[m[5]]) a->buttons |= PAD_A;
    if (k[m[6]]) a->buttons |= PAD_B;
    if (k[m[7]]) a->buttons |= PAD_X;
    // every game grabs with Z (SSB64 in its GameCube layout)
    bool melee = game == MGAME_MELEE;
    if (k[m[8]] && melee && k[m[4]]) { if (a->l < 100) a->l = 100; }   // Melee light shield
    else if (k[m[8]]) { a->buttons |= PAD_L; a->l = 255; }
    if (k[m[9]]) a->buttons |= PAD_Z;
    if (!ctlp_key_cstick_taken(held)) {   // (one modifier held: the C keys pick the stick's angle instead)
        a->cx += (k[m[11]] ? 127 : 0) - (k[m[10]] ? 127 : 0);
        a->cy += (k[m[13]] ? 127 : 0) - (k[m[12]] ? 127 : 0);
    }
    if (k[m[14]]) a->buttons |= PAD_START;
}

// A GameCube pad under one of SDL's own drivers (the Wii U adapter's ports with the direct reader off or given up; an adapter in
// PC mode; the Switch 2's GameCube controller): the triggers' clicks are SDL's misc3 (left) and misc4 (right), by SDL's convention
// for GameCube-style pads (SDL_gamepad.c: the adapter's mapping string has misc3:b11 misc4:b10, its driver's TRIGGERLEFT and
// TRIGGERRIGHT). Asked of the mapping, not the device: the same adapter under a mapping without them (a generic one) has no click to
// read, and taking the absent buttons as released clicks would leave Melee without an air dodge; its clicks then come from the
// analog travel (gcpad_triggers). The axes stay SDL-calibrated (gcadapter.h).
static bool sdl_has_gc_clicks(SDL_Gamepad *g)
{
    return SDL_GetGamepadType(g) == SDL_GAMEPAD_TYPE_GAMECUBE && SDL_GamepadHasButton(g, SDL_GAMEPAD_BUTTON_MISC3) &&
           SDL_GamepadHasButton(g, SDL_GAMEPAD_BUTTON_MISC4);
}

// The Wii U adapter's port through SDL (its position is an adapter port's: ctlpos.h).
static bool sdl_is_adapter_port(SDL_Gamepad *g)
{
    return SDL_GetGamepadVendor(g) == 0x057e && SDL_GetGamepadProduct(g) == 0x0337;
}

// An SDL gamepad's state now (its newest pump's), as SdlRaw.
static void sdl_raw_now(SDL_Gamepad *g, SdlRaw *r)
{
    memset(r, 0, sizeof *r);
    for (int x = 0; x < SDL_GAMEPAD_AXIS_COUNT; x++) r->axis[x] = SDL_GetGamepadAxis(g, (SDL_GamepadAxis)x);
    for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; b++)
        if (SDL_GetGamepadButton(g, (SDL_GamepadButton)b)) r->buttons |= 1u << b;
}

static void shadow_fill(int slot)
{
    if (s_pad[slot].g) sdl_raw_now(s_pad[slot].g, &s_shadow[slot]);
}

static void pad_raw(SDL_Gamepad *g, const SdlRaw *r, s32 game, PadContrib *a)
{
#define BTN(b) ((r->buttons >> (b)) & 1u)
    a->sx += axis127(r->axis[SDL_GAMEPAD_AXIS_LEFTX]);
    a->sy -= axis127(r->axis[SDL_GAMEPAD_AXIS_LEFTY]); // SDL +y is down
    a->cx += axis127(r->axis[SDL_GAMEPAD_AXIS_RIGHTX]);
    a->cy -= axis127(r->axis[SDL_GAMEPAD_AXIS_RIGHTY]);
    s32 tl = r->axis[SDL_GAMEPAD_AXIS_LEFT_TRIGGER] * 255 / 32767;
    s32 tr = r->axis[SDL_GAMEPAD_AXIS_RIGHT_TRIGGER] * 255 / 32767;
    s32 lc = -1, rc = -1;   // no click bits: gcpad_triggers derives them from the analog value
    if (sdl_has_gc_clicks(g)) {
        lc = BTN(SDL_GAMEPAD_BUTTON_MISC3) ? 1 : 0;
        rc = BTN(SDL_GAMEPAD_BUTTON_MISC4) ? 1 : 0;
    }
    gcpad_triggers(game, tl, tr, lc, rc, a);
    // Face buttons by printed label, falling back to position (slosh main.c).
    static const SDL_GamepadButton faces[4] = { SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST,
                                                SDL_GAMEPAD_BUTTON_NORTH };
    static const u16 by_pos[4] = { PAD_A, PAD_B, PAD_X, PAD_Y };
    for (int i = 0; i < 4; i++) {
        if (!BTN(faces[i])) continue;
        switch (SDL_GetGamepadButtonLabel(g, faces[i])) {
        case SDL_GAMEPAD_BUTTON_LABEL_A: a->buttons |= PAD_A; break;
        case SDL_GAMEPAD_BUTTON_LABEL_B: a->buttons |= PAD_B; break;
        case SDL_GAMEPAD_BUTTON_LABEL_X: a->buttons |= PAD_X; break;
        case SDL_GAMEPAD_BUTTON_LABEL_Y: a->buttons |= PAD_Y; break;
        default: a->buttons |= by_pos[i]; break;
        }
    }
    if (BTN(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)) a->buttons |= PAD_Z;
    if (BTN(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER)) a->buttons |= PAD_L;
    if (BTN(SDL_GAMEPAD_BUTTON_START)) a->buttons |= PAD_START;
    if (BTN(SDL_GAMEPAD_BUTTON_DPAD_UP)) a->buttons |= PAD_DUP;
    if (BTN(SDL_GAMEPAD_BUTTON_DPAD_DOWN)) a->buttons |= PAD_DDOWN;
    if (BTN(SDL_GAMEPAD_BUTTON_DPAD_LEFT)) a->buttons |= PAD_DLEFT;
    if (BTN(SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) a->buttons |= PAD_DRIGHT;
#undef BTN
}



// The position of pad slot i's device (ctlpos.h).
static CtlPos slot_pos(int i)
{
    if (i < 0 || i >= MAX_PADS) return (CtlPos){ 0 };
    if (s_pad[i].gc >= 0) return ctlpos_gc(0, s_pad[i].gc);   // (one adapter is read directly: adapter 1)
    if (s_pad[i].rt >= 0) return ctlpos_router(s_pad[i].rt);
    if (s_pad[i].g) {
        const u64 id = (u64)SDL_GetGamepadID(s_pad[i].g);
        if (sdl_is_adapter_port(s_pad[i].g)) {
            const s32 k = ctlpos_alloc_find(&s_sdlgc_alloc, id);
            return ctlpos_gc(0, k < 0 ? 0 : k & 3);
        }
        const s32 k = ctlpos_alloc_find(&s_sdl_alloc, id);
        return ctlpos_pad(k < 0 ? 0 : k);
    }
    return (CtlPos){ 0 };
}

void input_set_layout_source(InputLayoutFn fn, void *user)
{
    s_layout_fn = fn, s_layout_user = user;
    input_layouts_reload();
}

void input_layouts_reload(void)
{
    s_lay_keys.loaded = false;
    for (s32 i = 0; i < MAX_PADS; i++) s_lay_pad[i].loaded = false;
}

bool input_take_layouts_changed(void)
{
    const bool c = s_layouts_changed;
    s_layouts_changed = false;
    return c;
}

// The layout of a device (the keyboard, a pad slot), read for its position now (NULL: no such device).
static DevLayout *dev_layout(s32 kind, s32 index)
{
    DevLayout *L;
    CtlPos pos;
    if (kind == INPUT_DEV_KEYBOARD) {
        if (index != 0) return NULL;   // (one keyboard: its position is keyboard.1)
        L = &s_lay_keys, pos = ctlpos_keys(0);
    } else {
        if (index < 0 || index >= MAX_PADS || !slot_used(index)) return NULL;
        L = &s_lay_pad[index], pos = slot_pos(index);
    }
    if (!L->loaded || !ctlpos_eq(L->pos, pos)) {
        L->pos = pos, L->loaded = true, L->name[0] = 0;
        ctlp_init(&L->prof, "");
        if (s_layout_fn && !s_layout_fn(s_layout_user, pos, &L->prof, L->name)) L->name[0] = 0, ctlp_init(&L->prof, "");
        for (s32 g = 0; g < MGAME_COUNT; g++) L->map[g] = ctlmap_resolve(&L->prof, g);
        L->st.held = 0;
        s_layouts_changed = true;
    }
    return L;
}

// A keyboard layout's keys (ctlprofile.h CtlProfile.keys), the default where unset.
static void layout_keys(const CtlProfile *p, s32 out[KEY_BINDS])
{
    const s32 *def = settings_default_keys();
    for (s32 a = 0; a < KEY_BINDS; a++) out[a] = p && p->keys[a] > 0 && p->keys[a] < SDL_SCANCODE_COUNT ? p->keys[a] : def[a];
}

u32 input_keys_held(const CtlProfile *lay)
{
    s32 m[KEY_BINDS], nk = 0;
    layout_keys(lay, m);
    const bool *k = SDL_GetKeyboardState(&nk);
    if (!k) return 0;
    for (s32 a = 0; a < KEY_BINDS; a++)
        if (m[a] >= nk) return 0;
    return keys_bits(k, m);
}

// One device's frame (the keyboard, or a gamepad slot) with its own layout applied for `game` (st: the press-edge memory to
// use; NULL the layout's own), false if absent.
static bool device_frame(const bool *k, s32 kind, s32 index, s32 game, CtlMapState *st, PadFrame *out)
{
    DevLayout *L = dev_layout(kind, index);
    if (!L) return false;
    PadContrib a = { 0 };
    if (kind == INPUT_DEV_KEYBOARD) {
        s32 m[KEY_BINDS];
        layout_keys(&L->prof, m);
        keys(k, m, &L->prof, game, &a);
    } else {
        gcpad_set_brawl_partial_shield(!L->map[MGAME_BRAWL].brawl_click);   // (Brawl's trigger: the layout's TRIGGER SHIELD)
        GcStatus gs;
        if (s_pad[index].gc >= 0 && (s_poll_take ? gcadapter_status_take(s_pad[index].gc, &gs) : gcadapter_status(s_pad[index].gc, &gs)))
            gcpad_contrib(&gs, game, &a);
        else if (s_pad[index].rt >= 0 && prclient_status(s_pad[index].rt, &gs)) gcpad_contrib(&gs, game, &a);
        else if (s_pad[index].g) {
            SdlRaw r;
            sdl_raw_now(s_pad[index].g, &r);
            if (s_poll_take) {   // (the presses since the last poll)
                const u32 held = (u32)SDL_SetAtomicInt(&s_btn_latch[index], 0);
                if ((u32)SDL_GetTicks() - SDL_GetAtomicU32(&s_btn_latch_ms[index]) < LATCH_MS) r.buttons |= held;
            }
            pad_raw(s_pad[index].g, &r, game, &a);
            s_pre_sdl_buttons = r.buttons, s_pre_sdl_lt = r.axis[SDL_GAMEPAD_AXIS_LEFT_TRIGGER], s_pre_sdl_rt = r.axis[SDL_GAMEPAD_AXIS_RIGHT_TRIGGER];
        } else return false;
    }
    to_frame(&a, out);
    s_pre_layout = *out;
    if (game >= 0 && game < MGAME_COUNT) ctlmap_apply(&L->map[game], game, st ? st : &L->st, out);
    return true;
}

// Two devices on one player: the sticks summed (clamped), the triggers' larger, the buttons together.
static void merge(PadFrame *acc, const PadFrame *f)
{
    acc->sx = clamp127((s32)acc->sx + f->sx), acc->sy = clamp127((s32)acc->sy + f->sy);
    acc->cx = clamp127((s32)acc->cx + f->cx), acc->cy = clamp127((s32)acc->cy + f->cy);
    acc->l = f->l > acc->l ? f->l : acc->l;
    acc->r = f->r > acc->r ? f->r : acc->r;
    acc->buttons |= f->buttons;
}

static void to_frame(const PadContrib *a, PadFrame *p)
{
    p->sx = clamp127(a->sx);
    p->sy = clamp127(a->sy);
    p->cx = clamp127(a->cx);
    p->cy = clamp127(a->cy);
    p->l = (u8)(a->l > 255 ? 255 : a->l);
    p->r = (u8)(a->r > 255 ? 255 : a->r);
    p->buttons = a->buttons;
    pad_sanitize(p);
}

s32 input_devices(InputDevice *out, s32 cap)
{
    s32 n = 0;
    if (n < cap) {   // (one keyboard: one player's, 2026-12-31)
        out[n] = (InputDevice){ INPUT_DEV_KEYBOARD, 0, -1, -1, { 0 }, ctlpos_keys(0) };
        snprintf(out[n].name, sizeof out[n].name, "KEYBOARD");
        n++;
    }
    for (s32 i = 0; i < MAX_PADS && n < cap; i++) {
        if (!slot_used(i)) continue;
        const char *nm = input_pad_name(i);
        out[n] = (InputDevice){ INPUT_DEV_PAD, i, s_pad[i].gc, s_pad[i].rt, { 0 }, slot_pos(i) };
        snprintf(out[n].name, sizeof out[n].name, "%.40s", nm ? nm : "GAMEPAD");
        n++;
    }
    return n;
}

s32 input_device_player(const LocalSettings *s, s32 kind, s32 index)
{
    for (s32 p = 0; p < LOCAL_PLAYERS; p++)
        if (kind == INPUT_DEV_KEYBOARD ? s->player[p].keys == index : s->player[p].pad == index) return p;
    return -1;
}

bool input_device_state(const LocalSettings *s, s32 kind, s32 index, s32 game, PadFrame *out)
{
    (void)s;
    memset(out, 0, sizeof *out);
    CtlMapState st = { 0 };   // (a look at the device: input_poll's edge memory is left alone)
    return device_frame(SDL_GetKeyboardState(NULL), kind, index, game, &st, out);
}

bool input_player_layout(const LocalSettings *s, s32 player, CtlProfile *out, char name[CTLN_LEN])
{
    ctlp_init(out, "");
    name[0] = 0;
    if (player < 0 || player >= LOCAL_PLAYERS) return false;
    const PlayerBinding *b = &s->player[player];
    const DevLayout *L = NULL;
    if (b->pad >= 0 && b->pad < MAX_PADS && slot_used(b->pad)) L = dev_layout(INPUT_DEV_PAD, b->pad);
    if ((!L || !L->name[0]) && b->keys == 0) {
        const DevLayout *K = dev_layout(INPUT_DEV_KEYBOARD, b->keys);
        if (!L || (K && K->name[0])) L = K;
    }
    if (!L) return false;
    *out = L->prof;
    snprintf(name, CTLN_LEN, "%s", L->name);
    return name[0] != 0;
}

void input_set_log(bool on)
{
    s_log = on;
    memset(s_log_have, 0, sizeof s_log_have);
    gcadapter_set_log(on);
}

bool input_log_on(void) { return s_log; }

// The input log's player line (inputlog.h): the pad device's frame before its layout (NULL: the keyboard alone), the player's
// frame after it (both devices merged), and for an SDL gamepad the SDL buttons and trigger axes it was read from.
static void log_player(s32 i, const PlayerBinding *b, s32 game, const PadFrame *dev, const PadFrame *out)
{
    if (s_log_have[i] && !inputlog_pad_due(&s_log_last[i], out)) return;
    s_log_last[i] = *out, s_log_have[i] = true;
    char d[160] = "", o[160], from[64] = "", sdl[400] = "";
    inputlog_pad(out, o, sizeof o);
    if (dev) {
        char t[150];
        inputlog_pad(dev, t, sizeof t);
        snprintf(d, sizeof d, "device %s | ", t);
        const char *nm = input_pad_name(b->pad);
        snprintf(from, sizeof from, "pad %d %s", (int)b->pad + 1, nm ? nm : "?");
        if (s_pad[b->pad].g && s_pad[b->pad].gc < 0 && s_pad[b->pad].rt < 0) {   // (an SDL gamepad: what SDL said)
            size_t k = (size_t)snprintf(sdl, sizeof sdl, " | sdl");
            for (int x = 0; x < SDL_GAMEPAD_BUTTON_COUNT && k < sizeof sdl; x++)
                if (s_pre_sdl_buttons >> x & 1u) {
                    const char *bn = SDL_GetGamepadStringForButton((SDL_GamepadButton)x);
                    k += (size_t)snprintf(sdl + k, sizeof sdl - k, " %s", bn ? bn : "?");
                }
            if (k < sizeof sdl) snprintf(sdl + k, sizeof sdl - k, " lefttrigger %d righttrigger %d", (int)s_pre_sdl_lt, (int)s_pre_sdl_rt);
        }
    } else snprintf(from, sizeof from, "keyboard");
    SDL_Log("inputlog: %.3f s P%d %s, %s: %slayout %s%s", (double)SDL_GetTicksNS() / 1e9, (int)i + 1, from,
            game >= 0 && game < MGAME_COUNT ? kManifestGameKeys[game] : "-", d, o, sdl);
}

void input_poll(const LocalSettings *s, const u8 games[LOCAL_PLAYERS], PadFrame out[LOCAL_PLAYERS])
{
    // The newest device state right before the tick: SDL's joysticks (SDL_PumpEvents updates them)
    // and the adapter's queued reports.
    SDL_PumpEvents();
    u64 now = SDL_GetTicksNS();
    gcadapter_poll(now);
    sync_gc_slots();
    prclient_poll(now);
    sync_rt_slots();
    if (!s_latch_watch) s_latch_watch = SDL_AddEventWatch(latch_watch, NULL);
    int nk = 0;
    const bool *ks = SDL_GetKeyboardState(&nk);
    static bool k[SDL_SCANCODE_COUNT];   // the keys down now, and those pressed since the last poll
    const u32 now_ms = (u32)SDL_GetTicks();
    for (int i = 0; i < SDL_SCANCODE_COUNT; i++) k[i] = (i < nk && ks[i]) || (s_key_latch[i] && now_ms - s_key_latch[i] < LATCH_MS);
    memset(s_key_latch, 0, sizeof s_key_latch);
    s_poll_take = true;
    for (int i = 0; i < LOCAL_PLAYERS; i++) {
        const PlayerBinding *b = &s->player[i];
        PadFrame *p = &out[i], f;
        memset(p, 0, sizeof *p);
        // each device with its own name's layout for its type (button actions, deadzone, keys: ctlmap.h), then merged. (The
        // C-stick goes on the wire as it is: what it does is the player's sim option, SmInputOpts.cstick.)
        if (b->keys == 0 && device_frame(k, INPUT_DEV_KEYBOARD, 0, games[i], NULL, &f)) merge(p, &f);
        PadFrame dev;
        bool pad_in = false;
        if (b->pad >= 0 && b->pad < MAX_PADS && device_frame(k, INPUT_DEV_PAD, b->pad, games[i], NULL, &f)) merge(p, &f), dev = s_pre_layout, pad_in = true;
        pad_sanitize(p);
        if (s_log && (pad_in || b->keys == 0)) log_player(i, b, games[i], pad_in ? &dev : NULL, p);
    }
    s_poll_take = false;
}

// --- time-stamped samples (input.h) --------------------------------------------------------------------------------------------------

#define STAMP_RING 512
#define SAMPLER_NS 1000000ull   // the sampler thread's period

typedef struct RawSample {
    u64 ns;
    SdlRaw sdl;    // (an SDL gamepad's)
    GcStatus gc;   // (an adapter or router port's)
} RawSample;
typedef struct StampRing {
    RawSample s[STAMP_RING];
    u32 head, n;        // the oldest not yet drained, the count
    RawSample last;     // the newest pushed (drained or not): a sample equal to it is no change
    bool have_last;
} StampRing;
enum { SRC_SDL, SRC_GC, SRC_RT, SRC_COUNT };   // rings by source: SDL by slot, the adapter and the router by port
_Static_assert(GC_PORTS <= MAX_PADS && PL_PORTS <= MAX_PADS, "a ring per port");
static StampRing s_ring[SRC_COUNT][MAX_PADS];
static SDL_Mutex *s_stamp_mu;
static SDL_AtomicInt s_stamping;      // begun (the hooks push)
static SDL_AtomicInt s_sampler_run;
static SDL_Thread *s_sampler;
static s32 s_stamp_users;
static SDL_AtomicInt s_period_us;     // the sampler's measured period

static void ring_push(StampRing *r, u64 ns, const SdlRaw *sdl, const GcStatus *gc)
{
    RawSample x;
    memset(&x, 0, sizeof x);
    x.ns = ns;
    if (sdl) x.sdl = *sdl;
    if (gc) x.gc = *gc;
    SDL_LockMutex(s_stamp_mu);
    const bool same = r->have_last && !memcmp(&r->last.sdl, &x.sdl, sizeof x.sdl) && !memcmp(&r->last.gc, &x.gc, sizeof x.gc);
    if (!same) {   // (an adapter reports every few ms whether or not anything moved: only changes are kept)
        RawSample *q = r->n ? &r->s[(r->head + r->n - 1) % STAMP_RING] : NULL;
        if (q && ns <= q->ns) {
            q->sdl = x.sdl, q->gc = x.gc;   // (the same instant: its newest state; an older one can't go behind)
        } else {
            if (r->n == STAMP_RING) r->head = (r->head + 1) % STAMP_RING, r->n--;
            r->s[(r->head + r->n++) % STAMP_RING] = x;
        }
        r->last = x, r->have_last = true;
    }
    SDL_UnlockMutex(s_stamp_mu);
}

static void stamp_sdl(int slot, u64 ns)
{
    if (SDL_GetAtomicInt(&s_stamping)) ring_push(&s_ring[SRC_SDL][slot], ns, &s_shadow[slot], NULL);
}

static void stamp_gc(s32 port, u64 ns, const GcStatus *st)
{
    if (port >= 0 && port < GC_PORTS && SDL_GetAtomicInt(&s_stamping)) ring_push(&s_ring[SRC_GC][port], ns, NULL, st);
}

static void stamp_rt(s32 port, u64 ns, const GcStatus *st)
{
    if (port >= 0 && port < PL_PORTS && SDL_GetAtomicInt(&s_stamping)) ring_push(&s_ring[SRC_RT][port], ns, NULL, st);
}

// Every millisecond: SDL reads its joysticks (their events stamped now) and the adapter's queued reports are read (stamped now).
static int SDLCALL sampler_main(void *user)
{
    (void)user;
    u64 last = SDL_GetTicksNS();
    f64 avg = (f64)SAMPLER_NS;
    while (SDL_GetAtomicInt(&s_sampler_run)) {
        SDL_UpdateJoysticks();
        const u64 now = SDL_GetTicksNS();
        gcadapter_pump(now);
        avg += ((f64)(now - last) - avg) * 0.01, last = now;
        SDL_SetAtomicInt(&s_period_us, (int)(avg / 1000.0));
        SDL_DelayPrecise(SAMPLER_NS);
    }
    return 0;
}

void input_stamp_begin(void)
{
    if (s_stamp_users++) return;
    if (!s_stamp_mu) s_stamp_mu = SDL_CreateMutex();
    SDL_LockMutex(s_stamp_mu);
    memset(s_ring, 0, sizeof s_ring);
    SDL_UnlockMutex(s_stamp_mu);
    for (int i = 0; i < MAX_PADS; i++) shadow_fill(i);
    gcadapter_set_sample_hook(stamp_gc);
    prclient_set_sample_hook(stamp_rt);
    SDL_SetAtomicInt(&s_stamping, 1);
    SDL_SetAtomicInt(&s_sampler_run, 1);
    s_sampler = SDL_CreateThread(sampler_main, "input sampler", NULL);
    if (!s_sampler) {
        SDL_SetAtomicInt(&s_sampler_run, 0);
        SDL_Log("input: no sampler thread (%s): SDL pads and the adapter are timed by the frame", SDL_GetError());
    }
}

void input_stamp_end(void)
{
    if (s_stamp_users <= 0 || --s_stamp_users) return;
    SDL_SetAtomicInt(&s_stamping, 0);
    SDL_SetAtomicInt(&s_sampler_run, 0);
    if (s_sampler) SDL_WaitThread(s_sampler, NULL), s_sampler = NULL;
    SDL_SetAtomicInt(&s_period_us, 0);
    gcadapter_set_sample_hook(NULL);
    prclient_set_sample_hook(NULL);
}

// --- (dev) the scripted virtual gamepad ----------------------------------------------------------------------------------------------

typedef struct VpadEv { f64 ms; u32 buttons; s16 sx; } VpadEv;
static struct {
    VpadEv ev[256];
    s32 n;
    u32 quit_ms;
    u64 t0;
    SDL_Joystick *joy;
} s_vpad;

static int SDLCALL vpad_main(void *user)
{
    (void)user;
    for (s32 i = 0; i < s_vpad.n; i++) {
        const u64 at = s_vpad.t0 + (u64)(s_vpad.ev[i].ms * 1e6);
        const u64 now = SDL_GetTicksNS();
        if (at > now) SDL_DelayPrecise(at - now);
        for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; b++) SDL_SetJoystickVirtualButton(s_vpad.joy, b, (s_vpad.ev[i].buttons >> b) & 1u);
        SDL_SetJoystickVirtualAxis(s_vpad.joy, SDL_GAMEPAD_AXIS_LEFTX, s_vpad.ev[i].sx);
        fprintf(stderr, "vpad: %.3f applied at %llu\n", s_vpad.ev[i].ms, (unsigned long long)SDL_GetTicksNS());
    }
    if (s_vpad.quit_ms) {
        SDL_Delay(s_vpad.quit_ms);
        SDL_Event q;
        SDL_zero(q);
        q.type = SDL_EVENT_QUIT;
        SDL_PushEvent(&q);
    }
    return 0;
}

bool input_dev_vpad(const char *script, u32 quit_ms)
{
    s_vpad.n = 0;
    for (const char *p = script; p && *p && s_vpad.n < 256;) {
        char item[64];
        const size_t len = strcspn(p, ";");
        snprintf(item, sizeof item, "%.*s", (int)(len < sizeof item - 1 ? len : sizeof item - 1), p);
        p += len + (p[len] ? 1 : 0);
        double ms = 0;
        char keys[16] = "-";
        int sx = 0;
        if (sscanf(item, "%lf:%15[^:]:%d", &ms, keys, &sx) < 2) continue;
        VpadEv *e = &s_vpad.ev[s_vpad.n++];
        e->ms = ms, e->sx = (s16)(sx >= 0 ? sx * 32767 / 127 : sx * 32768 / 127), e->buttons = 0;
        static const struct { char c; int b; } kMap[] = { { 'A', SDL_GAMEPAD_BUTTON_SOUTH }, { 'B', SDL_GAMEPAD_BUTTON_EAST }, { 'X', SDL_GAMEPAD_BUTTON_WEST },
                                                          { 'Y', SDL_GAMEPAD_BUTTON_NORTH }, { 'Z', SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER },
                                                          { 'L', SDL_GAMEPAD_BUTTON_LEFT_SHOULDER }, { 'S', SDL_GAMEPAD_BUTTON_START } };
        for (const char *k = keys; *k; k++)
            for (size_t j = 0; j < sizeof kMap / sizeof kMap[0]; j++)
                if (*k == kMap[j].c) e->buttons |= 1u << kMap[j].b;
    }
    if (!s_vpad.n) return false;
    SDL_VirtualJoystickDesc d;
    SDL_INIT_INTERFACE(&d);
    d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    d.naxes = SDL_GAMEPAD_AXIS_COUNT, d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    d.name = "smashengine test pad";
    const SDL_JoystickID id = SDL_AttachVirtualJoystick(&d);
    s_vpad.joy = id ? SDL_OpenJoystick(id) : NULL;
    if (!s_vpad.joy) return SDL_Log("vpad: no virtual joystick: %s", SDL_GetError()), false;
    s_vpad.quit_ms = quit_ms, s_vpad.t0 = SDL_GetTicksNS();
    SDL_Thread *t = SDL_CreateThread(vpad_main, "vpad", NULL);
    if (t) SDL_DetachThread(t);
    fprintf(stderr, "vpad: %d events from %llu\n", (int)s_vpad.n, (unsigned long long)s_vpad.t0);
    return t != NULL;
}

static void stamp_shutdown(void)
{
    if (s_stamp_users > 0) s_stamp_users = 1, input_stamp_end();
}

f64 input_stamp_period_ms(void) { return s_sampler ? (f64)SDL_GetAtomicInt(&s_period_us) / 1000.0 : 0.0; }

InputTiming input_stamp_timing(s32 slot)
{
    if (slot < 0 || slot >= MAX_PADS || !SDL_GetAtomicInt(&s_stamping) || !slot_used(slot)) return INPUT_TIMING_FRAME;
    if (s_pad[slot].gc >= 0) return s_sampler ? INPUT_TIMING_ADAPTER : INPUT_TIMING_FRAME;
    if (s_pad[slot].rt >= 0) return prclient_stamped() ? INPUT_TIMING_ROUTER : INPUT_TIMING_FRAME;
    return s_sampler ? INPUT_TIMING_EVENTS : INPUT_TIMING_FRAME;   // (without the thread SDL stamps them at the frame's pump)
}

const char *input_timing_key(InputTiming t)
{
    static const char *const k[INPUT_TIMING_COUNT] = { "frame", "events", "adapter", "router" };
    return t >= 0 && t < INPUT_TIMING_COUNT ? k[t] : "frame";
}

const char *input_timing_label(InputTiming t)
{
    static const char *const k[INPUT_TIMING_COUNT] = { "frame poll", "SDL event times", "adapter report times", "router packet times" };
    return t >= 0 && t < INPUT_TIMING_COUNT ? k[t] : "frame poll";
}

s32 input_stamp_drain(const LocalSettings *s, s32 slot, s32 game, InputStamped *out, s32 cap)
{
    const InputTiming tm = input_stamp_timing(slot);
    if (tm == INPUT_TIMING_FRAME || cap <= 0) return 0;
    StampRing *r = tm == INPUT_TIMING_EVENTS ? &s_ring[SRC_SDL][slot] : tm == INPUT_TIMING_ADAPTER ? &s_ring[SRC_GC][s_pad[slot].gc] : &s_ring[SRC_RT][s_pad[slot].rt];
    static RawSample buf[STAMP_RING];   // (the main thread's)
    SDL_LockMutex(s_stamp_mu);
    const s32 n = (s32)r->n < cap ? (s32)r->n : cap, skip = (s32)r->n - n;   // (more than cap: the newest)
    for (s32 i = 0; i < n; i++) buf[i] = r->s[(r->head + (u32)(skip + i)) % STAMP_RING];
    r->head = 0, r->n = 0;
    SDL_UnlockMutex(s_stamp_mu);
    (void)s;
    s32 k = 0;
    DevLayout *L = dev_layout(INPUT_DEV_PAD, slot);
    if (L) gcpad_set_brawl_partial_shield(!L->map[MGAME_BRAWL].brawl_click);
    CtlMapState cst = { 0 };
    for (s32 i = 0; i < n; i++) {
        PadContrib c = { 0 };
        if (tm == INPUT_TIMING_EVENTS) {
            if (!s_pad[slot].g) break;
            pad_raw(s_pad[slot].g, &buf[i].sdl, game, &c);
        } else
            gcpad_contrib(&buf[i].gc, game, &c);
        out[k].ns = buf[i].ns;
        to_frame(&c, &out[k].pad);
        if (L && game >= 0 && game < MGAME_COUNT) ctlmap_apply(&L->map[game], game, &cst, &out[k].pad);
        k++;
    }
    return k;
}
