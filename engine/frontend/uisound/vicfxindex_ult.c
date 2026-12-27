// vicfxindex_ult.c — Ultimate's collector of the victory / taunt motions' effects and objects (vicfxindex.h). The fighter's
// effect_<motion>, game_<motion> and expression_<motion> scripts (the lua2cpp module's, extracted by `ultx acmd` into
// <cache>/ultimate/acmd/<fighter>.acmd, keyed by hash40), translated as the sounds' collector translates them
// (victoryx_ult.c: ult_acmd_translate_ext) and walked on the same clock (vic_walk). A row per command that puts something on
// screen besides the body's bones:
//   effect       EFFECT / EFFECT_FOLLOW / FOOT_EFFECT / LANDING_EFFECT and their forms (the ones ult_vfx.c's kCmds plays): the
//                effect's hash40 (name "0x.."; id its low word), the joint's hash40 low word in a, offset, rotation (radians), size
//   effect_stop  EFFECT_OFF_KIND (a 0), EFFECT_DETACH_KIND (a 1: let go of its joint, it lives on)
//   trail        AFTER_IMAGE4_ON (b 1), AFTER_IMAGE_OFF (b 0)
//   colour       FLASH*, BURN_COLOR* (id 0), COL_NORMAL / BURN_COLOR_NORMAL (id -1)
//   prop         ArticleModule::generate_article (a 0), set_visibility_whole on (a 1), change_motion (a 2, name the motion); id the
//                article's FIGHTER_<F>_GENERATE_ARTICLE_* value, name its lower-case suffix
//   prop_hide    ArticleModule::remove_exist / remove, set_visibility_whole off
//   vis          VisibilityModule::set_int64 (name "group=state" hash40s), set_whole (a -1, b on)
// The motion names are the pose names (bake_seq_motion; models.c bake_ult_motion maps them onto the fighter's kinds): win1..3,
// win1_wait..win3_wait, appeal_hi / appeal_s / appeal_lw (the right-facing taunts, as the sounds'). The effects are replayed by
// app/vicfx_ult.c through the match's own scan of the same scripts (ult_vfx.h ult_vfx_puppet_script), so `raw` keeps only the
// command's call (its CRC-32) and its place among that script's calls of that name.
#include <stdlib.h>
#include <string.h>

#include "sm_script.h"
#include "ult_acmd.h"
#include "ult_fighters.h"
#include "ult_game.h"
#include "ult_hash.h"
#include "ult_lua.h"
#include "vicfxindex.h"
#include "victoryx.h"

