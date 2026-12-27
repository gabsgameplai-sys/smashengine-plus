// ultimateimport — build cache/ultimate/ from Smash Ultimate's data.arc (13.0.2) (ARCHITECTURE §3).
//
//   ultimateimport [--arc data.arc] [--cache DIR] [--labels DIR]
//                  [--clips tier1|all|none|NAME,NAME...] [OUTDIR]
//
// Defaults: --arc $ULT_ARC, --cache cache/ultimate/arc (raw files extracted from the archive, in
// archive layout), --labels cache/ultimate/labels (engine/frontend/ultprep.c), OUTDIR
// cache/ultimate.
//
// Writes (labels are community names for the game's hash40 keys; every value is the game's):
//   common.json            fighter/common/param/common.prc, whole
//   fighters/<name>.json   the fighter's fighter_param_table entry, its vl.prc (whole), its
//                          skeleton (bones, parents, rest pose, the root-motion bone) and its
//                          motion list (kind, scripts, flags, blend frames, animations, the
//                          xlu/cancel extra); for fighters in --clips (default: the tier-1 set,
//                          DESIGN §1.1) every animation is also decoded: end frame, loop, whether
//                          the root bone moves, and the Euler-vs-quaternion error (ult_anim.h)
//   stages/<id>.json       the legal stages' collision as core Stage lines, points and zones
// Clips themselves are rebuilt from the cached .nuanmb at match setup (ult_fighter_clip), as the
// other games' importers do; the JSON records what was decoded so a change is visible in a diff.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "ult_fighter.h"
#include "ult_stage.h"
#include "sm_cache.h"

#define VERSION "13.0.2"

// DESIGN §1.1's tier-1 Ultimate fighters, by folder (with the partners they come with).
static const char *const kTier1[] = { "pickel", "sonic", "snake", "gamewatch", "robot", "tantan", "demon", "diddy",
                                      "eflame", "elight", "luigi", "peach", "daisy", "yoshi", "fox", "jack" };

static void jstr(FILE *o, const char *s)
{
    fputc('"', o);
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') fputc('\\', o);
        if ((unsigned char)*s < 0x20) continue;
        fputc(*s, o);
    }
    fputc('"', o);
}

static void jhash(FILE *o, const UltLabels *l, u64 h)
{
    char b[32];
    jstr(o, ult_label_or_hex(l, h, b, sizeof b));
}

static void mkdir_p(const char *dir) { sm_cache_mkdirs(dir); }

static int write_common(UltGame *g, const char *outdir)
{
    char path[1024];
    snprintf(path, sizeof path, "%s/common.json", outdir);
    FILE *o = fopen(path, "w");
    if (!o) { fprintf(stderr, "ultimateimport: cannot write %s\n", path); return 1; }
    fprintf(o, "{\n  \"game\": \"ultimate\", \"version\": \"%s\", \"source\": \"fighter/common/param/common.prc\",\n", VERSION);
    fputs("  \"note\": \"keys are community labels (ParamLabels.csv) of the game's hash40 keys, or 0x<hash40> where none exists\",\n", o);
    fputs("  \"params\": ", o);
    ult_prc_write_json(o, &g->common.root, g->labels, 1);
    fputs("\n}\n", o);
    fclose(o);
    printf("common.json: %u params\n", g->common.nparams);
    return 0;
}

static void vec(FILE *o, Vec3 v) { fprintf(o, "[%.9g, %.9g, %.9g]", v.x, v.y, v.z); }

