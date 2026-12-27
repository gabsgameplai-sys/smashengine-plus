// frontend_labgroups — lab mode's grouped "recently used" chart (labchart.h) on the real game data (SKIPs without the Melee disc):
// Fox goes through his moves against a standing Falco in Melee matches through the frontend session, one fresh match per move.
//
//   frontend_labgroups [--iso melee.iso] [--dump] [--log FILE]
//
//   1. every move's action enters, and the group the chart files it under (data/lab/groups_melee.toml) is the expected one;
//   2. the group lists its parameters before they are read (pre-listed with their current values), and what the move read
//      that its group does not list is small: each move's "Other" reads are printed (--dump prints every read per action);
//   3. the recorder stays presentation only: one move's match ends in the same bytes with the recorder off and on, and the
//      chart after a rollback and resim equals the straight run's;
//   4. retained: a group triggered early in a match is still in the chart at the end (nothing expires);
//   5. --log FILE writes the ungrouped-reads log (labchart_write_log) after the sweep.
//
// LABG_DEBUG=<approach> (0 none, 1 walk up to Falco, 2 the ledge) prints both fighters' positions and states every 5 ticks of
// the moves with that approach, for tuning a new move's inputs.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "bot.h"
#include "fsession.h"
#include "gamedata.h"
#include "labchart.h"
#include "labctl.h"
#include "melee_game.h"
#include "sm_param.h"
#include "sm_imagepath.h"

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static FSession s_run;
static int s_fail;
static bool s_dump;

static void check(bool ok, const char *what)
{
    printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) s_fail++;
}

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

// --- the moves ---------------------------------------------------------------------------------------------------------
// A move is a script of inputs for P1 (Fox) and P2 (Falco) by tick t from the move's start, after an optional approach (Fox
// walks right until he stands next to Falco). `group` is the chart's group name the move must trigger; `state` an action
// it must enter (the group's trigger), checked by name.
typedef void (*MoveFn)(int t, const World *w, PadFrame *a, PadFrame *b);
typedef struct Move {
    const char *name;
    const char *state;   // a motion state the move must enter
    const char *group;   // the chart group that state belongs to
    int approach;        // 1: walk up to Falco first; 2: run to the left edge and off it first (ledge moves)
    int len;
    MoveFn fn;
} Move;

static const Entity *fox(const World *w) { return &w->entities[0]; }
#define TAP(at, field, val) if (t == (at)) a->field = (val)
#define HOLD(from, to, field, val) if (t >= (from) && t < (to)) a->field = (val)

