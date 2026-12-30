// sm4sh_pikmin.c — Olimar's Pikmin as articles, as far as the fighter's play needs them (claims sm4sh.pikmin.*).
//
// The Pikmin run their own scripts beside Olimar's (sm4sh_match.c load_article_scripts, the article thread of
// sm4sh_game.c); what the fighter's play sees of them is where their grab and attack boxes are. Those places are
// the article's flight, which is not simulated: the recordings (S4-11, S4-18: the Pikmin weapons in the probe's
// items list) give it, and this file holds the measured paths. The first Pikmin of the queue is the one that
// matters for a target in front of Olimar; the others of a smash or aerial are not modelled (divergence
// sm4sh.pikmin.queue).
#include <string.h>

#include "sm4sh_game.h"
#include "sm4sh_pikmin.h"
#include "sm4sh_sound.h"

// The forward smash, the up smash and the down smash: the first Pikmin's attack box relative to Olimar's place when the
// article's script started, by the script's clock (forward, up), in the facing's direction. The Pikmin is flung out of
// its place 4 in front, waits there for the first ticks of the move, and then flies (claim sm4sh.pikmin.smash-sizes).
static const f32 kSmashF[][2] = {
    { 6.36F, 3.79F }, { 6.36F, 4.49F }, { 6.36F, 4.49F }, { 6.36F, 4.49F }, { 6.36F, 4.49F }, { 6.36F, 4.49F }, { 6.36F, 4.49F },
    { 6.36F, 4.49F }, { 6.36F, 4.49F }, { 6.36F, 4.49F }, { 6.36F, 4.49F }, { 6.36F, 4.49F }, { 9.34F, 4.48F }, { 12.15F, 5.17F },
    { 14.79F, 5.91F }, { 17.28F, 6.42F }, { 19.58F, 6.87F }, { 21.67F, 7.43F }, { 23.56F, 7.88F }, { 25.28F, 8.17F }, { 26.89F, 7.94F },
    { 28.26F, 8.09F }, { 29.44F, 8.18F }, { 30.45F, 8.27F }, { 31.29F, 8.41F }, { 31.98F, 8.32F }, { 32.50F, 8.17F }, { 32.99F, 8.13F },
    { 33.46F, 7.98F }, { 33.94F, 7.67F },
};
static const f32 kSmashHi[][2] = {
    { 0.0F, 8.5F }, { 0.0F, 8.5F }, { 0.0F, 8.5F }, { 0.0F, 8.5F }, { 0.0F, 8.5F }, { 0.0F, 8.5F }, { 0.0F, 8.5F }, { 0.0F, 8.5F },
    { 0.0F, 8.5F }, { 0.0F, 8.5F }, { 0.0F, 11.05F }, { 0.0F, 13.35F }, { 0.0F, 15.4F }, { 0.0F, 17.2F }, { 0.0F, 18.75F },
    { 0.0F, 20.05F }, { 0.0F, 21.1F }, { 0.0F, 21.9F }, { 0.0F, 22.45F }, { 0.0F, 22.75F },
};
static const f32 kSmashLw[][2] = {
    { 5.61F, 2.34F }, { 5.61F, 2.34F }, { 5.61F, 2.34F }, { 5.61F, 2.34F }, { 5.61F, 2.34F }, { 5.61F, 2.34F }, { 5.61F, 2.34F },
    { 5.61F, 2.34F }, { 5.61F, 2.34F }, { 5.61F, 2.34F }, { 9.12F, 2.35F }, { 10.79F, 2.29F }, { 12.43F, 2.08F }, { 13.93F, 1.96F },
    { 15.16F, 2.04F }, { 15.98F, 2.16F }, { 16.16F, 2.29F }, { 15.94F, 2.41F },
};

// The aerials' Pikmin boxes (claim sm4sh.pikmin.air-boxes): the Pikmin hangs on the fighter (its place is the fighter's), the box's place
// relative to him by the script's clock, rows (forward, up, segment forward, segment up), one table per box id. From the recordings
// nrm_pikmin_air / air2 (no Fox was hit: the places are the game's own list of the swing).
typedef struct AirBox { s32 motion; u32 id; s32 clock0, n; const f32 (*row)[4]; } AirBox;
static const f32 kFairA[][4] = { { 6.26F, 8.04F, 3.01F, 2.93F }, { 9.91F, 3.48F, 4.03F, 1.17F }, { 9.02F, -0.52F, 3.80F, -1.78F } };
static const f32 kUairA[][4] = {
    { -5.02F, 10.61F, -3.01F, 3.29F }, { -0.55F, 12.31F, -1.72F, 4.11F }, { 3.23F, 12.28F, 1.23F, 4.10F }, { 4.13F, 11.70F, 2.13F, 3.74F },
    { 4.56F, 11.26F, 2.86F, 3.31F }, { 4.34F, 11.00F, 3.51F, 2.81F }, { 2.94F, 11.07F, 3.57F, 2.55F }, { 0.71F, 11.52F, 2.85F, 3.15F },
};
static const f32 kDairA[][4] = { { -0.49F, -5.75F, 0.0F, 0.0F } };
static const f32 kDairB[][4] = {
    { -0.48F, -4.75F, -0.02F, -4.49F }, { 0.05F, -5.27F, 0.31F, -4.48F }, { 0.11F, -5.51F, 0.10F, -4.49F }, { -0.00F, -5.62F, -0.13F, -4.50F },
    { -0.01F, -5.68F, -0.25F, -4.49F }, { 0.00F, -5.71F, -0.32F, -4.49F }, { 0.01F, -5.70F, -0.33F, -4.49F },
};
static const f32 kBairA[][4] = { { -6.70F, 1.93F, -3.44F, -2.37F }, { -8.07F, 4.05F, -4.18F, -0.39F }, { -8.16F, 5.94F, -3.82F, 1.75F }, { -7.58F, 7.26F, -2.62F, 3.28F } };
// (clock 0 is the tick the article's script starts: the body's frame 1; the first box is at the script's WAIT)
#define N(a) ((s32)(sizeof(a) / sizeof((a)[0])))
static const AirBox kAir[] = {
    { S4M_ATTACK_AIR_F, 0, 5, N(kFairA), kFairA },   { S4M_ATTACK_AIR_HI, 0, 6, N(kUairA), kUairA }, { S4M_ATTACK_AIR_LW, 0, 7, N(kDairA), kDairA },
    { S4M_ATTACK_AIR_LW, 1, 7, N(kDairB), kDairB }, { S4M_ATTACK_AIR_B, 0, 8, N(kBairA), kBairA },
};

bool sm4sh_pikmin_art_box(const Sm4shExt *x, s32 motion, u32 hb_id, f32 facing, Vec3 body, Vec3 offset, Vec3 *out, Vec3 *sweep)
{
    *sweep = v3(0.0F, 0.0F, 0.0F);
    for (u32 i = 0; i < SM_ARRAY_COUNT(kAir); i++) {
        const AirBox *a = &kAir[i];
        if (a->motion != motion || a->id != hb_id) continue;
        s32 c = (x->art_frame < 0.0F ? 0 : (s32)x->art_frame) - a->clock0;
        c = c < 0 ? 0 : c >= a->n ? a->n - 1 : c;
        *out = v3(body.x + facing * a->row[c][0], body.y + a->row[c][1], body.z);
        *sweep = v3(facing * a->row[c][2], a->row[c][3], 0.0F);
        return true;
    }
    const f32(*t)[2] = NULL;
    s32 n = 0;
    f32 ref_y = 0.0F;   // (the offset the first box of the script has, which the table includes: the up smash's 3.5)
    switch (motion) {
    case S4M_ATTACK_S4: t = kSmashF, n = N(kSmashF); break;
    case S4M_ATTACK_HI4: t = kSmashHi, n = N(kSmashHi), ref_y = 3.5F; break;
    case S4M_ATTACK_LW4: t = kSmashLw, n = N(kSmashLw); break;
    case S4M_CATCH + 4:   // the pummel: the Pikmin holds the fighter 8 in front of Olimar (S4_PIKMIN_HOLD), its box at the script's offset from it
        *out = v3(x->art_origin.x + facing * (S4_PIKMIN_HOLD + offset.z), x->art_origin.y + offset.y, x->art_origin.z);
        return true;
    default: return false;
    }
    s32 c = x->art_frame < 0.0F ? 0 : (s32)x->art_frame;
    if (c >= n) c = n - 1;
    // the script's offset: z forward, y up, from the first box's (the recorded second box of the up smash is 9 forward of the first)
    *out = v3(x->art_origin.x + facing * (t[c][0] + offset.z), x->art_origin.y + t[c][1] + offset.y - ref_y, x->art_origin.z);
    return true;
}

// The dash grab's Pikmin (CatchDash on the body, motion 0x73): thrown from 7.56 behind Olimar, it is 2.48 behind him a tick
// later and 4.0 in front of him from the second tick to the seventh, then it goes on alone, 3.1 a tick and slowing by 0.2
// (claim sm4sh.pikmin.dash-path: the three recordings pikmin_dgrab_{366,372,377} agree to 0.01).
f32 sm4sh_pikmin_dash_x(Sm4shExt *x, f32 fighter_x, f32 facing)
{
    // (the clock is the grab motion's frame: the Pikmin leaves with the press, its script thread starts at frame 8)
    s32 c = x->frame < 0.0F ? 0 : (s32)x->frame;
    if (c == x->art_path_clock && x->art_path_clock >= 0) return x->art_path_x;
    // (one step per clock: the place's history is the state)
    for (s32 k = x->art_path_clock + 1; k <= c; k++) {
        if (k == 0) x->art_path_x = fighter_x - 7.56F * facing;
        else if (k == 1) x->art_path_x = fighter_x - 2.48F * facing;
        else if (k <= 7) x->art_path_x = fighter_x + 4.0F * facing;
        else x->art_path_x += (3.3F - 0.2F * (f32)(k - 7)) * facing;
    }
    x->art_path_clock = c;
    return x->art_path_x;
}

// =====================================================================================================================================
// The party (PB-S4-OLIMAR, claims sm4sh.pikmin.party and .party-*): Olimar's Pikmin as article entities, one weapon of the colour's def
// (sm4sh_match.c pikmin_weapons) per member. Their statuses are the numbers of the probe's items list; what each does is read off the
// recordings (tests/sm4sh/pk_*: the items' place and state per tick). The follow AI of the game's article (its C side answers the MSC's
// queue questions: sys 0x21 selectors 0x3E8 ..) is a fit, not the game's code (divergence sm4sh.pikmin.follow-ai).
// =====================================================================================================================================
#include <math.h>

#include "sm4sh_hit.h"
#include "sm4sh_motion.h"
#include "sm4sh_status.h"
#include "sm4sh_weapon.h"

const char *const kPikminMotionName[S4PIK_MOTIONS] = {
    "Wait1", "Run", "Jump", "Fall", "Landing", "SpNTakenOutStart", "SpNTakenOut", "SpSThrownStart", "SpSThrown", "SpSGrabAttack",
    "SpSLanding", "SpSRemved", "Death", "Damage", "SpHiSet", "SpHiHang", "Run", "SpNLanding",
    "AttackS4SWait", "AttackS4SCharge", "AttackS4SJump", "AttackS4SLanding", "AttackHi4Wait", "AttackHi4Charge", "AttackHi4", "AttackHi4Landing",
    "AttackLw4Wait", "AttackLw4Charge", "AttackLw4", "SpLwRespond", "Wait2", "Wait3", "Wait4", "Wait5", "Wait6", "Walk", "Turn",
    "AirDeath",
};

// The line behind the owner: where the three of the match start stand (pikmin_dgrab_366 tick 193: 8.61, 11.81 and 14.90 behind; further
// members 3.1 apart each), and the gaps the line keeps while it follows (7.56 from the owner, then 13.47 and 6.56: that run's ticks 322 .. 365).
static const f32 kIdleGap[S4PIK_MAX] = { 8.61F, 11.81F, 14.90F, 18.0F, 21.1F, 24.2F };
static const f32 kRunGap[S4PIK_MAX] = { 7.56F, 13.47F, 6.56F, 6.56F, 6.56F, 6.56F };
#define PIK_RUN_MAX 2.55F   // the catch-up's top speed (pikmin_dgrab_366: 2.55 at tick 312, then 1.47 = the owner's run)
#define PIK_RUN_START 1.8F   // (a standing one's first step, then PIK_ACCEL: claim sm4sh.pikmin.follow-motions)
#define PIK_WALK_ACCEL 0.85F
#define PIK_WALK_MAX 3.0F
#define PIK_WALK_BACK_TICKS 14.0F
#define PIK_ACCEL 0.1F      // its acceleration (+0.1 a tick: 1.95, 2.15, 2.35, 2.55 over 306 .. 312)

static f32 clampf(f32 v, f32 lo, f32 hi) { return v < lo ? lo : v > hi ? hi : v; }

static bool is_pik(World *w, Entity *e, const Entity *owner)
{
    if (!sm4sh_is_weapon(e) || sm4sh_cwext(e)->removed || sm4sh_cwext(e)->iint[13]) return false;   // (iint[13]: lost with its owner's KO)
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    return d && d->art == S4ART_PIKMIN && article_owner(w, e) == owner;
}

static bool in_line_st(s32 st) { return st == S4PIK_ST_WAIT || st == S4PIK_ST_WALK || st == S4PIK_ST_TURN || st == S4PIK_ST_RUN; }
// (the line: the ground follow's statuses, and the air follow's: one that jumped or fell after Olimar keeps its place in the line)
static bool in_line(const Sm4shWeaponExt *x) { return in_line_st(x->status) || x->pk_air || x->status == S4PIK_ST_LANDING; }

