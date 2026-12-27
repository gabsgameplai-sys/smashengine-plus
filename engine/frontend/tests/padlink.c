// frontend_padlink — the pad router's formats and rules (padlink.h, docs/PLAYTEST.md), headless.
//
// 1. Routing: engine | emulator | mirror, the neutral pad of the side that isn't live (still connected), the
//    combos (the L+R+Z chord with a D-pad direction held 0.5 s: switch, mirror, markers), firing once per
//    hold, the chord alone passing through and a combo masked out of both sides until the chord is let go.
// 2. The router's stream ("SMPR") and a client's hello ("SMPC"): round trips, wrong sizes and magic refused.
// 3. DSU: the CRC (zlib's check value), each message's size and checksum, a client's requests parsed back,
//    every GameCube button on its DualShock bit and analog byte, the trigger clicks (L3/R3) apart from the
//    analog bytes and the L2/R2 digital bits, and every stick value -127..127 reaching a game through
//    Dolphin's DSU input and GCPad mapping unchanged.
// 4. The N64 plugin's mapping: the stick into SSB64's +-80, the buttons as our app maps a GameCube pad for SSB64.
// 5. The tick lock's requests ("SMPT") and rows ("SMPK"): round trips, wrong sizes and magic refused; the pads as the
//    probes write them into the games (the GameCube's PADStatus bits, the N64's button_hold word).
#include <stdio.h>
#include <string.h>

#include "padlink.h"

static int s_fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); s_fails++; } } while (0)

#define MS 1000000ull

static PlPad pad(u16 buttons, s8 sx, s8 sy)
{
    PlPad p;
    memset(&p, 0, sizeof p);
    p.connected = true;
    p.st.buttons = buttons;
    p.st.sx = sx;
    p.st.sy = sy;
    return p;
}

static bool neutral(const PlPad *p) { return p->connected && !p->st.buttons && !p->st.sx && !p->st.sy && !p->st.l && !p->st.r; }

static u32 step(PlRouter *r, PlPad p1, u64 t, PlPad eng[PL_PORTS], PlPad emu[PL_PORTS])
{
    PlPad in[PL_PORTS];
    memset(in, 0, sizeof in);
    in[0] = p1;
    return plr_update(r, in, t, eng, emu);
}

static void test_routing(void)
{
    PlRouter r;
    PlPad eng[PL_PORTS], emu[PL_PORTS];
    plr_init(&r, PL_TO_ENGINE);
    PlPad run = pad(PAD_A, 80, 0);
    step(&r, run, 0, eng, emu);
    CHECK(eng[0].st.buttons == PAD_A && eng[0].st.sx == 80, "engine mode: the engine gets the pad");
    CHECK(neutral(&emu[0]), "engine mode: the emulator gets a neutral, connected pad");
    CHECK(!eng[1].connected && !emu[1].connected, "an empty port stays empty on both sides");

    // the chord alone is play (a shield grab): it passes through, nothing fires
    u16 chord = PAD_L | PAD_R | PAD_Z;
    u32 ev = 0;
    for (u64 t = 0; t <= 2000; t += 8) ev |= step(&r, pad(chord, 0, 0), t * MS, eng, emu);
    CHECK(!ev && eng[0].st.buttons == chord, "the chord alone passes and fires nothing");
    step(&r, pad(0, 0, 0), 2100 * MS, eng, emu);

    // chord + D-pad up held 0.5 s: switch to the emulator, once per hold; masked meanwhile
    u64 t0 = 3000;
    step(&r, pad(chord, 0, 0), t0 * MS, eng, emu);
    ev = step(&r, pad(chord | PAD_DUP, 0, 0), (t0 + 8) * MS, eng, emu);
    CHECK(!ev && neutral(&eng[0]) && neutral(&emu[0]), "chord + D-pad: masked on both sides at once");
    ev = step(&r, pad(chord | PAD_DUP, 0, 0), (t0 + 8 + 499) * MS, eng, emu);
    CHECK(!ev && r.mode == PL_TO_ENGINE, "499 ms: not yet");
    ev = step(&r, pad(chord | PAD_DUP, 0, 0), (t0 + 8 + 500) * MS, eng, emu);
    CHECK(ev == PL_EV_SWITCH && r.mode == PL_TO_EMU, "500 ms: switched to the emulator");
    ev = step(&r, pad(chord | PAD_DUP, 0, 0), (t0 + 8 + 1600) * MS, eng, emu);
    CHECK(!ev && r.mode == PL_TO_EMU, "held on: fires once");
    // D-pad let go, chord still held: still masked; chord let go: live again, on the emulator's side now
    step(&r, pad(chord, 0, 0), (t0 + 1700) * MS, eng, emu);
    CHECK(neutral(&emu[0]), "masked until L, R and Z are all let go");
    step(&r, pad(PAD_L, 0, 0), (t0 + 1708) * MS, eng, emu);
    CHECK(neutral(&emu[0]), "still masked while any of the chord is held");
    step(&r, run, (t0 + 1716) * MS, eng, emu);
    CHECK(emu[0].st.buttons == PAD_A && emu[0].st.sx == 80 && neutral(&eng[0]), "emulator mode: live there, neutral here");

    // chord + D-pad down: mirror (both live), then back to the side that was live before
    t0 = 6000;
    step(&r, pad(chord | PAD_DDOWN, 0, 0), t0 * MS, eng, emu);
    ev = step(&r, pad(chord | PAD_DDOWN, 0, 0), (t0 + 500) * MS, eng, emu);
    CHECK(ev == PL_EV_SWITCH && r.mode == PL_TO_MIRROR, "D-pad down: mirror");
    step(&r, pad(0, 0, 0), (t0 + 600) * MS, eng, emu);
    step(&r, run, (t0 + 608) * MS, eng, emu);
    CHECK(eng[0].st.sx == 80 && emu[0].st.sx == 80, "mirror: both sides live");
    t0 = 8000;
    step(&r, pad(chord | PAD_DUP, 0, 0), t0 * MS, eng, emu);
    step(&r, pad(chord | PAD_DUP, 0, 0), (t0 + 500) * MS, eng, emu);
    CHECK(r.mode == PL_TO_EMU, "D-pad up from mirror: back to the side live before it (the emulator)");
    step(&r, pad(0, 0, 0), (t0 + 600) * MS, eng, emu);
    t0 = 9000;
    step(&r, pad(chord | PAD_DUP, 0, 0), t0 * MS, eng, emu);
    step(&r, pad(chord | PAD_DUP, 0, 0), (t0 + 500) * MS, eng, emu);
    CHECK(r.mode == PL_TO_ENGINE, "D-pad up again: the engine");
    step(&r, pad(0, 0, 0), (t0 + 600) * MS, eng, emu);

    // markers: left, numbered
    t0 = 10000;
    step(&r, pad(chord | PAD_DLEFT, 0, 0), t0 * MS, eng, emu);
    ev = step(&r, pad(chord | PAD_DLEFT, 0, 0), (t0 + 500) * MS, eng, emu);
    CHECK(ev == PL_EV_MARKER && r.markers == 1 && r.mode == PL_TO_ENGINE, "D-pad left: marker 1, no switch");
    step(&r, pad(chord, 0, 0), (t0 + 600) * MS, eng, emu);
    step(&r, pad(chord | PAD_DLEFT, 0, 0), (t0 + 700) * MS, eng, emu);
    ev = step(&r, pad(chord | PAD_DLEFT, 0, 0), (t0 + 1200) * MS, eng, emu);
    CHECK(ev == PL_EV_MARKER && r.markers == 2, "D-pad left again: marker 2 (the chord kept held between)");
    CHECK(plr_mark(&r) == 3, "a marker from the CLI is the next number");
    step(&r, pad(0, 0, 0), (t0 + 1300) * MS, eng, emu);

    // a diagonal is no combo (and not masked)
    t0 = 13000;
    step(&r, pad(chord | PAD_DUP | PAD_DLEFT, 0, 0), t0 * MS, eng, emu);
    ev = step(&r, pad(chord | PAD_DUP | PAD_DLEFT, 0, 0), (t0 + 900) * MS, eng, emu);
    CHECK(!ev && !neutral(&eng[0]), "a diagonal D-pad with the chord: nothing");
    // another port's combo works alike and masks only that port
    PlPad in[PL_PORTS];
    memset(in, 0, sizeof in);
    in[0] = run;
    in[2] = pad(chord | PAD_DDOWN, 0, 0);
    plr_update(&r, in, 20000 * MS, eng, emu);
    ev = plr_update(&r, in, 20500 * MS, eng, emu);
    CHECK(ev == PL_EV_SWITCH && r.mode == PL_TO_MIRROR, "port 3's combo switches too");
    CHECK(neutral(&eng[2]) && eng[0].st.sx == 80, "only the combo's port is masked");
    CHECK(pl_mode_parse("emulator") == PL_TO_EMU && pl_mode_parse("both") == PL_TO_MIRROR && pl_mode_parse("x") < 0, "mode names");
}