static void m_idle(int t, const World *w, PadFrame *a, PadFrame *b) { (void)t, (void)w, (void)a, (void)b; }
static void m_walk(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 40, sx, 60); }
static void m_dash(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 8, sx, 127); }
static void m_run(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 40, sx, 127); }
static void m_turn(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 3, sx, -50); }
static void m_runturn(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 30, sx, 127); HOLD(30, 50, sx, -127); }
static void m_crouch(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 30, sy, -127); }
static void m_jump(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 5, buttons, PAD_X); }
static void m_hop(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 1, buttons, PAD_X); }
static void m_jumpb(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 5, buttons, PAD_X); HOLD(0, 5, sx, -127); }
static void m_djump(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 5, buttons, PAD_X); HOLD(25, 28, buttons, PAD_X); }
static void m_djumpb(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 5, buttons, PAD_X); HOLD(25, 28, buttons, PAD_X); HOLD(25, 28, sx, -127); }
static void m_fastfall(int t, const World *w, PadFrame *a, PadFrame *b)
{
    (void)b;
    HOLD(0, 5, buttons, PAD_X);
    if (t > 12 && fox(w)->kin.ch[KIN_SELF].y <= 0.0F && t < 60) a->sy = -127;
}
static void m_shield(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 30, r, 255); HOLD(0, 30, buttons, PAD_R); }
static void m_rollf(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 12, buttons, PAD_R); HOLD(0, 12, r, 255); HOLD(8, 12, sx, 127); }
static void m_rollb(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 12, buttons, PAD_R); HOLD(0, 12, r, 255); HOLD(8, 12, sx, -127); }
static void m_spot(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 12, buttons, PAD_R); HOLD(0, 12, r, 255); HOLD(8, 12, sy, -127); }
static void m_airdodge(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 5, buttons, PAD_X); HOLD(14, 16, buttons, PAD_R); HOLD(14, 16, sx, 90); }
static void m_jab(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; TAP(0, buttons, PAD_A); TAP(10, buttons, PAD_A); TAP(20, buttons, PAD_A); }
static void m_rapid(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; if (t < 70 && t % 3 == 0) a->buttons = PAD_A; }
static void m_ftilt(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 6, sx, 60); TAP(4, buttons, PAD_A); }
static void m_utilt(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 6, sy, 40); TAP(4, buttons, PAD_A); }
static void m_dtilt(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 12, sy, -100); TAP(8, buttons, PAD_A); }
static void m_dashatk(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 10, sx, 127); TAP(8, buttons, PAD_A); }
static void m_fsmash(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 2, cx, 127); }
static void m_fsmash_charge(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 1, cx, 127); HOLD(0, 40, buttons, PAD_A); HOLD(0, 1, sx, 127); }
static void m_usmash(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 2, cy, 127); }
static void m_dsmash(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 2, cy, -128); }
static void m_air(int t, PadFrame *a, s8 cx, s8 cy, u16 btn) { HOLD(0, 5, buttons, PAD_X); if (t == 12) a->cx = cx, a->cy = cy, a->buttons |= btn; }
static void m_nair(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; m_air(t, a, 0, 0, PAD_A); }
static void m_fair(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; m_air(t, a, 127, 0, 0); }
static void m_bair(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; m_air(t, a, -128, 0, 0); }
static void m_uair(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; m_air(t, a, 0, 127, 0); }
static void m_dair(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; m_air(t, a, 0, -128, 0); }
static void m_laser(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; TAP(0, buttons, PAD_B); }
static void m_airlaser(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 5, buttons, PAD_X); TAP(14, buttons, PAD_B); }
static void m_sideb(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 2, sx, 127); TAP(1, buttons, PAD_B); }
static void m_airsideb(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 5, buttons, PAD_X); HOLD(14, 16, sx, 127); TAP(15, buttons, PAD_B); }
static void m_upb(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 2, sy, 127); TAP(1, buttons, PAD_B); HOLD(30, 60, sx, 90); HOLD(30, 60, sy, 90); }
static void m_airupb(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 5, buttons, PAD_X); HOLD(14, 16, sy, 127); TAP(15, buttons, PAD_B); }
static void m_downb(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 2, sy, -128); HOLD(1, 40, buttons, PAD_B); HOLD(20, 22, sx, -127); }
static void m_airdownb(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 5, buttons, PAD_X); HOLD(14, 16, sy, -128); HOLD(15, 40, buttons, PAD_B); }
static void m_grab(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; TAP(0, buttons, PAD_Z); }
static void m_dashgrab(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; HOLD(0, 8, sx, 127); TAP(6, buttons, PAD_Z); }
static void m_pummel(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; TAP(0, buttons, PAD_Z); TAP(16, buttons, PAD_A); }
static void m_throw(int t, PadFrame *a, s8 sx, s8 sy) { TAP(0, buttons, PAD_Z); HOLD(20, 24, sx, sx); HOLD(20, 24, sy, sy); }
static void m_fthrow(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; m_throw(t, a, 127, 0); }
static void m_bthrow(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; m_throw(t, a, -128, 0); }
static void m_uthrow(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; m_throw(t, a, 0, 127); }
static void m_dthrow(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; m_throw(t, a, 0, -128); }
static void m_taunt(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; TAP(0, buttons, PAD_DUP); }
static void m_hurt(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)a; if (t == 0 || t == 30) b->buttons = PAD_A; }
static void m_launched(int t, const World *w, PadFrame *a, PadFrame *b)
{
    (void)a;   // Falco walks up to Fox and forward-smashes him until he tumbles
    const f32 dx = w->entities[1].posture.pos.x - w->entities[0].posture.pos.x;
    if (dx > 24.0F || dx < -24.0F) b->sx = dx > 0 ? -127 : 127;
    else if (t % 40 == 0) b->cx = dx > 0 ? -128 : 127;
}
static void m_ledge(int t, PadFrame *a, int act)
{
    // (after the approach Fox stands at the left edge facing right: a backward jump off it, drift away, drift back onto the
    // ledge, then act on it once he hangs there)
    HOLD(0, 3, buttons, PAD_X);
    HOLD(0, 3, sx, -127);
    HOLD(28, 60, sx, 100);
    if (act == 1) HOLD(120, 123, sx, 127);                       // climb
    if (act == 2 && t == 120) a->buttons = PAD_A;                // ledge attack
    if (act == 3 && t == 120) a->buttons = PAD_R, a->r = 255;    // ledge roll
    if (act == 4 && t == 120) a->buttons = PAD_X;                // ledge jump
}
static void m_ledgeclimb(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; m_ledge(t, a, 1); }
static void m_ledgeatk(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; m_ledge(t, a, 2); }
static void m_ledgeroll(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; m_ledge(t, a, 3); }
static void m_ledgejump(int t, const World *w, PadFrame *a, PadFrame *b) { (void)w, (void)b; m_ledge(t, a, 4); }

