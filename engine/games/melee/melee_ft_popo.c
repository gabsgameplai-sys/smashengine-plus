// melee_ft_popo.c — the Ice Climbers' own code: Popo's (ref: melee src/melee/ft/kinds/ftPopo) and Nana's
// (ftNana: the same states, her own kind). The pair is one player with two bodies (melee_players.c: Nana is a
// PARTNER whose CPU plays Popo's input back six frames late); this file is what each of them does with a special:
//   - neutral B, the Ice Shot (ftpopospecialn.c; the block is itclimbersice.c, It_Kind_IceClimber_Ice): the block is
//     summoned above the hand, falls, and is hit along the floor; Nana makes her own from the same article;
//   - side B, the Squall Hammer (ftpopospecials.c, ftnanaspecials.c): together the two spin forward holding hands,
//     the B presses lift them; Popo alone spins by himself;
//   - up B, Belay (ftpopospecialhi.c, ftnanaspecialhi.c; the rope is itclimbersstring.c, presentation: it only takes
//     an item serial): Popo throws Nana up on her rope and climbs after her; alone he rises on his own;
//   - down B, Blizzard (ftpopospeciallw.c; itclimbersblizzard.c, It_Kind_IceClimber_Blizzard): the cold air.
// Nana's articles are Popo's (her own OnLoad registers none: melee_game.c loads his for her).
#include "melee_kirby.h"
#include "melee_effect.h"
#include "melee_env.h"
#include "melee_item.h"
#include "melee_math.h"
#include "melee_sound.h"
#include "melee_specials.h"
#include "sm_player.h"

#define X(e) melee_ext(e)
#define H(e) (&melee_ext(e)->h)
#define IN(e) (&melee_ext(e)->in)
#define LSX(e) (IN(e)->lstick[0][0])
#define LSY(e) (IN(e)->lstick[0][1])
#define FACING(e) ((f32)(e)->posture.facing)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define SACC(e) ((e)->kin.ch[KIN_GAME1])
#define GRV(e) ((e)->kin.ch[KIN_SELF_GROUND].x)
#define GACC1(e) ((e)->kin.ch[KIN_GAME2].x)
#define PAD_B (1u << 9)
#define HALF_PI32 1.5707964F

// ftPp_MS_* (ref: ftPopo/forward.h), Nana's table is the same; ftPp_SM_* = 295 + (msid - 341)
enum {
    PP_N = 341, PP_AIRN, PP_S1, PP_S2, PP_AIRS1, PP_AIRS2,
    PP_HISTART0, PP_HITHROW0, PP_HITHROW2, PP_HISTART1, PP_HITHROW1,
    PP_AIRHISTART0, PP_AIRHITHROW0, PP_AIRHITHROW2, PP_AIRHISTART1, PP_AIRHITHROW1,
    PP_LW, PP_AIRLW, PP_S_0, PP_S_1, PP_HI_0, PP_HI_1, PP_HI_2, PP_HI_3, PP_HI_4, PP_HI_5,
    PP_END_, PP_SELFCOUNT = PP_END_ - MS_COUNT,
};
enum { MOVE_N = 18, MOVE_S = 19, MOVE_HI = 20, MOVE_LW = 21 };   // FtMoveId
// ItemKind (ref: melee src/melee/it/forward.h)
enum { IT_ICE = 106, IT_BLIZZARD = 107, IT_STRING = 113 };
// the fighter's own callbacks (melee_hit.h MCB_SPECIAL..)
enum {
    CB_CLEAN = MCB_SPECIAL + 0,   // take_dmg_cb / death2_cb: ftPp_Init_8011F060 (drop the ice, the blizzard, the rope, the hammer)
    CB_ICE = MCB_SPECIAL + 1,     // accessory4_cb: ftPp_SpecialN_8011F500
    CB_BLIZZARD = MCB_SPECIAL + 2,   // accessory4_cb: fn_80122D2C
};

// ftIceClimberAttributes (ref: ftPopo/types.h), by offset
enum {
    A_X0 = 0x0, A_AIRN_VY = 0x4, A_AIRN_LAG = 0x8, A_ICE_X = 0xC, A_ICE_Y = 0x10,
    A_BLZ_PERIOD = 0xB8, A_BLZ_X = 0xBC, A_BLZ_Y = 0xC0,
};
static f32 af(const World *w, const Entity *e, u32 off) { return be_f32(melee_special_attr(w, e) + off); }
static s32 ai(const World *w, const Entity *e, u32 off) { return be_s32(melee_special_attr(w, e) + off); }

// Fighter.u.pp / u.nn (ref: ftPopo/types.h ftPopo_FighterVars), in sm.inst after the death states' 16 bytes; the
// articles are entity handles + 1 (0 none)
typedef struct IcVars {
    u32 _dead_state[4];
    s32 ice;          // x222C
    u32 blizzard_on;  // x2230_b0: the cold air's callbacks and effects are up
    s32 x2234;
    s32 rope;         // x2238 (the string item: presentation, it only has to exist)
    s32 x223C;
    Vec3 hand;        // x2240: Nana's hand, for the rope's far end
    s32 airn_used;    // x224C: the Ice Shot's hop is spent until a landing
    f32 air_off;      // x2250: the spawn height lowered after the hop
} IcVars;
_Static_assert(sizeof(IcVars) <= sizeof(((Entity *)0)->sm.inst), "IcVars");
static IcVars *FV(Entity *e) { return (IcVars *)e->sm.inst; }

static Entity *item_ref(World *w, s32 h)
{
    Entity *it = h ? world_entity(w, h - 1) : NULL;
    return it && it->kind == SM_KIND_ARTICLE ? it : NULL;
}
static s32 ref_of(const World *w, const Entity *e) { return e ? entity_handle(w, e) + 1 : 0; }

// Kirby with the Ice Climbers' hat (ref: ftKirby/ftkirbyspecialiceclimber.c) summons the same block under his own motion ids
// (ftKb_MS_PpSpecialN 453 / PpSpecialAirN 454), his attributes (specialn_pp_*: Popo's x4..x10 at +0x398), his block kind
// (It_Kind_Kirby_IceClimberIce from the hat file) and the block, the hop and its height in his copy variables (u.kb.xC0, xC4,
// xC8); his take_dmg_cb (ftKb_Init_800EE7B8 -> ftKb_SpecialNIc_80108D04) drops only the block
static bool kb_ic(const World *w, const Entity *e) { return melee_char(w, e)->base.kind == MELEE_FT_KIRBY; }
typedef struct IcShot { s32 *ice, *airn_used; f32 *air_off; } IcShot;
static IcShot ICV(const World *w, Entity *e)
{
    if (kb_ic(w, e)) {
        KbCopyVars *k = melee_kb_copy_vars(e);
        return (IcShot){ &k->pp.ice, &k->pp.airn_used, &k->pp.air_off };
    }
    return (IcShot){ &FV(e)->ice, &FV(e)->airn_used, &FV(e)->air_off };
}
static f32 naf(const World *w, const Entity *e, u32 off) { return af(w, e, off + (kb_ic(w, e) ? 0x398 : 0)); }

// --- shared pieces (ref: ft_081B.c, ftcommon.c) --------------------------------------------------------------------

// ref: ft_081B.c:ft_80082708 (ground, may run off): false when the fighter left the floor
static bool ground_run_off(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5); }
// ref: ft_081B.c:ft_80081D0C (air, platforms landable, no ledge): true when it landed
static bool air_landed(World *w, Entity *e) { return melee_env_air(w, e, 0, true); }

// ref: ftparts.c:ftPartSetRotX(fp, 0, rot): the whole model (TopN) turns about its x axis
static void set_rotx(Entity *e, f32 rot)
{
    e->pose.bone[0].r[0] = rot;
    e->pose.bone[0].flags &= ~(u32)SM_BONE_QUAT;
}

static void clear_cmd_vars(Entity *e)   // Fighter_ClearCmdVars
{
    for (int i = 0; i < 4; i++) CMD_VAR(e, i) = 0;
}

// =====================================================================================================
// the cleaning callback every special sets once it has something to drop (ftPp_Init_8011F060)
// =====================================================================================================

static void ice_forget(World *w, Entity *e)   // ftPp_Init_8011F16C (Kirby's ftKb_SpecialNIc_80108CE8: the reference only)
{
    *ICV(w, e).ice = 0;
    if (!kb_ic(w, e)) H(e)->cb_take_dmg = MCB_NONE;
}

// ref: ftPp_Init_8011F190 — the block he still holds is let go
static void ice_drop(World *w, Entity *e)
{
    Entity *it = item_ref(w, *ICV(w, e).ice);
    if (!it) return;
    melee_item_destroy(w, it);   // it_802C17DC: Item_8026A8EC (its destroyed logic forgets it)
    if (*ICV(w, e).ice) ice_forget(w, e);
}

// ref: ftPp_SpecialHi_80122898 — the cold air's callbacks and effects
static void blizzard_end(World *w, Entity *e)
{
    (void)w;
    if (!FV(e)->blizzard_on) return;
    FV(e)->blizzard_on = 0;
    H(e)->cb_take_dmg = MCB_NONE;
    set_rotx(e, 0.0F);
}

static void rope_drop(World *w, Entity *e);       // ftPp_SpecialS_80121164
static void squall_end(World *w, Entity *e);      // ftPp_SpecialS_8011F68C

static void clean(World *w, Entity *e)
{
    ice_drop(w, e);
    blizzard_end(w, e);
    rope_drop(w, e);
    squall_end(w, e);
}

static void set_clean_cbs(Entity *e) { H(e)->cb_take_dmg = CB_CLEAN; }

// =====================================================================================================
// Neutral B: the Ice Shot (ref: ftpopospecialn.c, itclimbersice.c)
// =====================================================================================================

// itClimbersIceAttributes (ref: it/itCharItems.h)
enum { IA_LIFE = 0x0, IA_WALL_COST = 0x4, IA_LIFE_MIN = 0x8, IA_WALL_SPEED = 0xC, IA_THROW_SPEED = 0x10, IA_SLOPE = 0x14,
       IA_SLOPE_UP = 0x18, IA_SLOPE_DOWN = 0x1C, IA_STOP = 0x24, IA_SHRINK = 0x28, IA_DMG_BASE = 0x2C, IA_DMG_SPEED = 0x30 };
// itClimbersIce_ItemVars: the owner (x0), the scale the melt shrinks (x4), the thrown flag (x8_b0)
typedef struct IceVars {
    s32 owner;
    f32 scale;
    u32 thrown;
    u32 grounded;   // CollData.floor.index is a floor it stands on (the core's floor_line is also the floor below while it flies)
} IceVars;
_Static_assert(sizeof(IceVars) <= sizeof(((MeleeItem *)0)->vars), "IceVars");
static IceVars *IV(Entity *it) { return (IceVars *)melee_item(it)->vars; }
#define IATTR(w, it, off) be_f32(melee_item_special((w), (it)) + (off))

