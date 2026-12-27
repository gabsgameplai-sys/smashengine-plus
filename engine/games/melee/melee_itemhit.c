// melee_itemhit.c — items taking hits: Melee's item damage layer (see melee_item.h).
//
// ref: melee src/melee/it/itcoll.c (it_8027163C hurtboxes, it_802703E8 fighters against an item,
// it_802706D0 items against an item, it_8026FE68 two items' hitboxes clanking, it_80270E30 the
// strongest hit's knockback), item.c:Item_80269C5C (proc 13, after every fighter's proc 13) and
// Item_8026A294 (the resolution's dmg_received branch, melee_item.c).
//
// The fighter's side of a hit on an item is ftColl_80076808 (its hitbox group records the item) and
// dmg.x1914 (MeleeHit.dealt: the attacker's hitlag in its Resolve, which runs before the items').
// The game's per-item damage log (it_804A0E70, reset by it_8026F9A0 for each item) is local here:
// each item fills and reads its own within melee_item_detect.
#include <stdlib.h>
#include <string.h>

#include "melee_effect.h"
#include "melee_game.h"
#include "melee_hit.h"
#include "melee_item.h"
#include "melee_sound.h"
#include "melee_skel.h"

#define IT(e) melee_item(e)

static const u8 *itco(const World *w)
{
    return data_ptr(world_data(w, SM_GAME_MELEE), world_assets(w)->game_words[SM_GAME_MELEE][MELEE_WORD_ITCO]);
}

// The item's Article.x8_hurtbones (ItHurtBoneList: s32 count, ItHurtBoneDesc *descs), NULL when none.
static const u8 *hurt_desc(const World *w, const Entity *it, u32 i)
{
    if (melee_citem(it)->article == MELEE_ART_CANNON) {
        // grMaterial_801C8DE0(cannon, 4, 0, 0, 16, 0, 0, 4): the capsule from 4 to 16 out along the joint's X, radius 4
        static const u8 kCannon[0x20] = { 0, 0, 0, 0, 0x40, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x41, 0x80, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x40, 0x80, 0, 0 };
        return i == 0 ? kCannon : NULL;
    }
    const MeleeArticle *ar = melee_item_article(w, it);
    if (!ar || !ar->article) return NULL;
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    DataAddr list = Article_x8_hurtbones_v(data_ptr(a, ar->article));
    if (!list) return NULL;
    const u8 *l = data_ptr(a, list);
    if (i >= be_u32(l)) return NULL;
    return data_ptr(a, be_u32(l + 4) + i * 0x20u);   // { bone_id, a_offset, b_offset, scale }
}

// ref: itcoll.c:it_8027163C (from Item_8026862C at spawn)
void melee_item_init_hurt(World *w, Entity *it)
{
    MeleeItem *m = IT(it);
    m->nhurt = 0;
    while (m->nhurt < MELEE_ITEM_HURTS && hurt_desc(w, it, m->nhurt)) m->nhurt++;
    m->intangible = 0;
    m->hurt_off = 0;
    m->src = m->touch_by = -1;
    m->src_port = -1;
}

// The item's JObj (or its first child: bone 1) as a matrix. Bone 1 is taken at its rest translation
// with the root's rotation and scale (as melee_item.c places bone-1 hitboxes); deeper bones of an
// item's dynamics table are not kept.
// The root's rotation carries the item's spin where its root spins (the model's spin level 0; ItemAttr.x1_1 names the axis: 0 Z,
// 1 X, 2 Y), as the JObj's matrix does: a Mr. Saturn's hurtbox turns with its spin as it bounces from its spawn (items_dosei 479-482)
static void item_bone_mtx(const World *w, const Entity *it, s32 bone, MeleeMtx *out)
{
    const MeleeItem *m = melee_citem(it);
    Vec3 r = m->rot;
    const MeleeArticle *ar = melee_item_article(w, it);
    if (m->spin != 0.0F && ar && ar->spin_level == 0 && ar->common) {
        u32 axis = ItemAttr_x1_1(data_ptr(world_data(w, SM_GAME_MELEE), ar->common));
        if (axis == 0) r.z += m->spin;
        else if (axis == 1) r.x += m->spin;
        else if (axis == 2) r.y += m->spin;
    }
    mskel_srt_mtx(out, m->scale, r, it->posture.pos);
    if (bone == 1) {
        Vec3 p = mskel_mtx_point(out, m->bone1);
        out->m[0][3] = p.x;
        out->m[1][3] = p.y;
        out->m[2][3] = p.z;
    }
}

