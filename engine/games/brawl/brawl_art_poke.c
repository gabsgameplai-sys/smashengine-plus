// brawl_art_poke.c — the Pokemon Trainer's Pokemon's weapons on the article framework of brawl_article.c: Ivysaur's Razor Leaf (wnPokeFushigisouLeafCutter, weapon
// kind 73, article 0), Bullet Seed (wnPokeFushigisouSeed, 74, article 1) and Vine Whip (wnPokeFushigisouVine, 75, article 2). Squirtle's Water Gun drops share
// F.L.U.D.D.'s class (brawl_article.c zwater_start) and Charizard's Flamethrower Bowser's (kbreath). Claims brawl.ivysaur.*.
#include "brawl_article_int.h"

#include "brawl_cliff.h"
#include "brawl_damage.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_stage.h"
#include "brawl_status.h"
#include "brawl_uniq.h"
#include "sm_env.h"
#include "sm_player.h"

bool brawl_pkart_code(u8 code)
{
    return code == BRAWL_ARTC_PLEAF || code == BRAWL_ARTC_PSEED || code == BRAWL_ARTC_PVINE || code == BRAWL_ARTC_PROCK || code == BRAWL_ARTC_PSTONE;
}

static const f32 kMouthY = -2.0F, kMouthZ = 5.0F;   // (the breath parameters' +0x48 / +0x44 in the common data, recovered from the probe's flame: the mouth in HeadN's frame)
static f32 pf(const BrawlArticleDef *d, u32 k) { return d && k < d->npf ? d->pf[k] : 0.0F; }
static s32 pi_(const BrawlArticleDef *d, u32 k) { return d && k < d->npi ? d->pi[k] : 0; }

// ref: ftPokeFushigisouTransactor::activeArticle (0x80A789B8): the seed leaves the bulb (node 33), straight up at the fighter's IC 4000 (the weapon's
// activate: the motion energy's speed (0, IC 4000)), for the life of the weapon's IC 24000 frames; a seed that meets the stage pops (the status 2 puff)
static void seed_start(World *w, Entity *owner, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, owner, m);
    Vec3 p = owner->posture.pos;
    // (Kirby's Ivysaur copy: from his HeadItmN, under the hat's bulb; the probe's seed to 1e-3, claim brawl.kirby.copy-poke)
    s32 node = brawl_char(w, owner)->base.kind == 0x05 ? brawl_kirby_head_item_node(w, owner) : 33;
    if (node >= 0 && (u32)node < nb) p = mat43_apply(&m[node], v3(0.0F, 0.0F, 0.0F));
    a->posture.pos = a->posture.pos_prev = v3(p.x, p.y + 3.6F, 0.0F);
    a->posture.facing = owner->posture.facing;
    x->speed[0] = 0.0F;
    x->speed[1] = brawl_ic_basic_f(w, owner, 4000);
    x->accel[0] = x->accel[1] = 0.0F;
}

// ref: ftPokeFushigisouTransactor::activeArticle (m116:1fe44), wnPokeFushigisouLeafCutter::activate (m116:2324c): the leaf leaves the fighter at an
// offset by his scale (IC 4005 / 4006 on the ground, 4007 / 4008 in the air), along IC 4004 degrees at speed IC 4002 (IC 4003 with RA-Bit 17); the
// brake IC 4000 of the weapon's constants takes the x speed down; LA-Float 2 the spin (a draw within its constants 1 and 2), 3 / 4 the heading
static void leaf_start(World *w, Entity *owner, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    const BrawlExt *ox = brawl_cext(owner);
    f32 lr = (f32)owner->posture.facing, scale = 1.0F;   // (Posture.getScale: 1)
    bool air = owner->situation == SM_AIR;
    f32 sp8 = brawl_ic_basic_f(w, owner, air ? 4007 : 4005), spc = brawl_ic_basic_f(w, owner, air ? 4008 : 4006);
    f32 speed = brawl_ic_basic_f(w, owner, ((ox->ra_bit[0] >> 17) & 1u) ? 4003 : 4002), ang = brawl_ic_basic_f(w, owner, 4004);
    a->posture.pos = a->posture.pos_prev = v3(owner->posture.pos.x + lr * (scale * sp8), owner->posture.pos.y + scale * spc, 0.0F);
    a->posture.facing = owner->posture.facing;
    f32 s, c;
    brawl_sincos_rad(0.017453292F * ang, &s, &c);
    x->speed[0] = lr * (speed * c);
    x->speed[1] = speed * s;
    x->accel[0] = x->accel[1] = 0.0F;
    x->la_float[2] = pf(d, 1) + (pf(d, 2) - pf(d, 1)) * brawl_randf(w, owner, "leaf_spin");
    x->la_float[3] = x->la_float[4] = ang;
    x->la_int[5] = 0;
    x->la_int[3] = x->la_int[4] = pi_(d, 0);
}

// ref: wnPokeFushigisouVine (article 2, bone 30): the whip waits where it was made, at the bulb's node, for the length of the move. Only its presence is
// ported: the whip's reach, hit and the catch of a fighter it meets are not (divergence brawl.ivysaur.vine)
static void vine_start(World *w, Entity *owner, Entity *a, s32 *status0)
{
    *status0 = 1;
    // (the pose is the previous motion's alone: the lean mix of the fall the move began in (FallAerial with FallAerialF by the stick, motion2 with a weight) is not
    // in it; the probe's whip in a B out of a fall stands at the pure FallAerial's bulb, 0.78 x 0.73 z off the mixed one)
    BrawlExt *ox = brawl_ext(owner);
    const f32 sw = ox->weight;
    ox->weight = 1.0F;
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, owner, m);
    ox->weight = sw;
    Vec3 p = owner->posture.pos;
    if (nb > 30) p = mat43_apply(&m[30], v3(0.0F, 0.0F, 0.0F));
    a->posture.pos = a->posture.pos_prev = p;
    a->posture.facing = owner->posture.facing;
}

// --- Charizard's Rock Smash ------------------------------------------------------------------------------------------------------------------------

static Entity *s_rock_from;   // (the rock that is throwing the stone being made: generate() passes no source to the start hook)

// ref: wnPokeLizardonRock::activate (m116:105ac): the rock stands where the fighter does, facing his way; LA-Float 2 the angle the stones fly around
// (his IC 4017), LA-Basic 5 the life of a stone (the constants' +0x18)
static void rock_start(World *w, Entity *owner, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    a->posture.pos = a->posture.pos_prev = owner->posture.pos;
    a->posture.facing = owner->posture.facing;
    x->la_float[2] = brawl_ic_basic_f(w, owner, 4017);
    x->la_int[5] = pi_(d, 2);
    x->la_bit |= 1u;
}

