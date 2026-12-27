// mlgchaos.c — see mlgchaos.h.
#include "mlgchaos.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_fxevent.h"
#include "melee_effect.h"
#include "sm4sh_vfx.h"
#include "ssb64_effect.h"
#include "ult_fxreq.h"
#include "ult_hash.h"

// --- the constants (one block) -------------------------------------------------------------------------------------------------------------
#define PI_F 3.14159265F
// the hand-held wobble: of the view's half height, and its roll in degrees, at strength 1
#define WOBBLE_POS 0.016F
#define WOBBLE_ROLL_DEG 0.7F
// a hit's kick: a jolt in a direction of its own that rattles out (e^(-age / KICK_TAU), cos(age * KICK_FREQ)), of the half height
#define KICK_TICKS 48
#define KICK_TAU 7.0F
#define KICK_FREQ 1.75F
#define KICK_POS 0.075F
#define KICK_ROLL_DEG 2.6F
#define KO_KICK 1.9F             // a KO's strength for the kick (a hit's is 0 .. 1.5)
// the punch-in on a big hit (strength >= PUNCH_MIN): the lens narrowed by up to PUNCH_ZOOM in 2 ticks, eased back over ~PUNCH_TAU, the view
// pulled toward the hit by PUNCH_PULL of the way
#define PUNCH_MIN 0.5F
#define PUNCH_ZOOM 0.22F
#define PUNCH_TAU 10.0F
#define PUNCH_PULL 0.30F
// the caps: the offset (of the half height), the roll (degrees), the narrowest lens (of the camera's own)
#define CAP_POS 0.16F
#define CAP_ROLL_DEG 5.0F
#define CAP_ZOOM 0.68F
// the rainbow: lasts HUE_BASE + HUE_PER_K * k ticks, turns HUE_SPEED + HUE_SPEED_K * k radians a tick
#define HUE_BASE 36.0F
#define HUE_PER_K 84.0F
#define HUE_SPEED 0.11F
#define HUE_SPEED_K 0.20F
#define HUE_MAX_TICKS 200
// the blasts: at most BLAST_CAP started within BLAST_WINDOW ticks (they run ~0.5-1 s; a flurry of jabs would pile them up); a tap below
// BLAST_MIN_K still gets the smallest
#define BLAST_WINDOW 30
#define BLAST_CAP 4
#define BLAST_SEQ0 0x9D00u      // the events' seq (per entity and tick: above the games' own, the house's 0x4000 and the adapters' 0x2000 .. 0x6000 bases; a
                                // tier's part j at + j x 0x800, the bench's above them)
// how far behind the hit the blast sits: of the victim's height (canonical), toward -z (away from the camera)
#define BLAST_BACK 0.9F

static u32 fb(f32 f)
{
    u32 u;
    memcpy(&u, &f, 4);
    return u;
}
static f32 clampf(f32 x, f32 lo, f32 hi) { return x < lo ? lo : x > hi ? hi : x; }

void mlgchaos_reset(MlgChaos *c)
{
    const f32 s = c->shake, h = c->hue, b = c->blasts;
    memset(c, 0, sizeof *c);
    c->shake = s, c->hue = h, c->blasts = b;
}

static f32 scale_of(const World *w, const Entity *e) { return e->game < SM_GAME_COUNT ? sm_game_scale(world_assets(w), e->game, w->rules.xg_size) : 1.0F; }

