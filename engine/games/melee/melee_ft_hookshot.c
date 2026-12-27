// melee_ft_hookshot.c — Link's and Young Link's Hookshot (ref: melee src/melee/it/kinds/itlinkhookshot.c): the chain the
// standing, dash and pivot grabs (ftCo_0D8E.c) and the Z-air (ftCo_AirCatch.c) throw. The item is a rope of 14..23 links
// (ItemLink: position, velocity, an activation flag, a floor flag and a CollData each) from the right thumb out to the tip;
// the tip's JObj stands for the fighter's part 139, so the grab's and the Z-air's hitboxes (bone 139) ride on it. The item's
// state callbacks (ItemStateTable's Phys sets Item.x10, the fighter's accessory2_cb runs it after the move) walk the chain.
// The links' models and their orientation matrices (it_802A7168 / it_802A7384 / it_802A6944) are presentation: the
// renderer takes the link positions (melee_hook_view).
#include "melee_ft_link.h"
#include "melee_env.h"

#define H(e) (&melee_ext(e)->h)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define DA(w, e, f) ftLk_DatAttrs_##f(melee_special_attr((w), (e)))
#define FACING(e) ((f32)(e)->posture.facing)
#define SACC(e) ((e)->kin.ch[KIN_GAME1])
enum { MV_CLIFFJUMP_STARTED = 0x0 };   // mv.co.cliffjump.x0 (melee_cliff.c)

enum { MAX_LINKS = 24, LK_GRAB_TIP = 139 };   // fp->parts[139]: the hookshot's tip

// ItemLink (ref: it/itCharItems.h) as the sim keeps it
typedef struct HLink {
    Vec3 pos, vel, cur;   // pos, vel, coll_data.cur_pos (last_pos is the neighbour's or its own previous cur)
    Vec3 jpos;            // the link joint's translation (it_802A7168 / it_802A7384 set it from pos: the hitbox on the tip and the model follow it)
    u8 act, floor, sfx, _pad;
    s32 line;             // x1CC: the wall's line it touched (moving stages)
} HLink;

// itLinkHookshot_ItemVars (Item.xDD4) and the derived attributes it_link_attr_math wrote into the Article
typedef struct HookV {
    s32 owner;   // x8: the fighter (handle + 1)
    s32 cb;      // x10: the callback the item's Phys chose (state + 1; 0 none)
    s32 done;    // x14
    s32 n;       // the links
    f32 x2c, x30, x34, x38, x3c, x40, x44, x48;
    HLink l[MAX_LINKS];
} HookV;
_Static_assert(sizeof(HookV) <= sizeof(((MeleeItem *)0)->vars_ext), "HookV");
static HookV *HV(Entity *it) { return (HookV *)melee_item(it)->vars_ext; }
static const HookV *HVC(const Entity *it) { return (const HookV *)melee_citem(it)->vars_ext; }

// itLinkHookshotAttributes (Article.x4_specialAttributes)
#define HA_F(w, it, off) be_f32(melee_item_special((w), (it)) + (off))
enum { HA_BOUNCE = 0x0, HA_X4 = 0x4, HA_X8 = 0x8, HA_XC = 0xC, HA_X10 = 0x10, HA_X14 = 0x14, HA_X18 = 0x18, HA_X1C = 0x1C,
       HA_X20 = 0x20, HA_X24 = 0x24, HA_X28 = 0x28, HA_X4C = 0x4C, HA_X50 = 0x50 };

enum { ANCHOR_Z = 6 };   // it_804D6D48
enum { LF_FLOOR = 1, LF_LWALL = 2, LF_RWALL = 4, LF_CEIL = 8, LF_WALL = 6 };   // Collide_* masks, ours

static Entity *owner_of(World *w, Entity *it) { return fighter_ref(w, HV(it)->owner); }

// it_802A3C98: out = unit(a - b), the distance returned (MSL sqrtf)
static f32 dir_len(Vec3 a, Vec3 b, Vec3 *out)
{
    Vec3 d = v3(a.x - b.x, a.y - b.y, a.z - b.z);
    f32 len = melee_sqrtf(d.x * d.x + d.y * d.y + d.z * d.z);
    f32 inv = len == 0.0F ? 0.0F : 1.0F / len;
    *out = v3(d.x * inv, d.y * inv, d.z * inv);
    return len;
}
static Vec3 along(Vec3 base, Vec3 dir, f32 d) { return v3(dir.x * d + base.x, dir.y * d + base.y, dir.z * d + base.z); }

// it_802A2EE4_inline_alt: the thumb's frame, 6 along its z
static Vec3 anchor(World *w, Entity *it)
{
    Entity *o = owner_of(w, it);
    return melee_joint_point(w, o, melee_part_joint(w, o, PART_RTHUMBNB), v3(0.0F, 0.0F, (f32)ANCHOR_Z));
}

// ref: itlinkhookshot.c:link_fighter_compare (AirCatch, AirCatchHit, Catch, CatchDash)
static bool in_catch_state(const Entity *o)
{
    s32 m = o->sm.id;
    return m == LK_MS_AIRCATCH || m == LK_MS_AIRCATCHHIT || m == MS_CATCH || m == MS_CATCHDASH;
}

// --- the links' collision (it_802A40D0 / it_802A3E50): a box of half-size r on the link's position -------------------

static u32 link_env(World *w, Entity *it, HLink *l, Vec3 last, f32 r)
{
    Entity tmp = *it;   // the item's own body stands in for the link's CollData
    memset(&tmp.coll, 0, sizeof tmp.coll);
    tmp.coll.floor_line = tmp.coll.ceil_line = tmp.coll.lwall_line = tmp.coll.rwall_line = tmp.coll.cliff_line = -1;
    tmp.coll.ignore_line = -1;
    r = 1.5F;   // the links' ECB (Dolphin: the tip stops 1.5 short of the wall; mpColl_SetECBSource_Fixed(.., s x4) with the ECB growing to a 1.5 radius)
    tmp.coll.diamond = tmp.coll.diamond_prev = (Diamond){ .top = r, .bottom = -r, .side_y = 0.0F, .left = -r, .right = r };
    tmp.posture.pos_prev = last;
    tmp.posture.pos = l->pos;
    tmp.situation = SM_AIR;
    env_air(w, &tmp, SM_AIR_PROJECT);
    l->pos = tmp.posture.pos;
    u32 m = tmp.coll.mask_curr, f = 0;
    if (m & SM_COLL_FLOOR) f |= LF_FLOOR;
    if (m & SM_COLL_CEIL) f |= LF_CEIL;
    if (m & SM_COLL_LWALL) f |= LF_LWALL;
    if (m & SM_COLL_RWALL) f |= LF_RWALL;
    if (f & LF_LWALL) l->line = tmp.coll.lwall_line;
    else if (f & LF_RWALL) l->line = tmp.coll.rwall_line;
    return f;
}

