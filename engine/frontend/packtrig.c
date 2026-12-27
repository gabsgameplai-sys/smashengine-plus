// packtrig.c — see packtrig.h.
#include "packtrig.h"

#include <math.h>
#include <string.h>

#include "sm_assets.h"
#include "sm_hit.h"
#include "sm_player.h"
#include "sm_sim.h"
#include "sm_start.h"
#include "brawl_game.h"
#include "ult_game.h"

// --- the constants: one block ------------------------------------------------------------------------------------------------------------
// What a game's World reports in its own units, and the statuses the detectors need a name for. Tuned by logging CPU matches in every game
// (tests/packtrig.c --log; research/ui/mlg_theme.md "The sound pack").
#define SHARE_SMALL 0.20F         // a hit's knockback as a share of the KO knockback: below this hit_small, from SHARE_BIG hit_big, between hit_medium
#define SHARE_BIG 0.50F           // (hit_stun_small below it, hit_stun_big from it: the same split, two ways)
#define UPSMASH_PERCENT 80.0F     // an up smash connecting on a victim at this percent or more
#define DODGE_REACH_MARGIN 1.0F   // game units a hitbox may be past the dodging fighter's body and still count as "an attack that missed"
#define STRAY_MIN_S 15            // a stray cue: a random time between these (seconds) after the last
#define STRAY_SPAN_S 25
#define CUE_VOICES_MAX 3          // PACKTRIG_MAX_OUT

typedef struct PackCal {
    f32 ko_kb;                    // the damage event's knockback (the game's units) that sends a fighter off the screen: a hit's share is kb / this
    f32 swing_big;                // damage of an attack's strongest hitbox from which its swing is a big one
    s16 jump[2], jump_air[2];     // the statuses a ground jump / an aerial jump enters (-1: none)
    s16 dodge[4];                 // the statuses of a dodge (spot dodge, rolls, the air dodge)
    s16 upsmash;                  // the up smash's status
    s16 rebirth;                  // the status a fighter enters on the revival platform
} PackCal;

static const PackCal kCal[SM_GAME_COUNT] = {
    [SM_GAME_NONE] = { 160.0F, 12.0F, { -1, -1 }, { -1, -1 }, { -1, -1, -1, -1 }, -1, -1 },
    // ref: ssb64 src/ft/ftcommon.h nFTCommonStatus*: JumpF / JumpB, JumpAerialF / B, EscapeF / B, AttackHi4, RebirthDown
    [SM_GAME_SSB64] = { 160.0F, 12.0F, { 22, 23 }, { 24, 25 }, { 156, 157, -1, -1 }, 207, 7 },
    // ref: melee ftCommon_MotionState: JumpF / B, JumpAerialF / B, EscapeF / B / N / Air, AttackHi4, Rebirth
    [SM_GAME_MELEE] = { 160.0F, 12.0F, { 25, 26 }, { 27, 28 }, { 233, 234, 235, 236 }, 63, 12 },
    // ref: Brawl FIGHTER_STATUS_KIND_*: Jump, JumpAerial, Escape, EscapeF / B / Air, AttackHi4, Rebirth
    [SM_GAME_BRAWL] = { 160.0F, 12.0F, { 0x0B, -1 }, { 0x0C, -1 }, { 0x1E, 0x1F, 0x20, 0x21 }, 0x32, 0xBE },
    [SM_GAME_SM4SH] = { 160.0F, 12.0F, { 0x0B, -1 }, { 0x0C, -1 }, { 0x1F, 0x20, 0x21, 0x22 }, 0x33, 0xB2 },
    [SM_GAME_ULTIMATE] = { 160.0F, 12.0F, { 0x0B, -1 }, { 0x0C, -1 }, { 0x1F, 0x20, 0x21, 0x22 }, 0x35, 0xB6 },
};

static const PackCal *cal(const World *w, const Entity *e) { (void)w; return &kCal[e->game < SM_GAME_COUNT ? e->game : SM_GAME_NONE]; }

