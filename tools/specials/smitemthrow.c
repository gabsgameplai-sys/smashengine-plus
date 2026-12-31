// smitemthrow — which item throw a held item's attack input gives, for one Ultimate fighter, in our own sim (headless). The playtest
// of 2026-12-30 (daisy-fox notes 1, 3: "the C-stick down in the air throws the item forward instead of straight down", "up on the stick
// and A in the air does the up air instead of throwing the item up") asked for it across the roster; tools/item_throw_sweep.py runs every
// fighter.
//
//   smitemthrow [GAMEDATA_USAGE] --p FIGHTER [--delay T] [--verbose]
//
// A match of FIGHTER (port 0) against Link (port 1, standing far away) on the game's flat stage (smfuzz's). Link's Remote Bomb is made
// in Link's hand, let go 15 over FIGHTER's feet, FIGHTER placed just behind it where it lies, and picked up by FIGHTER (A on the floor: ITEM_LIGHT_PICKUP); that state is snapshotted.
// Every run loads it, places the fighter facing right or left and plays a tick-locked script on port 0: on the floor, or a short or full
// hop with the input T ticks (default 4) after the fighter left the floor (in a full hop not before the jump button is let go). The inputs and what the game does with them (Eden,
// tests/ultimate/pt_peach_item_air_r / _l / air2 / air3 / ground, claims ult.item.throw-data, ult.item.air-throw-press):
//   air:    the C-stick each way and the stick flicked each way with A: item_light_throw_air_hi4 / _lw4 / _f4 / _b4; the stick held
//           (9 ticks) each way with A: item_light_throw_air_hi / _lw / _f / _b; A alone: item_light_throw_air_f. Never an aerial.
//   ground: the C-stick each way: item_light_throw_hi4 / _lw4 / _f4 / _b4; the stick flicked up / down with A: _hi4 / _lw4; the stick
//           tilted (0.5, 3 ticks) up / down / forward with A: _hi / _lw / _f; A alone: _f.
// Each run checks the throw status (ITEM_THROW) and its motion, the thrown item's speed (up: x 0 and y up; down: y down; forward /
// back: along / against the facing the fighter had before the input) and the facing after (a back throw turns the fighter, the
// others keep it). A run that landed before the input is left out. Prints a line per wrong run (all with --verbose) and
// "<fighter>: N runs, M wrong"; exit 0 when all were right, 1 when one was not, 2 when the fighter could not take the bomb, 77 without
// the game's data. Tooling only: it reads the World between steps and changes nothing the sim computes (the bomb's set-up excepted).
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
#include "ult_article.h"
#include "ult_fighters.h"
#include "ult_game.h"
#include "ult_hash.h"

#define NPORTS 2
#define WAIT_TICKS 20

static const FuzzAdapter *AD;
static MatchAssets *A;
static Sim S;
static u8 *s_base;
static s32 s_kind[NPORTS];
static char s_fighter[48];
static f32 s_cx, s_floor_y, s_unit;
static s32 s_delay = 4;

static void stage_info(const World *w)
{
    Stage st = world_stage_view_for(w, SM_GAME_ULTIMATE);
    f32 best = -1.0F;
    Vec2 l0 = { 0 }, l1 = { 0 };
    for (s32 l = 0; l < st.nlines; l++) {
        if (st.lines[l].kind != SM_LINE_FLOOR || !stage_line_on(&st, l)) continue;
        Vec2 a = stage_line_end(&st, l, false), b = stage_line_end(&st, l, true);
        if (b.x - a.x > best) best = b.x - a.x, l0 = a, l1 = b;
    }
    s_cx = (l0.x + l1.x) * 0.5F;
    s_floor_y = l0.y > l1.y ? l0.y : l1.y;
    f32 sc = sm_game_scale(world_assets(w), SM_GAME_ULTIMATE, w->rules.xg_size);
    s_unit = sc > 0.0F ? 1.0F / sc : 1.0F;
}

// --- the inputs ------------------------------------------------------------------------------------------------------

enum { D_HI, D_LW, D_F, D_B, D_N };
static const char *const kDirName[] = { "hi", "lw", "f", "b", "n" };
enum { IN_CSTICK, IN_FLICK, IN_HOLD, IN_TILT, IN_PRESS };
static const char *const kInName[] = { "cstick", "flick", "hold", "tilt", "press" };