static HLink *next_of(HookV *v, s32 i) { return i > 0 ? &v->l[i - 1] : NULL; }   // ItemLink.next (toward the hand)
static HLink *prev_of(HookV *v, s32 i) { return i + 1 < v->n ? &v->l[i + 1] : NULL; }   // ItemLink.prev (toward the tip)

// ref: it_802A40D0 / it_802A3E50 (the middle link's: the floor sound): a link's move against the stage
static s32 link_collide(World *w, Entity *it, s32 i, f32 arg8)
{
    HookV *v = HV(it);
    HLink *l = &v->l[i], *nx = next_of(v, i);
    bool nxa = nx && nx->act;
    Vec3 last = nxa ? nx->cur : l->cur;
    u32 f = link_env(w, it, l, last, arg8);
    Vec3 cur = l->pos;
    if (f & LF_FLOOR) l->floor = 1;
    else l->floor = 0;
    // (mp_island: a moving platform's chain pass is not simulated)
    // floor: the x it came to; a wall pushes a link that sits above its neighbour up by arg8
    if (f & LF_FLOOR) {
        // coll->cur_pos.x = item_link->pos.x: the x the link had before the collision (kept through the call: l->pos was moved)
    } else if ((f & LF_WALL) && nxa && prev_of(v, i) && nx->pos.y < cur.y) {
        cur.y += arg8;
    }
    l->pos = cur;
    l->cur = cur;
    return (s32)(f & (LF_FLOOR | LF_WALL));
}

static void link_move(HLink *l) { l->pos = v3(l->pos.x + l->vel.x, l->pos.y + l->vel.y, l->pos.z + l->vel.z); }

// --- the chain (ref: it_802A44CC .. it_802A6A78) -------------------------------------------------------------------

// it_802A44CC: the link nearest the hand is put arg8 from the anchor, the rest fall behind it
static void chain_trail(World *w, Entity *it, s32 i0, Vec3 anc, f32 arg8)
{
    HookV *v = HV(it);
    Vec3 d;
    HLink *l0 = &v->l[i0];
    dir_len(l0->pos, anc, &d);
    l0->pos = along(anc, d, arg8);
    for (s32 i = i0 + 1; i < v->n; i++) {
        HLink *l1 = &v->l[i];
        l1->vel.y -= v->x3c;
        link_move(l1);
        link_collide(w, it, i, v->x30);
        f32 len = dir_len(l1->pos, l0->pos, &d);
        if (len > v->x30) l1->pos = along(l0->pos, d, v->x30);
        l0 = l1;
    }
}

// it_802A49B0: the same with no gravity and no move
static void chain_trail_still(World *w, Entity *it, s32 i0, Vec3 anc, f32 arg8)
{
    HookV *v = HV(it);
    Vec3 d;
    HLink *l0 = &v->l[i0];
    dir_len(l0->pos, anc, &d);
    l0->pos = along(anc, d, arg8);
    for (s32 i = i0 + 1; i < v->n; i++) {
        HLink *l1 = &v->l[i];
        link_collide(w, it, i, v->x30);
        f32 len = dir_len(l1->pos, l0->pos, &d);
        if (len > v->x30) l1->pos = along(l0->pos, d, v->x30);
        l0 = l1;
    }
}

// it_802A4758: the same without the collision (the pull's chain), the cur follows the position
static void chain_trail_free(Entity *it, s32 i0, Vec3 anc, f32 arg8)
{
    HookV *v = HV(it);
    Vec3 d;
    HLink *l0 = &v->l[i0];
    dir_len(l0->pos, anc, &d);
    l0->pos = along(anc, d, arg8);
    for (s32 i = i0 + 1; i < v->n; i++) {
        HLink *l1 = &v->l[i];
        l1->vel.y -= v->x3c;
        link_move(l1);
        l1->cur = l1->pos;   // it_802A43EC: coll.last = cur, cur = pos
        f32 len = dir_len(l1->pos, l0->pos, &d);
        if (len > v->x30) l1->pos = along(l0->pos, d, v->x30);
        l0 = l1;
    }
}

// the first link (toward the tip) that is in use at or after i (the loops' "while (link_1 != NULL && !link_0->x2C_b0)" walks)
static s32 first_active(HookV *v, s32 i)
{
    while (i + 1 < v->n && !v->l[i].act) i++;
    return i;
}

// ref: it_802A4BFC — extending: the tip flies on its velocity, each link behind it holds within one link's length
// (activating from the hand); 1 a wall stopped it, 3 a ceiling, 4 a floor, 2 the chain is out, 0 on its way
static s32 chain_extend(World *w, Entity *it, Entity *o, Vec3 anc)
{
    HookV *v = HV(it);
    s32 tipi = v->n - 1;
    HLink *tip = &v->l[tipi];
    f32 grav = MV_F(o, 0);
    s32 mid = o->sm.id;
    bool go = (mid == MS_CATCH && grav == (f32)DA(w, o, x88)) || (mid == MS_CATCHDASH && grav == (f32)DA(w, o, x98)) ||
              (mid == LK_MS_AIRCATCH && grav == (f32)DA(w, o, xA8));
    if (go) {
        tip->pos = anc;
        tip->cur = tip->pos;
        tip->act = 1;
    }
    link_move(tip);
    s32 flag = link_collide(w, it, tipi, v->x30);
    s32 i = tipi - 1;
    HLink *l0 = tip;
    Vec3 d;
    while (i >= 0) {
        HLink *l1 = &v->l[i];
        if (l1->act) {
            f32 len = dir_len(l1->pos, l0->pos, &d);
            if (len > v->x30) l1->pos = along(l0->pos, d, v->x30);
            l1->cur = l1->pos;
        } else {
            f32 len = dir_len(anc, l0->pos, &d);
            if (len > v->x30) {
                l1->pos = along(l0->pos, d, v->x30);
                l1->act = 1;
                l1->cur = l1->pos;
            } else {
                l1->pos = anc;
                l1->act = 1;
                l1->cur = l1->pos;
                if (flag & LF_WALL) return 1;
                if (flag & LF_CEIL) return 3;
                if (flag & LF_FLOOR) return 4;
                return 0;
            }
        }
        l0 = l1;
        i--;
    }
    chain_trail(w, it, 0 + 0, anc, v->x30);   // (it_802A44CC from the last link in use)
    return 2;
}

