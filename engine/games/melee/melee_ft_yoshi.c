// melee_ft_yoshi.c — Yoshi's own code (ref: melee src/melee/ft/kinds/ftYoshi), the row and:
//   - Egg Throw (up B, ftyoshispecialhi.c; its egg itm/kinds/ityoshieggthrow.c): the egg in his hand, thrown by the stick
//     at the angle and speed B held it for;
//   - Yoshi Bomb (down B, ftyoshispeciallw.c; its stars itm/kinds/ityoshistar.c): the hop, the drop, the landing's stars.
// The double jump is melee_ft_jumps.c, Egg Roll melee_ft_yoshi_roll.c, Egg Lay and the fighter in the egg
// melee_ft_yoshi_lay.c, the egg shield melee_ft_yoshi_guard.c. Effects, sounds and camera quakes are presentation (events).
#include "melee_effect.h"
#include "melee_ft_jumps.h"
#include "melee_ft_yoshi.h"
#include "melee_sound.h"

#define X YS_X
#define H YS_H
#define IN YS_IN
#define LSX YS_LSX
#define FACING YS_FACING
#define SELF YS_SELF
#define DA YS_DA

static void change(World *w, Entity *e, s32 msid) { melee_change_motion(w, e, msid, MF_NONE, 0.0F, 1.0F, 0.0F); }

// ref: ft_084E.c:ft_80085134 (TransN as the air velocity)
static void root_air(Entity *e)
{
    SELF(e).x = X(e)->transn_off.z * FACING(e);
    SELF(e).y = X(e)->transn_off.y;
}

static void wait_end(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);   // ft_8008A2BC
}

// ref: ft_081B.c:ft_CheckGroundAndLedge(gobj, facing or 0)
static bool air_ledge_landed(World *w, Entity *e, bool both)
{
    u32 flags = MELEE_AIR_PLATFORM_CB | (X(e)->ledge_cooldown ? 0 : (both ? MELEE_AIR_LEDGE_BOTH : MELEE_AIR_LEDGE));
    return melee_env_air(w, e, flags, melee_land_platforms(w, e));
}

// =====================================================================================================
// Up B: Egg Throw (ref: ftyoshispecialhi.c, ityoshieggthrow.c)
// =====================================================================================================

// mv.ys.specialhi (fp+0x2340): x0 the egg is thrown, x4 the frames B was held
enum { MV_HI_THROWN = 0x0, MV_HI_HELD = 0x4 };
// ftYoshi/forward.h ftYs_MF_*: the up B's air and ground switches
#define MF_YS_HI_COLL (MF_GROUND_AIR_COLL | MF_KEEP_GFX)   // ftyoshispecialhi.c motion_flags

// itYoshiEggThrowAttributes / itYoshiStar (Article.x4): the egg's x0 flight frames and x4 broken frames; the star's x0
// speed and x4 acceleration
#define EA(w, it, off) be_f32(melee_item_special((w), (it)) + (off))

// Item_80268E5C(gobj, msid, ITEM_ANIM_UPDATE | ITEM_HIT_PRESERVE): the new state's script runs and an active hitbox of the
// same group keeps its victims and position (ref: item.c:Item_80268E5C; as melee_ft_pikachu.c:arc_restart)
static void item_state_keep_hits(World *w, Entity *it, s32 msid)
{
    Hitbox keep[SM_HITBOXES];
    memcpy(keep, it->hit.hb, sizeof keep);
    melee_item_set_state(w, it, msid);
    for (int i = 0; i < SM_HITBOXES; i++) {
        Hitbox *hb = &it->hit.hb[i];
        if (keep[i].state == SM_HB_OFF || hb->state == SM_HB_OFF || keep[i].group != hb->group) continue;
        memcpy(hb->rec, keep[i].rec, sizeof hb->rec);
        hb->state = keep[i].state;
        hb->pos = keep[i].pos;
        hb->pos_prev = keep[i].pos_prev;
    }
}

