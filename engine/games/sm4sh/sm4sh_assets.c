// sm4sh_assets.c — Smash 4's asset catalogue: see sm4sh_assets.h and research/assets.md. Render side (sm4shrender): libm
// allowed, never linked into the sim.
#include "sm4sh_assets.h"

#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "sm4sh_anim.h"
#include "sm4sh_figure.h"
#include "sm4sh_game.h"
#include "sm4sh_motion.h"
#include "sm_be.h"
#include "sm_cache.h"
#include "sm_json.h"
#include "sm_path.h"

#define CAT_VERSION 3u   // bump whenever what the indexer writes changes

static f64 now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (f64)ts.tv_sec * 1000.0 + (f64)ts.tv_nsec / 1.0e6;
}

static bool starts(const char *s, const char *p) { return !strncmp(s, p, strlen(p)); }
static bool ends_with(const char *s, const char *t)
{
    size_t a = strlen(s), b = strlen(t);
    return a >= b && !strcmp(s + a - b, t);
}

static void append(char *dst, size_t n, const char *s)
{
    size_t l = strlen(dst);
    if (!s[0] || l + 3 >= n) return;
    snprintf(dst + l, n - l, "%s%s", l ? "; " : "", s);
}

static void trim(char *s)
{
    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == '\t')) s[--n] = 0;
    size_t k = 0;
    while (s[k] == ' ' || s[k] == '\t') k++;
    if (k) memmove(s, s + k, n - k + 1);
}

// Split "a | b | c" into at most max fields (in place).
static int fields(char *line, char **f, int max)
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

// --- the archive's paths ----------------------------------------------------------------------------------------------------

typedef struct Paths { char **p; u32 n, cap; } Paths;

static const char *const kPrefixes[] = { "stage/", "item/", "ui/model/", "ui/folders/", "ui/result/", "worldsmash/model/", "effect/common/model/" };

static void on_path(const char *path, u32 size, u32 flags, void *user)
{
    (void)size, (void)flags;
    Paths *ps = user;
    bool want = false;
    for (size_t k = 0; k < (size_t)SM_ARRAY_COUNT(kPrefixes) && !want; k++) want = starts(path, kPrefixes[k]);
    if (!want || ends_with(path, "/")) return;
    if (ps->n == ps->cap) {
        ps->cap = ps->cap ? ps->cap * 2 : 4096;
        ps->p = realloc(ps->p, sizeof *ps->p * ps->cap);
    }
    ps->p[ps->n++] = strdup(path);
}

static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static bool has(const Paths *ps, const char *path)
{
    const char *k = path;
    return ps->n && bsearch(&k, ps->p, ps->n, sizeof *ps->p, cmp_str) != NULL;
}

// --- LVD entries (sm4sh_stage.h's container) ------------------------------------------------------------------------------
// Every entry starts with the 0xEB-byte base {12-byte tag, 0x01, name[0x38], 0x01, subname[0x40], 0x01, start, ..., 0x01,
// bone name[0x40]}. The catalogue needs only who names what, so it finds the bases by their shape (the tag's fixed tail and
// the three 0x01 separators) rather than walking each section's layout; a collision base is followed by its four flags
// ([3] drop-through) and its vertex list {0x01, u32 n, n x {0x01, f32 x, y}}.

typedef struct LvdEnt {
    char name[57], sub[65], bone[65];
    char file[64];         // the .lvd's name
    s8 layout;             // the file's layout number (<Stage>_NN.lvd), -1 another file (End_f_Hit_01.lvd)
    bool coll, pass;       // a collision; drop-through
    f32 lo[2], hi[2];      // a collision's vertex bounds
} LvdEnt;

typedef struct Lvd { LvdEnt *e; u32 n, cap; } Lvd;

static void lvd_scan(const u8 *d, u32 n, const char *file, s8 layout, Lvd *out)
{
    static const u8 kTail[9] = { 0x01, 0x77, 0x35, 0xBB, 0x75, 0x00, 0x00, 0x00, 0x02 };
    if (n < 10 + 0xEB || memcmp(d + 6, "LVD1", 4)) return;
    for (u32 p = 10; p + 0xEB <= n; p++) {
        if (memcmp(d + p + 3, kTail, sizeof kTail) || (d[p + 1] != 0x04 && d[p + 1] != 0x02) || d[p + 2] != 0x01) continue;
        if (d[p + 12] != 1 || d[p + 0x45] != 1 || d[p + 0x86] != 1 || d[p + 13] <= 32 || d[p + 13] >= 127) continue;
        LvdEnt e;
        memset(&e, 0, sizeof e);
        memcpy(e.name, d + p + 13, 0x38);
        memcpy(e.sub, d + p + 0x46, 0x40);
        memcpy(e.bone, d + p + 0xAB, 0x40);
        for (char *c = e.bone; *c; c++)
            if ((u8)*c < 32 || (u8)*c >= 127) { e.bone[0] = 0; break; }
        snprintf(e.file, sizeof e.file, "%s", file);
        e.layout = layout;
        u32 q = p + 0xEB;
        if (d[p] == 0x03 && q + 9 <= n && d[q + 4] == 0x01) {   // a collision: flags, then its vertices
            u32 nv = be_u32(d + q + 5);
            if (nv >= 2 && nv < 4096 && (u64)q + 9 + (u64)nv * 9 <= n) {
                bool ok = true;
                e.lo[0] = e.lo[1] = 1e30F, e.hi[0] = e.hi[1] = -1e30F;
                for (u32 v = 0; v < nv && ok; v++) {
                    const u8 *r = d + q + 9 + v * 9;
                    if (r[0] != 0x01) ok = false;
                    f32 x = be_f32(r + 1), y = be_f32(r + 5);
                    e.lo[0] = fminf(e.lo[0], x), e.lo[1] = fminf(e.lo[1], y), e.hi[0] = fmaxf(e.hi[0], x), e.hi[1] = fmaxf(e.hi[1], y);
                }
                if (ok) e.coll = true, e.pass = d[q + 3] != 0;
            }
        }
        if (out->n == out->cap) {
            out->cap = out->cap ? out->cap * 2 : 64;
            out->e = realloc(out->e, sizeof *out->e * out->cap);
        }
        out->e[out->n++] = e;
        p += 0xEA;
    }
}

// --- XMB (sm4sh_model.c reads area_light.xmb the same way) -------------------------------------------------------------------

static const char *xmb_str(const u8 *d, u32 n, u32 table, u32 off)
{
    u64 o = (u64)table + off;
    if (o >= n || !memchr(d + o, 0, n - o)) return "";
    return (const char *)d + o;
}

// Value `key` of entry i ("" absent).
static const char *xmb_get(const u8 *d, u32 n, u32 i, const char *key)
{
    u32 ne = be_u32(d + 4), nv = be_u32(d + 8), pe = be_u32(d + 0x18), pv = be_u32(d + 0x1C), s1 = be_u32(d + 0x24), s2 = be_u32(d + 0x28);
    if (i >= ne || (u64)pe + (u64)ne * 16 > n || (u64)pv + (u64)nv * 8 > n) return "";
    const u8 *e = d + pe + i * 16;
    u32 cnt = be_u16(e + 4), first = be_u16(e + 8);
    for (u32 k = 0; k < cnt && first + k < nv; k++) {
        const u8 *v = d + pv + (first + k) * 8;
        if (!strcmp(xmb_str(d, n, s1, be_u32(v)), key)) return xmb_str(d, n, s2, be_u32(v + 4));
    }
    return "";
}

static void parse3(const char *s, f32 *o, f32 dflt)
{
    o[0] = o[1] = o[2] = dflt;
    if (!s[0]) return;
    f32 x, y, z;
    if (sscanf(s, "%f,%f,%f", &x, &y, &z) == 3) o[0] = x, o[1] = y, o[2] = z;   // (importer side: libc parsing of the data's decimal text)
}