// --- the line's memory (claims sm4sh.pikmin.owner-class, .air-trail) --------------------------------------------------------------------
// Olimar's class as his line reads it (the article's owner-class native, work 0x1000000E; measured with the systrace over pk_run_follow,
// nrm_pikmin_dash, pk_fol_*): 4 in the air, 3 turning a dash or run round (TurnDash, TurnRun) or in the forward smash, 1 dashing, running,
// braking a run (even at speed 0), in the jump's squat or the dash attack, or moving on the ground in any other status, 0 otherwise.
static u8 owner_class(const Entity *o)
{
    if (o->game != SM_GAME_SM4SH) return o->situation == SM_GROUND ? 0 : 4;
    const Sm4shExt *ox = sm4sh_cext(o);
    if (o->situation != SM_GROUND) return 4;
    const s32 st = ox->status;
    if (st == S4ST_TURN_DASH || st == S4ST_TURN_RUN || st == S4ST_ATTACK_S4) return 3;
    if (st == S4ST_DASH || st == S4ST_RUN || st == S4ST_RUN_BRAKE || st == S4ST_JUMP_SQUAT || st == S4ST_ATTACK_DASH) return 1;
    f32 sp[2] = { 0.0F, 0.0F };
    sm4sh_sum_speed(o, sp);
    return fabsf(sp[0]) > 0.0F ? 1 : 0;
}

static u32 hist_i(const World *w, u32 back, u32 n) { return (u32)(w->tick - back) % n; }

// Olimar's place `back` ticks ago (0: now; at most S4PIK_HIST - 1, and no further back than the line has been with him)
static Vec2 owner_at(const World *w, const Entity *o, u32 back)
{
    const Sm4shExt *ox = sm4sh_cext(o);
    if (back == 0) return (Vec2){ o->posture.pos.x, o->posture.pos.y };
    if (back > ox->pik_hn) back = ox->pik_hn;
    if (back == 0) return (Vec2){ o->posture.pos.x, o->posture.pos.y };
    const u32 i = hist_i(w, back, S4PIK_HIST);
    return (Vec2){ ox->pik_hx[i], ox->pik_hy[i] };
}

// his class `back` ticks ago (1 .. S4PIK_HIST - 1)
static u8 owner_class_at(const World *w, const Entity *o, u32 back)
{
    const Sm4shExt *ox = sm4sh_cext(o);
    if (back > ox->pik_hn) back = ox->pik_hn;
    return back == 0 ? owner_class(o) : ox->pik_hc[hist_i(w, back, S4PIK_HIST)];
}

// the end of last tick's place and class into the ring (his act's start: his place is still last tick's)
static void owner_record(const World *w, Entity *o)
{
    Sm4shExt *ox = sm4sh_ext(o);
    const u32 i = hist_i(w, 1, S4PIK_HIST);
    ox->pik_hx[i] = o->posture.pos.x, ox->pik_hy[i] = o->posture.pos.y;
    ox->pik_hc[i] = owner_class(o);
    if (ox->pik_hn < S4PIK_HIST - 1) ox->pik_hn++;
}

// a Pikmin's own place `back` ticks ago (1 .. S4PIK_TRAIL - 1)
static Vec2 pik_at(const World *w, const Entity *e, u32 back)
{
    const Sm4shWeaponExt *x = sm4sh_cwext(e);
    const u32 i = hist_i(w, back, S4PIK_TRAIL);
    return (Vec2){ x->pk_hx[i], x->pk_hy[i] };
}

// A member's place in the line: how many of the line have an earlier sequence number.
static s32 pik_rank(World *w, const Entity *me, const Entity *owner)
{
    s32 rank = 0, seq = sm4sh_cwext(me)->iint[0];
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *o = &w->entities[i];
        if (o == me || !is_pik(w, o, owner)) continue;
        const Sm4shWeaponExt *x = sm4sh_cwext(o);
        if (in_line(x) && x->iint[0] < seq) rank++;
    }
    return rank;
}

static Entity *pik_in_rank(World *w, const Entity *owner, s32 rank)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *o = &w->entities[i];
        if (is_pik(w, o, owner) && in_line(sm4sh_cwext(o)) && pik_rank(w, o, owner) == rank) return o;
    }
    return NULL;
}

static s32 pik_def_of(const Sm4shChar *ch, u32 col)
{
    for (u32 i = 0; i < ch->nweapons; i++)
        if (ch->weapons[i].art == S4ART_PIKMIN && (u32)ch->weapons[i].pgroup == col) return (s32)i;
    return -1;
}

static void pik_status(World *w, Entity *e, s32 st, s32 motion)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->status = st;
    x->status_frame = 0.0F;
    x->motion = -1;   // (a new status restarts its motion even when it is the one it had)
    hitbox_clear_all(&e->hit);   // (a status change ends the last status's boxes)
    sm4sh_weapon_motion_start(w, e, motion);
}

static s32 pik_next_seq(World *w, const Entity *o)
{
    s32 m = 0;
    for (s32 i = 0; i < w->nentities; i++)
        if (is_pik(w, &w->entities[i], o) && sm4sh_cwext(&w->entities[i])->iint[0] >= m) m = sm4sh_cwext(&w->entities[i])->iint[0] + 1;
    return m;
}

// A Pikmin of colour `col` at (px, py) in `status`, last in the line.
static Entity *pik_make(World *w, Entity *o, u32 col, f32 px, f32 py, s32 status, s32 motion)
{
    const Sm4shChar *ch = sm4sh_char(w, o);
    s32 def = pik_def_of(ch, col);
    if (def < 0 || sim_ofc(w)->entity_cap - w->nentities < 2) return NULL;
    s32 seq = pik_next_seq(w, o);
    u32 *serial = sm4sh_weapon_serial(w);
    Entity *e = article_spawn(w, &kSm4shGame, o, ch->weapons[def].kind, (*serial)++, 0);
    if (!e) return NULL;
    memset(e->game_ext, 0, sizeof e->game_ext);
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->magic = S4_WEAPON_MAGIC;
    x->def = (u8)def;
    x->chr = o->fighter.chr;
    x->lr = (s8)o->posture.facing;
    x->situation = 0;
    x->status = status;
    x->prev_status = x->next_status = -1;
    x->atk_mul = 1.0F;
    x->move = -1;
    x->motion = -1;
    x->rate = 1.0F;
    x->iint[0] = seq;
    x->iint[1] = (s32)col;
    e->posture.facing = x->lr;
    e->posture.pos = e->posture.pos_prev = v3(px, py, o->posture.pos.z);
    for (u32 i = 0; i < S4PIK_TRAIL; i++) x->pk_hx[i] = px, x->pk_hy[i] = py;
    e->situation = SM_GROUND;
    for (u32 i = 0; i < SM_HITBOXES; i++) hitbox_clear_records(&e->hit.hb[i]);
    sm4sh_weapon_motion_start(w, e, motion);
    x->created = 1;
    return e;
}

u8 sm4sh_pikmin_lead(const Sm4shExt *x) { return x->pik_n ? x->pik_col[0] : 0; }

ScriptId sm4sh_pikmin_script(const Sm4shMotionDef *m, const Sm4shExt *x)
{
    u8 c = sm4sh_pikmin_lead(x);
    return c > 0 && c <= 4 && m->art_c[c - 1] ? m->art_c[c - 1] : m->art;
}

// The Pluck's test (claim sm4sh.pikmin.pluck-rule): the game's ArticleModule is_generatable(0) is "fewer than the article's limit (3) of this
// owner's article 0 are live" (read from the game's code and its article table: the Pikmin article's entry says 3; pk_pluck_edge: refused with 3
// live, allowed with 2 after one fell out of the blast zone). A thrown or returning Pikmin is live; one the stage lost is not.
static s32 pik_live(World *w, Entity *o)
{
    s32 n = 0;
    for (s32 i = 0; i < w->nentities; i++)
        if (is_pik(w, &w->entities[i], o)) n++;
    return n;
}

bool sm4sh_pikmin_room(World *w, Entity *owner)
{
    return pik_live(w, owner) < S4PIK_LIVE_MAX;
}

// His KO takes the line with him, and he comes back without one (claim sm4sh.pikmin.ko-line: pk_fol_ko, none at his rebirth or after it; a
// Pluck makes the line again). On his Dead status's tick each of his Pikmin in the air goes to status 31 (Fall, falling from rest 0.07 a tick
// faster) and after a random 1 .. 16 ticks dies (status 30, AirDeath: pk_fol_ko 7 and 16, pk_fol_knock 4 and 4, pk_fol_dashturn 8,
// pk_run_follow 1); the game's draw is its own random, ours a hash of the tick and the Pikmin's slot. One on the floor dies at once (the ground
// Death motion: not recorded, the motion table's). The rest (a latched one, a thrown one) are gone at once, as before R10-S4-PIKMIN2 every one was.
#define PIK_LOST_MAX 16u
void sm4sh_pikmin_reset(World *w, Entity *owner)
{
    Sm4shExt *x = sm4sh_ext(owner);
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!is_pik(w, e, owner)) continue;
        Sm4shWeaponExt *px = sm4sh_wext(e);
        const bool air = px->pk_air || px->status == S4PIK_ST_FALL || px->status == S4PIK_ST_AIR_JUMP || px->status == S4PIK_ST_LAND;
        if (!(in_line(px) || air || px->status == S4PIK_ST_KNOCKED)) {
            px->removed = 1;
            continue;
        }
        if (px->status == S4PIK_ST_KNOCKED) continue;   // (already dying)
        px->iint[13] = 1;
        px->speed[0] = px->speed[1] = 0.0F;
        px->pk_air = 0;
        if (air) {
            u32 h = (w->tick + 1u) * 2246822519u ^ (u32)(i + 1) * 3266489917u;
            h ^= h >> 13;
            px->iint[14] = 1 + (s32)((h >> 4) % PIK_LOST_MAX);
            pik_status(w, e, S4PIK_ST_LOST, S4PIK_M_FALL);   // (on the tick his Dead status starts, after the Pikmin's own: the fall shows from the next, pk_fol_ko 418 -> 419)
        } else {
            px->iint[12] = 0;
            pik_status(w, e, S4PIK_ST_KNOCKED, S4PIK_M_DEATH);
        }
    }
    x->pik_n = 0;
    x->pik_hn = 0;
    x->pik_away = 0;
}

static void pik_init(World *w, Entity *o)
{
    Sm4shExt *x = sm4sh_ext(o);
    f32 dir = -(f32)o->posture.facing;
    for (u32 k = 0; k < 3; k++) pik_make(w, o, k, o->posture.pos.x + dir * kIdleGap[k], o->posture.pos.y, S4PIK_ST_WAIT, S4PIK_M_WAIT);
    x->pik_n = 3;
    x->pik_hn = 0;
    x->pik_next = 3;   // (the order red, yellow, blue, white, purple: the next to be plucked is the white one)
    x->pik_init = 1;
}

// The Pluck (claims sm4sh.pikmin.pluck-rule, .pluck-hop): the Pikmin is made on the special's first tick 3 in front of Olimar (status 3, 4 ticks), hops
// behind him over 43 ticks (status 4: 0.21 a tick back, up 2.0 slowing by 0.1 a tick, down to 1.45 a tick), lands 6 behind him (status 5, 24 ticks)
// and walks to the end of the line (accelerating 0.135 a tick). The colour is the next of the order (pk_pluck_edge cannot show it: inferred).
void sm4sh_pikmin_pluck(World *w, Entity *o)
{
    Sm4shExt *x = sm4sh_ext(o);
    if (!x->pik_init || pik_live(w, o) >= S4PIK_LIVE_MAX) return;
    u32 col = x->pik_next % S4PIK_COLOURS;
    x->pik_next = (u8)((col + 1) % S4PIK_COLOURS);
    Entity *e = pik_make(w, o, col, o->posture.pos.x + (f32)o->posture.facing * 3.0F, o->posture.pos.y, S4PIK_ST_PLUCK_START, S4PIK_M_TAKEN_START);
    if (e) {
        sm4sh_wext(e)->ifloat[2] = o->posture.pos.y;   // (the floor it lands on)
        sm4sh_wext(e)->iint[2] = 2;   // (a plucked one: its walk into the line is its own)
    }
}

static Entity *nearest_foe(World *w, const Entity *o, f32 px, f32 py, f32 reach_x, f32 lo, f32 hi)
{
    Entity *best = NULL;
    f32 bd = 1e9F;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *v = &w->entities[i];
        if (v == o || v->kind != SM_KIND_FIGHTER || v->game != SM_GAME_SM4SH || v->fighter.port == o->fighter.port) continue;
        f32 dx = v->posture.pos.x - px, dy = py - v->posture.pos.y;
        if (fabsf(dx) > reach_x || dy < lo || dy > hi) continue;
        if (fabsf(dx) < bd) bd = fabsf(dx), best = v;
    }
    return best;
}