// ref: wnPokeLizardonRockStone::activate (m116:1355c): the stone leaves along the angle the rock gave it at the speed of its constants (4.5), facing
// the fighter's way (the x speed times his lr); both speed components fall by their share of the life, to stop in the life's last frame
static void stone_start(World *w, Entity *owner, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    Entity *rock = s_rock_from;
    const BrawlArticleDef *rd = rock ? brawl_art_def(w, rock) : NULL;
    BrawlArtExt *rx = rock ? brawl_art(rock) : NULL;
    if (!rock) return;
    // ref: m116:10800: the node 1 of the rock's model (its HaveN) is where the rock hangs, the fighter's hand (the struct's bone 57), so the stone leaves
    // from his hand's place as the pose has it now
    f32 ang = rx->la_float[2] + (180.0F * brawl_randf(w, owner, "rock_angle") - 90.0F);
    Vec3 p = rock->posture.pos;
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, owner, m);
    if (rd && rd->bone >= 0 && (u32)rd->bone < nb) p = v3(m[rd->bone].m[3][0], m[rd->bone].m[3][1], m[rd->bone].m[3][2]);
    (void)rng_gameplay(w, entity_index(w, owner), "rock_vis", 2);   // (which of the two stone models it shows)
    a->posture.pos = a->posture.pos_prev = p;
    a->posture.facing = rock->posture.facing;
    f32 lr = (f32)rock->posture.facing, sp = pf(rd, 3), s, c;
    brawl_sincos_rad(0.017453292F * ang, &s, &c);
    x->speed[0] = lr * (sp * c);
    x->speed[1] = sp * s;
    s32 life = pi_(rd, 2);
    f32 n = (f32)(life - 1);
    x->accel[0] = n > 0.0F ? sm_absf(x->speed[0]) / n : 0.0F;
    x->accel[1] = n > 0.0F ? sm_absf(x->speed[1]) / n : 0.0F;
    x->la_float[1] = -ang;
    x->la_int[5] = life;
}

// ref: ftPokeLizardonStatusUniqProcessCrushRock::exitStatus (m116:dd48): Article.shoot(1, 0, 1) lets the rock go as a hit ends the move, and its link event
// puts it in status 3 (m116:1076c; LA-Bit 0 off). It hangs where the model's HaveN is, the hand (the struct's bone 57), as the pose has it now, then
// falls: its action 3 (a hurtbox, no hitbox) ends with status 4 on the floor (claim brawl.charizard.rock-shot)
void brawl_pkart_rock_shoot(World *w, Entity *owner, Entity *rock)
{
    BrawlArtExt *x = brawl_art(rock);
    const BrawlArticleDef *rd = brawl_art_def(w, rock);
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, owner, m);
    if (rd && rd->bone >= 0 && (u32)rd->bone < nb) rock->posture.pos = rock->posture.pos_prev = v3(m[rd->bone].m[3][0], m[rd->bone].m[3][1], m[rd->bone].m[3][2]);
    x->detached = 1;
    x->la_bit &= ~1u;
    x->speed[0] = x->speed[1] = 0.0F;
    brawl_art_change_status(w, rock, 3);
}

// ref: wnPokeLizardonRockStatusUniqProcessCrushed::initStatus (m116:13ba8): a stone is asked for at once and the count starts
void brawl_pkart_status(World *w, Entity *a, s32 status)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code == BRAWL_ARTC_PROCK && status == 1) {
        x->ra_bit |= 1u;
        x->ra_int[1] = 0;
        // a first stone leaves with the status itself (the probe: two stones on the frame the rock is struck, though the count of the script's own throws
        // is one: the rock goes on to throw three more, then ends); the script's own throw of this frame follows in the rock's step
        Entity *o = world_entity(w, a->art.spawner);
        if (o) {
            s_rock_from = a;
            brawl_art_make(w, o, 2, a);
            s_rock_from = NULL;
        }
    }
}

// The rock's script event 10 0E: a stone is thrown (ref: m116:10800)
bool brawl_pkart_event(World *w, Entity *a, u32 code, u32 np, const u32 *pr)
{
    (void)np, (void)pr;
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_PROCK || code != 0x0E) return false;
    Entity *o = world_entity(w, a->art.spawner);
    if (!o) return true;
    s_rock_from = a;
    brawl_art_make(w, o, 2, a);
    s_rock_from = NULL;
    return true;
}

void brawl_pkart_start(World *w, Entity *owner, Entity *a, s32 *motion0, s32 *status0)
{
    BrawlArtExt *x = brawl_art(a);
    (void)motion0;
    x->visible = 1;
    if (x->code == BRAWL_ARTC_PSEED) seed_start(w, owner, a);
    else if (x->code == BRAWL_ARTC_PLEAF) leaf_start(w, owner, a);
    else if (x->code == BRAWL_ARTC_PVINE) vine_start(w, owner, a, status0);
    else if (x->code == BRAWL_ARTC_PROCK) rock_start(w, owner, a);
    else if (x->code == BRAWL_ARTC_PSTONE) stone_start(w, owner, a);
}

// ref: wnPokeFushigisouLeafCutterStatusUniqProcessMove::execStatus (m116:23ba8): every IC 24001 + 1 frames a new heading, the last one's within
// +-IC 4003 degrees by a draw; the heading is taken at once, and the speed (its length kept) turned to it
void brawl_pkart_act(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code == BRAWL_ARTC_PROCK && x->status == 1 && !x->fresh) {
        // ref: ...Crushed::execStatus (m116:13c10): a stone is asked for every IC (constants +0x10) frames, and past the constants' +0xc of them the rock ends
        const BrawlArticleDef *d = brawl_art_def(w, a);
        s32 t2 = x->ra_int[1], every = pi_(d, 1);
        if (every > 0 && (t2 + 1) % every == 0) x->ra_bit |= 1u;
        x->ra_int[1] = t2 + 1;
        if (x->ra_int[0] >= pi_(d, 0)) x->ra_bit |= 2u;
        return;
    }
    // action 4 of the let-go rock (ended on the floor): Wait 1 frame, Terminate Instance
    if (x->code == BRAWL_ARTC_PROCK && x->status == 4 && a->sm.frame >= 1) {
        x->remove = 1;
        return;
    }
    if (x->code == BRAWL_ARTC_PROCK && x->status == 3 && !x->fresh) {
        // the let-go rock falls by its constants' gravity (+4, 0.038 a frame) down to the fall limit (+8, 1.65): the speed is updated, then the rock moves by it
        const BrawlArticleDef *d = brawl_art_def(w, a);
        f32 v = x->speed[1] - pf(d, 1);
        x->speed[1] = v < -pf(d, 2) ? -pf(d, 2) : v;
        return;
    }
    if (x->code == BRAWL_ARTC_PSTONE && !x->fresh) {
        for (int k = 0; k < 2; k++) {
            f32 v = x->speed[k], b = x->accel[k];
            x->speed[k] = sm_absf(v) > b ? (v > 0.0F ? v - b : v + b) : 0.0F;
        }
        return;
    }
    if (x->code != BRAWL_ARTC_PLEAF || x->fresh) return;
    const BrawlArticleDef *d = brawl_art_def(w, a);
    Entity *o = world_entity(w, a->art.spawner);
    if (!o) return;
    {   // the energy's brake comes first, then the status turns the braked speed and the energy moves the article by it. The brake (IC 4000, x only) takes
        // exactly that off the x speed and the y speed falls by the same factor, so the speed keeps its heading (the probe's per-frame fall in length is
        // IC 4000 / cos(heading))
        f32 b = pf(d, 0), ax = sm_absf(x->speed[0]);
        f32 k = ax > b ? (ax - b) / ax : 0.0F;
        x->speed[0] *= k, x->speed[1] *= k;
    }
    s32 n = x->la_int[5] + 1;
    if (n > pi_(d, 1)) {
        x->la_float[4] = x->la_float[3] + (2.0F * pf(d, 3) * brawl_randf(w, o, "leaf_wobble") - pf(d, 3));
        n = 0;
    }
    x->la_int[5] = n;
    x->la_float[1] += x->la_float[2];
    x->la_float[3] = x->la_float[4];
    f32 v2 = x->speed[0] * x->speed[0] + x->speed[1] * x->speed[1];
    f32 len = v2 <= 1.17549435e-38F ? 0.0F : sm_sqrtf(v2);
    f32 s, c;
    brawl_sincos_rad(0.017453292F * x->la_float[3], &s, &c);
    x->speed[0] = (f32)a->posture.facing * (len * c);
    x->speed[1] = len * s;
}