u32 sm4sh_locators_parse(const u8 *d, u32 n, Sm4shLocator **out)
{
    *out = NULL;
    if (!d || n < 0x2C || memcmp(d, "XMB ", 4)) return 0;
    u32 ne = be_u32(d + 4), k = 0;
    if (ne > 4096) return 0;
    *out = calloc(ne ? ne : 1, sizeof **out);
    for (u32 i = 0; i < ne; i++) {
        const char *ef = xmb_get(d, n, i, "effect_name");
        if (!ef[0]) continue;
        Sm4shLocator *l = &(*out)[k++];
        snprintf(l->effect, sizeof l->effect, "%s", ef);
        snprintf(l->model, sizeof l->model, "%s", xmb_get(d, n, i, "model"));
        snprintf(l->joint, sizeof l->joint, "%s", xmb_get(d, n, i, "joint"));
        snprintf(l->id, sizeof l->id, "%s", xmb_get(d, n, i, "id"));
        parse3(xmb_get(d, n, i, "pos"), l->pos, 0.0F);
        parse3(xmb_get(d, n, i, "rot"), l->rot, 0.0F);
        parse3(xmb_get(d, n, i, "scale"), l->scale, 1.0F);
        l->type = atoi(xmb_get(d, n, i, "type"));
        l->user_data = (u32)strtoul(xmb_get(d, n, i, "user_data"), NULL, 10);
    }
    return k;
}

// --- PTCL emitter sets ---------------------------------------------------------------------------------------------------------
// Wii U "EFTF" (tier 3, from the stage banks' own layout, checked on every stage .ptcl): u32 version, u32 emitter set count
// at 8, u32 name table offset at 0x10; the emitter sets from 0x48, 0x1C bytes each {u32, u32, u32 name offset (in the name
// table), u32, u32 emitter count, ...}.

u32 sm4sh_ptcl_sets(const u8 *d, u32 n, const char **names, u32 *nemit, u32 max)
{
    if (!d || n < 0x48 || memcmp(d, "EFTF", 4)) return 0;
    u32 ns = be_u32(d + 8), nt = be_u32(d + 0x10);
    if (ns > 4096 || nt >= n || (u64)0x48 + (u64)ns * 0x1C > n) return 0;
    u32 k = 0;
    for (u32 i = 0; i < ns && k < max; i++) {
        const u8 *e = d + 0x48 + i * 0x1C;
        u32 off = be_u32(e + 8);
        u64 at = (u64)nt + off;
        if (at >= n || (off && d[at - 1] != 0) || !memchr(d + at, 0, n - at)) return 0;   // (another layout: give up)
        const char *s = (const char *)d + at;
        for (const char *c = s; *c; c++)
            if ((u8)*c < 32 || (u8)*c >= 127) return 0;
        names[k] = s;
        if (nemit) nemit[k] = be_u32(e + 0x10);
        k++;
    }
    return k;
}

// --- NUD headers -----------------------------------------------------------------------------------------------------------------

typedef struct NudHead { u32 nmesh; f32 sphere[4]; s16 *bind; } NudHead;   // bind[nmesh]: each mesh's single bind (-1)

static bool nud_head(Sm4shFs *fs, const char *dir, NudHead *h)
{
    memset(h, 0, sizeof *h);
    char path[256];
    snprintf(path, sizeof path, "%s/model.nud", dir);
    u32 n = 0;
    u8 *b = sm4sh_fs_read(fs, path, &n);
    if (!b || n < 0x30 || memcmp(b, "NDP3", 4)) {
        free(b);
        return false;
    }
    u32 nm = be_u16(b + 0xA);
    for (int k = 0; k < 4; k++) h->sphere[k] = be_f32(b + 0x20 + 4 * k);
    if ((u64)0x30 + (u64)nm * 0x30 > n) nm = 0;
    h->nmesh = nm;
    h->bind = malloc(sizeof *h->bind * (nm ? nm : 1));
    for (u32 i = 0; i < nm; i++) h->bind[i] = be_s16(b + 0x30 + 0x30 * i + 0x28);
    free(b);
    return true;
}

// --- role files --------------------------------------------------------------------------------------------------------------------

typedef struct RoleLine { char set[64], bone[64], cat[16], name[96], ev[12], ref[192], note[320]; } RoleLine;
typedef struct RolePart { char prefix[48], group[64], note[200]; } RolePart;   // "part <prefix> | <subgroup> | <note>"
typedef struct Roles { char name[96]; RoleLine *l; u32 n; RolePart *p; u32 np; } Roles;

static void roles_load(const char *dir, const char *key, Roles *r)
{
    memset(r, 0, sizeof *r);
    char path[1024];
    snprintf(path, sizeof path, "%s/%s.roles", dir, key);
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[1400];
    while (fgets(line, sizeof line, f)) {
        trim(line);
        if (!line[0] || line[0] == '#') continue;
        char *sp = strchr(line, ' ');
        if (!sp) continue;
        *sp = 0;
        char *fv[8];
        int nf = fields(sp + 1, fv, 8);
        if (!strcmp(line, "stage")) {
            snprintf(r->name, sizeof r->name, "%s", fv[0]);
            continue;
        }
        if (!strcmp(line, "part") && nf >= 2) {
            r->p = realloc(r->p, sizeof *r->p * (r->np + 1));
            RolePart *q = &r->p[r->np++];
            snprintf(q->prefix, sizeof q->prefix, "%s", fv[0]);
            snprintf(q->group, sizeof q->group, "%s", fv[1]);
            snprintf(q->note, sizeof q->note, "%s", nf >= 3 ? fv[2] : "");
            continue;
        }
        if ((strcmp(line, "set") && strcmp(line, "bone")) || nf < 5) continue;
        r->l = realloc(r->l, sizeof *r->l * (r->n + 1));
        RoleLine *l = &r->l[r->n++];
        memset(l, 0, sizeof *l);
        char a[64] = "", b[64] = "";
        sscanf(fv[0], "%63s %63s", a, b);
        snprintf(l->set, sizeof l->set, "%s", a);
        if (!strcmp(line, "bone")) snprintf(l->bone, sizeof l->bone, "%s", b);
        snprintf(l->cat, sizeof l->cat, "%s", fv[1]);
        snprintf(l->name, sizeof l->name, "%s", fv[2]);
        snprintf(l->ev, sizeof l->ev, "%s", fv[3]);
        snprintf(l->ref, sizeof l->ref, "%s", fv[4]);
        if (nf >= 6) snprintf(l->note, sizeof l->note, "%s", fv[5]);
    }
    fclose(f);
}

// The part of the stage a set belongs to (its name without stc_/dyr_/dys_ starting with a "part" line's prefix; the longest).
static const RolePart *part_find(const Roles *r, const char *core)
{
    const RolePart *best = NULL;
    for (u32 i = 0; i < r->np; i++)
        if (starts(core, r->p[i].prefix) && (!best || strlen(r->p[i].prefix) > strlen(best->prefix))) best = &r->p[i];
    return best;
}

static const RoleLine *role_find(const Roles *r, const char *set, const char *bone)
{
    for (u32 i = 0; i < r->n; i++)
        if (!strcmp(r->l[i].set, set) && !strcmp(r->l[i].bone, bone ? bone : "")) return &r->l[i];
    return NULL;
}

// folders.roles: "folder <kind>/<Stage> | <display name> | <top group>" for the folders the stage names don't cover.
typedef struct Folders { struct { char key[64], name[96], top[48]; } *f; u32 n; } Folders;

