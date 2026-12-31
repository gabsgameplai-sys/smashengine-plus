// ult_acmd.c — see ult_acmd.h. UNVERIFIED against a trace. Importer code, never sim code
// (the call-name registry below is a process-wide table for printing only).
#include "ult_acmd.h"

#include <ctype.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// --- constants ------------------------------------------------------------------------------------

struct UltConsts { UltLabels *names; u32 n; char **name; s64 *val; };

UltConsts *ult_consts_load(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *t = n >= 0 ? malloc((size_t)n + 1) : NULL;
    size_t got = t ? fread(t, 1, (size_t)n, f) : 0;
    fclose(f);
    if (!t) return NULL;
    t[got] = 0;
    UltConsts *c = ult_consts_parse(t);
    free(t);
    return c;
}

UltConsts *ult_consts_parse(const char *text)
{
    UltConsts *c = calloc(1, sizeof *c);
    u32 cap = 0;
    char line[512];
    // (a line at a time, as fgets with 512 bytes reads them: a longer line is read in pieces)
    for (const char *p = text; p && *p;) {
        const char *nl = strchr(p, '\n');
        size_t k = nl ? (size_t)(nl - p) + 1 : strlen(p);
        if (k > sizeof line - 1) k = sizeof line - 1;
        memcpy(line, p, k);
        line[k] = 0;
        p += k;
        char nm[200];
        char val[64];
        if (sscanf(line, " %199[A-Za-z0-9_]: %63[-0-9a-fA-FxX] ,", nm, val) != 2) continue;   // (lower case too: COLLISION_SITUATION_MASK_GA_d / _G_d read as their name hash before; claim ult.acmd.const-lowercase)
        if (c->n == cap) {
            cap = cap ? cap * 2 : 4096;
            c->name = realloc(c->name, sizeof *c->name * cap);
            c->val = realloc(c->val, sizeof *c->val * cap);
        }
        c->name[c->n] = strdup(nm);
        c->val[c->n] = strtoll(val, NULL, 0);
        c->n++;
    }
    // Index by hash40 of the name for lookup.
    c->names = ult_labels_new();
    for (u32 i = 0; i < c->n; i++) {
        char idx[16];
        snprintf(idx, sizeof idx, "%u", i);
        ult_labels_put(c->names, ult_hash40(c->name[i]), idx);
    }
    return c;
}

void ult_consts_free(UltConsts *c)
{
    if (!c) return;
    for (u32 i = 0; i < c->n; i++) free(c->name[i]);
    free(c->name);
    free(c->val);
    ult_labels_free(c->names);
    free(c);
}

bool ult_consts_get(const UltConsts *c, const char *name, s64 *out)
{
    if (!c) return false;
    const char *idx = ult_label(c->names, ult_hash40(name));
    if (!idx) return false;
    u32 i = (u32)strtoul(idx, NULL, 10);
    if (i >= c->n || strcmp(c->name[i], name)) return false;
    *out = c->val[i];
    return true;
}

u32 ult_consts_count(const UltConsts *c) { return c ? c->n : 0; }
const char *ult_consts_name(const UltConsts *c, u32 i) { return c && i < c->n ? c->name[i] : NULL; }

// --- call classes ---------------------------------------------------------------------------------

static const struct { const char *pat; u32 cls; } kClass[] = {
    { "macros::is_excute", ULT_SOP_EXCUTE },
    { "macros::ATTACK", ULT_SOP_HITBOX }, { "macros::ATTACK_ABS", ULT_SOP_HITBOX }, { "macros::ATTACK_IGNORE_THROW", ULT_SOP_HITBOX },
    { "macros::ATK_*", ULT_SOP_HITBOX_MOD }, { "AttackModule::*", ULT_SOP_HITBOX_MOD }, { "attack!", ULT_SOP_HITBOX_MOD },
    { "macros::CATCH", ULT_SOP_GRAB }, { "GrabModule::*", ULT_SOP_GRAB }, { "grab!", ULT_SOP_GRAB },
    { "CatchModule::*", ULT_SOP_GRAB },
    { "macros::HIT_NODE", ULT_SOP_HURTBOX }, { "macros::HIT_NO", ULT_SOP_HURTBOX }, { "macros::WHOLE_HIT", ULT_SOP_HURTBOX },
    { "macros::HIT_RESET_ALL", ULT_SOP_HURTBOX }, { "HitModule::*", ULT_SOP_HURTBOX },
    { "macros::SEARCH", ULT_SOP_DAMAGE }, { "macros::FT_ADD_DAMAGE", ULT_SOP_DAMAGE }, { "SearchModule::*", ULT_SOP_DAMAGE }, { "search!", ULT_SOP_DAMAGE },
    { "DamageModule::*", ULT_SOP_DAMAGE }, { "damage!", ULT_SOP_DAMAGE }, { "shield!", ULT_SOP_DAMAGE },
    { "ShieldModule::*", ULT_SOP_DAMAGE }, { "ReflectorModule::*", ULT_SOP_DAMAGE }, { "AbsorberModule::*", ULT_SOP_DAMAGE },
    { "WorkModule::enable_transition_term*", ULT_SOP_TRANSITION }, { "WorkModule::unable_transition_term*", ULT_SOP_TRANSITION },
    { "CancelModule::*", ULT_SOP_TRANSITION }, { "cancel!", ULT_SOP_TRANSITION },
    { "WorkModule::*", ULT_SOP_VARIABLE }, { "get_value_*", ULT_SOP_VARIABLE },
    { "KineticModule::*", ULT_SOP_KINETIC }, { "macros::SET_SPEED_EX", ULT_SOP_KINETIC }, { "macros::SET_SPEED", ULT_SOP_KINETIC }, { "macros::ADD_SPEED*", ULT_SOP_KINETIC },
    { "macros::CLR_SPEED*", ULT_SOP_KINETIC }, { "physics!", ULT_SOP_KINETIC }, { "PhysicsModule::*", ULT_SOP_KINETIC },
    { "GroundModule::*", ULT_SOP_GROUND }, { "macros::SET_AIR", ULT_SOP_GROUND }, { "macros::SET_GROUND", ULT_SOP_GROUND }, { "macros::SA_SET", ULT_SOP_GROUND },
    { "macros::FT_MOTION_RATE", ULT_SOP_MOTION }, { "MotionModule::*", ULT_SOP_MOTION },
    { "macros::FT_START_ADJUST_MOTION_FRAME", ULT_SOP_MOTION }, { "macros::FT_START_ADJUST_MOTION_FRAME_REVISED", ULT_SOP_MOTION },
    { "ArticleModule::*", ULT_SOP_ARTICLE }, { "macros::IS_EXIST_ARTICLE", ULT_SOP_ARTICLE }, { "article!", ULT_SOP_ARTICLE },
    { "ItemModule::*", ULT_SOP_ITEM }, { "macros::SHOOT_ITEM*", ULT_SOP_ITEM }, { "macros::THROW_ITEM*", ULT_SOP_ITEM },
    { "macros::IS_HAVE_ITEM_KIND", ULT_SOP_ITEM }, { "item!", ULT_SOP_ITEM },
    { "macros::REVERSE_LR", ULT_SOP_FIGHTER }, { "PostureModule::*", ULT_SOP_FIGHTER }, { "SlowModule::*", ULT_SOP_FIGHTER },
    { "JostleModule::*", ULT_SOP_FIGHTER }, { "StopModule::*", ULT_SOP_FIGHTER }, { "macros::IS_RANDOM", ULT_SOP_FIGHTER },
    { "notify_event_msc_cmd!", ULT_SOP_FIGHTER }, { "AreaModule::*", ULT_SOP_FIGHTER }, { "macros::AREA_WIND*", ULT_SOP_FIGHTER },
    { "macros::SLOW_OPPONENT", ULT_SOP_FIGHTER }, { "macros::FT_CATCH_STOP", ULT_SOP_FIGHTER }, { "FighterSpecializer_*", ULT_SOP_FIGHTER }, { "FighterAreaModuleImpl::*", ULT_SOP_FIGHTER },
    { "macros::FT_START_CUTIN", ULT_SOP_COSMETIC }, { "macros::FT_ATTACK_ABS_CAMERA_QUAKE", ULT_SOP_COSMETIC },
    { "macros::CANCEL_FILL_SCREEN", ULT_SOP_COSMETIC },
    // cosmetic: effects, sound, rumble, camera, visibility, colour, slope/foot IK
    { "macros::EFFECT*", ULT_SOP_COSMETIC }, { "macros::LAST_*", ULT_SOP_COSMETIC }, { "macros::FOOT_EFFECT", ULT_SOP_COSMETIC },
    { "macros::LANDING_EFFECT", ULT_SOP_COSMETIC }, { "macros::DOWN_EFFECT", ULT_SOP_COSMETIC }, { "macros::PLAY_*", ULT_SOP_COSMETIC },
    { "macros::STOP_SE", ULT_SOP_COSMETIC }, { "macros::SET_*SE*", ULT_SOP_COSMETIC }, { "macros::RUMBLE*", ULT_SOP_COSMETIC },
    { "ControlModule::set_rumble", ULT_SOP_COSMETIC }, { "macros::QUAKE", ULT_SOP_COSMETIC }, { "macros::FLASH", ULT_SOP_COSMETIC },
    { "macros::COL_*", ULT_SOP_COSMETIC }, { "macros::BURN_COLOR*", ULT_SOP_COSMETIC }, { "macros::CAM_*", ULT_SOP_COSMETIC },
    { "macros::CHECK_FINISH_CAMERA", ULT_SOP_COSMETIC }, { "macros::*_FINAL_*", ULT_SOP_COSMETIC }, { "macros::FILL_SCREEN", ULT_SOP_COSMETIC },
    { "macros::START_INFO_FLASH_EYE", ULT_SOP_COSMETIC }, { "macros::SET_PLAY_INHIVIT", ULT_SOP_COSMETIC },
    { "macros::FT_SET_FINAL_FEAR_FACE", ULT_SOP_COSMETIC }, { "macros::GET_VOICE_REGION", ULT_SOP_COSMETIC },
    { "EffectModule::*", ULT_SOP_COSMETIC }, { "SoundModule::*", ULT_SOP_COSMETIC }, { "VisibilityModule::*", ULT_SOP_COSMETIC },
    { "CameraModule::*", ULT_SOP_COSMETIC }, { "lua_bind::FighterCutInManager::*", ULT_SOP_COSMETIC }, { "slope!", ULT_SOP_COSMETIC },
    { "camera!", ULT_SOP_COSMETIC },
    { "WeaponSpecializer_MasterSwordflare::*", ULT_SOP_COSMETIC },   // (PT1230b: the Sword of the Creator's glow fades, read by the presentation: claim ult.master.sword-flare)
    { "sound!", ULT_SOP_COSMETIC }, { "effect!", ULT_SOP_COSMETIC }, { "color_blend!", ULT_SOP_COSMETIC },
};

