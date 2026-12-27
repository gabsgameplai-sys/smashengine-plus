// padlink.c — the pad router's wire formats and routing rules (see padlink.h).
#include "padlink.h"

#include <stdio.h>
#include <string.h>

const char *const kPlModeNames[PL_MODE_COUNT] = { "engine", "emu", "mirror" };

s32 pl_mode_parse(const char *s)
{
    if (!s) return -1;
    if (!strcmp(s, "engine") || !strcmp(s, "smashengine") || !strcmp(s, "app")) return PL_TO_ENGINE;
    if (!strcmp(s, "emu") || !strcmp(s, "emulator")) return PL_TO_EMU;
    if (!strcmp(s, "mirror") || !strcmp(s, "both")) return PL_TO_MIRROR;
    return -1;
}

// --- routing ---------------------------------------------------------------------------------------

void plr_init(PlRouter *r, s32 mode)
{
    memset(r, 0, sizeof *r);
    r->mode = (u8)(mode >= 0 && mode < PL_MODE_COUNT ? mode : PL_TO_ENGINE);
    r->last_single = r->mode == PL_TO_EMU ? PL_TO_EMU : PL_TO_ENGINE;
}

void plr_set_mode(PlRouter *r, s32 mode)
{
    if (mode < 0 || mode >= PL_MODE_COUNT) return;
    r->mode = (u8)mode;
    if (mode != PL_TO_MIRROR) r->last_single = (u8)mode;
}

bool plr_engine_live(const PlRouter *r) { return r->mode == PL_TO_ENGINE || r->mode == PL_TO_MIRROR; }
bool plr_emu_live(const PlRouter *r) { return r->mode == PL_TO_EMU || r->mode == PL_TO_MIRROR; }

u32 plr_mark(PlRouter *r) { return ++r->markers; }

const char *const kPlSideNames[PL_SIDES] = { "engine", "emu" };

bool plr_sound_off(const PlRouter *r, s32 side)
{
    if (side < 0 || side >= PL_SIDES) return false;
    if (r->sound_set) return r->sound_off[side] != 0;
    return side == PL_SIDE_ENGINE && r->mode == PL_TO_EMU;   // the automatic rule: our app quiet while the emulator is live alone
}

bool plr_sound_set(PlRouter *r, s32 side, bool off)
{
    if (side < 0 || side >= PL_SIDES) return false;
    if (!r->sound_set) {   // explicit from now on, starting from what is heard now
        for (s32 k = 0; k < PL_SIDES; k++) r->sound_off[k] = plr_sound_off(r, k) ? 1 : 0;
        r->sound_set = 1;
    }
    if ((r->sound_off[side] != 0) == off) return false;
    r->sound_off[side] = off ? 1 : 0;
    r->sound_changes++;
    return true;
}

bool plr_sound_toggle(PlRouter *r, s32 side) { return plr_sound_set(r, side, !plr_sound_off(r, side)); }

bool plr_sound_cycle(PlRouter *r)
{
    bool e = plr_sound_off(r, PL_SIDE_ENGINE), m = plr_sound_off(r, PL_SIDE_EMU);
    // both heard -> the emulator alone (our app off) -> our app alone (the emulator off) -> both heard
    bool ne = !e && !m, nm = e && !m;
    bool a = plr_sound_set(r, PL_SIDE_ENGINE, ne), b = plr_sound_set(r, PL_SIDE_EMU, nm);
    return a || b;
}

const char *plr_sound_name(const PlRouter *r)
{
    bool e = plr_sound_off(r, PL_SIDE_ENGINE), m = plr_sound_off(r, PL_SIDE_EMU);
    return e && m ? "none" : e ? "emu only" : m ? "engine only" : "both";
}

const char *const kPlBotOpNames[PL_BOT_OP_COUNT] = { "", "on", "off", "toggle" };

s32 pl_bot_op_parse(const char *s)
{
    for (s32 i = PL_BOT_ON; s && i < PL_BOT_OP_COUNT; i++)
        if (!strcmp(s, kPlBotOpNames[i])) return i;
    return -1;
}

u8 pl_combo_bot_lanes(u16 button)
{
    switch (button) {
    case PAD_B: return 1u << 1;
    case PAD_X: return 1u << 2;
    case PAD_Y: return 1u << 3;
    case PAD_A: return PL_BOT_ALL;
    default: return 0;
    }
}

