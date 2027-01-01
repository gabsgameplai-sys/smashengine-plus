// ult_match.c — the Ultimate module's match setup: the importer's data into MatchAssets.
//
// Everything the sim reads is loaded here, before tick 0: per fighter its fighter_param_table
// entry and common.prc (as sorted hash -> value tables), every motion of its motion list with its
// clip (all of them, so nothing loads later), end frame and the Trans bone's end translation
// (walk/run speed ratios), and its skeleton; the stage's collision.
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "sm_wide.h"

#include "ult_audit.h"
#include "ult_edge_owa.h"

#include "ult_acmd.h"
#include "ult_fighter.h"
#include "ult_hit.h"
#include "ult_fighters.h"
#include "ult_game.h"
#include "ult_math.h"
#include "ult_prc.h"
#include "ult_stage.h"
#include "ult_status.h"
#include "ult_tune.h"
#include "ult_vfx_rules.h"
#include "ult_work.h"
#include "sm_cache.h"
#include "sm_mii.h"

// Loader state: the archive, labels and shared params. Never read by the sim.
static UltFs *s_fs;
static UltGame s_game;
static bool s_have_game;
static char s_acmd_dir[256];     // default: <cache root>/ultimate/acmd (sm_cache.h)
static char s_labels_dir[256];   // default: <cache root>/ultimate/labels
static char s_arc_path[1024];    // data.arc as opened ("" without one): the import cache's source identity
static u64 s_source;             // its fingerprint, taken when it was opened (as the other games' sources)

void ult_set_acmd_dir(const char *dir) { snprintf(s_acmd_dir, sizeof s_acmd_dir, "%s", dir); }
const char *ult_acmd_dir(void)
{
    if (!s_acmd_dir[0]) snprintf(s_acmd_dir, sizeof s_acmd_dir, "%s", sm_cache_default_dir(2, "ultimate/acmd"));
    return s_acmd_dir;
}

void ult_fighters_available(const char *const *names, u32 n, bool *out)
{
    for (u32 i = 0; i < n; i++) out[i] = s_have_game;
    if (!s_have_game || !n) return;
    char(*paths)[128] = calloc((size_t)n * 2, sizeof *paths);
    const char **pp = calloc((size_t)n * 2, sizeof *pp);
    for (u32 i = 0; i < n; i++) {
        snprintf(paths[2 * i], sizeof paths[0], "fighter/%s/param/vl.prc", names[i]);
        snprintf(paths[2 * i + 1], sizeof paths[0], "fighter/%s/motion/body/c00/motion_list.bin", names[i]);
        pp[2 * i] = paths[2 * i], pp[2 * i + 1] = paths[2 * i + 1];
    }
    ult_fs_fetch(s_fs, pp, n * 2);
    const char *acmd = ult_acmd_dir();
    for (u32 i = 0; i < n; i++) {
        char w[1024], a[512];
        bool files = ult_fs_where(s_fs, paths[2 * i], w, sizeof w)[0] && ult_fs_where(s_fs, paths[2 * i + 1], w, sizeof w)[0];
        snprintf(a, sizeof a, "%s/%s.acmd", acmd, names[i]);
        FILE *f = fopen(a, "rb");
        if (f) fclose(f);
        out[i] = files && f;
    }
    free(pp);
    free(paths);
}

int ult_open(const char *arc, const char *cache, const char *labels, char *err, size_t errlen)
{
    if (s_have_game) return 0;
    ult_audit_from_env();   // (SM_ULT_AUDIT=FILE: the missing-request audit, ult_audit.h; nothing when unset)
    s_fs = ult_fs_open(arc, cache ? cache : sm_cache_default_dir(0, "ultimate/arc"), err, errlen);
    if (!s_fs) return 1;
    snprintf(s_labels_dir, sizeof s_labels_dir, "%s", labels ? labels : sm_cache_default_dir(1, "ultimate/labels"));
    if (!s_acmd_dir[0]) snprintf(s_acmd_dir, sizeof s_acmd_dir, "%s", sm_cache_default_dir(2, "ultimate/acmd"));
    if (!ult_game_open(&s_game, s_fs, s_labels_dir)) {
        snprintf(err, errlen, "%s", s_game.err);
        return 1;
    }
    snprintf(s_arc_path, sizeof s_arc_path, "%s", arc ? arc : "");
    s_source = s_arc_path[0] ? sm_cache_fingerprint_file(s_arc_path) : 0;
    s_have_game = true;
    return 0;
}

void ult_idle(u32 idle_s)
{
    if (s_fs) ult_fs_idle(s_fs, idle_s);
}

const UltGame *ult_loader(void) { return s_have_game ? &s_game : NULL; }

u64 ult_source(void)
{
    return s_have_game ? s_source : 0;   // (the copy that is open: a file dropped over it later doesn't change its keys)
}

const char *ult_loader_labels_dir(void) { return s_labels_dir; }

const char *ult_loader_arc_path(void) { return s_arc_path; }

u64 ult_h40(const char *s) { return ult_hash40(s); }

s32 ult_kind_from_name(const char *name)
{
    if (!s_have_game) return -1;
    for (u32 i = 0; i < ult_game_nkinds(&s_game); i++) {
        const char *k = ult_game_kind_name(&s_game, i);
        if (k && !strcmp(k, name)) return (s32)i;
    }
    return -1;
}

int ult_match_begin(MatchAssets *a, char *err, size_t errlen)
{
    if (!s_have_game) {
        snprintf(err, errlen, "ult_open first");
        return 1;
    }
    match_assets_add_game(a, &kUltGame);
    return 0;
}

void ult_match_end(MatchAssets *a) { (void)a; }

// --- params ---------------------------------------------------------------------------------------------

static int cmp_kv(const void *x, const void *y)
{
    const UltParamKV *a = x, *b = y;
    return a->hash < b->hash ? -1 : a->hash > b->hash;
}

static UltConsts *consts_load(void);

// An enumeration param's value: a hash40 whose label is the lua constant's name in lower case (aerial_type = fighter_jump_aerial_type_normal
// is FIGHTER_JUMP_AERIAL_TYPE_NORMAL; WorkModule::get_param_int answers with the constant; claim ult.param.enum-hash). NAN: not one.
static f32 enum_param(const UltParam *p)
{
    const char *l = ult_label_base(s_game.labels, p->h);   // (the lists' labels: what other fighters taught the table mustn't change a param)
    if (!l || strncmp(l, "fighter_", 8)) return __builtin_nanf("");
    char up[96];
    size_t i = 0;
    for (; l[i] && i + 1 < sizeof up; i++) up[i] = (char)toupper((unsigned char)l[i]);
    up[i] = 0;
    s64 v;
    static UltConsts *c;
    if (!c) c = consts_load();
    return c && ult_consts_get(c, up, &v) ? (f32)v : __builtin_nanf("");
}

// The numeric leaves directly under a struct (and the enumeration hashes as their constants), as a sorted table.
static UltParamKV *param_table(const UltParam *st, u32 *n)
{
    UltParamKV *t = calloc(st && st->n ? st->n : 1, sizeof *t);
    u32 k = 0;
    for (u32 i = 0; st && i < st->n; i++) {
        const UltParam *p = &st->kid[i];
        if (p->type >= ULT_P_BOOL && p->type <= ULT_P_F32) t[k++] = (UltParamKV){ st->key[i], ult_prc_num(p) };
        else if (p->type == ULT_P_HASH) {
            f32 v = enum_param(p);
            if (v == v) t[k++] = (UltParamKV){ st->key[i], v };
        }
    }
    qsort(t, k, sizeof *t, cmp_kv);
    *n = k;
    return t;
}

static f32 kv_find_def(const UltParamKV *t, u32 n, u64 h, f32 absent)
{
    u32 lo = 0, hi = n;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        if (t[mid].hash < h) lo = mid + 1;
        else hi = mid;
    }
    return lo < n && t[lo].hash == h ? t[lo].value : absent;
}
static f32 kv_find(const UltParamKV *t, u32 n, u64 h) { return kv_find_def(t, n, h, 0.0F); }

// The fighter_param / vl.prc lookups with lab mode's commits applied to a value the table has (ult_tune.h); an absent value stays absent.
static f32 fp_find_def(const World *w, const Entity *e, const UltChar *c, u64 h, f32 absent)
{
    f32 v = kv_find_def(c->fp, c->nfp, h, -1.0e30F);
    return v == -1.0e30F ? absent : ult_tune_fp(w, e, c, h, v);
}

static f32 vl_find_def(const World *w, const Entity *e, const UltChar *c, u64 key, f32 absent)
{
    f32 v = kv_find_def(c->vl, c->nvl, key, -1.0e30F);
    return v == -1.0e30F ? absent : ult_tune_vl(w, e, c, key, v);
}

f32 ult_fp(const World *w, const Entity *e, const char *name)
{
    const UltChar *c = ult_char(w, e);
    u64 h = ult_hash40(name);
    f32 v = fp_find_def(w, e, c, h, 0.0F);   // (lab mode's commits; ult_tune.h)
    if (c->base.kind == ULT_KIND_BRAVE) return ult_brave_speed_fp(w, e, h, v);   // (Hero's Speed Up scales his movement params)
    if (c->base.kind == 79) return v * ult_edge_owa_fp_mul(w, e, h);   // (Sephiroth's One-Winged Angel: the light weight table, ult_edge_owa.c)
    if (c->base.kind == ULT_KIND_CLOUD) return v * ult_cloud_limit_fp_mul(w, e, h);   // (Limit Break's light weight table, ult_meters.c)
    return c->base.kind == ULT_KIND_SHULK ? v * ult_shulk_art_mul(w, e, h) : v;   // (Shulk's active Monado art scales some of his params)
}

// A fighter_param entry as the table holds it (no art or buff scaling): what the game's params derived once at creation are built from (the tread jump's speed)
f32 ult_fp_raw(const World *w, const Entity *e, const char *name)
{
    const UltChar *c = ult_char(w, e);
    u64 h = ult_hash40(name);
    return fp_find_def(w, e, c, h, 0.0F);
}

f32 ult_pm(const World *w, const Entity *e, const char *name)
{
    const UltChar *c = ult_char(w, e);
    return kv_find(c->pm, c->npm, ult_hash40(name));
}

f32 ult_bo(const World *w, const Entity *e, const char *name)
{
    const UltChar *c = ult_char(w, e);
    return kv_find(c->bo, c->nbo, ult_hash40(name));
}

f32 ult_bo_hash(const World *w, const Entity *e, u64 hash)
{
    const UltChar *c = ult_char(w, e);
    return kv_find(c->bo, c->nbo, hash);
}

f32 ult_cp_hash(const World *w, const Entity *e, u64 hash)
{
    const UltChar *c = ult_char(w, e);
    return kv_find(c->common, c->ncommon, hash);
}

// Kirby's copy ability: the donor's character (the fighter of his IW_INT_COPY_CHARA kind in the match), whose vl.prc answers the param reads Kirby's own table lacks (the Bow's rate, the
// Fireball's speed ...: WorkModule::get_param_* on a copy reads the donor's file; claim ult.kirby.copy-params). NULL when Kirby has no ability.
u32 ult_fighter_kind(World *w, Entity *e);
const UltChar *ult_kirby_donor(const World *w, const Entity *e)
{
    bool on = false;
    s32 kind = -1;
    if (e->kind == SM_KIND_ARTICLE && e->game == SM_GAME_ULTIMATE) {   // (an article of his: the params it reads are the copy's too)
        const Entity *o = world_entity((World *)w, e->art.spawner);
        if (!o || o == e) return NULL;
        e = o;
    }
    const UltChar *c = ult_char(w, e);
    if (e->kind != SM_KIND_FIGHTER || strcmp(c->base.name, "kirby")) return NULL;
    if (!ult_wk_get_flag(ult_cext(e), 0x20000102u, &on) || !on || !ult_wk_get_int(ult_cext(e), 0x100000FCu, &kind)) return NULL;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *o = &w->entities[i];
        if (o == e || o->kind != SM_KIND_FIGHTER || o->game != SM_GAME_ULTIMATE) continue;
        if ((s32)ult_fighter_kind((World *)w, (Entity *)o) == kind) return ult_char(w, o);
    }
    return NULL;
}

// A param by the hashes WorkModule::get_param_float is called with: a vl.prc struct (group set), else the fighter's
// fighter_param (group 0), else common.prc.
f32 ult_param_hash_def(const World *w, const Entity *e, u64 group, u64 name, f32 absent)
{
    // another game's fighter (a mixed match: an Ultimate weapon reading its victim's params) has none of these tables:
    // ult_char would read its MeleeChar / BrawlChar as an UltChar (the fuzzer's bus errors, PB-X-MELEE)
    if (!e || e->game != SM_GAME_ULTIMATE) return absent;
    {   // (another game's Yoshi's egg: YOSHI_EGG's param_special_n reads are Ultimate Yoshi's, ult_ft_yoshi.c)
        f32 ev;
        if (ult_yoshi_egg_param(e, group, name, &ev)) return ev;
    }
    const UltChar *c = ult_char(w, e);
    static u64 h_common;
    if (!h_common) h_common = ult_hash40("common");
    static u64 h_bo;
    if (!h_bo) h_bo = ult_hash40("battle_object");
    // derived params the game computes in C++ (FighterWorkModule::calc_param): the air dodge slide's length in frames (calc_escape_air_slide_param; 0x15f2c6719b has no label)
    if (!name && group == 0x15f2c6719bull) return (f32)ult_cext(e)->ea_time;
    // the crawl's speed multiplier (squat_walk_speed_max_mul, 0x1833f35f8c) is no fighter_param entry: calc_param's, 1.0 in every crawl recorded (the --wlog of
    // sp_pikachu_pbn2_crawl / _yoshi_ / _luigi_; claim ult.squat.crawl-speed)
    if (!name && group == 0x1833f35f8cull) return 1.0F;
    if (!name && group) {   // a plain fighter_param entry: get_param_float(boma, hash, 0)
        f32 v = fp_find_def(w, e, c, group, absent);
        if (c->base.kind == ULT_KIND_SHULK) return v * ult_shulk_art_mul(w, e, group);   // (the Monado arts scale the lifted code's reads too: the walk's acceleration, sp_shulk_artsel_hshield 562)
        if (c->base.kind == 79) return v * ult_edge_owa_fp_mul(w, e, group);   // (One-Winged Angel's table: the lifted code's reads too)
        if (c->base.kind == ULT_KIND_CLOUD) return v * ult_cloud_limit_fp_mul(w, e, group);   // (Limit Break's table too)
        return c->base.kind == ULT_KIND_BRAVE ? ult_brave_speed_fp(w, e, group, v) : v;   // (Speed Up scales the lifted code's reads too)
    }
    if (group == h_bo) return kv_find(c->bo, c->nbo, name);                // battle_object.prc (the jostle weights ...)
    static u64 h_pm;
    if (!h_pm) h_pm = ult_hash40("param_motion");
    if (group == h_pm) return kv_find(c->pm, c->npm, name);                // the fighter's param_motion table (the run's foot windows ...)
    // the pickup's motion gate (status_ItemLightPickup: item_light_get under walk_speed_max x this ratio, its moving variant over it): the unlabelled 0x19e71d5468 is not in the
    // common.prc we load. 1.0 stands in (claim ult.item.pickup-status: every recorded pickup from a standstill plays item_light_get, which any positive ratio gives)
    if (group == h_common && name == 0x19e71d5468ull) {
        f32 v = kv_find_def(c->common, c->ncommon, name, -1.0e30F);
        return v > -1.0e29F ? v : 1.0F;
    }
    if (group == h_common) return kv_find(c->common, c->ncommon, name);   // common.prc
    if (group) {   // the fighter's vl.prc struct (a special's list: the row set_customize_no chose, else the first)
        static u64 h_sp[4];
        if (!h_sp[0]) {
            static const char *const nm[4] = { "param_special_n", "param_special_s", "param_special_hi", "param_special_lw" };
            for (int i = 0; i < 4; i++) h_sp[i] = ult_hash40(nm[i]);
        }
        // A Mii's four special groups are lists of four rows, row k holding only variant k+1's params (hi1_* in row 0, hi2_* in row 1 ...): it reads the row of the
        // variant its loadout chose for that special, whatever the status (claim ult.mii.param-rows)
        bool mii = e->kind == SM_KIND_FIGHTER && sm_mii_class(c->base.name) >= 0;
        for (u32 i = 0; i < 4; i++) {
            u32 row = ult_cext(e)->cust_no >> (i * 2) & 3u;
            if (!row && i < 3 && c->base.kind == ULT_KIND_CLOUD && ult_cloud_limit_special(e)) row = 1;   // (Limit Break: the N / S / HI customize rows are 1 while LIMIT_BREAK_SPECIAL stands, claim ult.cloud.limit-rows)
            if (!row && mii) {
                row = (u32)sm_loadout_variant(sm_entity_loadout(w, e), (s32)i);
                row = row > 2 ? 0 : row;
            }
            if (group == h_sp[i] && row) {
                f32 v = vl_find_def(w, e, c, ult_vl_key(ult_vl_row(group, row), name), -1.0e30F);
                if (v > -1.0e29F) return v;
            }
        }
        f32 v = vl_find_def(w, e, c, ult_vl_key(group, name), -1.0e30F);
        if (v > -1.0e29F) return v;
        const UltChar *dc = ult_kirby_donor(w, e);   // (a copy reads the donor's table for what Kirby's lacks)
        if (dc) {
            v = vl_find_def(w, e, dc, ult_vl_key(group, name), -1.0e30F);
            if (v > -1.0e29F) return v;
        }
        return 0.0F;
    }
    return fp_find_def(w, e, c, name, 0.0F);                               // the fighter_param_table entry
}

f32 ult_param_hash(const World *w, const Entity *e, u64 group, u64 name) { return ult_param_hash_def(w, e, group, name, 0.0F); }

f32 ult_cp(const World *w, const Entity *e, const char *name)
{
    const UltChar *c = ult_char(w, e);
    return kv_find(c->common, c->ncommon, ult_hash40(name));
}

