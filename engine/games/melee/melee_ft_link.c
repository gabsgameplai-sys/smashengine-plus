// melee_ft_link.c — Link's and Young Link's own code (ref: melee src/melee/ft/kinds/ftLink, ftCLink; their
// articles src/melee/it/kinds/itlink*.c): the Hero's Bow (neutral B, ftlinkspecialn.c; the bow itlinkbow.c and
// the arrow itlinkarrow.c), the Boomerang (side B, ftlinkspecials.c; itlinkboomerang.c), the Spin Attack (up B,
// ftlinkspecialhi.c) and the Bomb (down B, ftlinkspeciallw.c; itlinkbomb.c). Young Link is the same code with
// his own attributes and item kinds (ftCl_Init_OnLoad runs ftLk_Init_OnLoadForCLink: ftLk_DatAttrs).
// Effects, sounds, colour animations and the models' visibility variants are presentation and left out.
#include "melee_ft_link.h"
#include "melee_effect.h"
#include "melee_sound.h"
#include "melee_kirby.h"
#include "melee_hit.h"
#include "melee_itco.h"

// Fighter_SetDamageCallback (take_dmg_cb and death2_cb)
static void set_dmg_cb(Entity *e) { H(e)->cb_take_dmg = MCB_LK_DMG; }

// the Ft_MF_* the states pass: ftLk_MF_Base0 / SpecialN (the model flags are presentation)
#define MF_LK_COLL MF_GROUND_AIR_COLL   // the specials' coll_mf (SkipMatAnim .. Unk27)
#define MF_LK_BASE (MF_SKIP_MODEL | MF_SKIP_ITEM_VIS)   // ftlinkspecialn.c mf: the bow keeps the held item hidden

// Kirby with Link's or Young Link's hat (ref: ftKirby/ftkirbyspeciallink.c) runs the bow under his own motion ids (ftKb_MS_LkSpecialN*
// 401..406, ClSpecialN* 514..519), his attribute block (specialn_lk_* at +0x268, specialn_cl_* at +0x27C: Link's x0..x10 layout), his
// hands (parts[R3rdNa] the bow, [RHandN] the arrow, indexed directly) and his copy variables for the two items (u.kb.x74, x78)
static bool kb_lk(const World *w, const Entity *e) { return melee_char(w, e)->base.kind == MELEE_FT_KIRBY; }
static const u8 *na_attr(const World *w, const Entity *e)
{
    const u8 *a = melee_special_attr(w, e);
    if (!kb_lk(w, e)) return a;
    return a + (melee_kb_cvars(e)->hat == MELEE_FT_CLINK ? 0x27C : 0x268);
}
#define NA(w, e, f) ftLk_DatAttrs_##f(na_attr((w), (e)))
enum { KB_PART_RHANDN = 39 };
typedef struct LkBowRefs { s32 arrow, bow; } LkBowRefs;
_Static_assert(offsetof(LinkVars, bow) == offsetof(LinkVars, arrow) + 4, "LkBowRefs");
static LkBowRefs *LKV(const World *w, Entity *e)
{
    return kb_lk(w, e) ? (LkBowRefs *)(void *)&melee_kb_copy_vars(e)->lk : (LkBowRefs *)(void *)&FV(e)->arrow;
}
// the first of the six bow states: Link's, or Kirby's for his hat
#define KB_MS_LKSPECIALNSTART 401
#define KB_MS_CLSPECIALNSTART 514
static s32 lk_ms0(const World *w, const Entity *e)
{
    if (!kb_lk(w, e)) return LK_MS_NSTART;
    return melee_kb_cvars(e)->hat == MELEE_FT_CLINK ? KB_MS_CLSPECIALNSTART : KB_MS_LKSPECIALNSTART;
}
static s32 lms(const World *w, const Entity *e, s32 ms) { return ms - LK_MS_NSTART + lk_ms0(w, e); }
// lb_8000B1CC(fp->parts[i].joint): Kirby's code indexes Fighter.parts by the part number itself
static Vec3 kb_part(const World *w, const Entity *e, s32 joint) { return melee_joint_point(w, e, joint, v3(0.0F, 0.0F, 0.0F)); }

// --- the items: shared pieces ---------------------------------------------------------------------------------

static const u8 *item_attr(const World *w, const Entity *it)
{
    const MeleeArticle *ar = melee_item_article(w, it);
    return ar && ar->common ? data_ptr(world_data(w, SM_GAME_MELEE), ar->common) : NULL;
}

static bool destroy_now(World *w, Entity *it) { (void)w, (void)it; return true; }
static bool keep(World *w, Entity *it) { (void)w, (void)it; return false; }

// ref: it_2725.c:it_80273130 — the common life timer: counts down, true when it ran out
static bool life_out(Entity *it)
{
    it->art.life -= 1.0F;
    return it->art.life <= 0.0F;
}

// ref: ftLink/ftlinkspecialn.c:ftLk_SpecialN_IsActiveAnd2071b6 — true unless the owner is in a bow state with
// MotionState.x4_flags' x2071_b6 clear
static bool bow_state(const World *w, const Entity *o) { s32 ms = o->sm.id - lk_ms0(w, o); return ms >= 0 && ms <= LK_MS_AIRNEND - LK_MS_NSTART; }
static bool owner_inactive(World *w, Entity *o)
{
    if (!bow_state(w, o)) return true;   // (ftKb_SpecialNLk800FB470 for Kirby: his hat's six states)
    return ((melee_ms_x2070(w, o) >> 17) & 1) != 0;
}

// ref: ftLk_SpecialN_UnsetArrow / UnsetFv14 (Kirby's: ftKb_SpecialNLk800FB418 / 800FB444)
static void unset_arrow(const World *w, Entity *e) { LKV(w, e)->arrow = 0; }
static void unset_bow(const World *w, Entity *e) { LKV(w, e)->bow = 0; }

// =====================================================================================================
// The bow (ref: itlinkbow.c) — a visual article that follows the owner's bow state; it counts as an item
// =====================================================================================================

// itLinkBow_ItemVars (Item.xDD4): x0 the owner's model scale, x4 the owner
typedef struct BowVars { s32 owner; } BowVars;
static BowVars *BV(Entity *it) { return (BowVars *)melee_item(it)->vars; }

// ref: ftLk_SpecialN_GetIndex — the bow state index of the owner's motion (6: none; also none while x14 is unset)
static s32 bow_index(World *w, Entity *o)
{
    if (!LKV(w, o)->bow) return 6;   // (ftKb_SpecialNLk800FB394 for Kirby)
    return bow_state(w, o) ? o->sm.id - lk_ms0(w, o) : 6;
}

// ref: itLinkBow_Logic100_PickedUp
static void bow_picked_up(World *w, Entity *it)
{
    Entity *o = fighter_ref(w, BV(it)->owner);
    if (!o || melee_item_owner(w, it) != o) return;
    s32 idx = bow_index(w, o);
    if (idx == 0) {
        melee_item_set_state(w, it, 0);
        melee_item_step(w, it);
    } else if (idx == 3 || idx == 6) {
        melee_item_set_state(w, it, 3);
        melee_item_step(w, it);
    }
}

// ref: itlinkbow.c:it_802AF32C — the item's state follows the owner's (Start <-> AirStart keeps the frame)
static void bow_sync(World *w, Entity *it)
{
    MeleeItem *m = melee_item(it);
    Entity *o = fighter_ref(w, BV(it)->owner);
    if (!o || melee_item_owner(w, it) != o) return;
    s32 idx = bow_index(w, o);
    static const s8 same[7] = { 0, 1, 2, 3, 4, 5, 6 }, other[7] = { 3, 4, 5, 0, 1, 2, 6 };
    if (idx < 0 || idx > 6 || m->msid == same[idx]) return;
    if (m->msid == other[idx]) {
        f32 frame = m->anim_frame;
        melee_item_set_state(w, it, idx);
        melee_item_step(w, it);
        m->anim_frame = frame;   // Item_80268DD4
        return;
    }
    melee_item_set_state(w, it, idx);
    melee_item_step(w, it);
}

// ref: itLinkbow_UnkMotion5_Anim
static bool bow_anim(World *w, Entity *it)
{
    MeleeItem *m = melee_item(it);
    Entity *o = fighter_ref(w, BV(it)->owner);
    if (m->msid == 5 || m->msid == 2) {
        if (m->anim_frame == 0.0F || m->anim_frame >= 24.0F) return true;   // (itLinkBow_Logic100_Destroyed: UnsetFv14)
    } else {
        bow_sync(w, it);
    }
    if (!o) return true;
    if (melee_item_owner(w, it) != o) return true;
    return owner_inactive(w, o);
}

// ref: itLinkBow_Logic100_Destroyed
static void bow_destroyed(World *w, Entity *it)
{
    Entity *o = melee_item_owner(w, it);
    if (o) unset_bow(w, o);
}

static const MeleeItemState kBowStates[7] = {
    { bow_anim, NULL, keep }, { bow_anim, NULL, keep }, { bow_anim, NULL, keep }, { bow_anim, NULL, keep },
    { bow_anim, NULL, keep }, { bow_anim, NULL, keep }, { destroy_now, NULL, destroy_now },
};
static const s8 kBowDescs[7] = { 0, 1, 2, 3, 4, 5, -1 };
#define BOW_DEF(k, nm)                                                                                              \
    { .kind = (k), .name = (nm), .states = kBowStates, .nstates = 7, .descs = kBowDescs, .load_states = 7,           \
      .anim_frames = 1, .draw_anim = true, .destroyed = bow_destroyed, .picked_up = bow_picked_up }
static const MeleeItemDef kLinkBow = BOW_DEF(IT_LINK_BOW, "link_bow");
static const MeleeItemDef kCLinkBow = BOW_DEF(IT_CLINK_BOW, "clink_bow");

// ref: itlinkbow.c:it_802AF1A4 — the bow in the right hand, held (Item_8026AB54) but not the fighter's item
static Entity *bow_spawn(World *w, Entity *e, Vec3 pos, s32 kind)
{
    pos.z = 0.0F;
    MeleeItemSpawn sp = { kind, e, pos, FACING(e), -1, false };
    Entity *it = melee_item_spawn(w, &sp);
    if (!it) return NULL;
    BV(it)->owner = ref_of(w, e);
    LKV(w, e)->bow = ref_of(w, it);   // (the game assigns it once the call returns; the pick-up logic sees none yet)
    LKV(w, e)->bow = 0;
    melee_item_attach(w, it, e, kb_lk(w, e) ? KB_JOINT_R3RDNA : melee_part_joint(w, e, PART_RTHUMBNB));   // (Kirby passes FtPart_R3rdNa itself as the joint)
    LKV(w, e)->bow = ref_of(w, it);
    return it;
}

// =====================================================================================================
// The arrow (ref: itlinkarrow.c)
// =====================================================================================================

// itLinkArrow_ItemVars (Item.xDD4) the parts that move it: x18 the tail (the previous position in flight), xA0
// fired, xA4 its damage, xA8 its speed, xE0 the owner; ours: the hitbox's damage was set, the stuck timer. For the
// two trail models (xB4, it_802A7E40's history): x30 the tail of the tick before (prev_tail), x64's rotation z
// (prev_rot), xB0 the flight frames (trails, which turn on itcmd var0 / var1)
typedef struct Arrow {
    Vec3 tail;
    s32 fired;
    s32 damage;
    f32 speed;
    s32 owner;
    s32 dmg_set;
    s32 stuck;
    Vec3 prev_tail;
    f32 prev_rot;
    u8 trails;      // xB0 (capped at 3: only 1 and 2 are read)
    u8 trails_off;  // it_802A8330: the trail models removed (stuck, or its end)
    s8 shield_ft;   // xC4: the fighter whose shield it stuck in (entity, -1)
    u8 _pad;
    f32 shield_ang; // xD8: its angle round the shield's centre
} Arrow;
_Static_assert(sizeof(Arrow) <= sizeof(((MeleeItem *)0)->vars), "Arrow");
static Arrow *AV(Entity *it) { return (Arrow *)melee_item(it)->vars; }
// itLinkArrowAttributes (Article.x4_specialAttributes)
#define ARR_F(w, it, off) be_f32(melee_item_special((w), (it)) + (off))
enum { AR_LIFE = 0x0, AR_SPEED_MIN = 0x4, AR_SPEED_MAX = 0x8, AR_DMG_MIN = 0xC, AR_DMG_MAX = 0x10, AR_HIT_MUL = 0x14,
       AR_STUCK_LIFE = 0x18, AR_GRAV = 0x1C };

// ref: itLinkarrow_UnkMotion0_Anim — the arrow on the string: gone when the owner's bow state ended
static bool arrow_held_anim(World *w, Entity *it)
{
    Arrow *a = AV(it);
    Entity *o = fighter_ref(w, a->owner);
    if (!o) return true;
    if (melee_item_owner(w, it) == o && owner_inactive(w, o)) {
        a->owner = 0;
        return true;
    }
    return false;
}

// ref: itLinkarrow_UnkMotion1_Anim — the hitbox's damage once, the life timer
static bool arrow_fly_anim(World *w, Entity *it)
{
    Arrow *a = AV(it);
    if (!a->dmg_set) {
        melee_item_set_hitbox_damage(w, it, &it->hit.hb[0], (u32)a->damage);   // it_80272460
        a->dmg_set = 1;
    }
    if (a->trails < 3) a->trails++;   // itLinkarrow_UnkMotion1_Anim_inline2: xB0 > 0 turns var0 on, xB0 > 1 var1
    if (life_out(it)) {
        a->trails_off = 1;   // it_802A8330
        return true;
    }
    return false;
}