typedef struct Case { bool air; s32 how, dir; const char *motion; s32 want_dir; } Case;   // want_dir: the item's way (D_N: no check)
static const Case kCases[] = {
    { true, IN_CSTICK, D_HI, "item_light_throw_air_hi4", D_HI }, { true, IN_CSTICK, D_LW, "item_light_throw_air_lw4", D_LW },
    { true, IN_CSTICK, D_F, "item_light_throw_air_f4", D_F },    { true, IN_CSTICK, D_B, "item_light_throw_air_b4", D_B },
    { true, IN_FLICK, D_HI, "item_light_throw_air_hi4", D_HI },  { true, IN_FLICK, D_LW, "item_light_throw_air_lw4", D_LW },
    { true, IN_FLICK, D_F, "item_light_throw_air_f4", D_F },     { true, IN_FLICK, D_B, "item_light_throw_air_b4", D_B },
    { true, IN_HOLD, D_HI, "item_light_throw_air_hi", D_HI },    { true, IN_HOLD, D_LW, "item_light_throw_air_lw", D_LW },
    { true, IN_HOLD, D_F, "item_light_throw_air_f", D_F },       { true, IN_HOLD, D_B, "item_light_throw_air_b", D_B },
    { true, IN_PRESS, D_N, "item_light_throw_air_f", D_F },
    { false, IN_CSTICK, D_HI, "item_light_throw_hi4", D_HI },    { false, IN_CSTICK, D_LW, "item_light_throw_lw4", D_LW },
    { false, IN_CSTICK, D_F, "item_light_throw_f4", D_F },       { false, IN_CSTICK, D_B, "item_light_throw_b4", D_B },
    { false, IN_FLICK, D_HI, "item_light_throw_hi4", D_HI },     { false, IN_FLICK, D_LW, "item_light_throw_lw4", D_LW },
    { false, IN_TILT, D_HI, "item_light_throw_hi", D_HI },       { false, IN_TILT, D_LW, "item_light_throw_lw", D_LW },
    { false, IN_TILT, D_F, "item_light_throw_f", D_F },          { false, IN_PRESS, D_N, "item_light_throw_f", D_F },
};

// The pad for tick k of the input (k = 0 the attack's tick), toward (dx, dy) in the world (dx already turned by the facing).
static SmPad input_pad(s32 how, s32 k, s8 dx, s8 dy)
{
    SmPad p = { 0 };
    switch (how) {
    case IN_CSTICK:
        if (k >= 0 && k < 2) p.cx = dx, p.cy = dy;
        break;
    case IN_FLICK:   // the stick from the tick before, A on the next
        if (k >= -1 && k < 2) p.sx = dx, p.sy = dy;
        if (k >= 0 && k < 2) p.buttons |= SM_PAD_A;
        break;
    case IN_HOLD:    // the stick held from 9 ticks before (past every flick window)
        if (k >= -9 && k < 2) p.sx = dx, p.sy = dy;
        if (k >= 0 && k < 2) p.buttons |= SM_PAD_A;
        break;
    case IN_TILT:    // half tilt from 3 ticks before
        if (k >= -3 && k < 2) p.sx = (s8)(dx / 2), p.sy = (s8)(dy / 2);
        if (k >= 0 && k < 2) p.buttons |= SM_PAD_A;
        break;
    default:
        if (k >= 0 && k < 2) p.buttons |= SM_PAD_A;
        break;
    }
    return p;
}

static u64 motion_kind(const World *w, const Entity *e)
{
    const UltExt *x = ult_cext(e);
    const UltChar *c = ult_char(w, e);
    return x->motion >= 0 && x->motion < (s32)c->nmotions ? c->motions[x->motion].kind : 0;
}

static const char *motion_name(u64 k, char *buf, size_t n)
{
    static const char *const kKnown[] = { "item_light_throw_f", "item_light_throw_b", "item_light_throw_hi", "item_light_throw_lw", "item_light_throw_f4",
        "item_light_throw_b4", "item_light_throw_hi4", "item_light_throw_lw4", "item_light_throw_air_f", "item_light_throw_air_b", "item_light_throw_air_hi",
        "item_light_throw_air_lw", "item_light_throw_air_f4", "item_light_throw_air_b4", "item_light_throw_air_hi4", "item_light_throw_air_lw4",
        "item_light_throw_dash", "item_light_throw_drop", "attack_air_n", "attack_air_f", "attack_air_b", "attack_air_hi", "attack_air_lw" };
    for (size_t i = 0; i < sizeof kKnown / sizeof kKnown[0]; i++)
        if (ult_hash40(kKnown[i]) == k) return kKnown[i];
    snprintf(buf, n, "0x%llx", (unsigned long long)k);
    return buf;
}