static bool match(const char *pat, const char *s)
{
    for (; *pat; pat++, s++) {
        if (*pat == '*') {
            for (;; s++) {
                if (match(pat + 1, s)) return true;
                if (!*s) return false;
            }
        }
        if (*pat != *s) return false;
    }
    return !*s;
}

u32 ult_acmd_class(const char *call)
{
    // Exact entries win over patterns ("macros::ATTACK" before "macros::ATK_*").
    for (int i = 0; i < SM_ARRAY_COUNT(kClass); i++)
        if (!strchr(kClass[i].pat, '*') && !strcmp(kClass[i].pat, call)) return kClass[i].cls;
    for (int i = 0; i < SM_ARRAY_COUNT(kClass); i++)
        if (strchr(kClass[i].pat, '*') && match(kClass[i].pat, call)) return kClass[i].cls;
    return ULT_SOP_OTHER;
}

const char *ult_sop_name(u32 op)
{
    static const char *const k[ULT_SOP_COUNT] = { "COSMETIC", "OTHER", "IF", "EXCUTE", "LOCAL", "COMMON", "MOTION",
                                                 "HITBOX", "HITBOX_MOD", "GRAB", "HURTBOX", "DAMAGE", "TRANSITION",
                                                 "VARIABLE", "KINETIC", "GROUND", "FIGHTER", "ARTICLE", "ITEM" };
    return op < ULT_SOP_COUNT ? k[op] : "?";
}

static UltLabels *s_names;   // call-name CRC -> name, for printing

const UltLabels *ult_acmd_names(void) { return s_names; }

static u32 name_id(const char *s)
{
    if (!s_names) s_names = ult_labels_new();
    u32 c = ult_crc32(s, strlen(s));
    if (!ult_label(s_names, c)) ult_labels_put(s_names, c, s);
    return c;
}

// --- tokenizer ------------------------------------------------------------------------------------

typedef enum { T_END, T_ID, T_NUM, T_STR, T_PUNCT, T_COMMENT } TokKind;
typedef struct Tok { TokKind k; const char *p; u32 n; } Tok;

typedef struct Lx { const char *s; Tok t; } Lx;

static void next(Lx *x)
{
    const char *s = x->s;
    for (;;) {
        while (*s && isspace((unsigned char)*s)) s++;
        if (s[0] != '/' || s[1] != '*') break;   // /* ... */ (the dump's "TODO: macro expects 2 args")
        const char *e = strstr(s + 2, "*/");
        s = e ? e + 2 : s + strlen(s);
    }
    Tok t = { T_END, s, 0 };
    if (!*s) { x->t = t, x->s = s; return; }
    if (s[0] == '/' && s[1] == '/') {
        const char *e = strchr(s, '\n');
        t.k = T_COMMENT, t.n = e ? (u32)(e - s) : (u32)strlen(s);
    } else if (isalpha((unsigned char)*s) || *s == '_') {
        const char *e = s;
        for (;;) {
            while (isalnum((unsigned char)*e) || *e == '_') e++;
            if (e[0] == ':' && e[1] == ':' && (isalpha((unsigned char)e[2]) || e[2] == '_')) { e += 2; continue; }
            break;
        }
        if (*e == '!' && e[1] == '(') e++;   // name!( ... ) macro
        t.k = T_ID, t.n = (u32)(e - s);
    } else if (isdigit((unsigned char)*s)) {
        const char *e = s;
        if (e[0] == '0' && (e[1] == 'x' || e[1] == 'X')) { e += 2; while (isxdigit((unsigned char)*e)) e++; }
        else {
            while (isdigit((unsigned char)*e)) e++;
            if (*e == '.' && isdigit((unsigned char)e[1])) { e++; while (isdigit((unsigned char)*e)) e++; }
            if (*e == 'e' || *e == 'E') { e++; if (*e == '-' || *e == '+') e++; while (isdigit((unsigned char)*e)) e++; }
        }
        while (isalnum((unsigned char)*e) || *e == '_') e++;   // suffixes (u32, f32)
        t.k = T_NUM, t.n = (u32)(e - s);
    } else if (*s == '"') {
        const char *e = s + 1;
        while (*e && *e != '"') e += e[0] == '\\' && e[1] ? 2 : 1;
        t.k = T_STR, t.n = (u32)(e - s) + (*e == '"');
    } else {
        static const char *const two[] = { "==", "!=", "<=", ">=", "&&", "||", "..", "->" };
        t.k = T_PUNCT, t.n = 1;
        for (int i = 0; i < SM_ARRAY_COUNT(two); i++)
            if (s[0] == two[i][0] && s[1] == two[i][1]) t.n = 2;
    }
    x->t = t;
    x->s = s + t.n;
}

static bool is(const Lx *x, const char *w) { return x->t.n == strlen(w) && !memcmp(x->t.p, w, x->t.n); }
static bool accept(Lx *x, const char *w) { if (!is(x, w)) return false; next(x); return true; }
static void tokstr(const Tok *t, char *out, size_t n) { snprintf(out, n, "%.*s", (int)t->n, t->p); }

// --- emitter --------------------------------------------------------------------------------------

typedef struct Tx {
    Lx x;
    u32 *w;
    u32 n, cap;
    const UltConsts *consts;
    UltAcmdDiag *d;
    char local[16][48];
    u32 nlocal;
    bool bad;
} Tx;

static void put(Tx *t, u32 v)
{
    if (t->n == t->cap) t->w = realloc(t->w, sizeof *t->w * (t->cap = t->cap ? t->cap * 2 : 256));
    t->w[t->n++] = v;
}

static u32 fbits(f32 f) { u32 u; memcpy(&u, &f, 4); return u; }

typedef struct Arg { u32 hi, lo; } Arg;

// The floats of a Vector2f / Vector3f argument (kept in the IR only as the CRC of their bits): the first two, by that CRC, for the few ops that read them
// (AttackModule::set_vec_target_pos). Filled when a script is translated, read by ult_acmd_vec (claim ult.acmd.vec-args).
static struct { u32 crc; u32 x, y; } g_vec[256];
static u32 g_nvec;
static void vec_note(u32 crc, const u32 *bits, u32 nb)
{
    if (nb < 2) return;
    for (u32 i = 0; i < g_nvec; i++)
        if (g_vec[i].crc == crc) return;
    if (g_nvec < 256) g_vec[g_nvec].crc = crc, g_vec[g_nvec].x = bits[0], g_vec[g_nvec].y = bits[1], g_nvec++;
}
bool ult_acmd_vec(u32 crc, f32 *x, f32 *y)
{
    for (u32 i = 0; i < g_nvec; i++)
        if (g_vec[i].crc == crc) {
            memcpy(x, &g_vec[i].x, 4);
            memcpy(y, &g_vec[i].y, 4);
            return true;
        }
    return false;
}
#define ARG(tag, hi8, lo) ((Arg){ (u32)(tag) << 24 | ((hi8) & 0xFF), (u32)(lo) })

// Skip a balanced expression up to ',' ')' ';' or '{' at depth 0; returns its CRC.
static u32 skip_expr(Tx *t)
{
    const char *start = t->x.t.p;
    int depth = 0;
    const char *end = start;
    TokKind prev = T_END;
    while (t->x.t.k != T_END) {
        // A '{' right after a name opens a struct literal (&Vector3f{x: ..}); otherwise, at depth 0,
        // it opens the block of the if whose condition this is.
        bool brace_block = is(&t->x, "{") && prev != T_ID;
        if (depth == 0 && (is(&t->x, ",") || is(&t->x, ")") || is(&t->x, ";") || brace_block)) break;
        if (is(&t->x, "(") || is(&t->x, "[") || is(&t->x, "{")) depth++;
        if (is(&t->x, ")") || is(&t->x, "]") || is(&t->x, "}")) depth--;
        end = t->x.t.p + t->x.t.n;
        prev = t->x.t.k;
        next(&t->x);
    }
    t->d->expr_args++;
    return ult_crc32(start, (size_t)(end - start));
}