// What a call is (the CRC-32 of its name, as the translator keys it). Layout: 0 EFFECT (eff, joint, x y z, rx ry rz, size),
// 1 a *_FLIP (eff, flip eff, joint, ...), 2 a *_WORK (work id, joint, ...), 3 EFFECT_BRANCH_SITUATION (air eff, ground eff, joint, ...).
typedef struct UxCmd { const char *name; u8 kind, follow, layout, sub; } UxCmd;
enum { UX_ARTICLE = 0xF0, UX_VIS };
static const UxCmd kUxCmds[] = {
    { "macros::EFFECT", VICFX_EFFECT, 0, 0, 0 },
    { "macros::EFFECT_ALPHA", VICFX_EFFECT, 0, 0, 0 },
    { "macros::EFFECT_FLIP", VICFX_EFFECT, 0, 1, 0 },
    { "macros::EFFECT_FLIP_ALPHA", VICFX_EFFECT, 0, 1, 0 },
    { "macros::EFFECT_FOLLOW", VICFX_EFFECT, 1, 0, 0 },
    { "macros::EFFECT_FOLLOW_ALPHA", VICFX_EFFECT, 1, 0, 0 },
    { "macros::EFFECT_FOLLOW_NO_STOP", VICFX_EFFECT, 1, 0, 0 },
    { "macros::EFFECT_FOLLOW_RND", VICFX_EFFECT, 1, 0, 0 },
    { "macros::EFFECT_FOLLOW_arg11", VICFX_EFFECT, 1, 0, 0 },
    { "macros::EFFECT_FOLLOW_NO_SCALE", VICFX_EFFECT, 1, 0, 0 },
    { "macros::EFFECT_FOLLOW_FLIP", VICFX_EFFECT, 1, 1, 0 },
    { "macros::EFFECT_FOLLOW_FLIP_ALPHA", VICFX_EFFECT, 1, 1, 0 },
    { "macros::EFFECT_FOLLOW_NO_STOP_FLIP", VICFX_EFFECT, 1, 1, 0 },
    { "macros::EFFECT_FLW_POS", VICFX_EFFECT, 1, 0, 0 },
    { "macros::EFFECT_FLW_POS_NO_STOP", VICFX_EFFECT, 1, 0, 0 },
    { "macros::EFFECT_FLW_UNSYNC_VIS", VICFX_EFFECT, 1, 0, 0 },
    { "macros::EFFECT_FLW_POS_UNSYNC_VIS", VICFX_EFFECT, 1, 0, 0 },
    { "macros::FOOT_EFFECT", VICFX_EFFECT, 0, 0, 0 },
    { "macros::FOOT_EFFECT_FLIP", VICFX_EFFECT, 0, 1, 0 },
    { "macros::LANDING_EFFECT", VICFX_EFFECT, 0, 0, 0 },
    { "macros::LANDING_EFFECT_FLIP", VICFX_EFFECT, 0, 1, 0 },
    { "macros::DOWN_EFFECT", VICFX_EFFECT, 0, 0, 0 },
    { "macros::EFFECT_COLOR", VICFX_EFFECT, 0, 0, 0 },
    { "macros::EFFECT_ATTR", VICFX_EFFECT, 0, 0, 0 },
    { "macros::EFFECT_FOLLOW_COLOR", VICFX_EFFECT, 1, 0, 0 },
    { "macros::EFFECT_FOLLOW_LIGHT", VICFX_EFFECT, 1, 0, 0 },
    { "macros::EFFECT_BRANCH_SITUATION", VICFX_EFFECT, 0, 3, 0 },
    { "macros::EFFECT_WORK", VICFX_EFFECT, 0, 2, 0 },
    { "macros::EFFECT_FOLLOW_WORK", VICFX_EFFECT, 1, 2, 0 },
    { "macros::EFFECT_FOLLOW_RND_WORK", VICFX_EFFECT, 1, 2, 0 },
    { "macros::EFFECT_WORK_R", VICFX_EFFECT, 0, 0, 0 },
    { "macros::EFFECT_COLOR_WORK", VICFX_EFFECT, 0, 0, 0 },
    { "macros::EFFECT_OFF_KIND", VICFX_EFFECT_STOP, 0, 0, 0 },
    { "macros::EFFECT_OFF_KIND_WORK", VICFX_EFFECT_STOP, 0, 2, 0 },
    { "macros::EFFECT_DETACH_KIND", VICFX_EFFECT_STOP, 0, 0, 1 },
    { "macros::EFFECT_DETACH_KIND_WORK", VICFX_EFFECT_STOP, 0, 2, 1 },
    { "macros::AFTER_IMAGE4_ON", VICFX_TRAIL, 0, 0, 1 },
    { "macros::AFTER_IMAGE4_ON_arg29", VICFX_TRAIL, 0, 0, 1 },
    { "macros::AFTER_IMAGE_OFF", VICFX_TRAIL, 0, 0, 0 },
    { "macros::FLASH", VICFX_COLOUR, 0, 0, 0 },
    { "macros::FLASH_NO_STOP", VICFX_COLOUR, 0, 0, 0 },
    { "macros::FLASH_FRM", VICFX_COLOUR, 0, 0, 0 },
    { "macros::BURN_COLOR", VICFX_COLOUR, 0, 0, 0 },
    { "macros::BURN_COLOR_FRAME", VICFX_COLOUR, 0, 0, 0 },
    { "macros::COL_NORMAL", VICFX_COLOUR, 0, 0, 1 },
    { "macros::BURN_COLOR_NORMAL", VICFX_COLOUR, 0, 0, 1 },
    { "ArticleModule::generate_article", UX_ARTICLE, 0, 0, 0 },
    { "ArticleModule::set_visibility_whole", UX_ARTICLE, 0, 0, 1 },
    { "ArticleModule::change_motion", UX_ARTICLE, 0, 0, 2 },
    { "ArticleModule::remove_exist", UX_ARTICLE, 0, 0, 3 },
    { "ArticleModule::remove", UX_ARTICLE, 0, 0, 3 },
    { "VisibilityModule::set_int64", UX_VIS, 0, 0, 0 },
    { "VisibilityModule::set_whole", UX_VIS, 0, 0, 1 },
};
#define UX_NCMDS (sizeof kUxCmds / sizeof kUxCmds[0])

