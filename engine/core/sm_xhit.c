// sm_xhit.c — the cross-game hit boundary (sm_xhit.h).
#include "sm_xhit.h"

#include <string.h>

#include "sm_param.h"
#include "sm_sim.h"

static const XgRules *xg_of(const World *w, const Entity *e)
{
    const GameModule *g = entity_game(w, e);
    return g ? g->xg : NULL;
}

// An article of a game whose `out` describes articles (XgRules.articles), hitting a fighter with hooks.
static bool article_crosses(const World *w, const Entity *art, const Entity *vic)
{
    const XgRules *xa = xg_of(w, art), *xv = xg_of(w, vic);
    if (art->kind != SM_KIND_ARTICLE || vic->kind != SM_KIND_FIGHTER || !xa || !xv || !xa->articles) return false;
    return art->game != vic->game || (w->rules.xg_loopback && xa->articles_loopback);
}

bool xg_loopback_pair(const World *w, const Entity *a, const Entity *b)
{
    return w->rules.xg_loopback || a->side != b->side;   // (a split's two sides: research/crossgame.md §18.12)
}

bool xg_crossing(const World *w, const Entity *atk, const Entity *vic)
{
    if (atk->kind == SM_KIND_ARTICLE) return article_crosses(w, atk, vic);
    if (atk->kind != SM_KIND_FIGHTER || vic->kind != SM_KIND_FIGHTER) return false;
    if (atk->game == vic->game && !xg_loopback_pair(w, atk, vic)) return false;
    return xg_of(w, atk) && xg_of(w, vic);
}

bool xg_refused(const World *w, const Entity *a, const Entity *b)
{
    if (a->game == b->game) return false;
    // fighters with hooks on both sides cross, and articles of games that describe them on fighters;
    // anything else of two games passes through (items: none in mixed matches; an article meeting another
    // game's article: xg_detect_articles)
    if (a->kind == SM_KIND_FIGHTER && b->kind == SM_KIND_FIGHTER) return !(xg_of(w, a) && xg_of(w, b));
    return !article_crosses(w, a, b);
}

// A line of game g's view of the stage as the stage's own line: a ledge's identity across games (a split
// polyline's segments name the polyline; the facing tells its two ends apart).
s32 xg_line_key(const World *w, u32 g, s32 line)
{
    const StageView *v = world_view_for(w, (GameId)g);
    return v && line >= 0 && line < v->stage.nlines ? v->line_orig[line] : line;
}

// Other games' fighters holding the ledge (line, facing) of e's view: the first from `from`, or -1.
static s32 ledge_holder(const World *w, const Entity *e, s32 line, s32 facing, s32 from)
{
    if (line < 0) return -1;
    s32 key = xg_line_key(w, e->game, line);
    for (s32 i = from; i < w->nentities; i++) {
        const Entity *o = &w->entities[i];
        if (o == e || o->kind != SM_KIND_FIGHTER || entity_peer(o, e)) continue;
        if (o->fighter.port == e->fighter.port) continue;   // a player's own bodies share a ledge
        if (o->side != e->side) continue;   // another stage's ledges (sm_split.h)
        const XgRules *x = xg_of(w, o);
        s32 f = 0, held = x && x->ledge_held ? x->ledge_held(w, o, &f) : -1;
        if (held >= 0 && f == facing && xg_line_key(w, o->game, held) == key) return i;
    }
    return -1;
}

void xg_jostle_begin(World *w)
{
    Sim *s = sim_of(w);
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *o = &w->entities[i];
        s->xg_jbox[i].ok = 0;
        const XgRules *x = o->kind == SM_KIND_FIGHTER ? xg_of(w, o) : NULL;
        if (!x) continue;
        f32 lo, hi;
        if (x->jostle_box) {
            if (!x->jostle_box(w, o, &lo, &hi)) continue;
        } else {
            if (o->situation != SM_GROUND) continue;
            lo = o->posture.pos.x + o->coll.diamond.left;
            hi = o->posture.pos.x + o->coll.diamond.right;
        }
        s->xg_jbox[i].ok = 1;
        s->xg_jbox[i].lo = lo;
        s->xg_jbox[i].hi = hi;
        s->xg_jbox[i].floor = o->situation == SM_GROUND ? xg_line_key(w, o->game, o->coll.floor_line) : -1;
    }
}

bool xg_jostle_other(const World *w, const Entity *self, const Entity *o, XJostle *out)
{
    if (o == self || o->kind != SM_KIND_FIGHTER || entity_peer(o, self)) return false;
    // a split match's other side stands on another stage: no push between the sides (research/crossgame.md §18.6)
    if (o->side != self->side) return false;
    s32 i = entity_index(w, o);
    const Sim *s = sim_ofc(w);
    if (i < 0 || i >= SM_MAX_ENTITIES || !s->xg_jbox[i].ok) return false;
    // a grabber and the fighter it holds don't push each other (no game's catch does: the held body is pinned to the hold point,
    // so its box would push the grabber along the floor for the whole hold, research/crossgame.md section 12.1)
    s32 me = entity_index(w, self);
    for (u32 k = 0; k < w->xholds.n; k++) {
        const XHold *h = &w->xholds.h[k];
        if ((h->holder == me && h->held == i) || (h->holder == i && h->held == me)) return false;
    }
    f32 k = xg_unit_ratio(w, o, self);
    out->lo = s->xg_jbox[i].lo * k;
    out->hi = s->xg_jbox[i].hi * k;
    out->floor = s->xg_jbox[i].floor;
    return true;
}

bool xg_floor_shared(const World *w, const Entity *self, const XJostle *J)
{
    if (J->floor < 0 || self->situation != SM_GROUND) return false;
    s32 mine = self->coll.floor_line;
    if (J->floor == xg_line_key(w, self->game, mine)) return true;
    Stage st = world_stage_view_for(w, (GameId)self->game);
    if (mine < 0 || mine >= st.nlines) return false;
    return J->floor == xg_line_key(w, self->game, st.lines[mine].next) || J->floor == xg_line_key(w, self->game, st.lines[mine].prev);
}

bool xg_ledge_taken(const World *w, const Entity *e, s32 line, s32 facing) { return ledge_holder(w, e, line, facing, 0) >= 0; }

bool xg_ledge_catch(World *w, Entity *e, s32 line, s32 facing)
{
    s32 i = ledge_holder(w, e, line, facing, 0);
    if (i < 0) return true;
    const XgRules *xe = xg_of(w, e);
    if (!xe || !xe->ledge_trump || w->rules.xg_ledge_trump == SM_XG_TRUMP_EXCLUSIVE) return false;
    for (; i >= 0; i = ledge_holder(w, e, line, facing, i + 1)) {
        Entity *o = &w->entities[i];
        const XgRules *x = xg_of(w, o);
        if (!x || !x->ledge_release) return false;   // a holder its game can't let go of
        GameId was = sim_view_ent(w, o);
        x->ledge_release(w, o);
        sim_view_as(w, was);
    }
    return true;
}

f32 xg_unit_ratio(const World *w, const Entity *from, const Entity *to)
{
    if (from->game == to->game) return 1.0F;
    const MatchAssets *a = world_assets(w);
    f32 x = sm_game_scale(a, from->game, w->rules.xg_size), y = sm_game_scale(a, to->game, w->rules.xg_size);
    if (x == y) return 1.0F;
    return x / y;
}

