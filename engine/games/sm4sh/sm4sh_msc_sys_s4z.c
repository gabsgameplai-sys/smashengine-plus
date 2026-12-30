// sm4sh_msc_sys_s4z.c — Zelda's up special (Farore's Wind), fitted to the Cemu recordings tests/sm4sh/sp_zelda_hi_*.txt (task R2-S4-YOSHIZELDA;
// claims sm4sh.zelda.hi-*). Her MSC (first 0x152): 0x154 the start (a standing motion, 20 ticks), 0x159 the vanish, 0x15A the reappearance
// (then Fall Special 0x10 or the Special Landing 0x19, which are the common statuses). The vanish and the reappearance are kinetic type 0x32:
// the speeds are the game's code's, not the MSC's.
#include <string.h>

#include "sm_env.h"

#include "sm4sh_fighters.h"
#include "sm4sh_msc.h"
#include "sm4sh_status.h"

#define SYS(id, sel) (((u32)(id) << 16) | ((sel) & 0xFFFFu))

static bool on_bit(const Sm4shExt *x, int i) { return (x->en_on >> i) & 1u; }

bool sm4sh_msc_s4z_fighter(const World *w, const Entity *e)
{
    if (!e || e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return false;
    return !strcmp(sm4sh_char(w, e)->base.name, "zelda");
}

// The up special's status of her now (7 the vanish, 8 the reappearance), or -1: only while her MSC runs the approximate special.
s32 sm4sh_msc_s4z_hi_status(const World *w, const Entity *e)
{
    if (!sm4sh_msc_s4z_fighter(w, e) || !sm4sh_msc_approx(w, e)) return -1;
    const s32 r = sm4sh_cext(e)->status - sm4sh_char(w, e)->msc_first;
    return r == 2 || r == 7 || r == 8 ? r : -1;
}

// The vanish's and the reappearance's energies (the kinetic change of both: sm4sh_change_kinetic). The vanish: the stop energy alone, the up special
// row's columns 8 + 9 (2.2 + 2: 4.2) along the stick's direction, straight up with it at rest, unbraked (sp_zelda_hi_up 400: (0, 4.2), sp_zelda_hi_fwd
// with the stick (1, 0.7): (3.44, 2.41)); the reappearance: that speed x column 11 (0.2) on the same energy (0.69, 0.43 at 419 of the second)
// and the vertical part losing a tenth a tick (sm4sh_msc_s4z_tick); claim sm4sh.zelda.hi-vanish.
void sm4sh_msc_s4z_hi_kinetic(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    const s32 r = sm4sh_msc_s4z_hi_status(w, e);
    if (r == 2) {   // the start in the air: the jump's rise goes on with the gravity of the up special row's column 2 (0.03), nothing else (sp_zelda_hi_air 400 ..:
                    // energy 1 0.44, 0.41, 0.38 ..; claim sm4sh.zelda.hi-air-start)
        if (e->situation != SM_AIR) return;
        x->en_on &= 1u << S4_KE_DAMAGE | 1u << S4_KE_ENV_WIND | 1u << S4_KE_JOSTLE | 1u << S4_KE_GRAVITY;
        for (int i = 0; i < S4_KE_COUNT; i++)
            if (!on_bit(x, i) && i != S4_KE_JOSTLE) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
        sm4sh_gravity_accel(e, sm4sh_work_float(w, e, 0x08000002u));
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
        return;
    }
    if (r == 8) {   // the reappearance: its scaling and vertical decay are the MSC's own (script_2292 / 2293 set energy 3 through sys 0x10 0x11); the air
                    // control stays off with the stick held and the horizontal speed loses the air friction a tick (sp_zelda_hi_fwd 421: 0.688 -> 0.676 ..)
        sm4sh_energy_enable(e, S4_KE_CONTROL, false);
        sm4sh_energy_enable(e, S4_KE_STOP, true);
        x->en[S4_KE_STOP].brake[0] = sm4sh_fp(w, e, SM4SH_FP_AIR_FRICTION);
        return;
    }
    f32 vx = 0.0F, vy = 0.0F;
    if (r == 7) {
        const f32 sx = x->pad.stick[0], sy = x->pad.stick[1], m = sm_sqrtf(sx * sx + sy * sy);
        const f32 sp = sm4sh_work_float(w, e, 0x08000008u) + sm4sh_work_float(w, e, 0x08000009u);
        if (m > 0.2F) vx = sp * sx / m, vy = sp * sy / m;
        else vy = sp;
        if (e->situation == SM_GROUND) sm4sh_set_situation(w, e, SM_AIR);
    }
    // (the gravity energy keeps its speed shown, off: sp_zelda_hi_air 420, energy 1 -0.16 through the vanish)
    x->en_on &= 1u << S4_KE_DAMAGE | 1u << S4_KE_ENV_WIND | 1u << S4_KE_JOSTLE;
    for (int i = 0; i < S4_KE_COUNT; i++)
        if (i != S4_KE_JOSTLE && i != S4_KE_GRAVITY) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
    sm4sh_energy_reset(w, e, S4_KE_STOP, S4_ENERGY_OWN, vx, vy);
    x->en[S4_KE_STOP].speed[0] = vx;
    x->en[S4_KE_STOP].speed[1] = vy;
    x->en[S4_KE_STOP].brake[0] = 0.0F;
    sm4sh_energy_enable(e, S4_KE_STOP, true);
}

// Each tick of the reappearance the air control is off (the stick held moves nothing: sp_zelda_hi_fwd 420 ..).
void sm4sh_msc_s4z_tick(World *w, Entity *e)
{
    const s32 r = sm4sh_msc_s4z_hi_status(w, e);
    if (r == 8) sm4sh_energy_enable(e, S4_KE_CONTROL, false);
    if (r == 2 && e->situation == SM_AIR) sm4sh_gravity_accel(e, sm4sh_work_float(w, e, 0x08000002u));   // (the start's gravity is the row's column 2, 0.03)
}

bool sm4sh_msc_sys_s4z(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret)
{
    Entity *e = c->e;
    if (!sm4sh_msc_s4z_fighter(c->w, e)) return false;
    switch (id) {
    // the vanish's init (`18: 5 -1 0x32 7`) leaves the floor at once (sp_zelda_hi_up 400: ground false)
    case SYS(0x18, 5):
        if (n >= 9 && a[1] == 0xFFFFFFFFu && a[2] == 0x32 && sm4sh_msc_s4z_hi_status(c->w, e) == 7 && e->situation == SM_GROUND)
            sm4sh_set_situation(c->w, e, SM_AIR);
        return false;
    default:
        return false;
    }
}