// lbColl_8000805C(hit, &item->xACC_itemHurtbox[i], NULL, 0, hit_scale, item->scl, 0): the hitbox
// (radius already in world units) against hurtbox i
// `at` (may be NULL) takes the contact point (hurt_coll_pos) of a hit: presentation
static bool hits_hurt_at(const World *w, const Entity *it, u32 i, const Hitbox *hb, f32 hr, Vec3 *at)
{
    const u8 *d = hurt_desc(w, it, i);
    if (!d) return false;
    MeleeMtx m;
    item_bone_mtx(w, it, (s32)be_u32(d), &m);
    Vec3 a = mskel_mtx_point(&m, v3(be_f32(d + 4), be_f32(d + 8), be_f32(d + 12)));
    Vec3 b = mskel_mtx_point(&m, v3(be_f32(d + 16), be_f32(d + 20), be_f32(d + 24)));
    f32 ov;
    if (!melee_test_capsule(hb->pos_prev, hb->pos, hr, a, b, be_f32(d + 28), &m, 3.0F * melee_citem(it)->scale.x, &ov)) return false;
    if (at && melee_gfx_live(w)) *at = melee_capsule_contact(hb->pos_prev, hb->pos, a, b, be_f32(d + 28), &m);
    return true;
}
static bool hits_hurt(const World *w, const Entity *it, u32 i, const Hitbox *hb, f32 hr) { return hits_hurt_at(w, it, i, hb, hr, NULL); }

// --- the damage log (it_8026F9AC: kind 1 a fighter's hitbox, 2 an item's) -------------------------
typedef struct DmgLog {
    u32 n;
    struct { u8 kind; s8 who; u8 hb; u8 _pad; Vec3 at; } e[16];   // at: the contact (hurt_coll_pos), presentation
} DmgLog;

static void log_add_at(DmgLog *l, u8 kind, s32 who, u32 hb, Vec3 at)
{
    if (l->n < SM_ARRAY_COUNT(l->e)) {   // "damage log over" (the game asserts)
        l->e[l->n].kind = kind;
        l->e[l->n].who = (s8)who;
        l->e[l->n].hb = (u8)hb;
        l->e[l->n].at = at;
        l->n++;
    }
}

static int by_serial(const void *a, const void *b)
{
    u32 x = *(const u32 *)a >> 8, y = *(const u32 *)b >> 8;
    return x < y ? -1 : x > y;
}

// HSD_GObjPLinkHead[ITEM]'s order: spawn order
static u32 items_in_order(const World *w, u32 *out)
{
    u32 n = 0;
    for (s32 i = 0; i < w->nentities; i++)
        if (w->entities[i].kind == SM_KIND_ARTICLE && w->entities[i].game == SM_GAME_MELEE)
            out[n++] = (w->entities[i].art.id << 8) | (u32)i;
    qsort(out, n, sizeof out[0], by_serial);
    for (u32 k = 0; k < n; k++) out[k] &= 0xFF;
    return n;
}

static bool air_ground_ok(const Hitbox *hb, const Entity *target)
{
    return ((hb->flags & SM_HBF_AIR) && target->situation == SM_AIR) ||
           ((hb->flags & SM_HBF_GROUND) && target->situation == SM_GROUND);
}

