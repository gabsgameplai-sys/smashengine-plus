// sm4sh_menu.c: drive the game from boot into the scripted VS match (probe arg menu=1).
//
// This is a scripted menu path, not direct scene setup: the probe presses buttons through the
// VPAD override (Cemu's cemu_probe_vpad callback) and, on the character and stage select
// screens, teleports the game's own cursor onto the wanted tile before pressing A, so every
// selection goes through the game's own UI code. Screens are told apart by the vtable of the
// scene object the main loop updates (SM4SH_SCENE_UPDATE runs once per scene per frame).
//
// Port 0 is the GamePad player; ports 1-3 are added as CPUs (a single GamePad cannot join a
// second human) and the tracer overrides their input source every tick, so they only move
// when the script says so.
//
// Batch runs (probe arg batch=): after a test the match is ended through the pause menu
// (START, then L + R + A + START: "No Contest"), the results screen is passed with A, and the
// character select is driven again as a rematch: the fighters and CPUs chosen last time are
// still there, so each CPU token is picked up from its previous fighter instead of Random.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm4sh_layout.h"
#include "sm4sh_menu.h"

// VPAD button bits (Cemu src/Cafe/OS/libs/vpad/vpad.h)
#define VPAD_A 0x8000u
#define VPAD_PLUS 0x0008u
#define VPAD_L 0x0020u
#define VPAD_R 0x0010u

enum { PH_OFF, PH_BOOT, PH_CSS, PH_SSS, PH_BATTLE, PH_QUIT, PH_RESULTS };

static const cemu_probe_host *H;
static int s_phase = PH_OFF;
static long s_frames;          // scene updates seen in the current phase
static long s_vpad_reads;
static uint32_t s_hold;        // VPAD buttons to hold
static long s_hold_until;      // in VPAD reads
static uint32_t s_prev_hold;
static int s_have_cursor;
static float s_cursor[2];
static uint32_t s_cursor_addr;
static int s_prev_kind[4] = { -1, -1, -1, -1 }; // fighters on the CSS from the last match (rematch)
static long s_quit_start;                        // VPAD read the quit sequence started at

// CSS tile centres in the game's 1920x1080 cursor space, by fighter kind. Only the starting
// roster of an unlocked-nothing save is placed (Dr. Mario, Lucina, Dark Pit, Mii, Duck Hunt,
// R.O.B., G&W, Falco, Wario are unlockables). v16:
typedef struct { int kind; float x, y; } css_tile_t;
static const css_tile_t k_css_tiles_v16[] = {
    { 3, 291, 186 },  { 11, 441, 186 }, { 14, 591, 186 }, { 15, 735, 186 }, { 7, 885, 186 },
    { 39, 1035, 186 }, { 46, 1185, 186 }, { 4, 1335, 186 }, { 27, 1485, 186 }, { 41, 1635, 186 },
    { 5, 141, 306 },  { 16, 291, 306 }, { 17, 441, 306 }, { 20, 591, 306 }, { 32, 741, 306 },
    { 6, 891, 306 },  { 25, 1041, 306 }, { 24, 1191, 306 }, { 43, 1341, 306 }, { 18, 1491, 306 },
    { 29, 1641, 306 }, { 44, 1791, 306 },
    { 8, 291, 411 },  { 28, 441, 411 }, { 23, 591, 411 }, { 9, 741, 411 }, { 10, 891, 411 },
    { 33, 1041, 411 }, { 30, 1191, 411 }, { 35, 1341, 411 }, { 48, 1491, 411 }, { 13, 1641, 411 },
    { 12, 366, 507 }, { 42, 516, 507 }, { 26, 666, 507 }, { 40, 816, 507 }, { 47, 966, 507 },
    { 49, 1116, 507 }, { 50, 1266, 507 }, { 34, 1416, 507 },
    { -1, 1557, 540 },   // Random (where CPU tokens start)
};
// v304 (1.1.7, DLC owned): a 12 x 4 grid, x = 140 + 149.3 * column, rows at y 186/300/408/515
// (read from a window capture); the DLC fighters fill row 4 before Random. Kinds are v304's.
static const css_tile_t k_css_tiles_v304[] = {
    { 3, 140, 186 }, { 11, 289, 186 }, { 14, 439, 186 }, { 15, 588, 186 }, { 7, 737, 186 }, { 39, 886, 186 },
    { 46, 1036, 186 }, { 4, 1185, 186 }, { 27, 1334, 186 }, { 41, 1484, 186 }, { 5, 1633, 186 }, { 16, 1782, 186 },
    { 17, 140, 300 }, { 20, 289, 300 }, { 32, 439, 300 }, { 6, 588, 300 }, { 25, 737, 300 }, { 24, 886, 300 },
    { 43, 1036, 300 }, { 18, 1185, 300 }, { 29, 1334, 300 }, { 44, 1484, 300 }, { 8, 1633, 300 }, { 28, 1782, 300 },
    { 23, 140, 408 }, { 9, 289, 408 }, { 10, 439, 408 }, { 33, 588, 408 }, { 30, 737, 408 }, { 35, 886, 408 },
    { 48, 1036, 408 }, { 13, 1185, 408 }, { 12, 1334, 408 }, { 42, 1484, 408 }, { 26, 1633, 408 }, { 40, 1782, 408 },
    { 47, 140, 515 }, { 49, 289, 515 }, { 50, 439, 515 }, { 34, 588, 515 }, { 51, 737, 515 }, { 53, 886, 515 },
    { 54, 1036, 515 }, { 52, 1185, 515 }, { 55, 1334, 515 }, { 57, 1484, 515 }, { 56, 1633, 515 },
    { -1, 1782, 515 },   // Random (where CPU tokens start)
};
#define CSS_P2_NONE_X 700.0f   // the "None" button of port p is 450 px further right per port
#define CSS_NONE_Y 975.0f

