// melee_ft_samus_grapple.c — Samus's Grapple Beam: her grab (Catch, CatchDash and the pull), as the beam item
// (itsamusgrapple.c: a chain of links the tip pulls out of her hand) and the fighter's frames of it.
//
// ref: melee src/melee/it/kinds/itsamusgrapple.c (the item: its nine states' procs fn_802B7E34 .. fn_802B8D38, the chain physics
// it_802B900C .. it_802BA760), ft/kinds/ftCommon/ftCo_0D95.c (the grab's own frames: fn_800D9558 / fn_800D9930), ftCo_CatchPull.c,
// ftCo_CatchWait.c (Samus's branches), itlinkhookshot.c (the link helpers it_802A3C98 .. it_802A4454, shared with Sheik's chain,
// melee_ft_sheik_chain.c, whose layout this follows).
//
// Layout: the beam item keeps its links in MeleeItem.vars_ext (GBeam); link 0 is at her hand (the game's x4, `prev` points on to the
// tip) and link n-1 the tip (x0, the one with the hitbox: Fighter.parts[0x8B]). The fighter keeps the beam's handle in sm.inst
// (Fighter.u.ss.x223C). The item's per-frame work runs from her accessory phase (fp->accessory2_cb / accessory3_cb).
//
// Not simulated: the hidden Grapple Beam code (the D-pad sequence, x2240: the doubled beam and its Z-air hitbox), moving collision
// (it_802A4454), the links' model animations and the beam in her throws (ftSs_Init_CreateThrowGrappleBeam: presentation), the links'
// ECB boxes (a point stands in, as Sheik's chain). The air tether is in the second half (states 6 .. 8).
#include <stdio.h>
#include <string.h>
#include "melee_effect.h"
#include "melee_env.h"
#include "melee_game.h"
#include "melee_ft_samus.h"
#include "melee_hit.h"
#include "melee_item.h"
#include "melee_math.h"

#define H(e) (&melee_ext(e)->h)
#define IN(e) (&melee_ext(e)->in)
#define FACING(e) ((f32)(e)->posture.facing)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define DA(w, e, f) ftSs_DatAttrs_##f(melee_special_attr((w), (e)))
#define PAD_A (1u << 8)

enum { IT_SAMUS_GBEAM = 96 };   // ItemKind (it/forward.h It_Kind_Samus_GBeam)
enum { SS_MS_AIRCATCH = 357, SS_MS_AIRCATCHHIT = 358 };   // ftSs_MS_AirCatch, ftSs_MS_AirCatchHit (0x165, 0x166)
enum { PART_THROWN = 51, PART_TIP = 0x8B };               // fp->parts[]: the hand's joint; the tip's (it_802B7C18)

// --- the beam item's variables -------------------------------------------------------------------------------------------

#define GB_MAX 45
typedef struct GLink {
    Vec3 pos, vel;
    Vec3 cur;                    // coll.cur_pos
    f32 ldx, ldz;                // coll.cur_pos - last_pos (x and z): how far it moved at its last sync
    u8 active, touch;            // x2C_b0 (out), x2C_b1 (touching a surface)
    u8 _pad[2];
} GLink;
typedef struct GBeam {
    s32 owner;                   // xDD4.x8: the fighter, EntityHandle + 1
    s32 n;                       // links (attrs x34)
    u8 x14;                      // the pull is over
    u8 x16;                      // 0 a plain beam (the doubled one of the hidden code isn't simulated)
    u8 air;                      // spawned by the air catch (type 1)
    u8 _pad;
    s32 t0;                      // the tick the links were made (their animations start)
    f32 hang;                    // mv.ss.grapple.x4: the swing's frames left
    Vec3 jobj;                   // the tip joint's world position (parts[0x8B]): where it_802A7168 / the hand copy last put it
    // attrs x38..x58, scaled at the spawn (it_802B75FC writes them into the article's attributes)
    f32 s38, s3c, s40, s44, s48, s4c, s50, s54, s58;
    GLink l[GB_MAX];
} GBeam;
_Static_assert(sizeof(GBeam) <= sizeof(((MeleeItem *)0)->vars_ext), "GBeam too big for MeleeItem.vars_ext");
#define GB(it) ((GBeam *)melee_item(it)->vars_ext)

// itSamusGrappleAttributes (offsets)
enum { GA_BOUNCE = 0x0, GA_N = 0xC, GA_X8 = 0x8, GA_LEN = 0x10, GA_MIN = 0x14, GA_SPEED = 0x18, GA_GRAV = 0x1C, GA_X20 = 0x20,
       GA_RETRACT = 0x24, GA_X28 = 0x28, GA_PULL = 0x2C, GA_FRICTION = 0x30, GA_COEFF = 0x5C, GA_COEFF_AIR = 0x60 };
static f32 gaf(const World *w, const Entity *it, u32 off) { return be_f32(melee_item_special(w, it) + off); }
static s32 gai(const World *w, const Entity *it, u32 off) { return be_s32(melee_item_special(w, it) + off); }

static Entity *owner_of(World *w, Entity *it)
{
    GBeam *b = GB(it);
    return b->owner ? world_entity(w, b->owner - 1) : NULL;
}
static Entity *beam_of(World *w, Entity *f)
{
    s32 h = melee_ss_vars(f)->x223C;
    Entity *it = h ? world_entity(w, h - 1) : NULL;
    return it && it->kind == SM_KIND_ARTICLE && melee_citem(it)->msid >= 0 && melee_item_special(w, it) ? it : NULL;
}

// --- the link helpers (ref: itlinkhookshot.c; as melee_ft_sheik_chain.c's) ----------------------------------------------

// it_802A3C98(a, b, out): out = unit (a - b), the distance returned (zero: out is zero)
static f32 dir_len(Vec3 a, Vec3 b, Vec3 *out)
{
    Vec3 d = v3(a.x - b.x, a.y - b.y, a.z - b.z);
    f32 len = sm_sqrtf(d.x * d.x + d.y * d.y + d.z * d.z);
    f32 inv = len == 0.0F ? 0.0F : 1.0F / len;
    *out = v3(d.x * inv, d.y * inv, d.z * inv);
    return len;
}
static Vec3 along(Vec3 d, f32 s, Vec3 base) { return v3(d.x * s + base.x, d.y * s + base.y, d.z * s + base.z); }
static void link_move(GLink *l) { l->pos = v3(l->pos.x + l->vel.x, l->pos.y + l->vel.y, l->pos.z + l->vel.z); }   // it_802A4420
static void link_sync(GLink *l)   // it_802A43EC
{
    l->ldx = l->pos.x - l->cur.x;
    l->ldz = l->pos.z - l->cur.z;
    l->cur = l->pos;
}
static void link_reset(GLink *l)   // it_802A43B8
{
    l->cur = l->pos;
    l->ldx = l->ldz = 0.0F;
}

