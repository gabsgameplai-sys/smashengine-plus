// sm_hit.c — the shared hit layer (sm_hit.h).
#include <stdlib.h>
#include "sm_hit.h"

#include <string.h>

#include "sm_sim.h"

// --- matrices -------------------------------------------------------------------------------

Vec3 mat43_apply(const Mat43 *m, Vec3 p)
{
    const f32(*a)[3] = m->m;
    Vec3 r;
    r.x = ((a[0][0] * p.x) + (a[1][0] * p.y) + (a[2][0] * p.z)) + a[3][0];
    r.y = ((a[0][1] * p.x) + (a[1][1] * p.y) + (a[2][1] * p.z)) + a[3][1];
    r.z = ((a[0][2] * p.x) + (a[1][2] * p.y) + (a[2][2] * p.z)) + a[3][2];
    return r;
}

void mat43_mul(Mat43 *out, const Mat43 *parent, const Mat43 *child)
{
    const f32(*l)[3] = parent->m, (*r)[3] = child->m;
    f32(*d)[3] = out->m;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) d[i][j] = (l[0][j] * r[i][0]) + (l[1][j] * r[i][1]) + (l[2][j] * r[i][2]);
    for (int j = 0; j < 3; j++) d[3][j] = ((l[0][j] * r[3][0]) + (l[1][j] * r[3][1]) + (l[2][j] * r[3][2])) + l[3][j];
}

bool mat43_invert(Mat43 *out, const Mat43 *m)
{
    const f32(*s)[3] = m->m;
    f32(*d)[3] = out->m;
    d[0][0] = (s[1][1] * s[2][2]) - (s[1][2] * s[2][1]);
    d[1][0] = (s[1][0] * s[2][2]) - (s[1][2] * s[2][0]);
    d[2][0] = (s[1][0] * s[2][1]) - (s[1][1] * s[2][0]);
    d[3][0] = (s[3][0] * d[0][0]) - (s[3][1] * d[1][0]) + (s[3][2] * d[2][0]);
    d[0][1] = (s[0][1] * s[2][2]) - (s[0][2] * s[2][1]);
    d[1][1] = (s[0][0] * s[2][2]) - (s[0][2] * s[2][0]);
    d[2][1] = (s[0][0] * s[2][1]) - (s[0][1] * s[2][0]);
    d[3][1] = (s[3][0] * d[0][1]) - (s[3][1] * d[1][1]) + (s[3][2] * d[2][1]);
    d[0][2] = (s[0][1] * s[1][2]) - (s[0][2] * s[1][1]);
    d[1][2] = (s[0][0] * s[1][2]) - (s[0][2] * s[1][0]);
    d[2][2] = (s[0][0] * s[1][1]) - (s[0][1] * s[1][0]);
    d[3][2] = (s[3][0] * d[0][2]) - (s[3][1] * d[1][2]) + (s[3][2] * d[2][2]);
    f32 det = (s[0][0] * d[0][0]) - (s[0][1] * d[1][0]) + (s[0][2] * d[2][0]);
    d[1][0] = -d[1][0];
    d[3][0] = -d[3][0];
    d[0][1] = -d[0][1];
    d[2][1] = -d[2][1];
    d[1][2] = -d[1][2];
    d[3][2] = -d[3][2];
    if (det == 0.0F) return false;
    f32 k = 1.0F / det;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 3; j++) d[i][j] *= k;
    return true;
}

Vec3 mat43_row_scale(const Mat43 *m)
{
    const f32(*a)[3] = m->m;
    return v3(sm_sqrtf((a[0][0] * a[0][0]) + (a[0][1] * a[0][1]) + (a[0][2] * a[0][2])),
              sm_sqrtf((a[1][0] * a[1][0]) + (a[1][1] * a[1][1]) + (a[1][2] * a[1][2])),
              sm_sqrtf((a[2][0] * a[2][0]) + (a[2][1] * a[2][1]) + (a[2][2] * a[2][2])));
}

// --- the log ------------------------------------------------------------------------------------

HitEvent *hitlog_add(World *w, u8 kind, s8 attacker, s8 victim)
{
    HitLog *l = &w->hitlog;
    if (l->n >= SM_HIT_EVENTS) {
        l->overflow = 1;
        return NULL;
    }
    HitEvent *e = &l->ev[l->n++];
    memset(e, 0, sizeof *e);
    e->kind = kind;
    e->attacker = attacker;
    e->victim = victim;
    e->owner = (s8)article_credit(w, attacker);
    e->xg = -1;
    e->hitbox = e->other = -1;
    e->hitlag = e->hitlag_attacker = e->hitstun = -1;
    return e;
}