u8 pl_bot_apply(u8 cpu_lanes, u8 live, u8 lanes, s32 op)
{
    u8 m = lanes & cpu_lanes & PL_BOT_ALL;
    if (!m) return live;
    if (op == PL_BOT_ON) return live | m;
    if (op == PL_BOT_OFF) return live & (u8)~m;
    if (op != PL_BOT_TOGGLE) return live;
    if (m & (m - 1)) return (live & m) == m ? live & (u8)~m : live | m;
    return live ^ m;
}

void plr_bot(PlRouter *r, u8 lanes, s32 op)
{
    if (op <= PL_BOT_NONE || op >= PL_BOT_OP_COUNT || !(lanes & PL_BOT_ALL)) return;
    r->bot_seq++;
    r->bot_lanes = lanes & PL_BOT_ALL;
    r->bot_op = (u8)op;
}

void plr_place(PlRouter *r)
{
    r->place_seq++;
    r->places++;
}

void plr_rotate(PlRouter *r, bool prev)
{
    r->rotate_seq++;
    r->rotate_prev = prev ? 1 : 0;
    r->rotate_net += prev ? -1 : 1;
    r->rotates++;
}

s32 pl_cstick_dir(const GcStatus *s)
{
    s32 x = s->cx, y = s->cy, ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
    if (y > 0 && ax >= PL_CSTICK_DIAG && ay >= PL_CSTICK_DIAG) return x < 0 ? PL_CS_UPLEFT : PL_CS_UPRIGHT;
    if (ax >= PL_CSTICK_ON && ay <= PL_CSTICK_OFF) return x < 0 ? PL_CS_LEFT : PL_CS_RIGHT;
    if (ay >= PL_CSTICK_ON && ax <= PL_CSTICK_OFF) return y < 0 ? PL_CS_DOWN : PL_CS_UP;
    return PL_CS_NONE;
}

static const float kSpeedFactor[PL_SPEED_STEPS] = { 1.0F, 0.5F, 0.25F, 0.125F };
static const char *const kSpeedName[PL_SPEED_STEPS] = { "1x", "0.5x", "0.25x", "0.125x" };
float pl_speed_factor(s32 step) { return kSpeedFactor[step < 0 ? 0 : step >= PL_SPEED_STEPS ? PL_SPEED_STEPS - 1 : step]; }
const char *pl_speed_name(s32 step) { return kSpeedName[step < 0 ? 0 : step >= PL_SPEED_STEPS ? PL_SPEED_STEPS - 1 : step]; }

s32 pl_speed_parse(const char *s)
{
    if (!s) return -1;
    char b[16];
    snprintf(b, sizeof b, "%s", s);
    size_t n = strlen(b);
    if (n && (b[n - 1] == 'x' || b[n - 1] == 'X')) b[--n] = 0;
    if (!strcmp(b, "1") || !strcmp(b, "1.0") || !strcmp(b, "normal")) return 0;
    if (!strcmp(b, "0.5") || !strcmp(b, ".5") || !strcmp(b, "1/2")) return 1;
    if (!strcmp(b, "0.25") || !strcmp(b, ".25") || !strcmp(b, "1/4")) return 2;
    if (!strcmp(b, "0.125") || !strcmp(b, ".125") || !strcmp(b, "1/8")) return 3;
    return -1;
}

static bool speed_changed(PlRouter *r)
{
    r->speed_changes++;
    return true;
}

bool plr_speed_set(PlRouter *r, s32 step)
{
    if (step < 0 || step >= PL_SPEED_STEPS || step == r->speed) return false;
    r->speed = (u8)step;
    return speed_changed(r);
}
bool plr_speed_slower(PlRouter *r) { return plr_speed_set(r, r->speed + 1); }
bool plr_speed_faster(PlRouter *r) { return plr_speed_set(r, r->speed - 1); }
bool plr_pause_set(PlRouter *r, bool paused)
{
    if ((r->paused != 0) == paused) return false;
    r->paused = paused ? 1 : 0;
    return speed_changed(r);
}
bool plr_pause_toggle(PlRouter *r) { return plr_pause_set(r, !r->paused); }
bool plr_speed_normal(PlRouter *r)
{
    bool a = plr_speed_set(r, 0), b = plr_pause_set(r, false);
    return a || b;
}
bool plr_step(PlRouter *r, s32 n)
{
    if (n < 1) return false;
    if (n > PL_STEP_MAX) n = PL_STEP_MAX;
    plr_pause_set(r, true);   // (a step is of a paused game)
    r->step_seq = (u8)(r->step_seq + n);
    r->steps += (u32)n;
    return speed_changed(r);
}

