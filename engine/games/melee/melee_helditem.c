// melee_helditem.c — Melee's held items (see melee_item.h "held items"): an item hanging from a fighter,
// let go by a drop or a throw, and the fighter's item throw states.
//
// ref: melee src/melee/it/item.c (Item_8026AB54 pick-up, Item_8026ABD8 / 8026AC74 / 8026AD20 drop and
// throw), it/it_2725.c (it_802742F4 attach, it_80273748 / it_80273B50 the release's velocity and place,
// it_80273F34 the release's bookkeeping), ft/kinds/ftCommon/ftCo_ItemThrow.c (the throw states and their
// gates), ft/fighter.c:Fighter_8006CDA4 (an item knocked loose), ft/ft_0D31.c (a KO destroys it).
//
// Generic: an item kind joins by giving its MeleeItemDef the picked_up / thrown / dropped logic. The
// item kinds here are fighters' (Peach's turnip first); the common items (ItCo) aren't loaded, so their
// pick-up (ftpickupitem.c, LightGet) and the swing and shoot item states are not here.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "melee_itco.h"
#include "melee_anim.h"
#include "melee_effect.h"
#include "melee_env.h"
#include "melee_game.h"
#include "melee_hit.h"
#include "melee_item.h"
#include "melee_math.h"
#include "melee_sound.h"
#include "melee_specials.h"

#define IT(e) melee_item(e)
#define X(e) melee_ext(e)
#define H(e) (&melee_ext(e)->h)
#define IN(e) (&melee_ext((Entity *)(e))->in)
#define LSX(e) (IN(e)->lstick[0][0])
#define LSY(e) (IN(e)->lstick[0][1])
#define CSX(e) (IN(e)->cstick[0][0])
#define CSY(e) (IN(e)->cstick[0][1])
#define FACING(e) ((f32)(e)->posture.facing)
#define PAD_A (1u << 8)
#define PAD_B (1u << 9)
#define PAD_LR (1u << 31)

// ftCo_MS_* of the item states (ref: ftCommon/forward.h)
enum {
    MS_LIGHTGET = 92, MS_HEAVYGET, MS_LIGHTTHROWF, MS_LIGHTTHROWB, MS_LIGHTTHROWHI, MS_LIGHTTHROWLW,
    MS_LIGHTTHROWDASH, MS_LIGHTTHROWDROP, MS_LIGHTTHROWAIRF, MS_LIGHTTHROWAIRB, MS_LIGHTTHROWAIRHI,
    MS_LIGHTTHROWAIRLW, MS_HEAVYTHROWF, MS_HEAVYTHROWB, MS_HEAVYTHROWHI, MS_HEAVYTHROWLW, MS_LIGHTTHROWF4,
    MS_LIGHTTHROWB4, MS_LIGHTTHROWHI4, MS_LIGHTTHROWLW4, MS_LIGHTTHROWAIRF4, MS_LIGHTTHROWAIRB4,
    MS_LIGHTTHROWAIRHI4, MS_LIGHTTHROWAIRLW4, MS_HEAVYTHROWF4, MS_HEAVYTHROWB4, MS_HEAVYTHROWHI4,
    MS_HEAVYTHROWLW4,
};
// Fighter.mv.co.itemthrow / itemthrow4 (ref: ftCommon/types.h): facing_dir +0, anim_spd +4, x8 (the
// hand's position last frame) +8
enum { MV_THROW_FACING = 0x0, MV_THROW_ANIM_SPD = 0x4, MV_THROW_PREV = 0x8 };

static const u8 *itco(const World *w)
{
    return data_ptr(world_data(w, SM_GAME_MELEE), world_assets(w)->game_words[SM_GAME_MELEE][MELEE_WORD_ITCO]);
}

static const u8 *item_attr(const World *w, const Entity *it)
{
    const MeleeArticle *ar = melee_item_article(w, it);
    return ar && ar->common ? data_ptr(world_data(w, SM_GAME_MELEE), ar->common) : NULL;
}

// ItemAttr.x0_78 (it_8026B30C): 0 an item only thrown (a turnip), 2 swung, 3 shot
static u32 item_use(const World *w, const Entity *it)
{
    const u8 *a = item_attr(w, it);
    return a ? ItemAttr_x0_78(a) : 0;
}
static bool item_heavy(const World *w, const Entity *it)
{
    const u8 *a = item_attr(w, it);
    return a && ItemAttr_x0_is_heavy(a);
}
bool melee_item_heavy(const World *w, const Entity *it) { return item_heavy(w, it); }

s32 melee_held_hold_kind(const World *w, const Entity *it)
{
    const u8 *a = item_attr(w, it);
    return a ? (s32)ItemAttr_x0_hold_kind(a) : 0;
}

static void item_warn(World *w, u32 what, const char *msg)
{
    if (sim_warn_once(w, MELEE_WARN_FEATURE | 0x700 | what)) fprintf(stderr, "melee: %s\n", msg);
}

static void hand_on_drop(World *w, Entity *e, bool at_once);

// --- the fighter's held item ------------------------------------------------------------------------

Entity *melee_held_item(World *w, const Entity *f)
{
    s32 h = melee_cext(f)->held_item;
    if (!h) return NULL;
    Entity *it = world_entity(w, h - 1);
    return it && it->kind == SM_KIND_ARTICLE ? it : NULL;
}

bool melee_item_shown_by_holder(const World *w, const Entity *f, const Entity *it)
{
    const MeleeExt *x = melee_cext(f);
    if (!x->held_item || x->held_item != (s32)entity_handle(w, it) + 1) return true;   // fp->item_gobj != it
    return !x->invisible && !x->item_hidden;   // (x221E_b5, the script's own fighter hiding, is not kept)
}

static void set_held(World *w, Entity *f, Entity *it)
{
    X(f)->held_item = it ? entity_handle(w, it) + 1 : 0;
    const MeleeSpecials *sp = melee_specials(w, f);
    if (sp && sp->on_item_held) sp->on_item_held(w, f);   // (Link's shield on his back)
}

// The world position of fighter f's joint `part` (lb_8000B1CC(ftLib_GetPartJObj(f, part)): fp->parts[]
// is indexed by joint, and ftData.x8->x10 names one). The held item's attach bone
// (ItemModelDesc.x8_bone_attach_id) is constrained to it (lb_8000C2F8), so this is that bone's position.
static Vec3 part_point(const World *w, const Entity *f, s32 part)
{
    const MeleeChar *c = melee_char(w, f);
    return melee_joint_point(w, f, part >= 0 && part < c->skel.njoints ? part : 0, v3(0.0F, 0.0F, 0.0F));
}

// ref: item.c:Item_8026AB54 -> it_2725.c:it_802742F4, then the picked_up logic; `hold`: the caller also
// makes it the fighter's item (fp->item_gobj)
static void give(World *w, Entity *it, Entity *f, s32 part, bool hold)
{
    MeleeItem *m = IT(it);
    if (it->link.owner != entity_handle(w, f)) article_hand_over(w, it, f);   // Item.owner = the fighter
    m->holder = entity_index(w, f);
    m->hold_part = part;                // xDC4
    m->lands = 0;                       // xD50_landNum
    m->flags |= MIT_HELD;               // xDC8.x13
    if (m->article >= MELEE_ART_COMMON) {
        m->flags &= ~(u32)MIT_LIFE;     // it_8026B3A8: not grabbable, no life timer while held
        melee_item_set_lifetime(w, it, (f32)ItemCommonData_x30_lifetime(melee_itco_data(w)));   // it_80275158 (a common item)
    }
    if (hold) set_held(w, f, it);
    const MeleeItemDef *def = melee_item_def(w, it);
    if (def && def->picked_up) def->picked_up(w, it);
}
// ref: item.c:Item_8026AB54 -> it_2725.c:it_80273168: the pick-up sound (ItemAttr.x6C -> Item.xD70), unless the
// item is silenced (xDCD_b2: the turnip's pull). Item_8026AB54 is the pick-up and the catch alike, not the attach.
static void pickup_sound(World *w, Entity *it)
{
    const u8 *a = item_attr(w, it);
    if (a && !(IT(it)->flags & MIT_NO_SFX)) melee_sfx_item_play(w, it, ItemAttr_x6C(a), 0x7F, 0x40);
}
void melee_item_give(World *w, Entity *it, Entity *f, s32 part)
{
    pickup_sound(w, it);   // it_80273168 runs before it_802742F4 (the hold), as the sound only reads the flag
    give(w, it, f, part, true);
}
void melee_item_attach(World *w, Entity *it, Entity *f, s32 part) { give(w, it, f, part, false); }

// ref: it_2725.c:it_80273F34 (via it_80274198 / it_802741F4) and, unless `own`, ithitbox.c:it_802754D4
static void release_common(World *w, Entity *it, bool own)
{
    MeleeItem *m = IT(it);
    Entity *f = m->holder >= 0 ? &w->entities[m->holder] : NULL;
    m->flags &= ~(u32)MIT_HELD;          // x13
    m->flags |= MIT_THROWN;              // x14
    m->hold_part = 0;
    m->throws++;                         // xD54_throwNum
    m->lands = 0;
    if (!(m->flags & MIT_ECB_FIXED)) m->flags |= MIT_RELEASE_ECB;   // it_80275BC8: only with xDCE_b7 (the crate clears it)
    it->situation = SM_AIR;              // it_802762BC (via it_80275BC8)
    // it_80275BC8 -> it_80276100: the released item's collision starts at its holder's ECB centre (ftLib_GetECBCenter) and runs to
    // where it was let go, its ECB new: a hand under the floor comes out on it (a down throw: items_capsule tick 324)
    if (f && f->kind == SM_KIND_FIGHTER)
        melee_item_initial_collision(w, it, v3(f->posture.pos.x, f->posture.pos.y + 0.5F * (f->coll.diamond.top + f->coll.diamond.bottom),
                                               f->posture.pos.z));
    if (f && f->kind == SM_KIND_FIGHTER) {
        if (melee_held_item(w, f) == it) {   // Item_8026A848: ftLib_ReleaseItem -> ftCommon_8007E6DC
            hand_on_drop(w, f, true);
            set_held(w, f, NULL);
        }
        // it_8027B070: the item's move is its thrower's now
        m->attack_id = melee_cext(f)->h.attack_id;
        m->attack_instance = melee_cext(f)->h.attack_instance;
    }
    m->holder = -1;
    if (!own) m->flags |= MIT_OWNER_HITS | MIT_TEAM_HITS | MIT_OWNER_ITEMS;   // it_802754D4
}

// The translation of the table's bone `target` (the joints in depth-first order, child before next) summed down from the
// root's children (the root's own translation is the item's position; rotations and scales are not applied)
static bool find_bone(const DataArena *a, DataAddr j, s32 *id, s32 target, Vec3 acc, Vec3 *out, bool root)
{
    while (j) {
        const u8 *jd = data_ptr(a, j);
        Vec3 t = root ? acc : v3(acc.x + be_f32(jd + 0x2C), acc.y + be_f32(jd + 0x30), acc.z + be_f32(jd + 0x34));
        if ((*id)++ == target) {
            *out = t;
            return true;
        }
        if (find_bone(a, be_u32(jd + 8), id, target, t, out, false)) return true;
        j = be_u32(jd + 0xC);
    }
    return false;
}

// The local translation of the item's attach bone (ItemModelDesc.x8_bone_attach_id: it_80272CC0 walks
// the model's first children; a dynamic-bone table's bones are not kept), negated: it_80273748's sp3C.
Vec3 melee_item_attach_back(const World *w, const Entity *it)
{
    const MeleeArticle *ar = melee_item_article(w, it);
    return ar ? melee_article_attach_back(world_data(w, SM_GAME_MELEE), ar->article) : v3(0.0F, 0.0F, 0.0F);
}

Vec3 melee_article_attach_back(const DataArena *a, DataAddr article)
{
    DataAddr md = article ? Article_x10_modelDesc_v(data_ptr(a, article)) : 0;
    if (!md) return v3(0.0F, 0.0F, 0.0F);
    const u8 *m = data_ptr(a, md);
    if (be_u32(m + 4)) {   // x4_bone_count: the dynamic-bone table (Item_802682F0: the model's joints in depth-first order)
        s32 id = 0;
        Vec3 t = v3(0.0F, 0.0F, 0.0F);
        if (find_bone(a, be_u32(m), &id, be_s32(m + 8), v3(0.0F, 0.0F, 0.0F), &t, true)) return v3(-t.x, -t.y, -t.z);
        return v3(0.0F, 0.0F, 0.0F);
    }
    DataAddr j = be_u32(m);
    for (u32 id = be_u32(m + 8); j && id > 0; id--) j = be_u32(data_ptr(a, j) + 8);   // HSD_JObjGetChild
    if (!j) return v3(0.0F, 0.0F, 0.0F);
    const u8 *jd = data_ptr(a, j);   // HSD_JObjDesc: translation at 0x2C
    return v3(-be_f32(jd + 0x2C), -be_f32(jd + 0x30), -be_f32(jd + 0x34));
}

// Item_802674AC's hold kind 8 (a fighter's item: It_Kind_Mario_Fire.. Unk4) and a heavy item (but hold kinds 4, a
// stage's, and 6, the monsters It_Kind_Kuriboh..Ottosea) hang by their attach bone: the release puts the item's root
// where the hand holds it (it_80273748 / it_80273B50's sp3C)
static bool hangs_by_attach(const World *w, const Entity *it)
{
    s32 k = it->art.kind;
    if (k >= 48 && k < 158) return true;
    return item_heavy(w, it) && !(k >= 43 && k < 47) && k < 0xD0;   // It_Kind_Old_Kuri (0xD0) on: hold kind 4
}

// ref: it_2725.c:it_80273748 / it_80273B50: the velocity (x ItemAttr.x4_throw_speed_mul), the facing
// it gives, the place
static void release_motion(World *w, Entity *it, Vec3 pos, Vec3 vel)
{
    MeleeItem *m = IT(it);
    const u8 *a = item_attr(w, it);
    f32 mul = a ? ItemAttr_x4_throw_speed_mul(a) : 1.0F;
    m->intangible = 0;                   // it_802756E0: xD0C
    if (a && !(m->flags & MIT_LIFE)) m->flags |= MIT_LIFE;   // it_8026B390 (it isn't an enemy)
    Vec3 *v = &it->kin.ch[KIN_SELF];
    v->x = vel.x * mul;
    v->y = vel.y * mul;
    v->z = vel.z * mul;
    if (!(sm_absf(v->x) < 0.00001F) || m->facing == 0.0F) m->facing = v->x >= 0.0F ? 1.0F : -1.0F;
    it->posture.facing = m->facing < 0.0F ? -1 : 1;
    if (a && ItemAttr_x1_3(a)) m->rot.y = (f32)(MELEE_PI_2 * (f64)m->facing);   // xDC8.x19
    // sp3C: the holder's part carries the attach bone's offset back to the item's root
    Entity *f = m->holder >= 0 ? &w->entities[m->holder] : NULL;
    if (f && hangs_by_attach(w, it)) {
        Vec3 back = melee_item_attach_back(w, it);
        s32 nj = melee_char(w, f)->skel.njoints, part = m->hold_part >= 0 && m->hold_part < nj ? m->hold_part : 0;
        Vec3 p54 = melee_joint_point(w, f, part, back), p48 = melee_joint_point(w, f, part, v3(0.0F, 0.0F, 0.0F));
        pos.x += p54.x - p48.x;
        pos.y += p54.y - p48.y;
    }
    it->posture.pos = it->posture.pos_prev = v3(pos.x, pos.y, 0.0F);
}