s32 ult_motion_index(const UltChar *c, u64 kind)
{
    for (u32 i = 0; i < c->nmotions; i++)
        if (c->motions[i].kind == kind) return (s32)i;
    return -1;
}

// --- fighters -------------------------------------------------------------------------------------------

// The ACMD extraction (<acmd dir>/<file>.acmd) and lua_const.rs (the labels dir): this machine's files.
static char *read_text(const char *path);

static char *acmd_text(const char *file)
{
    char path[512];
    snprintf(path, sizeof path, "%s/%s.acmd", s_acmd_dir, file);
    return read_text(path);
}

static UltConsts *consts_load(void)
{
    char path[512];
    snprintf(path, sizeof path, "%s/lua_const.rs", s_labels_dir);
    return ult_consts_load(path);
}

static char *read_text(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *t = malloc((size_t)n + 1);
    size_t got = fread(t, 1, (size_t)n, f);
    t[got] = 0;
    fclose(f);
    return t;
}

// The fighter's game scripts, from the extracted ACMD (tools/ultimate_acmd_extract.py over the game's
// lua2cpp_<name>.nro and lua2cpp_common.nro; claim ult.acmd.extract), translated to core IR
// (ult_acmd_translate_ext), one per motion by the motion list's game script hash. Without the
// extraction the motions run no scripts (a warning says so).
// Each motion's expression script too (that category's script whose hash is one of the motion list's
// other script names): the legs' IK switches (slope!, ult_ik.c) run from them.
#define ULT_ART_FX_PARTS 32   // (PT1230b: 16 cut the list short: Min Min has 25 weapon kinds, Villager, Isabelle and Steve 23, so their last ones (her fists, ropes and ring; the tree, the sword ...) ran no effect or sound script)
static void load_common_fx(MatchAssets *a, UltChar *c, UltFs *fs, const char *common, const UltConsts *consts);
static void load_scripts(MatchAssets *a, UltChar *c, const char *name, const UltMotionList *ml, char (*parts)[32], u32 *nparts)
{
    // "<fighter>/<part>": the part's scripts are the fighter's module's agent "<fighter>_<part>"
    char file[64], agent[96];
    snprintf(file, sizeof file, "%s", name);
    char *slash = strchr(file, '/');
    if (slash) *slash = 0;
    snprintf(agent, sizeof agent, "%s", name);
    if (slash) agent[slash - file] = '_';
    bool part = slash != NULL;
    name = agent;
    char *text = acmd_text(file);
    char *common = acmd_text("common");
    if (!text) {
        fprintf(stderr, "ultimate: %s/%s.acmd missing: %s's motions run no game scripts (tools/ultimate_acmd_extract.py)\n",
                s_acmd_dir, file, name);
        free(common);
        return;
    }
    UltConsts *consts = consts_load();
    UltAcmdFile f;
    UltAcmdDiag d;
    memset(&d, 0, sizeof d);
    if (ult_acmd_translate_ext(text, common, consts, &f, &d)) {
        for (u32 i = 0; i < c->nmotions; i++) {
            UltMotionDef *m = &c->motions[i];
            const UltMotion *um = ml && i < ml->n ? &ml->m[i] : NULL;
            // Nana (the climbers' sub fighter) runs "<script>_nana" where her module has one: game_attack11_nana, effect_attacklw4_nana ... for her normals and
            // specials, with her own damage, sizes and offsets (the Switch records of sp_popo_moves_fx / sp_popo_dsmash: her jab's 1.5 and down smash's 9.75 / kbg 126
            // are the _nana scripts'; the motion list names the plain ones; claim ult.nana.script-variant). Those bind first, the plain names fill the rest
            const bool sub = !strcmp(name, "nana");
            for (int pass = sub ? 0 : 1; pass < 2; pass++)
            for (u32 k = 0; k < f.n; k++) {
                const UltAcmdScript *sc = &f.s[k];
                // (unlabeled names carry no category; the hash is the game script's; an unlabeled agent is
                // its hash: Luma's rosetta_tico)
                if (strcmp(sc->agent, name) && !(!strncmp(sc->agent, "0x", 2) && strtoull(sc->agent, NULL, 16) == ult_hash40(name))) continue;
                u64 h = !strncmp(sc->name, "0x", 2) ? strtoull(sc->name, NULL, 16) : ult_hash40(sc->name);
#define VAR(x) (pass == 0 ? ult_hash40_append((x), "_nana") : (x))
                ScriptId *slot = NULL;
                if (h == VAR(m->game_script) && !m->game) slot = &m->game;
                if (sc->category == ULT_CAT_EXPRESSION && um && !m->expr)
                    for (u32 q = 0; q < um->nscripts && !slot; q++)
                        if (VAR(um->script[q]) == h) slot = &m->expr;
                // and its sound script (ult_sound.h: a thread that only emits)
                if (sc->category == ULT_CAT_SOUND && um && !m->sound)
                    for (u32 q = 0; q < um->nscripts && !slot; q++)
                        if (VAR(um->script[q]) == h) slot = &m->sound;
                // and its effect script (read by the presentation: ult_vfx.c; the sim never runs it)
                if (sc->category == ULT_CAT_EFFECT && um && !m->effect)
                    for (u32 q = 0; q < um->nscripts && !slot; q++)
                        if (VAR(um->script[q]) == h) slot = &m->effect;
#undef VAR
                if (!slot) continue;
                Script *cp = calloc(1, sizeof *cp);
                u32 *words = malloc(sizeof *words * (sc->script->nwords ? sc->script->nwords : 1));
                memcpy(words, sc->script->words, sizeof *words * sc->script->nwords);
                cp->name = sc->name;
                cp->nwords = sc->script->nwords;
                cp->words = words;
                *slot = match_assets_add_script(a, cp);
                if (m->game && m->expr && m->sound && m->effect) break;
            }
        }
        // Luigi's grab motions (catch_l, catch_wait_l, catch_attack_l, throw_*_l: ult_game.c luigi_grab_motion) run the plain motions' scripts when the list names none of their own
        // (game_catchl and the like do not exist; his game_catch / game_throwf are the only ones: wave 53d, claim ult.w53d.luigi-grab-motions)
        // PB-U-MODELS-A: the air grab's too (air_catch_l, air_catch_landing_l: game_aircatch makes the Poltergust and the plunger and turns
        // AIR_LASSO_FLAG_LANDING on; facing left it ran no script at all, so the Poltergust was never drawn; claim ult.luigi.air-catch-scripts)
        if (!strcmp(name, "luigi")) {
            static const char *const kGrab[] = { "catch", "catch_dash", "catch_pull", "catch_wait", "catch_attack", "throw_f", "throw_b", "throw_hi", "throw_lw", "air_catch", "air_catch_landing" };
            for (u32 g = 0; g < sizeof kGrab / sizeof *kGrab; g++) {
                char al[32];
                snprintf(al, sizeof al, "%s_l", kGrab[g]);
                s32 bi = ult_motion_index(c, ult_hash40(kGrab[g])), ai = ult_motion_index(c, ult_hash40(al));
                if (bi < 0 || ai < 0) continue;
                UltMotionDef *bm = &c->motions[bi], *am = &c->motions[ai];
                if (!am->game) am->game = bm->game;
                if (!am->expr) am->expr = bm->expr;
                if (!am->sound) am->sound = bm->sound;
                if (!am->effect) am->effect = bm->effect;
            }
        }
        // the articles' game scripts (the agents "<name>_<article>"), and their effect scripts (the presentation runs them by the weapon's motion: load_art_effects,
        // claim ult.vfx.weapon-scripts)
        size_t nl = strlen(name);
        // (the weapons' folder names, for their motion lists: the lua constants WEAPON_KIND_<NAME>_<ARTICLE>; the extract names few weapon agents)
        if (parts && !part) {
            char pre[64];
            int pl = snprintf(pre, sizeof pre, "WEAPON_KIND_%s_", name);
            for (int q = 12; q < pl; q++) pre[q] = (char)toupper((unsigned char)pre[q]);
            for (u32 q = 0; q < ult_consts_count(consts) && *nparts < ULT_ART_FX_PARTS; q++) {
                const char *cn = ult_consts_name(consts, q);
                if (!cn || strncmp(cn, pre, (size_t)pl) || strlen(cn + pl) >= 31) continue;
                char *dst = parts[(*nparts)++];
                for (int j = 0; (dst[j] = (char)tolower((unsigned char)cn[pl + j])); j++) {}
            }
        }
        for (u32 k = 0; k < f.n && !part; k++) {
            const UltAcmdScript *sc = &f.s[k];
            // (an agent the extract couldn't name is "0x<hash40>": the module's own articles, Steve's)
            bool hex = sc->agent[0] == '0' && sc->agent[1] == 'x';
            if ((sc->category != ULT_CAT_GAME && sc->category != ULT_CAT_EFFECT) || (!hex && (strncmp(sc->agent, name, nl) || sc->agent[nl] != '_'))) continue;
            UltArticleScript *na = realloc(c->ascripts, sizeof *na * (c->nascripts + 1));
            if (!na) break;
            c->ascripts = na;
            Script *cp = calloc(1, sizeof *cp);
            u32 *words = malloc(sizeof *words * (sc->script->nwords ? sc->script->nwords : 1));
            memcpy(words, sc->script->words, sizeof *words * sc->script->nwords);
            cp->name = sc->name;
            cp->nwords = sc->script->nwords;
            cp->words = words;
            UltArticleScript *as = &c->ascripts[c->nascripts++];
            memset(as, 0, sizeof *as);
            as->agent = hex ? strtoull(sc->agent, NULL, 16) : ult_hash40(sc->agent);
            as->name = !strncmp(sc->name, "0x", 2) ? strtoull(sc->name, NULL, 16) : ult_hash40(sc->name);
            as->category = (u32)sc->category;
            as->script = match_assets_add_script(a, cp);
        }
        // the articles' sound scripts (the weapon's sound thread: ult_sound.c ult_sound_weapon; claim ult.audio.weapon-sound-scripts), kept apart from ascripts
        for (u32 k = 0; k < f.n && !part; k++) {
            const UltAcmdScript *sc = &f.s[k];
            bool hex = sc->agent[0] == '0' && sc->agent[1] == 'x';
            if (sc->category != ULT_CAT_SOUND || (!hex && (strncmp(sc->agent, name, nl) || sc->agent[nl] != '_'))) continue;
            struct UltArtSnd *na = realloc(c->asnd, sizeof *na * (c->nasnd + 1));
            if (!na) break;
            c->asnd = na;
            Script *cp = calloc(1, sizeof *cp);
            u32 *words = malloc(sizeof *words * (sc->script->nwords ? sc->script->nwords : 1));
            memcpy(words, sc->script->words, sizeof *words * sc->script->nwords);
            cp->name = sc->name;
            cp->nwords = sc->script->nwords;
            cp->words = words;
            c->asnd[c->nasnd++] = (struct UltArtSnd){ hex ? strtoull(sc->agent, NULL, 16) : ult_hash40(sc->agent),
                                                       !strncmp(sc->name, "0x", 2) ? strtoull(sc->name, NULL, 16) : ult_hash40(sc->name), match_assets_add_script(a, cp) };
        }
        if (!part) c->own_agent = ult_hash40(name);
        // the fighter's own game scripts no motion plays (MotionAnimcmd::call_script_single runs them from the status code: Piranha Plant's bite hitbox,
        // claim ult.acmd.call-script-single); kept with the articles' under the fighter's own agent
        // (and its effect and sound scripts, which call_script_single runs as well: Mario's F.L.U.D.D. at full charge, effect_ / sound_speciallwchargemax; claim
        // ult.acmd.call-script-single-categories. They are all kept: a motion's own may be called by name too; the prefixes keep the names apart)
        for (u32 k = 0; k < f.n && !part; k++) {
            const UltAcmdScript *sc = &f.s[k];
            if ((sc->category != ULT_CAT_GAME && sc->category != ULT_CAT_EFFECT && sc->category != ULT_CAT_SOUND) || strcmp(sc->agent, name)) continue;
            u64 h = !strncmp(sc->name, "0x", 2) ? strtoull(sc->name, NULL, 16) : ult_hash40(sc->name);
            bool bound = false;
            for (u32 i = 0; i < c->nmotions && !bound && sc->category == ULT_CAT_GAME; i++) bound = c->motions[i].game_script == h;
            if (bound) continue;
            UltArticleScript *na = realloc(c->ascripts, sizeof *na * (c->nascripts + 1));
            if (!na) break;
            c->ascripts = na;
            Script *cp = calloc(1, sizeof *cp);
            u32 *words = malloc(sizeof *words * (sc->script->nwords ? sc->script->nwords : 1));
            memcpy(words, sc->script->words, sizeof *words * sc->script->nwords);
            cp->name = sc->name;
            cp->nwords = sc->script->nwords;
            cp->words = words;
            UltArticleScript *as = &c->ascripts[c->nascripts++];
            memset(as, 0, sizeof *as);
            as->agent = ult_hash40(name);
            as->name = h;
            as->category = (u32)sc->category;
            as->script = match_assets_add_script(a, cp);
        }
        ult_acmd_file_free(&f);
        if (!part) load_common_fx(a, c, s_fs, common, consts);   // (PB-E2-LU: req_common's kinds)
    }
    if (consts) ult_consts_free(consts);
    free(text);
    free(common);
}

static bool load_prc_fs(UltFs *fs, const char *path, UltPrc *out)
{
    u32 n;
    u8 *b = ult_fs_read(fs, path, &n);
    if (!b) return false;
    char e[128];
    bool ok = ult_prc_parse(b, n, out, e, sizeof e);
    free(b);
    return ok;
}

// fighter/common/param/fighter_param_motion.prc: fighter_param_motion_table, one struct per fighter
// kind (found by its fighter_kind hash): the walk/run foot windows RunBrake and Fall read
// (WorkModule::get_param_float(hash40("param_motion"), ...)).
static void load_param_motion(UltChar *c, const UltParam *fp, UltFs *fs)
{
    UltPrc p;
    c->npm = 0;
    c->pm = NULL;
    const UltParam *kind = ult_prc_getn(fp, "fighter_kind");
    if (!kind || !load_prc_fs(fs, "fighter/common/param/fighter_param_motion.prc", &p)) return;
    const UltParam *tab = ult_prc_getn(&p.root, "fighter_param_motion_table");
    for (u32 i = 0; tab && i < tab->n; i++) {
        const UltParam *k = ult_prc_getn(ult_prc_at(tab, i), "fighter_kind");
        if (k && k->type == ULT_P_HASH && k->h == kind->h) {
            c->pm = param_table(ult_prc_at(tab, i), &c->npm);
            break;
        }
    }
    ult_prc_free(&p);
}

static bool load_prc_file(const char *path, UltPrc *out) { return load_prc_fs(s_fs, path, out); }

// PB-U-LAUNCHFX2 (claim ult.param.common-effect): the "common" params the status code reads include effect.prc's numbers (fly_effect_aura_speed 4,
// fly_effect_aura_frame 2, fly_effect_aura_length 10, fly_effect_smoke_speed 2, fly_effect_smoke_life_* ...: FighterStatusDamage__is_enable_damage_fly_effect
// and sub_update_damage_fly_effect read them as WorkModule::get_param_*(hash40("common"), name)). They read 0 before: the tumble's aura was never removed
// (the game removes it two frames in when the flight has gone less than 10, hits_smash_050 424) and the smoke's life rate was 0. common.prc keeps a name both have.
// sound.prc's the same way (claim ult.audio.blowaway-dist: damage_fly_se_threshold_m / _l and damage_fly_se_dist_s / _m / _l, read as "common" by the tumble's
// init in lua2cpp_common and by the fighter's frame code).
static void merge_common_params(UltChar *c, UltFs *fs, const char *path, const char *hashed)
{
    UltPrc p;
    if (!load_prc_fs(fs, path, &p) && !load_prc_fs(fs, hashed, &p)) return;
    u32 ne = 0;
    UltParamKV *e = param_table(&p.root, &ne);
    ult_prc_free(&p);
    UltParamKV *t = e && ne ? realloc(c->common, sizeof *t * (c->ncommon + ne)) : NULL;
    if (t) {
        u32 n = c->ncommon;
        for (u32 i = 0; i < ne; i++)
            if (kv_find_def(t, c->ncommon, e[i].hash, -1.0e30F) == -1.0e30F) t[n++] = e[i];
        qsort(t, n, sizeof *t, cmp_kv);
        c->common = t, c->ncommon = n;
    }
    free(e);
}

// effect.prc's bury_effect_data / bury_effect2_data (three rows of frame_ratio, effect_interval, effect_scale, shake_scale): what FighterUtil::get_bury_effect_data
// reads (claim ult.vfx.bury-effect-data). Not in the flat "common" table, which keeps top-level numbers only.
static void load_bury_effect_data(UltChar *c, UltFs *fs)
{
    UltPrc p;
    if (!load_prc_fs(fs, "fighter/common/param/effect.prc", &p) && !load_prc_fs(fs, "fighter/common/param/0x0a6bab3522", &p)) return;
    static const char *const kList[2] = { "bury_effect_data", "bury_effect2_data" };
    static const char *const kField[4] = { "frame_ratio", "effect_interval", "effect_scale", "shake_scale" };
    for (u32 k = 0; k < 2; k++) {
        const UltParam *l = ult_prc_getn(&p.root, kList[k]);
        for (u32 r = 0; l && r < 3 && r < l->n; r++)
            for (u32 f = 0; f < 4; f++) {
                const UltParam *v = ult_prc_getn(ult_prc_at(l, r), kField[f]);
                c->bury_fx[k][r][f] = v ? ult_prc_num(v) : 0.0F;
            }
    }
    ult_prc_free(&p);
}

