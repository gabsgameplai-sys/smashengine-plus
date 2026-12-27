// melee_damage_song.c — sleep from a nap or sleep hit, as Jigglypuff's Sing puts its victims
// (ref: melee src/melee/ft/kinds/ftCommon/ftCo_DamageSong.c): DamageSong (falling asleep),
// DamageSongWait (asleep), DamageSongRv (waking up). The sleep lasts a grab-like timer that time
// and mashing run down.
#include "melee_specials.h"

enum { MS_DAMAGESONG = 297, MS_DAMAGESONGWAIT = 298, MS_DAMAGESONGRV = 299, MS_DAMAGEBIND = 300 };
// ftCo_SM_FuraSleepStart / Loop / End
enum { SM_FURAFURA = 205, SM_FURASLEEPSTART = 206, SM_FURASLEEPLOOP = 207, SM_FURASLEEPEND = 208 };

// ref: ftCo_DamageSong.c inlineA0: percent, handicap and standing, longer for sleep (x644). The
// handicap (9) and standing (first) are the probe's matches', as for grabs (claim
// melee.grab.timer).
static f32 sleep_time(const World *w, const Entity *e, bool sleep)
{
    const s32 handicap = 9, standing = 0;
    f32 t = (e->fighter.percent * CD(w, x638)) +
            ((CD(w, x628) * (CD(w, x62C) - (f32)handicap)) + CD(w, x624) +
             CD(w, x630) * (CD(w, x634) - (f32)(standing + 1)));
    if (sleep) t *= CD(w, x644);
    return t;
}

// ref: ftCo_800C318C (ftCo_ReleaseItemAndVictim: no items; a held fighter isn't released here)
void melee_damage_song_enter(World *w, Entity *e, bool sleep)
{
    melee_change_motion(w, e, MS_DAMAGESONG, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_grab_init(e, sleep_time(w, e, sleep));   // ftCommon_InitGrab(fp, 0, ...)
}

// --- DamageBind: the stun of the Disable element (Mewtwo's down B), ref: ftCo_DamageBind.c ------------------

// ref: ftCo_DamageBind.c:commonCall: ftCommon_InitGrab(fp, 0, percent * released_inputs + x65C * (x660 - handicap) + x658 +
// x664 * (pressed_inputs - (standing + 1))), handicap 9 and standing 0 as the grabs' (claim melee.grab.timer)
static f32 bind_time(const World *w, const Entity *e)
{
    const s32 handicap = 9, standing = 0;
    return (e->fighter.percent * CD(w, released_inputs)) +
           ((CD(w, x65C) * (CD(w, x660) - (f32)handicap)) + CD(w, x658) +
            CD(w, x664) * (CD(w, pressed_inputs) - (f32)(standing + 1)));
}

// ref: ftCo_DamageBind.c:ftCo_800C44CC: a Disable hit stuns unless the fighter's move word (x2071's high nibble) says 5, 9, 11
// or 12; on the ground the stun is DamageBind, in the air DamageFall (ftCo_800C4550). True when it handled the hit.
bool melee_damage_bind_try(World *w, Entity *e)
{
    if (melee_ext(e)->h.element != MELEE_EL_DISABLE) return false;
    switch ((melee_ms_x2070(w, e) >> 20) & 0xF) {
    case 5: case 9: case 11: case 12: return false;
    default: break;
    }
    // ftCo_ReleaseItemAndVictim: no items; a held fighter isn't released here (as DamageSong)
    if (e->situation == SM_AIR) {
        melee_damagefall_enter(w, e);   // ftCo_80090780
    } else {
        melee_change_motion(w, e, MS_DAMAGEBIND, MF_NONE, 0.0F, 1.0F, 0.0F);
        melee_grab_init(e, bind_time(w, e));
    }
    return true;
}

// ref: ftCo_DamageBind_Anim: the timer runs down by x670 a frame and by x674 a mash
static void bind_anim(World *w, Entity *e)
{
    MeleeHit *h = &melee_ext(e)->h;
    h->grab_timer -= CD(w, x670);
    melee_grab_mash(w, e, CD(w, x674));
    if (h->grab_timer <= 0.0F) melee_wait_enter(w, e, 0.0F);   // ft_8008A2BC
}

static void rv_enter(World *w, Entity *e) { melee_change_motion(w, e, MS_DAMAGESONGRV, MF_NONE, 0.0F, 1.0F, 0.0F); }

// ref: ftCo_DamageSong.c inlineB0: the timer runs down by x63C a frame and by x640 a mash
static bool wake(World *w, Entity *e)
{
    MeleeHit *h = &melee_ext(e)->h;
    h->grab_timer -= CD(w, x63C);
    melee_grab_mash(w, e, CD(w, x640));
    if (h->grab_timer <= 0.0F) {
        rv_enter(w, e);
        return true;
    }
    return false;
}

// ref: ftCo_DamageSong_Anim, ftCo_800C3390
static void song_anim(World *w, Entity *e)
{
    if (!wake(w, e) && !melee_anim_remaining(e))
        melee_change_motion(w, e, MS_DAMAGESONGWAIT, MF_SKIP_MAT_ANIM | (1u << 12), 0.0F, 1.0F, 0.0F);
}

static void songwait_anim(World *w, Entity *e) { wake(w, e); }

static void songrv_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);
}

const MeleeStateDef *melee_damage_song_state_def(s32 msid)
{
#define D(id, name, sm, anim)                                                                                     \
    case id: {                                                                                                  \
        static const MeleeStateDef s = { { name, id, -1, anim, NULL, melee_phys_ground_friction, melee_coll_teeter }, \
                                         sm, MOVE_DEFAULT };                                                     \
        return &s;                                                                                              \
    }
    switch (msid) {
    D(MS_DAMAGESONG, "DamageSong", SM_FURASLEEPSTART, song_anim)
    D(MS_DAMAGESONGWAIT, "DamageSongWait", SM_FURASLEEPLOOP, songwait_anim)
    D(MS_DAMAGESONGRV, "DamageSongRv", SM_FURASLEEPEND, songrv_anim)
    D(MS_DAMAGEBIND, "DamageBind", SM_FURAFURA, bind_anim)
    default:
        return NULL;
    }
#undef D
}
