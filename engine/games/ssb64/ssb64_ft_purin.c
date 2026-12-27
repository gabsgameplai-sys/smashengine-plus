// ssb64_ft_purin.c — Jigglypuff's own special statuses: Pound (special N, ground and air), Sing (special HI) and
// Rest (special LW). Each is its motion's script (the hitboxes, the sleep element of the song, the intangible
// sleeping of Rest) with a ground and an air status that switch into one another at the same animation frame.
// What a Sing puts to sleep is FuraSleep (ssb64_guard.c). The sing's effect (ftPurinSpecialHiProcUpdate, polling
// script flag 1) is presentation: it reads the script's flag events (ssb64_effect.h SSB64_EV_FLAG).
// ref: src/ft/ftchar/ftpurin/ftpurinspecialn.c, ftpurinspecialhi.c, ftpurinspeciallw.c, ftpurin.h, ftpurinstatus.h
#include "ssb64_effect.h"
#include "ssb64_env.h"
#include "ssb64_math.h"
#include "ssb64_states.h"

enum {
    PURIN_SPECIALN = 230, PURIN_SPECIALAIRN, PURIN_SPECIALHI, PURIN_SPECIALAIRHI, PURIN_SPECIALLW, PURIN_SPECIALAIRLW,
};

// ref: ftpurin.h FTPURIN_POUND_*
#define POUND_VEL_BASE 65.0F
#define POUND_VEL_MUL 0.92F

#define LR(e) S64_LR(e)
#define FLAG(e, i) S64_FLAG(e, i)
// The statuses' preserve flags (FTPURIN_SPECIAL*_STATUS_FLAGS; TEXTUREPART is presentation)
#define PF_N (SSB64_PRESERVE_HITSTATUS | SSB64_PRESERVE_COLANIM)
#define PF_HI (SSB64_PRESERVE_HITSTATUS | SSB64_PRESERVE_EFFECT | SSB64_PRESERVE_COLANIM | SSB64_PRESERVE_HIT)
#define PF_LW PF_N

// --- special N: Pound (ref: ftpurinspecialn.c) ----------------------------------------------------------

// ref: ftPurinSpecialNGetAngle: the stick's height (a dead zone of 10, at most 50) as up to 20 degrees
static f32 n_get_angle(s32 stick_y)
{
    s32 t = s64_iabs(stick_y);
    if (t > 50) t = 50;
    t -= 10;
    if (t < 0) t = 0;
    if (stick_y < 0) t = -t;
    return F_CLC_DTOR32((f32)(t * 20) / 40.0F);
}

// ref: ftPurinSpecialAirNProcPhysics: the script's flag 1 launches the air pound along the stick's angle (65 a
// frame); then flag 2 picks the slow-down (0: friction and gravity, 1: x0.92, 2: ordinary drift)
static void n_air_physics(World *w, Entity *e)
{
    Vec3 *va = &S64_VEL_AIR(e);
    if (FLAG(e, 1) != 0) {
        FLAG(e, 1) = 0;
        S64_PASSIVE(e)->purin.unk_0x0++;
        f32 angle = n_get_angle(S64_STICK_Y(e));
        va->y = __sinf(angle) * POUND_VEL_BASE;
        va->x = __cosf(angle) * (f32)LR(e) * POUND_VEL_BASE;
    }
    switch (FLAG(e, 2)) {
    case 0: ssb64s_phys_air_friction(w, e); break;
    case 1: va->y *= POUND_VEL_MUL; va->x *= POUND_VEL_MUL; break;
    case 2: ssb64s_phys_air_drift_fastfall(w, e); break;
    default: break;
    }
}

// ref: ftPurinSpecialNProcMap / ftPurinSpecialNSwitchStatusAir: stops at an edge, never falls off it
static void n_map(World *w, Entity *e)
{
    if (ssb64s_map_on_edge(w, e)) return;
    ssb64s_set_air(e);
    ssb64_set_status(w, e, PURIN_SPECIALAIRN, S64_ANIM_FRAME(e), 1.0F, PF_N);
    ssb64s_clamp_air_x_max(w, e);
}
// ref: ftPurinSpecialAirNProcMap / ftPurinSpecialAirNSwitchStatusGround
static void n_air_map(World *w, Entity *e)
{
    if (!(ssb64_env_air(w, e, 0) & SM_ENV_LANDED)) return;
    ssb64s_set_ground(e);
    ssb64_set_status(w, e, PURIN_SPECIALN, S64_ANIM_FRAME(e), 1.0F, PF_N);
}

// ref: ftPurinSpecialNInitStatusVars, ftPurinSpecialNSetStatus / ftPurinSpecialAirNSetStatus
static void n_init_vars(Entity *e) { FLAG(e, 0) = FLAG(e, 1) = FLAG(e, 2) = 0; }
static void n_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, PURIN_SPECIALN, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    n_init_vars(e);
    ssb64_play_anim_events(w, e);
}
static void n_air_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, PURIN_SPECIALAIRN, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    n_init_vars(e);
    ssb64_play_anim_events(w, e);
}