// item.prc's item_throw_data (motion_kind, speed, angle, power per row): the speed and angle of a held item's throw by the throw's motion (claim ult.item.throw-data)
static void load_item_throw_data(UltChar *c, UltFs *fs)
{
    UltPrc p;
    c->nitem_throw = 0;
    if (!load_prc_fs(fs, "fighter/common/param/item.prc", &p) && !load_prc_fs(fs, "fighter/common/param/0x085694261f", &p)) return;
    const UltParam *l = ult_prc_getn(&p.root, "item_throw_data");
    for (u32 r = 0; l && r < l->n && c->nitem_throw < ULT_MAX_ITEM_THROW; r++) {
        const UltParam *row = ult_prc_at(l, r);
        const UltParam *m = ult_prc_getn(row, "motion_kind"), *sp = ult_prc_getn(row, "speed"), *an = ult_prc_getn(row, "angle");
        if (!m || m->type != ULT_P_HASH || !sp || !an) continue;
        c->item_throw_motion[c->nitem_throw] = m->h & 0xFFFFFFFFFFull;
        c->item_throw_speed[c->nitem_throw] = ult_prc_num(sp);
        c->item_throw_angle[c->nitem_throw++] = ult_prc_num(an);
    }
    ult_prc_free(&p);
}

// hash40 of each bone's lowercase name (vl.prc and the ATTACK scripts name bones this way).
static u64 *bone_hashes(const UltFighter *f)
{
    u64 *h = calloc(f->skel.nbones ? f->skel.nbones : 1, sizeof *h);
    for (u32 b = 0; f->have_skel && b < f->skel.nbones; b++) {
        char low[64];
        size_t k = 0;
        for (; f->skel.bone[b].name[k] && k + 1 < sizeof low; k++) {
            char ch = f->skel.bone[b].name[k];
            low[k] = ch >= 'A' && ch <= 'Z' ? (char)(ch + 32) : ch;
        }
        low[k] = 0;
        h[b] = ult_hash40(low);
    }
    return h;
}

// The hurtboxes: vl.prc hit_data, one capsule per entry (offset1, offset2 in the node's space, size),
// in the order the game's HitModule keeps them (the probe's hurtbox ids).
static void load_hurtboxes(UltChar *c, const UltFighter *f, const char *part)
{
    c->nhurt = 0;
    char key[48];
    if (part) snprintf(key, sizeof key, "hit_data_%s", part);   // (a part's: hit_data_tico, its node "node")
    else snprintf(key, sizeof key, "hit_data");
    const UltParam *list = f->have_vl ? ult_prc_getn(&f->vl.root, key) : NULL;
    for (u32 i = 0; list && i < list->n && c->nhurt < SM_HURTBOXES; i++) {
        const UltParam *st = ult_prc_at(list, i);
        UltHurtDef *d = &c->hurt[c->nhurt++];
        const UltParam *node = ult_prc_getn(st, "node_id");
        if (!node) node = ult_prc_getn(st, "node");
        d->node = node ? node->h : 0;
        d->bone = ult_bone_find(c, d->node);
        // King Dedede's stomach node (virtualwaist) is not a joint of the skeleton: the game's box stands exactly where the offsets put it in the Waist joint's frame (sp_dedede_inhale_hit,
        // sp_dedede_inhale_spit: all 8 ticks' ends equal); claim ult.dedede.stomach-node
        if (d->bone < 0 && d->node == ult_hash40("virtualwaist")) d->bone = ult_bone_find(c, ult_hash40("waist"));
        d->a = v3(ult_prc_num(ult_prc_getn(st, "offset1_x")), ult_prc_num(ult_prc_getn(st, "offset1_y")),
                  ult_prc_num(ult_prc_getn(st, "offset1_z")));
        d->b = v3(ult_prc_num(ult_prc_getn(st, "offset2_x")), ult_prc_num(ult_prc_getn(st, "offset2_y")),
                  ult_prc_num(ult_prc_getn(st, "offset2_z")));
        d->radius = ult_prc_num(ult_prc_getn(st, "size"));
        const UltParam *part = ult_prc_getn(st, "part"), *height = ult_prc_getn(st, "height");
        d->part = !part ? ULT_HPART_BODY
                  : part->h == ult_hash40("collision_part_body") ? ULT_HPART_BODY
                  : part->h == ult_hash40("collision_part_legs") ? ULT_HPART_LEGS
                  : part->h == ult_hash40("collision_part_head") ? ULT_HPART_HEAD : ULT_HPART_OTHER;
        d->pbit = !part ? 1
                  : part->h == ult_hash40("collision_part_body") ? 1
                  : part->h == ult_hash40("collision_part_etc") ? 2
                  : part->h == ult_hash40("collision_part_legs") ? 4
                  : part->h == ult_hash40("collision_part_body_legs") ? 8
                  : part->h == ult_hash40("collision_part_head") ? 16 : 1;
        d->height = !height ? 1 : height->h == ult_hash40("hit_height_low") ? 0 : height->h == ult_hash40("hit_height_high") ? 2 : 1;
        const UltParam *dst = ult_prc_getn(st, "status");
        d->off = dst && dst->h == ult_hash40("hit_status_off");
        // Yoshi's shell: the last entry (node rot, size 5.5) is off but while the Egg Roll's script turns it on (sp_yoshi_roll_a 351 .. 363; the game's idle records show it off, and with it on at
        // 0.86 deep in the Inhale's box the catch was two ticks early, sp_kirby_copy_yoshi); claim ult.yoshi.shell-hurtbox
        if (!strcmp(key, "hit_data") && node && node->h == ult_hash40("rot") && d->radius == 5.5F && ((i + 1 == list->n && !strcmp(c->base.name, "yoshi")) || !strcmp(c->base.name, "sonic"))) d->off = true;   // (Sonic's spin ball likewise, sp_sonic_homing_stand 322: on with the homing / spin, off with size 0 before)
        // King Dedede's stomach (the last entry, node virtualwaist, size 8.5) is off until his swallow turns it on: the game's idle records show it off with size 0 (sp_dedede_air),
        // intangible in SPECIAL_N_SWALLOW, normal in the EAT_WAIT (sp_dedede_inhale_hit); claim ult.dedede.stomach-hurtbox
        if (!strcmp(key, "hit_data") && node && node->h == ult_hash40("virtualwaist") && !strcmp(c->base.name, "dedede")) d->off = true;
        // Palutena's virtualshield box (size 1.4) is off the same way (the first records of the recorded runs: off, size 0)
        if (!strcmp(key, "hit_data") && node && node->h == ult_hash40("virtualshield") && !strcmp(c->base.name, "palutena")) d->off = true;
    }
    c->nvhit = 0;
    c->purin_hair[0] = c->purin_hair[1] = c->purin_body = -1;
    if (!part && !strcmp(c->base.name, "purin")) {
        c->purin_hair[0] = ult_bone_find(c, ult_hash40("hair1"));
        c->purin_hair[1] = ult_bone_find(c, ult_hash40("hair2"));
        c->purin_body = ult_bone_find(c, ult_hash40("body"));
    }
    const UltParam *vh = !part && f->have_vl ? ult_prc_getn(&f->vl.root, "virtual_node_data_hit") : NULL;
    for (u32 i = 0; vh && i < vh->n && c->nvhit < SM_HURTBOXES; i++) {
        const UltParam *st = ult_prc_at(vh, i), *node = ult_prc_getn(st, "node"), *par = ult_prc_getn(st, "node_parent");
        if (!node || !par) continue;
        struct UltVHit *v = &c->vhit[c->nvhit++];
        v->node = node->h;
        v->bone = ult_bone_find(c, par->h);
        v->off = v3(ult_prc_num(ult_prc_getn(st, "x")), ult_prc_num(ult_prc_getn(st, "y")), ult_prc_num(ult_prc_getn(st, "z")));
    }
}

// The legs' IK chains: fighter/<name>/motion/body/c00/ik.prc (claim ult.anim.ik-prc). The operators
// list names each operator and its type; a parallel list (key 0x0a24061b83, no label) names its
// parameter struct. ikfootl / ikfootr (ktwobone) are the legs slope! switches.
static s16 bone_by_hash(const UltChar *c, u64 h) { return ult_bone_find(c, h); }

// The joints a turn of joint j moves: j and its descendants (parents come before children).
static u8 subtree(const UltChar *c, s16 j, s16 *out)
{
    u8 n = 0;
    for (u32 b = (u32)j; b < c->skel.njoints; b++) {
        s16 p = (s16)b;
        while (p >= 0 && p != j) p = c->skel.parent[p];
        if (p != j) continue;
        if (n == ULT_IK_SUB) return 0xFF;
        out[n++] = (s16)b;
    }
    return n;
}

static void load_leg_ik(UltChar *c, const char *name, UltFs *fs)
{
    for (int k = 0; k < 2; k++) c->leg_ik[k].joint[0] = c->leg_ik[k].joint[1] = c->leg_ik[k].joint[2] = -1;
    char path[192];
    snprintf(path, sizeof path, "fighter/%s/motion/body/c00/ik.prc", name);
    const char *req[1] = { path };
    ult_fs_fetch(fs, req, 1);
    UltPrc p;
    if (!c->skel.njoints || !load_prc_fs(fs, path, &p)) return;
    const UltParam *ops = ult_prc_getn(&p.root, "operators");
    const UltParam *params = ult_prc_get(&p.root, 0x0a24061b83ull);
    for (u32 i = 0; ops && params && i < ops->n && i < params->n; i++) {
        const UltParam *op = ult_prc_at(ops, i), *nm = ult_prc_getn(op, "name"), *ty = ult_prc_getn(op, "type");
        const UltParam *pn = ult_prc_at(params, i);
        if (!nm || !ty || !pn || ty->h != ult_hash40("ktwobone")) continue;
        int k = nm->h == ult_hash40("ikfootl") ? 0 : nm->h == ult_hash40("ikfootr") ? 1 : -1;
        const UltParam *st = k >= 0 ? ult_prc_get(&p.root, pn->h) : NULL;
        if (!st) continue;
        UltLegIk *L = &c->leg_ik[k];
        static const char *const kBone[3] = { "start_bonename", "middle_bonename", "end_bonename" };
        s16 j[3];
        for (int b = 0; b < 3; b++) {
            const UltParam *bn = ult_prc_getn(st, kBone[b]);
            j[b] = bn ? bone_by_hash(c, bn->h) : -1;
        }
        if (j[0] < 0 || j[1] < 0 || j[2] < 0) continue;
        u8 n0 = subtree(c, j[0], L->sub[0]), n1 = subtree(c, j[1], L->sub[1]);
        if (n0 == 0xFF || n1 == 0xFF) {
            fprintf(stderr, "ultimate: %s: leg IK chain moves more than %d joints; off\n", name, ULT_IK_SUB);
            continue;
        }
        L->nsub[0] = n0, L->nsub[1] = n1;
        const UltParam *pole = ult_prc_getn(st, "pole_vector");
        L->pole[0] = ult_prc_num(ult_prc_getn(pole, "x"));
        L->pole[1] = ult_prc_num(ult_prc_getn(pole, "y"));
        L->pole[2] = ult_prc_num(ult_prc_getn(pole, "z"));
        const UltParam *lim = ult_prc_getn(st, "enable_middle_limit");
        L->limit = lim && lim->i != 0;
        // degrees in the file, radians in the operator (+0x50 max, +0x54 min)
        L->lim[0] = ult_prc_num(ult_prc_getn(st, "max_cos_angle")) * (ULT_PI / 180.0F);
        L->lim[1] = ult_prc_num(ult_prc_getn(st, "min_cos_angle")) * (ULT_PI / 180.0F);
        L->weight[0] = ult_prc_num(ult_prc_getn(st, "start_weight"));
        L->weight[1] = ult_prc_num(ult_prc_getn(st, "middle_weight"));
        L->joint[0] = j[0], L->joint[1] = j[1], L->joint[2] = j[2];
    }
    ult_prc_free(&p);
}

// The ledge catch box: vl.prc cliff_hang_data[0] (claim ult.cliff.catch-box).
// The fighter's own params (vl.prc): the numeric leaves of each top-level struct, and of the first
// entry of each top-level list of structs (the entry the fighter uses; the others are for its
// alternate costumes' variants, zeros in Fox's), keyed by group and name.
static void load_vl(UltChar *c, const UltFighter *f)
{
    const UltParam *r = f->have_vl ? &f->vl.root : NULL;
    u32 cap = 0;
    for (u32 i = 0; r && i < r->n; i++) {
        const UltParam *g = &r->kid[i];
        const UltParam *st = g->type == ULT_P_STRUCT ? g : g->type == ULT_P_LIST && g->n && g->kid[0].type == ULT_P_STRUCT ? &g->kid[0] : NULL;
        if (st) cap += st->n;
        // a list's later structs too (ult_vl_at: Steve's mining tables, 100 rows)
        for (u32 j = 1; g->type == ULT_P_LIST && j < g->n; j++)
            if (g->kid[j].type == ULT_P_STRUCT) cap += g->kid[j].n;
        // a list of numbers (Pit's fly_speed_y): entry j under the name "0x<j>"
        if (g->type == ULT_P_LIST) cap += g->n;
    }
    c->vl = calloc(cap ? cap : 1, sizeof *c->vl);
    u32 k = 0;
    for (u32 i = 0; r && i < r->n; i++) {
        const UltParam *g = &r->kid[i];
        const UltParam *st = g->type == ULT_P_STRUCT ? g : g->type == ULT_P_LIST && g->n && g->kid[0].type == ULT_P_STRUCT ? &g->kid[0] : NULL;
        for (u32 m = 0; st && m < st->n; m++)
            if (st->kid[m].type >= ULT_P_BOOL && st->kid[m].type <= ULT_P_F32)
                c->vl[k++] = (UltParamKV){ ult_vl_key(r->key[i], st->key[m]), ult_prc_num(&st->kid[m]) },
                ult_tune_vl_note(r->key[i], 0, st->key[m], c->vl[k - 1].hash);
        for (u32 j = 0; g->type == ULT_P_LIST && j < g->n; j++)
            if (g->kid[j].type >= ULT_P_BOOL && g->kid[j].type <= ULT_P_F32)
                c->vl[k++] = (UltParamKV){ ult_vl_key(r->key[i], (u64)j), ult_prc_num(&g->kid[j]) },
                ult_tune_vl_note(r->key[i], 0, (u64)j, c->vl[k - 1].hash);
        for (u32 j = 1; g->type == ULT_P_LIST && j < g->n; j++) {
            const UltParam *sj = &g->kid[j];
            if (sj->type != ULT_P_STRUCT) continue;
            for (u32 m = 0; m < sj->n; m++)
                if (sj->kid[m].type >= ULT_P_BOOL && sj->kid[m].type <= ULT_P_F32)
                    c->vl[k++] = (UltParamKV){ ult_vl_key(ult_vl_row(r->key[i], j), sj->key[m]), ult_prc_num(&sj->kid[m]) },
                    ult_tune_vl_note(r->key[i], j, sj->key[m], c->vl[k - 1].hash);
        }
    }
    qsort(c->vl, k, sizeof *c->vl, cmp_kv);
    c->nvl = k;
}

// The fighter-adjust ratio of a stat point (vl.prc param_adjust: attack_point, move_point; only Dr. Mario has one). ref: a float table in main's rodata (13.0.2
// +0x453D68C, entries for points 1 .. 200), which is three straight pieces, in thousandths: 8 a point to 50 (0.4), then 6 a point to 100 (0.7), then 3 a point to
// 200 (1.0). Each entry is the correctly rounded float of the decimal, so one division by 1000 gives it (claim ult.adjust.points).
static f32 adjust_ratio(f32 point)
{
    s32 p = (s32)((point < 0.0F ? -point : point) + 0.5F);   // (the points are whole numbers)
    if (p < 1) return 0.0F;
    if (p > 200) p = 200;
    s32 milli = p <= 50 ? 8 * p : p <= 100 ? 400 + 6 * (p - 50) : 700 + 3 * (p - 100);
    return (f32)milli / 1000.0F;
}

// param_adjust's effect on the fighter (claim ult.adjust.points). ref: the fighter's start (main+0xCC8F20): the attack point p > 0 makes the attack multiplier 1 + T(p)
// (p < 0: 1 - 0.4 T), set on his AttackModule and copied to the weapons he makes (1.176 at 22); the move point q < 0 makes one factor per speed class k, 1 + (b_k - 1) T(|q|)
// (0.7942 for the class whose floor is 0.58 at -65). Classes read off the traces, the ones the game's lua / C++ scale by speed: ground (floor 0.58: walk, dash and run speeds and
// accelerations, scaled in the fighter_param table the game answers from), air drift (0.52: air_speed_x_stable, air_brake_x, air_accel_x_*) and the launch speed of a short hop
// and of an air jump (0.72, c->adjust_jump). Classes not met in a trace are not modelled (positive move points, roll / dodge / ledge speeds ...).
static void scale_fp(UltChar *c, const char *const *names, u32 n, f32 m)
{
    for (u32 i = 0; i < n; i++) {
        u64 h = ult_hash40(names[i]);
        for (u32 k = 0; k < c->nfp; k++)
            if (c->fp[k].hash == h) c->fp[k].value *= m;
    }
}

static void apply_adjust(UltChar *c)
{
    c->adjust_attack = c->adjust_jump = 1.0F;
    f32 ap = kv_find_def(c->vl, c->nvl, ult_vl_key(ult_hash40("param_adjust"), ult_hash40("attack_point")), 0.0F);
    f32 mp = kv_find_def(c->vl, c->nvl, ult_vl_key(ult_hash40("param_adjust"), ult_hash40("move_point")), 0.0F);
    if (ap > 0.0F) c->adjust_attack = 1.0F + adjust_ratio(ap);
    if (mp < 0.0F) {
        f32 t = adjust_ratio(mp);
        static const char *const kGround[] = { "dash_speed", "walk_speed_max", "walk_accel_mul", "walk_accel_add", "run_speed_max", "run_accel_mul", "run_accel_add" };
        static const char *const kAir[] = { "air_speed_x_stable", "air_brake_x", "air_accel_x_mul", "air_accel_x_add" };
        scale_fp(c, kGround, sizeof kGround / sizeof *kGround, 1.0F + (0.58F - 1.0F) * t);
        scale_fp(c, kAir, sizeof kAir / sizeof *kAir, 1.0F + (0.52F - 1.0F) * t);
        c->adjust_jump = 1.0F + (0.72F - 1.0F) * t;
    }
}

