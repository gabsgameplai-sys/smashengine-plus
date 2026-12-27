// melee_specials.c — the per-fighter dispatch (melee_specials.h): which fighter's code runs, the
// special-move inputs and gates the common states run, and the fighter's own state table.
#include "melee_specials.h"
#include "melee_itco.h"
#include "melee_ft_masterhand.h"
#include "melee_hybrid.h"
#include "melee_kirby.h"

#include <stdio.h>

#include "melee_env.h"
#include "melee_ft_tmpl.h"
#include "melee_ft_yoshi.h"

#define IN(e) (&melee_ext(e)->in)
#define LSX(e) (IN(e)->lstick[0][0])
#define LSY(e) (IN(e)->lstick[0][1])
#define PAD_B (1u << 9)

// --- the rows ----------------------------------------------------------------------------------------

const MeleeSpecials *melee_specials_for(s32 kind)
{
    // the approximate specials (melee_ft_tmpl.h), which may extend the fighter's own row below
    const MeleeSpecials *t = melee_tmpl_specials(kind);
    if (t) return t;
    switch (kind) {
    case MELEE_FT_MARS: return &kMeleeSpecialsMars;
    case MELEE_FT_EMBLEM: return &kMeleeSpecialsEmblem;
    case MELEE_FT_CAPTAIN: return &kMeleeSpecialsCaptain;
    case MELEE_FT_GANON: return &kMeleeSpecialsGanon;
    case MELEE_FT_PURIN: return &kMeleeSpecialsPurin;
    case MELEE_FT_PEACH: return &kMeleeSpecialsPeach;
    case MELEE_FT_KIRBY: return &kMeleeSpecialsKirby;
    case MELEE_FT_NESS: return &kMeleeSpecialsNess;
    case MELEE_FT_MEWTWO: return &kMeleeSpecialsMewtwo;
    case MELEE_FT_GAMEWATCH: return &kMeleeSpecialsGamewatch;
    case MELEE_FT_FOX: return &kMeleeSpecialsFox;
    case MELEE_FT_FALCO: return &kMeleeSpecialsFalco;
    case MELEE_FT_SEAK: return &kMeleeSpecialsSeak;
    case MELEE_FT_ZELDA: return &kMeleeSpecialsZelda;
    case MELEE_FT_SAMUS: return &kMeleeSpecialsSamus;
    case MELEE_FT_KOOPA: return &kMeleeSpecialsKoopa;
    case MELEE_FT_PIKACHU: return &kMeleeSpecialsPikachu;
    case MELEE_FT_PICHU: return &kMeleeSpecialsPichu;
    case MELEE_FT_MARIO: return &kMeleeSpecialsMario;
    case MELEE_FT_DRMARIO: return &kMeleeSpecialsDrMario;
    case MELEE_FT_LUIGI: return &kMeleeSpecialsLuigi;
    case MELEE_FT_DONKEY: return &kMeleeSpecialsDonkey;
    case MELEE_FT_LINK: return &kMeleeSpecialsLink;
    case MELEE_FT_CLINK: return &kMeleeSpecialsCLink;
    case MELEE_FT_POPO: return &kMeleeSpecialsPopo;
    case MELEE_FT_NANA: return &kMeleeSpecialsNana;
    case MELEE_FT_YOSHI: return &kMeleeSpecialsYoshi;
    case MELEE_FT_MASTERHAND: return &kMeleeSpecialsMasterHand;
    case MELEE_FT_CRAZYHAND: return &kMeleeSpecialsCrazyHand;
    default: return NULL;
    }
}

const MeleeItemDef *melee_specials_item(s32 item_kind)
{
    if (item_kind >= 0 && item_kind < MELEE_ITCO_ARTS) return melee_itco_def(item_kind);   // the common items (melee_itco.c)
    if (item_kind == IT_STAGE_YAKU) return &kMeleeYaku;
    if (item_kind == IT_GREATFOX_LASER) return &kMeleeGreatFoxLaser;
    if (item_kind == IT_ARWING_LASER) return &kMeleeArwingLaser;
    for (s32 kind = 0; kind <= MELEE_FT_CRAZYHAND; kind++) {
        const MeleeSpecials *sp = melee_specials_for(kind);
        for (s32 k = 0; sp && k < sp->nitems; k++)
            if (sp->items[k] && sp->items[k]->kind == item_kind) return sp->items[k];
    }
    return NULL;
}

