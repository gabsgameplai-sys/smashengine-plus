// frontend_gcpad — a GameCube controller from the adapter's raw bytes to each game's pad (FRONTEND §3.9).
//
//   frontend_gcpad [--iso melee.iso]
//
// 1. Headless (always): the Wii U adapter's report parsed as Dolphin parses it; the console's origin
//    (the first report after a controller connects, pad.c ClampS8/ClampU8 against it; X+Y+Start held
//    3 s takes a new one); the triggers' digital clicks as their own bits; each game's mapping: Melee
//    the click alone as L/R (never the analog value), Brawl its dead zone, SSB64 the stick
//    scaled so 80 is full tilt, Ultimate so 100 is (the Switch's full tilt; where each of its stick
//    thresholds falls), Smash 4 as is; a pad without click bits (an XInput pad through SDL).
// 1b. The report's bits on every port (the EXT-ADAPTER review, FRONTEND §3.9 "The input log"): each button bit of each port's two
//    button bytes is one PAD bit of that port and of no other, whatever the status byte says (wired, wireless, with or without the
//    rumble cable's power), Z never reads as L or R nor they as Z, a trigger's analog travel sets no button bit; and the input log's
//    lines say what the report held.
// 2. Melee (SKIP without the disc), Fox on Final Destination, fed through the same mapping from raw
//    adapter bytes: the analog trigger light-shields just above PlCo's analog_shoulder_deadzone
//    (x 140, controller.c HSD_PadClamp's clamp_analogLRMax) and not just below; with the profile's light
//    shield off (gcpad_light_shield_off) the same press is a full shield on its first tick and the one
//    below still nothing (the remap's threshold checked against the disc's); a full analog press
//    without the click never air dodges (ftCo_EscapeAir.c ftCo_80099A58 reads the digital L/R press);
//    the click does; a wavedash (jump, click + stick down-forward on the first airborne tick) slides
//    out of LandingFallSpecial.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fsession.h"
#include "gamedata.h"
#include "gcpad.h"
#include "inputlog.h"
#include "melee_game.h"
#include "sm_player.h"
#include "ult_game.h"

static int s_fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); s_fails++; } } while (0)

// A report with port 1 in the given raw state (the others empty).
static void report(u8 pkt[GC_REPORT_SIZE], const GcRaw *p1)
{
    memset(pkt, 0, GC_REPORT_SIZE);
    pkt[0] = 0x21;
    u8 *c = pkt + 1;
    c[0] = p1->type == 2 ? 0x20 : p1->type ? 0x14 : 0x00;   // wired (0x10) + the rumble power bit (0x04)
    c[1] = p1->b1;
    c[2] = p1->b2;
    c[3] = p1->sx;
    c[4] = p1->sy;
    c[5] = p1->cx;
    c[6] = p1->cy;
    c[7] = p1->l;
    c[8] = p1->r;
}

static GcRaw raw_state(u8 sx, u8 sy, u8 l, u8 r, u8 b1, u8 b2)
{
    GcRaw g = { 1, b1, b2, sx, sy, 128, 128, l, r };
    return g;
}

// Feeds one raw state through a report, the port's origin logic and the status (as gcadapter.c does).
static GcStatus feed(GcPort *port, GcRaw st, u64 now)
{
    u8 pkt[GC_REPORT_SIZE];
    GcRaw r[GC_PORTS];
    report(pkt, &st);
    if (!gcpad_parse_report(pkt, GC_REPORT_SIZE, r)) {
        printf("FAIL: report didn't parse\n");
        s_fails++;
    }
    GcStatus s;
    memset(&s, 0, sizeof s);
    if (gcpad_port_update(port, &r[0], now)) s = gcpad_status(&r[0], &port->origin);
    return s;
}

static PadFrame frame_for(const GcStatus *st, s32 game)
{
    PadContrib a;
    memset(&a, 0, sizeof a);
    gcpad_contrib(st, game, &a);
    PadFrame p;
    p.sx = (s8)(a.sx > 127 ? 127 : a.sx < -127 ? -127 : a.sx);
    p.sy = (s8)(a.sy > 127 ? 127 : a.sy < -127 ? -127 : a.sy);
    p.cx = (s8)(a.cx > 127 ? 127 : a.cx < -127 ? -127 : a.cx);
    p.cy = (s8)(a.cy > 127 ? 127 : a.cy < -127 ? -127 : a.cy);
    p.l = (u8)(a.l > 255 ? 255 : a.l);
    p.r = (u8)(a.r > 255 ? 255 : a.r);
    p.buttons = a.buttons;
    return p;
}