// A param's key: its name's hash40, or "0x<hash40>" for a param ParamLabels doesn't name.
static u64 param_key(const char *name)
{
    return name[0] == '0' && name[1] == 'x' ? strtoull(name, NULL, 16) : ult_hash40(name);
}

f32 ult_vl(const World *w, const Entity *e, const char *group, const char *name)
{
    const UltChar *c = ult_char(w, e);
    if (e->kind == SM_KIND_FIGHTER && !strncmp(group, "param_special_", 14) && sm_mii_class(c->base.name) >= 0) return ult_param_hash_def(w, e, param_key(group), param_key(name), 0.0F);   // (the loadout's row)
    u64 key = ult_vl_key(param_key(group), param_key(name));
    f32 v = vl_find_def(w, e, c, key, -1.0e30F);
    if (v > -1.0e29F) return v;
    const UltChar *dc = ult_kirby_donor(w, e);   // (a copy: the donor's table, claim ult.kirby.copy-params)
    return dc ? vl_find_def(w, e, dc, key, 0.0F) : 0.0F;
}

bool ult_vl_has(const World *w, const Entity *e, const char *group, const char *name)
{
    const UltChar *c = ult_char(w, e);
    return kv_find_def(c->vl, c->nvl, ult_vl_key(param_key(group), param_key(name)), -1.0e30F) != -1.0e30F;
}

f32 ult_vl_at(const World *w, const Entity *e, const char *group, u32 row, const char *name)
{
    const UltChar *c = ult_char(w, e);
    return vl_find_def(w, e, c, ult_vl_key(ult_vl_row(param_key(group), row), param_key(name)), 0.0F);
}

ScriptId ult_article_script(const UltChar *c, const char *agent, const char *name)
{
    u64 a = ult_hash40(agent), n = ult_hash40(name);
    for (u32 i = 0; i < c->nascripts; i++)
        if (c->ascripts[i].agent == a && c->ascripts[i].name == n) return c->ascripts[i].script;
    return 0;
}

// The same by the script's name hash (a weapon motion's `game_script`, the motion list's own name for it; wave 37d: Byleth's axe)
ScriptId ult_article_script_h(const UltChar *c, const char *agent, u64 name)
{
    u64 a = ult_hash40(agent);
    for (u32 i = 0; i < c->nascripts; i++)
        if (c->ascripts[i].agent == a && c->ascripts[i].name == name) return c->ascripts[i].script;
    return 0;
}

static void load_cliff_hang(UltChar *c, const UltFighter *f)
{
    const UltParam *list = f->have_vl ? ult_prc_getn(&f->vl.root, "cliff_hang_data") : NULL;
    const UltParam *st = list ? ult_prc_at(list, 0) : NULL;
    static const char *const kKey[4] = { "p1_x", "p1_y", "p2_x", "p2_y" };
    for (int k = 0; k < 4; k++) c->cliff_hang[k] = st ? ult_prc_num(ult_prc_getn(st, kKey[k])) : 0.0F;
    const UltParam *st1 = list ? ult_prc_at(list, 1) : NULL;
    for (int k = 0; k < 4; k++) c->cliff_hang1[k] = st1 ? ult_prc_num(ult_prc_getn(st1, kKey[k])) : c->cliff_hang[k];
    for (int j = 0; j < 6; j++) {
        const UltParam *stj = list ? ult_prc_at(list, (u32)(2 + j)) : NULL;
        for (int k = 0; k < 4; k++) c->cliff_hang2n[j][k] = stj ? ult_prc_num(ult_prc_getn(stj, kKey[k])) : c->cliff_hang[k];
    }
}

// The jostle box: vl.prc jostle_map_coll_data (nodes by hash40 of the bone's lowercase name, with an
// offset in the node's space), and the solver's constants in battle_object.prc.
static void load_jostle(UltChar *c, const UltFighter *f)
{
    c->njostle = 0;
    const UltParam *list = f->have_vl ? ult_prc_getn(&f->vl.root, "jostle_map_coll_data") : NULL;
    for (u32 i = 0; list && i < list->n && c->njostle < ULT_MAX_JOSTLE; i++) {
        const UltParam *st = ult_prc_at(list, i);
        const UltParam *node = ult_prc_getn(st, "node");
        // (by the skeleton's names: c->bone_hash, set before)
        s16 idx = node && f->have_skel ? ult_bone_find(c, node->h) : -1;
        if (idx < 0 && node && node->h == ULT_JOSTLE_TOP_HASH) idx = ULT_JOSTLE_ROOT;   // (the model's root "top": a point at the position, with the offset; Piranha Plant lists three, claim ult.jostle.root-node)
        c->jostle_node[c->njostle] = idx;
        Vec3 o = v3(ult_prc_num(ult_prc_getn(st, "offset_x")), ult_prc_num(ult_prc_getn(st, "offset_y")),
                    ult_prc_num(ult_prc_getn(st, "offset_z")));
        c->jostle_off[c->njostle][0] = o.x;
        c->jostle_off[c->njostle][1] = o.y;
        c->jostle_off[c->njostle][2] = o.z;
        c->njostle++;
    }
    // the reflector's node (param_reflector row 0): "top" for most tables, which ult_reflector_script places by the position; Zelda's Nayru's Love names her hip (PB-X-ULTSIM)
    c->reflector_node = 0;
    list = f->have_vl ? ult_prc_getn(&f->vl.root, "param_reflector") : NULL;
    if (list && list->n > 0 && f->have_skel) {
        const UltParam *node = ult_prc_getn(ult_prc_at(list, 0), "node");
        s16 idx = node && node->h != ULT_JOSTLE_TOP_HASH ? ult_bone_find(c, node->h) : -1;
        if (idx >= 0) c->reflector_node = (s16)(idx + 1);
    }
    // the ground shape's own list (GroundModule's rhombus): equal to the jostle list for most fighters; Dark Samus adds her right hand, Giga Bowser has no `bust` node
    c->nmap = 0;
    list = f->have_vl ? ult_prc_getn(&f->vl.root, "map_coll_data") : NULL;
    for (u32 i = 0; list && i < list->n && c->nmap < ULT_MAX_JOSTLE; i++) {
        const UltParam *st = ult_prc_at(list, i);
        const UltParam *node = ult_prc_getn(st, "node");
        s16 idx = node && f->have_skel ? ult_bone_find(c, node->h) : -1;
        if (idx < 0 && node && node->h == ULT_JOSTLE_TOP_HASH) idx = ULT_JOSTLE_ROOT;
        c->map_node[c->nmap] = idx;
        c->map_off[c->nmap][0] = ult_prc_num(ult_prc_getn(st, "offset_x"));
        c->map_off[c->nmap][1] = ult_prc_num(ult_prc_getn(st, "offset_y"));
        c->map_off[c->nmap][2] = ult_prc_num(ult_prc_getn(st, "offset_z"));
        c->nmap++;
    }
    UltPrc p;
    c->nbo = 0;
    c->bo = NULL;
    const char *path = "fighter/common/param/#0x11dc427172";   // battle_object.prc (no label in the lists)
    const char *req[1] = { path };
    ult_fs_fetch(s_fs, req, 1);
    if (load_prc_file(path, &p)) {
        c->bo = param_table(&p.root, &c->nbo);
        ult_prc_free(&p);
    }
}

// The idle-motion tables (wait_anim_table, squat_wait_anim_table: {motion_kind, frame = weight},
// ended by motion_kind "invalid") in fighter/<name>/param/#0x112a8760d5 (a file with no name in
// the label lists).
static void read_anim_table(const UltParam *list, UltWaitAnim *out, u32 *n)
{
    *n = 0;
    for (u32 i = 0; list && i < list->n && *n < ULT_MAX_WAIT_ANIMS; i++) {
        const UltParam *m = ult_prc_getn(ult_prc_at(list, i), "motion_kind");
        const UltParam *f = ult_prc_getn(ult_prc_at(list, i), "frame");
        if (!m || m->h == ult_hash40("invalid")) break;
        out[(*n)++] = (UltWaitAnim){ m->h, (s32)ult_prc_int(f) };
    }
}

static void load_wait_tables(UltChar *c, const char *name, UltFs *fs)
{
    char path[160];
    snprintf(path, sizeof path, "fighter/%s/param/#0x112a8760d5", name);
    const char *req[1] = { path };
    ult_fs_fetch(fs, req, 1);
    UltPrc p;
    bool ok = load_prc_fs(fs, path, &p);
    if (!ok && !strcmp(name, "koopag")) {
        // Giga Bowser has no parameter file of his own in the data; the game's wait choice for him is Bowser's table (sp_koopag_ground 219: wait_2 after the first wait)
        snprintf(path, sizeof path, "fighter/koopa/param/#0x112a8760d5");
        ult_fs_fetch(fs, req, 1);
        ok = load_prc_fs(fs, path, &p);
    }
    if (!ok) {
        c->wait_anims[0] = (UltWaitAnim){ ult_hash40("wait"), 100 };
        c->nwait = 1;
        return;
    }
    read_anim_table(ult_prc_getn(&p.root, "wait_anim_table"), c->wait_anims, &c->nwait);
    read_anim_table(ult_prc_getn(&p.root, "squat_wait_anim_table"), c->squat_wait_anims, &c->nsquat_wait);
    // param_visibility_data_body: the visibility sets (claim ult.model.visibility-sets)
    {
        const UltParam *vd = ult_prc_getn(&p.root, "param_visibility_data_body");
        const UltParam *sets = vd ? ult_prc_getn(vd, "param_set") : NULL;
        c->nvis = 0, c->nvis_node = 0;
        for (u32 i = 0; sets && i < sets->n && c->nvis < ULT_VIS_SETS; i++) {
            const UltParam *st = ult_prc_at(sets, i), *no = ult_prc_getn(st, "no"), *grp = ult_prc_getn(st, "param_group"), *rs = ult_prc_getn(st, "reset");
            if (!no || no->h == ult_hash40("invalid") || !grp) continue;
            u32 k = c->nvis;
            c->vis_set[k] = no->h, c->vis_nopt[k] = 0, c->vis_reset[k] = 0;
            for (u32 g = 0; g < grp->n && c->vis_nopt[k] < ULT_VIS_OPTS; g++) {
                const UltParam *op = ult_prc_at(grp, g), *gh = ult_prc_getn(op, "group"), *nodes = ult_prc_getn(op, "param_node");
                if (!gh) continue;
                u32 o = c->vis_nopt[k]++;
                c->vis_opt[k][o] = gh->h, c->vis_first[k][o] = c->nvis_node, c->vis_n[k][o] = 0;
                if (rs && rs->h == gh->h) c->vis_reset[k] = (u8)o;
                for (u32 q = 0; nodes && q < nodes->n && c->nvis_node < ULT_VIS_NODES; q++) {
                    const UltParam *nh = ult_prc_at(nodes, q);
                    if (nh && nh->type == ULT_P_HASH) c->vis_node[c->nvis_node++] = nh->h, c->vis_n[k][o]++;
                }
            }
            if (c->vis_nopt[k]) c->nvis++;
        }
        memset(c->vis_flip, 0xff, sizeof c->vis_flip);
        const UltParam *fl = vd ? ult_prc_getn(vd, "param_flip") : NULL;
        for (u32 i = 0; fl && i < fl->n; i++) {
            const UltParam *st = ult_prc_at(fl, i), *no = ult_prc_getn(st, "no"), *to = ult_prc_getn(st, "flip");
            s32 a = -1, b = -1;
            for (u32 k = 0; no && to && k < c->nvis; k++) {
                if (c->vis_set[k] == no->h) a = (s32)k;
                if (c->vis_set[k] == to->h) b = (s32)k;
            }
            if (a >= 0 && b >= 0 && a != b) c->vis_flip[a] = (u8)b;
        }
    }
    // virtual_node_data: the nodes named by hash40 0x14d5b6ea53 and 0x142fb9d730 (no label; a joint and an offset) widen the knock-back edge (ref: main+0x6D8560)
    const UltParam *vn = ult_prc_getn(&p.root, "virtual_node_data");
    c->nedge = 0;
    c->nvnode = 0;
    for (u32 i = 0; vn && i < vn->n && c->nvnode < ULT_MAX_VNODES; i++) {
        const UltParam *st = ult_prc_at(vn, i), *node = ult_prc_getn(st, "node"), *par = ult_prc_getn(st, "node_parent");
        if (!node || !par) continue;
        const u32 k = c->nvnode++;
        c->vnode_h[k] = node->h, c->vnode_par[k] = par->h;
        static const char *const kOff[3] = { "x", "y", "z" }, *const kRot[3] = { "rot_x", "rot_y", "rot_z" };
        for (int a = 0; a < 3; a++) c->vnode_off[k][a] = ult_prc_num(ult_prc_getn(st, kOff[a])), c->vnode_rot[k][a] = ult_prc_num(ult_prc_getn(st, kRot[a]));
    }
    for (u32 i = 0; vn && i < vn->n && c->nedge < 2; i++) {
        const UltParam *st = ult_prc_at(vn, i), *node = ult_prc_getn(st, "node"), *par = ult_prc_getn(st, "node_parent");
        if (!node || !par || (node->h != 0x14d5b6ea53ULL && node->h != 0x142fb9d730ULL)) continue;
        c->edge_par[c->nedge] = par->h;
        c->edge_off[c->nedge] = v3(ult_prc_num(ult_prc_getn(st, "x")), ult_prc_num(ult_prc_getn(st, "y")), ult_prc_num(ult_prc_getn(st, "z")));
        c->nedge++;
    }
    ult_prc_free(&p);
}

static void char_free(CharData *cd)
{
    UltChar *c = (UltChar *)cd;
    free(c->fp);
    free(c->common);
    free(c->pm);
    free(c->bo);
    free(c->motions);
    free(c->bone_hash);
    free(c->wide_head);
    free(c->vl);
    ult_tune_free(c);
    free(c->ascripts);
    free(c->afx);
    free(c->asnd);
    free(c->asfx);
    free(c->cfx);
    free(c->sfx);
    free(c->teamcol);
    for (u32 i = 0; i < c->nwpath; i++) free(c->wpath[i].p);
    free(c->wpath);
    free(c->throwoff);
    free((void *)c->skel.parent);
    free((void *)c->skel.rest_translate);
    free((void *)c->skel.rest_rotate);
    free((void *)c->skel.rest_scale);
    free((void *)c->skel.rest_quat);
    free((void *)c->base.name);
    free(c);
}

void ult_char_free(CharData *cd) { char_free(cd); }

// --- MatchAssets serialization (GameModule.char_save) ----------------------------------------
// Everything the sim (and the render side's posing, ult_pose_world) reads of an UltChar.

static void put_u64(SmWriter *w, u64 v)
{
    sm_put_u32(w, (u32)v);
    sm_put_u32(w, (u32)(v >> 32));
}

static void put_v3(SmWriter *w, Vec3 v) { sm_put_f32(w, v.x), sm_put_f32(w, v.y), sm_put_f32(w, v.z); }

static void put_kv(SmWriter *w, const UltParamKV *t, u32 n)
{
    sm_put_u32(w, n);
    for (u32 i = 0; i < n; i++) put_u64(w, t[i].hash), sm_put_f32(w, t[i].value);
}