// Stage select tiles, same space. Names are the game's stage folder names, lowercase.
// kind: the stage kind (index into the stage-name table at 0x1041CE18 on v304: 0 BattleField_f,
// 1 BattleFieldL_f, 2 End_f, ...), used by direct=1.
// A tile at x < 0 isn't placed on the stage select screen: the stage is for direct=1 only.
static struct { const char *name; float x, y, x304, y304; int kind; } k_stages[] = {
    { "end", 1350, 111, 1268, 117, 2 },   // Final Destination (v16 / v304: row 1, column 3)
    { "battlefield", -1, -1, -1, -1, 0 }, // Battlefield (BattleField_f): direct setup only
    { "kind", -1, -1, -1, -1, 0 },        // "stage kindN": any index N of the game's stage-name table, direct setup only (PB-S4-BGSURVEY)

    // More direct-only stages, kinds from the name table (read from memory, v304): 3 MarioU (Mushroom Kingdom U), 17 YoshiU (Yoshi's Woolly
    // World), 32 PikminU (Garden of Hope: soil for Olimar's Pluck).
    { "MarioU", -1, -1, -1, -1, 3 },
    { "YoshiU", -1, -1, -1, -1, 17 },
    { "PikminU", -1, -1, -1, -1, 32 },

    // PB-S4-STG2: kinds from the stage kind name table (ADDRESSES.md 0x1041CE18); direct setup only
    { "dk_returns", -1, -1, -1, -1, 9 },  // Jungle Hijinxs (DKReturns)
    { "jungle64", -1, -1, -1, -1, 10 },   // Kongo Jungle 64 (64Jungle)
    { "wufu", -1, -1, -1, -1, 43 },       // Wuhu Island (Wufu)
    { "midgar", -1, -1, -1, -1, 92 },     // Midgar (Midgar_f, DLC)
};

int sm4sh_stage_kind(int stage) { return stage >= 0 ? k_stages[stage].kind : -1; }

int sm4sh_stage_by_name(const char *name)
{
    for (size_t i = 0; i < sizeof k_stages / sizeof *k_stages; i++)
        if (!strcmp(name, k_stages[i].name)) return (int)i;
    if (!strncmp(name, "kind", 4) && name[4] >= '0' && name[4] <= '9') {
        size_t last = sizeof k_stages / sizeof *k_stages - 1;
        k_stages[last].kind = atoi(name + 4);
        return (int)last;
    }
    return -1;
}

