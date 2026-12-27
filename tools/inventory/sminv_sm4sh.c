// sminv_sm4sh.c — the inventory helper's Smash 4 family (sminv.h): the loose IDSP BGM banks and reading the
// .wua (base game, 1.1.7 update, DLC) through the engine's own readers (sm4sh_disc.h, sm4sh_fs.h). Never prints
// file contents.
//
//   sminv sm4sh disc-ls WUA                     every file of every title: "title<TAB>path<TAB>size"
//   sminv sm4sh fs-ls WUA [PREFIX]              the resource tree (update applied): "path<TAB>size<TAB>source"
//   sminv sm4sh fs-get WUA OUTDIR               paths on stdin (resource paths under data/) -> OUTDIR/<path>
//   sminv sm4sh disc-get WUA OUTDIR             "title<TAB>path" lines on stdin -> OUTDIR/<title>/<path>
//   sminv sm4sh bgm-heads WUA                   every content/sound/bgm/*.nus3bank of each title: one JSON line
//                                               {title, path, size, tone, channels, rate, samples, loop_start, loop_end}
//   sminv sm4sh mmb FILE                        bgm_mymusic.mmb's lists as JSON lines {list, entries:[[bgm, index, sub, rarity]]}
//   sminv sm4sh mpb FILE                        bgm_property.mpb's entries as JSON lines {bgm, title, loop_ms, loop, ms, samples}
//   sminv [opts] sm4sh clips WUA                "title<TAB>path<TAB>OUT" lines on stdin: a clip of each bank read from
//                                               the .wua (OUT "-": info only), printed as clip-many does
// Titles are "game", "update", "dlc". Format "idsp": a loose .nus3bank (its first tone) or a bare IDSP file.
#include "sminv.h"

#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "au_idsp.h"
#include "sm4sh_audio_data.h"
#include "sm4sh_disc.h"
#include "sm4sh_fs.h"

static const char *const kTitle[SM4SH_NTITLES] = { "game", "update", "dlc" };

// --- the "idsp" format ---------------------------------------------------------------------------

typedef struct IdspIn {
    Sm4shBank bk;
    bool have_bk;
    AuIdspStream st;
    u32 played, total;
} IdspIn;

static u32 idsp_read(void *user, s16 *out, u32 frames)
{
    IdspIn *s = user;
    if (s->played >= s->total) return 0;   // one pass: the clip never loops
    if (frames > s->total - s->played) frames = s->total - s->played;
    u32 got = au_idsp_stream_read(&s->st, out, frames);
    s->played += got;
    return got;
}

static void idsp_close(void *user)
{
    IdspIn *s = user;
    if (s->have_bk) sm4sh_nus3bank_free(&s->bk);
    free(s);
}

static bool idsp_open(const u8 *b, size_t n, InvAudio *out, char *err, size_t errlen)
{
    IdspIn *s = calloc(1, sizeof *s);
    AuIdsp h;
    bool ok = false;
    if (n >= 4 && !memcmp(b, "IDSP", 4)) ok = au_idsp_parse(b, (u32)n, &h);
    else if (sm4sh_nus3bank_parse(b, (u32)n, &s->bk)) {
        s->have_bk = true;
        for (u32 t = 0; t < s->bk.ntones && !ok; t++)
            if (s->bk.tone[t].size) ok = au_idsp_parse(b + s->bk.tone[t].off, s->bk.tone[t].size, &h);
    }
    if (!ok) {
        snprintf(err, errlen, "no IDSP");
        idsp_close(s);
        return false;
    }
    au_idsp_stream_init(&s->st, &h);
    s->total = h.samples;
    memset(out, 0, sizeof *out);
    out->rate = h.rate;
    out->channels = h.channels > 2 ? 2 : h.channels;
    out->frames = h.samples;
    out->loop_start = h.loop ? h.loop_start : -1;
    out->loop_end = h.loop ? h.loop_end : -1;
    out->user = s;
    out->read = idsp_read;
    out->close = idsp_close;
    return true;
}