// ref: itClimbersice_Phys_inline — the hitbox's damage follows the speed
static void ice_damage(World *w, Entity *it)
{
    const u8 *sa = melee_item_special(w, it);
    f32 v = sm_absf(SELF(it).x * (f32)be_u32(sa + IA_DMG_SPEED));
    u32 dmg = (u32)v + (u32)be_s32(sa + IA_DMG_BASE);
    melee_item_set_hitbox_damage(w, it, &it->hit.hb[0], dmg);
}

// ref: it_80272980 — the item faces the way it moves
static void ice_face(Entity *it)
{
    MeleeItem *m = melee_item(it);
    f32 vx = SELF(it).x;
    if (!(sm_absf(vx) < 0.00001F) || m->facing == 0.0F) {
        m->facing = vx >= 0.0F ? 1.0F : -1.0F;
        it->posture.facing = m->facing < 0.0F ? -1 : 1;
    }
}

// ref: itClimbersice_UnkMotion0_* (lying still; melting once thrown)
static bool ice0_anim(World *w, Entity *it)
{
    IceVars *v = IV(it);
    if (v->thrown) {
        v->scale *= IATTR(w, it, IA_SHRINK);
        melee_item(it)->model_scale = v->scale;
        if (v->scale < 0.01F) return true;
    }
    return false;
}
// ref: itClimbersice_UnkMotion0_Coll: it_8026D62C (the ground move; off the floor: state 1, falling)
// the ground move: false when it has no floor under it or ran off its end
static bool ice_ground(World *w, Entity *it)
{
    IceVars *v = IV(it);
    if (v->grounded && melee_item_collide_ground(w, it)) return true;
    v->grounded = 0;
    it->coll.floor_line = -1;
    return false;
}
static bool ice0_coll(World *w, Entity *it)
{
    if (!ice_ground(w, it)) melee_item_set_state(w, it, 1);
    return false;
}
// ref: itClimbersice_UnkMotion1_Phys (Item_ApplyFallingPhysics' gravity)
static void ice_fall_phys(World *w, Entity *it)
{
    const MeleeArticle *ar = melee_item_article(w, it);
    const u8 *ia = data_ptr(world_data(w, SM_GAME_MELEE), ar->common);
    melee_item_gravity(it, ItemAttr_x10_fall_speed(ia), ItemAttr_x14_fall_speed_max(ia));
}
// ref: itClimbersice_UnkMotion1_Coll: it_8026E15C — a floor ends the fall (state 0, speed gone, hitboxes cleared)
static bool ice1_coll(World *w, Entity *it)
{
    u32 mask = melee_item_collide_air_ex(w, it, 0);
    if (!(mask & SM_COLL_FLOOR)) return false;
    if (++melee_item(it)->lands <= 1) melee_item_restore_ecb(it);   // it_8026DDFC, it_8026DC24: the first landing's it_80275DFC
    // ref: it_8026DC24 — slower than ItemAttr.x5C both ways, or an article that does not bounce (x58 = 0): it stays; else the
    // floor throws it back (it_80276FC4 -> it_8027781C: mirrored at x58 of its speed) and it goes on falling
    const MeleeArticle *ar = melee_item_article(w, it);
    const u8 *ia = data_ptr(world_data(w, SM_GAME_MELEE), ar->common);
    Vec3 *v = &SELF(it);
    if (sm_absf(v->x) <= 0.00001F) v->x = 0.0F;
    if (sm_absf(v->y) <= 0.00001F) v->y = 0.0F;
    f32 x5c = be_f32(ia + 0x5C);
    bool stays = (sm_absf(v->x) <= x5c && sm_absf(v->y) <= x5c) || ItemAttr_x58(ia) == 0.0F;
    IV(it)->grounded = 1;   // (mpColl_800471F8 keeps the floor it touched in CollData.floor.index, the bounce's too: a hit in
                            // the bounce slides the block along that floor, it_8026D62C, as Kirby's copy shows)
    if (!stays) {
        melee_item_mirror_coll(w, it, SM_COLL_FLOOR);
        return false;
    }
    hitbox_clear_all(&it->hit);                      // it_802725D4
    SELF(it) = v3(0.0F, 0.0F, 0.0F);                 // itResetVelocity
    melee_item_set_state(w, it, 0);                  // it_802C1950
    return false;
}
// ref: it/inlines.h:Item_TickLifetime — over at 0 or less, else one frame less
static bool tick_life(Entity *it)
{
    if (it->art.life <= 0.0F) return true;
    it->art.life -= 1.0F;
    return false;
}
// ref: itClimbersice_UnkMotion2_Anim / 3_Anim
static bool ice_life(World *w, Entity *it)
{
    (void)w;
    return tick_life(it);
}
// ref: it_802C1854 — slopes speed it up or slow it; slower than x24 on a floor it stops
static bool ice_slope(World *w, Entity *it)
{
    if (!(melee_cext(it)->env_flags & (MELEE_COLLIDE_FLOOR_PUSH | MELEE_COLLIDE_FLOOR_HUG))) return false;
    const u8 *sa = melee_item_special(w, it);
    f32 nx = it->coll.floor_normal.x;
    f32 delta;
    if ((SELF(it).x < 0.0F ? -1 : 1) != (nx < 0.0F ? -1 : 1)) delta = be_f32(sa + IA_SLOPE_DOWN) * (nx * be_f32(sa + IA_SLOPE));
    else delta = be_f32(sa + IA_SLOPE_UP) * (nx * be_f32(sa + IA_SLOPE));
    SELF(it).x += delta;
    if (sm_absf(SELF(it).x) < be_f32(sa + IA_STOP)) {
        SELF(it) = v3(0.0F, 0.0F, 0.0F);
        melee_item_set_state(w, it, 0);   // it_802C1950
        return true;
    }
    return false;
}
static void ice2_phys(World *w, Entity *it)
{
    if (ice_slope(w, it)) ice_damage(w, it);
}
static void ice3_phys(World *w, Entity *it)
{
    ice_fall_phys(w, it);
    ice_damage(w, it);
}
// ref: itClimbersice_Coll — a wall: slower than x0C it bounces and loses frames, faster it ends
static bool ice_wall(World *w, Entity *it, u32 mask)
{
    if (!(mask & (SM_COLL_LWALL | SM_COLL_RWALL))) return false;
    const u8 *sa = melee_item_special(w, it);
    if (sm_absf(SELF(it).x) <= be_f32(sa + IA_WALL_SPEED)) {
        melee_item_mirror_coll(w, it, mask & (SM_COLL_LWALL | SM_COLL_RWALL));   // it_8027770C
        ice_face(it);
        it->art.life -= be_f32(sa + IA_WALL_COST);                              // itClimbersIce_sub_x4
        return false;
    }
    return true;
}
// ref: itClimbersice_UnkMotion2_Coll: it_8026D62C (off the floor: state 3), it_80276CB8, then the wall
static bool ice2_coll(World *w, Entity *it)
{
    if (!ice_ground(w, it)) melee_item_set_state(w, it, 3);
    return ice_wall(w, it, it->coll.mask_curr);
}
// ref: itClimbersice_UnkMotion3_Coll: it_8026DAA8 — landing puts it back on the floor sliding
static bool ice3_coll(World *w, Entity *it)
{
    u32 mask = melee_item_collide_air_ex(w, it, 0);
    if (mask & SM_COLL_FLOOR) {
        IV(it)->grounded = 1;
        melee_item_set_state(w, it, 2);
    }
    return ice_wall(w, it, mask);
}

static bool ice_destroy(World *w, Entity *it) { (void)w, (void)it; return true; }

// ref: itClimbersIce_Logic90_Reflected: it_80273030
static bool ice_reflected(World *w, Entity *it)
{
    (void)w;
    MeleeItem *m = melee_item(it);
    Vec3 *v = &SELF(it);
    v->x = -v->x * it->art.speed_mul;
    v->y = -v->y * it->art.speed_mul;
    m->facing = -m->facing;
    it->posture.facing = m->facing < 0.0F ? -1 : 1;
    it->art.life = m->halflife;
    return false;
}
// ref: it_2725_Logic90_HitShield — slow it bounces off the shield and loses life, fast it ends
static bool ice_hit_shield(World *w, Entity *it)
{
    const u8 *sa = melee_item_special(w, it);
    if (sm_absf(SELF(it).x) > be_f32(sa + IA_WALL_SPEED)) return true;
    melee_item_bounce_off_victim(w, it);
    ice_face(it);
    const MeleeArticle *ar = melee_item_article(w, it);
    f32 x58 = ItemAttr_x58(data_ptr(world_data(w, SM_GAME_MELEE), ar->common));
    SELF(it).x *= x58, SELF(it).y *= x58, SELF(it).z *= x58;
    it->art.life -= be_f32(sa + IA_WALL_COST);
    return it->art.life < be_f32(sa + IA_LIFE_MIN);
}
// ref: itClimbersIce_Logic90_ShieldBounced: itColl_BounceOffShield
static bool ice_shield_bounced(World *w, Entity *it)
{
    (void)w;
    MeleeItem *m = melee_item(it);
    Vec3 *v = &SELF(it);
    Vec3 n = m->shield_normal;
    f32 d = 2.0F * (v->x * n.x + v->y * n.y);
    v->x -= d * n.x, v->y -= d * n.y;
    if (!(sm_absf(v->x) < 0.00001F) || m->facing == 0.0F) m->facing = v->x >= 0.0F ? 1.0F : -1.0F;
    it->posture.facing = m->facing < 0.0F ? -1 : 1;
    return false;
}
// ref: it_2725_Logic90_Destroyed — its owner forgets it
static void ice_destroyed(World *w, Entity *it)
{
    Entity *own = world_entity(w, IV(it)->owner - 1);
    if (IV(it)->owner && own && own->kind == SM_KIND_FIGHTER && item_ref(w, *ICV(w, own).ice) == it) ice_forget(w, own);
    IV(it)->owner = 0;
}

static const MeleeItemState kIceStates[] = {
    { ice0_anim, NULL, ice0_coll },          // 0 lying still
    { NULL, ice_fall_phys, ice1_coll },      // 1 falling
    { ice_life, ice2_phys, ice2_coll },      // 2 sliding
    { ice_life, ice3_phys, ice3_coll },      // 3 sliding off an edge
};
static const s8 kIceDescs[] = { -1, -1, 0, 0 };   // it_803F7668's anim_ids
static const MeleeItemDef kIce = {
    .kind = IT_ICE, .name = "iceclimber_ice", .states = kIceStates, .nstates = 4, .descs = kIceDescs,
    .dmg_dealt = ice_destroy, .reflected = ice_reflected, .clanked = ice_destroy, .absorbed = ice_destroy,
    .shield_bounced = ice_shield_bounced, .hit_shield = ice_hit_shield, .destroyed = ice_destroyed,
    .anim_frames = 1, .draw_anim = true,
    .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE | SM_ARTF_SHIELD_BOUNCE,
};