// The CPU combos: chord + B / X / Y / A held 0.5 s toggles P2 / P3 / P4 / every CPU, once per hold, masked at once on both
// sides (so the button never reaches a game) until the chord is let go; two keys at once are none.
static void test_bot_combos(void)
{
    PlRouter r;
    PlPad eng[PL_PORTS], emu[PL_PORTS];
    plr_init(&r, PL_TO_EMU);
    u16 chord = PAD_L | PAD_R | PAD_Z;
    struct { u16 b; u8 lanes; } map[] = { { PAD_B, 1u << 1 }, { PAD_X, 1u << 2 }, { PAD_Y, 1u << 3 }, { PAD_A, PL_BOT_ALL } };
    u64 t0 = 1000;
    for (u32 k = 0; k < 4; k++, t0 += 3000) {
        step(&r, pad(chord, 0, 0), t0 * MS, eng, emu);
        u32 ev = step(&r, pad(chord | map[k].b, 0, 0), (t0 + 8) * MS, eng, emu);
        CHECK(!ev && neutral(&emu[0]) && neutral(&eng[0]), "chord + face button %u: masked on both sides at once", k);
        ev = step(&r, pad(chord | map[k].b, 0, 0), (t0 + 8 + 499) * MS, eng, emu);
        CHECK(!ev && r.bot_seq == k, "face button %u: 499 ms, not yet", k);
        ev = step(&r, pad(chord | map[k].b, 0, 0), (t0 + 8 + 500) * MS, eng, emu);
        CHECK(ev == PL_EV_BOT && r.bot_seq == k + 1 && r.bot_lanes == map[k].lanes && r.bot_op == PL_BOT_TOGGLE && r.mode == PL_TO_EMU,
              "face button %u: 500 ms, a toggle of lanes %02x (seq %u, lanes %02x)", k, map[k].lanes, r.bot_seq, r.bot_lanes);
        ev = step(&r, pad(chord | map[k].b, 0, 0), (t0 + 1500) * MS, eng, emu);
        CHECK(!ev && r.bot_seq == k + 1, "face button %u: held on, fires once", k);
        step(&r, pad(chord, 0, 0), (t0 + 1550) * MS, eng, emu);
        CHECK(neutral(&emu[0]), "face button %u: the button let go, the chord held: still masked", k);
        step(&r, pad(0, 0, 0), (t0 + 1600) * MS, eng, emu);
        step(&r, pad(PAD_A, 0, 0), (t0 + 1700) * MS, eng, emu);
        CHECK(emu[0].st.buttons == PAD_A && neutral(&eng[0]), "face button %u: the chord let go, live again", k);
        step(&r, pad(0, 0, 0), (t0 + 1800) * MS, eng, emu);
    }
    // B with X, or B with a D-pad direction: no combo, not masked
    step(&r, pad(chord | PAD_B | PAD_X, 0, 0), 20000 * MS, eng, emu);
    u32 ev = step(&r, pad(chord | PAD_B | PAD_X, 0, 0), 21000 * MS, eng, emu);
    CHECK(!ev && !neutral(&emu[0]), "two face buttons with the chord: nothing");
    step(&r, pad(chord | PAD_B | PAD_DLEFT, 0, 0), 22000 * MS, eng, emu);
    ev = step(&r, pad(chord | PAD_B | PAD_DLEFT, 0, 0), 23000 * MS, eng, emu);
    CHECK(!ev && r.markers == 0 && r.bot_seq == 4, "a face button with a D-pad direction: nothing");
    // the CLI's command
    plr_bot(&r, 1u << 2, PL_BOT_ON);
    CHECK(r.bot_seq == 5 && r.bot_lanes == 4 && r.bot_op == PL_BOT_ON, "plr_bot: a command");
    plr_bot(&r, 0, PL_BOT_ON);
    plr_bot(&r, 2, 9);
    CHECK(r.bot_seq == 5, "plr_bot: no lanes or a bad op is nothing");
    CHECK(pl_bot_op_parse("toggle") == PL_BOT_TOGGLE && pl_bot_op_parse("off") == PL_BOT_OFF && pl_bot_op_parse("") < 0 &&
              pl_bot_op_parse(NULL) < 0, "bot op names");
    CHECK(pl_combo_bot_lanes(PAD_DUP) == 0 && pl_combo_bot_lanes(PAD_Z) == 0, "only face buttons name CPUs");
    // applying a command (our app and the emulator's probe alike): CPU lanes 2-4 (bits 1-3), P3 fighting
    const u8 cpu = 0x0E;
    CHECK(pl_bot_apply(cpu, 0x04, 0x02, PL_BOT_TOGGLE) == 0x06 && pl_bot_apply(cpu, 0x06, 0x02, PL_BOT_TOGGLE) == 0x04,
          "toggle one lane");
    CHECK(pl_bot_apply(cpu, 0x04, PL_BOT_ALL, PL_BOT_TOGGLE) == 0x0E && pl_bot_apply(cpu, 0x0E, PL_BOT_ALL, PL_BOT_TOGGLE) == 0,
          "toggle all: all on if any is off, else all off");
    CHECK(pl_bot_apply(cpu, 0x04, 0x01, PL_BOT_TOGGLE) == 0x04 && pl_bot_apply(0x02, 0, PL_BOT_ALL, PL_BOT_TOGGLE) == 0x02,
          "lanes that aren't CPUs are skipped (the emulator's one CPU: A is its toggle)");
    CHECK(pl_bot_apply(cpu, 0x04, 0x0C, PL_BOT_ON) == 0x0C && pl_bot_apply(cpu, 0x0C, 0x04, PL_BOT_OFF) == 0x08 &&
              pl_bot_apply(cpu, 0x04, 0x02, PL_BOT_NONE) == 0x04, "on / off / none");
}