void ult_char_save(const MatchAssets *a, const CharData *cd, SmWriter *w)
{
    (void)a;
    const UltChar *c = (const UltChar *)cd;
    sm_put_u32(w, (u32)c->base.kind);
    sm_put_str(w, c->base.name);
    put_kv(w, c->fp, c->nfp);
    put_kv(w, c->common, c->ncommon);
    put_kv(w, c->pm, c->npm);
    put_kv(w, c->bo, c->nbo);
    sm_put_u8(w, c->njostle);
    for (int i = 0; i < ULT_MAX_JOSTLE; i++) {
        sm_put_u16(w, (u16)c->jostle_node[i]);
        for (int k = 0; k < 3; k++) sm_put_f32(w, c->jostle_off[i][k]);
    }
    sm_put_u8(w, c->nmap);
    for (int i = 0; i < ULT_MAX_JOSTLE; i++) {
        sm_put_u16(w, (u16)c->map_node[i]);
        for (int k = 0; k < 3; k++) sm_put_f32(w, c->map_off[i][k]);
    }
    put_u64(w, c->trail_rebound_motion[0]), put_u64(w, c->trail_rebound_motion[1]);
    sm_put_u32(w, c->nwait);
    sm_put_u32(w, c->nsquat_wait);
    for (int i = 0; i < ULT_MAX_WAIT_ANIMS; i++) {
        put_u64(w, c->wait_anims[i].kind), sm_put_u32(w, (u32)c->wait_anims[i].weight);
        put_u64(w, c->squat_wait_anims[i].kind), sm_put_u32(w, (u32)c->squat_wait_anims[i].weight);
    }
    sm_put_u32(w, c->nmotions);
    for (u32 i = 0; i < c->nmotions; i++) {
        const UltMotionDef *m = &c->motions[i];
        put_u64(w, m->kind);
        sm_put_u32(w, m->clip);
        sm_put_f32(w, m->end);
        sm_put_u16(w, m->flags);
        sm_put_u8(w, m->blend);
        sm_put_u8(w, m->cancel_frame);
        sm_put_u8(w, m->xlu_end);
        sm_put_u8(w, m->xlu_start);
        sm_put_u8(w, m->no_stop_intp);
        for (int k = 0; k < 3; k++) sm_put_f32(w, m->trans_end[k]);
        put_u64(w, m->game_script);
        sm_put_u32(w, m->game);
        sm_put_u32(w, m->expr);
        sm_put_u32(w, m->sound);
        for (int k = 0; k < (SM_MAX_BONES + 31) / 32; k++) sm_put_u32(w, m->comp_scale[k]);
    }
    sm_put_u16(w, (u16)c->trans);
    const Skeleton *sk = &c->skel;
    sm_put_u16(w, sk->njoints);
    for (u16 j = 0; j < sk->njoints; j++) {
        sm_put_u16(w, (u16)sk->parent[j]);
        put_v3(w, sk->rest_translate[j]);
        put_v3(w, sk->rest_rotate[j]);
        put_v3(w, sk->rest_scale[j]);
        for (int k = 0; k < 4; k++) sm_put_f32(w, sk->rest_quat[j][k]);
        put_u64(w, c->bone_hash[j]);
    }
    sm_put_u32(w, c->nhurt);
    for (u32 i = 0; i < c->nhurt; i++) {
        const UltHurtDef *h = &c->hurt[i];
        sm_put_u16(w, (u16)h->bone);
        sm_put_u8(w, h->part);
        sm_put_u8(w, h->pbit);
        sm_put_u8(w, h->height);
        put_v3(w, h->a);
        put_v3(w, h->b);
        sm_put_f32(w, h->radius);
        put_u64(w, h->node);
    }
    for (int k = 0; k < 2; k++) {
        const UltLegIk *L = &c->leg_ik[k];
        for (int j = 0; j < 3; j++) sm_put_u16(w, (u16)L->joint[j]);
        sm_put_u8(w, L->limit);
        for (int j = 0; j < 3; j++) sm_put_f32(w, L->pole[j]);
        for (int j = 0; j < SM_ARRAY_COUNT(L->nsub); j++) {   // (the start's and the middle's: reading past them hashed the next fields, pointers among them)
            sm_put_u8(w, L->nsub[j]);
            sm_put_f32(w, L->lim[j]);
            sm_put_f32(w, L->weight[j]);
            for (int q = 0; q < ULT_IK_SUB; q++) sm_put_u16(w, (u16)L->sub[j][q]);
        }
    }
    for (int k = 0; k < 4; k++) sm_put_f32(w, c->cliff_hang[k]);
    put_kv(w, c->vl, c->nvl);
    sm_put_u32(w, c->nascripts);
    for (u32 i = 0; i < c->nascripts; i++) {
        put_u64(w, c->ascripts[i].agent);
        put_u64(w, c->ascripts[i].name);
        sm_put_u32(w, c->ascripts[i].script);
    }
    sm_put_u32(w, c->nasfx);   // (the weapons' sound scripts the sim runs, by motion and by name)
    for (u32 i = 0; i < c->nasfx; i++) {
        put_u64(w, c->asfx[i].agent);
        put_u64(w, c->asfx[i].kind);
        sm_put_u32(w, c->asfx[i].script);
    }
    sm_put_u32(w, c->nasnd);
    for (u32 i = 0; i < c->nasnd; i++) {
        put_u64(w, c->asnd[i].agent);
        put_u64(w, c->asnd[i].name);
        sm_put_u32(w, c->asnd[i].script);
    }
    sm_put_u32(w, c->nalt);
    for (u32 i = 0; i < c->nalt; i++) {
        sm_put_u32(w, (u32)c->alt[i].idx);
        sm_put_u16(w, c->alt[i].thrower);
        sm_put_u32(w, c->alt[i].def.clip);
        sm_put_f32(w, c->alt[i].def.end);
    }
    sm_put_u32(w, c->nthrow);
    for (u32 i = 0; i < c->nthrow; i++) {
        sm_put_u16(w, c->throwoff[i].thrower);
        for (int d = 0; d < 4; d++)
            for (int q = 0; q < 3; q++) sm_put_f32(w, c->throwoff[i].off[d][q]);
    }
    sm_put_u32(w, c->nwpath);
    for (u32 i = 0; i < c->nwpath; i++) {
        put_u64(w, c->wpath[i].part);
        put_u64(w, c->wpath[i].bone);
        put_u64(w, c->wpath[i].motion);
        put_u64(w, c->wpath[i].script);
        put_u64(w, c->wpath[i].anim);
        sm_put_u32(w, c->wpath[i].flags);
        sm_put_u32(w, c->wpath[i].n);
        for (u32 k = 0; k < c->wpath[i].n; k++)
            for (int j = 0; j < 12; j++) sm_put_f32(w, c->wpath[i].p[k][j]);
    }
}

// --- the weapons' animated nodes (claim ult.article.node-path) ------------------------------------------------------
// A weapon whose hitbox rides a node of its own model (Pikachu's thunder jolt: the Sphere swings round the Rot node 13 ahead of it): the node's place in the
// model's space at every tenth of a motion frame of the weapon's first motion, read from fighter/<f>/model/<part>/c00/model.nusktb and
// motion/<part>/c00/main.nuanmb at load.
typedef struct { f32 r[3][3]; f32 t[3]; } WXf;

static void wq_mat(const f32 q[4], f32 m[3][3])
{
    f32 x = q[0], y = q[1], z = q[2], w = q[3];
    m[0][0] = 1.0F - 2.0F * (y * y + z * z); m[0][1] = 2.0F * (x * y - z * w); m[0][2] = 2.0F * (x * z + y * w);
    m[1][0] = 2.0F * (x * y + z * w); m[1][1] = 1.0F - 2.0F * (x * x + z * z); m[1][2] = 2.0F * (y * z - x * w);
    m[2][0] = 2.0F * (x * z - y * w); m[2][1] = 2.0F * (y * z + x * w); m[2][2] = 1.0F - 2.0F * (x * x + y * y);
}

// One bone's world transform (the place and the rotation, in the model's space) over one clip, sampled every tenth of a frame.
static bool sample_bone(UltFighter *f, u32 motion, s32 bone, u64 part_h, u64 bone_h, u64 motion_h, UltChar *c)
{
    const Clip *cl = bone >= 0 ? ult_fighter_clip(f, motion, NULL, NULL) : NULL;
    if (!cl) return false;
    u32 n = (u32)(cl->length * ULT_WPATH_RES) + 1;
    f32 (*p)[12] = calloc(n, sizeof *p);
    const u32 nb = f->skel.nbones;
    BonePose *b = malloc(sizeof *b * nb);
    WXf *W = malloc(sizeof *W * nb);
    for (u32 k = 0; k < n; k++) {
        anim_pose_rest(&f->skel.core, b);
        anim_pose_apply(cl, (f32)k / ULT_WPATH_RES, b, (u16)nb);
        for (u32 j = 0; j < nb; j++) {   // (parents first)
            f32 q[4] = { 0, 0, 0, 1 };
            if (b[j].flags & SM_BONE_QUAT) memcpy(q, b[j].r, sizeof q);
            else anim_euler_to_quat(b[j].r, q);
            anim_quat_normalize(q);
            WXf L;
            wq_mat(q, L.r);
            f32 sc[3] = { b[j].s.x, b[j].s.y, b[j].s.z };
            for (int r = 0; r < 3; r++)
                for (int cc = 0; cc < 3; cc++) L.r[r][cc] *= sc[cc];
            L.t[0] = b[j].t.x, L.t[1] = b[j].t.y, L.t[2] = b[j].t.z;
            s32 par = f->skel.bone[j].parent;
            if (par < 0) {
                W[j] = L;
            } else {
                for (int r = 0; r < 3; r++) {
                    for (int cc = 0; cc < 3; cc++)
                        W[j].r[r][cc] = W[par].r[r][0] * L.r[0][cc] + W[par].r[r][1] * L.r[1][cc] + W[par].r[r][2] * L.r[2][cc];
                    W[j].t[r] = W[par].r[r][0] * L.t[0] + W[par].r[r][1] * L.t[1] + W[par].r[r][2] * L.t[2] + W[par].t[r];
                }
            }
        }
        for (int r = 0; r < 3; r++) {
            p[k][r] = W[bone].t[r];
            for (int cc = 0; cc < 3; cc++) p[k][3 + r * 3 + cc] = W[bone].r[r][cc];
        }
    }
    free(b);
    free(W);
    UltWPath *np = realloc(c->wpath, sizeof *np * (c->nwpath + 1));
    if (!np) {
        free(p);
        return false;
    }
    c->wpath = np;
    c->wpath[c->nwpath++] = (UltWPath){ .part = part_h, .bone = bone_h, .motion = motion_h, .script = f->motions.m[motion].game_script, .flags = f->motions.m[motion].flags, .n = n, .p = p,
                                  .anim = f->motions.m[motion].nanims ? f->motions.m[motion].anim[0] : 0 };
    return true;
}

// A weapon's effect script per motion (claim ult.vfx.weapon-scripts): the weapon's own motion list (fighter/<name>/motion/<article>/c00/motion_list.bin) names each
// motion's effect script among its scripts, as the fighter's does; the script is the one of the article's agent ("<name>_<article>") whose hash is one of them. The
// presentation walks it by the weapon's motion and frame (ult_vfx.c derive_art_scripts). Zelda's Din's Fire: effect_move puts ZELDA_DIN_BULLET on the fire.
// The common effect kinds (claim ult.vfx.req-common): fighter/common/param/effect.prc lists them (id, name = an effect script, priority, status, preserve);
// EffectModule::req_common(id) runs that script on the fighter, its own of the name where its module has one, else the common agent's (Lucario's stored
// full Aura Sphere: charge_max -> effect_chargemax -> common's effect_ChargeMax, a white flash every 6 frames). The common scripts named by the table are
// translated from common.acmd once per fighter (a few dozen short scripts).
// The rows of one of effect.prc's kind lists (id, name = an effect script): the fighter's own script of the name, else the common agent's out of `f`
static struct UltCommonFx *common_fx_rows(MatchAssets *a, const UltChar *c, const UltParam *list, const UltAcmdFile *f, u32 *nout)
{
    struct UltCommonFx *out = calloc(list->n ? list->n : 1, sizeof *out);
    *nout = 0;
    for (u32 i = 0; i < list->n && out; i++) {
        const UltParam *row = ult_prc_at(list, i), *id = ult_prc_get(row, ult_hash40("id")), *nmp = ult_prc_get(row, ult_hash40("name")), *st = ult_prc_get(row, ult_hash40("status"));
        if (!id || !nmp || nmp->type != ULT_P_HASH) continue;
        ScriptId sid = 0;
        for (u32 k = 0; k < c->nascripts && !sid; k++)   // (the fighter's own script of that name first)
            if (c->ascripts[k].agent == c->own_agent && c->ascripts[k].category == ULT_CAT_EFFECT && c->ascripts[k].name == nmp->h) sid = c->ascripts[k].script;
        for (u32 k = 0; f && k < f->n && !sid; k++) {
            char lo[96];   // (the hash is of the lower-case name: effect_ChargeMax)
            u32 q = 0;
            for (; f->s[k].name[q] && q + 1 < sizeof lo; q++) lo[q] = (char)tolower((unsigned char)f->s[k].name[q]);
            lo[q] = 0;
            if (strtoull(f->s[k].name, NULL, 16) != nmp->h && ult_hash40(lo) != nmp->h) continue;
            Script *cp = calloc(1, sizeof *cp);
            u32 *words = malloc(sizeof *words * (f->s[k].script->nwords ? f->s[k].script->nwords : 1));
            if (!cp || !words) { free(cp), free(words); break; }
            memcpy(words, f->s[k].script->words, sizeof *words * f->s[k].script->nwords);
            cp->name = f->s[k].name;
            cp->nwords = f->s[k].script->nwords;
            cp->words = words;
            sid = match_assets_add_script(a, cp);
        }
        if (!sid) continue;
        out[(*nout)++] = (struct UltCommonFx){ id->h, sid, (u8)(st ? ult_prc_int(st) : 0) };
    }
    return out;
}

static void load_common_fx(MatchAssets *a, UltChar *c, UltFs *fs, const char *common, const UltConsts *consts)
{
    UltPrc p;
    // (the file's name is not in the labels: the extracted cache keeps it under its hash, 0x0a6bab3522 = hash40("effect.prc"))
    if (!common || (!load_prc_fs(fs, "fighter/common/param/effect.prc", &p) && !load_prc_fs(fs, "fighter/common/param/0x0a6bab3522", &p))) return;
    // the colour lists (claim ult.vfx.effect-team-colour): a list of structs { r, g, b }, one per player colour
    for (u32 k = 0; k < p.root.n; k++) {
        const UltParam *l = &p.root.kid[k];
        if (l->type != ULT_P_LIST || !l->n) continue;
        const UltParam *e0 = ult_prc_at(l, 0);
        if (!ult_prc_get(e0, ult_hash40("r")) || !ult_prc_get(e0, ult_hash40("g")) || !ult_prc_get(e0, ult_hash40("b"))) continue;
        struct UltTeamCol *nt = realloc(c->teamcol, sizeof *nt * (c->nteamcol + 1));
        if (!nt) break;
        c->teamcol = nt;
        struct UltTeamCol *t = &c->teamcol[c->nteamcol++];
        t->name = p.root.key[k] & 0xFFFFFFFFFFull, t->n = l->n < 9 ? l->n : 9;
        for (u32 i = 0; i < t->n; i++) {
            const UltParam *e = ult_prc_at(l, i);
            t->rgb[i][0] = ult_prc_num(ult_prc_get(e, ult_hash40("r"))), t->rgb[i][1] = ult_prc_num(ult_prc_get(e, ult_hash40("g")));
            t->rgb[i][2] = ult_prc_num(ult_prc_get(e, ult_hash40("b")));
        }
    }
    const UltParam *list = NULL, *slist = NULL;
    for (u32 k = 0; k < p.root.n && !list; k++)
        if (p.root.kid[k].type == ULT_P_LIST && p.root.kid[k].n && ult_prc_get(ult_prc_at(&p.root.kid[k], 0), ult_hash40("id"))) list = &p.root.kid[k];
    // the screen kinds (EffectModule::req_screen: edge_fire3_screen1, bg_criticalhit, just_shield_screen ...), the same rows in their own list
    for (u32 k = 0; k < p.root.n && !slist; k++)
        if (p.root.key[k] == ult_hash40("common_effect_screen_data") && p.root.kid[k].type == ULT_P_LIST && p.root.kid[k].n) slist = &p.root.kid[k];
    if (!list) { ult_prc_free(&p); return; }
    // the common agent's scripts of those names, cut out of common.acmd ("script effect <name> <hash> common <offset>" .. "end")
    size_t cap = 1, len = 0;
    char *sub = calloc(1, cap);
    for (const char *q = common; q && *q;) {
        const char *eol = strchr(q, '\n');
        const size_t ll = eol ? (size_t)(eol - q) + 1 : strlen(q);
        char nm[96], hs[24], ag[48];
        if (!strncmp(q, "script effect ", 14) && sscanf(q + 14, "%95s %23s %47s", nm, hs, ag) == 3 && !strcmp(ag, "common")) {
            const u64 h = strtoull(hs, NULL, 16);
            bool want = false;
            for (u32 i = 0; i < list->n && !want; i++) {
                const UltParam *nmp = ult_prc_get(ult_prc_at(list, i), ult_hash40("name"));
                want = nmp && nmp->type == ULT_P_HASH && nmp->h == h;
            }
            for (u32 i = 0; slist && i < slist->n && !want; i++) {
                const UltParam *nmp = ult_prc_get(ult_prc_at(slist, i), ult_hash40("name"));
                want = nmp && nmp->type == ULT_P_HASH && nmp->h == h;
            }
            const char *end = want ? strstr(q, "\nend\n") : NULL;
            if (end) {
                const size_t bl = (size_t)(end - q) + 5;
                char *ns = realloc(sub, cap + bl);
                if (ns) { sub = ns, cap += bl, memcpy(sub + len, q, bl), len += bl, sub[len] = 0; }
                q = end + 5;
                continue;
            }
        }
        q += ll;
    }
    UltAcmdFile f;
    UltAcmdDiag d;
    memset(&d, 0, sizeof d);
    memset(&f, 0, sizeof f);
    const bool ok = len && ult_acmd_translate_ext(sub, common, consts, &f, &d);
    free(sub);
    c->cfx = common_fx_rows(a, c, list, ok ? &f : NULL, &c->ncfx);
    c->sfx = slist ? common_fx_rows(a, c, slist, ok ? &f : NULL, &c->nsfx) : NULL;
    if (ok) ult_acmd_file_free(&f);
    ult_prc_free(&p);
}

static void load_art_effects(UltChar *c, UltFs *fs, const char *name, char (*parts)[32], u32 nparts)
{
    for (u32 p = 0; p < nparts; p++) {
        char path[160], agent[96];
        snprintf(path, sizeof path, "fighter/%s/motion/%s/c00/motion_list.bin", name, parts[p]);
        snprintf(agent, sizeof agent, "%s_%s", name, parts[p]);
        const u64 ag = ult_hash40(agent);
        const char *req[1] = { path };
        ult_fs_fetch(fs, req, 1);
        u32 n;
        u8 *b = ult_fs_read(fs, path, &n);
        if (!b) continue;
        UltMotionList ml;
        char e[128];
        bool ok = ult_motion_list_parse(b, n, &ml, e, sizeof e);
        free(b);
        if (!ok) continue;
        for (u32 m = 0; m < ml.n; m++)
            for (u32 s = 0; s < ml.m[m].nscripts; s++) {
                ScriptId sid = 0;
                for (u32 i = 0; i < c->nascripts && !sid; i++)
                    if (c->ascripts[i].agent == ag && c->ascripts[i].category == ULT_CAT_EFFECT && c->ascripts[i].name == ml.m[m].script[s]) sid = c->ascripts[i].script;
                if (!sid) continue;
                struct UltArtFx *na = realloc(c->afx, sizeof *na * (c->nafx + 1));
                if (!na) break;
                c->afx = na;
                c->afx[c->nafx++] = (struct UltArtFx){ ag, ml.m[m].kind, sid };
                break;
            }
        for (u32 m = 0; m < ml.n; m++)   // (and its sound script, the same way: the sim runs it, ult_sound_weapon)
            for (u32 s = 0; s < ml.m[m].nscripts; s++) {
                ScriptId sid = 0;
                for (u32 i = 0; i < c->nasnd && !sid; i++)
                    if (c->asnd[i].agent == ag && c->asnd[i].name == ml.m[m].script[s]) sid = c->asnd[i].script;
                if (!sid) continue;
                struct UltArtFx *na = realloc(c->asfx, sizeof *na * (c->nasfx + 1));
                if (!na) break;
                c->asfx = na;
                c->asfx[c->nasfx++] = (struct UltArtFx){ ag, ml.m[m].kind, sid };
                break;
            }
        ult_motion_list_free(&ml);
    }
}