// The side special (claim sm4sh.pikmin.throw): the lead leaves the line at the special's first tick (state 20, motion SpSThrownStart: the offsets
// from Olimar of pk_throw_far / pk_throw_hit), flies from the tick the flag 0x2100000D comes (the script's frame 8): 1.8 a tick for 30 ticks on a
// parabola (vy 1.03, -0.07 a tick), lands sliding 7.2 on (state 22, 30 ticks) and walks back to the end of the line. A fighter in its way takes it:
// it latches there and its SpSGrabAttack script hits every 32 ticks (the thrown hit of SpSThrown is not made: pk_throw_hit shows 1.155 every
// 32 ticks from 415 and no 7.8).
static const f32 kThrowStart[8][2] = { { 0.0F, 0.0F }, { -6.95F, 1.13F }, { -2.17F, 1.78F }, { -2.60F, 1.50F }, { -2.26F, 1.00F }, { -1.44F, 1.26F }, { 0.15F, 2.38F }, { 0.41F, 6.48F } };
// (the landing's slide, pk_throw_far 428 .. 437: 5.94 -> 13.14, 1.6, 1.4 .. 0.2: S4PIK_ST_THROWN_LAND)
#define PIK_THROW_V 1.8F
#define PIK_THROW_VY 1.03F
#define PIK_THROW_G 0.07F
#define PIK_THROW_FALL 1.5F   // (the fall speed of a thrown Pikmin over the void: pk_pluck_edge 395 .. 424, -1.5 a tick)
#define PIK_RETURN_MAX 1.25F   // the way back (pk_throw_far 458 ..: +0.025 a tick up to 1.25, state 1 for the first 14)
#define PIK_RETURN_ACCEL 0.025F
#define PIK_PLUCK_ACCEL 0.135F   // a plucked one walks into the line (pk_pluck_edge 591 ..: +0.135 a tick)
#define PIK_PLUCK_GAP 6.09F      // and stops this far behind the last of the line (pk_pluck_edge 603: 6.09; one recording)

static void pik_throw_start(World *w, Entity *o)
{
    Entity *e = pik_in_rank(w, o, 0);
    if (!e) return;
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->instance = sm4sh_cext(o)->attack_instance;   // (the throw's use: its latch's staleness, pik_latch)
    x->lr = (s8)o->posture.facing;
    e->posture.facing = x->lr;
    pik_status(w, e, S4PIK_ST_THROWN_START, S4PIK_M_THROWN_START);
    x->speed[0] = x->speed[1] = 0.0F;
}

static void pik_flight_start(World *w, Entity *e, const Entity *o)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    f32 dir = (f32)o->posture.facing;
    e->posture.pos.x = o->posture.pos.x + dir * 9.0F;
    e->posture.pos.y = o->posture.pos.y - 1.0F;
    x->speed[0] = PIK_THROW_V * dir;
    x->speed[1] = PIK_THROW_VY;
    x->ifloat[2] = o->posture.pos.y;   // (the floor it lands on: the one of the throw)
    pik_status(w, e, S4PIK_ST_FLIGHT, S4PIK_M_THROWN);
}

#define PIK_LATCH_MOVE 0x20153   // (a latch's staleness identity: no motion, not an approximate special's 0x10000 | n)

static void pik_latch(World *w, Entity *e, Entity *v)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->iint[3] = entity_index(w, v) + 1;
    x->ifloat[0] = -0.14F;   // (59.86 on Fox at 60.0; claim sm4sh.pikmin.latch)
    x->ifloat[1] = 8.1F;   // (Fox's body: 8.13 at the latch, 5.7 .. 8.4 as his animation moves; claim sm4sh.pikmin.latch)
    pik_status(w, e, S4PIK_ST_LATCH, S4PIK_M_GRAB_ATTACK);
    x->speed[0] = x->speed[1] = 0.0F;
    x->iint[6] = 0;   // (the loops of its attack script)
    x->iint[9] = 0;
    // Its bites' staleness is fixed as it latches, by the latches before it, and the latch is one use in Olimar's queue; the bites add none
    // (claim sm4sh.pikmin.latch-stale: pk_lw_recall and pk_lead_colour, the first one latched bites 1.155 (fresh) to the end, the second
    // 1.012 (one use before it), the third 0.928 (two)). Each latch is a use of its own: the throw's attack instance.
    Entity *o = article_owner(w, e);
    x->move = PIK_LATCH_MOVE;
    x->ifloat[7] = o ? sm4sh_stale_take(o, PIK_LATCH_MOVE, (u32)x->instance) : 1.05F;
}

#define PIK_LATCH_BODY_DX 0.0F   // (the latched one's place from its victim's first hurtbox's middle: pk_latch_attack 400 .. 494, 0.02 and 0.38)
#define PIK_LATCH_BODY_DY 0.38F
// Where a latched Pikmin is: on its victim's body, the middle of the victim's first hurtbox (Fox's waist, bone 3) 0.38 up (pk_latch_attack 400 .. 494:
// 0.15 from it over the jab, the smash and the waits; claim sm4sh.pikmin.latch-knock). Before, a fixed place over the victim's: the victim's
// swings went by it. Another game's victim, or one with no hurtbox placed, keeps the fixed place (claim sm4sh.pikmin.latch).
static void pik_latch_place(Entity *e, const Entity *v)
{
    const Sm4shWeaponExt *x = sm4sh_cwext(e);
    const Hurtbox *hu = v->game == SM_GAME_SM4SH && v->hit.body.nhurt ? &v->hit.hurt[0] : NULL;
    if (hu && (hu->wa.x != 0.0F || hu->wa.y != 0.0F || hu->wb.x != 0.0F || hu->wb.y != 0.0F)) {
        e->posture.pos.x = 0.5F * (hu->wa.x + hu->wb.x) + PIK_LATCH_BODY_DX * (f32)v->posture.facing;
        e->posture.pos.y = 0.5F * (hu->wa.y + hu->wb.y) + PIK_LATCH_BODY_DY;
        return;
    }
    e->posture.pos.x = v->posture.pos.x + x->ifloat[0];
    e->posture.pos.y = v->posture.pos.y + x->ifloat[1];
}

// The staleness a latched Pikmin's bites deal (its latch's: above); false for any other Pikmin's hit.
bool sm4sh_pikmin_stale(const World *w, const Entity *e, f32 *s)
{
    if (!sm4sh_pikmin_latched(w, e) || sm4sh_cwext(e)->ifloat[7] <= 0.0F) return false;
    *s = sm4sh_cwext(e)->ifloat[7];
    return true;
}

// A latched Pikmin lets go 360 ticks after it latched, 11 attacks when nothing holds its clock (claim sm4sh.pikmin.let-go; pk_latch_long: the hits 415 .. 735 every 32, then at frame 8 of the 12th
// loop, 758, it hops off backward, 0.4 a tick and 1.23 up less 0.07 a tick, facing Olimar's way back, lands (SpSLanding, 799) and walks back)
#define PIK_KNOCK_TICKS 35   // (a knocked-off Pikmin's fall, its stop not counted: pk_latch_attack 507 .. 540, gone at 541; one lost with Olimar the same)
#define PIK_GROUND_DEATH_TICKS 65   // (the ground Death: its effect at frame 59, AirDeath's at 29 of 35; not recorded)
#define PIK_KNOCK_PUSH 0.5F   // (the knock's own push on the first two ticks of its death: 0.9 for the red one's 0.4)
// Each colour's death speed: the AirDeath and Death game scripts' unk_D3D9401B (back a tick, up), red, yellow, blue, white, violet; the blue
// one's Death has 1.5 up (pk_fol_ko: the yellow one 0.3 and 1.83 = 1.9 - 0.07, the blue one 0.6 and 1.33; claim sm4sh.pikmin.death-motion)
static const f32 kDeathSpeed[S4PIK_COLOURS][3] = {
    { 0.4F, 1.8F, 1.8F }, { 0.3F, 1.9F, 1.9F }, { 0.6F, 1.4F, 1.5F }, { 0.2F, 1.9F, 1.9F }, { 0.8F, 1.2F, 1.2F },
};
#define PIK_LATCH_TICKS 360.0F   // (11 loops of 32 and 8 frames: 398 -> 758)
static void pik_let_go(World *w, Entity *e, const Entity *v)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    f32 lr = (f32)x->lr;
    e->posture.pos = v3(v->posture.pos.x + 0.432F * lr, v->posture.pos.y + 6.188F, 0.0F);
    x->lr = (s8)-x->lr;   // (it turns to Olimar's way back: the hop is backward)
    e->posture.facing = x->lr;
    x->speed[0] = 0.4F * lr;
    x->speed[1] = 1.23F;
    pik_status(w, e, S4PIK_ST_LET_GO, S4PIK_M_REMOVED);
}

// The up special (claim sm4sh.pikmin.winged): the party gathers on Olimar (state 54, 9 ticks from above him), hangs on him (55, then 56) and lets
// go as he nears the ground (pk_hi_air: the three at his place within 0.2, the drop at his height 7.8 .. 5.4).
static const f32 kHiGather[3][4][2] = {   // [rank][tick 0..3] { x, y } from Olimar (pk_hi_air 325 .. 328; the rest hang at his place)
    { { 0.0F, 9.52F }, { 0.0F, 4.68F }, { 0.0F, 1.81F }, { 0.0F, 0.13F } },
    { { 0.0F, 7.74F }, { -0.4F, 3.61F }, { -0.64F, 1.17F }, { -0.78F, -0.26F } },
    { { 0.0F, 5.27F }, { 0.4F, 2.12F }, { 0.64F, 0.28F }, { 0.78F, -0.79F } },
};
static const f32 kHiDrop[3] = { 3.56F, -0.51F, -4.44F };   // (where they land beside him: pk_hi_air 400)

// The lift (claim sm4sh.pikmin.winged-lift): the gravity energy starts at the speed the party gives and falls by Olimar's 0.068 a tick to a
// glide at -0.8 (pk_hi_air with three Pikmin: 1.8 at the status's first tick, 1.732, 1.664 ..., apex 39.22 at 352, -0.8 from 363). The speed by
// the count is vl group 14's column 1 (4 rows: 1.8, 3.0, 1.4, 1.8); only three Pikmin were recorded (the other plucks were refused), so the
// rows by count are inferred (divergence sm4sh.pikmin.winged-count).
static f32 hi_lift(u32 n) { (void)n; return 1.8F; }   // (the same with one, two and three Pikmin: pk_hi_one, pk_hi_two, pk_hi_air)

// Winged Pikmin's numbers: Olimar's vl group 14, row 0, the columns his MSC reads as 0x7000000 | column (pikmin.mscsb script_2286, the glide's
// steering; script_2274, the fuel's end).
enum {
    HI_VL = 14,
    HI_X_ACC = 3, HI_X_ACC_N = 4, HI_X_MAX = 5, HI_X_MAX_N = 6, HI_X_BRAKE = 7,   // 0.04, 0.005, 1.65, 0.3, 0.02
    HI_Y_ACC = 8, HI_Y_ACC_N = 9, HI_Y_MAX = 10, HI_PULL = 12, HI_PULL_N = 13,    // 0.1, 0.02, 1.1, 0.04, 0.008
    HI_GLIDE = 14, HI_Y_MAX_N = 15,                                               // 0.8, 0.2
    HI_FUEL = 20, HI_REFILL = 22,                                                 // 140, 0.7
};
#define PIK_FUEL_ID 0x2Fu   // (Olimar's instance float 0x2F: the glide's fuel)

static f32 hi_vl(World *w, Entity *o, u32 col) { return sm4sh_vl(w, o, sm4sh_char(w, o), HI_VL, col); }

static f32 *pik_fuel(World *w, Entity *o)
{
    Sm4shExt *x = sm4sh_ext(o);
    for (u32 pass = 0; pass < 2; pass++)
        for (u32 i = 0; i < 8; i++)
            if (x->mw.ifloat_id[i] == PIK_FUEL_ID + 1u || (pass && x->mw.ifloat_id[i] == 0)) {
                if (pass && x->mw.ifloat_id[i] == 0) x->mw.ifloat_id[i] = PIK_FUEL_ID + 1u, x->mw.ifloat[i] = hi_vl(w, o, HI_FUEL);
                return &x->mw.ifloat[i];
            }
    return NULL;
}

// The fuel (claim sm4sh.pikmin.winged-fuel): full at column 20 (140); every tick of the up special's statuses (the lift 0x154, the glide
// 0x15B, its landing 0x15C, the tired fall 0x15D) burns 1, every other tick gives back column 22 (0.7), from no less than 0, to the full
// 140, in the air too. The glide's main (script_2274) ends it at 0 or less (0x15D). pk_hi_refill: 140 at 380, read 111 at 409, 79 at the
// landing 441; 74 at the next start 480 (60 after the landing's 19 ticks, then 20 of Wait at 0.7); 41.3 at 620 (the landing left -6: 0,
// then 59 x 0.7); 100.8 at 820 (the tired fall's landing at 675: 144 x 0.7). pk_hi_ground's second flight out of a jump: 35.9 at 530
// (36 at the landing 484, -19, then 0.7 for 33 ticks on the ground and in the air), so its glide tires at 566.
static void pik_fuel_tick(World *w, Entity *o)
{
    Sm4shExt *x = sm4sh_ext(o);
    f32 *f = pik_fuel(w, o);
    if (!f) return;
    if (x->status == 0x154 || x->status == 0x15B || x->status == 0x15C || x->status == 0x15D) {
        *f -= 1.0F;
        return;
    }
    f32 full = hi_vl(w, o, HI_FUEL), v = *f + hi_vl(w, o, HI_REFILL);
    *f = v < 0.0F ? 0.0F : v > full ? full : v;
}

