// melee_ft_samus.c — Samus's own code (ref: melee src/melee/ft/kinds/ftSamus): the Charge Shot (neutral B,
// ftsamusspecialn.c; its item itsamuschargeshot.c), the missiles (side B, ftsamusspecials.c;
// itsamusmissile.c), the bomb (down B, ftsamusspeciallw1.c; itsamusbomb.c) and its bomb jump
// (ftsamusspeciallw0.c, ftsamus.c:ftSs_Init_80128944). The Screw Attack (up B) is an approximate template
// (melee_ft_tmpl_rows.c) that extends this row. Her Grapple Beam (grab, Z-air) is melee_ft_samus_grapple.c. Sounds
// are presentation and left out; the effects are the GFX events the script and these functions emit.
#include "melee_effect.h"
#include "melee_env.h"
#include "melee_item.h"
#include "melee_kirby.h"
#include "melee_math.h"
#include "melee_ft_samus.h"
#include "melee_specials.h"

#define X(e) melee_ext(e)
#define H(e) (&melee_ext(e)->h)
#define IN(e) (&melee_ext(e)->in)
#define LSX(e) (IN(e)->lstick[0][0])
#define LSY(e) (IN(e)->lstick[0][1])
#define FACING(e) ((f32)(e)->posture.facing)
#define GRV(e) ((e)->kin.ch[KIN_SELF_GROUND].x)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define SACC(e) ((e)->kin.ch[KIN_GAME1])
#define GACC1(e) ((e)->kin.ch[KIN_GAME2].x)
#define DA(w, e, f) ftSs_DatAttrs_##f(sa((w), (e)))
#define PAD_B (1u << 9)
#define PAD_LR (1u << 31)
#define PI32 3.14159265358979323846F

// ftSs_MS_* (ref: ftSamus/forward.h) from ftCo_MS_Count; ftSs_SM_* from ftCo_SM_Count (295)
enum {
    SS_MS_SPECIALLW = MS_COUNT, SS_MS_SPECIALAIRLW, SS_MS_SPECIALNSTART, SS_MS_SPECIALNHOLD, SS_MS_SPECIALNCANCEL,
    SS_MS_SPECIALN, SS_MS_SPECIALAIRNSTART, SS_MS_SPECIALAIRN, SS_MS_SPECIALS, SS_MS_SPECIALSSMASH, SS_MS_SPECIALAIRS,
    SS_MS_SPECIALAIRSSMASH, SS_MS_SPECIALHI, SS_MS_SPECIALAIRHI, SS_MS_SPECIALLWBOMB, SS_MS_SPECIALAIRLWBOMB,
    SS_MS_AIRCATCH, SS_MS_AIRCATCHHIT,   // 357, 358: the Grapple Beam's air catch (ftCo_AirCatch.c)
    SS_MS_SELFCOUNT = SS_MS_AIRCATCHHIT + 1 - MS_COUNT,
};
#define SS_SM(ms) (295 + ((ms) - MS_COUNT))
enum { MOVE_SPECIALN = 18, MOVE_SPECIALS = 19, MOVE_SPECIALHI = 20, MOVE_SPECIALLW = 21 };
// ItemKind (ref: it/forward.h)
enum { IT_SAMUS_BOMB = 93, IT_SAMUS_CHARGE = 94, IT_SAMUS_MISSILE = 95 };
// Fighter_Part numbers the code indexes Fighter.parts with directly (fp->parts[FtPart_X]: the joint index)
enum { PART_TOPN = 0, PART_XROTN = 2, PART_R3RDNA = 44, PART_RHANDNB = 50, PART_THROWN = 51, PART_56 = 56 };
enum {
    MCB_SS_TAKE_DMG = MCB_SPECIAL + 0,   // take_dmg_cb / death2_cb: ftSs_Init_80128428
    MCB_SS_MISSILE = MCB_SPECIAL + 1,    // accessory4_cb: ftSs_SpecialS_8012A074
    MCB_SS_BOMB = MCB_SPECIAL + 2,       // accessory4_cb: ftSs_SpecialLw_8012ADF0
};
// ftSs_MF_SpecialLw_Coll (GroundAirColl, KeepColAnimHitStatus, SkipHit, SkipModel)
#define MF_LW_COLL (MF_GROUND_AIR_COLL | MF_KEEP_HIT_STATUS | MF_SKIP_HIT | MF_SKIP_MODEL)

// Fighter.u.ss (ref: ftSamus/types.h ftSamus_FighterVars) in sm.inst: the item references are entity
// handles + 1 (0 none)
static SamusVars *FV(Entity *e) { return melee_ss_vars(e); }

// Kirby with Samus's hat (ref: ftKirby/ftkirbyspecialsamus.c) runs this neutral special under his own motion ids with his own
// attribute block (ftKb_DatAttrs.specialn_ss_*: Samus's x18.. at +0x168) and variables (KbVars.ss_item / ss_charge: u.kb.xA4,
// xA8) in place of Samus's (sm.inst is KbVars for him: FV is never used on him)
static bool kbh(const World *w, const Entity *e) { return melee_char(w, e)->base.kind == MELEE_FT_KIRBY; }
static const u8 *sa(const World *w, const Entity *e) { return melee_special_attr(w, e) + (kbh(w, e) ? 0x150 : 0); }
static s32 *slot(const World *w, Entity *e) { return kbh(w, e) ? &melee_kb_vars(e)->ss_item : &FV(e)->x222C; }
static s32 *level(const World *w, Entity *e) { return kbh(w, e) ? &melee_kb_vars(e)->ss_charge : &FV(e)->x2230; }
// the charge states' ids: Samus's (SS_MS_*) or Kirby's (msid 407.., ftKb_MS_SsSpecialNStart..)
#define KB_MS_SSNSTART 407
static s32 ssms(const World *w, const Entity *e, s32 ms) { return kbh(w, e) ? ms - SS_MS_SPECIALNSTART + KB_MS_SSNSTART : ms; }

// mv.ss (ref: ftSamus/types.h ftSamus_MotionVars): unk3 (the charge states) x0 air start, x4 frames
// towards the next level; unk2 / unk6 (the down-B states) x0 the ball's hurtbox is on
enum { MV_AIR = 0x0, MV_FRAMES = 0x4, MV_X8 = 0x8, MV_BALL = 0x0 };

static Entity *item_ref(World *w, s32 h)
{
    Entity *it = h ? world_entity(w, h - 1) : NULL;
    return it && it->kind == SM_KIND_ARTICLE ? it : NULL;
}
static Entity *fighter_ref(World *w, s32 h)
{
    Entity *f = h ? world_entity(w, h - 1) : NULL;
    return f && f->kind == SM_KIND_FIGHTER ? f : NULL;
}
static s32 ref_of(World *w, const Entity *e) { return e ? entity_handle(w, e) + 1 : 0; }

static Vec3 part_point(const World *w, const Entity *e, s32 joint, Vec3 off)
{
    s32 nj = melee_char(w, e)->skel.njoints;
    return melee_joint_point(w, e, joint >= 0 && joint < nj ? joint : 0, off);
}

static void change(World *w, Entity *e, s32 msid) { melee_change_motion(w, e, msid, MF_NONE, 0.0F, 1.0F, 0.0F); }

// ref: inlines.h:ftSamus_updateDamageDeathCBs
static void set_dmg_cbs(Entity *e) { H(e)->cb_take_dmg = MCB_SS_TAKE_DMG; }

static void clear_cmd_vars(Entity *e)   // Fighter_ClearCmdVars
{
    for (int i = 0; i < 4; i++) CMD_VAR(e, i) = 0;
}

// lbvector.c:lbvector_sin / lbvector_cos: the quintic approximations lbVector_Rotate turns with
static f32 lbv_sin(f32 a)
{
    if ((f64)a > 3.141592653589793) a -= (f32)6.283185307179586;
    else if ((f64)a < -3.141592653589793) a += (f32)6.283185307179586;
    return 0.9878619909286499F * a - 0.15527099370956421F * a * a * a + 0.0056429998949170113F * a * a * a * a * a;
}
static f32 lbv_cos(f32 a) { return lbv_sin((f32)((f64)a + 1.5707963267948966)); }

// ref: lbvector.c:lbVector_NormalizeXY
static void normalize_xy(Vec3 *v)
{
    f32 len = sm_sqrtf(v->x * v->x + v->y * v->y);
    if (len == 0.0F) return;
    f32 inv = 1.0F / len;
    v->x *= inv;
    v->y *= inv;
}

// ref: lbvector.c:lbVector_AngleXY
static f32 angle_xy(Vec3 a, Vec3 b)
{
    f32 d = sm_sqrtf(a.x * a.x + a.y * a.y) * sm_sqrtf(b.x * b.x + b.y * b.y);
    if (d == 0.0F) return 0.0F;
    f32 c = (a.x * b.x + a.y * b.y) / d;
    if (c > 1.0F) c = 1.0F;
    if (c < -1.0F) c = -1.0F;
    return melee_acosf(c);
}

// --- items: the shared pieces ------------------------------------------------------------------------------

static const u8 *item_attr(const World *w, const Entity *it)
{
    const MeleeArticle *ar = melee_item_article(w, it);
    return ar && ar->common ? data_ptr(world_data(w, SM_GAME_MELEE), ar->common) : NULL;
}

// Item_80268E5C with ITEM_UNK_0x1 | ITEM_HIT_PRESERVE (0x11): the state's callbacks only; the script and
// hitboxes go on
static void item_state_keep(Entity *it, s32 msid)
{
    MeleeItem *m = melee_item(it);
    m->msid = msid;
    m->anim_frame = 0.0F;
    m->flags &= ~(u32)MIT_THROWN;
    m->dmg_mul2 = 1.0F;
    m->kb = 0.0F;
}

// ref: it_2725.c:it_80272860 (gravity, held under the cap)
static void item_gravity(Entity *it, f32 g, f32 cap)
{
    f32 *vy = &it->kin.ch[KIN_SELF].y;
    s32 sg = g < 0.0F ? -1 : 1, sv = *vy < 0.0F ? -1 : 1;
    if (sv != sg && !(sm_absf(*vy) < cap)) return;
    *vy -= g;
}

