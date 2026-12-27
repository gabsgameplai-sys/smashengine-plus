// nightrec.c — see nightrec.h.
#include "nightrec.h"

#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "brawl_article.h"
#include "brawl_enemy.h"
#include "killframe.h"
#include "nightmiss.h"
#include "nightscene.h"
#include "nightvar.h"
#include "sm_player.h"
#include "ui/vtrans.h"

#define NR_SNAPS 24       // the ring's snapshots at most (~0.9 MB each; stepping from one is ~0.03 ms a tick)
#define NR_EVERY0 300u    // a snapshot every this many ticks at first (5 s)

typedef struct Snap {
    u32 tick;
    u8 *b;
} Snap;

static struct {
    bool on;
    u32 match, t0, n, cap;   // the log: World ticks t0 .. t0 + n - 1 (cap allocated)
    const MatchAssets *as;
    s32 ecap;
    size_t ssz;
    SmPad (*pads)[SESSION_MAX_PLAYERS];
    u8 *lap;
    f32 (*pct)[SESSION_MAX_PLAYERS];
    u32 (*land)[SESSION_MAX_PLAYERS];
    u8 (*victim)[SESSION_MAX_PLAYERS];
    Snap snap[NR_SNAPS];
    s32 nsnap;
    u32 every;
    // the plan
    bool planned;
    u32 planned_match;
    s32 taken;
} L;

// The Subspace enemies' landed hits (the Subspace Army, the Tabuu fight, the debug --pve-enemy): the session's kill log (FsState.kills) is the players'
// alone, so the log reads them from each tick's World: an enemy's hit on a player from the step's hit events (its attacker an enemy, or an enemy's weapon:
// its thrower), a player's hit on an enemy from the enemy's damage going up (or its hit points down) over the step. Which player hit it is not in the
// World (the enemy's piece takes the hit, research/brawl/subspace.md): the nearest player in play with a hitbox out, else the nearest. A KO: the enemy's
// kill blow (BrawlEnemy.spent) or its defeat in that step; a player losing a stock within 240 ticks of an enemy's last hit on it.
#define NR_ENT 192
static struct {
    NsHit *h;
    u32 n, cap;
    f32 dmg[NR_ENT], hp[NR_ENT];
    u8 known[NR_ENT], spent[NR_ENT];
    u8 stocks[SESSION_MAX_PLAYERS];
    bool stocks_known;
} E;

static void enemy_tap(const World *w, u32 t);
static void enemy_reset(void);

static void drop_snaps(void)
{
    for (s32 i = 0; i < L.nsnap; i++) free(L.snap[i].b);
    L.nsnap = 0;
}

static bool grow(u32 want)
{
    if (want <= L.cap) return true;
    u32 c = L.cap ? L.cap : 4096u;
    while (c < want) c *= 2u;
    void *a = realloc(L.pads, c * sizeof *L.pads), *b = realloc(L.lap, c), *d = realloc(L.pct, c * sizeof *L.pct), *e = realloc(L.land, c * sizeof *L.land),
         *f = realloc(L.victim, c * sizeof *L.victim);
    if (a) L.pads = a;
    if (b) L.lap = b;
    if (d) L.pct = d;
    if (e) L.land = e;
    if (f) L.victim = f;
    if (!a || !b || !d || !e || !f) return false;
    L.cap = c;
    return true;
}