f32 xg_revival_rise(const World *w, const Entity *e, Vec2 at, f32 rise)
{
    const MatchAssets *a = world_assets(w);
    if (!a->stage_game || a->stage_game == e->game) return rise;
    const Stage *st = world_stage_for(w, e->game);
    f32 top = st->blast.top - sm_param_f(SM_P_XG_REVIVAL_ROOM, SM_PARAM_COMMON, w->tick) / sm_game_scale(a, e->game, w->rules.xg_size);
    if (st->camera.top > at.y && st->camera.top < top) top = st->camera.top;
    f32 room = top - at.y;
    if (room < 0.0F) room = 0.0F;
    return rise < room ? rise : room;
}

s32 xg_store(World *w, const XHit *h)
{
    XHitLog *l = &w->xhits;
    if (l->n >= SM_XHITS) {
        w->hitlog.overflow = 1;
        return -1;
    }
    s32 i = (s32)l->n++;
    l->h[i] = *h;
    l->h[i].self = (s8)i;
    return i;
}

const XHit *xg_get(const World *w, s32 i) { return i >= 0 && (u32)i < w->xhits.n ? &w->xhits.h[i] : NULL; }

void xg_back(World *w, const XHit *h, XHitResult *r)
{
    if (h->attacker < 0 || h->attacker >= w->nentities || (h->flags & (XHF_DEFERRED | XHF_THROW))) return;
    Entity *atk = &w->entities[h->attacker];
    const XgRules *x = xg_of(w, atk);
    if (!x || !x->back) return;
    const Entity *vic = h->target >= 0 && h->target < w->nentities ? &w->entities[h->target] : NULL;
    r->cross = vic && xg_cross(atk, vic);
    if (r->cross) {
        // xgame.hitlag (crossgame.md §2.6): the victim's game set r->hitlag; LONGER takes the attacker
        // game's own number when it is longer
        if (w->rules.xg_hitlag == SM_XG_HITLAG_LONGER && h->hitlag > r->hitlag) r->hitlag = h->hitlag;
        f32 k = xg_unit_ratio(w, vic, atk);
        r->push_x *= k;
    } else {
        r->hitlag = -1;
        r->push_x = 0.0F;
    }
    x->back(w, atk, h, r);
}

// --- per-pair multipliers (parameters xg.hit.*, owner (attacker's game, victim's game); research/param_census_engine.md
// "Per-pair multipliers (as built)"). One place scales the attacker -> target XHit, so every cross-game hit, whichever
// game describes it and whichever game takes it in, carries the same numbers. At 1.0 (the default) nothing is touched.
// Only pairs of two different games: a same-game pair (the loopback) is never scaled.
typedef struct PairMul {
    f32 damage, kb, hitlag, shield;
    bool any;
} PairMul;

static PairMul pair_mul(const World *w, const Entity *a, const Entity *b)
{
    PairMul p = { 1.0F, 1.0F, 1.0F, 1.0F, false };
    if (a->game == b->game) return p;
    u32 o = sm_param_pair(a->game, b->game);
    p.damage = sm_param_f(SM_P_XG_HIT_DAMAGE_MUL, o, w->tick);
    p.kb = sm_param_f(SM_P_XG_HIT_KB_MUL, o, w->tick);
    p.hitlag = sm_param_f(SM_P_XG_HIT_HITLAG_MUL, o, w->tick);
    p.shield = sm_param_f(SM_P_XG_HIT_SHIELD_MUL, o, w->tick);
    p.any = p.damage != 1.0F || p.kb != 1.0F || p.hitlag != 1.0F || p.shield != 1.0F;
    return p;
}

// Whole frames n scaled by m: to the nearest, 0 stays 0, a nonzero count only goes to 0 for m == 0.
static s32 scale_frames(s32 n, f32 m)
{
    if (n <= 0 || m <= 0.0F) return m <= 0.0F ? 0 : n;
    s32 r = (s32)((f32)n * m + 0.5F);
    return r < 1 ? 1 : r;
}

static void pair_apply(const PairMul *p, XHit *h)
{
    if (!p->any) return;
    // damage: the percent added (and so the shield's base and the victim's own hitlag, which take it as dealt). kb_damage, the
    // `d` of the knockback formula, stays: damage and knockback are separate knobs (the percent after the hit still enters the
    // formula, so a larger damage moves knockback a little)
    if (p->damage != 1.0F) h->damage *= p->damage;
    // knockback: every victim game's formula is (growth * f(weight, percent, d, wkb) + base), then its cap; scaling the growth
    // and the base scales it exactly (wkb enters f non-linearly and is left alone). kb_mul is not used: only SSB64 and Smash 4
    // victims read it.
    if (p->kb != 1.0F) h->kbg *= p->kb, h->bkb *= p->kb;
    // hitlag: the victim games that read hitlag_mul (all five) scale their own hitlag before their own rounding; a mul of 0
    // is a tiny positive one (SSB64 reads 0 as 1). The attacker's count (hitlag, for LONGER) is rounded to the nearest.
    if (p->hitlag != 1.0F) {
        h->hitlag_mul *= p->hitlag > 0.0F ? p->hitlag : 1e-6F;
        h->hitlag = scale_frames(h->hitlag, p->hitlag);
    }
    if (p->shield != 1.0F) h->shield_damage *= p->shield;
}

void xg_pair_scale(const World *w, const Entity *atk, const Entity *vic, XHit *h)
{
    PairMul p = pair_mul(w, atk, vic);
    pair_apply(&p, h);
}

f32 xg_hit_hitlag_mul(const World *w, const Entity *atk, const Entity *vic)
{
    return atk->game == vic->game ? 1.0F : sm_param_f(SM_P_XG_HIT_HITLAG_MUL, sm_param_pair(atk->game, vic->game), w->tick);
}

// The XHits of `a`'s hitboxes against `b`, in b's units.
// --- hit sounds across games (sm_xhit.h; crossgame.md §2.13): cosmetic, events only -----------------------------------
// The routing is a presentation setting of this process (the frontend's), never in the World: every Sim here emits by it.
static u32 s_xs_mode = SM_XS_ATTACKER;
void xg_sound_set_mode(u32 mode) { s_xs_mode = mode < SM_XS_COUNT ? mode : SM_XS_ATTACKER; }

static const XgRules *xg_game(const World *w, u32 game)
{
    const MatchAssets *a = world_assets(w);
    return game > 0 && game < SM_GAME_COUNT && a->games[game] ? a->games[game]->xg : NULL;
}

u32 xg_sound_guess(const XHit *h)
{
    u32 k = SM_SK_PUNCH;
    switch (h->element) {
    case SM_EL_FIRE: k = SM_SK_FIRE; break;
    case SM_EL_ELECTRIC: k = SM_SK_ELECTRIC; break;
    case SM_EL_SLASH: k = SM_SK_SLASH; break;
    case SM_EL_ICE: k = SM_SK_ICE; break;
    case SM_EL_DARK: k = SM_SK_MAGIC; break;
    case SM_EL_COIN: k = SM_SK_COIN; break;
    default: break;
    }
    f32 d = h->damage;
    return xsnd(k, d < 5.0F ? SM_SL_S : d < 10.0F ? SM_SL_M : d < 17.0F ? SM_SL_L : SM_SL_LL);
}

u32 xg_sound_of(const World *w, const XHit *h)
{
    const XgRules *x = xg_game(w, h->game);
    const Entity *atk = h->attacker >= 0 && h->attacker < w->nentities ? &w->entities[h->attacker] : NULL;
    u32 ks = x && x->sound_kind && atk ? x->sound_kind(w, atk, h) : 0;
    return xsnd_kind(ks) != SM_SK_NONE ? ks : xg_sound_guess(h);
}