// ref: item.c:Item_8026AD20 (a throw: it_802731E0, ItemAttr.x70 -> Item.xD74) and Item_8026ABD8 / Item_8026AC74 (a drop:
// it_802731A4, x74 -> xD78), before the item's motion is set; silenced with the pick-up sound (xDCD_b2)
static void release_sound(World *w, Entity *it, bool thrown)
{
    const u8 *a = item_attr(w, it);
    if (a && !(IT(it)->flags & MIT_NO_SFX)) melee_sfx_item_play(w, it, thrown ? ItemAttr_x70(a) : ItemAttr_x74(a), 0x7F, 0x40);
}

void melee_item_release(World *w, Entity *it, Vec3 pos, Vec3 vel, f32 mul, u32 how)
{
    MeleeItem *m = IT(it);
    const MeleeItemDef *def = melee_item_def(w, it);
    if (how != MELEE_RELEASE_LET_GO) release_sound(w, it, how == MELEE_RELEASE_THROW);   // (it_8027429C plays none)
    m->throw_mul = mul;                  // xC44
    if (how == MELEE_RELEASE_PLACE || how == MELEE_RELEASE_LET_GO) {
        // it_80273B50: at the holder's part
        // it_80273B50: the holder's part's point at the attach offset; release_motion's own offset is it_80273748's
        Entity *f = m->holder >= 0 ? &w->entities[m->holder] : NULL;
        Vec3 p = it->posture.pos;
        if (f) {
            s32 nj = melee_char(w, f)->skel.njoints, part = m->hold_part >= 0 && m->hold_part < nj ? m->hold_part : 0;
            p = melee_joint_point(w, f, part, hangs_by_attach(w, it) ? melee_item_attach_back(w, it) : v3(0.0F, 0.0F, 0.0F));
        }
        s32 holder = m->holder;
        m->holder = -1;   // (so release_motion adds no offset of its own)
        release_motion(w, it, p, vel);
        m->holder = holder;
        if (how == MELEE_RELEASE_PLACE && def && def->dropped) def->dropped(w, it);
    } else {
        release_motion(w, it, pos, vel);
        if (how == MELEE_RELEASE_THROW) {
            if (def && def->thrown) def->thrown(w, it);
        } else if (def && def->dropped) {
            def->dropped(w, it);
        }
    }
    release_common(w, it, how == MELEE_RELEASE_LET_GO);
}

// ref: it_26B1.c:it_8026B1D4
f32 melee_item_hit_damage(const World *w, const Entity *it, const Hitbox *hb)
{
    f32 d = hb->damage;
    if (!(melee_citem(it)->flags & MIT_THROWN)) return d;
    const Vec3 *v = &it->kin.ch[KIN_SELF];
    f32 sp = sm_sqrtf(v->x * v->x + v->y * v->y + v->z * v->z);
    const u8 *c = itco(w);
    d += sp * ItemCommonData_x80_float(c, 5);
    d += ItemCommonData_x80_float(c, 6);
    if (d <= 1.0F) d = 1.0F;
    return d;
}

void melee_item_bounce_off_victim(const World *w, Entity *it)
{
    const u8 *c = itco(w);
    Vec3 *v = &it->kin.ch[KIN_SELF];
    v->x *= ItemCommonData_x58_float(c);
    v->y = (v->y * ItemCommonData_x5C_float(c)) + ItemCommonData_x60_float(c);
}

// --- the state animation frame (HSD_JObjAnimAll on the item, lbGetJObjCurrFrame) ------------------------

// The end frame of an item state's animation: that of the first AObj in the tree (lbFindJObjWithAObj: the joint, then
// its child, then its next; lbGetJObjCurrFrame reads that AObj's frame, Item.x5CC), with its loop flag (AOBJ_ANIM_LOOP).
static bool anim_first(const DataArena *a, DataAddr aj, f32 *end, bool *loop, int depth)
{
    if (!aj || depth > 64) return false;
    const u8 *j = data_ptr(a, aj);
    DataAddr ao = be_u32(j + 8);
    if (ao) {
        const u8 *o = data_ptr(a, ao);
        *end = be_f32(o + 4);
        *loop = (be_u32(o) & (1u << 29)) != 0;
        return true;
    }
    return anim_first(a, be_u32(j), end, loop, depth + 1) || anim_first(a, be_u32(j + 4), end, loop, depth + 1);
}
static f32 anim_end(const DataArena *a, DataAddr aj, bool *loop, int depth)
{
    f32 end = 0.0F;
    anim_first(a, aj, &end, loop, depth);
    return end;
}

void melee_item_anim_advance(World *w, Entity *it)
{
    MeleeItem *m = IT(it);
    const MeleeItemDef *def = melee_item_def(w, it);
    const MeleeArticle *ar = melee_item_article(w, it);
    if (!def || !def->anim_frames || !ar || m->msid < 0 || m->msid >= def->nstates) return;
    s32 desc = m->desc_override ? m->desc_override - 1 : def->descs ? def->descs[m->msid] : m->msid;
    if (desc < 0 || desc >= MELEE_ITEM_STATES || !ar->has_anim[desc]) {
        // a state with no animation (Mr. Game & Watch's air trampoline, anim_frames 2) still counts Item.x5CC
        if (def->anim_frames == 2) m->anim_frame += m->anim_rate;
        return;
    }
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    DataAddr states = Article_xC_itemStates_v(data_ptr(a, ar->article));
    const u8 *sd = data_ptr(a, states + (u32)desc * ItemStateDesc_SIZE);
    bool loop = false;
    f32 end = anim_end(a, ItemStateDesc_x0_anim_joint_v(sd), &loop, 0);
    if (m->desc_restart) m->anim_frame = 0.0F, m->desc_restart = 0;   // HSD_JObjAnimAll after the swap began the new animation
    // ref: aobj.c:HSD_AObjInterpretAnim — a played-out animation stops (AOBJ_NO_ANIM) where its last step left it, past its end
    // (the fan's opening at 1.25 a frame rests at 21.25 of 21: items_harisen)
    if (!loop && m->anim_frame >= end) return;
    f32 f = m->anim_frame + (m->frame_rate != 0.0F ? m->frame_rate : m->anim_rate);
    if (f >= end && loop) f = end > 0.0F ? f - end : end;
    m->anim_frame = f;
}

// ref: lb_00B0.c:lb_8000B09C (it_80272C6C): the state's animation has played to its end (no joint animates any more)
bool melee_item_anim_finished(const World *w, const Entity *it)
{
    const MeleeItem *m = melee_citem(it);
    const MeleeItemDef *def = melee_item_def(w, it);
    const MeleeArticle *ar = melee_item_article(w, it);
    if (!def || !def->anim_frames || !ar || m->msid < 0 || m->msid >= def->nstates) return true;
    s32 desc = m->desc_override ? m->desc_override - 1 : def->descs ? def->descs[m->msid] : m->msid;
    if (desc < 0 || desc >= MELEE_ITEM_STATES || !ar->has_anim[desc]) return true;
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    DataAddr states = Article_xC_itemStates_v(data_ptr(a, ar->article));
    const u8 *sd = data_ptr(a, states + (u32)desc * ItemStateDesc_SIZE);
    bool loop = false;
    f32 end = anim_end(a, ItemStateDesc_x0_anim_joint_v(sd), &loop, 0);
    return !loop && m->anim_frame >= end;
}

// --- the throw states (ref: ftCo_ItemThrow.c) -----------------------------------------------------------

// Fighter_804D6550 (PlCo pData[1]): per item throw state from LightThrowF, {velocity_mul, angle (radians),
// x8 (the throw's xC44 scale)}
static const u8 *throw_table(const World *w, s32 msid)
{
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    DataAddr t = be_u32(data_ptr(a, world_assets(w)->game_words[SM_GAME_MELEE][MELEE_WORD_PDATA]) + 4);
    return data_ptr(a, t + (u32)(msid - MS_LIGHTTHROWF) * 12u);
}

// ref: getAnimSpeed: the smash throws at ftCommonData.x400, all of them at 1 / ItemAttr.x1C_damage_mul
static f32 throw_anim_speed(World *w, Entity *e, s32 msid, const Entity *it)
{
    f32 sp = 1.0F;
    if (msid >= MS_LIGHTTHROWF4) sp *= CD(w, x400);
    const u8 *a = it ? item_attr(w, it) : NULL;
    sp *= 1.0F / (a ? ItemAttr_x1C_damage_mul(a) : 1.0F);
    return sp;
}

// ref: ftCo_80095700: the B throws throw behind
static f32 throw_facing(s32 msid, const Entity *e)
{
    switch (msid) {
    case MS_LIGHTTHROWB: case MS_LIGHTTHROWAIRB: case MS_HEAVYTHROWB: case MS_LIGHTTHROWB4: case MS_LIGHTTHROWAIRB4:
    case MS_HEAVYTHROWB4:
        return -FACING(e);
    default:
        return FACING(e);
    }
}

// ref: ftCo_800957F4
void melee_item_throw_enter(World *w, Entity *e, s32 msid)
{
    Entity *it = melee_held_item(w, e);
    CMD_VAR(e, 0) = 0;
    CMD_VAR(e, 1) = 0;
    H(e)->throw_flags = 0;
    f32 sp = throw_anim_speed(w, e, msid, it);
    MV_F(e, MV_THROW_ANIM_SPD) = sp;
    MV_F(e, MV_THROW_FACING) = throw_facing(msid, e);
    melee_change_motion(w, e, msid, MF_NONE, 0.0F, sp, 0.0F);
    melee_anim_step(w, e);
    H(e)->cb_accessory4 = MCB_ITEM_THROW_ACC;
    melee_item_throw_acc(w, e);
}

// ref: ftCo_80095D5C: the throw's velocity (the script's cmd_vars[0] may give its speed and angle)
static Vec3 throw_velocity(World *w, Entity *e)
{
    const u8 *t = throw_table(w, e->sm.id);
    u32 cv = CMD_VAR(e, 0);
    f32 vel = cv ? 0.01F * (f32)((cv >> 12) & 0x3FF) : 1.0F;
    vel *= ATTR(w, e, item_throw_velocity_multiplier) * be_f32(t);
    f32 angle;
    if (cv) {
        s32 deg = (s32)(cv << 20) >> 20;   // ftCo_ItemThrowCmd.angle: the low 12 bits, signed
        angle = deg == 361 ? be_f32(t + 4) : (f32)deg * (f32)(MELEE_PI / 180.0);
        CMD_VAR(e, 0) = 0;
    } else {
        angle = be_f32(t + 4);
    }
    return v3(MV_F(e, MV_THROW_FACING) * (vel * melee_cosf(angle)), vel * melee_sinf(angle), 0.0F);
}

// ref: ftCo_80095EFC
void melee_item_throw_acc(World *w, Entity *e)
{
    Entity *it = melee_held_item(w, e);
    if (!it) return;
    MeleeHit *h = H(e);
    Vec3 hand = part_point(w, e, IT(it)->hold_part);
    if (!(h->throw_flags & (1 << 3))) {
        MV_F(e, MV_THROW_PREV + 0) = hand.x;
        MV_F(e, MV_THROW_PREV + 4) = hand.y;
        MV_F(e, MV_THROW_PREV + 8) = hand.z;
        return;
    }
    h->throw_flags &= ~(1 << 3);   // ftCheckThrowB3
    Vec3 vel = throw_velocity(w, e);
    f32 scale = 1.0F;
    u32 cv1 = CMD_VAR(e, 1);
    if (cv1) {
        scale = 0.01F * (f32)(cv1 & 0x3FFFFF);
        CMD_VAR(e, 1) = 0;
    }
    scale *= ATTR(w, e, heavy_throw_velocity_multiplier) * be_f32(throw_table(w, e->sm.id) + 8);
    // the hand between last frame's place and this one's, by how far into the frame the script's
    // throw came (cmd_timer)
    f32 fsm = -h->cmd_timer / X(e)->anim_rate;
    Vec3 pos = v3(fsm * (MV_F(e, MV_THROW_PREV + 0) - hand.x) + hand.x, fsm * (MV_F(e, MV_THROW_PREV + 4) - hand.y) + hand.y,
                  0.0F);
    // (ftCommon_8007EBAC: the rumble; pl_8003E978: the stats)
    if (e->sm.id == MS_LIGHTTHROWDROP) melee_item_release(w, it, pos, vel, scale, MELEE_RELEASE_DROP);
    else melee_item_release(w, it, pos, vel, scale, MELEE_RELEASE_THROW);
}

// ref: ftCo_ItemThrow_Anim: the script turns the thrower round (b4); the end: Wait or Fall
static void throw_anim(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (h->throw_flags & (1 << 4)) {
        h->throw_flags &= ~(1 << 4);
        e->posture.facing = -e->posture.facing;
    }
    if (!melee_anim_remaining(e)) melee_idle_enter(w, e);
}

// ref: ftCo_LightThrowDash_Phys (ft_80085030: root motion along the facing, else traction x404, scaled by
// x40C early on)
static void throwdash_phys(World *w, Entity *e)
{
    MeleeExt *x = X(e);
    f32 fr = CD(w, x404) * ATTR(w, e, ground_friction);
    if (x->anim_frame <= CD(w, x408)) fr *= CD(w, x40C);
    if (x->anim_flags & (1u << 31)) e->kin.ch[KIN_GAME2].x = x->transn_off.z * FACING(e) - e->kin.ch[KIN_SELF_GROUND].x;
    else melee_gr_deaccel(e, fr);
    melee_self_from_ground(w, e);
}

// ref: inlineA0: the same throw on the other ground, from the frame and speed it had, the facing kept
static void throw_switch(World *w, Entity *e, s32 msid)
{
    s32 facing = e->posture.facing;
    if (facing != X(e)->facing_prev) e->posture.facing = X(e)->facing_prev;
    melee_change_motion(w, e, msid, MF_GROUND_AIR_COLL, X(e)->anim_frame, MV_F(e, MV_THROW_ANIM_SPD), 0.0F);
    e->posture.facing = facing;
    H(e)->cb_accessory4 = MCB_ITEM_THROW_ACC;
    melee_item_throw_acc(w, e);
}

