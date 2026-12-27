// sminv.c — the inventory helper's core: the engine's stage lists and the preview clips (sminv.h).
#include "sminv.h"

#include <math.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>

#include "assetcache.h"
#include "au_clip.h"
#include "fsession.h"
#include "gamedata.h"
#include "manifest.h"

static int usage(void)
{
    fprintf(stderr,
            "usage: sminv stages [GAMES]\n"
            "       sminv [--secs N] [--start SEC] [--kbps N] [--wav] clip FORMAT IN OUT.ogg   (--wav: as decoded, OUT is a .wav)\n"
            "       sminv [--secs N] [--start SEC] [--kbps N] clip-many FORMAT   (IN<TAB>OUT lines on stdin)\n"
            "       sminv (ssb64|melee|brawl|sm4sh|ult) ...\n");
    return 1;
}

u8 *inv_read_file(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8 *b = malloc(n > 0 ? (size_t)n : 1);
    if (!b || (n > 0 && fread(b, 1, (size_t)n, f) != (size_t)n)) {
        free(b);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *size = (size_t)n;
    return b;
}

void inv_json_str(FILE *f, const char *s)
{
    fputc('"', f);
    for (; s && *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') fprintf(f, "\\%c", c);
        else if (c < 0x20) fprintf(f, "\\u%04x", c);
        else fputc(c, f);
    }
    fputc('"', f);
}

// A path in single quotes for the shell (popen).
static void shell_quote(char *out, size_t n, const char *s)
{
    size_t o = 0;
    if (o + 1 < n) out[o++] = '\'';
    for (; *s && o + 5 < n; s++) {
        if (*s == '\'') {
            memcpy(out + o, "'\\''", 4);
            o += 4;
        } else out[o++] = *s;
    }
    if (o + 1 < n) out[o++] = '\'';
    out[o] = 0;
}

// --- the "ffmpeg" format: anything ffmpeg decodes, piped as stereo s16 at 48 kHz ----------------------

typedef struct FfIn { FILE *p; } FfIn;

static u32 ff_read(void *user, s16 *out, u32 frames)
{
    FfIn *f = user;
    return (u32)fread(out, 4, frames, f->p);
}

static void ff_close(void *user)
{
    FfIn *f = user;
    if (f->p) pclose(f->p);
    free(f);
}

bool inv_ffmpeg_open(const char *path, InvAudio *out, char *err, size_t errlen)
{
    char q[2048], cmd[4096];
    shell_quote(q, sizeof q, path);
    memset(out, 0, sizeof *out);
    out->frames = out->loop_start = out->loop_end = -1;
    out->rate = 48000;
    out->channels = 2;
    // the length and channel count from ffprobe (no decode)
    snprintf(cmd, sizeof cmd, "ffprobe -v error -select_streams a:0 -show_entries stream=channels:format=duration -of csv=p=0 %s </dev/null 2>/dev/null", q);
    FILE *p = popen(cmd, "r");
    if (p) {
        char line[256];
        s32 nl = 0;
        while (fgets(line, sizeof line, p)) {
            double v = atof(line);
            if (nl == 0 && v > 0 && v < 16) out->channels = (u32)v;
            else if (v > 0) out->frames = (s64)(v * 48000.0 + 0.5);
            nl++;
        }
        pclose(p);
    }
    if (out->channels > 2) out->channels = 2;
    snprintf(cmd, sizeof cmd, "ffmpeg -nostdin -v error -i %s -f s16le -ac 2 -ar 48000 - 2>/dev/null", q);
    FfIn *f = calloc(1, sizeof *f);
    f->p = popen(cmd, "r");
    if (!f->p) {
        free(f);
        snprintf(err, errlen, "ffmpeg didn't start");
        return false;
    }
    out->user = f;
    out->read = ff_read;
    out->close = ff_close;
    return true;
}

static bool ff_open_bytes(const u8 *b, size_t n, InvAudio *out, char *err, size_t errlen)
{
    (void)b, (void)n, (void)out;
    snprintf(err, errlen, "the ffmpeg format opens by path");
    return false;
}
static const InvFormat kFfmpeg = { "ffmpeg", ff_open_bytes };

const InvFormat *inv_format(const char *name)
{
    if (!strcmp(name, "ffmpeg")) return &kFfmpeg;
    const InvFormat *const *(*fams[])(void) = { inv_formats_ssb64, inv_formats_melee, inv_formats_brawl, inv_formats_sm4sh,
                                                inv_formats_ult };
    for (size_t k = 0; k < sizeof fams / sizeof fams[0]; k++) {
        const InvFormat *const *l = fams[k]();
        for (s32 i = 0; l && l[i]; i++)
            if (!strcmp(l[i]->name, name)) return l[i];
    }
    return NULL;
}

// --- the clip ------------------------------------------------------------------------------------

bool inv_clip_encode(InvAudio *a, const char *out, const InvClipOpts *o, InvClipInfo *info, char *err, size_t errlen)
{
    memset(info, 0, sizeof *info);
    info->rate = a->rate;
    info->channels = a->channels;
    info->frames = a->frames;
    info->loop_start = a->loop_start;
    info->loop_end = a->loop_end;
    bool ok = true;
    if (out && a->rate) {
        u32 want = (u32)(o->secs * (f32)a->rate), skip = (u32)(o->start * (f32)a->rate);
        if (a->frames > 0 && (s64)skip >= a->frames) skip = 0;   // a song shorter than the start: from the top
        s16 *pcm = malloc(sizeof(s16) * 2 * ((size_t)want + 4096));
        s16 tmp[2 * 4096];
        while (skip) {
            u32 k = skip < 4096 ? skip : 4096;
            u32 got = a->read(a->user, tmp, k);
            if (!got) break;
            skip -= got;
        }
        u32 have = 0;
        while (have < want) {
            u32 k = want - have < 4096 ? want - have : 4096;
            u32 got = a->read(a->user, pcm + 2 * have, k);
            if (!got) break;
            have += got;
        }
        if (have < a->rate / 4) {
            snprintf(err, errlen, "decoded %u frames only", have);
            ok = false;
        } else {
            // $SMINV_WAV (sminv --wav): the stretch as decoded, untouched (no loudness gain, no fade), a 16-bit WAV at the source's rate
            const bool wav = getenv("SMINV_WAV") != NULL;
            f32 peak = 0;
            f32 l = wav ? 0.0F : au_clip_loudness(pcm, have, 2, a->rate, &peak);
            f32 g = wav ? 1.0F : au_clip_norm_gain(l, peak, AU_CLIP_TARGET_DB, AU_CLIP_PEAK_CEILING);
            if (!wav) au_clip_apply_gain(pcm, (size_t)have * 2, g);
            info->gain_db = g > 0 ? 20.0F * log10f(g) : -100.0F;
            u32 fade = wav ? 0 : a->rate * 2 < have / 2 ? a->rate * 2 : have / 2;   // the last 2 s (or half a short clip)
            for (u32 i = 0; i < fade; i++) {
                f32 k = (f32)(fade - i) / (f32)fade;
                u32 at = have - fade + i;
                pcm[2 * at] = (s16)lrintf((f32)pcm[2 * at] * k);
                pcm[2 * at + 1] = (s16)lrintf((f32)pcm[2 * at + 1] * k);
            }
            char q[2048], cmd[4096];
            shell_quote(q, sizeof q, out);
            if (wav)
                snprintf(cmd, sizeof cmd, "ffmpeg -v error -y -f s16le -ar %u -ac 2 -i - -ac %u -c:a pcm_s16le -f wav %s 2>/dev/null", a->rate,
                         a->channels == 1 ? 1u : 2u, q);
            else
                snprintf(cmd, sizeof cmd,
                         "ffmpeg -v error -y -f s16le -ar %u -ac 2 -i - -ac %u -c:a libopus -b:a %dk -ar 48000 "
                         "-application audio %s 2>/dev/null",
                         a->rate, a->channels == 1 ? 1u : 2u, o->kbps, q);
            FILE *p = popen(cmd, "w");
            if (!p) {
                snprintf(err, errlen, "ffmpeg didn't start");
                ok = false;
            } else {
                fwrite(pcm, 4, have, p);
                int st = pclose(p);
                if (st != 0) {
                    snprintf(err, errlen, "ffmpeg failed (%d)", st);
                    ok = false;
                } else info->clipped = true;
            }
        }
        free(pcm);
    }
    if (a->close) a->close(a->user);
    memset(a, 0, sizeof *a);
    return ok;
}

void inv_clip_print(const char *in, const char *out, bool ok, const InvClipInfo *info, const char *err)
{
    printf("{\"in\":");
    inv_json_str(stdout, in);
    printf(",\"ok\":%s", ok ? "true" : "false");
    if (info && info->rate) {
        printf(",\"rate\":%u,\"channels\":%u,\"frames\":%lld,\"loop_start\":%lld,\"loop_end\":%lld,\"seconds\":%.3f,\"gain_db\":%.2f",
               info->rate, info->channels, (long long)info->frames, (long long)info->loop_start, (long long)info->loop_end,
               info->frames > 0 ? (double)info->frames / info->rate : -1.0, (double)info->gain_db);
        printf(",\"clip\":");
        if (info->clipped && out) inv_json_str(stdout, out);
        else printf("null");
    }
    if (err && err[0]) {
        printf(",\"err\":");
        inv_json_str(stdout, err);
    }
    printf("}\n");
    fflush(stdout);
}

static bool clip_one(const InvFormat *fmt, const char *in, const char *out, const InvClipOpts *o)
{
    char err[512] = "";
    InvAudio a;
    InvClipInfo info;
    memset(&info, 0, sizeof info);
    bool ok;
    u8 *b = NULL;
    if (fmt == &kFfmpeg) ok = inv_ffmpeg_open(in, &a, err, sizeof err);
    else {
        size_t n = 0;
        b = inv_read_file(in, &n);
        if (!b) {
            snprintf(err, sizeof err, "can't read");
            ok = false;
        } else ok = fmt->open(b, n, &a, err, sizeof err);
    }
    if (ok) ok = inv_clip_encode(&a, out && strcmp(out, "-") ? out : NULL, o, &info, err, sizeof err);
    free(b);
    inv_clip_print(in, out, ok, &info, err);
    return ok;
}

// --- the engine's stage lists --------------------------------------------------------------------

static int cmd_stages(const char *games)
{
    static Manifest m;
    char err[512];
    if (manifest_load(&m, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) fprintf(stderr, "sminv: manifest: %s\n", err);
    u32 want = games ? gamedata_parse_games(games) : GAMEDATA_ALL_GAMES;
    u32 have = gamedata_open(NULL, want);
    SessionContent *part = malloc(sizeof *part);
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        if (!(want >> g & 1)) continue;
        if (!(have >> g & 1)) {
            printf("%s\t-\t-\t-\tnot-open\n", kManifestGameKeys[g]);
            continue;
        }
        session_content_part_load(part, &m, g);
        for (s32 i = 0; i < part->nstages; i++) {
            const SessionStage *st = &part->stages[i];
            const char *name = NULL;
            char num[16];
            switch (st->game) {
            case MGAME_MELEE: name = match_melee_stage(st->gkind); break;
            case MGAME_BRAWL: name = match_brawl_stage(st->gkind); break;
            case MGAME_SM4SH: name = match_sm4sh_stage(st->gkind); break;
            case MGAME_ULTIMATE: name = match_ult_stage(st->gkind); break;
            default: snprintf(num, sizeof num, "%d", (int)st->gkind); name = num; break;
            }
            printf("%s\t%d\t%s\t%s\t%s\n", kManifestGameKeys[st->game], (int)st->gkind, name ? name : "?", st->label,
                   st->ok ? "ok" : "no");
        }
        // a game whose part is empty (no usable fighter or default stage) lists nothing: say so
        if (!part->nstages) printf("%s\t-\t-\t-\tleft-out\n", kManifestGameKeys[g]);
    }
    free(part);
    fflush(stdout);
    gamedata_close();
    return 0;
}

int main(int argc, char **argv)
{
    signal(SIGPIPE, SIG_IGN);
    InvClipOpts o = { 30.0F, 0.0F, 40 };
    int i = 1;
    for (; i < argc && argv[i][0] == '-' && argv[i][1] == '-'; i++) {
        if (!strcmp(argv[i], "--secs") && i + 1 < argc) o.secs = (f32)atof(argv[++i]);
        else if (!strcmp(argv[i], "--start") && i + 1 < argc) o.start = (f32)atof(argv[++i]);
        else if (!strcmp(argv[i], "--kbps") && i + 1 < argc) o.kbps = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--wav")) setenv("SMINV_WAV", "1", 1);   // the clip as decoded, a WAV (no normalising, no fade)
        else return usage();
    }
    if (i >= argc) return usage();
    const char *cmd = argv[i];
    if (!strcmp(cmd, "stages")) return cmd_stages(i + 1 < argc ? argv[i + 1] : NULL);
    if (!strcmp(cmd, "clip") || !strcmp(cmd, "clip-many")) {
        if (i + 1 >= argc) return usage();
        const InvFormat *fmt = inv_format(argv[i + 1]);
        if (!fmt) {
            fprintf(stderr, "sminv: unknown format %s\n", argv[i + 1]);
            return 1;
        }
        if (!strcmp(cmd, "clip")) {
            if (i + 3 >= argc) return usage();
            return clip_one(fmt, argv[i + 2], argv[i + 3], &o) ? 0 : 1;
        }
        char line[4096];
        while (fgets(line, sizeof line, stdin)) {
            line[strcspn(line, "\r\n")] = 0;
            char *tab = strchr(line, '\t');
            if (!line[0]) continue;
            if (tab) *tab = 0;
            clip_one(fmt, line, tab ? tab + 1 : "-", &o);
        }
        return 0;
    }
    // a family's own clip commands read the options from the environment (SMINV_SECS, _START, _KBPS)
    char v[32];
    snprintf(v, sizeof v, "%g", (double)o.secs);
    setenv("SMINV_SECS", v, 1);
    snprintf(v, sizeof v, "%g", (double)o.start);
    setenv("SMINV_START", v, 1);
    snprintf(v, sizeof v, "%d", o.kbps);
    setenv("SMINV_KBPS", v, 1);
    if (!strcmp(cmd, "ssb64")) return inv_main_ssb64(argc - i, argv + i);
    if (!strcmp(cmd, "melee")) return inv_main_melee(argc - i, argv + i);
    if (!strcmp(cmd, "brawl")) return inv_main_brawl(argc - i, argv + i);
    if (!strcmp(cmd, "sm4sh")) return inv_main_sm4sh(argc - i, argv + i);
    if (!strcmp(cmd, "ult")) return inv_main_ult(argc - i, argv + i);
    return usage();
}
