// frontend_hybrid — hybrid fighters (research/crossgame.md §19, sm_hybrid.h, melee_hybrid.c):
//
//   frontend_hybrid [--iso melee.iso] [--trace]
//
// The example definition (data/hybrids/melee_frankenstein.toml: base Luigi; down smash Peach; jumps, the air and back
// air Jigglypuff; forward air Captain Falcon; wait and air dodge Luigi) against a Melee Fox on Final Destination:
// 1. the definition: parsed, its bodies and owners; refusals (a cross-referenced group, pummel, a bad fighter);
// 2. each move is its owner's, entered by that body from its first frame: the down smash Peach's, the forward air
//    Falcon's (and its landing lag Falcon's, against a plain Falcon's), the back air Jigglypuff's, the jumps
//    Jigglypuff's (her count, her heights against a plain Jigglypuff's), standing Luigi's, an unassigned move the
//    base's; the wavedash Luigi's (its slide against a plain Luigi's, and unlike a plain Jigglypuff's);
// 3. every swap's transfer (position, facing, percent, shield, timers, the KO credit, the jump count's rule) and the
//    follow-ups staying with the move's body; no swap while held (Fox's grab and throw) or holding (Luigi's grab);
// 4. hits register once across a swap: Falcon's forward air on Fox once; with `damage` mapped, a hit taken swaps
//    after its hitlag with the hitstun carried and the attack's records carried (no second hit);
// 5. random play: rollback (restore and resimulate) byte-identical, dormant bodies untouched; the frontend session
//    with the descriptor's hybrid; the session checksum changes when the definition file changes.
// SKIPs without Melee's data.
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fsession.h"
#include "gamedata.h"
#include "hybriddef.h"
#include "melee_game.h"
#include "melee_hybrid.h"
#include "melee_specials.h"
#include "sm_player.h"

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static int s_fails;
static bool s_trace;
static HybridDef s_def;

#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); s_fails++; } } while (0)

static const SmPad kNone;
static SmPad pad(s8 x, s8 y, u16 buttons) { SmPad p = { x, y, 0, 0, 0, 0, buttons }; return p; }

// The assets for these Melee fighters on Final Destination.
static const MatchAssets *assets_for(const s32 *kinds, s32 n)
{
    MatchKey k;
    memset(&k, 0, sizeof k);
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
    k.stage_game = SM_GAME_MELEE, k.stage = 0;
    for (s32 i = 0; i < n; i++) k.games[k.nchars] = SM_GAME_MELEE, k.kinds[k.nchars++] = kinds[i];
    AssetEntry *e = asset_cache_get(&s_cache, &k, true);
    return e ? e->assets : NULL;
}

// A match: P1 the hybrid `def` (or, def NULL, the plain fighter kind p1), P2 a Melee Fox; both standing after 60 ticks.
static Sim *match(const HybridDef *def, s32 p1, f32 x1, f32 x2)
{
    s32 kinds[SM_HYBRID_BODIES + 1], n = 0;
    if (def)
        for (s32 i = 0; i < def->nbodies; i++) kinds[n++] = def->kind[i];
    else kinds[n++] = p1;
    kinds[n++] = MELEE_FT_FOX;
    const MatchAssets *a = assets_for(kinds, n);
    if (!a) return NULL;
    Sim *s = malloc(sizeof *s);
    sim_init(s, a, 4321, 0);
    SimSlot slots[2] = { { (CharId)sim_char_for(a, SM_GAME_MELEE, def ? def->kind[0] : p1), 0 },
                         { (CharId)sim_char_for(a, SM_GAME_MELEE, MELEE_FT_FOX), 1 } };
    if (!sim_start_match(s, slots, 2)) {
        free(s);
        return NULL;
    }
    char err[200];
    if (def && !hybrid_start(s, 0, def, err, sizeof err)) {
        printf("FAIL: hybrid_start: %s\n", err);
        s_fails++;
        free(s);
        return NULL;
    }
    sim_rules_enable(s, 4);
    World *w = &s->world;
    player_active(w, 0)->posture.pos.x = x1;
    player_active(w, 1)->posture.pos.x = x2;
    for (s32 t = 0; t < 60; t++) {
        SmPad p[2] = { kNone, kNone };
        sim_step_pads(s, p, 2);
    }
    return s;
}

static Entity *p1(World *w) { return player_active(w, 0); }
static s32 kind(const World *w, const Entity *e) { return world_char(w, e->fighter.chr)->kind; }
static const char *kname(const World *w, const Entity *e) { return world_char(w, e->fighter.chr)->name; }
static s32 body_kind(const World *w, s32 port, s32 body) { const Entity *b = player_body_c(w, port, body); return b ? kind(w, b) : -1; }

// A step: both pads, and (with --trace) P1's body and state each tick.
static void step(Sim *s, SmPad a, SmPad b)
{
    SmPad p[2] = { a, b };
    sim_step_pads(s, p, 2);
    if (s_trace) {
        World *w = &s->world;
        const Entity *e = p1(w);
        const StateDef *d = entity_state(w, e);
        printf("  t%u %-8s %-18s f%-3u x %8.3f y %8.3f %s j%d vx %.3f\n", (unsigned)w->tick, kname(w, e), d ? d->name : "?", (unsigned)e->sm.frame,
               (double)e->posture.pos.x, (double)e->posture.pos.y, e->situation == SM_GROUND ? "G" : "A", (int)e->fighter.jumps_used,
               (double)(e->posture.pos.x - e->posture.pos_prev.x));
    }
}
static void idle(Sim *s, s32 n)
{
    for (s32 t = 0; t < n; t++) step(s, kNone, kNone);
}