// ref: ftCo_LightThrow_Coll (ft_800841B8 -> ftCo_80096250): off an edge, the air throw
static void throw_coll(World *w, Entity *e)
{
    if (melee_env_ground(w, e, MELEE_GROUND_STOP, 5)) return;
    melee_to_air(e);   // ftCommon_8007D5D4
    throw_switch(w, e, e->sm.id >= MS_LIGHTTHROWF4 ? e->sm.id + 4 : e->sm.id + 6);
}

// ref: ftCo_LightThrowDashDrop_Coll (ft_80084104): stop at the edge, else Fall
static void throwdash_coll(World *w, Entity *e)
{
    if (!melee_env_ground(w, e, MELEE_GROUND_STOP, 5)) melee_fall_enter(w, e);
}

// ref: ftCo_LightThrowAir_Coll (ft_80082C74 -> ftCo_80096374): landing, the ground throw
static void throwair_coll(World *w, Entity *e)
{
    if (!melee_env_air(w, e, 0, true)) return;
    melee_land_from_air(w, e);   // ftCommon_8007D7FC
    throw_switch(w, e, e->sm.id >= MS_LIGHTTHROWF4 ? e->sm.id - 4 : e->sm.id - 6);
}

// --- the heavy items: the lift, the carry and the heavy throws (ref: ftCo_Lift.c, ftCo_ItemThrow.c) ----------------------------

enum { MS_LIFTWAIT = 174, MS_LIFTWALK1, MS_LIFTWALK2, MS_LIFTTURN };
// Fighter.mv.co.lift (ref: ftCommon/types.h): x0 the walk's step (LiftWalk1 / 2), x4 the turn's frames left, x8 turned
enum { MV_LIFT_STEP = 0x0, MV_LIFT_TURN = 0x4, MV_LIFT_TURNED = 0x8 };

// ref: ftCo_800974C4 (take_dmg_cb): a hit lets the held item go where it is
void melee_heavy_drop(World *w, Entity *e)
{
    Entity *it = melee_held_item(w, e);
    if (it) melee_item_release(w, it, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 0.0F, MELEE_RELEASE_PLACE);
}

// ref: ftCo_80096E68 — the floor is gone: the item let go (Item_8026ABD8) and the fall (ftCo_80090780), or Fall
static void lift_floor_lost(World *w, Entity *e)
{
    Entity *it = melee_held_item(w, e);
    if (it) melee_item_release(w, it, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 0.0F, MELEE_RELEASE_PLACE);
    melee_fall_enter(w, e);   // (ftCo_80090780: Fall with its own flags; the item is gone either way)
}
// ftCo_LiftWait_Coll / LiftWalk / LiftTurn (ft_8008403C: off the edge, ftCo_80096E68)
static void lift_coll(World *w, Entity *e)
{
    if (!melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5)) lift_floor_lost(w, e);
}
// ftCo_HeavyThrow_Coll (ft_800841B8: stop at the edge; no floor, ftCo_80096E68)
static void heavythrow_coll(World *w, Entity *e)
{
    if (!melee_env_ground(w, e, MELEE_GROUND_STOP, 5)) lift_floor_lost(w, e);
}

// ref: ftCo_800958FC — a heavy throw: as ftCo_800957F4, and a hit lets the item go
static void heavythrow_enter(World *w, Entity *e, s32 msid)
{
    melee_item_throw_enter(w, e, msid);
    H(e)->cb_take_dmg = MCB_HEAVY_DROP;
}

// ref: ftCo_80094EA4 — the heavy throws' input: A or B with the stick, or the C-stick; a smash (the stick past the dash's
// threshold within dash_smash_window + x44 frames, up within xD0 + the jump squat, down within xD8) is the 4 throw
static bool heavy_throw_gate(World *w, Entity *e)
{
    if (!melee_held_item(w, e)) return false;
    f32 x, y, tx, ty, angle;
    bool pressed = (IN(e)->pressed & (PAD_A | PAD_B)) != 0;
    if (pressed) {
        x = LSX(e), y = LSY(e);
        tx = (f32)IN(e)->timer_lx, ty = (f32)IN(e)->timer_ly;
        angle = melee_atan2f(y, sm_absf(x));   // ftCo_GetLStickAngle
    } else {
        x = CSX(e), y = CSY(e);
        tx = ty = 0.0F;
        angle = melee_atan2f(y, sm_absf(x));   // ftCo_GetCStickAngle
    }
    s32 msid = e->sm.id;
    f32 r = CD(w, x20_radians);
    if (sm_absf(x) >= CD(w, dash_smash_stick_threshold) && tx < (f32)CD(w, dash_smash_window) + CD(w, x44))
        msid = x * FACING(e) >= 0.0F ? MS_HEAVYTHROWF4 : MS_HEAVYTHROWB4;
    else if (y >= CD(w, xCC) && ty < CD(w, xD0) + ATTR(w, e, jump_startup_time))
        msid = MS_HEAVYTHROWHI4;
    else if (y <= CD(w, xD4) && ty < CD(w, xD8))
        msid = MS_HEAVYTHROWLW4;
    else if (sm_absf(x) >= CD(w, x98) && sm_absf(angle) <= r)
        msid = x * FACING(e) >= 0.0F ? MS_HEAVYTHROWF : MS_HEAVYTHROWB;
    else if (y >= CD(w, attackhi3_stick_threshold_y) && angle > r)
        msid = MS_HEAVYTHROWHI;
    else if (y <= CD(w, xB0) && angle < -r)
        msid = MS_HEAVYTHROWLW;
    else if (pressed)
        msid = MS_HEAVYTHROWF;
    if (msid == e->sm.id) return false;
    heavythrow_enter(w, e, msid);
    return true;
}

// ref: ftCo_80096D9C / the LiftWalk's end — LiftWait (no animation of its own: the pose stays)
static void lift_wait_enter(World *w, Entity *e, u32 mflags)
{
    if (mflags == MF_NONE) MV_I(e, MV_LIFT_STEP) = 0;   // (ftCo_80096D9C clears the step; the walk's end keeps it)
    melee_change_motion(w, e, MS_LIFTWAIT, mflags, 0.0F, 1.0F, 0.0F);
    H(e)->cb_take_dmg = MCB_HEAVY_DROP;
}

// ref: ftCo_80096EF8 / ftCo_80096F48 — the stick forward past ftCommonData.x228: a step, LiftWalk1 and LiftWalk2 in turn
static bool lift_walk_gate(World *w, Entity *e)
{
    if (!(LSX(e) * FACING(e) >= CD(w, x228))) return false;
    s32 msid = MV_I(e, MV_LIFT_STEP) ? MS_LIFTWALK2 : MS_LIFTWALK1;
    MV_I(e, MV_LIFT_STEP) ^= 1;
    melee_change_motion(w, e, msid, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    H(e)->cb_take_dmg = MCB_HEAVY_DROP;
    return true;
}

// ref: ftCo_LiftTurn_Anim — TransN turns 180 / x230 degrees a frame (ftPartGetRotZ reads its y); halfway the facing flips, TopN
// faces the new way and TransN's turn is mirrored; at the end, LiftWait
static void lift_turn_anim(World *w, Entity *e)
{
    s32 j = melee_part_joint(w, e, FTPART_TRANSN);
    f32 frames = CD(w, x230);
    MV_F(e, MV_LIFT_TURN) -= 1.0F;
    // (x2222_b6, a fighter whose model doesn't turn so, is none of the simulated ones)
    e->pose.bone[j].r[1] = 0.017453292F * (180.0F / frames) + e->pose.bone[j].r[1];
    if (!MV_I(e, MV_LIFT_TURNED) && MV_F(e, MV_LIFT_TURN) <= 0.5F * frames) {
        f32 f = e->pose.bone[j].r[1];
        e->posture.facing = -e->posture.facing;
        e->pose.bone[0].r[1] = (f32)(MELEE_PI_2 * (f64)e->posture.facing);   // ftPartSetRotY(fp, TopN, pi/2 * facing)
        e->pose.bone[j].r[1] = -f;
        e->kin.ch[KIN_SELF_GROUND].x = -e->kin.ch[KIN_SELF_GROUND].x;
        MV_I(e, MV_LIFT_TURNED) = 1;
    }
    if (MV_F(e, MV_LIFT_TURN) <= 0.0F) lift_wait_enter(w, e, MF_KEEP_IK);
}

// ref: ftCo_800970E0 / ftCo_80097130 — the stick back past x22C: the turn (x230 frames)
static bool lift_turn_gate(World *w, Entity *e)
{
    if (!(LSX(e) * FACING(e) <= CD(w, x22C))) return false;
    MV_F(e, MV_LIFT_TURN) = CD(w, x230);
    MV_I(e, MV_LIFT_TURNED) = 0;
    melee_change_motion(w, e, MS_LIFTTURN, MF_KEEP_IK, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    H(e)->cb_take_dmg = MCB_HEAVY_DROP;
    lift_turn_anim(w, e);
    return true;
}

static void lift_wait_anim(World *w, Entity *e) { (void)w, (void)e; }
// ref: ftCo_LiftWait_IASA
static void lift_wait_iasa(World *w, Entity *e)
{
    if (heavy_throw_gate(w, e) || lift_turn_gate(w, e)) return;
    lift_walk_gate(w, e);
}
// ref: ftCo_LiftWalk_Anim: the step's end, another step or LiftWait
static void lift_walk_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e) && !lift_walk_gate(w, e)) lift_wait_enter(w, e, MF_KEEP_IK);
}
static void lift_move_iasa(World *w, Entity *e) { heavy_throw_gate(w, e); }   // ftCo_LiftWalk_IASA / ftCo_LiftTurn_IASA
// ref: ftCo_LiftWalk_Phys (ft_80085088 -> ft_800850E0): the root motion along the floor, else friction
static void lift_walk_phys(World *w, Entity *e)
{
    if (X(e)->anim_flags & (1u << 31)) e->kin.ch[KIN_SELF_GROUND].x = X(e)->transn_off.z * FACING(e);
    else melee_gr_deaccel(e, ATTR(w, e, ground_friction));
    melee_self_from_ground(w, e);
}

static const MeleeStateDef kLiftStates[MS_LIFTTURN - MS_LIFTWAIT + 1] = {
    { { "LiftWait", MS_LIFTWAIT, -1, lift_wait_anim, lift_wait_iasa, melee_phys_ground_friction, lift_coll }, -1, MOVE_DEFAULT },
    { { "LiftWalk1", MS_LIFTWALK1, -1, lift_walk_anim, lift_move_iasa, lift_walk_phys, lift_coll }, 90, MOVE_DEFAULT },
    { { "LiftWalk2", MS_LIFTWALK2, -1, lift_walk_anim, lift_move_iasa, lift_walk_phys, lift_coll }, 91, MOVE_DEFAULT },
    { { "LiftTurn", MS_LIFTTURN, -1, lift_turn_anim, lift_move_iasa, melee_phys_ground_friction, lift_coll }, -1, MOVE_DEFAULT },
};

// --- catching an item (ref: ftpickupitem.c, ftCo_Attack100.c:ftCo_800D7100) ------------------------------
// A fighter takes an item that is in reach and "grabbable" (Item_IsGrabbable: xDC8.x15 and a picked_up logic).
// Of our kinds that is a thrown fighter's item: it needs both the picked_up and the thrown logic (Samus's Charge
// Shot hangs from her hand with only the first, Peach's Toad is not thrown).

// ref: Item_IsGrabbable (+ the held check: it_802742F4 clears x15 while held)
static bool item_grabbable(const World *w, const Entity *it)
{
    const MeleeItemDef *def = melee_item_def(w, it);
    const MeleeItem *m = melee_citem(it);
    if (!def || !def->picked_up || (m->flags & MIT_HELD) || (m->flags & MIT_HIDDEN)) return false;
    if (m->article >= MELEE_ART_COMMON) return (m->flags & MIT_LIFE) != 0;   // a common item: xDC8.x15 (it_8026B390)
    return def->thrown != NULL;
}

// ref: ftpickupitem_800942A0 — the nearest grabbable item of the kinds `flags` names (bit 0 light, bit 1 heavy) whose
// position (it_8026B344: its facing * ItemAttr.x30 + pos) plus its grab range (ItemAttr.x38) touches the fighter's
// box from the pick-up offsets (ftData.x40: the ground's or the air's light item box, the ground's heavy one).
enum { PICK_LIGHT = 1, PICK_HEAVY = 2 };
static Entity *pickup_find(World *w, Entity *e, u32 flags)
{
    bool holding = melee_held_item(w, e) != NULL;
    const MeleeChar *c = melee_char(w, e);
    f32 best = 30000.0F;
    Entity *found = NULL;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *it = &w->entities[i];
        if (it->kind != SM_KIND_ARTICLE || it->game != SM_GAME_MELEE || !item_grabbable(w, it)) continue;
        bool heavy = item_heavy(w, it);
        if (!(flags & (heavy ? PICK_HEAVY : PICK_LIGHT))) continue;
        if (holding && !melee_itco_heals(w, it, NULL)) continue;   // fp->item_gobj == NULL || it_8026B4F0 (a healing item)
        // gr_light_offset / air_light_offset, or gr_heavy_offset in either situation
        const f32 *box = c->pickup + (heavy ? 4 : e->situation == SM_GROUND ? 0 : 8);
        f32 x0 = FACING(e) * box[0] + e->posture.pos.x, y0 = e->posture.pos.y + box[1], x1 = box[2], y1 = box[3];
        const MeleeItem *m = melee_citem(it);
        f32 ix = m->facing * m->grab_off[0] + it->posture.pos.x, iy = it->posture.pos.y + m->grab_off[1];   // it_8026B344
        f32 xr = m->grab_rng[0], yr = m->grab_rng[1];                                                          // itGetGrabRangeX / Y
        if (x0 - x1 - xr < ix && xr + (x0 + x1) > ix && y0 - y1 - yr < iy && yr + (y0 + y1) > iy) {
            f32 dx = ix - x0, dy = iy - y0, d = dx * dx + dy * dy;
            if (d < best) best = d, found = it;
        }
    }
    return found;
}

// ref: ftpickupitem_800948A8 (the item becomes the fighter's, the hand closes round it; Item_8026AB54 hangs it
// from ftData.x8->x10, a heavy one from x11 with the fighter's lift voice, FtSFX.x2C)
static void pickup_give(World *w, Entity *e, Entity *it)
{
    if (melee_held_item(w, e)) {
        // fp->x1978: a healing item taken while holding one, eaten at the catch's end (the hand and its item stay)
        pickup_sound(w, it);
        give(w, it, e, melee_char(w, e)->item_part, false);
        return;
    }
    bool heavy = item_heavy(w, it);
    melee_item_give(w, it, e, heavy ? melee_char(w, e)->heavy_part : melee_char(w, e)->item_part);
    melee_hand_on_pickup(w, e, it, true);   // ftpickupitem_80094818(gobj, true)
    if (heavy) melee_sfx_play_track(w, e, melee_sfx_field(w, e, 0x2C), 127, 64, MSFX_TR_VOICE);   // ft_800881D8
}