static void tap(void *user, const FSession *s, const Sim *sim, const SmPad *pads, s32 n)
{
    (void)user;
    nightscene_tap(s, sim, pads, n);
    const u32 t = sim->world.tick;
    if (!L.on || s->st.match_count != L.match || sim->assets != L.as || t < L.t0 || t > L.t0 + L.n) {   // a new match (or a gap): a new log
        drop_snaps();
        L.on = true, L.match = s->st.match_count, L.as = sim->assets, L.ecap = sim->entity_cap, L.ssz = sim_state_size(sim);
        L.t0 = t, L.n = 0, L.every = NR_EVERY0;
        enemy_reset();
    }
    const u32 i = t - L.t0;
    if (i < L.n) {   // a rollback re-steps from here: what was logged after it goes
        L.n = i;
        s32 k = 0;
        for (s32 j = 0; j < L.nsnap; j++) {
            if (L.snap[j].tick >= t) free(L.snap[j].b);
            else L.snap[k++] = L.snap[j];
        }
        L.nsnap = k;
        u32 m = 0;   // (and the enemies' hits it saw from here on; their states are read again from this tick)
        for (u32 h = 0; h < E.n; h++)
            if (E.h[h].before + KF_PREHIT_TICKS < t) E.h[m++] = E.h[h];
        E.n = m;
        memset(E.known, 0, sizeof E.known);
        E.stocks_known = false;
    }
    enemy_tap(&sim->world, t);
    if (!grow(i + 1u)) return;
    memset(L.pads[i], 0, sizeof L.pads[i]);
    memcpy(L.pads[i], pads, sizeof(SmPad) * (size_t)(n < SESSION_MAX_PLAYERS ? n : SESSION_MAX_PLAYERS));
    L.lap[i] = sim->world.rules.lap;
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++) {
        const Entity *e = player_active_c(&sim->world, p);
        L.pct[i][p] = e ? e->fighter.percent : 0.0F;
        L.land[i][p] = p < KF_PORTS ? s->st.kills.land_tick[p] : 0u;
        L.victim[i][p] = p < KF_PORTS ? s->st.kills.land_victim[p] : 0xFFu;
    }
    L.n = i + 1u;
    if (i % L.every) return;
    if (L.nsnap == NR_SNAPS) {   // full: every other one goes, the spacing doubles
        s32 k = 0;
        for (s32 j = 0; j < L.nsnap; j++) {
            if ((L.snap[j].tick - L.t0) % (2u * L.every)) free(L.snap[j].b);
            else L.snap[k++] = L.snap[j];
        }
        L.nsnap = k, L.every *= 2u;
        if (i % L.every) return;
    }
    u8 *b = malloc(L.ssz);
    if (!b) return;
    sim_save(sim, b);
    L.snap[L.nsnap++] = (Snap){ t, b };
}

void nightrec_init(void) { fsession_set_pad_tap(tap, NULL); }

static const Entity *enemy_at(const World *w, s32 i)   // entity i if it is a Subspace enemy (not a weapon), else NULL
{
    if (i < 0 || i >= w->nentities) return NULL;
    const Entity *e = &w->entities[i];
    if (!entity_live(e) || e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_BRAWL || brawl_cart(e)->code != BRAWL_ARTC_ENEMY) return NULL;
    return e;
}

static void enemy_hit_add(u32 pose, s32 a, s32 v, bool kill, f32 dmg)
{
    if (!pose || a < 0 || v < 0 || a > 255 || v > 255) return;
    for (u32 h = E.n; h-- > 0;)   // (a multi-hit's hits on one victim close together are one, as the players' are)
        if (E.h[h].a == a) {
            if (E.h[h].v == v && pose - E.h[h].before < 20u) {
                E.h[h].before = pose, E.h[h].dmg += dmg, E.h[h].kill |= kill;
                return;
            }
            break;
        }
    if (E.n == E.cap) {
        const u32 c = E.cap ? E.cap * 2u : 128u;
        NsHit *q = realloc(E.h, c * sizeof *q);
        if (!q) return;
        E.h = q, E.cap = c;
    }
    E.h[E.n++] = (NsHit){ pose, pose, (u8)a, (u8)v, kill, dmg };
}

// The player who hit enemy e this step: the nearest active fighter with a hitbox out, else the nearest (-1 none).
static s32 enemy_hitter(const World *w, const Entity *e)
{
    s32 best = -1;
    f32 bd = 0.0F;
    bool bh = false;
    const f32 ex = brawl_cart(e)->en.x, ey = brawl_cart(e)->en.y;
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++) {
        const Entity *f = player_active_c(w, p);
        if (!f) continue;
        const f32 k = xg_unit_ratio(w, f, e);
        const f32 dx = f->posture.pos.x * k - ex, dy = f->posture.pos.y * k - ey, d = dx * dx + dy * dy;
        bool hb = false;
        for (s32 j = 0; j < SM_HITBOXES && !hb; j++) hb = f->hit.hb[j].state != SM_HB_OFF;
        if (best < 0 || (hb && !bh) || (hb == bh && d < bd)) best = p, bd = d, bh = hb;
    }
    return best;
}

