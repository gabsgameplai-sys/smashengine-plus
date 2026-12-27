// sm4sh_fighter.c — see sm4sh_fighter.h.
#include "sm4sh_fighter.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm4sh_fighters.h"

const char *const kSm4shAcmdCategory[SM4SH_ACMD_NCAT] = { "game", "effect", "sound", "expression" };

static u8 *rd(Sm4shFs *fs, const char *fmt, const char *name, u32 *n)
{
    char path[512];
    snprintf(path, sizeof path, fmt, name);
    return sm4sh_fs_read(fs, path, n);
}

const Sm4shKinds *sm4sh_fs_kinds(Sm4shFs *fs)
{
    u32 n;
    u8 *b = sm4sh_fs_read(fs, "param/fighter/fighter_param.bin", &n);
    Sm4shParams p;
    const Sm4shKinds *k = NULL;
    if (b && sm4sh_params_parse(b, n, &p)) {
        if (p.ngroups == 1) k = sm4sh_kinds_for(p.g[0].count);
        sm4sh_params_free(&p);
    }
    free(b);
    return k;
}

bool sm4sh_fighter_load(Sm4shFs *fs, const char *name, Sm4shFighter *f)
{
    memset(f, 0, sizeof *f);
    // "<fighter>/<part>": an article with a model, motions and scripts of its own under the fighter's
    // folder (Rosalina's Luma: model/tico/c00, motion/tico/main.pac, script/animcmd/weapon/tico), the
    // fighter's params and vl
    char base[48];
    snprintf(base, sizeof base, "%s", name);
    char *slash = strchr(base, '/');
    const char *part = NULL;
    if (slash) *slash = 0, part = slash + 1;
    name = base;
    u32 n;
    u8 *b = sm4sh_fs_read(fs, "param/fighter/fighter_param.bin", &n);
    bool ok = b && sm4sh_params_parse(b, n, &f->fp) && f->fp.ngroups == 1;
    free(b);
    if (!ok) { snprintf(f->err, sizeof f->err, "param/fighter/fighter_param.bin missing or malformed"); return false; }
    // The kind table follows the build: fighter_param.bin has one entry per kind.
    f->kinds = sm4sh_kinds_for(f->fp.g[0].count);
    if (!f->kinds) { snprintf(f->err, sizeof f->err, "fighter_param.bin has %d entries (known: 58 = v16, 65 = 1.1.7)", f->fp.g[0].count); return false; }
    f->kind = sm4sh_kind_by_name(f->kinds, name);
    if (f->kind < 0) { snprintf(f->err, sizeof f->err, "unknown fighter %s in %s", name, f->kinds->version); return false; }
    f->name = f->kinds->names[f->kind];
    b = rd(fs, "param/fighter/fighter_param_vl_%s.bin", name, &n);
    f->have_vl = b && sm4sh_params_parse(b, n, &f->vl);
    free(b);
    char anim[48], model[48], mot[48];   // the part's folders (or the body's)
    snprintf(anim, sizeof anim, part ? "weapon/%s" : "body", part);
    snprintf(model, sizeof model, "%s", part ? part : "body");
    snprintf(mot, sizeof mot, "%s", part ? part : "body");
    char fmt0[160];
    snprintf(fmt0, sizeof fmt0, "fighter/%%s/script/animcmd/%s/motion.mtable", anim);
    f->mtable_bytes = rd(fs, fmt0, name, &f->mtable_size);
    snprintf(fmt0, sizeof fmt0, "fighter/%%s/motion/%s/main.pac", mot);
    f->pac_bytes = rd(fs, fmt0, name, &f->pac_size);
    snprintf(fmt0, sizeof fmt0, "fighter/%%s/model/%s/c00/model.vbn", model);
    f->vbn_bytes = rd(fs, fmt0, name, &f->vbn_size);
    snprintf(fmt0, sizeof fmt0, "fighter/%%s/model/%s/c00/model.jtb", model);
    f->jtb_bytes = rd(fs, fmt0, name, &f->jtb_size);
    if (!part) f->ik_bytes = rd(fs, "fighter/%s/model/body/c00/model.ik", name, &f->ik_size);
    for (int c = 0; c < SM4SH_ACMD_NCAT; c++) {
        char fmt[128];
        snprintf(fmt, sizeof fmt, "fighter/%%s/script/animcmd/%s/%s.bin", anim, kSm4shAcmdCategory[c]);
        f->acmd_bytes[c] = rd(fs, fmt, name, &f->acmd_size[c]);
        f->have_acmd[c] = f->acmd_bytes[c] && sm4sh_acmd_open(f->acmd_bytes[c], f->acmd_size[c], &f->acmd[c]);
        char path[128];
        snprintf(path, sizeof path, "fighter/common/script/animcmd/%s.bin", kSm4shAcmdCategory[c]);
        f->common_bytes[c] = sm4sh_fs_read(fs, path, &f->common_size[c]);
        f->have_common[c] = f->common_bytes[c] && sm4sh_acmd_open(f->common_bytes[c], f->common_size[c], &f->common[c]);
    }
    if (!f->mtable_bytes || !f->pac_bytes || !sm4sh_pack_parse(f->pac_bytes, f->pac_size, &f->pac)) {
        snprintf(f->err, sizeof f->err, "%s: motion.mtable or motion/body/main.pac missing", name);
        return false;
    }
    f->have_skel = f->vbn_bytes && sm4sh_skeleton_load(f->vbn_bytes, f->vbn_size, &f->skel);
    // The part packs (claim sm4sh.anim.parts): each motion also plays the animation of its name from
    // these, on the joints main.pac's doesn't animate (Fox's tail from foxpt1.pac).
    // (a part has none)
    // The entrance's (motion/bodyentry) part packs too, for its own motions' names.
    // (<name>sw1 / sw2: the swing bones' animations per motion, a skirt in sw1 and the hair in sw2 for Peach: her SWG_Bhair0..2 move with every
    // motion from sw2, which was not loaded before PB-W-S4-PEACH; Link, Lucina, Palutena, Ryu and Zelda ship one too; claim sm4sh.anim.swing-packs)
    // (pt3, and the entrance's pt2 / pt3: Duck Hunt's duck in his entrance, held up by the dog in Cemu's frames, rides bodyentry/duckhuntpt2-3;
    // 17 fighters ship an entrance pt2, Donkey Kong, Duck Hunt, Charizard, Pikachu and Yoshi a pt3; none was loaded before S4-ENTRY1)
    static const char *const kParts[] = { "fighter/%s/motion/body/%spt1.pac", "fighter/%s/motion/body/%spt2.pac",
                                          "fighter/%s/motion/body/%spt3.pac",
                                          "fighter/%s/motion/body/%ssw1.pac", "fighter/%s/motion/body/%ssw2.pac",
                                          "fighter/%s/motion/body/lhand.pac", "fighter/%s/motion/body/rhand.pac",
                                          "fighter/%s/motion/bodyentry/%spt1.pac", "fighter/%s/motion/bodyentry/%spt2.pac",
                                          "fighter/%s/motion/bodyentry/%spt3.pac", "fighter/%s/motion/bodyentry/%ssw1.pac",
                                          "fighter/%s/motion/bodyentry/%ssw2.pac", "fighter/%s/motion/bodyentry/lhand.pac",
                                          "fighter/%s/motion/bodyentry/rhand.pac" };
    for (u32 i = 0; !part && i < SM_ARRAY_COUNT(kParts) && f->nparts < SM_ARRAY_COUNT(f->part); i++) {
        char path[256];
        snprintf(path, sizeof path, kParts[i], name, name);
        u32 pn;
        u8 *pb = sm4sh_fs_read(fs, path, &pn);
        if (!pb) continue;
        if (!sm4sh_pack_parse(pb, pn, &f->part[f->nparts])) { free(pb); continue; }
        f->part_bytes[f->nparts++] = pb;
    }
    u32 vl_rows = 0;
    if (!part && f->have_vl && f->vl.ngroups && f->vl.g[0].per_entry == 6) {
        const Sm4shParamGroup *g = &f->vl.g[0];
        vl_rows = (u32)g->count;
        f->vl_rows = malloc(6u * (vl_rows ? vl_rows : 1));
        for (u32 i = 0; i < 6u * vl_rows; i++) f->vl_rows[i] = (u8)g->v[i].i;
    }
    sm4sh_motions_build(&f->motions, f->mtable_bytes, f->mtable_size, &f->pac, f->vl_rows, vl_rows);
    // Kirby's copies (claim sm4sh.kirby.copy-motions): each fighter kind with a motion/<kind>body/main.pac of his names the
    // motions "<kind><animation>" still unnamed (motion.mtable hashes FoxSpecialNStart for kind 799) and animates them from it.
    for (int k = 0; !part && k < f->kinds->n; k++) {
        const char *kn = f->kinds->names[k];
        char path[160];
        snprintf(path, sizeof path, "fighter/%s/motion/%sbody/main.pac", name, kn);
        if (!kn || !kn[0] || !sm4sh_fs_exists(fs, path)) continue;
        u32 pn;
        u8 *pb = sm4sh_fs_read(fs, path, &pn);
        Sm4shPack pk;
        if (!pb || !sm4sh_pack_parse(pb, pn, &pk)) { free(pb); continue; }
        f->copy = realloc(f->copy, sizeof *f->copy * (f->ncopy + 1));
        struct Sm4shCopyPack *cp = &f->copy[f->ncopy];
        memset(cp, 0, sizeof *cp);
        cp->bytes = pb, cp->pac = pk;
        snprintf(cp->kind, sizeof cp->kind, "%s", kn);
        for (int q = 1; q <= 2; q++) {
            snprintf(path, sizeof path, "fighter/%s/motion/%sbody/%spt%d.pac", name, kn, name, q);
            u8 *qb = sm4sh_fs_read(fs, path, &pn);
            if (qb && sm4sh_pack_parse(qb, pn, &cp->part[cp->nparts])) cp->part_bytes[cp->nparts++] = qb;
            else free(qb);
        }
        f->ncopy++;
        char pre[32];   // (the name as the game's file spells it starts with a capital: FoxSpecialNStart; the hash is of the lower case)
        snprintf(pre, sizeof pre, "%s", kn);
        pre[0] = (char)toupper((unsigned char)pre[0]);
        sm4sh_motions_fill_copy(&f->motions, &cp->pac, pre, (u8)f->ncopy);
    }
    // The entrance (EntryR / EntryL, the match start's ENTRY: sm4sh_game.c entry) animates from its own pack.
    if (!part) {
        f->entry_bytes = rd(fs, "fighter/%s/motion/bodyentry/main.pac", name, &n);
        f->have_entry = f->entry_bytes && sm4sh_pack_parse(f->entry_bytes, n, &f->entry_pac);
        if (f->have_entry) sm4sh_motions_fill(&f->motions, &f->entry_pac);
    }
    return true;
}

