// au_fx.c — the cosmetic event queue under rollback (see au_fx.h; ref: slosh src/fx.c).
#include "au_fx.h"

#include <string.h>

void fx_init(FxQueue *q, const FxHooks *hooks)
{
    memset(q, 0, sizeof *q);
    if (hooks) q->hooks = *hooks;
}

void fx_clear(FxQueue *q)
{
    FxHooks h = q->hooks;
    fx_init(q, &h);
}

static void sink_emit(void *user, const SimEvent *ev) { fx_event((FxQueue *)user, ev); }

SimEventSink fx_sink(FxQueue *q)
{
    SimEventSink s = { sink_emit, q };
    return s;
}

void fx_step_begin(FxQueue *q, u64 tick)
{
    q->step_tick = tick;
    q->npending = 0;
    q->in_step = true;
}

void fx_event(FxQueue *q, const SimEvent *ev)
{
    if (q->hooks.want && !q->hooks.want(q->hooks.user, ev)) return;
    if (q->npending == FX_PENDING) {
        q->dropped++;
        return;
    }
    q->pending[q->npending++] = *ev;
}

static bool same_event(const SimEvent *a, const SimEvent *b)
{
    return a->kind == b->kind && a->game == b->game && a->nargs == b->nargs &&
           !memcmp(a->args, b->args, sizeof(u32) * a->nargs);
}

static FxInst *find(FxQueue *q, u64 tick, s32 entity, u32 seq)
{
    for (u32 i = 0; i < FX_MAX; i++) {
        FxInst *fi = &q->inst[i];
        if (fi->alive && fi->tick == tick && fi->ev.entity == entity && fi->ev.seq == seq) return fi;
    }
    return NULL;
}

static void release(FxQueue *q, FxInst *fi)
{
    // An instance leaving the queue unfinalized (the queue is full, or it outlived FX_LIFE) is
    // treated as final: nothing can vouch against it any more.
    if (!fi->final) {
        fi->final = 1;
        q->finals++;
        if (q->hooks.on_final) q->hooks.on_final(q->hooks.user, fi);
    }
    fi->alive = 0;
}

static FxInst *alloc(FxQueue *q)
{
    FxInst *oldest = &q->inst[0];
    for (u32 i = 0; i < FX_MAX; i++) {
        FxInst *fi = &q->inst[i];
        if (!fi->alive) return fi;
        if (fi->tick < oldest->tick) oldest = fi;
    }
    release(q, oldest);   // full: the oldest leaves the queue (its playback goes on)
    return oldest;
}

static void cancel(FxQueue *q, FxInst *fi)
{
    q->cancelled++;
    if (q->hooks.on_cancel) q->hooks.on_cancel(q->hooks.user, fi);
    fi->alive = 0;
}

void fx_step_end(FxQueue *q, u64 tick)
{
    q->in_step = false;
    for (u32 e = 0; e < q->npending; e++) {
        const SimEvent *ev = &q->pending[e];
        FxInst *fi = find(q, tick, ev->entity, ev->seq);
        if (fi && (q->hooks.same ? q->hooks.same(q->hooks.user, &fi->ev, ev) : same_event(&fi->ev, ev))) {
            if (!fi->confirmed) q->confirmed_again++;
            fi->confirmed = 1;   // the prediction held: no re-fire
            continue;
        }
        if (fi) cancel(q, fi);   // same key, another event: the old one never happened
        fi = alloc(q);
        memset(fi, 0, sizeof *fi);
        fi->alive = 1;
        fi->confirmed = 1;
        fi->tick = tick;
        fi->ev = *ev;
        q->spawned++;
        if (q->hooks.on_spawn) q->hooks.on_spawn(q->hooks.user, fi);
    }
    q->npending = 0;
    for (u32 i = 0; i < FX_MAX; i++) {
        FxInst *fi = &q->inst[i];
        if (!fi->alive) continue;
        if (!fi->confirmed && fi->tick <= tick) cancel(q, fi);   // its tick was resimulated without it
        else if (tick >= fi->tick + FX_LIFE) release(q, fi);
    }
}

void fx_rollback(FxQueue *q, u64 next_tick)
{
    for (u32 i = 0; i < FX_MAX; i++) {
        FxInst *fi = &q->inst[i];
        if (fi->alive && fi->tick >= next_tick) fi->confirmed = 0;
    }
}

void fx_finalize(FxQueue *q, u64 confirmed_tick)
{
    for (u32 i = 0; i < FX_MAX; i++) {
        FxInst *fi = &q->inst[i];
        if (!fi->alive || fi->final || fi->tick > confirmed_tick || !fi->confirmed) continue;
        fi->final = 1;
        q->finals++;
        if (q->hooks.on_final) q->hooks.on_final(q->hooks.user, fi);
    }
}