// ref: it_802A5320 — falling short after a bounce: the tip falls and slows, the links behind it follow; 1 against a wall, 2 out
static s32 chain_fall(World *w, Entity *it, Vec3 anc)
{
    HookV *v = HV(it);
    s32 tipi = v->n - 1;
    HLink *cur = &v->l[tipi];
    cur->vel.y -= v->x3c;
    if (cur->vel.x > v->x48) cur->vel.x -= v->x48;
    else if (cur->vel.x < -v->x48) cur->vel.x += v->x48;
    else cur->vel.x = 0.0F;
    link_move(cur);
    s32 wall = link_collide(w, it, tipi, v->x30) & LF_WALL;
    s32 count = 0;
    Vec3 d;
    for (s32 i = tipi - 1; i >= 0; i--) {
        HLink *l1 = &v->l[i];
        if (l1->act) {
            l1->vel.y -= v->x3c;
            link_move(l1);
            if (count == (s32)(v->x2c / 2.0F)) link_collide(w, it, i, v->x30);   // it_802A3E50 (the floor sound)
            else link_collide(w, it, i, v->x30);
            f32 len = dir_len(l1->pos, cur->pos, &d);
            if (len > v->x30) l1->pos = along(cur->pos, d, v->x30);
            l1->cur = l1->pos;
        } else {
            f32 len = dir_len(anc, cur->pos, &d);
            if (len > v->x30) {
                l1->pos = along(cur->pos, d, v->x30);
                l1->act = 1;
                l1->cur = l1->pos;
            } else {
                l1->pos = anc;
                l1->act = 1;
                l1->cur = l1->pos;
                return wall ? 1 : 0;
            }
        }
        cur = l1;
        count++;
    }
    chain_trail(w, it, 0, anc, v->x30);
    return 2;
}

// ref: it_802A5770 — hanging out: the links behind the last one in use fall, the anchor holds the first
static void chain_hang(World *w, Entity *it, Vec3 anc)
{
    HookV *v = HV(it);
    Vec3 d;
    // cur = the link nearest the hand that is in use (the walk from link 0 toward the tip)
    s32 ci = first_active(v, 0);
    HLink *cur = &v->l[ci];
    cur->vel.y -= v->x3c;
    link_move(cur);
    link_collide(w, it, ci, v->x30);
    f32 len = dir_len(cur->pos, anc, &d);
    if (len > v->x30) cur->pos = along(anc, d, v->x30);
    s32 k = 0;
    for (s32 i = ci + 1; i < v->n; i++, k++) {
        HLink *l1 = &v->l[i];
        l1->vel.y -= v->x3c;
        link_move(l1);
        link_collide(w, it, i, v->x30);   // (the middle one: it_802A3E50)
        len = dir_len(l1->pos, cur->pos, &d);
        if (len > v->x30) l1->pos = along(cur->pos, d, v->x30);
        cur = l1;
    }
    if (cur->vel.x > v->x48) cur->vel.x -= v->x48;
    else if (cur->vel.x < -v->x48) cur->vel.x += v->x48;
    else cur->vel.x = 0.0F;
}

// ref: it_802A5E28 / it_802A678C — retracting: the links nearest the hand are taken in while they are within arg8 of the
// anchor, the rest trail; true once the whole chain is in
static bool chain_retract(World *w, Entity *it, Vec3 anc, f32 arg8)
{
    HookV *v = HV(it);
    Vec3 d;
    s32 i = first_active(v, 0);
    f32 len = dir_len(v->l[i].pos, anc, &d);
    while (i + 1 < v->n && arg8 > len) {
        v->l[i].act = 0;
        len = dir_len(v->l[i + 1].pos, anc, &d);
        i++;
    }
    f32 t = len - arg8 > v->x30 ? v->x30 : len - arg8;
    chain_trail(w, it, i, anc, t);
    return i + 1 >= v->n;
}

// ref: it_802A5AE0 — the tip stuck, the chain pulled taut (the Z-air's tether): true once it holds
static s32 chain_taut(World *w, Entity *it, Vec3 anc)
{
    HookV *v = HV(it);
    Vec3 d;
    s32 tipi = v->n - 1;
    HLink *tip = &v->l[tipi];
    (void)tip;   // (a moving stage's line: mpGetSpeed of x1CC)
    HLink *cur = &v->l[tipi];
    for (s32 i = tipi - 1; i >= 0; i--) {
        HLink *l1 = &v->l[i];
        if (l1->act) {
            l1->vel.y -= v->x3c;
            link_move(l1);
            link_collide(w, it, i, v->x30);
            f32 len = dir_len(l1->pos, cur->pos, &d);
            if (len > v->x30) l1->pos = along(cur->pos, d, v->x30);
        } else {
            f32 len = dir_len(anc, cur->pos, &d);
            if (len > v->x30) {
                l1->pos = along(cur->pos, d, v->x30);
                l1->act = 1;
                l1->cur = l1->pos;
            } else {
                return 0;
            }
        }
        cur = l1;
    }
    return 1;
}