// One game's hit sound, its events going out as that game's (Sim.emit_as).
static bool play_as(World *w, u32 game, Entity *emitter, const Entity *atk, const XHit *h, bool native, u32 ks)
{
    const XgRules *x = xg_game(w, game);
    if (!x || !x->play_hit || !emitter) return false;
    Sim *s = sim_of(w);
    u8 was = s->emit_as;
    s->emit_as = (u8)(game + 1);
    bool ok = x->play_hit(w, emitter, atk, h, native, ks);
    s->emit_as = was;
    return ok;
}

void xg_sound_hit(World *w, Entity *vic, const XHit *h)
{
    if (!h || !vic || h->game == vic->game || h->attacker < 0 || h->attacker >= w->nentities) return;
    Entity *atk = &w->entities[h->attacker];
    if (s_xs_mode == SM_XS_VICTIM) {   // the victim's game, by the shared kind
        if (play_as(w, vic->game, vic, atk, h, false, xg_sound_of(w, h))) return;
    } else if (s_xs_mode == SM_XS_STAGE) {   // the stage's game, by the shared kind (its own when it is the attacker's)
        u32 g = world_assets(w)->stage_game;
        if (g == h->game) {
            if (play_as(w, g, atk, atk, h, true, 0)) return;
        } else if (g > 0 && g < SM_GAME_COUNT) {
            Entity *on = vic->game == g ? vic : atk->game == g ? atk : vic;
            if (play_as(w, g, on, atk, h, false, xg_sound_of(w, h))) return;
        }
    }
    // the attacker's game: its own sound for the hitbox, else its own of the shared kind; else the victim's of that kind
    if (play_as(w, h->game, atk, atk, h, true, 0)) return;
    u32 ks = xg_sound_of(w, h);
    if (play_as(w, h->game, atk, atk, h, false, ks)) return;
    play_as(w, vic->game, vic, atk, h, false, ks);
}

bool xg_clank_sound_mine(const XHit *mine, const XHit *theirs, bool tester)
{
    return mine->priority > theirs->priority || (mine->priority == theirs->priority && tester);
}

bool xg_clank_muted(const World *w, const Entity *e)
{
    s32 i = entity_index(w, e);
    if (i < 0 || i >= SM_MAX_ENTITIES) return false;
    u32 until = sim_ofc(w)->xg_clank_mute[i];
    return until && w->tick < until && w->tick + 2u >= until;
}

// A cross-game clank: both sides' own clank sounds muted this tick and the next (the rebound that plays them may start then)
// True when this pair clanked already this tick (two hitboxes of each, a sound already played: one per pair)
static bool clank_mute(World *w, const Entity *a, const Entity *b)
{
    Sim *s = sim_of(w);
    s32 ia = entity_index(w, a), ib = entity_index(w, b);
    bool again = ia >= 0 && ia < SM_MAX_ENTITIES && ib >= 0 && ib < SM_MAX_ENTITIES && s->xg_clank_mute[ia] == w->tick + 2u &&
                 s->xg_clank_mute[ib] == w->tick + 2u;
    if (ia >= 0 && ia < SM_MAX_ENTITIES) s->xg_clank_mute[ia] = w->tick + 2u;
    if (ib >= 0 && ib < SM_MAX_ENTITIES) s->xg_clank_mute[ib] = w->tick + 2u;
    return again;
}

// ... and its one sound: the stronger hitbox's game's (a tie: the tester's), on its own entity
static void clank_sound(World *w, Entity *tester, const XHit *tm, Entity *other, const XHit *om)
{
    bool t = xg_clank_sound_mine(tm, om, true);
    Entity *e = t ? tester : other;
    const XgRules *x = xg_game(w, e->game);
    if (!x || !x->play_clank) {   // (a game with no clank sound of its own, SSB64's: the other's, rather than none)
        t = !t;
        e = t ? tester : other;
        x = xg_game(w, e->game);
    }
    if (!x || !x->play_clank) return;
    Sim *s = sim_of(w);
    u8 was = s->emit_as;
    s->emit_as = (u8)(e->game + 1);
    x->play_clank(w, e, t ? tm : om, t ? om : tm);
    s->emit_as = was;
}

static u32 describe(World *w, const Entity *a, const Entity *b, XHit *out)
{
    const XgRules *x = xg_of(w, a);
    if (!x || !x->out) return 0;
    u32 m = x->out(w, a, b, out);
    PairMul pm = pair_mul(w, a, b);
    f32 k = xg_unit_ratio(w, a, b);
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        if (!(m & (1u << i))) continue;
        XHit *h = &out[i];
        h->game = (u8)a->game;
        h->attacker = (s8)entity_index(w, a);
        h->target = (s8)entity_index(w, b);
        h->hitbox = (s8)i;
        h->self = -1;
        h->contact = 0;
        pair_apply(&pm, h);
        if (k != 1.0F) {
            h->pos = v3(h->pos.x * k, h->pos.y * k, h->pos.z * k);
            h->pos_prev = v3(h->pos_prev.x * k, h->pos_prev.y * k, h->pos_prev.z * k);
            h->radius *= k;
        }
    }
    return m;
}

// Does XHit h's swept sphere touch the sphere (c, r)? (its units)
static bool touches(const XHit *h, Vec3 c, f32 r) { return hit_test_capsules(h->pos_prev, h->pos, h->radius, c, c, r); }

bool xg_meets_sphere(World *w, const Entity *atk, const Entity *searcher, Vec3 c, f32 r)
{
    if (!xg_crossing(w, atk, searcher)) return false;
    XHit ah[SM_HITBOXES];
    u32 m = describe(w, atk, searcher, ah);
    for (u32 i = 0; m && i < SM_HITBOXES; i++)
        if ((m & (1u << i)) && touches(&ah[i], c, r)) return true;
    return false;
}

// A holder's hits on the fighter it holds across games (pummels, or any of its hitboxes): the damage only
// (XgRules.held_hit), each hitbox group once, the attacker told as for a hit.
static void held_hits(World *w, Entity *atk, Entity *vic, const XgRules *xv, XHit *ah, u32 cand)
{
    s32 vi = entity_index(w, vic);
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        if (!(cand & (1u << i)) || !hitbox_may_hit(&atk->hit.hb[i], (s8)vi)) continue;
        for (u32 j = 0; j < vic->hit.body.nhurt && j < SM_HURTBOXES; j++) {
            const Hurtbox *hu = &vic->hit.hurt[j];
            if (hu->state == SM_HURT_NONE) break;
            if (hu->state == SM_HURT_INTANGIBLE || !xv->test_hurt || !xv->test_hurt(w, vic, &ah[i], j)) continue;
            s32 k = xg_store(w, &ah[i]);
            if (k < 0) break;
            XHit *h = &w->xhits.h[k];
            h->contact = SM_XC_HIT;
            if (xv->held_hit) xv->held_hit(w, vic, h);
            xg_sound_hit(w, vic, h);   // (a pummel's sound: the grabber's game's, §2.13)
            XHitResult r;
            memset(&r, 0, sizeof r);
            r.contact = SM_XC_HIT;
            r.record = SM_REC_HURT;
            r.counted = 1;
            r.dealt = (s32)h->damage;
            r.hitlag = (h->flags & XHF_NO_HITLAG) ? 0 : h->hitlag;   // the victim is held: the attacker's own
            xg_back(w, h, &r);
            break;
        }
    }
}

