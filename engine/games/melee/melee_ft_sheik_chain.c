// melee_ft_sheik_chain.c — Sheik's Chain (side B): the fighter's states and the chain article (twenty links the tip pulls out
// of her hand, a whip the stick drives, and four of the fighter's hitboxes riding four of the links).
//
// ref: melee src/melee/ft/kinds/ftSeak/ftseakspecials.c (the states, the hit windows, the stick), src/melee/it/kinds/itseakchain.c
// (the article: itSeakChain_Spawn, the five states' accessory procs fn_802BB44C / BB574 / BB694 / BB784, the link physics
// it_802BBD64 / BBED0 / BBB0C / BBC38 / BC080 / BC94C and the hitbox riders it_802BCB88), itlinkhookshot.c (the link helpers
// it_802A3C98 .. it_802A4420, shared with CLink's hookshot), mpcoll.c:mpColl_80048844 (the links' point collision).
//
// Layout: the chain article keeps its links in MeleeItem.vars_ext (ChainV); link 0 is the root at her hand, link n-1 the tip
// (the game's `next` points to the root and `prev` to the tip: ItemLink.next / .prev). The fighter keeps the chain's handle in
// sm.inst (Fighter.u.sk.x8), the stick's change since last frame (u.sk.lstick_delta), and her move's counters in the motion
// vars (mv.sk.specials). The hitboxes' world centres are MeleeHit.hb_off.
//
// Not simulated: the stick-driven pose blend of the Loop state (ftSk_SpecialS_80110610: presentation only here, its smoothed
// angle and magnitude are kept), the sounds, ftNs_AttackHi4_YoyoCheckEnvColl's box (a segment stands in).
#include "melee_effect.h"
#include "melee_env.h"
#include "melee_game.h"
#include "melee_hit.h"
#include "melee_item.h"
#include "melee_math.h"
#include "melee_sound.h"
#include "melee_specials.h"

#define X(e) melee_ext(e)
#define H(e) (&melee_ext(e)->h)
#define IN(e) (&melee_ext(e)->in)
#define FACING(e) ((f32)(e)->posture.facing)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define PAD_B (1u << 9)

enum { IT_SEAK_CHAIN = 97 };   // ItemKind (it/forward.h)
enum { MS_SSTART = 349, MS_S, MS_SEND, MS_AIRSSTART, MS_AIRS, MS_AIRSEND };
enum { MOVE_SPECIALS = 19 };
enum { FTPART_L3RDNA = 26 };   // fp->parts[] index: the hand joint the chain hangs from

// --- the fighter's variables ---------------------------------------------------------------------------------------

// mv.sk.specials (ftSeak_SpecialSVars)
enum { MV_FRAME = 0x0, MV_RELEASED = 0x4, MV_SFX_A = 0x8, MV_SFX_B = 0xC, MV_MAG = 0x14, MV_ANGLE = 0x18, MV_HIT_CD = 0x1C,
       MV_HIT_OFF = 0x20 };
// Fighter.u.sk in sm.inst: the needles' count and held flag are sheik.c's (0, 4)
#define U_CHAIN(e) (*(s32 *)&(e)->sm.inst[8])   // u.sk.x8: the chain, EntityHandle + 1
#define U_DELTA(e) ((Vec3 *)&(e)->sm.inst[12])  // u.sk.lstick_delta

// ftSeakAttributes (offsets, f32; the frame counts are compared as numbers)
enum { SA_LOOP_MIN = 0x14, SA_HIT_FRAMES = 0x18, SA_SPAWN = 0x1C, SA_START_END = 0x20, SA_RETRACT = 0x24, SA_END = 0x28 };
static f32 sa(const World *w, const Entity *e, u32 off) { return be_f32(melee_special_attr(w, e) + off); }

// --- the article's variables ---------------------------------------------------------------------------------------

#define MAX_LINKS 24
typedef struct CLink {
    Vec3 pos, vel;
    Vec3 cur;                    // coll.cur_pos: where its last collision left it
    u8 active, touch, sfx, _pad; // x2C_b0 (in use), x2C_b1 (touching a surface), x2C_b2 (sound cooldown)
} CLink;
typedef struct ChainV {
    s32 parent;                  // xDD4.parent_gobj: the fighter, EntityHandle + 1
    s32 env_prev;                // xDD4.x10: the last link's floor flags of the last whip frame
    s32 coll_arg;                // xDD4.x18: the fighter's hit countdown (mv.co.common.x1C) of the last whip frame
    s32 n;                       // it_802BAF2C: attrs x0 links
    Vec3 hist[15];               // xDD4.history: the stick's push, newest first
    Vec3 hb_pos[4], hb_prev[4];  // Fighter.u.sk.xC / x3C: the riders' positions now and a frame ago
    CLink l[MAX_LINKS];
} ChainV;
_Static_assert(sizeof(ChainV) <= sizeof(((MeleeItem *)0)->vars_ext), "ChainV too big for MeleeItem.vars_ext");
#define CV(it) ((ChainV *)melee_item(it)->vars_ext)

// itSeakChain_Attrs (offsets)
enum {
    CA_N = 0x0, CA_LEN = 0x4, CA_STICK_X_FRICTION = 0x10, CA_FRICTION_FLOOR = 0x14, CA_GRAV = 0x18, CA_X_GAIN = 0x1C,
    CA_Y_GAIN = 0x20, CA_X_MAX = 0x24, CA_Y_BAL = 0x28, CA_Y_MAX = 0x2C, CA_X_SCALE_HIT = 0x30, CA_DECAY = 0x34,
    CA_FWD_X = 0x38, CA_BACK_X = 0x3C, CA_UP_Y = 0x40, CA_DOWN_Y = 0x44, CA_DEAD = 0x48, CA_HIT_SPEED = 0x4C,
    CA_VEL_X = 0x50, CA_RETRACT_DIST = 0x54, CA_BOUNCE_X = 0x58, CA_BOUNCE_Y = 0x5C, CA_BOUNCE_MIN = 0x60,
};
static f32 ca(const World *w, const Entity *it, u32 off) { return be_f32(melee_item_special(w, it) + off); }

