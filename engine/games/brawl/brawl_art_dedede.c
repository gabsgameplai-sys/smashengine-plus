// brawl_art_dedede.c — King Dedede's weapons: the Super Dedede Jump's stars (wnDededeStar, kind 49; claim brawl.dedede.star), the Inhale's spat
// star (wnDededeStarmissile, 53) and the Waddle Dee Toss's minions (51 / 52). The classes are ft_dedede.rel's (module 117 in our dumps) and
// sora_melee.rel's wnDededeStarmissile; the flights and the minions' behaviour are their action scripts' (the moveset's articles, tools/brawltool
// ISO articles dedede N). Hooks from brawl_article.c: start (and the rest as each class needs them).
#include <string.h>

#include "brawl_article_int.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_damage.h"
#include "brawl_hit.h"
#include "brawl_sound.h"
#include "brawl_env.h"
#include "brawl_status.h"

static s32 pint(const BrawlArticleDef *d, u32 k) { return d && k < d->npi ? d->pi[k] : 0; }
static bool ra_bit(const BrawlExt *x, int n) { return (x->ra_bit[n / 32] >> (n % 32)) & 1; }
static void ra_clr(BrawlExt *x, int n) { x->ra_bit[n / 32] &= ~(1u << (n % 32)); }

static void follower_start(World *w, Entity *owner, Entity *a);
static void follower_attack(World *w, Entity *a);

bool brawl_dedede_code(u8 code) { return code == BRAWL_ARTC_DSTAR || code == BRAWL_ARTC_DSMISSILE || code == BRAWL_ARTC_DWADDLE || code == BRAWL_ARTC_DBEAM || code == BRAWL_ARTC_DJET; }

// ref: ftDededeTransactor::activeArticle (m117:8be8, 0x8107B254), m117:14f18 (0x81087584, wnDededeStar::activate): the landing's script raises
// RA-Bit 19 and makes a star, then RA-Bit 20 and the second. The first is placed at TopN + IC 4028 (7) across and IC 4029 (2) up, scaled by the
// fighter, and flies at 1.5 along 20 degrees (right and up); the second at IC 4030 / 4031 (-7, 2) along 160 (left and up). Its life is the
// struct's first int (20); the hitbox is its subaction's (5%, 70 degrees, kbg 65 bkb 8, fire).
static void star_start(World *w, Entity *owner, Entity *a)
{
    BrawlExt *xo = brawl_ext(owner);
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    f32 sc = brawl_char(w, owner)->model_scale;
    bool left = !ra_bit(xo, 19) && ra_bit(xo, 20);
    if (ra_bit(xo, 19)) ra_clr(xo, 19);
    else if (ra_bit(xo, 20)) ra_clr(xo, 20);
    f32 ox = brawl_ic_basic_f(w, owner, left ? 4030 : 4028), oy = brawl_ic_basic_f(w, owner, left ? 4031 : 4029);
    a->posture.pos = a->posture.pos_prev = v3(owner->posture.pos.x + ox * sc, owner->posture.pos.y + oy * sc, 0.0F);
    f32 deg = left ? 180.0F - 20.0F : 20.0F;
    f32 s, c;
    brawl_sincos_rad(0.017453292F * deg, &s, &c);
    x->speed[0] = 1.5F * c;
    x->speed[1] = 1.5F * s;
    x->la_int[3] = x->la_int[4] = pint(d, 0);
    a->posture.facing = left ? -1 : 1;
}

// ref: ftDededeTransactor::activeArticle (0x80AA0848), wnDededeStarmissile::activate (0x80AA43E8): the spat star, made by the Spit's script 10 ahead of and
// 8 above the fighter, flying at 4.0 (paramDededeStarmissile) along his facing, its speed falling by 0.13 a frame (execStatus); its hitbox is the
// weapon's data (12%, 70 degrees, 70 growth and base, size 2 on the star's node). The fighter's RA-Basic 4 gets its handle. Claim brawl.dedede.starmissile.
static void smissile_start(World *w, Entity *owner, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    f32 lr = (f32)owner->posture.facing;
    // (Kirby's copy, ftKirbyCopyAbilityProcess's own activeArticle: 7 ahead and 7 above, power 18; the probe's sp_kirby_copy_dedede, claim brawl.kirby.copy-dedede)
    bool kirby = brawl_char(w, owner)->base.kind == 0x05;
    f32 ox = kirby ? 7.0F : 10.0F, oy = kirby ? 7.0F : 8.0F;
    a->posture.pos = a->posture.pos_prev = v3(owner->posture.pos.x + lr * ox, owner->posture.pos.y + oy, 0.0F);
    a->posture.facing = owner->posture.facing;
    x->speed[0] = 4.0F * lr;
    x->speed[1] = 0.0F;
    x->accel[0] = 0.13F;
    x->link = -1;
    // the star is drawn at 1.9: the data's word 6 (paramDededeStarmissile), twice the owner's scale .95; the probe's frames show it as large as the swallow's ring (a scale of 0.95 drew it half that;
    // claim brawl.dedede.starmissile-scale)
    x->scale = 1.9F;
    x->ra_float[2] = 0.0F;
    brawl_ext(owner)->ra_int[4] = entity_index(w, a);
    x->ra_int[0] = kirby ? 18 : 12;   // RA-Basic 0, the power its execFixPos sets on every part (the probe: 12; the script's own hitbox says 0)
}