// One tap's enemy hits (World tick t, the step that made it just run).
static void enemy_tap(const World *w, u32 t)
{
    const u32 pose = kf_pose_tick(t);
    // an enemy (or its weapon) hit a player
    for (u32 i = 0; i < w->hitlog.n; i++) {
        const HitEvent *ev = &w->hitlog.ev[i];
        if (!((ev->kind == SM_HEV_HIT && !ev->mute) || ev->kind == SM_HEV_DAMAGE) || ev->victim < 0 || ev->victim >= w->nentities) continue;
        const Entity *v = &w->entities[ev->victim];
        const s32 p = v->fighter.port;
        if (v->kind != SM_KIND_FIGHTER || p < 0 || p >= SESSION_MAX_PLAYERS || !player_is_active(w, v)) continue;
        s32 a = ev->attacker;
        const Entity *ae = enemy_at(w, a);
        if (ae && brawl_cart(ae)->en.wp) a = brawl_cart(ae)->en.wp_owner, ae = enemy_at(w, a);   // (a weapon: its thrower's)
        if (!ae || brawl_cart(ae)->en.wp || NR_ENEMY + a > 255) continue;
        enemy_hit_add(pose, NR_ENEMY + a, p, false, ev->kind == SM_HEV_DAMAGE ? ev->damage : 0.0F);
    }
    // a player hit an enemy: its damage up, or its hit points down
    for (s32 i = 0; i < w->nentities && i < NR_ENT; i++) {
        const Entity *e = enemy_at(w, i);
        const BrawlEnemy *x = e ? &brawl_cart(e)->en : NULL;
        if (!x || x->wp || x->attached || !x->alive) {   // (gone or defeated since the last step: its last hit, if recent, was a KO)
            if (E.known[i] && (!x || !x->wp))
                for (u32 h = E.n; h-- > 0;)
                    if (E.h[h].v == NR_ENEMY + i) {
                        if (t - E.h[h].before < 240u) E.h[h].kill = true;
                        break;
                    }
            E.known[i] = 0;
            continue;
        }
        if (E.known[i]) {
            const f32 dd = x->damage - E.dmg[i], dh = E.hp[i] >= 0.0F && x->hp >= 0.0F ? E.hp[i] - x->hp : 0.0F;
            if (dd > 0.01F || dh > 0.01F) {
                const s32 by = enemy_hitter(w, e);
                if (by >= 0 && NR_ENEMY + i <= 255) enemy_hit_add(pose, by, NR_ENEMY + i, x->spent && !E.spent[i], dd > 0.01F ? dd : dh);
            }
        }
        E.known[i] = 1, E.dmg[i] = x->damage, E.hp[i] = x->hp, E.spent[i] = x->spent;
    }
    // a player's stock lost soon after an enemy's hit on it: that hit KO'd it
    for (s32 p = 0; p < SESSION_MAX_PLAYERS && p < SM_MAX_PORTS; p++) {
        const u8 st = (u8)w->rules.stocks[p];
        if (E.stocks_known && st < E.stocks[p])
            for (u32 h = E.n; h-- > 0;)
                if (E.h[h].v == p && E.h[h].a >= NR_ENEMY) {
                    if (t - E.h[h].before < 240u) E.h[h].kill = true;
                    break;
                }
        E.stocks[p] = st;
    }
    E.stocks_known = true;
}

static void enemy_reset(void)
{
    E.n = 0;
    memset(E.known, 0, sizeof E.known);
    E.stocks_known = false;
}