// The place combo: chord + Start held 0.5 s fires once per hold, masks the pad on both sides at once, and the chord alone
// (or Start alone) does nothing; the counter rides in the stream; the CLI's call advances it too.
static void test_place_combo(void)
{
    PlRouter r;
    PlPad eng[PL_PORTS], emu[PL_PORTS];
    plr_init(&r, PL_TO_EMU);
    u16 chord = PAD_L | PAD_R | PAD_Z;
    u32 ev = step(&r, pad(chord, 0, 0), 1000 * MS, eng, emu);
    ev |= step(&r, pad(chord, 0, 0), 3000 * MS, eng, emu);
    CHECK(!ev && r.place_seq == 0 && !neutral(&emu[0]), "the chord alone: no place, not masked");
    step(&r, pad(0, 0, 0), 3100 * MS, eng, emu);
    ev = step(&r, pad(PAD_START, 0, 0), 4000 * MS, eng, emu);
    ev |= step(&r, pad(PAD_START, 0, 0), 6000 * MS, eng, emu);
    CHECK(!ev && r.place_seq == 0 && emu[0].st.buttons == PAD_START, "Start alone: ordinary play");
    step(&r, pad(0, 0, 0), 6100 * MS, eng, emu);
    step(&r, pad(chord, 0, 0), 10000 * MS, eng, emu);
    ev = step(&r, pad(chord | PAD_START, 0, 0), 10008 * MS, eng, emu);
    CHECK(!ev && neutral(&emu[0]) && neutral(&eng[0]), "chord + Start: masked on both sides at once");
    ev = step(&r, pad(chord | PAD_START, 0, 0), (10008 + 499) * MS, eng, emu);
    CHECK(!ev && r.place_seq == 0, "499 ms: not yet");
    ev = step(&r, pad(chord | PAD_START, 0, 0), (10008 + 500) * MS, eng, emu);
    CHECK(ev == PL_EV_PLACE && r.place_seq == 1 && r.places == 1 && r.bot_seq == 0 && r.markers == 0, "500 ms: one place (not a bot or a marker)");
    ev = step(&r, pad(chord | PAD_START, 0, 0), 14000 * MS, eng, emu);
    CHECK(!ev && r.place_seq == 1, "held on: fires once");
    step(&r, pad(chord, 0, 0), 14100 * MS, eng, emu);
    CHECK(neutral(&emu[0]), "Start let go, the chord held: still masked");
    step(&r, pad(0, 0, 0), 14200 * MS, eng, emu);
    step(&r, pad(PAD_START, 0, 0), 14300 * MS, eng, emu);
    CHECK(emu[0].st.buttons == PAD_START, "the chord let go: live again");
    step(&r, pad(0, 0, 0), 14400 * MS, eng, emu);
    // Start with a D-pad direction or a face button: no combo
    step(&r, pad(chord | PAD_START | PAD_B, 0, 0), 20000 * MS, eng, emu);
    ev = step(&r, pad(chord | PAD_START | PAD_B, 0, 0), 22000 * MS, eng, emu);
    CHECK(!ev && r.place_seq == 1 && r.bot_seq == 0, "Start with B: nothing");
    // the CLI's command, and the counter in the stream (a u8 across two ports' nibbles; ports' bot ops intact)
    for (u32 k = 2; k <= 0xA7; k++) plr_place(&r);
    CHECK(r.place_seq == 0xA7 && r.places == 0xA7, "plr_place: the counter");
    PlState s, t;
    memset(&s, 0, sizeof s);
    s.place_seq = r.place_seq;
    s.bot_op[0] = PL_BOT_ON;
    s.bot_op[1] = PL_BOT_TOGGLE;
    u8 buf[PL_STATE_SIZE];
    pl_state_write(buf, &s);
    CHECK(pl_state_read(buf, PL_STATE_SIZE, &t) && t.place_seq == 0xA7 && t.bot_op[0] == PL_BOT_ON && t.bot_op[1] == PL_BOT_TOGGLE &&
              t.bot_op[2] == PL_BOT_NONE, "SMPR: place_seq in the bot-op bytes' high nibbles");
    memset(&s, 0, sizeof s);
    pl_state_write(buf, &s);
    CHECK(pl_state_read(buf, PL_STATE_SIZE, &t) && t.place_seq == 0, "SMPR: no place is zero (what an older router sent)");
}

// The speed combos (docs/PLAYTEST.md "Speed, pause and step"): the chord + C-stick, 0.5 s held for slower / faster / 1x / pause,
// and while paused C-stick right steps after 150 ms and again every 160 ms.
static PlPad cpad(u16 buttons, s8 cx, s8 cy)
{
    PlPad p = pad(buttons, 0, 0);
    p.st.cx = cx;
    p.st.cy = cy;
    return p;
}

// The rotation: the C-stick's upper diagonals, held with the chord for 0.5 s (padlink.h; docs/PLAYTEST.md "Rotating the opponents")
static void test_rotate_combo(void)
{
    PlRouter r;
    PlPad eng[PL_PORTS], emu[PL_PORTS];
    plr_init(&r, PL_TO_EMU);
    const u16 chord = PAD_L | PAD_R | PAD_Z;
    u64 t = 1000 * MS;
    u32 ev;
    // up-right: next
    step(&r, cpad(chord, 0, 0), t, eng, emu);
    ev = step(&r, cpad(chord, 55, 55), t + 1 * MS, eng, emu);
    CHECK(!ev && neutral(&emu[0]) && !r.rotates, "rotate: the diagonal is masked from the start, nothing before 0.5 s");
    ev = step(&r, cpad(chord, 55, 55), t + 300 * MS, eng, emu);
    CHECK(!ev, "rotate: 299 ms is not yet");
    ev = step(&r, cpad(chord, 55, 55), t + 501 * MS, eng, emu);
    CHECK(ev == PL_EV_ROTATE && r.rotate_seq == 1 && !r.rotate_prev && r.rotate_net == 1 && r.rotates == 1, "rotate: up-right = next after 0.5 s");
    ev = step(&r, cpad(chord, 55, 55), t + 2000 * MS, eng, emu);
    CHECK(!ev && r.rotate_seq == 1, "rotate: once per hold");
    step(&r, cpad(0, 0, 0), t + 2100 * MS, eng, emu);
    // up-left: previous, twice
    for (s32 k = 0; k < 2; k++) {
        t += 3000 * MS;
        step(&r, cpad(chord, 0, 0), t, eng, emu);
        step(&r, cpad(chord, -55, 55), t + 1 * MS, eng, emu);
        ev = step(&r, cpad(chord, -55, 55), t + 600 * MS, eng, emu);
        CHECK(ev == PL_EV_ROTATE && r.rotate_prev, "rotate: up-left = previous (%d)", (int)k);
        step(&r, cpad(0, 0, 0), t + 700 * MS, eng, emu);
    }
    CHECK(r.rotate_seq == 3 && r.rotate_net == -1 && r.rotates == 3, "rotate: seq %d net %d", (int)r.rotate_seq, (int)r.rotate_net);
    // the lower diagonals and the cardinals keep their meaning (none / the speed)
    t += 3000 * MS;
    step(&r, cpad(chord, 0, 0), t, eng, emu);
    step(&r, cpad(chord, 55, -55), t + 1 * MS, eng, emu);
    ev = step(&r, cpad(chord, 55, -55), t + 700 * MS, eng, emu);
    CHECK(!ev && r.rotates == 3, "rotate: down-right is no combo");
    step(&r, cpad(0, 0, 0), t + 800 * MS, eng, emu);
    // the command (the CLI's, the keys') and the stream: the counter rides in bits 2-3 of the four ports' bot-op bytes, the direction in the flags
    plr_rotate(&r, false);
    plr_rotate(&r, true);
    PlState s, g;
    memset(&s, 0, sizeof s);
    s.rotate_seq = 0xE5;
    s.rotate_prev = 1;
    s.place_seq = 0x5C;
    s.step_seq = 0xB7;
    s.bot_op[1] = PL_BOT_TOGGLE;
    s.bot_op[2] = PL_BOT_OFF;
    s.flags = PL_F_LIVE;
    u8 buf[PL_STATE_SIZE];
    pl_state_write(buf, &s);
    CHECK(pl_state_read(buf, PL_STATE_SIZE, &g) && g.rotate_seq == 0xE5 && g.rotate_prev && g.place_seq == 0x5C && g.step_seq == 0xB7 &&
              g.flags == PL_F_LIVE && g.bot_op[0] == PL_BOT_NONE && g.bot_op[1] == PL_BOT_TOGGLE && g.bot_op[2] == PL_BOT_OFF && !g.paused,
          "SMPR: rotate_seq and its direction ride beside the bot ops, the place and the step counters, the flags");
    memset(&s, 0, sizeof s);
    pl_state_write(buf, &s);
    CHECK(pl_state_read(buf, PL_STATE_SIZE, &g) && g.rotate_seq == 0 && !g.rotate_prev, "SMPR: zero is no rotation (an older router)");
}