// ref: it_802C1590 — the block appears at pos (z 0), falling (state 1)
static Entity *ice_spawn(World *w, Entity *e, Vec3 pos)
{
    MeleeItemSpawn sp = { kb_ic(w, e) ? IT_KIRBY_ICECLIMBERICE : IT_ICE, e, v3(pos.x, pos.y, 0.0F), FACING(e), -1, false };
    Entity *it = melee_item_spawn(w, &sp);
    if (!it) return NULL;
    // Item_InitSpawnCommonFields(.., true): the block's collision starts from Popo's ECB centre (ftLib_GetECBCenter)
    Vec3 from = e->posture.pos;
    from.y += 0.5F * (e->coll.diamond.top + e->coll.diamond.bottom);
    melee_item_initial_collision(w, it, from);
    IceVars *v = IV(it);
    v->owner = ref_of(w, e);
    v->thrown = 0;
    v->scale = melee_item_article(w, it)->scl;
    melee_item_set_state(w, it, 1);   // it_802C1A58
    // it_802750F8: Item_802697D4 and Item_80269978 once, at the spawn (the fighter's phase stays)
    u8 phase = melee_world(w)->phase;
    melee_item_move(w, it);
    if (it->kind == SM_KIND_ARTICLE) melee_item_collide(w, it);
    melee_world(w)->phase = phase;
    return it;
}

// ref: it_802C16F8 — hit: it slides off at x10, living x0 frames
static void ice_throw(World *w, Entity *it)
{
    const u8 *sa = melee_item_special(w, it);
    SELF(it) = v3(be_f32(sa + IA_THROW_SPEED) * melee_citem(it)->facing, 0.0F, 0.0F);
    melee_item_set_lifetime(w, it, be_f32(sa + IA_LIFE));
    ice_face(it);                // it_80272980
    IV(it)->thrown = 1;
    melee_item_set_state(w, it, 2);   // it_802C1AE4
}

// ref: ftPp_SpecialN_Enter / ftPp_SpecialAirN_Enter
static void n_enter(World *w, Entity *e, bool air)
{
    IcShot v = ICV(w, e);
    H(e)->throw_flags = 0;
    CMD_VAR(e, 0) = 0;
    *v.ice = 0;
    if (air) {
        if (!*v.airn_used) {
            SELF(e).y = naf(w, e, A_AIRN_VY);
            *v.airn_used = 1;
            *v.air_off = 0.0F;
        } else {
            *v.air_off = -10.0F;
        }
    }
    s32 ms = kb_ic(w, e) ? (air ? 454 : 453) : (air ? PP_AIRN : PP_N);   // (Kirby's ftKb_MS_PpSpecialN / PpSpecialAirN)
    melee_change_motion(w, e, ms, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);   // ftAnim_8006EBA4
    H(e)->cb_accessory4 = CB_ICE;
}
static void special_n(World *w, Entity *e) { n_enter(w, e, false); }
static void special_air_n(World *w, Entity *e) { n_enter(w, e, true); }

// ref: ftPp_SpecialN_8011F500 (accessory4_cb): the script's cmd 1 summons the block over the hand, cmd 2 hits it
static void ice_cb(World *w, Entity *e)
{
    IcShot v = ICV(w, e);
    s32 cmd = CMD_VAR(e, 0);
    if (cmd == 1) {
        Vec3 pos = melee_joint_point(w, e, melee_part_joint(w, e, FTPART_TOPN), v3(0.0F, 0.0F, 0.0F));
        pos.x = naf(w, e, A_ICE_X) * FACING(e) + pos.x;
        pos.y += naf(w, e, A_ICE_Y) + *v.air_off;
        Entity *it = ice_spawn(w, e, pos);
        *v.ice = ref_of(w, it);
        melee_sfx_play(w, e, 130021, 127, 64);
        if (it) set_clean_cbs(e);
        CMD_VAR(e, 0) = 0;
    } else if (cmd == 2) {
        Entity *it = item_ref(w, *v.ice);
        if (*v.ice && it) {
            ice_throw(w, it);
            CMD_VAR(e, 0) = 0;
            melee_sfx_play(w, e, 130024, 127, 64);
            ice_forget(w, e);   // inlineA0
        }
    }
}

static void n_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);   // ft_8008A2BC
}
static void airn_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);   // ftCo_Fall_Enter
}
static void n_phys(World *w, Entity *e) { melee_phys_ground_friction(w, e); }   // ft_80084F3C
static void airn_phys(World *w, Entity *e) { melee_phys_air_hitstun(w, e); }    // ft_80084EEC

// ref: ftPp_SpecialN_Coll: off the floor, the block he holds is dropped and he falls
static void n_coll(World *w, Entity *e)
{
    if (ground_run_off(w, e)) return;
    ice_drop(w, e);
    melee_fall_enter(w, e);
}
// ref: ftPp_SpecialAirN_Coll: a landing drops it too; the hop is his again, landing lag x8
static void airn_coll(World *w, Entity *e)
{
    if (!air_landed(w, e)) return;
    ice_drop(w, e);
    *ICV(w, e).airn_used = 0;
    *ICV(w, e).air_off = 0.0F;
    melee_landingfallspecial_enter(w, e, false, naf(w, e, A_AIRN_LAG));
}

// =====================================================================================================
// Down B: Blizzard (ref: ftpopospeciallw.c, itclimbersblizzard.c)
// =====================================================================================================

// itClimbersBlizzardAttributes
enum { BA_LIFE = 0x0, BA_SPEED = 0x4, BA_ACCEL = 0x8, BA_ANGLE_MIN = 0xC, BA_ANGLE_MAX = 0x10 };
// mv.pp.speciallw: x0 the countdown to the next piece, x4_b0 the cold air is blowing
enum { MV_LW_TIMER = 0x0, MV_LW_ON = 0x4 };

static bool blz_anim(World *w, Entity *it)
{
    (void)w;
    return tick_life(it);
}
static void blz_phys(World *w, Entity *it) { SELF(it).y += IATTR(w, it, BA_ACCEL); }
// ref: itClimbersBlizzard_UnkMotion0_Coll: it_8026D9A0, then a wall or a ceiling ends it
static bool blz_coll(World *w, Entity *it)
{
    u32 mask = melee_item_collide_air(w, it);
    return (mask & (SM_COLL_LWALL | SM_COLL_RWALL | SM_COLL_CEIL)) != 0;
}
static bool blz_destroy(World *w, Entity *it) { (void)w, (void)it; return true; }
static bool blz_reflected(World *w, Entity *it) { return ice_reflected(w, it); }
static const MeleeItemState kBlizzardStates[] = { { blz_anim, blz_phys, blz_coll } };
static const MeleeItemDef kBlizzard = {
    .kind = IT_BLIZZARD, .name = "iceclimber_blizzard", .states = kBlizzardStates, .nstates = 1,
    .dmg_dealt = blz_destroy, .reflected = blz_reflected, .clanked = blz_destroy, .absorbed = blz_destroy,
    .shield_bounced = blz_destroy, .hit_shield = blz_destroy, .draw_anim = true,
    .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE,
};

// ref: itClimbersBlizzard_Spawn + _802C2248: a piece leaves at a random angle between the attribute's two
static void blizzard_spawn(World *w, Entity *e, Vec3 pos)
{
    MeleeItemSpawn sp = { IT_BLIZZARD, e, v3(pos.x, pos.y, 0.0F), FACING(e), -1, false };
    Entity *it = melee_item_spawn(w, &sp);
    if (!it) return;
    f32 rnd = (f32)rng_gameplay(w, entity_index(w, it), "blizzard", 0) / 65536.0F;   // HSD_Randf
    f32 lo = IATTR(w, it, BA_ANGLE_MIN), hi = IATTR(w, it, BA_ANGLE_MAX);
    f32 t = ((hi - lo) * rnd) + lo;
    f32 ang = (melee_citem(it)->facing == 1.0F ? t : -t) - HALF_PI32;
    while (ang < 0.0F) ang = (f32)((f64)ang + 2.0 * MELEE_PI);
    while (ang > 2.0 * MELEE_PI) ang = (f32)((f64)ang - 2.0 * MELEE_PI);
    f32 speed = IATTR(w, it, BA_SPEED);
    SELF(it) = v3(speed * melee_cosf(ang), speed * melee_sinf(ang), 0.0F);
    melee_item_set_lifetime(w, it, IATTR(w, it, BA_LIFE));
    melee_item_set_state(w, it, 0);
    u8 phase = melee_world(w)->phase;
    melee_item_move(w, it);   // it_802750F8
    if (it->kind == SM_KIND_ARTICLE) melee_item_collide(w, it);
    melee_world(w)->phase = phase;
}

// ref: fn_80122D2C (accessory4_cb): every frame it blows a piece is made when the countdown is out
static void blizzard_cb(World *w, Entity *e)
{
    IcVars *v = FV(e);
    if (MV_I(e, MV_LW_ON)) {
        if (MV_I(e, MV_LW_TIMER) == 0) {
            Vec3 pos = melee_joint_point(w, e, 26 /* fp->parts[FtPart_L3rdNa]: a joint of the model (melee.ness.parts-by-joint) */, v3(0.0F, 0.0F, 0.0F));
            pos.x += af(w, e, A_BLZ_X) * FACING(e);
            pos.y += af(w, e, A_BLZ_Y);
            blizzard_spawn(w, e, pos);
            MV_I(e, MV_LW_TIMER) = (s32)af(w, e, A_BLZ_PERIOD);
        }
        MV_I(e, MV_LW_TIMER)--;
    }
    switch (CMD_VAR(e, 0)) {
    case 1:
        MV_I(e, MV_LW_ON) = 1;
        v->blizzard_on = 1;
        set_clean_cbs(e);
        CMD_VAR(e, 0) = 0;
        break;
    case 2:
        MV_I(e, MV_LW_ON) = 0;
        CMD_VAR(e, 0) = 0;
        break;
    default: break;
    }
}

// ref: ftPp_SpecialLw_Enter / ftPp_SpecialAirLw_Enter
static void lw_enter(World *w, Entity *e, bool air)
{
    H(e)->throw_flags = 0;
    CMD_VAR(e, 0) = 0;
    CMD_VAR(e, 3) = 0;
    melee_change_motion(w, e, air ? PP_AIRLW : PP_LW, MF_NONE, 0.0F, 1.0F, 0.0F);
    MV_I(e, MV_LW_TIMER) = 0;   // (the motion change clears the state's vars: set after, as the game's are set before and read back)
    MV_I(e, MV_LW_ON) = 0;
    melee_anim_step(w, e);
    H(e)->cb_accessory4 = CB_BLIZZARD;
}
static void special_lw(World *w, Entity *e) { lw_enter(w, e, false); }
static void special_air_lw(World *w, Entity *e) { lw_enter(w, e, true); }

