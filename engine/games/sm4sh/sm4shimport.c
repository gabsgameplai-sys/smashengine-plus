// sm4shimport — build cache/sm4sh/ from a Smash 4 (Wii U) archive (ARCHITECTURE §3).
//
//   sm4shimport IMG [OUTDIR] [--base]     (default OUTDIR = cache/sm4sh)
//
// IMG: a .wua with the base game, the 1.1.7 update (v304) and DLC -> the 1.1.7 data, DLC fighters
// included (the target, DESIGN §1.1); --base -> the base game (v16).
//
// Writes named parameter sets (params are positional in Smash 4: values keep their index; the
// community label, where one exists, sits beside them and is never relied on):
//   common.json            fighter_param_common.bin: values, types, labels
//   fighters/<name>.json   the fighter's fighter_param.bin entry (values, types, labels, the
//                          fields the importer names, derived jump speeds), its
//                          fighter_param_vl_<name>.bin groups, and its motion table (kind, mtable
//                          hash, name, animation, end frame, loops, vl entry)
// Every file records the game version it came from ("title_version": the update's when applied).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "gen/sm4sh_param_labels.h"
#include "sm4sh_disc.h"
#include "sm4sh_fighter.h"
#include "sm4sh_fighters.h"
#include "sm_cache.h"

static void json_str(FILE *o, const char *s)
{
    fputc('"', o);
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') fputc('\\', o);
        if ((unsigned char)*s < 0x20) continue;
        fputc(*s, o);
    }
    fputc('"', o);
}

static void value(FILE *o, const Sm4shParamValue *v)
{
    if (v->type == SM4SH_P_F32) fprintf(o, "%.9g", v->f);
    else if (v->type == SM4SH_P_STR) json_str(o, v->s);
    else fprintf(o, "%lld", (long long)v->i);
}

static char type_char(u8 t) { return t <= SM4SH_P_STR ? "?bBhHiIfs"[t] : '?'; }

// "values": [...], "types": "...", "labels": {"k": "..."} for n values starting at v.
static void write_values(FILE *o, const char *indent, const Sm4shParamValue *v, u32 n, const Sm4shParamLabel *lab,
                         int nlab, int group)
{
    fprintf(o, "%s\"values\": [", indent);
    for (u32 k = 0; k < n; k++) {
        if (k) fputs(k % 10 ? ", " : ",\n    ", o);
        value(o, &v[k]);
    }
    fprintf(o, "],\n%s\"types\": \"", indent);
    for (u32 k = 0; k < n; k++) fputc(type_char(v[k].type), o);
    fprintf(o, "\",\n%s\"labels\": {", indent);
    bool first = true;
    for (int i = 0; i < nlab; i++) {
        if (lab[i].entry || lab[i].group != group || lab[i].index >= n) continue;
        fprintf(o, "%s\n%s  \"%u\": ", first ? "" : ",", indent, lab[i].index);
        json_str(o, lab[i].name);
        first = false;
    }
    fprintf(o, "%s}", first ? "" : "\n    ");
}

static int write_common(Sm4shFs *fs, const char *outdir, u32 version)
{
    u32 n;
    u8 *b = sm4sh_fs_read(fs, "param/fighter/fighter_param_common.bin", &n);
    Sm4shParams p;
    if (!b || !sm4sh_params_parse(b, n, &p) || !p.ngroups) {
        fputs("sm4shimport: param/fighter/fighter_param_common.bin unreadable\n", stderr);
        free(b);
        return 1;
    }
    free(b);
    char path[1024];
    snprintf(path, sizeof path, "%s/common.json", outdir);
    FILE *o = fopen(path, "w");
    if (!o) { fprintf(stderr, "sm4shimport: cannot write %s\n", path); sm4sh_params_free(&p); return 1; }
    fprintf(o, "{\n  \"game\": \"sm4sh\", \"title_version\": %u, \"source\": \"param/fighter/fighter_param_common.bin\",\n",
            version);
    fputs("  \"note\": \"positional values (index = the game's order); labels are community (Smash Forge), unverified\",\n", o);
    write_values(o, "  ", p.g[0].v, p.g[0].nvalues, kSm4shLabels_fp_common, SM_ARRAY_COUNT(kSm4shLabels_fp_common), 0);
    fputs("\n}\n", o);
    fclose(o);
    printf("common.json: %u values\n", p.g[0].nvalues);
    sm4sh_params_free(&p);
    return 0;
}