// The item's ECB against the stage over this frame's move (it_80276214 / mpColl_800471F8): ItemAttr.x40's box
// at the item's scale, at least 3 across (mpColl_LoadECB's fixed source), its bottom, top and side points swept from the move's start
// (unrotated: divergence melee.peach.turnip-ecb). Returns CollData.env_flags in the it_8026E_inline order's
// bits: 1 floor, 2 ceiling, 4 a left wall (facing left, on its right), 8 a right wall; a floor puts the item
// on it (*floor_y: where its origin goes).
enum { ENV_FLOOR = 1, ENV_CEIL = 2, ENV_LWALL = 4, ENV_RWALL = 8 };
typedef struct ItemEcb { f32 top, bot, right, left; } ItemEcb;
static ItemEcb item_ecb(const World *w, const Entity *it)
{
    const u8 *ia = item_attr(w, it);
    ItemEcb b = { 1.5F, -1.5F, 1.5F, -1.5F };
    if (!ia) return b;
    // it_80275E98 / it_80275DFC: the box at the item's scale (Item.scl, ItemAttr.x60)
    const MeleeArticle *ar = melee_item_article(w, it);
    f32 scl = ar ? ar->scl : 1.0F;
    b.top = ItemAttr_x40_top(ia) * scl, b.bot = -(ItemAttr_x40_bottom(ia) * scl);
    b.right = ItemAttr_x40_right(ia) * scl, b.left = -(ItemAttr_x40_left(ia) * scl);
    if (b.top - b.bot < 3.0F) b.top = 1.5F, b.bot = -1.5F;
    if (b.right - b.left < 3.0F) b.right = 1.5F, b.left = -1.5F;
    return b;
}
static u32 item_env(World *w, Entity *it, Vec2 p0, Vec2 *normal)
{
    const Stage *st = world_stage(w);
    if (!st) return 0;
    ItemEcb b = item_ecb(w, it);
    Vec2 p1 = { it->posture.pos.x, it->posture.pos.y };
    f32 mid = 0.5F * (b.top + b.bot);
    const struct { f32 dx, dy; u8 kind; u32 bit; } probe[4] = {
        { 0.0F, b.bot, SM_LINE_FLOOR, ENV_FLOOR }, { 0.0F, b.top, SM_LINE_CEIL, ENV_CEIL },
        { b.right, mid, SM_LINE_LWALL, ENV_LWALL }, { b.left, mid, SM_LINE_RWALL, ENV_RWALL } };
    u32 res = 0;
    for (int k = 0; k < 4; k++) {
        Vec2 q;
        s32 line = -1;
        if (!melee_item_map_segment(w, (Vec2){ p0.x + probe[k].dx, p0.y + probe[k].dy },
                                    (Vec2){ p1.x + probe[k].dx, p1.y + probe[k].dy }, &q, &line) ||
            st->lines[line].kind != probe[k].kind)
            continue;
        res |= probe[k].bit;
        if (probe[k].bit == ENV_FLOOR) {
            it->posture.pos.y = q.y - b.bot;
            Stage view = world_stage_view(w);
            Vec2 a = stage_line_p0(&view, line), c = stage_line_p1(&view, line);
            f32 dx = c.x - a.x, dy = c.y - a.y, len = sm_sqrtf(dx * dx + dy * dy);
            Vec2 n = len > 0.0F ? (Vec2){ -dy / len, dx / len } : (Vec2){ 0.0F, 1.0F };
            if (n.y < 0.0F) n.x = -n.x, n.y = -n.y;
            if (normal) *normal = n;
        }
    }
    return res;
}

// ref: ftSs_Init_UnkMotionStates4 (ftCo_800C0134 calls it once the state-bound colour slot has been reset): a full store flashes
bool melee_ss_full(const World *w, const Entity *e) { return FV((Entity *)e)->x2230 == (s32)DA(w, e, x18); }

// --- the Charge Shot (ref: itsamuschargeshot.c) --------------------------------------------------------------

// itSamusChargeshot_ItemVars (Item.xDD4): xDE8 fired, xDEC its level, xDF0 the top level, xDD8 its angle,
// xDDC its speed, xE00 the fighter charging it; then (ours) the move's start for its collision
typedef struct Charge {
    s32 fired, level, top;
    f32 angle, speed;
    s32 charger;
    f32 prev_x, prev_y;
    s32 cycle;   // xDF4: the full shot's effect every third frame
} Charge;
_Static_assert(sizeof(Charge) <= sizeof(((MeleeItem *)0)->vars), "Charge");
static Charge *CH(Entity *it) { return (Charge *)melee_item(it)->vars; }

// ref: ftsamusspeciallw0.c:ftSs_SpecialLw_80129158 / ftSs_SpecialN_801291A8: the charger left the charge states
// (or its move word's x2071_b6 is set in them)
static bool charge_dropped(World *w, Entity *o)
{
    s32 ms = o->sm.id;
    if (ms < ssms(w, o, SS_MS_SPECIALNSTART) || ms > ssms(w, o, SS_MS_SPECIALAIRN)) return true;   // ftKb_SpecialNSs_800FCC6C / CCBC
    if ((melee_ms_x2070(w, o) >> 17) & 1) return true;
    return ms == ssms(w, o, SS_MS_SPECIALNCANCEL);
}

// ref: itSamuschargeshot_UnkMotion0_Anim / Motion8_Anim: the model's scale grows with the level (HSD_JObjSetScale on the
// grandchild; presentation: MeleeItem.model_scale)
static void charge_set_scale(World *w, Entity *it)
{
    Charge *c = CH(it);
    const u8 *a = melee_item_special(w, it);
    if (!a || c->top <= 0) return;
    melee_item(it)->model_scale = ((f32)c->level * ((itSamusChargeShot_Attributes_x1C(a) - itSamusChargeShot_Attributes_x18(a)) / (f32)c->top)) +
                                  itSamusChargeShot_Attributes_x18(a);
}

// ref: itSamuschargeshot_UnkMotion0_Anim (the shot in her hand; its growing model is presentation)
static bool charge_held_anim(World *w, Entity *it)
{
    Charge *c = CH(it);
    Entity *o = fighter_ref(w, c->charger);
    if (o && melee_item_owner(w, it) == o) {
        if (charge_dropped(w, o)) return true;
        if (!*slot(w, o)) return true;   // ftSs_SpecialLw_80129100 / ftKb_SpecialNSs_800FCC14
        c->level = *level(w, o);
        c->top = (s32)DA(w, o, x18);
    }
    charge_set_scale(w, it);
    return false;
}

// ref: itSamuschargeshot_UnkMotion8_Anim (it_80273130: the life timer)
static bool charge_anim(World *w, Entity *it)
{
    Charge *c = CH(it);
    charge_set_scale(w, it);
    // ref: it_802B5EDC (the accessory callback): a full shot sheds its effects every third frame
    if (c->level == c->top && c->cycle == 0) {
        melee_gfx_joint(w, it, 0x480, MEK_ATTACH, 0, v3(0, 0, 0), 0.0F, 0.0F, 0);
        melee_gfx_joint(w, it, 0x481, MEK_ATTACH, 0, v3(0, 0, 0), 0.0F, 0.0F, 0);
    }
    c->cycle = (c->cycle + 1) % 3;
    it->art.life -= 1.0F;
    return it->art.life <= 0.0F;
}

// ref: itSamuschargeshot_UnkMotion8_Phys
static void charge_phys(World *w, Entity *it)
{
    (void)w;
    Charge *c = CH(it);
    SELF(it).x = c->speed * melee_cosf(c->angle);
    SELF(it).y = c->speed * melee_sinf(c->angle);
    c->prev_x = it->posture.pos.x, c->prev_y = it->posture.pos.y;
}

// ref: itSamuschargeshot_UnkMotion8_Coll -> it_802B5518: a surface it flies into ends it
static bool charge_coll(World *w, Entity *it)
{
    Charge *c = CH(it);
    u32 env = item_env(w, it, (Vec2){ c->prev_x, c->prev_y }, NULL);
    bool end = false;
    if (SELF(it).y > 0.0F) end |= (env & ENV_CEIL) != 0;
    else end |= (env & ENV_FLOOR) != 0;
    if (SELF(it).x > 0.0F) end |= (env & ENV_LWALL) != 0;
    else end |= (env & ENV_RWALL) != 0;
    return end;
}

static bool destroy_now(World *w, Entity *it) { (void)w, (void)it; return true; }

// ref: it_2725_Logic108_Reflected
static bool charge_reflected(World *w, Entity *it)
{
    (void)w;
    MeleeItem *m = melee_item(it);
    Charge *c = CH(it);
    m->facing = -m->facing;
    it->posture.facing = m->facing < 0.0F ? -1 : 1;
    m->rot.y = (f32)(MELEE_PI_2 * (f64)m->facing);
    c->angle = (f32)((f64)c->angle + MELEE_PI);
    while (c->angle < 0.0F) c->angle = (f32)((f64)c->angle + 2.0 * MELEE_PI);
    while ((f64)c->angle > 2.0 * MELEE_PI) c->angle = (f32)((f64)c->angle - 2.0 * MELEE_PI);
    return false;
}

// ref: it_2725_Logic108_ShieldBounced (lbVector_Mirror about the shield's normal)
static bool charge_shield_bounced(World *w, Entity *it)
{
    (void)w;
    MeleeItem *m = melee_item(it);
    Charge *c = CH(it);
    Vec3 *v = &SELF(it);
    Vec3 n = m->shield_normal;
    f32 d = 2.0F * (v->x * n.x + v->y * n.y + v->z * n.z);
    v->x -= d * n.x, v->y -= d * n.y, v->z -= d * n.z;
    c->angle = melee_atan2f(v->y, v->x);
    while (c->angle < 0.0F) c->angle = (f32)((f64)c->angle + 2.0 * MELEE_PI);
    while ((f64)c->angle > 2.0 * MELEE_PI) c->angle = (f32)((f64)c->angle - 2.0 * MELEE_PI);
    m->facing = v->x >= 0.0F ? 1.0F : -1.0F;
    it->posture.facing = m->facing < 0.0F ? -1 : 1;
    m->rot.y = (f32)(MELEE_PI_2 * (f64)m->facing);
    return false;
}

// ref: it_2725_Logic108_Destroyed: an unfired shot lets go of its charger (ftSs_SpecialN_801291F0)
static void charge_destroyed(World *w, Entity *it)
{
    Charge *c = CH(it);
    if (!c->fired) {
        Entity *o = fighter_ref(w, c->charger);
        if (o && melee_item_owner(w, it) == o && *slot(w, o) == ref_of(w, it)) *slot(w, o) = 0;
        c->charger = 0;
    }
}

// ref: it_2725_Logic108_PickedUp
static void charge_picked_up(World *w, Entity *it)
{
    melee_item_set_state(w, it, 0);
    melee_gfx_joint(w, it, it->art.kind == IT_KIRBY_SAMUSCHARGE ? 0x4A1 : 0x47F, MEK_ATTACH, 2, v3(0, 0, 0), 0.0F, 0.0F, 0);   // efSync_Spawn(0x47F / 0x4A1, gobj, grandchild)
}

static const MeleeItemState kChargeStates[9] = {
    { charge_held_anim, NULL, NULL },
    [1] = { charge_anim, charge_phys, charge_coll }, { charge_anim, charge_phys, charge_coll },
    { charge_anim, charge_phys, charge_coll }, { charge_anim, charge_phys, charge_coll },
    { charge_anim, charge_phys, charge_coll }, { charge_anim, charge_phys, charge_coll },
    { charge_anim, charge_phys, charge_coll }, { charge_anim, charge_phys, charge_coll },
};
#define CHARGE_DEF(k, nm)                                                                                              \
    {                                                                                                                  \
        .kind = (k), .anim_frames = 1, .name = (nm), .states = kChargeStates, .nstates = 9, .load_states = 9,           \
        .dmg_dealt = destroy_now, .clanked = destroy_now, .absorbed = destroy_now, .hit_shield = destroy_now,         \
        .reflected = charge_reflected, .shield_bounced = charge_shield_bounced, .destroyed = charge_destroyed,        \
        .picked_up = charge_picked_up, .draw_anim = true, .grand_scale = true,                                                                                \
        .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE |             \
                     SM_ARTF_SHIELD_BOUNCE,                                                                            \
    }