// The leaf's energy moves it by the speed the status left (the brake and the turn are in brawl_pkart_act); the seed's moves straight
bool brawl_pkart_move(World *w, Entity *a)
{
    (void)w;
    BrawlArtExt *x = brawl_art(a);
    if (x->code == BRAWL_ARTC_PSTONE) {
        if (x->fresh) return true;
        a->posture.pos.x += x->speed[0];
        a->posture.pos.y += x->speed[1];
        a->kin.ch[0] = v3(x->speed[0], x->speed[1], 0.0F);
        return true;
    }
    if (x->code == BRAWL_ARTC_PROCK) {
        if (x->status == 3 && !x->fresh) {
            a->posture.pos.y += x->speed[1];
            a->kin.ch[0] = v3(0.0F, x->speed[1], 0.0F);
        }
        return true;
    }
    if (x->code == BRAWL_ARTC_PLEAF) {
        if (x->fresh) return true;
        a->posture.pos.x += x->speed[0];
        a->posture.pos.y += x->speed[1];
        a->kin.ch[0] = v3(x->speed[0], x->speed[1], 0.0F);
        return true;
    }
    return false;
}

// ref: wnPokeFushigisouLeafCutter::notifyEventAnimCmd (m116:236d4), event 6 (the action's loop, once it has met the stage): when the surface is met at a
// glancing angle (the angle between its normal and the speed, less a right angle, under the constants' IC 4004 = 22 degrees) the speed is reflected
// about it and kept at IC 4005 = 0.92 of that, the heading following; else the leaf ends (status 1)
void brawl_pkart_touch(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    f32 nx = x->touch_n[0], ny = x->touch_n[1], vx = x->speed[0], vy = x->speed[1];
    f32 v2 = vx * vx + vy * vy, len = v2 <= 1.17549435e-38F ? 0.0F : sm_sqrtf(v2);
    f32 dot = nx * vx + ny * vy;
    f32 ang = len > 0.0F ? brawl_acosf(dot / len) : 0.0F;
    if (57.29578F * ang - 90.0F < pf(d, 4)) {
        f32 k = 2.0F * dot, k2 = pf(d, 5);
        x->speed[0] = (vx - nx * k) * k2;
        x->speed[1] = (vy - ny * k) * k2;
        x->la_float[4] = 57.29578F * BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(x->speed[1], x->speed[0] * (f32)a->posture.facing));
    } else {
        brawl_art_change_status(w, a, 1);
    }
}

// The whip goes with the move that threw it, the tick the fighter's status changes (the probe: gone as Ivysaur's special ends)
void brawl_pkart_stage(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code == BRAWL_ARTC_PSTONE && x->status == 0) {
        // ref: wnPokeLizardonRockStone's ground shape: a stone that meets the floor ends (its notifyEventAnimCmd type 6 changes the status to 1, which terminates it);
        // the circle's radius is not read: the probe's stone ends with its centre 1.15 over the floor and not at 2.36 (divergence brawl.charizard.stone-floor)
        brawl_art_stage_ball(w, a, 2.0F);
        if (x->stage) brawl_art_remove(w, a);   // (status 1 is only Terminate Instance)
        return;
    }
    if (x->code == BRAWL_ARTC_PROCK) {
        // the let-go rock's ground shape: its centre rests 8.0 over the floor (the constants' ground offset -4 and a radius of 4: the probe's rock stops at
        // the floor + 8.0 with status 4, then goes); requirement 0x0C of its action 3 reads x->stage
        if (x->status == 4 && x->remove) {   // (action 4's Terminate Instance: brawl_pkart_act asked for it)
            brawl_art_remove(w, a);
            return;
        }
        if (x->status != 3) return;
        x->stage = 0;
        const BrawlArticleDef *d = brawl_art_def(w, a);
        f32 depth = 4.0F - pf(d, 0);
        Vec2 from = { a->posture.pos_prev.x, a->posture.pos_prev.y - depth }, to = { a->posture.pos.x, a->posture.pos.y - depth }, at;
        s32 line;
        if (!env_line_sweep(w, SM_LINE_FLOOR, from, to, &at, &line)) return;
        a->posture.pos.y = at.y + depth;
        x->speed[1] = 0.0F;
        x->stage = 1;
        x->ground = 1;
        return;
    }
    if (x->code != BRAWL_ARTC_PVINE) return;
    Entity *po = world_entity(w, a->art.spawner);
    // (the air tether's statuses keep the whip: Air_Lasso_Reach .. Failure, 0x80..0x83, the probe's vine runs on through them and goes with the last)
    u32 st = (u32)(po ? brawl_cext(po)->status : 0);
    if (po && st >= 0x80 && st <= 0x83) x->owner_status = st;
    if (!po || st != x->owner_status) brawl_art_remove(w, a);
}

