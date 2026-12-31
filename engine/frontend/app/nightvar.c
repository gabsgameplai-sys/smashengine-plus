// nightvar.c — see nightvar.h.
#include "nightvar.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "nightrec.h"
#include "nightscene.h"
#include "nightterm.h"
#include "nighttv.h"
#include "sm_path.h"

static const char *const kKey[NV_COUNT] = { "picture", "scenes", "void", "ant", "rewind", "solitaire", "sphere", "flat", "shadow", "cutout", "netstats", "nearmiss", "streak", "hextv", "scenes_wire", "wire_closeup" };
static const char *const kName[NV_COUNT] = {
    "still picture (fighters over an image)", "scenes (replayed clips, a following camera)", "the void (the camera turned off the stage)",
    "ant's view (from the ground, looking up)", "rewind (the match backwards, fast)", "solitaire (the fighters' trails, never cleared)",
    "light sphere (the pose lit from inside)", "flat (straight on, no perspective, the stage without its background)",
    "shadow (the pose's shadow on the floor, seen from above)",
    "cutout (stills at dynamic angles, the fighters flat paper cutouts)",
    "netstats (netplay only: everyone's connection stats, a terminal)",
    "near miss (scenes of the moves that came closest without landing)",
    "streak (3 wins in a row with the same character)",
    "hex TV (the experiment: a diagonal sweep builds a hexagonal TV of the fighters in line art; nighttv.h, $SM_NIGHT_HEXTV)",
    "scenes, wire look (the same clips and camera: thin wireframe of the fighters and stage under a canny edge pass; off by default)",
    "wire close-up (ten scenes of the match, the fighters in wireframe over black: hits, the victor, the victim shedding its limbs, dutch angles, an ant's view; the default since 2026-12-22; nightwcu.h)",
};
static const bool kBuilt[NV_COUNT] = { true, true, true, true, true, true, true, true, true, true, true, true, true, true, true, true };
static const f32 kDefWeight[NV_COUNT] = { 45.0F, 45.0F, 2.0F, 2.0F, 2.0F, 2.0F, 2.0F, 2.0F, 2.0F, 2.0F, 2.0F, 2.0F, 2.0F, 0.0F, 0.0F, 0.0F };

static NvVariation s_v[NV_COUNT];
static bool s_loaded;
static s32 s_force = -1;
// The default variation (nightvar.h "The default"): the file's top-level `default = "<key>"`; a file without the line means the built-in
// one, the wire close-up (2026-12-22); `default = "weights"` (or an unknown key) means none: the weighted draw.
#define NV_DEFAULT_BUILTIN NV_WIRECU
static s32 s_default = NV_DEFAULT_BUILTIN;

const char *nightvar_key(s32 v) { return v >= 0 && v < NV_COUNT ? kKey[v] : "?"; }
const char *nightvar_name(s32 v) { return v >= 0 && v < NV_COUNT ? kName[v] : "?"; }
bool nightvar_built(s32 v) { return v >= 0 && v < NV_COUNT && kBuilt[v]; }
bool nightvar_scenes_like(s32 v) { return v == NV_SCENES || v == NV_SCENESWIRE; }
bool nightvar_needs_log(s32 v) { return v == NV_SCENES || v == NV_SCENESWIRE || v == NV_VOID || v == NV_ANT || v == NV_REWIND || v == NV_SOLITAIRE || v == NV_FLAT || v == NV_CUTOUT || v == NV_NEARMISS || v == NV_WIRECU; }
bool nightvar_fullscreen(s32 v) { return v != NV_PICTURE && v != NV_SPHERE && v != NV_SHADOW && v >= 0 && v < NV_COUNT; }
void nightvar_force(s32 v) { s_force = v >= 0 && v < NV_COUNT ? v : -1; }
s32 nightvar_forced(void) { return s_force; }

static const char *path(void)
{
    static char b[1100];
    char d[1024];
    snprintf(b, sizeof b, "%s/variations.toml", sm_night_path("victory/night", d, sizeof d));   // (the night pack's: sm_path.h)
    return b;
}