// HSD_Randf, served by call site (meleesim.c kRngSites): `pt` names the function the draws belong to
static f32 rf(World *w, Entity *it, const char *pt)
{
    return (f32)(rng_gameplay(w, entity_index(w, it), pt, 0) & 0xFFFFu) / 65536.0F;
}
// samus_grapple_calc_grav (scale 0.6) / it_802B9328_grav (scale 1): a random kick, one frame in ten
static f32 kick(World *w, Entity *it, const char *pt, f32 scale, f32 vy)
{
    if (rf(w, it, pt) > 0.9F) {
        if (vy < 0.0F) return -((scale * rf(w, it, pt)) - vy);
        return (scale * rf(w, it, pt)) + vy;
    }
    return 0.0F;
}

// ref: mpColl_800471F8 via it_802A3D90: the tip, a diamond of half-size 1.5 (mpColl_SetECBSource_Fixed on the tail), is swept from where
// its last collision left it to its position; a stage line in the way stops it where the diamond's leading vertex meets it (the four
// vertices are swept as points). The Collide_* flags & (FloorMask | WallMask) come back (ceilings are not in them), `normal` the line's.
enum { CF_LWALL = 0x1, CF_RWALL = 0x40, CF_CEIL = 0x2000, CF_FLOOR = 0x8000 };
static s32 tip_collide(World *w, GLink *l, Vec3 *normal)
{
    // the diamond's outline: its four vertices and three points along each edge
    static Vec2 kVert[256];
    if (kVert[1].x == 0.0F && kVert[1].y == 0.0F) {
        static const Vec2 c[4] = { { 1.5F, 0.0F }, { 0.0F, 1.5F }, { -1.5F, 0.0F }, { 0.0F, -1.5F } };
        for (int i = 0; i < 4; i++)
            for (int j = 0; j < 64; j++) {
                f32 t = (f32)j * 0.015625F;
                kVert[i * 64 + j] = (Vec2){ c[i].x + (c[(i + 1) % 4].x - c[i].x) * t, c[i].y + (c[(i + 1) % 4].y - c[i].y) * t };
            }
    }
    Vec3 last = l->cur;
    l->cur = l->pos;
    s32 env = 0, hit_line = -1;
    Vec3 cur = l->cur;
    *normal = v3(0.0F, 1.0F, 0.0F);
    f32 best = 3.4e38F;
    Vec2 hit_q = { 0.0F, 0.0F }, hit_v = { 0.0F, 0.0F };
    for (int k = 0; k < 256; k++) {
        Vec2 q;
        s32 line;
        Vec2 a = { last.x + kVert[k].x, last.y + kVert[k].y }, b = { cur.x + kVert[k].x, cur.y + kVert[k].y };
        if (!melee_item_map_segment(w, a, b, &q, &line)) continue;
        f32 d = (q.x - a.x) * (q.x - a.x) + (q.y - a.y) * (q.y - a.y);
        if (d < best) best = d, hit_q = q, hit_v = kVert[k], hit_line = line;
    }
    if (hit_line >= 0) {
        const Stage *st = world_stage(w);
        u8 kind = st->lines[hit_line].kind;
        env = kind == SM_LINE_FLOOR ? CF_FLOOR : kind == SM_LINE_CEIL ? CF_CEIL : kind == SM_LINE_LWALL ? CF_LWALL : CF_RWALL;
        cur.x = hit_q.x - hit_v.x;
        cur.y = (kind == SM_LINE_FLOOR ? hit_q.y + 0.0001F : kind == SM_LINE_CEIL ? hit_q.y - 0.0001F : hit_q.y) - hit_v.y;
        cur.z = 0.0F;
        Stage view = world_stage_view(w);
        Vec2 p0 = stage_line_p0(&view, hit_line), p1 = stage_line_p1(&view, hit_line);
        f32 dx = p1.x - p0.x, dy = p1.y - p0.y, len = sm_sqrtf(dx * dx + dy * dy);
        if (len > 0.0F) {
            Vec3 n = v3(-dy / len, dx / len, 0.0F);
            if ((kind == SM_LINE_FLOOR && n.y < 0.0F) || (kind == SM_LINE_CEIL && n.y > 0.0F)) n = v3(-n.x, -n.y, 0.0F);
            if (kind == SM_LINE_LWALL || kind == SM_LINE_RWALL) n = v3(dy >= 0.0F ? -sm_absf(n.x) : sm_absf(n.x), 0.0F, 0.0F);
            *normal = n;
        }
    }
    l->touch = env != 0;
    l->pos = cur;
    l->cur = cur;
    l->ldx = cur.x - last.x;
    l->ldz = cur.z - last.z;
    return env & 0x18FFF;
}

// it_802B900C: the link `link` is put `dist` from the hand along its line, then each link toward the tip falls (a random kick),
// moves and is held within [x3C, x38] of the one before it
static void close_chain(World *w, Entity *it, s32 link, Vec3 hand, f32 dist)
{
    GBeam *b = GB(it);
    Vec3 d;
    GLink *l = &b->l[link];
    dir_len(l->pos, hand, &d);
    l->pos = along(d, dist, hand);
    for (s32 i = link + 1; i < b->n; i++) {
        GLink *p = &b->l[i], *q = &b->l[i - 1];
        p->vel.y -= kick(w, it, "gb_pull", 0.6F, p->vel.y);
        link_move(p);
        link_sync(p);
        f32 dd = dir_len(p->pos, q->pos, &d);
        if (dd > b->s38) p->pos = along(d, b->s38, q->pos);
        else if (dd < b->s3c) p->pos = along(d, b->s3c, q->pos);
    }
}

// the first link in use from the hand (the loops' `while (next != NULL && !cur->x2C_b0)`)
static s32 first_active(const GBeam *b, s32 from)
{
    s32 i = from;
    while (i + 1 < b->n && !b->l[i].active) i++;
    return i;
}

// the motions the beam lives through (samus_grapple_fighter_compare): Catch, CatchDash, AirCatch, AirCatchHit
static bool in_catch(const Entity *f)
{
    s32 id = f->sm.id;
    return id == SS_MS_AIRCATCH || id == SS_MS_AIRCATCHHIT || id == 212 || id == 214;
}

static Vec3 hand_point(World *w, Entity *f) { return melee_joint_point(w, f, PART_THROWN, v3(0.0F, 0.0F, 0.0F)); }

