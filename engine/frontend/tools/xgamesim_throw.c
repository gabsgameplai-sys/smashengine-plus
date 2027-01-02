// xgamesim --throw: a grab, a pummel and each throw, same-game and cross-game, and what the held fighter shows meanwhile.
//
// A grabber (port 0) and a victim (port 1) stand close on Brawl's Final Destination. The grabber grabs (Z, then Z+A: SSB64's
// grab is A with Z held), holds, pummels once, then throws in one direction (forward, back, up, down; SSB64 has forward and
// back only). Every tick from the grab to the victim's launch is sorted into a phase (held, throw: the grabber is in its
// throw, launched: the release's hit) and the victim's state class, status and motion are kept.
//
//   xgamesim --throw [--atk GAME:FIGHTER] [--vic GAME:FIGHTER] [--dirs f,b,hi,lw] [--table] [--check] [--rules] [-v]
//
// --rules: the stock rules on, their blast lines too; either fighter KO'd before the release is printed (a failure in the
// checks, which always run with them: SSB64 Kirby's forward throw jumps past most stages' top line, protected by his game's
// is_ignore_dead, which the rules' own top line once ignored).
//
// Without --table one pair (default ssb64:mario on ultimate:mario), a line per throw: the victim's states and motions per
// phase, and how many ticks of each the victim was not drawn (player_body_hidden: in Yoshi's mouth). --table: every game's Mario (Kirby, Fox and Donkey Kong for SSB64 too) grabbing every game's Mario, the 5x5 table.
// --check (ctest xgame_throw): the table, failing when a victim held by any grabber is out of its own game's captured
// states (SM_SC_CAPTURE) while held, out of its thrown states (SM_SC_THROWN) from the throw's first frame to the release
// (the grabber's own game's victims as at home; another game's through XgRules.thrown), on a motion its assets have no
// clip for, or isn't launched. The exit status is nonzero when a check fails; 77 without every game's data.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assetcache.h"
#include "fuzz_adapt.h"
#include "gamedata.h"
#include "sm_split.h"
#include "playertag.h"
#include "sm_xhit.h"
#include "xgamesim_hits.h"

#define THROW_TICKS 320
#define PHASE_SEEN 6
#define AFTER_TICKS 60       // ticks watched after the release: the victim mustn't end inside the floor or under the stage
#define SINK_TOL 1.5F        // canonical units under a floor line still read as on it
#define SINK_DEPTH 80.0F     // ... and how far under one a body is inside or under the stage (deeper: a lower floor's business)
#define PUSH_TOL 0.5F        // canonical units a grabber may drift while it holds (its own catch motion's root moves, none push)

enum { PH_HELD, PH_CARRY, PH_THROW, PH_N };
static const char *const kPhase[PH_N] = { "held", "carry", "throw" };
typedef struct ThrowDir { const char *name; s8 sx, sy; } ThrowDir;
static const ThrowDir kDirs[] = { { "f", 127, 0 }, { "b", -127, 0 }, { "hi", 0, 127 }, { "lw", 0, -127 } };

// A floor the pair stands on, canonical, in the stage's own game's view: the main floor (the longest solid one) or a
// platform (the longest drop-through one).
typedef struct Surf { bool ok, pass; s32 line; f32 x0, y0, x1, y1; } Surf;

typedef struct Seen { char what[64]; s32 ticks; } Seen;
typedef struct ThrowRun {
    bool grabbed, launched, threw;
    s32 grab_t, throw_t, launch_t;
    Seen seen[PH_N][PHASE_SEEN];
    s32 nseen[PH_N];
    s32 bad_class[PH_N], missing[PH_N];
    s32 hidden[PH_N], ticks[PH_N];   // the ticks the victim was not drawn (player_body_hidden: Yoshi's mouth), of the phase's
    char first_bad[PH_N][80];
    char after[48];   // the victim's state class / status right after the launch
    f32 gx0, push;    // the grabber's x when its catch's wait began, and its largest drift from it while held (canonical)
    bool wait_seen;
    s32 push_t;
    f32 sink;         // the victim's deepest under the pair's floor or the main floor, inside its span, from the release on
    s32 sink_t;
    char sink_what[64];
    s32 kos, ko_t;   // --rules: stocks the pair lost (the grabber's, the victim's) and the first one's tick
    char ko_what[64];
} ThrowRun;

