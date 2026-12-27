// brawl_art_pit.c — Pit's articles (wnPitBow, wnPitBowArrow: ft_pit.rel, sora_melee.rel), on the article framework of brawl_article.c.
//
// Palutena's Bow makes two articles (the game's list, claim brawl.pit.articles): 0 the bow (wnPitBow, kind 90) in his hand, which the
// special's scripts animate (Set Anchored Article SubAction), and 1 the arrow (wnPitBowArrow, kind 91), made nocked at the end of the
// start motion. The firing motion's Article Event 02 (10 01, index 1) is ftPitTransactor::shootArticle (0x80A64F64): the arrow's
// toFly (0x80A69F54) takes the nock's place, turns to the aim (RA-Bit 17 of the fighter: forward, else straight up; mirrored for
// a fighter facing left), keeps the fighter's RA-Basic 0 (the charge frames) as RA-Float 0 and goes to its Fly status. Fly's init
// (wnPitBowArrowStatusUniqProcessFly::initStatus 0x80A6ADCC) gives the arrow its damage (IC 4005 + IC 4006 x charge frames, into
// RA-Basic 0, which the action script puts into the hitbox) and its speed along the aim (IC 4001 aimed forward, IC 4003 up); its
// execStatus (0x80A6AFA0) turns the aim by the stick of the fighter that shot it, IC 4004 degrees a frame times the stick's
// length, when the stick is within 45..135 degrees of the heading to either side. Constants: the arrow's block (kind 91) in
// brawl_article.c art_param_layout. Read with tools/brawl_lift.py (docs/porting/brawl.md step 4).
#include "brawl_article_int.h"

#include <stdio.h>
#include <string.h>

#include "brawl_env.h"
#include "brawl_fighter.h"
#include "brawl_kirby_copy.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_status.h"

static f32 pf(const BrawlArticleDef *d, u32 k) { return d && k < d->npf ? d->pf[k] : 0.0F; }

// Fly's status (a script, and the arrow's own part: the part below runs after the common bookkeeping)
enum { ARROW_NOCK = 0, ARROW_FLY = 1, ARROW_END = 2 };
// The distance from the hand to the arrow's own place along its aim (traced: 10.855 up, forward and mid-air; claim brawl.pit.arrow)
#define ARROW_NOCK_LEN 10.855F
// ... and Kirby's copy's: his hand (the copy file's article bone) to the arrow's place, fitted on the probe's forward (ground tap, held, air) and upward
// shots, which put it 0.52 and 0.43 nearer than Pit's length (claim brawl.kirby.copy-pit)
#define ARROW_NOCK_LEN_KIRBY 10.376F

// The nock's place: the owner's joint of the article's struct, in the world, as the pose of this update has it
static bool nock_pos(World *w, Entity *owner, const BrawlArticleDef *d, Vec3 *out)
{
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, owner, m);
    s32 k = d->bone;
    if (k < 0 || (u32)k >= nb) return false;
    *out = mat43_apply(&m[k], v3(0.0F, 0.0F, 0.0F));
    return true;
}

// ref: wnPitBow::activate (0x80A66AD8), wnPitBowArrow::activate (0x80A69DDC): Weapon::activate, then the arrow is "held" (no body
// stage tests: Ground.setTestCollStop, its link attribute) in status 0; both are made without a place of their own (the trace
// shows position 0 and lr 0 until the arrow flies)
void brawl_pit_start(World *w, Entity *owner, Entity *a, s32 *motion0, s32 *status0)
{
    (void)owner;
    a->posture.pos = a->posture.pos_prev = v3(0.0F, 0.0F, 0.0F);
    a->posture.facing = 0;
    // Weapon::Instance::Work: Int_Init_Life and Int_Life from the block's int (the trace shows it as 30 and it stays)
    const BrawlArticleDef *d = brawl_art_def(w, a);
    if (brawl_art(a)->code == BRAWL_ARTC_ARROW && d && d->npi) brawl_art(a)->la_int[3] = brawl_art(a)->la_int[4] = d->pi[0];
    *motion0 = 0;
    *status0 = 0;
    brawl_art(a)->visible = 1;
}