// kind -1 = the Random tile
static int css_tile(int kind, float *x, float *y)
{
    int v304 = g_layout->nkinds == 65;
    const css_tile_t *t = v304 ? k_css_tiles_v304 : k_css_tiles_v16;
    size_t n = v304 ? sizeof k_css_tiles_v304 / sizeof *t : sizeof k_css_tiles_v16 / sizeof *t;
    for (size_t i = 0; i < n; i++)
        if (t[i].kind == kind) { *x = t[i].x; *y = t[i].y; return 1; }
    return 0;
}

void sm4sh_menu_enable(const cemu_probe_host *host)
{
    H = host;
    s_phase = PH_BOOT;
}

void sm4sh_menu_module_loaded(void)
{
    if (s_phase == PH_OFF) return;
    for (int p = 0; p < 4; p++) {
        float x, y;
        if (g_setup.kind[p] >= 0 && !css_tile(g_setup.kind[p], &x, &y)) {
            fprintf(stderr, "sm4sh menu: fighter kind %d is not on the character select screen\n", g_setup.kind[p]);
            H->quit(2);
        }
    }
    if (g_setup.stage < 0) { fputs("sm4sh menu: script needs a stage\n", stderr); H->quit(2); }
    if (k_stages[g_setup.stage].x < 0) {
        fprintf(stderr, "sm4sh menu: stage %s has no stage select tile yet (use the direct setup)\n", k_stages[g_setup.stage].name);
        H->quit(2);
    }
    H->add_hook(SM4SH_SCENE_UPDATE);
}

static void press(uint32_t buttons, long reads) { s_hold = buttons; s_hold_until = s_vpad_reads + reads; }

static void set_cursor(uint32_t addr, float x, float y)
{
    s_cursor_addr = addr;
    s_cursor[0] = x;
    s_cursor[1] = y;
    s_have_cursor = 1;
}

static void wf(uint32_t a, float f) { uint32_t u; memcpy(&u, &f, 4); sm4sh_w32(a, u); }

// One step of the character select script per call; `f` counts CSS scene updates.
static long s_css_joined = -1; // frame P1's hand appeared

// A CPU port: from None (first match) click the port's button to CPU and take its token from the
// Random tile; in a rematch the port is already CPU and its token sits on the last fighter.
// Where each port's token was dropped (rematch: picked up there again). Tokens are dropped off
// the tile centre, P1 left and CPUs right, so two tokens on one fighter can be told apart.
static float s_token_pos[4][2];
#define TOKEN_DX 30.0f

// Move port p's token onto its fighter: the hand picks it up at (px, py) and drops it on the
// tile. Returns the frame after the last step.
static long css_move_token(uint32_t hand, long f, long t, int p, float px, float py)
{
    float x, y;
    if (f == t) set_cursor(hand, px, py);
    if (f == t + 10) press(VPAD_A, 5);                       // pick up the token
    if (f == t + 30) {
        css_tile(g_setup.kind[p], &x, &y);
        s_token_pos[p][0] = x + (p ? TOKEN_DX : -TOKEN_DX), s_token_pos[p][1] = y;
        set_cursor(hand, s_token_pos[p][0], s_token_pos[p][1]);
    }
    if (f == t + 40) press(VPAD_A, 5);                       // drop it on the fighter
    return t + 70;
}

// A CPU port: from None (first match) click the port's button to CPU and take its token from the
// Random tile; in a rematch the port is already CPU and its token sits where it was dropped.
static long css_cpu(uint32_t hand, long f, long t, int p)
{
    float x, y;
    int again = s_prev_kind[p] >= 0;
    if (again && s_prev_kind[p] == g_setup.kind[p]) return t;   // already there
    if (!again) {
        if (f == t) set_cursor(hand, CSS_P2_NONE_X + 450.0f * (p - 1), CSS_NONE_Y);
        if (f == t + 10) press(VPAD_A, 5);                   // None -> CPU
        css_tile(-1, &x, &y);
        return css_move_token(hand, f, t + 40, p, x, y);
    }
    return css_move_token(hand, f, t, p, s_token_pos[p][0], s_token_pos[p][1]);
}