enum { B2_START = 0x01, B2_Z = 0x02, B2_R = 0x04, B2_L = 0x08, B1_A = 0x01, B1_X = 0x04, B1_Y = 0x08 };

static void test_mapping(void)
{
    u8 pkt[GC_REPORT_SIZE];
    GcRaw r[GC_PORTS];
    CHECK(!gcpad_parse_report(pkt, 36, r), "a short report parses");
    GcRaw none = { 0 };
    report(pkt, &none);
    pkt[0] = 0x22;
    CHECK(!gcpad_parse_report(pkt, GC_REPORT_SIZE, r), "a report with another id parses");

    // Origin: the first report after connecting (the stick rests at 131,125, the triggers at 30 and 34).
    GcPort port;
    memset(&port, 0, sizeof port);
    GcStatus s = feed(&port, raw_state(131, 125, 30, 34, 0, 0), 1);
    CHECK(port.connected && port.origin.sx == 131 && port.origin.l == 30, "first report isn't the origin");
    CHECK(s.sx == 0 && s.sy == 0 && s.l == 0 && s.r == 0 && s.buttons == 0, "the origin reads as neutral");
    // 80 right of the origin, the trigger 170 above its rest without the click, then with it
    s = feed(&port, raw_state(211, 125, 200, 34, 0, 0), 2);
    CHECK(s.sx == 80 && s.sy == 0 && s.l == 170 && !(s.buttons & PAD_L), "stick/trigger above origin: sx %d l %d b %x", s.sx, s.l, s.buttons);
    s = feed(&port, raw_state(211, 125, 200, 34, 0, B2_L), 3);
    CHECK((s.buttons & PAD_L) && !(s.buttons & PAD_R), "the L click bit isn't PAD_L");
    s = feed(&port, raw_state(131, 125, 20, 34, 0, B2_R | B2_Z), 4);
    CHECK(s.l == 0 && (s.buttons & PAD_R) && (s.buttons & PAD_Z), "trigger below its origin / R, Z bits");
    // ClampS8 (pad.c): with the origin 12 above centre the stick bottoms out at -116 - 12 = -128
    GcPort p2;
    memset(&p2, 0, sizeof p2);
    feed(&p2, raw_state(140, 128, 0, 0, 0, 0), 1);
    s = feed(&p2, raw_state(0, 128, 0, 0, 0, 0), 2);
    CHECK(s.sx == -128, "ClampS8: %d", s.sx);
    // X+Y+Start held 3 s: a new origin, once per hold
    u64 t0 = 10;
    feed(&port, raw_state(150, 110, 60, 34, B1_X | B1_Y, B2_START), t0);
    feed(&port, raw_state(150, 110, 60, 34, B1_X | B1_Y, B2_START), t0 + GC_RECAL_NS - 1);
    CHECK(port.origin.sx == 131, "recalibrated before 3 s");
    feed(&port, raw_state(150, 110, 60, 34, B1_X | B1_Y, B2_START), t0 + GC_RECAL_NS);
    CHECK(port.origin.sx == 150 && port.origin.sy == 110 && port.origin.l == 60, "X+Y+Start held 3 s didn't recalibrate");
    // unplugged, then plugged in again: a new origin
    GcRaw gone = { 0 };
    CHECK(!gcpad_port_update(&port, &gone, t0 + GC_RECAL_NS + 1) && !port.connected, "unplug");
    feed(&port, raw_state(128, 128, 25, 25, 0, 0), t0 + GC_RECAL_NS + 2);
    CHECK(port.origin.sx == 128 && port.origin.l == 25, "reconnect origin");

    // Per game: a status with the stick at 80 right, the L trigger at 255 (analog, no click), R at 60
    GcStatus full = { 80, -40, 0, 0, 255, 60, PAD_A };
    PadFrame m = frame_for(&full, MGAME_MELEE);
    CHECK(m.sx == 80 && m.sy == -40 && m.l == 255 && m.r == 60 && m.buttons == PAD_A, "Melee: %d %d %u %u %x", m.sx, m.sy, m.l, m.r, m.buttons);
    GcStatus click = full;
    click.buttons |= PAD_L;
    m = frame_for(&click, MGAME_MELEE);
    CHECK((m.buttons & PAD_L) && !(m.buttons & PAD_R), "Melee: the click is PAD_L");
    gcpad_set_brawl_partial_shield(false);   // the game's own rule (the default is the partial press)
    PadFrame b = frame_for(&full, MGAME_BRAWL);
    CHECK(b.sx == 80 && b.l == 255 && b.r == 60 && !(b.buttons & PAD_L) && !(b.buttons & PAD_R), "Brawl: analog alone is no shield: %u %u %x", b.l, b.r, b.buttons);
    b = frame_for(&click, MGAME_BRAWL);
    CHECK((b.buttons & PAD_L) && !(b.buttons & PAD_R), "Brawl: the click is PAD_L");
    PadFrame f = frame_for(&full, MGAME_SM4SH);
    CHECK(f.sx == 80 && f.l == 255 && (f.buttons & PAD_L), "Smash 4");
    PadFrame n = frame_for(&full, MGAME_SSB64);
    CHECK(n.sx == 127 && n.sy == -63 && (n.buttons & PAD_L), "SSB64: sx %d sy %d", n.sx, n.sy);
    PadFrame u = frame_for(&full, MGAME_ULTIMATE);
    CHECK(u.sx == 101 && u.sy == -50 && (u.buttons & PAD_L), "Ultimate: sx %d sy %d", u.sx, u.sy);
    GcStatus big = { 100, -128, 0, 0, 0, 0, 0 };
    u = frame_for(&big, MGAME_ULTIMATE);
    CHECK(u.sx == 127 && u.sy == -127, "Ultimate clamp: %d %d", u.sx, u.sy);

    // A pad without click bits (SDL, XInput): Melee's click near the end of the travel, the others at ~30%
    PadContrib a;
    memset(&a, 0, sizeof a);
    gcpad_triggers(MGAME_MELEE, PAD_CLICK_ANALOG_MELEE, 0, -1, -1, &a);
    CHECK(!(a.buttons & PAD_L) && a.l == PAD_CLICK_ANALOG_MELEE, "Melee, no click bits: %d is not yet a click", PAD_CLICK_ANALOG_MELEE);
    memset(&a, 0, sizeof a);
    gcpad_triggers(MGAME_MELEE, PAD_CLICK_ANALOG_MELEE + 1, 0, -1, -1, &a);
    CHECK(a.buttons & PAD_L, "Melee, no click bits: the end of the travel clicks");
    memset(&a, 0, sizeof a);
    gcpad_triggers(MGAME_MELEE, 255, 0, 0, -1, &a);
    CHECK(!(a.buttons & PAD_L), "Melee with a click bit: the analog value alone must not click");
    memset(&a, 0, sizeof a);
    gcpad_triggers(MGAME_SSB64, PAD_CLICK_ANALOG + 1, 0, -1, -1, &a);
    CHECK(a.buttons & PAD_L, "SSB64: ~30%% shields");
    memset(&a, 0, sizeof a);
    gcpad_triggers(MGAME_BRAWL, PAD_CLICK_ANALOG + 1, 0, 0, 0, &a);
    CHECK(!(a.buttons & PAD_L), "Brawl: a partial press with a click bit unset doesn't shield (the pad's L/R bit is the shield)");
    memset(&a, 0, sizeof a);
    gcpad_triggers(MGAME_BRAWL, PAD_CLICK_ANALOG_BRAWL, 0, -1, -1, &a);
    CHECK(!(a.buttons & PAD_L), "Brawl, no click bits: %d is not yet a click", PAD_CLICK_ANALOG_BRAWL);
    memset(&a, 0, sizeof a);
    gcpad_triggers(MGAME_BRAWL, PAD_CLICK_ANALOG_BRAWL + 1, 0, -1, -1, &a);
    CHECK(a.buttons & PAD_L, "Brawl, no click bits: the end of the travel clicks");
    // the partial press (the default setting): past ~30% shields, click bit or not
    gcpad_set_brawl_partial_shield(true);
    memset(&a, 0, sizeof a);
    gcpad_triggers(MGAME_BRAWL, PAD_CLICK_ANALOG + 1, 0, 0, 0, &a);
    CHECK(a.buttons & PAD_L, "Brawl, partial press on: ~30%% shields without the click");
    memset(&a, 0, sizeof a);
    gcpad_triggers(MGAME_BRAWL, PAD_CLICK_ANALOG, 0, -1, -1, &a);
    CHECK(!(a.buttons & PAD_L), "Brawl, partial press on: %d is not yet a press", PAD_CLICK_ANALOG);
}