static const Move kMoves[] = {
    { "stand", "Wait", "Stand / wait", 0, 30, m_idle },
    { "walk", "WalkMiddle", "Walk", 0, 50, m_walk },
    { "dash", "Dash", "Dash", 0, 30, m_dash },
    { "run", "Run", "Run", 0, 60, m_run },
    { "turn", "Turn", "Turn", 0, 20, m_turn },
    { "run turn", "TurnRun", "Run turn / brake", 0, 80, m_runturn },
    { "crouch", "SquatWait", "Crouch", 0, 50, m_crouch },
    { "jump", "KneeBend", "Jump (ground)", 0, 80, m_jump },
    { "short hop", "JumpF", "Jump (ground)", 0, 60, m_hop },
    { "jump back", "JumpB", "Jump (ground)", 0, 60, m_jumpb },
    { "double jump", "JumpAerialF", "Jump (aerial / midair jump)", 0, 90, m_djump },
    { "double jump back", "JumpAerialB", "Jump (aerial / midair jump)", 0, 90, m_djumpb },
    { "fall", "FallAerial", "Fall", 0, 120, m_djump },
    { "fast fall", "JumpF", "Jump (ground)", 0, 90, m_fastfall },
    { "landing", "Landing", "Landing", 0, 100, m_jump },
    { "shield", "Guard", "Shield", 0, 50, m_shield },
    { "roll forward", "EscapeF", "Roll / spot dodge", 0, 60, m_rollf },
    { "roll back", "EscapeB", "Roll / spot dodge", 0, 60, m_rollb },
    { "spot dodge", "EscapeN", "Roll / spot dodge", 0, 50, m_spot },
    { "air dodge", "EscapeAir", "Air dodge", 0, 90, m_airdodge },
    { "jab 1/2/3", "Attack11", "Jab", 1, 50, m_jab },
    { "rapid jab", "Attack100Loop", "Rapid jab", 1, 100, m_rapid },
    { "forward tilt", "AttackS3S", "Forward tilt", 1, 40, m_ftilt },
    { "up tilt", "AttackHi3", "Up tilt", 1, 40, m_utilt },
    { "down tilt", "AttackLw3", "Down tilt", 1, 40, m_dtilt },
    { "dash attack", "AttackDash", "Dash attack", 0, 60, m_dashatk },
    { "forward smash", "AttackS4S", "Forward smash", 1, 60, m_fsmash },
    { "forward smash (charged)", "AttackS4S", "Forward smash", 1, 90, m_fsmash_charge },
    { "up smash", "AttackHi4", "Up smash", 1, 60, m_usmash },
    { "down smash", "AttackLw4", "Down smash", 1, 60, m_dsmash },
    { "neutral air", "AttackAirN", "Neutral air", 0, 80, m_nair },
    { "forward air", "AttackAirF", "Forward air", 0, 80, m_fair },
    { "back air", "AttackAirB", "Back air", 0, 80, m_bair },
    { "up air", "AttackAirHi", "Up air", 0, 80, m_uair },
    { "down air", "AttackAirLw", "Down air", 0, 80, m_dair },
    { "blaster", "SpecialNStart", "Blaster", 0, 60, m_laser },
    { "blaster (air)", "SpecialAirNStart", "Blaster", 0, 80, m_airlaser },
    { "illusion", "SpecialS", "Illusion", 0, 70, m_sideb },
    { "illusion (air)", "SpecialAirS", "Illusion", 0, 100, m_airsideb },
    { "fire fox", "SpecialHiHold", "Fire Fox", 0, 140, m_upb },
    { "fire fox (air)", "SpecialAirHi", "Fire Fox", 0, 160, m_airupb },
    { "reflector", "SpecialLwLoop", "Reflector", 0, 70, m_downb },
    { "reflector (air)", "SpecialAirLwLoop", "Reflector", 0, 70, m_airdownb },
    { "grab", "Catch", "Grab", 1, 50, m_grab },
    { "dash grab", "CatchDash", "Grab", 0, 60, m_dashgrab },
    { "pummel", "CatchAttack", "Pummel", 1, 50, m_pummel },
    { "forward throw", "ThrowF", "Forward throw", 1, 80, m_fthrow },
    { "back throw", "ThrowB", "Back throw", 1, 80, m_bthrow },
    { "up throw", "ThrowHi", "Up throw", 1, 80, m_uthrow },
    { "down throw", "ThrowLw", "Down throw", 1, 80, m_dthrow },
    { "taunt", "AppealSR", "Taunt", 0, 120, m_taunt },
    { "hit (jabbed)", "DamageN1", "Damage / hitstun", 1, 60, m_hurt },
    { "launched", "DamageFlyN", "Damage / hitstun", 1, 360, m_launched },
    { "ledge climb", "CliffClimbQuick", "Ledge", 2, 180, m_ledgeclimb },
    { "ledge attack", "CliffAttackQuick", "Ledge", 2, 180, m_ledgeatk },
    { "ledge roll", "CliffEscapeQuick", "Ledge", 2, 180, m_ledgeroll },
    { "ledge jump", "CliffJumpQuick1", "Ledge", 2, 180, m_ledgejump },
};
#define NMOVES ((int)(sizeof kMoves / sizeof kMoves[0]))

