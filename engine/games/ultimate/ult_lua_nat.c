// ult_lua_nat.c — the engine modules' natives for the interpreted status code: what the lua_bind module functions (ItemModule,
// MotionModule, GroundModule ...), the sv_* functions and the common library's helpers do, bound onto the ult_* systems. Each cites
// the game function it stands for. The L2C runtime and the loader are ult_lua.c; the shared helpers ult_lua_int.h.
#include <stdlib.h>
#include "ult_lua_int.h"
#include "sm_player.h"
#include <stdlib.h>

#include "ult_acmd.h"
#include "ult_article.h"
#include "ult_ft_pikmin_art.h"
#include "ult_cmd.h"
#include "ult_edge_owa.h"
#include "ult_hash.h"
#include "ult_hit.h"
#include "ult_math.h"
#include "ult_pickel.h"
#include "ult_shf.h"
#include "ult_sound.h"
#include "ult_status.h"
#include "ult_work.h"

extern f32 ult_param_hash(const World *w, const Entity *e, u64 group, u64 name);
static u64 as_hash_of(UltLuaVal v) { return v.type == L2C_HASH || v.type == L2C_INT ? v.raw : 0; }

// ---- lib::L2CAgent (math) ----------------------------------------------------------------------------------------------------

// ref: lib::L2CAgent::math_toint(L2CValue const&) -> L2CValue: the number cut toward zero
static int n_math_toint(UltVm *vm)
{
    wrv(vm, vm->x[8], L2C_INT, (u64)as_int(rdv(vm, vm->x[0])));
    return 0;
}

// ---- ItemModule (the held item, ult_article.c ult_item_*; picking up, ult_article_pickup.inc) ------------------------------

// ref: ItemModule::get_have_item_kind(boma, slot): the held item's kind, ITEM_KIND_NONE (-1) for none
static int n_item_have_kind(UltVm *vm)
{
    NEED_ENT(vm);
    const Entity *it = ult_item_held(W(vm), E(vm));
    vm->x[0] = it ? (u64)(s64)it->art.kind : (u64)(s64)-1;   // (ITEM_KIND_LINKBOMB is the article's kind)
    return 0;
}
// ref: ItemModule::get_have_item_id(boma, slot): the held item's battle object id (0x40000000 | the item's ordinal; the probe's object_id), 0x50000000 none
static int n_item_have_id(UltVm *vm)
{
    NEED_ENT(vm);
    const Entity *it = ult_item_held(W(vm), E(vm));
    vm->x[0] = it ? (u64)(0x40000000u | it->art.id) : 0x50000000u;
    return 0;
}
// ref: ItemModule::get_pickable_item_size(boma): ITEM_SIZE_LIGHT (0) with a light item lying in the fighter's item area, ITEM_SIZE_INVALID (2) with nothing in reach
// (the items that can be picked up are all light: Link's bomb, the Metal Blade; claim ult.item.pickup-reach)
static int n_item_pickable_size(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = ult_item_pickable(W(vm), E(vm)) ? 0 : 2;
    return 0;
}
// ref: ItemModule::get_have_item_size(boma, slot) (main+0x2098CA0, ItemModule's vtable +0xD0): the held item's size, ITEM_SIZE_LIGHT (0) or
// ITEM_SIZE_HEAVY (1); ITEM_SIZE_INVALID (2) with the hand empty. Every item the sim makes is light (Diddy's banana, Link's bomb): Diddy's SPECIAL_LW main
// asks only after is_have_item
static int n_item_have_size(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = ult_item_held(W(vm), E(vm)) ? 0u : 2u;
    return 0;
}
// ref: ItemModule::is_have_item(boma, slot)
static int n_item_is_have(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = ult_item_held(W(vm), E(vm)) != NULL;
    return 0;
}
// ref: ItemModule::throw_item(boma, angle, speed, power, slot, bool, float): the held item is let go (Simon's and Richter's Holy Water, ult_ft_simon_art.inc)
static int n_item_throw_item(UltVm *vm)
{
    NEED_ENT(vm);
    ult_item_throw_lua(W(vm), E(vm), vm->v[0].f[0], vm->v[1].f[0]);
    return 0;
}
// ref: ArticleModule::generate_article_have_item(boma, article, slot, hash): the article is made in the hand
static int n_art_generate_have(UltVm *vm)
{
    NEED_ENT(vm);
    Entity *it = ult_item_generate_have(W(vm), E(vm), (s32)vm->x[1]);
    // Link's bomb keeps its object id in the owner's work int IW_INT_BOMB_OBJECT_ID (0x100000C3); the Remote Bomb's pre finds it again by that id (claim ult.link.bomb-blast)
    if (it && it->art.kind == ULT_WK_LINK_BOMB) ult_wk_set_int(ult_ext(E(vm)), 0x100000C3u, (s32)LUA_OBJID(entity_index(W(vm), it)));
    return 0;
}
// ref: Item::owner_id(item) / Item::is_had(item, slot) on the pointer find_active_item_from_id returned (0x7E000000 | the entity index): the owner's object id, and whether it is in a hand
static int n_item_owner_id(UltVm *vm)
{
    NEED_ENT(vm);
    u32 i = (u32)vm->x[0] & 0xFFFFFFu;
    const Entity *a = i < (u32)W(vm)->nentities ? &W(vm)->entities[i] : NULL;
    const Entity *o = a ? world_entity(W(vm), a->link.owner) : NULL;
    vm->x[0] = o ? LUA_OBJID(entity_index(W(vm), o)) : 0x50000000u;
    return 0;
}
static int n_item_is_had(UltVm *vm)
{
    NEED_ENT(vm);
    u32 i = (u32)vm->x[0] & 0xFFFFFFu;
    vm->x[0] = i < (u32)W(vm)->nentities && ult_art(&W(vm)->entities[i])->status == ULT_WS_BOMB_HOLD;
    return 0;
}
// ref: ItemManager::find_active_item_from_id(manager, id): the item with that battle object id (0x40000000 | ordinal), or 0. Only Link's bomb is looked up (its Remote Bomb pre).
static int n_item_find_active(UltVm *vm)
{
    NEED_ENT(vm);
    World *w = W(vm);
    u32 id = (u32)vm->x[1];
    vm->x[0] = 0;
    for (int i = 0; i < w->nentities; i++) {
        const Entity *a = &w->entities[i];
        if (a->kind == SM_KIND_ARTICLE && a->game == SM_GAME_ULTIMATE && a->art.kind == ULT_WK_LINK_BOMB && !ult_art(a)->ended && LUA_OBJID(i) == id && ult_art(a)->status != ULT_WS_BOMB_HOLD) { vm->x[0] = 0x7E000000u | (u32)i; break; }   // (a held bomb is not looked up: the throw is the engine's, a held one found here changed the B's throw into a pull, sp_link_bomb_hold 601)
    }
    return 0;
}
// ref: ItemManager::get_num_of_ownered_item(manager, owner_id, kind): the items of that kind the fighter owns (Diddy's SPECIAL_LW main, fn_1d160: no banana while one is out,
// special_lw_banana_num_max 1, the motion special_lw_miss; sp_diddy_banana_place 481). The caller asks for itself: the items it made, wherever they are, until they are gone (claim ult.diddy.banana-num)
static int n_item_owned_num(UltVm *vm)
{
    NEED_ENT(vm);
    World *w = W(vm);
    const s32 kind = (s32)(u32)vm->x[2];
    const EntityHandle me = entity_handle(w, E(vm));
    u32 n = 0;
    for (int i = 0; i < w->nentities; i++) {
        const Entity *a = &w->entities[i];
        if (a->kind == SM_KIND_ARTICLE && a->game == SM_GAME_ULTIMATE && a->art.kind == kind && !ult_art(a)->ended && a->art.spawner == me) n++;
    }
    vm->x[0] = n;
    return 0;
}
// ref: FighterUtil::is_valid_auto_catch_item(boma&, bool): an item to pick up automatically
static int n_valid_auto_catch(UltVm *vm) { vm->x[0] = 0; return 0; }

// ---- ControlModule -------------------------------------------------------------------------------------------------------

// ref: ControlModule::is_enable_flick_jump(boma): tap jump is on (claim ult.input.gc-pad) unless the player turned it off (claim ult.input.tap-jump-option)
static int n_c_enable_flick_jump(UltVm *vm) { vm->x[0] = ult_tap_jump_on(W(vm), E(vm)); return 0; }

// ref: ControlModule::get_command_life(boma, cat, flag)
static int n_c_command_life(UltVm *vm)
{
    NEED_ENT(vm);
    // (the flag argument is the command's bit INDEX, the game's FIGHTER_PAD_CMD_CAT*_FLAG_* constants: JUMP is 0x14 for the mask 0x100000; read as a mask it never matched, the stick jump's
    //  STICK_JUMP_COMMAND_LIFE stayed 0 and every stick jump counted as a button jump (mv_jump_* 1104, claim ult.jump.stick-life))
    u32 f = (u32)vm->x[2];
    vm->x[0] = ult_cmd_life(W(vm), E(vm), (s32)vm->x[1], f < 32 ? 1u << f : f);
    return 0;
}

// ---- StatusModule ---------------------------------------------------------------------------------------------------------

// ref: StatusModule::set_status_kind_interrupt(boma, status): the status to run instead (a pre that found something to interrupt with)
static int n_s_set_interrupt(UltVm *vm)
{
    NEED_ENT(vm);
    ult_ext(E(vm))->next_status = (s32)vm->x[1];
    ult_ext(E(vm))->next_interrupt = 1;
    // Bayonetta's LANDING (pre) interrupts into LANDING_FALL_SPECIAL when her instance float 0x50 is above 0: that float is the lag her special set (Witch Twist param_special_hi
    // landing_frame, After Burner Kick ab_u_landing_frame, 18 both), and the game's landing has it (rate 29/18, sp_bayonetta_ground 817 .. 835; claim ult.bayonetta.landing-lag)
    if ((u32)vm->x[1] == UST_LANDING_FALL_SPECIAL && ult_char(W(vm), E(vm))->own_agent == ult_hash40("bayonetta") && ult_ext(E(vm))->wf[0x50] > 0.0F) ult_ext(E(vm))->land_lag = (u8)ult_ext(E(vm))->wf[0x50];
    return 0;
}

// ---- MotionModule ---------------------------------------------------------------------------------------------------------

// ref: MotionModule::motion_kind(boma): the playing motion's hash40 ("invalid" when none)
static int n_m_motion_kind(UltVm *vm)
{
    NEED_ENT(vm);
    const UltMotionDef *m = ult_motion_def(W(vm), E(vm), ult_cext(E(vm))->motion);
    vm->x[0] = m ? m->kind : 0x7fb997a80ull;
    return 0;
}
// ref: MotionModule::is_anim_resource(boma, hash): the fighter has an animation of that kind
static int n_m_is_anim_resource(UltVm *vm)
{
    NEED_ENT(vm);
    const UltChar *c = ult_char(W(vm), E(vm));
    vm->x[0] = ult_motion_index(c, vm->x[1] & 0xFFFFFFFFFFull) >= 0;
    return 0;
}

// ref: MotionModule::end_frame(boma) / end_frame_from_hash(boma, hash): the last frame of the playing motion / of that one
static int n_m_end_frame(UltVm *vm)
{
    NEED_ENT(vm);
    const UltMotionDef *m = ult_motion_def(W(vm), E(vm), ult_cext(E(vm))->motion);
    vm->x[0] = (u32)(m ? m->end : 0.0F);   // (an unsigned int: the generated code builds an L2CValue(unsigned) from w0)
    return 0;
}
static int n_m_end_frame_from_hash(UltVm *vm)
{
    NEED_ENT(vm);
    const UltChar *c = ult_char(W(vm), E(vm));
    const UltMotionDef *m = ult_motion_def(W(vm), E(vm), ult_motion_index(c, vm->x[1] & 0xFFFFFFFFFFull));
    vm->x[0] = (u32)(m ? m->end : 0.0F);
    return 0;
}
// ref: FighterMotionModuleImpl::get_cancel_frame(boma, hash, bool): the motion list's cancel frame of that motion
static int n_fm_cancel_frame(UltVm *vm)
{
    NEED_ENT(vm);
    const UltChar *c = ult_char(W(vm), E(vm));
    u64 h = vm->x[1] & 0xFFFFFFFFFFull;
    // (hash40("invalid") asks for the playing motion's)
    const UltMotionDef *m = h == 0x7fb997a80ull ? ult_motion_def(W(vm), E(vm), ult_cext(E(vm))->motion)
                                                : ult_motion_def(W(vm), E(vm), ult_motion_index(c, h));
    // (the run brake's rate is timed to the frame before it: with the flag set the frame is the list's less one; claim ult.motion.cancel-frame)
    // (damage_fly_meteor's list frame is the rate's numerator as it stands: tech2_meteor90_base, 27 / 39 = 0.6923 where the others' flag takes one off; claim ult.hit.meteor-reflect)
    a64_retf(vm, m ? (f32)m->cancel_frame - ((vm->x[2] & 1) && h != 0x11ca458285ull ? 1.0F : 0.0F) : 0.0F);
    return 0;
}
// ref: AttackModule::add_power(boma, id, f32, bool): the damage the status's boxes of that id get on top (the box that is out now too); claim ult.attack.add-power
static int n_atk_add_power(UltVm *vm)
{
    NEED_ENT(vm);
    ult_hit_add_power(E(vm), (u32)vm->x[1], vm->v[0].f[0]);
    return 0;
}
// ref: AttackModule::set_power_add_status(boma, f32): the damage every hit of the status gets on top, SET each time the status calls it (Squirtle's Withdraw: attack_speed_mul x the speed, from
// its exec). The box's own damage, as the trace lists it, stays; the add is in the damage dealt (before the multipliers). Slot 7 of pow_add (UltExt) holds it; claim ult.pzenigame.withdraw
static int n_atk_set_power_add_status(UltVm *vm)
{
    NEED_ENT(vm);
    UltExt *x = ult_ext(E(vm));
    if (x->pow_add_serial != x->status_serial) memset(x->pow_add, 0, sizeof x->pow_add), x->pow_add_serial = x->status_serial;
    x->pow_add[ULT_POW_ADD_STATUS] = vm->v[0].f[0];
    (void)ult_rod_throw_add(W(vm), E(vm), &x->pow_add[ULT_POW_ADD_STATUS]);   // (Isabelle's rod throw: the add the game computes is a fit here, ult_ft_shizue_art_rod_hook.inc)
    return 0;
}
// ref: VisibilityModule::set_int64(boma, set, option): a visibility set's option (ult_game.c ult_vis_set_int64; claim ult.model.visibility-sets)
static int n_vis_set_int64(UltVm *vm)
{
    NEED_ENT(vm);
    ult_vis_set_int64(W(vm), E(vm), vm->x[1] & 0xFFFFFFFFFFull, vm->x[2] & 0xFFFFFFFFFFull);
    return 0;
}
// ref: VisibilityModule::set_status_default_int64(boma, set, option) / reset_status_default_int64(boma, set) / set_default_int64(boma, set) / set_default_all(boma) (claim ult.model.visibility-status-default)
static int n_vis_set_status_default(UltVm *vm)
{
    NEED_ENT(vm);
    ult_vis_status_default(W(vm), E(vm), vm->x[1] & 0xFFFFFFFFFFull, vm->x[2] & 0xFFFFFFFFFFull, false);
    return 0;
}
static int n_vis_reset_status_default(UltVm *vm)
{
    NEED_ENT(vm);
    ult_vis_status_default(W(vm), E(vm), vm->x[1] & 0xFFFFFFFFFFull, 0, true);
    return 0;
}
static int n_vis_reset_status_default_all(UltVm *vm)
{
    NEED_ENT(vm);
    const UltChar *c = ult_char(W(vm), E(vm));
    for (u32 k = 0; c && k < c->nvis; k++) ult_vis_status_default(W(vm), E(vm), c->vis_set[k], 0, true);
    return 0;
}
static int n_vis_set_default(UltVm *vm)
{
    NEED_ENT(vm);
    ult_vis_apply_default(W(vm), E(vm), vm->x[1] & 0xFFFFFFFFFFull, false);
    return 0;
}
static int n_vis_set_default_all(UltVm *vm)
{
    NEED_ENT(vm);
    ult_vis_apply_default(W(vm), E(vm), 0, true);
    return 0;
}
// ref: VisibilityModule::set_whole(boma, bool): the whole model shown or hidden (ult_game.c ult_vis_set_whole; claim ult.model.visibility-whole)
static int n_vis_set_whole(UltVm *vm)
{
    NEED_ENT(vm);
    ult_vis_set_whole(E(vm), (vm->x[1] & 1u) != 0);
    return 0;
}
// ref: MotionAnimcmdModule::call_script_single(boma, category, Hash40, frame): runs the fighter's game script once (ult_call_script_single)
static int n_m_call_script_single(UltVm *vm)
{
    NEED_ENT(vm);
    // (the game's ANIMCMD_GAME 0, _EXPRESSION 1, _SOUND 2, _EFFECT 3: Mario's fn_5a80 calls effect_speciallwchargemax with 3 and sound_speciallwchargemax with 2; ours are ULT_CAT_*)
    static const s32 kCat[4] = { ULT_CAT_GAME, ULT_CAT_EXPRESSION, ULT_CAT_SOUND, ULT_CAT_EFFECT };
    u32 cat = (u32)vm->x[1];
    if (cat < 4) ult_call_script_single_cat(W(vm), E(vm), kCat[cat], vm->x[2] & 0xFFFFFFFFFFull);
    return 0;
}
// ref: MotionModule::set_rate(boma, f32): the playing motion's rate
static int n_m_set_rate(UltVm *vm)
{
    NEED_ENT(vm);
    ult_ext(E(vm))->rate = vm->v[0].f[0];
    return 0;
}

// ref: FighterSpecializer_Master::stop_special_lw_hit_motion_rate / restart_special_lw_hit_motion_rate(fighter): Aymr's hit motion stands still (rate 0) for param_special_lw
// hit_stop_motion_frame ticks of the status and then runs on at 1 (sp_master_ground 684: anim_rate 0, frame 0 twice; claim ult.master.axe-ground)
static int n_master_lw_hit_rate_stop(UltVm *vm)
{
    NEED_ENT(vm);
    ult_ext(E(vm))->rate = 0.0F;
    return 0;
}
// ref: ArticleModule::get_float(boma, article, float id): the "pierce" weapon's float; Aymr's hit status reads where the blade stuck (WEAPON_PIERCE_IW_FLOAT_ATTACH_PREV_HIT_POS_X / _Y) to tilt
// the body towards it (hit_ground_degree_max). The blade's place is the fighter's here (no tilt): a stand-in, claim ult.master.axe-ground
static int n_art_get_float(UltVm *vm)
{
    NEED_ENT(vm);
    bool okx = false, oky = false;
    u32 ix = ult_lua_cval("WEAPON_PIERCE_INSTANCE_WORK_ID_FLOAT_ATTACH_PREV_HIT_POS_X", &okx), iy = ult_lua_cval("WEAPON_PIERCE_INSTANCE_WORK_ID_FLOAT_ATTACH_PREV_HIT_POS_Y", &oky);
    u32 id = (u32)vm->x[2];
    a64_retf(vm, okx && id == ix ? E(vm)->posture.pos.x : oky && id == iy ? E(vm)->posture.pos.y : 0.0F);
    return 0;
}
static int n_master_lw_hit_rate_restart(UltVm *vm)
{
    NEED_ENT(vm);
    ult_ext(E(vm))->rate = 1.0F;
    return 0;
}

// ref: MotionModule::trans_tra_end_frame(boma, hash, Vector3f&): the Trans bone's translation at the motion's last frame, scaled by the fighter's
// size (written to the vector; the motion list's own root motion, ult_game.h UltMotionDef.trans_end)
static int n_m_trans_tra_end_frame(UltVm *vm)
{
    NEED_ENT(vm);
    const UltChar *c = ult_char(W(vm), E(vm));
    const UltMotionDef *m = ult_motion_def(W(vm), E(vm), ult_motion_index(c, vm->x[1] & 0xFFFFFFFFFFull));
    f32 sc = ult_fp(W(vm), E(vm), "scale");
    f32 v[3] = { m ? m->trans_end[0] * sc : 0.0F, m ? m->trans_end[1] * sc : 0.0F, m ? m->trans_end[2] * sc : 0.0F };
    a64_wr(vm, vm->x[2], v, sizeof v);
    return vm->fault != NULL;
}

// ---- WorkModule (the arithmetic forms) ---------------------------------------------------------------------------------------

// ref: WorkModule::add_float(boma, f32, id) / sub_float: the float variable moved by the amount
static int wk_addf(UltVm *vm, f32 sign)
{
    NEED_ENT(vm);
    f32 v = 0.0F;
    u32 id = (u32)vm->x[1];
    if (!ult_wk_get_float(ult_ext(E(vm)), id, &v) || !ult_wk_set_float(ult_ext(E(vm)), id, v + sign * vm->v[0].f[0]))
        return a64_fault(vm, "WorkModule::add/sub_float id 0x%x", id);
    return 0;
}
static int n_w_add_float(UltVm *vm) { return wk_addf(vm, 1.0F); }
static int n_w_sub_float(UltVm *vm) { return wk_addf(vm, -1.0F); }
// ref: WorkModule::add_int(boma, int amount, id)
static int n_w_add_int(UltVm *vm)
{
    NEED_ENT(vm);
    s32 v = 0;
    u32 id = (u32)vm->x[2];
    if (!ult_wk_get_int(ult_ext(E(vm)), id, &v) || !ult_wk_set_int(ult_ext(E(vm)), id, v + (s32)vm->x[1])) return a64_fault(vm, "WorkModule::add_int id 0x%x", id);
    return 0;
}
// ref: WorkModule::sub_int(boma, int amount, id)
static int n_w_sub_int(UltVm *vm)
{
    NEED_ENT(vm);
    s32 v = 0;
    u32 id = (u32)vm->x[2];
    if (!ult_wk_get_int(ult_ext(E(vm)), id, &v) || !ult_wk_set_int(ult_ext(E(vm)), id, v - (s32)vm->x[1])) return a64_fault(vm, "WorkModule::sub_int id 0x%x", id);
    return 0;
}

// ---- KineticModule / StatusModule queries ------------------------------------------------------------------------------------

// ref: KineticModule::is_enable_energy(boma, id)
static int n_k_is_enable_energy(UltVm *vm)
{
    NEED_ENT(vm);
    s32 id = (s32)vm->x[1];
    vm->x[0] = id >= 0 && id < ULT_KE_COUNT && ((ult_cext(E(vm))->en_on >> id) & 1);
    return 0;
}
// ref: KineticModule::is_suspend_energy(boma, id): an energy held (suspended) by a hit stop and the like; none here
static int n_k_is_suspend_energy(UltVm *vm)
{
    NEED_ENT(vm);
    s32 id = (s32)vm->x[1];
    vm->x[0] = id >= 0 && id < 8 && ((ult_cext(E(vm))->en_susp >> id) & 1);
    return 0;
}
// ref: KineticModule::suspend_energy(boma, id) / resume_energy(boma, id): a suspended energy keeps its speed (still summed) and takes no step (Sheik's Vanish end: the exec sets the gravity speed to
// 0.9 x itself and suspends it, sp_sheik_ground 816 .. 830; claim ult.kinetic.suspend). A new kinetic type clears it
static int n_k_suspend_energy(UltVm *vm)
{
    NEED_ENT(vm);
    s32 id = (s32)vm->x[1];
    if (id >= 0 && id < 8) ult_ext(E(vm))->en_susp |= (u8)(1u << id);
    return 0;
}
static int n_k_resume_energy(UltVm *vm)
{
    NEED_ENT(vm);
    s32 id = (s32)vm->x[1];
    if (id >= 0 && id < 8) ult_ext(E(vm))->en_susp &= (u8)~(1u << id);
    return 0;
}
// ref: MotionModule::add_motion_partial(boma, part, Hash40 motion, f32 frame, f32 rate, ...) / remove_motion_partial / is_end_partial / frame_partial / set_frame_partial:
// the upper-body partial motion (ult_partial_*; its scripts stay the main motion's unless set_part_animcmd_fix; claim ult.lua.partial-motion)
static int n_m_add_motion_partial(UltVm *vm)
{
    NEED_ENT(vm);
    // Min Min's arms (MPS_UPPER_BODY_L / _R): the animcmd runs the arm motion's own game script beside the legs' (claim ult.tantan.arm-partial); one slot, the part remembered
    bool arm = !strcmp(ult_char(W(vm), E(vm))->base.name, "tantan");
    // Villager's Timber watering (SPECIAL_LW_WATER_*): the upper body plays special_lw_water and its game script (game_speciallw2: FLAG_WATER on at frame 5, off at 31) is the one that runs (claim ult.murabito.water-partial)
    bool water = !strcmp(ult_char(W(vm), E(vm))->base.name, "murabito") && ult_ext(E(vm))->status >= 498 && ult_ext(E(vm))->status <= 508;
    ult_partial_add_mode(W(vm), E(vm), vm->x[2], vm->v[0].f[0], vm->v[1].f[0], arm || water ? 2 : 0);
    if (arm) ult_ext(E(vm))->part_slot = (u8)(1 + (vm->x[1] & 0xFF));
    return 0;
}
static int n_m_remove_motion_partial(UltVm *vm)
{
    NEED_ENT(vm);
    const UltExt *px = ult_cext(E(vm));
    if (px->part_slot && px->part_slot != 1 + (vm->x[1] & 0xFF)) return 0;   // (Min Min: the other arm's part holds nothing)
    ult_partial_remove(W(vm), E(vm));
    return 0;
}
// ref: MotionModule::set_remove_change_motion_partial(boma, part): the partial of that part goes with the next change of the main motion. Min Min's attack end (fn_28af0 of lua2cpp_tantan) asks it
// for both arms and the next status's Motion.change follows in the same tick: an arm clip that has ended is dropped here (a fair followed by a neutral air kept the left arm's last pose,
// sp_tantan_w48c_air1 776; claim ult.tantan.arm-remove-change). A partial still playing is left to its own end.
static int n_m_set_remove_change_motion_partial(UltVm *vm)
{
    NEED_ENT(vm);
    const UltExt *px = ult_cext(E(vm));
    if (strcmp(ult_char(W(vm), E(vm))->base.name, "tantan")) return 0;
    // PT1221: one still playing goes with the next change of the main motion, as the call says: the jab combo's arm (frame 13 of its partial, held through ATTACK_100) stayed
    // stretched out over the Wait after it (sp_tantan_jab 470 .. 560: the game's arm hurtboxes hang at her side, ours reached 8 further; the 2026-12-21 playtest's minmin-fox 1, 2).
    if (px->part_motion >= 0 && !px->part_ended && px->part_script == 2 && (!px->part_slot || px->part_slot == 1 + (vm->x[1] & 0xFF))) { ult_ext(E(vm))->part_rm_change = 1; return 0; }
    if (px->part_motion < 0 || !px->part_ended || px->part_script != 2) return 0;
    if (px->part_slot && px->part_slot != 1 + (vm->x[1] & 0xFF)) return 0;
    ult_partial_remove(W(vm), E(vm));
    return 0;
}
static int n_m_is_end_partial(UltVm *vm)
{
    NEED_ENT(vm);
    const UltExt *x = ult_cext(E(vm));
    vm->x[0] = x->part_motion < 0 || x->part_ended || x->part_script == 3 || (x->part_slot && x->part_slot != 1 + (vm->x[1] & 0xFF));
    return 0;
}
static int n_m_frame_partial(UltVm *vm)
{
    NEED_ENT(vm);
    const UltExt *px = ult_cext(E(vm));
    a64_retf(vm, ((px->part_slot && px->part_slot != 1 + (vm->x[1] & 0xFF)) || px->part_script == 3) ? 0.0F : px->part_frame);
    return 0;
}
// ref: MotionModule::end_frame_partial(boma, part): the partial motion's end frame (0 for the other arm or none). Min Min's statuses 482 / 494 ask it; unbound, their mains
// aborted (PB-X-ULTSIM)
static int n_m_end_frame_partial(UltVm *vm)
{
    NEED_ENT(vm);
    const UltExt *px = ult_cext(E(vm));
    const UltMotionDef *m = ((px->part_slot && px->part_slot != 1 + (vm->x[1] & 0xFF)) || px->part_script == 3) ? NULL : ult_motion_def(W(vm), E(vm), px->part_motion);
    a64_retf(vm, m ? m->end : 0.0F);
    return 0;
}
static int n_m_rate_partial(UltVm *vm) { NEED_ENT(vm); a64_retf(vm, ult_cext(E(vm))->part_rate); return 0; }   // (Banjo's neutral special reads the upper body's rate, sp_buddy_blaster 483; wave 32e)
static int n_m_set_frame_partial(UltVm *vm) { NEED_ENT(vm); ult_partial_restart(W(vm), E(vm), vm->v[0].f[0]); return 0; }
// ref: MotionModule::motion_kind_partial(boma, part)
// ref: MotionModule::motion_kind_partial(boma, part): the partial motion's hash ("invalid" when none)
static int n_m_motion_kind_partial(UltVm *vm)
{
    NEED_ENT(vm);
    const UltExt *px = ult_cext(E(vm));
    const UltMotionDef *m = ((px->part_slot && px->part_slot != 1 + (vm->x[1] & 0xFF)) || px->part_script == 3) ? NULL : ult_motion_def(W(vm), E(vm), px->part_motion);   // (Min Min: the other arm's part is "invalid")
    vm->x[0] = m ? m->kind : 0x7fb997a80ull;
    return 0;
}
// ref: MotionModule::add_motion_2nd(boma, Hash40 kind, f32 frame, f32 rate, bool, f32): a second animation layer (Inkling's walk blends with its run); only its kind is kept,
// which motion_kind_2nd gives back (the walk's speed ratio asks the heavier layer's motion, SPECIAL_S_WALK exec)
static int n_m_add_motion_2nd(UltVm *vm)
{
    NEED_ENT(vm);
    UltExt *x = ult_ext(E(vm));
    x->motion2 = vm->x[1] & 0xFFFFFFFFFFull;
    x->m2_rate = x->rate != 0.0F ? vm->v[1].f[0] / x->rate : -1.0F;   // (as a share of the main's rate at the call: the walk's blend layer, set at the main's rate, follows the main's later set_rate; sp_simon_nrm_ftilt)
    if (g_ult_lua_trace) fprintf(g_ult_lua_trace, "  add_motion_2nd(0x%llx, frame %g, rate %g, %d, %g)\n", (unsigned long long)x->motion2, (double)vm->v[0].f[0], (double)vm->v[1].f[0], (int)(vm->x[2] & 1), (double)vm->v[2].f[0]);
    x->sf[ULT_SF_M2_FRAME] = vm->v[0].f[0];   // (the layer plays from this frame at the main motion's rate: ult_pose_local mixes it, claim ult.anim.second-layer)
    return 0;
}
// ref: MotionModule::prev_weight(boma): the weight of the layer the motion interpolation fades out (1 at a motion change, 0 when the blend is over)
static int n_m_prev_weight(UltVm *vm)
{
    NEED_ENT(vm);
    const UltExt *x = ult_cext(E(vm));
    a64_retf(vm, x->blend_total > 0.0F && x->blend_left > 0.0F ? x->blend_left / x->blend_total : 0.0F);
    return 0;
}
// ref: MotionModule::set_weight(boma, f32, bool) / set_weight_rate(boma, f32): the main layer's weight; the second layer has what the main and the fading previous one leave
// (sub_fall_uniq_process_exec: set_weight_rate(1 - |stick| - prev_weight) is the lean of the fall: the second layer is fall_f / fall_b at |stick|)
static int n_m_set_weight(UltVm *vm)
{
    NEED_ENT(vm);
    UltExt *x = ult_ext(E(vm));
    f32 u = 1.0F - vm->v[0].f[0];
    x->sf[ULT_SF_M2_WEIGHT] = u < 0.0F ? 0.0F : u > 1.0F ? 1.0F : u;
    return 0;
}
static int n_m_set_weight_rate(UltVm *vm)
{
    NEED_ENT(vm);
    UltExt *x = ult_ext(E(vm));
    f32 pw = x->blend_total > 0.0F && x->blend_left > 0.0F ? x->blend_left / x->blend_total : 0.0F;
    f32 u = 1.0F - vm->v[0].f[0] - pw;
    x->sf[ULT_SF_M2_WEIGHT] = u < 0.0F ? 0.0F : u > 1.0F ? 1.0F : u;
    return 0;
}
// ref: ControlModule::item_light_throw_[air_]fb[4]_kind(boma): FIGHTER_COMMAND_ITEM_THROW_KIND_F (0) or _B (1), by the stick's x against the facing (the C-stick's when it gave
// the command). status_ItemThrow's main picks item_light_throw_air_f4 / _b4 by it; without the native it faulted before its motion and the air throw stood in the jump's
// (pt_peach_item_cs 431: the game's item_light_throw_air_f4; claim ult.item.air-throw-cstick)
static int n_c_item_throw_fb_kind(UltVm *vm)
{
    NEED_ENT(vm);
    const Entity *e = E(vm);
    const f32 sx = ult_cext(e)->pad.stick[0];
    vm->x[0] = (sx != 0.0F && (sx > 0.0F) != (e->posture.facing > 0.0F)) ? 1 : 0;
    return 0;
}
// ref: ControlModule::item_light_throw_air_fb_kind(boma): the air throw's FB (ITEM_LIGHT_THROW_AIR_FB, no flick) is the back throw only for the stick back past the air throw's
// stick (pt_peach_item_air3: back at 0.375 is item_light_throw_air_f, at 0.433 _b; the same threshold as ult_cmd.c's ULT_ITEM_AIR_STICK; claim ult.item.air-throw-press)
static int n_c_item_throw_air_fb_kind(UltVm *vm)
{
    NEED_ENT(vm);
    const Entity *e = E(vm);
    vm->x[0] = ult_cext(e)->pad.stick[0] * (f32)e->posture.facing <= -0.4F ? 1 : 0;
    return 0;
}
// ref: MotionModule::is_end_2nd(boma): the second layer's motion has played to its end (a looping one never ends); AttackAir's main changes the jump's JUMP_AERIAL_MOTION_2ND to the fall
// on it (pt_djair_mewtwo 426: kinetic 20 when jump_aerial_f's 53 frames are out; claim ult.kinetic.jump-aerial-motion-2nd)
static int n_m_is_end_2nd(UltVm *vm)
{
    NEED_ENT(vm);
    const UltExt *x = ult_cext(E(vm));
    bool end = false;
    if (x->motion2) {
        const UltMotionDef *m2 = ult_motion_def(W(vm), E(vm), ult_motion_index(ult_char(W(vm), E(vm)), x->motion2));
        end = m2 && !(m2->flags & 0x2) && m2->end > 0.0F && x->sf[ULT_SF_M2_FRAME] >= m2->end;
    }
    vm->x[0] = end ? 1 : 0;
    return 0;
}
// ref: MotionModule::motion_kind_2nd(boma): the second layer's kind ("invalid" when none)
static int n_m_motion_kind_2nd(UltVm *vm)
{
    NEED_ENT(vm);
    u64 k = ult_cext(E(vm))->motion2;
    vm->x[0] = k ? k : 0x7fb997a80ull;
    return 0;
}
// ref: FighterUtil::set_face_motion_by_priority / cancel_face_motion_by_priority: the face animation layer (presentation)
static int n_fu_nop(UltVm *vm) { (void)vm; return 0; }

// ref: KineticModule::get_kinetic_type(boma): FIGHTER_KINETIC_TYPE_* in force
static int n_k_kinetic_type(UltVm *vm) { NEED_ENT(vm); vm->x[0] = ult_cext(E(vm))->kinetic_type; return 0; }
// ref: KineticModule::get_sum_speed_length(boma, attribute): the length of the summed speed
static int n_k_sum_speed_length(UltVm *vm)
{
    NEED_ENT(vm);
    f32 s[2];
    ult_sum_speed(E(vm), s);
    a64_retf(vm, sm_sqrtf(s[0] * s[0] + s[1] * s[1]));
    return 0;
}
// ref: StatusModule::status_kind(boma)
static int n_s_status_kind(UltVm *vm) { NEED_ENT(vm); vm->x[0] = (u64)(s64)ult_cext(E(vm))->status; return 0; }
// ref: FighterUtil::get_ground_correct_kind_air_trans(boma&, int): GROUND_CORRECT_KIND_AIR_TRANS (7); a status that came from the ground (arg 0) leaves the
// ground correction as the air's. (The engine's own ground correction decides; the kind is only recorded.)
static int n_fu_correct_air_trans(UltVm *vm) { (void)vm; vm->x[0] = 7; return 0; }
// ref: FighterSpecializer_Snake::is_constraint_article(Fighter&, int article, ArticleOperationTarget) -> bool: the article is still in his hand (the grenade before the throw: its pull picks
// throw_m / _hi / _lw, a missing one throw_fail; claim ult.snake.grenade-hold)
static int n_snake_constraint(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = ult_article_constrained(W(vm), E(vm), (s32)vm->x[1]);
    return 0;
}
// ref: TurnModule::is_turn(boma): a landing turn is running
static int n_turn_is_turn(UltVm *vm) { NEED_ENT(vm); vm->x[0] = ult_cext(E(vm))->turn_frames > 0; return 0; }

// ---- MotionModule (blend weights are not simulated) ---------------------------------------------------------------------------

static int n_m_zero_f(UltVm *vm) { a64_retf(vm, 0.0F); return 0; }
// ref: FighterUtil::set_damage_fly_angle(boma, f32 cur, f32 rate, f32 max_step, compose) -> f32 (main+0x68df20, read from the code): the "rot" joint turns about x to the angle of the summed speed (the
// tumble's body roll): the target is lr x the direction in degrees; a target of the other sign than the current angle is taken at once, else the angle moves toward it by rate x the difference, at most
// max_step; the new angle is returned (the speed under 1e-5 leaves the angle). Claim ult.hit.meteor-reflect
static int n_fu_set_damage_fly_angle(UltVm *vm)
{
    NEED_ENT(vm);
    f32 cur = vm->v[0].f[0], rate = vm->v[1].f[0], step = vm->v[2].f[0];
    f32 s[2];
    ult_sum_speed_all(E(vm), s);
    f32 out = cur;
    // (only the meteor's roll is recorded: the other tumbles' poses equal the game's without it, tech_* / down_* / hits_tumble_*)
    if ((ult_cext(E(vm))->status == UST_DAMAGE_FLY_METEOR || ult_cext(E(vm))->status == UST_DAMAGE_FLY_ROLL) && sm_sqrtf(s[0] * s[0] + s[1] * s[1]) > 1e-5F) {
        f32 tgt = (f32)E(vm)->posture.facing * (ult_atan2(s[0], s[1]) * 180.0F / ULT_PI);
        f32 k = tgt * cur < 0.0F ? 1.0F : rate;
        out = tgt;
        if (k < 1.0F) {
            f32 d = (tgt - cur) * k;
            out = d + cur;
            if (sm_absf(d) > step) out = d + cur <= 0.0F ? cur - step : cur + step;
        }
        f32 v[3] = { out, 0.0F, 0.0F };
        ult_joint_rotate_set(W(vm), E(vm), ult_h40("rot"), v, (s32)vm->x[1], 0);
    }
    a64_retf(vm, out);
    return 0;
}
static int n_m_nop(UltVm *vm) { (void)vm; return 0; }

// ---- ControlModule (more) -----------------------------------------------------------------------------------------------------

// ref: ControlModule::reset_flick_sub_y(boma): the sub counter (pad +0xC2, main+0x3F8490) starts over. It is not the no-reset counter
// (+0xBA) that get_flick_no_reset_y reads, and nothing the sim runs reads the sub counter, so it has no state here (claim ult.item.throw-flick-no-reset)
static int n_c_reset_flick_sub_y(UltVm *vm) { NEED_ENT(vm); return 0; }
// ref: ControlModule::reset_trigger(boma): this frame's button triggers are used up
static int n_c_reset_trigger(UltVm *vm) { NEED_ENT(vm); ult_ext(E(vm))->pad.trigger = 0; return 0; }
// ref: ControlModule::is_jump_mini_button(boma) (main+0x6BDD50, the control's byte 0xAB9): the two jump buttons pressed together (ult_game.c controller_update; claim ult.jump.mini-button).
// The lua asks it with the jump button still down (a released button is a short hop by itself)
static int n_c_jump_mini_button(UltVm *vm) { NEED_ENT(vm); const UltPad *p = &ult_cext(E(vm))->pad; vm->x[0] = p->jump_mini != 0; return 0; }
// ref: ControlModule::clear_command_one(boma, cat, flag index): the command of that flag is used up
static int n_c_clear_command_one(UltVm *vm)
{
    NEED_ENT(vm);
    ult_cmd_clear_flag(W(vm), E(vm), (s32)vm->x[1], (u32)vm->x[2]);
    return 0;
}

// ---- WorkModule int64 (an int id's 64-bit value: ult_work.c) -----------------------------------------------------------------

static int n_w_set_int64(UltVm *vm)
{
    NEED_ENT(vm);
    UltExt *x = ult_ext(E(vm));
    u32 id = (u32)vm->x[2];
    if (!ult_wk_set_int64(x, id, vm->x[1])) return a64_fault(vm, "WorkModule::set_int64 id 0x%x", id);
    return 0;
}
static int n_w_get_int64(UltVm *vm)
{
    NEED_ENT(vm);
    UltExt *x = ult_ext(E(vm));
    u32 id = (u32)vm->x[1];
    u64 v = 0;
    if (!ult_wk_get_int64(x, id, &v)) return a64_fault(vm, "WorkModule::get_int64 id 0x%x", id);
    vm->x[0] = v;
    return 0;
}

// ---- sv_kinetic_energy (the control energy's multipliers) --------------------------------------------------------------------

static UltEnergy *ke_arg(UltVm *vm)
{
    LuaCtx *c = CX(vm);
    s32 id = (s32)as_int(sv_arg(c, 1));
    return id >= 0 && id < ULT_KE_COUNT ? &ult_ext(E(vm))->en[id] : NULL;
}
// ref: sv_kinetic_energy::set_accel_x_mul(L, id, v) / mul_x_accel_mul / mul_x_accel_add / mul_x_speed_max
static int n_sv_ke_set_accel_x_mul(UltVm *vm)
{
    NEED_ENT(vm);
    ult_lua_trace_stack(vm, "sv_kinetic_energy::set_accel_x_mul");
    UltEnergy *g = ke_arg(vm);
    if (g) g->mul_x = as_num(sv_arg(CX(vm), 2));
    return 0;
}
// ref: sv_kinetic_energy::set_chara_dir(L, id, lr): the energy's own facing (the motion energy moves along it); a status that turns its fighter after the energy's setup sets it again:
// the reversed down tilt (status_AttackLw3_common_param: reverse_lr, then set_chara_dir(KE_MOTION, lr); sp_pikachu_pbn2_crawl 522 moves along the new facing). Claim ult.attack.lw3-reverse
static int n_sv_ke_set_chara_dir(UltVm *vm)
{
    NEED_ENT(vm);
    UltEnergy *g = ke_arg(vm);
    if (g) g->lr = as_num(sv_arg(CX(vm), 2)) < 0.0F ? -1.0F : 1.0F;
    return 0;
}
static int n_sv_ke_mul_x_accel_mul(UltVm *vm)
{
    NEED_ENT(vm);
    ult_lua_trace_stack(vm, "sv_kinetic_energy::mul_x_accel_mul");
    UltEnergy *g = ke_arg(vm);
    if (g) g->mul_x = g->mul_x * as_num(sv_arg(CX(vm), 2));
    return 0;
}
static int n_sv_ke_mul_x_accel_add(UltVm *vm)
{
    NEED_ENT(vm);
    ult_lua_trace_stack(vm, "sv_kinetic_energy::mul_x_accel_add");
    UltEnergy *g = ke_arg(vm);
    if (g) g->add_x = g->add_x * as_num(sv_arg(CX(vm), 2));
    return 0;
}
// ref: sv_kinetic_energy::controller_set_accel_x_mul / _add(L, f32): the air / ground control energy's accel terms (accel = add * sign(stick) + mul * stick)
static int n_sv_ke_ctrl_accel_mul(UltVm *vm)
{
    NEED_ENT(vm);
    ult_ext(E(vm))->en[ULT_KE_CONTROL].mul_x = as_num(sv_arg(CX(vm), 1));
    return 0;
}
static int n_sv_ke_ctrl_accel_add(UltVm *vm)
{
    NEED_ENT(vm);
    ult_ext(E(vm))->en[ULT_KE_CONTROL].add_x = as_num(sv_arg(CX(vm), 1));
    return 0;
}
static int n_sv_ke_mul_x_speed_max(UltVm *vm)
{
    NEED_ENT(vm);
    ult_lua_trace_stack(vm, "sv_kinetic_energy::mul_x_speed_max");
    UltEnergy *g = ke_arg(vm);
    if (g && g->stable[0] >= 0.0F) g->stable[0] = g->stable[0] * as_num(sv_arg(CX(vm), 2));
    return 0;
}

// ref: ControlModule::is_remake_command(boma): the command buffer was rebuilt this frame (a re-input); none here
static int n_c_is_remake_command(UltVm *vm) { (void)vm; vm->x[0] = 0; return 0; }
static bool x_is_dk_landing(UltVm *vm)
{
    const UltExt *x = ult_cext(E(vm));
    return x->status == UST_LANDING && x->prev_status == UST_SPECIAL_LW && !strcmp(ult_char(W(vm), E(vm))->base.name, "donkey");
}
// ref: FighterMotionModuleImpl::is_valid_cancel_frame(boma, int, bool): the playing motion has a cancel frame
static int n_fm_valid_cancel_frame(UltVm *vm)
{
    NEED_ENT(vm);
    const UltMotionDef *m = ult_motion_def(W(vm), E(vm), ult_cext(E(vm))->motion);
    vm->x[0] = m && m->cancel_frame > 0;
    // FITTED (claim ult.dk.slap-landing): Donkey Kong's Landing init asks it with the Hand Slap's motion still playing (cancel frame 50) and the game answers no: the landing then plays over
    // param_special_lw landing_frame frames (rate 3.0, sp_donkey_air 778); the argument pair (-1, true) is not read
    if (x_is_dk_landing(vm)) vm->x[0] = 0;
    return 0;
}
// ref: TurnModule::set_turn(boma, motion, f32, bool, bool, bool): a turn over the next frames (the landing turn: the facing flips with reverse_lr; the
// engine's TurnModule counts the turn's frames, claim ult.landing.turn-frames)
static int n_turn_set_turn(UltVm *vm)
{
    NEED_ENT(vm);
    ult_ext(E(vm))->turn_frames = 8;
    return 0;
}

// ref: sv_kinetic_energy::add_speed(L, id, x, y): the energy's speed moves by the vector
// ref: sv_kinetic_energy::mul_speed(L, energy id, x factor, y factor): the energy's speed scaled
static int n_sv_ke_mul_speed(UltVm *vm)
{
    NEED_ENT(vm);
    ult_lua_trace_stack(vm, "sv_kinetic_energy::mul_speed");
    UltEnergy *g = ke_arg(vm);
    if (g) {
        g->speed[0] *= as_num(sv_arg(CX(vm), 2));
        g->speed[1] *= as_num(sv_arg(CX(vm), 3));
    }
    return 0;
}
static int n_sv_ke_add_speed(UltVm *vm)
{
    NEED_ENT(vm);
    ult_lua_trace_stack(vm, "sv_kinetic_energy::add_speed");
    UltEnergy *g = ke_arg(vm);
    if (g && CX(vm)->nls < 3 && g == &ult_ext(E(vm))->en[ULT_KE_GRAVITY]) {   // (add_speed(KE_GRAVITY, v): the one value is the y speed of the y-only energy; Banjo's air shot hop, sp_buddy_air 339; claim ult.buddy.air-shot-hop)
        g->speed[1] += as_num(sv_arg(CX(vm), 2));
    } else if (g) {
        g->speed[0] += as_num(sv_arg(CX(vm), 2));
        g->speed[1] += as_num(sv_arg(CX(vm), 3));
    }
    return 0;
}

// ref: GroundModule::is_passable_ground(boma): the floor under the fighter can be dropped through
static int n_g_is_passable(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = E(vm)->situation == SM_GROUND && (E(vm)->coll.floor_flags & SM_SURF_PASS) != 0;
    return 0;
}
// ref: StatusModule::status_kind_que_from_script(boma): the status a script queued with change_status_request_from_script, FIGHTER_STATUS_KIND_NONE (-1) when none; the engine runs a request at once (ult_request_status), so
// nothing is ever left queued (Min Min's ATTACK_JUMP main asks it after sub_GetLightItemImm: 0 read as a queued status ended the main, sp_tantan_smash 787; claim ult.tantan.status-que)
static int n_s_status_kind_que_from_script(UltVm *vm) { vm->x[0] = 0xFFFFFFFFu; return 0; }
// ref: StatusModule::prev_status_kind(boma, n): the status before (n = 0; the engine keeps one)
static int n_s_prev_status_kind(UltVm *vm) { NEED_ENT(vm); vm->x[0] = (u64)(s64)ult_cext(E(vm))->prev_status; return 0; }
// ref: PostureModule::pos_x / pos_y / pos_z / set_pos(boma, Vector3f const&)
static int n_p_pos_x(UltVm *vm) { NEED_ENT(vm); a64_retf(vm, E(vm)->posture.pos.x); return 0; }
static int n_p_pos_y(UltVm *vm) { NEED_ENT(vm); a64_retf(vm, E(vm)->posture.pos.y); return 0; }
static int n_p_pos_z(UltVm *vm) { NEED_ENT(vm); a64_retf(vm, E(vm)->posture.pos.z); return 0; }
static int n_p_set_pos(UltVm *vm)
{
    NEED_ENT(vm);
    f32 v[3];
    if (!a64_rd(vm, vm->x[1], v, sizeof v)) return 1;
    E(vm)->posture.pos = v3(v[0], v[1], v[2]);
    return 0;
}
// ref: PostureModule::set_pos_2d(boma, Vector2f const&): x and y (Steve's glide end puts him at the touch point; the touch point itself is the feet's, ult.pickel.glide-crash)
static int n_p_set_pos_2d(UltVm *vm)
{
    NEED_ENT(vm);
    f32 v[2];
    if (!a64_rd(vm, vm->x[1], v, sizeof v)) return 1;
    E(vm)->posture.pos.x = v[0], E(vm)->posture.pos.y = v[1];
    return 0;
}
// ref: ModelModule::set_joint_rotate(boma, Hash40 joint, Vector3f const& degrees, MotionNodeRotateCompose, MotionNodeRotateOrder): the joint turned by these angles after the animation
// (Sephiroth's Wing turns the body, Steve's mining arm aims; ult_skel.c ult_pose_world applies it; claim ult.lua.joint-rotate). Kept per entity in the unused second pose (Pose.target).
static int n_m_set_joint_rotate(UltVm *vm)
{
    NEED_ENT(vm);
    f32 v[3];
    if (!a64_rd(vm, vm->x[2], v, sizeof v)) return 1;
    if (g_ult_lua_trace) fprintf(g_ult_lua_trace, "  [tick %u st %d] set_joint_rotate(joint 0x%llx, (%g %g %g), compose %d, order %d)\n", W(vm)->tick, (int)ult_cext(E(vm))->status, (unsigned long long)(vm->x[1] & 0xFFFFFFFFFFull), (double)v[0], (double)v[1], (double)v[2], (int)vm->x[3], (int)vm->x[4]);
    ult_joint_rotate_set(W(vm), E(vm), vm->x[1] & 0xFFFFFFFFFFull, v, (s32)vm->x[3], (s32)vm->x[4]);
    return 0;
}
// ref: ModelModule::clear_joint_srt(boma, joint)
static int n_m_clear_joint_srt(UltVm *vm)
{
    NEED_ENT(vm);
    ult_joint_rotate_clear(W(vm), E(vm), vm->x[1] & 0xFFFFFFFFFFull);
    return 0;
}
// ref: PostureModule::set_rot(boma, Vector3f const&, int order) / rot(boma, axis) / rot_x / rot_z (boma, int): the model's rotation in degrees about its x, y, z (UltExt.rot; the pose's root
// turns by it, ult_pose_root: Meta Knight's Drill Rush and Wing-like dives, Steve's glide). The order argument is not read.
static int n_p_set_rot(UltVm *vm)
{
    NEED_ENT(vm);
    f32 v[3];
    if (!a64_rd(vm, vm->x[1], v, sizeof v)) return 1;
    UltExt *x = ult_ext(E(vm));
    x->rot[0] = v[0], x->rot[1] = v[1], x->rot[2] = v[2];
    return 0;
}
// (rot(boma, int) gives a pointer to the Vector3f, x y z read off it: Meta Knight's Drill Rush adds its turn to x every frame, lua2cpp_metaknight +0x32c8; the float it gave before
// read as 0 and the rush never turned past one step, PT1219; claim ult.metaknight.rush-steer)
static int ret_vec3(UltVm *vm, Vec3 p);
static int n_p_rot(UltVm *vm)
{
    NEED_ENT(vm);
    const UltExt *x = ult_cext(E(vm));
    return ret_vec3(vm, v3(x->rot[0], x->rot[1], x->rot[2]));
}
static int n_p_rot_x(UltVm *vm) { NEED_ENT(vm); a64_retf(vm, ult_cext(E(vm))->rot[0]); return 0; }
static int n_p_rot_z(UltVm *vm) { NEED_ENT(vm); a64_retf(vm, ult_cext(E(vm))->rot[2]); return 0; }
// ref: HitModule::set_hit_stop_mul / MotionAnimcmdModule::flush / MotionModule::add_motion_2nd: presentation and layers the sim doesn't run
static int n_misc_nop(UltVm *vm) { (void)vm; return 0; }
int ult_n_jack_add_rebel(UltVm *vm);          // (Joker's Rebellion Gauge and Arsene's summon: ult_ft_jack.c)
// ref: FighterSpecializer_Edge::set_one_winged_light_weight_data(Fighter&, bool): JUMP_AERIAL's pre at the wing's extra jump (ult_edge_owa.c)
static int n_edge_light_weight(UltVm *vm)
{
    NEED_ENT(vm);
    ult_edge_owa_set_light_weight(W(vm), E(vm), (vm->x[1] & 1u) != 0);
    return 0;
}
int ult_n_jack_summon_dispatch(UltVm *vm);
int ult_n_opponent_lr_1on1(UltVm *vm);   // (ult_special_command.c)
int ult_n_reset_special_command(UltVm *vm);
int ult_n_delete_command(UltVm *vm);
int ult_n_cmd_step_zero(UltVm *vm);   // (ult_special_command.c)
// ref: WorkModule::set_customize_no(boma, no, category): the row of the fighter's param_special_<n|s|hi|lw> list its get_param_float reads (claim ult.lua.customize-no)
static int n_w_set_customize_no(UltVm *vm)
{
    NEED_ENT(vm);
    u32 no = (u32)vm->x[1], cat = (u32)vm->x[2];   // (the row first, then the special's number: Burn Knuckle (1, 1), Crack Shoot (1, 3))
    if (cat < 4 && no < 4) {
        UltExt *x = ult_ext(E(vm));
        x->cust_no = (u8)((x->cust_no & ~(3u << (cat * 2))) | no << (cat * 2));
    }
    return 0;
}
// ref: ControlModule::special_s_turn(boma) -> COMMAND_TURN_LR: the side the side special's stick points to in the world (1 LEFT, 2 RIGHT, 0 in the 0.3 dead zone), not against the
// facing: the status code compares it with lr itself (lua2cpp_dolly SPECIAL_S pre @29fc0: lr -1 and RIGHT, or lr 1 and LEFT, is Crack Shoot's SPECIAL_B 494; lua2cpp_jack's gun escape: lr -1
// and LEFT is ESCAPE_F). The answer "1 = toward the facing" matched sp_dolly_air 547 (facing -1, stick +1) only by the facing being left: Terry facing right took the stick toward him
// for Crack Shoot and away for Burn Knuckle (playtest 2026-12-30 Terry note 1). Claim ult.special.s-turn
// ref: FighterControlModuleImpl::get_special_s_turn / get_attack_s3_turn / get_attack_s4_turn(boma) -> COMMAND_TURN_LR (0 none, 1 left, 2 right): the side input's direction while the stick is past the dead
// zone; Min Min's code compares it with the facing (fn_4efb0: facing left and RIGHT, or facing right and LEFT, is a turn = the BEHIND arm motions; claim ult.tantan.turn-command)
static int n_c_turn_command(UltVm *vm)
{
    NEED_ENT(vm);
    f32 sx = ult_cext(E(vm))->pad.stick[0];
    vm->x[0] = sx > 0.3F ? 2 : sx < -0.3F ? 1 : 0;
    return 0;
}
// ref: GroundModule::select_cliff_hangdata(boma, index): the ledge catch box set for the status (vl.prc cliff_hang_data[index]; ult_cliff.c find_ledge)
static int n_g_select_hangdata(UltVm *vm)
{
    NEED_ENT(vm);
    s32 cw = 0;
    (void)ult_wk_get_int(ult_cext(E(vm)), ULT_WK_CLIFF, &cw);
    // (the status's own code: at once; a game script's select waits for the next record, ult_game.c; a pending one is kept)
    (void)ult_wk_set_int(ult_ext(E(vm)), ULT_WK_CLIFF, (cw & ~(0x7F << 1)) | (((s32)vm->x[1] & 0x7F) << 1));
    return 0;
}
// GroundModule::is_floor_vanishing: the floor under the fighter is one that goes away (a stage's timed block); the stages here have none (Bowser Jr.'s dash off an edge takes the cliff jump, sp_koopajr_ground 552)
static int n_g_floor_vanishing(UltVm *vm) { vm->x[0] = 0; return 0; }
// ref: GroundModule::set_correct(boma, kind): the kind the engine's ground pass uses after the status's main, last call wins (GroundModule::correct also applies it at once, n_g_correct). Only the
// Egg Roll's (lua2cpp_yoshi fn_24b60: GROUND with the stick toward the facing at a ledge, CLIFF_STOP else) is modelled; the other fighters' calls stay unmodelled (claim ult.yoshi.roll-edge)
static int n_g_set_correct(UltVm *vm)
{
    NEED_ENT(vm);
    s32 kind = (s32)vm->x[1];
    const UltChar *c = ult_char(W(vm), E(vm));
    if (!strcmp(c->base.name, "yoshi") && ult_cext(E(vm))->status == 0x1E3 && kind >= 0 && kind <= 10 && kind != 8 && kind != 5) ult_ext(E(vm))->correct_air = (u8)(kind + 1);
    return 0;
}
// ref: AttackModule::sleep(boma, bool): the attack parts stay but are asleep (no hit, not in the probe's list); Yoshi's Egg Roll sleeps them at a ledge with the stick neutral
// (lua2cpp_yoshi fn_24b60: is_ottotto(1.5)); claim ult.yoshi.roll-sleep
static int n_atk_sleep(UltVm *vm)
{
    NEED_ENT(vm);
    if (!strcmp(ult_char(W(vm), E(vm))->base.name, "yoshi") || !strcmp(ult_char(W(vm), E(vm))->base.name, "koopajr")) ult_ext(E(vm))->atk_sleep = (u8)(vm->x[1] & 1);   // (only the Egg Roll's and the Clown Car dash's calls are modelled; claim ult.koopajr.dash-sleep)
    return 0;
}
// ref: sv_fighter_util::switch_squat_motion(L, int): which squat-wait animation plays next (0 for "squat_wait", k for squat_wait_(k + 1))
static int n_sv_switch_squat_motion(UltVm *vm)
{
    NEED_ENT(vm);
    const UltChar *c = ult_char(W(vm), E(vm));
    vm->x[0] = 0;
    if (c->nsquat_wait) {
        for (int i = 2; i <= 5; i++) {
            char nm[16];
            snprintf(nm, sizeof nm, "squat_wait_%d", i);
            if (c->squat_wait_anims[0].kind == ult_hash40(nm)) vm->x[0] = (u64)(i - 1);
        }
    }
    return 0;
}

// ref: GroundModule::pass_floor(boma): the floor under the fighter is passed (its line ignored until the body is clear of it, ult_env.c)
static int n_g_pass_floor(UltVm *vm)
{
    NEED_ENT(vm);
    if (E(vm)->coll.floor_line >= 0) E(vm)->coll.ignore_line = E(vm)->coll.floor_line;
    return 0;
}
// ref: KineticModule::add_speed(boma, Vector3f const&): the speed added to the energies that move the fighter: x to the control, y to the gravity
static int n_k_add_speed(UltVm *vm)
{
    NEED_ENT(vm);
    f32 v[3];
    if (!a64_rd(vm, vm->x[1], v, sizeof v)) return 1;
    UltExt *x = ult_ext(E(vm));
    // a type that turns on the stop energy and neither of those two (Bowser Jr.'s own 100 .. 104, sp_koopajr_ground 377: claim ult.kinetic.add-speed-stop) takes the speed there
    bool to_stop = (x->en_on & (1u << ULT_KE_STOP)) && !(x->en_on & (1u << ULT_KE_CONTROL));
    if (to_stop) x->en[ULT_KE_STOP].speed[0] += v[0] * (f32)E(vm)->posture.facing;   // (the vector is in the fighter's frame: x forward)
    else x->en[ULT_KE_CONTROL].speed[0] += v[0] * (f32)E(vm)->posture.facing;
    if ((x->en_on & (1u << ULT_KE_STOP)) && !(x->en_on & (1u << ULT_KE_GRAVITY))) x->en[ULT_KE_STOP].speed[1] += v[1];
    else x->en[ULT_KE_GRAVITY].speed[1] += v[1];
    return 0;
}

// ref: ControlModule::get_stick_x_no_clamp / _y_no_clamp(boma): the stick without the dead zone or the clamp (the axis byte over its 120 reach)
static int n_c_stick_x_nc(UltVm *vm) { NEED_ENT(vm); a64_retf(vm, (f32)E(vm)->input.raw.stick_x * (1.0F / 120.0F)); return 0; }
static int n_c_stick_y_nc(UltVm *vm) { NEED_ENT(vm); a64_retf(vm, (f32)E(vm)->input.raw.stick_y * (1.0F / 120.0F)); return 0; }
// ref: MotionModule::prev_frame(boma) / rate(boma): the motion's previous frame / rate
static int n_m_prev_frame(UltVm *vm) { NEED_ENT(vm); a64_retf(vm, ult_cext(E(vm))->prev_frame); return 0; }
static int n_m_rate(UltVm *vm) { NEED_ENT(vm); a64_retf(vm, ult_cext(E(vm))->rate); return 0; }
// ref: MotionModule::is_flag_start_1_frame_from_motion_kind(boma, hash): the motion's 1-frame start flag (blend start); not told apart
// ref: MotionModule::update_rate(boma) -> f32: the step the motion takes this frame (the rate x the script's rate multiplier x Hero's Slow factor 1/4): JumpSquat's end test is
// `end <= frame + update_rate` (sp_brave_vk_slow 904 .. 916). It used to answer only under Slow and leave the register as the frame the call before left, which made the test
// `end <= 2 x frame`: a jump squat whose rate is not 1 (Kazuya's 7 frames in 6) ended at its 4th tick, the game's at the 7th (sp_demon_air 305 against 308; claim ult.motion.update-rate)
static int n_m_update_rate(UltVm *vm)
{
    NEED_ENT(vm);
    f32 sm = ult_brave_slow_mag(W(vm), E(vm));
    a64_retf(vm, ult_cext(E(vm))->rate * (ult_cext(E(vm))->rate_mul > 0.0F ? ult_cext(E(vm))->rate_mul : 1.0F) * sm);
    return 0;
}
static int n_m_flag_start_1(UltVm *vm) { (void)vm; vm->x[0] = 0; return 0; }
// ref: MotionModule::is_flag_start_1_frame_from_motion_kind(boma, hash): true for Ken's attack_command3 (the held A of ATTACK_COMMAND1 changes to it at abnormal_attack_cliff_max - 1 = 7,
// sp_ken_w47a_c632h 482: the motion shows frame 7 where the plain 8 was one late); the other motions are not told apart. Claim ult.ryu.command3-start
// (wave 50d: and wall_damage, the tumble of a victim blown flat from behind: the lua starts it at wall_damage_start_frame - 1 = 3, sp_wolf_nrm_usmash_dsmash 899; claim ult.w50d.wall-damage)
static int n_m_flag_start_1_kind(UltVm *vm) { u64 k = vm->x[1] & 0xFFFFFFFFFFull; vm->x[0] = k == ult_hash40("attack_command3") || k == ult_hash40("wall_damage"); return 0; }
// ref: ModelModule::set_joint_scale(boma, Hash40 joint, Vector3f const&): the joint's scale; the shield bubble is the "throw" joint's (the guard's
// calc_shield_scale sets it), so its size follows
static int n_model_set_joint_scale(UltVm *vm)
{
    NEED_ENT(vm);
    f32 v[3];
    if (!a64_rd(vm, vm->x[2], v, sizeof v)) return 1;
    if (g_ult_lua_trace) fprintf(g_ult_lua_trace, "  set_joint_scale(0x%llx, %g %g %g)\n", (unsigned long long)(vm->x[1] & 0xFFFFFFFFFFull), (double)v[0], (double)v[1], (double)v[2]);
    return 0;
}
// ref: ShieldModule::set_status(boma, int type, ShieldStatus status, int): the shield up (SHIELD_STATUS_NORMAL 1 / NORMAL_GLOBAL 2) or off; its size from the health
static int n_shield_set_status(UltVm *vm)
{
    NEED_ENT(vm);
    Entity *e = E(vm);
    u32 st = (u32)vm->x[2];
    // (type 0 is the counters' own shield (Marth's Counter: set_status(0, NORMAL) from frame 5), not the guard's bubble the trace's shield.active shows; the guard asks for the type
    // FighterUtil::get_shield_type_of_guard gives, 1; claim ult.lua.shield-type)
    if ((u32)vm->x[1] == 0 && ult_ext(e)->status >= UST_SPECIAL_N) {
        // the counter's own shield (claim ult.counter.hit): up on NORMAL, off on NONE; only the fighters whose absorb is modelled (ult_counter_hit_status)
        if (ult_ext(e)->status == UST_SPECIAL_LW && ult_counter_hit_status(W(vm), e)) e->hit.shield.counter = (st == 1 || st == 2) ? 1 : 0;
        return 0;   // (the guard statuses ask with type 0 too: hits_shield 370)
    }
    if (st == 1 || st == 2) {
        if (!e->hit.shield.active) e->hit.shield.radius = ult_shield_scale(W(vm), e, e->hit.shield.health);   // (a shield already up keeps its size)
        e->hit.shield.active = 1;
    } else if (ult_lua_exit_next() != UST_GUARD_DAMAGE) {   // (a hit on the shield keeps the bubble: the C++ shield is not rebuilt, its size stays; the guard's exit turns it off and GuardDamage's init on again)
        e->hit.shield.active = 0;
    }
    return 0;
}
// ref: FighterUtil::get_shield_type_of_guard(int): the shield type a guard of that kind raises (SHIELD_TYPE_GUARD; a just shield's types aren't told apart)
static int n_fu_shield_type(UltVm *vm) { vm->x[0] = 1; return 0; }
// ref: sv_math::vec2_length(x, y) -> float; vec2_normalize(x, y) -> Vector2f (in s0, s1)
static int n_sv_vec2_length(UltVm *vm)
{
    f32 x = vm->v[0].f[0], y = vm->v[1].f[0];
    a64_retf(vm, sm_sqrtf(x * x + y * y));
    return 0;
}
static int n_sv_vec2_normalize(UltVm *vm)
{
    f32 x = vm->v[0].f[0], y = vm->v[1].f[0];
    f32 l = sm_sqrtf(x * x + y * y);
    if (l > 0.0F) x /= l, y /= l;
    vm->v[0].d[0] = vm->v[0].d[1] = vm->v[1].d[0] = vm->v[1].d[1] = 0;
    vm->v[0].f[0] = x;
    vm->v[0].f[1] = y;   // a Vector2f is returned both as the pair s0, s1 and packed in d0: the generated code reads either
    vm->v[1].f[0] = y;
    return 0;
}
// ref: sv_kinetic_energy::enable(L, id): the energy on
static int n_sv_ke_enable(UltVm *vm)
{
    NEED_ENT(vm);
    s32 id = (s32)as_int(sv_arg(CX(vm), 1));
    if (id >= 0 && id < ULT_KE_COUNT) ult_energy_enable(E(vm), id, true);
    return 0;
}
// ref: FighterUtil::is_valid_just_shield(boma&): a just shield may happen now (the window after the guard starts); the hit code decides
static int n_fu_valid_just_shield(UltVm *vm) { NEED_ENT(vm); vm->x[0] = 1; return 0; }
// ref: FighterUtil::is_valid_just_shield_reflector(boma&): the reflector variant (Fox's shield isn't one)
static int n_fu_valid_just_reflector(UltVm *vm) { (void)vm; vm->x[0] = 0; return 0; }
// ref: ItemModule::pickup_item(boma, size, ...): the item in reach into the hand (ult_article_pickup.inc); is_success_pickup_item: an item is held
static int n_item_pickup(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = ult_item_pickup(W(vm), E(vm));
    return 0;
}
static int n_item_pickup_ok(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = ult_item_held(W(vm), E(vm)) != NULL;
    return 0;
}

// ref: ControlModule::reset_flick_sub_x(boma): the sub counter (pad +0xC0, main+0x3F8480), not get_flick_no_reset_x's (+0xB8): see reset_flick_sub_y
static int n_c_reset_flick_sub_x(UltVm *vm) { NEED_ENT(vm); return 0; }
// ref: MotionModule::weight(boma): the main layer's weight (what set_weight / set_weight_rate left: 1 less the second layer's, ult_pose_local)
static int n_m_weight(UltVm *vm)
{
    NEED_ENT(vm);
    a64_retf(vm, 1.0F - ult_cext(E(vm))->sf[ULT_SF_M2_WEIGHT]);
    return 0;
}
// (a FighterUtil query answered 0)
static int n_fu_zero(UltVm *vm) { (void)vm; vm->x[0] = 0; return 0; }
// ref: FighterUtil::get_team_color(boma&) -> EColorKind: the player's colour, the index into effect.prc's colour lists (presentation). In a free-for-all
// it is the port's (P1 red 0, P2 blue 1, P3 yellow 2, P4 green 3, P5 .. P8 4 .. 7): the Dead init hands it to get_effect_team_color(dead_effect_color), and
// the game's KO blast of P2 is blue (sp_captain_ko_fs70 398-410). It returned 0 for everyone, so every KO blast was P1's red (claim ult.dead.blast-colour).
// The sim has no teams; a body of no port (-1) takes 0.
static int n_fu_team_color(UltVm *vm)
{
    const Entity *e = CX(vm)->e;
    s32 k = e && e->kind == SM_KIND_FIGHTER ? e->fighter.port : 0;
    vm->x[0] = (u64)(k >= 0 && k < 8 ? k : 0);
    return 0;
}
// ref: FighterUtil::get_effect_team_color(EColorKind, Hash40 name) -> Vector3f: entry `kind` of effect.prc's colour list `name` (claim ult.vfx.effect-team-colour;
// the damage-fly status asks it with FIGHTER_INSTANCE_WORK_ID_INT_ATTACKER_COLOR for flyroll_smoke_effect_color / flyroll_aura_effect_color and hands the
// result to set_rgb_partial_last). Unbound it returned whatever s0..s2 held (1, 0, 0 on every launch: the trail a saturated red). Presentation only.
static int n_fu_effect_team_color(UltVm *vm)
{
    f32 r = 1.0F, g = 1.0F, b = 1.0F;
    const Entity *e = CX(vm)->e;
    const UltChar *c = e ? ult_char(W(vm), e) : NULL;
    const u64 name = vm->x[1] & 0xFFFFFFFFFFull;
    const u32 kind = (u32)vm->x[0];
    for (u32 i = 0; c && i < c->nteamcol; i++)
        if (c->teamcol[i].name == name && c->teamcol[i].n) {
            const u32 k = kind < c->teamcol[i].n ? kind : c->teamcol[i].n - 1;
            r = c->teamcol[i].rgb[k][0], g = c->teamcol[i].rgb[k][1], b = c->teamcol[i].rgb[k][2];
            break;
        }
    vm->v[0].d[0] = vm->v[0].d[1] = 0;   // (the Vector3f by value both ways the generated code reads one: three lanes of q0, and s0 .. s2)
    vm->v[0].f[0] = r, vm->v[0].f[1] = g, vm->v[0].f[2] = b;
    vm->v[1].f[0] = g, vm->v[2].f[0] = b;
    return 0;
}
// ref: sv_fighter_util::get_guard_damage_motion_rate(L, frames): the guard-damage motion over the stun's frames (rate = end / frames; ult_damage.c)
static int n_sv_guard_damage_rate(UltVm *vm)
{
    NEED_ENT(vm);
    const UltChar *c = ult_char(W(vm), E(vm));
    const UltMotionDef *m = ult_motion_def(W(vm), E(vm), ult_motion_index(c, ult_hash40("guard_damage")));
    s32 stun = ult_cext(E(vm))->shield_stun;
    a64_retf(vm, m && stun > 0 ? m->end / (f32)stun : 1.0F);
    return 0;
}
// ref: sv_math::bezier_curve(p0, p1, p2, p3, t) -> float: the cubic Bernstein form of the four values at t (the air dodge's back step uses 0.5, 0.8, 0.9, 1)
static int n_sv_bezier(UltVm *vm)
{
    f32 p0 = vm->v[0].f[0], p1 = vm->v[1].f[0], p2 = vm->v[2].f[0], p3 = vm->v[3].f[0], t = vm->v[4].f[0];
    f32 u = 1.0F - t;
    a64_retf(vm, p0 * u * u * u + 3.0F * p1 * u * u * t + 3.0F * p2 * u * t * t + t * t * t * p3);
    return 0;
}

// ---- ShakeModule (the screen shake: presentation only) -----------------------------------------------------------------------

static int n_shake_nop(UltVm *vm) { (void)vm; return 0; }

// ---- CameraModule ---------------------------------------------------------------------------------------------------------

// ref: CameraModule::set_run(boma, int): the camera's run state (presentation only)
static int n_cam_nop(UltVm *vm) { (void)vm; return 0; }

// ---- JostleModule / SlowModule -------------------------------------------------------------------------------------------

// ref: JostleModule::weight(boma): the fighter's own weight (jostle_weight); target_weight: the weight of the fighter it pushes (0 none)
static int n_j_weight(UltVm *vm)
{
    NEED_ENT(vm);
    a64_retf(vm, ult_fp(W(vm), E(vm), "jostle_weight"));
    return 0;
}
static int n_j_target_weight(UltVm *vm)
{
    NEED_ENT(vm);
    a64_retf(vm, ult_cext(E(vm))->j_tw);
    return 0;
}
// ref: SlowModule::is_skip(boma): the slow-motion skip frame (no slow here)
static int n_slow_is_skip(UltVm *vm) { vm->x[0] = 0; return 0; }
// ref: SlowModule::clear(boma): ends the object's own slow (ult_slow_clear)
static int n_slow_clear(UltVm *vm)
{
    if (E(vm) && E(vm)->kind == SM_KIND_FIGHTER) ult_slow_clear(ult_ext(E(vm)));
    return 0;
}

// ---- GroundModule ---------------------------------------------------------------------------------------------------------

// ref: GroundModule::get_down_friction(boma): the floor's friction, 1 on ordinary floor (the engine's floors have no slipperiness yet)
static int n_g_down_friction(UltVm *vm) { a64_retf(vm, 1.0F); return 0; }

// ref: GroundModule::is_touch(boma, flags): whether the fighter's collision touches any side asked (GROUND_TOUCH_FLAG_*: UP 1, LEFT 2, RIGHT 4, DOWN 8,
// SIDE 6; the diagonal corners aren't told apart)
static int n_g_is_touch(UltVm *vm)
{
    NEED_ENT(vm);
    u32 f = (u32)vm->x[1], t = 0;
    const Entity *e = E(vm);
    // (a ceiling touched in the last collision step: ceil_line keeps the last ceiling met for good, so every jump after a bonk under the stage read UP and
    // the common JUMP went to STOP_CEIL (0x6D) at its first tick; fuzzer stuck_status 109 of Lucas, Nana, Game & Watch, PB-FZ-C; claim ult.ground.is-touch-ceil)
    if ((e->coll.mask_curr | e->coll.mask_stat) & SM_COLL_CEIL) t |= 1;
    // (a wall the body touches, not the nearest wall line the sweep found: Fox leaving the ledge beside the stage's face is not in contact, sp_dedede_gordo_angle 864; claim ult.ground.is-touch-wall)
    // (LEFT is the body's left side, which meets a +x facing RWALL line; RIGHT the right side and an LWALL line; a clinging fighter touches its wall: ult_wall_touch.
    // The game's cling check takes the stick toward the side it reads: Greninja with the wall on his right clings with the stick right, sp_gekkouga_cling_hold; claim ult.wall.touch-side)
    t |= ult_wall_touch(W(vm), e);
    if (e->situation == SM_GROUND && ult_cext(e)->status != 201) t |= 8;   // (BURY_WAIT's exit would put the fighter on the touch point; the engine puts it back on the floor, ult_bury_offset)
    vm->x[0] = (f & t) != 0;
    return 0;
}

// ref: GroundModule::is_attachable(boma, touch flag): the wall the side touches can be clung to and jumped off (its line lacks the LVD not_attach bit; ult_wall.c,
// claim ult.wall.attachable)
static int n_g_is_attachable(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = ult_wall_attachable(W(vm), E(vm), (u32)vm->x[1]);
    return 0;
}
// ref: sv_fighter_util::adjust_wall(L, lr, dir, f32, bool, bool): the fighter turned to lr and its side put on the wall it touches (ult_wall.c, claim ult.wall.adjust)
static int n_sv_adjust_wall(UltVm *vm)
{
    NEED_ENT(vm);
    ult_wall_adjust(W(vm), E(vm), vm->v[0].f[0], vm->v[1].f[0]);
    return 0;
}
// ref: GroundModule::is_attach(boma): the ground module holds the body on a wall (the cling statuses' mains leave for FALL without it)
static int n_g_is_attach(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = ult_wall_attached(W(vm), E(vm));
    return 0;
}
// ref: GroundModule::get_touch_wall_cliff_pos(boma, touch flag, Vector2f *out) -> bool: the ledge over the wall the side touches (the cling check refuses a
// cling closer under it than attach_wall_ignore_cliff_dist; ult_wall.c, claim ult.wall.cliff-pos)
static int n_g_touch_wall_cliff_pos(UltVm *vm)
{
    NEED_ENT(vm);
    Vec2 p;
    bool ok = ult_wall_cliff_pos(W(vm), E(vm), (u32)vm->x[1], &p);
    if (ok && vm->x[2]) {
        f32 v[2] = { p.x, p.y };
        a64_wr(vm, vm->x[2], v, sizeof v);
    }
    vm->x[0] = ok;
    return 0;
}

// ref: GroundModule::is_status_cliff(boma): the ground module is in its cliff state (entry_cliff .. leave_cliff)
static bool popo_belay_cliff_status(World *w, const Entity *e)   // (the climbers' Belay statuses whose ground module is in the cliff state with a ledge in the box: ult_cliff_scan)
{
    const s32 st = ult_cext(e)->status;
    if (st != 478 && st != 485 && st != 487 && st != 489) return false;
    const char *n = ult_char(w, e)->base.name;
    return !strcmp(n, "popo") || !strcmp(n, "nana");
}
static int n_g_is_status_cliff(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = ult_cext(E(vm))->cliff_held != 0 || ult_tether_ledge(W(vm), E(vm), false) ||   // (an air tether checking: its box's ledge, ult_cliff.c; PB-T-TETHER)
               (popo_belay_cliff_status(W(vm), E(vm)) && ult_cliff_scan(W(vm), E(vm), false));   // (the Belay: a ledge in the box, claim ult.popo.belay-cliff)
    return 0;
}
// ref: GroundModule::can_entry_cliff(boma): a ledge the fighter may catch is in the selected box. Only the air tether's check asks it here (the plain catch is the engine's
// ult_cliff_check); 0 otherwise as before. can_entry_cliff_same(boma, Vector2f&): the ledge it hangs from is in the box (AIR_LASSO_HANG's catch, -> CLIFF_CATCH_MOVE)
static int n_g_can_entry_cliff(UltVm *vm)
{
    NEED_ENT(vm);
    // (the climbers' partner flights catch by their own main: CLIFF_CATCH_MOVE with the catch set up here, claim ult.popo.belay-cliff)
    vm->x[0] = ult_tether_ledge(W(vm), E(vm), false) || (popo_belay_cliff_status(W(vm), E(vm)) && ult_cext(E(vm))->status != 478 && ult_cliff_scan(W(vm), E(vm), true));
    return 0;
}
static int n_g_can_entry_cliff_same(UltVm *vm) { NEED_ENT(vm); vm->x[0] = ult_tether_ledge(W(vm), E(vm), true); return 0; }
// ref: GroundModule::is_miss_foot(boma) (main; not read): the floor ran out under a fighter in a ground status, the engine's own flag. Modelled as: in the air for no more than one record and not
// rising (the slip, the damage and the down damage statuses ask it to pick MISS_FOOT over a plain fall; sp_donkey_nrm_utilt_dtilt_jab 595; claim ult.w53f.miss-foot)
static int n_g_is_miss_foot(UltVm *vm)
{
    NEED_ENT(vm);
    const Entity *e = E(vm);
    f32 sp[2];
    ult_sum_speed(e, sp);
    vm->x[0] = e->situation == SM_AIR && ult_cext(e)->air_frame <= 1 && sp[1] <= 0.0F;
    return 0;
}
// ref: GroundModule::entry_cliff(boma) / leave_cliff(boma): the held ledge (the catch picked it); entering robs whoever held it
static int n_g_entry_cliff(UltVm *vm) { NEED_ENT(vm); ult_cliff_entry(W(vm), E(vm)); return 0; }
static int n_g_leave_cliff(UltVm *vm) { NEED_ENT(vm); ult_ext(E(vm))->cliff_held = 0; return 0; }
static int ret_vec3(UltVm *vm, Vec3 p);
// ref: GroundModule::hang_cliff_pos(boma) -> Vector2f: the held ledge's point; hang_cliff_dir(boma) -> float: the facing that hangs from it
static int n_g_hang_cliff_pos(UltVm *vm)
{
    NEED_ENT(vm);
    Vec2 p = { 0.0F, 0.0F };
    ult_cliff_point(W(vm), E(vm), &p);
    vm->v[0].d[0] = vm->v[0].d[1] = 0;
    vm->v[0].f[0] = p.x;
    vm->v[0].f[1] = p.y;   // (read as the pair s0, s1 or packed in d0)
    vm->v[1].d[0] = vm->v[1].d[1] = 0;
    vm->v[1].f[0] = p.y;
    // (and by pointer in x0: status_CliffWait's init out of AIR_LASSO_REWIND and the tether's REACH init read [x0], [x0 + 4]; PB-T-TETHER, the wait stood at x 0)
    return ret_vec3(vm, v3(p.x, p.y, 0.0F));
}
// ref: GroundModule::hang_cliff_pos_3f(boma) -> Vector3f: the same point with the ground's depth (0 on these stages); FighterStatusUniqProcessAirLassoReach_exec_fix_pos_common
// (the air tether's hang, PB-T-TETHER: unbound, AIR_LASSO_HANG's main faulted every frame)
static int n_g_hang_cliff_pos_3f(UltVm *vm)
{
    NEED_ENT(vm);
    Vec2 p = { 0.0F, 0.0F };
    ult_cliff_point(W(vm), E(vm), &p);
    vm->v[0].d[0] = vm->v[0].d[1] = 0;   // (a Vector3f by value: three lanes of q0)
    vm->v[0].f[0] = p.x;
    vm->v[0].f[1] = p.y;
    vm->v[0].f[2] = 0.0F;
    return 0;
}
static int n_g_hang_cliff_dir(UltVm *vm) { NEED_ENT(vm); a64_retf(vm, (f32)-ult_cext(E(vm))->cliff_lr); return 0; }   // (the code sets the fighter's lr to its opposite)
// ref: GroundModule::get_up_pos(boma) -> float32x4_t: the ground shape's top point (x, y in s0, s1)
static int n_g_get_up_pos(UltVm *vm)
{
    NEED_ENT(vm);
    Vec2 p;
    ult_cliff_up_pos(W(vm), E(vm), &p);
    vm->v[0].d[0] = vm->v[0].d[1] = 0;
    vm->v[0].f[0] = p.x;
    vm->v[0].f[1] = p.y;
    return 0;
}
// ref: GroundModule::set_shape_flag(boma, flag, on): the ground shape's modify flags (RHOMBUS_MODIFY FRONT_FIX ...); the rhombus is the
// engine's own per status (ult_air_rhombus), so nothing to keep
static int n_g_set_shape_flag(UltVm *vm) { (void)vm; return 0; }
// ref: DamageModule::damage(boma, index) -> float: the fighter's damage (percent)
static int n_dm_damage(UltVm *vm) { NEED_ENT(vm); a64_retf(vm, E(vm)->fighter.percent); return 0; }
// ref: MotionModule::trans_tra(boma, Vector3f *out, bool, bool): the motion's root translation this frame (Trans, scaled), world x along the facing
static int n_m_trans_tra(UltVm *vm)
{
    NEED_ENT(vm);
    const UltExt *x = ult_cext(E(vm));
    Vec3 t = ult_trans_at(W(vm), E(vm), x->motion, x->frame);
    f32 sc = ult_fp(W(vm), E(vm), "scale");
    f32 v[3] = { (f32)E(vm)->posture.facing * t.z * sc, t.y * sc, 0.0F };
    a64_wr(vm, vm->x[1], v, sizeof v);
    return 0;
}
// ---- the damage family (DamageModule, StopModule, sv_information) ---------------------------------------------------------------------

// ref: sv_information::owner_handi(lua) -> f32 on the stack: the handicap of the fighter that owns the hit (0: no handicap rule; Bury reads it for the clatter time)
static int n_sv_owner_handi(UltVm *vm)
{
    NEED_ENT(vm);
    sv_ret(CX(vm), (UltLuaVal){ L2C_NUM, 0, raw_f(0.0F) });
    vm->x[0] = 1;
    a64_retf(vm, 0.0F);
    return 0;
}
// ref: sv_information::owner_rank(lua) -> the rank of the hit's owner among the fighters (the bind / song / sleep clatter time takes bonus x (3 - rank); 0 in a 1v1 where the trace has no rank term: claim ult.mewtwo.disable-bind)
static int n_sv_owner_rank(UltVm *vm)
{
    NEED_ENT(vm);
    sv_ret(CX(vm), (UltLuaVal){ L2C_NUM, 0, raw_f(0.0F) });
    vm->x[0] = 1;
    a64_retf(vm, 0.0F);
    return 0;
}
// ref: sv_information::damage_log_value(lua, key hash): a field of the damage log the last hit applied (DamageModule +0x80; claim ult.lua.damage-log).
// The keys are ParamLabels' names; the ones no label names read 0 and are listed by the lenient run.
static int n_sv_damage_log_value(UltVm *vm)
{
    NEED_ENT(vm);
    LuaCtx *c = CX(vm);
    const UltExt *x = ult_cext(E(vm));
    const UltDamageLog *l = &x->dlog;
    u64 key = as_hash_of(sv_arg(c, 1)) & 0xFFFFFFFFFFull;
    UltLuaVal r = { L2C_INT, 0, 0 };
    switch (key) {
    case 0x08a4d707f7ull: r = (UltLuaVal){ L2C_NUM, 0, raw_f(l->reaction) }; break;           // reaction (knockback)
    case 0x0ee085517cull: r = (UltLuaVal){ L2C_NUM, 0, raw_f(l->reaction_frame) }; break;     // reaction_frame
    case 0x0500814509ull: r = (UltLuaVal){ L2C_NUM, 0, raw_f(l->angle) }; break;              // angle (rad)
    case 0x0ba5d667d4ull: r = (UltLuaVal){ L2C_NUM, 0, raw_f(l->speed[0]) }; break;           // speed_vec_x
    case 0x0bd2d15742ull: r = (UltLuaVal){ L2C_NUM, 0, raw_f(l->speed[1]) }; break;           // speed_vec_y
    case 0x059aeacc13ull: r = (UltLuaVal){ L2C_INT, 0, (u64)(s64)l->level }; break;           // level
    case 0x06f54de50full: r = (UltLuaVal){ L2C_INT, 0, (u64)(s64)l->height }; break;          // height
    case 0x0d7b1487d5ull: r = (UltLuaVal){ L2C_INT, 0, (u64)(s64)l->hitstop }; break;         // hitstop_frame
    case 0x04047e2314ull: r = (UltLuaVal){ L2C_HASH, 0, ult_dlog_attr(W(vm), E(vm)) }; break;  // attr (the hitbox's collision attr)
    case 0x06a2551c62ull: r = (UltLuaVal){ L2C_BOOL, 0, l->angle > 4.2F && l->angle < 5.2F }; break;   // meteor (an angle pointing down)
    case 0x08a6df7656ull: r = (UltLuaVal){ L2C_BOOL, 0, 0 }; break;                           // absolute
    case 0x0a96619c55ull: r = (UltLuaVal){ L2C_BOOL, 0, 0 }; break;                           // back_slash
    case 0x0fd9bfdbeeull: r = (UltLuaVal){ L2C_NUM, 0, raw_f(0.0F) }; break;                  // ground_normal_x (flat floors)
    case 0x0faeb8eb78ull: r = (UltLuaVal){ L2C_NUM, 0, raw_f(1.0F) }; break;                  // ground_normal_y
    case 0x121d1b49b2ull: r = (UltLuaVal){ L2C_BOOL, 0, l->air == 0 }; break;                 // prev_status_ground: the hit found it standing
    case 0x0a3f786bacull: r = (UltLuaVal){ L2C_INT, 0, 0 }; break;                            // stop_delay
    case 0x0ac3a7d97eull: r = (UltLuaVal){ L2C_NUM, 0, raw_f(l->damage) }; break;             // (unlabelled, 10 characters: the damage dealt; the ice's get_ice_frame argument, ult.trail.ice-freeze)
    case 0x0a620fe859ull: r = (UltLuaVal){ L2C_BOOL, 0, E(vm)->situation != SM_GROUND || l->speed[1] > 0.0F }; break;   // (unlabelled, 10 characters: the hit leaves the victim in the air: ICE's init)
    case 0x13d0085b5cull: {   // no_damage_fly_smoke (unlabelled; the name matches the hash): the hit's box was set so by AttackModule::set_no_damage_fly_smoke_all
        // (sub_damage_uniq_process_init raises STATUS_DAMAGE_FLAG_NO_SMOKE on it, as on a rush attribute, and the tumble then asks no SYS_FLYROLL_SMOKE / _AURA; claim
        // ult.hit.no-fly-smoke). Read off the attacker's box, which the init's read (in the hit's own tick) still finds: the log keeps no copy.
        bool no = false;
        if (l->attacker >= 0 && l->attacker < W(vm)->nentities && l->hitbox >= 0 && l->hitbox < SM_HITBOXES) {
            const Hitbox *hb = &W(vm)->entities[l->attacker].hit.hb[l->hitbox];
            no = hb->state != SM_HB_OFF && (hb->flags & ULT_HBF_NO_FLY_SMOKE);
        }
        r = (UltLuaVal){ L2C_BOOL, 0, no };
        break;
    }
    default:
        if (g_ult_lua_trace) fprintf(g_ult_lua_trace, "  damage_log_value(0x%llx): unknown key\n", (unsigned long long)key);
        break;
    }
    sv_ret(c, r);
    vm->x[0] = 1;
    return 0;
}
// ref: StopModule::is_damage(boma) / FighterStopModuleImpl::is_damage_stop(boma): the hit stop of a damage is running
static int n_stop_is_damage(UltVm *vm)
{
    NEED_ENT(vm);
    const UltExt *x = ult_cext(E(vm));
    vm->x[0] = x->stop_damage > 0 || x->elec_stop;
    return 0;
}
// ref: WorkModule::count_down_int(boma, id, min): the variable less one, not below min
static int n_w_count_down_int(UltVm *vm)
{
    NEED_ENT(vm);
    s32 v = 0;
    u32 id = (u32)vm->x[1];
    UltExt *x = ult_ext(E(vm));
    if (!ult_wk_get_int(x, id, &v)) return a64_fault(vm, "count_down_int id 0x%x", id);
    bool ran = false;
    if (v > (s32)vm->x[2]) v--, ult_wk_set_int(x, id, v), ran = true;
    // (a bool in x0: true on the call that takes the count to its minimum, not on the calls after it: the run turn-around's TURN_RUN reverses the facing once, at the count's end; mv_pivot_mario 540,
    //  claim ult.lua.count-down-once)
    vm->x[0] = ran && v <= (s32)vm->x[2];
    return 0;
}
// ref: FighterUtil::check_damage_speed_up(boma, reaction frames): whether the tumble's speed-up applies (at least damage_fly_speed_up_reaction_frame_min
// reaction frames; claim ult.hit.speed-up)
static int n_fu_check_damage_speed_up(UltVm *vm)
{
    NEED_ENT(vm);
    // (not a set-knockback hit's: Mario's up special, wkb 150; claim ult.hit.speed-up-fixed)
    vm->x[0] = vm->v[0].f[0] >= ult_bo(W(vm), E(vm), "damage_fly_speed_up_reaction_frame_min") && !ult_cext(E(vm))->dlog.kb_set && !ult_cext(E(vm))->dlog.autolink && !ult_cext(E(vm))->dlog.vecdir;   // (a pull hit, 366 / 367, has none: claim ult.hit.pull-no-speed-up)
    return 0;
}
// ref: TurnModule::is_extern(boma): a turn driven from outside; none
static int n_turn_is_extern(UltVm *vm) { vm->x[0] = 0; return 0; }

// ---- the dead / standby / rebirth statuses ----------------------------------------------------------------------------------------------------------

// The other fighters in the screen KO now (DEAD with IW_INT_DEAD_MODE DEADUP_FALL)
static s32 dead_up_fall_others(UltVm *vm)
{
    World *w = W(vm);
    s32 n = 0;
    for (s32 i = 0; w && i < w->nentities; i++) {
        Entity *o = &w->entities[i];
        if (o == E(vm) || o->kind != SM_KIND_FIGHTER || o->game != SM_GAME_ULTIMATE || ult_cext(o)->status != UST_DEAD) continue;
        s32 m = 0;
        if (ult_wk_get_int(ult_ext(o), 0x10000034u, &m) && m == 2) n++;
    }
    return n;
}
// ref: sv_information::dead_up_camera_hit_count() -> int in x0 (no lua_State: the lua wraps the C++ return): the fighters on the KO camera now, the others in the screen
// KO here. It answered 1 in x0 before, which took the init's distance-group branch of a second screen KO
static int n_sv_dead_up_hit_count(UltVm *vm)
{
    s32 n = dead_up_fall_others(vm);
    sv_ret(CX(vm), (UltLuaVal){ L2C_INT, 0, (u64)n });
    vm->x[0] = (u64)n;
    return 0;
}
// A KO through the top of the blast zone: the Dead status's init (sub_dead_uniq_process_init) draws between the plain blast, the star KO (DEADUP_STAR) and the screen
// KO (DEADUP_FALL): rand(100) + 1 <= the entry's camera-hit chance (16) takes the screen KO, else rand(100) + 1 <= its star chance (40) the star; a launch the C++
// marked IGNORE_DEADUP_PRODUCTION (FighterUtil::check_hit_dead_effect's prediction) and dead_up_type LOTTERY_RANDOM (0, the VS rule) end at the plain blast
// (claim ult.dead.up-modes).
static int sv_ret_int(UltVm *vm, s64 v)
{
    sv_ret(CX(vm), (UltLuaVal){ L2C_INT, 0, (u64)v });
    vm->x[0] = (u64)v;
    return 0;
}
static int sv_ret_bool(UltVm *vm, bool v)
{
    sv_ret(CX(vm), (UltLuaVal){ L2C_BOOL, 0, v ? 1u : 0u });
    vm->x[0] = v;
    return 0;
}
static int n_sv_false(UltVm *vm) { return sv_ret_bool(vm, false); }
static int n_sv_true(UltVm *vm) { return sv_ret_bool(vm, true); }
static int n_sv_int0(UltVm *vm) { return sv_ret_int(vm, 0); }
// ref: sv_information::dead_up_type() answers 0 (FIGHTER_DEAD_MODE_LOTTERY_RANDOM) in 13.0.2; sv_fighter_util::get_dead_up_camera_hit_prob / get_dead_up_star_fall_prob read the
// entry's info (+0x80 / +0x7C): 16 and 40 for both entries of the probe's VS match (the --rdump of the fighter manager's entries; claim ult.dead.up-modes)
static int n_sv_dead_up_type(UltVm *vm) { return sv_ret_int(vm, 0); }          // FIGHTER_DEAD_MODE_LOTTERY_RANDOM
static int n_sv_dead_up_camera_prob(UltVm *vm) { return sv_ret_int(vm, 16); }
static int n_sv_dead_up_star_prob(UltVm *vm) { return sv_ret_int(vm, 40); }
// ref: sv_fighter_util::get_dead_up_camera_hit_first_rand_offset_x(lua) -> FIGHTER_DEADUP_FALL_POS_LEFT / CENTER / RIGHT: the screen third the hip is in (the projected x over the
// screen's width, at 33 and 66 per cent), FIGHTER_DEADUP_FALL_POS_UNKNOWN (-1) when three fighters are in the screen KO already. The sim has no camera: the third of the camera
// range's width (presentation only: the screen KO's slot, -10 / 0 / +10 in the camera's space)
static int n_sv_dead_up_offset_x(UltVm *vm)
{
    World *w = W(vm);
    if (dead_up_fall_others(vm) >= 3 || !E(vm)) return sv_ret_int(vm, -1);
    const Stage *st = world_stage(w);
    Vec3 p = E(vm)->posture.pos;
    (void)ult_joint_world(w, E(vm), ult_hash40("hip"), &p);
    f32 u = st && st->camera.right > st->camera.left ? (p.x - st->camera.left) / (st->camera.right - st->camera.left) * 100.0F : 50.0F;
    return sv_ret_int(vm, u > 66.0F ? 2 : u > 33.0F ? 1 : 0);
}
// ref: sv_fighter_util::check_dead_mode_sub_fighter_after(lua, mode) -> mode: a sub fighter's (the Ice Climbers' partner) mode follows the leader's; the mode is kept
static int n_sv_dead_mode_after(UltVm *vm) { return sv_ret_int(vm, (s32)vm->x[1]); }

// The number of a damage_air_k motion (0 .. 2), -1 for another motion.
static int damage_air_idx(u64 kind)
{
    for (int k = 1; k <= 3; k++) {
        char nm[24];
        snprintf(nm, sizeof nm, "damage_air_%d", k);
        if (kind == ult_hash40(nm)) return k - 1;
    }
    return -1;
}
// The place of a damage motion name (damage_n_k, damage_lw_k, damage_hi_k) in the re-pick's cycle n -> lw -> hi, -1 for another motion.
static int damage_cycle_idx(u64 kind)
{
    static const char *const kName[3] = { "n", "lw", "hi" };
    for (int i = 0; i < 3; i++)
        for (int k = 1; k <= 3; k++) {
            char nm[24];
            snprintf(nm, sizeof nm, "damage_%s_%d", kName[i], k);
            if (kind == ult_hash40(nm)) return i;
        }
    // the tumble's three (damage_fly_n / _lw / _hi) re-pick the same way (getMotionKind in DamageFly: the hit's height + the draw + 1, modulo three; claim ult.hit.damage-motion-redraw)
    for (int i = 0; i < 3; i++) {
        char nm[24];
        snprintf(nm, sizeof nm, "damage_fly_%s", kName[i]);
        if (kind == ult_hash40(nm)) return i;
    }
    return -1;
}

// ref: sv_math::rand(hash, max) -> int in x0 (the C++ return value, which the lua wraps; the stack value is unused). The sim keeps no per-fighter random stream (the probe's rng_state is the
// game's): 1, except the damage motion's draw below
static int n_sv_rand(UltVm *vm)
{
    // the damage motion's re-pick when the fighter is hit while it plays a flinch (key 0x77a08c3fc, max 2): the next motion is the one after the current in the cycle n -> lw -> hi for a draw
    // of 1 and the one before it for 0 (n_1 -> lw_1 / hi_1, lw_1 -> hi_1 / n_1). The game's draws come from one of its nine RNG states (state1 in the traces, among four or five other draws
    // a tick) and vary (hits_jab_rapid: 0 eight times; sp_rockman_art 648 / 658: 1, 0), so a harness feeds the draw: oracle point dmg_motion gives the traced motion of this tick and the draw
    // is the one that produces it; live play keeps 1 (claim ult.hit.damage-motion-redraw)
    u64 key = vm->x[0] & 0xFFFFFFFFFFull;
    s32 draw = 1;
    // Mr. Game & Watch's Judge (SPECIAL_S init): the panel is the 'fighter' stream's next word % the number of candidates (the nine panels but the previous one, weights 1), and the nine
    // draws of the displayed shuffle (fn_82d0) follow; the eight panels of sp_gamewatch_judge (4, 8, 6, 8, 1, 6, 8, 4) are the first word of each ten-draw block mod 9 / 8 (claim
    // ult.gamewatch.judge-draw). Only there: the sim does not make the game's other draws of that stream (the hits' re-picks below), so it is exact only while nothing else drew.
    if (E(vm) && ult_cext(E(vm))->status == UST_SPECIAL_S && ult_char(W(vm), E(vm))->own_agent == ult_hash40("gamewatch")) {
        u32 word = 0, mx = (u32)vm->x[1];
        if (ult_game_rand(W(vm), vm->x[0], &word)) draw = mx > 0 ? (s32)(word % mx) : 0;
    }
    if (key == 0x77a08c3fcull && E(vm)) {
        u64 fed;
        const UltMotionDef *cur = ult_motion_def(W(vm), E(vm), ult_cext(E(vm))->motion);
        if (cur && oracle(W(vm), E(vm), "dmg_motion", &fed, sizeof fed)) {
            int ci = damage_cycle_idx(cur->kind), ni = damage_cycle_idx(fed);
            if (ci >= 0 && ni >= 0 && ni == (ci + 2) % 3) draw = 0;
            // the air flinch (damage_air_1 / _2 / _3) re-picks by the level: a draw of 1 gives the one before in the number (air_2 -> air_1), 0 the one after (air_2 -> air_3: Link's up smash on Fox
            // in DAMAGE_AIR, sp_link_nrm_usmash_dsmash 499; claim ult.hit.damage-motion-redraw)
            int ca = damage_air_idx(cur->kind), na = damage_air_idx(fed);
            if (ca >= 0 && na >= 0 && na == (ca + 1) % 3) draw = 0;
        }
    }
    // the top KO's lottery (sub_dead_uniq_process_init: rand(100) against the camera-hit chance, then against the star chance; claim ult.dead.up-modes): the match's gameplay
    // stream; a harness feeds the mode the trace shows (oracle point dead_mode: 0 the blast, 1 the star, 2 the screen KO), the first draw taking the screen KO and the second the star
    if (key == 0x77a08c3fcull && E(vm) && ult_cext(E(vm))->status == UST_DEAD && (u32)vm->x[1] == 100) {
        static const World *dw;
        static u32 dtick;
        static s32 dent, dn;
        s32 me = entity_index(W(vm), E(vm));
        if (dw != W(vm) || dtick != W(vm)->tick || dent != me) dw = W(vm), dtick = W(vm)->tick, dent = me, dn = 0;
        s32 mode;
        if (oracle(W(vm), E(vm), "dead_mode", &mode, sizeof mode))
            draw = dn == 0 ? (mode == 2 ? 0 : 99) : (mode == 1 ? 0 : 99);
        else
            draw = (s32)rng_gameplay(W(vm), me, "dead_up", 100);
        dn++;
    }
    sv_ret(CX(vm), (UltLuaVal){ L2C_INT, 0, 0 });
    vm->x[0] = (u64)draw;
    return 0;
}
// ref: sv_fighter_util::set_restart_pos_bezier_curve(lua, start xyz, target xyz, elapsed, total): the fighter's place on the platform's descent (claim
// ult.lua.rebirth: a cubic Bezier from the start to the target with inner control points at 0.69 and 0.95 of the way)
static int n_svf_restart_bezier(UltVm *vm)
{
    NEED_ENT(vm);
    f32 sx = vm->v[0].f[0], sy = vm->v[1].f[0], tx = vm->v[3].f[0], ty = vm->v[4].f[0];
    f32 el = (f32)(s32)vm->x[1], total = (f32)(s32)vm->x[2];
    f32 t = el / total, u = 1.0F - t;
    f32 b = 3.0F * t * u * u * 0.69F + 3.0F * t * t * u * 0.95F + t * t * t;
    E(vm)->posture.pos.x = sx + (tx - sx) * b;
    E(vm)->posture.pos.y = sy + (ty - sy) * b;
    return 0;
}
// ref: ModelModule::joint_global_position(boma, joint hash, Vector3f *out, bool): the joint's world position
static int n_model_joint_global_pos(UltVm *vm)
{
    NEED_ENT(vm);
    Vec3 p = E(vm)->posture.pos;
    ult_joint_world(W(vm), E(vm), vm->x[1] & 0xFFFFFFFFFFull, &p);
    f32 v[3] = { p.x, p.y, p.z };
    a64_wr(vm, vm->x[2], v, sizeof v);
    return 0;
}
static int n_zero(UltVm *vm) { vm->x[0] = 0; return 0; }
// ref: FighterSpecializer_Dolly::check_special_air_b(boma, lr) -> bool: Terry's air side special asks, for the side lr, whether no fighter stands inside param_special_s
// special_air_b_dead_range_x of it (the Burn Knuckle's row has 0: always true, so the back stick does not turn him at once; with the stick held back air_reverse_stick_back_frame ticks the main
// turns him); sp_dolly_air 547: facing stays. Claim ult.dolly.air-b-check
static int n_dolly_check_air_b(UltVm *vm)
{
    NEED_ENT(vm);
    World *w = W(vm);
    f32 lr = vm->v[0].f[0], range = ult_vl(w, E(vm), "param_special_s", "special_air_b_dead_range_x");
    vm->x[0] = 1;
    if (range <= 0.0F) return 0;
    for (int i = 0; i < w->nentities; i++) {
        const Entity *o = &w->entities[i];
        if (o == E(vm) || o->kind != SM_KIND_FIGHTER || o->game != SM_GAME_ULTIMATE) continue;
        f32 dx = (o->posture.pos.x - E(vm)->posture.pos.x) * lr;
        if (dx >= 0.0F && dx <= range) vm->x[0] = 0;
    }
    return 0;
}
// ref: FighterSpecializer_Ryu::check_special_air_s_command(boma) -> bool (main 0x10d4830, lifted): on the ground true; in the air true unless the fighter is within
// param_special_s special_air_s_command_dead_range_x x 10 of the blast zone on the side it faces (the left one for lr -1), where it is true only with an opponent (another team)
// ahead of it. Tatsumaki's air command out of 214 (sp_ryu_w47a_aircmd 585); claim ult.ryu.air-s-command
static int n_ryu_check_air_s_command(UltVm *vm)
{
    NEED_ENT(vm);
    World *w = W(vm);
    const Entity *me = E(vm);
    vm->x[0] = 1;
    if (me->situation != SM_AIR) return 0;
    const Stage *st = world_stage(w);
    if (!st) return 0;
    const f32 x = me->posture.pos.x, lr = (f32)me->posture.facing;
    const f32 ahead = lr == -1.0F ? x - st->blast.left : st->blast.right - x;
    if (ahead > ult_vl(w, me, "param_special_s", "special_air_s_command_dead_range_x") * 10.0F) return 0;
    vm->x[0] = 0;
    for (int i = 0; i < w->nentities; i++) {
        const Entity *o = &w->entities[i];
        if (o == me || o->kind != SM_KIND_FIGHTER || o->game != SM_GAME_ULTIMATE) continue;   // (teams are not modelled)
        if (lr == -1.0F ? o->posture.pos.x < x : o->posture.pos.x > x) vm->x[0] = 1;
    }
    return 0;
}
static int n_peach_lw_items(UltVm *vm)
{
    NEED_ENT(vm);
    ult_veg_pull(W(vm), E(vm));
    vm->x[0] = 0;
    return 0;
}
static int n_get_handi(UltVm *vm) { a64_retf(vm, 0.0F); return 0; }   // ref: FighterUtil::get_handi(entry id) -> f32 (the code reads s0)
// ref: FighterUtil::get_bury_effect_data(int kind, Hash40 name, f32 clatter, f32 start_clatter) -> f32 (main 13.0.2 0x696f40, lifted): effect.prc's bury_effect_data (kind 0) or
// bury_effect2_data (1), the row by the mash-out time left in percent (clatter / start x 100): row 2 at or under its frame_ratio (40), else row 1 at or under its (70), else row 0;
// name frame_ratio / effect_interval / effect_scale / shake_scale, 0 for another. The buried fighter's status code (sub_update_bury_effect) asks its smokes, their sizes and the
// pitin sound by it; it read 0 here, so both smokes and the sound came every frame at size 0 (fx sweep 2026-12-09). Claim ult.vfx.bury-effect-data.
static int n_bury_effect_data(UltVm *vm)
{
    NEED_ENT(vm);
    const u32 kind = (u32)vm->x[0];
    const u64 name = vm->x[1] & 0xFFFFFFFFFFull;
    const f32 ratio = vm->v[0].f[0] / vm->v[1].f[0] * 100.0F;
    const UltChar *c = ult_char(W(vm), E(vm));
    f32 r = 0.0F;
    if (kind <= 1 && c) {
        const f32 (*t)[4] = c->bury_fx[kind];
        const u32 row = ratio <= t[2][0] ? 2 : ratio <= t[1][0] ? 1 : 0;
        if (name == ult_hash40("frame_ratio")) r = t[row][0];
        else if (name == ult_hash40("effect_interval")) r = t[row][1];
        else if (name == ult_hash40("effect_scale")) r = t[row][2];
        else if (name == ult_hash40("shake_scale")) r = t[row][3];
    }
    a64_retf(vm, r);
    return 0;
}

// ref: FighterSpecializer_Pickel::check_material_special_s_generate_trolley / check_material_special_lw_generate_bomb / is_find_table (boma) -> bool, get_material_num(boma, kind) -> int
// ref: FighterSpecializer_Pickel::check_material_special_hi_generate_fireworks: the up special may light its rocket (the hand port's glide always does; claim ult.pickel.lua-queries)
static int n_pk_fireworks(UltVm *vm) { NEED_ENT(vm); vm->x[0] = 1; return 0; }
// ref: FighterSpecializer_Pickel::sub_material_num(boma, kind, n) (main 0xf0dc70): the material spent (the elytra's landing, the cart, the anvil); is_have_tool(const boma): a tool in the hand (claim ult.pickel.lua-queries)
static int n_pk_sub_material(UltVm *vm) { NEED_ENT(vm); if (ult_pickel_is(W(vm), E(vm))) pk_sub_material(E(vm), (s32)vm->x[1], (s32)vm->x[2]); return 0; }
static int n_pk_have_tool(UltVm *vm) { NEED_ENT(vm); vm->x[0] = ult_pickel_is(W(vm), E(vm)) && ult_pickel_tool_held(E(vm)); return 0; }
static int n_pk_can_ride(UltVm *vm) { NEED_ENT(vm); vm->x[0] = ult_pickel_is(W(vm), E(vm)) && ult_pickel_can_ride(W(vm), E(vm)); return 0; }
static int n_pk_can_tnt(UltVm *vm) { NEED_ENT(vm); vm->x[0] = ult_pickel_is(W(vm), E(vm)) && ult_pickel_can_tnt(W(vm), E(vm)); return 0; }
static int n_pk_find_table(UltVm *vm) { NEED_ENT(vm); vm->x[0] = ult_pickel_is(W(vm), E(vm)) && ult_pickel_find_table(W(vm), E(vm)); return 0; }
static int n_pk_generate_num(UltVm *vm) { NEED_ENT(vm); vm->x[0] = (u64)(u32)ult_pickel_generate_num(W(vm), E(vm), (s32)vm->x[1]); return 0; }
static int n_pk_tool_dur(UltVm *vm) { NEED_ENT(vm); a64_retf(vm, ult_pickel_tool_dur(E(vm), (s32)vm->x[1])); return 0; }
static int n_pk_tool_mat(UltVm *vm) { NEED_ENT(vm); vm->x[0] = (u64)(u32)ult_pickel_tool_mat(E(vm), (s32)vm->x[1]); return 0; }
static int n_pk_init_dur(UltVm *vm) { NEED_ENT(vm); a64_retf(vm, ult_pickel_init_dur(W(vm), E(vm), (s32)vm->x[0], (s32)vm->x[1])); return 0; }
static int n_pk_material_num(UltVm *vm) { NEED_ENT(vm); vm->x[0] = (u64)(u32)ult_pickel_material_num(E(vm), (s32)vm->x[1]); return 0; }
// FIGHTER_LUCAS_LINK_NO_PK_THUNDER = FIGHTER_NESS_LINK_NO_PK_THUNDER: the fighter is the child of its flying PK Thunder head; SPECIAL_HI_HOLD's loop (lua2cpp_lucas fn_1b220) tests the
// head's place (get_parent_pos) against a box round the fighter for PK Thunder 2 (claim ult.lucas.thunder2-link)
#define PK_THUNDER_LINK 0xC
static Entity *pk_thunder_link(UltVm *vm)
{
    const char *nm = ult_char(W(vm), E(vm))->base.name;
    if (strcmp(nm, "lucas") && strcmp(nm, "ness")) return NULL;
    return ult_article_pkthunder_link(W(vm), E(vm));
}
// ref: LinkModule::is_link(boma, link no): a link of that number is up. Steve's minecart is link 0x1c (the cart made and not gone: claim ult.pickel.cart-link); the rest are none
// The fighter in TRAIL_REBOUND is linked to the Sora that sent it there (LINK_NO_TRAIL_REBOUND; status_TrailRebound's main links it to IW_INT_TRAIL_REBOUND_OBJECT_ID and its
// loop leaves for WAIT / FALL once the link is gone): taken as held while that Sora is in play (claim ult.trail.counter; the game's unlink by the parent is not read)
static bool trail_rebound_link(UltVm *vm)
{
    bool ok, ok2;
    const u32 ln = ult_lua_cval("FIGHTER_LINK_NO_TRAIL_REBOUND", &ok), st = ult_lua_cval("FIGHTER_STATUS_KIND_TRAIL_REBOUND", &ok2);
    if (!ok || !ok2 || (u32)vm->x[1] != ln || ult_cext(E(vm))->status != (s32)st) return false;
    s32 id = 0;
    if (!ult_wk_get_int(ult_cext(E(vm)), ult_lua_cval("FIGHTER_INSTANCE_WORK_ID_INT_TRAIL_REBOUND_OBJECT_ID", &ok), &id) || !ok) return false;
    const s32 i = (s32)((u32)id - 0x50000001u);
    return i >= 0 && i < W(vm)->nentities && W(vm)->entities[i].kind == SM_KIND_FIGHTER && W(vm)->entities[i].game == SM_GAME_ULTIMATE;
}
// ref: LinkModule::link(boma, link_no, object_id) -> bool: TRAIL_REBOUND's link to Sora holds (trail_rebound_link); the other links are not modelled (the thrown star's article)
static int n_link_link(UltVm *vm)
{
    NEED_ENT(vm);
    bool ok;
    const u32 ln = ult_lua_cval("FIGHTER_LINK_NO_TRAIL_REBOUND", &ok);
    if (ok && (u32)vm->x[1] == ln) vm->x[0] = 1;   // (the others keep the old no-op's register, as before)
    return 0;
}

static int n_link_is_link(UltVm *vm)
{
    NEED_ENT(vm);
    if (trail_rebound_link(vm)) { vm->x[0] = 1; return 0; }
    vm->x[0] = vm->x[1] == 0x1c && ult_pickel_is(W(vm), E(vm)) && pk_cart_of(W(vm), E(vm)) != NULL;
    if (vm->x[1] == 3 && ult_tread_linked(W(vm), E(vm))) vm->x[0] = 1;   // (LINK_NO_CONSTRAINT: the tread jump rides the stomped fighter; ult_tread.c)
    bool ok;
    u32 partner = ult_lua_cval("FIGHTER_POPO_LINK_NO_PARTNER", &ok);   // (the Ice Climbers are linked to each other while both are in play: claim ult.nana.link)
    if (ok && (u32)vm->x[1] == partner) vm->x[0] = ult_nana_partner(W(vm), E(vm)) != NULL;
    { const UltExt *xv = ult_cext(E(vm)); if (vm->x[1] == 0 && xv->captured && xv->captured_by >= 0 && ((xv->status >= 0x171 && xv->status <= 0x173) || (xv->status >= 0x176 && xv->status <= 0x17C))) vm->x[0] = 1; }   // (Ridley's victims, CATCHED / DRAGGED / STABBED_RIDLEY: ult.ridley.rush)
    { Vec2 sp, sv; if (vm->x[1] == 0 && ult_cext(E(vm))->catch_clatter <= 0.0F && ult_kirby_star(W(vm), E(vm), 0, &sp, &sv)) vm->x[0] = 1; }   // (LINK_NO_CAPTURE in the thrown star's last tick and its exit, once the clatter ran out: the fighter is still linked to the star, ult.kirby.star-flight)
    if (vm->x[1] == PK_THUNDER_LINK && pk_thunder_link(vm)) vm->x[0] = 1;   // (Lucas / Ness: linked to the flying PK Thunder head, claim ult.lucas.thunder2-link)
    if (vm->x[1] == 7 && ult_kamui_pierce_linked(W(vm), E(vm))) vm->x[0] = 1;   // (FIGHTER_LINK_NO_KAMUI_PIERCE: pinned on Corrin's lance, claim ult.kamui.pierce)
    return 0;
}

static int ret_vec3(UltVm *vm, Vec3 p);
// The object linked as parent through link `x1`: Steve's minecart (link 0x1c), or the other Ice Climber (FIGHTER_POPO_LINK_NO_PARTNER; claim ult.nana.link)
static Entity *link_parent(UltVm *vm)
{
    bool ok;
    u32 partner = ult_lua_cval("FIGHTER_POPO_LINK_NO_PARTNER", &ok);
    if (ok && (u32)vm->x[1] == partner) return ult_nana_partner(W(vm), E(vm));
    {   // LINK_NO_CAPTURE: the fighter that holds this one (a special catch's victim reads its holder: CatchedGanon's facing, DemonDived's motion; wave 23a)
        const UltExt *x = ult_cext(E(vm));
        if ((u32)vm->x[1] == 0 && x->captured && x->captured_by >= 0 && x->captured_by < W(vm)->nentities) return &W(vm)->entities[x->captured_by];
    }
    return ult_pickel_is(W(vm), E(vm)) && vm->x[1] == 0x1c ? pk_cart_of(W(vm), E(vm)) : NULL;
}
// ref: LinkModule::get_parent_id(boma, link no, bool) -> the battle object id of the linked parent (the cart); BATTLE_OBJECT_ID_INVALID none
static int n_link_parent_id(UltVm *vm)
{
    NEED_ENT(vm);
    Entity *cart = link_parent(vm);
    vm->x[0] = cart ? LUA_OBJID(cart - W(vm)->entities) : 0x50000000u;
    return 0;
}
// ref: LinkModule::get_parent_lr(boma, link no) -> f32: the linked parent's facing (the cart's)
void ult_special_victim_arrived(World *w, Entity *v);
// ref: LinkModule::send_event_parents_struct(boma, link, event): the only sender in the traces is the swallowed fighter's arrival
static int n_link_send_event_parents(UltVm *vm)
{
    NEED_ENT(vm);
    ult_special_victim_arrived(W(vm), E(vm));
    return 0;
}
// ref: LinkModule::send_event_nodes_struct(boma, link, event, ?): an event to the fighters linked on the node. The only sender the traces show is Kirby's spit (LinkEventStarShot, kind 0xeb91bf7e2):
// the held fighter leaves as a star (SWALLOWED_THROWN_STAR, sp_kirby_copy_mario 433). Claim ult.kirby.star-spit
void ult_special_star_shot(World *w, Entity *kirby);
void ult_ridley_rush_event(World *w, Entity *ridley);
bool ult_brave_link_event(World *w, Entity *owner, u64 kind);
static u64 g_brave_event_obj;   // Hero's Kazap: the event object the bolts answered (LinkEvent::store_l2c_table hands the answer back), 0 none
static bool g_brave_event_reached;
static int n_link_send_event_nodes(UltVm *vm)
{
    NEED_ENT(vm);
    const UltExt *x = ult_cext(E(vm));
    if (vm->x[2] && !strcmp(ult_char(W(vm), E(vm))->base.name, "brave")) {   // (Kazap asks its bolts, then takes them away: ult_ft_brave_art_spell.inc ult_brave_link_event, claim ult.brave.lightning-reach)
        const u64 k = a64_rd64(vm, vm->x[2] + 8);
        if (k == 0x170f3942d7ull || k == 0x1e72e7f68eull) {
            g_brave_event_reached = ult_brave_link_event(W(vm), E(vm), k);
            g_brave_event_obj = vm->x[2];
            return 0;
        }
    }
    if (vm->x[2]) ult_demon_link_event(W(vm), E(vm), a64_rd64(vm, vm->x[2] + 8), a64_rd64(vm, vm->x[2] + 16));   // (Kazuya's hold: the held fighter's motion, the throw; 55g)
    if (vm->x[2]) { extern void ult_diddy_cling_event(World * w, Entity * e, u64 kind, u64 motion); ult_diddy_cling_event(W(vm), E(vm), a64_rd64(vm, vm->x[2] + 8), a64_rd64(vm, vm->x[2] + 16)); }   // (Monkey Flip's scratch and kick, claim ult.diddy.cling-attack)
    ult_ridley_rush_event(W(vm), E(vm));   // (Space Pirate Rush's catch loop tells the victim to go on: ult.ridley.rush)
    ult_yoshi_swallow_event(W(vm), E(vm));
    { extern void ult_lucario_palm_throw(World * w, Entity * e); ult_lucario_palm_throw(W(vm), E(vm)); }   // (Force Palm's throw event, claim ult.lucario.palm-catch)
    ult_shizue_rod_event(W(vm), E(vm));   // (Isabelle's Fishing Rod: the Shoot / Reel / End events, ult_ft_shizue_art_rod.inc)
    ult_yoshi_spit_event(W(vm), E(vm));   // (Yoshi's SWALLOW flag: the held fighter hangs from the tongue, ult_ft_yoshi.c)
    (void)x;   // (the star leaves after the throw's damage, ult_damage.c throw_hit: Kirby's SPECIAL_N_DRINK 497 / SPECIAL_N_SPIT 498)
    return 0;
}
// ref: LinkModule::send_event_nodes(boma, link, event hash, ?): the hash-named event to the fighters linked on the node. "shoulder" (Donkey Kong's SHOULDER_START init) sends the fighter he
// holds to SHOULDERED_DONKEY_START (claim ult.dk.cargo)
static int n_link_send_event_nodes_hash(UltVm *vm)
{
    NEED_ENT(vm);
    if ((vm->x[2] & 0xFFFFFFFFFFull) == 0x8af9b3d1dull) ult_special_shoulder(W(vm), E(vm));
    ult_master_axe_event(W(vm), E(vm), vm->x[2] & 0xFFFFFFFFFFull);   // (Byleth's landing statuses tell the axe, ult_article_scripted.inc)
    // Incineroar's Alolan Whip (SPECIAL_S_THROW's main, the tick THROW_ROPE is raised): the held fighter's THROWN event and the rope's throw event (claim ult.gaogaen.rope-flow)
    if ((vm->x[2] & 0xFFFFFFFFFFull) == 0x13b7318a5aull) ult_gaogaen_whip_event(W(vm), E(vm), 0);
    if ((vm->x[2] & 0xFFFFFFFFFFull) == 0x2a5eaa0cb9ull) ult_gaogaen_whip_event(W(vm), E(vm), 1);
    if ((vm->x[2] & 0xFFFFFFFFFFull) == 0x1e452658eaull) ult_shizue_rod_event(W(vm), E(vm));
    if ((vm->x[2] & 0xFFFFFFFFFFull) == 0x22580944b4ull) {   // the climbers' CLIFF_WAIT, nana_delay frames in, after the Belay's pull up (IW_FLAG_SPECIAL_HI_CLIFF_CATCH): the partner still
        // pulling (SPECIAL_HI_CLIFF_PULL_PARTNER) goes to her CLIFF_WAIT (sp_popo_belay_cliff_hi 401: Popo's CLIFF_WAIT from 395; claim ult.popo.belay-cliff)
        Entity *o = ult_nana_partner(W(vm), E(vm));
        bool ok;
        u32 fid = ult_lua_cval("FIGHTER_POPO_INSTANCE_WORK_ID_FLAG_SPECIAL_HI_CLIFF_CATCH", &ok);
        if (ok) (void)ult_wk_set_flag(ult_ext(E(vm)), fid, false);
        if (o && ult_cext(o)->status == 488) ult_ext(o)->next_status = UST_CLIFF_WAIT;
    }
    if ((vm->x[2] & 0xFFFFFFFFFFull) == 0x273692b070ull) ult_blade_recall(W(vm), E(vm));   // (Mega Man's neutral special with a Metal Blade out: the blade goes, ult_article.c)
    if ((vm->x[2] & 0xFFFFFFFFFFull) == 0x15f8f946a4ull) ult_ridley_stab_release(W(vm), E(vm));   // (Skewer's THROW_FINISH: the impaled fighter to STABBED_DAMAGE, ult_catch_special.c)   // (weapon_shizue_fishingrod_throw, SPECIAL_S_THROW's init: the rod's THROW; ult_ft_shizue_art_rod.inc)
    return 0;
}
// ref: LinkModule::get_parent_battle_object_kind(boma, link no) -> int: the kind of the linked parent (FIGHTER_KIND_<name> for a fighter; the Whip's FAILURE init asks of its holder)
static int n_link_parent_bo_kind(UltVm *vm)
{
    NEED_ENT(vm);
    Entity *p = link_parent(vm);
    char nm[64] = "FIGHTER_KIND_";
    bool ok = false;
    u32 v = 0;
    if (p && p->kind == SM_KIND_FIGHTER && p->game == SM_GAME_ULTIMATE) {
        size_t n = strlen(nm);
        for (const char *c = ult_char(W(vm), p)->base.name; *c && n + 1 < sizeof nm; c++) nm[n++] = (char)((*c >= 'a' && *c <= 'z') ? *c - 32 : *c);
        nm[n] = 0;
        v = ult_lua_cval(nm, &ok);
    }
    vm->x[0] = ok ? v : 0xFFFFFFFFu;
    return 0;
}
// ref: CaptureModule::is_capture(boma): this fighter holds another (the Whip's end statuses ask: SPECIAL_S_FAILURE / _SHOULDER / _LARIAT end)
static int n_gaogaen_is_capture(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = ult_cext(E(vm))->catch_target >= 0;
    return 0;
}
// ref: FighterSpecializer_Gaogaen::generate_rope(fighter module accessor): the Whip's rope behind the holder (ult_ft_gaogaen_art.inc)
static int n_gaogaen_generate_rope(UltVm *vm)
{
    NEED_ENT(vm);
    ult_gaogaen_rope_generate(W(vm), E(vm));
    return 0;
}
// ref: LinkModule::set_constraint_rot_offset_y(boma, degrees): the held fighter's Rot joint is turned about the node's y by it (SHOULDERED_DONKEY: 90 x lr once Donkey Kong has turned round with
// him on the shoulder). Kept in the held fighter's throw_joint.x, which only a holder uses (claim ult.dk.cargo-turn)
static int n_link_rot_offset_y(UltVm *vm)
{
    NEED_ENT(vm);
    ult_ext(E(vm))->throw_joint.x = a64_f(vm, 0);
    ult_thrown_place(W(vm), E(vm));   // (the place hangs from the turned joint in this record already)
    return 0;
}
// ref: AttackModule::set_power_mul_status(boma, f32): the status's attack power (the damage and the knockback's damage term). Luigi's Green Missile sets it from the charge when its ram hits:
// (attack_power + (attack_power_charge - attack_power) x min(charge, charge_frame) / charge_frame) / 10 (sp_luigi_missile_series: 0.95, 0.823; _full 1.963; claim ult.luigi.missile-power). The other
// fighters' calls stay out: their powers are the engine's own (ult_game.c status change). Pyra's Flame Nova and Mythra's Lucent Star set 1 + (charge / charge_frame) x (power_up - 1) as it is released (sp_elight_w42a_chargehit 383: 2.52 x 1.949 = 4.912; claim ult.elight.charge-power)
static int n_attack_power_mul_status(UltVm *vm)
{
    NEED_ENT(vm);
    if (!strcmp(ult_char(W(vm), E(vm))->base.name, "luigi") || !strcmp(ult_char(W(vm), E(vm))->base.name, "dolly") || !strcmp(ult_char(W(vm), E(vm))->base.name, "elight") || !strcmp(ult_char(W(vm), E(vm))->base.name, "eflame") || !strcmp(ult_char(W(vm), E(vm))->base.name, "koopajr") || (!strcmp(ult_char(W(vm), E(vm))->base.name, "master") && ult_cext(E(vm))->status == 491)) ult_ext(E(vm))->power_mul = a64_f(vm, 0);   // (Terry's command specials: param command_power_mul on top of the script's own command numbers, sp_dolly_cmd 452: 1.05 x 1.2 x 1.2; claim ult.dolly.command-power; Bowser Jr.'s Clown Kart Dash and spin turn: the speed's multiplier, claim ult.koopajr.kart-damage)
    return 0;
}
// ref: AttackModule::set_power_mul(boma, f32): the attack power of the current status. Only Pac-Man's Pac-Jump loop is read (attack_mul ^ the bounces after a trampoline: 1.2 on the first bounce,
// sp_pacman_uphit 394 hits Fox for 6.3 x 1.2 = 7.56; claim ult.pacman.hi-attack-scale); the others' calls stay out like set_power_mul_status's
static int n_attack_power_mul(UltVm *vm)
{
    NEED_ENT(vm);
    if (!strcmp(ult_char(W(vm), E(vm))->base.name, "pacman")) ult_ext(E(vm))->power_mul = a64_f(vm, 0);
    return 0;
}
// ref: FighterSpecializer_Rockman::set_leafshield(module accessor, bool): FIGHTER_ROCKMAN_INSTANCE_WORK_ID_FLAG_SPECIAL_LW_LEAFSHIELD (0x200000E0) on / off (SPECIAL_LW_SHOOT's
// main calls it; the shield's own generate raises it, ult_ft_rockman_art_leafshield.inc; claim ult.rockman.leafshield-fly)
static int n_rockman_set_leafshield(UltVm *vm)
{
    NEED_ENT(vm);
    (void)ult_wk_set_flag(ult_ext(E(vm)), 0x200000E0u, (vm->x[1] & 1) != 0);
    return 0;
}
// ref: FighterSpecializer_Lucario::set_mach_validity(module accessor, bool) (main+0xC5C630): WorkModule::set_flag(on,
// FIGHTER_LUCARIO_INSTANCE_WORK_ID_FLAG_MACH_VALIDITY 0x200000E2) and nothing else (Extreme Speed's init and end)
static int n_lucario_set_mach_validity(UltVm *vm)
{
    NEED_ENT(vm);
    (void)ult_wk_set_flag(ult_ext(E(vm)), 0x200000E2u, (vm->x[1] & 1) != 0);
    return 0;
}
// ref: FighterSpecializer_Donkey::apply_lift_param(module accessor, bool): IW_FLAG 0x20000058 (the lift) on / off, then a kinetic module call that is not read (claim ult.dk.cargo-walk)
static int n_donkey_apply_lift_param(UltVm *vm)
{
    NEED_ENT(vm);
    (void)ult_wk_set_flag(ult_ext(E(vm)), 0x20000058u, (vm->x[1] & 1) != 0);
    return 0;
}
// ref: CaptureModule::motion_offset / motion_offset_lw(boma) -> int: the capturer's motion offset index (0: the plain capture motion), is_motion_hi_lw(boma) -> bool: the capture motion has a high and a low
// form (Yoshi's tongue pulls Fox in capture_pulled_hi or _lw by the height, wave 28a, claim ult.yoshi.egg-lay)
static int n_capture_zero(UltVm *vm) { a64_ret(vm, 0); return 0; }
// ref: FighterUtil::get_just_shield_se(kind) -> Hash40: the parry's sound, which GuardDamage's init plays (se_common_justshield for Fox in the game's log of shield_parry_act 391;
// the same label for every fighter is assumed: claim ult.guard.parry)
static int n_just_shield_se(UltVm *vm) { a64_ret(vm, ult_hash40("se_common_justshield")); return 0; }
static int n_capture_hi_lw(UltVm *vm) { a64_ret(vm, 1); return 0; }
// CaptureModule::motion(boma, Hash40 kind, int offset) / motion_lw -> Hash40: the capture motion of the victim, the high and the low form (kind "capture_pulled": capture_pulled_hi / _lw)
static int n_capture_motion(UltVm *vm) { u64 k = vm->x[1] & 0xFFFFFFFFFFull; a64_ret(vm, k == ult_h40("capture_pulled") ? ult_h40("capture_pulled_hi") : k); return 0; }
static int n_capture_motion_lw(UltVm *vm) { u64 k = vm->x[1] & 0xFFFFFFFFFFull; a64_ret(vm, k == ult_h40("capture_pulled") ? ult_h40("capture_pulled_lw") : k); return 0; }
// CaptureModule::catch_node_pos_y(boma) -> f32: the capturer's catch node (the tongue's tip, the `throw` joint) height; getMotionKind picks the high form when it is over the victim's chest
static int n_capture_node_y(UltVm *vm)
{
    NEED_ENT(vm);
    const UltExt *x = ult_cext(E(vm));
    f32 y = E(vm)->posture.pos.y;
    if (x->captured_by >= 0 && x->captured_by < W(vm)->nentities) {
        Vec3 c = W(vm)->entities[x->captured_by].posture.pos;
        if (ult_joint_world(W(vm), &W(vm)->entities[x->captured_by], ult_h40("throw"), &c)) y = c.y;
        if (x->status == 394) (void)ult_rod_catch_node_y(W(vm), &W(vm)->entities[x->captured_by], &y);   // (the Fishing Rod's catch node is its hook: the high form in all ten recordings; ult_ft_shizue_art_rod_hook.inc)
    }
    a64_retf(vm, y);
    return 0;
}
// ref: CaptureModule::update_pos_thrown(boma): the thrown fighter follows its thrower's model constraint (the engine's thrown place)
static int n_capture_update_pos_thrown(UltVm *vm)
{
    NEED_ENT(vm);
    ult_thrown_place(W(vm), E(vm));
    return 0;
}
// ref: LinkModule::get_parent_model_joint_global_position(boma, link, joint, bool) -> Vector3f: a joint of the linked parent in the world (the swallowed fighter reads the mouth joint's place, claim ult.dedede.swallow)
static int n_link_parent_joint_pos(UltVm *vm)
{
    NEED_ENT(vm);
    Entity *p = link_parent(vm);
    Vec3 out = p ? p->posture.pos : E(vm)->posture.pos;
    if (p) (void)ult_joint_world(W(vm), p, vm->x[2] & 0xFFFFFFFFFFull, &out);
    vm->v[0].d[0] = vm->v[0].d[1] = 0;   // (a Vector3f by value: three lanes of q0, which the code stores to the stack and reads lane by lane)
    vm->v[0].f[0] = out.x;
    vm->v[0].f[1] = out.y;
    vm->v[0].f[2] = out.z;
    return 0;
}
// ref: LinkModule::get_parent_scale(boma, link) -> f32: the parent's model scale
static int n_link_parent_scale(UltVm *vm)
{
    NEED_ENT(vm);
    Entity *p = link_parent(vm);
    f32 sc = p && p->kind == SM_KIND_FIGHTER ? ult_fp(W(vm), p, "scale") : 1.0F;
    if (p && p->kind == SM_KIND_FIGHTER && ult_cext(E(vm))->status >= 0xE6 && ult_cext(E(vm))->status <= 0xEA && !strcmp(ult_char(W(vm), p)->base.name, "kirby")) sc = 1.0F;   // (Kirby's PostureModule::scale is 1.0 while his "scale" param is 0.96: see n_p_scale)
    a64_retf(vm, sc);
    return 0;
}
static int n_link_parent_lr(UltVm *vm)
{
    NEED_ENT(vm);
    Entity *cart = link_parent(vm);
    a64_retf(vm, (f32)(cart ? cart->posture.facing : E(vm)->posture.facing));
    return 0;
}
// ref: LinkModule::get_parent_pos(boma, link no) -> Vector3f const*: the position of the object this one is linked to as child: Steve's minecart for link 0x1c
static int n_link_parent_pos(UltVm *vm)
{
    NEED_ENT(vm);
    Vec2 sp, sv;
    if (ult_kirby_star(W(vm), E(vm), 0, &sp, &sv)) return ret_vec3(vm, v3(sp.x, sp.y, 0.0F));   // (the thrown star's parent is the star article)
    if (vm->x[1] == PK_THUNDER_LINK) { Entity *h = pk_thunder_link(vm); if (h) return ret_vec3(vm, h->posture.pos); }   // (the PK Thunder head's place)
    Entity *cart = link_parent(vm);
    {   // the Whip's THROWN fighter starts where it hung, on its holder's floor (SWING_GAOGAEN_THROWN's init; sp_gaogaen_whip_rope 389: x -29.366 the same, y 0.01026 the holder's; claim ult.gaogaen.rope-flow)
        const UltExt *xv = ult_cext(E(vm));
        if (cart && xv->status >= 0x176 && xv->status <= 0x17C) return ret_vec3(vm, v3(E(vm)->posture.pos.x, cart->posture.pos.y, E(vm)->posture.pos.z));
    }
    return ret_vec3(vm, cart ? cart->posture.pos : E(vm)->posture.pos);
}
// ref: LinkModule::get_parent_sum_speed(boma, link, bool) -> Vector2f: the linked parent's speed (the thrown star's, ult_kirby_star)
static int n_link_parent_sum_speed(UltVm *vm)
{
    NEED_ENT(vm);
    Vec2 sp, sv;
    if (!ult_kirby_star(W(vm), E(vm), 0, &sp, &sv)) sv = (Vec2){ 0.0F, 0.0F };
    vm->v[0].f[0] = sv.x;
    vm->v[0].f[1] = sv.y;
    vm->v[1].f[0] = sv.y;
    return 0;
}
// ref: LinkModule::get_parent_situation_kind(boma, link no) -> SituationKind: the situation of the object linked as parent (the partner: ground 0, air 2)
static int n_link_parent_situation(UltVm *vm)
{
    NEED_ENT(vm);
    Entity *o = link_parent(vm);
    vm->x[0] = o ? (o->situation == SM_GROUND ? 0u : o->situation == SM_LEDGE ? 1u : 2u) : 2u;
    return 0;
}

// ref: LinkModule::get_parent_status_kind(boma, link no) -> int: the status of the object linked as parent (the held fighter reads its holder's: DraggedRidley follows SPECIAL_S_DRAG / _CLIFF; claim ult.ridley.rush)
static int n_link_parent_status_kind(UltVm *vm)
{
    NEED_ENT(vm);
    Entity *o = link_parent(vm);
    vm->x[0] = o && o->game == SM_GAME_ULTIMATE ? (u32)ult_cext(o)->status : 0xFFFFFFFFu;
    return 0;
}

// ---- the damage family's (phase 4) ------------------------------------------------------------------------------------------

// ref: lib::L2CAgent::math_ceil(L2CValue const&) -> L2CValue: the number rounded up (no libm: the cut and a step)
static int n_math_ceil(UltVm *vm)
{
    f32 x = as_num(rdv(vm, vm->x[0]));
    f32 t = (f32)(s64)x;
    wrv(vm, vm->x[8], L2C_NUM, raw_f(t < x ? t + 1.0F : t));
    return 0;
}

// ref: FighterMotionModuleImpl::start_damage_stop_interpolation(boma, f32 frames): the damage stop shows the old pose blended into the new
// motion over that many frames, counted through the stop (the pose was captured by the change_motion before it)
static int n_fm_start_damage_stop_intp(UltVm *vm)
{
    NEED_ENT(vm);
    UltExt *x = ult_ext(E(vm));
    f32 arg = vm->v[0].f[0];
    if (x->blend_ease & 2) {   // (the change_motion before restarted the motion it was in: no interpolation, claim ult.hit.damage-intp-same-motion)
        x->blend_left = x->blend_total = 0.0F;
        x->blend_ease = 0;
        return 0;
    }
    // ref: FighterStatusDamage::set_delay_motion_interpolation (lua2cpp_common) calls this with f = max(hit stop frames x 0.15, 1) when f < the stop; the native keeps int(f) and unpauses the
    // interpolation (claim ult.hit.damage-intp-delay). The blend itself is the param's steps, damage_stop_motion_intp_frame (3) on the ground and damage_air_stop_motion_intp_frame (6) in the air,
    // one a tick from the tick after the hit, delayed int(f) - 1 ticks (hits_jab_chain 382 / 398 / 412, sp_chrom_nrm_smash 383, 47c). A tumble out of a ground hit starts one frame later
    // (claim ult.hit.damage-intp-frames)
    bool air = E(vm)->situation != SM_GROUND;
    f32 n = ult_cp(W(vm), E(vm), air ? "damage_air_stop_motion_intp_frame" : "damage_stop_motion_intp_frame");
    f32 d = (f32)(s32)arg - 1.0F;
    x->blend_total = n;
    x->blend_left = n + (d > 0.0F ? d : 0.0F);
    x->blend_ease = 1;
    if (g_ult_lua_trace) fprintf(g_ult_lua_trace, "  start_damage_stop_interpolation(%g -> %g)\n", (double)arg, (double)n);
    return 0;
}

// ref: WorkModule::get_param_int64(boma, group, name): a 64-bit param (a hash40 or a long)
static int n_w_get_param_int64(UltVm *vm)
{
    NEED_ENT(vm);
    if (g_ult_lua_trace) fprintf(g_ult_lua_trace, "  get_param_int64(0x%llx, 0x%llx)\n", (unsigned long long)vm->x[1], (unsigned long long)vm->x[2]);
    // fighter_param's demon_fist_down_motion_kind is a hash40 (Fox's: damage_hi_1) and the table keeps floats only: the victim of Kazuya's Demon Flip plays damage_hi_1 (claim ult.demon.flip-hit; sp_demon_shit 356)
    if (vm->x[1] == ult_hash40("demon_fist_down_motion_kind")) { vm->x[0] = ult_hash40("damage_hi_1"); return 0; }
    // (and trail_special_lw_rebound_ground / _air, TRAIL_REBOUND's second-layer motion: Fox's rebound, sp_trail_counter 354; claim ult.trail.counter)
    if (!vm->x[2] && E(vm)->game == SM_GAME_ULTIMATE && (vm->x[1] == ult_hash40("trail_special_lw_rebound_ground") || vm->x[1] == ult_hash40("trail_special_lw_rebound_air"))) {
        vm->x[0] = ult_char(W(vm), E(vm))->trail_rebound_motion[vm->x[1] == ult_hash40("trail_special_lw_rebound_air")];
        return 0;
    }
    vm->x[0] = (u64)(s64)ult_param_hash(W(vm), E(vm), vm->x[1], vm->x[2]);
    return 0;
}

// ref: FighterStopModuleImpl::get_damage_stop_frame(boma): the frames of the damage stop left
static int n_fs_damage_stop_frame(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = (u64)(s64)ult_cext(E(vm))->stop_damage;
    return 0;
}

// ref: CancelModule::enable_cancel(boma): the status can be cancelled from now (until it ends)
static int n_cancel_enable(UltVm *vm)
{
    NEED_ENT(vm);
    ult_ext(E(vm))->cancel_forced = 1;
    return 0;
}
// ref: StopModule::is_hit(boma): the hit stop of an attack that connected is running
static int n_stop_is_hit(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = ult_cext(E(vm))->stop_hit > 0;
    return 0;
}
// ref: StopModule::set_hit_stop_frame(boma, frames, bool): the fighter stops for frames (Terry's Buster Wolf catch, BLOW main: param_super_special2 hit_stop_frame_fighter 18, hitlag 17 in the record; claim ult.dolly.buster-catch)
static int n_stop_set_hit_frame(UltVm *vm)
{
    NEED_ENT(vm);
    UltExt *x = ult_ext(E(vm));
    s32 n = (s32)vm->x[1];
    if (n > 1) {
        x->stop_hit = n - 1;
        x->stop_hit_total = 0;   // (a set stop: the motion does not creep through it, sp_dolly_w47f_buster 375 .. 392: 19.0 held)
        x->stop_frame0 = x->frame;
        x->stop_age = 0;
    }
    return 0;
}
// ref: PostureModule::prev_pos(boma) / pos(boma) -> Vector3f const*: the position the frame began with / now (the vector is built in the arena)
static int ret_vec3(UltVm *vm, Vec3 p)
{
    u64 a = a64_alloc(vm, 16);
    f32 v[4] = { p.x, p.y, p.z, 0.0F };
    a64_wr(vm, a, v, sizeof v);
    vm->x[0] = a;
    return 0;
}
// CaptureModule::capture_to_catch_node_pos_diff(boma) -> Vector3f*: from the victim's capture node to the holder's catch node (Yoshi's tongue tip, the `throw` joint); the victim's exec sets its stop
// speed to it (less 0.02 in y), so it follows the tongue (wave 28a, claim ult.yoshi.egg-lay)
static int n_capture_pos_diff(UltVm *vm)
{
    NEED_ENT(vm);
    const UltExt *x = ult_cext(E(vm));
    Vec3 c = E(vm)->posture.pos, v = E(vm)->posture.pos;
    if (x->captured_by >= 0 && x->captured_by < W(vm)->nentities) {
        Entity *h = &W(vm)->entities[x->captured_by];
        c = h->posture.pos;
        (void)ult_joint_world(W(vm), h, ult_h40("throw"), &c);
    }
    (void)ult_joint_world(W(vm), E(vm), ult_h40("rot"), &v);
    {   // Isabelle's Fishing Rod: the pull's fit (ult_ft_shizue_art_rod_hook.inc)
        Vec3 d;
        if (ult_rod_pull_diff(W(vm), E(vm), &d)) return ret_vec3(vm, d);
    }
    if (ult_yoshi_swallowed(E(vm))) {   // (swallowed: the stop speed stays what it was, the exec sets it from this less 0.02)
        const UltExt *sx = ult_cext(E(vm));
        return ret_vec3(vm, v3(sx->en[ULT_KE_STOP_NO_STOP].speed[0], sx->en[ULT_KE_STOP_NO_STOP].speed[1] + 0.02F, 0.0F));
    }
    {   // Robin's Nosferatu: the catch box is the node (ult_catch_special.c)
        Vec3 d;
        if (ult_reflet_catch_diff(W(vm), E(vm), &d)) {   // (status_CatchedReflet_Main reads s0 and v0.s[1] of q0: a Vector2f comes back by value, not by pointer)
            vm->v[0].d[0] = vm->v[0].d[1] = 0;
            vm->v[0].f[0] = d.x;
            vm->v[0].f[1] = d.y;
            return 0;
        }
    }
    return ret_vec3(vm, v3(c.x - v.x, c.y - v.y, 0.0F));
}
// ref: GroundModule::center_pos(boma) -> Vector3f*: the ground shape's centre; the fighter's place stands for it (Isabelle's Fishing Rod main reads it; claim ult.shizue.rod-center, a stand-in)
// (by pointer in x0 and in the lanes of q0 / s1 too: Lucario's Double Team APPEAR init reads the lanes for its ray's start; read as 0 its ray met the floor 0.8 past the attacker and he
// appeared there, not offset_dst_min 28 beyond him: sp_lucario_pt_counter 344, claim ult.lucario.double-team)
static int n_g_center_pos_v3(UltVm *vm)
{
    NEED_ENT(vm);
    vm->v[0].d[0] = vm->v[0].d[1] = 0;
    vm->v[0].f[0] = E(vm)->posture.pos.x;
    vm->v[0].f[1] = E(vm)->posture.pos.y;
    vm->v[1].d[0] = vm->v[1].d[1] = 0;
    vm->v[1].f[0] = E(vm)->posture.pos.y;
    return ret_vec3(vm, E(vm)->posture.pos);
}
static int n_p_prev_pos(UltVm *vm) { NEED_ENT(vm); return ret_vec3(vm, E(vm)->posture.pos_prev); }
static int n_p_pos(UltVm *vm) { NEED_ENT(vm); return ret_vec3(vm, E(vm)->posture.pos); }
// ref: GroundModule::correct_pos(boma) -> Vector2f*: the position the ground module holds, which includes the shape's x offset set with set_offset_x (the status end of Incineroar's Cross Chop dive,
// SPECIAL_HI_FALL, resets the offset and writes this back with set_pos: the fighter ends up special_air_hi_fall_rhombus_offset_x (6.0) ahead of the body it fell with, along its facing;
// sp_gaogaen_hi_airhit 422, claim ult.gaogaen.crosschop-land). Only that offset is modelled (the dive sets it every frame from its main).
static int n_g_correct_pos(UltVm *vm)
{
    NEED_ENT(vm);
    Vec3 p = E(vm)->posture.pos;
    if (ult_cext(E(vm))->status == 487 && !strcmp(ult_char(W(vm), E(vm))->base.name, "gaogaen"))
        p.x += (f32)E(vm)->posture.facing * ult_vl(W(vm), E(vm), "param_special_hi", "special_air_hi_fall_rhombus_offset_x");
    return ret_vec3(vm, p);
}
// ref: FighterControlModuleImpl::is_enable_hit_stop_delay_life(boma): the stop's stick is still being taken (while the damage stop runs)
static int n_fc_hit_stop_delay_life(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = ult_cext(E(vm))->stop_damage > 0;
    return 0;
}
// ref: PostureModule::scale(boma): the model's scale (the fighter's "scale" param)
static int n_p_scale(UltVm *vm)
{
    NEED_ENT(vm);
    // a swallowed fighter reads its holder's scale (Dedede 0.95): the mouth offset it hangs at is the same height from both sides, the fighter stays at the floor's height, sp_dedede_inhale_hit 401;
    // the game's value for this call is not known (claim ult.dedede.swallow-scale)
    const UltExt *sx = ult_cext(E(vm));
    if (sx->captured_by >= 0 && sx->captured_by < W(vm)->nentities && sx->status >= 0xE6 && sx->status <= 0xEA && W(vm)->entities[sx->captured_by].kind == SM_KIND_FIGHTER) {
        const Entity *hd = &W(vm)->entities[sx->captured_by];
        // Kirby's Inhale: the rest height is top.y + 6.55 x parent_scale - 3.4 x scale (FighterStatusUniqProcessSwallowed_exec_status) and the lua picks the plain swallowed motion when scale >= parent_scale;
        // sp_kirby_copy_mario / _fox (y 3.4 over the floor, motion 0x9e729c228) fit both at 1.0: his "scale" param is 0.96, the PostureModule::scale answer is 1.0 (claim ult.kirby.inhale-catch)
        a64_retf(vm, !strcmp(ult_char(W(vm), hd)->base.name, "kirby") ? 1.0F : ult_fp(W(vm), hd, "scale"));
        return 0;
    }
    a64_retf(vm, 1.0F);
    return 0;
}
// ref: PostureModule::owner_scale(boma): the scale of the weapon's owner (the Pocket's ORIGINAL_SCALE; the shrink of ult_ft_murabito_art_pocket.inc does not read it back)
static int n_p_owner_scale(UltVm *vm)
{
    NEED_ENT(vm);
    a64_retf(vm, 1.0F);
    return 0;
}
// ref: sv_math::randf(Hash40, float max) -> float in s0: the game's random stream; here the match's gameplay RNG (deterministic and rolled back with the world)
static int n_sv_randf(UltVm *vm)
{
    NEED_ENT(vm);
    f32 mx = vm->v[0].f[0];
    u32 word;
    // the game's own streams (claim ult.rng.streams): value = word * max * 2^-32, as the lifted randf computes it
    if (ult_game_rand(W(vm), vm->x[0], &word)) {
        a64_retf(vm, (f32)word * mx * 2.3283064e-10F);
        return 0;
    }
    a64_retf(vm, (f32)rng_gameplay(W(vm), (s32)(E(vm) - W(vm)->entities), "ult.lua.randf", 1u << 24) * (1.0F / 16777216.0F) * mx);
    return 0;
}
// ref: PostureModule::set_stick_lr(boma, float lr): the side the stick last chose (read back by lr_stick); not simulated
// ref: MotionModule::trans_move_speed(boma) -> Vector3f in s0..s2: the Trans bone's movement this frame, forward along z (the model's space), scaled by the fighter
#define ULT_SFH_TRANS_NO_SCALE 0x80000000u   // (a status-flag bit of our own, sflag_hi bit 31: cleared by every status change, as the game's flag is by the status's end)
// ref: MotionModule::set_trans_move_speed_no_scale(boma, bool): the Trans bone's step is taken without the fighter's scale until the status ends (Kazuya's air jump sets it, sp_demon_air 968)
static int n_m_set_trans_no_scale(UltVm *vm)
{
    NEED_ENT(vm);
    UltExt *x = ult_ext(E(vm));
    if (vm->x[1] & 1) x->sflag_hi |= ULT_SFH_TRANS_NO_SCALE;
    else x->sflag_hi &= ~ULT_SFH_TRANS_NO_SCALE;
    return 0;
}
// ref: MotionModule::trans_joint_scale(boma) -> Vector3f in s0 .. s2: the Trans joint's scale in the motion; the motions the sim plays keep it 1 (a stand-in: the Mii Gunner's Arm Rocket reads it in its init)
static int n_m_trans_joint_scale(UltVm *vm)
{
    a64_retf(vm, 1.0F);
    vm->v[1].f[0] = vm->v[2].f[0] = 1.0F;
    return 0;
}
static int n_m_trans_move_speed(UltVm *vm)
{
    NEED_ENT(vm);
    const UltExt *x = ult_cext(E(vm));
    f32 sc = (x->sflag_hi & ULT_SFH_TRANS_NO_SCALE) ? 1.0F : ult_fp(W(vm), E(vm), "scale");
    a64_retf(vm, x->trans_delta.x * sc);
    vm->v[1].f[0] = x->trans_delta.y * sc;
    vm->v[2].f[0] = x->trans_delta.z * sc;
    return 0;
}
// ref: GroundModule::get_touch_normal(boma, touch flag) -> Vector2f in s0, s1: the normal of the surface touched on that side
static int n_g_touch_normal(UltVm *vm)
{
    NEED_ENT(vm);
    const Entity *e = E(vm);
    u32 f = (u32)vm->x[1];
    Vec2 n = { 0.0F, 1.0F };
    if ((f & 8) && e->situation == SM_GROUND) n = e->coll.floor_normal;
    else if ((f & 2) && e->coll.rwall_line >= 0) n = e->coll.rwall_normal;   // (LEFT: the body's left side, an RWALL line; n_g_is_touch)
    else if ((f & 4) && e->coll.lwall_line >= 0) n = e->coll.lwall_normal;
    else if ((f & 1) && e->coll.ceil_line >= 0) n = e->coll.ceil_normal;
    a64_retf(vm, n.x);
    vm->v[1].f[0] = n.y;
    vm->v[0].f[1] = n.y;   // (the pair s0, s1 and packed in d0: the lua reads the second float from lane 1; Kazuya's Demon Flip hit projects its speed on the floor's normal, sp_demon_ground 497)
    return 0;
}
// ref: ArticleModule::generate_article(boma, id, bool, int) / remove_exist(boma, id, target): the owner's article of that id, from the status code
static int n_art_generate(UltVm *vm)
{
    NEED_ENT(vm);
    (void)ult_article_generate(W(vm), E(vm), (s32)vm->x[1]);
    return 0;
}
// ref: ArticleModule::shoot(boma, id, target, bool) / shoot_exist: the owner's held weapon of that id is let go (the weapon takes it in the same tick; claim ult.acmd.deferred)
static int n_art_shoot(UltVm *vm)
{
    NEED_ENT(vm);
    ult_article_shoot(W(vm), E(vm), (s32)vm->x[1], false);
    return 0;
}
// ref: sv_fighter_util::get_walk_speed_mul(lua_State*) -> f32: FIGHTER_INSTANCE_WORK_ID_FLOAT_WALK_SPEED_MUL (the blaster's legs walk at the stick's speed times it; wave 23b)
static int n_walk_speed_mul(UltVm *vm) { NEED_ENT(vm); a64_retf(vm, ult_walk_speed_mul(W(vm), E(vm))); return 0; }
// ref: PostureModule::set_stick_lr(boma, 0.0) in the main of Samus's and Dark Samus's side special statuses: the fighter faces the stick (sp_samusd_air2 831: the stick away from Fox turns the
// air Missile round on the status's first tick; the stick must be out of its 0.3 dead zone as the start turn's); only these two fighters read it so far. Claim ult.samus.side-turn.
static int n_p_set_stick_lr(UltVm *vm)
{
    NEED_ENT(vm);
    const char *nm = ult_char(W(vm), E(vm))->base.name;
    // (Villager's and Isabelle's SPECIAL_S main asks the same: sp_murabito_rocketdown 321 faces the stick; claim ult.murabito.side-turn)
    // (every fighter's ground tilt / smash start asks it too, status_pre / status_AttackS3Common and the like: a tilt with the stick against the facing turns the fighter, mv_smash_mario 407, mv_pivot_*
    //  540; claim ult.attack.stick-lr)
    (void)nm;
    if (E(vm)->kind == SM_KIND_FIGHTER && vm->v[0].f[0] == 0.0F) {
        f32 sx = ult_cext(E(vm))->pad.stick[0];
        if (sm_absf(sx) > 0.3F) {
            E(vm)->posture.facing = sx > 0.0F ? 1 : -1;
            for (int k = 0; k < ULT_KE_COUNT; k++) ult_ext(E(vm))->en[k].lr = (f32)E(vm)->posture.facing;   // (the energies set up this status face the new side: the tilt's step goes where the fighter turned)
        }
    }
    return 0;
}
// ref: ArticleModule::get_active_num(boma, id) -> int: how many of the owner's weapons of that id are out (Banjo's eggs: missile_num caps the shots, claim ult.buddy.bakyun)
static int n_art_active_num(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = (u64)(u32)ult_article_count(W(vm), E(vm), (s32)vm->x[1]);
    return 0;
}
// ref: ArticleModule::generate_article_enable(boma, id, bool, int): makes the weapon unless the owner has one of that id (Samus's super missile, from SPECIAL_S2G's main)
static int n_art_generate_enable(UltVm *vm)
{
    NEED_ENT(vm);
    if (ult_article_enable_many(W(vm), E(vm), (s32)vm->x[1]) || !ult_article_exists(W(vm), E(vm), (s32)vm->x[1])) (void)ult_article_generate(W(vm), E(vm), (s32)vm->x[1]);
    return 0;
}
// ref: FighterSpecializer_Trail::change_magic(Fighter*) (called by SPECIAL_N1_END's end line, and the other spells' ends): the next spell of Sora's list; the SPECIAL_N pre reads INSTANCE_WORK_ID_INT_
// MAGIC_KIND (0x100000BF) and goes to SPECIAL_N1 (0), then N3, N2 (sp_trail_magic3: Fire 483, Thunder 487, Blizzard 486; claim ult.trail.magic-cycle)
static int n_trail_change_magic(UltVm *vm)
{
    NEED_ENT(vm);
    s32 v = 0;
    (void)ult_wk_get_int(ult_ext(E(vm)), 0x100000BFu, &v);
    (void)ult_wk_set_int(ult_ext(E(vm)), 0x100000BFu, (v + 2) % 3);
    return 0;
}
// ref: FighterSpecializer_Reflet::get_active_thunder_num(module accessor, magic kind): the number of the owner's bolts of that kind in flight (the int result in x0)
static int n_reflet_thunder_num(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = (u64)(u32)ult_article_thunder_active(W(vm), E(vm), (s32)vm->x[1]);
    return 0;
}
// ref: FighterSpecializer_Reflet::exit_special_n_tron_hold(boma): her Thoron beam lets go (TRON0 to TRON1) as she leaves the hold, in the same record (sp_reflet_pt_thoron 516; claim ult.tome.thoron)
static int n_reflet_tron_exit(UltVm *vm)
{
    NEED_ENT(vm);
    ult_article_tron_release(W(vm), E(vm));
    return 0;
}
// ref: FighterSpecializer_Reflet::special_lw_heal_damage(boma): the heal Nosferatu's drain gathered goes to the work float 0x1000009 (ult_ft_reflet.c, claim ult.reflet.nosferatu-heal)
static int n_reflet_heal_damage(UltVm *vm)
{
    NEED_ENT(vm);
    ult_reflet_heal_damage(W(vm), E(vm));
    return 0;
}
// ref: FighterSpecializer_Reflet::set_flag_to_table(boma, kind, on, table): bit `kind` of the instance int `table` (the weapon kinds of the tomes and the sword: thunder 0, giga
// fire 4, el wind 5, rizaia 6, the sword 7). Arcfire's last use raises bit 4 of THROWAWAY_TABLE (0x100000CA) at 721 of sp_reflet_tome_recharge, the sword's revival status
// clears bit 7 of the revival table (0x100000CC) in its first frame (818 of jab_whiff_reflet). Claim ult.reflet.weapon-tables
static int n_reflet_flag_table(UltVm *vm)
{
    NEED_ENT(vm);
    UltExt *x = ult_ext(E(vm));
    u32 kind = (u32)vm->x[1], table = (u32)vm->x[3];
    s32 v = 0;
    if (kind >= 31) return 0;
    (void)ult_wk_get_int(x, table, &v);
    v = (vm->x[2] & 1) ? (s32)((u32)v | 1u << kind) : (s32)((u32)v & ~(1u << kind));
    (void)ult_wk_set_int(x, table, v);
    return 0;
}
// ref: FighterSpecializer_Reflet::get_magickind(boma, table): the tome whose revival the table int asks for, its weapon kind (the lowest of bits 0 .. 6; -1 with none).
// RESURRECTION_GRIMOIRE (505)'s main asks it of the revival table 0x100000CC in its first frame (1441 of sp_reflet_tome_recharge). Claim ult.reflet.tome-revival
static int n_reflet_magickind(UltVm *vm)
{
    NEED_ENT(vm);
    s32 v = 0;
    (void)ult_wk_get_int(ult_ext(E(vm)), (u32)vm->x[1], &v);
    s32 k = -1;
    for (s32 i = 0; i < 7 && k < 0; i++)
        if ((u32)v & (1u << i)) k = i;
    vm->x[0] = (u64)(s64)k;
    return 0;
}
// ref: FighterSpecializer_Reflet::get_special_hi_jump_speed(boma) -> Vector2f (main+0x100A0A0, read off the lift): the Elwind's jump. With the status SPECIAL_HI (478) the first jump's x / y
// (special_hi_first_jump_x_speed 0.4 / _y_speed 2.6), else the next jump's (0.2 / 3.2); x = the facing times it + stick x times special_hi_shoot_store_x_initial_velocity_mul (1.3; the second
// jump's _second_velocity_mul 1.45) + special_hi_jump_x_speed_mul x the summed x speed; y = its y - |stick x| times special_hi_shoot_store_y_initial_velocity_mul (1.1; second 0.5)
// + special_hi_jump_y_speed_mul x the summed y speed (claim ult.reflet.elwind-jump-speed)
static int n_reflet_hi_jump_speed(UltVm *vm)
{
    NEED_ENT(vm);
    World *w = W(vm);
    Entity *e = E(vm);
    bool first = ult_ext(e)->status == 478;
    f32 sum[2] = { 0.0F, 0.0F };
    ult_sum_speed(e, sum);
    f32 sx = ult_cext(e)->pad.stick[0];
    f32 bx = ult_vl(w, e, "param_special_hi", first ? "special_hi_first_jump_x_speed" : "special_hi_next_jump_x_speed");
    f32 by = ult_vl(w, e, "param_special_hi", first ? "special_hi_first_jump_y_speed" : "special_hi_next_jump_y_speed");
    f32 xm = ult_vl(w, e, "param_special_hi", first ? "special_hi_shoot_store_x_initial_velocity_mul" : "special_hi_shoot_store_x_second_velocity_mul");
    f32 ym = ult_vl(w, e, "param_special_hi", first ? "special_hi_shoot_store_y_initial_velocity_mul" : "special_hi_shoot_store_y_second_velocity_mul");
    f32 jx = ult_vl(w, e, "param_special_hi", "special_hi_jump_x_speed_mul"), jy = ult_vl(w, e, "param_special_hi", "special_hi_jump_y_speed_mul");
    f32 x = ((f32)e->posture.facing == -1.0F ? -bx : bx) + sx * xm + jx * sum[0];
    f32 y = by - sm_absf(sx) * ym + jy * sum[1];
    for (int i = 0; i < 3; i++) vm->v[i].d[0] = vm->v[i].d[1] = 0;
    vm->v[0].f[0] = x;
    vm->v[0].f[1] = y;
    vm->v[1].f[0] = y;
    return 0;
}
// ref: ArticleModule::change_status(boma, id, status, target) / change_status_exist(boma, id, status): the owner's modelled article takes the status (the charged balls' CHARGE)
static int n_art_change_status(UltVm *vm)
{
    NEED_ENT(vm);
    ult_article_change_status(W(vm), E(vm), (s32)vm->x[1], (s32)vm->x[2]);
    return 0;
}
// ref: ArticleModule::get_article(boma, id) -> Article*, Article::get_battle_object_id(Article*) -> id: Isabelle's REEL / HIT read the rod's object (claim ult.shizue.rod-object). The article's
// pointer is its fake accessor (the fake bomas of ult_lua.c), the id the usual object id
static int n_art_get_article(UltVm *vm)
{
    NEED_ENT(vm);
    LuaCtx *c = CX(vm);
    s32 k = (s32)vm->x[1] == ULT_SHIZUE_ARTICLE_FISHINGROD ? ult_rod_find(c->w, E(vm)) : -1;
    vm->x[0] = k >= 0 && k < LUA_NBOMA ? c->boma + 0x200 * (1 + (u64)k) : 0;
    return 0;
}
static int n_art_object_id(UltVm *vm)
{
    NEED_ENT(vm);
    LuaCtx *c = CX(vm);
    u64 b = vm->x[0];
    vm->x[0] = c->boma && b >= c->boma + 0x200 ? LUA_OBJID((b - c->boma) / 0x200 - 1) : 0x50000000u;
    return 0;
}
// ref: ArticleModule::set_visibility_whole(boma, article, bool, target): the owner's article shown or hidden (ult_article_set_visibility; claim ult.article.visibility-whole)
static int n_art_set_vis_whole(UltVm *vm)
{
    NEED_ENT(vm);
    ult_article_set_visibility(W(vm), E(vm), (s32)vm->x[1], (vm->x[2] & 1u) != 0);
    return 0;
}
static int n_art_remove(UltVm *vm)
{
    NEED_ENT(vm);
    ult_article_remove(W(vm), E(vm), (s32)vm->x[1]);
    return 0;
}
// ref: ArticleModule::remove_exist_object_id(boma, object_id): the article with that battle object id, if this fighter made it, is removed (status_end_AirLasso's
// remove_exist_article2 asks it for the lasso's second article; Luigi's AIR_LASSO end faulted on the unbound call every time it left the status: PB-T-TETHER)
static int n_art_remove_object_id(UltVm *vm)
{
    NEED_ENT(vm);
    u32 k = (u32)vm->x[1] - 0x50000001u;
    if (k >= (u32)W(vm)->nentities) return 0;
    Entity *o = &W(vm)->entities[k];
    if (o->kind == SM_KIND_ARTICLE && o->game == SM_GAME_ULTIMATE && world_entity(W(vm), o->art.spawner) == E(vm)) ult_art(o)->ended = 1;
    return 0;
}
// ref: FighterAreaModuleImpl::enable_fix_jostle_area(boma, front, back): the jostle box's margins (Inkling's walk, from its work floats)
static int n_fix_jostle(UltVm *vm)
{
    NEED_ENT(vm);
    UltExt *x = ult_ext(E(vm));
    x->jfix[0] = vm->v[0].f[0], x->jfix[1] = vm->v[1].f[0], x->jfix_on = 1;
    return 0;
}
// ref: FighterAreaModuleImpl::enable_fix_jostle_area_xy(boma, front, back, up, down): the same box with its height (claim ult.jostle.fix-box)
static int n_fix_jostle_xy(UltVm *vm)
{
    NEED_ENT(vm);
    UltExt *x = ult_ext(E(vm));
    for (int k = 0; k < 4; k++) x->jfix[k] = vm->v[k].f[0];
    x->jfix_on = 2;
    return 0;
}
// ref: FighterAreaModuleImpl::disable_fix_jostle_area(boma): the rhombus' own box again
static int n_release_jostle(UltVm *vm)
{
    NEED_ENT(vm);
    ult_ext(E(vm))->jfix_on = 0;
    return 0;
}
// ref: ArticleModule::set_flag(boma, int article, bool on, int flag): a flag of the owner's modelled article's own work (ult_article_set_flag)
static int n_art_set_flag(UltVm *vm)
{
    NEED_ENT(vm);
    ult_article_set_flag(W(vm), E(vm), (s32)vm->x[1], (vm->x[2] & 1) != 0, (u32)vm->x[3]);
    return 0;
}
// ref: ArticleModule::set_frame(boma, int article, f32 frame) / set_rate(boma, int article, f32 rate): the modelled article's or prop's motion frame / rate (Pikachu's and
// Pichu's smash charge, Falcon Punch, Byleth's bow; claim ult.article.set-rate)
static int n_art_set_frame(UltVm *vm)
{
    NEED_ENT(vm);
    ult_article_set_frame(W(vm), E(vm), (s32)vm->x[1], vm->v[0].f[0]);
    return 0;
}
static int n_art_set_rate(UltVm *vm)
{
    NEED_ENT(vm);
    ult_article_set_rate(W(vm), E(vm), (s32)vm->x[1], vm->v[0].f[0]);
    return 0;
}
// ref: ArticleModule::change_motion(boma, int article, Hash40 motion, bool restart, float frame): a modelled article's motion
static int n_art_change_motion(UltVm *vm)
{
    NEED_ENT(vm);
    ult_article_chm_inherit = (vm->x[3] & 1) != 0;   // (the call's `inherit frame` flag: Pit's bow takes the owner's next motion at its frame, sp_pit_air 342)
    ult_article_change_motion(W(vm), E(vm), (s32)vm->x[1], vm->x[2] & 0xFFFFFFFFFFull);
    return 0;
}
// ref: ArticleModule::motion_kind(boma, int article, ArticleOperationTarget) -> Hash40: the modelled article's motion ("invalid" when none)
static int n_art_motion_kind(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = ult_article_motion_kind(W(vm), E(vm), (s32)vm->x[1]);
    return 0;
}
// ref: FighterSpecializer_Inkling::generate_rollerink(fighter): a RollerInk where the Roller's wheel meets the floor
static int n_inkling_generate_rollerink(UltVm *vm)
{
    NEED_ENT(vm);
    (void)ult_article_rollerink(W(vm), E(vm));
    return 0;
}
// ref: FighterSpecializer_Inkling::is_paintable_rollerink(fighter): a floor line within 10 under the Roller's wheel that takes ink
static int n_inkling_is_paintable(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = ult_article_paintable(W(vm), E(vm));
    return 0;
}
// ref: DamageModule::reaction(boma, int): the knockback total of the damage log's hit (what sv_information::damage_log_value "reaction" gives)
static int n_dm_reaction(UltVm *vm)
{
    NEED_ENT(vm);
    a64_retf(vm, ult_ext(E(vm))->dlog.reaction);
    return 0;
}

// ref: MotionModule::change_motion_force_inherit_frame(boma, hash, frame, rate, blend): the motion from that frame at that rate (a smash chained into itself)
static int n_m_change_motion_force_inherit(UltVm *vm)
{
    NEED_ENT(vm);
    f32 fr = vm->v[0].f[0];
    if (fr < 0.0F) fr = ult_ext(E(vm))->frame;   // (a negative frame keeps the old motion's: Mewtwo's Confusion throw continues the clip at frame 10, sp_mewtwo_confusion_hit 336; claim ult.mewtwo.confusion-catch)
    ult_change_motion(W(vm), E(vm), vm->x[1] & 0xFFFFFFFFFFull, fr, vm->v[1].f[0]);
    return 0;
}
static bool sv_ryu_kind(UltVm *vm);
// ref: AttackModule::is_infliction_status(boma, kinds): this status's attacks made a contact (the engine keeps one flag for every kind)
static int n_atk_is_infliction(UltVm *vm)
{
    NEED_ENT(vm);
    const UltExt *x = ult_cext(E(vm));
    // (not Ryu's and Ken's: their jab main restarts the first jab itself from a press and release, a status restart with the state frame 0 and PREV_STATUS_KIND ATTACK, and chains only on a contact:
    // sp_ken_w47a_jab3h 451; claim ult.ken.jab-restart-whiff)
    vm->x[0] = x->inflicted != 0 || (x->status == UST_ATTACK && x->combo_n <= 1 && x->pad.trig_age[0] <= 2 && !sv_ryu_kind(vm));   // (a whiffed first jab chains into the second without a contact when A was pressed just now (a held A restarts the first); later links need a contact: claim ult.input.jab-chain-whiff)
    return 0;
}
// ref: AttackModule::clear_inflict_kind_status(boma): the contacts forgotten
static int n_atk_clear_inflict(UltVm *vm)
{
    NEED_ENT(vm);
    UltExt *x = ult_ext(E(vm));
    // (a jab connecting inside its own status (attack_mtrans_pre_process, run from the exec) counts the contact it clears; on a status's first frame the
    // change has already kept it in prev_inflicted)
    if (x->status_frame != 0) x->prev_inflicted = x->inflicted;
    x->inflicted = 0;
    return 0;
}
// ref: ComboModule::set(boma, kind) / count(boma) -> int / reset(boma): the combo kind last set and how many times in a row (set of the same kind
// counts up, another kind starts at 1: a smash chained into itself is the second; claim ult.lua.combo-module)
static int n_combo_count(UltVm *vm) { NEED_ENT(vm); vm->x[0] = (u64)(s64)ult_cext(E(vm))->combo_n; return 0; }
static int n_combo_set(UltVm *vm)
{
    NEED_ENT(vm);
    UltExt *x = ult_ext(E(vm));
    s32 k = (s32)vm->x[1];
    // (the jab's kind (S1): inside the ATTACK status the lua reaches set only through check_attack_mtrans with CONNECT_COMBO up (a press while ENABLE_COMBO, a contact, or
    // ENABLE_NO_HIT_COMBO with the button held), and that always counts up, a contact or not: Mario's and Link's jabs into the air go 11, 12, 13 (jab_whiff_mario / _link;
    // claim ult.attack.jab-chain-no-contact). At a new ATTACK status (its first tick) the count goes up only for a chain: the last jab made contact and the new one comes before
    // combo_attack_1<n+1>_end; a restart starts over at 1. The game's C++ decides that one behind ComboModule; fitted to hits_jab / hits_stale with the hand port's rule,
    // claims ult.lua.combo-module, ult.attack.combo-window)
    bool chain = true;
    if (k == 0 && x->status_frame == 0) {   // (the motion and its frame are still the last jab's: pre_process runs before the new motion starts)
        char endn[32];
        snprintf(endn, sizeof endn, "combo_attack_1%d_end", (int)(x->combo_n > 0 ? x->combo_n + 1 : 2));
        chain = (x->prev_inflicted || (x->combo_n <= 1 && x->pad.trig_age[0] <= 2)) && x->frame < ult_fp(W(vm), E(vm), endn);
    }
    // (the tilt's and the smash's kinds (S3 1, S4 2): at a new ATTACK_S3 / smash status the count goes on only below s3_combo_max / s4_combo_max, else it
    // starts at 1. attack_s3_mtrans asks for attack_s3_s<count> past 1, which only the six with s3_combo_max over 1 have (Bayonetta, Hero, Meta Knight,
    // Piranha Plant, Snake, Sora): a tilt entered again out of its own status (A pressed again after its cancel frame) asked the others for attack_s3_s2
    // and drew the rest pose to the end of the tilt; the game's Wait main reads the count against s3_combo_max too. Claim ult.lua.combo-new-status)
    if ((k == 1 || k == 2) && x->status_frame == 0 && (f32)x->combo_n >= ult_fp(W(vm), E(vm), k == 1 ? "s3_combo_max" : "s4_combo_max")) chain = false;
    x->combo_n = x->combo_n > 0 && x->combo_kind == k && chain ? x->combo_n + 1 : 1;
    x->combo_kind = k;
    return 0;
}
static int n_combo_reset(UltVm *vm) { NEED_ENT(vm); ult_ext(E(vm))->combo_kind = -1; ult_ext(E(vm))->combo_n = 0; return 0; }
static int n_one(UltVm *vm) { vm->x[0] = 1; return 0; }
// ref: FighterManager::is_ready_go: the match's GO is given (the entries end with the motions; the sim starts at the go)
// ref: GroundModule::attach_ground(boma, bool): the fighter stands on a floor (the engine's situation says so)
static int n_g_attach_ground(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = E(vm)->situation == SM_GROUND;
    return 0;
}

// ref: lib::L2CAgent::math_min(a, b) / math_max(a, b) -> L2CValue: the smaller / larger of two numbers
static int n_math_min(UltVm *vm)
{
    f32 a = as_num(rdv(vm, vm->x[0])), b = as_num(rdv(vm, vm->x[1]));
    wrv(vm, vm->x[8], L2C_NUM, raw_f(a < b ? a : b));
    return 0;
}
static int n_math_max(UltVm *vm)
{
    f32 a = as_num(rdv(vm, vm->x[0])), b = as_num(rdv(vm, vm->x[1]));
    wrv(vm, vm->x[8], L2C_NUM, raw_f(a > b ? a : b));
    return 0;
}
// ref: HitModule::set_invincible_frame_global(boma, frames, bool, int): the whole body invincible for that many frames (the revival's)
static int n_hit_set_invincible_frame(UltVm *vm)
{
    NEED_ENT(vm);
    E(vm)->hit.body.state = SM_HURT_NORMAL;
    E(vm)->hit.body.invincible = (s32)vm->x[1];
    return 0;
}
// ref: sv_fighter_util::set_on_rebirth(lua, bool): the camera's and the stock's note of a revival; none
// ref: FighterUtil::get_cliff_xlu_frame(boma, motion hash) -> float: the getup motion's intangible frames (xlu end x the regrab penalty)
static int n_fu_cliff_xlu_frame(UltVm *vm)
{
    NEED_ENT(vm);
    s32 mi = ult_motion_index(ult_char(W(vm), E(vm)), vm->x[1] & 0xFFFFFFFFFFull);
    a64_retf(vm, mi >= 0 ? ult_cliff_xlu_frame(W(vm), E(vm), mi) : 0.0F);
    return 0;
}
// ref: ControlModule::get_stick_dir(boma) -> float: the stick angle from the horizontal, atan2(y, |x|) (claim ult.cliff.stick-dir: the ledge options read it with the facing test separate)
static int n_c_stick_dir(UltVm *vm)
{
    NEED_ENT(vm);
    const UltExt *x = ult_cext(E(vm));
    a64_retf(vm, ult_atan2(x->pad.stick[1], sm_absf(x->pad.stick[0])));
    return 0;
}
// ref: AttackModule::hit_absolute_joint(boma, kind, target id, joint hash, hit group, hit no): ATK_HIT_ABS from a status's lua: the throw's hit on the fighter it holds (kind THROW 1 here; the
// ACMD's ATTACK_ABS THROW set it). Koopa Klaw's landing, Kazuya's dive. Claim ult.catch.hit-abs-joint
static int n_attack_hit_abs_joint(UltVm *vm)
{
    NEED_ENT(vm);
    UltExt *x = ult_ext(E(vm));
    if (x->throw_set && x->catch_target >= 0) x->throw_pending = 1;
    return 0;
}
// ref: AttackModule::is_hit_abs(boma): the throw's absolute hit has been made (Falco's THROW init loop reads it to place the thrown fighter's joint in the down throw): the hit is pending or
// the held fighter is already in THROWN (wave 47d)
static int n_attack_is_hit_abs(UltVm *vm)
{
    NEED_ENT(vm);
    World *w = W(vm);
    const UltExt *x = ult_cext(E(vm));
    bool hit = x->throw_pending != 0;
    if (!hit && x->catch_target >= 0 && x->catch_target < w->nentities && w->entities[x->catch_target].game == SM_GAME_ULTIMATE)   // (another game's: its own block)
        hit = ult_cext(&w->entities[x->catch_target])->status == UST_THROWN;
    vm->x[0] = hit ? 1 : 0;
    return 0;
}
// ref: ControlModule::start_clatter(boma, hold, ?, per mash, ...) / get_clatter_time / set_ / add_: the mash-out timer of a held fighter (ult_catch_special.c counts it down; no mash is
// read: the recordings do not press anything)
static int n_c_start_clatter(UltVm *vm)
{
    NEED_ENT(vm);
    ult_ext(E(vm))->catch_clatter = vm->v[0].f[0];
    return 0;
}
// ref: ControlModule::start_clatter_motion_rate(boma): the dizzy status (FURAFURA) starts its clatter time (ult_furafura.c; claim ult.shield.furafura-clatter); a held fighter's motion rate follows no mash here
static int n_c_start_clatter_rate(UltVm *vm)
{
    NEED_ENT(vm);
    ult_furafura_begin(W(vm), E(vm));
    return 0;
}
// ref: FighterUtil::get_ice_frame(boma&, f32 damage, s32 count) -> f32 (main+0x695D60; claim ult.trail.ice-freeze): the freeze a hit adds, damage x damage_ice_frame_mul (5) + the fighter's percent before the
// hit x damage_ice_frame_damage_mul (0.5), times ice_damage_continue_frame_mul (0.67) to the count-th power from the second hit on (capped at damage_ice_frame_max): sp_trail_thunder_hit 595 .. 618
// ref: FighterUtil::is_meteor_vector(angle) (main+0x698090): false over 360, else common meteor_vector_min <= angle <= meteor_vector_max (the hit's angle; Kirby's Final Cutter
// fall, status 508, and Chrom's Soaring Slash, 491, ask it of their attack)
static int n_fu_is_meteor_vector(UltVm *vm)
{
    NEED_ENT(vm);
    const s32 a = (s32)vm->x[0];
    vm->x[0] = a <= 360 && a >= (s32)ult_cp(W(vm), E(vm), "meteor_vector_min") && a <= (s32)ult_cp(W(vm), E(vm), "meteor_vector_max");
    return 0;
}
static int n_fu_get_ice_frame(UltVm *vm)
{
    NEED_ENT(vm);
    World *w = W(vm);
    Entity *e = E(vm);
    f32 dmg = vm->v[0].f[0], pct = e->fighter.percent - dmg;
    f32 r = ult_cp(w, e, "damage_ice_frame_mul") * dmg + pct * ult_cp(w, e, "damage_ice_frame_damage_mul");
    s32 n = (s32)vm->x[1];
    if (n >= 1) {
        f32 m = ult_cp(w, e, "ice_damage_continue_frame_mul"), p = 1.0F;
        for (s32 i = 0; i < n; i++) p *= m;
        r *= p;
    }
    f32 mx = ult_cp(w, e, "damage_ice_frame_max");
    a64_retf(vm, r > mx ? mx : r);
    return 0;
}
static int n_c_clatter_time(UltVm *vm)
{
    NEED_ENT(vm);
    a64_retf(vm, ult_cext(E(vm))->catch_clatter);
    return 0;
}
static int n_c_set_clatter_time(UltVm *vm)
{
    NEED_ENT(vm);
    ult_ext(E(vm))->catch_clatter = vm->v[0].f[0];
    return 0;
}
static int n_c_add_clatter_time(UltVm *vm)
{
    NEED_ENT(vm);
    ult_ext(E(vm))->catch_clatter += vm->v[0].f[0];
    return 0;
}
// ref: CatchModule::update_pos_cling(boma): the holder rides the fighter it clings to (Falcon Dive; ult_catch_special.c)
static int n_catch_update_pos_cling(UltVm *vm)
{
    NEED_ENT(vm);
    ult_special_catch_cling(W(vm), E(vm));
    return 0;
}
// ref: LinkModule::is_linked(boma, link): the model constraint a weapon holds on the fighter (Piranha Plant's spike ball while it rides the plant; the others' links are not modelled: none)
static int n_link_is_linked(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = !strcmp(ult_char(W(vm), E(vm))->base.name, "packun") && ult_article_packun_ball_linked(W(vm), E(vm));
    if (vm->x[1] == 0 && ult_cext(E(vm))->catch_target >= 0) vm->x[0] = 1;   // (LINK_NO_CAPTURE: a fighter held by a special catch, wave 23a)
    { Vec2 sp, sv; if (vm->x[1] == 0 && ult_kirby_star(W(vm), E(vm), 0, &sp, &sv)) vm->x[0] = 1; }   // (and the fighter in Kirby's star)
    { const UltExt *xv = ult_cext(E(vm)); if (vm->x[1] == 0 && xv->captured && xv->captured_by >= 0 && xv->status >= 0x171 && xv->status <= 0x173) vm->x[0] = 1; }   // (Ridley's victims, CATCHED / DRAGGED / STABBED_RIDLEY: ult.ridley.rush)
    return 0;
}
// ref: FighterSpecializer_Packun::is_special_n_spikeball_changed_status(Fighter&) -> bool (main+0xE0E720): the plant's Ptooie loops go on while it answers true (the ball is out); claim ult.packun.ball-status
static int n_packun_ball_alive(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = ult_article_packun_ball_alive(W(vm), E(vm));
    return 0;
}
// ref: FighterSpecializer_Packun::update_special_n_spikeball_pos(Fighter&) (main): SPECIAL_N_SHOOT's main asks it, then reads FIGHTER_PACKUN_STATUS_SPECIAL_N_WORK_FLOAT_SHOOT_START_SPIKEBALL_POS_X / _Y
// (0x1000008 / 9) for SHOOT_START_SPIKEBALL_DISTANCE, which picks the shoot motion's rates (the game script's 30 / 40 / 50 steps); the ball's place then. Claim ult.packun.ball-shoot
static int n_packun_ball_pos(UltVm *vm)
{
    NEED_ENT(vm);
    Vec2 p;
    if (ult_article_packun_ball_pos(W(vm), E(vm), &p)) (void)ult_wk_set_float(ult_ext(E(vm)), 0x1000008u, p.x), (void)ult_wk_set_float(ult_ext(E(vm)), 0x1000009u, p.y);
    return 0;
}
// ref: ControlModule::get_attack_air_stick_dir / _x / _y (boma) -> float (module virtual slots 0x3d8 / 0x3c8 / 0x3d0): the stick the aerial was asked with (the C-stick's when it asked), x and y as the
// pad has them (not turned by the facing: -0.725 for a stick pushed (-0.7, 0.7) toward the left) and the angle atan2(y, |x|) (0 for forward, back, nothing; pi/2 up, -pi/2 down, pi/4 up-diagonal).
// Simon's aerials call it (the whip's angle); claim ult.input.attack-air-stick; hits_air_simon 444 .. 1484
static int n_c_air_stick_dir(UltVm *vm)
{
    NEED_ENT(vm);
    const UltExt *x = ult_cext(E(vm));
    a64_retf(vm, ult_atan2(x->pad.stick[1], sm_absf(x->pad.stick[0])));
    return 0;
}
static int n_c_air_stick_x(UltVm *vm) { NEED_ENT(vm); a64_retf(vm, ult_cext(E(vm))->pad.stick[0]); return 0; }
static int n_c_air_stick_y(UltVm *vm) { NEED_ENT(vm); a64_retf(vm, ult_cext(E(vm))->pad.stick[1]); return 0; }
// ref: GroundModule::get_rhombus(boma, bool) -> Rhombus2* and Rhombus2::store_l2c_table(const Rhombus2*) -> a table {up, down, left, right} of {x, y}: the fighter's collision rhombus in the world
// (the pointer is the boma's here: nothing but store_l2c_table reads it). The wall reflect check of the tumble hands left / right to FighterUtil::request_gimmick_break, the only reader
// (a breakable wall of a stage gimmick: none of ours, it answers no); claim ult.ground.rhombus-table
static int n_g_get_rhombus(UltVm *vm) { (void)vm; return 0; }
static int n_rhombus_store(UltVm *vm)
{
    NEED_ENT(vm);
    const Entity *e = E(vm);
    const Diamond *d = &e->coll.diamond;
    f32 px = e->posture.pos.x, py = e->posture.pos.y;
    const f32 p[4][2] = { { px, py + d->top }, { px, py + d->bottom }, { px + d->left, py + d->side_y }, { px + d->right, py + d->side_y } };
    u64 t = ult_lua_rhombus_table(vm, p);
    if (!t) return a64_fault(vm, "rhombus table");
    wrv(vm, vm->x[8], L2C_TABLE, t);
    return 0;
}
// ref: FighterUtil::get_cliff_catch_motion_rate(boma) -> float
static int n_fu_cliff_catch_rate(UltVm *vm) { NEED_ENT(vm); a64_retf(vm, ult_cliff_catch_rate(E(vm))); return 0; }
// ref: FighterUtil::yoshi_egg_time_mul(boma) -> float: the egg's hold time scale (the one-on-one ratio rule in the game; 1 here, claim ult.yoshi.egg-lay-egg)
// ref: PostureModule::base_scale(boma) -> float: the fighter's own scale; set_scale(boma, scale, bool): the model's scale now (Egg Lay's victim shrinks and grows back, YOSHI_EGG; kept in the posture)
static int n_p_base_scale(UltVm *vm) { NEED_ENT(vm); a64_retf(vm, ult_fp(W(vm), E(vm), "scale")); return 0; }
static int n_p_set_scale(UltVm *vm) { NEED_ENT(vm); E(vm)->posture.scale = vm->v[0].f[0]; return 0; }
// ref: HitModule::set_status_all(boma, HitStatus, int) / set_status(boma, int idx, HitStatus, int): the hurtboxes' hit status (NORMAL 0, INVINCIBLE 1, XLU 2, OFF 3; the status change resets them)
static int n_hit_set_status_all(UltVm *vm)
{
    NEED_ENT(vm);
    // (a hurtbox that starts off, the Sonic / Yoshi ball, Dedede's stomach, is not turned on by the whole-body NORMAL: claim ult.hit.hurtbox-start-off)
    for (u32 i = 0; i < E(vm)->hit.body.nhurt && i < SM_HURTBOXES; i++)
        if ((vm->x[1] & 3) != 0 || !ult_char(W(vm), E(vm))->hurt[i].off) E(vm)->hit.hurt[i].state = (u8)(SM_HURT_NORMAL + (vm->x[1] & 3));
    return 0;
}
static int n_hit_set_status(UltVm *vm)
{
    NEED_ENT(vm);
    u32 i = (u32)vm->x[1];
    if (i < E(vm)->hit.body.nhurt && i < SM_HURTBOXES) E(vm)->hit.hurt[i].state = (u8)(SM_HURT_NORMAL + (vm->x[2] & 3));
    return 0;
}
// ref: HitModule::get_status(boma, id, group) -> HitStatus: the hurtbox's own status as set_status left it (Hero's SPECIAL_S_ATTACK1 asks it; unbound, its line faulted, PB-W-I1)
static int n_hit_get_status(UltVm *vm)
{
    NEED_ENT(vm);
    u32 i = (u32)vm->x[1];
    s32 s = i < E(vm)->hit.body.nhurt && i < SM_HURTBOXES ? (s32)E(vm)->hit.hurt[i].state - (s32)SM_HURT_NORMAL : 0;
    vm->x[0] = (u64)(s >= 0 && s <= 3 ? s : 0);
    return 0;
}
// ref: FighterUtil::check_attack_hi4(boma) -> int: the bits of a flick this frame (UTIL_CHECK_ATTACK_HI4_X 1 / _Y 2) in the stick; YOSHI_EGG's main takes its flick direction from it
static int n_fu_check_hi4(UltVm *vm)
{
    NEED_ENT(vm);
    const UltExt *x = ult_cext(E(vm));
    // (a flick of this frame or the one before: the egg takes the one the stick made as it started, sp_yoshi_egg_mash 409). The function (main+0x693BD0) tests ONE magnitude for both bits,
    // |stick x|, each against its own common param: so an upward flick with the stick's x at rest sets no Y bit and the egg does not hop (sp_yoshi_pbn2_egg_hop 415 in the air, 445 on the floor:
    // no speed added; the sideways flick at 465 rolls it). The Y bit's threshold is taken as attack_hi4_stick_y (the param at the offset is not identified). Claim ult.yoshi.egg-flick
    const f32 ax = sm_absf(x->pad.stick[0]);
    vm->x[0] = (x->pad.flick[0] <= 1 ? 1u : 0u) | (x->pad.flick[1] <= 1 && ax >= ult_cp(W(vm), E(vm), "attack_hi4_stick_y") ? 2u : 0u);
    return 0;
}
// ref: ControlModule::get_flick_x_dir / get_flick_y_dir(boma) -> int: the direction of the stick's last flick (-1, 0, 1); reset_flick_x / _y(boma): the flick is used up
static int n_c_flick_x_dir(UltVm *vm) { NEED_ENT(vm); vm->x[0] = (u64)(s64)ult_cext(E(vm))->pad.flick_dir[0]; return 0; }
static int n_c_flick_y_dir(UltVm *vm) { NEED_ENT(vm); vm->x[0] = (u64)(s64)ult_cext(E(vm))->pad.flick_dir[1]; return 0; }
// ref: ControlModule::reverse_x_frame(boma) -> int: frames since the stick last crossed over in x, 0 on the crossing's frame. Bowser Jr.'s Clown Kart Dash turns
// (SPECIAL_S_SPIN_TURN) only when it is 0 with the stick behind: sp_koopajr_kart_turn, the stick back at 380 and the spin turn at 381. Modelled with the x flick
// counter (frames since the stick crossed 0.25, 254 none); it was bound to a no-op, whose leftover x0 (the accessor, > 0) never let the kart turn. Claim ult.koopajr.kart-turn
static int n_c_reverse_x_frame(UltVm *vm) { NEED_ENT(vm); vm->x[0] = (u64)ult_cext(E(vm))->pad.flick[0]; return 0; }
static int n_c_reset_flick_x(UltVm *vm) { NEED_ENT(vm); ult_ext(E(vm))->pad.flick[0] = 254; return 0; }
static int n_c_reset_flick_y(UltVm *vm) { NEED_ENT(vm); ult_ext(E(vm))->pad.flick[1] = 254; return 0; }
static int n_fu_yoshi_egg_time_mul(UltVm *vm) { a64_retf(vm, 1.0F); return 0; }
// ref: FighterUtil::check_cliff_separated(boma): the Edit stage's ledge pieces coming apart; none of ours
static int n_fu_cliff_separated(UltVm *vm) { vm->x[0] = 0; return 0; }
// ref: sv_kinetic_energy::is_cliff_ground_trans(lua, energy) -> bool on the lua stack
static int n_sv_ke_cliff_ground_trans(UltVm *vm)
{
    NEED_ENT(vm);
    sv_ret(CX(vm), (UltLuaVal){ L2C_BOOL, 0, ult_cliff_ground_trans(W(vm), E(vm)) });
    vm->x[0] = 1;
    return 0;
}
// ref: HitModule::set_whole(boma, status, 0): the whole body's hit status (HIT_STATUS_NORMAL 0, INVINCIBLE 1, XLU 2, OFF 3)
// ref: HitModule::get_whole(boma, group) -> HitStatus: the whole body's status (0 normal, 1 invincible, 2 xlu, 3 off); Kazuya's Rage Drive reads it of the fighter it holds before it sets the status
// the script asks for (fn_28850, claim ult.demon.rage-drive)
static int n_hit_get_whole(UltVm *vm)
{
    NEED_ENT(vm);
    s32 s = (s32)E(vm)->hit.body.state - (s32)SM_HURT_NORMAL;
    vm->x[0] = (u64)(s >= 0 && s <= 3 ? s : 0);
    return 0;
}
static int n_hit_set_whole(UltVm *vm)
{
    NEED_ENT(vm);
    ult_ext(E(vm))->whole_lua = 1;   // (the status code manages the whole-body status itself: the motion list's xlu window no longer overwrites it; claim ult.hit.whole-lua)
    E(vm)->hit.body.state = (u8)(SM_HURT_NORMAL + (vm->x[1] & 3));
    return 0;
}
// ref: HitModule::set_xlu_global(boma, group): the whole body is intangible (the swallowed fighter's SWALLOWED_THROWN: body state intangible and timed 2 through the Inhale's spit, sp_dedede_inhale_hit 404;
// claim ult.dedede.swallow-xlu)
static int n_hit_set_xlu_global(UltVm *vm)
{
    NEED_ENT(vm);
    HitBody *b = &E(vm)->hit.body;
    b->timed = (u8)(SM_HURT_NORMAL + 2);
    return 0;
}
// ref: HitModule::set_xlu_frame_global(boma, frames, group): the body is intangible (XLU) for that many frames (0 ends it)
static int n_hit_set_xlu_frame(UltVm *vm)
{
    NEED_ENT(vm);
    HitBody *b = &E(vm)->hit.body;
    b->intangible = (s32)vm->x[1];
    // (the record of the status's first tick already shows it: Fox's CliffWait after the dummy's flight, sp_mario_up 538)
    b->timed = (u8)(SM_HURT_NORMAL + (b->intangible > 0 ? 2 : b->invincible > 0 ? 1 : 0));
    return 0;
}
// ref: sv_fighter_util::adjust_joint_pos_change_motion(lua, joint): keep the joint where it is across the next change_motion
static int n_svf_adjust_joint(UltVm *vm)
{
    NEED_ENT(vm);
    ult_cliff_adjust_begin(W(vm), E(vm), vm->x[1] & 0xFFFFFFFFFFull);
    return 0;
}

// ref: GroundModule::is_ottotto(boma, f32 d): the floor ends less than d ahead of a grounded fighter
static int n_g_is_ottotto(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = ult_is_ottotto(W(vm), E(vm), vm->v[0].f[0]);
    return 0;
}

// ref: GroundModule::is_ottotto_lr(boma, f32 lr, f32 d): is_ottotto toward lr instead of the facing (Meta Knight's Dimensional Cape with the stick held,
// lua2cpp_metaknight SPECIAL_LW_ATTACK main: its STOP_X flag at a ledge). Unbound, the main aborted and the status held its motion's last frame (PB-X-ULTSIM)
static int n_g_is_ottotto_lr(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = ult_is_ottotto_lr(W(vm), E(vm), vm->v[0].f[0], vm->v[1].f[0]);
    return 0;
}

// ref: GrabModule::is_grab(boma, int id) / clear_all(boma): the grab box of that id is out this frame / every grab box off (Ganondorf's Flame Choke
// stops at an edge while its grab box is out: lua2cpp_ganon SPECIAL_S main loop); claim ult.ganon.choke-edge
static int n_grab_is_grab(UltVm *vm)
{
    NEED_ENT(vm);
    u32 id = (u32)vm->x[1];
    vm->x[0] = id < ULT_GRABBOXES && ult_ext(E(vm))->grab[id].active != 0;
    return 0;
}
static int n_grab_clear_all(UltVm *vm)
{
    NEED_ENT(vm);
    ult_hit_clear_grabs(E(vm));
    return 0;
}

// ---- FighterControlModuleImpl -------------------------------------------------------------------------------------------------

// ref: FighterControlModuleImpl::get_param_dash_s4_frame(boma): the frames after a dash's start a smash flick still makes the dash attack's smash (param)
static int n_fc_dash_s4_frame(UltVm *vm)
{
    NEED_ENT(vm);
    f32 v = ult_smash_flick(W(vm), E(vm), ULT_FLICK_S4);   // (the stick sensitivity's pick: claim ult.input.stick-sensitivity)
    if (v == 0.0F) v = ult_fp(W(vm), E(vm), "dash_s4_frame");
    // (the lua builds an L2CValue(float) from s0: the answer is a float, not x0; with x0 the compare read s0 = 0 and the dash's smash term shut on the dash's first frame, claim ult.dash.s4-frame)
    a64_retf(vm, v);
    return 0;
}

// ---- sv_* -----------------------------------------------------------------------------------------------------------------

// ref: sv_fighter_util::switch_wait_motion(L, int): which wait animation plays next, 0 for "wait", k for wait_(k + 1) (sub_wait_motion_mtrans
// maps the number back to the motion); the pick is the engine's (ult_wait_pick: a draw, or the harness's table index)
static int n_sv_switch_wait_motion(UltVm *vm)
{
    NEED_ENT(vm);
    // (the game draws on entering Wait too, but every traced entry shows "wait": the draw is the finished wait's only; claim ult.rng.wait-motion)
    // (a place re-enters Wait out of Wait, and that entry draws: sp_gekkouga_cling_hold 301 wait_2 after "wait"; the pose it blends from sets the fall's rhombus and so the tick of
    // the wall contact, claim ult.playtest.place-air)
    const UltExt *xw = ult_cext(E(vm));
    u64 kind = xw->status_frame == 0 && !(xw->prev_status == UST_WAIT && E(vm)->coll.floor_line < 0) ? ult_hash40("wait") : ult_wait_pick(W(vm), E(vm));
    s64 k = 0;
    for (int i = 2; i <= 5; i++) {
        char nm[16];
        snprintf(nm, sizeof nm, "wait_%d", i);
        if (kind == ult_hash40(nm)) k = i - 1;
    }
    if (!k && kind != ult_hash40("wait")) k = -1;
    vm->x[0] = (u64)k;   // (returned as an int, not on the lua stack)
    return 0;
}
// ref: sv_kinetic_energy::get_speed_length(L, energy id): the length of the energy's speed vector
static int n_sv_ke_speed_length(UltVm *vm)
{
    NEED_ENT(vm);
    LuaCtx *c = CX(vm);
    s32 id = (s32)as_int(sv_arg(c, 1));
    f32 l = 0.0F;
    if (id >= 0 && id < ULT_KE_COUNT) {
        const UltEnergy *g = &ult_cext(E(vm))->en[id];
        const f32 *sv = id == ULT_KE_DAMAGE || id == ULT_KE_DAMAGE_NO_STOP ? ult_energy_shown(g) : g->speed;   // (the damage energy's speed is the one it moves by this frame, the speed-up's multiplier in; the others' stay as stored, Kirby's Final Cutter sp_kirby_cutter_air 404: the tech's invalid_passive_speed (6.0) is passed by the meteor's 2.70 x 2.65, tech2_meteor90_dodge 413; claim ult.hit.meteor-reflect)
        l = sm_sqrtf(sv[0] * sv[0] + sv[1] * sv[1]);
    }
    if (g_ult_lua_trace) fprintf(g_ult_lua_trace, "  get_speed_length(energy %d) = %g\n", id, (double)l);
    sv_ret(c, (UltLuaVal){ L2C_NUM, 0, raw_f(l) });
    vm->x[0] = 1;
    a64_retf(vm, l);
    return 0;
}
// ref: sv_kinetic_energy::clear_speed_ex(L, id, ...): the energy's speed zeroed
static int n_sv_ke_clear_speed_ex(UltVm *vm)
{
    NEED_ENT(vm);
    UltEnergy *g = ke_arg(vm);
    if (g) g->speed[0] = g->speed[1] = 0.0F;
    return 0;
}
// ref: FighterWorkModuleImpl::calc_escape_air_slide_param(boma, f32): the air dodge slide's length in frames (2 x distance over the speeds' sum, cut) and
// the brake a frame it slows from the speed to the end speed by (claim ult.escape-air.slide)
static int n_fw_calc_escape_air_slide(UltVm *vm)
{
    NEED_ENT(vm);
    UltExt *x = ult_ext(E(vm));
    f32 v0, v1 = ult_pm(W(vm), E(vm), "escape_air_slide_end_speed");
    s32 n;
    ult_escape_air_slide_params(W(vm), E(vm), &v0, &n);   // (the staled speed; the length is the fresh dodge's: the call's argument is the weight, used / max)
    x->ea_time = n > 0 ? n : 1;
    x->ea_brake = (v0 - v1) / (f32)x->ea_time;
    return 0;
}
// ref: sv_information::stage_id(): the stage's id
// ref: sv_information::stage_id(): the stage's id. The StageID constants are not in the importer's lua_const (they read 0), so an id of 0 would equal every one of them (SP_Edit: Entry turns the
// hit modules off there): 1 equals none
static int n_sv_stage_id(UltVm *vm) { vm->x[0] = 1; return 0; }

// Whether the segment a .. b crosses one of the stage's lines (passable ones left out when asked)
static bool stage_segment_hits(const World *w, Vec3 a, Vec3 b, bool ignore_pass)
{
    const Stage *st = world_stage(w);
    if (!st) return false;
    const f32 d1x = b.x - a.x, d1y = b.y - a.y;
    for (s32 l = 0; l < st->nlines; l++) {
        if (stage_line_absent(st, l)) continue;
        for (s32 sgi = 0; sgi < stage_line_nsegs(st, l); sgi++) {
            if (ignore_pass && (stage_line_flags(st, l, sgi) & SM_SURF_PASS)) continue;
            Vec2 p = stage_line_vert(st, l, sgi), q = stage_line_vert(st, l, sgi + 1);
            f32 d2x = q.x - p.x, d2y = q.y - p.y;
            f32 den = d1x * d2y - d1y * d2x;
            if (den == 0.0F) continue;
            f32 t = ((p.x - a.x) * d2y - (p.y - a.y) * d2x) / den, u = ((p.x - a.x) * d1y - (p.y - a.y) * d1x) / den;
            if (t >= 0.0F && t <= 1.0F && u >= 0.0F && u <= 1.0F) return true;
        }
    }
    return false;
}

// ref: FighterPackun's msc event 0x3544447ddb (main+0xE0C0D0, the handler of the fighter's notify_event_msc_cmd; lifted): Long-Stem Strike's charge exec sends it each frame after it turns
// the pot's "rot" joint. In the ground charge (motion special_lw_charge or special_lw_fall_f) the segment from "rot" to "collision1" is tested against the stage's lines; in the air
// "throw" to "collision1". A hit raises FIGHTER_PACKUN_STATUS_SPECIAL_LW_FLAG_HIT_GROUND (0x21000010), which stops the tilt's turn: the pot lies on its side and the stalk runs
// along the floor (sp_packun_lw_tilt; PT1231b "going inside the ground"; claim ult.packun.lw-hit-ground). The air branch's second test (from "neck", scaled) is not made.
static void packun_lw_hit_ground(World *w, Entity *e)
{
    const UltChar *c = ult_char(w, e);
    const UltExt *x = ult_cext(e);
    const u64 mk = x->motion >= 0 && (u32)x->motion < c->nmotions ? c->motions[x->motion].kind & 0xFFFFFFFFFFull : 0;
    const bool ground = mk == 0x11a514d9d2ull || mk == 0x11928d91f6ull;   // (special_lw_charge, special_lw_fall_f)
    Vec3 a = e->posture.pos, b = e->posture.pos;
    if (!ult_joint_world(w, e, ground ? 0x31d39a761ull : 0x54f934137ull, &a) || !ult_joint_world(w, e, 0xaaf5ebc1full, &b)) return;   // ("rot" / "throw", "collision1")
    if (stage_segment_hits(w, a, b, ground)) (void)ult_wk_set_flag(ult_ext(e), 0x21000010u, true);
}

// ref: sv_battle_object::notify_event_msc_cmd(L, command hash, args...): the game's event hook for a command (a query for some, a log for the
// rest); the generated code pops its answer from the stack. Answers known by the command's use in lua2cpp_common (claim ult.lua.msc-events):
// 0x229a8a3811 (the ground special check: may the final smash start) no; 0x1daca540be (the appeal groups: may it start) yes. Every other
// command answers false, which is what the commands the common statuses merely log read as.
static int n_sv_notify_event(UltVm *vm)
{
    LuaCtx *c = CX(vm);
    ult_lua_trace_stack(vm, "sv_battle_object::notify_event_msc_cmd");
    u64 h = as_hash_of(sv_arg(c, 1));
    if (c->e) {   // Villager's / Isabelle's Pocket (ult_ft_murabito_art_pocket.inc)
        s32 pr = 0;
        if (ult_pocket_msc(W(vm), E(vm), h, (u64)sv_arg(c, 2).raw, as_int(sv_arg(c, 3)), &pr)) {
            sv_ret(c, (UltLuaVal){ L2C_INT, 0, (u64)(s64)pr });
            vm->x[0] = 1;
            return 0;
        }
    }
    if ((h == 0x2e03b5bcfcull || h == 0x2fd16f3e74ull) && c->e && !strcmp(ult_char(W(vm), c->e)->base.name, "link"))   // (Link's down air bound and its next box: the scripts the commands run; claim ult.link.dair-hit-speed)
        ult_call_script_single(W(vm), E(vm), h == 0x2e03b5bcfcull ? 0x16b3278aadull : 0x17cdb3cd20ull);
    if (h == 0x148e71ec03ull && c->e) ult_reflet_heal_apply(W(vm), E(vm), as_num(sv_arg(c, 2)));   // (Nosferatu's heal reaches Robin's percent; ult_ft_reflet.c, claim ult.reflet.nosferatu-heal)
    if (h == 0x265a5c1b6bull && c->e) ult_ryu_weak_branch(W(vm), E(vm), as_hash_of(sv_arg(c, 2)), as_hash_of(sv_arg(c, 3)));   // (Ryu's / Ken's light / strong normals: the first frame's event, ult_ft_ryu.c)
    if (h == 0x31b6af34a0ull && c->e && !strcmp(ult_char(W(vm), c->e)->base.name, "bayonetta")) {
        // Bullet Climax's SPECIAL_N_END main names its end motion in this command and reads SW MOTION_END_CANCEL_FRAME (0x100000B) right after, which no script writes: the C++ side fills
        // it with that motion's cancel frame. Left 0, the rate 1 / ((cancel + landing) x mul / cancel) was 0 after a landing and the end never ended (fuzzer stuck_status 486, PB-FZ-C;
        // claim ult.bayonetta.n-end-cancel, no trace)
        const UltChar *bc = ult_char(W(vm), c->e);
        const UltMotionDef *m = ult_motion_def(W(vm), c->e, ult_motion_index(bc, as_hash_of(sv_arg(c, 2)) & 0xFFFFFFFFFFull));
        if (m) (void)ult_wk_set_float(ult_ext(c->e), 0x100000Bu, (f32)m->cancel_frame);
    }
    if (h == 0x3182c12213ull && c->e && !strcmp(ult_char(W(vm), c->e)->base.name, "ness")) ult_ness_yoyo_generate(W(vm), E(vm));   // (the smash start's init makes the yo-yo; ult_article_scripted.inc, claim ult.ness.yoyo-hit)
    if (h == 0x22fdcf904aull && c->e) ult_cloud_limit_charge(W(vm), E(vm));   // (Cloud's SPECIAL_LW_CHARGE sub status, each frame: the Limit Gauge's charge, ult_meters.c; claim ult.cloud.limit-charge)
    if (h == 0x37b6ecdcecull) ult_article_palutena_reserve(W(vm), E(vm));   // (Palutena's SPECIAL_S makes the reserve of the flame; claim ult.palutena.flame)
    if (h == 0x2edc251ef8ull && c->e) ult_special_catch_command(W(vm), E(vm), (u32)as_int(sv_arg(c, 2)), (s32)as_int(sv_arg(c, 3)));   // (the holder of a special catch sends the held fighter to a status: Flame Choke's DAMAGE_FALL; ult_catch_special.c)
    if ((h == 0x31697c2b98ull || h == 0x32e468d950ull) && c->e) (void)ult_special_catch_air(W(vm), E(vm), h == 0x32e468d950ull, as_hash_of(sv_arg(c, 3)));   // (Flame Choke in the air: the victim's FALL / END statuses; ult.ganon.choke-air-victim)
    if (h == 0x311ea24094ull && c->e) {   // THROW_KIRBY's init (Charizard's and Meta Knight's up throw): the held fighter is thrown with the motion named in the third argument (claim ult.catch.throw-kirby)
        const UltExt *gx = ult_cext(E(vm));
        if (gx->catch_target >= 0 && gx->catch_target < W(vm)->nentities && entity_peer(&W(vm)->entities[gx->catch_target], E(vm))) {
            Entity *gv = &W(vm)->entities[gx->catch_target];
            ult_change_status(W(vm), gv, UST_THROWN);
            ult_change_motion(W(vm), gv, ult_thrown_motion(W(vm), gv, as_hash_of(sv_arg(c, 3))), 0.0F, 1.0F);
        }
    }
    if (h == 0x322aadfea5ull && c->e && c->e->kind == SM_KIND_FIGHTER) {
        // King Dedede's SPECIAL_N_EAT_TURN (0x1EF, air 0x1F0) main sends this with false (the eaten fighter's event, also sent by EAT_WAIT, and by the ends with true) on its first frame, and the game's facing is the
        // other one from that record; no lua of the turn reverses it (the C++ side does). Without it the turn played and he faced the old way after it (the 2026-12-19 playtest;
        // sp_dedede_inhale_turn 481 / 561; claim ult.dedede.eat-turn). Kirby's own inhale turn is not sampled.
        const char *fn = ult_char(W(vm), c->e)->base.name;
        bool ok1 = false, ok2 = false;
        char k1[80], k2[80];
        snprintf(k1, sizeof k1, "FIGHTER_%s_STATUS_KIND_SPECIAL_N_EAT_TURN", !strcmp(fn, "dedede") ? "DEDEDE" : "-");
        snprintf(k2, sizeof k2, "%s_AIR", k1);
        const u32 s1 = ult_lua_cval(k1, &ok1), s2 = ult_lua_cval(k2, &ok2);
        const s32 st = ult_cext(c->e)->status;
        const UltLuaVal on = sv_arg(c, 2);   // (main sends false, the end true)
        if (((ok1 && (u32)st == s1) || (ok2 && (u32)st == s2)) && !(on.type == L2C_BOOL && on.raw)) c->e->posture.facing = -c->e->posture.facing;
    }
    if (h == 0x31dbed6513ull && c->e) ult_special_catch_throw(W(vm), E(vm));   // (the holder throws the held fighter: Koopa Klaw's landing; its Thrown status, then the hit)
    if (h == 0x21bfbd3f83ull && c->e) {   // the tread jump's area test (sub_transition_group_check_air_tread_jump; ult_tread.c, claim ult.tread-jump.trigger)
        UltLuaVal na = sv_arg(c, 2);   // (the NO_TRIGGER form passes a true: the victims that can be stomped without a press are special statuses, none is modelled)
        sv_ret(c, (UltLuaVal){ L2C_BOOL, 0, (u64)(!(na.type == L2C_BOOL && na.raw) && ult_tread_check(W(vm), E(vm))) });
        vm->x[0] = 1;
        return 0;
    }
    if (h == 0x21c851bcd6ull) ult_article_pacman_throw(W(vm), E(vm));
    // (SPECIAL_N's end counts Pac-Man's fruits still out into STATUS_SPECIAL_N_WORK_INT_TARGET_NUM (0x11000006): at param_special_n target_max_num (1) the start
    // goes to SPECIAL_N_CANCEL, not the hold; sp_pacman_fruit_c 568 with the Galaxian out. claim ult.pacman.fruit-target)
    if (h == 0x27becd9186ull && c->e) (void)ult_wk_set_int(ult_ext(E(vm)), 0x11000006u, ult_article_pacman_fruit_out(W(vm), E(vm)) ? 1 : 0);
    if (h == 0x29c7b4395full && c->e) ult_article_pacman_eat(W(vm), E(vm));   // (Pac-Man reaches the Power Pellet; claim ult.pacman.pellet-eat)
    if (h == 0x3544447ddbull && c->e && c->e->kind == SM_KIND_FIGHTER && ult_char(W(vm), c->e)->own_agent == ult_hash40("packun")) packun_lw_hit_ground(W(vm), c->e);   // (Long-Stem Strike's ground touch)
    if (h == 0x2e70a9644cull && c->e) ult_article_packun_ball_event(W(vm), E(vm), (s32)as_int(sv_arg(c, 2)));   // (Piranha Plant's SPECIAL_N_WAIT sends the spike ball to its WAIT; claim ult.packun.ball-wait)   // (Pac-Man's SPECIAL_N_SHOOT throws the held fruit; claim ult.pacman.key-throw)
    // 0x332821fba4: the ground special check of a fighter with its own N check (Villager's Pocket, Little Mac's Straight Lunge, Shulk's Monado Arts): may the neutral special start;
    // the code unables CONT_SPECIAL_N when it answers false, and the traces enter the special (claim ult.lua.msc-events)
    bool ice = false;
    f32 darg = as_num(sv_arg(c, 2));
    if (c->e && h == 0x254341e6cfull) {   // (a command to the partner through the link: ult_nana_command)
        ult_nana_command(W(vm), E(vm), as_hash_of(sv_arg(c, 3)), as_hash_of(sv_arg(c, 4)));
        sv_ret(c, (UltLuaVal){ L2C_BOOL, 0, 1 });
        vm->x[0] = 1;
        return 0;
    }
    if (c->e && h == 0x278468a5ebull) {   // (the partner's status kind, -1 when there is none: Popo's SPECIAL_HI asks it before it lets Nana go; claim ult.nana.belay-place)
        Entity *o = ult_nana_partner(W(vm), E(vm));
        sv_ret(c, (UltLuaVal){ L2C_INT, 0, (u64)(s64)(o ? ult_ext(o)->status : -1) });
        vm->x[0] = 1;
        return 0;
    }
    if (c->e && ult_nana_msc(W(vm), E(vm), h, &darg, &ice)) {   // (the Ice Climbers' commands about each other: ult_nana.c)
        if (g_ult_lua_trace) fprintf(g_ult_lua_trace, "  msc 0x%llx -> %d\n", (unsigned long long)h, ice);
        sv_ret(c, (UltLuaVal){ L2C_BOOL, 0, (u64)ice });
        vm->x[0] = 1;
        return 0;
    }
    if (h == 0x27b8f55c7full && c->e && !strcmp(ult_char(W(vm), c->e)->base.name, "rosetta")) ult_tico_command(W(vm), c->e, as_hash_of(sv_arg(c, 2)), as_num(sv_arg(c, 3)));   // (the Luma's commands; claim ult.tico.shot-command)
    if (h == 0x1ee29e412full) {   // Bury's init asks it for a number (the rank term of the clatter time, 15 x (3 - answer)): 0 reproduces the 137.46-tick clatter of sp_donkey_side (claim ult.dk.headbutt-bury)
        sv_ret(c, (UltLuaVal){ L2C_INT, 0, 0 });
        vm->x[0] = 1;
        return 0;
    }
    s64 r = h == 0x1daca540beull || h == 0x332821fba4ull;
    // 0x27b8f55c7f: Rosalina's pre of SPECIAL_N asks whether the Luma is with her (the answer false sends it straight to the Luma-less shot, 483); she starts with it (claim ult.rosetta.luma-asked)
    if (h == 0x27b8f55c7full && c->e && !strcmp(ult_char(W(vm), c->e)->base.name, "rosetta")) r = ult_tico_with(W(vm), c->e);   // (false while it is free after a shot: RETURN calls it back, claim ult.tico.free)
    // a copying Kirby's Luma Shot: his own pre makes his Luma missile (GENERATE_ARTICLE_ROSETTATICOMISSILE) and asks it the same; it answers (sp_kirby_copy_rosetta 541: the game's
    // ROSETTA_SPECIAL_N 680, not the Luma-less RETURN 683; PB-U-KIRBY, claim ult.kirby.copy-luma)
    if (h == 0x27b8f55c7full && c->e) {
        const UltChar *kd = ult_kirby_donor(W(vm), c->e);
        if (kd && !strcmp(kd->base.name, "rosetta")) r = 1;
    }
    sv_ret(c, (UltLuaVal){ L2C_BOOL, 0, (u64)r });
    vm->x[0] = 1;
    return 0;
}

// ref: sv_item::create_item_init_normal_safe_pos(kind, variation, owner id, pos, speed, lr, owner object): R.O.B.'s SPECIAL_LW_END makes the rolling Gyro item (ITEM_KIND_ROBOTGYRO) when the script's
// SHOOT flag is set. Items are not simulated: the Gyro article stands for it (ult_ft_robot_art.inc, claim ult.robot.gyro-throw); the answer 0 (no item) skips the lua's setup of the item.
void ult_robgyro_throw(World *w, Entity *owner);
static int n_sv_item_create(UltVm *vm)
{
    NEED_ENT(vm);
    ult_robgyro_throw(W(vm), E(vm));
    vm->x[0] = 0;
    return 0;
}
// ref: sv_module_access::item(L, MA_MSC_*...): item! — the fighter's item queries and commands: the held item's traits, its throw, its wait motion and whether an item can be picked
// up; the other queries answer false.
static int n_sv_item(UltVm *vm)
{
    NEED_ENT(vm);
    ult_lua_trace_stack(vm, "sv_module_access::item");
    // MA_MSC_ITEM_CHECK_HAVE_ITEM_TRAIT (5), trait: the held item's traits hold all the asked ones (the bomb is ITEM_TRAIT_FLAG_THROW_BOMB, 0x10008: a throw, no shoot)
    bool r = false;
    if (as_int(sv_arg(CX(vm), 1)) == 5 && ult_item_held(W(vm), E(vm))) {
        u32 t = (u32)as_int(sv_arg(CX(vm), 2));
        r = (0x10008u & t) == t;
    }
    // MA_MSC_CMD_ITEM_IS_GET_PICKABLE_ITEM (0x22): an item lies in reach (the attack group's ITEM_LIGHT_PICKUP gate, with get_pickable_item_size; claim ult.item.pickup-reach)
    if (as_int(sv_arg(CX(vm), 1)) == 0x22) r = ult_item_pickable(W(vm), E(vm));
    // MA_MSC_ITEM_THROW (7, angle, speed, power, ...): the held Burst Grenade is let go (sp_sheik_art 492; claim ult.sheik.burstgrenade)
    if (as_int(sv_arg(CX(vm), 1)) == 7 && ult_item_held(W(vm), E(vm))) ult_item_throw_angle(W(vm), E(vm), as_num(sv_arg(CX(vm), 2)), as_num(sv_arg(CX(vm), 3)));
    // MA_MSC_CMD_ITEM_THROW_DROP_ITEM (0x2A, power): the Z-drop (sub_AIRChkDropItemImm): the held item let go in place (claim ult.item.zdrop)
    if (as_int(sv_arg(CX(vm), 1)) == 0x2A && ult_item_held(W(vm), E(vm))) (void)ult_item_drop(W(vm), E(vm));
    // MA_MSC_CMD_ITEM_WAIT_MOTION_KIND (0x19): the motion a fighter waits in with the held item (the bomb: wait_item; sp_toonlink_bomb's 21 ticks between the pull and the throw)
    if (as_int(sv_arg(CX(vm), 1)) == 0x19) {
        const Entity *hit = ult_item_held(W(vm), E(vm));   // (a held Metal Blade keeps the plain wait: sp_item_rockman_blade_pickup 438; Diddy's banana too, sp_diddy_banana_throw 584)
        sv_ret(CX(vm), (UltLuaVal){ L2C_HASH, 0, hit && hit->art.kind != ULT_WK_ROCKMAN_METALBLADE && hit->art.kind != ULT_WK_DIDDY_BANANA ? ult_h40("wait_item") : 0 });
        vm->x[0] = 1;
        return 0;
    }
    sv_ret(CX(vm), (UltLuaVal){ L2C_BOOL, 0, r });
    vm->x[0] = 1;
    return 0;
}


// ---- the attack statuses (phase 5) ---------------------------------------------------------------------------------------

s32 ult_attack_air_kind(World *w, Entity *e);

// ref: MotionModule::is_looped(boma): a looping motion wrapped this frame (the rapid jab's counting)
static int n_m_is_looped(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = ult_cext(E(vm))->motion_looped != 0;
    return 0;
}

// ref: MotionModule::is_flip(boma): the motion plays mirrored. A fighter whose param_motion `flip` is set mirrors its model to face left (claim ult.anim.flip:
// Ryu, Ken, Mario ...), so its motion is flipped while its pose faces left (ult_pose_lr). Ryu's and Ken's Tatsumaki pick RYU_TATSUMAKI_WIND_L by it (lua2cpp_ryu
// +0x2f904: the game asks _L facing left, sp_ryu_hit 334; it read 0 and asked _R). Claim ult.motion.is-flip (PB-E5-RYU).
static int n_m_is_flip(UltVm *vm)
{
    NEED_ENT(vm);
    const Entity *e = E(vm);
    vm->x[0] = ult_pose_flips(W(vm), e) && ult_pose_lr(W(vm), e, ult_cext(e)->motion, e->posture.facing) < 0;
    return 0;
}

// ref: CatchModule::set_catch(boma, kind): the catch boxes' mode (the engine's own catch phase, ult_grab_phase, does the contact)
// ref: PhysicsModule::set_ik / ModelModule::clear_joint_srt: the arms' IK and the joint overrides (presentation; the pose is the engine's)
// ref: PhysicsModule::get_ik_end_joint_id(boma, slot): the IK chain's end joint (read by the IK release, which the sim doesn't run)
static int n_catch_nop(UltVm *vm) { (void)vm; return 0; }

// ref: LinkModule::get_node_object_id(boma, node): the battle object id linked on the node; LINK_NO_CAPTURE (0) is the fighter this one holds
static int n_link_node_object_id(UltVm *vm)
{
    NEED_ENT(vm);
    const UltExt *x = ult_cext(E(vm));
    vm->x[0] = vm->x[1] == 0 && x->catch_target >= 0 ? LUA_OBJID(x->catch_target) : 0x50000000u;   // (BATTLE_OBJECT_ID_INVALID)
    return 0;
}
// ref: sv_battle_object::module_accessor(id) / category(id): the object's accessor (the fake boma of ult_lua.c boma_hook) and its category
static int n_sv_bo_module_accessor(UltVm *vm)
{
    NEED_ENT(vm);
    LuaCtx *c = CX(vm);
    if (vm->x[0] >= 0x50000000u && vm->x[0] <= 0x5000FFFFu) {   // the C++ call, module_accessor(unsigned id) -> the accessor pointer in x0 (Steve's rider reads the cart's work: claim ult.lua.object-accessor)
        u32 id = (u32)vm->x[0] - 0x50000001u;
        vm->x[0] = id < LUA_NBOMA && id < (u32)c->w->nentities ? c->boma + 0x200 * (1 + id) : 0;
        return 0;
    }
    u32 k = (u32)as_int(sv_arg(c, 1)) - 0x50000001u;
    sv_ret(c, (UltLuaVal){ L2C_PTR, 0, k < LUA_NBOMA && k < (u32)c->w->nentities ? c->boma + 0x200 * (1 + k) : 0 });
    vm->x[0] = 1;
    return 0;
}
static int n_sv_bo_category(UltVm *vm)
{
    NEED_ENT(vm);
    LuaCtx *c = CX(vm);
    if (vm->x[0] >= 0x50000000u && vm->x[0] <= 0x5000FFFFu) {   // the C++ call, category(unsigned id) -> w0 (Kirby's spit asks which kind of object the held one is; claim ult.kirby.copy-setup)
        u32 id = (u32)vm->x[0] - 0x50000001u;
        vm->x[0] = id < (u32)c->w->nentities && c->w->entities[id].kind != SM_KIND_FIGHTER ? 1u : 0u;
        return 0;
    }
    u32 k = (u32)as_int(sv_arg(c, 1)) - 0x50000001u;
    sv_ret(c, (UltLuaVal){ L2C_INT, 0, k < (u32)c->w->nentities && c->w->entities[k].kind != SM_KIND_FIGHTER ? 1 : 0 });   // (FIGHTER 0, WEAPON 1)
    vm->x[0] = 1;
    return 0;
}

// ref: CatchModule::capture_object_id(boma, bool) -> u32: the battle object id of the fighter this one holds (BATTLE_OBJECT_ID_INVALID none); Min Min's CATCH_PULL asks it
static int n_catch_capture_object_id(UltVm *vm)
{
    NEED_ENT(vm);
    const UltExt *x = ult_cext(E(vm));
    vm->x[0] = x->catch_target >= 0 ? LUA_OBJID(x->catch_target) : 0x50000000u;
    return 0;
}

// ref: CatchModule::is_catch(boma): a fighter is held
static int n_catch_is_catch(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = ult_cext(E(vm))->catch_target >= 0;
    return 0;
}
// ref: CatchModule::capture_pos_x_diff(boma) -> f32: the held fighter's distance from the holder along x; CatchCont asks it against catch_attack_distance x the scale (Samus's pummel
// only reaches a fighter within 17: the grapple holds Fox 12.7 away; claim ult.samus.grapple-pull)
static int n_catch_capture_pos_x_diff(UltVm *vm)
{
    NEED_ENT(vm);
    const Entity *e = E(vm);
    const UltExt *x = ult_cext(e);
    f32 d = 0.0F;
    if (x->catch_target >= 0 && x->catch_target < CX(vm)->w->nentities) {
        d = CX(vm)->w->entities[x->catch_target].posture.pos.x - e->posture.pos.x;
        if (d < 0.0F) d = -d;
    }
    a64_retf(vm, d);
    return 0;
}
// ref: LinkModule::send_event_nodes_throw(boma, node joint hash, thrown motion hash, bool, hit group, hit no, motion rate): the fighters linked on the
// capture node are thrown: their Thrown status with that motion (thrown_f / _b / _hi / _lw; sub_throw_uniq_process_init). Another game's
// fighter keeps its captured pose on the throw joint until the throw's hit (sm_xhit.h).
static int n_link_send_event_nodes_throw(UltVm *vm)
{
    NEED_ENT(vm);
    World *w = W(vm);
    Entity *g = E(vm);
    const UltExt *x = ult_cext(g);
    if (x->catch_target < 0 || x->catch_target >= w->nentities) return 0;
    Entity *v = &w->entities[x->catch_target];
    if (!entity_peer(v, g)) return 0;   // (or ours on a split's other side: the boundary's, research/crossgame.md §18.12)
    u64 k = vm->x[2] & 0xFFFFFFFFFFull;   // (the thrown motion's name: thrown_f / _b / _hi / _lw)
    if (ult_special_shoulder_thrown(w, v, k)) return 0;   // (Donkey Kong's cargo throw: SHOULDERED_DONKEY_THROWN runs its own lua, ult.dk.cargo)
    ult_change_status(w, v, UST_THROWN);
    if (k != 0x7fb997a80ull) ult_change_motion(w, v, ult_thrown_motion(w, v, k), 0.0F, 1.0F);   // ("invalid": the held fighter's motion goes on, Falcon Dive's throw)
    else if (ult_master_thrown_motion(w, v)) return 0;   // (the fighter let go of Byleth's whip: status_end_CaptureMasterSword names its thrown motion, ult_ft_master.c)
    return 0;
}

// ref: sv_fighter_util::is_body_up(L): the fighter lies face up (the tumble's roll angle decides it in the game; the engine keeps no roll angle:
// a fighter launched toward its facing side lands on its back, claim ult.damage.body-up; Switch trace hits_tumble_land: Fox facing right, up-smashed
// to the left (-0.55, 4.5), lands face down (down_bound_d), so the rule is the other way round than the first guess)
static int n_sv_is_body_up(UltVm *vm)
{
    NEED_ENT(vm);
    const UltExt *x = ult_cext(E(vm));
    // (the game's function returns a bool in x0, which sub_is_body_up reads: it pushes nothing on the lua stack. The first version answered
    // true whatever it decided.)
    vm->x[0] = (x->dlog.speed[0] * (f32)E(vm)->posture.facing) > 0.0F ? 1 : 0;
    // ref: sv_fighter_util::is_body_up (main+0x227f540), read from the code: the sign of lr x ((clavicleL.x + clavicleR.x) / 2 - hip.x) is negative, the joints in global places (Robin, kind 55:
    // waist / footL / footR and -lr); the pose of the tumble decides, not a roll angle (claim ult.damage.body-up-joints). The launch rule above stays for a fighter whose joints are missing.
    {
        bool rf = !strcmp(ult_char(W(vm), E(vm))->base.name, "reflet");
        Vec3 a, b, c;
        // (the tumble's pose, as the model stands: the sim turns a `turn` motion's model by the status, and the DOWN being made is not a damage status yet; the status before it gives the game's
        // unmirrored pose: sp_bayonetta_abha 443, tech3_meteor_p60 434; claim ult.damage.body-up-joints)
        UltExt *xm = ult_ext(E(vm));
        s32 st_was = xm->status;
        if (xm->prev_status >= UST_DAMAGE && xm->prev_status <= UST_DAMAGE_FALL && (st_was < UST_DAMAGE || st_was > UST_DAMAGE_FALL)) xm->status = xm->prev_status;
        bool got = ult_joint_world(W(vm), E(vm), ult_h40(rf ? "waist" : "hip"), &a) && ult_joint_world(W(vm), E(vm), ult_h40(rf ? "footl" : "claviclel"), &b) &&
                   ult_joint_world(W(vm), E(vm), ult_h40(rf ? "footr" : "clavicler"), &c);
        xm->status = st_was;
        if (got) {
            f32 lr = (f32)E(vm)->posture.facing * (rf ? -1.0F : 1.0F);
            // (after a meteor's floor bounce the game's tumble roll (set_damage_fly_angle's rotation, which the sim keeps for the meteor status only) decides, and the launch rule is the one that fits: tech2_meteor90_base 445, a
            // launch away from the facing lands face down; another tumble's bounce keeps the pose rule, tech3_meteor_p60 434; claim ult.hit.meteor-reflect)
            if (!(x->prev_status == UST_DAMAGE_FLY_REFLECT_D && ULT_DLOG_METEOR(&x->dlog))) vm->x[0] = lr * ((b.x + c.x) * 0.5F - a.x) < 0.0F ? 1 : 0;
        }
    }
    return 0;
}
// ref: AreaModule::is_exist_area_instance(boma, area kind): an area (the item pickup's) exists: none
static int n_area_is_exist(UltVm *vm) { vm->x[0] = 0; return 0; }

// ref: ControlModule::get_trigger_count(boma, button) / get_trigger_count_prev: the frames since the button's last trigger (255 = never) and the gap
// between that trigger and the one before it (the tech's input window: sub_check_passive_button; claim ult.input.trigger-count, unverified)
static int n_c_trigger_count(UltVm *vm)
{
    NEED_ENT(vm);
    const UltPad *p = &ult_cext(E(vm))->pad;
    u32 b = (u32)vm->x[1] & 0xFF;
    vm->x[0] = b < 8 && (p->trig_seen >> b & 1) ? p->trig_age[b] : 255;
    return 0;
}
static int n_c_trigger_count_prev(UltVm *vm)
{
    NEED_ENT(vm);
    const UltPad *p = &ult_cext(E(vm))->pad;
    u32 b = (u32)vm->x[1] & 0xFF;
    vm->x[0] = b < 8 ? p->trig_gap[b] : 255;
    return 0;
}
// ref: FighterUtil::is_touch_passive_ground(boma, flag): the floor (GROUND_TOUCH_FLAG_DOWN) the tech lands on is under the fighter
static int n_fu_touch_passive_ground(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = (vm->x[1] & 8) != 0 && E(vm)->situation == SM_GROUND;
    return 0;
}
// ref: FighterUtil::get_opponent_fighter_num(boma, bool): the fighters of the other teams (Robin's Nosferatu picks the serial hit frame of its drain by it: 2 fighters in the match is
// "opponents + 1 == 2"; claim ult.reflet.nosferatu-drain)
static int n_fu_opponent_num(UltVm *vm)
{
    NEED_ENT(vm);
    int n = 0;
    for (s32 i = 0; i < W(vm)->nentities; i++) {
        const Entity *o = &W(vm)->entities[i];
        if (o != E(vm) && o->kind == SM_KIND_FIGHTER && o->game == SM_GAME_ULTIMATE) n++;
    }
    vm->x[0] = (u64)n;
    return 0;
}
// ref: ControlModule::is_stick_side(boma): the stick points more to the side than up or down
static int n_c_is_stick_side(UltVm *vm)
{
    NEED_ENT(vm);
    const UltPad *p = &ult_cext(E(vm))->pad;
    vm->x[0] = sm_absf(p->stick[0]) >= sm_absf(p->stick[1]);
    return 0;
}
// ref: GroundModule::get_touch_flag(boma): GROUND_TOUCH_FLAG_* of the sides touched (as GroundModule::is_touch)
static int n_g_touch_flag(UltVm *vm)
{
    NEED_ENT(vm);
    const Entity *e = E(vm);
    u32 t = 0;
    if ((e->coll.mask_curr | e->coll.mask_stat) & SM_COLL_CEIL) t |= 1;   // (the contact of the last step, not the latched line ids: n_g_is_touch)
    t |= ult_wall_touch(W(vm), e);   // (the sides as n_g_is_touch)
    if (e->situation == SM_GROUND) t |= 8;
    vm->x[0] = t;
    return 0;
}
// ref: GroundModule::get_touch_pos(boma, flag) -> const Vector2f*: where the side touches. A pointer to two floats (Steve's glide end reads them through it, SPECIAL_HI_GLIDING end
// at 0x1b8c0). Airborne in the glide it is the rhombus's down corner on the floor (claim ult.pickel.glide-crash); otherwise the fighter's feet (effects only).
static int n_g_touch_pos(UltVm *vm)
{
    NEED_ENT(vm);
    Entity *e = E(vm);
    f32 v[2] = { e->posture.pos.x, e->posture.pos.y };
    Vec2 wp;
    if (((u32)vm->x[1] == 2 || (u32)vm->x[1] == 4) && ult_wall_touch_pos(W(vm), e, (u32)vm->x[1], &wp)) v[0] = wp.x, v[1] = wp.y;   // (a wall side: where its corner meets the wall, ult_wall.c)
    else if (ult_pickel_glide_shape(W(vm), e)) {
        Diamond d = ult_air_rhombus(W(vm), e);   // (the engine has set the fighter on the floor by the rhombus's bottom)
        v[0] += (d.left + d.right) * 0.5F;
        if (e->situation == SM_AIR) v[1] += d.bottom;   // (the engine has put an airborne fighter's rhombus on the floor; a landed one is at it)
    }
    // PT1230 (claim ult.vfx.bury-soil-stands): a buried fighter's ground contact is the floor it is sunk into, not its sunk place: GroundModule::set_offset_y moves the
    // body down and leaves the ground correction (and its touch point) on the floor. sub_update_bury_effect puts SYS_MERIKOMI at this point every frame
    // (EffectModule set_pos), so with the sunk place the mound stood 5 units under the floor, out of sight; the game's soil stays on the floor (y 0.0103).
    else if ((u32)vm->x[1] == 8 && (ult_cext(e)->status == 200 || ult_cext(e)->status == 201) && ult_cext(e)->elec_reaction > 0.0F) v[1] += ult_cext(e)->elec_reaction;
    u64 a = a64_alloc(vm, 16);
    a64_wr(vm, a, v, sizeof v);
    vm->x[0] = a;
    return 0;
}
// ref: GroundModule::get_right_pos / get_left_pos / get_down_pos(boma) -> Vector2f in q0: the corners of the fighter's ground rhombus (Bury's sink stops where the side corners are, less the
// scale: claim ult.dk.headbutt-bury). The shape is the airborne rhombus of the pose (ult_air_rhombus: the side corners at half the height of the highest jostle node).
static int n_g_rhombus_corner(UltVm *vm, int which)
{
    NEED_ENT(vm);
    Entity *e = E(vm);
    Diamond d = ult_air_rhombus(W(vm), e);
    vm->v[0].d[0] = 0;
    vm->v[0].d[1] = 0;
    vm->v[0].f[0] = e->posture.pos.x + (which == 0 ? d.right : which == 1 ? d.left : 0.0F);
    vm->v[0].f[1] = e->posture.pos.y + (which == 2 ? d.bottom : d.side_y);
    return 0;
}
static int n_g_right_pos(UltVm *vm) { return n_g_rhombus_corner(vm, 0); }
static int n_g_left_pos(UltVm *vm) { return n_g_rhombus_corner(vm, 1); }
static int n_g_down_pos(UltVm *vm) { return n_g_rhombus_corner(vm, 2); }
// ref: sv_math::powf(f32, f32): the power; integer exponents only (the tech's rate curve), another exponent gives 1
static int n_sv_powf(UltVm *vm)
{
    f32 a = a64_f(vm, 0), b = a64_f(vm, 1), r = 1.0F;
    s32 n = (s32)b;
    if ((f32)n == b && n >= 0 && n < 64)
        for (s32 i = 0; i < n; i++) r *= a;
    a64_retf(vm, r);
    return 0;
}
// ref: BattleObjectManager::is_active_find_battle_object(manager, id): the object (a fighter by LUA_OBJID) is in play
static int n_bom_is_active(UltVm *vm)
{
    NEED_ENT(vm);
    u32 k = (u32)vm->x[1] - 0x50000001u;
    vm->x[0] = k < (u32)W(vm)->nentities && W(vm)->entities[k].kind == SM_KIND_FIGHTER;
    return 0;
}
// ref: ControlModule::get_down_stand_fb_kind(boma): a buffered forward / back get-up input (NONE: the status reads the stick itself)
static int n_c_down_stand_fb_kind(UltVm *vm) { vm->x[0] = 0; return 0; }
// ref: ControlModule::get_attack_lw3_fb_kind(boma) -> COMMAND_ATTACK3_KIND_F 0 / _B 1: a down tilt asked with the stick behind; status_AttackLw3_common_param turns the
// fighter round on B (reverse_lr). The stick past squat_b_stick_x_min (-0.38) behind is taken for B (bracketed: 0.258 behind does not turn, 0.49 does) out of a back crawl (sp_pikachu_pbn2_crawl 521,
// sp_yoshi_pbn2_crawl 521: the down tilt faces the stick). Claim ult.attack.lw3-reverse
static int n_c_attack_lw3_fb_kind(UltVm *vm)
{
    NEED_ENT(vm);
    const Entity *e = E(vm);
    vm->x[0] = ult_cext(e)->pad.stick[0] * (f32)e->posture.facing <= ult_cp(W(vm), e, "squat_b_stick_x_min") ? 1u : 0u;   // (0.258 behind does not turn, mv2_diag_mario 1041)
    return 0;
}

// ---- more fighters' modules (phase 5, unverified: no trace) ------------------------------------------------------------------------

u32 ult_fighter_kind(World *w, Entity *e);

// ref: KineticModule::mul_speed(boma, Vector3f const&, energy id): the energy's speed (all of them for -1) scaled per axis
static int n_k_mul_speed(UltVm *vm)
{
    NEED_ENT(vm);
    f32 v[3];
    if (!a64_rd(vm, vm->x[1], v, sizeof v)) return 1;
    UltExt *x = ult_ext(E(vm));
    s32 id = (s32)vm->x[2];
    for (s32 k = 0; k < ULT_KE_COUNT; k++) {
        // (the argument is a KINETIC_ENERGY_RESERVE_ATTRIBUTE as get_sum_speed's: MAIN 1 scales every energy but the damage ones, DAMAGE 2 those; claim ult.lua.mul-speed-attribute: Simon's Uppercut
        // out of a dash carries half the dash speed, sp_simon_uphit 375: the motion energy's too)
        bool dmg = k == ULT_KE_DAMAGE || k == ULT_KE_DAMAGE_NO_STOP;
        if (id == 1 && dmg) continue;
        if (id == 2 && !dmg) continue;
        if (id >= 0 && id != 1 && id != 2 && k != id) continue;
        x->en[k].speed[0] *= v[0];
        x->en[k].speed[1] *= v[1];
    }
    return 0;
}
// ref: KineticModule::get_sum_speed(boma, id) -> Vector3f (s0, s1, s2): the summed speed of the energy asked (the whole sum for -1)
static int n_k_get_sum_speed(UltVm *vm)
{
    NEED_ENT(vm);
    f32 s[2] = { 0.0F, 0.0F };
    s32 id = (s32)vm->x[1];
    // (the argument is a KINETIC_ENERGY_RESERVE_ATTRIBUTE: ALL -1, MAIN 1, DAMAGE 2; read as an energy's index before, which gave the gravity's speed for MAIN: Jigglypuff's
    // Rollout end scales the carried speed by 0.6, sp_purin_ground 377; claim ult.lua.sum-speed-attribute)
    if (id == 2) {
        const UltExt *x = ult_cext(E(vm));
        s[0] = x->en[ULT_KE_DAMAGE].speed[0] + x->en[ULT_KE_DAMAGE_NO_STOP].speed[0];
        s[1] = x->en[ULT_KE_DAMAGE].speed[1] + x->en[ULT_KE_DAMAGE_NO_STOP].speed[1];
    } else {
        ult_sum_speed(E(vm), s);
    }
    for (int i = 0; i < 3; i++) {
        vm->v[i].d[0] = 0;
        vm->v[i].d[1] = 0;
        vm->v[i].f[0] = i < 2 ? s[i] : 0.0F;
    }
    vm->v[0].f[1] = s[1];   // (the game returns a packed Vector2f in v0's lanes: lua2cpp_marth reads `mov s0, v0.s[1]` for y; claim ult.lua.vec2-lanes)
    return 0;
}
// ref: DamageModule::set_no_reaction_mode_status(boma, mode, f32 threshold, f32, int): the damage takes no reaction while the mode is on (Incineroar's Revenge, 479). Kept in the instance floats 110 (the mode)
// and 111 (set_damage_mul_2nd, the damage multiplier of the hits taken meanwhile); consumed by ult_damage.c's revenge branch.
// The same call is every status's armour (claim ult.armor.modes): the mode (DAMAGE_NO_REACTION_MODE_*) and its threshold go to UltExt.nr_mode / nr_value, cleared with the
// status; ult_damage.c armor_hit reads them. The first float is the reaction value (REACTION_VALUE), the second the damage power (DAMAGE_POWER): Piranha Plant's charge (494's main)
// passes (3, -1, 12 = param_special_lw 0x0e093d9098, -1). The int (-1 in every call read) is not modelled.
static int n_no_reaction_mode(UltVm *vm)
{
    NEED_ENT(vm);
    UltExt *x = ult_ext(E(vm));
    (void)ult_wk_set_float(x, 110, (f32)(s32)vm->x[1]);
    const u32 mode = (u32)vm->x[1];
    x->nr_mode = (u8)(mode <= 4 ? mode : 0);
    x->nr_value = mode == 2 ? vm->v[0].f[0] : vm->v[1].f[0];
    if (g_ult_lua_trace) fprintf(g_ult_lua_trace, "  set_no_reaction_mode_status(%u, %g, %g, %d)\n", mode, (double)vm->v[0].f[0], (double)vm->v[1].f[0], (int)(s32)vm->x[2]);
    return 0;
}
// ref: DamageModule::reset_no_reaction_mode_status(boma): the status's armour off
static int n_no_reaction_reset(UltVm *vm)
{
    NEED_ENT(vm);
    UltExt *x = ult_ext(E(vm));
    (void)ult_wk_set_float(x, 110, 0.0F);
    x->nr_mode = 0;
    x->nr_value = 0.0F;
    return 0;
}
// ref: DamageModule::set_no_reaction_damage_power(boma, f32): the damage the status's armour holds against (Ryu's and Ken's Focus Attack, from its exec)
static int n_no_reaction_damage_power(UltVm *vm)
{
    NEED_ENT(vm);
    ult_ext(E(vm))->nr_value = vm->v[0].f[0];
    if (g_ult_lua_trace) fprintf(g_ult_lua_trace, "  set_no_reaction_damage_power(%g)\n", (double)vm->v[0].f[0]);
    return 0;
}
// ref: HitModule::set_defense_mul_status(boma, f32): the share of every hit's damage the fighter takes while the status lasts (Ryu's and Ken's Focus Attack strike, their Final Smash)
static int n_defense_mul_status(UltVm *vm)
{
    NEED_ENT(vm);
    ult_ext(E(vm))->def_mul = vm->v[0].f[0];
    if (g_ult_lua_trace) fprintf(g_ult_lua_trace, "  set_defense_mul_status(%g)\n", (double)vm->v[0].f[0]);
    return 0;
}
// ref: DamageModule::set_damage_mul(boma, f32): the share of every hit's damage the fighter takes (Egg Lay's egg, 0.66); kept in the instance float 112, ult_damage.c's apply_hit
static int n_dmg_mul(UltVm *vm)
{
    NEED_ENT(vm);
    (void)ult_wk_set_float(ult_ext(E(vm)), 112, vm->v[0].f[0]);
    return 0;
}
static int n_dmg_mul_2nd(UltVm *vm)
{
    NEED_ENT(vm);
    (void)ult_wk_set_float(ult_ext(E(vm)), 111, vm->v[0].f[0]);
    return 0;
}
// ref: AbsorberModule::set_status(boma, id, ShieldStatus, group): the fighter's absorber on (SHIELD_STATUS_NORMAL) or off (ult_absorber.c)
static int n_absorber_set_status(UltVm *vm)
{
    NEED_ENT(vm);
    bool ok;
    u32 normal = ult_lua_cval("SHIELD_STATUS_NORMAL", &ok);
    ult_absorber_set(W(vm), E(vm), ok && (u32)vm->x[2] == normal);
    return 0;
}
// ref: ReflectorModule::set_status(boma, id, ShieldStatus, group): the fighter's reflector on (SHIELD_STATUS_NORMAL) or off
static int n_reflector_set_status(UltVm *vm)
{
    NEED_ENT(vm);
    bool ok;
    u32 normal = ult_lua_cval("SHIELD_STATUS_NORMAL", &ok);
    ShfCtx sc = { &kUltShfOps, W(vm), E(vm), NULL, NULL };
    if (ok && (u32)vm->x[2] == normal) kUltShfOps.reflector_on(&sc);
    else E(vm)->hit.reflect.mode = 0;
    return 0;
}
// ref: sv_battle_object::is_null / is_active / kind(id): the object (a fighter by LUA_OBJID) exists / is in play / its kind (FIGHTER_KIND_*)
static int sv_obj_entity(UltVm *vm, Entity **out)
{
    LuaCtx *c = CX(vm);
    u32 k = (u32)as_int(sv_arg(c, 1)) - 0x50000001u;
    *out = k < (u32)c->w->nentities ? &c->w->entities[k] : NULL;
    return *out != NULL;
}
// ref: ArticleModule::motion_kind_2nd(boma, article, target): the article's second motion layer: none ("invalid")
static int n_art_motion_kind_2nd(UltVm *vm) { vm->x[0] = 0x7fb997a80ull; return 0; }
static int n_sv_bo_is_null(UltVm *vm)
{
    NEED_ENT(vm);
    Entity *o;
    if (vm->x[0] >= 0x50000000u && vm->x[0] <= 0x5000FFFFu) {   // the C++ call, is_null(unsigned id) -> w0 (Incineroar's fn_21910 asks it of the fighter he holds; claim ult.gaogaen.follow-hit)
        u32 id = (u32)vm->x[0] - 0x50000001u;
        vm->x[0] = id < (u32)W(vm)->nentities ? 0u : 1u;
        return 0;
    }
    sv_ret(CX(vm), (UltLuaVal){ L2C_BOOL, 0, !sv_obj_entity(vm, &o) });
    vm->x[0] = 1;
    return 0;
}
static int n_sv_bo_is_active(UltVm *vm)
{
    NEED_ENT(vm);
    Entity *o;
    if (vm->x[0] >= 0x50000000u && vm->x[0] <= 0x5000FFFFu) {   // the C++ call, is_active(unsigned id) -> w0
        u32 id = (u32)vm->x[0] - 0x50000001u;
        vm->x[0] = id < (u32)W(vm)->nentities && W(vm)->entities[id].kind == SM_KIND_FIGHTER;
        return 0;
    }
    sv_ret(CX(vm), (UltLuaVal){ L2C_BOOL, 0, sv_obj_entity(vm, &o) && o->kind == SM_KIND_FIGHTER });
    vm->x[0] = 1;
    return 0;
}
// ref: sv_battle_object::pos(unsigned id) -> Vector3f: the object's place (the rebound code of the jab / down tilt statuses compares the attacker's x with the fighter it hit: attack_100_rebound_distance,
// attack_lw3_rebound_distance; claim ult.sword.rebound-pos). An id that names no entity answers the origin.
static int n_sv_bo_pos(UltVm *vm)
{
    NEED_ENT(vm);
    u32 id = (u32)vm->x[0] - 0x50000001u;
    Vec3 p = id < (u32)W(vm)->nentities ? W(vm)->entities[id].posture.pos : v3(0, 0, 0);
    return ret_vec3(vm, p);
}
static int n_sv_bo_kind(UltVm *vm)
{
    NEED_ENT(vm);
    Entity *o;
    if (vm->x[0] >= 0x50000000u && vm->x[0] <= 0x5000FFFFu) {   // the C++ call, kind(unsigned id) -> the fighter kind in w0 (lua2cpp_popo's rebirth init and flip code ask G.OBJECT_ID which climber it is; claim ult.popo.rebirth-diff)
        u32 id = (u32)vm->x[0] - 0x50000001u;
        o = id < (u32)W(vm)->nentities ? &W(vm)->entities[id] : NULL;
        vm->x[0] = o && o->kind == SM_KIND_FIGHTER && o->game == SM_GAME_ULTIMATE ? ult_fighter_kind(W(vm), o) : 0xFFFFFFFFu;
        return 0;
    }
    u32 k = sv_obj_entity(vm, &o) && o->kind == SM_KIND_FIGHTER && o->game == SM_GAME_ULTIMATE ? ult_fighter_kind(W(vm), o) : 0xFFFFFFFFu;
    sv_ret(CX(vm), (UltLuaVal){ L2C_INT, 0, k });
    vm->x[0] = 1;
    return 0;
}
// ref: FighterSpecializer_Pikmin::hold_pikmin(module, int): Olimar takes the next Pikmin of his party in hand and raises FIGHTER_PIKMIN_STATUS_SPECIAL_S_FLAG_IS_HOLD (0x2100000E): the throw
// then plays at rate 1 and its THROW flag comes at frame 9 (sp_pikmin_ground 489). The party is full at the start of a match (the Pikmin are not modelled; claim ult.pikmin.party-full)
static int n_pikmin_hold(UltVm *vm)
{
    NEED_ENT(vm);
    ult_wk_set_flag(ult_ext(E(vm)), 0x2100000Eu, true);
    ult_pikmin_hold(W(vm), E(vm));   // (the front Pikmin of the party goes to his hand: ult_ft_pikmin_art.inc, claim ult.pikmin.hold)
    return 0;
}
// ref: FighterSpecializer_Pikmin::update_hold_pikmin_param(module): the lua's three callers are the SPECIAL_S init (right after hold_pikmin), its THROW branch (the script's flag at frame 8) and its
// exit. The held Pikmin is driven here instead of by the lua's link events (HOLD_PIKMIN_NUM stays 0, so those branches are skipped): at or past the throw frame it leaves his hand, before it an exit gives it back
// (claim ult.pikmin.throw-frame)
static int n_pikmin_update_hold(UltVm *vm)
{
    NEED_ENT(vm);
    const UltExt *x = ult_cext(E(vm));
    if (x->status == 53 || x->status == 50) ult_pikmin_shoot_smash(W(vm), E(vm));
    else if (x->status == 0x2F) ult_pikmin_shoot_s4(W(vm), E(vm));   // FIGHTER_STATUS_KIND_ATTACK_S4: the script's SHOOT_PIKMIN flag (fn_107c0)
    else if (x->status != ULT_PIKMIN_SPECIAL_S_STATUS) return 0;
    else if (x->status_frame >= 8) ult_pikmin_throw(W(vm), E(vm));
    else if (x->status_frame > 0) ult_pikmin_release(W(vm), E(vm));
    return 0;
}
// ref: FighterSpecializer_Pikmin::sort_pikmin_no_change_status / reduce_pikmin_all / liberty_pikmin_all: the status codes' calls into the troop manager (wave 51h: claims ult.pikmin.link-*)
static int n_pikmin_link(UltVm *vm, int which)
{
    NEED_ENT(vm);
    ult_pikmin_link(W(vm), E(vm), which);
    return 0;
}
static int n_pikmin_sort(UltVm *vm) { return n_pikmin_link(vm, 0); }
static int n_pikmin_reduce(UltVm *vm) { return n_pikmin_link(vm, 1); }
static int n_pikmin_liberty(UltVm *vm) { return n_pikmin_link(vm, 2); }
// ref: ArticleModule::is_generatable(boma, article): the article isn't out yet
static int n_art_is_generatable(UltVm *vm)
{
    NEED_ENT(vm);
    // Olimar starts the match with his full party out (Pikmin are articles the probe does not list, none is modelled): Pluck finds no free slot and plays the longer motion
    // (special_n_none-style 32 frames against 16, sp_pikmin_ground 341; claim ult.pikmin.party-full)
    if (vm->x[1] == 0 && !strcmp(ult_char(W(vm), E(vm))->base.name, "pikmin")) {
        vm->x[0] = !ult_pikmin_party_full(W(vm), E(vm));   // (a free place in the party of three: claim ult.pikmin.party-full)
        return 0;
    }
    // Simon's and Richter's Axe: two may be out at once. SPECIAL_N's main asks is_generatable(AXE) and, refused, plays the motion without one (0xf99383d09 for special_n); the game makes
    // the second axe while the first still flies (sp_simon_pt1231_axe 407, 557: two axes listed; ours refused it as for one per id). Claim ult.simon.article-caps
    {
        const char *fn = ult_char(W(vm), E(vm))->base.name;
        if (vm->x[1] == ULT_SX_ARTICLE_AXE && (!strcmp(fn, "simon") || !strcmp(fn, "richter"))) {
            vm->x[0] = ult_article_count(W(vm), E(vm), ULT_SX_ARTICLE_AXE) < 2;
            return 0;
        }
    }
    vm->x[0] = !ult_item_pull_blocked(W(vm), E(vm), (s32)vm->x[1]);   // (Young / Toon Link's bombs: generatable but for one in the hand, ult_item_pull_blocked)
    return 0;
}

// ref: GroundModule::ray_check(boma, Vector2f from, Vector2f to, bool ignore passable) -> the line id hit (0 none): the first stage segment the ray crosses.
// The engine answers 1 for a hit (the callers only test it), 0 for none; the segment test is the plain two-segment intersection on the stage's lines.
// ref: GroundModule::ray_check_hit_pos(boma, &start, &vec, &out, ignore_pass) -> bool: the stage's lines against the segment start .. start + vec; the nearest hit's place to out.
// Peach's and Daisy's float (fuwafuwa) main asks it each frame; unbound, its main faulted and she hung in the float's start for good (fuzzer frozen / stuck fuwafuwa_start, PB-W-I1)
static int n_g_ray_hit_pos(UltVm *vm)
{
    NEED_ENT(vm);
    const Stage *st = world_stage(W(vm));
    f32 a[2], d[2];
    vm->x[0] = 0;
    if (!st || !a64_rd(vm, vm->x[1], a, sizeof a) || !a64_rd(vm, vm->x[2], d, sizeof d)) return 0;
    bool ignore_pass = (vm->x[4] & 1) != 0;
    f32 best = 2.0F;
    for (s32 l = 0; l < st->nlines; l++) {
        if (stage_line_absent(st, l)) continue;
        for (s32 sgi = 0; sgi < stage_line_nsegs(st, l); sgi++) {
            if (ignore_pass && (stage_line_flags(st, l, sgi) & SM_SURF_PASS)) continue;
            Vec2 p = stage_line_vert(st, l, sgi), q = stage_line_vert(st, l, sgi + 1);
            f32 d2x = q.x - p.x, d2y = q.y - p.y;
            f32 den = d[0] * d2y - d[1] * d2x;
            if (den == 0.0F) continue;
            f32 t = ((p.x - a[0]) * d2y - (p.y - a[1]) * d2x) / den, u = ((p.x - a[0]) * d[1] - (p.y - a[1]) * d[0]) / den;
            if (t >= 0.0F && t <= 1.0F && u >= 0.0F && u <= 1.0F && t < best) best = t;
        }
    }
    if (best <= 1.0F) {
        f32 o[2] = { a[0] + d[0] * best, a[1] + d[1] * best };
        (void)a64_wr(vm, vm->x[3], o, sizeof o);
        vm->x[0] = 1;
    }
    return 0;
}
static int n_g_ray_check(UltVm *vm)
{
    NEED_ENT(vm);
    const Stage *st = world_stage(W(vm));
    f32 a[2], b[2];
    if (!st || !a64_rd(vm, vm->x[1], a, sizeof a) || !a64_rd(vm, vm->x[2], b, sizeof b)) { vm->x[0] = 0; return 0; }
    bool ignore_pass = (vm->x[3] & 1) != 0;
    // Little Mac's and Terry's landing checks pass an offset (0, -1 - drop) from the next place and read bit 0 of a hit (claim ult.littlemac.haymaker-landing); every other lua user of
    // ray_check (Villager / Isabelle's Lloid Rocket ground check: sp_shizue_ground 501) was fitted with the plain line id and an absolute second point, so they keep it
    const char *rn = ult_char(W(vm), E(vm))->base.name;
    const bool mac_style = !strcmp(rn, "littlemac") || !strcmp(rn, "dolly");
    if (mac_style) b[0] += a[0], b[1] += a[1];
    vm->x[0] = 0;
    for (s32 l = 0; l < st->nlines && !vm->x[0]; l++) {
        if (stage_line_absent(st, l)) continue;
        for (s32 sgi = 0; sgi < stage_line_nsegs(st, l); sgi++) {
            if (ignore_pass && (stage_line_flags(st, l, sgi) & SM_SURF_PASS)) continue;
            Vec2 p = stage_line_vert(st, l, sgi), q = stage_line_vert(st, l, sgi + 1);
            f32 d1x = b[0] - a[0], d1y = b[1] - a[1], d2x = q.x - p.x, d2y = q.y - p.y;
            f32 den = d1x * d2y - d1y * d2x;
            if (den == 0.0F) continue;
            f32 t = ((p.x - a[0]) * d2y - (p.y - a[1]) * d2x) / den, u = ((p.x - a[0]) * d1y - (p.y - a[1]) * d1x) / den;
            if (t >= 0.0F && t <= 1.0F && u >= 0.0F && u <= 1.0F) {
                vm->x[0] = mac_style ? 1u : (u64)(l + 1);   // (Little Mac / Terry: a bool, the lua2cpp caller keeps bit 0 of the return, so a line id of 2 would read as a miss)
                break;
            }
        }
    }
    return 0;
}

// ref: GroundModule::get_distance_to_floor(boma, Vector3f const& from, f32 max, bool) -> f32 / is_still_on_floor(boma, f32 dist, bool) -> bool: the drop to the
// first floor under a point (the stage's lines; passable platforms count), -1 past `max`. (claim ult.lua.floor-distance, from the lines, unverified)
static f32 floor_drop(UltVm *vm, f32 px, f32 py, f32 maxd)
{
    const Stage *st = world_stage(W(vm));
    f32 best = -1.0F;
    if (!st) return best;
    for (s32 l = 0; l < st->nlines; l++) {
        if (stage_line_absent(st, l)) continue;
        for (s32 sgi = 0; sgi < stage_line_nsegs(st, l); sgi++) {
            Vec2 a = stage_line_vert(st, l, sgi), b = stage_line_vert(st, l, sgi + 1);
            f32 lo = a.x < b.x ? a.x : b.x, hi = a.x < b.x ? b.x : a.x;
            if (px < lo || px > hi || hi == lo) continue;
            f32 fy = a.y + (b.y - a.y) * (px - a.x) / (b.x - a.x);
            f32 d = py - fy;
            if (d < -0.01F || d > maxd) continue;
            if (best < 0.0F || d < best) best = d < 0.0F ? 0.0F : d;
        }
    }
    return best;
}
static int n_g_distance_to_floor(UltVm *vm)
{
    NEED_ENT(vm);
    f32 v[3] = { 0, 0, 0 };
    if (!a64_rd(vm, vm->x[1], v, sizeof v)) { a64_retf(vm, -1.0F); return 0; }
    a64_retf(vm, floor_drop(vm, v[0], v[1], a64_f(vm, 0)));
    return 0;
}
// ref: GroundUtility::check_dead_area(Vector3f const&) -> bool: the point is outside the stage's blast zone (the sense is a guess: ult.lua.dead-area)
static int n_gu_check_dead_area(UltVm *vm)
{
    f32 v[3];
    const Stage *st = world_stage(W(vm));
    if (!st || !a64_rd(vm, vm->x[0], v, sizeof v)) { vm->x[0] = 0; return 0; }
    vm->x[0] = v[0] < st->blast.left || v[0] > st->blast.right || v[1] < st->blast.bottom || v[1] > st->blast.top;
    return 0;
}
// ref: GroundUtility::check_dead_area2(Vector3f const& p, float up_margin, float margin) -> GROUND_DEAD_AREA_CHECK_RESULT_*: Hero's Zoom rises until this says OUTSIDE_UP (0 in the interpreter's constant table).
// The flight in sp_brave_m3 stops between y 180.01 and 189.01 on Final Destination (blast top 180): the point is outside above the blast line moved in by the margin (-5 asked, so 185: claim ult.brave.zoom-ceiling).
// The Dead status's init (lua2cpp_common sub_dead_uniq_process_init) asks it of the blast-zone exit point with both margins 0 and puts the blast on the side it answers
// (claim ult.dead.area-out). The side margins move the lines in as the top's does (a guess: only 0 is asked there). The numbers are ult_lua.c's supplement for the
// names (the label set has no values for them): UP 0, DOWN 1, LEFT 2, RIGHT 3, NONE 5; above the top is answered first.
static int n_gu_check_dead_area2(UltVm *vm)
{
    f32 v[3];
    const Stage *st = world_stage(W(vm));
    if (!st || !a64_rd(vm, vm->x[0], v, sizeof v)) { vm->x[0] = 5; return 0; }
    const f32 um = vm->v[0].f[0], m = vm->v[1].f[0];
    vm->x[0] = v[1] > st->blast.top - um ? 0 : v[1] < st->blast.bottom + m ? 1 : v[0] < st->blast.left + m ? 2 : v[0] > st->blast.right - m ? 3 : 5;
    return 0;
}
// ref: sv_camera_manager::convert_pos_dead_range_gravity(lua, f32 x, f32 y, int work_id) / restore_pos_dead_range_gravity(...) -> x in s0 (and on the lua stack), y into the
// status float work_id: a point in and out of the blast rectangle's frame for a stage whose gravity turns it. No stage the sim has turns it: the point is kept (the logged KOs'
// blast points are the exit point clamped to the line +-0.01, claim ult.dead.area-out)
static int n_cam_dead_range_gravity(UltVm *vm)
{
    NEED_ENT(vm);
    const f32 x = vm->v[0].f[0], y = vm->v[1].f[0];
    (void)ult_wk_set_float(ult_ext(E(vm)), (u32)vm->x[1], y);
    sv_ret(CX(vm), (UltLuaVal){ L2C_NUM, 0, raw_f(x) });
    a64_retf(vm, x);
    return 0;
}
// ref: sv_camera_manager::camera_range() / dead_range(lua) -> lib::Rect in s0 .. s3 (left, right, top, bottom); the stage's camera and blast rectangles stand for the live ones (claim ult.brave.zoom-rects)
static int rect_ret(UltVm *vm, const StageRect *r)
{
    vm->v[0].f[0] = r->left;
    vm->v[1].f[0] = r->right;
    vm->v[2].f[0] = r->top;
    vm->v[3].f[0] = r->bottom;
    return 0;
}
static int n_cam_camera_range(UltVm *vm) { const Stage *st = world_stage(W(vm)); static const StageRect z = { 0, 0, 0, 0 }; return rect_ret(vm, st ? &st->camera : &z); }
// ref: sv_camera_manager::get_fov() -> f32 in s0: the camera's angle (the screen KO's place, calc_camera_follow_pos; presentation: the sim has no camera, 30 degrees)
static int n_cam_get_fov(UltVm *vm) { a64_retf(vm, 30.0F); return 0; }
// ref: sv_camera_manager::inverse_mtx_mul(x, y, z) -> Vector3f (s0 .. s2): a camera-space point in the world (calc_camera_follow_pos). The sim has no camera: the point as
// given (the renderer puts the screen KO in front of its own camera, models.c dead_fall_place)
static int n_cam_inverse_mtx_mul(UltVm *vm) { (void)vm; return 0; }
// ref: KineticUtility::brake_speed_sub(speed, accel, limit, brake) -> f32: the speed's change by `accel`, held to the limit either way (past it the brake pulls it back no
// further than the limit), as Brawl's soKineticUtility::brakeSpeedSub (brawl_damage.c brake_speed; the screen KO's slide, sub_dead_uniq_process_exec)
static int n_ku_brake_speed_sub(UltVm *vm)
{
    f32 speed = vm->v[0].f[0], accel = vm->v[1].f[0], limit = vm->v[2].f[0], brake = vm->v[3].f[0], d = accel;
    if (speed + accel > limit) {
        d = limit == 0.0F ? -brake : (accel > -brake ? -brake : accel);
        if (speed + d < limit) d = limit - speed;
    } else if (speed + accel < -limit) {
        d = limit == 0.0F ? brake : (accel < brake ? brake : accel);
        if (speed + d > -limit) d = -limit - speed;
    }
    a64_retf(vm, d);
    return 0;
}
static int n_cam_dead_range(UltVm *vm) { const Stage *st = world_stage(W(vm)); static const StageRect z = { 0, 0, 0, 0 }; return rect_ret(vm, st ? &st->blast : &z); }
// ref: lib::Rect::store_l2c_table(const Rect*) -> a table {left, right, top, bottom} at x8
static int n_rect_store(UltVm *vm)
{
    f32 r[4];
    if (!a64_rd(vm, vm->x[0], r, sizeof r)) return 1;
    u64 t = ult_lua_rect_table(vm, r);
    if (!t) return a64_fault(vm, "rect table");
    wrv(vm, vm->x[8], L2C_TABLE, t);
    return 0;
}
// ref: AttackModule::attack_data(boma, id, bool) -> AttackData*: a handle (0x70000000 + id) for a box that is on, else null (n_attackdata_store reads it back)
static int n_attackdata_get(UltVm *vm)
{
    NEED_ENT(vm);
    u64 id = vm->x[1];
    bool on = id < SM_HITBOXES && E(vm)->hit.hb[id].state != SM_HB_OFF;
    vm->x[0] = on ? 0x70000000u + id : 0;
    return 0;
}
// ref: AttackData::store_l2c_table(const AttackData*) -> a table at x8
static int n_attackdata_store(UltVm *vm)
{
    // the AttackData pointer is the handle n_attackdata_get made (0x70000000 + the box's id): its offset_ is the box's offset from its node
    f32 off[3] = { 0.0F, 0.0F, 0.0F };
    bool have = vm->x[0] >= 0x70000000u && vm->x[0] < 0x70000000u + SM_HITBOXES && E(vm);
    if (have) {
        const Hitbox *hb = &E(vm)->hit.hb[vm->x[0] - 0x70000000u];
        f32 sc = ult_fp(W(vm), E(vm), "scale");   // (set_offset multiplies by the scale: the table holds the offset in the units it takes)
        if (!(sc > 0.0F)) sc = 1.0F;
        off[0] = hb->offset.x / sc, off[1] = hb->offset.y / sc, off[2] = hb->offset.z / sc;
    }
    u64 t = ult_lua_attackdata_table(vm, have ? off : NULL);
    if (!t) return a64_fault(vm, "attack data table");
    wrv(vm, vm->x[8], L2C_TABLE, t);
    return 0;
}
// ref: FighterSpecializer_Brave::get_flying_target_pos() -> Vector4f in v0 (x, y, z, w)
static int n_brave_flying_target(UltVm *vm)
{
    NEED_ENT(vm);
    f32 p[3];
    ult_brave_flying_target(W(vm), E(vm), p);
    vm->v[0].f[0] = p[0];
    vm->v[0].f[1] = p[1];
    vm->v[0].f[2] = p[2];
    vm->v[0].f[3] = 0.0F;
    return 0;
}
// ref: PostureModule::init_pos(boma, Vector3f const& pos, bool, bool): set_pos that also forgets the move (the place before is the new one: the fighter did not travel)
static int n_p_init_pos(UltVm *vm)
{
    NEED_ENT(vm);
    f32 v[3];
    if (!a64_rd(vm, vm->x[1], v, sizeof v)) return 1;
    E(vm)->posture.pos = v3(v[0], v[1], v[2]);
    E(vm)->posture.pos_prev = E(vm)->posture.pos;
    return 0;
}
// ref: GroundModule::check_down_correct_pos(boma, Vector2f p) -> bool and get_latest_down_correct_pos(boma) -> Vector2f: a ray down from p to the floor (the stage's lines): the place it meets, the
// ray's end when it meets nothing (Donkey Kong's headbutt puts its four boxes on the floor under them; claim ult.dk.headbutt-boxes)
static f32 g_down_correct[2];
static int n_g_check_down_correct(UltVm *vm)
{
    NEED_ENT(vm);
    f32 px = vm->v[0].f[0], py = vm->v[0].f[1];   // (a Vector2f argument is packed in v0's lanes: the second float is lane 1)
    f32 d = floor_drop(vm, px, py, 30.0F);
    g_down_correct[0] = px;
    g_down_correct[1] = d >= 0.0F ? py - d : py;
    vm->x[0] = d >= 0.0F;
    return 0;
}
static int n_g_latest_down_correct(UltVm *vm)
{
    vm->v[0].d[0] = vm->v[0].d[1] = vm->v[1].d[0] = vm->v[1].d[1] = 0;
    vm->v[0].f[0] = g_down_correct[0];
    vm->v[0].f[1] = g_down_correct[1];   // (the pair s0, s1 and packed in d0, as the other Vector2f results)
    vm->v[1].f[0] = g_down_correct[1];
    return 0;
}
// ref: AttackModule::is_attack(boma, id, bool): the hitbox of that id is out
static int n_atk_is_attack(UltVm *vm)
{
    NEED_ENT(vm);
    u32 id = (u32)vm->x[1];
    vm->x[0] = id < SM_HITBOXES && E(vm)->hit.hb[id].state != SM_HB_OFF;
    return 0;
}
// ref: AttackModule::get_power(boma, id, bool, f32 mul, bool) -> f32 / set_power(boma, id, f32 power, bool) / part_size(boma): the damage of the hitbox of that id (0 when it is not out), the damage set
// on it, the number of attack slots the status code walks (Ike's and Roy's neutral special end sets every box's damage from the charge: special_n_attack_power_min + charge / 30 x
// special_n_charge_power_mul; sp_ike_ground 370: 10 for a tap, the script's ATTACK says 9; claim ult.attack.set-power)
static int n_atk_get_power(UltVm *vm)
{
    NEED_ENT(vm);
    u32 id = (u32)vm->x[1];
    a64_retf(vm, id < SM_HITBOXES && E(vm)->hit.hb[id].state != SM_HB_OFF ? E(vm)->hit.hb[id].damage : 0.0F);
    return 0;
}
static int n_atk_set_power(UltVm *vm)
{
    NEED_ENT(vm);
    u32 id = (u32)vm->x[1];
    if (id < SM_HITBOXES && E(vm)->hit.hb[id].state != SM_HB_OFF) E(vm)->hit.hb[id].damage = vm->v[0].f[0];
    return 0;
}
// ref: AttackModule::set_vector(boma, id, angle, bool): the launch angle of the hitbox of that id (the Mii Brawler's up special follow-up 0x1f8 sets its boxes')
static int n_atk_set_vector(UltVm *vm)
{
    NEED_ENT(vm);
    u32 id = (u32)vm->x[1];
    if (id < SM_HITBOXES && E(vm)->hit.hb[id].state != SM_HB_OFF) E(vm)->hit.hb[id].angle = (s16)(s32)vm->x[2];
    return 0;
}
// ref: FighterSpecializer_Purin::special_n_set_power(boma) (main+0xfe03f0): the Rollout's box 0 hits only at a carried speed of attack_speed or more (below it the box is cleared); above, its damage is
// max(1, trunc(|speed| x attack_base1 x attack_base2)) (4.0 x 1.5 x 3.4 = 20, sp_purin_roll_long; claim ult.purin.rollout-power)
static int n_purin_set_power(UltVm *vm)
{
    NEED_ENT(vm);
    Entity *e = E(vm);
    f32 s[2] = { 0.0F, 0.0F };
    ult_sum_speed(e, s);
    f32 sp = s[0] < 0.0F ? -s[0] : s[0];
    if (e->hit.hb[0].state == SM_HB_OFF) return 0;
    if (sp < ult_vl(W(vm), e, "param_special_n", "attack_speed")) {
        e->hit.hb[0].state = SM_HB_OFF;
        return 0;
    }
    f32 d = (f32)(s32)(sp * ult_vl(W(vm), e, "param_special_n", "attack_base1") * ult_vl(W(vm), e, "param_special_n", "attack_base2"));
    e->hit.hb[0].damage = d > 1.0F ? d : 1.0F;
    return 0;
}
// ref: FighterSpecializer_Kirby::purin_clear_copy_attack_data(boma): Kirby's copy of the Rollout clears its boxes (sp_kirby_copy_purin 556: the hold has none); claim ult.kirby.copy-rollout
static int n_purin_clear_copy(UltVm *vm)
{
    NEED_ENT(vm);
    ult_hit_clear_attacks(E(vm));
    return 0;
}
static int n_atk_part_size(UltVm *vm) { (void)vm; vm->x[0] = SM_HITBOXES; return 0; }
// ref: AttackModule::get_offset2(boma, id, bool) -> Vector3f: the hitbox's second offset (zeros for a sphere)
static int n_atk_get_offset2(UltVm *vm)
{
    NEED_ENT(vm);
    u32 id = (u32)vm->x[1];
    Vec3 o = id < SM_HITBOXES ? E(vm)->hit.hb[id].offset2 : v3(0.0F, 0.0F, 0.0F);
    for (int i = 0; i < 3; i++) vm->v[i].d[0] = vm->v[i].d[1] = 0;
    vm->v[0].f[0] = o.x, vm->v[1].f[0] = o.y, vm->v[2].f[0] = o.z;
    vm->v[0].f[1] = o.y;   // (packed lanes as the vector results)
    vm->v[1].f[1] = o.z;
    return 0;
}
// ref: AttackModule::set_offset(boma, id, Vector3f const& v): the hitbox moves to the offset v (in the model's units: times the fighter's scale) from its node (claim ult.dk.headbutt-boxes)
static int n_atk_set_offset(UltVm *vm)
{
    NEED_ENT(vm);
    u32 id = (u32)vm->x[1];
    f32 v[3];
    if (id >= SM_HITBOXES || E(vm)->hit.hb[id].state == SM_HB_OFF || !a64_rd(vm, vm->x[2], v, sizeof v)) return 0;
    f32 sc = ult_fp(W(vm), E(vm), "scale");
    E(vm)->hit.hb[id].offset = v3(v[0] * sc, v[1] * sc, v[2] * sc);
    return 0;
}
static int n_g_is_still_on_floor(UltVm *vm)
{
    NEED_ENT(vm);
    const Entity *e = E(vm);
    vm->x[0] = floor_drop(vm, e->posture.pos.x, e->posture.pos.y + 0.5F, a64_f(vm, 0) + 0.5F) >= 0.0F;
    return 0;
}
// ref: sv_kinetic_energy::get_accel_y(L, id): pushes the energy's y acceleration
static int n_sv_ke_get_accel_y(UltVm *vm)
{
    NEED_ENT(vm);
    LuaCtx *c = CX(vm);
    s32 id = (s32)as_int(sv_arg(c, 1));
    f32 v = id >= 0 && id < ULT_KE_COUNT ? ult_cext(E(vm))->en[id].accel[1] : 0.0F;
    c->nls = 0;
    c->ls[c->nls++] = (UltLuaVal){ L2C_NUM, 0, raw_f(v) };
    vm->x[0] = 1;
    a64_retf(vm, v);
    return 0;
}

// ref: sv_fighter_util::get_gravity_radian(L): the gravity's angle off the usual downward pull, pushed as a number: 0 with the stages' normal gravity (Pac-Man's articles read it;
// claim ult.lua.gravity-radian, unverified)
static int n_sv_gravity_radian(UltVm *vm)
{
    NEED_ENT(vm);
    sv_ret(CX(vm), (UltLuaVal){ L2C_NUM, 0, raw_f(0.0F) });
    a64_retf(vm, 0.0F);   // (a lua_State native that returns a value: the generated code reads s0; wave 32e, the steering of Pac-Man's Power Pellet read 360 degrees)
    vm->x[0] = 1;
    return 0;
}

// ref: sv_math::vec3_length(x, y, z) -> f32
static int n_sv_vec3_length(UltVm *vm)
{
    f32 x = a64_f(vm, 0), y = a64_f(vm, 1), z = a64_f(vm, 2);
    a64_retf(vm, sm_sqrtf(x * x + y * y + z * z));
    return 0;
}

// ref: sv_math::vec3_distance(x0, y0, z0, x1, y1, z1) -> f32 (Min Min's CATCH_PULL: the distance to the captured fighter, against catch_pull_imm_distance)
static int n_sv_vec3_distance(UltVm *vm)
{
    f32 x = a64_f(vm, 0) - a64_f(vm, 3), y = a64_f(vm, 1) - a64_f(vm, 4), z = a64_f(vm, 2) - a64_f(vm, 5);
    a64_retf(vm, sm_sqrtf(x * x + y * y + z * z));
    return 0;
}

// ref: sv_math::vec2_distance(x0, y0, x1, y1) -> f32 (Lucas's / Ness's PK Thunder guide: the head's distance from the fighter, against param_special_hi guide_distance)
static int n_sv_vec2_distance(UltVm *vm)
{
    f32 x = a64_f(vm, 0) - a64_f(vm, 2), y = a64_f(vm, 1) - a64_f(vm, 3);
    a64_retf(vm, sm_sqrtf(x * x + y * y));
    return 0;
}

// ref: sv_math::vec2_is_zero(x, y) -> bool: both components zero
static int n_sv_vec2_is_zero(UltVm *vm)
{
    vm->x[0] = a64_f(vm, 0) == 0.0F && a64_f(vm, 1) == 0.0F;
    return 0;
}

// ---- more natives for the other fighters (phase 5; none has a trace: claims ult.lua.more-natives, unverified) ----------------------------------

// ref: ControlModule::get_flick_no_reset_x(boma): the frames since the stick crossed the flick threshold in x, not reset by the statuses' reset_flick
static int n_c_flick_no_reset_x(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = ult_cext(E(vm))->pad.flick_nr[0];
    return 0;
}
// ref: sv_kinetic_energy::set_speed_mul(L, id, f32): the energy's speed scaled (the motion energy is recomputed each frame, so the once-a-frame call
// of the special-start's gravity setting acts as its multiplier)
static int n_sv_ke_set_speed_mul(UltVm *vm)
{
    NEED_ENT(vm);
    UltEnergy *g = ke_arg(vm);
    if (g) {
        f32 m = as_num(sv_arg(CX(vm), 2));
        if (g == &ult_ext(E(vm))->en[ULT_KE_MOTION]) {   // the motion energy keeps the multiplier for the steps it computes from now (Mythra's side special, speed_x_mul 0.75)
            // the first multiplier of a status whose motion was held in a hit stop from its start is not in the step that ends the stop (Kirby's Final Cutter rise in the air, sp_kirby_cutter_air 412:
            // the step is the whole unmultiplied 7.91, the 0.8 acts from the next); fitted, claim ult.kinetic.mul-after-stop
            if (ult_ext(E(vm))->stop_resume && ult_ext(E(vm))->mot_mul == 0.0F && ult_ext(E(vm))->status_frame == 1) return 0;
            ult_ext(E(vm))->mot_mul = m;
            return 0;
        }
        g->speed[0] *= m;
        g->speed[1] *= m;
    }
    return 0;
}
// ref: sv_kinetic_energy::set_speed_mul_2nd(L, id, x, y): the energy's second speed multiplier per axis (Steve walks backward while mining: the walk's motion energy times -1 in x). Folded into
// the motion energy's standing multiplier (UltExt.mot_mul) when it is the motion energy's, else applied to the speed now.
static int n_sv_ke_set_speed_mul_2nd(UltVm *vm)
{
    NEED_ENT(vm);
    ult_lua_trace_stack(vm, "sv_kinetic_energy::set_speed_mul_2nd");
    UltEnergy *g = ke_arg(vm);
    if (!g) return 0;
    f32 mx = as_num(sv_arg(CX(vm), 2)), my = CX(vm)->nls > 2 ? as_num(sv_arg(CX(vm), 3)) : 1.0F;
    if (g == &ult_ext(E(vm))->en[ULT_KE_MOTION]) {
        ult_ext(E(vm))->mot_mul = mx;
        ult_ext(E(vm))->mot_muly = my, ult_ext(E(vm))->mot_muly_on = 1;   // (the y factor of its own: claim ult.eflame.finish-mul)
        return 0;
    }
    g->speed[0] *= mx;
    g->speed[1] *= my;
    return 0;
}
// ref: sv_kinetic_energy::unable(L, id): the energy off
static int n_sv_ke_unable(UltVm *vm)
{
    NEED_ENT(vm);
    s32 id = (s32)as_int(sv_arg(CX(vm), 1));
    if (id >= 0 && id < ULT_KE_COUNT) ult_energy_enable(E(vm), id, false);
    return 0;
}
// ref: sv_kinetic_energy::get_speed(L, id) -> Vector2f (s0 / s1, both in d0), get_stable_speed_x / y, get_limit_speed_x / y, get_brake_y -> f32 (s0)
static int n_sv_ke_get_speed(UltVm *vm)
{
    NEED_ENT(vm);
    const UltEnergy *g = ke_arg(vm);
    f32 sx = g ? ult_energy_shown(g)[0] : 0.0F, sy = g ? ult_energy_shown(g)[1] : 0.0F;
    vm->v[0].d[0] = 0;
    vm->v[0].d[1] = 0;
    vm->v[0].f[0] = sx;
    vm->v[0].f[1] = sy;
    vm->v[1].d[0] = 0;
    vm->v[1].d[1] = 0;
    vm->v[1].f[0] = sy;
    return 0;
}
static int ke_float(UltVm *vm, int field, int axis)
{
    NEED_ENT(vm);
    const UltEnergy *g = ke_arg(vm);
    f32 v = 0.0F;
    if (g) v = field == 0 ? g->stable[axis] : field == 1 ? g->limit[axis] : g->brake[axis];
    a64_retf(vm, v);
    return 0;
}
static int n_sv_ke_stable_x(UltVm *vm) { return ke_float(vm, 0, 0); }
static int n_sv_ke_stable_y(UltVm *vm) { return ke_float(vm, 0, 1); }
static int n_sv_ke_limit_x(UltVm *vm) { return ke_float(vm, 1, 0); }
static int n_sv_ke_limit_y(UltVm *vm) { return ke_float(vm, 1, 1); }
static int n_sv_ke_brake_y(UltVm *vm) { return ke_float(vm, 2, 1); }
static int n_sv_ke_brake_x(UltVm *vm) { return ke_float(vm, 2, 0); }
// ref: sv_kinetic_energy::get_speed_x(L, id) -> f32 (s0): the energy's shown x speed
static int n_sv_ke_speed_x(UltVm *vm)
{
    NEED_ENT(vm);
    const UltEnergy *g = ke_arg(vm);
    a64_retf(vm, g ? ult_energy_shown(g)[0] : 0.0F);
    return 0;
}
// ref: sv_kinetic_energy::set_brake(L, id, x, y): the energy's brake
static int n_sv_ke_set_brake(UltVm *vm)
{
    NEED_ENT(vm);
    UltEnergy *g = ke_arg(vm);
    if (g) {
        g->brake[0] = as_num(sv_arg(CX(vm), 2));
        g->brake[1] = as_num(sv_arg(CX(vm), 3));
    }
    return 0;
}
// ref: sv_kinetic_energy::friction_off(L, id) / friction_on(L, id): whether the energy's brake is scaled by the floor's friction. The brake itself stays: Link's,
// Young Link's and Toon Link's down air landing turns it off for all four energies at the landing's first frame and the game's motion speed still brakes by
// ground_brake (pt_link_dair_land 389 .. 397: 0.924, 0.811, 0.698 .. 0; claim ult.kinetic.friction-off). The floors the engine models have friction 1, so both
// calls change nothing here (Little Mac's Max Dash and Fox's and Falco's Illusion make them too; their traces are unchanged).
static int n_sv_ke_friction_off(UltVm *vm)
{
    (void)vm;
    return 0;
}
static int n_sv_ke_friction_on(UltVm *vm)
{
    (void)vm;
    return 0;
}
// ref: KineticModule::get_energy(boma, id) -> KineticEnergy*: a handle (the engine's energies are not objects: LuaCtx.enh + 16 * id, which the
// KineticEnergy* natives below decode)
static int n_k_get_energy(UltVm *vm)
{
    NEED_ENT(vm);
    s32 id = (s32)vm->x[1];
    vm->x[0] = id >= 0 && id < ULT_KE_COUNT ? CX(vm)->enh + 16u * (u32)id : 0;
    return 0;
}
static UltEnergy *enh_energy(UltVm *vm, s32 *idout)
{
    LuaCtx *c = CX(vm);
    u64 h = vm->x[0];
    if (!c->e || !c->enh || h < c->enh || h >= c->enh + 16u * ULT_KE_COUNT) return NULL;
    s32 id = (s32)((h - c->enh) / 16u);
    if (idout) *idout = id;
    return &ult_ext(c->e)->en[id];
}
// ref: KineticEnergy::enable(energy)
static int n_ke_enable(UltVm *vm)
{
    s32 id;
    if (enh_energy(vm, &id)) ult_energy_enable(E(vm), id, true);
    return 0;
}
// ref: KineticEnergy::get_speed(energy) -> Vector2f (the lanes of v0 / v1 as sv_kinetic_energy::get_speed answers): R.O.B.'s Robo Burner exec reads the gravity energy's speed (claim ult.robot.burner-exec)
static int n_ke_get_speed(UltVm *vm)
{
    NEED_ENT(vm);
    s32 id;
    const UltEnergy *g = enh_energy(vm, &id);
    f32 sx = g ? ult_energy_shown(g)[0] : 0.0F, sy = g ? ult_energy_shown(g)[1] : 0.0F;
    vm->v[0].d[0] = 0;
    vm->v[0].d[1] = 0;
    vm->v[0].f[0] = sx;
    vm->v[0].f[1] = sy;
    vm->v[1].d[0] = 0;
    vm->v[1].d[1] = 0;
    vm->v[1].f[0] = sy;
    return 0;
}
// ref: KineticEnergy::unable(energy)
static int n_ke_unable(UltVm *vm)
{
    s32 id;
    if (enh_energy(vm, &id)) ult_energy_enable(E(vm), id, false);
    return 0;
}
// ref: KineticEnergy::reset_energy(energy, reset type, Vector2f const& speed, Vector3f const& pos, boma&)
static int n_ke_reset_energy(UltVm *vm)
{
    s32 id;
    if (!enh_energy(vm, &id)) return 0;
    f32 sp[2] = { 0.0F, 0.0F };
    a64_rd(vm, vm->x[2], sp, sizeof sp);
    ult_energy_reset_lua(W(vm), E(vm), id, (s32)vm->x[1], sp[0], sp[1]);
    return 0;
}
// ref: WorkModule::clear_transition_term(boma): every transition term off (Min Min's special statuses clear the groups before setting the ones they allow)
static int n_w_clear_terms(UltVm *vm)
{
    NEED_ENT(vm);
    UltExt *x = ult_ext(E(vm));
    memset(x->term, 0, sizeof x->term);
    memset(x->term_off, 0, sizeof x->term_off);
    memset(x->term_single, 0, sizeof x->term_single);
    memset(x->term_masked, 0, sizeof x->term_masked);
    return 0;
}
// ref: KineticUtility::reset_enable_energy(energy id, boma&, reset type, Vector2f const& speed, Vector3f const& pos): reset_energy and enable_energy of the numbered energy (Ridley's
// Skewer / Plasma Breath)
static int n_ku_reset_enable_energy(UltVm *vm)
{
    NEED_ENT(vm);
    s32 id = (s32)vm->x[0];
    if (id < 0 || id >= ULT_KE_COUNT) return 0;
    f32 sp[2] = { 0.0F, 0.0F };
    a64_rd(vm, vm->x[3], sp, sizeof sp);
    ult_energy_reset_lua(W(vm), E(vm), id, (s32)vm->x[2], sp[0], sp[1]);
    ult_energy_enable(E(vm), id, true);
    return 0;
}
// ref: KineticEnergyNormal::set_speed / set_accel / set_brake / set_stable_speed (energy, Vector2f const&)
static int ken_vec(UltVm *vm, int field)
{
    UltEnergy *g = enh_energy(vm, NULL);
    f32 v[2];
    if (!g || !a64_rd(vm, vm->x[1], v, sizeof v)) return 0;
    f32 *d = field == 0 ? g->speed : field == 1 ? g->accel : field == 2 ? g->brake : field == 4 ? g->limit : g->stable;
    d[0] = v[0];
    d[1] = v[1];
    return 0;
}
static int n_ken_set_speed(UltVm *vm) { return ken_vec(vm, 0); }
static int n_ken_set_accel(UltVm *vm) { return ken_vec(vm, 1); }
static int n_ken_set_brake(UltVm *vm) { return ken_vec(vm, 2); }
static int n_ken_set_stable(UltVm *vm) { return ken_vec(vm, 3); }
// ref: KineticEnergyNormal::set_limit_speed(energy, Vector2f): Jigglypuff's Rollout lifts the ground stop limit (-1) for its 4.0 speed (sp_purin_roll_long 452; claim ult.kinetic.normal-limit-speed)
static int n_ken_set_limit(UltVm *vm) { return ken_vec(vm, 4); }
// ref: FighterKineticEnergyGravity::set_accel / set_stable_speed / set_limit_speed / set_speed (energy, f32): the y terms
static int fkg_float(UltVm *vm, int field)
{
    UltEnergy *g = enh_energy(vm, NULL);
    if (!g) return 0;
    f32 f = a64_f(vm, 0);
    if (field == 0) g->accel[1] = f;
    else if (field == 1) g->stable[1] = f;
    else if (field == 2) g->limit[1] = f, g->keep_accel |= ULT_EN_LIMIT_SET;
    else g->speed[1] = f;
    return 0;
}
static int n_fkg_set_accel(UltVm *vm) { return fkg_float(vm, 0); }
static int n_fkg_set_stable(UltVm *vm) { return fkg_float(vm, 1); }
static int n_fkg_set_limit(UltVm *vm) { return fkg_float(vm, 2); }
static int n_fkg_set_speed(UltVm *vm) { return fkg_float(vm, 3); }
// ref: FighterKineticEnergyGravity::get_accel / get_stable_speed (energy) -> f32 (s0): the y terms; Simon's fn_1b690 saves them in the status work before it sets the air special's own (claim ult.simon.air-s-gravity)
static int n_fkg_get_accel(UltVm *vm)
{
    UltEnergy *g = enh_energy(vm, NULL);
    a64_retf(vm, g ? g->accel[1] : 0.0F);
    return 0;
}
static int n_fkg_get_stable(UltVm *vm)
{
    UltEnergy *g = enh_energy(vm, NULL);
    a64_retf(vm, g ? g->stable[1] : 0.0F);
    return 0;
}
// ref: FighterKineticEnergyController::set_accel_x_mul / set_accel_x_add (energy, f32): the control energy's x acceleration terms (accel = add * sign(stick) + mul * stick; Marth's Dolphin Slash)
static int n_fkc_set_accel_x_mul(UltVm *vm) { UltEnergy *g = enh_energy(vm, NULL); if (g) g->mul_x = a64_f(vm, 0); return 0; }
static int n_fkc_set_accel_x_add(UltVm *vm) { UltEnergy *g = enh_energy(vm, NULL); if (g) g->add_x = a64_f(vm, 0); return 0; }
// ref: FighterKineticEnergyController::mul_x_speed_max(energy, f32): the control energy's x speed limit times f
static int n_fkc_mul_x_speed_max(UltVm *vm) { UltEnergy *g = enh_energy(vm, NULL); if (g && g->stable[0] >= 0.0F) g->stable[0] *= a64_f(vm, 0); return 0; }
// ref: FighterKineticEnergyController::set_accel_y_mul(energy, f32) and sv_kinetic_energy::set_accel_y_mul(L, id, f32): the control energy's y acceleration factor
static int n_fkc_set_accel_y_mul(UltVm *vm) { UltEnergy *g = enh_energy(vm, NULL); if (g) g->mul_y = a64_f(vm, 0); return 0; }
static int n_sv_ke_set_accel_y_mul(UltVm *vm)
{
    NEED_ENT(vm);
    UltEnergy *g = ke_arg(vm);
    if (g) g->mul_y = as_num(sv_arg(CX(vm), 2));
    return 0;
}
// ref: ...::set_accel_y_add / mul_y_accel_mul / mul_y_accel_add / mul_y_speed_max (the y terms of the control energy), as the x ones
static int n_fkc_set_accel_y_add(UltVm *vm) { UltEnergy *g = enh_energy(vm, NULL); if (g) g->add_y = a64_f(vm, 0); return 0; }
static int n_fkc_mul_y_speed_max(UltVm *vm) { UltEnergy *g = enh_energy(vm, NULL); if (g && g->stable[1] >= 0.0F) g->stable[1] *= a64_f(vm, 0); return 0; }
static int n_sv_ke_set_accel_y_add(UltVm *vm)
{
    NEED_ENT(vm);
    UltEnergy *g = ke_arg(vm);
    if (g) g->add_y = as_num(sv_arg(CX(vm), 2));
    return 0;
}
static int n_sv_ke_mul_y_accel_mul(UltVm *vm)
{
    NEED_ENT(vm);
    UltEnergy *g = ke_arg(vm);
    if (g) g->mul_y = g->mul_y * as_num(sv_arg(CX(vm), 2));
    return 0;
}
static int n_sv_ke_mul_y_accel_add(UltVm *vm)
{
    NEED_ENT(vm);
    UltEnergy *g = ke_arg(vm);
    if (g) g->add_y = g->add_y * as_num(sv_arg(CX(vm), 2));
    return 0;
}
static int n_sv_ke_mul_y_speed_max(UltVm *vm)
{
    NEED_ENT(vm);
    UltEnergy *g = ke_arg(vm);
    if (g && g->stable[1] >= 0.0F) g->stable[1] *= as_num(sv_arg(CX(vm), 2));
    return 0;
}
// ref: FighterKineticEnergyMotion::set_speed_mul(energy, f32) / set_angle(energy, f32): the motion energy's scale (applied to its speed now) and angle (the status's own)
static int n_fkm_set_speed_mul(UltVm *vm)
{
    UltEnergy *g = enh_energy(vm, NULL);
    if (g) {
        f32 m = a64_f(vm, 0);
        g->speed[0] *= m;
        g->speed[1] *= m;
    }
    return 0;
}
// ref: FighterKineticEnergyMotion::set_speed_mul_2nd(energy, Vector2f const&): the motion energy's second multiplier per axis (the sword fighters' Dolphin Slash: (1, 1 + (dir_pass_mul_y_max - 1) x angle / dir_mul_value),
// Roy 1.08 at 40 degrees; claim ult.marth.hi-angle). Folded into the motion energy's standing multiplier as sv_kinetic_energy::set_speed_mul_2nd is.
static int n_fkm_set_speed_mul_2nd(UltVm *vm)
{
    NEED_ENT(vm);
    UltEnergy *g = enh_energy(vm, NULL);
    f32 v[2] = { 1.0F, 1.0F };
    a64_rd(vm, vm->x[1], v, sizeof v);
    if (g && g == &ult_ext(E(vm))->en[ULT_KE_MOTION]) {
        ult_ext(E(vm))->mot_mul = v[0];
        ult_ext(E(vm))->mot_muly = v[1], ult_ext(E(vm))->mot_muly_on = 1;
    }
    return 0;
}
// ref: GroundModule::get_correct(boma): GROUND_CORRECT_KIND_* now. In the air: the kind the status last set (init_settings, GroundModule::correct), NONE 0 when none was; on the floor GROUND 1 whatever
// was set (the floor's kinds are not told apart: Banjo's Beakbomb asks for GROUND with its cliff-check flag down and the game's dash still stops at the edge, sp_buddy_rear_art 371, so the flag's
// own conditions are not all met here; answering GROUND keeps the cliff stop the status set).
// (it answered NONE in the air whatever was set, so lua2cpp_common's sub_set_ground_correct_by_situation, which sets AIR (5) when the kind differs and returns whether it changed it, said
// "changed" every tick in the air: Banjo's SPECIAL_S_FAIL loop took that for a landing and lay DOWN 49 units over the floor, PB-W-I2; claim ult.lua.get-correct-air)
static int n_g_get_correct(UltVm *vm)
{
    NEED_ENT(vm);
    u8 ck = ult_cext(E(vm))->correct_air;
    vm->x[0] = E(vm)->situation == SM_GROUND ? 1 : ck ? (u64)(ck - 1u) : 0;
    return 0;
}
// ref: GroundModule::get_touch_normal_consider_gravity(boma, flag) / SlopeModule::floor_diff_l / _r: flat floors
static int n_g_flat_normal(UltVm *vm) { return n_g_touch_normal(vm); }
// ref: ModelModule::joint_global_position_with_offset(boma, joint, Vector3f const& offset, Vector3f& out, bool): the offset taken in the joint's own frame, in the world. Long-Stem Strike's
// CENTER (5 up "throw", lua2cpp_packun fn_23410) leads the tilting pot's turn: with the offset added in world space the centre never got ahead of "rot" and the turn stayed at its slow
// start speed (sp_packun_lw_tilt 372 .. 377: 9 degrees a frame in the game, 4 here; claim ult.packun.lw-hit-ground)
static int n_mdl_joint_pos_offset(UltVm *vm)
{
    NEED_ENT(vm);
    Vec3 jp;
    f32 off[3] = { 0, 0, 0 };
    a64_rd(vm, vm->x[2], off, sizeof off);
    if (!ult_joint_world_offset(W(vm), E(vm), vm->x[1] & 0xFFFFFFFFFFull, v3(off[0], off[1], off[2]), &jp)) jp = v3(E(vm)->posture.pos.x + off[0], E(vm)->posture.pos.y + off[1], E(vm)->posture.pos.z + off[2]);
    f32 o[3] = { jp.x, jp.y, jp.z };
    a64_wr(vm, vm->x[3], o, sizeof o);
    return 0;
}

// ref: ModelModule::joint_global_axis(boma, joint, int axis, bool) -> Vector3f (by value in s0 .. s2): the joint's world axis. Byleth's hang test (fn_2ef60: the fighter held upside down at the whip's end)
// reads the up axis of upside_down_joint_id; the sim's poses stand upright (0, 1, 0). Claim ult.master.sword-catch
static int n_mdl_joint_axis(UltVm *vm)
{
    for (int i = 0; i < 3; i++) vm->v[i].d[0] = vm->v[i].d[1] = 0;
    vm->v[1].f[0] = 1.0F;
    return 0;
}

// ref: BattleObjectWorld::gravity_pos(): the gravity centre of the stage (none on these stages: zeros; a guest vector kept per VM; claim ult.lua.gravity-pos)
static int n_bow_gravity_pos(UltVm *vm)
{
    if (!vm->zero_vec) vm->zero_vec = a64_data_alloc(vm, 16);   // (kept in the VM: a VM unloaded and another made at its address must not reuse it, ult_lua.c agent_evict)
    vm->x[0] = vm->zero_vec;
    return 0;
}
// ref: ModelModule::joint_global_offset_from_top(boma, joint, Vector3f& out): the joint's place relative to the top node, x along the facing (claim ult.lua.joint-offset-top)
static int n_mdl_joint_offset_top(UltVm *vm)
{
    NEED_ENT(vm);
    Vec3 jp = E(vm)->posture.pos;
    if (!ult_joint_world(W(vm), E(vm), vm->x[1] & 0xFFFFFFFFFFull, &jp)) jp = E(vm)->posture.pos;
    f32 lr = (f32)E(vm)->posture.facing;
    f32 o[3] = { (jp.x - E(vm)->posture.pos.x) * lr, jp.y - E(vm)->posture.pos.y, jp.z - E(vm)->posture.pos.z };
    a64_wr(vm, vm->x[2], o, sizeof o);
    return 0;
}

// ref: StatusModule::change_status_request(boma, status, bool): the status to change to (the engine runs the change after this line)
static int n_s_change_status_request(UltVm *vm)
{
    NEED_ENT(vm);
    ult_request_status(E(vm), (s32)vm->x[1]);
    // Sora's Counterattack sends its attacker into TRAIL_REBOUND from SPECIAL_LW_REBOUND's main (the request on the attacker's accessor): the change is taken in that tick through
    // the attacker's hit stop, which it ends (sp_trail_counter 354: Fox's hitlag 6 -> 0, TRAIL_REBOUND frame 0; claim ult.trail.counter)
    bool ok;
    const s32 trb = (s32)ult_lua_cval("FIGHTER_STATUS_KIND_TRAIL_REBOUND", &ok);
    if (ok && (s32)vm->x[1] == trb && E(vm)->kind == SM_KIND_FIGHTER) {
        UltExt *x = ult_ext(E(vm));
        x->stop_hit = x->stop_hit_total = x->stop_damage = 0;
        x->stopped = 0;
    }
    return 0;
}
// ref: MotionModule::set_frame_sync_anim_cmd(boma, f32 frame, bool, bool, bool): the motion jumps to the frame with its scripts brought along (the scripts restart there, the commands
// of the frames before are not replayed). The first bool true in every recorded call. The second: true (Sora's counter strike out of a reflected weapon, SPECIAL_LW_ATTACK from
// rebound_attack_start_frame 4) runs the scripts through the step the jump stands for at once: the strike's frame(7) boxes at the third record, sp_trail_counter_laser 354; false
// (Greninja's Substitute rush, the ground motion taken over at frame 2 in the rush's third tick) leaves that step to the motion's next: the frame(5) boxes come with the motion's
// frame 5, sp_gekkouga_counter_hit 379. A call for the frame the motion stands at does nothing (Lucario's Aura Sphere and Mewtwo's Shadow Ball charge, frame 0 at the charge's
// motion change: sp_lucario_aurasphere / sp_mewtwo_shadowball pass with and without the jump). Claim ult.lua.frame-sync-anim-cmd
static int n_m_set_frame_sync(UltVm *vm)
{
    NEED_ENT(vm);
    UltExt *x = ult_ext(E(vm));
    const f32 to = a64_f(vm, 0);
    if (g_ult_lua_trace) fprintf(g_ult_lua_trace, "  set_frame_sync_anim_cmd(%g, %d %d %d) motion frame %g\n", (double)to, (int)(vm->x[1] & 1), (int)(vm->x[2] & 1), (int)(vm->x[3] & 1), (double)x->frame);
    const UltMotionDef *m = ult_motion_def(W(vm), E(vm), x->motion);
    if (!m || to == x->frame) return 0;
    ult_change_motion(W(vm), E(vm), m->kind, to, x->rate);
    if (!(vm->x[2] & 1)) E(vm)->scripts[0].timer += x->rate;   // (the game script's step waits for the motion's next)
    return 0;
}
// ref: MotionModule::set_frame(boma, f32 frame, bool): the playing motion jumps to that frame
static int n_m_set_frame(UltVm *vm)
{
    NEED_ENT(vm);
    ult_ext(E(vm))->frame = a64_f(vm, 0);
    return 0;
}
// ref: sv_fighter_util::get_default_fighter_param_ground_brake / _air_brake_x(L): the fighter's params, pushed as a number
static int n_sv_default_ground_brake(UltVm *vm)
{
    NEED_ENT(vm);
    f32 v = ult_fp(W(vm), E(vm), "ground_brake");
    sv_ret(CX(vm), (UltLuaVal){ L2C_NUM, 0, raw_f(v) });
    vm->x[0] = 1;
    a64_retf(vm, v);   // (the function also returns the number in s0 and the caller builds its L2CValue from that: Zero Suit Samus's Plasma Whip out of a dash; claim ult.lua.default-param-s0)
    return 0;
}
static int n_sv_default_air_brake_x(UltVm *vm)
{
    NEED_ENT(vm);
    f32 v = ult_fp(W(vm), E(vm), "air_brake_x");
    sv_ret(CX(vm), (UltLuaVal){ L2C_NUM, 0, raw_f(v) });
    vm->x[0] = 1;
    a64_retf(vm, v);   // (the function also returns the number in s0 and the caller builds its L2CValue from that: Zero Suit Samus's Plasma Whip out of a dash; claim ult.lua.default-param-s0)
    return 0;
}

f32 ult_jump_speed_y(f32 h, f32 g);
// ref: KineticUtility::get_jump_speed_y(f32 h, f32 g): the launch speed that climbs h under gravity g
static int n_ku_jump_speed_y(UltVm *vm)
{
    a64_retf(vm, ult_jump_speed_y(a64_f(vm, 0), a64_f(vm, 1)));
    return 0;
}
// ref: sv_math::vec2_rot(f32 x, f32 y, f32 angle) -> Vector2f: the vector turned by the angle (radians)
static int n_sv_vec2_rot(UltVm *vm)
{
    f32 x = a64_f(vm, 0), y = a64_f(vm, 1), s, c;
    ult_sincos(a64_f(vm, 2), &s, &c);
    f32 rx = x * c - y * s, ry = x * s + y * c;
    vm->v[0].d[0] = 0;
    vm->v[0].d[1] = 0;
    vm->v[0].f[0] = rx;
    vm->v[0].f[1] = ry;   // (also packed in d0, as the other Vector2f results: the lua reads the second float from lane 1; Kazuya's Demon Flip hit, sp_demon_ground 497)
    vm->v[1].d[0] = 0;
    vm->v[1].d[1] = 0;
    vm->v[1].f[0] = ry;
    return 0;
}
// ref: sv_module_access::slope / search(L) and sv_system::battle_object(L): the module's / object's pointer, pushed
static int n_sv_module_ptr(UltVm *vm)
{
    NEED_ENT(vm);
    sv_ret(CX(vm), (UltLuaVal){ L2C_PTR, 0, CX(vm)->boma });
    vm->x[0] = 1;
    return 0;
}
static int n_sv_system_battle_object(UltVm *vm)
{
    NEED_ENT(vm);
    sv_ret(CX(vm), (UltLuaVal){ L2C_PTR, 0, CX(vm)->bobj });
    vm->x[0] = 1;
    return 0;
}
// ref: sv_fighter_util::get_default_fighter_param_walk_speed_max(L)
static int n_sv_default_walk_speed_max(UltVm *vm)
{
    NEED_ENT(vm);
    f32 v = ult_fp(W(vm), E(vm), "walk_speed_max");
    sv_ret(CX(vm), (UltLuaVal){ L2C_NUM, 0, raw_f(v) });
    vm->x[0] = 1;
    a64_retf(vm, v);   // (the function also returns the number in s0 and the caller builds its L2CValue from that: Zero Suit Samus's Plasma Whip out of a dash; claim ult.lua.default-param-s0)
    return 0;
}
// ref: sv_kinetic_energy::set_accel_x_add(L, id, f32): the control energy's add term
static int n_sv_ke_set_accel_x_add(UltVm *vm)
{
    NEED_ENT(vm);
    UltEnergy *g = ke_arg(vm);
    if (g) g->add_x = as_num(sv_arg(CX(vm), 2));
    return 0;
}
// ref: AttackModule::is_infliction(boma, kinds): as is_infliction_status (the engine keeps one flag)
static int n_atk_is_infliction_kind(UltVm *vm) { return n_atk_is_infliction(vm); }
// ref: StatusModule::is_situation_changed(boma): the situation differs from the last frame's
static int n_s_is_situation_changed(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = ult_cext(E(vm))->prev_sit != (u8)E(vm)->situation;
    return 0;
}
// ref: TeamModule::team_no(boma): the fighter's team (its port in a free-for-all)
static int n_team_no(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = (u64)(u32)E(vm)->fighter.port;
    return 0;
}
// ref: __cxa_guard_acquire(guard): a function-local static's first initialisation: always the first (the set-up code ran it before; nothing persists)
static int n_cxa_guard_acquire(UltVm *vm) { vm->x[0] = 1; return 0; }
// ref: app::FighterSpecializer_GameWatch::init_panel(boma) (main+0xA84470): INSTANCE_WORK_ID_INT 0xC1 takes the value of 0xC2 (the panel the Judge rolled), then 0xC2 is -1 (claim ult.gamewatch.init-panel)
static int n_gw_init_panel(UltVm *vm)
{
    NEED_ENT(vm);
    UltExt *x = ult_ext(E(vm));
    s32 v = 0;
    (void)ult_wk_get_int(x, 0x100000C2u, &v);
    (void)ult_wk_set_int(x, 0x100000C1u, v);
    (void)ult_wk_set_int(x, 0x100000C2u, -1);
    return 0;
}
// ref: __cxa_guard_release(guard): the static is made; the guard is not kept (every call starts from the image as it was: a64_undo_image)
static int n_cxa_guard_release(UltVm *vm) { (void)vm; return 0; }

// ref: KineticModule::unable_energy_all(boma): every energy off
static int n_k_unable_all(UltVm *vm)
{
    NEED_ENT(vm);
    for (s32 k = 0; k < ULT_KE_COUNT; k++) ult_energy_enable(E(vm), k, false);
    return 0;
}

// ref: KineticModule::clear_speed_attr(boma, attr): the speed of every energy with that reserve attribute set to zero. Only KINETIC_ENERGY_RESERVE_ATTRIBUTE_MAIN is asked for (Ganondorf's
// air Flame Choke catch before it sets the carried fall; lua2cpp_ganon SPECIAL_AIR_S_CATCH): the motion, gravity, control and stop energies. Claim ult.ganon.choke-air-catch
static int n_k_clear_speed_attr(UltVm *vm)
{
    NEED_ENT(vm);
    UltExt *x = ult_ext(E(vm));
    static const s32 kMain[4] = { ULT_KE_MOTION, ULT_KE_GRAVITY, ULT_KE_CONTROL, ULT_KE_STOP };
    for (s32 i = 0; i < 4; i++) x->en[kMain[i]].speed[0] = x->en[kMain[i]].speed[1] = 0.0F;
    return 0;
}

// ref: FighterManager::one_on_one_ratio(manager) -> f32: the 1v1 damage ratio the match rules give (1.2 in a two-fighter match: hits_grab's 8.4 -> 10.08)
static int n_fm_one_on_one_ratio(UltVm *vm) { a64_retf(vm, 1.2F); return 0; }
// ref: sv_math::vec2_dot(x0, y0, x1, y1) -> f32
static int n_sv_vec2_dot(UltVm *vm)
{
    a64_retf(vm, a64_f(vm, 0) * a64_f(vm, 2) + a64_f(vm, 1) * a64_f(vm, 3));
    return 0;
}
// ref: sv_math::vec2_length_square(f32, f32) -> f32
static int n_sv_vec2_length_square(UltVm *vm)
{
    a64_retf(vm, a64_f(vm, 0) * a64_f(vm, 0) + a64_f(vm, 1) * a64_f(vm, 1));
    return 0;
}
// ref: sv_kinetic_energy::is_enable(L, id) -> bool pushed; get_brake(L, id) -> Vector2f
static int n_sv_ke_is_enable(UltVm *vm)
{
    NEED_ENT(vm);
    s32 id = (s32)as_int(sv_arg(CX(vm), 1));
    sv_ret(CX(vm), (UltLuaVal){ L2C_BOOL, 0, id >= 0 && id < ULT_KE_COUNT && (ult_cext(E(vm))->en_on >> id & 1) });
    vm->x[0] = 1;
    return 0;
}
static int n_sv_ke_get_brake(UltVm *vm)
{
    NEED_ENT(vm);
    const UltEnergy *g = ke_arg(vm);
    vm->v[0].d[0] = 0;
    vm->v[0].d[1] = 0;
    vm->v[0].f[0] = g ? g->brake[0] : 0.0F;
    vm->v[1].d[0] = 0;
    vm->v[1].d[1] = 0;
    vm->v[1].f[0] = g ? g->brake[1] : 0.0F;
    return 0;
}

// ref: MotionModule::set_reverse(boma, bool): play the motion backwards (a reverse flag on the rate); the dash attack sets it false
static int n_m_set_reverse(UltVm *vm)
{
    NEED_ENT(vm);
    {   // (blend_ease bit 2 is the reverse flag, read by ult_pose_local; ult_change_motion clears it)
        UltExt *rx = ult_ext(E(vm));
        rx->blend_ease = (u8)((rx->blend_ease & ~4u) | ((vm->x[1] & 1) ? 4u : 0u));
    }
    if (g_ult_lua_trace) fprintf(g_ult_lua_trace, "  set_reverse(%d)\n", (int)(vm->x[1] & 1));
    return 0;
}

// ref: DamageModule::set_reaction_mul_2nd(boma, f32): the second reaction multiplier of the damage this fighter takes (heavy armour and the like)
static int n_dm_set_reaction_mul_2nd(UltVm *vm)
{
    if (g_ult_lua_trace) { fprintf(g_ult_lua_trace, "  set_reaction_mul_2nd(%g)\n", (double)a64_f(vm, 0)); }
    const f32 m = a64_f(vm, 0);
    if (CX(vm)->e) ult_ext(E(vm))->react_mul2 = m == 1.0F ? 0.0F : m;   // (1 is none: the status code sets it back so; ult_damage.c apply_hit)
    return 0;
}

// ref: ControlModule::get_attack_air_kind(boma): FIGHTER_COMMAND_ATTACK_AIR_KIND_* (N 1, F 2, B 3, HI 4, LW 5, NONE 0) of the aerial the stick
// asked for when the button went down; the engine reads the stick at the status's first tick (ult_attack_air_kind; claim ult.input.attack-air-kind)
static int n_c_attack_air_kind(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = (u64)(ult_attack_air_kind(W(vm), E(vm)) + 1);
    return 0;
}
// ref: sv_fighter_util::get_attack_s3_s_motion / _hi3_ / _lw3_ (lua, ...): the motion of the tilt (a hash returned in x0); the common
// table only has the plain ones (fighters with a second tilt motion override it in their own module)
static int sv_motion_hash(UltVm *vm, const char *name)
{
    NEED_ENT(vm);
    vm->x[0] = ult_hash40(name);   // (a Hash40 returned in x0, not on the lua stack)
    return 0;
}
// (Ryu and Ken (fighter kinds 60 / 61, `kind & -2 == 60` in the game's code) start the tilts in their strong motions: attack_s3_s_s, attack_hi3_s, attack_lw3_s; ult_ft_ryu.c switches to the weak ones; claim ult.ryu.weak-branch)
static bool sv_ryu_kind(UltVm *vm) { return CX(vm)->e && (!strcmp(ult_char(W(vm), CX(vm)->e)->base.name, "ryu") || !strcmp(ult_char(W(vm), CX(vm)->e)->base.name, "ken")); }
static int n_sv_attack_s3_s_motion(UltVm *vm) { return sv_motion_hash(vm, sv_ryu_kind(vm) ? "attack_s3_s_s" : "attack_s3_s"); }
static int n_sv_attack_hi3_motion(UltVm *vm) { return sv_motion_hash(vm, sv_ryu_kind(vm) ? "attack_hi3_s" : "attack_hi3"); }
static int n_sv_attack_lw3_motion(UltVm *vm) { return sv_motion_hash(vm, sv_ryu_kind(vm) ? "attack_lw3_s" : "attack_lw3"); }

// ---- DamageInfo -------------------------------------------------------------------------------------------------------------

// ref: app::DamageInfo::new_l2c_table(): a table of the damage info's fields, the common table's callbacks fill it
static int n_damageinfo_table(UltVm *vm)
{
    vm->x[0] = ult_lua_table_new(vm, 8);
    return vm->fault != NULL;
}

// ---- link events (Pyra / Mythra's swap: claim ult.elight.change-event) ----------------------------------------------------------------

// ref: app::FighterElementLinkEventChange::new_l2c_table() and LinkEvent::store_l2c_table(): an L2CValue table at x8, the first with the constructor callback
static int n_linkevent_table(UltVm *vm)
{
    u64 t = ult_lua_linkevent_table(vm);
    if (!t) return a64_fault(vm, "link event table");
    if (g_brave_event_obj && vm->x[0] == g_brave_event_obj) {   // (the stored event of Kazap's question: its answer under 0x7ad7b88f7, which SPECIAL_S_ATTACK3's loop reads)
        ult_lua_table_set_bool(vm, t, 0x7ad7b88f7ull, g_brave_event_reached);
        g_brave_event_obj = 0;
    }
    wrv(vm, vm->x[8], L2C_TABLE, t);
    return 0;
}
// the constructor the table's callback is: a 0x40-byte object whose vtable's slot 1 is the destructor
static int n_linkevent_new(UltVm *vm)
{
    u64 o = a64_alloc(vm, 0x40), vt = a64_alloc(vm, 0x20);
    if (!o || !vt) return a64_fault(vm, "link event object");
    a64_wr64(vm, vt + 8, a64_stub_addr(vm, "ult$linkevent_del"));
    a64_wr64(vm, o, vt);
    vm->x[0] = o;
    return 0;
}

// ref: LinkEvent::load_from_l2c_table(event, table): the event takes the table's kind (key link_event_kind_) and, for the throw and motion events, the motion hash (key 0xc3e3c1ede); kept in the
// event object (+8, +16) for send_event_nodes_struct, which tells Kazuya's hold (ult_ft_demon_hold.c, claim ult.demon.dive-hold)
static int n_linkevent_load(UltVm *vm)
{
    u64 o = vm->x[0];
    UltLuaVal t = rdv(vm, vm->x[1]), k = { 0, 0, 0 }, m = { 0, 0, 0 };
    if (o && t.type == L2C_TABLE) {
        (void)ult_lua_table_hash_get(vm, t.raw, ult_hash40("link_event_kind_"), &k);
        (void)ult_lua_table_hash_get(vm, t.raw, 0xc3e3c1edeull, &m);
    }
    if (o) {
        a64_wr64(vm, o + 8, k.raw & 0xFFFFFFFFFFull);
        a64_wr64(vm, o + 16, m.raw & 0xFFFFFFFFFFull);
    }
    return 0;
}

// ---- the Ice Climbers (ult_nana.c; FighterSpecializer_Popo's C++, claim ult.nana.specializer) ---------------------------------------------------------

// ref: FighterSpecializer_Popo::init_lr_special_s_partner(boma): the climber faces the other way from its partner (main+0xFBF8C0: set_lr(-partner lr))
static int n_popo_init_lr_partner(UltVm *vm)
{
    NEED_ENT(vm);
    Entity *o = ult_nana_partner(W(vm), E(vm));
    if (o) E(vm)->posture.facing = -o->posture.facing;
    return 0;
}
// ref: FighterSpecializer_Popo::get_partner_position(boma) -> Vector3f (s0, s1, s2): where the partner stands (its own when it has none)
static int n_popo_partner_pos(UltVm *vm)
{
    NEED_ENT(vm);
    Entity *o = ult_nana_partner(W(vm), E(vm));
    Vec3 p = o ? o->posture.pos : E(vm)->posture.pos;
    for (int i = 0; i < 3; i++) {
        vm->v[i].d[0] = 0;
        vm->v[i].d[1] = 0;
    }
    vm->v[0].f[0] = p.x;
    vm->v[1].f[0] = p.y;
    vm->v[2].f[0] = p.z;
    return 0;
}
// ref: FighterSpecializer_Popo::change_status_special_s_partner(boma) (main+0xFBFB30): Nana's couple form ends when the partner's status has: with Popo in WAIT she goes to WAIT too
// (the record: Popo's WAIT at 564, hers at 565); while he is in another status she stays
static int n_popo_change_status_s_partner(UltVm *vm)
{
    NEED_ENT(vm);
    Entity *o = ult_nana_partner(W(vm), E(vm));
    if (o && ult_cext(o)->status == UST_WAIT && E(vm)->situation == SM_GROUND) ult_ext(E(vm))->next_status = UST_WAIT;
    return 0;
}
// ref: FighterSpecializer_Popo::get_partner_motion_kind(Fighter&) -> Hash40: the motion the other climber asked this one to play
static int n_popo_partner_motion_kind(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = ult_cext(E(vm))->partner_motion;
    return 0;
}

// ---- Min Min ----------------------------------------------------------------------------------------------------------------------------------------

// ref: FighterSpecializer_Tantan::is_status_kind_attack(int status) -> bool: Min Min's own attack statuses, 481 .. 496 (main+0x1227750: status - 0x1e1 < 0x10; claim ult.tantan.is-attack-range)
static int n_tantan_is_attack(UltVm *vm)
{
    s32 st = (s32)vm->x[0];
    vm->x[0] = st >= 481 && st <= 496;
    return 0;
}

// ref: FighterSpecializer_Tantan::check_attack_reverse(boma): outside status 496, with CHECK_REVERSE_LR off, a BEHIND arm (BEHIND_L with the left motion kind invalid, or BEHIND_R with the right one invalid)
// turns him round: set_back_command(-lr) and the work flag ATTACK_REVERSE_LR, which the status code reads to reverse_lr (claim ult.tantan.attack-reverse; sp_tantan_side 480: the side special
// with the stick away from the foe)
static bool tantan_kind_invalid(const UltExt *x, u32 id)
{
    u64 r = 0;
    if (!ult_wk_get_int64(x, id, &r)) return true;
    return r == 0x7fb997a80ull || r == (u64)(s64)(s32)0x7fb997a80ull || r == 0;
}
static int n_tantan_check_reverse(UltVm *vm);
// ref: GroundModule::ray_check_get_line_ignore_any(boma, from, to, mask) -> the passable line the arm's ray meets (none on the open stage). Min Min's arm helper (fn_51bf0) asks it in the arm's
// throw, once the wall ray found nothing; the game turns him round at the end of a behind arm (ATTACK_REVERSE_LR, sp_tantan_side 556); the check that sets the flag is not made here (below)
static int n_g_ray_any(UltVm *vm)
{
    NEED_ENT(vm);
    // (Min Min's arm helper asks this ray once per throw; the game runs check_attack_reverse from the owner's handler of the weapon's link events instead, the fist's end of reach: ult_ft_tantan_art.inc tm_move,
    // claim ult.tantan.attack-reverse. The sim's earlier call here turned him round at the arm's start)
    vm->x[0] = 0;
    return 0;
}
// ref: FighterSpecializer_Tantan::check_attack_reverse(boma); the game calls it from the owner's handler of the weapon's link events (the fist's reach end, one record after it: the recorded
// calls of sp_tantan_w48c_air1 1194 and sp_tantan_nrm_w46b_air2 380), and a call that turns him sets CHECK_REVERSE_LR too, so a second call does nothing
void ult_tantan_check_reverse(UltExt *x)
{
    if (x->status == 496) return;
    bool ok, f = false, bl = false, br = false;
    u32 cr = ult_lua_cval("FIGHTER_TANTAN_INSTANCE_WORK_ID_FLAG_ATTACK_CHECK_REVERSE_LR", &ok);
    if (ok && ult_wk_get_flag(x, cr, &f) && f) return;
    u32 bL = ult_lua_cval("FIGHTER_TANTAN_INSTANCE_WORK_ID_FLAG_ATTACK_BEHIND_L", &ok);
    if (ok) (void)ult_wk_get_flag(x, bL, &bl);
    u32 bR = ult_lua_cval("FIGHTER_TANTAN_INSTANCE_WORK_ID_FLAG_ATTACK_BEHIND_R", &ok);
    if (ok) (void)ult_wk_get_flag(x, bR, &br);
    bool rev = false;
    if (bl && tantan_kind_invalid(x, 0x100000C1u)) rev = true;
    else if (br && tantan_kind_invalid(x, 0x100000C0u)) rev = true;
    if (rev) {
        u32 rv = ult_lua_cval("FIGHTER_TANTAN_INSTANCE_WORK_ID_FLAG_ATTACK_REVERSE_LR", &ok);
        if (ok) (void)ult_wk_set_flag(x, rv, true);
        if (cr) (void)ult_wk_set_flag(x, cr, true);
    }
}
static int n_tantan_check_reverse(UltVm *vm)
{
    NEED_ENT(vm);
    ult_tantan_check_reverse(ult_ext(E(vm)));
    return 0;
}

// ref: GroundModule::get_shape_data_rhombus_modify_node_offset(boma, node hash) -> Vector3f (q0 lanes 0..2): the ECB's node offset (the collision shape is the engine's; none modified)
static int n_g_rhombus_offset(UltVm *vm)
{
    vm->v[0].d[0] = 0;
    vm->v[0].d[1] = 0;
    return 0;
}

// ref: FighterSpecializer_Tantan::get_spiral_param_float(Fighter&, int arm, Hash40 name) -> f32: a value of the arm's row of vl.prc's param_spiral (the six arms' tables)
static int n_tantan_spiral_param(UltVm *vm)
{
    NEED_ENT(vm);
    static u64 g;
    if (!g) g = ult_hash40("param_spiral");
    a64_retf(vm, ult_param_hash(W(vm), E(vm), ult_vl_row(g, (u32)(s32)vm->x[1]), vm->x[2] & 0xFFFFFFFFFFull));
    return 0;
}

// ref: SlowModule::mag(boma, int kind) -> f32: the slow motion's factor on this object (no slow in a match: 1)
static int n_slow_mag(UltVm *vm)
{
    a64_retf(vm, 1.0F);
    return 0;
}

// ref: FighterSpecializer_Tantan::get_spiral_power_up_attack(boma, bool, bool) -> f32: the power-up of an arm's attack (its spiral, the ARMS charge), which both callers in
// lua2cpp_tantan (0x48c4c, 0x4a658: status 481's main) hand to AttackModule::set_power_up. Unbound, the call faulted the main every tick and a hit on the arm's start
// left Min Min in 481 for good (fuzz, frozen tantan 481). The charge's power-up is not modelled: 1, the attack as it is (claim ult.tantan.spiral-power-up)
static int n_tantan_spiral_power_up(UltVm *vm)
{
    a64_retf(vm, 1.0F);
    return 0;
}

// ---- phase 6: the fighters whose specials stopped at one missing native (claim ult.lua.p6-natives) ------------------------------------

// ref: GroundModule::get_center_pos(boma) -> Vector2f in s0, s1: the body's centre (the feet stand in: effects and aims only)
// (GroundModule::get_center_pos returns the Vector2f by value, in the lanes of q0 / s1: the fighter's place)
static int n_g_center_pos(UltVm *vm)
{
    NEED_ENT(vm);
    vm->v[0].d[0] = 0;
    vm->v[0].d[1] = 0;
    vm->v[0].f[0] = E(vm)->posture.pos.x;
    vm->v[0].f[1] = E(vm)->posture.pos.y;   // (the lanes of q0: a caller that reads the Vector2f as <x, y>)
    vm->v[1].d[0] = 0;
    vm->v[1].d[1] = 0;
    vm->v[1].f[0] = E(vm)->posture.pos.y;
    return 0;
}
// ref: DamageModule::add_damage(boma, f32 damage, int): the fighter's own percent grows (Charizard's recoil)
static int n_dm_add_damage(UltVm *vm)
{
    NEED_ENT(vm);
    f32 d = a64_f(vm, 0);
    E(vm)->fighter.percent += d;
    // (the probe shows it as a 'hit' event on the fighter itself with the damage added: Flare Blitz's 6.0 at sp_plizardon_ground 503, as FT_ADD_DAMAGE's: claim ult.pichu.self-damage)
    HitEvent *ev = hitlog_add(W(vm), SM_HEV_HIT, -1, (s8)entity_index(W(vm), E(vm)));
    if (ev) ev->damage = d;
    return 0;
}
// ref: FighterControlModuleImpl::get_param_attack_lw4_flick_y(boma): the frames of the y flick that starts a down smash (common.prc attack_lw4_flick_y)
static int n_c_param_lw4_flick_y(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = (u64)(s64)ult_smash_flick(W(vm), E(vm), ULT_FLICK_LW4);   // (the stick sensitivity's pick: claim ult.input.stick-sensitivity)
    return 0;
}
// ref: sv_fighter_util::get_default_fighter_param_ground_speed_limit(L) -> float pushed: the common ground_speed_limit
static int n_sv_default_ground_speed_limit(UltVm *vm)
{
    NEED_ENT(vm);
    f32 v = ult_cp(W(vm), E(vm), "ground_speed_limit");
    sv_ret(CX(vm), (UltLuaVal){ L2C_NUM, 0, raw_f(v) });
    vm->x[0] = 1;
    a64_retf(vm, v);   // (the function also returns the number in s0 and the caller builds its L2CValue from that: Zero Suit Samus's Plasma Whip out of a dash; claim ult.lua.default-param-s0)
    return 0;
}
// ref: PostureModule::rot_y_lr(boma) -> float: the model's turn about y for its facing (the engine turns the model itself: ult_game.c; a stand-in, 0)
static int n_p_rot_y_lr(UltVm *vm) { a64_retf(vm, 0.0F); return 0; }
// ref: FighterSpecializer_Brave::get_special_lw_param_frame(boma, hash): the Hero's command menu timing (a stand-in: 1 frame)
static int n_brave_param_frame(UltVm *vm)
{
    // the frames of param_special_lw's entry `hash` (the command menu's blink start 360, time limit 480, ...), at least 1: the game scales them by its frame rate (1 at 60 Hz; claim ult.brave.menu-frames)
    NEED_ENT(vm);
    s32 f = (s32)ult_param_hash(W(vm), E(vm), ult_hash40("param_special_lw"), vm->x[1]);
    vm->x[0] = (u64)(f > 1 ? f : 1);
    return 0;
}
// ref: FighterSpecializer_Brave::set_sp(fighter, value, log) / add_sp(fighter, amount): the magic points (ult_brave.c, claim ult.brave.sp-start)
static int n_brave_set_sp(UltVm *vm) { NEED_ENT(vm); ult_brave_set_sp(ult_ext(E(vm)), vm->v[0].f[0]); return 0; }
// ref: FighterControlModuleImpl::get_stick_button_trigger(accessor, FIGHTER_CONTROLLER_STICK_BUTTON_*): the stick crossed its threshold toward that side on this tick (UP 0, DOWN 1, LEFT 2, RIGHT 3;
// the flick window's edge, +-0.25: Hero's command menu moves its cursor on it, sp_brave_m1 / m3; claim ult.brave.menu-cursor)
static int n_stick_button_trigger(UltVm *vm)
{
    NEED_ENT(vm);
    const UltPad *p = &ult_ext(E(vm))->pad;
    s32 id = (s32)vm->x[1];
    int ax = (id == 0 || id == 1) ? 1 : 0;
    s32 want = (id == 0 || id == 3) ? 1 : -1;
    vm->x[0] = (p->flick[ax] == 0 && p->flick_dir[ax] == want) ? 1 : 0;
    return 0;
}
static int n_brave_open_command(UltVm *vm) { NEED_ENT(vm); ult_brave_open_menu(W(vm), E(vm)); return 0; }
static int n_brave_from_index(UltVm *vm) { NEED_ENT(vm); vm->x[0] = (u64)(s64)ult_brave_command_from_index(ult_ext(E(vm)), (s32)vm->x[1]); return 0; }
// ref: get_special_lw_command_sp_cost(accessor, command, bool): vl.prc param_special_lw_command_data[command].sp
static int n_brave_sp_cost(UltVm *vm) { NEED_ENT(vm); a64_retf(vm, ult_vl_at(W(vm), E(vm), "param_special_lw_command_data", (u32)(s32)vm->x[1], "sp")); return 0; }
// ref: special_lw_cursor_decide: FLAG_DECIDE. The Switch's up + B on one record picks the last entry (sp_brave_art 760: Snooze, entry 4), so a stick press of the record moves the cursor before the pick
// (the lua's own cursor step is on the branch without a button; claim ult.brave.menu-cursor-decide)
static int n_brave_cursor_decide(UltVm *vm)
{
    NEED_ENT(vm);
    UltExt *x = ult_ext(E(vm));
    s32 idx = 0;
    (void)ult_wk_get_int(x, 0x100000C8u, &idx);
    if (x->pad.flick[1] == 0 && x->pad.flick_dir[1] > 0) idx = idx - 1 < 0 ? 3 : idx - 1;
    else if (x->pad.flick[1] == 0 && x->pad.flick_dir[1] < 0) idx = idx + 1 > 3 ? 0 : idx + 1;
    (void)ult_wk_set_int(x, 0x100000C8u, idx);
    (void)ult_wk_set_flag(x, 0x2100000Fu, true);
    return 0;
}
static int n_brave_decide_command(UltVm *vm) { NEED_ENT(vm); ult_brave_decide(W(vm), E(vm), (s32)(s8)vm->x[1]); return 0; }
// ref: FighterSpecializer_Brave::get_special_lw_various_kind2command(kind) (main+0x85A680): kinds 10 .. 23 are the commands 0 .. 13, 24 .. 29 the commands 15 .. 20, anything else 255
static int n_brave_kind2command(UltVm *vm)
{
    s32 k = (s32)vm->x[0], c = 255;
    if (k >= 10 && k <= 23) c = k - 10;
    else if (k >= 24 && k <= 29) c = k - 9;
    vm->x[0] = (u64)(s64)c;
    return 0;
}
// ref: get_special_lw_various_motion_kind(accessor, kind, air) (main+0x85C220): the motion list's entry for the kind (the ground or the air one); the entry of a kind is its command's special_lwN / special_air_lwN
static int n_brave_various_motion(UltVm *vm)
{
    s32 k = (s32)vm->x[1], c = 255;
    if (k >= 10 && k <= 23) c = k - 10;
    else if (k >= 24 && k <= 29) c = k - 9;
    // the kinds below 10 are Hocus Pocus' own outcomes; their motions are the rows of vl.prc param_special_lw_various_data (claims ult.brave.poison, ult.brave.various-kinds)
    if (k >= 0 && k < 10) {
        static const char *const kSuffix[10] = { "_negative3", "_common", "_negative2", "_negative", "_common", "_common", "_common", "_common", "_negative", "_positive" };
        char vm_name[48];
        snprintf(vm_name, sizeof vm_name, "%s%s", (vm->x[2] & 1) ? "special_air_lw15" : "special_lw15", kSuffix[k]);
        vm->x[0] = ult_hash40(vm_name);
        return 0;
    }
    char nm[32];
    snprintf(nm, sizeof nm, (vm->x[2] & 1) ? "special_air_lw%d" : "special_lw%d", (int)c + 1);
    vm->x[0] = c == 255 ? 0 : ult_hash40(nm);
    return 0;
}
static int n_brave_on_start(UltVm *vm) { NEED_ENT(vm); ult_brave_on_start(W(vm), E(vm)); return 0; }
static int n_brave_add_sp(UltVm *vm) { NEED_ENT(vm); ult_brave_add_sp(ult_ext(E(vm)), vm->v[0].f[0]); return 0; }

// ref: FighterKineticEnergyController::get_accel_x_mul(controller) -> float: 1 (no multiplier running)
static int n_retf_one(UltVm *vm) { a64_retf(vm, 1.0F); return 0; }

// ref: PostureModule::pos_2d(boma) -> Vector2f in s0, s1
static int n_p_pos_2d(UltVm *vm) { return n_g_center_pos(vm); }
// ref: FighterSpecializer_Inkling::get_ink_work_id(kind) -> the instance float that holds the ink: 82, Kirby's copy 107 (claim ult.inkling.ink)
static int n_inkling_ink_work_id(UltVm *vm) { vm->x[0] = (u32)vm->x[0] == 6 ? 107 : 82; return 0; }
// ref: FighterSpecializer_Inkling::get_ink_max / get_sub_ink_special_n / _lw (fighter) -> float: vl.prc param_private ink_max / sub_ink_special_n / sub_ink_special_lw
static int ink_param(UltVm *vm, const char *name)
{
    NEED_ENT(vm);
    a64_retf(vm, ult_param_hash(W(vm), E(vm), ult_hash40("param_private"), ult_hash40(name)));
    return 0;
}
static int n_inkling_ink_max(UltVm *vm) { return ink_param(vm, "ink_max"); }
static int n_inkling_sub_ink_n(UltVm *vm) { return ink_param(vm, "sub_ink_special_n"); }
static int n_inkling_sub_ink_lw(UltVm *vm) { return ink_param(vm, "sub_ink_special_lw"); }
// ref: FighterSpecializer_Inkling::change_ink(fighter, amount): the ink work float is set to the amount
static int n_inkling_change_ink(UltVm *vm)
{
    NEED_ENT(vm);
    ult_wk_set_float(ult_ext(E(vm)), strcmp(ult_char(W(vm), E(vm))->base.name, "kirby") ? 82 : 107, vm->v[0].f[0]);   // (a copying Kirby's tank is 107: get_ink_work_id; PB-U-KIRBY)
    return 0;
}
// ref: ArticleModule::get_joint_pos(boma, article, joint, target) -> Vector3f in s0..s2 (a stand-in: the fighter's place)
static int n_article_joint_pos(UltVm *vm)
{
    NEED_ENT(vm);
    Vec3 p = E(vm)->posture.pos;
    f32 jp[3];
    if (ult_article_joint_pos(W(vm), E(vm), (s32)vm->x[1], vm->x[2] & 0xFFFFFFFFFFull, jp)) p = v3(jp[0], jp[1], jp[2]);
    for (int i = 0; i < 3; i++) vm->v[i].d[0] = vm->v[i].d[1] = 0;
    vm->v[0].f[0] = p.x, vm->v[1].f[0] = p.y, vm->v[2].f[0] = p.z;
    return 0;
}
// ref: pickelobject::grid_position(Vector2f) -> Vector2f: the cell's corner (cells are 10 units wide: the block grid, a stand-in)
static int n_pickel_grid_position(UltVm *vm)
{
    f32 x = vm->v[0].f[0], y = vm->v[1].f[0];
    x = (f32)(s32)(x / 10.0F + (x < 0.0F ? -0.5F : 0.5F)) * 10.0F, y = (f32)(s32)(y / 10.0F + (y < 0.0F ? -0.5F : 0.5F)) * 10.0F;
    vm->v[0].d[0] = vm->v[0].d[1] = vm->v[1].d[0] = vm->v[1].d[1] = 0;
    vm->v[0].f[0] = x;
    vm->v[0].f[1] = y;
    vm->v[1].f[0] = y;
    return 0;
}
// ref: FighterControlModuleImpl::get_param_attack_hi4_flick_y(boma)
static int n_c_param_hi4_flick_y(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = (u64)(s64)ult_smash_flick(W(vm), E(vm), ULT_FLICK_HI4);   // (the stick sensitivity's pick: claim ult.input.stick-sensitivity)
    return 0;
}

// ---- Kirby's copy abilities (w26e; claim ult.kirby.copy-setup) ------------------------------------------------------------------------------

// The accessor a Kirby native is given: the fake boma of entity k is boma + 0x200 * (1 + k) (ult_lua.c boma_hook); anything else is the caller's own
static Entity *kirby_arg_entity(UltVm *vm, u64 p)
{
    LuaCtx *c = CX(vm);
    if (p >= c->boma + 0x200 && p < c->boma + 0x200 * (1 + (u64)c->w->nentities)) return &c->w->entities[(p - c->boma) / 0x200 - 1];
    return E(vm);
}
// ref: FighterSpecializer_Kirby::copy_setup(module, int slot, FighterKind kind, bool, bool metamon): Kirby takes the swallowed fighter's ability (IW_FLAG_COPY, IW_INT_COPY_CHARA, the slot): his
// special N pre (kirby SPECIAL_N pre) then picks the donor's status (FIGHTER_KIRBY_STATUS_KIND_<DONOR>_SPECIAL_N). The hat article and the donor's reserve articles come with it (not modelled here)
static int n_kirby_copy_setup(UltVm *vm)
{
    NEED_ENT(vm);
    UltExt *x = ult_ext(kirby_arg_entity(vm, vm->x[0]));
    ult_wk_set_flag(x, 0x20000102u, true);
    ult_wk_set_int(x, 0x100000FCu, (s32)(u32)vm->x[2]);
    ult_wk_set_int(x, 0x100000FDu, (s32)(u32)vm->x[1]);
    // the Pocket copies (Villager's, Isabelle's): nothing pocketed, INT_SPECIAL_N_OBJECT_CATEGORY (0xC3, the same id on Kirby: the copy statuses read MURABITO_IW_INT_SPECIAL_N_OBJECT_CATEGORY)
    // at BATTLE_OBJECT_CATEGORY_INVALID as the donor's own set-up leaves it (ult_game.c); at 0 the copy's main took the pocketed item out (TAKE_OUT, sp_kirby_copy_murabito / _shizue 541:
    // the game's SEARCH). PB-U-KIRBY, claim ult.kirby.copy-pocket.
    {
        bool okm = false, oks = false;
        const u32 km = ult_lua_cval("FIGHTER_KIND_MURABITO", &okm), ks = ult_lua_cval("FIGHTER_KIND_SHIZUE", &oks);
        if ((okm && (u32)vm->x[2] == km) || (oks && (u32)vm->x[2] == ks)) ult_wk_set_int(x, 0x100000C3u, 6);
    }
    // the copy's sound (se_kirby_special_n04, port 0, at the copy: 432 of every sp_kirby_copy_* log, the record before the star leaves): no script or lua plays it, so the copy's C++
    // (PB-U-KIRBY, claim ult.kirby.copy-se)
    const u64 l = ult_hash40("se_kirby_special_n04");
    u32 a[USE_NARGS] = { (u32)l, (u32)(l >> 32) & 0xFF, 0, 0, 0 };
    sim_emit(W(vm), kirby_arg_entity(vm, vm->x[0]), ULT_EV_SE, a, USE_NARGS);
    // the Inkling copy comes with a full tank (PB-U-KIRBY, claim ult.kirby.copy-ink): his ink float (Kirby's copy 107, get_ink_work_id) at the donor's ink_max. With it at 0 his
    // SPECIAL_N pre took the ink-charge branch, which Kirby's copy has no status for, and the neutral B did nothing (sp_kirby_copy_inkling 541: the game's INKLING_SPECIAL_N 788).
    bool ok = false;
    const u32 ink_kind = ult_lua_cval("FIGHTER_KIND_INKLING", &ok);
    if (ok && (u32)vm->x[2] == ink_kind)
        ult_wk_set_float(x, 107, ult_param_hash(W(vm), kirby_arg_entity(vm, vm->x[0]), ult_hash40("param_private"), ult_hash40("ink_max")));
    return 0;
}
// ref: FighterSpecializer_Kirby::get_copy_kind(module) -> FighterKind (KIND_NONE when he has no ability) / get_copy_slot_no(module) -> int
static int n_kirby_get_copy_kind(UltVm *vm)
{
    NEED_ENT(vm);
    const UltExt *x = ult_cext(kirby_arg_entity(vm, vm->x[0]));
    bool on = false;
    s32 k;
    vm->x[0] = ult_wk_get_flag(x, 0x20000102u, &on) && on && ult_wk_get_int(x, 0x100000FCu, &k) ? (u32)k : 0xFFFFFFFFu;
    return 0;
}
static int n_kirby_get_copy_slot(UltVm *vm)
{
    NEED_ENT(vm);
    const UltExt *x = ult_cext(kirby_arg_entity(vm, vm->x[0]));
    s32 k = 0;
    ult_wk_get_int(x, 0x100000FDu, &k);
    vm->x[0] = (u32)k;
    return 0;
}
// ref: sv_battle_object::entry_id(unsigned id) -> int: the entry (the port) of a fighter object
static int n_sv_bo_entry_id(UltVm *vm)
{
    NEED_ENT(vm);
    u32 id = (u32)vm->x[0];
    vm->x[0] = id >= 0x50000001u && id - 0x50000001u < (u32)W(vm)->nentities ? id - 0x50000001u : 0;
    return 0;
}

// the rest of FighterMotionModuleImpl's *_kirby_copy: the same natives on the donor-prefixed motion (ult_lua.c ult_kirby_copy_motion; claim ult.kirby.copy-motion)
u64 ult_kirby_copy_motion(UltVm *vm, u64 h);
static int n_m_end_frame_from_hash_kirby_copy(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[1] = ult_kirby_copy_motion(vm, vm->x[1] & 0xFFFFFFFFFFull);
    return n_m_end_frame_from_hash(vm);
}
static int n_fm_cancel_frame_kirby_copy(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[1] = ult_kirby_copy_motion(vm, vm->x[1] & 0xFFFFFFFFFFull);
    return n_fm_cancel_frame(vm);
}
static int n_m_force_inherit_kirby_copy(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[1] = ult_kirby_copy_motion(vm, vm->x[1] & 0xFFFFFFFFFFull);
    return n_m_change_motion_force_inherit(vm);
}
static int n_m_add_motion_partial_kirby_copy(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[2] = ult_kirby_copy_motion(vm, vm->x[2] & 0xFFFFFFFFFFull);
    return n_m_add_motion_partial(vm);
}

// ---- PB-FZ-C (2026-11-19): natives whose absence froze a status (the fuzzer's softlock / frozen / stuck rows, docs/FUZZ.md). A missing native faults the
// whole status function every tick, so the status never reaches its own change_status: each of these was the one call between a status and its exit.
// Read in the lifted natives (tools/ultimate_lift.py native, scratch only); claim ult.lua.fuzz-natives.

// ref: ControlModule::get_stick_prev_y(boma) -> f32: last frame's stick y (Game & Watch's Fire fall closes on it, SPECIAL_HI_FALL)
static int n_c_stick_prev_y(UltVm *vm)
{
    NEED_ENT(vm);
    a64_retf(vm, ult_cext(E(vm))->pad.prev[1]);
    return 0;
}
// ref: ControlModule::get_flick_no_reset_y(boma): as get_flick_no_reset_x in y (Robin's aerials pick the tome or the sword by it, ATTACK_AIR)
static int n_c_flick_no_reset_y(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = ult_cext(E(vm))->pad.flick_nr[1];
    return 0;
}
// ref: sv_math::is_zero(f32) -> bool: -1e-5 < v < 1e-5 (main+0x2275a00)
static int n_sv_is_zero(UltVm *vm)
{
    f32 v = a64_f(vm, 0);
    vm->x[0] = v > -1e-5F && v < 1e-5F;
    return 0;
}
// ref: FighterUtil::set_turn_squat_auto(boma), FighterSpecializer_Trail::set_turn_special_s(boma): a TurnModule turn with the fighter's own turn
// parameter (the facing itself is flipped by the status code's reverse_lr); the sim's TurnModule only counts the turn's frames, as set_turn
static int n_turn_auto(UltVm *vm)
{
    return n_turn_set_turn(vm);
}
// ref: FighterSpecializer_Popo::start_partner_turn(Fighter&) (main+0xfbfeb0): a climber whose partner faces the other way, and who is not turning
// already, starts a turn (special_lw_turn_angle) and raises the work flag 0x21000022 (Nana's down smash follows Popo's facing). The turn is the TurnModule's
// over the nine entries of param_private special_lw_turn_angle (20 .. 180 degrees); the posture's lr becomes the partner's past the half, on the fifth record
// (sp_popo_dsmash 395 / 555, the flag raised at 391 / 551; ult_status.c ult_status_exec; the climbers' models mirror, so the pose flips then; claim ult.nana.dsmash-turn)
static int n_popo_start_partner_turn(UltVm *vm)
{
    NEED_ENT(vm);
    Entity *o = ult_nana_partner(W(vm), E(vm));
    UltExt *x = ult_ext(E(vm));
    if (o && x->turn_frames <= 0 && o->posture.facing != E(vm)->posture.facing) {
        x->turn_frames = 9;
        (void)ult_wk_set_flag(x, 0x21000022u, true);
    }
    return 0;
}
// ref: FighterSpecializer_Popo::get_main_fighter_status_kind(Fighter&) (main+0xfc0110, not read): the main climber's (Popo's) status; Nana's CLIFF_CATCH asks it before it pulls him
// up (SPECIAL_HI_CLIFF_PULL_PARTNER while he waits in SPECIAL_HI_JUMP_PRE; claim ult.popo.belay-cliff)
static int n_popo_main_status(UltVm *vm)
{
    NEED_ENT(vm);
    Entity *l = player_active(W(vm), E(vm)->fighter.port);
    vm->x[0] = (u64)(s64)(l ? ult_cext(l)->status : -1);
    return 0;
}
// ref: FighterSpecializer_Popo::init_lr_special_hi_cliff_comp(boma) (main+0xfbfa10, not read): the climber pulled up to the partner's ledge faces it (the partner's hanging lr;
// sp_popo_belay_cliff_far 378 keeps -1 for the right ledge)
static int n_popo_init_lr_cliff_comp(UltVm *vm)
{
    NEED_ENT(vm);
    Entity *o = ult_nana_partner(W(vm), E(vm));
    if (o && ult_cext(o)->cliff_line >= 0 && ult_cext(o)->cliff_lr) E(vm)->posture.facing = (f32)ult_cext(o)->cliff_lr;
    return 0;
}
// ref: FighterUtil::get_air_ground_touch_info(boma, Vector2f *pos, Vector2f *normal) -> u32 (main+0x68e4c0): GroundModule's touch flags; for the first side
// touched in the order down (8), up (1), left (2), right (4) the touch position and normal are written (Meta Knight's Drill Rush ends on a floor or wall
// it drives into, SPECIAL_S)
static int n_fu_air_ground_touch_info(UltVm *vm)
{
    NEED_ENT(vm);
    const Entity *e = E(vm);
    u32 m = e->coll.mask_curr | e->coll.mask_stat, t = 0;   // (the contacts of the last step: the line ids are latched, n_g_is_touch)
    if (m & SM_COLL_CEIL) t |= 1;
    if (m & SM_COLL_RWALL) t |= 2;   // (the body's left side: n_g_is_touch)
    if (m & SM_COLL_LWALL) t |= 4;
    if ((m & SM_COLL_FLOOR) || e->situation == SM_GROUND) t |= 8;
    if (t) {
        Vec2 n = (t & 8) ? e->coll.floor_normal : (t & 1) ? e->coll.ceil_normal : (t & 2) ? e->coll.rwall_normal : e->coll.lwall_normal;
        f32 p[4] = { e->posture.pos.x, e->posture.pos.y, 0.0F, 0.0F }, q[4] = { n.x, n.y, 0.0F, 0.0F };
        if (vm->x[1]) a64_wr(vm, vm->x[1], p, sizeof p);
        if (vm->x[2]) a64_wr(vm, vm->x[2], q, sizeof q);
    }
    vm->x[0] = t;
    return 0;
}
// ref: FighterSpecializer_Popo::change_item_have_motion(Fighter&): swaps the item-holding partial layer (motion partial 2); the sim plays no item layer
// ref: FighterSpecializer_Metaknight::check_edge_special_lw: the floor's edges 100.1 to either side, as SPECIAL_LW_ATTACK's work floats RIGHT/LEFT_EDGE_DISTANCE_X
// for the cape's kinetic type, which the sim's does not read (the move can carry Meta Knight off a ledge the game stops him at; divergence ult.metaknight.cape-edge)
// ref: FighterSpecializer_Ridley::request_special_hi_wall_effect, FighterSpecializer_Inkling::lack_ink (the empty-tank flash and sound), EffectModule::kill_all,
// EffectModule::set_offset_to_next, sv_debug_draw::set_draw_color: presentation
// ref: ArticleModule::add_motion_2nd / set_weight (Meta Knight's cape layer in GUARD, Inkling's roller): an article's second animation layer, not modelled
// ref: FighterSpecializer_Brave::alloc_log_group(boma, work id): a shared hit log for the Lightning bolts of one cast (a bolt's hit then ends the others'
// on that victim); the sim's bolts keep their own logs (divergence ult.brave.lightning-log)
// ref: KineticEnergy::off_consider_ground_friction, GroundModule::detach, GroundModule::test_ground, LinkModule::off_model_constraint_flag, ComboModule::clear_setting
static int n_fz_nop(UltVm *vm) { (void)vm; return 0; }
// ref: FighterSpecializer_Demon::sub_rage_system(fighter, bool) (main+0x937030): a whiffed grab / Rage Drive grab takes 110 off Kazuya's rage pool (CATCH / ATTACK_RAGE end; claim ult.demon.rage-end)
static int n_demon_rage_whiff(UltVm *vm)
{
    NEED_ENT(vm);
    ult_demon_rage_whiff(W(vm), E(vm), (vm->x[1] & 1) != 0);
    return 0;
}
// ref: BattleObjectSlow::is_adjust(slow) -> bool: no slow in play
// ref: FighterUtil::is_exist_past_log_for_back_shield(id, boma) -> bool: the Franklin Badge's back hit log, no item
static int n_fz_zero(UltVm *vm) { vm->x[0] = 0; return 0; }
// ref: FighterInformation::gravity(info) -> f32: the fighter's gravity multiplier (1 outside items and stage effects)
static int n_fi_gravity(UltVm *vm) { a64_retf(vm, 1.0F); return 0; }
// ref: sv_kinetic_energy::mul_accel(L, id, x, y): the energy's acceleration scaled (Steve's glide turn, SPECIAL_HI_GLIDING / _WAIT, mul_accel(KE_STOP, -1, 1))
static int n_sv_ke_mul_accel(UltVm *vm)
{
    NEED_ENT(vm);
    UltEnergy *g = ke_arg(vm);
    if (g) {
        g->accel[0] *= as_num(sv_arg(CX(vm), 2));
        g->accel[1] *= as_num(sv_arg(CX(vm), 3));
    }
    return 0;
}
// ref: FighterUtil::start_catch_stop(boma, frames, f32) (main+0x694e40): the grabber's stop at a throw's release (Jigglypuff's THROW, STATUS_THROW_WORK_INT_STOP_FRAME),
// as a set hit stop of those frames
static int n_fu_start_catch_stop(UltVm *vm)
{
    return n_stop_set_hit_frame(vm);
}
// ref: FighterSpecializer_Luigi::delete_plunger(Fighter&, bool) (main+0xca1250): the Plunger article (3) is removed when it is out (Luigi's Poltergust
// pull ends, status 253)
static int n_luigi_delete_plunger(UltVm *vm)
{
    NEED_ENT(vm);
    ult_article_remove(W(vm), E(vm), 3);
    return 0;
}
// ref: FighterSpecializer_Packun::get_special_n_spikeball_speed_mul(Fighter&) -> f32 (main+0xe0e950): 1 unless the Ptooie ball is in its shot statuses, where
// the rise blends to shoot_moveup_speed_mul over loop_down_motion_frame; the sim answers 1 (divergence ult.packun.spikeball-rise)
static int n_packun_ball_speed_mul(UltVm *vm) { a64_retf(vm, 1.0F); return 0; }
// ref: FighterSpecializer_Ridley::get_special_s_ground_degree(boma) -> f32 (lifted): a ray down from the waist (grab_check_ground_angle_offset_x / _y);
// on a hit the floor normal's angle in degrees, else the status's work float RESERVE_TERM (0x1000007). Space Pirate Rush's drag compares it with the
// angle it started on to stop at a slope's change; the sim takes the floor under the fighter (grounded) as the ray's hit
static int n_ridley_ground_degree(UltVm *vm)
{
    NEED_ENT(vm);
    const Entity *e = E(vm);
    f32 r = 0.0F;
    if (e->situation == SM_GROUND && e->coll.floor_line >= 0) r = ult_atan2(-e->coll.floor_normal.x, e->coll.floor_normal.y) * (180.0F / 3.1415927F);
    else (void)ult_wk_get_float(ult_cext(e), 0x1000007u, &r);
    a64_retf(vm, r);
    return 0;
}
// ref: sv_ground_collision_line::is_floor(GroundCollisionLine const*) -> bool: the line a ray check returned is a floor. The sim's ray checks return the stage
// line's index + 1 (n_g_ray_check), so that is what comes back here (Sora's Sonic Blade, SPECIAL_S_ATTACK / SEARCH)
static int n_gcl_is_floor(UltVm *vm)
{
    NEED_ENT(vm);
    const Stage *st = world_stage(W(vm));
    s64 l = (s64)vm->x[0] - 1;
    vm->x[0] = st && l >= 0 && l < st->nlines && st->lines[l].kind == SM_LINE_FLOOR;
    return 0;
}
// ref: GroundModule::get_touch_line_raw(boma, GroundTouchID) -> GroundCollisionLine*: the line the side touches, NULL none. As the sim's ray checks: the stage line's index + 1;
// the floor (GROUND_TOUCH_ID_DOWN) only, grounded (Steve's up special landing and TNT, SPECIAL_HI_LANDING / SPECIAL_LW_BOMB)
static int n_g_touch_line_raw(UltVm *vm)
{
    NEED_ENT(vm);
    const Entity *e = E(vm);
    vm->x[0] = e->situation == SM_GROUND && e->coll.floor_line >= 0 ? (u64)(e->coll.floor_line + 1) : 0;
    return 0;
}
// ref: FighterUtil::get_pos_on_line(boma, GroundCollisionLine const*, f32 x, f32 dx, Vector2f &out) -> bool: whether x + dx is still over the line, and the point on it there
// (Steve's sliding landing stops at the floor's end, SPECIAL_HI_LANDING; the line is the sim's index + 1, n_g_touch_line_raw). The inner function (main+0x69bfb0) is not read: the plain
// projection on the polyline stands for it
static int n_fu_pos_on_line(UltVm *vm)
{
    NEED_ENT(vm);
    const Stage *st = world_stage(W(vm));
    s64 l = (s64)vm->x[1] - 1;
    f32 px = vm->v[0].f[0] + vm->v[1].f[0];
    vm->x[0] = 0;
    if (!st || l < 0 || l >= st->nlines || stage_line_absent(st, l)) return 0;
    for (s32 s = 0; s < stage_line_nsegs(st, l); s++) {
        Vec2 p = stage_line_vert(st, l, s), q = stage_line_vert(st, l, s + 1);
        f32 lo = p.x < q.x ? p.x : q.x, hi = p.x < q.x ? q.x : p.x;
        if (px < lo || px > hi || hi == lo) continue;
        f32 v[2] = { px, p.y + (q.y - p.y) * (px - p.x) / (q.x - p.x) };
        if (vm->x[2]) a64_wr(vm, vm->x[2], v, sizeof v);
        vm->x[0] = 1;
        break;
    }
    return 0;
}
// ref: BattleObjectWorld::gravity_speed_coefficient(world) -> f32: 1 outside stage gravity effects
// ref: GroundModule::get_correct_pos_local(boma) -> Vector2f (q0 lanes): the position the ground correction would put the fighter at; the sim's
// collision has already placed it, so its place (Ganondorf's Dark Dive victim's CLUNG_GANON end)
static int n_g_correct_pos_local(UltVm *vm)
{
    NEED_ENT(vm);
    vm->v[0].d[0] = 0;
    vm->v[0].d[1] = 0;
    vm->v[0].f[0] = E(vm)->posture.pos.x;
    vm->v[0].f[1] = E(vm)->posture.pos.y;
    vm->v[1].d[0] = 0;
    vm->v[1].d[1] = 0;
    vm->v[1].f[0] = E(vm)->posture.pos.y;
    return 0;
}
// ref: FighterMotionModuleImpl::add_body_type_hash(boma, Hash40, body type) -> Hash40: the motion of the body type's share (the DX / girl variants of the
// common victim motions); the sim's fighters play the plain name
static int n_fm_add_body_type_hash(UltVm *vm) { vm->x[0] = vm->x[1]; return 0; }

static const UltLuaNative kNat[] = {
    { "_ZN3lib8L2CAgent10math_tointERKNS_8L2CValueE", n_math_toint },
    { "_ZN3app8lua_bind33GroundModule__get_center_pos_implEPNS_26BattleObjectModuleAccessorE", n_g_center_pos },
    { "_ZN3app8lua_bind44DamageModule__set_ignore_capture_cut_no_implEPNS_26BattleObjectModuleAccessorEa", n_misc_nop },   // (wave 31f: MEWTWO_THROWN's init; the victim cannot mash out of the lift, claim ult.mewtwo.confusion-catch)
    { "_ZN3app24FighterSpecializer_Robot20create_burner_effectERNS_21FighterModuleAccessorE", n_misc_nop },   // (R.O.B.'s burner flame effect: presentation; the init goes on past it, wave 21c)
    { "_ZN3app24FighterSpecializer_Brave29special_lw_start_cursor_blinkERNS_7FighterE", n_misc_nop },
    { "_ZN3app24FighterSpecializer_Brave6set_spERNS_7FighterEfb", n_brave_set_sp },
    { "_ZN3app24FighterSpecializer_Buddy31update_special_n_partner_motionERNS_7FighterEb", n_misc_nop },
    { "_ZN3app15sv_fighter_util18get_walk_speed_mulEP9lua_State", n_walk_speed_mul },
    { "_ZN3app8lua_bind45FighterMotionModuleImpl__set_blend_waist_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },   // (the waist blend of a partial motion: presentation)   // (Banjo's Egg Firing: Kazooie's own motion follows the status's; wave 23b)
    { "_ZN3app13GroundUtility16check_dead_area2ERKN3phx8Vector3fEff", n_gu_check_dead_area2 },
    { "_ZN3app17sv_camera_manager12camera_rangeEv", n_cam_camera_range },
    { "_ZN3app17sv_camera_manager7get_fovEv", n_cam_get_fov },
    { "_ZN3app17sv_camera_manager15inverse_mtx_mulEfff", n_cam_inverse_mtx_mul },
    { "_ZN3app14KineticUtility15brake_speed_subEffff", n_ku_brake_speed_sub },
    { "_ZN3app15sv_fighter_util33set_dead_up_camera_hit_vis_changeEP9lua_State", n_misc_nop },   // (the screen KO's model on the camera: presentation)
    { "_ZN3app15sv_fighter_util26set_dead_camera_hit_rumbleEP9lua_State", n_misc_nop },
    { "_ZN3app17sv_camera_manager10dead_rangeEP9lua_State", n_cam_dead_range },
    { "_ZN3app17sv_camera_manager30convert_pos_dead_range_gravityEP9lua_Stateffi", n_cam_dead_range_gravity },
    { "_ZN3app17sv_camera_manager30restore_pos_dead_range_gravityEP9lua_Stateffi", n_cam_dead_range_gravity },
    { "_ZN3app8lua_bind31lib__Rect__store_l2c_table_implEPKN3lib4RectE", n_rect_store },
    { "_ZN3app24FighterSpecializer_Brave17check_flying_ceilERNS_26BattleObjectModuleAccessorEfff", n_zero },   // (a ceiling the flight would stop at: none on the stages used)
    { "_ZN3app24FighterSpecializer_Brave21get_flying_target_posEv", n_brave_flying_target },
    { "_ZN3app8lua_bind28PostureModule__init_pos_implEPNS_26BattleObjectModuleAccessorERKN3phx8Vector3fEbb", n_p_init_pos },
    { "_ZN3app24FighterSpecializer_Brave23special_lw_open_commandERNS_7FighterE", n_brave_open_command },
    { "_ZN3app24FighterSpecializer_Brave33get_special_lw_command_from_indexERNS_7FighterEi", n_brave_from_index },
    { "_ZN3app24FighterSpecializer_Brave30get_special_lw_command_sp_costERKNS_26BattleObjectModuleAccessorENS_28FighterBraveSpecialLwCommandEb", n_brave_sp_cost },
    { "_ZN3app24FighterSpecializer_Brave24special_lw_cursor_decideERNS_7FighterE", n_brave_cursor_decide },
    { "_ZN3app24FighterSpecializer_Brave25special_lw_decide_commandERNS_7FighterENS_28FighterBraveSpecialLwCommandEi", n_brave_decide_command },
    { "_ZN3app24FighterSpecializer_Brave27special_lw_on_start_commandERNS_7FighterE", n_brave_on_start },
    { "_ZN3app24FighterSpecializer_Brave35get_special_lw_various_kind2commandENS_32FighterBraveSpecialLwVariousKindE", n_brave_kind2command },
    { "_ZN3app24FighterSpecializer_Brave34get_special_lw_various_motion_kindERNS_26BattleObjectModuleAccessorENS_32FighterBraveSpecialLwVariousKindEb", n_brave_various_motion },
    { "_ZN3app24FighterSpecializer_Brave23special_lw_select_indexERNS_7FighterEi", n_misc_nop },
    { "_ZN3app24FighterSpecializer_Brave25special_lw_active_commandERNS_7FighterE", n_misc_nop },
    { "_ZN3app24FighterSpecializer_Brave27special_lw_deactive_commandERNS_7FighterE", n_misc_nop },
    { "_ZN3app24FighterSpecializer_Brave6add_spERNS_7FighterEf", n_brave_add_sp },
    { "_ZN3app8lua_bind55FighterControlModuleImpl__get_stick_button_trigger_implEPNS_26BattleObjectModuleAccessorEi", n_stick_button_trigger },
    { "_ZN3app8lua_bind36CatchModule__set_send_cut_event_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },
    { "_ZN3app8lua_bind52FighterKineticEnergyController__set_accel_x_mul_implEPNS_30FighterKineticEnergyControllerEf", n_fkc_set_accel_x_mul },
    { "_ZN3app8lua_bind52FighterKineticEnergyController__set_accel_x_add_implEPNS_30FighterKineticEnergyControllerEf", n_fkc_set_accel_x_add },
    { "_ZN3app8lua_bind52FighterKineticEnergyController__mul_x_speed_max_implEPNS_30FighterKineticEnergyControllerEf", n_fkc_mul_x_speed_max },
    { "_ZN3app8lua_bind52FighterKineticEnergyController__set_accel_y_mul_implEPNS_30FighterKineticEnergyControllerEf", n_fkc_set_accel_y_mul },
    { "_ZN3app17sv_kinetic_energy15set_accel_y_mulEP9lua_State", n_sv_ke_set_accel_y_mul },
    { "_ZN3app8lua_bind52FighterKineticEnergyController__set_accel_y_add_implEPNS_30FighterKineticEnergyControllerEf", n_fkc_set_accel_y_add },
    { "_ZN3app8lua_bind52FighterKineticEnergyController__mul_y_speed_max_implEPNS_30FighterKineticEnergyControllerEf", n_fkc_mul_y_speed_max },
    { "_ZN3app17sv_kinetic_energy15set_accel_y_addEP9lua_State", n_sv_ke_set_accel_y_add },
    { "_ZN3app17sv_kinetic_energy15mul_y_accel_mulEP9lua_State", n_sv_ke_mul_y_accel_mul },
    { "_ZN3app17sv_kinetic_energy15mul_y_accel_addEP9lua_State", n_sv_ke_mul_y_accel_add },
    { "_ZN3app17sv_kinetic_energy15mul_y_speed_maxEP9lua_State", n_sv_ke_mul_y_speed_max },
    { "_ZN3app8lua_bind52FighterKineticEnergyController__get_accel_x_mul_implEPNS_30FighterKineticEnergyControllerE", n_retf_one },
    { "_ZN3app26FighterSpecializer_Inkling10change_inkERNS_7FighterEf", n_inkling_change_ink },
    { "_ZN3app8lua_bind31ArticleModule__motion_kind_implEPNS_26BattleObjectModuleAccessorEiNS_22ArticleOperationTargetE", n_art_motion_kind },
    { "_ZN3app8lua_bind35ControlModule__reverse_x_frame_implEPNS_26BattleObjectModuleAccessorE", n_c_reverse_x_frame },
    { "_ZN3app8lua_bind52WorkModule__enable_transition_term_forbid_group_implEPNS_26BattleObjectModuleAccessorEi", n_misc_nop },
    { "_ZN3app8lua_bind31GroundModule__set_offset_y_implEPNS_26BattleObjectModuleAccessorEf", n_misc_nop },
    { "_ZN3app8lua_bind37ControlModule__is_stick_reversed_implEPNS_26BattleObjectModuleAccessorEi", n_zero },
    { "_ZN3app8lua_bind31GroundModule__is_miss_foot_implEPNS_26BattleObjectModuleAccessorE", n_g_is_miss_foot },   // (a foot that missed the floor: the floor ended under a grounded status; ult.w53f.miss-foot)
    { "_ZN3app8lua_bind41BattleObjectWorld__is_gravity_normal_implEPNS_17BattleObjectWorldE", n_one },
    { "_ZN3app8lua_bind35AttackModule__set_attack_scale_implEPNS_26BattleObjectModuleAccessorEfb", n_misc_nop },
    { "_ZN3app25FighterSpecializer_Pickel20init_ground_materialERNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind25PostureModule__rot_x_implEPNS_26BattleObjectModuleAccessorEi", n_p_rot_x },
    { "_ZN3app16sv_module_access4grabEP9lua_State", n_misc_nop },
    { "_ZN3app16sv_module_access7articleEP9lua_State", n_misc_nop },   // (48d: article!(MA_MSC_CMD_ARTICLE_UPDATE_LOG_ATTACK_INFO_ARTICLE, id) at the start of Snake's C4 blast: the article's hits join the fighter's attack log; nothing the engine keeps apart)
    { "_ZN3app16sv_module_access4linkEP9lua_State", n_misc_nop },   // (wave 31f: MEWTWO_THROWN's link set-up; the engine places the lifted fighter itself)
    { "_ZN3app19FL_sv_module_access7captureEP9lua_State", n_misc_nop },   // (wave 28a: Egg Lay's victim CAPTURE_YOSHI)
    { "_ZN3app8lua_bind29AttackModule__is_hit_abs_implEPNS_26BattleObjectModuleAccessorE", n_attack_is_hit_abs },   // (wave 47d)
    { "_ZN3app8lua_bind37AttackModule__hit_absolute_joint_implEPNS_26BattleObjectModuleAccessorEijN3phx6Hash40Eii", n_attack_hit_abs_joint },   // (the throw's hit on the held fighter, wave 23a)
    { "_ZN3app8lua_bind34CatchModule__update_pos_cling_implEPNS_26BattleObjectModuleAccessorE", n_catch_update_pos_cling },
    { "_ZN3app8lua_bind40CameraModule__set_enable_update_pos_implEPNS_26BattleObjectModuleAccessorEhi", n_misc_nop },   // (presentation: the held fighter's camera)
    { "_ZN3app8lua_bind40LinkModule__remove_model_constraint_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },
    { "_ZN3app11FighterUtil23tread_remove_constraintERNS_26BattleObjectModuleAccessorE", n_misc_nop },   // (the tread jump's exit: the constraint is the engine's placement, ult_tread.c)
    { "_ZN3app8lua_bind33ControlModule__start_clatter_implEPNS_26BattleObjectModuleAccessorEfffaibb", n_c_start_clatter },
    { "_ZN3app11FighterUtil13get_ice_frameERNS_26BattleObjectModuleAccessorEfi", n_fu_get_ice_frame },
    { "_ZN3app11FighterUtil16is_meteor_vectorEi", n_fu_is_meteor_vector },   // (R10-ULT-SIM: the move audit's Final Cutter / Soaring Slash fault)
    { "_ZN3app8lua_bind41ControlModule__set_dec_time_recovery_implEPNS_26BattleObjectModuleAccessorEfi", n_misc_nop },   // (the clatter's drain: ult_special_catch_tick holds the cargo's, ult.dk.cargo-clatter)
    { "_ZN3app8lua_bind32ControlModule__set_dec_time_implEPNS_26BattleObjectModuleAccessorEfi", n_misc_nop },
    { "_ZN3app8lua_bind43ControlModule__end_clatter_motion_rate_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind31ControlModule__end_clatter_implEPNS_26BattleObjectModuleAccessorEi", n_misc_nop },
    { "_ZN3app8lua_bind37GroundModule__set_rhombus_offset_implEPNS_26BattleObjectModuleAccessorERKN3phx8Vector2fE", n_misc_nop },   // (the stabbed fighter's ground shape, Skewer: ult.ridley.skewer-catch)
    { "_ZN3app8lua_bind45ControlModule__start_clatter_motion_rate_implEPNS_26BattleObjectModuleAccessorE", n_c_start_clatter_rate },   // (the held fighter's motion rate follows the mashing: no mash is read)
    { "_ZN3app8lua_bind36ControlModule__get_clatter_time_implEPNS_26BattleObjectModuleAccessorEi", n_c_clatter_time },
    { "_ZN3app8lua_bind36ControlModule__set_clatter_time_implEPNS_26BattleObjectModuleAccessorEfi", n_c_set_clatter_time },
    { "_ZN3app8lua_bind36ControlModule__add_clatter_time_implEPNS_26BattleObjectModuleAccessorEfi", n_c_add_clatter_time },
    // the model constraint's settings (the engine's own constraint places the held fighter: ult_skel.c thrown_rot; wave 23a)
    { "_ZN3app8lua_bind42LinkModule__set_model_constraint_flag_implEPNS_26BattleObjectModuleAccessorEj", n_misc_nop },
    { "_ZN3app8lua_bind44LinkModule__set_constraint_rot_offset_x_implEPNS_26BattleObjectModuleAccessorEf", n_misc_nop },
    { "_ZN3app8lua_bind44LinkModule__set_constraint_rot_offset_y_implEPNS_26BattleObjectModuleAccessorEf", n_link_rot_offset_y },
    { "_ZN3app8lua_bind44LinkModule__set_constraint_rot_offset_z_implEPNS_26BattleObjectModuleAccessorEf", n_misc_nop },
    { "_ZN3app8lua_bind42LinkModule__set_constraint_rot_offset_implEPNS_26BattleObjectModuleAccessorERKN3phx8Vector3fE", n_misc_nop },
    { "_ZN3app8lua_bind44LinkModule__set_constraint_scale_offset_implEPNS_26BattleObjectModuleAccessorERKN3phx8Vector3fE", n_misc_nop },
    { "_ZN3app8lua_bind48LinkModule__set_constraint_translate_offset_implEPNS_26BattleObjectModuleAccessorERKN3phx8Vector3fE", n_misc_nop },
    { "_ZN3app8lua_bind27CatchModule__cling_cut_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },
    { "_ZN3app16sv_module_access6_catchEP9lua_State", n_misc_nop },   // (_catch(MA_MSC_CMD_CATCH_SET_CATCH): the catch module's mode, the engine's own catch phase does the contact; wave 23a)
    { "_ZN3app8lua_bind38CaptureModule__set_send_cut_event_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },
    { "_ZN3app8lua_bind31CaptureModule__capture_cut_implEPNS_26BattleObjectModuleAccessorEbbb", n_misc_nop },
    { "_ZN3app8lua_bind36AreaModule__set_area_shape_aabb_implEPNS_26BattleObjectModuleAccessorEiRKN3phx8Vector2fES6_", n_misc_nop },
    { "_ZN3app24FighterSpecializer_Brave23special_lw_close_windowERNS_7FighterEbbb", n_misc_nop },
    { "_ZN3app8lua_bind30SoundModule__play_se_no3d_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Ebb", n_zero },
    { "_ZN3app8lua_bind54FighterControlModuleImpl__get_stick_button_repeat_implEPNS_26BattleObjectModuleAccessorEi", n_zero },
    { "_ZN3app8lua_bind27CameraModule__zoom_out_implEPNS_26BattleObjectModuleAccessorEi", n_misc_nop },
    { "_ZN3app8lua_bind27CatchModule__catch_cut_implEPNS_26BattleObjectModuleAccessorEbb", n_misc_nop },
    { "_ZN3app8lua_bind33FighterCutInManager__is_play_implEPNS_19FighterCutInManagerE", n_zero },
    { "_ZN3app8lua_bind52FighterKineticEnergyController__get_accel_x_add_implEPNS_30FighterKineticEnergyControllerE", n_m_zero_f },
    { "_ZN3app8lua_bind26PostureModule__pos_2d_implEPNS_26BattleObjectModuleAccessorE", n_p_pos_2d },
    { "_ZN3app8lua_bind34ControlModule__special_s_turn_implEPNS_26BattleObjectModuleAccessorE", n_c_turn_command },
    { "_ZN3app13GroundUtility18get_degree_gravityERKN3phx8Vector3fEf", n_m_zero_f },
    { "_ZN3app17SlopeModuleSimple13gravity_angleERKNS_26BattleObjectModuleAccessorE", n_m_zero_f },   // (the slope under a ride: flat stages only so far)
    { "_ZN3app26FighterSpecializer_Inkling11get_ink_maxERNS_7FighterE", n_inkling_ink_max },
    { "_ZN3app26FighterSpecializer_Inkling15is_body_visibleERNS_7FighterE", n_one },
    { "_ZN3app26FighterSpecializer_Inkling19check_roller_groundERNS_7FighterERKN3phx8Vector2fES6_RS4_S7_b", n_zero },
    { "_ZN3app26FighterSpecializer_Inkling21get_sub_ink_special_nERNS_7FighterE", n_inkling_sub_ink_n },
    { "_ZN3app26FighterSpecializer_Inkling22get_sub_ink_special_lwERNS_7FighterE", n_inkling_sub_ink_lw },
    { "_ZN3app26FighterSpecializer_Inkling22is_paintable_rollerinkERNS_7FighterE", n_inkling_is_paintable },
    { "_ZN3app26FighterSpecializer_Inkling18generate_rollerinkERNS_7FighterE", n_inkling_generate_rollerink },
    { "_ZN3app26FighterSpecializer_Inkling23get_roller_check_velo_yERNS_7FighterE", n_m_zero_f },
    { "_ZN3app8lua_bind21SlowModule__rate_implEPNS_26BattleObjectModuleAccessorE", n_retf_one },
    { "_ZN3app8lua_bind28SoundModule__is_playing_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40E", n_zero },
    { "_ZN3app8lua_bind35SoundModule__is_playing_status_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40E", n_zero },   // (a status sound is not playing: Jigglypuff's copy of the Rollout, sp_kirby_copy_purin 604)
    { "_ZN3app24FighterSpecializer_Kirby27purin_req_effect_dash_smokeERNS_26BattleObjectModuleAccessorE", n_misc_nop },   // (effects: presentation)
    { "_ZN3app24FighterSpecializer_Kirby28purin_remove_effect_flushingERNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind29ArticleModule__set_float_implEPNS_26BattleObjectModuleAccessorEifi", n_misc_nop },
    { "_ZN3app8lua_bind30EffectModule__set_visible_implEPNS_26BattleObjectModuleAccessorEjb", n_misc_nop },
    { "_ZN3app8lua_bind33ArticleModule__get_joint_pos_implEPNS_26BattleObjectModuleAccessorEiN3phx6Hash40ENS_22ArticleOperationTargetE", n_article_joint_pos },
    { "_ZN3app8lua_bind34ArticleModule__set_visibility_implEPNS_26BattleObjectModuleAccessorEiN3phx6Hash40ES4_NS_22ArticleOperationTargetE", n_misc_nop },
    { "_ZN3app8lua_bind34EffectModule__is_exist_effect_implEPNS_26BattleObjectModuleAccessorEj", n_zero },
    { "_ZN3app8lua_bind39EffectModule__set_custom_uv_offset_implEPNS_26BattleObjectModuleAccessorEjRKN3phx8Vector2fEi", n_misc_nop },
    { "_ZN3app8lua_bind49VisibilityModule__reset_status_default_int64_implEPNS_26BattleObjectModuleAccessorEl", n_vis_reset_status_default },
    { "_ZN3app8lua_bind47VisibilityModule__reset_status_default_all_implEPNS_26BattleObjectModuleAccessorE", n_vis_reset_status_default_all },
    { "_ZN3app8lua_bind38VisibilityModule__set_default_all_implEPNS_26BattleObjectModuleAccessorE", n_vis_set_default_all },
    { "_ZN3app8lua_bind43VisibilityModule__reset_status_default_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40E", n_vis_reset_status_default },
    { "_ZN3app8lua_bind52WorkModule__unable_transition_term_forbid_group_implEPNS_26BattleObjectModuleAccessorEi", n_misc_nop },
    { "_ZN3app12pickelobject13grid_positionERKN3phx8Vector2fE", n_pickel_grid_position },
    { "_ZN3app12pickelobject13is_grid_blankERKN3phx8Vector2fE", n_one },
    { "_ZN3app12pickelobject34get_battle_object_id_from_grid_posERKN3phx8Vector2fE", n_zero },
    { "_ZN3app17sv_kinetic_energy15get_limit_speedEP9lua_State", n_misc_nop },
    { "_ZN3app25FighterSpecializer_Pickel26update_mining_pickelobjectERNS_7FighterE", n_misc_nop },
    { "_ZN3app25FighterSpecializer_Pickel27check_ground_bury_ray_checkERNS_26BattleObjectModuleAccessorE", n_zero },
    { "_ZN3app25FighterSpecializer_Pickel27get_pickel_stage_dig_statusERNS_26BattleObjectModuleAccessorE", n_zero },
    { "_ZN3app25FighterSpecializer_Pickel31get_mining_material_grade1_kindEv", n_zero },
    { "_ZN3app25FighterSpecializer_Pickel39get_pickelobject_generate_forbid_statusERNS_26BattleObjectModuleAccessorEN3phx8Vector2fE", n_zero },
    { "_ZN3app8lua_bind33MotionModule__is_end_partial_implEPNS_26BattleObjectModuleAccessorEi", n_m_is_end_partial },
    { "_ZN3app8lua_bind34EffectModule__is_exist_common_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40E", n_zero },
    { "_ZN3app8lua_bind37MotionModule__add_motion_partial_implEPNS_26BattleObjectModuleAccessorEiN3phx6Hash40Effbbfbbb", n_m_add_motion_partial },
    // wave 24b (40b): Min Min's ATTACK_WAIT main and the Timber exit ask these; the forbid is not read by a status here (Min Min's arm machine is open), the partial is the one remove_motion_partial drops
    { "_ZN3app8lua_bind45MotionModule__remove_motion_partial_comp_implEPNS_26BattleObjectModuleAccessorEi", n_m_remove_motion_partial },
    { "_ZN3app8lua_bind49FighterControlModuleImpl__get_attack_s4_turn_implEPNS_26BattleObjectModuleAccessorE", n_zero },
    { "_ZN3app25FighterSpecializer_Reflet17set_flag_to_tableERNS_21FighterModuleAccessorEibi", n_reflet_flag_table },
    { "_ZN3app25FighterSpecializer_Reflet13get_magickindERNS_21FighterModuleAccessorEi", n_reflet_magickind },
    { "_ZN3app25FighterSpecializer_Reflet22get_active_thunder_numERNS_21FighterModuleAccessorEi", n_reflet_thunder_num },
    { "_ZN3app25FighterSpecializer_Reflet22special_lw_heal_damageERNS_21FighterModuleAccessorE", n_reflet_heal_damage },
    { "_ZN3app8lua_bind39AttackModule__set_serial_hit_frame_implEPNS_26BattleObjectModuleAccessorEij", n_misc_nop },   // (Nosferatu's drain interval: ult_reflet_drain_rehit reads the same param for the boxes; the main goes on to the heal after it, claim ult.reflet.nosferatu-heal)
    { "_ZN3app25FighterSpecializer_Reflet25get_special_hi_jump_speedERNS_21FighterModuleAccessorE", n_reflet_hi_jump_speed },
    { "_ZN3app25FighterSpecializer_Reflet20check_special_lw_posERNS_21FighterModuleAccessorE", n_zero },
    { "_ZN3app8lua_bind59FighterControlModuleImpl__get_param_attack_hi4_flick_y_implEPNS_26BattleObjectModuleAccessorE", n_c_param_hi4_flick_y },
    { "_ZN3app25FighterSpecializer_Pickel25get_generate_material_numERKNS_26BattleObjectModuleAccessorENS_25FighterPickelMaterialKindE", n_pk_generate_num },
    { "_ZN3app25FighterSpecializer_Pickel27get_craft_weapon_durabilityERNS_7FighterENS_28FighterPickelCraftWeaponKindE", n_pk_tool_dur },
    { "_ZN3app25FighterSpecializer_Pickel30get_craft_weapon_material_kindERNS_7FighterENS_28FighterPickelCraftWeaponKindE", n_pk_tool_mat },
    { "_ZN3app25FighterSpecializer_Pickel32get_init_weapon_durability_paramENS_28FighterPickelCraftWeaponKindENS_25FighterPickelMaterialKindE", n_pk_init_dur },
    { "_ZN3app25FighterSpecializer_Pickel16get_material_numERKNS_26BattleObjectModuleAccessorEi", n_pk_material_num },
    { "_ZN3app8lua_bind33EffectModule__set_sync_scale_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },
    { "_ZN3app8lua_bind29DamageModule__add_damage_implEPNS_26BattleObjectModuleAccessorEfi", n_dm_add_damage },
    { "_ZN3app8lua_bind59FighterControlModuleImpl__get_param_attack_lw4_flick_y_implEPNS_26BattleObjectModuleAccessorE", n_c_param_lw4_flick_y },
    { "_ZN3app15sv_fighter_util44get_default_fighter_param_ground_speed_limitEP9lua_State", n_sv_default_ground_speed_limit },
    { "_ZN3app8lua_bind28PostureModule__rot_y_lr_implEPNS_26BattleObjectModuleAccessorE", n_p_rot_y_lr },
    { "_ZN3app8lua_bind28MotionModule__frame_2nd_implEPNS_26BattleObjectModuleAccessorE", n_m_zero_f },
    { "_ZN3app8lua_bind32GroundModule__is_near_cliff_implEPNS_26BattleObjectModuleAccessorEff", n_zero },
    { "_ZN3app24FighterSpecializer_Brave26get_special_lw_param_frameERNS_26BattleObjectModuleAccessorEN3phx6Hash40E", n_brave_param_frame },
    { "_ZN3app24FighterSpecializer_Brave31special_lw_start_select_commandERNS_7FighterE", n_misc_nop },
    { "_ZN3app8lua_bind26EffectModule__set_rgb_implEPNS_26BattleObjectModuleAccessorEjfff", n_misc_nop },
    { "_ZN3app24FighterSpecializer_Demon22set_jostle_area_offsetERNS_21FighterModuleAccessorERKN3phx8Vector2fE", n_misc_nop },
    { "_ZN3app24FighterSpecializer_Demon14add_attack_logERNS_7FighterEib", n_misc_nop },   // (52g: ATTACK_STEP's main logs the attack kind for the stale-move queue; presentation of the log only)
    { "_ZN3app17sv_kinetic_energy19set_needs_set_paramEP9lua_State", n_misc_nop },
    { "_ZN3app8lua_bind29AttackModule__set_offset_implEPNS_26BattleObjectModuleAccessorEiRKN3phx8Vector3fE", n_atk_set_offset },
    { "_ZN3app8lua_bind30AttackModule__get_offset2_implEPNS_26BattleObjectModuleAccessorEib", n_atk_get_offset2 },
    { "_ZN3app8lua_bind41GroundModule__check_down_correct_pos_implEPNS_26BattleObjectModuleAccessorEN3phx8Vector2fE", n_g_check_down_correct },
    { "_ZN3app8lua_bind46GroundModule__get_latest_down_correct_pos_implEPNS_26BattleObjectModuleAccessorE", n_g_latest_down_correct },
    { "_ZN3app8lua_bind41KineticModule__clear_speed_energy_id_implEPNS_26BattleObjectModuleAccessorEi", n_misc_nop },
    { "_ZN3app8lua_bind24AttackModule__sleep_implEPNS_26BattleObjectModuleAccessorEb", n_atk_sleep },
    { "_ZN3app8lua_bind32AttackModule__set_power_mul_implEPNS_26BattleObjectModuleAccessorEf", n_attack_power_mul },
    { "_ZN3app8lua_bind28AttackModule__add_power_implEPNS_26BattleObjectModuleAccessorEifb", n_atk_add_power },
    { "_ZN3app8lua_bind63FighterControlModuleImpl__reset_special_command_individual_implEPNS_26BattleObjectModuleAccessorEi", n_misc_nop },   // (Kazuya's command-input buffer: the sim reads the pad directly)
    { "_ZN3app8lua_bind52FighterControlModuleImpl__reset_special_command_implEPNS_26BattleObjectModuleAccessorEb", ult_n_reset_special_command },   // (51c: Kazuya's ATTACK_STEP statuses, ult.demon.command-inputs)
    { "_ZN3app8lua_bind45FighterControlModuleImpl__delete_command_implEPNS_26BattleObjectModuleAccessorEij", ult_n_delete_command },
    { "_ZN3app8lua_bind51FighterControlModuleImpl__special_command_step_implEPNS_26BattleObjectModuleAccessorEi", ult_n_cmd_step_zero },
    { "_ZN3app8lua_bind55FighterControlModuleImpl__special_command_623_step_implEPNS_26BattleObjectModuleAccessorE", ult_n_cmd_step_zero },
    // (Terry's PASS main asks the four: unbound, the main faulted every frame and he hung in the platform drop for good, fuzzer softlock PASS, PB-W-I1)
    { "_ZN3app8lua_bind58FighterControlModuleImpl__special_command_236236_step_implEPNS_26BattleObjectModuleAccessorE", ult_n_cmd_step_zero },
    { "_ZN3app8lua_bind58FighterControlModuleImpl__special_command_214214_step_implEPNS_26BattleObjectModuleAccessorE", ult_n_cmd_step_zero },
    { "_ZN3app8lua_bind57FighterControlModuleImpl__special_command_21416_step_implEPNS_26BattleObjectModuleAccessorE", ult_n_cmd_step_zero },
    { "_ZN3app8lua_bind57FighterControlModuleImpl__special_command_23634_step_implEPNS_26BattleObjectModuleAccessorE", ult_n_cmd_step_zero },
    { "_ZN3app8lua_bind59FighterControlModuleImpl__set_special_command_life_max_implEPNS_26BattleObjectModuleAccessorEih", n_misc_nop },
    { "_ZN3app8lua_bind55FighterControlModuleImpl__set_special_command_life_implEPNS_26BattleObjectModuleAccessorEib", n_misc_nop },
    { "_ZN3app8lua_bind53FighterControlModuleImpl__set_command_life_count_implEPNS_26BattleObjectModuleAccessorEiih", n_misc_nop },
    { "_ZN3app8lua_bind43ControlModule__reverse_special_command_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app23FighterSpecializer_Edge32set_one_winged_light_weight_dataERNS_7FighterEb", n_edge_light_weight },   // (One-Winged Angel: ult_edge_owa.c)
    { "_ZN3app23FighterSpecializer_Jack15add_rebel_gaugeERNS_26BattleObjectModuleAccessorENS_14FighterEntryIDEf", ult_n_jack_add_rebel },   // (Joker's rebel gauge and the summon: ult_ft_jack.c)
    { "_ZN3app8lua_bind34AttackModule__set_overlap_hit_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },
    { "_ZN3app25FighterSpecializer_Pickel21set_have_craft_weaponERNS_7FighterENS_28FighterPickelCraftWeaponKindEb", n_misc_nop },
    { "_ZN3app8lua_bind47ItemModule__set_have_item_constraint_joint_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Ei", n_misc_nop },
    { "_ZN3app8lua_bind34ItemModule__drop_attach_group_implEPNS_26BattleObjectModuleAccessorEhff", n_misc_nop },
    { "_ZN3app8lua_bind48ItemModule__reset_have_item_constraint_node_implEPNS_26BattleObjectModuleAccessorEi", n_misc_nop },   // (wave 34e: Villager's Timber exit; nothing is held, so nothing to release)
    { "_ZN3app7sv_item32create_item_init_normal_safe_posENS_8ItemKindEiiRKN3phx8Vector3fES5_fj", n_sv_item_create },   // (wave 35d: R.O.B.'s Gyro)
    { "_ZN3app8lua_bind38FighterInformation__fighter_color_implEPNS_18FighterInformationE", n_zero },   // (wave 35d: the costume slot of R.O.B.'s Gyro item, which the throw reads; the first costume)
    { "_ZN3app11FighterUtil17is_valid_entry_idERNS_26BattleObjectModuleAccessorE", n_one },   // (wave 34e: R.O.B.'s Gyro statuses ask whether the fighter's entry is valid: it is)   // (items are not simulated: nothing is attached to the body to drop; the Pokemon's down special)
    { "_ZN3app36WeaponShizueFishingrodLinkEventCliff13new_l2c_tableEv", n_linkevent_table },   // (the Fishing Rod's cliff event: the main's helper calls the constructor in key 0x11f63699bf; claim ult.shizue.rod-linkevent)
    { "_ZN3app36WeaponShizueFishingrodLinkEventShoot13new_l2c_tableEv", n_linkevent_table },
    { "_ZN3app35WeaponShizueFishingrodLinkEventReel13new_l2c_tableEv", n_linkevent_table },   // (wave 36a: the rod's Reel and Cut events, ult_ft_shizue_art_rod.inc)
    { "_ZN3app34WeaponShizueFishingrodLinkEventCut13new_l2c_tableEv", n_linkevent_table },
    { "_ZN3app8lua_bind26CaptureModule__thrown_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },   // (CaptureModule::thrown: the held fighter is let go as thrown; the engine's own thrown path, ult.dedede.swallow)
    { "_ZN3app8lua_bind36DamageModule__set_attacker_info_implEPNS_26BattleObjectModuleAccessorEj", n_misc_nop },   // (who the star's hit is credited to: no scoring here)
    { "_ZN3app8lua_bind33HitModule__cancel_xlu_global_implEPNS_26BattleObjectModuleAccessorEi", n_misc_nop },
    { "_ZN3app8lua_bind36CameraModule__set_enable_camera_implEPNS_26BattleObjectModuleAccessorEbi", n_misc_nop },
    { "_ZN3app8lua_bind28EffectModule__set_whole_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },   // (presentation: the swallowed fighter's effects)
    { "_ZN3app8lua_bind37CaptureModule__update_pos_thrown_implEPNS_26BattleObjectModuleAccessorE", n_capture_update_pos_thrown },
    { "_ZN3app8lua_bind43CaptureModule__set_capture_node_offset_implEPNS_26BattleObjectModuleAccessorERKN3phx8Vector3fE", n_misc_nop },   // (wave 48a: Buster Wolf's victim; the ground offset is zero, the air one (0, -2, 0) is not recorded, ult.w48a.capture-offset)
    { "_ZN3app8lua_bind31EffectModule__clear_screen_implEPNS_26BattleObjectModuleAccessorEii", n_misc_nop },
    { "_ZN3app8lua_bind30CaptureModule__thrown_cut_implEPNS_26BattleObjectModuleAccessorEbb", n_misc_nop },
    { "_ZN3app8lua_bind25StopModule__is_other_implEPNS_26BattleObjectModuleAccessorE", n_zero },
    { "_ZN3app8lua_bind24StopModule__is_item_implEPNS_26BattleObjectModuleAccessorE", n_zero },   // (no item stop: wave 48a)
    { "_ZN3app8lua_bind32StopModule__is_special_stop_implEPNS_26BattleObjectModuleAccessorE", n_zero },   // (no special stop kind modelled: Sora's Counterattack asks it, PT1230b)
    { "_ZN3app8lua_bind35CaptureModule__update_node_pos_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },   // (wave 28a: Egg Lay's victim, CAPTURE_YOSHI)
    { "_ZN3app11FighterUtil19adjust_butterflynetERNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind50CaptureModule__capture_to_catch_node_pos_diff_implEPNS_26BattleObjectModuleAccessorE", n_capture_pos_diff },
    { "_ZN3app11FighterUtil10is_scalingERNS_26BattleObjectModuleAccessorE", n_capture_zero },
    { "_ZN3app8lua_bind43GroundModule__set_correct_ignore_slope_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },
    { "_ZN3app8lua_bind40GroundModule__set_reverse_direction_implEPNS_26BattleObjectModuleAccessorEbb", n_misc_nop },   // (Kazuya's DASH_BACK main: which way the ground correction looks for an edge while he runs back; nothing here uses it, claim ult.demon.dash-back-kinetic)
    { "_ZN3app8lua_bind35CaptureModule__is_motion_hi_lw_implEPNS_26BattleObjectModuleAccessorE", n_capture_hi_lw },
    { "_ZN3app8lua_bind38CaptureModule__is_ignore_distance_implEPNS_26BattleObjectModuleAccessorE", n_capture_hi_lw },   // (wave 37a: the capture cut by distance is never asked; the rod's own cut distances are far)
    { "_ZN3app8lua_bind29CaptureModule__motion_lw_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Ei", n_capture_motion_lw },
    { "_ZN3app8lua_bind36CaptureModule__catch_node_pos_y_implEPNS_26BattleObjectModuleAccessorE", n_capture_node_y },
    { "_ZN3app8lua_bind26CaptureModule__motion_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Ei", n_capture_motion },
    { "_ZN3app8lua_bind36CaptureModule__motion_offset_lw_implEPNS_26BattleObjectModuleAccessorE", n_capture_zero },
    { "_ZN3app8lua_bind33CaptureModule__motion_offset_implEPNS_26BattleObjectModuleAccessorE", n_capture_zero },
    { "_ZN3app8lua_bind30HitModule__set_xlu_global_implEPNS_26BattleObjectModuleAccessorEi", n_hit_set_xlu_global },
    { "_ZN3app8lua_bind25HitModule__get_whole_implEPNS_26BattleObjectModuleAccessorEi", n_hit_get_whole },   // (-> HitStatus)
    { "_ZN3app28FighterRidleyLinkEventMotion13new_l2c_tableEv", n_linkevent_table },   // (Space Pirate Rush: the catch status's event to the victim, claim ult.ridley.rush)
    { "_ZN3app14LinkEventThrow13new_l2c_tableEv", n_linkevent_table },   // (the holder's throw event: Kazuya's dive, Diddy's kick)
    { "_ZN3app9LinkEvent13new_l2c_tableEv", n_linkevent_table },   // (the swallowed fighter's arrival event to the Inhale's holder: ult.dedede.swallow)
    { "_ZN3app29FighterElementLinkEventChange13new_l2c_tableEv", n_linkevent_table },   // (Pyra / Mythra's swap: ult.elight.change-event)
    { "_ZN3app8lua_bind35LinkEvent__load_from_l2c_table_implEPNS_9LinkEventERKN3lib8L2CValueE", n_linkevent_load },
    { "_ZN3app8lua_bind31LinkEvent__store_l2c_table_implEPKNS_9LinkEventE", n_linkevent_table },
    { "_ZN3app8lua_bind40LinkModule__send_event_nodes_struct_implEPNS_26BattleObjectModuleAccessorEiRNS_9LinkEventEj", n_link_send_event_nodes },
    { "_ZN3app8lua_bind35LinkModule__send_event_parents_implEPNS_26BattleObjectModuleAccessorEiN3phx6Hash40E", n_link_send_event_parents },   // (status_end_CatchedReflet's hash-named event, 0xa9f8b8592: the drain ends)
    { "_ZN3app8lua_bind42LinkModule__send_event_parents_struct_implEPNS_26BattleObjectModuleAccessorEiRNS_9LinkEventE", n_link_send_event_parents },   // (the swallowed fighter's arrival to the holder)
    // (the item hats of FighterInformation: items are off here, so none of them is worn)
    { "_ZN3app8lua_bind38FighterInformation__is_rabbit_cap_implEPNS_18FighterInformationE", n_zero },
    { "_ZN3app8lua_bind37FighterInformation__is_reflector_implEPNS_18FighterInformationE", n_zero },
    { "_ZN3app8lua_bind37FighterInformation__is_superleaf_implEPNS_18FighterInformationE", n_zero },
    { "_ZN3app8lua_bind38FighterInformation__is_rocketbelt_implEPNS_18FighterInformationE", n_zero },
    { "_ZN3app8lua_bind33FighterInformation__is_screw_implEPNS_18FighterInformationE", n_zero },
    { "_ZN3app8lua_bind38FighterInformation__is_backshield_implEPNS_18FighterInformationE", n_zero },
    { "_ZN3app8lua_bind35FighterManager__is_result_mode_implEPNS_14FighterManagerE", n_zero },   // (a match, not the results screen)
    { "_ZN3app23FighterSpecializer_Popo25init_lr_special_s_partnerERNS_26BattleObjectModuleAccessorE", n_popo_init_lr_partner },
    { "_ZN3app23FighterSpecializer_Popo20get_partner_positionERNS_26BattleObjectModuleAccessorE", n_popo_partner_pos },
    { "_ZN3app23FighterSpecializer_Popo23get_partner_motion_kindERNS_7FighterE", n_popo_partner_motion_kind },
    { "_ZN3app23FighterSpecializer_Popo27detach_constraint_special_sERNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind42LinkModule__get_parent_situation_kind_implEPNS_26BattleObjectModuleAccessorEi", n_link_parent_situation },
    { "_ZN3app8lua_bind39LinkModule__get_parent_status_kind_implEPNS_26BattleObjectModuleAccessorEi", n_link_parent_status_kind },
    { "_ZN3app23FighterSpecializer_Popo31change_status_special_s_partnerERNS_26BattleObjectModuleAccessorE", n_popo_change_status_s_partner },
    { "_ZN3app25FighterSpecializer_Tantan21is_status_kind_attackEi", n_tantan_is_attack },
    // Min Min's FighterSpecializer_Tantan (presentation and bookkeeping the interpreter does not need: claim ult.tantan.specializer)
    { "_ZN3app25FighterSpecializer_Tantan14set_punch_kindERNS_7FighterEi", n_misc_nop },
    { "_ZN3app25FighterSpecializer_Tantan32is_status_kind_attack_remain_armEi", n_zero },
    { "_ZN3app25FighterSpecializer_Tantan21reinforce_punch_frameERNS_7FighterE", n_misc_nop },
    { "_ZN3app25FighterSpecializer_Tantan23set_interpolate_partialERNS_7FighterEb", n_misc_nop },
    { "_ZN3app25FighterSpecializer_Tantan17call_final_moduleERNS_7FighterEi", n_misc_nop },
    { "_ZN3app25FighterSpecializer_Tantan20check_attack_reverseERNS_26BattleObjectModuleAccessorE", n_tantan_check_reverse },
    { "_ZN3app25FighterSpecializer_Tantan18set_hit_status_armERNS_26BattleObjectModuleAccessorEiNS_9HitStatusE", n_misc_nop },
    { "_ZN3app25FighterSpecializer_Tantan26set_hit_status_default_armERNS_26BattleObjectModuleAccessorEiNS_9HitStatusE", n_misc_nop },
    { "_ZN3app25FighterSpecializer_Tantan27clear_control_command_punchERNS_7FighterE", n_misc_nop },
    { "_ZN3app25FighterSpecializer_Tantan26clear_control_command_moveERNS_7FighterE", n_misc_nop },
    { "_ZN3app25FighterSpecializer_Tantan26get_spiral_power_up_attackERNS_26BattleObjectModuleAccessorEbb", n_tantan_spiral_power_up },
    { "_ZN3app8lua_bind31AttackModule__set_power_up_implEPNS_26BattleObjectModuleAccessorEf", n_misc_nop },   // (the power-up just read: 1, nothing to change)
    { "_ZN3app25FighterSpecializer_Tantan24final_module_hit_successEv", n_misc_nop },   // (the Final Smash's: no sim has one)
    { "_ZN3app8lua_bind52ControlModule__set_overwrite_special_button_raw_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },   // (the button state the status overwrites for the C++: not simulated)
    { "_ZN3app8lua_bind50FighterControlModuleImpl__set_ref_stick_x_org_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },   // (which stick the status reads: Min Min's arm choice)
    { "_ZN3app8lua_bind63FighterControlModuleImpl__set_button_smash_special_s_smash_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },   // (Min Min's side special as a smash: not simulated)
    { "_ZN3app8lua_bind54MotionAnimcmdModule__set_change_partial_immediate_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },   // (partial animation changes: presentation)
    { "_ZN3app8lua_bind60GroundModule__get_shape_data_rhombus_modify_node_offset_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40E", n_g_rhombus_offset },
    { "_ZN3app25FighterSpecializer_Tantan22get_spiral_param_floatERNS_7FighterEiN3phx6Hash40E", n_tantan_spiral_param },
    { "_ZN3app8lua_bind48GroundModule__ray_check_get_line_ignore_any_implEPNS_26BattleObjectModuleAccessorERKN3phx8Vector2fES6_j", n_g_ray_any },   // (the arm's ray against the ground: nothing in the way)
    { "_ZN3app8lua_bind32HitModule__reset_status_all_implEPNS_26BattleObjectModuleAccessorEi", n_misc_nop },   // (the arm's hit statuses back to normal)
    { "_ZN3app8lua_bind51MotionModule__set_remove_change_motion_partial_implEPNS_26BattleObjectModuleAccessorEi", n_m_set_remove_change_motion_partial },
    { "_ZN3app8lua_bind20SlowModule__mag_implEPNS_26BattleObjectModuleAccessorEi", n_slow_mag },
    { "_ZN3app8lua_bind48MotionModule__set_remove_partial_after_intp_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },
    { "_ZN3app8lua_bind46MotionModule__set_keep_pose_change_motion_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },
    { "ult$linkevent_new", n_linkevent_new },
    { "ult$linkevent_del", n_misc_nop },
    { "_ZN3app8lua_bind35ItemModule__get_have_item_kind_implEPNS_26BattleObjectModuleAccessorEi", n_item_have_kind },
    { "_ZN3app8lua_bind27ItemModule__throw_item_implEPNS_26BattleObjectModuleAccessorEfffibf", n_item_throw_item },
    { "_ZN3app8lua_bind37ItemModule__set_have_item_action_implEPNS_26BattleObjectModuleAccessorEifi", n_misc_nop },
    { "_ZN3app8lua_bind33ItemModule__get_have_item_id_implEPNS_26BattleObjectModuleAccessorEi", n_item_have_id },
    { "_ZN3app8lua_bind29ItemModule__is_have_item_implEPNS_26BattleObjectModuleAccessorEi", n_item_is_have },
    { "_ZN3app8lua_bind35ItemModule__get_have_item_size_implEPNS_26BattleObjectModuleAccessorEi", n_item_have_size },
    { "_ZN3app26FighterSpecializer_Lucario17set_mach_validityERNS_26BattleObjectModuleAccessorEb", n_lucario_set_mach_validity },
    // (Sephiroth's Blade Dash end: clears the area set_special_hi_jostle_area (main+0x9E2260) makes, which the sim does not model, so there is nothing to clear; main+0x9E22B0)
    { "_ZN3app23FighterSpecializer_Edge28clear_special_hi_jostle_areaERNS_26BattleObjectModuleAccessorE", n_misc_nop },
    // (Link's held bomb: picks the hand's hold animation for the item's kind (main+0xC2B380, the item table's hold type 3..6): presentation, the hand pose)
    { "_ZN3app23FighterSpecializer_Link29set_item_hold_anim_for_scriptERNS_7FighterE", n_misc_nop },
    { "_ZN3app8lua_bind39ItemModule__get_pickable_item_size_implEPNS_26BattleObjectModuleAccessorE", n_item_pickable_size },
    { "_ZN3app11FighterUtil24is_valid_auto_catch_itemERNS_26BattleObjectModuleAccessorEb", n_valid_auto_catch },
    { "_ZN3app8lua_bind40ControlModule__is_enable_flick_jump_implEPNS_26BattleObjectModuleAccessorE", n_c_enable_flick_jump },
    { "_ZN3app8lua_bind36ControlModule__get_command_life_implEPNS_26BattleObjectModuleAccessorEii", n_c_command_life },
    { "_ZN3app8lua_bind44StatusModule__set_status_kind_interrupt_implEPNS_26BattleObjectModuleAccessorEi", n_s_set_interrupt },
    { "_ZN3app8lua_bind30MotionModule__motion_kind_implEPNS_26BattleObjectModuleAccessorE", n_m_motion_kind },
    { "_ZN3app8lua_bind35MotionModule__is_anim_resource_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40E", n_m_is_anim_resource },
    { "_ZN3app8lua_bind29GroundModule__is_ottotto_implEPNS_26BattleObjectModuleAccessorEf", n_g_is_ottotto },
    { "_ZN3app8lua_bind32GroundModule__is_ottotto_lr_implEPNS_26BattleObjectModuleAccessorEff", n_g_is_ottotto_lr },
    { "_ZN3app8lua_bind24GrabModule__is_grab_implEPNS_26BattleObjectModuleAccessorEi", n_grab_is_grab },
    { "_ZN3app8lua_bind26GrabModule__clear_all_implEPNS_26BattleObjectModuleAccessorE", n_grab_clear_all },
    { "_ZN3app8lua_bind36GroundModule__get_down_friction_implEPNS_26BattleObjectModuleAccessorE", n_g_down_friction },
    { "_ZN3app8lua_bind26WorkModule__add_float_implEPNS_26BattleObjectModuleAccessorEfi", n_w_add_float },
    { "_ZN3app8lua_bind26WorkModule__sub_float_implEPNS_26BattleObjectModuleAccessorEfi", n_w_sub_float },
    { "_ZN3app8lua_bind24WorkModule__add_int_implEPNS_26BattleObjectModuleAccessorEii", n_w_add_int },
    { "_ZN3app8lua_bind24WorkModule__sub_int_implEPNS_26BattleObjectModuleAccessorEii", n_w_sub_int },
    { "_ZN3app8lua_bind21ShakeModule__req_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40EibRKNS3_8Vector2fEffbb", n_shake_nop },
    { "_ZN3app8lua_bind32ShakeModule__set_scale_kind_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Ef", n_shake_nop },
    { "_ZN3app8lua_bind27ShakeModule__stop_kind_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40E", n_shake_nop },
    { "_ZN3app8lua_bind32ShakeModule__req_time_scale_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40EibRKNS3_8Vector2fEffbbif", n_shake_nop },   // (TRAIL_REBOUND's shake by the absorbed power)
    { "_ZN3app8lua_bind32ShakeModule__disable_offset_implEPNS_26BattleObjectModuleAccessorE", n_shake_nop },   // (w26e: Kirby's EAT_WAIT)
    { "_ZN3app24FighterSpecializer_Kirby10copy_setupERNS_21FighterModuleAccessorEiNS_11FighterKindEbb", n_kirby_copy_setup },
    { "_ZN3app24FighterSpecializer_Kirby13get_copy_kindERKNS_21FighterModuleAccessorE", n_kirby_get_copy_kind },
    { "_ZN3app24FighterSpecializer_Kirby16get_copy_slot_noERKNS_21FighterModuleAccessorE", n_kirby_get_copy_slot },
    { "_ZN3app16sv_battle_object8entry_idEj", n_sv_bo_entry_id },
    { "_ZN3app17LinkEventStarShot13new_l2c_tableEv", n_linkevent_table },   // (Kirby's star spit event)
    { "_ZN3app8lua_bind37LinkModule__get_parent_sum_speed_implEPNS_26BattleObjectModuleAccessorEii", n_link_parent_sum_speed },
    { "_ZN3app8lua_bind21LinkModule__link_implEPNS_26BattleObjectModuleAccessorEij", n_link_link },   // (the thrown star links the star article: not modelled; TRAIL_REBOUND's link to Sora)
    { "_ZN3app8lua_bind23LinkModule__unlink_implEPNS_26BattleObjectModuleAccessorEi", n_misc_nop },
    { "_ZN3app8lua_bind48LinkModule__adjust_model_constraint_posture_implEPNS_26BattleObjectModuleAccessorEPKN3phx8Vector3fES6_", n_misc_nop },
    { "_ZN3app8lua_bind60FighterMotionModuleImpl__end_frame_from_hash_kirby_copy_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40E", n_m_end_frame_from_hash_kirby_copy },
    { "_ZN3app8lua_bind57FighterMotionModuleImpl__get_cancel_frame_kirby_copy_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Eb", n_fm_cancel_frame_kirby_copy },
    { "_ZN3app8lua_bind74FighterMotionModuleImpl__change_motion_force_inherit_frame_kirby_copy_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Efff", n_m_force_inherit_kirby_copy },
    { "_ZN3app8lua_bind59FighterMotionModuleImpl__add_motion_partial_kirby_copy_implEPNS_26BattleObjectModuleAccessorEiN3phx6Hash40Effbbfbbb", n_m_add_motion_partial_kirby_copy },
    { "_ZN3app8lua_bind64FighterMotionModuleImpl__set_frame_sync_anim_cmd_kirby_copy_implEPNS_26BattleObjectModuleAccessorEfb", n_misc_nop },
    { "_ZN3app24FighterSpecializer_Kirby28purin_clear_copy_attack_dataERNS_26BattleObjectModuleAccessorE", n_purin_clear_copy },   // (Jigglypuff's copy: the Rollout's boxes are cleared where the status resets them, claim ult.kirby.copy-rollout)
    { "_ZN3app24FighterSpecializer_Kirby15purin_set_powerERNS_26BattleObjectModuleAccessorE", n_purin_set_power },   // (and its power is the Rollout's, from the carried speed)
    { "_ZN3app8lua_bind27GroundModule__is_touch_implEPNS_26BattleObjectModuleAccessorEj", n_g_is_touch },
    { "_ZN3app8lua_bind37GroundModule__is_floor_vanishing_implEPNS_26BattleObjectModuleAccessorE", n_g_floor_vanishing },
    { "_ZN3app8lua_bind54FighterControlModuleImpl__get_param_dash_s4_frame_implEPNS_26BattleObjectModuleAccessorE", n_fc_dash_s4_frame },
    { "_ZN3app8lua_bind37KineticModule__is_suspend_energy_implEPNS_26BattleObjectModuleAccessorEi", n_k_is_suspend_energy },
    { "_ZN3app8lua_bind38MotionModule__motion_kind_partial_implEPNS_26BattleObjectModuleAccessorEi", n_m_motion_kind_partial },
    { "_ZN3app11FighterUtil30cancel_face_motion_by_priorityERNS_26BattleObjectModuleAccessorENS_13FighterFacialE", n_fu_nop },
    { "_ZN3app11FighterUtil27set_face_motion_by_priorityERNS_26BattleObjectModuleAccessorENS_13FighterFacialEN3phx6Hash40E", n_fu_nop },
    { "_ZN3app8lua_bind37ControlModule__is_remake_command_implEPNS_26BattleObjectModuleAccessorE", n_c_is_remake_command },
    { "_ZN3app8lua_bind51FighterMotionModuleImpl__is_valid_cancel_frame_implEPNS_26BattleObjectModuleAccessorEib", n_fm_valid_cancel_frame },
    { "_ZN3app8lua_bind25TurnModule__set_turn_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Efbbb", n_turn_set_turn },
    { "_ZN3app8lua_bind37GroundModule__is_passable_ground_implEPNS_26BattleObjectModuleAccessorE", n_g_is_passable },
    { "_ZN3app8lua_bind35StatusModule__prev_status_kind_implEPNS_26BattleObjectModuleAccessorEj", n_s_prev_status_kind },
    { "_ZN3app8lua_bind46StatusModule__status_kind_que_from_script_implEPNS_26BattleObjectModuleAccessorE", n_s_status_kind_que_from_script },
    { "_ZN3app8lua_bind25PostureModule__pos_x_implEPNS_26BattleObjectModuleAccessorE", n_p_pos_x },
    { "_ZN3app8lua_bind25PostureModule__pos_y_implEPNS_26BattleObjectModuleAccessorE", n_p_pos_y },
    { "_ZN3app8lua_bind25PostureModule__pos_z_implEPNS_26BattleObjectModuleAccessorE", n_p_pos_z },
    { "_ZN3app8lua_bind27PostureModule__set_pos_implEPNS_26BattleObjectModuleAccessorERKN3phx8Vector3fE", n_p_set_pos },
    { "_ZN3app8lua_bind30PostureModule__set_pos_2d_implEPNS_26BattleObjectModuleAccessorERKN3phx8Vector2fE", n_p_set_pos_2d },
    { "_ZN3app8lua_bind32HitModule__set_hit_stop_mul_implEPNS_26BattleObjectModuleAccessorEfNS_16HitStopMulTargetEf", n_misc_nop },
    { "_ZN3app8lua_bind31MotionAnimcmdModule__flush_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },
    { "_ZN3app8lua_bind33MotionModule__add_motion_2nd_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Effbf", n_m_add_motion_2nd },
    { "_ZN3app15sv_fighter_util19switch_squat_motionEP9lua_Statei", n_sv_switch_squat_motion },
    { "_ZN3app8lua_bind29GroundModule__pass_floor_implEPNS_26BattleObjectModuleAccessorE", n_g_pass_floor },
    { "_ZN3app8lua_bind29KineticModule__add_speed_implEPNS_26BattleObjectModuleAccessorERKN3phx8Vector3fE", n_k_add_speed },
    { "_ZN3app8lua_bind40ControlModule__get_stick_x_no_clamp_implEPNS_26BattleObjectModuleAccessorE", n_c_stick_x_nc },
    { "_ZN3app8lua_bind40ControlModule__get_stick_y_no_clamp_implEPNS_26BattleObjectModuleAccessorE", n_c_stick_y_nc },
    { "_ZN3app8lua_bind29MotionModule__prev_frame_implEPNS_26BattleObjectModuleAccessorE", n_m_prev_frame },
    { "_ZN3app8lua_bind23MotionModule__rate_implEPNS_26BattleObjectModuleAccessorE", n_m_rate },
    { "_ZN3app8lua_bind57MotionModule__is_flag_start_1_frame_from_motion_kind_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40E", n_m_flag_start_1_kind },
    { "_ZN3app8lua_bind29ShieldModule__set_status_implEPNS_26BattleObjectModuleAccessorEiNS_12ShieldStatusEi", n_shield_set_status },
    { "_ZN3app8lua_bind35ShieldModule__set_hit_stop_mul_implEPNS_26BattleObjectModuleAccessorEf", n_misc_nop },
    { "_ZN3app11FighterUtil24get_shield_type_of_guardEi", n_fu_shield_type },
    { "_ZN3app8lua_bind33ModelModule__set_joint_scale_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40ERKNS3_8Vector3fE", n_model_set_joint_scale },
    { "_ZN3app8lua_bind32MotionModule__set_frame_2nd_implEPNS_26BattleObjectModuleAccessorEfb", n_misc_nop },
    { "_ZN3app8lua_bind51FighterControlModuleImpl__set_overwrite_pad_lr_implEPNS_26BattleObjectModuleAccessorEf", n_misc_nop },   // (the turn gives the pad lr back)
    { "_ZN3app8lua_bind28GroundModule__update_lr_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },
    // FighterSpecializer_EFlame / _ELight::kirby_esword_update_lr(module): a copying Kirby's Aegis takes his facing (the copy's SPECIAL_N main asks it each frame; PB-U-KIRBY,
    // claim ult.kirby.copy-esword-lr). The held sword's facing is the owner's in the sim already (it rides his hand): nothing to do; unbound, the main stopped there and
    // Kirby stood in EFLAME_SPECIAL_N / ELIGHT_SPECIAL_N to the end (sp_kirby_copy_eflame / _elight 541)
    // MotionModule::enable_set_frame_2nd_partial(boma, int, bool): whether the second layer's partial motion follows set_frame (Steve's mining copy asks it; the second layer's partial is not
    // modelled; PB-U-KIRBY, unbound it stopped the copy's main: Kirby stood in PICKEL_SPECIAL_N to the end of sp_kirby_copy_pickel)
    { "_ZN3app8lua_bind47MotionModule__enable_set_frame_2nd_partial_implEPNS_26BattleObjectModuleAccessorEib", n_misc_nop },
    { "_ZN3app25FighterSpecializer_EFlame22kirby_esword_update_lrERNS_21FighterModuleAccessorE", n_misc_nop },
    { "_ZN3app25FighterSpecializer_ELight22kirby_esword_update_lrERNS_21FighterModuleAccessorE", n_misc_nop },   // (the same turn: the ground module follows the new lr)
    { "_ZN3app8lua_bind35MotionModule__set_next_no_comp_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },   // (the end of a behind arm turns him round and asks the next motion not to blend: Min Min, sp_tantan_side 556; claim ult.tantan.attack-reverse)
    { "_ZN3app8lua_bind31MotionModule__set_rate_2nd_implEPNS_26BattleObjectModuleAccessorEf", n_misc_nop },
    { "_ZN3app8lua_bind30MotionModule__set_link_no_implEPNS_26BattleObjectModuleAccessorEi", n_misc_nop },   // (the link a motion follows: TRAIL_REBOUND's; no linked motion is modelled)
    { "_ZN3app8lua_bind44MotionAnimcmdModule__call_script_single_implEPNS_26BattleObjectModuleAccessorEiN3phx6Hash40Ei", n_m_call_script_single },
    { "_ZN3app7sv_math11vec2_lengthEff", n_sv_vec2_length },
    { "_ZN3app7sv_math14vec2_normalizeEff", n_sv_vec2_normalize },
    { "_ZN3app17sv_kinetic_energy6enableEP9lua_State", n_sv_ke_enable },
    { "_ZN3app8lua_bind39ItemModule__is_success_pickup_item_implEPNS_26BattleObjectModuleAccessorE", n_item_pickup_ok },
    { "_ZN3app8lua_bind28ItemModule__pickup_item_implEPNS_26BattleObjectModuleAccessorENS_8ItemSizeEiiNS_18QuickItemTreatTypeENS_20ItemPickupSearchModeE", n_item_pickup },
    { "_ZN3app8lua_bind37ControlModule__reset_flick_sub_x_implEPNS_26BattleObjectModuleAccessorE", n_c_reset_flick_sub_x },
    { "_ZN3app8lua_bind25MotionModule__weight_implEPNS_26BattleObjectModuleAccessorE", n_m_weight },
    { "_ZN3app11FighterUtil14get_team_colorERKNS_26BattleObjectModuleAccessorE", n_fu_team_color },
    { "_ZN3app11FighterUtil24is_miienemy_fighter_kindEi", n_fu_zero },   // (the Dead init halves the KO blast for a Mii enemy fighter kind: no fighter the sim plays is one)
    { "_ZN3app11FighterUtil21get_effect_team_colorENS_10EColorKindEN3phx6Hash40E", n_fu_effect_team_color },
    { "_ZN3app15sv_fighter_util28get_guard_damage_motion_rateEP9lua_Statem", n_sv_guard_damage_rate },
    { "_ZN3app7sv_math12bezier_curveEfffff", n_sv_bezier },
    { "_ZN3app8lua_bind39EffectModule__set_rgb_partial_last_implEPNS_26BattleObjectModuleAccessorEfff", n_misc_nop },
    { "_ZN3app8lua_bind29EffectModule__req_follow_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40ES4_RKNS3_8Vector3fES7_fbjiiiibb", n_misc_nop },
    { "_ZN3app8lua_bind31EffectModule__req_on_joint_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40ES4_RKNS3_8Vector3fES7_fS7_S7_bjii", n_misc_nop },
    { "_ZN3app16sv_module_access7captureEP9lua_State", n_misc_nop },
    { "_ZN3app8lua_bind28EffectModule__set_scale_implEPNS_26BattleObjectModuleAccessorEjRKN3phx8Vector3fE", n_misc_nop },
    { "_ZN3app11FighterUtil20is_valid_just_shieldERNS_26BattleObjectModuleAccessorE", n_fu_valid_just_shield },
    { "_ZN3app11FighterUtil30is_valid_just_shield_reflectorERNS_26BattleObjectModuleAccessorE", n_fu_valid_just_reflector },
    // ref: FighterUtil::check_melee_rule_time(300, GREATER, true) in status_ShieldBreakFly: true in the probe's matches (the break's invincibility, body 'intangible' from the first record; claim ult.shield.break-fly)
    { "_ZN3app11FighterUtil21check_melee_rule_timeEfNS_25FighterCheckMeleeRuleTimeEb", n_one },
    { "_ZN3app8lua_bind34ShieldModule__set_shield_type_implEPNS_26BattleObjectModuleAccessorENS_10ShieldTypeEii", n_misc_nop },
    { "_ZN3app8lua_bind34GroundModule__is_status_cliff_implEPNS_26BattleObjectModuleAccessorE", n_g_is_status_cliff },
    { "_ZN3app8lua_bind30GroundModule__entry_cliff_implEPNS_26BattleObjectModuleAccessorE", n_g_entry_cliff },
    { "_ZN3app8lua_bind30GroundModule__leave_cliff_implEPNS_26BattleObjectModuleAccessorE", n_g_leave_cliff },
    { "_ZN3app8lua_bind29GroundModule__get_up_pos_implEPNS_26BattleObjectModuleAccessorE", n_g_get_up_pos },
    { "_ZN3app8lua_bind33GroundModule__hang_cliff_pos_implEPNS_26BattleObjectModuleAccessorE", n_g_hang_cliff_pos },
    { "_ZN3app8lua_bind33GroundModule__hang_cliff_dir_implEPNS_26BattleObjectModuleAccessorE", n_g_hang_cliff_dir },
    { "_ZN3app8lua_bind33GroundModule__set_shape_flag_implEPNS_26BattleObjectModuleAccessorEtb", n_g_set_shape_flag },
    { "_ZN3app8lua_bind25DamageModule__damage_implEPNS_26BattleObjectModuleAccessorEi", n_dm_damage },
    { "_ZN3app8lua_bind28MotionModule__trans_tra_implEPNS_26BattleObjectModuleAccessorERN3phx8Vector3fEbb", n_m_trans_tra },
    { "_ZN3app14sv_information16damage_log_valueEP9lua_State", n_sv_damage_log_value },
    { "_ZN3app14sv_information11owner_handiEP9lua_State", n_sv_owner_handi },
    { "_ZN3app14sv_information10owner_rankEP9lua_State", n_sv_owner_rank },
    { "_ZN3app11FighterUtil20get_bury_effect_dataEiN3phx6Hash40Eff", n_bury_effect_data },
    { "_ZN3app8lua_bind26ShakeModule__is_shake_implEPNS_26BattleObjectModuleAccessorE", n_one },   // (a shake is running: the bury code asks for none)
    { "_ZN3app8lua_bind28LuaModule__disable_func_implEPNS_26BattleObjectModuleAccessorENS_21LuaScriptStatusFuncIDE", n_misc_nop },   // (BuryRecovery turns the damage check off)
    { "_ZN3app8lua_bind52DamageModule__set_force_damage_from_last_damage_implEPNS_26BattleObjectModuleAccessorE", n_zero },   // (-> bool: no forced damage, so BuryRecovery goes on to BURY_JUMP)
    { "_ZN3app8lua_bind38DamageModule__end_damage_info_log_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind32GroundModule__get_right_pos_implEPNS_26BattleObjectModuleAccessorE", n_g_right_pos },
    { "_ZN3app8lua_bind31GroundModule__get_left_pos_implEPNS_26BattleObjectModuleAccessorE", n_g_left_pos },
    { "_ZN3app8lua_bind31GroundModule__get_down_pos_implEPNS_26BattleObjectModuleAccessorE", n_g_down_pos },
    { "_ZN3app8lua_bind40DamageModule__start_damage_info_log_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },   // (Bury's damage log restart: nothing to log)
    { "_ZN3app8lua_bind26StopModule__is_damage_implEPNS_26BattleObjectModuleAccessorE", n_stop_is_damage },
    { "_ZN3app8lua_bind42FighterStopModuleImpl__is_damage_stop_implEPNS_26BattleObjectModuleAccessorE", n_stop_is_damage },
    { "_ZN3app8lua_bind31WorkModule__count_down_int_implEPNS_26BattleObjectModuleAccessorEii", n_w_count_down_int },
    { "_ZN3app11FighterUtil21check_damage_speed_upERNS_26BattleObjectModuleAccessorEf", n_fu_check_damage_speed_up },
    { "_ZN3app8lua_bind26TurnModule__is_extern_implEPNS_26BattleObjectModuleAccessorE", n_turn_is_extern },
    { "_ZN3app8lua_bind22ShakeModule__stop_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind48GroundModule__set_coll_stop_slidable_length_implEPNS_26BattleObjectModuleAccessorEf", n_misc_nop },
    { "_ZN3app14sv_information24dead_up_camera_hit_countEv", n_sv_dead_up_hit_count },
    { "_ZN3app14sv_information22is_dead_up_force_crushEP9lua_State", n_sv_false },
    { "_ZN3app14sv_information20is_master_hand_stageEv", n_sv_false },
    { "_ZN3app14sv_information22is_stage_can_dead_backEv", n_sv_true },
    { "_ZN3app14sv_information23is_stage_can_dead_frontEv", n_sv_true },
    { "_ZN3app15sv_fighter_util33check_dead_mode_sub_fighter_afterEP9lua_Statei", n_sv_dead_mode_after },
    { "_ZN3app15sv_fighter_util42get_dead_up_camera_hit_first_rand_offset_xEP9lua_State", n_sv_dead_up_offset_x },
    { "_ZN3app15sv_fighter_util34check_dead_mode_sub_fighter_beforeEP9lua_State", n_sv_false },
    { "_ZN3app14sv_information12dead_up_typeEv", n_sv_dead_up_type },
    { "_ZN3app15sv_fighter_util27get_dead_up_camera_hit_probEP9lua_State", n_sv_dead_up_camera_prob },
    { "_ZN3app15sv_fighter_util26get_dead_up_star_fall_probEP9lua_State", n_sv_dead_up_star_prob },
    // (a second screen KO while one is on the camera: no shared distance group here, so the star's draw follows)
    { "_ZN3app15sv_fighter_util46update_dead_up_camera_hit_first_distance_groupEP9lua_State", n_sv_false },
    // (the screen KO's distance group from the camera, FIGHTER_DEADUP_FALL_DISTANCE_GROUP_NEAR: kept in a status int that only a second screen KO compares)
    { "_ZN3app15sv_fighter_util40get_dead_up_camera_hit_first_distance_groupEP9lua_State", n_sv_int0 },
    { "_ZN3app15sv_fighter_util40get_dead_up_camera_hit_my_distance_groupEP9lua_State", n_sv_int0 },
    // (the screen KO's tilt band, 0 .. 2 of the three thirds of dead_up_camera_hit_rot_min .. _max, the next free one in the game: the first, as for a lone screen KO)
    { "_ZN3app15sv_fighter_util39get_dead_up_camera_hit_first_rand_rot_zEP9lua_State", n_sv_int0 },
    // (the screen KO's mirrored model: MotionModule::set_flip(flip, keep x, keep z); presentation)
    { "_ZN3app8lua_bind27MotionModule__set_flip_implEPNS_26BattleObjectModuleAccessorEbbb", n_misc_nop },
    { "_ZN3app8lua_bind57FighterManager__set_dead_up_camera_hit_cursor_status_implEPNS_14FighterManagerEb", n_misc_nop },   // (the HUD's cursor for the screen KO)
    { "_ZN3app14sv_information20is_disable_lock_downEv", n_sv_false },
    { "_ZN3app7sv_math4randEN3phx6Hash40Ei", n_sv_rand },
    { "_ZN3app15sv_fighter_util28set_restart_pos_bezier_curveEP9lua_Stateffffffii", n_svf_restart_bezier },
    { "_ZN3app8lua_bind39ModelModule__joint_global_position_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40ERNS3_8Vector3fEb", n_model_joint_global_pos },
    { "_ZN3app15sv_fighter_util15set_dead_rumbleEP9lua_State", n_misc_nop },
    { "_ZN3app16sv_module_access6cameraEP9lua_State", n_misc_nop },
    { "_ZN3app16sv_module_access7physicsEP9lua_State", n_misc_nop },
    { "_ZN3app16sv_module_access11color_blendEP9lua_State", n_misc_nop },   // (the charge's body glow: Marth / Lucina / Roy's neutral special hold; presentation only)
    { "_ZN3app8lua_bind22EffectModule__req_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40ERKNS3_8Vector3fES7_fjibi", n_misc_nop },
    { "_ZN3app8lua_bind22SlowModule__clear_implEPNS_26BattleObjectModuleAccessorE", n_slow_clear },
    { "_ZN3app8lua_bind25SoundModule__play_se_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40EbbbbNS_11SoundModule8enSETypeE", n_misc_nop },
    { "_ZN3app8lua_bind26AreaModule__set_whole_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },
    { "_ZN3app8lua_bind27ItemModule__remove_all_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind42CameraModule__set_camera_range_offset_implEPNS_26BattleObjectModuleAccessorERKN3phx8Vector3fEi", n_misc_nop },   // (presentation: Space Pirate Rush's drag)
    { "_ZN3app8lua_bind28CameraModule__req_quake_implEPNS_26BattleObjectModuleAccessorEi", n_misc_nop },
    { "_ZN3app8lua_bind28CameraModule__set_whole_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },
    { "_ZN3app8lua_bind32SoundModule__stop_status_se_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind31SoundModule__set_remain_se_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },   // (the star KO's twinkle sound outlives the fighter: presentation)
    { "_ZN3app8lua_bind48SoundModule__set_continue_se_at_game_finish_implEPNS_26BattleObjectModuleAccessorEib", n_misc_nop },
    { "_ZN3app8lua_bind32StopModule__cancel_hit_stop_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind32VisibilityModule__set_whole_implEPNS_26BattleObjectModuleAccessorEb", n_vis_set_whole },
    { "_ZN3app8lua_bind34ShadowModule__set_draw_status_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },
    { "_ZN3app8lua_bind39PhysicsModule__set_swing_only_anim_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },
    { "_ZN3app8lua_bind40SoundModule__get_common_sound_label_implEPNS_26BattleObjectModuleAccessorEj", n_zero },
    { "_ZN3app8lua_bind41ItemModule__set_have_item_visibility_implEPNS_26BattleObjectModuleAccessorEbi", n_misc_nop },
    { "_ZN3app8lua_bind42EffectModule__is_enable_ground_effect_implEPNS_26BattleObjectModuleAccessorE", n_zero },
    { "_ZN3app8lua_bind42ItemManager__find_active_item_from_id_implEPNS_11ItemManagerEj", n_item_find_active },
    { "_ZN3app8lua_bind19Item__owner_id_implEPNS_4ItemE", n_item_owner_id },
    { "_ZN3app8lua_bind17Item__is_had_implEPNS_4ItemEb", n_item_is_had },
    { "_ZN3app8lua_bind42EffectModule__remove_post_effect_line_implEPNS_26BattleObjectModuleAccessorEib", n_misc_nop },
    { "_ZN3app8lua_bind28CameraModule__reset_all_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind37PhysicsModule__set_swing_rebirth_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },
    { "_ZN3app8lua_bind29EffectModule__req_common_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Ef", n_misc_nop },
    { "_ZN3app15sv_fighter_util20stage_restart_scrollEP9lua_State", n_misc_nop },
    { "_ZN3app8lua_bind52ItemManager__is_change_fighter_restart_position_implEPNS_11ItemManagerE", n_zero },
    { "_ZN3app8lua_bind50FighterManager__is_available_discretion_final_implEPNS_14FighterManagerE", n_zero },
    { "_ZN3app8lua_bind44FighterManager__get_fighter_information_implEPNS_14FighterManagerENS_14FighterEntryIDE", n_zero },
    { "_ZN3app11FighterUtil9get_handiENS_14FighterEntryIDE", n_get_handi },   // (the handicap rule's value, a float: none; ClungDiddy reads it)
    { "_ZN3lib8L2CAgent8math_minERKNS_8L2CValueES3_", n_math_min },
    { "_ZN3lib8L2CAgent8math_maxERKNS_8L2CValueES3_", n_math_max },
    { "_ZN3app8lua_bind43HitModule__set_invincible_frame_global_implEPNS_26BattleObjectModuleAccessorEibi", n_hit_set_invincible_frame },
    { "_ZN3app15sv_fighter_util14set_on_rebirthEP9lua_Stateb", n_misc_nop },
    { "_ZN3app8lua_bind36ArticleModule__generate_article_implEPNS_26BattleObjectModuleAccessorEibi", n_art_generate },   // (the modelled kinds; the others, the Mario pipe ..., are not simulated)
    { "_ZN3app8lua_bind32FighterManager__is_ready_go_implEPNS_14FighterManagerE", n_one },
    { "_ZN3app8lua_bind32GroundModule__attach_ground_implEPNS_26BattleObjectModuleAccessorEb", n_g_attach_ground },
    { "_ZN3app8lua_bind32ArticleModule__remove_exist_implEPNS_26BattleObjectModuleAccessorEiNS_22ArticleOperationTargetE", n_art_remove },
    { "_ZN3app8lua_bind42ArticleModule__remove_exist_object_id_implEPNS_26BattleObjectModuleAccessorEj", n_art_remove_object_id },
    { "_ZN3app8lua_bind33GroundModule__set_shape_kind_implEPNS_26BattleObjectModuleAccessorENS_5grcol22GroundCorrectShapeTypeE", n_misc_nop },
    { "_ZN3app8lua_bind33GroundModule__modify_rhombus_implEPNS_26BattleObjectModuleAccessorEfff", n_misc_nop },
    { "_ZN3app8lua_bind21HitModule__sleep_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },
    { "_ZN3app8lua_bind40MotionModule__remove_motion_partial_implEPNS_26BattleObjectModuleAccessorEib", n_m_remove_motion_partial },
    { "_ZN3app8lua_bind33ArticleModule__change_motion_implEPNS_26BattleObjectModuleAccessorEiN3phx6Hash40Ebf", n_art_change_motion },
    { "_ZN3app8lua_bind39AttackModule__is_infliction_status_implEPNS_26BattleObjectModuleAccessorEj", n_atk_is_infliction },
    { "_ZN3app8lua_bind44AttackModule__clear_inflict_kind_status_implEPNS_26BattleObjectModuleAccessorE", n_atk_clear_inflict },
    { "_ZN3app8lua_bind23ComboModule__count_implEPNS_26BattleObjectModuleAccessorE", n_combo_count },
    { "_ZN3app8lua_bind21ComboModule__set_implEPNS_26BattleObjectModuleAccessorEi", n_combo_set },
    { "_ZN3app8lua_bind23ComboModule__reset_implEPNS_26BattleObjectModuleAccessorE", n_combo_reset },
    // ref: ComboModule::is_enable_combo_input(boma): asked by sub_attack3_uniq_check_param on an attack press while STATUS_ATTACK_FLAG_ENABLE_COMBO_INPUT is on (attack_s3_mtrans sets it):
    // true turns ENABLE_COMBO_PRECEDE on, and the tilt's main chains attack_s3_s2 / _s3 once the script's ENABLE_COMBO opens and the count is under s3_combo_max. Unbound, the call faulted
    // the tilt's exec on every re-press (the fuzzer's "missing native" on status 42). Answered true (claim ult.lua.combo-input)
    { "_ZN3app8lua_bind39ComboModule__is_enable_combo_input_implEPNS_26BattleObjectModuleAccessorE", n_one },
    // (a smash's charge multipliers: the hold isn't reached by the traces, claim ult.lua.combo-module)
    { "_ZN3app8lua_bind39AttackModule__set_power_mul_status_implEPNS_26BattleObjectModuleAccessorEf", n_attack_power_mul_status },
    { "_ZN3app8lua_bind39AttackModule__set_shield_stiff_mul_implEPNS_26BattleObjectModuleAccessorEf", n_misc_nop },
    { "_ZN3app16sv_module_access6cancelEP9lua_State", n_misc_nop },
    { "_ZN3app8lua_bind51FighterStatusModuleImpl__reset_log_action_info_implEPNS_26BattleObjectModuleAccessorEm", n_misc_nop },
    { "_ZN3app17sv_kinetic_energy29set_motion_energy_update_flagEP9lua_State", n_misc_nop },   // (which axes the motion's translation drives: the engine's attack kinetics decide)
    { "_ZN3app8lua_bind52MotionModule__change_motion_force_inherit_frame_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Efff", n_m_change_motion_force_inherit },
    { "_ZN3app11FighterUtil19get_cliff_xlu_frameERNS_26BattleObjectModuleAccessorEN3phx6Hash40E", n_fu_cliff_xlu_frame },
    { "_ZN3app8lua_bind33ControlModule__get_stick_dir_implEPNS_26BattleObjectModuleAccessorE", n_c_stick_dir },
    { "_ZN3app8lua_bind44ControlModule__get_attack_air_stick_dir_implEPNS_26BattleObjectModuleAccessorE", n_c_air_stick_dir },
    { "_ZN3app8lua_bind42ControlModule__get_attack_air_stick_x_implEPNS_26BattleObjectModuleAccessorE", n_c_air_stick_x },
    { "_ZN3app8lua_bind42ControlModule__get_attack_air_stick_y_implEPNS_26BattleObjectModuleAccessorE", n_c_air_stick_y },
    { "_ZN3app8lua_bind30GroundModule__get_rhombus_implEPNS_26BattleObjectModuleAccessorEb", n_g_get_rhombus },
    { "_ZN3app24FighterSpecializer_Simon20ray_check_floor_onlyERNS_7FighterERKN3phx8Vector2fES6_b", n_zero },   // (Simon's aerial: whether the whip's ray from the hand meets a floor line first; answered no until a recording shows one)
    { "_ZN3app8lua_bind30Rhombus2__store_l2c_table_implEPKNS_8Rhombus2E", n_rhombus_store },
    { "_ZN3app11FighterUtil21request_gimmick_breakERNS_26BattleObjectModuleAccessorENS_13GroundTouchIDERKN3phx8Vector3fE", n_zero },
    { "_ZN3app8lua_bind27CameraModule__exit_run_implEPNS_26BattleObjectModuleAccessorEi", n_misc_nop },
    { "_ZN3app8lua_bind27PostureModule__set_rot_implEPNS_26BattleObjectModuleAccessorERKN3phx8Vector3fEi", n_p_set_rot },
    { "_ZN3app11FighterUtil27get_cliff_catch_motion_rateERNS_26BattleObjectModuleAccessorE", n_fu_cliff_catch_rate },
    { "_ZN3app11FighterUtil18yoshi_egg_time_mulERNS_26BattleObjectModuleAccessorE", n_fu_yoshi_egg_time_mul },
    { "_ZN3app8lua_bind38FighterWorkModuleImpl__calc_param_implEPNS_26BattleObjectModuleAccessorEbb", n_misc_nop },
    { "_ZN3app11FighterUtil14reset_hit_dataERNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app11FighterUtil14set_ice_effectERNS_26BattleObjectModuleAccessorEi", n_misc_nop },   // (the ice block's model effect; wave 36d, claim ult.trail.ice-freeze)
    { "_ZN3app11FighterUtil19set_ice_exit_effectERNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind33GroundModule__get_shape_kind_implEPNS_26BattleObjectModuleAccessorE", n_zero },
    { "_ZN3app8lua_bind25EffectModule__remove_implEPNS_26BattleObjectModuleAccessorEjj", n_misc_nop },
    { "_ZN3app8lua_bind36GroundModule__ground_touch_flag_implEPNS_26BattleObjectModuleAccessorE", n_zero },   // (the ice block's floor / wall touch: none read yet)
    { "_ZN3app8lua_bind38GroundModule__set_init_shape_kind_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind33DamageModule__set_damage_mul_implEPNS_26BattleObjectModuleAccessorEf", n_dmg_mul },
    { "_ZN3app11FighterUtil16check_attack_hi4ERNS_26BattleObjectModuleAccessorE", n_fu_check_hi4 },
    { "_ZN3app8lua_bind35ControlModule__get_flick_x_dir_implEPNS_26BattleObjectModuleAccessorE", n_c_flick_x_dir },
    { "_ZN3app8lua_bind35ControlModule__get_flick_y_dir_implEPNS_26BattleObjectModuleAccessorE", n_c_flick_y_dir },
    { "_ZN3app8lua_bind33ControlModule__reset_flick_x_implEPNS_26BattleObjectModuleAccessorE", n_c_reset_flick_x },
    { "_ZN3app8lua_bind33ControlModule__reset_flick_y_implEPNS_26BattleObjectModuleAccessorE", n_c_reset_flick_y },
    { "_ZN3app11FighterUtil36set_parent_external_stat_bank_handleERNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind30HitModule__set_status_all_implEPNS_26BattleObjectModuleAccessorENS_9HitStatusEi", n_hit_set_status_all },
    { "_ZN3app8lua_bind26HitModule__set_status_implEPNS_26BattleObjectModuleAccessorEiNS_9HitStatusEi", n_hit_set_status },
    { "_ZN3app8lua_bind26HitModule__get_status_implEPNS_26BattleObjectModuleAccessorEii", n_hit_get_status },
    { "_ZN3app11FighterUtil12set_hit_dataERNS_26BattleObjectModuleAccessorEiiRKN3phx8Vector3fES6_fNS3_6Hash40ENS_13CollisionPartENS_9HitHeightENS_9HitStatusENS_18CollisionShapeTypeE", n_misc_nop },   // (the egg's hurtbox: ult_hit_place, ult.yoshi.egg-lay-egg)
    { "_ZN3app8lua_bind30PostureModule__base_scale_implEPNS_26BattleObjectModuleAccessorE", n_p_base_scale },
    { "_ZN3app8lua_bind29PostureModule__set_scale_implEPNS_26BattleObjectModuleAccessorEfb", n_p_set_scale },
    { "_ZN3app11FighterUtil21check_cliff_separatedERNS_26BattleObjectModuleAccessorE", n_fu_cliff_separated },
    { "_ZN3app17sv_kinetic_energy21is_cliff_ground_transEP9lua_State", n_sv_ke_cliff_ground_trans },
    { "_ZN3app8lua_bind25HitModule__set_whole_implEPNS_26BattleObjectModuleAccessorENS_9HitStatusEi", n_hit_set_whole },
    { "_ZN3app8lua_bind36HitModule__set_xlu_frame_global_implEPNS_26BattleObjectModuleAccessorEii", n_hit_set_xlu_frame },
    { "_ZN3app8lua_bind50PhysicsModule__set_swing_ground_collision_all_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },
    { "_ZN3app15sv_fighter_util30adjust_joint_pos_change_motionEP9lua_StateN3phx6Hash40E", n_svf_adjust_joint },
    { "_ZN3app8lua_bind34GroundModule__set_ignore_boss_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },
    { "_ZN3app11FighterUtil36set_pickelblock_mode_ignoreandattackERNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app11FighterUtil27set_pickelblock_mode_normalERNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind32GroundModule__is_attachable_implEPNS_26BattleObjectModuleAccessorENS_15GroundTouchFlagE", n_g_is_attachable },
    { "_ZN3app8lua_bind36KineticModule__is_enable_energy_implEPNS_26BattleObjectModuleAccessorEi", n_k_is_enable_energy },
    { "_ZN3app8lua_bind36KineticModule__get_kinetic_type_implEPNS_26BattleObjectModuleAccessorE", n_k_kinetic_type },
    { "_ZN3app8lua_bind40KineticModule__get_sum_speed_length_implEPNS_26BattleObjectModuleAccessorEi", n_k_sum_speed_length },
    { "_ZN3app8lua_bind30StatusModule__status_kind_implEPNS_26BattleObjectModuleAccessorE", n_s_status_kind },
    { "_ZN3app11FighterUtil33get_ground_correct_kind_air_transERNS_26BattleObjectModuleAccessorEi", n_fu_correct_air_trans },
    { "_ZN3app24FighterSpecializer_Snake21is_constraint_articleERNS_7FighterEiNS_22ArticleOperationTargetE", n_snake_constraint },
    { "_ZN3app8lua_bind24TurnModule__is_turn_implEPNS_26BattleObjectModuleAccessorE", n_turn_is_turn },
    { "_ZN3app8lua_bind34MotionModule__set_weight_rate_implEPNS_26BattleObjectModuleAccessorEf", n_m_set_weight_rate },
    { "_ZN3app8lua_bind30MotionModule__prev_weight_implEPNS_26BattleObjectModuleAccessorE", n_m_prev_weight },
    { "_ZN3app8lua_bind29MotionModule__set_weight_implEPNS_26BattleObjectModuleAccessorEfb", n_m_set_weight },
    { "_ZN3app8lua_bind30MotionModule__update_rate_implEPNS_26BattleObjectModuleAccessorE", n_m_update_rate },
    { "_ZN3app8lua_bind37ControlModule__reset_flick_sub_y_implEPNS_26BattleObjectModuleAccessorE", n_c_reset_flick_sub_y },
    { "_ZN3app8lua_bind33ControlModule__reset_trigger_implEPNS_26BattleObjectModuleAccessorE", n_c_reset_trigger },
    { "_ZN3app8lua_bind39ControlModule__is_jump_mini_button_implEPNS_26BattleObjectModuleAccessorE", n_c_jump_mini_button },
    { "_ZN3app8lua_bind37ControlModule__clear_command_one_implEPNS_26BattleObjectModuleAccessorEii", n_c_clear_command_one },
    { "_ZN3app8lua_bind26WorkModule__set_int64_implEPNS_26BattleObjectModuleAccessorEli", n_w_set_int64 },
    { "_ZN3app8lua_bind26WorkModule__get_int64_implEPNS_26BattleObjectModuleAccessorEi", n_w_get_int64 },
    { "_ZN3app17sv_kinetic_energy15set_accel_x_mulEP9lua_State", n_sv_ke_set_accel_x_mul },
    { "_ZN3app17sv_kinetic_energy9add_speedEP9lua_State", n_sv_ke_add_speed },
    { "_ZN3app17sv_kinetic_energy9mul_speedEP9lua_State", n_sv_ke_mul_speed },
    { "_ZN3app17sv_kinetic_energy15mul_x_accel_mulEP9lua_State", n_sv_ke_mul_x_accel_mul },
    { "_ZN3app17sv_kinetic_energy15mul_x_accel_addEP9lua_State", n_sv_ke_mul_x_accel_add },
    { "_ZN3app17sv_kinetic_energy15mul_x_speed_maxEP9lua_State", n_sv_ke_mul_x_speed_max },
    { "_ZN3app17sv_kinetic_energy26controller_set_accel_x_mulEP9lua_State", n_sv_ke_ctrl_accel_mul },
    { "_ZN3app17sv_kinetic_energy26controller_set_accel_x_addEP9lua_State", n_sv_ke_ctrl_accel_add },
    { "_ZN3app8lua_bind28MotionModule__end_frame_implEPNS_26BattleObjectModuleAccessorE", n_m_end_frame },
    { "_ZN3app8lua_bind38MotionModule__end_frame_from_hash_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40E", n_m_end_frame_from_hash },
    { "_ZN3app8lua_bind46FighterMotionModuleImpl__get_cancel_frame_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Eb", n_fm_cancel_frame },
    { "_ZN3app8lua_bind27MotionModule__set_rate_implEPNS_26BattleObjectModuleAccessorEf", n_m_set_rate },
    { "_ZN3app8lua_bind29ArticleModule__get_float_implEPNS_26BattleObjectModuleAccessorEii", n_art_get_float },
    { "_ZN3app25FighterSpecializer_Master31stop_special_lw_hit_motion_rateERNS_7FighterE", n_master_lw_hit_rate_stop },
    { "_ZN3app25FighterSpecializer_Master34restart_special_lw_hit_motion_rateERNS_7FighterE", n_master_lw_hit_rate_restart },
    { "_ZN3app8lua_bind38MotionModule__trans_tra_end_frame_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40ERNS3_8Vector3fE", n_m_trans_tra_end_frame },
    { "_ZN3app8lua_bind26CameraModule__set_run_implEPNS_26BattleObjectModuleAccessorEi", n_cam_nop },
    { "_ZN3app8lua_bind25JostleModule__weight_implEPNS_26BattleObjectModuleAccessorE", n_j_weight },
    { "_ZN3app8lua_bind32JostleModule__target_weight_implEPNS_26BattleObjectModuleAccessorE", n_j_target_weight },
    { "_ZN3app8lua_bind24SlowModule__is_skip_implEPNS_26BattleObjectModuleAccessorE", n_slow_is_skip },
    { "_ZN3app15sv_fighter_util18switch_wait_motionEP9lua_Statei", n_sv_switch_wait_motion },
    { "_ZN3app14sv_information8stage_idEv", n_sv_stage_id },
    { "_ZN3app17sv_kinetic_energy14clear_speed_exEP9lua_State", n_sv_ke_clear_speed_ex },
    { "_ZN3app17sv_kinetic_energy11clear_speedEP9lua_State", n_sv_ke_clear_speed_ex },
    { "_ZN3app25FighterSpecializer_Pickel44check_material_special_hi_generate_fireworksERKNS_26BattleObjectModuleAccessorE", n_pk_fireworks },
    { "_ZN3app25FighterSpecializer_Pickel16sub_material_numERNS_26BattleObjectModuleAccessorEii", n_pk_sub_material },
    { "_ZN3app25FighterSpecializer_Pickel12is_have_toolERKNS_26BattleObjectModuleAccessorE", n_pk_have_tool },
    { "_ZN3app8lua_bind55FighterWorkModuleImpl__calc_escape_air_slide_param_implEPNS_26BattleObjectModuleAccessorEf", n_fw_calc_escape_air_slide },
    { "_ZN3app8lua_bind40MotionModule__is_flag_start_1_frame_implEPNS_26BattleObjectModuleAccessorE", n_m_flag_start_1 },
    { "_ZN3app17sv_kinetic_energy16get_speed_lengthEP9lua_State", n_sv_ke_speed_length },
    { "_ZN3app10DamageInfo13new_l2c_tableEv", n_damageinfo_table },
    { "_ZN3app16sv_battle_object20notify_event_msc_cmdEP9lua_State", n_sv_notify_event },
    { "_ZN3app16sv_module_access4itemEP9lua_State", n_sv_item },
    { "_ZN3lib8L2CAgent9math_ceilERKNS_8L2CValueE", n_math_ceil },
    { "_ZN3app8lua_bind27DamageModule__reaction_implEPNS_26BattleObjectModuleAccessorEi", n_dm_reaction },
    { "_ZN3app11FighterUtil21check_hit_dead_effectERNS_26BattleObjectModuleAccessorE", n_zero },
    { "_ZN3app11FighterUtil23check_cloud_through_outERNS_26BattleObjectModuleAccessorE", n_zero },
    // Ryu's / Ken's air side special by command (the dead range special_air_s_command_dead_range_x to the opponent): not decided (the air 214 is not recorded); false (claim ult.ryu.command-input)
    { "_ZN3app22FighterSpecializer_Ryu27check_special_air_s_commandERNS_26BattleObjectModuleAccessorE", n_ryu_check_air_s_command },
    { "_ZN3app11FighterUtil23set_cloud_through_checkERNS_26BattleObjectModuleAccessorE", n_zero },
    { "_ZN3app15sv_fighter_util29get_damage_effect_line_radiusEP9lua_State", n_misc_nop },
    { "_ZN3app8lua_bind25EffectModule__detach_implEPNS_26BattleObjectModuleAccessorEji", n_misc_nop },
    { "_ZN3app8lua_bind28EffectModule__kill_kind_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Ebb", n_misc_nop },
    { "_ZN3app8lua_bind30EffectModule__remove_time_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40E", n_misc_nop },
    { "_ZN3app8lua_bind44EffectModule__enable_sync_init_pos_last_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind47EffectModule__preset_lifetime_rate_partial_implEPNS_26BattleObjectModuleAccessorEf", n_misc_nop },
    { "_ZN3app8lua_bind50EffectModule__request_post_effect_line_circle_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40ES4_NS3_8Vector2fENS3_8Vector3fEbff", n_misc_nop },
    { "_ZN3app8lua_bind55EffectModule__request_post_effect_line_parallel_2d_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40ENS3_8Vector2fES5_S5_S5_bff", n_misc_nop },   // (the KO's screen lines, dead_area_out: presentation, not drawn)
    { "_ZN3app8lua_bind33CameraModule__set_damage_fly_implEPNS_26BattleObjectModuleAccessorEi", n_misc_nop },
    { "_ZN3app8lua_bind34CameraModule__exit_damage_fly_implEPNS_26BattleObjectModuleAccessorEi", n_misc_nop },
    { "_ZN3app8lua_bind44GroundModule__set_test_coll_stop_status_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },
    { "_ZN3app8lua_bind61FighterMotionModuleImpl__start_damage_stop_interpolation_implEPNS_26BattleObjectModuleAccessorEf", n_fm_start_damage_stop_intp },
    { "_ZN3app7sv_math5randfEN3phx6Hash40Ef", n_sv_randf },
    { "_ZN3app8lua_bind33ArticleModule__change_status_implEPNS_26BattleObjectModuleAccessorEiiNS_22ArticleOperationTargetE", n_art_change_status },   // (the modelled kinds' statuses: Inkling's Roller; FLUDD's pump and the like are not simulated)
    { "_ZN3app8lua_bind31ArticleModule__get_article_implEPNS_26BattleObjectModuleAccessorEi", n_art_get_article },
    { "_ZN3app8lua_bind34Article__get_battle_object_id_implEPNS_7ArticleE", n_art_object_id },
    { "_ZN3app8lua_bind25AreaModule__is_water_implEPNS_26BattleObjectModuleAccessorE", n_zero },   // (no water on the stages simulated; Wario's ESCAPE asks at its end)
    { "_ZN3app8lua_bind34ModelModule__set_joint_rotate_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40ERKNS3_8Vector3fENS_23MotionNodeRotateComposeENS_21MotionNodeRotateOrderE", n_m_set_joint_rotate },
    { "_ZN3app8lua_bind32PostureModule__set_stick_lr_implEPNS_26BattleObjectModuleAccessorEf", n_p_set_stick_lr },
    { "_ZN3app8lua_bind35MotionModule__trans_move_speed_implEPNS_26BattleObjectModuleAccessorE", n_m_trans_move_speed },
    { "_ZN3app8lua_bind36MotionModule__trans_joint_scale_implEPNS_26BattleObjectModuleAccessorE", n_m_trans_joint_scale },
    { "_ZN3app8lua_bind48MotionModule__set_trans_move_speed_no_scale_implEPNS_26BattleObjectModuleAccessorEb", n_m_set_trans_no_scale },
    { "_ZN3app8lua_bind35GroundModule__get_touch_normal_implEPNS_26BattleObjectModuleAccessorEj", n_g_touch_normal },
    { "_ZN3app8lua_bind40GroundModule__select_cliff_hangdata_implEPNS_26BattleObjectModuleAccessorEj", n_g_select_hangdata },
    { "_ZN3app8lua_bind37GroundModule__set_passable_check_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },
    { "_ZN3app8lua_bind41MotionModule__set_stop_interpolation_implEPNS_26BattleObjectModuleAccessorEfb", n_misc_nop },
    { "_ZN3app8lua_bind65FighterMotionModuleImpl__set_pause_motion_interpolation_stop_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind32WorkModule__get_param_int64_implEPNS_26BattleObjectModuleAccessorEmm", n_w_get_param_int64 },
    { "_ZN3app11FighterUtil23is_touch_passive_groundERNS_26BattleObjectModuleAccessorEj", n_fu_touch_passive_ground },
    { "_ZN3app11FighterUtil24get_opponent_fighter_numERNS_26BattleObjectModuleAccessorEb", n_fu_opponent_num },
    { "_ZN3app8lua_bind37ControlModule__get_trigger_count_implEPNS_26BattleObjectModuleAccessorEh", n_c_trigger_count },
    { "_ZN3app8lua_bind42ControlModule__get_trigger_count_prev_implEPNS_26BattleObjectModuleAccessorEh", n_c_trigger_count_prev },
    { "_ZN3app8lua_bind33ControlModule__is_stick_side_implEPNS_26BattleObjectModuleAccessorE", n_c_is_stick_side },
    { "_ZN3app8lua_bind33GroundModule__get_touch_flag_implEPNS_26BattleObjectModuleAccessorE", n_g_touch_flag },
    { "_ZN3app8lua_bind32GroundModule__get_touch_pos_implEPNS_26BattleObjectModuleAccessorEj", n_g_touch_pos },
    { "_ZN3app7sv_math4powfEff", n_sv_powf },
    { "_ZN3app8lua_bind54BattleObjectManager__is_active_find_battle_object_implEPNS_19BattleObjectManagerEj", n_bom_is_active },
    { "_ZN3app8lua_bind42ControlModule__get_down_stand_fb_kind_implEPNS_26BattleObjectModuleAccessorE", n_c_down_stand_fb_kind },
    { "_ZN3app8lua_bind44ControlModule__reset_down_stand_fb_kind_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind30AreaModule__set_center_x0_implEPNS_26BattleObjectModuleAccessorEib", n_misc_nop },
    { "_ZN3app8lua_bind32CameraModule__req_quake_pos_implEPNS_26BattleObjectModuleAccessorEiRKN3phx8Vector3fE", n_misc_nop },
    { "_ZN3app11FighterUtil13jump_board_onERNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind25GroundModule__attach_implEPNS_26BattleObjectModuleAccessorENS_15GroundTouchFlagE", n_misc_nop },
    { "_ZN3app15sv_fighter_util11adjust_ceilEP9lua_Statefb", n_misc_nop },
    { "_ZN3app15sv_fighter_util11adjust_wallEP9lua_Statefffbb", n_sv_adjust_wall },
    { "_ZN3app15sv_fighter_util21set_angle_wall_normalEP9lua_Statef", n_misc_nop },
    { "_ZN3app8lua_bind49FighterStopModuleImpl__get_damage_stop_frame_implEPNS_26BattleObjectModuleAccessorE", n_fs_damage_stop_frame },
    { "_ZN3app8lua_bind25PostureModule__scale_implEPNS_26BattleObjectModuleAccessorE", n_p_scale },
    { "_ZN3app8lua_bind31PostureModule__owner_scale_implEPNS_26BattleObjectModuleAccessorE", n_p_owner_scale },
    { "_ZN3app8lua_bind24GroundModule__get_z_implEPNS_26BattleObjectModuleAccessorE", n_m_zero_f },
    { "_ZN3app8lua_bind27EffectModule__req_time_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40EiRKNS3_8Vector3fES7_fjbb", n_misc_nop },
    { "_ZN3app8lua_bind30MotionModule__set_no_comp_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },
    { "_ZN3app8lua_bind34EffectModule__get_last_handle_implEPNS_26BattleObjectModuleAccessorE", n_zero },
    { "_ZN3app8lua_bind40StopModule__get_hit_stop_real_frame_implEPNS_26BattleObjectModuleAccessorE", n_fs_damage_stop_frame },   // (an effect's timing only)
    { "_ZN3app8lua_bind60FighterControlModuleImpl__is_enable_hit_stop_delay_life_implEPNS_26BattleObjectModuleAccessorE", n_fc_hit_stop_delay_life },
    { "_ZN3app8lua_bind28PostureModule__prev_pos_implEPNS_26BattleObjectModuleAccessorE", n_p_prev_pos },
    { "_ZN3app8lua_bind31PostureModule__prev_pos_2d_implEPNS_26BattleObjectModuleAccessorE", n_p_prev_pos },   // (wave 37a: Isabelle's SPECIAL_S_THROW reads the thrown fighter's step for its power add)
    { "_ZN3app8lua_bind23PostureModule__pos_implEPNS_26BattleObjectModuleAccessorE", n_p_pos },
    { "_ZN3app8lua_bind29GroundModule__center_pos_implEPNS_26BattleObjectModuleAccessorE", n_g_center_pos_v3 },
    // GroundModule::get_shape_safe_pos(boma) -> Vector3f const*: the last place the body's shape was clear of the ground (Steve's cart, 0x207 end): here the body's position (claim ult.lua.shape-safe-pos)
    { "_ZN3app8lua_bind37GroundModule__get_shape_safe_pos_implEPNS_26BattleObjectModuleAccessorE", n_p_pos },
    { "_ZN3app8lua_bind55FighterControlModuleImpl__is_enable_hit_stop_delay_implEPNS_26BattleObjectModuleAccessorE", n_zero },
    { "_ZN3app8lua_bind32CancelModule__enable_cancel_implEPNS_26BattleObjectModuleAccessorE", n_cancel_enable },
    { "_ZN3app8lua_bind23StopModule__is_hit_implEPNS_26BattleObjectModuleAccessorE", n_stop_is_hit },
    { "_ZN3app8lua_bind35StopModule__set_hit_stop_frame_implEPNS_26BattleObjectModuleAccessorEib", n_stop_set_hit_frame },
    { "_ZN3app8lua_bind29MotionModule__is_no_comp_implEPNS_26BattleObjectModuleAccessorE", n_zero },
    { "_ZN3app8lua_bind30ControlModule__set_rumble_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Eibj", n_misc_nop },
    { "_ZN3app8lua_bind30GroundModule__set_correct_implEPNS_26BattleObjectModuleAccessorENS_17GroundCorrectKindE", n_g_set_correct },
    { "_ZN3app8lua_bind34GroundModule__set_cliff_check_implEPNS_26BattleObjectModuleAccessorENS_20GroundCliffCheckKindE", n_misc_nop },
    { "_ZN3app11FighterUtil12cheer_damageERNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app11FighterUtil20set_damage_fly_angleERNS_26BattleObjectModuleAccessorEfffNS_23MotionNodeRotateComposeE", n_fu_set_damage_fly_angle },
    { "_ZN3app8lua_bind39ControlModule__get_attack_air_kind_implEPNS_26BattleObjectModuleAccessorE", n_c_attack_air_kind },
    { "_ZN3app8lua_bind41ControlModule__reset_attack_air_kind_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind39ControlModule__set_attack_air_kind_implEPNS_26BattleObjectModuleAccessorEi", n_misc_nop },
    { "_ZN3lib8L2CAgent4sortERKNS_8L2CValueES3_", n_misc_nop },   // (Judge's number panel shuffle: ult.gamewatch.judge)
    { "_ZN3app28FighterSpecializer_GameWatch10init_panelERNS_26BattleObjectModuleAccessorE", n_gw_init_panel },
    { "_ZN3app8lua_bind42ControlModule__get_attack_hi3_fb_kind_implEPNS_26BattleObjectModuleAccessorE", n_zero },   // (ATTACK3_KIND_F: no reverse tilt)
    { "_ZN3app8lua_bind42ControlModule__get_attack_lw3_fb_kind_implEPNS_26BattleObjectModuleAccessorE", n_c_attack_lw3_fb_kind },
    { "_ZN3app15sv_fighter_util22get_attack_s3_s_motionEP9lua_State", n_sv_attack_s3_s_motion },
    { "_ZN3app15sv_fighter_util21get_attack_hi3_motionEP9lua_State", n_sv_attack_hi3_motion },
    { "_ZN3app15sv_fighter_util21get_attack_lw3_motionEP9lua_State", n_sv_attack_lw3_motion },
    { "_ZN3app17sv_kinetic_energy13set_chara_dirEP9lua_State", n_sv_ke_set_chara_dir },
    { "_ZN3app8lua_bind28MotionModule__is_looped_implEPNS_26BattleObjectModuleAccessorE", n_m_is_looped },
    { "_ZN3app8lua_bind27CatchModule__set_catch_implEPNS_26BattleObjectModuleAccessorEj", n_catch_nop },
    { "_ZN3app8lua_bind26PhysicsModule__set_ik_implEPNS_26BattleObjectModuleAccessorEif", n_catch_nop },
    { "_ZN3app8lua_bind33ModelModule__clear_joint_srt_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40E", n_m_clear_joint_srt },
    { "_ZN3app8lua_bind39PhysicsModule__get_ik_end_joint_id_implEPNS_26BattleObjectModuleAccessorEi", n_catch_nop },
    { "_ZN3app8lua_bind35LinkModule__get_node_object_id_implEPNS_26BattleObjectModuleAccessorEi", n_link_node_object_id },
    { "_ZN3app16sv_battle_object15module_accessorEj", n_sv_bo_module_accessor },
    { "_ZN3app16sv_battle_object8categoryEj", n_sv_bo_category },
    { "_ZN3app8lua_bind26CatchModule__is_catch_implEPNS_26BattleObjectModuleAccessorE", n_catch_is_catch },
    { "_ZN3app8lua_bind35CatchModule__capture_object_id_implEPNS_26BattleObjectModuleAccessorEb", n_catch_capture_object_id },
    { "_ZN3app8lua_bind36CatchModule__capture_pos_x_diff_implEPNS_26BattleObjectModuleAccessorE", n_catch_capture_pos_x_diff },
    { "_ZN3app8lua_bind38JostleModule__set_ignore_owner_id_implEPNS_26BattleObjectModuleAccessorEi", n_catch_nop },
    { "_ZN3app8lua_bind39LinkModule__send_event_nodes_throw_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40ES4_biii", n_link_send_event_nodes_throw },
    { "_ZN3app15sv_fighter_util10is_body_upEP9lua_State", n_sv_is_body_up },
    { "_ZN3app8lua_bind39AreaModule__is_exist_area_instance_implEPNS_26BattleObjectModuleAccessorEi", n_area_is_exist },
    { "_ZN3app8lua_bind29KineticModule__mul_speed_implEPNS_26BattleObjectModuleAccessorERKN3phx8Vector3fEi", n_k_mul_speed },
    { "_ZN3app8lua_bind33KineticModule__get_sum_speed_implEPNS_26BattleObjectModuleAccessorEi", n_k_get_sum_speed },
    { "_ZN3app8lua_bind32ReflectorModule__set_status_implEPNS_26BattleObjectModuleAccessorEiNS_12ShieldStatusEi", n_reflector_set_status },
    // wave 25d (41d): natives the frontend's play reaches and no trace did (claim ult.lua.default-on): the tilt's turn ask (reserve_on_attack_button must be bound: unbound, the jump squat's exec of a fighter holding A is dropped and the jump hangs, frontend_split), the turn module's end, an article's second motion layer (sv_battle_object::pos stays unbound: bound, the jab status of Mario / Fox / Hero hangs; the missing native drops that call, as in the suite)
    { "_ZN3app8lua_bind55FighterControlModuleImpl__reserve_on_attack_button_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },
    // (PB-X-ULTSIM: Min Min's JUMP_SQUAT exec asks reserve_on_special_button after a B press in the squat (IW_FLAG_ATTACK_JUMP_MINI_SPECIAL); unbound, the exec was dropped every frame and the
    //  jump squat held its frame 5 for good (fuzz long_status JUMP_SQUAT). Bound as the attack one: the reserved press itself is not modelled, divergence ult.tantan.jump-mini-special)
    { "_ZN3app8lua_bind56FighterControlModuleImpl__reserve_on_special_button_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind49FighterControlModuleImpl__get_attack_s3_turn_implEPNS_26BattleObjectModuleAccessorE", n_zero },
    // wave 32f (Kazuya, claim ult.demon.natives): the tilt pre's reserved-turn delete (nothing is reserved here) and the second motion layer's end (no layer: ended)
    { "_ZN3app8lua_bind53FighterControlModuleImpl__delete_reserve_turn_lr_implEPNS_26BattleObjectModuleAccessorEii", n_misc_nop },
    { "_ZN3app8lua_bind29MotionModule__is_end_2nd_implEPNS_26BattleObjectModuleAccessorE", n_m_is_end_2nd },
    { "_ZN3app8lua_bind45ControlModule__item_light_throw_fb4_kind_implEPNS_26BattleObjectModuleAccessorE", n_c_item_throw_fb_kind },
    { "_ZN3app8lua_bind44ControlModule__item_light_throw_fb_kind_implEPNS_26BattleObjectModuleAccessorE", n_c_item_throw_fb_kind },
    { "_ZN3app8lua_bind49ControlModule__item_light_throw_air_fb4_kind_implEPNS_26BattleObjectModuleAccessorE", n_c_item_throw_fb_kind },
    { "_ZN3app8lua_bind48ControlModule__item_light_throw_air_fb_kind_implEPNS_26BattleObjectModuleAccessorE", n_c_item_throw_air_fb_kind },
    { "_ZN3app8lua_bind25TurnModule__end_turn_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind27TurnModule__ry_reverse_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },   // (the model's y rotation turned over: the facing is the sim's own)
    { "_ZN3app8lua_bind35ArticleModule__motion_kind_2nd_implEPNS_26BattleObjectModuleAccessorEiNS_22ArticleOperationTargetE", n_art_motion_kind_2nd },
    { "_ZN3app16sv_battle_object7is_nullEj", n_sv_bo_is_null },
    { "_ZN3app16sv_battle_object9is_activeEj", n_sv_bo_is_active },
    { "_ZN3app16sv_battle_object4kindEj", n_sv_bo_kind },
    { "_ZN3app16sv_battle_object3posEj", n_sv_bo_pos },
    { "_ZN3app8lua_bind34ArticleModule__is_generatable_implEPNS_26BattleObjectModuleAccessorEi", n_art_is_generatable },
    { "_ZN3app8lua_bind43ArticleModule__generate_article_enable_implEPNS_26BattleObjectModuleAccessorEibi", n_art_generate_enable },
    { "_ZN3app8lua_bind39ArticleModule__change_status_exist_implEPNS_26BattleObjectModuleAccessorEii", n_art_change_status },
    { "_ZN3app8lua_bind35AttackModule__set_accept_no_lr_implEPNS_26BattleObjectModuleAccessorEib", n_misc_nop },
    { "_ZN3app8lua_bind39AttackModule__set_power_add_status_implEPNS_26BattleObjectModuleAccessorEf", n_atk_set_power_add_status },
    { "_ZN3app8lua_bind28AttackModule__is_attack_implEPNS_26BattleObjectModuleAccessorEib", n_atk_is_attack },
    { "_ZN3app8lua_bind43GroundModule__set_no_cliff_stop_energy_implEPNS_26BattleObjectModuleAccessorEi", n_misc_nop },
    { "_ZN3app8lua_bind30GroundModule__cliff_check_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind36ControlModule__stop_rumble_kind_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Ej", n_misc_nop },
    { "_ZN3app8lua_bind49ControlModule__set_add_jump_mini_button_life_implEPNS_26BattleObjectModuleAccessorEa", n_misc_nop },
    { "_ZN3app8lua_bind46DamageModule__set_no_reaction_mode_status_implEPNS_26BattleObjectModuleAccessorENS_20DamageNoReactionModeEffi", n_no_reaction_mode },   // (armour: ult_damage.c armor_hit; Incineroar's Revenge its own revenge_hit)
    { "_ZN3app8lua_bind48DamageModule__reset_no_reaction_mode_status_implEPNS_26BattleObjectModuleAccessorE", n_no_reaction_reset },
    { "_ZN3app8lua_bind33LinkModule__send_event_nodes_implEPNS_26BattleObjectModuleAccessorEiN3phx6Hash40Ej", n_link_send_event_nodes_hash },
    { "_ZN3app8lua_bind25SoundModule__stop_se_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Ej", n_misc_nop },
    { "_ZN3app8lua_bind32VisibilityModule__set_int64_implEPNS_26BattleObjectModuleAccessorEll", n_vis_set_int64 },
    { "_ZN3app11FighterUtil14flash_eye_infoERNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app25FighterSpecializer_Dedede28check_special_s_pickup_goldoERNS_7FighterE", n_zero },
    { "_ZN3app8lua_bind25PostureModule__rot_z_implEPNS_26BattleObjectModuleAccessorEi", n_p_rot_z },
    { "_ZN3app8lua_bind53FighterControlModuleImpl__update_attack_air_kind_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },
    { "_ZN3app17sv_kinetic_energy14get_rotation_xEP9lua_State", n_misc_nop },
    { "_ZN3app17sv_kinetic_energy14get_rotation_yEP9lua_State", n_misc_nop },
    { "_ZN3app17sv_kinetic_energy14get_rotation_zEP9lua_State", n_misc_nop },
    { "_ZN3app8lua_bind28GroundModule__ray_check_implEPNS_26BattleObjectModuleAccessorERKN3phx8Vector2fES6_b", n_g_ray_check },
    { "_ZN3app8lua_bind36GroundModule__ray_check_hit_pos_implEPNS_26BattleObjectModuleAccessorERKN3phx8Vector2fES6_RS4_b", n_g_ray_hit_pos },
    { "_ZN3app8lua_bind40ControlModule__get_flick_no_reset_x_implEPNS_26BattleObjectModuleAccessorE", n_c_flick_no_reset_x },
    { "_ZN3app17sv_kinetic_energy13set_speed_mulEP9lua_State", n_sv_ke_set_speed_mul },
    { "_ZN3app17sv_kinetic_energy6unableEP9lua_State", n_sv_ke_unable },
    { "_ZN3app17sv_kinetic_energy9get_speedEP9lua_State", n_sv_ke_get_speed },
    { "_ZN3app17sv_kinetic_energy18get_stable_speed_xEP9lua_State", n_sv_ke_stable_x },
    { "_ZN3app17sv_kinetic_energy18get_stable_speed_yEP9lua_State", n_sv_ke_stable_y },
    { "_ZN3app17sv_kinetic_energy17get_limit_speed_xEP9lua_State", n_sv_ke_limit_x },
    { "_ZN3app17sv_kinetic_energy17get_limit_speed_yEP9lua_State", n_sv_ke_limit_y },
    { "_ZN3app17sv_kinetic_energy11get_brake_yEP9lua_State", n_sv_ke_brake_y },
    { "_ZN3app17sv_kinetic_energy11get_brake_xEP9lua_State", n_sv_ke_brake_x },
    { "_ZN3app17sv_kinetic_energy11get_speed_xEP9lua_State", n_sv_ke_speed_x },
    { "_ZN3app17sv_kinetic_energy9set_brakeEP9lua_State", n_sv_ke_set_brake },
    { "_ZN3app17sv_kinetic_energy12friction_offEP9lua_State", n_sv_ke_friction_off },
    { "_ZN3app17sv_kinetic_energy11friction_onEP9lua_State", n_sv_ke_friction_on },
    { "_ZN3app8lua_bind30KineticModule__get_energy_implEPNS_26BattleObjectModuleAccessorEi", n_k_get_energy },
    { "_ZN3app8lua_bind26KineticEnergy__unable_implEPNS_13KineticEnergyE", n_ke_unable },
    { "_ZN3app8lua_bind26KineticEnergy__enable_implEPNS_13KineticEnergyE", n_ke_enable },
    { "_ZN3app8lua_bind29KineticEnergy__get_speed_implEPNS_13KineticEnergyE", n_ke_get_speed },
    { "_ZN3app8lua_bind47KineticEnergy__on_consider_ground_friction_implEPNS_13KineticEnergyE", n_misc_nop },   // (Jigglypuff: the energy brakes with the ground's friction; not modelled)
    { "_ZN3app8lua_bind32KineticEnergy__reset_energy_implEPNS_13KineticEnergyEiRKN3phx8Vector2fERKNS3_8Vector3fERNS_26BattleObjectModuleAccessorE", n_ke_reset_energy },
    { "_ZN3app14KineticUtility19reset_enable_energyEiRNS_26BattleObjectModuleAccessorEiRKN3phx8Vector2fERKNS3_8Vector3fE", n_ku_reset_enable_energy },
    { "_ZN3app8lua_bind38WorkModule__clear_transition_term_implEPNS_26BattleObjectModuleAccessorE", n_w_clear_terms },
    { "_ZN3app8lua_bind49FighterControlModuleImpl__get_special_s_turn_implEPNS_26BattleObjectModuleAccessorE", n_c_turn_command },   // (Min Min's side special asks whether the input turned the fighter round: no)
    { "_ZN3app8lua_bind35KineticEnergyNormal__set_speed_implEPNS_19KineticEnergyNormalERKN3phx8Vector2fE", n_ken_set_speed },
    { "_ZN3app8lua_bind35KineticEnergyNormal__set_accel_implEPNS_19KineticEnergyNormalERKN3phx8Vector2fE", n_ken_set_accel },
    { "_ZN3app8lua_bind35KineticEnergyNormal__set_brake_implEPNS_19KineticEnergyNormalERKN3phx8Vector2fE", n_ken_set_brake },
    { "_ZN3app8lua_bind42KineticEnergyNormal__set_stable_speed_implEPNS_19KineticEnergyNormalERKN3phx8Vector2fE", n_ken_set_stable },
    { "_ZN3app8lua_bind43FighterKineticEnergyGravity__set_accel_implEPNS_27FighterKineticEnergyGravityEf", n_fkg_set_accel },
    { "_ZN3app8lua_bind50FighterKineticEnergyGravity__set_stable_speed_implEPNS_27FighterKineticEnergyGravityEf", n_fkg_set_stable },
    { "_ZN3app8lua_bind49FighterKineticEnergyGravity__set_limit_speed_implEPNS_27FighterKineticEnergyGravityEf", n_fkg_set_limit },
    { "_ZN3app8lua_bind43FighterKineticEnergyGravity__set_speed_implEPNS_27FighterKineticEnergyGravityEf", n_fkg_set_speed },
    { "_ZN3app8lua_bind43FighterKineticEnergyGravity__get_accel_implEPNS_27FighterKineticEnergyGravityE", n_fkg_get_accel },
    { "_ZN3app8lua_bind50FighterKineticEnergyGravity__get_stable_speed_implEPNS_27FighterKineticEnergyGravityE", n_fkg_get_stable },
    { "_ZN3app8lua_bind46FighterKineticEnergyMotion__set_speed_mul_implEPNS_26FighterKineticEnergyMotionEf", n_fkm_set_speed_mul },
    { "_ZN3app8lua_bind42FighterKineticEnergyMotion__set_angle_implEPNS_26FighterKineticEnergyMotionEf", n_misc_nop },
    { "_ZN3app8lua_bind30GroundModule__get_correct_implEPNS_26BattleObjectModuleAccessorE", n_g_get_correct },
    { "_ZN3app8lua_bind52GroundModule__get_touch_normal_consider_gravity_implEPNS_26BattleObjectModuleAccessorEj", n_g_flat_normal },
    { "_ZN3app8lua_bind30SlopeModule__floor_diff_l_implEPNS_26BattleObjectModuleAccessorE", n_m_zero_f },
    { "_ZN3app8lua_bind30SlopeModule__floor_diff_r_implEPNS_26BattleObjectModuleAccessorE", n_m_zero_f },
    { "_ZN3app8lua_bind37GroundModule__is_wall_touch_line_implEPNS_26BattleObjectModuleAccessorEj", n_zero },
    { "_ZN3app8lua_bind46ModelModule__joint_global_offset_from_top_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40ERNS3_8Vector3fE", n_mdl_joint_offset_top },
    { "_ZN3app8lua_bind35BattleObjectWorld__gravity_pos_implEPNS_17BattleObjectWorldE", n_bow_gravity_pos },
    { "_ZN3app24FighterSpecializer_Purin32special_n_remove_effect_flushingERNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app24FighterSpecializer_Purin31special_n_req_effect_dash_smokeERNS_26BattleObjectModuleAccessorE", n_misc_nop },   // (effects: presentation; its absence faulted the Rollout's main before it handed over to the loop: ult.purin.roll-air-main)
    { "_ZN3app8lua_bind31ControlModule__stop_rumble_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },
    { "_ZN3app24FighterSpecializer_Purin19special_n_set_powerERNS_26BattleObjectModuleAccessorE", n_purin_set_power },   // (the rollout's damage rise by charge: power mul is not modelled)
    { "_ZN3app8lua_bind52KineticEnergyNormal__off_consider_ground_normal_implEPNS_19KineticEnergyNormalE", n_misc_nop },
    { "_ZN3app8lua_bind51ModelModule__joint_global_position_with_offset_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40ERKNS3_8Vector3fERS5_b", n_mdl_joint_pos_offset },
    { "_ZN3app8lua_bind34ArticleModule__get_active_num_implEPNS_26BattleObjectModuleAccessorEi", n_art_active_num },
    { "_ZN3app8lua_bind39AreaModule__get_area_contact_count_implEPNS_26BattleObjectModuleAccessorEi", n_zero },
    { "_ZN3app8lua_bind26MotionModule__is_flip_implEPNS_26BattleObjectModuleAccessorE", n_m_is_flip },
    { "_ZN3app8lua_bind34MotionModule__motion_kind_2nd_implEPNS_26BattleObjectModuleAccessorE", n_m_motion_kind_2nd },
    { "_ZN3app8lua_bind41ItemManager__get_num_of_ownered_item_implEPNS_11ItemManagerEjNS_8ItemKindE", n_item_owned_num },
    { "_ZN3app8lua_bind40ArticleModule__set_visibility_whole_implEPNS_26BattleObjectModuleAccessorEibNS_22ArticleOperationTargetE", n_art_set_vis_whole },
    { "_ZN3app8lua_bind47VisibilityModule__set_status_default_int64_implEPNS_26BattleObjectModuleAccessorEll", n_vis_set_status_default },
    { "_ZN3app8lua_bind30ModelModule__joint_rotate_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40ERNS3_8Vector3fE", n_misc_nop },
    { "_ZN3app8lua_bind37ModelModule__set_joint_translate_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40ERKNS3_8Vector3fEbb", n_misc_nop },
    { "_ZN3app8lua_bind35ModelModule__virtual_joint_tra_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40E", n_misc_nop },
    { "_ZN3app8lua_bind23EffectModule__kill_implEPNS_26BattleObjectModuleAccessorEjbb", n_misc_nop },
    { "_ZN3app8lua_bind35EffectModule__set_visible_kind_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Eb", n_misc_nop },
    { "_ZN3app8lua_bind26EffectModule__set_rot_implEPNS_26BattleObjectModuleAccessorEjRKN3phx8Vector3fE", n_misc_nop },
    { "_ZN3app8lua_bind26EffectModule__set_pos_implEPNS_26BattleObjectModuleAccessorEjRKN3phx8Vector3fE", n_misc_nop },
    { "_ZN3app8lua_bind28EffectModule__set_alpha_implEPNS_26BattleObjectModuleAccessorEjf", n_misc_nop },
    { "_ZN3app8lua_bind30EffectModule__detach_kind_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Ei", n_misc_nop },
    { "_ZN3app8lua_bind50MotionAnimcmdModule__enable_skip_delay_update_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind43ItemModule__set_attach_item_visibility_implEPNS_26BattleObjectModuleAccessorEbh", n_misc_nop },
    { "_ZN3app8lua_bind40ItemModule__set_change_status_event_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },
    { "_ZN3app8lua_bind33SoundModule__play_landing_se_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40E", n_misc_nop },
    { "_ZN3app8lua_bind32SoundModule__play_status_se_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Ebbb", n_misc_nop },
    { "_ZN3app8lua_bind32SoundModule__stop_se_handle_implEPNS_26BattleObjectModuleAccessorEij", n_misc_nop },
    { "_ZN3app8lua_bind28SoundModule__set_se_vol_implEPNS_26BattleObjectModuleAccessorEifi", n_misc_nop },
    { "_ZN3app8lua_bind44SoundModule__set_se_pitch_status_handle_implEPNS_26BattleObjectModuleAccessorEif", n_misc_nop },
    { "_ZN3app8lua_bind32HitModule__set_status_joint_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40ENS_9HitStatusEi", n_misc_nop },
    { "_ZN3app8lua_bind28AreaModule__enable_area_implEPNS_26BattleObjectModuleAccessorEibi", n_misc_nop },
    { "_ZN3app8lua_bind26WorkModule__clear_all_implEPNS_26BattleObjectModuleAccessorENS_8WorkKindE", n_misc_nop },
    { "_ZN3app8lua_bind42MotionModule__set_frame_sync_anim_cmd_implEPNS_26BattleObjectModuleAccessorEfbbb", n_m_set_frame_sync },
    { "_ZN3app8lua_bind31AbsorberModule__set_status_implEPNS_26BattleObjectModuleAccessorEiNS_12ShieldStatusEi", n_absorber_set_status },
    { "_ZN3app8lua_bind29ArticleModule__set_frame_implEPNS_26BattleObjectModuleAccessorEif", n_art_set_frame },
    { "_ZN3app8lua_bind26ArticleModule__remove_implEPNS_26BattleObjectModuleAccessorEiNS_22ArticleOperationTargetE", n_art_remove },   // (as remove_exist: Corrin's status ends let the spear / dragon hand go with it; a nop left them on the stage for good when the move was cut short, PB-T-TETHER fuzz obj_stuck)
    { "_ZN3app8lua_bind31ArticleModule__shoot_exist_implEPNS_26BattleObjectModuleAccessorEiNS_22ArticleOperationTargetEb", n_art_shoot },
    { "_ZN3app8lua_bind25ArticleModule__shoot_implEPNS_26BattleObjectModuleAccessorEiNS_22ArticleOperationTargetEb", n_art_shoot },
    { "_ZN3app8lua_bind46ArticleModule__generate_article_have_item_implEPNS_26BattleObjectModuleAccessorEiiN3phx6Hash40E", n_art_generate_have },
    { "_ZN3app8lua_bind35StatusModule__set_succeeds_bit_implEPNS_26BattleObjectModuleAccessorEi", n_misc_nop },
    { "_ZN3app8lua_bind31GroundModule__set_offset_x_implEPNS_26BattleObjectModuleAccessorEf", n_misc_nop },
    { "_ZN3app8lua_bind60GroundModule__set_shape_data_rhombus_modify_node_offset_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40ERKNS3_8Vector3fE", n_misc_nop },
    { "_ZN3app8lua_bind51ControlModule__set_special_command_life_extend_implEPNS_26BattleObjectModuleAccessorEa", n_misc_nop },
    // (GUARD_DAMAGE's main asks it on a long shield stun: unbound, the main faulted every frame and the guard stood still for good, smfuzz --cross;
    // the buffered command keeps its own life: divergence ult.input.command-life-extend)
    { "_ZN3app8lua_bind43ControlModule__set_command_life_extend_implEPNS_26BattleObjectModuleAccessorEh", n_misc_nop },
    // (the parry's gold eyes, the same main: presentation only)
    { "_ZN3app8lua_bind33ModelModule__enable_gold_eye_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind34ModelModule__disable_gold_eye_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind48ColorBlendModule__set_last_attack_direction_implEPNS_26BattleObjectModuleAccessorERKN3phx8Vector3fE", n_misc_nop },
    { "_ZN3app11FighterUtil18get_just_shield_seEi", n_just_shield_se },
    { "_ZN3app8lua_bind57ControlModule__set_special_command_life_count_extend_implEPNS_26BattleObjectModuleAccessorEh", n_misc_nop },
    { "_ZN3app8lua_bind47DamageModule__set_no_reaction_damage_power_implEPNS_26BattleObjectModuleAccessorEf", n_no_reaction_damage_power },
    { "_ZN3app8lua_bind44DamageModule__set_no_reaction_no_effect_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },
    { "_ZN3app8lua_bind38HitModule__set_defense_mul_status_implEPNS_26BattleObjectModuleAccessorEf", n_defense_mul_status },
    { "_ZN3app8lua_bind37DamageModule__set_damage_mul_2nd_implEPNS_26BattleObjectModuleAccessorEf", n_dmg_mul_2nd },
    { "_ZN3app8lua_bind28AttackModule__set_power_implEPNS_26BattleObjectModuleAccessorEifb", n_atk_set_power },
    { "_ZN3app8lua_bind29AttackModule__set_vector_implEPNS_26BattleObjectModuleAccessorEiib", n_atk_set_vector },
    { "_ZN3app8lua_bind28AttackModule__get_power_implEPNS_26BattleObjectModuleAccessorEibfb", n_atk_get_power },
    { "_ZN3app8lua_bind35AttackModule__set_reaction_mul_implEPNS_26BattleObjectModuleAccessorEf", n_misc_nop },
    { "_ZN3app8lua_bind28AttackModule__part_size_implEPNS_26BattleObjectModuleAccessorE", n_atk_part_size },
    { "_ZN3app8lua_bind40StatusModule__change_status_request_implEPNS_26BattleObjectModuleAccessorEib", n_s_change_status_request },
    { "_ZN3app8lua_bind28MotionModule__set_frame_implEPNS_26BattleObjectModuleAccessorEfb", n_m_set_frame },
    { "_ZN3app8lua_bind36MotionModule__set_frame_partial_implEPNS_26BattleObjectModuleAccessorEifb", n_m_set_frame_partial },
    { "_ZN3app8lua_bind45LinkModule__set_model_constraint_pos_ort_implEPNS_26BattleObjectModuleAccessorEiN3phx6Hash40ES4_jb", n_misc_nop },   // (the cart places him: ult_pickel_obj.c)
    { "_ZN3app8lua_bind30LinkModule__set_attribute_implEPNS_26BattleObjectModuleAccessorEiNS_13LinkAttributeEb", n_misc_nop },
    { "_ZN3app8lua_bind30LinkModule__get_parent_id_implEPNS_26BattleObjectModuleAccessorEib", n_link_parent_id },
    { "_ZN3app8lua_bind37LinkModule__get_parent_object_id_implEPNS_26BattleObjectModuleAccessorEi", n_link_parent_id },   // (the same id: Kazuya's DEMON_DIVED victim reads its holder)
    { "_ZN3app24FighterSpecializer_Demon44is_enable_motion_camera_ray_check_special_lwERNS_26BattleObjectModuleAccessorE", n_zero },   // (the camera ray of the dive's motion: presentation)
    { "_ZN3app8lua_bind30LinkModule__get_parent_lr_implEPNS_26BattleObjectModuleAccessorEi", n_link_parent_lr },
    { "_ZN3app8lua_bind31LinkModule__get_parent_pos_implEPNS_26BattleObjectModuleAccessorEi", n_link_parent_pos },
    { "_ZN3app8lua_bind55LinkModule__get_parent_model_joint_global_position_implEPNS_26BattleObjectModuleAccessorEiN3phx6Hash40Eb", n_link_parent_joint_pos },
    { "_ZN3app8lua_bind33LinkModule__get_parent_scale_implEPNS_26BattleObjectModuleAccessorEi", n_link_parent_scale },
    { "_ZN3app8lua_bind24LinkModule__is_link_implEPNS_26BattleObjectModuleAccessorEi", n_link_is_link },
    { "_ZN3app15sv_fighter_util38get_default_fighter_param_ground_brakeEP9lua_State", n_sv_default_ground_brake },
    { "_ZN3app15sv_fighter_util37get_default_fighter_param_air_brake_xEP9lua_State", n_sv_default_air_brake_x },
    { "_ZN3app14KineticUtility16get_jump_speed_yEff", n_ku_jump_speed_y },
    { "_ZN3app7sv_math8vec2_rotEfff", n_sv_vec2_rot },
    { "_ZN3app16sv_module_access5slopeEP9lua_State", n_sv_module_ptr },
    { "_ZN3app16sv_module_access6searchEP9lua_State", n_sv_module_ptr },
    { "_ZN3app9sv_system13battle_objectEP9lua_State", n_sv_system_battle_object },
    { "_ZN3app15sv_fighter_util40get_default_fighter_param_walk_speed_maxEP9lua_State", n_sv_default_walk_speed_max },
    { "_ZN3app17sv_kinetic_energy15set_accel_x_addEP9lua_State", n_sv_ke_set_accel_x_add },
    { "_ZN3app8lua_bind32AttackModule__is_infliction_implEPNS_26BattleObjectModuleAccessorEj", n_atk_is_infliction_kind },
    // AttackModule::is_attack_occur(boma): an attack of the fighter connected (PK Thunder 2's ATTACK loop slows the flight by a param on it); not modelled, no recording of the hit:
    // false (divergence ult.lucas.thunder2-occur)
    { "_ZN3app8lua_bind34AttackModule__is_attack_occur_implEPNS_26BattleObjectModuleAccessorE", n_zero },
    { "_ZN3app8lua_bind39StatusModule__is_situation_changed_implEPNS_26BattleObjectModuleAccessorE", n_s_is_situation_changed },
    { "_ZN3app8lua_bind24TeamModule__team_no_implEPNS_26BattleObjectModuleAccessorE", n_team_no },
    { "__cxa_guard_acquire", n_cxa_guard_acquire }, { "__cxa_guard_release", n_cxa_guard_release },
    { "_ZN3app19sv_global_parameter15melee_rule_modeEv", n_zero },
    { "_ZN3app8lua_bind23PostureModule__rot_implEPNS_26BattleObjectModuleAccessorEi", n_p_rot },
    { "_ZN3app8lua_bind28PostureModule__init_rot_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind36GroundModule__is_passable_check_implEPNS_26BattleObjectModuleAccessorE", n_zero },
    { "_ZN3app8lua_bind34GroundModule__is_attach_cliff_implEPNS_26BattleObjectModuleAccessorE", n_zero },
    { "_ZN3app8lua_bind28GroundModule__is_attach_implEPNS_26BattleObjectModuleAccessorE", n_g_is_attach },
    { "_ZN3app8lua_bind43GroundModule__get_touch_wall_cliff_pos_implEPNS_26BattleObjectModuleAccessorEjRN3phx8Vector2fE", n_g_touch_wall_cliff_pos },
    { "_ZN3app8lua_bind44GroundModule__can_entry_cliff_hang_data_implEPNS_26BattleObjectModuleAccessorEjNS_20GroundCliffCheckKindE", n_zero },
    { "_ZN3app8lua_bind34GroundModule__can_entry_cliff_implEPNS_26BattleObjectModuleAccessorE", n_g_can_entry_cliff },
    { "_ZN3app8lua_bind39GroundModule__can_entry_cliff_same_implEPNS_26BattleObjectModuleAccessorERN3phx8Vector2fE", n_g_can_entry_cliff_same },
    { "_ZN3app8lua_bind36GroundModule__hang_cliff_pos_3f_implEPNS_26BattleObjectModuleAccessorE", n_g_hang_cliff_pos_3f },
    { "_ZN3app8lua_bind32GroundModule__reentry_cliff_implEPNS_26BattleObjectModuleAccessorE", n_g_entry_cliff },   // (CliffWait out of the tether's rewind takes the ledge again; unbound, its set-up faulted, the ledge options never opened and the fighter hung there for good)
    { "_ZN3app8lua_bind38ArticleModule__add_motion_partial_implEPNS_26BattleObjectModuleAccessorEiiN3phx6Hash40Effbbfbbb", n_misc_nop },   // (a motion layer on an article: Zero Suit Samus's whip in AIR_LASSO, which is not made; unbound, her air grab's main faulted every frame)
    { "_ZN3app8lua_bind41GroundModule__set_keep_distant_cliff_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },   // (keeps the ledge found far off: the tether's reach; the stand-in keeps it anyway)
    { "_ZN3app8lua_bind36CameraModule__set_being_carried_implEPNS_26BattleObjectModuleAccessorEi", n_misc_nop },   // (presentation: the camera follows the carrier, ult.dk.cargo)
    { "_ZN3app8lua_bind37CameraModule__exit_being_carried_implEPNS_26BattleObjectModuleAccessorEi", n_misc_nop },
    { "_ZN3app8lua_bind42LinkModule__get_model_constraint_flag_implEPNS_26BattleObjectModuleAccessorE", n_zero },   // (the constraint is the engine's: the flags a status ORs in are not kept; Donkey Kong's cargo, ult.dk.cargo)
    { "_ZN3app25FighterSpecializer_Donkey16apply_lift_paramERNS_21FighterModuleAccessorEb", n_donkey_apply_lift_param },
    { "_ZN3app26FighterSpecializer_Rockman14set_leafshieldERNS_26BattleObjectModuleAccessorEb", n_rockman_set_leafshield },
    { "_ZN3app26FighterSpecializer_Gaogaen13generate_ropeERNS_21FighterModuleAccessorE", n_gaogaen_generate_rope },
    { "_ZN3app8lua_bind32HitModule__get_total_status_implEPNS_26BattleObjectModuleAccessorEi", n_zero },   // (HIT_STATUS_NORMAL: SPECIAL_S_FAILURE's init costs the holder special_s_fail_damage, then shifts to its loop; wave 36b, claim ult.gaogaen.rope-failure)
    { "_ZN3app8lua_bind30CaptureModule__is_capture_implEPNS_26BattleObjectModuleAccessorE", n_gaogaen_is_capture },
    { "_ZN3app8lua_bind46LinkModule__get_parent_battle_object_kind_implEPNS_26BattleObjectModuleAccessorEi", n_link_parent_bo_kind },   // (Alolan Whip's rope article: the probe lists no item for it, sp_gaogaen_side_hit; 51f, claim ult.gaogaen.whip-flow)
    { "_ZN3app8lua_bind36LinkModule__is_model_constraint_implEPNS_26BattleObjectModuleAccessorE", n_zero },   // (the constraint is the engine's: nana_belay_place; her exit hook's placement is ult_nana_entered 485)   // (the Belay's throw of Nana asks it in the air; no ledge is near in the recording: ult.nana.belay-flight)
    { "_ZN3app8lua_bind26LinkModule__is_linked_implEPNS_26BattleObjectModuleAccessorEi", n_link_is_linked },
    { "_ZN3app8lua_bind28SearchModule__is_search_implEPNS_26BattleObjectModuleAccessorEi", n_zero },
    { "_ZN3app8lua_bind30AttackModule__attack_data_implEPNS_26BattleObjectModuleAccessorEib", n_attackdata_get },
    { "_ZN3app8lua_bind63MotionModule__set_keep_pose_change_motion_with_update_pose_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },
    { "_ZN3app8lua_bind51KineticEnergyNormal__on_consider_ground_normal_implEPNS_19KineticEnergyNormalE", n_misc_nop },
    { "_ZN3app8lua_bind50FighterKineticEnergyMotion__set_speed_mul_2nd_implEPNS_26FighterKineticEnergyMotionERKN3phx8Vector2fE", n_fkm_set_speed_mul_2nd },
    { "_ZN3app8lua_bind47GroundModule__set_rhombus_modify_air_lasso_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },
    { "_ZN3app8lua_bind46MotionAnimcmdModule__flush_current_motion_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind37SoundModule__set_se_pitch_status_implEPNS_26BattleObjectModuleAccessorEf", n_misc_nop },
    { "_ZN3app8lua_bind34SoundModule__set_play_inhivit_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Ej", n_misc_nop },
    { "_ZN3app8lua_bind37GroundModule__set_shape_safe_pos_implEPNS_26BattleObjectModuleAccessorERKN3phx8Vector2fE", n_misc_nop },
    { "_ZN3app8lua_bind36ShieldModule__set_hit_stop_slow_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },
    { "_ZN3app8lua_bind36GroundModule__set_attach_ground_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },
    { "_ZN3app8lua_bind36AttackModule__set_power_mul_5th_implEPNS_26BattleObjectModuleAccessorEf", n_misc_nop },
    { "_ZN3app8lua_bind33WorkModule__set_customize_no_implEPNS_26BattleObjectModuleAccessorEii", n_w_set_customize_no },
    { "_ZN3app8lua_bind34DamageModule__set_damage_lock_implEPNS_26BattleObjectModuleAccessorEb", n_misc_nop },
    { "_ZN3app8lua_bind27EffectModule__set_rate_implEPNS_26BattleObjectModuleAccessorEjf", n_misc_nop },
    { "_ZN3app8lua_bind32EffectModule__set_rate_last_implEPNS_26BattleObjectModuleAccessorEf", n_misc_nop },   // (Inkling's ink charge status: the last effect's rate)
    { "_ZN3app8lua_bind27EffectModule__end_kind_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Ei", n_misc_nop },
    { "_ZN3app8lua_bind31PhysicsModule__stop_charge_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind31GroundModule__update_force_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind28ArticleModule__set_flag_implEPNS_26BattleObjectModuleAccessorEibi", n_art_set_flag },
    { "_ZN3app8lua_bind26VisibilityModule__set_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40ES4_", n_vis_set_int64 },
    { "_ZN3app8lua_bind41VisibilityModule__set_status_default_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40ES4_", n_vis_set_status_default },
    { "_ZN3app17sv_kinetic_energy7suspendEP9lua_State", n_misc_nop },
    { "_ZN3app17sv_kinetic_energy6resumeEP9lua_State", n_misc_nop },   // (suspend's pair, a no-op as it is; unbound, Yoshi's SPECIAL_S_END main (484) faulted every tick and he stood at its last frame: fuzz, frozen yoshi 484)
    { "_ZN3app17sv_kinetic_energy9set_angleEP9lua_State", n_misc_nop },
    { "_ZN3app17sv_kinetic_energy17set_speed_mul_2ndEP9lua_State", n_sv_ke_set_speed_mul_2nd },
    { "_ZN3app8lua_bind34KineticModule__suspend_energy_implEPNS_26BattleObjectModuleAccessorEi", n_k_suspend_energy },
    { "_ZN3app8lua_bind33KineticModule__resume_energy_implEPNS_26BattleObjectModuleAccessorEi", n_k_resume_energy },
    { "_ZN3app8lua_bind37KineticModule__unable_energy_all_implEPNS_26BattleObjectModuleAccessorE", n_k_unable_all },
    { "_ZN3app8lua_bind36KineticModule__clear_speed_attr_implEPNS_26BattleObjectModuleAccessorEi", n_k_clear_speed_attr },
    { "_ZN3app8lua_bind49EffectModule__set_disable_render_offset_last_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind41KineticEnergyNormal__set_limit_speed_implEPNS_19KineticEnergyNormalERKN3phx8Vector2fE", n_ken_set_limit },
    { "_ZN3app8lua_bind39MotionModule__joint_local_rotation_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40ERNS3_8Vector3fE", n_misc_nop },
    { "_ZN3app8lua_bind37GroundModule__set_rhombus_modify_implEPNS_26BattleObjectModuleAccessorEi", n_misc_nop },
    { "_ZN3app8lua_bind36GroundModule__clear_cliff_point_implEPNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app8lua_bind32AttackData__store_l2c_table_implEPKNS_10AttackDataE", n_attackdata_store },
    { "_ZN3app8lua_bind30GroundModule__correct_pos_implEPNS_26BattleObjectModuleAccessorE", n_g_correct_pos },
    { "_ZN3app8lua_bind28ArticleModule__set_rate_implEPNS_26BattleObjectModuleAccessorEif", n_art_set_rate },
    { "_ZN3app8lua_bind27AreaModule__reset_area_implEPNS_26BattleObjectModuleAccessorEi", n_misc_nop },
    { "_ZN3app30FighterSpecializer_PFushigisou17update_vine_angleERNS_21FighterModuleAccessorE", n_misc_nop },
    { "_ZN3app27FighterSpecializer_Gekkouga42set_special_s_transition_term_forbid_groupERNS_21FighterModuleAccessorEb", n_misc_nop },
    { "_ZN3app26FighterSpecializer_Lucario21save_aura_ball_statusERNS_26BattleObjectModuleAccessorEbi", n_misc_nop },
    { "_ZN3app25FighterSpecializer_Reflet15change_hud_kindERNS_7FighterEi", n_misc_nop },
    { "_ZN3app25FighterSpecializer_Reflet15change_grimoireERNS_21FighterModuleAccessorEi", n_misc_nop },
    { "_ZN3app25FighterSpecializer_Pikmin24update_hold_pikmin_paramERNS_21FighterModuleAccessorE", n_pikmin_update_hold },
    { "_ZN3app25FighterSpecializer_Pikmin11hold_pikminERNS_21FighterModuleAccessorEi", n_pikmin_hold },
    { "_ZN3app25FighterSpecializer_Pikmin28sort_pikmin_no_change_statusERNS_21FighterModuleAccessorE", n_pikmin_sort },   // (the up and down smashes' Pikmin stay in the queue, ult.pikmin.smash-open)
    { "_ZN3app25FighterSpecializer_Pikmin17reduce_pikmin_allERNS_21FighterModuleAccessorE", n_pikmin_reduce },
    { "_ZN3app25FighterSpecializer_Pikmin18liberty_pikmin_allERNS_21FighterModuleAccessorE", n_pikmin_liberty },
    { "_ZN3app25FighterSpecializer_Mewtwo22save_shadowball_statusERNS_21FighterModuleAccessorEbi", n_misc_nop },
    { "_ZN3app24FighterSpecializer_Trail12change_magicERNS_7FighterE", n_trail_change_magic },
    { "_ZN3app24FighterSpecializer_Purin32special_n_clear_copy_attack_dataERNS_26BattleObjectModuleAccessorE", n_misc_nop },
    { "_ZN3app24FighterSpecializer_Dolly19check_special_air_bERNS_26BattleObjectModuleAccessorEf", n_dolly_check_air_b },   // (Terry's air side special asks whether a fighter stands inside special_air_b_dead_range_x of the side it is leaving: 0 sends the Burn Knuckle back, sp_dolly_air 547 .. 557; the range test is not modelled, claim ult.dolly.air-b-check)
    { "_ZN3app24FighterSpecializer_Dolly23update_opponent_lr_1on1ERNS_26BattleObjectModuleAccessorEi", ult_n_opponent_lr_1on1 },
    { "_ZN3app24FighterSpecializer_Demon23update_opponent_lr_1on1ERNS_26BattleObjectModuleAccessorEi", ult_n_opponent_lr_1on1 },
    { "_ZN3app23FighterSpecializer_Jack27check_doyle_summon_dispatchERNS_26BattleObjectModuleAccessorEbb", ult_n_jack_summon_dispatch },
    { "_ZN3app19sv_fighter_audience20notify_event_msc_cmdEP9lua_State", n_misc_nop },
    { "_ZN3app27FighterSpecializer_Murabito22check_special_lw_plantERNS_21FighterModuleAccessorEN3phx8Vector2fEf", n_one },   // (Timber's plant check: the floor takes a sapling; sp_murabito_ground 633: the status stays in the plant, not the failure; claim ult.murabito.plant)
    { "_ZN3app25FighterSpecializer_Pickel41check_material_special_s_generate_trolleyERKNS_26BattleObjectModuleAccessorE", n_pk_can_ride },
    { "_ZN3app25FighterSpecializer_Pickel39check_material_special_lw_generate_bombERKNS_26BattleObjectModuleAccessorE", n_pk_can_tnt },
    { "_ZN3app25FighterSpecializer_Pickel13is_find_tableERNS_26BattleObjectModuleAccessorE", n_pk_find_table },
    { "_ZN3app25FighterSpecializer_Pacman23check_have_fruit_targetERNS_21FighterModuleAccessorE", n_zero },
    { "_ZN3app25FighterSpecializer_Packun37is_special_n_spikeball_changed_statusERNS_7FighterE", n_packun_ball_alive },
    { "_ZN3app24FighterSpecializer_Snake21is_constraint_articleERNS_7FighterEiNS_22ArticleOperationTargetE", n_zero },
    { "_ZN3app26FighterSpecializer_Inkling15get_ink_work_idEj", n_inkling_ink_work_id },
    { "_ZN3app15sv_fighter_util18get_gravity_radianEP9lua_State", n_sv_gravity_radian },
    { "_ZN3app7sv_math11vec3_lengthEfff", n_sv_vec3_length },
    { "_ZN3app7sv_math13vec3_distanceEffffff", n_sv_vec3_distance },
    { "_ZN3app7sv_math12vec2_is_zeroEff", n_sv_vec2_is_zero },
    { "_ZN3app7sv_math13vec2_distanceEffff", n_sv_vec2_distance },
    { "_ZN3app8lua_bind40GroundModule__get_distance_to_floor_implEPNS_26BattleObjectModuleAccessorERKN3phx8Vector3fEfb", n_g_distance_to_floor },
    { "_ZN3app13GroundUtility15check_dead_areaERKN3phx8Vector3fE", n_gu_check_dead_area },
    { "_ZN3app8lua_bind36GroundModule__is_still_on_floor_implEPNS_26BattleObjectModuleAccessorEfb", n_g_is_still_on_floor },
    { "_ZN3app17sv_kinetic_energy11get_accel_yEP9lua_State", n_sv_ke_get_accel_y },
    { "_ZN3app24FighterSpecializer_Peach28special_lw_check_num_of_itemERNS_21FighterModuleAccessorE", n_peach_lw_items },   // (a pull puts a Vegetable in the hand: ult_ft_peach_art_pull.inc)
    { "_ZN3app29FighterSpecializer_Metaknight27set_special_n_ground_effectERNS_7FighterE", n_misc_nop },   // (an effect)
    { "_ZN3app8lua_bind32TeamModule__set_team_second_implEPNS_26BattleObjectModuleAccessorEi", n_misc_nop },
    { "_ZN3app8lua_bind36TeamModule__set_hit_team_second_implEPNS_26BattleObjectModuleAccessorEi", n_misc_nop },
    { "_ZN3app8lua_bind35LinkModule__send_event_parents_implEPNS_26BattleObjectModuleAccessorEiN3phx6Hash40E", n_misc_nop },
    { "_ZN3app8lua_bind41HitModule__set_total_status_disguise_implEPNS_26BattleObjectModuleAccessorENS_9HitStatusEi", n_misc_nop },   // (Buddy's Beakbomb super armor: the disguise shows the body invincible while it still takes hits; not modelled)
    { "_ZN3app8lua_bind53FighterAreaModuleImpl__enable_fix_jostle_area_xy_implEPNS_26BattleObjectModuleAccessorEffff", n_fix_jostle_xy },
    { "_ZN3app8lua_bind51FighterAreaModuleImpl__disable_fix_jostle_area_implEPNS_26BattleObjectModuleAccessorE", n_release_jostle },
    { "_ZN3app8lua_bind50FighterAreaModuleImpl__enable_fix_jostle_area_implEPNS_26BattleObjectModuleAccessorEff", n_fix_jostle },   // (Inkling's Roller: the jostle area that follows the roller is not modelled)
    { "_ZN3app8lua_bind43GroundModule__ray_check_hit_pos_normal_implEPNS_26BattleObjectModuleAccessorERKN3phx8Vector2fES6_RS4_S7_b", n_zero },
    { "_ZN3app8lua_bind37FighterManager__one_on_one_ratio_implEPNS_14FighterManagerE", n_fm_one_on_one_ratio },
    { "_ZN3app8lua_bind32MotionModule__frame_partial_implEPNS_26BattleObjectModuleAccessorEi", n_m_frame_partial },
    { "_ZN3app8lua_bind36MotionModule__end_frame_partial_implEPNS_26BattleObjectModuleAccessorEi", n_m_end_frame_partial },
    { "_ZN3app8lua_bind31MotionModule__rate_partial_implEPNS_26BattleObjectModuleAccessorEi", n_m_rate_partial },
    { "_ZN3app7sv_math18vec2_length_squareEff", n_sv_vec2_length_square },
    { "_ZN3app7sv_math8vec2_dotEffff", n_sv_vec2_dot },
    { "_ZN3app17sv_kinetic_energy9is_enableEP9lua_State", n_sv_ke_is_enable },
    { "_ZN3app17sv_kinetic_energy9get_brakeEP9lua_State", n_sv_ke_get_brake },
    { "_ZN3app8lua_bind30MotionModule__set_reverse_implEPNS_26BattleObjectModuleAccessorEb", n_m_set_reverse },
    { "_ZN3app8lua_bind39DamageModule__set_reaction_mul_2nd_implEPNS_26BattleObjectModuleAccessorEf", n_dm_set_reaction_mul_2nd },
    { "_ZN3app8lua_bind32EffectModule__remove_common_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40E", n_misc_nop },
    { "_ZN3app8lua_bind42VisibilityModule__set_visibility_mode_implEPNS_26BattleObjectModuleAccessorENS_14VisibilityModeE", n_misc_nop },   // (presentation)
    { "_ZN3app8lua_bind35ModelModule__joint_global_axis_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Eib", n_mdl_joint_axis },
    { "_ZN3app8lua_bind43GroundModule__ray_check_hit_pos_target_implEPNS_26BattleObjectModuleAccessorERKN3phx8Vector2fES6_RS4_jb", n_zero },   // (Byleth's whip: the ray from the held fighter to the sword's base finds no wall on the open stage; ult.master.sword-catch)
    { "_ZN3app8lua_bind23ModelModule__scale_implEPNS_26BattleObjectModuleAccessorE", n_p_scale },   // (the model's scale: the fighter's posture scale (Byleth's whip hang pose, ult.master.sword-catch))
    { "_ZN3app8lua_bind43LinkModule__set_model_constraint_joint_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40E", n_misc_nop },   // (OVERTAKE's constraint: the thrown fighter stays where it is, ult.master.sword-catch)
    { "_ZN3app8lua_bind50LinkModule__set_model_constraint_target_joint_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40E", n_misc_nop },
    // PB-FZ-C: the natives whose absence froze a status (claim ult.lua.fuzz-natives)
    { "_ZN3app8lua_bind36ControlModule__get_stick_prev_y_implEPNS_26BattleObjectModuleAccessorE", n_c_stick_prev_y },
    { "_ZN3app8lua_bind40ControlModule__get_flick_no_reset_y_implEPNS_26BattleObjectModuleAccessorE", n_c_flick_no_reset_y },
    { "_ZN3app7sv_math7is_zeroEf", n_sv_is_zero },
    { "_ZN3app11FighterUtil19set_turn_squat_autoERNS_26BattleObjectModuleAccessorE", n_turn_auto },
    { "_ZN3app24FighterSpecializer_Trail18set_turn_special_sERNS_26BattleObjectModuleAccessorE", n_turn_auto },
    { "_ZN3app23FighterSpecializer_Popo18start_partner_turnERNS_7FighterE", n_popo_start_partner_turn },
    { "_ZN3app23FighterSpecializer_Popo28get_main_fighter_status_kindERNS_7FighterE", n_popo_main_status },
    { "_ZN3app23FighterSpecializer_Popo29init_lr_special_hi_cliff_compERNS_26BattleObjectModuleAccessorE", n_popo_init_lr_cliff_comp },
    { "_ZN3app23FighterSpecializer_Popo23change_item_have_motionERNS_7FighterE", n_fz_nop },
    { "_ZN3app11FighterUtil25get_air_ground_touch_infoERNS_26BattleObjectModuleAccessorERN3phx8Vector2fES5_", n_fu_air_ground_touch_info },
    { "_ZN3app29FighterSpecializer_Metaknight21check_edge_special_lwERNS_21FighterModuleAccessorE", n_fz_nop },
    { "_ZN3app25FighterSpecializer_Ridley30request_special_hi_wall_effectERNS_21FighterModuleAccessorE", n_fz_nop },
    { "_ZN3app26FighterSpecializer_Inkling8lack_inkERNS_7FighterE", n_fz_nop },
    { "_ZN3app8lua_bind27EffectModule__kill_all_implEPNS_26BattleObjectModuleAccessorEjbb", n_fz_nop },
    { "_ZN3app8lua_bind37EffectModule__set_offset_to_next_implEPNS_26BattleObjectModuleAccessorEi", n_fz_nop },
    { "_ZN3app8lua_bind41EffectModule__remove_all_after_image_implEPNS_26BattleObjectModuleAccessorEjj", n_fz_nop },
    { "_ZN3app13sv_debug_draw14set_draw_colorEffff", n_fz_nop },
    { "_ZN3app8lua_bind40VisibilityModule__set_default_int64_implEPNS_26BattleObjectModuleAccessorEl", n_vis_set_default },
    { "_ZN3app8lua_bind49VisibilityModule__set_material_anim_priority_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Eb", n_fz_nop },
    { "_ZN3app8lua_bind54MotionAnimcmdModule__exec_motion_lines_initialize_implEPNS_26BattleObjectModuleAccessorEfb", n_fz_nop },   // (the script's lines up to a frame run at once: the sim's script clock catches up itself)
    { "_ZN3app8lua_bind34ArticleModule__add_motion_2nd_implEPNS_26BattleObjectModuleAccessorEiN3phx6Hash40Effbf", n_fz_nop },
    { "_ZN3app8lua_bind30ArticleModule__set_weight_implEPNS_26BattleObjectModuleAccessorEifb", n_fz_nop },
    { "_ZN3app24FighterSpecializer_Brave15alloc_log_groupERNS_26BattleObjectModuleAccessorEi", n_fz_nop },
    { "_ZN3app25FighterSpecializer_Reflet24exit_special_n_tron_holdERNS_21FighterModuleAccessorE", n_reflet_tron_exit },
    { "_ZN3app24FighterSpecializer_Demon15sub_rage_systemERNS_7FighterEb", n_demon_rage_whiff },
    { "_ZN3app8lua_bind48KineticEnergy__off_consider_ground_friction_implEPNS_13KineticEnergyE", n_fz_nop },
    { "_ZN3app8lua_bind25GroundModule__detach_implEPNS_26BattleObjectModuleAccessorEi", n_fz_nop },
    { "_ZN3app8lua_bind30GroundModule__test_ground_implEPNS_26BattleObjectModuleAccessorE", n_fz_nop },
    { "_ZN3app8lua_bind42LinkModule__off_model_constraint_flag_implEPNS_26BattleObjectModuleAccessorEj", n_fz_nop },
    { "_ZN3app8lua_bind31ComboModule__clear_setting_implEPNS_26BattleObjectModuleAccessorE", n_fz_nop },
    { "_ZN3app8lua_bind32BattleObjectSlow__is_adjust_implEPNS_16BattleObjectSlowE", n_fz_zero },
    { "_ZN3app11FighterUtil33is_exist_past_log_for_back_shieldEjRKNS_26BattleObjectModuleAccessorE", n_fz_zero },
    { "_ZN3app8lua_bind32FighterInformation__gravity_implEPNS_18FighterInformationE", n_fi_gravity },
    { "_ZN3app17sv_kinetic_energy9mul_accelEP9lua_State", n_sv_ke_mul_accel },
    { "_ZN3app11FighterUtil16start_catch_stopERNS_26BattleObjectModuleAccessorEif", n_fu_start_catch_stop },
    { "_ZN3app24FighterSpecializer_Luigi14delete_plungerERNS_7FighterEb", n_luigi_delete_plunger },
    { "_ZN3app25FighterSpecializer_Packun33get_special_n_spikeball_speed_mulERNS_7FighterE", n_packun_ball_speed_mul },
    { "_ZN3app25FighterSpecializer_Packun30update_special_n_spikeball_posERNS_7FighterE", n_packun_ball_pos },
    { "_ZN3app23FighterSpecializer_Popo22reset_item_have_motionERNS_7FighterE", n_fz_nop },
    { "_ZN3app8lua_bind33ArticleModule__set_frame_2nd_implEPNS_26BattleObjectModuleAccessorEifb", n_fz_nop },
    { "_ZN3app13sv_debug_draw11draw_circleERKN3phx8Vector2fEfi", n_fz_nop },
    { "_ZN3app8lua_bind49BattleObjectWorld__gravity_speed_coefficient_implEPNS_17BattleObjectWorldE", n_fi_gravity },
    { "_ZN3app8lua_bind40GroundModule__get_correct_pos_local_implEPNS_26BattleObjectModuleAccessorE", n_g_correct_pos_local },
    { "_ZN3app8lua_bind48FighterMotionModuleImpl__add_body_type_hash_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Ei", n_fm_add_body_type_hash },
    { "_ZN3app8lua_bind34MotionModule__set_kind_offset_implEPNS_26BattleObjectModuleAccessorEi", n_fz_nop },   // (Chomp's victim: offset 0, the plain clip)
    { "_ZN3app11FighterUtil19adjust_bitten_warioERNS_26BattleObjectModuleAccessorE", n_fz_nop },
    { "_ZN3app11FighterUtil16end_butterflynetERNS_26BattleObjectModuleAccessorE", n_fz_nop },
    { "_ZN3app8lua_bind30DamageModule__is_paralyze_implEPNS_26BattleObjectModuleAccessorE", n_fz_zero },
    { "_ZN3app25FighterSpecializer_Ridley27get_special_s_ground_degreeERNS_21FighterModuleAccessorE", n_ridley_ground_degree },
    { "_ZN3app24sv_ground_collision_line8is_floorEPKNS_19GroundCollisionLineE", n_gcl_is_floor },
    { "_ZN3app8lua_bind37GroundModule__get_touch_line_raw_implEPNS_26BattleObjectModuleAccessorENS_13GroundTouchIDE", n_g_touch_line_raw },
    { "_ZN3app11FighterUtil15get_pos_on_lineERNS_26BattleObjectModuleAccessorEPKNS_19GroundCollisionLineEffRN3phx8Vector2fE", n_fu_pos_on_line },   // (DAMAGE_FLY_ROLL's init: the paralyze attribute's stop is the hand port's electric stop, over by the landing)   // (the Fishing Rod victim's exit, CAPTURE_PULLED_FISHINGROD: the net item's state, no item here)   // (main+0x6902f0: a pass over the fighter manager's entries that nudges the victim against the other fighters; the place itself is update_pos_thrown's)
    { "_ZN3app14sv_information27get_remaining_time_as_frameEv", n_fz_zero },   // (the match clock's frames left: no clock in the interpreter's view, so the Judge's late-match 9 (panel_9_up_time) never applies; divergence ult.gamewatch.judge-clock)
    { "_ZN3app8lua_bind37GroundModule__ray_check_get_line_implEPNS_26BattleObjectModuleAccessorERKN3phx8Vector2fES6_b", n_g_ray_check },   // (a line or none: Sora's Sonic Blade asks for a floor under its next place, SPECIAL_S_ATTACK; the caller tests it only)
};

const UltLuaNative *ult_lua_nat_table(size_t *n)
{
    *n = sizeof kNat / sizeof kNat[0];
    return kNat;
}

// ---- the missing-request audit (ult_audit.h) ---------------------------------------------------------------------------------------------

static bool nat_is_nop(A64Native fn)
{
    return fn == n_fu_nop || fn == n_m_nop || fn == n_misc_nop || fn == n_fu_zero || fn == n_shake_nop || fn == n_cam_nop || fn == n_zero || fn == n_capture_zero ||
           fn == n_catch_nop || fn == n_fz_nop || fn == n_fz_zero || ult_lua_wpn_is_nop(fn) || ult_lua_core_is_nop(fn);
}

// "_ZN3app8lua_bind<n>EffectModule__req_follow_implE..." -> "EffectModule::req_follow" and its family's category; false for a family not watched.
static bool nat_family(const char *mangled, char *out, size_t n, u32 *cat)
{
    static const struct { const char *mod; u32 cat; } kFam[] = {
        { "EffectModule__", UA_EFFECT }, { "SoundModule__", UA_SOUND }, { "VisibilityModule__", UA_VISUAL }, { "ModelModule__", UA_VISUAL },
        { "ColorBlendModule__", UA_VISUAL }, { "GlowModule__", UA_VISUAL }, { "ArticleModule__", UA_ARTICLE }, { "SlowModule__", UA_NATIVE },
    };
    const char *p = strstr(mangled, "lua_bind");
    if (!p) return false;
    p += 8;
    while (*p >= '0' && *p <= '9') p++;
    for (u32 i = 0; i < sizeof kFam / sizeof kFam[0]; i++) {
        size_t l = strlen(kFam[i].mod);
        if (strncmp(p, kFam[i].mod, l)) continue;
        const char *e = strstr(p, "_implE");
        size_t m = e ? (size_t)(e - p) : strlen(p);
        snprintf(out, n, "%.*s::%.*s", (int)(l - 2), p, (int)(m - l), p + l);
        *cat = kFam[i].cat;
        return true;
    }
    return false;
}

void ult_lua_audit_native(UltVm *vm)
{
    if (vm->last_stub < 0 || vm->last_stub >= vm->nstub) return;
    A64Stub *s = &vm->stub[vm->last_stub];
    if (s->aud < 0) return;
    char nm[96];
    u32 cat = 0;
    if (!nat_family(s->name, nm, sizeof nm, &cat)) {
        s->aud = -1;
        return;
    }
    s->aud = 1;
    const char *op = strstr(nm, "::") + 2;
    // a query answered with a default (is_*, get_*, ...) is left out on purpose; a request bound to a no-op is unbound
    bool query = !strncmp(op, "is_", 3) || !strncmp(op, "get_", 4) || !strncmp(op, "joint_", 6) || !strncmp(op, "virtual_joint", 13) || !strcmp(op, "scale") || !strncmp(op, "check_", 6);
    u32 cls = s->fn && !nat_is_nop(s->fn) ? UA_REALISED : query ? UA_BY_DESIGN : UA_UNBOUND;
    LuaCtx *c = CX(vm);
    const Entity *e = c ? (c->e ? c->e : c->art) : NULL;
    const char *f = "";
    u64 ctx = 0;
    if (c && e) ult_audit_who(c->w, e, false, &f, &ctx);   // (by the motion playing: its label reads better than a fighter's own status number)
    // the asset: the first argument after the accessor when it reads as a hash40 (an effect or a sound label)
    u64 h = vm->x[1] & 0xFFFFFFFFFFull;
    bool hashy = (cat == UA_EFFECT || cat == UA_SOUND) && (strstr(op, "req") || strstr(op, "play") || strstr(op, "_kind") || strstr(op, "stop_se") || strstr(op, "common")) && (h >> 32) != 0;
    ult_audit_note(cat, cls, f, ctx, nm, hashy ? h : 0, c && c->art && !c->e ? "lua:weapon" : "lua");
}
