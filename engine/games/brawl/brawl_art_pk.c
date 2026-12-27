// brawl_art_pk.c — Ness's and Lucas's PSI articles (wnNess*/wnLucas*, ft_ness.rel / ft_lucas.rel / sora_melee.rel), on the
// article framework of brawl_article.c.
//
// The two fighters share one set of classes (the same code in two modules; only the constants, the nodes and the move scripts
// differ): PK Flash (Ness) / PK Freeze (Lucas), PK Fire, PK Thunder with its trail, Ness's yo-yo and Lucas's Rope Snake. The
// articles' statuses and motions are the moveset's (PSA: brawl_article.c runs them); what is native here is each class's
// activate, its energies, its uniq processes and map contact. Read with tools/brawl_lift.py from a RAM dump (docs/porting/
// brawl.md step 4); probe scenarios tests/brawl/sp_ness_*, sp_lucas_*. Claims brawl.pk.* (research/brawl/claims.toml).
//
// Article indexes (the game's list; claim brawl.pk.articles): 0 PK Flash / Freeze, 1 PK Fire, 2 PK Thunder, 3 its trail, then
// Ness's 4 yo-yo and 5 yo-yo head, Lucas's 4 Rope Snake.
#include "brawl_article_int.h"

#include <stdio.h>
#include <string.h>

#include "brawl_damage.h"
#include "brawl_env.h"
#include "brawl_fighter.h"
#include "brawl_fxevent.h"
#include "brawl_hit.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_sound.h"
#include "brawl_status.h"

bool brawl_pk_code(u8 c) { return c >= BRAWL_ARTC_PKFLASH && c <= BRAWL_ARTC_HIMOHEBI; }

// The effects the articles and PSI Magnet ask for from code (claim brawl.pk.effects; ids from the probe's `from` column: activate / exitStatus /
// initStatus of wnNessPKFlash..., the PK Thunder unit's 0x8108ca44 (Lucas 0x81091ac0), the Magnet's 0x81083520 (Lucas 0x81088518)). Lucas's
// ids and offsets are the probe's too (sp_lucas_*); his absorption beam's geometry is not (claim brawl.pk.absorb-lucas)
static const PkFx kPkFx[] = {
    { 11u, 9, 10, 11, 3, 4, 2.0F, 4.0F, 12, 4, 6.5F, 0.0F, 37, 3711, 3708 },   // (snd_se_Ness_Special_L01 / _H03)
    { 27u, 12, 13, 14, 6, 7, 1.5F, 3.0F, 15, 2, 6.5F, 10.0F, 37, 5200, 5197 },  // (snd_se_lucas_Special_L01 / _H03)
};
const PkFx *brawl_pk_fx(u8 kind) { return kind == 0x1A ? &kPkFx[1] : &kPkFx[0]; }
static const PkFx *art_fx(const World *w, const Entity *a) { return brawl_pk_fx(brawl_art_char(w, a)->base.kind); }

static f32 pf(const BrawlArticleDef *d, u32 k) { return d && k < d->npf ? d->pf[k] : 0.0F; }
static s32 pint(const BrawlArticleDef *d, u32 k) { return d && k < d->npi ? d->pi[k] : 0; }
static bool is_ness(const World *w, const Entity *o) { return o->game == SM_GAME_BRAWL && brawl_char(w, o)->base.kind == 0x0A; }   // (a reflected head's owner may be another game's)

// The owner's node (a model node id < 300 is the skeleton's joint) in the world, the pose of this update.
static bool owner_node(World *w, Entity *o, s32 node, Vec3 *out)
{
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, o, m);
    if (node < 0 || (u32)node >= nb) return false;
    *out = mat43_apply(&m[node], v3(0.0F, 0.0F, 0.0F));
    return true;
}

// --- energies (wnKineticEnergyNormal, wnKineticEnergyGravity, the weapon's own set) ----------------------------------------------
// The article's energies: id 0 a soKineticEnergyNormal (the "motion": the speed the trace shows when it is on), id 2 a
// wnKineticEnergyGravity (a y speed with an acceleration and a fall limit); id 1 (a rotation) moves nothing.
// ref: soKineticEnergyNormal::updateEnergy 0x80794aac, wnKineticEnergyGravity::updateEnergy 0x808e6d4c
static void pk_energy_update(BrawlArtExt *x)
{
    if (x->en_on & 1u) brawl_energy_normal_update(&x->mo);
    if (x->en_on & 4u) {
        f32 v = x->gy[0] + x->gy[1];
        if (v < 0.0F && x->gy[2] > 0.0F && sm_absf(v) > sm_absf(x->gy[2])) v = -x->gy[2];
        x->gy[0] = v;
    }
}

static void pk_energy_clear(BrawlArtExt *x)
{
    x->mo.speed[0] = x->mo.speed[1] = 0.0F;
    x->gy[0] = 0.0F;
}

static void pk_energy_sync(Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    x->speed[0] = (x->en_on & 1u) ? x->mo.speed[0] : 0.0F;
    x->speed[1] = (x->en_on & 1u) ? x->mo.speed[1] : 0.0F;
    a->kin.ch[0] = v3(x->speed[0], x->speed[1], 0.0F);
}

// Position += the enabled energies' speeds
static void pk_advance(Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    f32 dx = (x->en_on & 1u) ? x->mo.speed[0] : 0.0F, dy = ((x->en_on & 1u) ? x->mo.speed[1] : 0.0F) + ((x->en_on & 4u) ? x->gy[0] : 0.0F);
    a->posture.pos.x += dx;
    a->posture.pos.y += dy;
    pk_energy_sync(a);
}