void sm4sh_fighter_free(Sm4shFighter *f)
{
    sm4sh_params_free(&f->fp);
    sm4sh_params_free(&f->vl);
    free(f->mtable_bytes);
    free(f->pac_bytes);
    free(f->vbn_bytes);
    free(f->jtb_bytes);
    free(f->ik_bytes);
    for (int c = 0; c < SM4SH_ACMD_NCAT; c++) free(f->acmd_bytes[c]), free(f->common_bytes[c]);
    sm4sh_pack_free(&f->pac);
    for (u32 i = 0; i < f->nparts; i++) sm4sh_pack_free(&f->part[i]), free(f->part_bytes[i]);
    for (u32 i = 0; i < f->ncopy; i++) {
        struct Sm4shCopyPack *cp = &f->copy[i];
        sm4sh_pack_free(&cp->pac), free(cp->bytes);
        for (u32 q = 0; q < cp->nparts; q++) sm4sh_pack_free(&cp->part[q]), free(cp->part_bytes[q]);
    }
    free(f->copy);
    if (f->have_entry) sm4sh_pack_free(&f->entry_pac);
    free(f->entry_bytes);
    if (f->have_skel) sm4sh_skeleton_free(&f->skel);
    sm4sh_motions_free(&f->motions);
    free(f->vl_rows);
    memset(f, 0, sizeof *f);
}