// ref: itcoll.c:it_802703E8 — every fighter's hitboxes against the item's hurtboxes
static void fighters_hit_item(World *w, Entity *it, DmgLog *log)
{
    MeleeItem *m = IT(it);
    if (m->nhurt == 0) return;
    s8 ii = (s8)entity_index(w, it);
    Entity *owner = melee_item_owner(w, it);
    for (s32 fi = 0; fi < w->nentities; fi++) {
        Entity *f = &w->entities[fi];
        if (f->kind != SM_KIND_FIGHTER || f->game != SM_GAME_MELEE) continue;
        if (f == owner && !(m->flags & MIT_OWNER_HITS)) continue;
        MeleeHit *fh = &melee_ext(f)->h;
        // a fighter thrown by the item's owner (x1064_thrownHitbox.owner)
        if (owner && fh->thrown_owner == entity_index(w, owner) && !(m->flags & MIT_OWNER_HITS)) continue;
        // (team battles' rule, gm_8016B168: not in our matches)
        for (u32 i = 0; i < 4; i++) {
            Hitbox *hb = &f->hit.hb[i];
            if (hb->state == SM_HB_OFF || hb->element == MELEE_EL_CATCH || !(hb->game & MELEE_HBG_X42B7) ||
                !air_ground_ok(hb, it) || !hitbox_may_hit(hb, ii) || m->intangible)
                continue;
            for (u32 k = 0; k < m->nhurt; k++) {
                Vec3 at = it->posture.pos;
                if (m->hurt_off || !hits_hurt_at(w, it, k, hb, hb->radius, &at)) continue;
                if (hb->element != MELEE_EL_INERT) {
                    melee_fighter_record(f, hb, ii, SM_REC_HURT);   // ftColl_80076808(fp, hit, 0, item)
                    s32 dmg = (s32)hb->damage;
                    fh->dealt = dmg;                                 // dmg.x1914 (set, not the largest)
                    m->dmg_frame += dmg;
                    if (dmg > m->dmg_frame_max) m->dmg_frame_max = dmg;
                    log_add_at(log, 1, fi, i, at);
                    // it_8027B378: the stats' bookkeeping (pl_8003EB30), for enemies only
                    melee_sfx_hit(w, it, hb->target, hb->part, false);   // lbColl_80005BB0(hit, -1): the hitbox's hit sound
                }
                // an inert hitbox's touch (fighter->unk_gobj = the item) is not kept: unk_gobj names
                // fighters here (Peach Bomber's touch reads it), and no fighter's inert hitbox here
                // aims at items
                break;
            }
        }
    }
}

// ref: itcoll.c:it_8026FE68 — one side of two items' hitboxes clanking: `self` loses (records the
// clank, xC48) when its damage less the range (ItemCommonData.xB4) is under the other's. True if it lost.
static bool item_clank_side(World *w, Entity *self, Hitbox *hs, f32 mine, Entity *other, f32 theirs, u8 other_group)
{
    MeleeItem *m = IT(self);
    s32 range = ItemCommonData_xB4(itco(w));
    if (!((s32)mine - range < (s32)theirs)) return false;
    s32 dmg = (s32)mine;
    melee_item_record(self, hs, (s8)entity_index(w, other), SM_REC_CLANK, other_group,
                      (hs->game & MELEE_HBG_X41B5) != 0);   // it_8026FAC4 mode 3 / 4
    if (dmg > m->clank_dmg) {
        m->clank_dmg = dmg;
        m->victim = -1;   // xCF4_fighterGObjUnk = NULL
        f32 vx = self->kin.ch[KIN_SELF].x;
        if (sm_absf(vx) < ItemCommonData_xD4(itco(w))) m->out_dir = self->posture.pos.x > other->posture.pos.x ? -1.0F : 1.0F;
        else m->out_dir = vx < 0.0F ? -1.0F : 1.0F;
    }
    return true;
}

// it_8026FE68(item, hit, arg_item, arg_hit): arg_item's side first, then item's. True if arg lost:
// it_8026FA2C(.., true) then takes arg's hitboxes of that group out of this item's remaining tests.
static bool items_clank(World *w, Entity *item, Hitbox *hit, Entity *arg, Hitbox *arg_hit)
{
    bool lost = item_clank_side(w, arg, arg_hit, arg_hit->damage, item, hit->damage, hit->group);
    item_clank_side(w, item, hit, hit->damage, arg, arg_hit->damage, arg_hit->group);
    return lost;
}

// ref: itcoll.c:it_802706D0_sub3 — item's hitbox hit arg's hurtbox
static void item_hits_item(World *w, Entity *item, Hitbox *hit, Entity *arg, DmgLog *log, u32 hb_index, Vec3 at)
{
    MeleeItem *im = IT(item), *am = IT(arg);
    // mode 8 (a timed record) with x41_b4, else 0 (untimed)
    melee_item_record(item, hit, (s8)entity_index(w, arg), SM_REC_HURT, 0, (hit->game & MELEE_HBG_X41B4) != 0);
    f32 vx = item->kin.ch[KIN_SELF].x;
    if (sm_absf(vx) < ItemCommonData_xD4(itco(w))) im->out_dir = item->posture.pos.x > arg->posture.pos.x ? -1.0F : 1.0F;
    else im->out_dir = vx < 0.0F ? -1.0F : 1.0F;
    s32 dmg = (s32)hit->damage;
    im->dmg_dealt = dmg;   // xC34_damageDealt (set)
    im->victim = -1;
    am->dmg_frame += dmg;
    if (dmg > am->dmg_frame_max) am->dmg_frame_max = dmg;
    log_add_at(log, 2, entity_index(w, item), hb_index, at);
    melee_sfx_hit(w, arg, hit->target, hit->part, false);   // lbColl_80005BB0(hit, -1)
}

