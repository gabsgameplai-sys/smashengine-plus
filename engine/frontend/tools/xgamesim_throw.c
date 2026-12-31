// xgamesim --throw: a grab, a pummel and each throw, same-game and cross-game, and what the held fighter shows meanwhile.
//
// A grabber (port 0) and a victim (port 1) stand close on Brawl's Final Destination. The grabber grabs (Z, then Z+A: SSB64's
// grab is A with Z held), holds, pummels once, then throws in one direction (forward, back, up, down; SSB64 has forward and
// back only). Every tick from the grab to the victim's launch is sorted into a phase (held, throw: the grabber is in its
// throw, launched: the release's hit) and the victim's state class, status and motion are kept.
//
//   xgamesim --throw [--atk GAME:FIGHTER] [--vic GAME:FIGHTER] [--dirs f,b,hi,lw] [--table] [--check] [-v]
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

#define THROW_TICKS 260
#define PHASE_SEEN 6

enum { PH_HELD, PH_THROW, PH_N };
static const char *const kPhase[PH_N] = { "held", "throw" };
typedef struct ThrowDir { const char *name; s8 sx, sy; } ThrowDir;
static const ThrowDir kDirs[] = { { "f", 127, 0 }, { "b", -127, 0 }, { "hi", 0, 127 }, { "lw", 0, -127 } };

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
} ThrowRun;

static Sim s_tsim;
static bool s_verbose;
static const char *s_stage = "brawl:FINAL";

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

static bool throw_run(MatchAssets *a, s32 achr, s32 vchr, f32 dist, const ThrowDir *d, ThrowRun *r)
{
    memset(r, 0, sizeof *r);
    r->grab_t = r->throw_t = r->launch_t = -1;
    sim_init(&s_tsim, a, 1, SM_MAX_ENTITIES);
    SimSlot slots[2] = { { (CharId)achr, 0 }, { (CharId)vchr, 1 } };
    if (!sim_start_match(&s_tsim, slots, 2)) return false;
    World *w = &s_tsim.world;
    SmPad pads[2] = { { 0 }, { 0 } };
    for (s32 t = 0; t < 30; t++) sim_step_pads(&s_tsim, pads, 2);
    Entity *at = port_fighter(w, 0), *vi = port_fighter(w, 1);
    if (!at || !vi) return false;
    f32 sa = cscale(w, at), sv = cscale(w, vi), fy = at->posture.pos.y * sa;
    if (!sim_place_body(&s_tsim, at, -dist * 0.5F / sa, (fy + 2.0F) / sa, 1)) return false;
    if (!sim_place_body(&s_tsim, vi, dist * 0.5F / sv, (fy + 2.0F) / sv, -1)) return false;
    for (s32 t = 0; t < 20; t++) sim_step_pads(&s_tsim, pads, 2);
    vi = port_fighter(w, 1);
    vi->fighter.percent = 30.0F;
    s32 throw_press = -1;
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
        pads[0] = pa, pads[1] = (SmPad){ 0 };
        sim_step_pads(&s_tsim, pads, 2);
        at = port_fighter(w, 0), vi = port_fighter(w, 1);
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
        bool thr = throwing(w, at);
        if (thr && r->throw_t < 0) r->throw_t = t, r->threw = true;
        // the release: the victim launched (its throw's hit) or let go
        if (!held) {
            u8 c = klass(w, vi);
            char nb[16];
            if (!r->launched) {
                r->launched = c == SM_SC_DAMAGE || c == SM_SC_DAMAGE_FLY || c == SM_SC_THROWN;
                r->launch_t = t;
                snprintf(r->after, sizeof r->after, "%s/%s", split_class_name(c), sname(w, vi, nb, sizeof nb));
            }
            break;
        }
        s32 ph = r->throw_t >= 0 ? PH_THROW : PH_HELD;
        u8 c = klass(w, vi);
        FuzzPose ps;
        pose_of(w, vi, &ps);
        char nb[16], what[64];
        snprintf(what, sizeof what, "%s/%s m%d", split_class_name(c), sname(w, vi, nb, sizeof nb), ps.motion);
        see(r, ph, what);
        const u8 want = ph == PH_HELD ? SM_SC_CAPTURE : SM_SC_THROWN;
        // (the throw's first tick may still show the captured pose: the thrower's own game sets its victim's thrown status in the
        // throw's own first frame, after the victim's step)
        const bool grace = ph == PH_THROW && t == r->throw_t && c == SM_SC_CAPTURE;
        // (a thrower's own thrown statuses its game classes as captures: SSB64's ThrownMarioB, ThrownDonkeyF)
        const bool thrown_named = ph == PH_THROW && (strstr(what, "hrown") || strstr(what, "HROWN"));
        if (c != want && !grace && !thrown_named) {
            if (!r->bad_class[ph]++) snprintf(r->first_bad[ph], sizeof r->first_bad[ph], "t+%d %s", t - r->grab_t, what);
        }
        if (ps.clip_missing) r->missing[ph]++;
        r->ticks[ph]++;
        if (player_body_hidden(w, vi)) r->hidden[ph]++;
        if (s_verbose) {
            char gb[16];
            printf("    t%3d %-5s atk %-22s vic %s f%.1f%s\n", t - r->grab_t, kPhase[ph], sname(w, at, gb, sizeof gb), what, (double)ps.frame,
                   ps.clip_missing ? " NO-CLIP" : "");
        }
    }
    if (s_verbose) printf("    (run over: grab at %d, throw at %d)\n", r->grab_t, r->throw_t);
    return true;
}