// The cues' priority when a tick has more than CUE_VOICES_MAX: the rare ones first.
static const u8 kPrio[PK_EVENT_COUNT] = {
    [PK_HIT] = 11, [PK_HIT_SMALL] = 3, [PK_HIT_MEDIUM] = 5, [PK_HIT_BIG] = 6, [PK_HIT_STUN_SMALL] = 4, [PK_HIT_STUN_BIG] = 6, [PK_SWING_SMALL] = 2,
    [PK_SWING_BIG] = 4, [PK_JUMP] = 3, [PK_DODGE] = 8, [PK_GRABBED] = 8, [PK_UPSMASH_HIGH] = 9, [PK_DEATH] = 10, [PK_RESPAWN] = 7, [PK_KO_CHEER] = 9,
    [PK_MATCH_INTRO] = 7, [PK_GO] = 7, [PK_STRAY] = 7,
};

// --- hashing ----------------------------------------------------------------------------------------------------------------------------------

u32 pack_hash(u32 seed, u32 tick, s32 entity, u32 ev, u32 salt)
{
    u32 h = 0x9E3779B1u ^ seed;
    const u32 v[4] = { tick, (u32)entity, ev, salt };
    for (s32 i = 0; i < 4; i++) {
        h ^= v[i] + 0x7F4A7C15u + (h << 6) + (h >> 2);
        h *= 0x85EBCA6Bu;
        h ^= h >> 15;
        h *= 0xC2B2AE35u;
        h ^= h >> 13;
    }
    return h;
}

s32 pack_pick(const PackCue *c, u32 h) { return c->nfiles ? (s32)c->clip[(h >> 8) % c->nfiles] : -1; }

bool pack_chance(const PackCue *c, u32 h)
{
    if (c->chance >= 1.0F) return true;
    return (f32)(h & 0xFFFFu) < c->chance * 65536.0F;
}

// --- geometry ---------------------------------------------------------------------------------------------------------------------------------

static f32 scale_of(const World *w, const Entity *e)
{
    const GameModule *g = e->kind != SM_KIND_NONE && e->game < SM_GAME_COUNT ? entity_game(w, e) : NULL;
    return g ? sm_game_scale(world_assets(w), e->game, w->rules.xg_size) : 1.0F;
}

static Vec2 canon(const World *w, const Entity *e, Vec3 p)
{
    const f32 s = scale_of(w, e);
    return (Vec2){ p.x * s, p.y * s };
}

static Vec2 body_centre(const World *w, const Entity *e)
{
    const f32 s = scale_of(w, e);
    const f32 mid = 0.5F * (e->coll.diamond.top + e->coll.diamond.bottom);
    return (Vec2){ e->posture.pos.x * s, (e->posture.pos.y + mid) * s };
}

static bool in_set(const s16 *a, s32 n, s32 id)
{
    for (s32 i = 0; i < n; i++)
        if (a[i] >= 0 && a[i] == id) return true;
    return false;
}

static bool is_fighter(const World *w, s32 i) { return i >= 0 && i < w->nentities && w->entities[i].kind == SM_KIND_FIGHTER; }

static bool hb_live(const Hitbox *hb) { return hb->state >= SM_HB_FIRST && !(hb->flags & SM_HBF_GRAB); }

// The contact's point: the attacker's hitbox sphere's nearest point to the victim's hurtbox (the hitbox's centre when the slot is gone).
static Vec2 contact_point(const World *w, const HitEvent *ev)
{
    const Entity *v = &w->entities[ev->victim];
    Vec2 vp = body_centre(w, v);
    if (ev->attacker >= 0 && ev->attacker < w->nentities && ev->hitbox >= 0 && ev->hitbox < SM_HITBOXES && ev->xg < 0) {
        const Entity *a = &w->entities[ev->attacker];
        const Hitbox *hb = &a->hit.hb[ev->hitbox];
        if (a->kind != SM_KIND_NONE && hb->state != SM_HB_OFF) {
            const Vec2 c = canon(w, a, hb->pos);
            Vec2 t = vp;
            if (ev->other >= 0 && ev->other < SM_HURTBOXES && v->hit.hurt[ev->other].state != SM_HURT_NONE) t = canon(w, v, v->hit.hurt[ev->other].pos);
            const f32 dx = t.x - c.x, dy = t.y - c.y, d = sqrtf(dx * dx + dy * dy), r = hb->radius * scale_of(w, a);
            if (d > 1e-6F) {
                const f32 k = r < d ? r / d : 1.0F;
                return (Vec2){ c.x + dx * k, c.y + dy * k };
            }
            return c;
        }
    }
    return vp;
}