// The log's landed hits (as the studio's replay scan finds them: an attacker's last landed hit changed; a multi-hit's hits on one victim
// close together are one), each one's damage and whether it KO'd.
static u32 hits(const FSession *s, NsHit **out)
{
    u32 nh = 0, cap = 0;
    NsHit *H = NULL;
    u32 prev[SESSION_MAX_PLAYERS] = { 0 };
    for (u32 i = 0; i < L.n; i++)
        for (s32 p = 0; p < SESSION_MAX_PLAYERS && p < KF_PORTS; p++) {
            const u32 lt = L.land[i][p];
            if (!lt || lt == prev[p]) continue;
            prev[p] = lt;
            const u8 v = L.victim[i][p];
            if (v >= KF_PORTS || v == p) continue;
            NsHit *last = NULL;
            for (u32 h = nh; h-- > 0;)
                if (H[h].a == p) {
                    last = &H[h];
                    break;
                }
            if (last && last->v == v && lt - last->before < 20u) {
                last->before = lt;
                continue;
            }
            if (nh == cap) {
                cap = cap ? cap * 2u : 256u;
                NsHit *q = realloc(H, cap * sizeof *H);
                if (!q) return *out = H, nh;
                H = q;
            }
            H[nh++] = (NsHit){ lt, lt, (u8)p, v, false, 0.0F };
        }
    const KillLog *l = &s->st.kills;
    for (u32 h = 0; h < nh; h++) {
        NsHit *x = &H[h];
        const u32 a = x->first > L.t0 + 1u ? x->first - 1u : L.t0, b = kf_moment_tick(x->before, KF_MOMENT_IMPACT) + 2u;
        if (a >= L.t0 && b < L.t0 + L.n) x->dmg = L.pct[b - L.t0][x->v] - L.pct[a - L.t0][x->v];
        for (s32 p = 0; p < KF_PORTS; p++)
            for (s32 k = 0; k < (l->nkill[p] < KF_PER_PLAYER ? l->nkill[p] : KF_PER_PLAYER); k++)
                if (l->kill[p][k].attacker == x->a && l->kill[p][k].victim == x->v && l->kill[p][k].tick == x->before) x->kill = true;
    }
    for (s32 p = 0; p < KF_PORTS; p++)   // (a KO the scan didn't see as its attacker's last landed hit: a hit of its own)
        for (s32 k = 0; k < (l->nkill[p] < KF_PER_PLAYER ? l->nkill[p] : KF_PER_PLAYER); k++) {
            const KillRec *r = &l->kill[p][k];
            bool seen = !r->tick;
            for (u32 h = 0; h < nh && !seen; h++) seen = H[h].kill && H[h].before == r->tick && H[h].v == r->victim;
            if (seen) continue;
            if (nh == cap) {
                cap = cap ? cap * 2u : 256u;
                NsHit *q = realloc(H, cap * sizeof *H);
                if (!q) break;
                H = q;
            }
            H[nh++] = (NsHit){ r->tick, r->tick, r->attacker, r->victim, true, 0.0F };
        }
    *out = H;
    return nh;
}

u32 nightrec_hits(const FSession *s, NsHit **out)
{
    *out = NULL;
    return s && L.on && L.n ? hits(s, out) : 0u;
}

static int cmp_hit(const void *a, const void *b)
{
    const NsHit *x = a, *y = b;
    return x->first < y->first ? -1 : x->first > y->first;
}

u32 nightrec_hits_all(const FSession *s, NsHit **out)
{
    u32 n = nightrec_hits(s, out);
    u32 m = 0;
    for (u32 h = 0; s && L.on && L.n && h < E.n; h++) m += E.h[h].first >= L.t0 && E.h[h].before < L.t0 + L.n;
    if (!m) return n;
    NsHit *q = realloc(*out, (n + m) * sizeof *q);
    if (!q) return n;
    for (u32 h = 0; h < E.n; h++)
        if (E.h[h].first >= L.t0 && E.h[h].before < L.t0 + L.n) q[n++] = E.h[h];
    qsort(q, n, sizeof *q, cmp_hit);
    *out = q;
    return n;
}