// --- hitboxes ----------------------------------------------------------------------------------

void hitbox_clear_records(Hitbox *hb)
{
    for (int i = 0; i < SM_HIT_RECORDS; i++) {
        hb->rec[i].victim = -1;
        hb->rec[i].flags = 0;
        hb->rec[i].clank_group = 0;
        hb->rec[i].rehit = 0;
    }
}

bool hitbox_activate(Hits *h, u32 id, u8 group)
{
    Hitbox *hb = &h->hb[id];
    if (hb->state != SM_HB_OFF && hb->group == group) return false;
    hb->group = group;
    hb->state = SM_HB_NEW;
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        if (i != id && h->hb[i].state != SM_HB_OFF && h->hb[i].group == group) {
            memcpy(hb->rec, h->hb[i].rec, sizeof hb->rec);
            return true;
        }
    }
    hitbox_clear_records(hb);
    return true;
}

void hitbox_refresh(Hitbox *hb)
{
    hb->state = SM_HB_NEW;
    hitbox_clear_records(hb);
}

void hitbox_clear_all(Hits *h)
{
    for (int i = 0; i < SM_HITBOXES; i++) h->hb[i].state = SM_HB_OFF;
}

const HitRecord *hitbox_record(const Hitbox *hb, s8 victim)
{
    for (int i = 0; i < SM_HIT_RECORDS; i++)
        if (hb->rec[i].victim == victim) return &hb->rec[i];
    return NULL;
}

bool hitbox_may_hit(const Hitbox *hb, s8 victim)
{
    const HitRecord *r = hitbox_record(hb, victim);
    return !r || r->flags == 0;
}

void hitbox_record_group(Hits *h, u8 group, s8 victim, u8 flag, u8 clank_group, u32 nrec)
{
    if (nrec > SM_HIT_RECORDS) nrec = SM_HIT_RECORDS;
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        Hitbox *hb = &h->hb[i];
        if (hb->state == SM_HB_OFF || hb->group != group) continue;
        u32 j;
        for (j = 0; j < nrec; j++)
            if (hb->rec[j].victim == victim) break;
        if (j == nrec) {
            for (j = 0; j < nrec; j++)
                if (hb->rec[j].victim < 0) break;
            if (j == nrec) j = 0;   // full: the first slot is reused (ref: ssb64 ftMainSetHitInteractStats)
            hb->rec[j].victim = victim;
        }
        hb->rec[j].flags |= flag;
        if (flag & SM_REC_CLANK) hb->rec[j].clank_group = clank_group;
        if (hb->rehit) hb->rec[j].rehit = hb->rehit;
    }
}

void hitbox_tick_records(Hits *h)
{
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        Hitbox *hb = &h->hb[i];
        if (hb->state == SM_HB_OFF || !hb->rehit) continue;
        for (int j = 0; j < SM_HIT_RECORDS; j++) {
            HitRecord *r = &hb->rec[j];
            if (r->victim < 0 || !r->rehit) continue;
            if (--r->rehit == 0) { r->victim = -1; r->flags = 0; r->clank_group = 0; }
        }
    }
}

// --- geometry -----------------------------------------------------------------------------------

// Cohen-Sutherland outcodes in x/y, and in z (ref: gmcollision.c func_ovl2_800EE24C / 800EE2C0).
static u32 outcode_xy(Vec3 p, Vec3 c)
{
    u32 f = 0;
    if (p.x < -c.x) f |= 1;
    if (p.x > c.x) f |= 2;
    if (p.y < -c.y) f |= 4;
    if (p.y > c.y) f |= 8;
    return f;
}

static u32 outcode_z(Vec3 p, Vec3 c)
{
    u32 f = 0;
    if (p.z < -c.z) f |= 1;
    if (p.z > c.z) f |= 2;
    return f;
}