// fp->x1978 (a healing item caught while holding another) or else fp->item_gobj
static Entity *caught_item(World *w, Entity *e)
{
    s32 me = entity_index(w, e);
    Entity *held = melee_held_item(w, e);
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *it = &w->entities[i];
        if (it == held || it->kind != SM_KIND_ARTICLE || it->game != SM_GAME_MELEE) continue;
        const MeleeItem *m = melee_citem(it);
        if (m->holder == me && (m->flags & MIT_HELD) && melee_itco_heals(w, it, NULL)) return it;
    }
    return held;
}

// ref: ftpickupitem_8009447C — an item used when caught (ItemAttr.x0_78 == 5): the healing ones are eaten (Fighter_8006CF5C: the
// heal added to dmg.x18F0, unless the fighter is out of stamina) and gone (Item_8026A8EC). The rest of the use-5 kinds (the Warp
// Star, the Hammer, the Bunny Hood, the Metal Box, the Cloaking Device) are not simulated.
static void eat(World *w, Entity *e, Entity *it)
{
    s32 heal = 0;
    if (!melee_itco_heals(w, it, &heal)) return;
    MeleeHit *h = H(e);
    s32 t = (s32)h->heal + heal;
    h->heal = (u16)(t > 0xFFFF ? 0xFFFF : t < 0 ? 0 : t);
    if (melee_held_item(w, e) == it) set_held(w, e, NULL);
    melee_item_destroy(w, it);
}

