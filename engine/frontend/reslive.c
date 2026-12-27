// reslive.c — the results screen's live winner: its presentation and the taunt cancel (reslive.h). The handoff itself is fsession.c results_handoff.
#include "reslive.h"

#include <stdlib.h>
#include <string.h>

#include "resactor.h"
#include "sm_player.h"
#include "sm_split.h"

typedef struct ResLive {
    ResCam cam;
    u32 serial, t, match;
    bool ok;
} ResLive;

static u32 s_serial;

static s32 live_winner(const FSession *s)
{
    if (!s || s->st.phase != SESSION_RESULTS || !s->sim.world.rules.results) return -1;
    const s32 w = s->st.stats.winner;
    if (w < 0 || w >= SESSION_MAX_PLAYERS) return -1;
    const Entity *e = player_active_c(&s->sim.world, w);
    return e && e->kind == SM_KIND_FIGHTER ? w : -1;
}

bool reslive_active(const FSession *s) { return live_winner(s) >= 0; }

bool reslive_view(const FSession *s, const Sim **sim, s32 *port, f32 *yaw_deg, u32 *serial)
{
    const s32 w = live_winner(s);
    if (w < 0 || !s->sim.assets) return false;
    if (sim) *sim = &s->sim;
    if (port) *port = w;
    const ResLive *r = s->rlive;
    if (r && r->ok && r->match == s->st.match_count) {
        if (yaw_deg) *yaw_deg = r->cam.yaw;
        if (serial) *serial = r->serial;
    } else {   // (no camera step yet: the opening view)
        const Entity *e = player_active_c(&s->sim.world, w);
        if (yaw_deg) *yaw_deg = (e && e->posture.facing < 0 ? -1.0F : 1.0F) * RESCAM_START_OFFSET;
        if (serial) *serial = 0;
    }
    return true;
}

void reslive_camera_step(FSession *s, const SmPad *pad, u32 t)
{
    const s32 w = live_winner(s);
    if (w < 0) return;
    if (!s->rlive) s->rlive = calloc(1, sizeof *s->rlive);
    ResLive *r = s->rlive;
    if (!r) return;
    if (!r->ok || r->match != s->st.match_count) {
        const Entity *e = player_active_c(&s->sim.world, w);
        rescam_init(&r->cam, (e && e->posture.facing < 0 ? -1.0F : 1.0F) * RESCAM_START_OFFSET);
        r->ok = true, r->match = s->st.match_count, r->serial = ++s_serial, r->t = t;
    } else if (t <= r->t) return;   // (a tick again: a rollback's resimulation: the camera doesn't go back, a presentation)
    r->t = t;
    rescam_step(&r->cam, resactor_pad_active(pad));
}

void reslive_camera_reset(FSession *s)
{
    if (s->rlive) s->rlive->ok = false;
}

bool reslive_winner_pad(const FSession *s, const PadFrame *in, SmPad *out) { return resactor_winner_pad(s, in, out); }

static u8 dpad4(u16 b)
{
    return (u8)(((b & SM_PAD_DU) ? 1u : 0u) | ((b & SM_PAD_DD) ? 2u : 0u) | ((b & SM_PAD_DL) ? 4u : 0u) | ((b & SM_PAD_DR) ? 8u : 0u));
}

void reslive_cancel(World *w, s32 port, const SmPad *pad)
{
    const u8 now = dpad4(pad->buttons), prev = w->rules.res_dpad;
    w->rules.res_dpad = now;
    Entity *e = port >= 0 && port < SM_MAX_PORTS ? player_active(w, port) : NULL;
    if (!e || e->kind != SM_KIND_FIGHTER) return;
    const GameModule *gm = entity_game(w, e);
    if (!gm || !gm->results_cancel || split_class(w, e) != SM_SC_TAUNT) return;
    SmPad rest = *pad;
    rest.buttons &= (u16)~(SM_PAD_DU | SM_PAD_DD | SM_PAD_DL | SM_PAD_DR);
    if ((now & (u8)~prev) || resactor_pad_active(&rest)) gm->results_cancel(w, e);
}

const MatchAssets *reslive_flat(FSession *s, const MatchAssets *src)
{
    if (!src) return NULL;
    if (s->rflat && s->rflat_src == src) return s->rflat;
    if (s->rflat) resactor_free_flat(s->rflat);
    s->rflat = resactor_make_flat(src);
    s->rflat_src = s->rflat ? src : NULL;
    return s->rflat;
}

void reslive_free(FSession *s)
{
    free(s->rlive);
    s->rlive = NULL;
    if (s->rflat) {   // (the Sim's context must not keep pointing at it: a later phase that binds nothing)
        if (s->sim.assets == s->rflat) s->sim.assets = NULL;
        if (s->sim.split_assets[0] == s->rflat) s->sim.split_assets[0] = NULL;
        resactor_free_flat(s->rflat);
    }
    s->rflat = NULL, s->rflat_src = NULL;
}
