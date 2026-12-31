// ultimatetool — inspect Smash Ultimate (13.0.2) data through the importer.
//
//   ultimatetool [OPTIONS] kinds                     fighter_param_table: index, kind, folder
//   ultimatetool [OPTIONS] params NAME|common        a fighter's fighter_param entry, or common.prc
//   ultimatetool [OPTIONS] vl NAME                   fighter/<NAME>/param/vl.prc
//   ultimatetool [OPTIONS] prc ARCPATH               any param file (.prc/.stprm/.stdat)
//   ultimatetool [OPTIONS] motions NAME [--clips]    the motion list; --clips decodes every
//                                                    animation (end frame, loop, root motion)
//   ultimatetool [OPTIONS] skeleton NAME             model.nusktb bones and rest pose
//   ultimatetool [OPTIONS] clip NAME MOTION [JOINT]  decode a motion's animation: formats, the
//                                                    Euler-vs-quaternion error, JOINT's translation
//                                                    per frame (default Trans, the root-motion bone)
//   ultimatetool [OPTIONS] stage [ID] [LVD]          a legal stage's collision as core Stage lines
//                                                    (ID: battlefield fd smashville town ps2 kalos
//                                                    lylat yoshis_story, or a stage folder)
//   ultimatetool [OPTIONS] stages                    summary of every legal stage
//   ultimatetool [OPTIONS] lvdscan < PATHS           parse LVDs (archive paths on stdin); tabulate the
//                                                    attribute kind bits against the normals
//   ultimatetool [OPTIONS] extract ARCPATH OUT       one archive file to OUT (may be inside or outside the repo)
//   ultimatetool acmd FILE [FUNCTION]                translate a community-dump file (ult_acmd.h, the
//                                                    cross-check input) to core IR and print it
//   ultimatetool [OPTIONS] acmdscan DIR [FIGHTER]    translate a whole dump directory; totals, op
//                                                    classes, coverage against FIGHTER's motion list
//   ultimatetool acmddiff DIR_A DIR_B [--list]       translate two dumps (e.g. the repo's beta and
//                                                    main branches) and compare the IR per script
//   ultimatetool acmdx FILE [AGENT [SCRIPT]]         translate a module extracted from the game's code
//                                                    (tools/ultimate_acmd_extract.py -> *.acmd): totals,
//                                                    or an agent's scripts' IR
//   ultimatetool acmdcmp FILE DUMPDIR [--list|--diffs|--show AGENT/SCRIPT]
//                                                    the extracted scripts against a community dump
//                                                    (smashline/<fighter>): identical IR, the same
//                                                    behaviour, different only when fast-forwarded,
//                                                    different
// ULT_LUA_CONSTS=lua_const.rs (default cache/ultimate/labels/lua_const.rs) resolves constants to
// values (skyline-smash). check also checks Fox's
// nair from cache/ultimate/acmd/fox.acmd (ULT_ACMD_DIR), and from the dump when ULT_ACMD_FOX names
// its smashline/fox/fox directory.
//   ultimatetool [OPTIONS] check                     compare imported values with known 13.0.2
//                                                    ones (see research/ultimate/claims.toml)
// OPTIONS: --arc data.arc (default $ULT_ARC), --cache DIR (default cache/ultimate/arc),
// --labels DIR (default cache/ultimate/labels).
// MOTION is an index or a motion name ("run", "attack_air_n").
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ult_acmd.h"
#include "ult_fighter.h"
#include "ult_stage.h"
#include "sm_cache.h"

typedef struct Ctx {
    UltFs *fs;
    UltGame game;
    bool have_game;
    const char *labels_dir;
} Ctx;

static bool open_game(Ctx *c)
{
    if (c->have_game) return true;
    if (!ult_game_open(&c->game, c->fs, c->labels_dir)) {
        fprintf(stderr, "ultimatetool: %s\n", c->game.err);
        return false;
    }
    c->have_game = true;
    return true;
}

static bool load_fighter(Ctx *c, const char *name, UltFighter *f)
{
    if (!open_game(c)) return false;
    if (ult_fighter_load(&c->game, name, f)) return true;
    fprintf(stderr, "ultimatetool: %s\n", f->err);
    ult_fighter_free(f);
    return false;
}

static const char *lab(Ctx *c, u64 h, char *buf, size_t n) { return ult_label_or_hex(c->game.labels, h, buf, n); }

static int cmd_kinds(Ctx *c)
{
    if (!open_game(c)) return 1;
    for (u32 i = 0; i < ult_game_nkinds(&c->game); i++) {
        const char *n = ult_game_kind_name(&c->game, i);
        printf("  %3u  %s\n", i, n ? n : "?");
    }
    return 0;
}

static int cmd_params(Ctx *c, const char *name)
{
    if (!open_game(c)) return 1;
    if (!strcmp(name, "common")) {
        ult_prc_dump(stdout, &c->game.common.root, c->game.labels, 0, "common.prc");
        return 0;
    }
    UltFighter f;
    if (!load_fighter(c, name, &f)) return 1;
    printf("%s: fighter_param_table[%d]\n", f.name, f.kind);
    ult_prc_dump(stdout, f.fp, c->game.labels, 1, "");
    ult_fighter_free(&f);
    return 0;
}

static int cmd_vl(Ctx *c, const char *name)
{
    UltFighter f;
    if (!load_fighter(c, name, &f)) return 1;
    if (!f.have_vl) { fprintf(stderr, "ultimatetool: %s has no vl.prc\n", name); ult_fighter_free(&f); return 1; }
    ult_prc_dump(stdout, &f.vl.root, c->game.labels, 0, "vl.prc");
    ult_fighter_free(&f);
    return 0;
}

static int cmd_prc(Ctx *c, const char *path)
{
    if (!open_game(c)) return 1;
    u32 n;
    u8 *b = ult_fs_read(c->fs, path, &n);
    if (!b) { fprintf(stderr, "ultimatetool: no %s\n", path); return 1; }
    UltPrc p;
    char e[128];
    if (!ult_prc_parse(b, n, &p, e, sizeof e)) { fprintf(stderr, "ultimatetool: %s: %s\n", path, e); free(b); return 1; }
    free(b);
    ult_prc_dump(stdout, &p.root, c->game.labels, 0, path);
    ult_prc_free(&p);
    return 0;
}

static int cmd_motions(Ctx *c, const char *name, bool clips)
{
    UltFighter f;
    if (!load_fighter(c, name, &f)) return 1;
    if (!f.have_motions) { fprintf(stderr, "ultimatetool: %s: no motion list (%s)\n", name, f.err); ult_fighter_free(&f); return 1; }
    char b1[32], b2[32], b3[32];
    u32 named = 0;
    for (u32 i = 0; i < f.motions.n; i++) named += ult_label(c->game.labels, f.motions.m[i].kind) != NULL;
    if (clips) printf("%s: fetched %u animation files\n", f.name, ult_fighter_fetch_anims(&f));
    printf("%s: %u motions (%u named), folder %s\n", f.name, f.motions.n, named, lab(c, f.motions.folder, b1, sizeof b1));
    printf("  idx  motion kind                    flags blend game script                 animation                 extra (xlu, cancel)\n");
    for (u32 i = 0; i < f.motions.n; i++) {
        const UltMotion *m = &f.motions.m[i];
        printf("  %3u  %-30s %04x  %3u  %-28s %-25s", i, lab(c, m->kind, b1, sizeof b1), m->flags, m->blend_frames,
               lab(c, m->game_script, b2, sizeof b2), m->nanims ? lab(c, m->anim[0], b3, sizeof b3) : "-");
        if (m->have_extra) printf(" %u-%u %u%s", m->xlu_start, m->xlu_end, m->cancel_frame, m->no_stop_intp ? " nsi" : "");
        if (clips && m->nanims) {
            UltClipInfo ci;
            const Clip *cl = ult_fighter_clip(&f, i, &ci, NULL);
            if (cl) printf("  end %.0f%s%s", cl->length, cl->loops ? " loop" : "", ci.root_moves ? " root" : "");
            else printf("  (no clip: %s)", f.err);
            ult_clip_free(cl);
        }
        putchar('\n');
    }
    ult_fighter_free(&f);
    return 0;
}

static int cmd_skeleton(Ctx *c, const char *name)
{
    UltFighter f;
    if (!load_fighter(c, name, &f)) return 1;
    if (!f.have_skel) { fprintf(stderr, "ultimatetool: %s: no skeleton (%s)\n", name, f.err); ult_fighter_free(&f); return 1; }
    printf("%s: %u bones, Trans %d, Top %d\n", f.name, f.skel.nbones, f.skel.trans, f.skel.top);
    for (u32 i = 0; i < f.skel.nbones; i++) {
        const UltBone *b = &f.skel.bone[i];
        printf("  %3u %-24s parent %3d  T(%.4g %.4g %.4g) R(%.4g %.4g %.4g) S(%.4g %.4g %.4g)\n", i, b->name, b->parent, b->t.x,
               b->t.y, b->t.z, b->r.x, b->r.y, b->r.z, b->s.x, b->s.y, b->s.z);
    }
    ult_fighter_free(&f);
    return 0;
}