static void lw_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    blizzard_end(w, e);
    melee_wait_enter(w, e, 0.0F);
}
static void airlw_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    blizzard_end(w, e);
    melee_fall_enter(w, e);
}
// ref: ftPp_SpecialLw_Coll_inline: the model leans with the floor when the script says
static void lw_lean(World *w, Entity *e)
{
    (void)w;
    if (CMD_VAR(e, 3)) set_rotx(e, FACING(e) * melee_atan2f(e->coll.floor_normal.x, e->coll.floor_normal.y));
    else set_rotx(e, 0.0F);
}
#define PP_LW_COLL_MF (MF_GROUND_AIR_COLL | MF_KEEP_GFX | (1u << 9))   // ftPp_MF_SpecialLw_Coll (KeepGfx | KeepSfx)
static void lw_coll(World *w, Entity *e)
{
    if (!ground_run_off(w, e)) {
        set_rotx(e, 0.0F);
        melee_ground_to_air(w, e, PP_AIRLW, PP_LW_COLL_MF);
        set_clean_cbs(e);
        H(e)->cb_accessory4 = CB_BLIZZARD;
        melee_clamp_air_drift(w, e);   // ftCommon_ClampAirDrift
    } else {
        lw_lean(w, e);
    }
}
// ref: fn_80122B54 — landing in the air state goes on in the ground one
static void airlw_coll(World *w, Entity *e)
{
    if (!air_landed(w, e)) return;
    melee_air_to_ground(w, e, PP_LW, PP_LW_COLL_MF);
    set_clean_cbs(e);
    lw_lean(w, e);
    H(e)->cb_accessory4 = CB_BLIZZARD;
}
static void lw_phys(World *w, Entity *e) { melee_phys_ground_friction(w, e); }
static void airlw_phys(World *w, Entity *e) { melee_phys_air_hitstun(w, e); }

// =====================================================================================================
// Side B: the Squall Hammer (ref: ftpopospecials.c, ftnanaspecials.c)
// =====================================================================================================

// ftIceClimberAttributes (the hammer's)
enum {
    A_S_AIRS1_VY = 0x20, A_S_AIRS2_VY = 0x24, A_S_VX = 0x28, A_S_AIR_VX = 0x2C, A_S_STICK_G = 0x30, A_S_STICK_A = 0x34,
    A_S_MAX_G = 0x38, A_S_MAX_A = 0x3C, A_S_THRESH = 0x40, A_S_WALL_MUL = 0x44, A_S_WALL_MIN = 0x48, A_S_GRAV1 = 0x4C,
    A_S_GRAV2 = 0x50, A_S_TERM1 = 0x54, A_S_TERM2 = 0x58, A_S_FALL_FRAMES = 0x5C, A_S_RISE1 = 0x60, A_S_RISE2 = 0x64,
    A_S_RISE_GAP = 0x68, A_S_SLOPE = 0x6C, A_S_END_LAG = 0x70, A_S_NANA_DIST = 0xD0, A_S_NANA_END_LAG = 0x12C,
};
// mv.pp.specials (ref: ftPopo/types.h ftPp_SpecialSVars): x4 (10) and x8 (the hammer's model) are not read here
enum { MV_S_FLOOR = 0xC, MV_S_PRESSES = 0x10, MV_S_GAP = 0x14, MV_S_FRAMES = 0x18, MV_S_STICK = 0x1C };
// Nana's own use of mv: the frames she has trailed behind (mv.pp.unk_80123954.x0)
enum { MV_NN_TRAIL = 0x0 };

// ftCollisionBox {12, 0, {-6, 6}, {6, 6}}: the hammer's ECB (ftNn_Unk2_803CDD60 / ftNn_Init_803CD820)
static const Diamond kHammerBox = { .top = 12.0F, .bottom = 0.0F, .side_y = 6.0F, .left = -6.0F, .right = 6.0F };

static bool s_paired(s32 ms) { return ms == PP_S2 || ms == PP_AIRS2; }

static Entity *popo_of(World *w, const Entity *e) { return player_body(w, e->fighter.port, 0); }
static Entity *nana_of(World *w, const Entity *e) { return player_body(w, e->fighter.port, 1); }

// Fighter.x1A5C: the partner that freezes with us in hitlag (melee_hit.c: MeleeHit.hitlag_partner), -1 none
static void link_hitlag(World *w, Entity *e, Entity *other) { H(e)->hitlag_partner = other ? entity_index(w, other) : -1; }
// ref: ftPp_SpecialS_8011F68C / ftNn_Init_801238E4 — both ends let go
static void unlink_hitlag(World *w, Entity *e)
{
    s32 o = H(e)->hitlag_partner;
    if (o >= 0 && o < SM_MAX_ENTITIES && H(&w->entities[o])->hitlag_partner == entity_index(w, e)) H(&w->entities[o])->hitlag_partner = -1;
    H(e)->hitlag_partner = -1;
}

// Fighter.x2070's x2071 nibble (the move word of the motion state)
static u32 ms_nibble(const World *w, const Entity *e) { return (melee_ms_x2070(w, e) >> 20) & 0xFu; }

// ref: ft_081B.c:ft_800849EC — mpCopyCollData(&popo->coll_data, &nana->coll_data): her collision is his
static void copy_coll(const Entity *src, Entity *dst)
{
    const MeleeExt *s = melee_cext(src);
    MeleeExt *d = X(dst);
    dst->coll = src->coll;
    d->ecb_desired = s->ecb_desired;
    d->coll_last = s->coll_last;
    d->coll_cur = s->coll_cur;
    d->env_flags = s->env_flags;
    d->ecb_locked = s->ecb_locked;
    d->ecb_lock = s->ecb_lock;
    d->ledge_left = s->ledge_left;
    d->ledge_right = s->ledge_right;
    d->coll_facing = s->coll_facing;
}

// ref: ftNn_Init_80123B3C / ftNn_Init_80123BF0 — Nana joins the hammer in the ground (359) or air (360) state
static void nana_join(World *w, Entity *n, bool air)
{
    clear_cmd_vars(n);
    set_clean_cbs(n);
    melee_change_motion(w, n, air ? PP_S_1 : PP_S_0, MF_NONE, 0.0F, 1.0F, 0.0F);
    set_clean_cbs(n);
    melee_anim_step(w, n);   // ftAnim_8006EBA4
    SACC(n).y = 0.0F;
    SELF(n).y = 0.0F;
}

// ref: ftNn_Init_80123954 — does Nana go along? Returns true when not (she is hurt, in a move of her own or too far),
// else she is put into the hammer state with his place and speeds, and false is returned. pp_air: the actor's
// ground_or_air.
static bool nana_unpaired(World *w, Entity *actor, bool pp_air)
{
    Entity *n = nana_of(w, actor), *p = popo_of(w, actor);
    if (!n || n->kind != SM_KIND_FIGHTER || !p) return true;
    u32 nib = ms_nibble(w, n);
    if (nib >= 1 && nib <= 13) {
        link_hitlag(w, n, NULL);
        return true;
    }
    f32 dd = af(w, n, A_S_NANA_DIST);
    f32 dx = n->posture.pos.x - p->posture.pos.x, dy = n->posture.pos.y - p->posture.pos.y;
    f32 limit = (f32)(s32)(1.0F * (dd * dd));   // (s32)(scale.y * dd * dd)
    if (!(dx * dx + dy * dy < limit)) {
        link_hitlag(w, n, NULL);
        return true;
    }
    bool n_air = n->situation != SM_GROUND;
    if (pp_air) {
        if (!n_air) melee_to_air(n);   // ftCommon_8007D5D4
        nana_join(w, n, true);
    } else {
        if (n_air) {
            copy_coll(p, n);
            melee_land_from_air(w, n);   // ftCommon_8007D7FC
        }
        nana_join(w, n, false);
    }
    MV_I(n, MV_NN_TRAIL) = 0;
    n->posture.pos = p->posture.pos;
    n->kin.ch[KIN_SELF] = p->kin.ch[KIN_SELF];
    GRV(n) = GRV(p);
    n->posture.facing = p->posture.facing;
    n->pose.bone[0].r[1] = (f32)(MELEE_PI_2 * (f64)n->posture.facing);   // ftPartSetRotY
    link_hitlag(w, n, p);
    return false;
}

// ref: ftPp_SpecialS_Enter (inlineA2 / inlineB0, then the callbacks and the animation's first step)
static void s_enter(World *w, Entity *e, bool air)
{
    clear_cmd_vars(e);
    MV_F(e, 0x0) = 0.0F;
    MV_I(e, 0x4) = 10;
    MV_I(e, MV_S_FLOOR) = 0;
    MV_I(e, 0x8) = 0;
    MV_I(e, MV_S_PRESSES) = 0;
    MV_I(e, MV_S_GAP) = ai(w, e, A_S_RISE_GAP);
    MV_I(e, MV_S_FRAMES) = 0;
    MV_F(e, MV_S_STICK) = 0.0F;
    bool solo = nana_unpaired(w, e, e->situation != SM_GROUND);
    if (!air) {
        melee_change_motion(w, e, solo ? PP_S1 : PP_S2, MF_NONE, 0.0F, 1.0F, 0.0F);
        link_hitlag(w, e, solo ? NULL : nana_of(w, e));
        SELF(e).y = 0.0F;
        f32 vx = af(w, e, A_S_VX) * FACING(e);
        SELF(e).x = vx;
        GRV(e) = vx;
    } else {
        melee_change_motion(w, e, solo ? PP_AIRS1 : PP_AIRS2, MF_NONE, 0.0F, 1.0F, 0.0F);
        link_hitlag(w, e, solo ? NULL : nana_of(w, e));
        SELF(e).y = af(w, e, solo ? A_S_AIRS1_VY : A_S_AIRS2_VY);
        SELF(e).x = af(w, e, A_S_AIR_VX) * FACING(e);
    }
    set_clean_cbs(e);
    melee_anim_step(w, e);   // ftAnim_8006EBA4
    set_clean_cbs(e);
}
static void special_s(World *w, Entity *e) { s_enter(w, e, false); }
static void special_air_s(World *w, Entity *e) { s_enter(w, e, true); }

// ref: ftPp_SpecialS_8011F68C (the hammer's cleaning): the model upright (its hitlag links are presentation here)
static void squall_end(World *w, Entity *e)
{
    set_rotx(e, 0.0F);
    unlink_hitlag(w, e);
}

// the end of the hammer: the callbacks go (resetAnim / inline0)
static void s_done(World *w, Entity *e)
{
    H(e)->cb_take_dmg = MCB_NONE;
    H(e)->hitlag_partner = -1;   // x1A5C = NULL (inline0 / resetAnim)
    (void)w;
}