static void test_speed_combos(void)
{
    PlRouter r;
    PlPad eng[PL_PORTS], emu[PL_PORTS];
    plr_init(&r, PL_TO_EMU);
    u16 chord = PAD_L | PAD_R | PAD_Z;
    u64 t = 1000 * MS;
    // the chord alone, and the C-stick alone: ordinary play
    u32 ev = step(&r, cpad(chord, 0, 0), t, eng, emu);
    ev |= step(&r, cpad(chord, 0, 0), t + 3000 * MS, eng, emu);
    CHECK(!ev && r.speed == 0 && !r.paused && !neutral(&emu[0]), "speed: the chord alone does nothing and passes");
    t += 3100 * MS;
    step(&r, cpad(0, 0, 0), t, eng, emu);
    ev = step(&r, cpad(0, -80, 0), t + 10 * MS, eng, emu);
    ev |= step(&r, cpad(0, -80, 0), t + 3000 * MS, eng, emu);
    CHECK(!ev && r.speed == 0 && emu[0].st.cx == -80, "speed: the C-stick alone does nothing and passes");
    t += 3100 * MS;
    step(&r, cpad(0, 0, 0), t, eng, emu);
    // chord + C-stick left: masked at once, slower after 500 ms, once per hold
    step(&r, cpad(chord, 0, 0), t + 10 * MS, eng, emu);
    ev = step(&r, cpad(chord, -76, 3), t + 20 * MS, eng, emu);
    CHECK(!ev && neutral(&emu[0]) && neutral(&eng[0]) && emu[0].connected, "speed: chord + C-stick masks the pad on both sides");
    ev = step(&r, cpad(chord, -76, 3), t + 519 * MS, eng, emu);
    CHECK(!ev && r.speed == 0, "speed: 499 ms is not yet");
    ev = step(&r, cpad(chord, -76, 3), t + 520 * MS, eng, emu);
    CHECK(ev == PL_EV_SPEED && r.speed == 1 && !r.paused && r.place_seq == 0 && r.bot_seq == 0 && r.markers == 0, "speed: left = slower (0.5x), nothing else");
    ev = step(&r, cpad(chord, -76, 3), t + 4000 * MS, eng, emu);
    CHECK(!ev && r.speed == 1, "speed: held on, fires once");
    t += 4100 * MS;
    step(&r, cpad(chord, 0, 0), t, eng, emu);
    CHECK(neutral(&emu[0]), "speed: the stick back to centre with the chord held: still masked");
    step(&r, cpad(0, 0, 0), t + 10 * MS, eng, emu);
    // slower twice more, then the floor
    for (s32 k = 0; k < 3; k++) {
        t += 1000 * MS;
        step(&r, cpad(chord, 0, 0), t, eng, emu);
        step(&r, cpad(chord, -76, 0), t + 1 * MS, eng, emu);
        ev = step(&r, cpad(chord, -76, 0), t + 600 * MS, eng, emu);
        step(&r, cpad(0, 0, 0), t + 700 * MS, eng, emu);
        CHECK(ev == PL_EV_SPEED || (k == 2 && !ev), "speed: slower %d fires (the third is already the floor)", (int)k);
    }
    CHECK(r.speed == 3, "speed: the slowest is 0.125x (%d)", (int)r.speed);
    // faster: right
    t += 1000 * MS;
    step(&r, cpad(chord, 0, 0), t, eng, emu);
    step(&r, cpad(chord, 70, -10), t + 1 * MS, eng, emu);
    ev = step(&r, cpad(chord, 70, -10), t + 600 * MS, eng, emu);
    CHECK(ev == PL_EV_SPEED && r.speed == 2 && !r.paused && r.steps == 0, "speed: right = faster (0.25x), not a step while running");
    step(&r, cpad(0, 0, 0), t + 700 * MS, eng, emu);
    // diagonal: no combo (and a key with the C-stick: none)
    t += 1000 * MS;
    step(&r, cpad(chord, 60, -60), t, eng, emu);
    ev = step(&r, cpad(chord, 60, -60), t + 2000 * MS, eng, emu);
    CHECK(!ev && r.speed == 2, "speed: a lower diagonal C-stick is no combo");
    ev = step(&r, cpad(chord | PAD_B, 70, 0), t + 4000 * MS, eng, emu);
    ev |= step(&r, cpad(chord | PAD_B, 70, 0), t + 6000 * MS, eng, emu);
    CHECK(!ev && r.speed == 2 && r.bot_seq == 0 && neutral(&emu[0]), "speed: B with the C-stick is no combo, and masked");
    step(&r, cpad(0, 0, 0), t + 6100 * MS, eng, emu);
    // pause: up. The state is in the stream
    t += 7000 * MS;
    step(&r, cpad(chord, 0, 0), t, eng, emu);
    step(&r, cpad(chord, 0, 80), t + 1 * MS, eng, emu);
    ev = step(&r, cpad(chord, 0, 80), t + 600 * MS, eng, emu);
    CHECK(ev == PL_EV_SPEED && r.paused && r.speed == 2, "speed: up = pause");
    step(&r, cpad(0, 0, 0), t + 700 * MS, eng, emu);
    PlState s, g;
    memset(&s, 0, sizeof s);
    s.speed = r.speed;
    s.paused = r.paused;
    s.step_seq = 0xB7;
    s.place_seq = 0x5C;
    s.bot_op[0] = PL_BOT_ON;
    s.bot_op[3] = PL_BOT_OFF;
    s.flags = PL_F_LIVE;
    u8 buf[PL_STATE_SIZE];
    pl_state_write(buf, &s);
    CHECK(pl_state_read(buf, PL_STATE_SIZE, &g) && g.speed == 2 && g.paused && g.step_seq == 0xB7 && g.place_seq == 0x5C &&
              g.flags == PL_F_LIVE && g.bot_op[0] == PL_BOT_ON && g.bot_op[1] == PL_BOT_NONE && g.bot_op[3] == PL_BOT_OFF && g.bot_op[2] == PL_BOT_NONE,
          "SMPR: speed, paused and step_seq ride in the flags and ports 2/3's nibbles; the rest intact");
    memset(&s, 0, sizeof s);
    pl_state_write(buf, &s);
    CHECK(pl_state_read(buf, PL_STATE_SIZE, &g) && g.speed == 0 && !g.paused && g.step_seq == 0, "SMPR: zero is 1x, running, no step (an older router)");
    // paused: left does nothing
    t += 1000 * MS;
    step(&r, cpad(chord, 0, 0), t, eng, emu);
    step(&r, cpad(chord, -76, 0), t + 1 * MS, eng, emu);
    ev = step(&r, cpad(chord, -76, 0), t + 1500 * MS, eng, emu);
    CHECK(!ev && r.speed == 2 && r.paused && r.steps == 0, "speed: paused, left does nothing");
    step(&r, cpad(0, 0, 0), t + 1600 * MS, eng, emu);
    // paused: right steps after 150 ms, then every 160 ms
    t += 3000 * MS;
    step(&r, cpad(chord, 0, 0), t, eng, emu);
    ev = step(&r, cpad(chord, 76, 0), t + 1 * MS, eng, emu);
    CHECK(!ev && neutral(&emu[0]) && r.steps == 0, "step: masked from the start");
    ev = step(&r, cpad(chord, 76, 0), t + 150 * MS, eng, emu);
    CHECK(!ev && r.steps == 0, "step: 149 ms is not yet");
    ev = step(&r, cpad(chord, 76, 0), t + 151 * MS, eng, emu);
    CHECK(ev == PL_EV_SPEED && r.steps == 1 && r.step_seq == 1 && r.paused && r.speed == 2, "step: one after 150 ms");
    ev = step(&r, cpad(chord, 76, 0), t + 300 * MS, eng, emu);
    CHECK(!ev && r.steps == 1, "step: not again before 160 ms");
    ev = step(&r, cpad(chord, 76, 0), t + 311 * MS, eng, emu);
    CHECK(ev == PL_EV_SPEED && r.steps == 2, "step: again 160 ms after the first");
    s32 n0 = (s32)r.steps;
    for (u64 k = 312; k <= 1000; k += 8) step(&r, cpad(chord, 76, 0), t + k * MS, eng, emu);   // (the adapter's 125 Hz)
    CHECK((s32)r.steps - n0 >= 4 && (s32)r.steps - n0 <= 5, "step: about 6 a second while held (%d in 0.69 s)", (int)r.steps - n0);
    step(&r, cpad(0, 0, 0), t + 1100 * MS, eng, emu);
    // a short tap (under 150 ms) is no step; the next hold starts over
    s32 n1 = (s32)r.steps;
    t += 3000 * MS;
    step(&r, cpad(chord, 0, 0), t, eng, emu);
    step(&r, cpad(chord, 76, 0), t + 1 * MS, eng, emu);
    step(&r, cpad(chord, 76, 0), t + 100 * MS, eng, emu);
    step(&r, cpad(chord, 0, 0), t + 110 * MS, eng, emu);
    step(&r, cpad(chord, 76, 0), t + 120 * MS, eng, emu);
    ev = step(&r, cpad(chord, 76, 0), t + 260 * MS, eng, emu);
    CHECK(!ev && (s32)r.steps == n1, "step: a tap does not step, a stick bounce restarts the hold");
    ev = step(&r, cpad(chord, 76, 0), t + 275 * MS, eng, emu);
    CHECK(ev == PL_EV_SPEED && (s32)r.steps == n1 + 1, "step: 150 ms after the bounce");
    step(&r, cpad(0, 0, 0), t + 400 * MS, eng, emu);
    // resume (up), the step combo is the speed again (faster)
    t += 3000 * MS;
    step(&r, cpad(chord, 0, 0), t, eng, emu);
    step(&r, cpad(chord, 0, 80), t + 1 * MS, eng, emu);
    ev = step(&r, cpad(chord, 0, 80), t + 600 * MS, eng, emu);
    CHECK(ev == PL_EV_SPEED && !r.paused && r.speed == 2, "speed: up again = resume, the speed kept");
    step(&r, cpad(0, 0, 0), t + 700 * MS, eng, emu);
    // down: 1x and running (from paused and slow too)
    plr_pause_set(&r, true);
    t += 3000 * MS;
    step(&r, cpad(chord, 0, 0), t, eng, emu);
    step(&r, cpad(chord, 0, -80), t + 1 * MS, eng, emu);
    ev = step(&r, cpad(chord, 0, -80), t + 600 * MS, eng, emu);
    CHECK(ev == PL_EV_SPEED && r.speed == 0 && !r.paused, "speed: down = 1x and running");
    ev = 0;
    step(&r, cpad(0, 0, 0), t + 700 * MS, eng, emu);
    // the commands (CLI, F-keys)
    CHECK(plr_speed_set(&r, 2) && r.speed == 2 && !plr_speed_set(&r, 2) && !plr_speed_set(&r, 4) && !plr_speed_set(&r, -1), "plr_speed_set");
    CHECK(plr_step(&r, 5) && r.paused && r.steps >= 5 && !plr_step(&r, 0), "plr_step: pauses, counts");
    u8 sq = r.step_seq;
    plr_step(&r, 1000);
    CHECK((u8)(r.step_seq - sq) == PL_STEP_MAX, "plr_step: clamped to PL_STEP_MAX");
    CHECK(pl_speed_parse("0.25") == 2 && pl_speed_parse("1x") == 0 && pl_speed_parse(".5") == 1 && pl_speed_parse("0.125") == 3 &&
              pl_speed_parse("2") == -1 && pl_speed_parse(NULL) == -1, "pl_speed_parse");
    CHECK(pl_speed_factor(0) == 1.0F && pl_speed_factor(3) == 0.125F && !strcmp(pl_speed_name(2), "0.25x"), "speed names and factors");
    // the other combos still work with the C-stick at rest (place, markers)
    plr_speed_normal(&r);
    t += 5000 * MS;
    step(&r, cpad(chord, 0, 0), t, eng, emu);
    step(&r, cpad(chord | PAD_START, 0, 0), t + 1 * MS, eng, emu);
    ev = step(&r, cpad(chord | PAD_START, 0, 0), t + 600 * MS, eng, emu);
    CHECK(ev == PL_EV_PLACE && r.speed == 0 && !r.paused, "speed: place is untouched");
}