static Arg parse_arg(Tx *t)
{
    char b[256];
    Lx save = t->x;
    bool neg = accept(&t->x, "-");
    if (t->x.t.k == T_NUM) {
        tokstr(&t->x.t, b, sizeof b);
        next(&t->x);
        if (!is(&t->x, ",") && !is(&t->x, ")") && !is(&t->x, ";") && !is(&t->x, "{") && !is(&t->x, "}")) { t->x = save; return ARG(ULT_ARG_EXPR, 0, skip_expr(t)); }
        if (strchr(b, '.') || ((strchr(b, 'e') || strchr(b, 'E')) && !strchr(b, 'x'))) {
            f32 v = (f32)strtod(b, NULL);
            return ARG(ULT_ARG_FLOAT, 0, fbits(neg ? -v : v));
        }
        s64 v = strtoll(b, NULL, 0);
        // A 40-bit literal (0x0267aa281f) is a hash40 the dump couldn't name: the game passes a Hash40.
        if (!neg && (b[1] == 'x' || b[1] == 'X') && (u64)v > 0xFFFFFFFFull && (u64)v >> 40 == 0)
            return ARG(ULT_ARG_HASH40, (u32)((u64)v >> 32), (u32)v);
        return ARG(ULT_ARG_INT, 0, (u32)(neg ? -v : v));
    }
    if (neg) { t->x = save; return ARG(ULT_ARG_EXPR, 0, skip_expr(t)); }
    if (is(&t->x, "&")) {
        Lx s2 = t->x;
        next(&t->x);
        if (t->x.t.k == T_ID && t->x.t.n == 8 && !memcmp(t->x.t.p, "Vector", 6)) return parse_arg(t);
        t->x = s2;
    }
    if (accept(&t->x, "true")) return ARG(ULT_ARG_BOOL, 0, 1);
    if (accept(&t->x, "false")) return ARG(ULT_ARG_BOOL, 0, 0);
    if (accept(&t->x, "None")) return ARG(ULT_ARG_NONE, 0, 0);
    if (accept(&t->x, "*") && t->x.t.k == T_ID) {
        tokstr(&t->x.t, b, sizeof b);
        static const char kNs[] = "smash::lib::lua_const::";   // *smash::lib::lua_const::EffectScreenLayer::GROUND
        if (!strncmp(b, kNs, sizeof kNs - 1)) memmove(b, b + sizeof kNs - 1, strlen(b) - (sizeof kNs - 1) + 1);
        next(&t->x);
        if (accept(&t->x, "as")) next(&t->x);   // "*K as u32"
        s64 v;
        if (ult_consts_get(t->consts, b, &v)) return ARG(ULT_ARG_CONST, (u32)((u64)v >> 32), (u32)v);
        t->d->const_unresolved++;
        return ARG(ULT_ARG_CONSTNAME, 0, name_id(b));
    }
    if (t->x.t.k == T_ID) {
        tokstr(&t->x.t, b, sizeof b);
        if (!strcmp(b, "Some")) {
            next(&t->x);
            if (accept(&t->x, "(")) { Arg a = parse_arg(t); accept(&t->x, ")"); return a; }
        }
        // Enum casts the dump writes around a constant: AttackHeight(*ATTACK_HEIGHT_HIGH) is the constant.
        static const char *const kCast[] = { "AttackDirectionAxis", "ArticleOperationTarget", "AttackHeight", "HitStatus",
                                             "ItemKind" };
        for (int i = 0; i < SM_ARRAY_COUNT(kCast); i++)
            if (!strcmp(b, kCast[i])) {
                next(&t->x);
                if (accept(&t->x, "(")) {
                    Arg a = parse_arg(t);
                    if (accept(&t->x, ")")) return a;
                }
                t->x = save;
                return ARG(ULT_ARG_EXPR, 0, skip_expr(t));
            }
        // &Vector3f{x: 0.0, y: 0.3, z: 0.0}: the floats' bits (as the extracted form's (vec ...))
        if (!strcmp(b, "Vector2f") || !strcmp(b, "Vector3f") || !strcmp(b, "Vector4f")) {
            next(&t->x);
            u32 bits[4], nb = 0;
            if (accept(&t->x, "{")) {
                while (!is(&t->x, "}") && t->x.t.k != T_END && nb < 4) {
                    next(&t->x);   // x
                    if (!accept(&t->x, ":")) break;
                    Arg a = parse_arg(t);
                    f32 v = 0;
                    if ((a.hi >> 24) == ULT_ARG_FLOAT) memcpy(&v, &a.lo, 4);
                    else if ((a.hi >> 24) == ULT_ARG_INT) v = (f32)(s32)a.lo;
                    else break;
                    bits[nb++] = fbits(v);
                    accept(&t->x, ",");
                }
                if (accept(&t->x, "}")) {
                    u32 cr = ult_crc32(bits, nb * 4);
                    vec_note(cr, bits, nb);
                    return ARG(ULT_ARG_EXPR, 0, cr);
                }
            }
            t->x = save;
            return ARG(ULT_ARG_EXPR, 0, skip_expr(t));
        }
        if (!strcmp(b, "Hash40::new") || !strcmp(b, "hash40") || !strcmp(b, "Hash40::new_raw")) {
            next(&t->x);
            if (accept(&t->x, "(")) {
                u64 h = 0;
                if (t->x.t.k == T_STR) h = ult_hash40_n(t->x.t.p + 1, t->x.t.n - 2);
                else if (t->x.t.k == T_NUM) { tokstr(&t->x.t, b, sizeof b); h = strtoull(b, NULL, 0); }
                next(&t->x);
                if (accept(&t->x, ")")) return ARG(ULT_ARG_HASH40, (u32)(h >> 32), (u32)h);
            }
            t->x = save;
            return ARG(ULT_ARG_EXPR, 0, skip_expr(t));
        }
        if (!strcmp(b, "agent")) {
            next(&t->x);
            if (accept(&t->x, ".")) next(&t->x);
            if (accept(&t->x, "as")) {   // agent.battle_object as *mut Fighter
                accept(&t->x, "*");
                accept(&t->x, "mut") || accept(&t->x, "const");
                if (t->x.t.k == T_ID) next(&t->x);
            }
            if (is(&t->x, ",") || is(&t->x, ")")) return ARG(ULT_ARG_SELF, 0, 0);
            t->x = save;
            return ARG(ULT_ARG_EXPR, 0, skip_expr(t));
        }
        for (u32 i = 0; i < t->nlocal; i++)
            if (!strcmp(t->local[i], b)) {
                next(&t->x);
                if (is(&t->x, ",") || is(&t->x, ")")) return ARG(ULT_ARG_LOCAL, 0, i);
                if (accept(&t->x, "*") && t->x.t.k == T_NUM) {   // scale * 1.2: as the extracted form has it
                    char nb[64];
                    tokstr(&t->x.t, nb, sizeof nb);
                    next(&t->x);
                    if (is(&t->x, ",") || is(&t->x, ")")) {
                        u32 w[2] = { 0x6D756C00u, fbits((f32)strtod(nb, NULL)) };
                        return ARG(ULT_ARG_EXPR, 0, ult_crc32(w, sizeof w));
                    }
                }
                t->x = save;
                break;
            }
    }
    return ARG(ULT_ARG_EXPR, 0, skip_expr(t));
}

// NAME(args): emit SOP_GAME with class/name/target/flags; returns the index of the target word.
static u32 emit_call(Tx *t, const char *name, u32 cls, u32 flags, bool with_rhs_after)
{
    u32 hdr = t->n;
    put(t, 0);
    put(t, cls);
    put(t, name_id(name));
    u32 target = t->n;
    put(t, ULT_NO_TARGET);
    put(t, flags);
    if (accept(&t->x, "(")) {
        while (!is(&t->x, ")") && t->x.t.k != T_END) {
            Arg a = parse_arg(t);
            put(t, a.hi);
            put(t, a.lo);
            if (!accept(&t->x, ",")) break;
        }
        if (!accept(&t->x, ")")) t->bad = true;
    }
    (void)with_rhs_after;
    t->w[hdr] = SM_SCRIPT_HDR(SOP_GAME, t->n - hdr - 1);
    t->d->calls++;
    if (cls < ULT_SOP_COUNT) t->d->op_count[cls]++;
    return target;
}

static void patch(Tx *t, u32 at, u32 v) { t->w[at] = v; }

// is_excute guard: SOP_IF_EXEC (negated: jump when the thread executes). Returns the target word.
static u32 emit_if_exec(Tx *t, bool neg)
{
    put(t, SM_SCRIPT_HDR(SOP_IF_EXEC, neg ? 2 : 1));
    u32 target = t->n;
    put(t, ULT_NO_TARGET);
    if (neg) put(t, 1);
    t->d->op_count[ULT_SOP_EXCUTE]++;
    return target;
}

// A local slot for a `let` (the core keeps SM_SCRIPT_LOCALS; past that the last is shared).
static u32 new_local(Tx *t)
{
    if (t->nlocal < SM_SCRIPT_LOCALS) {
        t->nlocal++;
        if (t->nlocal > t->d->max_locals) t->d->max_locals = t->nlocal;
        return t->nlocal - 1;
    }
    t->d->locals_over++;
    return SM_SCRIPT_LOCALS - 1;
}

// The SOP_IF_LOCAL test for "local [cmp rhs]" (ULT_CMP_* is SM_LTEST_*'s order), when the right
// side is a constant the core can compare with; false otherwise (the caller keeps a game IF).
static bool local_test_of(Arg rhs, bool have_rhs, int cmp, bool neg, u32 *test, u32 *k)
{
    *test = (u32)cmp | (neg ? SM_LTEST_NOT : 0u), *k = 0;
    if (!have_rhs || !cmp) return !have_rhs && !cmp;
    switch (rhs.hi >> 24) {
    case ULT_ARG_FLOAT: *test |= SM_LTEST_F32; *k = rhs.lo; return true;
    case ULT_ARG_INT: case ULT_ARG_BOOL: *k = rhs.lo; return true;
    case ULT_ARG_CONST: *k = rhs.lo; return (rhs.hi & 0xFF) == ((s32)rhs.lo < 0 ? 0xFFu : 0u);   // fits in s32
    default: return false;
    }
}

// SOP_IF_LOCAL: returns the target word.
static u32 emit_if_local(Tx *t, u32 slot, u32 test, u32 k)
{
    put(t, SM_SCRIPT_HDR(SOP_IF_LOCAL, 4));
    put(t, slot), put(t, test);
    u32 target = t->n;
    put(t, ULT_NO_TARGET), put(t, k);
    t->d->local_conds++;
    return target;
}