static int cmd_clip(Ctx *c, const char *name, const char *motion, const char *joint)
{
    UltFighter f;
    if (!load_fighter(c, name, &f)) return 1;
    s32 k = ult_fighter_motion(&f, motion);
    UltClipInfo ci;
    UltAnim a;
    const Clip *cl = k >= 0 ? ult_fighter_clip(&f, (u32)k, &ci, &a) : NULL;
    if (!cl) { fprintf(stderr, "ultimatetool: %s has no animation for %s %s\n", name, motion, f.err); ult_fighter_free(&f); return 1; }
    char b1[32], path[192];
    ult_fighter_anim_path(&f, (u32)k, 0, path, sizeof path);
    printf("%s motion %d %s -> %s: SSBH anim %u.%u, final frame %.0f (%u frames), %s\n", f.name, k,
           lab(c, f.motions.m[k].kind, b1, sizeof b1), path, a.major, a.minor, a.final_frame, ci.frames,
           cl->loops ? "loops" : "no loop");
    printf("  transform tracks %u (%u bones, %u not in the skeleton), other tracks %u; compression direct/const/compressed/constant %u/%u/%u/%u\n",
           a.ntracks, ci.mapped, ci.unmapped, a.nother, a.fmt[1], a.fmt[2], a.fmt[4], a.fmt[5]);
    u32 wj;
    f32 wf, whole, gap, err = ult_clip_quat_error(&a, cl, &wj, &wf, &whole, &gap);
    printf("  core tracks %u (%zu bytes; %zu as per-frame segments with Euler rotations); root %s\n", cl->ntracks, ci.bytes,
           ci.bytes_segments, ci.root_moves ? "moves" : "static");
    printf("  rotation vs the file's quaternions (nlerp in double): worst %.5f deg (%s, frame %.1f), at whole frames %.5f deg; "
           "nlerp vs slerp up to %.4f deg\n",
           err * 57.29578F, f.have_skel && wj < f.skel.nbones ? f.skel.bone[wj].name : "?", wf, whole * 57.29578F, gap * 57.29578F);
    s32 j = joint ? ult_skeleton_find(&f.skel, joint) : f.skel.trans;
    if (j >= 0) {
        const AnimTrack *tx = anim_find_track(cl, (u16)j, SM_CH_TRA_X), *ty = anim_find_track(cl, (u16)j, SM_CH_TRA_Y),
                        *tz = anim_find_track(cl, (u16)j, SM_CH_TRA_Z);
        printf("  %s translation per frame%s:\n", f.skel.bone[j].name, tx ? "" : " (no track: rest pose)");
        for (u32 fr = 0; tx && fr < ci.frames; fr++)
            printf("    %3u  %10.5f %10.5f %10.5f\n", fr, anim_track_eval(tx, (f32)fr), anim_track_eval(ty, (f32)fr),
                   anim_track_eval(tz, (f32)fr));
        const AnimTrack *rq = anim_find_track(cl, (u16)j, SM_CH_ROT_Q);
        printf("  %s rotation (quaternion x y z w) per frame%s:\n", f.skel.bone[j].name, rq ? "" : " (no quaternion track)");
        for (u32 fr = 0; rq && fr < ci.frames; fr++) {
            f32 q[4];
            anim_track_eval_quat(rq, (f32)fr, q);
            printf("    %3u  %10.5f %10.5f %10.5f %10.5f\n", fr, q[0], q[1], q[2], q[3]);
        }
        const AnimTrack *sx = anim_find_track(cl, (u16)j, SM_CH_SCA_X), *sy = anim_find_track(cl, (u16)j, SM_CH_SCA_Y),
                        *sz = anim_find_track(cl, (u16)j, SM_CH_SCA_Z);
        printf("  %s scale per frame%s:\n", f.skel.bone[j].name, sx ? "" : " (no track)");
        for (u32 fr = 0; sx && fr < ci.frames; fr++)
            printf("    %3u  %10.5f %10.5f %10.5f\n", fr, anim_track_eval(sx, (f32)fr), sy ? anim_track_eval(sy, (f32)fr) : 1.0F,
                   sz ? anim_track_eval(sz, (f32)fr) : 1.0F);
    }
    ult_anim_free(&a);
    ult_clip_free(cl);
    ult_fighter_free(&f);
    return 0;
}

static const char *const kKind[] = { "floor", "ceil", "rwall", "lwall" };

static int cmd_stage(Ctx *c, const char *id, const char *lvd)
{
    const UltStageDef *def = ult_stage_def(id);
    UltStageDef tmp = { id, id, id, lvd, NULL };
    if (!def) {
        if (!lvd) { fprintf(stderr, "ultimatetool: unknown stage %s (give its LVD file name too)\n", id); return 1; }
        def = &tmp;
    }
    Stage st;
    UltStageInfo in;
    if (!ult_stage_load(c->fs, def, lvd, &st, &in)) { fprintf(stderr, "ultimatetool: cannot load %s\n", in.path); return 1; }
    printf("%s (%s) LVD v%u: %u collisions (%u drop-through, %u dynamic), %u segments, %u ledges, %u cliffs (%u mismatched),\n"
           "  kinds: %u from the normal (no single kind bit), %u disagree with the normal, %u zero normals; %u spawns, %u respawns\n",
           in.path, def->name, in.version, in.ncollisions, in.npass, in.dynamic_collisions, in.nsegments, in.nledges, in.ncliffs,
           in.cliff_mismatch, in.kind_from_normal, in.kind_mismatch, in.zero_normals, in.nspawns, in.nrespawns);
    for (s32 i = 0; i < st.nlines; i++) {
        const StageLine *l = &st.lines[i];
        Vec2 a = stage_line_p0(&st, i), b = stage_line_p1(&st, i);
        const StageVertex *v = stage_line_surf(&st, i, 0);
        printf("  %3d %-5s obj %2d (%9.4f,%9.4f) -> (%9.4f,%9.4f) prev %3d next %3d flags %x mat %2u attr %08X\n", i, kKind[l->kind],
               l->object, a.x, a.y, b.x, b.y, l->prev, l->next, v->flags, v->material, v->game_flags);
    }
    if (in.ndyn) {
        DataArena ar;
        u32 word;
        bool mv = ult_stage_dyn_build(c->fs, def, &in, &st, &ar, &word);
        printf("  dynamic collisions: %u animated, %u static (the bone does not move), %u unresolved%s\n", in.dyn_animated, in.dyn_static, in.dyn_unresolved,
               mv ? "" : " (no motion table)");
        for (s32 i = 0; mv && i < in.ndyn; i++) {
            const StageObject *so = &st.objects[in.dyn[i].object];
            if (so->offset.x != 0.0F || so->offset.y != 0.0F)
                printf("    obj %d at the match start: offset (%.3f, %.3f) lin (%.4f %.4f %.4f %.4f)\n", in.dyn[i].object, so->offset.x, so->offset.y,
                       so->lin[0], so->lin[1], so->lin[2], so->lin[3]);
        }
        if (mv) data_arena_free(&ar);
    }
    for (s32 i = 0; i < in.ndyn; i++)
        printf("  dynamic obj %d name '%s' bone '%s' off (%g,%g,%g)\n", in.dyn[i].object, in.dyn[i].name, in.dyn[i].bone, in.dyn[i].off.x, in.dyn[i].off.y, in.dyn[i].off.z);
    for (s32 i = 0; i < st.npoints; i++)
        printf("  point %s %d (%.4f, %.4f)\n", st.points[i].kind == SM_POINT_SPAWN ? "spawn" : "respawn", st.points[i].index,
               st.points[i].pos.x, st.points[i].pos.y);
    printf("  blast l %g r %g t %g b %g; camera l %g r %g t %g b %g; bounds l %g r %g t %g b %g\n", st.blast.left, st.blast.right,
           st.blast.top, st.blast.bottom, st.camera.left, st.camera.right, st.camera.top, st.camera.bottom, st.bounds.left,
           st.bounds.right, st.bounds.top, st.bounds.bottom);
    ult_stage_free(&st);
    return 0;
}