// ref: ftPp_SpecialS1_Anim / S2_Anim / AirS1_Anim / AirS2_Anim — a paired hammer also ends with Nana's leaving hers
// (ftNn_Init_80123B10)
static void s_end_air(World *w, Entity *e, bool paired)
{
    if (paired) {
        set_rotx(e, 0.0F);
        unlink_hitlag(w, e);
    }
    s_done(w, e);
    f32 lag = af(w, e, A_S_END_LAG);
    if (lag == 0.0F) {
        melee_fall_enter(w, e);
    } else {
        melee_to_air_all_jumps(w, e);   // ftCommon_8007D60C
        melee_fallspecial_enter(w, e, 1, 0, true, 1.0F, lag);
    }
}
static bool nana_left_hammer(World *w, Entity *e)   // ftNn_Init_80123B10(Player_GetEntityAtIndex(idx, 1))
{
    Entity *n = nana_of(w, e);
    if (!n) return true;
    return !(n->sm.id == PP_S_0 || n->sm.id == PP_S_1);
}
static void s1_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    s_done(w, e);
    melee_wait_enter(w, e, 0.0F);
}
static void s2_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e) && !nana_left_hammer(w, e)) return;
    set_rotx(e, 0.0F);
    unlink_hitlag(w, e);
    s_done(w, e);
    melee_wait_enter(w, e, 0.0F);
}
static void airs1_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    s_end_air(w, e, false);
}
static void airs2_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e) && !nana_left_hammer(w, e)) return;
    s_end_air(w, e, true);
}

// ref: ftPp_SpecialS1_IASA .. AirS2_IASA — the stick, when past the threshold, scales into the push
static void s_iasa(World *w, Entity *e)
{
    bool air = e->situation != SM_GROUND;
    if (sm_absf(LSX(e)) >= af(w, e, A_S_THRESH)) MV_F(e, MV_S_STICK) = LSX(e) * af(w, e, air ? A_S_STICK_A : A_S_STICK_G);
    else MV_F(e, MV_S_STICK) = 0.0F;
}

// ref: ftCommon_CalcGroundAccel_AccelToVel / ftCommon_CalcSelfAccel_AccelToVel
static f32 accel_to_vel(f32 vel, f32 accel, f32 target)
{
    if (target == 0.0F) return -vel;
    if (!(vel * accel < 0.0F)) {
        if (accel > 0.0F) {
            if (vel + accel > target) accel = target - vel;
        } else if (vel + accel < target) {
            accel = target - vel;
        }
    }
    return accel;
}
static void clamp_self_x(Entity *e, f32 max)   // ftCommon_ClampSelfVelX
{
    if (SELF(e).x < -max) SELF(e).x = -max;
    else if (SELF(e).x > max) SELF(e).x = max;
}
static void clamp_gr(Entity *e, f32 max)   // ftCommon_ClampGroundVel
{
    if (GRV(e) < -max) GRV(e) = -max;
    else if (GRV(e) > max) GRV(e) = max;
}

// The B presses that lift (Phys): the script's cmd var 2 lets a press count, the gap is x68 frames
static void s_count_presses(World *w, Entity *e)
{
    MV_I(e, MV_S_GAP) += 1;
    if (CMD_VAR(e, 2) != 0 && (IN(e)->pressed & PAD_B)) MV_I(e, MV_S_PRESSES) += 1;
    (void)w;
}
static bool s_rise_now(World *w, Entity *e)
{
    return MV_I(e, MV_S_PRESSES) != 0 && MV_I(e, MV_S_GAP) > ai(w, e, A_S_RISE_GAP);
}

// ref: ftPp_SpecialS1_Phys / S2_Phys
static void s_phys(World *w, Entity *e)
{
    bool paired = s_paired(e->sm.id);
    f32 max = af(w, e, A_S_MAX_G);
    if (CMD_VAR(e, 0) == 0 && MV_F(e, MV_S_STICK) != 0.0F) {
        f32 target = MV_F(e, MV_S_STICK) > 0.0F ? max : -max;
        GACC1(e) = accel_to_vel(GRV(e), MV_F(e, MV_S_STICK), target);
        GACC1(e) += af(w, e, A_S_SLOPE) * e->coll.floor_normal.x;
        clamp_gr(e, max);
        melee_self_from_ground(w, e);
    } else {
        melee_gr_deaccel(e, ATTR(w, e, ground_friction));
        clamp_gr(e, max);
        melee_self_from_ground(w, e);
    }
    s_count_presses(w, e);
    if (s_rise_now(w, e)) {
        melee_to_air(e);   // ftCommon_8007D5D4
        SACC(e).x = GACC1(e);
        melee_change_motion(w, e, paired ? PP_AIRS2 : PP_AIRS1, MF_GROUND_AIR_COLL | MF_KEEP_GFX | MF_SKIP_HIT | (1u << 9),
                            X(e)->anim_frame, 1.0F, 0.0F);
        set_clean_cbs(e);
        clamp_self_x(e, af(w, e, A_S_MAX_A));
        SELF(e).y += af(w, e, paired ? A_S_RISE2 : A_S_RISE1);
        MV_I(e, MV_S_PRESSES) = 0;
        MV_I(e, MV_S_GAP) = 0;
    }
    MV_I(e, MV_S_FRAMES) += 1;
}
// ref: ftPp_SpecialAirS1_Phys / AirS2_Phys
static void airs_phys(World *w, Entity *e)
{
    bool paired = s_paired(e->sm.id);
    s_count_presses(w, e);
    if (s_rise_now(w, e)) {
        SELF(e).y += af(w, e, paired ? A_S_RISE2 : A_S_RISE1);
        MV_I(e, MV_S_PRESSES) = 0;
        MV_I(e, MV_S_GAP) = 0;
    }
    MV_I(e, MV_S_FRAMES) += 1;
    if ((f32)MV_I(e, MV_S_FRAMES) < af(w, e, A_S_FALL_FRAMES))
        melee_fall_step(e, af(w, e, paired ? A_S_GRAV2 : A_S_GRAV1), af(w, e, paired ? A_S_TERM2 : A_S_TERM1));
    else
        melee_fall_basic(w, e);
    if (CMD_VAR(e, 0) == 0 && MV_F(e, MV_S_STICK) != 0.0F) {
        f32 max = af(w, e, A_S_MAX_A);
        SACC(e).x = accel_to_vel(SELF(e).x, MV_F(e, MV_S_STICK), MV_F(e, MV_S_STICK) > 0.0F ? max : -max);
    } else {
        melee_self_deaccel(e, ATTR(w, e, aerial_friction));   // ftCommon_CalcSelfAccel_DeaccelAir
    }
}

// the model leans with the floor when the script says (inline2)
static void s_lean(World *w, Entity *e)
{
    (void)w;
    if (CMD_VAR(e, 3) != 0 && MV_I(e, MV_S_FLOOR) != 0)
        set_rotx(e, FACING(e) * melee_atan2f(e->coll.floor_normal.x, e->coll.floor_normal.y));
    else
        set_rotx(e, 0.0F);
}
// a wall in front reflects the push (the walls' bounce, Coll)
static void s_wall_bounce(World *w, Entity *e, f32 *vel)
{
    bool wall = false;
    u32 env = X(e)->env_flags;
    if (*vel != 0.0F) wall = (*vel > 0.0F ? (env & MELEE_COLLIDE_LWALL_MASK) : (env & MELEE_COLLIDE_RWALL_MASK)) != 0;
    if (!wall) return;
    if (sm_absf(*vel) < af(w, e, A_S_WALL_MIN)) *vel = *vel > 0.0F ? -af(w, e, A_S_WALL_MIN) : af(w, e, A_S_WALL_MIN);
    else *vel *= -af(w, e, A_S_WALL_MUL);
}
#define PP_S_COLL_MF (MF_GROUND_AIR_COLL | MF_KEEP_GFX | MF_SKIP_HIT | (1u << 9))   // ftPp_MF_SpecialS_Coll

// ref: ftPp_SpecialS1_Coll / S2_Coll — off the floor the hammer goes on in the air
static void s_coll(World *w, Entity *e)
{
    bool paired = s_paired(e->sm.id);
    Diamond box = kHammerBox;
    bool on = melee_env_ground_box(w, e, MELEE_GROUND_RUN_OFF, &box);   // ft_80082888
    s_wall_bounce(w, e, &GRV(e));
    if (!on) {
        melee_to_air(e);
        SACC(e).x = GACC1(e);
        melee_change_motion(w, e, paired ? PP_AIRS2 : PP_AIRS1, PP_S_COLL_MF, X(e)->anim_frame, 1.0F, 0.0F);
        set_clean_cbs(e);
        clamp_self_x(e, af(w, e, A_S_MAX_A));
        MV_I(e, MV_S_FLOOR) = 0;
    } else {
        MV_I(e, MV_S_FLOOR) = 1;
    }
    s_lean(w, e);
    set_clean_cbs(e);
}
// ref: ftPp_SpecialAirS1_Coll / AirS2_Coll — landing goes on in the ground state
static void airs_coll(World *w, Entity *e)
{
    bool paired = s_paired(e->sm.id);
    Diamond box = kHammerBox;
    bool landed = melee_env_air_box(w, e, 0, true, &box);   // ft_800824A0
    s_wall_bounce(w, e, &SELF(e).x);
    if (landed) {
        melee_air_to_ground(w, e, paired ? PP_S2 : PP_S1, PP_S_COLL_MF);
        set_clean_cbs(e);
        SACC(e).y = 0.0F;
        SELF(e).y = 0.0F;
        clamp_gr(e, af(w, e, A_S_MAX_G));
        MV_I(e, MV_S_FLOOR) = 1;
    } else {
        MV_I(e, MV_S_FLOOR) = 0;
    }
    s_lean(w, e);
    set_clean_cbs(e);
}

// --- Nana's half (ref: ftnanaspecials.c: ftPp_SpecialS_0_* / ftPp_SpecialS_1_*) ----------------------------------

static bool popo_in_hammer2(const Entity *p) { return p && s_paired(p->sm.id); }   // !ftPp_SpecialS_8011F964

