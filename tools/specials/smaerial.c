// smaerial — which aerial a jump and an attack input give, for one fighter, in our own sim (headless). The playtest
// of 2026-12-30 (note 8: "the C-stick, or the attack button with the stick, opposite to the facing must be the back
// air, not the forward or neutral air") asked for it across the roster; tools/aerial_sweep.py runs every fighter.
//
//   smaerial [GAMEDATA_USAGE] --game GAME --p FIGHTER [--dir b|f|n|hi|lw|all] [--delay T] [--djgap T] [--verbose]
//
// A match of FIGHTER (port 0) against a dummy (port 1: Mario, standing still far away) on the game's flat stage (smfuzz's).
// The match's start is played out once and snapshotted; every run loads it, places the fighter on the floor facing
// right or left, and plays a tick-locked script on port 0: a jump (X held 1 tick: the short hop; 12 ticks: the full
// hop), then, T ticks (default 4) after the fighter left the floor, the attack input toward the asked direction relative to
// the facing:
//   cstick   the C-stick (the game's smash stick) toward it, 3 ticks, the main stick at rest
//   stick    the main stick toward it from 2 ticks before the attack button (A, 2 ticks)
//   both     the main stick and A on the same tick
//   held     the main stick held toward it from the jump's first tick (the drift), then A
//   tilt     the main stick at half tilt from 3 ticks before A
//   djump    a double jump (X, stick at rest) --djgap ticks (6) before A, then the stick from 2 ticks before A
// Each run prints one line: the aerial the fighter entered (n / f / b / hi / lw, from the motion it plays), "none" when no
// air attack started within 20 ticks, and whether the facing changed; a run that landed before the attack is left out (the hop
// too short for the input's tick). Exit 0 when every run gave the asked aerial, 1 when
// one did not, 77 without the game's data. Tooling only: it reads the World between steps and changes nothing the sim
// computes.
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifndef SIGALRM
#define alarm(s) ((void)(s), 0u)
#endif

#include "assetcache.h"
#include "brawl_fighters.h"
#include "brawl_game.h"
#include "fuzz_adapt.h"
#include "gamedata.h"
#include "manifest.h"
#include "melee_game.h"
#undef ATTR
#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm_player.h"
#include "sm_split.h"
#include "ssb64_game.h"
#include "ssb64_stage.h"
#include "ult_fighters.h"
#include "ult_game.h"
#include "ult_hash.h"

#define NPORTS 2
#define WAIT_TICKS 20    // ticks after the input an air attack may start in

static const FuzzAdapter *AD;
static MatchAssets *A;
static Sim S;
static u8 *s_base;
static s32 s_game, s_kind[NPORTS];
static char s_fighter[48];
static f32 s_cx, s_floor_y, s_unit;
static s32 s_delay = 4, s_djgap = 6;   // ticks after the fighter leaves the floor before the input (--delay; 4: a short hop's rise is still on)

static void stage_info(const World *w)
{
    Stage st = world_stage_view_for(w, (GameId)s_game);
    f32 best = -1.0F;
    Vec2 l0 = { 0 }, l1 = { 0 };
    for (s32 l = 0; l < st.nlines; l++) {
        if (st.lines[l].kind != SM_LINE_FLOOR || !stage_line_on(&st, l)) continue;
        Vec2 a = stage_line_end(&st, l, false), b = stage_line_end(&st, l, true);
        if (b.x - a.x > best) best = b.x - a.x, l0 = a, l1 = b;
    }
    s_cx = (l0.x + l1.x) * 0.5F;
    s_floor_y = l0.y > l1.y ? l0.y : l1.y;
    f32 sc = sm_game_scale(world_assets(w), (GameId)s_game, w->rules.xg_size);
    s_unit = sc > 0.0F ? 1.0F / sc : 1.0F;
}

// --- the aerial a fighter plays -------------------------------------------------------------------------------------

enum { AK_NONE = -1, AK_N, AK_F, AK_B, AK_HI, AK_LW, AK_OTHER };
static const char *const kAkName[] = { "n", "f", "b", "hi", "lw", "other" };

