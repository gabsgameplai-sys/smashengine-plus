// frontend_split — split matches (research/crossgame.md §18, sm_split.h):
//
//   frontend_split [--rom smash_64.z64] [--iso melee.iso] [--brawl-iso ...] [--sm4sh-wua ...] [--ult-arc ...]
//
// 1. The line: its target from two percents (gain, clamp), its ease (monotonic, no overshoot, no snap), and in a
//    match driven by the players' percents.
// 2. SSB64 Mario on Dream Land | Melee Fox on Final Destination (two games, two stages of two games): the swap's
//    hysteresis (none inside the margin, one each way past it, no flicker standing on the line) and its transfer on
//    the ground (position converted between SSB64's units and Melee's, facing, the ground speed, percent, its own
//    stage's floor under it) and in the air (velocity, jumps by fraction).
// 3. Melee Falcon on Final Destination | Ultimate Mario on Ultimate's: both players as Falcon (side A), Falcon Dive's
//    catch and a normal grab with the line moved behind them: no swap while diving, catching, throwing, held,
//    thrown, in hitlag or hitstun; the swaps come after, from swappable states (Falcon's helpless fall into Mario's).
// 4. Random play (two players crossing the line, attacking) for three pairs of games: every swap from a swappable
//    state, a dormant twin's bytes never change, rollback (restore and resimulate) byte-identical every tick, and a
//    flipped input diverges (negative control); then through the frontend session (FSession, the descriptor's
//    split) with its rollback identity. Every swap watched also checks what it carried (check_transfer).
// 6. The carried states (crossgame.md §18.11), every game both ways (SSB64 <-> Melee, Brawl <-> Smash 4, Melee <->
//    Ultimate): a real hit (a jab: flinch; a forward tilt at 400 %: tumble) locked through its hitlag, then swapped
//    mid-hitstun with the frames, tumble and knockback carried; a landing's lag and a jump squat's frames carried and
//    run out on the same tick; a respawn's invincibility carried once off the platform (locked on it); the floor rule
//    (a landing past the twin's floor stays locked through its lag).
// SKIPs what lacks game data.
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fsession.h"
#include "gamedata.h"
#include "melee_game.h"
#include "ssb64_game.h"
#include "sm_player.h"
#include "sm_split.h"

extern const GameModule kSSB64Game, kBrawlGame, kSm4shGame, kUltGame;   // (the game modules: the assets' round trip)

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static int s_fails;

#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); s_fails++; } } while (0)

static bool kind_of(s32 mgame, const char *id, s32 *kind)
{
    s32 cell = session_cell_find_in(&s_content, id, mgame), e = session_cell_entry(&s_content, cell, mgame);
    if (e < 0 || !s_content.roster[e].ok) return false;
    *kind = s_content.roster[e].kind;
    return true;
}

// A pair: fighter A (its ManifestGame, canonical id) on stage A (SmGame, its stage id), fighter B on stage B.
typedef struct Pair {
    const char *label;
    s32 ga;
    const char *fa;
    s32 sga, sa;
    s32 gb;
    const char *fb;
    s32 sgb, sb;
} Pair;

static bool have(s32 mgame) { return (s_content.games >> mgame) & 1u; }

static const MatchAssets *pair_assets(const Pair *p, CharId *ca, CharId *cb)
{
    s32 ka, kb;
    if (!have(p->ga) || !have(p->gb) || !have(p->sga - 1) || !have(p->sgb - 1) || !kind_of(p->ga, p->fa, &ka) || !kind_of(p->gb, p->fb, &kb))
        return NULL;
    MatchKey k;
    memset(&k, 0, sizeof k);
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
    k.stage_game = p->sga, k.stage = p->sa;
    k.split_stage_game = p->sgb, k.split_stage = p->sb;
    k.nchars = 2;
    k.games[0] = fsession_sm_game(p->ga), k.kinds[0] = ka;
    k.games[1] = fsession_sm_game(p->gb), k.kinds[1] = kb;
    s_cache.clock += ASSET_CACHE_KEEP_TICKS + 1;   // (each test is done with the last one's assets: let the cache evict)
    AssetEntry *e = asset_cache_get(&s_cache, &k, true);
    if (!e) return NULL;
    s32 a = sim_char_for(e->assets, (GameId)k.games[0], ka), b = sim_char_for(e->assets, (GameId)k.games[1], kb);
    if (a < 0 || b < 0) return NULL;
    *ca = (CharId)a, *cb = (CharId)b;
    return e->assets;
}

static Sim *split_sim(const Pair *p)
{
    CharId ca, cb;
    const MatchAssets *a = pair_assets(p, &ca, &cb);
    if (!a) {
        printf("SKIP: %s: no data\n", p->label);
        return NULL;
    }
    Sim *s = malloc(sizeof *s);
    sim_init(s, a, 1234, 0);
    if (!split_start(s, 0, ca, 1, cb, (SplitRule){ 0 })) {
        printf("FAIL: %s: split_start\n", p->label);
        s_fails++;
        free(s);
        return NULL;
    }
    sim_rules_enable(s, 4);
    return s;
}

static void step(Sim *s, SmPad a, SmPad b)
{
    SmPad p[2] = { a, b };
    sim_step_pads(s, p, 2);
}

static const SmPad kNone;
static SmPad stick(s8 x, s8 y, u16 buttons) { SmPad p = { x, y, 0, 0, 0, 0, buttons }; return p; }

// The line held still at x (canonical): range, middle and target all x.
static void fix_line(World *w, f32 x) { w->split.lo = w->split.hi = w->split.mid = w->split.line = w->split.target = x; }

static Entity *active(World *w, s32 port) { return player_active(w, port); }
static f32 anchor(const World *w, s32 port) { return split_anchor(w, player_active_c(w, port)); }

// --- 1. the line ------------------------------------------------------------------------------------------------

static void test_line_math(void)
{
    SplitState sp;
    memset(&sp, 0, sizeof sp);
    sp.mid = 2.0F, sp.gain = 0.5F, sp.lo = -40.0F, sp.hi = 44.0F, sp.ease = 8.0F / 256.0F;
    CHECK(split_target(&sp, 0, 0) == 2.0F, "line: no gap, the middle");
    CHECK(split_target(&sp, 80, 20) == 32.0F, "line: P1 behind by 60 moves it 30 toward side B (P1's pick grows)");
    CHECK(split_target(&sp, 20, 80) == -28.0F, "line: P2 behind moves it toward side A");
    CHECK(split_target(&sp, 300, 0) == 44.0F && split_target(&sp, 0, 300) == -40.0F, "line: clamped to its range");
    // the ease: monotonic toward the target, never past it, no snap
    f32 line = 2.0F, prev = line, t = split_target(&sp, 300, 0);
    s32 n = 0;
    bool mono = true;
    for (; n < 2000 && t - line > 0.01F; n++) {
        line += (t - line) * sp.ease;
        mono &= line > prev && line <= t;
        prev = line;
    }
    CHECK(mono, "line: the ease is monotonic and never overshoots");
    CHECK(n > 60 && n < 600, "line: eases over %d ticks (not a snap, not forever)", (int)n);
    printf("line: target math ok; ease reaches the clamp in %d ticks\n", (int)n);
}

// The assets' bytes (the netplay handshake's hash) carry side B: the assets have it and save.
static void test_assets(const Pair *p)
{
    CharId ca, cb;
    const MatchAssets *a = pair_assets(p, &ca, &cb);
    if (!a) return;
    u8 *bytes = NULL;
    size_t n = 0;
    char err[200];
    CHECK(a->side_b && a->side_b->stage_game == (GameId)p->sgb, "%s: the assets have side B's stage", p->label);
    CHECK(match_assets_save(a, &bytes, &n, err, sizeof err), "%s: assets save: %s", p->label, err);
    if (!bytes) return;
    CHECK(match_assets_hash_bytes(bytes, n) == match_assets_hash(a), "%s: the bytes hash as the assets do", p->label);
    printf("%s: assets %zu bytes, side B %s stage (%d lines), hash %016llx\n", p->label, n, a->side_b ? a->side_b->stage.game : "?",
           a->side_b ? (int)a->side_b->stage.nlines : -1, (unsigned long long)match_assets_hash(a));
    free(bytes);
}

static void test_line_match(const Pair *p)
{
    Sim *s = split_sim(p);
    if (!s) return;
    World *w = &s->world;
    SplitState *sp = &w->split;
    printf("%s: span mid %.2f, range [%.2f, %.2f], line %.2f\n", p->label, (double)sp->mid, (double)sp->lo, (double)sp->hi, (double)sp->line);
    CHECK(sp->lo < sp->mid && sp->mid < sp->hi && sp->line == sp->mid, "%s: the line starts in the middle of its range", p->label);
    // P1 (side A's pick) at 120 %: the line eases toward side B's end, monotonic, within the range
    active(w, 0)->fighter.percent = 120.0F;
    f32 prev = sp->line;
    bool mono = true;
    for (s32 t = 0; t < 600; t++) {
        step(s, kNone, kNone);
        mono &= sp->line >= prev && sp->line <= sp->hi + 1e-4F;
        prev = sp->line;
    }
    CHECK(mono && sp->hi - sp->line < 1.0F, "%s: P1 behind: the line eased right to %.2f (max %.2f)", p->label, (double)sp->line, (double)sp->hi);
    // P2 far behind: back past the middle to side A's end
    active(w, 1)->fighter.percent = 300.0F;
    prev = sp->line;
    mono = true;
    for (s32 t = 0; t < 800; t++) {
        step(s, kNone, kNone);
        mono &= sp->line <= prev && sp->line >= sp->lo - 1e-4F;
        prev = sp->line;
    }
    CHECK(mono && sp->line - sp->lo < 1.0F, "%s: P2 behind: the line eased left to %.2f (min %.2f)", p->label, (double)sp->line, (double)sp->lo);
    free(s);
}