// (a weapon with no model has no motion list either: Din's Fire, Fox's bullet. Its motion kind's name (the labels) gives the script by the fighters' own naming,
// effect_<motion>: Din's Fire's "move" -> effect_move)
ScriptId ult_article_effect_script(const UltChar *c, u64 agent, u64 motion)
{
    if (!c) return 0;
    for (u32 i = 0; i < c->nafx; i++) {
        if (c->afx[i].agent != agent) continue;
        if (c->afx[i].kind == motion) return c->afx[i].script;
    }
    // A motion the list does not name (or a weapon with no list): the script by the fighters' naming, effect_ + the motion's name without its underscores (Lucario's
    // Aura Sphere changes to "charge_max", which its list lacks, and the game runs effect_chargemax: LUCARIO_HADOUDAN_MAX_HOLD / _SIGN at sp_lucario_aurasphere 418,
    // PB-E2-LU; claim ult.vfx.weapon-unlisted-motion). The name as it is stays the first try (the unlisted weapons' rule of PB-E-SHZ).
    const char *lab = ult_label(s_game.labels, motion);
    // A hand-ported weapon started by its game script's name (ult_article_motion keeps the script's hash40 as the motion: Pyra's pillar, game_specialhi): its
    // effect script is effect_ of the same name (PB-E4-PM, claim ult.vfx.weapon-game-motion; the game's item motion is special_hi, its effect script asks
    // EFLAME_PROMREVOLT_FIREPILLAR at sp_eflame_uphit 404). The name from the label, else from the owner's motion names.
    if (lab && !strncmp(lab, "game_", 5)) lab += 5;
    else if (!lab) {
        char gm[96];
        for (u32 m = 0; m < c->nmotions && !lab; m++) {
            const char *ml = ult_label(s_game.labels, c->motions[m].kind);
            if (!ml) continue;
            ult_vfx_script_name("game", ml, gm, sizeof gm);
            if (ult_hash40(gm) == motion) lab = ml;
        }
    }
    if (!lab) return 0;
    char nm[96], sq[96];
    snprintf(nm, sizeof nm, "effect_%s", lab);
    ult_vfx_script_name("effect", lab, sq, sizeof sq);
    const u64 hs[2] = { ult_hash40(nm), ult_hash40(sq) };
    for (u32 k = 0; k < 2; k++)
        for (u32 i = 0; i < c->nascripts; i++)
            if (c->ascripts[i].agent == agent && c->ascripts[i].category == ULT_CAT_EFFECT && c->ascripts[i].name == hs[k]) return c->ascripts[i].script;
    return 0;
}

// A weapon's sound script for its motion kind (claim ult.audio.weapon-sound-scripts): the one its motion list names, else by the fighters' naming as for the effect
// script above (sound_<motion>, then the name without its underscores)
ScriptId ult_article_sound_script(const UltChar *c, u64 agent, u64 motion)
{
    if (!c) return 0;
    for (u32 i = 0; i < c->nasfx; i++)
        if (c->asfx[i].agent == agent && c->asfx[i].kind == motion) return c->asfx[i].script;
    const char *lab = ult_label(s_game.labels, motion);
    if (!lab) return 0;
    char nm[96], sq[96];
    snprintf(nm, sizeof nm, "sound_%s", lab);
    ult_vfx_script_name("sound", lab, sq, sizeof sq);
    const u64 hs[2] = { ult_hash40(nm), ult_hash40(sq) };
    for (u32 k = 0; k < 2; k++)
        for (u32 i = 0; i < c->nasnd; i++)
            if (c->asnd[i].agent == agent && c->asnd[i].name == hs[k]) return c->asnd[i].script;
    return 0;
}

static void load_wpaths(UltChar *c, const UltGame *g, const char *name)
{
    // fighter, article folder, bones; all = every motion of the part's list (the roller's), else the first motion only
    static const struct { const char *fighter, *part; const char *bone[10]; bool all; const char *only[8]; } kW[] = {
        { "master", "axe", { "haver", NULL, NULL }, true, { NULL } },
        { "kamui", "spearhand", { "drag2", "drag6", "drag7", "drag8" }, true, { NULL } },   // (PB-W-U-DESYNC3: Corrin's lance, its boxes ride these over the lance's own motions, ult.kamui.lance-hit)   // (wave 37d: Aymr's axe, its boxes ride HaveR over the weapon's own motions, ult.master.axe-hit)
        { "murabito", "flowerpot", { "have", NULL, NULL }, true, { NULL } },   // (PB-W-U-DESYNC4: the dash attack's flowerpot, its box on Have, ult.murabito.flowerpot)
        { "murabito", "bowlingball", { "have", NULL, NULL }, true, { NULL } },   // (PB-W-U-DESYNC4: the forward smash's bowling ball, ult.murabito.bowlingball)
        { "ness", "yoyohead", { "attach", NULL, NULL }, true, { NULL } },
        { "bayonetta", "wickedweavearm", { "trans", "rot", "arm2" }, true, { NULL } },   // (PB-W-U-DESYNC4: the Wicked Weave arm's motions and their scripts, ult.bayonetta.wicked-weave; Rot / Arm2 for its effects, ult.bayonetta.wickedweave-rot)
        { "bayonetta", "wickedweaveleg", { "trans", "rot", NULL }, true, { NULL } },   // (PB-W-U-DESYNC4: the yo-yo, its boxes ride Attach over its own motions, ult.ness.yoyo-hit)
        { "robot", "gyro", { "rot", "have", "gyro" }, true, { NULL } },   // (wave 35d: R.O.B.'s Gyro, ult.robot.gyro-*)
        { "pikmin", "pikmin", { "trans", "top", "hip", "head1", "throw" }, true, { NULL } },   // (wave 37e: Hip carries the thrown boxes, Head1 the smash's, Throw the Chain's; the skeleton is model/r's, ult.pikmin.model-skeleton) (wave 51h: Olimar's Pikmin in the smashes and the air attack, ult.pikmin.box-bone)
        { "gaogaen", "rope", { "rot", "throw_tr", "ropec" }, true, { NULL } },   // (wave 36b: Incineroar's Alolan Whip rope, ult.gaogaen.rope-*)
        { "krool", "crown", { "rot", NULL, NULL }, true, { NULL } },   // (wave 34d: K. Rool's Crownerang, ult.krool.crown)
        { "rockman", "leafshield", { "leafshield1", "leafshield2", "leafshield3", "leafshield4" }, true, { NULL } },   // (wave 16c: the Leaf Shield's four leaves, ult.rockman.leafshield-*)
        { "zelda", "phantom", { "handr", NULL, NULL }, true, { NULL } },   // (wave 17c: Zelda's Phantom, ult.zelda.phantom-*)
        { "pikachu", "dengeki", { "sphere", NULL, NULL }, false, { NULL } },
        { "pichu", "dengeki", { "sphere", NULL, NULL }, false, { NULL } },   // (wave 7: Pichu's jolt, ult.pichu.jolt)
        { "inkling", "roller", { "neck", "roll", "have" }, true, { NULL } },
        { "inkling", "squid", { "trans", "top", "head" }, true, { NULL } },   // (PT1219 round 7: the squid's clips, lengths and the joints its effect scripts follow; claim ult.r7.inkling-squid)
        { "wario", "wariobike", { "hip", "hipattach", "have" }, true, { NULL } },   // (wave 10: Wario's bike, ult.wario.bike-*)
        { "eflame", "esword", { "sword1", "haver", NULL }, true, { NULL } },
        { "elight", "bunshin", { "haver", "trans", NULL }, true, { NULL } },   // (wave 42a: the Photon Edge clone's HaveR carries its sword, ult.elight.esword-clone-hand)
        { "brave", "deathball", { "trans", NULL, NULL }, true, { NULL } },
        { "brave", "fireball", { "fireball1", "fireball2", NULL }, true, { "special_n2", NULL } },   // (the Frizzle's two boxes orbit on these joints: claim ult.brave.fireball-m-boxes)
        { "jack", "doyle", { "trans", "hip", "neck", "arml", "armr", "kneel", "kneer", "handl", "handr" }, true, { NULL } },   // (wave 32b: Arsene's clips: which motions he has, their lengths; ult.jack.doyle-*) (PB-E3-JK: the joints his effect scripts follow, the aura's five, the hip and the hands: ult.vfx.weapon-joint; "trans" stays first, ult_wpath_get with bone 0 takes it)
        { "murabito", "tree", { "tree", NULL, NULL }, true, { NULL } },   // (wave 35e: Villager's tree, its boxes ride `top`: ult.murabito.tree-*)
        { "shizue", "fishingrod", { "top", "have", NULL }, true, { NULL } },   // (wave 36a: Isabelle's Fishing Rod, ult.shizue.rod-*)
        { "peach", "kassar", { "have", NULL, NULL }, true, { NULL } },   // (PB-U-PROPS: the Parasol's motions)
        { "krool", "backpack", { "rot", "backpack", "wingl1", "propeller" }, true, { NULL } },   // (PB-U-KROOL: the Propellerpack's motions; its box rides WingL1; ULT-PAUSEFX: its effects ride backpack and propeller)
        { "daisy", "kassar", { "have", NULL, NULL }, true, { NULL } },
        { "diddy", "gun", { "have", NULL, NULL }, true, { NULL } },
        // (PB-U-PROPS-A: the follow props' motions)
        { "ike", "sword", { "haver", NULL, NULL }, true, { NULL } },
        { "roy", "sword", { "have", NULL, NULL }, true, { NULL } },
        { "chrom", "sword", { "have", NULL, NULL }, true, { NULL } },
        { "metaknight", "mantle", { "have", NULL, NULL }, true, { NULL } },
        { "lucina", "mask", { "have", NULL, NULL }, true, { NULL } },
        { "wiifit", "balanceboard", { "have", NULL, NULL }, true, { NULL } },
        { "wiifit", "wiibo", { "have", NULL, NULL }, true, { NULL } },
        { "littlemac", "sweatlittlemac", { "have", NULL, NULL }, true, { NULL } },
        { "littlemac", "throwsweat", { "have", NULL, NULL }, true, { NULL } },
        { "jack", "wirerope", { "have", NULL, NULL }, true, { NULL } },   // (PB-U-PROPS-C: the tether ropes' clips, claim ult.props.tether-rope)
        { "lucas", "himohebi2", { "have", NULL, NULL }, true, { NULL } },
        { "lucas", "himohebi", { "have", "trans", NULL }, true, { NULL } },
        { "pfushigisou", "vine", { "have", NULL, NULL }, true, { NULL } },
        { "szerosuit", "whip", { "attach", NULL, NULL }, true, { "catch", "catch_dash", "catch_turn", NULL } },   // (PB-U-PT1219: the Plasma Whip grab's box rides the whip's throw joint, ult.szerosuit.whip-catch)
        { "shizue", "fishingline", { "have", NULL, NULL }, true, { NULL } },
        { "sonic", "homingtarget", { "have", NULL, NULL }, true, { NULL } },   // (PB-U-PROPS-C: the Homing Attack's target marker)
        { "pit", "bow", { "attach", NULL, NULL }, true, { NULL } },   // (PB-U-PROPS-B)
        { "pitb", "bow", { "attach", NULL, NULL }, true, { NULL } },   // (PB-U-PROPS-B)
        { "sheik", "needlehave", { "have", NULL, NULL }, true, { NULL } },   // (PB-U-PROPS-B)
        { "murabito", "slingshot", { "have", NULL, NULL }, true, { NULL } },   // (PB-U-PROPS-B)
        { "murabito", "umbrella", { "have", NULL, NULL }, true, { NULL } },   // (PB-U-PROPS-B)
        { "murabito", "butterflynet", { "have", "rot", "ring" }, true, { NULL } },   // (PB-U-PROPS-B)
        { "wiifit", "hulahoop", { "have", NULL, NULL }, true, { NULL } },   // (PB-U-PROPS-B)
        { "yoshi", "tamago", { "have", "rot", "egg" }, true, { NULL } },   // (wave 28a: Yoshi's egg, its held clips: ult.yoshi.egg-hand)   // (wave 10: Pyra's flying sword, ult.eflame.esword-*)
        // (PB-W-U-DRMARIO: the entrance Arwings' effect_entryl / _entryr follow jet1 (the exhaust trail) and wingl2 / wingr2 (the wing tips): without their
        // clips the effects stood at the article's origin, the fighter's feet; claim ult.entry.arwing-trail)
        { "fox", "arwing", { "jet1", "wingl2", "wingr2" }, true, { "entry_l", "entry_r", NULL } },
        // (PT1219: Gravitational Pull's pointer: its clips carry the star round her and its effect scripts' capture line follows it, claim ult.rosetta.pointer-motion)
        { "rosetta", "pointer", { "pointerc_billboard__o_obj_o_hir", NULL, NULL }, true, { NULL } },
        { "falco", "arwing", { "jet1", "wingl2", "wingr2" }, true, { "entry_l", "entry_r", NULL } },
        // (PT1219 round 6: Banjo's pad (bounce / bounce_air into wait / fall, and fall's game script; claim ult.r6.buddy-pad) and Isabelle's slingshot prop)
        { "buddy", "pad", { "trans", "rot", NULL }, true, { NULL } },
        { "shizue", "slingshot", { "have", NULL, NULL }, true, { NULL } },
        { "pickel", "pushobject", { "push", NULL, NULL }, true, { NULL } },   // (Steve's piston: the throws' clips, its box rides Push over them; claim ult.pickel.piston)
    };
    for (u32 wi = 0; wi < SM_ARRAY_COUNT(kW); wi++) {
        if (strcmp(name, kW[wi].fighter)) continue;
        char wn[64];
        snprintf(wn, sizeof wn, "%s/%s", strcmp(kW[wi].fighter, "pichu") ? kW[wi].fighter : "pikachu", kW[wi].part);   // (Pichu's jolt is Pikachu's model: the game has no pichu/dengeki folder)
        UltFighter f;
        bool lok = ult_fighter_load(g, wn, &f);
        bool bunshin = !strcmp(wn, "elight/bunshin");   // (wave 42a: Mythra's Photon Edge clone is the fighter's own model in the weapon's clips, claim ult.elight.esword-clone-hand)
        if (lok && f.have_motions && !f.have_skel && (!strcmp(wn, "pikmin/pikmin") || bunshin)) {   // (the Pikmin's models are model/r, y, b, w, v / c00 and share one skeleton; their clips are motion/pikmin/c00: claim ult.pikmin.model-skeleton)
            const char *sp = bunshin ? "fighter/elight/model/body/c00/model.nusktb" : "fighter/pikmin/model/r/c00/model.nusktb", *req[1] = { sp };
            ult_fs_fetch(g->fs, req, 1);
            u32 sn;
            u8 *sb = ult_fs_read(g->fs, sp, &sn);
            char se[128];
            if (sb) {
                f.have_skel = ult_skeleton_load(sb, sn, &f.skel, se, sizeof se);
                free(sb);
            }
        }
        if (!lok || !f.have_motions || !f.have_skel || f.motions.n == 0 || f.skel.nbones > SM_MAX_BONES) {
            ult_fighter_free(&f);
            continue;
        }
        ult_fighter_fetch_anims(&f);
        for (int bi = 0; bi < 10 && kW[wi].bone[bi]; bi++) {
            s32 bone = -1;
            for (u32 j = 0; j < f.skel.nbones; j++)
                if (!strcasecmp(f.skel.bone[j].name, kW[wi].bone[bi])) bone = (s32)j;
            u32 nm = kW[wi].all ? f.motions.n : 1;
            for (u32 mi = 0; mi < nm; mi++) {
                if (kW[wi].only[0]) {
                    bool ok = false;
                    for (int oi = 0; oi < 8 && kW[wi].only[oi]; oi++) ok |= f.motions.m[mi].kind == ult_hash40(kW[wi].only[oi]);
                    if (!ok) continue;
                }
                if (!sample_bone(&f, mi, bone, ult_hash40(kW[wi].part), ult_hash40(kW[wi].bone[bi]), kW[wi].all ? f.motions.m[mi].kind : 0, c) && bone == 0 && !strcmp(kW[wi].part, "yoyohead")) {
                    // (Ness's yo-yo head: its motions have no animation, only their game scripts; its Attach is the model's root, at the article's place: one sample at rest)
                    f32 (*p)[12] = calloc(1, sizeof *p);
                    UltWPath *np = p ? realloc(c->wpath, sizeof *np * (c->nwpath + 1)) : NULL;
                    if (!np) {
                        free(p);
                        continue;
                    }
                    p[0][3] = p[0][7] = p[0][11] = 1.0F;
                    c->wpath = np;
                    c->wpath[c->nwpath++] = (UltWPath){ .part = ult_hash40(kW[wi].part), .bone = ult_hash40(kW[wi].bone[bi]), .motion = f.motions.m[mi].kind,
                                                        .script = f.motions.m[mi].game_script, .flags = f.motions.m[mi].flags, .n = 1, .p = p, .anim = 0 };
                }
            }
        }
        ult_fighter_free(&f);
    }
}

// The bone's transform (place, then the rotation rows) at motion frame `frame` of the part's motion `motion` (hash40 of its kind; 0 = the first), linear between samples;
// held past the last. False if the char has no such path.
bool ult_wpath_get(const UltChar *c, u64 part, u64 bone, u64 motion, f32 frame, f32 out[12])
{
    for (u32 i = 0; i < c->nwpath; i++) {
        const UltWPath *w = &c->wpath[i];
        if (w->part != part || w->n == 0 || (bone && w->bone != bone) || w->motion != motion) continue;
        f32 x = frame * ULT_WPATH_RES;
        if (x < 0.0F) x = 0.0F;
        f32 last = (f32)(w->n - 1);
        if (x > last) x = last;
        u32 k = (u32)x;
        f32 u = x - (f32)k;
        u32 k1 = k + 1 < w->n ? k + 1 : k;
        for (int j = 0; j < 12; j++) out[j] = w->p[k][j] + (w->p[k1][j] - w->p[k][j]) * u;
        return true;
    }
    return false;
}