// Every port of one report: port `on` with b1 / b2 and status byte `st`, the others with what `others` says (b2 Start, a held L
// trigger at 200), so a bit that leaked from another port would show.
static void report4(u8 pkt[GC_REPORT_SIZE], s32 on, u8 st, u8 b1, u8 b2)
{
    memset(pkt, 0, GC_REPORT_SIZE);
    pkt[0] = 0x21;
    for (s32 i = 0; i < GC_PORTS; i++) {
        u8 *c = pkt + 1 + 9 * i;
        c[0] = i == on ? st : 0x14;
        c[1] = i == on ? b1 : 0;
        c[2] = i == on ? b2 : 0;
        c[3] = c[4] = c[5] = c[6] = 128;
        c[7] = i == on ? 30 : 200;   // (the other ports: L pressed most of the way, no click)
        c[8] = 30;
    }
}

static void test_report_bits(void)
{
    static const struct { u8 byte, bit; u16 pad; const char *name; } kBits[] = {
        { 1, 0x01, PAD_A, "A" },          { 1, 0x02, PAD_B, "B" },         { 1, 0x04, PAD_X, "X" },         { 1, 0x08, PAD_Y, "Y" },
        { 1, 0x10, PAD_DLEFT, "DLEFT" },  { 1, 0x20, PAD_DRIGHT, "DRIGHT" }, { 1, 0x40, PAD_DDOWN, "DDOWN" }, { 1, 0x80, PAD_DUP, "DUP" },
        { 2, 0x01, PAD_START, "START" },  { 2, 0x02, PAD_Z, "Z" },         { 2, 0x04, PAD_R, "R" },         { 2, 0x08, PAD_L, "L" },
    };
    static const u8 kStatus[] = { 0x10, 0x14, 0x20, 0x24 };   // wired, wired + rumble power, wireless (a WaveBird), wireless + power
    for (size_t si = 0; si < sizeof kStatus; si++)
        for (s32 port = 0; port < GC_PORTS; port++)
            for (size_t k = 0; k < sizeof kBits / sizeof kBits[0]; k++) {
                u8 pkt[GC_REPORT_SIZE];
                report4(pkt, port, kStatus[si], kBits[k].byte == 1 ? kBits[k].bit : 0, kBits[k].byte == 2 ? kBits[k].bit : 0);
                GcRaw r[GC_PORTS];
                CHECK(gcpad_parse_report(pkt, GC_REPORT_SIZE, r), "report didn't parse");
                for (s32 q = 0; q < GC_PORTS; q++) {
                    GcPort gp;
                    memset(&gp, 0, sizeof gp);
                    GcRaw rest = r[q];   // (the origin: the same report with nothing pressed)
                    rest.b1 = rest.b2 = 0;
                    gcpad_port_update(&gp, &rest, 1);
                    CHECK(gcpad_port_update(&gp, &r[q], 2), "status %02x port %d: not connected", kStatus[si], (int)q + 1);
                    const GcStatus st = gcpad_status(&r[q], &gp.origin);
                    const u16 want = q == port ? kBits[k].pad : 0;
                    CHECK(st.buttons == want, "status %02x, %s on port %d: port %d reads %04x, not %04x", kStatus[si], kBits[k].name, (int)port + 1,
                          (int)q + 1, st.buttons, want);
                    // and through every game's pad policy: Z stays Z, the clicks stay L / R (the analog travel adds its own L / R
                    // where the game shields on it, never a Z)
                    for (s32 g = 0; g < MGAME_COUNT; g++) {
                        const PadFrame f = frame_for(&st, g);
                        const u16 b = f.buttons;
                        CHECK(!!(b & PAD_Z) == (want == PAD_Z), "game %d, %s on port %d: port %d Z is %d", (int)g, kBits[k].name, (int)port + 1, (int)q + 1,
                              !!(b & PAD_Z));
                        if (want == PAD_Z) CHECK(!(b & (PAD_L | PAD_R)) || (q != port), "game %d: Z on port %d reads as L/R (%04x)", (int)g, (int)port + 1, b);
                        if (want == PAD_L || want == PAD_R) CHECK(b & want, "game %d: the %s click on port %d is lost (%04x)", (int)g, kBits[k].name, (int)port + 1, b);
                    }
                }
            }
    // an empty port (status 0) reads as no controller, its bytes ignored
    u8 pkt[GC_REPORT_SIZE];
    report4(pkt, 2, 0x00, 0xFF, 0x0F);
    GcRaw r[GC_PORTS];
    gcpad_parse_report(pkt, GC_REPORT_SIZE, r);
    GcPort gp;
    memset(&gp, 0, sizeof gp);
    CHECK(!gcpad_port_update(&gp, &r[2], 1), "an empty port connects");
    // the report's size and id: 37 bytes and 0x21 (Dolphin's GCAdapter.cpp check), nothing else
    CHECK(!gcpad_parse_report(pkt, GC_REPORT_SIZE + 1, r), "a 38-byte report parses");

    // The input log's lines
    char line[256];
    const u8 c[9] = { 0x14, 0x01, 0x02, 0x80, 0x80, 0x80, 0x80, 0x1e, 0x20 };
    GcStatus st = { 0, 0, 0, 0, 0, 2, PAD_A | PAD_Z };
    inputlog_adapter_port(c, &st, line, sizeof line);
    CHECK(!strcmp(line, "14 01 02 80 80 80 80 1e 20 | wired, rumble power | [A Z] L 0 R 2 | stick 0 0 C 0 0"), "adapter line: %s", line);
    inputlog_pad_buttons(0, line, sizeof line);
    CHECK(!strcmp(line, "-"), "no buttons: %s", line);
    inputlog_pad_buttons(PAD_Z | PAD_L | PAD_R | PAD_START, line, sizeof line);
    CHECK(!strcmp(line, "Z L R START"), "pad buttons: %s", line);
    inputlog_game_buttons(0x10 | 0x20 | 0x1000, line, sizeof line);
    CHECK(!strcmp(line, "Z L DU"), "game buttons: %s", line);
    char tiny[4];
    inputlog_pad_buttons(PAD_A | PAD_B | PAD_X, tiny, sizeof tiny);
    CHECK(strlen(tiny) < sizeof tiny, "a short buffer overflows");
    // when a line is due
    u8 d[9];
    memcpy(d, c, 9);
    CHECK(!inputlog_adapter_due(c, d), "the same bytes are due");
    d[2] = 0x06;
    CHECK(inputlog_adapter_due(c, d), "a button byte's change isn't due");
    memcpy(d, c, 9), d[7] = (u8)(c[7] + INPUTLOG_TRIGGER_STEP - 1);
    CHECK(!inputlog_adapter_due(c, d), "a trigger's small move is due");
    d[7] = (u8)(c[7] + INPUTLOG_TRIGGER_STEP);
    CHECK(inputlog_adapter_due(c, d), "a trigger's move isn't due");
    memcpy(d, c, 9), d[3] = (u8)(c[3] + INPUTLOG_STICK_STEP - 1);
    CHECK(!inputlog_adapter_due(c, d), "a stick's small move is due");
    PadFrame f0 = { 0 }, f1 = { 0 };
    f0.l = 3;
    CHECK(inputlog_pad_due(&f0, &f1), "a trigger back to 0 isn't due");
    f0.l = 0, f1.buttons = PAD_Z;
    CHECK(inputlog_pad_due(&f0, &f1), "a pad's button isn't due");
}