void ys_egg_shell_break(World *w, const Entity *owner, s32 joint, f32 scale)
{
    if (joint < 0) joint = 0;
    melee_gfx_joint(w, owner, 0x4CF, MEK_POS_PARAM, joint, v3(0.0F, 0.0F, 0.0F), scale, 0.0F, 0);
}

// ref: ityoshieggthrow.c:it_802B2C38 — the egg breaks: still, hidden, its break's hitbox, x4 frames
static void egg_break(World *w, Entity *it)
{
    MeleeItem *m = melee_item(it);
    item_state_keep_hits(w, it, 2);
    m->flags |= MIT_HIDDEN;                        // it_8026BB44 (the model hidden; the break's effects are drawn instead)
    it->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);   // it_80273454: itResetVelocity
    it->art.life = EA(w, it, 4);                   // xD44_lifeTimer = attrs->x4 (after it_8027518C's)
    // spawn1 / spawn2: efAsync_Spawn(1, 0x4CE: the radial spark, generator 0x2328) and (4, 0x4CF: the shards, scale 1) on the
    // item's root joint; the deferred queue is a stack, so the game makes the shards first (the probe's log: sync 1231, then 1230)
    ys_egg_shell_break(w, it, 0, 1.0F);
    melee_gfx_joint(w, it, 0x4CE, MEK_POS, 0, v3(0.0F, 0.0F, 0.0F), 0.0F, 0.0F, 0);
    melee_sfx_item_play(w, it, 0x44618, 0x7F, 0x40);   // Item_8026AE84
}

// UnkMotion1_Anim: the flight's life runs out (the check comes before the count)
static bool egg_flight_anim(World *w, Entity *it)
{
    if (it->art.life <= 0.0F) egg_break(w, it);
    else it->art.life -= 1.0F;
    return false;
}
static void egg_flight_phys(World *w, Entity *it)
{
    const MeleeArticle *ar = melee_item_article(w, it);
    const u8 *ia = data_ptr(world_data(w, SM_GAME_MELEE), ar->common);
    melee_item_gravity(it, ItemAttr_x10_fall_speed(ia), ItemAttr_x14_fall_speed_max(ia));
    melee_item_spin_turn(it);   // it_80274A64 (the move's end): the spin set at the throw turns the model while it flies
}
// UnkMotion1_Coll -> it_8026E5A0: any contact with the stage (mpColl_800471F8) breaks it. Its ECB is a released item's (it_8027429C ->
// it_80273F34 -> it_80275BC8): ItemAttr.x40 at the item's scale and ItemCommonData.xE8, turned by its spin; the probe's egg meets the floor
// 2.56 over it, not the full box's 3.5 (xr_yoshi_egg__none 250)
static bool egg_flight_coll(World *w, Entity *it)
{
    u32 mask = melee_item_collide_air_ex(w, it, 0);   // (the released item's box: melee_item.c item_ecb_fixed)
    if (mask & SM_COLL_FLOOR) melee_item_restore_ecb(it);   // it_80275DFC (on a floor only)
    if (mask) egg_break(w, it);
    return false;
}
static bool egg_break_anim(World *w, Entity *it) { (void)w; it->art.life -= 1.0F; return it->art.life <= 0.0F; }   // it_802751D8

static bool egg_hit_break(World *w, Entity *it)   // it_802B2C04: a hit, a clank or a shield breaks it unless it already has
{
    if (melee_item(it)->msid != 2) egg_break(w, it);
    return false;
}
// ref: it_80273030 — the turned item (a reflector's)
static bool item_reflected(World *w, Entity *it)
{
    (void)w;
    MeleeItem *m = melee_item(it);
    it->kin.ch[KIN_SELF].x = -it->kin.ch[KIN_SELF].x * it->art.speed_mul;
    it->kin.ch[KIN_SELF].y = -it->kin.ch[KIN_SELF].y * it->art.speed_mul;
    m->facing = -m->facing;
    it->posture.facing = m->facing < 0.0F ? -1 : 1;
    it->art.life = m->halflife;
    return false;
}
static bool item_shield_bounced(World *w, Entity *it)   // itColl_BounceOffShield
{
    (void)w;
    MeleeItem *m = melee_item(it);
    Vec3 *v = &it->kin.ch[KIN_SELF];
    Vec3 n = m->shield_normal;
    f32 d = 2.0F * (v->x * n.x + v->y * n.y + v->z * n.z);
    v->x -= d * n.x, v->y -= d * n.y, v->z -= d * n.z;
    return false;
}
// itYoshiEggThrow_Logic43_PickedUp
static void egg_picked_up(World *w, Entity *it) { melee_item_set_state(w, it, 0); }