// ref: itLinkarrow_UnkMotion1_Phys
static void arrow_fly_phys(World *w, Entity *it)
{
    Arrow *a = AV(it);
    a->prev_tail = a->tail;   // (it_802A7E40's x30 takes x24, the tail of the tick before)
    a->tail = it->posture.pos;
    SELF(it).y -= sm_absf(ARR_F(w, it, AR_GRAV));
}

// ref: itLinkarrow_UnkMotion1_Coll -> it_802A9458: the move's segment against the stage; a line stops it there
static bool arrow_fly_coll(World *w, Entity *it)
{
    Arrow *a = AV(it);
    MeleeItem *m = melee_item(it);
    f32 ang = m->facing == 1.0F ? melee_atan2f(it->posture.pos.y - a->tail.y, it->posture.pos.x - a->tail.x)
                                : -melee_atan2f(it->posture.pos.y - a->tail.y, a->tail.x - it->posture.pos.x);
    f32 lim = ARR_F(w, it, 0x20);
    if (sm_absf(ang) > lim) ang = ang < 0.0F ? -lim : lim;
    a->prev_rot = m->rot.z;   // it_802A7E40: x64 takes x54, the rotation of the tick before
    m->rot.z = ang;   // HSD_JObjSetRotationZ(x94): the hitbox's frame
    m->spin = ang;    // (the same root JObj rotation it_80274990 reads: ItemModelDesc spin level 0; the model is drawn by it)
    Vec2 q;
    s32 line = -1;
    if (melee_item_map_segment(w, (Vec2){ a->tail.x, a->tail.y }, (Vec2){ it->posture.pos.x, it->posture.pos.y }, &q, &line)) {
        it->posture.pos.x = q.x, it->posture.pos.y = q.y;
        SELF(it) = v3(0.0F, 0.0F, 0.0F);   // mpGetSpeed of a static line
        melee_item_set_lifetime(w, it, ARR_F(w, it, AR_STUCK_LIFE));   // it_80275158
        a->stuck = 0;
        melee_item_set_state(w, it, 4);
        // it_802A9458: the trail models go (it_802A8330); the sound of the hit, and Young Link's fire arrow keeps burning
        // where it stuck: efSync_Spawn(0x448, gobj, jobj, &(0, 0, 5)), the generator on the arrow's root plus 5 in z
        a->trails_off = 1;
        bool young = it->art.kind == IT_CLINK_ARROW;
        melee_sfx_item_play(w, it, young ? 0x111C2 : 0x27152, 0x7F, 0x40);
        if (young) melee_gfx_joint(w, it, 0x448, MEK_ATTACH_OFFSET, 0, v3(0.0F, 0.0F, 5.0F), 0.0F, 0.0F, 0);
    }
    return false;
}

// The arrow's two trail models for display (itLinkArrowAttributes x24 / x28, loaded at the shot by itLinkArrow_802A850C,
// drawn by it_802A7D8C while itcmd var0 / var1 is 1): model 0 at the tail with the arrow's rotation, model 1 at the tail
// of the tick before with that tick's rotation (it_802A7E40's x24 / x54 and x30 / x64), both 0.02 behind in z, the
// arrow's scale. Returns how many show (0..2), their root matrices in out.
s32 melee_arrow_trail_view(const World *w, const Entity *it, MeleeMtx out[2])
{
    if (it->kind != SM_KIND_ARTICLE || (it->art.kind != IT_LINK_ARROW && it->art.kind != IT_CLINK_ARROW)) return 0;
    const MeleeItem *m = melee_citem(it);
    const Arrow *a = (const Arrow *)m->vars;
    if (m->msid != 1 || a->trails_off || a->trails < 2) return 0;
    s32 n = a->trails >= 3 ? 2 : 1;
    Vec3 sc = m->model_scale > 0.0F ? v3(m->model_scale, m->model_scale, m->model_scale) : m->scale;
    for (s32 k = 0; k < n; k++) {
        Vec3 p = k ? a->prev_tail : a->tail;
        p.z -= 0.02F;
        mskel_srt_mtx(&out[k], sc, v3(m->rot.x, m->rot.y, k ? a->prev_rot : m->rot.z), p);
    }
    return n;
}

// ref: itLinkarrow_UnkMotion4_Anim — stuck: its life runs, then 300 hidden frames more
static bool arrow_stuck_anim(World *w, Entity *it)
{
    Arrow *a = AV(it);
    if (life_out(it)) {
        // ref: itLinkarrow_UnkMotion4_Anim: the first frame the life is out, the puff (it_802787B4(gobj, 0x421): Dolphin has it at the
        // arrow, tick 211 of specials_clink_n), then the model is hidden for the 300 frames more; its destroy at the end is silent (xDCF.b2)
        if (a->stuck == 0) melee_gfx_at(w, it, 0x421, it->posture.pos, 0.0F, 0.0F);
        melee_item(it)->flags |= MIT_HIDDEN | MIT_QUIET;   // it_8026BB44, xDCF.b2
        a->stuck++;
        if (a->stuck > 0x12C) return true;
    }
    return false;
}

// ref: itLinkArrow_Logic98_DmgDealt: the arrow is spent
static bool arrow_dmg_dealt(World *w, Entity *it) { (void)w; SELF(it).x *= 0.0F; return true; }

// ref: ftCo_Guard.c:ftCo_80094098 x ftLib_GetModelScale: the shield bubble's centre (its joint's) and radius
static f32 shield_at(World *w, const Entity *f, Vec2 *c)
{
    MeleeMtx m;
    melee_joint_mtx(w, f, melee_char(w, f)->shield_joint, &m);
    *c = (Vec2){ m.m[0][3], m.m[1][3] };
    return melee_shield_scale(w, f) * ATTR(w, f, model_scaling);
}

// ref: itLinkarrow_UnkMotion2_Phys: stuck in a shield, it rides the bubble at its angle (the bubble moves and shrinks)
static void arrow_shield_place(World *w, Entity *it)
{
    Arrow *a = AV(it);
    Entity *f = a->shield_ft >= 0 && a->shield_ft < w->nentities ? &w->entities[a->shield_ft] : NULL;
    if (!f || f->kind != SM_KIND_FIGHTER || f->game != SM_GAME_MELEE) return;
    Vec2 c;
    f32 r = shield_at(w, f, &c);
    it->posture.pos.x = r * melee_cosf(a->shield_ang) + c.x;
    it->posture.pos.y = r * melee_sinf(a->shield_ang) + c.y;
    it->posture.pos.z = 0.0F;
}

static void arrow_shield_phys(World *w, Entity *it) { arrow_shield_place(w, it); }

// ref: itLinkarrow_UnkMotion2_Anim: gone once its fighter stops shielding (ftLib_IsShielding: GuardOn, Guard, GuardSetOff), or its life is out
static bool arrow_shield_anim(World *w, Entity *it)
{
    Arrow *a = AV(it);
    const Entity *f = a->shield_ft >= 0 && a->shield_ft < w->nentities ? &w->entities[a->shield_ft] : NULL;
    s32 ms = f && f->kind == SM_KIND_FIGHTER ? f->sm.id : -1;
    if (ms != MS_GUARDON && ms != MS_GUARD && ms != MS_GUARDSETOFF) return true;
    if (life_out(it)) {
        a->trails_off = 1;
        return true;
    }
    return false;
}

// ref: itLinkArrow_Logic98_HitShield: an arrow that meets a fighter's shield (it_80272D40 == 0) sticks in it: no speed, the stuck life
// (attributes x18), state 2, the trail models gone; it sits on the bubble at the angle of the midpoint of its flight's last step from the
// bubble's centre. Anything else's shield (an item's) ends it.
static bool arrow_hit_shield(World *w, Entity *it)
{
    Arrow *a = AV(it);
    MeleeItem *m = melee_item(it);
    Entity *f = m->victim >= 0 && m->victim < w->nentities ? &w->entities[m->victim] : NULL;
    // (another game's shield ends it as an item's does: its bubble isn't Melee's to ride; reading it as Melee's crashed)
    if (!f || f->kind != SM_KIND_FIGHTER || f->game != SM_GAME_MELEE) return true;
    melee_item_set_lifetime(w, it, ARR_F(w, it, AR_STUCK_LIFE));   // it_80275158
    SELF(it) = v3(0.0F, 0.0F, 0.0F);                                // itResetVelocity
    melee_item_set_state(w, it, 2);
    a->trails_off = 1;                                              // it_802A8330
    a->shield_ft = (s8)m->victim;
    Vec2 c;
    shield_at(w, f, &c);
    a->shield_ang = melee_atan2f(0.5F * (it->posture.pos.y + a->tail.y) - c.y, 0.5F * (it->posture.pos.x + a->tail.x) - c.x);
    arrow_shield_place(w, it);
    return false;
}

// ref: itLinkArrow_Logic98_Reflected
static bool arrow_reflected(World *w, Entity *it)
{
    (void)w;
    MeleeItem *m = melee_item(it);
    m->facing = -m->facing;
    it->posture.facing = m->facing < 0.0F ? -1 : 1;
    m->rot.y = (f32)(MELEE_PI_2 * (f64)m->facing);
    SELF(it).x = -SELF(it).x;
    SELF(it).y = -SELF(it).y;
    SELF(it).z = 0.0F;
    it->posture.pos.x += SELF(it).x;
    it->posture.pos.y += SELF(it).y;
    it->posture.pos.z = 0.0F;
    return false;
}

// ref: itLinkArrow_Logic98_Destroyed — an unfired arrow lets go of its owner
static void arrow_destroyed(World *w, Entity *it)
{
    Arrow *a = AV(it);
    if (!a->fired) {
        Entity *o = fighter_ref(w, a->owner);
        if (o && melee_item_owner(w, it) == o) unset_arrow(w, o);
    }
    a->owner = 0;
}

// ref: itLinkArrow_Logic98_PickedUp
static void arrow_picked_up(World *w, Entity *it) { melee_item_set_state(w, it, 0); }

static const MeleeItemState kArrowStates[5] = {
    { arrow_held_anim, NULL, keep },
    { arrow_fly_anim, arrow_fly_phys, arrow_fly_coll },
    { arrow_shield_anim, arrow_shield_phys, keep },   // stuck in a shield
    { keep, NULL, keep },
    { arrow_stuck_anim, NULL, keep },
};
static const s8 kArrowDescs[5] = { -1, 0, -1, -1, -1 };
#define ARROW_DEF(k, nm)                                                                                            \
    { .kind = (k), .name = (nm), .states = kArrowStates, .nstates = 5, .descs = kArrowDescs, .load_states = 5,       \
      .dmg_dealt = arrow_dmg_dealt, .clanked = destroy_now, .hit_shield = arrow_hit_shield, .reflected = arrow_reflected, \
      .destroyed = arrow_destroyed, .picked_up = arrow_picked_up,                                                    \
      .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_SHIELDABLE | SM_ARTF_CLANK_FIGHTER }
static const MeleeItemDef kLinkArrow = ARROW_DEF(IT_LINK_ARROW, "link_arrow");
static const MeleeItemDef kCLinkArrow = ARROW_DEF(IT_CLINK_ARROW, "clink_arrow");

// ref: itlinkarrow.c:it_802A83E0 — the arrow on the string, held from the left thumb
static Entity *arrow_spawn(World *w, Entity *e, Vec3 pos, s32 kind)
{
    pos.z = 0.0F;
    MeleeItemSpawn sp = { kind, e, pos, FACING(e), -1, false };
    Entity *it = melee_item_spawn(w, &sp);
    if (!it) return NULL;
    Arrow *a = AV(it);
    memset(a, 0, sizeof *a);
    melee_item_set_lifetime(w, it, ARR_F(w, it, AR_LIFE));
    a->owner = ref_of(w, e);
    melee_item_attach(w, it, e, kb_lk(w, e) ? KB_PART_RHANDN : melee_part_joint(w, e, PART_LTHUMBNB));   // (Kirby passes FtPart_RHandN itself as the joint)
    return it;
}

// ref: itlinkarrow.c:it_802A8398 — the arrow follows the string: its head at the right thumb, its tail at the left
static void arrow_follow(Entity *it, Vec3 rpos, Vec3 lpos)
{
    it->posture.pos = rpos;
    AV(it)->tail = lpos;
}