static const MeleeItemDef kCharge = CHARGE_DEF(IT_SAMUS_CHARGE, "samus_charge");
const MeleeItemDef kMeleeKbSamusCharge = CHARGE_DEF(IT_KIRBY_SAMUSCHARGE, "kirby_samus_charge");

// ref: itsamuschargeshot.c:it_802B55C8 — the shot in her hand (Item_8026AB54 on RHandNb: not her held item)
static Entity *charge_spawn(World *w, Entity *e, Vec3 pos)
{
    bool kb = kbh(w, e);
    MeleeItemSpawn sp = { kb ? IT_KIRBY_SAMUSCHARGE : IT_SAMUS_CHARGE, e, pos, FACING(e), -1, false };
    Entity *it = melee_item_spawn(w, &sp);
    if (!it) return NULL;
    const u8 *a = melee_item_special(w, it);
    melee_item_set_lifetime(w, it, itSamusChargeShot_Attributes_lifetime(a));
    Charge *c = CH(it);
    c->fired = 0;
    c->charger = ref_of(w, e);
    melee_item_attach(w, it, e, kb ? PART_R3RDNA : PART_RHANDNB);
    return it;
}

// ref: itsamuschargeshot.c:it_802B56E4 — the shot leaves her hand at `pos`, its level `charge` of `top`
static void charge_fire(World *w, Entity *it, Vec3 pos, f32 angle, f32 charge, f32 top)
{
    const u8 *a = melee_item_special(w, it);
    MeleeItem *m = melee_item(it);
    Charge *c = CH(it);
    c->angle = angle;
    melee_item_set_lifetime(w, it, itSamusChargeShot_Attributes_lifetime(a));
    if (charge < 0.0F) charge = 0.0F;
    if (charge > top) charge = top;
    c->level = (s32)charge;
    c->top = (s32)top;
    Entity *o = fighter_ref(w, c->charger);
    if (!o || melee_item_owner(w, it) != o) return;
    // it_802B5CBC: its level's state (and script)
    melee_item_set_lifetime(w, it, itSamusChargeShot_Attributes_lifetime(a));
    if (c->level < 0) c->level = 0;
    if (c->level >= 8) c->level = 7;
    melee_gfx_kill(w, it);   // efLib_DestroyAll: the charging glow ends
    c->cycle = 0;
    melee_item_set_state(w, it, c->level + 1);
    // it_8027429C: let go at the hand
    melee_item_release(w, it, it->posture.pos, v3(0.0F, 0.0F, 0.0F), 1.0F, MELEE_RELEASE_LET_GO);
    m->flags &= ~(u32)(MIT_THROWN | MIT_LIFE);   // xDC8.x14 = 0; it_8026B3A8
    c->speed = (charge * ((itSamusChargeShot_Attributes_xC(a) - itSamusChargeShot_Attributes_x8(a)) / top)) +
               itSamusChargeShot_Attributes_x8(a);
    m->facing = FACING(o);
    it->posture.facing = o->posture.facing;
    it->posture.pos = it->posture.pos_prev = pos;
    SELF(it).x = c->speed * melee_cosf(c->angle);
    SELF(it).y = c->speed * melee_sinf(c->angle);
    SELF(it).z = 0.0F;
    c->fired = 1;
}

// --- the Charge Shot: Samus's side (ref: ftsamusspecialn.c) -------------------------------------------------

// ref: inlines.h:ftSamus_UnkAndDestroyAllEF (it_802B5974 on the shot in her hand)
static void charge_drop(World *w, Entity *e)
{
    Entity *it = item_ref(w, *slot(w, e));
    if (it) melee_item_destroy(w, it);
    *slot(w, e) = 0;
}

// ref: ftSs_SpecialN_801292E4: the script's cmd var 0 puts a shot in her hand
static void charge_make(World *w, Entity *e)
{
    if (CMD_VAR(e, 0) != 1 || *slot(w, e)) return;
    CMD_VAR(e, 0) = 0;
    Vec3 p = part_point(w, e, kbh(w, e) ? PART_R3RDNA : PART_RHANDNB, v3(0.0F, 0.0F, 4.0F));
    p.z = 0.0F;
    Entity *it = charge_spawn(w, e, p);
    *slot(w, e) = ref_of(w, it);
    if (it) set_dmg_cbs(e);
}

// ref: ftSs_SpecialN_801293BC: cmd var 1 fires it from ThrowN (the air recoil by the charge)
static void charge_release(World *w, Entity *e)
{
    Entity *it = item_ref(w, *slot(w, e));
    if (CMD_VAR(e, 1) != 1 || !*slot(w, e)) return;
    CMD_VAR(e, 1) = 2;
    Vec3 p = part_point(w, e, kbh(w, e) ? PART_R3RDNA : PART_THROWN, v3(0.0F, 0.0F, 0.0F));
    p.z = 0.0F;
    f32 angle = e->posture.facing == 1 ? 0.0F : (f32)MELEE_PI;
    if (it) charge_fire(w, it, p, angle, (f32)(u32)*level(w, e), DA(w, e, x18));
    if (e->sm.id == ssms(w, e, SS_MS_SPECIALAIRN) || e->situation == SM_AIR) SELF(e).x = FACING(e) * (DA(w, e, x1C) * (f32)*level(w, e));
    *level(w, e) = 0;
    *slot(w, e) = 0;   // ftSs_SpecialN_801291F0
}

// ref: ftSs_SpecialN_Enter
static void n_enter(World *w, Entity *e)
{
    change(w, e, ssms(w, e, SS_MS_SPECIALNSTART));
    clear_cmd_vars(e);
    melee_land_from_air(w, e);   // ftCommon_8007D7FC
    SELF(e).y = 0.0F;
    set_dmg_cbs(e);
    MV_I(e, MV_AIR) = 0, MV_I(e, MV_FRAMES) = 0, MV_F(e, MV_X8) = 0.0F;
    melee_anim_step(w, e);
}

// ref: ftSs_SpecialAirN_Enter
static void air_n_enter(World *w, Entity *e)
{
    change(w, e, ssms(w, e, SS_MS_SPECIALAIRNSTART));
    clear_cmd_vars(e);
    set_dmg_cbs(e);
    MV_I(e, MV_AIR) = 1, MV_I(e, MV_FRAMES) = 0, MV_F(e, MV_X8) = 0.0F;
    melee_anim_step(w, e);
}

// ref: ftSs_SpecialNStart_Anim: a full store (or an air start) fires at once
static void nstart_anim(World *w, Entity *e)
{
    charge_make(w, e);
    if (melee_anim_remaining(e)) return;
    if (MV_I(e, MV_AIR) == 1 || (f32)*level(w, e) == DA(w, e, x18)) change(w, e, ssms(w, e, SS_MS_SPECIALN));
    else change(w, e, ssms(w, e, SS_MS_SPECIALNHOLD));
    set_dmg_cbs(e);
}

// ref: ftSs_SpecialNHold_Anim: a level every x20 frames; the top level stores it (SpecialNCancel)
static void nhold_anim(World *w, Entity *e)
{
    MV_I(e, MV_FRAMES) += 1;
    if (!(MV_I(e, MV_FRAMES) > DA(w, e, x20))) return;
    MV_I(e, MV_FRAMES) = 0;
    *level(w, e) += 1;
    if ((f32)*level(w, e) >= DA(w, e, x18)) {
        *level(w, e) = (s32)DA(w, e, x18);
        if (!kbh(w, e)) melee_gfx_colanim(w, e, 53, 0);   // ftCo_800BFFD0(fp, 53, 0): the full charge's body flash
        change(w, e, ssms(w, e, SS_MS_SPECIALNCANCEL));
        charge_drop(w, e);
        set_dmg_cbs(e);
    }
}

// ref: ftSs_SpecialNHold_IASA: a roll or the shield stores it, B fires it
static void nhold_iasa(World *w, Entity *e)
{
    if (melee_gate_roll(w, e)) {
        charge_drop(w, e);
        return;
    }
    if (IN(e)->pressed & PAD_B) {
        change(w, e, ssms(w, e, SS_MS_SPECIALN));
        set_dmg_cbs(e);
        return;
    }
    if (IN(e)->pressed & PAD_LR) {
        change(w, e, ssms(w, e, SS_MS_SPECIALNCANCEL));
        charge_drop(w, e);
        set_dmg_cbs(e);
    }
}

// ref: ftSs_SpecialNCancel_Anim
static void ncancel_anim(World *w, Entity *e)
{
    charge_drop(w, e);
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);   // ft_8008A2BC
}

// ref: ftSs_SpecialN_Anim
static void n_anim(World *w, Entity *e)
{
    charge_release(w, e);
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);
}

// ref: ftSs_SpecialAirNStart_Anim
static void airnstart_anim(World *w, Entity *e)
{
    charge_make(w, e);
    MV_I(e, MV_AIR) = 1;
    if (melee_anim_remaining(e)) return;
    change(w, e, ssms(w, e, SS_MS_SPECIALAIRN));
    set_dmg_cbs(e);
}

// ref: ftSs_SpecialAirN_Anim
static void airn_anim(World *w, Entity *e)
{
    charge_release(w, e);
    if (melee_anim_remaining(e)) return;
    if (DA(w, e, x24) == 0.0F) melee_fall_enter(w, e);
    else melee_fallspecial_enter(w, e, 1, 0, true, 1.0F, DA(w, e, x24));   // ftCo_80096900
}

static bool on_ground_run_off(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5); }   // ft_80082708
static bool on_ground_stop(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_STOP, 5); }         // ft_800827A0
static bool air_landed(World *w, Entity *e) { return melee_env_air(w, e, 0, true); }                            // ft_80081D0C

// ref: ftSs_SpecialNStart_Coll / Hold / Cancel / N _Coll and the air ones
static void n_ground_coll(World *w, Entity *e, s32 air_ms, bool fire)
{
    if (on_ground_run_off(w, e)) return;
    melee_ground_to_air(w, e, air_ms, MF_GROUND_AIR_COLL);
    set_dmg_cbs(e);
    if (fire) CMD_VAR(e, 1) = 1;
}
static void nstart_coll(World *w, Entity *e) { n_ground_coll(w, e, ssms(w, e, SS_MS_SPECIALAIRNSTART), false); }
static void nhold_coll(World *w, Entity *e) { n_ground_coll(w, e, ssms(w, e, SS_MS_SPECIALAIRN), true); }
static void n_coll(World *w, Entity *e) { n_ground_coll(w, e, ssms(w, e, SS_MS_SPECIALAIRN), false); }
static void n_air_coll(World *w, Entity *e, s32 ground_ms)
{
    if (!air_landed(w, e)) return;
    melee_air_to_ground(w, e, ground_ms, MF_GROUND_AIR_COLL);
    set_dmg_cbs(e);
}
static void airnstart_coll(World *w, Entity *e) { n_air_coll(w, e, ssms(w, e, SS_MS_SPECIALNSTART)); }
static void airn_coll(World *w, Entity *e) { n_air_coll(w, e, ssms(w, e, SS_MS_SPECIALN)); }