static Entity *chain_of(World *w, const Entity *e) { return U_CHAIN(e) ? world_entity(w, U_CHAIN(e) - 1) : NULL; }
static Entity *parent_of(World *w, Entity *it)
{
    ChainV *c = CV(it);
    return c->parent ? world_entity(w, c->parent - 1) : NULL;
}

// --- the link helpers (ref: itlinkhookshot.c) --------------------------------------------------------------------

// it_802A3C98(a, b, out): out = unit (a - b), the distance returned (zero: out is zero)
static f32 dir_len(Vec3 a, Vec3 b, Vec3 *out)
{
    Vec3 d = v3(a.x - b.x, a.y - b.y, a.z - b.z);
    f32 len = sm_sqrtf(d.x * d.x + d.y * d.y + d.z * d.z);
    f32 inv = len == 0.0F ? 0.0F : 1.0F / len;
    *out = v3(d.x * inv, d.y * inv, d.z * inv);
    return len;
}
static void link_move(CLink *l) { l->pos = v3(l->pos.x + l->vel.x, l->pos.y + l->vel.y, l->pos.z + l->vel.z); }   // it_802A4420
static void link_sync(CLink *l) { l->cur = l->pos; }   // it_802A43EC / it_802A43B8 (the sweep's start is set again by the collision)

// ref: mpcoll.c:mpColl_80048844 (via it_802BB938): the link is swept from its root-side neighbour (or from where its last
// collision left it) to its position; a stage line in the way stops it at the crossing (a point, no ECB: mpColl_80046F78).
// Returns the Collide_* flags & 0x18FFF.
enum { CF_LWALL = 0x1, CF_RWALL = 0x40, CF_CEIL = 0x2000, CF_FLOOR = 0x8000 };
static s32 link_collide(World *w, ChainV *c, s32 i, bool sound, f32 bump)
{
    CLink *l = &c->l[i];
    CLink *next = i > 0 ? &c->l[i - 1] : NULL, *prev = i + 1 < c->n ? &c->l[i + 1] : NULL;
    Vec3 last = next && next->active ? next->pos : l->cur;
    Vec3 cur = l->pos;
    s32 env = 0;
    // mpColl_80043754 steps a move over 6 units; the stage here has one segment per line, and a hit ends the sweep
    Vec2 q;
    s32 line = -1;
    if (melee_item_map_segment(w, (Vec2){ last.x, last.y }, (Vec2){ cur.x, cur.y }, &q, &line)) {
        const Stage *st = world_stage(w);
        u8 kind = st->lines[line].kind;
        env = kind == SM_LINE_FLOOR ? CF_FLOOR : kind == SM_LINE_CEIL ? CF_CEIL : kind == SM_LINE_LWALL ? CF_LWALL : CF_RWALL;
        // mpLib_8004DD90_Floor / 8004E090_Ceiling: 0.0001 off the line; the walls' x is the line's; the contact has no z
        cur.x = q.x;
        cur.y = kind == SM_LINE_FLOOR ? q.y + 0.0001F : kind == SM_LINE_CEIL ? q.y - 0.0001F : q.y;
        cur.z = 0.0F;
    }
    if (env) {
        if (!l->touch && sound && !l->sfx) l->sfx = 1;   // lbAudioAx_800237A8(0x41F45): the sound (presentation)
        l->touch = 1;
    } else {
        l->touch = 0;
        if (l->sfx) l->sfx--;
    }
    if (env & 0x18000) {
        cur.x = l->pos.x;
    } else if (env & 0xFFF) {
        if (next && next->active && prev) cur.y += bump;
    }
    l->pos = cur;
    l->cur = cur;
    return env & 0x18FFF;
}

// it_802BBB0C / it_802BBC38: the root link is put `scale` from the anchor along its line, then each link toward the tip falls
// by gravity, moves, collides and is held within one link's length of the one before it
static void pull_chain(World *w, ChainV *c, s32 root, Vec3 anchor, f32 len, f32 grav, f32 scale)
{
    Vec3 d;
    CLink *l = &c->l[root];
    dir_len(l->pos, anchor, &d);
    l->pos = v3(d.x * scale + anchor.x, d.y * scale + anchor.y, d.z * scale + anchor.z);
    for (s32 i = root + 1; i < c->n; i++) {
        CLink *p = &c->l[i], *q = &c->l[i - 1];
        p->vel.y -= grav;
        link_move(p);
        link_sync(p);
        link_collide(w, c, i, false, len);
        if (dir_len(p->pos, q->pos, &d) > len) p->pos = v3(d.x * len + q->pos.x, d.y * len + q->pos.y, d.z * len + q->pos.z);
    }
}

// --- the hitbox riders (ref: ftSk_SpecialS_UpdateHitboxes, it_802BCB88) ------------------------------------------

static void update_hitbox(World *w, Entity *f, ChainV *c, Vec3 pos, s32 id)
{
    (void)w;
    if (!CMD_VAR(f, 0)) return;
    c->hb_pos[id] = pos;
    if (pos.x != 0.0F || pos.y != 0.0F) {
        Hitbox *hb = &f->hit.hb[id];
        MeleeHit *h = H(f);
        h->hb_world |= (u8)(1u << id);   // ftColl_8007B8A8: the capsule's jobj is cleared, its offset the world centre
        h->hb_off[id] = pos;
        hb->pos = pos;                   // x4C
        if (hb->pos_prev.x == 0.0F && hb->pos_prev.y == 0.0F && hb->pos_prev.z == 0.0F) hb->pos_prev = pos;   // x58
    }
}

// it_802BCB88: from the first link in use toward the tip, riders 0..2 sit on links 0, stride and 2*stride and rider 3 on the tip
static void update_riders(World *w, Entity *it)
{
    ChainV *c = CV(it);
    Entity *f = parent_of(w, it);
    s32 stride = c->n / 3;
    s32 root = 0;
    while (root < c->n && !c->l[root].active) root++;
    s32 count = 0;
    for (s32 i = root; i < c->n; i++) {
        Vec3 t = c->l[i].pos;
        if (f) {
            if (stride && count % stride == 0)
                for (s32 k = 3; k > count / stride; k--) update_hitbox(w, f, c, t, k - 1);
            if (i == c->n - 1) update_hitbox(w, f, c, t, 3);
        }
        count++;
    }
}