typedef struct Run { bool landed, threw, released; s32 status, facing0, facing1; u64 motion; f32 vx, vy; } Run;

static bool do_run(const Case *cs, s32 facing, bool full, Run *r)
{
    memset(r, 0, sizeof *r);
    sim_load(&S, s_base);
    World *w = &S.world;
    if (!sim_place_fighter(&S, 0, s_cx - 30.0F * s_unit * (f32)facing, s_floor_y, facing) ||
        !sim_place_fighter(&S, 1, s_cx + 60.0F * s_unit * (f32)facing, s_floor_y, -facing))
        return false;
    SmPad pads[NPORTS];
    memset(pads, 0, sizeof pads);
    for (s32 i = 0; i < 4; i++) sim_step_pads(&S, pads, NPORTS);
    Entity *a = player_active(w, 0);
    if (!a || !ult_item_held(w, a)) return false;
    r->facing0 = a->posture.facing;
    s8 dx = 0, dy = 0;
    if (cs->dir == D_F) dx = (s8)(127 * facing);
    if (cs->dir == D_B) dx = (s8)(-127 * facing);
    if (cs->dir == D_HI) dy = 127;
    if (cs->dir == D_LW) dy = -127;
    const s32 hold = full ? 10 : 1;
    s32 start = cs->air ? -1 : 12, left_floor = -1;
    EntityHandle item = ult_ext(a)->held_item;
    for (s32 k = 0; k < 140; k++) {
        memset(pads, 0, sizeof pads);
        if (cs->air && k < hold) pads[0].buttons |= SM_PAD_X;
        if (start >= 0) {
            SmPad q = input_pad(cs->how, k - start, dx, dy);
            pads[0].sx = q.sx, pads[0].sy = q.sy, pads[0].cx = q.cx, pads[0].cy = q.cy;
            pads[0].buttons |= q.buttons;
        }
        sim_step_pads(&S, pads, NPORTS);
        a = player_active(w, 0);
        if (!a) return false;
        if (cs->air && left_floor < 0 && a->situation == SM_AIR) {
            left_floor = k;
            start = k + s_delay + (cs->how == IN_HOLD ? 9 : 0);
            if (start - 9 * (cs->how == IN_HOLD) < hold + 2) start = hold + 2 + 9 * (cs->how == IN_HOLD);   // (after the jump button is let go: X held with the stick down is Peach's and Daisy's float)
        }
        if (start < 0 || k < start) continue;
        if (cs->air && a->situation == SM_GROUND && !r->threw) { r->landed = true; return true; }
        if (!r->threw && ult_cext(a)->status == UST_ITEM_THROW) r->threw = true;
        if (!r->threw && k > start + WAIT_TICKS) break;
        if (r->threw && !r->motion) r->motion = motion_kind(w, a);
        if (r->threw && !ult_item_held(w, a)) {   // the release: the item's own speed (UltArticle), before its first move's gravity has much say
            Entity *it = world_entity(w, item);
            if (it) r->vx = ult_art(it)->speed[0], r->vy = ult_art(it)->speed[1];
            r->released = true;
            break;
        }
        if (k > start + 60) break;
    }
    if (!r->motion) r->motion = motion_kind(w, a);
    r->status = ult_cext(a)->status;
    for (s32 k = 0; k < 20 && a; k++) {   // the facing the throw leaves it with
        memset(pads, 0, sizeof pads);
        sim_step_pads(&S, pads, NPORTS);
        a = player_active(w, 0);
    }
    r->facing1 = a ? a->posture.facing : 0;
    return true;
}

static bool dir_ok(s32 want, s32 facing, f32 vx, f32 vy)
{
    switch (want) {
    case D_HI: return vy > 0.5F && sm_absf(vx) < 0.05F;
    case D_LW: return vy < -0.5F && sm_absf(vx) < 0.05F;
    case D_F: return vx * (f32)facing > 0.5F;
    case D_B: return vx * (f32)facing < -0.5F;
    default: return true;
    }
}

