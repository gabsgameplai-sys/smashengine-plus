// ult_fighter.c — see ult_fighter.h.
#include "ult_fighter.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool load_prc(UltFs *fs, const char *path, UltPrc *out, char *err, size_t errlen)
{
    u32 n;
    u8 *b = ult_fs_read(fs, path, &n);
    if (!b) { snprintf(err, errlen, "%s: not found", path); return false; }
    char e[128];
    bool ok = ult_prc_parse(b, n, out, e, sizeof e);
    free(b);
    if (!ok) snprintf(err, errlen, "%s: %s", path, e);
    return ok;
}

bool ult_game_open(UltGame *g, UltFs *fs, const char *labels_dir)
{
    memset(g, 0, sizeof *g);
    g->fs = fs;
    g->labels = ult_labels_new();
    if (labels_dir) ult_labels_load_dir(g->labels, labels_dir);
    // Names the importer relies on are hashed here, so they resolve with or without the lists.
    static const char *const kOwn[] = { "fighter_param_table", "fighter_kind", "motion" };
    for (int i = 0; i < SM_ARRAY_COUNT(kOwn); i++) ult_labels_add(g->labels, kOwn[i]);
    ult_labels_seal(g->labels);   // (the names guessed from here on are kept apart: ult_label_base)
    const char *paths[] = { "fighter/common/param/fighter_param.prc", "fighter/common/param/common.prc", "fighter/common/param/fighter_param_thrown.prc" };
    ult_fs_fetch(fs, paths, 3);
    if (!load_prc(fs, paths[0], &g->fighter_param, g->err, sizeof g->err)) return false;
    if (!load_prc(fs, paths[1], &g->common, g->err, sizeof g->err)) return false;
    g->table = ult_prc_getn(&g->fighter_param.root, "fighter_param_table");
    if (!g->table || g->table->type != ULT_P_LIST) { snprintf(g->err, sizeof g->err, "no fighter_param_table"); return false; }
    // the thrown fighters' model constraint offsets (claim ult.grab.thrown-table); a missing file leaves the table off
    char terr[128];
    if (load_prc(fs, paths[2], &g->thrown, terr, sizeof terr)) {
        g->thrown_table = ult_prc_getn(&g->thrown.root, "fighter_param_thrown_table");
        if (g->thrown_table && g->thrown_table->type != ULT_P_LIST) g->thrown_table = NULL;
    }
    return true;
}

bool ult_game_thrown_offset(const UltGame *g, s32 thrower_kind, s32 victim_kind, f32 out[4][3])
{
    if (!g->thrown_table || thrower_kind < 0 || victim_kind < 0) return false;
    const UltParam *tk = ult_prc_getn(ult_prc_at(g->table, (u32)thrower_kind), "fighter_kind");
    const UltParam *vk = ult_prc_getn(ult_prc_at(g->table, (u32)victim_kind), "fighter_kind");
    if (!tk || tk->type != ULT_P_HASH || !vk || vk->type != ULT_P_HASH) return false;
    // the table's lists run in FIGHTER_KIND order (Dark Samus 4, Yoshi 5, Kirby 6, Fox 7: not fighter_param_table's rows, which have no slot for Dark Samus there): the victim's place is its
    // fighter_kind's position among the table's own structs
    u32 vi = g->thrown_table->n;
    for (u32 i = 0; i < g->thrown_table->n; i++) {
        const UltParam *k = ult_prc_getn(ult_prc_at(g->thrown_table, i), "fighter_kind");
        if (k && k->type == ULT_P_HASH && k->h == vk->h) { vi = i; break; }
    }
    if (vi >= g->thrown_table->n) return false;
    static const char *const kList[4] = { "offset_f", "offset_b", "offset_hi", "offset_lw" };
    for (u32 i = 0; i < g->thrown_table->n; i++) {
        const UltParam *e = ult_prc_at(g->thrown_table, i);
        const UltParam *k = ult_prc_getn(e, "fighter_kind");
        if (!k || k->type != ULT_P_HASH || k->h != tk->h) continue;
        for (int d = 0; d < 4; d++) {
            const UltParam *l = ult_prc_getn(e, kList[d]);
            for (int q = 0; q < 3; q++) {
                const UltParam *f = l && l->type == ULT_P_LIST ? ult_prc_at(l, vi * 3u + (u32)q) : NULL;
                out[d][q] = f ? ult_prc_num(f) : 0.0F;
            }
        }
        return true;
    }
    return false;
}

