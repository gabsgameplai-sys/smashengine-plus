// brawlimport — build cache/brawl/ from a Brawl (RSBE01) extracted game folder (ARCHITECTURE §3).
//
//   brawlimport GAME [OUTDIR]     (default OUTDIR = cache/brawl)
//
// Writes named parameter sets:
//   common.json            Fighter.pac dataCommon's parameter structs as the game's IC-Basic
//                          constants (ic_basic: IC number -> value as the game holds it), their
//                          Subspace copies (ic_basic_sse), BrawlRE's labels, and the words that
//                          are in no IC array (positional)
//   fighters/<name>.json   each vanilla fighter's attribute block (Fit<Name>.pac data section),
//                          names from BrawlCrate/BrawlHeaders/brawllib_rs (gen/brawl_data.h),
//                          unnamed words positional (x058); plus its Subspace copy
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "brawl_disc.h"
#include "brawl_fighter.h"
#include "brawl_fighters.h"
#include "gen/brawl_data.h"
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

static void write_fields(FILE *o, const char *key, const u8 *p, bool last)
{
    fprintf(o, "  \"%s\": {\n", key);
    for (int i = 0; i < SM_ARRAY_COUNT(kBrawlAttrFields); i++) {
        const SmFieldDesc *f = &kBrawlAttrFields[i];
        fprintf(o, "    \"%s\": ", f->name);
        if (f->kind == SM_FIELD_F32) fprintf(o, "%.9g", be_f32(p + f->offset));
        else fprintf(o, "%d", be_s32(p + f->offset));
        fputs(i + 1 < SM_ARRAY_COUNT(kBrawlAttrFields) ? ",\n" : "\n", o);
    }
    fprintf(o, "  }%s\n", last ? "" : ",");
}

// Type sanity across fighters: a float field holding a nonzero denormal is really an int, an int
// field with float exponent bits is really a float.
static int s_bad_type[SM_ARRAY_COUNT(kBrawlAttrFields)];

static void check_types(const u8 *p)
{
    for (int i = 0; i < SM_ARRAY_COUNT(kBrawlAttrFields); i++) {
        u32 raw = be_u32(p + kBrawlAttrFields[i].offset);
        u32 mag = raw & 0x7FFFFFFFu;
        bool looks_int = raw != 0 && (mag < 0x00800000u || raw >= 0xFF800000u);
        bool looks_float = mag >= 0x00800000u && raw < 0xFF800000u;
        if (kBrawlAttrFields[i].kind == SM_FIELD_F32 ? looks_int : looks_float) s_bad_type[i]++;
    }
}

typedef struct IcOut {
    FILE *o;
    bool first;
} IcOut;

static void ic_emit(IcOut *out, int ic, const u8 *w, char cls)
{
    fprintf(out->o, "%s    \"%d\": ", out->first ? "" : ",\n", ic);
    out->first = false;
    if (cls == 'i') {
        fprintf(out->o, "%d", be_s32(w));
    } else {
        f32 f = be_f32(w);
        if (cls == 'n') f = -f;   // the game negates these at load (tools/brawl_ic_layout.py)
        fprintf(out->o, "%.9g", f);
    }
}

static void ic_struct(IcOut *out, const u8 *p, const char *layout, int f0, int i0)
{
    int fi = f0, ii = i0;
    for (int k = 0; layout[k]; k++) {
        char c = layout[k];
        if (c == 'f' || c == 'n') ic_emit(out, fi++, p + 4 * k, c);
        else if (c == 'i') ic_emit(out, ii++, p + 4 * k, c);
    }
}

static void unmapped(FILE *o, bool *first, const char *name, const u8 *p, const char *layout)
{
    for (int k = 0; layout[k]; k++) {
        if (layout[k] != '-' && layout[k] != 'p') continue;
        u32 raw = be_u32(p + 4 * k);
        fprintf(o, "%s    \"%s[%d]\": ", *first ? "" : ",\n", name, k);
        *first = false;
        if (layout[k] == 'p') fprintf(o, "\"pointer\"");
        else if (raw != 0 && ((raw & 0x7FFFFFFFu) < 0x00800000u || raw >= 0xFF800000u)) fprintf(o, "%d", (s32)raw);
        else fprintf(o, "%.9g", be_f32(p + 4 * k));
    }
}

