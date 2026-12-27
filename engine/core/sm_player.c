// sm_player.c — see sm_player.h.
#include "sm_player.h"

#include <string.h>

#include "sm_param.h"
#include "sm_sim.h"

s32 player_add_body(World *w, Entity *e, SmBodyRole role)
{
    s32 port = e->fighter.port;
    if (port < 0 || port >= SM_MAX_PORTS) return -1;
    PlayerBodies *p = &w->players[port];
    if (p->n >= SM_PLAYER_BODIES) return -1;
    s32 i = p->n++;
    p->slot[i] = (s8)entity_index(w, e);
    e->fighter.role = (u8)role;
    e->fighter.body = (u8)i;
    if (i == 0) p->active = 0;
    if (role == SM_BODY_PARTNER) p->synced |= (u8)(1u << i);
    return i;
}

const Entity *player_body_c(const World *w, s32 port, s32 i)
{
    if (port < 0 || port >= SM_MAX_PORTS) return NULL;
    const PlayerBodies *p = &w->players[port];
    if (i < 0 || i >= p->n || p->slot[i] < 0 || p->slot[i] >= w->nentities) return NULL;
    return &w->entities[p->slot[i]];
}

Entity *player_body(World *w, s32 port, s32 i) { return (Entity *)player_body_c(w, port, i); }

const Entity *player_active_c(const World *w, s32 port)
{
    if (port < 0 || port >= SM_MAX_PORTS) return NULL;
    return player_body_c(w, port, w->players[port].active);
}

Entity *player_active(World *w, s32 port) { return (Entity *)player_active_c(w, port); }

bool player_is_active(const World *w, const Entity *e)
{
    s32 port = e->fighter.port;
    if (port < 0 || port >= SM_MAX_PORTS || !w->players[port].n) return true;
    return e->fighter.body == w->players[port].active && player_body_c(w, port, e->fighter.body) == e;
}

void player_set_active(World *w, s32 port, s32 to)
{
    Entity *old = player_active(w, port), *nw = player_body(w, port, to);
    if (!nw || old == nw) return;
    if (old && old->kind == SM_KIND_FIGHTER) old->kind = SM_KIND_DORMANT;
    nw->kind = SM_KIND_FIGHTER;
    w->players[port].active = (u8)to;
}

s32 player_next_form(const World *w, s32 port)
{
    if (port < 0 || port >= SM_MAX_PORTS) return -1;
    const PlayerBodies *p = &w->players[port];
    const Entity *a = player_active_c(w, port);
    for (s32 k = 1; k < p->n; k++) {
        s32 i = (p->active + k) % p->n;
        const Entity *b = player_body_c(w, port, i);
        // (a split match's twin is no form: it is the other side's, of another game, sm_split.h)
        if (a && (b && (b->game != a->game || b->fighter.role == SM_BODY_TWIN || a->fighter.role == SM_BODY_TWIN ||
                   b->fighter.role == SM_BODY_DONOR || a->fighter.role == SM_BODY_DONOR))) continue;
        if (b && b->kind == SM_KIND_DORMANT && (b->fighter.role == SM_BODY_FORM || b->fighter.role == SM_BODY_LEADER)) return i;
    }
    return -1;
}

Entity *player_form_wake(World *w, Entity *src, s32 to)
{
    s32 port = src->fighter.port;
    Entity *dst = player_body(w, port, to);
    if (!dst || dst == src || !player_is_active(w, src)) return NULL;
    CharId chr = dst->fighter.chr;
    u8 role = dst->fighter.role, body = dst->fighter.body;
    const GameModule *g = entity_game(w, dst);
    world_reset_entity(w, entity_index(w, dst), SM_KIND_FIGHTER, g);
    dst->fighter.chr = chr;
    dst->fighter.port = port;
    dst->fighter.role = role;
    dst->fighter.body = body;
    dst->posture.pos = src->posture.pos;
    dst->posture.pos_prev = src->posture.pos_prev;
    dst->posture.facing = src->posture.facing;
    dst->fighter.percent = src->fighter.percent;
    dst->fighter.jumps_used = src->fighter.jumps_used;
    dst->input = src->input;
    player_set_active(w, port, to);
    return dst;
}

Entity *player_partner(World *w, s32 port)
{
    if (port < 0 || port >= SM_MAX_PORTS) return NULL;
    for (s32 i = 0; i < w->players[port].n; i++) {
        Entity *b = player_body(w, port, i);
        if (b && b->kind == SM_KIND_FIGHTER && b->fighter.role == SM_BODY_PARTNER) return b;
    }
    return NULL;
}

