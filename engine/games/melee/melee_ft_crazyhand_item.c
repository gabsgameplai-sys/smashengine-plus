// melee_ft_crazyhand_item.c — Crazy Hand's bomb, the Finger Bomb's article (FingerBomb: four bombs dropped from the finger joints).
//
// ref: melee src/melee/it/kinds/itcrazyhandbomb.c; the fighter's side is ftcrazyhandfingerbeam0.c:fn_801588B8 (a bomb for each of the
// script's four marks, at a finger joint). Crazy Hand's lasers are Master Hand's (it_802F0340 with It_Kind_MasterHand_Laser:
// melee_ft_masterhand_item.c) and its bullet article (x48_items[1]) is never made.
//
// A bomb falls (state 0: the Item's gravity and a spin about a random axis) until it touches the stage, a hit or a reflect: then it blows up
// (state 1: its hitbox, for the explosion's life). Its hitboxes are the item script's (the article's data).
#include "melee_effect.h"
#include "melee_ft_crazyhand.h"
#include "melee_hit.h"
#include "melee_math.h"
#include "melee_sound.h"

#define SELF(it) ((it)->kin.ch[KIN_SELF])
enum { BA_VEL_Y = 0x0, BA_GRAVITY = 0x4, BA_FALL_MAX = 0x8 };   // itCrazyHandBombAttributes x0 / x4 / x8

static const u8 *itco_data(const World *w)
{
    return data_ptr(world_data(w, SM_GAME_MELEE), world_assets(w)->game_words[SM_GAME_MELEE][MELEE_WORD_ITCO]);
}

// ref: itcrazyhandbomb.c:it_802F1030 (and it_802F1344): the bomb goes off: hidden (the blast is an effect), stopped, the common
// explosion (efSync_Spawn(0x410) and its sound, no hitlag from its hits), alive for the common explosion time, then state 1
static void bomb_explode(World *w, Entity *it)
{
    MeleeItem *m = melee_item(it);
    m->flags |= MIT_HIDDEN;                                   // HSD_JObjSetFlagsAll(JOBJ_HIDDEN)
    it->art.life = ItemCommonData_xF8(itco_data(w));          // it_8027518C
    m->flags |= MIT_QUIET;                                    // (and xDCF.b2)
    SELF(it) = v3(0.0F, 0.0F, 0.0F);                          // it_80273454
    melee_gfx_at(w, it, 0x410, it->posture.pos, 0.0F, 0.0F);  // it_80272C08
    melee_sfx_item_play(w, it, 0x74, 0x7F, 0x40);
    m->flags |= MIT_HITLAG_OFF;                               // it_80274C60
    melee_item_set_state(w, it, 1);
}

// ref: itCrazyhandbomb_UnkMotion0_Anim: nothing ends it but its collision
static bool fall_anim(World *w, Entity *it) { (void)w, (void)it; return false; }

// ref: itCrazyhandbomb_UnkMotion0_Phys: gravity x4 held under x8 (it_80272860), and a turn of 10 degrees times its vertical speed about
// a random one of the three axes (the model's spin)
static void fall_phys(World *w, Entity *it)
{
    const u8 *sp = melee_item_special(w, it);
    if (!sp) return;
    melee_item_gravity(it, be_f32(sp + BA_GRAVITY), be_f32(sp + BA_FALL_MAX));
    MeleeItem *m = melee_item(it);
    f32 a = (10.0F * SELF(it).y) * 0.017453292F;   // MTXDegToRad
    switch (rng_gameplay(w, entity_index(w, it), "ch_bomb_spin", 3)) {
    case 0: m->rot.x += a; break;
    case 1: m->rot.y += a; break;
    default: m->rot.z += a; break;
    }
}

// ref: itCrazyhandbomb_UnkMotion0_Coll (it_8026E71C): any surface it touches blows it up
static bool fall_coll(World *w, Entity *it)
{
    if (melee_item_collide_air(w, it)) bomb_explode(w, it);
    return false;
}

// ref: itCrazyhandbomb_UnkMotion1_Anim (it_802751D8): the explosion's life
static bool blast_anim(World *w, Entity *it)
{
    (void)w;
    it->art.life -= 1.0F;
    return it->art.life <= 0.0F;
}
static void blast_phys(World *w, Entity *it) { (void)w, (void)it; }
static bool blast_coll(World *w, Entity *it) { (void)w, (void)it; return false; }

// ref: itCrazyHandBomb_Logic86_DmgDealt (it_802F1344, then true: the bomb that hurt someone is destroyed), _Reflected (it_80273030:
// turned round), _EvtUnk (it_8026B894)
static bool bomb_dmg_dealt(World *w, Entity *it)
{
    (void)w, (void)it;
    return true;
}
static bool bomb_reflected(World *w, Entity *it)
{
    (void)w;
    MeleeItem *m = melee_item(it);
    if (m->facing != m->reflect_dir) {
        m->facing = m->reflect_dir;
        it->posture.facing = m->facing < 0.0F ? -1 : 1;
        SELF(it).x = -SELF(it).x;
    }
    return false;
}

static const MeleeItemState kBombStates[] = { { fall_anim, fall_phys, fall_coll }, { blast_anim, blast_phys, blast_coll } };
const MeleeItemDef kMeleeChBomb = {
    .kind = IT_CH_BOMB, .name = "crazyhand_bomb", .states = kBombStates, .nstates = 2,
    .dmg_dealt = bomb_dmg_dealt, .reflected = bomb_reflected,
    .art_flags = SM_ARTF_PROJECTILE, .load_states = 2, .anim_frames = 1, .draw_anim = true,
};

// ref: itcrazyhandbomb.c:it_802F0F6C (+ it_802F10F8): a bomb from the joint's place, thrown down at x0 (Item.x40_vel.y)
void melee_ch_bomb(World *w, Entity *e, s32 part)
{
    Vec3 p = melee_joint_point(w, e, part, v3(0.0F, 0.0F, 0.0F));   // (the offset past the joint is its prev_pos, ref: fn_801588B8)
    p.z = 0.0F;
    MeleeItemSpawn s = { IT_CH_BOMB, e, p, (f32)e->posture.facing, -1, false };
    Entity *it = melee_item_spawn(w, &s);
    if (!it) return;
    melee_item_set_state(w, it, 0);
    const u8 *sp = melee_item_special(w, it);
    SELF(it) = v3(0.0F, sp ? be_f32(sp + BA_VEL_Y) : 0.0F, 0.0F);
}