// ref: ftpickupitem_80094790 (-> ftpickupitem_80094694: the state, one animation step). HeavyGet's speed is
// ftCo_CalcYScaledKnockback(1, x34_scale.y, ...): 1 at the fighters' own scale (no size-changing item is made).
static void lift_wait_enter(World *w, Entity *e, u32 mflags);
bool melee_pickup_try(World *w, Entity *e)
{
    Entity *it = pickup_find(w, e, PICK_LIGHT | PICK_HEAVY);
    if (!it) return false;
    bool heavy = item_heavy(w, it);
    H(e)->throw_flags = 0;
    melee_change_motion(w, e, heavy ? MS_HEAVYGET : MS_LIGHTGET, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    if (heavy) H(e)->cb_take_dmg = MCB_HEAVY_DROP;   // ftCo_800974C4 (the light catch's ftpickupitem_80094DF8 is not kept)
    return true;
}

// ref: ftpickupitem_Anim: the script's throw flag b3 (ftCheckThrowB3) is the moment the hand closes; at the end a
// light catch eats a healing item, a heavy one goes on to LiftWait (ftCo_80096D9C)
static void pickup_anim(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    bool heavy = e->sm.id == MS_HEAVYGET;   // mv.co.itemget.x0
    if (h->throw_flags & (1 << 3)) {
        h->throw_flags &= ~(1 << 3);
        Entity *it = pickup_find(w, e, heavy ? PICK_HEAVY : PICK_LIGHT);
        if (it) pickup_give(w, e, it);
    }
    if (!melee_anim_remaining(e)) {
        Entity *it = caught_item(w, e);
        if (it && !heavy) eat(w, e, it);   // ftpickupitem_8009447C
        if (it && heavy) {
            // (Donkey Kong's own heavy carry, x2222_b0 -> ftDk_MS_341_800DF980, is not made: he lifts as the others do)
            lift_wait_enter(w, e, MF_NONE);
            return;
        }
        melee_idle_enter(w, e);
    }
}

// ref: ftpickupitem_Coll: ft_800841B8(gobj, ftpickupitem_80094D90): off the floor, Fall
static void pickup_coll(World *w, Entity *e)
{
    if (!melee_env_ground(w, e, MELEE_GROUND_STOP, 5)) melee_fall_enter(w, e);
}

// ref: ftCo_800D705C / ftCo_800D7100's input: no item held, a shield button held with A pressed, not spent, the
// A press not within ftCommonData.x1C frames of the one before
static bool air_catch_input(World *w, Entity *e)
{
    const MeleeExt *x = melee_cext(e);
    return !melee_held_item(w, e) && (x->in.held[0] & PAD_LR) && (x->in.pressed & PAD_A) && !x->air_item_used &&
           (s32)x->in.prev_a >= CD(w, x1C);
}

// ref: ftCo_800D7100 -> fn_800D6F58
static bool item_catch(World *w, Entity *e)
{
    if (!air_catch_input(w, e)) return false;
    Entity *it = pickup_find(w, e, PICK_LIGHT);
    if (!it) return false;
    pickup_give(w, e, it);
    X(e)->air_item_used = 1;   // x2224_b1 (the catch's effect, efAsync 0x422, is presentation)
    return true;
}
// ftCo_800D7100, then ftCo_800C3B10 (the air catch: Link's and Young Link's Z-air) where the game's gates have them in turn
bool melee_gate_item_catch(World *w, Entity *e)
{
    if (item_catch(w, e)) return true;
    const MeleeSpecials *sp = melee_specials(w, e);
    return sp && sp->air_gate && sp->air_gate(w, e);
}

// ref: ftCo_800D705C
bool melee_gate_item_catch_open(World *w, Entity *e)
{
    if (!air_catch_input(w, e)) return false;
    X(e)->catch_window = (s16)CD(w, x414);
    return true;
}

// ref: ftCo_800D71D8 (Fighter_procAnim, after the animation step)
void melee_item_catch_window(World *w, Entity *e)
{
    MeleeExt *x = X(e);
    if (!x->catch_window) return;
    Entity *it = pickup_find(w, e, PICK_LIGHT);
    x->catch_window--;
    if (!x->catch_window) x->air_item_used = 1;
    if (it) {
        pickup_give(w, e, it);
        x->air_item_used = 1;
        x->catch_window = 0;
    }
}

// --- the swing items' attacks (ref: ft/ftswing.c, ft_0CD1.c, ft_0CD3.c, ftstarrodswing.c, ftlipstickswing.c) ----------------------
// A held item swung (ItemAttr.x0_78 == 2): the jab, the forward tilt, the forward smash and the dash attack become the kind's
// Swing1 / Swing3 / Swing4 / SwingDash (ftCo_MS_SwordSwing1 = 120 .. LipstickSwingDash = 143, four a kind in lbl_803C6D70's
// order sword, bat, parasol, fan, star rod, lip's stick; their moves FtMoveId_SwordSwing1 = 63 on), their animation rate
// Fighter_804D654C[kind][attack] (PlCo pData[2]).
// The hits are the fighter's own script's (on the item's bone); the hand lets go of its hold pose for the swing.

enum { MS_SWING_FIRST = 120, MS_SWING_LAST = 143 };
// Fighter.mv.co.swing: A still held since the swing began +0, the attack (0 jab, 1 tilt, 2 smash, 4 dash) +4, the fan's x8 +8
enum { MV_SWING_A = 0x0, MV_SWING_ATTACK = 0x4, MV_SWING_X8 = 0x8 };

// ref: ftswing.c:fn_800CCEC4 — the swing kind of an ItemKind (-1: not one)
static s32 swing_kind(s32 kind)
{
    switch (kind) {
    case 12: return 0;   // the Beam Sword
    case 11: return 1;   // the Home-Run Bat
    case 13: return 2;   // the parasol
    case 24: return 3;   // the fan
    case 22: return 4;   // the Star Rod
    case 23: return 5;   // the Lip's Stick
    default: return -1;
    }
}

// ref: ft_0CD1.c:ft_800CD31C (take_dmg_cb), ftCo_800CD1BC's end: OnItemPickup(gobj, 1)
void melee_swing_hit(World *w, Entity *e)
{
    Entity *it = melee_held_item(w, e);
    if (it) melee_hand_on_pickup(w, e, it, true);
}

// ref: ftswing.c:ftCo_Attack_800CCF58 -> ft_0CD1.c:ftCo_800CD140 — the swing: its motion (the parasol's keeps its own flag
// Ft_MF_SkipParasol) at the attack's rate, the first animation step at once (ftAnim_8006EBA4), the hand let go (OnItemDrop(1))
static bool swing_enter(World *w, Entity *e, s32 attack)
{
    Entity *it = melee_held_item(w, e);
    s32 sk = it ? swing_kind(it->art.kind) : -1;
    if (sk < 0 || attack == 3) return false;   // (Swing42: Captain Falcon's own motions; the jab's second press only)
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    DataAddr t = be_u32(data_ptr(a, world_assets(w)->game_words[SM_GAME_MELEE][MELEE_WORD_PDATA]) + 8);   // pData[2]
    f32 rate = be_f32(data_ptr(a, t + (u32)(sk * 5 + attack) * 4u));
    s32 msid = MS_SWING_FIRST + 4 * sk + (attack == 4 ? 3 : attack);
    MeleeHit *h = H(e);
    if (sk == 3) {   // ftCo_800CD5A8: the fan's cmd_vars[0] and x8
        CMD_VAR(e, 0) = 0;
        MV_F(e, MV_SWING_X8) = 0.0F;
    } else if (sk >= 4) {   // ftCo_800CD82C / ftCo_800CDAB4: the shot's sound and kind words
        CMD_VAR(e, 0) = 540000;
        CMD_VAR(e, 1) = 0;
    }
    h->throw_flags = 0;
    melee_change_motion(w, e, msid, sk == 2 ? (1u << 10) : MF_NONE, 0.0F, rate, 0.0F);
    melee_anim_step(w, e);
    MV_I(e, MV_SWING_A) = 1;
    MV_I(e, MV_SWING_ATTACK) = attack;
    hand_on_drop(w, e, true);
    h->cb_take_dmg = sk == 3 ? MCB_FAN_HIT : MCB_SWING_HIT;
    if (sk == 3) h->cb_deal_dmg = MCB_FAN_DEAL;   // ft_800CD65C
    if (sk >= 4) h->cb_accessory4 = MCB_SHOT_ACC;   // ft_800CD914 / ft_800CDB9C
    return true;
}

// ref: ft_0CD3.c:ft_800CD604 — the fan's take_dmg_cb (and its swing off the floor): its own scale, its close, the hold back
void melee_fan_hit(World *w, Entity *e)
{
    Entity *it = melee_held_item(w, e);
    if (!it) return;
    melee_itco_fan_grow(w, it, false);    // it_8029282C
    melee_itco_fan_open(w, it, 6, 1.0F);  // it_80292A28
    melee_hand_on_pickup(w, e, it, true);
}
// ref: ft_0CD3.c:ft_800CD65C — the fan's deal_dmg_cb: it grows (it_802927E8) for ftCommonData.x5A0 frames
void melee_fan_deal(World *w, Entity *e)
{
    Entity *it = melee_held_item(w, e);
    if (!it) return;
    melee_itco_fan_grow(w, it, true);
    MV_F(e, MV_SWING_X8) = CD(w, x5A0);
}

// ref: ft_0CD3.c:ftCo_HarisenSwing_Anim — the growth's countdown, then the opening its script asks for (cmd_vars[0] 1: by the
// attack, at the swing's rate; 2: the close)
static void fan_anim(World *w, Entity *e)
{
    Entity *it = melee_held_item(w, e);
    if (it) {
        if (MV_F(e, MV_SWING_X8) > 0.0F) {
            MV_F(e, MV_SWING_X8) -= 1.0F;
            if (MV_F(e, MV_SWING_X8) <= 0.0F || !melee_anim_remaining(e)) melee_itco_fan_grow(w, it, false);
        }
        if (CMD_VAR(e, 0) == 1) {
            static const s8 kOpen[5] = { 3, 4, 5, 5, 4 };
            s32 a = MV_I(e, MV_SWING_ATTACK);
            if (a >= 0 && a < 5) melee_itco_fan_open(w, it, kOpen[a], X(e)->anim_rate);
            CMD_VAR(e, 0) = 0;
        }
        if (CMD_VAR(e, 0) == 2) {
            melee_itco_fan_open(w, it, 6, 1.0F);
            CMD_VAR(e, 0) = 0;
        }
    }
}

// ref: ftCo_800CD1BC — its end: Wait, the hold back
static void swing_anim(World *w, Entity *e)
{
    if (e->sm.id >= 132 && e->sm.id <= 135) fan_anim(w, e);   // ftCo_HarisenSwing_Anim
    if (melee_anim_remaining(e)) return;
    melee_wait_enter(w, e, 0.0F);   // ft_8008A2BC
    melee_swing_hit(w, e);
}
// ref: ftCo_800CD204 — A let go ends the chain; Swing42 (throw_flags b3 with A held) is Captain Falcon's
static void swing_interrupt(World *w, Entity *e)
{
    if (!(IN(e)->held[0] & PAD_A)) MV_I(e, MV_SWING_A) = 0;
    if ((H(e)->throw_flags & (1 << 3)) && MV_I(e, MV_SWING_A))
        item_warn(w, 0x30, "Captain Falcon's Swing42 (his own motions) is not simulated");
}
// ref: ftCo_800CD278 — ft_80084FA8, the dash's ft_80085030 with x420 x the traction
static void swing_phys(World *w, Entity *e)
{
    MeleeExt *x = X(e);
    f32 fr = ATTR(w, e, ground_friction);
    if (MV_I(e, MV_SWING_ATTACK) != 4) {
        if (sm_absf(e->kin.ch[KIN_SELF_GROUND].x) > ATTR(w, e, walk_max_vel)) fr *= CD(w, friction_when_above_walk_speed);
    } else {
        fr = CD(w, x420) * fr;
    }
    if (x->anim_flags & (1u << 31)) e->kin.ch[KIN_GAME2].x = x->transn_off.z * FACING(e) - e->kin.ch[KIN_SELF_GROUND].x;
    else melee_gr_deaccel(e, fr);
    melee_self_from_ground(w, e);
}
// ref: ftCo_800CD2C4(ft_800CD31C) — off the floor: the hold back, Fall
static void swing_coll(World *w, Entity *e)
{
    if (melee_env_ground(w, e, MELEE_GROUND_STOP, 5)) return;
    if (e->sm.id >= 132 && e->sm.id <= 135) melee_fan_hit(w, e);   // ftCo_HarisenSwing_Coll: ft_800CD604
    else melee_swing_hit(w, e);
    melee_fall_enter(w, e);
}

#define SW(id, name) [(id) - MS_SWING_FIRST] = { { name, id, -1, swing_anim, swing_interrupt, swing_phys, swing_coll }, (id) - 12, (id) - 57 }
static const MeleeStateDef kSwingStates[MS_SWING_LAST - MS_SWING_FIRST + 1] = {
    SW(120, "SwordSwing1"), SW(121, "SwordSwing3"), SW(122, "SwordSwing4"), SW(123, "SwordSwingDash"),
    SW(124, "BatSwing1"), SW(125, "BatSwing3"), SW(126, "BatSwing4"), SW(127, "BatSwingDash"),
    SW(128, "ParasolSwing1"), SW(129, "ParasolSwing3"), SW(130, "ParasolSwing4"), SW(131, "ParasolSwingDash"),
    SW(132, "HarisenSwing1"), SW(133, "HarisenSwing3"), SW(134, "HarisenSwing4"), SW(135, "HarisenSwingDash"),
    SW(136, "StarRodSwing1"), SW(137, "StarRodSwing3"), SW(138, "StarRodSwing4"), SW(139, "StarRodSwingDash"),
    SW(140, "LipstickSwing1"), SW(141, "LipstickSwing3"), SW(142, "LipstickSwing4"), SW(143, "LipstickSwingDash"),
};
#undef SW

// --- the shot items' attacks (ref: ft_0CDD.c ftCo_Attack_800CDD14 / ftCo_800CDDA0, ft_0CDF.c the Ray Gun's) ------------------------
// A held item shot (ItemAttr.x0_78 == 3): the jab, the forward tilt, the forward smash (empty: a smash throw) and the neutral and
// forward aerials shoot it. The Ray Gun: LGunShoot (148), LGunShootAir, LGunShootEmpty, LGunShootAirEmpty (ftCo_SM_LGunShoot = 138 ..,
// FtMoveId_LGunShoot = 88); the ray leaves on the script's throw flag (melee_itco_lgun_acc).

enum { MS_LGUNSHOOT = 148, MS_LGUNSHOOTAIR, MS_LGUNSHOOTEMPTY, MS_LGUNSHOOTAIREMPTY };
#define LGUN_KEEP_MF 0x0C4C5080u   // the situation change's flags (ftCo_800CE0CC / ftCo_800CE14C)

// ref: ftCo_800CDF5C (on the floor) / ftCo_800CE010 (in the air)
static void lgun_enter(World *w, Entity *e, bool air)
{
    Entity *it = melee_held_item(w, e);
    H(e)->throw_flags = 0;
    bool empty = melee_itco_empty(it);
    s32 msid = air ? (empty ? MS_LGUNSHOOTAIREMPTY : MS_LGUNSHOOTAIR) : (empty ? MS_LGUNSHOOTEMPTY : MS_LGUNSHOOT);
    melee_change_motion(w, e, msid, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);   // ftAnim_8006EBA4
    if (air) melee_clamp_air_drift(w, e);
    H(e)->cb_accessory4 = MCB_LGUN_ACC;
    if (it) melee_itco_lgun_shoot(w, it);   // it_8028E938
}

// --- the Fire Flower: FireFlowerShoot (152) / FireFlowerShootAir (ftCo_SM_FireFlowerShoot = 142, FtMoveId_FireFlowerShoot = 89),
// ref: ft_0CE3.c. The script's throw flag b0 starts the stream: a flame every ftCommonData.x5A8 frames and its sound every x5AC, the
// animation held (rate 0) until at least x5A4 flames are out, A was let go and not pressed again for x5B0 frames. Flags b3 / b4 open
// and close the flower.
enum { MS_FFSHOOT = 152, MS_FFSHOOTAIR };
// Fighter.mv.co.itemthrow: the flame timer +0, the sound timer +4, the flames +8, A let go +0xC, frames since A +0x10, streaming +0x14
enum { MV_FF_FLAME = 0x0, MV_FF_SFX = 0x4, MV_FF_COUNT = 0x8, MV_FF_LET_GO = 0xC, MV_FF_SINCE_A = 0x10, MV_FF_ON = 0x14 };
#define FF_KEEP_MF 0x0C4C5880u   // the situation change's flags (ft_800CE528 / ft_800CE5A0)

// ref: ftCo_800CE3E0 (on the floor) / ftCo_800CE480 (in the air)
static void ff_enter(World *w, Entity *e, bool air)
{
    H(e)->throw_flags = 0;
    MV_F(e, MV_FF_FLAME) = CD(w, x5A8);
    MV_F(e, MV_FF_SFX) = CD(w, x5AC);
    MV_I(e, MV_FF_COUNT) = 0;
    MV_I(e, MV_FF_LET_GO) = 0;
    MV_F(e, MV_FF_SINCE_A) = 0.0F;
    MV_I(e, MV_FF_ON) = 0;
    melee_change_motion(w, e, air ? MS_FFSHOOTAIR : MS_FFSHOOT, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);   // ftAnim_8006EBA4
    if (air) melee_clamp_air_drift(w, e);
    H(e)->cb_accessory4 = MCB_FFLOWER_ACC;
    H(e)->cb_take_dmg = MCB_FFLOWER_HIT;
}

// ref: ftCo_800CE620 — hit: the flower closes
void melee_fflower_hit(World *w, Entity *e) { melee_itco_fflower_close(w, melee_held_item(w, e)); }

// ref: ftCo_800CE650's sound: the root's 0x3FF and sound 0xEE, or empty, the muzzle's dust 0x405 and 0xEF
static void ff_sound(World *w, Entity *e, Entity *it)
{
    f32 facing = FACING(e);
    if (!melee_itco_empty(it)) {
        melee_gfx_at(w, e, 0x3FF, melee_joint_point(w, e, 0, v3(0.0F, 0.0F, 0.0F)), facing, 0.0F);
        melee_sfx_play(w, e, 0xEE, 0x7F, 0x40);
    } else {
        const MeleeChar *c = melee_char(w, e);
        melee_gfx_at(w, e, 0x405, melee_joint_point(w, e, c->item_part, v3(0.0F, 5.5F, 2.5F)), 0.0F, 0.0F);   // it_80292EF8's muzzle
        melee_sfx_play(w, e, 0xEF, 0x7F, 0x40);
    }
}
// ... and its flame: at the muzzle (it_80292EF8 in the hand's frame, ftCo_800CDE94), every x5B4th a new attack instance
static void ff_flame(World *w, Entity *e, Entity *it)
{
    const MeleeChar *c = melee_char(w, e);
    Vec3 at = melee_joint_point(w, e, c->item_part, v3(0.0F, 5.5F, 2.5F));
    if (!melee_itco_empty(it)) melee_itco_fflower_flame(w, it, e, at, FACING(e));   // (empty: the rumble, ftCommon_8007ECD4)
    s32 n = ++MV_I(e, MV_FF_COUNT), every = CD(w, x5B4);
    if (every > 0 && every - 1 == n % every) melee_new_attack_instance(w, e);   // ft_800892A0 / ft_80089824
}

// ref: ft_0CE3.c:ftCo_800CE650 (accessory4_cb)
void melee_fflower_acc(World *w, Entity *e)
{
    Entity *it = melee_held_item(w, e);
    if (!it) return;
    MeleeHit *h = H(e);
    if (!(IN(e)->held[0] & PAD_A)) MV_I(e, MV_FF_LET_GO) = 1;
    f32 buf = CD(w, x5B0);
    if (MV_F(e, MV_FF_SINCE_A) < buf) MV_F(e, MV_FF_SINCE_A) += 1.0F;
    if (MV_F(e, MV_FF_SINCE_A) < buf && (IN(e)->pressed & PAD_A)) MV_F(e, MV_FF_SINCE_A) = 0.0F;
    if (h->throw_flags & 1) {   // ftCheckThrowB0
        h->throw_flags &= ~1;
        MV_I(e, MV_FF_ON) = 1;
        ff_sound(w, e, it);
        ff_flame(w, e, it);
        if (!melee_itco_empty(it)) {
            const MeleeChar *c = melee_char(w, e);
            melee_gfx_at(w, e, 0x3FD, melee_joint_point(w, e, 0, v3(0.0F, 0.0F, 0.0F)), FACING(e), 0.0F);
            melee_gfx_at(w, e, 0x3F3, melee_joint_point(w, e, c->item_part, v3(0.0F, 5.5F, 2.5F)), 0.0F, 0.0F);
        }
        melee_set_anim_rate(e, 0.0F);
    }
    if (MV_I(e, MV_FF_ON) == 1) {
        MV_F(e, MV_FF_SFX) -= 1.0F;
        if (MV_F(e, MV_FF_SFX) <= 0.0F) {
            MV_F(e, MV_FF_SFX) = CD(w, x5AC);
            ff_sound(w, e, it);
        }
        MV_F(e, MV_FF_FLAME) -= 1.0F;
        if (MV_F(e, MV_FF_FLAME) <= 0.0F) {
            MV_F(e, MV_FF_FLAME) = CD(w, x5A8);
            ff_flame(w, e, it);
        }
        if (MV_I(e, MV_FF_COUNT) >= CD(w, x5A4) && MV_I(e, MV_FF_LET_GO) && MV_F(e, MV_FF_SINCE_A) >= buf) {
            MV_I(e, MV_FF_ON) = 0;
            melee_set_anim_rate(e, 1.0F);
        }
    }
}

// ref: ftCo_FireFlowerShoot_Anim — the script's flags open (b3) and close (b4) the flower; the end: Wait or Fall
static void ff_anim(World *w, Entity *e)
{
    Entity *it = melee_held_item(w, e);
    if (!it) return;
    MeleeHit *h = H(e);
    if (h->throw_flags & (1 << 3)) {
        h->throw_flags &= ~(1 << 3);
        melee_itco_fflower_open(w, it);
    }
    if (h->throw_flags & (1 << 4)) {
        h->throw_flags &= ~(1 << 4);
        melee_itco_fflower_close(w, it);
    }
    if (!melee_anim_remaining(e)) melee_idle_enter(w, e);
}
static void ff_reset_cbs(Entity *e)
{
    H(e)->cb_accessory4 = MCB_FFLOWER_ACC;
    H(e)->cb_take_dmg = MCB_FFLOWER_HIT;
}
static void ff_coll(World *w, Entity *e)   // ft_800841B8(gobj, ft_800CE5A0)
{
    if (melee_env_ground(w, e, MELEE_GROUND_STOP, 5)) return;
    melee_to_air(e);
    melee_change_motion(w, e, MS_FFSHOOTAIR, FF_KEEP_MF, X(e)->anim_frame, X(e)->anim_rate, 0.0F);
    melee_clamp_air_drift(w, e);
    ff_reset_cbs(e);
}
static void ff_air_coll(World *w, Entity *e)   // ft_80082C74(gobj, ft_800CE528)
{
    if (!melee_env_air(w, e, 0, true)) return;
    melee_land_from_air(w, e);
    melee_change_motion(w, e, MS_FFSHOOT, FF_KEEP_MF, X(e)->anim_frame, X(e)->anim_rate, 0.0F);
    ff_reset_cbs(e);
}
static const MeleeStateDef kFFShootStates[2] = {
    { { "FireFlowerShoot", MS_FFSHOOT, -1, ff_anim, NULL, melee_phys_ground_friction, ff_coll }, 142, 89 },
    { { "FireFlowerShootAir", MS_FFSHOOTAIR, -1, ff_anim, NULL, melee_phys_air, ff_air_coll }, 143, 89 },
};

// --- the Super Scope (ref: ftCo_ItemScope*.c): ItemScopeStart / Rapid / Fire / End, their air forms, then the same eight empty
// (ftCo_MS_ItemScopeStart = 158 .. AirEndEmpty = 173; ftCo_SM_ItemScopeStart = 149 ..). Start counts the frames A is held: let go before
// ftCommonData.x5B8 and below the scope's first level it turns to Rapid (a shot each loop of its animation, x5BC loops, every A press
// starts them again); held to x5B8 or charged past it, Fire shoots the level charged. The shot leaves on the script's throw flag b0.
enum {
    MS_SCOPE_START = 158, MS_SCOPE_RAPID, MS_SCOPE_FIRE, MS_SCOPE_END,
    MS_SCOPE_AIRSTART, MS_SCOPE_AIRRAPID, MS_SCOPE_AIRFIRE, MS_SCOPE_AIREND,
    MS_SCOPE_STARTEMPTY, MS_SCOPE_LAST = MS_SCOPE_STARTEMPTY + 7,
};
// Fighter.mv: Start's charge frames (f32) +0 and A let go +4; Rapid's loops left (s32) +0; Fire's level +0
enum { MV_SCOPE_TIMER = 0x0, MV_SCOPE_LET_GO = 0x4, MV_SCOPE_N = 0x0 };
#define SCOPE_KEEP_MF 0x0C4C5080u        // the situation changes' flags (Start's: 0x0C4C5280)
#define SCOPE_KEEP_START_MF 0x0C4C5280u

// ref: fn_800D769C — the empty forms are eight on
static s32 scope_ms(const Entity *e, s32 msid) { return e->sm.id >= MS_SCOPE_STARTEMPTY ? msid + 8 : msid; }
static bool scope_air_ms(s32 msid) { return ((msid - MS_SCOPE_START) & 7) >= 4; }

// ref: ft_800D76B8 / ft_800D7770
static void scope_start_enter(World *w, Entity *e, bool air)
{
    Entity *it = melee_held_item(w, e);
    bool empty = melee_itco_empty(it);
    melee_change_motion(w, e, (air ? MS_SCOPE_AIRSTART : MS_SCOPE_START) + (empty ? 8 : 0), MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);   // ftAnim_8006EBA4
    if (air) melee_clamp_air_drift(w, e);
    MV_F(e, MV_SCOPE_TIMER) = 0.0F;
    MV_I(e, MV_SCOPE_LET_GO) = 0;
    hand_on_drop(w, e, true);   // ftCommon_8007E79C(gobj, 1)
    H(e)->cb_take_dmg = MCB_SCOPE_START_HIT;
}
// ref: fn_800D7938 (Start's take_dmg_cb) — the charge so far is spent, the hand takes its hold back
void melee_scope_start_hit(World *w, Entity *e)
{
    Entity *it = melee_held_item(w, e);
    if (!it) return;
    s32 l = melee_itco_scope_level(w, it, (s32)MV_F(e, MV_SCOPE_TIMER));
    if (l != -1) melee_itco_scope_spend(w, it, l);
    melee_hand_on_pickup(w, e, it, true);
}
// ref: fn_800D8378 — the hand takes its hold back
void melee_scope_hit(World *w, Entity *e)
{
    Entity *it = melee_held_item(w, e);
    if (it) melee_hand_on_pickup(w, e, it, true);
}

// ref: fn_800D7BDC / fn_800D7C60 — Rapid
static void scope_rapid_enter(World *w, Entity *e, bool air)
{
    melee_change_motion(w, e, scope_ms(e, air ? MS_SCOPE_AIRRAPID : MS_SCOPE_RAPID), 1u << 25, 0.0F, 1.0F, 0.0F);   // Ft_MF_SkipAttackCount
    if (air) melee_clamp_air_drift(w, e);
    MV_I(e, MV_SCOPE_N) = CD(w, x5BC);
    H(e)->cb_accessory4 = MCB_SCOPE_RAPID_ACC;
    H(e)->cb_take_dmg = MCB_SCOPE_HIT;
}
// ref: fn_800D8140 / fn_800D81D0 — Fire at `level`
static void scope_fire_enter(World *w, Entity *e, bool air, s32 level)
{
    H(e)->throw_flags = 0;
    melee_change_motion(w, e, scope_ms(e, air ? MS_SCOPE_AIRFIRE : MS_SCOPE_FIRE), MF_NONE, 0.0F, 1.0F, 0.0F);
    if (air) melee_clamp_air_drift(w, e);
    MV_I(e, MV_SCOPE_N) = level;
    H(e)->cb_accessory4 = MCB_SCOPE_FIRE_ACC;
    H(e)->cb_take_dmg = MCB_SCOPE_HIT;
}
// ref: fn_800D86E0 / fn_800D874C — End
static void scope_end_enter(World *w, Entity *e, bool air)
{
    melee_change_motion(w, e, scope_ms(e, air ? MS_SCOPE_AIREND : MS_SCOPE_END), MF_NONE, 0.0F, 1.0F, 0.0F);
    if (air) melee_clamp_air_drift(w, e);
    H(e)->cb_take_dmg = MCB_SCOPE_HIT;
}

// ref: fn_800D79B4 (Start's IASA): the charge, then Rapid (let go, below the first level) or Fire
static void scope_start_iasa(World *w, Entity *e)
{
    Entity *it = melee_held_item(w, e);
    if (!it) return;
    bool air = scope_air_ms(e->sm.id);
    bool held = (IN(e)->held[0] & PAD_A) != 0;
    if (MV_I(e, MV_SCOPE_LET_GO) == 0 && held) MV_F(e, MV_SCOPE_TIMER) += 1.0F;
    if (!held) MV_I(e, MV_SCOPE_LET_GO) = 1;
    s32 level = melee_itco_scope_level(w, it, (s32)MV_F(e, MV_SCOPE_TIMER));
    if (MV_F(e, MV_SCOPE_TIMER) >= CD(w, x5B8) && !melee_anim_remaining(e)) {
        scope_fire_enter(w, e, air, level);
        return;   // (the game reads on in the new state, its animation just begun: nothing more happens)
    }
    if (MV_I(e, MV_SCOPE_LET_GO) == 0 || melee_anim_remaining(e)) return;
    if (melee_itco_scope_level_raw(w, it, (s32)MV_F(e, MV_SCOPE_TIMER)) == 0) scope_rapid_enter(w, e, air);
    else scope_fire_enter(w, e, air, level);
}

// ref: fn_800D84D4 — on the throw flag b0, at the muzzle (it_80291CCC in the hand's frame): the beam of `level` with its effect 0x430
// and its sound by the level (0xFC, 0xFF up to 4, 0x100 above), or empty, the click (0x405, 0x101)
static void scope_shot(World *w, Entity *e, s32 level)
{
    Entity *it = melee_held_item(w, e);
    MeleeHit *h = H(e);
    if (!it || !(h->throw_flags & 1)) return;   // ftCheckThrowB0
    h->throw_flags &= ~1;
    const MeleeChar *c = melee_char(w, e);
    Vec3 at = melee_joint_point(w, e, c->item_part < c->skel.njoints ? c->item_part : 0, melee_itco_scope_muzzle(w, it));
    f32 facing = FACING(e);
    if (level >= 0 && level <= 9) {
        melee_itco_scope_fire(w, it, e, at, level, facing);
        at.z = 0.0F;
        melee_gfx_at(w, e, 0x430, at, facing, 0.0F);
        melee_sfx_play(w, e, level == 0 ? 0xFC : level <= 4 ? 0xFF : 0x100, 0x7F, 0x40);
    } else {
        melee_gfx_at(w, e, 0x405, at, 0.0F, 0.0F);
        melee_sfx_play(w, e, 0x101, 0x7F, 0x40);
    }
}
void melee_scope_rapid_acc(World *w, Entity *e)   // fn_800D80F4
{
    Entity *it = melee_held_item(w, e);
    if (it) scope_shot(w, e, melee_itco_scope_level(w, it, 0));
}
void melee_scope_fire_acc(World *w, Entity *e) { scope_shot(w, e, MV_I(e, MV_SCOPE_N)); }   // fn_800D86B8

// ref: ftCo_ItemScopeRapid_Anim — each loop a new hit instance; the loops out, End; the scope run dry, the empty form
static void scope_rapid_anim(World *w, Entity *e)
{
    MeleeExt *x = X(e);
    if (!(x->anim_frame >= 0.0F && x->anim_frame < x->anim_rate)) return;
    melee_new_attack_instance(w, e);   // ft_800892A0 / ft_80089824
    if (--MV_I(e, MV_SCOPE_N) == 0) {
        scope_end_enter(w, e, scope_air_ms(e->sm.id));
        return;
    }
    Entity *it = melee_held_item(w, e);
    if (it && melee_itco_empty(it)) {
        melee_change_motion(w, e, e->situation == SM_GROUND ? MS_SCOPE_RAPID + 8 : MS_SCOPE_AIRRAPID + 8, SCOPE_KEEP_MF, x->anim_frame,
                            x->anim_rate, 0.0F);
        H(e)->cb_accessory4 = MCB_SCOPE_RAPID_ACC;
        H(e)->cb_take_dmg = MCB_SCOPE_HIT;
    }
}
static void scope_rapid_iasa(World *w, Entity *e)   // a press starts the loops again
{
    if (IN(e)->pressed & PAD_A) MV_I(e, MV_SCOPE_N) = CD(w, x5BC);
}
// ref: ftCo_ItemScopeFire_Anim (End's too) — the end: Wait or Fall, the hand's hold back
static void scope_fire_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    melee_idle_enter(w, e);   // ftCommon_8007D92C
    Entity *it = melee_held_item(w, e);
    if (it) melee_hand_on_pickup(w, e, it, true);   // ftCommon_8007E7E4(gobj, 1)
}