static s32 name_kind(const char *s)
{
    // the state / motion names the games use for their aerials: AttackAirN / attack_air_n, AttackAirLw, ...
    static const struct { const char *suffix; s32 k; } kSuf[] = { { "airn", AK_N }, { "airf", AK_F }, { "airb", AK_B }, { "airhi", AK_HI }, { "airlw", AK_LW } };
    char low[64];
    size_t n = 0;
    for (const char *p = s; *p && n + 1 < sizeof low; p++)
        if (*p != '_') low[n++] = (char)(*p >= 'A' && *p <= 'Z' ? *p - 'A' + 'a' : *p);
    low[n] = 0;
    for (size_t i = 0; i < sizeof kSuf / sizeof kSuf[0]; i++) {
        const char *q = strstr(low, kSuf[i].suffix);
        if (q && (q[strlen(kSuf[i].suffix)] == 0 || q[strlen(kSuf[i].suffix)] < 'a' || q[strlen(kSuf[i].suffix)] > 'z')) return kSuf[i].k;
    }
    return AK_OTHER;
}

// The aerial `e` is in now, AK_NONE when it isn't in an air attack.
// (by the motion first: a fighter's own air-attack status, Min Min's arms, Sora's and Bayonetta's strings, plays the same motions)
static s32 aerial_kind(const World *w, const Entity *e)
{
    const bool air_attack = split_class(w, e) == SM_SC_ATTACK_AIR;
    if (s_game == SM_GAME_ULTIMATE) {
        const UltExt *x = ult_cext(e);
        const UltChar *c = ult_char(w, e);
        if (x->motion >= 0 && x->motion < (s32)c->nmotions) {
            static const char *const kM[] = { "attack_air_n", "attack_air_f", "attack_air_b", "attack_air_hi", "attack_air_lw" };
            for (s32 i = 0; i < 5; i++)
                if (c->motions[x->motion].kind == ult_hash40(kM[i])) return i;
        }
        return air_attack ? AK_OTHER : AK_NONE;
    }
    if (s_game == SM_GAME_SM4SH) {
        const s32 m = sm4sh_cext(e)->motion;
        static const s32 kM[] = { S4M_ATTACK_AIR_N, S4M_ATTACK_AIR_F, S4M_ATTACK_AIR_B, S4M_ATTACK_AIR_HI, S4M_ATTACK_AIR_LW };
        for (s32 i = 0; i < 5; i++)
            if (m == kM[i]) return i;
        return air_attack ? AK_OTHER : AK_NONE;
    }
    if (!air_attack) return AK_NONE;
    if (s_game == SM_GAME_BRAWL) {   // (the common subactions AttackAirN, F, B, Hi, Lw: 0x62 .. 0x66)
        FuzzPose fp;
        memset(&fp, 0, sizeof fp);
        if (AD && AD->pose) AD->pose(w, e, &fp);
        return fp.motion >= 0x62 && fp.motion <= 0x66 ? fp.motion - 0x62 : AK_OTHER;
    }
    // SSB64 and Melee name their aerials' states (AttackAirB)
    const char *n = AD && AD->status_name ? AD->status_name(w, e) : NULL;
    return n ? name_kind(n) : AK_OTHER;
}

// What the fighter does instead, for a failing run's line: its status and motion as the game names them.
static void describe(const World *w, const Entity *e, char *out, size_t n)
{
    FuzzPose fp;
    memset(&fp, 0, sizeof fp);
    if (AD && AD->pose) AD->pose(w, e, &fp);
    const char *st = AD && AD->status_name ? AD->status_name(w, e) : NULL;
    if (s_game == SM_GAME_ULTIMATE && ult_cext(e)->motion >= 0 && ult_cext(e)->motion < (s32)ult_char(w, e)->nmotions)
        snprintf(out, n, "%s, motion 0x%llx", st ? st : "?", (unsigned long long)ult_char(w, e)->motions[ult_cext(e)->motion].kind);
    else
        snprintf(out, n, "%s, motion %d", st ? st : "?", fp.motion);
}

// --- one run --------------------------------------------------------------------------------------------------------

enum { IN_CSTICK, IN_STICK, IN_BOTH, IN_HELD, IN_TILT, IN_DJUMP, IN_COUNT };
static const char *const kInName[] = { "cstick", "stick", "both", "held", "tilt", "djump" };

typedef struct Run { s32 got, facing_before, facing_after, input_tick, attack_tick; bool airborne, landed; char instead[96]; } Run;