// 0E 04 / 0E 05 n on an article: energy n on / off (PSA names are swapped in the game's tables: claim brawl.ke.enable-params)
void brawl_pk_energy(World *w, Entity *a, u32 code, u32 id)
{
    (void)w;
    BrawlArtExt *x = brawl_art(a);
    if (id > 2) return;
    if (code == 0x04) x->en_on |= 1u << id;
    else x->en_on &= ~(1u << id);
    pk_energy_sync(a);
}

// A circle of radius r moving from pos_prev to pos against the stage: the position is pushed out of what it crosses and
// the touch (requirement 0x0C) is recorded. floor_n: the floor's normal if one was met.
static bool circle_sweep(World *w, Entity *a, f32 r, bool *floor)
{
    Vec2 from = { a->posture.pos_prev.x, a->posture.pos_prev.y }, to = { a->posture.pos.x, a->posture.pos.y }, at;
    s32 line;
    bool any = false;
    if (floor) *floor = false;
    if (to.y < from.y && env_line_sweep(w, SM_LINE_FLOOR, (Vec2){ from.x, from.y - r }, (Vec2){ to.x, to.y - r }, &at, &line)) {
        a->posture.pos.y = at.y + r;
        any = true;
        if (floor) *floor = true;
    }
    if (to.y > from.y && env_line_sweep(w, SM_LINE_CEIL, (Vec2){ from.x, from.y + r }, (Vec2){ to.x, to.y + r }, &at, &line)) {
        a->posture.pos.y = at.y - r;
        any = true;
    }
    if (to.x > from.x && env_line_sweep(w, SM_LINE_LWALL, (Vec2){ from.x + r, from.y }, (Vec2){ to.x + r, to.y }, &at, &line)) {
        a->posture.pos.x = at.x - r;
        any = true;
    }
    if (to.x < from.x && env_line_sweep(w, SM_LINE_RWALL, (Vec2){ from.x - r, from.y }, (Vec2){ to.x - r, to.y }, &at, &line)) {
        a->posture.pos.x = at.x + r;
        any = true;
    }
    return any;
}

// --- start (Weapon::activate and the owner's activeArticle) --------------------------------------------------------------------------

// PK Flash / PK Freeze (ref: ftNessTransactor::activeArticle 0x80A3422C: the owner's node 42 (Lucas 39) in the world; wnNessPKFlash::
// activate 0x80A37D7C, wnLucasPKFlash::activate 0x80A6DC3C): the article's block holds the life in frames (p0), the scale at its
// ends (p1, p2), the launch angle (p3, degrees) and speed (p4), the stick's acceleration (p5), the fall (p6), the speed limits (p7,
// p8), the bang's delay (p9) and damage (p10 + p11 x frames out). The motion energy goes (speed x sin(angle x lr), 0) with
// its limit p7 each way; the fall (the weapon gravity) starts at speed x cos(angle) up, falling by p6 to the limit p8.
static void flash_start(World *w, Entity *owner, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    Vec3 p = owner->posture.pos;
    // (Kirby's copy of Ness or Lucas: their node, the hip, is his bone 8 HipN, the probe's ball to 1e-4; claim brawl.kirby.copy-pk-node)
    owner_node(w, owner, brawl_char(w, owner)->base.kind == 0x05 ? 8 : is_ness(w, owner) ? 42 : 39, &p);
    // (the ball starts 3 above the node: the probe's first position on Ness and Lucas alike, to 1e-5; where the game adds it was not found)
    a->posture.pos = a->posture.pos_prev = v3(p.x, p.y + 3.0F, 0.0F);
    a->posture.facing = owner->posture.facing;
    f32 lr = (f32)owner->posture.facing;
    f32 e1 = 0.017453292F * pf(d, 3) * lr, s, c;
    brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(1.5707964F + e1), &s, &c);
    memset(&x->mo, 0, sizeof x->mo);
    x->mo.speed[0] = -pf(d, 4) * c;
    x->mo.stable[0] = x->mo.limit[0] = pf(d, 7);
    x->mo.limit[1] = x->mo.stable[1] = 0.0F;
    x->gy[0] = pf(d, 4) * s;
    x->gy[1] = -pf(d, 6);
    x->gy[2] = pf(d, 8);
    x->en_on = 1u | 4u;
    x->ra_float[1] = 0.0F;
    pk_energy_sync(a);
    // ref: wnNessPKFlash::activate / wnLucasPKFlash::activate: the ball's effect follows the article until its Move status is left
    const PkFx *fx = art_fx(w, a);
    brawl_art_effect(w, a, (fx->file << 16) | fx->bullet, 0, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, true, true);
}