static Sim s_tsim;
static bool s_verbose, s_verbose_after;
static bool s_rules;   // --rules: the stock rules on (their blast lines too), and a KO of either fighter by the release fails
static const char *s_stage = "brawl:FINAL";
static s32 s_stage_game;
static bool s_platform;   // the pair stands on a platform (else the main floor)
static bool s_both_surfaces;   // each pair on the main floor, then a platform (--matrix)
static Entity *port_fighter(World *w, s32 port)
{
    for (s32 i = 0; i < w->nentities; i++)
        if (w->entities[i].kind == SM_KIND_FIGHTER && w->entities[i].fighter.port == port && w->entities[i].fighter.role == 0) return &w->entities[i];
    return NULL;
}
static u8 klass(const World *w, const Entity *e)
{
    const GameModule *g = entity_game(w, e);
    return g && g->split && g->split->klass ? g->split->klass(w, e) : SM_SC_OTHER;
}
static f32 cscale(const World *w, const Entity *e) { return sm_game_scale(world_assets(w), e->game, w->rules.xg_size); }
static const char *sname(const World *w, const Entity *e, char *b, size_t n)
{
    const FuzzAdapter *ad = fuzz_adapter(e->game);
    const char *s = ad && ad->status_name ? ad->status_name(w, e) : NULL;
    if (s) return s;
    snprintf(b, n, "%d", (int)e->sm.id);
    return b;
}
static void pose_of(const World *w, const Entity *e, FuzzPose *ps)
{
    memset(ps, 0, sizeof *ps);
    ps->motion = -1;
    const FuzzAdapter *ad = fuzz_adapter(e->game);
    if (ad && ad->pose) ad->pose(w, e, ps);
}

static void see(ThrowRun *r, s32 ph, const char *what)
{
    for (s32 i = 0; i < r->nseen[ph]; i++)
        if (!strcmp(r->seen[ph][i].what, what)) {
            r->seen[ph][i].ticks++;
            return;
        }
    if (r->nseen[ph] == PHASE_SEEN) return;
    snprintf(r->seen[ph][r->nseen[ph]].what, sizeof r->seen[ph][0].what, "%s", what);
    r->seen[ph][r->nseen[ph]++].ticks = 1;
}

// Is the grabber holding (catching, pummelling, throwing before the release)? Its own victim: its game's class; another
// game's: the boundary's hold.
static bool holding(const World *w, const Entity *g, const Entity *v)
{
    if (g->game != v->game) return xg_held_by(w, v) == entity_index(w, g);
    u8 c = klass(w, v);
    return c == SM_SC_CAPTURE || c == SM_SC_THROWN;
}

// The grabber's throw has begun: its status name names a throw (Throw*, throw_*, ThrowF, ...), not a catch or pummel
static bool throwing(const World *w, const Entity *g)
{
    char nb[16];
    const char *s = sname(w, g, nb, sizeof nb);
    if (strstr(s, "CATCH") || strstr(s, "Catch") || strstr(s, "catch")) return false;
    return strstr(s, "Throw") || strstr(s, "THROW") || strstr(s, "throw");
}

// SSB64 Donkey Kong's cargo: ThrowF picks the victim up and his ThrowFWait .. ThrowFDamage carry it (the victim captured or
// in his own thrown / shouldered statuses); ThrowFF and ThrowAirFF throw it
static bool s_cargo;   // the grabber is SSB64's Donkey Kong
static bool cargo_carry(const World *w, const Entity *g)
{
    if (!s_cargo || g->game != SM_GAME_SSB64) return false;
    char nb[16];
    const char *s = sname(w, g, nb, sizeof nb);
    return !strcmp(s, "ThrowF") || (!strncmp(s, "ThrowF", 6) && strcmp(s, "ThrowFF"));
}
static bool cargo_waiting(const World *w, const Entity *g)
{
    char nb[16];
    const char *s = sname(w, g, nb, sizeof nb);
    return s_cargo && g->game == SM_GAME_SSB64 && (!strcmp(s, "ThrowFWait") || !strncmp(s, "ThrowFWalk", 10));
}