// Another game's article against the fighter's reflector (a reflect) or absorber (sm_article.h), before its
// shield and body: the article's game applies it (ArticleRules), the fighter's reacts (XgRules.reflected).
// A game's own articles meet its reflectors in its own Detect.
static u32 reflector(World *w, Entity *atk, Entity *vic, const XgRules *xv, XHit *ah, u32 cand)
{
    const Reflector *rf = &vic->hit.reflect;
    s32 vi = entity_index(w, vic);
    if ((!rf->mode && !xv->test_reflect) || atk->game == vic->game) return cand;
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        if (!(cand & (1u << i)) || !hitbox_may_hit(&atk->hit.hb[i], (s8)vi)) continue;
        // (the fighter's game's own reflector and absorber where it has its own (Melee's: their centres placed on their first test, the
        // absorber apart from the reflector), else the shared one)
        u8 met = xv->test_reflect ? xv->test_reflect(w, vic, &ah[i]) : touches(&ah[i], rf->pos, rf->radius) ? rf->mode : 0;
        if (!met) continue;
        bool absorbed = false;
        if (!((met & SM_RFL_REFLECT) && (ah[i].flags & XHF_REFLECTABLE) && article_reflect(w, atk, i, vic))) {
            if (!((met & SM_RFL_ABSORB) && (ah[i].flags & XHF_ABSORBABLE) && (xv->test_reflect ? article_absorb_met(w, atk, i, vic) : article_absorb(w, atk, i, vic))))
                continue;
            absorbed = true;
        }
        hitbox_record_group(&atk->hit, atk->hit.hb[i].group, (s8)vi, absorbed ? SM_REC_ABSORB : SM_REC_REFLECT, 0, SM_HIT_RECORDS);
        s32 k = xg_store(w, &ah[i]);
        if (k >= 0) w->xhits.h[k].contact = absorbed ? SM_XC_ABSORB : SM_XC_REFLECT;
        HitEvent *ev = hitlog_add(w, absorbed ? SM_HEV_ABSORB : SM_HEV_REFLECT, (s8)entity_index(w, atk), (s8)vi);
        if (ev) {
            ev->hitbox = (s8)i;
            ev->damage = ah[i].damage;
            ev->xg = (s8)k;
        }
        if (k >= 0 && xv->reflected) xv->reflected(w, vic, &w->xhits.h[k], absorbed);
        return 0;   // turned or taken: nothing else of it meets this fighter this frame
    }
    return cand;
}

// The same order as hit_detect_victim's native body (sm_hit.c), each step through the games' hooks:
// clanks, the shield, then the hurtboxes. An article meets the reflector first and clanks with nothing
// here; a holder's hits on the fighter it holds across games are pummels.
// An inert hitbox (XHF_INERT: Melee's, Raptor Boost's start and Peach Bomber's) on another game's fighter: it deals nothing and the victim's
// game takes nothing in (no damage, no hit effect, no sound); only the touch goes back to its attacker, whose callbacks read whom it touched
// (Melee's unk_gobj, ftColl_80078C70). Within one game (the loopback) the game's own in hook handles it.
static bool inert_touch(World *w, const Entity *atk, const Entity *vic, s32 k, u8 record)
{
    XHit *h = &w->xhits.h[k];
    if (!(h->flags & XHF_INERT) || !xg_cross(atk, vic)) return false;
    XHitResult r;
    memset(&r, 0, sizeof r);
    h->contact = SM_XC_TOUCH;
    r.contact = SM_XC_TOUCH;
    r.record = record;
    r.hitlag = -1;
    xg_back(w, h, &r);
    return true;
}

void xg_detect_pair(World *w, Entity *atk, Entity *vic, const HitDetect *d, bool later)
{
    const XgRules *xa = xg_of(w, atk), *xv = xg_of(w, vic);
    if (!xa || !xv) return;
    s32 vi = entity_index(w, vic);
    XHit ah[SM_HITBOXES], vh[SM_HITBOXES];
    u32 cand = describe(w, atk, vic, ah);
    if (!cand) return;
    bool article = atk->kind == SM_KIND_ARTICLE;
    if (w->xholds.n && !article) {
        s32 ai = entity_index(w, atk);
        if (xg_held_by(w, vic) == ai) {
            held_hits(w, atk, vic, xv, ah, cand);
            return;
        }
        if (xg_held_by(w, atk) == vi) return;   // (a held fighter's hitboxes are off)
    }
    if (article) {
        cand = reflector(w, atk, vic, xv, ah, cand);
        if (!cand) return;
    }

    // Clanks: tested once per pair, where both games would (the later-only rule of either wins).
    bool later_only = xa->clank_later_only || xv->clank_later_only;
    // (an article clanks with a fighter's hitbox only within its own game: the loopback's; across games its game
    // and the fighter's never meet hitbox to hitbox)
    if ((!article || atk->game == vic->game) && d->clank && xv->test_clank && xv->clank && xa->clank && (!later_only || later)) {
        u32 own = describe(w, vic, atk, vh);
        for (u32 i = 0; own && i < SM_HITBOXES; i++) {
            if (!(cand & (1u << i))) continue;
            for (u32 j = 0; j < SM_HITBOXES; j++) {
                if (!(own & (1u << j))) continue;
                if (!(ah[i].flags & XHF_CLANK) || !(vh[j].flags & XHF_CLANK)) continue;
                if (!xv->test_clank(w, &vh[j], &ah[i])) continue;
                s32 si = xg_store(w, &ah[i]), sj = xg_store(w, &vh[j]);
                if (si < 0 || sj < 0) continue;
                w->xhits.h[si].contact = w->xhits.h[sj].contact = SM_XC_CLANK;
                // its one sound (§2.13): both games' own clank sounds muted first, as the hooks below may enter the rebound
                // that plays them
                bool cross_clank = xg_cross(atk, vic), sounded = cross_clank && clank_mute(w, atk, vic);
                // the tester (whose Detect found it) first, as each game logs its own clanks
                xv->clank(w, vic, &w->xhits.h[sj], atk, &w->xhits.h[si], true);
                xa->clank(w, atk, &w->xhits.h[si], vic, &w->xhits.h[sj], false);
                if (cross_clank && !sounded) clank_sound(w, vic, &w->xhits.h[sj], atk, &w->xhits.h[si]);
                // a stopped hitbox is out for this pair, with its whole group: the records say so
                own &= describe(w, vic, atk, vh);
                cand &= describe(w, atk, vic, ah);
                if (!(cand & (1u << i))) break;
            }
        }
    }
    if (!cand) return;

    if (d->shield_up ? d->shield_up(w, vic) : vic->hit.shield.active) {
        for (u32 i = 0; i < SM_HITBOXES; i++) {
            if (!(cand & (1u << i))) continue;
            if (article && !(ah[i].flags & XHF_SHIELDABLE)) continue;   // it passes through shields
            if (!hitbox_may_hit(&atk->hit.hb[i], (s8)vi)) continue;   // its group was stopped already
            if (!xv->test_shield || !xv->test_shield(w, vic, &ah[i])) continue;
            s32 k = xg_store(w, &ah[i]);
            if (k < 0) continue;
            if (inert_touch(w, atk, vic, k, SM_REC_SHIELD)) continue;
            w->xhits.h[k].contact = SM_XC_SHIELD;
            xv->in(w, vic, &w->xhits.h[k], SM_XC_SHIELD, 0);
        }
        cand &= describe(w, atk, vic, ah);
    }
    bool open = d->hurt_open ? d->hurt_open(w, vic)
                             : (vic->hit.body.state != SM_HURT_INTANGIBLE && vic->hit.body.timed != SM_HURT_INTANGIBLE);
    if (!open) return;
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        if (!(cand & (1u << i))) continue;
        if (!hitbox_may_hit(&atk->hit.hb[i], (s8)vi)) continue;   // its group connected already
        for (u32 j = 0; j < vic->hit.body.nhurt && j < SM_HURTBOXES; j++) {
            const Hurtbox *hu = &vic->hit.hurt[j];
            if (hu->state == SM_HURT_NONE) break;
            if (hu->state == SM_HURT_INTANGIBLE) continue;
            if (!xv->test_hurt || !xv->test_hurt(w, vic, &ah[i], j)) continue;
            s32 k = xg_store(w, &ah[i]);
            if (k >= 0 && inert_touch(w, atk, vic, k, SM_REC_HURT)) break;
            if (k >= 0) {
                w->xhits.h[k].contact = SM_XC_HIT;
                xv->in(w, vic, &w->xhits.h[k], SM_XC_HIT, j);
                // what the contact changed on the attacker's side (a phantom's memory) shows in the rest of
                // its hitboxes' descriptions; records are checked above, as the native loop does
                describe(w, atk, vic, ah);
            }
            break;
        }
    }
}