static PlPad neutral(const PlPad *p)
{
    PlPad n;
    memset(&n, 0, sizeof n);
    n.connected = p->connected;
    return n;
}

u32 plr_update(PlRouter *r, const PlPad in[PL_PORTS], u64 now_ns, PlPad engine_out[PL_PORTS], PlPad emu_out[PL_PORTS])
{
    u32 ev = 0;
    for (s32 i = 0; i < PL_PORTS; i++) {
        const PlPad *p = &in[i];
        u16 b = p->connected ? p->st.buttons : 0;
        bool chord = (b & PL_CHORD) == PL_CHORD;
        u32 key = b & (PAD_DUP | PAD_DDOWN | PAD_DLEFT | PAD_DRIGHT | PAD_A | PAD_B | PAD_X | PAD_Y | PAD_START);
        // one key at a time: a diagonal (or a worn D-pad), two face buttons or a face button with the D-pad is no combo
        if (key & (key - 1)) key = 0;
        s32 cs = p->connected ? pl_cstick_dir(&p->st) : PL_CS_NONE;
        if (chord && (key || cs)) r->port[i].masking = true;
        if (key && cs) key = cs = 0;   // (a button with the C-stick: still masked, no combo)
        if (cs) key = PL_KEY_C | (u32)cs;
        if (!(b & PL_CHORD)) r->port[i].masking = false;   // L, R and Z all let go
        if (!chord || key != r->port[i].key) {
            r->port[i].key = chord ? key : 0;
            r->port[i].since = now_ns;
            r->port[i].fired = false;
            r->port[i].repeating = false;
        }
        // paused, C-stick right is a step: after PL_STEP_FIRST_NS held, and again every PL_STEP_REPEAT_NS
        bool step_key = chord && key == (PL_KEY_C | PL_CS_RIGHT) && r->paused;
        if (step_key && (r->port[i].fired ? r->port[i].repeating && now_ns - r->port[i].last_fire >= PL_STEP_REPEAT_NS
                                          : now_ns - r->port[i].since >= PL_STEP_FIRST_NS)) {
            r->port[i].fired = r->port[i].repeating = true;
            r->port[i].last_fire = now_ns;
            plr_step(r, 1);
            ev |= PL_EV_SPEED;
        } else if (chord && key && !step_key && !r->port[i].fired && now_ns - r->port[i].since >= PL_COMBO_NS) {
            r->port[i].fired = true;
            r->port[i].last_fire = now_ns;
            if (key == PAD_DUP) {
                plr_set_mode(r, r->mode == PL_TO_MIRROR ? r->last_single : r->mode == PL_TO_ENGINE ? PL_TO_EMU : PL_TO_ENGINE);
                ev |= PL_EV_SWITCH;
            } else if (key == PAD_DDOWN) {
                plr_set_mode(r, r->mode == PL_TO_MIRROR ? r->last_single : PL_TO_MIRROR);
                ev |= PL_EV_SWITCH;
            } else if (key == PAD_DRIGHT) {
                plr_sound_cycle(r);
                ev |= PL_EV_SOUND;
            } else if (key == PAD_START) {
                plr_place(r);
                ev |= PL_EV_PLACE;
            } else if (key == (PL_KEY_C | PL_CS_UPRIGHT) || key == (PL_KEY_C | PL_CS_UPLEFT)) {
                plr_rotate(r, key == (PL_KEY_C | PL_CS_UPLEFT));
                ev |= PL_EV_ROTATE;
            } else if (key == (PL_KEY_C | PL_CS_LEFT)) {
                if (!r->paused && plr_speed_slower(r)) ev |= PL_EV_SPEED;   // (paused: nothing; a step back is not possible)
            } else if (key == (PL_KEY_C | PL_CS_RIGHT)) {
                if (plr_speed_faster(r)) ev |= PL_EV_SPEED;
            } else if (key == (PL_KEY_C | PL_CS_DOWN)) {
                if (plr_speed_normal(r)) ev |= PL_EV_SPEED;
            } else if (key == (PL_KEY_C | PL_CS_UP)) {
                plr_pause_toggle(r);
                ev |= PL_EV_SPEED;
            } else if (pl_combo_bot_lanes((u16)key)) {
                plr_bot(r, pl_combo_bot_lanes((u16)key), PL_BOT_TOGGLE);
                ev |= PL_EV_BOT;
            } else {
                plr_mark(r);
                ev |= PL_EV_MARKER;
            }
        }
    }
    // (after every port's combo: a switch fired by this report already routes this report)
    bool eng = plr_engine_live(r), emu = plr_emu_live(r);
    for (s32 i = 0; i < PL_PORTS; i++) {
        PlPad live = r->port[i].masking ? neutral(&in[i]) : in[i];
        if (!live.connected) memset(&live.st, 0, sizeof live.st);
        engine_out[i] = eng ? live : neutral(&in[i]);
        emu_out[i] = emu ? live : neutral(&in[i]);
    }
    return ev;
}