// --- the blasts: each game's own big effects ------------------------------------------------------------------------------------------------
// Chosen from each game's effect data by name (research/ui/mlg_theme.md "Chaos"; the candidates were spawned one at a time with $SM_CHAOS_BENCH):
// the bright, short ones (a flash and a burst, about 0.2-0.8 s) without a dark smoke cloud that outlives them, by the hit's strength. A tier
// starts up to BLAST_PARTS of them together. None of these events carries a sound (the games' sounds are events of their own), so nothing
// doubles up in the mix.
typedef struct Blast {
    u32 id;                   // the game's effect id (Melee's gfx id, SSB64's SSB64_EFX_*, Brawl's ef_common index, Smash 4's common entry)
    const char *name;         // the effect's own name (Ultimate: its hash40 string); NULL: no part
    f32 size;                 // the size at k = 0, + per_k * k (Melee: none, the dispatch's own)
    f32 per_k;
} Blast;
#define BLAST_PARTS 3
typedef struct BlastTier {
    Blast part[BLAST_PARTS];
} BlastTier;
// small (k < 0.25), medium (< 0.55), big
static const BlastTier kSsb64[3] = {
    { { { SSB64_EFX_SPARKLE_WHITE_MULTI_EXPLODE, "SparkleWhiteMultiExplode", 1.1F, 1.0F } } },
    { { { SSB64_EFX_SPARKLE_WHITE_MULTI_EXPLODE, "SparkleWhiteMultiExplode", 1.4F, 1.2F } } },
    { { { SSB64_EFX_SPARKLE_WHITE_MULTI_EXPLODE, "SparkleWhiteMultiExplode", 1.7F, 1.2F }, { SSB64_EFX_SPARKLE_WHITE_DEAD, "SparkleWhiteDead", 2.5F, 0.8F } } },
};
static const BlastTier kMelee[3] = {   // 0x40F the largest of the common explosions, 0x410 the Bob-omb's with its white flash
    { { { 0x40E, "explosion (0x40E)", 1.0F, 0.0F } } },
    { { { 0x40F, "explosion large (0x40F)", 1.0F, 0.0F } } },
    { { { 0x40F, "explosion large (0x40F)", 1.0F, 0.0F }, { 0x410, "Bob-omb explosion (0x410)", 1.0F, 0.0F } } },
};
static const BlastTier kBrawl[3] = {   // ef_common 77 PtcCommonBombE (a white flash, a fireball), 76 PtcCommonClackerBomb (a flash and a blue sphere)
    { { { 76, "PtcCommonClackerBomb", 0.5F, 0.4F } } },
    { { { 77, "PtcCommonBombE", 0.65F, 0.35F } } },
    { { { 77, "PtcCommonBombE", 0.9F, 0.25F }, { 76, "PtcCommonClackerBomb", 1.0F, 0.2F } } },
};
static const BlastTier kSm4sh[3] = {   // common 76 PtcCommonBombE, 136 HitNormalA3, 172 HitMagic, 174 PtcCommonDead2 (the KO's white starburst)
    { { { 76, "PtcCommonBombE", 0.45F, 0.5F }, { 136, "PtcCommonHitNormalA3", 1.3F, 0.8F } } },
    { { { 76, "PtcCommonBombE", 0.8F, 0.3F }, { 172, "PtcCommonHitMagic", 1.5F, 0.4F } } },
    { { { 174, "PtcCommonDead2", 0.95F, 0.25F }, { 76, "PtcCommonBombE", 0.8F, 0.2F } } },
};
static const BlastTier kUlt[3] = {   // the hit sets at their own scale (1 = a fighter's size), the KO flash small (it spans the screen at 1)
    { { { 0, "sys_hit_fire", 0.8F, 0.6F }, { 0, "sys_explosion_flash", 0.5F, 0.5F } } },
    { { { 0, "sys_hit_critical", 1.05F, 0.4F }, { 0, "sys_hit_fire", 1.15F, 0.4F } } },
    { { { 0, "sys_hit_critical", 1.4F, 0.25F }, { 0, "sys_hit_fire", 1.4F, 0.25F }, { 0, "sys_dead_flash", 0.4F, 0.1F } } },
};

static const BlastTier *blast_of(u8 game, f32 k)
{
    const u32 i = k < 0.25F ? 0u : k < 0.55F ? 1u : 2u;
    switch (game) {
    case SM_GAME_SSB64: return &kSsb64[i];
    case SM_GAME_MELEE: return &kMelee[i];
    case SM_GAME_BRAWL: return &kBrawl[i];
    case SM_GAME_SM4SH: return &kSm4sh[i];
    case SM_GAME_ULTIMATE: return &kUlt[i];
    default: return NULL;
    }
}