// The sound (chord + D-pad right cycles; PlRouter.sound_off): the automatic rule until the first command, then explicit.
static void test_sound(void)
{
    PlRouter r;
    PlPad eng[PL_PORTS], emu[PL_PORTS];
    const u16 chord = PL_CHORD;
    plr_init(&r, PL_TO_ENGINE);
    CHECK(!plr_sound_off(&r, PL_SIDE_ENGINE) && !plr_sound_off(&r, PL_SIDE_EMU) && !strcmp(plr_sound_name(&r), "both"),
          "start: both heard");
    plr_set_mode(&r, PL_TO_EMU);
    CHECK(plr_sound_off(&r, PL_SIDE_ENGINE) && !plr_sound_off(&r, PL_SIDE_EMU), "automatic: our app quiet while the emulator is live alone");
    plr_set_mode(&r, PL_TO_MIRROR);
    CHECK(!plr_sound_off(&r, PL_SIDE_ENGINE), "automatic: mirror, both heard");
    plr_set_mode(&r, PL_TO_EMU);
    // chord + D-pad right held 0.5 s: from what is heard now (the emulator alone) -> our app alone
    u64 t0 = 1000;
    step(&r, pad(chord | PAD_DRIGHT, 0, 0), t0 * MS, eng, emu);
    CHECK(neutral(&emu[0]) && neutral(&eng[0]), "chord + D-pad right: masked");
    u32 ev = step(&r, pad(chord | PAD_DRIGHT, 0, 0), (t0 + 499) * MS, eng, emu);
    CHECK(!ev, "499 ms: not yet");
    ev = step(&r, pad(chord | PAD_DRIGHT, 0, 0), (t0 + 500) * MS, eng, emu);
    CHECK(ev == PL_EV_SOUND && r.sound_set && !plr_sound_off(&r, PL_SIDE_ENGINE) && plr_sound_off(&r, PL_SIDE_EMU) &&
              !strcmp(plr_sound_name(&r), "engine only") && r.markers == 0 && r.mode == PL_TO_EMU,
          "500 ms: our app alone (from the emulator alone), no marker, no switch");
    ev = step(&r, pad(chord | PAD_DRIGHT, 0, 0), (t0 + 2000) * MS, eng, emu);
    CHECK(!ev, "held on: fires once");
    step(&r, pad(0, 0, 0), (t0 + 2100) * MS, eng, emu);
    t0 = 4000;
    step(&r, pad(chord | PAD_DRIGHT, 0, 0), t0 * MS, eng, emu);
    step(&r, pad(chord | PAD_DRIGHT, 0, 0), (t0 + 500) * MS, eng, emu);
    CHECK(!strcmp(plr_sound_name(&r), "both"), "again: both heard");
    step(&r, pad(0, 0, 0), (t0 + 600) * MS, eng, emu);
    t0 = 5000;
    step(&r, pad(chord | PAD_DRIGHT, 0, 0), t0 * MS, eng, emu);
    step(&r, pad(chord | PAD_DRIGHT, 0, 0), (t0 + 500) * MS, eng, emu);
    CHECK(!strcmp(plr_sound_name(&r), "emu only"), "again: the emulator alone");
    step(&r, pad(0, 0, 0), (t0 + 600) * MS, eng, emu);
    // explicit now: a switch no longer changes the sound
    plr_set_mode(&r, PL_TO_ENGINE);
    CHECK(plr_sound_off(&r, PL_SIDE_ENGINE) && !plr_sound_off(&r, PL_SIDE_EMU), "explicit: the routing leaves the sound alone");
    // the toggles (our app's keys, the CLI), each side independently
    CHECK(plr_sound_toggle(&r, PL_SIDE_EMU) && !strcmp(plr_sound_name(&r), "none"), "toggle the emulator: none heard");
    CHECK(!plr_sound_set(&r, PL_SIDE_EMU, true), "set to what it is: no change");
    u32 n = r.sound_changes;
    CHECK(plr_sound_cycle(&r) && !strcmp(plr_sound_name(&r), "both") && r.sound_changes == n + 2, "cycle from none: both");
    CHECK(plr_sound_toggle(&r, PL_SIDE_ENGINE) && plr_sound_off(&r, PL_SIDE_ENGINE) && !plr_sound_off(&r, PL_SIDE_EMU),
          "toggle our app alone");
    CHECK(!plr_sound_set(&r, 7, true) && !plr_sound_off(&r, -1), "a side out of range: nothing");
    // a start state (padrouter --sound-start emu): explicit from the start, so the emulator mode doesn't mute our app
    plr_init(&r, PL_TO_EMU);
    plr_sound_set(&r, PL_SIDE_EMU, true);
    plr_sound_set(&r, PL_SIDE_ENGINE, false);
    CHECK(!plr_sound_off(&r, PL_SIDE_ENGINE) && plr_sound_off(&r, PL_SIDE_EMU), "start state: our app heard, the emulator muted");
    // the flags ride the stream
    PlState s, t;
    memset(&s, 0, sizeof s);
    s.flags = PL_F_LIVE | PL_F_SOUND_OFF | PL_F_OTHER_SOUND_OFF;
    s.speed = 2;
    u8 buf[PL_STATE_SIZE];
    pl_state_write(buf, &s);
    CHECK(pl_state_read(buf, sizeof buf, &t) && (t.flags & PL_F_SOUND_OFF) && (t.flags & PL_F_OTHER_SOUND_OFF) && t.speed == 2,
          "SMPR: the sound bits beside the speed");
    PlHello h = { PL_ROLE_ENGINE, PL_CMD_SOUND_EMU, 9, 0 }, g;
    u8 hb[PL_HELLO_SIZE];
    pl_hello_write(hb, &h);
    CHECK(pl_hello_read(hb, sizeof hb, &g) && g.cmd == PL_CMD_SOUND_EMU, "SMPC: a sound command");
}