// --- destroying and the item's frame -------------------------------------------------------------------------------------

// it_802B7B84: the beam goes (and her callbacks with it)
static void beam_destroy(World *w, Entity *it)
{
    Entity *f = owner_of(w, it);
    if (f && melee_ss_vars(f)->x223C == (s32)entity_handle(w, it) + 1) melee_ss_vars(f)->x223C = 0;
    melee_item_destroy(w, it);
}

static void to_state(World *w, Entity *it, s32 st) { melee_item_set_state(w, it, st); }   // Item_80268E5C(gobj, st, ITEM_ANIM_UPDATE)

// it_802BAA08 / it_802BA9B8 / it_802BAA94: the tip is out and the fighter's hitboxes are all off (ftColl_8007AFF8)
static void out_state(World *w, Entity *it, s32 st)
{
    Entity *f = owner_of(w, it);
    if (f) melee_hitbox_clear_all(f);
    to_state(w, it, st);
}

// ftCommon_8007E2F4(fp, 0)
static void no_capture(Entity *f) { H(f)->capture_mask = 0; }

// ref: it_802B9328: the tip flies (no gravity of its own) and the links behind it unroll one by one; the link already out hang by
// their own weight. 0 nothing, 1 a wall, 2 a floor, 3 every link is out.
static s32 extend(World *w, Entity *it, Entity *f, Vec3 hand, Vec3 *normal)
{
    GBeam *b = GB(it);
    f32 g = MV_F(f, 0);
    s32 id = f->sm.id;
    GLink *tip = &b->l[b->n - 1];
    if ((id == 212 && (s32)g == DA(w, f, xA0)) || (id == 214 && (s32)g == DA(w, f, xB0)) ||
        (id == SS_MS_AIRCATCH && (s32)g == DA(w, f, xC0))) {   // it_802B9328_attach: the tip appears at the hand
        tip->pos = hand;
        link_reset(tip);
        tip->active = 1;
    }
    link_move(tip);
    s32 result = tip_collide(w, tip, normal);
    if (result) result = (result & 0xFFF) ? 1 : 2;
    GLink *cur = tip;
    for (s32 i = b->n - 2; i >= 0; i--) {
        GLink *next = &b->l[i];
        Vec3 d;
        if (next->active) {
            next->vel.y -= kick(w, it, "gb_ext", 1.0F, next->vel.y);
            next->pos.y += next->vel.y;
            f32 dd = dir_len(next->pos, cur->pos, &d);
            if (dd > b->s38) next->pos = along(d, b->s38, cur->pos);
            else if (dd < b->s3c) next->pos = along(d, b->s3c, cur->pos);
            link_sync(next);
        } else if (dir_len(hand, cur->pos, &d) > b->s38) {
            next->pos = along(d, b->s38, cur->pos);
            next->active = 1;
            link_reset(next);
        } else {
            return result;
        }
        cur = next;
    }
    close_chain(w, it, 0, hand, b->s38);
    return 3;
}

// ref: it_802B99A0: the bounced tip falls, drag slows it; the links follow as in extend with the kick
static s32 extend_bounced(World *w, Entity *it, Vec3 hand, Vec3 *normal)
{
    GBeam *b = GB(it);
    GLink *tip = &b->l[b->n - 1];
    tip->vel.y -= kick(w, it, "gb_bounce", 0.6F, tip->vel.y);
    if (tip->vel.x > b->s58) tip->vel.x -= b->s58;
    else if (tip->vel.x < -b->s58) tip->vel.x += b->s58;
    else tip->vel.x = 0.0F;
    link_move(tip);
    s32 result = tip_collide(w, tip, normal);
    if (result) result = (result & 0xFFF) ? 1 : 2;
    GLink *cur = tip;
    for (s32 i = b->n - 2; i >= 0; i--) {
        GLink *next = &b->l[i];
        Vec3 d;
        if (next->active) {
            next->vel.y -= kick(w, it, "gb_bounce", 0.6F, next->vel.y);
            link_move(next);
            f32 dd = dir_len(next->pos, cur->pos, &d);
            if (dd > b->s38) next->pos = along(d, b->s38, cur->pos);
            else if (dd < b->s3c) next->pos = along(d, b->s3c, cur->pos);
            link_sync(next);
        } else if (dir_len(hand, cur->pos, &d) > b->s38) {
            next->pos = along(d, b->s38, cur->pos);
            next->active = 1;
            link_reset(next);
        } else {
            return result;
        }
        cur = next;
    }
    close_chain(w, it, 0, hand, b->s38);
    return 3;
}

// ref: it_802B9CE8: the limp chain, from the first link in use: it all falls and is held to the hand
static void limp(World *w, Entity *it, Vec3 hand)
{
    GBeam *b = GB(it);
    s32 i = first_active(b, 0);
    GLink *link = &b->l[i];
    Vec3 d;
    link->vel.y -= kick(w, it, "gb_limp", 0.6F, link->vel.y);
    link_move(link);
    if (dir_len(link->pos, hand, &d) > b->s38) link->pos = along(d, b->s38, hand);
    for (i = i + 1; i < b->n; i++) {
        GLink *p = &b->l[i];
        p->vel.y -= kick(w, it, "gb_limp", 0.6F, p->vel.y);
        link_move(p);
        f32 dd = dir_len(p->pos, link->pos, &d);
        if (dd > b->s38) p->pos = along(d, b->s38, link->pos);
        else if (dd < b->s3c) p->pos = along(d, b->s3c, link->pos);
        link = p;
    }
    if (link->vel.x > b->s58) link->vel.x -= b->s58;
    else if (link->vel.x < -b->s58) link->vel.x += b->s58;
    else link->vel.x = 0.0F;
}

// Item_RetractChain: the links nearest the hand are taken back in while the first one in use is nearer than `target`.
// Returns the link the closing starts at and the distance; `*more` whether links remain beyond it.
static s32 retract_links(GBeam *b, Vec3 hand, f32 target, f32 *remaining, bool *more)
{
    Vec3 d;
    s32 cur = first_active(b, 0);
    f32 dist = dir_len(b->l[cur].pos, hand, &d);
    while (cur + 1 < b->n && target > dist) {
        b->l[cur].active = 0;
        dist = dir_len(b->l[cur + 1].pos, hand, &d);
        cur++;
    }
    f32 rem = dist - target;
    if (rem > b->s38) rem = b->s38;
    *remaining = rem;
    *more = cur + 1 < b->n;
    return cur;
}