// --- the router's stream ---------------------------------------------------------------------------

void pl_state_write(u8 out[PL_STATE_SIZE], const PlState *s)
{
    memset(out, 0, PL_STATE_SIZE);
    memcpy(out, "SMPR", 4);
    out[4] = 1;
    out[5] = (u8)((s->flags & ~(PL_F_SPEED_MASK | PL_F_PAUSED | PL_F_ROTATE_PREV)) | (u8)((s->speed & 3u) << PL_F_SPEED_SHIFT) |
                  (s->paused ? PL_F_PAUSED : 0) | (s->rotate_prev ? PL_F_ROTATE_PREV : 0));
    out[6] = s->mode;
    out[7] = s->bot_seq;
    ss_w32(out + 8, s->seq);
    ss_w32(out + 12, s->markers);
    ss_w64(out + 16, s->clock_ns);
    for (s32 i = 0; i < PL_PORTS; i++) {
        u8 *q = out + 24 + 10 * i;
        const PlPad *p = &s->pad[i];
        q[0] = p->connected ? 1 : 0;
        q[1] = (u8)p->st.sx;
        q[2] = (u8)p->st.sy;
        q[3] = (u8)p->st.cx;
        q[4] = (u8)p->st.cy;
        q[5] = p->st.l;
        q[6] = p->st.r;
        ss_w16(q + 7, p->st.buttons);
        q[9] = (u8)(s->bot_op[i] | ((s->rotate_seq >> (2 * i)) & 3u) << 2 | (i < 2 ? ((s->place_seq >> (4 * i)) & 0xFu) << 4 : ((s->step_seq >> (4 * (i - 2))) & 0xFu) << 4));
    }
}

bool pl_state_read(const u8 *buf, s32 n, PlState *s)
{
    if (n != PL_STATE_SIZE || memcmp(buf, "SMPR", 4) || buf[4] != 1) return false;
    memset(s, 0, sizeof *s);
    s->flags = (u8)(buf[5] & ~(PL_F_SPEED_MASK | PL_F_PAUSED | PL_F_ROTATE_PREV));
    s->rotate_prev = (buf[5] & PL_F_ROTATE_PREV) != 0;
    s->speed = (u8)((buf[5] & PL_F_SPEED_MASK) >> PL_F_SPEED_SHIFT);
    s->paused = (buf[5] & PL_F_PAUSED) != 0;
    s->mode = buf[6] < PL_MODE_COUNT ? buf[6] : PL_TO_ENGINE;
    s->bot_seq = buf[7];
    s->seq = ss_r32(buf + 8);
    s->markers = ss_r32(buf + 12);
    s->clock_ns = ss_r64(buf + 16);
    for (s32 i = 0; i < PL_PORTS; i++) {
        const u8 *q = buf + 24 + 10 * i;
        PlPad *p = &s->pad[i];
        p->connected = q[0] != 0;
        p->st.sx = (s8)q[1];
        p->st.sy = (s8)q[2];
        p->st.cx = (s8)q[3];
        p->st.cy = (s8)q[4];
        p->st.l = q[5];
        p->st.r = q[6];
        p->st.buttons = ss_r16(q + 7);
        u8 op = q[9] & 3u;
        s->bot_op[i] = op < PL_BOT_OP_COUNT ? op : PL_BOT_NONE;
        s->rotate_seq |= (u8)(((q[9] >> 2) & 3u) << (2 * i));
        if (i < 2) s->place_seq |= (u8)((q[9] >> 4) << (4 * i));
        else s->step_seq |= (u8)((q[9] >> 4) << (4 * (i - 2)));
    }
    return true;
}

void pl_hello_write(u8 out[PL_HELLO_SIZE], const PlHello *h)
{
    memset(out, 0, PL_HELLO_SIZE);
    memcpy(out, "SMPC", 4);
    out[4] = 1;
    out[5] = h->role;
    out[6] = h->cmd;
    out[7] = h->bots;
    ss_w32(out + 8, h->id);
}

