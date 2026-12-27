// ult_audit.c — see ult_audit.h. Tool-side bookkeeping: a fixed open-addressed table, filled only while g_ult_audit is set.
#include "ult_audit.h"

#include <stdlib.h>
#include <string.h>

#include "ult_game.h"
#include "sm_devenv.h"

bool g_ult_audit;

#define UA_CAP 16384   // keys at most (a whole roster's audit uses a few thousand per fighter run)

typedef struct UaKey {
    u8 used, cat, cls;
    u64 ctx, hash;
    char fighter[24];
    char name[96];
    char site[24];
    u64 count;
} UaKey;

static UaKey *s_tab;
static u32 s_n;
static FILE *s_log;
static char s_env_path[512];
static UltAuditFirst s_first;
static void *s_first_user;

void ult_audit_on_first(UltAuditFirst fn, void *user) { s_first = fn, s_first_user = user; }

static const char *const kCat[UA_NCAT] = { "effect", "sound", "article", "visual", "native" };
static const char *const kCls[UA_NCLS] = { "realised", "unbound", "unresolved", "unrealised", "requested", "by_design" };

const char *ult_audit_cat_name(u32 cat) { return cat < UA_NCAT ? kCat[cat] : "?"; }
const char *ult_audit_cls_name(u32 cls) { return cls < UA_NCLS ? kCls[cls] : "?"; }

void ult_audit_enable(FILE *log)
{
    if (!s_tab) s_tab = calloc(UA_CAP, sizeof *s_tab);
    if (!s_tab) return;
    s_log = log;
    g_ult_audit = true;
}

static void at_exit_dump(void)
{
    if (!s_env_path[0]) return;
    FILE *f = fopen(s_env_path, "w");
    if (!f) return;
    ult_audit_dump(f);
    fclose(f);
}

void ult_audit_from_env(void)
{
    const char *p = sm_dev_env(SM_DEV_ULT_AUDIT);
    if (!p || !*p || g_ult_audit) return;
    snprintf(s_env_path, sizeof s_env_path, "%s", p);
    ult_audit_enable(NULL);
    atexit(at_exit_dump);
}

static u32 fnv(const void *p, size_t n, u32 h)
{
    const u8 *b = p;
    for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
    return h;
}

void ult_audit_note(u32 cat, u32 cls, const char *fighter, u64 ctx, const char *name, u64 hash, const char *site)
{
    if (!g_ult_audit || !s_tab) return;
    fighter = fighter ? fighter : "";
    name = name ? name : "";
    site = site ? site : "";
    u32 h = 2166136261u;
    h = fnv(&cat, sizeof cat, h), h = fnv(&cls, sizeof cls, h), h = fnv(&ctx, sizeof ctx, h), h = fnv(&hash, sizeof hash, h);
    h = fnv(fighter, strlen(fighter), h), h = fnv(name, strlen(name), h), h = fnv(site, strlen(site), h);
    for (u32 i = 0; i < UA_CAP; i++) {
        UaKey *k = &s_tab[(h + i) & (UA_CAP - 1)];
        if (!k->used) {
            if (s_n >= UA_CAP - UA_CAP / 8) return;   // (full: later new keys are dropped, the counts of known ones go on)
            k->used = 1, k->cat = (u8)cat, k->cls = (u8)cls, k->ctx = ctx, k->hash = hash, k->count = 1;
            snprintf(k->fighter, sizeof k->fighter, "%s", fighter);
            snprintf(k->name, sizeof k->name, "%s", name);
            snprintf(k->site, sizeof k->site, "%s", site);
            s_n++;
            if (s_log) fprintf(s_log, "audit %s %s %s ctx 0x%llx %s 0x%010llx %s\n", kCat[cat % UA_NCAT], kCls[cls % UA_NCLS], fighter, (unsigned long long)ctx, name,
                               (unsigned long long)hash, site);
            if (s_first) s_first(s_first_user, cat, cls, fighter, ctx, name, hash, site);
            return;
        }
        if (k->cat == cat && k->cls == cls && k->ctx == ctx && k->hash == hash && !strcmp(k->fighter, fighter) && !strcmp(k->name, name) && !strcmp(k->site, site)) {
            k->count++;
            return;
        }
    }
}

static void json_str(FILE *f, const char *s)
{
    fputc('"', f);
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') fputc('\\', f);
        if ((unsigned char)*s >= 0x20) fputc(*s, f);
    }
    fputc('"', f);
}

u32 ult_audit_dump(FILE *f)
{
    if (!s_tab || !f) return 0;
    u32 n = 0;
    for (u32 i = 0; i < UA_CAP; i++) {
        const UaKey *k = &s_tab[i];
        if (!k->used) continue;
        fprintf(f, "{\"type\":\"audit\",\"cat\":\"%s\",\"cls\":\"%s\",\"fighter\":", kCat[k->cat % UA_NCAT], kCls[k->cls % UA_NCLS]);
        json_str(f, k->fighter);
        if (k->ctx & UA_CTX_STATUS) fprintf(f, ",\"status\":%lld", (long long)(k->ctx & ~UA_CTX_STATUS));
        else fprintf(f, ",\"motion\":\"0x%010llx\"", (unsigned long long)k->ctx);
        fprintf(f, ",\"name\":");
        json_str(f, k->name);
        fprintf(f, ",\"hash\":\"0x%010llx\",\"site\":", (unsigned long long)k->hash);
        json_str(f, k->site);
        fprintf(f, ",\"count\":%llu}\n", (unsigned long long)k->count);
        n++;
    }
    return n;
}

void ult_audit_reset(void)
{
    if (s_tab) memset(s_tab, 0, sizeof *s_tab * UA_CAP);
    s_n = 0;
}

void ult_audit_who(const World *w, const Entity *e, bool status, const char **fighter, u64 *ctx)
{
    *fighter = "", *ctx = 0;
    if (!w || !e || e->game != SM_GAME_ULTIMATE) return;
    if (e->kind == SM_KIND_ARTICLE) {
        const Entity *o = world_entity((World *)w, e->art.spawner);
        if (o && o->kind == SM_KIND_FIGHTER && o->game == SM_GAME_ULTIMATE) *fighter = ult_char(w, o)->base.name;
        *ctx = UA_CTX_STATUS | (u64)(u32)e->art.kind << 16;
        return;
    }
    if (e->kind != SM_KIND_FIGHTER) return;
    const UltChar *c = ult_char(w, e);
    const UltExt *x = ult_cext(e);
    *fighter = c->base.name;
    *ctx = !status && x->motion >= 0 && (u32)x->motion < c->nmotions ? c->motions[x->motion].kind : UA_CTX_STATUS | (u64)(u32)x->status;
}