// The pair's floor and the stage's main floor, in canonical units
static bool find_surfaces(World *w, Surf *main_f, Surf *plat)
{
    memset(main_f, 0, sizeof *main_f);
    memset(plat, 0, sizeof *plat);
    Stage st = world_stage_view_for(w, (GameId)s_stage_game);
    f32 sc = sm_game_scale(world_assets(w), (GameId)s_stage_game, w->rules.xg_size);
    f32 best[2] = { 0.0F, 0.0F };
    for (s32 l = 0; l < stage_nlines_own(&st); l++) {
        if (st.lines[l].kind != SM_LINE_FLOOR || !stage_line_on(&st, l)) continue;
        Vec2 a = stage_line_p0(&st, l), b = stage_line_p1(&st, l);
        if (a.x > b.x) { Vec2 c = a; a = b; b = c; }
        f32 len = (b.x - a.x) * sc;
        if (len < 20.0F) continue;
        bool pass = (world_line_flags(w, &st, l, 0) & SM_SURF_PASS) != 0;
        Surf *o = pass ? plat : main_f;
        if (len <= best[pass]) continue;
        best[pass] = len;
        *o = (Surf){ true, pass, l, a.x * sc, a.y * sc, b.x * sc, b.y * sc };
    }
    return main_f->ok;
}
static f32 surf_y(const Surf *f, f32 x)
{
    if (f->x1 - f->x0 < 1e-4F) return f->y0;
    return f->y0 + (f->y1 - f->y0) * ((x - f->x0) / (f->x1 - f->x0));
}
// How far under the floor (inside its span, by its own two units in from each end) the point is; 0 on or above it, or past
// SINK_DEPTH under (a lower floor's business, or long gone)
static f32 sink_under(const Surf *f, f32 x, f32 y)
{
    if (!f->ok || x < f->x0 + 2.0F || x > f->x1 - 2.0F) return 0.0F;
    f32 d = surf_y(f, x) - y;
    return d > SINK_TOL && d < SINK_DEPTH ? d : 0.0F;
}

// rising: the body went up since the last tick (a platform is passed from below on the way up, as at home: a launch from a
// hold point under it, Brawl's own down throws on a platform)
static void track_sink(const World *w, const Entity *vi, const Surf *on, const Surf *main_f, ThrowRun *r, s32 t, const char *when, bool rising)
{
    if (klass(w, vi) == SM_SC_LEDGE) return;   // (hanging from the ledge is under the floor's end)
    // (the body's lowest point its game collides with: Melee's airborne ECB rides above the feet, its TopN up to 8 under the floor
    // as it lands at home)
    f32 sv = cscale(w, vi), x = vi->posture.pos.x * sv, y = (vi->posture.pos.y + vi->coll.diamond.bottom) * sv;
    f32 d = on->pass && rising ? 0.0F : sink_under(on, x, y), dm = sink_under(main_f, x, y);
    if (dm > d) d = dm;
    if (d <= r->sink) return;
    r->sink = d;
    r->sink_t = t - r->grab_t;
    char nb[16];
    snprintf(r->sink_what, sizeof r->sink_what, "%s, %s %s", when, split_class_name(klass(w, vi)), sname(w, vi, nb, sizeof nb));
}