bool ult_wpath_motion(const UltChar *c, u64 part, u64 motion, u64 *script, u32 *flags, f32 *length)
{
    for (u32 i = 0; i < c->nwpath; i++) {
        const UltWPath *w = &c->wpath[i];
        if (w->part != part || w->n == 0 || w->motion != motion) continue;
        if (script) *script = w->script;
        if (flags) *flags = w->flags;
        if (length) *length = (f32)(w->n - 1) / ULT_WPATH_RES;
        return true;
    }
    return false;
}

bool ult_wpath_anim(const UltChar *c, u64 part, u64 motion, u64 *anim)
{
    for (u32 i = 0; i < c->nwpath; i++) {
        const UltWPath *w = &c->wpath[i];
        if (w->part != part || w->n == 0 || w->motion != motion) continue;
        *anim = w->anim;
        return true;
    }
    return false;
}

bool ult_wpath_at(const UltChar *c, const char *part, f32 frame, f32 out[3])
{
    f32 t[12];
    if (!ult_wpath_get(c, ult_hash40(part), 0, 0, frame, t)) return false;
    out[0] = t[0], out[1] = t[1], out[2] = t[2];
    return true;
}

// A fighter from its folder `name` in `g` (the game's files).
static s32 add_char(MatchAssets *a, const UltGame *g, const char *name, char *err, size_t errlen)
{
    UltFighter f;
    if (!ult_fighter_load(g, name, &f) || !f.have_motions) {
        snprintf(err, errlen, "%s: %s", name, f.err);
        ult_fighter_free(&f);
        return -1;
    }
    ult_fighter_fetch_anims(&f);
    UltChar *c = calloc(1, sizeof *c);
    size_t nl = strlen(name) + 1;
    char *nm = malloc(nl);
    memcpy(nm, name, nl);
    c->base.name = nm;
    c->base.kind = f.kind;
    // "<fighter>/<part>": a companion's character (Luma), its kind past the table (ult_fighters.h)
    const char *part = strchr(name, '/') ? strchr(name, '/') + 1 : NULL;
    if (part && !strcmp(name, "rosetta/tico")) c->base.kind = ULT_KIND_TICO;
    c->base.game = SM_GAME_ULTIMATE;
    c->fp = param_table(f.fp, &c->nfp);
    {   // (fire_hit_size is a plain hash, not an enum constant: param_table drops it)
        const UltParam *fs = f.fp ? ult_prc_get(f.fp, ult_hash40("fire_hit_size")) : NULL;
        c->fire_hit_l = fs && fs->type == ULT_P_HASH && (fs->h & 0xFFFFFFFFFFull) == ult_hash40("l");
        static const char *const kReb[2] = { "trail_special_lw_rebound_ground", "trail_special_lw_rebound_air" };
        for (int i = 0; i < 2; i++) {
            const UltParam *rb = f.fp ? ult_prc_get(f.fp, ult_hash40(kReb[i])) : NULL;
            c->trail_rebound_motion[i] = rb && rb->type == ULT_P_HASH ? rb->h & 0xFFFFFFFFFFull : 0;
        }
    }
    c->common = param_table(&s_game.common.root, &c->ncommon);
    merge_common_params(c, g->fs, "fighter/common/param/effect.prc", "fighter/common/param/0x0a6bab3522");
    merge_common_params(c, g->fs, "fighter/common/param/sound.prc", "fighter/common/param/0x091b5e8249");
    load_bury_effect_data(c, g->fs);
    load_item_throw_data(c, g->fs);
    // item.prc's top-level values are read as "common" too: item_air_catch_frame_escape (5: an air dodge takes a light item in reach in its first frames, sub_escape_air_uniq;
    // item_autocatch_dodge_link 463), escape_throw_item_frame, item_throw_4_flick ... (claim ult.item.escape-catch)
    merge_common_params(c, g->fs, "fighter/common/param/item.prc", "fighter/common/param/0x085694261f");
    // etc.prc's the same way: the Dead status's top KOs read dead_up_star_* / dead_up_fall_* / dead_up_galaga_* as "common" (sub_dead_uniq_process_init / _exec;
    // claim ult.dead.up-modes)
    merge_common_params(c, g->fs, "fighter/common/param/etc.prc", "fighter/common/param/etc.prc");
    load_param_motion(c, f.fp, g->fs);
    load_cliff_hang(c, &f);
    load_vl(c, &f);
    apply_adjust(c);
    if (!part) load_wait_tables(c, name, g->fs);
    else c->wait_anims[0] = (UltWaitAnim){ ult_hash40("wait"), 100 }, c->nwait = 1;
    c->trans = f.have_skel ? (s16)f.skel.trans : -1;
    if (f.have_skel) {
        u32 n = f.skel.nbones;
        s16 *par = malloc(sizeof *par * n);
        Vec3 *rt = malloc(sizeof *rt * n), *rr = malloc(sizeof *rr * n), *rs = malloc(sizeof *rs * n);
        f32 (*rq)[4] = malloc(sizeof *rq * n);
        memcpy(par, f.skel.parent, sizeof *par * n);
        memcpy(rt, f.skel.rt, sizeof *rt * n);
        memcpy(rr, f.skel.rr, sizeof *rr * n);
        memcpy(rs, f.skel.rs, sizeof *rs * n);
        memcpy(rq, f.skel.rq, sizeof *rq * n);
        c->skel = (Skeleton){ .njoints = (u16)n, .parent = par, .rest_translate = rt, .rest_rotate = rr,
                              .rest_scale = rs, .rest_quat = (const f32 (*)[4])rq };
    }
    c->bone_hash = bone_hashes(&f);
    {   // the wide rule's neck and the joints under it (sm_wide.h)
        bool named = false;
        c->neck = f.have_skel ? (s16)ult_skeleton_neck(&f.skel, &named) : -1;
        c->neck_named = named;
        if (c->neck >= 0) {
            c->wide_head = calloc(c->skel.njoints, 1);
            sm_wide_head_mask(c->skel.njoints, c->skel.parent, NULL, c->neck, c->wide_head);
        }
    }
    load_jostle(c, &f);
    if (part) c->njostle = c->nmap = 0;   // (the fighter's jostle nodes aren't the part's bones)
    load_hurtboxes(c, &f, part);
    c->flat_z = !part && !strcmp(c->base.name, "gamewatch");
    if (!part) load_leg_ik(c, name, g->fs);
    else for (int k = 0; k < 2; k++) c->leg_ik[k].joint[0] = c->leg_ik[k].joint[1] = c->leg_ik[k].joint[2] = -1;
    c->nmotions = f.motions.n;
    c->motions = calloc(c->nmotions + 1, sizeof *c->motions);
    for (u32 i = 0; i < f.motions.n; i++) {
        UltMotionDef *m = &c->motions[i];
        const UltMotion *um = &f.motions.m[i];
        m->kind = um->kind;
        m->game_script = um->game_script;
        m->flags = um->flags;
        m->blend = um->blend_frames;
        m->cancel_frame = um->have_extra ? um->cancel_frame : 0;
        m->xlu_end = um->have_extra ? um->xlu_end : 0;
        m->xlu_start = um->have_extra ? um->xlu_start : 0;
        m->no_stop_intp = um->have_extra && um->no_stop_intp;
        UltAnim an;
        memset(&an, 0, sizeof an);
        const Clip *cl = um->nanims ? ult_fighter_clip(&f, i, NULL, &an) : NULL;
        for (u32 t = 0; t < an.ntracks; t++)
            if (an.t[t].compensate && an.t[t].joint >= 0 && an.t[t].joint < SM_MAX_BONES) m->comp_scale[an.t[t].joint >> 5] |= 1u << (an.t[t].joint & 31);
        ult_anim_free(&an);
        // (Giga Bowser's entrance has a motion-list line and no animation file in the data: the game plays it as 15 frames, state ENTRY 14 ticks long; claim ult.entry.one-motion)
        if (!cl && um->kind == ult_hash40("entry_r")) m->end = 15.0F;
        if (!cl) continue;
        m->end = cl->length;
        m->clip = match_assets_add_clip(a, cl);
        if (c->trans >= 0) {
            static const u8 kCh[3] = { SM_CH_TRA_X, SM_CH_TRA_Y, SM_CH_TRA_Z };
            for (int k = 0; k < 3; k++) {
                const AnimTrack *t = anim_find_track(cl, (u16)c->trans, kCh[k]);
                m->trans_end[k] = t ? anim_track_eval(t, cl->length) : 0.0F;
            }
        }
    }
    char fxparts[ULT_ART_FX_PARTS][32];
    u32 nfxparts = 0;
    load_scripts(a, c, name, &f.motions, fxparts, &nfxparts);
    if (!part) load_art_effects(c, g->fs, name, fxparts, nfxparts);
    if (!part) load_wpaths(c, g, name);
    ult_fighter_free(&f);
    return match_assets_add_char(a, &c->base);
}

// The model constraint's offsets of `thrower`'s throws on `victim` (fighter_param_thrown.prc thrown_offset(thrower kind, own kind); claim ult.grab.thrown-table).
static void add_thrown_off(MatchAssets *a, const UltGame *g, CharId vid, CharId tid)
{
    UltChar *v = (UltChar *)a->chars[vid];
    const UltChar *t = (const UltChar *)a->chars[tid];
    for (u32 i = 0; i < v->nthrow; i++)
        if (v->throwoff[i].thrower == tid) return;
    UltThrownOff to;
    memset(&to, 0, sizeof to);
    bool ok = ult_game_thrown_offset(g, t->base.kind, v->base.kind, to.off);
    if (!strcmp(t->base.name, "demon") && ult_game_demon_lw_offset(g, v->base.kind, to.demon_lw)) ok = to.has_demon_lw = 1;
    if (!ok) return;
    to.thrower = tid;
    v->throwoff = realloc(v->throwoff, sizeof *v->throwoff * (v->nthrow + 1));
    v->throwoff[v->nthrow++] = to;
}

// The motions a victim plays from its holder's package: the throw's (thrown_*) and the special catches' (catched_* of Ganondorf's Flame Choke and Ridley's, clung_* of
// Falcon, Ganondorf and Diddy, koopa_dived; wave 23a, claim ult.catch.holder-clip)
static bool ult_alt_label(const char *lab)
{
    return !strncmp(lab, "thrown_", 7) || !strncmp(lab, "catched_", 8) || !strncmp(lab, "clung_", 6) || !strcmp(lab, "koopa_dived") || !strcmp(lab, "shouldered_donkey");   // (Donkey Kong's cargo: SHOULDERED_DONKEY plays his shouldered_donkey, wave 27c, claim ult.dk.cargo)
}

// The held fighter's clips of Incineroar's Alolan Whip (gaogaen_special_s_failure / _thrown and their _big / _dx / _girl variants): the labels do not name them, the victim's list carries the
// hashes and the clip files are Incineroar's (wave 38h, claim ult.gaogaen.failure-place)
static bool gao_swing_kind(u64 kind)
{
    static const char *const kName[] = { "gaogaen_special_s_failure", "gaogaen_special_s_thrown", "gaogaen_special_s_damage" }, *const kSuf[] = { "", "_big", "_dx", "_girl" };
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 4; j++) {
            char nm[48];
            snprintf(nm, sizeof nm, "%s%s", kName[i], kSuf[j]);
            if (ult_hash40(nm) == kind) return true;
        }
    return false;
}

// Mega Man's grab holds its victim in his own clips (claim ult.rockman.capture-clip): the victim's list names capture_pulled_ / capture_wait_ / capture_damage_ for the holder
// with no animation, Mega Man's list has the files (e05capture*zitabata.nuanmb); the first group is the plain victim's (the dx, girl and pacman groups after it are not used here)
bool ult_rockman_capture_kind(u64 kind) { return kind == 0x16d3628550ull || kind == 0x142b9375aaull || kind == 0x169b7d3f7dull; }
// Snake's grab likewise (wave 50d, claim ult.snake.capture-clip): e05capture{pulled,wait,damage}snake in his own list, the plain victim's group
static bool ult_snake_capture_kind(u64 kind) { return kind == 0x1497754e7bull || kind == 0x12c0190ef6ull || kind == 0x147c9baf11ull; }

// Wii Fit's grab holds the victim in clips of her own folder too (claim ult.w50e.wiifit-capture-clip): capture_pulled_ / capture_wait_ / capture_damage_ wiifit_hi (0x18dc025da7, 0x168fec5e7d, 0x18d79c15c5)
static bool wiifit_capture_kind(u64 kind) { return kind == 0x18dc025da7ull || kind == 0x168fec5e7dull || kind == 0x18d79c15c5ull; }

// The thrown motions of `victim` that `thrower`'s throws play: the thrower's animation files (its e01thrown*.nuanmb, motion kinds "thrown_*") built on the victim's skeleton.
// ref: the game plays the thrown fighter's motion from the thrower's package (hits_grab: Fox thrown by Mario ends at 42 = Mario's e01thrownf, Fox's own is 44; claim ult.grab.thrown-clip)
static void add_thrown_alts(MatchAssets *a, const UltGame *g, CharId vid, CharId tid)
{
    UltChar *v = (UltChar *)a->chars[vid];
    const UltChar *t = (const UltChar *)a->chars[tid];
    add_thrown_off(a, g, vid, tid);
    UltFighter vf, tf;
    bool vok = ult_fighter_load(g, v->base.name, &vf), tok = ult_fighter_load(g, t->base.name, &tf);
    if (vok && tok && tf.have_motions && vf.have_skel) {
        for (u32 i = 0; i < v->nmotions; i++) {
            // (the lists' label only: a name guessed from another fighter's motion list, Diddy's clung_diddy, would make the clips and their names
            // depend on which fighters this process loaded before; the kinds no list names are matched by hash below)
            const char *lab = ult_label_base(g->labels, v->motions[i].kind);
            u64 kind = v->motions[i].kind;
            s32 ti = -1;
            if (lab && ult_alt_label(lab)) ti = ult_fighter_motion(&tf, lab);
            else if (kind == 0xbe8fc34b2ull || kind == 0x1986430786ull || kind == 0x1e1a01dec8ull || kind == 0x207f6e40e5ull || kind == 0x2079db2c1aull || kind == 0x2519e028dcull || kind == 0x27051ec378ull || (ult_rockman_capture_kind(kind) && !strcmp(t->base.name, "rockman")) || (ult_snake_capture_kind(kind) && !strcmp(t->base.name, "snake")) || (wiifit_capture_kind(kind) && !strcmp(t->base.name, "wiifit")) || (gao_swing_kind(kind) && !strcmp(t->base.name, "gaogaen"))) {   // (the motions no label names: Diddy's cling, ClungDiddy; Kazuya's dive, DemonDived; wave 23a; Incineroar's Whip, wave 38h)
                lab = "special_catch";
                for (u32 q = 0; q < tf.motions.n; q++)
                    if (tf.motions.m[q].kind == kind) { ti = (s32)q; break; }
            } else if (i < vf.motions.n && !vf.motions.m[i].nanims && strcmp(t->base.name, "shizue")) {
                // (not Isabelle's fishing rod yet: its release place (sp_shizue_side_hit 382, sp_shizue_rod_*) was fitted on the rest pose and with her clip
                // lands 2.6 off; the holder clips come out with their z mirrored against the game's hurtboxes, claim ult.motion.holder-clip, open)
                // The general rule behind the lists above: a victim's line with no animation file names a clip of the holder's list (same hash). Mewtwo's Confusion
                // (mewtwo_thrown, d05specialscapture in Mewtwo's list), Ridley's drag, the Mii Brawler's suplex, Isabelle's fishing rod, Ryu's Final Smash victims ...
                // ref: lua2cpp_common status_MewtwoThrown: Motion.change(h"mewtwo_thrown" or its _girl / _dx body type) on the victim (claim ult.motion.holder-clip)
                lab = lab ? lab : "special_catch";
                for (u32 q = 0; q < tf.motions.n; q++)
                    if (tf.motions.m[q].kind == kind) { ti = (s32)q; break; }
            } else continue;
            if (ti < 0 || !tf.motions.m[ti].nanims) continue;
            u32 n;
            u8 *b = ult_fighter_read_anim(&tf, (u32)ti, 0, &n);
            if (!b) continue;
            UltAnim an;
            char e[128];
            bool ok = ult_anim_parse(b, n, &vf.skel, &an, e, sizeof e);
            free(b);
            if (!ok) continue;
            const Clip *cl = ult_clip_build(&an, lab, false, NULL);
            ult_anim_free(&an);
            if (!cl) continue;
            v->alt = realloc(v->alt, sizeof *v->alt * (v->nalt + 1));
            UltMotionAlt *m = &v->alt[v->nalt++];
            memset(m, 0, sizeof *m);
            m->idx = (s32)i;
            m->thrower = tid;
            m->def = v->motions[i];
            m->def.clip = match_assets_add_clip(a, cl);
            m->def.end = cl->length;
        }
    }
    ult_fighter_free(&vf);
    ult_fighter_free(&tf);
}

// ---- Kirby's copy abilities (w26e; research/ultimate/status_interpreter.md 42e) ----------------------------------------------------------------------------------------------
//
// Kirby's motion list holds a "<donor>_<motion>" line for every move he copies (mario_special_n 0xf6f9db0d6), its animation a file of fighter/kirby/motion/<donor>body/c00 (a folder of a few
// files each), and a game script named game_<donor><core> (game_mariospecialn) that NO module registers: the donor's own script game_<core> (the donor's motion line for <core>) is the one that
// runs, as the donor (his hitboxes, his articles: the lua constants of the donor). The pairs are found by the hash alone: crc32 is linear, so from the donor's game_<core> the
// crc of <core> follows, and hash40("game_" + donor + core) is what Kirby's line carries (claims ult.kirby.copy-script, ult.kirby.copy-clip).
static u32 gf2_times(const u32 *mat, u32 vec)
{
    u32 sum = 0;
    while (vec) {
        if (vec & 1) sum ^= *mat;
        vec >>= 1;
        mat++;
    }
    return sum;
}
static void gf2_square(u32 *sq, const u32 *mat)
{
    for (int n = 0; n < 32; n++) sq[n] = gf2_times(mat, mat[n]);
}
// zlib's crc32_combine: the crc of A + B from crc(A), crc(B) and len(B)
static u32 crc_combine(u32 crc1, u32 crc2, u64 len2)
{
    u32 even[32], odd[32];
    if (!len2) return crc1 ^ crc2;
    odd[0] = 0xedb88320u;
    u32 row = 1;
    for (int n = 1; n < 32; n++, row <<= 1) odd[n] = row;
    gf2_square(even, odd);
    gf2_square(odd, even);
    do {
        gf2_square(even, odd);
        if (len2 & 1) crc1 = gf2_times(even, crc1);
        len2 >>= 1;
        if (!len2) break;
        gf2_square(odd, even);
        if (len2 & 1) crc1 = gf2_times(odd, crc1);
        len2 >>= 1;
    } while (len2);
    return crc1 ^ crc2;
}