bool hit_test_box(const Mat43 *inv, Vec3 sc, Vec3 pos, Vec3 pos_prev, bool swept, f32 radius, Vec3 offset, Vec3 half)
{
    Vec3 c = v3(half.x + (radius / sc.x), half.y + (radius / sc.y), half.z + (radius / sc.z));
    if (!swept) {
        Vec3 p = v3_sub(inv ? mat43_apply(inv, pos) : pos, offset);
        return (-c.x <= p.x) && (p.x <= c.x) && (-c.y <= p.y) && (p.y <= c.y) && (-c.z <= p.z) && (p.z <= c.z);
    }
    Vec3 a = v3_sub(inv ? mat43_apply(inv, pos) : pos, offset);
    Vec3 b = v3_sub(inv ? mat43_apply(inv, pos_prev) : pos_prev, offset);
    f32 dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z;
    u32 fa = outcode_xy(a, c), fb = outcode_xy(b, c);
    // Each pass clips one end to a crossed x or y face; a clip moves the end onto that face, so the
    // bit it clipped for clears and the loop ends within four passes per end.
    for (int guard = 0; (fa || fb) && guard < 16; guard++) {
        if (fa & fb) return false;
        u32 f = fa ? fa : fb;
        Vec3 q;
        if (f & 1) { q.x = -c.x; q.y = (((q.x - a.x) / dx) * dy) + a.y; q.z = (((q.x - a.x) / dx) * dz) + a.z; }
        else if (f & 2) { q.x = c.x; q.y = (((q.x - a.x) / dx) * dy) + a.y; q.z = (((q.x - a.x) / dx) * dz) + a.z; }
        else if (f & 4) { q.y = -c.y; q.x = (((q.y - a.y) / dy) * dx) + a.x; q.z = (((q.y - a.y) / dy) * dz) + a.z; }
        else { q.y = c.y; q.x = (((q.y - a.y) / dy) * dx) + a.x; q.z = (((q.y - a.y) / dy) * dz) + a.z; }
        if (f == fa) { a = q; fa = outcode_xy(a, c); }
        else { b = q; fb = outcode_xy(b, c); }
    }
    if (fa || fb) return false;
    return (outcode_z(a, c) & outcode_z(b, c)) == 0;
}

bool hit_test_ellipsoid(const Mat43 *inv, Vec3 sc, Vec3 pos, Vec3 pos_prev, bool swept, f32 radius, Vec3 offset,
                        Vec3 size)
{
    Vec3 c = v3(size.x + (radius / sc.x), size.y + (radius / sc.y), size.z + (radius / sc.z));
    Vec3 a = v3_sub(mat43_apply(inv, pos), offset);
    a = v3(a.x / c.x, a.y / c.y, a.z / c.z);
    if (!swept || ((pos.x == pos_prev.x) && (pos.y == pos_prev.y) && (pos.z == pos_prev.z)))
        return sm_sqrtf((a.x * a.x) + (a.y * a.y) + (a.z * a.z)) <= 1.0F;
    Vec3 b = v3_sub(mat43_apply(inv, pos_prev), offset);
    b = v3(b.x / c.x, b.y / c.y, b.z / c.z);
    Vec3 d = v3_sub(a, b);   // from prev to curr
    f32 dd = (d.x * d.x) + (d.y * d.y) + (d.z * d.z);
    if (dd == 0.0F) return sm_sqrtf((a.x * a.x) + (a.y * a.y) + (a.z * a.z)) <= 1.0F;
    // Solve |b + t d|^2 = 1 (ref: gmCollisionTestSphere): a hit if a root lies in [0, 1], or the
    // roots straddle the segment (it starts and ends inside).
    f32 bd = (d.x * b.x) + (d.y * b.y) + (d.z * b.z);
    f32 cc = dd * (((b.x * b.x) + (b.y * b.y) + (b.z * b.z)) - 1.0F);
    f32 disc = (bd * bd) - cc;
    if ((bd * bd) < cc) return false;
    if (disc == 0.0F) {
        f32 t = -bd / dd;
        return (t >= 0.0F) && (t <= 1.0F);
    }
    f32 t0 = (sm_sqrtf(disc) + -bd) / dd, t1 = (-bd - sm_sqrtf(disc)) / dd;
    return ((t0 >= 0.0F) && (t0 <= 1.0F)) || ((t1 >= 0.0F) && (t1 <= 1.0F)) || ((t0 * t1) < 0.0F);
}

static f32 dot3(Vec3 a, Vec3 b) { return (a.x * b.x) + (a.y * b.y) + (a.z * b.z); }
static f32 clamp01(f32 t) { return t < 0.0F ? 0.0F : (t > 1.0F ? 1.0F : t); }

