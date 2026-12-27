// frontend_brawlrules — Brawl's mechanic rules (research/rules/knobs.md; the rule.* entries of sm_params.def) moved by a param pack.
// Part 1 needs no game data; the rest SKIPs without the Brawl files (matches through the frontend session, Fox and Marth on the first
// stage, inputs scripted from what the match shows each tick).
//
//   frontend_brawlrules [--brawl-iso DIR]
//
//   1. the registry: every rule is named "rule.*", its default is its sentinel, a pack names a rule's owner by the game ("@brawl"),
//      writes back to the same text, and data/packs/pm_lite.toml parses with every entry known (Brawl's rules and Brawl fighters'
//      own numbers: research/rules/pm_lite_fighters; frontend_pmlcheck checks what those do);
//   2. the default is Brawl's own: each scenario played with no pack and with a pack that sets every rule to its sentinel gives the
//      same World bytes (the rules registered, read and answered "the game's own");
//   3. each moved rule does what it says: an L-cancelled aerial landing's lag is halved (rule.lcancel.window); rule.landing.lag_mul
//      scales it; rule.trip.chance 0 never trips over many
//      seeds of dash dancing that trip under Brawl's chance; rule.airdodge.mode 2 makes a jump-cancelled air dodge into the floor
//      a wavedash (a Landing_Fall_Special and a slide); rule.shield.drop_frames sets Guard_Off's length; rule.shield.stun_mode 2
//      gives Melee's (longer) shieldstun; rule.hitstun.cancel_* replace the cancel counters; the IC-backed rules (tech window, ledge
//      frames) answer the IC read, and a direct IC entry beats them;
//      part 2: Brawl's own meteor cancel (Ganondorf's down air on a Fox held off the stage: a buffered jump comes out when the
//      25-frame delay runs out and stops the launch; a press too soon after another is refused) and its rules (start, lockout,
//      angles); rule.ledge.occupancy keeps a ledge roll's ledge taken until half way; rule.traction.mul shortens a run's slide;
//      rule.jump.dash_momentum_mul takes the run's speed out of a jump; the dash and powershield windows answer their IC reads;
//      rule.physics.takeoff_gravity 0 makes a ground jump's first rise its full speed (with and without the delay); rule.physics.delay 0 (no physics delay): Fox's jump leaves the ground on its first tick by its speed less a frame of gravity,
//      his aerial jump and Kirby's multi-jump move on theirs, the fast fall acts a tick sooner and drops that tick's drift, and the
//      directional air dodge (rule.airdodge.mode 2) moves on its first tick; a wavedash still lands; a resim is byte-identical;
//      the drag: rule.jump.keep_speed, rule.friction.recheck and rule.dash.keep_speed at -1 and 0 are Brawl's bytes, at 1 Fox's short
//      hop nair out of a run goes further / leaves slower, his dash let go and his run brake (with a 1.9 dash start) slide further; a
//      resim is byte-identical;
//   4. pm_lite.toml as a room plays it: a second machine receives it from the host by its hash and plays the same match to the
//      same bytes; a restore and resim from mid-match is byte-identical;
//   5. the player's input options (SmInputOpts, research/ui/controls_plan.md §4.3; they left the packs): the buffer (a jump pressed
//      in an aerial's landing comes out when it ends only while the press is within the option's frames: buffer 1 drops it,
//      each frame more takes a press one frame earlier, the default is Brawl's log, a press 10 frames back; a room's forced
//      buffer reaches it), and tap jump (off: the stick never jumps from the ground, out of shield or in the air, the jump
//      button still does; at the default the World bytes are the same as with no options); under a pack whose [controls] take
//      the buffer over (research/ui/controls_plan.md §4.3.1) the buffer is the player's BUFFER IN A PACK: no buffer at its
//      default (for both fighters), the game's own, or N frames, the room's forced buffer still winning; pm_lite takes it over.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "bot.h"
#include "brawl_damage.h"
#include "brawl_fighters.h"
#include "brawl_game.h"
#include "fsession.h"
#include "gamedata.h"
#include "packlib.h"
#include "sm_cache.h"
#include "sm_pack.h"
#include "sm_param.h"

static int s_fail;

static void check(bool ok, const char *what)
{
    printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) s_fail++;
}

// --- 1. the registry (no game data) -----------------------------------------------------------------------------------------------

static void registry(void)
{
    printf("the registry\n");
    u32 n = 0;
    bool sentinel = true, named = true;
    for (u32 sym = 1; sym < SM_P_COUNT; sym++) {
        if (!sm_param_is_rule(sym)) continue;
        const SmParamDef *d = &kSmParams[sym];
        n++;
        // a mode's sentinel is 0, a multiplier's 1, everything else's -1
        const bool mode = strstr(d->name, "mode") != NULL,
                   mul = (strstr(d->name, "_mul") != NULL || strstr(d->name, ".mul") != NULL) && strcmp(d->name, "rule.lcancel.lag_mul");
        sentinel &= mode ? d->def == 0.0F : mul ? d->def == 1.0F : d->def == SM_RULE_NATIVE;
        named &= d->when == SM_PW_LIVE && d->def >= d->min && d->def <= d->max;
    }
    printf("  (%u rules)\n", (unsigned)n);
    check(n >= 15, "the rules are registered");
    check(sentinel, "every rule's default is its sentinel (the game's own)");
    check(named, "every rule is live and its default inside its range");
    const char *text = "version = 1\nname = \"r\"\n[values]\n\"rule.lcancel.window@brawl\" = 7\n\"rule.trip.chance\" = 0\n\"rule.tech.window@melee\" = 3\n";
    SmPack pk, pk2;
    char err[160], out[600];
    int rc = sm_pack_parse(&pk, text, strlen(text), err, sizeof err);
    check(rc == 0 && pk.n == 3 && pk.skipped == 0, "a pack names rules by game");
    f32 v = 0.0F;
    check(sm_pack_find(&pk, SM_P_RULE_LCANCEL_WINDOW, SM_PARAM_GAME_BRAWL, &v) && v == 7.0F, "\"@brawl\" is Brawl's owner");
    check(!sm_pack_find(&pk, SM_P_RULE_LCANCEL_WINDOW, SM_PARAM_GAME_MELEE, &v), "and not Melee's");
    check(sm_pack_find(&pk, SM_P_RULE_TRIP_CHANCE, SM_PARAM_GAME_SM4SH, &v) && v == 0.0F, "no owner: every game");
    size_t len = sm_pack_write(&pk, out, sizeof out);
    check(len < sizeof out && strstr(out, "rule.tech.window@melee") && sm_pack_parse(&pk2, out, len, err, sizeof err) == 0 &&
              sm_pack_hash(&pk2) == sm_pack_hash(&pk),
          "the pack writes back with the game's name and the same hash");
    const char *bad = "version = 1\n[values]\n\"rule.trip.chance@zelda\" = 0\n";
    check(sm_pack_parse(&pk2, bad, strlen(bad), err, sizeof err) != 0, "an owner that is no game is refused");
    sm_pack_free(&pk);
    sm_pack_free(&pk2);
    FILE *f = fopen(SM_SOURCE_DIR "/data/packs/pm_lite.toml", "rb");
    static char buf[SM_PACK_MAX_FILE];
    size_t nb = f ? fread(buf, 1, sizeof buf - 1, f) : 0;
    if (f) fclose(f);
    rc = sm_pack_parse(&pk, buf, nb, err, sizeof err);
    check(f && rc == 0 && pk.n >= 15 && pk.skipped == 0 && pk.clamped == 0, "pm_lite.toml parses, every entry known and in range");
    // Brawl's rules, and the fighters' own numbers (research/rules/pm_lite_fighters: attributes and motion timing, each owned by a fighter)
    bool brawl_only = true;
    for (u32 i = 0; i < pk.n; i++) {
        const u32 space = pk.e[i].sym >> SM_PK_SHIFT;
        const bool fighter_key = (space == SM_PK_BRAWL_IC_F || space == SM_PK_BRAWL_IC_I || space == SM_PK_BRAWL_MOVE || space == SM_PK_BRAWL_TIME) &&
                                 pk.e[i].owner != SM_PARAM_OWNER_ALL && pk.e[i].owner != SM_PARAM_COMMON;
        brawl_only &= (sm_param_is_rule(pk.e[i].sym) && pk.e[i].owner == SM_PARAM_GAME_BRAWL) || fighter_key;
    }
    check(brawl_only, "pm_lite.toml moves Brawl's rules and Brawl fighters' own numbers only");
    sm_pack_free(&pk);
}

// --- 2.. the matches --------------------------------------------------------------------------------------------------------------

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static FSession s_run;
static u32 s_fox, s_marth, s_ganon, s_kirby, s_p0, s_p1;   // (s_p0 / s_p1: port 0's / 1's fighter, Fox / Marth unless a scenario says otherwise)

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

static const Entity *find_kind(const World *w, u32 kind)
{
    for (s32 i = 0; i < w->nentities; i++) {
        u32 k;
        const char *nm;
        if (brawl_tune_fighter(w, &w->entities[i], &k, &nm) && k == kind) return &w->entities[i];
    }
    return NULL;
}

enum { SCN_LCANCEL, SCN_TRIP, SCN_WAVEDASH, SCN_SHIELD_DROP, SCN_SHIELD_STUN, SCN_HIT, SCN_MIX, SCN_DI, SCN_LEDGE, SCN_METEOR, SCN_OCC, SCN_SLIDE,
       SCN_TAPJUMP, SCN_SPOTDODGE, SCN_NODELAY, SCN_N };
