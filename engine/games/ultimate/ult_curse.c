// ult_curse.c — the curse of Joker's fire (collision_attr_curse_poison), a damage over time on the victim (research/ultimate/status_interpreter.md section 36d).
//
// A hit whose attribute is collision_attr_curse_poison curses its victim: his percent grows by the box's poison damage (x the 1v1 multiplier) every interval, each as a flinchless `hit` event
// without an attacker (sp_jack_hook_hit 391, 436, 481, ... 661: 1.2 each, the first 45 ticks after the burst's hit at 346), for the box's frames: the weapon's script sets them with
// AttackModule::set_poison_param(id, frames, interval, damage) (jack.acmd: Eiha 361 / 45 / 1.0, Eigaon 321 / 40 / 1.5), so each curse deals eight damages and ends (PT1221: before, it
// was kept to the end of the match); claim ult.jack.curse. The frames, interval and damage live in UltExt (curse_left / curse_int / curse_dmg). The victim's count lives in one instance int of the sim's own: the bank
// (ULT_WK_INT, 0x10000000 .. 0x1000010F) has 0x1000010F free (0x1000010A .. 0x1000010E are the dodge penalty's cells in ult_attack.c; the const table's highest FIGHTER_*_INSTANCE_WORK_ID_INT is
// 0x1000010A; 0x100000C3 is Villager's pocket category): 0 = no curse, else the ticks counted so far plus 2.
#include <string.h>

#include "ult_hash.h"
#include "ult_status.h"
#include "ult_work.h"

#define CURSE_ID 0x1000010Fu
#define CURSE_INTERVAL 45
#define CURSE_DAMAGE 1.0F
#define CURSE_FRAMES 361

void ult_curse_start(World *w, Entity *e, s32 frames, s32 interval, f32 damage)
{
    (void)w;
    UltExt *x = ult_ext(e);
    s32 v = 0;
    (void)ult_wk_get_int(x, CURSE_ID, &v);
    if (v > 0) return;   // (a victim already cursed keeps his count and his time: the burst's later boxes, sp_jack_hook_hit)
    (void)ult_wk_set_int(x, CURSE_ID, 1);   // (the hit's own tick does not count: the first damage is the interval after it)
    // AttackModule::set_poison_param of the weapon whose box cursed him (jack.acmd: Eiha 361 frames, every 45, 1.0; Eigaon 321, every 40, 1.5). A box with none set takes Eiha's.
    x->curse_left = (s16)(frames > 0 ? frames : CURSE_FRAMES);
    x->curse_int = (u8)(frames > 0 && interval > 0 ? interval : CURSE_INTERVAL);
    x->curse_dmg = frames > 0 ? damage : CURSE_DAMAGE;
}

// each tick of a fighter: the count, the damage on the interval, the end when its frames have run (the damages fall at the interval's multiples up to the frames:
// eight of each move; the game's fx log shows Eiha's eight SYS_HIT_CURSE puffs 45 apart, fxsweep jack 2624 .. 2939 for the hit at 2579, and no more)
void ult_curse_frame(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    x->curse_fx = 0;
    s32 v = 0;
    if (!ult_wk_get_int(x, CURSE_ID, &v) || v <= 0) return;
    if (x->status == 0xB5 || x->status == UST_REBIRTH) {   // (a KO ends it: DEAD / REBIRTH; the player's replay PT1221 joker 6204 cursed the revived Fox. Not recorded in the game: claim ult.jack.curse)
        (void)ult_wk_set_int(x, CURSE_ID, 0);
        x->curse_left = 0;
        return;
    }
    if (x->curse_int == 0) x->curse_left = CURSE_FRAMES, x->curse_int = CURSE_INTERVAL, x->curse_dmg = CURSE_DAMAGE;   // (a curse set without ult_curse_start: Eiha's)
    s32 ctr = v - 2 + 1;
    x->curse_left--;
    if (ctr >= (s32)x->curse_int) {
        ctr = 0;
        f32 d = x->curse_dmg * ult_damage_taken_mul(w);
        e->fighter.percent += d;
        HitEvent *ev = hitlog_add(w, SM_HEV_HIT, -1, (s8)entity_index(w, e));
        if (ev) ev->damage = d;
        x->curse_fx = 1;
    }
    if (x->curse_left <= 0) {
        (void)ult_wk_set_int(x, CURSE_ID, 0);
        x->curse_left = 0;
        return;
    }
    (void)ult_wk_set_int(x, CURSE_ID, ctr + 2);
}