// ref: it_802A5FE0 — pulling the fighter to the tip: the anchor is moved along the chain; true when it is all in (the fighter has arrived)
static bool chain_pull(World *w, Entity *it, Vec3 *anc, f32 arg8)
{
    HookV *v = HV(it);
    Vec3 d;
    s32 tipi = v->n - 1;
    Vec3 tip_saved = v->l[tipi].pos;
    s32 i = first_active(v, 0);
    chain_trail(w, it, i, *anc, v->x30);
    v->l[tipi].pos = tip_saved;
    f32 len = dir_len(v->l[i].pos, *anc, &d);
    while (i + 1 < v->n && arg8 > len) {
        v->l[i].act = 0;
        len = dir_len(v->l[i + 1].pos, *anc, &d);
        i++;
    }
    f32 t = len - arg8 > v->x30 ? v->x30 : len - arg8;
    chain_trail_still(w, it, i, *anc, t);
    v->l[tipi].pos = tip_saved;
    HLink *l2 = &v->l[tipi];
    s32 count = 0;
    for (s32 j = tipi - 1; j >= 0 && v->l[j].act; j--) {
        count++;
        HLink *l1 = &v->l[j];
        f32 ln = dir_len(l1->pos, l2->pos, &d);
        if (ln > v->x30) l1->pos = along(l2->pos, d, v->x30);
        l2 = l1;
    }
    f32 ln = dir_len(*anc, l2->pos, &d);
    if (ln > v->x30) *anc = along(l2->pos, d, v->x30);
    return count == 0;
}

// ref: it_802A6474 — the fighter hangs from the tip: the chain between its anchor and the tip (state 8)
static void chain_hold(World *w, Entity *it, Vec3 *anc)
{
    HookV *v = HV(it);
    Vec3 d;
    s32 tipi = v->n - 1;
    Vec3 saved = v->l[tipi].pos;
    s32 ci = first_active(v, 0);
    chain_trail_free(it, ci, *anc, v->x30);
    HLink *cur = &v->l[tipi];
    cur->pos = saved;
    bool retracted = false;
    for (s32 j = tipi - 1; j >= 0 && v->l[j].act; j--) {
        HLink *nx = &v->l[j];
        if (!retracted) {
            f32 len = dir_len(nx->pos, cur->pos, &d);
            if (len > v->x30) nx->pos = along(cur->pos, d, v->x30);
            else retracted = true;
        }
        cur = nx;
    }
    f32 ln = dir_len(*anc, cur->pos, &d);
    if (ln > v->x30) *anc = along(cur->pos, d, v->x30);
    (void)w;
}

// ref: it_802A6A78 (accessory3_cb, in hitlag): the chain keeps its shape. The fighter is frozen and the chain is at rest against him,
// so its constraint pass moves nothing (Dolphin: the tip holds through the Z-air's hitlag); it is not run.

// --- the item's states --------------------------------------------------------------------------------------------

// ref: it_802A2B10 — the chain is gone, the fighter's hold on it too
static void kill(World *w, Entity *it)
{
    Entity *o = owner_of(w, it);
    if (o) FV(o)->hookshot = 0;
    melee_item_destroy(w, it);
}
void melee_hook_destroy(World *w, Entity *o)
{
    Entity *it = item_ref(w, FV(o)->hookshot);
    FV(o)->hookshot = 0;
    if (it) melee_item_destroy(w, it);
}

static void hs_state(World *w, Entity *it, s32 st, bool clear_hits)
{
    melee_item_set_state(w, it, st);
    if (clear_hits) {
        Entity *o = owner_of(w, it);
        if (o) melee_hitbox_clear_all(o);   // ftColl_8007AFF8
    }
}
static void to_extend(World *w, Entity *it, Vec3 vel)   // it_802A78B8
{
    HV(it)->l[HV(it)->n - 1].vel = vel;
    hs_state(w, it, 1, false);
}
static void to_bounce(World *w, Entity *it) { hs_state(w, it, 2, true); }     // it_802A7764
static void to_hang(World *w, Entity *it) { hs_state(w, it, 3, true); }       // it_802A76EC
static void to_retract(World *w, Entity *it) { hs_state(w, it, 4, false); }   // it_802A77DC
static void to_pull(World *w, Entity *it) { hs_state(w, it, 5, true); }       // it_802A7840
static void to_tether(World *w, Entity *it) { hs_state(w, it, 6, false); }    // it_802A793C
static void to_ledge(World *w, Entity *it) { hs_state(w, it, 7, false); }     // it_802A79A0
static void to_hold(World *w, Entity *it)                                    // it_802A7A04
{
    Entity *o = owner_of(w, it);
    hs_state(w, it, 8, false);
    if (o) MV_F(o, 0x0 + 4) = (f32)DA(w, o, xB8);   // fp->mv.lk.specialn.x0.y
}

static bool grapple_collides(World *w, Entity *it, Entity *o, Vec3 pos)   // itGrappleCheckCollision
{
    HookV *v = HV(it);
    Vec3 hp = v->l[v->n - 1].pos;
    Vec2 q;
    if (melee_item_map_segment(w, (Vec2){ pos.x, pos.y }, (Vec2){ hp.x, hp.y }, &q, NULL)) return true;
    return melee_item_map_segment(w, (Vec2){ o->posture.pos.x, o->posture.pos.y }, (Vec2){ hp.x, hp.y }, &q, NULL);
}

static void aircatchhit_enter(World *w, Entity *o);   // ftCo_800C3CC0
static void ledge_end(World *w, Entity *o);            // the tether's arrival (state 7)
#define melee_aircatchhit_enter aircatchhit_enter
#define melee_hook_damagefall(w, o) melee_damagefall_enter((w), (o))   // ftCo_80090780
#define melee_hook_ledge_end(w, o, it) ledge_end((w), (o))

// it_802A7168 / it_802A7384: the links in use have their joints moved to their positions
static void visual(World *w, Entity *it)
{
    HookV *v = HV(it);
    for (s32 i = first_active(v, 0); i < v->n; i++) v->l[i].jpos = v->l[i].pos;
    Entity *o = fighter_ref(w, v->owner);
    if (o) FV(o)->tip = v->l[v->n - 1].jpos, FV(o)->tip_valid = 1;
}

static void cb_state0(World *w, Entity *it)   // fn_802A2E4C
{
    Entity *o = owner_of(w, it);
    if (!o || !in_catch_state(o)) kill(w, it);
}