static void folders_load(const char *dir, Folders *fo)
{
    memset(fo, 0, sizeof *fo);
    char path[1024];
    snprintf(path, sizeof path, "%s/folders.roles", dir);
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[600];
    while (fgets(line, sizeof line, f)) {
        trim(line);
        if (strncmp(line, "folder ", 7)) continue;
        char *fv[4];
        int nf = fields(line + 7, fv, 4);
        if (nf < 2) continue;
        fo->f = realloc(fo->f, sizeof *fo->f * (fo->n + 1));
        snprintf(fo->f[fo->n].key, sizeof fo->f[0].key, "%s", fv[0]);
        snprintf(fo->f[fo->n].name, sizeof fo->f[0].name, "%s", fv[1]);
        snprintf(fo->f[fo->n].top, sizeof fo->f[0].top, "%s", nf >= 3 ? fv[2] : "");
        fo->n++;
    }
    fclose(f);
}

// The browser's group for a role category (melee_assets.c's list, research/assets.md).
static const struct { const char *cat, *group; } kCats[] = {
    { "geometry", "stage geometry" }, { "platform", "platforms" },      { "backdrop", "backdrops" },
    { "sky", "skies" },               { "prop", "props" },              { "moving", "moving objects" },
    { "hazard", "hazards" },          { "effect", "stage effects" },    { "enemy", "enemies" },
    { "logic", "logic (no meshes)" }, { "reflection", "reflection" },   { "unused", "unused by the game" },
    { "render", "render helpers" },
};
static const char *cat_group(const char *cat)
{
    for (size_t i = 0; i < (size_t)SM_ARRAY_COUNT(kCats); i++)
        if (!strcmp(kCats[i].cat, cat)) return kCats[i].group;
    return "not yet understood";
}
static u8 ev_of(const char *ev)
{
    if (!strcmp(ev, "traced")) return S4ASSET_EV_TRACED;
    if (!strcmp(ev, "inferred")) return S4ASSET_EV_INFERRED;
    return S4ASSET_EV_UNKNOWN;
}

// --- the catalogue being built -----------------------------------------------------------------------------------------------------

typedef struct Build {
    Sm4shAssetCat *c;
    u32 cap;
    Sm4shFs *fs;
    Paths ps;
    const char *roles_dir;
    Folders fo;
    Sm4shMsbt msg;   // ui/message/melee.msbt's stage names
} Build;

static Sm4shAsset *push(Build *b)
{
    Sm4shAssetCat *c = b->c;
    if (c->n == b->cap) {
        b->cap = b->cap ? b->cap * 2 : 1024;
        c->e = realloc(c->e, sizeof *c->e * b->cap);
    }
    Sm4shAsset *e = &c->e[c->n++];
    memset(e, 0, sizeof *e);
    e->bone = -1;
    return e;
}

// "stc_S00_rockTower_set" -> "S00_rockTower"
static void core_name(const char *set, char *out, size_t n)
{
    const char *s = set;
    if (starts(s, "stc_") || starts(s, "dyr_") || starts(s, "dys_")) s += 4;
    snprintf(out, n, "%s", s);
    size_t l = strlen(out);
    if (l > 4 && !strcmp(out + l - 4, "_set")) out[l - 4] = 0;
}

// The display name of a stage folder ("melee/MarioU"): the game's stage name (melee.msbt MmelStageN_<folder>, claim
// sm4sh.ui.stage-names), folders.roles, else the folder. *top gets the top-level group.
static void stage_display(Build *b, const char *kind, const char *folder, char *out, size_t n, char *top, size_t ntop)
{
    char key[96];
    snprintf(key, sizeof key, "%s/%s", kind, folder);
    snprintf(top, ntop, "%s", !strcmp(kind, "final") ? "Final Smash scenes" : !strcmp(kind, "other") ? "Mode stages" : "Stages");
    for (u32 i = 0; i < b->fo.n; i++)
        if (!strcmp(b->fo.f[i].key, key)) {
            snprintf(out, n, "%s", b->fo.f[i].name);
            if (b->fo.f[i].top[0]) snprintf(top, ntop, "%s", b->fo.f[i].top);
            return;
        }
    const char *alias = !strcmp(folder, "BattleFieldL_f") ? "BattleField_l" : !strcmp(folder, "DxShrine") ? "Temple" : folder;
    char label[96];
    snprintf(label, sizeof label, "MmelStageN_%s", alias);
    const char *t = sm4sh_msbt_find(&b->msg, label);
    char nm[96];
    snprintf(nm, sizeof nm, "%s", t && t[0] ? t : folder);
    for (char *c = nm; *c; c++)
        if (*c == '\n' || *c == '\r') *c = ' ';
    if (!strcmp(kind, "end")) snprintf(out, n, "%s (Omega)", nm);
    else snprintf(out, n, "%s", nm);
}

// --- stages ------------------------------------------------------------------------------------------------------------------------

typedef struct SetInfo {
    char name[64];
    char dir[160];
    bool anim;
    NudHead h;
    // what the stage's files say of it
    u32 ncoll, npass, ndamager, ndamagee, nitem, npoint, nenemy, nloc;
    char coll_names[200], layouts[48], ref[192], effects[200];
    u32 layout_mask;
} SetInfo;

typedef struct BoneUse { u32 set; char bone[65]; u32 ncoll, npass; char names[160], ref[192]; } BoneUse;

static s32 set_of(const SetInfo *si, u32 ns, const char *sub)
{
    for (u32 i = 0; i < ns; i++)
        if (!strcmp(si[i].name, sub)) return (s32)i;
    for (u32 i = 0; i < ns; i++) {   // "<set>__<n>__"
        size_t l = strlen(si[i].name);
        if (!strncmp(sub, si[i].name, l) && sub[l] == '_' && sub[l + 1] == '_') return (s32)i;
    }
    return -1;
}

// The meshes of a set in bone `root`'s subtree (their single bind in it).
static u32 subtree_meshes(const NudHead *h, const Sm4shSkeleton *sk, s32 root)
{
    u32 k = 0;
    for (u32 m = 0; m < h->nmesh; m++) {
        s32 j = h->bind[m];
        for (int guard = 0; j >= 0 && (u32)j < sk->nbones && guard < 256; guard++) {
            if (j == root) {
                k++;
                break;
            }
            j = sk->bone[j].parent;
        }
    }
    return k;
}