// --- setup (smaerial's) ------------------------------------------------------------------------------------------------

static s32 kind_of(const char *f)
{
    for (s32 k = 0; k < ULT_NKINDS; k++)
        if (!strcmp(kUltKindNames[k], f)) return k;
    return -1;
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
            for (s32 j = 0; j < k.nchars; j++) have |= k.kinds[j] == kinds[q];
            if (have || k.nchars >= MATCH_KEY_CHARS) continue;
            k.games[k.nchars] = SM_GAME_ULTIMATE;
            k.kinds[k.nchars++] = kinds[q];
        }
    }
    char err[256];
    u64 hash = 0;
    double ms = 0;
    A = asset_cache_build_detached(&k, &hash, &ms, err, sizeof err);
    if (!A) fprintf(stderr, "smitemthrow: assets: %s\n", err);
    return A != NULL;
}

static void idle(s32 n)
{
    SmPad pads[NPORTS];
    memset(pads, 0, sizeof pads);
    for (s32 t = 0; t < n; t++) sim_step_pads(&S, pads, NPORTS);
}

// The match, then Link's bomb into FIGHTER's hand: made in Link's hand, let go over FIGHTER's feet, picked up with A.
static int start(void)
{
    sim_init(&S, A, 1, SM_MAX_ENTITIES);
    SimSlot slots[NPORTS];
    for (s32 p = 0; p < NPORTS; p++) {
        s32 chr = asset_char_for(A, SM_GAME_ULTIMATE, s_kind[p]);
        if (chr < 0) return 1;
        slots[p] = (SimSlot){ (CharId)chr, p };
    }
    if (!sim_start_match(&S, slots, NPORTS)) return 1;
    sim_rules_enable(&S, 99);
    SmPad pads[NPORTS];
    memset(pads, 0, sizeof pads);
    for (s32 t = 0; t < 600; t++) {
        sim_step_pads(&S, pads, NPORTS);
        const Entity *a = player_active_c(&S.world, 0), *b = player_active_c(&S.world, 1);
        if (t > 30 && a && b && split_class(&S.world, a) == SM_SC_WAIT && split_class(&S.world, b) == SM_SC_WAIT) break;
    }
    stage_info(&S.world);
    World *w = &S.world;
    if (!sim_place_fighter(&S, 0, s_cx - 30.0F * s_unit, s_floor_y, 1) || !sim_place_fighter(&S, 1, s_cx + 60.0F * s_unit, s_floor_y, -1)) return 1;
    idle(30);
    Entity *f = player_active(w, 0), *link = player_active(w, 1);
    if (!f || !link) return 1;
    Entity *bomb = ult_item_generate_have(w, link, ULT_LINK_ARTICLE_LINKBOMB);
    if (!bomb || !ult_item_drop(w, link)) {
        fprintf(stderr, "smitemthrow: no bomb\n");
        return 1;
    }
    bomb->posture.pos = bomb->posture.pos_prev = v3(f->posture.pos.x + 1.0F * s_unit, f->posture.pos.y + 15.0F * s_unit, 0.0F);
    idle(60);
    if (!sim_place_fighter(&S, 0, bomb->posture.pos.x - 1.0F * s_unit, s_floor_y, 1)) return 1;   // (the bomb just in front: the item area's back is short for some)
    idle(10);
    memset(pads, 0, sizeof pads);
    for (s32 t = 0; t < 50; t++) {
        pads[0].buttons = t < 2 ? SM_PAD_A : 0;
        sim_step_pads(&S, pads, NPORTS);
    }
    f = player_active(w, 0);
    if (!f || !ult_item_held(w, f)) {
        fprintf(stderr, "smitemthrow: %s did not take the bomb (status %d at (%.2f, %.2f); the bomb's status %d at (%.2f, %.2f))\n", s_fighter, f ? ult_cext(f)->status : -1,
                f ? f->posture.pos.x : 0.0F, f ? f->posture.pos.y : 0.0F, ult_art(bomb)->status, bomb->posture.pos.x, bomb->posture.pos.y);
        return 2;
    }
    sim_save(&S, s_base);
    return 0;
}

