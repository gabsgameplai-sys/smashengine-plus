// melee_ft_peach.c — Peach (ref: melee src/melee/ft/kinds/ftPeach): her double jump, which rises
// with its animation (melee_ft_jumps.c), her float and her specials.
#include "melee_kirby.h"
#include <stdio.h>
#include <string.h>

#include "melee_effect.h"
#include "melee_env.h"
#include "melee_ft_jumps.h"
#include "melee_math.h"
#include "melee_script.h"
#include "melee_sound.h"

#define X(e) melee_ext(e)
#define H(e) (&melee_ext(e)->h)
#define IN(e) (&melee_ext(e)->in)
#define LSX(e) (IN(e)->lstick[0][0])
#define LSY(e) (IN(e)->lstick[0][1])
#define FACING(e) ((f32)(e)->posture.facing)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define GRV(e) ((e)->kin.ch[KIN_SELF_GROUND].x)
#define PAD_XY ((1u << 10) | (1u << 11))
#define DA(w, e, f) ftPe_DatAttrs_##f(melee_special_attr((w), (e)))

// ftPe_MS_* (ref: ftPeach/forward.h) from ftCo_MS_Count; ftPe_SM_* from ftCo_SM_Count (295)
enum {
    PE_MS_FLOAT = MS_COUNT, PE_MS_FLOATFALLF, PE_MS_FLOATFALLB, PE_MS_FLOATATTACKAIRN, PE_MS_FLOATATTACKAIRF,
    PE_MS_FLOATATTACKAIRB, PE_MS_FLOATATTACKAIRHI, PE_MS_FLOATATTACKAIRLW, PE_MS_ATTACKS4CLUB, PE_MS_ATTACKS4PAN,
    PE_MS_ATTACKS4RACKET, PE_MS_SPECIALLW, PE_MS_SPECIALAIRLW, PE_MS_SPECIALSSTART, PE_MS_SPECIALSEND,
    PE_MS_SPECIALSJUMP, PE_MS_SPECIALAIRSSTART, PE_MS_SPECIALAIRSEND_0, PE_MS_SPECIALAIRSEND_1, PE_MS_SPECIALAIRSJUMP,
    PE_MS_SPECIALHISTART, PE_MS_SPECIALHIEND, PE_MS_SPECIALAIRHISTART, PE_MS_SPECIALAIRHIEND, PE_MS_SPECIALN,
    PE_MS_SPECIALNHIT, PE_MS_SPECIALAIRN, PE_MS_SPECIALAIRNHIT, PE_MS_ITEMPARASOLOPEN, PE_MS_ITEMPARASOLFALL,
    PE_MS_COUNT, PE_MS_SELFCOUNT = PE_MS_COUNT - MS_COUNT,
};
enum {
    PE_SM_FLOAT = 295, PE_SM_FLOATFALLF, PE_SM_FLOATFALLB, PE_SM_ATTACKS4_0, PE_SM_ATTACKS4_1, PE_SM_ATTACKS4_2,
    PE_SM_SPECIALLW, PE_SM_SPECIALSSTART, PE_SM_SPECIALSEND, PE_SM_SPECIALSJUMP, PE_SM_SPECIALAIRSSTART,
    PE_SM_SPECIALAIRSEND_0, PE_SM_SPECIALAIRSEND_1, PE_SM_SPECIALHISTART, PE_SM_SPECIALHIEND, PE_SM_SPECIALAIRHISTART,
    PE_SM_SPECIALAIRHIEND, PE_SM_SPECIALN, PE_SM_SPECIALNHIT, PE_SM_SPECIALAIRN, PE_SM_SPECIALAIRNHIT,
    PE_SM_ITEMPARASOLOPEN, PE_SM_ITEMPARASOLFALL,
};
// common submotions the float attacks play (ftCo_SM_AttackAirN..Lw) and the double jumps' (18, 19)
enum { SM_ATTACKAIRN = 68, SM_JUMPAERIALF = 18, SM_JUMPAERIALB = 19 };
// FtMoveId (ref: ft/forward.h)
enum { MOVE_SPECIALN = 18, MOVE_SPECIALS = 19, MOVE_SPECIALHI = 20, MOVE_SPECIALLW = 21, MOVE_PARASOL = 87 };

// Fighter.u.pe (ref: ftPeach/types.h ftPeach_FighterVars), in Entity.sm.inst. The items the game
// keeps pointers to (her parasol, Toad) are flags here: neither has a hitbox of its own.
typedef struct PeVars {
    u8 has_float;          // u.pe.has_float
    u8 specialairn_used;   // u.pe.specialairn_used
    u8 parasol;            // u.pe.parasol_gobj_0 != NULL: her up-B parasol is out
    s8 parasol_motion;     // that item's motion (itpeachparasol.c it_803F74F8: 0 spawned, 1 opening, 2 open)
    f32 parasol_rate;      // its animation's frames a tick (ftCommon_8007E83C: speed * length / divisor), from tick parasol_t0
    s32 parasol_t0;        // the tick it started (presentation: the model's frame is (tick - t0 + 1) * rate, up to its end)
    f32 x4;                // u.pe.x4: the float's frames left
    u8 x2221_b4;           // the parasol timer runs (x2104)
    u8 x2221_b5;           // the parasol timed out: no reopening until she lands
    u8 x2221_b6;           // the timer is still to be set this airtime
    u8 x2221_b7;           // the parasol opens without the stick (after a double jump)
    s32 x2104;             // the parasol's frames left
    s32 veg;               // u.pe.veg_gobj: the vegetable she pulled, EntityHandle + 1 (0 none)
    s32 attacks4_msid;     // u.pe.attacks4_motion_id: the last forward smash's weapon (-1 none)
} PeVars;
_Static_assert(sizeof(PeVars) <= sizeof(((Entity *)0)->sm.inst), "PeVars");
static PeVars *PV(Entity *e) { return (PeVars *)e->sm.inst; }

// The parasol item's animation frame (it_802BDD40 / it_802BDDB4: from the tick it started, at its rate)
static f32 parasol_frame(const PeVars *v, u64 tick)
{
    s32 n = (s32)(u32)tick - v->parasol_t0 + 1;
    return n < 0 ? 0.0F : (f32)n * v->parasol_rate;
}

enum { CO_MS_ITEMPARASOLOPEN = 144, CO_MS_ITEMPARASOLFALLSPECIAL = 146, CO_MS_FALLSPECIALB = 37 };

// ref: ftpeachspecialhi.c:ftPe_SpecialHi_NotActive / notUsingParasol, read by the item's anim callback
// (itpeachparasol.c:itPeachparasol_UnkMotion2_Anim): the parasol stays through the up-B, her parasol states, the common
// parasol states and FallSpecial; in LandingFallSpecial until its motion 2 (the fold, entered there from an open parasol by
// Fighter_ChangeMotionState) reaches frame 16 (it_802BDC38); any other state destroys it
static bool parasol_in_use(const Entity *e, u64 tick)
{
    const PeVars *v = (const PeVars *)e->sm.inst;
    s32 ms = e->sm.id;
    if (ms >= PE_MS_SPECIALHISTART && ms <= PE_MS_SPECIALAIRHIEND) return true;
    if (ms >= PE_MS_ITEMPARASOLOPEN && ms <= PE_MS_ITEMPARASOLFALL) return true;
    if (ms >= CO_MS_ITEMPARASOLOPEN && ms <= CO_MS_ITEMPARASOLFALLSPECIAL) return true;
    if (ms >= MS_FALLSPECIAL && ms <= CO_MS_FALLSPECIALB) return true;
    return ms == MS_LANDINGFALLSPECIAL && !(v->parasol_motion == 2 && parasol_frame(v, tick) >= 16.0F);
}

// Render side: her up-B parasol is out (PeVars.parasol) and its item motion (0 spawned, 1 opening, 2 open). The item
// isn't simulated (no hitbox), so the renderer draws its model from this.
bool melee_peach_parasol(const Entity *e, u64 tick, s32 *motion, f32 *frame)
{
    const PeVars *v = (const PeVars *)e->sm.inst;
    if (!v->parasol || !parasol_in_use(e, tick)) return false;   // (the fold's end in LandingFallSpecial: destroyed)
    *motion = v->parasol_motion;
    // the item's own animation runs at its own rate from the script command (it_802BDD40 / it_802BDDB4), then holds its last
    // frame, whatever the fighter's state does (ItemParasolFall keeps the parasol open)
    f32 len = v->parasol_motion == 1 ? 15.0F : 16.0F;
    *frame = parasol_frame(v, tick);
    if (*frame > len) *frame = len;
    return true;
}

// --- the float (ref: ftpeachfloat.c, ftpeachfloatfall.c, ftpeachfloatattack.c) --------------------------

static void float_enter(World *w, Entity *e, bool start_timer);

// ref: ftpeachfloat.c:ftPe_Float_CheckContinueInput (jump held; tap jump off: X / Y only)
static bool float_continue_input(const World *w, Entity *e)
{
    return (LSY(e) >= CD(w, tap_jump_threshold) && melee_tap_jump(w, e)) || (IN(e)->held[0] & PAD_XY);
}

// ref: ftpeachfloat.c:ftPe_8011BA54 (which 0) / ftPe_8011BAD8 (which 1)
static bool float_gate(World *w, Entity *e, s32 which)
{
    if (!PV(e)->has_float) return false;
    if (which == 0) {
        if (!(LSY(e) <= -CD(w, x88) && (IN(e)->held[0] & PAD_XY))) return false;
    } else {
        if (!(SELF(e).y <= 0.0F && float_continue_input(w, e))) return false;
    }
    float_enter(w, e, true);
    return true;
}

// ref: ftpeachfloat.c:ftPe_8011BB6C
static void float_enter(World *w, Entity *e, bool start_timer)
{
    melee_change_motion(w, e, PE_MS_FLOAT, MF_NONE, 0.0F, 1.0F, 0.0F);
    PV(e)->has_float = 0;
    if (start_timer) PV(e)->x4 = DA(w, e, xC);
    SELF(e).y = 0.0F;
}

// ref: ftpeachfloatfall.c:ftPe_UpdateFloatDir. The FloatFall animations start where the double
// jump's end (ftPe_Init_OnLoad sets floatfallf/b_anim_start to JumpAerialF/B's lengths).
static void float_fall_enter(World *w, Entity *e)
{
    const MeleeChar *c = melee_char(w, e);
    bool fwd = LSX(e) * FACING(e) > -CD(w, x78);
    f32 start = melee_action_length(w, c, fwd ? SM_JUMPAERIALF : SM_JUMPAERIALB);
    melee_change_motion(w, e, fwd ? PE_MS_FLOATFALLF : PE_MS_FLOATFALLB, MF_KEEP_GFX,
                        start - DA(w, e, floatfall_anim_start_offset), 1.0F, 0.0F);
}

// ref: ftPe_Float_Anim
static void float_anim(World *w, Entity *e)
{
    PeVars *v = PV(e);
    if (v->x4 > 0.0F) v->x4 -= 1.0F;
    if (v->x4 <= 0.0F) float_fall_enter(w, e);
}

static bool float_attack_gate(World *w, Entity *e);

// ref: ftPe_Float_IASA
static void float_interrupt(World *w, Entity *e)
{
    if (melee_gate_special_air(w, e) || float_attack_gate(w, e)) return;
    if (!float_continue_input(w, e)) float_fall_enter(w, e);
}

// ref: ftPe_Float_Phys (no gravity: only the drift)
static void float_phys(World *w, Entity *e) { melee_drift(w, e); }

// ref: ftPe_FloatFall_Anim
static void floatfall_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_fallaerial_enter(w, e);
}

// ref: ftPe_FloatFall_Phys -> ftCo_JumpAerial_Phys_Cb (drift; the rise/fall is TransN's)
static void floatfall_phys(World *w, Entity *e)
{
    melee_drift(w, e);
    SELF(e).y = X(e)->transn_off.y;
}