static const InvFormat kIdsp = { "idsp", idsp_open };
static const InvFormat *const kFormats[] = { &kIdsp, NULL };

const InvFormat *const *inv_formats_sm4sh(void) { return kFormats; }

// --- helpers -------------------------------------------------------------------------------------

static u32 le32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }

static Sm4shDisc *open_wua(const char *path)
{
    char err[512];
    Sm4shDisc *d = sm4sh_disc_open(path, err, sizeof err);
    if (!d) fprintf(stderr, "sminv sm4sh: can't open the image (%s)\n", err);
    return d;
}

static s32 title_of(const char *s)
{
    for (s32 t = 0; t < SM4SH_NTITLES; t++)
        if (!strcmp(s, kTitle[t])) return t;
    return -1;
}

static void mkdirs_for(const char *file)
{
    char p[2048];
    snprintf(p, sizeof p, "%s", file);
    for (char *c = p + 1; *c; c++)
        if (*c == '/') {
            *c = 0;
            mkdir(p, 0755);
            *c = '/';
        }
}

static bool write_file(const char *path, const u8 *b, size_t n)
{
    mkdirs_for(path);
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    bool ok = fwrite(b, 1, n, f) == n;
    fclose(f);
    return ok;
}

static void chomp(char *s) { s[strcspn(s, "\r\n")] = 0; }

// --- disc listing --------------------------------------------------------------------------------

typedef struct Walk {
    Sm4shDisc *d;
    s32 title;
} Walk;

static void ls_fn(const char *path, u64 size, bool is_dir, void *user)
{
    Walk *w = user;
    if (!is_dir) printf("%s\t%s\t%llu\n", kTitle[w->title], path, (unsigned long long)size);
}

static void fs_ls_fn(const char *path, u32 size, u32 flags, void *user)
{
    Sm4shFs *fs = user;
    if (flags & 0x200) return;   // directories
    printf("%s\t%u\t%s\n", path, size, sm4sh_fs_source(fs, path));
}

typedef struct FsPrefix {
    Sm4shFs *fs;
    const char *prefix;
} FsPrefix;

static void fs_ls_prefix_fn(const char *path, u32 size, u32 flags, void *user)
{
    FsPrefix *p = user;
    if (strncmp(path, p->prefix, strlen(p->prefix))) return;
    fs_ls_fn(path, size, flags, p->fs);
}

static void head_fn(const char *path, u64 size, bool is_dir, void *user)
{
    Walk *w = user;
    if (is_dir || !strstr(path, "sound/bgm/") || !strstr(path, ".nus3bank")) return;
    u64 n = size < 0x20000 ? size : 0x20000;
    u8 *b = malloc(n ? n : 1);
    if (!b || !sm4sh_disc_tread(w->d, w->title, path, 0, b, n)) {
        free(b);
        return;
    }
    printf("{\"title\":\"%s\",\"path\":", kTitle[w->title]);
    inv_json_str(stdout, path);
    printf(",\"size\":%llu", (unsigned long long)size);
    // the bank's first tone name, then its IDSP header (the first one in the header's 128 KB)
    Sm4shBank bk;
    if (sm4sh_nus3bank_parse(b, (u32)n, &bk)) {
        if (bk.ntones && bk.tone[0].name) {
            printf(",\"tone\":");
            inv_json_str(stdout, bk.tone[0].name);
        }
        printf(",\"bank\":");
        inv_json_str(stdout, bk.name);
        sm4sh_nus3bank_free(&bk);
    }
    for (u64 o = 0; o + 0x30 < n; o += 4)
        if (!memcmp(b + o, "IDSP", 4)) {
            {   // the header's fields as stored (the data past 128 KB isn't read, so no full parse)
                const u8 *p = b + o;
                u32 ch = (u32)p[8] << 24 | (u32)p[9] << 16 | (u32)p[10] << 8 | p[11];
                u32 rate = (u32)p[12] << 24 | (u32)p[13] << 16 | (u32)p[14] << 8 | p[15];
                u32 smp = (u32)p[16] << 24 | (u32)p[17] << 16 | (u32)p[18] << 8 | p[19];
                u32 ls = (u32)p[20] << 24 | (u32)p[21] << 16 | (u32)p[22] << 8 | p[23];
                u32 le = (u32)p[24] << 24 | (u32)p[25] << 16 | (u32)p[26] << 8 | p[27];
                printf(",\"channels\":%u,\"rate\":%u,\"samples\":%u,\"loop_start\":%u,\"loop_end\":%u", ch, rate, smp, ls, le);
            }
            break;
        }
    printf("}\n");
    free(b);
}