static void pik_hi(World *w, Entity *o)
{
    Sm4shExt *x = sm4sh_ext(o);
    pik_fuel_tick(w, o);
    if (x->status == 0x154 && !x->pik_away) {
        Sm4shEnergy *g = &x->en[S4_KE_GRAVITY];
        g->speed[1] = hi_lift(0);
        g->accel[1] = -0.068F;
        g->stable[1] = 0.8F;
        // (from the ground too: its init's script_20(2) puts him in the air, and the lift carries him up from the first tick, sp_pikmin_hi 380 ..
        // 390: 1.8, y 14.3; the approximate special's kinetic was set up on the ground first, so the gravity energy was never on and he stood;
        // S4P-G4, playtest 2026-12-20 villager-olimar note 3)
        sm4sh_energy_enable(o, S4_KE_GRAVITY, true);
        sm4sh_energy_enable(o, S4_KE_MOTION, false);
        for (s32 i = 0; i < w->nentities; i++) {
            Entity *e = &w->entities[i];
            if (!is_pik(w, e, o) || !in_line(sm4sh_cwext(e))) continue;
            sm4sh_wext(e)->ifloat[3] = (f32)pik_rank(w, e, o);
            sm4sh_wext(e)->ifloat[2] = e->posture.pos.y;   // (the floor it will drop to: where the line stands)
            pik_status(w, e, S4PIK_ST_HI_SET, S4PIK_M_HI_SET);
        }
    }
    if (x->status == 0x15B) {
        // The glide's steering (pikmin.mscsb script_2286; claims sm4sh.pikmin.winged-lift, winged-steer), n the Pikmin that hang on him (the
        // game's status float 7; three when none is counted): the stick's y past 0.1 pulls up by column 8 x y less column 9 x n (at least
        // column 8 / 10) to column 10 less column 15 x n (0.5 with three), past -0.1 down by column 8 x y to -column 10; let go, the party's
        // pull is column 12 and column 13 x n (0.064 with three, 0.056 with two, 0.048 with one) to the glide's -column 14. Either way column
        // 13 x n more down. The stick's x past 0.1 adds column 3 x x less column 4 x n (0.025 a tick with three) to a speed held within
        // column 5 less column 6 x n (0.75), let go it brakes by column 7 (0.02). pk_hi_ground 411 .. 438 (1, 1): energy 1 -0.14 -> +0.292,
        // +0.016 a tick; energy 3 0.05 -> 0.725.
        s32 n = 0;
        for (s32 i = 0; i < w->nentities; i++) {
            Entity *e = &w->entities[i];
            s32 st = is_pik(w, e, o) ? sm4sh_cwext(e)->status : -1;
            if (st >= S4PIK_ST_HI_SET && st <= S4PIK_ST_HI_HANG) n++;
        }
        f32 fn = (f32)(n > 0 ? n : 3);
        f32 sx = x->pad.stick[0], sy = x->pad.stick[1];
        f32 ya = hi_vl(w, o, HI_Y_ACC), ymin = ya * 0.1F, acc, lim;
        if (sy > 0.1F) {
            acc = ya * sy - hi_vl(w, o, HI_Y_ACC_N) * fn;
            if (acc < ymin) acc = ymin;
            lim = hi_vl(w, o, HI_Y_MAX) - hi_vl(w, o, HI_Y_MAX_N) * fn;
            if (lim < ymin) lim = ymin;
        } else if (sy < -0.1F) {
            acc = ya * sy;
            lim = -hi_vl(w, o, HI_Y_MAX);
        } else {
            acc = -hi_vl(w, o, HI_PULL);
            lim = -hi_vl(w, o, HI_GLIDE);
        }
        acc -= hi_vl(w, o, HI_PULL_N) * fn;
        Sm4shEnergy *g = &x->en[S4_KE_GRAVITY];
        g->accel[1] = acc;
        g->stable[1] = lim < 0.0F ? -lim : 0.8F;
        if (lim > 0.0F && g->speed[1] > lim) g->speed[1] = lim;   // (the climb's top: never reached in the recordings)
        Sm4shEnergy *st = &x->en[S4_KE_STOP];
        f32 v = st->speed[0], xa = hi_vl(w, o, HI_X_ACC), xmin = xa * 0.1F;
        f32 cap = hi_vl(w, o, HI_X_MAX) - hi_vl(w, o, HI_X_MAX_N) * fn, step = xa * fabsf(sx) - hi_vl(w, o, HI_X_ACC_N) * fn;
        if (cap < xmin) cap = xmin;
        if (step < xmin) step = xmin;
        if (fabsf(sx) > 0.1F) {
            f32 d = sx > 0.0F ? 1.0F : -1.0F;
            if (v * d > cap) v = v * d - 0.015F > cap ? v - 0.015F * d : cap * d;   // (a carried speed past the cap eases back: 550 .. 554, -0.805 -> -0.75)
            else v = v * d + step > cap ? cap * d : v + step * d;
        } else {
            f32 b = hi_vl(w, o, HI_X_BRAKE);
            v = v > b ? v - b : v < -b ? v + b : 0.0F;
        }
        st->speed[0] = v;
        st->accel[0] = st->brake[0] = 0.0F;
        sm4sh_energy_enable(o, S4_KE_STOP, true);
        sm4sh_energy_enable(o, S4_KE_CONTROL, false);
    }
    if (x->status == 0x154) x->pik_away = 1;
}

// =====================================================================================================================================
// The smashes' Pikmin and the Whistle's call, as shown (S4P-G4; playtest 2026-12-20, villager-olimar notes 4 .. 6: the smashes' Pikmin did not
// move, the Whistle left the latched ones on). The smash's boxes stay the body's article thread (sm4sh_pikmin_art_box); the lead Pikmin
// itself now goes through the move: it steps to its place by Olimar at the smash's start (2 ticks), waits there (its Charge motion while he
// holds), and from the tick the article script starts (Sm4shMotionDef.art_start) follows the recorded path, relative to Olimar's place then,
// on its own clock: Olimar's motion may end before it lands. Then it walks back to the end of the line (claim sm4sh.pikmin.smash-path).
// Paths: tests/sm4sh/pikmin_smash_f / _hi / _lw, the items list's place from the state change (16, 28, 19) on, less Olimar's place.
static const f32 kSmashFPath[][2] = {
    { 4.00F, 0.00F }, { 4.00F, 0.70F }, { 4.00F, 0.70F }, { 4.00F, 0.70F }, { 4.00F, 0.70F }, { 4.00F, 0.70F }, { 4.00F, 0.70F },
    { 4.00F, 0.70F }, { 4.00F, 0.70F }, { 4.00F, 0.70F }, { 4.00F, 0.70F }, { 4.00F, 0.70F }, { 7.00F, 0.70F }, { 9.82F, 1.34F },
    { 12.46F, 1.92F }, { 14.92F, 2.44F }, { 17.20F, 2.90F }, { 19.30F, 3.30F }, { 21.22F, 3.64F }, { 22.96F, 3.92F }, { 24.52F, 4.14F },
    { 25.90F, 4.30F }, { 27.10F, 4.40F }, { 28.12F, 4.44F }, { 28.96F, 4.42F }, { 29.62F, 4.34F }, { 30.12F, 4.20F }, { 30.62F, 4.00F },
    { 31.12F, 3.74F }, { 31.62F, 3.42F }, { 32.12F, 3.04F }, { 32.62F, 2.60F }, { 33.12F, 2.10F }, { 33.62F, 1.54F }, { 34.12F, 0.92F },
    { 34.62F, 0.24F }, { 34.92F, 0.00F }, { 35.02F, 0.00F },
};
static const f32 kSmashHiPath[][2] = {
    { 0.00F, 5.00F }, { 0.00F, 5.00F }, { 0.00F, 5.00F }, { 0.00F, 5.00F }, { 0.00F, 5.00F }, { 0.00F, 5.00F }, { 0.00F, 5.00F },
    { 0.00F, 5.00F }, { 0.00F, 5.00F }, { 0.00F, 5.00F }, { 0.00F, 7.55F }, { 0.00F, 9.85F }, { 0.00F, 11.90F }, { 0.00F, 13.70F },
    { 0.00F, 15.25F }, { 0.00F, 16.55F }, { 0.00F, 17.60F }, { 0.00F, 18.40F }, { 0.00F, 18.95F }, { 0.00F, 19.25F }, { 0.00F, 19.30F },
    { 0.00F, 19.10F }, { -0.10F, 18.65F }, { -0.20F, 17.95F }, { -0.30F, 17.00F }, { -0.40F, 15.80F }, { -0.50F, 14.35F },
    { -0.60F, 12.65F }, { -0.70F, 10.70F }, { -0.80F, 8.50F }, { -0.90F, 6.05F }, { -1.00F, 3.35F }, { -1.10F, 0.55F }, { -1.10F, 0.00F },
    { -1.60F, 0.00F }, { -2.10F, 0.00F }, { -2.10F, 0.00F }, { -2.10F, 0.00F }, { -2.10F, 0.00F }, { -2.10F, 0.00F }, { -2.10F, 0.00F },
    { -2.60F, 0.00F }, { -3.10F, 0.00F }, { -3.60F, 0.00F }, { -3.60F, 0.00F }, { -3.60F, 0.00F },
};
static const f32 kSmashLwPath[][2] = {
    { 4.00F, 0.00F }, { 4.00F, 0.00F }, { 4.00F, 0.00F }, { 4.00F, 0.00F }, { 4.00F, 0.00F }, { 4.00F, 0.00F }, { 4.00F, 0.00F },
    { 4.00F, 0.00F }, { 4.00F, 0.00F }, { 4.00F, 0.00F }, { 6.99F, 0.00F }, { 8.64F, 0.00F }, { 10.26F, 0.00F }, { 11.75F, 0.00F },
    { 12.98F, 0.00F }, { 13.84F, 0.00F }, { 14.23F, 0.00F }, { 14.37F, 0.00F }, { 14.49F, 0.00F }, { 14.60F, 0.00F }, { 14.71F, 0.00F },
    { 14.80F, 0.00F }, { 14.89F, 0.00F }, { 14.97F, 0.00F }, { 15.04F, 0.00F }, { 15.11F, 0.00F }, { 15.17F, 0.00F }, { 15.22F, 0.00F },
    { 15.27F, 0.00F }, { 15.31F, 0.00F }, { 15.35F, 0.00F }, { 15.38F, 0.00F }, { 15.41F, 0.00F }, { 15.43F, 0.00F }, { 15.45F, 0.00F },
    { 15.47F, 0.00F }, { 15.48F, 0.00F }, { 15.49F, 0.00F }, { 15.49F, 0.00F }, { 15.50F, 0.00F },
};
static const f32 kRecallBump[30] = {
    0.00F, 2.90F, 5.68F, 8.35F, 10.90F, 13.32F, 15.62F, 17.78F, 19.80F, 21.68F, 23.40F, 24.97F, 26.36F, 27.58F, 28.60F, 29.43F, 30.05F, 30.43F, 30.57F, 30.43F, 30.00F, 29.25F, 28.13F, 26.58F, 24.56F, 21.95F, 18.62F, 14.33F, 8.60F, 0.00F,
};
#define PIK_S4_LAND_K 35        // (the forward smash's landing: state 17 from the path's row 35)
#define PIK_S4_LAND_TICKS 90    // (it stands where it landed: 70 ticks and more in pikmin_smash_f, which ends there; the rest inferred)
#define PIK_HI4_LAND_K 33       // (the up smash's landing: state 29 from row 33, walking back from row 46)
// The Whistle's call (claim sm4sh.pikmin.recall): at the down special's frame 12 each Pikmin latched on a fighter or lying where it landed
// answers (state 25, SpLwRespond, 17 ticks where it is), then jumps back to Olimar in 29 ticks (state 26): x straight to its place behind
// him, y from its height to 2.86 over his floor plus a bump, the same for every height (pk_lw_recall: three Pikmin at 4.1, 5.6 and 14.2
// fit to 0.01); it lands (state 10, 2 ticks down to the floor) and joins the line. The places behind him by the order they answered.
#define PIK_RESPOND_TICKS 17
#define PIK_RECALL_TICKS 29
static const f32 kRecallGap[S4PIK_MAX] = { 7.24F, 9.28F, 13.57F, 16.6F, 19.7F, 22.8F };

static bool pik_smash_wait(s32 st) { return st == S4PIK_ST_S4_WAIT || st == S4PIK_ST_HI4_WAIT || st == S4PIK_ST_LW4_WAIT; }

// Olimar's smash: 0 forward, 1 up, 2 down; -1 none.
static s32 owner_smash(s32 st)
{
    if (st >= S4ST_ATTACK_S4_START && st <= S4ST_ATTACK_S4) return 0;
    if (st >= S4ST_ATTACK_HI4_START && st <= S4ST_ATTACK_HI4) return 1;
    if (st >= S4ST_ATTACK_LW4_START && st <= S4ST_ATTACK_LW4) return 2;
    return -1;
}