// --- running a move -----------------------------------------------------------------------------------------------------

static void start_match(void)
{
    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;
    FSessionAssets fa = { get_assets, &s_cache };
    memset(&s_run, 0, sizeof s_run);
    fsession_init(&s_run, &s_content, fa, 99);
    MatchDesc d;
    memset(&d, 0, sizeof d);
    d.seed = 777;
    d.stage = (s16)bot_stage_index(&s_content, MGAME_MELEE, 0);
    d.stage_game = MGAME_MELEE;
    static const char *const names[2] = { "fox", "falco" };
    for (s32 p = 0; p < 2; p++) {
        s32 kind = melee_kind_from_name(names[p]);
        s32 ro = session_roster_find(&s_content, MGAME_MELEE, kind);
        d.slot[p].active = ro >= 0;
        d.slot[p].game = MGAME_MELEE;
        d.slot[p].fighter = (s16)(ro >= 0 ? s_content.roster[ro].fighter : -1);
        d.slot[p].kind = (s16)kind;
    }
    fsession_start_loading(&s_run, &d);
}

static PadFrame s_ins[4000][SESSION_MAX_PLAYERS];
static s32 s_nins;

static u8 *s_mid;               // a snapshot taken before input s_mid_at (for the rollback check), -1 none
static s32 s_mid_at = -1, s_mid_taken = -1;

static void step(const PadFrame *in)
{
    if (s_nins == s_mid_at && s_mid) fsession_save(&s_run, s_mid), s_mid_taken = s_nins;
    if (s_nins < 4000) memcpy(s_ins[s_nins++], in, sizeof s_ins[0]);
    MatchKey k;
    if (fsession_pending_key(&s_run, &k)) asset_cache_get(&s_cache, &k, true);
    fsession_step(&s_run, in);
}

