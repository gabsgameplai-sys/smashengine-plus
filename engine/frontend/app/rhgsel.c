// rhgsel.c — the Rhythm Game's song select wheel: its input and its physics (rhgame.h). Pure and fixed-step (60 Hz): the same inputs make the same
// motion, so the test can spin it.
//
// The feel: the wheel's place `pos` is a float in tracks and follows a critically damped spring to `tgt`, a whole track. A key, a pad's
// direction or a mouse-wheel notch moves `tgt` by one (a held direction repeats, faster the longer it is held); a drag moves `pos` itself with
// the pointer and, let go, throws it: the target is the track the throw would coast to, so a fling spins past several tracks and settles on one
// (momentum, then a snap). Nothing is ever left between two tracks.
#include <math.h>
#include <string.h>

#include "rhgame.h"

#define SPRING_K 190.0F        // the spring's stiffness (1/s^2); damping is critical: 2 sqrt(k)
#define FLING_COAST 0.22F      // seconds of velocity added to the place when a drag is let go (the track it would coast to)
#define REPEAT_FIRST 20        // ticks a direction is held before it repeats
#define REPEAT_FAST 6          // the repeat's pace after a second of holding

static s32 wrap(s32 i, s32 n) { return n > 0 ? ((i % n) + n) % n : 0; }

void rhgsel_init(RhgSel *s, s32 n, s32 start)
{
    memset(s, 0, sizeof *s);
    s->n = n;
    s->chosen = -1;
    s->pos = s->tgt = (f32)(n > 0 ? wrap(start, n) : 0);
    s->sel = n > 0 ? wrap(start, n) : 0;
}

void rhgsel_move(RhgSel *s, s32 delta)
{
    if (s->n <= 0 || !delta) return;
    s->tgt = (f32)lroundf(s->tgt) + (f32)delta;
    s->drag_vel = 0.0F;
}

void rhgsel_wheel(RhgSel *s, f32 notches)
{
    s->wheel_acc += notches;
    while (s->wheel_acc >= 1.0F) rhgsel_move(s, 1), s->wheel_acc -= 1.0F;
    while (s->wheel_acc <= -1.0F) rhgsel_move(s, -1), s->wheel_acc += 1.0F;
}

void rhgsel_goto(RhgSel *s, s32 track)
{
    if (s->n <= 0) return;
    // the nearest way round
    const s32 cur = wrap((s32)lroundf(s->tgt), s->n);
    s32 d = wrap(track - cur, s->n);
    if (d > s->n / 2) d -= s->n;
    s->tgt += (f32)d;
}

void rhgsel_pick(RhgSel *s)
{
    if (s->n > 0) s->chosen = wrap((s32)lroundf(s->tgt), s->n);
}

void rhgsel_drag(RhgSel *s, bool down, f32 y, f32 pitch)
{
    if (s->n <= 0 || pitch <= 0.0F) return;
    if (down) {
        if (!s->dragging) s->dragging = true, s->drag_y0 = y, s->drag_pos0 = s->pos, s->drag_vel = 0.0F;
        const f32 np = s->drag_pos0 + (s->drag_y0 - y) / pitch;   // dragging the wheel up moves it on
        s->drag_vel = (np - s->pos) * 60.0F * 0.5F + s->drag_vel * 0.5F;
        s->pos = np;
        s->vel = 0.0F;
        return;
    }
    if (!s->dragging) return;
    s->dragging = false;
    s->tgt = (f32)lroundf(s->pos + s->drag_vel * FLING_COAST);   // (the track a throw coasts to; a still release snaps to the nearest)
    s->vel = s->drag_vel;                                          // (and the spring starts at the throw's speed: no stop and start)
    s->drag_vel = 0.0F;
}

static s32 dir_of(PadFrame p)
{
    const s32 up = (p.buttons & PAD_DUP) || p.sy > 70 || p.cy > 70, dn = (p.buttons & PAD_DDOWN) || p.sy < -70 || p.cy < -70;
    const s32 lf = (p.buttons & PAD_DLEFT) || p.sx < -70 || p.cx < -70, rt = (p.buttons & PAD_DRIGHT) || p.sx > 70 || p.cx > 70;
    if (dn || rt) return 1;   // (down and right: the next track; up and left: the previous)
    if (up || lf) return -1;
    return 0;
}