static void unparsed(Tx *t)
{
    t->d->unparsed++;
    if (!t->d->first_unparsed[0]) tokstr(&t->x.t, t->d->first_unparsed, sizeof t->d->first_unparsed);
    // Skip to the end of the statement (or a block it opens).
    int depth = 0;
    while (t->x.t.k != T_END) {
        if (is(&t->x, "{")) depth++;
        if (is(&t->x, "}")) { if (!depth) return; depth--; if (!depth) { next(&t->x); return; } }
        if (is(&t->x, ";") && !depth) { next(&t->x); return; }
        next(&t->x);
    }
}

static void block(Tx *t);

// CALL or !CALL, optional compare; returns the IF op's target word index.
static u32 condition(Tx *t)
{
    bool neg = accept(&t->x, "!");
    char name[128];
    if (t->x.t.k != T_ID) { unparsed(t); return ULT_NO_TARGET; }
    tokstr(&t->x.t, name, sizeof name);
    next(&t->x);
    static const char *const ops[] = { "", "==", "!=", "<", "<=", ">", ">=" };
    if (!strcmp(name, "macros::is_excute") && is(&t->x, "(")) {
        // `if [!]macros::is_excute(agent) {`: the core's execute-flag branch
        Lx save = t->x;
        int depth = 0;
        do {
            if (is(&t->x, "(")) depth++;
            if (is(&t->x, ")")) depth--;
            next(&t->x);
        } while (depth > 0 && t->x.t.k != T_END);
        if (is(&t->x, "{")) {
            t->d->calls++;
            return emit_if_exec(t, neg);
        }
        t->x = save;
    }
    for (u32 i = 0; i < t->nlocal; i++) {
        // `if [!]local [op constant] {`: the core's local test
        if (strcmp(t->local[i], name) || is(&t->x, "(")) continue;
        Lx save = t->x;
        int cmp = 0;
        Arg rhs = { 0, 0 };
        for (u32 o = 1; o < SM_ARRAY_COUNT(ops) && !cmp; o++)
            if (accept(&t->x, ops[o])) cmp = (int)o, rhs = parse_arg(t);
        u32 test, k;
        if (is(&t->x, "{") && local_test_of(rhs, cmp != 0, cmp, neg, &test, &k)) return emit_if_local(t, i, test, k);
        t->x = save;
        break;
    }
    bool excute = !strcmp(name, "macros::is_excute") && !neg;
    u32 hdr = t->n;
    u32 target = emit_call(t, name, excute ? ULT_SOP_EXCUTE : ULT_SOP_IF, neg ? 1u : 0u, true);
    for (u32 o = 1; o < SM_ARRAY_COUNT(ops); o++)
        if (accept(&t->x, ops[o])) {
            t->w[target + 1] |= o << 8;
            Arg a = parse_arg(t);
            put(t, a.hi);
            put(t, a.lo);
            t->w[hdr] = SM_SCRIPT_HDR(SOP_GAME, t->n - hdr - 1);
            break;
        }
    if (is(&t->x, "&&") || is(&t->x, "||")) {
        t->d->complex_conds++;
        while (!is(&t->x, "{") && t->x.t.k != T_END) next(&t->x);
    }
    return target;
}

static void if_chain(Tx *t)
{
    u32 f = condition(t);
    if (!accept(&t->x, "{")) { t->bad = true; return; }
    block(t);
    if (accept(&t->x, "else")) {
        put(t, SM_SCRIPT_HDR(SOP_GOTO, 1));
        u32 g = t->n;
        put(t, ULT_NO_TARGET);
        if (f != ULT_NO_TARGET) patch(t, f, t->n);
        if (accept(&t->x, "if")) if_chain(t);
        else if (accept(&t->x, "{")) block(t);
        else t->bad = true;
        patch(t, g, t->n);
    } else if (f != ULT_NO_TARGET) {
        patch(t, f, t->n);
    }
}

static void statement(Tx *t)
{
    char name[128];
    t->d->statements++;
    if (t->x.t.k == T_COMMENT) {
        // "// TODO: game_CaptureCutCommon();": a call into lua2cpp_common.
        const char *p = t->x.t.p;
        const char *e = p + t->x.t.n;
        const char *todo = strstr(p, "TODO: ");
        if (todo && todo < e) {
            const char *s = todo + 6, *q = s;
            while (q < e && (isalnum((unsigned char)*q) || *q == '_')) q++;
            if (q < e && *q == '(' && q > s) {
                snprintf(name, sizeof name, "%.*s", (int)(q - s), s);
                u32 hdr = t->n;
                put(t, 0), put(t, ULT_SOP_COMMON), put(t, name_id(name)), put(t, ULT_NO_TARGET), put(t, 0);
                t->w[hdr] = SM_SCRIPT_HDR(SOP_GAME, 4);
                t->d->common_calls++;
                t->d->op_count[ULT_SOP_COMMON]++;
            }
        }
        t->d->statements--;
        next(&t->x);
        return;
    }
    if (accept(&t->x, "if")) { if_chain(t); return; }
    if (accept(&t->x, "loop")) {
        if (!accept(&t->x, "{")) { t->bad = true; return; }
        put(t, SM_SCRIPT_HDR(SOP_LOOP_BEGIN, 1)), put(t, 0);
        block(t);
        put(t, SM_SCRIPT_HDR(SOP_LOOP_END, 0));
        return;
    }
    if (accept(&t->x, "for")) {
        // for _ in 0..N {
        u32 count = 0;
        if (accept(&t->x, "_") && accept(&t->x, "in") && t->x.t.k == T_NUM) {
            next(&t->x);
            if (accept(&t->x, "..") && t->x.t.k == T_NUM) {
                tokstr(&t->x.t, name, sizeof name);
                count = (u32)strtoul(name, NULL, 0);
                next(&t->x);
            }
        }
        if (!count || !accept(&t->x, "{")) { unparsed(t); return; }
        put(t, SM_SCRIPT_HDR(SOP_LOOP_BEGIN, 1)), put(t, count);
        block(t);
        put(t, SM_SCRIPT_HDR(SOP_LOOP_END, 0));
        return;
    }
    if (accept(&t->x, "let")) {
        if (t->x.t.k != T_ID) { unparsed(t); return; }
        u32 slot = new_local(t);
        tokstr(&t->x.t, t->local[slot], sizeof t->local[slot]);
        next(&t->x);
        if (!accept(&t->x, "=") || t->x.t.k != T_ID) { unparsed(t); return; }
        tokstr(&t->x.t, name, sizeof name);
        next(&t->x);
        u32 hdr = t->n;
        put(t, 0), put(t, ULT_SOP_LOCAL), put(t, name_id(t->local[slot])), put(t, ULT_NO_TARGET), put(t, slot);
        t->w[hdr] = SM_SCRIPT_HDR(SOP_GAME, 4);
        t->d->op_count[ULT_SOP_LOCAL]++;
        emit_call(t, name, ult_acmd_class(name), 0, false);
        if (!accept(&t->x, ";")) unparsed(t);
        return;
    }
    if (t->x.t.k != T_ID) { unparsed(t); return; }
    tokstr(&t->x.t, name, sizeof name);
    next(&t->x);
    if (!is(&t->x, "(")) { unparsed(t); return; }
    if (!strcmp(name, "frame") || !strcmp(name, "wait") || !strcmp(name, "execute")) {
        next(&t->x);
        parse_arg(t);   // agent.lua_state_agent
        accept(&t->x, ",");
        Arg a = parse_arg(t);
        f32 v = 0;
        if ((a.hi >> 24) == ULT_ARG_FLOAT) memcpy(&v, &a.lo, 4);
        else if ((a.hi >> 24) == ULT_ARG_INT) v = (f32)(s32)a.lo;
        else t->d->unparsed++;
        if (!accept(&t->x, ")") || !accept(&t->x, ";")) { unparsed(t); return; }
        if (name[0] == 'f') put(t, SM_SCRIPT_HDR(SOP_WAIT_ABS, 1)), put(t, fbits(v - 1.0F));
        else if (name[0] == 'e') put(t, SM_SCRIPT_HDR(SOP_EXEC_AT, 1)), put(t, fbits(v - 1.0F)), t->d->executes++;
        else put(t, SM_SCRIPT_HDR(SOP_WAIT_REL, 1)), put(t, fbits(v));
        return;
    }
    if (!strcmp(name, "wait_loop_clear") || !strcmp(name, "wait_loop_sync_mot") || !strcmp(name, "macros::wait_loop_clear") ||
        !strcmp(name, "macros::wait_loop_sync_mot")) {
        next(&t->x);
        while (!accept(&t->x, ")") && t->x.t.k != T_END) next(&t->x);
        accept(&t->x, ";");
        put(t, SM_SCRIPT_HDR(SOP_WAIT_LOOP, 1)), put(t, 2u);   // (a0 bit 1: the wait is for a wrap the motion update reports, not the first frame of a motion; claim ult.acmd.wait-loop)
        return;
    }
    emit_call(t, name, ult_acmd_class(name), 0, false);
    if (!accept(&t->x, ";")) unparsed(t);
}

static void block(Tx *t)
{
    while (t->x.t.k != T_END && !t->bad) {
        if (accept(&t->x, "}")) return;
        statement(t);
    }
    t->d->unbalanced++;
}

static int category(const char *fn)
{
    if (!strncmp(fn, "game_", 5)) return ULT_CAT_GAME;
    if (!strncmp(fn, "effect_", 7)) return ULT_CAT_EFFECT;
    if (!strncmp(fn, "sound_", 6)) return ULT_CAT_SOUND;
    if (!strncmp(fn, "expression_", 11)) return ULT_CAT_EXPRESSION;
    return -1;
}