// Research (probe args cssstay=N, csstrigger=PATH): stay on the character select without pressing anything, create
// PATH (e.g. Cemu's CEMU_DRAWLOG_TRIGGER) at its 30th update and quit at its N-th.
static long s_css_stay;
static char s_css_trigger[512];

void sm4sh_menu_css_stay(long frames, const char *trigger)
{
    s_css_stay = frames;
    if (trigger) snprintf(s_css_trigger, sizeof s_css_trigger, "%s", trigger);
}

static void css_frame(uint32_t scene, long f)
{
    if (s_css_stay > 0) {
        if (f == 30 && s_css_trigger[0]) {
            FILE *t = fopen(s_css_trigger, "w");
            if (t) fclose(t);
            fprintf(stderr, "[probe] menu: character select update %ld, created %s\n", f, s_css_trigger);
        }
        if (f >= s_css_stay) H->quit(0);
        return;
    }
    uint32_t hands = sm4sh_r32(scene + CSS_HANDS);
    if (!(hands >= 0x10000000u && hands < 0x50000000u)) {
        // No hand yet: the GamePad player hasn't joined. Press A until it has.
        if (f >= 60 && f % 60 == 0) press(VPAD_A, 5);
        return;
    }
    if (s_css_joined < 0) s_css_joined = f;
    f -= s_css_joined;
    uint32_t hand = hands + CSS_HAND_P1;
    float x, y;
    long t;
    if (s_prev_kind[0] < 0) {
        // First match: the joined hand holds P1's token: drop it on the fighter, then the CPUs.
        if (f == 40) {
            css_tile(g_setup.kind[0], &x, &y);
            s_token_pos[0][0] = x - TOKEN_DX, s_token_pos[0][1] = y;
            set_cursor(hand, s_token_pos[0][0], s_token_pos[0][1]);
        }
        if (f == 50) press(VPAD_A, 5);                       // P1 token onto the fighter
        t = 90;
        for (int p = 1; p < 4; p++)
            if (g_setup.kind[p] >= 0) t = css_cpu(hand, f, t, p);
    } else {
        // Rematch: every token sits where it was dropped; move the ones whose fighter changes
        // (CPUs first: P1's new fighter may be under one of theirs).
        t = 40;
        for (int p = 1; p < 4; p++)
            if (g_setup.kind[p] >= 0) t = css_cpu(hand, f, t, p);
        if (g_setup.kind[0] != s_prev_kind[0]) t = css_move_token(hand, f, t, 0, s_token_pos[0][0], s_token_pos[0][1]);
    }
    if (f == t) s_have_cursor = 0;
    if (f == t + 20) {
        press(VPAD_PLUS, 5);                                 // to stage select
        for (int p = 0; p < 4; p++) s_prev_kind[p] = g_setup.kind[p];
    }
}

static void sss_frame(uint32_t scene, long f)
{
    uint32_t cur = sm4sh_r32(scene + SSS_CURSOR);
    if (!(cur >= 0x10000000u && cur < 0x50000000u)) return;
    int v304 = g_layout->nkinds == 65;
    if (f == 60)
        set_cursor(cur + SSS_CURSOR_POS, v304 ? k_stages[g_setup.stage].x304 : k_stages[g_setup.stage].x,
                   v304 ? k_stages[g_setup.stage].y304 : k_stages[g_setup.stage].y);
    if (f == 60 && g_setup.items_off) { // every item switched off, as the rules menu would
        // Sanity check that this is GameInfo: its time limit reads 2:00 (the default rules).
        if (sm4sh_r32(SM4SH_GAMEINFO + GI_TIME_FRAMES) == 0x1C20u)
            memset(sm4sh_ptr(SM4SH_GAMEINFO + GI_ITEM_SWITCH), 0, GI_ITEM_SWITCH_SIZE);
        else
            fprintf(stderr, "[probe] menu: GameInfo time limit is %08x, not 2:00; items left on\n",
                    sm4sh_r32(SM4SH_GAMEINFO + GI_TIME_FRAMES));
    }
    if (f == 80) press(VPAD_A, 5);
    if (f == 100) s_have_cursor = 0;
}