const char *mlgchaos_blast_name(u8 game, f32 k, char *buf, u32 n)
{
    const BlastTier *t = blast_of(game, k);
    if (!t || !n) return NULL;
    static const char *const kG[SM_GAME_COUNT] = { "none", "ssb64", "melee", "brawl", "sm4sh", "ultimate" };
    u32 at = (u32)snprintf(buf, n, "%s ", game < SM_GAME_COUNT ? kG[game] : "?");
    for (u32 i = 0; i < BLAST_PARTS && t->part[i].name && at < n; i++)
        at += (u32)snprintf(buf + at, n - at, "%s%s x%.2f", i ? " +" : "", t->part[i].name, (double)(t->part[i].size + t->part[i].per_k * clampf(k, 0.0F, 1.5F)));
    return buf;
}

static void emit(Vfx *v, u64 tick, s32 entity, u32 seq, GameId game, u32 kind, const u32 *a, u32 n)
{
    SimEvent ev;
    memset(&ev, 0, sizeof ev);
    ev.tick = (u32)tick, ev.entity = entity, ev.seq = seq, ev.game = game, ev.kind = kind, ev.nargs = n;
    memcpy(ev.args, a, n * sizeof(u32));
    vfx_event(v, &ev);
}

static bool ult_fighter(const World *w, s32 i) { return i >= 0 && i < w->nentities && w->entities[i].kind == SM_KIND_FIGHTER && w->entities[i].game == SM_GAME_ULTIMATE; }

// One hit's blast through game g's adapter at canonical (x, y, z).
static void blast(const MlgChaos *c, Vfx *v, const World *w, u64 tick, const MlgChaosHit *h, const Blast *b, u32 seq, GameId g, Vec3 cp)
{
    if (!b) return;
    f32 ku = sm_game_scale(world_assets(w), g, w->rules.xg_size);
    if (!(ku > 0.0F)) ku = 1.0F;
    const Vec3 p = { cp.x / ku, cp.y / ku, cp.z / ku };   // (the adapter draws in its game's units)
    const f32 size = (b->size + b->per_k * clampf(h->k, 0.0F, 1.5F)) * c->blasts;
    u32 a[BGFX_NARGS];
    memset(a, 0, sizeof a);
    switch (g) {
    case SM_GAME_SSB64:   // SSB64_EV_EFX (ssb64_effect.h): efx, pos, lr, f1 the scale, i1, f2
        a[0] = b->id, a[1] = fb(p.x), a[2] = fb(p.y), a[3] = fb(p.z), a[4] = 1u, a[5] = fb(size), a[6] = 0, a[7] = 0;
        emit(v, tick, h->victim, seq, g, SSB64_EV_EFX, a, 8);
        break;
    case SM_GAME_MELEE:   // MELEE_EV_GFX at a world position, no parent (melee_effect.h MEK_WORLD, MEF_FREE): the dispatch's own size
        a[0] = (b->id & 0xFFFFu) | (u32)MEK_WORLD << 16 | (u32)MEF_FREE << 24, a[1] = 0xFFFFFFFFu, a[2] = fb(p.x), a[3] = fb(p.y), a[4] = fb(p.z);
        emit(v, tick, h->victim, seq, g, MELEE_EV_GFX, a, 8);
        break;
    case SM_GAME_BRAWL:   // 11 02 world placed with no entity (brawl_fxevent.h; a stage's own effect's way: nothing ends it but its life)
        a[BGFX_WORD] = 0x11020000u, a[BGFX_ID] = b->id;
        a[BGFX_POS] = fb(p.x), a[BGFX_POS + 1] = fb(p.y), a[BGFX_POS + 2] = fb(p.z);
        a[BGFX_SCALE] = fb(size), a[BGFX_FLAGS] = 2;
        emit(v, tick, -1, seq, g, 0x1102, a, BGFX_NARGS);
        break;
    case SM_GAME_SM4SH:   // S4VFX_EV_COMMON: the common entry at a place, its size
        a[0] = b->id, a[1] = fb(p.x), a[2] = fb(p.y), a[3] = fb(p.z), a[4] = fb(size);
        emit(v, tick, h->victim, seq, g, S4VFX_EV_COMMON, a, 5);
        break;
    case SM_GAME_ULTIMATE: {   // ULT_EV_FX req, world placed, by an Ultimate fighter (the requester: its package, then ef_common)
        const s32 rq = ult_fighter(w, h->attacker) ? h->attacker : ult_fighter(w, h->victim) ? h->victim : -1;
        if (rq < 0) return;
        const u64 hh = ult_hash40(b->name);
        a[0] = UFX_REQ | UFX_F_WORLD << 8, a[1] = (u32)hh, a[2] = (u32)(hh >> 32) & 0xFFu;
        a[5] = fb(p.x), a[6] = fb(p.y), a[7] = fb(p.z), a[11] = fb(size);
        emit(v, tick, rq, seq, g, ULT_EV_FX, a, UFX_NARGS);
        break;
    }
    default: break;
    }
}