static const UxCmd *ux_cmd(u32 crc, u32 *key)
{
    for (u32 i = 0; i < UX_NCMDS; i++)
        if (key[i] == crc) return &kUxCmds[i];
    return NULL;
}

// The k-th argument after the call's (crc, target, flags): k = 0 is `self` (victoryx_ult.c's layout, ult_vfx.c a_tag / a_hash).
static u32 a_tag(const u32 *p, u32 n, u32 k) { return 3 + 2 * k < n ? p[3 + 2 * k] >> 24 : ULT_ARG_NONE; }
static u64 a_val(const u32 *p, u32 n, u32 k) { return 3 + 2 * k + 1 < n ? ((u64)(p[3 + 2 * k] & 0xFF) << 32) | p[3 + 2 * k + 1] : 0; }
static f32 a_num(const u32 *p, u32 n, u32 k, f32 d)
{
    const u32 t = a_tag(p, n, k);
    const u32 v = (u32)a_val(p, n, k);
    if (t == ULT_ARG_FLOAT) {
        f32 f;
        memcpy(&f, &v, 4);
        return f;
    }
    return t == ULT_ARG_INT ? (f32)(s32)v : d;
}

typedef struct UxExist { u32 id[8], n; } UxExist;
static bool ex_has(const u32 *id, u32 n, u32 v) { for (u32 i = 0; i < n; i++) if (id[i] == v) return true; return false; }
static void ex_set(u32 *id, u32 *n, u32 v, bool on)
{
    for (u32 i = 0; i < *n; i++)
        if (id[i] == v) {
            if (!on) id[i] = id[--*n];
            return;
        }
    if (on && *n < 8) id[(*n)++] = v;
}

typedef struct UxWalk {
    VicFxList *out;
    const char *motion, *fighter;
    u32 key[UX_NCMDS];
    u32 seen[UX_NCMDS];       // the calls of each name met so far in this script (raw[1]: the backend's nth)
    u32 unknown;
    u32 exist[8], nexist;     // the article ids the motion has made and not removed so far: what IS_EXIST_ARTICLE answers
    FILE *log;
} UxWalk;

static void hex40(char *out, size_t n, u64 h) { snprintf(out, n, "0x%010llx", (unsigned long long)h); }

