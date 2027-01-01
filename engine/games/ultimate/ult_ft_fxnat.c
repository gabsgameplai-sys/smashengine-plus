// ult_ft_fxnat.c — effects a fighter's own per-frame C++ asks for (not its scripts, not its status lua). PB-W-UFX-MISSING.
//
// Some fighters keep an effect up from their executable code: a script raises a work flag, and the fighter's frame code (main, unnamed, reached from the
// fighter's agent table) requests or kills the effect and clears the flag. Nothing interpreted runs that code, so the flags stood raised and the effect never
// came (the fx sweep's "the fighter's own effect missing" and "ends by kind" groups). Cosmetic events only (ult_fxreq.h); the work the code keeps (the
// effect's handle, the flags it clears) is written as the game writes it.
#include "ult_fighters.h"
#include "ult_fxreq.h"
#include "ult_game.h"
#include "ult_hash.h"
#include "ult_status.h"
#include "ult_work.h"

#include <stdlib.h>
#include <string.h>

// Byleth's sword aura. ref: main+0xcea160 (Byleth's frame code): FIGHTER_MASTER_INSTANCE_WORK_ID_FLAG_SWORD_REQ_EFFECT_AURA (raised by his expression scripts where
// the Sword of the Creator comes out) requests master_swordaura following "sword1" once (kill_kind of any old one first, enable_sync_init_pos_last, the handle kept in
// INT_SWORD_AURA_EFFECT_HANDLE) and clears the flag; FLAG_SWORD_OFF_EFFECT_AURA kills it, zeroes the handle and clears that flag. Not modelled: the request is skipped
// for a hidden model (a check on his model data, [[x+8]+0x56]) and hidden under the Cloaking item. Claim ult.master.sword-aura.
#define MASTER_IW_FLAG_REQ_AURA 0x200000E4u
#define MASTER_IW_FLAG_OFF_AURA 0x200000E5u
#define MASTER_IW_INT_AURA_HANDLE 0x100000BDu
static void master_sword_aura(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    const u64 aura = ult_hash40("master_swordaura");
    bool req = false, off = false;
    s32 h = 0;
    (void)ult_wk_get_int(x, MASTER_IW_INT_AURA_HANDLE, &h);
    // PB-W-UFX-WEAPONS (claim ult.master.sword-aura-motion): the game asks the aura again whenever a motion starts from its beginning (a status's motion, the
    // rapid jab's start -> loop -> end, a landing, the wait after a move: 28 of the fx sweep's 29 such changes with the aura off), not when a motion takes over
    // another's frame (the air / ground swaps of the specials). Where that REQ comes from in the executable is not found; it is fitted on the log. A REQ with
    // the aura up does nothing.
    const bool fresh = x->motion_changed && x->frame < 1.0F;
    if ((ult_wk_get_flag(x, MASTER_IW_FLAG_REQ_AURA, &req) && req) || fresh) {
        if (!h) {
            ult_fxreq_emit(w, e, UFX_KILL_KIND, 0, aura, 0, NULL, NULL, 0.0F);
            ult_fxreq_emit(w, e, UFX_REQ, UFX_F_FOLLOW, aura, ult_hash40("sword1"), NULL, NULL, 1.0F);
            ult_fxreq_emit(w, e, UFX_SYNC_INIT, UFX_F_LAST, 0, 0, NULL, NULL, 0.0F);
            h = (s32)ult_fxreq_handle(aura);
            (void)ult_wk_set_int(x, MASTER_IW_INT_AURA_HANDLE, h);
        }
        (void)ult_wk_set_flag(x, MASTER_IW_FLAG_REQ_AURA, false);
    }
    if (ult_wk_get_flag(x, MASTER_IW_FLAG_OFF_AURA, &off) && off) {
        if (h) {
            ult_fxreq_emit(w, e, UFX_KILL_KIND, 0, aura, 0, NULL, NULL, 0.0F);
            (void)ult_wk_set_int(x, MASTER_IW_INT_AURA_HANDLE, 0);
        }
        (void)ult_wk_set_flag(x, MASTER_IW_FLAG_OFF_AURA, false);
    }
}

