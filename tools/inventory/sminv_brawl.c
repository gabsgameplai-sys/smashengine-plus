// sminv_brawl.c — the inventory helper's Brawl part: the BRSTM format
// over the engine's reader (brawl_audio_rsar.h) and commands reading the game folder (sminv.h).
//
//   sminv brawl walk GAME                         every file: "path<TAB>size"
//   sminv brawl extract GAME OUTDIR               game paths on stdin -> OUTDIR/<path> (existing files kept)
//   sminv brawl brsar BRSAR_FILE                 the archive's stream sounds: "index<TAB>name<TAB>file path<TAB>volume"
//   sminv brawl bgmlists SND_BGM_DAT             snd_bgm.dat's rows: "list<TAB>brsar index<TAB>frequency"
//   sminv brawl arc FILE OUTDIR                  an ARC/.pac's children (decompressed; nested ARCs two levels
//                                                down as <i>/...): OUTDIR/<i>_<type>_<index>.<tag>, one line each
#include "sminv.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "brawl_arc.h"
#include "brawl_audio_rsar.h"
#include "brawl_disc.h"

static u32 be32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }

// --- the "brstm" format: one pass, no loop ---------------------------------------------------------------

typedef struct InvBrstm {
    BrstmStream s;
    u32 left;                 // frames still to give (the song's length, so a looping stream stops)
} InvBrstm;

static u32 bs_read(void *user, s16 *out, u32 frames)
{
    InvBrstm *b = user;
    if (frames > b->left) frames = b->left;
    if (!frames) return 0;
    u32 got = brstm_read(&b->s, out, frames);
    b->left -= got;
    return got;
}

static void bs_close(void *user)
{
    InvBrstm *b = user;
    brstm_close(&b->s);
    free(b);
}

static bool bs_open(const u8 *data, size_t n, InvAudio *out, char *err, size_t errlen)
{
    InvBrstm *b = calloc(1, sizeof *b);
    if (!b || n > 0xFFFFFFFFu || !brstm_open(&b->s, data, (u32)n)) {
        free(b);
        snprintf(err, errlen, "not a BRSTM the reader takes");
        return false;
    }
    memset(out, 0, sizeof *out);
    out->rate = b->s.rate;
    out->channels = b->s.channels > 2 ? 2 : b->s.channels;
    out->frames = b->s.end;
    out->loop_start = b->s.loop ? (s64)b->s.loop_start : -1;
    out->loop_end = b->s.loop ? (s64)b->s.end : -1;
    b->left = b->s.end;
    out->user = b;
    out->read = bs_read;
    out->close = bs_close;
    return true;
}

static const InvFormat kBrstm = { "brstm", bs_open };
static const InvFormat *const kFormats[] = { &kBrstm, NULL };

const InvFormat *const *inv_formats_brawl(void) { return kFormats; }

// --- commands ------------------------------------------------------------------------------------------

static void walk_fn(const char *path, u32 size, bool is_dir, void *user)
{
    (void)user;
    if (!is_dir) printf("%s\t%u\n", path, size);
}

static bool mkdirs(const char *file)
{
    char p[2048];
    snprintf(p, sizeof p, "%s", file);
    for (char *s = p + 1; *s; s++)
        if (*s == '/') {
            *s = 0;
            if (mkdir(p, 0755) && errno != EEXIST) return false;
            *s = '/';
        }
    return true;
}

static BrawlDisc *open_disc(const char *iso)
{
    char err[512];
    BrawlDisc *d = brawl_disc_open(iso, err, sizeof err);
    if (!d) fprintf(stderr, "sminv brawl: %s\n", err);
    return d;
}

static int cmd_extract(const char *iso, const char *dir)
{
    BrawlDisc *d = open_disc(iso);
    if (!d) return 1;
    char line[1024];
    int bad = 0;
    while (fgets(line, sizeof line, stdin)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!line[0]) continue;
        char out[2048];
        snprintf(out, sizeof out, "%s/%s", dir, line[0] == '/' ? line + 1 : line);
        struct stat st;
        if (!stat(out, &st)) continue;
        u32 size = 0;
        u8 *b = brawl_disc_read(d, line, &size);
        if (!b) {
            fprintf(stderr, "sminv brawl: %s: not in the game folder\n", line);
            bad++;
            continue;
        }
        mkdirs(out);
        char tmp[2100];
        snprintf(tmp, sizeof tmp, "%s.part", out);
        FILE *f = fopen(tmp, "wb");
        if (f && fwrite(b, 1, size, f) == size && !fclose(f)) rename(tmp, out);
        else {
            if (f) fclose(f);
            bad++;
        }
        free(b);
    }
    brawl_disc_close(d);
    return bad ? 1 : 0;
}