// ref: itlinkarrow.c:itLinkArrow_802A850C — fired from rpos with the string's charge
static void arrow_fire(World *w, Entity *it, Entity *e, Vec3 rpos, Vec3 lpos, f32 angle, f32 charge, f32 max)
{
    Arrow *a = AV(it);
    MeleeItem *m = melee_item(it);
    melee_item_set_lifetime(w, it, ARR_F(w, it, AR_LIFE) + ARR_F(w, it, AR_STUCK_LIFE));   // it_80275158(x0 + x18)
    Entity *o = fighter_ref(w, a->owner);
    if (!o || melee_item_owner(w, it) != o) return;
    melee_item_set_lifetime(w, it, ARR_F(w, it, AR_LIFE));   // it_802A8C7C
    melee_item_release(w, it, it->posture.pos, v3(0.0F, 0.0F, 0.0F), 1.0F, MELEE_RELEASE_LET_GO);   // it_8027429C
    // The JObj was put at the hand (it_80273B50); the item's own position set below reaches it a frame later, so the
    // hitbox made now is placed from here (melee.link.arrow-first-hitbox)
    m->root_pos = it->posture.pos;
    m->root_pos_on = 1;
    m->flags &= ~(u32)(MIT_THROWN | MIT_LIFE);   // xDC8.x14 = 0, it_8026B3A8
    a->speed = (charge * ((ARR_F(w, it, AR_SPEED_MAX) - ARR_F(w, it, AR_SPEED_MIN)) / max)) + ARR_F(w, it, AR_SPEED_MIN);
    a->damage = (s32)((charge * ((ARR_F(w, it, AR_DMG_MAX) - ARR_F(w, it, AR_DMG_MIN)) / max)) + ARR_F(w, it, AR_DMG_MIN));
    m->facing = FACING(o);
    it->posture.facing = o->posture.facing;
    m->rot.y = (f32)(MELEE_PI_2 * (f64)m->facing);
    it->posture.pos = it->posture.pos_prev = rpos;
    a->tail = lpos;
    SELF(it).x = m->facing * (a->speed * melee_cosf(angle));
    SELF(it).y = a->speed * melee_sinf(angle);
    SELF(it).z = 0.0F;
    m->rot.z = angle;   // HSD_JObjSetRotationZ
    m->spin = angle;    // (the root's rotation, as in arrow_fly_coll)
    a->fired = 1;
    a->dmg_set = 0;
    melee_item_set_state(w, it, 1);   // (the game enters the flight state first: its hitbox is placed from the hand all the same)
    m->flags &= ~(u32)(MIT_THROWN | MIT_LIFE);
}

// =====================================================================================================
// Neutral B: the bow (ref: ftlinkspecialn.c)
// =====================================================================================================

static s32 bow_kind(const World *w, const Entity *e) { return NA(w, e, x10); }
static s32 arrow_kind(const World *w, const Entity *e) { return NA(w, e, xC); }

// ref: ftLink/ftlinkspecialn.c:isDrawback — true when the bow could not be drawn
static bool is_drawback(World *w, Entity *e)
{
    if (LKV(w, e)->bow) return true;
    Vec3 pos = kb_lk(w, e) ? kb_part(w, e, KB_JOINT_R3RDNA) : part_point(w, e, PART_RTHUMBNB);   // (Kirby: parts[R3rdNa])
    Entity *bow = bow_spawn(w, e, pos, bow_kind(w, e));
    if (!bow) return true;
    set_dmg_cb(e);
    return false;
}

// ref: isDrawn — the script (cmd var 0) nocks an arrow
static bool is_drawn(World *w, Entity *e)
{
    if (CMD_VAR(e, 0) == 1 && !LKV(w, e)->arrow) {
        CMD_VAR(e, 0) = 0;
        Vec3 pos = kb_lk(w, e) ? kb_part(w, e, KB_PART_RHANDN) : part_point(w, e, PART_LTHUMBNB);   // (Kirby: parts[RHandN])
        Entity *arrow = arrow_spawn(w, e, pos, arrow_kind(w, e));
        LKV(w, e)->arrow = ref_of(w, arrow);
        if (!arrow) return true;
        set_dmg_cb(e);
    }
    return false;
}

// ref: animate / animate_nopad — the arrow follows the string
static void bow_animate(World *w, Entity *e)
{
    Entity *arrow = item_ref(w, LKV(w, e)->arrow);
    // Kirby's (ftKb_LkSpecialNStart_Anim ..): ftKb_Init_803B7548's zero vectors, not the hands' points
    if (arrow && kb_lk(w, e)) arrow_follow(arrow, v3(0.0F, 0.0F, 0.0F), v3(0.0F, 0.0F, 0.0F));
    else if (arrow) arrow_follow(arrow, part_point(w, e, PART_RTHUMBNB), part_point(w, e, PART_LTHUMBNB));
}

static void drop_bow_items(World *w, Entity *e)
{
    // ftLk_SpecialN_UnsetArrow / UnsetFv14: only the references; the items go on their own
    unset_arrow(w, e);
    unset_bow(w, e);
}

// ref: ftLk_SpecialN_Enter
static void n_enter(World *w, Entity *e)
{
    MV_F(e, MV_DRAWN) = MV_F(e, MV_CHARGE) = 0.0F;
    MV_I(e, MV_PARTS) = 0;
    clear_cmd_vars(e);
    melee_land_from_air(w, e);   // ftCommon_8007D7FC
    SELF(e).y = 0.0F;
    change(w, e, lms(w, e, LK_MS_NSTART), MF_NONE);
    set_dmg_cb(e);
    melee_set_anim_rate(e, NA(w, e, specialn_anim_rate));
    melee_anim_step(w, e);
    if (is_drawback(w, e)) {
        drop_bow_items(w, e);
        melee_wait_enter(w, e, 0.0F);   // ft_8008A2BC
    }
}

// ref: ftLk_SpecialAirN_Enter
static void air_n_enter(World *w, Entity *e)
{
    MV_F(e, MV_DRAWN) = MV_F(e, MV_CHARGE) = 0.0F;
    MV_I(e, MV_PARTS) = 0;
    clear_cmd_vars(e);
    change(w, e, lms(w, e, LK_MS_AIRNSTART), MF_NONE);
    set_dmg_cb(e);
    melee_set_anim_rate(e, NA(w, e, specialn_anim_rate));
    melee_anim_step(w, e);
    if (is_drawback(w, e)) {
        drop_bow_items(w, e);
        if (NA(w, e, x8) == 0.0F) melee_fall_enter(w, e);
        else melee_fallspecial_enter(w, e, 1, 0, true, 1.0F, NA(w, e, x8));   // ftCo_80096900
    }
}

static void bow_fell(World *w, Entity *e)
{
    drop_bow_items(w, e);
    if (NA(w, e, x8) == 0.0F) melee_fall_enter(w, e);
    else melee_fallspecial_enter(w, e, 1, 0, true, 1.0F, NA(w, e, x8));
}

// ref: ftLk_SpecialNStart_Anim / ftLk_SpecialAirNStart_Anim
static void nstart_anim_common(World *w, Entity *e, bool air)
{
    if (CMD_VAR(e, 2) && MV_F(e, MV_DRAWN) == 0.0F) {
        MV_F(e, MV_DRAWN) = 1.0F;
        CMD_VAR(e, 2) = 0;
    }
    if (!air) melee_set_anim_rate(e, NA(w, e, specialn_anim_rate));
    if (!is_drawn(w, e)) {
        bow_animate(w, e);
        if (!melee_anim_remaining(e)) {
            change(w, e, lms(w, e, air ? LK_MS_AIRNLOOP : LK_MS_NLOOP), MF_LK_BASE);
            set_dmg_cb(e);
            melee_anim_step(w, e);
        }
    } else {
        drop_bow_items(w, e);
        if (air) bow_fell(w, e);
        else melee_wait_enter(w, e, 0.0F);
    }
}
static void nstart_anim(World *w, Entity *e) { nstart_anim_common(w, e, false); }
static void airnstart_anim(World *w, Entity *e) { nstart_anim_common(w, e, true); }

static void nloop_anim(World *w, Entity *e) { bow_animate(w, e); }

// ref: updateParts — the held item's hand pose once the bow is put away (presentation)
static void nend_anim_common(World *w, Entity *e, bool air)
{
    if (!melee_anim_remaining(e)) {
        if (air) {
            unset_arrow(w, e);
            unset_bow(w, e);
            bow_fell(w, e);
        } else {
            unset_bow(w, e);
            melee_wait_enter(w, e, 0.0F);
        }
    }
}
static void nend_anim(World *w, Entity *e) { nend_anim_common(w, e, false); }
static void airnend_anim(World *w, Entity *e) { nend_anim_common(w, e, true); }

// ref: ftLk_SpecialNStart_IASA / SpecialAirNStart_IASA: once drawn the charge counts; letting go of B fires
static void nstart_iasa_common(World *w, Entity *e, s32 end_ms)
{
    if (MV_F(e, MV_DRAWN) == 0.0F) return;
    MV_F(e, MV_CHARGE) += 1.0F;
    if (MV_F(e, MV_CHARGE) > NA(w, e, x0)) MV_F(e, MV_CHARGE) = NA(w, e, x0);
    if (!(IN(e)->held[0] & PAD_B)) {
        change(w, e, lms(w, e, end_ms), MF_LK_BASE);
        set_dmg_cb(e);
    }
}
static void nstart_iasa(World *w, Entity *e) { nstart_iasa_common(w, e, LK_MS_NEND); }
static void airnstart_iasa(World *w, Entity *e) { nstart_iasa_common(w, e, LK_MS_AIRNEND); }

// ref: doLoopIASA: fully charged
static void nloop_iasa_common(World *w, Entity *e, s32 end_ms)
{
    MV_F(e, MV_CHARGE) = NA(w, e, x0);
    if (!(IN(e)->held[0] & PAD_B)) {
        change(w, e, lms(w, e, end_ms), MF_LK_BASE);
        set_dmg_cb(e);
    }
}
static void nloop_iasa(World *w, Entity *e) { nloop_iasa_common(w, e, LK_MS_NEND); }
static void airnloop_iasa(World *w, Entity *e) { nloop_iasa_common(w, e, LK_MS_AIRNEND); }

static void n_ground_phys(World *w, Entity *e) { (void)w; melee_phys_ground_friction(w, e); }
static void n_air_phys(World *w, Entity *e) { melee_phys_air_hitstun(w, e); }

// ref: doEndColl — cmd var 1 looses the arrow
static void n_end_coll_fire(World *w, Entity *e)
{
    Entity *arrow = item_ref(w, LKV(w, e)->arrow);
    if (CMD_VAR(e, 1) != 1 || !arrow) return;
    CMD_VAR(e, 1) = 0;
    Vec3 rpos = part_point(w, e, PART_RTHUMBNB), lpos = part_point(w, e, PART_LTHUMBNB);
    if (kb_lk(w, e)) rpos = kb_part(w, e, KB_JOINT_R3RDNA), lpos = kb_part(w, e, KB_PART_RHANDN);   // (ftKb_SpecialNLk800FB6DC: parts[44], [39])
    rpos.z = lpos.z = 0.0F;
    arrow_fire(w, arrow, e, rpos, lpos, (f32)(5.0 * MELEE_PI / 180.0), MV_F(e, MV_CHARGE), NA(w, e, x0));
    unset_arrow(w, e);
}

static bool on_ground_run_off(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5); }   // ft_80082708
static bool air_landed(World *w, Entity *e) { return melee_env_air(w, e, 0, true); }                            // ft_80081D0C

static void n_ground_coll(World *w, Entity *e, s32 air_ms)
{
    if (on_ground_run_off(w, e)) return;
    melee_ground_to_air(w, e, lms(w, e, air_ms), MF_LK_COLL | MF_LK_BASE);
    set_dmg_cb(e);
    melee_anim_step(w, e);
}
static void n_air_coll(World *w, Entity *e, s32 ground_ms)
{
    if (!air_landed(w, e)) return;
    melee_air_to_ground(w, e, lms(w, e, ground_ms), MF_LK_COLL | MF_LK_BASE);
    set_dmg_cb(e);
    melee_anim_step(w, e);
}
static void nstart_coll(World *w, Entity *e) { n_ground_coll(w, e, LK_MS_AIRNSTART); }
static void nloop_coll(World *w, Entity *e) { n_ground_coll(w, e, LK_MS_AIRNLOOP); }
static void nend_coll(World *w, Entity *e)
{
    n_end_coll_fire(w, e);
    n_ground_coll(w, e, LK_MS_AIRNEND);
}
static void airnstart_coll(World *w, Entity *e) { n_air_coll(w, e, LK_MS_NSTART); }
static void airnloop_coll(World *w, Entity *e) { n_air_coll(w, e, LK_MS_NLOOP); }
static void airnend_coll(World *w, Entity *e)
{
    n_end_coll_fire(w, e);
    n_air_coll(w, e, LK_MS_NEND);
}

// ref: ftLk_800EAF58 (take_dmg_cb / death2_cb): a hit loses the boomerang, the hookshot, the arrow and the bow
static void milk_remove(World *w, Entity *e);
static void take_dmg(World *w, Entity *e)
{
    LinkVars *v = FV(e);
    Entity *it = item_ref(w, v->boomerang);
    if (it) {   // ftLk_SpecialS_RemoveBoomerang1
        melee_item_destroy(w, it);
        v->used_boomerang = 0;
        v->boomerang = 0;
    }
    if ((it = item_ref(w, v->hookshot))) {   // ftCo_800D94D8
        melee_item_destroy(w, it);
        v->hookshot = 0;
    }
    if ((it = item_ref(w, v->arrow))) {   // ftLk_SpecialN_ProcessFv10: it_802A8A7C
        melee_item_destroy(w, it);
        v->arrow = 0;
    }
    if ((it = item_ref(w, v->bow))) {   // ProcessFv14: it_802AF304
        melee_item_destroy(w, it);
        v->bow = 0;
    }
    milk_remove(w, e);   // ftCl_Init_80149268
}

// =====================================================================================================
// The boomerang (ref: itlinkboomerang.c)
// =====================================================================================================