// ref: it_802BA194 (state 4): the beam comes back in; true when every link is in
static bool retract(World *w, Entity *it, Vec3 hand, f32 target)
{
    GBeam *b = GB(it);
    f32 rem;
    bool more;
    s32 cur = retract_links(b, hand, target, &rem, &more);
    close_chain(w, it, cur, hand, rem);
    for (s32 i = 0; i < b->n; i++) {   // the links' velocity eases toward how far they moved
        GLink *l = &b->l[i];
        l->vel.x += 0.12F * (l->ldx - l->vel.x);
        l->vel.z += 0.12F * (l->ldz - l->vel.z);
    }
    return !more;
}

// ref: it_802BA2D8 (state 5): the pull, at attrs x54
static bool pull_in(World *w, Entity *it, Vec3 hand)
{
    GBeam *b = GB(it);
    f32 rem;
    bool more;
    s32 cur = retract_links(b, hand, b->s54, &rem, &more);
    close_chain(w, it, cur, hand, rem);
    return !more;
}

// --- the states (ref: fn_802B7E34 .. fn_802B8D38) -----------------------------------------------------------------------

static void aircatchhit_enter(World *w, Entity *f);

// it_802A7168: the links' joints take their positions (the tip's is where a grab hangs)
static void sync_joints(Entity *it)
{
    GBeam *b = GB(it);
    if (b->l[b->n - 1].active) b->jobj = b->l[b->n - 1].pos;
}

static void st_idle(World *w, Entity *it, Entity *f)   // fn_802B7E34: the tip waits in her hand
{
    GB(it)->jobj = hand_point(w, f);   // the hand's matrix copied onto the tip's joint
    if (!in_catch(f)) beam_destroy(w, it);
}

static void st_extend(World *w, Entity *it, Entity *f)   // fn_802B805C
{
    GBeam *b = GB(it);
    Vec3 hand = hand_point(w, f), normal;
    if (!in_catch(f) && !b->l[b->n - 2].active) {
        beam_destroy(w, it);
        return;
    }
    GLink *tip = &b->l[b->n - 1];
    s32 xr_ = extend(w, it, f, hand, &normal);
    switch (xr_) {
    case 1:
        if (f->sm.id == SS_MS_AIRCATCH) {   // the air beam on a wall: she hangs from it (ftCo_800C3CC0, state 6, sparks)
            aircatchhit_enter(w, f);
            to_state(w, it, 6);   // it_802BAB40
            melee_gfx_at(w, f, 0x41C, tip->pos, 0.0F, 0.0F);
            melee_gfx_at(w, f, 0x3F1, tip->pos, FACING(f), 0.0F);
            return;
        }
        tip->vel.x *= -gaf(w, it, GA_BOUNCE);
        out_state(w, it, 2);
        no_capture(f);
        break;
    case 2: {
        f32 d = 2.0F * (normal.x * tip->vel.x + normal.y * tip->vel.y);   // lbVector_Mirror
        tip->vel.x -= normal.x * d;
        tip->vel.y -= normal.y * d;
        tip->vel.y *= gaf(w, it, GA_BOUNCE);
        out_state(w, it, 2);
        no_capture(f);
        break;
    }
    case 3:
        out_state(w, it, 3);
        no_capture(f);
        break;
    default: break;
    }
    sync_joints(it);
}

static void st_bounced(World *w, Entity *it, Entity *f)   // fn_802B8384
{
    GBeam *b = GB(it);
    Vec3 hand = hand_point(w, f), normal;
    GLink *tip = &b->l[b->n - 1];
    switch (extend_bounced(w, it, hand, &normal)) {
    case 1: tip->vel.x *= -gaf(w, it, GA_BOUNCE); break;
    case 2: {
        f32 d = 2.0F * (normal.x * tip->vel.x + normal.y * tip->vel.y);
        tip->vel.x -= normal.x * d;
        tip->vel.y -= normal.y * d;
        tip->vel.y *= gaf(w, it, GA_BOUNCE);
        break;
    }
    case 3: out_state(w, it, 3); break;
    default: break;
    }
    sync_joints(it);
}

static void st_limp(World *w, Entity *it, Entity *f)   // fn_802B8524
{
    limp(w, it, hand_point(w, f));
    sync_joints(it);
    if (in_catch(f)) return;
    to_state(w, it, 4);   // it_802BAA58
}

static void st_retract(World *w, Entity *it, Entity *f)   // fn_802B8684
{
    GBeam *b = GB(it);
    f32 speed = f->situation == SM_GROUND ? b->s4c : 2.0F * b->s4c;
    if (retract(w, it, hand_point(w, f), speed)) {
        if (!in_catch(f)) {
            beam_destroy(w, it);
            return;
        }
        to_state(w, it, 0);   // itSamusGrapple_Logic53_PickedUp
    }
    sync_joints(it);
}

static void st_pull(World *w, Entity *it, Entity *f)   // fn_802B8814: a victim on the tip comes in
{
    GBeam *b = GB(it);
    if (b->x14) {
        beam_destroy(w, it);
        return;
    }
    if (pull_in(w, it, hand_point(w, f))) {
        b->x14 = 1;
        return;
    }
    sync_joints(it);
}

typedef void (*StateFn)(World *w, Entity *it, Entity *f);
static StateFn state_fn(s32 msid);
static void aircatchhit_enter(World *w, Entity *f);

// ref: it_802BAC80: the item's per-frame proc, from her accessory phase
static void run_state(World *w, Entity *it, Entity *f)
{
    StateFn fn = state_fn(melee_item(it)->msid);
    if (fn) fn(w, it, f);
}

// ref: it_802BA760 (accessory3_cb): until the tip is out the chain only hangs from her hand; then the links hold within x38 of the
// one before, the ones still in her hand coming out as the hand moves away
static void hold_chain(World *w, Entity *it, Entity *f)
{
    GBeam *b = GB(it);
    s32 id = f->sm.id;
    f32 g = MV_F(f, 0);
    if ((id == 212 && g < (f32)DA(w, f, xA0)) || (id == 214 && g < (f32)DA(w, f, xB0)) || (id == SS_MS_AIRCATCH && g < (f32)DA(w, f, xC0))) {
        b->jobj = hand_point(w, f);
        return;
    }
    Vec3 hand = hand_point(w, f), d;
    GLink *cur = &b->l[b->n - 1];
    for (s32 i = b->n - 2; i >= 0; i--) {
        GLink *next = &b->l[i];
        if (next->active) {
            if (dir_len(next->pos, cur->pos, &d) > b->s38) next->pos = along(d, b->s38, cur->pos);
            link_sync(next);
        } else if (dir_len(hand, cur->pos, &d) > b->s38) {
            next->pos = along(d, b->s38, cur->pos);
            next->active = 1;
            link_reset(next);
        } else {
            sync_joints(it);
            return;
        }
        cur = next;
    }
    close_chain(w, it, 0, hand, b->s38);
    sync_joints(it);
}