static bool throw_run(MatchAssets *a, s32 achr, s32 vchr, f32 dist, const ThrowDir *d, ThrowRun *r)
{
    memset(r, 0, sizeof *r);
    r->grab_t = r->throw_t = r->launch_t = -1;
    sim_init(&s_tsim, a, 1, SM_MAX_ENTITIES);
    SimSlot slots[2] = { { (CharId)achr, 0 }, { (CharId)vchr, 1 } };
    if (!sim_start_match(&s_tsim, slots, 2)) return false;
    if (s_rules) sim_rules_enable(&s_tsim, 4);
    World *w = &s_tsim.world;
    r->ko_t = -1;
    SmPad pads[2] = { { 0 }, { 0 } };
    for (s32 t = 0; t < 30; t++) sim_step_pads(&s_tsim, pads, 2);
    Entity *at = port_fighter(w, 0), *vi = port_fighter(w, 1);
    if (!at || !vi) return false;
    Surf main_f, plat;
    if (!find_surfaces(w, &main_f, &plat)) return false;
    if (s_platform && !plat.ok) return false;
    const Surf *on = s_platform ? &plat : &main_f;
    // the pair's middle: the floor's middle (the main floor's a little off it: some stages' middle is a hole or a ramp's foot)
    f32 mx = (on->x0 + on->x1) * 0.5F, fy = surf_y(on, mx);
    f32 sa = cscale(w, at), sv = cscale(w, vi);
    if (!sim_place_body(&s_tsim, at, (mx - dist * 0.5F) / sa, (fy + 2.0F) / sa, 1)) return false;
    if (!sim_place_body(&s_tsim, vi, (mx + dist * 0.5F) / sv, (fy + 2.0F) / sv, -1)) return false;
    for (s32 t = 0; t < 20; t++) sim_step_pads(&s_tsim, pads, 2);
    vi = port_fighter(w, 1);
    at = port_fighter(w, 0);
    if (!vi || !at || vi->situation != SM_GROUND || at->situation != SM_GROUND) return false;
    vi->fighter.percent = 30.0F;
    s32 throw_press = -1, carry_t = -1, cargo_press = -1;
    const bool no_pummel = at->game == SM_GAME_SSB64;
    for (s32 t = 0; t < THROW_TICKS; t++) {
        SmPad pa = { 0 };
        if (t == 0) pa.buttons = SM_PAD_Z;
        else if (t == 1) pa.buttons = SM_PAD_Z | SM_PAD_A;
        if (r->grab_t >= 0 && t == r->grab_t + 24 && !no_pummel) pa.buttons = SM_PAD_A;   // a pummel (SSB64's A throws forward)
        // (SSB64's grabber throws forward on its own timer, throw_wait: its direction comes early)
        const s32 at0 = no_pummel ? 6 : 70;
        if (r->grab_t >= 0 && t >= r->grab_t + at0 && t < r->grab_t + at0 + 10) {
            if (throw_press < 0) throw_press = t;
            at = port_fighter(w, 0);
            pa.sx = (s8)(d->sx * (at ? at->posture.facing : 1)), pa.sy = d->sy;
        }
        // the cargo: carried a while (a few steps forward), then thrown forward with A
        if (carry_t >= 0) {
            at = port_fighter(w, 0);
            s32 c = t - carry_t;
            if (c >= 10 && c < 22 && at) pa.sx = (s8)(48 * at->posture.facing);
            if (c == 34 && cargo_press < 0) pa.buttons = SM_PAD_A, pa.sx = 0, cargo_press = t;
        }
        pads[0] = pa, pads[1] = (SmPad){ 0 };
        sim_step_pads(&s_tsim, pads, 2);
        at = port_fighter(w, 0), vi = port_fighter(w, 1);
        if (s_rules && r->ko_t < 0 && w->rules.kos[0] + w->rules.kos[1] > 0) {
            char nb[16];
            r->ko_t = t;
            snprintf(r->ko_what, sizeof r->ko_what, "%s KO'd%s%s", w->rules.kos[0] ? "the grabber" : "the victim", at ? " in " : "",
                     at ? sname(w, at, nb, sizeof nb) : "");
        }
        if (!at || !vi) {
            snprintf(r->after, sizeof r->after, "the %s left the match", !at ? "grabber" : "victim");
            break;
        }
        const bool held = holding(w, at, vi);
        if (r->grab_t < 0) {
            if (held) r->grab_t = t, r->grabbed = true;
            else if (t > 40) break;   // no grab
            else continue;
        }
        const bool carry = cargo_carry(w, at);
        if (carry_t < 0 && cargo_waiting(w, at)) carry_t = t;
        bool thr = throwing(w, at) && !carry;
        if (thr && r->throw_t < 0) r->throw_t = t, r->threw = true;
        // the release: the victim launched (its throw's hit) or let go; then watched a while
        if (!held) {
            u8 c = klass(w, vi);
            char nb[16];
            if (!r->launched) {
                // (a throw too weak to fly puts Melee's victim straight into its DownBound: launched, at home too)
                r->launched = c == SM_SC_DAMAGE || c == SM_SC_DAMAGE_FLY || c == SM_SC_THROWN || c == SM_SC_DOWN;
                r->launch_t = t;
                snprintf(r->after, sizeof r->after, "%s/%s", split_class_name(c), sname(w, vi, nb, sizeof nb));
            }
            f32 prev_y = vi->posture.pos.y;
            for (s32 k = 0; k <= AFTER_TICKS; k++) {
                vi = port_fighter(w, 1);
                if (!vi) break;
                // (judged from the tick after the release: at the release a victim of the thrower's own game may still be where the
                // throw's bone put it, under the floor, and its game's collision lifts it out on its first step, Brawl's at home)
                const bool rising = vi->posture.pos.y > prev_y;
                prev_y = vi->posture.pos.y;
                if (k) track_sink(w, vi, on, &main_f, r, t + k, "after the release", rising);
                if (s_verbose && (k < 6 || k % 10 == 0 || s_verbose_after)) {
                    char vb[16];
                    f32 s = cscale(w, vi);
                    printf("    +%-3d after vic %s/%s at %.1f,%.1f (floor %.1f)%s\n", k, split_class_name(klass(w, vi)), sname(w, vi, vb, sizeof vb),
                           (double)(vi->posture.pos.x * s), (double)(vi->posture.pos.y * s), (double)surf_y(on, vi->posture.pos.x * s),
                           vi->situation == SM_GROUND ? " ground" : "");
                }
                pads[0] = pads[1] = (SmPad){ 0 };
                sim_step_pads(&s_tsim, pads, 2);
            }
            break;
        }
        s32 ph = r->throw_t >= 0 ? PH_THROW : carry || carry_t >= 0 ? PH_CARRY : PH_HELD;
        // the grabber holding still (its catch and pummels, before any throw): nothing pushes it
        // (from its catch's wait on: its pull may still slide on the dash or the grab's own motion, at home too)
        if (ph == PH_HELD) {
            char gb[16];
            const char *gs = sname(w, at, gb, sizeof gb);
            const bool pull = strstr(gs, "Pull") || strstr(gs, "PULL") || strstr(gs, "pull");
            f32 gx = at->posture.pos.x * cscale(w, at);
            if (pull || !r->wait_seen) r->gx0 = gx, r->wait_seen = !pull;
            f32 dx = sm_absf(gx - r->gx0);
            if (dx > r->push) r->push = dx, r->push_t = t - r->grab_t;
        }
        u8 c = klass(w, vi);
        FuzzPose ps;
        pose_of(w, vi, &ps);
        char nb[16], what[64];
        snprintf(what, sizeof what, "%s/%s m%d", split_class_name(c), sname(w, vi, nb, sizeof nb), ps.motion);
        see(r, ph, what);
        // (the cargo: captured, or the thrower's own thrown and shouldered statuses at home)
        const bool carry_ok = ph == PH_CARRY && (c == SM_SC_CAPTURE || c == SM_SC_THROWN);
        const u8 want = ph == PH_THROW ? SM_SC_THROWN : SM_SC_CAPTURE;
        // (the throw's first tick may still show the captured pose: the thrower's own game sets its victim's thrown status in the
        // throw's own first frame, after the victim's step)
        const bool grace = ph == PH_THROW && t == r->throw_t && c == SM_SC_CAPTURE;
        // (a thrower's own thrown statuses its game classes as captures: SSB64's ThrownMarioB, ThrownDonkeyF)
        const bool thrown_named = ph == PH_THROW && (strstr(what, "hrown") || strstr(what, "HROWN") || strstr(what, "Shouldered"));
        if (c != want && !grace && !thrown_named && !carry_ok) {
            if (!r->bad_class[ph]++) snprintf(r->first_bad[ph], sizeof r->first_bad[ph], "t+%d %s", t - r->grab_t, what);
        }
        if (ps.clip_missing) r->missing[ph]++;
        r->ticks[ph]++;
        if (player_body_hidden(w, vi)) r->hidden[ph]++;
        if (s_verbose) {
            char gb[16];
            f32 ga = cscale(w, at), gv = cscale(w, vi);
            printf("    t%3d %-5s atk %-16s %.1f,%.1f vic %s f%.1f %.1f,%.1f%s\n", t - r->grab_t, kPhase[ph], sname(w, at, gb, sizeof gb),
                   (double)(at->posture.pos.x * ga), (double)(at->posture.pos.y * ga), what, (double)ps.frame, (double)(vi->posture.pos.x * gv),
                   (double)(vi->posture.pos.y * gv), ps.clip_missing ? " NO-CLIP" : "");
        }
    }
    if (s_verbose) printf("    (run over: grab at %d, throw at %d)\n", r->grab_t, r->throw_t);
    return true;
}