// --- the article's states (accessory procs) ----------------------------------------------------------------------

// the hand the chain hangs from: L3rdNa's origin pushed 0.1 along its z (Item_InitLinkMtx)
static Vec3 hand_pos(World *w, Entity *f) { return melee_joint_point(w, f, FTPART_L3RDNA, v3(0.0F, 0.0F, 0.1F)); }

static void to_state(World *w, Entity *it, s32 st) { melee_item_set_state(w, it, st); }   // Item_80268E5C(gobj, st, ITEM_ANIM_UPDATE)

// it_802BCED4 / it_802BCF2C: the chain is out (3) or bounced (2); the fighter's hitboxes are all off (ftColl_8007AFF8)
static void chain_out(World *w, Entity *it, s32 st)
{
    Entity *f = parent_of(w, it);
    if (f) melee_hitbox_clear_all(f);
    to_state(w, it, st);
}

// it_802BBD64: the tip flies and the links behind it unroll one by one; 0 nothing, 1 the tip hit something, 2 all are out
static s32 unroll(World *w, Entity *it, Vec3 hand)
{
    ChainV *c = CV(it);
    f32 len = ca(w, it, CA_LEN);
    s32 i = c->n - 1;
    CLink *cur = &c->l[i];
    link_move(cur);
    s32 hit = link_collide(w, c, i, true, len) & 0xFFF;
    for (i = c->n - 2; i >= 0; i--) {
        CLink *p = &c->l[i];
        Vec3 d;
        if (p->active) {
            if (dir_len(p->pos, cur->pos, &d) > len) p->pos = v3(d.x * len + cur->pos.x, d.y * len + cur->pos.y, d.z * len + cur->pos.z);
            link_sync(p);
        } else if (dir_len(hand, cur->pos, &d) > len) {
            p->pos = v3(d.x * len + cur->pos.x, d.y * len + cur->pos.y, d.z * len + cur->pos.z);
            p->active = 1;
            link_sync(p);
        } else {
            return hit ? 1 : 0;
        }
        cur = p;
    }
    pull_chain(w, c, 0, hand, len, ca(w, it, CA_GRAV), len);
    return 2;
}

// it_802BBED0: the same with gravity on the links already out, each less than the one before
static s32 unroll_bounced(World *w, Entity *it, Vec3 hand)
{
    ChainV *c = CV(it);
    f32 len = ca(w, it, CA_LEN), grav = ca(w, it, CA_GRAV);
    s32 i = c->n - 1;
    CLink *cur = &c->l[i];
    cur->vel.y -= grav;
    link_move(cur);
    s32 hit = link_collide(w, c, i, true, len) & 0xFFF;
    f32 scale = 1.0F;
    for (i = c->n - 2; i >= 0; i--) {
        CLink *p = &c->l[i];
        Vec3 d;
        if (p->active) {
            p->vel.y = -((grav * scale) - p->vel.y);
            scale *= ca(w, it, CA_DECAY);
            link_move(p);
            if (dir_len(p->pos, cur->pos, &d) > len) p->pos = v3(d.x * len + cur->pos.x, d.y * len + cur->pos.y, d.z * len + cur->pos.z);
            link_sync(p);
        } else if (dir_len(hand, cur->pos, &d) > len) {
            p->pos = v3(d.x * len + cur->pos.x, d.y * len + cur->pos.y, d.z * len + cur->pos.z);
            p->active = 1;
            link_sync(p);
        } else {
            return hit ? 1 : 0;
        }
        cur = p;
    }
    pull_chain(w, c, 0, hand, len, grav, len);
    return 2;
}

static f32 sgn_clamp(f32 v, f32 m) { return v > m ? m : v < -m ? -m : v; }