// The hash40 of the string a hash40 head names followed by the string a hash40 tail names (crc32 is linear; the lengths add)
u64 ult_hash40_cat(u64 head, u64 tail)
{
    u32 lt = (u32)(tail >> 32) & 0xFF, lh = (u32)(head >> 32) & 0xFF;
    return ((u64)(lh + lt) << 32) | crc_combine((u32)head, (u32)tail, lt);
}

// Its inverse: the hash40 of the string `full` names after the string `head` names is cut off its front (0 when head is not shorter)
u64 ult_hash40_uncat(u64 full, u64 head)
{
    u32 lf = (u32)(full >> 32) & 0xFF, lh = (u32)(head >> 32) & 0xFF;
    if (lf <= lh) return 0;
    const u32 lt = lf - lh;
    return ((u64)lt << 32) | ((u32)full ^ crc_combine((u32)head, 0, lt));
}

static void add_kirby_copy(MatchAssets *a, const UltGame *g, CharId kid, CharId did)
{
    UltChar *k = (UltChar *)a->chars[kid];
    const UltChar *d = (const UltChar *)a->chars[did];
    const char *dn = d->base.name;
    size_t dl = strlen(dn);
    if (strchr(dn, '/') || dl > 24) return;
    // the donor's lines that a Kirby line copies: pred = hash40("game_" + donor + core) for the donor's game_<core>
    u64 pre = ult_hash40("game_");
    char gd[48];
    snprintf(gd, sizeof gd, "game_%s", dn);
    u64 prd = ult_hash40(gd);
    u32 *kj = calloc(k->nmotions + 1, sizeof *kj);   // 1 + the donor's motion index per Kirby motion
    u32 found = 0;
    for (u32 j = 0; j < d->nmotions; j++) {
        u64 gj = d->motions[j].game_script;
        u32 lj = (u32)(gj >> 32);
        if (!d->motions[j].game || lj <= 5) continue;
        u32 lcore = lj - 5;
        u32 ccore = (u32)gj ^ crc_combine((u32)pre, 0, lcore);
        u64 pred = ((u64)(lcore + (u32)(5 + dl)) << 32) | crc_combine((u32)prd, ccore, lcore);
        for (u32 i = 0; i < k->nmotions; i++)
            if (k->motions[i].game_script == pred && !kj[i]) {
                kj[i] = j + 1;
                found++;
            }
    }
    (void)found;
    // the donor's articles' scripts (the agents "<donor>_<article>", the donor's own game scripts the status code asks for): Kirby's articles of the copy run them
    for (u32 q = 0; q < d->nascripts; q++) {
        if (d->ascripts[q].agent == ult_hash40(dn)) continue;   // (the donor's own scripts stay his: his motions' scripts are bound to the lines above)
        bool have = false;
        for (u32 r = 0; r < k->nascripts && !have; r++) have = k->ascripts[r].agent == d->ascripts[q].agent && k->ascripts[r].name == d->ascripts[q].name;
        if (have) continue;
        UltArticleScript *na = realloc(k->ascripts, sizeof *na * (k->nascripts + 1));
        if (!na) break;
        k->ascripts = na;
        k->ascripts[k->nascripts++] = d->ascripts[q];
    }
    // and their effect and sound scripts by motion, and the sound scripts by name (PB-U-KIRBY, claim ult.kirby.copy-weapon-scripts): a copied weapon's agent is the donor's
    // ("mario_fireball"), so its effect script (ult_vfx.c derive_art_scripts) and its sound script (ult_sound.c ult_sound_weapon) are the donor's too; Kirby's table had
    // none of them and the copy's fireballs, arrows and shots were silent.
    for (u32 q = 0; q < d->nafx; q++) {
        bool have = false;
        for (u32 r = 0; r < k->nafx && !have; r++) have = k->afx[r].agent == d->afx[q].agent && k->afx[r].kind == d->afx[q].kind;
        struct UltArtFx *na = have ? NULL : realloc(k->afx, sizeof *na * (k->nafx + 1));
        if (na) k->afx = na, k->afx[k->nafx++] = d->afx[q];
    }
    for (u32 q = 0; q < d->nasfx; q++) {
        bool have = false;
        for (u32 r = 0; r < k->nasfx && !have; r++) have = k->asfx[r].agent == d->asfx[q].agent && k->asfx[r].kind == d->asfx[q].kind;
        struct UltArtFx *na = have ? NULL : realloc(k->asfx, sizeof *na * (k->nasfx + 1));
        if (na) k->asfx = na, k->asfx[k->nasfx++] = d->asfx[q];
    }
    for (u32 q = 0; q < d->nasnd; q++) {
        if (d->asnd[q].agent == ult_hash40(dn)) continue;
        bool have = false;
        for (u32 r = 0; r < k->nasnd && !have; r++) have = k->asnd[r].agent == d->asnd[q].agent && k->asnd[r].name == d->asnd[q].name;
        struct UltArtSnd *na = have ? NULL : realloc(k->asnd, sizeof *na * (k->nasnd + 1));
        if (na) k->asnd = na, k->asnd[k->nasnd++] = d->asnd[q];
    }
    // the donor's weapons' motions (the paths of their parts: a bullet's motion length and bones; the lists own their buffers, so these are copies)
    for (u32 q = 0; q < d->nwpath; q++) {
        const UltWPath *src = &d->wpath[q];
        bool have = false;
        for (u32 r = 0; r < k->nwpath && !have; r++) have = k->wpath[r].part == src->part && k->wpath[r].motion == src->motion && k->wpath[r].bone == src->bone;
        if (have) continue;
        UltWPath *nw = realloc(k->wpath, sizeof *nw * (k->nwpath + 1));
        if (!nw) break;
        k->wpath = nw;
        UltWPath cp = *src;
        cp.p = malloc(sizeof *cp.p * (src->n ? src->n : 1));
        if (!cp.p) break;
        memcpy(cp.p, src->p, sizeof *cp.p * src->n);
        k->wpath[k->nwpath++] = cp;
    }
    // the animations the donor's folder holds (the files of the Kirby lines that have no clip of their own)
    UltFighter kf;
    if (!found || !ult_fighter_load(g, "kirby", &kf)) {
        free(kj);
        return;
    }
    char dir[96];
    snprintf(dir, sizeof dir, "fighter/kirby/motion/%sbody/c00", dn);
    u64 names[256];
    u32 nn = ult_fs_list_names(g->fs, dir, names, 256);
    for (u32 i = 0; i < k->nmotions && kf.have_skel; i++) {
        UltMotionDef *m = &k->motions[i];
        if (kj[i]) m->game = d->motions[kj[i] - 1].game;   // the donor's script, run on Kirby
        if (m->clip || i >= kf.motions.n || !kf.motions.m[i].nanims) continue;
        u64 an = kf.motions.m[i].anim[0];
        bool have = nn == 0;   // (no archive to list: the extraction cache is tried)
        for (u32 q = 0; q < nn && !have; q++) have = names[q] == an;
        if (!have) continue;
        char path[160];
        snprintf(path, sizeof path, "%s/#0x%010llx", dir, (unsigned long long)an);
        u32 n;
        u8 *b = ult_fs_read(g->fs, path, &n);
        if (!b) {
            continue;
        }
        UltAnim ua;
        char e[128];
        bool ok = ult_anim_parse(b, n, &kf.skel, &ua, e, sizeof e);
        free(b);
        if (!ok) continue;
        char hb[32];   // (the lists' label only, as ult_fighter_clip names its clips)
        const char *nm = ult_label_base(g->labels, m->kind);
        if (!nm) snprintf(hb, sizeof hb, "0x%010llx", (unsigned long long)m->kind), nm = hb;
        const Clip *cl = ult_clip_build(&ua, nm, (m->flags & ULT_MF_LOOP) != 0, NULL);
        ult_anim_free(&ua);
        if (!cl) continue;
        m->end = cl->length;
        m->clip = match_assets_add_clip(a, cl);
        if (k->trans >= 0) {
            static const u8 kCh[3] = { SM_CH_TRA_X, SM_CH_TRA_Y, SM_CH_TRA_Z };
            for (int c = 0; c < 3; c++) {
                const AnimTrack *t = anim_find_track(cl, (u16)k->trans, kCh[c]);
                m->trans_end[c] = t ? anim_track_eval(t, cl->length) : 0.0F;
            }
        }
    }
    ult_fighter_free(&kf);
    free(kj);
}

s32 ult_match_add_char(MatchAssets *a, const char *name)
{
    if (!s_have_game) return -1;
    ult_tune_register();   // (lab-mode commits to the fighters' params and moves; idempotent)
    char err[256];
    s32 id = add_char(a, &s_game, name, err, sizeof err);
    if (id < 0) fprintf(stderr, "ultimate: %s\n", err);
    else {
        add_thrown_off(a, &s_game, (CharId)id, (CharId)id);   // (the same character on both sides: Fox throws Fox)
        for (u32 j = 0; j < a->nchars; j++) {
            if ((s32)j == id || a->chars[j]->game != SM_GAME_ULTIMATE) continue;
            add_thrown_alts(a, &s_game, (CharId)id, (CharId)j);
            add_thrown_alts(a, &s_game, (CharId)j, (CharId)id);
            // Kirby takes the other fighter's moves as copy abilities: his lines for them get the donor's scripts and the clips of kirby/motion/<donor>body (w26e)
            if (!strcmp(a->chars[id]->name, "kirby") && strcmp(a->chars[j]->name, "kirby")) add_kirby_copy(a, &s_game, (CharId)id, (CharId)j);
            if (!strcmp(a->chars[j]->name, "kirby") && strcmp(a->chars[id]->name, "kirby")) add_kirby_copy(a, &s_game, (CharId)j, (CharId)id);
        }
    }
    return id;
}

// --- stage ---------------------------------------------------------------------------------------------

// Final Destination's collision (claim ult.stage.fd-floor): the stage's own end_00.lvd has only the
// floating plates in the background, and end_common.lvd (its spawns and blast zone) no lines; the
// fighters stand on the main body of stage/common/shared/param/battle_common.lvd (object 3: the
// floor at y 0.000259508, the fighters 0.01 above it). The match uses that body with
// end_common.lvd's points and zones.
// Every stage's Omega form is the same build (claim ult.stage.form-end, research/ultimate/stage_forms.md): the archive has no
// per-stage Omega LVD (only Steve's world keeps its own: pickel_world_end_00.lvd), so a stage's "<id>:end" is this floor, spawns,
// blast zone and camera under the stage's own scenery (ult_model.c).
static int load_omega(MatchAssets *a, const UltStageDef *def, char *err, size_t errlen)
{
    Stage body, pts;
    UltStageInfo bi, pi;
    if (!ult_stage_load(s_fs, def, "stage/common/shared/param/battle_common.lvd", &body, &bi) ||
        !ult_stage_load(s_fs, def, "stage/common/shared/param/end_common.lvd", &pts, &pi)) {
        snprintf(err, errlen, "%s: Omega form: shared LVDs unreadable", def->id);
        return 1;
    }
    // keep the lines of the object that has ledges (the main body), drop the drop-through plates
    s32 keep = -1;
    for (s32 i = 0; i < body.nlines; i++) {
        u32 fl = stage_line_surf(&body, i, 0)->flags;
        if (fl & (SM_SURF_LEDGE_L | SM_SURF_LEDGE_R)) keep = body.lines[i].object;
    }
    Stage st;
    memset(&st, 0, sizeof st);
    st.game = "ultimate";
    st.verts = malloc(sizeof *st.verts * (size_t)(body.nverts ? body.nverts : 1));
    st.lines = malloc(sizeof *st.lines * (size_t)(body.nlines ? body.nlines : 1));
    st.objects = calloc(1, sizeof *st.objects);
    st.objects[0] = (StageObject){ .binding = -1 };
    st.nobjects = 1;
    s32 *remap = malloc(sizeof *remap * (size_t)(body.nlines ? body.nlines : 1));
    for (s32 i = 0; i < body.nlines; i++) remap[i] = -1;
    for (s32 i = 0; i < body.nlines; i++) {
        if (body.lines[i].object != keep) continue;
        remap[i] = st.nlines;
        StageLine ln = body.lines[i];
        for (s32 k = 0; k < ln.nverts; k++) st.verts[st.nverts + k] = body.verts[ln.v0 + k];
        ln.v0 = st.nverts;
        ln.object = 0;
        st.nverts += ln.nverts;
        st.lines[st.nlines++] = ln;
    }
    for (s32 i = 0; i < st.nlines; i++) {
        StageLine *ln = &st.lines[i];
        ln->prev = ln->prev >= 0 ? remap[ln->prev] : -1;
        ln->next = ln->next >= 0 ? remap[ln->next] : -1;
    }
    free(remap);
    st.points = pts.points;
    st.npoints = pts.npoints;
    pts.points = NULL;
    st.blast = pts.blast;
    st.camera = pts.camera;
    st.bounds = body.bounds;
    stage_finalize(&st);
    ult_stage_free(&body);
    ult_stage_free(&pts);
    match_assets_set_stage(a, SM_GAME_ULTIMATE, &st);
    return 0;
}

// The stage form's block grid insets (ULT_WORD_GRID): groundconfig.prc keys its entries by the stage folder, "battle_<folder>" for the Battlefield form
// and "end_<folder>" for the Omega form (Final Destination itself: "end")
static u32 grid_word(const UltStageDef *def, UltForm form)
{
    static const char kPath[] = "stage/common/shared/param/groundconfig.prc";
    u32 n = 0;
    u8 *b = s_fs ? ult_fs_read(s_fs, kPath, &n) : NULL;
    if (!b) return 0;
    UltPrc prc;
    char perr[128];
    const bool ok = ult_prc_parse(b, n, &prc, perr, sizeof perr);
    free(b);
    if (!ok) return 0;
    char key[96];
    if (!strcmp(def->folder, "end") || form == ULT_FORM_NORMAL) snprintf(key, sizeof key, "%s", def->folder);
    else snprintf(key, sizeof key, "%s_%s", form == ULT_FORM_BATTLE ? "battle" : "end", def->folder);
    const UltParam *st = ult_prc_getn(&prc.root, key);
    u32 word = 0;
    static const char *const kName[3] = { "cell_minilen_side", "cell_minilen_top", "cell_minilen_bottom" };
    for (int i = 0; st && i < 3; i++) {
        const UltParam *v = ult_prc_getn(st, kName[i]);
        f32 x = v ? ult_prc_num(v) * 2.0F + 0.5F : 0.0F;
        u32 q = x <= 0.0F ? 0u : x >= 255.0F ? 255u : (u32)x;
        word |= q << (8 * i);
    }
    if (st) word |= 1u << 24;
    ult_prc_free(&prc);
    return word;
}

int ult_match_set_stage(MatchAssets *a, const char *name, char *err, size_t errlen)
{
    const UltStageDef *def = ult_stage_def(name);
    if (!def) {
        snprintf(err, errlen, "stage %s: not a legal stage", name);
        return 1;
    }
    const UltForm form = ult_stage_form(name, NULL, 0);
    a->game_words[SM_GAME_ULTIMATE][ULT_WORD_STAGE_WIND] = 0;
    a->game_words[SM_GAME_ULTIMATE][ULT_WORD_STAGE_TILT] = 0;
    a->game_words[SM_GAME_ULTIMATE][ULT_WORD_GRID] = grid_word(def, form);   // (Steve's block limits; claim ult.pickel.block-limit)
    if (form == ULT_FORM_END || (form == ULT_FORM_NORMAL && !strcmp(def->folder, "end"))) return load_omega(a, def, err, errlen);
    Stage st;
    UltStageInfo info;
    char flvd[256];
    const bool battle = ult_stage_form_lvd(def, form, flvd, sizeof flvd);   // a Battlefield form: the stage's battle LVD (no hazards, no moving parts)
    if (!ult_stage_load(s_fs, def, battle ? flvd : NULL, &st, &info)) {
        snprintf(err, errlen, "stage %s unreadable", name);
        return 1;
    }
    if (battle) {   // (the bone-bound collisions stay at their rest pose: ult_stage_dyn_build is not run; claim ult.stage.form-battle)
        match_assets_set_stage(a, SM_GAME_ULTIMATE, &st);
        return 0;
    }
    DataArena dyn;
    u32 word = 0;
    bool moving = ult_stage_dyn_build(s_fs, def, &info, &st, &dyn, &word);   // the dynamic collisions' bones' animation
    match_assets_set_stage(a, SM_GAME_ULTIMATE, &st);
    if (moving) word = match_assets_more_data(a, SM_GAME_ULTIMATE, dyn) + (word - dyn.base);   // (a split's other Ultimate stage keeps its own)
    a->game_words[SM_GAME_ULTIMATE][ULT_WORD_STAGE_DYN] = moving ? word : 0;
    a->game_words[SM_GAME_ULTIMATE][ULT_WORD_STAGE_WIND] = !strcmp(def->folder, "kirby_pupupu64");   // Whispy's wind (claim ult.stage.dl-wind)
    a->game_words[SM_GAME_ULTIMATE][ULT_WORD_STAGE_TILT] = !strcmp(def->folder, "fox_lylatcruise");   // the Great Fox's roll (claim ult.stage.lylat-tilt)
    return 0;
}