// The pairs --check leaves out past the hold, and why (research/crossgame.md section 12.7)
static const char *known(const char *an, const char *vn, const char *dir)
{
    (void)an, (void)vn, (void)dir;
    return NULL;
}

static void seen_str(const ThrowRun *r, s32 ph, char *out, size_t n)
{
    out[0] = 0;
    for (s32 i = 0; i < r->nseen[ph]; i++) {
        size_t l = strlen(out);
        snprintf(out + l, n - l, "%s%s x%d", i ? ", " : "", r->seen[ph][i].what, r->seen[ph][i].ticks);
    }
    if (!out[0]) snprintf(out, n, "-");
}

static s32 s_runs, s_fails;
static bool s_brief;   // the matrix: a line per failure only

// One pair over the throws: a line each. Returns the failures (--check), -1 when the pair can't be set up.
static int throw_pair(const char *an, const char *vn, const char *dirs, bool check)
{
    s32 ag, ak, vg, vk;
    if (!xgamesim_fighter(an, &ag, &ak) || !xgamesim_fighter(vn, &vg, &vk)) {
        printf("throw: no fighter %s or %s\n", an, vn);
        return -1;
    }
    MatchKey key;
    memset(&key, 0, sizeof key);
    if (!xgamesim_stage(s_stage, &key.stage_game, &key.stage)) {
        printf("throw: no stage %s\n", s_stage);
        return -1;
    }
    s_stage_game = key.stage_game;
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) key.kinds[i] = -1;
    key.games[0] = ag, key.kinds[0] = ak, key.nchars = 1;
    if (vg != ag || vk != ak) key.games[1] = vg, key.kinds[1] = vk, key.nchars = 2;
    char err[256];
    u64 hash = 0;
    double ms = 0;
    MatchAssets *a = asset_cache_build_detached(&key, &hash, &ms, err, sizeof err);
    if (!a) {
        printf("throw: no assets (%s)\n", err);
        return -1;
    }
    s32 achr = asset_char_for(a, ag, ak), vchr = asset_char_for(a, vg, vk);
    s_cargo = !strcmp(an, "ssb64:donkey");
    const char *where = s_platform ? "platform" : "floor";
    int bad = 0;
    for (s32 pl = 0; pl < 2; pl++) {
        if (pl == 1 && !s_both_surfaces) break;
        if (s_both_surfaces) s_platform = pl == 1, where = s_platform ? "platform" : "floor";
        for (u32 di = 0; di < SM_ARRAY_COUNT(kDirs); di++) {
            const ThrowDir *d = &kDirs[di];
            if (dirs && !strstr(dirs, d->name)) continue;
            if (ag == SM_GAME_SSB64 && d->sy != 0) continue;   // (SSB64: forward and back only)
            ThrowRun r;
            bool ok = false;
            static const f32 kDist[] = { 10.0F, 6.0F, 14.0F, 18.0F };
            for (u32 k = 0; k < SM_ARRAY_COUNT(kDist) && !ok; k++) ok = throw_run(a, achr, vchr, kDist[k], d, &r) && r.grabbed;
            s_runs++;
            char tag[96];
            snprintf(tag, sizeof tag, "%s on %s %s (%s %s)", an, vn, d->name, s_stage, where);
            if (!ok) {
                if (!s_brief) printf("  %-16s %-16s %-2s %-8s no grab\n", an, vn, d->name, where);
                if (check) printf("throw: FAIL %s: no grab\n", tag), bad++, s_fails++;
                continue;
            }
            char held[400], car[400], thr[400];
            seen_str(&r, PH_HELD, held, sizeof held);
            seen_str(&r, PH_CARRY, car, sizeof car);
            seen_str(&r, PH_THROW, thr, sizeof thr);
            char hid[64] = "";
            if (r.hidden[PH_HELD] || r.hidden[PH_THROW]) snprintf(hid, sizeof hid, " (not drawn: held %d/%d, throw %d/%d)", r.hidden[PH_HELD], r.ticks[PH_HELD], r.hidden[PH_THROW], r.ticks[PH_THROW]);
            char pos[96];
            snprintf(pos, sizeof pos, " [push %.2f, sink %.1f]", (double)r.push, (double)r.sink);
            if (!s_brief)
                printf("  %-16s %-16s %-2s %-8s held %s |%s%s%s throw %s | -> %s%s%s\n", an, vn, d->name, where, held, r.ticks[PH_CARRY] ? " carry " : "",
                       r.ticks[PH_CARRY] ? car : "", r.ticks[PH_CARRY] ? " |" : "", thr, r.launched ? r.after : "NOT LAUNCHED", hid, pos);
            r.kos = s_rules ? (s32)(s_tsim.world.rules.kos[0] + s_tsim.world.rules.kos[1]) : 0;
            if (r.kos && !check) printf("    %s t+%d\n", r.ko_what, r.ko_t);
            if (!check) continue;
            const s32 bad0 = bad;
            if (r.kos) printf("throw: FAIL %s: %s t+%d\n", tag, r.ko_what, r.ko_t), bad++;
            const char *why = known(an, vn, d->name);
            if (why) printf("  (known: %s)\n", why);
            for (s32 ph = 0; ph < PH_N; ph++) {
                if (why && ph != PH_HELD) continue;
                if (!r.bad_class[ph]) continue;
                printf("throw: FAIL %s: %s out of a %s state %d ticks (first %s)\n", tag, kPhase[ph], ph == PH_THROW ? "thrown" : "captured",
                       r.bad_class[ph], r.first_bad[ph]);
                bad++;
            }
            if (r.push > PUSH_TOL) printf("throw: FAIL %s: the grabber was pushed %.2f while it held (t+%d)\n", tag, (double)r.push, r.push_t), bad++;
            if (r.sink > 0.0F)
                printf("throw: FAIL %s: the victim was %.1f under the floor t+%d (%s)\n", tag, (double)r.sink, r.sink_t, r.sink_what), bad++;
            if (why) continue;
            if (!r.threw) printf("throw: FAIL %s: no throw seen\n", tag), bad++;
            for (s32 ph = 0; ph < PH_N; ph++)
                if (r.missing[ph]) printf("throw: FAIL %s: %s on a motion without a clip %d ticks\n", tag, kPhase[ph], r.missing[ph]), bad++;
            if (!r.launched) printf("throw: FAIL %s: not launched (%s)\n", tag, r.after), bad++;
            if (bad > bad0) s_fails++;
        }
    }
    match_assets_free(a);
    free(a);
    return bad;
}