// itLinkBoomerang_ItemVars (Item.xDD4) as the sim needs it: xF74 its heading, xF7C the glance limit (cos), xF80 the
// homing frames left, xF84 the turn rate, xF98 the thrower, xDE8 reflected
typedef struct Boom {
    f32 angle, steer_cos, homing, turn;
    s32 thrower, reflected;
    f32 carry;   // the return state's animation frame to resume at (0: none)
    // presentation the sim keeps: the model's spinning child joint takes the throwing hand's rotation (it_802A0534:
    // HSD_MtxGetRotation of the hand's matrix, kept over every state change), and the return turns its z by xF88 for
    // the attribute x8's frames (itLinkboomerang_UnkMotion3_Anim, xDE4 the frames left)
    Vec3 child_r;
    f32 child_dz;
    s32 child_frames;
} Boom;
_Static_assert(sizeof(Boom) <= sizeof(((MeleeItem *)0)->vars), "Boom");
static Boom *BM(Entity *it) { return (Boom *)melee_item(it)->vars; }
// itLinkBoomerangAttributes (Article.x4_specialAttributes)
#define BM_F(w, it, off) ((off) == BM_SPIN_FRAMES ? (f32)be_u32(melee_item_special((w), (it)) + (off)) : be_f32(melee_item_special((w), (it)) + (off)))
enum { BM_LIFE = 0x0, BM_LIFE_SMASH = 0x4, BM_DECEL = 0xC, BM_SPEED_CAP = 0x14, BM_MIN_SPEED = 0x18, BM_GLANCE_DEG = 0x1C,
       BM_TURN_DEG = 0x20, BM_TURN_HIT_DEG = 0x24, BM_HOMING = 0x28, BM_CATCH = 0x2C, BM_RATE = 0x30, BM_SPIN_FRAMES = 0x8 };
#define DEG2RAD(d) ((f32)((d) * (MELEE_PI / 180.0)))
#define ICMD(it, i) ((it)->sm.script_flags[(i)])   // Item.xDAC / xDB0 / xDB4 (the item script's command variables)

static void clamp_tau(f32 *a)
{
    if ((f64)*a > 2.0 * MELEE_PI) *a = (f32)((f64)*a - 2.0 * MELEE_PI);
    else if ((f64)*a < -2.0 * MELEE_PI) *a = (f32)((f64)*a + 2.0 * MELEE_PI);
}
static void clamp_pi_tau(f32 *a)
{
    if ((f64)*a < -MELEE_PI) *a = (f32)((f64)*a + 2.0 * MELEE_PI);
    else if ((f64)*a > MELEE_PI) *a = (f32)((f64)*a - 2.0 * MELEE_PI);
}
// norm_xF74: the model's z rotation
static void boom_rot(Entity *it)
{
    MeleeItem *m = melee_item(it);
    m->rot.z = m->facing == 1.0F ? BM(it)->angle : (f32)((f64)BM(it)->angle - MELEE_PI);
    m->spin = m->rot.z;   // it_80274990: the ECB turns with the root JObj (ItemModelDesc spin level 0)
}

// ref: ftLk_SpecialS_RemoveBoomerang0
static void remove_boomerang0(Entity *o)
{
    FV(o)->used_boomerang = 0;
    FV(o)->boomerang = 0;
}
// ref: itlinkboomerang.c:remove_boomerang
static void boom_remove(World *w, Entity *it)
{
    Entity *o = melee_item_owner(w, it);
    if (o && ref_of(w, o) == BM(it)->thrower && !BM(it)->reflected) remove_boomerang0(o);
}

// ref: ftLk_SpecialS_Is2071b0_5to13 / _1to13: the thrower's motion state class (MotionState.x4_flags' x2071_b0_3)
static bool class_in(World *w, Entity *o, u32 lo, u32 hi)
{
    u32 c = (melee_ms_x2070(w, o) >> 20) & 0xF;
    return c >= lo && c <= hi;
}

// ref: itLinkboomerang_UnkMotion0_Anim — in the hand: gone when the thrower is in a hit-like state
static bool boom_held_anim(World *w, Entity *it)
{
    Entity *o = fighter_ref(w, BM(it)->thrower);
    return o && class_in(w, o, 5, 13);
}

// ref: it_802A1948 / it_802A19E0: it turns round and heads back to the thrower (`hit`: the faster turn after a hit)
static void boom_return(World *w, Entity *it, bool hit)
{
    Boom *b = BM(it);
    b->angle = b->angle <= 0.0F ? (f32)((f64)b->angle + MELEE_PI) : (f32)((f64)b->angle - MELEE_PI);   // clamp_angle_pi
    b->turn = DEG2RAD(BM_F(w, it, hit ? BM_TURN_HIT_DEG : BM_TURN_DEG));
    b->homing = BM_F(w, it, BM_HOMING);
    f32 frame = melee_item(it)->anim_frame;
    f32 old_rate = melee_item(it)->frame_rate;
    bool from2 = melee_item(it)->msid == 2;
    melee_item_set_state_ex(w, it, 3, MELEE_ISF_HIT_PRESERVE);   // Item_80268E5C(.., 0x12 / 0x110): the hitboxes go on
    // 0x110 runs the new animation on from where the old one was: that frame, a step of the old rate and one of the new
    // (fitted to Dolphin's traces: divergence melee.link.boomerang-anim)
    b->carry = from2 ? frame + old_rate + 1.0F : 0.0F;
    boom_rot(it);
    // xF88 = -(2 * the child's z rotation) / x8, xDE4 = x8: the child turns to its mirror over the return's first frames
    b->child_frames = (s32)BM_F(w, it, BM_SPIN_FRAMES);
    b->child_dz = b->child_frames ? -(2.0F * b->child_r.z) / (f32)b->child_frames : 0.0F;
}

// ref: it_802A0C34 — the life timer (the trail and the sound are presentation)
static bool boom_life_anim(World *w, Entity *it)
{
    (void)w;
    if (it->art.life <= 0.0F) return true;
    it->art.life -= 1.0F;
    return false;
}

// ref: itLinkboomerang_UnkMotion1_Anim / UnkMotion2_Anim: the item script's cmd var 0 enters the second hitbox (it_802A10E4)
static bool boom_flight_anim(World *w, Entity *it)
{
    if (ICMD(it, 0) == 1) {
        melee_item_set_state(w, it, 2);
        melee_item(it)->frame_rate = BM_F(w, it, BM_RATE);   // lb_8000BA0C(child, x30)
        boom_rot(it);
        ICMD(it, 0) = 2;
    }
    return boom_life_anim(w, it);
}

// ref: itLinkboomerang_UnkMotion1_Phys / UnkMotion2_Phys: slows to the minimum, then turns round
static void boom_phys12(World *w, Entity *it)
{
    Boom *b = BM(it);
    if (b->reflected) return;
    Vec3 *v = &SELF(it);
    f32 len = melee_sqrtf(v->x * v->x + v->y * v->y) - BM_F(w, it, BM_DECEL);
    if (len < BM_F(w, it, BM_MIN_SPEED)) {
        len = BM_F(w, it, BM_MIN_SPEED);
        boom_return(w, it, false);
    }
    v->x = len * melee_cosf(b->angle);
    v->y = len * melee_sinf(b->angle);
}

// ref: it_802A15EC — a wall, ceiling or floor: a glancing blow mirrors it, a head-on one turns it back
static void boom_glance(World *w, Entity *it, Vec2 n)
{
    Boom *b = BM(it);
    Vec3 *v = &SELF(it);
    f32 c = (v->x * n.x + v->y * n.y) / (melee_sqrtf(v->x * v->x + v->y * v->y) * melee_sqrtf(n.x * n.x + n.y * n.y));
    if (!(c < 0.0F)) return;
    if (c > b->steer_cos) {
        f32 f = (n.x * v->x + n.y * v->y) * -2.0F;   // lbVector_Mirror
        v->x += n.x * f;
        v->y += n.y * f;
        b->angle = melee_atan2f(v->y, v->x);
        clamp_tau(&b->angle);
        boom_rot(it);
        it->situation = SM_AIR;   // it_802762BC
    } else {
        boom_return(w, it, false);
    }
}

// ref: itLinkboomerang_UnkMotion2_Coll
static bool boom_coll12(World *w, Entity *it)
{
    Boom *b = BM(it);
    if (b->reflected) return false;
    u32 hit = melee_item_collide_air(w, it);   // it_8026E0F4
    boom_rot(it);
    if (melee_item(it)->facing == -1.0F) {
        if (hit & SM_COLL_RWALL) boom_glance(w, it, it->coll.rwall_normal);
        else if (hit & SM_COLL_CEIL) boom_glance(w, it, it->coll.ceil_normal);
        else if (hit & SM_COLL_FLOOR) boom_glance(w, it, it->coll.floor_normal);
    } else {
        if (hit & SM_COLL_LWALL) boom_glance(w, it, it->coll.lwall_normal);
        else if (hit & SM_COLL_CEIL) boom_glance(w, it, it->coll.ceil_normal);
        else if (hit & SM_COLL_FLOOR) boom_glance(w, it, it->coll.floor_normal);
    }
    return false;
}

// ref: it_802A13EC — steer toward the thrower (while the homing frames last); the distance to it
static f32 boom_steer(World *w, Entity *it)
{
    Boom *b = BM(it);
    f32 ret = 0.0F;
    Entity *o = fighter_ref(w, b->thrower);
    if (!o) return ret;
    f32 py = o->posture.pos.y + DA(w, o, specialhi_pos_y_offset);   // ftLk_SpecialHi_GetPosWithAdjustedY
    f32 dy = py - it->posture.pos.y, dx = o->posture.pos.x - it->posture.pos.x;
    ret = melee_sqrtf(dx * dx + dy * dy);
    if (b->homing > 0.0F) b->homing -= 1.0F;
    else return ret;
    f32 a = melee_atan2f(dy, dx);
    clamp_pi_tau(&a);
    a -= b->angle;
    clamp_pi_tau(&a);
    if (a > b->turn) a = b->turn;
    else if (a < -b->turn) a = -b->turn;
    b->angle += a;
    clamp_tau(&b->angle);
    boom_rot(it);
    return ret;
}

static void s2_enter(World *w, Entity *e);

// ref: itLinkboomerang_UnkMotion3_Phys (+ _sub): accelerates home; within reach of the thrower it is caught
static void boom_phys3(World *w, Entity *it)
{
    Boom *b = BM(it);
    if (b->reflected) return;
    Vec3 *v = &SELF(it);
    f32 len = melee_sqrtf(v->x * v->x + v->y * v->y) + BM_F(w, it, BM_DECEL);
    f32 cap = BM_F(w, it, BM_SPEED_CAP);
    if (len > cap) len = cap;
    v->x = len * melee_cosf(b->angle);
    v->y = len * melee_sinf(b->angle);
    f32 dist = boom_steer(w, it);
    if (melee_item(it)->msid == 3 && dist < BM_F(w, it, BM_CATCH)) {
        Entity *o = fighter_ref(w, b->thrower);
        if (o) {
            if (!class_in(w, o, 1, 13) && !H(o)->in_hitlag) {
                s2_enter(w, o);   // ftLk_SpecialS2_Enter, then held again from the left thumb (Item_8026AB54)
                melee_item_attach(w, it, o, melee_part_joint(w, o, PART_LTHUMBNB));
            } else {
                boom_remove(w, it);
                melee_item_destroy(w, it);   // Item_8026A8EC
            }
        }
    }
}

// ref: itLinkboomerang_UnkMotion3_Anim (the spin is presentation)
static bool boom_return_anim(World *w, Entity *it)
{
    Boom *b = BM(it);
    if (b->child_frames != 0) {   // itLinkboomerang_UnkMotion3_Anim: the child's z rotation += xF88 while xDE4 runs
        b->child_r.z += b->child_dz;
        b->child_frames--;
    }
    if (b->carry != 0.0F) {
        melee_item(it)->anim_frame = b->carry;
        b->carry = 0.0F;
    }
    return boom_life_anim(w, it);
}

// ref: itLinkBoomerang_Logic18_Destroyed
static void boom_destroyed(World *w, Entity *it)
{
    boom_remove(w, it);
    BM(it)->thrower = 0;
}

// ref: it_802A1F08 / it_802A1FA8 / itLinkBoomerang_Logic18_Absorbed: a hit, a clank or an absorb turns it back
static bool boom_hit(World *w, Entity *it)
{
    s32 ms = melee_item(it)->msid;
    if (!BM(it)->reflected && (ms == 1 || ms == 2)) boom_return(w, it, true);
    return false;
}
// ref: it_802A2288 (Logic18_HitShield): the same in any state but the return
static bool boom_hit_shield(World *w, Entity *it)
{
    if (!BM(it)->reflected && melee_item(it)->msid != 3) boom_return(w, it, true);
    return false;
}
// ref: it_802A2320 (Logic18_ShieldBounced)
static bool boom_shield_bounced(World *w, Entity *it)
{
    (void)w;
    Boom *b = BM(it);
    Vec3 *v = &SELF(it);
    Vec3 n = melee_item(it)->shield_normal;
    f32 f = (n.x * v->x + n.y * v->y) * -2.0F;
    v->x += n.x * f;
    v->y += n.y * f;
    b->angle = melee_atan2f(v->y, v->x);
    clamp_tau(&b->angle);
    boom_rot(it);
    return false;
}
// ref: it_802A20E8 (Logic18_Reflected): the reflector's now; it flies straight away from its owner (the reflector after the hand-over)
static bool boom_reflected(World *w, Entity *it)
{
    Boom *b = BM(it);
    if (b->reflected) return false;
    // (a reflect that keeps the owner, xDCC_b1: Mewtwo's Confusion, sends it away from the reflector, xC64_reflectGObj, instead: the probe's
    // boomerang turns back at -1.46; claim melee.link.boomerang-confusion)
    Entity *o = (melee_item(it)->flags & MIT_KEEP_OWNER) ? world_entity(w, it->art.by) : melee_item_owner(w, it);
    b->reflected = 1;
    it->art.life = melee_item(it)->halflife;
    if (o) {
        const u8 *at = melee_attr(w, o);
        Vec3 c = melee_joint_point(w, o, ftCo_DatAttrs_camera_zoom_target_bone(at),
                                   v3(ftCo_DatAttrs_x170_x(at), ftCo_DatAttrs_x170_y(at), ftCo_DatAttrs_x170_z(at)));
        f32 dx = it->posture.pos.x - c.x, dy = it->posture.pos.y - c.y;
        b->angle = melee_atan2f(dy, dx);
    }
    clamp_tau(&b->angle);
    Vec3 *v = &SELF(it);
    f32 len = melee_sqrtf(v->x * v->x + v->y * v->y);
    v->x = it->art.speed_mul * (len * melee_cosf(b->angle));
    v->y = it->art.speed_mul * (len * melee_sinf(b->angle));
    Entity *t = fighter_ref(w, b->thrower);
    if (t) remove_boomerang0(t);
    boom_rot(it);
    return false;
}
// ref: it_802A0E70 (Logic18_PickedUp): in the hand
static void boom_picked_up(World *w, Entity *it) { melee_item_set_state(w, it, 0); }
// ref: it_802A0F88 (Logic18_Thrown)
static void boom_thrown(World *w, Entity *it) { melee_item_set_state(w, it, 1); }
static void boom_noop(World *w, Entity *it) { (void)w, (void)it; }

