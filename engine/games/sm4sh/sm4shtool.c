// sm4shtool — inspect Smash 4 (Wii U) data through the importer.
//   sm4shtool IMG info                      partition, title version, archive counts
//   sm4shtool IMG disc [FILTER]             the disc's own files (code/, content/, meta/)
//   sm4shtool IMG ls [FILTER]               the resource archive's files (paths under data/)
//   sm4shtool IMG extract PATH OUT          write one archive file to OUT (may be inside or outside the repo)
//   sm4shtool IMG params NAME|common        a fighter's fighter_param.bin entry, or
//                                           fighter_param_common.bin, with community labels
//   sm4shtool IMG vl NAME                   fighter_param_vl_<NAME>.bin groups
//   sm4shtool IMG skeleton NAME             model.vbn bones (index, parent, id, rest pose)
//   sm4shtool IMG motions NAME              motion kinds: mtable hash, name, animation, frames,
//                                           vl entry, which categories have a script
//   sm4shtool IMG clip NAME MOTION [JOINT]  decode a motion's animation; JOINT's translation per
//                                           frame (default TransN, the root-motion bone)
//   sm4shtool IMG aclip NAME ARTICLE [JOINT] an article's (weapon's) animations: each one's frames and the
//                                           joints it moves; JOINT's translation and scale per frame
//   sm4shtool IMG script NAME MOTION [CAT]  a motion's ACMD script (CAT game|effect|sound|expression)
//                                           as core IR
//   sm4shtool IMG scripts [NAME]            translate every script of one fighter (or all);
//                                           report problems and op counts
//   sm4shtool IMG conds                     census of the ACMD test commands (with the condition that reads each)
//   sm4shtool IMG stage [FOLDER]            a stage's collision as core Stage lines (default
//                                           End_f = Final Destination), points, blast zone
//   sm4shtool IMG check                     compare imported data with values the Cemu probe
//                                           logged (tests/sm4sh/movement_{mario,fox}.txt; the
//                                           same on v16 and 1.1.7) and check the kind table
//   sm4shtool IMG readall [FILTER]          read and decompress every archive file (format check)
//   sm4shtool IMG source PATH               where a file's bytes come from (ls, patch pack/file)
// IMG is a .wua (Cemu archive: base game + update + DLC) or a folder of extracted titles
// (sm4sh_disc.h). With an update title the archive is the updated one (1.1.7 =
// v304). MOTION is a kind number (0x19 or 25) or a motion name (JumpFront).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm4sh_script.h"
#include "gen/sm4sh_acmd.h"
#include "gen/sm4sh_param_labels.h"
#include "sm_be.h"
#include "sm4sh_disc.h"
#include "sm4sh_fighter.h"
#include "sm4sh_fighters.h"
#include "sm4sh_fs.h"
#include "sm4sh_stage.h"

typedef struct Ctx {
    Sm4shDisc *disc;
    Sm4shFs *fs;
} Ctx;

static void print_disc(const char *path, u64 size, bool is_dir, void *user)
{
    const char *filter = user;
    if (filter && !strstr(path, filter)) return;
    if (is_dir) printf("%12s  %s/\n", "", path);
    else printf("%12llu  %s\n", (unsigned long long)size, path);
}

static void print_fs(const char *path, u32 size, u32 flags, void *user)
{
    const char *filter = user;
    if (filter && !strstr(path, filter)) return;
    printf("%10u %05x  %s\n", size, flags & 0xFFFFF, path);
}

typedef struct SrcTally { Sm4shFs *fs; u32 n[4]; } SrcTally;

static void tally_src(const char *path, u32 size, u32 flags, void *user)
{
    (void)size;
    SrcTally *t = user;
    if (flags & 0x200) return;
    const char *s = sm4sh_fs_source(t->fs, path);
    t->n[!strcmp(s, "ls") ? 0 : !strcmp(s, "patch-pack") ? 1 : !strcmp(s, "patch-file") ? 2 : 3]++;
}

typedef struct ReadAll { Sm4shFs *fs; const char *filter; u32 ok, bad; u64 bytes; } ReadAll;

static void read_one(const char *path, u32 size, u32 flags, void *user)
{
    ReadAll *r = user;
    if ((flags & 0x200) || (r->filter && !strstr(path, r->filter))) return;
    u32 n = 0;
    u8 *b = sm4sh_fs_read(r->fs, path, &n);
    if (b && n == size) r->ok++, r->bytes += n;
    else if (r->bad++ < 10) printf("  unreadable: %s (%s, size %u, got %u)\n", path, sm4sh_fs_source(r->fs, path), size, b ? n : 0);
    free(b);
}

static const char *label(const Sm4shParamLabel *l, int n, bool entry, int group, int index)
{
    for (int i = 0; i < n; i++)
        if (l[i].entry == entry && l[i].group == group && l[i].index == index) return l[i].name;
    return "";
}

static void print_value(const Sm4shParamValue *v)
{
    if (v->type == SM4SH_P_F32) printf("%-14.9g", v->f);
    else if (v->type == SM4SH_P_STR) printf("\"%s\"", v->s);
    else printf("%-14lld", (long long)v->i);
}

static bool load_fighter(Ctx *c, const char *name, Sm4shFighter *f)
{
    if (sm4sh_fighter_load(c->fs, name, f)) return true;
    fprintf(stderr, "sm4shtool: %s\n", f->err);
    sm4sh_fighter_free(f);
    return false;
}

static int cmd_params(Ctx *c, const char *name)
{
    if (!strcmp(name, "common")) {
        u32 n;
        u8 *b = sm4sh_fs_read(c->fs, "param/fighter/fighter_param_common.bin", &n);
        Sm4shParams p;
        if (!b || !sm4sh_params_parse(b, n, &p)) { fprintf(stderr, "sm4shtool: fighter_param_common.bin unreadable\n"); free(b); return 1; }
        free(b);
        for (u32 gi = 0; gi < p.ngroups; gi++) {
            printf("group %u: count %d, %u values\n", gi, p.g[gi].count, p.g[gi].nvalues);
            for (u32 k = 0; k < p.g[gi].nvalues; k++) {
                printf("  %4u %-4s ", k, sm4sh_param_type_name(p.g[gi].v[k].type));
                print_value(&p.g[gi].v[k]);
                printf(" %s\n", gi == 0 ? label(kSm4shLabels_fp_common, SM_ARRAY_COUNT(kSm4shLabels_fp_common), false, 0, (int)k) : "");
            }
        }
        sm4sh_params_free(&p);
        return 0;
    }
    Sm4shFighter f;
    if (!load_fighter(c, name, &f)) return 1;
    printf("%s: kind %d, fighter_param.bin entry %d of %d (%u fields)\n", f.name, f.kind, f.kind, f.fp.g[0].count,
           f.fp.g[0].per_entry);
    for (u32 k = 0; k < f.fp.g[0].per_entry; k++) {
        const Sm4shParamValue *v = sm4sh_fighter_param(&f, k);
        printf("  %3u %-4s ", k, sm4sh_param_type_name(v->type));
        print_value(v);
        printf(" %s\n", label(kSm4shLabels_fp, SM_ARRAY_COUNT(kSm4shLabels_fp), false, 0, (int)k));
    }
    f32 g = sm4sh_fighter_paramf(&f, SM4SH_FP_GRAVITY);
    printf("derived (claim sm4sh.jump.height-to-speed): jump %.9g, short hop %.9g, air jump %.9g\n",
           sm4sh_jump_speed(g, sm4sh_fighter_paramf(&f, SM4SH_FP_JUMP_HEIGHT)),
           sm4sh_jump_speed(g, sm4sh_fighter_paramf(&f, SM4SH_FP_HOP_HEIGHT)),
           sm4sh_jump_speed(g, sm4sh_fighter_paramf(&f, SM4SH_FP_AIRJUMP_HEIGHT)));
    sm4sh_fighter_free(&f);
    return 0;
}

static int cmd_vl(Ctx *c, const char *name)
{
    Sm4shFighter f;
    if (!load_fighter(c, name, &f)) return 1;
    if (!f.have_vl) { printf("%s: no vl file\n", name); sm4sh_fighter_free(&f); return 0; }
    for (u32 gi = 0; gi < f.vl.ngroups; gi++) {
        const Sm4shParamGroup *g = &f.vl.g[gi];
        printf("group %u: %d entries x %u values\n", gi, g->count, g->per_entry);
        if (gi == 0) { printf("  (per-motion table: see `motions`)\n"); continue; }
        for (s32 e = 0; e < (g->count ? g->count : 1); e++) {
            printf("  [%d]", e);
            for (u32 k = 0; k < g->per_entry; k++) {
                putchar(' ');
                print_value(&g->v[(u32)e * g->per_entry + k]);
            }
            putchar('\n');
        }
    }
    sm4sh_fighter_free(&f);
    return 0;
}