bool ult_acmd_translate(const char *text, const UltConsts *consts, UltAcmdFile *out, UltAcmdDiag *diag)
{
    UltAcmdDiag scratch;
    if (!diag) diag = &scratch;
    memset(out, 0, sizeof *out);
    u32 cap = 0;
    Lx x = { text, { T_END, text, 0 } };
    next(&x);
    while (x.t.k != T_END) {
        if (!is(&x, "fn")) { next(&x); continue; }
        next(&x);
        char fname[96];
        tokstr(&x.t, fname, sizeof fname);
        next(&x);
        while (x.t.k != T_END && !is(&x, "{")) next(&x);   // (agent: &mut L2CAgentBase)
        if (!accept(&x, "{")) break;
        Tx t = { .x = x, .consts = consts, .d = diag };
        block(&t);
        put(&t, SM_SCRIPT_HDR(SOP_END, 0));
        x = t.x;
        if (t.bad) diag->unbalanced++;
        diag->functions++;
        if (out->n == cap) out->s = realloc(out->s, sizeof *out->s * (cap = cap ? cap * 2 : 8));
        UltAcmdScript *s = &out->s[out->n++];
        memset(s, 0, sizeof *s);
        snprintf(s->name, sizeof s->name, "%s", fname);
        s->category = category(fname);
        s->script = calloc(1, sizeof *s->script);
        s->script->name = s->name;
        s->script->nwords = t.n;
        s->script->words = t.w;
    }
    // Script names point into the array: fix them after the last realloc.
    for (u32 i = 0; i < out->n; i++) out->s[i].script->name = out->s[i].name;
    return out->n > 0;
}

void ult_acmd_file_free(UltAcmdFile *f)
{
    for (u32 i = 0; i < f->n; i++) {
        free((void *)f->s[i].script->words);
        free(f->s[i].script);
    }
    free(f->s);
    memset(f, 0, sizeof *f);
}

const UltAcmdScript *ult_acmd_find(const UltAcmdFile *f, const char *name)
{
    for (u32 i = 0; i < f->n; i++)
        if (!strcmp(f->s[i].name, name)) return &f->s[i];
    return NULL;
}

const UltAcmdScript *ult_acmd_find_agent(const UltAcmdFile *f, const char *agent, const char *name)
{
    for (u32 i = 0; i < f->n; i++)
        if (!strcmp(f->s[i].name, name) && (!agent || !strcmp(f->s[i].agent, agent))) return &f->s[i];
    return NULL;
}

// --- the extracted form (tools/ultimate_acmd_extract.py) ------------------------------------------

typedef struct XOp {
    const char *kind;   // points into the owned line copy
    const char *rest;   // the arguments' text
} XOp;

typedef struct XScript {
    char name[96], agent[48];
    u32 first, n;       // ops[first .. first+n)
    int category;       // the header's category (ULT_CAT_*, -1 unknown): unlabeled names don't carry it
} XScript;

typedef struct XFile {
    XOp *op;
    u32 nop, capop;
    XScript *s;
    u32 ns, caps;
    char *buf;          // the text, split into lines in place
} XFile;

// Next space-separated token at depth 0 (a parenthesised group is one token). Returns its length.
static size_t xtok(const char **p, char *out, size_t n)
{
    const char *s = *p;
    while (*s == ' ') s++;
    const char *b = s;
    int depth = 0;
    while (*s && (depth || *s != ' ')) {
        if (*s == '(') depth++;
        else if (*s == ')') depth--;
        s++;
    }
    size_t len = (size_t)(s - b);
    snprintf(out, n, "%.*s", (int)len, b);
    *p = s;
    return len;
}

static bool xparse(char *text, XFile *x)
{
    memset(x, 0, sizeof *x);
    x->buf = text;
    XScript *cur = NULL;
    for (char *line = text; line && *line;) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        char *s = line;
        while (*s == ' ') s++;
        if (!strncmp(s, "script ", 7)) {
            if (x->ns == x->caps) x->s = realloc(x->s, sizeof *x->s * (x->caps = x->caps ? x->caps * 2 : 256));
            cur = &x->s[x->ns++];
            memset(cur, 0, sizeof *cur);
            char cat[32];
            unsigned long long h;
            if (sscanf(s, "script %31s %95s %llx %47s", cat, cur->name, &h, cur->agent) != 4) x->ns--, cur = NULL;
            else {
                cur->first = x->nop;
                char pre[40];
                snprintf(pre, sizeof pre, "%s_", cat);
                cur->category = category(pre);
            }
        } else if (!strcmp(s, "end")) {
            cur = NULL;
        } else if (cur && isdigit((unsigned char)*s)) {
            while (isdigit((unsigned char)*s)) s++;
            while (*s == ' ') s++;
            char *k = s;
            while (*s && *s != ' ') s++;
            if (*s) *s++ = 0;
            if (x->nop == x->capop) x->op = realloc(x->op, sizeof *x->op * (x->capop = x->capop ? x->capop * 2 : 4096));
            x->op[x->nop++] = (XOp){ k, s };
            cur->n++;
        }
        line = nl ? nl + 1 : NULL;
    }
    return x->ns > 0;
}

// A condition, normalised to "result K [negated] [op rhs]" (the form an IF op carries).
typedef struct XCond { int ref; bool neg; int cmp; char rhs[64]; bool ok; } XCond;

static int xref(const char *t)
{
    int k;
    return sscanf(t, "(r %d)", &k) == 1 ? k : -1;
}

static int cmp_code(const char *op)
{
    static const char *const k[] = { "", "==", "!=", "<", "<=", ">", ">=" };
    for (int i = 1; i < 7; i++)
        if (!strcmp(op, k[i])) return i;
    return 0;
}

static int cmp_not(int c) { static const int k[] = { 0, ULT_CMP_NE, ULT_CMP_EQ, ULT_CMP_GE, ULT_CMP_GT, ULT_CMP_LE, ULT_CMP_LT }; return k[c]; }
static int cmp_swap(int c) { static const int k[] = { 0, ULT_CMP_EQ, ULT_CMP_NE, ULT_CMP_GT, ULT_CMP_GE, ULT_CMP_LT, ULT_CMP_LE }; return k[c]; }

// Parse t (negated if neg) into c. Forms: (r K), (not X), (cmp OP A B) with one side (r K).
static void xcond(const char *t, bool neg, XCond *c)
{
    char a[256], b[256], op[8];
    if (!strncmp(t, "(not ", 5)) {
        snprintf(a, sizeof a, "%s", t + 5);
        a[strlen(a) - 1] = 0;
        xcond(a, !neg, c);
        return;
    }
    int k = xref(t);
    if (k >= 0) { c->ref = k, c->neg = neg, c->cmp = 0, c->ok = true; return; }
    if (!strcmp(t, "(excute)")) { c->ref = -2, c->neg = neg, c->cmp = 0, c->ok = true; return; }   // is_excute, asked here
    if (!strncmp(t, "(cmp ", 5)) {
        char inner[512];
        snprintf(inner, sizeof inner, "%s", t + 5);
        size_t len = strlen(inner);
        if (len && inner[len - 1] == ')') inner[len - 1] = 0;
        const char *p = inner;
        xtok(&p, op, sizeof op);
        xtok(&p, a, sizeof a);
        xtok(&p, b, sizeof b);
        int cc = cmp_code(op);
        if (!cc) return;
        if (xref(a) < 0) {   // put the result on the left
            char tmp[256];
            memcpy(tmp, a, sizeof tmp), memcpy(a, b, sizeof a), memcpy(b, tmp, sizeof b);
            cc = cmp_swap(cc);
        }
        k = xref(a);
        if (k < 0) return;
        // (x == false) is !x, the dump's `if !X(...)`
        if ((cc == ULT_CMP_EQ || cc == ULT_CMP_NE) && (!strcmp(b, "b:0") || !strcmp(b, "b:1"))) {
            bool isnot = (cc == ULT_CMP_EQ) == !strcmp(b, "b:0");
            c->ref = k, c->neg = neg != isnot, c->cmp = 0, c->ok = true;
            return;
        }
        c->ref = k, c->neg = false, c->cmp = neg ? cmp_not(cc) : cc, c->ok = true;
        snprintf(c->rhs, sizeof c->rhs, "%s", b);
    }
}

typedef struct XTx {
    Tx t;                 // the dump translator's emitter state (words, consts, diag)
    const XFile *x;       // the file of the script being emitted
    const XFile *common;  // lua2cpp_common's scripts to inline `common NAME` from (NULL: keep the op)
    int depth;
} XTx;

static Arg xarg(XTx *xt, const char *tok, const int *slot)
{
    Tx *t = &xt->t;
    if (!strncmp(tok, "i:", 2)) {
        long long v = strtoll(tok + 2, NULL, 10);
        if (v >= INT32_MIN && v <= (long long)UINT32_MAX) return ARG(ULT_ARG_INT, 0, (u32)v);
        t->d->expr_args++;   // a 64-bit integer: kept by its text
        return ARG(ULT_ARG_EXPR, 0, ult_crc32(tok, strlen(tok)));
    }
    if (!strncmp(tok, "f:", 2)) return ARG(ULT_ARG_FLOAT, 0, fbits((f32)strtod(tok + 2, NULL)));
    if (!strncmp(tok, "b:", 2)) return ARG(ULT_ARG_BOOL, 0, tok[2] == '1');
    if (!strncmp(tok, "h:", 2)) {
        u64 h = strtoull(tok + 2, NULL, 16);
        return ARG(ULT_ARG_HASH40, (u32)(h >> 32), (u32)h);
    }
    if (!strncmp(tok, "c:", 2)) {
        s64 v;
        if (ult_consts_get(t->consts, tok + 2, &v)) return ARG(ULT_ARG_CONST, (u32)((u64)v >> 32), (u32)v);
        t->d->const_unresolved++;
        return ARG(ULT_ARG_CONSTNAME, 0, name_id(tok + 2));
    }
    if (!strcmp(tok, "nil")) return ARG(ULT_ARG_NONE, 0, 0);
    if (!strcmp(tok, "self") || !strcmp(tok, "lua") || !strcmp(tok, "boma")) return ARG(ULT_ARG_SELF, 0, 0);
    int k = xref(tok);
    if (k >= 0 && slot && slot[k] >= 0) return ARG(ULT_ARG_LOCAL, 0, (u32)slot[k]);
    if (!strncmp(tok, "(vec ", 5)) {   // the floats' bits, as the dump side encodes Vector3f{...}
        u32 bits[4], nb = 0;
        for (const char *q = tok + 5; nb < 4 && (q = strstr(q, "f:")); q += 2) bits[nb++] = fbits((f32)strtod(q + 2, NULL));
        u32 cr = ult_crc32(bits, nb * 4);
        vec_note(cr, bits, nb);
        return ARG(ULT_ARG_EXPR, 0, cr);
    }
    char mulf[64];
    int mk;
    if (sscanf(tok, "(cmp * f:%63s (r %d))", mulf, &mk) == 2 || sscanf(tok, "(cmp * (r %d) f:%63[^)])", &mk, mulf) == 2) {
        u32 b[2] = { 0x6D756C00u, fbits((f32)strtod(mulf, NULL)) };   // a local times a constant
        return ARG(ULT_ARG_EXPR, 0, ult_crc32(b, sizeof b));
    }
    char g[128];
    if (sscanf(tok, "(g %100[A-Za-z0-9_])", g) == 1) {   // a singleton: the dump's singletons::X()
        char e[160];
        snprintf(e, sizeof e, "singletons::%s()", g);
        return ARG(ULT_ARG_EXPR, 0, ult_crc32(e, strlen(e)));
    }
    t->d->expr_args++;
    return ARG(ULT_ARG_EXPR, 0, ult_crc32(tok, strlen(tok)));
}

