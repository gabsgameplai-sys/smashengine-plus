// frontend_report — the playtest's diagnostics (applog.h, desyncdump.h, report.h): what a playtester's SAVE A
// REPORT carries, and that it carries nothing of theirs.
//
//   frontend_report [--rom smash_64.z64] [--keep]   (--keep: F's dumps and recordings stay in the temp folder)
//
// Checks:
//   A. scrubbing: the home folder, a game image (and its folder) under it, a Windows profile path with the
//      other separator and case, a key's value, a 32-digit hex run; longest needle first; text without a
//      needle unchanged. A log file written through applog_open / applog_write holds the scrubbed lines only.
//   B. rotation: 25 logs, the newest 20 kept (by their timestamped names), other files in the folder untouched;
//      applog_list newest first.
//   C. desync dumps: the parts cover every byte of fsession_state_size() exactly once; two dumps of the same
//      states diff equal; a divergence injected in one state (entity 1's kinetics, and separately the menus)
//      is named as that part at that tick; dumps of other builds aren't compared.
//   D. the report: the plan takes the newest logs, recordings and dumps (and the dumps' .txt); the zip holds
//      report.txt and every planned file with its bytes (read back with engine/patch's zip reader).
//   E. the mismatch message names who is older.
//   F. (with the SSB64 ROM) two netplay peers in process (NP_LOOP), one with an injected divergence
//      (NetplayConfig.mutate_from): both latch the desync and write their dumps, and the diff of the two names
//      the first differing part.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "applog.h"
#include "bot.h"
#include "desyncdump.h"
#include "netplay.h"
#include "report.h"
#include "sm_cache.h"
#include "sm_imagepath.h"
#include "ssb64_rom.h"
#if __has_include("pt_zip.h")
#include "pt_zip.h"
#define HAVE_PT_ZIP 1
#endif

static int s_fail;

static void check(bool ok, const char *what)
{
    printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) s_fail++;
}

static char s_tmp[512];
static bool s_keep;

static void write_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fputs(text, f);
    fclose(f);
}

static char *read_text(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = calloc(1, (size_t)n + 1);
    if (fread(b, 1, (size_t)n, f) != (size_t)n) b[0] = 0;
    fclose(f);
    return b;
}

static void scrubbed(const char *in, const char *want)
{
    char out[512], what[700];
    applog_scrub(in, strlen(in), out, sizeof out);
    snprintf(what, sizeof what, "\"%s\" -> \"%s\"", in, out);
    check(!strcmp(out, want), what);
}

static void run_a(void)
{
    printf("A: scrubbing\n");
    applog_scrub_clear();
    applog_scrub_add("/Users/alice", "<home>");
    applog_scrub_image("melee", "/Users/alice/roms/GALE01.iso");
    applog_scrub_add("C:\\Users\\Alice", "<home>");
    applog_scrub_add("0123456789abcdef0123456789abcdef", "<key>");
    scrubbed("opened /Users/alice/roms/GALE01.iso (NTSC 1.02)", "opened <rom:melee> (NTSC 1.02)");
    scrubbed("cache /Users/alice/Library/x and /Users/alice/roms/other.iso", "cache <home>/Library/x and <romdir:melee>/other.iso");
    scrubbed("win c:/users/alice/AppData/Local/smashengine", "win <home>/AppData/Local/smashengine");
    scrubbed("key 0123456789ABCDEF0123456789ABCDEF done", "key <key> done");
    scrubbed("aes 00112233445566778899aabbccddeeff00 end", "aes <hex> end");
    scrubbed("tick 1234 sum 0123456789abcdef ok", "tick 1234 sum 0123456789abcdef ok");
    scrubbed("nothing to see /Users/bob", "nothing to see /Users/bob");

    char dir[600];
    snprintf(dir, sizeof dir, "%s/logs_a", s_tmp);
    char *argv[] = { "/Users/alice/smashengine/build-fe/smashengine", "--iso", "/Users/alice/other/melee.iso", "--host" };
    const char *path = applog_open(dir, 4, argv);
    check(path != NULL, "applog_open makes the folder and the file");
    if (!path) return;
    applog_scrub_add("/Users/alice", "<home>");   // (applog_open registers this machine's own home)
    applog_printf("loaded /Users/alice/roms/GALE01.iso in 12 ms\n");
    applog_write("partial ", 8);
    applog_write("/Users/alice/x line\n", 20);
    applog_room("ABCD");
    applog_printf("after the rename\n");
    applog_close();
    char want[700];
    snprintf(want, sizeof want, "%s/" APPLOG_PREFIX, dir);
    const char *p2 = applog_path();
    check(strstr(p2, "_ABCD.log") != NULL && !strncmp(p2, want, strlen(want)), "the room's code is in the file's name");
    char *t = read_text(p2);
    check(t && strstr(t, "build    netplay 0x") && strstr(t, "os       "), "the header names the build and the OS");
    check(t && strstr(t, "command  smashengine --iso <rom:melee> --host"), "the command line keeps the program's name, the image scrubbed");
    check(t && strstr(t, "loaded <rom:melee> in 12 ms") && strstr(t, "partial <home>/x line") && strstr(t, "after the rename"),
          "the lines are written scrubbed, a partial line joined to its end");
    check(t && !strstr(t, "alice"), "nothing in the file names the user");
    free(t);
    applog_rotate(dir, "", "", 0);
}