static const s32 kTicks[SCN_N] = { 160, 640, 120, 110, 260, 260, 300, 400, 400, 170, 260, 130, 110, 110, 110 };
// SCN_TAPJUMP's params: the stick up from standing, the jump button from standing, the stick up while shielding, a full jump by
// the button then the stick up in the air, the same with the button for the second jump, an up smash. SCN_LEDGE's param 1: the
// stick flicked up 20 ticks into Cliff_Wait
// (TJ_USMASH: the stick flicked up with A on the same tick, from standing)
enum { TJ_STICK, TJ_BUTTON, TJ_SHIELD, TJ_AIR_STICK, TJ_AIR_BUTTON, TJ_USMASH, TJ_N };
// Fox's (port 0's) input options for the next run (zero: the game's own)
static SmInputOpts s_fox_opts;

typedef struct Out {
    u64 sum;                 // sim_checksum at the end
    s32 land_air;            // ticks in Landing_Attack_Air (the first one)
    bool lcancel_seen;       // Fox entered Landing_Attack_Air
    bool jumped_after;       // a Jump_Squat came within 12 ticks of that landing's end
    s32 trips;               // entries into the slips (0x89..0x8C)
    s32 guard_off;           // ticks in Guard_Off (the first one)
    s32 guard_damage;        // ticks in Guard_Damage (the first one)
    s32 stun;                // RA-Basic 5 on its first tick (the shieldstun frames)
    s32 first_trip;          // match tick of the first slip (-1 none)
    bool lff_seen;           // Landing_Fall_Special after an air dodge
    bool dodge_seen;         // Escape_Air
    f32 slide;               // x moved from the dodge to 40 ticks after it
    s32 cancel_aerial, cancel_dodge;   // RA-Basic 6 / 7 on the first damage tick (-999: never hit)
    s32 ic23052, ic23050, ic23051;     // IC reads at the end
    bool air_hit;            // Fox was hit into Damage_Air in the air
    f32 launch[2];           // his damage energy's speed on the second tick of it
    bool caught;             // Fox caught the ledge
    s32 ledge_intangible;    // his intangible frames on the first Cliff_Wait tick
    bool resim_ok;
    // part 2: the meteor cancel (Ganondorf's down air on Fox, both held in place off the stage until it hits)
    bool meteor_hit;         // Fox went into Damage_Fly
    s32 meteor_dt;           // ticks from the first Damage_Fly tick out of hitlag to his Jump_Aerial (-1: none)
    f32 meteor_vy;           // the damage energy's y speed on that Jump_Aerial tick
    s32 ic22001;
    // ledge occupancy (Fox rolls up from the ledge; Marth is dropped onto the same ledge a few ticks into the roll)
    bool climbed;
    s32 marth_catch_dt;      // ticks from Fox's Cliff_Escape to Marth's catch (-1: none)
    s32 ic23031, ic23032, ic23078;
    f32 slide2;              // (the run) x travelled from the release to the stop
    f32 jump_vx;             // (the run's jump) x travelled in the air
    bool hop_landed, hop_nair;   // (the run's short hop) it landed; the neutral air was pressed in the air
    f32 hop_x;               // its x from the press to the landing
    // tap jump
    bool squat;              // a Jump_Squat from match tick 30 on
    bool aerial;             // a Jump_Aerial (the second jump)
    bool guarded;            // Guard held (the out-of-shield case)
    s32 first_act;           // the first status entered from match tick 30 on that is not Wait (-1: none)
    s32 ledge_next;          // (SCN_LEDGE param 1) the status Cliff_Wait left for (-1: none)
    // the spot dodge (the buffer)
    bool jabbed;             // an Attack (the jab) after the spot dodge began
    s32 escape;              // ticks from the spot dodge's first tick to the jab (-1: none)
    // the physics delay (SCN_NODELAY): on the first tick of each, Fox's move (dx, dy) and his energies' speed then (the gravity
    // energy's y; the air dodge's stop energy x). *_seen: the status (or the fast fall) came
    bool nd_jump_seen, nd_air_seen, nd_ff_seen, nd_ad_seen;
    f32 nd_jump_dy, nd_jump_v, nd_air_dy, nd_air_v, nd_ff_dy, nd_ff_dx, nd_ff_v, nd_ad_dx, nd_ad_v;
    s32 nd_ff_dt;            // ticks from the stick's flick down to the fast fall's first move
} Out;

typedef struct Ctl {
    s32 land_start, land_end, prev_status, dodge_t;
    f32 dodge_x;
    bool hopped, attacked, buffered, gd_done, moved;
    s32 air_hit_t;
    s32 t0, climb_t, wait_t;
    bool p1_dair;
    f32 catch_x, catch_y, x60;
    f32 side;   // (SCN_TRIP) -1 when Fox started on the right (Brawl's start draw, brawl_game.c start_point): the dance mirrored
    f32 px, py, pg;   // (SCN_NODELAY) Fox's position and gravity speed as the last tick left them
    s32 nd_jump_t, nd_air_t, nd_ff_t;
} Ctl;

static bool is_slip(s32 s) { return s >= 0x89 && s <= 0x8C; }

// Hold a fighter in place in the air: at (x, y), facing `lr`, every energy's speed 0.
static void pin(const Entity *c, f32 x, f32 y, s32 lr)
{
    Entity *e = (Entity *)c;
    BrawlExt *b = brawl_ext(e);
    e->posture.pos.x = x, e->posture.pos.y = y, e->posture.facing = lr;
    for (int i = 0; i < BRAWL_KE_COUNT; i++) b->en[i].speed[0] = b->en[i].speed[1] = 0.0F;
}