// ref: wnDededeStarmissileStatusUniqProcess::execStatus (0x80AA4BEC): the speed's length falls by RA-Float 0 (0.13) a frame, to nothing along x; then the energy
bool brawl_dedede_move_follower(World *w, Entity *a);
bool brawl_dedede_move(World *w, Entity *a)
{
    (void)w;
    BrawlArtExt *x = brawl_art(a);
    if (x->code == BRAWL_ARTC_DWADDLE) return brawl_dedede_move_follower(w, a);
    if (x->code == BRAWL_ARTC_DBEAM) {   // constant speed along its heading
        a->posture.pos.x += x->speed[0];
        a->posture.pos.y += x->speed[1];
        a->kin.ch[0] = v3(x->speed[0], x->speed[1], 0.0F);
        return true;
    }
    if (x->code != BRAWL_ARTC_DSMISSILE) return false;
    // ref: wnDededeStarmissileStatusUniqProcess::execStatus (0x80AA4BEC): node 1 turns about x by the data's +8 (15) degrees a frame (RA-Float 2, wrapped at 360)
    x->ra_float[2] += 15.0F;
    if (x->ra_float[2] > 360.0F) x->ra_float[2] -= 360.0F;
    f32 vx = x->speed[0], vy = x->speed[1];
    f32 len = sm_sqrtf(vx * vx + vy * vy);
    if (len > x->accel[0]) {
        x->speed[0] = vx * (len - x->accel[0]) / len;
        x->speed[1] = vy * (len - x->accel[0]) / len;
    } else {
        x->speed[0] = 0.0F;
    }
    a->posture.pos.x += x->speed[0];
    a->posture.pos.y += x->speed[1];
    a->kin.ch[0] = v3(x->speed[0], x->speed[1], 0.0F);
    return true;
}

static void beam_start(World *w, Entity *owner, Entity *a, const Entity *from);

void brawl_dedede_start(World *w, Entity *owner, Entity *a, const Entity *from, s32 *motion0, s32 *status0)
{
    (void)motion0;
    (void)status0;
    switch (brawl_art(a)->code) {
    case BRAWL_ARTC_DSTAR: star_start(w, owner, a); break;
    case BRAWL_ARTC_DSMISSILE: smissile_start(w, owner, a); break;
    case BRAWL_ARTC_DWADDLE: follower_start(w, owner, a); break;
    case BRAWL_ARTC_DBEAM: beam_start(w, owner, a, from); break;
    case BRAWL_ARTC_DJET:   // (the probe reads zeros: no position, no facing)
        a->posture.pos = a->posture.pos_prev = v3(0.0F, 0.0F, 0.0F);
        a->posture.facing = 0;
        break;
    default: break;
    }
}

// ref: wnDededeStarmissile::notifyEventLink (0x80AA46A0), event 25 from the swallowed fighter leaving the star: RA-Bit 0 up and it is deactivated
void brawl_dedede_star_release(World *w, Entity *star)
{
    BrawlArtExt *x = brawl_art(star);
    if (x->code != BRAWL_ARTC_DSMISSILE || x->ra_bit & 1u) return;
    x->ra_bit |= 1u;
    brawl_art_remove(w, star);
}


// --- King Dedede's Waddle minions (wnDededeFollower, kind 51 Dee / 52 Doo / 50 Gordo; claim brawl.dedede.follower) ----------------------------------------
// One article struct (the data header's word 45, 26 actions, 28 subactions) and a 108-byte record per kind (the def's rec[]): rec[2] its life (720 frames, the
// weapon's Int_Init_Life), rec[4] / rec[5] the base and the range of its walk (20 + randi(120) frames), rec[6] the walls it turns at before it goes (5),
// rec[7] / rec[8] and the per-kind weights of what it does after a walk, rec[11] the slide's brake (0.08 a frame), rec[12] the air drag (0.01), rec[14]
// the gravity (0.06) and rec[15] the fall limit (2.1), rec[16] the walk's speed (0.5). The actions and the hitbox are the moveset's scripts.
static f32 rf(const BrawlArticleDef *d, int k)
{
    f32 v;
    memcpy(&v, &d->rec[k], 4);
    return v;
}
static s32 ri(const BrawlArticleDef *d, int k) { return (s32)d->rec[k]; }
static f32 toward0(f32 v, f32 by) { return v > by ? v - by : v < -by ? v + by : 0.0F; }