// --- special HI: Sing (ref: ftpurinspecialhi.c) ---------------------------------------------------------

// ref: ftPurinSpecialHiProcUpdate (the effect it makes at flag 1 is presentation)
static void hi_update(World *w, Entity *e)
{
    if (e->sm.id == PURIN_SPECIALHI) ssb64s_anim_end_wait(w, e);
    else ssb64s_anim_end_fall(w, e);
}
// ref: ftPurinSpecialHiProcMap / ...SwitchStatusAir
static void hi_map(World *w, Entity *e)
{
    if (ssb64s_map_on_edge(w, e)) return;
    ssb64s_set_air(e);
    ssb64_set_status(w, e, PURIN_SPECIALAIRHI, S64_ANIM_FRAME(e), 1.0F, PF_HI);
    ssb64s_clamp_air_x_max(w, e);
}
// ref: ftPurinSpecialAirHiProcMap / ...SwitchStatusGround
static void hi_air_map(World *w, Entity *e)
{
    if (!(ssb64_env_air(w, e, 0) & SM_ENV_LANDED)) return;
    ssb64s_set_ground(e);
    ssb64_set_status(w, e, PURIN_SPECIALHI, S64_ANIM_FRAME(e), 1.0F, PF_HI);
}
// ref: ftPurinSpecialHiSetStatus / ftPurinSpecialAirHiSetStatus
static void hi_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, PURIN_SPECIALHI, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
}
static void hi_air_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, PURIN_SPECIALAIRHI, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
}

// --- special LW: Rest (ref: ftpurinspeciallw.c) ---------------------------------------------------------

// ref: ftPurinSpecialLwProcMap (mpCommonProcFighterOnFloor: it runs off an edge) / ...SwitchStatusAir
static void lw_map(World *w, Entity *e)
{
    if (ssb64_env_ground(w, e, SM_EDGE_RUN_OFF)) return;
    ssb64s_set_air(e);
    ssb64_set_status(w, e, PURIN_SPECIALAIRLW, S64_ANIM_FRAME(e), 1.0F, PF_LW);
    ssb64s_clamp_air_x_max(w, e);
}
// ref: ftPurinSpecialAirLwProcMap / ...SwitchStatusGround
static void lw_air_map(World *w, Entity *e)
{
    if (!(ssb64_env_air(w, e, 0) & SM_ENV_LANDED)) return;
    ssb64s_set_ground(e);
    ssb64_set_status(w, e, PURIN_SPECIALLW, S64_ANIM_FRAME(e), 1.0F, PF_LW);
}
// ref: ftPurinSpecialLwSetStatus / ftPurinSpecialAirLwSetStatus
static void lw_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, PURIN_SPECIALLW, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
}
static void lw_air_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, PURIN_SPECIALAIRLW, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
}

// --- the table (ref: ftpurinstatus.h dFTPurinSpecialStatusDescs) ------------------------------------------
#define S(id, name, upd, intr, phys, map) [id - SSB64_ST_SPECIALSTART] = { name, id, -1, upd, intr, phys, map }
static const StateDef kPurinStates[] = {
    S(PURIN_SPECIALN, "SpecialN", ssb64s_anim_end_wait, NULL, ssb64s_phys_ground_transn, n_map),
    S(PURIN_SPECIALAIRN, "SpecialAirN", ssb64s_anim_end_fall, NULL, n_air_physics, n_air_map),
    S(PURIN_SPECIALHI, "SpecialHi", hi_update, NULL, ssb64s_phys_ground_friction, hi_map),
    S(PURIN_SPECIALAIRHI, "SpecialAirHi", hi_update, NULL, ssb64s_phys_air_friction, hi_air_map),
    S(PURIN_SPECIALLW, "SpecialLw", ssb64s_anim_end_wait, NULL, ssb64s_phys_ground_friction, lw_map),
    S(PURIN_SPECIALAIRLW, "SpecialAirLw", ssb64s_anim_end_fall, NULL, ssb64s_phys_air_friction, lw_air_map),
};

const StateDef *ssb64_purin_state(s32 status)
{
    s32 k = status - SSB64_ST_SPECIALSTART;
    if (k < 0 || k >= SM_ARRAY_COUNT(kPurinStates) || !kPurinStates[k].name) return NULL;
    return &kPurinStates[k];
}

// The common special gates' per-fighter entries (ref: dFTCommonSpecial*StatusList[nFTKindPurin]).
bool ssb64_purin_special(World *w, Entity *e, s32 which, bool enter)
{
    switch (which) {
    case SSB64_SPECIAL_N: if (enter) n_set(w, e); return true;
    case SSB64_SPECIAL_AIR_N: if (enter) n_air_set(w, e); return true;
    case SSB64_SPECIAL_HI: if (enter) hi_set(w, e); return true;
    case SSB64_SPECIAL_AIR_HI: if (enter) hi_air_set(w, e); return true;
    case SSB64_SPECIAL_LW: if (enter) lw_set(w, e); return true;
    case SSB64_SPECIAL_AIR_LW: if (enter) lw_air_set(w, e); return true;
    default: return false;
    }
}
