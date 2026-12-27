// meleeimport — build cache/melee/ from a Melee (GALE01 rev 2) disc image (ARCHITECTURE §3).
//
//   meleeimport ISO [OUTDIR]     (default OUTDIR = cache/melee)
//
// Writes named parameter sets, using the field names of the Melee decomp's own structs:
//   common.json               ftCommonData (PlCo.dat root ftLoadCommonData[0]) — every field
//   fighters/<name>.json      ftCo_DatAttrs of each fighter (Pl<Xx>.dat root ftData<Name>.x0)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "gen/melee_data.h"
#include "melee_dat.h"
#include "melee_fighters.h"
#include "melee_iso.h"
#include "sm_cache.h"


static void write_fields(FILE *o, const u8 *p, const SmFieldDesc *f, int n)
{
    fputs("  \"fields\": {\n", o);
    for (int i = 0; i < n; i++) {
        const u8 *q = p + f[i].offset;
        fprintf(o, "    \"%s\": ", f[i].name);
        switch (f[i].kind) {
        case SM_FIELD_F32: fprintf(o, "%.9g", be_f32(q)); break;
        case SM_FIELD_S32: fprintf(o, "%d", be_s32(q)); break;
        case SM_FIELD_U32: fprintf(o, "%u", be_u32(q)); break;
        case SM_FIELD_S16: fprintf(o, "%d", be_s16(q)); break;
        case SM_FIELD_U16: fprintf(o, "%u", be_u16(q)); break;
        case SM_FIELD_S8: fprintf(o, "%d", be_s8(q)); break;
        case SM_FIELD_U8: fprintf(o, "%u", be_u8(q)); break;
        }
        fputs(i + 1 < n ? ",\n" : "\n", o);
    }
    fputs("  }\n", o);
}

static bool load(GcIso *iso, DataArena *a, const char *file, MeleeDat *d)
{
    u32 size;
    u8 *buf = gciso_read(iso, file, &size);
    if (!buf) return false;
    bool ok = melee_dat_load(a, buf, size, d);
    free(buf);
    return ok;
}

int main(int argc, char **argv)
{
    if (argc < 2) { fputs("usage: meleeimport ISO [OUTDIR]   (default OUTDIR: <cache root>/melee, sm_cache.h)\n", stderr); return 2; }
    const char *outdir = argc > 2 ? argv[2] : sm_cache_default_dir(0, "melee");
    char err[256], path[1024];
    GcIso *iso = gciso_open(argv[1], err, sizeof err);
    if (!iso) { fprintf(stderr, "meleeimport: %s\n", err); return 1; }
    if (strcmp(gciso_game_id(iso), "GALE01") || gciso_revision(iso) != 2)
        fprintf(stderr, "meleeimport: warning: %s rev %d is not NTSC 1.02 (GALE01 rev 2)\n", gciso_game_id(iso),
                gciso_revision(iso));
    snprintf(path, sizeof path, "%s/fighters", outdir);
    sm_cache_mkdirs(path);

    DataArena a;
    data_arena_init(&a, 256u << 20);
    MeleeDat d;

    if (!load(iso, &a, "PlCo.dat", &d)) { fputs("meleeimport: PlCo.dat unreadable\n", stderr); return 1; }
    const u8 *common = data_ptr(&a, be_u32(data_ptr(&a, melee_dat_root(&d, "ftLoadCommonData"))));
    snprintf(path, sizeof path, "%s/common.json", outdir);
    FILE *o = fopen(path, "w");
    fprintf(o, "{\n  \"game\": \"melee\", \"struct\": \"ftCommonData\", \"source\": \"PlCo.dat:ftLoadCommonData[0]\",\n");
    write_fields(o, common, kftCommonDataFields, SM_ARRAY_COUNT(kftCommonDataFields));
    fputs("}\n", o);
    fclose(o);
    printf("common.json: %d fields\n", SM_ARRAY_COUNT(kftCommonDataFields));

    int nf = 0;
    for (int i = 0; i < SM_ARRAY_COUNT(kMeleeFighters); i++) {
        if (!load(iso, &a, kMeleeFighters[i].file, &d)) { fprintf(stderr, "meleeimport: %s unreadable\n", kMeleeFighters[i].file); continue; }
        DataAddr root = melee_dat_root(&d, kMeleeFighters[i].root);
        if (!root) { fprintf(stderr, "meleeimport: no %s in %s\n", kMeleeFighters[i].root, kMeleeFighters[i].file); continue; }
        const u8 *attr = data_ptr(&a, ftData_x0_v(data_ptr(&a, root)));
        snprintf(path, sizeof path, "%s/fighters/%s.json", outdir, kMeleeFighters[i].name);
        o = fopen(path, "w");
        fprintf(o, "{\n  \"game\": \"melee\", \"fighter\": \"%s\", \"struct\": \"ftCo_DatAttrs\", \"source\": \"%s:%s.x0\",\n",
                kMeleeFighters[i].name, kMeleeFighters[i].file, kMeleeFighters[i].root);
        write_fields(o, attr, kftCo_DatAttrsFields, SM_ARRAY_COUNT(kftCo_DatAttrsFields));
        fputs("}\n", o);
        fclose(o);
        nf++;
    }
    printf("fighters: %d of %d\n", nf, SM_ARRAY_COUNT(kMeleeFighters));
    gciso_close(iso);
    return 0;
}