static const MeleeItemState kEggStates[3] = {
    { NULL, NULL, NULL },                                   // 0 in his hand
    { egg_flight_anim, egg_flight_phys, egg_flight_coll },  // 1 thrown
    { egg_break_anim, NULL, NULL },                         // 2 broken
};
static const s8 kEggDescs[3] = { -1, 0, 1 };   // it_803F7118's anim_ids
static const MeleeItemDef kEggThrow = {
    .kind = IT_YOSHI_EGGTHROW, .name = "yoshi_eggthrow", .states = kEggStates, .nstates = 3, .descs = kEggDescs,
    .load_states = 2, .dmg_dealt = egg_hit_break, .reflected = item_reflected, .clanked = egg_hit_break,
    .shield_bounced = item_shield_bounced, .hit_shield = egg_hit_break, .picked_up = egg_picked_up,
    .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_SHIELDABLE | SM_ARTF_SHIELD_BOUNCE | SM_ARTF_CLANK_FIGHTER,
};

// --- Yoshi Bomb's stars (ref: ityoshistar.c) ----------------------------------------------------------------

static bool star_anim(World *w, Entity *it) { return melee_item_anim_finished(w, it); }   // !it_80272C6C
static void star_phys(World *w, Entity *it)
{
    const MeleeArticle *ar = melee_item_article(w, it);
    const u8 *ia = data_ptr(world_data(w, SM_GAME_MELEE), ar->common);
    melee_item_gravity(it, ItemAttr_x10_fall_speed(ia), ItemAttr_x14_fall_speed_max(ia));
    it->kin.ch[KIN_SELF].x += EA(w, it, 4) * melee_item(it)->facing;   // star->accel
}
static bool star_coll(World *w, Entity *it) { melee_item_collide_air(w, it); return false; }   // it_8026E0F4: mpColl_800477E0
static bool destroy_now(World *w, Entity *it) { (void)w, (void)it; return true; }

static const MeleeItemState kStarStates[1] = { { star_anim, star_phys, star_coll } };
static const MeleeItemDef kStar = {
    .kind = IT_YOSHI_STAR, .name = "yoshi_star", .states = kStarStates, .nstates = 1, .load_states = 1, .anim_frames = 1,
    .dmg_dealt = destroy_now, .clanked = destroy_now, .absorbed = destroy_now, .hit_shield = destroy_now,
    .reflected = item_reflected, .shield_bounced = item_shield_bounced,   // itReflectItemAndUpdateRotation / itColl_BounceOffShield
    .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE | SM_ARTF_SHIELD_BOUNCE |
                 SM_ARTF_CLANK_FIGHTER,
};

// ftYs_Init_OnLoad: it_8026B3F8 on x48_items[0..2]; [3] is the egg's model (the egg a fighter is in)
static const MeleeItemDef *const kYoshiItems[] = { &kEggThrow, &kStar, NULL };

// --- the egg in his hand --------------------------------------------------------------------------------

// ref: ftYs_Init_8012BA8C (take_dmg_cb / death2_cb): a hit before the throw drops the egg (ftYs_SpecialS_8012E270)
void ys_drop_egg(World *w, Entity *e)
{
    YoshiVars *v = FV(e);
    Entity *it = ys_item_ref(w, v->egg);
    if (it && MV_I(e, MV_HI_THROWN) == 0) melee_item_destroy(w, it);   // it_802B2890: Item_8026A8EC
    v->egg = 0;
    H(e)->cb_take_dmg = MCB_NONE;
    v->death_cb = 0;
}
static void set_drop_cbs(Entity *e)   // setDamageCallbacks
{
    if (FV(e)->egg) {
        H(e)->cb_take_dmg = MCB_YS_DROP_EGG;
        FV(e)->death_cb = 1;
    }
}