// One tick's inputs for the scenario (from the match as it stands), and what it observed.
static void control(s32 scn, s32 param, World *w, s32 mt, PadFrame in[2], Ctl *c, Out *o)
{
    const Entity *fx = find_kind(w, s_p0), *mr = find_kind(w, s_p1);
    if (!fx || !mr) return;
    const BrawlExt *x = brawl_cext(fx);
    const s32 st = x->status;
    const bool entered = st != c->prev_status;
    // observations
    if (st == BST_LANDING_ATTACK_AIR) {
        o->lcancel_seen = true;
        if (c->land_start < 0) c->land_start = mt;
    } else if (c->land_start >= 0 && c->land_end < 0) {
        c->land_end = mt;
        o->land_air = c->land_end - c->land_start;
    }
    if (c->land_end >= 0 && st == BST_JUMP_SQUAT && mt - c->land_end <= 12) o->jumped_after = true;
    if (entered && is_slip(st) && o->trips++ == 0) o->first_trip = mt;
    if (scn == SCN_SPOTDODGE && c->t0 < 0 && st == BST_ESCAPE) c->t0 = mt;
    if (scn == SCN_SPOTDODGE && c->t0 >= 0 && st == 0x24 && !o->jabbed) o->jabbed = true, o->escape = mt - c->t0;
    if (scn == SCN_TAPJUMP && mt >= 30) {
        if (st == BST_JUMP_SQUAT) o->squat = true;
        if (st == BST_JUMP_AERIAL) o->aerial = true;
        if (st == BST_GUARD) o->guarded = true;
        if (o->first_act < 0 && st != 0) o->first_act = st;
    }
    if (st == 0x1C) o->guard_off++;
    if (st == 0x1D && !c->gd_done) {
        if (o->guard_damage++ == 0) o->stun = x->ra_int[5];
    } else if (o->guard_damage > 0) {
        c->gd_done = true;
    }
    if (st == BST_ESCAPE_AIR) o->dodge_seen = true;
    if (st == BST_LANDING_FALL_SPECIAL && c->dodge_t >= 0) o->lff_seen = true;
    if (c->dodge_t >= 0 && mt == c->dodge_t + 40) o->slide = fx->posture.pos.x - c->dodge_x;
    if (scn == SCN_NODELAY) {
        const f32 dx = fx->posture.pos.x - c->px, dy = fx->posture.pos.y - c->py, g = x->en[BRAWL_KE_GRAVITY].speed[1];
        if (entered && st == BST_JUMP && !o->nd_jump_seen) o->nd_jump_seen = true, o->nd_jump_dy = dy, o->nd_jump_v = g, c->nd_jump_t = mt;
        if (entered && (st == BST_JUMP_AERIAL || st == 0x0D) && !o->nd_air_seen) o->nd_air_seen = true, o->nd_air_dy = dy, o->nd_air_v = g, c->nd_air_t = mt;
        if (!entered && o->nd_air_seen && !o->nd_ff_seen && g < c->pg - 0.5F)
            o->nd_ff_seen = true, o->nd_ff_dy = dy, o->nd_ff_dx = dx, o->nd_ff_v = g, o->nd_ff_dt = mt - c->nd_ff_t;
        if (entered && st == BST_ESCAPE_AIR && !o->nd_ad_seen) o->nd_ad_seen = true, o->nd_ad_dx = dx, o->nd_ad_v = x->en[BRAWL_KE_STOP].speed[0];
        c->px = fx->posture.pos.x, c->py = fx->posture.pos.y, c->pg = g;
    }
    if (o->cancel_aerial == -999 && st >= 0x43 && st <= 0x46) o->cancel_aerial = x->ra_int[6], o->cancel_dodge = x->ra_int[7];
    // the launch two ticks after the hitlag ends (the reaction's first frames run then: DI turns it on its first)
    if (st == BST_DAMAGE_AIR && fx->situation == SM_AIR && c->air_hit_t < 0 && fx->fighter.hitlag == 0) c->air_hit_t = mt;
    if (c->air_hit_t >= 0 && mt == c->air_hit_t + 2 && !o->air_hit && st == BST_DAMAGE_AIR)
        o->air_hit = true, o->launch[0] = x->en[BRAWL_KE_DAMAGE].speed[0], o->launch[1] = x->en[BRAWL_KE_DAMAGE].speed[1];
    if (st == 0x75 && !o->caught) o->caught = true, o->ledge_intangible = fx->hit.body.intangible;
    c->prev_status = st;

    // Marth: stands, or (the shield and hit scenarios) walks up to Fox and jabs every 14 ticks
    if ((scn == SCN_SHIELD_STUN || scn == SCN_HIT || scn == SCN_MIX || scn == SCN_DI) && mt >= 40) {
        f32 dx = fx->posture.pos.x - mr->posture.pos.x;
        if ((dx < 0.0F ? -dx : dx) > 14.0F) in[1].sx = dx > 0.0F ? 127 : -127;
        else if (scn == SCN_SHIELD_STUN && mt % 40 == 0) in[1].cx = dx > 0.0F ? 127 : -127;   // (a forward smash: a hit strong enough that the formulas differ)
        else if (scn != SCN_SHIELD_STUN && mt % (scn == SCN_DI ? 4 : 14) == 0) in[1].buttons = PAD_A;
    }
    // Fox
    switch (scn) {
    case SCN_LCANCEL: case SCN_MIX:
        if (mt == 30 && !c->hopped) in[0].buttons = PAD_X, c->hopped = true;   // a short hop (released at once)
        if (st == BST_JUMP && !c->attacked) in[0].buttons = PAD_A, c->attacked = true;   // a neutral air at once
        if (st == BST_ATTACK_AIR && (param & 1) && mt % 2 == 0) in[0].buttons |= PAD_L;   // L tapped every other tick while it lasts
        // param >> 1: press jump that many ticks into the landing (the buffer test), once
        if (st == BST_LANDING_ATTACK_AIR && (param >> 1) > 0 && !c->buffered && mt - c->land_start == (param >> 1)) in[0].buttons |= PAD_X, c->buffered = true;
        if (scn == SCN_MIX && mt >= 120 && mt < 200) in[0].buttons |= PAD_L;   // then shields Marth's jabs
        if (scn == SCN_MIX && mt >= 230 && mt < 260 && (mt & 1) == 0 && c->dodge_t < 0 && st != BST_JUMP_SQUAT) in[0].buttons |= PAD_X;   // (a jump, pressed until one starts)
        if (scn == SCN_MIX && mt > 230 && st == BST_JUMP && c->dodge_t < 0) in[0].buttons |= PAD_L, in[0].sx = 127, in[0].sy = -127, c->dodge_t = mt, c->dodge_x = fx->posture.pos.x;
        break;
    case SCN_TRIP:   // dash dancing: the stick flips every 16 ticks
        if (mt == 30) c->side = fx->posture.pos.x > 0.0F ? -1.0F : 1.0F;
        if (mt >= 30) in[0].sx = (s8)((((mt / 16) & 1) ? 127.0F : -127.0F) * c->side);
        break;
    case SCN_WAVEDASH:   // a full jump, then on the jump's first tick an air dodge down and forward
        if (mt >= 30 && mt < 34) in[0].buttons = PAD_X;
        if (st == BST_JUMP && c->dodge_t < 0) in[0].buttons = PAD_L, in[0].sx = 127, in[0].sy = -127, c->dodge_t = mt, c->dodge_x = fx->posture.pos.x;
        break;
    case SCN_DI:   // short hops next to Marth's jabs, the stick held down (across the jab's launch): DI, if the rule lets it
        if (mr->posture.pos.x - fx->posture.pos.x < 16.0F && fx->situation == SM_GROUND && mt % 20 == 0) in[0].buttons = PAD_X;
        if (st == BST_DAMAGE_AIR) in[0].sx = (s8)(fx->posture.pos.x > mr->posture.pos.x ? -127 : 127), in[0].sy = 0;
        break;
    case SCN_LEDGE:   // run right off the stage; on the first airborne tick put Fox back above the edge, facing it, at rest: he falls onto the ledge
        if (!c->moved) in[0].sx = 127;
        if (!c->moved && mt > 40 && fx->situation == SM_AIR) {
            Entity *f = (Entity *)fx;
            BrawlExt *fe = brawl_ext(f);
            f->posture.pos.x += 6.0F;
            f->posture.pos.y += 4.0F;
            f->posture.facing = -1;
            for (int i = 0; i < BRAWL_KE_COUNT; i++) fe->en[i].speed[0] = fe->en[i].speed[1] = 0.0F;
            c->moved = true;
        }
        if (param == 1) {
            if (st == 0x75 && c->wait_t < 0) c->wait_t = mt;
            if (c->wait_t >= 0 && mt >= c->wait_t + 20 && mt < c->wait_t + 30) in[0].sy = 127;
            if (c->wait_t >= 0 && st != 0x75 && o->ledge_next < 0) o->ledge_next = st;
        }
        break;
    case SCN_SHIELD_DROP:
        if (mt >= 30 && mt < 60) in[0].buttons = PAD_L;
        break;
    case SCN_METEOR: {   // param: Fox's jump presses, (param & 0xFF) and (param >> 8) ticks after the launch's first frame out of hitlag (0: none)
        const bool hurt = st >= 0x42 && st <= 0x46;
        if (mt >= 30 && mt < 36) in[0].buttons = in[1].buttons = PAD_X;   // both full-jump
        if (!hurt && !o->meteor_hit && mr->situation == SM_AIR && fx->situation == SM_AIR) {
            if (!c->p1_dair) in[1].cy = -127, c->p1_dair = true;   // Ganondorf's down air, Fox held 12.4 below him and 1.8 in front until it hits
            pin(mr, -100.0F, 40.0F, -1);
            pin(fx, -101.8F, 27.6F, 1);
        }
        if (st == BST_DAMAGE_FLY) o->meteor_hit = true;
        // (the launch's first frame out of hitlag: the reaction's init has set the hitstun, LA-Basic 56)
        if (o->meteor_hit && c->t0 < 0 && st == BST_DAMAGE_FLY && x->la_int[BRAWL_LA_DAMAGE_REACTION_FRAME] > 0) c->t0 = mt;
        if (c->t0 >= 0) {
            s32 a = param & 0xFF, b = (param >> 8) & 0xFF;
            if ((a && mt == c->t0 + a) || (b && mt == c->t0 + b)) in[0].buttons = PAD_X;
            if (entered && st == BST_JUMP_AERIAL && o->meteor_dt < 0) o->meteor_dt = mt - c->t0, o->meteor_vy = x->en[BRAWL_KE_DAMAGE].speed[1];
        }
        break;
    }
    case SCN_OCC: {   // Fox catches the right ledge (as SCN_LEDGE) and rolls up; Marth, held high in the air, is dropped onto the ledge `param` ticks into the roll
        if (!c->moved) in[0].sx = 127;
        if (!c->moved && mt > 40 && fx->situation == SM_AIR) {
            Entity *f = (Entity *)fx;
            BrawlExt *fe = brawl_ext(f);
            f->posture.pos.x += 6.0F;
            f->posture.pos.y += 4.0F;
            f->posture.facing = -1;
            for (int i = 0; i < BRAWL_KE_COUNT; i++) fe->en[i].speed[0] = fe->en[i].speed[1] = 0.0F;
            c->catch_x = f->posture.pos.x, c->catch_y = f->posture.pos.y;
            c->moved = true;
        }
        if (st == 0x75 && c->wait_t < 0) c->wait_t = mt;
        if (c->wait_t >= 0 && mt == c->wait_t + 20) in[0].buttons = PAD_L;   // the ledge roll (Cliff_Escape)
        if (st == 0x78 && c->climb_t < 0) c->climb_t = mt, o->climbed = true;
        if (mt >= 30 && mt < 36) in[1].buttons = PAD_X;
        const s32 ms = brawl_cext(mr)->status;
        if (mr->situation == SM_AIR && (c->climb_t < 0 || mt < c->climb_t + param)) pin(mr, 40.0F, 60.0F, -1);
        else if (c->climb_t >= 0 && mt == c->climb_t + param) pin(mr, c->catch_x, c->catch_y, -1);
        if (c->climb_t >= 0 && o->marth_catch_dt < 0 && (ms == 0x74 || ms == 0x75)) o->marth_catch_dt = mt - c->climb_t;
        break;
    }
    case SCN_SLIDE:   // a run to the right; param 0: let go at 60 (the slide), 1: jump at 60 (the jump's x); 2: a dash let go after 6
                      // ticks (the slide from 36); 3: a short hop at 60 with a neutral air on its first tick (the x from 60 to the landing)
        if (mt >= 30 && mt < (param == 2 ? 36 : 60)) in[0].sx = 127;
        if (param == 1 && mt >= 60 && mt < 66) in[0].buttons = PAD_X;
        if (param == 3 && mt == 60) in[0].buttons = PAD_X;
        if (mt == (param == 2 ? 36 : 60)) c->x60 = fx->posture.pos.x;
        if ((param == 0 || param == 2) && mt == 110) o->slide2 = fx->posture.pos.x - c->x60;
        if (param == 1 && mt == 80) o->jump_vx = fx->posture.pos.x - c->x60;
        if (param == 3 && mt > 60) {
            if (fx->situation == SM_AIR && !c->attacked) in[0].buttons = PAD_A, c->attacked = true;
            if (fx->situation == SM_AIR) c->hopped = true;
            if (c->hopped && !o->hop_landed && fx->situation == SM_GROUND)
                o->hop_landed = true, o->hop_x = fx->posture.pos.x - c->x60, o->hop_nair = c->attacked;
        }
        break;
    case SCN_SHIELD_STUN:
        if (mt >= 30) in[0].buttons = PAD_L;
        break;
    case SCN_NODELAY:   // a full jump; param 0: a second jump 12 ticks in, then a fast fall once it falls; param 1: an air dodge right 10 ticks
                        // in; param 2 (Kirby): the second jump, his first Jump_Aerial_Multi
        if (mt >= 30 && mt < 36) in[0].buttons = PAD_X;
        if (param != 1 && c->nd_jump_t > 0 && mt == c->nd_jump_t + 12) in[0].buttons = PAD_X;
        if (param == 0 && c->nd_jump_t > 0) in[0].sx = 127;   // (drifting right: the fast fall's first tick drops that drift without the delay)
        if (param == 0 && c->nd_air_t > 0 && mt > c->nd_air_t + 4 && c->pg < 0.0F) {   // (from neutral: a flick)
            in[0].sy = -127;
            if (!c->nd_ff_t) c->nd_ff_t = mt;
        }
        if (param == 1 && c->nd_jump_t > 0 && mt == c->nd_jump_t + 10) in[0].buttons = PAD_L, in[0].sx = 127;
        break;
    case SCN_SPOTDODGE:   // a spot dodge (shield, then the stick down), A pressed for one tick `param` ticks into it (the recorded ctl_buffer_escape's)
        if (c->t0 < 0 && mt >= 30) in[0].buttons = PAD_L;
        if (c->t0 < 0 && mt >= 40) in[0].sy = -127;
        if (c->t0 >= 0 && mt == c->t0 + param) in[0].buttons = PAD_A;
        break;
    case SCN_TAPJUMP:   // param: TJ_*
        if (param == TJ_STICK && mt >= 30 && mt < 50) in[0].sy = 127;
        if (param == TJ_BUTTON && mt >= 30 && mt < 34) in[0].buttons = PAD_X;
        if (param == TJ_SHIELD && mt >= 30 && mt < 70) in[0].buttons = PAD_L;
        if (param == TJ_SHIELD && mt >= 50 && mt < 70) in[0].sy = 127;
        if ((param == TJ_AIR_STICK || param == TJ_AIR_BUTTON) && mt >= 30 && mt < 40) in[0].buttons = PAD_X;   // a full jump
        if (param == TJ_AIR_STICK && mt >= 60 && mt < 70) in[0].sy = 127;   // (from neutral: a flick)
        if (param == TJ_AIR_BUTTON && mt >= 60 && mt < 63) in[0].buttons = PAD_X;
        if (param == TJ_USMASH && mt >= 30 && mt < 40) in[0].sy = 127;
        if (param == TJ_USMASH && mt == 30) in[0].buttons = PAD_A;
        break;
    default:
        break;
    }
}