const MeleeStateDef *melee_state_def_for(const World *w, const Entity *e, s32 msid)
{
    const MeleeSpecials *sp = melee_specials(w, e);
    if (sp) {
        if (msid >= MS_COUNT) {
            if (sp->state_lookup) {
                const MeleeStateDef *d = sp->state_lookup(msid);
                if (d) return d;
            }
            s32 i = msid - MS_COUNT;
            if (i < sp->nstates && sp->states[i].base.name) return &sp->states[i];
            return sp->state_more ? sp->state_more(msid) : NULL;
        }
        if (sp->state_override) {
            const MeleeStateDef *d = sp->state_override(msid);
            if (d) return d;
        }
    }
    return melee_state_def(msid);
}

void melee_specials_callback(World *w, Entity *e, u32 id, Entity *other)
{
    const MeleeSpecials *sp = melee_specials(w, e);
    if (sp && sp->callback) sp->callback(w, e, id, other);
    else if (sim_warn_once(w, MELEE_WARN_FEATURE | 0x500 | (id & 0xFF)))
        fprintf(stderr, "melee: callback %u has no fighter code\n", id);
}

const MeleeStateDef *melee_specials_common_state_def(s32 msid)
{
    const MeleeStateDef *d = melee_fallspecial_state_def(msid);
    if (!d) d = melee_damage_song_state_def(msid);
    if (!d) d = melee_capturecaptain_state_def(msid);
    if (!d) d = melee_capturekoopa_state_def(msid);
    if (!d) d = melee_capturekirby_state_def(msid);
    if (!d) d = melee_capturemewtwo_state_def(msid);
    if (!d) d = melee_capturemh_state_def(msid);
    if (!d) d = melee_capturech_state_def(msid);
    if (!d) d = melee_bury_state_def(msid);
    if (!d) d = melee_ice_state_def(msid);
    if (!d) d = melee_wall_state_def(msid);
    if (!d) d = ys_yoshiegg_state_def(msid);
    return d;
}

// --- inputs (ref: fighter.c:Fighter_UnkIncrementCounters_8006ABEC, in procInput after the smash
// charge; not during hitlag) ---------------------------------------------------------------------------

static void count(u8 *c, bool now)
{
    if (now) *c = 0;
    else if (*c < 255) (*c)++;
}

void melee_input_special_counters(World *w, Entity *e)
{
    MeleeInput *in = IN(e);
    bool b = (in->pressed & PAD_B) != 0;
    f32 x218 = CD(w, x218), x21C = CD(w, x21C);
    if (melee_jump_input(w, e)) {                                        // ftCo_Jump_GetInput
        in->prev_jump = in->since_sp[MELEE_SINCE_JUMP];
        in->since_sp[MELEE_SINCE_JUMP] = 0;
    } else if (in->since_sp[MELEE_SINCE_JUMP] < 255) {
        in->since_sp[MELEE_SINCE_JUMP]++;
    }
    if (b && LSY(e) >= x21C) {                                           // ftCo_800D6928
        in->prev_hi = in->since_sp[MELEE_SINCE_HI];
        in->since_sp[MELEE_SINCE_HI] = 0;
    } else if (in->since_sp[MELEE_SINCE_HI] < 255) {
        in->since_sp[MELEE_SINCE_HI]++;
    }
    count(&in->since_sp[MELEE_SINCE_LW], b && LSY(e) < -x21C);           // ftCo_800D688C
    count(&in->since_sp[MELEE_SINCE_S], b && sm_absf(LSX(e)) >= x218);   // ftCo_SpecialS_HasInput
    count(&in->since_sp[MELEE_SINCE_N], b && sm_absf(LSX(e)) < x218 && sm_absf(LSY(e)) < x21C);   // ftCo_800D67C4
}

// --- gates -------------------------------------------------------------------------------------------

// ref: ftCo_Attack100.c:ftCo_800D6824
bool melee_gate_special_n(World *w, Entity *e)
{
    const MeleeSpecials *sp = melee_specials(w, e);
    if (!sp || !sp->special_n || IN(e)->since_sp[MELEE_SINCE_N] != 0) return false;
    melee_hybrid_hint(w, e, SM_HYG_NEUTRAL_B);
    sp->special_n(w, e);
    melee_hybrid_hint(w, e, 0);
    return true;
}

// ref: ftCo_Attack100.c:ftCo_800D68C0
bool melee_gate_special_lw(World *w, Entity *e)
{
    const MeleeSpecials *sp = melee_specials(w, e);
    if (!sp || !sp->special_lw || IN(e)->since_sp[MELEE_SINCE_LW] != 0) return false;
    melee_hybrid_hint(w, e, SM_HYG_DOWN_B);
    sp->special_lw(w, e);
    melee_hybrid_hint(w, e, 0);
    return true;
}