// The grab matrix (--matrix): every game's grabbers (a light, a heavy and an odd skeleton each, and the fighters the
// player's notes named) grabbing every game's, on every game's platform stage, its main floor and a platform; --quick: the
// ctest subset (xgame_grab).
typedef struct Roster { const char *name; const char *why; } Roster;
static const Roster kRoster[] = {
    { "ssb64:purin", "light" }, { "ssb64:donkey", "heavy, the cargo" }, { "ssb64:yoshi", "odd" }, { "ssb64:kirby", "his throw's jump" },
    { "melee:pichu", "light" }, { "melee:koopa", "heavy" }, { "melee:gamewatch", "odd" },
    { "brawl:purin", "light" }, { "brawl:koopa", "heavy" }, { "brawl:robot", "odd" }, { "brawl:marth", "the notes' down throw" },
    { "sm4sh:purin", "light" }, { "sm4sh:koopa", "heavy" }, { "sm4sh:duckhunt", "odd" },
    { "ultimate:pichu", "light" }, { "ultimate:koopa", "heavy" }, { "ultimate:gamewatch", "odd" }, { "ultimate:elight", "the notes' victim" },
};
static const char *const kMatrixStages[] = { "ssb64:pupupu", "melee:battle", "brawl:BATTLEFIELD", "sm4sh:BattleField_f", "ultimate:battlefield" };
// the quick subset: the notes' pairs and each game's heavy grabbing another game's odd and light ones, on two stages
static const char *const kQuickPairs[][2] = {
    { "ssb64:donkey", "ultimate:elight" }, { "ssb64:donkey", "melee:pichu" }, { "brawl:marth", "ultimate:elight" },
    { "melee:koopa", "sm4sh:duckhunt" }, { "sm4sh:koopa", "ssb64:yoshi" }, { "ultimate:koopa", "brawl:robot" },
    { "brawl:koopa", "ultimate:pichu" }, { "ultimate:elight", "brawl:marth" },
    { "ssb64:kirby", "brawl:marth" },   // his forward throw's jump past the top line, off a platform at home too (XG-64KIRBY)
};
static const char *const kQuickStages[] = { "brawl:BATTLEFIELD", "ssb64:pupupu" };