// --- 2. hysteresis and the transfer -----------------------------------------------------------------------------

// Steps until the player's swap count changes (or max ticks): true if it swapped; *at the tick count.
static bool step_until_swap(Sim *s, s32 port, SmPad a, SmPad b, s32 max, s32 *at, f32 *margin_seen)
{
    World *w = &s->world;
    u16 was = w->split.swaps[port];
    for (s32 t = 0; t < max; t++) {
        f32 x = anchor(w, port);
        // inside the margin (the line ± margin) no swap may happen
        if (margin_seen && fabsf(x - w->split.line) < w->split.margin - 0.05F) *margin_seen = 1.0F;
        step(s, a, b);
        if (w->split.swaps[port] != was) {
            if (at) *at = t;
            return true;
        }
    }
    return false;
}

static void test_swaps(const Pair *p)
{
    if (getenv("SPLIT_ONLY") && !strstr(p->label, getenv("SPLIT_ONLY"))) return;   // (a dev filter)
    Sim *s = split_sim(p);
    if (!s) return;
    World *w = &s->world;
    fix_line(w, 0.0F);
    // P2 out of the way: far right on side B, standing
    Entity *a0 = active(w, 0);
    printf("%s: P1 starts at %.2f (side %d), P2 at %.2f (side %d)\n", p->label, (double)anchor(w, 0), (int)split_side_of(w, a0),
           (double)anchor(w, 1), (int)split_side_of(w, active(w, 1)));
    for (s32 t = 0; t < 20; t++) step(s, kNone, kNone);   // (settle: land, stand)
    if (p->sga != p->sgb || p->sa != p->sb)   // (one stage twice: P2 spawns on the spot where P1 does, past the line, and swaps at once)
        CHECK(split_side_of(w, active(w, 0)) == 0 && split_side_of(w, active(w, 1)) == 1, "%s: P1 on side A, P2 on side B at the start", p->label);
    // walk right until the swap
    s32 at = -1;
    f32 inside = 0.0F;
    const Entity *before = active(w, 0);
    Entity *twin = split_twin(w, before);
    bool swapped = step_until_swap(s, 0, stick(70, 0, 0), kNone, 600, &at, &inside);
    Entity *now = active(w, 0);
    CHECK(swapped && now == twin, "%s: walking right P1 swaps to its twin", p->label);
    if (!swapped) {
        free(s);
        return;
    }
    const Entity *old = before;   // (dormant now, its state as it was at the swap)
    f32 xo = split_anchor(w, old), xn = split_anchor(w, now);
    printf("%s: ground swap after %d ticks: old %s x %.3f -> new %s x %.3f (line %.2f, margin %.2f), new state %s, percent %.1f -> %.1f\n",
           p->label, (int)at, entity_game(w, old)->name, (double)xo, entity_game(w, now)->name, (double)xn, (double)w->split.line,
           (double)w->split.margin, split_class_name(split_class(w, now)), (double)old->fighter.percent, (double)now->fighter.percent);
    CHECK(old->kind == SM_KIND_DORMANT && now->kind == SM_KIND_FIGHTER, "%s: the old body sleeps, the twin is in play", p->label);
    CHECK(xo > w->split.line + w->split.margin && xo < w->split.line + w->split.margin + 2.0F, "%s: the swap came just past the margin (%.3f)", p->label, (double)xo);
    CHECK(inside > 0.0F, "%s: the walk passed through the margin without a swap", p->label);
    CHECK(fabsf(xn - xo) < 1e-3F, "%s: the position carries across the units (%.4f vs %.4f)", p->label, (double)xn, (double)xo);
    CHECK(now->posture.facing == old->posture.facing, "%s: the facing carries", p->label);
    CHECK(now->situation == SM_GROUND && now->coll.floor_line >= 0, "%s: grounded on its own stage's floor", p->label);
    CHECK(split_class(w, now) == SM_SC_WAIT, "%s: the twin wakes in its wait", p->label);
    f32 vo = (old->posture.pos.x - old->posture.pos_prev.x) * split_scale(w, old->game);
    CHECK(fabsf(vo) > 0.05F, "%s: the old body was moving (%.3f a tick)", p->label, (double)vo);
    CHECK(fabsf(now->fighter.percent - old->fighter.percent) < 1.0F, "%s: the percent carries", p->label);
    // the next tick it moves on at about the carried speed (its own friction aside)
    f32 x1 = anchor(w, 0);
    for (s32 k = 0; k < 4; k++) step(s, stick(70, 0, 0), kNone);   // (Brawl's walk starts a tick late)
    f32 vn = (anchor(w, 0) - x1) * 0.25F;
    CHECK(vn > 0.0F && vn > 0.3F * vo, "%s: the ground speed carries (%.3f after %.3f)", p->label, (double)vn, (double)vo);
    // standing on the line: no flicker
    for (s32 t = 0; t < 400 && anchor(w, 0) > w->split.line + 4.0F; t++) step(s, stick(-40, 0, 0), kNone);
    // (then bursts of three ticks with a rest between: a fast walker slides on past a tap, a slow one's stick turns it first)
    for (s32 t = 0; t < 300 && anchor(w, 0) > w->split.line + 2.0F; t++) step(s, t % 9 < 3 ? stick(-40, 0, 0) : kNone, kNone);
    u16 sw = w->split.swaps[0];
    for (s32 t = 0; t < 120; t++) step(s, kNone, kNone);
    CHECK(w->split.swaps[0] == sw && fabsf(anchor(w, 0) - w->split.line) < w->split.margin, "%s: standing on the line (%.2f): no swap", p->label,
          (double)anchor(w, 0));
    // walk back left: one swap back, past the margin
    inside = 0.0F;
    swapped = step_until_swap(s, 0, stick(-70, 0, 0), kNone, 600, &at, &inside);
    CHECK(swapped && active(w, 0) == before, "%s: walking back left swaps back", p->label);
    CHECK(active(w, 0)->posture.facing == now->posture.facing, "%s: ... facing as it walked (%d -> %d)", p->label, (int)now->posture.facing,
          (int)active(w, 0)->posture.facing);
    CHECK(split_anchor(w, active(w, 0)) < w->split.line - w->split.margin, "%s: ... past the margin on the other side", p->label);
    for (s32 t = 0; t < 30; t++) step(s, stick(-70, 0, 0), kNone);
    CHECK(w->split.swaps[0] == 2, "%s: two swaps in all (%u)", p->label, (unsigned)w->split.swaps[0]);
    // the air: a jump toward the line, drifting across
    for (s32 t = 0; t < 40; t++) step(s, kNone, kNone);
    Entity *g = active(w, 0);
    // (a gentle tilt: the body faces left after walking back, and a firmer one turns it into a dash whose run slides
    // across the line in the settle below)
    for (s32 t = 0; t < 400 && anchor(w, 0) < w->split.line - 18.0F; t++) step(s, stick(40, 0, 0), kNone);
    for (s32 t = 0; t < 400 && anchor(w, 0) > w->split.line - 12.0F; t++) step(s, stick(-70, 0, 0), kNone);
    for (s32 t = 0; t < 30; t++) step(s, kNone, kNone);
    // jump, then drift right
    step(s, stick(0, 0, SM_PAD_X), kNone);
    step(s, stick(0, 0, SM_PAD_X), kNone);
    sw = w->split.swaps[0];
    s32 t = 0;
    for (; t < 120 && w->split.swaps[0] == sw; t++) step(s, stick(127, 0, 0), kNone);
    Entity *n2 = active(w, 0);
    CHECK(w->split.swaps[0] != sw && n2 != g, "%s: a jump drifting across swaps", p->label);
    if (w->split.swaps[0] != sw) {
        s32 ou = 0, om = 1, nu = 0, nm = 1;
        entity_game(w, g)->split->jumps(w, g, &ou, &om);
        entity_game(w, n2)->split->jumps(w, n2, &nu, &nm);
        f32 vy_o = (g->posture.pos.y - g->posture.pos_prev.y) * split_scale(w, g->game);
        printf("%s: air swap: old %s (%s, jumps %d/%d, vy %.3f) -> new %s (%s, jumps %d/%d)\n", p->label, entity_game(w, g)->name,
               split_class_name(split_class(w, g)), (int)ou, (int)om, (double)vy_o, entity_game(w, n2)->name,
               split_class_name(split_class(w, n2)), (int)nu, (int)nm);
        CHECK(n2->situation == SM_AIR, "%s: the air swap wakes airborne", p->label);
        u8 c = split_class(w, n2);
        CHECK(c == SM_SC_FALL, "%s: ... in its fall (%s)", p->label, split_class_name(c));
        CHECK(nu == (ou * nm + om / 2) / om, "%s: jumps by the fraction used (%d/%d -> %d/%d)", p->label, (int)ou, (int)om, (int)nu, (int)nm);
        f32 y0 = anchor(w, 0), yy0 = n2->posture.pos.y * split_scale(w, n2->game);
        step(s, stick(127, 0, 0), kNone);
        f32 vy_n = n2->posture.pos.y * split_scale(w, n2->game) - yy0;
        (void)y0;
        CHECK(fabsf(vy_n - vy_o) < 0.6F, "%s: the vertical speed carries (%.3f after %.3f)", p->label, (double)vy_n, (double)vy_o);
    }
    free(s);
}

// --- 3. Falcon Dive and a grab: the locks ---------------------------------------------------------------------