bool pl_hello_read(const u8 *buf, s32 n, PlHello *h)
{
    if (n != PL_HELLO_SIZE || memcmp(buf, "SMPC", 4) || buf[4] != 1) return false;
    h->role = buf[5] < PL_ROLE_COUNT ? buf[5] : PL_ROLE_ENGINE;
    h->cmd = buf[6] <= PL_CMD_ROTATE_PREV ? buf[6] : PL_CMD_HELLO;
    h->id = ss_r32(buf + 8);
    h->bots = buf[7];
    return true;
}

// --- the tick lock -----------------------------------------------------------------------------------

void pl_tickreq_write(u8 out[PL_TICKREQ_SIZE], const PlTickReq *r)
{
    memset(out, 0, PL_TICKREQ_SIZE);
    memcpy(out, "SMPT", 4);
    out[4] = 1;
    out[5] = r->role;
    out[6] = r->flags;
    ss_w32(out + 8, r->id);
    ss_w32(out + 12, r->epoch);
    ss_w32(out + 16, r->tick);
    ss_w32(out + 20, r->seq);
}

bool pl_tickreq_read(const u8 *buf, s32 n, PlTickReq *r)
{
    if (n != PL_TICKREQ_SIZE || memcmp(buf, "SMPT", 4) || buf[4] != 1) return false;
    r->role = buf[5] == PL_ROLE_ENGINE ? PL_ROLE_ENGINE : PL_ROLE_EMU;
    r->flags = buf[6];
    r->id = ss_r32(buf + 8);
    r->epoch = ss_r32(buf + 12);
    r->tick = ss_r32(buf + 16);
    r->seq = ss_r32(buf + 20);
    return true;
}

void pl_tickrow_write(u8 out[PL_TICKROW_SIZE], const PlTickRow *r)
{
    memset(out, 0, PL_TICKROW_SIZE);
    memcpy(out, "SMPK", 4);
    out[4] = 1;
    out[5] = r->kind;
    out[6] = r->flags;
    ss_w32(out + 8, r->epoch);
    ss_w32(out + 12, r->tick);
    ss_w32(out + 16, r->seq);
    ss_w32(out + 20, r->age_us);
    ss_w64(out + 24, r->clock_ns);
    for (s32 i = 0; i < PL_PORTS; i++) {
        u8 *q = out + 32 + 10 * i;
        const PlPad *p = &r->pad[i];
        q[0] = p->connected ? 1 : 0;
        q[1] = (u8)p->st.sx;
        q[2] = (u8)p->st.sy;
        q[3] = (u8)p->st.cx;
        q[4] = (u8)p->st.cy;
        q[5] = p->st.l;
        q[6] = p->st.r;
        ss_w16(q + 7, p->st.buttons);
    }
}

bool pl_tickrow_read(const u8 *buf, s32 n, PlTickRow *r)
{
    if (n != PL_TICKROW_SIZE || memcmp(buf, "SMPK", 4) || buf[4] != 1 || buf[5] > PL_TK_HOLD) return false;
    memset(r, 0, sizeof *r);
    r->kind = buf[5];
    r->flags = buf[6];
    r->epoch = ss_r32(buf + 8);
    r->tick = ss_r32(buf + 12);
    r->seq = ss_r32(buf + 16);
    r->age_us = ss_r32(buf + 20);
    r->clock_ns = ss_r64(buf + 24);
    for (s32 i = 0; i < PL_PORTS; i++) {
        const u8 *q = buf + 32 + 10 * i;
        PlPad *p = &r->pad[i];
        p->connected = q[0] != 0;
        p->st.sx = (s8)q[1];
        p->st.sy = (s8)q[2];
        p->st.cx = (s8)q[3];
        p->st.cy = (s8)q[4];
        p->st.l = q[5];
        p->st.r = q[6];
        p->st.buttons = ss_r16(q + 7);
    }
    return true;
}

u16 pl_pad_hw_buttons(const GcStatus *s)
{
    static const struct { u16 pad, hw; } k[] = {
        { PAD_A, 0x0100 }, { PAD_B, 0x0200 }, { PAD_X, 0x0400 }, { PAD_Y, 0x0800 }, { PAD_START, 0x1000 }, { PAD_Z, 0x0010 },
        { PAD_R, 0x0020 }, { PAD_L, 0x0040 }, { PAD_DUP, 0x0008 }, { PAD_DDOWN, 0x0004 }, { PAD_DRIGHT, 0x0002 }, { PAD_DLEFT, 0x0001 },
    };
    u16 b = 0;
    for (size_t i = 0; i < sizeof k / sizeof k[0]; i++)
        if (s->buttons & k[i].pad) b |= k[i].hw;
    return b;
}