// ref: ftCo_Attack100.c:ftCo_Attack100_CheckInput (up special from the ground)
bool melee_gate_special_hi(World *w, Entity *e)
{
    const MeleeSpecials *sp = melee_specials(w, e);
    if (!sp || !sp->special_hi || IN(e)->since_sp[MELEE_SINCE_HI] != 0) return false;
    melee_hybrid_hint(w, e, SM_HYG_UP_B);
    sp->special_hi(w, e);
    melee_hybrid_hint(w, e, 0);
    return true;
}

// ref: ftCo_Attack100.c:ftCo_800D69C4 (the up special of the meteor cancel: a fresh input only, and, with `lockout` (Melee's own),
// not one that came fewer than x1C frames after the one before)
bool melee_gate_special_air_hi(World *w, Entity *e, bool lockout)
{
    const MeleeSpecials *sp = melee_specials(w, e);
    if (!sp || !sp->special_hi || !sp->special_air_hi) return false;
    if (IN(e)->since_sp[MELEE_SINCE_HI] != 0 || (lockout && (s32)IN(e)->prev_hi < CD(w, x1C))) return false;
    melee_hybrid_hint(w, e, SM_HYG_UP_B);
    sp->special_air_hi(w, e);
    melee_hybrid_hint(w, e, 0);
    return true;
}

// ref: ftCo_SpecialS.c:ftCo_SpecialS_CheckInput (turn to the stick; the ground speed kept is
// specials_ground_speed_retention)
bool melee_gate_special_s(World *w, Entity *e)
{
    const MeleeSpecials *sp = melee_specials(w, e);
    if (!sp || !sp->special_s || IN(e)->since_sp[MELEE_SINCE_S] != 0) return false;
    if (LSX(e) * (f32)e->posture.facing < -CD(w, x220)) melee_update_facing(e);
    f32 *gv = &e->kin.ch[KIN_SELF_GROUND].x;
    *gv += -(*gv * (1.0F - ATTR(w, e, specials_ground_speed_retention))) * melee_env_friction_mul(w, e);
    melee_hybrid_hint(w, e, SM_HYG_SIDE_B);
    sp->special_s(w, e);
    melee_hybrid_hint(w, e, 0);
    return true;
}

// ref: ftCo_SpecialAir.c:ftCo_SpecialAir_CheckInput (a neutral special can turn the fighter: the
// "B-reverse", when the stick crossed to the back within x224 frames)
bool melee_gate_special_air(World *w, Entity *e)
{
    MeleeInput *in = IN(e);
    if (!(in->pressed & PAD_B)) return false;
    const MeleeSpecials *sp = melee_specials(w, e);
    f32 x21C = CD(w, x21C);
    if (LSY(e) >= x21C) {
        if (!sp || !sp->special_air_hi) return false;
        melee_hybrid_hint(w, e, SM_HYG_UP_B);
        sp->special_air_hi(w, e);
        melee_hybrid_hint(w, e, 0);
        return true;
    }
    if (LSY(e) <= -x21C) {
        if (!sp || !sp->special_air_lw) return false;
        melee_hybrid_hint(w, e, SM_HYG_DOWN_B);
        sp->special_air_lw(w, e);
        melee_hybrid_hint(w, e, 0);
        return true;
    }
    if (sm_absf(LSX(e)) >= CD(w, x218)) {
        if (!sp || !sp->special_air_s) return false;
        if (LSX(e) * (f32)e->posture.facing < -CD(w, x220)) melee_update_facing(e);
        melee_hybrid_hint(w, e, SM_HYG_SIDE_B);
        sp->special_air_s(w, e);
        melee_hybrid_hint(w, e, 0);
        return true;
    }
    if (!sp || !sp->special_air_n) return false;
    if ((s32)in->dur_lx < CD(w, x224) &&
        ((e->posture.facing == -1 && in->x2228_b7 == 1) || (e->posture.facing == 1 && in->x2228_b7 == 0)))
        e->posture.facing = -e->posture.facing;
    melee_hybrid_hint(w, e, SM_HYG_NEUTRAL_B);
    sp->special_air_n(w, e);
    melee_hybrid_hint(w, e, 0);
    return true;
}

// --- ground/air switches of a move (ref: ftCommon/inlines.h) ------------------------------------------

void melee_ground_to_air(World *w, Entity *e, s32 msid, u32 mflags)
{
    melee_to_air(e);   // ftCommon_8007D5D4
    melee_change_motion(w, e, msid, mflags, melee_ext(e)->anim_frame, 1.0F, 0.0F);
}

void melee_air_to_ground(World *w, Entity *e, s32 msid, u32 mflags)
{
    melee_land_from_air(w, e);   // ftCommon_8007D7FC
    melee_change_motion(w, e, msid, mflags, melee_ext(e)->anim_frame, 1.0F, 0.0F);
}