void rhgsel_step(RhgSel *s, const PadFrame pad[RHG_PLAYERS], const bool active[RHG_PLAYERS])
{
    s->tick++;
    if (s->n <= 0) {
        for (s32 i = 0; i < RHG_PLAYERS; i++)
            if (pad && (!active || active[i])) {
                const u16 pr = (u16)(pad[i].buttons & ~s->prev_buttons[i]);
                if (pr & PAD_B) s->back = true;
                s->prev_buttons[i] = pad[i].buttons;
            }
        return;
    }
    for (s32 i = 0; i < RHG_PLAYERS && pad; i++) {
        if (active && !active[i]) continue;
        const u16 pr = (u16)(pad[i].buttons & ~s->prev_buttons[i]);
        s->prev_buttons[i] = pad[i].buttons;
        if (pr & (PAD_A | PAD_START)) rhgsel_pick(s);
        if (pr & PAD_B) s->back = true;
        if (pr & (PAD_L | PAD_Z)) rhgsel_move(s, -3);   // (the shoulders: a page)
        if (pr & PAD_R) rhgsel_move(s, 3);
        const s32 d = dir_of(pad[i]);
        if (d != s->prev_dir[i]) s->hold[i] = 0;
        s->prev_dir[i] = (s8)d;
        if (!d) continue;
        const s32 h = s->hold[i]++;
        const s32 pace = h > 70 ? REPEAT_FAST : 10;
        if (h == 0 || (h >= REPEAT_FIRST && (h - REPEAT_FIRST) % pace == 0)) rhgsel_move(s, d);
    }
    const f32 dt = 1.0F / 60.0F;
    if (!s->dragging) {
        // a critically damped spring to the target: smooth, and it never overshoots into the next track
        const f32 k = SPRING_K, c = 2.0F * sqrtf(k);
        const f32 acc = k * (s->tgt - s->pos) - c * s->vel;
        s->vel += acc * dt;
        s->pos += s->vel * dt;
        if (fabsf(s->tgt - s->pos) < 0.0005F && fabsf(s->vel) < 0.01F) s->pos = s->tgt, s->vel = 0.0F;
    }
    // (the spring's target runs on without bound: the place wraps with the list, so keep both small)
    if (fabsf(s->pos) > 1.0e4F) {
        const f32 sh = floorf(s->pos / (f32)s->n) * (f32)s->n;
        s->pos -= sh, s->tgt -= sh;
    }
    const s32 sel = wrap((s32)lroundf(s->pos), s->n);
    if (sel != s->sel) s->sel = sel, s->settled = 0;
    else s->settled++;
}

bool rhgsel_heard(const RhgSelHere *h)
{
    return h && h->open && h->active && h->stage_phase && !h->popup && !h->covered && h->seen_tick <= h->tick && h->tick - h->seen_tick <= 2u;
}

// The wheel's arc: a card at `offset` tracks from the wheel's place. The selected one sits out front, large; the others curve away to the
// right and shrink, each turned a few degrees as on a wheel. Past the edge of what a list of n tracks can show (n small: the ring's far side)
// a card fades out.
RhgCard rhgsel_card(f32 offset, s32 n)
{
    const f32 ao = fabsf(offset), sg = offset < 0.0F ? -1.0F : 1.0F;
    const f32 ang = offset * 0.34F;   // the angle round the wheel (radians)
    const f32 reach = (f32)n * 0.5F < 3.6F ? (f32)n * 0.5F : 3.6F;
    RhgCard c;
    c.scale = 1.0F - 0.115F * (ao < 4.0F ? ao : 4.0F);
    c.w = 148.0F * c.scale;
    c.h = 22.0F * c.scale + (ao < 1.0F ? 14.0F * (1.0F - ao) : 0.0F);
    c.x = 230.0F + 62.0F * (1.0F - cosf(ang)) - (ao < 1.0F ? 0.0F : 0.0F);
    c.y = 90.0F + 80.0F * sinf(ang) + sg * 10.0F * (ao < 1.0F ? ao : 1.0F);   // (the neighbours of the selected, taller card are pushed off it)
    c.deg = ang * 57.2958F * 0.22F;
    const f32 edge = reach - ao;   // (how far inside the visible reach: fades over the last unit)
    c.alpha = edge >= 1.0F ? 1.0F : edge <= 0.0F ? 0.0F : edge;
    return c;
}