// PK Fire's spark (ref: m101:c3e4, wnNessPKFire::activate m101:15838; Lucas m114:be7c / m114:15390): the owner's node 59 (Lucas 57)
// plus the fighter's block (IC 4006 ahead, 4007 up, at the model's scale), flying along the ground (4004, 4005) or air (4002, 4003)
// angle and speed with the motion energy fixed at that vector, the weapon gravity off at first (-p1, limit p2).
static void fire_start(World *w, Entity *owner, Entity *a)
{
    const BrawlChar *c = brawl_char(w, owner);
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    Vec3 p = owner->posture.pos;
    owner_node(w, owner, is_ness(w, owner) ? 59 : 57, &p);
    f32 lr = (f32)owner->posture.facing, sc = c->model_scale;
    bool air = owner->situation == SM_AIR;
    f32 ang = brawl_spf(w, c, air ? 2 : 4), spd = brawl_spf(w, c, air ? 3 : 5);   // (IC 4002 / 4003 air, 4004 / 4005 ground)
    f32 sn, cs;
    brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(ang), &sn, &cs);
    a->posture.pos = a->posture.pos_prev = v3(p.x + lr * (brawl_spf(w, c, 6) * sc), p.y + brawl_spf(w, c, 7) * sc, 0.0F);
    a->posture.facing = owner->posture.facing;
    memset(&x->mo, 0, sizeof x->mo);
    x->mo.speed[0] = x->mo.stable[0] = x->mo.limit[0] = lr * (spd * cs);
    x->mo.speed[1] = x->mo.stable[1] = x->mo.limit[1] = spd * sn;
    x->gy[0] = 0.0F;
    x->gy[1] = -pf(d, 1);
    x->gy[2] = pf(d, 2);
    x->en_on = 1u;
    x->rot_x = 0.0F;
    pk_energy_sync(a);
}

// --- PK Thunder (claim brawl.pk.thunder) ---------------------------------------------------------------------------------------------
// The head (wnNessPKThunder, kind 104; Lucas 79): from the owner's node 42 (Lucas 39) the motion energy flies it at the constants' speed
// along RA-Float 0, the heading (90 degrees up at first); each frame the stick, past its dead zone on either axis, turns the heading
// toward itself, by the angle between it and the flight when that is under 45 degrees (scaled: angle x turn / 45), else by the turn
// rate (8 degrees) the way the cross product says. It has no ground shape (soGroundModuleNull: it flies through the stage). Every second
// frame, while fewer than six trail units are out, it makes one (Article.generate: the owner's article 3), which follows the node
// ahead of it.
static f32 th_f(const World *w, const Entity *a, u32 field)   // 0 speed, 1 angle (degrees), 2 dead zone, 3 turn (degrees)
{
    const BrawlArticleDef *d = brawl_art_def(w, a);
    bool ness = brawl_art_char(w, a)->base.kind == 0x0A;
    return pf(d, ness ? field + 1 : field);
}

static void thunder_start(World *w, Entity *owner, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    Vec3 p = owner->posture.pos;
    owner_node(w, owner, is_ness(w, owner) ? 42 : 39, &p);
    a->posture.pos = a->posture.pos_prev = p;   // (the node, z too)
    a->posture.facing = owner->posture.facing;
    f32 spd = th_f(w, a, 0);
    x->ra_float[0] = 0.017453292F * th_f(w, a, 1);
    memset(&x->mo, 0, sizeof x->mo);
    x->mo.speed[1] = spd;
    x->mo.stable[0] = x->mo.stable[1] = x->mo.limit[0] = x->mo.limit[1] = spd;
    x->en_on = 1u;
    x->ra_int[0] = 0;
    pk_energy_sync(a);
}

static void thunder_exec(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const Entity *o = article_owner(w, a);
    f32 sx = o ? brawl_cext(o)->pad.stick[0] : 0.0F, sy = o ? brawl_cext(o)->pad.stick[1] : 0.0F;
    f32 thr = th_f(w, a, 2), turn = th_f(w, a, 3), spd = th_f(w, a, 0), ang = x->ra_float[0], f = ang;
    if (sm_absf(sx) > thr || sm_absf(sy) > thr) {
        f32 sn = brawl_rsqrtf(sx * sx + sy * sy), cn = brawl_rsqrtf(x->mo.speed[0] * x->mo.speed[0] + x->mo.speed[1] * x->mo.speed[1]);
        f32 ux = sx * sn, uy = sy * sn, vx = x->mo.speed[0] * cn, vy = x->mo.speed[1] * cn;
        f32 dot = 0.0F * 0.0F + (vx * ux + vy * uy), f7 = 0.0F;
        if (dot < 1.0F && dot > -1.0F) f7 = brawl_acosf(dot);
        f32 cross = vx * uy - vy * ux;
        if (f7 >= 0.7853982F) f = cross > 0.0F ? ang + 0.017453292F * turn : ang - 0.017453292F * turn;
        else f = cross > 0.0F ? ang + f7 / (45.0F / turn) : ang - f7 / (45.0F / turn);
    }
    while (f < -6.2831855F) f += 6.2831855F;
    while (f > 6.2831855F) f -= 6.2831855F;
    f32 s, c;
    brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(f), &s, &c);
    x->mo.speed[0] = spd * c;
    x->mo.speed[1] = spd * s;
    x->ra_float[0] = f;
}

// The newest trail unit of a head, NULL if none
static Entity *trail_newest(World *w, const Entity *head)
{
    Entity *best = NULL;
    s32 h = (s32)entity_handle(w, head);
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *t = &w->entities[i];
        if (brawl_is_article(t) && brawl_art(t)->code == BRAWL_ARTC_PKTRAIL && brawl_art(t)->founder == h && !brawl_art(t)->remove &&
            (!best || t->art.id > best->art.id))
            best = t;
    }
    return best;
}

static s32 trail_count(World *w, const Entity *head)
{
    s32 n = 0, h = (s32)entity_handle(w, head);
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *t = &w->entities[i];
        if (brawl_is_article(t) && brawl_cart(t)->code == BRAWL_ARTC_PKTRAIL && brawl_cart(t)->founder == h && !brawl_cart(t)->remove) n++;
    }
    return n;
}