// ref: wnDededeFollower::activate (m117:1f2ec, 0x81091958): made in the throwing hand's place with no body (the probe: position 0, no facing), life
// rec[2] (LA-Basic 4), its kind in RA-Basic 4 and LA-Basic 5, RA-Basic 6 rec[6], the gravity energy at rest accelerating -rec[14] to -rec[15]
static void follower_start(World *w, Entity *owner, Entity *a)
{
    (void)owner;
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    a->posture.pos = a->posture.pos_prev = v3(0.0F, 0.0F, 0.0F);
    a->posture.facing = 0;
    if (!d) return;
    x->la_int[3] = x->la_int[4] = ri(d, 2);
    x->la_int[5] = x->ftype;
    x->ra_int[4] = x->ftype;
    x->ra_int[6] = ri(d, 6);
    x->gy[0] = 0.0F, x->gy[1] = -rf(d, 14), x->gy[2] = -rf(d, 15);
    x->speed[0] = x->speed[1] = 0.0F;
    x->la_float[2] = rf(d, 1);   // its damage so far (Damage.addDamage(rec[1]) = 80): the knockback it takes grows from there
}

// ref: soGenerateArticleManageModule::shoot (10 09 index action) -> the minion thrown: at the hand's node (RHaveN, the struct's bone), along the aim
// (RA-Float 4 degrees; IC 4010 x IC 4011 for a smash flick, else IC 4010, as the speed) in the thrower's facing, in the action the script names (2)
void brawl_dedede_shoot(World *w, Entity *owner, u32 index, s32 action)
{
    if (index != 4) return;
    Entity *a = NULL;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *b = &w->entities[i];
        if (brawl_is_article(b) && brawl_cart(b)->code == BRAWL_ARTC_DWADDLE && brawl_cart(b)->index == 4 && b->art.credit == entity_index(w, owner) &&
            brawl_cart(b)->status <= 1)
            a = b;
    }
    if (!a) return;
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    BrawlExt *xo = brawl_ext(owner);
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, owner, m);
    if (d && d->bone >= 0 && (u32)d->bone < nb) a->posture.pos = v3(m[d->bone].m[3][0], m[d->bone].m[3][1], 0.0F);
    a->posture.pos_prev = a->posture.pos;
    a->posture.facing = owner->posture.facing;
    f32 spd = brawl_ic_basic_f(w, owner, 4010) * (((xo->ra_bit[0] >> 20) & 1) ? brawl_ic_basic_f(w, owner, 4011) : 1.0F);
    f32 sn, cs;
    brawl_sincos_rad(0.017453292F * xo->ra_float[4], &sn, &cs);
    x->speed[0] = (f32)owner->posture.facing * (spd * cs);
    x->speed[1] = 0.0F;
    x->gy[0] = spd * sn;
    // (let go from a cut-off throw, action 16: it drops with no speed; the probe, Fox's jab on a throw's tenth frame)
    if (action == 16) x->speed[0] = 0.0F, x->gy[0] = 0.0F;
    x->ground = 0;
    a->situation = SM_AIR;
    x->visible = 1;
    brawl_art_change_status(w, a, action);
}

// ref: wnDededeFollowerStatusUniqProcess::initStatus (m117:2205c, 0x810946C8): in the hold (0, 1) the first walk is rec[4] + randi(rec[5]) frames
// (RA-Basic 1, counted by RA-Basic 0); the turn (6) reverses the facing
static void follower_status(World *w, Entity *a, s32 status)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (!d) return;
    // ref: ...exitStatus (m117:22988): leaving the turn (6), a minion that has turned at walls rec[6] times goes (RA-Bit 4)
    if (x->prev_status == 6 && x->ra_int[4] != 2 && x->ra_int[2] >= ri(d, 6)) x->ra_bit |= 1u << 4;
    switch (status) {
    case 16:   // the recovery after a hit that left it on the floor: it is in the air for the frame (the probe: a jab on a walking Doo, ground False and the drag at the one frame of 16)
        if (x->ground && x->gy[0] == 0.0F) x->ground = 0, a->situation = SM_AIR;
        break;
    case 0: case 1:
        x->ra_float[4] = 0.0F;
        x->ra_int[1] = ri(d, 4) + (s32)rng_gameplay(w, entity_index(w, a), "follower_start", (u32)ri(d, 5));
        x->ra_int[0] = 0;
        break;
    case 5: x->speed[0] = (f32)a->posture.facing * rf(d, 16); break;   // (the walk's speed is set as the status begins; it moves the next frame)
    case 6: a->posture.facing = -a->posture.facing; break;
    case 3:   // the thrown minion that hit someone bounces back: half its speed turned round (rec[0]), up by rec[17] on what its fall had (the probe: -2.0484, -0.0154 gives 1.0242, 0.9846)
        x->speed[0] = -x->speed[0] * rf(d, 0);
        x->gy[0] = x->gy[0] + rf(d, 17);
        break;
    case 7:   // the hit taken: its damage adds up (RA-Float 4) and past rec[3] (35) it goes when the stun ends (RA-Bit 4); the launch is the hit's (kinetic type 41)
        if (!((x->ra_bit >> 4) & 1)) {
            x->ra_float[4] += x->ra_float[0];
            if (x->ra_float[4] >= rf(d, 3)) x->ra_bit |= 1u << 4;
        }
        x->speed[0] = x->ra_float[2];
        x->gy[0] = x->ra_float[3];
        x->ground = 0;
        a->situation = SM_AIR;
        break;
    case 8: if (x->ground) x->speed[0] = 0.0F; break;   // (the vanishing one stands still: the probe's Doo that goes from the attack through the walk to 8 in one update has no speed)
    case 11: case 14: x->ra_bit &= ~(1u << 3); break;
    case 17: x->ra_int[9] = 0; x->ra_bit &= ~(1u << 14); x->ra_float[9] = 7.5F; x->ra_float[10] = 5.0F; break;   // (the attack: the counters; IC 4006 / 4007)
    default: break;
    }
}