static int write_common(const BrawlFs *fs, DataArena *a, const char *outdir)
{
    u32 n;
    u8 *b = brawl_fs_read(fs, "fighter/Fighter.pac", &n);
    if (!b) { fputs("brawlimport: fighter/Fighter.pac unreadable\n", stderr); return 1; }
    BrawlCommonData cd;
    bool ok = brawl_common_load(a, b, n, &cd);
    free(b);
    if (!ok) { fputs("brawlimport: Fighter.pac has no dataCommon section\n", stderr); return 1; }
    const int so_words = (int)strlen(kBrawlSoParamLayout), ft_words = (int)strlen(kBrawlFtParamLayout);
    DataAddr so = cd.hdr[BRAWL_FTCOMMON_GLOBAL_ICS / 4], so_sse = cd.hdr[BRAWL_FTCOMMON_GLOBAL_ICS_SSE / 4];
    DataAddr ft = cd.hdr[BRAWL_FTCOMMON_ICS / 4], ft_sse = cd.hdr[BRAWL_FTCOMMON_ICS_SSE / 4];
    if (!so || !so_sse || !ft || !ft_sse || cd.hdr_size[0] < 4u * so_words || cd.hdr_size[2] < 4u * ft_words) {
        fputs("brawlimport: dataCommon parameter structs missing or short\n", stderr);
        brawl_common_free(&cd);
        return 1;
    }
    char path[1024];
    snprintf(path, sizeof path, "%s/common.json", outdir);
    FILE *o = fopen(path, "w");
    if (!o) { fprintf(stderr, "brawlimport: cannot write %s\n", path); return 1; }
    fprintf(o, "{\n  \"game\": \"brawl\", \"source\": \"fighter/Fighter.pac:dataCommon\",\n");
    fprintf(o, "  \"note\": \"IC-Basic number -> value as the game holds it after load; layout tools/brawl_ic_layout.txt\",\n");
    fputs("  \"ic_basic\": {\n", o);
    IcOut out = { o, true };
    ic_struct(&out, data_ptr(a, so), kBrawlSoParamLayout, BRAWL_IC_SO_FLOAT0, BRAWL_IC_SO_INT0);
    ic_struct(&out, data_ptr(a, ft), kBrawlFtParamLayout, BRAWL_IC_FT_FLOAT0, BRAWL_IC_FT_INT0);
    fputs("\n  },\n  \"ic_basic_sse\": {\n", o);
    IcOut sse = { o, true };
    ic_struct(&sse, data_ptr(a, so_sse), kBrawlSoParamLayout, BRAWL_IC_SO_FLOAT0, BRAWL_IC_SO_INT0);
    ic_struct(&sse, data_ptr(a, ft_sse), kBrawlFtParamLayout, BRAWL_IC_FT_FLOAT0, BRAWL_IC_FT_INT0);
    fputs("\n  },\n  \"ic_labels\": {\n", o);
    bool first = true;
    for (int i = 0; i < SM_ARRAY_COUNT(kBrawlIcLabels); i++) {
        if (!kBrawlIcLabels[i].label[0]) continue;
        fprintf(o, "%s    \"%d\": ", first ? "" : ",\n", kBrawlIcLabels[i].ic);
        json_str(o, kBrawlIcLabels[i].label);
        first = false;
    }
    fputs("\n  },\n  \"unmapped\": {\n", o);
    first = true;
    unmapped(o, &first, "global_ics", data_ptr(a, so), kBrawlSoParamLayout);
    unmapped(o, &first, "ics", data_ptr(a, ft), kBrawlFtParamLayout);
    fputs("\n  }\n}\n", o);
    fclose(o);
    printf("common.json: IC-Basic %d-%d, %d-%d, %d-%d, %d-%d (check against BrawlRE: tools/brawl_ic_check.py)\n",
           BRAWL_IC_SO_FLOAT0, BRAWL_IC_SO_FLOAT0 + 39, BRAWL_IC_SO_INT0, BRAWL_IC_SO_INT0 + 4, BRAWL_IC_FT_FLOAT0,
           BRAWL_IC_FT_FLOAT0 + 381, BRAWL_IC_FT_INT0, BRAWL_IC_FT_INT0 + 140);
    brawl_common_free(&cd);
    return 0;
}