// the tip: where the grab hitbox and a grabbed fighter are (parts[0x8B]'s joint; her hand until the tip is out)
static Vec3 tip_pos(World *w, Entity *it, Entity *f)
{
    (void)w;
    (void)f;
    return GB(it)->jobj;
}

void melee_ss_accessory(World *w, Entity *f, bool in_hitlag)
{
    Entity *it = beam_of(w, f);
    if (!it) return;
    if (in_hitlag) {   // accessory3_cb (it_802BACC4): the chain only holds to her hand
        hold_chain(w, it, f);
        return;
    }
    run_state(w, it, f);    // accessory2_cb (it_802BAC80)
    it = beam_of(w, f);
    if (!it) return;
}

// ref: the hitbox bone 139 and a grabbed fighter's joint: fp->parts[0x8B].joint is the beam's tip (it_802B7C18); a joint number past
// her skeleton (MeleeSpecials.virtual_joint)
bool melee_ss_virtual_joint(const World *w, const Entity *f, s32 joint, Vec3 *pos)
{
    if (joint != PART_TIP) return false;
    Entity *e = (Entity *)f;
    Entity *it = beam_of((World *)w, e);
    if (!it) return false;
    *pos = tip_pos((World *)w, it, e);
    return true;
}

// --- the item's definition -----------------------------------------------------------------------------------------------

static bool gb_anim(World *w, Entity *it)
{
    // the item's own proc only waits for the fighter's callbacks; one that lost its fighter goes
    return !owner_of(w, it);
}
static const MeleeItemState kGStates[9] = {
    { gb_anim, NULL, NULL }, { gb_anim, NULL, NULL }, { gb_anim, NULL, NULL }, { gb_anim, NULL, NULL }, { gb_anim, NULL, NULL },
    { gb_anim, NULL, NULL }, { gb_anim, NULL, NULL }, { gb_anim, NULL, NULL }, { gb_anim, NULL, NULL },
};
static void gb_picked_up(World *w, Entity *it) { to_state(w, it, 0); }   // itSamusGrapple_Logic53_PickedUp
static void gb_destroyed(World *w, Entity *it)
{
    Entity *f = owner_of(w, it);
    if (f && melee_ss_vars(f)->x223C == (s32)entity_handle(w, it) + 1) melee_ss_vars(f)->x223C = 0;
    GB(it)->owner = 0;
}
const MeleeItemDef kMeleeSamusGBeam = {
    .kind = IT_SAMUS_GBEAM, .name = "samus_gbeam", .states = kGStates, .nstates = 9, .picked_up = gb_picked_up,
    .destroyed = gb_destroyed, .art_flags = 0,
};

// ref: it_802B7C18 + it_802B75FC: the item at her hand with its links, the attributes scaled by her size (1 here) and by the beam's
// kind (type 1, the air one, takes x60 where the others take x5C)
static Entity *beam_spawn(World *w, Entity *f, Vec3 pos, bool air)
{
    MeleeItemSpawn s = { IT_SAMUS_GBEAM, f, pos, FACING(f), -1, false };
    Entity *it = melee_item_spawn(w, &s);
    if (!it) return NULL;
    GBeam *b = GB(it);
    memset(b, 0, sizeof *b);
    f32 coeff = gaf(w, it, air ? GA_COEFF_AIR : GA_COEFF);
    b->s38 = gaf(w, it, GA_LEN);
    b->s3c = gaf(w, it, GA_MIN);
    b->s40 = coeff * gaf(w, it, GA_SPEED);
    b->s44 = gaf(w, it, GA_GRAV);
    b->s48 = coeff * gaf(w, it, GA_X20);
    b->s4c = coeff * gaf(w, it, GA_RETRACT);
    b->s50 = coeff * gaf(w, it, GA_X28);
    b->s54 = coeff * gaf(w, it, GA_PULL);
    b->s58 = gaf(w, it, GA_FRICTION);
    f32 temp = (f32)gai(w, it, GA_N) * b->s38;   // scale 1: x34 = (xC * x38 * coeff) / x38
    b->n = (s32)((temp * coeff) / b->s38);
    if (b->n > GB_MAX) {
        fprintf(stderr, "melee: Samus's beam has %d links (more than the %d kept)\n", b->n, GB_MAX);
        b->n = GB_MAX;
    }
    if (b->n < 2) b->n = 2;
    b->air = air;
    b->t0 = (s32)(u32)w->tick;
    b->jobj = pos;
    b->owner = (s32)entity_handle(w, f) + 1;
    melee_item_set_lifetime(w, it, 1400.0F);
    melee_item_attach(w, it, f, PART_THROWN);   // Item_8026AB54 -> picked_up: state 0
    return it;
}

// --- the fighter's frames (ref: ftCo_0D95.c) -----------------------------------------------------------------------------

bool melee_ss_catch_anim(World *w, Entity *f)
{
    bool dash = f->sm.id == 214;
    MV_F(f, 0) += 1.0F;
    f32 g = MV_F(f, 0);
    s32 spawn = dash ? DA(w, f, xAC) : DA(w, f, x9C);
    s32 launch = dash ? DA(w, f, xB0) : DA(w, f, xA0);
    s32 retr = dash ? DA(w, f, xB4) : DA(w, f, xA4);
    s32 end = dash ? DA(w, f, xB8) : DA(w, f, xA8);
    if (g == (f32)spawn) {
        Entity *it = beam_spawn(w, f, hand_point(w, f), false);
        melee_ss_vars(f)->x223C = it ? (s32)entity_handle(w, it) + 1 : 0;
        if (!it) {
            melee_wait_enter(w, f, 0.0F);   // ft_8008A2BC
            return true;
        }
    } else if (g > (f32)spawn && g <= (f32)end) {
        Entity *it = beam_of(w, f);
        if (!it) return false;
        GBeam *b = GB(it);
        for (s32 i = 0; i < (dash ? 4 : 6); i++)   // sparks along the beam (efSync_Spawn(0x3F3)): presentation
            if (g == (f32)(i * 3 + 0x14)) {
                Vec3 p = tip_pos(w, it, f);
                p.x += 4.0F * ((f32)(rng_cosmetic(w, 1000) % 1000) / 1000.0F - 0.5F);
                p.y += 4.0F * ((f32)(rng_cosmetic(w, 1000) % 1000) / 1000.0F - 0.5F);
                melee_gfx_at(w, f, 0x3F3, p, 0.0F, 0.0F);
            }
        if ((s32)g == launch) {
            if (!dash) {   // a wall in the way of the first two units (mpCheckAllRemap)
                Vec3 h = hand_point(w, f);
                Vec2 q;
                s32 line;
                if (melee_item_map_segment(w, (Vec2){ f->posture.pos.x, h.y }, (Vec2){ 2.0F * FACING(f) + h.x, h.y }, &q, &line)) {
                    beam_destroy(w, it);
                    melee_ss_vars(f)->x223C = 0;
                    melee_wait_enter(w, f, 0.0F);
                    return true;
                }
            }
            GLink *tip = &b->l[b->n - 1];
            tip->vel = v3(b->s40 * FACING(f), 0.0F, 0.0F);   // it_802BAAE4
            to_state(w, it, 1);
        } else if ((s32)g == retr) {
            to_state(w, it, 4);   // it_802BAA58
        } else if ((s32)g == end) {
            beam_destroy(w, it);
        }
    }
    return false;
}