// What a swap carried (research/crossgame.md §18.3): the twin's own view of its state (its game's carry) against the
// old body's (dormant now, its state as it was at the swap): the same lag or hitstun frames, tumble, the knockback
// converted between the units, the timers; a lag state only onto the twin's floor. Counts by kind.
static s32 s_carried[5];
static void check_transfer(World *w, const char *label, const Entity *old, const Entity *now)
{
    SplitCarry a, b;
    split_carry(w, old, &a);
    split_carry(w, now, &b);
    if (split_class_swappable(split_class(w, old))) a.kind = SM_SCARRY_NONE;   // (the class's own wake)
    CHECK(now->hit.body.intangible == old->hit.body.intangible && now->hit.body.invincible == old->hit.body.invincible,
          "%s: the timers carry (intangible %d / %d, invincible %d / %d)", label, (int)old->hit.body.intangible,
          (int)now->hit.body.intangible, (int)old->hit.body.invincible, (int)now->hit.body.invincible);
    CHECK(now->posture.facing == old->posture.facing, "%s: the facing carries (%s %s -> %s %s)", label, entity_game(w, old)->name,
          split_class_name(split_class(w, old)), entity_game(w, now)->name, split_class_name(split_class(w, now)));
    if (a.kind < 5) s_carried[a.kind]++;
    // the twin's joints are where it stands from the swap's tick (an SSB64 body's are kept matrices: still where it went dormant, the
    // new status's effects stood there, research/crossgame.md §18.13)
    if (now->game == SM_GAME_SSB64) {
        const Mat43 *j = &ssb64_ext((Entity *)now)->world[0];
        f32 dx = j->m[3][0] - now->posture.pos.x, dy = j->m[3][1] - now->posture.pos.y;
        CHECK(dx * dx + dy * dy < 30.0F * 30.0F, "%s: the twin's joints stand where it does (off by %.1f, %.1f)", label, (double)dx, (double)dy);
    }
    f32 r = split_scale(w, old->game) / split_scale(w, now->game);
    switch (a.kind) {
    case SM_SCARRY_LAND: case SM_SCARRY_JUMPSQUAT:
        CHECK(now->situation == SM_GROUND, "%s: a lag state swaps only onto the twin's floor (%s)", label, split_class_name(split_class(w, now)));
        CHECK(b.kind == a.kind && b.frames == a.frames, "%s: %s: %d frames left -> the twin's %s with %d (kind %d)", label,
              a.kind == SM_SCARRY_LAND ? "landing lag" : "jump squat", (int)a.frames, split_class_name(split_class(w, now)), (int)b.frames,
              (int)b.kind);
        break;
    case SM_SCARRY_DAMAGE: {
        CHECK(b.kind == SM_SCARRY_DAMAGE && b.frames == a.frames && b.tumble == a.tumble,
              "%s: hitstun %d (%s) -> the twin's %s: kind %d, %d frames (%s)", label, (int)a.frames, a.tumble ? "tumble" : "flinch",
              split_class_name(split_class(w, now)), (int)b.kind, (int)b.frames, b.tumble ? "tumble" : "flinch");
        f32 ex = a.kb.x * r, ey = a.kb.y * r;
        bool ground = old->situation == SM_GROUND || now->situation == SM_GROUND;
        f32 tol = 1e-3F * (fabsf(ex) + fabsf(ey) + 1.0F);
        CHECK(fabsf(b.kb.x - ex) <= tol && (ground || fabsf(b.kb.y - ey) <= tol), "%s: the knockback converted (%.4f, %.4f) -> (%.4f, %.4f)",
              label, (double)ex, (double)ey, (double)b.kb.x, (double)b.kb.y);
        break;
    }
    default: break;
    }
}

// Every swap from a swappable state (a swappable class or a state to carry): the body that went dormant keeps the
// state it swapped from; and what it carried (check_transfer).
static s32 s_nport = 2;   // the players a random-play run watches
static u16 s_seen[SM_MAX_PORTS];
static Entity *s_last_active[SM_MAX_PORTS];
static void watch_swaps(World *w, const char *label)
{
    for (s32 port = 0; port < s_nport; port++) {
        if (w->split.swaps[port] != s_seen[port] && s_last_active[port]) {
            const Entity *old = s_last_active[port];
            u8 c = split_class(w, old);
            const GameModule *g = entity_game(w, old);
            s32 hl = g->xg && g->xg->hitlag_left ? g->xg->hitlag_left(w, old) : 0;
            CHECK(split_state_swappable(w, old) && hl <= 0 && old->situation != SM_LEDGE, "%s: P%d swapped from %s (hitlag %d)", label,
                  (int)port + 1, split_class_name(c), (int)hl);
            check_transfer(w, label, old, player_active(w, port));
        }
        s_seen[port] = w->split.swaps[port];
        s_last_active[port] = player_active(w, port);
    }
}

static s32 s_hitlag_locked;   // ticks a body that wanted the other side spent locked in hitlag (falcon_locks)
static void falcon_locks(const Pair *p, bool dive)
{
    Sim *s = split_sim(p);
    if (!s) return;
    World *w = &s->world;
    const char *what = dive ? "Falcon Dive" : "grab";
    // the line far right: P2 wants side A and becomes a Falcon too
    fix_line(w, 120.0F);
    for (s32 t = 0; t < 30; t++) step(s, kNone, kNone);
    CHECK(split_side_of(w, active(w, 1)) == 0, "%s: P2 swapped to side A (a Falcon)", p->label);
    memset(s_seen, 0, sizeof s_seen);
    memset(s_last_active, 0, sizeof s_last_active);
    watch_swaps(w, p->label);
    // P1 walks to P2
    s32 t = 0;
    for (; t < 600; t++) {
        f32 dx = active(w, 1)->posture.pos.x - active(w, 0)->posture.pos.x;
        if (fabsf(dx) < (dive ? 8.0F : 9.0F)) break;
        step(s, stick(dx > 0 ? 60 : -60, 0, 0), kNone);
        watch_swaps(w, p->label);
    }
    for (s32 k = 0; k < 8; k++) step(s, kNone, kNone);
    // face P2 and catch it
    f32 dx = active(w, 1)->posture.pos.x - active(w, 0)->posture.pos.x;
    CHECK((dx > 0) == (active(w, 0)->posture.facing > 0), "%s: P1 faces P2", p->label);
    bool caught = false;
    s32 caught_t = -1;
    for (t = 0; t < 60 && !caught; t++) {
        SmPad a = dive ? stick(0, 127, t < 3 ? SM_PAD_B : 0) : stick(0, 0, t < 2 ? SM_PAD_Z : 0);
        step(s, a, kNone);
        watch_swaps(w, p->label);
        caught = split_class(w, active(w, 1)) == SM_SC_CAPTURE;
        if (caught) caught_t = t;
    }
    printf("%s: %s: P1 %s, P2 %s at tick %d\n", p->label, what, split_class_name(split_class(w, active(w, 0))),
           split_class_name(split_class(w, active(w, 1))), (int)caught_t);
    CHECK(caught, "%s: %s caught P2", p->label, what);
    if (!caught) {
        free(s);
        return;
    }
    // the line now far left: both want side B, both are locked
    fix_line(w, -150.0F);
    Entity *p1 = active(w, 0), *p2 = active(w, 1);
    s32 locked_ticks[2] = { 0, 0 }, hitlag_ticks = 0, swap_t[2] = { -1, -1 };
    u8 swap_cls[2] = { 0, 0 };
    bool swap_ok[2] = { false, false };
    bool wrong = false;
    for (t = 0; t < 900 && (swap_t[0] < 0 || swap_t[1] < 0); t++) {
        u8 c1 = split_class(w, p1), c2 = split_class(w, p2);
        const GameModule *g2 = entity_game(w, p2);
        bool lag2 = g2->xg->hitlag_left(w, p2) > 0;
        // grab: a throw at 40 (forward), so the hold ends
        SmPad a = !dive && t == 40 ? stick(127, 0, 0) : kNone;
        step(s, a, kNone);
        watch_swaps(w, p->label);
        for (s32 k = 0; k < 2; k++) {
            Entity *e = k ? p2 : p1;
            u8 c = k ? c2 : c1;
            (void)c;
            if (swap_t[k] < 0 && active(w, k) != e) {
                swap_t[k] = t;
                swap_cls[k] = split_class(w, e);   // (the body that went dormant keeps the state it swapped from)
                swap_ok[k] = split_state_swappable(w, e);
            } else if (swap_t[k] < 0) {
                locked_ticks[k]++;
                if (!w->split.pending[k]) wrong = true;   // wants side B, must be pending
            }
        }
        if (lag2 && swap_t[1] < 0) hitlag_ticks++;
    }
    printf("%s: %s: P1 locked %d ticks, swapped at %d from %s; P2 locked %d ticks (%d in hitlag), swapped at %d from %s\n", p->label, what,
           (int)locked_ticks[0], (int)swap_t[0], split_class_name(swap_cls[0]), (int)locked_ticks[1], (int)hitlag_ticks, (int)swap_t[1],
           split_class_name(swap_cls[1]));
    CHECK(!wrong, "%s: %s: a locked body that wants the other side is pending", p->label, what);
    CHECK(locked_ticks[0] > 10 && locked_ticks[1] > 10, "%s: %s: both stay locked through it", p->label, what);
    CHECK(swap_t[0] >= 0 && swap_t[1] >= 0, "%s: %s: both swap once free", p->label, what);
    CHECK(swap_ok[0] && swap_ok[1], "%s: %s: both swapped from swappable states", p->label, what);
    s_hitlag_locked += hitlag_ticks;
    if (dive && swap_cls[0] == SM_SC_FALL_SPECIAL) {
        Entity *n = active(w, 0);
        s32 u = 0, m = 1;
        entity_game(w, n)->split->jumps(w, n, &u, &m);
        CHECK(split_class(w, n) == SM_SC_FALL_SPECIAL && u == m, "%s: Falcon's helpless fall swaps into %s's (%s, jumps %d/%d)", p->label,
              entity_game(w, n)->name, split_class_name(split_class(w, n)), (int)u, (int)m);
    }
    free(s);
}

// --- 4. random play: invariants and rollback --------------------------------------------------------------------

static u32 s_rng;
static u32 rnd(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return s_rng;
}

