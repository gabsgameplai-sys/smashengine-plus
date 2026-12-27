// frontend_ssb64ctl — SSB64's controls options (research/ui/controls_plan.md §4.1; ssb64_game.c input_from_pad / input_latch,
// ssb64_states.c tap_jump), played through a local session's Sim with the options in the match slot. SKIPs without the ROM.
//
//   frontend_ssb64ctl [--rom smash_64.z64]
//
//   1. the C-stick smash: on the ground a C-stick push in each direction (forward, back, up, down) plays exactly as the stick
//      snapped there from neutral with A on the same tick (every tick's status, frame, position, facing); in the air, rising,
//      it is the stick's aerial of that direction the same way; falling, a C-stick down held is the down air without a fast
//      fall; a C-stick held makes one smash, A held only with the C-stick smash hold on;
//   2. Z grabs in the GameCube layout as R does in the classic N64 one, tapped (a grab) and held (a grab, then the shield);
//      L and R shield in the GameCube layout as Z does in the N64 one;
//   3. tap jump off: the stick up no longer jumps, on the ground or in the air, X still does; on (the default) it does;
//   4. the classic N64 layout plays as before: the C-stick is the C-buttons (a C-stick up jumps, no smash); the GameCube
//      layout's C-stick with cstick=cbuttons does the same; cstick=off ignores it;
//   5. a room rule forcing the N64 layout over a player's GameCube one reaches the Sim (Z shields again).
// The trace harnesses pin the classic layout (sm_inopts_pin_recorded; ssb64sim's C-stick scenario, ctl_cstick_smash, checks the
// C-stick smash against the game's own stick smash recording in the ssb64 suite).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bot.h"
#include "fsession.h"
#include "gamedata.h"
#include "sm_cache.h"
#include "ssb64_game.h"
#include "ssb64_states.h"

static int s_fail;
static void check(bool ok, const char *what)
{
    printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) s_fail++;
}

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static FSession s_run;

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

#define TICKS 240
// One run's record of P1's fighter, every match tick.
typedef struct Rec {
    s32 st[TICKS], frame[TICKS], lr[TICKS], sit[TICKS];
    f32 x[TICKS], y[TICKS];
    u8 ff[TICKS];
    u32 hold[TICKS];
} Rec;

// P1's pad on match tick mt, given P1's fighter as the last tick left it.
typedef PadFrame (*PadFn)(s32 mt, const Entity *me, void *u);