// ref: ftSs_Init_80128428 (take_dmg_cb / death2_cb): a hit loses the shot in her hand and the store
static void take_dmg(World *w, Entity *e)
{
    charge_drop(w, e);   // ftSs_SpecialN_80129258 / ftKb_SpecialNSs_800FCD60
    *level(w, e) = 0;
    H(e)->cb_take_dmg = MCB_NONE;   // ftCo_800D9C98 (no grapple here)
}

// --- the missiles (ref: itsamusmissile.c) ------------------------------------------------------------------

// itSamusMissile_ItemVars (Item.xDD4): is_smash_missile, owner, x4 (her missile count at the launch), x8 (the
// homing turn); the item command vars xDAC / xDB0 / xDB8; then (ours) the move's start
typedef struct Missile {
    s32 smash, owner;
    u32 x4;
    f32 turn;
    s32 var0, var1, var3;
    f32 prev_x, prev_y;
} Missile;
_Static_assert(sizeof(Missile) <= sizeof(((MeleeItem *)0)->vars), "Missile");
static Missile *MI(Entity *it) { return (Missile *)melee_item(it)->vars; }
#define MA(w, it, f) itSamusMissileAttributes_##f(melee_item_special((w), (it)))

// ref: it_802B701C (the homing one, state 2) / it_802B70A0 (the Super Missile, state 3): it blows up (its
// model hidden, no velocity, the common explosion time ItemCommonData.xF8)
static void missile_explode(World *w, Entity *it)
{
    SELF(it) = v3(0.0F, 0.0F, 0.0F);   // it_80273454
    melee_gfx_kill(w, it);   // efLib_DestroyAll: the trail ends
    melee_gfx_at(w, it, MI(it)->smash ? 0x40E : 0x40C, it->posture.pos, 0.0F, 0.0F);   // it_80272A60 / it_80272B40
    const u8 *c = data_ptr(world_data(w, SM_GAME_MELEE), world_assets(w)->game_words[SM_GAME_MELEE][MELEE_WORD_ITCO]);
    melee_item_set_state(w, it, MI(it)->smash ? 3 : 2);
    melee_item(it)->flags |= MIT_HIDDEN;   // it_8026BB44: the model's JOBJ_HIDDEN
    it->art.life = ItemCommonData_xF8(c);   // it_8027518C
    melee_item(it)->flags |= MIT_QUIET;     // (and xDCF.b2)
}

// ref: it_2725_Logic52_DmgDealt / Clanked / HitShield
static bool missile_hit(World *w, Entity *it)
{
    s32 ms = melee_item(it)->msid;
    if (!MI(it)->smash ? ms != 2 : ms != 3) missile_explode(w, it);
    return false;
}

// ref: it_802B63F8: the homing window (xDAC), the Super Missile's thrust (xDB0), the end of its flight
static bool missile_life(World *w, Entity *it)
{
    Missile *v = MI(it);
    f32 life = it->art.life;
    v->var0 = life > MA(w, it, x4) - MA(w, it, x8) ? 1 : 0;
    if (life == MA(w, it, x4) - MA(w, it, x8) && !v->smash) melee_gfx_kill(w, it);   // the homing window ends: the thrust fire goes
    if (life <= MA(w, it, x24) - MA(w, it, x28)) v->var1 = 1;
    if (life <= 0.0F) {
        missile_explode(w, it);
        return false;
    }
    it->art.life -= 1.0F;
    return false;
}

// ref: itSamusmissile_UnkMotion0_Anim / UnkMotion1_Anim (isSamusmissile_MotionAnim)
static bool missile_anim(World *w, Entity *it)
{
    missile_life(w, it);
    Missile *v = MI(it);
    s32 ms = melee_item(it)->msid;
    if (ms >= 2 || v->var3) return false;
    Entity *o = fighter_ref(w, v->owner);
    if (o && FV(o)->x2238 - v->x4 >= 2u) missile_hit(w, it);
    return false;
}

// ref: ftlib.c:ftLib_FindNearestOpponentInDir with ftLib_GetCameraBonePos (it_8026B634): the nearest
// opponent's camera bone ahead of `pos` (team battles' rule, gm_8016B168, not in our matches)
static bool nearest_opponent(World *w, const Entity *owner, Vec3 pos, f32 facing, Vec3 *out)
{
    f32 best = 3.4028235e38F;
    bool found = false;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *f = &w->entities[i];
        if (f->kind != SM_KIND_FIGHTER || f->game != SM_GAME_MELEE) continue;
        if (owner && f->fighter.port == owner->fighter.port) continue;   // ftLib_IsSamePlayer
        const u8 *at = melee_attr(w, f);
        Vec3 c = part_point(w, f, ftCo_DatAttrs_camera_zoom_target_bone(at),
                            v3(ftCo_DatAttrs_x170_x(at), ftCo_DatAttrs_x170_y(at), ftCo_DatAttrs_x170_z(at)));
        if ((facing == -1.0F && c.x > pos.x) || (facing == 1.0F && c.x < pos.x)) continue;
        f32 dx = pos.x - c.x, dy = pos.y - c.y, d = dx * dx + dy * dy;
        if (d < best) {
            best = d;
            *out = c;
            found = true;
        }
    }
    return found;
}

// ref: itsamusmissile.c:it_802B64FC: turn toward the target, x18 a frame, x1C at most (lock-on items, the
// fallback target, aren't simulated)
static void missile_steer(World *w, Entity *it)
{
    MeleeItem *m = melee_item(it);
    Missile *v = MI(it);
    Vec3 t = v3(0.0F, 0.0F, 0.0F);
    if (!nearest_opponent(w, melee_item_owner(w, it), it->posture.pos, m->facing, &t)) return;
    if (t.x == 0.0F && t.y == 0.0F) return;
    Vec3 dir = v3(SELF(it).x, SELF(it).y, 0.0F);
    normalize_xy(&dir);
    Vec3 to = v3(t.x - it->posture.pos.x, t.y - it->posture.pos.y, 0.0F);
    normalize_xy(&to);
    if (angle_xy(dir, to) < MA(w, it, x20)) return;
    f32 dy = to.y - dir.y;
    if (dy > 0.001F) v->turn -= MA(w, it, x18);
    else if (dy < 0.001F) v->turn += MA(w, it, x18);
    f32 lim = MA(w, it, x1C);
    if (sm_absf(v->turn) > lim) v->turn = v->turn > 0.0F ? lim : -lim;
}

// ref: itSamusmissile_UnkMotion0_Phys: homing, then on at its speed turned by x8 (lbVector_Rotate about z);
// after the window it slows (x10) down to x14
static void missile_phys0(World *w, Entity *it)
{
    MeleeItem *m = melee_item(it);
    Missile *v = MI(it);
    v->prev_x = it->posture.pos.x, v->prev_y = it->posture.pos.y;
    if (v->var0) {
        missile_steer(w, it);
        f32 x = MA(w, it, xC) * m->facing, a = v->turn * -m->facing;
        f32 s = lbv_sin(a), c = lbv_cos(a);
        SELF(it).x = x * c;
        SELF(it).y = x * s;
    } else {
        f32 lim = MA(w, it, x14);
        if (SELF(it).x * SELF(it).x + SELF(it).y * SELF(it).y > lim * lim) {
            SELF(it).x *= MA(w, it, x10);
            SELF(it).y *= MA(w, it, x10);
        }
    }
}

// ref: itSamusmissile_UnkMotion1_Phys: the Super Missile's thrust once xDB0 is up, up to x34
static void missile_phys1(World *w, Entity *it)
{
    MeleeItem *m = melee_item(it);
    Missile *v = MI(it);
    v->prev_x = it->posture.pos.x, v->prev_y = it->posture.pos.y;
    if (!v->var1) return;
    SELF(it).x = MA(w, it, x30) * m->facing + SELF(it).x;
    f32 max = MA(w, it, x34);
    if (sm_absf(SELF(it).x) > max) SELF(it).x = m->facing == 1.0F ? max : -max;
}

// ref: itSamusmissile_UnkMotion0_Coll / UnkMotion1_Coll (it_8026E71C): any surface blows it up
static bool missile_coll(World *w, Entity *it)
{
    Missile *v = MI(it);
    if (item_env(w, it, (Vec2){ v->prev_x, v->prev_y }, NULL)) missile_explode(w, it);
    return false;
}

// ref: itSamusmissile_UnkMotion3_Anim (it_802751D8)
static bool explode_anim(World *w, Entity *it)
{
    (void)w;
    it->art.life -= 1.0F;
    return it->art.life <= 0.0F;
}

// ref: it_2725_Logic52_ShieldBounced (the Super Missile only; itColl_BounceOffShield)
static bool missile_shield_bounced(World *w, Entity *it)
{
    (void)w;
    if (!MI(it)->smash) return false;
    MeleeItem *m = melee_item(it);
    Vec3 *vel = &SELF(it);
    Vec3 n = m->shield_normal;
    f32 d = 2.0F * (vel->x * n.x + vel->y * n.y + vel->z * n.z);
    vel->x -= d * n.x, vel->y -= d * n.y, vel->z -= d * n.z;
    return false;
}

// ref: it_2725_Logic52_Reflected (it_80273030, then the Super Missile flies straight at x2C)
static bool missile_reflected(World *w, Entity *it)
{
    MeleeItem *m = melee_item(it);
    Missile *v = MI(it);
    v->var3 = 1;
    SELF(it).x = -SELF(it).x * it->art.speed_mul;
    SELF(it).y = -SELF(it).y * it->art.speed_mul;
    m->facing = -m->facing;
    it->posture.facing = m->facing < 0.0F ? -1 : 1;
    it->art.life = m->halflife;
    if (v->smash) SELF(it).x = MA(w, it, x2C) * m->facing;
    if (SELF(it).y < 0.0F) SELF(it).y = -SELF(it).y * it->art.speed_mul;
    m->rot.y = (f32)(MELEE_PI_2 * (f64)m->facing);
    melee_gfx_kill(w, it);   // efLib_DestroyAll, then the trail again (1157 homing, 1156 Super)
    melee_gfx_joint(w, it, v->smash ? 1156 : 1157, MEK_ATTACH, 0, v3(0, 0, 0), 0.0F, 0.0F, 0);
    return false;
}

static const MeleeItemState kMissileStates[] = {
    { missile_anim, missile_phys0, missile_coll },
    { missile_anim, missile_phys1, missile_coll },
    { explode_anim, NULL, NULL },
    { explode_anim, NULL, NULL },
};
static const MeleeItemDef kMissile = {
    .kind = IT_SAMUS_MISSILE, .anim_frames = 1, .name = "samus_missile", .states = kMissileStates, .nstates = 4, .load_states = 4,
    .dmg_dealt = missile_hit, .clanked = missile_hit, .hit_shield = missile_hit,
    .shield_bounced = missile_shield_bounced, .reflected = missile_reflected,
    .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_SHIELDABLE,
};