// A stage set's skeleton and animation: the bones' rest world positions and each animated node's translation at a few frames.
static int cmd_sanim(Ctx *c, const char *folder, const char *set, const char *motion)
{
    char path[256];
    u32 n;
    snprintf(path, sizeof path, "stage/%s/normal/model/%s/model.nusktb", folder, set);
    u8 *b = ult_fs_read(c->fs, path, &n);
    UltSkeleton sk;
    char err[128];
    if (!b || !ult_skeleton_load(b, n, &sk, err, sizeof err)) { fprintf(stderr, "ultimatetool: %s: %s\n", path, b ? err : "missing"); return 1; }
    free(b);
    printf("%s: %u bones\n", path, sk.nbones);
    for (u32 i = 0; i < sk.nbones; i++)
        printf("  bone %2u parent %2d %-40s t (%8.3f %8.3f %8.3f) r (%6.3f %6.3f %6.3f) s (%5.3f %5.3f %5.3f)\n", i, sk.bone[i].parent, sk.bone[i].name, sk.bone[i].t.x,
               sk.bone[i].t.y, sk.bone[i].t.z, sk.bone[i].r.x, sk.bone[i].r.y, sk.bone[i].r.z, sk.bone[i].s.x, sk.bone[i].s.y, sk.bone[i].s.z);
    snprintf(path, sizeof path, "stage/%s/normal/motion/%s/%s.nuanmb", folder, set, motion ? motion : "00");
    if (!motion) snprintf(path, sizeof path, "stage/%s/normal/motion/%s/%s_00.nuanmb", folder, set, set);
    b = ult_fs_read(c->fs, path, &n);
    UltAnim an;
    if (!b || !ult_anim_parse(b, n, &sk, &an, err, sizeof err)) { printf("no animation (%s)\n", path); return 0; }
    free(b);
    printf("%s: final frame %g, %u transform tracks\n", path, (double)an.final_frame, an.ntracks);
    for (u32 i = 0; i < an.ntracks; i++) {
        const UltTransformTrack *t = &an.t[i];
        printf("  track %-40s joint %2d frames %u comp %u flags %u\n", t->node, t->joint, t->frames, t->compression, t->tflags);
        u32 f[5] = { 0, t->frames / 4, t->frames / 2, t->frames * 3 / 4, t->frames ? t->frames - 1 : 0 };
        const char *step = getenv("SANIM_STEP");   // every STEP-th frame instead of five
        for (u32 k = 0; step && t->frames > 1 && k < t->frames; k += (u32)atoi(step)) {
            const f32 *v = t->v[k];
            printf("    f%-5u t (%.3f %.3f %.3f) q (%.4f %.4f %.4f %.4f)\n", k, v[7], v[8], v[9], v[3], v[4], v[5], v[6]);
        }
        for (int k = 0; !step && k < 5 && t->frames; k++) {
            const f32 *v = t->v[f[k]];
            printf("    f%-5u s (%.3f %.3f %.3f) q (%.4f %.4f %.4f %.4f) t (%.3f %.3f %.3f)\n", f[k], v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9]);
        }
    }
    return 0;
}

// Attribute kind bits against the normal's kind, over every LVD path read from stdin.
static int cmd_lvdscan(Ctx *c)
{
    char line[512];
    u32 tot[4][4] = { { 0 } }, files = 0, bad = 0, segs = 0;
    const char *pl[512];
    char (*buf)[256] = malloc(sizeof *buf * 512);
    u32 np = 0;
    while (fgets(line, sizeof line, stdin) && np < 512) {
        line[strcspn(line, "\r\n")] = 0;
        if (!*line) continue;
        snprintf(buf[np], sizeof buf[np], "%s", line);
        pl[np] = buf[np];
        np++;
    }
    ult_fs_fetch(c->fs, pl, np);
    for (u32 i = 0; i < np; i++) {
        u32 n;
        u8 *b = ult_fs_read(c->fs, pl[i], &n);
        Stage st;
        UltStageInfo in;
        memset(&in, 0, sizeof in);
        if (!b || !ult_stage_parse(b, n, &st, &in)) { bad++; printf("  failed: %s (%s, LVD v%u, unknown versions %u)\n", pl[i], b ? "parse" : "missing", in.version, in.unknown_versions); free(b); continue; }
        free(b);
        files++;
        segs += in.nsegments;
        for (int x = 0; x < 4; x++)
            for (int y = 0; y < 4; y++) tot[x][y] += in.bit_vs_normal[x][y];
        ult_stage_free(&st);
    }
    free(buf);
    printf("%u LVDs parsed (%u failed), %u segments. Attribute bit x the normal's kind (floor ceil rwall lwall):\n", files, bad, segs);
    static const char *const nm[4] = { "bit 8 (right)", "bit 9 (left)", "bit 10 (upper)", "bit 11 (under)" };
    for (int x = 0; x < 4; x++) printf("  %-15s %6u %6u %6u %6u\n", nm[x], tot[x][0], tot[x][1], tot[x][2], tot[x][3]);
    return bad ? 1 : 0;
}

static int cmd_stages(Ctx *c)
{
    int bad = 0;
    for (int i = 0; i < kUltNumLegalStages; i++) {
        const UltStageDef *d = &kUltLegalStages[i];
        Stage st;
        UltStageInfo in;
        if (!ult_stage_load(c->fs, d, NULL, &st, &in)) { printf("  %-22s cannot load %s\n", d->name, in.path); bad++; continue; }
        f32 top = -1e9F, left = 1e9F, right = -1e9F;
        for (s32 l = 0; l < st.nlines; l++) {
            if (st.lines[l].kind != SM_LINE_FLOOR || (stage_line_surf(&st, l, 0)->flags & SM_SURF_PASS)) continue;
            Vec2 a = stage_line_p0(&st, l), b = stage_line_p1(&st, l);
            if (a.y > top) top = a.y;
            if (a.x < left) left = a.x;
            if (b.x > right) right = b.x;
        }
        printf("  %-22s v%-2u %2u coll %3u seg %u pass %u dyn %u ledges %u spawns; main floor x %.2f..%.2f y<=%.2f; blast l %g r %g t %g b %g; "
               "kind from normal %u, mismatch %u, cliff mismatch %u\n",
               d->name, in.version, in.ncollisions, in.nsegments, in.npass, in.dynamic_collisions, in.nledges, in.nspawns, left,
               right, top, st.blast.left, st.blast.right, st.blast.top, st.blast.bottom, in.kind_from_normal, in.kind_mismatch,
               in.cliff_mismatch);
        ult_stage_free(&st);
    }
    return bad ? 1 : 0;
}


// --- ACMD evaluation prototype (ult_acmd.h: community dump text, UNVERIFIED) -----------------------

static char *slurp(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)n + 1);
    size_t got = fread(b, 1, (size_t)n, f);
    fclose(f);
    b[got] = 0;
    return b;
}

static UltConsts *load_consts(void)
{
    const char *p = getenv("ULT_LUA_CONSTS");
    if (!p) return ult_consts_load(sm_cache_default_dir(3, "ultimate/labels/lua_const.rs"));   // (engine/frontend/ultprep.c copies it there)
    UltConsts *c = ult_consts_load(p);
    if (!c) fprintf(stderr, "ultimatetool: cannot read %s\n", p);
    return c;
}

static int cmd_acmd(const char *file, const char *fn)
{
    char *text = slurp(file);
    if (!text) { fprintf(stderr, "ultimatetool: cannot read %s\n", file); return 1; }
    UltConsts *consts = load_consts();
    UltAcmdFile f;
    UltAcmdDiag d;
    memset(&d, 0, sizeof d);
    ult_acmd_translate(text, consts, &f, &d);
    printf("%s: UNVERIFIED community-dump translation (ult_acmd.h): %u functions, %u statements, %u calls; unparsed %u, "
           "complex conditions %u, expression args %u, constants unresolved %u (table: %u), common calls %u, unbalanced %u\n",
           file, d.functions, d.statements, d.calls, d.unparsed, d.complex_conds, d.expr_args, d.const_unresolved,
           ult_consts_count(consts), d.common_calls, d.unbalanced);
    for (u32 i = 0; i < f.n; i++) {
        if (fn && strcmp(fn, f.s[i].name)) continue;
        printf("%s (%u IR words):\n", f.s[i].name, f.s[i].script->nwords);
        ult_acmd_dump(stdout, f.s[i].script, NULL);
    }
    ult_acmd_file_free(&f);
    ult_consts_free(consts);
    free(text);
    return 0;
}

#include <dirent.h>

typedef struct Scan {
    UltAcmdDiag d;
    u32 files, scripts, cat[ULT_NCAT], other_names;
    UltConsts *consts;
    const UltMotionList *ml;      // fighter body motion list (NULL: skip coverage)
    u32 game_in_list, game_not_in_list;
    char other[64][64];
    u32 nother;
} Scan;