static int cmd_skeleton(Ctx *c, const char *name)
{
    Sm4shFighter f;
    if (!load_fighter(c, name, &f)) return 1;
    if (!f.have_skel) { fprintf(stderr, "sm4shtool: no skeleton\n"); sm4sh_fighter_free(&f); return 1; }
    printf("%s: %u bones, TransN %d\n", f.name, f.skel.nbones, f.skel.trans_n);
    for (u32 i = 0; i < f.skel.nbones; i++) {
        const Sm4shBone *b = &f.skel.bone[i];
        printf("  %3u %-20s parent %3d id %08X type %u  T(%.4g %.4g %.4g) R(%.4g %.4g %.4g) S(%.4g %.4g %.4g)\n", i, b->name,
               b->parent, b->id, b->type, b->t.x, b->t.y, b->t.z, b->r.x, b->r.y, b->r.z, b->s.x, b->s.y, b->s.z);
    }
    sm4sh_fighter_free(&f);
    return 0;
}

static s32 motion_arg(const Sm4shFighter *f, const char *arg)
{
    char *end;
    long k = strtol(arg, &end, 0);
    if (*arg && !*end) return k >= 0 && (u32)k < f->motions.n ? (s32)k : -1;
    return sm4sh_motion_find(&f->motions, arg);
}

static int cmd_motions(Ctx *c, const char *name)
{
    Sm4shFighter f;
    if (!load_fighter(c, name, &f)) return 1;
    printf("%s: %u motion kinds, %u named, %u with an animation; scripts game/effect/sound/expression\n", f.name,
           f.motions.n, f.motions.named, f.motions.with_anim);
    for (u32 k = 0; k < f.motions.n; k++) {
        const Sm4shMotion *m = &f.motions.m[k];
        if (!m->hash) continue;
        char sc[5] = "----";
        for (int cat = 0; cat < SM4SH_ACMD_NCAT; cat++)
            if (f.have_acmd[cat] && sm4sh_acmd_find(&f.acmd[cat], m->hash)) sc[cat] = "gesx"[cat];
        Sm4shClipInfo ci = { 0 };
        const Clip *cl = sm4sh_fighter_clip(&f, k, &ci);
        printf("  %3u 0x%03X %08X %-24s %-20s", k, k, m->hash, m->name[0] ? m->name : "?", m->anim);
        if (cl) printf(" frames %3u end %3.0f%s", ci.frames, cl->length, cl->loops ? " loop" : "     ");
        else printf(" %25s", "");
        printf(" vl %u,%u,%u,%u,%u,%u %s\n", m->vl[0], m->vl[1], m->vl[2], m->vl[3], m->vl[4], m->vl[5], sc);
        sm4sh_clip_free(cl);
    }
    sm4sh_fighter_free(&f);
    return 0;
}

static int cmd_clip(Ctx *c, const char *name, const char *motion, const char *joint)
{
    Sm4shFighter f;
    if (!load_fighter(c, name, &f)) return 1;
    s32 k = motion_arg(&f, motion);
    Sm4shClipInfo ci;
    const Clip *cl = k >= 0 ? sm4sh_fighter_clip(&f, (u32)k, &ci) : NULL;
    if (!cl) { fprintf(stderr, "sm4shtool: %s has no animation for %s\n", name, motion); sm4sh_fighter_free(&f); return 1; }
    const Sm4shMotion *m = &f.motions.m[k];
    printf("%s motion 0x%X %s -> %s (%s): %u frames, end frame %.0f, %s, %u nodes (%u mapped, %u unmapped, %u bad), frame size %u, OMO flags %08X\n",
           f.name, k, m->name, m->anim, m->omo->name, ci.frames, cl->length, cl->loops ? "loops" : "no loop", ci.nodes,
           ci.mapped, ci.unmapped, ci.bad, ci.frame_size, ci.flags);
    printf("  formats: trans 08/20/04 %u/%u/%u, rot 50/60/70/A0 %u/%u/%u/%u, scale const/interp %u/%u; %u tracks; root %s\n",
           ci.fmt_trans[0], ci.fmt_trans[1], ci.fmt_trans[2], ci.fmt_rot[0], ci.fmt_rot[1], ci.fmt_rot[2], ci.fmt_rot[3],
           ci.fmt_scale[0], ci.fmt_scale[1], cl->ntracks, ci.root_moves ? "moves" : "static");
    s32 j = joint ? sm4sh_skeleton_find(&f.skel, joint) : f.skel.trans_n;
    if (j >= 0) {
        const AnimTrack *tx = anim_find_track(cl, (u16)j, SM_CH_TRA_X), *ty = anim_find_track(cl, (u16)j, SM_CH_TRA_Y),
                        *tz = anim_find_track(cl, (u16)j, SM_CH_TRA_Z);
        printf("  %s translation per frame:\n", f.skel.bone[j].name);
        for (u32 fr = 0; fr < ci.frames; fr++)
            printf("    %3u  %10.5f %10.5f %10.5f\n", fr, anim_track_eval(tx, (f32)fr), anim_track_eval(ty, (f32)fr),
                   anim_track_eval(tz, (f32)fr));
    }
    sm4sh_clip_free(cl);
    sm4sh_fighter_free(&f);
    return 0;
}

// An article's own animations (fighter/NAME/motion/ARTICLE/main.pac on its model's skeleton, costume 0): each animation's name, frames and the
// joints whose translation or scale changes; with JOINT, that joint's translation and scale per frame (an entrance weapon's travel, a ball's
// arc). The renderer's reading of the same pack: sm4sh_artmodel.c.
static int cmd_aclip(Ctx *c, const char *name, const char *article, const char *joint)
{
    char path[256];
    u32 vn = 0, pn = 0;
    // (an effect model's folder, "fighter/fox/effect/fox/model/EffFoxBlasterBullet" with ARTICLE "-": its model.vbn and its one model.omo)
    // (ARTICLE "cam": a camera motion folder, "motion/camera/quake_camera/m": its camera_motion.vbn and .omo)
    const bool cam = !strcmp(article, "cam"), folder = cam || !strcmp(article, "-");
    const char *base = cam ? "camera_motion" : "model";
    if (folder) snprintf(path, sizeof path, "%s/%s.vbn", name, base);
    else snprintf(path, sizeof path, "fighter/%s/model/%s/c00/model.vbn", name, article);
    u8 *vb = sm4sh_fs_read(c->fs, path, &vn);
    if (folder) snprintf(path, sizeof path, "%s/%s.omo", name, base);
    else snprintf(path, sizeof path, "fighter/%s/motion/%s/main.pac", name, article);
    u8 *pb = sm4sh_fs_read(c->fs, path, &pn);
    Sm4shSkeleton sk;
    Sm4shPack pk;
    if (!vb || !pb || !sm4sh_skeleton_load(vb, vn, &sk)) {
        fprintf(stderr, "sm4shtool: %s/%s: model.vbn or motion pack missing\n", name, article);
        free(vb), free(pb);
        return 1;
    }
    if (folder) {   // (one loose .omo: a pack of one)
        pk.n = 1;
        pk.e = calloc(1, sizeof *pk.e);
        pk.e[0].name = "model.omo", pk.e[0].data = pb, pk.e[0].size = pn;
    } else if (!sm4sh_pack_parse(pb, pn, &pk)) {
        fprintf(stderr, "sm4shtool: %s: not a motion pack\n", path);
        sm4sh_skeleton_free(&sk), free(vb), free(pb);
        return 1;
    }
    const s32 j = joint ? sm4sh_skeleton_find(&sk, joint) : -1;
    for (u32 i = 0; i < pk.n; i++) {
        Sm4shClipInfo ci;
        const Clip *cl = sm4sh_clip_load(pk.e[i].data, pk.e[i].size, &sk, pk.e[i].name, true, &ci);
        if (!cl) { printf("%s: not decoded\n", pk.e[i].name); continue; }
        printf("%s: %u frames, %u tracks:", pk.e[i].name, ci.frames, cl->ntracks);
        for (u32 t = 0; t < cl->ntracks; t++)
            printf(" %s/%u", cl->tracks[t].joint < sk.nbones ? sk.bone[cl->tracks[t].joint].name : "?", (unsigned)cl->tracks[t].channel);
        printf("\n");
        for (u32 b = 0; b < sk.nbones; b++) {
            f32 lo[6], hi[6];
            bool any = false;
            for (int ch = 0; ch < 6; ch++) {
                const AnimTrack *t = anim_find_track(cl, (u16)b, (u8)(ch < 3 ? SM_CH_TRA_X + ch : SM_CH_SCA_X + ch - 3));
                lo[ch] = hi[ch] = t ? anim_track_eval(t, 0.0F) : 0.0F;
                for (u32 fr = 1; t && fr < ci.frames; fr++) {
                    const f32 v = anim_track_eval(t, (f32)fr);
                    if (v < lo[ch]) lo[ch] = v;
                    if (v > hi[ch]) hi[ch] = v;
                }
                if (hi[ch] - lo[ch] > 1e-4F) any = true;
            }
            if (any)
                printf("  %-20s t %8.3f..%-8.3f %8.3f..%-8.3f %8.3f..%-8.3f  s %6.3f..%-6.3f\n", sk.bone[b].name, lo[0], hi[0], lo[1], hi[1], lo[2],
                       hi[2], lo[3], hi[3]);
        }
        for (u32 fr = 0; j >= 0 && fr < ci.frames; fr++) {
            f32 v[6];
            for (int ch = 0; ch < 6; ch++) {
                const AnimTrack *t = anim_find_track(cl, (u16)j, (u8)(ch < 3 ? SM_CH_TRA_X + ch : SM_CH_SCA_X + ch - 3));
                v[ch] = t ? anim_track_eval(t, (f32)fr) : (ch < 3 ? (&sk.bone[j].t.x)[ch] : (&sk.bone[j].s.x)[ch - 3]);
            }
            const AnimTrack *tq = anim_find_track(cl, (u16)j, SM_CH_ROT_Q);
            f32 q[4] = { 0.0F, 0.0F, 0.0F, 1.0F };
            if (tq) anim_track_eval_quat(tq, (f32)fr, q);
            printf("    %3u  %10.4f %10.4f %10.4f   %7.4f %7.4f %7.4f   q %7.4f %7.4f %7.4f %7.4f%s\n", fr, v[0], v[1], v[2], v[3], v[4], v[5], q[0],
                   q[1], q[2], q[3], tq ? "" : " (no track)");
        }
        sm4sh_clip_free(cl);
    }
    sm4sh_pack_free(&pk);
    sm4sh_skeleton_free(&sk);
    free(vb), free(pb);
    return 0;
}