// ref: wnNessPKThunderStatusUniqProcessMove::execFixPosCounter (0x8108A95C): a trail unit every second frame (RA-Basic 0 even) while
// fewer than six are out
static void thunder_counter(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    Entity *o = article_owner(w, a);
    if (o && trail_count(w, a) < 6 && (x->ra_int[0] & 1) == 0) brawl_art_make(w, o, 3, a);
    x->ra_int[0]++;
}

// The trail unit (wnNessPKThunderChild 0x1C220; claim brawl.pk.thunder): linked to the node ahead of it (the head for the first, the unit
// before for the rest), starting on it; each frame's fix position puts it where the registers say and shifts them: RA-Float 2/3 (its
// position next), 0/1 (the node as it was read the frame before), the node being the head's position or, for a unit after the first,
// that unit's position two frames ago
// The node a unit follows (Link.getParentModelNodeGlobalPosition(5, 0, 1)): the head's position, or the unit before's two frames ago
static Vec2 trail_node(World *w, const Entity *a)
{
    const BrawlArtExt *x = brawl_cart(a);
    const Entity *head = world_entity(w, (EntityHandle)x->founder);
    Vec2 node = { head->posture.pos.x, head->posture.pos.y };
    if (x->pk_parent >= 0) {
        const Entity *par = world_entity(w, (EntityHandle)x->pk_parent);
        const BrawlArtExt *px = brawl_cart(par);
        s32 want = (s32)w->tick - 2;
        node = (Vec2){ px->pk_hist[2][0], px->pk_hist[2][1] };
        for (int k = 0; k < 3; k++)
            if (px->pk_htick[k] == want) node = (Vec2){ px->pk_hist[k][0], px->pk_hist[k][1] };
    }
    return node;
}

static void trail_start(World *w, Entity *a, const Entity *head)
{
    BrawlArtExt *x = brawl_art(a);
    Entity *prev = head ? trail_newest(w, head) : NULL;
    const s32 nth = head ? trail_count(w, head) : 0;   // (units out before this one: the sixth asks for ThunderC, the five before it ThunderB)
    x->founder = head ? (s32)entity_handle(w, head) : -1;
    x->pk_parent = prev ? (s32)entity_handle(w, prev) : -1;
    if (!head) return;
    Vec2 p = trail_node(w, a);
    a->posture.pos = a->posture.pos_prev = v3(p.x, p.y, x->pk_parent < 0 ? head->posture.pos.z : 0.0F);   // (the head's z until its first fix position)
    a->posture.facing = 1;
    x->ra_float[0] = x->ra_float[2] = p.x;
    x->ra_float[1] = x->ra_float[3] = p.y;
    for (int k = 0; k < 3; k++) x->pk_hist[k][0] = p.x, x->pk_hist[k][1] = p.y, x->pk_htick[k] = (s32)w->tick - k;
    // ref: the unit's activate (ft_ness.rel m101:ca44, Lucas 0x81091ac0): its effect follows the unit, a little ahead of the node (probe sp_ness_pkthunder:
    // ThunderB at scale 2 offset z 4 on the first five units, ThunderC on the sixth; they end with the head)
    const PkFx *fx = art_fx(w, a);
    brawl_art_effect(w, a, (fx->file << 16) | (nth >= 5 ? fx->thunder_c : fx->thunder_b), 0, v3(0.0F, 0.0F, fx->thunder_z), v3(0.0F, 0.0F, 0.0F),
                     fx->thunder_scale, true, false);
    // ref: the same activate: the first unit (its index 0) plays the PK Thunder loop as its status sound (playStatusSE 3708, Lucas 5197; the probe's
    // sndModPlayStatus on the trail article in every sp_ness_pkthunder* / sp_lucas_pkthunder*). The first unit lives as long as the head (the units
    // are not replaced), and its sound module goes with it: brawl_pk_removed stops the loop. Claim brawl.pk.sound
    if (nth == 0) brawl_sound_status(w, a, fx->thunder_sfx);
}

static bool trail_link_ok(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    Entity *head = x->founder >= 0 ? world_entity(w, (EntityHandle)x->founder) : NULL;
    if (!head || !brawl_is_article(head) || brawl_art(head)->remove) return false;
    if (x->pk_parent < 0) return true;
    Entity *par = world_entity(w, (EntityHandle)x->pk_parent);
    return par && brawl_is_article(par) && !brawl_art(par)->remove;
}

// the unit's fix position (ref: wnNessPKThunderChildStatusUniqProcessMove::execFixPos 0x8108CD14)
static void trail_fixpos(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (!trail_link_ok(w, a)) return;
    Entity *head = world_entity(w, (EntityHandle)x->founder);
    (void)head;
    a->posture.pos.x = x->ra_float[2];
    a->posture.pos.y = x->ra_float[3];
    a->posture.pos.z = 0.0F;   // (Posture.setPos(RA-Float 2, 3, 0))
    x->ra_float[2] = x->ra_float[0];
    x->ra_float[3] = x->ra_float[1];
    Vec2 node = trail_node(w, a);
    x->ra_float[0] = node.x;
    x->ra_float[1] = node.y;
    // ref: execFixPos (0x8108CD14): Posture.setRot(deg(atan2(-(node.y - y), node.x - x)), 0, 0) with the position just set: the unit's model (the lightning's
    // length along its z) lies along the way to the node ahead (the probe's bolt is one zigzag along the trail)
    x->rot_x = 57.29578F * BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(-(node.y - a->posture.pos.y), node.x - a->posture.pos.x));
    // the history: this frame's position first
    for (int k = 2; k > 0; k--) {
        x->pk_hist[k][0] = x->pk_hist[k - 1][0];
        x->pk_hist[k][1] = x->pk_hist[k - 1][1];
        x->pk_htick[k] = x->pk_htick[k - 1];
    }
    x->pk_hist[0][0] = a->posture.pos.x;
    x->pk_hist[0][1] = a->posture.pos.y;
    x->pk_htick[0] = (s32)w->tick;
}