static void xargs(XTx *xt, const char *p, const int *slot)
{
    char tok[512];
    while (xtok(&p, tok, sizeof tok)) {
        Arg a = xarg(xt, tok, slot);
        put(&xt->t, a.hi);
        put(&xt->t, a.lo);
    }
}

// SOP_GAME op for `call NAME ARGS`; returns the header's index.
static u32 xcall(XTx *xt, const char *rest, u32 cls_override, u32 flags, const int *slot, u32 *target_word)
{
    Tx *t = &xt->t;
    char name[128];
    const char *p = rest;
    xtok(&p, name, sizeof name);
    // sv_animcmd::ATK_SET_SHIELD_SETOFF_MUL_arg3 and friends: fixed-arity variants of one command.
    // The arity is in the op's argument count, so the name drops the suffix (the dump's name).
    char *sfx = strstr(name, "_arg");
    if (sfx && isdigit((unsigned char)sfx[4]) && strspn(sfx + 4, "0123456789") == strlen(sfx + 4)) *sfx = 0;
    u32 cls = cls_override != ULT_SOP_COUNT ? cls_override : ult_acmd_class(name);
    u32 hdr = t->n;
    put(t, 0), put(t, cls), put(t, name_id(name));
    if (target_word) *target_word = t->n;
    put(t, ULT_NO_TARGET), put(t, flags);
    xargs(xt, p, slot);
    t->w[hdr] = SM_SCRIPT_HDR(SOP_GAME, t->n - hdr - 1);
    t->d->calls++;
    if (cls < ULT_SOP_COUNT) t->d->op_count[cls]++;
    return hdr;
}

typedef struct XFix { u32 word; u32 op; bool brk; } XFix;

static const XScript *xfind(const XFile *x, const char *agent, const char *name)
{
    for (u32 i = 0; i < x->ns; i++)
        if (!strcmp(x->s[i].name, name) && !strcmp(x->s[i].agent, agent)) return &x->s[i];
    return NULL;
}