// it_802BC080: the whip. The stick's change since last frame pushes the first link in use (and, a frame or two later and
// weaker, each one toward the tip); gravity and friction work on all; the links hold within one length of their neighbours
static void whip(World *w, Entity *it, Entity *f, Vec3 hand)
{
    ChainV *c = CV(it);
    f32 len = ca(w, it, CA_LEN), grav = ca(w, it, CA_GRAV), dead = ca(w, it, CA_DEAD);
    s32 last_idx = (s32)(0.5F * (f32)c->n - 1.0F);
    s32 root = 0;
    while (root + 1 < c->n && !c->l[root].active) root++;
    s32 coll_arg = c->coll_arg != 0;
    for (s32 i = 0; last_idx > i; i++) {
        c->hist[last_idx - i].x = c->hist[last_idx - 1 - i].x;
        c->hist[last_idx - i].y = c->hist[last_idx - 1 - i].y;
    }
    Vec3 d = *U_DELTA(f);
    if (sm_absf(d.x) > dead) {
        s32 sign = d.x < 0.0F ? -1 : 1;
        c->hist[0].x = (f32)sign == melee_item(it)->facing ? d.x * ca(w, it, CA_FWD_X) : d.x * ca(w, it, CA_BACK_X);
    } else {
        c->hist[0].x = 0.0F;
    }
    if (sm_absf(d.y) > dead) {
        s32 sign = d.y < 0.0F ? -1 : 1;
        c->hist[0].y = sign > 0 ? d.y * ca(w, it, CA_UP_Y) : d.y * ca(w, it, CA_DOWN_Y);
    } else {
        c->hist[0].y = 0.0F;
    }
    c->coll_arg = MV_I(f, MV_HIT_CD);   // mv.co.common.x1C: the fighter's hit countdown
    CLink *cur = &c->l[root];
    cur->vel.x += c->hist[0].x * ca(w, it, CA_X_GAIN);
    cur->vel.y += c->hist[0].y * ca(w, it, CA_Y_GAIN);
    {   // itSeakChain_clamp_x10
        f32 lim = ca(w, it, CA_STICK_X_FRICTION);
        cur->vel.x = cur->vel.x > lim ? cur->vel.x - lim : cur->vel.x < -lim ? cur->vel.x + lim : 0.0F;
    }
    if (sm_absf(cur->vel.x) > ca(w, it, CA_X_MAX)) cur->vel.x = cur->vel.x > 0.0F ? ca(w, it, CA_X_MAX) : -ca(w, it, CA_X_MAX);
    if (cur->vel.y > grav - ca(w, it, CA_Y_BAL)) cur->vel.y -= grav;
    else if (cur->vel.y < -grav - ca(w, it, CA_Y_BAL)) cur->vel.y += grav;
    if (sm_absf(cur->vel.y) > ca(w, it, CA_Y_MAX)) cur->vel.y = cur->vel.y > 0.0F ? ca(w, it, CA_Y_MAX) : -ca(w, it, CA_Y_MAX);
    link_move(cur);
    f32 scale = 1.0F * ca(w, it, CA_DECAY);
    Vec3 dir;
    if (dir_len(cur->pos, hand, &dir) > len) cur->pos = v3(dir.x * len + hand.x, dir.y * len + hand.y, dir.z * len + hand.z);

    s32 use_arg = c->env_prev;
    f32 lx = IN(f)->lstick[0][0], ly = IN(f)->lstick[0][1];
    s32 mode;
    if (sm_absf(lx) < dead && sm_absf(ly) < dead) mode = 3;
    else if (ly < -0.5F) mode = 1;
    else mode = 2;
    s32 counter = 0, env = 0;
    for (s32 i = root + 1; i < c->n; i++) {
        CLink *p = &c->l[i];
        s32 idx = (s32)(0.5F * (f32)(counter + 1));
        f32 dx = scale * (c->hist[idx].x * ca(w, it, CA_X_GAIN));
        f32 dy = scale * (c->hist[idx].y * ca(w, it, CA_Y_GAIN));
        if (use_arg) dx *= ca(w, it, CA_X_SCALE_HIT);
        p->vel.x += dx;
        p->vel.y += dy;
        {
            f32 lim = ca(w, it, CA_STICK_X_FRICTION) * scale;
            if (p->vel.x > lim) p->vel.x -= lim;
            else if (p->vel.x < -ca(w, it, CA_STICK_X_FRICTION) * scale) p->vel.x += lim;
            else p->vel.x = 0.0F;
        }
        if (sm_absf(p->vel.x) > ca(w, it, CA_X_MAX) * scale) p->vel.x = sgn_clamp(p->vel.x, ca(w, it, CA_X_MAX) * scale);
        {
            f32 vy_lim = grav * scale;
            if (p->vel.y > vy_lim - ca(w, it, CA_Y_BAL)) p->vel.y -= vy_lim;
            else if (p->vel.y < -grav * scale - ca(w, it, CA_Y_BAL)) p->vel.y += vy_lim;
        }
        if (sm_absf(p->vel.y) > ca(w, it, CA_Y_MAX) * scale) p->vel.y = sgn_clamp(p->vel.y, ca(w, it, CA_Y_MAX) * scale);
        counter++;
        scale *= ca(w, it, CA_DECAY);
        link_move(p);
        if (counter > mode) env = link_collide(w, c, i, counter % 5 == 0 ? coll_arg : 0, len);
        else env = 0;
        env &= 0x18000;
        if (env) {
            if (sm_absf(p->vel.y) > ca(w, it, CA_BOUNCE_MIN)) {
                p->vel.y *= -ca(w, it, CA_BOUNCE_Y);
            } else {   // itSeakChain_clamp_x14
                f32 l2 = ca(w, it, CA_FRICTION_FLOOR);
                p->vel.x = p->vel.x > l2 ? p->vel.x - l2 : p->vel.x < -l2 ? p->vel.x + l2 : 0.0F;
                p->vel.y = 0.0F;
            }
        }
        CLink *q = &c->l[i - 1];
        if (dir_len(p->pos, q->pos, &dir) > len) p->pos = v3(dir.x * len + q->pos.x, dir.y * len + q->pos.y, dir.z * len + q->pos.z);
    }
    c->env_prev = env;
}

// it_802BC94C + Item_RetractChain: the root-side links are taken back in (turned inactive) while the first one still in use is
// nearer the hand than attrs x54; the rest follows. True when every link is in
static bool retract(World *w, Entity *it, Vec3 hand)
{
    ChainV *c = CV(it);
    f32 len = ca(w, it, CA_LEN), target = ca(w, it, CA_RETRACT_DIST);
    s32 cur = 0;
    while (cur + 1 < c->n && !c->l[cur].active) cur++;
    Vec3 dir;
    f32 dist = dir_len(c->l[cur].pos, hand, &dir);
    while (cur + 1 < c->n && target > dist) {
        c->l[cur].active = 0;
        dist = dir_len(c->l[cur + 1].pos, hand, &dir);
        cur++;
    }
    f32 rem = dist - target;
    if (rem > len) rem = len;
    bool done = cur + 1 >= c->n;
    pull_chain(w, c, cur, hand, len, ca(w, it, CA_GRAV), rem);
    return done;
}

// the article's accessory (Item.on_accessory, proc 9): one proc per state
static void chain_accessory(World *w, Entity *it)
{
    MeleeItem *m = melee_item(it);
    Entity *f = parent_of(w, it);
    ChainV *c = CV(it);
    if (m->msid == 0 || m->msid > 4 || !f) return;   // fn_802BB428 only moves the model
    Vec3 hand = hand_pos(w, f);
    switch (m->msid) {
    case 1: {   // fn_802BB44C
        s32 r = unroll(w, it, hand);
        if (r == 1) {
            c->l[c->n - 1].vel.x *= -ca(w, it, CA_BOUNCE_X);
            chain_out(w, it, 2);
        } else if (r == 2) {
            chain_out(w, it, 3);
        }
        break;
    }
    case 2: {   // fn_802BB574
        s32 r = unroll_bounced(w, it, hand);
        if (r == 1) c->l[c->n - 1].vel.x *= -ca(w, it, CA_BOUNCE_X);
        else if (r == 2) chain_out(w, it, 3);
        break;
    }
    case 3:     // fn_802BB694
        whip(w, it, f, hand);
        break;
    case 4:     // fn_802BB784
        if (retract(w, it, hand)) {
            to_state(w, it, 0);   // it_2725_Logic54_PickedUp
        }
        break;
    }
    update_riders(w, it);
}

// it_2725_Logic54_PickedUp (Item_8026AB54's logic): the chain waits at her hand
static void chain_picked_up(World *w, Entity *it) { to_state(w, it, 0); }