// ref: itsamusmissile.c:it_802B62D0 with it_802B66A8 (homing) / it_802B6A60 (Super Missile)
static void missile_spawn(World *w, Entity *e, Vec3 pos, bool smash)
{
    pos.z = 0.0F;   // Item_InitSpawnPositionFromParent: prev_pos.z = 0
    MeleeItemSpawn sp = { IT_SAMUS_MISSILE, e, pos, FACING(e), -1, false };
    Entity *it = melee_item_spawn(w, &sp);
    if (!it) return;
    MeleeItem *m = melee_item(it);
    Missile *v = MI(it);
    v->smash = smash;
    v->owner = ref_of(w, e);
    v->x4 = FV(e)->x2238;
    v->var0 = v->var1 = v->var3 = 0;
    v->prev_x = pos.x, v->prev_y = pos.y;
    SELF(it).y = 0.0F;
    if (!smash) {
        SELF(it).x = MA(w, it, xC) * m->facing;
        melee_item_set_lifetime(w, it, MA(w, it, x4));
        v->turn = 0.0F;
        m->flags &= ~(u32)MIT_LIFE;   // it_8026B3A8
        melee_item_set_state(w, it, 0);
        melee_gfx_joint(w, it, 0x485, MEK_ATTACH, 2, v3(0, 0, 0), 0.0F, 0.0F, 0);   // efSync_Spawn(0x485, gobj, grandchild)
    } else {
        SELF(it).x = MA(w, it, x2C) * m->facing;
        melee_item_set_lifetime(w, it, MA(w, it, x24));
        m->flags &= ~(u32)MIT_LIFE;
        melee_item_set_state(w, it, 1);
        melee_gfx_joint(w, it, 1156, MEK_ATTACH, 0, v3(0, 0, 0), 0.0F, 0.0F, 0);
    }
}

// ref: ftSs_SpecialS_8012A074 (accessory4_cb): throw flag b0 launches it from part 56, x34 ahead
static void missile_launch(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (!(h->throw_flags & 1)) return;   // ftCheckThrowB0
    h->throw_flags &= ~1u;
    FV(e)->x2238++;
    Vec3 p = part_point(w, e, PART_56, v3(0.0F, 0.0F, 0.0F));
    p.x += DA(w, e, x34) * FACING(e);
    missile_spawn(w, e, p, !(e->sm.id == SS_MS_SPECIALS || e->sm.id == SS_MS_SPECIALAIRS));
    h->cb_accessory4 = MCB_NONE;
}

// ref: ftSs_SpecialS_Enter / ftSs_SpecialAirS_Enter: a smash input (active_sticky.lstick.x < x28) fires the
// Super Missile
static void s_enter_common(World *w, Entity *e, s32 homing_ms, s32 smash_ms)
{
    change(w, e, (s32)IN(e)->sticky_lx < DA(w, e, x28) ? smash_ms : homing_ms);
    melee_anim_step(w, e);
    H(e)->throw_flags = 0;
    H(e)->cb_accessory4 = MCB_SS_MISSILE;
}
static void s_enter(World *w, Entity *e)
{
    GRV(e) /= DA(w, e, x2C);
    SELF(e).y = 0.0F;
    s_enter_common(w, e, SS_MS_SPECIALS, SS_MS_SPECIALSSMASH);
}
static void air_s_enter(World *w, Entity *e)
{
    SELF(e).x /= DA(w, e, x2C);
    s_enter_common(w, e, SS_MS_SPECIALAIRS, SS_MS_SPECIALAIRSSMASH);
}

static void s_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);
}
static void airs_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);
}
// ref: ftSs_SpecialAirS_Phys / SpecialAirSSmash_Phys
static void airs_phys(World *w, Entity *e)
{
    melee_fall_basic(w, e);
    melee_self_deaccel(e, DA(w, e, x30));
}
// ref: ftSs_SpecialS_Coll (ft_800827A0) / SpecialSSmash_Coll (ft_80082708): off the floor, Fall
static void s_coll(World *w, Entity *e)
{
    if (!on_ground_stop(w, e)) melee_fall_enter(w, e);
}
static void ssmash_coll(World *w, Entity *e)
{
    if (!on_ground_run_off(w, e)) melee_fall_enter(w, e);
}
static void airs_coll(World *w, Entity *e)
{
    if (air_landed(w, e)) melee_land_cb(w, e);   // ft_80082B1C
}

// --- the bomb (ref: itsamusbomb.c) ---------------------------------------------------------------------------

// itSamusBomb_ItemVars (Item.xDD4): x0 the explosion's first frame (the bomb jump test), the owner; then
// (ours) the move's start
typedef struct Bomb { s32 x0, owner; f32 prev_x, prev_y; } Bomb;
_Static_assert(sizeof(Bomb) <= sizeof(((MeleeItem *)0)->vars), "Bomb");
static Bomb *BO(Entity *it) { return (Bomb *)melee_item(it)->vars; }
#define BA(w, it, f) itSamusBombAttributes_##f(melee_item_special((w), (it)))

// ref: itsamusbomb.c:it_802B53CC: it explodes (state 3; the common explosion time; the bomb jump test next)
static void bomb_explode(World *w, Entity *it)
{
    melee_item(it)->anim_rate = 1.0F;   // x5D0_animFrameSpeed: the explosion's script steps at 1 (the blink's x8 gone)
    melee_item_set_state(w, it, 3);
    SELF(it) = v3(0.0F, 0.0F, 0.0F);   // it_80273454
    melee_gfx_at(w, it, 0x40C, it->posture.pos, 0.0F, 0.0F);   // it_80272B40: efSync_Spawn(0x40C, gobj, &pos), the fire burst
    melee_item(it)->flags &= ~(u32)MIT_LIFE;
    melee_item(it)->flags |= MIT_HIDDEN;   // it_8026BB44: the model's JOBJ_HIDDEN
    const u8 *c = data_ptr(world_data(w, SM_GAME_MELEE), world_assets(w)->game_words[SM_GAME_MELEE][MELEE_WORD_ITCO]);
    it->art.life = ItemCommonData_xF8(c);   // it_8027518C
    melee_item(it)->flags |= MIT_QUIET;     // (and xDCF.b2)
    BO(it)->x0 = 1;
}

// ref: itSamusBomb_UnkMotion_PreProcess: near its end it blinks faster (lb_8000BA0C: its animation's rate
// x8), then explodes
static bool bomb_anim(World *w, Entity *it)
{
    if (it->art.life <= BA(w, it, x4)) melee_item(it)->anim_rate = BA(w, it, x8);
    if (it->art.life <= 0.0F) bomb_explode(w, it);
    else it->art.life -= 1.0F;
    return false;
}

// ref: itSamusbomb_UnkMotion1_Phys (it_80272860)
static void bomb_fall_phys(World *w, Entity *it)
{
    const u8 *ia = item_attr(w, it);
    BO(it)->prev_x = it->posture.pos.x, BO(it)->prev_y = it->posture.pos.y;
    if (ia) item_gravity(it, ItemAttr_x10_fall_speed(ia), ItemAttr_x14_fall_speed_max(ia));
}
static void bomb_ground_phys(World *w, Entity *it)
{
    (void)w;
    BO(it)->prev_x = it->posture.pos.x, BO(it)->prev_y = it->posture.pos.y;
}
// ref: itSamusbomb_UnkMotion2_Phys: a knocked bomb's knockback speed (Item.x7C) held to xC (the item's
// knockback velocity isn't kept apart here: its whole velocity)
static void bomb_knocked_phys(World *w, Entity *it)
{
    BO(it)->prev_x = it->posture.pos.x, BO(it)->prev_y = it->posture.pos.y;
    Vec3 *v = &SELF(it);
    f32 cap = BA(w, it, xC);
    if (sm_sqrtf(v->x * v->x + v->y * v->y) > cap) {
        normalize_xy(v);
        v->x *= cap;
        v->y *= cap;
    }
}

// ref: itSamusbomb_UnkMotion1_Coll -> itgroundcoll.c:it_8026E248: a surface bounces it (it_80276FC4:
// it_8027781C mirrored off it at ItemAttr.x58 of its speed, it_80275640 its damage at x58 too); on a floor
// it lands when slow enough (it_8026DC24: both speeds within x5c, or no bounce), then lies there (state 0)
static bool bomb_air_coll(World *w, Entity *it)
{
    Bomb *b = BO(it);
    Vec2 fn = { 0.0F, 1.0F };
    u32 env = item_env(w, it, (Vec2){ b->prev_x, b->prev_y }, &fn);
    if (!(env & 0xF)) return false;
    const u8 *ia = item_attr(w, it);
    f32 x58 = ia ? ItemAttr_x58(ia) : 0.0F;
    Vec3 *v = &SELF(it);
    f32 speed = sm_sqrtf(v->x * v->x + v->y * v->y + v->z * v->z);
    Vec3 sum = v3(0.0F, 0.0F, 0.0F);
    bool hit = false;
    const struct { u32 bit; Vec2 n; } surf[4] = {
        { ENV_LWALL, { -1.0F, 0.0F } }, { ENV_RWALL, { 1.0F, 0.0F } }, { ENV_CEIL, { 0.0F, -1.0F } }, { ENV_FLOOR, { fn.x, fn.y } } };
    for (int k = 0; k < 4; k++) {
        if (!(env & surf[k].bit) || !(v->x * surf[k].n.x + v->y * surf[k].n.y < 0.0F)) continue;
        f32 d = 2.0F * (v->x * surf[k].n.x + v->y * surf[k].n.y);   // lbVector_Mirror
        sum.x += v->x - d * surf[k].n.x;
        sum.y += v->y - d * surf[k].n.y;
        hit = true;
    }
    if (hit) {
        if (sm_sqrtf(sum.x * sum.x + sum.y * sum.y + sum.z * sum.z) < 0.01F) sum.x = v->x, sum.y = -1.0F * v->y;
        normalize_xy(&sum);
        speed *= x58;
        v->x = sum.x * speed;
        v->y = sum.y * speed;
        melee_item_scale_damage(w, it, x58);   // it_80276D9C -> it_80275640
    }
    if (!(env & ENV_FLOOR)) return false;
    // it_8026DE98 (no throws: it stays), it_8026DC24, it_8026DD5C
    MeleeItem *m = melee_item(it);
    m->lands++;
    if (m->lands <= 1) melee_item_restore_ecb(it);   // it_80275DFC (it_8026DC24: the first landing)
    if (sm_absf(v->x) <= 0.00001F) v->x = 0.0F;
    if (sm_absf(v->y) <= 0.00001F) v->y = 0.0F;
    f32 x5c = ia ? ItemAttr_x5c(ia) : 0.0F;
    if (!((sm_absf(v->x) <= x5c && sm_absf(v->y) <= x5c) || x58 == 0.0F)) return false;
    *v = v3(0.0F, 0.0F, 0.0F);   // itResetVelocity
    m->lands = 0;
    it->situation = SM_GROUND;   // it_802762B0
    item_state_keep(it, 0);      // it_802B4C10: Item_80268E5C(gobj, 0, 0x11)
    return false;
}