static void cb_extend(World *w, Entity *it)   // it_802A2EE4
{
    HookV *v = HV(it);
    Entity *o = owner_of(w, it);
    if (!o) return;
    if (!in_catch_state(o) && v->l[v->n - 2 >= 0 ? v->n - 2 : 0].act == 0) {
        melee_hook_destroy(w, o);
        return;
    }
    Vec3 anc = anchor(w, it);
    switch (chain_extend(w, it, o, anc)) {
    case 1:
        if (o->sm.id == LK_MS_AIRCATCH) {
            melee_aircatchhit_enter(w, o);
            to_tether(w, it);
            return;
        }
        v->l[v->n - 1].vel.x *= -HA_F(w, it, HA_BOUNCE);
        to_bounce(w, it);
        H(o)->capture_mask = 0;   // ftCommon_8007E2F4(fp, 0)
        break;
    case 2:
        to_hang(w, it);
        H(o)->capture_mask = 0;
        break;
    default: break;
    }
    visual(w, it);
}

static void cb_bounce(World *w, Entity *it)   // fn_802A3110
{
    HookV *v = HV(it);
    Vec3 anc = anchor(w, it);
    switch (chain_fall(w, it, anc)) {
    case 1: v->l[v->n - 1].vel.x *= -HA_F(w, it, HA_BOUNCE); break;
    case 2: to_hang(w, it); break;
    default: break;
    }
    visual(w, it);
}

static void cb_hang(World *w, Entity *it)   // it_802A3254
{
    Entity *o = owner_of(w, it);
    Vec3 anc = anchor(w, it);
    chain_hang(w, it, anc);
    visual(w, it);
    if (o && !in_catch_state(o)) to_retract(w, it);
}

static void cb_retract(World *w, Entity *it)   // fn_802A33A0
{
    Entity *o = owner_of(w, it);
    Vec3 anc = anchor(w, it);
    if (chain_retract(w, it, anc, HV(it)->x40)) {
        if (o && !in_catch_state(o)) {
            melee_hook_destroy(w, o);
            return;
        }
        melee_item_set_state(w, it, 0);   // itLinkHookshot_Logic20_PickedUp
    }
    visual(w, it);
}

static void cb_pull(World *w, Entity *it)   // it_802A3500: the held fighter is drawn in on the tip
{
    HookV *v = HV(it);
    if (v->done) {
        kill(w, it);
        return;
    }
    Vec3 anc = anchor(w, it);
    if (chain_retract(w, it, anc, v->x44)) {
        v->done = 1;   // the joints are not moved this frame: the tip (and its grabbox) stays where it was
        return;
    }
    visual(w, it);
}

static void cb_tether(World *w, Entity *it)   // it_802A3630: the tip hit a surface (Z-air): the chain goes taut
{
    Entity *o = owner_of(w, it);
    if (!o) return;
    Vec3 anc = anchor(w, it);
    if (grapple_collides(w, it, o, anc)) {
        melee_hook_damagefall(w, o);   // ftCo_80090780
        melee_hook_destroy(w, o);
        return;
    }
    if (chain_taut(w, it, anc)) {
        to_hold(w, it);
        visual(w, it);
        return;
    }
    visual(w, it);
    if (o->situation != SM_AIR) {   // ground_or_air != 1
        to_retract(w, it);
        return;
    }
    if (melee_ext(o)->in.pressed & (1u << 8)) to_ledge(w, it);
}

static void cb_ledge(World *w, Entity *it)   // it_802A3828: the fighter is hauled to the tip
{
    HookV *v = HV(it);
    Entity *o = owner_of(w, it);
    if (!o) return;
    Vec3 anc = anchor(w, it);
    f32 xo = o->posture.pos.x - anc.x, yo = o->posture.pos.y - anc.y;
    if (chain_pull(w, it, &anc, v->x40)) {
        o->posture.pos.x = anc.x + xo;
        o->posture.pos.y = anc.y + yo;
        melee_hook_ledge_end(w, o, it);
        kill(w, it);
        return;
    }
    o->posture.pos.x = anc.x + xo;
    o->posture.pos.y = anc.y + yo;
    melee_ext(o)->coll_cur = o->posture.pos;
    visual(w, it);
    if (o->situation != SM_AIR) to_retract(w, it);
}

static void cb_hold(World *w, Entity *it)   // it_802A39FC: hanging from the tip
{
    HookV *v = HV(it);
    Entity *o = owner_of(w, it);
    if (!o) return;
    Vec3 anc = anchor(w, it);
    Vec3 tip = v->l[v->n - 1].pos;
    Vec2 q;
    bool chk = melee_item_map_segment(w, (Vec2){ anc.x, anc.y }, (Vec2){ tip.x, tip.y }, &q, NULL) ||
               melee_item_map_segment(w, (Vec2){ o->posture.pos.x, o->posture.pos.y }, (Vec2){ tip.x, tip.y }, &q, NULL);
    if (chk) {
        melee_hook_damagefall(w, o);
        melee_hook_destroy(w, o);
        return;
    }
    f32 xo = o->posture.pos.x - anc.x, yo = o->posture.pos.y - anc.y;
    Vec3 pos2 = o->posture.pos;
    chain_hold(w, it, &anc);
    o->posture.pos.x = anc.x + xo;
    o->posture.pos.y = anc.y + yo;
    SELF(o).x += o->posture.pos.x - pos2.x;
    SELF(o).y += o->posture.pos.y - pos2.y;
    melee_ext(o)->coll_cur = o->posture.pos;   // CollData.cur_pos follows cur_pos: the next frame's pos_delta (AirCatchHit_Phys) includes the pull
    visual(w, it);
    if (o->situation != SM_AIR) {
        to_retract(w, it);
        return;
    }
    if (melee_ext(o)->in.pressed & (1u << 8)) {
        to_ledge(w, it);
        return;
    }
    f32 t = MV_F(o, 4);
    MV_F(o, 4) -= 1.0F;
    if (t <= 0.0F) {
        melee_hook_damagefall(w, o);
        melee_hook_destroy(w, o);
    }
}

static void run_cb(World *w, Entity *it)
{
    switch (HV(it)->cb) {
    case 1: cb_state0(w, it); break;
    case 2: cb_extend(w, it); break;
    case 3: cb_bounce(w, it); break;
    case 4: cb_hang(w, it); break;
    case 5: cb_retract(w, it); break;
    case 6: cb_pull(w, it); break;
    case 7: cb_tether(w, it); break;
    case 8: cb_ledge(w, it); break;
    case 9: cb_hold(w, it); break;
    default: break;
    }
}