// ref: ftpeachfloatattack.c:ftPe_8011BE80 / ftPe_8011BF34 (the item-held aerials belong to items)
static bool float_attack_gate(World *w, Entity *e)
{
    if (!melee_attack_air_input(w, e) || !(PV(e)->x4 > 0.0F)) return false;
    s32 msid = melee_attack_air_msid(w, e);
    MV_I(e, 0) = 0;   // mv.pe.floatattack.x0
    // ftCo_AttackAir_EnterFromMsid(msid + ftCo_MS_CaptureDamageKoopa): AttackAirN.. -> FloatAttackAirN..
    X(e)->allow_interrupt = 0;
    CMD_VAR(e, 0) = 0;
    H(e)->throw_flags = 0;
    melee_change_motion(w, e, PE_MS_FLOATATTACKAIRN + (msid - MS_ATTACKAIRN), MF_KEEP_FASTFALL, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    return true;
}

// ref: ftPe_FloatAttackAir_Anim
static void floatattack_anim(World *w, Entity *e)
{
    PeVars *v = PV(e);
    if (v->x4 > 0.0F) v->x4 -= 1.0F;
    if (H(e)->throw_flags & (1 << 3)) {   // ftCheckThrowB3
        H(e)->throw_flags &= ~(1 << 3);
        e->posture.facing = -e->posture.facing;
    }
    if (!melee_anim_remaining(e)) {
        if (MV_I(e, 0)) melee_fall_enter(w, e);
        else float_enter(w, e, false);
    }
}

// ref: ftPe_FloatAttackAir_IASA (the item throw belongs to items)
static void floatattack_interrupt(World *w, Entity *e)
{
    if (!float_continue_input(w, e)) MV_I(e, 0) = 1;
    if (X(e)->allow_interrupt && !float_attack_gate(w, e)) melee_gate_jumpaerial(w, e);
}

// ref: ftPe_FloatAttackAir_Phys
static void floatattack_phys(World *w, Entity *e)
{
    if (MV_I(e, 0)) melee_phys_air(w, e);
    else float_phys(w, e);
}

// ref: ftPe_FloatAttackAir_Coll -> ft_80082C74(ftCo_LandingAir_EnterWithLag): these states are no
// aerial of the table, so the landing is the plain one
static void floatattack_coll(World *w, Entity *e)
{
    if (melee_env_air(w, e, 0, true)) melee_attack_air_land(w, e);
}

// --- Toad (ref: ftpeachspecialn.c). Toad and his spores are items: Toad has no hitbox and is taken as a
// cosmetic item (its serial; it_802BDE18), the spores (It_Kind_Peach_ToadSpore, itpeachtoadspore.c,
// spawned by onHitAccessory4 each time the hit script raises cmd_vars[3]) are the counter's attack. ---

enum { MCB_PE_TOAD_HIT = MCB_SPECIAL,        // onUnkHit, the counter bubble's shield_hit_cb
       MCB_PE_TOAD_SPAWN = MCB_SPECIAL + 4,  // accessory4_cb: onAccessory4 (Toad comes out)
       MCB_PE_TOAD_SPORE = MCB_SPECIAL + 5 };// accessory4_cb: onHitAccessory4 (a spore)
enum { IT_PEACH_TOAD = 104, IT_PEACH_TOADSPORE = 111 };
// cmd_vars: 0 phys state, 1 anim state (1: the bubble goes up), 2 accessory4, 3 hit anim state
// ref: ftpeachspecialn.c coll_mf
#define PE_TOAD_COLL_MF (MF_GROUND_AIR_COLL | MF_KEEP_HIT_STATUS | MF_SKIP_HIT)

// Kirby with Peach's hat (ref: ftKirby/ftkirbyspecialpeach.c) runs Toad under his own motion ids (ftKb_MS_PeSpecialLw.. 449..452,
// in Peach's order), his attribute block (specialn_pe_*: Peach's x94..xA8 at +0xE4, the bubble at +0x3EC), his hand (parts[R3rdNa],
// passed to the items as the joint itself), his own item kinds (It_Kind_Kirby_PeachToad / _PeachToadSpore) and his air flag
// (u.kb.xCC: KbCopyVars.pe.air_used)
static bool kb_pe(const World *w, const Entity *e) { return melee_char(w, e)->base.kind == MELEE_FT_KIRBY; }
#define KB_MS_PESPECIALLW 449
static s32 pms(const World *w, const Entity *e, s32 ms) { return kb_pe(w, e) ? ms - PE_MS_SPECIALN + KB_MS_PESPECIALLW : ms; }
static const u8 *na_attr(const World *w, const Entity *e) { return melee_special_attr(w, e) + (kb_pe(w, e) ? 0x178 - 0x94 : 0); }
#define NA(w, e, f) ftPe_DatAttrs_##f(na_attr((w), (e)))
static u8 *air_used(const World *w, Entity *e) { return kb_pe(w, e) ? &melee_kb_copy_vars(e)->pe.air_used : &PV(e)->specialairn_used; }
static s32 toad_joint(const World *w, const Entity *e) { return kb_pe(w, e) ? KB_JOINT_R3RDNA : 109; }
enum { MCB_PE_KB_TAKE_DMG = MCB_SPECIAL + 6 };   // Kirby's take_dmg_cb / death2_cb: ftKb_Init_800EE7B8 (Toad goes)

// ref: ftpeachspecialn.c:reset (mv.pe.specialn.facing_dir and the item callbacks are Toad's)
static void toad_reset(Entity *e)
{
    CMD_VAR(e, 0) = CMD_VAR(e, 1) = CMD_VAR(e, 2) = CMD_VAR(e, 3) = 0;
    MV_I(e, 0) = e->posture.facing;
    H(e)->cb_accessory4 = MCB_PE_TOAD_SPAWN;   // onAccessory4
}

// Toad (ref: itpeachtoad.c). An item attached to part 109 like a held one (Item_AttachToParent ->
// Item_8026AB54, not her held item): no hitbox, just his model and its two animations, the first one when he
// comes out (hidden until its frame 7 and from its frame 53), the second one from the counter. He ends the
// frame Peach is out of SpecialN..SpecialAirNHit (ftPe_SpecialN_IsActive) and waits with her in hitlag.
static bool toad_leaves(World *w, const Entity *it)
{
    const Entity *o = melee_item_owner(w, it);
    return !o || o->sm.id < pms(w, o, PE_MS_SPECIALN) || o->sm.id > pms(w, o, PE_MS_SPECIALAIRNHIT);   // ftPe_SpecialN_IsActive (Kirby's: ftKb_SpecialNPe_8010C4AC)
}

// her hitlag holds his animation (onEnterHitlag -> it_8026B724; the frame the item pass advanced is undone)
static void toad_hitlag_hold(World *w, Entity *it)
{
    const Entity *o = melee_item_owner(w, it);
    MeleeItem *m = melee_item(it);
    if (o && o->kind == SM_KIND_FIGHTER && melee_cext(o)->h.in_hitlag && m->anim_frame >= m->anim_rate) m->anim_frame -= m->anim_rate;
}

// ref: itPeachtoad_UnkMotion0_Anim
static bool toad_anim0(World *w, Entity *it)
{
    MeleeItem *m = melee_item(it);
    toad_hitlag_hold(w, it);
    if (m->anim_frame == 7.0F) m->flags &= ~(u32)MIT_HIDDEN;   // it_8026BB20
    if (m->anim_frame >= 53.0F) m->flags |= MIT_HIDDEN;        // it_8026BB44
    return toad_leaves(w, it);
}

// The counter's ten frames in at once (it_802BE100: lb_8000BA0C(jobj, 10) and HSD_JObjAnimAll on the jobj): the item's
// frame (x5CC) isn't read back until the next unfrozen step, which sees them (the traces: 0 through her hitlag, then 11).
// vars[0] holds them until then; the model shows them from the start (toad_draw_frame).
enum { TOAD_SKIP = 0 };
#define TOAD_SKIP_FRAMES 10.0F

// ref: itPeachtoad_UnkMotion1_Anim
static bool toad_anim1(World *w, Entity *it)
{
    MeleeItem *m = melee_item(it);
    toad_hitlag_hold(w, it);
    const Entity *o = melee_item_owner(w, it);
    if (m->vars[TOAD_SKIP] && !(o && o->kind == SM_KIND_FIGHTER && melee_cext(o)->h.in_hitlag)) {
        m->vars[TOAD_SKIP] = 0;
        m->anim_frame += TOAD_SKIP_FRAMES;
    }
    if (m->anim_frame >= 60.0F) m->flags |= MIT_HIDDEN;
    return toad_leaves(w, it);
}

static f32 toad_draw_frame(const Entity *it)
{
    const MeleeItem *m = melee_citem(it);
    return m->anim_frame + (m->msid == 1 && m->vars[TOAD_SKIP] ? TOAD_SKIP_FRAMES : 0.0F);
}

// ref: itPeachToad_Logic91_PickedUp
static void toad_picked_up(World *w, Entity *it)
{
    melee_item_set_state(w, it, 0);     // Item_80268E5C(0, ITEM_ANIM_UPDATE)
    melee_item_anim_advance(w, it);     // Item_802694CC
    melee_item(it)->flags |= MIT_HIDDEN;   // it_8026BB44
    melee_item_owner_scale(it);         // it_80274574
}

static const MeleeItemState kToadStates[] = { { toad_anim0, NULL, NULL }, { toad_anim1, NULL, NULL } };
static const MeleeItemDef kToad = {
    .kind = IT_PEACH_TOAD, .name = "peach_toad", .states = kToadStates, .nstates = 2, .load_states = 2, .anim_frames = 1,
    .picked_up = toad_picked_up, .draw_anim = true, .draw_frame = toad_draw_frame,
};

static Entity *toad_of(World *w, const Entity *e)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *it = &w->entities[i];
        if (it->kind == SM_KIND_ARTICLE && it->game == SM_GAME_MELEE && (it->art.kind == IT_PEACH_TOAD || it->art.kind == IT_KIRBY_PEACHTOAD) &&
            melee_item_owner(w, it) == e)
            return it;
    }
    return NULL;
}

// ref: itPeachtoad: it_802BE100 (the counter: the second animation)
static void toad_item_hit(World *w, Entity *it)
{
    melee_item_set_state(w, it, 1);
    melee_item(it)->vars[TOAD_SKIP] = 1;
}

// ref: ftpeachspecialn.c:onAccessory4 -> itpeachtoad.c:it_802BDE18: Toad, once per use
static void toad_spawn(World *w, Entity *e)
{
    if (CMD_VAR(e, 2) != 0) return;
    CMD_VAR(e, 2) = 1;
    s32 j = toad_joint(w, e);
    MeleeItemSpawn sp = { kb_pe(w, e) ? IT_KIRBY_PEACHTOAD : IT_PEACH_TOAD, e, melee_joint_point(w, e, j, v3(0.0F, 0.0F, 0.0F)), FACING(e), -1, false };
    Entity *it = melee_item_spawn(w, &sp);
    if (it) melee_item_attach(w, it, e, j);   // Item_AttachToParent(FtPart_109 | Kirby's FtPart_R3rdNa)
    if (it && kb_pe(w, e)) H(e)->cb_take_dmg = MCB_PE_KB_TAKE_DMG;   // (fn_8010C288: when Toad is out)
}

// ref: itpeachtoadspore.c: a spore flies out at a random speed and angle, slows by x8 a frame and ends
// after its script (cmd var 0, frame 15) or its 60-frame life; its state script is the hitbox.
typedef struct SporeAttrs { f32 min_speed, max_speed_offset, decay, angle; } SporeAttrs;   // itPeachToadSporeAttributes
static SporeAttrs spore_attrs(const World *w, const Entity *it)
{
    const MeleeArticle *ar = melee_item_article(w, it);
    const u8 *a = ar && ar->special ? data_ptr(world_data(w, SM_GAME_MELEE), ar->special) : NULL;
    SporeAttrs r = { 0.0F, 0.0F, 1.0F, 0.0F };
    if (a) r = (SporeAttrs){ be_f32(a), be_f32(a + 4), be_f32(a + 8), be_f32(a + 0xC) };
    return r;
}