// A player's pad: runs toward a goal on the other side of the line now and then, jumps, attacks, grabs.
static SmPad play(const World *w, s32 port, u32 t)
{
    const Entity *e = player_active_c(w, port);
    if (!e) return kNone;
    f32 x = split_anchor(w, e), goal = (t / 150u + (u32)port) & 1u ? w->split.line + 35.0F : w->split.line - 35.0F;
    SmPad p = stick(x < goal - 4.0F ? 100 : x > goal + 4.0F ? -100 : 0, 0, 0);
    u32 r = rnd() % 100;
    if (r < 4) p.buttons |= SM_PAD_X;
    else if (r < 9) p.buttons |= SM_PAD_A;
    else if (r < 11) p.buttons |= SM_PAD_Z;
    else if (r < 13) p.buttons |= SM_PAD_B, p.sy = (s8)(r & 1 ? 127 : 0);
    else if (r < 15) p.buttons |= SM_PAD_R;
    return p;
}

#define RB_K 7
// Random play of `np` players (ports 0..np-1) for `ticks` ticks on a started split sim s (freed): every swap from a swappable state,
// the dormant bodies' bytes untouched, rollback identity every third tick, a flipped input diverging; min_swaps swaps in all.
static void random_core(Sim *s, const char *label, s32 np, s32 ticks, s32 min_swaps)
{
    Sim *r = malloc(sizeof *r);
    s_nport = np;
    World *w = &s->world;
    size_t n = sim_state_size(s);
    u8 *ring[RB_K + 1], *a = malloc(n), *b = malloc(n);
    for (s32 i = 0; i <= RB_K; i++) ring[i] = malloc(n);
    static SmPad pads[20000][SM_MAX_PORTS];
    s_rng = 0x9E3779B9u ^ (u32)ticks;
    memset(s_seen, 0, sizeof s_seen);
    memset(s_last_active, 0, sizeof s_last_active);
    // the dormant twins' bytes: unchanged while they sleep
    static u8 twin_bytes[SM_MAX_ENTITIES][sizeof(Entity)];
    bool twin_have[SM_MAX_ENTITIES] = { false };
    s32 bad_twin = 0, bad_rb = 0, compared = 0, swaps = 0, hurt = 0;
    for (s32 t = 0; t < ticks; t++) {
        sim_save(s, ring[t % (RB_K + 1)]);
        for (s32 k = 0; k < np; k++) pads[t][k] = play(w, k, (u32)t);
        sim_step_pads(s, pads[t], np);
        watch_swaps(w, label);
        for (s32 k = 0; k < np; k++) {   // (ticks a player was in hitstun or tumble: the sides' bodies do hit each other)
            const Entity *q = player_active_c(w, k);
            const u8 c = q ? split_class(w, q) : 0;
            hurt += c == SM_SC_DAMAGE || c == SM_SC_DAMAGE_FLY;
        }
        for (s32 i = 0; i < w->nentities; i++) {
            const Entity *e = &w->entities[i];
            if (e->kind != SM_KIND_DORMANT) {
                twin_have[i] = false;
                continue;
            }
            if (twin_have[i] && memcmp(twin_bytes[i], e, sizeof *e) && bad_twin++ < 3)
            {
                size_t o = 0;
                while (o < sizeof *e && ((const u8 *)e)[o] == twin_bytes[i][o]) o++;
                printf("FAIL: %s: the dormant body %d changed at tick %d (byte %zu of Entity; game_ext starts at %zu)\n", label, (int)i, (int)t, o, offsetof(Entity, game_ext));
            }
            memcpy(twin_bytes[i], e, sizeof *e);
            twin_have[i] = true;
        }
        // rollback: restore K ticks back, resimulate, compare
        s32 u0 = t + 1 - RB_K;
        if (u0 < 0 || (t % 3)) continue;
        *r = *s;   // (the step context: assets, the cap; the World is then the snapshot's)
        sim_load(r, ring[u0 % (RB_K + 1)]);
        r->split_side = 0, r->assets = r->split_assets[0];
        for (s32 u = u0; u <= t; u++) sim_step_pads(r, pads[u], np);
        sim_save(s, a);
        sim_save(r, b);
        compared++;
        if ((memcmp(a, b, n) || sim_checksum(s) != sim_checksum(r)) && bad_rb++ < 3)
            printf("FAIL: %s: restore at %d and resimulate to %d differs\n", label, (int)u0, (int)t);
    }
    for (s32 k = 0; k < np; k++) swaps += w->split.swaps[k];
    // negative control: a flipped input in the window diverges
    s32 t0 = ticks - RB_K;
    *r = *s;
    sim_load(r, ring[t0 % (RB_K + 1)]);
    r->split_side = 0, r->assets = r->split_assets[0];
    sim_save(r, a);
    bool diverged = false;
    {
        Sim *q = malloc(sizeof *q);
        *q = *r;
        for (s32 u = t0; u < ticks; u++) sim_step_pads(r, pads[u], np);
        for (s32 u = t0; u < ticks; u++) {
            SmPad f[SM_MAX_PORTS];
            memcpy(f, pads[u], sizeof f);
            if (u == t0) f[0].buttons ^= SM_PAD_A, f[0].sx = (s8)(f[0].sx ? 0 : 100);
            sim_step_pads(q, f, np);
        }
        diverged = sim_checksum(q) != sim_checksum(r);
        free(q);
    }
    printf("%s: %d ticks of random play, %d swaps (P1 %u, P2 %u), %d player-ticks in hitstun, %d resims compared, line %.2f\n", label, (int)ticks, (int)swaps,
           (unsigned)w->split.swaps[0], (unsigned)w->split.swaps[1], (int)hurt, (int)compared, (double)w->split.line);
    CHECK(hurt > 0, "%s: the players hit each other (%d player-ticks in hitstun)", label, (int)hurt);
    CHECK(swaps >= min_swaps, "%s: the players crossed the line (%d swaps)", label, (int)swaps);
    CHECK(!bad_twin, "%s: dormant bodies untouched (%d changes)", label, (int)bad_twin);
    CHECK(!bad_rb, "%s: rollback identity (%d mismatches)", label, (int)bad_rb);
    CHECK(diverged, "%s: negative control: a flipped input diverged", label);
    for (s32 i = 0; i <= RB_K; i++) free(ring[i]);
    free(a);
    free(b);
    free(r);
    free(s);
}

static void random_play(const Pair *p, s32 ticks)
{
    Sim *s = split_sim(p);
    if (s) random_core(s, p->label, 2, ticks, 4);
}

// --- 6. the carried states: hitstun, landing lag, jump squat, respawn invincibility --------------------------------

static Entity *s_victim;   // the victim's body before the swap
static const char *s_what;

// The line placed so the victim (port v) wants the other side whatever it does and the other player stays put.
static void line_wanting(World *w, s32 v)
{
    Entity *e = active(w, v);
    fix_line(w, split_side_of(w, e) == 0 ? anchor(w, v) - 300.0F : anchor(w, v) + 300.0F);
}

// The line between the two players (neither wants to swap).
static void line_between(World *w)
{
    f32 a = anchor(w, 0), b = anchor(w, 1);
    fix_line(w, (a + b) * 0.5F);
}

static s32 hitlag_of(World *w, const Entity *e)
{
    const GameModule *g = entity_game(w, e);
    return g->xg && g->xg->hitlag_left ? g->xg->hitlag_left(w, e) : 0;
}

static void step_v(Sim *s, s32 v, SmPad q)
{
    if (v == 0) step(s, q, kNone);
    else step(s, kNone, q);
}

// A real hit across the line: the other player walks up to the victim (the line kept between them, a narrow margin)
// and jabs it (a forward tilt when `tilt`); the victim at `percent`. True once the victim is in hitlag or hitstun.
static bool jab(Sim *s, s32 v, f32 percent, bool tilt)
{
    World *w = &s->world;
    s32 a = 1 - v;
    w->split.margin = 0.5F;
    for (s32 t = 0; t < 600; t++) {
        line_between(w);
        f32 dx = anchor(w, v) - anchor(w, a);
        if (fabsf(dx) < 7.0F) break;
        step_v(s, a, stick(dx > 0.0F ? 40 : -40, 0, 0));
    }
    for (s32 t = 0; t < 12; t++) {
        line_between(w);
        step(s, kNone, kNone);
    }
    Entity *e = active(w, v);
    e->fighter.percent = percent;
    f32 dx = anchor(w, v) - anchor(w, a);
    s8 sx = tilt ? (s8)(dx > 0.0F ? 50 : -50) : 0;
    for (s32 t = 0; t < 40; t++) {
        line_between(w);
        step_v(s, a, stick(t < 2 ? sx : 0, 0, t < 2 ? SM_PAD_A : 0));
        u8 c = split_class(w, e);
        if (active(w, v) == e && (hitlag_of(w, e) > 0 || c == SM_SC_DAMAGE || c == SM_SC_DAMAGE_FLY)) return true;
    }
    printf("  (the attack missed: distance %.2f, the attacker facing %d, %s)\n", (double)dx, (int)active(w, a)->posture.facing,
           split_class_name(split_class(w, active(w, a))));
    return false;
}