// The pad for tick k of the input (k = 0 the attack's first tick), toward (dx, dy) in the world (dx already turned by the facing).
static SmPad input_pad(s32 how, s32 k, s8 dx, s8 dy)
{
    SmPad p = { 0 };
    switch (how) {
    case IN_CSTICK:
        if (k >= 0 && k < 3) p.cx = dx, p.cy = dy;
        break;
    case IN_STICK:
        if (k >= -2 && k < 4) p.sx = dx, p.sy = dy;
        if (k >= 0 && k < 2) p.buttons |= SM_PAD_A;
        break;
    case IN_HELD:   // the stick held toward it all the way from the jump (the drift), then A
        if (k < 4) p.sx = dx, p.sy = dy;
        if (k >= 0 && k < 2) p.buttons |= SM_PAD_A;
        break;
    case IN_TILT:   // half tilt (a tilt, not a flick): the stick at 64 from 3 ticks before, then A
        if (k >= -3 && k < 4) p.sx = (s8)(dx / 2), p.sy = (s8)(dy / 2);
        if (k >= 0 && k < 2) p.buttons |= SM_PAD_A;
        break;
    case IN_DJUMP:   // a double jump (X, the stick at rest) 6 ticks before, then the stick and A
        if (k >= -s_djgap && k < -s_djgap + 2) p.buttons |= SM_PAD_X;
        if (k >= -2 && k < 4) p.sx = dx, p.sy = dy;
        if (k >= 0 && k < 2) p.buttons |= SM_PAD_A;
        break;
    default:
        if (k >= 0 && k < 4) p.sx = dx, p.sy = dy;
        if (k >= 0 && k < 2) p.buttons |= SM_PAD_A;
        break;
    }
    return p;
}

static bool do_run(s32 facing, bool full, s32 how, s32 want, Run *r)
{
    memset(r, 0, sizeof *r);
    r->got = AK_NONE;
    sim_load(&S, s_base);
    World *w = &S.world;
    if (!sim_place_fighter(&S, 0, s_cx - 30.0F * s_unit * (f32)facing, s_floor_y, facing) ||
        !sim_place_fighter(&S, 1, s_cx + 60.0F * s_unit * (f32)facing, s_floor_y, -facing))
        return false;
    SmPad pads[NPORTS];
    memset(pads, 0, sizeof pads);
    for (s32 i = 0; i < 4; i++) sim_step_pads(&S, pads, NPORTS);
    const Entity *a = player_active_c(w, 0);
    if (!a) return false;
    r->facing_before = a->posture.facing;
    // the direction asked for, relative to the facing (f / b turned by it)
    s8 dx = 0, dy = 0;
    if (want == AK_F) dx = (s8)(127 * a->posture.facing);
    if (want == AK_B) dx = (s8)(-127 * a->posture.facing);
    if (want == AK_HI) dy = 127;
    if (want == AK_LW) dy = -127;
    const s32 hold = full ? 10 : 1;
    s32 left_floor = -1, start = -1;
    for (s32 k = 0; k < 120; k++) {
        memset(pads, 0, sizeof pads);
        if (k < hold) pads[0].buttons |= SM_PAD_X;
        if (start >= 0 || how == IN_HELD) {
            SmPad q = input_pad(how, start >= 0 ? k - start : -100, dx, dy);
            pads[0].sx = q.sx, pads[0].sy = q.sy, pads[0].cx = q.cx, pads[0].cy = q.cy;
            pads[0].buttons |= q.buttons;
        }
        sim_step_pads(&S, pads, NPORTS);
        a = player_active_c(w, 0);
        if (!a) return false;
        if (left_floor < 0 && a->situation == SM_AIR) {
            left_floor = k;
            start = k + s_delay + (how == IN_DJUMP ? 6 + s_djgap : 0);
            r->input_tick = start;
            r->airborne = true;
        }
        if (start >= 0 && k >= start - 2) {
            s32 g = aerial_kind(w, a);
            if (g != AK_NONE) {
                if (g == AK_OTHER) describe(w, a, r->instead, sizeof r->instead);
                r->got = g;
                r->attack_tick = k;
                r->facing_after = a->posture.facing;
                return true;
            }
            if (a->situation == SM_GROUND && left_floor >= 0) {   // (back on the floor before the attack: the hop was too short for the input, not a wrong aerial)
                r->landed = true;
                break;
            }
            if (k > start + WAIT_TICKS) break;
        }
    }
    a = player_active_c(w, 0);
    r->facing_after = a ? a->posture.facing : 0;
    if (a) describe(w, a, r->instead, sizeof r->instead);
    return true;
}

// --- setup (smspecials') --------------------------------------------------------------------------------------------