static void xscript(XTx *xt, const XScript *sc)
{
    Tx *t = &xt->t;
    const XOp *op = &xt->x->op[sc->first];
    u32 n = sc->n;
    int *slot = malloc(sizeof *slot * (n + 1));
    int *uses = calloc(n + 1, sizeof *uses);
    bool *fused = calloc(n + 1, sizeof *fused);   // jmp_if folded into the call before it
    u32 *word = calloc(n + 1, sizeof *word);
    int *loop_end = malloc(sizeof *loop_end * (n + 1));   // for a loop op: its endloop
    int *loop_of = malloc(sizeof *loop_of * (n + 1));     // innermost enclosing loop op, -1
    XFix *fix = NULL;
    u32 nfix = 0, capfix = 0;
    char tok[512];
    // Pass 1: result uses, loop nesting, which conditions fold into their call.
    int stack[64], sp = 0;
    for (u32 k = 0; k < n; k++) {
        slot[k] = -1, loop_end[k] = -1;
        loop_of[k] = sp ? stack[sp - 1] : -1;
        if (!strcmp(op[k].kind, "loop") && sp < 64) stack[sp++] = (int)k;
        if (!strcmp(op[k].kind, "endloop") && sp) loop_end[stack[--sp]] = (int)k;
        for (const char *p = op[k].rest; (p = strstr(p, "(r ")); p += 3) {
            int r = atoi(p + 3);
            if (r >= 0 && (u32)r < n) uses[r]++;
        }
    }
    for (u32 k = 1; k < n; k++) {
        if (strcmp(op[k].kind, "jmp_if") || strcmp(op[k - 1].kind, "call")) continue;
        const char *p = op[k].rest;
        xtok(&p, tok, sizeof tok);
        XCond c = { 0 };
        xcond(tok, true, &c);
        if (c.ok && c.ref == (int)k - 1 && uses[k - 1] == 1 && xref(c.rhs) < 0) fused[k] = true;
    }
    // Locals: in order, like the dump's lets, while slots last; past SM_SCRIPT_LOCALS a slot whose
    // value is dead is reused. A value is live to its last use, or to the end of a loop the use
    // is in and the definition isn't (the next pass reads it again).
    int *last = malloc(sizeof *last * (n + 1));
    for (u32 k = 0; k < n; k++) last[k] = -1;
    for (u32 j = 0; j < n; j++)
        for (const char *p = op[j].rest; (p = strstr(p, "(r ")); p += 3) {
            int r = atoi(p + 3);
            if (r < 0 || (u32)r >= n) continue;
            int end = (int)j;
            for (int l = loop_of[j]; l >= 0 && !(l < r && r < loop_end[l]); l = loop_of[l])
                if (loop_end[l] > end) end = loop_end[l];
            if (end > last[r]) last[r] = end;
        }
    u32 base = t->nlocal, used = 0;
    int live_to[SM_SCRIPT_LOCALS];
    for (u32 k = 0; k < n; k++) {
        if (uses[k] <= (k + 1 < n && fused[k + 1] ? 1 : 0)) continue;
        int s = -1;
        if (base + used < SM_SCRIPT_LOCALS) {
            s = (int)(base + used++);
        } else {
            for (u32 q = base; q < SM_SCRIPT_LOCALS && s < 0; q++)
                if (live_to[q] < (int)k) s = (int)q;
            if (s < 0) s = SM_SCRIPT_LOCALS - 1, t->d->locals_over++;
        }
        live_to[s] = last[k];
        slot[k] = s;
    }
    t->nlocal = base + used;
    if (t->nlocal > t->d->max_locals) t->d->max_locals = t->nlocal;
    free(last);
    // Pass 2: emit.
    for (u32 k = 0; k < n; k++) {
        word[k] = t->n;
        const char *kind = op[k].kind, *p = op[k].rest;
        t->d->statements++;
        if (!strcmp(kind, "frame") || !strcmp(kind, "wait")) {
            xtok(&p, tok, sizeof tok);
            if (strncmp(tok, "f:", 2)) { t->d->unknown_ops++; continue; }
            f32 v = (f32)strtod(tok + 2, NULL);
            // Ike's Aether dive (game_specialhi3, 0x0f75acc9c6): its frame(2) ATTACK pair shows from the motion's frame 2, one record after the script clock (N-1) says. It does not follow the tick
            // (the up special alone pressed at 340, 343, 346 and 760, and the sequence at 760, all show the first boxes through frame 1) but this motion; no general rule found (claim ult.acmd.ike-hi3-late)
            bool late = kind[0] == 'f' && v == 2.0F && !strcmp(sc->agent, "ike") && (!strcmp(sc->name, "game_specialhi3") || !strcmp(sc->name, "0x0f75acc9c6"));
            // R.O.B.'s Arm Rotor (game_specialsattack ground 0x0d8905e8d0 / air 0x10fd163589): the second box (frame 2), the size change (frame 10) and the reflector's end (frame 24) all show one record after
            // the clock (N-1) says, on the ground and in the air (sp_robot_spin_hit 349 / 357 / 371, sp_robot_art 494 / 502 / 516; claim ult.acmd.robot-armspin-late)
            if (kind[0] == 'f' && !strcmp(sc->agent, "robot") && (!strcmp(sc->name, "0x0d8905e8d0") || !strcmp(sc->name, "0x10fd163589") || !strcmp(sc->name, "game_specialsattack") || !strcmp(sc->name, "game_specialairsattack"))) late = true;
            // The rapid jab's loop (game_attack100: loop { frame(2) sub; frame(4) sub; .. frame(10) sub; wait_loop_clear }) makes its boxes at the motion's frame N, not N-1: Fox's first at 413 where the
            // motion shows 2.0 (the clock-N-1 rule has them at 412) and every later one 4, 6, 8, 10 and again in the next cycle, hits_jab_rapid 413 .. 469 (claim ult.acmd.attack100-late)
            if (kind[0] == 'f' && (!strcmp(sc->name, "game_attack100") || !strcmp(sc->name, "0x0e62a10381"))) late = true;
            // Kazuya's ATTACK_STEP_2 / 2F / 2L / 2S (game_attackstep2*) and ATTACK_STAND_1 (the run-brake tilt, sp_demon_ftilt 352): every frame() comes one record after the clock (N-1) says, as the catch holders' scripts (the command transition enters the status after
            // the motion update): the 0.7 rate of frame(1) leaves the first step at 1.0, the 0.5 of frame(7) shows at 8.14 not 8.71 (sp_demon_cmd_a 387 .. 393; claim ult.demon.step-late)
            if (kind[0] == 'f' && !strcmp(sc->agent, "demon") && (!strncmp(sc->name, "game_attackstep2", 16) || !strcmp(sc->name, "game_attackstand1") || !strcmp(sc->name, "0x111b1e1de0") || !strcmp(sc->name, "0x1041928880") || !strcmp(sc->name, "0x119b2a3a48") ||
                                                                  !strcmp(sc->name, "0x117bffd356") || !strcmp(sc->name, "0x11f6f7dea3") ||
                                                                  !strcmp(sc->name, "0x14f3edfaf8") || !strcmp(sc->name, "0x19ca5f67b6") || !strcmp(sc->name, "0x1a5ac0ea0c") || !strcmp(sc->name, "0x1a247196b1") ||!strcmp(sc->name, "0x1acf2d048c") || !strcmp(sc->name, "0x1b9cc941dd") || !strcmp(sc->name, "0x1be2783d60") ||!strcmp(sc->name, "0x15b52c48bb") || !strcmp(sc->name, "0x140e60dcfc") ||!strcmp(sc->name, "game_attackstep") || !strcmp(sc->name, "0x0f999890bf") || !strcmp(sc->name, "game_catchcommand") || !strcmp(sc->name, "0x11d1771326")))   // (52g: ATTACK_STEP 491 and CATCH_COMMAND 513, entered by the command transition too)
                late = true;
            // Steve's glide (pickel special_hi_gliding, 0x11dbc3d05a: the firework's boxes at frames 15 / 25 / 31): the status starts the motion in its main, and every frame() comes one record after
            // the clock (N-1) says: the box shows at 418 (the motion's frame 15), not 417; the damage change and the clear likewise (sp_pickel_steve_elytra 417 .. 433; claim ult.pickel.glide-script-late)
            if (kind[0] == 'f' && !strcmp(sc->agent, "pickel") && !strcmp(sc->name, "0x11dbc3d05a")) late = true;
            // Wario's bite (game_specialnbite / game_specialairnbite, 0x1171209d6d / 0x1474f38f91): loop { frame(21) ATTACK; wait(4) clear_all; wait_loop }: the box shows at the motion's frame 20 on the
            // first pass and 21 after each wrap (sp_wario_w55c_chomp_air 371 / 417 / 462, sp_wario_pt_chomp_heal 381 / 400 / 444; claim ult.wario.bite-rate)
            bool late_after_wrap = kind[0] == 'f' && !strcmp(sc->agent, "wario") && (!strcmp(sc->name, "game_specialnbite") || !strcmp(sc->name, "0x1171209d6d") || !strcmp(sc->name, "game_specialairnbite") || !strcmp(sc->name, "0x1474f38f91"));
            if (late_after_wrap) put(t, SM_SCRIPT_HDR(SOP_WAIT_ABS, 2)), put(t, fbits(v - 1.0F)), put(t, 1u);
            else if (kind[0] == 'f') put(t, SM_SCRIPT_HDR(SOP_WAIT_ABS, 1)), put(t, fbits(late ? v : v - 1.0F));
            else put(t, SM_SCRIPT_HDR(SOP_WAIT_REL, 1)), put(t, fbits(v));
        } else if (!strcmp(kind, "call")) {
            char name[128];
            const char *q = p;
            xtok(&q, name, sizeof name);
            // (plain wait_loop too: Wario's bite, game_specialnbite / game_specialairnbite: loop { frame(21) ATTACK; wait(4) clear_all; wait_loop; frame_clear }, one box a cycle of the
            // looping motion; without the wait the loop came round at once and remade the box every tick, sp_wario_pt_chomp_heal; claim ult.wario.bite-rate)
            if (!strcmp(name, "wait_loop_clear") || !strcmp(name, "wait_loop_sync_mot") || !strcmp(name, "wait_loop")) {
                put(t, SM_SCRIPT_HDR(SOP_WAIT_LOOP, 1)), put(t, 2u);   // (a0 bit 1: the wait is for a wrap the motion update reports, not the first frame of a motion; claim ult.acmd.wait-loop)
                continue;
            }
            // frame_clear (only Wario's bite, after its wait_loop): the script clock counts from the motion's frame at the wrap, the overshoot past the loop's end left out (the press's rate of 4
            // wraps 38 -> 3 and the next box shows at 24, 36 -> 1 and at 22: sp_wario_pt_chomp_heal 381 / 400; claim ult.wario.bite-rate)
            if (!strcmp(name, "frame_clear")) {
                put(t, SM_SCRIPT_HDR(SOP_CLOCK_CLEAR, 0));
                continue;
            }
            if (!strcmp(name, "execute") && !uses[k]) {
                // execute(N): the core's execute flag, on at frame N (frame(N)'s N - 1, claim ult.acmd.execute)
                char a1[64] = "", a2[64] = "";
                xtok(&q, a1, sizeof a1);
                xtok(&q, a2, sizeof a2);
                if (!strcmp(a1, "self") && !strncmp(a2, "f:", 2)) {
                    put(t, SM_SCRIPT_HDR(SOP_EXEC_AT, 1)), put(t, fbits((f32)strtod(a2 + 2, NULL) - 1.0F));
                    t->d->executes++;
                    continue;
                }
            }
            if (k + 1 < n && fused[k + 1]) {
                // `if CALL(...) [op rhs] {`: the call is the IF (EXCUTE for is_excute)
                q = op[k + 1].rest;
                xtok(&q, tok, sizeof tok);
                XCond c = { 0 };
                xcond(tok, true, &c);
                u32 tw, hdr = t->n;
                if (!strcmp(name, "macros::is_excute") && !c.cmp) {
                    tw = emit_if_exec(t, c.neg);   // the core's execute-flag branch
                    t->d->calls++;
                } else {
                    hdr = xcall(xt, p, ULT_SOP_IF, (c.neg ? 1u : 0u) | (u32)c.cmp << 8, slot, &tw);
                }
                if (c.cmp) {
                    Arg a = xarg(xt, c.rhs, slot);
                    put(t, a.hi), put(t, a.lo);
                    t->w[hdr] = SM_SCRIPT_HDR(SOP_GAME, t->n - hdr - 1);
                }
                xtok(&q, tok, sizeof tok);
                u32 target = (u32)atoi(tok);
                int lp = loop_of[k + 1];
                if (lp >= 0 && (target <= (u32)lp || (loop_end[lp] >= 0 && target > (u32)loop_end[lp]))) {
                    // out of the loop: the false way goes through a LOOP_BREAK
                    put(t, SM_SCRIPT_HDR(SOP_GOTO, 1));
                    u32 skip = t->n;
                    put(t, 0);
                    t->w[tw] = t->n;
                    put(t, SM_SCRIPT_HDR(SOP_LOOP_BREAK, 1));
                    tw = t->n;
                    put(t, ULT_NO_TARGET);
                    t->w[skip] = t->n;
                    t->d->loop_exits++;
                }
                if (capfix == nfix) fix = realloc(fix, sizeof *fix * (capfix = capfix ? capfix * 2 : 64));
                fix[nfix++] = (XFix){ tw, target, false };
                t->d->fused_conds++;
                word[k + 1] = hdr;
                k++;
                continue;
            }
            if (!strcmp(name, "macros::is_excute") && !uses[k]) continue;   // asked, answer unused (a later join asks again)
            if (slot[k] >= 0) {
                u32 h = t->n;
                snprintf(tok, sizeof tok, "r%u", k);
                put(t, 0), put(t, ULT_SOP_LOCAL), put(t, name_id(tok)), put(t, ULT_NO_TARGET), put(t, (u32)slot[k]);
                t->w[h] = SM_SCRIPT_HDR(SOP_GAME, 4);
                t->d->op_count[ULT_SOP_LOCAL]++;
            }
            xcall(xt, p, ULT_SOP_COUNT, 0, slot, NULL);
        } else if (!strcmp(kind, "jmp_if") || !strcmp(kind, "goto")) {
            char ctext[512] = "";
            if (kind[0] == 'j') xtok(&p, ctext, sizeof ctext);
            xtok(&p, tok, sizeof tok);
            u32 target = (u32)atoi(tok);
            // Out of the enclosing loop: pop it (LOOP_BREAK) on the way.
            int lp = loop_of[k];
            bool out = lp >= 0 && (target <= (u32)lp || (loop_end[lp] >= 0 && target > (u32)loop_end[lp]));
            u32 tw;
            if (kind[0] == 'g') {
                put(t, SM_SCRIPT_HDR(out ? SOP_LOOP_BREAK : SOP_GOTO, 1));
                tw = t->n;
                put(t, ULT_NO_TARGET);
            } else {
                XCond c = { 0 };
                xcond(ctext, true, &c);
                if (c.ok && c.ref == -2 && !out) {
                    // is_excute asked where two paths that asked it join: ask again (no side effect)
                    tw = emit_if_exec(t, c.neg);
                    t->d->fused_conds++;
                    if (capfix == nfix) fix = realloc(fix, sizeof *fix * (capfix = capfix ? capfix * 2 : 64));
                    fix[nfix++] = (XFix){ tw, target, false };
                    continue;
                }
                if (!c.ok || c.ref < 0 || slot[c.ref] < 0) { t->d->unknown_ops++; continue; }
                // IF on the local: when the condition doesn't hold (the jump's does), go on at
                // target -- or, out of a loop, at a LOOP_BREAK placed after this op. A test
                // against a constant is the core's SOP_IF_LOCAL; anything else stays a game IF.
                Arg rhs = c.cmp ? xarg(xt, c.rhs, slot) : (Arg){ 0, 0 };
                u32 test, kk;
                if (local_test_of(rhs, c.cmp != 0, c.cmp, c.neg, &test, &kk)) {
                    tw = emit_if_local(t, (u32)slot[c.ref], test, kk);
                } else {
                    u32 hdr = t->n;
                    put(t, 0), put(t, ULT_SOP_IF), put(t, name_id("local"));
                    tw = t->n;
                    put(t, ULT_NO_TARGET), put(t, (c.neg ? 1u : 0u) | (u32)c.cmp << 8);
                    put(t, ULT_ARG_LOCAL << 24), put(t, (u32)slot[c.ref]);
                    if (c.cmp) put(t, rhs.hi), put(t, rhs.lo);
                    t->w[hdr] = SM_SCRIPT_HDR(SOP_GAME, t->n - hdr - 1);
                    t->d->local_conds++, t->d->local_conds_game++;
                }
                if (out) {
                    // IF (then: stay) -> GOTO past; else -> LOOP_BREAK target
                    put(t, SM_SCRIPT_HDR(SOP_GOTO, 1));
                    u32 skip = t->n;
                    put(t, 0);
                    t->w[tw] = t->n;
                    put(t, SM_SCRIPT_HDR(SOP_LOOP_BREAK, 1));
                    tw = t->n;
                    put(t, ULT_NO_TARGET);
                    t->w[skip] = t->n;
                }
            }
            if (out) t->d->loop_exits++;
            if (capfix == nfix) fix = realloc(fix, sizeof *fix * (capfix = capfix ? capfix * 2 : 64));
            fix[nfix++] = (XFix){ tw, target, false };
        } else if (!strcmp(kind, "loop")) {
            xtok(&p, tok, sizeof tok);
            put(t, SM_SCRIPT_HDR(SOP_LOOP_BEGIN, 1)), put(t, (u32)atoi(tok));
        } else if (!strcmp(kind, "endloop")) {
            put(t, SM_SCRIPT_HDR(SOP_LOOP_END, 0));
        } else if (!strcmp(kind, "break")) {
            put(t, SM_SCRIPT_HDR(SOP_LOOP_BREAK, 1));
            if (capfix == nfix) fix = realloc(fix, sizeof *fix * (capfix = capfix ? capfix * 2 : 64));
            fix[nfix++] = (XFix){ t->n, k + 1, false };
            put(t, ULT_NO_TARGET);
            t->d->loop_exits++;
        } else if (!strcmp(kind, "common")) {
            xtok(&p, tok, sizeof tok);
            const XScript *callee = xt->common ? xfind(xt->common, "common", tok) : NULL;
            if (callee && xt->depth < 4) {
                // a lua2cpp_common script run on this agent: inline it
                const XFile *saved_x = xt->x;
                u32 saved = t->nlocal;
                xt->x = xt->common, xt->depth++;
                xscript(xt, callee);
                xt->x = saved_x, xt->depth--;
                t->nlocal = saved;
                t->d->common_inlined++;
                continue;
            }
            u32 h = t->n;
            put(t, 0), put(t, ULT_SOP_COMMON), put(t, name_id(tok)), put(t, ULT_NO_TARGET), put(t, 0);
            t->w[h] = SM_SCRIPT_HDR(SOP_GAME, 4);
            t->d->common_calls++;
            t->d->op_count[ULT_SOP_COMMON]++;
        } else if (!strcmp(kind, "callscript")) {
            xtok(&p, tok, sizeof tok);
            const XScript *callee = xfind(xt->x, sc->agent, tok);
            if (!callee || xt->depth >= 4) { t->d->unknown_ops++; continue; }
            xt->depth++;
            u32 saved = t->nlocal;
            xscript(xt, callee);
            t->nlocal = saved;
            xt->depth--;
            t->d->inlined++;
        } else {
            t->d->unknown_ops++;
            if (!t->d->first_unparsed[0]) snprintf(t->d->first_unparsed, sizeof t->d->first_unparsed, "%s", kind);
        }
    }
    word[n] = t->n;
    for (u32 i = 0; i < nfix; i++) t->w[fix[i].word] = fix[i].op <= n ? word[fix[i].op] : word[n];
    free(fix), free(slot), free(uses), free(fused), free(word), free(loop_end), free(loop_of);
}