static void scan_file(Scan *s, const char *path)
{
    char *text = slurp(path);
    if (!text) return;
    UltAcmdFile f;
    ult_acmd_translate(text, s->consts, &f, &s->d);
    s->files++;
    for (u32 i = 0; i < f.n; i++) {
        s->scripts++;
        if (f.s[i].category >= 0) s->cat[f.s[i].category]++;
        if (f.s[i].category == ULT_CAT_GAME && s->ml) {
            u64 h = ult_hash40(f.s[i].name);
            bool found = false;
            for (u32 m = 0; m < s->ml->n && !found; m++) found = s->ml->m[m].game_script == h;
            if (found) s->game_in_list++;
            else s->game_not_in_list++;
        }
        // Collect call names that fell through to OTHER (the class table's gaps).
        const Script *sc = f.s[i].script;
        for (u32 pc = 0; pc < sc->nwords;) {
            u32 hd = sc->words[pc], n = SM_SCRIPT_NARGS(hd);
            if (SM_SCRIPT_OP(hd) == SOP_GAME && sc->words[pc + 1] == ULT_SOP_OTHER) {
                char b[32];
                const char *nm = ult_label_or_hex(ult_acmd_names(), sc->words[pc + 2], b, sizeof b);
                bool seen = false;
                for (u32 k = 0; k < s->nother && !seen; k++) seen = !strcmp(s->other[k], nm);
                if (!seen && s->nother < 64) snprintf(s->other[s->nother++], 64, "%s", nm);
            }
            pc += 1 + n;
        }
    }
    ult_acmd_file_free(&f);
    free(text);
}

static void scan_dir(Scan *s, const char *dir)
{
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char p[1024];
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        size_t n = strlen(e->d_name);
        if (n > 4 && !strcmp(e->d_name + n - 4, ".txt")) scan_file(s, p);
        else scan_dir(s, p);
    }
    closedir(d);
}

static int cmd_acmdscan(Ctx *c, const char *dir, const char *fighter)
{
    Scan s;
    memset(&s, 0, sizeof s);
    s.consts = load_consts();
    UltFighter f;
    bool have_f = fighter && load_fighter(c, fighter, &f);
    if (have_f && f.have_motions) s.ml = &f.motions;
    scan_dir(&s, dir);
    const UltAcmdDiag *d = &s.d;
    printf("%s: UNVERIFIED community-dump translation: %u files, %u scripts (game %u, effect %u, sound %u, expression %u)\n", dir,
           s.files, s.scripts, s.cat[0], s.cat[1], s.cat[2], s.cat[3]);
    printf("  %u statements, %u calls; unparsed %u (first: %s), complex conditions %u, expression args %u, constants "
           "unresolved %u (table %u), common-script calls %u, unbalanced %u\n",
           d->statements, d->calls, d->unparsed, d->first_unparsed[0] ? d->first_unparsed : "-", d->complex_conds, d->expr_args,
           d->const_unresolved, ult_consts_count(s.consts), d->common_calls, d->unbalanced);
    for (int o = 0; o < ULT_SOP_COUNT; o++)
        if (d->op_count[o]) printf("    %-11s %u\n", ult_sop_name((u32)o), d->op_count[o]);
    if (s.ml) printf("  game scripts named in %s's body motion list: %u; not in it (weapons, or scripts the list doesn't name): %u\n",
                     fighter, s.game_in_list, s.game_not_in_list);
    printf("  calls with no class (OTHER): %u names:", s.nother);
    for (u32 k = 0; k < s.nother; k++) printf(" %s", s.other[k]);
    putchar('\n');
    if (have_f) ult_fighter_free(&f);
    ult_consts_free(s.consts);
    return d->unparsed || d->unbalanced ? 1 : 0;
}

// acmddiff: translate two dumps of the same fighter (e.g. the repo's beta and main branches) and
// compare the IR script by script: identical, differing only in cosmetic threads, differing.
typedef struct Coll { char (*key)[160]; Script **s; u32 n, cap; UltAcmdFile *files; u32 nfiles, capfiles; UltConsts *consts; } Coll;

static void coll_dir(Coll *c, const char *root, const char *rel)
{
    char dir[1024];
    snprintf(dir, sizeof dir, "%s%s%s", root, *rel ? "/" : "", rel);
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char r[512], p[1200];
        snprintf(r, sizeof r, "%s%s%s", rel, *rel ? "/" : "", e->d_name);
        snprintf(p, sizeof p, "%s/%s", root, r);
        size_t n = strlen(e->d_name);
        if (!(n > 4 && !strcmp(e->d_name + n - 4, ".txt"))) { coll_dir(c, root, r); continue; }
        char *text = slurp(p);
        if (!text) continue;
        if (c->nfiles == c->capfiles) c->files = realloc(c->files, sizeof *c->files * (c->capfiles = c->capfiles ? c->capfiles * 2 : 256));
        UltAcmdFile *f = &c->files[c->nfiles++];
        UltAcmdDiag dg;
        memset(&dg, 0, sizeof dg);
        ult_acmd_translate(text, c->consts, f, &dg);
        free(text);
        // key: agent directory + function name
        char agent[256];
        snprintf(agent, sizeof agent, "%s", rel);
        char *sl = strchr(agent, '/');
        if (sl) *sl = 0;
        for (u32 i = 0; i < f->n; i++) {
            if (c->n == c->cap) {
                c->cap = c->cap ? c->cap * 2 : 1024;
                c->key = realloc(c->key, sizeof *c->key * c->cap);
                c->s = realloc(c->s, sizeof *c->s * c->cap);
            }
            snprintf(c->key[c->n], sizeof c->key[c->n], "%s:%s", agent, f->s[i].name);
            c->s[c->n++] = f->s[i].script;
        }
    }
    closedir(d);
}

// A numeric argument's value: INT, FLOAT, or a CONST (its value).
static bool arg_number(u32 hi, u32 lo, f32 *out)
{
    switch (hi >> 24) {
    case ULT_ARG_INT: *out = (f32)(s32)lo; return true;
    case ULT_ARG_FLOAT: memcpy(out, &lo, 4); return true;
    case ULT_ARG_CONST: *out = (f32)(s64)((u64)(hi & 0xFFFFFF) << 32 | lo); return true;
    default: return false;
    }
}

// Equal IR, where a number is equal whether the dump wrote it as an integer or a float literal
// ("FT_MOTION_RATE(agent, 1)" vs "(agent, 1.0)": the decompiler's choice, not the game's).
static bool ir_equal(const Script *x, const Script *y)
{
    if (x->nwords != y->nwords) return false;
    for (u32 pc = 0; pc < x->nwords;) {
        u32 h = x->words[pc], n = SM_SCRIPT_NARGS(h);
        if (h != y->words[pc]) return false;
        u32 first = SM_SCRIPT_OP(h) == SOP_GAME ? 5 : n + 1;   // SOP_GAME args start after a0..a3
        bool local = SM_SCRIPT_OP(h) == SOP_GAME && n >= 4 && x->words[pc + 1] == ULT_SOP_LOCAL;
        for (u32 k = 1; k <= n; k++) {
            u32 wx = x->words[pc + k], wy = y->words[pc + k];
            if (local && k == 2) continue;   // a local's name is the dump's choice
            if (k >= first && (k - first) % 2 == 0 && k + 1 <= n) {
                f32 fx, fy;
                if (arg_number(wx, x->words[pc + k + 1], &fx) && arg_number(wy, y->words[pc + k + 1], &fy) && fx == fy &&
                    ((wx >> 24) == ULT_ARG_CONST) != ((wy >> 24) == ULT_ARG_CONST)) {
                    k++;
                    continue;
                }
            }
            if (k >= first && (k - first) % 2 == 0 && k + 1 <= n) {
                u32 tx = wx >> 24, ty = wy >> 24, vx = x->words[pc + k + 1], vy = y->words[pc + k + 1];
                if ((tx == ULT_ARG_INT || tx == ULT_ARG_FLOAT) && (ty == ULT_ARG_INT || ty == ULT_ARG_FLOAT)) {
                    f32 fx, fy;
                    if (tx == ULT_ARG_INT) fx = (f32)(s32)vx; else memcpy(&fx, &vx, 4);
                    if (ty == ULT_ARG_INT) fy = (f32)(s32)vy; else memcpy(&fy, &vy, 4);
                    if (fx != fy) return false;
                    k++;
                    continue;
                }
            }
            if (wx != wy) return false;
        }
        pc += 1 + n;
    }
    return true;
}

// Trace equivalence: run both scripts on the same answers to their conditions and compare what they
// do (each command with its arguments and the animation frame it runs on). Two translations of one
// Lua script differ in layout where a decompiler duplicated a shared tail, jumped to a jump, or
// flattened a loop; this looks through that. Conditions are free variables named by the condition
// (call, arguments, compare): every evaluation of the same condition in a run gets the same answer.
// is_excute is one more variable. Loops run their count, `loop 0` three times.
typedef struct TBuf { char *p; size_t n, cap; } TBuf;