// The situation changes (fn_800D7830 / 78B0, 7CEC / 7D70, 8268 / 82EC, 87C0 / 8838): the other form at the same frame and rate
static void scope_switch(World *w, Entity *e, bool to_air)
{
    s32 base = (e->sm.id - MS_SCOPE_START) & 3;   // Start, Rapid, Fire, End
    if (to_air) melee_to_air(e);                  // ftCommon_8007D5D4
    else melee_land_from_air(w, e);               // ftCommon_8007D7FC
    s32 msid = scope_ms(e, (to_air ? MS_SCOPE_AIRSTART : MS_SCOPE_START) + base);
    melee_change_motion(w, e, msid, base == 0 ? SCOPE_KEEP_START_MF : SCOPE_KEEP_MF, X(e)->anim_frame, X(e)->anim_rate, 0.0F);
    if (to_air) melee_clamp_air_drift(w, e);
    MeleeHit *h = H(e);
    if (base == 1) h->cb_accessory4 = MCB_SCOPE_RAPID_ACC;
    if (base == 2) h->cb_accessory4 = MCB_SCOPE_FIRE_ACC;
    h->cb_take_dmg = base == 0 ? MCB_SCOPE_START_HIT : MCB_SCOPE_HIT;
}
static void scope_coll(World *w, Entity *e)   // ft_800841B8
{
    if (!melee_env_ground(w, e, MELEE_GROUND_STOP, 5)) scope_switch(w, e, true);
}
static void scope_air_coll(World *w, Entity *e)   // ft_80082C74
{
    if (melee_env_air(w, e, 0, true)) scope_switch(w, e, false);
}

static void scope_none(World *w, Entity *e) { (void)w, (void)e; }
#define SC(id, name, anim, iasa, air, sm, move)                                                                            \
    [(id) - MS_SCOPE_START] = { { name, id, -1, anim, iasa, (air) ? melee_phys_air : melee_phys_ground_friction,           \
                                  (air) ? scope_air_coll : scope_coll }, sm, move }
static const MeleeStateDef kScopeStates[MS_SCOPE_LAST - MS_SCOPE_START + 1] = {
    SC(158, "ItemScopeStart", scope_none, scope_start_iasa, false, 149, MOVE_DEFAULT),
    SC(159, "ItemScopeRapid", scope_rapid_anim, scope_rapid_iasa, false, 150, 91),
    SC(160, "ItemScopeFire", scope_fire_anim, NULL, false, 151, 92),
    SC(161, "ItemScopeEnd", scope_fire_anim, NULL, false, 152, MOVE_DEFAULT),
    SC(162, "ItemScopeAirStart", scope_none, scope_start_iasa, true, 153, MOVE_DEFAULT),
    SC(163, "ItemScopeAirRapid", scope_rapid_anim, scope_rapid_iasa, true, 154, 91),
    SC(164, "ItemScopeAirFire", scope_fire_anim, NULL, true, 155, 92),
    SC(165, "ItemScopeAirEnd", scope_fire_anim, NULL, true, 156, MOVE_DEFAULT),
    SC(166, "ItemScopeStartEmpty", scope_none, scope_start_iasa, false, 157, MOVE_DEFAULT),
    SC(167, "ItemScopeRapidEmpty", scope_rapid_anim, scope_rapid_iasa, false, 158, 91),
    SC(168, "ItemScopeFireEmpty", scope_fire_anim, NULL, false, 159, 92),
    SC(169, "ItemScopeEndEmpty", scope_fire_anim, NULL, false, 160, MOVE_DEFAULT),
    SC(170, "ItemScopeAirStartEmpty", scope_none, scope_start_iasa, true, 161, MOVE_DEFAULT),
    SC(171, "ItemScopeAirRapidEmpty", scope_rapid_anim, scope_rapid_iasa, true, 162, 91),
    SC(172, "ItemScopeAirFireEmpty", scope_fire_anim, NULL, true, 163, 92),
    SC(173, "ItemScopeAirEndEmpty", scope_fire_anim, NULL, true, 164, MOVE_DEFAULT),
};
#undef SC

// ref: ftCo_Attack_800CDD14 (an item in reach is caught instead) / ftCo_800CDDA0. True when a shot state began.
static bool shoot_enter(World *w, Entity *e, bool air)
{
    Entity *it = melee_held_item(w, e);
    if (!it) return false;
    if (!air && melee_pickup_try(w, e)) return true;   // ftpickupitem_80094790
    switch (it->art.kind) {
    case MIT_K_L_GUN:
        lgun_enter(w, e, air);
        return true;
    case MIT_K_F_FLOWER:
        ff_enter(w, e, air);
        return true;
    case MIT_K_S_SCOPE:
        scope_start_enter(w, e, air);
        return true;
    default:
        item_warn(w, 3, "a shot item's attack (ftCo_Attack_800CDD14) is not simulated for this kind");
        return false;
    }
}

// ref: ft_0CDD.c:ftCo_800CDE18 — the end: Wait or Fall
static void lgun_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_idle_enter(w, e);   // ftCommon_8007D92C
}
// ref: ftCo_800CE14C — off the floor: the air state at the same frame
static void lgun_to_air(World *w, Entity *e)
{
    melee_to_air(e);   // ftCommon_8007D5D4
    melee_change_motion(w, e, e->sm.id == MS_LGUNSHOOT ? MS_LGUNSHOOTAIR : MS_LGUNSHOOTAIREMPTY, LGUN_KEEP_MF, X(e)->anim_frame,
                        X(e)->anim_rate, 0.0F);
    melee_clamp_air_drift(w, e);
    H(e)->cb_accessory4 = MCB_LGUN_ACC;
}
// ref: ftCo_800CE0CC — landed: the floor state at the same frame
static void lgun_to_ground(World *w, Entity *e)
{
    melee_land_from_air(w, e);   // ftCommon_8007D7FC
    melee_change_motion(w, e, e->sm.id == MS_LGUNSHOOTAIR ? MS_LGUNSHOOT : MS_LGUNSHOOTEMPTY, LGUN_KEEP_MF, X(e)->anim_frame,
                        X(e)->anim_rate, 0.0F);
    H(e)->cb_accessory4 = MCB_LGUN_ACC;
}
static void lgun_coll(World *w, Entity *e)   // ft_800841B8(gobj, ftCo_800CE14C)
{
    if (!melee_env_ground(w, e, MELEE_GROUND_STOP, 5)) lgun_to_air(w, e);
}
static void lgun_air_coll(World *w, Entity *e)   // ft_80082C74(gobj, ftCo_800CE0CC)
{
    if (melee_env_air(w, e, 0, true)) lgun_to_ground(w, e);
}

#define LG(id, name, phys, coll, sm) [(id) - MS_LGUNSHOOT] = { { name, id, -1, lgun_anim, NULL, phys, coll }, sm, 88 }
static const MeleeStateDef kShootStates[MS_LGUNSHOOTAIREMPTY - MS_LGUNSHOOT + 1] = {
    LG(MS_LGUNSHOOT, "LGunShoot", melee_phys_ground_friction, lgun_coll, 138),
    LG(MS_LGUNSHOOTAIR, "LGunShootAir", melee_phys_air, lgun_air_coll, 139),
    LG(MS_LGUNSHOOTEMPTY, "LGunShootEmpty", melee_phys_ground_friction, lgun_coll, 140),
    LG(MS_LGUNSHOOTAIREMPTY, "LGunShootAirEmpty", melee_phys_air, lgun_air_coll, 141),
};
#undef LG

