// sm4sh_msc_sys_s4v.c — natives and rules of Villager's specials (task PB-S4-VILLAGER), bound from the Cemu systrace of the recordings
// tests/sm4sh/sp_murabito_*.txt. Tried after the Mario file's and before the shared table, only for Villager, so the other fighters'
// scripts do not see them. Each binding names the recording that showed it; the claims are in research/sm4sh/claims.toml (sm4sh.murabito.*).
#include <math.h>
#include <string.h>

#include "sm_env.h"

#include "sm4sh_fighters.h"
#include "sm4sh_hit.h"
#include "sm4sh_item.h"
#include "sm4sh_msc.h"
#include "sm4sh_status.h"
#include "sm4sh_weapon.h"

#define SYS(id, sel) (((u32)(id) << 16) | ((sel) & 0xFFFFu))

bool sm4sh_msc_s4v_fighter(const World *w, const Entity *e)
{
    if (!e || e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return false;
    return !strcmp(sm4sh_char(w, e)->base.name, "murabito");
}

// The Pocket's catch ends its intangibility (sys 0x29 0x2712 (0xB, 0)) from the store (0x158): the motion goes on but its window does not apply
// (intangible through the pull 402 .. 406, normal 407 .. 411: sp_murabito_n_laser_*). Cleared out of the two statuses.
bool sm4sh_msc_s4v_xlu_off(World *w, Entity *e)
{
    if (!sm4sh_msc_s4v_fighter(w, e) || !sm4sh_work_int(w, e, 0x10FF0005u)) return false;
    s32 r = sm4sh_cext(e)->status - sm4sh_char(w, e)->msc_first;
    if (r == 6) return true;
    if (r == 5) return false;
    sm4sh_work_int_set(w, e, 0x10FF0005u, 0);
    return false;
}

// Returns true with *ret set when this file binds the native (before the shared table).
bool sm4sh_msc_sys_s4v(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret)
{
    // (and Kirby's copy of the Pocket, whose MSC calls them the same way: its pose held at frame 6 by set_rate 0 and the catch box, sp_kirby_copy_murabito_b3
    // 536 .. 552; claim sm4sh.kirby.copy-articles)
    const s32 cc = sm4sh_kirby_copy_chr(c->w, c->e);
    if (!sm4sh_msc_s4v_fighter(c->w, c->e) && !(cc >= 0 && !strcmp(world_char(c->w, (CharId)cc)->name, "murabito"))) return false;
    Sm4shExt *x = sm4sh_ext(c->e);
    if (sm4sh_part_sys(c->w, c->e, id, a, n, ret)) return true;   // (the watering can on his upper body: Timber's second press, sm4sh_item.c)
    switch (SYS(id, n ? a[0] : 0)) {
    // ArticleModule 0x2718 (article): the watering's droplet, as generate (sp_murabito_lw_full 474 `20: 2718 b`, the item that tick; claim
    // sm4sh.murabito.timber-water)
    case SYS(0x20, 0x2718):
        if (n < 2) return false;
        sm4sh_weapon_generate(c->w, c->e, (s32)a[1]);
        *ret = 1;
        return true;
    // MotionModule::set_rate with 0: the Pocket's catch window holds its pose (sp_murabito_n_miss 386: sys 0x12 4 0 and the trace's anim_rate 0 from
    // there); the shared table ignores a rate that is not above 0
    case SYS(0x12, 4): {
        f32 r;
        if (n < 2) return false;
        memcpy(&r, &a[1], sizeof r);
        if (r > 0.0F) return false;
        x->rate = 0.0F;
        *ret = 0;
        return true;
    }
    // sys 0x29 selector 0x2712 (flag): answers 1 whatever it is given (sp_murabito_n_miss 386: `29: 2712 b 1 -> 1`); only Villager calls it. With (0xB, 0)
    // at the catch the store that follows is not intangible (sm4sh_msc_s4v_xlu_off; claim sm4sh.murabito.pocket)
    case SYS(0x29, 0x2712):
        if (n >= 3 && a[1] == 0xB) sm4sh_work_int_set(c->w, c->e, 0x10FF0005u, a[2] == 0);
        *ret = 1;
        return true;
    // The planting test of Timber's pre line (script 2378: `sys 0x21 0x3F6 (10, 5, 0, -10)` -> 1 on FD's floor, sp_murabito_lw_full 380): a ground
    // check from a point `x` ahead and `y` above him, down by the last argument's size; 1 starts the Plant (0x166), 0 the failed one (0x167). Read as
    // the floor being found within that drop (fitted to the one recording; the floor under the point only)
    case SYS(0x21, 0x3F6): {
        if (n < 5) return false;
        f32 px, py, dn;
        memcpy(&px, &a[1], sizeof px);
        memcpy(&py, &a[2], sizeof py);
        memcpy(&dn, &a[4], sizeof dn);
        Vec2 p = { c->e->posture.pos.x + (f32)c->e->posture.facing * px, c->e->posture.pos.y + py };
        f32 d = 0.0F;
        s32 line = env_floor_below(c->w, p, &d);
        *ret = line >= 0 && fabsf(d) <= fabsf(dn);
        return true;
    }
    // ArticleModule's shoot (0x2719) on the Lloid Rocket (article 7): its status int 3 says how (sm4sh_weapon.c sm4sh_art_rocket_shoot; claim
    // sm4sh.murabito.rocket-shoot); the other articles take the shared table's
    case SYS(0x20, 0x2719):
        if (n < 2 || a[1] != 7) return false;
        sm4sh_art_rocket_shoot(c->w, c->e, 7);
        *ret = 1;
        return true;
    // Pocket (claim sm4sh.murabito.pocket; sm4sh_weapon.c sm4sh_pocket_*): the catch box (sys 0x31 0, 18 arguments, box kind 0x15: radius 23 at 12 ahead and
    // 8 up, sp_murabito_n_laser_385 392) up until a catch or 0x31 3 takes it down; 0x31 5 its second set-up (1)
    case SYS(0x31, 0):
        if (n >= 10 && a[9] == 0x15) sm4sh_work_int_set(c->w, c->e, 0x10FF0003u, 1);
        *ret = 1;
        return true;
    case SYS(0x31, 3):
        sm4sh_work_int_set(c->w, c->e, 0x10FF0003u, 0);
        *ret = 1;
        return true;
    case SYS(0x31, 5): *ret = 1; return true;
    // 0x3EB (24, 2.0, 0.2, 0.01): the pull is over (1 on its sixth tick: 402 .. 407 -> 0 0 0 0 0 1); in 0x158 (24, 0, 0.2, 0) it answers 0
    case SYS(0x21, 0x3EB):
        *ret = n >= 3 && a[2] != 0 && sm4sh_pocket_pulled(c->w, c->e);
        return true;
    // 0x3EF (float): the store starts (its count); 0x3F0 (rate, scale): 1 on the store's 15th tick, the weapon gone (407 .. 421: 0 x 14, then 1).
    // The release (0x15A) asks the same pair with nothing caught (0x3EF (0x100000A, 0), then 0x3F0 (0, 0) every tick): the game answers 1 from
    // its first call (sp_murabito_n_laser_385 470 .. 505) and stores nothing, so the Pocket stays empty for the next B (sm4sh_pocket_store)
    case SYS(0x21, 0x3EF):
        sm4sh_pocket_store_begin(c->w, c->e);
        *ret = 0;
        return true;
    case SYS(0x21, 0x3F0):
        *ret = sm4sh_pocket_store(c->w, c->e);
        return true;
    // 0x3E8: nothing in the hand (0 at every SpecialN pre recorded); 0x3EC (0x200): the stored thing's class (4 for Fox's laser: 470); 0x3EA, 0x3F1
    // the Pocket's display
    case SYS(0x21, 0x3E8): case SYS(0x21, 0x3EA): case SYS(0x21, 0x3F1):
        *ret = 0;
        return true;
    // 0x3ED (0): the release's shot (sm4sh_weapon.c sm4sh_pocket_release; it answers 0 and the main goes on: sp_murabito_n_laser_385 474); (1) from the
    // end line: nothing seen
    case SYS(0x21, 0x3ED):
        if (n >= 2 && a[1] == 0) sm4sh_pocket_release(c->w, c->e);
        *ret = 0;
        return true;
    case SYS(0x21, 0x3EC):
        *ret = n >= 2 && a[1] == 0x200 ? (sm4sh_work_int(c->w, c->e, 0x10000089u) != 6 ? 4u : 0u) : 0u;
        return true;
    // ArticleModule 0x2712 (article) on Timber's seed (8): the plant takes it away as it makes the sprout (sp_murabito_lw_full 394 `20: 2710 9`, `20: 2712 8`,
    // the seed's status 1 and gone; claim sm4sh.murabito.timber)
    case SYS(0x20, 0x2712):
        if (n < 2 || a[1] != 8) return false;
        *ret = sm4sh_art_take(c->w, c->e, 8);
        return true;
    default: return false;
    }
}