// Dev: $SM_CHAOS_BENCH="GAME:ID:SIZE|..." spawns each listed effect through the same path as a blast, one every $SM_CHAOS_BENCH_STEP World ticks
// (default 90) from $SM_CHAOS_BENCH_T0 (default 240), between the first two fighters and a fighter's height up (research/ui/mlg_theme.md
// "Chaos": the candidates' strips). GAME is the GameId number; ID a number, or for Ultimate the effect's name. Not for play.
static void bench(const MlgChaos *c, Vfx *v, const World *w, u64 tick, u32 have_games)
{
    static int on = -1;
    static char spec[1024];
    static u32 t0 = 240, step = 90;
    if (on < 0) {
        const char *e = getenv("SM_CHAOS_BENCH");
        on = e && *e;
        if (on) {
            snprintf(spec, sizeof spec, "%s", e);
            if (getenv("SM_CHAOS_BENCH_T0")) t0 = (u32)atoi(getenv("SM_CHAOS_BENCH_T0"));
            if (getenv("SM_CHAOS_BENCH_STEP")) step = (u32)atoi(getenv("SM_CHAOS_BENCH_STEP"));
        }
    }
    if (!on || w->nentities < 2 || w->tick < t0 || (w->tick - t0) % (step ? step : 1u)) return;
    const u32 want = (w->tick - t0) / (step ? step : 1u);
    char buf[1024];
    snprintf(buf, sizeof buf, "%s", spec);
    u32 i = 0;
    for (char *save = NULL, *tok = strtok_r(buf, "|", &save); tok; tok = strtok_r(NULL, "|", &save), i++) {
        if (i != want) continue;
        const Entity *a = &w->entities[0], *z = &w->entities[1];
        const f32 sa = scale_of(w, a), sz = scale_of(w, z), hgt = (z->coll.diamond.top - z->coll.diamond.bottom) * sz;
        MlgChaosHit h;
        memset(&h, 0, sizeof h);
        h.attacker = 0, h.victim = 1, h.k = 0.0F;
        const Vec3 p = { 0.5F * (a->posture.pos.x * sa + z->posture.pos.x * sz), 0.5F * (a->posture.pos.y * sa + z->posture.pos.y * sz) + (hgt > 0.0F ? hgt : 10.0F), -BLAST_BACK * (hgt > 0.0F ? hgt : 10.0F) };
        MlgChaos one = *c;
        one.blasts = 1.0F;
        u32 j = 0;
        for (char *s2 = NULL, *part = strtok_r(tok, "+", &s2); part; part = strtok_r(NULL, "+", &s2), j++) {   // GAME:ID:SIZE+GAME:ID:SIZE: together
            char *f[3] = { part, NULL, NULL };
            for (u32 q = 1; q < 3; q++) {
                char *col = f[q - 1] ? strchr(f[q - 1], ':') : NULL;
                if (col) *col = 0, f[q] = col + 1;
            }
            if (!f[1] || !f[2]) continue;
            const GameId g = (GameId)atoi(f[0]);
            if (g >= SM_GAME_COUNT || !(have_games >> g & 1u)) continue;
            const Blast b = { (u32)strtoul(f[1], NULL, 0), f[1], (f32)atof(f[2]), 0.0F };
            fprintf(stderr, "chaos bench: world tick %u game %d %s size %.2f at %.1f %.1f\n", (unsigned)w->tick, (int)g, f[1], (double)b.size, (double)p.x, (double)p.y);
            blast(&one, v, w, tick, &h, &b, BLAST_SEQ0 + BLAST_PARTS * 0x800u + j, g, p);
        }
        return;
    }
}