// --- My Music and the property table -------------------------------------------------------------

static int cmd_mmb(const char *path)
{
    size_t n = 0;
    u8 *m = inv_read_file(path, &n);
    if (!m || n < 12 || memcmp(m, "MMB", 3)) return 1;
    u32 count = le32(m + 8);
    u32 start = 12 + 4 * count + 0x20;
    for (u32 l = 0; l < count && 12 + 4 * (u64)(l + 1) <= n; l++) {
        u32 o = start + le32(m + 12 + 4 * l);
        if ((u64)o + 4 > n) continue;
        u32 k = le32(m + o);
        printf("{\"list\":%u,\"entries\":[", l);
        for (u32 j = 0; j < k && (u64)o + 4 + 0x3C * (j + 1) <= n; j++) {
            const u8 *e = m + o + 4 + 0x3C * j;
            printf("%s[%d,%d,%d,%d]", j ? "," : "", (int)(s32)le32(e), (int)(s16)(e[4] | e[5] << 8), (int)(s16)(e[6] | e[7] << 8),
                   (int)(s32)le32(e + 8));
        }
        printf("]}\n");
    }
    free(m);
    return 0;
}

static int cmd_mpb(const char *path)
{
    size_t n = 0;
    u8 *p = inv_read_file(path, &n);
    if (!p || n < 12 || memcmp(p, "MPB", 3)) return 1;
    u32 count = le32(p + 8);
    for (u32 id = 0; id < count && 12 + 4 * (u64)(id + 1) <= n; id++) {
        u32 off = le32(p + 12 + 4 * id);
        u64 e = 12 + 4 * (u64)count + off;
        if (off == 0xFFFFFFFFu || e + 0x74 > n) continue;
        char title[0x3D];
        memcpy(title, p + e, 0x3C);
        title[0x3C] = 0;
        printf("{\"bgm\":%u,\"title\":", id);
        inv_json_str(stdout, title);
        printf(",\"vals\":[");
        for (u32 k = 0; k < 8; k++) printf("%s%d", k ? "," : "", (int)(s32)le32(p + e + 0x3C + 4 * k));
        printf("],\"loop_ms\":[%u,%u],\"loop\":[%u,%u],\"ms\":%u,\"samples\":%u}\n", le32(p + e + 0x5C), le32(p + e + 0x60),
               le32(p + e + 0x64), le32(p + e + 0x68), le32(p + e + 0x6C), le32(p + e + 0x70));
    }
    free(p);
    return 0;
}

// --- clips straight from the image ---------------------------------------------------------------

static int cmd_clips(Sm4shDisc *d, const InvClipOpts *o)
{
    char line[4096];
    while (fgets(line, sizeof line, stdin)) {
        chomp(line);
        char *a = strchr(line, '\t'), *b = a ? strchr(a + 1, '\t') : NULL;
        if (!a || !b) continue;
        *a = *b = 0;
        const char *path = a + 1, *out = b + 1;
        char in[1100], err[512] = "";
        snprintf(in, sizeof in, "%s:%s", line, path);
        s32 t = title_of(line);
        u64 size = 0;
        u8 *f = t >= 0 ? sm4sh_disc_tread_all(d, (Sm4shTitle)t, path, &size) : NULL;
        InvAudio au;
        InvClipInfo info;
        memset(&info, 0, sizeof info);
        bool ok = f && idsp_open(f, size, &au, err, sizeof err);
        if (!f) snprintf(err, sizeof err, "can't read");
        if (ok) ok = inv_clip_encode(&au, strcmp(out, "-") ? out : NULL, o, &info, err, sizeof err);
        inv_clip_print(in, out, ok, &info, err);
        free(f);
    }
    return 0;
}