// ref: ...execStatus (m117:22354, 0x810949C0): the life (LA-Basic 4) counts down to RA-Bit 4 (it goes: action 8); in the walk (5) RA-Basic 0 counts to
// RA-Basic 1 and then the next doing is picked (m117:22a84): RA-Basic 3 from the weights, by randi
static void follower_act(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (!d || x->fresh) return;
    if (x->ra_int[4] == 2) return;   // (the Gordo: execStatus does nothing for RA-Basic 4 == 2; it has no life, no walk and no doings)
    if (x->status == 5) {
        if (x->ra_int[0] >= x->ra_int[1]) {
            if (x->ra_int[4] == 0) {   // m117:22b20 (Dee)
                s32 t2 = ri(d, 7), t3 = 6, t4 = 6, t5 = ri(d, 8), t6 = 6;   // (the shared weights 24000..24002 are 6 each; the kind's 24011 / 24012)
                s32 e1 = t4 + (t2 + t3), e2 = t5 + e1, e3 = t6 + e2;
                s32 t7 = (s32)rng_gameplay(w, entity_index(w, a), "follower_pick", (u32)e3);
                x->ra_int[3] = t7 < t2 ? 1 : t7 < t2 + t3 ? 2 : t7 < e1 ? 3 : t7 < e2 ? 5 : 6;
            } else if (x->ra_int[4] == 1) {   // m117:22cf0 (Doo)
                s32 t2 = ri(d, 7), t3 = ri(d, 8), e1 = 10 + (t2 + t3);   // (the shared IC 24005: 10)
                s32 t5 = (s32)rng_gameplay(w, entity_index(w, a), "follower_pick2", (u32)e1);
                x->ra_int[3] = t5 < t2 ? 1 : t5 < t2 + t3 ? 4 : 6;
            }
            x->ra_int[1] = ri(d, 4) + (s32)rng_gameplay(w, entity_index(w, a), x->ra_int[4] == 0 ? "follower_walk" : "follower_walk2", (u32)ri(d, 5));
            x->ra_int[0] = 0;
        }
        x->ra_int[0]++;
    }
    if (x->status == 17) follower_attack(w, a);
    if (x->status == 7 && x->ra_float[1] > 0.0F) x->ra_float[1] -= 1.0F;   // (the hitstun)
    if (x->la_int[4] > 0) {
        x->la_int[4]--;
        if (x->la_int[4] == 0) x->ra_bit |= 1u << 4;
    }
}

// the energies (ref: the weapon's motion and gravity energies): in the air the speed's x falls by the drag and the gravity energy accelerates; on the floor the
// slide (4) brakes by rec[11] and the walk (5) goes at rec[16] in its facing
// standing on a floor exactly (the half unit above it is the probe point of the map code below)
static bool minion_on_floor(World *w, const Entity *a)
{
    f32 dist;
    return env_floor_below(w, (Vec2){ a->posture.pos.x, a->posture.pos.y + 0.5F }, &dist) >= 0 && sm_absf(dist - 0.5F) < 0.02F;
}

bool brawl_dedede_move_follower(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (!d || x->hitlag > 0) return true;
    if (x->status <= 1) {   // (a minion picked up in its walk keeps going while held: the probe's walking Dee, 0.5 a frame, to the throw; one made in the hand has no speed)
        x->ground = 0;
        a->posture.pos.x += x->speed[0];
        a->kin.ch[0] = v3(x->speed[0], 0.0F, 0.0F);
        return true;
    }
    if (x->ra_int[4] == 2) a->situation = SM_AIR, x->ground = 0;   // (the Gordo's bounce leaves the floor at the next move)
    if (!x->ground) {
        if (x->status != 7) {   // (the hit's launch keeps its speed: kinetic type 41)
            // the drag brakes it down to rec[13] (0.3 for every kind; the Doo's rec[9] is 0.5, its drag went on below it in the probe) and no further (the Dee's fall off the edge: -0.5 to -0.3, then it stays)
            f32 lo = rf(d, 13), v = sm_absf(x->speed[0]);
            if (v > lo) {
                v -= rf(d, 12);
                if (v < lo) v = lo;
                x->speed[0] = x->speed[0] < 0.0F ? -v : v;
            }
        }
        // (that frame of 16 on the floor has no fall: it is back on the floor at once, below)
        bool hop = x->status == 16 && x->gy[0] == 0.0F && minion_on_floor(w, a);
        if (!hop) {
            x->gy[0] += x->gy[1];
            if (x->gy[0] < x->gy[2]) x->gy[0] = x->gy[2];
        }
        a->posture.pos.x += x->speed[0];
        if (!hop) a->posture.pos.y += x->gy[0];
    } else {
        // the action's kinetic type (its status data's byte): 34 the walk (the speed it has), 35 the stop (the turn), 36 the slide (braking by rec[11])
        s32 kin = x->status >= 0 && x->status < d->nactions ? (s32)((d->status_data[x->status][3] >> 13) & 0xFF) : 36;
        if (kin == 35) x->speed[0] = 0.0F;
        else if (kin != 34 && x->status != 7) x->speed[0] = toward0(x->speed[0], rf(d, 11));   // (a hit one on the floor keeps the launch's speed to the end of its hitstun, kinetic type 41: the probe's jab on a walking Doo, 1.002 for 20 frames)
        a->posture.pos.x += x->speed[0];
    }
    a->kin.ch[0] = v3(x->speed[0], x->gy[0], 0.0F);
    return true;
}