static const MlgChaosSlot *slot_at(const MlgChaos *c, u32 tick)
{
    const MlgChaosSlot *s = &c->ring[tick % MLGCHAOS_RING];
    return s->valid && s->tick == tick ? s : NULL;
}

void mlgchaos_derive(MlgChaos *c, Vfx *v, const World *w, u64 tick, u32 have_games)
{
    if (!c || !w || !w->rules.enabled || (c->shake <= 0.0F && c->hue <= 0.0F && c->blasts <= 0.0F)) return;
    PackRaw raw[PACKTRIG_MAX_RAW];
    const u32 n = packtrig_detect(&c->trig, w, raw);
    MlgChaosSlot *s = &c->ring[w->tick % MLGCHAOS_RING];
    memset(s, 0, sizeof *s);
    s->tick = w->tick, s->valid = 1;
    // the step's hits and KOs: one a victim (two hitboxes connecting together, a contact and an outcome alone: the strongest, with whoever is credited)
    for (u32 i = 0; i < n && s->n < MLGCHAOS_PER_TICK; i++) {
        const PackRaw *r = &raw[i];
        if ((r->ev != PK_HIT && r->ev != PK_DEATH) || r->entity < 0 || r->entity >= w->nentities) continue;
        const bool ko = r->ev == PK_DEATH;
        const f32 kr = ko ? KO_KICK : clampf(r->mag > r->dmg / 30.0F ? r->mag : r->dmg / 30.0F, 0.0F, 1.5F);
        MlgChaosHit *h = NULL;
        for (u32 j = 0; j < s->n && !h; j++)
            if (s->h[j].victim == r->entity && s->h[j].ko == ko) h = &s->h[j];
        if (h) {
            if (kr > h->k) h->k = kr;
            if (h->attacker < 0 && !ko) h->attacker = r->attacker;
        } else {
            h = &s->h[s->n++];
            memset(h, 0, sizeof *h);
            h->victim = r->entity, h->attacker = ko ? -1 : r->attacker, h->ko = ko;
            h->x = r->x, h->y = r->y, h->k = kr;
            h->seed = pack_hash(w->rules.seed, w->tick, r->entity, r->ev, i);
        }
        const Entity *atk = h->attacker >= 0 ? &w->entities[h->attacker] : NULL;
        h->game = (u8)(atk && atk->game < SM_GAME_COUNT ? atk->game : w->entities[h->victim].game);
    }
    bench(c, v, w, tick, have_games);
    // the blasts: at most BLAST_CAP started in the window
    u32 recent = 0;
    for (u32 d = 1; d <= BLAST_WINDOW && d <= w->tick; d++) {
        const MlgChaosSlot *o = slot_at(c, w->tick - d);
        for (u32 i = 0; o && i < o->n; i++) recent += o->h[i].blast;
    }
    static int dbg = -1;
    if (dbg < 0) dbg = getenv("SM_CHAOS_DEBUG") != NULL;
    for (u32 i = 0; i < s->n; i++) {
        MlgChaosHit *h = &s->h[i];
        const Entity *vic = &w->entities[h->victim];
        GameId g = (GameId)h->game;
        if (!(have_games >> g & 1u)) g = vic->game;   // (no adapter for the attacker's game: the victim's)
        const bool go = !h->ko && !c->gate && c->blasts > 0.0F && recent < BLAST_CAP && (have_games >> g & 1u);
        if (dbg) {
            char nm[96];
            fprintf(stderr, "chaos: world tick %u session %llu %s victim %d attacker %d k %.2f at %.1f %.1f blast %s%s\n", (unsigned)w->tick, (unsigned long long)tick,
                    h->ko ? "KO" : "hit", h->victim, h->attacker, (double)h->k, (double)h->x, (double)h->y,
                    h->ko ? "-" : mlgchaos_blast_name((u8)g, h->k, nm, sizeof nm) ? nm : "none", !h->ko && !go ? " (not spawned)" : "");
        }
        if (!go) continue;
        const f32 hgt = (vic->coll.diamond.top - vic->coll.diamond.bottom) * scale_of(w, vic);
        const BlastTier *t = blast_of((u8)g, h->k);
        for (u32 j = 0; t && j < BLAST_PARTS && t->part[j].name; j++)   // (seq: BLAST_SEQ0 + part x 0x800 + victim x PACKTRIG_MAX_RAW + i, unique per entity and tick)
            blast(c, v, w, tick, h, &t->part[j], BLAST_SEQ0 + j * 0x800u + (u32)(h->victim & 0x3F) * PACKTRIG_MAX_RAW + i, g,
                  (Vec3){ h->x, h->y, -BLAST_BACK * (hgt > 0.0F ? hgt : 10.0F) });
        h->blast = 1;
        recent++;
    }
}