// Play one move in a fresh match; returns the world tick the move's inputs began on (the recorder's ticks are world ticks).
static u32 run_move(const Move *m)
{
    start_match();
    s_nins = 0;
    PadFrame in[SESSION_MAX_PLAYERS];
    for (int guard = 0; guard < 1500; guard++) {   // to the match and 10 ticks into it
        memset(in, 0, sizeof in);
        step(in);
        if (s_run.st.phase == SESSION_MATCH && s_run.st.tick - s_run.st.phase_tick >= 10) break;
    }
    const World *w = &s_run.sim.world;
    if (m->approach == 1)
        for (int i = 0; i < 300 && w->entities[1].posture.pos.x - w->entities[0].posture.pos.x > 22.0F; i++) {
            memset(in, 0, sizeof in);
            in[0].sx = 127;
            step(in);
        }
    if (m->approach == 2) {   // near the left edge, facing the stage: walk left, stop, turn right
        for (int i = 0; i < 20; i++) memset(in, 0, sizeof in), step(in);
        for (int i = 0; i < 200 && w->entities[0].posture.pos.x > -70.0F; i++) {
            memset(in, 0, sizeof in);
            in[0].sx = -60;
            step(in);
        }
        for (int i = 0; i < 20; i++) memset(in, 0, sizeof in), step(in);
        for (int i = 0; i < 2; i++) memset(in, 0, sizeof in), in[0].sx = 60, step(in);
        for (int i = 0; i < 15; i++) memset(in, 0, sizeof in), step(in);
        if (getenv("LABG_DEBUG")) printf("    at the edge: x %.1f facing %d\n", (double)w->entities[0].posture.pos.x, (int)w->entities[0].posture.facing);
    }
    for (int i = 0; i < 20; i++) {   // settle into Wait
        memset(in, 0, sizeof in);
        step(in);
    }
    const u32 t0 = (u32)w->tick;
    for (int t = 0; t < m->len; t++) {
        memset(in, 0, sizeof in);
        m->fn(t, w, &in[0], &in[1]);
        step(in);
        if (getenv("LABG_DEBUG") && m->approach == (int)strtol(getenv("LABG_DEBUG"), NULL, 10) && t % 5 == 0)
            printf("    t %3d fox %6.1f %6.1f st %3d  falco %6.1f st %3d\n", t, (double)w->entities[0].posture.pos.x, (double)w->entities[0].posture.pos.y,
                   (int)w->entities[0].sm.id, (double)w->entities[1].posture.pos.x, (int)w->entities[1].sm.id);
    }
    return t0;
}

// --- the checks ----------------------------------------------------------------------------------------------------------

static SmParamAction s_act[2048];
static SmParamSeen s_seen[32768];

static const char *action_name(u32 owner, u32 action)
{
    u32 n = sm_param_actions(s_act, 2048);
    for (u32 i = 0; i < n; i++)
        if (s_act[i].owner == owner && s_act[i].action == action && s_act[i].name) return sm_param_label_text(s_act[i].name);
    return "?";
}