bool nightrec_enemy_box(const World *w, s32 ref, f32 lo[3], f32 hi[3])
{
    if (!w || ref < NR_ENEMY) return false;
    const Entity *e = enemy_at(w, ref - NR_ENEMY);
    s32 kind, sub;
    f32 frame;
    Vec3 pos;
    bool right;
    const MatchAssets *as = world_assets(w);
    if (!e || !as || !brawl_enemy_view(w, e, &kind, &sub, &frame, &pos, &right)) return false;
    const f32 kst = as->stage_game ? sm_game_scale(as, as->stage_game, w->rules.xg_size) : 1.0F;
    const f32 k = sm_game_scale(as, SM_GAME_BRAWL, w->rules.xg_size) / (kst > 0.0F ? kst : 1.0F);
    Vec2 l, h;
    if (brawl_enemy_extent(e, &l, &h)) lo[0] = l.x * k, lo[1] = l.y * k, hi[0] = h.x * k, hi[1] = h.y * k;
    else lo[0] = (pos.x - 9.0F) * k, lo[1] = pos.y * k, hi[0] = (pos.x + 9.0F) * k, hi[1] = (pos.y + 16.0F) * k;   // (its piece's size: brawl_art_enemy.c ENEMY_BOX_*)
    lo[2] = (pos.z - 9.0F) * k, hi[2] = (pos.z + 9.0F) * k;
    const StageRect *b = &as->stage.blast;
    const f32 cx = 0.5F * (lo[0] + hi[0]), cy = 0.5F * (lo[1] + hi[1]);
    return b->right > b->left ? cx > b->left && cx < b->right && cy > b->bottom && cy < b->top : true;
}

bool nightrec_enemy_body(const World *w, s32 ref, f32 out[3])
{
    f32 lo[3], hi[3];
    if (!nightrec_enemy_box(w, ref, lo, hi)) return false;
    for (s32 q = 0; q < 3; q++) out[q] = 0.5F * (lo[q] + hi[q]);
    return true;
}

bool nightrec_enemy_air(const World *w, s32 ref)
{
    const Entity *e = w && ref >= NR_ENEMY ? enemy_at(w, ref - NR_ENEMY) : NULL;
    return e && !brawl_cart(e)->en.ground;
}

