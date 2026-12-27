// ult_ft_pikachu.c — Pikachu's and Pichu's Thunder (SPECIAL_LW), the part that acts on the caster (research/ultimate/status_interpreter.md section 36f).
//
// The cloud (WEAPON_KIND_PIKACHU_CLOUD 0x4F / PICHU_CLOUD 0xDF) and its bolts (KAMINARI 0x4E / 0xDE) are not modelled as articles: the probe lists Pikachu's as items the suite drops and Pichu's
// as cosmetic, nothing else in the trace depends on them but the one contact that matters, the first bolt reaching the caster, which turns the caster into SPECIAL_LW_HIT (0x1E7) in that tick
// (claim ult.pikachu.thunder-strike). The cloud's place, the bolts' spawn ticks and their fall are the traced ones (sp_pikachu_thunder_hit / _near / _air, sp_pichu_thunder_*): the cloud is
// made at the caster's x and param_cloud height above (105 for Pikachu, 100 for Pichu, over the caster's y at the status' first main), bolt k appears first_age + k * interval ticks into it
// at the cloud less speed (param_kaminari speed, -4 / -4.9) and falls that much a tick.
#include <stdio.h>
#include <string.h>

#include "ult_game.h"
#include "ult_hit.h"
#include "ult_lua.h"
#include "ult_status.h"
#include "ult_work.h"

enum { TH_BASE_Y = 38, TH_SET = 39 };   // status floats (0x01000026 / 27): the cloud's base y (the caster's y at the first tick) and a mark that it is set

// ref: lua2cpp_pikachu / pichu: the cloud's height over the caster (traced: 105.0 / 100.0), the bolts' first age and interval (traced: 11 / 8 and 7 / 7: the cloud's script activates the bolts at its
// motion frame 10; the interval is flying_dist / |speed| rounded up), the strike line (see below)
typedef struct ThunderDef { const char *name; f32 cloud_h, first, interval; } ThunderDef;
static const ThunderDef kThunder[] = {
    { "pikachu", 105.0F, 11.0F, 8.0F },
    { "pichu", 100.0F, 7.0F, 7.0F },
};

static const ThunderDef *thunder_def(World *w, Entity *e)
{
    const char *n = ult_char(w, e)->base.name;
    for (u32 i = 0; i < sizeof kThunder / sizeof kThunder[0]; i++)
        if (!strcmp(n, kThunder[i].name)) return &kThunder[i];
    return NULL;
}

// The caster in Thunder (status 479, interpreted): once per main. Returns true when the caster was turned into SPECIAL_LW_HIT.
// ref: the first bolt's fall (param_kaminari speed) reaches the line pass_fall_dist above special_lw_offset_y + 3 over the caster's feet one tick before the status changes (the probe's
// records: Pikachu 360 from a bolt at 21.01 (-8 = 13.01), Pichu 352 from 16.71 (-7.5 = 9.21), the previous ticks' 17.01 and 14.11 stay out; the 3.0 is a fit inside [13.0, 14.1) - 10.5 / 10).
bool ult_thunder_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    const ThunderDef *d = thunder_def(w, e);
    if (!d || x->status != UST_SPECIAL_LW || !ult_lua_has(w, e, UST_SPECIAL_LW) || !ult_lua_has(w, e, 0x1E7)) return false;
    if (x->sf[TH_SET] == 0.0F) {
        x->sf[TH_BASE_Y] = e->posture.pos.y + d->cloud_h;
        x->sf[TH_SET] = 1.0F;
        return false;
    }
    f32 speed = ult_vl(w, e, "param_kaminari", "speed_");
    f32 age = (f32)x->status_frame - 1.0F;   // (the cloud's tick: its first record is the status' frame 1)
    f32 fall = ult_vl(w, e, "param_kaminari", "pass_fall_dist_");
    f32 line = e->posture.pos.y + ult_vl(w, e, "param_special_lw", "special_lw_offset_y_") + 3.0F;
    for (int k = 0; k < 2; k++) {
        f32 t = age - 1.0F - (d->first + (f32)k * d->interval);   // (the previous tick, counted from the bolt's first record)
        if (t < 0.0F) continue;
        f32 y = x->sf[TH_BASE_Y] + speed * (t + 1.0F);
        if (y - fall <= line) {
            ult_change_status(w, e, 0x1E7);
            return true;
        }
    }
    return false;
}