// An article's id -> its name (FIGHTER_<F>_GENERATE_ARTICLE_<NAME>, lower case), as models.c ult_draw_script_wmodel names them; a
// constant the table lacks (ULT_ARG_CONSTNAME: its name's CRC) by the translator's names.
static void article_name(const char *fighter, u32 tag, u32 id, char *out, size_t n)
{
    char prefix[64], up[32];
    size_t u = 0;
    for (; fighter[u] && u + 1 < sizeof up; u++) up[u] = fighter[u] >= 'a' && fighter[u] <= 'z' ? (char)(fighter[u] - 32) : fighter[u];
    up[u] = 0;
    snprintf(prefix, sizeof prefix, "FIGHTER_%s_GENERATE_ARTICLE_", up);
    const char *cn = tag == ULT_ARG_CONSTNAME ? (ult_acmd_names() ? ult_label(ult_acmd_names(), id) : NULL) : ult_lua_cname(prefix, id);
    if (cn && strncmp(cn, prefix, strlen(prefix))) cn = NULL;
    size_t j = 0;
    for (const char *p = cn ? cn + strlen(prefix) : ""; *p && j + 1 < n; p++) out[j++] = *p >= 'A' && *p <= 'Z' ? (char)(*p + 32) : *p;
    out[j] = 0;
    if (!j) snprintf(out, n, "article_%u", (unsigned)id);
}