void nightrec_frame(const FSession *s, bool studio)
{
    if (!s || studio || !L.on || s->st.match_count != L.match) return;
    if (!session_night(&s->st) || (nightvar_get(NV_SCENES)->weight <= 0.0F && nightvar_get(NV_SCENESWIRE)->weight <= 0.0F && nightvar_get(NV_NEARMISS)->weight <= 0.0F && nightvar_get(NV_WIRECU)->weight <= 0.0F && !nightvar_needs_log(nightvar_default()))) return;   // (only a night screen that could show them)
    if (s->st.cine_end) return;   // (the MLG final blow's winner scene shows none of these: app/mlg_victor.h)
    // after the victory lap (the transition covers the screen; the log is whole): choose, then build one scene a frame
    if (!L.planned || L.planned_match != L.match) {
        // (a near-miss scan begun under the transition carries on into the results: it may need more frames than the transition has)
        static u32 scan_match = ~0u;
        const bool scanning = scan_match == L.match && s->st.phase == SESSION_RESULTS;
        if (!scanning && (s->st.phase != SESSION_MATCH || s->st.timer <= VT_LAP_END)) return;
        if (fsession_match_assets(s) != L.as) return;
        NsWindow w[NS_MAX_SCENES];
        if (nightvar_pick_ideal(s) == NV_NEARMISS) {   // the near misses: the log's scan (a few ms a frame), else the scenes below
            const s32 m = nightmiss_scan(s, s->st.kills.decided_tick, w);
            if (m < 0) {
                scan_match = L.match;
                return;
            }
            scan_match = ~0u;
            if (m > 0) {
                nightscene_plan_src(w, m, NS_SRC_NEARMISS, nightmiss_config()->slowmo);
                L.planned = true, L.planned_match = L.match, L.taken = 0;
                SDL_Log("nightrec: match %u: %d near miss scene(s); the log %u ticks, %d snapshots", L.match, (int)m, L.n, (int)L.nsnap);
                return;
            }
        }
        NsHit *H = NULL;
        const u32 nh = nightrec_hits_all(s, &H);   // (the players' and the Subspace enemies')
        const s32 n = nightscene_choose(H, nh, L.t0, s->st.kills.decided_tick, w);
        free(H);
        nightscene_plan(w, n);
        L.planned = true, L.planned_match = L.match, L.taken = 0;
        SDL_Log("nightrec: match %u: %d scene(s) from %u hits; the log %u ticks, %d snapshots %u ticks apart (%zu bytes each)", L.match, (int)n, nh, L.n,
                (int)L.nsnap, L.every, L.ssz);
        return;
    }
    if (L.taken >= nightscene_planned()) return;
    NsWindow w;
    if (nightscene_window(L.taken, &w)) {
        const Snap *best = NULL;
        for (s32 j = 0; j < L.nsnap; j++)
            if (L.snap[j].tick <= w.start && (!best || L.snap[j].tick > best->tick)) best = &L.snap[j];
        const u64 t0 = SDL_GetTicksNS();
        const bool ok = best && nightscene_take(L.taken, best->b, best->tick, L.ecap, L.as, (const SmPad (*)[SESSION_MAX_PLAYERS])L.pads, L.lap,
                                                (const f32 (*)[SESSION_MAX_PLAYERS])L.pct, L.t0, L.n);
        if (!ok) SDL_Log("nightrec: scene %d: the log doesn't cover it", (int)L.taken + 1);
        else SDL_Log("nightrec: scene %d built in %.1f ms", (int)L.taken + 1, (double)(SDL_GetTicksNS() - t0) * 1e-6);
    }
    L.taken++;
}

bool nightrec_ready(const FSession *s)
{
    return s && L.on && s->st.match_count == L.match && L.as && fsession_match_assets(s) == L.as && L.nsnap > 0 && L.n > 0;
}
u32 nightrec_t0(void) { return L.t0; }
u32 nightrec_len(void) { return L.on ? L.n : 0u; }
const MatchAssets *nightrec_assets(void) { return L.on ? L.as : NULL; }

s32 nightrec_snapshots(u32 *out, s32 cap)
{
    s32 k = 0;
    for (s32 j = 0; j < L.nsnap && k < cap; j++) out[k++] = L.snap[j].tick;   // (kept in tick order: appended as the match goes)
    return k;
}

bool nightrec_sim_at(Sim *sim, u32 tick)
{
    if (!sim || !L.on || !L.as || tick < L.t0 || tick >= L.t0 + L.n) return false;
    const Snap *best = NULL;
    for (s32 j = 0; j < L.nsnap; j++)
        if (L.snap[j].tick <= tick && (!best || L.snap[j].tick > best->tick)) best = &L.snap[j];
    if (!best) return false;
    sim_init(sim, L.as, 0, L.ecap);
    sim_load(sim, best->b);
    while (sim->world.tick < tick)
        if (!nightrec_step(sim)) return false;
    return true;
}

bool nightrec_step(Sim *sim)
{
    const u32 t = sim->world.tick;
    if (!L.on || t < L.t0 || t >= L.t0 + L.n) return false;
    SmPad p[SESSION_MAX_PLAYERS];
    memcpy(p, L.pads[t - L.t0], sizeof p);
    sim->world.rules.lap = L.lap[t - L.t0];
    sim_step_pads(sim, p, SESSION_MAX_PLAYERS);
    return true;
}

const f32 *nightrec_pct(u32 tick) { return L.on && tick >= L.t0 && tick < L.t0 + L.n ? L.pct[tick - L.t0] : NULL; }

void nightrec_shutdown(void)
{
    drop_snaps();
    free(L.pads), free(L.lap), free(L.pct), free(L.land), free(L.victim);
    memset(&L, 0, sizeof L);
}
