// sm_hybrid.c — see sm_hybrid.h (research/crossgame.md §19).
#include "sm_hybrid.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "sm_player.h"
#include "sm_sim.h"

_Static_assert(SM_HYBRID_PORTS == SM_MAX_PORTS, "hybrid ports");
_Static_assert(SM_HYBRID_BODIES == SM_PLAYER_BODIES, "hybrid bodies");

static const char *const kGroup[SM_HYG_COUNT] = {
    "none", "wait", "walk", "turn", "dash", "run", "crouch", "jump", "air", "landing", "shield", "ledge", "jab", "ftilt",
    "utilt", "dtilt", "dash_attack", "fsmash", "usmash", "dsmash", "nair", "fair", "bair", "uair", "dair", "neutral_b",
    "side_b", "up_b", "down_b", "grab", "roll", "spotdodge", "airdodge", "taunt", "damage",
};

static bool name_eq(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
    return !*a && !*b;
}

s32 hybrid_group_parse(const char *name, const char **why)
{
    static const struct { const char *alias; u8 g; } kAlias[] = {
        { "standing", SM_HYG_WAIT }, { "stand", SM_HYG_WAIT }, { "squat", SM_HYG_CROUCH }, { "jumps", SM_HYG_JUMP },
        { "jumpsquat", SM_HYG_JUMP }, { "fall", SM_HYG_AIR }, { "dashattack", SM_HYG_DASH_ATTACK },
        { "spot_dodge", SM_HYG_SPOTDODGE }, { "air_dodge", SM_HYG_AIRDODGE }, { "hitstun", SM_HYG_DAMAGE },
    };
    if (why) *why = NULL;
    for (s32 g = 1; g < SM_HYG_COUNT; g++)
        if (name_eq(name, kGroup[g])) return g;
    for (size_t i = 0; i < sizeof kAlias / sizeof kAlias[0]; i++)
        if (name_eq(name, kAlias[i].alias)) return kAlias[i].g;
    if (why && (name_eq(name, "pummel") || name_eq(name, "throws") || name_eq(name, "throw")))
        *why = "pummel and throws are the grab's follow-ups: map `grab`";
    return -1;
}

s32 hybrid_state_by_name(const GameModule *g, const char *name)
{
    if (!g || !g->state_def) return -1;
    for (s32 id = 0; id < 1024; id++) {
        const StateDef *d = g->state_def(id);
        if (d && d->name && name_eq(d->name, name)) return id;
    }
    return -1;
}

s32 hybrid_raw_owner(const HybridDef *d, s32 state)
{
    for (s32 i = 0; i < d->nraw && i < SM_HYBRID_RAW; i++)
        if (d->raw[i].state == state) return d->raw[i].body;
    return -1;
}

// --- setup ------------------------------------------------------------------------------------------------------

bool hybrid_start(Sim *s, s32 port, const HybridDef *def, char *err, size_t errlen)
{
    World *w = &s->world;
    if (port < 0 || port >= SM_MAX_PORTS || !def->on || def->nbodies < 1 || def->nbodies > SM_HYBRID_BODIES)
        return snprintf(err, errlen, "hybrid: a bad definition for port %d", (int)port), false;
    Entity *base = player_active(w, port);
    const CharData *bc = base ? world_char(w, base->fighter.chr) : NULL;
    if (!bc || bc->game != def->body_game[0] || bc->kind != def->kind[0])
        return snprintf(err, errlen, "hybrid %s: port %d's fighter isn't its base", def->name, (int)port), false;
    if (w->players[port].n != 1)
        return snprintf(err, errlen, "hybrid %s: the base brings bodies of its own (research/crossgame.md §19.1)", def->name), false;
    for (s32 k = 1; k < def->nbodies; k++) {
        const GameModule *g = def->body_game[k] < SM_GAME_COUNT ? s->assets->games[def->body_game[k]] : NULL;
        s32 chr = g ? sim_char_for(s->assets, def->body_game[k], def->kind[k]) : -1;
        if (chr < 0) return snprintf(err, errlen, "hybrid %s: donor %d (kind %d) isn't in the match", def->name, (int)k, (int)def->kind[k]), false;
        SmBodySpec b[SM_PLAYER_BODIES];
        if (g->bodies && g->bodies(def->kind[k], b, SM_PLAYER_BODIES - 1))
            return snprintf(err, errlen, "hybrid %s: donor %s brings bodies of its own", def->name, world_char(w, (CharId)chr)->name), false;
        if (!g->hybrid) return snprintf(err, errlen, "hybrid %s: %s fighters can't be donors", def->name, g->name), false;
        Entity *e = sim_add_body(s, port, (CharId)chr, SM_BODY_DONOR);
        if (!e) return snprintf(err, errlen, "hybrid %s: donor %d couldn't be spawned", def->name, (int)k), false;
        if (e->fighter.body != k) return snprintf(err, errlen, "hybrid %s: donor %d took body %d", def->name, (int)k, (int)e->fighter.body), false;
    }
    if (!entity_game(w, base)->hybrid) return snprintf(err, errlen, "hybrid %s: %s fighters can't be hybrids", def->name, entity_game(w, base)->name), false;
    HybridState *h = &w->hybrid;
    h->on = 1;
    h->ports |= (u8)(1u << port);
    h->def[port] = *def;
    memset(&h->p[port], 0, sizeof h->p[port]);
    return true;
}