// the map: a falling minion that meets a floor stands on it (y = the floor + 0.01); one on the floor with none under it falls
void brawl_dedede_stage_follower(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    x->stage = 0;
    x->wall = 0;
    if (x->status <= 1) return;
    // the walk meets a wall (Ground.isTouch(6): either wall): the body's side, 4 out from its middle at half its height, against the wall the way it faces; it is
    // pushed back out of it. Untraced: no stage the engine offers has a wall at the height of a walking minion (claim brawl.dedede.follower-wall)
    if (x->status == 5 && x->ground) {
        Vec2 from = { a->posture.pos.x, a->posture.pos.y + 4.0F }, to = { a->posture.pos.x + (f32)a->posture.facing * 4.0F, a->posture.pos.y + 4.0F }, at;
        s32 line;
        if (env_line_sweep(w, a->posture.facing > 0 ? SM_LINE_RWALL : SM_LINE_LWALL, from, to, &at, &line)) {
            a->posture.pos.x = at.x - (f32)a->posture.facing * 4.0F;
            x->wall = 1;
        }
    }
    if (!x->ground) {
        Vec2 from = { a->posture.pos_prev.x, a->posture.pos_prev.y }, to = { a->posture.pos.x, a->posture.pos.y }, at;
        s32 line;
        if (x->ra_int[4] == 2) {   // the Gordo meets the floor and stays on it for the frame (its script's bounce, brawl_dedede_bounce, sends it up again)
            if (x->gy[0] <= 0.0F && env_line_sweep(w, SM_LINE_FLOOR, from, to, &at, &line)) {
                a->posture.pos.y = at.y;
                x->stage = 1;
                x->touch_n[0] = 0.0F, x->touch_n[1] = 1.0F;
                a->situation = SM_GROUND;
                x->ground = 1;
            }
        } else if (x->status == 16 && x->gy[0] == 0.0F && minion_on_floor(w, a)) {   // (the frame in the air of 16 on the floor: back on it, where it was)
            x->ground = 1;
            x->stage = 1;
            a->situation = SM_GROUND;
        } else if (x->gy[0] <= 0.0F && env_line_sweep(w, SM_LINE_FLOOR, from, to, &at, &line)) {
            a->posture.pos.y = at.y + 0.01F;
            x->ground = 1;
            x->stage = 1;
            x->gy[0] = 0.0F;
            a->situation = SM_GROUND;
        }
    } else {
        f32 dist;
        s32 line = env_floor_below(w, (Vec2){ a->posture.pos.x, a->posture.pos.y + 0.5F }, &dist);
        if (line < 0 || dist < -1.5F) {
            x->ground = 0;
            x->gy[0] = 0.0F;
            a->posture.pos.y += 0.01F;   // (the probe: the first frame in the air is 0.01 above the floor's)
            a->situation = SM_AIR;
        } else {
            a->posture.pos.y = a->posture.pos.y + 0.5F + dist + 0.01F;
            x->stage = 1;
        }
    }
}

// ref: ...execFixPos (m117:227e8, 0x81094E54): in the walk (5) a wall (the touch mask 6) turns it (6) and counts (RA-Basic 2); the hit reaction's timer (7)
// is not modelled. The minions' walls are not checked here (divergence brawl.dedede.follower-walls).
void brawl_dedede_fixpos(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    // ref: ...execFixPos (m117:227e8) case 7: the hitstun over (RA-Float 1 spent), the minion recovers (16)
    if (x->code == BRAWL_ARTC_DWADDLE && x->status == 7 && x->ra_float[1] <= 0.0F) brawl_art_change_status(w, a, 16);
    // ... case 5: a wall met in the walk turns it (6) and counts the turns (RA-Basic 2)
    if (x->code == BRAWL_ARTC_DWADDLE && x->status == 5 && x->wall) {
        x->ra_int[2]++;
        brawl_art_change_status(w, a, 6);
    }
    // ref: wnDededeStarmissileStatusUniqProcess::execFixPos (0x80AA4ED0): every attack part's power is RA-Basic 0
    if (x->code == BRAWL_ARTC_DSMISSILE)
        for (u32 i = 0; i < SM_HITBOXES; i++)
            if (a->hit.hb[i].state != SM_HB_OFF) a->hit.hb[i].damage = (f32)x->ra_int[0];
}