static void tb_add(TBuf *b, const char *s)
{
    size_t k = strlen(s);
    if (b->n + k + 1 > b->cap) b->p = realloc(b->p, b->cap = (b->n + k + 1) * 2 + 256);
    memcpy(b->p + b->n, s, k + 1);
    b->n += k;
}

// A SOP_GAME op's command text: class, name, arguments (numbers by value).
static void op_text(const u32 *a, u32 n, bool with_cond, char *out, size_t cap)
{
    size_t k = (size_t)snprintf(out, cap, "%u:%08x(", a[0] == ULT_SOP_EXCUTE || a[0] == ULT_SOP_IF ? 0 : a[0], a[1]);
    for (u32 i = 4; i + 1 < n && k + 32 < cap; i += 2) {
        f32 f;
        if (arg_number(a[i], a[i + 1], &f)) k += (size_t)snprintf(out + k, cap - k, "%g,", f);
        else if ((a[i] >> 24) == ULT_ARG_LOCAL) k += (size_t)snprintf(out + k, cap - k, "L,");
        else k += (size_t)snprintf(out + k, cap - k, "%x.%x.%x,", a[i] >> 24, a[i] & 0xFFFFFF, a[i + 1]);
    }
    if (with_cond) snprintf(out + k, cap - k, ")c%u", (a[3] >> 8) & 0xFF);
    else snprintf(out + k, cap - k, ")");
}

typedef struct TVars { char sig[16][256]; u32 n; } TVars;

static int tvar(TVars *v, const char *sig, bool add)
{
    for (u32 i = 0; i < v->n; i++)
        if (!strcmp(v->sig[i], sig)) return (int)i;
    if (!add || v->n == 16) return -1;
    snprintf(v->sig[v->n], sizeof v->sig[0], "%s", sig);
    return (int)v->n++;
}

// The variable a SOP_IF_LOCAL tests: its slot, test and constant.
static void local_sig(const u32 *a, char *out, size_t cap) { snprintf(out, cap, "local%u/%x/%x", a[0], a[1], a[3]); }

static void tcollect(const Script *s, TVars *v)
{
    char b[256];
    for (u32 pc = 0; pc < s->nwords;) {
        u32 h = s->words[pc], n = SM_SCRIPT_NARGS(h);
        const u32 *a = &s->words[pc + 1];
        if (SM_SCRIPT_OP(h) == SOP_GAME && n >= 4 && (a[0] == ULT_SOP_IF || a[0] == ULT_SOP_EXCUTE)) {
            op_text(a, n, true, b, sizeof b);
            tvar(v, a[0] == ULT_SOP_EXCUTE ? "excute" : b, true);
        } else if (SM_SCRIPT_OP(h) == SOP_IF_EXEC) {
            tvar(v, "excute", true);
        } else if (SM_SCRIPT_OP(h) == SOP_IF_LOCAL && n >= 4) {
            local_sig(a, b, sizeof b);
            tvar(v, b, true);
        }
        pc += 1 + n;
    }
}

// The word after the LOOP_END that closes the loop whose body starts at pc.
static u32 loop_exit(const Script *s, u32 pc)
{
    int depth = 0;
    while (pc < s->nwords) {
        u32 h = s->words[pc], op = SM_SCRIPT_OP(h);
        pc += 1 + SM_SCRIPT_NARGS(h);
        if (op == SOP_LOOP_BEGIN) depth++;
        if (op == SOP_LOOP_END && depth-- == 0) return pc;
    }
    return s->nwords;
}

static bool trun(const Script *s, TVars *v, u32 answers, TBuf *out)
{
    u32 loop_pc[16];
    s32 loop_left[16];
    int lsp = 0;
    f32 t = 0;
    char b[512];
    out->n = 0;
    tb_add(out, "");
    for (u32 pc = 0, steps = 0; pc < s->nwords && steps < 20000; steps++) {
        u32 h = s->words[pc], op = SM_SCRIPT_OP(h), n = SM_SCRIPT_NARGS(h);
        const u32 *a = &s->words[pc + 1];
        u32 next = pc + 1 + n;
        f32 f;
        switch (op) {
        case SOP_END: return true;
        case SOP_WAIT_ABS: memcpy(&f, a, 4); if (f > t) t = f; break;
        case SOP_WAIT_REL: memcpy(&f, a, 4); t += f; break;
        case SOP_WAIT_LOOP: snprintf(b, sizeof b, "@%g wrap;", t); tb_add(out, b); t = 0; break;
        case SOP_LOOP_BEGIN:
            if (lsp == 16) return false;
            loop_pc[lsp] = next, loop_left[lsp] = a[0] ? (s32)a[0] : -3, lsp++;   // forever: 3 passes, then stop
            break;
        case SOP_LOOP_END:
            if (!lsp) return false;
            if (loop_left[lsp - 1] < 0 && ++loop_left[lsp - 1] == 0) return true;
            if (loop_left[lsp - 1] < 0 || --loop_left[lsp - 1] > 0) next = loop_pc[lsp - 1];
            else lsp--;
            break;
        case SOP_LOOP_BREAK: if (lsp) lsp--; next = a[0]; break;
        case SOP_EXEC_AT: memcpy(&f, a, 4); snprintf(b, sizeof b, "@%g execute %g;", t, f); tb_add(out, b); break;
        case SOP_IF_EXEC: {
            int k = tvar(v, "excute", false);
            bool val = k >= 0 && ((answers >> k) & 1);
            if (val == (n > 1 && (a[1] & 1))) next = a[0];
            break;
        }
        case SOP_IF_LOCAL: {
            local_sig(a, b, sizeof b);
            int k = tvar(v, b, false);
            if (!(k >= 0 && ((answers >> k) & 1))) next = a[2];
            break;
        }
        case SOP_GOTO:
            next = a[0];
            if (lsp && next == loop_pc[lsp - 1]) {   // `continue`: one more pass used
                if (loop_left[lsp - 1] < 0 && ++loop_left[lsp - 1] == 0) return true;
                if (loop_left[lsp - 1] > 0 && --loop_left[lsp - 1] == 0) {
                    next = loop_exit(s, loop_pc[lsp - 1]);
                    lsp--;
                }
            }
            break;
        case SOP_GAME:
            if (n >= 4 && (a[0] == ULT_SOP_IF || a[0] == ULT_SOP_EXCUTE)) {
                op_text(a, n, true, b, sizeof b);
                int k = tvar(v, a[0] == ULT_SOP_EXCUTE ? "excute" : b, false);
                bool val = k >= 0 && ((answers >> k) & 1);
                bool then = val != ((a[3] & 1) != 0);
                if (!then) next = a[2];
            } else if (n >= 4 && a[0] != ULT_SOP_LOCAL) {
                char c[400];
                op_text(a, n, false, c, sizeof c);
                snprintf(b, sizeof b, "@%g %s;", t, c);
                tb_add(out, b);
            }
            break;
        default: break;
        }
        if (next >= s->nwords) return true;
        pc = next;
    }
    return false;
}

// 1 equivalent, 2 equivalent while is_excute holds (they differ only in what a fast-forwarded
// script skips), 0 not; negative: the same, checked on a subset of the answers (too many conditions).
static int trace_equal(const Script *x, const Script *y)
{
    TVars v = { 0 };
    tcollect(x, &v);
    tcollect(y, &v);
    int ex = tvar(&v, "excute", false);
    TBuf a = { 0 }, b = { 0 };
    bool all = v.n <= 10;
    u32 cases = all ? 1u << v.n : 2 + 2 * v.n;
    int result = 0;
    for (int pass = 0; pass < 2 && !result; pass++) {
        if (pass == 1 && ex < 0) break;
        bool eq = true;
        for (u32 c = 0; c < cases && eq; c++) {
            u32 ans = c;
            if (!all) ans = c == 0 ? 0 : c == 1 ? ~0u : (c & 1) ? ~(1u << (c / 2 - 1)) : 1u << (c / 2 - 1);
            if (pass == 1) ans |= 1u << ex;
            bool okx = trun(x, &v, ans, &a), oky = trun(y, &v, ans, &b);
            eq = okx && oky && a.n == b.n && !memcmp(a.p, b.p, a.n);
        }
        if (eq) result = pass + 1;
    }
    free(a.p), free(b.p);
    return all ? result : -result;
}