// --- the frame --------------------------------------------------------------------------------------------------

HybridPlayer *hybrid_player(World *w, s32 port)
{
    if (!w->hybrid.on || port < 0 || port >= SM_HYBRID_PORTS || !(w->hybrid.ports >> port & 1u)) return NULL;
    return &w->hybrid.p[port];
}

const HybridDef *hybrid_def(const World *w, s32 port)
{
    if (!w->hybrid.on || port < 0 || port >= SM_HYBRID_PORTS || !(w->hybrid.ports >> port & 1u)) return NULL;
    return &w->hybrid.def[port];
}

HybridPlayer *hybrid_active(World *w, const Entity *e)
{
    if (!w->hybrid.on || e->kind != SM_KIND_FIGHTER) return NULL;
    HybridPlayer *hp = hybrid_player(w, e->fighter.port);
    return hp && player_is_active(w, e) ? hp : NULL;
}

s32 hybrid_owner(const World *w, s32 port, u8 g)
{
    const HybridDef *d = hybrid_def(w, port);
    if (!d || g == SM_HYG_NONE || g >= SM_HYG_COUNT) return -1;
    u8 o = d->owner[g];
    if (o == SM_HY_BASE) return g == SM_HYG_DAMAGE ? -1 : 0;
    return o < d->nbodies ? o : 0;
}

s32 hybrid_handover(World *w, Entity *from, Entity *to)
{
    s32 port = from->fighter.port;
    HybridPlayer *hp = &w->hybrid.p[port];
    const GameModule *gf = entity_game(w, from), *gt = entity_game(w, to);
    // the player's count takes what `from` did: up by its jumps, or down to its count when that went down (a landing
    // or a revival reset it)
    s32 used = 0, max = 1;
    if (gf->hybrid && gf->hybrid->jumps) gf->hybrid->jumps(w, from, &used, &max);
    if (used < 0) used = 0;
    s32 count = used < hp->given ? used : hp->jumps + (used - hp->given);
    hp->jumps = (u8)(count > 255 ? 255 : count);
    s32 tu = 0, tmax = 1;
    if (gt->hybrid && gt->hybrid->jumps) gt->hybrid->jumps(w, to, &tu, &tmax);
    s32 give = hp->jumps < tmax ? hp->jumps : tmax;
    hp->given = (u8)give;
    split_carry_records(w, (s8)entity_index(w, from), (s8)entity_index(w, to));
    player_set_active(w, port, to->fighter.body);
    hp->swaps++;
    hp->last_swap = w->tick;
    return give;
}

void hybrid_step(World *w)
{
    if (!w->hybrid.on) return;
    for (s32 port = 0; port < SM_HYBRID_PORTS; port++) {
        HybridPlayer *hp = hybrid_player(w, port);
        if (!hp) continue;
        hp->woke = hp->phase = hp->swapping = hp->quiet = hp->hint = 0;   // (the scratch: zero between ticks)
        hp->msid = 0;
        if (!hp->defer) continue;
        Entity *e = player_active(w, port), *to = player_body(w, port, hp->defer - 1);
        const GameModule *g = e ? entity_game(w, e) : NULL;
        if (!e || e->kind != SM_KIND_FIGHTER || !to || to == e || !g->hybrid || !g->hybrid->defer) {
            hp->defer = 0;
            continue;
        }
        GameId was = sim_view_ent(w, e);
        if (g->hybrid->defer(w, e, to)) hp->defer = 0;
        sim_view_as(w, was);
    }
}