// ref: the minion's jump action (14) script, `Set Air/Ground` / kinetic type 39 at the jump's frame 10 (probe long_final, a Dee at tick 766: situation air, x speed 1.0 in its
// facing, y speed 1.2 that falls by the gravity rec[14] from the next tick, the x drag rec[12] to rec[9]; claim brawl.dedede.follower-jump). Without it the jump never left the
// floor and the action (waiting for the landing, 14 -> 4) never ended: the minion stood still to the end of its life.
// ref: the weapon's kinetic transactor (m117:16ab4, 0x81089120): the x speed is IC 4000 in its facing, the y speed IC 4001, the minion accessor's shared constants (1.0, 1.2;
// kept in pf[0], pf[1]); the same for every kind, only the Dee's was recorded
void brawl_dedede_jump(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    x->speed[0] = (f32)a->posture.facing * (d && d->npf > 1 ? d->pf[0] : 1.0F);
    x->gy[0] = d && d->npf > 1 ? d->pf[1] : 1.2F;
    x->ground = 0;
    a->situation = SM_AIR;
}

// ref: wnDededeFollower::notifyEventAnimCmd (m117:20080, 0x810926EC), event 6 (the action's stage contact, for the Gordo only: RA-Basic 4 == 2): the motion and
// gravity speeds are reflected about the floor's normal and each scaled, x by IC 4002 and the rising y by IC 4003 (0.9 both); a falling y never rebounds below
// 0. The Gordo's second touch is its end (action 2's script: RA-Basic 6, the bounces left, from rec[6] = 2, falls by one at each touch to RA-Bit 4). Claim brawl.dedede.gordo
void brawl_dedede_bounce(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (!d || d->npf < 4 || x->ra_int[4] != 2) return;
    f32 nx = x->touch_n[0], ny = x->touch_n[1];
    f32 dot = nx * x->speed[0] + ny * x->gy[0];
    f32 vx = x->speed[0] - 2.0F * nx * dot, vy = x->gy[0] - 2.0F * ny * dot;
    x->speed[0] = vx * d->pf[2];
    x->gy[0] = (vy < 0.0F ? 0.0F : vy) * d->pf[3];
    brawl_sound_play(w, a, 1025);   // (a2->Sound.playSE(1025): the Gordo's sound is this bounce's; the motion's sfx script (frame 5) is not run for it in the probe)
}

bool brawl_dedede_motion_ended(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (!d) return false;
    // a motion with no animation has ended at once (as every other article's, brawl_article.c): the Dee's pick 6 asks for the attack (17), whose subaction 19 has no clip
    // for it, and it stood there to the end of its life with the attack's frames counting up (found with a 9000-tick run, claim brawl.dedede.follower-stuck)
    if (x->motion < 0 || x->motion >= BRAWL_ART_SUBS || !d->clip[x->motion]) return true;
    f32 len = world_clip(w, d->clip[x->motion])->length;
    return x->frame >= len && !(d->sub_flags[x->motion] & 0x02);
}

void brawl_dedede_act(World *w, Entity *a)
{
    if (brawl_art(a)->code == BRAWL_ARTC_DWADDLE) follower_act(w, a);
}

void brawl_dedede_stage(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code == BRAWL_ARTC_DWADDLE) brawl_dedede_stage_follower(w, a);
    // the Doo's beam ends where it meets a floor (the probe: a beam through the stage's end goes on to its life's end)
    if (x->code == BRAWL_ARTC_DBEAM) {
        // (its ground shape is a ball: a downward beam ends once its lower edge meets the floor, 0.7 under its middle (fitted: the radius is in 0.37 .. 1.02); the probe's beam at 1.02 over a floor 0.65 high is
        // gone that frame, one at 1.67 is not; claim brawl.dedede.beam-floor)
        Vec2 from = { a->posture.pos_prev.x, a->posture.pos_prev.y - 0.7F }, to = { a->posture.pos.x, a->posture.pos.y - 0.7F }, at;
        s32 line;
        if (env_line_sweep(w, SM_LINE_FLOOR, from, to, &at, &line)) x->remove = 1;
    }
}

void brawl_dedede_status(World *w, Entity *a, s32 status)
{
    if (brawl_art(a)->code == BRAWL_ARTC_DWADDLE) follower_status(w, a, status);
}

// ref: Fighter::notifyEventLink case 60 (m117:94dc): a minion's end tells its thrower, whose LA-Basic 64 (the minions out) falls by one
void brawl_dedede_removed(World *w, Entity *a)
{
    Entity *o = (a->art.credit >= 0 && a->art.credit < w->nentities) ? &w->entities[a->art.credit] : NULL;
    if (o && o->kind == SM_KIND_FIGHTER && brawl_ext(o)->la_int[64] > 0) brawl_ext(o)->la_int[64]--;
}