static void index_stage(Build *b, const char *base, const char *kind, const char *folder)
{
    size_t bl = strlen(base);
    if (bl >= 64) return;   // (a source must fit the id)
    char disp[96], top[48];
    stage_display(b, kind, folder, disp, sizeof disp, top, sizeof top);
    char rkey[96];
    snprintf(rkey, sizeof rkey, "%s_%s", kind, folder);
    for (char *c = rkey; *c; c++)
        if (*c == '/') *c = '_';
    Roles roles;
    roles_load(b->roles_dir, rkey, &roles);
    if (roles.name[0]) snprintf(disp, sizeof disp, "%s", roles.name);
    char match_name[96];   // sm4sh_stage_model_shown's folder name
    if (!strcmp(kind, "end")) snprintf(match_name, sizeof match_name, "end/%s", folder);
    else snprintf(match_name, sizeof match_name, "%s", folder);

    // the sets, the files of the folder
    SetInfo *si = NULL;
    u32 ns = 0;
    char **lvds = NULL, **ptcls = NULL, loc[256] = "";
    u32 nl = 0, np = 0;
    for (u32 i = 0; i < b->ps.n; i++) {
        const char *p = b->ps.p[i];
        if (strncmp(p, base, bl) || p[bl] != '/') continue;
        const char *r = p + bl + 1;
        if (starts(r, "model/") && ends_with(r, "/model.nud")) {
            const char *s = r + 6, *sl = strchr(s, '/');
            if (!sl || strcmp(sl, "/model.nud") || (size_t)(sl - s) >= 64) continue;
            si = realloc(si, sizeof *si * (ns + 1));
            SetInfo *x = &si[ns++];
            memset(x, 0, sizeof *x);
            snprintf(x->name, sizeof x->name, "%.*s", (int)(sl - s), s);
            snprintf(x->dir, sizeof x->dir, "%s/model/%s", base, x->name);
            char omo[256];
            snprintf(omo, sizeof omo, "%s/animation/%s/%s.omo", base, x->name, x->name);
            x->anim = has(&b->ps, omo);
        } else if (starts(r, "param/") && ends_with(r, ".lvd")) {
            lvds = realloc(lvds, sizeof *lvds * (nl + 1));
            lvds[nl++] = (char *)p;
        } else if (starts(r, "effect/") && ends_with(r, ".ptcl")) {
            ptcls = realloc(ptcls, sizeof *ptcls * (np + 1));
            ptcls[np++] = (char *)p;
        } else if (!strcmp(r, "effect/effect_locator.xmb")) snprintf(loc, sizeof loc, "%s", p);
    }
    if (!ns && !np) goto done;

    // the collision files
    Lvd lvd = { 0 };
    for (u32 k = 0; k < nl; k++) {
        u32 n = 0;
        u8 *d = sm4sh_fs_read(b->fs, lvds[k], &n);
        const char *fn = strrchr(lvds[k], '/') + 1;
        s8 layout = -1;
        size_t fl = strlen(fn);
        if (fl > 6 && fn[fl - 6] >= '0' && fn[fl - 6] <= '9' && fn[fl - 5] >= '0' && fn[fl - 5] <= '9') {   // "<Stage>[_]NN.lvd"
            char stem[96];
            snprintf(stem, sizeof stem, "%.*s", (int)(fl - 6 - (fn[fl - 7] == '_')), fn);
            const char *z = !strncmp(stem, "Z_", 2) ? stem + 2 : stem;   // (the Omega forms' Z_<Stage>_00.lvd)
            if (!strcmp(z, folder)) layout = (s8)((fn[fl - 6] - '0') * 10 + fn[fl - 5] - '0');
        }
        if (d) lvd_scan(d, n, fn, layout, &lvd);
        free(d);
    }
    BoneUse *bu = NULL;
    u32 nbu = 0;
    for (u32 k = 0; k < lvd.n; k++) {
        const LvdEnt *e = &lvd.e[k];
        s32 s = set_of(si, ns, e->sub);
        if (s < 0) continue;
        SetInfo *x = &si[s];
        char one[160];
        bool is_col = e->coll && starts(e->name, "COL");
        if (is_col) x->ncoll++, x->npass += e->pass;
        else if (starts(e->name, "Damager")) x->ndamager++;
        else if (starts(e->name, "Damagee")) x->ndamagee++;
        else if (starts(e->name, "ItemPopup")) x->nitem++;
        else if (starts(e->name, "EnemyGenerator")) x->nenemy++;
        else if (starts(e->name, "General")) x->npoint++;
        else if (starts(e->name, "CLIFF")) continue;
        if (e->layout >= 0 && e->layout < 32) x->layout_mask |= 1u << e->layout;
        snprintf(one, sizeof one, "%s%s", e->name, e->pass ? " (drop-through)" : "");
        append(x->coll_names, sizeof x->coll_names, one);
        if (!x->ref[0]) snprintf(x->ref, sizeof x->ref, "sm4sh %s/param/%s: %s names it", base, e->file, e->name);
        if (is_col && e->bone[0]) {   // the bone that carries it
            u32 u = 0;
            while (u < nbu && !(bu[u].set == (u32)s && !strcmp(bu[u].bone, e->bone))) u++;
            if (u == nbu) {
                bu = realloc(bu, sizeof *bu * (nbu + 1));
                memset(&bu[nbu], 0, sizeof *bu);
                bu[nbu].set = (u32)s;
                snprintf(bu[nbu].bone, sizeof bu[0].bone, "%s", e->bone);
                snprintf(bu[nbu].ref, sizeof bu[0].ref, "sm4sh %s/param/%s: %s (bone %s)", base, e->file, e->name, e->bone);
                nbu++;
            }
            bu[u].ncoll++, bu[u].npass += e->pass;
            append(bu[u].names, sizeof bu[u].names, one);
        }
    }

    // the effect locators and banks
    Sm4shLocator *locs = NULL;
    u32 nlocs = 0;
    if (loc[0]) {
        u32 n = 0;
        u8 *d = sm4sh_fs_read(b->fs, loc, &n);
        nlocs = sm4sh_locators_parse(d, n, &locs);
        free(d);
    }
    for (u32 k = 0; k < nlocs; k++) {
        s32 s = set_of(si, ns, locs[k].model);
        if (s < 0) continue;
        si[s].nloc++;
        append(si[s].effects, sizeof si[s].effects, locs[k].id[0] ? locs[k].id : locs[k].effect);
    }

    // the NUD headers (meshes, bounds)
    for (u32 i = 0; i < ns; i++) nud_head(b->fs, si[i].dir, &si[i].h);

    // the static collisions not tied to a set, for the "this is the ground they belong to" match
    for (u32 i = 0; i < ns; i++) {
        SetInfo *x = &si[i];
        const RoleLine *rl = role_find(&roles, x->name, NULL);
        if (!x->h.nmesh && !rl) continue;   // (no meshes: nothing to draw)
        Sm4shAsset *a = push(b);
        a->type = S4ASSET_STAGE_SET;
        a->kind = x->anim ? S4ASSET_KIND_ANIMATED : S4ASSET_KIND_MODEL;
        snprintf(a->source, sizeof a->source, "%s", base);
        snprintf(a->node, sizeof a->node, "model/%s", x->name);
        snprintf(a->dir, sizeof a->dir, "%s", x->dir);
        if (x->anim) snprintf(a->omo, sizeof a->omo, "%s/animation/%s/%s.omo", base, x->name, x->name);
        a->nclips = x->anim ? 1 : 0;
        a->nmesh = x->h.nmesh;
        char core[64], lay[64] = "";
        core_name(x->name, core, sizeof core);
        for (u32 l = 0; l < 32; l++)
            if (x->layout_mask & (1u << l)) {
                char t[8];
                snprintf(t, sizeof t, "%s%02u", lay[0] ? ", " : "", (unsigned)l);
                snprintf(lay + strlen(lay), sizeof lay - strlen(lay), "%s", t);
            }
        const char *cat = "unknown", *what = "";
        char note[320] = "", ref[192] = "";
        u8 ev = S4ASSET_EV_UNKNOWN;
        f32 cx = x->h.sphere[0], cy = x->h.sphere[1], cz = x->h.sphere[2], rad = x->h.sphere[3];
        f32 reach = sqrtf(cx * cx + cy * cy + cz * cz) + rad;
        if (x->ndamager) cat = "hazard", what = "hazard", ev = S4ASSET_EV_TRACED;
        else if (x->ncoll && x->npass == x->ncoll) cat = x->anim ? "moving" : "platform", what = x->anim ? "moving platform" : "platform", ev = S4ASSET_EV_TRACED;
        else if (x->ncoll) cat = x->anim ? "moving" : "geometry", what = x->anim ? "moving ground" : "ground", ev = S4ASSET_EV_TRACED;
        else if (x->ndamagee) cat = "prop", what = "takes damage", ev = S4ASSET_EV_TRACED;
        else if (x->nenemy) cat = "enemy", what = "enemy spawner", ev = S4ASSET_EV_TRACED;
        else if (x->nitem) cat = "prop", what = "item spawner", ev = S4ASSET_EV_TRACED;
        else if (x->npoint) cat = "prop", what = "carries a point", ev = S4ASSET_EV_TRACED;
        if (ev == S4ASSET_EV_TRACED) {
            snprintf(ref, sizeof ref, "%s", x->ref[0] ? x->ref : "");
            if (!ref[0] && x->nloc) snprintf(ref, sizeof ref, "sm4sh %s/effect/effect_locator.xmb names it", base);
            if (x->coll_names[0]) {
                char t[260];
                snprintf(t, sizeof t, "the stage's files tie to it: %.200s", x->coll_names);
                append(note, sizeof note, t);
            }
        } else if (x->h.nmesh) {
            // inferred from the data: a static collision under its bounds, far from the playfield, animated
            const LvdEnt *best = NULL;
            f32 best_d = 1e30F;
            for (u32 k = 0; k < lvd.n; k++) {
                const LvdEnt *e = &lvd.e[k];
                if (!e->coll || set_of(si, ns, e->sub) >= 0) continue;
                f32 hw = 0.5F * (e->hi[0] - e->lo[0]), mx = 0.5F * (e->hi[0] + e->lo[0]);
                if (hw < 8.0F || rad < 0.5F * hw || rad > 4.0F * hw + 40.0F) continue;
                if (fabsf(cx - mx) > hw * 0.5F + 10.0F || cy > e->hi[1] + 10.0F || cy < e->lo[1] - rad) continue;
                f32 dd = fabsf(rad - hw) + fabsf(cx - mx);
                if (dd <= 0.5F * hw && dd < best_d) best_d = dd, best = e;
            }
            bool helper = strstr(x->name, "BlendBuffer") || strstr(x->name, "BB_MERGE") || strstr(x->name, "BlendMerge");
            if (helper) {
                cat = "render", what = "render helper", ev = S4ASSET_EV_INFERRED;
                snprintf(ref, sizeof ref, "inferred from its name: a blend-buffer pass (a screen compositing helper the renderer draws), no file names it");
            } else if (best) {
                cat = x->anim ? "moving" : best->pass ? "platform" : "geometry";
                what = x->anim ? (best->pass ? "moving platform" : "moving ground") : best->pass ? "platform" : "ground";
                ev = S4ASSET_EV_INFERRED;
                snprintf(ref, sizeof ref, "inferred: its %sbounds (centre x %.0f, radius %.0f) sit on %s's collision %s (x %.0f..%.0f%s), which names no set",
                         x->anim ? "frame-0 " : "", (double)cx, (double)rad, best->file, best->name, (double)best->lo[0], (double)best->hi[0],
                         best->pass ? ", drop-through" : "");
            } else if (reach > SM4SH_STAGE_FAR && rad > 20000.0F && fabsf(cx) < rad * 0.25F && fabsf(cy) < rad * 0.5F) {
                cat = "sky", what = "sky dome", ev = S4ASSET_EV_INFERRED;
                snprintf(ref, sizeof ref, "inferred: a sphere of radius %.0f around the stage, no file names it", (double)rad);
            } else if (reach > SM4SH_STAGE_FAR) {
                cat = "backdrop", what = x->anim ? "animated backdrop" : "backdrop", ev = S4ASSET_EV_INFERRED;
                snprintf(ref, sizeof ref, "inferred: it reaches %.0f units from the stage's centre (the playfield is within ~%.0f), no file names it",
                         (double)reach, (double)SM4SH_STAGE_FAR);
            } else if (x->anim) {
                cat = "moving", what = "animated scenery", ev = S4ASSET_EV_INFERRED;
                snprintf(ref, sizeof ref, "inferred: it has an animation and no collision, damage shape, spawner or locator names it");
            } else if (cz < -rad && cz < -50.0F) {
                cat = "backdrop", what = "scenery behind the stage", ev = S4ASSET_EV_INFERRED;
                snprintf(ref, sizeof ref, "inferred: its bounds lie behind the playfield (centre z %.0f, radius %.0f), no file names it", (double)cz,
                         (double)rad);
            } else if (x->nloc) {
                cat = "prop", what = "effect carrier", ev = S4ASSET_EV_TRACED;
                snprintf(ref, sizeof ref, "sm4sh %s/effect/effect_locator.xmb places effects on it; nothing else names it", base);
            } else {
                snprintf(ref, sizeof ref, "no collision, damage shape, spawner or locator names it; near the playfield, static");
            }
        }
        if (rl) {   // the role file decides
            cat = rl->cat, ev = ev_of(rl->ev);
            what = "";
            snprintf(ref, sizeof ref, "%s", rl->ref);
            if (rl->note[0]) snprintf(note, sizeof note, "%s", rl->note);
        }
        if (x->effects[0]) {
            char t[240];
            snprintf(t, sizeof t, "effects on it (effect_locator.xmb): %.200s", x->effects);
            append(note, sizeof note, t);
        }
        if (lay[0]) {
            char t[96];
            snprintf(t, sizeof t, "layout %s", lay);
            append(note, sizeof note, t);
        }
        if (x->anim) append(note, sizeof note, "animated (its .omo)");
        if (!strcmp(kind, "melee") || !strcmp(kind, "end"))
            if (!sm4sh_stage_model_shown(match_name, x->name)) append(note, sizeof note, "left out at rest by the match's renderer");
        a->evidence = ev;
        snprintf(a->role, sizeof a->role, "%s", strcmp(cat, "unknown") ? cat : "");
        if (rl && rl->name[0]) snprintf(a->name, sizeof a->name, "%s", rl->name);
        else if (what[0]) snprintf(a->name, sizeof a->name, "%s (%s)", core, what);
        else snprintf(a->name, sizeof a->name, "%s", core);
        const RolePart *pt = part_find(&roles, core);
        if (pt) {
            snprintf(a->group, sizeof a->group, "%s/%s/%s/%s", top, disp, pt->group, cat_group(cat));
            char t[260];
            snprintf(t, sizeof t, "part of %s: %s", pt->group, pt->note);
            append(note, sizeof note, pt->note[0] ? t : pt->group);
        } else snprintf(a->group, sizeof a->group, "%s/%s/%s", top, disp, cat_group(cat));
        snprintf(a->ref, sizeof a->ref, "%s", ref);
        snprintf(a->note, sizeof a->note, "%s", note);
    }

    // the bones that carry collisions of their own: an asset each (the bone's subtree)
    for (u32 u = 0; u < nbu; u++) {
        SetInfo *x = &si[bu[u].set];
        char vp[200];
        snprintf(vp, sizeof vp, "%s/model.vbn", x->dir);
        u32 vn = 0;
        u8 *vb = sm4sh_fs_read(b->fs, vp, &vn);
        Sm4shSkeleton sk;
        memset(&sk, 0, sizeof sk);
        if (!vb || !sm4sh_skeleton_load(vb, vn, &sk)) {
            free(vb);
            continue;
        }
        free(vb);
        s32 j = sm4sh_skeleton_find(&sk, bu[u].bone);
        u32 nm = j >= 0 ? subtree_meshes(&x->h, &sk, j) : 0;
        sm4sh_skeleton_free(&sk);
        if (j < 0 || !nm || nm >= x->h.nmesh) continue;   // (the bone carries the whole set: the set is the asset)
        Sm4shAsset *a = push(b);
        a->type = S4ASSET_STAGE_BONE;
        a->kind = x->anim ? S4ASSET_KIND_ANIMATED : S4ASSET_KIND_MODEL;
        a->evidence = S4ASSET_EV_TRACED;
        a->bone = j;
        snprintf(a->source, sizeof a->source, "%s", base);
        if (strlen(x->name) + strlen(bu[u].bone) + 8 <= 63) snprintf(a->node, sizeof a->node, "model/%s/%s", x->name, bu[u].bone);
        else snprintf(a->node, sizeof a->node, "model/%.40s/bone%d", x->name, (int)j);
        snprintf(a->dir, sizeof a->dir, "%s", x->dir);
        if (x->anim) snprintf(a->omo, sizeof a->omo, "%s/animation/%s/%s.omo", base, x->name, x->name);
        a->nclips = x->anim ? 1 : 0;
        a->nmesh = nm;
        const RoleLine *rl = role_find(&roles, x->name, bu[u].bone);
        bool pass = bu[u].npass == bu[u].ncoll;
        const char *cat = x->anim ? "moving" : pass ? "platform" : "geometry";
        const char *what = x->anim ? (pass ? "moving platform" : "moving ground") : pass ? "platform" : "ground";
        char core[64];
        core_name(bu[u].bone, core, sizeof core);
        char *o = strstr(core, "_O_OBJ");   // ("arwin02_a_O_OBJ_O_HIR": the authoring tool's suffix)
        if (o && o != core) *o = 0;
        if (rl) cat = rl->cat, a->evidence = ev_of(rl->ev), what = "";
        snprintf(a->role, sizeof a->role, "%s", strcmp(cat, "unknown") ? cat : "");
        if (rl && rl->name[0]) snprintf(a->name, sizeof a->name, "%s", rl->name);
        else snprintf(a->name, sizeof a->name, "%s (%s)", core, what);
        char score[64];
        core_name(x->name, score, sizeof score);
        const RolePart *pt = part_find(&roles, score);
        if (pt) snprintf(a->group, sizeof a->group, "%s/%s/%s/%s", top, disp, pt->group, cat_group(cat));
        else snprintf(a->group, sizeof a->group, "%s/%s/%s", top, disp, cat_group(cat));
        snprintf(a->ref, sizeof a->ref, "%s", rl ? rl->ref : bu[u].ref);
        snprintf(a->note, sizeof a->note, "part of %s (bone %s and its children); carries %.160s", x->name, bu[u].bone, bu[u].names);
        // its meshes count here, not in the set's share
        for (u32 i = 0; i < b->c->n; i++)
            if (b->c->e[i].type == S4ASSET_STAGE_SET && !strcmp(b->c->e[i].source, base) && !strcmp(b->c->e[i].dir, x->dir)) {
                b->c->e[i].nmesh = b->c->e[i].nmesh > nm ? b->c->e[i].nmesh - nm : 0;
                break;
            }
    }

    // the effect bank's emitter sets
    for (u32 k = 0; k < np; k++) {
        u32 n = 0;
        u8 *d = sm4sh_fs_read(b->fs, ptcls[k], &n);
        const char *names[1024];
        u32 nem[1024];
        u32 cnt = sm4sh_ptcl_sets(d, n, names, nem, 1024);
        const char *fn = strrchr(ptcls[k], '/') + 1;
        for (u32 s = 0; s < cnt; s++) {
            if (strlen(names[s]) + 7 > 63) continue;
            char node[64];
            snprintf(node, sizeof node, "effect/%s", names[s]);
            bool dup = false;   // (a stage with two banks naming the same set: the first)
            for (u32 i = 0; i < b->c->n && !dup; i++) dup = !strcmp(b->c->e[i].source, base) && !strcmp(b->c->e[i].node, node);
            if (dup) continue;
            Sm4shAsset *a = push(b);
            a->type = S4ASSET_EFFECT;
            a->kind = S4ASSET_KIND_EFFECT;
            snprintf(a->source, sizeof a->source, "%s", base);
            snprintf(a->node, sizeof a->node, "%s", node);
            snprintf(a->dir, sizeof a->dir, "%s", ptcls[k]);
            snprintf(a->role, sizeof a->role, "effect");
            const char *nm = names[s];
            const char *u = strstr(nm, "_unique_");
            snprintf(a->name, sizeof a->name, "%s", u ? u + 8 : nm);
            snprintf(a->group, sizeof a->group, "%s/%s/%s", top, disp, cat_group("effect"));
            char note[320] = "";
            char t[200];
            snprintf(t, sizeof t, "%u emitters in %s", (unsigned)nem[s], fn);
            append(note, sizeof note, t);
            const Sm4shLocator *l = NULL;
            for (u32 q = 0; q < nlocs && !l; q++)
                if (!strcmp(locs[q].effect, nm)) l = &locs[q];
            if (l) {
                a->evidence = S4ASSET_EV_TRACED;
                snprintf(a->ref, sizeof a->ref, "sm4sh %s/effect/effect_locator.xmb: entry %s", base, l->id);
                if (l->model[0]) snprintf(t, sizeof t, "spawned on %s%s%s", l->model, l->joint[0] ? " / " : "", l->joint);
                else snprintf(t, sizeof t, "spawned at a fixed place (no model)");
                append(note, sizeof note, t);
            } else {
                a->evidence = S4ASSET_EV_INFERRED;
                snprintf(a->ref, sizeof a->ref, "inferred: in the stage's effect bank %s; no locator places it (the stage's native code spawns it, not read)", fn);
            }
            append(note, sizeof note, "no replay yet: Smash 4's effects don't draw in the browser");
            snprintf(a->note, sizeof a->note, "%s", note);
        }
        free(d);
    }

    free(bu);
    free(locs);
    free(lvd.e);
done:
    for (u32 i = 0; i < ns; i++) free(si[i].h.bind);
    free(si);
    free(lvds);
    free(ptcls);
    free(roles.l);
    free(roles.p);
}