// --- 1. the definition --------------------------------------------------------------------------------------------

static void test_definition(void)
{
    const HybridDef *d = &s_def;
    printf("definition: %s, %d fighters:", d->name, (int)d->nbodies);
    for (s32 i = 0; i < d->nbodies; i++) printf(" %d", (int)d->kind[i]);
    printf(", hash %08x\n", (unsigned)d->hash);
    CHECK(d->on && d->nbodies == 4 && d->kind[0] == MELEE_FT_LUIGI, "definition: base Luigi and three donors");
    s32 pe = -1, pu = -1, ca = -1;
    for (s32 i = 0; i < d->nbodies; i++) {
        if (d->kind[i] == MELEE_FT_PEACH) pe = i;
        if (d->kind[i] == MELEE_FT_PURIN) pu = i;
        if (d->kind[i] == MELEE_FT_CAPTAIN) ca = i;
    }
    CHECK(pe > 0 && pu > 0 && ca > 0, "definition: Peach, Jigglypuff and Falcon are donors");
    CHECK(d->owner[SM_HYG_DSMASH] == pe && d->owner[SM_HYG_JUMP] == pu && d->owner[SM_HYG_AIR] == pu && d->owner[SM_HYG_BAIR] == pu &&
              d->owner[SM_HYG_FAIR] == ca && d->owner[SM_HYG_WAIT] == 0 && d->owner[SM_HYG_AIRDODGE] == 0,
          "definition: the groups' owners");
    CHECK(d->owner[SM_HYG_JAB] == SM_HY_BASE && d->owner[SM_HYG_DAMAGE] == SM_HY_BASE, "definition: the rest unmapped");
    char err[200];
    HybridDef x;
    static const char *const bad[] = {
        "game = \"melee\"\nbase = \"luigi\"\n[groups]\npummel = \"peach\"\n",
        "game = \"melee\"\nbase = \"luigi\"\n[groups]\nnosuch = \"peach\"\n",
        "game = \"melee\"\nbase = \"luigi\"\n[groups]\nfair = \"nobody\"\n",
        "base = \"luigi\"\n",
        "game = \"melee\"\nbase = \"luigi\"\n[groups]\nfair = \"fox\"\nbair = \"falco\"\nuair = \"marth\"\ndair = \"sheik\"\n",
        "game = \"melee\"\nbase = \"luigi\"\n[states]\nNoSuchState = \"peach\"\n",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        int rc = hybrid_def_parse(&x, "bad", bad[i], strlen(bad[i]), &s_content, err, sizeof err);
        CHECK(rc != 0 && !x.on, "definition: refused (%zu)", i);
        printf("  refused: %s\n", err);
    }
    const char *raw = "game = \"melee\"\nbase = \"luigi\"\n[states]\nAttackS4Hi = \"peach\"\n58 = \"peach\"\n";
    CHECK(!hybrid_def_parse(&x, "raw", raw, strlen(raw), &s_content, err, sizeof err) && x.nraw == 2 && x.raw[0].state == MS_ATTACKS4HI &&
              x.raw[1].state == MS_ATTACKS4HI && x.raw[0].body == 1,
          "definition: raw states by name and number (%s)", err);
}

// --- helpers: state-driven scripts --------------------------------------------------------------------------------

static s32 state(const World *w) { return player_active_c(w, 0)->sm.id; }
static s32 max_jumps(World *w, Entity *e) { return (s32)ATTR(w, e, max_jumps); }

// Every swap watched (the tick after it): the new body against the one it replaced (dormant now, as it was at the
// handover): the same place, percent, shield, timers, credit; the jump count's rule. Counts per group entered.
static const Entity *s_prev_active;
static s32 s_swaps_seen, s_bad_transfer;
static void watch(World *w)
{
    const Entity *e = player_active_c(w, 0);
    if (!w->hybrid.on || !e) return;
    if (s_prev_active && e != s_prev_active && s_prev_active->kind == SM_KIND_DORMANT) {
        const Entity *o = s_prev_active;
        const MeleeExt *xo = melee_cext(o), *xn = melee_cext(e);
        const HybridPlayer *h = hybrid_player(w, 0);
        s_swaps_seen++;
        bool ok = true;
        // (the old body as it stood at the handover: its pos_prev is the tick's start, the new one's too)
        ok &= o->posture.pos_prev.x == e->posture.pos_prev.x && o->posture.pos_prev.y == e->posture.pos_prev.y;
        ok &= o->fighter.percent == e->fighter.percent;
        ok &= fabsf(o->hit.shield.health - e->hit.shield.health) < 0.2F;   // (a tick's regeneration after the handover)
        ok &= xo->h.source == xn->h.source;
        ok &= e->hit.body.invincible >= o->hit.body.invincible - 1 && e->hit.body.intangible >= o->hit.body.intangible - 1;
        s32 mx = max_jumps(w, (Entity *)e);
        ok &= e->fighter.jumps_used <= mx || e->situation != SM_AIR;
        ok &= h->given <= mx;
        if (!ok && s_bad_transfer++ < 5)
            printf("FAIL: transfer at tick %u: %s -> %s: pos_prev %.3f,%.3f / %.3f,%.3f percent %.2f / %.2f shield %.2f / %.2f source %d / %d\n",
                   (unsigned)w->tick, kname(w, o), kname(w, e), (double)o->posture.pos_prev.x, (double)o->posture.pos_prev.y,
                   (double)e->posture.pos_prev.x, (double)e->posture.pos_prev.y, (double)o->fighter.percent, (double)e->fighter.percent,
                   (double)o->hit.shield.health, (double)e->hit.shield.health, (int)xo->h.source, (int)xn->h.source);
    }
    s_prev_active = e;
}