static void run_b(void)
{
    printf("B: rotation\n");
    char dir[600], p[700];
    snprintf(dir, sizeof dir, "%s/logs_b", s_tmp);
    sm_cache_mkdirs(dir);
    for (int i = 0; i < 25; i++) {
        snprintf(p, sizeof p, "%s/" APPLOG_PREFIX "2026-10-%02d_12-00-00.log", dir, i + 1);
        write_file(p, "x\n");
    }
    snprintf(p, sizeof p, "%s/settings.ini", dir);
    write_file(p, "keep\n");
    snprintf(p, sizeof p, "%s/" APPLOG_PREFIX "2026-09-01_00-00-00.txt", dir);
    write_file(p, "keep\n");
    s32 gone = applog_rotate(dir, APPLOG_PREFIX, ".log", APPLOG_KEEP);
    check(gone == 5, "25 logs: the 5 oldest deleted");
    static char l[30][APPLOG_PATH_MAX];
    s32 n = applog_list(dir, APPLOG_PREFIX, ".log", l, 30);
    check(n == 20 && strstr(l[0], "2026-10-25") && strstr(l[19], "2026-10-06"), "the newest 20 are left, newest first");
    snprintf(p, sizeof p, "%s/settings.ini", dir);
    FILE *f = fopen(p, "r");
    check(f != NULL, "other files are untouched");
    if (f) fclose(f);
    check(applog_list(dir, APPLOG_PREFIX, ".txt", l, 30) == 1, "a file with the prefix and another extension too");
    applog_rotate(dir, "", "", 0);
}

