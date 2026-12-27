// melee_gr_cn_items.c — the items Corneria's stage makes: the Great Fox's laser (itgreatfoxlaser.c) and the Arwings' (itarwinglaser.c).
// Their articles are the stage file's own (itemdata, imported with the stage: melee_ground_article). No fighter is behind them; the
// stage's cannons (melee_ground.c:cn_cannons) and the Arwings spawn them.
//
// The Great Fox's laser hangs on the ship for the first frames of its model's animation (the beam's joint grows out of the cannon),
// following the ship's root through the offset it was fired from; once the animation ends it flies on along X at its article's speed.
// Its hitbox sits on the model's last joint, which the animation moves (and scales) out along the beam.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "melee_anim.h"
#include "melee_effect.h"
#include "melee_game.h"
#include "melee_ground.h"
#include "melee_item.h"
#include "melee_math.h"
#include "melee_skel.h"
#include "melee_sound.h"
#include "sm_data.h"

#define IV(it) (melee_item(it)->vars)
static Vec3 *iv_off(Entity *it) { return (Vec3 *)&IV(it)[0]; }            // itGreatFoxLaser_ItemVars.x28: where on the ship it was fired
static s32 *iv_type(Entity *it) { return (s32 *)&IV(it)[12]; }            // x38: 0 the heavy shot, 1 the light
static s32 *iv_timer(Entity *it) { return (s32 *)&IV(it)[16]; }           // x36: frames left
static s32 *iv_flip(Entity *it) { return (s32 *)&IV(it)[20]; }            // x34: reflected, to turn round

const char *melee_gr_item_name(s32 kind) { return kind == IT_GREATFOX_LASER ? "greatfox_laser" : kind == IT_ARWING_LASER ? "arwing_laser" : "stage"; }

// --- the model's joints under the item's animation -----------------------------------------------------------------------

#define MAXJ 8

// The animation's tracks of the AnimJoint `aj` at `frame` laid over `p` (HSD_AnimJoint: child +0, next +4, AObjDesc +8; AObjDesc: flags,
// end frame, FObjDescs, obj id; the types are jobj.c's TRAX.. SCAZ).
static void anim_pose(const DataArena *a, DataAddr aj, f32 frame, BonePose *p)
{
    DataAddr ad = be_u32(data_ptr(a, aj) + 8);
    if (!ad) return;
    const u8 *ao = data_ptr(a, ad);
    f32 end = be_f32(ao + 4);
    f32 fr = frame > end ? end : frame;
    for (DataAddr fo = be_u32(ao + 8); fo; fo = be_u32(data_ptr(a, fo))) {
        f32 v = 0.0F;
        if (!melee_fobj_eval(a, fo, fr, &v)) continue;
        switch (data_ptr(a, fo)[0xC]) {
        case 1: p->r[0] = v; break;
        case 2: p->r[1] = v; break;
        case 3: p->r[2] = v; break;
        case 5: p->t.x = v; break;
        case 6: p->t.y = v; break;
        case 7: p->t.z = v; break;
        case 8: p->s.x = v; break;
        case 9: p->s.y = v; break;
        case 10: p->s.z = v; break;
        default: break;
        }
    }
}