static void stepw(Sim *s, SmPad a, SmPad b)
{
    step(s, a, b);
    watch(&s->world);
}

// Steps neutral while P1 is in `msid` (at most max): how many.
static s32 hold_in(Sim *s, s32 msid, s32 max)
{
    s32 n = 0;
    while (n < max && state(&s->world) == msid) stepw(s, kNone, kNone), n++;
    return n;
}

// Neutral until P1 stands (Wait) again, at most max.
static void to_wait(Sim *s, s32 max)
{
    for (s32 t = 0; t < max && state(&s->world) != MS_WAIT; t++) stepw(s, kNone, kNone);
}

// A full hop held: the apex above the floor.
static f32 full_hop_apex(Sim *s)
{
    World *w = &s->world;
    f32 y0 = p1(w)->posture.pos.y, top = y0;
    for (s32 t = 0; t < 120; t++) {
        stepw(s, pad(0, 0, t < 30 ? SM_PAD_X : 0), kNone);
        if (p1(w)->posture.pos.y > top) top = p1(w)->posture.pos.y;
        if (t > 10 && p1(w)->situation == SM_GROUND) break;
    }
    return top - y0;
}

// From standing: jump, air dodge down and forward on the first airborne tick, then let it slide out. The x distance
// from the air dodge's start until the fighter stands still.
static f32 wavedash(Sim *s, s32 *body_kind_dodge, s32 *body_kind_land)
{
    World *w = &s->world;
    stepw(s, pad(0, 0, SM_PAD_X), kNone);
    for (s32 t = 0; t < 20 && p1(w)->situation == SM_GROUND; t++) stepw(s, kNone, kNone);
    f32 x0 = p1(w)->posture.pos.x;
    SmPad dodge = pad(90, -90, SM_PAD_L);
    dodge.l = 255;
    stepw(s, dodge, kNone);
    // (a dodge this low lands on its first tick: its landing then)
    if (body_kind_dodge) *body_kind_dodge = state(w) == MS_ESCAPEAIR || state(w) == MS_LANDINGFALLSPECIAL ? kind(w, p1(w)) : -1;
    s32 land = -1;
    for (s32 t = 0; t < 120; t++) {
        stepw(s, kNone, kNone);
        if (land < 0 && state(w) == MS_LANDINGFALLSPECIAL) land = kind(w, p1(w));
        const Entity *e = p1(w);
        if (t > 4 && e->situation == SM_GROUND && e->posture.pos.x == e->posture.pos_prev.x && state(w) == MS_WAIT) break;
    }
    if (body_kind_land) *body_kind_land = land;
    return p1(w)->posture.pos.x - x0;
}

// --- 2. each move is its owner's ----------------------------------------------------------------------------------