static int cmd_acmddiff(const char *a, const char *b, bool list)
{
    Coll ca = { 0 }, cb = { 0 };
    ca.consts = cb.consts = load_consts();
    coll_dir(&ca, a, "");
    coll_dir(&cb, b, "");
    u32 same[ULT_NCAT] = { 0 }, diff[ULT_NCAT] = { 0 }, only_a = 0, only_b = 0;
    for (u32 i = 0; i < ca.n; i++) {
        const char *fn = strchr(ca.key[i], ':') + 1;
        int cat = !strncmp(fn, "game_", 5) ? 0 : !strncmp(fn, "effect_", 7) ? 1 : !strncmp(fn, "sound_", 6) ? 2 : 3;
        u32 j = 0;
        while (j < cb.n && strcmp(ca.key[i], cb.key[j])) j++;
        if (j == cb.n) { only_a++; continue; }
        bool eq = ir_equal(ca.s[i], cb.s[j]);
        if (eq) same[cat]++;
        else {
            diff[cat]++;
            if (list && cat == 0) printf("  differs: %s\n", ca.key[i]);
        }
    }
    for (u32 j = 0; j < cb.n; j++) {
        u32 i = 0;
        while (i < ca.n && strcmp(ca.key[i], cb.key[j])) i++;
        only_b += i == ca.n;
    }
    static const char *const cn[] = { "game", "effect", "sound", "expression" };
    printf("%s vs %s: %u / %u scripts; only in the first %u, only in the second %u\n", a, b, ca.n, cb.n, only_a, only_b);
    for (int k = 0; k < ULT_NCAT; k++) printf("  %-10s identical IR %4u, different %4u\n", cn[k], same[k], diff[k]);
    for (u32 i = 0; i < ca.nfiles; i++) ult_acmd_file_free(&ca.files[i]);
    for (u32 i = 0; i < cb.nfiles; i++) ult_acmd_file_free(&cb.files[i]);
    free(ca.files), free(cb.files), free(ca.key), free(cb.key), free(ca.s), free(cb.s);
    ult_consts_free(ca.consts);
    return 0;
}

// --- ACMD from the game's code (tools/ultimate_acmd_extract.py -> cache/ultimate/acmd/*.acmd) ------

static void print_diag(const char *what, const UltAcmdDiag *d, const UltConsts *consts)
{
    printf("%s: %u scripts, %u statements, %u calls; conditions folded %u, on locals %u (%u game IFs); execute %u; locals per script "
           "up to %u (%u past %u); loop exits %u; scripts inlined %u; common scripts inlined %u, left as calls %u; "
           "unknown ops %u; expression args %u; constants unresolved %u (table %u)\n",
           what, d->functions, d->statements, d->calls, d->fused_conds, d->local_conds, d->local_conds_game, d->executes, d->max_locals,
           d->locals_over, SM_SCRIPT_LOCALS, d->loop_exits, d->inlined, d->common_inlined, d->common_calls, d->unknown_ops,
           d->expr_args, d->const_unresolved, ult_consts_count(consts));
}

// acmdx FILE [AGENT [SCRIPT]]: translate an extracted module; print totals, or one agent's
// scripts' IR. Common scripts are inlined from common.acmd next to FILE when it exists.
static int cmd_acmdx(const char *file, const char *agent, const char *fn)
{
    char *text = slurp(file);
    if (!text) { fprintf(stderr, "ultimatetool: cannot read %s\n", file); return 1; }
    char cpath[1024];
    snprintf(cpath, sizeof cpath, "%s", file);
    char *sl = strrchr(cpath, '/');
    snprintf(sl ? sl + 1 : cpath, sizeof cpath - (size_t)(sl ? sl + 1 - cpath : 0), "common.acmd");
    char *common = slurp(cpath);
    UltConsts *consts = load_consts();
    UltAcmdFile f;
    UltAcmdDiag d;
    memset(&d, 0, sizeof d);
    bool ok = ult_acmd_translate_ext(text, common, consts, &f, &d);
    print_diag(file, &d, consts);
    if (!ok) fprintf(stderr, "ultimatetool: %s: no scripts\n", file);
    for (u32 o = 0; o < ULT_SOP_COUNT; o++)
        if (d.op_count[o] && !agent) printf("    %-11s %u\n", ult_sop_name(o), d.op_count[o]);
    for (u32 i = 0; ok && agent && i < f.n; i++) {
        if (strcmp(agent, f.s[i].agent) || (fn && strcmp(fn, f.s[i].name))) continue;
        printf("%s/%s (%u IR words):\n", f.s[i].agent, f.s[i].name, f.s[i].script->nwords);
        ult_acmd_dump(stdout, f.s[i].script, NULL);
    }
    if (ok) ult_acmd_file_free(&f);
    ult_consts_free(consts);
    free(text), free(common);
    return ok ? 0 : 1;
}

// acmdcmp FILE DUMPDIR [--list|--show AGENT/SCRIPT]: the extracted scripts (the game's code) against
// a community dump (smashline/<fighter>, one directory per agent), IR against IR per agent/script.
static int cmd_acmdcmp(const char *file, const char *dumpdir, const char *opt, const char *arg)
{
    char *text = slurp(file);
    if (!text) { fprintf(stderr, "ultimatetool: cannot read %s\n", file); return 1; }
    Coll cb = { 0 };
    cb.consts = load_consts();
    UltAcmdFile f;
    UltAcmdDiag d;
    memset(&d, 0, sizeof d);
    if (!ult_acmd_translate_ext(text, NULL, cb.consts, &f, &d)) { fprintf(stderr, "ultimatetool: %s: no scripts\n", file); return 1; }
    coll_dir(&cb, dumpdir, "");
    static const char *const cn[] = { "game", "effect", "sound", "expression" };
    u32 same[ULT_NCAT] = { 0 }, equiv[ULT_NCAT] = { 0 }, ffwd[ULT_NCAT] = { 0 }, diff[ULT_NCAT] = { 0 };
    u32 only_x[ULT_NCAT] = { 0 }, only_d = 0;
    bool *matched = calloc(cb.n + 1, 1);
    bool list = opt && !strcmp(opt, "--list");
    for (u32 i = 0; i < f.n; i++) {
        char key[160];
        snprintf(key, sizeof key, "%s:%s", f.s[i].agent, f.s[i].name);
        int cat = f.s[i].category < 0 ? 3 : f.s[i].category;
        u32 j = 0;
        while (j < cb.n && strcmp(key, cb.key[j])) j++;
        if (j == cb.n) {
            only_x[cat]++;
            if (list) printf("  only extracted: %s\n", key);
            continue;
        }
        matched[j] = true;
        bool eq = ir_equal(f.s[i].script, cb.s[j]);
        int te = eq ? 1 : trace_equal(f.s[i].script, cb.s[j]);
        int ta = te < 0 ? -te : te;
        if (eq) same[cat]++;
        else if (ta == 1) equiv[cat]++;
        else if (ta == 2) ffwd[cat]++;
        else diff[cat]++;
        if (!eq && list)
            printf("  %s%s: %s\n", ta == 1 ? "same behaviour" : ta == 2 ? "differs only when fast-forwarded" : "differs",
                   te < 0 ? " (partly checked)" : "", key);
        if (ta != 1 && opt && !strcmp(opt, "--diffs")) {
            printf("== extracted %s\n", key);
            ult_acmd_dump(stdout, f.s[i].script, NULL);
            printf("== dump %s\n", key);
            ult_acmd_dump(stdout, cb.s[j], NULL);
        }
        if (opt && !strcmp(opt, "--show") && arg) {
            char want[160];
            snprintf(want, sizeof want, "%s", arg);
            char *sl = strchr(want, '/');
            if (sl) *sl = ':';
            if (!strcmp(want, key)) {
                printf("== extracted %s\n", key);
                ult_acmd_dump(stdout, f.s[i].script, NULL);
                printf("== dump %s\n", key);
                ult_acmd_dump(stdout, cb.s[j], NULL);
            }
        }
    }
    for (u32 j = 0; j < cb.n; j++)
        if (!matched[j]) {
            only_d++;
            if (list) printf("  only in the dump: %s\n", cb.key[j]);
        }
    printf("%s vs %s: %u extracted scripts, %u in the dump; only in the dump %u\n", file, dumpdir, f.n, cb.n, only_d);
    for (int k = 0; k < ULT_NCAT; k++)
        printf("  %-10s identical IR %5u, same behaviour %5u, differ only when fast-forwarded %5u, differ %5u, only "
               "extracted %5u\n", cn[k], same[k], equiv[k], ffwd[k], diff[k], only_x[k]);
    free(matched);
    ult_acmd_file_free(&f);
    for (u32 i = 0; i < cb.nfiles; i++) ult_acmd_file_free(&cb.files[i]);
    free(cb.files), free(cb.key), free(cb.s);
    ult_consts_free(cb.consts);
    free(text);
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
    printf("  %s  %-70s got %.9g want %.9g\n", ok ? "PASS" : "FAIL", what, got, want);
}