// ref: itcoll.c:it_802706D0 — the other items' hitboxes against `arg` (its hurtboxes), and each pair's
// clank once (the items after arg in the list test their hitboxes against arg's)
static void items_hit_item(World *w, Entity *arg, DmgLog *log)
{
    MeleeItem *am = IT(arg);
    Entity *arg_owner = melee_item_owner(w, arg);
    s32 ai = entity_index(w, arg);
    u32 order[SM_MAX_ENTITIES];
    u32 n = items_in_order(w, order);
    bool after = false;
    for (u32 q = 0; q < n; q++) {
        Entity *item = &w->entities[order[q]];
        if (item == arg) {
            after = true;
            continue;
        }
        MeleeItem *im = IT(item);
        Entity *owner = melee_item_owner(w, item);
        // two ownerless items, or two of one player's, unless the hitter's xDCD_b7 or the target's xDCE_b2
        bool own_ok = (im->flags & MIT_HITS_OWN_ITEMS) || (am->flags & MIT_OWNER_ITEMS);
        if (!owner && !arg_owner && !own_ok) continue;
        if (owner && arg_owner && owner->fighter.port == arg_owner->fighter.port && !own_ok) continue;
        // arg's hitboxes that may meet this item (it_804D6D1C), when it comes after arg and arg isn't
        // grabbing (xDD0_b1: no grabbing items here)
        bool may[4] = { false, false, false, false };
        s32 count = 0;
        if (after) {
            for (u32 i = 0; i < 4; i++) {
                Hitbox *ah = &arg->hit.hb[i];
                if (ah->state != SM_HB_OFF && ah->element != MELEE_EL_CATCH && air_ground_ok(ah, item) &&
                    hitbox_may_hit(ah, (s8)entity_index(w, item))) {
                    may[i] = true;
                    count++;
                }
            }
        }
        for (u32 j = 0; j < 4; j++) {
            Hitbox *hit = &item->hit.hb[j];
            if (hit->state == SM_HB_OFF || !(hit->game & MELEE_HBG_X42B7) || !air_ground_ok(hit, arg) ||
                !hitbox_may_hit(hit, (s8)ai))
                continue;
            if (after && count) {
                bool met = false;
                for (u32 i = 0; i < 4 && !met; i++) {
                    if (!may[i]) continue;
                    Hitbox *ah = &arg->hit.hb[i];
                    f32 r1 = hit->radius * im->scale.x, r2 = ah->radius * am->scale.x;   // lbColl_80007AFC
                    if (hit->element == MELEE_EL_INERT || ah->element == MELEE_EL_INERT) {
                        if (hit->element != ah->element &&
                            melee_test_swept_pair(ah->pos_prev, ah->pos, r2, hit->pos_prev, hit->pos, r1)) {
                            if (hit->element == MELEE_EL_INERT) {
                                im->flags |= MIT_TOUCHED;
                                im->touch_by = ai;
                            } else {
                                am->flags |= MIT_TOUCHED;
                                am->touch_by = entity_index(w, item);
                            }
                            met = true;
                        }
                    } else if ((hit->flags & SM_HBF_CLANK) && (ah->flags & SM_HBF_CLANK) &&
                               melee_test_swept_pair(ah->pos_prev, ah->pos, r2, hit->pos_prev, hit->pos, r1)) {
                        if (items_clank(w, item, hit, arg, ah))
                            for (u32 g = 0; g < 4; g++)
                                if (arg->hit.hb[g].state != SM_HB_OFF && arg->hit.hb[g].group == ah->group) may[g] = false;
                        met = true;
                    }
                }
                if (met) continue;
            }
            if (am->nhurt == 0) continue;
            f32 hr = hit->radius * im->scale.x;
            if (hit->element == MELEE_EL_INERT) {
                for (u32 k = 0; k < am->nhurt; k++)
                    if (!am->hurt_off && hits_hurt(w, arg, k, hit, hr)) {   // lbColl_80008248
                        im->flags |= MIT_TOUCHED;
                        im->touch_by = ai;
                    }
            } else if (!am->intangible) {
                Vec3 at = v3(0.0F, 0.0F, 0.0F);
                for (u32 k = 0; k < am->nhurt; k++)
                    if (!am->hurt_off && hits_hurt_at(w, arg, k, hit, hr, &at)) {
                        item_hits_item(w, item, hit, arg, log, j, at);
                        break;
                    }
            }
        }
    }
}