// --- Ness's yo-yo (claim brawl.pk.yoyo) ----------------------------------------------------------------------------------------------------
// The smash attacks' yo-yo is two articles, made by the first frame of Attack_Hi4_Start / Attack_Lw4_Start (ftNessStatusUniqProcessAttackHi4Start::
// initStatus 0x810815C0: two Article.generate; the head, wnNessYoyoHead kind 108 = the owner's article 5, is the first, id 0): the string
// (wnNessYoyo, 107, article 4) has no body of its own (the probe's position is the origin, its status follows the head's, its frame counts from
// its making); the head follows the owner's node 66 (Link.getParentModelNodeGlobalPosition(3, 66): the animation's, wnNessYoyoHeadStatusUniqProcess
// Shot::execStatus 0x810943CC), standing on a floor it would sink into (its ground shape a circle of radius 2), until the smash itself starts
// (Attack_Hi4 / Attack_Lw4: Takeup, status 2): it goes on from where it is to the node over ten frames (execStatus 0x81094CB4: 0.1 a frame of the
// way), then on it. RA-Bit 0 is the up smash's (r28 = 1; the down smash's is 0, with its lr turned round).
#define YOYO_NODE 66
static Vec3 yoyo_node(World *w, Entity *owner, bool *ok)
{
    Vec3 p = owner->posture.pos;
    *ok = owner_node(w, owner, YOYO_NODE, &p);
    return p;
}

static void yoyo_floor(World *w, Entity *a)
{
    f32 d;
    Vec2 q = { a->posture.pos.x, a->posture.pos.y + 2.01F };
    s32 line = env_floor_below(w, q, &d);
    brawl_art(a)->ground = 0;
    if (line < 0) return;
    f32 fy = q.y + d;
    if (a->posture.pos.y - 2.0F <= fy) a->posture.pos.y = fy + 2.01F, brawl_art(a)->ground = 1;   // (the circle's bottom on the line: put 0.01 above it)
}

// The head's per-frame position (execStatus): the owner's node in Shot, the blend toward it in Takeup
static void yoyo_head_move(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    Entity *o = article_owner(w, a);
    bool ok = false;
    Vec3 n = o ? yoyo_node(w, o, &ok) : a->posture.pos;
    a->posture.pos_prev = a->posture.pos;
    if (!ok) return;
    if (x->hitlag > 0) {   // (the head holds still through the hit's hitlag, its touch flag reading clear)
        x->ground = 0;
        return;
    }
    Vec3 node_now = n;
    if (x->status == 0) {
        a->posture.pos = n;
    } else if (x->status == 2) {
        n = v3(x->pk_hist[0][0], x->pk_hist[0][1], x->la_float[0]);   // (getParentModelNodeGlobalPosition(3, 66, 1): the node as the frame before had it)
        s32 k = x->ra_int[2];
        if (k < 10) {
            f32 f = 0.1F * (f32)k;
            if (f > 1.0F) f = 1.0F;
            if (f < 0.0F) f = 0.0F;
            a->posture.pos = v3(a->posture.pos.x * (1.0F - f) + n.x * f, a->posture.pos.y * (1.0F - f) + n.y * f, a->posture.pos.z * (1.0F - f) + n.z * f);
        } else {
            a->posture.pos = n;
        }
        x->ra_int[2] = k + 1;
    }
    yoyo_floor(w, a);
    x->pk_hist[0][0] = node_now.x, x->pk_hist[0][1] = node_now.y, x->la_float[0] = node_now.z;
}

void brawl_pk_yoyo_make(World *w, Entity *owner, bool lw)
{
    (void)lw;
    brawl_art_make(w, owner, 5, NULL);
    brawl_art_make(w, owner, 4, NULL);
}

void brawl_pk_yoyo_takeup(World *w, Entity *owner)
{
    Entity *h = brawl_owner_article(w, owner, 5), *s = brawl_owner_article(w, owner, 4);
    if (h && brawl_art(h)->status == 0) {
        brawl_art_change_status(w, h, 2);
        brawl_art(h)->ra_int[2] = 0;
        brawl_art(h)->ground = 0;   // (the take-up's first frame stands where it was: no floor touch)
    }
    if (s) brawl_art(s)->status = 2;
}

void brawl_pk_start(World *w, Entity *owner, Entity *a, const Entity *from, s32 *motion0, s32 *status0)
{
    BrawlArtExt *x = brawl_art(a);
    (void)motion0, (void)status0;
    x->scale = 1.0F;
    switch (x->code) {
    case BRAWL_ARTC_PKFLASH: flash_start(w, owner, a); break;
    case BRAWL_ARTC_YOYOHEAD: {
        bool ok;
        Vec3 p = yoyo_node(w, owner, &ok);
        bool lw = brawl_cext(owner)->status == 0x2D;
        a->posture.pos = a->posture.pos_prev = p;
        a->posture.facing = lw ? -owner->posture.facing : owner->posture.facing;
        if (!lw) x->ra_bit |= 1u;   // (RA-Bit 0: the up smash's scripts)
        break;
    }
    case BRAWL_ARTC_HIMOHEBI:   // Rope Snake: a body-less model article (the probe: position the origin, no status)
    case BRAWL_ARTC_YOYO:
        a->posture.pos = a->posture.pos_prev = v3(0.0F, 0.0F, 0.0F);
        a->posture.facing = owner->posture.facing;
        break;
    case BRAWL_ARTC_PKFIRE: fire_start(w, owner, a); break;
    case BRAWL_ARTC_PKTHUNDER: thunder_start(w, owner, a); break;
    case BRAWL_ARTC_PKTRAIL: trail_start(w, a, from); break;
    default: break;
    }
}