// ItemStateTable: each state's Phys picks the callback the fighter's accessory runs (Item.x10)
static void ph0(World *w, Entity *it) { (void)w; HV(it)->cb = 1; }
static void ph1(World *w, Entity *it) { (void)w; HV(it)->cb = 2; }
static void ph2(World *w, Entity *it) { (void)w; HV(it)->cb = 3; }
static void ph3(World *w, Entity *it) { (void)w; HV(it)->cb = 4; }
static void ph4(World *w, Entity *it) { (void)w; HV(it)->cb = 5; }
static void ph5(World *w, Entity *it) { (void)w; HV(it)->cb = 6; }
static void ph6(World *w, Entity *it) { (void)w; HV(it)->cb = 7; }
static void ph7(World *w, Entity *it) { (void)w; HV(it)->cb = 8; }
static void ph8(World *w, Entity *it) { (void)w; HV(it)->cb = 9; }
static bool keep_item(World *w, Entity *it) { (void)w, (void)it; return false; }
static const MeleeItemState kHookStates[9] = {
    { NULL, ph0, NULL }, { keep_item, ph1, NULL }, { keep_item, ph2, NULL }, { keep_item, ph3, NULL },
    { keep_item, ph4, NULL }, { keep_item, ph5, NULL }, { keep_item, ph6, NULL }, { keep_item, ph7, NULL },
    { keep_item, ph8, NULL },
};
static const s8 kHookDescs[9] = { -1, -1, -1, -1, -1, -1, -1, -1, -1 };

static void hs_picked_up(World *w, Entity *it) { melee_item_set_state(w, it, 0); }
static void hs_destroyed(World *w, Entity *it)
{
    Entity *o = owner_of(w, it);
    if (o && item_ref(w, FV(o)->hookshot) == it) FV(o)->hookshot = 0;
}
#define HOOK_DEF(k, nm)                                                                                              \
    { .kind = (k), .name = (nm), .states = kHookStates, .nstates = 9, .descs = kHookDescs, .load_states = 9,         \
      .picked_up = hs_picked_up, .destroyed = hs_destroyed, .art_flags = 0 }
const MeleeItemDef kMeleeLinkHookshot = HOOK_DEF(IT_LINK_HSHOT, "link_hshot");
const MeleeItemDef kMeleeCLinkHookshot = HOOK_DEF(IT_CLINK_HSHOT, "clink_hshot");

// ref: it_802A2568 / it_802A2BA4: the chain is made when the grab's or the Z-air's counter reaches the spawn frame; false: none
bool melee_hook_spawn(World *w, Entity *o, Vec3 thumb, s32 kind)
{
    if (!in_catch_state(o)) return false;
    MeleeItemSpawn sp = { kind, o, thumb, FACING(o), -1, false };   // (it_802A2BA4: the kind is ftLk_DatAttrs.xBC)
    Entity *it = melee_item_spawn(w, &sp);
    if (!it) return false;
    HookV *v = HV(it);
    memset(v, 0, sizeof *v);
    bool air = o->sm.id == LK_MS_AIRCATCH;
    f32 s = 1.0F;   // Fighter.x34_scale.y
    f32 f0 = air ? HA_F(w, it, HA_X50) : HA_F(w, it, HA_X4C);
    f32 x10 = HA_F(w, it, HA_X10);
    f32 xc = (f32)be_s32(melee_item_special(w, it) + HA_XC);
    v->x30 = x10 * s;
    v->x34 = HA_F(w, it, HA_X14) * s;
    v->x38 = f0 * (HA_F(w, it, HA_X18) * s);
    v->x3c = HA_F(w, it, HA_X1C) * s;
    v->x40 = f0 * (HA_F(w, it, HA_X20) * s);
    v->x44 = f0 * (HA_F(w, it, HA_X24) * s);
    v->x48 = HA_F(w, it, HA_X28) * s;
    f32 var1;
    if (s > 1.0F) {
        f32 a = xc * v->x30, b = xc * x10, t = HA_F(w, it, HA_X8);
        var1 = t * a + (1.0F - t) * b;   // it_link_lerp
    } else {
        var1 = xc * v->x30;
    }
    v->x2c = (f32)(s32)((var1 * f0) / v->x30);   // Article x2C is an s32: truncated
    s32 n = 0;
    while ((f32)n < v->x2c && n < MAX_LINKS) n++;
    v->n = n;
    for (s32 i = 0; i < n; i++) v->l[i].line = -1;
    v->owner = ref_of(w, o);
    FV(o)->hookshot = ref_of(w, it);
    melee_item_attach(w, it, o, melee_part_joint(w, o, PART_RTHUMBNB));
    melee_item_set_state(w, it, 0);
    return true;
}

// the tip: fp->parts[139].joint (bone 139 of the fighter's hitboxes and grabs)
bool melee_hook_tip(const World *w, const Entity *o, Vec3 off, Vec3 *out)
{
    (void)off;
    const LinkVars *lv = FV((Entity *)o);
    s32 h = lv->hookshot;
    const Entity *it = h ? world_entity((World *)w, h - 1) : NULL;
    if (it && it->kind == SM_KIND_ARTICLE && HVC(it)->n > 0) {
        *out = HVC(it)->l[HVC(it)->n - 1].jpos;
        return true;
    }
    if (!lv->tip_valid) return false;
    *out = lv->tip;   // the chain is gone, its tip joint was freed but parts[139] still points at it
    return true;
}