f32 hit_capsule_dist2(Vec3 a0, Vec3 a1, Vec3 b0, Vec3 b1)
{
    // Closest points of two segments (Ericson, Real-Time Collision Detection 5.1.9).
    Vec3 d1 = v3_sub(a1, a0), d2 = v3_sub(b1, b0), r = v3_sub(a0, b0);
    f32 a = dot3(d1, d1), e = dot3(d2, d2), f = dot3(d2, r);
    f32 s, t;
    if (a == 0.0F && e == 0.0F) s = t = 0.0F;
    else if (a == 0.0F) { s = 0.0F; t = clamp01(f / e); }
    else {
        f32 c = dot3(d1, r);
        if (e == 0.0F) { t = 0.0F; s = clamp01(-c / a); }
        else {
            f32 b = dot3(d1, d2), den = (a * e) - (b * b);
            s = den != 0.0F ? clamp01(((b * f) - (c * e)) / den) : 0.0F;
            t = ((b * s) + f) / e;
            if (t < 0.0F) { t = 0.0F; s = clamp01(-c / a); }
            else if (t > 1.0F) { t = 1.0F; s = clamp01((b - c) / a); }
        }
    }
    Vec3 p = v3(a0.x + d1.x * s, a0.y + d1.y * s, a0.z + d1.z * s);
    Vec3 q = v3(b0.x + d2.x * t, b0.y + d2.y * t, b0.z + d2.z * t);
    Vec3 dv = v3_sub(p, q);
    return dot3(dv, dv);
}

bool hit_test_capsules(Vec3 a0, Vec3 a1, f32 ra, Vec3 b0, Vec3 b1, f32 rb)
{
    f32 rr = ra + rb;
    return hit_capsule_dist2(a0, a1, b0, b1) <= rr * rr;
}

// --- detection ----------------------------------------------------------------------------------

void hit_default_on_shield(World *w, Entity *atk, u32 hb, Entity *vic, u32 nrec)
{
    s8 v = (s8)entity_index(w, vic);
    Hitbox *h = &atk->hit.hb[hb];
    hitbox_record_group(&atk->hit, h->group, v, SM_REC_SHIELD, 0, nrec);
    HitEvent *ev = hitlog_add(w, SM_HEV_SHIELD, (s8)entity_index(w, atk), v);
    if (ev) {
        ev->hitbox = (s8)hb;
        ev->damage = h->damage;
    }
}

void hit_default_on_hurt(World *w, Entity *atk, u32 hb, Entity *vic, u32 hurt, u32 nrec)
{
    s8 v = (s8)entity_index(w, vic);
    Hitbox *h = &atk->hit.hb[hb];
    hitbox_record_group(&atk->hit, h->group, v, SM_REC_HURT, 0, nrec);
    HitEvent *ev = hitlog_add(w, SM_HEV_HIT, (s8)entity_index(w, atk), v);
    if (ev) {
        ev->hitbox = (s8)hb;
        ev->other = (s8)hurt;
        ev->damage = h->damage;
    }
}

static bool applies_default(const Hitbox *hb, const Entity *vic)
{
    return (vic->situation == SM_GROUND) ? (hb->flags & SM_HBF_GROUND) != 0 : (hb->flags & SM_HBF_AIR) != 0;
}

// Candidates: active non-grab hitboxes of `a` that apply to `b` and have no record for it.
static u32 candidates(World *w, const Entity *a, const Entity *b, const HitDetect *d)
{
    u32 mask = 0;
    s8 bi = (s8)entity_index(w, b);
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        const Hitbox *hb = &a->hit.hb[i];
        if (hb->state == SM_HB_OFF || hb->state == SM_HB_NEW || (hb->flags & SM_HBF_GRAB)) continue;
        if (!(d->hitbox_applies ? d->hitbox_applies(w, a, hb, b) : applies_default(hb, b))) continue;
        if (!hitbox_may_hit(hb, bi)) continue;
        mask |= 1u << i;
    }
    return mask;
}

bool hit_other_body_object(World *w, const Entity *obj, const Entity *vic)
{
    if ((obj->kind != SM_KIND_ARTICLE && obj->kind != SM_KIND_ITEM) || vic->kind != SM_KIND_FIGHTER || vic->fighter.port < 0 ||
        vic->fighter.port >= SM_MAX_PORTS || w->players[vic->fighter.port].n < 2)
        return false;
    // (its owner's game's own rule doesn't know the body across the line, another game's entity or its own game's other side: a dropped
    // banana slipped the player's twin waking on it)
    const Entity *of = obj;
    for (s32 k = 0; k < 4 && of && (of->kind == SM_KIND_ARTICLE || of->kind == SM_KIND_ITEM); k++) of = article_owner(w, of);
    // (a body asleep, or one on the other side: a partner in play beside its leader, the Ice Climbers' Nana or Luma, is its game's own
    // business, its items that hit their owner hitting the partner too)
    return of && of != vic && (of->kind == SM_KIND_DORMANT || (of->kind == SM_KIND_FIGHTER && of->side != vic->side)) &&
           of->fighter.port == vic->fighter.port;
}