// A hit, then the line moved behind the victim: locked through the hitlag, it swaps on the first tick after it,
// from hitstun, into the twin's own flinch or tumble with the frames left and the knockback converted.
static void carry_hitstun(const Pair *p, s32 v, bool strong)
{
    Sim *s = split_sim(p);
    if (!s) return;
    World *w = &s->world;
    char label[200];
    snprintf(label, sizeof label, "%s: P%d %s hit", p->label, (int)v + 1, strong ? "strong" : "weak");
    line_between(w);
    for (s32 t = 0; t < 30; t++) step(s, kNone, kNone);
    Entity *e = active(w, v);
    if (!jab(s, v, strong ? 400.0F : 0.0F, strong)) {
        CHECK(false, "%s: the jab didn't land (%s)", label, split_class_name(split_class(w, e)));
        free(s);
        return;
    }
    line_wanting(w, v);
    s32 hitlag_locked = hitlag_of(w, e) > 0, t = 0;
    bool unpended = false;
    u16 sw = w->split.swaps[v];
    for (; t < 120 && w->split.swaps[v] == sw; t++) {
        step(s, kNone, kNone);
        if (w->split.swaps[v] != sw) break;
        if (hitlag_of(w, e) > 0) {
            hitlag_locked++;
            unpended |= !w->split.pending[v];
        }
    }
    Entity *now = active(w, v);
    SplitCarry a;
    split_carry(w, e, &a);
    printf("%s: %s -> %s after %d ticks (%d locked in hitlag): %s, %d frames of hitstun left, kb (%.3f, %.3f) -> %s %s\n", label,
           entity_game(w, e)->name, entity_game(w, now)->name, (int)t, (int)hitlag_locked, a.tumble ? "tumble" : "flinch", (int)a.frames,
           (double)a.kb.x, (double)a.kb.y, split_class_name(split_class(w, now)), now->situation == SM_GROUND ? "grounded" : "airborne");
    CHECK(now != e, "%s: swapped", label);
    CHECK(hitlag_locked > 0 && !unpended, "%s: locked (pending) through its hitlag (%d ticks)", label, (int)hitlag_locked);
    CHECK(a.kind == SM_SCARRY_DAMAGE && a.frames > 0, "%s: swapped mid-hitstun (kind %d, %d frames)", label, (int)a.kind, (int)a.frames);
    CHECK(a.tumble == (u8)strong, "%s: %s as expected", label, strong ? "tumble" : "a flinch");
    if (now != e) check_transfer(w, label, e, now);
    // its own hitstun counts down from there: one frame a tick
    SplitCarry b;
    split_carry(w, now, &b);
    s32 n = b.frames, bad = 0;
    for (s32 k = 1; k < n && k < 8; k++) {
        step(s, kNone, kNone);
        u8 cl = split_class(w, now);
        if (cl != SM_SC_DAMAGE && cl != SM_SC_DAMAGE_FLY) break;   // (its own game's landing out of it)
        split_carry(w, now, &b);
        if ((b.kind != SM_SCARRY_DAMAGE || b.frames != n - k) && bad++ < 2)
            printf("  (%s: tick %d: kind %d, %d frames, %s, expected %d)\n", label, (int)k, (int)b.kind, (int)b.frames,
                   split_class_name(split_class(w, now)), (int)(n - k));
    }
    CHECK(!bad, "%s: the twin's hitstun counts down a frame a tick", label);
    free(s);
}

// Steps until the body's carry is of `kind` (or max): true when it is.
static bool step_until_carry(Sim *s, const Entity *e, u8 kind, SmPad (*pad)(s32 t), s32 v, s32 max)
{
    World *w = &s->world;
    for (s32 t = 0; t < max; t++) {
        SmPad q = pad ? pad(t) : kNone;
        if (v == 0) step(s, q, kNone);
        else step(s, kNone, q);
        SplitCarry c;
        split_carry(w, e, &c);
        if (c.kind == kind && split_class(w, e) != SM_SC_WAIT) return true;
        if (active(w, v) != e) return false;
    }
    return false;
}

// A short hop and a neutral air: its landing lag.
static SmPad pad_hop_nair(s32 t) { return t == 0 ? stick(0, 0, SM_PAD_X) : t == 4 ? stick(0, 0, SM_PAD_A) : kNone; }
static SmPad pad_jump(s32 t) { (void)t; return stick(0, 0, SM_PAD_X); }

// Landing lag: the line moved on the landing; the twin's landing with the lag left as it, which runs out on the
// same tick; then, past the edge of the twin's floor, the floor rule: locked (pending) through the lag.
static void carry_landing(const Pair *p, s32 v)
{
    Sim *s = split_sim(p);
    if (!s) return;
    World *w = &s->world;
    char label[200];
    snprintf(label, sizeof label, "%s: P%d landing", p->label, (int)v + 1);
    line_between(w);
    for (s32 t = 0; t < 30; t++) step(s, kNone, kNone);
    Entity *e = active(w, v);
    if (!step_until_carry(s, e, SM_SCARRY_LAND, pad_hop_nair, v, 120)) {
        CHECK(false, "%s: no landing lag seen (%s)", label, split_class_name(split_class(w, e)));
        free(s);
        return;
    }
    SplitCarry a0;
    split_carry(w, e, &a0);
    line_wanting(w, v);
    step(s, kNone, kNone);
    Entity *now = active(w, v);
    SplitCarry a, b;
    split_carry(w, e, &a);
    split_carry(w, now, &b);
    printf("%s: %s %s, %d frames left; the swap at %d -> %s %s, %d frames\n", label, entity_game(w, e)->name, split_class_name(split_class(w, e)),
           (int)a0.frames, (int)a.frames, entity_game(w, now)->name, split_class_name(split_class(w, now)), (int)b.frames);
    CHECK(now != e, "%s: swapped in its landing lag", label);
    if (now != e) {
        CHECK(a.kind == SM_SCARRY_LAND, "%s: from landing lag", label);
        check_transfer(w, label, e, now);
        // the twin's lag runs out after exactly the frames carried
        s32 n = b.frames, bad = -1;
        for (s32 k = 1; k <= n; k++) {
            step(s, kNone, kNone);
            SplitCarry c;
            split_carry(w, now, &c);
            if (k < n && !(c.kind == SM_SCARRY_LAND && c.frames == n - k) && bad < 0) bad = k;
            if (k == n && c.kind == SM_SCARRY_LAND && bad < 0) bad = k;
        }
        CHECK(bad < 0, "%s: the twin's lag ends after exactly %d ticks (off at %d)", label, (int)n, (int)bad);
    }
    free(s);
}

// The floor rule: a body landing where the twin's stage has no floor stays locked (pending) through its lag, then
// swaps from its wait and the twin falls. Looks for such a spot near each edge of the victim's floor; false if none.
static bool carry_landing_no_floor(const Pair *p, s32 v)
{
    for (s32 dir = -1; dir <= 1; dir += 2) {
        Sim *s = split_sim(p);
        if (!s) return true;
        World *w = &s->world;
        char label[200];
        snprintf(label, sizeof label, "%s: P%d landing off the twin's floor", p->label, (int)v + 1);
        Entity *e = active(w, v);
        fix_line(w, split_side_of(w, e) == 0 ? 1e4F : -1e4F);   // (the victim stays; the other may swap)
        for (s32 t = 0; t < 30; t++) step(s, kNone, kNone);
        // walk toward the edge until the twin has no floor under it
        bool found = false;
        for (s32 t = 0; t < 600 && !found; t++) {
            SmPad q = stick((s8)(50 * dir), 0, 0);
            if (v == 0) step(s, q, kNone);
            else step(s, kNone, q);
            if (active(w, v) != e || e->situation != SM_GROUND) break;
            found = split_twin_floor(w, e, NULL) < 0;
        }
        for (s32 t = 0; t < 20 && found; t++) step(s, kNone, kNone);
        found = found && active(w, v) == e && e->situation == SM_GROUND && split_twin_floor(w, e, NULL) < 0;
        if (!found) {
            free(s);
            continue;
        }
        if (!step_until_carry(s, e, SM_SCARRY_LAND, pad_hop_nair, v, 120) || split_twin_floor(w, e, NULL) >= 0) {
            free(s);
            continue;
        }
        line_wanting(w, v);
        s32 locked = 0, t = 0;
        bool unpended = false;
        for (; t < 120 && active(w, v) == e; t++) {
            SplitCarry c;
            step(s, kNone, kNone);
            split_carry(w, e, &c);   // (swapped: the state it swapped from)
            if (active(w, v) != e) {
                CHECK(c.kind != SM_SCARRY_LAND, "%s: swapped in its lag without the twin's floor", label);
                break;
            }
            if (c.kind == SM_SCARRY_LAND) {
                locked++;
                unpended |= !w->split.pending[v];
            }
        }
        Entity *now = active(w, v);
        printf("%s: x %.2f, locked %d ticks in its lag, then swapped from %s -> %s %s\n", label, (double)anchor(w, v), (int)locked,
               split_class_name(split_class(w, e)), split_class_name(split_class(w, now)), now->situation == SM_GROUND ? "grounded" : "airborne");
        CHECK(locked > 0 && !unpended, "%s: locked and pending through the lag (%d ticks)", label, (int)locked);
        CHECK(now != e && now->situation == SM_AIR, "%s: then swapped, the twin falling", label);
        free(s);
        return true;
    }
    return false;
}

// Jump squat: the twin's squat with the frames left; it leaves the ground after exactly them.
static void carry_jumpsquat(const Pair *p, s32 v)
{
    Sim *s = split_sim(p);
    if (!s) return;
    World *w = &s->world;
    char label[200];
    snprintf(label, sizeof label, "%s: P%d jump squat", p->label, (int)v + 1);
    line_between(w);
    for (s32 t = 0; t < 30; t++) step(s, kNone, kNone);
    Entity *e = active(w, v);
    if (!step_until_carry(s, e, SM_SCARRY_JUMPSQUAT, pad_jump, v, 10)) {
        CHECK(false, "%s: no jump squat seen", label);
        free(s);
        return;
    }
    line_wanting(w, v);
    SmPad q = stick(0, 0, SM_PAD_X);
    if (v == 0) step(s, q, kNone);
    else step(s, kNone, q);
    Entity *now = active(w, v);
    SplitCarry a, b;
    split_carry(w, e, &a);
    split_carry(w, now, &b);
    printf("%s: %s %d frames left -> %s %s %d\n", label, entity_game(w, e)->name, (int)a.frames, entity_game(w, now)->name,
           split_class_name(split_class(w, now)), (int)b.frames);
    if (now == e && e->situation == SM_AIR) {
        printf("SKIP: %s: the squat ended before the swap\n", label);
        free(s);
        return;
    }
    CHECK(now != e && a.kind == SM_SCARRY_JUMPSQUAT, "%s: swapped in its squat", label);
    if (now == e) {
        free(s);
        return;
    }
    check_transfer(w, label, e, now);
    s32 n = b.frames, k = 0;
    for (; k < 30 && now->situation == SM_GROUND; k++) {
        if (v == 0) step(s, q, kNone);
        else step(s, kNone, q);
    }
    CHECK(k == n, "%s: the twin leaves the ground after exactly the %d frames left (%d)", label, (int)n, (int)k);
    free(s);
}