// --- 2. Melee ----------------------------------------------------------------------------------------

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static FSession s_run;

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

static bool slot_for(s32 game, const char *id, MatchSlot *out)
{
    s32 cell = session_cell_find_in(&s_content, id, game), e = session_cell_entry(&s_content, cell, game);
    if (e < 0 || !s_content.roster[e].ok) return false;
    memset(out, 0, sizeof *out);
    out->active = 1;
    out->game = (u8)game;
    out->fighter = (s16)s_content.roster[e].fighter;
    out->kind = (s16)s_content.roster[e].kind;
    return true;
}

static GcPort s_port;
static u64 s_now;
static bool s_light_off;   // the profile's light shield off (gcpad_light_shield_off, as ctlmap_apply runs it)

// One tick with P1's controller in this raw state (the origin: stick 128, triggers 30).
static void step_raw(GcRaw st)
{
    PadFrame in[SESSION_MAX_PLAYERS];
    memset(in, 0, sizeof in);
    GcStatus s = feed(&s_port, st, ++s_now);
    in[0] = frame_for(&s, MGAME_MELEE);
    if (s_light_off) gcpad_light_shield_off(&in[0]);
    MatchKey k;
    if (fsession_pending_key(&s_run, &k)) asset_cache_get(&s_cache, &k, true);
    fsession_step(&s_run, in);
}