// Fox's nair: first hitbox wait, first HITBOX damage, the clear_all frame.
static void check_nair(const UltAcmdScript *s, const char *src)
{
    f32 first_wait = -1, clear_at = -1, at = 0, dmg = -1;
    for (u32 pc = 0; s && pc < s->script->nwords;) {
        u32 h = s->script->words[pc], n = SM_SCRIPT_NARGS(h);
        const u32 *a = &s->script->words[pc + 1];
        if (SM_SCRIPT_OP(h) == SOP_WAIT_ABS) memcpy(&at, a, 4);
        if (SM_SCRIPT_OP(h) == SOP_WAIT_REL) { f32 d; memcpy(&d, a, 4); at += d; }
        if (SM_SCRIPT_OP(h) == SOP_GAME && a[0] == ULT_SOP_HITBOX && dmg < 0) {
            first_wait = at;
            memcpy(&dmg, &a[4 + 2 * 4 + 1], 4);   // args: self, id, part, bone, damage
        }
        if (SM_SCRIPT_OP(h) == SOP_GAME && a[0] == ULT_SOP_HITBOX_MOD && clear_at < 0) clear_at = at;
        pc += 1 + n;
    }
    char w[128];
    snprintf(w, sizeof w, "fox nair (%s): first hitbox at IR frame 3 (frame(4))", src);
    expect(w, first_wait, 3, 0);
    snprintf(w, sizeof w, "fox nair (%s): first hitbox damage", src);
    expect(w, dmg, 9, 1e-6);
    snprintf(w, sizeof w, "fox nair (%s): hitboxes cleared at IR frame 25 (frame(26))", src);
    expect(w, clear_at, 25, 0);
}

static int cmd_check(Ctx *c)
{
    if (!open_game(c)) return 1;
    // Fighter params: ssbwiki's 13.0.x attribute pages (claims ult.fox.*, ult.mario.*); the values
    // are the game's own numbers, as printed by the community's param dumps.
    static const struct { const char *fighter, *param; f64 want; } kP[] = {
        { "fox", "walk_speed_max", 1.523 }, { "fox", "run_speed_max", 2.402 }, { "fox", "dash_speed", 2.09 },
        { "fox", "jump_squat_frame", 3 }, { "fox", "jump_initial_y", 19.25 }, { "fox", "jump_y", 35 },
        { "fox", "mini_jump_y", 16.4 }, { "fox", "jump_aerial_y", 37 }, { "fox", "air_speed_x_stable", 1.11 },
        { "fox", "air_accel_y", 0.23 }, { "fox", "air_speed_y_stable", 2.1 }, { "fox", "dive_speed_y", 3.36 },
        { "fox", "weight", 77 }, { "fox", "ground_brake", 0.115 }, { "fox", "air_accel_x_mul", 0.08 },
        { "fox", "air_accel_x_add", 0.01 }, { "fox", "air_brake_x", 0.015 }, { "fox", "scale", 1.08 },
        { "fox", "jump_count_max", 2 }, { "fox", "landing_attack_air_frame_n", 7 },
        { "mario", "walk_speed_max", 1.155 }, { "mario", "run_speed_max", 1.76 }, { "mario", "dash_speed", 1.936 },
        { "mario", "air_accel_y", 0.087 }, { "mario", "air_speed_y_stable", 1.5 }, { "mario", "weight", 98 },
        { "mario", "jump_squat_frame", 3 },
    };
    printf("fighter_param.prc (fighter/common/param/fighter_param.prc):\n");
    UltFighter f;
    char w[160];
    const char *cur = NULL;
    bool have = false;
    for (int i = 0; i < SM_ARRAY_COUNT(kP); i++) {
        if (!cur || strcmp(cur, kP[i].fighter)) {
            if (have) ult_fighter_free(&f);
            have = load_fighter(c, kP[i].fighter, &f);
            cur = kP[i].fighter;
        }
        snprintf(w, sizeof w, "%s %s", kP[i].fighter, kP[i].param);
        const UltParam *p = have ? ult_fighter_param(&f, kP[i].param) : NULL;
        expect(w, p ? ult_prc_num(p) : -1, kP[i].want, 1e-6 * (kP[i].want > 1 ? kP[i].want : 1));
    }
    if (have) ult_fighter_free(&f);
    printf("fighter_param_table: %u kinds (claim ult.fighter.kinds)\n", ult_game_nkinds(&c->game));
    expect("fighter_param_table entries", ult_game_nkinds(&c->game), 94, 0);
    expect("fighter_param_table[6] is fox", ult_game_kind_name(&c->game, 6) && !strcmp(ult_game_kind_name(&c->game, 6), "fox"), 1, 0);

    // Fox's motion list, skeleton and animations: values the files agree on with each other
    // (jump squat animation length = jump_squat_frame) and with motion_lib's dump.
    printf("fox motion_list.bin / model.nusktb / nuanmb:\n");
    if (!load_fighter(c, "fox", &f)) return 1;
    expect("fox motions in motion_list.bin", f.motions.n, 747, 0);
    expect("fox skeleton bones", f.skel.nbones, 79, 0);
    expect("fox root-motion bone Trans is bone 0", f.skel.trans, 0, 0);
    static const struct { const char *motion; f32 end; int loops; int cancel; } kM[] = {
        { "wait", 100, 0, 0 }, { "run", 20, 1, 0 }, { "dash", 30, 0, 20 }, { "turn", 11, 0, 12 },
        { "jump_squat", 3, 0, 0 }, { "attack_air_n", 49, 0, 42 }, { "landing_air_n", 50, 0, 20 },   // the clip runs 50; the lag is landing_attack_air_frame_n (7)
    };
    for (int i = 0; i < SM_ARRAY_COUNT(kM); i++) {
        s32 k = ult_fighter_motion(&f, kM[i].motion);
        UltClipInfo ci;
        const Clip *cl = k >= 0 ? ult_fighter_clip(&f, (u32)k, &ci, NULL) : NULL;
        snprintf(w, sizeof w, "fox %s end frame (final frame index)", kM[i].motion);
        expect(w, cl ? cl->length : -1, kM[i].end, 0);
        snprintf(w, sizeof w, "fox %s loops (motion flag 2)", kM[i].motion);
        expect(w, cl ? cl->loops : -1, kM[i].loops, 0);
        snprintf(w, sizeof w, "fox %s cancel_frame (motion list extra)", kM[i].motion);
        expect(w, k >= 0 ? f.motions.m[k].cancel_frame : -1, kM[i].cancel, 0);
        ult_clip_free(cl);
    }
    expect("fox jump_squat animation end frame = jump_squat_frame param", ult_fighter_paramf(&f, "jump_squat_frame"), 3, 0);
    {
        s32 k = ult_fighter_motion(&f, "run");
        const Clip *cl = k >= 0 ? ult_fighter_clip(&f, (u32)k, NULL, NULL) : NULL;
        const AnimTrack *tz = cl ? anim_find_track(cl, (u16)f.skel.trans, SM_CH_TRA_Z) : NULL;
        expect("fox run: Trans z advance per animation frame", tz ? anim_track_eval(tz, 11) - anim_track_eval(tz, 10) : -1, 1.9, 1e-5);
        ult_clip_free(cl);
        // Rotations are quaternion tracks: between frames they play the file's keys by nlerp
        // (claim ult.anim.frame-interp); the Euler tracks they replaced were off by 37.8 deg here.
        s32 s4 = ult_fighter_motion(&f, "attack_s4_s");
        UltAnim a4;
        const Clip *c4 = s4 >= 0 ? ult_fighter_clip(&f, (u32)s4, NULL, &a4) : NULL;
        u32 wj;
        f32 wf, whole, gap, err = c4 ? ult_clip_quat_error(&a4, c4, &wj, &wf, &whole, &gap) : 1;
        expect("fox attack_s4_s: rotation vs the file's quaternions, worst over half frames (deg)", err * 57.29578F, 0, 0.001);
        if (c4) ult_anim_free(&a4);
        ult_clip_free(c4);
        s32 p = ult_fighter_motion(&f, "passive");
        expect("fox passive (tech) intangible from (xlu_start)", p >= 0 ? f.motions.m[p].xlu_start : -1, 1, 0);
        expect("fox passive (tech) intangible to (xlu_end)", p >= 0 ? f.motions.m[p].xlu_end : -1, 21, 0);
    }
    ult_fighter_free(&f);

    // Stages: blast zones from ssbwiki's stage pages (claims ult.stage.*), Battlefield's layout.
    printf("stages (.lvd):\n");
    {
        Stage st;
        UltStageInfo in;
        if (ult_stage_load(c->fs, ult_stage_def("battlefield"), NULL, &st, &in)) {
            expect("battlefield blast left", st.blast.left, -240, 0);
            expect("battlefield blast right", st.blast.right, 240, 0);
            expect("battlefield blast top (stored 192.000092)", st.blast.top, 192, 1e-3);
            expect("battlefield blast bottom (stored -140.000031)", st.blast.bottom, -140, 1e-3);
            int plats = 0, ledges = 0;
            for (s32 l = 0; l < st.nlines; l++) {
                plats += st.lines[l].kind == SM_LINE_FLOOR && (stage_line_surf(&st, l, 0)->flags & SM_SURF_PASS);
                ledges += (stage_line_surf(&st, l, 0)->flags & (SM_SURF_LEDGE_L | SM_SURF_LEDGE_R)) != 0;
            }
            expect("battlefield drop-through platforms", plats, 3, 0);
            expect("battlefield ledges", ledges, 2, 0);
            expect("battlefield cliffs matching hang bits", in.cliff_mismatch, 0, 0);
            ult_stage_free(&st);
        } else expect("battlefield loads", 0, 1, 0);
        if (ult_stage_load(c->fs, ult_stage_def("fd"), NULL, &st, &in)) {
            expect("final destination blast left", st.blast.left, -240, 0);
            expect("final destination blast right", st.blast.right, 240, 0);
            expect("final destination blast top", st.blast.top, 180, 0);
            expect("final destination blast bottom", st.blast.bottom, -140, 0);
            ult_stage_free(&st);
        } else expect("final destination loads", 0, 1, 0);
        int loaded = 0;
        for (int i = 0; i < kUltNumLegalStages; i++) {
            Stage s2;
            if (ult_stage_load(c->fs, &kUltLegalStages[i], NULL, &s2, &in)) loaded++, ult_stage_free(&s2);
        }
        expect("legal stages that load", loaded, kUltNumLegalStages, 0);
    }

    // ACMD: Fox's nair from the game's code (cache/ultimate/acmd/fox.acmd, written by
    // tools/ultimate_acmd_extract.py; ULT_ACMD_DIR overrides the directory) and, with ULT_ACMD_FOX =
    // the community dump's smashline/fox/fox directory, the same script from the dump.
    UltConsts *consts = load_consts();
    const char *xdir = getenv("ULT_ACMD_DIR") ? getenv("ULT_ACMD_DIR") : sm_cache_default_dir(4, "ultimate/acmd");
    char p[1024];
    snprintf(p, sizeof p, "%s/fox.acmd", xdir);
    char *xtext = slurp(p);
    if (xtext) {
        printf("ACMD from the game's code (%s):\n", p);
        UltAcmdFile af;
        if (ult_acmd_translate_ext(xtext, NULL, consts, &af, NULL)) {
            check_nair(ult_acmd_find_agent(&af, "fox", "game_attackairn"), "game code");
            ult_acmd_file_free(&af);
        } else expect("fox.acmd translates", 0, 1, 0);
        free(xtext);
    } else printf("ACMD: no %s (run tools/ultimate_acmd_extract.py); skipped\n", p);
    const char *dump = getenv("ULT_ACMD_FOX");
    if (dump) {
        printf("ACMD cross-check, community dump %s:\n", dump);
        snprintf(p, sizeof p, "%s/AttackAirN.txt", dump);
        char *text = slurp(p);
        UltAcmdFile af;
        if (text && ult_acmd_translate(text, consts, &af, NULL)) {
            check_nair(ult_acmd_find(&af, "game_attackairn"), "dump");
            ult_acmd_file_free(&af);
        } else expect("fox AttackAirN.txt translates", 0, 1, 0);
        free(text);
    }
    ult_consts_free(consts);
    printf("%s: %d failures\n", s_fail ? "FAIL" : "PASS", s_fail);
    return s_fail ? 1 : 0;
}