// ref: itPeachtoadspore_UnkMotion0_Anim
static bool spore_anim(World *w, Entity *it)
{
    (void)w;
    if (it->sm.script_flags[0] != 0) return true;   // xDAC_itcmd_var0
    it->art.life -= 1.0F;
    if (it->art.life <= 0.0F) {
        it->art.life = 0.0F;
        return true;
    }
    return false;
}

// ref: itPeachtoadspore_UnkMotion0_Phys
static void spore_phys(World *w, Entity *it)
{
    f32 k = spore_attrs(w, it).decay;
    it->kin.ch[KIN_SELF].x *= k;
    it->kin.ch[KIN_SELF].y *= k;
}

static bool spore_end(World *w, Entity *it) { (void)w, (void)it; return true; }   // efLib_DestroyAll, destroyed

// ref: itPeachToadSpore_Logic68_Reflected: turned round (it_80273030), its life kept
static bool spore_reflected(World *w, Entity *it)
{
    f32 life = it->art.life;
    melee_item_bounce_off_victim(w, it);
    it->art.life = life;
    return false;
}

static const MeleeItemState kSporeStates[] = { { spore_anim, spore_phys, NULL } };
static const MeleeItemDef kSpore = {
    .kind = IT_PEACH_TOADSPORE, .name = "peach_toadspore", .states = kSporeStates, .nstates = 1, .load_states = 1,
    .dmg_dealt = spore_end, .clanked = spore_end, .hit_shield = spore_end, .absorbed = spore_end,
    .reflected = spore_reflected,
    .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE,
};

// ref: ftpeachspecialn.c:doHitAccessory4 -> itpeachtoadspore.c:it_802BE214 / it_802BE2E8
static void toad_spore(World *w, Entity *e)
{
    Vec3 pos = melee_joint_point(w, e, toad_joint(w, e), v3(0.0F, 0.0F, 0.0F));   // fp->parts[FtPart_109 | Kirby's FtPart_R3rdNa]
    pos.y += 2.5F;
    pos.z = 0.0F;
    MeleeItemSpawn sp = { kb_pe(w, e) ? IT_KIRBY_PEACHTOADSPORE : IT_PEACH_TOADSPORE, e, pos, FACING(e), -1, false };
    Entity *it = melee_item_spawn(w, &sp);
    if (!it) return;
    melee_item_set_lifetime(w, it, 60.0F);   // it_80275158
    it->sm.script_flags[0] = 0;              // xDAC_itcmd_var0
    SporeAttrs a = spore_attrs(w, it);
    // HSD_Randf twice (fed per call site: rng.spore, value * 65536)
    f32 r1 = (f32)(rng_gameplay(w, entity_index(w, it), "spore", 0) & 0xFFFFu) / 65536.0F;
    f32 speed = a.min_speed + a.max_speed_offset * r1;
    f32 r2 = (f32)(rng_gameplay(w, entity_index(w, it), "spore", 0) & 0xFFFFu) / 65536.0F;
    f32 angle = 0.5F * ((f32)MELEE_PI - a.angle) + a.angle * r2;
    it->kin.ch[KIN_SELF].x = melee_item(it)->facing * (speed * melee_sinf(angle));
    it->kin.ch[KIN_SELF].y = speed * melee_cosf(angle);
    melee_item_set_state(w, it, 0);          // Item_80268E5C(0, ITEM_ANIM_UPDATE)
    melee_gfx_joint(w, it, 0x4D3, MEK_ATTACH, 0, v3(0, 0, 0), 0.0F, 0.0F, 0);   // efSync_Spawn(0x4D3, item, its jobj)
}

// ref: ftColl_8007B1B8(gobj, &da->xAC, onUnkHit) with x221B_b3 (hits from the front only)
static void toad_bubble(World *w, Entity *e)
{
    const u8 *da = melee_special_attr(w, e);
    if (kb_pe(w, e)) da += ftKb_DatAttrs_specialn_pe_absorbdesc_OFF - ftPe_DatAttrs_xAC_OFF;   // (Kirby's specialn_pe_absorbdesc)
    melee_shield_set(e, ftPe_DatAttrs_xAC_x0_bone_id(da),
                     v3(ftPe_DatAttrs_xAC_x4_offset_x(da), ftPe_DatAttrs_xAC_x4_offset_y(da), ftPe_DatAttrs_xAC_x4_offset_z(da)),
                     ftPe_DatAttrs_xAC_x10_size(da), MCB_PE_TOAD_HIT);
    H(e)->shield_flags |= MELEE_SHIELD_FRONT;
}