// ref: FighterParamAccessor2::demon_special_lw_offset(victim kind) (fighter_param_thrown.prc, the list demon_special_lw: x, y, z for each victim in the thrown table's order): where Kazuya's Demon
// Slayer and Rage Drive hold the victim in the thrower's node frame (claim ult.demon.dive-hold)
bool ult_game_demon_lw_offset(const UltGame *g, s32 victim_kind, f32 out[3])
{
    if (!g->thrown_table || victim_kind < 0) return false;
    const UltParam *vk = ult_prc_getn(ult_prc_at(g->table, (u32)victim_kind), "fighter_kind");
    const UltParam *l = ult_prc_getn(&g->thrown.root, "demon_special_lw");
    if (!vk || vk->type != ULT_P_HASH || !l || l->type != ULT_P_LIST) return false;
    for (u32 i = 0; i < g->thrown_table->n; i++) {
        const UltParam *k = ult_prc_getn(ult_prc_at(g->thrown_table, i), "fighter_kind");
        if (!k || k->type != ULT_P_HASH || k->h != vk->h) continue;
        for (int q = 0; q < 3; q++) {
            const UltParam *f = i * 3u + (u32)q < l->n ? ult_prc_at(l, i * 3u + (u32)q) : NULL;
            out[q] = f ? ult_prc_num(f) : 0.0F;
        }
        return true;
    }
    return false;
}

void ult_game_close(UltGame *g)
{
    ult_prc_free(&g->fighter_param);
    ult_prc_free(&g->common);
    ult_prc_free(&g->thrown);
    ult_labels_free(g->labels);
    memset(g, 0, sizeof *g);
}

u32 ult_game_nkinds(const UltGame *g) { return g->table ? g->table->n : 0; }

const char *ult_game_kind_name(const UltGame *g, u32 i)
{
    const UltParam *e = ult_prc_at(g->table, i);
    const UltParam *k = ult_prc_getn(e, "fighter_kind");
    const char *s = k && k->type == ULT_P_HASH ? ult_label(g->labels, k->h) : NULL;
    return s && !strncmp(s, "fighter_kind_", 13) ? s + 13 : NULL;
}

// The animation's core name: "a00wait1.nuanmb" -> "wait1" (a letter, two digits, the name).
static bool anim_core(const char *file, char *out, size_t n)
{
    size_t len = strlen(file);
    if (len < 11 || strcmp(file + len - 7, ".nuanmb") || !(file[1] >= '0' && file[1] <= '9')) return false;
    snprintf(out, n, "%.*s", (int)(len - 10), file + 3);
    return true;
}

// Every way of putting '_' between the characters of `core` (up to 16 places): the motion-kind
// names are the animation names with underscores ("jumpfmini" -> "jump_f_mini").
static bool guess_underscores(const char *core, u64 want, char *out, size_t n)
{
    size_t len = strlen(core);
    if (len < 2 || len > 17 || len + len > n) return false;
    u32 gaps = (u32)len - 1;
    for (u32 mask = 0; mask < (1u << gaps); mask++) {
        size_t k = 0;
        for (size_t i = 0; i < len; i++) {
            out[k++] = core[i];
            if (i < gaps && (mask >> i & 1)) out[k++] = '_';
        }
        out[k] = 0;
        if (ult_hash40_n(out, k) == want) return true;
    }
    return false;
}

u32 ult_fighter_guess_labels(UltFighter *f)
{
    UltLabels *l = f->game->labels;
    u32 added = 0;
    static const char *const kPrefix[] = { "game_", "effect_", "sound_", "expression_" };
    ult_labels_add(l, "dummy");
    for (u32 i = 0; i < f->motions.n; i++) {
        const UltMotion *m = &f->motions.m[i];
        for (u32 k = 0; k < m->nanims; k++) {
            const char *file = ult_label(l, m->anim[k]);
            char core[64], cand[96];
            if (!file || !anim_core(file, core, sizeof core)) continue;
            for (int p = 0; p < SM_ARRAY_COUNT(kPrefix); p++) {
                snprintf(cand, sizeof cand, "%s%s", kPrefix[p], core);
                u64 h = ult_hash40(cand);
                bool used = h == m->game_script;
                for (u32 s = 0; s < m->nscripts; s++) used |= h == m->script[s];
                if (used && !ult_label(l, h)) ult_labels_add(l, cand), added++;
            }
            if (!ult_label(l, m->kind) && guess_underscores(core, m->kind, cand, sizeof cand)) ult_labels_add(l, cand), added++;
        }
    }
    return added;
}