static GcRaw rest(void) { return raw_state(128, 128, 30, 30, 0, 0); }

static const Entity *fox(void) { return player_active_c(&s_run.sim.world, 0); }

// Steps neutral until Fox waits on the ground (or gives up).
static bool settle(void)
{
    for (int i = 0; i < 240; i++) {
        const Entity *e = fox();
        if (e && e->sm.id == MS_WAIT && e->situation == SM_GROUND) return true;
        step_raw(rest());
    }
    return false;
}

static bool guards(s32 id) { return id == MS_GUARDON || id == MS_GUARD || id == MS_GUARDREFLECT; }

static void test_melee(void)
{
    MatchDesc d;
    memset(&d, 0, sizeof d);
    d.seed = 3;
    d.stage = (s16)s_content.default_stage[MGAME_MELEE];
    d.stage_game = MGAME_MELEE;
    if (!slot_for(MGAME_MELEE, "fox", &d.slot[0]) || !slot_for(MGAME_MELEE, "fox", &d.slot[1])) {
        printf("FAIL: Fox isn't offered in Melee\n");
        s_fails++;
        return;
    }
    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;   // (scripted tick by tick from the match's first)
    fsession_init(&s_run, &s_content, (FSessionAssets){ get_assets, &s_cache }, 11);
    fsession_start_loading(&s_run, &d);
    memset(&s_port, 0, sizeof s_port);
    for (int t = 0; t < 400 && s_run.st.phase != SESSION_MATCH; t++) step_raw(rest());
    if (s_run.st.phase != SESSION_MATCH || !settle()) {
        printf("FAIL: no Melee match / Fox never stands\n");
        s_fails++;
        return;
    }
    const World *w = &s_run.sim.world;
    // The light shield's threshold in trigger units above the origin: HSD scales by 140 (gmmain.c
    // clamp_analogLRMax / scale_analogLR), and a value at or under analog_shoulder_deadzone reads 0.
    f32 dz = CD(w, analog_shoulder_deadzone);
    s32 above = (s32)(dz * 140.0F) + 1;
    while ((f32)(above - 1) / 140.0F > dz) above--;
    s32 below = above - 1;
    printf("melee: analog_shoulder_deadzone %.4f -> light shield from %d above the trigger's origin (%.0f%% of 140)\n",
           (double)dz, (int)above, (double)above * 100.0 / 140.0);

    // A. below the threshold: no shield; above: a light shield (GuardOn -> Guard)
    bool guarded = false;
    for (int i = 0; i < 12; i++) {
        step_raw(raw_state(128, 128, (u8)(30 + below), 30, 0, 0));
        guarded |= guards(fox()->sm.id);
    }
    CHECK(!guarded, "Melee: the trigger %d above its origin (<= the dead zone) shielded", (int)below);
    for (int i = 0; i < 6; i++) step_raw(rest());
    guarded = false;
    for (int i = 0; i < 12; i++) {
        step_raw(raw_state(128, 128, (u8)(30 + above), 30, 0, 0));
        guarded |= guards(fox()->sm.id);
    }
    CHECK(guarded, "Melee: the trigger %d above its origin didn't light-shield", (int)above);
    CHECK(!(melee_ext((Entity *)fox())->in.held[0] & (1u << 6)), "Melee: an analog light shield set the digital L bit");
    f32 light = melee_ext((Entity *)fox())->in.trigger[0];
    CHECK(light > 0.0F && light < 1.0F, "Melee: the light press read %.4f, not a light shield", (double)light);
    for (int i = 0; i < 30; i++) step_raw(rest());
    CHECK(settle(), "Melee: Fox didn't come back to Wait after the shield");

    // A2. the light shield off (the local remap): the same press is a full shield (1.0) on the same tick, still without the
    // click; under the threshold it is still nothing. The remap's threshold is the disc's.
    CHECK(GC_MELEE_TRIGGER_PRESSED == above, "Melee: gcpad_light_shield_off's threshold %d is not the disc's %d",
          GC_MELEE_TRIGGER_PRESSED, (int)above);
    printf("melee: shield_press_threshold %.4f (the powershield window's start, %.1f of 140)\n",
           (double)CD(w, shield_press_threshold), (double)(CD(w, shield_press_threshold) * 140.0F));
    CHECK(CD(w, shield_press_threshold) <= dz, "Melee: the powershield window opens over the dead zone: the remap would move it");
    s_light_off = true;
    guarded = false;
    for (int i = 0; i < 12; i++) {
        step_raw(raw_state(128, 128, (u8)(30 + below), 30, 0, 0));
        guarded |= guards(fox()->sm.id);
    }
    CHECK(!guarded, "Melee, light shield off: the trigger %d above its origin shielded", (int)below);
    for (int i = 0; i < 6; i++) step_raw(rest());
    s32 first_off = -1;
    f32 full = 0.0F;
    for (int i = 0; i < 12; i++) {
        step_raw(raw_state(128, 128, (u8)(30 + above), 30, 0, 0));
        if (first_off < 0 && guards(fox()->sm.id)) first_off = i;
        if (i == 11) full = melee_ext((Entity *)fox())->in.trigger[0];
    }
    printf("melee: light shield off: the %d press guards from its tick %d, trigger %.4f\n", (int)above, (int)first_off,
           (double)full);
    CHECK(first_off == 0, "Melee, light shield off: the press didn't shield on its first tick (%d)", (int)first_off);
    CHECK(full == 1.0F, "Melee, light shield off: the press read %.4f, not a full shield", (double)full);
    CHECK(!(melee_ext((Entity *)fox())->in.held[0] & (1u << 6)), "Melee, light shield off: the remap set the digital L bit");
    s_light_off = false;
    for (int i = 0; i < 30; i++) step_raw(rest());
    CHECK(settle(), "Melee: Fox didn't come back to Wait after the full shield");

    // B. in the air, the trigger fully down without its click: never an air dodge
    step_raw(raw_state(128, 128, 30, 30, B1_X, 0));
    bool dodged = false, airborne = false;
    for (int i = 0; i < 14; i++) {
        bool air = fox()->situation != SM_GROUND;
        airborne |= air;
        step_raw(raw_state(128, 128, air ? 255 : 30, 30, 0, 0));
        dodged |= fox()->sm.id == MS_ESCAPEAIR;
    }
    CHECK(airborne && !dodged, "Melee: a full analog press without the click air-dodged (airborne %d)", airborne);
    // C. the click (still in the air): an air dodge on that tick
    step_raw(raw_state(128, 128, 255, 30, 0, B2_L));
    CHECK(fox()->sm.id == MS_ESCAPEAIR, "Melee: the L click in the air didn't air dodge (state %d)", fox()->sm.id);
    for (int i = 0; i < 80; i++) step_raw(rest());
    CHECK(settle(), "Melee: Fox didn't land after the air dodge");

    // D. a wavedash: jump, then on the first airborne tick the click with the stick down-forward
    f32 x0 = fox()->posture.pos.x;
    s32 dir = fox()->posture.facing;
    step_raw(raw_state(128, 128, 30, 30, B1_X, 0));
    int guard = 0;
    while (fox()->situation == SM_GROUND && guard++ < 10) step_raw(rest());
    u8 sx = (u8)(128 + 60 * dir), sy = 128 - 60;
    step_raw(raw_state(sx, sy, 255, 30, 0, B2_L));
    bool wd_dodge = fox()->sm.id == MS_ESCAPEAIR, landed_special = false;
    for (int i = 0; i < 10; i++) {
        step_raw(rest());
        landed_special |= fox()->sm.id == MS_LANDINGFALLSPECIAL;
    }
    f32 slide = (fox()->posture.pos.x - x0) * (f32)dir;
    printf("melee: wavedash: air dodge %d, LandingFallSpecial %d, slid %.2f\n", wd_dodge, landed_special, (double)slide);
    CHECK(wd_dodge && landed_special && slide > 5.0F, "Melee: the wavedash didn't come out");
}