// Respawn invincibility: locked on the platform; the timer left once off it carries to the twin.
static void carry_respawn(const Pair *p, s32 v)
{
    Sim *s = split_sim(p);
    if (!s) return;
    World *w = &s->world;
    char label[200];
    snprintf(label, sizeof label, "%s: P%d respawn", p->label, (int)v + 1);
    line_between(w);
    for (s32 t = 0; t < 30; t++) step(s, kNone, kNone);
    Entity *e = active(w, v);
    for (s32 t = 0; t < 6; t++) step_v(s, v, stick(0, 0, t == 0 ? SM_PAD_X : 0));
    e->posture.pos.y = e->posture.pos_prev.y = -1e5F;   // (airborne, below every blast zone: a KO)
    line_wanting(w, v);
    const GameModule *g = entity_game(w, e);
    s32 reviving = 0, t = 0;
    bool swapped_reviving = false;
    for (; t < 2000 && active(w, v) == e; t++) {
        step(s, kNone, kNone);
        s32 side = split_side_now(w);
        GameId was = sim_view_ent(w, e);
        bool rv = g->reviving && g->reviving(w, e);   // (after the tick: the state it swapped from, if it did)
        sim_view_as(w, was);
        split_side_as(w, side);
        if (rv) {
            reviving++;
            if (active(w, v) != e) swapped_reviving = true;
        }
    }
    Entity *now = active(w, v);
    printf("%s: %d ticks reviving, swapped at %d from %s: intangible %d, invincible %d -> %s %d / %d\n", label, (int)reviving, (int)t,
           split_class_name(split_class(w, e)), (int)e->hit.body.intangible, (int)e->hit.body.invincible, entity_game(w, now)->name,
           (int)now->hit.body.intangible, (int)now->hit.body.invincible);
    CHECK(reviving > 0 && !swapped_reviving, "%s: locked while reviving (%d ticks)", label, (int)reviving);
    CHECK(now != e, "%s: swapped once off the platform", label);
    CHECK(e->hit.body.invincible + e->hit.body.intangible > 0, "%s: with its respawn invincibility left", label);
    if (now != e) check_transfer(w, label, e, now);
    s32 i0 = now->hit.body.invincible + now->hit.body.intangible;
    step(s, kNone, kNone);
    CHECK(now->hit.body.invincible + now->hit.body.intangible == i0 - 1 || i0 == 0, "%s: the twin's timer runs down", label);
    free(s);
}

// --- 4b. free pairings: any two fighters of any games on any two stages (research/crossgame.md §18.12) ----------------

// A fighter of a game (ManifestGame, canonical id) and a free match: np players, each a pair (the first is the starting body, on side A for
// even-numbered players and B for odd), the stage of side A (SmGame, its stage id) and side B's.
typedef struct Roster {
    s32 mgame;
    const char *id;
} Roster;
typedef struct Multi {
    const char *label;
    s32 np;
    Roster f[4][2];
    s32 sga, sa, sgb, sb;
} Multi;

// Each game's Final Destination-like stage (SSB64: Dream Land; Brawl: Battlefield), as the other tests use them.
static const struct { s32 sg, stage; } kStageOf[5] = { { SM_GAME_SSB64, 6 }, { SM_GAME_MELEE, 0 }, { SM_GAME_BRAWL, 1 }, { SM_GAME_SM4SH, 0 }, { SM_GAME_ULTIMATE, 0 } };

static const MatchAssets *multi_assets(const Multi *m, CharId ch[4][2])
{
    MatchKey k;
    memset(&k, 0, sizeof k);
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
    k.stage_game = m->sga, k.stage = m->sa, k.split_stage_game = m->sgb, k.split_stage = m->sb;
    if (!have(m->sga - 1) || !have(m->sgb - 1)) return NULL;
    s32 kind[4][2];
    for (s32 i = 0; i < m->np; i++)
        for (s32 j = 0; j < 2; j++) {
            if (!have(m->f[i][j].mgame) || !kind_of(m->f[i][j].mgame, m->f[i][j].id, &kind[i][j])) return NULL;
            const s32 g = fsession_sm_game(m->f[i][j].mgame);
            bool seen = false;
            for (s32 q = 0; q < k.nchars; q++) seen |= k.games[q] == g && k.kinds[q] == kind[i][j];
            if (!seen && k.nchars < MATCH_KEY_CHARS) k.games[k.nchars] = g, k.kinds[k.nchars++] = kind[i][j];
        }
    s_cache.clock += ASSET_CACHE_KEEP_TICKS + 1;   // (each test is done with the last one's assets: let the cache evict)
    AssetEntry *e = asset_cache_get(&s_cache, &k, true);
    if (!e) return NULL;
    for (s32 i = 0; i < m->np; i++)
        for (s32 j = 0; j < 2; j++) {
            const s32 c = sim_char_for(e->assets, (GameId)fsession_sm_game(m->f[i][j].mgame), kind[i][j]);
            if (c < 0) return NULL;
            ch[i][j] = (CharId)c;
        }
    return e->assets;
}

static Sim *multi_sim(const Multi *m)
{
    CharId ch[4][2];
    const MatchAssets *a = multi_assets(m, ch);
    if (!a) {
        printf("SKIP: %s: no data\n", m->label);
        return NULL;
    }
    Sim *s = malloc(sizeof *s);
    sim_init(s, a, 1234, 0);
    SplitPlayer pl[4];
    for (s32 i = 0; i < m->np; i++) {
        const u8 home = (u8)(i & 1);
        pl[i].port = i, pl[i].home = home;
        pl[i].chr[home] = ch[i][0], pl[i].chr[1 - home] = ch[i][1];
    }
    if (!split_start_players(s, pl, m->np, (SplitRule){ 0 })) {
        printf("FAIL: %s: split_start_players\n", m->label);
        s_fails++;
        free(s);
        return NULL;
    }
    sim_rules_enable(s, 4);
    return s;
}

// The setup: every player's two bodies, one on each side, one in play, each of the game its pick names; the match's sides are the ones the
// bodies carry; then the swap checks and random play.
static void multi_run(const Multi *m, s32 ticks, s32 min_swaps)
{
    Sim *s = multi_sim(m);
    if (!s) return;
    World *w = &s->world;
    for (s32 i = 0; i < m->np; i++) {
        s32 bodies = 0, live = 0, sides = 0;
        for (s32 q = 0; q < w->nentities; q++) {
            const Entity *e = &w->entities[q];
            if (e->fighter.port != i || (e->kind != SM_KIND_FIGHTER && e->kind != SM_KIND_DORMANT)) continue;
            bodies++, live += e->kind == SM_KIND_FIGHTER, sides |= 1 << e->side;
            const s32 pick = e->fighter.body == 0 ? 0 : 1;   // (the starting body is the first pick, its twin the second)
            CHECK((s32)e->game - 1 == m->f[i][pick].mgame, "%s: P%d's body %d is the %s pick's game (%d)", m->label, i + 1, (int)e->fighter.body, pick ? "second" : "first", (int)e->game);
            CHECK(e->side == (u8)((i & 1) ^ (e->fighter.body & 1)), "%s: P%d's body %d is on side %d", m->label, i + 1, (int)e->fighter.body, (int)e->side);
        }
        CHECK(bodies == 2 && live == 1 && sides == 3, "%s: P%d has two bodies, one on each side, one in play (%d, %d, %#x)", m->label, i + 1, (int)bodies, (int)live, (unsigned)sides);
    }
    s_rng = 0x1234567u ^ (u32)(m->np * 31 + m->sga * 7 + m->sgb);
    random_core(s, m->label, m->np, ticks, min_swaps);
}

// --- 5. through the frontend session ---------------------------------------------------------------------------

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

static s32 content_stage(s32 mgame, s32 gkind)
{
    for (s32 i = 0; i < s_content.nstages; i++)
        if (s_content.stages[i].game == mgame && s_content.stages[i].gkind == gkind && s_content.stages[i].ok) return i;
    return -1;
}