int inv_main_sm4sh(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: sminv sm4sh (disc-ls|fs-ls|fs-get|disc-get|bgm-heads|clips) WUA ... | (mmb|mpb) FILE\n");
        return 1;
    }
    const char *cmd = argv[1];
    if (!strcmp(cmd, "mmb")) return cmd_mmb(argv[2]);
    if (!strcmp(cmd, "mpb")) return cmd_mpb(argv[2]);
    Sm4shDisc *d = open_wua(argv[2]);
    if (!d) return 1;
    int rc = 0;
    if (!strcmp(cmd, "disc-ls") || !strcmp(cmd, "bgm-heads")) {
        for (s32 t = 0; t < SM4SH_NTITLES; t++) {
            if (!sm4sh_disc_has_title(d, (Sm4shTitle)t)) continue;
            Walk w = { d, t };
            sm4sh_disc_twalk(d, (Sm4shTitle)t, !strcmp(cmd, "disc-ls") ? ls_fn : head_fn, &w);
        }
    } else if (!strcmp(cmd, "disc-get") && argc >= 4) {
        char line[4096];
        while (fgets(line, sizeof line, stdin)) {
            chomp(line);
            char *tab = strchr(line, '\t');
            if (!tab) continue;
            *tab = 0;
            s32 t = title_of(line);
            u64 size = 0;
            u8 *f = t >= 0 ? sm4sh_disc_tread_all(d, (Sm4shTitle)t, tab + 1, &size) : NULL;
            char out[4096];
            snprintf(out, sizeof out, "%s/%s/%s", argv[3], line, tab + 1);
            printf("%s\t%s\n", f && write_file(out, f, size) ? "ok" : "fail", out);
            free(f);
        }
    } else if (!strcmp(cmd, "fs-ls") || !strcmp(cmd, "fs-get")) {
        char err[512];
        Sm4shFs *fs = sm4sh_fs_open(d, true, err, sizeof err);
        if (!fs) {
            fprintf(stderr, "sminv sm4sh: resource: %s\n", err);
            rc = 1;
        } else if (!strcmp(cmd, "fs-ls")) {
            if (argc >= 4) {
                FsPrefix p = { fs, argv[3] };
                sm4sh_fs_walk(fs, fs_ls_prefix_fn, &p);
            } else sm4sh_fs_walk(fs, fs_ls_fn, fs);
        } else if (argc >= 4) {
            char line[4096];
            while (fgets(line, sizeof line, stdin)) {
                chomp(line);
                if (!line[0]) continue;
                u32 size = 0;
                u8 *f = sm4sh_fs_read(fs, line, &size);
                char out[4096];
                snprintf(out, sizeof out, "%s/%s", argv[3], line);
                printf("%s\t%s\n", f && write_file(out, f, size) ? "ok" : "fail", out);
                free(f);
            }
        }
        if (fs) sm4sh_fs_close(fs);
    } else if (!strcmp(cmd, "clips")) {
        InvClipOpts o = { 30.0F, 0.0F, 40 };
        // the core's options precede "sm4sh": read them back from the environment the driver sets
        const char *e;
        if ((e = getenv("SMINV_SECS"))) o.secs = (f32)atof(e);
        if ((e = getenv("SMINV_START"))) o.start = (f32)atof(e);
        if ((e = getenv("SMINV_KBPS"))) o.kbps = atoi(e);
        rc = cmd_clips(d, &o);
    } else {
        fprintf(stderr, "sminv sm4sh: unknown command %s\n", cmd);
        rc = 2;
    }
    fflush(stdout);
    sm4sh_disc_close(d);
    return rc;
}