static const MeleeItemState kBoomStates[4] = {
    { boom_held_anim, NULL, NULL },
    { boom_flight_anim, boom_phys12, boom_coll12 },
    { boom_flight_anim, boom_phys12, boom_coll12 },
    { boom_return_anim, boom_phys3, NULL },
};
static const s8 kBoomDescs[4] = { -1, 0, 1, 2 };
// presentation: the thrown boomerang's child joint keeps the hand's rotation (Boom.child_r); in the hand, its own
static bool boom_draw_child(const Entity *it, Vec3 *rot, bool *hidden)
{
    (void)hidden;
    const MeleeItem *m = melee_citem(it);
    if (m->msid < 1) return false;
    *rot = ((const Boom *)m->vars)->child_r;
    return true;
}
#define BOOM_DEF(k, nm)                                                                                              \
    { .kind = (k), .name = (nm), .states = kBoomStates, .nstates = 4, .descs = kBoomDescs, .load_states = 4,         \
      .anim_frames = 1, .draw_anim = true, .draw_child = boom_draw_child, .dmg_dealt = boom_hit, .clanked = boom_hit,   \
      .absorbed = boom_hit,                                                                                            \
      .hit_shield = boom_hit_shield, .shield_bounced = boom_shield_bounced, .reflected = boom_reflected,            \
      .destroyed = boom_destroyed, .picked_up = boom_picked_up, .thrown = boom_thrown, .dropped = boom_noop,         \
      .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE |            \
                   SM_ARTF_SHIELD_BOUNCE | SM_ARTF_CLANK_FIGHTER }
static const MeleeItemDef kLinkBoomerang = BOOM_DEF(IT_LINK_BOOMERANG, "link_boomerang");
static const MeleeItemDef kCLinkBoomerang = BOOM_DEF(IT_CLINK_BOOMERANG, "clink_boomerang");

// ref: itlinkboomerang.c:it_802A013C — in the left hand
static Entity *boom_spawn(World *w, Entity *e, Vec3 pos, s32 kind)
{
    MeleeItemSpawn sp = { kind, e, pos, FACING(e), -1, false };
    Entity *it = melee_item_spawn(w, &sp);
    if (!it) return NULL;
    Boom *b = BM(it);
    memset(b, 0, sizeof *b);
    melee_item_set_lifetime(w, it, (f32)be_u32(melee_item_special(w, it) + BM_LIFE));
    ICMD(it, 0) = ICMD(it, 1) = ICMD(it, 2) = 0;
    b->steer_cos = -melee_sinf(DEG2RAD(BM_F(w, it, BM_GLANCE_DEG)));
    b->thrower = ref_of(w, e);
    melee_item_attach(w, it, e, melee_part_joint(w, e, PART_LTHUMBNB));
    return it;
}

// ref: itlinkboomerang.c:it_802A0534 — thrown with the velocity `vel` and the heading `angle`
// ref: mtx.c:HSD_MtxGetRotation — a matrix's Euler angles (x, y, z; the joints' order) with each column's scale divided
// out. asin(v) is atan2(v, sqrt(1 - v * v)) here (no libm in the sim).
static Vec3 mtx_euler(const MeleeMtx *m)
{
    const f32 kMin = 1.17549435e-38F;   // FLOAT_MIN
    Vec3 r = v3(0.0F, 0.0F, 0.0F);
    f32 l0 = melee_sqrtf(m->m[0][0] * m->m[0][0] + m->m[1][0] * m->m[1][0] + m->m[2][0] * m->m[2][0]);
    f32 l1 = melee_sqrtf(m->m[0][1] * m->m[0][1] + m->m[1][1] * m->m[1][1] + m->m[2][1] * m->m[2][1]);
    f32 l2 = melee_sqrtf(m->m[0][2] * m->m[0][2] + m->m[1][2] * m->m[1][2] + m->m[2][2] * m->m[2][2]);
    if (l0 < kMin || l1 < kMin || l2 < kMin) return r;
    f32 t = -m->m[2][0] / l0;
    r.y = t >= 1.0F ? (f32)MELEE_PI_2 : t <= -1.0F ? -(f32)MELEE_PI_2 : melee_atan2f(t, melee_sqrtf(1.0F - t * t));
#define CALC(x_, y_) (sm_absf(x_) <= kMin ? ((y_) >= 0.0F ? (f32)MELEE_PI_2 : -(f32)MELEE_PI_2) : melee_atan2f((y_), (x_)))
    if (melee_cosf(r.y) >= kMin) {
        r.x = CALC(m->m[2][2] / l2, m->m[2][1] / l1);
        r.z = CALC(m->m[0][0], m->m[1][0]);
    } else {
        r.x = CALC(m->m[1][1], m->m[0][1]);
    }
#undef CALC
    return r;
}

static void boom_throw(World *w, Entity *it, Entity *e, Vec3 vel, f32 angle)
{
    Boom *b = BM(it);
    MeleeItem *m = melee_item(it);
    MeleeMtx hand;   // the hand it hangs from (ftLib_GetPartJObj(thrower, xDC4)->mtx), before it is let go
    melee_joint_mtx(w, e, m->hold_part, &hand);   // (hold_part holds the joint)
    b->child_r = mtx_euler(&hand);
    b->child_frames = 0;
    melee_item_set_lifetime(w, it, (f32)be_u32(melee_item_special(w, it) + (FV(e)->smash ? BM_LIFE_SMASH : BM_LIFE)));
    b->angle = angle;
    boom_rot(it);
    melee_item_set_state(w, it, 1);   // the thrown logic
    melee_item_release(w, it, it->posture.pos, vel, 1.0F, MELEE_RELEASE_LET_GO);   // it_8027429C
    m->flags &= ~(u32)(MIT_THROWN | MIT_LIFE);   // it_8026B3A8
    m->frame_rate = BM_F(w, it, BM_RATE);   // lb_8000BA0C(child, x30)
}

// =====================================================================================================
// Side B: the Boomerang (ref: ftlinkspecials.c)
// =====================================================================================================

// ref: ftlinkspecials.c:on21EC (x21EC, run inside the motion change): a smash input throws it far
static void on_smash(World *w, Entity *e)
{
    FV(e)->smash = sm_absf(LSX(e)) >= CD(w, dash_smash_stick_threshold) &&
                   (f32)IN(e)->timer_lx < (f32)CD(w, dash_smash_window) + CD(w, x44);
}

// ref: calcAnglePos: the stick's angle (clamped) and the velocity of that heading at `dist`
static f32 aim(World *w, Entity *e, Vec3 *vel, f32 dist)
{
    f32 angle = 0.0F;
    f32 lim = DA(w, e, x18) * DA(w, e, x1C);
    if (sm_absf(LSY(e)) > DA(w, e, x14)) {
        angle = melee_atan2f(LSY(e), sm_absf(LSX(e)));
        if (angle > lim) angle = lim;
        else if (angle < -lim) angle = -lim;
    }
    vel->x = FACING(e) * (dist * melee_cosf(angle));
    vel->y = FACING(e) * (dist * melee_sinf(angle));
    vel->z = 0.0F;
    if (FACING(e) == -1.0F) angle = angle < 0.0F ? (f32)(-MELEE_PI - angle) : (f32)(MELEE_PI - angle);
    if (angle < 0.0F) angle += (f32)(2.0 * MELEE_PI);
    return angle;
}

// ref: ftlinkspecials.c:onAccessory4 (accessory4_cb): the throw flag takes the boomerang from the pack, the
// script's cmd var 0 throws it
static void boom_accessory(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (h->throw_flags & 1) {   // ftCheckThrowB0
        h->throw_flags &= ~1;
        Entity *it = boom_spawn(w, e, part_point(w, e, PART_LTHUMBNB), DA(w, e, x2C));
        FV(e)->boomerang = ref_of(w, it);
        if (it) {
            FV(e)->used_boomerang = 1;
            set_dmg_cb(e);   // (and death3_cb = ftLk_800EAF38)
        }
    }
    Entity *it = item_ref(w, FV(e)->boomerang);
    if (CMD_VAR(e, 0) && it && melee_item(it)->msid == 0) {
        Vec3 vel;
        f32 angle = aim(w, e, &vel, FV(e)->smash ? DA(w, e, x20) : DA(w, e, x24));
        boom_throw(w, it, e, vel, angle);
        CMD_VAR(e, 0) = 0;
        CMD_VAR(e, 1) = 0;
    }
}

static void s_enter_common(World *w, Entity *e, s32 empty_ms, s32 ms)
{
    H(e)->throw_flags = 0;
    CMD_VAR(e, 0) = 0;
    H(e)->cb_x21ec = MCB_LK_SMASH;
    change(w, e, FV(e)->used_boomerang ? empty_ms : ms, MF_NONE);
    melee_anim_step(w, e);
    H(e)->cb_accessory4 = MCB_LK_BOOM;
}
static void special_s(World *w, Entity *e) { s_enter_common(w, e, LK_MS_S1EMPTY, LK_MS_S1); }
static void special_air_s(World *w, Entity *e) { s_enter_common(w, e, LK_MS_AIRS1EMPTY, LK_MS_AIRS1); }

// ref: ftLk_SpecialS2_Enter: the catch
static void s2_enter(World *w, Entity *e)
{
    change(w, e, e->situation == SM_AIR ? LK_MS_AIRS2 : LK_MS_S2, MF_NONE);
    set_dmg_cb(e);
    melee_anim_step(w, e);
}

static void destroy_boomerang(World *w, Entity *e)   // it_802A07B4
{
    Entity *it = item_ref(w, FV(e)->boomerang);
    if (it) {
        boom_remove(w, it);
        melee_item_destroy(w, it);
    }
}

static void s1_anim(World *w, Entity *e) { if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F); }
static void airs1_anim(World *w, Entity *e) { if (!melee_anim_remaining(e)) melee_fall_enter(w, e); }
// ref: doS2Anim: the script lets the catch end it (cmd var 1)
static void s2_anim_common(World *w, Entity *e, bool air)
{
    if (CMD_VAR(e, 1)) {
        destroy_boomerang(w, e);
        CMD_VAR(e, 1) = 0;
    }
    if (!melee_anim_remaining(e)) {
        if (air) melee_fall_enter(w, e);
        else melee_wait_enter(w, e, 0.0F);
    }
}
static void s2_anim(World *w, Entity *e) { s2_anim_common(w, e, false); }
static void airs2_anim(World *w, Entity *e) { s2_anim_common(w, e, true); }

// ref: ftLk_SpecialS2_IASA / SpecialAirS2_IASA: any new action drops the boomerang
static void s2_iasa(World *w, Entity *e)
{
    if (melee_gate_special_s(w, e) || melee_gate_special_hi(w, e) || melee_gate_special_n(w, e) ||
        melee_gate_special_lw(w, e) || melee_gate_guard(w, e) || melee_gate_jump(w, e) || melee_gate_dash(w, e))
        destroy_boomerang(w, e);
}
static void airs2_iasa(World *w, Entity *e)
{
    if (melee_gate_special_air(w, e) || melee_gate_jumpaerial(w, e)) destroy_boomerang(w, e);
}

// ref: coll_mf of ftlinkspecials.c
static void s1_coll(World *w, Entity *e)
{
    if (on_ground_run_off(w, e)) return;
    melee_ground_to_air(w, e, LK_MS_AIRS1, MF_LK_COLL);
    H(e)->cb_accessory4 = MCB_LK_BOOM;
}
static void s1empty_coll(World *w, Entity *e)
{
    if (on_ground_run_off(w, e)) return;
    melee_ground_to_air(w, e, LK_MS_AIRS1EMPTY, MF_LK_COLL);
}
static void s2_coll(World *w, Entity *e)
{
    if (on_ground_run_off(w, e)) return;
    destroy_boomerang(w, e);
    melee_fall_enter(w, e);
}
static void airs1_coll(World *w, Entity *e)
{
    if (!air_landed(w, e)) return;
    melee_air_to_ground(w, e, LK_MS_S1, MF_LK_COLL);
    H(e)->cb_accessory4 = MCB_LK_BOOM;
}
static void airs1empty_coll(World *w, Entity *e)
{
    if (!air_landed(w, e)) return;
    melee_air_to_ground(w, e, LK_MS_S1EMPTY, MF_LK_COLL);
}
static void airs2_coll(World *w, Entity *e)
{
    if (!air_landed(w, e)) return;
    destroy_boomerang(w, e);
    melee_landing_enter(w, e);   // ftCo_Landing_Enter_Basic
}