// ref: ftyoshispecialhi.c:ftYs_SpecialS_8012DF8C — the throw's velocity from the stick and the frames B was held
static Vec3 egg_velocity(World *w, Entity *e)
{
    f32 mag = sm_absf(LSX(e)) / DA(w, e, 0xEC);
    if (mag > 1.0F) mag = 1.0F;
    mag *= DA(w, e, 0xF0);
    if (mag < DA(w, e, 0xF4)) mag = 0.0F;
    mag *= (LSX(e) < 0.0F) ? -1.0F : 1.0F;   // getStickDirX
    f32 base = DA(w, e, 0xF8), angle;
    if (FACING(e) == 1.0F) angle = base - mag;
    else angle = (f32)(MELEE_PI - (f64)base - (f64)mag);
    f32 speed = (f32)MV_I(e, MV_HI_HELD) * DA(w, e, 0x100) + DA(w, e, 0xFC);
    return v3(speed * melee_cosf(angle), speed * melee_sinf(angle), 0.0F);
}

// ref: ftyoshispecialhi.c:fn_8012E110 (accessory4_cb): the script's throw flag (b0) makes the egg in his hand; its cmd var 0
// lets it go
void ys_egg_acc(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    YoshiVars *v = FV(e);
    if (h->throw_flags & 1) {   // ftCheckThrowB0
        h->throw_flags &= ~1;
        Vec3 pos = melee_joint_point(w, e, 31, v3(0.0F, 0.0F, 0.0F));
        MeleeItemSpawn sp = { IT_YOSHI_EGGTHROW, e, pos, FACING(e), -1, false };
        Entity *it = melee_item_spawn(w, &sp);   // it_802B2A10 (Item_80268B18), then Item_8026AB54 on part 31
        if (it) {
            melee_item_initial_collision(w, it, ys_ecb_centre(e));   // SpawnItem.x44_flag.b0
            melee_item_attach(w, it, e, 31);
        }
        v->egg = ys_ref_of(w, it);
        set_drop_cbs(e);
    }
    Entity *it = ys_item_ref(w, v->egg);
    if (CMD_VAR(e, 0) != 0 && it) {
        CMD_VAR(e, 0) = 0;
        MV_I(e, MV_HI_THROWN) = 1;
        Vec3 off = v3(DA(w, e, 0x104) * FACING(e), DA(w, e, 0x108), 0.0F);
        Vec3 vel = egg_velocity(w, e);
        // ref: ityoshieggthrow.c:it_802B28C8 — thrown state, let go with the velocity, its life timer off, moved by the
        // offset (its spin, x4 * x110 + x10C, turns the model only)
        MeleeItem *m = melee_item(it);
        melee_item_set_state(w, it, 1);
        melee_item_set_lifetime(w, it, EA(w, it, 0));                       // it_80275158(attrs->x0)
        melee_item_release(w, it, it->posture.pos, vel, 1.0F, MELEE_RELEASE_LET_GO);   // it_8027429C
        m->flags &= ~(u32)(MIT_THROWN | MIT_LIFE);                           // xDC8.x14 = 0; it_8026B3A8
        it->posture.pos.x += off.x, it->posture.pos.y += off.y, it->posture.pos.z += off.z;
        it->posture.pos_prev = it->posture.pos;
        melee_item_spin_start(w, it, MV_I(e, MV_HI_HELD) * DA(w, e, 0x110) + DA(w, e, 0x10C));   // it_80274658 at it_802B28C8's end (after the release: it reads the egg's velocity)
        v->egg = 0;
        H(e)->cb_take_dmg = MCB_NONE;
        v->death_cb = 0;
    }
}