int sm4sh_menu_hook(uint32_t addr, cemu_probe_cpu *cpu)
{
    if (addr != SM4SH_SCENE_UPDATE || s_phase == PH_OFF || s_phase == PH_BATTLE) return 0;
    uint32_t vt0 = sm4sh_r32(H->get_gpr(cpu, 3) + SCENE_VTABLE);
    if (s_phase == PH_QUIT && vt0 != SM4SH_VT_BATTLE) {
        fprintf(stderr, "[probe] menu: match ended (scene vtable %08x)\n", vt0);
        s_phase = PH_RESULTS, s_frames = 0;
    }
    if (s_phase == PH_RESULTS && vt0 == SM4SH_VT_CSS) {
        fprintf(stderr, "[probe] menu: back on the character select\n");
        s_phase = PH_CSS, s_frames = 0, s_have_cursor = 0, s_css_joined = -1;
    }
    if (s_phase == PH_QUIT || s_phase == PH_RESULTS) return 0;
    uint32_t scene = H->get_gpr(cpu, 3);
    uint32_t vt = sm4sh_r32(scene + SCENE_VTABLE);
    static uint32_t s_last_vt;
    if (vt != s_last_vt) { fprintf(stderr, "[probe] menu: scene vtable %08x\n", vt); s_last_vt = vt; }
    int want = s_phase;
    if (vt == SM4SH_VT_CSS) want = PH_CSS;
    else if (vt == SM4SH_VT_SSS) want = PH_SSS;
    else if (vt == SM4SH_VT_BATTLE) want = PH_BATTLE;
    if (want != s_phase) {
        if (want < s_phase && want != PH_BATTLE) return 0; // e.g. the CSS layer still updating under the SSS
        fprintf(stderr, "[probe] menu: phase %d -> %d\n", s_phase, want);
        s_phase = want;
        s_frames = 0;
        s_have_cursor = 0;
        if (s_phase == PH_BATTLE) { s_hold = 0; return 0; }
    }
    if (s_phase == PH_CSS && vt == SM4SH_VT_CSS) css_frame(scene, s_frames++);
    if (s_phase == PH_SSS && vt == SM4SH_VT_SSS) sss_frame(scene, s_frames++);
    if (s_have_cursor) { wf(s_cursor_addr, s_cursor[0]); wf(s_cursor_addr + 4, s_cursor[1]); }
    return 0;
}

static void put_be32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }

void sm4sh_menu_vpad(int channel, uint8_t *st)
{
    if (s_phase == PH_OFF || channel != 0) return;
    s_vpad_reads++;
    if (s_phase == PH_BOOT && s_vpad_reads % 150 == 0) press(VPAD_A, 5); // through prompts, title, menus
    if (s_phase == PH_RESULTS && s_vpad_reads % 60 == 0) press(VPAD_A, 5); // past "No Contest"
    uint32_t hold = s_vpad_reads < s_hold_until ? s_hold : 0;
    if (s_phase == PH_BATTLE) hold = 0;
    if (s_phase == PH_QUIT) {
        // START to pause; then hold L + R + A and press START: quit ("No Contest").
        long q = s_vpad_reads - s_quit_start;
        hold = q < 5 ? VPAD_PLUS : q < 40 ? 0 : q < 60 ? VPAD_L | VPAD_R | VPAD_A
             : q < 120 ? VPAD_L | VPAD_R | VPAD_A | VPAD_PLUS : 0;
        if (q > 300) s_quit_start = s_vpad_reads;           // try again
    }
    put_be32(st + 0x00, hold);
    put_be32(st + 0x04, hold & ~s_prev_hold);
    put_be32(st + 0x08, s_prev_hold & ~hold);
    memset(st + 0x0C, 0, 16); // both sticks neutral
    s_prev_hold = hold;
}

void sm4sh_menu_end_match(void)
{
    if (s_phase != PH_BATTLE) return;
    fprintf(stderr, "[probe] menu: ending the match\n");
    s_phase = PH_QUIT, s_frames = 0, s_hold = 0;
    s_quit_start = s_vpad_reads;
}

int sm4sh_menu_in_battle(void) { return s_phase == PH_OFF || s_phase == PH_BATTLE; }