static void test_stream(void)
{
    PlState s, t;
    memset(&s, 0, sizeof s);
    s.flags = PL_F_LIVE | PL_F_MUTE;
    s.mode = PL_TO_MIRROR;
    s.seq = 0x01020304u;
    s.markers = 7;
    s.clock_ns = 0x1122334455667788ull;
    s.pad[1] = pad(PAD_A | PAD_L | PAD_DRIGHT, -80, 79);
    s.pad[1].st.cx = -128;
    s.pad[1].st.cy = 127;
    s.pad[1].st.l = 200;
    s.pad[1].st.r = 3;
    s.bot_seq = 201;
    s.bot_op[2] = s.bot_op[3] = PL_BOT_TOGGLE;
    u8 buf[PL_STATE_SIZE];
    pl_state_write(buf, &s);
    CHECK(pl_state_read(buf, PL_STATE_SIZE, &t), "SMPR reads back");
    CHECK(t.flags == s.flags && t.mode == s.mode && t.seq == s.seq && t.markers == 7 && t.clock_ns == s.clock_ns, "SMPR header");
    CHECK(t.bot_seq == 201 && !t.bot_op[0] && !t.bot_op[1] && t.bot_op[2] == PL_BOT_TOGGLE && t.bot_op[3] == PL_BOT_TOGGLE,
          "SMPR: the CPU command");
    CHECK(!memcmp(&t.pad[1].st, &s.pad[1].st, sizeof(GcStatus)) && t.pad[1].connected && !t.pad[0].connected, "SMPR pads");
    CHECK(!pl_state_read(buf, PL_STATE_SIZE - 1, &t), "SMPR: wrong size refused");
    buf[0] = 'X';
    CHECK(!pl_state_read(buf, PL_STATE_SIZE, &t), "SMPR: wrong magic refused");
    PlHello h = { PL_ROLE_EMU, PL_CMD_MARK, 4242, 0x46 }, g;
    u8 hb[PL_HELLO_SIZE];
    pl_hello_write(hb, &h);
    CHECK(pl_hello_read(hb, PL_HELLO_SIZE, &g) && g.role == PL_ROLE_EMU && g.cmd == PL_CMD_MARK && g.id == 4242 && g.bots == 0x46, "SMPC round trip (the CPUs byte too)");
    CHECK(!pl_hello_read(buf, PL_STATE_SIZE, &g), "SMPC: an SMPR refused");
    h.role = PL_ROLE_EMU_CPU;
    pl_hello_write(hb, &h);
    CHECK(pl_hello_read(hb, PL_HELLO_SIZE, &g) && g.role == PL_ROLE_EMU_CPU, "SMPC: an emulator probe's role");
    hb[5] = 77;
    CHECK(pl_hello_read(hb, PL_HELLO_SIZE, &g) && g.role == PL_ROLE_ENGINE, "SMPC: an unknown role reads as our app's");
}