const Sm4shParamValue *sm4sh_fighter_param(const Sm4shFighter *f, u32 field)
{
    return sm4sh_param_at(&f->fp, 0, (u32)f->kind, field);
}

f32 sm4sh_fighter_paramf(const Sm4shFighter *f, u32 field)
{
    const Sm4shParamValue *v = sm4sh_fighter_param(f, field);
    return v ? (f32)sm4sh_param_num(v) : 0.0F;
}

const Script *sm4sh_fighter_script(const Sm4shFighter *f, int cat, u32 hash, const char *name, Sm4shScriptDiag *diag)
{
    if (cat < 0 || cat >= SM4SH_ACMD_NCAT || !f->have_acmd[cat]) return NULL;
    return sm4sh_script_translate(&f->acmd[cat], f->have_common[cat] ? &f->common[cat] : NULL, hash, name, diag);
}

const Clip *sm4sh_fighter_clip(const Sm4shFighter *f, u32 kind, Sm4shClipInfo *info)
{
    if (kind >= f->motions.n || !f->motions.m[kind].omo) return NULL;
    const Sm4shMotion *m = &f->motions.m[kind];
    // vl flag byte 0: 0 = the motion loops (Wait1, Run, SquatWait1), 1 = it doesn't (Dash, Turn,
    // JumpSquat, JumpFront): claim sm4sh.fmt.vl-motion.
    bool loops = m->have_vl ? m->vl[0] == 0 : false;
    const Clip *c = sm4sh_clip_load(m->omo->data, m->omo->size, f->have_skel ? &f->skel : NULL, m->name, loops, info);
    // (a copy's motion takes its parts from its own pack's: Kirby's own SpecialNStart is the inhale's)
    const struct Sm4shCopyPack *cp = m->pack && m->pack <= f->ncopy ? &f->copy[m->pack - 1] : NULL;
    const Sm4shPack *parts = cp ? cp->part : f->part;
    const u32 nparts = cp ? cp->nparts : f->nparts;
    for (u32 i = 0; c && f->have_skel && i < nparts; i++) {
        const Sm4shPackEntry *pe = sm4sh_pack_find_anim(&parts[i], m->anim);
        if (pe) c = sm4sh_clip_merge(c, sm4sh_clip_load(pe->data, pe->size, &f->skel, m->name, loops, NULL));
    }
    return c;
}