// The world position of the model's last joint down its first-child chain (the beam's end: where the hitbox bone is), the root
// placed at the item's position with its own rotation and scale, the others at their rest pose with the state's animation over them.
static Vec3 beam_end(const World *w, const Entity *it)
{
    const MeleeItem *m = melee_citem(it);
    const MeleeArticle *ar = melee_item_article(w, it);
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    DataAddr md = ar && ar->article ? Article_x10_modelDesc_v(data_ptr(a, ar->article)) : 0;
    DataAddr j = md ? ItemModelDesc_x0_joint_v(data_ptr(a, md)) : 0;
    DataAddr states = ar && ar->article ? Article_xC_itemStates_v(data_ptr(a, ar->article)) : 0;
    DataAddr aj = states && m->msid >= 0 && m->msid < MELEE_ITEM_STATES
                      ? ItemStateDesc_x0_anim_joint_v(data_ptr(a, states + (u32)m->msid * ItemStateDesc_SIZE)) : 0;
    if (aj == 0xFFFFFFFFu) aj = 0;
    BonePose pose[MAXJ];
    s16 parent[MAXJ];
    s32 n = 0;
    for (; j && n < MAXJ; n++) {
        const u8 *jp = data_ptr(a, j);
        memset(&pose[n], 0, sizeof pose[n]);
        pose[n].r[0] = be_f32(jp + 0x14), pose[n].r[1] = be_f32(jp + 0x18), pose[n].r[2] = be_f32(jp + 0x1C);
        pose[n].s = v3(be_f32(jp + 0x20), be_f32(jp + 0x24), be_f32(jp + 0x28));
        pose[n].t = v3(be_f32(jp + 0x2C), be_f32(jp + 0x30), be_f32(jp + 0x34));
        pose[n].flags = (be_u32(jp + 4) & MELEE_JOBJ_CLASSICAL_SCALE) ? MELEE_BONE_CLASSICAL : 0;
        if (aj) anim_pose(a, aj, m->anim_frame, &pose[n]);
        parent[n] = (s16)(n - 1);
        j = be_u32(jp + 8);
        aj = aj ? be_u32(data_ptr(a, aj)) : 0;
    }
    if (n == 0) return it->posture.pos;
    pose[0].r[0] = m->rot.x, pose[0].r[1] = m->rot.y, pose[0].r[2] = m->rot.z;   // the item's own (facing) turn
    pose[0].s = m->scale;
    pose[0].t = it->posture.pos;
    Skeleton sk = { .njoints = (u16)n, .parent = parent };
    MeleeMtx mt[MAXJ];
    mskel_world_all(&sk, pose, mt);
    return v3(mt[n - 1].m[0][3], mt[n - 1].m[1][3], mt[n - 1].m[2][3]);
}

// ref: it_2725 / itgreatfoxlaser.c — Item_80269A9C's accessory: the hitbox's bone is the beam's end
static void laser_accessory(World *w, Entity *it)
{
    MeleeItem *m = melee_item(it);
    m->root_pos = beam_end(w, it);
    m->root_pos_on = 1;
}

// --- the Great Fox's laser ------------------------------------------------------------------------------------------------

// ref: itgreatfoxlaser.c:itGreatfoxlaser_UnkMotion1_Anim
static bool gf_anim(World *w, Entity *it)
{
    MeleeItem *m = melee_item(it);
    const u8 *attr = melee_item_special(w, it);
    if (melee_item_anim_finished(w, it)) {   // !it_80272C6C: its beam has grown out; it flies on
        f32 speed = be_f32(attr + (*iv_type(it) == 0 ? 0x4 : 0xC));
        it->kin.ch[KIN_SELF].x = speed * m->facing;
        melee_item_set_hitbox_damage(w, it, &it->hit.hb[0], (u32)be_f32(attr + (*iv_type(it) == 0 ? 0x0 : 0x8)));
    } else {   // still on the ship: lb_8000B1CC(the ship's root, the firing offset)
        it->posture.pos = melee_ground_corneria_root_point(w, *iv_off(it));
    }
    if (*iv_timer(it) == 0) return true;
    (*iv_timer(it))--;
    return false;
}

// ref: itgreatfoxlaser.c:itGreatfoxlaser_UnkMotion1_Phys: a reflected laser turns round and starts again
static void gf_phys(World *w, Entity *it)
{
    MeleeItem *m = melee_item(it);
    if (*iv_flip(it) == 0) return;
    m->facing = -m->facing;
    it->posture.facing = m->facing < 0.0F ? -1 : 1;
    m->rot.y = (f32)(MELEE_PI_2 * (f64)m->facing);   // it_8027C56C: the JObj turns to face
    *iv_timer(it) = 60;
    *iv_flip(it) = 0;
    melee_item_set_state(w, it, 1);   // it_8026B3A8, Item_80268E5C(gobj, 1)
}