int main(int argc, char **argv)
{
    const char *iso = NULL, *outdir = NULL;   // OUTDIR default: <cache root>/brawl
    int pos = 0;
    for (int i = 1; i < argc; i++) {
        if (sm_cache_arg(argc, argv, &i)) continue;
        if (pos == 0) iso = argv[i], pos++;
        else if (pos == 1) outdir = argv[i], pos++;
    }
    if (!iso) { fputs("usage: brawlimport GAME [OUTDIR] " SM_CACHE_USAGE "\n", stderr); return 2; }
    if (!outdir) outdir = sm_cache_default_dir(0, "brawl");
    char err[512], path[1024];
    BrawlDisc *disc = brawl_disc_open(iso, err, sizeof err);
    if (!disc) { fprintf(stderr, "brawlimport: %s\n", err); return 1; }
    if (strcmp(brawl_disc_game_id(disc), "RSBE01") || brawl_disc_revision(disc) != 2)
        fprintf(stderr, "brawlimport: warning: %s rev %d is not NTSC-U rev 2 (RSBE01 rev 2)\n", brawl_disc_game_id(disc),
                brawl_disc_revision(disc));
    BrawlFs fs = { disc };
    snprintf(path, sizeof path, "%s/fighters", outdir);
    sm_cache_mkdirs(path);

    DataArena a;
    data_arena_init(&a, 256u << 20);
    int rc = write_common(&fs, &a, outdir);

    int nf = 0;
    for (int i = 0; i < BRAWL_NFIGHTERS; i++) {
        const BrawlFighterFiles *ff = &kBrawlFighters[i];
        char file[256];
        snprintf(file, sizeof file, "fighter/%s/Fit%s.pac", ff->dir, ff->pac);
        u32 n;
        u8 *b = brawl_fs_read(&fs, file, &n);
        if (!b) { fprintf(stderr, "brawlimport: %s unreadable\n", file); continue; }
        a.used = 0;   // one fighter at a time
        BrawlFighterData f;
        bool ok = brawl_fighter_load(&a, b, n, &f);
        free(b);
        if (!ok) { fprintf(stderr, "brawlimport: %s is not a fighter moveset\n", file); continue; }
        DataAddr at = brawl_fighter_attrs(&f), sse = brawl_fighter_sse_attrs(&f);
        if (!at || f.hdr_size[BRAWL_FTDATA_ATTRIBUTES / 4] < BRAWL_ATTR_SIZE) {
            fprintf(stderr, "brawlimport: %s: attribute block missing or short\n", file);
            brawl_fighter_free(&f);
            continue;
        }
        check_types(data_ptr(&a, at));
        snprintf(path, sizeof path, "%s/fighters/%s.json", outdir, ff->name);
        FILE *o = fopen(path, "w");
        if (!o) { fprintf(stderr, "brawlimport: cannot write %s\n", path); brawl_fighter_free(&f); continue; }
        fprintf(o, "{\n  \"game\": \"brawl\", \"fighter\": \"%s\", \"ft_kind\": %d, \"source\": \"%s:data.attributes\",\n",
                ff->name, ff->kind, file);
        fprintf(o, "  \"subactions\": %u, \"specific_actions\": %u,\n", f.nsubactions, f.nactions);
        bool has_sse = sse && f.hdr_size[BRAWL_FTDATA_SSE_ATTRIBUTES / 4] >= BRAWL_ATTR_SIZE;
        write_fields(o, "fields", data_ptr(&a, at), !has_sse);
        if (has_sse) write_fields(o, "sse_fields", data_ptr(&a, sse), true);
        fputs("}\n", o);
        fclose(o);
        brawl_fighter_free(&f);
        nf++;
    }
    printf("fighters: %d of %d\n", nf, BRAWL_NFIGHTERS);
    for (int i = 0; i < SM_ARRAY_COUNT(kBrawlAttrFields); i++)
        if (s_bad_type[i])
            printf("attribute 0x%03X %s: typed %s but looks %s in %d fighters\n", kBrawlAttrFields[i].offset,
                   kBrawlAttrFields[i].name, kBrawlAttrFields[i].kind == SM_FIELD_F32 ? "float" : "int",
                   kBrawlAttrFields[i].kind == SM_FIELD_F32 ? "int" : "float", s_bad_type[i]);
    data_arena_free(&a);
    brawl_disc_close(disc);
    return rc;
}