static int cmd_script(Ctx *c, const char *name, const char *motion, const char *cat)
{
    Sm4shFighter f;
    if (!load_fighter(c, name, &f)) return 1;
    int ci = 0;
    for (int i = 0; i < SM4SH_ACMD_NCAT; i++)
        if (cat && !strcmp(cat, kSm4shAcmdCategory[i])) ci = i;
    s32 k = motion_arg(&f, motion);
    // A kind, a motion name, or a script hash (a number too large to be a kind).
    char *end;
    unsigned long raw = strtoul(motion, &end, 0);
    u32 hash = k >= 0 ? f.motions.m[k].hash : (*motion && !*end) ? (u32)raw : sm4sh_crc32_lower(motion);
    Sm4shScriptDiag d;
    const Script *s = sm4sh_fighter_script(&f, ci, hash, motion, &d);
    // (not the fighter's: the common file's own scripts, fighter/common/script/animcmd: effect_catch and the like, run by the game's code)
    if (!s && f.have_common[ci]) s = sm4sh_script_translate(&f.common[ci], NULL, hash, motion, &d);
    if (!s) { fprintf(stderr, "sm4shtool: no %s script for %s\n", kSm4shAcmdCategory[ci], motion); sm4sh_fighter_free(&f); return 1; }
    printf("%s %s script %08X: %u commands -> %u IR words; calls %u, jumps %u (%u unresolved), bad targets %u, unknown %u\n",
           f.name, kSm4shAcmdCategory[ci], hash, d.commands, s->nwords, d.calls, d.jumps, d.calls_unresolved, d.bad_targets,
           d.unknown);
    sm4sh_script_dump(stdout, s);
    sm4sh_script_free(s);
    sm4sh_fighter_free(&f);
    return 0;
}

static int scripts_one(Ctx *c, const char *name, Sm4shScriptDiag *tot, u32 *nscripts, u32 *nfail)
{
    Sm4shFighter f;
    if (!sm4sh_fighter_load(c->fs, name, &f)) { sm4sh_fighter_free(&f); return 0; }
    u32 ns = 0, bad = 0;
    for (int cat = 0; cat < SM4SH_ACMD_NCAT; cat++) {
        if (!f.have_acmd[cat]) continue;
        for (u32 i = 0; i < f.acmd[cat].nscripts; i++) {
            Sm4shScriptDiag d;
            const Script *s = sm4sh_fighter_script(&f, cat, sm4sh_acmd_hash_at(&f.acmd[cat], i), "", &d);
            ns++;
            if (!s || d.unknown || d.truncated || d.bad_targets) {
                bad++;
                if (bad <= 3)
                    printf("  %s %s %08X: unknown %u (first %08X) truncated %u bad targets %u\n", name, kSm4shAcmdCategory[cat],
                           sm4sh_acmd_hash_at(&f.acmd[cat], i), d.unknown, d.first_unknown, d.truncated, d.bad_targets);
            }
            tot->commands += d.commands, tot->unknown += d.unknown, tot->truncated += d.truncated;
            tot->bad_targets += d.bad_targets, tot->goto_plain += d.goto_plain, tot->calls += d.calls;
            tot->jumps += d.jumps, tot->calls_unresolved += d.calls_unresolved, tot->common_calls += d.common_calls;
            for (int o = 0; o < SM4SH_SOP_COUNT; o++) tot->op_count[o] += d.op_count[o];
            sm4sh_script_free(s);
        }
    }
    printf("%-14s %5u scripts, %u with problems\n", name, ns, bad);
    *nscripts += ns;
    *nfail += bad;
    sm4sh_fighter_free(&f);
    return 1;
}

// An article's game scripts (fighter/NAME/script/animcmd/weapon/PART/game.bin): each script's hash and its
// commands (`wscripts NAME PART [HASH]`: every script, or the one by hash; SM4SH_WCAT=sound|effect|expression reads that category's file).
static int cmd_wscripts(Ctx *c, const char *name, const char *part, const char *only)
{
    Sm4shFighter f;
    if (!load_fighter(c, name, &f)) return 1;
    char path[160];
    const char *cat = getenv("SM4SH_WCAT");   // game (default), effect, sound or expression
    if (!strncmp(part, "item/", 5))   // an item's scripts (`wscripts rockman item/metalblade`: animcmd/item/metalblade/game.bin)
        snprintf(path, sizeof path, "animcmd/%s/%s.bin", part, cat && *cat ? cat : "game");
    else
        snprintf(path, sizeof path, "fighter/%s/script/animcmd/weapon/%s/%s.bin", f.name, part, cat && *cat ? cat : "game");
    u32 n;
    u8 *b = sm4sh_fs_read(c->fs, path, &n);
    Sm4shAcmdFile af;
    if (!b || !sm4sh_acmd_open(b, n, &af)) { fprintf(stderr, "sm4shtool: no %s\n", path); free(b); sm4sh_fighter_free(&f); return 1; }
    u32 want = only ? (u32)strtoul(only, NULL, 16) : 0;
    for (u32 i = 0; i < af.nscripts; i++) {
        u32 h = sm4sh_acmd_hash_at(&af, i);
        if (only && h != want) continue;
        Sm4shScriptDiag d;
        const Script *s = sm4sh_script_translate(&af, f.have_common[0] ? &f.common[0] : NULL, h, "weapon", &d);
        if (!s) continue;
        printf("script %08X: %u commands\n", h, d.commands);
        sm4sh_script_dump(stdout, s);
        sm4sh_script_free(s);
    }
    free(b);
    sm4sh_fighter_free(&f);
    return 0;
}