static int matrix_main(const char *atk, const char *vic, const char *dirs, const char *stage, bool quick)
{
    int bad = 0;
    s_brief = !s_verbose;
    s_both_surfaces = true;
    const u32 nst = quick ? SM_ARRAY_COUNT(kQuickStages) : SM_ARRAY_COUNT(kMatrixStages);
    for (u32 si = 0; si < nst; si++) {
        s_stage = quick ? kQuickStages[si] : kMatrixStages[si];
        if (stage && strcmp(stage, s_stage)) continue;
        s32 f0 = s_fails, r0 = s_runs;
        if (quick) {
            for (u32 i = 0; i < SM_ARRAY_COUNT(kQuickPairs); i++) {
                int b = throw_pair(kQuickPairs[i][0], kQuickPairs[i][1], dirs, true);
                bad += b < 0 ? 1 : b;
            }
        } else {
            for (u32 i = 0; i < SM_ARRAY_COUNT(kRoster); i++) {
                if (atk && strcmp(atk, kRoster[i].name)) continue;
                for (u32 j = 0; j < SM_ARRAY_COUNT(kRoster); j++) {
                    if (vic && strcmp(vic, kRoster[j].name)) continue;
                    int b = throw_pair(kRoster[i].name, kRoster[j].name, dirs, true);
                    bad += b < 0 ? 1 : b;
                }
                fflush(stdout);
            }
        }
        printf("grab: %s: %d runs, %d failed\n", s_stage, s_runs - r0, s_fails - f0);
    }
    printf("grab: %d runs, %d failed: %s\n", s_runs, s_fails, bad ? "FAIL" : "ok");
    return bad ? 1 : 0;
}