// The chain's link models for display (it_802A7168 / it_802A7384 / it_802A6F80): each link in use from the hand to the tip with the
// matrix the game gives its joint (z along the chain, toward the tip), the tip last, its own model (kinds[k]: 0 the odd links'
// model, 1 the even links', 2 the tip's). Idle (before the chain goes out) none. Returns the count.
s32 melee_hook_view(const World *w, const Entity *it, MeleeMtx *out, u8 *kinds, s32 max)
{
    const HookV *v = HVC(it);
    Entity *o = fighter_ref((World *)w, v->owner);
    if (!o || v->n <= 0 || !v->l[v->n - 1].act) return 0;
    Vec3 anc = anchor((World *)w, (Entity *)it);
    s32 first = 0;
    while (first < v->n - 1 && !v->l[first].act) first++;
    s32 k = 0;
    for (s32 i = first; i < v->n && k < max; i++) {
        const HLink *l = &v->l[i];
        Vec3 nx = i > first && v->l[i - 1].act ? v->l[i - 1].jpos : anc;
        Vec3 d;
        if (i + 1 < v->n) {
            Vec3 pv = v->l[i + 1].jpos;
            d = v3(pv.x - nx.x, pv.y - nx.y, pv.z - nx.z);
        } else {
            d = v3(FACING(o) > 0.0F ? 1.0F : -1.0F, 0.0F, 0.0F);   // the tip points the way the fighter faces
        }
        f32 dl = melee_sqrtf(d.x * d.x + d.y * d.y + d.z * d.z);
        if (dl > 0.0F) d = v3(d.x / dl, d.y / dl, d.z / dl);
        Vec3 u = d.y > 0.9999F ? v3(-1.0F, 0.0F, 0.0F) : d.y < -0.9999F ? v3(1.0F, 0.0F, 0.0F) : v3(0.0F, 1.0F, 0.0F);
        Vec3 x = v3(u.y * d.z - u.z * d.y, u.z * d.x - u.x * d.z, u.x * d.y - u.y * d.x);   // u x d
        f32 xl = melee_sqrtf(x.x * x.x + x.y * x.y + x.z * x.z);
        if (xl > 0.0F) x = v3(x.x / xl, x.y / xl, x.z / xl);
        Vec3 y = v3(d.y * x.z - d.z * x.y, d.z * x.x - d.x * x.z, d.x * x.y - d.y * x.x);   // d x x
        f32 yl = melee_sqrtf(y.x * y.x + y.y * y.y + y.z * y.z);
        if (yl > 0.0F) y = v3(y.x / yl, y.y / yl, y.z / yl);
        MeleeMtx *m = &out[k];
        const Vec3 cols[3] = { x, y, d };
        for (int c = 0; c < 3; c++) {
            m->m[0][c] = cols[c].x;
            m->m[1][c] = cols[c].y;
            m->m[2][c] = cols[c].z;
        }
        m->m[0][3] = l->jpos.x;
        m->m[1][3] = l->jpos.y;
        m->m[2][3] = l->jpos.z;
        kinds[k++] = i == v->n - 1 ? 2 : (i % 2 ? 0 : 1);
    }
    return k;
}

// ref: it_802A7AF0 / it_802A7B34 (accessory2_cb / accessory3_cb): the item's callback, or in hitlag the chain keeping its shape
void melee_hook_accessory(World *w, Entity *o, bool in_hitlag)
{
    Entity *it = item_ref(w, FV(o)->hookshot);
    if (!it) return;
    if (in_hitlag) return;
    o->pose.bone[0].t = o->posture.pos;   // procMap set the JObj's translation (cur_pos) before the accessory: the thumb is where he is now
    run_cb(w, it);
    o->pose.bone[0].t = o->posture.pos;   // HSD_JObjSetTranslate(gobj->hsd_obj, &cur_pos) after accessory2_cb
}

bool melee_hook_pull_done(World *w, Entity *o)   // ftCo_CatchPull_Anim: no hookshot, or its retraction finished
{
    Entity *it = item_ref(w, FV(o)->hookshot);
    return !it || HV(it)->done != 0;
}

// ref: fn_800D8EC8 / fn_800D9228 (Catch / CatchDash anim): the counters spawn the chain and send it out; true: the state was left
bool melee_hook_catch_anim(World *w, Entity *o)
{
    bool dash = o->sm.id == MS_CATCHDASH;
    MV_F(o, 0) += 1.0F;
    f32 grav = MV_F(o, 0);
    s32 c_spawn = dash ? (s32)(u32)DA(w, o, x94_v) : DA(w, o, x84);
    s32 c_go = dash ? DA(w, o, x98) : DA(w, o, x88);
    s32 c_pull = dash ? (s32)(u32)DA(w, o, x9C_v) : DA(w, o, x8C);
    s32 c_end = dash ? (s32)(u32)DA(w, o, xA0_v) : DA(w, o, x90);
    if (grav == (f32)c_spawn) {
        Vec3 thumb = part_point(w, o, PART_RTHUMBNB);
        if (!melee_hook_spawn(w, o, thumb, DA(w, o, xBC))) {
            melee_wait_enter(w, o, 0.0F);
            return true;
        }
    } else if (grav > (f32)c_spawn && grav <= (f32)c_end) {
        Entity *it = item_ref(w, FV(o)->hookshot);
        if (!it) return false;
        if (grav == (f32)c_go) {
            Vec3 thumb = melee_joint_point(w, o, melee_part_joint(w, o, PART_RTHUMBNB), v3(0.0F, 0.0F, 0.0F));
            f32 x = thumb.x + 8.0F * FACING(o) * 1.0F;
            Vec2 q;
            if (melee_item_map_segment(w, (Vec2){ o->posture.pos.x, thumb.y }, (Vec2){ x, thumb.y }, &q, NULL)) {
                melee_hook_destroy(w, o);
                melee_wait_enter(w, o, 0.0F);
                return true;
            }
            to_extend(w, it, v3(HV(it)->x38 * FACING(o), 0.0F, 0.0F));
        } else if (grav == (f32)c_pull) {
            to_retract(w, it);
        } else if (grav == (f32)c_end) {
            melee_hook_destroy(w, o);
        }
    }
    return false;
}

// --- the Z-air (ref: ftCo_AirCatch.c) and the grab's pull -------------------------------------------------------------

// ref: ftCo_CatchPull.c:fn_800D9CE8 (Link, Young Link): the chain draws the held fighter in; the tip is the grab joint
s32 melee_hook_catch_pull(World *w, Entity *o)
{
    Entity *it = item_ref(w, FV(o)->hookshot);
    if (!it) return -1;
    to_pull(w, it);
    return LK_GRAB_TIP;
}

bool melee_hook_virtual_joint(const World *w, const Entity *o, s32 joint, Vec3 *pos)
{
    return joint == LK_GRAB_TIP && melee_hook_tip(w, o, v3(0.0F, 0.0F, 0.0F), pos);
}