// Play scenario `scn` with `param`, the pack of `hash` from `packs` (0: none), the match's `seed`; resim_from >= 0: afterwards restore that
// match tick's snapshot and replay the same inputs (resim_ok: the same bytes).
static Out run(PackStore *packs, u64 hash, s32 scn, s32 param, u32 seed, s32 resim_from)
{
    Out o;
    memset(&o, 0, sizeof o);
    o.cancel_aerial = o.cancel_dodge = -999;
    o.first_trip = -1;
    Ctl c = { -1, -1, -1, -1, 0.0F, false, false, false, false, false, -1, -1, -1, -1, false, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0, 0, 0 };
    o.meteor_dt = o.marth_catch_dt = -1;
    o.first_act = o.ledge_next = -1;
    s_content.pack_hash = hash;
    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;
    FSessionAssets fa = { get_assets, &s_cache };
    memset(&s_run, 0, sizeof s_run);
    fsession_init(&s_run, &s_content, fa, 99);
    fsession_set_packs(&s_run, packs);
    MatchDesc d;
    memset(&d, 0, sizeof d);
    d.seed = seed;
    d.stage = (s16)bot_stage_index(&s_content, MGAME_BRAWL, 0);
    d.stage_game = MGAME_BRAWL;
    d.pack = hash;
    s_p0 = scn == SCN_NODELAY && param == 2 ? s_kirby : s_fox;
    s_p1 = scn == SCN_METEOR ? s_ganon : s_marth;
    const u32 kinds[2] = { s_p0, s_p1 };
    for (s32 p = 0; p < 2; p++) {
        s32 ro = session_roster_find(&s_content, MGAME_BRAWL, (s32)kinds[p]);
        d.slot[p].active = ro >= 0;
        d.slot[p].game = MGAME_BRAWL;
        d.slot[p].fighter = (s16)(ro >= 0 ? s_content.roster[ro].fighter : -1);
        d.slot[p].kind = (s16)kinds[p];
    }
    d.slot[0].input = s_fox_opts;
    fsession_start_loading(&s_run, &d);
    size_t sz = fsession_state_size();
    u8 *mid = malloc(sz);
    static PadFrame ins[4000][SESSION_MAX_PLAYERS];
    memset(ins, 0, sizeof ins);
    s32 mt = -1, t = 0, t_mid = -1;
    for (int guard = 0; guard < 3000 && mt < kTicks[scn]; guard++, t++) {
        PadFrame in[SESSION_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        if (s_run.st.phase == SESSION_MATCH) {
            mt = (s32)(s_run.st.tick - s_run.st.phase_tick);
            control(scn, param, &s_run.sim.world, mt, in, &c, &o);
            if (mt == resim_from) fsession_save(&s_run, mid), t_mid = t;
        }
        memcpy(ins[t], in, sizeof in);
        MatchKey k;
        if (fsession_pending_key(&s_run, &k)) asset_cache_get(&s_cache, &k, true);
        fsession_step(&s_run, in);
        if (s_run.st.phase == SESSION_MATCH) mt = (s32)(s_run.st.tick - s_run.st.phase_tick);
    }
    o.sum = sim_checksum(&s_run.sim);
    World *w = &s_run.sim.world;
    const Entity *fx = find_kind(w, s_p0);
    if (fx) {
        o.ic23052 = brawl_ic_basic_i(w, (Entity *)fx, 23052);
        o.ic23050 = brawl_ic_basic_i(w, (Entity *)fx, 23050);
        o.ic23051 = brawl_ic_basic_i(w, (Entity *)fx, 23051);
        o.ic22001 = brawl_ic_basic_i(w, (Entity *)fx, 22001);
        o.ic23031 = brawl_ic_basic_i(w, (Entity *)fx, 23031);
        o.ic23032 = brawl_ic_basic_i(w, (Entity *)fx, 23032);
        o.ic23078 = brawl_ic_basic_i(w, (Entity *)fx, 23078);
    }
    if (resim_from >= 0 && t_mid >= 0) {
        u8 *end = malloc(sz), *again = malloc(sz);
        fsession_save(&s_run, end);
        fsession_load(&s_run, mid);
        for (s32 tt = t_mid; tt < t; tt++) fsession_step(&s_run, ins[tt]);
        fsession_save(&s_run, again);
        o.resim_ok = memcmp(end, again, sz) == 0;
        free(end);
        free(again);
    }
    free(mid);
    return o;
}

static char s_user[256];

// A pack from text in the test's own folder, listed by a fresh store: its hash (0 on failure). *store is the store (the caller frees it).
static u64 make_pack(const char *id, const char *values, PackStore **store)
{
    char path[400], text[4400];
    snprintf(text, sizeof text, "version = 1\nname = \"%s\"\ngame = \"brawl\"\n[values]\n%s", id, values);
    snprintf(path, sizeof path, "%s/%s.toml", s_user, id);
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    fputs(text, f);
    fclose(f);
    *store = packstore_new(s_user, NULL, NULL);
    const PackEntry *pe = packlib_find_id(packstore_lib(*store), id);
    return pe ? pe->hash : 0;
}

static void default_unchanged(void)
{
    printf("the default is Brawl's own (no pack vs every rule at its sentinel)\n");
    char vals[4000] = "";
    for (u32 sym = 1; sym < SM_P_COUNT; sym++)
        if (sm_param_is_rule(sym)) {
            char line[120];
            snprintf(line, sizeof line, "\"%s@brawl\" = %g\n", kSmParams[sym].name, (double)kSmParams[sym].def);
            strncat(vals, line, sizeof vals - strlen(vals) - 1);
        }
    PackStore *ps = NULL;
    const u64 h = make_pack("sentinels", vals, &ps);
    check(h != 0, "a pack of every rule at its sentinel");
    static const char *names[SCN_N] = { "aerial landing", "dash dancing", "air dodge", "shield release", "shieldstun", "a hit", "mixed", "air hits", "a ledge",
                                        "a meteor and a jump", "a ledge roll under another's catch", "a run and its slide", "tap jump", "a spot dodge", "jumps and a fast fall" };
    for (s32 scn = 0; scn < SCN_N; scn++) {
        const s32 param = scn == SCN_LCANCEL ? 1 : scn == SCN_METEOR ? 20 : scn == SCN_OCC ? 4 : 0;
        Out a = run(NULL, 0, scn, param, 778, -1), b = run(ps, h, scn, param, 778, -1);
        char what[120];
        snprintf(what, sizeof what, "%s: the same World bytes", names[scn]);
        check(a.sum == b.sum, what);
    }
    packstore_free(ps);
}

// --- 5. the player's input options ------------------------------------------------------------------------------------------------

// The earliest tick into the spot dodge (1 .. 60) whose A press makes the jab when the dodge can first be interrupted, under Fox's
// options `o` (61: none does). From the first tick it can be interrupted on, a press jabs at once.
static s32 earliest_buffered(const SmInputOpts *o)
{
    s_fox_opts = *o;
    s32 first = 61;
    for (s32 press = 60; press >= 1; press--) {
        if (!run(NULL, 0, SCN_SPOTDODGE, press, 778, -1).jabbed) break;
        first = press;
    }
    memset(&s_fox_opts, 0, sizeof s_fox_opts);
    return first;
}

static void options(void)
{
    printf("input options: the buffer\n");
    memset(&s_fox_opts, 0, sizeof s_fox_opts);
    SmInputOpts o;
    memset(&o, 0, sizeof o);
    const s32 def = earliest_buffered(&o);
    s32 first[SM_INOPT_BUFFER_MAX + 1];
    for (s32 n = 1; n <= 12; n++) {
        o.buffer = (u8)n;
        first[n] = earliest_buffered(&o);
    }
    o.buffer = SM_INOPT_BUFFER_MAX;
    first[SM_INOPT_BUFFER_MAX] = earliest_buffered(&o);
    const s32 act = first[1];   // (no buffer: only a press on the first tick it can be interrupted or later)
    bool steps = true;
    for (s32 n = 1; n <= 12; n++) steps &= first[n] == act - (n - 1);
    printf("  (spot dodge interruptible from its tick %d; earliest press taken: default %d, buffer 2 %d, 10 %d, 11 %d, 12 %d, %d %d)\n", act, def,
           first[2], first[10], first[11], first[12], SM_INOPT_BUFFER_MAX, first[SM_INOPT_BUFFER_MAX]);
    check(act > 13 && act <= 60, "the spot dodge is interruptible late enough to sweep past Brawl's log");
    check(steps, "buffer N takes a press up to N - 1 frames before the dodge can be interrupted (1: none; 1 .. 12)");
    check(def == first[11] && def == act - 10, "the default is Brawl's 10-frame log: a press 10 frames back (claim brawl.input.buffer-length; buffer 11 in the option's count)");
    check(first[SM_INOPT_BUFFER_MAX] == (act > SM_INOPT_BUFFER_MAX ? act - (SM_INOPT_BUFFER_MAX - 1) : 1),
          "the longest buffer reaches past Brawl's log (to the dodge's first tick when it is shorter)");
    {   // the landing (the coverage of the pack rule this option replaced): a jump pressed on an aerial's landing's third tick
        o.buffer = 1;
        s_fox_opts = o;
        const Out nb = run(NULL, 0, SCN_LCANCEL, 3 << 1, 778, -1);
        memset(&s_fox_opts, 0, sizeof s_fox_opts);
        const Out bf = run(NULL, 0, SCN_LCANCEL, 3 << 1, 778, -1);
        check(bf.jumped_after && !nb.jumped_after, "a jump pressed in an aerial's landing: it comes out when the landing ends, buffer 1 drops it");
    }
    {   // a room's forced buffer over a player who chose the default
        SmInputRule r;
        sm_inrule_init(&r, SM_INRULE_CHOOSE);
        memset(&o, 0, sizeof o);
        check(sm_inrule_set(&r, SM_INOPT_BUFFER, SM_INRULE_FORCE, 1), "a room rule forcing buffer 1");
        sm_inopts_apply_rule(&o, &r);
        s_fox_opts = o;
        const Out forced = run(NULL, 0, SCN_SPOTDODGE, act - 1, 778, -1);
        memset(&s_fox_opts, 0, sizeof s_fox_opts);
        check(!forced.jabbed && run(NULL, 0, SCN_SPOTDODGE, act - 1, 778, -1).jabbed,
              "a press one frame before the dodge can be interrupted: taken at the default, dropped under the room's buffer 1");
    }
    {   // a pack that takes the buffer over: each player's buffer in a pack replaces their BUFFER FRAMES at the match's start
        printf("input options: the buffer under a pack that takes it over\n");
        PackStore *ps = NULL;
        const u64 h = make_pack("ctlbuf", "\n[controls]\nbuffer = true\n", &ps);
        check(h != 0 && packstore_get(ps, h) && packstore_get(ps, h)->controls == SM_INOPT_BIT(SM_INOPT_BUFFER), "a pack of [controls] buffer = true");
        memset(&o, 0, sizeof o);
        o.buffer = 12;   // (BUFFER FRAMES: replaced)
        s_fox_opts = o;
        const Out off = run(ps, h, SCN_SPOTDODGE, act - 1, 778, -1);
        const MatchSlot s0 = s_run.st.desc.slot[0], s1 = s_run.st.desc.slot[1];
        const Out nopack = run(NULL, 0, SCN_SPOTDODGE, act - 1, 778, -1);
        check(!off.jabbed && nopack.jabbed && s0.input.buffer == 1 && s1.input.buffer == 1,
              "the default (OFF): buffer 1 for both players in the descriptor, a press a frame early dropped; no pack: BUFFER FRAMES 12 takes it");
        o.pack_buffer = SM_INOPT_PACKBUF_GAME;
        s_fox_opts = o;
        const Out game = run(ps, h, SCN_SPOTDODGE, act - 10, 778, -1), game11 = run(ps, h, SCN_SPOTDODGE, act - 11, 778, -1);
        check(game.jabbed && !game11.jabbed && s_run.st.desc.slot[0].input.buffer == 0, "THE GAME'S OWN: Brawl's log, a press 10 frames back");
        o.pack_buffer = 5;
        s_fox_opts = o;
        const Out p5 = run(ps, h, SCN_SPOTDODGE, act - 4, 778, -1), p5b = run(ps, h, SCN_SPOTDODGE, act - 5, 778, -1);
        check(p5.jabbed && !p5b.jabbed && s_run.st.desc.slot[0].input.buffer == 5, "5 FRAMES: a press 4 frames back, not 5");
        SmInputRule r;
        sm_inrule_init(&r, SM_INRULE_CHOOSE);
        sm_inrule_set(&r, SM_INOPT_BUFFER, SM_INRULE_FORCE, 11);
        memset(&o, 0, sizeof o);
        sm_inopts_apply_rule(&o, &r);
        s_fox_opts = o;
        const Out forced = run(ps, h, SCN_SPOTDODGE, act - 10, 778, -1);
        check(forced.jabbed && s_run.st.desc.slot[0].input.buffer == 11, "a room forcing buffer 11 wins over the pack: a press 10 frames back taken");
        memset(&s_fox_opts, 0, sizeof s_fox_opts);
        packstore_free(ps);
        PackStore *shipped = packstore_new(NULL, SM_SOURCE_DIR "/data/packs", NULL);
        const PackEntry *pe = packlib_find_id(packstore_lib(shipped), "pm_lite");
        const SmPack *pml = pe ? packstore_get(shipped, pe->hash) : NULL;
        check(pml && pml->controls == SM_INOPT_BIT(SM_INOPT_BUFFER), "pm_lite.toml takes the buffer over");
        if (pml) {
            const Out pm = run(shipped, pe->hash, SCN_SPOTDODGE, act - 1, 778, -1);
            check(!pm.jabbed && s_run.st.desc.slot[0].input.buffer == 1, "PM-lite at the defaults: no buffer");
        }
        packstore_free(shipped);
    }
    const Out d0 = run(NULL, 0, SCN_SPOTDODGE, act - 5, 778, -1);
    s_fox_opts.buffer = 11;
    const Out b11 = run(NULL, 0, SCN_SPOTDODGE, act - 5, 778, -1);
    memset(&s_fox_opts, 0, sizeof s_fox_opts);
    check(d0.jabbed && b11.sum == d0.sum, "buffer 11: the same World bytes as the default (Brawl's own log)");

    printf("input options: tap jump\n");
    static const char *what[TJ_N] = { "the stick from standing", "the jump button from standing", "the stick out of shield", "the stick in the air",
                                      "the jump button in the air", "an up smash" };
    Out on[TJ_N], off[TJ_N];
    for (s32 k = 0; k < TJ_N; k++) {
        memset(&s_fox_opts, 0, sizeof s_fox_opts);
        on[k] = run(NULL, 0, SCN_TAPJUMP, k, 778, -1);
        sm_inopts_set(&s_fox_opts, SM_INOPT_TAP_JUMP, SM_INV_OFF);
        off[k] = run(NULL, 0, SCN_TAPJUMP, k, 778, -1);
        printf("  (%s: on squat %d aerial %d guard %d first 0x%X, off squat %d aerial %d guard %d first 0x%X)\n", what[k], on[k].squat, on[k].aerial,
               on[k].guarded, (unsigned)on[k].first_act, off[k].squat, off[k].aerial, off[k].guarded, (unsigned)off[k].first_act);
    }
    memset(&s_fox_opts, 0, sizeof s_fox_opts);
    check(on[TJ_STICK].squat && !off[TJ_STICK].squat, "the stick up jumps from standing with tap jump on, not off");
    check(on[TJ_BUTTON].squat && off[TJ_BUTTON].squat, "the jump button jumps either way");
    check(on[TJ_SHIELD].guarded && off[TJ_SHIELD].guarded && on[TJ_SHIELD].squat && !off[TJ_SHIELD].squat,
          "out of shield: the stick up jumps with tap jump on, not off");
    check(on[TJ_AIR_STICK].squat && off[TJ_AIR_STICK].squat && on[TJ_AIR_STICK].aerial && !off[TJ_AIR_STICK].aerial,
          "in the air: the stick up takes the second jump with tap jump on, not off");
    check(on[TJ_AIR_BUTTON].aerial && off[TJ_AIR_BUTTON].aerial, "the jump button takes it either way");
    check(on[TJ_USMASH].first_act == off[TJ_USMASH].first_act && on[TJ_USMASH].first_act != BST_JUMP_SQUAT && !off[TJ_USMASH].squat,
          "the stick flicked up with A: the same attack either way, no jump");
    {   // the ledge's flick up reads the stick, not the tap-jump bit (claim brawl.input.tap-jump-ungated)
        const Out lon = run(NULL, 0, SCN_LEDGE, 1, 778, -1);
        sm_inopts_set(&s_fox_opts, SM_INOPT_TAP_JUMP, SM_INV_OFF);
        const Out loff = run(NULL, 0, SCN_LEDGE, 1, 778, -1);
        memset(&s_fox_opts, 0, sizeof s_fox_opts);
        printf("  (the ledge, the stick flicked up: Cliff_Wait left for 0x%X with tap jump on, 0x%X off)\n", (unsigned)lon.ledge_next, (unsigned)loff.ledge_next);
        check(lon.ledge_next >= 0 && lon.ledge_next == loff.ledge_next, "the ledge's flick up: the same action either way");
    }
    sm_inopts_set(&s_fox_opts, SM_INOPT_TAP_JUMP, SM_INV_ON);
    const Out set_on = run(NULL, 0, SCN_TAPJUMP, TJ_STICK, 778, -1);
    memset(&s_fox_opts, 0, sizeof s_fox_opts);
    check(set_on.sum == on[TJ_STICK].sum, "tap jump set on: the same World bytes as the default");
}

static void moved(void)
{
    printf("L-cancel and landing lag\n");
    Out base = run(NULL, 0, SCN_LCANCEL, 1, 778, -1);
    PackStore *ps = NULL;
    u64 h = make_pack("lcancel", "\"rule.lcancel.window@brawl\" = 7\n", &ps);
    Out lc = run(ps, h, SCN_LCANCEL, 1, 778, -1);
    Out lc_nopress = run(ps, h, SCN_LCANCEL, 0, 778, -1);
    packstore_free(ps);
    printf("  (Landing_Attack_Air: %d ticks, L-cancelled %d, no press %d)\n", base.land_air, lc.land_air, lc_nopress.land_air);
    check(base.lcancel_seen && lc.lcancel_seen && lc_nopress.lcancel_seen, "the neutral air lands in Landing_Attack_Air in every run");
    check(lc.land_air < base.land_air && lc.land_air >= base.land_air / 2 - 1 && lc.land_air <= base.land_air / 2 + 1,
          "L pressed within the window halves the landing lag");
    check(lc_nopress.land_air == base.land_air, "without a press the window changes nothing");
    h = make_pack("lagmul", "\"rule.landing.lag_mul@brawl\" = 2\n", &ps);
    Out lm = run(ps, h, SCN_LCANCEL, 1, 778, -1);
    packstore_free(ps);
    check(lm.land_air >= 2 * base.land_air - 2 && lm.land_air <= 2 * base.land_air + 2, "rule.landing.lag_mul 2 doubles it");

    printf("tripping\n");
    s32 trips = 0, trips_off = 0;
    h = make_pack("notrip", "\"rule.trip.chance@brawl\" = 0\n", &ps);
    for (u32 seed = 1; seed <= 12; seed++) {
        trips += run(NULL, 0, SCN_TRIP, 0, seed, -1).trips;
        trips_off += run(ps, h, SCN_TRIP, 0, seed, -1).trips;
    }
    packstore_free(ps);
    printf("  (trips over 12 seeds: Brawl's chance %d, rule 0 %d)\n", trips, trips_off);
    check(trips > 0, "dash dancing trips under Brawl's chance");
    check(trips_off == 0, "rule.trip.chance 0 never trips");
    h = make_pack("alltrip", "\"rule.trip.chance@brawl\" = 1\n", &ps);
    Out always = run(ps, h, SCN_TRIP, 0, 1, -1);
    packstore_free(ps);
    printf("  (rule 1: first trip at match tick %d)\n", always.first_trip);
    check(always.first_trip >= 30 && always.first_trip < 48, "rule.trip.chance 1 trips on the first dash");

    printf("air dodge\n");
    Out ad = run(NULL, 0, SCN_WAVEDASH, 0, 778, -1);
    h = make_pack("wavedash", "\"rule.airdodge.mode@brawl\" = 2\n", &ps);
    Out wd = run(ps, h, SCN_WAVEDASH, 0, 778, -1);
    packstore_free(ps);
    printf("  (x moved in 40 ticks: Brawl %.2f, Melee-style %.2f)\n", (double)ad.slide, (double)wd.slide);
    check(ad.dodge_seen && wd.dodge_seen, "the air dodge comes out in both");
    check(wd.lff_seen && !ad.lff_seen, "Melee-style: the dodge into the floor lands in Landing_Fall_Special");
    check(wd.slide > ad.slide + 5.0F, "and slides: a wavedash");

    printf("shield\n");
    Out sd = run(NULL, 0, SCN_SHIELD_DROP, 0, 778, -1);
    h = make_pack("drop", "\"rule.shield.drop_frames@brawl\" = 15\n", &ps);
    Out sd15 = run(ps, h, SCN_SHIELD_DROP, 0, 778, -1);
    packstore_free(ps);
    printf("  (Guard_Off: Brawl %d ticks, rule 15: %d)\n", sd.guard_off, sd15.guard_off);
    check(sd.guard_off > 0 && sd15.guard_off >= 14 && sd15.guard_off <= 16, "rule.shield.drop_frames 15: Guard_Off lasts 15 frames");
    Out ss = run(NULL, 0, SCN_SHIELD_STUN, 0, 778, -1);
    h = make_pack("stun", "\"rule.shield.stun_mode@brawl\" = 2\n", &ps);
    Out ssm = run(ps, h, SCN_SHIELD_STUN, 0, 778, -1);
    packstore_free(ps);
    printf("  (first Guard_Damage: Brawl %d ticks / stun %d, Melee's formula %d ticks / stun %d)\n", ss.guard_damage, ss.stun, ssm.guard_damage, ssm.stun);
    check(ss.guard_damage > 0 && ssm.stun > ss.stun && ssm.guard_damage > ss.guard_damage, "rule.shield.stun_mode 2: Melee's longer shieldstun");

    printf("hitstun cancel counters, IC-backed rules\n");
    Out hit = run(NULL, 0, SCN_HIT, 0, 778, -1);
    h = make_pack("cancel", "\"rule.hitstun.cancel_aerial@brawl\" = 5\n\"rule.hitstun.cancel_airdodge@brawl\" = 3\n\"rule.tech.window@brawl\" = 20\n"
                            "\"rule.ledge.regrab_frames@brawl\" = 29\n\"rule.ledge.intangible_frames@brawl\" = 31\n", &ps);
    Out hc = run(ps, h, SCN_HIT, 0, 778, -1);
    packstore_free(ps);
    printf("  (on the first damage tick: Brawl %d / %d, rules 5 / 3: %d / %d; IC 23052 %d -> %d)\n", hit.cancel_aerial, hit.cancel_dodge,
           hc.cancel_aerial, hc.cancel_dodge, hit.ic23052, hc.ic23052);
    check(hit.cancel_aerial > 5 && hc.cancel_aerial <= 5 && hc.cancel_aerial >= 3, "rule.hitstun.cancel_aerial sets the aerial's counter");
    check(hc.cancel_dodge <= 3 && hc.cancel_dodge >= 1, "rule.hitstun.cancel_airdodge sets the air dodge's");
    check(hc.ic23052 == 20 && hc.ic23050 == 29 && hc.ic23051 == 31, "the tech window and the ledge's frames answer the IC reads");
    check(hit.ic23052 != 20, "(Brawl's own tech window is another value)");
    h = make_pack("direct", "\"rule.tech.window@brawl\" = 20\n\"brawl.ic.i23052@common\" = 18\n", &ps);
    Out dr = run(ps, h, SCN_HIT, 0, 778, -1);
    packstore_free(ps);
    check(dr.ic23052 == 18, "a direct IC entry beats the rule");
}

static void di_and_ledge(void)
{
    printf("DI below tumble\n");
    Out d0 = run(NULL, 0, SCN_DI, 0, 778, -1);
    PackStore *ps = NULL;
    u64 h = make_pack("di", "\"rule.di.non_tumble@brawl\" = 1\n", &ps);
    Out d1 = run(ps, h, SCN_DI, 0, 778, -1);
    packstore_free(ps);
    printf("  (launch 2 ticks after Damage_Air's hitlag: Brawl %.3f %.3f, rule %.3f %.3f)\n", (double)d0.launch[0], (double)d0.launch[1], (double)d1.launch[0], (double)d1.launch[1]);
    check(d0.air_hit && d1.air_hit, "a jab hits Fox in the air (Damage_Air) in both");
    check(d0.launch[0] != d1.launch[0] || d0.launch[1] != d1.launch[1], "rule.di.non_tumble 1: the stick turns the non-tumble launch");

    printf("ledge regrab limit\n");
    Out l0 = run(NULL, 0, SCN_LEDGE, 0, 778, -1);
    h = make_pack("regrab", "\"rule.ledge.regrab_limit@brawl\" = 0\n", &ps);
    Out l1 = run(ps, h, SCN_LEDGE, 0, 778, -1);
    packstore_free(ps);
    printf("  (intangible frames on the catch: Brawl %d, limit 0: %d)\n", l0.ledge_intangible, l1.ledge_intangible);
    check(l0.caught && l1.caught, "Fox catches the ledge in both");
    check(l0.ledge_intangible > 0 && l1.ledge_intangible == 0, "rule.ledge.regrab_limit 0: a catch past the limit gives no intangibility");
}

static void part2(void)
{
    printf("meteor cancel (Brawl's own, traced: tests/brawl/misc_meteor_*)\n");
    PackStore *ps = NULL;
    Out m0 = run(NULL, 0, SCN_METEOR, 20, 778, -1);   // a press 20 ticks in: buffered until the delay (25) has run out
    printf("  (meteor: hit %d; jump %d ticks after the launch's first free frame, its damage speed %.3f)\n", m0.meteor_hit, m0.meteor_dt, (double)m0.meteor_vy);
    check(m0.meteor_hit && m0.meteor_dt == 25 && m0.meteor_vy == 0.0F, "Brawl's own: the jump comes out when Fox's 25-frame delay runs out, and stops the launch");
    Out e0 = run(NULL, 0, SCN_METEOR, 10, 778, -1);   // a press 10 ticks in: the buffer gives it up before 25
    check(e0.meteor_dt < 0, "a press 10 ticks in is too early (no cancel)");
    Out k0 = run(NULL, 0, SCN_METEOR, 5 | 23 << 8, 778, -1);
    check(k0.meteor_dt < 0, "presses at 5 and 23: the second came within 40 frames of the first (the lockout)");
    u64 h = make_pack("mstart", "\"rule.meteor_cancel.start@brawl\" = 16\n", &ps);
    Out m16 = run(ps, h, SCN_METEOR, 10, 778, -1);
    packstore_free(ps);
    printf("  (start 16, a press at 10: jump at %d, speed %.3f)\n", m16.meteor_dt, (double)m16.meteor_vy);
    check(m16.meteor_dt == 16 && m16.meteor_vy == 0.0F, "rule.meteor_cancel.start 16: the press at 10 cancels at 16");
    h = make_pack("mlock", "\"rule.meteor_cancel.lockout@brawl\" = 0\n", &ps);
    Out k1 = run(ps, h, SCN_METEOR, 5 | 23 << 8, 778, -1);
    packstore_free(ps);
    check(k1.meteor_dt == 25 && k1.meteor_vy == 0.0F, "rule.meteor_cancel.lockout 0: the second press cancels (buffered to 25)");
    h = make_pack("mangle", "\"rule.meteor_cancel.angle_min@brawl\" = 275\n\"rule.meteor_cancel.angle_max@brawl\" = 280\n", &ps);
    Out a1 = run(ps, h, SCN_METEOR, 20, 778, -1);
    packstore_free(ps);
    printf("  (angles 275..280: jump at %d, IC 22001 %d -> %d)\n", a1.meteor_dt, m0.ic22001, a1.ic22001);
    check(a1.meteor_hit && (a1.meteor_dt < 0 || a1.meteor_vy != 0.0F), "rule.meteor_cancel.angle_min 275: Ganondorf's 270 is no meteor (no cancel)");
    check(m0.ic22001 == 230 && a1.ic22001 == 275, "the angles answer IC 22001");

    printf("ledge occupancy\n");
    Out o0 = run(NULL, 0, SCN_OCC, 4, 778, -1);
    h = make_pack("occ", "\"rule.ledge.occupancy@brawl\" = 1\n", &ps);
    Out o1 = run(ps, h, SCN_OCC, 4, 778, -1);
    packstore_free(ps);
    printf("  (Marth dropped onto the ledge 4 ticks into Fox's ledge roll: caught it after %d ticks under Brawl's rule, %d with occupancy)\n", o0.marth_catch_dt, o1.marth_catch_dt);
    check(o0.climbed && o1.climbed, "Fox rolls up from the ledge in both");
    check(o0.marth_catch_dt >= 0, "Brawl's own: Marth catches the ledge as he reaches it (the roll left it when it touched the stage)");
    check(o1.marth_catch_dt < 0 || o1.marth_catch_dt > o0.marth_catch_dt, "rule.ledge.occupancy 1: refused until the roll is half way (a later catch)");

    printf("movement and defence\n");
    Out s0 = run(NULL, 0, SCN_SLIDE, 0, 778, -1), j0 = run(NULL, 0, SCN_SLIDE, 1, 778, -1);
    h = make_pack("move", "\"rule.traction.mul@brawl\" = 2\n\"rule.jump.dash_momentum_mul@brawl\" = 0\n\"rule.dash.turn_window@brawl\" = 3\n"
                          "\"rule.dash.dance_window@brawl\" = 9\n\"rule.shield.powershield_window@brawl\" = 3\n", &ps);
    Out s1 = run(ps, h, SCN_SLIDE, 0, 778, -1), j1 = run(ps, h, SCN_SLIDE, 1, 778, -1);
    packstore_free(ps);
    printf("  (the run's slide: Brawl %.2f, traction x2 %.2f; the jump's x in 20 ticks: Brawl %.2f, momentum x0 %.2f)\n", (double)s0.slide2,
           (double)s1.slide2, (double)j0.jump_vx, (double)j1.jump_vx);
    check(s0.slide2 > 0.0F && s1.slide2 < s0.slide2 * 0.8F, "rule.traction.mul 2: a shorter slide");
    check(j1.jump_vx < j0.jump_vx * 0.5F, "rule.jump.dash_momentum_mul 0: the jump keeps no run speed");
    printf("  (IC 23031 / 23032 / 23078: Brawl %d / %d / %d, rules %d / %d / %d)\n", s0.ic23031, s0.ic23032, s0.ic23078, s1.ic23031, s1.ic23032, s1.ic23078);
    check(s1.ic23031 == 3 && s1.ic23032 == 9 && s1.ic23078 == 3 && s0.ic23032 != 9, "the dash windows and the powershield window answer the IC reads");
}

// rule.physics.delay (research/brawl/physics_delay.md): Brawl's one-tick delay of a new status's speed, and 0, none (Project+'s fix).
static void physics_delay(void)
{
    printf("the physics delay\n");
    PackStore *ps = NULL;
    Out j0 = run(NULL, 0, SCN_NODELAY, 0, 778, -1), a0 = run(NULL, 0, SCN_NODELAY, 1, 778, -1), k0 = run(NULL, 0, SCN_NODELAY, 2, 778, -1);
    (void)a0;
    u64 h = make_pack("nodelay", "\"rule.physics.delay@brawl\" = 0\n\"rule.airdodge.mode@brawl\" = 2\n", &ps);
    Out j1 = run(ps, h, SCN_NODELAY, 0, 778, 40), k1 = run(ps, h, SCN_NODELAY, 2, 778, -1);
    Out a2 = run(ps, h, SCN_NODELAY, 1, 778, -1), wd = run(ps, h, SCN_WAVEDASH, 0, 778, -1);
    packstore_free(ps);
    h = make_pack("dodge", "\"rule.airdodge.mode@brawl\" = 2\n", &ps);
    Out a1 = run(ps, h, SCN_NODELAY, 1, 778, -1);
    packstore_free(ps);
    printf("  (Jump's first tick: dy %.3f / gravity %.3f with the delay, %.3f / %.3f without)\n", (double)j0.nd_jump_dy, (double)j0.nd_jump_v,
           (double)j1.nd_jump_dy, (double)j1.nd_jump_v);
    printf("  (Jump_Aerial's: %.3f / %.3f, %.3f / %.3f; Kirby's Jump_Aerial_Multi: %.3f / %.3f, %.3f / %.3f)\n", (double)j0.nd_air_dy, (double)j0.nd_air_v,
           (double)j1.nd_air_dy, (double)j1.nd_air_v, (double)k0.nd_air_dy, (double)k0.nd_air_v, (double)k1.nd_air_dy, (double)k1.nd_air_v);
    printf("  (the fast fall's first tick: dx %.3f dy %.3f / gravity %.3f with the delay, dx %.3f dy %.3f / %.3f without)\n", (double)j0.nd_ff_dx,
           (double)j0.nd_ff_dy, (double)j0.nd_ff_v, (double)j1.nd_ff_dx, (double)j1.nd_ff_dy, (double)j1.nd_ff_v);
    printf("  (the directional air dodge's first tick: dx %.3f / speed %.3f with the delay, %.3f / %.3f without)\n", (double)a1.nd_ad_dx, (double)a1.nd_ad_v,
           (double)a2.nd_ad_dx, (double)a2.nd_ad_v);
    check(j0.nd_jump_seen && j1.nd_jump_seen && j0.nd_air_seen && j1.nd_air_seen && j0.nd_ff_seen && j1.nd_ff_seen, "the jumps and the fast fall come out in both");
    check(j0.nd_jump_dy == 0.0F && j0.nd_jump_v > 0.0F, "Brawl's own: on Jump's first tick Fox is still on the floor");
    check(j1.nd_jump_dy > 0.0F && j1.nd_jump_dy == j1.nd_jump_v && j1.nd_jump_v < j0.nd_jump_v,
          "rule.physics.delay 0: he leaves the ground on that tick, by the jump's speed less one frame of gravity");
    // (a position far from 0 adds the speed with a rounding of its own: within 0.01)
    check(sm_absf(j0.nd_air_dy - j0.nd_air_v) > 0.5F && sm_absf(j1.nd_air_dy - j1.nd_air_v) < 0.01F && j1.nd_air_v < j0.nd_air_v,
          "the aerial jump moves by its own speed on its first tick");
    check(k0.nd_air_seen && k1.nd_air_seen && sm_absf(k0.nd_air_dy - k0.nd_air_v) > 0.5F && sm_absf(k1.nd_air_dy - k1.nd_air_v) < 0.01F,
          "so does Kirby's multi-jump");
    printf("  (the fast fall: %d ticks from the flick with the delay, %d without)\n", j0.nd_ff_dt, j1.nd_ff_dt);
    check(j1.nd_ff_dt == j0.nd_ff_dt - 1 && sm_absf(j1.nd_ff_dy - j1.nd_ff_v) < 0.01F && j0.nd_ff_dx > 0.1F && j1.nd_ff_dx == 0.0F,
          "the fast fall acts a tick sooner, on its first tick (that tick's drift dropped)");
    check(a1.nd_ad_seen && a2.nd_ad_seen && a1.nd_ad_dx < 1.0F && a2.nd_ad_dx > 2.0F, "the directional air dodge moves on its first tick");
    check(wd.lff_seen && wd.slide > 5.0F, "a wavedash still lands in Landing_Fall_Special and slides");
    check(j1.resim_ok, "a restore from mid-jump and a resim give the same bytes");
    // rule.physics.takeoff_gravity 0 (Melee's takeoff, ftCo_Jump_Phys_Inner): the ground jump's first rise is its full speed. Without the delay
    // the takeoff tick rises by it; with the delay it does not move, its speed a frame of gravity above, so the next tick's rise is the speed
    h = make_pack("takeoff", "\"rule.physics.delay@brawl\" = 0\n\"rule.physics.takeoff_gravity@brawl\" = 0\n", &ps);
    Out t0 = run(ps, h, SCN_NODELAY, 0, 778, 40);
    packstore_free(ps);
    h = make_pack("takeoff1", "\"rule.physics.takeoff_gravity@brawl\" = 0\n", &ps);
    Out t1 = run(ps, h, SCN_NODELAY, 0, 778, -1);
    packstore_free(ps);
    printf("  (rule.physics.takeoff_gravity 0: Jump's first tick dy %.3f / gravity %.3f without the delay, %.3f / %.3f with it; the aerial jump's %.3f / %.3f)\n",
           (double)t0.nd_jump_dy, (double)t0.nd_jump_v, (double)t1.nd_jump_dy, (double)t1.nd_jump_v, (double)t0.nd_air_dy, (double)t0.nd_air_v);
    check(t0.nd_jump_seen && sm_absf(t0.nd_jump_dy - j0.nd_jump_v) < 0.01F && t0.nd_jump_v == j0.nd_jump_v,
          "rule.physics.takeoff_gravity 0, no delay: the takeoff tick rises by the jump's full speed, no gravity in it yet");
    check(t1.nd_jump_seen && t1.nd_jump_dy == 0.0F && sm_absf(t1.nd_jump_v - (j0.nd_jump_v + (j0.nd_jump_v - j1.nd_jump_v))) < 1e-4F,
          "with the delay: still on the floor, the speed a frame of gravity above the jump's (the next update brings it to the full speed)");
    check(sm_absf(t0.nd_air_dy - j1.nd_air_dy) < 1e-4F && t0.nd_air_v == j1.nd_air_v, "the aerial jump keeps its own (gravity on its first frame, as Melee's)");
    check(t0.resim_ok, "a restore from mid-jump and a resim give the same bytes");
}

// The drag (PB-W-PML-DRAG): rule.jump.keep_speed, rule.friction.recheck and rule.dash.keep_speed (research/rules/knobs.md), each at -1,
// 0 and 1, on Fox's run slide, his dash slide and a short hop nair out of the run.
static void drag(void)
{
    printf("the drag (a dash's and a run's slide, a short hop nair out of a run)\n");
    static const char *kRules[3] = { "rule.jump.keep_speed", "rule.friction.recheck", "rule.dash.keep_speed" };
    Out b[3] = { run(NULL, 0, SCN_SLIDE, 0, 778, -1), run(NULL, 0, SCN_SLIDE, 2, 778, -1), run(NULL, 0, SCN_SLIDE, 3, 778, -1) };
    printf("  (Brawl: the run's slide %.3f, the dash's %.3f, the hop nair's x %.3f)\n", (double)b[0].slide2, (double)b[1].slide2, (double)b[2].hop_x);
    check(b[0].slide2 > 10.0F && b[1].slide2 > 10.0F && b[2].hop_landed && b[2].hop_nair && b[2].hop_x > 5.0F, "Brawl's own: the slides and the hop nair come");
    Out r[3][3];   // [rule][the run's slide, the dash's, the hop] with the rule at 1
    for (s32 i = 0; i < 3; i++)
        for (s32 val = -1; val <= 1; val++) {
            char id[40], text[120];
            PackStore *ps = NULL;
            snprintf(id, sizeof id, "drag%d_%d", (int)i, (int)val + 1);
            snprintf(text, sizeof text, "\"%s@brawl\" = %d\n", kRules[i], (int)val);
            const u64 h = make_pack(id, text, &ps);
            Out o[3] = { run(ps, h, SCN_SLIDE, 0, 778, -1), run(ps, h, SCN_SLIDE, 2, 778, -1), run(ps, h, SCN_SLIDE, 3, 778, -1) };
            packstore_free(ps);
            if (val < 1) {
                char what[160];
                snprintf(what, sizeof what, "%s %d: Brawl's own (the same World bytes in all three)", kRules[i], (int)val);
                check(o[0].sum == b[0].sum && o[1].sum == b[1].sum && o[2].sum == b[2].sum, what);
            } else {
                r[i][0] = o[0], r[i][1] = o[1], r[i][2] = o[2];
                printf("  (%s 1: the run's slide %.3f, the dash's %.3f, the hop nair's x %.3f)\n", kRules[i], (double)o[0].slide2, (double)o[1].slide2,
                       (double)o[2].hop_x);
            }
        }
    check(r[0][2].hop_landed && r[0][2].hop_x > b[2].hop_x + 3.0F && r[0][0].sum == b[0].sum,
          "rule.jump.keep_speed 1: the hop keeps the run's speed over the air speed through the nair (it goes further); the run's slide is Brawl's");
    check(r[1][2].hop_landed && r[1][2].hop_x < b[2].hop_x && r[1][0].slide2 == b[0].slide2,
          "rule.friction.recheck 1: the jump squat out of a run brakes twice the traction (the hop leaves slower); the run brake is Brawl's");
    check(r[2][1].slide2 > b[1].slide2 + 2.0F && r[2][0].sum == b[0].sum && r[2][2].sum == b[2].sum,
          "rule.dash.keep_speed 1: the dash let go keeps its speed (it slides further); the run's slide (Brawl's Fox runs at 2.08, under his dash's "
          "start speed 2.1: no cap to lift) and the hop are Brawl's");
    // the run brake's cap: with Melee's dash start speed (1.9, PM-lite's) under the run's 2.08, Brawl starts the brake at 1.9
    PackStore *ps = NULL;
    u64 h = make_pack("dragcap0", "\"brawl.attr.dash_and_stopturn_initial_velocity@fox\" = 1.9\n", &ps);
    Out c0 = run(ps, h, SCN_SLIDE, 0, 778, -1);
    packstore_free(ps);
    h = make_pack("dragcap1", "\"brawl.attr.dash_and_stopturn_initial_velocity@fox\" = 1.9\n\"rule.dash.keep_speed@brawl\" = 1\n", &ps);
    Out c1 = run(ps, h, SCN_SLIDE, 0, 778, -1);
    packstore_free(ps);
    printf("  (the dash's start speed 1.9: the run's slide %.3f, with rule.dash.keep_speed 1 %.3f)\n", (double)c0.slide2, (double)c1.slide2);
    check(c1.slide2 > c0.slide2 + 2.0F, "rule.dash.keep_speed 1: the run brake starts at the run's speed, not capped at the dash's start speed");
    h = make_pack("dragall", "\"rule.jump.keep_speed@brawl\" = 1\n\"rule.friction.recheck@brawl\" = 1\n\"rule.dash.keep_speed@brawl\" = 1\n", &ps);
    Out a = run(ps, h, SCN_SLIDE, 3, 778, 64), d = run(ps, h, SCN_SLIDE, 2, 778, 40);
    packstore_free(ps);
    check(a.resim_ok && d.resim_ok, "all three at 1: a restore from mid-hop or mid-slide and a resim give the same bytes");
}

static void room(void)
{
    printf("pm_lite.toml in a room\n");
    char cache[300], user_b[300];
    snprintf(cache, sizeof cache, "%s/cache_b", s_user);
    snprintf(user_b, sizeof user_b, "%s/user_b", s_user);
    sm_cache_mkdirs(cache);
    sm_cache_mkdirs(user_b);
    PackStore *host = packstore_new(NULL, SM_SOURCE_DIR "/data/packs", NULL);
    const PackEntry *pe = packlib_find_id(packstore_lib(host), "pm_lite");
    check(pe != NULL && pe->shipped, "the host lists pm_lite as a shipped pack");
    if (!pe) return packstore_free(host);
    const u64 H = pe->hash;
    PackStore *guest = packstore_new(user_b, NULL, cache);
    check(!packstore_has(guest, H), "the other player lacks it");
    size_t len = 0;
    u8 *text = packstore_text(host, H, &len);
    char err[200] = "";
    check(text && packstore_receive(guest, text, len, H, err, sizeof err), "it receives the host's file, checked against the hash");
    free(text);
    check(packstore_has(guest, H) && sm_pack_hash(packstore_get(guest, H)) == H, "both hold the pack of the room's hash");
    Out a = run(host, H, SCN_MIX, 1, 4244, 150), b = run(guest, H, SCN_MIX, 1, 4244, -1), none = run(NULL, 0, SCN_MIX, 1, 4244, -1);
    check(a.sum == b.sum, "the two machines play the match to the same bytes");
    check(a.sum != none.sum, "and the pack changed the match");
    check(a.resim_ok, "a restore from mid-match and a resim give the same bytes");
    check(a.lcancel_seen && a.dodge_seen, "(the match L-cancels a landing and air dodges)");
    packstore_free(guest);
    packstore_free(host);
}

int main(int argc, char **argv)
{
    brawl_tune_register();   // (the fighters' key spaces: pm_lite.toml names them; no game data needed)
    registry();
    GameDataPaths paths = { { 0 } };
    for (int i = 1; i < argc; i++) gamedata_arg(&paths, argc, argv, &i);
    u32 games = gamedata_open(&paths, 1u << MGAME_BRAWL);
    if (!(games & (1u << MGAME_BRAWL))) {
        printf("SKIP the match part: no Brawl files\n");
        printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
        return s_fail != 0;
    }
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err) ||
        session_content_load(&s_content, &s_manifest, games, err, sizeof err)) {
        printf("FAIL: %s\n", err);
        return 1;
    }
    brawl_tune_register();
    asset_cache_init(&s_cache, true);
    s_fox = (u32)brawl_kind_from_name("fox");
    s_marth = (u32)brawl_kind_from_name("marth");
    s_ganon = (u32)brawl_kind_from_name("ganon");
    s_kirby = (u32)brawl_kind_from_name("kirby");
    s_p0 = s_fox;
    s_p1 = s_marth;
    snprintf(s_user, sizeof s_user, "/tmp/sm_brawlrules_%d", (int)getpid());
    sm_cache_mkdirs(s_user);
    default_unchanged();
    moved();
    di_and_ledge();
    part2();
    physics_delay();
    drag();
    room();
    options();
    char cmd[400];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", s_user);
    if (system(cmd) != 0) printf("  (could not remove %s)\n", s_user);
    printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
    return s_fail != 0;
}