static bool write_fighter(UltGame *g, const char *outdir, const char *name, bool clips, u32 *nclips)
{
    UltFighter f;
    if (!ult_fighter_load(g, name, &f)) {
        fprintf(stderr, "ultimateimport: %s\n", f.err);
        ult_fighter_free(&f);
        return false;
    }
    char path[1024];
    snprintf(path, sizeof path, "%s/fighters/%s.json", outdir, f.name);
    FILE *o = fopen(path, "w");
    if (!o) { fprintf(stderr, "ultimateimport: cannot write %s\n", path); ult_fighter_free(&f); return false; }
    const UltLabels *l = g->labels;
    fprintf(o, "{\n  \"game\": \"ultimate\", \"version\": \"%s\", \"fighter\": \"%s\", \"kind\": %d,\n", VERSION, f.name, f.kind);
    fprintf(o, "  \"source\": \"fighter/common/param/fighter_param.prc fighter_param_table[%d]; fighter/%s/param/vl.prc; "
               "%s/motion_list.bin; fighter/%s/model/body/c00/model.nusktb\",\n",
            f.kind, f.name, f.motion_dir, f.name);
    fputs("  \"fighter_param\": ", o);
    ult_prc_write_json(o, f.fp, l, 1);
    fputs(",\n  \"vl\": ", o);
    if (f.have_vl) ult_prc_write_json(o, &f.vl.root, l, 1);
    else fputs("null", o);
    fputs(",\n  \"skeleton\": ", o);
    if (f.have_skel) {
        fprintf(o, "{\"bones\": %u, \"root_motion_bone\": ", f.skel.nbones);
        if (f.skel.trans >= 0) jstr(o, f.skel.bone[f.skel.trans].name);
        else fputs("null", o);
        fputs(", \"rotation\": \"Euler XYZ radians, R = Rz*Ry*Rx\", \"list\": [", o);
        for (u32 i = 0; i < f.skel.nbones; i++) {
            const UltBone *b = &f.skel.bone[i];
            fprintf(o, "%s\n    {\"name\": ", i ? "," : "");
            jstr(o, b->name);
            fprintf(o, ", \"parent\": %d, \"file_index\": %d, \"t\": ", b->parent, b->file_index);
            vec(o, b->t);
            fputs(", \"r\": ", o);
            vec(o, b->r);
            fputs(", \"s\": ", o);
            vec(o, b->s);
            fputc('}', o);
        }
        fputs("\n  ]}", o);
    } else {
        fputs("null", o);
    }
    if (clips) ult_fighter_fetch_anims(&f);
    fputs(",\n  \"motions_note\": \"flags: 1 turn, 2 loop, 4 move, 8 fix_trans, 0x10 fix_rot, 0x20 fix_scale (motion_lib names); "
          "xlu/cancel_frame: the motion list's extra block; end_frame = the animation's final frame index\",\n", o);
    fputs("  \"motions\": [", o);
    for (u32 i = 0; i < f.motions.n; i++) {
        const UltMotion *m = &f.motions.m[i];
        fprintf(o, "%s\n    {\"index\": %u, \"kind\": ", i ? "," : "", i);
        jhash(o, l, m->kind);
        fputs(", \"game_script\": ", o);
        jhash(o, l, m->game_script);
        fprintf(o, ", \"flags\": %u, \"blend_frames\": %u, \"anims\": [", m->flags, m->blend_frames);
        for (u32 k = 0; k < m->nanims; k++) {
            if (k) fputs(", ", o);
            jhash(o, l, m->anim[k]);
        }
        fputs("], \"scripts\": [", o);
        for (u32 k = 0; k < m->nscripts; k++) {
            if (k) fputs(", ", o);
            jhash(o, l, m->script[k]);
        }
        fputc(']', o);
        if (m->have_extra)
            fprintf(o, ", \"xlu\": [%u, %u], \"cancel_frame\": %u, \"no_stop_intp\": %s", m->xlu_start, m->xlu_end, m->cancel_frame,
                    m->no_stop_intp ? "true" : "false");
        if (clips && m->nanims) {
            UltClipInfo ci;
            UltAnim a;
            const Clip *c = ult_fighter_clip(&f, i, &ci, &a);
            if (c) {
                u32 wj;
                f32 wf, whole, gap, err = ult_clip_quat_error(&a, c, &wj, &wf, &whole, &gap);
                fprintf(o, ", \"end_frame\": %.9g, \"loops\": %s, \"root_moves\": %s, \"tracks\": %u, \"rot_error_deg\": %.5f, "
                           "\"rot_error_whole_deg\": %.5f, \"slerp_gap_deg\": %.4f, \"clip_bytes\": %zu, \"clip_bytes_segments\": %zu",
                        c->length, c->loops ? "true" : "false", ci.root_moves ? "true" : "false", ci.mapped, err * 57.2957795F, whole * 57.2957795F,
                        gap * 57.2957795F, ci.bytes, ci.bytes_segments);
                ult_anim_free(&a);
                (*nclips)++;
            } else {
                fputs(", \"clip\": null", o);
            }
            ult_clip_free(c);
        }
        fputc('}', o);
    }
    fputs("\n  ]\n}\n", o);
    fclose(o);
    ult_fighter_free(&f);
    return true;
}