static void on_alarm(int sig)
{
    (void)sig;
    char b[128];
    int n = snprintf(b, sizeof b, "smitemthrow: HANG (%s)\n", s_fighter);
    write(2, b, (size_t)n);
    _exit(3);
}

int main(int argc, char **argv)
{
    GameDataPaths gp;
    memset(&gp, 0, sizeof gp);
    bool verbose = false;
    for (int i = 1; i < argc; i++) {
        if (gamedata_arg(&gp, argc, argv, &i)) continue;
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--p") && v) snprintf(s_fighter, sizeof s_fighter, "%s", argv[++i]);
        else if (!strcmp(a, "--verbose")) verbose = true;
        else if (!strcmp(a, "--delay") && v) s_delay = atoi(argv[++i]);
        else {
            fprintf(stderr, "usage: smitemthrow " GAMEDATA_USAGE " --p FIGHTER [--delay T] [--verbose]\n");
            return 2;
        }
    }
    if (!s_fighter[0]) return 2;
    AD = fuzz_adapter(SM_GAME_ULTIMATE);
    s_kind[0] = kind_of(s_fighter);
    s_kind[1] = kind_of("link");
    if (!AD || s_kind[0] < 0 || s_kind[1] < 0) {
        fprintf(stderr, "smitemthrow: no ultimate fighter %s\n", s_fighter);
        return 2;
    }
    s32 stage = -1;
    for (s32 i = 0; i < MATCH_ULT_STAGES; i++)
        if (!strcmp(match_ult_stage(i), AD->default_stage)) stage = i;
    u32 want = 1u << MGAME_ULTIMATE;
    if ((gamedata_open(&gp, want) & want) != want) {
        fprintf(stderr, "smitemthrow: SKIP (no game data for ultimate)\n");
        return 77;
    }
    if (stage < 0 || !build_assets(stage)) return 1;
    s_base = malloc(SIM_STATE_MAX);
#ifdef SIGALRM
    signal(SIGALRM, on_alarm);
#else
    (void)on_alarm;
#endif
    alarm(300);
    int st = start();
    if (st) return st == 2 ? 2 : 1;
    s32 bad = 0, runs = 0;
    char b1[32];
    for (size_t c = 0; c < sizeof kCases / sizeof kCases[0]; c++) {
        const Case *cs = &kCases[c];
        for (s32 full = 0; full < (cs->air ? 2 : 1); full++)
            for (s32 fi = 0; fi < 2; fi++) {
                const s32 facing = fi ? -1 : 1;
                Run r;
                const char *where = cs->air ? (full ? "full" : "short") : "ground";
                if (!do_run(cs, facing, full != 0, &r)) {
                    printf("ultimate %s %s %s %s facing %+d: RUN FAILED\n", s_fighter, kInName[cs->how], kDirName[cs->dir], where, facing);
                    bad++;
                    continue;
                }
                if (r.landed) {
                    if (verbose) printf("ultimate %s %s %s %s facing %+d: landed before the input\n", s_fighter, kInName[cs->how], kDirName[cs->dir], where, facing);
                    continue;
                }
                runs++;
                const bool turn = cs->want_dir == D_B;
                const bool m_ok = r.threw && r.motion == ult_hash40(cs->motion);
                const bool v_ok = r.released && dir_ok(cs->want_dir, r.facing0, r.vx, r.vy);
                const bool f_ok = turn ? r.facing1 == -r.facing0 : r.facing1 == r.facing0;
                const bool ok = m_ok && v_ok && f_ok;
                if (!ok) bad++;
                if (!ok || verbose)
                    printf("ultimate %s %s %s %s facing %+d: %s want %s got %s%s (status %d), item (%.3f, %.3f)%s%s\n", s_fighter, kInName[cs->how], kDirName[cs->dir], where, facing,
                           ok ? "ok" : "FAIL", cs->motion, r.threw ? "" : "no throw, ", motion_name(r.motion, b1, sizeof b1), r.status, r.vx, r.vy,
                           r.released ? "" : " (not let go)", f_ok ? "" : " (facing wrong after)");
            }
    }
    alarm(0);
    printf("ultimate %s: %d runs, %d wrong\n", s_fighter, runs, bad);
    return bad ? 1 : 0;
}