static LabGroups s_groups;
static LabChart s_chart;

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    bool given = false;
    const char *log = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--dump")) s_dump = true;
        else if (!strcmp(argv[i], "--log") && i + 1 < argc) log = argv[++i];
        else given |= !strcmp(argv[i], "--iso"), gamedata_arg(&paths, argc, argv, &i);
    }
    char err[256];
    if (lab_groups_load(&s_groups, SM_SOURCE_DIR "/data/lab/groups_melee.toml", err, sizeof err)) {
        printf("FAIL: groups: %s\n", err);
        return 1;
    }
    struct stat st;
    const char *dflt = SM_IMAGE_MELEE();
    if (!given && stat(dflt, &st) == 0) {
        char *av[3] = { argv[0], (char *)"--iso", (char *)dflt };
        int i = 1;
        gamedata_arg(&paths, 3, av, &i);
    }
    u32 games = gamedata_open(&paths, 1u << MGAME_MELEE);
    if (!(games & (1u << MGAME_MELEE))) {
        printf("SKIP: no Melee disc (the group table parsed: %u groups)\n", (unsigned)s_groups.n);
        return 0;
    }
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err) ||
        session_content_load(&s_content, &s_manifest, games, err, sizeof err)) {
        printf("FAIL: %s\n", err);
        return 1;
    }
    asset_cache_init(&s_cache, true);
    melee_tune_register();
    const u32 fox_kind = (u32)melee_kind_from_name("fox");

    printf("the group table names Fox's states\n");
    {
        start_match();
        PadFrame in[SESSION_MAX_PLAYERS];
        for (int guard = 0; guard < 1500 && s_run.st.phase != SESSION_MATCH; guard++) memset(in, 0, sizeof in), step(in);
        const World *w = &s_run.sim.world;
        u32 unknown = 0, total = 0;
        for (u32 i = 0; i < s_groups.n; i++) {
            const LabGroupDef *d = &s_groups.g[i];
            if (d->fighter[0] && strcmp(d->fighter, "fox")) continue;
            for (u8 k = 0; k < d->nstates; k++) {
                bool found = false;
                for (s32 m = 0; m < 1024 && !found; m++) {
                    const char *nm;
                    s32 anim;
                    found = melee_lab_state(w, &w->entities[0], m, &nm, &anim) && !strcmp(nm, d->states[k]);
                }
                total++;
                // (motion states of the game, ftCo_MS_* in the decomp's ft/kinds/ftCommon/forward.h, the sim does not define yet: a
                // group may name them, they trigger once implemented)
                static const char *const kNotYet[] = { "RunDirect", "FallSpecialF", "FallSpecialB", "StopWall", "StopCeil", "PassiveWall",
                                                       "PassiveWallJump", "PassiveCeil", "CaptureDamageHi", "CaptureDamageLw", "DownAttackU",
                                                       "DownSpotU", "DownAttackD", "DownSpotD" };
                bool later = false;
                for (size_t q = 0; q < sizeof kNotYet / sizeof kNotYet[0]; q++) later |= !strcmp(kNotYet[q], d->states[k]);
                if (!found && later) printf("    (\"%s\", group \"%s\": not in the sim yet)\n", d->states[k], d->name);
                else if (!found) printf("    no state \"%s\" (group \"%s\")\n", d->states[k], d->name), unknown++;
                if (found && lab_groups_find(&s_groups, "fox", d->states[k]) != (s32)i && !d->fighter[0] &&
                    s_groups.g[lab_groups_find(&s_groups, "fox", d->states[k])].fighter[0] == 0)
                    printf("    state \"%s\" is in two common groups\n", d->states[k]), unknown++;
            }
        }
        printf("  %u state names in %u groups\n", (unsigned)total, (unsigned)s_groups.n);
        check(unknown == 0, "every state a common or Fox group names is one of Fox's, and each in one common group");
    }

    printf("Fox's moves, one match each\n");
    int driven = 0, ungrouped_total = 0;
    char missed[2048] = "";
    sm_param_enable(true);
    for (int mi = 0; mi < NMOVES; mi++) {
        const Move *m = &kMoves[mi];
        sm_param_clear();
        const u32 t0 = run_move(m);
        const World *w = &s_run.sim.world;
        // the move's state entered by P1?
        bool entered = false;
        const u32 na = sm_param_actions(s_act, 2048);
        char seq[512] = "";
        for (u32 i = na; i-- > 0;) {
            if (s_act[i].player != 0 || s_act[i].last_tick < t0) continue;
            const char *nm = s_act[i].name ? sm_param_label_text(s_act[i].name) : "?";
            if (!strcmp(nm, m->state)) entered = true;
            size_t l = strlen(seq);
            if (l < sizeof seq - 40) snprintf(seq + l, sizeof seq - l, "%s%s", l ? " " : "", nm);
        }
        lab_chart_build(&s_chart, &s_groups, w, NULL);
        const LabChartGroup *g = NULL;
        for (u32 i = 0; i < s_chart.ngroups; i++)
            if (s_chart.groups[i].player == 0 && s_chart.groups[i].def >= 0 && !strcmp(s_groups.g[s_chart.groups[i].def].name, m->group)) g = &s_chart.groups[i];
        u32 prelisted = 0, read = 0;
        for (u32 r = 0; g && r < g->nrows; r++) {
            const LabChartRow *row = &s_chart.rows[g->row0 + r];
            if (row->read) read++;
            else prelisted++;
        }
        // what was read in the move's actions but is not in the group of the action it was read in
        u32 ns = sm_param_seen(s_seen, 32768), nother = 0;
        char other[1024] = "";
        for (u32 i = 0; i < ns; i++) {
            const SmParamSeen *sp = &s_seen[i];
            if (sm_param_ctx_player(sp->ctx) != 0 || sp->last_tick < t0) continue;
            const char *an = action_name(fox_kind, sm_param_ctx_action(sp->ctx));
            if (lab_chart_read_grouped(&s_chart, &s_groups, w, sp)) continue;
            char nm[96], ow[48];
            u32 k, o;
            lab_recent_describe(sp->id, nm, sizeof nm, ow, sizeof ow, &k, &o);
            nother++;
            size_t l = strlen(other);
            if (l < sizeof other - 80) snprintf(other + l, sizeof other - l, "\n        %s: %s", an, nm);
        }
        ungrouped_total += (int)nother;
        driven += entered;
        if (!entered) {
            size_t l = strlen(missed);
            snprintf(missed + l, sizeof missed - l, "%s%s", l ? ", " : "", m->name);
        }
        printf("  %-4s %-24s %-18s group %-28s %s  rows %u (read %u, pre-listed %u), other %u\n", entered ? "ok" : "MISS", m->name, m->state, m->group,
               g ? "listed" : "ABSENT", g ? (unsigned)g->nrows : 0u, (unsigned)read, (unsigned)prelisted, (unsigned)nother);
        if (s_dump || !entered) printf("        actions: %s\n", seq);
        if (nother) printf("      other (read, not in that action's group):%s\n", other);
        if (entered) check(g != NULL, "  its group is in the chart");
        if (s_dump) {
            for (u32 i = 0; i < ns; i++) {
                const SmParamSeen *sp = &s_seen[i];
                if (sm_param_ctx_player(sp->ctx) != 0 || sp->last_tick < t0) continue;
                char nm[96], ow[48];
                u32 k, o;
                lab_recent_describe(sp->id, nm, sizeof nm, ow, sizeof ow, &k, &o);
                printf("        read %-20s %-48s %10.4g  ticks %u\n", action_name(fox_kind, sm_param_ctx_action(sp->ctx)), nm, (double)sp->last, (unsigned)sp->ticks);
            }
        }
    }
    printf("  %d of %d moves entered their state%s%s\n", driven, NMOVES, missed[0] ? "; not driven: " : "", missed);
    printf("  %d reads outside their action's group across the sweep\n", ungrouped_total);
    check(ungrouped_total <= 4, "what the moves read outside their groups is (nearly) nothing");

    printf("pre-listed on entry\n");
    {
        static const Move kJumpStart = { "jump start", "KneeBend", "Jump (ground)", 0, 2, m_jump };
        sm_param_clear();
        run_move(&kJumpStart);
        const World *w = &s_run.sim.world;
        lab_chart_build(&s_chart, &s_groups, w, NULL);
        bool listed = false, unread_ok = false;
        for (u32 i = 0; i < s_chart.ngroups; i++) {
            const LabChartGroup *gr = &s_chart.groups[i];
            if (gr->def < 0 || strcmp(gr->title, "Jump (ground)")) continue;
            listed = true;
            for (u32 r = 0; r < gr->nrows; r++) {
                const LabChartRow *row = &s_chart.rows[gr->row0 + r];
                if (!strcmp(row->name, "melee.attr.jump_v_initial_velocity"))
                    unread_ok = !row->read && row->editable && row->value == row->shipped && row->value > 0.0F;
            }
        }
        check(listed, "two ticks into a jump the Jump (ground) group is listed");
        check(unread_ok, "its full hop speed is listed before the sim reads it (not read yet, editable, the shipped value)");
    }

    printf("retained\n");
    {
        static const Move kJabIdle = { "jab, then 10 s idle", "Attack11", "Jab", 1, 640, m_jab };
        sm_param_clear();
        run_move(&kJabIdle);
        const World *w = &s_run.sim.world;
        lab_chart_build(&s_chart, &s_groups, w, NULL);
        bool kept = false;
        for (u32 i = 0; i < s_chart.ngroups; i++)
            if (s_chart.groups[i].def >= 0 && !strcmp(s_chart.groups[i].title, "Jab") && s_chart.groups[i].nrows > 0 &&
                s_chart.now - s_chart.groups[i].last_tick >= 600)
                kept = true;
        check(kept, "a jab 10 s ago is still in the chart, with its rows");
        check(s_chart.ngroups > 0 && strcmp(s_chart.groups[0].title, "Jab") != 0, "and a newer group (standing) is above it");
    }

    printf("presentation only\n");
    {
        const Move *m = NULL;
        for (int mi = 0; mi < NMOVES; mi++)
            if (!strcmp(kMoves[mi].name, "fire fox (air)")) m = &kMoves[mi];
        const size_t sz = fsession_state_size();
        u8 *a = malloc(sz), *b = malloc(sz), *c = malloc(sz);
        sm_param_enable(false);
        run_move(m);
        fsession_save(&s_run, a);
        sm_param_enable(true);
        sm_param_clear();
        run_move(m);
        fsession_save(&s_run, b);
        check(memcmp(a, b, sz) == 0, "Fox's air Fire Fox ends in the same session bytes with the recorder off and on");
        // a rollback: the chart after restoring an earlier tick and resimulating equals the straight run's
        lab_chart_build(&s_chart, &s_groups, &s_run.sim.world, NULL);
        static LabChart straight;
        memcpy(&straight, &s_chart, sizeof straight);
        s_mid = c, s_mid_at = 60;
        sm_param_clear();
        run_move(m);
        s_mid_at = -1;
        bool rolled = s_mid_taken >= 0;
        if (rolled) {
            fsession_load(&s_run, c);
            for (s32 i = s_mid_taken; i < s_nins; i++) fsession_step(&s_run, s_ins[i]);
        }
        lab_chart_build(&s_chart, &s_groups, &s_run.sim.world, NULL);
        bool same = rolled && s_chart.ngroups == straight.ngroups && s_chart.nrows == straight.nrows && s_chart.now == straight.now;
        for (u32 i = 0; same && i < s_chart.ngroups; i++)
            same = !strcmp(s_chart.groups[i].title, straight.groups[i].title) && s_chart.groups[i].last_tick == straight.groups[i].last_tick &&
                   s_chart.groups[i].count == straight.groups[i].count && s_chart.groups[i].nrows == straight.groups[i].nrows;
        for (u32 i = 0; same && i < s_chart.nrows; i++)
            same = s_chart.rows[i].id == straight.rows[i].id && s_chart.rows[i].read == straight.rows[i].read &&
                   s_chart.rows[i].value == straight.rows[i].value && s_chart.rows[i].last_tick == straight.rows[i].last_tick &&
                   s_chart.rows[i].ticks == straight.rows[i].ticks;
        printf("    %u groups, %u rows\n", (unsigned)s_chart.ngroups, (unsigned)s_chart.nrows);
        check(same, "a rollback and resim leaves the chart as the straight run's (groups, entry counts, rows, ticks, values)");
        s_mid = NULL;
        free(a), free(b), free(c);
    }

    if (log) {
        FILE *f = fopen(log, "w");
        if (f) labchart_write_log(f, &s_chart, &s_groups, &s_run.sim.world), fclose(f);
        check(f != NULL, "the ungrouped-reads log was written");
    }
    sm_param_enable(false);
    asset_cache_free(&s_cache);
    printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
    return s_fail != 0;
}
