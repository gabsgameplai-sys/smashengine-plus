// sm4sh_msc_sys_s4q.c — natives and rules of Pac-Man's specials (task PB-S4-PACMAN), bound from the Cemu systrace of his recordings
// (tests/sm4sh/sp_pacman_*.txt). Tried after the Mario file's and before the shared table, only for Pac-Man, so the other fighters'
// specials do not see them. Each binding names the recording that showed it; the facts are in research/sm4sh/claims.toml (sm4sh.pacman.*).
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_hit.h"
#include "sm4sh_item.h"
#include "sm4sh_msc.h"
#include "sm4sh_sound.h"
#include "sm4sh_status.h"
#include "sm4sh_weapon.h"

#define SYS(id, sel) (((u32)(id) << 16) | ((sel) & 0xFFFFu))

static f32 asf_q(u32 u)
{
    f32 f;
    memcpy(&f, &u, sizeof f);
    return f;
}

static u32 asu_q(f32 f)
{
    u32 u;
    memcpy(&u, &f, sizeof u);
    return u;
}

bool sm4sh_msc_s4q_fighter(const World *w, const Entity *e)
{
    if (!e || e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return false;
    return !strcmp(sm4sh_char(w, e)->base.name, "pacman");
}

// His own main lines of common statuses (pacman.mscsb scripts 2270 .. 2282): the landing out of a helpless fall (0x19), the knockdown's bound (0x4D),
// the ledge (0x73), death (0xB1), 0xA7, 0xC8 and 0xCD put down his up special's flags 0x2000007F / 81 / 82 (one Pac-Jump, its bounces, the
// trampoline's: SpecialHiStart makes a trampoline only with 0x82 down) and his int 0x10000085 (the ledge takes one off it if a Pac-Jump was on;
// 0xCD leaves it). Run as the status starts (the lines' first run; their loops do nothing more). 0xC9's (the trampoline's break): sm4sh_art_dhj.c.
void sm4sh_msc_s4q_status(World *w, Entity *e, s32 status)
{
    if (!sm4sh_msc_s4q_fighter(w, e)) return;
    if (status != 0x19 && status != 0x4D && status != 0x73 && status != 0xB1 && status != 0xA7 && status != 0xC8 && status != 0xCD) return;
    if (status == 0x73) {
        if (sm4sh_work_flag(w, e, 0x20000081u) || sm4sh_work_flag(w, e, 0x20000082u))
            sm4sh_work_int_set(w, e, 0x10000085u, sm4sh_work_int(w, e, 0x10000085u) - 1);
    } else if (status != 0xCD) sm4sh_work_int_set(w, e, 0x10000085u, 0);
    sm4sh_work_flag_set(w, e, 0x2000007Fu, false);
    sm4sh_work_flag_set(w, e, 0x20000081u, false);
    sm4sh_work_flag_set(w, e, 0x20000082u, false);
}

// Returns true with *ret set when this file binds the native (before the shared table).
bool sm4sh_msc_sys_s4q(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret)
{
    if (!sm4sh_msc_s4q_fighter(c->w, c->e)) return false;
    switch (SYS(id, n ? a[0] : 0)) {
    // KineticUtility's jump speed for a height and a gravity: the speed that rises that far under the gravity, sqrt(2 g h) + g / 2
    // (Pac-Jump: 39 up at 0.18 gives 3.83699894, 64.35 gives 4.9031076, 96.525 gives 5.98482847 in the game's own results,
    // sp_pacman_hi_bounce 383, 438, 517; claim sm4sh.pacman.jump-speed)
    case SYS(0x35, 3):
        if (n < 3) return false;
        {
            f32 h = asf_q(a[1]), g = asf_q(a[2]);
            *ret = asu_q(h > 0.0F && g > 0.0F ? sm_sqrtf(2.0F * g * h) + g * 0.5F : 0.0F);
        }
        return true;
    // StatusModule selector 0xD (the status's end, asked in a status's last tick): -1, as Mario's and the other fighters' specials answer
    // (sp_pacman_hi_air 395; claim sm4sh.msc.prev-status-end)
    case SYS(0x18, 0xD): *ret = 0xFFFFFFFFu; return true;
    // init_settings of a ground status of the move's own kinetic type 0x32 (the Bonus Fruit's cancel after an air hold): the gravity energy's
    // fall is gone (sp_pacman_n_air 558: the game's energy 1 reads 0 where the hold's -1.215 stood)
    case SYS(0x18, 5):
        if (n >= 3 && a[2] == 0x32 && c->e->situation == SM_GROUND) sm4sh_ext(c->e)->en[S4_KE_GRAVITY].speed[1] = 0.0F;
        return false;
    // --- the Power Pellet (claim sm4sh.pacman.pellet-steer; the pellet's side in sm4sh_art_dhj.c esa_*): 0x3EC its flight (his hold's start),
    // 0x3EE eaten (his move's end); 0x3ED / 0x3EF his own calls of the move's end and the jump out (nothing he reads) ---
    case SYS(0x21, 0x3EC): case SYS(0x21, 0x3EE):
        return sm4sh_artd_esa_owner(c->w, c->e, n ? a[0] : 0, ret);
    case SYS(0x21, 0x3ED): case SYS(0x21, 0x3EF): *ret = 0; return true;
    // --- the Bonus Fruit's cycle: 0x3E8 (), called by the hold's init and after each +1 of its charge count (WorkModule int 0x10000087, every
    // 12 ticks): the game's code plays the fruit's tone, Special_N01 (the Cherry) .. N08 (the Key), when the count reaches a fruit's step
    // (0, 1, 2, 4, 6, 8, 10, 12) and nothing at the others (sp_pacman_n_hit 387, 398, 410, 434, 458, 482, 506, 530, the calls at 422, 446 ..
    // silent; claim sm4sh.pacman.fruit-sound). Presentation only ---
    case SYS(0x21, 0x3E8): {
        static const s8 kFruitAt[13] = { 0, 1, 2, -1, 3, -1, 4, -1, 5, -1, 6, -1, 7 };
        const s32 k = sm4sh_work_int(c->w, c->e, 0x10000087u);
        if (k >= 0 && k < 13 && kFruitAt[k] >= 0) {
            const u32 se[2] = { 0x2716u, 0x0769002Cu + (u32)kFruitAt[k] };
            u32 r = 0;
            (void)sm4sh_sound_msc(c->w, c->e, (u32)sm4sh_char(c->w, c->e)->base.kind, 0x2716u, se, 2, &r);
        }
        (void)sm4sh_item_fruit_native(c->w, c->e, 0x3E8u);   // (the count's fruit in his hand: sm4sh_item.c)
        *ret = 0;
        return true;
    }
    // 0x3EB the hold's start: the fruit in his hand; 0x3EA the throw's release (SpecialN's frame 11); 0x3E9 the cancel: the fruit put away
    // (sp_pacman_fruit_charge 387 / 546, sp_pacman_fruit_straw 415; claims sm4sh.pacman.fruit-*)
    case SYS(0x21, 0x3EB): case SYS(0x21, 0x3EA): case SYS(0x21, 0x3E9):
        (void)sm4sh_item_fruit_native(c->w, c->e, a[0]);
        *ret = 0;
        return true;
    // AttackModule 0x271F (scale): the boxes' offsets from their joints (SpecialAirHiLoop's init after a trampoline bounce, 1.2 ^ bounces: the box
    // 0.6 ahead of and 3.6 over his joint where it was 0.5 / 3, sp_pacman_hi_bounce 438; 1.44 at 517; its end line sets 1 again); 0x273A the same
    // factor for something the probe does not show (the effects': presentation). Claim sm4sh.pacman.trampoline-box
    case SYS(0x2E, 0x271F):
        if (n >= 2) sm4sh_ext(c->e)->atk_scale = asf_q(a[1]) == 1.0F ? 0.0F : asf_q(a[1]);
        *ret = 1;
        return true;
    case SYS(0x2E, 0x273A): *ret = 0; return true;
    // ArticleModule remove (article): the eaten pellet (sp_pacman_s_hold 438 `20: 2712 0`)
    case SYS(0x20, 0x2712): *ret = n >= 2 && sm4sh_art_take(c->w, c->e, (s32)a[1]); return true;
    // his move (0x15D): AttackModule 0x271A (slot, damage): the dash's box from column 0xA (4) to 0xB (5) by its speed (420: 4.0); the joint turn
    // along the path (sys 0x27) is presentation; the ground's angle (sys 0x40 5: 0 on every recorded floor); a vector's length; his place set on
    // reaching the pellet (PostureModule 0x14 3); his z
    case SYS(0x2E, 0x271A):
        if (n >= 3 && a[1] < SM_HITBOXES && c->e->hit.hb[a[1]].state != SM_HB_OFF) c->e->hit.hb[a[1]].damage = asf_q(a[2]);
        *ret = 1;
        return true;
    // KineticModule on his stop energy (3) in his move: 0xF its acceleration (0.18 a tick toward the next point, kept each tick as Little Mac's,
    // claim sm4sh.s4m.stop-accel), 0x14 its limit (3); the shared table's speed (0x11)
    case SYS(0x10, 0xF):
        if (n < 3 || a[1] != S4_KE_STOP || sm4sh_cext(c->e)->status != 0x15D) return false;
        sm4sh_ext(c->e)->mw.stop_accel = asf_q(a[2]);
        *ret = 1;
        return true;
    case SYS(0x10, 0x14):
        if (n < 3 || a[1] != S4_KE_STOP || sm4sh_cext(c->e)->status != 0x15D) return false;
        sm4sh_ext(c->e)->en[S4_KE_STOP].limit[0] = asf_q(a[2]);
        sm4sh_ext(c->e)->en[S4_KE_STOP].limit[1] = n >= 4 && asf_q(a[3]) > 0.0F ? asf_q(a[3]) : -1.0F;
        *ret = 0;
        return true;
    // KineticModule 0x11 0 / 1 with 8: the speed the floor under him carries (his path's points move with it: script_2341); 0 on the recorded
    // stages' still floors (sp_pacman_s_hold 421 `11: 0 8 -> 0`; the sum's selector, not the stop energy's 0.8)
    case SYS(0x11, 0): case SYS(0x11, 1):
        if (n < 2 || a[1] != 8) return false;
        *ret = 0;
        return true;
    // the path's dots (EffectModule 0x17 move one, 6 remove one: presentation) and the floor's own move under a point (0x40 6 / 7: 0 on the
    // recorded still floors)
    case SYS(0x1C, 0x17): case SYS(0x1C, 6): *ret = 0; return true;
    case SYS(0x40, 6): case SYS(0x40, 7): *ret = asu_q(0.0F); return true;
    case SYS(0x27, 1): *ret = 0; return true;
    // GroundModule::is_touch(sides) in his move: the game's sides are 8 the floor, 1 the ceiling (the shared table's 1 / 8 swapped; the mech_ceil
    // scenarios' ceiling bumps read 1, his move along the floor 8: sp_pacman_s_hold 420 `1a: 2722 8 -> 1`); his move only, the shared table kept
    case SYS(0x1A, 0x2722): {
        if (n < 2 || sm4sh_cext(c->e)->status != 0x15D) return false;
        const Entity *f = c->e;
        u32 t = (f->situation == SM_GROUND ? 8u : 0u) | (f->coll.rwall_line >= 0 ? 2u : 0u) | (f->coll.lwall_line >= 0 ? 4u : 0u) |
                (f->coll.ceil_line >= 0 ? 1u : 0u);
        *ret = (t & a[1]) != 0;
        return true;
    }
    case SYS(0x40, 5): *ret = asu_q(0.0F); return true;
    case SYS(0x0A, 3): {
        f32 dx = n >= 2 ? asf_q(a[1]) : 0.0F, dy = n >= 3 ? asf_q(a[2]) : 0.0F;
        *ret = asu_q(sm_sqrtf(dx * dx + dy * dy));
        return true;
    }
    case SYS(0x15, 3): *ret = asu_q(c->e->posture.pos.z); return true;
    case SYS(0x14, 3):
        if (n >= 4) c->e->posture.pos = v3(asf_q(a[1]), asf_q(a[2]), asf_q(a[3]));
        *ret = 1;
        return true;
    default: return false;
    }
}