static void index_stages(Build *b)
{
    // the folders: stage/<kind>/<Stage> with a model or an effect bank
    char last[160] = "";
    for (u32 i = 0; i < b->ps.n; i++) {
        const char *p = b->ps.p[i];
        if (!starts(p, "stage/")) continue;
        const char *k = p + 6, *s1 = strchr(k, '/');
        if (!s1) continue;
        const char *s2 = strchr(s1 + 1, '/');
        if (!s2) continue;
        char kind[16], folder[64], base[160];
        if ((size_t)(s1 - k) >= sizeof kind || (size_t)(s2 - s1 - 1) >= sizeof folder) continue;
        snprintf(kind, sizeof kind, "%.*s", (int)(s1 - k), k);
        snprintf(folder, sizeof folder, "%.*s", (int)(s2 - s1 - 1), s1 + 1);
        if (strcmp(kind, "melee") && strcmp(kind, "end") && strcmp(kind, "other") && strcmp(kind, "final")) continue;
        snprintf(base, sizeof base, "stage/%s/%s", kind, folder);
        if (!strcmp(base, last)) continue;
        snprintf(last, sizeof last, "%s", base);
        index_stage(b, base, kind, folder);
    }
}

// --- items -------------------------------------------------------------------------------------------------------------------------

static const struct { const char *cat, *group, *role, *what; } kItemCats[] = {
    { "common", "Items/Common items", "item", "item (item/common)" },
    { "melee", "Items/Versus items", "item", "item (item/melee)" },
    { "assist", "Items/Assist Trophies", "assist", "Assist Trophy (item/assist)" },
    { "pokemon", "Items/Poke Ball Pokemon", "pokemon", "Poke Ball Pokemon (item/pokemon)" },
    { "etc", "Items/Fighters' articles and others", "article", "fighters' article or other (item/etc)" },
};