// =====================================================================================================
// Up B: the Spin Attack (ref: ftlinkspecialhi.c); the hitboxes are the animation script's
// =====================================================================================================

// ref: ftlinkspecialhi.c:onAccessory4 (fp->accessory4_cb, the first frame of the move): the spin's blade trail, effect 1211 on the
// ground and 1212 in the air, a model effect on TransN and the hand's joint (L2ndNa for Link, L3rdNa for Young Link: indices
// of fp->parts). It ends at the next motion change (the walk-off keeps it: MF_KEEP_GFX).
static void spin_trail(World *w, Entity *e, u32 gfx)
{
    if (!melee_gfx_live(w)) return;
    s32 hand = melee_char(w, e)->base.kind == MELEE_FT_LINK ? 24 : 26;
    melee_gfx_joints(w, e, gfx, MEK_ATTACH, melee_part_joint(w, e, FTPART_TRANSN), hand, v3(0.0F, 0.0F, 0.0F), 0.0F, 0.0F,
                     MEF_DESTROY_ON_CHANGE);
}

static void special_hi(World *w, Entity *e)
{
    change(w, e, LK_MS_HI, MF_NONE);
    melee_anim_step(w, e);
    spin_trail(w, e, 0x4BB);
}
static void special_air_hi(World *w, Entity *e)
{
    change(w, e, LK_MS_AIRHI, MF_NONE);
    melee_anim_step(w, e);
    spin_trail(w, e, 0x4BC);
    SELF(e).x *= DA(w, e, x34);
    SELF(e).y = DA(w, e, x40);
    e->fighter.jumps_used = ATTR(w, e, max_jumps);
}

static void hi_anim(World *w, Entity *e) { if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F); }
static void airhi_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e))
        melee_fallspecial_enter(w, e, 1, 1, false, DA(w, e, specialairhi_drift_stick_mul), DA(w, e, x30));   // ftCo_80096900
}

// ref: ftCommon_CalcSelfAccel_DriftSimple (threshold 0)
static void drift_simple(World *w, Entity *e, f32 accel_max, f32 target_max)
{
    melee_self_accel_to_vel(w, e, SELF(e).x, LSX(e) * accel_max, LSX(e) * target_max, ATTR(w, e, aerial_friction));
}
// ref: ftLk_SpecialAirHi_Phys
static void airhi_phys(World *w, Entity *e)
{
    melee_fall_step(e, ATTR(w, e, gravity) * DA(w, e, specialhi_grav_mul), ATTR(w, e, terminal_velocity));
    drift_simple(w, e, ATTR(w, e, air_drift_stick_mul) * DA(w, e, specialairhi_drift_stick_mul),
                 ATTR(w, e, air_drift_max) * DA(w, e, specialairhi_drift_max_mul));
}
static void hi_phys(World *w, Entity *e)
{
    if (e->situation == SM_AIR) airhi_phys(w, e);
    else melee_phys_ground_friction(w, e);
}
static void hi_coll(World *w, Entity *e)
{
    if (on_ground_run_off(w, e)) return;
    melee_ground_to_air(w, e, LK_MS_AIRHI, MF_LK_COLL | MF_KEEP_GFX | MF_SKIP_HIT);   // ftCommon_8007D60C and the change
}
static void airhi_coll(World *w, Entity *e)
{
    u32 flags = X(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE_BOTH;   // ft_CheckGroundAndLedge(gobj, 0)
    if (melee_env_air(w, e, flags, true)) melee_landingfallspecial_enter(w, e, false, DA(w, e, x30));
    else melee_cliff_catch(w, e);
}

// =====================================================================================================
// The bomb (ref: itlinkbomb.c)
// =====================================================================================================

// itLinkBomb_ItemVars (Item.xDD4): x0 b0 the fuse's blink began, b1 it slides, b2 it was knocked once; x4 the slide's
// direction; x10 the puller; ours: the move's start for its collision
typedef struct BombV {
    s32 blink, slide, knocked, owner;
    f32 sign, prev_x, prev_y;
    f32 carry;   // the explosion state's animation frame to resume at (0: none)
} BombV;
_Static_assert(sizeof(BombV) <= sizeof(((MeleeItem *)0)->vars), "BombV");
static BombV *BB(Entity *it) { return (BombV *)melee_item(it)->vars; }
// itLinkBombAttributes (Article.x4_specialAttributes)
#define BB_F(w, it, off) be_f32(melee_item_special((w), (it)) + (off))
#define BB_I(w, it, off) be_s32(melee_item_special((w), (it)) + (off))
enum { BB_LIFE = 0x0, BB_BLINK = 0xC, BB_HIT_LIMIT = 0x10, BB_KNOCK_X = 0x14, BB_KNOCK_Y = 0x18, BB_BOUNCE_X = 0x1C,
       BB_BOUNCE_Y = 0x20, BB_LIM_X = 0x24, BB_LIM_Y = 0x28, BB_FRICTION = 0x2C, BB_STOP = 0x30 };

static const u8 *itco_data(const World *w)
{
    return data_ptr(world_data(w, SM_GAME_MELEE), world_assets(w)->game_words[SM_GAME_MELEE][MELEE_WORD_ITCO]);
}

// ref: it_8029F69C — it blows up: let go of the hand, stopped, the explosion's state
static void bomb_explode(World *w, Entity *it)
{
    MeleeItem *m = melee_item(it);
    if (m->flags & MIT_HELD) {
        Entity *o = fighter_ref(w, BB(it)->owner);
        melee_item_release(w, it, it->posture.pos, v3(0.0F, 0.0F, 0.0F), 1.0F, MELEE_RELEASE_LET_GO);   // it_8027429C
        if (o && melee_item_owner(w, it) == o) FV(o)->shield_part = 0;   // ftLk_AttackAir_SetupParts
    }
    m->flags &= ~(u32)MIT_LIFE;   // it_8026B3A8
    m->flags |= MIT_HITS_OWNER | MIT_HITLAG_OFF;   // it_80275444, and it_80272A60's it_80274C60
    SELF(it) = v3(0.0F, 0.0F, 0.0F);   // it_80273454
    m->flags |= MIT_HIDDEN;   // HSD_JObjSetFlagsAll(jobj, JOBJ_HIDDEN): the bomb is gone, the blast is an effect
    // it_80272A60: the common explosion (efSync_Spawn(0x40E, gobj, &pos)) and its sound (Item_8026AE84(0x74, 0x7F, 0x40))
    melee_gfx_at(w, it, 0x40E, it->posture.pos, 0.0F, 0.0F);
    melee_sfx_item_play(w, it, 0x74, 0x7F, 0x40);
    it->art.life = ItemCommonData_xF8(itco_data(w));   // it_8027518C
    m->flags |= MIT_QUIET;                             // (and xDCF.b2: its destroy plays no effect)
    // Item_80268E5C(gobj, 5, 0): no ITEM_ANIM_UPDATE, the fuse's animation goes on (the frame shown picks up two on)
    f32 frame = m->anim_frame;
    u8 desc = m->desc_override;
    melee_item_set_state(w, it, 5);
    m->desc_override = desc;
    BB(it)->carry = desc ? frame + 2.0F : 0.0F;
}

// the fuse (the Matching inline): the blink animation from x_C frames before the end, the life counting down
static bool bomb_anim(World *w, Entity *it)
{
    BombV *b = BB(it);
    MeleeItem *m = melee_item(it);
    if (melee_item_anim_finished(w, it)) {   // it_80272C6C: the animation ran out; the state is entered again
        if (m->msid == 2 || m->msid == 3) {
            melee_item_set_state_ex(w, it, m->msid, MELEE_ISF_HIT_PRESERVE);
        } else {
            f32 hold = m->desc_override;
            melee_item_set_state(w, it, m->msid);
            m->desc_override = (u8)hold;
        }
    }
    if (it->art.life <= 0.0F) {
        bomb_explode(w, it);
        return false;
    }
    if (it->art.life <= (f32)BB_I(w, it, BB_BLINK) && !b->blink) {
        m->desc_override = 4;   // Item_80268D34 on itemStates[3]
        m->desc_restart = 1;
        b->blink = 1;
    }
    it->art.life -= 1.0F;
    return false;
}

// ref: itLinkbomb_UnkMotion1_Phys / Item_ApplyFallingPhysics (it_80272860 and the spin)
static void bomb_fall_phys(World *w, Entity *it)
{
    const u8 *ia = item_attr(w, it);
    BB(it)->prev_x = it->posture.pos.x, BB(it)->prev_y = it->posture.pos.y;
    if (ia) melee_item_gravity(it, ItemAttr_x10_fall_speed(ia), ItemAttr_x14_fall_speed_max(ia));
    melee_item_spin(w, it);
}

// ref: itLinkbomb_UnkMotion4_Phys: sliding on the floor slows by x2C, stopping under x30
static void bomb_slide_phys(World *w, Entity *it)
{
    BombV *b = BB(it);
    b->prev_x = it->posture.pos.x, b->prev_y = it->posture.pos.y;
    if (!b->slide) return;
    Vec3 *v = &SELF(it);
    if (v->x != 0.0F) v->x = BB_F(w, it, BB_FRICTION) * b->sign + v->x;
    if (sm_absf(v->x) < BB_F(w, it, BB_STOP)) v->x = 0.0F;
}

// ref: it_8029F18C: onto the floor, sliding
static void bomb_to_slide(World *w, Entity *it)
{
    BombV *b = BB(it);
    b->sign = SELF(it).x >= 0.0F ? 1.0F : -1.0F;
    b->slide = 1;
    it->situation = SM_GROUND;   // it_802762B0
    melee_item_set_state(w, it, 4);
}

// ref: itLinkbomb_UnkMotion2_Coll (it_8026DAA8): a contact over the speed limits blows it up, a floor contact below them
// lays it down
static bool bomb_flight_coll(World *w, Entity *it)
{
    Vec3 vel = SELF(it);
    // (a released item's ECB, ItemAttr.x40 times ItemCommonData.xE8 at the item's scale until it lands: melee_item.c item_ecb_fixed)
    u32 mask = melee_item_collide_air_ex(w, it, 0);   // mpColl_800471F8
    if (!(mask & (SM_COLL_FLOOR | SM_COLL_CEIL | SM_COLL_LWALL | SM_COLL_RWALL))) return false;
    if (sm_absf(vel.x) > BB_F(w, it, BB_LIM_X) || sm_absf(vel.y) > BB_F(w, it, BB_LIM_Y)) {
        bomb_explode(w, it);
        return false;
    }
    if (mask & SM_COLL_FLOOR) {
        melee_item_restore_ecb(it);   // it_80275D5C(gobj, &xC0C): the full box back
        bomb_to_slide(w, it);         // (it_8029F18C)
    }
    return false;
}

// ref: itLinkbomb_UnkMotion4_Coll (it_8026D62C): it rides the floor it rests on (its speed is left as it landed: the ground
// collision keeps it on the floor); off its end it falls (fn_8029E21C). (A probe of the floor under it, which left the speed it
// landed with moving it down, sank it through a platform: it fell, landed without its speed stopped and sank again, faster each
// time, until it blew up. The playtest 2026-12-31; specials_link_lw_zdrop_plat.)
static bool bomb_ground_coll(World *w, Entity *it)
{
    if (!melee_item_collide_ground(w, it)) {
        it->situation = SM_AIR;   // it_802762BC
        it->coll.floor_line = -1;
        melee_item_set_state(w, it, 1);
    }
    return false;
}

// ref: itLinkbomb_UnkMotion6_Coll (it_8026E8C4): back on the floor it slides (it_8029F18C), off it it falls (fn_8029E21C)
static bool bomb_entered_air_coll(World *w, Entity *it)
{
    if (!melee_item_collide_ground(w, it)) {
        it->situation = SM_AIR;
        it->coll.floor_line = -1;
        melee_item_set_state(w, it, 1);
        return false;
    }
    bomb_to_slide(w, it);
    return false;
}

// ref: itLinkbomb_UnkMotion1_Coll (it_8026E15C with it_8029F18C): falling, it bounces off what it meets and lands on a floor
// once slow enough (its speed stopped), then slides
static bool bomb_drop_coll(World *w, Entity *it)
{
    melee_itco_air_land(w, it, bomb_to_slide);
    return false;
}

// ref: itLinkBomb_Logic16_DmgReceived: a hit of 6 or more blows it up, a lesser one knocks it once
static bool bomb_dmg_received(World *w, Entity *it)
{
    BombV *b = BB(it);
    MeleeItem *m = melee_item(it);
    if (m->msid == 5) return false;
    if (m->dmg_frame >= BB_I(w, it, BB_HIT_LIMIT)) {
        bomb_explode(w, it);
    } else if (!b->knocked) {
        if (SELF(it).x > BB_F(w, it, BB_STOP)) {
            m->facing = -m->in_dir;
            SELF(it).x = BB_F(w, it, BB_KNOCK_X) * m->facing;
        } else {
            f32 r = 2.0F * ((f32)(rng_gameplay(w, entity_index(w, it), "link_bomb_dmg", 0) & 0xFFFFu) / 65536.0F - 0.5F);
            SELF(it).x = BB_F(w, it, BB_KNOCK_X) * r;
            m->facing = SELF(it).x >= 0.0F ? 1.0F : -1.0F;   // it_80272980
        }
        SELF(it).y = BB_F(w, it, BB_KNOCK_Y) * m->facing;
        it->situation = SM_AIR;
        b->knocked = 1;
    }
    return false;
}

// ref: it_8029F960 (Logic16_DmgDealt): a thrown bomb that hit someone explodes at speed, else bounces back
static bool bomb_dmg_dealt(World *w, Entity *it)
{
    MeleeItem *m = melee_item(it);
    if (m->msid == 5) return false;
    if (sm_absf(SELF(it).x) > BB_F(w, it, BB_LIM_X) || sm_absf(SELF(it).y) > BB_F(w, it, BB_LIM_Y)) {
        bomb_explode(w, it);
        return false;
    }
    m->facing = -m->facing;
    SELF(it).x = BB_F(w, it, BB_BOUNCE_X) * m->facing;
    SELF(it).y = BB_F(w, it, BB_BOUNCE_Y);
    return false;
}

static bool bomb_hit_shield(World *w, Entity *it)   // itColl_BounceOffVictim
{
    melee_item_bounce_off_victim(w, it);
    return false;
}
static bool bomb_shield_bounced(World *w, Entity *it)
{
    (void)w;
    Vec3 *v = &SELF(it);
    Vec3 n = melee_item(it)->shield_normal;
    f32 d = 2.0F * (v->x * n.x + v->y * n.y + v->z * n.z);
    v->x -= d * n.x, v->y -= d * n.y, v->z -= d * n.z;
    return false;
}
static bool bomb_reflected(World *w, Entity *it)   // it_80273030
{
    (void)w;
    MeleeItem *m = melee_item(it);
    Vec3 *v = &SELF(it);
    v->x = -v->x * it->art.speed_mul;
    v->y = -v->y * it->art.speed_mul;
    m->facing = -m->facing;
    it->art.life = m->halflife;
    return false;
}
static bool bomb_explosion_anim(World *w, Entity *it)   // it_802751D8
{
    BombV *b = BB(it);
    if (b->carry != 0.0F) {
        melee_item(it)->anim_frame = b->carry;
        b->carry = 0.0F;
    }
    it->art.life -= 1.0F;
    return it->art.life <= 0.0F;
}

// ref: it_8029DEB0 (picked_up): in the hand
static void bomb_picked_up(World *w, Entity *it)
{
    melee_item_set_state(w, it, 0);
    melee_item(it)->flags &= ~(u32)MIT_NO_SFX;   // it_8026BCF4
}
// ref: it_8029E5D0 (thrown) / it_8029EC34 (dropped)
static void bomb_thrown(World *w, Entity *it)
{
    MeleeItem *m = melee_item(it);
    bool same = m->msid == 2;
    m->flags |= MIT_DROP_UPDATE;
    melee_item_set_state_ex(w, it, 2, same ? MELEE_ISF_HIT_PRESERVE : 0);
}
static void bomb_dropped(World *w, Entity *it)
{
    MeleeItem *m = melee_item(it);
    bool same = m->msid == 3;
    m->flags |= MIT_DROP_UPDATE;
    melee_item_set_state_ex(w, it, 3, same ? MELEE_ISF_HIT_PRESERVE : 0);
}
// ref: itLinkBomb_Logic16_EnteredAir
static void bomb_entered_air(World *w, Entity *it) { melee_item_set_state(w, it, 6); }

// ref: it_8029FD84: the puller is gone
static void bomb_destroyed(World *w, Entity *it)
{
    (void)w;
    BB(it)->owner = 0;
}

static const MeleeItemState kBombStates[7] = {
    { bomb_anim, NULL, NULL },
    { bomb_anim, bomb_fall_phys, bomb_drop_coll },
    { bomb_anim, bomb_fall_phys, bomb_flight_coll },
    { bomb_anim, bomb_fall_phys, bomb_flight_coll },
    { bomb_anim, bomb_slide_phys, bomb_ground_coll },
    { bomb_explosion_anim, NULL, NULL },
    { bomb_anim, NULL, bomb_entered_air_coll },
};
static const s8 kBombDescs[7] = { 0, 0, 1, 1, 0, 2, 0 };
#define BOMB_DEF(k, nm)                                                                                              \
    { .kind = (k), .name = (nm), .states = kBombStates, .nstates = 7, .descs = kBombDescs, .load_states = 7,         \
      .anim_frames = 1, .draw_anim = true, .dmg_dealt = bomb_dmg_dealt, .dmg_received = bomb_dmg_received,            \
      .hit_shield = bomb_hit_shield, .shield_bounced = bomb_shield_bounced, .reflected = bomb_reflected,            \
      .destroyed = bomb_destroyed, .picked_up = bomb_picked_up, .thrown = bomb_thrown, .dropped = bomb_dropped,       \
      .entered_air = bomb_entered_air,                                                                                 \
      .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_SHIELDABLE | SM_ARTF_SHIELD_BOUNCE }
static const MeleeItemDef kLinkBomb = BOMB_DEF(IT_LINK_BOMB, "link_bomb");
static const MeleeItemDef kCLinkBomb = BOMB_DEF(IT_CLINK_BOMB, "clink_bomb");

// ref: itlinkbomb.c:it_8029DD58 — the bomb in the hand
static Entity *bomb_spawn(World *w, Entity *e, Vec3 pos, s32 kind)
{
    MeleeItemSpawn sp = { kind, e, pos, FACING(e), -1, false };
    Entity *it = melee_item_spawn(w, &sp);
    if (!it) return NULL;
    BombV *b = BB(it);
    memset(b, 0, sizeof *b);
    melee_item_set_lifetime(w, it, (f32)be_u32(melee_item_special(w, it) + BB_LIFE));
    b->owner = ref_of(w, e);
    melee_item(it)->flags |= MIT_NO_SFX;   // it_8026BD0C
    melee_item_give(w, it, e, melee_char(w, e)->item_part);   // Item_8026AB54 (fp->item_gobj too)
    return it;
}

// =====================================================================================================
// Down B: the bomb (ref: ftlinkspeciallw.c)
// =====================================================================================================

static bool is_bomb(const Entity *it) { return it->art.kind == IT_LINK_BOMB || it->art.kind == IT_CLINK_BOMB; }

// ref: ftlinkspeciallw.c:updateBomb — a bomb in the hand is thrown; any other item stops the move
static bool update_bomb(World *w, Entity *e, s32 throw_ms)
{
    Entity *held = melee_held_item(w, e);
    if (!held) return false;
    if (is_bomb(held)) melee_item_throw_enter(w, e, throw_ms);
    return true;
}

// ref: ftlinkspeciallw.c:spawnBomb (accessory4_cb): the throw flag pulls a bomb from the pack
static void bomb_accessory(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (!(h->throw_flags & 1)) return;   // ftCheckThrowB0
    h->throw_flags &= ~1;
    Entity *it = bomb_spawn(w, e, part_point(w, e, PART_LTHUMBNB), DA(w, e, x48));
    FV(e)->shield_part = 1;   // ftParts_80074A4C(gobj, 2, 1)
    if (it) melee_hand_on_pickup(w, e, it, false);   // ftpickupitem_80094818(gobj, true)
}

static void special_lw(World *w, Entity *e)
{
    if (update_bomb(w, e, 108)) return;   // ftCo_MS_LightThrowF4
    H(e)->throw_flags = 0;
    change(w, e, LK_MS_LW, MF_NONE);
    melee_anim_step(w, e);
    H(e)->cb_accessory4 = MCB_LK_BOMB;
}
static void special_air_lw(World *w, Entity *e)
{
    if (update_bomb(w, e, 112)) return;   // ftCo_MS_LightThrowAirF4
    H(e)->throw_flags = 0;
    change(w, e, LK_MS_AIRLW, MF_NONE);
    melee_anim_step(w, e);
    H(e)->cb_accessory4 = MCB_LK_BOMB;
}
static void lw_anim(World *w, Entity *e) { if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F); }
static void airlw_anim(World *w, Entity *e) { if (!melee_anim_remaining(e)) melee_fall_enter(w, e); }
static void lw_coll(World *w, Entity *e)
{
    if (on_ground_run_off(w, e)) return;
    melee_ground_to_air(w, e, LK_MS_AIRLW, MF_GROUND_AIR_COLL | MF_KEEP_HIT_STATUS);   // ftLk_MF_SpecialLw's coll_mf
    H(e)->cb_accessory4 = MCB_LK_BOMB;
}
static void airlw_coll(World *w, Entity *e)
{
    if (!air_landed(w, e)) return;
    melee_air_to_ground(w, e, LK_MS_LW, MF_GROUND_AIR_COLL | MF_KEEP_HIT_STATUS);
    H(e)->cb_accessory4 = MCB_LK_BOMB;
}