bool xg_cross(const Entity *a, const Entity *b) { return a->game != b->game; }

// Hits found before a same-frame grab (xgame.grab_priority BOTH, xg_capture) land on the grabber here, at the
// start of its Detect, as another game's hits: its game tests them against its body again (it hasn't moved)
// and takes them in. Nothing goes back to the attacker, held by then (XHF_DEFERRED).
void xg_detect_deferred(World *w, Entity *vic)
{
    const XgRules *xv = xg_of(w, vic);
    s32 vi = entity_index(w, vic);
    if (!xv || !xv->in) return;
    for (u32 k = 0; k < w->xhits.n; k++) {
        XHit *h = &w->xhits.h[k];
        if (h->contact != SM_XC_PENDING || h->target != vi) continue;
        h->contact = 0;
        for (u32 j = 0; j < vic->hit.body.nhurt && j < SM_HURTBOXES; j++) {
            const Hurtbox *hu = &vic->hit.hurt[j];
            if (hu->state == SM_HURT_NONE) break;
            if (hu->state == SM_HURT_INTANGIBLE || !xv->test_hurt || !xv->test_hurt(w, vic, h, j)) continue;
            h->contact = SM_XC_HIT;
            xv->in(w, vic, h, SM_XC_HIT, j);
            break;
        }
    }
}

// --- grabs across games -------------------------------------------------------------------------------------

static XHold *hold_of_held(World *w, s32 v)
{
    for (u32 k = 0; k < w->xholds.n; k++)
        if (w->xholds.h[k].held == v) return &w->xholds.h[k];
    return NULL;
}

static void hold_free(World *w, XHold *h)
{
    XHoldLog *l = &w->xholds;
    u32 k = (u32)(h - l->h);
    for (; k + 1 < l->n; k++) l->h[k] = l->h[k + 1];
    if (l->n) l->n--;
    memset(&l->h[l->n], 0, sizeof l->h[l->n]);
}

s32 xg_held_by(const World *w, const Entity *v)
{
    s32 i = entity_index(w, v);
    for (u32 k = 0; k < w->xholds.n; k++)
        if (w->xholds.h[k].held == i) return w->xholds.h[k].holder;
    return -1;
}

bool xg_hold_anchor_at(World *w, const Entity *v, const Entity *to, Vec3 *out)
{
    const XgRules *xv = xg_of(w, v);
    if (v->kind != SM_KIND_FIGHTER || !xv) return false;
    GameId was = sim_view_ent(w, v);
    Vec3 an = xv->hold_anchor ? xv->hold_anchor(w, v) : v3(0.0F, (v->coll.diamond.top + v->coll.diamond.bottom) * 0.5F, 0.0F);
    sim_view_as(w, was);
    f32 r = xg_unit_ratio(w, v, to);
    *out = v3((v->posture.pos.x + an.x) * r, (v->posture.pos.y + an.y) * r, (v->posture.pos.z + an.z) * r);
    return true;
}

s32 xg_holding(const World *w, const Entity *g)
{
    s32 i = entity_index(w, g);
    for (u32 k = 0; k < w->xholds.n; k++)
        if (w->xholds.h[k].holder == i) return w->xholds.h[k].held;
    return -1;
}

bool xg_is_held(const World *w, s32 i)
{
    for (u32 k = 0; k < w->xholds.n; k++)
        if (w->xholds.h[k].held == i) return true;
    return false;
}

bool xg_grab_crossing(const World *w, const Entity *g, const Entity *v)
{
    if (g->kind != SM_KIND_FIGHTER || v->kind != SM_KIND_FIGHTER || entity_peer(g, v)) return false;
    const XgRules *xg = xg_of(w, g), *xv = xg_of(w, v);
    return xg && xv && xg->holding && xv->capturable && xv->capture;
}

static bool test_grab_default(World *w, Entity *v, const XgRules *xv, const XHit *box, u32 j)
{
    const Hurtbox *hu = &v->hit.hurt[j];
    if (!(hu->flags & SM_HURTF_GRABBABLE) || hu->state != SM_HURT_NORMAL) return false;
    return xv->test_hurt && xv->test_hurt(w, v, box, j);
}

// The grab box against v's hurtboxes through v's game's geometry (XgRules.test_grab), in v's units.
static bool grab_touch(World *w, const Entity *g, const Entity *v, const XgRules *xv, Vec3 p0, Vec3 p1, f32 radius, bool ground, bool air)
{
    f32 k = xg_unit_ratio(w, g, v);
    XHit box;
    memset(&box, 0, sizeof box);
    box.game = (u8)g->game;
    box.attacker = box.credit = (s8)entity_index(w, g);
    box.target = (s8)entity_index(w, v);
    box.hitbox = -1;
    box.self = -1;
    box.element = SM_EL_GRAB;
    box.flags = (ground ? XHF_GROUND : 0) | (air ? XHF_AIR : 0);
    box.pos = v3(p1.x * k, p1.y * k, p1.z * k);
    box.pos_prev = v3(p0.x * k, p0.y * k, p0.z * k);
    box.radius = radius * k;
    box.dir = v->posture.pos.x * xg_unit_ratio(w, v, g) < g->posture.pos.x ? 1.0F : -1.0F;
    Entity *vm = (Entity *)v;
    for (u32 j = 0; j < v->hit.body.nhurt && j < SM_HURTBOXES; j++) {
        if (v->hit.hurt[j].state == SM_HURT_NONE) break;
        if (xv->test_grab ? xv->test_grab(w, vm, &box, j) : test_grab_default(w, vm, xv, &box, j)) return true;
    }
    return false;
}

bool xg_grab_reach(World *w, const Entity *g, const Entity *v, Vec3 p0, Vec3 p1, f32 radius, bool ground, bool air)
{
    if (!xg_grab_crossing(w, g, v)) return false;
    const XgRules *xv = xg_of(w, v);
    // a player's own bodies, a companion (Luma: its game drives it itself), anyone held already
    if (g->fighter.port == v->fighter.port || v->fighter.role == SM_BODY_COMPANION) return false;
    if (xg_held_by(w, v) >= 0 || xg_held_by(w, g) >= 0 || xg_holding(w, v) >= 0) return false;
    if (!(v->situation == SM_GROUND ? ground : air)) return false;
    GameId was = sim_view_ent(w, v);
    bool ok = xv->capturable(w, v, g) && grab_touch(w, g, v, xv, p0, p1, radius, ground, air);
    sim_view_as(w, was);
    return ok;
}