void melee_hook_on_ground_motion(World *w, Entity *o)
{
    (void)w;
    FV(o)->used_tether = 0;   // Fighter_ChangeMotionState on the ground
}

// ref: ftCo_800C3CC0 (the tip stuck: the fighter hangs in AirCatchHit while the chain goes taut)
static void aircatchhit_enter(World *w, Entity *o)
{
    melee_change_motion(w, o, LK_MS_AIRCATCHHIT, MF_KEEP_FASTFALL, 0.0F, 1.0F, 0.0F);
    f32 drift = ATTR(w, o, air_drift_max);
    if (SELF(o).x < -drift) SELF(o).x = -drift;
    else if (SELF(o).x > drift) SELF(o).x = drift;
    MV_I(o, 0x0) = 20;
    MV_I(o, 0x4) = 0;
    if (o->situation == SM_GROUND) melee_to_air(o);
}

// ref: ftCo_800C3BE8 / ftCo_800C3B10: L or R with A in the air, with no chain and no item in hand, once per airtime
bool melee_hook_zair_gate(World *w, Entity *o)
{
    LinkVars *v = FV(o);
    if (v->used_tether) return false;
    if (v->hookshot) return false;   // accessory2_cb / death1_cb / accessory3_cb are set while the chain exists
    if (melee_held_item(w, o)) return false;
    if (!((melee_ext(o)->in.held[0] & (1u << 31)) && (melee_ext(o)->in.pressed & (1u << 8)))) return false;
    if (o->situation == SM_AIR) {
        MV_F(o, 0x0) = 0.0F;
        SACC(o) = v3(0.0F, 0.0F, 0.0F);
        melee_change_motion(w, o, LK_MS_AIRCATCH, MF_NONE, 0.0F, 1.0F, 0.0F);
        H(o)->capture_mask = 0x1FF;   // ftCommon_8007E2F4
    }
    v->used_tether = 1;
    return true;
}

static void fallspecial_exit(World *w, Entity *o)   // ftCo_800968C8
{
    melee_fallspecial_enter(w, o, 1, 0, true, 1.0F, melee_action_length(w, melee_char(w, o), 35));
}

void melee_hook_aircatch_anim(World *w, Entity *o)
{
    MV_F(o, 0x0) += 1.0F;
    f32 grav = MV_F(o, 0x0);
    if (grav == (f32)DA(w, o, xA4)) {
        Vec3 thumb = part_point(w, o, PART_RTHUMBNB);
        if (!melee_hook_spawn(w, o, thumb, DA(w, o, xBC))) fallspecial_exit(w, o);
    } else if (grav > (f32)DA(w, o, xA4) && grav <= (f32)DA(w, o, xB0)) {
        Entity *it = item_ref(w, FV(o)->hookshot);
        if (it) {
            if (grav == (f32)DA(w, o, xA8)) {
                Vec3 thumb = part_point(w, o, PART_RTHUMBNB);
                f32 x = thumb.x + 8.0F * FACING(o) * 1.0F;
                Vec2 q;
                if (melee_item_map_segment(w, (Vec2){ o->posture.pos.x, thumb.y }, (Vec2){ x, thumb.y }, &q, NULL)) {
                    melee_hook_destroy(w, o);
                    fallspecial_exit(w, o);
                    return;
                }
                to_extend(w, it, v3(HV(it)->x38 * FACING(o) + melee_ext(o)->pos_delta.x, 0.0F, 0.0F));
            } else if (grav == (f32)DA(w, o, xAC)) {
                to_retract(w, it);
            } else if (grav == (f32)DA(w, o, xB0)) {
                melee_hook_destroy(w, o);
            }
        }
    }
    if (!melee_anim_remaining(o)) fallspecial_exit(w, o);
}

void melee_hook_aircatch_phys(World *w, Entity *o)
{
    melee_check_fall_fast(w, o);
    if (o->fighter.fastfall) SELF(o).y = -ATTR(w, o, fast_fall_velocity);
    else if (MV_F(o, 0x0) < 20.0F && melee_ext(o)->pos_delta.y < 0.0F)
        melee_fall_step(o, ATTR(w, o, gravity) * 0.2F, ATTR(w, o, terminal_velocity));
    else
        melee_fall_step(o, ATTR(w, o, gravity), ATTR(w, o, terminal_velocity));
    melee_drift(w, o);
}

void melee_hook_aircatch_coll(World *w, Entity *o)
{
    if (!melee_env_air(w, o, 0, true)) return;   // ft_80081D0C
    melee_landing_enter_msid(w, o, MS_LANDING, false, MF_NONE, 0.0F, 1.0F);
}

void melee_hook_aircatchhit_phys(World *w, Entity *o)
{
    SELF(o) = melee_ext(o)->pos_delta;
    melee_fall_step(o, ATTR(w, o, gravity), ATTR(w, o, terminal_velocity));
}

void melee_hook_aircatchhit_coll(World *w, Entity *o)
{
    if (!melee_env_air(w, o, 0, true)) return;   // ftCo_AirCatchHit_Coll: mpColl_800471F8 (no ledges)
    if (SELF(o).y > -CD(w, x310)) melee_wait_enter(w, o, 0.0F);
    else melee_landing_enter(w, o);
}

// the tether's arrival at the tip (it_802A3828): a ledge within reach is caught, else the fighter jumps off the stage's lip
static void ledge_end(World *w, Entity *o)
{
    if (melee_env_ledge_snap(w, o, 5.0F, 5.0F) && !melee_cliff_ledge_taken(w, o)) {
        SELF(o).x = SELF(o).y = 0.0F;
        melee_cliff_catch_enter(w, o);
        return;
    }
    SELF(o).x = 0.0F;
    // ftCo_8009B390: CliffJump2 from here (not Quick1: Slow2), the vertical speed scaled by xB4
    melee_change_motion(w, o, MS_CLIFFJUMPSLOW2, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, o);
    MV_I(o, MV_CLIFFJUMP_STARTED) = 0;
    SELF(o).y = ATTR(w, o, ledge_jump_vertical_velocity) * DA(w, o, xB4);
}