static void write_file(const char *path, const u8 *b, u32 n)
{
    mkdirs(path);
    FILE *f = fopen(path, "wb");
    if (f) {
        fwrite(b, 1, n, f);
        fclose(f);
    }
}

// An ARC's children, decompressed, nested ARCs below <i>/ (two levels); a lone compressed file as raw.bin.
static int dump_arc(const u8 *b, u32 size, const char *dir, int depth)
{
    BrawlArc arc;
    if (!brawl_arc_parse(b, size, &arc)) {
        u32 n = 0;
        u8 *dec = brawl_is_compressed(b, size) ? brawl_decompress(b, size, &n) : NULL;
        if (!dec) return 0;
        char p[2048];
        snprintf(p, sizeof p, "%s/raw.bin", dir);
        write_file(p, dec, n);
        printf("%s\t%u\n", p, n);
        free(dec);
        return 1;
    }
    int w = 0;
    for (u32 i = 0; i < arc.nchildren; i++) {
        u8 *own = NULL;
        u32 sz = 0;
        const u8 *c = brawl_arc_child_bytes(&arc, i, &sz, &own);
        if (!c) continue;
        char tag[6] = "bin";
        if (sz >= 4 && !memcmp(c, "bres", 4)) snprintf(tag, sizeof tag, "brres");
        else if (sz >= 3 && !memcmp(c, "ARC", 3)) snprintf(tag, sizeof tag, "arc");
        else if (sz >= 4 && !memcmp(c, "RSTM", 4)) snprintf(tag, sizeof tag, "brstm");
        char p[2048];
        snprintf(p, sizeof p, "%s/%u_%d_%d.%s", dir, i, arc.child[i].type, arc.child[i].index, tag);
        write_file(p, c, sz);
        printf("%s\t%u\n", p, sz);
        w++;
        if (!strcmp(tag, "arc") && depth < 2) {
            char sub[2048];
            snprintf(sub, sizeof sub, "%s/%u", dir, i);
            w += dump_arc(c, sz, sub, depth + 1);
        }
        free(own);
    }
    brawl_arc_free(&arc);
    return w;
}

static int cmd_brsar(const char *path)
{
    size_t n = 0;
    u8 *b = inv_read_file(path, &n);
    if (!b) return 1;
    u32 meta = brsar_meta_size(b, (u32)n);
    if (!meta || meta > n) {
        free(b);
        return 1;
    }
    u8 *m = malloc(meta);
    memcpy(m, b, meta);
    free(b);
    Brsar r;
    if (!brsar_parse(&r, m, meta)) return 1;
    for (u32 i = 0; i < r.nsounds; i++) {
        BrsarSound s;
        if (!brsar_sound(&r, i, &s) || s.type != BRSAR_STRM) continue;
        const char *fp = brsar_file_path(&r, s.file);
        printf("%u\t%s\t%s\t%u\n", i, s.name ? s.name : "", fp ? fp : "", s.volume);
    }
    brsar_free(&r);
    return 0;
}

static int cmd_bgmlists(const char *path)
{
    size_t n = 0;
    u8 *d = inv_read_file(path, &n);
    if (!d) return 1;
    for (size_t o = 0x20; o + 12 <= n; o += 12) {
        if (d[o] == 0xFF) break;
        printf("%u\t%u\t%u\n", d[o], be32(d + o + 4), d[o + 8]);
    }
    free(d);
    return 0;
}

int inv_main_brawl(int argc, char **argv)
{
    if (argc >= 3 && !strcmp(argv[1], "walk")) {
        BrawlDisc *d = open_disc(argv[2]);
        if (!d) return 1;
        brawl_disc_walk(d, walk_fn, NULL);
        brawl_disc_close(d);
        return 0;
    }
    if (argc >= 4 && !strcmp(argv[1], "extract")) return cmd_extract(argv[2], argv[3]);
    if (argc >= 3 && !strcmp(argv[1], "brsar")) return cmd_brsar(argv[2]);
    if (argc >= 3 && !strcmp(argv[1], "bgmlists")) return cmd_bgmlists(argv[2]);
    if (argc >= 4 && !strcmp(argv[1], "arc")) {
        size_t n = 0;
        u8 *b = inv_read_file(argv[2], &n);
        int w = b ? dump_arc(b, (u32)n, argv[3], 0) : 0;
        free(b);
        return w ? 0 : 1;
    }
    fprintf(stderr, "usage: sminv brawl (walk GAME | extract GAME OUTDIR <paths | brsar FILE | bgmlists FILE)\n");
    return 2;
}