// =====================================================================================================
// Young Link's taunt: the milk (ref: ftclinkappeals.c, itclinkmilk.c)
// =====================================================================================================

enum { MK_SHOW = 0x0 };   // ours: the child shown (the command variable the last frame left)
#define MKI(it) (*(s32 *)&melee_item(it)->vars[MK_SHOW])

// ref: ftCl_Init_80149268 / checkFighter2244 / it_802C8C34: the milk is let go and goes
static void milk_remove(World *w, Entity *e)
{
    Entity *it = item_ref(w, FV(e)->milk);
    if (!it) return;
    melee_item_destroy(w, it);
    FV(e)->milk = 0;
}

// ref: itClinkmilk_UnkMotion1_Anim: the model is shown by the command variable the last frame left, then that variable is
// taken from the taunter's cmd_vars[1] (ftCl_Init_801492F4); with the taunter out of his taunt (ftCl_Init_8014920C) or having
// let go of it, the milk goes
static bool milk_anim(World *w, Entity *it)
{
    MKI(it) = it->sm.script_flags[0] == 1;
    Entity *o = melee_item_owner(w, it);
    if (!o || o->kind != SM_KIND_FIGHTER) return true;
    bool over = (o->sm.id != LK_MS_APPEALSR && o->sm.id != LK_MS_APPEALSL) || !item_ref(w, FV(o)->milk);
    if (over) {
        if (FV(o)->milk == ref_of(w, it)) FV(o)->milk = 0;   // ftCl_Init_801492C4 (itCLinkMilk_NotifyParent)
        return true;
    }
    it->sm.script_flags[0] = o->sm.script_flags[1];
    return false;
}

// presentation: the model (the root's child) hidden until the script's command variable shows it
static bool milk_child(const Entity *it, Vec3 *rot, bool *hidden)
{
    (void)rot;
    *hidden = !*(const s32 *)&melee_citem(it)->vars[MK_SHOW];
    return false;
}

static const MeleeItemState kMilkStates[2] = { { milk_anim, NULL, keep }, { milk_anim, NULL, keep } };
static const s8 kMilkDescs[2] = { 0, 1 };
static const MeleeItemDef kCLinkMilk = {
    .kind = IT_CLINK_MILK, .name = "clink_milk", .states = kMilkStates, .nstates = 2, .descs = kMilkDescs, .load_states = 2,
    .anim_frames = 1, .draw_anim = true, .draw_child = milk_child,
};

// ref: itclinkmilk.c:it_802C8B28 (at his position, attached to LThumbNb) and it_2725_Logic80_PickedUp (the state by his facing)
static Entity *milk_spawn(World *w, Entity *e)
{
    MeleeItemSpawn sp = { IT_CLINK_MILK, e, e->posture.pos, FACING(e), -1, false };
    Entity *it = melee_item_spawn(w, &sp);
    if (!it) return NULL;
    it->sm.script_flags[0] = it->sm.script_flags[1] = it->sm.script_flags[2] = 0;   // Item_ClearCmdVars
    MKI(it) = 0;
    melee_item_attach(w, it, e, PART_LTHUMBNB);
    melee_item_set_state(w, it, e->posture.facing == 1 ? 0 : 1);   // Item_80268E5C(.., ITEM_ANIM_UPDATE)
    melee_item_step(w, it);                                        // Item_802694CC: the animation, then the script
    return it;
}

// ref: ftCl_Init_80149318 (ftCo_800DEA28's entry for Young Link): his own taunt states, cmd_vars[1] = 0
static void appeal(World *w, Entity *e)
{
    melee_appeal_change(w, e, LK_MS_APPEALSR, LK_MS_APPEALSL);
    CMD_VAR(e, 1) = 0;
}

// ref: ftCl_AppealS_Anim: cmd var 1 = 1 brings the milk into his hand, 2 lets it go
static void appeal_anim(World *w, Entity *e)
{
    if (CMD_VAR(e, 1) == 1 && !item_ref(w, FV(e)->milk)) {
        Entity *it = milk_spawn(w, e);
        FV(e)->milk = ref_of(w, it);
        if (it) set_dmg_cb(e);   // death2_cb, take_dmg_cb = ftLk_800EAF58
    } else if (CMD_VAR(e, 1) == 2) {
        milk_remove(w, e);
    }
    if (!melee_anim_remaining(e)) {
        milk_remove(w, e);
        melee_wait_enter(w, e, 0.0F);   // ft_8008A2BC
    }
}

// =====================================================================================================
// the rows
// =====================================================================================================

static void attack_s42(World *w, Entity *e) { melee_attacks42_enter(w, e, LK_MS_ATTACKS42); }
static void special_n(World *w, Entity *e) { n_enter(w, e); }
static void special_air_n(World *w, Entity *e) { air_n_enter(w, e); }