// A split match through the frontend session from a descriptor, 1500 ticks of random play, every tick's rollback compared.
static void session_run(const char *label, const MatchDesc *d, s32 nplayers, u32 want_member, u32 want_homeb)
{
    static FSession run, tmp;
    FSessionAssets fa = { get_assets, &s_cache };
    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;
    fsession_init(&run, &s_content, fa, 99);
    fsession_init(&tmp, &s_content, fa, 99);
    fsession_start_loading(&run, d);
    fsession_start_loading(&tmp, d);
    size_t n = fsession_state_size();
    u8 *ring[RB_K + 1], *a = malloc(n), *b = malloc(n);
    for (s32 i = 0; i <= RB_K; i++) ring[i] = malloc(n);
    static PadFrame in[3000][SESSION_MAX_PLAYERS];
    s_rng = 0xC0FFEEu;
    s32 bad = 0, compared = 0, match_t = -1;
    for (s32 t = 0; t < 1500; t++) {
        fsession_save(&run, ring[t % (RB_K + 1)]);
        memset(in[t], 0, sizeof in[t]);
        if (run.st.phase == SESSION_MATCH) {
            if (match_t < 0) match_t = t;
            for (s32 k = 0; k < nplayers; k++) {
                SmPad q = play(&run.sim.world, k, (u32)(t - match_t));
                memcpy(&in[t][k], &q, sizeof q);
            }
        }
        MatchKey key;
        if (fsession_pending_key(&run, &key)) asset_cache_get(&s_cache, &key, true);
        fsession_step(&run, in[t]);
        s32 u0 = t + 1 - RB_K;
        if (u0 < 0 || match_t < 0) continue;
        fsession_load(&tmp, ring[u0 % (RB_K + 1)]);
        for (s32 u = u0; u <= t; u++) fsession_step(&tmp, in[u]);
        fsession_save(&run, a);
        fsession_save(&tmp, b);
        compared++;
        if ((memcmp(a, b, n) || sim_checksum(&run.sim) != sim_checksum(&tmp.sim)) && bad++ < 3)
            printf("FAIL: %s (session): resim %d..%d differs\n", label, (int)u0, (int)t);
    }
    const World *w = &run.sim.world;
    u32 swaps = 0;
    for (s32 k = 0; k < SM_SPLIT_PORTS; k++) swaps += w->split.swaps[k];
    printf("%s (session): match from %d, split %d, line %.2f, %u swaps, %d resims compared\n", label, (int)match_t, (int)w->split.on,
           (double)w->split.line, (unsigned)swaps, (int)compared);
    CHECK(match_t >= 0 && w->split.on, "%s (session): the descriptor's split match started", label);
    CHECK(run.sim.assets && run.sim.split_assets[1], "%s (session): the assets have side B", label);
    CHECK(!bad, "%s (session): rollback identity", label);
    if (want_member) {
        CHECK(w->split.member == want_member && w->split.homeb == want_homeb, "%s (session): members %#x (want %#x), home sides %#x (want %#x)", label,
              (unsigned)w->split.member, (unsigned)want_member, (unsigned)w->split.homeb, (unsigned)want_homeb);
        for (s32 k = 0; k < nplayers; k++) {   // every player: two bodies, one of each game, one in play
            s32 bodies = 0, live = 0, games = 0;
            for (s32 i = 0; i < w->nentities; i++) {
                const Entity *e = &w->entities[i];
                if (e->fighter.port != k || (e->kind != SM_KIND_FIGHTER && e->kind != SM_KIND_DORMANT)) continue;
                bodies++, live += e->kind == SM_KIND_FIGHTER, games |= 1 << split_side_of(w, e);
            }
            CHECK(bodies == 2 && live == 1 && games == 3, "%s (session): P%d has two bodies, one on each side, one in play (%d, %d, %#x)", label, (int)k + 1,
                  (int)bodies, (int)live, (unsigned)games);
        }
        // The HUD's art source (hud.c hud_players: the portrait, stock icons and emblem of the panel) and the bodies' costumes
        // (models.c body_costume): each body's pick of its player's pair is its own fighter, whichever body leads (a player
        // starting on side B leads with its second pick; the body index once chose it, so the second player's panel showed its
        // first pick's stock icons over its second fighter)
        for (s32 i = 0; i < w->nentities; i++) {
            const Entity *e = &w->entities[i];
            const s32 port = e->fighter.port;
            if (!fsession_body_entity(e) || e->kind == SM_KIND_NONE || port >= nplayers || d->rot[port].n != 2) continue;
            const s32 j = fsession_split_pick(d, w, e);
            const CharData *c = world_char(w, e->fighter.chr);
            const bool home_b = (w->split.homeb >> port) & 1u;
            CHECK(j >= 0 && c && d->rot[port].game[j] == (s32)e->game - 1 && d->rot[port].kind[j] == c->kind,
                  "%s (session): P%d body %d (side %d) shows pick %d of its pair, its own fighter (game %d kind %d, the pick's %d %d)", label,
                  (int)port + 1, (int)e->fighter.body, (int)split_side_of(w, e), (int)j, (int)e->game - 1, c ? (int)c->kind : -1,
                  j >= 0 ? (int)d->rot[port].game[j] : -1, j >= 0 ? (int)d->rot[port].kind[j] : -1);
            if (e->fighter.body == 0)
                CHECK(j == (home_b ? 1 : 0), "%s (session): P%d's leading body is its %s pick", label, (int)port + 1, home_b ? "second" : "first");
        }
    }
    for (s32 i = 0; i <= RB_K; i++) free(ring[i]);
    free(a);
    free(b);
}

static void session_split(const Pair *p)
{
    s32 ka, kb;
    s32 sa = content_stage(p->sga - 1, p->sa), sb = content_stage(p->sgb - 1, p->sb);
    if (!have(p->ga) || !have(p->gb) || sa < 0 || sb < 0 || !kind_of(p->ga, p->fa, &ka) || !kind_of(p->gb, p->fb, &kb)) {
        printf("SKIP: %s (session): no data\n", p->label);
        return;
    }
    MatchDesc d;
    memset(&d, 0, sizeof d);
    d.seed = 99;
    d.stage_game = (u8)(p->sga - 1);
    d.stage = (s16)sa;
    d.split = 1;
    d.split_stage_game = (u8)(p->sgb - 1);
    d.split_stage = (s16)sb;
    d.slot[0] = (MatchSlot){ 1, (u8)p->ga, -1, (s16)ka, 0, 0 };
    d.slot[1] = (MatchSlot){ 1, (u8)p->gb, -1, (s16)kb, 0, 0 };
    session_run(p->label, &d, 2, 0, 0);
}

// Half n Half's descriptor (ui/css.c "Half n Half"): four players each with a pair of their own, one fighter of each of the two games (64 and Melee):
// the slot is the first picked, MatchDesc.rot the pair. P2 and P4 pick the Melee fighter first, so they start on side B.
static void session_pairs(void)
{
    static const struct { const char *f0, *f1; bool melee_first; } pr[4] = { { "mario", "fox", false }, { "link", "kirby", true }, { "ness", "falco", false }, { "marth", "yoshi", true } };
    const s32 sa = content_stage(MGAME_SSB64, 6), sb = content_stage(MGAME_MELEE, 0);
    if (!have(MGAME_SSB64) || !have(MGAME_MELEE) || sa < 0 || sb < 0) {
        printf("SKIP: half n half pairs (session): no data\n");
        return;
    }
    MatchDesc d;
    memset(&d, 0, sizeof d);
    d.seed = 99;
    d.stage_game = MGAME_SSB64, d.stage = (s16)sa;
    d.split = 1, d.split_stage_game = MGAME_MELEE, d.split_stage = (s16)sb;
    u32 homeb = 0;
    for (s32 i = 0; i < 4; i++) {
        s32 k64 = -1, kme = -1;
        const char *n64 = pr[i].melee_first ? pr[i].f1 : pr[i].f0, *nme = pr[i].melee_first ? pr[i].f0 : pr[i].f1;
        if (!kind_of(MGAME_SSB64, n64, &k64) || !kind_of(MGAME_MELEE, nme, &kme)) {
            printf("SKIP: half n half pairs (session): no %s / %s\n", n64, nme);
            return;
        }
        const s32 g0 = pr[i].melee_first ? MGAME_MELEE : MGAME_SSB64, g1 = pr[i].melee_first ? MGAME_SSB64 : MGAME_MELEE;
        const s32 k0 = pr[i].melee_first ? kme : k64, k1 = pr[i].melee_first ? k64 : kme;
        d.slot[i] = (MatchSlot){ 1, (u8)g0, -1, (s16)k0, 0, 0 };
        d.rot[i].n = 2;
        d.rot[i].game[0] = (u8)g0, d.rot[i].kind[0] = (s16)k0, d.rot[i].game[1] = (u8)g1, d.rot[i].kind[1] = (s16)k1;
        d.rot[i].costume[0] = 0, d.rot[i].costume[1] = 0;
        homeb |= pr[i].melee_first ? 1u << i : 0u;   // (side A is the first player's first fighter's game: 64)
    }
    session_run("Half n Half: four players with pairs, 64 Dream Land | Melee FD", &d, 4, 0xF, homeb);
}