// The stick of a fake GameCube pad, raw adapter bytes about an origin of 128, swept along one axis
// through the app's mapping and Ultimate's own (kUltGame.input_from_pad: the game's curve to its axis
// byte; ult_pad_stick_value: ControlModule's stick with its 0.2 neutral): the first raw distance from
// the centre where the stick reaches `at` (> 0: up/right, at least `at`; < 0: down/left, at most it).
static s32 ult_first_raw(bool yaxis, f32 at)
{
    GcPort port;
    memset(&port, 0, sizeof port);
    (void)feed(&port, raw_state(128, 128, 0, 0, 0, 0), 1);   // connect: the origin
    for (s32 d = 0; d <= 127; d++) {
        s32 v = at > 0 ? 128 + d : 128 - d;
        if (v > 255) v = 255;
        GcStatus st = feed(&port, raw_state(yaxis ? 128 : (u8)v, yaxis ? (u8)v : 128, 0, 0, 0, 0), 2);
        PadFrame p = frame_for(&st, MGAME_ULTIMATE);
        SmPad sp;
        memcpy(&sp, &p, sizeof sp);
        InputRaw in;
        kUltGame.input_from_pad(&sp, NULL, &in);
        f32 s = ult_pad_stick_value(yaxis ? in.stick_y : in.stick_x);
        if (at > 0 ? s >= at : s <= at) return d;
    }
    return -1;
}