// ref: ftPe_SpecialN_Enter
static void special_n(World *w, Entity *e)
{
    SELF(e).y = 0.0F;
    melee_change_motion(w, e, pms(w, e, PE_MS_SPECIALN), MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    toad_reset(e);
}

// ref: ftPe_SpecialAirN_Enter
static void special_air_n(World *w, Entity *e)
{
    SELF(e).x /= NA(w, e, specialairn_vel_x_div);
    melee_change_motion(w, e, pms(w, e, PE_MS_SPECIALAIRN), MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    toad_reset(e);
}

// ref: ftpeachspecialn.c:doAnim (the bubble when the script says so; shield_unk0 = xA8)
static void toad_anim(World *w, Entity *e, bool air)
{
    if (CMD_VAR(e, 1) == 1) {
        CMD_VAR(e, 1) = 2;
        toad_bubble(w, e);
        H(e)->shield_unk0 = NA(w, e, xA8);   // (shield_unk0 and _unk1: the floor of the hitlag of a contact with Toad, the shot's too; claim melee.marth.counter-item-hitlag)
    } else if (CMD_VAR(e, 1) == 0) {
        H(e)->shield_on = 0;   // x221B_b0
    }
    if (!melee_anim_remaining(e)) {
        if (air) melee_fall_enter(w, e);
        else melee_wait_enter(w, e, 0.0F);
    }
}
static void specialn_anim(World *w, Entity *e) { toad_anim(w, e, false); }
static void specialairn_anim(World *w, Entity *e) { toad_anim(w, e, true); }

// ref: ftPe_SpecialAirN_Phys: the first air Toad since landing rises a little
static void specialairn_phys(World *w, Entity *e)
{
    if (CMD_VAR(e, 0) >= 1) {
        if (CMD_VAR(e, 0) == 1) {
            CMD_VAR(e, 0) = 2;
            if (!*air_used(w, e)) {
                *air_used(w, e) = 1;
                SELF(e).y = NA(w, e, specialairn_vel_y);
            } else {
                SELF(e).y = 0.0F;
            }
        }
        melee_fall_step(e, NA(w, e, xA0), NA(w, e, xA4));
    } else {
        melee_fall_basic(w, e);
    }
    melee_self_deaccel(e, NA(w, e, x98));
}

// ref: ftpeachspecialn.c:setupColl (the bubble is put back up after the switch)
static void toad_setup_coll(World *w, Entity *e)
{
    H(e)->cb_accessory4 = MCB_PE_TOAD_SPAWN;   // onAccessory4 (once: cmd_vars[2])
    if (kb_pe(w, e) && toad_of(w, e)) H(e)->cb_take_dmg = MCB_PE_KB_TAKE_DMG;   // (ftKb_SpecialNPe_8010C8D8: when Toad is out)
    if (CMD_VAR(e, 1) == 2) toad_bubble(w, e);
}

// ref: ftPe_SpecialN_Coll -> doColl
static void specialn_coll(World *w, Entity *e)
{
    if (melee_env_ground(w, e, MELEE_GROUND_STOP, 5)) return;
    melee_ground_to_air(w, e, pms(w, e, PE_MS_SPECIALAIRN), PE_TOAD_COLL_MF);
    if (CMD_VAR(e, 0) == 1) CMD_VAR(e, 0) = 2;
    toad_setup_coll(w, e);
}

// ref: ftPe_SpecialAirN_Coll -> doAirColl
static void specialairn_coll(World *w, Entity *e)
{
    if (!melee_env_air(w, e, 0, true)) return;
    *air_used(w, e) = 0;
    melee_air_to_ground(w, e, pms(w, e, PE_MS_SPECIALN), PE_TOAD_COLL_MF);
    toad_setup_coll(w, e);
}

// ref: ftpeachspecialn.c:onUnkHit — the counter: the hit state from frame 9
static void toad_hit(World *w, Entity *e)
{
    MV_I(e, 0) = (s32)H(e)->shield_hit_dir;   // specialn_facing_dir
    melee_change_motion(w, e, pms(w, e, e->situation == SM_GROUND ? PE_MS_SPECIALNHIT : PE_MS_SPECIALAIRNHIT), MF_NONE, 9.0F,
                        1.0F, 0.0F);
    melee_anim_step(w, e);
    Entity *t = toad_of(w, e);
    if (t) toad_item_hit(w, t);   // it_802BE100
    if (t && kb_pe(w, e)) H(e)->cb_take_dmg = MCB_PE_KB_TAKE_DMG;   // (ftKb_SpecialNGw_8010CD44)
}

// ref: ftpeachspecialn.c:doHitAnim (cmd_vars[3]: a spore at the next accessory4)
static void toadhit_anim(World *w, Entity *e, bool air)
{
    if (CMD_VAR(e, 3)) {
        CMD_VAR(e, 3) = 0;
        H(e)->cb_accessory4 = MCB_PE_TOAD_SPORE;   // onHitAccessory4
    }
    if (!melee_anim_remaining(e)) {
        if (air) melee_fall_enter(w, e);
        else melee_wait_enter(w, e, 0.0F);
    }
}
static void specialnhit_anim(World *w, Entity *e) { toadhit_anim(w, e, false); }
static void specialairnhit_anim(World *w, Entity *e) { toadhit_anim(w, e, true); }

// ref: ftPe_SpecialAirNHit_Phys
static void specialairnhit_phys(World *w, Entity *e)
{
    melee_fall_step(e, NA(w, e, xA0), NA(w, e, xA4));
    melee_self_deaccel(e, NA(w, e, x98));
}

// ref: ftPe_SpecialNHit_Coll / ftPe_SpecialAirNHit_Coll
static void specialnhit_coll(World *w, Entity *e)
{
    if (melee_env_ground(w, e, MELEE_GROUND_STOP, 5)) return;
    melee_ground_to_air(w, e, pms(w, e, PE_MS_SPECIALAIRNHIT), PE_TOAD_COLL_MF);
    if (kb_pe(w, e) && toad_of(w, e)) H(e)->cb_take_dmg = MCB_PE_KB_TAKE_DMG;   // (ftKb_SpecialNGw_8010CD44)
}
static void specialairnhit_coll(World *w, Entity *e)
{
    if (!melee_env_air(w, e, 0, true)) return;
    *air_used(w, e) = 0;
    melee_air_to_ground(w, e, pms(w, e, PE_MS_SPECIALNHIT), PE_TOAD_COLL_MF);
    if (kb_pe(w, e) && toad_of(w, e)) H(e)->cb_take_dmg = MCB_PE_KB_TAKE_DMG;   // (ftKb_SpecialNGw_8010CD44)
}

// --- Peach Bomber (ref: ftpeachspecials.c). Her hitbox in the jump is inert: touching someone
// (hurtbox_detect_cb) ends the move, and the damage is the explosion's, an item
// (It_Kind_Peach_Explode, it_802BD158: explode_spawn below). ------------------------------------------

enum { MCB_PE_BOMBER_TOUCH = MCB_SPECIAL + 1 };   // doAirEnd0, the jump's hurtbox_detect_cb
// cmd_vars: 0 a wall/ceiling stopped the start, 1 the jump's slowdown, 2 it touched someone, 3 end
// ref: ftpeachspecials.c start_mf / end_mf
#define PE_BOMBER_START_MF (MF_GROUND_AIR_COLL | MF_KEEP_HIT_STATUS)
#define PE_BOMBER_END_MF ((1u << 12) | MF_UPDATE_CMD)

// ref: ftpeachspecials.c:reset (x21EC: a quick stick flick makes it the "smash" bomber)
static void bomber_reset(World *w, Entity *e)
{
    for (int i = 0; i < 4; i++) CMD_VAR(e, i) = 0;
    SELF(e).x = 0.0F;
    X(e)->transn_off.x = 0.0F;
    MV_I(e, 0) = (s32)IN(e)->sticky_lx < DA(w, e, x30);   // active_sticky.lstick.x
}

// ref: ftPe_SpecialS_Enter / ftPe_SpecialAirS_Enter
static void special_s(World *w, Entity *e)
{
    SELF(e).y = 0.0F;
    GRV(e) = DA(w, e, x34) * FACING(e);
    bomber_reset(w, e);
    melee_change_motion(w, e, PE_MS_SPECIALSSTART, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
}

static void special_air_s(World *w, Entity *e)
{
    SELF(e).y = DA(w, e, x40);
    bomber_reset(w, e);
    melee_change_motion(w, e, PE_MS_SPECIALAIRSSTART, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
}

static void explode_spawn(World *w, Entity *e, Vec3 pos, bool smash);

// ref: ftpeachspecials.c:doPostEnd: the explosion at her hip (itpeachexplode.c it_802BD158), her recoil
static void bomber_post_end(World *w, Entity *e)
{
    if (CMD_VAR(e, 2)) {
        Vec3 hip = melee_joint_point(w, e, melee_part_joint(w, e, FTPART_HIPN), v3(0.0F, 0.0F, 0.0F));
        explode_spawn(w, e, v3(hip.x, hip.y, 0.0F), MV_I(e, 0) != 0);
        SELF(e).x = DA(w, e, specials_end_vel_x) * FACING(e);
        SELF(e).y = DA(w, e, specials_end_vel_y);
    }
}

// ref: enterEndSmash / enterAirEndSmash
static void bomber_end_smash(World *w, Entity *e)
{
    melee_change_motion(w, e, PE_MS_SPECIALSEND, MF_NONE, 0.0F, 1.0F, 0.0F);
    bomber_post_end(w, e);
}

static void bomber_air_end_smash(World *w, Entity *e)
{
    SELF(e).x /= DA(w, e, x68);
    SELF(e).y /= DA(w, e, x6C);
    melee_change_motion(w, e, CMD_VAR(e, 2) ? PE_MS_SPECIALAIRSEND_1 : PE_MS_SPECIALAIRSEND_0, MF_NONE, 0.0F, 1.0F, 0.0F);
    bomber_post_end(w, e);
}

// ref: enterAirJump
static void bomber_air_jump(World *w, Entity *e)
{
    SELF(e).x = (MV_I(e, 0) ? DA(w, e, specials_smash_vel_x) : DA(w, e, specials_vel_x)) * FACING(e);
    SELF(e).y = DA(w, e, specials_vel_y);
    melee_change_motion(w, e, PE_MS_SPECIALAIRSJUMP, MF_NONE, 0.0F, 1.0F, 0.0F);
    H(e)->cb_hurt_detect = MCB_PE_BOMBER_TOUCH;   // x21F8 (a turn by a reversing hit) is not simulated
}

// ref: ftpeachspecials.c:doAirEnd0 — a touched shield only stops her when it is a counter's
static void bomber_touch(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (h->x221C_b5 && h->unk_gobj) {
        const Entity *o = &w->entities[h->unk_gobj - 1];
        if (o->game != e->game) return;   // another game's shield: not one of the counters below
        s32 k = melee_char(w, o)->base.kind;
        if (k == MELEE_FT_MARS || k == MELEE_FT_EMBLEM) {
            if (o->sm.id != 369 && o->sm.id != 371) return;
        } else if (k == MELEE_FT_PEACH) {
            if (o->sm.id != PE_MS_SPECIALN && o->sm.id != PE_MS_SPECIALAIRN) return;
        } else {
            return;
        }
    }
    SELF(e).x = 0.0F;
    if (SELF(e).y >= 0.0F) SELF(e).y = 0.0F;
    CMD_VAR(e, 2) = 1;
    bomber_air_end_smash(w, e);
}

// ref: ftPe_SpecialSStart_Anim / ftPe_SpecialAirSStart_Anim
static void specialsstart_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    if (CMD_VAR(e, 0)) {
        bomber_end_smash(w, e);
    } else {
        melee_to_air(e);   // ftCommon_8007D5D4
        e->posture.pos.x += -4.0F * FACING(e) * 1.0F;
        e->posture.pos.y += 3.5F * 1.0F;
        bomber_air_jump(w, e);
    }
}

static void specialairsstart_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    if (CMD_VAR(e, 0)) bomber_air_end_smash(w, e);
    else bomber_air_jump(w, e);
}

// ref: ftPe_SpecialSStart_Phys -> ftCommon_CalcGroundAccel_AccelToVel(.., 0)
static void specialsstart_phys(World *w, Entity *e)
{
    f32 accel = DA(w, e, specials_start_accel) * FACING(e), target = DA(w, e, specials_start_vel_x) * FACING(e);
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
    e->kin.ch[KIN_GAME2].x = accel;
    melee_self_from_ground(w, e);
}

// a wall in front stops the move (Collide_RightWallMask facing left, LeftWallMask facing right)
static bool bomber_wall(Entity *e)
{
    u32 f = X(e)->env_flags;
    return ((f & MELEE_COLLIDE_RWALL_MASK) && e->posture.facing == -1) || ((f & MELEE_COLLIDE_LWALL_MASK) && e->posture.facing == 1);
}

// ref: ftPe_SpecialSStart_Coll
static void specialsstart_coll(World *w, Entity *e)
{
    if (!melee_env_ground(w, e, MELEE_GROUND_STOP, 5)) {
        SELF(e).x = 0.0F;   // enterAirStart
        melee_ground_to_air(w, e, PE_MS_SPECIALAIRSSTART, PE_BOMBER_START_MF);
    }
    if (bomber_wall(e)) {
        GRV(e) = 0.0F;
        CMD_VAR(e, 0) = 1;
    }
}

// ref: ftPe_SpecialAirSStart_Coll
static void specialairsstart_coll(World *w, Entity *e)
{
    if (melee_env_air(w, e, 0, true)) melee_air_to_ground(w, e, PE_MS_SPECIALSSTART, PE_BOMBER_START_MF);
    if (X(e)->env_flags & (MELEE_COLLIDE_CEIL_PUSH | MELEE_COLLIDE_CEIL_HUG)) {
        SELF(e).y = 0.0F;
        CMD_VAR(e, 0) = 1;
    }
    if (bomber_wall(e)) {
        SELF(e).x = 0.0F;
        CMD_VAR(e, 0) = 1;
    }
}

// ref: ftPe_SpecialAirSJump_Anim / _Phys / _Coll
static void specialairsjump_anim(World *w, Entity *e)
{
    if (CMD_VAR(e, 3) || !melee_anim_remaining(e)) bomber_air_end_smash(w, e);
}

static void specialairsjump_phys(World *w, Entity *e)
{
    if (CMD_VAR(e, 1)) melee_self_deaccel(e, DA(w, e, x54));
    melee_fall_step(e, CMD_VAR(e, 1) ? DA(w, e, x58_gravity) : DA(w, e, x50_gravity), DA(w, e, x5C_terminal_vel));
}

static void specialairsjump_coll(World *w, Entity *e)
{
    if (melee_env_air(w, e, 0, true)) {
        melee_land_from_air(w, e);   // ftCommon_8007D7FC
        bomber_end_smash(w, e);
    }
    if (bomber_wall(e)) {
        CMD_VAR(e, 2) = 1;
        bomber_air_end_smash(w, e);
    }
}

// ref: ftPe_SpecialSEnd_* / ftPe_SpecialAirSEnd_*
static void specialsend_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);
}
static void specialairsend_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);
}
static void specialsend_coll(World *w, Entity *e)
{
    if (!melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5)) melee_ground_to_air(w, e, PE_MS_SPECIALAIRSEND_0, PE_BOMBER_END_MF);
}
static void specialairsend_coll(World *w, Entity *e)
{
    if (melee_env_air(w, e, 0, true)) melee_air_to_ground(w, e, PE_MS_SPECIALSEND, PE_BOMBER_END_MF);
}

// --- the up-B parasol (ref: ftpeachspecialhi.c, ftCo_ItemParasolOpen.c,
// ftCo_ItemParasolFallSpecial.c, ftcommon.c ftCommon_8007E83C / ftGetParasolStatus). Her parasol
// is an item (It_Kind_Peach_Parasol, itpeachparasol.c) with no hitbox: the rising hits are her
// own. What the sim reads from it (whether she has one, and its motion: the parasol status) is
// kept in PeVars; the item's own animation frame (it_802BDC38: when it goes away during
// LandingFallSpecial) is not, so it counts as gone once she's on the ground.

#define MF_SKIP_PARASOL (1u << 10)
enum { MV_HI_LSTICK_ANGLE = 0x20 };   // Fighter.lstick_angle (reset by every motion change)

// ref: ftcommon.c:ftGetParasolStatus for It_Kind_Peach_Parasol (item motion 1: 4, 0/2: 6; none: -1)
static s32 parasol_status(Entity *e)
{
    const PeVars *v = PV(e);
    if (!v->parasol) return -1;
    return v->parasol_motion == 1 ? 4 : 6;
}

// ref: ftcommon.c:ftCommon_8007E83C with parasol_table_3/4: 4 opens it (item motion 1), 6 holds it (2)
// (div: the divisor of the script command, 0 for the motion change's own reset: the rate is then the fighter's speed)
static void parasol_set(World *w, Entity *e, u32 which, u32 div)
{
    PeVars *v = PV(e);
    if (!v->parasol) return;
    f32 len;   // it_802BDA40: the item animation's frames, 15 for the open one, 16 for the other
    if (which == 4) v->parasol_motion = 1, len = 15.0F;
    else if (which == 6) v->parasol_motion = 2, len = 16.0F;
    else return;
    v->parasol_t0 = (s32)(u32)w->tick;
    v->parasol_rate = div ? len / (f32)div : 1.0F;
    if (which == 4) melee_sfx_play(w, e, 0xF7, 0x7F, 0x40);   // it_802BDD40: Item_8026AE84(0xF7): the parasol opening (the fold has none)
}

// Script op 2A (ref: ftaction.c:ftAction_80072894)
static void script_op(World *w, Entity *e, u32 op, const u32 *args, u32 nargs)
{
    if (op == MELEE_SOP_ITEM_ANIM_RATE && nargs >= 1) parasol_set(w, e, args[0], nargs >= 2 ? args[1] : 0);
}

// ref: fighter.c:Fighter_ChangeMotionState: without Ft_MF_SkipParasol the timer stops and an
// opening parasol is set back to held
static void on_motion(World *w, Entity *e, u32 mflags)
{
    if (!(mflags & MF_SKIP_PARASOL)) {
        PV(e)->x2221_b4 = 0;
        s32 st = parasol_status(e);
        if (st != -1 && st != 6) parasol_set(w, e, 6, 0);
    }
    if (PV(e)->parasol && !parasol_in_use(e, w->tick)) {
        PV(e)->parasol = 0;
        PV(e)->parasol_motion = -1;
    }
}

// ref: ftCo_ItemParasolOpen.c ft_800CEF08 / ftCo_800CEFE0 (and ft_800CEF08_inline1): the parasol
// opens (Peach's own ItemParasolOpen: ftCo_ItemParasolGetFallMotionId), the timer set once per airtime
static void parasol_open(World *w, Entity *e, f32 blend)
{
    PeVars *v = PV(e);
    s32 prev = e->sm.id;   // mv.co.parasol_open.prev_msid
    melee_change_motion(w, e, PE_MS_ITEMPARASOLOPEN, MF_NONE, 0.0F, 1.0F, blend);
    MV_I(e, 0x0) = prev;
    melee_anim_step(w, e);
    v->x2221_b7 = 0;
    v->x2221_b4 = 1;
    if (v->x2221_b6) {
        v->x2104 = (s32)CD(w, x59C);
        v->x2221_b6 = 0;
    }
}