static void run_c(void)
{
    printf("C: desync dumps\n");
    static DesyncPart parts[DESYNC_MAX_PARTS];
    s32 np = desync_parts(parts, DESYNC_MAX_PARTS);
    size_t sz = fsession_state_size();
    u32 at = 0;
    bool tiled = np > 0 && np < DESYNC_MAX_PARTS;
    for (s32 i = 0; i < np && tiled; i++) {
        tiled = parts[i].off == at && parts[i].size > 0;
        at += parts[i].size;
    }
    char what[200];
    snprintf(what, sizeof what, "%d parts tile the %zu-byte state exactly", (int)np, sz);
    check(tiled && at == sz, what);

    u8 *a[3], *b[3];
    u64 ticks[3] = { 100, 101, 102 }, sums[3] = { 1, 2, 3 }, sumsb[3] = { 1, 2, 4 };
    for (s32 i = 0; i < 3; i++) {
        a[i] = calloc(1, sz);
        b[i] = calloc(1, sz);
        World *w = (World *)(a[i] + sizeof(FsState));
        w->tick = (u32)ticks[i];
        w->nentities = 2;
        w->entities[1].kind = SM_KIND_FIGHTER;
        w->entities[1].posture.pos.x = 10.0F + (f32)i;
        memcpy(b[i], a[i], sz);
    }
    // the injected divergence: from tick 102 entity 1's velocity
    World *wb = (World *)(b[2] + sizeof(FsState));
    wb->entities[1].kin.ch[0].x = 0.5F;
    DesyncInfo ia = { NETPLAY_BUILD_ID, 102, 3, 4, 1, 0, "WXYZ" }, ib = { NETPLAY_BUILD_ID, 101, 4, 3, 0, 1, "WXYZ" };
    char pa[700], pb[700], err[200];
    snprintf(pa, sizeof pa, "%s/" DESYNC_PREFIX "a.smds", s_tmp);
    snprintf(pb, sizeof pb, "%s/" DESYNC_PREFIX "b.smds", s_tmp);
    bool w1 = desync_dump_write(pa, &ia, 3, ticks, sums, (const u8 *const *)a, err, sizeof err);
    bool w2 = desync_dump_write(pb, &ib, 3, ticks, sumsb, (const u8 *const *)b, err, sizeof err);
    check(w1 && w2, "both dumps written");
    DesyncDump da, db;
    bool r1 = desync_dump_read(pa, &da, err, sizeof err), r2 = desync_dump_read(pb, &db, err, sizeof err);
    check(r1 && r2 && da.n == 3 && da.tick[2] == 102 && db.info.me == 1 && !strcmp(db.info.room, "WXYZ"), "and read back");
    char first[160];
    s32 same = desync_diff(&da, &da, NULL, first, sizeof first);
    check(same == 0, "a dump against itself: equal");
    s32 d = desync_diff(&da, &db, stdout, first, sizeof first);
    printf("    first: %s\n", first);
    check(d == 1 && strstr(first, "tick 102") && strstr(first, "world.entities[1].kin"), "the divergence is named: tick 102, world.entities[1].kin");
    // the menus instead, from tick 101
    desync_dump_free(&db);
    FsState *fb = (FsState *)b[1];
    memset(b[2], 0, sz);
    memcpy(b[2], a[2], sz);
    fb->menus.hover ^= 1;
    ((FsState *)b[2])->menus.hover ^= 1;
    desync_dump_write(pb, &ib, 3, ticks, sumsb, (const u8 *const *)b, err, sizeof err);
    desync_dump_read(pb, &db, err, sizeof err);
    d = desync_diff(&da, &db, NULL, first, sizeof first);
    check(d == 1 && strstr(first, "tick 101") && strstr(first, "fs.menus"), "the menus' divergence: tick 101, fs.menus");
    db.info.build_id ^= 1;
    check(desync_diff(&da, &db, NULL, first, sizeof first) == 2, "another build's dump isn't compared");
    char txt[700];
    snprintf(txt, sizeof txt, "%s/" DESYNC_PREFIX "a.txt", s_tmp);
    char *t = read_text(txt);
    check(t && strstr(t, "world.entities[1].kin") && strstr(t, "fs.menus") && !strstr(t, "world.entities[5]"),
          "the .txt lists each part's hash (empty entity slots left out)");
    free(t);
    desync_dump_free(&da);
    desync_dump_free(&db);
    for (s32 i = 0; i < 3; i++) free(a[i]), free(b[i]);
}