void hit_detect_victim(World *w, Entity *vic, const HitDetect *d)
{
    s32 vi = entity_index(w, vic);
    bool later = false;   // an earlier entity in list order than vic (clank_later_only)
    if (w->xhits.n) xg_detect_deferred(w, vic);   // hits kept by a same-frame grab across games (sm_xhit.h)
    for (s32 ai = 0; ai < w->nentities; ai++) {
        Entity *atk = &w->entities[ai];
        if (ai == vi) { later = true; continue; }
        if (!entity_live(atk)) continue;
        // Bodies of one player never hit each other (ARCHITECTURE §2.9; Melee's own check is
        // ftLib_IsSamePlayer): a game's partners and forms, and the double-fruit testbed's copies.
        if (atk->kind == SM_KIND_FIGHTER && vic->kind == SM_KIND_FIGHTER && atk->fighter.port == vic->fighter.port &&
            atk->fighter.port >= 0 && atk->fighter.port < SM_MAX_PORTS && w->players[vic->fighter.port].n > 1)
            continue;
        // ... nor do a player's articles and items hit its other bodies (research/crossgame.md §18.16)
        if (hit_other_body_object(w, atk, vic)) continue;
        // Two games' fighters (or one game's under the loopback rule) meet through the boundary
        // (sm_xhit.h); anything else of two games doesn't interact yet.
        if (xg_crossing(w, atk, vic)) {
            xg_detect_pair(w, atk, vic, d, later);
            continue;
        }
        if (xg_refused(w, atk, vic)) continue;
        if (d->can_target && !d->can_target(w, atk, vic)) continue;
        u32 cand = candidates(w, atk, vic, d);
        if (!cand) continue;

        // Clanks: the attacker's candidates against the victim's own candidates for the attacker.
        if (d->clank && d->test_clank && d->on_clank && (!d->clank_later_only || later) &&
            (!d->clank_grounded_only || (atk->situation == SM_GROUND && vic->situation == SM_GROUND)) &&
            (!d->can_target || d->can_target(w, vic, atk))) {
            u32 own = candidates(w, vic, atk, d);
            for (u32 i = 0; own && i < SM_HITBOXES; i++) {
                if (!(cand & (1u << i))) continue;
                for (u32 j = 0; j < SM_HITBOXES; j++) {
                    if (!(own & (1u << j))) continue;
                    if (!d->test_clank(w, atk, &atk->hit.hb[i], vic, &vic->hit.hb[j])) continue;
                    d->on_clank(w, atk, i, vic, j);
                    // A stopped hitbox is out for this pair, with its whole group: the records say so.
                    own &= candidates(w, vic, atk, d);
                    cand &= candidates(w, atk, vic, d);
                    if (!(cand & (1u << i))) break;
                }
            }
        }
        if (d->in_range)
            for (u32 i = 0; i < SM_HITBOXES; i++)
                if ((cand & (1u << i)) && !d->in_range(w, atk, &atk->hit.hb[i], vic)) cand &= ~(1u << i);
        if (!cand) continue;

        if (d->shield_up ? d->shield_up(w, vic) : vic->hit.shield.active) {
            for (u32 i = 0; i < SM_HITBOXES; i++) {
                if (!(cand & (1u << i))) continue;
                if (!hitbox_may_hit(&atk->hit.hb[i], (s8)vi)) continue;   // its group was stopped already
                if (!d->test_shield || !d->test_shield(w, atk, &atk->hit.hb[i], vic)) continue;
                if (d->on_shield) d->on_shield(w, atk, i, vic);
                else hit_default_on_shield(w, atk, i, vic, d->records);
            }
            cand &= candidates(w, atk, vic, d);
        }
        bool open = d->hurt_open ? d->hurt_open(w, vic)
                                 : (vic->hit.body.state != SM_HURT_INTANGIBLE && vic->hit.body.timed != SM_HURT_INTANGIBLE);
        if (!open) continue;
        // (d->weak: a second pass for the pairs it calls weak, after every strong pair of the attacker's hitboxes has had its turn)
        for (u32 pass = 0; pass < (d->weak ? 2u : 1u); pass++)
        for (u32 i = 0; i < SM_HITBOXES; i++) {
            if (!(cand & (1u << i))) continue;
            if (!hitbox_may_hit(&atk->hit.hb[i], (s8)vi)) continue;   // its group connected already
            for (u32 j = 0; j < vic->hit.body.nhurt && j < SM_HURTBOXES; j++) {
                const Hurtbox *hu = &vic->hit.hurt[j];
                if (hu->state == SM_HURT_NONE) break;
                if (hu->state == SM_HURT_INTANGIBLE) continue;
                if (!d->test_hurt || !d->test_hurt(w, atk, &atk->hit.hb[i], vic, hu)) continue;
                if (d->weak && (pass == 0) == d->weak(w, atk, &atk->hit.hb[i], vic, hu)) continue;
                if (d->on_hurt) d->on_hurt(w, atk, i, vic, j);
                else hit_default_on_hurt(w, atk, i, vic, j, d->records);
                break;
            }
        }
    }
}