bool xg_grab_touch_loopback(World *w, const Entity *g, const Entity *v, Vec3 p0, Vec3 p1, f32 radius)
{
    const XgRules *xv = xg_of(w, v);
    return xv && grab_touch(w, g, v, xv, p0, p1, radius, true, true);
}

// Would v's hitboxes hit g this frame (xgame.grab_priority)? Their XHits against g's body, kept pending in
// World.xhits for g's Detect when `keep` (BOTH).
static bool grab_trade(World *w, Entity *g, Entity *v, bool keep)
{
    const XgRules *xv = xg_of(w, v), *xg = xg_of(w, g);
    if (!xv || !xg || !xg->test_hurt || g->hit.body.state == SM_HURT_INTANGIBLE || g->hit.body.timed == SM_HURT_INTANGIBLE)
        return false;
    XHit vh[SM_HITBOXES];
    u32 m = describe(w, v, g, vh);
    bool any = false;
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        if (!(m & (1u << i))) continue;
        for (u32 j = 0; j < g->hit.body.nhurt && j < SM_HURTBOXES; j++) {
            const Hurtbox *hu = &g->hit.hurt[j];
            if (hu->state == SM_HURT_NONE) break;
            if (hu->state == SM_HURT_INTANGIBLE || !xg->test_hurt(w, g, &vh[i], j)) continue;
            any = true;
            if (keep) {
                vh[i].flags |= XHF_DEFERRED;
                s32 k = xg_store(w, &vh[i]);
                if (k >= 0) w->xhits.h[k].contact = SM_XC_PENDING;
            }
            break;
        }
        if (any && !keep) return true;
    }
    return any;
}

bool xg_capture(World *w, Entity *g, Entity *v)
{
    const XgRules *xg = xg_of(w, g), *xv = xg_of(w, v);
    if (!xg_grab_crossing(w, g, v) || w->xholds.n >= SM_XHOLDS) return false;
    u8 rule = w->rules.xg_grab_priority;
    if (rule == SM_XG_GRAB_GRABBER) rule = xg->grab_priority ? xg->grab_priority : SM_XG_GRAB_WINS;
    Sim *sim = sim_of(w);
    if (rule == SM_XG_GRAB_HIT_WINS && grab_trade(w, g, v, false)) {
        sim->xg_diag.whiffs++;
        return false;
    }
    if (rule == SM_XG_GRAB_BOTH && grab_trade(w, g, v, true)) sim->xg_diag.deferred++;
    sim->xg_diag.captures++;
    s32 gi = entity_index(w, g), vi = entity_index(w, v);
    HitEvent *ev = hitlog_add(w, SM_HEV_GRAB, (s8)gi, (s8)vi);
    if (ev) ev->hitbox = -1;
    GameId was = sim_view_ent(w, v);
    xv->capture(w, v, g);
    sim_view_as(w, was);
    v->posture.facing = (s8)-g->posture.facing;   // (every game's catch: the caught fighter faces its grabber)
    XHold *h = &w->xholds.h[w->xholds.n++];
    memset(h, 0, sizeof *h);
    h->holder = (s8)gi;
    h->held = (s8)vi;
    h->held_state = v->sm.id;
    h->since = w->tick;
    h->buttons = (u8)(v->input.raw.buttons & 0x7F);
    f32 frames = 0.0F, dec = 0.0F, mash = 0.0F;
    if (!xg->hold_timer) {
        xg_hold_timer_generic(w, g, v, &frames, &dec, &mash);
        h->timed = 1;
    } else {
        h->timed = xg->hold_timer(w, g, v, &frames, &dec, &mash) ? 1 : 0;
    }
    h->timer = frames;
    h->dec = dec;
    h->mash = mash;
    return true;
}

void xg_hold_timer_generic(const World *w, const Entity *g, const Entity *vic, f32 *frames, f32 *dec, f32 *mash)
{
    u32 o = sm_param_pair((u32)g->game, (u32)vic->game);   // (holder's game, held fighter's game; one game's pair in a single-game match)
    f32 f = sm_param_f(SM_P_XG_HOLD_BASE, o, w->tick) + vic->fighter.percent;
    f32 mx = sm_param_f(SM_P_XG_HOLD_MAX, o, w->tick);
    *frames = f > mx ? mx : f;
    *dec = sm_param_f(SM_P_XG_HOLD_DEC, o, w->tick);
    *mash = sm_param_f(SM_P_XG_HOLD_MASH, o, w->tick);
}

#define XG_CARRY_CAP 240u   // (4 s: longer than any command grab's own hold, an Inhale's mouthful at 0 % mashed by nobody included)

// End the hold of v: its game lets it go (how, h: the throw's hit for THROW).
static void release_held(World *w, XHold *hd, u8 how, const XHit *h)
{
    s32 vi = hd->held;
    const bool carried = hd->carry;
    hold_free(w, hd);
    if (vi < 0 || vi >= w->nentities) return;
    Entity *v = &w->entities[vi];
    const XgRules *xv = xg_of(w, v);
    if (v->kind != SM_KIND_FIGHTER || !xv || !xv->release) return;
    GameId was = sim_view_ent(w, v);
    // a command grab let go of it off the floor (it was caught standing): it falls, by its own game's release
    if (carried) {
        // a hold that pinned it under the floor line (a hold point below the holder's feet): it is let go on the floor above, never inside the stage
        f32 up = 0.0F;
        const f32 reach = 16.0F;
        if (env_floor_below(w, (Vec2){ v->posture.pos.x, v->posture.pos.y + reach }, &up) >= 0 && up > -reach && up < 0.0F) {
            v->posture.pos.y += reach + up;
            v->situation = SM_GROUND;
        }
    }
    if (carried && v->situation == SM_GROUND) {
        f32 below = 0.0F;
        if (env_floor_below(w, (Vec2){ v->posture.pos.x, v->posture.pos.y + 0.5F }, &below) < 0 || below < -1.5F) v->situation = SM_AIR;   // (the floor 1.5 or more below: floor_dist is signed, negative under the point)
    }
    xv->release(w, v, how, h);
    sim_view_as(w, was);
}

// The throw's XHit completed (the pair, the units, XHF_THROW) and kept in World.xhits.
static const XHit *throw_hit(World *w, Entity *g, Entity *v, XHit *h)
{
    f32 k = xg_unit_ratio(w, g, v);
    h->game = (u8)g->game;
    h->attacker = (s8)entity_index(w, g);
    h->target = (s8)entity_index(w, v);
    if (h->credit < 0) h->credit = h->attacker;
    h->hitbox = -1;
    h->self = -1;
    h->flags |= XHF_THROW;   // (every game's throw launch has no hitlag of its own)
    xg_pair_scale(w, g, v, h);   // (damage, knockback, shield: the pair's multipliers)
    h->pos = v3(h->pos.x * k, h->pos.y * k, h->pos.z * k);
    h->pos_prev = v3(h->pos_prev.x * k, h->pos_prev.y * k, h->pos_prev.z * k);
    h->radius *= k;
    s32 s = xg_store(w, h);
    const XHit *kept = xg_get(w, s);
    if (kept) w->xhits.h[s].contact = SM_XC_HIT;
    return kept ? kept : h;
}