// --- the schedule of stray cues ---------------------------------------------------------------------------------------------------------------
// Pure of the match seed and the World tick: the k-th falls STRAY_MIN_S .. +STRAY_SPAN_S seconds after the (k-1)-th (the first after the start).
static bool stray_at(u32 seed, u32 tick)
{
    u32 t = 0;
    for (u32 k = 0; k < 64; k++) {
        t += 60u * (STRAY_MIN_S + pack_hash(seed, k, -1, PK_STRAY, 0x57A7u) % STRAY_SPAN_S);
        if (t == tick) return true;
        if (t > tick) return false;
    }
    return false;
}

// --- the detector -----------------------------------------------------------------------------------------------------------------------------

static PackTrigSlot *slot_of(PackTrig *t, u32 tick) { return &t->ring[tick % PACKTRIG_RING]; }

void packtrig_reset(PackTrig *t) { memset(t, 0, sizeof *t); }

static void add(PackRaw *out, u32 *n, PackRaw r)
{
    if (*n < PACKTRIG_MAX_RAW) out[(*n)++] = r;
}

static PackRaw mk(u8 ev, s32 entity, s32 port, Vec2 p)
{
    PackRaw r;
    memset(&r, 0, sizeof r);
    r.ev = ev, r.entity = (s8)entity, r.port = (s8)port, r.attacker = -1, r.x = p.x, r.y = p.y, r.hitstun = -1;
    return r;
}

// A damage outcome of the step on `victim` not yet used by a contact: the first one from `attacker` (any when attacker < 0).
static s32 find_damage(const World *w, s32 victim, s32 attacker, const u8 *used)
{
    for (u32 i = 0; i < w->hitlog.n && i < SM_HIT_EVENTS; i++) {
        const HitEvent *d = &w->hitlog.ev[i];
        if (d->kind == SM_HEV_DAMAGE && d->victim == victim && !used[i] && (attacker < 0 || d->attacker == attacker)) return (s32)i;
    }
    return -1;
}

// The victim's reaction frames when the damage event carries none (Brawl and Ultimate): the counter the hit's own step set, so the
// sound comes with the hit. ref: brawl_damage.c ko_stun_left (LA-Basic 56), ult_damage.c ko_predict_flight (reaction_frame).
static s32 game_stun(const Entity *v)
{
    if (v->game == SM_GAME_BRAWL && v->game_ext) return brawl_cext(v)->la_int[BRAWL_LA_DAMAGE_REACTION_FRAME];
    if (v->game == SM_GAME_ULTIMATE && v->game_ext) return (s32)ult_cext(v)->reaction_frame;
    return v->fighter.hitstun;
}