static void run_d(void)
{
    printf("D: the report\n");
    char dir[600], p[700];
    snprintf(dir, sizeof dir, "%s/logs_d", s_tmp);
    sm_cache_mkdirs(dir);
    for (int i = 0; i < 5; i++) {
        snprintf(p, sizeof p, "%s/" APPLOG_PREFIX "2026-10-0%d_10-00-00.log", dir, i + 1);
        char body[64];
        snprintf(body, sizeof body, "log %d\n", i + 1);
        write_file(p, body);
        snprintf(p, sizeof p, "%s/" RECORDING_PREFIX "2026-10-0%d_10-00-00_ABCD_s0.smrep", dir, i + 1);
        write_file(p, "SMREPLAY....");
    }
    snprintf(p, sizeof p, "%s/" DESYNC_PREFIX "2026-10-05_10-00-00_ABCD_s0.smds", dir);
    write_file(p, "SMDESYNC....");
    snprintf(p, sizeof p, "%s/" DESYNC_PREFIX "2026-10-05_10-00-00_ABCD_s0.txt", dir);
    write_file(p, "parts\n");
    ReportPlan plan;
    s32 n = report_plan(dir, &plan);
    check(n == REPORT_LOGS + REPORT_RECORDINGS + 2, "the plan: 3 logs, 2 recordings, the dump and its .txt");
    check(n > 0 && !strcmp(plan.item[0].name, "logs/" APPLOG_PREFIX "2026-10-05_10-00-00.log") &&
              !strcmp(plan.item[3].name, "recordings/" RECORDING_PREFIX "2026-10-05_10-00-00_ABCD_s0.smrep") &&
              !strcmp(plan.item[n - 1].name, "desync/" DESYNC_PREFIX "2026-10-05_10-00-00_ABCD_s0.txt"),
          "newest first, each in its folder");
    char zip[700], err[200];
    snprintf(zip, sizeof zip, "%s/report.zip", s_tmp);
    u64 zsize = 0;
    bool ok = report_zip(&plan, "smashengine report\nbuild 0x45\n", zip, &zsize, err, sizeof err);
    check(ok && zsize > 0, "the zip is written");
#ifdef HAVE_PT_ZIP
    PtZip *z = pt_zip_open(zip, err, sizeof err);
    check(z && pt_zip_count(z) == (u32)n + 1, "it holds report.txt and every planned file");
    bool all = z != NULL;
    for (s32 i = 0; z && i < n; i++) {
        const PtZipEntry *e = pt_zip_find(z, plan.item[i].name);
        u64 len = 0;
        u8 *b = e ? pt_zip_read_all(z, e, 1 << 20, &len, err, sizeof err) : NULL;
        char *want = read_text(plan.item[i].path);
        all = all && b && want && len == strlen(want) && !memcmp(b, want, len) && !strcmp(e->name, plan.item[i].name);
        free(b);
        free(want);
    }
    check(all, "with each file's bytes under its name");
    const PtZipEntry *e = z ? pt_zip_find(z, "report.txt") : NULL;
    u64 len = 0;
    u8 *rb = e ? pt_zip_read_all(z, e, 1 << 20, &len, err, sizeof err) : NULL;
    char *rt = rb ? calloc(1, (size_t)len + 1) : NULL;
    if (rt) memcpy(rt, rb, (size_t)len);
    check(rt && !strncmp(rt, "smashengine report", 18) && strstr(rt, "logs/" APPLOG_PREFIX "2026-10-04_10-00-00.log"),
          "report.txt: the text given, then the file list");
    free(rb);
    free(rt);
    if (z) pt_zip_close(z);
#else
    printf("  (no zip reader in this build: contents not read back)\n");
#endif
    remove(zip);
    applog_rotate(dir, "", "", 0);
}

static void run_e(void)
{
    printf("E: the build mismatch, plainly\n");
    char m[160];
    netplay_build_mismatch(NETPLAY_BUILD_ID + 1, true, m, sizeof m);
    check(strstr(m, "older than the host's") && strstr(m, "update"), m);
    netplay_build_mismatch(NETPLAY_BUILD_ID - 1, true, m, sizeof m);
    check(strstr(m, "newer than the host's") && strstr(m, "host needs to update"), m);
    netplay_build_mismatch(NETPLAY_BUILD_ID - 1, false, m, sizeof m);
    check(strstr(m, "older than yours"), m);
}

// --- F: two peers, one diverging ----------------------------------------------------------------------

typedef struct Mail { s32 len; u8 buf[NET_MAX_PACKET]; } Mail;
typedef struct Mach { Netplay *np; Mail *box; u32 n, cap; Bot bot; bool bot_on; } Mach;
static Mach s_m[2];
static Manifest s_manifest;
static SessionContent s_content, s_contents[2], s_part;
static const SessionContent *s_parts[MGAME_COUNT];
static AssetCache s_cache;

static void route(void *user, s32 dest, const u8 *buf, u32 len)
{
    (void)user;
    if (dest < 0 || dest > 1 || len > NET_MAX_PACKET) return;
    Mach *m = &s_m[dest];
    if (m->n == m->cap) m->box = realloc(m->box, sizeof *m->box * (m->cap = m->cap ? m->cap * 2 : 256));
    m->box[m->n].len = (s32)len;
    memcpy(m->box[m->n].buf, buf, len);
    m->n++;
}