// --- the Waddle Doo's beam (wnDededeWaddledooBeam, kind 52; the moveset's article 3, word 37: the 3% hitbox in its script) -----------------------------------
// Made by the Doo's attack (status 17) every IC 24004 (7) frames, IC 24003 (9) times, at its place plus (IC 4006, IC 4005) = (7.5 across, 5 up) in its facing,
// at IC 4007 = 5.0 along 80 degrees less 14 for each one made (RA-Float 8 = IC 4004 + IC 4005 x the count), its life 8 frames. Claim brawl.dedede.beam.
static void beam_start(World *w, Entity *owner, Entity *a, const Entity *from)
{
    (void)owner;
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (!from) return;
    x->pow_mul = 1.0F;   // (made by a minion, not by his move: no freshness bonus; the probe's beam deals its 3 as it is)
    f32 lr = (f32)from->posture.facing;
    a->posture.pos = a->posture.pos_prev = v3(from->posture.pos.x + lr * 7.5F, from->posture.pos.y + 5.0F, 0.0F);
    a->posture.facing = from->posture.facing;
    f32 sn, cs;
    brawl_sincos_rad(0.017453292F * brawl_cart(from)->ra_float[8], &sn, &cs);
    f32 spd = d && d->npf ? d->pf[0] : 5.0F;
    x->speed[0] = lr * (spd * cs);
    x->speed[1] = spd * sn;
    x->la_int[3] = x->la_int[4] = d && d->npi ? d->pi[0] : 8;
}

// ref: wnDededeFollowerStatusUniqProcess::execStatus case 0x11 (m117:22354): in the attack (17), once RA-Bit 14 is up, every IC 24004 frames while fewer than
// IC 24003 are made the next one is asked for (RA-Float 8 its angle, RA-Bit 13 the script's cue); the action's script then makes the article (10 0E)
static void follower_attack(World *w, Entity *a)
{
    (void)w;
    BrawlArtExt *x = brawl_art(a);
    if (!((x->ra_bit >> 14) & 1)) return;
    if (x->ra_int[9] < 9) {
        x->ra_int[10]--;
        if (x->ra_int[10] <= 0) {
            x->ra_float[8] = 80.0F + -14.0F * (f32)x->ra_int[9];
            x->ra_bit |= 1u << 13;
            x->ra_int[9]++;
            x->ra_int[10] = 7;
        }
    }
}

bool brawl_dedede_event(World *w, Entity *a, u32 ev, const u32 *pr, u32 np)
{
    (void)pr;
    (void)np;
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_DWADDLE || ((ev >> 16) & 0xFF) != 0x0E) return false;
    Entity *o = (a->art.credit >= 0 && a->art.credit < w->nentities) ? &w->entities[a->art.credit] : NULL;
    Entity *b = o ? brawl_art_make(w, o, 3, a) : NULL;
    // a beam in a slot below its maker's (a freed one is reused) missed this frame's Collide; the game's weapon is whole at once, its hitbox up on the frame it
    // is made (the probe: a beam made at the Doo's feet hits the fighter in front of it on that very tick)
    if (b && entity_index(w, b) < entity_index(w, a)) brawl_art_collide(w, b);
    return true;
}