static void pik_smash(World *w, Entity *o)
{
    Sm4shExt *x = sm4sh_ext(o);
    s32 sm = owner_smash(x->status);
    Entity *p = NULL;
    for (s32 i = 0; i < w->nentities && !p; i++)
        if (is_pik(w, &w->entities[i], o) && pik_smash_wait(sm4sh_cwext(&w->entities[i])->status)) p = &w->entities[i];
    if (sm < 0) {
        if (p) {   // (the smash ended before the throw, a hit or a shield: back into the line)
            sm4sh_wext(p)->iint[2] = 1;
            pik_status(w, p, S4PIK_ST_WALK, S4PIK_M_RUN);
        }
        return;
    }
    static const s32 kWait[3][2] = { { S4PIK_ST_S4_WAIT, S4PIK_M_S4_WAIT }, { S4PIK_ST_HI4_WAIT, S4PIK_M_HI4_WAIT }, { S4PIK_ST_LW4_WAIT, S4PIK_M_LW4_WAIT } };
    static const s32 kGo[3][2] = { { S4PIK_ST_S4_JUMP, S4PIK_M_S4_JUMP }, { S4PIK_ST_HI4, S4PIK_M_HI4 }, { S4PIK_ST_LW4, S4PIK_M_LW4 } };
    static const s32 kCharge[3] = { S4PIK_M_S4_CHARGE, S4PIK_M_HI4_CHARGE, S4PIK_M_LW4_CHARGE };
    static const s32 kHold[3] = { S4ST_ATTACK_S4_HOLD, S4ST_ATTACK_HI4_HOLD, S4ST_ATTACK_LW4_HOLD };
    if (!p && x->status_age == 0 && (x->status == S4ST_ATTACK_S4_START || x->status == S4ST_ATTACK_HI4_START || x->status == S4ST_ATTACK_LW4_START)) {
        Entity *lead = pik_in_rank(w, o, 0);
        if (!lead) return;
        Sm4shWeaponExt *lx = sm4sh_wext(lead);
        lx->ifloat[4] = lead->posture.pos.x, lx->ifloat[5] = lead->posture.pos.y;   // (where it steps from)
        lx->lr = (s8)o->posture.facing;
        lead->posture.facing = lx->lr;
        lx->speed[0] = lx->speed[1] = 0.0F;
        pik_status(w, lead, kWait[sm][0], kWait[sm][1]);
        return;
    }
    if (!p) return;
    Sm4shWeaponExt *px = sm4sh_wext(p);
    if (x->status == kHold[sm] && px->motion != kCharge[sm]) sm4sh_weapon_motion_start(w, p, kCharge[sm]);
    if (x->art_frame >= 0.0F) {   // (the article script started: the throw)
        px->ifloat[4] = x->art_origin.x, px->ifloat[5] = x->art_origin.y;
        px->ifloat[2] = x->art_origin.y;   // (the floor it lands on)
        px->iint[7] = sm;
        px->iint[8] = 0, px->iint[10] = 0;   // (the path's clock; not yet a free arc)
        pik_status(w, p, kGo[sm][0], kGo[sm][1]);
    }
}

// The Whistle: every Pikmin of his latched on a fighter or lying where it landed answers.
static void pik_recall(World *w, Entity *o)
{
    s32 n = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!is_pik(w, e, o)) continue;
        s32 st = sm4sh_cwext(e)->status;
        if (st != S4PIK_ST_LATCH && st != S4PIK_ST_THROWN_LAND && st != S4PIK_ST_S4_LAND && st != S4PIK_ST_FALL) continue;
        Sm4shWeaponExt *x = sm4sh_wext(e);
        x->iint[7] = n++;
        x->lr = (s8)(o->posture.pos.x < e->posture.pos.x ? -1 : 1);   // (it turns to him)
        e->posture.facing = x->lr;
        x->speed[0] = x->speed[1] = 0.0F;
        pik_status(w, e, S4PIK_ST_LW_RESPOND, S4PIK_M_LW_RESPOND);
    }
}

// A Pikmin in the air with nothing under it falls (1.5 a tick at most, as a thrown one over the void) and lands where it meets a floor.
static void pik_fall(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->speed[1] = x->speed[1] - PIK_THROW_G > -PIK_THROW_FALL ? x->speed[1] - PIK_THROW_G : -PIK_THROW_FALL;
    Vec2 a = { e->posture.pos.x, e->posture.pos.y }, b = { e->posture.pos.x, e->posture.pos.y + x->speed[1] };
    f32 hy;
    if (sm4sh_weapon_floor_cross(w, a, b, &hy)) {
        e->posture.pos.y = hy + 0.01F;
        x->speed[0] = 0.0F;
        pik_status(w, e, S4PIK_ST_THROWN_LAND, S4PIK_M_THROWN_LANDING);
    } else e->posture.pos.y = b.y;
}

// Whether a floor is under the place (within 3 down).
static bool pik_floor_under(World *w, Vec3 p)
{
    f32 hy;
    return sm4sh_weapon_floor_cross(w, (Vec2){ p.x, p.y + 1.0F }, (Vec2){ p.x, p.y - 3.0F }, &hy);
}

// Whether Olimar's smash met someone: a fighter in the stop of a hit of his (the smash's box is his article thread).
static bool pik_smash_met(const World *w, const Entity *o)
{
    s8 me = (s8)entity_index(w, o);
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *v = &w->entities[i];
        if (v == o || v->kind != SM_KIND_FIGHTER || v->game != SM_GAME_SM4SH) continue;
        if (sm4sh_cext(v)->stop_victim > 0 && sm4sh_cext(v)->dlog.attacker == me) return true;
    }
    return false;
}

// Back into the line, at its end, walking.
static void pik_rejoin(World *w, Entity *e, const Entity *o)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->speed[0] = x->speed[1] = 0.0F;
    x->iint[0] = pik_next_seq(w, o);
    x->iint[2] = 1;
    x->ifloat[3] = 0.0F;
    pik_status(w, e, S4PIK_ST_WALK, S4PIK_M_RUN);
}

// The down special (claim sm4sh.pikmin.order): every Pikmin of the line runs to the places the call gives (4.7, 10.7 and 14.0 behind him in pk_lw).
static const f32 kOrderGap[S4PIK_MAX] = { 4.71F, 10.74F, 14.02F, 17.0F, 20.0F, 23.0F };

void sm4sh_pikmin_tick(World *w, Entity *o)
{
    Sm4shExt *x = sm4sh_ext(o);
    if (!sm4sh_char(w, o)->pikmin) return;
    if (x->status == S4ST_DEAD) {
        if (x->pik_init && x->pik_n) sm4sh_pikmin_reset(w, o);
        return;
    }
    if (x->status == S4ST_CREATED || x->status == S4ST_ENTRY || x->status == S4ST_REBIRTH || x->status == S4ST_STANDBY) return;
    if (!x->pik_init) pik_init(w, o);
    else owner_record(w, o);
    x->pik_n = (u8)pik_live(w, o);
    Entity *lead = pik_in_rank(w, o, 0);
    for (s32 i = 0; i < w->nentities; i++)   // (the one a smash took out of the line is still the lead its boxes are coloured by)
        if (is_pik(w, &w->entities[i], o) && pik_smash_wait(sm4sh_cwext(&w->entities[i])->status)) lead = &w->entities[i];
    x->pik_col[0] = lead ? (u8)sm4sh_cwext(lead)->iint[1] : 0;
    if (x->status == 0x153) {
        if (!x->pik_away) {
            x->pik_away = 1;
            pik_throw_start(w, o);
        }
    } else if (x->status != 0x154) x->pik_away = 0;
    pik_hi(w, o);
    if (x->status != 0x154 && x->status != 0x153) x->pik_away = 0;
    pik_smash(w, o);
    if (x->status == 0x155 && x->status_age == 12) pik_recall(w, o);   // (the call answered at the special's frame 12: pk_lw_recall 522)
    if (x->status == 0x155 && x->status_age == 0) {
        for (s32 i = 0; i < w->nentities; i++) {
            Entity *e = &w->entities[i];
            if (!is_pik(w, e, o) || !in_line(sm4sh_cwext(e))) continue;
            sm4sh_wext(e)->ifloat[3] = -1.0F - (f32)pik_rank(w, e, o);   // (< 0: ordered, its place is -1 - value)
        }
    }
}

// --- the article's own tick ---------------------------------------------------------------------------------------------------------
// The follow (claim sm4sh.pikmin.follow-ai, a fit of pikmin_dgrab_366, pk_lw, pk_throw_far): a Pikmin stands until the one in front of it is
// more than 9 (the first: 8 for the others) ahead along the way the line last went; it then runs to the gap the line keeps while the leader
// moves, accelerating 0.1 a tick up to 2.55 and matching the leader's speed, and when the leader stops it comes up to 4.2 from the owner (3.15
// from the one in front). A thrown one on its way back (iint[2]) accelerates 0.025 a tick to 1.25.
static const f32 kStopGap[S4PIK_MAX] = { 4.2F, 3.15F, 3.15F, 3.15F, 3.15F, 3.15F };

// The waits (claim sm4sh.pikmin.waits): a standing Pikmin plays one of its six waits (the item records' motions 0 .. 5 in state 0: Wait1 .. Wait6,
// 50, 120, 100, 100, 180 and 180 frames) once and then picks the next, the same one again at times (pk_latch_long, pk_hi_fuel, pk_pluck_soil,
// pk_pluck_edge: W1 W6 W1 W2 ..., every wait played whole). The game's pick is its random draw; ours is a hash of the tick and the Pikmin's
// slot, every wait alike (the recordings show no favourite past Wait1 after a stop, where every stop starts). Playtest 2026-12-28 (only Wait1 played).
static const s32 kWaitMotion[6] = { S4PIK_M_WAIT, S4PIK_M_WAIT2, S4PIK_M_WAIT3, S4PIK_M_WAIT4, S4PIK_M_WAIT5, S4PIK_M_WAIT6 };
static const f32 kWaitFrames[6] = { 50.0F, 120.0F, 100.0F, 100.0F, 180.0F, 180.0F };

static void pik_wait_next(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    s32 k = 0;
    while (k < 6 && kWaitMotion[k] != x->motion) k++;
    if (k == 6 || x->frame + x->rate < kWaitFrames[k]) return;
    u32 h = (w->tick + 1u) * 2654435761u ^ (u32)(entity_index(w, e) + 1) * 40503u;
    h ^= h >> 15;
    const u32 r = (h >> 3) % 100u;   // (the status script's draw: below 50 Wait1, then a tenth each for Wait2 .. Wait6; claim sm4sh.pikmin.waits)
    sm4sh_weapon_motion_start(w, e, kWaitMotion[r < 50u ? 0u : 1u + (r - 50u) / 10u]);
}

// --- the air follow (claim sm4sh.pikmin.air-trail: pk_fol_hops, pk_fol_jumpoff, pk_fol_ko, pk_fol_knock) ------------------------------------
// The line in the air is a trail: the lead goes to Olimar's place of 3 ticks before, each of the others to the place the one in front of it had 4
// ticks before, at most 3.5 a tick on each axis (it catches up at 3.5 and then is exactly there: jumpoff 380 .. 464). One on the ground joins
// the trail when Olimar's class reached it as the air (4; the follow state's delay, claim sm4sh.pikmin.owner-class) and it is within 4 of the
// place it trails (the article's far native, 4.0 horizontal); its jump's tick it only runs on, 1.8. One that runs off a floor joins it as well.
// When Olimar is back on the ground it comes down to its place in the line (1.6 a tick at most, falling 0.22 a tick faster) and runs on or lands.
// One that went off a floor's edge on its own falls (status 10: 0.07 a tick faster down to 1.55, its run's speed turning 0.1 a tick to the one it
// follows); more than 4 under Olimar it jumps back up (status 13: 2.23 up, 0.07 a tick less; the far native's vertical mode 1 at 4.0, script 93),
// and it joins the trail as above if his air reaches it (pk_fol_edge 903 .. 946, pk_fol_ko 323 .. 368).
#define PIK_FALL_G 0.07F
#define PIK_FALL_MAX 1.55F
#define PIK_FALL_VX 1.0F
#define PIK_RECOVER_VY 2.23F
#define PIK_RECOVER_BELOW 4.0F
#define PIK_TRAIL_STEP 3.5F
#define PIK_JUMP_NEAR 4.0F
#define PIK_JUMP_STEP 1.8F
#define PIK_DOWN_VX 1.6F
#define PIK_DOWN_G 0.22F
#define PIK_DOWN_MAX 2.5F
#define PIK_LANDING_TICKS 10


static Vec2 trail_target(World *w, Entity *o, Entity *ahead)
{
    return ahead ? pik_at(w, ahead, 4) : owner_at(w, o, 3);
}

// the place in the line it comes down to (the standing gaps behind Olimar's back)
static f32 line_place(World *w, Entity *o, s32 rank)
{
    f32 g = 0.0F;
    for (s32 k = 0; k <= rank && k < S4PIK_MAX; k++) g += kStopGap[k];
    (void)w;
    return o->posture.pos.x - (f32)o->posture.facing * g;
}

static f32 stepf(f32 from, f32 to, f32 max) { return to > from ? fminf(from + max, to) : fmaxf(from - max, to); }

static void pik_air_start(World *w, Entity *e, Entity *o, f32 vx)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    x->pk_air = o->situation == SM_GROUND ? 2 : 1;
    x->speed[0] = vx, x->speed[1] = 0.0F;
    e->situation = SM_AIR;
    pik_status(w, e, S4PIK_ST_FALL, S4PIK_M_JUMP);
}

static bool trail_ready(World *w, Entity *e, Entity *o, s32 rank, Entity *ahead)
{
    const Sm4shWeaponExt *x = sm4sh_cwext(e);
    if (o->situation == SM_GROUND || owner_class_at(w, o, 4u + 4u * (u32)rank) != 4 || (ahead && sm4sh_cwext(ahead)->pk_air != 1) || x->iint[2] == 2 || x->ifloat[3] < 0.0F)
        return false;
    return fabsf(trail_target(w, o, ahead).x - e->posture.pos.x) < PIK_JUMP_NEAR;
}

