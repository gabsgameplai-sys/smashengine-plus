// brawl_wind.c — the fighters' wind areas, derived from a World (see brawl_wind.h). Reads only.
#include "brawl_wind.h"

#include "brawl_game.h"
#include "brawl_script.h"
#include "sm_script.h"
#include "sm_sim.h"

static f32 arg_f(const u32 *pr, u32 np, u32 i)
{
    if (i >= np) return 0.0F;
    u32 type = pr[2 * i], v = pr[2 * i + 1];
    if (type == 1) return (f32)(s32)v / 60000.0F;   // a scalar
    if (type == 0 || type == 3) return (f32)(s32)v;
    return 0.0F;                                    // (a variable: no wind command uses one)
}

// The last 14 07 / 14 04 the thread has passed (the words before `limit`), as the 14 07's arguments; false: none open.
static bool open_wind(const Script *s, u32 limit, const u32 **args, u32 *np)
{
    bool open = false;
    for (u32 i = 0; i < s->nwords && i < limit;) {
        u32 hdr = s->words[i], n = SM_SCRIPT_NARGS(hdr);
        if (SM_SCRIPT_OP(hdr) == SOP_GAME && n >= 3 && s->words[i + 1] == BRAWL_SOP_COSMETIC) {
            u32 ev = s->words[i + 2] >> 16;
            if (ev == 0x1407) {   // 14 07 Aesthetic Wind Effect (slot, strength, angle, period, gust, x, y, w, h, jitter)
                open = true;
                *args = &s->words[i + 4];
                *np = (n - 3) / 2;
            } else if (ev == 0x1404) open = false;   // 14 04 Terminate Wind Effect (slot)
        }
        i += 1 + n;
    }
    return open;
}

u32 brawl_wind_areas(const World *w, BrawlWindArea *out, u32 max)
{
    u32 n = 0;
    for (s32 i = 0; i < w->nentities && n < max; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_BRAWL) continue;
        const BrawlChar *c = brawl_char(w, e);
        const BrawlExt *x = brawl_cext(e);
        if (!c || x->motion < 0 || (u32)x->motion >= c->nsubs || !c->subs[x->motion].other) continue;
        // ref: soAreaModuleImpl::notifyEventAnimCmd (0x807AF974) types 7 / 8 -> createWind (0x807AF754): the thread restarts with each
        // subaction, so what it has passed is this subaction's; a finished thread (script 0) has passed all of it
        const ScriptThread *th = &e->scripts[BRAWL_THREAD_OTHER];
        const Script *s = world_script(w, c->subs[x->motion].other);
        if (!s) continue;
        const u32 *pr = NULL;
        u32 np = 0;
        if (!open_wind(s, th->script == c->subs[x->motion].other ? th->pc : s->nwords, &pr, &np) || np < 9) continue;
        f32 lr = e->posture.facing < 0 ? -1.0F : 1.0F;
        f32 ang = arg_f(pr, np, 2), cx = e->posture.pos.x + arg_f(pr, np, 5) * lr, cy = e->posture.pos.y + arg_f(pr, np, 6);
        f32 hw = 0.5F * arg_f(pr, np, 7), hh = 0.5F * arg_f(pr, np, 8);
        BrawlWindArea *a = &out[n++];
        a->cx = cx, a->cy = cy;
        a->x0 = cx - hw, a->x1 = cx + hw, a->y0 = cy - hh, a->y1 = cy + hh;   // (gfAreaRectangle::setShape: the centre and the full size)
        a->strength = arg_f(pr, np, 1);
        a->angle = lr > 0.0F ? ang : 180.0F - ang;   // (the record keeps atan2(y, x * lr) of the turned (strength, 0): the facing mirrors it)
        a->period = arg_f(pr, np, 3);
        a->amp = arg_f(pr, np, 4);
        a->falloff = 0.0F;
        a->jitter = np >= 10 ? (s32)arg_f(pr, np, 9) : 0;
        a->kind = 13;   // (types 7 and 8 make kind 13 records; 8 is the radial one, angle 361, which no fighter uses)
        a->owner = i;
    }
    return n;
}