static void test_dsu(void)
{
    CHECK(dsu_crc32((const u8 *)"123456789", 9) == 0xCBF43926u, "CRC-32 check value");
    u8 m[128];
    DsuRequest rq;
    s32 n = dsu_write_request(m, 99, DSU_MSG_VERSION);
    CHECK(n == 20 && dsu_parse_request(m, n, &rq) && rq.type == DSU_MSG_VERSION, "VersionRequest");
    n = dsu_write_request(m, 99, DSU_MSG_PORTS);
    CHECK(n == 28 && dsu_parse_request(m, n, &rq) && rq.type == DSU_MSG_PORTS && rq.count == 4 && rq.pads[3] == 3, "ListPorts");
    n = dsu_write_request(m, 99, DSU_MSG_DATA);
    CHECK(n == 28 && dsu_parse_request(m, n, &rq) && rq.type == DSU_MSG_DATA && rq.flags == 0, "PadDataRequest");
    m[22] ^= 1;
    CHECK(!dsu_parse_request(m, n, &rq), "a bad CRC is refused");
    CHECK(dsu_write_version(m, 5) == DSU_VERSION_SIZE && !memcmp(m, "DSUS", 4) && ss_r16(m + 6) == DSU_VERSION_SIZE - 16, "VersionResponse");
    n = dsu_write_port_info(m, 5, 2, true);
    CHECK(n == 32 && m[20] == 2 && m[21] == 2 && ss_r32(m + 16) == DSU_MSG_PORTS, "PortInfo: pad 2 connected");

    // every button on its bit and analog byte
    struct { u16 gc; u8 b1, b2; s32 analog; } map[] = {
        { PAD_A, 0, 0x40, 5 }, { PAD_B, 0, 0x80, 4 }, { PAD_X, 0, 0x20, 6 }, { PAD_Y, 0, 0x10, 7 }, { PAD_Z, 0, 0x08, 8 },
        { PAD_START, 0x08, 0, -1 }, { PAD_DUP, 0x10, 0, 3 }, { PAD_DRIGHT, 0x20, 0, 2 }, { PAD_DDOWN, 0x40, 0, 1 },
        { PAD_DLEFT, 0x80, 0, 0 }, { PAD_L, 0x02, 0x01, -1 }, { PAD_R, 0x04, 0x02, -1 },
    };
    DsuPadData d;
    for (size_t i = 0; i < sizeof map / sizeof map[0]; i++) {
        PlPad p = pad(map[i].gc, 0, 0);
        n = dsu_write_pad_data(m, 5, 0, &p, (u32)i, 1234);
        CHECK(n == DSU_PAD_DATA_SIZE && dsu_read_pad_data(m, n, &d), "PadData %zu reads back", i);
        CHECK(d.buttons1 == map[i].b1 && d.buttons2 == map[i].b2, "button %04x: bits %02x %02x (want %02x %02x)", map[i].gc,
              d.buttons1, d.buttons2, map[i].b1, map[i].b2);
        for (s32 a = 0; a < 12; a++)
            CHECK(d.analog[a] == (a == map[i].analog ? 255 : 0), "button %04x: analog byte %d = %d", map[i].gc, (int)a, d.analog[a]);
        CHECK(d.state == 2 && d.counter == (u32)i && d.lx == 128 && d.ly == 128, "button %04x: connected, centred", map[i].gc);
    }
    // triggers: the analog value in the R2/L2 bytes, the L2/R2 digital bits past PAD_CLICK_ANALOG, L3/R3 only on the click
    PlPad p = pad(0, 0, 0);
    p.st.l = PAD_CLICK_ANALOG;
    p.st.r = PAD_CLICK_ANALOG + 1;
    dsu_write_pad_data(m, 5, 0, &p, 0, 0);
    dsu_read_pad_data(m, DSU_PAD_DATA_SIZE, &d);
    CHECK(d.analog[11] == PAD_CLICK_ANALOG && d.analog[10] == PAD_CLICK_ANALOG + 1, "analog triggers: L2 %d R2 %d", d.analog[11], d.analog[10]);
    CHECK(d.buttons2 == 0x02 && d.buttons1 == 0, "the R2 bit past the threshold, no L3/R3 without a click");
    // the sticks through Dolphin's DSU input: exact for every value a pad reports
    for (s32 v = -127; v <= 127; v++) {
        PlPad q = pad(0, (s8)v, (s8)-v);
        q.st.cx = (s8)v;
        q.st.cy = (s8)(v / 2);
        dsu_write_pad_data(m, 5, 1, &q, 0, 0);
        dsu_read_pad_data(m, DSU_PAD_DATA_SIZE, &d);
        CHECK(dsu_dolphin_stick(d.lx) == v && dsu_dolphin_stick(d.ly) == -v && dsu_dolphin_stick(d.rx) == v &&
              dsu_dolphin_stick(d.ry) == v / 2, "stick %d through Dolphin: %d %d", (int)v, (int)dsu_dolphin_stick(d.lx),
              (int)dsu_dolphin_stick(d.ly));
        // Cemu's and Eden's reading (b / 255 * 2 - 1; (b - 127) / 127): within one byte of v / 127 and the same sign
        double cemu = (double)d.lx / 255.0 * 2.0 - 1.0;
        CHECK((v == 0 || (cemu > 0) == (v > 0)) && cemu * 127.5 - v < 1.5 && v - cemu * 127.5 < 1.5, "stick %d through Cemu: %f", (int)v, cemu);
    }
    // a disconnected port: no buttons, centred, state 0
    p = pad(PAD_A, 50, 50);
    p.connected = false;
    dsu_write_pad_data(m, 5, 3, &p, 0, 0);
    dsu_read_pad_data(m, DSU_PAD_DATA_SIZE, &d);
    CHECK(d.state == 0 && !d.buttons2 && d.lx == 128 && d.pad_id == 3, "a disconnected pad reads empty");
}