// --- per frame -----------------------------------------------------------------------------------------------------------------------------

// ref: wnNessPKFlashStatusUniqProcessMove::execStatus 0x80A38718: RA-Float 1 counts the frames (to p0), the stick's x
// (past 0.2) times p5 is the motion energy's acceleration (y none), and the scale goes from p1 to p2 over p0 frames
static void flash_move_exec(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    const Entity *o = article_owner(w, a);
    f32 f = x->ra_float[1] + 1.0F;
    if (f > pf(d, 0)) f = pf(d, 0);
    x->ra_float[1] = f;
    f32 sx = o ? brawl_cext(o)->pad.stick[0] : 0.0F, acc = 0.0F;
    if (sm_absf(sx) > 0.2F) acc = sx * pf(d, 5);
    x->mo.accel[0] = acc;
    x->mo.accel[1] = 0.0F;
    x->scale = pf(d, 1) + f * ((pf(d, 2) - pf(d, 1)) / pf(d, 0));
}

bool brawl_pk_move(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    switch (x->code) {
    case BRAWL_ARTC_PKFLASH:
        a->posture.pos_prev = a->posture.pos;
        if (x->status == 0) {
            flash_move_exec(w, a);
            pk_energy_update(x);
            pk_advance(a);
        }
        return true;
    case BRAWL_ARTC_PKTHUNDER:
        a->posture.pos_prev = a->posture.pos;
        thunder_exec(w, a);
        pk_energy_update(x);
        pk_advance(a);
        return true;
    case BRAWL_ARTC_PKTRAIL:
        a->posture.pos_prev = a->posture.pos;
        return true;
    case BRAWL_ARTC_YOYOHEAD:
        yoyo_head_move(w, a);
        return true;
    case BRAWL_ARTC_HIMOHEBI:
    case BRAWL_ARTC_YOYO:
        a->posture.pos_prev = a->posture.pos;
        return true;
    case BRAWL_ARTC_PKFIRE: {
        a->posture.pos_prev = a->posture.pos;
        const BrawlArticleDef *d = brawl_art_def(w, a);
        pk_energy_update(x);
        pk_advance(a);
        if (x->status == 1) {   // the pillar: its scale shrinks with its life (execStatus, m101:1673c)
            f32 s0 = pf(d, 4);
            x->ra_float[5] = x->scale;
            x->scale = s0 + (f32)x->la_int[4] * (1.0F - s0) / (f32)pint(d, 1);
        }
        return true;
    }
    default:
        return false;
    }
}

// The map: requirement 0x0C (the touch, any kind) and the position pushed out by the shape's radius
void brawl_pk_stage(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    bool floor = false;
    switch (x->code) {
    case BRAWL_ARTC_PKFLASH:
        x->stage = x->status == 0 && circle_sweep(w, a, 1.0F, &floor);
        break;
    case BRAWL_ARTC_PKFIRE: {
        // its shape is a point: the floor line it crosses moving down puts it at the line + 0.01 (the probe: the pillar rests at y 0.65 on
        // Final Destination's 0.64; the spark at 0.645 has not met it), a wall or ceiling it meets as a circle of no radius
        Vec2 from = { a->posture.pos_prev.x, a->posture.pos_prev.y }, to = { a->posture.pos.x, a->posture.pos.y }, at;
        s32 line;
        floor = false;
        if (to.y < from.y && env_line_sweep(w, SM_LINE_FLOOR, from, to, &at, &line)) {
            a->posture.pos.y = at.y + 0.01F;
            floor = true;
        }
        bool wall = circle_sweep(w, a, 0.0F, NULL);
        x->stage = floor || wall;
        x->touch_floor = floor;
        x->ground = floor;
        break;
    }
    case BRAWL_ARTC_PKTHUNDER:
        // its ground shape: a circle (radius between 1.4 and 2.1 from the probe's end of the head over a floor: 2); any line it meets
        // ends it (its action's reqC 255)
        x->stage = circle_sweep(w, a, 2.0F, &floor);
        break;
    default: break;
    }
}

// After the article's scripts: the bang's damage (ref: wnNessPKFlashStatusUniqProcessBang::execFixPosCounter 0x80A38BA8: the
// hitbox 0 is set to RA-Basic 1 each frame)
void brawl_pk_after_scripts(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    (void)w;
    if (x->code == BRAWL_ARTC_PKFLASH && x->status >= 1 && a->hit.hb[0].state != SM_HB_OFF) a->hit.hb[0].damage = (f32)x->ra_int[1];
    if (x->code == BRAWL_ARTC_PKTHUNDER) thunder_counter(w, a);
    if (x->code == BRAWL_ARTC_PKTRAIL) trail_fixpos(w, a);
}