static const struct { u32 field; const char *name; } kNamed[] = {
    { SM4SH_FP_WALK_ACCEL_MUL, "walk_accel_mul" }, { SM4SH_FP_WALK_ACCEL_ADD, "walk_accel_add" },
    { SM4SH_FP_WALK_MAX, "walk_speed_max" }, { SM4SH_FP_GROUND_FRICTION, "ground_brake" },
    { SM4SH_FP_DASH_INITIAL, "dash_speed" }, { SM4SH_FP_RUN_ACCEL_MUL, "run_accel_mul" },
    { SM4SH_FP_RUN_ACCEL_ADD, "run_accel_add" }, { SM4SH_FP_RUN_MAX, "run_speed_max" },
    { SM4SH_FP_JUMPSQUAT, "jump_squat_frame" }, { SM4SH_FP_JUMP_H_MAX, "jump_speed_x_max" },
    { SM4SH_FP_GROUND_TO_AIR_MUL, "jump_speed_x_mul" }, { SM4SH_FP_AIR_H_CAP, "air_speed_x_limit" },
    { SM4SH_FP_AIRJUMP_H_MAX, "jump_aerial_speed_x_max" }, { SM4SH_FP_JUMP_HEIGHT, "jump_height" },
    { SM4SH_FP_HOP_HEIGHT, "mini_jump_height" }, { SM4SH_FP_AIRJUMP_HEIGHT, "jump_aerial_height" },
    { SM4SH_FP_AIR_ACCEL_MUL, "air_accel_x_mul" }, { SM4SH_FP_AIR_ACCEL_ADD, "air_accel_x_add" },
    { SM4SH_FP_AIR_SPEED, "air_speed_x_stable" }, { SM4SH_FP_AIR_FRICTION, "air_brake_x" },
    { SM4SH_FP_GRAVITY, "air_accel_y" }, { SM4SH_FP_FALL_SPEED, "air_speed_y_stable" },
    { SM4SH_FP_FASTFALL_SPEED, "dive_speed_y" }, { SM4SH_FP_LANDING_NAIR, "landing_attack_air_frame_n" },
    { SM4SH_FP_LANDING_FAIR, "landing_attack_air_frame_f" }, { SM4SH_FP_LANDING_BAIR, "landing_attack_air_frame_b" },
    { SM4SH_FP_LANDING_UAIR, "landing_attack_air_frame_hi" }, { SM4SH_FP_LANDING_DAIR, "landing_attack_air_frame_lw" },
    { SM4SH_FP_WEIGHT, "weight" }, { SM4SH_FP_JUMPS, "jump_count_max" }, { SM4SH_FP_SIZE, "scale" },
    { SM4SH_FP_SHIELD_SIZE, "shield_radius" },
};

static bool write_fighter(Sm4shFs *fs, const char *outdir, const char *name, u32 version)
{
    Sm4shFighter f;
    if (!sm4sh_fighter_load(fs, name, &f)) {
        fprintf(stderr, "sm4shimport: %s: %s\n", name, f.err);
        sm4sh_fighter_free(&f);
        return false;
    }
    char path[1024];
    snprintf(path, sizeof path, "%s/fighters/%s.json", outdir, f.name);
    FILE *o = fopen(path, "w");
    if (!o) { fprintf(stderr, "sm4shimport: cannot write %s\n", path); sm4sh_fighter_free(&f); return false; }
    const Sm4shParamGroup *g = &f.fp.g[0];
    fprintf(o, "{\n  \"game\": \"sm4sh\", \"title_version\": %u, \"fighter\": \"%s\", \"kind\": %d,\n", version, f.name,
            f.kind);
    fprintf(o, "  \"source\": \"param/fighter/fighter_param.bin entry %d; param/fighter/fighter_param_vl_%s.bin; "
               "fighter/%s/script/animcmd/body/motion.mtable; fighter/%s/motion/body/main.pac\",\n",
            f.kind, f.name, f.name, f.name);
    fputs("  \"fighter_param\": {\n", o);
    write_values(o, "    ", g->v + (u32)f.kind * g->per_entry, g->per_entry, kSm4shLabels_fp, SM_ARRAY_COUNT(kSm4shLabels_fp), 0);
    fputs("\n  },\n  \"named\": {\n", o);
    for (int i = 0; i < SM_ARRAY_COUNT(kNamed); i++) {
        fprintf(o, "    \"%s\": ", kNamed[i].name);
        value(o, sm4sh_fighter_param(&f, kNamed[i].field));
        fprintf(o, "%s\n", i + 1 < SM_ARRAY_COUNT(kNamed) ? "," : "");
    }
    f32 grav = sm4sh_fighter_paramf(&f, SM4SH_FP_GRAVITY);
    fputs("  },\n  \"derived\": {\n", o);
    fputs("    \"note\": \"claim sm4sh.jump.height-to-speed: v0 = sqrt(2 g h) + g/2\",\n", o);
    fprintf(o, "    \"jump_speed_y\": %.9g,\n    \"mini_jump_speed_y\": %.9g,\n    \"jump_aerial_speed_y\": %.9g\n  },\n",
            sm4sh_jump_speed(grav, sm4sh_fighter_paramf(&f, SM4SH_FP_JUMP_HEIGHT)),
            sm4sh_jump_speed(grav, sm4sh_fighter_paramf(&f, SM4SH_FP_HOP_HEIGHT)),
            sm4sh_jump_speed(grav, sm4sh_fighter_paramf(&f, SM4SH_FP_AIRJUMP_HEIGHT)));
    // vl groups after the per-motion table (group 0), as arrays of entries.
    fputs("  \"vl_groups\": [", o);
    for (u32 gi = 1; f.have_vl && gi < f.vl.ngroups; gi++) {
        const Sm4shParamGroup *vg = &f.vl.g[gi];
        fprintf(o, "%s\n    {\"count\": %d, \"types\": \"", gi > 1 ? "," : "", vg->count);
        for (u32 k = 0; k < vg->per_entry; k++) fputc(type_char(vg->v[k].type), o);
        fputs("\", \"entries\": [", o);
        u32 ne = vg->count > 0 ? (u32)vg->count : 1;
        for (u32 e = 0; e < ne; e++) {
            fputs(e ? ", [" : "[", o);
            for (u32 k = 0; k < vg->per_entry; k++) {
                if (k) fputs(", ", o);
                value(o, &vg->v[e * vg->per_entry + k]);
            }
            fputc(']', o);
        }
        fputs("]}", o);
    }
    fputs("\n  ],\n", o);
    fputs("  \"motions_note\": \"vl = fighter_param_vl group 0 entry: [flag (0 = loops), blend?, cancel frame, "
          "intangible from, intangible to, 0] (claim sm4sh.fmt.vl-motion, unverified)\",\n", o);
    fputs("  \"motions\": [", o);
    bool first = true;
    for (u32 k = 0; k < f.motions.n; k++) {
        const Sm4shMotion *m = &f.motions.m[k];
        if (!m->hash) continue;
        Sm4shClipInfo ci = { 0 };
        const Clip *cl = sm4sh_fighter_clip(&f, k, &ci);
        fprintf(o, "%s\n    {\"kind\": %u, \"hash\": \"%08X\", \"name\": ", first ? "" : ",", k, m->hash);
        json_str(o, m->name);
        fputs(", \"anim\": ", o);
        json_str(o, m->anim);
        if (cl) fprintf(o, ", \"end_frame\": %.0f, \"loops\": %s, \"root_moves\": %s", cl->length, cl->loops ? "true" : "false",
                        ci.root_moves ? "true" : "false");
        fprintf(o, ", \"vl\": [%u, %u, %u, %u, %u, %u]}", m->vl[0], m->vl[1], m->vl[2], m->vl[3], m->vl[4], m->vl[5]);
        first = false;
        sm4sh_clip_free(cl);
    }
    fputs("\n  ]\n}\n", o);
    fclose(o);
    sm4sh_fighter_free(&f);
    return true;
}