static void index_items(Build *b)
{
    for (u32 i = 0; i < b->ps.n; i++) {
        const char *p = b->ps.p[i];
        if (!starts(p, "item/") || !ends_with(p, "/model.nud")) continue;
        char cat[32], name[64], rest[160];
        if (sscanf(p, "item/%31[^/]/%63[^/]/%159s", cat, name, rest) != 3) continue;
        size_t ic = 0;
        while (ic < (size_t)SM_ARRAY_COUNT(kItemCats) && strcmp(kItemCats[ic].cat, cat)) ic++;
        if (ic == (size_t)SM_ARRAY_COUNT(kItemCats)) continue;   // (item/figure: the trophies' plates, the trophy provider's)
        char part[64];
        int nc = -1;
        Sm4shAsset *a;
        char src[96];
        snprintf(src, sizeof src, "item/%s/%s", cat, name);
        if (strlen(src) >= 64) continue;
        if (sscanf(rest, "model/%63[^/]/c%d/model.nud", part, &nc) == 2) {
            if (nc != 0) continue;   // (the costumes past c00 are the same item's colours)
            a = push(b);
            a->type = S4ASSET_ITEM;
            snprintf(a->node, sizeof a->node, "model/%s", part);
            snprintf(a->dir, sizeof a->dir, "item:%s/%s/%s", cat, name, part);
            char pac[200];
            snprintf(pac, sizeof pac, "item/%s/%s/motion/%s/main.pac", cat, name, part);
            if (has(&b->ps, pac)) {
                u32 n = 0;
                u8 *d = sm4sh_fs_read(b->fs, pac, &n);
                Sm4shPack pk;
                if (d && sm4sh_pack_parse(d, n, &pk)) {
                    u32 k = 0;
                    for (u32 q = 0; q < pk.n; q++) k += ends_with(pk.e[q].name, ".omo");
                    a->nclips = (u16)(k < 65535 ? k : 65535);
                    sm4sh_pack_free(&pk);
                    if (a->nclips) snprintf(a->omo, sizeof a->omo, "%s", pac);
                }
                free(d);
            }
            char mdir[200];
            snprintf(mdir, sizeof mdir, "item/%s/%s/model/%s/c00", cat, name, part);
            NudHead h;
            if (nud_head(b->fs, mdir, &h)) a->nmesh = h.nmesh, free(h.bind);
        } else {
            // a model folder elsewhere under the item (an effect model of the Assist Trophy: starman/model/EffStarmanSmash)
            char rel[160];
            snprintf(rel, sizeof rel, "%.*s", (int)(strlen(rest) - strlen("/model.nud")), rest);
            if (strlen(rel) >= 64) continue;
            a = push(b);
            a->type = S4ASSET_MODEL;
            snprintf(a->node, sizeof a->node, "%s", rel);
            snprintf(a->dir, sizeof a->dir, "%s/%s", src, rel);
            snprintf(part, sizeof part, "%s", strrchr(rel, '/') ? strrchr(rel, '/') + 1 : rel);
            NudHead h;
            if (nud_head(b->fs, a->dir, &h)) a->nmesh = h.nmesh, free(h.bind);
        }
        snprintf(a->source, sizeof a->source, "%s", src);
        a->kind = a->nclips ? S4ASSET_KIND_ANIMATED : S4ASSET_KIND_MODEL;
        a->evidence = S4ASSET_EV_TRACED;
        snprintf(a->role, sizeof a->role, "%s", kItemCats[ic].role);
        if (!strcmp(part, "body")) snprintf(a->name, sizeof a->name, "%s", name);
        else snprintf(a->name, sizeof a->name, "%s / %s", name, part);
        snprintf(a->group, sizeof a->group, "%s", kItemCats[ic].group);
        snprintf(a->ref, sizeof a->ref, "sm4sh item/%s/: the archive's folder of each %s", cat, kItemCats[ic].what);
        snprintf(a->note, sizeof a->note, "%s%s", a->nclips ? "its motion pack's animations are its clips" : "",
                 a->type == S4ASSET_MODEL ? "a model of the item's own folder outside model/<part>/c00 (an effect or a prop of it)" : "");
    }
}