// itSeakchain_UnkMotion4_Anim: the chain only lives while its fighter is in a side special's states
static void chain_detach(World *w, Entity *it);
static bool chain_anim(World *w, Entity *it)
{
    Entity *f = parent_of(w, it);
    if (f && f->sm.id >= MS_SSTART && f->sm.id <= MS_AIRSEND) return false;
    chain_detach(w, it);
    return true;
}

// inlineA0 (it_802BB20C's first half): the fighter forgets it (ftSk_SpecialS_80110E4C), its links go
static void chain_detach(World *w, Entity *it)
{
    ChainV *c = CV(it);
    Entity *f = parent_of(w, it);
    if (!c->parent) return;
    c->parent = 0;
    if (f && chain_of(w, f) == it) {
        // ftSk_SpecialS_ChainSomething: x7 -> x5, x3 off (the hitlag link: nothing to do), then the fighter's slots
        U_CHAIN(f) = 0;
        H(f)->cb_take_dmg = MCB_NONE;
        MV_I(f, MV_HIT_OFF) = 2;
    }
}

static const MeleeItemState kChainStates[] = {
    { chain_anim, NULL, NULL }, { chain_anim, NULL, NULL }, { chain_anim, NULL, NULL }, { chain_anim, NULL, NULL },
    { chain_anim, NULL, NULL },
};
static void chain_destroyed(World *w, Entity *it) { chain_detach(w, it); }
const MeleeItemDef kMeleeSeakChainItem = {
    .kind = IT_SEAK_CHAIN, .name = "seak_chain", .states = kChainStates, .nstates = 5, .picked_up = chain_picked_up,
    .accessory = chain_accessory, .destroyed = chain_destroyed, .art_flags = 0,
};

// it_802BCFC4: the tip leaves her hand with the throw's speed
static void chain_launch(World *w, Entity *it, Entity *f, Vec3 vel)
{
    ChainV *c = CV(it);
    CLink *l = &c->l[c->n - 1];
    l->pos = hand_pos(w, f);
    // coll.cur_pos = the fighter's ECB centre (it_8026BB68)
    const Diamond *d = &f->coll.diamond;
    l->cur = v3(f->posture.pos.x, f->posture.pos.y + 0.5F * (d->top + d->bottom), f->posture.pos.z);
    l->active = 1;
    l->vel = vel;
    to_state(w, it, 1);
}

// it_802BAF2C + itSeakChain_Spawn
static Entity *chain_spawn(World *w, Entity *f)
{
    Vec3 pos = melee_joint_point(w, f, FTPART_L3RDNA, v3(0.0F, 0.0F, 0.0F));
    MeleeItemSpawn s = { IT_SEAK_CHAIN, f, pos, FACING(f), -1, false };
    Entity *it = melee_item_spawn(w, &s);
    if (!it) return NULL;
    ChainV *c = CV(it);
    c->parent = entity_handle(w, f) + 1;
    c->n = (s32)ca(w, it, CA_N) > MAX_LINKS ? MAX_LINKS : (s32)be_s32(melee_item_special(w, it) + CA_N);
    melee_item_set_lifetime(w, it, 1400.0F);   // the article's own default (Item_8026862C)
    melee_item_attach(w, it, f, FTPART_L3RDNA);   // Item_8026AB54 -> picked_up: state 0
    return it;
}

// --- the fighter's states ---------------------------------------------------------------------------------------

static void change(World *w, Entity *e, s32 msid, u32 flags)
{
    melee_change_motion(w, e, msid, flags, 0.0F, 1.0F, 0.0F);
}

// the cbs every state of the move sets (take_dmg_cb / death2_cb while the chain exists, the hitlag links)
static void set_cbs(World *w, Entity *e)
{
    if (chain_of(w, e)) H(e)->cb_take_dmg = MELEE_SK_CB_DAMAGED;
    H(e)->cb_accessory4 = MCB_NONE;
    H(e)->cb_pre_hitlag = MELEE_SK_CB_CHAIN_PRE;
    H(e)->cb_post_hitlag = MELEE_SK_CB_CHAIN_POST;
}

// ref: ftSk_SpecialS_80110F70
static void enter_vars(World *w, Entity *e)
{
    CMD_VAR(e, 0) = 0;
    MV_I(e, MV_FRAME) = 0;
    MV_I(e, MV_RELEASED) = 0;
    MV_I(e, MV_SFX_A) = 0;
    MV_I(e, MV_SFX_B) = 0;
    MV_F(e, 0x10) = 0.0F;
    MV_F(e, MV_ANGLE) = 4.0F;
    MV_F(e, MV_MAG) = 0.0F;
    MV_I(e, MV_HIT_CD) = 0;
    MV_I(e, MV_HIT_OFF) = 0;
    U_CHAIN(e) = 0;
    *U_DELTA(e) = v3(0.0F, 0.0F, 0.0F);
    H(e)->no_cape_turn = 1;   // x2222_b2
    H(e)->cb_accessory4 = MCB_NONE;
    (void)w;
}
void melee_chain_enter(World *w, Entity *e)
{
    change(w, e, MS_SSTART, MF_NONE);
    melee_anim_step(w, e);
    enter_vars(w, e);
}
void melee_chain_air_enter(World *w, Entity *e)
{
    SELF(e).y = 0.0F;
    change(w, e, MS_AIRSSTART, MF_NONE);
    melee_anim_step(w, e);
    enter_vars(w, e);
}

// --- the hit windows (ref: ftSk_SpecialS_80110AEC, 80110BCC and their inlines) -------------------------------------

static void zero_riders(Entity *f)
{
    for (int i = 0; i < 4; i++) f->hit.hb[i].pos = f->hit.hb[i].pos_prev = v3(0.0F, 0.0F, 0.0F);   // x4C, x58
}
// lbColl_80008434 on all four, then their positions zeroed: fresh capsules (state Enabled)
static void arm_hitboxes(Entity *f)
{
    for (int i = 0; i < 4; i++) f->hit.hb[i].state = SM_HB_NEW;
    zero_riders(f);
}
// lbColl_80008440 + lbColl_80008428: who they hit is forgotten and they are off
static void drop_hitboxes(Entity *f)
{
    for (int i = 0; i < 4; i++) {
        hitbox_clear_records(&f->hit.hb[i]);
        f->hit.hb[i].state = SM_HB_OFF;
    }
    zero_riders(f);
}