// ref: ftPitTransactor::shootArticle (0x80A64F64) -> wnPitBowArrow::toFly (0x80A69F54)
void brawl_pit_shoot(World *w, Entity *owner, u32 index)
{
    if (brawl_kirby_copy_code_kind(w, owner) != 0x17 || index != 1) return;
    Entity *a = brawl_owner_article(w, owner, 1);
    if (!a || brawl_art(a)->code != BRAWL_ARTC_ARROW || brawl_art(a)->status != ARROW_NOCK) return;
    BrawlArtExt *x = brawl_art(a);
    const BrawlExt *fx = brawl_cext(owner);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    Vec3 p = owner->posture.pos;
    nock_pos(w, owner, d, &p);
    f32 lr = (f32)owner->posture.facing;
    bool fwd = (fx->ra_bit[0] >> 17) & 1;
    f32 ang = fwd ? pf(d, 0) : pf(d, 2);
    if (lr < 0.0F) ang = 180.0F - ang;
    // (the arrow's model node sits at the hand and its top node, the article's place, is the model's length ahead of it along the aim)
    f32 sn, cs;
    brawl_sincos_fidx(BRAWL_DEG_TO_FIDX(ang), &sn, &cs);
    f32 len = brawl_char(w, owner)->base.kind == 0x05 ? ARROW_NOCK_LEN_KIRBY : ARROW_NOCK_LEN;
    a->posture.pos = a->posture.pos_prev = v3(p.x + len * cs, p.y + len * sn, 0.0F);
    a->posture.facing = owner->posture.facing;
    x->la_float[2] = ang;
    x->la_bit = (x->la_bit & ~(1u << 3)) | (fwd ? 1u << 3 : 0u);
    x->ra_float[0] = (f32)fx->ra_int[0];
    x->detached = 1;   // (shot: out of the bow's hands, soGenerateArticleManageModule::shoot; the owner's next arrow is another article)
    brawl_art_change_status(w, a, ARROW_FLY);
}

static void set_velocity(BrawlArtExt *x)
{
    f32 s, c;
    brawl_sincos_fidx(BRAWL_DEG_TO_FIDX(x->la_float[2]), &s, &c);
    x->speed[0] = x->la_float[1] * c;
    x->speed[1] = x->la_float[1] * s;
}

// ref: wnPitBowArrowStatusUniqProcessFly::initStatus (0x80A6ADCC)
void brawl_pit_arrow_status(World *w, Entity *a, s32 status)
{
    BrawlArtExt *x = brawl_art(a);
    if (status == ARROW_END) x->speed[0] = x->speed[1] = 0.0F;   // (its energy goes: the trace's velocity is 0)
    if (status != ARROW_FLY) return;
    const BrawlArticleDef *d = brawl_art_def(w, a);
    x->ra_int[0] = (s32)(pf(d, 5) + pf(d, 6) * x->ra_float[0]);
    x->la_float[1] = ((x->la_bit >> 3) & 1) ? pf(d, 1) : pf(d, 3);
    set_velocity(x);
}

// ref: wnPitBowArrowStatusUniqProcessFly::execStatus (0x80A6AFA0): the stick of the arrow's fighter (the one it is credited to, a
// reflector after a reflect) turns the aim
void brawl_pit_arrow_act(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->status != ARROW_FLY) return;
    // (the stick is the one of the fighter that shot it, whoever holds the arrow after a reflect: the weapon reads its spawner's controller)
    const Entity *o = world_entity(w, a->art.spawner);
    const BrawlArticleDef *d = brawl_art_def(w, a);
    f32 ang = x->la_float[2];
    if (o && o->kind == SM_KIND_FIGHTER) {
        f32 sx = brawl_cext(o)->pad.stick[0], sy = brawl_cext(o)->pad.stick[1];
        f32 m2 = sx * sx + sy * sy;
        f32 m = m2 <= 1.17549435e-38F ? 0.0F : sm_sqrtf(m2);
        if (m > 1e-5F) {
            f32 diff = ang - brawl_atan2_fidx(sy, sx) * (360.0F / 256.0F);
            while (diff > 180.0F) diff -= 360.0F;
            while (diff < -180.0F) diff += 360.0F;
            if (diff >= 45.0F) {
                if (diff <= 135.0F) ang -= m * pf(d, 4);
            } else if (diff <= -45.0F && diff >= -135.0F) {
                ang += m * pf(d, 4);
            }
        }
    }
    x->la_float[2] = ang;
    set_velocity(x);
}