// ref: itSamusbomb_UnkMotion2_Coll (it_8026E8C4): a knocked bomb on the ground; off its floor it falls
static bool bomb_ground_coll(World *w, Entity *it)
{
    (void)w, (void)it;   // mpColl_8004B108: it lies still on Melee's static floors
    return false;
}

// ref: itSamusBomb_Logic50_DmgDealt / Clanked / HitShield
static bool bomb_hit(World *w, Entity *it)
{
    if (melee_item(it)->msid != 3) bomb_explode(w, it);
    return false;
}
// ref: itSamusBomb_Logic50_ShieldBounced (itColl_BounceOffShield)
static bool bomb_shield_bounced(World *w, Entity *it)
{
    (void)w;
    Vec3 *v = &SELF(it);
    Vec3 n = melee_item(it)->shield_normal;
    f32 d = 2.0F * (v->x * n.x + v->y * n.y + v->z * n.z);
    v->x -= d * n.x, v->y -= d * n.y, v->z -= d * n.z;
    return false;
}
// ref: it_2725_Logic50_Reflected
static bool bomb_reflected(World *w, Entity *it)
{
    (void)w;
    MeleeItem *m = melee_item(it);
    SELF(it).x = -SELF(it).x * it->art.speed_mul;
    SELF(it).y = -SELF(it).y * it->art.speed_mul;
    m->facing = -m->facing;
    it->posture.facing = m->facing < 0.0F ? -1 : 1;
    it->art.life = m->halflife;
    if (SELF(it).y < 0.0F) SELF(it).y = -SELF(it).y * it->art.speed_mul;
    BO(it)->owner = 0;
    return false;
}

static void bomb_jump(World *w, Entity *e, f32 bomb_x, f32 size);

// ref: itsamusbomb.c:it_802B5478 (on_accessory): the explosion's first frame catches its owner's hurt
// capsules (ftSs_Init_80128A1C: hitbox 0 against each, lbColl_80008248) and bomb-jumps her
static void bomb_accessory(World *w, Entity *it)
{
    Bomb *b = BO(it);
    if (melee_item(it)->msid != 3 || !b->x0) return;
    b->x0 = 0;
    Entity *o = fighter_ref(w, b->owner);
    if (!o) return;
    const Hitbox *hb = &it->hit.hb[0];
    if (hb->state == SM_HB_OFF) return;
    MeleeItem *m = melee_item(it);
    Vec3 hp = melee_item_point(it, hb->offset);   // the hitbox where it is now (it_8027137C runs after)
    f32 hr = hb->radius * m->scale.x;
    bool caught = false;
    for (u32 i = 0; i < o->hit.body.nhurt && i < SM_HURTBOXES && !caught; i++) {
        melee_hurt_touch(w, o, i);
        const Hurtbox *hu = &o->hit.hurt[i];
        MeleeMtx mtx;
        melee_joint_mtx(w, o, hu->bone, &mtx);
        f32 overlap;
        caught = melee_test_capsule(hp, hp, hr, hu->a, hu->b, hu->radius, &mtx, 3.0F, &overlap);
    }
    if (caught) bomb_jump(w, o, it->posture.pos.x, hb->radius);
}

static const MeleeItemState kBombStates[] = {
    { bomb_anim, bomb_ground_phys, NULL },          // 0 lying (it_8026D62C: it stays on its floor)
    { bomb_anim, bomb_fall_phys, bomb_air_coll },   // 1 falling
    { bomb_anim, bomb_knocked_phys, bomb_ground_coll },
    { explode_anim, NULL, NULL },                   // 3 the explosion
};
static const s8 kBombDescs[] = { 0, 0, 0, 1 };   // it_803F7220's anim_ids
static const MeleeItemDef kBomb = {
    .kind = IT_SAMUS_BOMB, .anim_frames = 1, .name = "samus_bomb", .states = kBombStates, .nstates = 4, .descs = kBombDescs,
    .load_states = 2, .draw_anim = true, .dmg_dealt = bomb_hit, .clanked = bomb_hit, .hit_shield = bomb_hit,
    .shield_bounced = bomb_shield_bounced, .reflected = bomb_reflected, .accessory = bomb_accessory,
    .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_SHIELDABLE,
};

// ref: itsamusbomb.c:it_802B4AC8 / it_802B4BA0: it hops up (ItemAttr.x18) and falls (state 1)
static void bomb_spawn(World *w, Entity *e, Vec3 pos)
{
    pos.z = 0.0F;   // Item_InitSpawnPositionFromParent
    MeleeItemSpawn sp = { IT_SAMUS_BOMB, e, pos, FACING(e), -1, false };
    Entity *it = melee_item_spawn(w, &sp);
    if (!it) return;
    const u8 *ia = item_attr(w, it);
    SELF(it).y = ia ? ItemAttr_x18(ia) : 0.0F;
    BO(it)->x0 = 0;
    BO(it)->owner = ref_of(w, e);
    BO(it)->prev_x = pos.x, BO(it)->prev_y = pos.y;
    melee_item_set_lifetime(w, it, BA(w, it, x0));
    melee_item(it)->flags &= ~(u32)MIT_LIFE;   // it_8026B3A8
    melee_item_set_state(w, it, 1);
}

// ref: ftSs_SpecialLw_8012ADF0 (accessory4_cb): throw flag b0 drops a bomb at TopN + x74
static void bomb_drop(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (!(h->throw_flags & 1)) return;   // ftCheckThrowB0
    h->throw_flags &= ~1u;
    Vec3 p = part_point(w, e, PART_TOPN, v3(0.0F, 0.0F, 0.0F));
    p.x += DA(w, e, x74_vec_x) * FACING(e);
    p.y += DA(w, e, x74_vec_y);
    p.z += DA(w, e, x74_vec_z);
    bomb_spawn(w, e, p);
    h->cb_accessory4 = MCB_NONE;
}

// --- the bomb jump (ref: ftsamus.c:ftSs_Init_80128944 / 80128AC8 / 80128B1C; ftsamusspeciallw0.c) ------------

// The states a bomb jump may start from: Fighter.x2070's x2071 nibble 0, 2, 3 or 4, and x2073 == 0x14 or no
// x2071_b5 (ftSs_Init_80128944); and not invincible (ftColl_8007B868)
static bool bomb_jump_allowed(World *w, Entity *e)
{
    const HitBody *b = &e->hit.body;
    if (b->state != SM_HURT_NORMAL || b->timed != SM_HURT_NORMAL) return false;
    u32 x = melee_ms_x2070(w, e);
    u32 nib = (x >> 20) & 0xF;
    if (!(nib == 0 || nib == 2 || nib == 3 || nib == 4)) return false;
    return (x & 0xFF) == 0x14 || !((x >> 18) & 1);
}

// ref: ftSs_SpecialLw_8012AEBC: the ball's one hurt capsule (on XRotN, scale 3) / 8012AF38: all back
static void ball_hurt_on(Entity *e)
{
    melee_hurt_set_all(e, 2);   // ftColl_8007B0C0(HurtCapsule_Intangible)
    melee_hurt_init_bare(e, 0, PART_XROTN, 1, false, 3.0F);   // HurtHeight_Mid
}
static void ball_hurt_off(Entity *e) { melee_hurt_set_all(e, 0); }

static void bomb_jump(World *w, Entity *e, f32 bomb_x, f32 size)
{
    if (melee_char(w, e)->base.kind != MELEE_FT_SAMUS || !bomb_jump_allowed(w, e)) return;
    // ftSs_Init_80128AC8: the angle from her offset to the bomb
    f32 value = (e->posture.pos.x - bomb_x) / size;
    if (value >= 1.0F) value = 1.0F;
    if (value <= -1.0F) value = -1.0F;
    f32 angle = (-DA(w, e, x4) * value) + 1.5707963705062866F;
    // x5F4_arr[0].idx == 2 (her ball model shown): the down-B states (divergence melee.samus.bomb-jump-model)
    s32 ms = e->sm.id;
    bool ball = ms == SS_MS_SPECIALLW || ms == SS_MS_SPECIALAIRLW || ms == SS_MS_SPECIALLWBOMB || ms == SS_MS_SPECIALAIRLWBOMB;
    f32 start = ball ? DA(w, e, x0) : 0.0F;
    // ftSs_Init_80128B1C
    melee_take_dmg_cb(w, e);   // ftCommon_8007DB58
    SELF(e).x = DA(w, e, x8) * melee_cosf(angle);
    SELF(e).y = DA(w, e, x8) * melee_sinf(angle);
    f32 max = ATTR(w, e, air_drift_max) * DA(w, e, x10);
    if (SELF(e).x < -max) SELF(e).x = -max;
    else if (SELF(e).x > max) SELF(e).x = max;
    CMD_VAR(e, 0) = 0, CMD_VAR(e, 1) = 0;
    MV_I(e, MV_BALL) = 0;
    if (e->situation == SM_GROUND) melee_to_air(e);   // ftCommon_8007D5D4
    melee_change_motion(w, e, SS_MS_SPECIALAIRLW, MF_NONE, start, 1.0F, 0.0F);
    melee_anim_step(w, e);
}

// ref: ftSs_SpecialLw_Anim / ftSs_SpecialAirLw_Anim (the ball's hurt capsule on cmd var 0)
static void ball_hurt_update(Entity *e)
{
    if (CMD_VAR(e, 0) && !MV_I(e, MV_BALL)) {
        ball_hurt_on(e);
        MV_I(e, MV_BALL) = 1;
    }
    if (!CMD_VAR(e, 0) && MV_I(e, MV_BALL)) {
        ball_hurt_off(e);
        MV_I(e, MV_BALL) = 0;
    }
}
static void lwjump_anim(World *w, Entity *e)
{
    ball_hurt_update(e);
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);
}
static void airlwjump_anim(World *w, Entity *e)
{
    ball_hurt_update(e);
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);
}

// ref: ftSs_SpecialLw_IASA
static void lwjump_iasa(World *w, Entity *e)
{
    if (CMD_VAR(e, 1) && LSY(e) < DA(w, e, x14)) {
        CMD_VAR(e, 1) = 0;
        melee_squatwait_from_attack(w, e);   // ftCo_800D638C
        return;
    }
    if (melee_gate_special_s(w, e) || melee_gate_special_hi(w, e) || melee_gate_special_n(w, e) ||
        melee_gate_special_lw(w, e) || melee_gate_catch(w, e) || melee_gate_attack_s4(w, e) ||
        melee_gate_attack_hi4(w, e) || melee_gate_attack_lw4(w, e) || melee_gate_attack_s3(w, e) ||
        melee_gate_attack_hi3(w, e) || melee_gate_attack_lw3(w, e) || melee_gate_attack1(w, e))
        return;
    melee_gate_escape(w, e);   // ftCo_80099794
}