// The file: a [section] per variation (its key), `weight = <n>` and `jingle = "<file>"` lines (each one it may play). Read by hand, as
// nightpool.c reads night.toml: the format is ours and fixed.
static void load(void)
{
    s_loaded = true;
    for (s32 v = 0; v < NV_COUNT; v++) memset(&s_v[v], 0, sizeof s_v[v]), s_v[v].weight = kDefWeight[v];
    s_default = NV_DEFAULT_BUILTIN;
    size_t n = 0;
    char *t = (char *)SDL_LoadFile(path(), &n);
    if (!t) return;
    s32 cur = -1;
    for (char *l = t; l && *l;) {
        char *e = strchr(l, '\n');
        if (e) *e = 0;
        while (*l == ' ' || *l == '\t') l++;
        if (*l == '[') {
            cur = -1;
            for (s32 v = 0; v < NV_COUNT; v++) {
                const size_t k = strlen(kKey[v]);
                if (!strncmp(l + 1, kKey[v], k) && l[1 + k] == ']') cur = v;
            }
        } else if (cur < 0 && !strncmp(l, "default", 7)) {   // (top level, before the sections)
            const char *q0 = strchr(l, '"'), *q1 = q0 ? strchr(q0 + 1, '"') : NULL;
            s_default = -1;
            for (s32 v = 0; q0 && q1 && v < NV_COUNT; v++)
                if ((size_t)(q1 - q0 - 1) == strlen(kKey[v]) && !strncmp(q0 + 1, kKey[v], (size_t)(q1 - q0 - 1))) s_default = v;
        } else if (cur >= 0 && !strncmp(l, "weight", 6)) {
            const char *eq = strchr(l, '=');
            if (eq) s_v[cur].weight = SDL_max(0.0F, (f32)atof(eq + 1));
        } else if (cur >= 0 && !strncmp(l, "jingle", 6)) {
            const char *q0 = strchr(l, '"'), *q1 = q0 ? strrchr(q0 + 1, '"') : NULL;
            NvVariation *V = &s_v[cur];
            if (q0 && q1 && q1 > q0 + 1 && (size_t)(q1 - q0 - 1) < NIGHT_NAME_MAX && V->njingles < NV_MAX_JINGLES)
                snprintf(V->jingles[V->njingles++], NIGHT_NAME_MAX, "%.*s", (int)(q1 - q0 - 1), q0 + 1);
        }
        l = e ? e + 1 : NULL;
    }
    SDL_free(t);
}

static void env_force(void)   // dev: $SM_NIGHT_VARIATION=<key> (every night screen that one, live play too)
{
    static bool done;
    if (done) return;
    done = true;
    const char *e = getenv("SM_NIGHT_VARIATION");
    if (e)
        for (s32 v = 0; v < NV_COUNT; v++)
            if (!strcmp(e, kKey[v])) s_force = v;
}

NvVariation *nightvar_get(s32 v)
{
    if (!s_loaded) load();
    return v >= 0 && v < NV_COUNT ? &s_v[v] : NULL;
}

void nightvar_save(void)
{
    if (!s_loaded) load();
    FILE *f = fopen(path(), "w");
    if (!f) {
        SDL_Log("nightvar: can't write %s", path());
        return;
    }
    fprintf(f, "# the night victory screen's variations (nightvar.c): how often each shows (its weight against the others; 0 never) and the\n"
               "# jingles it may play (none listed: any switched-on one; a name ending in * names every one it starts: \"song:victory_*\").\n"
               "# default: the variation every match shows when it can (its replay is there, nothing forces another); \"weights\": the draw\n"
               "\ndefault = \"%s\"\n", s_default >= 0 ? kKey[s_default] : "weights");
    for (s32 v = 0; v < NV_COUNT; v++) {
        fprintf(f, "\n[%s]\nweight = %g\n", kKey[v], (double)s_v[v].weight);
        for (s32 j = 0; j < s_v[v].njingles; j++) fprintf(f, "jingle = \"%s\"\n", s_v[v].jingles[j]);
    }
    fclose(f);
}

// A list entry names `name`: the same text, or a prefix of it ending in '*' ("song:victory_*": every library song whose id starts victory_)
static bool entry_names(const char *entry, const char *name)
{
    const size_t k = strlen(entry);
    return k && entry[k - 1] == '*' ? !strncmp(entry, name, k - 1) : !strcmp(entry, name);
}

bool nightvar_jingle_allowed(s32 v, const char *name)
{
    const NvVariation *V = nightvar_get(v);
    if (!V || !V->njingles) return true;
    for (s32 j = 0; j < V->njingles; j++)
        if (entry_names(V->jingles[j], name)) return true;
    return false;
}

bool nightvar_jingle_listed(s32 v, const char *name)
{
    const NvVariation *V = nightvar_get(v);
    for (s32 j = 0; V && j < V->njingles; j++)
        if (entry_names(V->jingles[j], name)) return true;
    return false;
}