static int cmd_scripts(Ctx *c, const char *name)
{
    Sm4shScriptDiag tot;
    memset(&tot, 0, sizeof tot);
    u32 ns = 0, bad = 0;
    int nf = 0;
    if (name) nf += scripts_one(c, name, &tot, &ns, &bad);
    else {
        const Sm4shKinds *kinds = sm4sh_fs_kinds(c->fs);
        for (int k = 0; kinds && k < kinds->n; k++) nf += scripts_one(c, kinds->names[k], &tot, &ns, &bad);
    }
    printf("%d fighters, %u scripts (%u with problems), %u commands: unknown %u, truncated %u, bad targets %u, plain gotos %u,\n"
           "calls %u, jumps %u (%u into the common file, %u unresolved)\n", nf, ns, bad, tot.commands, tot.unknown, tot.truncated, tot.bad_targets,
           tot.goto_plain, tot.calls, tot.jumps, tot.common_calls, tot.calls_unresolved);
    for (int o = 0; o < SM4SH_SOP_COUNT; o++)
        if (tot.op_count[o]) printf("  %-12s %u\n", sm4sh_sop_name((u32)o), tot.op_count[o]);
    return bad ? 1 : 0;
}

// `grep WORD [NAME|all] [CAT]`: every script of a category (game by default; effect, sound, expression) of one fighter, or of all,
// whose dump names WORD (a command such as Set_Armor), with its motion name and its dump: the census of a command's users.
static int cmd_grep(Ctx *c, const char *word, const char *name, const char *cat)
{
    const Sm4shKinds *kinds = sm4sh_fs_kinds(c->fs);
    int hits = 0;
    u32 ci = 0;
    for (u32 i = 0; cat && i < 4; i++)
        if (!strcmp(cat, kSm4shAcmdCategory[i])) ci = i;
    if (name && !strcmp(name, "all")) name = NULL;
    // ("common": the common file's own scripts, read through Mario's load)
    const bool common = name && !strcmp(name, "common");
    for (int k = 0; name ? k < 1 : kinds && k < kinds->n; k++) {
        const char *nm = common ? "mario" : name ? name : kinds->names[k];
        Sm4shFighter f;
        if (!sm4sh_fighter_load(c->fs, nm, &f)) { sm4sh_fighter_free(&f); continue; }
        const Sm4shAcmdFile *af = common ? (f.have_common[ci] ? &f.common[ci] : NULL) : f.have_acmd[ci] ? &f.acmd[ci] : NULL;
        if (af)
            for (u32 i = 0; i < af->nscripts; i++) {
                u32 h = sm4sh_acmd_hash_at(af, i);
                Sm4shScriptDiag d;
                const Script *s = common ? sm4sh_script_translate(af, NULL, h, "", &d) : sm4sh_fighter_script(&f, ci, h, "", &d);
                if (!s) continue;
                char *buf = NULL;
#ifdef _WIN32   // (no open_memstream: the dump goes through a temporary file)
                FILE *m = tmpfile();
                if (m) {
                    sm4sh_script_dump(m, s);
                    const long len = ftell(m);
                    if (len >= 0 && (buf = malloc((size_t)len + 1)) != NULL) {
                        rewind(m);
                        buf[fread(buf, 1, (size_t)len, m)] = 0;
                    }
                    fclose(m);
                }
#else
                size_t len = 0;
                FILE *m = open_memstream(&buf, &len);
                if (m) {
                    sm4sh_script_dump(m, s);
                    fclose(m);
                }
#endif
                if (buf && strstr(buf, word)) {
                    const char *mn = "?";
                    for (u32 j = 0; j < f.motions.n; j++)
                        if (f.motions.m[j].hash == h && f.motions.m[j].name[0]) mn = f.motions.m[j].name;
                    printf("== %s %08X %s\n%s", common ? "common" : nm, h, mn, buf);
                    hits++;
                }
                free(buf);
                sm4sh_script_free(s);
            }
        sm4sh_fighter_free(&f);
    }
    printf("%d scripts\n", hits);
    return 0;
}

// --- conds: census of the ACMD test commands and the conditions that read them ---------------

typedef struct CondKey {
    u32 test, nparams, params[6];   // the test command and its parameters
    u32 follow, fparam;             // the command after it (True / False / Is_Bool / ...)
    u32 count, nfighters, ncommon;
    char last[24];
    u32 hash;
    char ex[24];
    int cat_n;
} CondKey;

static bool s_cond_verbose;   // every occurrence in the game and expression scripts
static u32 s_prev_op[64], s_prev_n[64], s_nprev;   // what precedes a True / False that follows no test
static u32 s_if_total[4], s_if_after_test[4];   // True, False, Is_Bool, Is_Not_Bool
static CondKey *s_ck;
static u32 s_nck, s_capck;

static void cond_note(const Sm4shAcmdFile *f, u32 pos, const char *fighter, int cat, u32 hash, bool common)
{
    u32 op = be_u32(f->d + pos);
    const u8 *a = f->d + pos + 4;
    u32 np = 0;
    for (u32 i = 0; i < SM4SH_NACMD; i++)
        if (kSm4shAcmd[i].crc == op) np = kSm4shAcmd[i].words - 1;
    CondKey k = { 0 };
    k.test = op;
    k.nparams = np > 6 ? 6 : np;
    for (u32 i = 0; i < k.nparams; i++) k.params[i] = be_u32(a + 4 * i);
    u32 nextpos = pos + 4 + 4 * np;
    if (nextpos + 4 <= f->size) {
        k.follow = be_u32(f->d + nextpos);
    }
    if (s_cond_verbose && (cat == SM4SH_ACMD_GAME || cat == SM4SH_ACMD_EXPRESSION)) {
        printf("  %s %s %08X @%05X %s", fighter, kSm4shAcmdCategory[cat], hash, pos, sm4sh_acmd_name(op));
        for (u32 i = 0; i < k.nparams; i++) printf(" %08X", k.params[i]);
        printf(" -> %s\n", sm4sh_acmd_name(k.follow));
    }
    for (u32 i = 0; i < s_nck; i++) {
        CondKey *o = &s_ck[i];
        if (o->test == k.test && o->nparams == k.nparams && !memcmp(o->params, k.params, sizeof k.params) && o->follow == k.follow &&
            o->cat_n == cat) {
            o->count++;
            if (common) o->ncommon++;
            if (strcmp(o->last, fighter)) { o->nfighters++; snprintf(o->last, sizeof o->last, "%s", fighter); }
            return;
        }
    }
    if (s_nck == s_capck) s_ck = realloc(s_ck, sizeof *s_ck * (s_capck = s_capck ? s_capck * 2 : 256));
    k.count = 1;
    k.ncommon = common;
    k.nfighters = 1;
    snprintf(k.last, sizeof k.last, "%s", fighter);
    snprintf(k.ex, sizeof k.ex, "%s", fighter);
    k.cat_n = cat;
    k.hash = hash;
    s_ck[s_nck++] = k;
}

static void conds_file(const Sm4shAcmdFile *f, const char *fighter, int cat, bool common)
{
    for (u32 i = 0; i < f->nscripts; i++) {
        u32 hash = sm4sh_acmd_hash_at(f, i), pos = sm4sh_acmd_find(f, hash);
        bool prev_test = false;
        u32 prev_op = 0;
        for (; pos && pos + 4 <= f->size;) {
            u32 op = be_u32(f->d + pos);
            if (op == 0x5766F889u) break;
            u32 w = 0;
            int cls = -1;
            for (u32 j = 0; j < SM4SH_NACMD; j++)
                if (kSm4shAcmd[j].crc == op) { w = kSm4shAcmd[j].words; cls = kSm4shAcmd[j].cls; }
            if (!w || pos + 4 * w > f->size) break;
            // four commands the dictionary leaves unnamed also feed a True / False (found by this census)
            bool test = cls == SM4SH_CLS_TEST || op == 0x377D36CBu || op == 0xA0FA2515u || op == 0x5121D3C3u || op == 0x7FCE1BCFu;
            if (test) cond_note(f, pos, fighter, cat, hash, common);
            {
                static const u32 ifs[4] = { 0xA5BD4F32u, 0x870CF021u, 0x47810508u, 0xC31DF569u };
                for (int q = 0; q < 4; q++)
                    if (op == ifs[q]) {
                        s_if_total[q]++;
                        s_if_after_test[q] += prev_test;
                        if (!prev_test) {
                            u32 z = 0;
                            while (z < s_nprev && s_prev_op[z] != prev_op) z++;
                            if (z == s_nprev && z < 64) s_prev_op[s_nprev++] = prev_op;
                            if (z < 64) s_prev_n[z]++;
                        }
                    }
                prev_test = test;
                prev_op = op;
            }
            pos += 4 * w;
        }
    }
}