#define ST(ms, name, sm, mv, upd, intr, phys, map) [(ms) - MS_COUNT] = { { name, ms, -1, upd, intr, phys, map }, sm, mv }
static const MeleeStateDef kStates[LK_MS_SELFCOUNT] = {
    // Young Link's taunt (ftCl_AppealS_*: ft_80084F3C, ft_80084280; the common subactions)
    ST(LK_MS_APPEALSR, "AppealSR", 239, MOVE_DEFAULT, appeal_anim, melee_appeal_interrupt, melee_phys_ground_friction,
       melee_coll_teeter),
    ST(LK_MS_APPEALSL, "AppealSL", 240, MOVE_DEFAULT, appeal_anim, melee_appeal_interrupt, melee_phys_ground_friction,
       melee_coll_teeter),
    ST(LK_MS_ATTACKS42, "AttackS42", LK_SM_ATTACKS42, MOVE_ATTACKS4, melee_attacks42_anim, melee_attacks42_interrupt,
       melee_attacks42_phys, melee_attacks42_coll),
    ST(LK_MS_NSTART, "SpecialNStart", LK_SM_NSTART, MOVE_SPECIALN, nstart_anim, nstart_iasa, n_ground_phys, nstart_coll),
    ST(LK_MS_NLOOP, "SpecialNLoop", LK_SM_NLOOP, MOVE_SPECIALN, nloop_anim, nloop_iasa, n_ground_phys, nloop_coll),
    ST(LK_MS_NEND, "SpecialNEnd", LK_SM_NEND, MOVE_SPECIALN, nend_anim, NULL, n_ground_phys, nend_coll),
    ST(LK_MS_AIRNSTART, "SpecialAirNStart", LK_SM_AIRNSTART, MOVE_SPECIALN, airnstart_anim, airnstart_iasa, n_air_phys,
       airnstart_coll),
    ST(LK_MS_AIRNLOOP, "SpecialAirNLoop", LK_SM_AIRNLOOP, MOVE_SPECIALN, nloop_anim, airnloop_iasa, n_air_phys, airnloop_coll),
    ST(LK_MS_AIRNEND, "SpecialAirNEnd", LK_SM_AIRNEND, MOVE_SPECIALN, airnend_anim, NULL, n_air_phys, airnend_coll),
    ST(LK_MS_S1, "SpecialS1", LK_SM_S1, MOVE_SPECIALS, s1_anim, NULL, n_ground_phys, s1_coll),
    ST(LK_MS_S2, "SpecialS2", LK_SM_S2, MOVE_SPECIALS, s2_anim, s2_iasa, n_ground_phys, s2_coll),
    ST(LK_MS_S1EMPTY, "SpecialS1Empty", LK_SM_S1EMPTY, MOVE_SPECIALS, s1_anim, NULL, n_ground_phys, s1empty_coll),
    ST(LK_MS_AIRS1, "SpecialAirS1", LK_SM_AIRS1, MOVE_SPECIALS, airs1_anim, NULL, n_air_phys, airs1_coll),
    ST(LK_MS_AIRS2, "SpecialAirS2", LK_SM_AIRS2, MOVE_SPECIALS, airs2_anim, airs2_iasa, n_air_phys, airs2_coll),
    ST(LK_MS_AIRS1EMPTY, "SpecialAirS1Empty", LK_SM_AIRS1EMPTY, MOVE_SPECIALS, airs1_anim, NULL, n_air_phys, airs1empty_coll),
    ST(LK_MS_HI, "SpecialHi", LK_SM_HI, MOVE_SPECIALHI, hi_anim, NULL, hi_phys, hi_coll),
    ST(LK_MS_AIRHI, "SpecialAirHi", LK_SM_AIRHI, MOVE_SPECIALHI, airhi_anim, NULL, airhi_phys, airhi_coll),
    ST(LK_MS_LW, "SpecialLw", LK_SM_LW, MOVE_SPECIALLW, lw_anim, NULL, n_ground_phys, lw_coll),
    ST(LK_MS_AIRLW, "SpecialAirLw", LK_SM_AIRLW, MOVE_SPECIALLW, airlw_anim, NULL, n_air_phys, airlw_coll),
    ST(LK_MS_AIRCATCH, "AirCatch", LK_SM_AIRCATCH, MOVE_DEFAULT, melee_hook_aircatch_anim, NULL, melee_hook_aircatch_phys,
       melee_hook_aircatch_coll),
    ST(LK_MS_AIRCATCHHIT, "AirCatchHit", LK_SM_AIRCATCHHIT, MOVE_DEFAULT, NULL, NULL, melee_hook_aircatchhit_phys,
       melee_hook_aircatchhit_coll),
};
#undef ST

// ref: ftLk_AttackAir_800EB3BC / ftCl_Init_8014919C (Wait, SquatWait): the shield on his back takes the hits from
// the front, a projectile pushes him back
static void on_wait(World *w, Entity *e)
{
    if (FV(e)->shield_part != 0) return;
    const u8 *da = melee_special_attr(w, e);
    melee_shield_set(e, ftLk_DatAttrs_xC4_x0_bone_id(da),
                     v3(ftLk_DatAttrs_xC4_x4_offset_x(da), ftLk_DatAttrs_xC4_x4_offset_y(da), ftLk_DatAttrs_xC4_x4_offset_z(da)),
                     ftLk_DatAttrs_xC4_x10_size(da), MCB_LK_SHIELD);
    H(e)->shield_flags = MELEE_SHIELD_FRONT | MELEE_SHIELD_B4 | MELEE_SHIELD_B2;
}

// ref: ftLk_800EB334: the push of a blocked projectile
static void shield_push(World *w, Entity *e)
{
    f32 f = (CD(w, x28C) * ((f32)H(e)->shield_hit * (1.0F - ((DA(w, e, xD8) * (CD(w, x2E8) - CD(w, x2E4))) + CD(w, x2E4))))) +
            CD(w, x290);
    GRV(e) = f * CD(w, x294);
    if (H(e)->shield_hit_dir >= 0.0F) GRV(e) = -GRV(e);
    // its sound: ft_PlaySFX(fp, 160106, 127, 64) (Young Link's ftCl_Init_80149114: 70106)
    melee_sfx_play(w, e, melee_char(w, e)->base.kind == MELEE_FT_CLINK ? 70106 : 160106, 0x7F, 0x40);
}

// ref: ftLk_Init_OnItemPickupExt / OnItemDropExt: ftParts_80074A4C(gobj, 2, held)
static void on_item_held(World *w, Entity *e) { FV(e)->shield_part = melee_held_item(w, e) ? 1 : 0; }

// ref: ftLk_Init_OnItemPickupExt / OnItemDropExt (ftCl_Init_OnItemPickupExt): a held item stores variant 1 for model 2 (the
// Hylian shield: 0 on his arm, 1 on his back, which is where it stays through every motion while he holds the item) and
// for model 1 as well when the item is heavy (ftParts_80074A4C). Presentation: fills over[1], over[2] (melee_parts_at_over).
bool melee_link_parts(const World *w, const Entity *e, s8 *over)
{
    const LinkVars *v = (const LinkVars *)(e->sm.inst + 16);
    over[2] = (s8)(v->shield_part ? 1 : 0);
    s32 h = melee_cext(e)->held_item;
    const Entity *it = h ? world_entity((World *)w, h - 1) : NULL;
    over[1] = (s8)(it && it->kind == SM_KIND_ARTICLE && melee_item_heavy(w, it) ? 1 : 0);
    return true;
}

static void callback(World *w, Entity *e, u32 id, Entity *other)
{
    (void)other;
    switch (id) {
    case MCB_LK_DMG: take_dmg(w, e); break;
    case MCB_LK_BOOM: boom_accessory(w, e); break;
    case MCB_LK_SMASH: on_smash(w, e); break;
    case MCB_LK_BOMB: bomb_accessory(w, e); break;
    case MCB_LK_SHIELD: shield_push(w, e); break;
    default: break;
    }
}

static void on_spawn(World *w, Entity *e)
{
    (void)w;
    memset(FV(e), 0, sizeof(LinkVars));
}

static void on_ko(World *w, Entity *e)
{
    if (H(e)->cb_take_dmg == MCB_LK_DMG) take_dmg(w, e);
}

// the articles in ftData.x48_items order (ref: ftLk_Init_OnLoad): the bomb, the boomerang, the hookshot, the
// arrow, the bow (Young Link's: and the milk)
static const MeleeItemDef *const kLinkItems[] = { &kLinkBomb, &kLinkBoomerang, &kMeleeLinkHookshot, &kLinkArrow, &kLinkBow };
static const MeleeItemDef *const kCLinkItems[] = { &kCLinkBomb, &kCLinkBoomerang, &kMeleeCLinkHookshot, &kCLinkArrow, &kCLinkBow, &kCLinkMilk };

// --- Kirby's Link and Young Link copies (ref: ftKirby/ftkirbyspeciallink.c) ------------------------------------------------
// ftKb_MS_LkSpecialNStart.. 401..406 (ftKb_SM_* 340.., FtMoveId_KbSpecialNLk 27), ClSpecialNStart.. 514..519 (449.., 40)
#define KB_LK_ST(ms0, sm0, mv, ms, name, upd, intr, phys, map) \
    { { name, (ms0) + (ms) - LK_MS_NSTART, -1, upd, intr, phys, map }, (sm0) + (ms) - LK_MS_NSTART, mv }
#define KB_LK_STATES(ms0, sm0, mv, pre)                                                                                     \
    KB_LK_ST(ms0, sm0, mv, LK_MS_NSTART, pre "SpecialNStart", nstart_anim, nstart_iasa, n_ground_phys, nstart_coll),            \
    KB_LK_ST(ms0, sm0, mv, LK_MS_NLOOP, pre "SpecialNLoop", nloop_anim, nloop_iasa, n_ground_phys, nloop_coll),                \
    KB_LK_ST(ms0, sm0, mv, LK_MS_NEND, pre "SpecialNEnd", nend_anim, NULL, n_ground_phys, nend_coll),                          \
    KB_LK_ST(ms0, sm0, mv, LK_MS_AIRNSTART, pre "SpecialAirNStart", airnstart_anim, airnstart_iasa, n_air_phys, airnstart_coll), \
    KB_LK_ST(ms0, sm0, mv, LK_MS_AIRNLOOP, pre "SpecialAirNLoop", nloop_anim, airnloop_iasa, n_air_phys, airnloop_coll),       \
    KB_LK_ST(ms0, sm0, mv, LK_MS_AIRNEND, pre "SpecialAirNEnd", airnend_anim, NULL, n_air_phys, airnend_coll)
const MeleeStateDef kMeleeKbLinkStates[12] = {
    KB_LK_STATES(KB_MS_LKSPECIALNSTART, 340, 27, "Lk"),
    KB_LK_STATES(KB_MS_CLSPECIALNSTART, 449, 40, "Cl"),
};
#undef KB_LK_STATES
#undef KB_LK_ST
const MeleeItemDef kMeleeKbLinkArrow = ARROW_DEF(IT_KIRBY_LINKARROW, "kirby_linkarrow");
const MeleeItemDef kMeleeKbCLinkArrow = ARROW_DEF(IT_KIRBY_CLINKARROW, "kirby_clinkarrow");
const MeleeItemDef kMeleeKbLinkBow = BOW_DEF(IT_KIRBY_LINKBOW, "kirby_linkbow");
const MeleeItemDef kMeleeKbCLinkBow = BOW_DEF(IT_KIRBY_CLINKBOW, "kirby_clinkbow");
// ref: ftKb_SpecialNLk800FB880 / 800FBA00 (Link's entries but for the ids, the attributes and the hands)
void melee_kb_lk_enter(World *w, Entity *e) { n_enter(w, e); }
void melee_kb_lk_enter_air(World *w, Entity *e) { air_n_enter(w, e); }
// ref: ftKb_SpecialNLk800FB800 / 800FB840 (ftKb_SpecialN_800F19AC / 800F1A8C for the two hats): the arrow and the bow go
void melee_kb_lk_reset(World *w, Entity *e)
{
    LkBowRefs *r = LKV(w, e);
    Entity *it = item_ref(w, r->arrow);
    if (it) melee_item_destroy(w, it);   // it_802A8A7C
    r->arrow = 0;
    if ((it = item_ref(w, r->bow))) melee_item_destroy(w, it);   // it_802AF304
    r->bow = 0;
}
void melee_kb_lk_callback(World *w, Entity *e, u32 id, Entity *other)
{
    (void)other;
    if (id == MCB_LK_DMG) melee_kb_lk_reset(w, e);   // take_dmg_cb: ftKb_Init_800EE7B8
}

#define LINK_ROW(items_, appeal_)                                                                                          \
    {                                                                                                               \
        .special_n = special_n, .special_air_n = special_air_n, .special_s = special_s, .special_air_s = special_air_s,   \
        .special_hi = special_hi, .special_air_hi = special_air_hi, .special_lw = special_lw, .special_air_lw = special_air_lw,   \
        .attack_s42 = attack_s42, .appeal = (appeal_), .on_item_held = on_item_held, .catch_anim = melee_hook_catch_anim, .catch_pull = melee_hook_catch_pull,        \
        .catch_pull_done = melee_hook_pull_done, .accessory2 = melee_hook_accessory, .air_gate = melee_hook_zair_gate,  \
        .virtual_joint = melee_hook_virtual_joint, .on_ground_motion = melee_hook_on_ground_motion,                      \
        .states = kStates, .nstates = LK_MS_SELFCOUNT,        \
        .on_spawn = on_spawn, .on_death = on_spawn, .on_wait = on_wait, .callback = callback, .on_ko = on_ko, .items = (items_),          \
        .nitems = SM_ARRAY_COUNT(items_),                                                                            \
    }
const MeleeSpecials kMeleeSpecialsLink = LINK_ROW(kLinkItems, NULL);
const MeleeSpecials kMeleeSpecialsCLink = LINK_ROW(kCLinkItems, appeal);