// --- the drawn side -------------------------------------------------------------------------------------------------------------------------

bool mlgchaos_camera(const MlgChaos *c, const World *w, f32 alpha, f32 unit_scale, CameraPersp *cp)
{
    if (!c || !w || !cp || c->gate || c->shake <= 0.0F) return false;
    const f32 S = c->shake, us = unit_scale > 0.0F ? unit_scale : 1.0F;
    const Vec3 d = { cp->eye.x - cp->at.x, cp->eye.y - cp->at.y, cp->eye.z - cp->at.z };
    const f32 dist = sqrtf(d.x * d.x + d.y * d.y + d.z * d.z);
    if (!(dist > 0.0F) || !(cp->fovy_deg > 0.0F)) return false;
    const f32 hh = dist * tanf(cp->fovy_deg * 0.5F * PI_F / 180.0F);   // the view's half height at the interest
    // the wobble: three slow sines a channel, on the World's clock
    const f32 T = ((f32)w->tick + alpha) / 60.0F, tau = 2.0F * PI_F;
    f32 ox = (0.6F * sinf(T * tau * 0.43F) + 0.3F * sinf(T * tau * 1.07F + 1.3F) + 0.1F * sinf(T * tau * 2.3F + 0.4F)) * WOBBLE_POS * hh * S;
    f32 oy = (0.6F * sinf(T * tau * 0.37F + 2.1F) + 0.3F * sinf(T * tau * 0.91F + 0.2F) + 0.1F * sinf(T * tau * 2.7F + 1.9F)) * WOBBLE_POS * hh * S;
    f32 roll = (0.7F * sinf(T * tau * 0.29F + 0.7F) + 0.3F * sinf(T * tau * 0.83F)) * WOBBLE_ROLL_DEG * S;
    f32 zoom = 0.0F, px = 0.0F, py = 0.0F;
    // the kicks and punches of the hits shown
    for (u32 age = 0; age <= KICK_TICKS && age <= w->tick; age++) {
        const MlgChaosSlot *s = slot_at(c, w->tick - age);
        for (u32 i = 0; s && i < s->n; i++) {
            const MlgChaosHit *h = &s->h[i];
            const f32 a = (f32)age + alpha, K = h->k;
            if (K <= 0.02F) continue;
            const f32 th = (f32)(h->seed & 0xFFFFu) / 65536.0F * tau;
            const f32 env = expf(-a / KICK_TAU), osc = cosf(a * KICK_FREQ);
            ox += cosf(th) * env * osc * KICK_POS * hh * K * S;
            oy += sinf(th) * env * osc * KICK_POS * hh * K * S;
            roll += sinf(a * 1.3F + th) * env * KICK_ROLL_DEG * K * S;
            if (K >= PUNCH_MIN) {   // a snap in (2 ticks), eased back
                const f32 pe = a < 2.0F ? a * 0.5F : expf(-(a - 2.0F) / PUNCH_TAU);
                const f32 kk = clampf((K - PUNCH_MIN) / (1.5F - PUNCH_MIN), 0.3F, 1.0F);
                zoom += pe * PUNCH_ZOOM * kk * S;
                if (!h->ko) px += (h->x / us - cp->at.x) * pe * PUNCH_PULL * kk, py += (h->y / us - cp->at.y) * pe * PUNCH_PULL * kk;
            }
        }
    }
    // the caps
    const f32 cap = CAP_POS * hh, ol = sqrtf(ox * ox + oy * oy);
    if (ol > cap) ox *= cap / ol, oy *= cap / ol;
    const f32 pl = sqrtf(px * px + py * py), pcap = 0.35F * hh;
    if (pl > pcap) px *= pcap / pl, py *= pcap / pl;
    roll = clampf(roll, -CAP_ROLL_DEG, CAP_ROLL_DEG);
    const f32 lens = clampf(1.0F - zoom, CAP_ZOOM, 1.0F);
    // over the camera's own (its quakes and a roll it already has stay)
    cp->eye.x += ox + px, cp->eye.y += oy + py, cp->at.x += ox + px, cp->at.y += oy + py;
    cp->fovy_deg *= lens;
    const f32 base = (cp->up.x != 0.0F || cp->up.y != 0.0F) ? atan2f(-cp->up.x, cp->up.y) : 0.0F, r = base + roll * PI_F / 180.0F;
    cp->up = (Vec3){ -sinf(r), cosf(r), 0.0F };
    return true;
}