static void test_moves(void)
{
    Sim *s = match(&s_def, 0, -20.0F, 40.0F);
    if (!s) return;
    World *w = &s->world;
    s_prev_active = p1(w);
    CHECK(kind(w, p1(w)) == MELEE_FT_LUIGI && state(w) == MS_WAIT, "wait: standing is Luigi's (%s %d)", kname(w, p1(w)), (int)state(w));
    CHECK(w->players[0].n == 4 && body_kind(w, 0, 1) >= 0, "the player has four bodies");
    // down smash: Peach's, from its first frame, back to Luigi when it ends
    stepw(s, pad(0, -127, SM_PAD_A), kNone);
    CHECK(kind(w, p1(w)) == MELEE_FT_PEACH && state(w) == MS_ATTACKLW4 && p1(w)->sm.frame == 0,
          "dsmash: Peach enters it from its first frame (%s %d f%u)", kname(w, p1(w)), (int)state(w), (unsigned)p1(w)->sm.frame);
    s32 n_hy = 1 + hold_in(s, MS_ATTACKLW4, 200);
    CHECK(kind(w, p1(w)) == MELEE_FT_LUIGI && state(w) == MS_WAIT, "dsmash: its end hands back to Luigi's wait (%s %d)", kname(w, p1(w)), (int)state(w));
    // unassigned: the base's (a jab, a forward tilt)
    idle(s, 10);
    stepw(s, pad(0, 0, SM_PAD_A), kNone);
    CHECK(kind(w, p1(w)) == MELEE_FT_LUIGI && state(w) == MS_ATTACK11, "jab: unassigned, the base's (%s %d)", kname(w, p1(w)), (int)state(w));
    to_wait(s, 120);
    idle(s, 10);
    stepw(s, pad(60, 0, SM_PAD_A), kNone);
    CHECK(kind(w, p1(w)) == MELEE_FT_LUIGI && state(w) >= MS_ATTACKS3HI && state(w) <= MS_ATTACKS3LW, "ftilt: the base's (%s %d)", kname(w, p1(w)),
          (int)state(w));
    to_wait(s, 120);
    idle(s, 10);
    // jumps: Jigglypuff's squat, her full hop's height against a plain Jigglypuff's
    stepw(s, pad(0, 0, SM_PAD_X), kNone);
    CHECK(kind(w, p1(w)) == MELEE_FT_PURIN && state(w) == MS_KNEEBEND, "jump: Jigglypuff's squat (%s %d)", kname(w, p1(w)), (int)state(w));
    to_wait(s, 200);
    idle(s, 10);
    f32 apex = full_hop_apex(s);
    to_wait(s, 120);
    Sim *pu = match(NULL, MELEE_FT_PURIN, -20.0F, 40.0F), *lu = match(NULL, MELEE_FT_LUIGI, -20.0F, 40.0F);
    f32 apex_pu = pu ? full_hop_apex(pu) : 0.0F, apex_lu = lu ? full_hop_apex(lu) : 0.0F;
    printf("jump: full hop apex %.3f (plain Jigglypuff %.3f, plain Luigi %.3f)\n", (double)apex, (double)apex_pu, (double)apex_lu);
    CHECK(fabsf(apex - apex_pu) < 1e-3F && fabsf(apex - apex_lu) > 1.0F, "jump: Jigglypuff's height");
    // air jumps: her six, all hers; a forward air (Falcon's) in between keeps the count
    idle(s, 10);
    s32 most = 0;
    bool all_puff = true;
    bool tr = s_trace;
    s_trace = getenv("HY_TRACE") != NULL;
    for (s32 t = 0; t < 150 && most < 6; t++) {   // (her air jumps take a fresh press once each one's rise allows it)
        stepw(s, pad(0, 0, (t % 2) == 0 ? SM_PAD_X : 0), kNone);
        if (p1(w)->situation == SM_AIR) all_puff &= kind(w, p1(w)) == MELEE_FT_PURIN;
        if (p1(w)->fighter.jumps_used > most) most = p1(w)->fighter.jumps_used;
    }
    s_trace = tr;
    s32 used = p1(w)->fighter.jumps_used;
    printf("jump: %d jumps used after a full hop and air jumps (Jigglypuff's most %d)\n", (int)used, (int)max_jumps(w, p1(w)));
    CHECK(all_puff && used == max_jumps(w, p1(w)) && most == used && p1(w)->situation == SM_AIR,
          "jump: the air jumps are Jigglypuff's, all six (%d used)", (int)used);
    stepw(s, pad(127, 0, SM_PAD_A), kNone);
    s32 fj = p1(w)->fighter.jumps_used;
    CHECK(kind(w, p1(w)) == MELEE_FT_CAPTAIN && state(w) == MS_ATTACKAIRF && fj == 2, "fair: Falcon's, given min(%d, 2) jumps (%d)", (int)used,
          (int)fj);
    hold_in(s, MS_ATTACKAIRF, 200);
    CHECK(kind(w, p1(w)) == MELEE_FT_PURIN && p1(w)->situation == SM_AIR && p1(w)->fighter.jumps_used == used,
          "fair: ending in the air hands back to Jigglypuff with her %d jumps used (%s, %d)", (int)used, kname(w, p1(w)), (int)p1(w)->fighter.jumps_used);
    // back air: Jigglypuff's
    stepw(s, pad((s8)(-127 * p1(w)->posture.facing), 0, SM_PAD_A), kNone);
    CHECK(kind(w, p1(w)) == MELEE_FT_PURIN && state(w) == MS_ATTACKAIRB, "bair: Jigglypuff's (%s %d)", kname(w, p1(w)), (int)state(w));
    to_wait(s, 400);
    CHECK(kind(w, p1(w)) == MELEE_FT_LUIGI, "landing and standing: Luigi again (%s)", kname(w, p1(w)));
    // down smash's length against a plain Peach's
    Sim *pe = match(NULL, MELEE_FT_PEACH, -20.0F, 40.0F);
    if (pe) {
        stepw(pe, pad(0, -127, SM_PAD_A), kNone);
        s32 n_pe = 1 + hold_in(pe, MS_ATTACKLW4, 200);
        printf("dsmash: %d ticks as Peach (a plain Peach's %d)\n", (int)n_hy, (int)n_pe);
        CHECK(n_hy == n_pe, "dsmash: Peach's length (%d ticks, a plain Peach's %d)", (int)n_hy, (int)n_pe);
        free(pe);
    }
    free(pu);
    free(lu);
    free(s);
}

// The forward air's landing lag: Falcon's (a short hop, the aerial at once, its landing), against a plain Falcon's.
static s32 fair_landing(Sim *s, s32 *lag_kind)
{
    World *w = &s->world;
    stepw(s, pad(0, 0, SM_PAD_X), kNone);
    for (s32 t = 0; t < 20 && p1(w)->situation == SM_GROUND; t++) stepw(s, kNone, kNone);
    stepw(s, pad(127, 0, SM_PAD_A), kNone);
    for (s32 t = 0; t < 120 && state(w) != MS_LANDINGAIRF; t++) stepw(s, kNone, kNone);
    *lag_kind = state(w) == MS_LANDINGAIRF ? kind(w, p1(w)) : -1;
    return hold_in(s, MS_LANDINGAIRF, 200);
}

static void test_fair_landing(void)
{
    Sim *s = match(&s_def, 0, -20.0F, 40.0F), *fa = match(NULL, MELEE_FT_CAPTAIN, -20.0F, 40.0F);
    if (s && fa) {
        s32 k_hy = -1, k_fa = -1;
        s32 n_hy = fair_landing(s, &k_hy), n_fa = fair_landing(fa, &k_fa);
        printf("fair: landing lag %d ticks on %s (a plain Falcon's %d)\n", (int)n_hy, k_hy == MELEE_FT_CAPTAIN ? "Falcon" : "?", (int)n_fa);
        CHECK(k_hy == MELEE_FT_CAPTAIN && n_hy == n_fa && n_hy > 4, "fair: its landing lag is Falcon's follow-up, Falcon's length");
        CHECK(kind(&s->world, p1(&s->world)) == MELEE_FT_LUIGI, "fair: after its lag, Luigi stands");
    }
    free(s);
    free(fa);
}