// ref: wnPitBowArrow::reflect (0x80A6A33C): the aim turns half a circle
void brawl_pit_arrow_reflect(World *w, Entity *a)
{
    (void)w;
    brawl_art(a)->la_float[2] += 180.0F;
}

// The flight's step. The arrow's map test (Ground.setTestCollStop; wnPitBowArrow::activate) has a ground shape whose lowest point is
// ARROW_DEPTH under the arrow: where its step would take that point through a floor it stops at 0.99 x the fraction that reaches it
// (grCollisionTest::testCollisionMainAir; the traces: (10.389, 3.4) stepping (-7.308, -3.254) stops at (6.882, 1.842) over a floor at 0.65),
// requirement 0x0C holds on that frame and its Change Action 2 ends the flight. Every step along y 11.6..13.3 over the floor is 0.99 of the
// speed too and 1.0 from 14.9 up; the reach is taken between them (claim brawl.pit.arrow-map, divergence brawl.pit.arrow-map: walls and
// ceilings are not tested, the reach is a fit)
#define ARROW_DEPTH 1.1745F
#define ARROW_REACH 14.0F
bool brawl_pit_arrow_move(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->status != ARROW_FLY) return false;
    f32 dist;
    s32 line = env_floor_below(w, (Vec2){ a->posture.pos.x, a->posture.pos.y }, &dist);
    f32 k = line >= 0 && -dist >= -1.0F && -dist < ARROW_REACH ? 0.99F : 1.0F;
    Vec2 from = { a->posture.pos.x, a->posture.pos.y - ARROW_DEPTH }, to = { from.x + x->speed[0], from.y + x->speed[1] }, at;
    s32 hit;
    if (x->speed[1] < 0.0F && env_line_sweep(w, SM_LINE_FLOOR, from, to, &at, &hit)) {
        f32 f = (from.y - at.y) / (from.y - to.y);
        k *= f;
        x->touch_floor = 1;
    }
    a->posture.pos.x += x->speed[0] * k;
    a->posture.pos.y += x->speed[1] * k;
    a->kin.ch[0] = v3(x->speed[0], x->speed[1], 0.0F);
    return true;
}

// requirement 0x0C for the arrow: it met a floor in this frame's step
void brawl_pit_arrow_stage(World *w, Entity *a)
{
    (void)w;
    BrawlArtExt *x = brawl_art(a);
    x->stage = x->touch_floor;
    x->touch_floor = 0;
}

// ref: PSA 10 03 Remove Article: the id is the article struct's (Pit's data: the bow's 1, the arrow's 2), not its place in the list
void brawl_pit_remove(World *w, Entity *owner, u32 id)
{
    const BrawlChar *c = brawl_char(w, owner);
    for (u32 i = 0; i < c->narticles; i++)
        if ((u32)c->art[i].id == id)
            for (Entity *a; (a = brawl_owner_article(w, owner, i)) != NULL;) brawl_art_remove(w, a);
}

// ref: 10 02 "ONLY Article Event" in the exit scripts of the bow's statuses (taken when the next status is none of the bow's): the
// arrow that was nocked and not shot goes with the bow
void brawl_pit_event(World *w, Entity *owner, u32 ev)
{
    (void)ev;
    Entity *a = brawl_owner_article(w, owner, 1);
    if (a && brawl_art(a)->code == BRAWL_ARTC_ARROW && brawl_art(a)->status == ARROW_NOCK) brawl_art_remove(w, a);
}