bool mlgchaos_hue(const MlgChaos *c, const World *w, s32 entity, f32 alpha, f32 out[2])
{
    out[0] = out[1] = 0.0F;
    if (!c || !w || c->gate || c->hue <= 0.0F || entity < 0) return false;
    const f32 H = c->hue;
    f32 best = 0.0F, ang = 0.0F;
    for (u32 age = 0; age <= HUE_MAX_TICKS && age <= w->tick; age++) {
        const MlgChaosSlot *s = slot_at(c, w->tick - age);
        for (u32 i = 0; s && i < s->n; i++) {
            const MlgChaosHit *h = &s->h[i];
            if (h->victim != entity || h->ko) continue;
            const f32 a = (f32)age + alpha, k = clampf(h->k, 0.0F, 1.5F);
            const f32 D = (HUE_BASE + HUE_PER_K * k) * (H < 1.0F ? 0.5F + 0.5F * H : H);
            if (a >= D) continue;
            const f32 f = 1.0F - a / D;
            const f32 amt = clampf((0.75F + 0.35F * k) * H, 0.0F, 1.0F) * f * (2.0F - f);   // (eased out)
            if (amt <= best) continue;
            best = amt;
            ang = (f32)(h->seed >> 16) / 65536.0F * 2.0F * PI_F + a * (HUE_SPEED + HUE_SPEED_K * (k > 1.2F ? 1.2F : k));
        }
    }
    if (best <= 0.001F) return false;
    out[0] = fmodf(ang, 2.0F * PI_F), out[1] = best;
    return true;
}