// ref: itcoll.c:it_80270CD8 / it_80270E30's knockback: ItemCommonData x80_float[7..12] with the item's
// ItemAttr.x1C_damage_mul and its damage (all of it, with this frame's)
static f32 item_knockback(const World *w, const Entity *it, const Hitbox *hb)
{
    const u8 *c = itco(w);
    const MeleeArticle *ar = melee_item_article(w, it);
    f32 dmul = ar && ar->common ? ItemAttr_x1C_damage_mul(data_ptr(world_data(w, SM_GAME_MELEE), ar->common)) : 1.0F;
    const MeleeItem *m = melee_citem(it);
    f32 f8 = ItemCommonData_x80_float(c, 8), f9 = ItemCommonData_x80_float(c, 9), f10 = ItemCommonData_x80_float(c, 10);
    f32 f11 = ItemCommonData_x80_float(c, 11), f12 = ItemCommonData_x80_float(c, 12);
    f32 kb;
    if (hb->wkb != 0.0F)
        kb = (0.01F * hb->kbg * ((f11 * (dmul * ((f10 * f8) + (f9 * (f10 * hb->wkb))))) + f12)) + hb->bkb;
    else {
        f32 pct = (f32)m->dmg_taken + (f32)m->dmg_frame;
        kb = ((0.01F * hb->kbg) * ((f11 * (dmul * ((f8 * pct) + (f9 * (hb->damage * pct))))) + f12)) + hb->bkb;
    }
    f32 cap = ItemCommonData_x80_float(c, 7);
    if (kb >= cap) kb = cap;
    return kb;
}

// ref: itcoll.c:it_80270E30 — the strongest of the frame's hits sets the knockback, angle and source
static void apply_log(World *w, Entity *it, const DmgLog *log)
{
    if (!log->n) return;
    MeleeItem *m = IT(it);
    f32 best = -1.0F;
    u32 bi = 0;
    for (u32 i = 0; i < log->n; i++) {
        const Entity *who = &w->entities[log->e[i].who];
        // the hit's spark (efSync_Spawn(1000, item, &hit->hurt_coll_pos, &damage); the kinds held as 4 / 6, targets and enemies,
        // pick theirs by element: not made here), for a fighter's hit and an item's alike
        melee_gfx_at(w, it, 1000, log->e[i].at, who->hit.hb[log->e[i].hb & 3].damage, 0.0F);
        f32 kb = item_knockback(w, it, &who->hit.hb[log->e[i].hb & 3]);
        if (kb > best) {
            best = kb;
            bi = i;
        }
    }
    const Entity *who = &w->entities[log->e[bi].who];
    const Hitbox *hb = &who->hit.hb[log->e[bi].hb & 3];
    if (log->e[bi].kind == 1) {
        m->src_port = who->fighter.port;
        m->src = log->e[bi].who;
        m->in_dir = it->posture.pos.x > who->posture.pos.x ? -1.0F : 1.0F;
    } else {
        const Entity *o = melee_item_owner(w, who);
        m->src_port = o ? o->fighter.port : 6;
        m->src = o ? entity_index(w, o) : -1;
        f32 vx = who->kin.ch[KIN_SELF].x;
        if (sm_absf(vx) < ItemCommonData_x78_float(itco(w))) m->in_dir = it->posture.pos.x > who->posture.pos.x ? -1.0F : 1.0F;
        else m->in_dir = vx < 0.0F ? 1.0F : -1.0F;
    }
    m->kb_angle = hb->angle;
    m->kb = best;
    m->kb_element = hb->element;
}

// ref: item.c:Item_80269C5C
void melee_item_detect(World *w, Entity *it)
{
    if (it->kind != SM_KIND_ARTICLE || it->game != SM_GAME_MELEE) return;
    DmgLog log;
    log.n = 0;                       // it_8026F9A0
    fighters_hit_item(w, it, &log);  // it_802703E8
    items_hit_item(w, it, &log);     // it_802706D0
    apply_log(w, it, &log);          // it_80270E30
}