// --- menus, Smash Run's board, the common effect models ----------------------------------------------------------------------------

static const struct { const char *prefix, *group, *role, *what; bool skip_font; } kUi[] = {
    { "ui/model/", "Menus", "menu", "a menu's 3D model (ui/model/<screen>)", false },
    { "ui/folders/", "Menus/folders", "menu", "a menu's 3D model (ui/folders/<screen>)", false },
    { "ui/result/", "Menus/results", "menu", "the results screen's 3D model (ui/result/<part>)", true },
    { "worldsmash/model/", "Smash Run", "board", "Smash Run's board and power-up models (worldsmash/model)", false },
    { "effect/common/model/", "Effects/common models", "effect", "the shared effects' models (effect/common/model)", false },
};

static void index_ui(Build *b)
{
    for (u32 i = 0; i < b->ps.n; i++) {
        const char *p = b->ps.p[i];
        if (!ends_with(p, "/model.nud")) continue;
        size_t u = 0;
        while (u < (size_t)SM_ARRAY_COUNT(kUi) && !starts(p, kUi[u].prefix)) u++;
        if (u == (size_t)SM_ARRAY_COUNT(kUi)) continue;
        if (kUi[u].skip_font && starts(p, "ui/result/font/")) continue;   // (the results' digits and letters, one model each)
        char dir[200];
        snprintf(dir, sizeof dir, "%.*s", (int)(strlen(p) - strlen("/model.nud")), p);
        const char *sl = strrchr(dir, '/');
        if (!sl) continue;
        char src[160], node[96];
        snprintf(src, sizeof src, "%.*s", (int)(sl - dir), dir);
        snprintf(node, sizeof node, "%s", sl + 1);
        if (strlen(src) >= 64 || strlen(node) >= 64) continue;
        Sm4shAsset *a = push(b);
        a->type = S4ASSET_MODEL;
        a->kind = S4ASSET_KIND_MODEL;
        a->evidence = S4ASSET_EV_INFERRED;
        snprintf(a->source, sizeof a->source, "%s", src);
        snprintf(a->node, sizeof a->node, "%s", node);
        snprintf(a->dir, sizeof a->dir, "%s", dir);
        snprintf(a->role, sizeof a->role, "%s", kUi[u].role);
        snprintf(a->name, sizeof a->name, "%s", node);
        const char *screen = src + strlen(kUi[u].prefix);
        if (screen > src + strlen(src)) screen = "";
        if (screen[0]) snprintf(a->group, sizeof a->group, "%s/%s", kUi[u].group, screen);
        else snprintf(a->group, sizeof a->group, "%s", kUi[u].group);
        snprintf(a->ref, sizeof a->ref, "inferred from its folder: %s (the menu code isn't read)", kUi[u].what);
        NudHead h;
        if (nud_head(b->fs, dir, &h)) a->nmesh = h.nmesh, free(h.bind);
    }
}

// --- the cache (JSON) --------------------------------------------------------------------------------------------------------------

static void jstr(SmWriter *w, const char *k, const char *s, bool comma)
{
    char buf[1100];
    size_t o = 0;
    o += (size_t)snprintf(buf + o, sizeof buf - o, "\"%s\":\"", k);
    for (const char *p = s; *p && o + 8 < sizeof buf; p++) {
        unsigned char c = (unsigned char)*p;
        if (c == '"' || c == '\\') buf[o++] = '\\', buf[o++] = (char)c;
        else if (c < 0x20) o += (size_t)snprintf(buf + o, sizeof buf - o, "\\u%04x", c);
        else buf[o++] = (char)c;
    }
    o += (size_t)snprintf(buf + o, sizeof buf - o, "\"%s", comma ? "," : "");
    sm_put_bytes(w, buf, o);
}

