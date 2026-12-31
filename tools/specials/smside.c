// smside — what one Ultimate fighter's side special does with the stick toward or away from its facing, on the ground and
// in the air, in our own sim (headless): the status it enters, whether the fighter turns, and which way it travels. The
// playtest of 2026-12-30 (Terry, note 2: "a test for all side specials, grounded and in the air, whether using one from the
// reverse side flips the fighter, since it may differ per move") asked for it; tools/side_sweep.py runs the roster and
// compares every case with the game's (research/ultimate/side_specials.toml, recorded in Eden by the same schedule).
//
//   smside [GAMEDATA_USAGE] --p FIGHTER [--verbose]
//
// A match of FIGHTER (port 0) against an idle Fox (port 1) on Final Destination. Eight cases, each 160 ticks, run one
// after another as tools/side_sweep.py's probe script does (its CASES and timing are this file's kCases):
//   the place: FIGHTER at x 0 facing +1 or -1, Fox at x 75 facing -1 (the playtest's place, sim_place_fighter);
//   ground: 20 ticks later the special button with the stick full toward (f) or away from (b) the placed facing, 2 ticks;
//   air: 20 ticks later the jump button 6 ticks (a full hop), then 14 ticks later the same special input.
// Each case prints one line (side_sweep.py parses it the same way as the game's trace):
//   case <name> f0 <facing before the input> sit <g|a> st <status> <name> f5 <facing 5 ticks into it> f30 <30 ticks in> dx <f|b|0>
// st is the first status the fighter enters within 8 ticks of the input (-1: none); dx is the way it went over the 40 ticks
// from the status's start, against f0 (0: less than 3 units). Exit 0, or 77 without the game's data. Tooling only: it reads
// the World between steps and changes nothing the sim computes.
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifndef SIGALRM
#define alarm(s) ((void)(s), 0u)
#endif

#include "assetcache.h"
#include "fuzz_adapt.h"
#include "gamedata.h"
#include "manifest.h"
#include "sm_player.h"
#include "sm_split.h"
#include "ult_fighters.h"
#include "ult_game.h"

#define NPORTS 2
#define CASE_TICKS 160
#define LEAD 20          // ticks from the place to the input (ground) or to the jump (air)
#define JUMP_HOLD 6      // the jump button's ticks (a full hop)
#define AIR_GAP 14       // ticks from the jump's press to the special input
#define DUMMY_X 75.0F

static const FuzzAdapter *AD;
static MatchAssets *A;
static Sim S;
static s32 s_kind[NPORTS];
static char s_fighter[48];
static f32 s_floor_y;

// The cases: the placed facing, ground or air, the stick toward (+1) or away from (-1) that facing
static const struct { const char *name; s32 facing; bool air; s32 toward; } kCases[] = {
    { "ground_f_r", 1, false, 1 },  { "ground_b_r", 1, false, -1 },  { "air_f_r", 1, true, 1 },  { "air_b_r", 1, true, -1 },
    { "ground_f_l", -1, false, 1 }, { "ground_b_l", -1, false, -1 }, { "air_f_l", -1, true, 1 }, { "air_b_l", -1, true, -1 },
};

static void stage_info(const World *w)
{
    Stage st = world_stage_view_for(w, SM_GAME_ULTIMATE);
    f32 best = -1.0F;
    for (s32 l = 0; l < st.nlines; l++) {
        if (st.lines[l].kind != SM_LINE_FLOOR || !stage_line_on(&st, l)) continue;
        Vec2 a = stage_line_end(&st, l, false), b = stage_line_end(&st, l, true);
        if (b.x - a.x > best) best = b.x - a.x, s_floor_y = a.y > b.y ? a.y : b.y;
    }
}

// The pad of port 0 at tick k of a case (k = 0 the place)
static SmPad case_pad(s32 c, s32 k)
{
    SmPad p = { 0 };
    const s8 dx = (s8)(127 * kCases[c].facing * kCases[c].toward);
    const s32 at = kCases[c].air ? LEAD + AIR_GAP : LEAD;
    if (kCases[c].air && k >= LEAD && k < LEAD + JUMP_HOLD) p.buttons |= SM_PAD_X;
    if (k >= at && k < at + 2) p.buttons |= SM_PAD_B, p.sx = dx;
    return p;
}

static void run_case(s32 c)
{
    World *w = &S.world;
    if (!sim_place_fighter(&S, 0, 0.0F, s_floor_y, kCases[c].facing) || !sim_place_fighter(&S, 1, DUMMY_X, s_floor_y, -1)) {
        printf("case %s FAILED (place)\n", kCases[c].name);
        return;
    }
    const s32 at = kCases[c].air ? LEAD + AIR_GAP : LEAD;
    s32 f0 = 0, st0 = -1, st = -1, st_tick = -1, f5 = 0, f30 = 0;
    char sit = '?', stname[64] = "none";
    f32 x0 = 0.0F, x40 = 0.0F;
    bool have40 = false;
    SmPad pads[NPORTS];
    for (s32 k = 0; k < CASE_TICKS; k++) {
        memset(pads, 0, sizeof pads);
        pads[0] = case_pad(c, k);
        sim_step_pads(&S, pads, NPORTS);
        const Entity *e = player_active_c(w, 0);
        if (!e) break;
        const s32 cur = ult_cext(e)->status;
        if (getenv("SMSIDE_TRACE")) fprintf(stderr, "%s %d st %d sit %d x %.1f y %.1f\n", kCases[c].name, k, cur, (int)e->situation, e->posture.pos.x, e->posture.pos.y);
        if (k == at - 1) {   // (the record before the input)
            f0 = e->posture.facing, st0 = cur, sit = e->situation == SM_GROUND ? 'g' : 'a';
            x0 = e->posture.pos.x;
        }
        if (k >= at && k < at + 8 && st < 0 && cur != st0) {
            st = cur, st_tick = k, x0 = e->posture.pos.x;
            const char *n = AD->status_name ? AD->status_name(w, e) : NULL;
            snprintf(stname, sizeof stname, "%s", n && n[0] ? n : "?");
        }
        if (st_tick >= 0 && k == st_tick + 5) f5 = e->posture.facing;
        if (st_tick >= 0 && k == st_tick + 30) f30 = e->posture.facing;
        if (st_tick >= 0 && k == st_tick + 40) x40 = e->posture.pos.x, have40 = true;
    }
    const f32 d = have40 ? (x40 - x0) * (f32)f0 : 0.0F;
    printf("case %s f0 %+d sit %c st %d %s f5 %+d f30 %+d dx %s\n", kCases[c].name, f0, sit, st, stname, f5, f30, d > 3.0F ? "f" : d < -3.0F ? "b" : "0");
}