static u32 ux_op(void *user, f32 frame, const u32 *a, u32 n)
{
    UxWalk *w = user;
    if (n < 2) return SM_SOP_NEXT;
    const u32 *p = a + 1;   // (crc, target, flags, the argument pairs)
    const u32 np = n - 1;
    // macros::IS_EXIST_ARTICLE(self, id): answered from the articles the victory pose made (a wait starts with its pose's): Diddy Kong's
    // game_win2wait removes the jetpack game_win2 made only if it exists (claim ult.model.victory-article-exists)
    if (a[0] == ULT_SOP_IF && np >= 5 && p[0] == ult_crc32("macros::IS_EXIST_ARTICLE", 24)) {
        const u32 k0 = a_tag(p, np, 0) == ULT_ARG_SELF ? 1 : 0, id = (u32)a_val(p, np, k0);
        bool t = ex_has(w->exist, w->nexist, id);
        if (p[2] & 1) t = !t;
        return t || p[1] == ULT_NO_TARGET ? SM_SOP_NEXT : p[1];
    }
    const UxCmd *c = ux_cmd(p[0], w->key);
    if (!c) {
        if (getenv("SM_VICFX_DUMP") && (a[0] == ULT_SOP_COSMETIC || a[0] == ULT_SOP_OTHER || a[0] == ULT_SOP_ARTICLE)) {
            const char *nm = ult_acmd_names() ? ult_label(ult_acmd_names(), p[0]) : NULL;
            fprintf(stderr, "vicfx:   %-10s f%6.1f %s (not listed)\n", w->motion, (double)frame, nm ? nm : "?");
        }
        w->unknown++;
        return SM_SOP_NEXT;
    }
    const u32 ci = (u32)(c - kUxCmds), nth = w->seen[ci]++;
    const u8 kind = c->kind == UX_ARTICLE ? (c->sub == 3 || (c->sub == 1 && !(a_val(p, np, 2) & 1)) ? VICFX_PROP_HIDE : VICFX_PROP)
                    : c->kind == UX_VIS   ? VICFX_VIS
                                          : c->kind;
    VicFxEv *e = vicfx_list_add(w->out, w->motion, frame, kind);
    if (!e) return SM_SOP_NEXT;
    e->raw[0] = p[0], e->raw[1] = nth, e->nraw = 2;
    if (getenv("SM_VICFX_DUMP")) fprintf(stderr, "vicfx:   %-10s f%6.1f %s #%u\n", w->motion, (double)frame, c->name, (unsigned)nth);
    switch (c->kind) {
    case VICFX_EFFECT: {
        const u32 k0 = c->layout == 1 || c->layout == 3 ? 2 : 1;   // the joint's argument - 1
        const u64 eff = c->layout == 2 ? 0 : a_val(p, np, c->layout == 3 ? 2 : 1);   // (BRANCH: the ground one, the puppet stands)
        if (eff == 0x0425cbfc4full) {   // hash40("null"): the scripts' no-effect placeholder (ult_vfx.c spawn_script requests nothing)
            w->out->n--;
            return SM_SOP_NEXT;
        }
        if (c->layout == 2) snprintf(e->name, sizeof e->name, "work:%u", (unsigned)a_val(p, np, 1));
        else hex40(e->name, sizeof e->name, eff);
        e->id = (s32)(u32)eff;
        const u64 joint = a_val(p, np, k0 + 1);
        e->a = (s32)(u32)joint;
        e->bone = -1;
        for (u32 q = 0; q < 3; q++) e->off[q] = a_num(p, np, k0 + 2 + q, 0.0F), e->rot[q] = a_num(p, np, k0 + 5 + q, 0.0F) * (3.14159265F / 180.0F);
        e->scale = a_num(p, np, k0 + 8, 1.0F);
        e->follow = c->follow ? VICFX_FOLLOW : VICFX_PLACED;
        e->end = VICFX_END_LIFE;
        break;
    }
    case VICFX_EFFECT_STOP:
        if (c->layout == 2) snprintf(e->name, sizeof e->name, "work:%u", (unsigned)a_val(p, np, 1));
        else hex40(e->name, sizeof e->name, a_val(p, np, 1)), e->id = (s32)(u32)a_val(p, np, 1);
        e->a = c->sub;
        break;
    case VICFX_TRAIL:
        e->b = c->sub;
        if (c->sub) e->a = (s32)(u32)a_val(p, np, 4);   // (the first edge's joint)
        break;
    case VICFX_COLOUR:
        e->id = c->sub ? -1 : 0;
        if (!c->sub)
            for (u32 q = 0; q < 3; q++) e->off[q] = a_num(p, np, 1 + q + (strstr(c->name, "_FRM") || strstr(c->name, "_FRAME") ? 1 : 0), 0.0F);
        break;
    case UX_ARTICLE: {
        const u32 id = (u32)a_val(p, np, 1);
        e->id = (s32)id;
        if (c->sub == 3 || (c->sub == 1 && !(a_val(p, np, 2) & 1))) ex_set(w->exist, &w->nexist, id, false);
        else if (c->sub == 0) ex_set(w->exist, &w->nexist, id, true);
        article_name(w->fighter, a_tag(p, np, 1), id, e->name, sizeof e->name);
        e->a = c->sub == 3 ? 0 : c->sub;
        e->b = c->sub == 1 ? (s32)(a_val(p, np, 2) & 1) : c->sub == 0 ? (s32)(a_val(p, np, 2) & 1) : 1;   // (generate: linked; visibility: on)
        if (c->sub == 2) {
            char m[24];
            hex40(m, sizeof m, a_val(p, np, 2));
            size_t l = strlen(e->name);
            snprintf(e->name + l, sizeof e->name - l, ":%s", m);
        }
        break;
    }
    case UX_VIS:
        if (c->sub == 1) {
            e->a = -1, e->b = (s32)(a_val(p, np, 1) & 1);
            break;
        }
        snprintf(e->name, sizeof e->name, "0x%010llx=0x%010llx", (unsigned long long)a_val(p, np, 1), (unsigned long long)a_val(p, np, 2));
        e->a = (s32)(u32)a_val(p, np, 1), e->b = (s32)(u32)a_val(p, np, 2);
        break;
    default: break;
    }
    return SM_SOP_NEXT;
}

static char *read_text(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *t = n >= 0 ? malloc((size_t)n + 1) : NULL;
    size_t got = t ? fread(t, 1, (size_t)n, f) : 0;
    if (t) t[got] = 0;
    fclose(f);
    return t;
}

// The scripts' names by motion: the pose name, the script suffix (sound_<s> / effect_<s> ..., victoryx_ult.c's kWant and the waits).
static const struct { const char *motion, *script; } kUxMotions[] = {
    { "win1", "win1" }, { "win2", "win2" }, { "win3", "win3" }, { "win1_wait", "win1wait" }, { "win2_wait", "win2wait" },
    { "win3_wait", "win3wait" }, { "appeal_hi", "appealhir" }, { "appeal_s", "appealsr" }, { "appeal_lw", "appeallwr" },
};