// --- a minion as a fighter's victim (claim brawl.dedede.follower-hit) -----------------------------------------------------------------------------------
// ref: wnDededeFollower::activate / shoot (m117:1f2ec, 1f9d4: Area.setWhole 0 in the hold, 1 once let go) and the vanishing actions' Body Collision 3 (8, 9, 24, 25): a minion is hit
// in any other status, a hit one again (the probe: a second beam on a minion in its hitstun hits it anew); not a Gordo (RA-Basic 4) or RA-Bit 5; its hit area is
// the kind's hitData sphere on node 4 (the Dee 4.5, the Doo 4.5, the Gordo 4.0). The reaction is wnDededeFollowerDamageTransactorImpl (m117:23b50): the
// damage and the hit's hitstun, launch go to RA-Float 0..3 and the status request is 7 (the hit) at once.
bool brawl_dedede_hurt(const World *w, const Entity *a, Vec3 *centre, f32 *radius)
{
    const BrawlArtExt *x = brawl_cart(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (x->code != BRAWL_ARTC_DWADDLE || !d || d->hurt_r <= 0.0F || x->remove || x->fresh) return false;
    if (x->ra_int[4] == 2 || ((x->ra_bit >> 5) & 1)) return false;
    if (x->status == 0 || x->status == 1 || x->status == 8 || x->status == 9 || x->status == 24 || x->status == 25) return false;   // (the hold has no hit area on; the vanishing ones set Body Collision 3)
    Mat43 m[96];
    u32 nb = brawl_art_pose_at(w, a, x->frame, m);
    if (d->hurt_bone < 0 || (u32)d->hurt_bone >= nb) return false;
    *centre = v3(m[d->hurt_bone].m[3][0], m[d->hurt_bone].m[3][1], m[d->hurt_bone].m[3][2]);
    *radius = d->hurt_r;
    return true;
}

f32 brawl_dedede_percent(const Entity *a) { return brawl_cart(a)->la_float[2]; }

void brawl_dedede_hit(World *w, Entity *a, f32 damage, f32 hitstun, f32 vx, f32 vy, s32 lr, s32 hitlag)
{
    BrawlArtExt *x = brawl_art(a);
    x->la_float[2] += damage;
    x->ra_float[0] = damage;
    x->ra_float[1] = hitstun;
    x->ra_float[2] = vx;
    x->ra_float[3] = vy;
    a->posture.facing = lr;   // (it turns to the side the hit came from: the probe's minion faces its attacker)
    x->hitlag = (s16)hitlag;
    brawl_art_change_status(w, a, 7);
}

// ref: ftDededeStatusUniqProcessSpecialWaddledeeThrow::initStatus (0x810827B8) with the cap reached (LA-Basic 64 minions out, IC 24002): the first of his minions
// (in the order made) that can be taken (m117:20b30: not in the hold 0, 1, the hit 7, the vanishing 8, 9) is sent away (m117:20bbc: action 8) and the throw
// goes on with a new one (RA-Bit 24). False: none can be, and no minion is made.
bool brawl_dedede_expel(World *w, Entity *owner)
{
    Entity *pick = NULL;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *a = &w->entities[i];
        if (!brawl_is_article(a) || brawl_cart(a)->code != BRAWL_ARTC_DWADDLE || brawl_cart(a)->index != 4 || a->art.credit != entity_index(w, owner)) continue;
        s32 st = brawl_cart(a)->status;
        if (brawl_cart(a)->remove || st == 0 || st == 1 || st == 7 || st == 8 || st == 9) continue;
        if (!pick || a->art.id < pick->art.id) pick = a;
    }
    if (!pick) return false;
    brawl_art_change_status(w, pick, 8);
    return true;
}

// ref: ...SpecialWaddledeeThrow::exitStatus (0x81083184): a throw cut off with a minion in the hand (RA-Bit 23): from the sixth frame on (RA-Bit 18) it is let go
// as thrown but in the fall (RA-Bit 22: action 16), before that it is taken away
// ref: ftDededeWaddledeeSearchImpl::search (m117:11bc0, 0x8108422C): the nearest of the weapons (gfTask 12) of kind 51 that his item-pick area meets and that the class
// allows (m117:208e8: not the Gordo, not in the Final Smash, not in the hold, the hit or the vanishing: statuses 0, 1, 7, 8). The area is fitted as the items' (brawl_item_reach):
// the probe's minion walking away from him is taken at 16.30 in front of him (on the floor) and not at 16.80, its place the row of the tick's result; behind him and the height are
// the items' (untraced). Claim brawl.dedede.pickup
Entity *brawl_dedede_pick_target(World *w, const Entity *e)
{
    Entity *best = NULL;
    f32 bd = 1e9F, lr = e->posture.facing < 0 ? -1.0F : 1.0F;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *a = &w->entities[i];
        if (!brawl_is_article(a) || brawl_cart(a)->code != BRAWL_ARTC_DWADDLE) continue;
        const BrawlArtExt *x = brawl_cart(a);
        if (x->remove || x->fresh || x->ra_int[4] == 2 || ((x->ra_bit >> 5) & 1) || x->status == 0 || x->status == 1 || x->status == 7 || x->status == 8) continue;
        f32 dx = (a->posture.pos.x - e->posture.pos.x) * lr, dy = a->posture.pos.y - e->posture.pos.y;
        if (dx < -8.8F || dx > 16.55F || dy < -2.0F || dy > 14.0F) continue;
        f32 d2 = dx * dx + dy * dy;
        if (d2 < bd) bd = d2, best = a;
    }
    return best;
}

// ref: wnDededeFollower's link event (m117:209c8, 0x81093034): the minion is linked to his hand (node 54), his by team and owner, and held (status 1)
bool brawl_dedede_take(World *w, Entity *owner, Entity *minion)
{
    BrawlArtExt *x = brawl_art(minion);
    minion->art.credit = (s8)entity_index(w, owner);
    // (its hit is his Waddle Toss's now: SpecialS and its pick-up share the attack log, the probe's second hit reads the first one's queue entry: 6.3 of 7)
    x->owner_status = 0x113;
    x->pow_mul = brawl_stale_mul(w, owner, (s32)(0x10000u | 0x113u));
    x->visible = 1;
    brawl_art_change_status(w, minion, 1);
    return true;
}

void brawl_dedede_release(World *w, Entity *owner, bool thrown)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *a = &w->entities[i];
        if (!brawl_is_article(a) || brawl_cart(a)->code != BRAWL_ARTC_DWADDLE || brawl_cart(a)->index != 4 || a->art.credit != entity_index(w, owner) ||
            brawl_cart(a)->remove || brawl_cart(a)->status > 1)
            continue;
        if (thrown) brawl_dedede_shoot(w, owner, 4, 16);
        else brawl_art_remove(w, a);
        return;
    }
}