// (an empty list means "any": allowing one of "any" lists every other switched-on jingle first, so the click narrows the set rather
// than leaving that one alone; disallowing the last listed one is refused, as it would mean "any" again)
void nightvar_set_jingle(s32 v, const char *name, bool allowed)
{
    NvVariation *V = nightvar_get(v);
    if (!V || strlen(name) >= NIGHT_NAME_MAX) return;
    if (!V->njingles) {
        if (allowed) return;
        static NightEntry e[NIGHT_MAX];
        const s32 n = nightpool_list(NIGHT_JINGLE, e, NIGHT_MAX);
        for (s32 i = 0; i < n && V->njingles < NV_MAX_JINGLES; i++)
            if (strcmp(e[i].name, name)) snprintf(V->jingles[V->njingles++], NIGHT_NAME_MAX, "%s", e[i].name);
        return;
    }
    // (unticking a name a wildcard covers: the wildcard becomes the names it covers now, the library's songs and the pool's files, less this one)
    for (s32 j = 0; !allowed && j < V->njingles; j++) {
        const size_t k = strlen(V->jingles[j]);
        if (!k || V->jingles[j][k - 1] != '*' || !entry_names(V->jingles[j], name)) continue;
        char pat[NIGHT_NAME_MAX];
        snprintf(pat, sizeof pat, "%s", V->jingles[j]);
        memmove(V->jingles[j], V->jingles[j + 1], (size_t)(V->njingles - j - 1) * NIGHT_NAME_MAX);
        V->njingles--, j--;
        const SongLib *lib = nightpool_songlib();
        for (s32 i = 0; lib && i < lib->nsongs && V->njingles < NV_MAX_JINGLES; i++) {
            char ref[NIGHT_NAME_MAX];
            snprintf(ref, sizeof ref, "song:%s", lib->songs[i].id);
            if (entry_names(pat, ref) && strcmp(ref, name)) snprintf(V->jingles[V->njingles++], NIGHT_NAME_MAX, "%s", ref);
        }
        static NightEntry e[NIGHT_MAX];
        const s32 n = nightpool_list(NIGHT_JINGLE, e, NIGHT_MAX);
        for (s32 i = 0; i < n && V->njingles < NV_MAX_JINGLES; i++)
            if (entry_names(pat, e[i].name) && strcmp(e[i].name, name)) snprintf(V->jingles[V->njingles++], NIGHT_NAME_MAX, "%s", e[i].name);
    }
    s32 at = -1;
    for (s32 j = 0; j < V->njingles; j++)
        if (!strcmp(V->jingles[j], name)) at = j;
    if (allowed && at < 0 && V->njingles < NV_MAX_JINGLES) snprintf(V->jingles[V->njingles++], NIGHT_NAME_MAX, "%s", name);
    if (!allowed && at >= 0 && V->njingles > 1) {
        for (s32 j = at; j + 1 < V->njingles; j++) memcpy(V->jingles[j], V->jingles[j + 1], NIGHT_NAME_MAX);
        V->njingles--;
    }
}

// scenes_ready: the scenes are built (nightscene_ready); log_ready: the match log is there (nightrec_ready), for the other replayed ones;
// miss_ready: the near-miss scenes are built (the same recorder, nightscene_source)
static bool ready_for(s32 v, bool scenes_ready, bool log_ready, bool miss_ready)
{
    return nightvar_scenes_like(v) ? scenes_ready : v == NV_NEARMISS ? miss_ready : nightvar_needs_log(v) ? log_ready : true;
}

// The conditions (nightvar.h "Conditions"): what the current room must be for a variation to show, from state both peers share. s NULL: the
// studio's table (no room): the netplay one counts as met, the streak (an event, taken outright) not.
bool nightvar_condition_ok(s32 v, const FSession *s)
{
    if (v == NV_NETSTATS) return !s || nightterm_netplay();
    if (v == NV_STREAK) return s && nightterm_streak(s, NULL, NULL);
    return true;
}

const char *nightvar_condition(s32 v)
{
    return v == NV_NETSTATS ? "(netplay only)" : v == NV_STREAK ? "(3 wins in a row, same character)" : "";
}

static bool can_show(s32 v, bool scenes_ready, bool log_ready, bool miss_ready, const FSession *s)
{
    const NvVariation *V = nightvar_get(v);
    return kBuilt[v] && V->weight > 0.0F && ready_for(v, scenes_ready, log_ready, miss_ready) && nightvar_condition_ok(v, s);
}

s32 nightvar_default(void)
{
    if (!s_loaded) load();
    return s_default;
}

void nightvar_set_default(s32 v)
{
    if (!s_loaded) load();
    s_default = v >= 0 && v < NV_COUNT ? v : -1;
}

// The default shows when it is built and ready and its condition holds (its weight doesn't matter: 0 keeps it out of the draw only)
static bool default_shows(bool scenes_ready, bool log_ready, bool miss_ready, const FSession *s)
{
    const s32 v = nightvar_default();
    return v >= 0 && kBuilt[v] && ready_for(v, scenes_ready, log_ready, miss_ready) && nightvar_condition_ok(v, s);
}

