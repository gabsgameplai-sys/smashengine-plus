// trailer.c — see trailer.h.
#include "trailer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "sm_assets.h"
#include "sm_pack.h"
#include "sm_player.h"
#include "sm_sim.h"

#define TR_MAX_CAM 8192
#define TR_MAX_EDIT 512

typedef struct TrCam { u32 t; f32 eye[3], at[3], fov; } TrCam;
typedef struct TrEdit { u32 t; s32 kind, port; f32 x, y, v; s32 facing; bool done; char name[96]; } TrEdit;   // kind 0 place, 1 percent, 2 param
typedef struct TrShade { s32 port; u32 from, to, fade; bool hide; } TrShade;   // hide: not drawn at all from FROM until TO

static struct {
    bool on;
    TrCam *cam;
    s32 ncam;
    TrEdit ed[TR_MAX_EDIT];
    s32 ned;
    TrShade sh[2 * SM_MAX_PORTS];
    s32 nsh;
    bool hide_table;
    FILE *log;
    u32 last_logged;
    bool logged_any;
} T;

bool trailer_load(const char *path, char *err, size_t errlen)
{
    FILE *f = fopen(path, "r");
    if (!f) {
        snprintf(err, errlen, "--trailer: can't open %s", path);
        return false;
    }
    if (!T.cam) T.cam = calloc(TR_MAX_CAM, sizeof *T.cam);
    char ln[512];
    s32 line = 0;
    while (fgets(ln, sizeof ln, f)) {
        line++;
        char *p = ln;
        while (*p == ' ' || *p == '\t') p++;
        if (!*p || *p == '#' || *p == '\n' || *p == '\r') continue;
        u32 t, from, to, fade = 6;
        s32 port, facing;
        f32 x, y, v;
        char name[96];
        TrCam c;
        if (sscanf(p, "cam %u %f %f %f %f %f %f %f", &c.t, &c.eye[0], &c.eye[1], &c.eye[2], &c.at[0], &c.at[1], &c.at[2], &c.fov) == 8) {
            if (T.ncam >= TR_MAX_CAM) continue;
            if (T.ncam && c.t <= T.cam[T.ncam - 1].t) {
                snprintf(err, errlen, "--trailer %s:%d: cam keys must rise in tick", path, (int)line);
                fclose(f);
                return false;
            }
            T.cam[T.ncam++] = c;
        } else if (sscanf(p, "place %u %d %f %f %d", &t, &port, &x, &y, &facing) == 5 && T.ned < TR_MAX_EDIT) {
            T.ed[T.ned++] = (TrEdit){ t, 0, port, x, y, 0.0F, facing, false, { 0 } };
        } else if (sscanf(p, "percent %d %f %u", &port, &v, &t) == 3 && T.ned < TR_MAX_EDIT) {
            T.ed[T.ned++] = (TrEdit){ t, 1, port, 0.0F, 0.0F, v, 0, false, { 0 } };
        } else if (sscanf(p, "shade %d %u %u %u", &port, &from, &to, &fade) >= 3 && T.nsh < 2 * SM_MAX_PORTS) {
            T.sh[T.nsh++] = (TrShade){ port, from, to, fade, false };
        } else if (sscanf(p, "param %u %95s %f", &t, name, &v) == 3 && T.ned < TR_MAX_EDIT) {
            T.ed[T.ned] = (TrEdit){ t, 2, -1, 0.0F, 0.0F, v, 0, false, { 0 } };
            snprintf(T.ed[T.ned++].name, sizeof T.ed[0].name, "%s", name);
        } else if (!strncmp(p, "hide table", 10)) {
            T.hide_table = true;
        } else if (sscanf(p, "hide %d %u %u", &port, &from, &to) == 3 && T.nsh < 2 * SM_MAX_PORTS) {
            T.sh[T.nsh++] = (TrShade){ port, from, to, 0, true };
        } else {
            snprintf(err, errlen, "--trailer %s:%d: not a cam / place / percent / param / shade / hide line", path, (int)line);
            fclose(f);
            return false;
        }
    }
    fclose(f);
    T.on = true;
    SDL_Log("trailer: %s: %d camera keys, %d edits, %d shades", path, (int)T.ncam, (int)T.ned, (int)T.nsh);
    return true;
}

void trailer_log_open(const char *path)
{
    T.log = fopen(path, "w");
    if (T.log) fprintf(T.log, "# tick go session stage_game kM | port game x y lo hi pct stocks hitlag hitstun facing state air xslow ; ...\n");
    T.on = true;
}

// canonical (Melee) units -> the stage's
static f32 canon_k(const World *w) { return sm_units_to_stage(world_assets(w), SM_GAME_MELEE, w->rules.xg_size); }

// A `param` line: the name and value read as a one-entry param pack would be (sm_pack.h: the same names, owners and checks as the lab's
// commits), committed into the World's own table (World.params), which every game's tuned reads consult
static void param_edit(World *w, const TrEdit *e)
{
    char text[192], err[160];
    snprintf(text, sizeof text, "version = 1\nname = \"trailer\"\n[values]\n\"%s\" = %.9g\n", e->name, (double)e->v);
    SmPack pk;
    memset(&pk, 0, sizeof pk);
    if (sm_pack_parse(&pk, text, strlen(text), err, sizeof err) != 0 || pk.n != 1) {
        SDL_Log("trailer: param %s = %g: refused (%s)", e->name, (double)e->v, pk.n ? "not one entry" : err);
        sm_pack_free(&pk);
        return;
    }
    const SmParamCommitResult r = sm_param_commit(&w->params, pk.e[0].sym, pk.e[0].owner, pk.e[0].value);
    SDL_Log("trailer: param %s = %g before World tick %u: %s", e->name, (double)pk.e[0].value, (unsigned)(w->tick + 1u), r == SM_PC_OK ? "committed" : "refused");
    sm_pack_free(&pk);
}