static void run_f(const char *rom)
{
    printf("F: two peers, one diverging (NP_LOOP, SSB64)\n");
    char err[256];
    if (ssb64_rom_open(rom, err, sizeof err)) {
        printf("  SKIP: %s\n", err);
        return;
    }
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) printf("  (no manifest: %s)\n", err);
    if (session_content_load_ssb64(&s_content, &s_manifest, err, sizeof err)) {
        check(false, err);
        return;
    }
    asset_cache_init(&s_cache, true);
    session_content_part_load(&s_part, &s_manifest, MGAME_SSB64);
    s_parts[MGAME_SSB64] = &s_part;
    char dir[600];
    snprintf(dir, sizeof dir, "%s/logs_f", s_tmp);
    for (s32 i = 0; i < 2; i++) {
        NetplayConfig c;
        memset(&c, 0, sizeof c);
        c.mode = NP_LOOP;
        c.loop_send = route;
        c.loop_me = i;
        c.loop_streams = 2;
        c.loop_seed = 0xD35E7Cull;
        c.slots = 2;
        c.latency_ms = 30;
        c.manifest = &s_manifest;
        s_contents[i] = s_content;
        c.content = &s_contents[i];
        c.parts = s_parts;
        c.cache = &s_cache;
        c.desync_dir = dir;
        c.record_dir = dir;
        c.stats_every_ms = 10000;
        if (i == 1) c.mutate_from = 240;   // the injected divergence: stream 1's machine misreads lane 0's stick
        s_m[i].np = netplay_create(&c, err, sizeof err);
        if (!s_m[i].np) {
            check(false, err);
            return;
        }
    }
    u64 now = 1000;
    for (u32 f = 0; f < 3000; f++) {
        now += f % 3 == 0 ? 17 : 16;
        for (s32 i = 0; i < 2; i++) {
            Mach *m = &s_m[i];
            for (u32 k = 0; k < m->n; k++) netplay_deliver(m->np, m->box[k].buf, (u32)m->box[k].len);
            m->n = 0;
            PadFrame pad;
            memset(&pad, 0, sizeof pad);
            FSession *fs = netplay_fsession(m->np);
            if (fs && !m->bot_on) {
                bot_init(&m->bot, m->np->me);
                m->bot.rounds = 0;
                m->bot.match_ticks = 600;
                m->bot_on = true;
            }
            if (fs) pad = bot_pad(&m->bot, fs);   // (the bots move their cursors and play: lane 0's misread shows)
            netplay_frame(m->np, &pad, true, now);
        }
        if (s_m[0].np->desync_path[0] && s_m[1].np->desync_path[0]) break;
    }
    Netplay *a = s_m[0].np, *b = s_m[1].np;
    check(a->st.desynced && b->st.desynced, "both peers latch the desync");
    check(a->desync_path[0] && b->desync_path[0], "both write a dump");
    check(a->rec_path[0] && b->rec_path[0], "both recorded the session into the folder");
    DesyncDump da, db;
    if (desync_dump_read(a->desync_path, &da, err, sizeof err) && desync_dump_read(b->desync_path, &db, err, sizeof err)) {
        char first[160];
        s32 d = desync_diff(&da, &db, stdout, first, sizeof first);
        check(d == 1 && first[0], "the diff of the two names the first differing part");
        desync_dump_free(&da);
        desync_dump_free(&db);
    } else {
        check(false, err);
    }
    for (s32 i = 0; i < 2; i++) {
        netplay_destroy(s_m[i].np);
        free(s_m[i].box);
    }
    if (s_keep) printf("  kept in %s\n", dir);
    else applog_rotate(dir, "", "", 0);
    asset_cache_free(&s_cache);
}

int main(int argc, char **argv)
{
    const char *rom = SM_IMAGE_SSB64();
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--rom") && i + 1 < argc) rom = argv[++i];
        else if (!strcmp(argv[i], "--keep")) s_keep = true;
#ifdef _WIN32
    const char *base = getenv("TEMP") ? getenv("TEMP") : ".";
#else
    const char *base = "/tmp";
#endif
    snprintf(s_tmp, sizeof s_tmp, "%s/smashengine/frontend_report", base);
    if (!sm_cache_mkdirs(s_tmp)) {
        printf("FAIL: cannot make %s\n", s_tmp);
        return 1;
    }
    run_a();
    run_b();
    run_c();
    run_d();
    run_e();
    run_f(rom);
    if (!s_keep) applog_rotate(s_tmp, "", "", 0);
    printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
    return s_fail != 0;
}