// ref: ftCo_ItemParasolOpen.c:ftCo_800CEE70
static bool parasol_gate(World *w, Entity *e)
{
    PeVars *v = PV(e);
    if (v->x2221_b5) return false;
    if ((v->x2221_b7 || LSY(e) >= CD(w, open_parasol_threshold)) && SELF(e).y <= 0.0F && parasol_status(e) == 6) {
        parasol_open(w, e, 0.0F);
        return true;
    }
    return false;
}

// ref: ftCo_FallSpecial.c:ftCo_800968C8 (the parasol closed: a helpless fall, normal drift, the
// Landing animation's length as the lag: Fighter.x2EC)
static void parasol_close(World *w, Entity *e)
{
    melee_fallspecial_enter(w, e, 1, 0, true, 1.0F, melee_action_length(w, melee_char(w, e), 35));
}

// ref: fighter.c:Fighter_procAnim's parasol timer (x2221_b4, x2104): it runs before the
// animation there; here in the parasol states' update, and when it closes the parasol the new
// state's animation is stepped and its update run, as that frame would.
static bool parasol_timer(World *w, Entity *e)
{
    PeVars *v = PV(e);
    if (!v->x2221_b4 || !v->x2104) return false;
    if (--v->x2104 != 0) return false;
    v->x2221_b4 = 0;
    v->x2221_b5 = 1;
    parasol_close(w, e);
    melee_anim_step(w, e);
    const StateDef *d = entity_state(w, e);
    if (d && d->update) d->update(w, e);
    return true;
}

// ref: ftCo_ItemParasolOpen_Anim (prev FallSpecial: into ftCo_800CF3C8's ItemParasolFall)
static void parasolopen_anim(World *w, Entity *e)
{
    if (parasol_timer(w, e)) return;
    if (melee_anim_remaining(e)) return;
    if (MV_I(e, 0x0) == MS_FALLSPECIAL)
        melee_change_motion(w, e, PE_MS_ITEMPARASOLFALL, MF_SKIP_HIT | MF_SKIP_PARASOL, 0.0F, 1.0F, 0.0F);
    else if (sim_warn_once(w, MELEE_WARN_FEATURE | 0x600))
        fprintf(stderr, "melee: the parasol item's own fall (ftCo_800CF280) belongs to items\n");
}

// ref: ftCo_ItemParasolOpen_IASA (the item gates belong to items)
static void parasolopen_interrupt(World *w, Entity *e)
{
    if (MV_I(e, 0x0) != MS_FALLSPECIAL && melee_gate_special_air(w, e)) return;
    melee_gate_jumpaerial(w, e);
}

// ref: ftCo_ItemParasolOpen_Phys: gravity and drift scaled by x590 / x58C
static void parasol_phys(World *w, Entity *e)
{
    f32 mul = CD(w, x590);
    melee_fall_step(e, ATTR(w, e, gravity) * mul, ATTR(w, e, terminal_velocity) * mul);
    f32 drift = 0.0F, target = 0.0F;
    if (sm_absf(LSX(e)) >= CD(w, x258)) {
        drift = CD(w, x58C) * (LSX(e) * ATTR(w, e, air_drift_stick_mul));
        target = CD(w, x58C) * (LSX(e) * ATTR(w, e, air_drift_max));
    }
    melee_self_accel_to_vel(w, e, SELF(e).x, drift, target, ATTR(w, e, aerial_friction));
}