static void hit_raws(const World *w, const HitEvent *c, const HitEvent *d, Vec2 at, s32 victim, PackRaw *out, u32 *n)
{
    const Entity *v = &w->entities[victim];
    const PackCal *k = cal(w, v);
    PackRaw r = mk(PK_HIT, victim, v->fighter.port, at);
    const s32 cred = c ? (c->owner >= 0 ? c->owner : c->attacker) : d ? (d->owner >= 0 ? d->owner : d->attacker) : -1;
    r.attacker = (s8)(is_fighter(w, cred) && cred != victim ? cred : -1);
    r.dmg = c ? c->damage : d ? d->damage : 0.0F;
    if (d) r.kb = d->knockback, r.hitstun = d->hitstun, r.dmg = d->damage > 0.0F ? d->damage : r.dmg;
    r.mag = k->ko_kb > 0.0F ? r.kb / k->ko_kb : 0.0F;
    add(out, n, r);
    const f32 share = r.mag;
    PackRaw s = r;
    s.ev = share < SHARE_SMALL ? PK_HIT_SMALL : share < SHARE_BIG ? PK_HIT_MEDIUM : PK_HIT_BIG;
    add(out, n, s);
    const bool stun = d && (d->hitstun > 0 || (d->hitstun < 0 && game_stun(v) > 0));   // (Brawl's and Ultimate's outcome gives none: the victim's counter)
    if (stun) {
        s.ev = share < SHARE_BIG ? PK_HIT_STUN_SMALL : PK_HIT_STUN_BIG;
        add(out, n, s);
    }
    // an up smash connecting on a victim at a high percent
    const s32 a = c ? (c->owner >= 0 ? c->owner : c->attacker) : d ? (d->owner >= 0 ? d->owner : d->attacker) : -1;
    if (is_fighter(w, a) && a != victim && w->entities[a].sm.id == cal(w, &w->entities[a])->upsmash && v->fighter.percent >= UPSMASH_PERCENT) {
        s.ev = PK_UPSMASH_HIGH;
        add(out, n, s);
    }
}