bool ult_acmd_translate_ext(const char *text, const char *common_text, const UltConsts *consts, UltAcmdFile *out,
                            UltAcmdDiag *diag)
{
    UltAcmdDiag scratch;
    if (!diag) diag = &scratch;
    memset(out, 0, sizeof *out);
    XFile x, cx;
    char *copy = strdup(text), *ccopy = common_text ? strdup(common_text) : NULL;
    if (!xparse(copy, &x)) { free(copy), free(ccopy); return false; }
    bool have_common = ccopy && xparse(ccopy, &cx);
    out->s = calloc(x.ns, sizeof *out->s);
    for (u32 i = 0; i < x.ns; i++) {
        XTx xt = { .t = { .consts = consts, .d = diag }, .x = &x, .common = have_common ? &cx : NULL };
        xscript(&xt, &x.s[i]);
        put(&xt.t, SM_SCRIPT_HDR(SOP_END, 0));
        diag->functions++;
        UltAcmdScript *s = &out->s[out->n++];
        snprintf(s->name, sizeof s->name, "%s", x.s[i].name);
        snprintf(s->agent, sizeof s->agent, "%s", x.s[i].agent);
        s->category = category(s->name);
        if (s->category < 0) s->category = x.s[i].category;
        s->script = calloc(1, sizeof *s->script);
        s->script->name = s->name;
        s->script->nwords = xt.t.n;
        s->script->words = xt.t.w;
    }
    free(x.op), free(x.s), free(copy);
    if (have_common) free(cx.op), free(cx.s);
    free(ccopy);
    return out->n > 0;
}

// --- dump -----------------------------------------------------------------------------------------

static void dump_arg(FILE *o, u32 hi, u32 lo, const UltLabels *names)
{
    char b[32];
    f32 f;
    switch (hi >> 24) {
    case ULT_ARG_NONE: fputs("None", o); break;
    case ULT_ARG_INT: fprintf(o, "%d", (s32)lo); break;
    case ULT_ARG_FLOAT: memcpy(&f, &lo, 4); fprintf(o, "%g", f); break;
    case ULT_ARG_BOOL: fputs(lo ? "true" : "false", o); break;
    case ULT_ARG_HASH40: fprintf(o, "h40:0x%02x%08x", hi & 0xFF, lo); break;
    case ULT_ARG_CONST: fprintf(o, "0x%x", lo); break;
    case ULT_ARG_CONSTNAME: fprintf(o, "*%s", ult_label_or_hex(names, lo, b, sizeof b)); break;
    case ULT_ARG_SELF: fputs("self", o); break;
    case ULT_ARG_LOCAL: fprintf(o, "local%u", lo); break;
    default: fprintf(o, "expr:%08x", lo); break;
    }
}

void ult_acmd_dump(FILE *o, const Script *s, const UltLabels *names)
{
    static const char *const core[SOP_COUNT] = { "END", "WAIT_REL", "WAIT_ABS", "WAIT_LOOP", "LOOP_BEGIN", "LOOP_END",
                                                 "CALL", "RETURN", "GOTO", "SET_FLAG", "GAME", "YIELD", "LOOP_BREAK",
                                                 "EXEC_AT", "IF_EXEC", "IF_LOCAL", "SET_LOCAL" };
    static const char *const cmp[] = { "", "==", "!=", "<", "<=", ">", ">=" };
    char b[32];
    if (!names) names = s_names;
    for (u32 pc = 0; pc < s->nwords;) {
        u32 h = s->words[pc], op = SM_SCRIPT_OP(h), n = SM_SCRIPT_NARGS(h);
        const u32 *a = &s->words[pc + 1];
        fprintf(o, "  %4u  %-10s", pc, op < SOP_COUNT ? core[op] : "?");
        if (op == SOP_WAIT_REL || op == SOP_WAIT_ABS || op == SOP_EXEC_AT) {
            f32 v;
            memcpy(&v, a, 4);
            fprintf(o, " %g", v);
        } else if (op == SOP_IF_EXEC) {
            fprintf(o, " %s-> %u", n > 1 && (a[1] & 1) ? "(executes) " : "", a[0]);
        } else if (op == SOP_IF_LOCAL && n >= 4) {
            static const char *const lt[] = { "", "==", "!=", "<", "<=", ">", ">=" };
            f32 kf;
            memcpy(&kf, &a[3], 4);
            fprintf(o, " %slocal%u", (a[1] & SM_LTEST_NOT) ? "!(" : "", a[0]);
            if ((a[1] & 0xFF) && (a[1] & 0xFF) < 7) {
                if (a[1] & SM_LTEST_F32) fprintf(o, " %s %g", lt[a[1] & 0xFF], kf);
                else fprintf(o, " %s %d", lt[a[1] & 0xFF], (s32)a[3]);
            }
            fprintf(o, "%s else -> %u", (a[1] & SM_LTEST_NOT) ? ")" : "", a[2]);
        } else if (op == SOP_GAME && n >= 4) {
            u32 fl = a[3];
            fprintf(o, " %-10s %s%s(", ult_sop_name(a[0]), a[0] == ULT_SOP_IF && (fl & 1) ? "!" : "",
                    ult_label_or_hex(names, a[1], b, sizeof b));
            u32 k = 4, cmpop = (a[0] == ULT_SOP_IF || a[0] == ULT_SOP_EXCUTE) ? (fl >> 8) & 0xFF : 0;
            u32 nargs = (n - 4) / 2 - (cmpop ? 1 : 0);
            for (u32 i = 0; i < nargs; i++, k += 2) {
                if (i) fputs(", ", o);
                dump_arg(o, a[k], a[k + 1], names);
            }
            fputc(')', o);
            if (cmpop && cmpop < SM_ARRAY_COUNT(cmp)) {
                fprintf(o, " %s ", cmp[cmpop]);
                dump_arg(o, a[k], a[k + 1], names);
            }
            if (a[0] == ULT_SOP_LOCAL) fprintf(o, " -> local%u", fl);
            if (a[2] != ULT_NO_TARGET) fprintf(o, " else -> %u", a[2]);
        } else {
            for (u32 i = 0; i < n; i++) fprintf(o, " %u", a[i]);
        }
        fputc('\n', o);
        pc += 1 + n;
    }
}