void xg_throw(World *w, Entity *g, Entity *v, XHit *h)
{
    XHold *hd = hold_of_held(w, entity_index(w, v));
    if (!hd || hd->holder != entity_index(w, g)) return;
    const XHit *x = throw_hit(w, g, v, h);
    xg_sound_hit(w, v, x);   // (the throw's hit sound: the thrower's game's, §2.13)
    release_held(w, hd, XREL_THROW, x);
}

void xg_throw_loopback(World *w, Entity *g, Entity *v, XHit *h)
{
    const XgRules *xv = xg_of(w, v);
    if (!xv || !xv->release) return;
    xv->release(w, v, XREL_THROW, throw_hit(w, g, v, h));
}

void xg_hold_carry(World *w, Entity *v, bool timed)
{
    XHold *hd = hold_of_held(w, entity_index(w, v));
    if (!hd) return;
    hd->carry = 1;
    if (!timed) hd->timed = 0;
}

void xg_hold_mash(World *w, Entity *v, f32 mashes)
{
    XHold *hd = hold_of_held(w, entity_index(w, v));
    if (!hd) return;
    hd->timed = 1;
    hd->timer = mashes;
    hd->dec = 0.0F;
    hd->mash = 1.0F;
    hd->ride = 1;
}

void xg_hold_throwing(World *w, Entity *v)
{
    XHold *hd = hold_of_held(w, entity_index(w, v));
    if (hd) hd->timed = 0;
}

void xg_hold_thrown(World *w, Entity *g, Entity *v, u8 dir)
{
    XHold *hd = hold_of_held(w, entity_index(w, v));
    if (!hd || hd->holder != entity_index(w, g)) return;
    hd->timed = 0;
    if (hd->carry) hd->since = w->tick;
    hd->ride = 0;   // (a carried fighter's throw gets the carry cap from its start: the carry itself has its own end)
    const XgRules *xv = xg_of(w, v);
    if (!xv || !xv->thrown || v->kind != SM_KIND_FIGHTER) return;
    GameId was = sim_view_ent(w, v);
    xv->thrown(w, v, g, dir);
    sim_view_as(w, was);
    hd->held_state = v->sm.id;   // (its thrown status is the hold's now)
}

void xg_hold_hide(World *w, Entity *v, bool hide)
{
    XHold *hd = hold_of_held(w, entity_index(w, v));
    if (hd) hd->hide = hide ? 1 : 0;
}

bool xg_hold_hidden(const World *w, const Entity *v)
{
    s32 i = entity_index(w, v);
    for (u32 k = 0; k < w->xholds.n; k++)
        if (w->xholds.h[k].held == i) return w->xholds.h[k].hide != 0;
    return false;
}

void xg_held_damage(World *w, Entity *g, Entity *v, XHit *h)
{
    XHold *hd = hold_of_held(w, entity_index(w, v));
    if (!hd || hd->holder != entity_index(w, g)) return;
    const XHit *x = throw_hit(w, g, v, h);
    if (x != h) w->xhits.h[x - w->xhits.h].flags &= ~(u32)XHF_THROW;   // (a hit, not the throw's release)
    const XgRules *xv = xg_of(w, v);
    GameId was = sim_view_ent(w, v);
    if (xv && xv->held_hit) xv->held_hit(w, v, x);
    sim_view_as(w, was);
    xg_sound_hit(w, v, x);
}

void xg_egg(World *w, Entity *g, Entity *v, XHit *h)
{
    XHold *hd = hold_of_held(w, entity_index(w, v));
    if (!hd || hd->holder != entity_index(w, g)) return;
    const XgRules *xv = xg_of(w, v);
    if (!xv || !xv->egg) {
        // no egg of its own: the lay's damage, then it drops out where it was laid
        xg_held_damage(w, g, v, h);
        hd = hold_of_held(w, entity_index(w, v));
        if (hd) release_held(w, hd, XREL_DROP, NULL);
        return;
    }
    const XHit *x = throw_hit(w, g, v, h);
    if (x != h) w->xhits.h[x - w->xhits.h].flags &= ~(u32)XHF_THROW;   // (the lay's hit: damage, no launch)
    hold_free(w, hd);
    f32 k = xg_unit_ratio(w, g, v);
    XEggLay lay;
    memset(&lay, 0, sizeof lay);
    lay.from = v3(g->posture.pos.x * k, g->posture.pos.y * k, g->posture.pos.z * k);
    lay.facing = g->posture.facing;
    lay.layer = (s8)entity_index(w, g);
    lay.hit = x;
    GameId was = sim_view_ent(w, v);
    xv->egg(w, v, &lay);
    sim_view_as(w, was);
    xg_sound_hit(w, v, x);
}

void xg_let_go(World *w, Entity *g, Entity *v, u8 how)
{
    XHold *hd = hold_of_held(w, entity_index(w, v));
    if (!hd || hd->holder != entity_index(w, g)) return;
    release_held(w, hd, how, NULL);
}

void xg_holds_act(World *w)
{
    for (u32 k = 0; k < w->xholds.n; k++) {
        s32 vi = w->xholds.h[k].held;
        if (vi < 0 || vi >= w->nentities) continue;
        Entity *v = &w->entities[vi];
        const XgRules *xv = xg_of(w, v);
        if (v->kind != SM_KIND_FIGHTER || !xv || !xv->held) continue;
        GameId was = sim_view_ent(w, v);
        xv->held(w, v);
        sim_view_as(w, was);
    }
}

void xg_holds_place(World *w)
{
    const MatchAssets *a = world_assets(w);
    for (u32 k = 0; k < w->xholds.n; k++) {
        XHold *hd = &w->xholds.h[k];
        if (hd->held < 0 || hd->held >= w->nentities || hd->holder < 0 || hd->holder >= w->nentities) continue;
        Entity *v = &w->entities[hd->held], *g = &w->entities[hd->holder];
        const XgRules *xv = xg_of(w, v), *xg = xg_of(w, g);
        if (v->kind != SM_KIND_FIGHTER || g->kind != SM_KIND_FIGHTER || !xv || !xg) continue;
        Vec3 p;
        GameId was = sim_view_ent(w, g);
        bool have = xg->hold_point && xg->hold_point(w, g, &p);
        sim_view_ent(w, v);
        if (have) {
            f32 r = xg_unit_ratio(w, g, v);
            p = v3(p.x * r, p.y * r, p.z * r);
            Vec3 an = xv->hold_anchor ? xv->hold_anchor(w, v)
                                      : v3(0.0F, (v->coll.diamond.top + v->coll.diamond.bottom) * 0.5F, 0.0F);
            if (hd->ride) an.y = 0.0F;
            v->posture.pos.x = p.x - an.x;
            // a fighter caught on the ground stays on its floor (the grabber stands on it too); a command grab carries it
            if (v->situation != SM_GROUND || hd->carry) {
                v->posture.pos.y = p.y - an.y;
                // never under the floor a grounded holder stands on: a hold point that dips below the holder's feet (a down throw's
                // slam, Brawl Marth's on Ultimate's Mythra) left the victim inside the stage, and its release launched it from
                // there, through the floor
                f32 floor_y = g->posture.pos.y * r;
                if (g->situation == SM_GROUND && v->posture.pos.y < floor_y) v->posture.pos.y = floor_y;
            }
        }
        v->posture.pos_prev = v->posture.pos;
        // the facing is the catch's (xg_capture); a carry turns with its carrier (Donkey Kong's cargo walk). A plain hold keeps it: a back throw that turns
        // its thrower mid-motion (Smash 4's Reverse_Direction) has the victim follow the throw's node in its own game, never a 180 in one tick, and a
        // victim of another game has no node to follow (FUZZ.md §11, anim_snap CAPTURE_WAIT / Capture_Wait under a Smash 4 Throw, seeds 5 and 38)
        if (hd->carry) v->posture.facing = -g->posture.facing;
        for (u32 c = 0; c < KIN_COUNT; c++) v->kin.ch[c] = v3(0.0F, 0.0F, 0.0F);
        if (xv->pinned) xv->pinned(w, v);
        const HitRules *h = a->games[v->game]->hit;
        if (h && h->place) h->place(w, v);
        sim_view_as(w, was);
    }
}

