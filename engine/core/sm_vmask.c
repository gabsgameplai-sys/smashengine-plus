// sm_vmask.c — see sm_vmask.h (research/crossgame.md §21).
#include "sm_vmask.h"

#include <string.h>

#include "sm_player.h"
#include "sm_sim.h"

_Static_assert(SM_VMASK_PORTS == SM_MAX_PORTS, "vmask ports");
_Static_assert(sizeof(VmaskRule) == 12 && sizeof(VmaskPlayer) == 8, "vmask: explicit padding");

// --- the mask -----------------------------------------------------------------------------------------------------

u64 vmask_hash(const VMask *m)
{
    u32 hdr[5] = { m->w, m->h, m->fps_num, m->fps_den, m->nframes };
    u64 h = sm_hash64(hdr, sizeof hdr, 0x564D41534Bull);   // "VMASK"
    return m->bits ? sm_hash64(m->bits, (size_t)m->nframes * m->stride, h) : h;
}

u32 vmask_frame_at(u32 go, u32 fps_num, u32 fps_den, u32 nframes, u32 tick)
{
    if (!nframes || !fps_num || !fps_den || tick <= go) return 0;
    u64 f = (u64)(tick - go) * fps_num / ((u64)fps_den * 60u);
    return (u32)(f % nframes);
}

static s32 clampi(s32 v, s32 lo, s32 hi) { return v < lo ? lo : v > hi ? hi : v; }

u8 vmask_colour_at(const World *w, u32 frame, f32 x, f32 y)
{
    const VmaskState *v = &w->vmask;
    const VMask *m = v->have ? sim_ofc(w)->vmask : NULL;
    if (!m || frame >= m->nframes || v->width <= 0.0F || v->height <= 0.0F) return 0;
    // the point's pixel in R (rows top-down), clamped into the picture (a fighter past R's edge reads the edge)
    f32 fx = (x - v->left) / v->width * (f32)m->w, fy = (v->top - y) / v->height * (f32)m->h;
    s32 ix = fx <= 0.0F ? 0 : fx >= (f32)m->w ? (s32)m->w - 1 : (s32)fx;
    s32 iy = fy <= 0.0F ? 0 : fy >= (f32)m->h ? (s32)m->h - 1 : (s32)fy;
    s32 white = 0;
    for (s32 dy = -1; dy <= 1; dy++)
        for (s32 dx = -1; dx <= 1; dx++)
            white += vmask_pixel(m, frame, (u32)clampi(ix + dx, 0, (s32)m->w - 1), (u32)clampi(iy + dy, 0, (s32)m->h - 1));
    return white >= 5 ? 0 : 1;
}

void vmask_anchor(const World *w, const Entity *e, f32 *x, f32 *y)
{
    f32 k = split_scale(w, e->game);
    *x = e->posture.pos.x * k;
    *y = e->posture.pos.y * k + SM_VMASK_ANCHOR_UP;
}

// --- setup --------------------------------------------------------------------------------------------------------

void vmask_start(Sim *s, const VMask *m, VmaskRule rule)
{
    World *w = &s->world;
    VmaskState *v = &w->vmask;
    memset(v, 0, sizeof *v);
    v->on = 1;
    v->hold = (u8)(!rule.hold ? SM_VMASK_DEF_HOLD : rule.hold > SM_VMASK_HOLD_MAX ? SM_VMASK_HOLD_MAX : rule.hold);
    v->hash = vmask_rule_hash(&rule);
    s->vmask = m;
    v->have = m && m->bits && m->nframes && m->w && m->h && m->hash == v->hash;
    v->w = v->have ? m->w : 4;
    v->h = v->have ? m->h : 3;
    v->nframes = v->have ? m->nframes : 0;
    v->fps_num = v->have ? m->fps_num : 0;
    v->fps_den = v->have ? m->fps_den : 0;
    // R over the stage (canonical units): 1.6 times the collision bounds' width, the video's aspect, centred across
    // them, the main floor (the lowest spawn point, else the bounds' top) 30 % of the way up (room for the HUD under it)
    const MatchAssets *a = s->assets;
    const Stage *st = &a->stage;
    f32 k = a->stage_game ? sm_game_scale(a, a->stage_game, w->rules.xg_size) : 1.0F;
    f32 l = st->bounds.left * k, r = st->bounds.right * k, floor_y = st->bounds.top * k;
    bool any = false;
    for (s32 i = 0; i < st->npoints; i++)
        if (st->points[i].kind == SM_POINT_SPAWN && (!any || st->points[i].pos.y * k < floor_y)) floor_y = st->points[i].pos.y * k, any = true;
    if (r - l < 1.0F) l = -100.0F, r = 100.0F;
    v->width = (r - l) * 1.6F;
    v->height = v->width * (f32)v->h / (f32)v->w;
    v->left = (l + r) * 0.5F - v->width * 0.5F;
    v->top = floor_y - v->height * 0.3F + v->height;
}

// --- the frame ----------------------------------------------------------------------------------------------------

void vmask_step(World *w)
{
    VmaskState *v = &w->vmask;
    if (!v->on) return;
    // the tick that just ran (its picture is what the players saw)
    u32 t = w->tick ? w->tick - 1 : 0;
    v->frame = vmask_frame_at(w->go_tick, v->fps_num, v->fps_den, v->nframes, t);
    for (s32 port = 0; port < SM_VMASK_PORTS; port++) {
        BeatPlayer *bp = &w->beat.p[port];
        if (bp->n < 2) continue;
        VmaskPlayer *vp = &v->p[port];
        Entity *e = player_active(w, port);
        if (!e || e->kind != SM_KIND_FIGHTER) {   // out of the match (its bodies stopped)
            bp->pending = 0;
            continue;
        }
        f32 x, y;
        vmask_anchor(w, e, &x, &y);
        u8 c = vmask_colour_at(w, v->frame, x, y);
        if (c == vp->seen) {
            if (vp->run < 255) vp->run++;
        } else {
            vp->seen = c, vp->run = 1;
        }
        if (vp->run >= v->hold && vp->want != c) vp->want = c, vp->flips++;
        s32 cur = w->players[port].active, to = vp->want;
        if (to == cur || to >= bp->n) {   // (a colour that went back before the swap could happen: nothing waits)
            bp->pending = 0;
            continue;
        }
        Entity *b = player_body(w, port, to);
        if (b && b != e && !split_locked_to(w, e, b) && split_swap_to(w, e, b)) {
            bp->swaps++;
            if (bp->pending) bp->late++;
            bp->pending = 0;
            bp->last_swap = w->tick;
        } else {
            bp->pending = (u8)(1 + to);   // locked: it swaps on the first tick it may, if the colour still wants it
        }
    }
    sim_view_as(w, 0);
}