// A requirement the article scripts ask: 0x08 reads a bit variable (the generic one); 0x0C is x->stage; the ground contact kinds
// (0x0C's second value) are read from the shape's touches
bool brawl_pk_requirement(World *w, Entity *a, u32 req, const u32 *pr, u32 np, bool *v)
{
    BrawlArtExt *x = brawl_art(a);
    (void)w, (void)pr, (void)np;
    switch (req & 0xFFFF) {
    case 0x0D:   // Link.isLink(5): the trail unit's node ahead is there
        if (x->code != BRAWL_ARTC_PKTRAIL) return false;
        *v = trail_link_ok(w, a);
        return true;
    case 0x0C:
        // 0x0C kind: 255 any touch; 8 the floor
        *v = np >= 1 && pr[1] == 8 ? x->touch_floor != 0 : x->stage != 0;
        return true;
    default: return false;
    }
}

// The article changed status (after the common bookkeeping, before its entry script runs)
void brawl_pk_status(World *w, Entity *a, s32 status)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    switch (x->code) {
    case BRAWL_ARTC_PKFLASH:
        if (status == 1 || (status == 2 && x->prev_status == 0)) {
            // ref: Move::exitStatus 0x80A388A4: kinetic type 2 clears the energies; the Bang::initStatus 0x80A38A5C reads the frames out
            pk_energy_clear(x);
            x->en_on = 0;
            pk_energy_sync(a);
        }
        if (status == 1 || status == 2) x->ra_int[1] = (s32)(pf(d, 10) + pf(d, 11) * x->ra_float[1]);
        // ref: Move::exitStatus asks for the end puff (it follows the article through the bang's wait), Bang::initStatus for the explosion at the ball,
        // at the ball's size (probe sp_ness_pkflash: 0.974 after 14 frames out, sp_ness_pkflash_hold 1.40 after 95)
        if (x->prev_status == 0 && status != 0) {
            const PkFx *fx = art_fx(w, a);
            brawl_art_effect(w, a, (fx->file << 16) | fx->bullet_end, 0, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, true, false);
        }
        if (status == 2) {
            const PkFx *fx = art_fx(w, a);
            brawl_art_effect(w, a, (fx->file << 16) | fx->bomb, -1, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), x->scale, false, false);
        }
        break;
    case BRAWL_ARTC_PKFIRE:
        if (status == 1) {   // (the pillar's up-shift: brawl_pk_resolve)
            x->la_int[4] = pint(d, 1);
            x->ra_float[5] = x->scale = 1.0F;
        }
        break;
    default: break;
    }
}

// Owner's Article Event 02 (soGenerateArticleManageModule::shoot -> ftNessTransactor::shootArticle 0x80A34358): PK Flash goes on to
// its bang (changeStatusForce 1)
void brawl_pk_eject(World *w, Entity *owner, u32 index, s32 arg)
{
    (void)arg;
    Entity *a = brawl_owner_article(w, owner, index);
    if (a && brawl_art(a)->code == BRAWL_ARTC_PKFLASH && brawl_art(a)->status == 0) {
        brawl_art(a)->detached = 1;
        brawl_art_change_status(w, a, 1);
    }
}

// A hit on a fighter (kind 1) or a shield (2) by the article's hitbox: ref: wnNessPKFire::notifyEventCollisionAttackCheck m101:15a68 -
// the spark goes on to its pillar on a hit; on a shield it ends
void brawl_pk_contact(World *w, Entity *a, Entity *vic, int kind)
{
    BrawlArtExt *x = brawl_art(a);
    (void)vic;
    if (x->code == BRAWL_ARTC_PKFIRE && x->status == 0) {
        if (kind == 1) x->req_status = 1;
        else x->remove = 1;
    }
    // The PK Flash / Freeze bang that hits a fighter is gone in that tick (the probe, sp_lucas_pkfreeze_ice: the bang makes its hit and the article is not in the
    // next row; a bang that hits nothing lasts its frames). Claim brawl.freeze.bang-hit
    if (x->code == BRAWL_ARTC_PKFLASH && x->status == 2 && kind == 1) x->remove = 1;
    // Ness's PK Thunder head that hits another fighter is gone in that tick, its trail with it (the probe, sp_ness_pkthunder_hit); Lucas's goes on
    // (wnLucasPKThunder keeps flying and shocking: the owner's playtest of 2026-10-23, and his probes). Claim brawl.pk.thunder-hit
    const Entity *own = article_owner(w, a);
    if (x->code == BRAWL_ARTC_PKTHUNDER && kind == 1 && own && vic != own && is_ness(w, own)) {
        x->remove = 1;
        s32 h = (s32)entity_handle(w, a);
        for (s32 i = 0; i < w->nentities; i++) {   // (the units follow the head out in the same tick)
            Entity *t = &w->entities[i];
            if (brawl_is_article(t) && brawl_art(t)->code == BRAWL_ARTC_PKTRAIL && brawl_art(t)->founder == h) brawl_art(t)->remove = 1;
        }
    }
}

// The Resolve phase after the frame's hits: PK Fire's spark that hit goes on to its pillar in the same tick (the status request is
// taken as the frame ends): the pillar's first script step puts its hitboxes where the spark was, and only then does
// Pillar::initStatus (0x81086BE0) lift the position by p0 (the probe: the hitboxes of the tick of the hit are 3 below the pillar's
// position, the next tick's on it)
void brawl_pk_resolve(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (x->code == BRAWL_ARTC_PKFIRE && x->req_status >= 0 && !x->remove) {
        s32 st = x->req_status;
        x->req_status = -1;
        brawl_art_change_status(w, a, st);
        if (a->scripts[0].script) script_step(w, a, &a->scripts[0], x->rate, x->frame);
        // (its gfx thread's first step is on the same tick as the hit too: the first PtcNessPKFireBomb is on the tick of the hit, not the next)
        if (a->scripts[BRAWL_ART_GFX_THREAD].script) script_step(w, a, &a->scripts[BRAWL_ART_GFX_THREAD], 1.0F, 0.0F);
        brawl_art_place_hitboxes(w, a);
        a->posture.pos.y += pf(d, 0);
        x->hb_renew = 1;
    }
    if (x->remove) brawl_art_remove(w, a);
}