// The Mii DLC costumes offered after the eight plain ones (costume 8 + i): the outfit's folder (the man's version, colour c00) and
// its headgear (miihat/<hat>/model/body/c00, NULL none), picked for how recognisable they are and how strong their shapes read.
// The outfits are in the game's files; the choice of which to offer is ours (claim ult.mii.dlc-costumes).
typedef struct MiiDlc { const char *outfit, *hat, *label; } MiiDlc;
static const MiiDlc kMiiDlcBrawler[] = { { "b_cfalcon_m", "captainfalcon", "FALCON" }, { "b_kingkrool_m", "kingkrool", "K. ROOL" }, { "b_toad_m", "toad", "TOAD" } };
static const MiiDlc kMiiDlcSword[] = { { "b_link_m", "link", "LINK" }, { "b_chrom_m", "chrom", "CHROM" }, { "b_dante_m", NULL, "DANTE" } };
static const MiiDlc kMiiDlcGunner[] = { { "b_sans_m", NULL, "SANS" }, { "b_geno_m", NULL, "GENO" }, { "b_starfox_m", "starfox", "STAR FOX" }, { "b_samus_f", "samus", "SAMUS" } };

static s32 mii_class(const char *fighter)
{
    return !strcmp(fighter, "miifighter") ? 0 : !strcmp(fighter, "miiswordsman") ? 1 : !strcmp(fighter, "miigunner") ? 2 : -1;
}

static const MiiDlc *mii_dlc(s32 cls, s32 *n)
{
    *n = cls == 0 ? (s32)SM_ARRAY_COUNT(kMiiDlcBrawler) : cls == 1 ? (s32)SM_ARRAY_COUNT(kMiiDlcSword) : (s32)SM_ARRAY_COUNT(kMiiDlcGunner);
    return cls == 0 ? kMiiDlcBrawler : cls == 1 ? kMiiDlcSword : kMiiDlcGunner;
}

s32 ult_mii_costume_count(const char *fighter)
{
    s32 cls = mii_class(fighter), n = 0;
    if (cls < 0) return 0;
    mii_dlc(cls, &n);
    return 8 + n;
}

static const MiiDlc *mii_dlc_of(const char *fighter, s32 costume)
{
    s32 cls = mii_class(fighter), n = 0;
    if (cls < 0 || costume < 8) return NULL;
    const MiiDlc *t = mii_dlc(cls, &n);
    return costume - 8 < n ? &t[costume - 8] : NULL;
}

const char *ult_mii_costume_label(const char *fighter, s32 costume)
{
    const MiiDlc *d = mii_dlc_of(fighter, costume);
    return d ? d->label : NULL;
}

bool ult_mii_hat(const char *fighter, s32 costume, char *hat, size_t n)
{
    const MiiDlc *d = mii_dlc_of(fighter, costume);
    if (!d || !d->hat) return false;
    snprintf(hat, n, "%s", d->hat);
    return true;
}

bool ult_mii_outfit(const char *fighter, s32 costume, char *part, size_t n, s32 *colour)
{
    static const char *const kMii[3][2] = { { "miifighter", "normalfighter" }, { "miiswordsman", "normalswordman" },
                                            { "miigunner", "normalgunner" } };
    for (int i = 0; i < 3; i++)
        if (!strcmp(fighter, kMii[i][0])) {
            if (costume < 0) costume = 0;
            const MiiDlc *d = mii_dlc_of(fighter, costume);
            if (d) {
                snprintf(part, n, "%s", d->outfit);
                *colour = 0;
                return true;
            }
            if (costume >= 8) costume &= 7;   // (a costume past the offered ones: the plain outfits again)
            snprintf(part, n, "b_%s_%c", kMii[i][1], (costume & 1) ? 'f' : 'm');
            *colour = (costume >> 1) % 12;
            return true;
        }
    return false;
}