static void test_wavedash(void)
{
    Sim *s = match(&s_def, 0, -40.0F, 60.0F), *lu = match(NULL, MELEE_FT_LUIGI, -40.0F, 60.0F), *pu = match(NULL, MELEE_FT_PURIN, -40.0F, 60.0F);
    if (s && lu && pu) {
        s32 kd = -1, kl = -1;
        f32 d_hy = wavedash(s, &kd, &kl), d_lu = wavedash(lu, NULL, NULL), d_pu = wavedash(pu, NULL, NULL);
        printf("wavedash: %.3f (dodge %s, landing %s); a plain Luigi's %.3f, a plain Jigglypuff's %.3f\n", (double)d_hy,
               kd == MELEE_FT_LUIGI ? "Luigi" : "?", kl == MELEE_FT_LUIGI ? "Luigi" : "?", (double)d_lu, (double)d_pu);
        CHECK(kd == MELEE_FT_LUIGI && kl == MELEE_FT_LUIGI, "wavedash: the air dodge and its landing are Luigi's");
        CHECK(fabsf(d_hy - d_lu) < 0.1F * fabsf(d_lu) && fabsf(d_hy - d_pu) > 0.3F * fabsf(d_hy), "wavedash: Luigi's slide, not Jigglypuff's");
    }
    free(s);
    free(lu);
    free(pu);
}

// --- 3. follow-ups and holds -------------------------------------------------------------------------------------

// A definition for the tests below: the grab Peach's, the jumps and the air Jigglypuff's, the damage Falcon's.
static const char kTestDef[] = "name = \"Test\"\ngame = \"melee\"\nbase = \"luigi\"\n[groups]\ngrab = \"peach\"\njump = \"jigglypuff\"\n"
                               "air = \"jigglypuff\"\ndamage = \"captain_falcon\"\n";
static HybridDef s_test_def;

static bool in_hold(s32 st) { return (st >= MS_CATCH && st <= MS_THROWLW) || (st >= MS_CAPTUREPULLEDHI && st <= MS_CAPTUREJUMP) || (st >= MS_THROWNF && st <= 243); }

// The grab and everything after it (pull, hold, pummel, throw) are the grab owner's; jump and down smash inputs while
// holding change nothing; the throw's end hands back.
static void test_grab_follow_ups(void)
{
    Sim *s = match(&s_test_def, 0, -20.0F, -11.0F);
    if (!s) return;
    World *w = &s->world;
    s_prev_active = p1(w);
    u16 sw0 = hybrid_player(w, 0)->swaps;
    stepw(s, pad(0, 0, SM_PAD_Z), kNone);
    CHECK(kind(w, p1(w)) == MELEE_FT_PEACH && (state(w) == MS_CATCH || state(w) == MS_CATCHDASH), "grab: Peach's (%s %d)", kname(w, p1(w)),
          (int)state(w));
    bool all_peach = true, caught = false, threw = false;
    for (s32 t = 0; t < 200 && in_hold(state(w)); t++) {
        SmPad a = kNone;
        if (state(w) == MS_CATCHWAIT) {
            caught = true;
            a = t < 40 ? pad(0, 0, (t & 1) ? SM_PAD_X : SM_PAD_A) : t < 44 ? pad(0, -127, SM_PAD_A) : pad(127, 0, 0);   // pummel, jump, dsmash, throw
        }
        if (state(w) == MS_THROWF) threw = true;
        stepw(s, a, kNone);
        if (in_hold(state(w))) all_peach &= kind(w, p1(w)) == MELEE_FT_PEACH;
    }
    u16 sw = hybrid_player(w, 0)->swaps - sw0;
    printf("grab: caught %d, threw %d, all Peach %d, then %s %d; swaps %u\n", (int)caught, (int)threw, (int)all_peach, kname(w, p1(w)), (int)state(w),
           (unsigned)sw);
    CHECK(caught && threw && all_peach, "grab: the pull, hold, pummel and throw stay Peach's");
    CHECK(kind(w, p1(w)) == MELEE_FT_LUIGI && sw == 2, "grab: the throw's end hands back to Luigi (2 swaps: %u)", (unsigned)sw);
    free(s);
}

// No swap while held: Fox grabs the hybrid and throws it; its inputs while held start nothing; it swaps only once
// free again.
static void test_held(void)
{
    Sim *s = match(&s_def, 0, -20.0F, -11.0F);
    if (!s) return;
    World *w = &s->world;
    s_prev_active = p1(w);
    u16 sw0 = hybrid_player(w, 0)->swaps;
    stepw(s, kNone, pad(0, 0, SM_PAD_Z));
    bool held_seen = false, swapped_held = false;
    s32 t = 0;
    for (; t < 300; t++) {
        bool h = in_hold(state(w)) || (state(w) >= MS_DAMAGEHI1 && state(w) <= MS_DAMAGEFLYROLL);
        held_seen |= in_hold(state(w));
        SmPad a = pad((t & 4) ? 127 : -127, (t & 8) ? -127 : 0, (t & 1) ? SM_PAD_X : SM_PAD_A);
        SmPad b = t < 30 ? kNone : pad(127, 0, 0);   // Fox: hold, then a throw (forward: toward the hybrid)
        u16 before = hybrid_player(w, 0)->swaps;
        stepw(s, a, b);
        if (h && in_hold(state(w)) && hybrid_player(w, 0)->swaps != before) swapped_held = true;
        if (held_seen && !h && !in_hold(state(w)) && state(w) < MS_DAMAGEHI1) break;
    }
    printf("held: Fox's grab %s, %u swaps while held or thrown, free at tick %d as %s %d\n", held_seen ? "caught" : "missed",
           (unsigned)(swapped_held ? 1 : 0), (int)t, kname(w, p1(w)), (int)state(w));
    CHECK(held_seen && !swapped_held, "held: no swap while held or thrown");
    (void)sw0;
    free(s);
}