// off a floor's edge: the fall, the jump back up
static void pik_drop(World *w, Entity *e, Entity *o, s32 rank, Entity *ahead)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (trail_ready(w, e, o, rank, ahead)) {
        x->pk_air = 1;
        pik_status(w, e, S4PIK_ST_FALL, S4PIK_M_FALL);
        return;
    }
    const Vec2 a = { e->posture.pos.x, e->posture.pos.y };
    if (x->status == S4PIK_ST_LAND && !x->pk_jumped && a.y < o->posture.pos.y - PIK_RECOVER_BELOW && o->situation == SM_GROUND) {
        x->pk_jumped = 1;   // (once: the jump back)
        x->speed[1] = PIK_RECOVER_VY + PIK_FALL_G;
        pik_status(w, e, S4PIK_ST_AIR_JUMP, S4PIK_M_JUMP);
    }
    const f32 tx = trail_target(w, o, ahead).x;
    const f32 want = clampf((tx - a.x) * 0.5F, -PIK_FALL_VX, PIK_FALL_VX);
    x->speed[0] = stepf(x->speed[0], want, PIK_ACCEL);
    x->speed[1] = fmaxf(x->speed[1] - PIK_FALL_G, -PIK_FALL_MAX);
    if (x->status == S4PIK_ST_AIR_JUMP && x->speed[1] < 0.0F) pik_status(w, e, S4PIK_ST_LAND, S4PIK_M_FALL);
    const Vec2 b = { a.x + x->speed[0], a.y + x->speed[1] };
    f32 hy;
    if (x->speed[1] < 0.0F && sm4sh_weapon_floor_cross(w, a, b, &hy)) {
        e->posture.pos.x = b.x, e->posture.pos.y = hy + 0.01F;
        e->situation = SM_GROUND;
        x->pk_air = 0, x->pk_jumped = 0;
        x->speed[0] = x->speed[1] = 0.0F;
        pik_status(w, e, S4PIK_ST_LANDING, S4PIK_M_LANDING);
        return;
    }
    e->posture.pos.x = b.x, e->posture.pos.y = b.y;
}

static void pik_air_follow(World *w, Entity *e, Entity *o)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    s32 rank = pik_rank(w, e, o);
    if (rank >= S4PIK_MAX) rank = S4PIK_MAX - 1;
    Entity *ahead = rank > 0 ? pik_in_rank(w, o, rank - 1) : NULL;
    if (x->pk_air == 3) {
        pik_drop(w, e, o, rank, ahead);
        return;
    }
    if (x->pk_air == 1 && o->situation == SM_GROUND) x->pk_air = 2;
    const Vec2 a = { e->posture.pos.x, e->posture.pos.y };
    if (x->pk_air == 1) {
        if (x->status_frame <= 1.0F && x->motion == S4PIK_M_JUMP && x->speed[1] == 0.0F && x->speed[0] != 0.0F) {   // (the jump's tick: it runs on)
            e->posture.pos.x += x->speed[0];
            x->speed[0] = 0.0F;
            return;
        }
        const Vec2 t = trail_target(w, o, ahead);
        const f32 nx = stepf(a.x, t.x, PIK_TRAIL_STEP), ny = stepf(a.y, t.y, PIK_TRAIL_STEP);
        x->speed[0] = nx - a.x, x->speed[1] = ny - a.y;
        // (it keeps the way it faced when it left the floor through the whole trail: no turn in 2359 status-8 ticks of pk_fol_*, pk_hi_air,
        // pk_run_follow, Olimar turning round over it; claim sm4sh.pikmin.air-trail)
        e->posture.pos.x = nx, e->posture.pos.y = ny;
        if (x->motion == S4PIK_M_JUMP && x->speed[1] < 0.0F) sm4sh_weapon_motion_start(w, e, S4PIK_M_FALL);
        return;
    }
    // down to its place
    const f32 place = line_place(w, o, rank);
    x->speed[0] = clampf(place - a.x, -PIK_DOWN_VX, PIK_DOWN_VX);
    x->speed[1] = fmaxf((x->speed[1] > 0.0F ? 0.0F : x->speed[1]) - PIK_DOWN_G, -PIK_DOWN_MAX);
    const Vec2 b = { a.x + x->speed[0], a.y + x->speed[1] };
    f32 hy;
    if (sm4sh_weapon_floor_cross(w, a, b, &hy)) {
        e->posture.pos.x = b.x, e->posture.pos.y = hy + 0.01F;
        e->situation = SM_GROUND;
        x->pk_air = 0, x->pk_jumped = 0;
        x->speed[1] = 0.0F;
        if (fabsf(place - b.x) > 1.0F) pik_status(w, e, S4PIK_ST_RUN, S4PIK_M_RUN);
        else {
            x->speed[0] = 0.0F;
            pik_status(w, e, S4PIK_ST_LANDING, S4PIK_M_LANDING);
        }
        return;
    }
    e->posture.pos.x = b.x, e->posture.pos.y = b.y;
    if (x->motion == S4PIK_M_JUMP) sm4sh_weapon_motion_start(w, e, S4PIK_M_FALL);
}

static void pik_follow(World *w, Entity *e, Entity *o)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    s32 rank = pik_rank(w, e, o);
    if (rank >= S4PIK_MAX) rank = S4PIK_MAX - 1;
    Entity *ahead = rank > 0 ? pik_in_rank(w, o, rank - 1) : NULL;
    // (Olimar's air reaches it: it jumps on to the trail when it is near the place it trails; claim sm4sh.pikmin.air-trail)
    if (trail_ready(w, e, o, rank, ahead)) {
        const f32 d = trail_target(w, o, ahead).x - e->posture.pos.x;
        pik_air_start(w, e, o, d > 0.0F ? fminf(PIK_JUMP_STEP, d) : fmaxf(-PIK_JUMP_STEP, d));
        pik_air_follow(w, e, o);
        return;
    }
    // (Olimar went up without moving along: the follow state reaching it sends it running to the place it trails, 0.1 a tick faster from
    // its speed; pk_fol_hops 305 .., the lead 0.1, 0.2 .. 1.0 and the jump at 314)
    if ((o->situation != SM_GROUND || (o->game == SM_GAME_SM4SH && sm4sh_cext(o)->status == S4ST_JUMP_SQUAT)) && owner_class_at(w, o, 4u + 4u * (u32)rank) != 0 &&
        x->iint[2] != 2 && x->ifloat[3] >= 0.0F) {
        const f32 d = trail_target(w, o, ahead).x - e->posture.pos.x;
        const f32 want = clampf(d, -PIK_RUN_MAX, PIK_RUN_MAX);
        x->speed[0] = stepf(x->speed[0], want, PIK_ACCEL);
        e->posture.pos.x += x->speed[0];
        if (fabsf(x->speed[0]) > 0.01F) {
            e->posture.facing = x->lr = (s8)(x->speed[0] > 0.0F ? 1 : -1);
            if (x->status != S4PIK_ST_RUN) pik_status(w, e, S4PIK_ST_RUN, S4PIK_M_RUN);
        }
        if (!pik_floor_under(w, e->posture.pos)) {
            x->pk_air = 3;
            e->situation = SM_AIR;
            pik_status(w, e, S4PIK_ST_LAND, S4PIK_M_FALL);
        }
        return;
    }
    f32 lx = ahead ? ahead->posture.pos.x : o->posture.pos.x;
    // (the owner's speed is his energies' sum: his place has not moved yet this tick when the line runs, so its change reads 0)
    f32 osp[2] = { 0.0F, 0.0F };
    if (o->game == SM_GAME_SM4SH) sm4sh_sum_speed(o, osp);
    f32 lv = ahead ? sm4sh_cwext(ahead)->speed[0] : osp[0];
    bool lmoving = fabsf(lv) > 0.3F;
    f32 ovx = o->posture.pos.x - o->posture.pos_prev.x;
    if (fabsf(ovx) > 0.3F) x->ifloat[1] = ovx > 0.0F ? 1.0F : -1.0F;   // (the line trails the way Olimar last went)
    f32 dir = x->ifloat[1] != 0.0F ? x->ifloat[1] : (f32)o->posture.facing;
    bool ordered = x->ifloat[3] < 0.0F, plucked = x->iint[2] == 2, back = x->iint[2] == 1;
    f32 g = (lx - e->posture.pos.x) * dir;
    bool go = ordered || back || plucked || x->status != S4PIK_ST_WAIT || g > (rank == 0 ? 9.0F : 8.0F) || g < -1.0F;
    // (a standing one sets off only when Olimar's moving reaches it down the line, 4 + 4 x its place ticks after he moved: the follow state
    // 0x1000000F, claim sm4sh.pikmin.owner-class; pk_fol_pluck 700 .. 712, his dash from the edge)
    if (x->status == S4PIK_ST_WAIT && !ordered && !back && !plucked && owner_class_at(w, o, 4u + 4u * (u32)rank) == 0) go = false;
    f32 target = e->posture.pos.x;
    if (ordered) target = o->posture.pos.x - (f32)o->posture.facing * kOrderGap[(s32)(-x->ifloat[3] - 1.0F) % S4PIK_MAX];
    // (the running gap only behind a leader that runs the line's way: one going back to its place behind a slow walk of Olimar's is followed at
    // the standing gap, pk_fol_walk 446 .., where ours ran 13.5 past it and on 30 more)
    else if (go) target = lmoving && lv * dir > 0.0F ? lx - dir * kRunGap[rank] : lx - dir * (plucked ? PIK_PLUCK_GAP : kStopGap[rank]);
    f32 d = target - e->posture.pos.x;
    f32 want = 0.0F, accel = PIK_ACCEL, vmax = PIK_RUN_MAX;
    if (back) accel = PIK_RETURN_ACCEL, vmax = PIK_RETURN_MAX;
    if (plucked) accel = PIK_PLUCK_ACCEL;
    if (go && fabsf(d) > 0.0F) {
        want = clampf(d * 0.5F, -vmax, vmax);
        if (lmoving && !ordered && !back && d * dir > 0.0F) want = clampf(want + lv, -vmax, vmax);
    }
    f32 v = x->speed[0];
    // (the follow's starts and turns, claim sm4sh.pikmin.follow-motions: nrm_pikmin_dash / pk_run_follow. One that stands and faces the way it
    // goes sets off at 1.8 and gains 0.1 a tick (1.9, 2.0 .. 2.6, 305 .. 312); one facing away walks there backwards for 14 ticks, 0.85 a
    // tick more up to 3 (312 .. 325), and only then turns round and runs; one running at a leader that stops or turns back plays its Turn
    // while it slows, 345 .. 356)
    const bool free_ = !ordered && !back && !plucked;
    // (one standing behind its running gap while the one in front moves off stays put till the gap opens: nrm_pikmin_dash, the second
    // stands 300 .. 308 and sets off at 1.9 when the first is 13.7 ahead; ours walked back to the gap)
    if (free_ && x->status == S4PIK_ST_WAIT && lmoving && lv * dir > 0.0F && d * dir < 0.0F) want = 0.0F;
    // (under a slow walk of Olimar's (0.11 a tick, pk_fol_walk 440 ..) a standing one sets off from its speed at 0.1 a tick, not at 1.8: 444 ..
    // -0.3, -0.1, 0.1, 0.3 after his push)
    const bool owner_slow = fabsf(osp[0]) > 0.0F && fabsf(osp[0]) < 0.3F;
    const bool walking_back = free_ && x->status == S4PIK_ST_WALK && x->status_frame < PIK_WALK_BACK_TICKS;
    if (free_ && x->status == S4PIK_ST_WAIT && fabsf(v) < 0.01F && want != 0.0F && fabsf(want) > PIK_RUN_START && !owner_slow) {
        if (want * (f32)x->lr > 0.0F) v = want > 0.0F ? PIK_RUN_START : -PIK_RUN_START;
    }
    if (walking_back || (free_ && x->status == S4PIK_ST_WAIT && want * (f32)x->lr < 0.0F && fabsf(want) > PIK_RUN_START)) accel = PIK_WALK_ACCEL, vmax = PIK_WALK_MAX, want = clampf(d * 0.5F, -vmax, vmax);
    v = want > v ? fminf(v + accel, want) : fmaxf(v - accel, want);
    if (fabsf(d) < fabsf(v)) v = d;   // (arriving)
    x->speed[0] = v;
    e->posture.pos.x += v;
    if (fabsf(v) > 0.01F) {
        // (a follower's short step back as the line opens up at a run's start or turn keeps its facing: the game never shows a running
        // Pikmin facing against the line, nrm_pikmin_dash 300 .. 318; ours stepped back at -0.1 .. -0.3 facing -1, 311 .. 316)
        bool step_back = free_ && v * dir < 0.0F && fabsf(v) < 0.5F;
        const bool against = v * (f32)x->lr < 0.0F;
        if (free_ && against && (x->status != S4PIK_ST_WALK || x->status_frame < PIK_WALK_BACK_TICKS) && !step_back) {
            if (x->status != S4PIK_ST_WALK) pik_status(w, e, S4PIK_ST_WALK, S4PIK_M_WALKING);   // (backwards, its facing kept)
            return;
        }
        if (!step_back) e->posture.facing = x->lr = (s8)(v > 0.0F ? 1 : -1);
        s32 st = back && x->status_frame < 14.0F + 0.0F && (x->status == S4PIK_ST_WALK || x->status == S4PIK_ST_WAIT) ? S4PIK_ST_WALK : S4PIK_ST_RUN;
        if (back && x->status == S4PIK_ST_WALK && x->status_frame < 14.0F) st = S4PIK_ST_WALK;
        if (plucked) st = S4PIK_ST_WALK;
        // (slowing at a leader that has stopped or turned: the Turn)
        if (free_ && st == S4PIK_ST_RUN && (x->status == S4PIK_ST_RUN || x->status == S4PIK_ST_TURN) && (!lmoving || lv * v < 0.0F) && fabsf(want) < fabsf(v) && want * v >= 0.0F)
            st = S4PIK_ST_TURN;
        if (x->status != st) pik_status(w, e, st, st == S4PIK_ST_TURN ? S4PIK_M_TURN : st == S4PIK_ST_WALK && free_ ? S4PIK_M_WALKING : S4PIK_M_RUN);
    } else if (x->status != S4PIK_ST_WAIT) {
        pik_status(w, e, S4PIK_ST_WAIT, S4PIK_M_WAIT);
        x->ifloat[3] = 0.0F;
        x->iint[2] = 0;
    } else pik_wait_next(w, e);
    if (back && fabsf(d) < 1.0F) x->iint[2] = 0;
    // (ran off the floor: it falls after him; pk_fol_ko 323, pk_fol_dashturn 387)
    if (x->status != S4PIK_ST_WAIT && !pik_floor_under(w, e->posture.pos)) {
        x->pk_air = 3;
        x->speed[1] = 0.0F;
        e->situation = SM_AIR;
        pik_status(w, e, S4PIK_ST_LAND, S4PIK_M_FALL);
    }
}