// ftSk_SpecialS_80110BCC: the hitboxes follow how fast the links move: faster than the chain's speed (attrs x4C) a frame arms them for
// attrs x18 frames; slower for two frames they are off
static void hit_windows(World *w, Entity *e)
{
    Entity *it = chain_of(w, e);
    if (!it) return;
    ChainV *c = CV(it);
    f32 ss[4];
    for (int i = 0; i < 4; i++) {
        f32 x = c->hb_pos[i].x - c->hb_prev[i].x, y = c->hb_pos[i].y - c->hb_prev[i].y;
        ss[i] = x * x + y * y;
        c->hb_prev[i].x = c->hb_pos[i].x;
        c->hb_prev[i].y = c->hb_pos[i].y;
    }
    if (MV_I(e, MV_HIT_CD) > 0) {
        MV_I(e, MV_HIT_CD)--;
        if (MV_I(e, MV_HIT_CD) == 0) drop_hitboxes(e);
    }
    f32 lim = ca(w, it, CA_HIT_SPEED), lim2 = lim * lim;
    if (ss[0] > lim2 || ss[1] > lim2 || ss[2] > lim2 || ss[3] > lim2) {
        if (MV_I(e, MV_HIT_CD) <= 0) {
            MV_I(e, MV_HIT_CD) = (s32)sa(w, e, SA_HIT_FRAMES);
            arm_hitboxes(e);
        }
    } else if (MV_I(e, MV_HIT_OFF) > 0) {
        MV_I(e, MV_HIT_OFF)--;
    } else {
        MV_I(e, MV_HIT_CD) = 0;
        drop_hitboxes(e);
    }
}

// --- the stick (ref: ftSk_SpecialS_80110788, 80110490) -----------------------------------------------------------

static f32 lsx(Entity *e) { return IN(e)->lstick[0][0]; }
static f32 lsy(Entity *e) { return IN(e)->lstick[0][1]; }

// ftSk_SpecialS_IASA's body: the stick's change since last frame (the whip's push), the rattle sounds, and slack halves it
static void stick_delta(World *w, Entity *e)
{
    Vec3 *d = U_DELTA(e);
    d->x = IN(e)->lstick[0][0] - IN(e)->lstick[1][0];
    d->y = IN(e)->lstick[0][1] - IN(e)->lstick[1][1];
    if (MV_I(e, MV_SFX_A) > 0) {
        MV_I(e, MV_SFX_A)--;
    } else if ((FACING(e) == 1.0F && d->x > 0.3F) || (FACING(e) == -1.0F && d->x < -0.3F)) {
        melee_sfx_play(w, e, 0x41F48, 127, 64);
        MV_I(e, MV_SFX_A) = 6;
    } else if (d->y > 0.5F) {
        melee_sfx_play(w, e, 0x41F48, 127, 64);
        MV_I(e, MV_SFX_A) = 12;
    }
    if (MV_I(e, MV_SFX_B) > 0) {
        MV_I(e, MV_SFX_B)--;
    } else if ((FACING(e) == 1.0F && d->x < -0.3F && lsx(e) < 0.0F) || (FACING(e) == -1.0F && d->x > 0.3F && lsx(e) > 0.0F)) {
        melee_sfx_play(w, e, 0x41F4B, 127, 64);
        MV_I(e, MV_SFX_B) = 6;
    }
    Entity *it = chain_of(w, e);
    if (!it) return;
    if (sm_absf(lsx(e)) < ca(w, it, CA_DEAD) && sm_absf(lsy(e)) < ca(w, it, CA_DEAD)) {
        d->x *= 0.5F;
        d->y *= 0.5F;
    }
}

// ftSk_SpecialS_80110490: the smoothed aim (degrees) and magnitude of the stick that pose the whip (presentation)
static void aim_smooth(World *w, Entity *e)
{
    f32 k = be_f32(melee_common(w) + 0x44C);
    f32 v2 = melee_atan2f(lsy(e), lsx(e) * FACING(e));
    if (v2 < 0.0F) v2 += 6.2831855F;
    f32 v3d = v2 * (180.0F / (f32)MELEE_PI);
    if (v3d < 0.0F) v3d = 0.0F;
    if (v3d > 359.0F) v3d = 359.0F;
    f32 v5 = v3d - MV_F(e, MV_ANGLE);
    if (v5 > 180.0F) v5 -= 360.0F;
    else if (v5 < -180.0F) v5 += 360.0F;
    f32 v6 = v5 * k + MV_F(e, MV_ANGLE);
    if (v6 > 360.0F) v6 -= 360.0F;
    else if (v6 < 0.0F) v6 += 360.0F;
    MV_F(e, MV_ANGLE) = v6;
    f32 v8 = sm_sqrtf(lsx(e) * lsx(e) + lsy(e) * lsy(e));
    if (v8 > 1.0F) v8 = 1.0F;
    MV_F(e, MV_MAG) += k * (v8 - MV_F(e, MV_MAG));
}

// ftSk_SpecialS_80110610: the Loop state's pose. The SpecialS animation (action 305, the air one's 308) at the frame of the stick's
// smoothed angle (0.0556 * degrees + 4) on the animation skeleton, eased toward the neutral whip pose (ftData.x48_items[4/5][2]) by
// how far the stick is pushed, then laid over the displayed skeleton `wt` of the way in (0 at the state's start: it keeps the pose
// it has). As the shield's (melee_guard.c guard_pose).
static void whip_pose(World *w, Entity *e, bool air, f32 wt)
{
    aim_smooth(w, e);
    const MeleeChar *c = melee_char(w, e);
    s32 anim = air ? 308 : 305;
    u16 first = c->aux_pose[air].first, n = c->aux_pose[air].n;
    f32 mag = MV_F(e, MV_MAG);
    if (mag != 0.0F) {
        melee_anim_target(w, e, anim, 0.0556F * MV_F(e, MV_ANGLE) + 4.0F, 0.0F);
        melee_target_apply(w, e);
        if (mag < 1.0F && n)
            mskel_blend_pose(&c->si, e->pose.target, first, n, c->aux_pose[air].t, c->aux_pose[air].r, c->aux_pose[air].s,
                             1.0F - mag, mag);
        melee_blend_target(w, e, wt, false);
    } else if (n) {
        if (wt < 1.0F)
            mskel_blend_pose(&c->si, e->pose.bone, first, n, c->aux_pose[air].t, c->aux_pose[air].r, c->aux_pose[air].s, wt,
                             1.0F - wt);
        else
            mskel_set_pose(&c->si, e->pose.bone, first, n, c->aux_pose[air].t, c->aux_pose[air].r, c->aux_pose[air].s);
    }
}