static int ck_cmp(const void *a, const void *b)
{
    const CondKey *x = a, *y = b;
    if (x->test != y->test) return x->test < y->test ? -1 : 1;
    return x->count < y->count ? 1 : x->count > y->count ? -1 : 0;
}

// the weapons' (articles') own game scripts: fighter/<f>/script/animcmd/weapon/<w>/game.bin
static void conds_weapon(const char *path, u32 size, u32 flags, void *user)
{
    (void)size;
    Sm4shFs *fs = user;
    const char *k = strstr(path, "/animcmd/weapon/");
    if ((flags & 0x200) || !k || strncmp(path, "fighter/", 8) || !strstr(k, "/game.bin")) return;
    u32 n = 0;
    u8 *b = sm4sh_fs_read(fs, path, &n);
    Sm4shAcmdFile a;
    if (b && sm4sh_acmd_open(b, n, &a)) {
        char who[24];
        const char *f = path + 8;
        snprintf(who, sizeof who, "%.*s", (int)(strchr(f, '/') - f > 11 ? 11 : strchr(f, '/') - f), f);
        char tag[24];
        const char *wn = k + 16;
        snprintf(tag, sizeof tag, "%s:%.*s", who, (int)(strchr(wn, '/') - wn > 10 ? 10 : strchr(wn, '/') - wn), wn);
        conds_file(&a, tag, SM4SH_ACMD_GAME, false);
    }
    free(b);
}

// -r: every IF of the fighters' game scripts reached from a motion, with what its block holds (the classes
// of the commands inside), to see which conditions change anything the engine simulates
static void conds_reach(const Sm4shFighter *f, const char *name, const Script *sc, const char *motion)
{
    for (u32 pc = 0, prev = 0xFFFFFFFFu; pc < sc->nwords;) {
        u32 h = sc->words[pc], op = SM_SCRIPT_OP(h), n = SM_SCRIPT_NARGS(h);
        const u32 *a = &sc->words[pc + 1];
        if (op == SOP_GAME && n >= 3 && a[0] == SM4SH_SOP_IF && prev != 0xFFFFFFFFu) {
            const u32 *t = &sc->words[prev + 1];
            u32 cnt[SM4SH_SOP_COUNT] = { 0 };
            u32 end = a[2] == SM4SH_NO_TARGET ? pc : a[2];
            for (u32 q = pc + 1 + n; q < end && q < sc->nwords;) {
                u32 hh = sc->words[q];
                if (SM_SCRIPT_OP(hh) == SOP_GAME && SM_SCRIPT_NARGS(hh) >= 3 && sc->words[q + 1] < SM4SH_SOP_COUNT) cnt[sc->words[q + 1]]++;
                q += 1 + SM_SCRIPT_NARGS(hh);
            }
            printf("  %s %s %s", name, motion, sm4sh_acmd_name(t[1]));
            for (u32 i = 3; i < SM_SCRIPT_NARGS(sc->words[prev]); i++) printf(" %08X", t[i]);
            printf(" -> %s body", sm4sh_acmd_name(a[1]));
            for (int o = 0; o < SM4SH_SOP_COUNT; o++)
                if (cnt[o] && o != SM4SH_SOP_COSMETIC && o != SM4SH_SOP_OTHER) printf(" %s:%u", sm4sh_sop_name((u32)o), cnt[o]);
            printf("\n");
        }
        prev = op == SOP_GAME && n >= 3 && a[0] == SM4SH_SOP_TEST ? pc : 0xFFFFFFFFu;
        pc += 1 + n;
    }
    (void)f;
}

static int cmd_conds_reach(Ctx *c)
{
    const Sm4shKinds *kinds = sm4sh_fs_kinds(c->fs);
    for (int k = 0; kinds && k < kinds->n; k++) {
        Sm4shFighter f;
        if (!sm4sh_fighter_load(c->fs, kinds->names[k], &f)) { sm4sh_fighter_free(&f); continue; }
        for (u32 m = 0; m < f.motions.n; m++) {
            const Sm4shMotion *mo = &f.motions.m[m];
            if (!mo->hash || !f.have_acmd[SM4SH_ACMD_GAME]) continue;
            const Script *sc = sm4sh_fighter_script(&f, SM4SH_ACMD_GAME, mo->hash, "", NULL);
            if (!sc) continue;
            {
                char nm[40];
                if (mo->name[0]) snprintf(nm, sizeof nm, "%s", mo->name);
                else snprintf(nm, sizeof nm, "?%03X", m);
                conds_reach(&f, kinds->names[k], sc, nm);
            }
            sm4sh_script_free(sc);
        }
        sm4sh_fighter_free(&f);
    }
    return 0;
}

static int cmd_conds(Ctx *c, bool verbose)
{
    s_cond_verbose = verbose;
    const Sm4shKinds *kinds = sm4sh_fs_kinds(c->fs);
    bool did_common[SM4SH_ACMD_NCAT] = { 0 };
    for (int k = 0; kinds && k < kinds->n; k++) {
        Sm4shFighter f;
        if (!sm4sh_fighter_load(c->fs, kinds->names[k], &f)) { sm4sh_fighter_free(&f); continue; }
        for (int cat = 0; cat < SM4SH_ACMD_NCAT; cat++) {
            if (f.have_acmd[cat]) conds_file(&f.acmd[cat], kinds->names[k], cat, false);
            if (f.have_common[cat] && !did_common[cat]) { did_common[cat] = true; conds_file(&f.common[cat], "common", cat, true); }
        }
        sm4sh_fighter_free(&f);
    }
    printf("# conditions (all scripts, one count per command): True %u (%u right after a test), False %u (%u), Is_Bool %u (%u), Is_Not_Bool %u (%u)\n",
           s_if_total[0], s_if_after_test[0], s_if_total[1], s_if_after_test[1], s_if_total[2], s_if_after_test[2], s_if_total[3],
           s_if_after_test[3]);
    sm4sh_fs_walk(c->fs, conds_weapon, c->fs);   // (listed as fighter:weapon)
    for (u32 z = 0; z < s_nprev; z++) printf("# True/False after %s: %u\n", sm4sh_acmd_name(s_prev_op[z]), s_prev_n[z]);
    qsort(s_ck, s_nck, sizeof *s_ck, ck_cmp);
    for (u32 i = 0; i < s_nck; i++) {
        const CondKey *k = &s_ck[i];
        printf("%-22s", sm4sh_acmd_name(k->test));
        for (u32 j = 0; j < k->nparams; j++) printf(" %08X", k->params[j]);
        printf(" | %s | %-10s n %u fighters %u common %u ex %s %08X\n", sm4sh_acmd_name(k->follow), kSm4shAcmdCategory[k->cat_n],
               k->count, k->nfighters, k->ncommon, k->ex, k->hash);
    }
    return 0;
}

static int cmd_stage(Ctx *c, const char *folder)
{
    Stage st;
    Sm4shStageInfo in;
    if (!sm4sh_stage_load(c->fs, folder, &st, &in)) { fprintf(stderr, "sm4shtool: no stage %s\n", folder); return 1; }
    static const char *const kind[] = { "floor", "ceil", "rwall", "lwall" };
    printf("%s: %u collisions (%u drop-through, %u bone-bound), %u segments, %u cliffs (%u mismatched), %u spawns, %u respawns\n",
           in.path, in.ncollisions, in.npass, in.bound_collisions, in.nsegments, in.ncliffs, in.cliff_mismatch, in.nspawns,
           in.nrespawns);
    for (s32 i = 0; i < st.nlines; i++) {
        const StageLine *l = &st.lines[i];
        Vec2 a = stage_line_p0(&st, i), b = stage_line_p1(&st, i);
        const StageVertex *v = stage_line_surf(&st, i, 0);
        printf("  %3d %-5s obj %d (%9.4f,%9.4f) -> (%9.4f,%9.4f) prev %3d next %3d flags %x mat %u raw %08X\n", i, kind[l->kind],
               l->object, a.x, a.y, b.x, b.y, l->prev, l->next, v->flags, v->material, v->game_flags);
    }
    for (s32 i = 0; i < st.npoints; i++)
        printf("  point %s %d (%.4f, %.4f)\n", st.points[i].kind == SM_POINT_SPAWN ? "spawn" : "respawn", st.points[i].index,
               st.points[i].pos.x, st.points[i].pos.y);
    printf("  blast l %g r %g t %g b %g; camera l %g r %g t %g b %g\n", st.blast.left, st.blast.right, st.blast.top,
           st.blast.bottom, st.camera.left, st.camera.right, st.camera.top, st.camera.bottom);
    sm4sh_stage_free(&st);
    return 0;
}