// ref: ftCo_ItemParasolOpen_Coll -> ft_8008370C(ftCo_Landing_Enter_Basic): land, else a ledge
static void parasolopen_coll(World *w, Entity *e)
{
    if (melee_env_air(w, e, X(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE, true))
        melee_landing_enter_msid(w, e, MS_LANDING, true, MF_NONE, 0.0F, 1.0F);
    else
        melee_cliff_catch(w, e);
}

static void parasolfall_anim(World *w, Entity *e) { parasol_timer(w, e); }

// ref: ftCo_ItemParasolFallSpecial_IASA: the stick down closes an opening parasol (ft_80087988)
static void parasolfall_interrupt(World *w, Entity *e)
{
    s32 st = parasol_status(e);
    if (LSY(e) <= CD(w, close_parasol_threshold) && (st == 4 || st == 5)) parasol_close(w, e);
    else melee_gate_jumpaerial(w, e);
}

// ref: ftCo_ItemParasolFallSpecial_Coll -> ft_8008370C(ftCo_LandingFallSpecial_Enter_Basic): land,
// else a ledge
static void parasolfall_coll(World *w, Entity *e)
{
    if (melee_env_air(w, e, X(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE, true))
        melee_landing_enter_msid(w, e, MS_LANDINGFALLSPECIAL, false, MF_NONE, 0.0F, 1.0F);
    else
        melee_cliff_catch(w, e);
}

// ref: ftpeachspecialhi.c:doEnter and ftPe_SpecialHi_8011D424 (accessory4: the parasol comes out
// at the next Place; nothing reads it before). The parasol item (kind 103) isn't simulated, but it
// takes an item serial (it_802BDA64), so later items number as the game's do.
static void specialhi_setup(World *w, Entity *e)
{
    CMD_VAR(e, 0) = CMD_VAR(e, 1) = CMD_VAR(e, 2) = 0;
    H(e)->throw_flags = 0;
    MV_F(e, MV_HI_LSTICK_ANGLE) = 0.0F;
    if (!PV(e)->parasol) {
        PV(e)->parasol = 1;
        PV(e)->parasol_motion = 0;
        melee_item_take_serial(w);
    }
}

// ref: ftPe_SpecialHi_Enter / ftPe_SpecialAirHi_Enter
static void special_hi(World *w, Entity *e)
{
    melee_change_motion(w, e, PE_MS_SPECIALHISTART, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    specialhi_setup(w, e);
}

static void special_air_hi(World *w, Entity *e)
{
    SELF(e).y = 0.0F;
    SELF(e).x *= DA(w, e, x84);
    melee_change_motion(w, e, PE_MS_SPECIALAIRHISTART, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    specialhi_setup(w, e);
}

// ref: ftPe_SpecialHiStart_Anim: the parasol opens as if from FallSpecial (motion_id set first)
static void specialhistart_anim(World *w, Entity *e)
{
    if (CMD_VAR(e, 2)) CMD_VAR(e, 2) = 0;   // checkCmdVar2 (never stops the anim check)
    if (melee_anim_remaining(e)) return;
    e->sm.id = MS_FALLSPECIAL;
    parasol_open(w, e, 10.0F);
}

// ref: ftPe_SpecialHiStart_IASA: the stick tilts the rise (lstick_angle), and turns her once
// the script allows it (throw flag b3)
static void specialhistart_interrupt(World *w, Entity *e)
{
    f32 ax = sm_absf(LSX(e));
    if (!CMD_VAR(e, 0) && ax > DA(w, e, x7C)) {
        f32 deg = DA(w, e, x80) * ((ax - DA(w, e, x7C)) / (1.0F - DA(w, e, x7C)));
        f32 rad = LSX(e) > 0.0F ? -(deg * 0.01745329252F) : (deg * 0.01745329252F);
        if (sm_absf(rad) > sm_absf(MV_F(e, MV_HI_LSTICK_ANGLE))) MV_F(e, MV_HI_LSTICK_ANGLE) = rad;
    }
    if ((H(e)->throw_flags & (1 << 3)) && ax > DA(w, e, x78)) {   // ftCheckThrowB3
        H(e)->throw_flags &= ~(1 << 3);
        melee_update_facing(e);
        e->pose.bone[0].r[1] = (f32)(MELEE_PI_2 * (f64)e->posture.facing);
    }
}

// ref: ft_084E.c:ft_80085154 (the root motion turned by lstick_angle)
static void root_rotated(Entity *e)
{
    f32 a = MV_F(e, MV_HI_LSTICK_ANGLE);
    f32 c = melee_cosf(a), s = melee_sinf(a);
    f32 ty = X(e)->transn_off.y, tx = X(e)->transn_off.z * FACING(e);
    SELF(e).x = tx * c - ty * s;
    SELF(e).y = tx * s + ty * c;
}

// ref: ft_084E.c:ft_80084FA8 (root motion or traction)
static void phys_root_or_friction(World *w, Entity *e)
{
    f32 friction = ATTR(w, e, ground_friction);
    if (sm_absf(GRV(e)) > ATTR(w, e, walk_max_vel)) friction *= CD(w, friction_when_above_walk_speed);
    if (X(e)->anim_flags & (1u << 31)) e->kin.ch[KIN_GAME2].x = X(e)->transn_off.z * FACING(e) - GRV(e);
    else melee_gr_deaccel(e, friction);
    melee_self_from_ground(w, e);
}

// ref: ftPe_SpecialHiStart_Phys
static void specialhistart_phys(World *w, Entity *e)
{
    if (e->situation == SM_AIR) root_rotated(e);
    else phys_root_or_friction(w, e);
}

// ref: ftcommon.c:ftCommon_CalcSelfAccel_DeaccelQuickAir
static void deaccel_quick_air(World *w, Entity *e)
{
    f32 vel = SELF(e).x, accel;
    if (sm_absf(vel) > ATTR(w, e, air_drift_max)) {
        accel = CD(w, aerial_friction_oob);
        if (sm_absf(accel) >= sm_absf(vel)) accel = -vel;
        else if (vel > 0.0F) accel = -CD(w, aerial_friction_oob);
    } else {
        accel = ATTR(w, e, aerial_friction);
        if (sm_absf(accel) >= sm_absf(vel)) accel = -vel;
        else if (vel > 0.0F) accel = -ATTR(w, e, aerial_friction);
    }
    e->kin.ch[KIN_GAME1].x = accel;
}

// ref: ftPe_SpecialAirHiStart_Phys
static void specialairhistart_phys(World *w, Entity *e)
{
    if (CMD_VAR(e, 0)) {
        root_rotated(e);
        f32 m = DA(w, e, x8C);
        SELF(e).x *= m;
        SELF(e).y *= m;
        SELF(e).z *= m;
    } else {
        melee_fall_step(e, DA(w, e, x88), ATTR(w, e, terminal_velocity));
        deaccel_quick_air(w, e);
    }
}

// ref: ftpeachspecialhi.c:doColl (rising: no landing; falling: LandingFallSpecial with x74, or a
// ledge: ft_800831CC)
static void specialhistart_coll(World *w, Entity *e)
{
    if (e->situation == SM_AIR) {
        if (!CMD_VAR(e, 0) || SELF(e).y >= 0.0F) {
            melee_env_air(w, e, MELEE_AIR_STAY_AIRBORNE, true);   // ft_80083B68
            return;
        }
        u32 flags = MELEE_AIR_PLATFORM_CB | (X(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE);
        if (melee_env_air(w, e, flags, melee_land_platforms(w, e))) melee_landingfallspecial_enter(w, e, false, DA(w, e, x74));
        else melee_cliff_catch(w, e);
        return;
    }
    if (!melee_env_ground(w, e, MELEE_GROUND_STOP, 5)) melee_fall_enter(w, e);   // ft_80084104
}

// --- forward smash (ref: ftpeachattacks4.c) ------------------------------------------------------------

// ref: ftPe_AttackS4_Enter: a golf club, a frying pan or a tennis racket, never the last one again
static void attack_s4(World *w, Entity *e)
{
    X(e)->allow_interrupt = 0;
    CMD_VAR(e, 0) = 0;
    s32 msid;
    do {
        msid = PE_MS_ATTACKS4CLUB + (s32)rng_gameplay(w, entity_index(w, e), "attacks4", 3);   // HSD_Randi(3)
    } while (msid == PV(e)->attacks4_msid);
    PV(e)->attacks4_msid = msid;
    melee_change_motion(w, e, msid, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
}

// ref: ftPe_AttackS4_Anim
static void attacks4_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);   // ft_8008A2BC
}

// ref: ftPe_AttackS4_IASA
static void attacks4_interrupt(World *w, Entity *e)
{
    if (X(e)->allow_interrupt) melee_wait_interrupt(w, e);
}

// ref: ftPe_AttackS4_Coll (ft_80084104)
static void attacks4_coll(World *w, Entity *e)
{
    if (!melee_env_ground(w, e, MELEE_GROUND_STOP, 5)) melee_fall_enter(w, e);
}

// --- hooks ---------------------------------------------------------------------------------------

// ref: ftpeach.c:ftPe_Init_OnDeath (the vars at Fighter_Create)
static void on_spawn(World *w, Entity *e)
{
    (void)w;
    memset(PV(e), 0, sizeof(PeVars));
    PV(e)->has_float = 1;
    PV(e)->attacks4_msid = -1;   // ftCo_MS_None
    PV(e)->parasol_motion = -1;
    PV(e)->x2221_b6 = 1;   // fighter.c:Fighter_UnkInitReset_80067C98
}

// ref: fighter.c:Fighter_ChangeMotionState (on the ground: fp->u.pe.has_float = true)
static void on_ground_motion(World *w, Entity *e)
{
    (void)w;
    PeVars *v = PV(e);
    v->has_float = 1;
    v->x2221_b5 = 0;
    v->x2221_b7 = 1;
    v->x2221_b6 = 1;
}

// ref: ftCo_JumpAerial.c:ftCo_800CBAC4 (x2221_b7: the parasol opens by itself after a double jump)
static bool jump_aerial(World *w, Entity *e, bool arg1)
{
    if (!melee_jump_aerial_rise(w, e, arg1)) return false;
    PV(e)->x2221_b7 = 1;
    return true;
}

// ref: ftCo_Landing.c:ftCo_Landing_Enter (Peach: specialairn_used, and ftPe_8011D598 when the
// landing can be interrupted)
static void on_landing(World *w, Entity *e, bool allow_interrupt)
{
    (void)w;
    PV(e)->specialairn_used = 0;
    if (allow_interrupt && PV(e)->parasol) {
        PV(e)->parasol = 0;
        PV(e)->parasol_motion = -1;
    }
}

// --- the vegetable (ref: ftpeachspeciallw.c; itpeachturnip.c, itpeachexplode.c) ---------------------------
// Down B pulls a turnip (or, at HSD_Randi(x14) == 0, a rare item) into her hand: a held item
// (melee_helditem.c) that her throws let go. The rare ones (a Bob-omb, Mr. Saturn, a beam sword) are
// common items (ItCo), not loaded here: their pull takes the item serial and she holds nothing
// (divergence melee.peach.veg-rare).

enum { IT_PEACH_EXPLODE = 98, IT_PEACH_TURNIP = 99 };
enum { MCB_PE_SPAWN_VEG = MCB_SPECIAL + 2,   // accessory4_cb: spawnVeg
       MCB_PE_VEG_HIT = MCB_SPECIAL + 3 };   // take_dmg_cb: ftPe_Init_OnDeath2 (its ftPe_SpecialLw_8011CFA0 part)
#define PE_LW_COLL_MF MF_GROUND_AIR_COLL      // ftpeachspeciallw.c coll_mf

// itPeachTurnip_ItemVars (Item.xDD4): flags (b0: picked up once), the face, its damage, its scale, the
// owner; then (ours) the move's start for its collision
enum { TV_FLAGS = 0, TV_FACE = 4, TV_DAMAGE = 8, TV_SCL = 12, TV_OWNER = 16, TV_PREV_X = 32, TV_PREV_Y = 36 };
#define TVI(it, o) (*(s32 *)&melee_item(it)->vars[(o)])
#define TVF(it, o) (*(f32 *)&melee_item(it)->vars[(o)])

static Entity *veg_of(World *w, Entity *e)
{
    return PV(e)->veg ? world_entity(w, PV(e)->veg - 1) : NULL;
}

// ref: ftPe_SpecialLw_UnsetVeg
static void unset_veg(Entity *e) { PV(e)->veg = 0; }

// itPeachTurnipAttributes (Article.x4): x0 lifetime, x4 faces, x8[] {odds, damage}
static const u8 *turnip_attr(const World *w, const Entity *it) { return melee_item_special(w, it); }

// ref: itpeachturnip.c:it_802BD32C: a face by its odds
static s32 turnip_face(World *w, Entity *it)
{
    const u8 *a = turnip_attr(w, it);
    s32 n = be_s32(a + 4), sum = 0;
    for (s32 i = 0; i < n; i++) sum += be_s32(a + 8 + 8 * i);
    s32 r = (s32)rng_gameplay(w, entity_index(w, it), "veg_face", (u32)sum);
    s32 cum = be_s32(a + 8), ret = -1;
    for (s32 i = 0; i < n && ret == -1; i++) {
        if (r < cum) ret = i;
        cum += be_s32(a + 8 + 8 * (i + 1));
    }
    return ret < 0 ? 0 : ret;
}

static bool turnip_life(World *w, Entity *it)   // decrease_lifetimer
{
    (void)w;
    it->art.life -= 1.0F;
    return it->art.life <= 0.0F;
}
static bool turnip_held_anim(World *w, Entity *it) { (void)w, (void)it; return false; }   // UnkMotion4_Anim

// ref: it_2725.c:it_80272860 (gravity, held under the cap)
static void item_gravity(Entity *it, f32 g, f32 cap)
{
    f32 *vy = &it->kin.ch[KIN_SELF].y;
    s32 sg = g < 0.0F ? -1 : 1, sv = *vy < 0.0F ? -1 : 1;
    if (sv != sg && !(sm_absf(*vy) < cap)) return;
    *vy -= g;
}

// UnkMotion1_Phys / UnkMotion3_Phys (Item_ApplyFallingPhysics; its it_80274658 spin turns the model only)
static void turnip_fall_phys(World *w, Entity *it)
{
    const MeleeArticle *ar = melee_item_article(w, it);
    const u8 *ia = data_ptr(world_data(w, SM_GAME_MELEE), ar->common);
    item_gravity(it, ItemAttr_x10_fall_speed(ia), ItemAttr_x14_fall_speed_max(ia));
    melee_item_spin(w, it);   // it_80274658: the model's spinning joint turns (MeleeItem.spin; drawn, never collided)
    TVF(it, TV_PREV_X) = it->posture.pos.x, TVF(it, TV_PREV_Y) = it->posture.pos.y;   // the move's start
}

// ref: itPeachturnip_UnkMotion3_Coll (it_8026DAA8: the item's ECB through mpColl_800471F8): a floor ends
// it; a wall or a ceiling bounces it (it_80276FC4) into the fall without collision (state 1). The ECB is
// ItemAttr.x40's box at least 3 across (mpColl_LoadECB's fixed source), its points swept over the move,
// unrotated (divergence melee.peach.turnip-ecb); a released item's box (x ItemCommonData.xE8, claim melee.item.thrown-ecb).
static bool turnip_flight_coll(World *w, Entity *it)
{
    const MeleeArticle *ar = melee_item_article(w, it);
    const u8 *ia = data_ptr(world_data(w, SM_GAME_MELEE), ar->common);
    f32 k = melee_item_ecb_scale(w, it);
    f32 top = ItemAttr_x40_top(ia) * k, bot = -ItemAttr_x40_bottom(ia) * k, rx = ItemAttr_x40_right(ia) * k, lx = -ItemAttr_x40_left(ia) * k;
    if (top - bot < 3.0F) top = 1.5F, bot = -1.5F;
    if (rx - lx < 3.0F) rx = 1.5F, lx = -1.5F;
    Vec2 p0 = { TVF(it, TV_PREV_X), TVF(it, TV_PREV_Y) }, p1 = { it->posture.pos.x, it->posture.pos.y };
    f32 mid = 0.5F * (top + bot);
    Vec2 q;
    s32 line = -1;
    const Stage *st = world_stage(w);
    if (!st) return false;
    // the floor: the bottom point's move
    if (melee_item_map_segment(w, (Vec2){ p0.x, p0.y + bot }, (Vec2){ p1.x, p1.y + bot }, &q, &line) &&
        st->lines[line].kind == SM_LINE_FLOOR)
        return true;
    // a wall or a ceiling (it_80276FC4 -> it_8027781C: mirrored off it, at x58 of its speed)
    Vec2 n = { 0.0F, 0.0F };
    bool hit = false;
    const struct { f32 dx, dy; u8 kind; } probe[3] = {
        { rx, mid, SM_LINE_LWALL }, { lx, mid, SM_LINE_RWALL }, { 0.0F, top, SM_LINE_CEIL } };
    for (int k = 0; k < 3 && !hit; k++) {
        if (!melee_item_map_segment(w, (Vec2){ p0.x + probe[k].dx, p0.y + probe[k].dy },
                                    (Vec2){ p1.x + probe[k].dx, p1.y + probe[k].dy }, &q, &line) ||
            st->lines[line].kind != probe[k].kind)
            continue;
        if (probe[k].kind == SM_LINE_CEIL) {
            Stage view = world_stage_view(w);
            Vec2 a = stage_line_p0(&view, line), b = stage_line_p1(&view, line);
            f32 dx = b.x - a.x, dy = b.y - a.y, len = sm_sqrtf(dx * dx + dy * dy);
            n = len > 0.0F ? (Vec2){ dy / len, -dx / len } : (Vec2){ 0.0F, -1.0F };
            if (n.y > 0.0F) n.x = -n.x, n.y = -n.y;
        } else {
            n = probe[k].kind == SM_LINE_LWALL ? (Vec2){ -1.0F, 0.0F } : (Vec2){ 1.0F, 0.0F };
        }
        hit = true;
    }
    if (!hit) return false;
    Vec3 *v = &it->kin.ch[KIN_SELF];
    f32 sp = sm_sqrtf(v->x * v->x + v->y * v->y);
    f32 d = 2.0F * (v->x * n.x + v->y * n.y);
    Vec2 r = { v->x - d * n.x, v->y - d * n.y };
    f32 rl = sm_sqrtf(r.x * r.x + r.y * r.y);
    if (rl > 0.0F) r.x /= rl, r.y /= rl;
    sp *= ItemAttr_x58(ia);
    v->x = r.x * sp;
    v->y = r.y * sp;
    for (int i = 0; i < 4; i++)   // it_80275640: the hitboxes at x58 of their damage
        if (it->hit.hb[i].state != SM_HB_OFF) it->hit.hb[i].damage *= ItemAttr_x58(ia);
    melee_item_set_state(w, it, 1);
    return false;
}

static const MeleeItemState kTurnipStates[] = {
    { turnip_held_anim, NULL, NULL },                          // 0 held (UnkMotion4)
    { turnip_life, turnip_fall_phys, NULL },                   // 1 falling, no collision (UnkMotion1)
    { turnip_life, turnip_fall_phys, turnip_flight_coll },     // 2 thrown (UnkMotion3)
    { turnip_life, turnip_fall_phys, turnip_flight_coll },     // 3 dropped
    { turnip_held_anim, NULL, NULL },                          // 4 held again
};
static const s8 kTurnipDescs[] = { 1, -1, 2, 2, -1 };   // it_803F74A8's anim_ids

// ref: itPeachTurnip_Logic56_PickedUp
static void turnip_picked_up(World *w, Entity *it)
{
    // (it_80273670(.., 0, face): the face's model; presentation)
    if (TVI(it, TV_FLAGS) & 1) {
        melee_item_set_state(w, it, 4);
    } else {
        melee_item_set_state(w, it, 0);
        melee_item(it)->flags &= ~(u32)MIT_NO_SFX;   // it_8026BCF4
    }
    TVI(it, TV_FLAGS) |= 1;
    melee_item_anim_advance(w, it);   // Item_802694CC: the animation, then the script
}

// it_80272460(hit, damage) on hitbox 0, and it_80274484 (the turnip's scale and its hitboxes' sizes)
static void turnip_arm(World *w, Entity *it)
{
    MeleeItem *m = melee_item(it);
    Hitbox *hb = &it->hit.hb[0];
    if (hb->state != SM_HB_OFF) {
        u32 d = (u32)TVI(it, TV_DAMAGE);
        hb->game = (hb->game & ~(u32)MELEE_HBG_UNSTALED) | (d & MELEE_HBG_UNSTALED);
        Entity *o = melee_item_owner(w, it);
        f32 dmg = (f32)d;
        if (o) {
            f32 mul = melee_stale_mul(w, o, m->attack_id);
            if (mul != 1.0F) dmg *= mul;
        }
        hb->damage = dmg;
    }
    f32 scl = TVF(it, TV_SCL);
    m->scale = v3(scl, scl, scl);
    melee_item_owner_scale(it);
}

// ref: itPeachTurnip_Logic56_Thrown / _Dropped (state 2 / 3 with ITEM_DROP_UPDATE)
static void turnip_thrown(World *w, Entity *it)
{
    melee_item(it)->flags |= MIT_DROP_UPDATE;
    melee_item_set_state(w, it, 2);
    turnip_arm(w, it);
    TVF(it, TV_PREV_X) = it->posture.pos.x, TVF(it, TV_PREV_Y) = it->posture.pos.y;
}
static void turnip_dropped(World *w, Entity *it)
{
    melee_item(it)->flags |= MIT_DROP_UPDATE;
    melee_item_set_state(w, it, 3);
    TVF(it, TV_PREV_X) = it->posture.pos.x, TVF(it, TV_PREV_Y) = it->posture.pos.y;
}

// ref: itPeachTurnip_Logic56_DmgDealt / Clanked / HitShield / ShieldBounced / Reflected
static bool turnip_dmg_dealt(World *w, Entity *it)
{
    melee_item_bounce_off_victim(w, it);
    melee_item_set_state(w, it, 1);
    return false;
}
static bool turnip_bounce(World *w, Entity *it)
{
    melee_item_bounce_off_victim(w, it);
    return false;
}
static bool turnip_shield_bounced(World *w, Entity *it)   // itColl_BounceOffShield: off the shield's normal
{
    (void)w;
    MeleeItem *m = melee_item(it);
    Vec3 *v = &it->kin.ch[KIN_SELF];
    Vec3 n = m->shield_normal;
    f32 d = 2.0F * (v->x * n.x + v->y * n.y + v->z * n.z);
    v->x -= d * n.x, v->y -= d * n.y, v->z -= d * n.z;
    return false;
}
static bool turnip_reflected(World *w, Entity *it)   // it_80273030
{
    (void)w;
    MeleeItem *m = melee_item(it);
    Vec3 *v = &it->kin.ch[KIN_SELF];
    v->x = -v->x * it->art.speed_mul;
    v->y = -v->y * it->art.speed_mul;
    m->facing = -m->facing;
    it->art.life = m->halflife;
    return false;
}

// ref: itPeachTurnip_Logic56_Destroyed: her hold on it ends (ftPe_SpecialLw_UnsetVeg)
static void turnip_destroyed(World *w, Entity *it)
{
    if (!TVI(it, TV_OWNER)) return;
    Entity *o = world_entity(w, TVI(it, TV_OWNER) - 1);
    if (o && o->kind == SM_KIND_FIGHTER && PV(o)->veg == entity_handle(w, it) + 1) unset_veg(o);
}

static s32 turnip_draw_face(const Entity *it) { return *(const s32 *)&melee_citem(it)->vars[TV_FACE]; }   // it_80273670(.., 0, face)

static const MeleeItemDef kTurnip = {
    .kind = IT_PEACH_TURNIP, .name = "peach_turnip", .states = kTurnipStates, .nstates = 5, .descs = kTurnipDescs,
    .load_states = 3, .anim_frames = 1, .draw_anim = true, .draw_face = turnip_draw_face,
    .dmg_dealt = turnip_dmg_dealt, .clanked = turnip_bounce, .hit_shield = turnip_bounce,
    .shield_bounced = turnip_shield_bounced, .reflected = turnip_reflected, .destroyed = turnip_destroyed,
    .picked_up = turnip_picked_up, .thrown = turnip_thrown, .dropped = turnip_dropped,
    .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_SHIELDABLE | SM_ARTF_CLANK_FIGHTER,
};

// ref: itpeachexplode.c: Peach Bomber's explosion. Its life is ItemCommonData.xF8 (it_8027518C, after
// it_802BD248's 60); its state script makes the hitbox; a hit doesn't end it (Logic55_DmgDealt).
static bool explode_anim(World *w, Entity *it) { return turnip_life(w, it); }   // it_802751D8
static bool explode_dmg_dealt(World *w, Entity *it) { (void)w, (void)it; return false; }
static const MeleeItemState kExplodeStates[] = { { explode_anim, NULL, NULL }, { explode_anim, NULL, NULL } };
static const MeleeItemDef kExplode = {
    .kind = IT_PEACH_EXPLODE, .name = "peach_explode", .states = kExplodeStates, .nstates = 2, .load_states = 2,
    .dmg_dealt = explode_dmg_dealt, .art_flags = 0,
};

// ref: itpeachexplode.c:it_802BD158 / it_802BD248
static void explode_spawn(World *w, Entity *e, Vec3 pos, bool smash)
{
    MeleeItemSpawn sp = { IT_PEACH_EXPLODE, e, pos, FACING(e), -1, false };
    Entity *it = melee_item_spawn(w, &sp);
    if (!it) return;
    const u8 *c = data_ptr(world_data(w, SM_GAME_MELEE), world_assets(w)->game_words[SM_GAME_MELEE][MELEE_WORD_ITCO]);
    it->art.life = ItemCommonData_xF8(c);   // it_8027518C (after it_802BD248's 60)
    melee_item(it)->flags |= MIT_QUIET;     // (and xDCF.b2)
    melee_item_set_state(w, it, smash ? 1 : 0);
    melee_item_owner_scale(it);             // it_80274574
}

// ref: ftpeachspeciallw.c:getVeg / pickVeg
static s32 pick_veg(World *w, Entity *e)
{
    const u8 *da = melee_special_attr(w, e);
    if (rng_gameplay(w, entity_index(w, e), "veg_rare", (u32)DA(w, e, x14)) != 0) return IT_PEACH_TURNIP;
    s32 n = DA(w, e, speciallw_item_table_count), odds = 0;
    const u8 *t = da + ftPe_DatAttrs_speciallw_item_table_OFF;
    for (s32 i = 0; i < n; i++) odds += be_s32(t + 8 * i);
    s32 r = (s32)rng_gameplay(w, entity_index(w, e), "veg_kind", (u32)odds), res = -1;
    s32 cum = be_s32(t);
    for (s32 i = 0; i < n && res == -1; i++) {
        if (r < cum) res = i;
        cum += be_s32(t + 8 * (i + 1));
    }
    return res < 0 ? IT_PEACH_TURNIP : be_s32(t + 8 * res + 4);
}

// ref: ftpeachspeciallw.c:spawnVeg (accessory4_cb, on throw flag b0) -> setupVeg -> itpeachturnip.c:it_802BD4AC
static void spawn_veg(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (!(h->throw_flags & 1)) return;   // ftCheckThrowB0
    h->throw_flags &= ~1;
    Vec3 pos = melee_joint_point(w, e, 109, v3(0.0F, 0.0F, 0.0F));   // fp->parts[FtPart_109]
    s32 kind = pick_veg(w, e);
    if (kind != IT_PEACH_TURNIP) {
        // a rare item (Bob-omb, Mr. Saturn, beam sword): a common item, not loaded here
        melee_item_take_serial(w);
        if (sim_warn_once(w, MELEE_WARN_FEATURE | 0x5E0))
            fprintf(stderr, "melee: Peach pulled a common item (kind %d); common items are not simulated\n", (int)kind);
        return;
    }
    MeleeItemSpawn sp = { IT_PEACH_TURNIP, e, pos, FACING(e), -1, false };
    Entity *it = melee_item_spawn(w, &sp);
    if (!it) return;
    const u8 *a = turnip_attr(w, it);
    melee_item_set_lifetime(w, it, be_f32(a));      // it_80275158(x0_lifetime)
    s32 face = turnip_face(w, it);
    TVI(it, TV_FACE) = face;
    TVI(it, TV_DAMAGE) = be_s32(a + 8 + 8 * face + 4);
    TVI(it, TV_FLAGS) = 0;
    TVI(it, TV_OWNER) = entity_handle(w, e) + 1;
    melee_item(it)->flags |= MIT_NO_SFX;            // it_8026BD0C
    melee_item_give(w, it, e, melee_char(w, e)->item_part);   // Item_8026AB54 (fp->item_gobj too)
    melee_hand_on_pickup(w, e, it, false);          // ftpickupitem_80094818(gobj, false): ftPe_Init_OnItemPickup
    melee_item_owner_scale(it);                     // it_80274594
    TVF(it, TV_SCL) = melee_item(it)->scale.x;      // xDE0_scl
    PV(e)->veg = entity_handle(w, it) + 1;
    h->cb_take_dmg = MCB_PE_VEG_HIT;                // take_dmg_cb (death2_cb: the KO destroys the held item anyway)
}

// ref: ftpeachspeciallw.c:ftPe_SpecialLw_8011CFA0: a hit during the pull ends the vegetable
static void veg_hit(World *w, Entity *e)
{
    Entity *veg = veg_of(w, e);
    if (veg && veg == melee_held_item(w, e) && veg->art.kind == IT_PEACH_TURNIP) {
        melee_item_destroy(w, veg);
        unset_veg(e);
    }
}

// ref: throwVegIfHeld: a held turnip is smash-thrown; any other held item does nothing
static bool throw_veg_if_held(World *w, Entity *e, s32 msid)
{
    Entity *it = melee_held_item(w, e);
    if (!it) return false;
    if (it->art.kind == IT_PEACH_TURNIP) melee_item_throw_enter(w, e, msid);
    return true;
}

// ref: ftPe_SpecialLw_Enter / ftPe_SpecialAirLw_Enter (no pull in the air)
static void special_lw(World *w, Entity *e)
{
    if (throw_veg_if_held(w, e, 108)) return;   // ftCo_MS_LightThrowF4
    H(e)->throw_flags = 0;
    melee_change_motion(w, e, PE_MS_SPECIALLW, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    H(e)->cb_accessory4 = MCB_PE_SPAWN_VEG;
}
static void special_air_lw(World *w, Entity *e) { throw_veg_if_held(w, e, 112); }   // ftCo_MS_LightThrowAirF4

// ref: ftPe_SpecialLw_Anim / ftPe_SpecialAirLw_Anim (doAnim)
static void speciallw_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    melee_wait_enter(w, e, 0.0F);   // ft_8008A2BC
    unset_veg(e);
}
static void specialairlw_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    melee_fall_enter(w, e);
    unset_veg(e);
}

// ref: ftPe_SpecialLw_Coll (ft_8008403C: off the edge, handleAirColl) / ftPe_SpecialAirLw_Coll (handleColl)
static void speciallw_coll(World *w, Entity *e)
{
    if (melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5)) return;
    melee_ground_to_air(w, e, PE_MS_SPECIALAIRLW, PE_LW_COLL_MF);
    H(e)->cb_accessory4 = MCB_PE_SPAWN_VEG;
}
static void specialairlw_coll(World *w, Entity *e)
{
    if (!melee_env_air(w, e, 0, true)) return;
    melee_air_to_ground(w, e, PE_MS_SPECIALLW, PE_LW_COLL_MF);
    H(e)->cb_accessory4 = MCB_PE_SPAWN_VEG;
}

// ftPe_Init_OnLoad registers x48_items[0..4]: the explosion, the turnip, the parasol (flags here), Toad, his spores
static const MeleeItemDef *const kPeachItems[] = { &kExplode, &kTurnip, NULL, &kToad, &kSpore };

// --- the table (ref: ftpeach.c ftPe_Init_MotionStateTable) ----------------------------------------------
#define ST(ms, name, sm, mv, upd, intr, phys, map) [(ms) - MS_COUNT] = { { name, ms, -1, upd, intr, phys, map }, sm, mv }
static const MeleeStateDef kStates[PE_MS_SELFCOUNT] = {
    ST(PE_MS_FLOAT, "Float", PE_SM_FLOAT, MOVE_DEFAULT, float_anim, float_interrupt, float_phys, melee_coll_air),
    ST(PE_MS_FLOATFALLF, "FloatFallF", PE_SM_FLOATFALLF, MOVE_DEFAULT, floatfall_anim, NULL, floatfall_phys, melee_coll_air),
    ST(PE_MS_FLOATFALLB, "FloatFallB", PE_SM_FLOATFALLB, MOVE_DEFAULT, floatfall_anim, NULL, floatfall_phys, melee_coll_air),
    ST(PE_MS_FLOATATTACKAIRN, "FloatAttackAirN", SM_ATTACKAIRN + 0, MOVE_ATTACKAIRN, floatattack_anim, floatattack_interrupt,
       floatattack_phys, floatattack_coll),
    ST(PE_MS_FLOATATTACKAIRF, "FloatAttackAirF", SM_ATTACKAIRN + 1, MOVE_ATTACKAIRF, floatattack_anim, floatattack_interrupt,
       floatattack_phys, floatattack_coll),
    ST(PE_MS_FLOATATTACKAIRB, "FloatAttackAirB", SM_ATTACKAIRN + 2, MOVE_ATTACKAIRB, floatattack_anim, floatattack_interrupt,
       floatattack_phys, floatattack_coll),
    ST(PE_MS_FLOATATTACKAIRHI, "FloatAttackAirHi", SM_ATTACKAIRN + 3, MOVE_ATTACKAIRHI, floatattack_anim,
       floatattack_interrupt, floatattack_phys, floatattack_coll),
    ST(PE_MS_FLOATATTACKAIRLW, "FloatAttackAirLw", SM_ATTACKAIRN + 4, MOVE_ATTACKAIRLW, floatattack_anim,
       floatattack_interrupt, floatattack_phys, floatattack_coll),
    ST(PE_MS_ATTACKS4CLUB, "AttackS4Club", PE_SM_ATTACKS4_0, MOVE_ATTACKS4, attacks4_anim, attacks4_interrupt,
       phys_root_or_friction, attacks4_coll),
    ST(PE_MS_ATTACKS4PAN, "AttackS4Pan", PE_SM_ATTACKS4_1, MOVE_ATTACKS4, attacks4_anim, attacks4_interrupt,
       phys_root_or_friction, attacks4_coll),
    ST(PE_MS_ATTACKS4RACKET, "AttackS4Racket", PE_SM_ATTACKS4_2, MOVE_ATTACKS4, attacks4_anim, attacks4_interrupt,
       phys_root_or_friction, attacks4_coll),
    ST(PE_MS_SPECIALLW, "SpecialLw", PE_SM_SPECIALLW, MOVE_SPECIALLW, speciallw_anim, NULL, melee_phys_ground_friction,
       speciallw_coll),
    ST(PE_MS_SPECIALAIRLW, "SpecialAirLw", PE_SM_SPECIALLW, MOVE_SPECIALLW, specialairlw_anim, NULL, melee_phys_air_hitstun,
       specialairlw_coll),
    ST(PE_MS_SPECIALN, "SpecialN", PE_SM_SPECIALN, MOVE_SPECIALN, specialn_anim, NULL, melee_phys_ground_friction,
       specialn_coll),
    ST(PE_MS_SPECIALNHIT, "SpecialNHit", PE_SM_SPECIALNHIT, MOVE_SPECIALN, specialnhit_anim, NULL,
       melee_phys_ground_friction, specialnhit_coll),
    ST(PE_MS_SPECIALAIRN, "SpecialAirN", PE_SM_SPECIALAIRN, MOVE_SPECIALN, specialairn_anim, NULL, specialairn_phys,
       specialairn_coll),
    ST(PE_MS_SPECIALAIRNHIT, "SpecialAirNHit", PE_SM_SPECIALAIRNHIT, MOVE_SPECIALN, specialairnhit_anim, NULL,
       specialairnhit_phys, specialairnhit_coll),
    ST(PE_MS_SPECIALSSTART, "SpecialSStart", PE_SM_SPECIALSSTART, MOVE_SPECIALS, specialsstart_anim, NULL, specialsstart_phys,
       specialsstart_coll),
    ST(PE_MS_SPECIALSEND, "SpecialSEnd", PE_SM_SPECIALSEND, MOVE_SPECIALS, specialsend_anim, NULL, melee_phys_ground_friction,
       specialsend_coll),
    ST(PE_MS_SPECIALAIRSSTART, "SpecialAirSStart", PE_SM_SPECIALAIRSSTART, MOVE_SPECIALS, specialairsstart_anim, NULL,
       melee_phys_air_hitstun, specialairsstart_coll),
    ST(PE_MS_SPECIALAIRSEND_0, "SpecialAirSEnd_0", PE_SM_SPECIALAIRSEND_0, MOVE_SPECIALS, specialairsend_anim, NULL,
       melee_phys_air_hitstun, specialairsend_coll),
    ST(PE_MS_SPECIALAIRSEND_1, "SpecialAirSEnd_1", PE_SM_SPECIALAIRSEND_1, MOVE_SPECIALS, specialairsend_anim, NULL,
       melee_phys_air_hitstun, specialairsend_coll),
    ST(PE_MS_SPECIALAIRSJUMP, "SpecialAirSJump", PE_SM_SPECIALSJUMP, MOVE_SPECIALS, specialairsjump_anim, NULL,
       specialairsjump_phys, specialairsjump_coll),
    ST(PE_MS_SPECIALHISTART, "SpecialHiStart", PE_SM_SPECIALHISTART, MOVE_SPECIALHI, specialhistart_anim,
       specialhistart_interrupt, specialhistart_phys, specialhistart_coll),
    ST(PE_MS_SPECIALAIRHISTART, "SpecialAirHiStart", PE_SM_SPECIALAIRHISTART, MOVE_SPECIALHI, specialhistart_anim,
       specialhistart_interrupt, specialairhistart_phys, specialhistart_coll),
    ST(PE_MS_ITEMPARASOLOPEN, "ItemParasolOpen", PE_SM_ITEMPARASOLOPEN, MOVE_PARASOL, parasolopen_anim,
       parasolopen_interrupt, parasol_phys, parasolopen_coll),
    ST(PE_MS_ITEMPARASOLFALL, "ItemParasolFall", PE_SM_ITEMPARASOLFALL, MOVE_PARASOL, parasolfall_anim,
       parasolfall_interrupt, parasol_phys, parasolfall_coll),
};
#undef ST

// The fighter's own callbacks (MCB_SPECIAL ids)
static void callback(World *w, Entity *e, u32 id, Entity *other)
{
    (void)other;
    switch (id) {
    case MCB_PE_TOAD_HIT: toad_hit(w, e); break;
    case MCB_PE_TOAD_SPAWN: toad_spawn(w, e); H(e)->cb_accessory4 = MCB_NONE; break;   // accessory4_cb = NULL
    case MCB_PE_TOAD_SPORE: toad_spore(w, e); H(e)->cb_accessory4 = MCB_NONE; break;
    case MCB_PE_BOMBER_TOUCH: bomber_touch(w, e); break;
    case MCB_PE_SPAWN_VEG: spawn_veg(w, e); break;
    case MCB_PE_VEG_HIT: veg_hit(w, e); break;
    default: break;
    }
}

// --- Kirby's Peach copy (ref: ftKirby/ftkirbyspecialpeach.c) ---------------------------------------------------------------
// ftKb_MS_PeSpecialLw.. 449..452 (ftKb_SM_* 384.., FtMoveId_KbSpecialNPe 30)
#define KB_PE_ST(ms, name, upd, phys, map) { { name, pms_kb(ms), -1, upd, NULL, phys, map }, 384 + (ms) - PE_MS_SPECIALN, 30 }
#define pms_kb(ms) ((ms) - PE_MS_SPECIALN + KB_MS_PESPECIALLW)
const MeleeStateDef kMeleeKbPeachStates[4] = {
    KB_PE_ST(PE_MS_SPECIALN, "PeSpecialLw", specialn_anim, melee_phys_ground_friction, specialn_coll),
    KB_PE_ST(PE_MS_SPECIALNHIT, "PeSpecialLwHit", specialnhit_anim, melee_phys_ground_friction, specialnhit_coll),
    KB_PE_ST(PE_MS_SPECIALAIRN, "PeSpecialAirLw", specialairn_anim, specialairn_phys, specialairn_coll),
    KB_PE_ST(PE_MS_SPECIALAIRNHIT, "PeSpecialAirLwHit", specialairnhit_anim, specialairnhit_phys, specialairnhit_coll),
};
#undef pms_kb
#undef KB_PE_ST
const MeleeItemDef kMeleeKbPeachToad = {
    .kind = IT_KIRBY_PEACHTOAD, .name = "kirby_peachtoad", .states = kToadStates, .nstates = 2, .load_states = 2, .anim_frames = 1,
    .picked_up = toad_picked_up, .draw_anim = true, .draw_frame = toad_draw_frame,
};
const MeleeItemDef kMeleeKbPeachSpore = {
    .kind = IT_KIRBY_PEACHTOADSPORE, .name = "kirby_peachtoadspore", .states = kSporeStates, .nstates = 1, .load_states = 1,
    .dmg_dealt = spore_end, .clanked = spore_end, .hit_shield = spore_end, .absorbed = spore_end,
    .reflected = spore_reflected,
    .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE,
};
// ref: ftKb_SpecialNPe_8010C4D4 / 8010C560
void melee_kb_pe_enter(World *w, Entity *e) { special_n(w, e); }
void melee_kb_pe_enter_air(World *w, Entity *e) { special_air_n(w, e); }
// ref: ftKb_SpecialNPe_8010C3F4 (ftKb_SpecialN_800F19AC / 800F1A8C for Peach's hat): Toad goes
void melee_kb_pe_reset(World *w, Entity *e)
{
    Entity *t = toad_of(w, e);
    if (t) melee_item_destroy(w, t);   // it_802BDF40
}
void melee_kb_pe_callback(World *w, Entity *e, u32 id, Entity *other)
{
    switch (id) {
    case MCB_PE_TOAD_HIT:
    case MCB_PE_TOAD_SPAWN:
    case MCB_PE_TOAD_SPORE: callback(w, e, id, other); break;
    case MCB_PE_KB_TAKE_DMG: melee_kb_pe_reset(w, e); break;
    default: break;
    }
}

const MeleeSpecials kMeleeSpecialsPeach = {
    .states = kStates,
    .nstates = PE_MS_SELFCOUNT,
    .jump_aerial = jump_aerial,                         // ftPe_JumpAerial_Enter
    .state_override = melee_jumpaerial_override_rise,   // ftCo_JumpAerial_Phys_Cb
    .on_spawn = on_spawn,
    .attack_s4 = attack_s4,
    .on_death = on_spawn,   // ftPe_Init_OnDeath is what on_spawn does
    .float_gate = float_gate,
    .on_ground_motion = on_ground_motion,
    .on_landing = on_landing,
    .callback = callback,
    .special_n = special_n,
    .special_air_n = special_air_n,
    .special_s = special_s,
    .special_hi = special_hi,
    .special_air_hi = special_air_hi,
    .on_motion = on_motion,
    .script_op = script_op,
    .parasol_gate = parasol_gate,
    .special_air_s = special_air_s,
    .special_lw = special_lw,
    .special_air_lw = special_air_lw,
    .items = kPeachItems,
    .nitems = SM_ARRAY_COUNT(kPeachItems),
};