// --- 4. hits once across a swap -----------------------------------------------------------------------------------

static s32 damage_events(const World *w, s32 victim, s32 attacker_port, f32 *sum)
{
    s32 n = 0;
    for (u32 i = 0; i < w->hitlog.n; i++) {
        const HitEvent *ev = &w->hitlog.ev[i];
        if (ev->kind != SM_HEV_DAMAGE || ev->victim != victim) continue;
        const Entity *a = ev->owner >= 0 ? &w->entities[ev->owner] : NULL;
        if (a && a->fighter.port != attacker_port) continue;
        n++;
        *sum += ev->damage;
    }
    return n;
}

// Jigglypuff's short hop, Falcon's forward air on Fox: one hit, its damage once.
static void test_hit_once(void)
{
    Sim *s = match(&s_def, 0, -20.0F, -9.0F);
    if (!s) return;
    World *w = &s->world;
    s_prev_active = p1(w);
    s32 fox = entity_index(w, player_active(w, 1));
    f32 pct0 = player_active(w, 1)->fighter.percent, sum = 0.0F;
    s32 hits = 0, falcon_ticks = 0;
    stepw(s, pad(0, 0, SM_PAD_X), kNone);
    for (s32 t = 0; t < 20 && p1(w)->situation == SM_GROUND; t++) stepw(s, kNone, kNone);
    stepw(s, pad(127, 0, SM_PAD_A), kNone);
    for (s32 t = 0; t < 90; t++) {
        if (kind(w, p1(w)) == MELEE_FT_CAPTAIN) falcon_ticks++;
        hits += damage_events(w, fox, 0, &sum);
        stepw(s, kNone, kNone);
    }
    f32 got = player_active(w, 1)->fighter.percent - pct0;
    printf("hit once: Falcon's forward air (%d ticks as Falcon): %d hit(s) on Fox, %.2f%% (events %.2f)\n", (int)falcon_ticks, (int)hits,
           (double)got, (double)sum);
    CHECK(hits == 1 && fabsf(got - sum) < 0.01F && got > 1.0F, "hit once: Falcon's forward air hits Fox once");
    free(s);
}

// `damage` mapped (to Falcon): Fox's forward tilt on standing Luigi: Luigi takes it, the swap waits out the hitlag and
// carries the hitstun; the hit counts once.
static void test_damage_mapped(void)
{
    Sim *s = match(&s_test_def, 0, -20.0F, -11.0F);
    if (!s) return;
    World *w = &s->world;
    s_prev_active = p1(w);
    s32 me = entity_index(w, p1(w));
    f32 pct0 = p1(w)->fighter.percent, sum = 0.0F;
    s32 hits = 0, swap_tick = -1, hit_tick = -1, hitlag = 0;
    const Entity *luigi = p1(w);
    stepw(s, kNone, pad(-60, 0, SM_PAD_A));
    for (s32 t = 0; t < 60; t++) {
        for (s32 b = 0; b < w->players[0].n; b++) hits += damage_events(w, entity_index(w, player_body_c(w, 0, b)), 1, &sum);
        if (hits && hit_tick < 0) hit_tick = t;
        if (hit_tick >= 0 && swap_tick < 0 && melee_cext(p1(w))->h.in_hitlag) hitlag++;
        if (swap_tick < 0 && p1(w) != luigi) swap_tick = t;
        stepw(s, kNone, kNone);
    }
    (void)me;
    const HybridPlayer *h = hybrid_player(w, 0);
    printf("damage mapped: hit at %d, %d hitlag ticks, swap at %d to %s (%u damage swaps), %d hit(s), %.2f%% (events %.2f)\n", (int)hit_tick,
           (int)hitlag, (int)swap_tick, kname(w, p1(w)), (unsigned)h->deferred, (int)hits, (double)(p1(w)->fighter.percent - pct0), (double)sum);
    CHECK(hits == 1 && h->deferred == 1 && swap_tick > hit_tick && hitlag > 0, "damage mapped: the swap waits out the hitlag");
    CHECK(fabsf(p1(w)->fighter.percent - pct0 - sum) < 0.01F, "damage mapped: the hit counts once");
    free(s);
}

// --- 5. rollback, the session, the checksum -----------------------------------------------------------------------

static u32 s_rng;
static u32 rnd(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return s_rng;
}

// A player's pad: toward the other one, jumping, attacking (smashes, tilts, aerials), dodging, grabbing, specials.
static SmPad play(const World *w, s32 port)
{
    const Entity *e = player_active_c(w, port), *o = player_active_c(w, 1 - port);
    if (!e || !o) return kNone;
    f32 dx = o->posture.pos.x - e->posture.pos.x;
    SmPad p = pad(dx > 12.0F ? 100 : dx < -12.0F ? -100 : 0, 0, 0);
    u32 r = rnd() % 100;
    if (r < 6) p.buttons |= SM_PAD_X;
    else if (r < 10) p.buttons |= SM_PAD_A;
    else if (r < 13) p.buttons |= SM_PAD_A, p.sy = -127, p.sx = 0;                      // down smash / down air
    else if (r < 16) p.buttons |= SM_PAD_A, p.sx = (s8)(dx > 0 ? 127 : -127);           // forward smash / air
    else if (r < 18) p.buttons |= SM_PAD_A, p.sx = (s8)(dx > 0 ? -127 : 127);           // back air
    else if (r < 20) p.buttons |= SM_PAD_Z;
    else if (r < 22) p.buttons |= SM_PAD_B, p.sy = (s8)(r & 1 ? 127 : 0);
    else if (r < 25) p.buttons |= SM_PAD_L, p.l = 255, p.sy = -90, p.sx = (s8)(r & 1 ? 90 : -90);
    return p;
}