// ref: ftPokeLizardonTransactor::activeArticle (0x80A73AA0), wnPokeLizardonBreath::activate (0x80A778B4): Bowser's flame (brawl_article.c kbreath_start)
// with Charizard's own constants. The flame leaves his mouth (node 33, offset (0, P+0x48, P+0x44) of the common data's breath parameters), along the
// angle IC 4000 + the head's turn (RA-Float 4) + IC 4001 x (a draw - 0.5), at the speed fraction of the speed fuel (LA-Float 23 over IC 4006) times a
// draw in the weapon's range, its scale the size fuel's fraction (LA-Float 22 over IC 4008). Life LA-Basic 4 and the hitbox's life LA-Basic 5.
void brawl_pkart_lbreath_start(World *w, Entity *owner, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    BrawlExt *ox = brawl_ext(owner);
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, owner, m);
    Vec3 p = owner->posture.pos;
    if (brawl_char(w, owner)->base.kind == 0x05) {
        // Kirby's copy: from his MouthN, at the same breath parameters of his file (IC 4015 / 4014 as the copy names them: word 43's +0x48 / +0x44; claim brawl.kirby.copy-poke)
        s32 mn = brawl_kirby_mouth_node(w, owner);
        if (mn >= 0 && (u32)mn < nb) p = mat43_apply(&m[mn], v3(0.0F, brawl_ic_basic_f(w, owner, 4015), brawl_ic_basic_f(w, owner, 4014)));
    } else if (nb > 33) {
        p = mat43_apply(&m[33], v3(0.0F, kMouthY, kMouthZ));
    }
    a->posture.pos = a->posture.pos_prev = p;
    a->posture.facing = owner->posture.facing;
    f32 ang = brawl_ic_basic_f(w, owner, 4000) + ox->ra_float[4];
    ang += brawl_ic_basic_f(w, owner, 4001) * (brawl_randf(w, owner, "lbreath_angle") - 0.5F);
    f32 fsp = ox->la_float[23] / brawl_ic_basic_f(w, owner, 4006);
    f32 lo = pf(d, 1), hi = pf(d, 2);
    f32 e1 = fsp * (lo + (hi - lo) * brawl_randf(w, owner, "lbreath_speed"));
    f32 sn, cs;
    brawl_sincos_fidx(BRAWL_DEG_TO_FIDX(ang), &sn, &cs);
    x->speed[0] = (f32)owner->posture.facing * (e1 * cs);
    x->speed[1] = e1 * sn;
    x->accel[0] = x->accel[1] = 0.0F;
    x->scale = ox->la_float[22] / brawl_ic_basic_f(w, owner, 4008);
    x->la_int[4] = pi_(d, 0), x->la_int[5] = pi_(d, 1);
}

// --- the Trainer's ball (wnPokeTrainerMBall, weapon kind 16, an item of the Trainer's file) --------------------------------------------------------
//
// Three balls, all of them standing where the probe's ball stands and moving through states by rows since they were made (claim brawl.pokemon.ball):
//   the match's start: state 0 (anim 2, 3), 1 (15 rows, anim 0..14), 2 (21 rows, anim 0..10), gone;
//   a Pokemon Change: state 0 (4 rows), 3 (77 rows, anim 0..76), 5 (the wait for the next Pokemon's files, the anim goes on from 77) until two ticks before the
//     next Pokemon's first record, then 6 (anim 0..10, held) for 59 rows;
//   a KO: state 0 (4 rows) at the restart point, 4 (47 rows: falling from 96.6 above it along the ball's own animation) and 6 until the revived Pokemon's Rebirth ends.
// The ball has no owner in the probe's rows (-1), faces right and stands "on the ground"; its ids are the item counter's (the start ball is item 0).

static void brawl_pkball_rows(World *w, Entity *a);

// The ball's own effects and sounds (its article's subaction scripts: sub 0 ef_poketrainer 5 on its node 10, sounds 5324 at +1 and 5326 at +16; sub 1 ef 4 at 0.8, sounds
// 5328 and, two ticks on, 5327; the Pokemon's call as it opens) for the match's start and a KO; a Pokemon Change's are asked for by brawl_players.c brawl_poke_ball. The
// KO ball also asks for the platform (ef_common 98, the effect follows the ball down: wnPokeTrainerMBall::shoot, updateRebirth). Rows are the ball's own count.
// ref: wnPokeTrainerMBall subactions 0 / 1 of the Trainer's file, probe rows of sp_squirtle_ko and sp_pokemon_change_chain; claims brawl.pokemon.ball-effects, brawl.pokemon.trainer-voice
static void pkball_cosmetics(World *w, Entity *a, s32 type, s32 r)
{
    if (type == 1) return;
    BrawlArtExt *x = brawl_art(a);
    s32 port = x->la_int[3];
    const Entity *act = port >= 0 && port < SM_MAX_PORTS ? player_active_c(w, port) : NULL;
    s32 s0 = type == 0 ? 2 : 4, s1 = type == 0 ? 17 : 51;   // (the rows its closed motion and its opening begin on)
    const Vec3 o = v3(0.0F, 0.0F, 0.0F);
    if (r == s0) {
        brawl_art_effect(w, a, (29u << 16) | 5u, -1, o, o, 1.0F, true, true);   // (it ends with the motion)
        if (type == 2) brawl_art_effect(w, a, 98u, -1, o, o, 1.0F, true, false);
    }
    if (r == s0 + 1) brawl_sound_play(w, a, 5324);
    if (r == s0 + 16 && type == 2) brawl_sound_play(w, a, 5326);   // (the start ball opens at its row 15: its sub 0 ends before)
    if (r == s1) {
        brawl_art_effect(w, a, (29u << 16) | 4u, -1, o, o, 0.8F, false, false);
        brawl_sound_play(w, a, 5328);
    }
    if (r == s1 + (type == 0 ? 1 : 2) && act) brawl_sound_play(w, a, brawl_poke_voice(brawl_char(w, act)->base.kind));
    if (r == s1 + 2) brawl_sound_play(w, a, 5327);
}

static const f32 kBallFall[47] = { 96.6341F, 90.1944F, 81.2697F, 70.6568F, 59.2409F, 47.8731F, 37.2664F, 27.9280F, 20.1370F, 13.9607F, 9.3002F, 5.9492F, 3.6517F, 2.1492F, 1.2119F, 0.6543F, 0.3379F, 0.1668F, 0.0786F, 0.0353F, 0.0151F, 0.0062F, 0.0024F, 0.0009F, 0.0003F, 0.0001F, 0.0000F, 0.0000F, 0.0000F, 0.0000F, 0.0000F, -0.0000F, -0.0000F, -0.0000F, -0.0000F, 0.0000F, -0.0000F, -0.0000F, 0.0000F, 0.0000F, 0.0000F, 0.0000F, 0.0000F, 0.0000F, 0.0000F, 0.0000F, -0.0000F };