static s32 kind_of(s32 game, const char *f)
{
    switch (game) {
    case SM_GAME_MELEE: return melee_kind_from_name(f);
    case SM_GAME_BRAWL:
        if (!strcmp(f, "poketrainer")) f = "pokezenigame";
        for (s32 k = 0; k < BRAWL_NFIGHTERS; k++)
            if (!strcmp(kBrawlFighters[k].name, f)) return kBrawlFighters[k].kind;
        return -1;
    case SM_GAME_SSB64:
        for (s32 k = 0; k < SM_ARRAY_COUNT(kSSB64Chars); k++)
            if (!strcmp(kSSB64Chars[k].name, f)) return k;
        return -1;
    case SM_GAME_SM4SH:
        for (s32 k = 0; k < SM4SH_NKINDS_V117; k++)
            if (!strcmp(kSm4shKindNamesV117[k], f)) return k;
        return -1;
    case SM_GAME_ULTIMATE:
        for (s32 k = 0; k < ULT_NKINDS; k++)
            if (!strcmp(kUltKindNames[k], f)) return k;
        return -1;
    default: return -1;
    }
}

static s32 stage_of(s32 game, const char *name)
{
    static const char *const kSSB64GrNames[] = { "castle", "sector", "jungle", "zebes", "hyrule", "yoster", "pupupu", "yamabuki", "inishie" };
    switch (game) {
    case SM_GAME_SSB64:
        for (s32 i = 0; i < SM_ARRAY_COUNT(kSSB64GrNames); i++)
            if (!strcmp(kSSB64GrNames[i], name)) return SSB64_GR_CASTLE + i;
        return -1;
    case SM_GAME_MELEE:
        for (s32 i = 0; i < MATCH_MELEE_STAGES; i++)
            if (!strcmp(match_melee_stage(i), name)) return i;
        return -1;
    case SM_GAME_BRAWL:
        for (s32 i = 0; i < MATCH_BRAWL_STAGES; i++)
            if (!strcmp(match_brawl_stage(i), name)) return i;
        return -1;
    case SM_GAME_SM4SH:
        for (s32 i = 0; i < MATCH_SM4SH_STAGES; i++)
            if (!strcmp(match_sm4sh_stage(i), name)) return i;
        return -1;
    case SM_GAME_ULTIMATE:
        for (s32 i = 0; i < MATCH_ULT_STAGES; i++)
            if (!strcmp(match_ult_stage(i), name)) return i;
        return -1;
    default: return -1;
    }
}

static u32 mgame_of(s32 game)
{
    switch (game) {
    case SM_GAME_SSB64: return MGAME_SSB64;
    case SM_GAME_MELEE: return MGAME_MELEE;
    case SM_GAME_BRAWL: return MGAME_BRAWL;
    case SM_GAME_SM4SH: return MGAME_SM4SH;
    default: return MGAME_ULTIMATE;
    }
}

static const GameModule *module_of(s32 game)
{
    switch (game) {
    case SM_GAME_SSB64: return &kSSB64Game;
    case SM_GAME_MELEE: return &kMeleeGame;
    case SM_GAME_BRAWL: return &kBrawlGame;
    case SM_GAME_SM4SH: return &kSm4shGame;
    case SM_GAME_ULTIMATE: return &kUltGame;
    default: return NULL;
    }
}

static bool build_assets(s32 stage)
{
    MatchKey k;
    memset(&k, 0, sizeof k);
    k.stage_game = s_game;
    k.stage = stage;
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
    for (s32 p = 0; p < NPORTS; p++) {
        s32 kinds[SM_PLAYER_BODIES], nk = 0;
        kinds[nk++] = s_kind[p];
        const GameModule *gm = module_of(s_game);
        SmBodySpec b[SM_PLAYER_BODIES];
        u32 nb = gm && gm->bodies ? gm->bodies(s_kind[p], b, SM_PLAYER_BODIES - 1) : 0;
        for (u32 j = 0; j < nb; j++) kinds[nk++] = b[j].kind;
        for (s32 q = 0; q < nk; q++) {
            bool have = false;
            for (s32 j = 0; j < k.nchars; j++) have |= k.games[j] == s_game && k.kinds[j] == kinds[q];
            if (have || k.nchars >= MATCH_KEY_CHARS) continue;
            k.games[k.nchars] = s_game;
            k.kinds[k.nchars++] = kinds[q];
        }
    }
    char err[256];
    u64 hash = 0;
    double ms = 0;
    A = asset_cache_build_detached(&k, &hash, &ms, err, sizeof err);
    if (!A) fprintf(stderr, "smaerial: assets: %s\n", err);
    return A != NULL;
}

