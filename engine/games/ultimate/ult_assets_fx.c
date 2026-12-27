// ult_assets_fx.c — the effect part of Ultimate's asset catalogue: see ult_assets_fx.h and research/assets.md "Ultimate", "Effects".
// Render side (ultimaterender), never linked into the sim.
#include "ult_assets_fx.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_cache.h"
#include "ult_eff.h"
#include "ult_fs.h"
#include "ult_hash.h"

#define ASSET_NOTE_U_FX 320   // (UltAsset.note)

// --- small helpers ------------------------------------------------------------------------------------------------------------

static void trim(char *s)
{
    size_t n = strlen(s);
    while (n && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = 0;
    size_t i = 0;
    while (s[i] == ' ' || s[i] == '\t') i++;
    if (i) memmove(s, s + i, n - i + 1);
}

static int split(char *line, char **f, int max)   // " | "-separated fields, trimmed
{
    int n = 0;
    char *p = line;
    while (n < max) {
        char *bar = strstr(p, " | ");
        f[n++] = p;
        if (!bar || n == max) break;
        *bar = 0;
        p = bar + 3;
    }
    for (int i = 0; i < n; i++) trim(f[i]);
    return n;
}

static void append(char *dst, size_t n, const char *s)
{
    size_t l = strlen(dst);
    if (l + 1 >= n || !s[0]) return;
    snprintf(dst + l, n - l, "%s%s", l ? "; " : "", s);
}

// A string pool: each string once, by index.
typedef struct Pool { char **s; u32 n, cap; } Pool;
static u32 pool_add(Pool *p, const char *s)
{
    for (u32 i = p->n; i > 0 && i + 64 > p->n; i--)   // (the last few: runs of the same module / agent / call)
        if (!strcmp(p->s[i - 1], s)) return i - 1;
    if (p->n == p->cap) p->cap = p->cap ? p->cap * 2 : 256, p->s = realloc(p->s, sizeof *p->s * p->cap);
    p->s[p->n] = strdup(s);
    return p->n++;
}
static void pool_free(Pool *p)
{
    for (u32 i = 0; i < p->n; i++) free(p->s[i]);
    free(p->s);
    memset(p, 0, sizeof *p);
}

// u64 -> u32, open addressing (key 0 is never stored: a hash40 has a length)
typedef struct Map { u64 *k; u32 *v; u32 cap, n; } Map;
static void map_put(Map *m, u64 k, u32 v);
static u32 *map_slot(Map *m, u64 k, bool add)
{
    if (add && (m->n + 1) * 2 > m->cap) {
        Map o = *m;
        m->cap = o.cap ? o.cap * 2 : 1024, m->n = 0;
        m->k = calloc(m->cap, sizeof *m->k), m->v = calloc(m->cap, sizeof *m->v);
        for (u32 i = 0; i < o.cap; i++)
            if (o.k[i]) map_put(m, o.k[i], o.v[i]);
        free(o.k), free(o.v);
    }
    if (!m->cap) return NULL;
    u32 i = (u32)((k * 0x9E3779B97F4A7C15ull) >> 32) & (m->cap - 1);
    while (m->k[i] && m->k[i] != k) i = (i + 1) & (m->cap - 1);
    if (!m->k[i]) {
        if (!add) return NULL;
        m->k[i] = k, m->v[i] = 0, m->n++;
    }
    return &m->v[i];
}
static void map_put(Map *m, u64 k, u32 v) { *map_slot(m, k, true) = v; }
static void map_free(Map *m)
{
    free(m->k), free(m->v);
    memset(m, 0, sizeof *m);
}

// --- the role files -----------------------------------------------------------------------------------------------------------

typedef struct FxFighter { char kind[24], name[48], sp[5][64]; } FxFighter;
typedef struct Owner { char pkg[48], group[24], name[64], what[160]; } Owner;
typedef struct Native { u64 h; char where[96]; } Native;

typedef struct Ctx {
    const UltFxIn *in;
    FxFighter *ft;
    u32 nft;
    Owner *ow;
    u32 now;
    Native *nat;
    u32 nnat, cnat;
    // the scripts' requests
    Pool mods, agents, calls, names;
    struct Spawn { u32 next, mod, agent, call, name; u64 script; } *sp;   // name: names index + 1, 0 not resolved
    u32 nsp, csp;
    Map by_handle;   // handle hash40 -> first spawn + 1
    Map script_name; // a script's hash40 -> names index + 1 (0: wanted, not found yet)
    Map agent_name;  // an agent's hash40 (an article: "mario_fireball") -> names index + 1
    UltFxStats *st;
} Ctx;

static void roles_read(Ctx *c)
{
    const char *const kFiles[] = { "fighters.roles", "effects.roles", "effects_native.roles" };
    for (u32 fi = 0; fi < 3; fi++) {
        char path[1200], line[1200];
        snprintf(path, sizeof path, "%s/%s", c->in->roles_dir, kFiles[fi]);
        FILE *f = fopen(path, "r");
        if (!f) continue;
        while (fgets(line, sizeof line, f)) {
            trim(line);
            if (!line[0] || line[0] == '#') continue;
            char *v[8];
            int n = split(line, v, 8);
            if (!strncmp(v[0], "fighter ", 8) && n >= 2) {
                c->ft = realloc(c->ft, sizeof *c->ft * (c->nft + 1));
                FxFighter *x = &c->ft[c->nft++];
                memset(x, 0, sizeof *x);
                snprintf(x->kind, sizeof x->kind, "%s", v[0] + 8), trim(x->kind);
                snprintf(x->name, sizeof x->name, "%s", v[1]);
                for (int k = 0; k < 5 && 2 + k < n; k++)
                    if (strcmp(v[2 + k], "-")) snprintf(x->sp[k], sizeof x->sp[k], "%s", v[2 + k]);
            } else if (!strncmp(v[0], "fxowner ", 8) && n >= 4) {
                c->ow = realloc(c->ow, sizeof *c->ow * (c->now + 1));
                Owner *o = &c->ow[c->now++];
                memset(o, 0, sizeof *o);
                snprintf(o->pkg, sizeof o->pkg, "%s", v[0] + 8), trim(o->pkg);
                snprintf(o->group, sizeof o->group, "%s", v[1]);
                snprintf(o->name, sizeof o->name, "%s", v[2]);
                snprintf(o->what, sizeof o->what, "%s", v[3]);
            } else if (!strncmp(v[0], "fxnative ", 9) && n >= 2) {
                if (c->nnat == c->cnat) c->cnat = c->cnat ? c->cnat * 2 : 256, c->nat = realloc(c->nat, sizeof *c->nat * c->cnat);
                Native *x = &c->nat[c->nnat++];
                char nm[80];
                snprintf(nm, sizeof nm, "%s", v[0] + 9), trim(nm);
                x->h = ult_hash40(nm);
                snprintf(x->where, sizeof x->where, "%s", v[1]);
            }
        }
        fclose(f);
    }
}

static const FxFighter *fighter_of(const Ctx *c, const char *kind)
{
    for (u32 i = 0; i < c->nft; i++)
        if (!strcmp(c->ft[i].kind, kind)) return &c->ft[i];
    return NULL;
}

static const Native *native_of(const Ctx *c, u64 h)
{
    for (u32 i = 0; i < c->nnat; i++)
        if (c->nat[i].h == h) return &c->nat[i];
    return NULL;
}

// --- the move scripts' requests (cache/ultimate/acmd/*.acmd) ----------------------------------------------------------------------

// A call that starts an effect by its handle (its first argument): the EFFECT* macros but the ones that stop, detach or change one,
// FOOT_EFFECT / LANDING_EFFECT / DOWN_EFFECT, EffectModule::req*.
static bool spawn_call(const char *name)
{
    if (!strncmp(name, "EffectModule::req", 17)) return true;
    if (strncmp(name, "macros::", 8)) return false;
    const char *m = name + 8;
    if (!strstr(m, "EFFECT")) return false;
    static const char *const kNot[] = { "_OFF", "DETACH", "LAST_EFFECT", "REMOVE", "KILL", "HIDING", "SET_", "VISIBLE" };
    for (size_t i = 0; i < sizeof kNot / sizeof kNot[0]; i++)
        if (strstr(m, kNot[i])) return false;
    return true;
}

static const char *acmd_dir(void)
{
    const char *e = getenv("ULT_ACMD_DIR");
    return e && *e ? e : sm_cache_default_dir(7, "ultimate/acmd");
}

static int cmp_cstr(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static void scripts_read(Ctx *c)
{
    const char *dir = acmd_dir();
    DIR *dd = opendir(dir);
    if (!dd) return;
    char **files = NULL;
    u32 nf = 0;
    struct dirent *de;
    while ((de = readdir(dd))) {
        size_t l = strlen(de->d_name);
        if (l > 5 && !strcmp(de->d_name + l - 5, ".acmd")) files = realloc(files, sizeof *files * (nf + 1)), files[nf++] = strdup(de->d_name);
    }
    closedir(dd);
    if (nf) qsort(files, nf, sizeof *files, cmp_cstr);
    char line[4096];
    for (u32 i = 0; i < nf; i++) {
        char path[1400], mod[64];
        snprintf(path, sizeof path, "%s/%s", dir, files[i]);
        snprintf(mod, sizeof mod, "%.*s", (int)(strlen(files[i]) - 5), files[i]);
        FILE *f = fopen(path, "r");
        if (!f) continue;
        u32 mi = pool_add(&c->mods, mod), agent = 0;
        bool on = false;
        u64 script = 0;
        u32 sname = 0;
        while (fgets(line, sizeof line, f)) {
            if (!strncmp(line, "script ", 7)) {   // script <category> <name|hash> <hash> <agent> <address>
                char cat[32], name[128], hs[32], ag[96];
                on = sscanf(line, "script %31s %127s %31s %95s", cat, name, hs, ag) == 4 && !strncmp(cat, "effect", 6);
                if (!on) continue;
                c->st->scripts++;
                script = strtoull(hs, NULL, 16);
                agent = pool_add(&c->agents, ag);
                if (!strncmp(ag, "0x", 2)) (void)map_slot(&c->agent_name, strtoull(ag, NULL, 16), true);
                sname = 0;
                if (strncmp(name, "0x", 2)) sname = pool_add(&c->names, name) + 1;
                else (void)map_slot(&c->script_name, script, true);
                continue;
            }
            if (!on) continue;
            const char *cl = strstr(line, " call ");
            if (!cl) continue;
            char call[96];
            if (sscanf(cl + 6, "%95s", call) != 1 || !spawn_call(call)) continue;
            const char *h = strstr(cl, " self h:0x");
            if (!h) continue;
            u64 hh = strtoull(h + 8, NULL, 16);
            if (!hh) continue;
            c->st->spawn_calls++;
            // one record per (handle, module, agent, script)
            u32 *head = map_slot(&c->by_handle, hh, true);
            bool dup = false;
            for (u32 s = *head; s && !dup; s = c->sp[s - 1].next)
                dup = c->sp[s - 1].mod == mi && c->sp[s - 1].agent == agent && c->sp[s - 1].script == script;
            if (dup) continue;
            if (c->nsp == c->csp) c->csp = c->csp ? c->csp * 2 : 4096, c->sp = realloc(c->sp, sizeof *c->sp * c->csp);
            struct Spawn *sp = &c->sp[c->nsp++];
            sp->mod = mi, sp->agent = agent, sp->call = pool_add(&c->calls, call), sp->name = sname, sp->script = script;
            sp->next = *head;
            head = map_slot(&c->by_handle, hh, false);   // (the map may have grown)
            *head = c->nsp;
        }
        fclose(f);
    }
    for (u32 i = 0; i < nf; i++) free(files[i]);
    free(files);
}

// The scripts' names: the compiled modules keep only their hash40, so each wanted hash is looked up among candidates made of the label
// lists' words (ParamLabels.csv's labels, the archive list's names, its animation files' names without their "c00" / "a00" prefix:
// "c00attackairf.nuanmb" -> "attackairf"), each as "effect_<word>" and with its underscores dropped. A name is a label for a hash we
// have (re-hashed here), never a guess at a value.
static void try_name(Ctx *c, const char *w)
{
    char a[160], b[160];
    for (int v = 0; v < 2; v++) {
        size_t o = 0;
        o = (size_t)snprintf(a, sizeof a, "effect_");
        for (const char *p = w; *p && o + 1 < sizeof a; p++)
            if (!(v && *p == '_')) a[o++] = (char)tolower((unsigned char)*p);
        a[o] = 0;
        u32 *s = map_slot(&c->script_name, ult_hash40(a), false);
        if (s && !*s) *s = pool_add(&c->names, a) + 1;
        if (!v && !strchr(w, '_')) break;
        (void)b;
    }
}

static void script_names(Ctx *c)
{
    if (!c->script_name.n && !c->agent_name.n) return;
    char line[700];
    FILE *f = fopen(c->in->labels, "r");
    if (f) {
        while (fgets(line, sizeof line, f)) {
            trim(line);
            if (!line[0]) continue;
            size_t n = strlen(line);
            if (n > 7 && !strcmp(line + n - 7, ".nuanmb") && !strchr(line, '/')) {
                line[n - 7] = 0;
                if (isalpha((unsigned char)line[0]) && isdigit((unsigned char)line[1]) && isdigit((unsigned char)line[2])) try_name(c, line + 3);
                try_name(c, line);
                continue;
            }
            char f[48], k[16], x[64];   // an article's agent: fighter/<f>/model|motion/<x> -> "<f>_<x>"
            if (c->agent_name.n && sscanf(line, "fighter/%47[^/]/%15[^/]/%63[^/]", f, k, x) == 3 && (!strcmp(k, "model") || !strcmp(k, "motion"))) {
                char an[120];
                snprintf(an, sizeof an, "%s_%s", f, x);
                u32 *s = map_slot(&c->agent_name, ult_hash40(an), false);
                if (s && !*s) *s = pool_add(&c->names, an) + 1;
            }
            for (char *t = strtok(line, "/."); t; t = strtok(NULL, "/.")) try_name(c, t);
        }
        fclose(f);
    }
    char pl[1200];
    snprintf(pl, sizeof pl, "%s", c->in->labels);
    char *sl = strrchr(pl, '/');
    if (sl) snprintf(sl + 1, sizeof pl - (size_t)(sl + 1 - pl), "ParamLabels.csv");
    f = sl ? fopen(pl, "r") : NULL;
    if (f) {
        while (fgets(line, sizeof line, f)) {
            trim(line);
            char *comma = strchr(line, ',');
            if (comma && comma[1]) try_name(c, comma + 1);
        }
        fclose(f);
    }
    for (u32 i = 0; i < c->agents.n; i++) {   // (the articles' agents by name)
        u32 *s = !strncmp(c->agents.s[i], "0x", 2) ? map_slot(&c->agent_name, strtoull(c->agents.s[i], NULL, 16), false) : NULL;
        if (s && *s) free(c->agents.s[i]), c->agents.s[i] = strdup(c->names.s[*s - 1]);
    }
    for (u32 i = 0; i < c->nsp; i++)
        if (!c->sp[i].name) {
            u32 *s = map_slot(&c->script_name, c->sp[i].script, false);
            if (s && *s) c->sp[i].name = *s;
        }
}

// --- what a handle is -----------------------------------------------------------------------------------------------------------

// A move script's name -> the part of the fighter it belongs to ("effect_attackairf" -> "forward air"; the specials by their names).
static void move_of(const FxFighter *ft, const char *script, char *out, size_t n)
{
    char low[128];
    size_t o = 0;
    for (const char *q = !strncmp(script, "effect_", 7) ? script + 7 : script; *q && o + 1 < sizeof low; q++) low[o++] = (char)tolower((unsigned char)*q);
    low[o] = 0;
    const char *s = low;
    static const char *const kSp[5] = { "neutral special", "side special", "up special", "down special", "Final Smash" };
    if (strstr(s, "final") || !strncmp(s, "visualscene", 11)) {   // (the Final Smash's own scripts, its cinematic scenes, the shared module's BG<Fighter>Final)
        if (ft && ft->sp[4][0]) snprintf(out, n, "%s (%s)", kSp[4], ft->sp[4]);
        else snprintf(out, n, "%s", kSp[4]);
        return;
    }
    static const struct { const char *p, *what; s8 sp; } k[] = {
        { "attack100", "jab (rapid)", -1 },  { "attack1", "jab", -1 },           { "attackdash", "dash attack", -1 },
        { "attacks3", "forward tilt", -1 },  { "attackhi3", "up tilt", -1 },      { "attacklw3", "down tilt", -1 },
        { "attacks4", "forward smash", -1 }, { "attackhi4", "up smash", -1 },     { "attacklw4", "down smash", -1 },
        { "attackairn", "neutral air", -1 }, { "attackairf", "forward air", -1 }, { "attackairb", "back air", -1 },
        { "attackairhi", "up air", -1 },     { "attackairlw", "down air", -1 },   { "attackair", "aerials", -1 },
        { "specialairn", NULL, 0 },          { "specialn", NULL, 0 },             { "specialairs", NULL, 1 },
        { "specials", NULL, 1 },             { "specialairhi", NULL, 2 },         { "specialhi", NULL, 2 },
        { "specialairlw", NULL, 3 },         { "speciallw", NULL, 3 },            { "final", NULL, 4 },
        { "catch", "grab", -1 },             { "thrown", "being thrown", -1 },    { "throw", "throws", -1 },
        { "appeal", "taunts", -1 },          { "win", "victory poses", -1 },      { "lose", "results screen", -1 },
        { "entry", "entrance", -1 },         { "cliff", "ledge", -1 },            { "escape", "dodges", -1 },
        { "guard", "shield", -1 },           { "passive", "tech", -1 },           { "down", "knockdown and getup", -1 },
        { "damage", "damage", -1 },          { "dead", "KO", -1 },                { "rebirth", "respawn", -1 },
        { "item", "items", -1 },             { "swallowed", "being inhaled", -1 }, { "wait", "idle", -1 },
        { "landing", "movement", -1 },       { "jump", "movement", -1 },          { "run", "movement", -1 },
        { "dash", "movement", -1 },          { "walk", "movement", -1 },          { "turn", "movement", -1 },
        { "squat", "movement", -1 },         { "fall", "movement", -1 },          { "swim", "movement", -1 },
        { "ladder", "movement", -1 },        { "glide", "movement", -1 },         { "furafura", "dizzy", -1 },
        { "slipattack", "knockdown and getup", -1 }, { "bossentry", "entrance", -1 }, { "aircatch", "grab", -1 },
        { "superspecial", "other specials", -1 }, { "bg", "screen backgrounds", -1 },
        { "attack", "other attacks", -1 },   { "special", "other specials", -1 },
    };
    for (size_t i = 0; i < sizeof k / sizeof k[0]; i++) {
        if (strncmp(s, k[i].p, strlen(k[i].p))) continue;
        if (k[i].sp < 0) snprintf(out, n, "%s", k[i].what);
        else if (ft && ft->sp[k[i].sp][0]) snprintf(out, n, "%s (%s)", kSp[k[i].sp], ft->sp[k[i].sp]);
        else snprintf(out, n, "%s", kSp[k[i].sp]);
        return;
    }
    snprintf(out, n, "other actions");
}

// The kind a handle's own name gives (the game's names: SYS_HIT_FIRE, SYS_LANDING_SMOKE, ASHLEY_AURA ...), "" none. `common`: ef_common's
// finer split first.
static const char *kind_of_name(const char *name, bool common)
{
    char u[ULT_EFF_NAME + 2];
    snprintf(u, sizeof u, "_%s", name);
    static const struct { const char *tok, *kind; } kCommon[] = {
        { "_HIT_", "hit sparks" },          { "_DAMAGE_", "damage states" },       { "_SHIELD", "shield" },
        { "_GUARD", "shield" },             { "_COUNTERACT", "shield" },           { "_DEAD", "KO and launch" },
        { "_FLYROLL", "KO and launch" },    { "_VECTOR", "KO and launch" },        { "_CROWN", "knockdown" },
        { "_NOPASSIVE", "knockdown" },      { "_QUAKE", "knockdown" },             { "_MERIKOMI", "buried" },
        { "_PASSIVE", "tech" },             { "_ATTACK_", "attack arcs and lines" }, { "_SPIN_WIND", "attack arcs and lines" },
        { "_SMASH_FLASH", "flashes" },      { "_FLASH", "flashes" },               { "_FINAL", "Final Smash" },
        { "_ITEM", "items, assists and Poke Balls" }, { "_ASSIST", "items, assists and Poke Balls" },
        { "_MBALL", "items, assists and Poke Balls" }, { "_MASTERBALL", "items, assists and Poke Balls" },
        { "_POKEMON", "items, assists and Poke Balls" }, { "_FLIES_UP", "items, assists and Poke Balls" },
        { "_EQUIP", "items, assists and Poke Balls" }, { "_STATUS_", "status boosts" }, { "_SPECIAL_", "status boosts" },
        { "_SPIRITS", "status boosts" },    { "_LEVEL_UP", "status boosts" },     { "_ZAKOMII", "status boosts" },
        { "_METAMON", "status boosts" },    { "_SPEEDBOOSTER", "status boosts" }, { "_MACHSTAMP", "status boosts" },
        { "_BG", "screen and background" }, { "_DIRECTION", "screen and background" }, { "_FINISHHIT", "screen and background" },
        { "_FIRSTPLACE", "screen and background" }, { "_AURA_DARK", "screen and background" }, { "_AURA_LIGHT", "screen and background" },
        { "_SPLASH", "water and floor materials" }, { "_RIPPLE", "water and floor materials" }, { "_DROWN", "water and floor materials" },
        { "_WATER_", "water and floor materials" }, { "_GRASS_", "water and floor materials" }, { "_ICE_LANDING", "water and floor materials" },
        { "_SAND_", "water and floor materials" }, { "_SOIL_", "water and floor materials" }, { "_MEMENTOES", "water and floor materials" },
        { "_SMOKE", "dust and smoke" },     { "_WHIRLWIND", "dust and smoke" },   { "_STEAM", "dust and smoke" },
        { "_CATCH", "grabs, ledge and jumps" }, { "_CLING", "grabs, ledge and jumps" }, { "_JUMP", "grabs, ledge and jumps" },
        { "_BOMB", "explosions and fire" }, { "_FLAME", "explosions and fire" },  { "_EXPLOSION", "explosions and fire" },
        { "_ICE", "states" },               { "_FREEZER", "states" },             { "_PIYO", "states" },
        { "_SLEEP", "states" },             { "_RECOVERY", "states" },            { "_REFLECTION", "states" },
        { "_ABSORPTION", "states" },        { "_MISFIRE", "states" },             { "_ERACE", "states" },
        { "_SCORE", "states" },             { "_HITSTOP", "states" },             { "_CLATTER", "states" },
        { "_SLIP", "states" },              { "_MUZZLE", "states" },              { "_S_JUMP", "states" },
        { "_STAGE_TEST", "test" },
    };
    static const struct { const char *tok, *kind; } kAny[] = {
        { "_HIT", "hits" },          { "_BULLET", "projectiles" },   { "_SHOT", "projectiles" },    { "_BEAM", "projectiles" },
        { "_MISSILE", "projectiles" }, { "_BALL", "projectiles" },   { "_ARROW", "projectiles" },   { "_TRACE", "trails" },
        { "_LOCUS", "trails" },      { "_SWORD", "trails" },         { "_LINE", "trails" },         { "_ARC", "trails" },
        { "_TRAIL", "trails" },      { "_BOMB", "explosions" },      { "_EXP", "explosions" },      { "_BREAK", "explosions" },
        { "_BURST", "explosions" },  { "_SMOKE", "dust and smoke" }, { "_DUST", "dust and smoke" }, { "_SAND", "dust and smoke" },
        { "_STEAM", "dust and smoke" }, { "_AURA", "auras and glows" }, { "_LIGHT", "auras and glows" }, { "_GLOW", "auras and glows" },
        { "_FLASH", "auras and glows" }, { "_SPARK", "auras and glows" }, { "_SHINE", "auras and glows" }, { "_STAR", "auras and glows" },
        { "_FIRE", "fire, water and wind" }, { "_FLAME", "fire, water and wind" }, { "_WATER", "fire, water and wind" },
        { "_WIND", "fire, water and wind" }, { "_TORNADO", "fire, water and wind" }, { "_THUNDER", "fire, water and wind" },
        { "_BG", "screen and background" }, { "_SCREEN", "screen and background" },
    };
    if (common)
        for (size_t i = 0; i < sizeof kCommon / sizeof kCommon[0]; i++)
            if (strstr(u, kCommon[i].tok)) return kCommon[i].kind;
    for (size_t i = 0; i < sizeof kAny / sizeof kAny[0]; i++)
        if (strstr(u, kAny[i].tok)) return kAny[i].kind;
    return "";
}

// ef_item's handle -> the item kind its name starts with ("SYS_FIREFLOWER_SHOT" -> fireflower; SYS_ dropped, the words joined), -1 none.
static s32 item_of_name(const UltFxIn *in, const char *name)
{
    char w[ULT_EFF_NAME];
    size_t o = 0;
    const char *s = !strncmp(name, "SYS_", 4) ? name + 4 : name;
    for (; *s && o + 1 < sizeof w; s++)
        if (*s != '_') w[o++] = (char)tolower((unsigned char)*s);
    w[o] = 0;
    s32 best = -1;
    size_t bl = 0;
    for (u32 i = 0; i < in->nitems; i++) {
        size_t l = strlen(in->item_kind[i]);
        if (l >= 4 && l > bl && !strncmp(w, in->item_kind[i], l)) best = (s32)i, bl = l;
    }
    return best;
}

// --- the catalogue --------------------------------------------------------------------------------------------------------------

typedef struct Pkg { char kind[24], owner[48]; } Pkg;

// The requests of handle `h` a package `own` (a fighter's folder, NULL any) would make: the best one (the fighter's own body's named
// script first, then an article's, then any), and a summary of all for the note.
static const struct Spawn *spawns_of(const Ctx *c, u64 h, const char *own, char *sum, size_t n, u32 *count)
{
    const u32 *head = map_slot((Map *)&c->by_handle, h, false);
    const struct Spawn *best = NULL;
    int bs = -1;
    *count = 0;
    sum[0] = 0;
    char t[200];
    u32 shown = 0, mods = 0;
    const char *lastmod = NULL;
    for (u32 s = head ? *head : 0; s; s = c->sp[s - 1].next) {
        const struct Spawn *sp = &c->sp[s - 1];
        const char *mod = c->mods.s[sp->mod], *ag = c->agents.s[sp->agent];
        (*count)++;
        if (!lastmod || strcmp(lastmod, mod)) mods++, lastmod = mod;
        int score = 0;
        if (own && !strcmp(mod, own)) score += 4;
        if (own && (!strcmp(ag, own) || (!strncmp(ag, own, strlen(own)) && ag[strlen(own)] == '.'))) score += 2;
        if (sp->name) score += 1;
        if (score > bs) bs = score, best = sp;
        if (shown < 3) {
            char sn[48];
            if (sp->name) snprintf(sn, sizeof sn, "%s", c->names.s[sp->name - 1]);
            else snprintf(sn, sizeof sn, "script 0x%010llx", (unsigned long long)sp->script);
            snprintf(t, sizeof t, "%s%s%s %s", mod, strcmp(ag, mod) ? "/" : "", strcmp(ag, mod) ? ag : "", sn);
            append(sum, n, t);
            shown++;
        }
    }
    if (*count > shown) {
        snprintf(t, sizeof t, "%u more (%u module%s)", *count - shown, mods, mods == 1 ? "" : "s");
        append(sum, n, t);
    }
    return best;
}

static void one(Ctx *c, const Pkg *pk, const char *path, const UltEff *e, u32 k)
{
    const UltEffHandle *hd = &e->h[k];
    for (u32 j = 0; j < k; j++)   // (a name the package lists again: the game's lookup by name finds the first)
        if (!strcmp(e->h[j].name, hd->name)) return;
    UltAsset *a = c->in->push(c->in->user);
    a->type = UASSET_EFFECT, a->kind = UASSET_KIND_EFFECT;
    snprintf(a->source, sizeof a->source, "effect/%s/%s", pk->kind, pk->owner);
    snprintf(a->node, sizeof a->node, "handle/%s", hd->name);
    snprintf(a->dir, sizeof a->dir, "%s", path);
    snprintf(a->sub, sizeof a->sub, "%s", hd->name);
    snprintf(a->name, sizeof a->name, "%s", hd->name);
    snprintf(a->role, sizeof a->role, "effect");
    c->st->handles++;
    const bool fighter = !strcmp(pk->kind, "fighter"), common = !strcmp(pk->kind, "system") && !strcmp(pk->owner, "common");
    const bool items = !strcmp(pk->kind, "system") && !strcmp(pk->owner, "item");
    char sum[ASSET_NOTE_U_FX], note[ASSET_NOTE_U_FX] = "", t[260];
    u32 nsp = 0;
    const struct Spawn *sp = spawns_of(c, hd->hash, fighter ? pk->owner : NULL, sum, sizeof sum, &nsp);
    const Native *nat = native_of(c, hd->hash);
    const char *nk = kind_of_name(hd->name, common);
    // the owner's group
    char base[160];
    const FxFighter *ft = fighter ? fighter_of(c, pk->owner) : NULL;
    const Owner *ow = NULL;
    char pkgkey[80];
    snprintf(pkgkey, sizeof pkgkey, "%s/%s", pk->kind, pk->owner);
    for (u32 i = 0; i < c->now; i++)
        if (!strcmp(c->ow[i].pkg, pkgkey)) ow = &c->ow[i];
    s32 item = -1;
    if (fighter) snprintf(base, sizeof base, "Effects/Fighters/%s", ft ? ft->name : pk->owner);
    else if (common) snprintf(base, sizeof base, "Effects/System");
    else if (items) {
        item = item_of_name(c->in, hd->name);
        snprintf(base, sizeof base, "Effects/Items/%s", item >= 0 ? c->in->item_name[item] : "not yet understood");
    } else if (!strcmp(pk->kind, "assist") || !strcmp(pk->kind, "pokemon")) {
        const char *nm = pk->owner;
        for (u32 i = 0; i < c->in->nitems; i++)
            if (!strcmp(c->in->item_kind[i], pk->owner) || (!strcmp(pk->kind, "assist") && !strncmp(c->in->item_kind[i], "assist_", 7) && !strcmp(c->in->item_kind[i] + 7, pk->owner)))
                nm = c->in->item_name[i];
        if (!strncmp(nm, "assist_", 7)) nm += 7;   // (ui_item_db's name ids: "assist_vince", "poke_togepy")
        else if (!strncmp(nm, "poke_", 5)) nm += 5;
        snprintf(base, sizeof base, "Effects/%s/%s", !strcmp(pk->kind, "assist") ? "Assist Trophies" : "Poke Ball Pokemon", nm);
    } else if (!strcmp(pk->kind, "campaign")) snprintf(base, sizeof base, "World of Light/Map/effects (%s)", ow ? ow->name : pk->owner);
    else snprintf(base, sizeof base, "Effects/%s/%s", ow ? ow->group : pk->kind, ow ? ow->name : pk->owner);
    // what asks for it
    if (items && item < 0) snprintf(base, sizeof base, "Effects/Items/%s", sp || nat ? "shared" : "not yet understood");
    if (fighter) {
        if (sp) {
            const char *ag = c->agents.s[sp->agent], *mod = c->mods.s[sp->mod];
            const size_t ol = strlen(pk->owner);
            const bool body = !strcmp(ag, pk->owner) || (!strncmp(ag, pk->owner, ol) && ag[ol] == '.');
            char what[120];
            if (!strcmp(mod, "common") && sp->name) move_of(ft, c->names.s[sp->name - 1], what, sizeof what);   // (lua2cpp_common: the shared scripts, BG<Fighter>Final ...)
            else if (strcmp(mod, pk->owner)) snprintf(what, sizeof what, "asked for by %s's scripts", fighter_of(c, mod) ? fighter_of(c, mod)->name : mod);
            else if (!body) snprintf(what, sizeof what, "articles/%s", !strncmp(ag, pk->owner, ol) && ag[ol] == '_' ? ag + ol + 1 : ag);
            else if (sp->name) move_of(ft, c->names.s[sp->name - 1], what, sizeof what);
            else snprintf(what, sizeof what, "moves (script names not known)");
            snprintf(a->group, sizeof a->group, "%s/%s", base, what);
            a->evidence = UASSET_EV_TRACED;
        } else if (nat) {
            snprintf(a->group, sizeof a->group, "%s/status code (our effect layer)", base);
            a->evidence = UASSET_EV_TRACED;
        } else {
            snprintf(a->group, sizeof a->group, "%s/not yet understood", base);
            a->evidence = UASSET_EV_UNKNOWN;
        }
    } else if (common) {
        snprintf(a->group, sizeof a->group, "%s/%s", base, nk[0] ? nk : sp || nat ? "other" : "not yet understood");
        a->evidence = sp || nat ? UASSET_EV_TRACED : nk[0] ? UASSET_EV_INFERRED : UASSET_EV_UNKNOWN;
    } else if (items) {
        snprintf(a->group, sizeof a->group, "%s", base);
        a->evidence = sp || nat ? UASSET_EV_TRACED : item >= 0 ? UASSET_EV_INFERRED : UASSET_EV_UNKNOWN;
    } else if (!strcmp(pk->kind, "boss") || !strcmp(pk->kind, "enemy")) {   // by the attack the handle's name gives (MASTERHAND_SATELLITEGUN_SHOOT: "satellitegun")
        char w[48] = "";
        const char *u = strchr(hd->name, '_');
        if (u && u[1] && !isdigit((unsigned char)u[1])) {
            size_t o = 0;
            for (const char *q = u + 1; *q && *q != '_' && o + 1 < sizeof w; q++) w[o++] = (char)tolower((unsigned char)*q);
            w[o] = 0;
        }
        snprintf(a->group, sizeof a->group, "%s/%s", base, w[0] ? w : "other");
        a->evidence = sp || nat ? UASSET_EV_TRACED : UASSET_EV_INFERRED;
    } else {   // the Assist Trophies', Pokemon's, menus' ...: the owner is the package's folder (a fact), the kind its name's
        snprintf(a->group, sizeof a->group, "%s/%s", base, nk[0] ? nk : "other");
        a->evidence = sp || nat ? UASSET_EV_TRACED : UASSET_EV_INFERRED;
    }
    // the reference and the note
    if (sp) {
        char sn[64];
        if (sp->name) snprintf(sn, sizeof sn, "%s", c->names.s[sp->name - 1]);
        else snprintf(sn, sizeof sn, "0x%010llx", (unsigned long long)sp->script);
        snprintf(a->ref, sizeof a->ref, "lua2cpp_%s effect script %s (agent %s): %s (cache/ultimate/acmd)", c->mods.s[sp->mod], sn, c->agents.s[sp->agent], c->calls.s[sp->call]);
        snprintf(t, sizeof t, "asked for by %s", sum);
        append(note, sizeof note, t);
        if (nat) {
            snprintf(t, sizeof t, "and by our effect layer (%s)", nat->where);
            append(note, sizeof note, t);
        }
    } else if (nat) {
        snprintf(a->ref, sizeof a->ref, "engine/games/ultimate/%s: our effect layer asks for it by name (its claims: research/ultimate/claims.toml)", nat->where);
        append(note, sizeof note, "no move script asks for it; our effect layer does (the game's native code, as we read it)");
    } else if (a->evidence == UASSET_EV_INFERRED) {
        if (items) snprintf(a->ref, sizeof a->ref, "inferred: its name starts with item kind %s (ui_item_db.prc); no script we read asks for it", c->in->item_kind[item]);
        else snprintf(a->ref, sizeof a->ref, "inferred: the package of effect/%s/%s (its owner); the kind from the handle's name", pk->kind, pk->owner);
    } else {
        snprintf(a->ref, sizeof a->ref, "%s: no move script or rule we read asks for it", path);
        append(note, sizeof note, fighter ? "no effect script of any module names it: likely the fighter's status code (native), not read" : "nothing we read asks for it");
    }
    if (nk[0] && (sp || nat || fighter)) {
        snprintf(t, sizeof t, "its name says: %s", nk);
        append(note, sizeof note, t);
    }
    if (ow && ow->what[0] && !common && !items) append(note, sizeof note, ow->what);
    u32 nem = hd->set >= 0 && hd->set < (s32)e->nset ? e->set[hd->set].count : 0;
    for (u32 x = 0; x < hd->nextra; x++)
        if (hd->extra[x] >= 0 && hd->extra[x] < (s32)e->nset) nem += e->set[hd->extra[x]].count;
    if (!nem) append(note, sizeof note, "no emitter set of its own (a group handle or an effect model only)");
    else {
        snprintf(t, sizeof t, "%u emitter%s%s", nem, nem == 1 ? "" : "s", hd->nextra ? " over its group's sets" : "");
        append(note, sizeof note, t);
    }
    snprintf(a->note, sizeof a->note, "%s", note);
}

void ult_assets_fx_index(const UltFxIn *in, UltFxStats *st)
{
    memset(st, 0, sizeof *st);
    Ctx c;
    memset(&c, 0, sizeof c);
    c.in = in, c.st = st;
    roles_read(&c);
    scripts_read(&c);
    script_names(&c);
    for (u32 i = 0; i < c.nsp; i++) st->named_scripts += c.sp[i].name != 0;
    // the packages: effect/<kind>/<owner>/ef_<owner>.eff where the label list has that file name
    Pkg *pk = calloc(in->npkgs ? in->npkgs : 1, sizeof *pk);
    char **paths = calloc(in->npkgs ? in->npkgs : 1, sizeof *paths);
    u32 np = 0;
    for (u32 i = 0; i < in->npkgs; i++) {
        char kind[24], owner[48], fn[80];
        if (sscanf(in->pkgs[i], "%23[^/]/%47s", kind, owner) != 2 || strchr(owner, '/') || !strcmp(kind, "stage")) continue;
        snprintf(fn, sizeof fn, "ef_%s.eff", owner);
        bool listed = false;
        for (u32 k = 0; k < in->neff_names && !listed; k++) listed = !strcmp(in->eff_names[k], fn);
        if (!listed) continue;
        snprintf(pk[np].kind, sizeof pk[np].kind, "%s", kind), snprintf(pk[np].owner, sizeof pk[np].owner, "%s", owner);
        paths[np] = malloc(200);
        snprintf(paths[np], 200, "effect/%s/%s/%s", kind, owner, fn);
        np++;
    }
    ult_fs_fetch(in->g->fs, (const char *const *)paths, np);   // (the main extraction cache: the replay reads them there too)
    for (u32 i = 0; i < np; i++) {
        char wh[1400];
        if (!*ult_fs_where(in->g->fs, paths[i], wh, sizeof wh)) continue;
        u32 n = 0;
        u8 *d = ult_fs_read(in->g->fs, paths[i], &n);
        char err[160];
        UltEff *e = d ? ult_eff_parse(d, n, err, sizeof err) : NULL;
        if (!e) {
            free(d);
            continue;
        }
        st->packages++;
        for (u32 k = 0; k < e->nh; k++) one(&c, &pk[i], paths[i], e, k);
        ult_eff_free(e);
    }
    for (u32 i = 0; i < np; i++) free(paths[i]);
    free(paths), free(pk);
    free(c.ft), free(c.ow), free(c.nat), free(c.sp);
    pool_free(&c.mods), pool_free(&c.agents), pool_free(&c.calls), pool_free(&c.names);
    map_free(&c.by_handle), map_free(&c.script_name), map_free(&c.agent_name);
}