Entity *brawl_pkball_make(World *w, Entity *owner, s32 port, s32 type, Vec3 pos, s32 limbo)
{
    Entity *a = article_spawn(w, &kBrawlGame, owner, 16, brawl_world(w)->item_serial++, 0);
    if (!a) return NULL;
    BrawlArtExt *x = brawl_art(a);
    x->chr = owner ? owner->fighter.chr : 0;
    x->la_int[3] = port;
    x->index = 0xFE;   // (no article of the owner's: brawl_art_def gives none)
    x->code = BRAWL_ARTC_PBALL;
    x->status = x->prev_status = 0;
    x->motion = -1;
    x->rate = 1.0F;
    x->visible = 1;
    x->founder = -1;
    x->req_status = -1;
    x->link = -1;
    x->la_int[0] = type;
    x->la_int[1] = type != 1 ? -1 : 0;   // (the start ball's and the KO ball's first rows come after a tick that has already stepped it: the harness' tick 0, the rebirth operator's act)
    x->la_int[2] = limbo;
    a->situation = SM_GROUND;
    a->posture.facing = 1;
    a->posture.pos = a->posture.pos_prev = pos;
    brawl_pkball_rows(w, a);
    return a;
}

// One row's state and animation frame by the rows since the ball was made (la_int[1]); the ball goes when its time is up
static void brawl_pkball_rows(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    s32 r = x->la_int[1], type = x->la_int[0];
    s32 st = 0;
    f32 fr = 0.0F;
    if (type == 0) {
        if (r < 2) st = 0, fr = (f32)(r + 2);
        else if (r < 17) st = 1, fr = (f32)(r - 2);
        else if (r < 38) st = 2, fr = (f32)(r - 17 < 10 ? r - 17 : 10);
        else {
            brawl_art_remove(w, a);
            return;
        }
    } else if (type == 1) {
        s32 six = 37 + x->la_int[2];   // (the row state 6 begins at: two before the next Pokemon's first record)
        if (r < 4) st = 0, fr = (f32)r;
        else if (r < 81) st = 3, fr = (f32)(r - 4);
        else if (r < six) st = 5, fr = (f32)(r - 4);
        else if (r < six + 59) st = 6, fr = (f32)(r - six < 10 ? r - six : 10);
        else {
            brawl_art_remove(w, a);
            return;
        }
    } else {
        if (r < 4) {
            st = 0, fr = (f32)(r + 1);
        } else if (r < 51) {
            st = 4, fr = (f32)(r - 4);
            a->posture.pos.y = 50.0F + kBallFall[r - 4];
        } else {
            st = 6, fr = (f32)(r - 51 < 10 ? r - 51 : 10);
            a->posture.pos.y = 50.0F;
            // (it goes with the platform: brawl_pkball_collide)
        }
    }
    x->status = st;
    x->frame = fr;
    pkball_cosmetics(w, a, type, r);
}

// Once a tick, at the article's act: the next row
void brawl_pkball_step(World *w, Entity *a)
{
    brawl_art(a)->la_int[1]++;
    brawl_pkball_rows(w, a);
}

// At the article's collide, after the fighters': a KO's ball goes the tick the revived Pokemon's Rebirth is over (the probe's last row is the one before its Fall)
void brawl_pkball_collide(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->la_int[0] != 2 || x->la_int[1] < 51) return;
    s32 port = x->la_int[3];
    const Entity *act = port >= 0 && port < SM_MAX_PORTS ? player_active_c(w, port) : NULL;
    s32 s = act ? brawl_cext(act)->status : -1;
    if (s == BST_REBIRTH) x->la_int[5] = 1;
    // (a Rebirth left within the tick it began, by a stick held on the first frame, is over just the same: the next Pokemon is out, so its platform is
    // gone; only a KO'd Pokemon still waiting in Dead / Standby keeps the ball. Without this the ball stood at the restart point for the rest of the
    // match: the fuzzer's obj_orphan / obj_stuck article kind 16, 2026-11-20)
    else if (x->la_int[5] || (s != BST_DEAD && s != BST_STANDBY)) brawl_art_remove(w, a);
}

// --- the Pokemon Trainer himself (ftPokeTrainer, ftKind 0x1C; claim brawl.pokemon.trainer-body) -----------------------------------------------------
//
// In the game he is a fighter of his own (the fourth instance of his player's entry) that stands on a line behind the stage (the stage's model 101: the nodes
// PokeTrainer<area>N and E, z about -23) and answers what his Pokemon do. Here he is an article with no hitbox: status, motion, frame, place, a yaw. The rules are
// read from the lifted code (ftPokeTrainer::*, the uniq Turn / Run / Move, ftPokeTrainerWanderingModule::*) and fitted to his logged records (the probe's "trainer" rows):
//   Entry 0x117 (motion 462, 121 frames; the start ball is thrown at its frame 4) -> Run 0x11F when the Pokemon is more than 75 away, else Wait.
//   Wait 0x119 (Wait1..3, a timer of 120 + 0..240 ticks, then Move 0x11E: 5 units, 2/3 of the time away from the nearest end of his line); Turn 0x121 (40 frames) when
//   the yaw to the Pokemon differs from his by more than a few degrees; Run at 1.1 a tick until within 17 of the Pokemon, then Brake 0x120 (a glide of 16.5 over 30 frames).
//   Pokemon Change 0x123 (Pchange, 150 frames, from the press), a KO 0x125 (Miss, 160 frames, from the KO ball), a special 0x122 (Special<F|R|L><Hi|mid|Lw>, 80 frames),
//   a taunt 0x127 (Appeal<Hi|S|Lw>, 85 frames), all from the same tick as the Pokemon's own status.
// The random choices use a private generator (the sim's streams belong to the traced rules). Read from the parameter block now (kTrTurnMin..kTrSpecAng); still assumed: the
// wait weights, which specials pick a side. Divergence brawl.pokemon.trainer-ai.
enum { TS_ENTRY = 0x117, TS_WAIT = 0x119, TS_MOVE = 0x11E, TS_RUN = 0x11F, TS_BRAKE = 0x120, TS_TURN = 0x121, TS_REACT = 0x122, TS_PCHANGE = 0x123, TS_MISS = 0x125, TS_APPEAL = 0x127 };
enum { TM_ENTRY = 462, TM_WAIT1 = 463, TM_WAIT2 = 464, TM_WAIT3 = 465, TM_TURNR = 466, TM_TURNL = 467, TM_MOVER = 468, TM_MOVEL = 469, TM_RUN = 470, TM_RUNR = 471,
       TM_BRAKER = 472, TM_BRAKEL = 473, TM_SPECIAL = 479, TM_MISS = 491, TM_PCHANGE = 493, TM_APPEAL = 500 };
