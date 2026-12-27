// brawl_art_sonic.c — Sonic's spring (wnSonicGimmickJump, weapon kind 112, article 0; ft_sonic.rel = module 123 in our dumps), on the article framework of
// brawl_article.c. Claims brawl.sonic.spring.*.
//
// Spring Jump makes it in its first status (SpecialHi, 0x114: Generate Article 0, invisible) at Sonic's feet. It is a weapon that is also a gimmick: its
// constants (the data header's word 37 block; wnSonicGimmickJumpParamAccesser, eleven floats) are IC 4000 the launch speed (3.8), 4001 / 4002 the top
// node's offset from it (0, 10.5), 4003 its life in frames (240), 4005 its gravity (-0.05) and 4009 its bounce (1.5). When Sonic leaves 0x114
// (ftSonicTransactor's activeArticle, m123:b2b8 -> m123:134c4) a spring made on the ground attaches to it (RA-Bit 0, its area on) and stays in action 0 for its
// life; one made in the air (LA-Bit 3) goes on to action 1 (the fall, with its 4% hitbox), lands (action 3), hops up at 1.5 and goes (action 2) on the second landing.
// A fighter falling into the area of the grounded spring (ftAreaGimmickTermSpring) takes the common Gimmick_Spring (0xC3) and so Gimmick_Spring_Jump (0xC4)
// with RA-Float 4 / 5 the launch speed and angle and RA-Bit 12; he stands on the spring's top node. The area is not in the data we read: a box 15 wide (the probe: Sonic taken at 7.35 off its middle, not at 7.58) whose top is
// 2 above the top node (the probe: Sonic falling at 1.45 is taken at 13.145 over a spring whose node is at 11.15; divergence brawl.sonic.spring-area).
#include "brawl_article_int.h"

#include <string.h>

#include "brawl_damage.h"
#include "brawl_env.h"
#include "brawl_fighter.h"
#include "brawl_math.h"
#include "brawl_status.h"

enum { SPRING_ACTIVE = 1, SPRING_AIR = 2 };   // BrawlArtExt.en_on: activated by its owner; made in the air (LA-Bit 3)
#define GIMMICK_SPRING_JUMP 0xC4
#define SPRING_HALF_WIDTH 7.5F

bool brawl_sonic_code(u8 code) { return code == BRAWL_ARTC_SPRING; }

static f32 rf(u32 w) { f32 f; memcpy(&f, &w, 4); return f; }
// the article's constants: IC 4000 + i, the raw words of the block (so as not to depend on the layout's types)
static f32 kc(const BrawlArticleDef *d, u32 i, f32 dflt) { return d && i < d->nblk ? rf(d->blk[i]) : dflt; }

void brawl_sonic_start(World *w, Entity *owner, Entity *a, const Entity *from, s32 *motion0, s32 *status0)
{
    (void)from;
    BrawlArtExt *x = brawl_art(a);
    // made in the air (LA-Bit 3) when the move began in the air: SpecialHi's script sets RA-Bit 16 for it (the status's own situation is the air either way)
    bool in_air = (brawl_cext(owner)->ra_bit[0] >> 16 & 1u) != 0;
    x->visible = 1;
    a->posture.pos = a->posture.pos_prev = owner->posture.pos;
    a->posture.facing = owner->posture.facing;
    x->en_on = in_air ? SPRING_AIR : 0;
    x->touch_floor = 0;
    x->ground = 0;
    x->speed[0] = x->speed[1] = 0.0F;
    x->accel[0] = x->accel[1] = 0.0F;
    x->gspeed = 0.0F;
    x->ra_bit = 0;
    *motion0 = -1;
    *status0 = 0;
    (void)w;
}

// ref: wnSonicGimmickJump's activation by ftSonicTransactor::activeArticle (m123:b2b8 -> m123:134c4), when its owner leaves SpecialHi: on the ground it
// attaches (RA-Bit 0, the gimmick area on), in the air it goes to its fall
void brawl_sonic_owner_status(World *w, Entity *owner, Entity *a, s32 status)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_SPRING || (x->en_on & SPRING_ACTIVE) || x->owner_status != 0x114 || (u32)status == 0x114) return;
    (void)owner;
    x->en_on |= SPRING_ACTIVE;
    if (x->en_on & SPRING_AIR) brawl_art_change_status(w, a, 1);
    else {
        x->ra_bit |= 1u;
        x->ground = 1;   // attached to the floor (the probe's "ground" and situation)
    }
}

void brawl_sonic_status(World *w, Entity *a, s32 status)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_SPRING) return;
    const BrawlArticleDef *d = brawl_art_def(w, a);
    switch (status) {
    case 1: {   // the fall: gravity from rest, and a turn of IC 4007 + randf x (IC 4008 - IC 4007) degrees a frame (2 .. 12) with its lr
        x->accel[1] = kc(d, 5, -0.05F);
        x->speed[1] = 0.0F;
        x->touch_floor = 0;
        f32 r = brawl_randf(w, a, "spring_spin");
        x->ra_float[1] = (kc(d, 7, 2.0F) + r * (kc(d, 8, 12.0F) - kc(d, 7, 2.0F))) * (a->posture.facing < 0 ? -1.0F : 1.0F);
        break;
    }
    case 3:   // the hop after the first landing: up at the bounce speed, turning IC 4010 (28) degrees a frame with its lr
        x->accel[1] = kc(d, 5, -0.05F);
        x->speed[1] = kc(d, 9, 1.5F);
        x->touch_floor = 0;
        x->ra_float[1] = kc(d, 10, 28.0F) * (a->posture.facing < 0 ? -1.0F : 1.0F);
        break;
    default:
        x->speed[0] = x->speed[1] = 0.0F;
        x->accel[0] = x->accel[1] = 0.0F;
        x->ra_float[1] = 0.0F;
        break;
    }
}