bool ult_fighter_load(const UltGame *g, const char *name, UltFighter *f)
{
    memset(f, 0, sizeof *f);
    f->game = g;
    f->kind = -1;
    f->skel.trans = f->skel.top = -1;
    snprintf(f->name, sizeof f->name, "%s", name);
    // "item:<kind>": an item's motions and skeleton (item/<kind>/{motion,model}/body/c00; render side: Link's bomb spins in its "throw" motion, PB-NOTES,
    // claim ult.link.bomb-spin); no fighter_param_table entry, no vl.prc
    if (!strncmp(name, "item:", 5)) {
        char p[2][160];
        snprintf(f->motion_dir, sizeof f->motion_dir, "item/%s/motion/body/c00", name + 5);
        snprintf(p[0], sizeof p[0], "%s/motion_list.bin", f->motion_dir);
        snprintf(p[1], sizeof p[1], "item/%s/model/body/c00/model.nusktb", name + 5);
        const char *req[2] = { p[0], p[1] };
        ult_fs_fetch(g->fs, req, 2);
        char e[128];
        u32 n;
        u8 *b = ult_fs_read(g->fs, p[0], &n);
        if (b) {
            f->have_motions = ult_motion_list_parse(b, n, &f->motions, e, sizeof e);
            free(b);
        }
        b = ult_fs_read(g->fs, p[1], &n);
        if (b) {
            f->have_skel = ult_skeleton_load(b, n, &f->skel, e, sizeof e);
            free(b);
        }
        return f->have_motions;
    }
    // "<fighter>/<part>": an article with a model and motions of its own under the fighter's folder
    // (Rosalina's Luma: fighter/rosetta/{model,motion}/tico/c00), the fighter's params and vl.prc
    char base[48], part[48] = "body";
    snprintf(base, sizeof base, "%s", name);
    char *slash = strchr(base, '/');
    if (slash) {
        *slash = 0;
        snprintf(part, sizeof part, "%s", slash + 1);
    }
    name = base;
    char kind[80];
    snprintf(kind, sizeof kind, "fighter_kind_%s", name);
    u64 kh = ult_hash40(kind);
    for (u32 i = 0; i < ult_game_nkinds(g); i++) {
        const UltParam *k = ult_prc_getn(ult_prc_at(g->table, i), "fighter_kind");
        if (k && k->type == ULT_P_HASH && k->h == kh) { f->kind = (s32)i; f->fp = ult_prc_at(g->table, i); break; }
    }
    // (an article of a folder with no fighter of its own: the Pokemon Trainer's fighter/ptrainer/{model,motion}/ptrainer, drawn behind his Pokemon,
    // Pyra's and Mythra's Rex in fighter/element/{model,motion}/diver (claim ult.element.diver-folder); no params)
    if (f->kind < 0 && !(slash && (!strcmp(name, "ptrainer") || !strcmp(name, "element")))) { snprintf(f->err, sizeof f->err, "%s: no fighter_param_table entry", name); return false; }
    snprintf(f->motion_dir, sizeof f->motion_dir, "fighter/%s/motion/%s/c00", name, part);
    char p[3][160];
    snprintf(p[0], sizeof p[0], "fighter/%s/param/vl.prc", name);
    snprintf(p[1], sizeof p[1], "%s/motion_list.bin", f->motion_dir);
    snprintf(p[2], sizeof p[2], "fighter/%s/model/%s/c00/model.nusktb", name, part);
    char outfit[48];
    s32 colour;
    if (!strcmp(part, "body") && ult_mii_outfit(name, 0, outfit, sizeof outfit, &colour))   // (the man's default outfit's)
        snprintf(p[2], sizeof p[2], "fighter/%s/model/%s/c00/model.nusktb", name, outfit);
    const char *req[3] = { p[0], p[1], p[2] };
    ult_fs_fetch(g->fs, req, 3);
    char e[128];
    f->have_vl = load_prc(g->fs, p[0], &f->vl, e, sizeof e);
    u32 n;
    u8 *b = ult_fs_read(g->fs, p[1], &n);
    if (b) {
        f->have_motions = ult_motion_list_parse(b, n, &f->motions, e, sizeof e);
        if (!f->have_motions) snprintf(f->err, sizeof f->err, "%s: %s", p[1], e);
        else ult_fighter_guess_labels(f);
        free(b);
    }
    b = ult_fs_read(g->fs, p[2], &n);
    if (b) {
        f->have_skel = ult_skeleton_load(b, n, &f->skel, e, sizeof e);
        if (!f->have_skel) snprintf(f->err, sizeof f->err, "%s: %s", p[2], e);
        free(b);
    }
    return true;
}