void sm4sh_pikmin_victim_ko(World *w, const Entity *victim)
{
    s32 vi = entity_index(w, victim) + 1;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (!sm4sh_is_weapon(e) || sm4sh_cwext(e)->removed) continue;
        const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
        if (d && d->art == S4ART_PIKMIN && sm4sh_cwext(e)->status == S4PIK_ST_LATCH && sm4sh_cwext(e)->iint[3] == vi) sm4sh_wext(e)->removed = 1;
    }
}

bool sm4sh_pikmin_latched(const World *w, const Entity *e)
{
    if (!sm4sh_is_weapon(e)) return false;   // (any attacker asks: a fighter's ext is not a weapon's; read as one, a mixed-game match crashed, frontend_beat)
    const Sm4shWeaponDef *d = sm4sh_weapon_def(w, e);
    return d && d->art == S4ART_PIKMIN && sm4sh_cwext(e)->status == S4PIK_ST_LATCH;
}

// A latched Pikmin is knocked off by a hitbox that reaches its place: its victim's own attacks too (claim sm4sh.pikmin.latch-knock, pk_latch_attack:
// Fox's smash's box 0 (4.1 at (54.1, 10.8), 3.8 from the Pikmin) takes it off at 495, the jab's (4.0 at (53.7, 9.2), 4.1 from it) at 431 does not).
// Its owner's boxes never do. Playtest 2026-12-28: they were invincible.
// (the box must reach PIK_KNOCK_MARGIN past the Pikmin's place: the two recorded contacts are 0.34 inside and 0.13 outside the box, and the
// sim's poses put the Pikmin 0.17 off the game's, which took the jab's knife-edge miss for a hit; tier 4)
#define PIK_KNOCK_MARGIN 0.1F
static const Hitbox *pik_knocker(World *w, const Entity *e, const Entity *owner, Entity **by)
{
    const Vec3 p = e->posture.pos;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *f = &w->entities[i];
        if (f == owner || f->kind != SM_KIND_FIGHTER || f == e) continue;
        for (u32 k = 0; k < SM_HITBOXES; k++) {
            const Hitbox *hb = &f->hit.hb[k];
            if (hb->state == SM_HB_OFF) continue;
            // (the box's sweep from its last place, as the hurtbox test takes it)
            const Vec3 a = hb->state == SM_HB_SWEPT ? hb->pos_prev : hb->pos, b = hb->pos;
            const f32 dx = b.x - a.x, dy = b.y - a.y, ll = dx * dx + dy * dy;
            f32 t = ll > 0.0F ? ((p.x - a.x) * dx + (p.y - a.y) * dy) / ll : 0.0F;
            t = clampf(t, 0.0F, 1.0F);
            const f32 qx = a.x + t * dx - p.x, qy = a.y + t * dy - p.y;
            const f32 r = hb->radius - PIK_KNOCK_MARGIN;
            if (r > 0.0F && qx * qx + qy * qy <= r * r) {
                *by = f;
                return hb;
            }
        }
    }
    return NULL;
}

void sm4sh_pikmin_resolve(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    if (x->status == S4PIK_ST_LATCH) {   // (its bite this tick: its victim's stop is its own)
        s8 me = (s8)entity_index(w, e);
        for (u32 i = 0; i < w->hitlog.n; i++)
            if (w->hitlog.ev[i].attacker == me && w->hitlog.ev[i].kind == SM_HEV_HIT) x->iint[9] = 1;
        // (its place on the body as the victim's pose is this tick: the act's came before the victim's place, a tick behind the game's at
        // pk_latch_attack 430 .. 431)
        const Entity *v = x->iint[3] > 0 ? &w->entities[x->iint[3] - 1] : NULL;
        if (v && v->kind == SM_KIND_FIGHTER) pik_latch_place(e, v);
        const Entity *o = article_owner(w, e);
        Entity *by = NULL;
        const Hitbox *hb = o ? pik_knocker(w, e, o, &by) : NULL;
        if (hb) {   // knocked off: still through the hit's stop at the box's centre, then the fall (sm4sh_pikmin_act)
            e->posture.pos.x = hb->pos.x, e->posture.pos.y = hb->pos.y;
            x->iint[12] = sm4sh_hitlag_frames(w, sm4sh_stale_damage(w, by, hb), hb->hitlag_mul);   // (the hit's stop: 12 for the smash's 18.6)
            x->speed[0] = x->speed[1] = 0.0F;
            pik_status(w, e, S4PIK_ST_KNOCKED, S4PIK_M_AIR_DEATH);   // (the game's motion 17: pk_latch_attack 495)
        }
    }
    e->art.outcome = 0;   // (a Pikmin's hits do not end it: a latched one hits again on its script's loop)
}