static void hi_enter_common(World *w, Entity *e, s32 msid)
{
    MV_I(e, MV_HI_THROWN) = 0;
    MV_I(e, MV_HI_HELD) = 0;
    FV(e)->egg = 0;
    H(e)->throw_flags = 0;
    CMD_VAR(e, 0) = 0;
    change(w, e, msid);
    H(e)->cb_accessory4 = MCB_YS_EGG;
    melee_anim_step(w, e);   // ftAnim_8006EBA4
}
static void hi_enter(World *w, Entity *e) { hi_enter_common(w, e, YS_MS_HI); }
static void air_hi_enter(World *w, Entity *e) { hi_enter_common(w, e, YS_MS_AIRHI); }

static void hi_anim(World *w, Entity *e)
{
    if (IN(e)->held[0] & YS_PAD_B) MV_I(e, MV_HI_HELD) += 1;
    wait_end(w, e);
}
static void air_hi_anim(World *w, Entity *e)
{
    if (IN(e)->held[0] & YS_PAD_B) MV_I(e, MV_HI_HELD) += 1;
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);
}
static void hi_keep_cbs(Entity *e)   // setDamageCallbacks, setAccessory4Callback
{
    set_drop_cbs(e);
    H(e)->cb_accessory4 = MCB_YS_EGG;
}
static void hi_coll(World *w, Entity *e)   // ft_8008403C(gobj, fn_8012E3B4)
{
    if (ys_ground_run_off(w, e)) return;
    melee_ground_to_air(w, e, YS_MS_AIRHI, MF_YS_HI_COLL);
    hi_keep_cbs(e);
    melee_clamp_air_drift(w, e);
}
static void air_hi_land(World *w, Entity *e)   // fn_8012E44C
{
    melee_air_to_ground(w, e, YS_MS_HI, MF_YS_HI_COLL);
    hi_keep_cbs(e);
}
static void air_hi_coll(World *w, Entity *e)
{
    if (MV_I(e, MV_HI_THROWN) != 0) {   // ft_80083A48: the floor and either ledge, then the ledge's catch
        if (air_ledge_landed(w, e, true)) air_hi_land(w, e);
        else if (melee_cliff_catch(w, e)) melee_cliff_catch_enter(w, e);
    } else if (ys_air_landed(w, e)) {   // ft_80082C74
        air_hi_land(w, e);
    }
}

// =====================================================================================================
// Down B: Yoshi Bomb (ref: ftyoshispeciallw.c)
// =====================================================================================================

static void lw_reset(Entity *e)
{
    CMD_VAR(e, 1) = 0;
    CMD_VAR(e, 0) = 0;
    H(e)->throw_flags &= ~1u;
    SELF(e).x = SELF(e).y = 0.0F;
    X(e)->transn_off.y = 0.0F;
}

// ref: ftYs_SpecialLw_Enter: off the floor at once, still in the ground state, hopping by TransN
static void lw_enter(World *w, Entity *e)
{
    melee_to_air(e);   // ftCommon_8007D5D4
    change(w, e, YS_MS_LW);
    melee_anim_step(w, e);
    lw_reset(e);
}
static void air_lw_enter(World *w, Entity *e)
{
    change(w, e, YS_MS_AIRLW);
    melee_anim_step(w, e);
    lw_reset(e);
}

// ref: ftYs_SpecialLw_Anim -> ftYs_SpecialS_8012EA04: the hop's end goes on as the drop from frame 20
static void lw_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e))
        melee_change_motion(w, e, YS_MS_AIRLW,
                            MF_SKIP_HIT | MF_SKIP_MAT_ANIM | MF_UPDATE_CMD | (1u << 19) | (1u << 27), 20.0F, 1.0F, 0.0F);
}
static void air_lw_anim(World *w, Entity *e)
{
    (void)w;
    if (!melee_anim_remaining(e)) CMD_VAR(e, 1) = 1;
}
static void lw_phys(World *w, Entity *e)
{
    (void)w;
    root_air(e);
    if (SELF(e).y < 0.0F) SELF(e).y = 0.0F;
}
static void air_lw_phys(World *w, Entity *e)
{
    root_air(e);
    f32 min_vy = DA(w, e, 0x114);
    if (SELF(e).y < min_vy || CMD_VAR(e, 1) != 0) SELF(e).y = min_vy;
}