void ult_fighter_free(UltFighter *f)
{
    if (f->have_vl) ult_prc_free(&f->vl);
    ult_motion_list_free(&f->motions);
    if (f->have_skel) ult_skeleton_free(&f->skel);
    memset(f, 0, sizeof *f);
}

const UltParam *ult_fighter_param(const UltFighter *f, const char *name) { return ult_prc_getn(f->fp, name); }
f32 ult_fighter_paramf(const UltFighter *f, const char *name) { return ult_prc_num(ult_fighter_param(f, name)); }

s32 ult_fighter_motion(const UltFighter *f, const char *s)
{
    char *end;
    long k = strtol(s, &end, 0);
    if (*s && !*end) return k >= 0 && (u32)k < f->motions.n ? (s32)k : -1;
    u64 h = ult_hash40(s);
    for (u32 i = 0; i < f->motions.n; i++)
        if (f->motions.m[i].kind == h) return (s32)i;
    return -1;
}

bool ult_fighter_anim_path(const UltFighter *f, u32 motion, u32 k, char *out, size_t n)
{
    if (motion >= f->motions.n || k >= f->motions.m[motion].nanims) return false;
    u64 h = f->motions.m[motion].anim[k];
    const char *lab = ult_label(f->game->labels, h);
    if (lab) snprintf(out, n, "%s/%s", f->motion_dir, lab);
    else snprintf(out, n, "%s/#0x%010llx", f->motion_dir, (unsigned long long)h);
    return true;
}

u32 ult_fighter_fetch_anims(UltFighter *f)
{
    u32 cap = f->motions.n * ULT_MAX_ANIMS + 1, np = 0;
    char (*buf)[192] = malloc(sizeof *buf * cap);
    const char **req = malloc(sizeof *req * cap);
    for (u32 m = 0; m < f->motions.n; m++)
        for (u32 k = 0; k < f->motions.m[m].nanims; k++) {
            ult_fighter_anim_path(f, m, k, buf[np], sizeof buf[np]);
            bool dup = false;
            for (u32 j = 0; j < np && !dup; j++) dup = !strcmp(buf[j], buf[np]);
            if (!dup) req[np] = buf[np], np++;
        }
    u32 have = ult_fs_fetch(f->game->fs, req, np);
    free(req);
    free(buf);
    return have;
}

u8 *ult_fighter_read_anim(const UltFighter *f, u32 motion, u32 k, u32 *size)
{
    char path[192];
    if (!ult_fighter_anim_path(f, motion, k, path, sizeof path)) return NULL;
    return ult_fs_read(f->game->fs, path, size);
}

const Clip *ult_fighter_clip(UltFighter *f, u32 motion, UltClipInfo *info, UltAnim *anim_out)
{
    char path[192], e[128];
    if (!ult_fighter_anim_path(f, motion, 0, path, sizeof path)) return NULL;
    u32 n;
    u8 *b = ult_fighter_read_anim(f, motion, 0, &n);
    if (!b) return NULL;
    UltAnim a;
    bool ok = ult_anim_parse(b, n, f->have_skel ? &f->skel : NULL, &a, e, sizeof e);
    free(b);
    if (!ok) { snprintf(f->err, sizeof f->err, "%s: %s", path, e); return NULL; }
    // the clip's name: the lists' label of the motion, else its hash (not a guessed name: those depend on which fighters were
    // loaded before, and the name is part of the match assets' hash)
    char hb[32];
    const char *nm = ult_label_base(f->game->labels, f->motions.m[motion].kind);
    if (!nm) snprintf(hb, sizeof hb, "0x%010llx", (unsigned long long)f->motions.m[motion].kind), nm = hb;
    const Clip *c = ult_clip_build(&a, nm, (f->motions.m[motion].flags & ULT_MF_LOOP) != 0, info);
    if (anim_out) *anim_out = a;
    else ult_anim_free(&a);
    return c;
}