// ref: ftPp_SpecialS_0_Anim / _1_Anim — her animation is his while he hammers; when he is done she is
static void nana_s_anim(World *w, Entity *n)
{
    Entity *p = popo_of(w, n);
    if (popo_in_hammer2(p)) {
        X(n)->anim_frame = X(p)->anim_frame;
        return;
    }
    set_rotx(n, 0.0F);   // ftNn_Init_801238E4
    unlink_hitlag(w, n);
    H(n)->cb_take_dmg = MCB_NONE;
    if (n->sm.id == PP_S_0) {
        melee_wait_enter(w, n, 0.0F);
    } else {
        f32 lag = af(w, n, A_S_NANA_END_LAG);
        if (lag == 0.0F) {
            melee_fall_enter(w, n);
        } else {
            melee_to_air_all_jumps(w, n);
            melee_fallspecial_enter(w, n, 1, 0, true, 1.0F, lag);
        }
    }
}
// ref: ftPp_SpecialS_0_Phys / _1_Phys — his speeds and facing
static void nana_s_phys(World *w, Entity *n)
{
    (void)w;
    Entity *p = popo_of(w, n);
    if (!p) return;
    n->kin.ch[KIN_SELF] = p->kin.ch[KIN_SELF];
    n->kin.ch[KIN_GAME1] = p->kin.ch[KIN_GAME1];
    GRV(n) = GRV(p);
    GACC1(n) = GACC1(p);
    n->posture.facing = p->posture.facing;
    n->pose.bone[0].r[1] = (f32)(MELEE_PI_2 * (f64)n->posture.facing);
}
// ref: ftPp_SpecialS_0_Coll / _1_Coll — in his place while his script holds hands, behind him once it lets go
static void nana_s_coll(World *w, Entity *n)
{
    Entity *p = popo_of(w, n);
    if (!p) return;
    bool air = n->sm.id == PP_S_1;
    if (popo_in_hammer2(p) && !CMD_VAR(p, 1)) {
        n->posture.pos = p->posture.pos;
        copy_coll(p, n);
        if ((n->situation != SM_GROUND) != (p->situation != SM_GROUND))
            melee_change_motion(w, n, air ? PP_S_0 : PP_S_1, PP_S_COLL_MF, X(n)->anim_frame, 1.0F, 0.0F);
        n->situation = p->situation;
    } else {
        s32 *trail = &MV_I(n, MV_NN_TRAIL);
        (*trail)++;
        if (*trail > 5) *trail = 5;
        n->posture.pos.x = -((1.5F * ((f32)*trail * FACING(n))) - p->posture.pos.x);
        Diamond box = kHammerBox;
        if (!air) {
            if (!melee_env_ground_box(w, n, MELEE_GROUND_RUN_OFF, &box)) {   // ft_80082888: off the floor
                clear_cmd_vars(n);
                set_clean_cbs(n);
                melee_to_air(n);
                melee_change_motion(w, n, PP_S_1, PP_S_COLL_MF, X(n)->anim_frame, 1.0F, 0.0F);
                set_clean_cbs(n);
            }
        } else if (melee_env_air_box(w, n, 0, true, &box)) {   // ft_800824A0: landed
            clear_cmd_vars(n);
            set_clean_cbs(n);
            melee_land_from_air(w, n);   // ftCommon_8007D7FC
            SELF(n).y = 0.0F;
            melee_change_motion(w, n, PP_S_0, PP_S_COLL_MF, X(n)->anim_frame, 1.0F, 0.0F);
            set_clean_cbs(n);
        }
    }
    set_rotx(n, p->pose.bone[0].r[0]);   // ftPartSetRotX(nana, 0, ftPartGetRotX(popo, 0))
    set_clean_cbs(n);
}

// ref: ftcommon.c:ftCommon_CalcSelfAccel_DriftSimple — the stick drifts the fighter in the air
static void drift_simple(World *w, Entity *e, f32 threshold, f32 accel_max, f32 target_max)
{
    f32 accel = 0.0F, target = 0.0F;
    if (sm_absf(LSX(e)) >= threshold) {
        accel = LSX(e) * accel_max;
        target = LSX(e) * target_max;
    }
    melee_self_accel_to_vel(w, e, SELF(e).x, accel, target, ATTR(w, e, aerial_friction));
}

// =====================================================================================================
// Up B: Belay (ref: ftpopospecialhi.c, ftnanaspecialhi.c, itclimbersstring.c)
// =====================================================================================================
// Popo throws his partner up by the rope and is pulled after her. Nana, when in reach, waits in his hand (SpecialHi_0), is
// thrown (SpecialHi_4) and falls helpless; alone he does a short rise of his own (HiStart_1 / HiThrow_1).

// ftIceClimberAttributes (Popo's Belay, then Nana's flight)
enum {
    A_H_END_MOB = 0x74, A_H_END_LAG = 0x78, A_H_RANGE = 0x7C, A_H_THRESH = 0x80, A_H_DIV_X = 0x84, A_H_DIV_Y = 0x88,
    A_H_G0 = 0x8C, A_H_T0 = 0x90, A_H_PULL_BASE = 0x94, A_H_PULL_DIV = 0x98, A_H_G2 = 0x9C, A_H_T2 = 0xA0,
    A_H_S1_VY = 0xA4, A_H_G1 = 0xA8, A_H_T1 = 0xAC, A_H_DRIFT_A = 0xB0, A_H_DRIFT_M = 0xB4,
    A_N_END_MOB = 0x130, A_N_END_LAG = 0x134, A_N_THRESH = 0x138, A_N_SPEED = 0x13C, A_N_ANGLE = 0x140, A_N_G = 0x144,
    A_N_T = 0x148, A_N_WALL = 0x14C,
};
// mv.pp.unk_80123954.x0: the frames of the Belay counted for the rope's script (Popo)
enum { MV_HI_COUNT = 0x0 };
#define PP_HI_COLL_MF (MF_GROUND_AIR_COLL | MF_KEEP_GFX | MF_SKIP_HIT)   // ftPp_MF_SpecialHi_Coll
// the rope's events (itClimbersStringAttributes x18, x1C, x20 are the item's own: presentation); the counts that matter here
enum { ROPE_SPAWN = 8, ROPE_LAST = 0x53 };