// ref: wnSonicGimmickJump's status change (m123:135d0): the falling (1) and hopping (3) spring gets a rotation energy of (0, 0, turn) in its kinetic module, so its
// posture turns about z; its node update (m123:13a38) puts the posture's turn on node 4 (RotN), not on the whole model (claim brawl.sonic.spring-tumble). The turn
// stays where it ended when the spring lands and goes. RA-Float 0 the turn (degrees), 1 the turn a frame; drawn only
f32 brawl_sonic_spring_turn(const Entity *a)
{
    const BrawlArtExt *x = brawl_cart(a);
    return x->code == BRAWL_ARTC_SPRING ? x->ra_float[0] : 0.0F;
}

bool brawl_sonic_move(World *w, Entity *a)
{
    (void)w;
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_SPRING) return false;
    if (x->status == 1 || x->status == 3) {
        x->speed[1] += x->accel[1];
        a->posture.pos.y += x->speed[1];
        x->ra_float[0] += x->ra_float[1];
        if (x->ra_float[0] >= 360.0F) x->ra_float[0] -= 360.0F;
        else if (x->ra_float[0] < 0.0F) x->ra_float[0] += 360.0F;
    }
    a->kin.ch[0] = v3(0.0F, x->status == 1 || x->status == 3 ? x->speed[1] : 0.0F, 0.0F);
    return true;
}

// the floor under the falling spring (the sweep of its move): it lands on it
void brawl_sonic_stage(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_SPRING) return;
    x->stage = 0;
    if (x->status != 1 && x->status != 3) return;
    Vec2 from = { a->posture.pos_prev.x, a->posture.pos_prev.y }, at;
    s32 line;
    if (env_line_sweep(w, SM_LINE_FLOOR, from, (Vec2){ a->posture.pos.x, a->posture.pos.y }, &at, &line)) {
        a->posture.pos.y = at.y + 0.01F;   // (the map correction's skin: fighters stand 0.01 over the line too)
        x->stage = x->touch_floor = 1;
    }
}

// requirements 3 / 4 for the spring are its own floor test (the probe's "ground" stays false for it)
bool brawl_sonic_requirement(World *w, Entity *a, u32 req, bool *v)
{
    (void)w;
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_SPRING) return false;
    bool on = x->status == 0 ? x->ground != 0 : x->touch_floor != 0;
    if ((req & 0xFFFF) == 0x03) *v = on;
    else if ((req & 0xFFFF) == 0x04) *v = !on;
    else return false;
    return true;
}

// ref: ftAreaGimmickTermSpring::isTerm / term (0x80860654 / 0x80860594) and ftStatusUniqProcessGimmickSpring::notifyEvent (0x80882B60): a fighter falling into the
// grounded spring's area is put on its top node and takes Gimmick_Spring_Jump with the launch (RA-Float 4 speed, 5 angle, RA-Bit 12)
void brawl_sonic_spring_step(World *w, Entity *a)
{
    BrawlArtExt *x = brawl_art(a);
    if (x->code != BRAWL_ARTC_SPRING || x->status != 0 || !(x->ra_bit & 1u) || x->fresh) return;
    const BrawlArticleDef *d = brawl_art_def(w, a);
    f32 top = a->posture.pos.y + kc(d, 2, 10.5F), nodex = a->posture.pos.x + kc(d, 1, 0.0F);
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *f = &w->entities[i];
        if (f->kind != SM_KIND_FIGHTER || f->game != SM_GAME_BRAWL || f->situation != SM_AIR) continue;
        BrawlExt *fx = brawl_ext(f);
        if (fx->status == 0xC3 || fx->status == GIMMICK_SPRING_JUMP || fx->la_int[18] > 0) continue;
        if (sm_absf(f->posture.pos.x - a->posture.pos.x) > SPRING_HALF_WIDTH) continue;
        f32 vy = 0.0F;
        for (int k = BRAWL_KE_MOTION; k <= BRAWL_KE_STOP; k++)
            if ((fx->en_on >> k) & 1) vy += fx->en[k].speed[1];
        if (!(vy < 0.0F)) continue;
        if (!(f->posture.pos.y <= top + 2.0F && f->posture.pos_prev.y > top + 2.0F)) continue;
        fx->ra_float[4] = kc(d, 0, 3.8F);
        fx->ra_float[5] = 0.0F;
        fx->ra_bit[0] |= 1u << 12;
        f->posture.pos.x = nodex;
        f->posture.pos.y = top;
        brawl_change_status(w, f, GIMMICK_SPRING_JUMP);
    }
}