// --- the move's states --------------------------------------------------------------------------------------------

#define MF_TRANSITION MF_GROUND_AIR_COLL | MF_SKIP_HIT   // the states' transition_flags (SkipHit, SkipMatAnim, SkipColAnim, UpdateCmd, ...)

static bool ground_stop(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_STOP, 5); }       // ft_800827A0
static bool air_landed(World *w, Entity *e) { return melee_env_air(w, e, 0, true); }                          // ft_80081D0C

// ftSk_SpecialS_80111DF8 / 80111EB4: the end, on the ground or in the air
static void end_state(World *w, Entity *e, s32 msid)
{
    change(w, e, msid, MF_SKIP_HIT);
    MV_I(e, MV_FRAME) = 0;
    if (MV_I(e, MV_HIT_CD) != 0) arm_hitboxes(e);
    set_cbs(w, e);
    H(e)->no_cape_turn = 1;
}

// ftSk_SpecialS_CheckInitChain
static bool check_init_chain(World *w, Entity *e)
{
    MV_I(e, MV_FRAME)++;
    f32 frame = (f32)MV_I(e, MV_FRAME);
    if (frame == sa(w, e, SA_SPAWN)) {
        Entity *it = chain_spawn(w, e);
        U_CHAIN(e) = it ? entity_handle(w, it) + 1 : 0;
        set_cbs(w, e);
        MV_I(e, MV_HIT_CD) = (s32)sa(w, e, SA_HIT_FRAMES);
        if (!it) {
            if (e->situation == SM_AIR) melee_fall_enter(w, e);
            else melee_wait_enter(w, e, 0.0F);
        }
    }
    if (frame == sa(w, e, SA_SPAWN) + 1.0F) {
        Entity *it = chain_of(w, e);
        if (it) chain_launch(w, it, e, v3(ca(w, it, CA_VEL_X) * melee_item(it)->facing, 0.0F, 0.0F));   // it_802BCFC4
    }
    return frame > sa(w, e, SA_START_END);
}

// The Loop states' entry: the hitboxes fresh, the move's counter restarted
static void loop_enter(World *w, Entity *e, s32 msid)
{
    change(w, e, msid, MF_SKIP_HIT);
    whip_pose(w, e, msid == MS_AIRS, 0.0F);   // ftSk_SpecialS_80110610(gobj, 305 / 308, 0)
    MV_I(e, MV_FRAME) = 0;
    arm_hitboxes(e);
    set_cbs(w, e);
    H(e)->no_cape_turn = 1;
}

void melee_chain_start_anim(World *w, Entity *e)
{
    if (!check_init_chain(w, e)) return;
    loop_enter(w, e, MS_S);
    // ftNs_AttackHi4_YoyoCheckEnvColl: a wall or floor between her and her hand ends it at once (a segment for the box)
    Vec3 hand = melee_joint_point(w, e, FTPART_L3RDNA, v3(0, 0, 0));
    const Diamond *d = &e->coll.diamond;
    Vec2 a = { e->posture.pos.x, e->posture.pos.y + 0.5F * (d->top + d->bottom) }, q;
    s32 line;
    if (melee_item_map_segment(w, a, (Vec2){ hand.x, hand.y }, &q, &line)) end_state(w, e, MS_SEND);
}
void melee_chain_air_start_anim(World *w, Entity *e)
{
    if (!check_init_chain(w, e)) return;
    loop_enter(w, e, MS_AIRS);
}

static void loop_anim_at(World *w, Entity *e, s32 end)
{
    bool air = end == MS_AIRSEND;
    hit_windows(w, e);
    MV_I(e, MV_FRAME)++;
    if ((f32)MV_I(e, MV_FRAME) > sa(w, e, SA_LOOP_MIN) && MV_I(e, MV_RELEASED)) {
        MV_I(e, MV_RELEASED) = 0;
        end_state(w, e, end);
        return;
    }
    whip_pose(w, e, air, 1.0F);   // ftSk_SpecialS_80110610(gobj, 305 / 308, 1)
}
void melee_chain_loop_anim(World *w, Entity *e) { loop_anim_at(w, e, MS_SEND); }
void melee_chain_air_loop_anim(World *w, Entity *e) { loop_anim_at(w, e, MS_AIRSEND); }

void melee_chain_loop_iasa(World *w, Entity *e)
{
    if (!(IN(e)->held[0] & PAD_B)) MV_I(e, MV_RELEASED) = 1;
    stick_delta(w, e);
}

static void end_anim_at(World *w, Entity *e, bool air)
{
    MV_I(e, MV_FRAME)++;
    f32 n = (f32)MV_I(e, MV_FRAME);
    Entity *it = chain_of(w, e);
    if (n < sa(w, e, SA_END)) {
        if (n == sa(w, e, SA_RETRACT) && it) to_state(w, it, 4);   // it_802BCF84: the chain comes in
        hit_windows(w, e);
    } else if (n == sa(w, e, SA_END)) {
        if (it) {   // it_802BB20C: the chain is gone
            chain_detach(w, it);
            melee_item_destroy(w, it);
        }
    } else {
        hit_windows(w, e);
    }
    if (!melee_anim_remaining(e)) {
        if (air) melee_fall_enter(w, e);   // ftCo_Fall_Enter
        else melee_wait_enter(w, e, 0.0F); // ft_8008A2BC
    }
}
void melee_chain_end_anim(World *w, Entity *e) { end_anim_at(w, e, false); }
void melee_chain_air_end_anim(World *w, Entity *e) { end_anim_at(w, e, true); }