u32 packtrig_detect(PackTrig *t, const World *w, PackRaw out[PACKTRIG_MAX_RAW])
{
    u32 n = 0;
    if (!w || !w->rules.enabled) return 0;
    const u32 tick = w->tick, seed = w->rules.seed;
    PackTrigSlot *cur = t ? slot_of(t, tick) : NULL;
    const PackTrigSlot *prev = t && tick ? slot_of(t, tick - 1) : NULL;
    if (prev && !(prev->valid && prev->tick == tick - 1 && prev->seed == seed)) prev = NULL;
    PackTrigSlot tmp;
    PackTrigSlot *c = cur ? cur : &tmp;
    PackTrigSlot old;
    if (prev) old = *prev;   // (the previous tick's slot may be the one overwritten when the ring is 1 deep: copy)
    if (prev) memcpy(c->cd, old.cd, sizeof c->cd);
    else memset(c->cd, 0, sizeof c->cd);
    memset(c->e, 0, sizeof c->e);
    c->tick = tick, c->seed = seed, c->valid = 1;

    // the match's own moments
    if (tick == 1) add(out, &n, mk(PK_MATCH_INTRO, -1, -1, (Vec2){ 0, 0 }));
    if (w->go_tick && tick == w->go_tick) add(out, &n, mk(PK_GO, -1, -1, (Vec2){ 0, 0 }));
    if (!sm_counting_down(w) && stray_at(seed, tick)) add(out, &n, mk(PK_STRAY, -1, -1, (Vec2){ 0, 0 }));

    // the hits: a damage contact on a fighter (with its outcome's knockback), a throw's or a hazard's outcome alone
    u8 used[SM_HIT_EVENTS];
    memset(used, 0, sizeof used);
    for (u32 i = 0; i < w->hitlog.n && i < SM_HIT_EVENTS; i++) {
        const HitEvent *ev = &w->hitlog.ev[i];
        if (ev->victim < 0 || ev->victim >= w->nentities) continue;
        const Entity *v = &w->entities[ev->victim];
        if (v->kind != SM_KIND_FIGHTER || ev->attacker == ev->victim) continue;
        if (ev->kind == SM_HEV_GRAB) {
            add(out, &n, mk(PK_GRABBED, ev->victim, v->fighter.port, body_centre(w, v)));
            continue;
        }
        if (ev->kind != SM_HEV_HIT) continue;
        if (ev->mute) {   // an invincible body (Ultimate): the attack passed through; a dodge says so
            if (in_set(cal(w, v)->dodge, 4, v->sm.id)) {
                const bool first = !c->e[v->fighter.port & 7].dodged;
                c->e[v->fighter.port & 7].dodged = 1;
                if (first && !(prev && old.e[v->fighter.port & 7].dodged)) add(out, &n, mk(PK_DODGE, ev->victim, v->fighter.port, body_centre(w, v)));
            }
            continue;
        }
        const s32 di = find_damage(w, ev->victim, ev->attacker, used);
        if (di >= 0) used[di] = 1;
        hit_raws(w, ev, di >= 0 ? &w->hitlog.ev[di] : NULL, contact_point(w, ev), ev->victim, out, &n);
    }
    for (u32 i = 0; i < w->hitlog.n && i < SM_HIT_EVENTS; i++) {   // outcomes no contact came with (a throw)
        const HitEvent *d = &w->hitlog.ev[i];
        if (d->kind != SM_HEV_DAMAGE || used[i] || d->victim < 0 || d->victim >= w->nentities || d->attacker == d->victim) continue;
        const Entity *v = &w->entities[d->victim];
        if (v->kind != SM_KIND_FIGHTER) continue;
        hit_raws(w, NULL, d, body_centre(w, v), d->victim, out, &n);
    }

    // each player's active body
    for (s32 p = 0; p < SM_MAX_PORTS; p++) {
        const Entity *e = player_active_c(w, p);
        if (!e || e->kind != SM_KIND_FIGHTER) continue;
        const PackCal *k = cal(w, e);
        PackTrigEnt *ce = &c->e[p];
        const PackTrigEnt *pe = prev && old.e[p].have ? &old.e[p] : NULL;
        ce->have = 1, ce->status = e->sm.id, ce->frame = e->sm.frame, ce->kos = w->rules.kos[p], ce->sit = (u8)e->situation;
        if (pe) ce->swing_status = pe->swing_status, ce->swing_frame = pe->swing_frame, ce->swung = pe->swung, ce->dodged = pe->dodged;
        const Vec2 at = body_centre(w, e);
        if (pe) {
            // a jump: a ground jump's or an aerial jump's status entered
            if (pe->status != ce->status && (in_set(k->jump, 2, ce->status) || in_set(k->jump_air, 2, ce->status))) add(out, &n, mk(PK_JUMP, entity_index(w, e), p, at));
            // the revival
            if (pe->status != ce->status && ce->status == k->rebirth) add(out, &n, mk(PK_RESPAWN, entity_index(w, e), p, at));
            // a KO: a stock lost
            if (ce->kos > pe->kos) {
                add(out, &n, mk(PK_DEATH, entity_index(w, e), p, at));
                add(out, &n, mk(PK_KO_CHEER, entity_index(w, e), p, at));
            }
        }
        // a swing: the attack's first active hitbox (once per move: the status it was begun in, until the status or its frame count starts over)
        f32 dmg = 0.0F;
        bool live = false;
        for (s32 i = 0; i < SM_HITBOXES; i++)
            if (hb_live(&e->hit.hb[i])) live = true, dmg = e->hit.hb[i].damage > dmg ? e->hit.hb[i].damage : dmg;
        if (ce->swung && (ce->swing_status != ce->status || ce->frame < ce->swing_frame)) ce->swung = 0;   // (a new move or the same one again)
        if (live && !ce->swung && pe) {
            PackRaw r = mk(dmg >= k->swing_big ? PK_SWING_BIG : PK_SWING_SMALL, entity_index(w, e), p, at);
            r.dmg = dmg;
            add(out, &n, r);
            ce->swung = 1;
        } else if (live && !pe) ce->swung = 1;   // (no history: not a swing's first tick we can tell)
        if (ce->swung) ce->swing_status = ce->status, ce->swing_frame = ce->frame;
        // a dodge: an attack's hitbox active within reach of the dodging fighter, who is out of reach of it
        if (in_set(k->dodge, 4, ce->status)) {
            if (pe && pe->status != ce->status && !in_set(k->dodge, 4, pe->status)) ce->dodged = 0;   // (a new dodge)
            if (!ce->dodged) {
                const f32 reach = 0.5F * (e->coll.diamond.top - e->coll.diamond.bottom) * scale_of(w, e);
                for (s32 j = 0; j < w->nentities && !ce->dodged; j++) {
                    const Entity *a = &w->entities[j];
                    if (a == e || a->kind == SM_KIND_NONE || a->kind == SM_KIND_STAGE || a->kind == SM_KIND_DORMANT || player_same(a, e)) continue;
                    if (a->kind == SM_KIND_FIGHTER && !player_is_active(w, a)) continue;
                    const f32 sa = scale_of(w, a);
                    for (s32 h = 0; h < SM_HITBOXES; h++) {
                        const Hitbox *hb = &a->hit.hb[h];
                        if (!hb_live(hb)) continue;
                        const f32 dx = hb->pos.x * sa - at.x, dy = hb->pos.y * sa - at.y, rr = hb->radius * sa + reach + DODGE_REACH_MARGIN * sa;
                        if (dx * dx + dy * dy < rr * rr) {
                            ce->dodged = 1;
                            if (!(pe && pe->dodged)) add(out, &n, mk(PK_DODGE, entity_index(w, e), p, at));
                            break;
                        }
                    }
                }
            }
        } else if (!ce->dodged || !in_set(k->dodge, 4, ce->status)) {
            ce->dodged = 0;
        }
    }
    return n;
}