void sm4sh_pikmin_act(World *w, Entity *e)
{
    Sm4shWeaponExt *x = sm4sh_wext(e);
    Entity *o = article_owner(w, e);
    if (!o) {
        x->removed = 1;
        return;
    }
    const Sm4shExt *ox = sm4sh_cext(o);
    e->posture.pos_prev = e->posture.pos;
    {
        const u32 i = hist_i(w, 1, S4PIK_TRAIL);   // (the end of last tick's place, for the one behind it)
        x->pk_hx[i] = e->posture.pos.x, x->pk_hy[i] = e->posture.pos.y;
    }
    x->created = 0;
    x->status_frame += 1.0F;
    s32 t = (s32)x->status_frame;
    f32 dir = (f32)o->posture.facing;
    switch (x->status) {
    case S4PIK_ST_WAIT: case S4PIK_ST_WALK: case S4PIK_ST_TURN: case S4PIK_ST_RUN:
        pik_follow(w, e, o);
        break;
    case S4PIK_ST_PLUCK_START:   // (4 ticks where it stands, then the hop)
        if (t >= 4) {
            pik_status(w, e, S4PIK_ST_PLUCK_HOP, S4PIK_M_TAKEN);
            x->speed[1] = 2.1F;
        }
        break;
    case S4PIK_ST_PLUCK_HOP: {   // (pk_pluck_edge 524 .. 567: the lift 2.0, 1.9 .. 0.1, 0, -0.1 .. -1.4, then -1.45; 0.21 a tick behind Olimar)
        x->speed[1] = x->speed[1] - 0.1F > -1.45F ? x->speed[1] - 0.1F : -1.45F;
        Vec2 a = { e->posture.pos.x, e->posture.pos.y }, b = { e->posture.pos.x - dir * 0.21F, e->posture.pos.y + x->speed[1] };
        f32 hy;
        e->posture.pos.x = b.x;
        if (x->speed[1] < 0.0F && sm4sh_weapon_floor_cross(w, a, b, &hy)) {
            e->posture.pos.y = hy + 0.01F;
            pik_status(w, e, S4PIK_ST_PLUCK_LAND, S4PIK_M_PLUCK_LAND);
        } else e->posture.pos.y = b.y;
        break;
    }
    case S4PIK_ST_PLUCK_LAND:   // (24 ticks, then it walks into the line)
        if (t >= 24) {
            x->speed[0] = 0.0F;
            pik_status(w, e, S4PIK_ST_WALK, S4PIK_M_RUN);
        }
        break;
    case S4PIK_ST_THROWN_START:
        if (t < 8) {
            e->posture.pos.x = o->posture.pos.x + dir * kThrowStart[t][0];
            e->posture.pos.y = o->posture.pos.y + kThrowStart[t][1];
        }
        if (sm4sh_sflag(ox, 13) || t >= 8) {
            pik_flight_start(w, e, o);
            Entity *v = nearest_foe(w, o, e->posture.pos.x, e->posture.pos.y, 5.0F, -4.0F, 16.0F);   // (the contact search runs on the start tick too: pk_throw_hit 398)
            if (v) {
                pik_latch(w, e, v);
                pik_latch_place(e, v);
            }
        }
        break;
    case S4PIK_ST_FLIGHT: {
        Entity *v = nearest_foe(w, o, e->posture.pos.x, e->posture.pos.y, 5.0F, -4.0F, 16.0F);   // (the contact search runs on the start tick too)
        if (v) {
            pik_latch(w, e, v);
            pik_latch_place(e, v);
            break;
        }
        if (t >= 1) {   // (the start tick showed the start place)
            // The flight goes on until it meets a floor (a ledge's far side too) or leaves the blast zone: pk_pluck_edge, pk_throw_left, pk_throw_redge
            // (over the void the speed down stays 1.5 a tick; the Pikmin is gone 2 ticks past the line, as every article)
            Vec2 a = { e->posture.pos.x, e->posture.pos.y }, b = { e->posture.pos.x + x->speed[0], e->posture.pos.y + x->speed[1] };
            f32 hy;
            if (x->speed[1] < 0.0F && sm4sh_weapon_floor_cross(w, a, b, &hy)) {
                e->posture.pos.x = b.x;
                e->posture.pos.y = hy + 0.01F;
                pik_status(w, e, S4PIK_ST_THROWN_LAND, S4PIK_M_THROWN_LANDING);
                break;
            }
            e->posture.pos = v3(b.x, b.y, e->posture.pos.z);
            x->speed[1] = x->speed[1] - PIK_THROW_G > -PIK_THROW_FALL ? x->speed[1] - PIK_THROW_G : -PIK_THROW_FALL;
        }
        break;
    }
    case S4PIK_ST_THROWN_LAND:
        if (t >= 1) {   // (the slide loses 0.2 a tick from the landing's speed: 1.6, 1.4 .. after a throw's 1.8, 0.2 after a let-go's 0.4)
            f32 sl = fabsf(x->speed[0]) - 0.2F * (f32)t;
            if (sl > 0.0F) e->posture.pos.x += x->speed[0] > 0.0F ? sl : -sl;
        }
        if (t >= 30) {
            x->speed[0] = 0.0F;
            x->iint[0] = pik_next_seq(w, o);   // (it rejoins at the end of the line, walking back slowly)
            x->iint[2] = 1;
            pik_status(w, e, S4PIK_ST_WALK, S4PIK_M_RUN);
        }
        break;
    case S4PIK_ST_LATCH: {
        Entity *v = x->iint[3] > 0 ? &w->entities[x->iint[3] - 1] : NULL;
        if (!v || v->kind != SM_KIND_FIGHTER) {
            pik_status(w, e, S4PIK_ST_FALL, S4PIK_M_FALL);
            break;
        }
        // A victim KO'd with it on takes it along: the Pikmin is gone on the tick the victim's Dead status starts (pk_latch_ko: Fox runs off
        // the edge with it latched, falls, Dead at 503, the item gone at 503; claim sm4sh.pikmin.latch-ko). Before, ours stayed on him through
        // his rebirth (playtest 2026-12-20, villager-olimar note 1).
        if (v->game == SM_GAME_SM4SH) {
            s32 vs = sm4sh_cext(v)->status;
            if (vs == S4ST_DEAD || vs == S4ST_STANDBY || vs == S4ST_REBIRTH) {
                x->removed = 1;
                return;
            }
        }
        // (a time, not a count of bites: pk_lead_colour's first latched at 398 like pk_latch_long's and let go at 758 too, after ten bites, the
        // others' bites having held its clock 18 ticks; R10-S4-LEFT)
        if (x->status_frame >= PIK_LATCH_TICKS) {
            pik_let_go(w, e, v);
            break;
        }
        pik_latch_place(e, v);
        break;
    }
    case S4PIK_ST_LOST:   // (Olimar KO'd: it falls from rest, then dies; pk_fol_ko 418 .. 424: -0.07, -0.14 .. -0.49)
        if (t < 1) break;
        x->speed[1] = x->speed[1] - PIK_FALL_G > -PIK_FALL_MAX ? x->speed[1] - PIK_FALL_G : -PIK_FALL_MAX;
        e->posture.pos.y += x->speed[1];
        if (t >= x->iint[14]) {
            x->iint[12] = 1;   // (no stop: its rise starts on the next tick, pk_fol_ko 426)
            pik_status(w, e, S4PIK_ST_KNOCKED, S4PIK_M_AIR_DEATH);
        }
        break;
    case S4PIK_ST_KNOCKED: {   // (pk_latch_attack 495 .. 540: the hit's stop (12), then the colour's death speed, 0.4 a tick back (0.9 the first two,
                               // the knock's 0.5 on it) and 1.8 up less 0.07 a tick; gone after 34 ticks of it: the Pikmin is lost)
        const s32 k = t - x->iint[12] + 1;
        if (k < 1) return;   // (its frame held too: the record's anim_frame 0 through the stop)
        if (k >= (x->motion == S4PIK_M_DEATH ? PIK_GROUND_DEATH_TICKS : PIK_KNOCK_TICKS)) {
            x->removed = 1;
            return;
        }
        const u32 col = (u32)x->iint[1] < S4PIK_COLOURS ? (u32)x->iint[1] : 0u;
        x->speed[1] = (k == 1 ? kDeathSpeed[col][x->motion == S4PIK_M_DEATH ? 2 : 1] : x->speed[1]) - PIK_THROW_G;
        e->posture.pos.x -= (f32)x->lr * (kDeathSpeed[col][0] + (k <= 2 && !x->iint[13] ? PIK_KNOCK_PUSH : 0.0F));
        e->posture.pos.y += x->speed[1];
        break;
    }
    case S4PIK_ST_LET_GO:
        if (t >= 1) {
            Vec2 a = { e->posture.pos.x, e->posture.pos.y }, b = { e->posture.pos.x + x->speed[0], e->posture.pos.y + x->speed[1] };
            f32 hy;
            if (x->speed[1] < 0.0F && sm4sh_weapon_floor_cross(w, a, b, &hy)) {
                e->posture.pos.x = b.x;
                e->posture.pos.y = hy + 0.01F;
                pik_status(w, e, S4PIK_ST_THROWN_LAND, S4PIK_M_THROWN_LANDING);
                break;
            }
            e->posture.pos = v3(b.x, b.y, e->posture.pos.z);
            x->speed[1] = x->speed[1] - PIK_THROW_G > -PIK_THROW_FALL ? x->speed[1] - PIK_THROW_G : -PIK_THROW_FALL;
        }
        break;
    case S4PIK_ST_S4_WAIT: case S4PIK_ST_HI4_WAIT: case S4PIK_ST_LW4_WAIT: {   // (its place by Olimar: 4 in front, or 5 over him for the up smash)
        bool hi = x->status == S4PIK_ST_HI4_WAIT;
        f32 tx = o->posture.pos.x + (hi ? 0.0F : 4.0F * (f32)x->lr), ty = o->posture.pos.y + (hi ? 5.0F : 0.0F);
        if (t <= 1) tx = 0.5F * (tx + x->ifloat[4]), ty = 0.5F * (ty + x->ifloat[5]);   // (half way on the first tick: -3.53, 0.24, 4.0)
        e->posture.pos.x = tx, e->posture.pos.y = ty;
        break;
    }
    case S4PIK_ST_S4_JUMP: case S4PIK_ST_S4_LAND: case S4PIK_ST_HI4: case S4PIK_ST_HI4_LAND: case S4PIK_ST_LW4: {
        s32 sm = x->iint[7], k = x->iint[8]++;
        // The forward smash's Pikmin when its hit met no one: a free arc from its place 4 ahead (pikmin_smash_ledge, R10-S4-LEFT: 3.0 a tick
        // ahead, 0.18 less each tick to 0.5; 0.64 up, 0.06 less each tick to 1.5 down: off the ledge it flies on and falls past the blast
        // line; claim sm4sh.pikmin.smash-arc). The recorded path (kSmashFPath, pikmin_smash_f) holds 11 ticks in the stop of its hit on Fox.
        if (sm == 0 && k == 1 && !pik_smash_met(w, o) && x->status == S4PIK_ST_S4_JUMP) {
            x->iint[10] = 1;
            x->speed[0] = 3.0F, x->speed[1] = 0.70F;
        }
        if (sm == 0 && k >= 1 && x->iint[10]) {
            f32 lr = (f32)x->lr;
            // (two steps on the first: the sim's throw starts a tick after the game's, its path's row 0 at 415 where the game's is at 414)
            for (s32 step = k == 1 ? 2 : 1; step > 0 && x->status == S4PIK_ST_S4_JUMP; step--) {
                x->speed[1] = x->speed[1] - 0.06F > -PIK_THROW_FALL ? x->speed[1] - 0.06F : -PIK_THROW_FALL;
                Vec2 a = { e->posture.pos.x, e->posture.pos.y }, b = { e->posture.pos.x + lr * x->speed[0], e->posture.pos.y + x->speed[1] };
                f32 hy;
                x->speed[0] = x->speed[0] - 0.18F > 0.5F ? x->speed[0] - 0.18F : 0.5F;
                if (x->speed[1] < 0.0F && sm4sh_weapon_floor_cross(w, a, b, &hy)) {
                    e->posture.pos.x = b.x, e->posture.pos.y = hy + 0.01F;
                    x->iint[11] = k;
                    pik_status(w, e, S4PIK_ST_S4_LAND, S4PIK_M_S4_LANDING);
                } else e->posture.pos.x = b.x, e->posture.pos.y = b.y;
            }
            if (x->status == S4PIK_ST_S4_LAND && k >= x->iint[11] + PIK_S4_LAND_TICKS) pik_rejoin(w, e, o);
            break;
        }
        const f32(*path)[2] = sm == 0 ? kSmashFPath : sm == 1 ? kSmashHiPath : kSmashLwPath;
        s32 n = sm == 0 ? (s32)N(kSmashFPath) : sm == 1 ? (s32)N(kSmashHiPath) : (s32)N(kSmashLwPath);
        s32 c = k < n ? k : n - 1;
        f32 lr = (f32)x->lr;
        e->posture.pos.x = x->ifloat[4] + lr * path[c][0];
        e->posture.pos.y = x->ifloat[5] + path[c][1];
        if (sm == 0 && k == PIK_S4_LAND_K) pik_status(w, e, S4PIK_ST_S4_LAND, S4PIK_M_S4_LANDING);
        if (sm == 1 && k == PIK_HI4_LAND_K) pik_status(w, e, S4PIK_ST_HI4_LAND, S4PIK_M_HI4_LANDING);
        bool done = sm == 0 ? k >= PIK_S4_LAND_K + PIK_S4_LAND_TICKS : k >= n;
        if (k + 1 >= (sm == 0 ? PIK_S4_LAND_K : n) && !pik_floor_under(w, e->posture.pos)) {   // (off a ledge: it falls; the game's flight over the void was not recorded)
            x->speed[1] = 0.0F;
            pik_status(w, e, S4PIK_ST_FALL, S4PIK_M_FALL);
        } else if (done) pik_rejoin(w, e, o);
        break;
    }
    case S4PIK_ST_FALL:
        if (x->pk_air) pik_air_follow(w, e, o);
        else pik_fall(w, e);
        break;
    case S4PIK_ST_AIR_JUMP:
        pik_air_follow(w, e, o);
        break;
    case S4PIK_ST_LANDING:   // (the line's landing: pk_fol_hops 354 ..)
        if (t >= PIK_LANDING_TICKS) pik_status(w, e, S4PIK_ST_WAIT, S4PIK_M_WAIT);
        break;
    case S4PIK_ST_LW_RESPOND:
        if (t >= PIK_RESPOND_TICKS) {
            x->ifloat[4] = e->posture.pos.x, x->ifloat[5] = e->posture.pos.y;
            x->ifloat[2] = o->posture.pos.y;
            x->ifloat[6] = o->posture.pos.x - (f32)o->posture.facing * kRecallGap[x->iint[7] % S4PIK_MAX];
            pik_status(w, e, S4PIK_ST_LW_JUMP, S4PIK_M_JUMP);
        }
        break;
    case S4PIK_ST_LW_JUMP: {
        s32 k = t < PIK_RECALL_TICKS ? t : PIK_RECALL_TICKS;
        f32 s = (f32)k / (f32)PIK_RECALL_TICKS, y1 = x->ifloat[2] + 2.86F;
        e->posture.pos.x = x->ifloat[4] + (x->ifloat[6] - x->ifloat[4]) * s;
        e->posture.pos.y = x->ifloat[5] + (y1 - x->ifloat[5]) * s + kRecallBump[k];
        if (k == 3 && x->motion == S4PIK_M_JUMP) sm4sh_weapon_motion_start(w, e, S4PIK_M_FALL);
        if (k >= PIK_RECALL_TICKS) {
            x->speed[1] = -1.5F;
            pik_status(w, e, S4PIK_ST_LAND, S4PIK_M_LANDING);
        }
        break;
    }
    case S4PIK_ST_LAND:   // (2 ticks down to the floor, 8 standing: pk_lw_recall 568 .. 577)
        if (x->pk_air) {   // (or the line's fall off an edge)
            pik_air_follow(w, e, o);
            break;
        }
        if (e->posture.pos.y > x->ifloat[2] + 0.01F) {
            e->posture.pos.y += x->speed[1];
            if (e->posture.pos.y < x->ifloat[2] + 0.01F) e->posture.pos.y = x->ifloat[2] + 0.01F;
        }
        if (t >= 10) {   // (then it waits where it landed, in the line behind him: 41.3, 37.8, 34.6 from 598 on)
            pik_rejoin(w, e, o);
            x->iint[2] = 0;
            x->ifloat[1] = (f32)o->posture.facing;   // (the line trails behind him, not the way it last ran)
            pik_status(w, e, S4PIK_ST_WAIT, S4PIK_M_WAIT);
        }
        break;
    case S4PIK_ST_HI_SET: case S4PIK_ST_HI_HOLD: case S4PIK_ST_HI_HANG: {
        s32 rank = (s32)x->ifloat[3];
        if (rank < 0 || rank >= 3) rank = rank < 0 ? 0 : 2;
        if (x->status == S4PIK_ST_HI_SET && t >= 9) pik_status(w, e, S4PIK_ST_HI_HOLD, S4PIK_M_HI_SET);
        else if (x->status == S4PIK_ST_HI_HOLD && t >= 15) pik_status(w, e, S4PIK_ST_HI_HANG, S4PIK_M_HI_HANG);
        s32 k = (s32)x->status_frame;
        if (x->status != S4PIK_ST_HI_SET || k > 3) {
            e->posture.pos.x = o->posture.pos.x - 0.4F;
            e->posture.pos.y = o->posture.pos.y;
        } else {
            e->posture.pos.x = o->posture.pos.x + kHiGather[rank][k][0];
            e->posture.pos.y = o->posture.pos.y + kHiGather[rank][k][1];
        }
        bool low = o->posture.pos.y < x->ifloat[2] + 8.5F && o->situation != SM_GROUND && x->status != S4PIK_ST_HI_SET;
        if (ox->status != 0x154 && ox->status != 0x15B) low = true;
        if (low || o->situation == SM_GROUND) {
            e->posture.pos.y = x->ifloat[2];
            e->posture.pos.x = o->posture.pos.x + kHiDrop[rank];
            x->speed[0] = 0.0F;
            x->ifloat[3] = 0.0F;
            pik_status(w, e, S4PIK_ST_WAIT, S4PIK_M_WAIT);
        }
        break;
    }
    default: break;
    }
    if (sm4sh_weapon_out_of_blast(w, (Vec2){ e->posture.pos.x, e->posture.pos.y })) {   // (a Pikmin past the blast zone is gone: claim sm4sh.pikmin.death)
        x->removed = 1;
        return;
    }
    // its own animation frame and script: the latched one loops its 32 frames
    if (x->status_frame == 0.0F) return;   // (the motion of a status that began this tick starts its clock next tick)
    // A latched one waits out the stop another's hit puts on its victim (claim sm4sh.pikmin.latch-bite-phase: pk_lw_recall, two latched on
    // Fox: the first bites at 415, 447, then 481 (the second's bite at 465 between), 517 (two between); the second 465, 499, 535; 2 ticks
    // more for each other bite, the 3-tick stop less its own tick). Its own bite's stop is in its 32.
    if (x->status == S4PIK_ST_LATCH && x->iint[3] > 0) {
        const Entity *v = &w->entities[x->iint[3] - 1];
        // (and the stop of its victim's own hit on another: Fox's jab on Olimar, 5 ticks, puts its next bite 4 ticks later, pk_latch_attack
        // 451 for 447; claim sm4sh.pikmin.latch-knock)
        const s32 own = v->game == SM_GAME_SM4SH ? sm4sh_cext(v)->stop_victim : v->fighter.hitlag;
        const s32 swing = v->game == SM_GAME_SM4SH && own <= 0 ? sm4sh_cext(v)->stop_attack : 0;
        if (own <= 0) x->iint[9] = 0;
        if (swing > 0 || (own > 0 && !x->iint[9])) return;
    }
    x->frame += x->rate;
    if (x->motion == S4PIK_M_GRAB_ATTACK && x->frame >= 32.0F) {
        x->frame -= 32.0F;
        if (x->status == S4PIK_ST_LATCH) x->iint[6]++;
        script_anim_wrapped(&e->scripts[0]);
        script_anim_wrapped(&e->scripts[SM4SH_SOUND_THREAD]);
    }
    script_step(w, e, &e->scripts[SM4SH_SOUND_THREAD], x->rate, x->frame);
    script_step(w, e, &e->scripts[0], x->rate, x->frame - x->rate);
}