void melee_chain_air_start_phys(World *w, Entity *e)
{
    if (CMD_VAR(e, 0) != 0) melee_fall_step(e, ATTR(w, e, gravity), ATTR(w, e, terminal_velocity));
    melee_self_deaccel(e, ATTR(w, e, aerial_friction));
}

// ground states: the edge stops her; leaving the floor anyway is the same state in the air (80111440) and the reverse (801114E4)
void melee_chain_start_coll(World *w, Entity *e)
{
    if (ground_stop(w, e)) return;
    melee_to_air(e);   // ftCommon_8007D5D4
    change(w, e, MS_AIRSSTART, MF_TRANSITION);
    set_cbs(w, e);
}
void melee_chain_air_start_coll(World *w, Entity *e)
{
    if (!air_landed(w, e)) return;
    melee_air_to_ground(w, e, MS_SSTART, MF_TRANSITION);
    set_cbs(w, e);
}
void melee_chain_loop_coll(World *w, Entity *e)
{
    if (!ground_stop(w, e)) end_state(w, e, MS_SEND);
}
void melee_chain_air_loop_coll(World *w, Entity *e)
{
    if (air_landed(w, e)) end_state(w, e, MS_AIRSEND);
}
void melee_chain_end_coll(World *w, Entity *e)
{
    if (ground_stop(w, e)) return;
    melee_ground_to_air(w, e, MS_AIRSEND, MF_TRANSITION);
    set_cbs(w, e);
}
void melee_chain_air_end_coll(World *w, Entity *e)
{
    if (!air_landed(w, e)) return;
    melee_air_to_ground(w, e, MS_SEND, MF_TRANSITION);
    set_cbs(w, e);
}

// --- callbacks ------------------------------------------------------------------------------------------------------

// ftSk_SpecialS_CheckAndDestroyChain (ftSk_Init_80110198's second half: the take_dmg_cb): a hit takes the chain away
void melee_chain_damaged(World *w, Entity *e)
{
    Entity *it = chain_of(w, e);
    if (!it) return;
    chain_detach(w, it);
    melee_item_destroy(w, it);
    U_CHAIN(e) = 0;
    H(e)->cb_take_dmg = MCB_NONE;
}

// pre_hitlag_cb / post_hitlag_cb: the chain stops with her in hitlag (it_8026B724 / it_8026B73C)
void melee_chain_callback(World *w, Entity *e, u32 id)
{
    Entity *it = chain_of(w, e);
    if (id == MELEE_SK_CB_CHAIN_PRE) {
        if (it) melee_item(it)->flags |= MIT_HITLAG;
    } else if (id == MELEE_SK_CB_CHAIN_POST) {
        if (it) {
            melee_item(it)->flags &= ~(u32)MIT_HITLAG;
            MV_I(e, MV_HIT_OFF) = 2;   // ftSk_SpecialS_ChainSomething
        }
    }
}

// --- the draw (presentation; ref: it_802BCB88's model pass, it_802A6DC8, it_802BCA30) ---------------------------------

// The chain's link models for display: each link in use from the root to the tip with the matrix the game gives its joint
// (z along the chain toward the tip, scaled by the link length), the tip last (its own model); idle at her hand (state 0) only the
// tip, on her hand's joint. Returns the count.
s32 melee_chain_view(const World *w, const Entity *it, MeleeMtx *out, s32 max)
{
    const MeleeItem *m = melee_citem(it);
    const ChainV *c = (const ChainV *)m->vars_ext;
    const Entity *f = c->parent ? world_entity((World *)w, c->parent - 1) : NULL;
    if (!f || c->n <= 0 || max <= 0) return 0;
    f32 len = be_f32(melee_item_special(w, it) + CA_LEN);
    Vec3 hand = melee_joint_point(w, f, FTPART_L3RDNA, v3(0.0F, 0.0F, 0.1F));
    if (m->msid == 0) {   // it_802BCA30: the tip's joint under the hand's, pushed 0.1 along its z
        MeleeMtx hm;
        melee_joint_mtx(w, f, FTPART_L3RDNA, &hm);
        hm.m[0][3] = hand.x;
        hm.m[1][3] = hand.y;
        hm.m[2][3] = hand.z;
        out[0] = hm;
        return 1;
    }
    s32 root = 0;
    while (root < c->n && !c->l[root].active) root++;
    s32 n = 0;
    for (s32 i = root; i < c->n && n < max; i++) {
        const CLink *l = &c->l[i];
        Vec3 p0 = i > 0 && c->l[i - 1].active ? c->l[i - 1].pos : hand;
        Vec3 p1 = i + 1 < c->n ? c->l[i + 1].pos : l->pos;
        Vec3 d = v3(p1.x - p0.x, p1.y - p0.y, p1.z - p0.z);
        f32 dl = sm_sqrtf(d.x * d.x + d.y * d.y + d.z * d.z);
        if (dl > 0.0F) d = v3(d.x / dl, d.y / dl, d.z / dl);
        Vec3 u = d.y > 0.9999F ? v3(-1.0F, 0.0F, 0.0F) : d.y < -0.9999F ? v3(1.0F, 0.0F, 0.0F) : v3(0.0F, 1.0F, 0.0F);
        Vec3 x = v3(u.y * d.z - u.z * d.y, u.z * d.x - u.x * d.z, u.x * d.y - u.y * d.x);   // u x d
        f32 xl = sm_sqrtf(x.x * x.x + x.y * x.y + x.z * x.z);
        if (xl > 0.0F) x = v3(x.x / xl, x.y / xl, x.z / xl);
        Vec3 y = v3(d.y * x.z - d.z * x.y, d.z * x.x - d.x * x.z, d.x * x.y - d.y * x.x);  // d x x
        f32 yl = sm_sqrtf(y.x * y.x + y.y * y.y + y.z * y.z);
        if (yl > 0.0F) y = v3(y.x / yl, y.y / yl, y.z / yl);
        MeleeMtx *o = &out[n++];
        const Vec3 cols[3] = { x, y, d };
        for (int k = 0; k < 3; k++) {
            o->m[0][k] = cols[k].x * len;
            o->m[1][k] = cols[k].y * len;
            o->m[2][k] = cols[k].z * len;
        }
        o->m[0][3] = l->pos.x;
        o->m[1][3] = l->pos.y;
        o->m[2][3] = l->pos.z;
    }
    return n;
}