// ref: ft_081B.c:ft_800827A0 (ground, stops at edges)
static bool ground_stop(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_STOP, 5); }
// ref: ft_CheckGroundAndLedge(gobj, facing): true when it landed; else the ledge it found is taken by melee_cliff_catch
static bool air_landed_ledge(World *w, Entity *e)
{
    return melee_env_air(w, e, X(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE, true);
}

// ref: ftPp_SpecialS_80121164 / ftPp_SpecialS_8012114C — the rope goes (it is presentation: a cosmetic item)
static void rope_drop(World *w, Entity *e)
{
    (void)w;
    if (!FV(e)->rope) return;
    FV(e)->rope = 0;
    H(e)->cb_take_dmg = MCB_NONE;
}

// ref: ftPp_SpecialS_801210C8 — at the rope's frame the string item is made (an item serial; the string is drawn, never hit),
// held from L4thNb. Returns false if there was no room for it.
static bool rope_spawn(World *w, Entity *e)
{
    MeleeItemSpawn sp = { IT_STRING, e, e->posture.pos, FACING(e), -1, false };
    melee_item_spawn(w, &sp);   // a cosmetic kind: takes its serial
    FV(e)->rope = 1;
    set_clean_cbs(e);
    return true;
}

// ref: ftPp_SpecialS_80120FE0 — the rope's script, by the frame count: made at 8, undone at 0x53. True when it ended the move.
static bool rope_events(World *w, Entity *e)
{
    s32 cmd = MV_I(e, MV_HI_COUNT);
    if (cmd > ROPE_SPAWN && cmd <= ROPE_LAST) {
        if (!FV(e)->rope) return false;
        if (cmd == ROPE_LAST) rope_drop(w, e);   // it_802C2750
    } else if (cmd == ROPE_SPAWN) {
        if (!rope_spawn(w, e)) {
            melee_wait_enter(w, e, 0.0F);
            return true;
        }
    }
    return false;
}

// --- Nana ---------------------------------------------------------------------------------------------------------

// ref: ftNn_Init_8012309C — she is in her flight or landing (SpecialHi_1 .. 5)
static bool nana_thrown(const Entity *n) { return n && n->kind == SM_KIND_FIGHTER && n->sm.id >= PP_HI_1 && n->sm.id <= PP_HI_5; }

// ref: ftNn_Init_801232A4 (with ftNn_Init_801233F8): she goes up with Popo's rope, facing his way
static void nana_hi_start(World *w, Entity *n)
{
    Entity *p = popo_of(w, n);
    if (p) n->posture.facing = p->posture.facing;
    if (n->situation == SM_GROUND) melee_to_air_all_jumps(w, n);   // ftCommon_8007D60C
    else n->fighter.jumps_used = ATTR(w, n, max_jumps);
    melee_change_motion(w, n, PP_HI_0, MF_NONE, 0.0F, 1.0f, 0.0F);
    CMD_VAR(n, 0) = 0;
    H(n)->no_cape_turn = 1;   // x2222_b2
}

// ref: ftNn_Init_8012300C — can she be taken? (not hurt, not in hitlag, her move free); if so she is, and true is returned
static bool nana_take(World *w, Entity *n)
{
    if (!n || n->kind != SM_KIND_FIGHTER || H(n)->in_hitlag) return false;
    switch (ms_nibble(w, n)) {
    case 1: case 3: case 4: case 5: case 6: case 7: case 8: case 10: case 11: case 12: case 13: return false;
    default: break;
    }
    nana_hi_start(w, n);
    return true;
}

// ref: ftNn_Init_801230D0 — while Popo throws, she is held where his right hand is; false when he is not in the move
static bool nana_hi0_hold(World *w, Entity *n)
{
    Entity *p = popo_of(w, n);
    if (!p) return true;
    if (p->sm.id < PP_HISTART0 || p->sm.id > PP_AIRHISTART0) return false;
    if (n->posture.facing != p->posture.facing) {
        n->posture.facing = p->posture.facing;
        n->pose.bone[0].r[1] = (f32)(MELEE_PI_2 * (f64)n->posture.facing);
    }
    Vec3 hand = melee_joint_point(w, p, 47 /* fp->parts[FtPart_R4thNb] */, v3(0.0F, 0.0F, 0.0F));
    Vec3 mine = melee_joint_point(w, n, 2 /* fp->parts[FtPart_XRotN] */, v3(0.0F, 0.0F, 0.0F));
    Vec3 off = v3_sub(n->posture.pos, mine);
    n->posture.pos = v3_add(hand, off);
    if (H(p)->in_hitlag) melee_set_anim_rate(n, 0.0F);
    else if (X(n)->anim_rate != X(p)->anim_rate) melee_set_anim_rate(n, X(p)->anim_rate);
    return true;
}

// ref: ftPp_SpecialHi_0_Anim / _Phys: at the end of her wait she flies: his coll copied, a launch at x13C along x140
static void nana_hi0_anim(World *w, Entity *n)
{
    if (melee_anim_remaining(n)) return;
    Entity *p = popo_of(w, n);
    if (p) copy_coll(p, n);   // ft_800849EC
    f32 sp = af(w, n, A_N_SPEED), ang = af(w, n, A_N_ANGLE);
    SELF(n).x = FACING(n) * (sp * melee_cosf(ang));
    SELF(n).y = sp * melee_sinf(ang);
    n->posture.pos.x += 4.0F * FACING(n) * 1.0F;
    n->posture.pos.y += 7.0F * 1.0F;
    melee_change_motion(w, n, PP_HI_4, MF_NONE, 0.0F, 1.0F, 0.0F);
}
static void nana_hi0_phys(World *w, Entity *n)
{
    if (!nana_hi0_hold(w, n)) {
        n->posture.pos.x = -((8.0F * FACING(n)) - n->posture.pos.x);
        melee_fall_enter(w, n);
    }
}
static void nana_hi1_anim(World *w, Entity *n)
{
    if (!melee_anim_remaining(n)) melee_wait_enter(w, n, 0.0F);
}
static void nana_hi1_coll(World *w, Entity *n)
{
    if (ground_stop(w, n)) return;
    melee_to_air_all_jumps(w, n);   // ft_800827A0 false: ftNn_Init_80123720
    melee_change_motion(w, n, PP_HI_4, 0x0C4C508Au, X(n)->anim_frame, 1.0F, 0.0F);
}
static void nana_hi4_anim(World *w, Entity *n)
{
    if (!melee_anim_remaining(n)) melee_fallspecial_enter(w, n, 0, 1, false, af(w, n, A_N_END_MOB), af(w, n, A_N_END_LAG));
}
static void nana_hi4_phys(World *w, Entity *n)
{
    melee_fall_step(n, af(w, n, A_N_G), af(w, n, A_N_T));
    if (sm_absf(LSX(n)) > af(w, n, A_N_THRESH)) drift_simple(w, n, 0.0F, ATTR(w, n, air_drift_stick_mul) * af(w, n, A_H_DRIFT_A),
                                                              ATTR(w, n, air_drift_max) * af(w, n, A_H_DRIFT_M));
    else if (SELF(n).y < 0.0F) melee_self_deaccel(n, ATTR(w, n, aerial_friction));
}
static void nana_hi4_coll(World *w, Entity *n)
{
    if (air_landed(w, n)) {
        melee_air_to_ground(w, n, PP_HI_1, PP_HI_COLL_MF);
        return;
    }
    u32 env = X(n)->env_flags;
    if ((env & MELEE_COLLIDE_LWALL_MASK) && SELF(n).x > 0.0F) {
        SELF(n).x *= -1.0F * af(w, n, A_N_WALL);
        n->posture.facing = -n->posture.facing;
        n->pose.bone[0].r[1] = (f32)(MELEE_PI_2 * (f64)n->posture.facing);
        return;
    }
    if ((env & MELEE_COLLIDE_RWALL_MASK) && SELF(n).x < 0.0F) {
        SELF(n).x *= -1.0F * af(w, n, A_N_WALL);
        n->posture.facing = -n->posture.facing;
        n->pose.bone[0].r[1] = (f32)(MELEE_PI_2 * (f64)n->posture.facing);
        return;
    }
    if (env & (MELEE_COLLIDE_CEIL_PUSH | MELEE_COLLIDE_CEIL_HUG)) SELF(n).y = 0.0F;
}

// --- Popo ---------------------------------------------------------------------------------------------------------

// ref: ftPp_SpecialHi_Enter / ftPp_SpecialAirHi_Enter
static void hi_enter(World *w, Entity *e, bool air)
{
    if (!air) {
        GRV(e) /= af(w, e, A_H_DIV_X);
    } else {
        SELF(e).x /= af(w, e, A_H_DIV_X);
        SELF(e).y /= af(w, e, A_H_DIV_Y);
    }
    melee_change_motion(w, e, air ? PP_AIRHISTART0 : PP_HISTART0, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);   // ftAnim_8006EBA4
    if (air) e->fighter.jumps_used = ATTR(w, e, max_jumps);
    CMD_VAR(e, 2) = CMD_VAR(e, 1) = CMD_VAR(e, 0) = 0;
    MV_I(e, MV_HI_COUNT) = 1;
    FV(e)->x223C = 0;
    FV(e)->hand = v3(0.0F, 0.0F, 0.0F);
}
static void special_hi(World *w, Entity *e) { hi_enter(w, e, false); }
static void special_air_hi(World *w, Entity *e) { hi_enter(w, e, true); }

// ref: checkNanaInRange (ftpopospecialhi.c)
static bool nana_in_range(World *w, Entity *e)
{
    Entity *n = nana_of(w, e);
    if (!n || n->kind != SM_KIND_FIGHTER) return false;
    f32 dx = e->posture.pos.x - n->posture.pos.x, dy = e->posture.pos.y - n->posture.pos.y;
    return sm_sqrtf(dx * dx + dy * dy) < af(w, e, A_H_RANGE) && nana_take(w, n);
}

static void hi_count(World *w, Entity *e)   // incrementMvAndCheck
{
    MV_I(e, MV_HI_COUNT)++;
    rope_events(w, e);
}

// ref: ftPp_SpecialHiStart_0_Anim / ftPp_SpecialAirHiStart_0_Anim
static void histart0_anim(World *w, Entity *e)
{
    bool air = e->sm.id == PP_AIRHISTART0;
    if (CMD_VAR(e, 2) != 0) {
        CMD_VAR(e, 2) = 0;
        if (!nana_in_range(w, e)) {
            // ftPp_SpecialHi_80122098 / 801220D4: the same animation goes on as the partnerless Belay
            melee_change_motion(w, e, air ? PP_AIRHISTART1 : PP_HISTART1, MF_NONE, X(e)->anim_frame, 1.0F, 0.0F);
            return;
        }
        H(e)->no_cape_turn = 1;   // x2222_b2
    }
    if (!melee_anim_remaining(e)) melee_change_motion(w, e, air ? PP_AIRHITHROW0 : PP_HITHROW0, MF_NONE, 0.0F, 1.0F, 0.0F);
    else hi_count(w, e);
}
// ref: ftPp_SpecialHiStart_0_IASA: the stick turns him (cmd var 0)
static void histart0_iasa(World *w, Entity *e)
{
    if (CMD_VAR(e, 0) == 0) return;
    CMD_VAR(e, 0) = 0;
    if (sm_absf(LSX(e)) > af(w, e, A_H_THRESH)) {
        melee_update_facing(e);
        e->pose.bone[0].r[1] = (f32)(MELEE_PI_2 * (f64)e->posture.facing);
    }
}
// Nana's hand is where the rope's far end is (u.pp.x2240: presentation); the physics are the ground's or the air's
static void hi_ground_phys(World *w, Entity *e) { melee_phys_ground_friction(w, e); }
static void hi_air_phys0(World *w, Entity *e)
{
    melee_fall_step(e, af(w, e, A_H_G0), af(w, e, A_H_T0));
    melee_self_deaccel(e, ATTR(w, e, aerial_friction));   // ftCommon_CalcSelfAccel_DeaccelAir
}
// the ground coll shared by all ground Belay states: off the floor it goes on in the air state `air_ms`
static void hi_ground_coll(World *w, Entity *e, s32 air_ms)
{
    if (ground_stop(w, e)) return;
    melee_to_air_all_jumps(w, e);   // ftCommon_8007D60C
    melee_change_motion(w, e, air_ms, 0x0C4C508Au, X(e)->anim_frame, 1.0F, 0.0F);
}
// the air coll: landing goes on in the ground state `ground_ms`; else a ledge may be caught
static void hi_air_coll(World *w, Entity *e, s32 ground_ms)
{
    if (air_landed_ledge(w, e)) {
        melee_air_to_ground(w, e, ground_ms, PP_HI_COLL_MF);
        return;
    }
    melee_cliff_catch(w, e);
}
static void histart0_coll(World *w, Entity *e) { hi_ground_coll(w, e, PP_AIRHISTART0); }
static void airhistart0_coll(World *w, Entity *e) { hi_air_coll(w, e, PP_HISTART0); }

// ref: ftPp_SpecialHi_8012280C — Nana has flown: Popo is pulled after her
static void hi_pull(World *w, Entity *e)
{
    if (e->situation == SM_GROUND) melee_to_air_all_jumps(w, e);
    else e->fighter.jumps_used = ATTR(w, e, max_jumps);
    // ftPp_SpecialS_80120E68: toward her, from three units behind her and five over, scaled by the distance
    Entity *n = nana_of(w, e);
    if (n) {
        Vec3 v = v3(n->posture.pos.x - e->posture.pos.x, n->posture.pos.y - e->posture.pos.y, 0.0F);
        v.x = -((3.0F * FACING(n)) - v.x);
        v.y += 5.0F;
        f32 len = sm_sqrtf(v.x * v.x + v.y * v.y);   // lbVector_Normalize
        if (len != 0.0F) v.x /= len, v.y /= len;
        f32 dx = e->posture.pos.x - n->posture.pos.x, dy = e->posture.pos.y - n->posture.pos.y;
        f32 dist = sm_sqrtf(dx * dx + dy * dy) / af(w, e, A_H_PULL_DIV);
        v.x *= af(w, e, A_H_PULL_BASE) + dist;
        v.y *= af(w, e, A_H_PULL_BASE) + dist;
        SELF(e) = v;
        e->posture.facing = v.x > 0.0F ? 1 : -1;
    }
    melee_change_motion(w, e, PP_AIRHITHROW2, MF_NONE, 0.0F, 1.0F, 0.0F);
}

// ref: ftPp_SpecialHiThrow_0_Anim / ftPp_SpecialAirHiThrow_0_Anim
static void hithrow0_anim(World *w, Entity *e)
{
    bool air = e->sm.id == PP_AIRHITHROW0;
    if (!melee_anim_remaining(e)) {
        if (air) melee_fallspecial_enter(w, e, 0, 1, false, af(w, e, A_H_END_MOB), af(w, e, A_H_END_LAG));
        else melee_wait_enter(w, e, 0.0F);
    }
    if (CMD_VAR(e, 1) != 0) {
        CMD_VAR(e, 1) = 0;
        if (nana_thrown(nana_of(w, e))) {
            hi_pull(w, e);
            return;
        }
    }
    hi_count(w, e);
}
static void hithrow0_coll(World *w, Entity *e) { hi_ground_coll(w, e, PP_AIRHITHROW0); }
static void airhithrow0_coll(World *w, Entity *e) { hi_air_coll(w, e, PP_HITHROW0); }

// ref: ftPp_SpecialHiThrow2_Anim / ftPp_SpecialAirHiThrow2_Anim
static void hithrow2_anim(World *w, Entity *e)
{
    bool air = e->sm.id == PP_AIRHITHROW2;
    if (!melee_anim_remaining(e)) {
        if (air) melee_fallspecial_enter(w, e, 0, 1, false, af(w, e, A_H_END_MOB), af(w, e, A_H_END_LAG));
        else melee_wait_enter(w, e, 0.0F);
    } else {
        hi_count(w, e);
    }
}
static void hithrow2_coll(World *w, Entity *e) { hi_ground_coll(w, e, PP_AIRHITHROW2); }
// ref: ftPp_SpecialAirHiThrow2_Phys: his own gravity pair and the stick's drift
static void airhithrow2_phys(World *w, Entity *e)
{
    melee_fall_step(e, af(w, e, A_H_G2), af(w, e, A_H_T2));
    if (sm_absf(LSX(e)) > af(w, e, A_H_THRESH)) drift_simple(w, e, 0.0F, ATTR(w, e, air_drift_stick_mul) * af(w, e, A_H_DRIFT_A),
                                                              ATTR(w, e, air_drift_max) * af(w, e, A_H_DRIFT_M));
    else if (SELF(e).y < 0.0F) melee_self_deaccel(e, ATTR(w, e, aerial_friction));
}
static void airhithrow2_coll(World *w, Entity *e)
{
    if (air_landed_ledge(w, e)) {
        melee_landingfallspecial_enter(w, e, false, af(w, e, A_H_END_LAG));
        return;
    }
    if (melee_cliff_catch(w, e)) return;
    u32 env = X(e)->env_flags;
    if ((env & 0x3F) && SELF(e).x > 0.0F) {
        SELF(e).x = 0.0F;
    } else if ((env & 0xFC0) && SELF(e).x < 0.0F) {
        SELF(e).x = 0.0F;
    } else if (env & 0x6000) {
        SELF(e).y = 0.0F;
        melee_fallspecial_enter(w, e, 0, 1, false, af(w, e, A_H_END_MOB), af(w, e, A_H_END_LAG));
    }
}

// ref: ftPp_SpecialHiStart_1 / ftPp_SpecialAirHiStart_1: the Belay without a partner, the rise in two halves
static void histart1_anim(World *w, Entity *e)
{
    bool air = e->sm.id == PP_AIRHISTART1;
    if (air && CMD_VAR(e, 2) != 0) {
        CMD_VAR(e, 2) = 0;
        SELF(e).y = af(w, e, A_H_S1_VY);
    }
    if (!melee_anim_remaining(e)) melee_change_motion(w, e, air ? PP_AIRHITHROW1 : PP_HITHROW1, MF_NONE, 0.0F, 1.0F, 0.0F);
}
static void airhi1_phys(World *w, Entity *e)
{
    melee_fall_step(e, af(w, e, A_H_G1), af(w, e, A_H_T1));
    if (SELF(e).y < 0.0F) melee_self_deaccel(e, ATTR(w, e, aerial_friction));
}
static void histart1_coll(World *w, Entity *e) { hi_ground_coll(w, e, PP_AIRHISTART1); }
static void airhistart1_coll(World *w, Entity *e) { hi_air_coll(w, e, PP_HISTART1); }
static void hithrow1_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    if (e->sm.id == PP_AIRHITHROW1) melee_fallspecial_enter(w, e, 0, 1, false, af(w, e, A_H_END_MOB), af(w, e, A_H_END_LAG));
    else melee_wait_enter(w, e, 0.0F);
}
static void hithrow1_coll(World *w, Entity *e) { hi_ground_coll(w, e, PP_AIRHITHROW1); }
static void airhithrow1_coll(World *w, Entity *e)
{
    if (air_landed_ledge(w, e)) {
        melee_landingfallspecial_enter(w, e, false, af(w, e, A_H_END_LAG));
        return;
    }
    melee_cliff_catch(w, e);
}