// the motions' frame counts (the subactions of FitPokeTrainerMotionEtc.pac); a motion ends when its frame reaches count - 1
static s32 tr_len(s32 m)
{
    switch (m) {
    case TM_ENTRY: return 121;
    case TM_WAIT1: return 161;
    case TM_WAIT2: return 75;
    case TM_WAIT3: return 80;
    case TM_TURNR: case TM_TURNL: return 40;
    case TM_MOVER: case TM_MOVEL: return 50;
    case TM_RUN: case TM_RUNR: return 41;
    case TM_BRAKER: case TM_BRAKEL: return 90;
    case TM_MISS: return 160;
    case TM_PCHANGE: return 150;
    default: return m >= TM_APPEAL && m <= TM_APPEAL + 2 ? 85 : 80;
    }
}

static const f32 kTrRunSpeed = 1.1F, kTrBrakeDist = 16.5F, kTrStopNear = 17.0F, kTrRunFar = 75.0F, kTrEdge = 0.02F, kTrStep = 5.0F, kTrDepth = 23.0F;
// ref: ftPokeTrainerExtendParamAccesser::setup (80a8ebd4): the Trainer's block (header word 31; word 32 is the second table, the same but IC 4004 = 50): the floats
// IC 4000..4008 = 4, 0.5, 32, 32, 75, 18, 40, 45, 40 (the turn threshold, the largest turn, the yaw clamp, the run distance, the special's distance and angle limits),
// the ints IC 24000.. = 120, 240, 40, 360 (the wait timer base and its draw's range). Claim brawl.pokemon.trainer-params
static const f32 kTrTurnMin = 4.0F, kTrTurnMax = 32.0F, kTrYawMax = 32.0F, kTrSpecDist = 40.0F, kTrSpecAng = 45.0F;

static s32 tr_rnd(BrawlArtExt *x, s32 n)
{
    u32 s = (u32)x->la_int[1] * 1103515245u + 12345u;
    x->la_int[1] = (s32)s;
    return (s32)((s >> 16) % (u32)n);
}

// ra_float 0..1: the Pokemon's last place; 2: the status's start x; 3: the run's direction, the step's signed length; 4, 5: the turn's start and end yaw;
// la_float 0: the yaw (LA-Float 24); la_int 0: the wait timer (LA-Basic 65), 1: the generator, 3: the port, 5: the Pokemon's status last tick, 7: the tick its status began + 1
typedef struct TrArea { f32 l, r, z; } TrArea;

static TrArea tr_area(const World *w, s32 port)
{
    const Stage *st = world_stage(w);
    TrArea a = { -60.0F, 60.0F, -kTrDepth };
    f32 l[4] = { 0 }, r[4] = { 0 };
    bool hr[4] = { false, false, false, false }, hl[4] = { false, false, false, false };
    s32 n = 0;
    for (s32 i = 0; st && i < st->npoints; i++) {
        const StagePoint *p = &st->points[i];
        if (p->kind != SM_POINT_OTHER || (p->game_kind & 0xFF00) != BRAWL_PT_AREA) continue;
        s32 k = (p->game_kind >> 4) & 3;
        if (p->game_kind & 1) r[k] = p->pos.x, hr[k] = true, a.z = p->pos.z;
        else l[k] = p->pos.x, hl[k] = true;
        if (k + 1 > n) n = k + 1;
    }
    if (n) {
        s32 k = port % n;
        if (hr[k] && hl[k]) a.l = l[k], a.r = r[k];
    } else if (st) {
        a.l = st->bounds.left + 10.0F, a.r = st->bounds.right - 10.0F;
    }
    return a;
}

// where his line starts for a player (PokeTrainer<n>N of the stage's position model) and the floor under it
static Vec3 tr_start(const World *w, s32 port, const TrArea *ar)
{
    const Stage *st = world_stage(w);
    Vec3 p = { (port & 1) ? 60.0F : -60.0F, 0.0F, ar->z };
    for (s32 i = 0; st && i < st->npoints; i++)
        if (st->points[i].kind == SM_POINT_OTHER && st->points[i].game_kind == (BRAWL_PT_START | (port & 3))) p = st->points[i].pos;
    f32 d = 0.0F;
    if (env_floor_below(w, (Vec2){ p.x, p.y + 30.0F }, &d) >= 0) p.y = p.y + 30.0F + d + 0.01F;
    return p;
}

// ref: ftPokeTrainerWanderingModule::setDirectionTarget (80a93344), run by his Entry, Pchange and Miss: the yaw toward the target's place, 32 at most each way
static void tr_face_target(Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    f32 yaw = brawl_atan2_fidx(x->ra_float[0] - a->posture.pos.x, x->ra_float[1] - a->posture.pos.y) * (360.0F / 256.0F);
    if (yaw > 180.0F) yaw -= 360.0F;
    x->la_float[0] = yaw > kTrYawMax ? kTrYawMax : yaw < -kTrYawMax ? -kTrYawMax : yaw;
}

static void tr_set(World *w, BrawlArtExt *x, s32 status, s32 motion, f32 frame)
{
    x->status = status, x->motion = motion, x->frame = frame;
    x->la_int[7] = (s32)w->tick + 1;   // (the tick it began on: the frame counts from the next)
}

static bool tr_out(const Entity *pk)
{
    const BrawlExt *e = brawl_cext(pk);
    return pk->kind == SM_KIND_FIGHTER && !e->form_wait && !e->hidden && e->status != BST_DEAD && e->status != BST_STANDBY && e->status != BST_REBIRTH;
}

Entity *brawl_trainer_find(World *w, s32 port)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *a = &w->entities[i];
        if (brawl_is_article(a) && brawl_art(a)->code == BRAWL_ARTC_TRAINER && brawl_art(a)->la_int[3] == port) return a;
    }
    return NULL;
}

static void tr_wait(World *w, BrawlArtExt *x)
{
    s32 r = tr_rnd(x, 100);
    tr_set(w, x, TS_WAIT, r < 70 ? TM_WAIT1 : r < 85 ? TM_WAIT2 : TM_WAIT3, 0.0F);
}

// His first appearance for a player: the match's start (Entry) or, in a match that began without him, standing at his place already
Entity *brawl_trainer_ensure(World *w, s32 port)
{
    Entity *a = brawl_trainer_find(w, port);
    if (a || port < 0 || port >= SM_MAX_PORTS) return a;
    a = article_spawn(w, &kBrawlGame, NULL, 0x1C, 0x7000u + (u32)port, 0);
    if (!a) return NULL;
    BrawlArtExt *x = brawl_art(a);
    x->chr = 0;
    x->index = 0xFE;
    x->code = BRAWL_ARTC_TRAINER;
    x->prev_status = -1;
    x->rate = 1.0F;
    x->visible = 1;
    x->founder = -1;
    x->req_status = -1;
    x->link = -1;
    x->la_int[3] = port;
    x->la_int[1] = 0x2545F491 + port * 7919;
    TrArea ar = tr_area(w, port);
    a->situation = SM_GROUND;
    a->posture.facing = 0;
    a->posture.pos = a->posture.pos_prev = tr_start(w, port, &ar);
    if (w->tick < 118) {   // (the entrance began with the match: its first record is frame 2)
        tr_set(w, x, TS_ENTRY, TM_ENTRY, 1.0F + (f32)w->tick);
        x->la_int[7] = (s32)w->tick;
        const Entity *pk0 = player_active_c(w, port);
        x->ra_float[0] = pk0 ? pk0->posture.pos.x : a->posture.pos.x + 120.0F, x->ra_float[1] = pk0 ? pk0->posture.pos.y : a->posture.pos.y;
        tr_face_target(a);
    } else {
        tr_wait(w, x);
        x->la_int[0] = 120 + tr_rnd(x, 240);
    }
    return a;
}