void trailer_between(FSession *s)
{
    if (!T.ned || !s || s->st.phase != SESSION_MATCH) return;
    World *w = &s->sim.world;
    const u32 next = w->tick + 1u;   // (the tick the next step makes)
    for (s32 i = 0; i < T.ned; i++) {
        TrEdit *e = &T.ed[i];
        if (e->done || next < e->t) continue;
        e->done = true;
        if (e->kind == 2) {
            param_edit(w, e);
            continue;
        }
        Entity *f = player_active(w, e->port);
        if (!f) continue;
        if (e->kind == 1) {
            f->fighter.percent = e->v;
            continue;
        }
        const f32 k = canon_k(w) / sm_units_to_stage(world_assets(w), (GameId)f->game, w->rules.xg_size);   // canonical -> the fighter's units
        const bool ok = sim_place_fighter(&s->sim, e->port, e->x * k, e->y * k, e->facing);
        SDL_Log("trailer: place port %d at (%g, %g) facing %d before World tick %u: %s", (int)e->port, (double)e->x, (double)e->y, (int)e->facing,
                (unsigned)next, ok ? "done" : "refused");
    }
}

void trailer_tick(const FSession *s)
{
    if (!T.log || !s || s->st.phase != SESSION_MATCH) return;
    const World *w = &s->sim.world;
    if (T.logged_any && w->tick == T.last_logged) return;
    T.logged_any = true, T.last_logged = w->tick;
    const f32 km = canon_k(w);
    const MatchAssets *as = world_assets(w);
    fprintf(T.log, "%u %u %llu %d %.5f |", (unsigned)w->tick, (unsigned)w->go_tick, (unsigned long long)s->st.tick, as ? (int)as->stage_game : -1, (double)km);
    for (s32 port = 0; port < SM_MAX_PORTS; port++) {
        const Entity *e = player_active_c(w, port);
        if (!e || e->kind != SM_KIND_FIGHTER) continue;
        const Posture *p = &e->posture;
        f32 lo = p->pos.y, hi = p->pos.y;
        for (u32 k = 0; k < SM_HURTBOXES; k++) {
            const Hurtbox *hu = &e->hit.hurt[k];
            if (hu->state == SM_HURT_NONE) continue;
            const f32 r = hu->radius > 0.0F ? hu->radius : hu->b.y;
            if (hu->pos.y + r > hi) hi = hu->pos.y + r;
            if (hu->pos.y - r < lo) lo = hu->pos.y - r;
        }
        const f32 k = sm_units_to_stage(as, (GameId)e->game, w->rules.xg_size) / (km > 0.0F ? km : 1.0F);   // the fighter's units -> canonical
        fprintf(T.log, " %d %d %.3f %.3f %.3f %.3f %.2f %d %d %d %d %d %d %d ;", (int)port, (int)e->game, (double)(p->pos.x * k), (double)(p->pos.y * k),
                (double)(lo * k), (double)(hi * k), (double)e->fighter.percent, w->rules.enabled ? (int)w->rules.stocks[port] : -1, (int)e->fighter.hitlag,
                (int)e->fighter.hitstun, (int)p->facing, (int)e->sm.id, e->situation == SM_AIR ? 1 : 0,
                (int)e->fighter.xslow.left);   // (another game's slow on it: Witch Time on a fighter of another game)
    }
    fputc('\n', T.log);
    fflush(T.log);
}

bool trailer_camera(const World *w, f32 alpha, CameraPersp *cp)
{
    if (!T.ncam || !w) return false;
    const f32 t = (f32)w->tick - 1.0F + alpha;   // (alpha 1: the World's tick; the frame between the last two)
    s32 i = 0;
    while (i + 1 < T.ncam && (f32)T.cam[i + 1].t <= t) i++;
    const TrCam *a = &T.cam[i], *b = i + 1 < T.ncam ? &T.cam[i + 1] : a;
    f32 u = b->t > a->t ? (t - (f32)a->t) / (f32)(b->t - a->t) : 0.0F;
    if (u < 0.0F) u = 0.0F;
    if (u > 1.0F) u = 1.0F;
    const f32 k = canon_k(w);
    f32 e[3], at[3];
    for (int c = 0; c < 3; c++) e[c] = (a->eye[c] + (b->eye[c] - a->eye[c]) * u) * k, at[c] = (a->at[c] + (b->at[c] - a->at[c]) * u) * k;
    memset(cp, 0, sizeof *cp);
    cp->eye = (Vec3){ e[0], e[1], e[2] };
    cp->at = (Vec3){ at[0], at[1], at[2] };
    cp->fovy_deg = a->fov + (b->fov - a->fov) * u;
    return true;
}

f32 trailer_shade(const World *w, s32 port, f32 alpha)
{
    if (!w) return 0.0F;
    const f32 t = (f32)w->tick - 1.0F + alpha;
    for (s32 i = 0; i < T.nsh; i++) {   // (a hide first: it wins over a shade at the same tick)
        const TrShade *s = &T.sh[i];
        if (s->hide && s->port == port && t >= (f32)s->from && t < (f32)s->to) return 2.0F;
    }
    for (s32 i = 0; i < T.nsh; i++) {
        const TrShade *s = &T.sh[i];
        if (s->hide || s->port != port || t < (f32)s->from) continue;
        if (t < (f32)s->to) return 1.0F;
        const f32 f = s->fade ? 1.0F - (t - (f32)s->to) / (f32)s->fade : 0.0F;
        if (f > 0.0F) return f;
    }
    return 0.0F;
}

bool trailer_hide_table(void) { return T.hide_table; }