// The pairs --check leaves out past the hold, and why (research/crossgame.md section 12.7)
static const char *known(const char *an, const char *vn, const char *dir)
{
    const bool same = !strncmp(an, vn, strchr(an, ':') - an + 1);
    if (!strcmp(an, "ssb64:donkey") && !strcmp(dir, "f"))
        return same ? "Donkey Kong's forward throw is the cargo carry, whose throws this check doesn't drive"
                    : "Donkey Kong's cargo carry isn't across games: the pickup lets another game's fighter go";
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
    if (!xgamesim_stage(s_stage, &key.stage_game, &key.stage)) return -1;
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
    int bad = 0;
    for (u32 di = 0; di < SM_ARRAY_COUNT(kDirs); di++) {
        const ThrowDir *d = &kDirs[di];
        if (dirs && !strstr(dirs, d->name)) continue;
        if (ag == SM_GAME_SSB64 && d->sy != 0) continue;   // (SSB64: forward and back only)
        ThrowRun r;
        bool ok = false;
        static const f32 kDist[] = { 10.0F, 6.0F, 14.0F, 18.0F };
        for (u32 k = 0; k < SM_ARRAY_COUNT(kDist) && !ok; k++) ok = throw_run(a, achr, vchr, kDist[k], d, &r) && r.grabbed;
        if (!ok) {
            printf("  %-16s %-16s %-2s no grab\n", an, vn, d->name);
            if (check) printf("throw: FAIL %s on %s %s: no grab\n", an, vn, d->name), bad++;
            continue;
        }
        char held[400], thr[400];
        seen_str(&r, PH_HELD, held, sizeof held);
        seen_str(&r, PH_THROW, thr, sizeof thr);
        char hid[64] = "";
        if (r.hidden[PH_HELD] || r.hidden[PH_THROW]) snprintf(hid, sizeof hid, " (not drawn: held %d/%d, throw %d/%d)", r.hidden[PH_HELD], r.ticks[PH_HELD], r.hidden[PH_THROW], r.ticks[PH_THROW]);
        printf("  %-16s %-16s %-2s held %s | throw %s | -> %s%s\n", an, vn, d->name, held, thr, r.launched ? r.after : "NOT LAUNCHED", hid);
        if (!check) continue;
        const char *why = known(an, vn, d->name);
        if (why) {
            printf("  (known: %s)\n", why);
            if (r.bad_class[PH_HELD]) printf("throw: FAIL %s on %s %s: held out of a captured state %d ticks (first %s)\n", an, vn, d->name, r.bad_class[PH_HELD], r.first_bad[PH_HELD]), bad++;
            continue;
        }
        if (r.bad_class[PH_HELD]) printf("throw: FAIL %s on %s %s: held out of a captured state %d ticks (first %s)\n", an, vn, d->name, r.bad_class[PH_HELD], r.first_bad[PH_HELD]), bad++;
        if (!r.threw) printf("throw: FAIL %s on %s %s: no throw seen\n", an, vn, d->name), bad++;
        else if (r.bad_class[PH_THROW]) printf("throw: FAIL %s on %s %s: thrown out of a thrown state %d ticks (first %s)\n", an, vn, d->name, r.bad_class[PH_THROW], r.first_bad[PH_THROW]), bad++;
        for (s32 ph = 0; ph < PH_N; ph++)
            if (r.missing[ph]) printf("throw: FAIL %s on %s %s: %s on a motion without a clip %d ticks\n", an, vn, d->name, kPhase[ph], r.missing[ph]), bad++;
        if (!r.launched) printf("throw: FAIL %s on %s %s: not launched (%s)\n", an, vn, d->name, r.after), bad++;
    }
    match_assets_free(a);
    free(a);
    return bad;
}

int xgamesim_throw_main(int argc, char **argv, GameDataPaths *gp)
{
    const char *atk = NULL, *vic = NULL, *dirs = NULL;
    bool check = false, table = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--atk") && i + 1 < argc) atk = argv[++i];
        else if (!strcmp(argv[i], "--vic") && i + 1 < argc) vic = argv[++i];
        else if (!strcmp(argv[i], "--dirs") && i + 1 < argc) dirs = argv[++i];
        else if (!strcmp(argv[i], "--check")) check = table = true;
        else if (!strcmp(argv[i], "--table")) table = true;
        else if (!strcmp(argv[i], "-v")) s_verbose = true;
        else if (!strcmp(argv[i], "--stage") && i + 1 < argc) s_stage = argv[++i];
    }
    u32 every = 0;
    for (s32 g = 1; g < SM_GAME_COUNT; g++) every |= 1u << xgamesim_mgame(g);
    if ((gamedata_open(gp, every) & every) != every) {
        fprintf(stderr, "xgamesim: SKIP (--throw needs every game's data)\n");
        return 77;
    }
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