static void mkdir_p(const char *dir) { sm_cache_mkdirs(dir); }

int main(int argc, char **argv)
{
    const char *img = NULL, *outdir = NULL;   // OUTDIR default: <cache root>/sm4sh
    bool base = false;
    int pos = 0;
    for (int i = 1; i < argc; i++) {
        if (sm_cache_arg(argc, argv, &i)) continue;
        else if (!strcmp(argv[i], "--base")) base = true;
        else if (pos == 0) img = argv[i], pos++;
        else if (pos == 1) outdir = argv[i], pos++;
    }
    if (!img) { fputs("usage: sm4shimport IMG [OUTDIR] [--base] " SM_CACHE_USAGE "\n", stderr); return 2; }
    if (!outdir) outdir = sm_cache_default_dir(0, "sm4sh");
    char err[512], path[1024];
    Sm4shDisc *disc = sm4sh_disc_open(img, err, sizeof err);
    if (!disc) { fprintf(stderr, "sm4shimport: %s\n", err); return 1; }
    Sm4shFs *fs = sm4sh_fs_open(disc, !base, err, sizeof err);
    if (!fs) { fprintf(stderr, "sm4shimport: %s\n", err); sm4sh_disc_close(disc); return 1; }
    u32 version = sm4sh_fs_patched(fs) ? sm4sh_disc_effective_version(disc) : sm4sh_disc_title_version(disc);
    if (version != 16 && version != 304)
        fprintf(stderr, "sm4shimport: warning: game version v%u; the kind tables are for v16 and v304 (1.1.7)\n", version);
    printf("game version v%u%s\n", version, sm4sh_fs_patched(fs) ? " (update applied)" : "");
    mkdir_p(outdir);
    snprintf(path, sizeof path, "%s/fighters", outdir);
    mkdir_p(path);
    int rc = write_common(fs, outdir, version);
    int nf = 0;
    const Sm4shKinds *kinds = sm4sh_fs_kinds(fs);
    if (!kinds) { fputs("sm4shimport: fighter_param.bin unreadable or of an unknown build\n", stderr); rc = 1; }
    for (int k = 0; kinds && k < kinds->n; k++) nf += write_fighter(fs, outdir, kinds->names[k], version);
    printf("fighters: %d of %d (%s kind table)\n", nf, kinds ? kinds->n : 0, kinds ? kinds->version : "no");
    sm4sh_fs_close(fs);
    sm4sh_disc_close(disc);
    return rc ? rc : (kinds && nf == kinds->n ? 0 : 1);
}