// ref: ftYs_SpecialS_8012EAD8 (the landing; its stars come from accessory4_cb)
static void lw_landed(World *w, Entity *e)
{
    e->kin.ch[KIN_SELF_GROUND].x = 0.0F;
    melee_land_from_air(w, e);   // ftCommon_8007D7FC
    change(w, e, YS_MS_LWLANDING);
    H(e)->cb_accessory4 = MCB_YS_STARS;
}

// ref: ftYs_SpecialAirLw_Coll (also the hop's)
static void lw_coll(World *w, Entity *e)
{
    u32 flags = MELEE_AIR_PLATFORM_CB | (X(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE);   // ft_CheckGroundAndLedge(facing)
    if (melee_env_air(w, e, flags, melee_land_platforms(w, e))) {
        if (CMD_VAR(e, 0) != 0 && SELF(e).y <= 0.0F) {
            lw_landed(w, e);
        } else {
            melee_to_air(e);   // ftCommon_8007D5D4
            melee_env_unlock_ecb(e);
        }
    } else if (CMD_VAR(e, 0) != 0 && melee_cliff_catch(w, e)) {
        melee_cliff_catch_enter(w, e);
    }
}

static void lwlanding_anim(World *w, Entity *e) { wait_end(w, e); }
static void lwlanding_coll(World *w, Entity *e)
{
    if (!ys_ground_run_off(w, e)) melee_fall_enter(w, e);
}

// ref: ftyoshispeciallw.c:fn_8012E644 (accessory4_cb): a star each way from TransN, offset by x118 / x11C
void ys_make_stars(World *w, Entity *e)
{
    Vec3 t = melee_joint_point(w, e, 1, v3(0.0F, 0.0F, 0.0F));   // fp->parts[FtPart_TransN]
    Vec2 off = { DA(w, e, 0x118), DA(w, e, 0x11C) };
    for (int k = 0; k < 2; k++) {
        f32 dir = k == 0 ? -1.0F : 1.0F;
        Vec3 p = v3(k == 0 ? (-1.0F * off.x) + t.x : t.x + off.x, t.y + off.y, t.z);
        p.z = 0.0F;
        MeleeItemSpawn sp = { IT_YOSHI_STAR, e, p, dir, -1, false };   // it_802B2FC8
        Entity *it = melee_item_spawn(w, &sp);
        if (!it) continue;
        melee_item_initial_collision(w, it, ys_ecb_centre(e));   // Item_InitSpawnCommonFields(.., true)
        // it_802B322C: its speed along the facing and its rise, then state 0
        const u8 *ia = data_ptr(world_data(w, SM_GAME_MELEE), melee_item_article(w, it)->common);
        it->kin.ch[KIN_SELF].x = EA(w, it, 0) * melee_item(it)->facing;
        it->kin.ch[KIN_SELF].y = ItemAttr_x18(ia);
        melee_item(it)->flags &= ~(u32)MIT_LIFE;   // it_8026B3A8
        melee_item_set_state(w, it, 0);
    }
    H(e)->cb_accessory4 = MCB_NONE;
}

// =====================================================================================================
// The row
// =====================================================================================================

static void callback(World *w, Entity *e, u32 id, Entity *other)
{
    switch (id) {
    case MCB_YS_EGG: ys_egg_acc(w, e); break;
    case MCB_YS_DROP_EGG: ys_drop_egg(w, e); break;
    case MCB_YS_STARS: ys_make_stars(w, e); break;
    case MCB_YS_ROLL_TAKE:
    case MCB_YS_ROLL_DEAL: ys_roll_callback(w, e, id); break;
    default: ys_lay_callback(w, e, id, other); break;
    }
}

// ref: ftYs_Init_OnDeath / Fighter_Spawn: the vars are reset
static void on_death(World *w, Entity *e)
{
    (void)w;
    FV(e)->egg = 0;
    FV(e)->death_cb = 0;
    FV(e)->roll = 0;
}
// death2_cb (ftCo_800D331C): a KO with the egg in his hand drops it, in the roll restores his body
static void on_ko(World *w, Entity *e)
{
    if (FV(e)->death_cb) ys_drop_egg(w, e);
    if (FV(e)->roll) ys_roll_restore(w, e);
}
// Fighter_ChangeMotionState puts death2_cb and the other callbacks away
static void on_motion(World *w, Entity *e, u32 mflags)
{
    (void)w, (void)mflags;
    FV(e)->death_cb = 0;
    FV(e)->roll = 0;
}

// Presentation: the egg shell (model 0's variant 1) is on while the roll's script shows it and in the shield and the dodges out of it
bool melee_yoshi_egg_shell(const Entity *e)
{
    s32 m = e->sm.id;
    bool own = (m >= YS_MS_GUARDON0 && m <= YS_MS_GUARDON1) || (m >= YS_MS_SSTART_0 && m <= YS_MS_AIRSLANDING);
    bool esc = m == MS_ESCAPEF || m == MS_ESCAPEB || m == MS_ESCAPEN || m == MS_ESCAPEAIR;
    return (own || esc) && ((const YoshiVars *)e->sm.inst)->egg_shown;
}

static const MeleeStateDef *state_lookup(s32 msid)
{
    const MeleeStateDef *d = ys_roll_state_def(msid);
    if (!d) d = ys_lay_state_def(msid);
    if (!d) d = ys_guard_state_def(msid);
    return d;
}

// the common states he plays his own way: the double jump's turn, his rolls' end
static const MeleeStateDef *state_override(s32 msid)
{
    const MeleeStateDef *d = melee_jumpaerial_override_yoshi(msid);
    return d ? d : melee_yoshi_escape_state_def(msid);
}

#define STM(ms, name, sm, mv, a, i, p, c) [(ms) - MS_COUNT] = { { name, ms, -1, a, i, p, c }, sm, mv }
static const MeleeStateDef kStates[YS_MS_SELFCOUNT] = {
    STM(YS_MS_HI, "SpecialHi", YS_SM_HI, YS_MOVE_HI, hi_anim, NULL, melee_phys_ground_friction, hi_coll),
    STM(YS_MS_AIRHI, "SpecialAirHi", YS_SM_AIRHI, YS_MOVE_HI, air_hi_anim, NULL, melee_phys_air_hitstun, air_hi_coll),
    STM(YS_MS_LW, "SpecialLw", YS_SM_LW, YS_MOVE_LW, lw_anim, NULL, lw_phys, lw_coll),
    STM(YS_MS_LWLANDING, "SpecialLwLanding", YS_SM_LWLANDING, YS_MOVE_LW, lwlanding_anim, NULL, melee_phys_ground_friction,
        lwlanding_coll),
    STM(YS_MS_AIRLW, "SpecialAirLw", YS_SM_AIRLW, YS_MOVE_LW, air_lw_anim, NULL, air_lw_phys, lw_coll),
};
#undef STM

const MeleeSpecials kMeleeSpecialsYoshi = {
    .special_n = ys_lay_enter,
    .special_air_n = ys_lay_air_enter,
    .special_s = ys_roll_enter,
    .special_air_s = ys_roll_air_enter,
    .special_hi = hi_enter,
    .special_air_hi = air_hi_enter,
    .special_lw = lw_enter,
    .special_air_lw = air_lw_enter,
    .callback = callback,
    .states = kStates,
    .nstates = YS_MS_SELFCOUNT,
    .state_lookup = state_lookup,
    .items = kYoshiItems,
    .nitems = SM_ARRAY_COUNT(kYoshiItems),
    .on_spawn = on_death,
    .on_death = on_death,
    .on_ko = on_ko,
    .on_motion = on_motion,
    .jump_aerial = melee_jump_aerial_yoshi,              // ftYs_JumpAerial_Enter
    .state_override = state_override,
};