// Where a GameCube stick (units about its origin, Melee's 80 = its full tilt) crosses Ultimate's stick
// thresholds in the app (claim ult.input.gc-stick-range: the Switch's full tilt is 100). The game's
// side, ControlModule's stick against the common params, is the Switch traces' (ult_stick_sweep_mario
// for the walk, ult_stick_y_sweep_mario for the squat and the stick jump); before the fix the app took
// 80 as the full tilt and then put it through the game's curve as well: the walk at 22, the squat at
// 56, the jump at 58, the dash at 69, a full tilt at 80.
static void test_ult_thresholds(void)
{
    struct { const char *what; bool y; f32 at; s32 want; } t[] = {
        { "walk (out of the 0.2 neutral; walk_stick_x 0.18)", false, 0.2001F, 26 },
        { "walk left", false, -0.2001F, 26 },
        { "squat (squat_stick_y -0.66)", true, -0.66F, 66 },
        { "stick jump (jump_stick_y 0.7)", true, 0.7F, 68 },
        { "dash (dash_stick_x 0.85)", false, 0.85F, 82 },
        { "full tilt", false, 1.0F, 94 },
    };
    for (size_t i = 0; i < sizeof t / sizeof t[0]; i++) {
        s32 got = ult_first_raw(t[i].y, t[i].at);
        printf("ultimate: %s from a GameCube stick of %d\n", t[i].what, got);
        CHECK(got == t[i].want, "Ultimate %s: from %d, want %d", t[i].what, got, t[i].want);
    }
}

int main(int argc, char **argv)
{
    test_mapping();
    test_report_bits();
    test_ult_thresholds();
    printf("mapping: %s\n", s_fails ? "FAIL" : "ok");
    GameDataPaths paths = { { 0 } };
    for (int i = 1; i < argc; i++) gamedata_arg(&paths, argc, argv, &i);
    u32 games = gamedata_open(&paths, 1u << MGAME_MELEE);
    char err[256];
    if (!games) {
        printf("SKIP: no Melee disc (the Melee checks)\n");
    } else if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err) ||
               session_content_load(&s_content, &s_manifest, games, err, sizeof err)) {
        printf("FAIL: %s\n", err);
        s_fails++;
    } else {
        asset_cache_init(&s_cache, true);
        test_melee();
        asset_cache_free(&s_cache);
    }
    if (games) gamedata_close();
    printf(s_fails ? "FAIL\n" : "ok\n");
    return s_fails != 0;
}