static bool write_stage(UltFs *fs, const char *outdir, const UltStageDef *d)
{
    Stage st;
    UltStageInfo in;
    if (!ult_stage_load(fs, d, NULL, &st, &in)) { fprintf(stderr, "ultimateimport: stage %s: cannot load %s\n", d->id, in.path); return false; }
    char path[1024];
    snprintf(path, sizeof path, "%s/stages/%s.json", outdir, d->id);
    FILE *o = fopen(path, "w");
    if (!o) { ult_stage_free(&st); return false; }
    static const char *const kKind[] = { "floor", "ceil", "rwall", "lwall" };
    fprintf(o, "{\n  \"game\": \"ultimate\", \"version\": \"%s\", \"stage\": \"%s\", \"name\": ", VERSION, d->id);
    jstr(o, d->name);
    fprintf(o, ", \"source\": \"%s\", \"lvd_version\": %u,\n", in.path, in.version);
    fputs("  \"note\": \"flags: 1 drop-through, 2 ledge at the low end, 4 ledge at the high end (sm_stage.h); attr = the LVD "
          "attribute bits 0..31; object = the collision it belongs to (binding >= 0: follows a model bone)\",\n", o);
    fputs("  \"objects\": [", o);
    for (s32 i = 0; i < st.nobjects; i++) fprintf(o, "%s{\"binding\": %d}", i ? ", " : "", st.objects[i].binding);
    fputs("],\n  \"lines\": [", o);
    for (s32 i = 0; i < st.nlines; i++) {
        Vec2 a = stage_line_p0(&st, i), b = stage_line_p1(&st, i);
        const StageVertex *v = stage_line_surf(&st, i, 0);
        fprintf(o, "%s\n    {\"kind\": \"%s\", \"a\": [%.9g, %.9g], \"b\": [%.9g, %.9g], \"flags\": %u, \"material\": %u, "
                   "\"attr\": %u, \"object\": %d, \"prev\": %d, \"next\": %d}",
                i ? "," : "", kKind[st.lines[i].kind], a.x, a.y, b.x, b.y, v->flags, v->material, v->game_flags, st.lines[i].object,
                st.lines[i].prev, st.lines[i].next);
    }
    fputs("\n  ],\n  \"points\": [", o);
    for (s32 i = 0; i < st.npoints; i++)
        fprintf(o, "%s\n    {\"kind\": \"%s\", \"index\": %d, \"pos\": [%.9g, %.9g]}", i ? "," : "",
                st.points[i].kind == SM_POINT_SPAWN ? "spawn" : "respawn", st.points[i].index, st.points[i].pos.x, st.points[i].pos.y);
    fprintf(o, "\n  ],\n  \"blast\": {\"left\": %.9g, \"right\": %.9g, \"top\": %.9g, \"bottom\": %.9g},\n", st.blast.left,
            st.blast.right, st.blast.top, st.blast.bottom);
    fprintf(o, "  \"camera\": {\"left\": %.9g, \"right\": %.9g, \"top\": %.9g, \"bottom\": %.9g}\n}\n", st.camera.left, st.camera.right,
            st.camera.top, st.camera.bottom);
    fclose(o);
    printf("stages/%s.json: %d lines, %d points%s\n", d->id, st.nlines, st.npoints, st.nlines ? "" : " (no collision: see claims)");
    ult_stage_free(&st);
    return true;
}