void player_follow_push(World *w, s32 port, const FollowFrame *f)
{
    PlayerBodies *p = &w->players[port];
    p->follow_head = (u8)((p->follow_head + 1u) % SM_FOLLOW_FRAMES);
    p->follow[p->follow_head] = *f;
}

const FollowFrame *player_follow_get(const World *w, s32 port, u32 age)
{
    const PlayerBodies *p = &w->players[port];
    return &p->follow[(p->follow_head + SM_FOLLOW_FRAMES - age % SM_FOLLOW_FRAMES) % SM_FOLLOW_FRAMES];
}

void player_follow_fill(World *w, s32 port, const FollowFrame *f)
{
    for (s32 i = 0; i < SM_FOLLOW_FRAMES; i++) w->players[port].follow[i] = *f;
}

// The generic follow's sync (claims brawl.nana.follow, ult.nana.follow: the games' own rules are unread).
// A partner plays the ring while it is near its leader; one knocked or left more than match.follow.desync
// canonical units away drops out of sync, and a stand-in (not any game's CPU) walks or drifts it back and
// jumps when the leader is well above, until both stand on the ground within match.follow.resync.
// (the distances are the parameters match.follow.desync (30) and match.follow.resync (12))

static void stand_in(const World *w, const Entity *b, const Entity *lead, f32 dx, f32 dy, InputRaw *out)
{
    SmPad p;
    memset(&p, 0, sizeof p);
    if (lead) {
        if (b->situation == SM_GROUND) p.sx = (s8)(dx > 8.0F ? 100 : dx < -8.0F ? -100 : 0);
        else p.sx = (s8)(dx > 4.0F ? 110 : dx < -4.0F ? -110 : 0);
        if ((w->tick % 24u) == 0 && dy > 20.0F && b->fighter.jumps_used < 2) p.buttons = SM_PAD_X;
    }
    const GameModule *g = entity_game(w, b);
    memset(out, 0, sizeof *out);
    if (g->input_from_pad) g->input_from_pad(&p, sm_entity_input_opts(w, b), out);
}

void players_follow_step(World *w)
{
    for (s32 port = 0; port < SM_MAX_PORTS; port++) {
        PlayerBodies *pb = &w->players[port];
        if (pb->n < 2) continue;
        Entity *lead = player_active(w, port);
        bool pushed = false;
        for (s32 i = 0; i < pb->n; i++) {
            Entity *b = player_body(w, port, i);
            if (!b || b->fighter.role != SM_BODY_PARTNER || entity_game(w, b)->own_follow) continue;
            if (!pushed) {
                FollowFrame f;
                memset(&f, 0, sizeof f);
                if (lead) f.in = lead->input.raw, f.pos = lead->posture.pos, f.facing = (f32)lead->posture.facing;
                player_follow_push(w, port, &f);
                pushed = true;
            }
            if (b->kind != SM_KIND_FIGHTER) {
                pb->synced |= (u8)(1u << i);   // (back in play in sync: both come back together)
                continue;
            }
            const GameModule *g = entity_game(w, b);
            f32 k = g->unit_scale > 0.0F ? g->unit_scale : 1.0F;
            bool live = lead && lead != b && lead->kind == SM_KIND_FIGHTER;
            f32 dx = live ? (lead->posture.pos.x - b->posture.pos.x) * k : 0.0F;
            f32 dy = live ? (lead->posture.pos.y - b->posture.pos.y) * k : 0.0F;
            f32 d2 = dx * dx + dy * dy;
            u8 bit = (u8)(1u << i);
            f32 desync = sm_param_f(SM_P_FOLLOW_DESYNC, SM_PARAM_COMMON, w->tick), resync = sm_param_f(SM_P_FOLLOW_RESYNC, SM_PARAM_COMMON, w->tick);
            if (pb->synced & bit) {
                if (!live || d2 > desync * desync) pb->synced &= (u8)~bit;
            } else if (live && d2 < resync * resync && b->situation == SM_GROUND && lead->situation == SM_GROUND) {
                pb->synced |= bit;
            }
            if (g->follow_cpu && g->follow_cpu(w, b, live ? lead : NULL, &b->input.raw)) continue;
            if (pb->synced & bit) b->input.raw = player_follow_get(w, port, g->follow_delay ? g->follow_delay : SM_FOLLOW_DELAY)->in;
            else if (g->follow_input && g->follow_input(w, b, live ? lead : NULL, &b->input.raw)) {}
            else stand_in(w, b, live ? lead : NULL, dx, dy, &b->input.raw);
        }
    }
}