static bool build_assets(s32 stage)
{
    MatchKey k;
    memset(&k, 0, sizeof k);
    k.stage_game = SM_GAME_ULTIMATE;
    k.stage = stage;
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
    for (s32 p = 0; p < NPORTS; p++) {
        s32 kinds[SM_PLAYER_BODIES], nk = 0;
        kinds[nk++] = s_kind[p];
        SmBodySpec b[SM_PLAYER_BODIES];
        u32 nb = kUltGame.bodies ? kUltGame.bodies(s_kind[p], b, SM_PLAYER_BODIES - 1) : 0;
        for (u32 j = 0; j < nb; j++) kinds[nk++] = b[j].kind;
        for (s32 q = 0; q < nk; q++) {
            bool have = false;
            for (s32 j = 0; j < k.nchars; j++) have |= k.games[j] == SM_GAME_ULTIMATE && k.kinds[j] == kinds[q];
            if (have || k.nchars >= MATCH_KEY_CHARS) continue;
            k.games[k.nchars] = SM_GAME_ULTIMATE;
            k.kinds[k.nchars++] = kinds[q];
        }
    }
    char err[256];
    u64 hash = 0;
    double ms = 0;
    A = asset_cache_build_detached(&k, &hash, &ms, err, sizeof err);
    if (!A) fprintf(stderr, "smside: assets: %s\n", err);
    return A != NULL;
}

static bool start(void)
{
    sim_init(&S, A, 1, SM_MAX_ENTITIES);
    SimSlot slots[NPORTS];
    for (s32 p = 0; p < NPORTS; p++) {
        s32 chr = asset_char_for(A, SM_GAME_ULTIMATE, s_kind[p]);
        if (chr < 0) return false;
        slots[p] = (SimSlot){ (CharId)chr, p };
    }
    if (!sim_start_match(&S, slots, NPORTS)) return false;
    sim_rules_enable(&S, 99);
    SmPad pads[NPORTS];
    memset(pads, 0, sizeof pads);
    for (s32 t = 0; t < 600; t++) {
        sim_step_pads(&S, pads, NPORTS);
        const Entity *a = player_active_c(&S.world, 0), *b = player_active_c(&S.world, 1);
        if (t > 30 && a && b && split_class(&S.world, a) == SM_SC_WAIT && split_class(&S.world, b) == SM_SC_WAIT) break;
    }
    stage_info(&S.world);
    return true;
}

static void on_alarm(int sig)
{
    (void)sig;
    char b[128];
    int n = snprintf(b, sizeof b, "smside: HANG (%s)\n", s_fighter);
    write(2, b, (size_t)n);
    _exit(3);
}

static s32 ult_kind(const char *f)
{
    for (s32 k = 0; k < ULT_NKINDS; k++)
        if (!strcmp(kUltKindNames[k], f)) return k;
    return -1;
}

int main(int argc, char **argv)
{
    GameDataPaths gp;
    memset(&gp, 0, sizeof gp);
    for (int i = 1; i < argc; i++) {
        if (gamedata_arg(&gp, argc, argv, &i)) continue;
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--p") && v) snprintf(s_fighter, sizeof s_fighter, "%s", argv[++i]);
        else {
            fprintf(stderr, "usage: smside " GAMEDATA_USAGE " --p FIGHTER\n");
            return 2;
        }
    }
    if (!s_fighter[0]) return 2;
    AD = fuzz_adapter(SM_GAME_ULTIMATE);
    if (!AD) return 2;
    s_kind[0] = ult_kind(s_fighter);
    s_kind[1] = ult_kind("fox");
    if (s_kind[0] < 0 || s_kind[1] < 0) {
        fprintf(stderr, "smside: no Ultimate fighter %s\n", s_fighter);
        return 2;
    }
    s32 stage = -1;
    for (s32 i = 0; i < MATCH_ULT_STAGES; i++)
        if (!strcmp(match_ult_stage(i), AD->default_stage)) stage = i;
    const u32 want = 1u << MGAME_ULTIMATE;
    if ((gamedata_open(&gp, want) & want) != want) {
        fprintf(stderr, "smside: SKIP (no game data for ultimate)\n");
        return 77;
    }
    if (stage < 0 || !build_assets(stage)) return 1;
    if (!start()) {
        fprintf(stderr, "smside: the match didn't start\n");
        return 1;
    }
#ifdef SIGALRM
    signal(SIGALRM, on_alarm);
#else
    (void)on_alarm;
#endif
    alarm(300);
    for (s32 c = 0; c < (s32)(sizeof kCases / sizeof kCases[0]); c++) run_case(c);
    alarm(0);
    return 0;
}