static bool in_list(const char *list, const char *name)
{
    if (!strcmp(list, "all")) return true;
    if (!strcmp(list, "none")) return false;
    if (!strcmp(list, "tier1")) {
        for (int i = 0; i < SM_ARRAY_COUNT(kTier1); i++)
            if (!strcmp(kTier1[i], name)) return true;
        return false;
    }
    size_t n = strlen(name);
    for (const char *p = list; (p = strstr(p, name)); p += n)
        if ((p == list || p[-1] == ',') && (p[n] == ',' || !p[n])) return true;
    return false;
}

int main(int argc, char **argv)
{
    // --cache, --labels and OUTDIR default under the import cache's root (sm_cache.h; --cache-dir moves it).
    const char *arc = getenv("ULT_ARC"), *cache = NULL, *labels = NULL;
    const char *outdir = NULL, *clips = "tier1";
    for (int i = 1; i < argc; i++) {
        if (sm_cache_arg(argc, argv, &i)) continue;
        if (!strcmp(argv[i], "--arc") && i + 1 < argc) arc = argv[++i];
        else if (!strcmp(argv[i], "--cache") && i + 1 < argc) cache = argv[++i];
        else if (!strcmp(argv[i], "--labels") && i + 1 < argc) labels = argv[++i];
        else if (!strcmp(argv[i], "--clips") && i + 1 < argc) clips = argv[++i];
        else if (argv[i][0] != '-') outdir = argv[i];
        else {
            fputs("usage: ultimateimport [--arc data.arc] [--cache DIR] [--labels DIR]\n"
                  "                      [--clips tier1|all|none|NAME,...] [OUTDIR]\n", stderr);
            return 2;
        }
    }
    if (!cache) cache = sm_cache_default_dir(0, "ultimate/arc");
    if (!labels) labels = sm_cache_default_dir(1, "ultimate/labels");
    if (!outdir) outdir = sm_cache_default_dir(2, "ultimate");
    char err[512], path[1024];
    UltFs *fs = ult_fs_open(arc, cache, err, sizeof err);
    if (!fs) { fprintf(stderr, "ultimateimport: %s\n", err); return 1; }
    UltGame g;
    if (!ult_game_open(&g, fs, labels)) { fprintf(stderr, "ultimateimport: %s\n", g.err); ult_fs_close(fs); return 1; }
    printf("labels: %u\n", ult_labels_count(g.labels));
    snprintf(path, sizeof path, "%s/fighters", outdir);
    mkdir_p(path);
    snprintf(path, sizeof path, "%s/stages", outdir);
    mkdir_p(path);
    int rc = write_common(&g, outdir);
    u32 nf = 0, nk = ult_game_nkinds(&g), nclips = 0, nnamed = 0;
    for (u32 k = 0; k < nk; k++) {
        const char *name = ult_game_kind_name(&g, k);
        if (!name) { fprintf(stderr, "ultimateimport: fighter_param_table[%u] has no fighter_kind label\n", k); continue; }
        nnamed++;
        nf += write_fighter(&g, outdir, name, in_list(clips, name), &nclips);
    }
    printf("fighters: %u of %u (%u clips decoded)\n", nf, nk, nclips);
    int ns = 0;
    for (int i = 0; i < kUltNumLegalStages; i++) ns += write_stage(fs, outdir, &kUltLegalStages[i]);
    printf("stages: %d of %d\n", ns, kUltNumLegalStages);
    u32 nc, ne;
    ult_fs_stats(fs, &nc, &ne);
    printf("files: %u from the cache, %u extracted\n", nc, ne);
    ult_game_close(&g);
    ult_fs_close(fs);
    return rc ? rc : (nf == nnamed && ns == kUltNumLegalStages ? 0 : 1);
}