static bool gf_coll(World *w, Entity *it) { (void)w, (void)it; return false; }
static bool no(World *w, Entity *it) { (void)w, (void)it; return false; }

// ref: itgreatfoxlaser.c:it_2725_Logic27_Reflected: the offset pulled in by how far the reflector is from the beam, and the turn
static bool gf_reflected(World *w, Entity *it)
{
    MeleeItem *m = melee_item(it);
    if (m->msid != 0) return false;
    const Entity *rf = it->art.by != SM_NO_ENTITY ? &w->entities[it->art.by] : NULL;
    if (!rf) return false;
    Vec3 laser = melee_ground_corneria_root_point(w, *iv_off(it));
    f32 dx = laser.x - rf->posture.pos.x;
    iv_off(it)->x -= dx < 0.0F ? -dx : dx;
    it->posture.pos = melee_ground_corneria_root_point(w, *iv_off(it));
    *iv_flip(it) = 1;
    return false;
}

static const MeleeItemState kGfStates[] = { { gf_anim, gf_phys, gf_coll }, { gf_anim, gf_phys, gf_coll } };
// ItemLogicTable (itgreatfoxlaser.c): a hit on a fighter, a clank and an absorb change nothing; a reflect turns it round
const MeleeItemDef kMeleeGreatFoxLaser = {
    .kind = IT_GREATFOX_LASER, .name = "greatfox_laser", .states = kGfStates, .nstates = 2,
    .dmg_dealt = no, .reflected = gf_reflected, .clanked = no, .absorbed = no, .accessory = laser_accessory,
    .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_STAGE_END, .load_states = 2, .anim_frames = 1, .draw_anim = true,
};

// ref: itgreatfoxlaser.c:it_802EAF34 — a laser fired from the ship's root at `offset` (the ship's frame): the hitbox's damage from
// the article, then state 0 (it_802EB268: sixty frames, the model's animation and its script)
Entity *melee_gr_cn_laser_spawn(World *w, Vec3 offset, s32 type)
{
    Vec3 pos = melee_ground_corneria_root_point(w, offset);
    Entity *it = melee_item_stage_spawn_kind(w, IT_GREATFOX_LASER, pos, -1.0F);
    if (!it) return NULL;
    // ref: itgreatfoxlaser.c:it_802EB1EC (the kind's spawn callback): the JObj turns to face (it_8027C56C), no blast-zone check (xDCC.b3)
    melee_item(it)->flags |= MIT_NO_BLAST;
    melee_item(it)->rot = v3(0.0F, (f32)(MELEE_PI_2 * (f64)melee_item(it)->facing), 0.0F);
    *iv_off(it) = offset;
    *iv_type(it) = type;
    *iv_timer(it) = 60;
    *iv_flip(it) = 0;
    melee_item_set_state(w, it, 0);
    return it;
}

// --- the Arwings' laser (itarwinglaser.c) -----------------------------------------------------------------------------------
//
// A near Arwing fires a main laser (type 0, from its gun joint; group 4's nose gun makes a type 2) with two side lasers (types 4 and 5:
// the same model one gun-span to either side in depth, no hitbox). The main one rides the gun through the first frames of its model's
// animation, then flies on at the article's speed along its facing (-1: toward -X); it ends at the first stage line its tip sweeps
// through, at its life timer (300) or past a blast zone; the side ones follow it and go with it. The aimed lasers (types 1 and 3, a far
// Arwing's) are not made here (melee.corneria.arwings).
static s32 *av_type(Entity *it) { return (s32 *)&IV(it)[0]; }
static s32 *av_done(Entity *it) { return (s32 *)&IV(it)[4]; }          // xE30: the animation has ended
static u32 *av_parent(Entity *it) { return (u32 *)&IV(it)[8]; }       // xDF4: the main laser's entity handle + 1 (the side lasers')
static s32 *av_gun(Entity *it) { return (s32 *)&IV(it)[12]; }          // xDF8: the gun joint it rides
static f32 *av_z(Entity *it) { return (f32 *)&IV(it)[16]; }            // xE08: the side laser's depth
static Vec3 *av_prev(Entity *it) { return (Vec3 *)&IV(it)[20]; }       // xE24: the tip's last position
static u32 *av_sub(Entity *it, s32 k) { return (u32 *)&IV(it)[32 + 4 * k]; }   // xE40 / xE44: the side lasers' handles + 1