#define RB_K 7
static void random_play(const HybridDef *def, s32 ticks)
{
    Sim *s = match(def, 0, -20.0F, 20.0F);
    if (!s) return;
    Sim *r = malloc(sizeof *r);
    World *w = &s->world;
    size_t n = sim_state_size(s);
    u8 *ring[RB_K + 1], *a = malloc(n), *b = malloc(n);
    for (s32 i = 0; i <= RB_K; i++) ring[i] = malloc(n);
    static SmPad pads[20000][2];
    static u8 dormant[SM_MAX_ENTITIES][sizeof(Entity)];
    bool have[SM_MAX_ENTITIES] = { false };
    s_rng = 0x9E3779B9u ^ (u32)ticks;
    s_prev_active = p1(w);
    s32 bad_dormant = 0, bad_rb = 0, compared = 0, kos = 0;
    u32 bodies_seen = 0;
    for (s32 t = 0; t < ticks; t++) {
        sim_save(s, ring[t % (RB_K + 1)]);
        pads[t][0] = play(w, 0);
        pads[t][1] = play(w, 1);
        s8 st0 = w->rules.stocks[0];
        u16 sw0 = hybrid_player(w, 0)->swaps;
        stepw(s, pads[t][0], pads[t][1]);
        // (a body that woke and slept again in one tick: a dair's end into Jigglypuff's fall, landing at once as Luigi)
        if (hybrid_player(w, 0)->swaps - sw0 > 1) memset(have, 0, sizeof have);
        if (w->rules.stocks[0] != st0) kos++;
        if (p1(w)) bodies_seen |= 1u << p1(w)->fighter.body;
        for (s32 i = 0; i < w->nentities; i++) {
            const Entity *e = &w->entities[i];
            if (e->kind != SM_KIND_DORMANT) {
                have[i] = false;
                continue;
            }
            // (the stale-move queue is the player's, kept on its first body: melee_stale_queue, crossgame.md §19.3)
            size_t so = offsetof(Entity, hit) + offsetof(Hits, stale), se = so + sizeof(StaleQueue);
            if (have[i] && (memcmp(dormant[i], e, so) || memcmp(dormant[i] + se, (const u8 *)e + se, sizeof *e - se)) && bad_dormant++ < 3)
                printf("FAIL: random: dormant body %d changed at tick %d\n", (int)i, (int)t);
            memcpy(dormant[i], e, sizeof *e);
            have[i] = true;
        }
        s32 u0 = t + 1 - RB_K;
        if (u0 < 0 || (t % 3)) continue;
        *r = *s;
        sim_load(r, ring[u0 % (RB_K + 1)]);
        for (s32 u = u0; u <= t; u++) sim_step_pads(r, pads[u], 2);
        sim_save(s, a);
        sim_save(r, b);
        compared++;
        if ((memcmp(a, b, n) || sim_checksum(s) != sim_checksum(r)) && bad_rb++ < 3)
            printf("FAIL: random: restore at %d and resimulate to %d differs\n", (int)u0, (int)t);
        if (w->rules.out[0] || w->rules.out[1]) break;
    }
    // negative control: a flipped input diverges
    s32 t1 = (s32)w->tick - 60 - 1, t0 = t1 - RB_K;   // (ticks in the pads' indexing: the World's tick less the 60 settling ones)
    (void)t1;
    bool diverged = false;
    if (t0 >= 0) {
        *r = *s;
        sim_load(r, ring[t0 % (RB_K + 1)]);
        Sim *q = malloc(sizeof *q);
        *q = *r;
        s32 end = (s32)w->tick - 60;
        for (s32 u = t0; u < end; u++) sim_step_pads(r, pads[u], 2);
        for (s32 u = t0; u < end; u++) {
            SmPad f[2] = { pads[u][0], pads[u][1] };
            f[0].buttons ^= SM_PAD_A | SM_PAD_X, f[0].sx = (s8)(f[0].sx ? 0 : 100);
            sim_step_pads(q, f, 2);
        }
        diverged = sim_checksum(q) != sim_checksum(r);
        free(q);
    }
    const HybridPlayer *h = hybrid_player(w, 0);
    printf("random (%s): %u ticks, %u swaps (%u damage), bodies seen %x, %d KOs, %d resims compared\n", def->name, (unsigned)(w->tick - 60),
           (unsigned)h->swaps, (unsigned)h->deferred, (unsigned)bodies_seen, (int)kos, (int)compared);
    CHECK(h->swaps > 50 && bodies_seen == 0xFu, "random (%s): every body played (%u swaps)", def->name, (unsigned)h->swaps);
    CHECK(!bad_dormant, "random (%s): dormant bodies untouched", def->name);
    CHECK(!bad_rb, "random (%s): rollback identity (%d mismatches)", def->name, (int)bad_rb);
    CHECK(diverged, "random (%s): negative control: a flipped input diverged", def->name);
    for (s32 i = 0; i <= RB_K; i++) free(ring[i]);
    free(a);
    free(b);
    free(r);
    free(s);
}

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