// --- resolution ---------------------------------------------------------------------------------

s32 hit_first_contact(const World *w, s32 victim, u8 kind, u32 from, bool with_hitbox)
{
    s32 pick = -1;
    for (u32 i = from; i < w->hitlog.n; i++) {
        const HitEvent *ev = &w->hitlog.ev[i];
        if (ev->kind != kind || ev->victim != victim || (with_hitbox && ev->hitbox < 0)) continue;
        if (pick < 0) pick = (s32)i;
        else if (sm_tiebreak_prefer(w, w->hitlog.ev[pick].attacker, ev->attacker, SM_TIE_TRAJECTORY)) pick = (s32)i;
        if (!sm_tiebreak_random(w)) break;
    }
    return pick;
}

void hit_gather(World *w, Entity *e, HitCtx *c)
{
    s8 me = (s8)entity_index(w, e);
    c->first_hit = c->first_shield = -1;
    for (u32 i = 0; i < w->hitlog.n; i++) {
        const HitEvent *ev = &w->hitlog.ev[i];
        switch (ev->kind) {
        case SM_HEV_HIT:
            if (ev->victim == me) {
                if (!c->nhits++) c->first_hit = (s32)i;
                c->damage_total += ev->damage;
                if (c->damage_max < ev->damage) c->damage_max = ev->damage;
            }
            if (ev->attacker == me) {
                c->nconnect++;
                if (c->attack_max < ev->damage) c->attack_max = ev->damage;
            }
            break;
        case SM_HEV_SHIELD: {
            const Entity *atk = ev->attacker >= 0 ? &w->entities[ev->attacker] : NULL;
            f32 extra = (atk && ev->hitbox >= 0) ? atk->hit.hb[ev->hitbox].shield_damage : 0.0F;
            if (ev->victim == me) {
                if (!c->nshield++) c->first_shield = (s32)i;
                c->shield_total += ev->damage + extra;
                if (c->shield_max < ev->damage) c->shield_max = ev->damage;
            }
            if (ev->attacker == me && c->push_max < ev->damage) c->push_max = ev->damage;
            break;
        }
        case SM_HEV_CLANK:
            if (ev->attacker == me || ev->victim == me) c->nclank++;
            break;
        default:
            break;
        }
    }
}

void hit_resolve(World *w, Entity *e, const HitPipeline *p)
{
    HitCtx c;
    memset(&c, 0, sizeof c);
    c.hitlag = -1;
    c.hitlag_mul = 1.0F;
    for (u32 i = 0; i < p->n; i++) p->stage[i](w, e, &c);
}

// --- formulas -----------------------------------------------------------------------------------

f32 hit_stale_factor(const StaleQueue *q, u32 qlen, s32 move, u32 instance, const f32 *table, u32 n, s32 none)
{
    if (move == none || qlen == 0) return 1.0F;
    u32 start = q->next != 0 ? q->next - 1u : qlen - 1u, cur = start;
    for (s32 i = 0; i < (s32)n; i++) {
        if (q->e[cur].move == move) {
            if (q->e[cur].instance != instance) return table[i];
            if (cur == start) i--;   // the current use is skipped once: the search reaches one further back
        }
        cur = cur != 0 ? cur - 1u : qlen - 1u;
    }
    return 1.0F;
}

void hit_stale_push(StaleQueue *q, u32 qlen, s32 move, u32 instance)
{
    for (u32 i = 0; i < qlen; i++)
        if (q->e[i].move == move && q->e[i].instance == instance) return;
    q->e[q->next].move = move;
    q->e[q->next].instance = instance;
    q->next = (u8)((q->next + 1u) % qlen);
}