// Corrin's sword aura (PT1231b ULT-CORRIN, claim ult.kamui.sword-aura): his frame code is Byleth's pattern on his own ids. FIGHTER_KAMUI_INSTANCE_WORK_ID_FLAG_REQ_EFFECT_SWORD_AURA
// (0x200000E5, raised by his expression scripts where the Yato comes back to his hand: the up smash's frame 38, FINAL_END) requests kamui_sword_aura following "haver"
// (a kill_kind of the old one first, the handle in INT_BLADE_AURA_EFFECT_HANDLE 0x100000BD); FLAG_OFF_EFFECT_SWORD_AURA (0x200000E6, where the sword goes: the up smash's
// frame 9, the transforming moves) kills it. As for Byleth, a motion started from its beginning asks it again. The game's effect log (run_probe --fxlog of
// sp_kamui_moves_fx): req_follow on haver at the spawn, kill at the up smash's frame 9, kill_kind + req_follow + kill_kind where its second motion starts (the fresh
// request, then the OFF its expression script raises again), kill_kind + req_follow at frame 38. Without it the blade lacked the pink glow at its tip and the gems'
// light the game shows on every idle frame (sidebyside sp_kamui_moves_fx 330; the playtest of 2026-12-31, corrin-fox note 1).
#define KAMUI_IW_FLAG_REQ_AURA 0x200000E5u
#define KAMUI_IW_FLAG_OFF_AURA 0x200000E6u
#define KAMUI_IW_INT_AURA_HANDLE 0x100000BDu
static void kamui_sword_aura(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    const u64 aura = 0x10921fba59ULL;   // KAMUI_SWORD_AURA (kamui_sword_aura)
    bool req = false, off = false;
    s32 h = 0;
    (void)ult_wk_get_int(x, KAMUI_IW_INT_AURA_HANDLE, &h);
    if (x->status == UST_DEAD && h) h = 0, (void)ult_wk_set_int(x, KAMUI_IW_INT_AURA_HANDLE, 0);   // (a KO ends the aura with him (ult_vfx.c): the rebirth's first motion asks it again)
    const bool fresh = x->motion_changed && x->frame < 1.0F;
    if ((ult_wk_get_flag(x, KAMUI_IW_FLAG_REQ_AURA, &req) && req) || fresh) {
        if (!h) {
            ult_fxreq_emit(w, e, UFX_KILL_KIND, 0, aura, 0, NULL, NULL, 0.0F);
            ult_fxreq_emit(w, e, UFX_REQ, UFX_F_FOLLOW, aura, ult_hash40("haver"), NULL, NULL, 1.0F);
            h = (s32)ult_fxreq_handle(aura);
            (void)ult_wk_set_int(x, KAMUI_IW_INT_AURA_HANDLE, h);
        }
        (void)ult_wk_set_flag(x, KAMUI_IW_FLAG_REQ_AURA, false);
    }
    if (ult_wk_get_flag(x, KAMUI_IW_FLAG_OFF_AURA, &off) && off) {
        if (h) {
            ult_fxreq_emit(w, e, UFX_KILL_KIND, 0, aura, 0, NULL, NULL, 0.0F);
            (void)ult_wk_set_int(x, KAMUI_IW_INT_AURA_HANDLE, 0);
        }
        (void)ult_wk_set_flag(x, KAMUI_IW_FLAG_OFF_AURA, false);
    }
}

void ult_fighter_fx_frame(World *w, Entity *e)
{
    const UltChar *ch = ult_char(w, e);
    const char *fn = ch ? ch->base.name : NULL;
    if (!fn) return;
    if (!strcmp(fn, "master")) {
        master_sword_aura(w, e);
    } else if (!strcmp(fn, "kamui")) {
        kamui_sword_aura(w, e);
    }
}