// A match on SSB64's first stage, Mario (P1, with the options `p1`) against an idle Fox (P2) far away, P1 played by `fn`.
static void run(const char *p1, const SmInputRule *rule, PadFn fn, void *u, Rec *r)
{
    memset(r, 0, sizeof *r);
    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;
    memset(&s_run, 0, sizeof s_run);
    fsession_init(&s_run, &s_content, (FSessionAssets){ get_assets, &s_cache }, 99);
    MatchDesc d;
    memset(&d, 0, sizeof d);
    d.seed = 777;
    d.stage = (s16)bot_stage_index(&s_content, MGAME_SSB64, 0);
    d.stage_game = MGAME_SSB64;
    s32 kinds[2] = { -1, -1 };
    for (s32 i = 0; i < s_content.nroster; i++) {
        if (s_content.roster[i].game != MGAME_SSB64) continue;
        if (!strcmp(s_content.roster[i].label, "MARIO")) kinds[0] = s_content.roster[i].kind;
        if (!strcmp(s_content.roster[i].label, "FOX")) kinds[1] = s_content.roster[i].kind;
    }
    for (s32 p = 0; p < 2; p++) {
        s32 ro = session_roster_find(&s_content, MGAME_SSB64, kinds[p]);
        d.slot[p].active = ro >= 0;
        d.slot[p].game = MGAME_SSB64;
        d.slot[p].fighter = (s16)(ro >= 0 ? s_content.roster[ro].fighter : -1);
        d.slot[p].kind = (s16)kinds[p];
    }
    char err[200];
    if (p1 && sm_inopts_parse(&d.slot[0].input, p1, err, sizeof err)) printf("  (bad test options %s: %s)\n", p1, err);
    if (rule) sm_inopts_apply_rule(&d.slot[0].input, rule);
    fsession_start_loading(&s_run, &d);
    s32 mt = -1;
    for (int guard = 0; guard < 2000 && mt < TICKS - 1; guard++) {
        PadFrame in[SESSION_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        const Entity *me = s_run.st.phase == SESSION_MATCH ? player_active_c(&s_run.sim.world, 0) : NULL;
        s32 next = me ? (s32)(s_run.st.tick - s_run.st.phase_tick) : -1;
        if (me && next >= 0 && next < TICKS) in[0] = fn(next, me, u);
        MatchKey k;
        if (fsession_pending_key(&s_run, &k)) asset_cache_get(&s_cache, &k, true);
        fsession_step(&s_run, in);
        me = s_run.st.phase == SESSION_MATCH ? player_active_c(&s_run.sim.world, 0) : NULL;
        if (!me) continue;
        mt = (s32)(s_run.st.tick - s_run.st.phase_tick) - 1;
        if (mt < 0 || mt >= TICKS) continue;
        r->st[mt] = me->sm.id, r->frame[mt] = (s32)me->sm.frame, r->lr[mt] = me->posture.facing, r->sit[mt] = me->situation;
        r->x[mt] = me->posture.pos.x, r->y[mt] = me->posture.pos.y;
        r->ff[mt] = me->fighter.fastfall;
        r->hold[mt] = me->input.hold;
    }
    fsession_free(&s_run);
}

// Every tick from `from` the same status, frame, facing, situation, position and fast fall.
static bool same_play(const Rec *a, const Rec *b, s32 from)
{
    for (s32 t = from; t < TICKS; t++)
        if (a->st[t] != b->st[t] || a->frame[t] != b->frame[t] || a->lr[t] != b->lr[t] || a->sit[t] != b->sit[t] || a->x[t] != b->x[t] ||
            a->y[t] != b->y[t] || a->ff[t] != b->ff[t]) {
            printf("    (first difference at tick %d: status %d / %d, x %.3f / %.3f, y %.3f / %.3f)\n", (int)t, (int)a->st[t], (int)b->st[t],
                   (double)a->x[t], (double)b->x[t], (double)a->y[t], (double)b->y[t]);
            return false;
        }
    return true;
}
static bool reached(const Rec *r, s32 lo, s32 hi)
{
    for (s32 t = 0; t < TICKS; t++)
        if (r->st[t] >= lo && r->st[t] <= hi) return true;
    return false;
}

// --- 1. the C-stick smash ---------------------------------------------------------------------------------------------------

#define AT 60   // the press's tick (Mario standing in Wait)
typedef struct Dir { s8 x, y; bool c; s32 len; } Dir;   // the direction, by the C-stick (c) or the stick with A; held len ticks
static PadFrame ground_press(s32 mt, const Entity *me, void *u)
{
    (void)me;
    const Dir *d = u;
    PadFrame f;
    memset(&f, 0, sizeof f);
    if (mt < AT || mt >= AT + d->len) return f;
    if (d->c) f.cx = d->x, f.cy = d->y;
    else f.sx = d->x, f.sy = d->y, f.buttons = PAD_A;
    return f;
}

// In the air: a full hop at AT (X held 12 ticks), the press `rise` ticks into JumpF (rising) or, with fall, once falling.
typedef struct AirPress { Dir d; s32 rise; bool fall; s32 at; } AirPress;
static PadFrame air_press(s32 mt, const Entity *me, void *u)
{
    AirPress *a = u;
    PadFrame f;
    memset(&f, 0, sizeof f);
    if (mt >= AT && mt < AT + 12) f.buttons = PAD_X;
    if (a->at < 0) {
        bool falling = me->kin.ch[KIN_SELF].y < 0.0F;
        if ((me->sm.id == SSB64_ST_JUMPF || me->sm.id == SSB64_ST_FALL) && (a->fall ? falling : (s32)me->sm.frame >= a->rise && !falling)) a->at = mt;
    }
    if (a->at >= 0 && mt >= a->at && mt < a->at + a->d.len) {
        if (a->d.c) f.cx = a->d.x, f.cy = a->d.y;
        else f.sx = a->d.x, f.sy = a->d.y, f.buttons = PAD_A;
    }
    return f;
}

static void part_cstick(void)
{
    printf("1. the C-stick smash\n");
    // Mario starts facing Fox; which way is forward is read from a still run
    Rec still;
    Dir none = { 0, 0, false, 0 };
    run(NULL, NULL, ground_press, &none, &still);
    const s8 fwd = (s8)(still.lr[AT - 1] > 0 ? 127 : -127);
    static const char *const kName[4] = { "forward", "back", "up", "down" };
    const s8 dx[4] = { fwd, (s8)-fwd, 0, 0 }, dy[4] = { 0, 0, 127, -127 };
    const s32 lo[4] = { SSB64_ST_ATTACKS4HI, SSB64_ST_ATTACKS4HI, SSB64_ST_ATTACKHI4, SSB64_ST_ATTACKLW4 };
    const s32 hi[4] = { SSB64_ST_ATTACKS4LW, SSB64_ST_ATTACKS4LW, SSB64_ST_ATTACKHI4, SSB64_ST_ATTACKLW4 };
    for (s32 i = 0; i < 4; i++) {
        Rec a, b;
        Dir st = { dx[i], dy[i], false, 1 }, cs = { dx[i], dy[i], true, 3 };
        run(NULL, NULL, ground_press, &st, &a);
        run(NULL, NULL, ground_press, &cs, &b);
        char what[160];
        snprintf(what, sizeof what, "on the ground, %s: the C-stick (held 3 ticks) plays as the stick snapped with A, the smash", kName[i]);
        check(reached(&a, lo[i], hi[i]) && same_play(&a, &b, 0), what);
    }
    // a C-stick at a diagonal past half: its dominant axis
    {
        Rec a, b;
        Dir st = { fwd, 0, false, 1 }, cs = { fwd, (s8)90, true, 2 };
        run(NULL, NULL, ground_press, &st, &a);
        run(NULL, NULL, ground_press, &cs, &b);
        check(same_play(&a, &b, 0), "a diagonal C-stick (127, 90): its dominant axis, the forward smash");
    }
    // the air, rising: each direction's aerial as the stick's
    static const s32 kAir[4] = { SSB64_ST_ATTACKAIRF, SSB64_ST_ATTACKAIRB, SSB64_ST_ATTACKAIRHI, SSB64_ST_ATTACKAIRLW };
    for (s32 i = 0; i < 4; i++) {
        Rec a, b;
        AirPress st = { { dx[i], dy[i], false, 1 }, 3, false, -1 }, cs = { { dx[i], dy[i], true, 3 }, 3, false, -1 };
        run(NULL, NULL, air_press, &st, &a);
        run(NULL, NULL, air_press, &cs, &b);
        char what[160];
        snprintf(what, sizeof what, "in the air, rising, %s: the C-stick plays as the stick with A, the aerial", kName[i]);
        check(reached(&a, kAir[i], kAir[i]) && same_play(&a, &b, 0), what);
    }
    // falling: a C-stick down is the down air without a fast fall (as the stick's with A on one tick: the aerial's own start
    // takes the tick; a stick held down past it would fast-fall, the C-stick gives the stick back)
    {
        Rec a, b;
        AirPress st = { { 0, -127, false, 1 }, 0, true, -1 }, cs = { { 0, -127, true, 6 }, 0, true, -1 };
        run(NULL, NULL, air_press, &st, &a);
        run(NULL, NULL, air_press, &cs, &b);
        bool bff = false;
        for (s32 t = 0; t < TICKS; t++) bff |= b.ff[t] != 0;
        check(reached(&b, SSB64_ST_ATTACKAIRLW, SSB64_ST_ATTACKAIRLW) && !bff && same_play(&a, &b, 0),
              "falling, a C-stick down held 6 ticks: the down air, no fast fall, as the stick's with A on one tick");
    }
    // held: one smash; A held only with the hold option
    {
        Rec off, on;
        Dir cs = { fwd, 0, true, 30 };
        run(NULL, NULL, ground_press, &cs, &off);
        run("cstick_hold=on", NULL, ground_press, &cs, &on);
        bool a_off = false, a_on = true;
        for (s32 t = AT + 1; t < AT + 30; t++) a_off |= (off.hold[t] & SM_BTN_A) != 0, a_on &= (on.hold[t] & SM_BTN_A) != 0;
        s32 smashes = 0;
        for (s32 t = 1; t < TICKS; t++) smashes += off.st[t] == SSB64_ST_ATTACKS4 && off.st[t - 1] != SSB64_ST_ATTACKS4;
        check((off.hold[AT] & SM_BTN_A) && !a_off && smashes == 1, "a C-stick held 30 ticks: one smash, A on its first tick only (no hold, the default)");
        check(a_on && same_play(&off, &on, 0), "the C-stick smash hold on: A held while the C-stick is (SSB64's smash doesn't charge: the same play)");
    }
}

// --- 2. Z grab, L / R shield --------------------------------------------------------------------------------------------------

typedef struct Btn { u16 b; s32 at, len; } Btn;
static PadFrame button(s32 mt, const Entity *me, void *u)
{
    (void)me;
    const Btn *b = u;
    PadFrame f;
    memset(&f, 0, sizeof f);
    if (mt >= b->at && mt < b->at + b->len) f.buttons = b->b;
    return f;
}

static void part_grab(void)
{
    printf("2. Z grab and the shield\n");
    Rec gz, nr, gzh, nrh, gl, gr, nz, gzn;
    Btn z2 = { PAD_Z, AT, 2 }, r2 = { PAD_R, AT, 2 }, z40 = { PAD_Z, AT, 40 }, r40 = { PAD_R, AT, 40 }, l40 = { PAD_L, AT, 40 };
    run(NULL, NULL, button, &z2, &gz);
    run("layout=n64", NULL, button, &r2, &nr);
    check(reached(&gz, SSB64_ST_CATCH, SSB64_ST_CATCH) && same_play(&gz, &nr, 0), "Z tapped (the GameCube layout, the default): the grab, as R in the N64 layout");
    run("layout=gamecube", NULL, button, &z40, &gzh);
    run("layout=n64", NULL, button, &r40, &nrh);
    check(reached(&gzh, SSB64_ST_CATCH, SSB64_ST_CATCH) && reached(&gzh, SSB64_ST_GUARDON, SSB64_ST_GUARD) && same_play(&gzh, &nrh, 0),
          "Z held 40 ticks: the grab, then the shield, as R held");
    run(NULL, NULL, button, &l40, &gl);
    run(NULL, NULL, button, &r40, &gr);
    Btn nz40 = { PAD_Z, AT, 40 };
    run("layout=n64", NULL, button, &nz40, &nz);
    check(reached(&gl, SSB64_ST_GUARDON, SSB64_ST_GUARD) && !reached(&gl, SSB64_ST_CATCH, SSB64_ST_CATCH) && same_play(&gl, &nz, 0) && same_play(&gr, &nz, 0),
          "L or R held (the GameCube layout): the shield, as Z in the N64 layout");
    // 5. the room's rule: the N64 layout forced over the player's GameCube one
    SmInputRule rule;
    sm_inrule_init(&rule, SM_INRULE_CHOOSE);
    sm_inrule_parse(&rule, "layout=force:n64", NULL, 0);
    run("layout=gamecube", &rule, button, &nz40, &gzn);
    check(same_play(&gzn, &nz, 0) && !reached(&gzn, SSB64_ST_CATCH, SSB64_ST_CATCH), "5. a room forcing the N64 layout: the player's Z shields again");
}

// --- 3. tap jump ----------------------------------------------------------------------------------------------------------------

typedef struct Up { s32 at, len; bool x; s32 air_at; } Up;
static PadFrame stick_up(s32 mt, const Entity *me, void *u)
{
    (void)me;
    const Up *p = u;
    PadFrame f;
    memset(&f, 0, sizeof f);
    if (mt >= p->at && mt < p->at + p->len) {
        if (p->x) f.buttons = PAD_X;
        else f.sy = 127;
    }
    if (p->air_at > 0 && mt >= p->air_at && mt < p->air_at + 4) f.sy = 127;   // (in the air: the stick up again)
    return f;
}

static void part_tapjump(void)
{
    printf("3. tap jump\n");
    Rec on, off, offx, airon, airoff;
    Up up = { AT, 20, false, 0 }, x = { AT, 3, true, 0 };
    run(NULL, NULL, stick_up, &up, &on);
    run("tapjump=off", NULL, stick_up, &up, &off);
    run("tapjump=off", NULL, stick_up, &x, &offx);
    check(reached(&on, SSB64_ST_KNEEBEND, SSB64_ST_KNEEBEND), "on (the default): the stick up jumps");
    check(!reached(&off, SSB64_ST_KNEEBEND, SSB64_ST_JUMPAERIALB), "off: the stick up doesn't");
    check(reached(&offx, SSB64_ST_KNEEBEND, SSB64_ST_KNEEBEND), "off: X still jumps");
    Up air = { AT, 3, true, AT + 30 };
    run(NULL, NULL, stick_up, &air, &airon);
    run("tapjump=off", NULL, stick_up, &air, &airoff);
    check(reached(&airon, SSB64_ST_JUMPAERIALF, SSB64_ST_JUMPAERIALB) && !reached(&airoff, SSB64_ST_JUMPAERIALF, SSB64_ST_JUMPAERIALB),
          "in the air: the stick up's second jump on, none off");
}

// --- 4. the classic layout and the C-stick modes ------------------------------------------------------------------------------

static void part_classic(void)
{
    printf("4. the classic N64 layout, the C-stick modes\n");
    Rec n64, cb, off, xj;
    Dir cs = { 0, 127, true, 3 };
    Up x = { AT, 3, true, 0 };
    run("layout=n64", NULL, ground_press, &cs, &n64);
    run("cstick=cbuttons", NULL, ground_press, &cs, &cb);
    run("cstick=off", NULL, ground_press, &cs, &off);
    run(NULL, NULL, stick_up, &x, &xj);
    check(reached(&n64, SSB64_ST_KNEEBEND, SSB64_ST_KNEEBEND) && !reached(&n64, SSB64_ST_ATTACKHI4, SSB64_ST_ATTACKHI4) && same_play(&n64, &xj, 0),
          "the N64 layout: a C-stick up is C-up, a jump (as X), no smash");
    check(same_play(&cb, &n64, 0), "the GameCube layout with cstick=cbuttons: the same");
    Rec still;
    Dir none = { 0, 0, false, 0 };
    run(NULL, NULL, ground_press, &none, &still);
    check(same_play(&off, &still, 0), "cstick=off: the C-stick changes nothing");
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    for (int i = 1; i < argc; i++) gamedata_arg(&paths, argc, argv, &i);
    u32 games = gamedata_open(&paths, 1u << MGAME_SSB64);
    if (!(games & (1u << MGAME_SSB64))) {
        printf("SKIP: no SSB64 ROM\nok\n");
        return 0;
    }
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err) ||
        session_content_load(&s_content, &s_manifest, games, err, sizeof err)) {
        printf("FAIL: %s\n", err);
        return 1;
    }
    asset_cache_init(&s_cache, true);
    part_cstick();
    part_grab();
    part_tapjump();
    part_classic();
    asset_cache_free(&s_cache);
    printf(s_fail ? "FAIL: %d\n" : "ok\n", s_fail);
    return s_fail ? 1 : 0;
}