s32 vicfx_collect_ult(s32 kind, const char *fid, VicFxList *out, FILE *log)
{
    (void)fid;
    if (kind < 0 || kind >= ULT_NKINDS || !ult_acmd_dir()) return -1;
    const char *name = kUltKindNames[kind];
    char path[1200];
    snprintf(path, sizeof path, "%s/%s.acmd", ult_acmd_dir(), name);
    char *text = read_text(path);
    if (!text) {
        if (log) fprintf(log, "vicfx: ultimate %s: no %s (ultx acmd)\n", name, path);
        return -1;
    }
    snprintf(path, sizeof path, "%s/common.acmd", ult_acmd_dir());
    char *common = read_text(path);
    UltAcmdFile f;
    UltAcmdDiag d;
    memset(&f, 0, sizeof f);
    memset(&d, 0, sizeof d);
    s32 found = -1;
    if (ult_acmd_translate_ext(text, common, NULL, &f, &d)) {
        found = 0;
        UxWalk w;
        memset(&w, 0, sizeof w);
        w.out = out, w.fighter = name, w.log = log;
        for (u32 i = 0; i < UX_NCMDS; i++) w.key[i] = ult_crc32(kUxCmds[i].name, strlen(kUxCmds[i].name));
        const u64 agent = ult_hash40(name);
        UxExist after[3];
        memset(after, 0, sizeof after);
        static const char *const kCat[] = { "effect", "game", "expression" };
        static const int kCatId[] = { ULT_CAT_EFFECT, ULT_CAT_GAME, ULT_CAT_EXPRESSION };
        for (u32 k = 0; k < sizeof kUxMotions / sizeof kUxMotions[0]; k++) {
            bool any = false;
            w.motion = kUxMotions[k].motion;
            const bool wait = strstr(w.motion, "_wait") != NULL;
            w.nexist = 0;
            if (wait && w.motion[3] >= '1' && w.motion[3] <= '3') w.nexist = after[w.motion[3] - '1'].n, memcpy(w.exist, after[w.motion[3] - '1'].id, sizeof w.exist);   // (a wait follows its pose)
            for (u32 c = 0; c < 3; c++) {
                char sn[48];
                snprintf(sn, sizeof sn, "%s_%s", kCat[c], kUxMotions[k].script);
                const u64 hs = ult_hash40(sn);
                for (u32 i = 0; i < f.n; i++) {
                    const UltAcmdScript *sc = &f.s[i];
                    if (sc->category != kCatId[c]) continue;
                    if (strcmp(sc->agent, name) && !(!strncmp(sc->agent, "0x", 2) && strtoull(sc->agent, NULL, 16) == agent)) continue;
                    const u64 h = !strncmp(sc->name, "0x", 2) ? strtoull(sc->name, NULL, 16) : ult_hash40(sc->name);
                    if (h != hs) continue;
                    any = true;
                    memset(w.seen, 0, sizeof w.seen);   // (the calls' count is per script: the backend's nth is in the effect script)
                    vic_walk(sc->script, 900.0F, ux_op, &w);
                }
            }
            if (!wait && w.motion[0] == 'w' && w.motion[3] >= '1' && w.motion[3] <= '3') memcpy(after[w.motion[3] - '1'].id, w.exist, sizeof w.exist), after[w.motion[3] - '1'].n = w.nexist;
            if (any) {
                vicfx_list_mark(out, kUxMotions[k].motion);
                found++;
            }
        }
    } else if (log) fprintf(log, "vicfx: ultimate %s: its scripts don't translate\n", name);
    ult_acmd_file_free(&f);
    free(text);
    free(common);
    return found;
}