#define ST(id, name, sm, phys, coll) [(id) - MS_LIGHTGET] = { { name, id, -1, throw_anim, NULL, phys, coll }, sm, MOVE_DEFAULT }
static const MeleeStateDef kThrowStates[MS_HEAVYTHROWLW4 - MS_LIGHTGET + 1] = {
    // ftCo_MS_LightGet / HeavyGet (the catch, the lift)
    [MS_LIGHTGET - MS_LIGHTGET] = { { "LightGet", MS_LIGHTGET, -1, pickup_anim, NULL, melee_phys_ground_friction, pickup_coll }, 78, MOVE_DEFAULT },
    [MS_HEAVYGET - MS_LIGHTGET] = { { "HeavyGet", MS_HEAVYGET, -1, pickup_anim, NULL, melee_phys_ground_friction, pickup_coll }, 89, MOVE_DEFAULT },
    ST(MS_LIGHTTHROWF, "LightThrowF", 79, melee_phys_ground_friction, throw_coll),
    ST(MS_LIGHTTHROWB, "LightThrowB", 80, melee_phys_ground_friction, throw_coll),
    ST(MS_LIGHTTHROWHI, "LightThrowHi", 81, melee_phys_ground_friction, throw_coll),
    ST(MS_LIGHTTHROWLW, "LightThrowLw", 82, melee_phys_ground_friction, throw_coll),
    ST(MS_LIGHTTHROWDASH, "LightThrowDash", 83, throwdash_phys, throwdash_coll),
    ST(MS_LIGHTTHROWDROP, "LightThrowDrop", 84, melee_phys_ground_friction, throwdash_coll),
    ST(MS_LIGHTTHROWAIRF, "LightThrowAirF", 85, melee_phys_air, throwair_coll),
    ST(MS_LIGHTTHROWAIRB, "LightThrowAirB", 86, melee_phys_air, throwair_coll),
    ST(MS_LIGHTTHROWAIRHI, "LightThrowAirHi", 87, melee_phys_air, throwair_coll),
    ST(MS_LIGHTTHROWAIRLW, "LightThrowAirLw", 88, melee_phys_air, throwair_coll),
    ST(MS_LIGHTTHROWF4, "LightThrowF4", 96, melee_phys_ground_friction, throw_coll),
    ST(MS_LIGHTTHROWB4, "LightThrowB4", 97, melee_phys_ground_friction, throw_coll),
    ST(MS_LIGHTTHROWHI4, "LightThrowHi4", 98, melee_phys_ground_friction, throw_coll),
    ST(MS_LIGHTTHROWLW4, "LightThrowLw4", 99, melee_phys_ground_friction, throw_coll),
    ST(MS_LIGHTTHROWAIRF4, "LightThrowAirF4", 100, melee_phys_air, throwair_coll),
    ST(MS_LIGHTTHROWAIRB4, "LightThrowAirB4", 101, melee_phys_air, throwair_coll),
    ST(MS_LIGHTTHROWAIRHI4, "LightThrowAirHi4", 102, melee_phys_air, throwair_coll),
    ST(MS_LIGHTTHROWAIRLW4, "LightThrowAirLw4", 103, melee_phys_air, throwair_coll),
    ST(MS_HEAVYTHROWF, "HeavyThrowF", 92, melee_phys_ground_friction, heavythrow_coll),
    ST(MS_HEAVYTHROWB, "HeavyThrowB", 93, melee_phys_ground_friction, heavythrow_coll),
    ST(MS_HEAVYTHROWHI, "HeavyThrowHi", 94, melee_phys_ground_friction, heavythrow_coll),
    ST(MS_HEAVYTHROWLW, "HeavyThrowLw", 95, melee_phys_ground_friction, heavythrow_coll),
    ST(MS_HEAVYTHROWF4, "HeavyThrowF4", 104, melee_phys_ground_friction, heavythrow_coll),
    ST(MS_HEAVYTHROWB4, "HeavyThrowB4", 105, melee_phys_ground_friction, heavythrow_coll),
    ST(MS_HEAVYTHROWHI4, "HeavyThrowHi4", 106, melee_phys_ground_friction, heavythrow_coll),
    ST(MS_HEAVYTHROWLW4, "HeavyThrowLw4", 107, melee_phys_ground_friction, heavythrow_coll),
};
#undef ST

const MeleeStateDef *melee_helditem_state_def(s32 msid)
{
    if (msid >= MS_LIFTWAIT && msid <= MS_LIFTTURN) return &kLiftStates[msid - MS_LIFTWAIT];
    if (msid >= MS_SWING_FIRST && msid <= MS_SWING_LAST) return &kSwingStates[msid - MS_SWING_FIRST];
    if (msid >= MS_LGUNSHOOT && msid <= MS_LGUNSHOOTAIREMPTY) return &kShootStates[msid - MS_LGUNSHOOT];
    if (msid == MS_FFSHOOT || msid == MS_FFSHOOTAIR) return &kFFShootStates[msid - MS_FFSHOOT];
    if (msid >= MS_SCOPE_START && msid <= MS_SCOPE_LAST) return &kScopeStates[msid - MS_SCOPE_START];
    if (msid < MS_LIGHTGET || msid > MS_HEAVYTHROWLW4) return NULL;
    const MeleeStateDef *d = &kThrowStates[msid - MS_LIGHTGET];
    return d->base.name ? d : NULL;
}

// --- the gates ---------------------------------------------------------------------------------------

// ref: ftCo_AttackAir.c:checkItemThrowInput — the neutral or forward aerial with a shot item held shoots it (ftCo_800CDDA0)
bool melee_held_shoot_air(World *w, Entity *e, s32 aerial)
{
    Entity *it = melee_held_item(w, e);
    if (!it || (aerial != MS_ATTACKAIRN && aerial != MS_ATTACKAIRF) || item_use(w, it) != 3) return false;
    return shoot_enter(w, e, true);
}

// ref: ftCo_80094E54: A pressed, with a shield button held or an item that is only thrown
static bool a_throws(World *w, Entity *e, const Entity *it)
{
    return (IN(e)->pressed & PAD_A) && ((IN(e)->held[0] & PAD_LR) || item_use(w, it) == 0);
}

bool melee_held_attack_gate(World *w, Entity *e, u32 which, f32 sign, bool cstick)
{
    Entity *it = melee_held_item(w, e);
    if (!it) return false;
    bool lr = (IN(e)->held[0] & PAD_LR) != 0;
    u32 use = item_use(w, it);
    switch (which) {
    case MELEE_HG_ATTACK1:   // ftCo_Attack1_CheckInput
        if (use == 0) return melee_item_throw_enter(w, e, MS_LIGHTTHROWF), true;
        if (lr) return melee_item_throw_enter(w, e, MS_LIGHTTHROWDROP), true;
        if (use == 2) return swing_enter(w, e, 0);
        if (use == 3) return shoot_enter(w, e, false);
        return false;
    case MELEE_HG_S3:        // ftCo_AttackS3_CheckInput
        if (lr || use == 0) return melee_item_throw_enter(w, e, MS_LIGHTTHROWF), true;
        if (use == 2) return swing_enter(w, e, 1);
        if (use == 3) return shoot_enter(w, e, false);
        return false;
    case MELEE_HG_HI3:       // ftCo_AttackHi3_CheckInput
        return a_throws(w, e, it) ? (melee_item_throw_enter(w, e, MS_LIGHTTHROWHI), true) : false;
    case MELEE_HG_LW3:       // ftCo_AttackLw3_CheckInput
        return a_throws(w, e, it) ? (melee_item_throw_enter(w, e, MS_LIGHTTHROWLW), true) : false;
    case MELEE_HG_S4:        // ftCo_AttackS4.c:checkItemThrow (an empty shot item is thrown)
        if (lr || use == 0 || (use == 3 && melee_itco_empty(it)) || cstick) {
            melee_item_throw_enter(w, e, sign * FACING(e) >= 0.0F ? MS_LIGHTTHROWF4 : MS_LIGHTTHROWB4);
            return true;
        }
        if (use == 2) {
            e->posture.facing = sign < 0.0F ? -1 : 1;   // fp->facing_dir = stick_x_sign
            return swing_enter(w, e, 2);
        }
        if (use == 3) {
            e->posture.facing = sign < 0.0F ? -1 : 1;
            return shoot_enter(w, e, false);
        }
        return false;
    case MELEE_HG_HI4:       // ftCo_AttackHi4_CheckInput: A as a throw, or the C-stick (ftCo_800DF30C)
        return a_throws(w, e, it) || cstick ? (melee_item_throw_enter(w, e, MS_LIGHTTHROWHI4), true) : false;
    case MELEE_HG_LW4:       // ftCo_AttackLw4_CheckInput (ftCo_800DF3DC)
        return a_throws(w, e, it) || cstick ? (melee_item_throw_enter(w, e, MS_LIGHTTHROWLW4), true) : false;
    case MELEE_HG_DASH:      // ftCo_AttackDash_CheckInput
        if (lr || use == 0) return melee_item_throw_enter(w, e, MS_LIGHTTHROWDASH), true;
        if (use == 2) return swing_enter(w, e, 4);
        return false;
    default:
        return false;
    }
}

// ref: ftCo_80095A30: the throw the stick points to (a smash flick throws hard)
static void throw_by_stick(World *w, Entity *e, const Entity *it)
{
    f32 x = LSX(e), y = LSY(e), ang = melee_atan2f(y, sm_absf(x));   // ftCo_GetLStickAngle
    s32 msid;
    if (sm_absf(x) >= CD(w, dash_smash_stick_threshold) &&
        (f32)IN(e)->timer_lx < (f32)CD(w, dash_smash_window) + CD(w, x44))
        msid = x * FACING(e) >= 0.0F ? MS_LIGHTTHROWF4 : MS_LIGHTTHROWB4;
    else if (y >= CD(w, xCC) && (f32)IN(e)->timer_ly < CD(w, xD0) + ATTR(w, e, jump_startup_time))
        msid = MS_LIGHTTHROWHI4;
    else if (y <= CD(w, xD4) && (f32)IN(e)->timer_ly < CD(w, xD8))
        msid = MS_LIGHTTHROWLW4;
    else if (sm_absf(x) >= CD(w, x98) && sm_absf(ang) <= CD(w, x20_radians))
        msid = x * FACING(e) >= 0.0F ? MS_LIGHTTHROWF : MS_LIGHTTHROWB;
    else if (y >= CD(w, attackhi3_stick_threshold_y) && ang > CD(w, x20_radians))
        msid = MS_LIGHTTHROWHI;
    else if (y <= CD(w, xB0) && ang < -CD(w, x20_radians))
        msid = MS_LIGHTTHROWLW;
    else
        msid = item_use(w, it) == 0 ? MS_LIGHTTHROWF : MS_LIGHTTHROWDROP;
    melee_item_throw_enter(w, e, msid);
}

// The item branch of the grab gates (ftCo_Catch.c): ftCo_800951D0 (Catch), ftCo_80095254 (CatchDash),
// ftCo_800952DC (the dash attack's grab). True when it threw.
bool melee_held_catch_gate(World *w, Entity *e, u32 which)
{
    Entity *it = melee_held_item(w, e);
    if (!it) return false;
    switch (which) {
    case MELEE_HC_CATCH:
        if (!a_throws(w, e, it)) return false;
        throw_by_stick(w, e, it);
        return true;
    case MELEE_HC_DASH:
        if (!a_throws(w, e, it)) return false;
        melee_item_throw_enter(w, e, MS_LIGHTTHROWDASH);
        return true;
    case MELEE_HC_DASH_ATTACK:
        if (!(IN(e)->held[0] & PAD_LR)) return false;
        melee_item_throw_enter(w, e, MS_LIGHTTHROWDASH);
        return true;
    default:
        return false;
    }
}

// ref: ftCo_Dash_IASA's item branch (ftCo_80094E54 then ftCo_800957F4), ftCo_8009563C (the roll's)
bool melee_held_a_throw4(World *w, Entity *e, bool back)
{
    Entity *it = melee_held_item(w, e);
    if (!it || !a_throws(w, e, it)) return false;
    melee_item_throw_enter(w, e, back ? MS_LIGHTTHROWB4 : MS_LIGHTTHROWF4);
    return true;
}

// ref: ft_0DF1.c:ftCo_800DF478 (any C-stick flick, the aerials')
static bool cstick_flick(const World *w, const Entity *e)
{
    const MeleeInput *in = &melee_cext(e)->in;
    return (sm_absf(in->cstick[1][0]) < CD(w, xDC) && sm_absf(in->cstick[0][0]) >= CD(w, xDC)) ||
           (sm_absf(in->cstick[1][1]) < CD(w, xE0) && sm_absf(in->cstick[0][1]) >= CD(w, xE0));
}

// ref: ftCo_80095328
bool melee_held_air_gate(World *w, Entity *e)
{
    Entity *it = melee_held_item(w, e);
    if (!it) return false;
    f32 x, y, tx, ty, angle;
    // ftCo_800DF50C: the C-stick (gm_8016B0FC: an item-only match rule, off here)
    if (cstick_flick(w, e)) {
        x = CSX(e), y = CSY(e);
        tx = ty = 0.0F;
        angle = melee_atan2f(y, sm_absf(x));   // ftCo_GetCStickAngle
    } else if (a_throws(w, e, it)) {
        x = LSX(e), y = LSY(e);
        tx = (f32)IN(e)->timer_lx, ty = (f32)IN(e)->timer_ly;
        angle = melee_atan2f(y, sm_absf(x));   // ftCo_GetLStickAngle
    } else {
        return false;
    }
    if (sm_absf(x) < CD(w, xDC) && sm_absf(y) < CD(w, xE0)) {
        if (item_use(w, it) == 0 && !(IN(e)->held[0] & PAD_LR)) {
            melee_item_throw_enter(w, e, MS_LIGHTTHROWAIRF);
            return true;
        }
        // ftCo_80095744: let it go where the hand is (a parasol's own fall is Peach's: not reached here)
        melee_item_release(w, it, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, MELEE_RELEASE_PLACE);
        return true;   // (x2224_b1: the air dodge's item drop flag, not read here)
    }
    f32 lim = (f32)CD(w, x3FC);
    s32 msid;
    if (angle > CD(w, x20_radians)) msid = ty < lim ? MS_LIGHTTHROWAIRHI4 : MS_LIGHTTHROWAIRHI;
    else if (angle < -CD(w, x20_radians)) msid = ty < lim ? MS_LIGHTTHROWAIRLW4 : MS_LIGHTTHROWAIRLW;
    else if (x * FACING(e) >= 0.0F) msid = tx < lim ? MS_LIGHTTHROWAIRF4 : MS_LIGHTTHROWAIRF;
    else msid = tx < lim ? MS_LIGHTTHROWAIRB4 : MS_LIGHTTHROWAIRB;
    melee_item_throw_enter(w, e, msid);
    return true;
}

// ref: fighter.c:Fighter_8006CDA4 (from ftCo_8008DCE0, a launch): a light item may come loose, the more
// likely the more damage (HSD_Randi(ftCommonData.x418) < damage). Not while the hit only turns or
// shoots the fighter (x2220_b3 / b4, ftCo_8008E984), nor from a cape's hit or a few states.
void melee_held_on_damage(World *w, Entity *e, f32 damage)
{
    Entity *it = melee_held_item(w, e);
    if (!it || item_heavy(w, it)) return;
    const MeleeHit *h = &melee_cext(e)->h;
    bool can = !(h->cape_turning || melee_damage_hit_while_launched(w, e));
    if (e->sm.id == 0x145 || (u32)(e->sm.id - 0x122) <= 1 || h->element == MELEE_EL_CAPE || h->xrotn_cns) return;
    if (!can) return;
    u32 r = rng_gameplay(w, entity_index(w, e), "held_drop", (u32)CD(w, x418));
    if ((s32)r < (s32)damage) melee_item_release(w, it, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F), 1.0F, MELEE_RELEASE_PLACE);
}