// ref: ftcommon.c:ftCommon_CalcGroundAccel_AccelToLStickX (ftCommon_CalcGroundAccel_AccelToVel)
static void ground_accel_to_lstick(Entity *e, f32 accel_max, f32 target_max)
{
    f32 lsx = LSX(e), accel = 0.0F, target = 0.0F;
    if (sm_absf(lsx) >= 0.0F) {
        accel = lsx * accel_max;
        target = lsx * target_max;
    }
    f32 gv = GRV(e);
    if (target == 0.0F) {
        accel = -gv;
    } else if (!(gv * accel < 0.0F)) {
        if (accel > 0.0F) {
            if (gv + accel > target) accel = target - gv;
        } else if (gv + accel < target) {
            accel = target - gv;
        }
    }
    GACC1(e) = accel;
}

// ref: ftSs_SpecialLw_Phys: the rolling ball follows the stick (walk speeds at xC)
static void lwjump_phys(World *w, Entity *e)
{
    if (CMD_VAR(e, 0)) {
        f32 m = DA(w, e, xC);
        ground_accel_to_lstick(e, ATTR(w, e, walk_accel_mul) * m, ATTR(w, e, walk_max_vel) * m);
        melee_self_from_ground(w, e);
    } else {
        melee_phys_ground_friction(w, e);
    }
}

// ref: ftcommon.c:ftCommon_CalcSelfAccel_DriftSimple
static void drift_simple(World *w, Entity *e, f32 accel_max, f32 target_max, f32 friction)
{
    f32 accel = 0.0F, target = 0.0F;
    if (sm_absf(LSX(e)) >= 0.0F) {
        accel = LSX(e) * accel_max;
        target = LSX(e) * target_max;
    }
    melee_self_accel_to_vel(w, e, SELF(e).x, accel, target, friction);
}

// ref: ftSs_SpecialAirLw_Phys
static void airlwjump_phys(World *w, Entity *e)
{
    melee_fall_basic(w, e);
    drift_simple(w, e, ATTR(w, e, ground_to_air_jump_momentum_multiplier) * DA(w, e, x10),
                 ATTR(w, e, jump_h_max_velocity) * DA(w, e, x10), ATTR(w, e, aerial_friction));
}

static Diamond ball_box(const World *w, const Entity *e)
{
    const u8 *a = melee_special_attr(w, e);
    Diamond d = { ftSs_DatAttrs_height_attributes_top(a), ftSs_DatAttrs_height_attributes_bottom(a),
                  ftSs_DatAttrs_height_attributes_left_y(a), ftSs_DatAttrs_height_attributes_left_x(a),
                  ftSs_DatAttrs_height_attributes_right_x(a) };
    return d;
}

// ref: ftSs_SpecialLw_Coll / ftSs_SpecialAirLw_Coll (the ball's own box while cmd var 0 is up) with
// ftSs_SpecialLw_80129048 / 801290A4
static void lwjump_coll(World *w, Entity *e)
{
    Diamond box = ball_box(w, e);
    bool on = CMD_VAR(e, 0) ? melee_env_ground_box(w, e, MELEE_GROUND_RUN_OFF, &box) : on_ground_stop(w, e);
    if (on) return;
    melee_to_air(e);   // ftCommon_8007D5D4
    melee_change_motion(w, e, SS_MS_SPECIALAIRLW, MF_SKIP_MODEL, X(e)->anim_frame, X(e)->anim_rate, 0.0F);
}
static void airlwjump_coll(World *w, Entity *e)
{
    Diamond box = ball_box(w, e);
    bool landed = CMD_VAR(e, 0) ? melee_env_air_box(w, e, 0, true, &box) : air_landed(w, e);
    if (!landed) return;
    melee_land_from_air(w, e);   // ftCommon_8007D7FC
    melee_change_motion(w, e, SS_MS_SPECIALLW, MF_SKIP_MODEL, X(e)->anim_frame, X(e)->anim_rate, 0.0F);
}

// --- down B (ref: ftsamusspeciallw1.c) ----------------------------------------------------------------------

// ref: ftSamus_SpecialLw_StartAction_inner
static void lw_start(World *w, Entity *e)
{
    CMD_VAR(e, 2) = 0, CMD_VAR(e, 1) = 0, CMD_VAR(e, 0) = 0;
    H(e)->throw_flags = 0;
    MV_I(e, MV_BALL) = 0;
    if (X(e)->anim_frame == 3.0F) CMD_VAR(e, 1) = 1;
    H(e)->cb_accessory4 = MCB_SS_BOMB;
    (void)w;
}

// ref: ftSs_SpecialLw_8012B5F0: the hop into the air (x54)
static void lw_hop(World *w, Entity *e)
{
    SELF(e).y = DA(w, e, x54);
    melee_ground_to_air(w, e, SS_MS_SPECIALAIRLWBOMB, MF_LW_COLL);
    H(e)->cb_accessory4 = MCB_SS_BOMB;
}

// ref: ftSs_SpecialLw_Enter (from SquatWait the hop comes at once)
static void lw_enter(World *w, Entity *e)
{
    GRV(e) *= DA(w, e, x6C);
    if (e->sm.id == MS_SQUATWAIT) {
        melee_change_motion(w, e, SS_MS_SPECIALLWBOMB, MF_NONE, 3.0F, 1.0F, 0.0F);
        lw_start(w, e);
        CMD_VAR(e, 1) = 2;
        lw_hop(w, e);
        return;
    }
    change(w, e, SS_MS_SPECIALLWBOMB);
    melee_anim_step(w, e);
    lw_start(w, e);
}

// ref: ftSs_SpecialAirLw_Enter
static void air_lw_enter(World *w, Entity *e)
{
    SELF(e).x *= DA(w, e, x70);
    SELF(e).y = DA(w, e, x58);
    change(w, e, SS_MS_SPECIALAIRLWBOMB);
    melee_anim_step(w, e);
    lw_start(w, e);
}

// ref: ftSs_SpecialLwBomb_Anim / ftSs_SpecialAirLwBomb_Anim (checkStateVar1)
static void lwbomb_anim(World *w, Entity *e)
{
    if (CMD_VAR(e, 1) == 1) {
        CMD_VAR(e, 1) = 2;
        lw_hop(w, e);
        return;
    }
    ball_hurt_update(e);
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);
}
static void airlwbomb_anim(World *w, Entity *e)
{
    ball_hurt_update(e);
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);
}

// ref: ftSs_SpecialLwBomb_IASA
static void lwbomb_iasa(World *w, Entity *e)
{
    if (CMD_VAR(e, 2) && LSY(e) < DA(w, e, x80)) {
        CMD_VAR(e, 2) = 0;
        melee_squatwait_from_attack(w, e);
    }
}

// ref: ftSs_SpecialLwBomb_Phys
static void lwbomb_phys(World *w, Entity *e)
{
    if (CMD_VAR(e, 0)) {
        ground_accel_to_lstick(e, ATTR(w, e, walk_accel_mul) * DA(w, e, x64), ATTR(w, e, walk_max_vel) * DA(w, e, x5C));
        melee_self_from_ground(w, e);
    } else {
        melee_phys_ground_friction(w, e);
    }
}

// ref: ftSs_SpecialAirLwBomb_Phys (ftCommon_CalcSelfAccel_DriftSimple_NoFriction)
static void airlwbomb_phys(World *w, Entity *e)
{
    melee_fall_basic(w, e);
    f32 accel = 0.0F, target = 0.0F;
    if (sm_absf(LSX(e)) >= 0.0F) {
        accel = LSX(e) * (ATTR(w, e, air_drift_stick_mul) * DA(w, e, x68));
        target = LSX(e) * (ATTR(w, e, air_drift_max) * DA(w, e, x60));
    }
    // ftCommon_CalcSelfAccel_AccelToVel
    f32 vx = SELF(e).x;
    if (target == 0.0F) {
        accel = -vx;
    } else if (!(vx * accel < 0.0F)) {
        if (accel > 0.0F) {
            if (vx + accel > target) accel = target - vx;
        } else if (vx + accel < target) {
            accel = target - vx;
        }
    }
    SACC(e).x = accel;
}

// ref: ftSs_SpecialLwBomb_Coll / ftSs_SpecialAirLwBomb_Coll with ftSs_SpecialLw_8012B570 / 8012B668
static void lw_switch_cbs(Entity *e)
{
    CMD_VAR(e, 1) = 2;
    MV_I(e, MV_BALL) = 0;
    H(e)->cb_accessory4 = MCB_SS_BOMB;
}
static void lwbomb_coll(World *w, Entity *e)
{
    Diamond box = ball_box(w, e);
    bool on = CMD_VAR(e, 0) ? melee_env_ground_box(w, e, MELEE_GROUND_RUN_OFF, &box) : on_ground_stop(w, e);
    if (on) return;
    melee_ground_to_air(w, e, SS_MS_SPECIALAIRLWBOMB, MF_LW_COLL);
    lw_switch_cbs(e);
}
static void airlwbomb_coll(World *w, Entity *e)
{
    Diamond box = ball_box(w, e);
    bool landed = CMD_VAR(e, 0) ? melee_env_air_box(w, e, 0, true, &box) : air_landed(w, e);
    if (!landed) return;
    melee_air_to_ground(w, e, SS_MS_SPECIALLWBOMB, MF_LW_COLL);
    lw_switch_cbs(e);
}

// --- up B: the Screw Attack (ref: ftsamusspecialhi.c) -------------------------------------------------------------
// The rise is the animation's TransN (ft_800851C0 sets self_vel.y from it); the script's cmd_vars[0] takes her off the
// ground (the ground state goes on in the air) with x38 forward; mv.unk5.x0 / cmd_vars[1] allow one turn of the facing.

// ref: ftSs_SpecialHi_Enter / ftSs_SpecialAirHi_Enter: efSync_Spawn(1154, gobj, parts[FtPart_YRotN].joint), the Screw Attack's
// glow and sparks; it ends with the state (efLib_DestroyAll in the end and landing paths, the motion change otherwise)
static void screw_effect(World *w, Entity *e)
{
    enum { PART_YROTN = 3 };
    melee_gfx_joint(w, e, 1154, MEK_ATTACH, PART_YROTN, v3(0.0F, 0.0F, 0.0F), 0.0F, 0.0F, MEF_DESTROY_ON_CHANGE);
}

// ref: ftSs_SpecialHi_Enter
static void hi_enter(World *w, Entity *e)
{
    change(w, e, SS_MS_SPECIALHI);
    set_dmg_cbs(e);
    melee_land_from_air(w, e);   // ftCommon_8007D7FC
    clear_cmd_vars(e);
    MV_I(e, 0) = 0;
    melee_anim_step(w, e);       // ftAnim_8006EBA4
    screw_effect(w, e);
}

// ref: ftSs_SpecialAirHi_Enter
static void air_hi_enter(World *w, Entity *e)
{
    change(w, e, SS_MS_SPECIALAIRHI);
    set_dmg_cbs(e);
    melee_to_air_all_jumps(w, e);   // ftCommon_8007D60C
    clear_cmd_vars(e);
    MV_I(e, 0) = 0;
    SELF(e).y = DA(w, e, x44);
    f32 max = DA(w, e, x40);
    if (SELF(e).x < -max) SELF(e).x = -max;   // ftCommon_ClampSelfVelX
    else if (SELF(e).x > max) SELF(e).x = max;
    melee_anim_step(w, e);
    screw_effect(w, e);
}