void nightvar_odds(bool replay_ready, f32 out[NV_COUNT])
{
    // (the streak takes the screen outright when it holds: it has no share of the weighted draw, the table shows 0; the default, nightvar_default,
    // takes every match it can show on before the draw: these are the draw's odds, for a match it can't)
    const bool r = replay_ready;
    f32 sum = 0.0F;
    for (s32 v = 0; v < NV_COUNT; v++) sum += v != NV_STREAK && can_show(v, r, r, r, NULL) ? s_v[v].weight : 0.0F;
    for (s32 v = 0; v < NV_COUNT; v++) out[v] = sum > 0.0F && v != NV_STREAK && can_show(v, r, r, r, NULL) ? 100.0F * s_v[v].weight / sum : 0.0F;
    if (sum <= 0.0F) out[NV_PICTURE] = 100.0F;
}

static u32 mix32(u32 x)
{
    x ^= x >> 16, x *= 0x7FEB352Du, x ^= x >> 15, x *= 0x846CA68Bu, x ^= x >> 16;
    return x;
}

// The weighted draw among the ones that can show (the readiness flags say which replayed ones are built).
static s32 draw(const FSession *s, bool ready, bool log, bool miss)
{
    // The default takes every night match, ready or not (the player, 2026-12-26: "it should always play the wire one now"): its screen
    // waits for its replay (nightwcu.c idles until nightrec_ready) instead of the draw giving the match to an older variation and its
    // jingle list (the bump songs). The streak and the weights below only count with `default = "weights"`.
    if (nightvar_default() >= 0 && kBuilt[nightvar_default()]) return nightvar_default();
    // an event outranks the weights: a streak (not disabled by weight 0) takes the screen (nightterm.h)
    if (can_show(NV_STREAK, ready, log, miss, s)) return NV_STREAK;
    if (default_shows(ready, log, miss, s)) return s_default;   // (the default: every match it can show on; the weights are its fallback)
    f32 sum = 0.0F;
    for (s32 v = 0; v < NV_COUNT; v++) sum += v != NV_STREAK && can_show(v, ready, log, miss, s) ? s_v[v].weight : 0.0F;
    if (sum <= 0.0F) return NV_PICTURE;
    const u32 h = mix32(s->st.seed * 0x9E3779B1u ^ mix32(s->st.match_count + 11u) ^ mix32(nightpool_reroll_count() * 0x27D4EB2Fu + 5u) ^ 0x5A17C0DEu);
    f32 x = (f32)(h >> 8) / 16777216.0F * sum;
    for (s32 v = 0; v < NV_COUNT; v++) {
        if (v == NV_STREAK || !can_show(v, ready, log, miss, s)) continue;
        if (x < s_v[v].weight) return v;
        x -= s_v[v].weight;
    }
    return NV_PICTURE;
}

s32 nightvar_pick_ideal(const FSession *s)
{
    env_force();
    if (s_force >= 0) return s_force;
    if (s && nighttv_enabled()) return NV_HEXTV;   // (the experiment's switch outranks the weights: nighttv.h)
    return s ? draw(s, true, true, true) : NV_PICTURE;
}

static s32 pick_now(const FSession *s)
{
    env_force();
    const bool scn = nightscene_ready() > 0 && nightscene_source() == NS_SRC_SCENES, miss = nightscene_ready() > 0 && nightscene_source() == NS_SRC_NEARMISS;
    const bool log = nightrec_ready(s);
    if (s_force >= 0) return kBuilt[s_force] && ready_for(s_force, scn, log, miss) ? s_force : NV_PICTURE;
    if (!s) return NV_PICTURE;
    if (nighttv_enabled()) return NV_HEXTV;   // (the experiment's switch outranks the weights: nighttv.h)
    return draw(s, scn, log, miss);
}

// Latched once the results screen is up: a replayed variation that becomes ready after it opened (a slow near-miss scan, a late scene
// build) doesn't take the screen over mid-show, and the jingle (picked on the results' first ticks) stays the variation's own.
s32 nightvar_pick(const FSession *s)
{
    static struct { bool on; u32 seed, match, reroll; s32 force, v; } latch;
    if (!s || s->st.phase != SESSION_RESULTS) return latch.on = false, pick_now(s);
    env_force();
    if (latch.on && latch.seed == s->st.seed && latch.match == s->st.match_count && latch.reroll == nightpool_reroll_count() && latch.force == s_force)
        return latch.v;
    const s32 v = pick_now(s);
    latch.on = true, latch.seed = s->st.seed, latch.match = s->st.match_count, latch.reroll = nightpool_reroll_count(), latch.force = s_force, latch.v = v;
    return v;
}