// ref: ft_0D31.c:ftCo_800D331C: Item_8026A8EC on the held item
void melee_held_on_dead(World *w, Entity *e)
{
    Entity *it = melee_held_item(w, e);
    set_held(w, e, NULL);
    if (it) melee_item_destroy(w, it);
}

// --- hand poses (ref: ftanim.c ftAnim_80070FB4 / 80070C48 / 80070CC4 / 80070F28 / 80070E74 /
// ftAnim_80070904, ft/inlines.h Fighter_OnItemPickup / Fighter_OnItemDrop) ------------------------------
// A held light item closes a hand round it: Fighter.x8B0[hand].x10 asks for one of the hand's poses
// (ftData.x1C[hand]->x8[pose], an HSD_AnimJoint over the hand's joints from part x0), and a motion change
// (or a catch) puts it on: those joints take the pose's frame-0 values (flags_b5: the motion's animation
// leaves them) until the item goes. The held item hangs from one of those joints, so its throw starts there.

// ftData_OnItemPickupExt / OnItemDropExt per FighterKind: {the hand asked, the hand put on at once}; -1:
// none (Mewtwo). Kirby's and Jigglypuff's own versions ask the same hands; their pose maps are melee_hand_on_pickup's.
static const s8 kHandArgs[][2] = {
    [MELEE_FT_MARIO] = { 1, 1 }, [MELEE_FT_FOX] = { 1, 1 }, [MELEE_FT_CAPTAIN] = { 1, 1 }, [MELEE_FT_DONKEY] = { 1, 1 },
    [MELEE_FT_KIRBY] = { 1, 1 }, [MELEE_FT_KOOPA] = { 1, 1 }, [MELEE_FT_LINK] = { 1, 1 }, [MELEE_FT_SEAK] = { 1, 1 },
    [MELEE_FT_NESS] = { 1, 1 }, [MELEE_FT_PEACH] = { 1, 1 }, [MELEE_FT_POPO] = { 1, 1 }, [MELEE_FT_NANA] = { 1, 1 },
    [MELEE_FT_PIKACHU] = { 0, 0 }, [MELEE_FT_SAMUS] = { 0, 0 }, [MELEE_FT_YOSHI] = { 1, 1 }, [MELEE_FT_PURIN] = { 0, 0 },
    [MELEE_FT_MEWTWO] = { -1, -1 }, [MELEE_FT_LUIGI] = { 1, 1 }, [MELEE_FT_MARS] = { 0, 1 }, [MELEE_FT_ZELDA] = { 1, 1 },
    [MELEE_FT_CLINK] = { 1, 1 }, [MELEE_FT_DRMARIO] = { 1, 1 }, [MELEE_FT_FALCO] = { 1, 1 }, [MELEE_FT_PICHU] = { 0, 0 },
    [MELEE_FT_GAMEWATCH] = { 1, 1 }, [MELEE_FT_GANON] = { 1, 1 }, [MELEE_FT_EMBLEM] = { 0, 1 },
};

static const s8 *hand_args(const World *w, const Entity *e)
{
    s32 k = melee_char(w, e)->base.kind;
    if (k < 0 || k >= (s32)SM_ARRAY_COUNT(kHandArgs) || kHandArgs[k][0] < 0) return NULL;
    return kHandArgs[k];
}

// ref: Fighter_OnItemPickup (ftpickupitem_80094818's ftData_OnItemPickupExt): the hold kind picks the pose
void melee_hand_on_pickup(World *w, Entity *e, const Entity *it, bool at_once)
{
    const s8 *ha = hand_args(w, e);
    if (!ha || item_heavy(w, it)) return;
    // the hold kind's pose: the common case (Fighter_OnItemPickup); Kirby's and Jigglypuff's own handlers map it onto their
    // shorter pose lists (ref: ftkirby.c:ftKb_Init_OnItemPickup, ftpurin.c:ftPr_Init_OnItemPickup). The common map on Kirby asked a
    // pose past his list's end for the Super Scope (hold kind 4) and read garbage as its AnimJoint.
    static const s8 kPoseCommon[5] = { -1, 1, 0, 2, 3 }, kPoseKirby[5] = { -1, 0, -1, 1, 2 }, kPosePurin[5] = { -1, -1, -1, 0, 1 };
    s32 kind = melee_char(w, e)->base.kind, hk = melee_held_hold_kind(w, it);
    const s8 *map = kind == MELEE_FT_KIRBY ? kPoseKirby : kind == MELEE_FT_PURIN ? kPosePurin : kPoseCommon;
    s32 pose = hk >= 1 && hk <= 4 ? map[hk] : -1;
    if (pose < 0) return;
    X(e)->hand_req[ha[0] & 1] = (s8)(pose + 1);   // ftAnim_80070FB4
    if (at_once && X(e)->hand_req[ha[1] & 1]) X(e)->hand_on[ha[1] & 1] = X(e)->hand_req[ha[1] & 1];   // ftAnim_80070C48
}

static void hand_joints(const World *w, const Entity *e, u32 hand, s32 pose, u8 *mask);

// ref: ftanim.c:ftAnim_80070CC4: the hand's pose `pose` (x8B0[hand].x11 + 1) let go in the middle of the tick: its joints take
// the animation's current frame at once (ftAnim_8006FA58 of the main animation; during a blend, ftAnim_8006EED4 of the
// blend's: not done, they wait for the next step)
static void hand_release(World *w, Entity *e, u32 hand, s32 pose)
{
    MeleeExt *x = X(e);
    if (!pose || x->blend_frames != 0.0F) return;
    const MeleeChar *c = melee_char(w, e);
    u8 mask[SM_MAX_BONES];
    if (c->skel.njoints > SM_MAX_BONES) return;
    memset(mask, 0, sizeof mask);
    hand_joints(w, e, hand, pose, mask);
    const MeleeAnimPlayer *p = &x->player[0];
    mskel_resample(p, world_clip(w, p->clip), e->pose.bone, c->part_joint, mask, c->skel.njoints);
}

// ref: Fighter_OnItemDrop (ftCommon_8007E6DC's ftData_OnItemDropExt)
static void hand_on_drop(World *w, Entity *e, bool at_once)
{
    const s8 *ha = hand_args(w, e);
    if (!ha) return;
    X(e)->hand_req[ha[0] & 1] = 0;
    if (at_once) {   // ftAnim_80070CC4: its joints go back to the animation
        s32 h = ha[1] & 1, was = X(e)->hand_on[h];
        X(e)->hand_on[h] = 0;
        hand_release(w, e, (u32)h, was);
    }
}

// ref: ftcommon.c:ftCommon_8007F5CC / ftCommon_8007F578 (ft/inlines.h Fighter_OnItemVisible / OnItemInvisible, the per-kind
// ftData_OnItemVisible / OnItemInvisible: their hand is the one a pick-up asks for): a light held item hidden lets go of
// the hand's pose (ftAnim_80070CC4), shown again it puts the asked pose back on (ftAnim_80070C48)
void melee_hand_item_vis(World *w, Entity *e, bool shown)
{
    Entity *it = melee_held_item(w, e);
    const s8 *ha = hand_args(w, e);
    if (!it || !ha || item_heavy(w, it)) return;
    s32 h = ha[0] & 1;
    if (!shown) {
        s32 was = X(e)->hand_on[h];
        X(e)->hand_on[h] = 0;
        hand_release(w, e, (u32)h, was);   // (the arrow nocked the same frame starts at the thumb of that pose)
    } else if (X(e)->hand_req[h]) {
        X(e)->hand_on[h] = X(e)->hand_req[h];
    }
}

// ref: Fighter_ChangeMotionState's ftAnim_80070F28 then ftAnim_80070E74
void melee_hand_motion_change(Entity *e)
{
    MeleeExt *x = X(e);
    for (int i = 0; i < 2; i++) x->hand_on[i] = x->hand_req[i];
}

static bool optional_part(const DataArena *a, DataAddr opt_parts, s32 j)
{
    const u8 *opt = opt_parts ? data_ptr(a, opt_parts) : NULL;
    s32 nopt = opt ? Fighter_804D6540_t_x4(opt) : 0;
    for (s32 k = 0; k < nopt && k < 32; k++)
        if (Fighter_804D6540_x0_t_x0(data_ptr(a, Fighter_804D6540_t_x0_v(opt) + (u32)k * Fighter_804D6540_x0_t_SIZE)) == j)
            return true;
    return false;
}

// A hand's pose `k` in the fighter data's list (ftData_x1C.x8[k]), or 0 for none. Kirby's second hand's list starts with an entry
// that is no pointer (0xFFFFFFFF in our copy of the data, with poses 1 and 2 after it), yet his own pickup handler asks pose 0 for hold kind 1
// (ftkirby.c:ftKb_Init_OnItemPickup): the grip is left off there rather than walking a tree that is not one (FUZZ-NEW, the pickup
// family's crash, Kirby taking a hold-kind-1 item).
static DataAddr pose_tree(const DataArena *a, DataAddr list, s32 k)
{
    if (!list || k < 0) return 0;
    DataAddr aj = be_u32(data_ptr(a, list + 4u * (u32)k));
    return aj >= a->base && aj - a->base < a->used ? aj : 0;
}

// ref: ftAnim_80070904 (HSD_JObjAddAnim, HSD_JObjReqAnimByFlags(.., 0), HSD_JObjAnim): the pose's tracks
// at frame 0 on the hand's joints, from part x0 in the AnimJoint tree's depth-first order (optional
// parts skipped: ftParts_8007506C). The pose goes on the animation skeleton's joints (parts[].x4_jobj2,
// here pose.target), whose other channels keep what that skeleton last held, and ftAnim_800707B0 copies
// their whole SRT onto the drawn joints (lbCopyJObjSRT; x8B0.x4 is 0 on every path, so no ease-in).
void melee_hand_pose_apply(const World *w, Entity *e)
{
    BonePose *b = e->pose.target;
    const MeleeExt *x = melee_cext(e);
    if (!x->hand_on[0] && !x->hand_on[1]) return;
    const MeleeChar *c = melee_char(w, e);
    if (!c->hand_pose) return;
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    for (u32 hand = 0; hand < 2; hand++) {
        if (!x->hand_on[hand]) continue;
        DataAddr hd = be_u32(data_ptr(a, c->hand_pose + 4 * hand));
        if (!hd) continue;
        const u8 *h = data_ptr(a, hd);
        DataAddr list = be_u32(h + 8);
        DataAddr aj = pose_tree(a, list, x->hand_on[hand] - 1);
        s32 i = (s32)be_u16(h);
        DataAddr stack[32];
        s32 sp = 0;
        while (aj && i < c->skel.njoints) {
            while (i < c->skel.njoints && optional_part(a, c->opt_parts, i)) i++;
            if (i >= c->skel.njoints) break;
            const u8 *j = data_ptr(a, aj);
            DataAddr ao = be_u32(j + 8);
            if (ao) {
                BonePose *bp = &b[i];
                for (DataAddr fo = be_u32(data_ptr(a, ao) + 8); fo; fo = be_u32(data_ptr(a, fo))) {
                    f32 v;
                    if (!melee_fobj_eval(a, fo, 0.0F, &v)) continue;
                    u8 type = be_u8(data_ptr(a, fo) + 0xC);   // HSD_A_J_*
                    if (type >= 1 && type <= 3) {
                        if (bp->flags & SM_BONE_QUAT) {   // (a blended pose holds a quaternion: the rest's Euler)
                            bp->flags &= ~(u32)SM_BONE_QUAT;
                            bp->r[0] = c->skel.rest_rotate[i].x, bp->r[1] = c->skel.rest_rotate[i].y, bp->r[2] = c->skel.rest_rotate[i].z;
                        }
                        bp->r[type - 1] = v;
                    } else if (type == 5) bp->t.x = v;
                    else if (type == 6) bp->t.y = v;
                    else if (type == 7) bp->t.z = v;
                    else if (type == 8) bp->s.x = v;
                    else if (type == 9) bp->s.y = v;
                    else if (type == 10) bp->s.z = v;
                }
                u32 keep = e->pose.bone[i].flags & ~(u32)SM_BONE_QUAT;   // (the drawn joint's own flags but its rotation's kind)
                e->pose.bone[i] = *bp;
                e->pose.bone[i].flags = keep | (bp->flags & (u32)SM_BONE_QUAT);
            }
            i++;
            DataAddr child = be_u32(j), next = be_u32(j + 4);   // ftAnim_GetNextAnimJointInTree
            if (child) {
                if (next && sp < 32) stack[sp++] = next;
                aj = child;
            } else if (next) {
                aj = next;
            } else {
                aj = sp ? stack[--sp] : 0;
            }
        }
    }
}

bool melee_hand_holds(const Entity *e)
{
    const MeleeExt *x = melee_cext(e);
    return x->hand_on[0] || x->hand_on[1];
}

void melee_hand_keep_target(const World *w, Entity *e, const BonePose *before)
{
    const MeleeChar *c = melee_char(w, e);
    u8 mask[SM_MAX_BONES];
    if (c->skel.njoints > SM_MAX_BONES) return;
    memset(mask, 0, sizeof mask);
    for (u32 h = 0; h < 2; h++) hand_joints(w, e, h, X(e)->hand_on[h], mask);
    for (u16 j = 0; j < c->skel.njoints; j++)
        if (mask[j]) e->pose.target[j] = before[j];
}

// The joints a hand pose writes (melee_hand_pose_apply's walk, without the values): mask[joint] = 1.
static void hand_joints(const World *w, const Entity *e, u32 hand, s32 pose, u8 *mask)
{
    const MeleeChar *c = melee_char(w, e);
    if (!c->hand_pose || pose <= 0) return;
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    DataAddr hd = be_u32(data_ptr(a, c->hand_pose + 4 * hand));
    if (!hd) return;
    const u8 *h = data_ptr(a, hd);
    DataAddr list = be_u32(h + 8);
    DataAddr aj = pose_tree(a, list, pose - 1);
    s32 i = (s32)be_u16(h);
    DataAddr stack[32];
    s32 sp = 0;
    while (aj && i < c->skel.njoints) {
        while (i < c->skel.njoints && optional_part(a, c->opt_parts, i)) i++;
        if (i >= c->skel.njoints) break;
        const u8 *j = data_ptr(a, aj);
        if (be_u32(j + 8)) mask[i] = 1;   // a joint with an AObj (tracks)
        i++;
        DataAddr child = be_u32(j), next = be_u32(j + 4);   // ftAnim_GetNextAnimJointInTree
        if (child) {
            if (next && sp < 32) stack[sp++] = next;
            aj = child;
        } else if (next) {
            aj = next;
        } else {
            aj = sp ? stack[--sp] : 0;
        }
    }
}