static void cat_write(const Sm4shAssetCat *c, SmWriter *w)
{
    char buf[256];
    int n = snprintf(buf, sizeof buf, "{\"version\":%u,\"mesh_ev\":[%u,%u,%u],\"assets\":[\n", CAT_VERSION, c->mesh_ev[0], c->mesh_ev[1], c->mesh_ev[2]);
    sm_put_bytes(w, buf, (size_t)n);
    for (u32 i = 0; i < c->n; i++) {
        const Sm4shAsset *e = &c->e[i];
        n = snprintf(buf, sizeof buf, "{\"type\":%u,\"kind\":%u,\"ev\":%u,\"bone\":%d,\"nclips\":%u,\"nmesh\":%u,", e->type, e->kind, e->evidence,
                     (int)e->bone, e->nclips, (unsigned)e->nmesh);
        sm_put_bytes(w, buf, (size_t)n);
        jstr(w, "source", e->source, true);
        jstr(w, "node", e->node, true);
        jstr(w, "dir", e->dir, true);
        jstr(w, "omo", e->omo, true);
        jstr(w, "role", e->role, true);
        jstr(w, "name", e->name, true);
        jstr(w, "group", e->group, true);
        jstr(w, "ref", e->ref, true);
        jstr(w, "note", e->note, false);
        sm_put_bytes(w, i + 1 < c->n ? "},\n" : "}\n", i + 1 < c->n ? 3 : 2);
    }
    sm_put_bytes(w, "]}\n", 3);
}

static void jcopy(char *dst, size_t n, const Json *o, const char *k)
{
    const Json *j = json_get(o, k);
    snprintf(dst, n, "%s", j && j->type == JSON_STR && j->str ? j->str : "");
}

static bool cat_read(Sm4shAssetCat *c, const u8 *bytes, size_t len)
{
    char *text = malloc(len + 1);
    memcpy(text, bytes, len);
    text[len] = 0;
    Json *root = json_parse(text);
    free(text);
    const Json *arr = root ? json_get(root, "assets") : NULL;
    if (!arr || arr->type != JSON_ARR || (u32)json_num(json_get(root, "version"), 0) != CAT_VERSION) {
        json_free(root);
        return false;
    }
    c->n = (u32)arr->nkids;
    c->e = calloc(c->n ? c->n : 1, sizeof *c->e);
    const Json *ev = json_get(root, "mesh_ev");
    for (int k = 0; k < 3; k++) c->mesh_ev[k] = (u32)json_num(json_at(ev, k), 0);
    for (u32 i = 0; i < c->n; i++) {
        const Json *o = json_at(arr, (int)i);
        Sm4shAsset *e = &c->e[i];
        e->type = (u8)json_num(json_get(o, "type"), 0);
        e->kind = (u8)json_num(json_get(o, "kind"), 0);
        e->evidence = (u8)json_num(json_get(o, "ev"), 2);
        e->bone = (s32)json_num(json_get(o, "bone"), -1);
        e->nclips = (u16)json_num(json_get(o, "nclips"), 0);
        e->nmesh = (u32)json_num(json_get(o, "nmesh"), 0);
        jcopy(e->source, sizeof e->source, o, "source");
        jcopy(e->node, sizeof e->node, o, "node");
        jcopy(e->dir, sizeof e->dir, o, "dir");
        jcopy(e->omo, sizeof e->omo, o, "omo");
        jcopy(e->role, sizeof e->role, o, "role");
        jcopy(e->name, sizeof e->name, o, "name");
        jcopy(e->group, sizeof e->group, o, "group");
        jcopy(e->ref, sizeof e->ref, o, "ref");
        jcopy(e->note, sizeof e->note, o, "note");
    }
    json_free(root);
    return true;
}

// The role files' identity (their names and contents), mixed into the cache key: an edited role file rebuilds.
static u64 roles_hash(const char *dir)
{
    u64 h = 0x736D3473685F726Full;
    DIR *dd = opendir(dir);
    if (!dd) return h;
    char (*names)[96] = malloc(sizeof *names * 512);
    int n = 0;
    struct dirent *de;
    while ((de = readdir(dd)) && n < 512)
        if (ends_with(de->d_name, ".roles")) snprintf(names[n++], sizeof names[0], "%s", de->d_name);
    closedir(dd);
    qsort(names, (size_t)n, sizeof *names, (int (*)(const void *, const void *))strcmp);
    for (int i = 0; i < n; i++) {
        char path[1024];
        snprintf(path, sizeof path, "%s/%s", dir, names[i]);
        FILE *f = fopen(path, "rb");
        if (!f) continue;
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        u8 *buf = malloc(sz > 0 ? (size_t)sz : 1);
        size_t got = fread(buf, 1, sz > 0 ? (size_t)sz : 0, f);
        fclose(f);
        h = sm_hash64(names[i], strlen(names[i]), h);
        h = sm_hash64(buf, got, h);
        free(buf);
    }
    free(names);
    return h;
}

static void stats(Sm4shAssetCat *c)
{
    memset(c->mesh_ev, 0, sizeof c->mesh_ev);
    for (u32 i = 0; i < c->n; i++) c->mesh_ev[c->e[i].evidence < 3 ? c->e[i].evidence : 2] += c->e[i].nmesh;
}

bool sm4sh_assets_index(Sm4shAssetCat *c, const char *roles_dir, bool use_cache, char *err, size_t errlen)
{
    memset(c, 0, sizeof *c);
    Sm4shFs *fs = sm4sh_loader_fs();
    if (!fs) {
        snprintf(err, errlen, "no Smash 4 archive open");
        return false;
    }
    f64 t0 = now_ms();
    char dir[1024];
    if (roles_dir) snprintf(dir, sizeof dir, "%s", roles_dir);
    else snprintf(dir, sizeof dir, "%s/assets/sm4sh", sm_data_dir());
    u64 rh = roles_hash(dir);
    SmCacheKey key = { "sm4sh", "assets", "catalogue", sm_cache_mix(sm4sh_source(), rh), CAT_VERSION };
    u8 *bytes = NULL;
    size_t len = 0;
    if (use_cache && sm4sh_source() && sm_cache_get(&key, &bytes, &len)) {
        bool ok = cat_read(c, bytes, len);
        free(bytes);
        if (ok) {
            c->from_cache = true;
            c->build_ms = (f32)(now_ms() - t0);
            return true;
        }
        sm4sh_assets_free(c);
    }
    Build b;
    memset(&b, 0, sizeof b);
    b.c = c;
    b.fs = fs;
    b.roles_dir = dir;
    folders_load(dir, &b.fo);
    {
        u32 n = 0;
        u8 *d = sm4sh_fs_read(fs, "ui/message/melee.msbt", &n);
        if (d) sm4sh_msbt_parse(d, n, "MmelStageN_", &b.msg);
        free(d);
    }
    sm4sh_fs_walk(fs, on_path, &b.ps);
    qsort(b.ps.p, b.ps.n, sizeof *b.ps.p, cmp_str);
    index_stages(&b);
    index_items(&b);
    index_ui(&b);
    for (u32 i = 0; i < b.ps.n; i++) free(b.ps.p[i]);
    free(b.ps.p);
    free(b.fo.f);
    sm4sh_msbt_free(&b.msg);
    stats(c);
    if (use_cache && sm4sh_source()) {
        SmWriter w = { 0 };
        cat_write(c, &w);
        sm_cache_put(&key, w.buf, w.len);
        free(w.buf);
    }
    c->build_ms = (f32)(now_ms() - t0);
    return true;
}

void sm4sh_assets_free(Sm4shAssetCat *c)
{
    free(c->e);
    memset(c, 0, sizeof *c);
}

s32 sm4sh_assets_find(const Sm4shAssetCat *c, const char *node_id)
{
    const char *hash = strchr(node_id, '#');
    if (!hash) return -1;
    size_t fl = (size_t)(hash - node_id);
    for (u32 i = 0; i < c->n; i++)
        if (strlen(c->e[i].source) == fl && !strncmp(c->e[i].source, node_id, fl) && !strcmp(c->e[i].node, hash + 1)) return (s32)i;
    return -1;
}