// His reaction to the Pokemon's own status, the tick it begins on
void brawl_trainer_event(World *w, s32 port, s32 ev, s32 arg, const Entity *pk, const Vec2 *at)
{
    Entity *a = brawl_trainer_find(w, port);
    if (!a) return;
    BrawlArtExt *x = brawl_art(a);
    switch (ev) {
    case BRAWL_TE_CHANGE:
        tr_set(w, x, TS_PCHANGE, TM_PCHANGE, 0.0F);
        tr_face_target(a);
        break;
    case BRAWL_TE_KO:   // ref: ftPokeTrainer::trainerRestart (80a8b77c): LA-Float 19 / 20 the restart point, Miss from its frame 1
        if (at) x->ra_float[0] = at->x, x->ra_float[1] = at->y;
        tr_set(w, x, TS_MISS, TM_MISS, 1.0F);
        tr_face_target(a);
        break;
    case BRAWL_TE_SPECIAL: {   // ref: ftPokeTrainer::notifyEventPokemonSpecial (80a8de3c): the column by the Pokemon's side, the row by where it is
        if (!pk || x->status == 0x11B || x->status == TS_ENTRY) break;
        f32 dx = pk->posture.pos.x - a->posture.pos.x, dy = pk->posture.pos.y - a->posture.pos.y;
        f32 dist = sm_sqrtf(dx * dx + dy * dy + kTrDepth * kTrDepth), ang = brawl_atan2_fidx(dy, kTrDepth) * (360.0F / 256.0F);
        s32 col = 0;
        if (arg != 276) col = arg == 274 ? (pk->posture.facing > 0 ? 2 : 1) : (brawl_cext(pk)->pad.stick[0] > 0.0F ? 2 : 1);
        s32 row = 1;
        if (dist > kTrSpecDist) row = ang > kTrSpecAng ? 0 : ang < -kTrSpecAng ? 2 : 1;
        tr_set(w, x, TS_REACT, TM_SPECIAL + col * 3 + row, 0.0F);
        break;
    }
    case BRAWL_TE_APPEAL: tr_set(w, x, TS_APPEAL, TM_APPEAL + (arg < 0 ? 0 : arg > 2 ? 2 : arg), 0.0F); break;
    default: break;
    }
}

// what the Trainer does next from a status that ended: run, turn or wait (ftPokeTrainerGeneralTermDecideModuleImpl, terms 20000 and 20001)
static bool tr_move_or_turn(World *w, Entity *a, const Entity *pk, const TrArea *ar, bool turn)
{
    BrawlArtExt *x = brawl_art(a);
    f32 px = a->posture.pos.x, dx = x->ra_float[0] - px;
    if (!pk || !tr_out(pk)) return false;
    f32 dl = px - ar->l, dr = ar->r - px;
    f32 ne = dl < dr ? -1.0F : 1.0F, edge = dl < dr ? dl : dr, dir = dx < 0.0F ? -1.0F : 1.0F;
    if (sm_absf(dx) > kTrRunFar && !(dir == ne && edge < kTrStopNear)) {
        tr_set(w, x, TS_RUN, dir < 0.0F ? TM_RUNR : TM_RUN, 0.0F);
        x->la_float[0] = 0.0F;
        x->ra_float[3] = dir;
        return true;
    }
    f32 yaw = brawl_atan2_fidx(dx, kTrDepth) * (360.0F / 256.0F);
    yaw = yaw > kTrYawMax ? kTrYawMax : yaw < -kTrYawMax ? -kTrYawMax : yaw;
    if (turn && sm_absf(yaw - x->la_float[0]) > kTrTurnMin) {
        f32 d = yaw - x->la_float[0];
        d = d > kTrTurnMax ? kTrTurnMax : d < -kTrTurnMax ? -kTrTurnMax : d;
        tr_set(w, x, TS_TURN, d < 0.0F ? TM_TURNR : TM_TURNL, 0.0F);
        x->ra_float[4] = x->la_float[0], x->ra_float[5] = x->la_float[0] + d;
        return true;
    }
    return false;
}

static void tr_decide(World *w, Entity *a, const Entity *pk, const TrArea *ar, bool turn)
{
    BrawlArtExt *x = brawl_art(a);
    if (tr_move_or_turn(w, a, pk, ar, turn)) return;
    tr_wait(w, x);
    x->la_int[0] = 120 + tr_rnd(x, 240);
}

static f32 tr_clamp_x(f32 v, const TrArea *ar)
{
    return v < ar->l + kTrEdge ? ar->l + kTrEdge : v > ar->r - kTrEdge ? ar->r - kTrEdge : v;
}