u16 pl_n64_hold(const PlPad *p)
{
    u32 k = pl_n64_buttons(p);
    static const struct { u32 key; u16 hold; } m[] = {
        { 1u << 7, 0x8000 }, { 1u << 6, 0x4000 }, { 1u << 5, 0x2000 }, { 1u << 4, 0x1000 }, { 1u << 3, 0x0800 }, { 1u << 2, 0x0400 },
        { 1u << 1, 0x0200 }, { 1u << 0, 0x0100 }, { 1u << 13, 0x0020 }, { 1u << 12, 0x0010 }, { 1u << 11, 0x0008 }, { 1u << 10, 0x0004 },
        { 1u << 9, 0x0002 }, { 1u << 8, 0x0001 },
    };
    u16 h = 0;
    for (size_t i = 0; i < sizeof m / sizeof m[0]; i++)
        if (k & m[i].key) h |= m[i].hold;
    return h;
}

s8 pl_n64_stick(const PlPad *p, s32 axis)
{
    u32 k = pl_n64_buttons(p);
    return (s8)(u8)(k >> (axis ? 24 : 16));
}

// --- DSU ---------------------------------------------------------------------------------------------

u32 dsu_crc32(const u8 *p, size_t n)
{
    // CRC-32 (IEEE, reflected; zlib's crc32, which the protocol's clients use)
    static u32 table[256];
    static bool ready;
    if (!ready) {
        for (u32 i = 0; i < 256; i++) {
            u32 c = i;
            for (s32 k = 0; k < 8; k++) c = (c & 1u) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        ready = true;
    }
    u32 c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) c = table[(c ^ p[i]) & 0xFFu] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

// header: magic, protocol, length (the message after the header), crc (over everything, itself zeroed), id
static void header(u8 *out, const char *magic, s32 size, u32 id, u32 type)
{
    memcpy(out, magic, 4);
    ss_w16(out + 4, DSU_PROTOCOL);
    ss_w16(out + 6, (u16)(size - DSU_HEADER));
    ss_w32(out + 8, 0);
    ss_w32(out + 12, id);
    ss_w32(out + 16, type);
}

static s32 finish(u8 *out, s32 size)
{
    ss_w32(out + 8, dsu_crc32(out, (size_t)size));
    return size;
}

static bool check(const u8 *buf, s32 n, const char *magic, s32 min_size)
{
    if (n < min_size || n < DSU_HEADER + 4 || memcmp(buf, magic, 4)) return false;
    if (ss_r16(buf + 4) > DSU_PROTOCOL) return false;
    s32 len = (s32)ss_r16(buf + 6) + DSU_HEADER;
    if (len > n) return false;
    u8 tmp[128];
    if (len > (s32)sizeof tmp) return false;
    memcpy(tmp, buf, (size_t)len);
    ss_w32(tmp + 8, 0);
    return dsu_crc32(tmp, (size_t)len) == ss_r32(buf + 8);
}

bool dsu_parse_request(const u8 *buf, s32 n, DsuRequest *rq)
{
    memset(rq, 0, sizeof *rq);
    if (!check(buf, n, "DSUC", DSU_HEADER + 4)) return false;
    rq->type = ss_r32(buf + 16);
    if (rq->type == DSU_MSG_PORTS) {
        if (n < 28) return false;
        rq->count = ss_r32(buf + 20);
        if (rq->count > 4) rq->count = 4;
        memcpy(rq->pads, buf + 24, 4);
    } else if (rq->type == DSU_MSG_DATA) {
        if (n < 28) return false;
        rq->flags = buf[20];
        rq->pad = buf[21];
    } else if (rq->type != DSU_MSG_VERSION) {
        return false;
    }
    return true;
}

s32 dsu_write_request(u8 *out, u32 client_id, u32 type)
{
    s32 size = type == DSU_MSG_VERSION ? 20 : 28;
    memset(out, 0, (size_t)size);
    header(out, "DSUC", size, client_id, type);
    if (type == DSU_MSG_PORTS) {
        ss_w32(out + 20, 4);
        for (u8 i = 0; i < 4; i++) out[24 + i] = i;
    } else if (type == DSU_MSG_DATA) {
        out[20] = 0;   // every pad
    }
    return finish(out, size);
}

s32 dsu_write_version(u8 *out, u32 server_id)
{
    memset(out, 0, DSU_VERSION_SIZE);
    header(out, "DSUS", DSU_VERSION_SIZE, server_id, DSU_MSG_VERSION);
    ss_w16(out + 20, DSU_PROTOCOL);
    return finish(out, DSU_VERSION_SIZE);
}

// the pad's slot info, shared by PortInfo and PadData (bytes 20..31)
static void slot_info(u8 *q, u8 pad_id, bool connected)
{
    q[0] = pad_id;
    q[1] = connected ? 2 : 0;   // state: connected
    q[2] = connected ? 2 : 0;   // model: full gyro (what DS4Windows reports; the clients only list it)
    q[3] = connected ? 1 : 0;   // connection: USB
    // MAC 00:00:00:5a:47:<pad + 1> ("ZG": any stable, unique value)
    q[4] = q[5] = q[6] = 0;
    q[7] = 0x5A;
    q[8] = 0x47;
    q[9] = (u8)(pad_id + 1);
    q[10] = connected ? 0xEF : 0;   // battery: charged
}

s32 dsu_write_port_info(u8 *out, u32 server_id, u8 pad_id, bool connected)
{
    memset(out, 0, DSU_PORT_INFO_SIZE);
    header(out, "DSUS", DSU_PORT_INFO_SIZE, server_id, DSU_MSG_PORTS);
    slot_info(out + 20, pad_id, connected);
    return finish(out, DSU_PORT_INFO_SIZE);
}

static u8 stick_byte(s32 v)
{
    s32 b = v >= 0 ? 128 + v : 128 - ((-v * 128 + 63) / 127);   // round(v * 128 / 127) below the centre
    return (u8)(b < 0 ? 0 : b > 255 ? 255 : b);
}

s32 dsu_write_pad_data(u8 *out, u32 server_id, u8 pad_id, const PlPad *p, u32 counter, u64 time_us)
{
    memset(out, 0, DSU_PAD_DATA_SIZE);
    header(out, "DSUS", DSU_PAD_DATA_SIZE, server_id, DSU_MSG_DATA);
    slot_info(out + 20, pad_id, p->connected);
    u8 *q = out + 31;
    q[0] = p->connected ? 1 : 0;   // active
    ss_w32(q + 1, counter);
    const GcStatus *s = &p->st;
    u16 b = p->connected ? s->buttons : 0;
    u8 l = p->connected ? s->l : 0, r = p->connected ? s->r : 0;
    u8 b1 = 0, b2 = 0;
    if (b & PAD_L) b1 |= 0x02;            // L3: L's click
    if (b & PAD_R) b1 |= 0x04;            // R3: R's click
    if (b & PAD_START) b1 |= 0x08;        // Options
    if (b & PAD_DUP) b1 |= 0x10;
    if (b & PAD_DRIGHT) b1 |= 0x20;
    if (b & PAD_DDOWN) b1 |= 0x40;
    if (b & PAD_DLEFT) b1 |= 0x80;
    if ((b & PAD_L) || l > PAD_CLICK_ANALOG) b2 |= 0x01;   // L2 (digital)
    if ((b & PAD_R) || r > PAD_CLICK_ANALOG) b2 |= 0x02;   // R2
    if (b & PAD_Z) b2 |= 0x08;            // R1
    if (b & PAD_Y) b2 |= 0x10;            // Triangle
    if (b & PAD_X) b2 |= 0x20;            // Circle
    if (b & PAD_A) b2 |= 0x40;            // Cross
    if (b & PAD_B) b2 |= 0x80;            // Square
    q[5] = b1;
    q[6] = b2;
    q[7] = 0;   // PS
    q[8] = 0;   // touch
    q[9] = stick_byte(p->connected ? s->sx : 0);
    q[10] = stick_byte(p->connected ? s->sy : 0);
    q[11] = stick_byte(p->connected ? s->cx : 0);
    q[12] = stick_byte(p->connected ? s->cy : 0);
    u8 *a = q + 13;   // analog: dpad left down right up, square cross circle triangle, R1 L1, R2 L2
    a[0] = (b & PAD_DLEFT) ? 255 : 0;
    a[1] = (b & PAD_DDOWN) ? 255 : 0;
    a[2] = (b & PAD_DRIGHT) ? 255 : 0;
    a[3] = (b & PAD_DUP) ? 255 : 0;
    a[4] = (b & PAD_B) ? 255 : 0;
    a[5] = (b & PAD_A) ? 255 : 0;
    a[6] = (b & PAD_X) ? 255 : 0;
    a[7] = (b & PAD_Y) ? 255 : 0;
    a[8] = (b & PAD_Z) ? 255 : 0;
    a[9] = 0;
    a[10] = r;
    a[11] = l;
    // touch 1 and 2 (12 bytes) inactive; then the motion timestamp and six floats, all zero but the time
    ss_w64(out + 68, time_us);
    return finish(out, DSU_PAD_DATA_SIZE);
}

bool dsu_read_pad_data(const u8 *buf, s32 n, DsuPadData *d)
{
    memset(d, 0, sizeof *d);
    if (n < DSU_PAD_DATA_SIZE || !check(buf, n, "DSUS", DSU_PAD_DATA_SIZE) || ss_r32(buf + 16) != DSU_MSG_DATA) return false;
    d->pad_id = buf[20];
    d->state = buf[21];
    const u8 *q = buf + 31;
    d->counter = ss_r32(q + 1);
    d->buttons1 = q[5];
    d->buttons2 = q[6];
    d->lx = q[9];
    d->ly = q[10];
    d->rx = q[11];
    d->ry = q[12];
    memcpy(d->analog, q + 13, 12);
    return true;
}

s32 dsu_dolphin_stick(u8 b)
{
    // DualShockUDPClient.cpp: "Left X+" = (b - 128) / 127 and "Left X-" = (b - 128) / -128, each clamped at 0
    // (ExpressionParser's input), x = X+ - X-; GCPadEmu.cpp MapFloat<u8>(x, 128, 1): 128 + x * 127 (x > 0) or
    // 128 + x * 127 (x <= 0, from 1), rounded to nearest; then the game's PADStatus centre is 128.
    double x = b >= 128 ? (double)(b - 128) / 127.0 : -(double)(128 - b) / 128.0;
    double v = x > 0 ? 127.0 * x + 128.0 : 127.0 * x + 128.0;
    s32 r = (s32)(v >= 0 ? v + 0.5 : v - 0.5);   // std::llround
    return r - 128;
}

// --- N64 -------------------------------------------------------------------------------------------

static s32 clamp127(s32 v) { return v > 127 ? 127 : v < -127 ? -127 : v; }

u32 pl_n64_buttons(const PlPad *p)
{
    if (!p->connected) return 0;
    const GcStatus *s = &p->st;
    // as gcpad_contrib scales a GameCube stick for SSB64 (80 = full tilt -> 127), then input_from_pad (x 80 / 127)
    s32 sx = clamp127(s->sx * 127 / 80), sy = clamp127(s->sy * 127 / 80);
    s32 cx = clamp127(s->cx * 127 / 80), cy = clamp127(s->cy * 127 / 80);
    s32 x = sx * 80 / 127, y = sy * 80 / 127;
    u16 b = s->buttons;
    bool lc = (b & PAD_L) || s->l > PAD_CLICK_ANALOG, rc = (b & PAD_R) || s->r > PAD_CLICK_ANALOG;
    u32 k = 0;
    if (b & PAD_DRIGHT) k |= 1u << 0;
    if (b & PAD_DLEFT) k |= 1u << 1;
    if (b & PAD_DDOWN) k |= 1u << 2;
    if (b & PAD_DUP) k |= (1u << 3) | (1u << 13);   // D up + L: the taunt
    if (b & PAD_START) k |= 1u << 4;
    if ((b & PAD_Z) || lc) k |= 1u << 5;            // Z
    if (b & PAD_B) k |= 1u << 6;
    if (b & PAD_A) k |= 1u << 7;
    if (rc) k |= 1u << 12;                          // R
    // the C-stick as C buttons (ssb64_game.c input_from_pad, the C-stick mode's default): past half, its dominant axis
    s32 dx = cx >= 64 ? 1 : cx <= -64 ? -1 : 0, dy = cy >= 64 ? 1 : cy <= -64 ? -1 : 0;
    if (dx && dy) {
        if ((cx < 0 ? -cx : cx) >= (cy < 0 ? -cy : cy)) dy = 0;
        else dx = 0;
    }
    if (dx > 0) k |= 1u << 8;
    if (dx < 0) k |= 1u << 9;
    if (dy < 0) k |= 1u << 10;
    if (dy > 0 || (b & (PAD_X | PAD_Y))) k |= 1u << 11;
    k |= (u32)(u8)(s8)x << 16;
    k |= (u32)(u8)(s8)y << 24;
    return k;
}