static MatchDesc session_desc(const HybridDef *def)
{
    MatchDesc d;
    memset(&d, 0, sizeof d);
    d.seed = 77;
    d.stage_game = MGAME_MELEE;
    d.stage = (s16)content_stage(MGAME_MELEE, 0);
    d.slot[0] = (MatchSlot){ 1, MGAME_MELEE, -1, (s16)def->kind[0], 0, 0 };
    d.slot[1] = (MatchSlot){ 1, MGAME_MELEE, -1, MELEE_FT_FOX, 0, 0 };
    d.hybrid[0] = *def;
    return d;
}

// The frontend session with the descriptor's hybrid: the match's World has it, and every resimulation is identical.
static void test_session(void)
{
    static FSession run, tmp;
    FSessionAssets fa = { get_assets, &s_cache };
    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;
    fsession_init(&run, &s_content, fa, 99);
    fsession_init(&tmp, &s_content, fa, 99);
    MatchDesc d = session_desc(&s_def);
    fsession_start_loading(&run, &d);
    fsession_start_loading(&tmp, &d);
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
            for (s32 k = 0; k < 2; k++) {
                SmPad q = play(&run.sim.world, k);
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
            printf("FAIL: session: resim %d..%d differs\n", (int)u0, (int)t);
    }
    World *w = &run.sim.world;
    const HybridPlayer *h = hybrid_player(w, 0);
    printf("session: match from %d, hybrid %d, %u swaps, %d resims compared\n", (int)match_t, (int)w->hybrid.on, h ? (unsigned)h->swaps : 0u,
           (int)compared);
    CHECK(match_t >= 0 && h && h->swaps > 5 && w->players[0].n == 4, "session: the descriptor's hybrid played");
    CHECK(!bad, "session: rollback identity");
    for (s32 i = 0; i <= RB_K; i++) free(ring[i]);
    free(a);
    free(b);
}

// The definition file's bytes are in the session's checksum (the netplay desync check, a recording): the same text
// gives the same checksum, a changed one (a mapping, or only a comment) another.
static u64 session_sum(const HybridDef *def)
{
    static FSession f;
    FSessionAssets fa = { get_assets, &s_cache };
    fsession_init(&f, &s_content, fa, 5);
    MatchDesc d = session_desc(def);
    fsession_start_loading(&f, &d);
    static PadFrame none[SESSION_MAX_PLAYERS];
    for (s32 t = 0; t < 80; t++) {
        MatchKey key;
        if (fsession_pending_key(&f, &key)) asset_cache_get(&s_cache, &key, true);
        fsession_step(&f, none);
    }
    return fsession_checksum(&f);
}

static void test_checksum(void)
{
    char path[1024];
    snprintf(path, sizeof path, SM_SOURCE_DIR "/data/hybrids/melee_frankenstein.toml");
    FILE *fp = fopen(path, "rb");
    if (!fp) return;
    static char text[8192], alt[8300], alt2[8300];
    size_t len = fread(text, 1, sizeof text - 1, fp);
    fclose(fp);
    text[len] = 0;
    snprintf(alt, sizeof alt, "%s# a comment\n", text);
    snprintf(alt2, sizeof alt2, "%sdtilt = \"peach\"\n", text);
    HybridDef d0, d1, d2, d3;
    char err[200];
    hybrid_def_parse(&d0, "melee_frankenstein", text, len, &s_content, err, sizeof err);
    hybrid_def_parse(&d1, "melee_frankenstein", text, len, &s_content, err, sizeof err);
    hybrid_def_parse(&d2, "melee_frankenstein", alt, strlen(alt), &s_content, err, sizeof err);
    hybrid_def_parse(&d3, "melee_frankenstein", alt2, strlen(alt2), &s_content, err, sizeof err);
    u64 c0 = session_sum(&d0), c1 = session_sum(&d1), c2 = session_sum(&d2), c3 = session_sum(&d3);
    printf("checksum: %016llx, same text %016llx, a comment added %016llx, a mapping added %016llx\n", (unsigned long long)c0,
           (unsigned long long)c1, (unsigned long long)c2, (unsigned long long)c3);
    CHECK(d0.hash == s_def.hash && c0 == c1 && c2 != c0 && c3 != c0 && c3 != c2, "checksum: the definition file's content is in the session's");
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--trace")) s_trace = true;
        else gamedata_arg(&paths, argc, argv, &i);
    }
    u32 games = gamedata_open(&paths, GAMEDATA_ALL_GAMES);
    if (!(games >> MGAME_MELEE & 1u)) {
        printf("SKIP: no Melee data\n");
        return 0;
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
    if (hybrid_def_load(&s_def, "melee_frankenstein", &s_content, err, sizeof err)) {
        printf("FAIL: %s\n", err);
        return 1;
    }
    test_definition();
    test_moves();
    test_fair_landing();
    test_wavedash();
    char err2[200];
    if (hybrid_def_parse(&s_test_def, "test", kTestDef, strlen(kTestDef), &s_content, err2, sizeof err2)) {
        printf("FAIL: the test definition: %s\n", err2);
        return 1;
    }
    test_grab_follow_ups();
    test_held();
    test_hit_once();
    test_damage_mapped();
    printf("transfer: %d swaps watched\n", (int)s_swaps_seen);
    CHECK(s_swaps_seen > 10 && !s_bad_transfer, "transfer: every swap carried its state (%d bad)", (int)s_bad_transfer);
    random_play(&s_def, 4000);
    random_play(&s_test_def, 4000);   // (the grab Peach's, the damage Falcon's)
    test_session();
    test_checksum();
    printf("%s (%d failures)\n", s_fails ? "FAIL" : "ok", s_fails);
    return s_fails != 0;
}
