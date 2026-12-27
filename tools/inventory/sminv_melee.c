// sminv_melee.c — the inventory helper's Melee family (Melee 1.02 and ACE 2.0): the .hps song format and the
// disc commands tools/inventory/inv_melee.py runs (sminv.h).
//
//   sminv melee ls ISO                 every file: "path<TAB>size<TAB>fnv1a64 hex" (content hashes, to compare a
//                                      patched disc with the vanilla one)
//   sminv melee extract ISO DIR        the paths on stdin into DIR/<path> (a file already there at its size is kept)
//   sminv melee ground ISO FILE...     each stage file's grGroundParam rows (gr/types.h StageParam):
//                                      "file<TAB>stkind<TAB>main song<TAB>alt song<TAB>rule<TAB>chance"
//   sminv melee hps-names              the song table (lb/lbaudio_ax.c hps_files): "id<TAB>name"
#include "sminv.h"

#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "melee_audio.h"
#include "melee_dat.h"
#include "melee_iso.h"
#include "sm_be.h"
#include "sm_data.h"

// --- the "hps" format ------------------------------------------------------------------------------

typedef struct HpsIn { MeleeHps h; } HpsIn;

static void hps_close(void *user)
{
    HpsIn *in = user;
    melee_hps_close(&in->h);
    free(in);
}

static bool hps_open(const u8 *b, size_t n, InvAudio *out, char *err, size_t errlen)
{
    HpsIn *in = calloc(1, sizeof *in);
    if (!melee_hps_open(&in->h, b, (u32)n, false)) {
        free(in);
        snprintf(err, errlen, "not a .hps stream");
        return false;
    }
    memset(out, 0, sizeof *out);
    out->rate = in->h.rate;
    out->channels = in->h.chans;
    melee_hps_length(b, (u32)n, &out->frames, &out->loop_start);
    out->loop_end = out->loop_start >= 0 ? out->frames : -1;
    out->user = in;
    out->read = melee_hps_read;
    out->close = hps_close;
    return true;
}

static const InvFormat kHpsFormat = { "hps", hps_open };
static const InvFormat *const kFormats[] = { &kHpsFormat, NULL };

const InvFormat *const *inv_formats_melee(void) { return kFormats; }

// --- disc commands -------------------------------------------------------------------------------

typedef struct LsCtx { const GcIso *iso; } LsCtx;

static void ls_one(void *user, const char *path, u64 off, u32 size)
{
    LsCtx *c = user;
    (void)off;
    u32 n = 0;
    u8 *b = gciso_read(c->iso, path, &n);
    u64 h = 0xcbf29ce484222325ull;
    for (u32 i = 0; b && i < n; i++) h = (h ^ b[i]) * 0x100000001b3ull;
    free(b);
    printf("%s\t%u\t%016llx\n", path, size, (unsigned long long)h);
}

static void mkdirs(const char *file)
{
    char p[2048];
    snprintf(p, sizeof p, "%s", file);
    for (char *s = p + 1; *s; s++)
        if (*s == '/') {
            *s = 0;
            mkdir(p, 0755);
            *s = '/';
        }
}

static int ground(const GcIso *iso, const char *file)
{
    u32 size = 0;
    u8 *f = gciso_read(iso, file, &size);
    if (!f) return 1;
    DataArena a;
    data_arena_init(&a, size + 0x10000);
    MeleeDat d;
    if (melee_dat_load(&a, f, size, &d)) {
        DataAddr gp = melee_dat_root(&d, "grGroundParam");
        if (gp) {
            const u8 *g = data_ptr(&a, gp);
            DataAddr rows = be_u32(g + 0xB0);
            s32 n = be_s32(g + 0xB4);
            for (s32 i = 0; rows && i < n && i < 512; i++) {
                const u8 *r = data_ptr(&a, rows + 0x64 * (u32)i);
                printf("%s\t%d\t%d\t%d\t%d\t%d\n", file, be_s32(r), be_s32(r + 4), be_s32(r + 8), be_s16(r + 0x14), be_s16(r + 0x16));
            }
        }
    }
    data_arena_free(&a);
    free(f);
    return 0;
}

int inv_main_melee(int argc, char **argv)
{
    if (argc >= 2 && !strcmp(argv[1], "hps-names")) {
        for (s32 i = 0; melee_audio_bgm_name(i); i++) printf("%d\t%s\n", (int)i, melee_audio_bgm_name(i));
        return 0;
    }
    if (argc < 3) {
        fprintf(stderr, "usage: sminv melee (ls ISO | extract ISO DIR | ground ISO FILE... | hps-names)\n");
        return 1;
    }
    char err[256];
    GcIso *iso = gciso_open(argv[2], err, sizeof err);
    if (!iso) {
        fprintf(stderr, "sminv melee: %s: %s\n", argv[2], err);
        return 1;
    }
    int rc = 0;
    if (!strcmp(argv[1], "ls")) {
        LsCtx c = { iso };
        gciso_each(iso, ls_one, &c);
    } else if (!strcmp(argv[1], "extract") && argc >= 4) {
        char line[1024];
        while (fgets(line, sizeof line, stdin)) {
            line[strcspn(line, "\r\n")] = 0;
            if (!line[0]) continue;
            char out[2048];
            snprintf(out, sizeof out, "%s/%s", argv[3], line);
            u32 want = 0;
            struct stat st;
            if (gciso_stat(iso, line, &want) && !stat(out, &st) && (u64)st.st_size == want) continue;
            u32 n = 0;
            u8 *b = gciso_read(iso, line, &n);
            if (!b) {
                fprintf(stderr, "sminv melee: no %s\n", line);
                rc = 1;
                continue;
            }
            mkdirs(out);
            FILE *f = fopen(out, "wb");
            if (f) {
                fwrite(b, 1, n, f);
                fclose(f);
            } else rc = 1;
            free(b);
        }
    } else if (!strcmp(argv[1], "ground")) {
        for (int i = 3; i < argc; i++) ground(iso, argv[i]);
    } else {
        fprintf(stderr, "sminv melee: unknown command %s\n", argv[1]);
        rc = 1;
    }
    fflush(stdout);
    gciso_close(iso);
    return rc;
}