s32 melee_ss_catch_pull(World *w, Entity *f)
{
    Entity *it = beam_of(w, f);
    if (it) out_state(w, it, 5);   // it_802BAA94
    return PART_TIP;
}

void melee_ss_pull_again(World *w, Entity *f)
{
    Entity *it = beam_of(w, f);
    if (it) out_state(w, it, 5);
}

bool melee_ss_pull_done(World *w, Entity *f)
{
    Entity *it = beam_of(w, f);
    return !it || GB(it)->x14;
}

void melee_ss_grapple_drop(World *w, Entity *f)
{
    Entity *it = beam_of(w, f);
    if (it) beam_destroy(w, it);
}

// --- the air tether ------------------------------------------------------------------------------------------------------

// it_802B91C4: it_802B900C with the beam's own fixed gravity (x44) and no random kick
static void close_chain_fixed(Entity *it, s32 link, Vec3 hand, f32 dist)
{
    GBeam *b = GB(it);
    Vec3 d;
    GLink *l = &b->l[link];
    dir_len(l->pos, hand, &d);
    l->pos = along(d, dist, hand);
    for (s32 i = link + 1; i < b->n; i++) {
        GLink *p = &b->l[i], *q = &b->l[i - 1];
        p->vel.y -= b->s44;
        link_move(p);
        link_sync(p);
        f32 dd = dir_len(p->pos, q->pos, &d);
        if (dd > b->s38) p->pos = along(d, b->s38, q->pos);
        else if (dd < b->s3c) p->pos = along(d, b->s3c, q->pos);
    }
}

// itGrappleCheckCollision: a stage line between the hand and the tip, or between her and the tip
static bool tether_blocked(World *w, Entity *it, Entity *f, Vec3 hand)
{
    Vec3 tip = GB(it)->l[GB(it)->n - 1].pos;
    Vec2 q;
    s32 line;
    if (melee_item_map_segment(w, (Vec2){ hand.x, hand.y }, (Vec2){ tip.x, tip.y }, &q, &line)) return true;
    return melee_item_map_segment(w, (Vec2){ f->posture.pos.x, f->posture.pos.y }, (Vec2){ tip.x, tip.y }, &q, &line);
}

// ref: it_802B9FD4 (state 6): the links hang from the stuck tip (a random kick, held within x38) and the ones still in her hand come
// out; true once every link is
static bool tether_links(World *w, Entity *it, Vec3 hand)
{
    GBeam *b = GB(it);
    GLink *cur = &b->l[b->n - 1];
    Vec3 d;
    for (s32 i = b->n - 2; i >= 0; i--) {
        GLink *next = &b->l[i];
        if (next->active) {
            next->vel.y -= kick(w, it, "gb_tether", 0.6F, next->vel.y);
            link_move(next);
            if (dir_len(next->pos, cur->pos, &d) > b->s38) next->pos = along(d, b->s38, cur->pos);
            link_sync(next);
        } else if (dir_len(hand, cur->pos, &d) > b->s38) {
            next->pos = along(d, b->s38, cur->pos);
            next->active = 1;
            link_reset(next);
        } else {
            return false;
        }
        cur = next;
    }
    return true;
}

// ref: it_802BA3BC (state 7): the links nearest her hand are taken in at x4C a frame; where her hand is (`*pos`) follows the first link
// still out. True once none is out
static bool reel_in(Entity *it, Vec3 *pos)
{
    GBeam *b = GB(it);
    GLink *tip = &b->l[b->n - 1];
    Vec3 saved = tip->pos, d;
    s32 cur = first_active(b, 0);
    close_chain_fixed(it, cur, *pos, b->s38);
    tip->pos = saved;
    f32 dist = dir_len(b->l[cur].pos, *pos, &d);
    while (cur + 1 < b->n && b->s4c > dist) {
        b->l[cur].active = 0;
        dist = dir_len(b->l[cur + 1].pos, *pos, &d);
        cur++;
    }
    f32 rem = dist - b->s4c;
    if (rem > b->s38) rem = b->s38;
    close_chain_fixed(it, cur, *pos, rem);
    tip->pos = saved;
    s32 count = 0;
    GLink *head = tip;
    for (s32 i = b->n - 2; i >= 0 && b->l[i].active; i--) {   // from the tip toward her hand: each held within x38 of the one before
        GLink *l = &b->l[i];
        count++;
        if (dir_len(l->pos, head->pos, &d) > b->s38) l->pos = along(d, b->s38, head->pos);
        head = l;
    }
    if (dir_len(*pos, head->pos, &d) > b->s38) *pos = along(d, b->s38, head->pos);
    return count == 0;
}

// ref: it_802BA5DC (state 8): the chain from the stuck tip holds within x38 link by link and her hand is held within x38 of the last
static void hold_swing(Entity *it, Vec3 *pos)
{
    GBeam *b = GB(it);
    GLink *tip = &b->l[b->n - 1];
    Vec3 saved = tip->pos, d;
    s32 cur = first_active(b, 0);
    close_chain_fixed(it, cur, *pos, b->s38);
    tip->pos = saved;
    bool retracted = false;
    GLink *head = tip;
    for (s32 i = b->n - 2; i >= 0 && b->l[i].active; i--) {
        GLink *l = &b->l[i];
        if (!retracted) {
            if (dir_len(l->pos, head->pos, &d) > b->s38) l->pos = along(d, b->s38, head->pos);
            else retracted = true;
        }
        head = l;
    }
    if (dir_len(*pos, head->pos, &d) > b->s38) *pos = along(d, b->s38, head->pos);
}