// --- the resolver -----------------------------------------------------------------------------------------------------------------------------

u32 packtrig_step(PackTrig *t, const ThemePack *p, const World *w, PackOut out[PACKTRIG_MAX_RAW], PackRaw raw_out[PACKTRIG_MAX_RAW], u32 *nraw)
{
    PackRaw raw[PACKTRIG_MAX_RAW];
    const u32 n = packtrig_detect(t, w, raw);
    if (raw_out) memcpy(raw_out, raw, n * sizeof raw[0]);
    if (nraw) *nraw = n;
    if (!w || !w->rules.enabled || !n) return 0;
    PackTrigSlot *cur = t ? slot_of(t, w->tick) : NULL;
    u32 no = 0, voices = 0;
    // the hit marker: one at each damage contact (no cue needed)
    for (u32 i = 0; i < n; i++)
        if (raw[i].ev == PK_HIT && no < PACKTRIG_MAX_RAW) {
            PackOut *o = &out[no++];
            memset(o, 0, sizeof *o);
            o->raw = raw[i], o->cue = -1, o->clip = -1, o->marker = 1, o->gain = 1.0F;
        }
    if (!p) return no;
    // the cues, by priority (the rare first), then detection order
    u8 order[PACKTRIG_MAX_RAW];
    for (u32 i = 0; i < n; i++) order[i] = (u8)i;
    for (u32 i = 1; i < n; i++) {   // (stable insertion sort)
        const u8 x = order[i];
        s32 j = (s32)i - 1;
        while (j >= 0 && kPrio[raw[order[j]].ev] < kPrio[raw[x].ev]) order[j + 1] = order[j], j--;
        order[j + 1] = x;
    }
    for (u32 oi = 0; oi < n && voices < CUE_VOICES_MAX; oi++) {
        const u32 i = order[oi];
        for (s32 ci = themepack_next_cue(p, (PackEvent)raw[i].ev, 0); ci >= 0 && voices < CUE_VOICES_MAX; ci = themepack_next_cue(p, (PackEvent)raw[i].ev, ci + 1)) {
            const PackCue *c = &p->cue[ci];
            const u32 h = pack_hash(w->rules.seed, w->tick, raw[i].entity, raw[i].ev, (u32)ci * 7u + i);
            if (!pack_chance(c, h)) continue;
            const u32 cd = (u32)(c->cooldown * 60.0F + 0.5F);
            if (cur && cd && cur->cd[ci] && w->tick < cur->cd[ci] - 1 + cd) continue;
            if (cur) cur->cd[ci] = w->tick + 1;
            PackOut *o = &out[no++];
            memset(o, 0, sizeof *o);
            o->raw = raw[i], o->cue = (s16)ci, o->clip = (s16)pack_pick(c, h), o->gain = powf(10.0F, c->gain_db / 20.0F);
            voices++;
        }
    }
    return no;
}