// The held fighter's mash this frame (a new button, or the stick flicked to another side), from its raw
// input in its game's units (a side past 40: half of SSB64's 80, a third of the others').
static bool mashed(const World *w, const Entity *g, XHold *hd, const Entity *v)
{
    const InputRaw *r = &v->input.raw;
    u8 b = (u8)(r->buttons & 0x7F);
    f32 th = sm_param_f(SM_P_XG_HOLD_MASH_STICK, sm_param_pair((u32)g->game, (u32)v->game), w->tick);
    s8 sx = (s8)((f32)r->stick_x > th ? 1 : (f32)r->stick_x < -th ? -1 : 0), sy = (s8)((f32)r->stick_y > th ? 1 : (f32)r->stick_y < -th ? -1 : 0);
    bool m = (b & (u8)~hd->buttons) != 0 || (sx && sx != hd->side_x) || (sy && sy != hd->side_y);
    hd->buttons = b;
    hd->side_x = sx;
    hd->side_y = sy;
    return m;
}

void xg_holds_step(World *w)
{
    for (u32 k = 0; k < w->xholds.n;) {
        XHold *hd = &w->xholds.h[k];
        Entity *v = hd->held >= 0 && hd->held < w->nentities ? &w->entities[hd->held] : NULL;
        Entity *g = hd->holder >= 0 && hd->holder < w->nentities ? &w->entities[hd->holder] : NULL;
        const XgRules *xg = g ? xg_of(w, g) : NULL;
        bool v_ok = v && v->kind == SM_KIND_FIGHTER && v->sm.id == hd->held_state;
        GameId was = g ? sim_view_ent(w, g) : sim_view_as(w, 0);
        bool g_ok = g && g->kind == SM_KIND_FIGHTER && xg && xg->holding && xg->holding(w, g) == hd->held;
        sim_view_as(w, was);
        if (!v_ok) {
            // its own game let it go (a third party's hit, a KO, a respawn): the holder lets go
            s32 gi = hd->holder;
            hold_free(w, hd);
            if (g_ok && xg->let_go) {
                was = sim_view_ent(w, g);
                xg->let_go(w, g, XREL_DROP);
                sim_view_as(w, was);
            }
            (void)gi;
            continue;
        }
        if (!g_ok) {
            release_held(w, hd, XREL_DROP, NULL);
            continue;
        }
        if (hd->timed) {
            hd->timer -= hd->dec;
            if (mashed(w, g, hd, v)) hd->timer -= hd->mash;
            if (hd->timer <= 0.0F) {
                release_held(w, hd, XREL_CUT, NULL);
                if (xg->let_go) {
                    was = sim_view_ent(w, g);
                    xg->let_go(w, g, XREL_CUT);
                    sim_view_as(w, was);
                }
                continue;
            }
        } else {
            mashed(w, g, hd, v);
            // a command grab's hold has no timer of its own: its move lets go. One whose move waits on a step only its own game's victim takes
            // (a link event the other game's fighter never sends) would hold for ever; past XG_CARRY_CAP ticks it is cut as a grab is
            if (hd->carry && w->tick - hd->since > XG_CARRY_CAP) {
                release_held(w, hd, XREL_CUT, NULL);
                if (xg->let_go) {
                    was = sim_view_ent(w, g);
                    xg->let_go(w, g, XREL_CUT);
                    sim_view_as(w, was);
                }
                continue;
            }
        }
        k++;
    }
}

// --- projectiles across games ---------------------------------------------------------------------------------

static bool art_clank_capable(const Entity *e, const Hitbox *h)
{
    return (h->flags & SM_HBF_CLANK) || (e->art.flags & SM_ARTF_CLANK_ARTICLE);
}

void xg_detect_articles(World *w)
{
    const MatchAssets *as = world_assets(w);
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *a = &w->entities[i];
        if (a->kind != SM_KIND_ARTICLE) continue;
        for (s32 j = i + 1; j < w->nentities; j++) {
            Entity *b = &w->entities[j];
            if (b->kind != SM_KIND_ARTICLE || b->game == a->game || a->kind != SM_KIND_ARTICLE) continue;
            if (a->art.credit == b->art.credit && a->art.credit >= 0) continue;
            s32 pa = article_credit_port(w, i), pb = article_credit_port(w, j);
            if (pa >= 0 && pa == pb) continue;
            const ArticleRules *ra = as->games[a->game]->article, *rb = as->games[b->game]->article;
            f32 k = xg_unit_ratio(w, a, b);
            bool met = false;
            for (u32 x = 0; x < SM_HITBOXES && !met; x++) {
                const Hitbox *ha = &a->hit.hb[x];
                if (ha->state == SM_HB_OFF || ha->state == SM_HB_NEW || (ha->flags & SM_HBF_GRAB) || !art_clank_capable(a, ha)) continue;
                Vec3 a0 = v3(ha->pos_prev.x * k, ha->pos_prev.y * k, ha->pos_prev.z * k), a1 = v3(ha->pos.x * k, ha->pos.y * k, ha->pos.z * k);
                for (u32 y = 0; y < SM_HITBOXES && !met; y++) {
                    const Hitbox *hb = &b->hit.hb[y];
                    if (hb->state == SM_HB_OFF || hb->state == SM_HB_NEW || (hb->flags & SM_HBF_GRAB) || !art_clank_capable(b, hb)) continue;
                    if (!hitbox_may_hit(ha, (s8)j) || !hitbox_may_hit(hb, (s8)i)) continue;
                    if (!hit_test_capsules(a0, a1, ha->radius * k, hb->pos_prev, hb->pos, hb->radius)) continue;
                    met = true;
                    hitbox_record_group(&a->hit, ha->group, (s8)j, SM_REC_CLANK, (u8)hb->group, SM_HIT_RECORDS);
                    hitbox_record_group(&b->hit, hb->group, (s8)i, SM_REC_CLANK, (u8)ha->group, SM_HIT_RECORDS);
                    a->art.outcome |= SM_AOUT_CLANK;
                    b->art.outcome |= SM_AOUT_CLANK;
                    HitEvent *ev = hitlog_add(w, SM_HEV_CLANK, (s8)i, (s8)j);
                    if (ev) {
                        ev->hitbox = (s8)x;
                        ev->other = (s8)y;
                    }
                    GameId was = sim_view_ent(w, a);
                    if (ra && ra->clank) ra->clank(w, a, x, b, y);
                    sim_view_ent(w, b);
                    if (rb && rb->clank) rb->clank(w, b, y, a, x);
                    sim_view_as(w, was);
                }
            }
        }
    }
}