// --- check ----------------------------------------------------------------------------------

static int s_fail;

static void expect(const char *what, double got, double want, double tol)
{
    double d = got - want;
    if (d < 0) d = -d;
    bool ok = d <= tol;
    if (!ok) s_fail++;
    printf("  %s  %-64s got %.9g want %.9g\n", ok ? "PASS" : "FAIL", what, got, want);
}

static int cmd_check(Ctx *c)
{
    // Probe values (Cemu, v16 and v304 = 1.1.7 alike; tests/sm4sh/movement_mario.txt and
    // movement_fox.txt, 960 ticks):
    // JumpSquat length (Jump's first tick - JumpSquat's), the first logged gravity-energy y of
    // Jump (full: X held 10 ticks; short: 2) and JumpAerial, min fast-fall y, Dash's energy2 on
    // its first tick, Run's first-tick energy0, the Dash status length.
    static const struct {
        const char *name;
        int jumpsquat, dash_ticks;
        f32 jump1, hop1, airjump1, ffall, dash, run, run_rate;
    } kF[] = {
        { "mario", 5, 10, 2.47289753F, 1.70488334F, 2.56004763F, 2.4000001F, 1.60000002F, 1.60000002F, 1.0665375F },
        { "fox", 4, 10, 3.55191636F, 2.40165567F, 3.84466672F, 3.27999997F, 2.4000001F, 2.18400002F, 1.06434369F },
    };
    // Motion end frames the probe logged (motion module +0x58) while each motion played.
    static const struct { const char *fighter, *motion; int end; } kEnd[] = {
        { "mario", "Wait1", 50 }, { "mario", "Wait2", 150 }, { "mario", "WalkSlow", 60 }, { "mario", "Dash", 21 },
        { "mario", "Run", 22 }, { "mario", "RunBrakeR", 35 }, { "mario", "RunBrakeL", 35 }, { "mario", "Turn", 11 },
        { "mario", "JumpSquat", 5 }, { "mario", "JumpFront", 55 }, { "mario", "JumpFrontMini", 55 },
        { "mario", "JumpAerialFront", 59 }, { "mario", "FallAerial", 10 }, { "mario", "LandingHeavy", 30 },
        { "mario", "LandingLight", 15 }, { "mario", "Squat", 7 }, { "mario", "SquatWait1", 130 }, { "mario", "SquatRv", 9 },
        { "fox", "Wait1", 100 }, { "fox", "Wait2", 79 }, { "fox", "WalkSlow", 50 }, { "fox", "Dash", 21 }, { "fox", "Run", 20 },
        { "fox", "RunBrakeR", 42 }, { "fox", "RunBrakeL", 37 }, { "fox", "Turn", 11 }, { "fox", "JumpSquat", 4 },
        { "fox", "JumpFront", 40 }, { "fox", "JumpFrontMini", 40 }, { "fox", "JumpAerialFront", 49 },
        { "fox", "LandingHeavy", 30 }, { "fox", "LandingLight", 15 }, { "fox", "Squat", 7 }, { "fox", "SquatWait1", 100 },
        { "fox", "SquatRv", 19 },
    };
    // Motion kinds the probe logged (motion module +0x38) for these motions.
    static const struct { const char *motion; int kind; } kKind[] = {
        { "Wait1", 0x00 }, { "Wait2", 0x01 }, { "WalkSlow", 0x0A }, { "Turn", 0x10 }, { "Dash", 0x11 }, { "Run", 0x12 },
        { "RunBrakeR", 0x14 }, { "RunBrakeL", 0x15 }, { "JumpSquat", 0x18 }, { "JumpFront", 0x19 }, { "JumpFrontMini", 0x1A },
        { "JumpAerialFront", 0x1D }, { "FallAerial", 0x27 }, { "Squat", 0x33 }, { "SquatWait1", 0x34 }, { "SquatRv", 0x39 },
        { "LandingLight", 0x3A }, { "LandingHeavy", 0x3B },
    };
    // Run root motion: anim frames and energy0 x of ticks 371..390 (Mario) / 371..388 (Fox; wraps after).
    static const f32 kMarioFr[] = { 1.0665375F, 2.133075F, 3.19961262F, 4.26615F, 5.33268738F, 6.39922476F, 7.46576214F,
                                    8.5323F, 9.59883785F, 10.6653757F, 11.7319136F, 12.7984514F, 13.8649893F, 14.9315271F,
                                    15.998065F, 17.0646019F, 18.1311398F, 19.1976776F, 20.2642155F, 21.3307533F };
    static const f32 kMarioE0[] = { 1.57078934F, 1.56314683F, 1.3892107F, 1.169662F, 1.56609678F, 2.1540041F, 1.94014072F,
                                    1.67355728F, 1.5400362F, 1.45188904F, 1.52785492F, 1.58199692F, 1.50864029F, 1.27464676F,
                                    1.17363739F, 2.21073151F, 2.01518631F, 1.71687508F, 1.57667351F };
    static const f32 kFoxFr[] = { 1.06434369F, 2.12868738F, 3.19303107F, 4.25737476F, 5.32171822F, 6.38606167F, 7.45040512F,
                                  8.51474857F, 9.57909203F, 10.6434355F, 11.7077789F, 12.7721224F, 13.8364658F, 14.9008093F,
                                  15.9651527F, 17.0294971F, 18.0938416F, 19.158186F };
    static const f32 kFoxE0[] = { 2.18419981F, 2.18407869F, 2.18369484F, 2.18419933F, 2.18419933F, 2.183918F, 2.18385601F,
                                  2.18420029F, 2.18419647F, 2.18375778F, 2.18401718F, 2.18419838F, 2.18420029F, 2.18359375F,
                                  2.18418121F, 2.18420029F, 2.1841011F };

    char w[160];
    // The kind table (claim sm4sh.data.fighter-kinds): every fighter_param.bin entry's field 0 is
    // its own kind, and every kind's folder loads.
    {
        const Sm4shKinds *kinds = sm4sh_fs_kinds(c->fs);
        if (!kinds) { fprintf(stderr, "sm4shtool: unknown fighter_param.bin build\n"); return 1; }
        printf("kind table: %s, %d kinds\n", kinds->version, kinds->n);
        int bad = 0, unloadable = 0;
        for (int k = 0; k < kinds->n; k++) {
            Sm4shFighter f;
            if (!sm4sh_fighter_load(c->fs, kinds->names[k], &f)) { unloadable++; sm4sh_fighter_free(&f); continue; }
            bad += sm4sh_fighter_paramf(&f, SM4SH_FP_KIND) != (f32)k;
            sm4sh_fighter_free(&f);
        }
        expect("kinds whose fighter_param field 0 isn't their index", bad, 0, 0);
        expect("kinds whose files don't load", unloadable, 0, 0);
        expect("mario's kind (probe fighter +0x04)", sm4sh_kind_by_name(kinds, "mario"), 3, 0);
        expect("fox's kind (probe fighter +0x04)", sm4sh_kind_by_name(kinds, "fox"), 9, 0);
    }
    for (int i = 0; i < SM_ARRAY_COUNT(kF); i++) {
        Sm4shFighter f;
        if (!load_fighter(c, kF[i].name, &f)) return 1;
        printf("%s (kind %d) fighter_param.bin:\n", f.name, f.kind);
        f32 g = sm4sh_fighter_paramf(&f, SM4SH_FP_GRAVITY);
        snprintf(w, sizeof w, "%s field 0 = own kind", f.name);
        expect(w, sm4sh_fighter_paramf(&f, SM4SH_FP_KIND), f.kind, 0);
        snprintf(w, sizeof w, "%s JumpSquat ticks = field 12", f.name);
        expect(w, sm4sh_fighter_paramf(&f, SM4SH_FP_JUMPSQUAT), kF[i].jumpsquat, 0);
        snprintf(w, sizeof w, "%s full hop: speed(g, h17) - g (Jump's first tick)", f.name);
        expect(w, sm4sh_jump_speed(g, sm4sh_fighter_paramf(&f, SM4SH_FP_JUMP_HEIGHT)) - g, kF[i].jump1, kF[i].jump1 * 1e-5);
        snprintf(w, sizeof w, "%s short hop: speed(g, h18) - g", f.name);
        expect(w, sm4sh_jump_speed(g, sm4sh_fighter_paramf(&f, SM4SH_FP_HOP_HEIGHT)) - g, kF[i].hop1, kF[i].hop1 * 1e-5);
        snprintf(w, sizeof w, "%s double jump: speed(g, h19) (JumpAerial's first tick)", f.name);
        expect(w, sm4sh_jump_speed(g, sm4sh_fighter_paramf(&f, SM4SH_FP_AIRJUMP_HEIGHT)), kF[i].airjump1, kF[i].airjump1 * 1e-5);
        snprintf(w, sizeof w, "%s fast fall speed = field 27", f.name);
        expect(w, sm4sh_fighter_paramf(&f, SM4SH_FP_FASTFALL_SPEED), kF[i].ffall, 1e-6);
        snprintf(w, sizeof w, "%s dash initial speed = field 8 (energy2 on Dash's first tick)", f.name);
        expect(w, sm4sh_fighter_paramf(&f, SM4SH_FP_DASH_INITIAL), kF[i].dash, 1e-6);
        snprintf(w, sizeof w, "%s run speed = field 11 (energy0 on Run's first tick)", f.name);
        expect(w, sm4sh_fighter_paramf(&f, SM4SH_FP_RUN_MAX), kF[i].run, 1e-6);
        // Dash length: the Dash game script's first STRANS_ON (transition to Run) waits for FRAME n,
        // which runs on 0-based frame n - 1 = the number of Dash ticks.
        {
            s32 k = sm4sh_motion_find(&f.motions, "Dash");
            Sm4shScriptDiag d;
            const Script *s = k >= 0 && f.have_acmd[SM4SH_ACMD_GAME]
                                  ? sm4sh_fighter_script(&f, SM4SH_ACMD_GAME, f.motions.m[k].hash, "Dash", &d) : NULL;
            f32 at = -1;
            for (u32 pc = 0; s && pc < s->nwords;) {
                u32 h = s->words[pc], op = SM_SCRIPT_OP(h), n = SM_SCRIPT_NARGS(h);
                if (op == SOP_WAIT_ABS) memcpy(&at, &s->words[pc + 1], 4);
                if (op == SOP_GAME && s->words[pc + 1] == SM4SH_SOP_TRANSITION) break;
                pc += 1 + n;
            }
            snprintf(w, sizeof w, "%s Dash ticks = Dash game script STRANS_ON frame (IR, 0-based)", f.name);
            expect(w, at, kF[i].dash_ticks, 0);
            sm4sh_script_free(s);
        }
        // Run's animation rate: run speed * end frame / (TransN z at the end frame * size).
        {
            s32 k = sm4sh_motion_find(&f.motions, "Run");
            const Clip *cl = k >= 0 ? sm4sh_fighter_clip(&f, (u32)k, NULL) : NULL;
            const AnimTrack *tz = cl && f.have_skel ? anim_find_track(cl, (u16)f.skel.trans_n, SM_CH_TRA_Z) : NULL;
            f32 size = sm4sh_fighter_paramf(&f, SM4SH_FP_SIZE);
            f32 rate = tz ? kF[i].run * cl->length / (anim_track_eval(tz, cl->length) * size) : 0;
            snprintf(w, sizeof w, "%s Run rate = run * end / (TransN.z(end) * size)", f.name);
            expect(w, rate, kF[i].run_rate, kF[i].run_rate * 1e-5);
            // Root motion: energy0 = (TransN.z(frame) - TransN.z(previous frame)) * size.
            const f32 *fr = i == 0 ? kMarioFr : kFoxFr, *e0 = i == 0 ? kMarioE0 : kFoxE0;
            int n = i == 0 ? SM_ARRAY_COUNT(kMarioE0) : SM_ARRAY_COUNT(kFoxE0);
            double worst = 0;
            for (int t = 0; t < n && tz; t++) {
                f32 v = (anim_track_eval(tz, fr[t + 1]) - anim_track_eval(tz, fr[t])) * size;
                double rel = (v - e0[t]) / e0[t];
                if (rel < 0) rel = -rel;
                if (rel > worst) worst = rel;
            }
            snprintf(w, sizeof w, "%s Run root motion: worst |dTransN.z*size / energy0 - 1| over %d ticks", f.name, n);
            expect(w, tz ? worst : 1.0, 0.0, 1e-5);
            sm4sh_clip_free(cl);
        }
        printf("%s motion kinds (mtable hash of the motion name):\n", f.name);
        for (int m = 0; m < SM_ARRAY_COUNT(kKind); m++) {
            snprintf(w, sizeof w, "%s %s kind", f.name, kKind[m].motion);
            expect(w, sm4sh_motion_find(&f.motions, kKind[m].motion), kKind[m].kind, 0);
        }
        printf("%s animation end frames (OMO frame count - 1):\n", f.name);
        for (int m = 0; m < SM_ARRAY_COUNT(kEnd); m++) {
            if (strcmp(kEnd[m].fighter, f.name)) continue;
            s32 k = sm4sh_motion_find(&f.motions, kEnd[m].motion);
            const Clip *cl = k >= 0 ? sm4sh_fighter_clip(&f, (u32)k, NULL) : NULL;
            snprintf(w, sizeof w, "%s %s -> %s end frame", f.name, kEnd[m].motion, k >= 0 ? f.motions.m[k].anim : "?");
            expect(w, cl ? cl->length : -1, kEnd[m].end, 0);
            sm4sh_clip_free(cl);
        }
        sm4sh_fighter_free(&f);
    }
    // A DLC fighter (1.1.7 only; tests/sm4sh/movement_bayonetta.txt, v304): data that ships in the
    // update, read through the patch folder.
    if (sm4sh_kind_by_name(sm4sh_fs_kinds(c->fs), "bayonetta") >= 0) {
        Sm4shFighter f;
        if (!load_fighter(c, "bayonetta", &f)) return 1;
        printf("bayonetta (kind %d, DLC) fighter_param.bin:\n", f.kind);
        f32 g = sm4sh_fighter_paramf(&f, SM4SH_FP_GRAVITY);
        expect("bayonetta kind (probe fighter +0x04)", f.kind, 56, 0);
        expect("bayonetta JumpSquat ticks = field 12", sm4sh_fighter_paramf(&f, SM4SH_FP_JUMPSQUAT), 4, 0);
        expect("bayonetta full hop: speed(g, h17) - g", sm4sh_jump_speed(g, sm4sh_fighter_paramf(&f, SM4SH_FP_JUMP_HEIGHT)) - g,
               2.99941182, 2.99941182 * 1e-5);
        expect("bayonetta short hop: speed(g, h18) - g", sm4sh_jump_speed(g, sm4sh_fighter_paramf(&f, SM4SH_FP_HOP_HEIGHT)) - g,
               2.20387697, 2.20387697 * 1e-5);
        expect("bayonetta double jump: speed(g, h19)", sm4sh_jump_speed(g, sm4sh_fighter_paramf(&f, SM4SH_FP_AIRJUMP_HEIGHT)),
               3.23490167, 3.23490167 * 1e-5);
        expect("bayonetta fast fall speed = field 27", sm4sh_fighter_paramf(&f, SM4SH_FP_FASTFALL_SPEED), 2.83200002, 1e-6);
        expect("bayonetta dash initial speed = field 8", sm4sh_fighter_paramf(&f, SM4SH_FP_DASH_INITIAL), 1.70000005, 1e-6);
        expect("bayonetta run speed = field 11", sm4sh_fighter_paramf(&f, SM4SH_FP_RUN_MAX), 1.60000002, 1e-6);
        s32 k = sm4sh_motion_find(&f.motions, "Run");
        const Clip *cl = k >= 0 ? sm4sh_fighter_clip(&f, (u32)k, NULL) : NULL;
        const AnimTrack *tz = cl && f.have_skel ? anim_find_track(cl, (u16)f.skel.trans_n, SM_CH_TRA_Z) : NULL;
        f32 rate = tz ? 1.60000002F * cl->length / (anim_track_eval(tz, cl->length) * sm4sh_fighter_paramf(&f, SM4SH_FP_SIZE)) : 0;
        expect("bayonetta Run rate = run * end / (TransN.z(end) * size)", rate, 0.997460365, 0.997460365 * 1e-5);
        sm4sh_clip_free(cl);
        sm4sh_fighter_free(&f);
    }
    printf("Final Destination (probe: fighters stand at y = 0.01; port 0 spawns at x = -60, port 1 at 60):\n");
    {
        Stage st;
        Sm4shStageInfo in;
        if (!sm4sh_stage_load(c->fs, "End_f", &st, &in)) { fprintf(stderr, "sm4shtool: no End_f\n"); return 1; }
        f32 top = -1e9F;
        int ledges = 0;
        for (s32 i = 0; i < st.nlines; i++) {
            if (st.lines[i].kind == SM_LINE_FLOOR && st.verts[st.lines[i].v0].pos.y > top) top = st.verts[st.lines[i].v0].pos.y;
            ledges += (st.verts[st.lines[i].v0].flags & (SM_SURF_LEDGE_L | SM_SURF_LEDGE_R)) != 0;
        }
        expect("FD main floor y + 0.01 (the probe's standing y)", top + 0.01F, 0.00999999978F, 1e-7);
        expect("FD ledge segments", ledges, 2, 0);
        expect("FD cliffs whose segment lacks the ledge bit", in.cliff_mismatch, 0, 0);
        f32 sx[2] = { 0, 0 };
        for (s32 i = 0; i < st.npoints; i++)
            if (st.points[i].kind == SM_POINT_SPAWN && st.points[i].index >= 0 && st.points[i].index < 2)
                sx[st.points[i].index] = st.points[i].pos.x;
        expect("FD START_00_P01 x (port 0's spawn)", sx[0], -60.0, 1e-4);
        expect("FD START_00_P02 x (port 1's spawn)", sx[1], 60.0, 1e-4);
        sm4sh_stage_free(&st);
    }
    printf("%s: %d failures\n", s_fail ? "FAIL" : "PASS", s_fail);
    return s_fail ? 1 : 0;
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        fputs("usage: sm4shtool IMG info|disc [FILTER]|ls [FILTER]|extract PATH OUT|params NAME|common|vl NAME|\n"
              "       skeleton NAME|motions NAME|clip NAME MOTION [JOINT]|aclip NAME ARTICLE [JOINT]|script NAME MOTION [CAT]|wscripts NAME PART [HASH]|scripts [NAME]|grep WORD [NAME|all] [CAT]|\n"
              "       stage [FOLDER]|check\n", stderr);
        return 2;
    }
    char err[512];
    Ctx c = { 0 };
    c.disc = sm4sh_disc_open(argv[1], err, sizeof err);
    if (!c.disc) { fprintf(stderr, "sm4shtool: %s\n", err); return 1; }
    const char *cmd = argv[2];
    int rc = 0;
    if (!strcmp(cmd, "disc")) {
        static const char *const tn[] = { "game", "update", "dlc" };
        for (int t = 0; t < SM4SH_NTITLES; t++) {
            if (!sm4sh_disc_has_title(c.disc, (Sm4shTitle)t)) continue;
            if (sm4sh_disc_is_wua(c.disc))
                printf("# %s title %016llX v%u\n", tn[t], (unsigned long long)sm4sh_disc_title_id(c.disc, (Sm4shTitle)t),
                       sm4sh_disc_version(c.disc, (Sm4shTitle)t));
            sm4sh_disc_twalk(c.disc, (Sm4shTitle)t, print_disc, argc > 3 ? argv[3] : NULL);
        }
        sm4sh_disc_close(c.disc);
        return 0;
    }
    c.fs = sm4sh_fs_open(c.disc, true, err, sizeof err);
    if (!c.fs) { fprintf(stderr, "sm4shtool: %s\n", err); sm4sh_disc_close(c.disc); return 1; }
    if (!strcmp(cmd, "info")) {
        u32 ne, np, nls;
        sm4sh_fs_stats(c.fs, &ne, &np, &nls);
        printf("partition %s, title version %u%s\n", sm4sh_disc_partition(c.disc), sm4sh_disc_title_version(c.disc),
               sm4sh_disc_is_wua(c.disc) ? " (WUA)" : "");
        for (int t = SM4SH_TITLE_UPDATE; t < SM4SH_NTITLES; t++)
            if (sm4sh_disc_has_title(c.disc, (Sm4shTitle)t))
                printf("%s title %016llX v%u\n", t == SM4SH_TITLE_UPDATE ? "update" : "dlc",
                       (unsigned long long)sm4sh_disc_title_id(c.disc, (Sm4shTitle)t), sm4sh_disc_version(c.disc, (Sm4shTitle)t));
        printf("resource archive: %u ls entries, %u resource entries, %u files with data\n", nls, ne, np);
        SrcTally st = { c.fs, { 0 } };
        sm4sh_fs_walk(c.fs, tally_src, &st);
        printf("files by source: ls %u, patch pack %u, patch loose %u, no data %u\n", st.n[0], st.n[1], st.n[2], st.n[3]);
        if (sm4sh_fs_patched(c.fs)) {
            u32 fp, npl;
            sm4sh_fs_patch_stats(c.fs, &fp, &npl);
            printf("update applied (game version v%u): patchlist %u entries, %u files from the update\n",
                   sm4sh_disc_effective_version(c.disc), npl, fp);
        }
    } else if (!strcmp(cmd, "readall")) {
        ReadAll r = { c.fs, argc > 3 ? argv[3] : NULL, 0, 0, 0 };
        sm4sh_fs_walk(c.fs, read_one, &r);
        printf("%u files read (%llu bytes), %u unreadable\n", r.ok, (unsigned long long)r.bytes, r.bad);
        rc = r.bad != 0;
    } else if (!strcmp(cmd, "source") && argc > 3) {
        printf("%s\n", sm4sh_fs_source(c.fs, argv[3]));
    } else if (!strcmp(cmd, "ls")) {
        sm4sh_fs_walk(c.fs, print_fs, argc > 3 ? argv[3] : NULL);
    } else if (!strcmp(cmd, "extract") && argc > 4) {
        u32 n;
        u8 *b = sm4sh_fs_read(c.fs, argv[3], &n);
        if (!b) { fprintf(stderr, "sm4shtool: no %s\n", argv[3]); rc = 1; }
        else {
            FILE *o = fopen(argv[4], "wb");
            if (!o) { fprintf(stderr, "sm4shtool: cannot write %s\n", argv[4]); rc = 1; }
            else { fwrite(b, 1, n, o); fclose(o); }
            free(b);
        }
    } else if (!strcmp(cmd, "params") && argc > 3) {
        rc = cmd_params(&c, argv[3]);
    } else if (!strcmp(cmd, "vl") && argc > 3) {
        rc = cmd_vl(&c, argv[3]);
    } else if (!strcmp(cmd, "skeleton") && argc > 3) {
        rc = cmd_skeleton(&c, argv[3]);
    } else if (!strcmp(cmd, "motions") && argc > 3) {
        rc = cmd_motions(&c, argv[3]);
    } else if (!strcmp(cmd, "clip") && argc > 4) {
        rc = cmd_clip(&c, argv[3], argv[4], argc > 5 ? argv[5] : NULL);
    } else if (!strcmp(cmd, "aclip") && argc > 4) {
        rc = cmd_aclip(&c, argv[3], argv[4], argc > 5 ? argv[5] : NULL);
    } else if (!strcmp(cmd, "script") && argc > 4) {
        rc = cmd_script(&c, argv[3], argv[4], argc > 5 ? argv[5] : NULL);
    } else if (!strcmp(cmd, "wscripts") && argc > 4) {
        rc = cmd_wscripts(&c, argv[3], argv[4], argc > 5 ? argv[5] : NULL);
    } else if (!strcmp(cmd, "scripts")) {
        rc = cmd_scripts(&c, argc > 3 ? argv[3] : NULL);
    } else if (!strcmp(cmd, "grep") && argc > 3) {
        rc = cmd_grep(&c, argv[3], argc > 4 ? argv[4] : NULL, argc > 5 ? argv[5] : NULL);
    } else if (!strcmp(cmd, "conds")) {
        rc = argc > 3 && !strcmp(argv[3], "-r") ? cmd_conds_reach(&c) : cmd_conds(&c, argc > 3 && !strcmp(argv[3], "-v"));
    } else if (!strcmp(cmd, "stage")) {
        rc = cmd_stage(&c, argc > 3 ? argv[3] : "End_f");
    } else if (!strcmp(cmd, "check")) {
        rc = cmd_check(&c);
    } else {
        fprintf(stderr, "sm4shtool: unknown command %s\n", cmd);
        rc = 2;
    }
    sm4sh_fs_close(c.fs);
    sm4sh_disc_close(c.disc);
    return rc;
}