// =====================================================================================================
// the rows
// =====================================================================================================


static void callback(World *w, Entity *e, u32 id, Entity *other)
{
    (void)other;
    switch (id) {
    case CB_CLEAN: clean(w, e); break;
    case CB_ICE: ice_cb(w, e); break;
    case CB_BLIZZARD: blizzard_cb(w, e); break;
    default: break;
    }
}

// ref: ftCo_Landing.c:ftCo_Landing_Enter — Popo and Nana's Ice Shot hop is back
static void on_landing(World *w, Entity *e, bool allow_interrupt)
{
    (void)w, (void)allow_interrupt;
    FV(e)->airn_used = 0;
}

// ref: ftPp_Init_OnDeath / ftNn_Init_OnDeath
static void on_death(World *w, Entity *e)
{
    (void)w;
    IcVars *v = FV(e);
    v->x2234 = 0;
    v->ice = 0;
    v->blizzard_on = 0;
    v->rope = 0;
    v->airn_used = 0;
    v->air_off = 0.0F;
}

// ref: death2_cb: the cleaning callback, when it is up
static void on_ko(World *w, Entity *e)
{
    if (H(e)->cb_take_dmg == CB_CLEAN) clean(w, e);
}

#define ST(id, name, move, anim_, iasa_, phys_, coll_) \
    [(id) - MS_COUNT] = { { name, id, -1, anim_, iasa_, phys_, coll_ }, 295 + (id) - MS_COUNT, move }
static const MeleeStateDef kStates[PP_SELFCOUNT] = {
    ST(PP_N, "SpecialN", MOVE_N, n_anim, NULL, n_phys, n_coll),
    ST(PP_AIRN, "SpecialAirN", MOVE_N, airn_anim, NULL, airn_phys, airn_coll),
    ST(PP_S1, "SpecialS1", MOVE_S, s1_anim, s_iasa, s_phys, s_coll),
    ST(PP_S2, "SpecialS2", MOVE_S, s2_anim, s_iasa, s_phys, s_coll),
    ST(PP_AIRS1, "SpecialAirS1", MOVE_S, airs1_anim, s_iasa, airs_phys, airs_coll),
    ST(PP_AIRS2, "SpecialAirS2", MOVE_S, airs2_anim, s_iasa, airs_phys, airs_coll),
    ST(PP_HISTART0, "SpecialHiStart_0", MOVE_HI, histart0_anim, histart0_iasa, hi_ground_phys, histart0_coll),
    ST(PP_HITHROW0, "SpecialHiThrow_0", MOVE_HI, hithrow0_anim, NULL, hi_ground_phys, hithrow0_coll),
    ST(PP_HITHROW2, "SpecialHiThrow2", MOVE_HI, hithrow2_anim, NULL, hi_ground_phys, hithrow2_coll),
    ST(PP_HISTART1, "SpecialHiStart_1", MOVE_HI, histart1_anim, NULL, hi_ground_phys, histart1_coll),
    ST(PP_HITHROW1, "SpecialHiThrow_1", MOVE_HI, hithrow1_anim, NULL, hi_ground_phys, hithrow1_coll),
    ST(PP_AIRHISTART0, "SpecialAirHiStart_0", MOVE_HI, histart0_anim, histart0_iasa, hi_air_phys0, airhistart0_coll),
    ST(PP_AIRHITHROW0, "SpecialAirHiThrow_0", MOVE_HI, hithrow0_anim, NULL, hi_air_phys0, airhithrow0_coll),
    ST(PP_AIRHITHROW2, "SpecialAirHiThrow2", MOVE_HI, hithrow2_anim, NULL, airhithrow2_phys, airhithrow2_coll),
    ST(PP_AIRHISTART1, "SpecialAirHiStart_1", MOVE_HI, histart1_anim, NULL, airhi1_phys, airhistart1_coll),
    ST(PP_AIRHITHROW1, "SpecialAirHiThrow_1", MOVE_HI, hithrow1_anim, NULL, airhi1_phys, airhithrow1_coll),
    ST(PP_LW, "SpecialLw", MOVE_LW, lw_anim, NULL, lw_phys, lw_coll),
    ST(PP_AIRLW, "SpecialAirLw", MOVE_LW, airlw_anim, NULL, airlw_phys, airlw_coll),
    ST(PP_S_0, "SpecialS_0", MOVE_S, nana_s_anim, NULL, nana_s_phys, nana_s_coll),
    ST(PP_S_1, "SpecialS_1", MOVE_S, nana_s_anim, NULL, nana_s_phys, nana_s_coll),
    ST(PP_HI_0, "SpecialHi_0", MOVE_HI, nana_hi0_anim, NULL, nana_hi0_phys, NULL),
    ST(PP_HI_1, "SpecialHi_1", MOVE_HI, nana_hi1_anim, NULL, hi_ground_phys, nana_hi1_coll),
    ST(PP_HI_4, "SpecialHi_4", MOVE_HI, nana_hi4_anim, NULL, nana_hi4_phys, nana_hi4_coll),
};

// the rope (itclimbersstring.c, items[2]): drawn, never hit; it only takes an item serial
static const MeleeItemDef kString = { .kind = IT_STRING, .name = "iceclimber_string", .cosmetic = true, .load_states = 4 };
static const MeleeItemDef *const kItems[] = { &kIce, &kBlizzard, &kString };

// --- Kirby's Ice Climbers copy (ref: ftKirby/ftkirbyspecialiceclimber.c) ----------------------------------------------------
// ftKb_MS_PpSpecialN 453 / PpSpecialAirN 454 (ftKb_SM_* 388, 389; FtMoveId_KbSpecialNPp 31)
const MeleeStateDef kMeleeKbPopoStates[2] = {
    { { "PpSpecialN", 453, -1, n_anim, NULL, n_phys, n_coll }, 388, 31 },
    { { "PpSpecialAirN", 454, -1, airn_anim, NULL, airn_phys, airn_coll }, 389, 31 },
};
const MeleeItemDef kMeleeKbIce = {
    .kind = IT_KIRBY_ICECLIMBERICE, .name = "kirby_iceclimberice", .states = kIceStates, .nstates = 4, .descs = kIceDescs,
    .dmg_dealt = ice_destroy, .reflected = ice_reflected, .clanked = ice_destroy, .absorbed = ice_destroy,
    .shield_bounced = ice_shield_bounced, .hit_shield = ice_hit_shield, .destroyed = ice_destroyed,
    .anim_frames = 1, .draw_anim = true,
    .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE | SM_ARTF_SHIELD_BOUNCE,
};
// ref: ftKb_SpecialNIc_80108D64 / 80108E14
void melee_kb_ic_enter(World *w, Entity *e) { special_n(w, e); }
void melee_kb_ic_enter_air(World *w, Entity *e) { special_air_n(w, e); }
// ref: ftKb_SpecialNIc_80108D04 (ftKb_SpecialN_800F19AC / 800F1A8C for the hat): the block goes
void melee_kb_ic_reset(World *w, Entity *e) { ice_drop(w, e); }
void melee_kb_ic_callback(World *w, Entity *e, u32 id, Entity *other)
{
    (void)other;
    if (id == CB_ICE) ice_cb(w, e);
    else if (id == CB_CLEAN) melee_kb_ic_reset(w, e);   // take_dmg_cb: ftKb_Init_800EE7B8
}

const MeleeSpecials kMeleeSpecialsPopo = {
    .special_n = special_n, .special_s = special_s, .special_hi = special_hi, .special_lw = special_lw,
    .special_air_n = special_air_n, .special_air_s = special_air_s, .special_air_hi = special_air_hi, .special_air_lw = special_air_lw,
    .states = kStates,
    .nstates = PP_SELFCOUNT,
    .on_spawn = on_death,
    .on_landing = on_landing,
    .on_death = on_death,
    .on_ko = on_ko,
    .callback = callback,
    .items = kItems,
    .nitems = 3,
};

// Nana's row is the same code (her own state table is Popo's: ftNn_Init_MotionStateTable)
const MeleeSpecials kMeleeSpecialsNana = {
    .special_n = special_n, .special_s = special_s, .special_hi = special_hi, .special_lw = special_lw,
    .special_air_n = special_air_n, .special_air_s = special_air_s, .special_air_hi = special_air_hi, .special_air_lw = special_air_lw,
    .states = kStates,
    .nstates = PP_SELFCOUNT,
    .on_spawn = on_death,
    .on_landing = on_landing,
    .on_death = on_death,
    .on_ko = on_ko,
    .callback = callback,
    .items = kItems,
    .nitems = 3,
};