// The same through the frontend session from a descriptor: every player a pair (slot and MatchDesc.rot), any games, the session's rollback compared.
static void session_multi(const Multi *m)
{
    const s32 sa = content_stage(m->sga - 1, m->sa), sb = content_stage(m->sgb - 1, m->sb);
    MatchDesc d;
    memset(&d, 0, sizeof d);
    d.seed = 99;
    if (sa < 0 || sb < 0) {
        printf("SKIP: %s (session): no stage data\n", m->label);
        return;
    }
    d.stage_game = (u8)(m->sga - 1), d.stage = (s16)sa;
    d.split = 1, d.split_stage_game = (u8)(m->sgb - 1), d.split_stage = (s16)sb;
    u32 homeb = 0;
    for (s32 i = 0; i < m->np; i++) {
        s32 k[2];
        for (s32 j = 0; j < 2; j++)
            if (!have(m->f[i][j].mgame) || !kind_of(m->f[i][j].mgame, m->f[i][j].id, &k[j])) {
                printf("SKIP: %s (session): no %s\n", m->label, m->f[i][j].id);
                return;
            }
        d.slot[i] = (MatchSlot){ 1, (u8)m->f[i][0].mgame, -1, (s16)k[0], 0, 0 };
        d.rot[i].n = 2;
        for (s32 j = 0; j < 2; j++) d.rot[i].game[j] = (u8)m->f[i][j].mgame, d.rot[i].kind[j] = (s16)k[j], d.rot[i].costume[j] = 0;
        homeb |= (i & 1) ? 1u << i : 0u;
    }
    session_run(m->label, &d, m->np, (1u << m->np) - 1u, homeb);
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    for (int i = 1; i < argc; i++) gamedata_arg(&paths, argc, argv, &i);
    test_line_math();
    u32 games = gamedata_open(&paths, GAMEDATA_ALL_GAMES);
    if (!games) {
        printf("SKIP: no game data (the line's math only)\n");
        return s_fails != 0;
    }
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) {
        printf("FAIL: manifest: %s\n", err);
        return 1;
    }
    if (session_content_load(&s_content, &s_manifest, games, err, sizeof err)) {
        printf("FAIL: content: %s\n", err);
        return 1;
    }
    asset_cache_init(&s_cache, true);
    // (stage ids: SSB64 ground kind 6 Dream Land; Melee 0 Final Destination, 1 Battlefield; Brawl 1 Battlefield;
    // Smash 4 0 Final Destination; Ultimate 0 Final Destination)
    const Pair p64 = { "64 Mario @ Dream Land | Melee Fox @ FD", MGAME_SSB64, "mario", SM_GAME_SSB64, 6, MGAME_MELEE, "fox", SM_GAME_MELEE, 0 };
    const Pair pfa = { "Melee Falcon @ FD | ULT Mario @ FD", MGAME_MELEE, "captain_falcon", SM_GAME_MELEE, 0, MGAME_ULTIMATE, "mario",
                       SM_GAME_ULTIMATE, 0 };
    const Pair pbs = { "Brawl Mario @ BF | Smash 4 Fox @ FD", MGAME_BRAWL, "mario", SM_GAME_BRAWL, 1, MGAME_SM4SH, "fox", SM_GAME_SM4SH, 0 };
    const Pair pu6 = { "ULT Fox @ FD | 64 Pikachu @ Melee BF", MGAME_ULTIMATE, "fox", SM_GAME_ULTIMATE, 0, MGAME_SSB64, "pikachu", SM_GAME_MELEE, 1 };
    test_assets(&p64);
    test_assets(&pfa);
    test_line_match(&p64);
    test_swaps(&p64);
    test_swaps(&pbs);
    falcon_locks(&pfa, true);
    falcon_locks(&pfa, false);
    if (have(MGAME_MELEE) && have(MGAME_ULTIMATE)) CHECK(s_hitlag_locked > 0, "hitlag: a body in hitlag that wanted to swap stayed (%d ticks)", (int)s_hitlag_locked);
    // the carried states, each game both ways: SSB64 <-> Melee, Brawl <-> Smash 4, Melee <-> Ultimate
    {
        // (Brawl on Smash 4's FD: Battlefield's floor isn't within the swap's reach of FD's, so every lag state there
        // stays locked: the floor rule, tested below; the transfers need a floor on both sides)
        const Pair pbf = { "Brawl Mario @ Smash 4 FD | Smash 4 Fox @ FD", MGAME_BRAWL, "mario", SM_GAME_SM4SH, 0, MGAME_SM4SH, "fox",
                           SM_GAME_SM4SH, 0 };
        const Pair *const ps[3] = { &p64, &pbf, &pfa };
        bool no_floor_seen = false;
        for (s32 i = 0; i < 3; i++) {
            for (s32 v = 0; v < 2; v++) {
                carry_hitstun(ps[i], v, true);
                carry_hitstun(ps[i], v, false);
                carry_landing(ps[i], v);
                carry_jumpsquat(ps[i], v);
                carry_respawn(ps[i], v);
                no_floor_seen |= carry_landing_no_floor(ps[i], v);
            }
        }
        no_floor_seen |= carry_landing_no_floor(&pbs, 0);
        if (have(MGAME_SSB64) && have(MGAME_MELEE)) CHECK(no_floor_seen, "the floor rule: a landing off the twin's floor was found and tested");
    }
    (void)s_victim, (void)s_what;
    // every pair of games on its own stages (any two games, the same one too, the same stage twice on the diagonal): the swap's
    // hysteresis and its transfer on the ground and in the air
    {
        static const char *const kName[5] = { "64", "Melee", "Brawl", "Smash 4", "Ultimate" };
        static char labels[5][5][64];
        static const s32 kGame[5] = { MGAME_SSB64, MGAME_MELEE, MGAME_BRAWL, MGAME_SM4SH, MGAME_ULTIMATE };
        for (s32 i = 0; i < 5; i++)
            for (s32 j = i; j < 5; j++) {
                snprintf(labels[i][j], sizeof labels[i][j], "%s Mario | %s Fox%s", kName[i], kName[j], i == j ? " (one stage twice)" : "");
                const Pair px = { labels[i][j], kGame[i], "mario", kStageOf[i].sg, kStageOf[i].stage, kGame[j], "fox", kStageOf[j].sg, kStageOf[j].stage };
                test_swaps(&px);
            }
        // the same fighter twice, one player; two stages of one game
        const Pair same = { "Melee Fox | Melee Fox (FD twice)", MGAME_MELEE, "fox", SM_GAME_MELEE, 0, MGAME_MELEE, "fox", SM_GAME_MELEE, 0 };
        test_swaps(&same);
        const Pair two = { "Ultimate Mario | Ultimate Mario (FD twice)", MGAME_ULTIMATE, "mario", SM_GAME_ULTIMATE, 0, MGAME_ULTIMATE, "mario", SM_GAME_ULTIMATE, 0 };
        test_swaps(&two);
        // the carried states between two bodies of one game (the swap's timers, hitstun, lag)
        for (s32 i = 0; i < 5; i++) {
            const Pair px = { labels[i][i], kGame[i], "mario", kStageOf[i].sg, kStageOf[i].stage, kGame[i], "fox", kStageOf[i].sg, kStageOf[i].stage };
            for (s32 v = 0; v < 2; v++) {
                if (kGame[i] != MGAME_SSB64 && kGame[i] != MGAME_BRAWL) carry_hitstun(&px, v, false);   // (the jab's setup is tuned to the other games' reach: two 64 or Brawl bodies stand out of it; their hits across the sides are counted in the random play)
                if (kGame[i] != MGAME_ULTIMATE) carry_landing(&px, v);   // (Ultimate's carry is a motion's frames: Mario -> Fox ends a frame early, 18.12)
                carry_jumpsquat(&px, v);
                carry_respawn(&px, v);
            }
        }
    }
    random_play(&p64, 3000);
    random_play(&pfa, 3000);
    random_play(&pbs, 2000);
    random_play(&pu6, 2000);
    // one game on both sides (the pairs of one game cross the boundary), the same stage twice
    {
        static const char *const kName[5] = { "64", "Melee", "Brawl", "Smash 4", "Ultimate" };
        static const s32 kGame[5] = { MGAME_SSB64, MGAME_MELEE, MGAME_BRAWL, MGAME_SM4SH, MGAME_ULTIMATE };
        static char labels[5][64];
        for (s32 i = 0; i < 5; i++) {
            snprintf(labels[i], sizeof labels[i], "%s Mario | %s Fox, one stage twice", kName[i], kName[i]);
            const Pair px = { labels[i], kGame[i], "mario", kStageOf[i].sg, kStageOf[i].stage, kGame[i], "fox", kStageOf[i].sg, kStageOf[i].stage };
            random_play(&px, 3000);
        }
    }
    // free pairings: the same fighter twice; players of different games; three and more games on a stage; stages of one game
    {
        const Multi same = { "Melee Fox | Fox, two players, FD twice", 2, { { { MGAME_MELEE, "fox" }, { MGAME_MELEE, "fox" } }, { { MGAME_MELEE, "fox" }, { MGAME_MELEE, "fox" } } },
                             SM_GAME_MELEE, 0, SM_GAME_MELEE, 0 };
        multi_run(&same, 3000, 4);
        const Multi three = { "P1 64 | Melee, P2 Brawl | Smash 4 (Ultimate FD | Brawl BF)", 2,
                              { { { MGAME_SSB64, "mario" }, { MGAME_MELEE, "fox" } }, { { MGAME_BRAWL, "mario" }, { MGAME_SM4SH, "fox" } } },
                              SM_GAME_ULTIMATE, 0, SM_GAME_BRAWL, 1 };
        multi_run(&three, 3000, 4);
        const Multi five = { "four players over five games (Melee FD | 64 Dream Land)", 4,
                             { { { MGAME_SSB64, "mario" }, { MGAME_MELEE, "fox" } }, { { MGAME_BRAWL, "mario" }, { MGAME_SM4SH, "fox" } },
                               { { MGAME_ULTIMATE, "mario" }, { MGAME_SSB64, "fox" } }, { { MGAME_MELEE, "marth" }, { MGAME_BRAWL, "fox" } } },
                             SM_GAME_MELEE, 0, SM_GAME_SSB64, 6 };
        multi_run(&five, 3000, 6);
        const Multi one = { "one game, four players (Ultimate), FD | Battlefield", 4,
                            { { { MGAME_ULTIMATE, "mario" }, { MGAME_ULTIMATE, "fox" } }, { { MGAME_ULTIMATE, "fox" }, { MGAME_ULTIMATE, "mario" } },
                              { { MGAME_ULTIMATE, "mario" }, { MGAME_ULTIMATE, "mario" } }, { { MGAME_ULTIMATE, "fox" }, { MGAME_ULTIMATE, "fox" } } },
                            SM_GAME_ULTIMATE, 0, SM_GAME_ULTIMATE, 1 };
        multi_run(&one, 2500, 6);
        session_multi(&five);
        session_multi(&one);
    }
    session_split(&p64);
    session_pairs();
    printf("carried in the swaps watched: idle %d, landing lag %d, jump squat %d, hitstun %d (and %d plain)\n", (int)s_carried[SM_SCARRY_IDLE],
           (int)s_carried[SM_SCARRY_LAND], (int)s_carried[SM_SCARRY_JUMPSQUAT], (int)s_carried[SM_SCARRY_DAMAGE], (int)s_carried[SM_SCARRY_NONE]);
    printf(s_fails ? "FAIL (%d)\n" : "ok\n", s_fails);
    asset_cache_free(&s_cache);
    gamedata_close();
    return s_fails != 0;
}