static void st_tether(World *w, Entity *it, Entity *f)   // fn_802B895C: the tip on a wall, the chain settling
{
    GBeam *b = GB(it);
    Vec3 hand = hand_point(w, f);
    if (tether_blocked(w, it, f, hand)) {
        melee_damagefall_enter(w, f);   // ftCo_80090780
        beam_destroy(w, it);
        return;
    }
    if (tether_links(w, it, hand)) {
        b->hang = (f32)(s32)ftSs_DatAttrs_xD0_v(melee_special_attr(w, f));
        to_state(w, it, 8);   // it_802BABB8
        return;
    }
    sync_joints(it);
    if (f->situation != SM_AIR) {
        to_state(w, it, 4);
        return;
    }
    if (IN(f)->pressed & PAD_A) to_state(w, it, 7);
}

static void st_reel(World *w, Entity *it, Entity *f)   // fn_802B8B54: she is pulled along the chain
{
    Vec3 pos = hand_point(w, f);
    f32 dx = f->posture.pos.x - pos.x, dy = f->posture.pos.y - pos.y;
    if (reel_in(it, &pos)) {
        f->posture.pos.x = pos.x + dx;
        f->posture.pos.y = pos.y + dy;
        f->pose.bone[0].t = f->posture.pos;
        if (melee_env_ledge_snap(w, f, 5.0F, 5.0F) && !melee_cliff_ledge_taken(w, f)) {   // ftCo_800C3A14 && ft_80082E3C == NULL
            SELF(f).x = SELF(f).y = 0.0F;
            melee_cliff_catch_enter(w, f);   // ftCliffCommon_80081370
        } else {   // ftCo_8009B390: a hop from the wall's top (CliffJump2, straight up at the ledge-jump speed times xCC)
            SELF(f).x = 0.0F;
            melee_change_motion(w, f, MS_CLIFFJUMPSLOW2, MF_NONE, 0.0F, 1.0F, 0.0F);
            melee_anim_step(w, f);
            MV_I(f, 0) = 0;
            SELF(f).y = ATTR(w, f, ledge_jump_vertical_velocity) * DA(w, f, xCC);
        }
        beam_destroy(w, it);
        return;
    }
    f->posture.pos.x = pos.x + dx;
    f->posture.pos.y = pos.y + dy;
    f->pose.bone[0].t = f->posture.pos;
    sync_joints(it);
    if (f->situation != SM_AIR) to_state(w, it, 4);
}

static void st_hang(World *w, Entity *it, Entity *f)   // fn_802B8D38: she swings from the tip
{
    GBeam *b = GB(it);
    Vec3 pos = hand_point(w, f);
    if (tether_blocked(w, it, f, pos)) {
        melee_damagefall_enter(w, f);
        beam_destroy(w, it);
        return;
    }
    f32 ox = f->posture.pos.x - pos.x, oy = f->posture.pos.y - pos.y;
    Vec3 saved = f->posture.pos;
    hold_swing(it, &pos);
    f->posture.pos.x = pos.x + ox;
    f->posture.pos.y = pos.y + oy;
    f32 tx = SELF(f).x + (f->posture.pos.x - saved.x);
    SELF(f).x = tx;
    melee_ext(f)->pos_delta.x = tx;
    f32 ty = SELF(f).y + (f->posture.pos.y - saved.y);
    SELF(f).y = ty;
    melee_ext(f)->pos_delta.y = ty;
    f->pose.bone[0].t = f->posture.pos;
    sync_joints(it);
    if (f->situation != SM_AIR) {
        to_state(w, it, 4);
        return;
    }
    if (IN(f)->pressed & PAD_A) {
        to_state(w, it, 7);
        return;
    }
    if (b->hang-- <= 0.0F) {
        melee_damagefall_enter(w, f);
        beam_destroy(w, it);
    }
}

static StateFn state_fn(s32 msid)
{
    switch (msid) {
    case 6: return st_tether;
    case 7: return st_reel;
    case 8: return st_hang;
    case 0: return st_idle;
    case 1: return st_extend;
    case 2: return st_bounced;
    case 3: return st_limp;
    case 4: return st_retract;
    case 5: return st_pull;
    default: return NULL;
    }
}

// --- the draw (presentation; ref: it_802A7168, it_802A6F80, fn_802B7E34_inline) ----------------------------------------------

// The beam's link models for display: each link in use from the hand to the tip with the matrix it_802A7168 gives its joint (z along
// the chain: from the link nearer the hand to the one nearer the tip; scale 1), `type` the model it wears (it_802B743C: i % 3, the
// tip's own: 3). Idle in her hand (state 0) only the tip, with the hand's matrix. Returns the count.
s32 melee_gbeam_view(const World *w, const Entity *it, MeleeMtx *out, s32 *type, f32 *frame, s32 max)
{
    const GBeam *b = (const GBeam *)melee_citem(it)->vars_ext;
    const Entity *f = b->owner ? world_entity((World *)w, b->owner - 1) : NULL;
    if (!f || b->n <= 0 || max <= 0) return 0;
    *frame = (f32)((s32)(u32)w->tick - b->t0);   // HSD_JObjAnimAll every frame since the links were made
    Vec3 hand = melee_joint_point(w, f, PART_THROWN, v3(0.0F, 0.0F, 0.0F));
    if (melee_citem(it)->msid == 0) {   // fn_802B7E34: the tip's joint takes the hand's matrix
        melee_joint_mtx(w, f, PART_THROWN, &out[0]);
        type[0] = 3;
        return 1;
    }
    s32 first = 0;
    while (first < b->n && !b->l[first].active) first++;
    s32 n = 0;
    for (s32 i = first; i < b->n && n < max; i++) {
        const GLink *l = &b->l[i];
        Vec3 p0 = i > 0 && b->l[i - 1].active ? b->l[i - 1].pos : hand;
        Vec3 p1 = i + 1 < b->n ? b->l[i + 1].pos : l->pos;
        Vec3 d = v3(p1.x - p0.x, p1.y - p0.y, p1.z - p0.z);
        f32 dl = sm_sqrtf(d.x * d.x + d.y * d.y + d.z * d.z);
        if (dl > 0.0F) d = v3(d.x / dl, d.y / dl, d.z / dl);
        Vec3 u = d.y > 0.9999F ? v3(-1.0F, 0.0F, 0.0F) : d.y < -0.9999F ? v3(1.0F, 0.0F, 0.0F) : v3(0.0F, 1.0F, 0.0F);
        Vec3 x = v3(u.y * d.z - u.z * d.y, u.z * d.x - u.x * d.z, u.x * d.y - u.y * d.x);   // u x d
        f32 xl = sm_sqrtf(x.x * x.x + x.y * x.y + x.z * x.z);
        if (xl > 0.0F) x = v3(x.x / xl, x.y / xl, x.z / xl);
        Vec3 y = v3(d.y * x.z - d.z * x.y, d.z * x.x - d.x * x.z, d.x * x.y - d.y * x.x);   // d x x
        f32 yl = sm_sqrtf(y.x * y.x + y.y * y.y + y.z * y.z);
        if (yl > 0.0F) y = v3(y.x / yl, y.y / yl, y.z / yl);
        MeleeMtx *o = &out[n];
        type[n++] = i == b->n - 1 ? 3 : i % 3;
        const Vec3 cols[3] = { x, y, d };
        for (int k = 0; k < 3; k++) {
            o->m[0][k] = cols[k].x;
            o->m[1][k] = cols[k].y;
            o->m[2][k] = cols[k].z;
        }
        o->m[0][3] = l->pos.x;
        o->m[1][3] = l->pos.y;
        o->m[2][3] = l->pos.z;
    }
    return n;
}