static Entity *ent_of(World *w, u32 h)
{
    Entity *e = h ? world_entity(w, (EntityHandle)(h - 1)) : NULL;
    return e && e->kind == SM_KIND_ARTICLE ? e : NULL;
}

// ref: itarwinglaser.c:itArwinglaser_UnkMotion2_Anim
static bool aw_anim(World *w, Entity *it)
{
    if (melee_item_anim_finished(w, it)) *av_done(it) = 1;
    it->art.life -= 1.0F;   // it_80273130
    return it->art.life <= 0.0F;
}

// ref: itarwinglaser.c:itArwinglaser_UnkMotion2_Phys
static void aw_phys(World *w, Entity *it)
{
    MeleeItem *m = melee_item(it);
    if (*av_done(it) == 1) {
        // ArwingLaserAttr: x0 points at an ItemAttr of its own, whose x4 is the speed
        const u8 *sp = melee_item_special(w, it);
        DataAddr ia = sp ? be_u32(sp) : 0;
        f32 speed = ia ? ItemAttr_x4_throw_speed_mul(data_ptr(world_data(w, SM_GAME_MELEE), ia)) : 0.0F;
        it->kin.ch[KIN_SELF] = v3(speed * m->facing, 0.0F, 0.0F);
    } else {
        Vec3 g;
        if (melee_ground_corneria_gun(w, *av_gun(it), &g)) it->posture.pos = v3(g.x, g.y, 0.0F);
        it->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    }
}

// ref: itarwinglaser.c:itArwinglaser_UnkMotion2_Coll: the tip swept from its last place to this one against the stage
static bool aw_coll(World *w, Entity *it)
{
    Vec3 tip = beam_end(w, it);
    Vec3 prev = *av_prev(it);
    *av_prev(it) = tip;
    Vec2 q;
    if (melee_item_map_segment(w, (Vec2){ prev.x, prev.y }, (Vec2){ tip.x, tip.y }, &q, NULL)) {
        melee_gfx_at(w, it, 0x40E, tip, 0.0F, 0.0F);
        melee_sfx_item_play(w, it, 0x74, 0x7F, 0x40);
        return true;
    }
    return false;
}

// ref: itarwinglaser.c:itArwinglaser_UnkMotion5_Coll: a side laser sits on the main one's root with its own depth; it goes when the main one does
static bool aw_sub_coll(World *w, Entity *it)
{
    Entity *p = ent_of(w, *av_parent(it));
    if (!p || (*av_sub(p, 0) != (u32)entity_handle(w, it) + 1 && *av_sub(p, 1) != (u32)entity_handle(w, it) + 1)) return true;
    it->posture.pos = v3(p->posture.pos.x, p->posture.pos.y, *av_z(it));
    return false;
}

// ref: itarwinglaser.c:it_802E8420 (the ItemLogicTable's reflected): a main laser (type 0 or 2) starts again from its tip (bone 4) the other way
// round, its speed turned and only along x; the aimed lasers (1, 3) only turn their facing (not made here). Without it a reflected laser
// flew on into its reflector (fuzzer reflect_bad, Falco's air Reflector on Corneria; FUZZ-FIX-B)
static bool aw_reflected(World *w, Entity *it)
{
    MeleeItem *m = melee_item(it);
    if (*av_type(it) != 0 && *av_type(it) != 2) return false;
    Vec3 tip = beam_end(w, it);   // lb_8000B1CC(bones[4])
    it->posture.pos = tip;
    *av_prev(it) = tip;   // xE24 (and xE18)
    m->facing = -m->facing;
    it->posture.facing = m->facing < 0.0F ? -1 : 1;
    it->kin.ch[KIN_SELF] = v3(-it->kin.ch[KIN_SELF].x, 0.0F, 0.0F);
    m->rot.y = (f32)(MELEE_PI_2 * (f64)m->facing);   // HSD_JObjSetRotationY
    return false;
}