// ref: ftSs_SpecialHi_Anim / ftSs_SpecialAirHi_Anim: the end is the helpless fall (a plain fall without a landing lag)
static void hi_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    melee_to_air_all_jumps(w, e);   // ftCommon_8007D60C
    if (DA(w, e, x50) == 0.0F) melee_fall_enter(w, e);
    else melee_fallspecial_enter(w, e, 1, 1, false, DA(w, e, x48), DA(w, e, x50));
}

// ref: ftSs_SpecialHi_IASA / ftSs_SpecialAirHi_IASA: the stick past x4C against the facing turns her, once
static void hi_iasa(World *w, Entity *e)
{
    if (CMD_VAR(e, 1) || MV_I(e, 0)) return;
    f32 lx = LSX(e);
    if (sm_absf(lx) > DA(w, e, x4C) && ((e->posture.facing == 1 && lx < 0.0F) || (e->posture.facing == -1 && lx > 0.0F))) {
        CMD_VAR(e, 1) = 1;
        MV_I(e, 0) = 1;
        melee_update_facing(e);
        e->pose.bone[0].r[1] = (f32)(MELEE_PI_2 * (f64)e->posture.facing);   // ftPartSetRotY(fp, 0, M_PI_2 * facing)
    }
}

// ref: ftSs_SpecialHi_Phys: cmd_vars[0] lifts her off the floor with x38 forward; then the rise is TransN's
static void hi_phys(World *w, Entity *e)
{
    if (CMD_VAR(e, 0)) {
        melee_to_air_all_jumps(w, e);   // ftCommon_8007D60C
        CMD_VAR(e, 0) = 0;
        SELF(e).x = DA(w, e, x38) * FACING(e);
    }
    if (e->situation == SM_AIR) {
        SELF(e).y = X(e)->transn_off.y;   // ft_800851C0
        drift_simple(w, e, DA(w, e, x3C), DA(w, e, x40), ATTR(w, e, aerial_friction));
        melee_drift(w, e);
        return;
    }
    f32 friction = ATTR(w, e, ground_friction);   // ft_80084F3C
    if (sm_absf(GRV(e)) > ATTR(w, e, walk_max_vel)) friction *= CD(w, friction_when_above_walk_speed);
    melee_gr_deaccel(e, friction);
    melee_self_from_ground(w, e);
}

// ref: ftSs_SpecialAirHi_Phys
static void air_hi_phys(World *w, Entity *e)
{
    melee_phys_air(w, e);   // ft_80084DB0
    drift_simple(w, e, DA(w, e, x3C), DA(w, e, x40), ATTR(w, e, aerial_friction));
}

// ref: ftSs_SpecialHi_Coll / ftSs_SpecialAirHi_Coll: while rising only the floor; once falling the landing (with the
// special's lag) or a ledge
static void hi_coll(World *w, Entity *e)
{
    if (e->situation != SM_AIR) {
        if (!on_ground_stop(w, e)) melee_fall_enter(w, e);   // ft_80084104
        return;
    }
    if (SELF(e).y >= 0.0F) {
        air_landed(w, e);   // ft_80081D0C
        return;
    }
    u32 flags = MELEE_AIR_PLATFORM_CB | (X(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE);   // ft_CheckGroundAndLedge
    if (melee_env_air(w, e, flags, melee_land_platforms(w, e)))
        melee_landingfallspecial_enter(w, e, false, DA(w, e, x50));
    else
        melee_cliff_catch(w, e);
}

// --- the row --------------------------------------------------------------------------------------------------

// ftSs_Init_OnLoad registers x48_items[0..3]: the bomb, the Charge Shot, the missile, the grapple beam (her grab and
// Z-air: melee_ft_samus_grapple.c)
static const MeleeItemDef *const kSamusItems[] = { &kBomb, &kCharge, &kMissile, &kMeleeSamusGBeam };

static void on_death(World *w, Entity *e)   // ftSs_Init_OnDeath
{
    (void)w;
    FV(e)->x222C = 0;
    FV(e)->x2230 = 0;
    FV(e)->x2238 = 0;
    FV(e)->x223C = 0;
    FV(e)->used_tether = 0;
}

static void callback(World *w, Entity *e, u32 id, Entity *other)
{
    (void)other;
    switch (id) {
    case MCB_SS_TAKE_DMG: take_dmg(w, e); break;
    case MCB_SS_MISSILE: missile_launch(w, e); break;
    case MCB_SS_BOMB: bomb_drop(w, e); break;
    default: break;
    }
}

#define ST(ms, name, mv, anim_, iasa_, phys_, coll_) [(ms) - MS_COUNT] = { { name, ms, -1, anim_, iasa_, phys_, coll_ }, SS_SM(ms), mv }
static const MeleeStateDef kStates[SS_MS_SELFCOUNT] = {
    ST(SS_MS_SPECIALLW, "SpecialLw", MOVE_DEFAULT, lwjump_anim, lwjump_iasa, lwjump_phys, lwjump_coll),
    ST(SS_MS_SPECIALAIRLW, "SpecialAirLw", MOVE_DEFAULT, airlwjump_anim, melee_fall_interrupt, airlwjump_phys, airlwjump_coll),
    ST(SS_MS_SPECIALNSTART, "SpecialNStart", MOVE_SPECIALN, nstart_anim, NULL, melee_phys_ground_friction, nstart_coll),
    ST(SS_MS_SPECIALNHOLD, "SpecialNHold", MOVE_SPECIALN, nhold_anim, nhold_iasa, melee_phys_ground_friction, nhold_coll),
    ST(SS_MS_SPECIALNCANCEL, "SpecialNCancel", MOVE_SPECIALN, ncancel_anim, NULL, melee_phys_ground_friction, n_coll),
    ST(SS_MS_SPECIALN, "SpecialN", MOVE_SPECIALN, n_anim, NULL, melee_phys_ground_friction, n_coll),
    ST(SS_MS_SPECIALAIRNSTART, "SpecialAirNStart", MOVE_SPECIALN, airnstart_anim, NULL, melee_phys_air_hitstun, airnstart_coll),
    ST(SS_MS_SPECIALAIRN, "SpecialAirN", MOVE_SPECIALN, airn_anim, NULL, melee_phys_air_hitstun, airn_coll),
    ST(SS_MS_SPECIALS, "SpecialS", MOVE_SPECIALS, s_anim, NULL, melee_phys_ground_friction, s_coll),
    ST(SS_MS_SPECIALSSMASH, "SpecialSSmash", MOVE_SPECIALS, s_anim, NULL, melee_phys_ground_friction, ssmash_coll),
    ST(SS_MS_SPECIALAIRS, "SpecialAirS", MOVE_SPECIALS, airs_anim, NULL, airs_phys, airs_coll),
    ST(SS_MS_SPECIALAIRSSMASH, "SpecialAirSSmash", MOVE_SPECIALS, airs_anim, NULL, airs_phys, airs_coll),
    ST(SS_MS_SPECIALLWBOMB, "SpecialLwBomb", MOVE_SPECIALLW, lwbomb_anim, lwbomb_iasa, lwbomb_phys, lwbomb_coll),
    ST(SS_MS_SPECIALAIRLWBOMB, "SpecialAirLwBomb", MOVE_SPECIALLW, airlwbomb_anim, NULL, airlwbomb_phys, airlwbomb_coll),
    ST(SS_MS_SPECIALHI, "SpecialHi", MOVE_SPECIALHI, hi_anim, hi_iasa, hi_phys, hi_coll),
    ST(SS_MS_SPECIALAIRHI, "SpecialAirHi", MOVE_SPECIALHI, hi_anim, hi_iasa, air_hi_phys, hi_coll),
    ST(SS_MS_AIRCATCH, "AirCatch", MOVE_DEFAULT, melee_ss_aircatch_anim, NULL, melee_ss_aircatch_phys, melee_ss_aircatch_coll),
    ST(SS_MS_AIRCATCHHIT, "AirCatchHit", MOVE_DEFAULT, NULL, NULL, melee_ss_aircatchhit_phys, melee_ss_aircatchhit_coll),
};
#undef ST

// --- Kirby's Samus copy (ref: ftKirby/ftkirbyspecialsamus.c) -------------------------------------------------------
#define KB_SS_ST(id, sm, name, anim_, iasa_, phys_, coll_) { { name, id, -1, anim_, iasa_, phys_, coll_ }, sm, 33 }
const MeleeStateDef kMeleeKbSamusStates[6] = {
    KB_SS_ST(407, 346, "SsSpecialNStart", nstart_anim, NULL, melee_phys_ground_friction, nstart_coll),
    KB_SS_ST(408, 347, "SsSpecialNHold", nhold_anim, nhold_iasa, melee_phys_ground_friction, nhold_coll),
    KB_SS_ST(409, 348, "SsSpecialNCancel", ncancel_anim, NULL, melee_phys_ground_friction, n_coll),
    KB_SS_ST(410, 349, "SsSpecialN", n_anim, NULL, melee_phys_ground_friction, n_coll),
    KB_SS_ST(411, 350, "SsSpecialAirNStart", airnstart_anim, NULL, melee_phys_air_hitstun, airnstart_coll),
    KB_SS_ST(412, 351, "SsSpecialAirN", airn_anim, NULL, melee_phys_air_hitstun, airn_coll),
};
#undef KB_SS_ST
void melee_kb_samus_enter(World *w, Entity *e) { n_enter(w, e); }
void melee_kb_samus_enter_air(World *w, Entity *e) { air_n_enter(w, e); }
// ftKb_Init_803C9CC8 on / off: the hat's variables afresh (u.kb.xA4, xA8, xAC), and the shot in hand with the ability (800FCD60)
void melee_kb_samus_gain(World *w, Entity *e)
{
    (void)w;
    melee_kb_vars(e)->ss_item = melee_kb_vars(e)->ss_charge = 0;
}
void melee_kb_samus_lose(World *w, Entity *e)
{
    charge_drop(w, e);
    *level(w, e) = 0;
}
void melee_kb_samus_callback(World *w, Entity *e, u32 id, Entity *other)
{
    (void)other;
    if (id == MCB_SS_TAKE_DMG) take_dmg(w, e);
}

const MeleeSpecials kMeleeSpecialsSamus = {
    .special_n = n_enter,
    .special_air_n = air_n_enter,
    .special_s = s_enter,
    .special_air_s = air_s_enter,
    .special_lw = lw_enter,
    .special_air_lw = air_lw_enter,
    .special_hi = hi_enter,
    .special_air_hi = air_hi_enter,
    .states = kStates,
    .nstates = SS_MS_SELFCOUNT,
    .on_death = on_death,
    .callback = callback,
    .items = kSamusItems,
    .nitems = SM_ARRAY_COUNT(kSamusItems),
    .accessory2 = melee_ss_accessory,
    .catch_anim = melee_ss_catch_anim,
    .catch_pull = melee_ss_catch_pull,
    .catch_pull_done = melee_ss_pull_done,
    .virtual_joint = melee_ss_virtual_joint,
    .air_gate = melee_ss_gate_aircatch,
    .on_ground_motion = melee_ss_ground_motion,
};