// --- the air catch (ref: ftCo_AirCatch.c) ------------------------------------------------------------------------------------

// ftCo_800968C8: the helpless fall the move ends in (Fighter.x2EC: the Landing animation's length as the lag)
static void helpless_fall(World *w, Entity *f)
{
    melee_fallspecial_enter(w, f, 1, 0, true, 1.0F, melee_action_length(w, melee_char(w, f), 35));
}

// ref: ftCo_800C3BE8
static void aircatch_enter(World *w, Entity *f)
{
    MV_F(f, 0) = 0.0F;
    f->kin.ch[KIN_GAME1] = v3(0.0F, 0.0F, 0.0F);   // x74_self_accel
    melee_change_motion(w, f, SS_MS_AIRCATCH, MF_NONE, 0.0F, 1.0F, 0.0F);
    H(f)->capture_mask = 0x1FF;
}

// ref: ftCo_800C3B10 (the gate in every air state's interrupts): L or R held with A pressed, once an airtime, with no beam out and
// no item in hand
bool melee_ss_gate_aircatch(World *w, Entity *f)
{
    SamusVars *v = melee_ss_vars(f);
    if (v->used_tether || v->x223C) return false;
    if (melee_held_item(w, f)) return false;
    if (!((IN(f)->held[0] & (1u << 31)) && (IN(f)->pressed & PAD_A))) return false;
    aircatch_enter(w, f);
    v->used_tether = 1;
    return true;
}

// ref: ftCo_800C3CC0: the beam took hold
static void aircatchhit_enter(World *w, Entity *f)
{
    melee_change_motion(w, f, SS_MS_AIRCATCHHIT, MF_KEEP_FASTFALL, 0.0F, 1.0F, 0.0F);
    f32 drift = ATTR(w, f, air_drift_max);
    if (SELF(f).x < -drift) SELF(f).x = -drift;   // ftCommon_ClampSelfVelX
    else if (SELF(f).x > drift) SELF(f).x = drift;
    MV_I(f, 0) = 20;
    MV_I(f, 4) = 0;
}

void melee_ss_aircatch_anim(World *w, Entity *f)
{
    MV_F(f, 0) += 1.0F;
    f32 g = MV_F(f, 0);
    s32 spawn = DA(w, f, xBC), launch = DA(w, f, xC0), retr = DA(w, f, xC4), end = DA(w, f, xC8);
    if (g == (f32)spawn) {
        Entity *it = beam_spawn(w, f, hand_point(w, f), true);
        melee_ss_vars(f)->x223C = it ? (s32)entity_handle(w, it) + 1 : 0;
        if (!it) {
            helpless_fall(w, f);
            return;
        }
    } else if (g > (f32)spawn && g <= (f32)end) {
        Entity *it = beam_of(w, f);
        if (it) {
            GBeam *b = GB(it);
            if ((s32)g == launch) {
                Vec3 h = hand_point(w, f);
                Vec2 q;
                s32 line;
                if (melee_item_map_segment(w, (Vec2){ f->posture.pos.x, h.y }, (Vec2){ 2.0F * FACING(f) + h.x, h.y }, &q, &line)) {
                    beam_destroy(w, it);
                    melee_ss_vars(f)->x223C = 0;
                    helpless_fall(w, f);
                    return;
                }
                b->l[b->n - 1].vel = v3(b->s40 * FACING(f) + melee_ext(f)->pos_delta.x, 0.0F, 0.0F);   // it_802BAAE4
                to_state(w, it, 1);
            } else if ((s32)g == retr) {
                to_state(w, it, 4);
            } else if ((s32)g == end) {
                beam_destroy(w, it);
            }
        }
    }
    if (!melee_anim_remaining(f)) helpless_fall(w, f);
}

void melee_ss_aircatch_phys(World *w, Entity *f)
{
    melee_check_fall_fast(w, f);
    if (f->fighter.fastfall) SELF(f).y = -ATTR(w, f, fast_fall_velocity);
    else if (MV_F(f, 0) < 20.0F && melee_ext(f)->pos_delta.y < 0.0F) melee_fall_step(f, ATTR(w, f, gravity) * 0.2F, ATTR(w, f, terminal_velocity));
    else melee_fall_step(f, ATTR(w, f, gravity), ATTR(w, f, terminal_velocity));
    melee_drift(w, f);
}

void melee_ss_aircatch_coll(World *w, Entity *f)
{
    if (melee_env_air(w, f, 0, true)) melee_landing_enter_msid(w, f, 42, false, 0, 0.0F, 1.0F);   // ft_80081D0C, ftCo_Landing_Enter(Landing)
}

void melee_ss_aircatchhit_phys(World *w, Entity *f)
{
    SELF(f) = melee_ext(f)->pos_delta;   // the swing's velocity is how far she moved
    melee_fall_step(f, ATTR(w, f, gravity), ATTR(w, f, terminal_velocity));
}

void melee_ss_aircatchhit_coll(World *w, Entity *f)
{
    if (!melee_env_air(w, f, 0, true)) return;   // ftCo_AirCatchHit_Coll: mpColl_800471F8 (no ledges)
    if (SELF(f).y > -CD(w, x310)) melee_wait_enter(w, f, 0.0F);
    else melee_landing_enter(w, f);
}

// ref: fighter.c:Fighter_ChangeMotionState on the ground: the tether comes back
void melee_ss_ground_motion(World *w, Entity *f)
{
    (void)w;
    melee_ss_vars(f)->used_tether = 0;
}