static void test_n64(void)
{
    PlPad p = pad(0, 80, -80);
    u32 k = pl_n64_buttons(&p);
    CHECK((s8)(k >> 16) == 80 && (s8)(k >> 24) == -80, "full tilt: +-80 (%d %d)", (s8)(k >> 16), (s8)(k >> 24));
    p = pad(0, 40, 0);
    k = pl_n64_buttons(&p);
    CHECK((s8)(k >> 16) == 39, "half tilt as our app scales it: 40 -> 63 -> 39 (%d)", (s8)(k >> 16));
    p = pad(PAD_A | PAD_B | PAD_START, 0, 0);
    CHECK(pl_n64_buttons(&p) == ((1u << 7) | (1u << 6) | (1u << 4)), "A B Start");
    p = pad(PAD_Z, 0, 0);
    CHECK(pl_n64_buttons(&p) == (1u << 5), "Z = Z");
    p = pad(PAD_L, 0, 0);
    CHECK(pl_n64_buttons(&p) == (1u << 5), "L click = Z");
    p = pad(0, 0, 0);
    p.st.l = PAD_CLICK_ANALOG + 1;
    CHECK(pl_n64_buttons(&p) == (1u << 5), "L past the threshold = Z");
    p.st.l = PAD_CLICK_ANALOG;
    CHECK(pl_n64_buttons(&p) == 0, "L at the threshold: nothing");
    p = pad(PAD_R, 0, 0);
    CHECK(pl_n64_buttons(&p) == (1u << 12), "R = R");
    p = pad(PAD_X, 0, 0);
    CHECK(pl_n64_buttons(&p) == (1u << 11), "X = C up");
    p = pad(PAD_DUP, 0, 0);
    CHECK(pl_n64_buttons(&p) == ((1u << 3) | (1u << 13)), "D-pad up = D up + L (taunt)");
    p = pad(0, 0, 0);
    p.st.cx = -41;
    p.st.cy = 20;
    CHECK(pl_n64_buttons(&p) == (1u << 9), "C-stick left past half = C left");
    p.st.cx = -40;
    CHECK(pl_n64_buttons(&p) == 0, "C-stick under half: nothing");
    p.st.cx = 60;
    p.st.cy = -70;
    CHECK(pl_n64_buttons(&p) == (1u << 10), "a diagonal C-stick: its dominant axis (down)");
    p.connected = false;
    CHECK(pl_n64_buttons(&p) == 0, "unplugged: nothing");
}

static void test_lock(void)
{
    u8 b[PL_TICKROW_SIZE];
    PlTickReq q = { PL_ROLE_EMU, PL_TQ_BYE, 0xABCD1234u, 7, 123456, 99 }, q2;
    pl_tickreq_write(b, &q);
    CHECK(pl_tickreq_read(b, PL_TICKREQ_SIZE, &q2) && q2.role == PL_ROLE_EMU && q2.flags == PL_TQ_BYE && q2.id == 0xABCD1234u && q2.epoch == 7 &&
              q2.tick == 123456 && q2.seq == 99, "a tick request round-trips");
    CHECK(!pl_tickreq_read(b, PL_TICKREQ_SIZE - 1, &q2) && !pl_tickreq_read(b, PL_HELLO_SIZE, &q2), "a tick request of the wrong size is refused");
    b[0] = 'X';
    CHECK(!pl_tickreq_read(b, PL_TICKREQ_SIZE, &q2), "a tick request with the wrong magic is refused");
    PlTickRow r, r2;
    memset(&r, 0, sizeof r);
    r.kind = PL_TK_ROW;
    r.flags = PL_TKF_FIRST | PL_TKF_LIVE;
    r.epoch = 3, r.tick = 4000, r.seq = 55, r.age_us = 1234, r.clock_ns = 0x1122334455667788ull;
    r.pad[1] = pad(PAD_A | PAD_DLEFT, -80, 79);
    r.pad[1].st.cx = -7, r.pad[1].st.cy = 127, r.pad[1].st.l = 200, r.pad[1].st.r = 3;
    pl_tickrow_write(b, &r);
    CHECK(pl_tickrow_read(b, PL_TICKROW_SIZE, &r2) && r2.kind == PL_TK_ROW && r2.flags == r.flags && r2.epoch == 3 && r2.tick == 4000 &&
              r2.seq == 55 && r2.age_us == 1234 && r2.clock_ns == r.clock_ns && !r2.pad[0].connected && r2.pad[1].connected &&
              !memcmp(&r2.pad[1].st, &r.pad[1].st, sizeof r.pad[1].st), "a tick row round-trips");
    CHECK(!pl_tickrow_read(b, PL_TICKROW_SIZE - 1, &r2), "a tick row of the wrong size is refused");
    b[5] = 9;
    CHECK(!pl_tickrow_read(b, PL_TICKROW_SIZE, &r2), "a tick row of an unknown kind is refused");

    // the GameCube's PADStatus bits (Dolphin's PAD_BUTTON_*)
    PlPad p = pad(PAD_A | PAD_B | PAD_X | PAD_Y | PAD_START | PAD_Z, 0, 0);
    CHECK(pl_pad_hw_buttons(&p.st) == (0x0100 | 0x0200 | 0x0400 | 0x0800 | 0x1000 | 0x0010), "A B X Y Start Z on the console's bits");
    p = pad(PAD_L | PAD_R | PAD_DUP | PAD_DDOWN | PAD_DLEFT | PAD_DRIGHT, 0, 0);
    CHECK(pl_pad_hw_buttons(&p.st) == (0x0040 | 0x0020 | 0x0008 | 0x0004 | 0x0001 | 0x0002), "L R and the D-pad on the console's bits");
    p = pad(PAD_CUP | PAD_CLEFT, 0, 0);
    CHECK(pl_pad_hw_buttons(&p.st) == 0, "C buttons are not the GameCube's");
    // the N64's button_hold word (include/PR/os_cont.h)
    p = pad(PAD_A | PAD_B | PAD_START | PAD_Z, 0, 0);
    CHECK(pl_n64_hold(&p) == (0x8000 | 0x4000 | 0x1000 | 0x2000), "A B Start Z in button_hold");
    p = pad(PAD_R, 80, -80);
    CHECK(pl_n64_hold(&p) == 0x0010 && pl_n64_stick(&p, 0) == 80 && pl_n64_stick(&p, 1) == -80, "R and the stick in button_hold / stick_range");
    p = pad(PAD_DUP, 0, 0);
    CHECK(pl_n64_hold(&p) == (0x0800 | 0x0020), "D-pad up = D up + L (the taunt)");
    p = pad(PAD_X, 0, 0);
    p.st.cx = 70;
    CHECK(pl_n64_hold(&p) == (0x0008 | 0x0001), "X = C up, the C-stick right = C right");
    p = pad(PAD_DDOWN | PAD_DLEFT | PAD_DRIGHT, 0, 0);
    CHECK(pl_n64_hold(&p) == (0x0400 | 0x0200 | 0x0100), "the D-pad's other directions");
}

int main(void)
{
    test_routing();
    test_bot_combos();
    test_place_combo();
    test_speed_combos();
    test_rotate_combo();
    test_sound();
    test_stream();
    test_dsu();
    test_n64();
    test_lock();
    if (s_fails) {
        printf("frontend_padlink: %d failures\n", s_fails);
        return 1;
    }
    printf("frontend_padlink: ok\n");
    return 0;
}