void brawl_trainer_step(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    s32 port = x->la_int[3];
    const Entity *pk = player_active_c(w, port);
    TrArea ar = tr_area(w, port);
    if (pk && tr_out(pk)) x->ra_float[0] = pk->posture.pos.x, x->ra_float[1] = pk->posture.pos.y;
    // a taunt of the Pokemon (status 0x10C, its motion the AppealHi / S / Lw pair): the same tick
    if (pk) {
        s32 ps = brawl_cext(pk)->status;
        if (ps == 0x10C && x->la_int[5] != 0x10C && x->status != 0x11B) {
            s32 m = brawl_cext(pk)->motion;
            brawl_trainer_event(w, port, BRAWL_TE_APPEAL, m >= 444 && m <= 449 ? (m - 444) / 2 : 0, pk, NULL);
            x->frame = 1.0F;   // (the Pokemon's status began after this article's act of the tick before: one frame in)
        }
        x->la_int[5] = ps;
    }
    if ((s32)w->tick < x->la_int[7]) return;   // (it began this tick)
    f32 px = a->posture.pos.x;
    // his own effects (the gfx threads of Entry and Pchange: ef_poketrainer 1 at frame 4, 2 at Pchange's frame 76) and the start ball's throw (his frame 4)
    s32 fr = (s32)x->frame + 1;   // (the frame this tick will reach)
    if ((x->status == TS_ENTRY || x->status == TS_PCHANGE) && fr == 4) brawl_art_effect(w, a, (29u << 16) | 1u, -1, v3(0, 0, 0), v3(0, 0, 0), 1.0F, true, false);
    if (x->status == TS_PCHANGE && fr == 76) brawl_art_effect(w, a, (29u << 16) | 2u, -1, v3(0, 0, 0), v3(0, 0, 0), 1.0F, true, false);
    switch (x->status) {
    case TS_ENTRY:
        x->frame += 1.0F;
        if (x->frame >= (f32)(tr_len(TM_ENTRY) - 1)) tr_decide(w, a, pk, &ar, false);
        break;
    case TS_WAIT: {
        x->frame += 1.0F;
        if (x->la_int[0] > 0) x->la_int[0]--;
        if (tr_move_or_turn(w, a, pk, &ar, false)) break;   // (the run term comes before the timer; he turns only as a move or a brake ends)
        if (x->la_int[0] <= 0) {   // ref: ftPokeTrainerStatusUniqProcessMove::initStatus (80a91814): away from the nearest end of his line, 2 times in 3
            f32 dl = px - ar.l, dr = ar.r - px;
            f32 ne = dl < dr ? -1.0F : 1.0F, edge = dl < dr ? dl : dr, f0;
            if (edge < kTrStopNear) f0 = ne;
            else f0 = tr_rnd(x, 3) < 2 ? ne : -ne;
            tr_set(w, x, TS_MOVE, f0 > 0.0F ? TM_MOVER : TM_MOVEL, 0.0F);
            x->ra_float[2] = px, x->ra_float[3] = -f0 * kTrStep;
            break;
        }
        if (x->frame >= (f32)(tr_len(x->motion) - 1)) tr_wait(w, x), x->la_int[7] = (s32)w->tick;   // (the next of the loop: its frame 0 is this tick's)
        break;
    }
    case TS_MOVE: {
        x->frame += 1.0F;
        f32 t = (x->frame - 14.0F) / 30.0F;
        t = t < 0.0F ? 0.0F : t > 1.0F ? 1.0F : t;
        a->posture.pos.x = tr_clamp_x(x->ra_float[2] + x->ra_float[3] * (t * t * (3.0F - 2.0F * t)), &ar);
        if (x->frame >= (f32)(tr_len(x->motion) - 1)) tr_decide(w, a, pk, &ar, true);
        break;
    }
    case TS_TURN: {
        x->frame += 1.0F;
        f32 k = x->frame / (f32)(tr_len(x->motion) - 1);
        k = k > 1.0F ? 1.0F : k;
        x->la_float[0] = x->ra_float[4] + (x->ra_float[5] - x->ra_float[4]) * k;
        if (x->frame >= (f32)(tr_len(x->motion) - 1)) x->la_float[0] = x->ra_float[5], tr_decide(w, a, pk, &ar, false);
        break;
    }
    case TS_RUN: {
        f32 dir = x->ra_float[3];
        a->posture.pos.x = tr_clamp_x(px + dir * kTrRunSpeed, &ar);
        x->frame += 1.0F;
        if (x->frame >= 40.0F) x->frame -= 40.0F;
        px = a->posture.pos.x;
        f32 dx = x->ra_float[0] - px, dl = px - ar.l, dr = ar.r - px;
        f32 ne = dl < dr ? -1.0F : 1.0F, edge = dl < dr ? dl : dr;
        // ref: ftPokeTrainerStatusUniqProcessRun::execFixPos (80a91488): near enough, past the Pokemon, or near the end of his line ahead
        if (sm_absf(dx) < kTrStopNear || dx * dir < 0.0F || (edge < kTrStopNear && ne == dir)) {
            tr_set(w, x, TS_BRAKE, dir < 0.0F ? TM_BRAKER : TM_BRAKEL, 0.0F);
            x->ra_float[2] = px;
            x->ra_float[6] = sm_absf(dx) - 0.33F;   // (it stops 0.33 short of the Pokemon's place: the logged rows)
            x->ra_float[6] = x->ra_float[6] < 0.0F ? 0.0F : x->ra_float[6] > kTrBrakeDist + 0.1F ? kTrBrakeDist + 0.1F : x->ra_float[6];
        }
        break;
    }
    case TS_BRAKE: {
        x->frame += 1.0F;
        f32 dir = x->ra_float[3], u = x->frame >= 30.0F ? 1.0F : x->frame / 30.0F, q = 1.0F - (1.0F - u) * (1.0F - u);
        a->posture.pos.x = tr_clamp_x(x->ra_float[2] + dir * x->ra_float[6] * q, &ar);
        if (x->frame >= (f32)(tr_len(x->motion) - 1)) tr_decide(w, a, pk, &ar, true);
        break;
    }
    default:   // Pchange, Miss, a special, a taunt: they play out
        x->frame += 1.0F;
        if (x->frame >= (f32)(tr_len(x->motion) - 1)) tr_decide(w, a, pk, &ar, false);
        break;
    }
    a->posture.pos_prev = a->posture.pos;
}

// What the render draws of the Trainer and of his ball: the model's motion (the subaction), frame, yaw and place (render side; claims brawl.pokemon.trainer-body, brawl.pokemon.ball-model)
bool brawl_poke_prop(const World *w, const Entity *a, BrawlPokeProp *o)
{
    (void)w;
    if (!brawl_is_article(a)) return false;
    const BrawlArtExt *x = brawl_cart(a);
    if (x->code != BRAWL_ARTC_TRAINER && x->code != BRAWL_ARTC_PBALL) return false;
    o->what = x->code == BRAWL_ARTC_TRAINER ? 0 : 1;
    o->port = x->la_int[3];
    o->sub = x->motion;
    o->state = x->status;
    o->frame = x->frame;
    o->yaw = x->code == BRAWL_ARTC_TRAINER ? x->la_float[0] : 0.0F;
    o->pos = a->posture.pos;
    return true;
}

// The Trainer as the probe's "trainer" rows give him (port, status, motion, frame, pos, the yaw LA-Float 24): for comparing his rules with the game's
void brawl_trace_trainer(const World *w, FILE *o)
{
    bool first = true;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *a = &w->entities[i];
        if (!brawl_is_article(a) || brawl_cart(a)->code != BRAWL_ARTC_TRAINER) continue;
        const BrawlArtExt *x = brawl_cart(a);
        fprintf(o, "%s{\"port\":%d,\"status\":%d,\"motion\":%d,\"frame\":%.9g,\"pos\":[%.9g,%.9g,%.9g],\"yaw\":%.9g}", first ? ",\"trainer\":[" : ",", x->la_int[3], x->status,
                x->motion, x->frame, a->posture.pos.x, a->posture.pos.y, a->posture.pos.z, x->la_float[0]);
        first = false;
    }
    if (!first) fputs("]", o);
}