int main(int argc, char **argv)
{
    // --cache and --labels default under the import cache's root (sm_cache.h; --cache-dir moves it).
    const char *arc = getenv("ULT_ARC"), *cache = NULL;
    Ctx c = { 0 };
    int i = 1;
    for (; i < argc && !strncmp(argv[i], "--", 2); i++) {
        if (sm_cache_arg(argc, argv, &i)) continue;
        if (i + 1 >= argc) break;
        if (!strcmp(argv[i], "--arc")) arc = argv[++i];
        else if (!strcmp(argv[i], "--cache")) cache = argv[++i];
        else if (!strcmp(argv[i], "--labels")) c.labels_dir = argv[++i];
        else break;
    }
    if (!cache) cache = sm_cache_default_dir(0, "ultimate/arc");
    if (!c.labels_dir) c.labels_dir = sm_cache_default_dir(1, "ultimate/labels");
    if (i >= argc) {
        fputs("usage: ultimatetool [--arc data.arc] [--cache DIR] [--labels DIR]\n"
              "       kinds | params NAME|common | vl NAME | prc PATH | motions NAME [--clips] | skeleton NAME |\n"
              "       clip NAME MOTION [JOINT] | stage [ID] [LVD] | stages | lvdscan | extract PATH OUT | check |\n"
              "       acmd FILE [FUNCTION] | acmdscan DIR [FIGHTER] | acmddiff DIR_A DIR_B [--list] |\n"
              "       acmdx FILE [AGENT [SCRIPT]] | acmdcmp FILE DUMPDIR [--list | --diffs | --show AGENT/SCRIPT]\n",
              stderr);
        return 2;
    }
    char err[512];
    c.fs = ult_fs_open(arc, cache, err, sizeof err);
    if (!c.fs) { fprintf(stderr, "ultimatetool: %s\n", err); return 1; }
    const char *cmd = argv[i];
    int n = argc - i, rc = 0;
    char **a = argv + i;
    if (!strcmp(cmd, "kinds")) rc = cmd_kinds(&c);
    else if (!strcmp(cmd, "params") && n > 1) rc = cmd_params(&c, a[1]);
    else if (!strcmp(cmd, "vl") && n > 1) rc = cmd_vl(&c, a[1]);
    else if (!strcmp(cmd, "prc") && n > 1) rc = cmd_prc(&c, a[1]);
    else if (!strcmp(cmd, "motions") && n > 1) rc = cmd_motions(&c, a[1], n > 2 && !strcmp(a[2], "--clips"));
    else if (!strcmp(cmd, "skeleton") && n > 1) rc = cmd_skeleton(&c, a[1]);
    else if (!strcmp(cmd, "clip") && n > 2) rc = cmd_clip(&c, a[1], a[2], n > 3 ? a[3] : NULL);
    else if (!strcmp(cmd, "stage")) rc = cmd_stage(&c, n > 1 ? a[1] : "fd", n > 2 ? a[2] : NULL);
    else if (!strcmp(cmd, "stages")) rc = cmd_stages(&c);
    else if (!strcmp(cmd, "lvdscan")) rc = cmd_lvdscan(&c);
    else if (!strcmp(cmd, "sanim") && n > 2) rc = cmd_sanim(&c, a[1], a[2], n > 3 ? a[3] : NULL);
    else if (!strcmp(cmd, "acmd") && n > 1) rc = cmd_acmd(a[1], n > 2 ? a[2] : NULL);
    else if (!strcmp(cmd, "acmdscan") && n > 1) rc = cmd_acmdscan(&c, a[1], n > 2 ? a[2] : NULL);
    else if (!strcmp(cmd, "acmddiff") && n > 2) rc = cmd_acmddiff(a[1], a[2], n > 3 && !strcmp(a[3], "--list"));
    else if (!strcmp(cmd, "acmdx") && n > 1) rc = cmd_acmdx(a[1], n > 2 ? a[2] : NULL, n > 3 ? a[3] : NULL);
    else if (!strcmp(cmd, "acmdcmp") && n > 2) rc = cmd_acmdcmp(a[1], a[2], n > 3 ? a[3] : NULL, n > 4 ? a[4] : NULL);
    else if (!strcmp(cmd, "extract") && n > 2) {
        u32 sz;
        u8 *b = ult_fs_read(c.fs, a[1], &sz);
        FILE *o = b ? fopen(a[2], "wb") : NULL;
        if (!o) { fprintf(stderr, "ultimatetool: cannot extract %s\n", a[1]); rc = 1; }
        else { fwrite(b, 1, sz, o); fclose(o); printf("%u bytes -> %s\n", sz, a[2]); }
        free(b);
    } else if (!strcmp(cmd, "check")) rc = cmd_check(&c);
    else { fprintf(stderr, "ultimatetool: unknown command %s\n", cmd); rc = 2; }
    if (c.have_game) ult_game_close(&c.game);
    ult_fs_close(c.fs);
    return rc;
}