// PK Fire's spark touches fighters at 2/3 of its hitbox's size (the probe: Lucas's spark, size 2.9, misses a hurtbox 1.94 from its
// swept centre and hits at 1.45: a radius between 1.45 and 1.94; five approaches). Unexplained: the game's scale for it was not found.
// Zelda's Din's Fire burst touches at its hitbox's size times its posture scale (RA-Float 3, kept by brawl_art_zelda.c) squared (brawl_zelda_reach_scale)
f32 brawl_pk_hit_scale(const World *w, const Entity *a)
{
    const BrawlArtExt *x = brawl_art(a);
    const BrawlChar *ch = brawl_art_char(w, a);
    if (x->code == BRAWL_ARTC_PKFIRE && x->status == 0 && ch && ch->base.kind == 0x0A) return 1.0F;
    if (x->code == BRAWL_ARTC_ZBANG) return x->ra_float[3] * x->ra_float[3];
    // Lucario's Aura Sphere touches at its hitbox's size times its model's scale (the probe: the charge-1 ball, scale 0.577, hits a hurtbox 1.8 off its centre, not 2.8;
    // claim brawl.lucario.ball-reach)
    if (x->code == BRAWL_ARTC_LBALL) return x->scale;
    // (R.O.B.'s Gyro, Ness's yo-yo swing and Toon Link's boomerang touch at their full size: their old reach factors (0.95, 0.75, 0.95) stood in
    // for the game's capsule / moving-sphere depth, brawl_capsule_sphere_depth; claims brawl.rob.gyro-reach, brawl.ness.yoyo-hit-scale,
    // brawl.toonlink.boomerang-reach)
    // the pillar's hitboxes reach by the posture scale of the tick before (the probe: sp_ness_pkfire_hit stops hitting at the tick the game's
    // pillar does; with this tick's scale the last hit comes a tick late)
    if (x->code == BRAWL_ARTC_PKFIRE) return x->status == 0 ? 0.6F : x->ra_float[5];
    return 1.0F;
}

// The article was removed
// ref: the spark's and the head's removal (ft_ness.rel m101:6b30 / 0x8108ab08): EraseSmoke (ef_common 34) where they end, the spark only before a hit
// made it the pillar (probe: sp_ness_pkfire no hit, sp_ness_pkthunder_*: one at every head's end, also off the stage)
void brawl_pk_removed(World *w, Entity *a)
{
    const BrawlArtExt *x = brawl_art(a);
    if ((x->code == BRAWL_ARTC_PKFIRE && x->status == 0) || x->code == BRAWL_ARTC_PKTHUNDER)
        brawl_art_effect(w, a, 34u, -1, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, false, false);
    if (x->code == BRAWL_ARTC_PKTRAIL && x->founder >= 0 && x->pk_parent < 0) brawl_sound_stop(w, a, art_fx(w, a)->thunder_sfx);   // (the first unit's loop: trail_start)
}

// PSI Magnet's dome: ft_ness.rel m101:3520 (SpecialLwHold::initStatus), asked for once per Magnet (the handle is RA-Basic 3, -1 from SpecialLw's
// start: the Hold entered again after an absorb asks for nothing), killed when the Magnet ends (probe sp_ness_magnet_laser: 229..333 across two
// absorbs). The fighter's own effect: follows his node 4 (Lucas 2)
void brawl_pk_magnet_start(World *w, Entity *fighter)
{
    BrawlExt *x = brawl_ext(fighter);
    if (x->ra_int[3] != -1) return;
    const PkFx *fx = brawl_pk_fx(brawl_char(w, fighter)->base.kind);
    f32 f[10] = { 0 };
    s32 iv[10] = { 0 };
    iv[0] = (s32)((fx->file << 16) | fx->magnet), iv[1] = fx->magnet_bone;
    f[3] = fx->magnet_y, f[4] = fx->magnet_z, f[8] = 0.9F;
    brawl_gfx_event(w, fighter, 0x11010000u, f, iv, 10);
    x->ra_int[3] = 1;
    // ref: the same initStatus: RA-Basic 2 = Sound.playSE(3711) (Lucas 5200, a loop) when it is -1, stopped (stopSEHandle) where the dome is killed. Claim brawl.pk.sound
    if (x->ra_int[2] < 0) {
        brawl_sound_play(w, fighter, fx->magnet_sfx);
        x->ra_int[2] = 1;
    }
}

void brawl_pk_magnet_end(World *w, Entity *fighter)
{
    BrawlExt *x = brawl_ext(fighter);
    if (x->ra_int[3] == -1) return;
    const PkFx *fx = brawl_pk_fx(brawl_char(w, fighter)->base.kind);
    f32 f[3] = { 0 };
    s32 iv[3] = { (s32)((fx->file << 16) | fx->magnet), 0, 0 };
    brawl_gfx_event(w, fighter, 0x11150000u, f, iv, 3);
    x->ra_int[3] = -1;
    if (x->ra_int[2] >= 0) brawl_sound_stop(w, fighter, fx->magnet_sfx);
    x->ra_int[2] = -1;
}