static bool start(void)
{
    sim_init(&S, A, 1, SM_MAX_ENTITIES);
    SimSlot slots[NPORTS];
    for (s32 p = 0; p < NPORTS; p++) {
        s32 chr = asset_char_for(A, s_game, s_kind[p]);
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
    sim_save(&S, s_base);
    return true;
}

static void on_alarm(int sig)
{
    (void)sig;
    char b[128];
    int n = snprintf(b, sizeof b, "smaerial: HANG (%s)\n", s_fighter);
    write(2, b, (size_t)n);
    _exit(3);
}

int main(int argc, char **argv)
{
    GameDataPaths gp;
    memset(&gp, 0, sizeof gp);
    const char *game = NULL, *dirs = "b";
    bool verbose = false;
    for (int i = 1; i < argc; i++) {
        if (gamedata_arg(&gp, argc, argv, &i)) continue;
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--game") && v) game = argv[++i];
        else if (!strcmp(a, "--p") && v) snprintf(s_fighter, sizeof s_fighter, "%s", argv[++i]);
        else if (!strcmp(a, "--dir") && v) dirs = argv[++i];
        else if (!strcmp(a, "--verbose")) verbose = true;
        else if (!strcmp(a, "--delay") && v) s_delay = atoi(argv[++i]);
        else if (!strcmp(a, "--djgap") && v) s_djgap = atoi(argv[++i]);
        else {
            fprintf(stderr, "usage: smaerial " GAMEDATA_USAGE " --game GAME --p FIGHTER [--dir b|f|n|hi|lw|all] [--delay T] [--djgap T] [--verbose]\n");
            return 2;
        }
    }
    if (!game || !s_fighter[0]) return 2;
    for (s32 g = 1; g < SM_GAME_COUNT; g++)
        if (fuzz_adapter((GameId)g) && !strcmp(fuzz_adapter((GameId)g)->name, game)) s_game = g;
    AD = s_game ? fuzz_adapter((GameId)s_game) : NULL;
    if (!AD) return 2;
    s_kind[0] = kind_of(s_game, s_fighter);
    s_kind[1] = kind_of(s_game, "mario");
    if (s_kind[0] < 0 || s_kind[1] < 0) {
        fprintf(stderr, "smaerial: no %s fighter %s\n", game, s_fighter);
        return 2;
    }
    s32 stage = stage_of(s_game, AD->default_stage);
    u32 want = 1u << mgame_of(s_game);
    if ((gamedata_open(&gp, want) & want) != want) {
        fprintf(stderr, "smaerial: SKIP (no game data for %s)\n", game);
        return 77;
    }
    if (stage < 0 || !build_assets(stage)) return 1;
    s_base = malloc(SIM_STATE_MAX);
    if (!start()) {
        fprintf(stderr, "smaerial: the match didn't start\n");
        return 1;
    }
#ifdef SIGALRM
    signal(SIGALRM, on_alarm);
#else
    (void)on_alarm;
#endif
    alarm(300);
    s32 bad = 0, runs = 0;
    for (s32 d = AK_N; d <= AK_LW; d++) {
        if (strcmp(dirs, "all") && strcmp(dirs, kAkName[d])) continue;
        for (s32 how = 0; how < IN_COUNT; how++) {
            if (d == AK_N && how != IN_STICK) continue;   // (the neutral air: the attack button alone)
            for (s32 full = 0; full < 2; full++)
                for (s32 f = 0; f < 2; f++) {
                    Run r;
                    const s32 facing = f ? -1 : 1;
                    if (!do_run(facing, full != 0, how, d, &r)) {
                        printf("%s %s want %s %s %s facing %+d: RUN FAILED\n", game, s_fighter, kAkName[d], kInName[how], full ? "full" : "short", facing);
                        bad++;
                        continue;
                    }
                    if (r.landed && r.got == AK_NONE) {
                        if (verbose) printf("%s %s want %s %s %s facing %+d: landed before the input\n", game, s_fighter, kAkName[d], kInName[how], full ? "full" : "short", facing);
                        continue;
                    }
                    runs++;
                    const bool ok = r.got == d && r.facing_after == r.facing_before;
                    if (!ok) bad++;
                    if (!ok || verbose)
                        printf("%s %s want %s %s %s facing %+d: %s got %s", game, s_fighter, kAkName[d], kInName[how], full ? "full" : "short", facing,
                           ok ? "ok" : "FAIL", r.got == AK_NONE ? "none" : kAkName[r.got]);
                    if (r.got != AK_NONE) printf(" (%d ticks after the input)", r.attack_tick - r.input_tick);
                    if (r.instead[0] && r.got != d) printf(" [%s]", r.instead);
                    printf("%s%s\n", r.facing_after != r.facing_before ? " (facing changed)" : "", r.airborne ? "" : " (never left the floor)");
                }
        }
    }
    alarm(0);
    printf("%s %s: %d runs, %d wrong\n", game, s_fighter, runs, bad);
    return bad ? 1 : 0;
}