int xgamesim_throw_main(int argc, char **argv, GameDataPaths *gp)
{
    const char *atk = NULL, *vic = NULL, *dirs = NULL, *stage = NULL;
    bool check = false, table = false, matrix = false, quick = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--atk") && i + 1 < argc) atk = argv[++i];
        else if (!strcmp(argv[i], "--vic") && i + 1 < argc) vic = argv[++i];
        else if (!strcmp(argv[i], "--dirs") && i + 1 < argc) dirs = argv[++i];
        else if (!strcmp(argv[i], "--check")) check = table = true;
        else if (!strcmp(argv[i], "--table")) table = true;
        else if (!strcmp(argv[i], "--matrix")) matrix = true;
        else if (!strcmp(argv[i], "--quick")) matrix = quick = true;
        else if (!strcmp(argv[i], "--platform")) s_platform = true;
        else if (!strcmp(argv[i], "--rules")) s_rules = true;
        else if (!strcmp(argv[i], "-v")) s_verbose = true;
        else if (!strcmp(argv[i], "-vv")) s_verbose = s_verbose_after = true;
        else if (!strcmp(argv[i], "--stage") && i + 1 < argc) s_stage = stage = argv[++i];
    }
    if (check || matrix) s_rules = true;   // (the checks: a KO by the release fails)
    u32 every = 0;
    for (s32 g = 1; g < SM_GAME_COUNT; g++) every |= 1u << xgamesim_mgame(g);
    if ((gamedata_open(gp, every) & every) != every) {
        fprintf(stderr, "xgamesim: SKIP (--throw needs every game's data)\n");
        return 77;
    }
    if (matrix) return matrix_main(atk, vic, dirs, stage, quick);
    if (!table) {
        int b = throw_pair(atk ? atk : "ssb64:mario", vic ? vic : "ultimate:mario", dirs, false);
        return b < 0 ? 1 : 0;
    }
    static const char *const kAtk[] = { "ssb64:mario", "ssb64:fox", "ssb64:donkey", "ssb64:kirby", "melee:mario", "brawl:mario", "sm4sh:mario", "ultimate:mario" };
    static const char *const kVic[] = { "ssb64:mario", "melee:mario", "brawl:mario", "sm4sh:mario", "ultimate:mario" };
    int bad = 0;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kAtk); i++) {
        if (atk && strcmp(atk, kAtk[i])) continue;
        for (u32 j = 0; j < SM_ARRAY_COUNT(kVic); j++) {
            if (vic && strcmp(vic, kVic[j])) continue;
            int b = throw_pair(kAtk[i], kVic[j], dirs, check);
            bad += b < 0 ? 1 : b;
        }
    }
    if (check) printf("throw: %s\n", bad ? "FAIL" : "ok");
    return bad ? 1 : 0;
}