static void aw_accessory(World *w, Entity *it)
{
    if (melee_item(it)->msid <= 3) laser_accessory(w, it);
}

static const MeleeItemState kAwStates[] = { { aw_anim, aw_phys, aw_coll }, { NULL, NULL, NULL }, { aw_anim, aw_phys, aw_coll },
                                            { NULL, NULL, NULL }, { NULL, NULL, aw_sub_coll }, { NULL, NULL, aw_sub_coll } };
const MeleeItemDef kMeleeArwingLaser = {
    .kind = IT_ARWING_LASER, .name = "arwing_laser", .states = kAwStates, .nstates = 6,
    .dmg_dealt = no, .reflected = aw_reflected, .clanked = no, .absorbed = no, .accessory = aw_accessory,
    .art_flags = SM_ARTF_PROJECTILE, .load_states = 6, .anim_frames = 1, .draw_anim = true,
};

// ref: itarwinglaser.c:it_802E72E0 — one of the three lasers of a near Arwing's shot at a gun joint's place: the main (type 0, or 2 from
// the nose gun) with, for type 0, the side lasers 4 and 5 made after it
static Entity *aw_make(World *w, s32 gun, s32 type, Vec3 at, f32 facing, f32 scale_mult, Entity *parent)
{
    Entity *it = melee_item_stage_spawn_kind(w, IT_ARWING_LASER, at, facing);
    if (!it) return NULL;
    MeleeItem *m = melee_item(it);
    melee_item_set_lifetime(w, it, 300.0F);   // it_80275158(item, 300)
    m->rot = v3(0.0F, (f32)(MELEE_PI_2 * (f64)m->facing), 0.0F);
    *av_prev(it) = at;
    *av_done(it) = 0;
    *av_type(it) = type;
    *av_gun(it) = gun;
    *av_parent(it) = parent ? (u32)entity_handle(w, parent) + 1 : 0;
    *av_sub(it, 0) = *av_sub(it, 1) = 0;
    if (type == 4 || type == 5) {
        f32 z = at.z < 0.0F ? -at.z : at.z;
        *av_z(it) = type == 4 ? z : -z;
    }
    melee_item_set_state(w, it, type);   // it_802E7A4C: it_8026B3A8, Item_80268E5C(item, type)
    f32 sc = melee_ground_scale(w) * scale_mult;   // HSD_JObjSetScale(xDFC * xE34): the model's scale (its state change sets the article's)
    m->scale = v3(sc, sc, sc);
    return it;
}

Entity *melee_gr_cn_arwing_shot(World *w, s32 gun, s32 type, f32 scale_mult)
{
    Vec3 g;
    if (!melee_ground_corneria_gun(w, gun, &g)) return NULL;
    Entity *main = aw_make(w, gun, type, v3(g.x, g.y, 0.0F), -1.0F, scale_mult, NULL);
    if (main && type == 0) {
        // the side lasers: the gun's depth either way (z = +-|z| of the joint)
        Entity *s4 = aw_make(w, gun, 4, g, -1.0F, scale_mult, main);
        Entity *s5 = aw_make(w, gun, 5, g, -1.0F, scale_mult, main);
        *av_sub(main, 0) = s4 ? (u32)entity_handle(w, s4) + 1 : 0;
        *av_sub(main, 1) = s5 ? (u32)entity_handle(w, s5) + 1 : 0;
    }
    return main;
}
