// frontend_ultprep — Ultimate's preparation (ultprep.h) takes its label lists from the app's data/ folder and never the network:
//   1. into an empty labels folder: the bundled lists are copied; a list the app doesn't carry (Hashes, until it is bundled) stops
//      the preparation with an error that names data/ultimate_labels/<file>.
//   2. with $ULT_ARC (the player's own data.arc) and ultx ($ULTX, else the source tree's cargo build): the whole preparation into a
//      scratch folder with every proxy variable pointed at a closed port, Hashes seeded from the bundle or from an earlier import's
//      copy ($ULT_HASHES, else <cache>/ultimate/labels/Hashes; as a machine that imported before has it). const_value_table.csv is
//      made from the game (ultx consts) and the move scripts are extracted; a second check finds nothing left to do.
// The scratch folder is $ULTPREP_TEST_DIR, else $TMPDIR; it is removed at the end.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "sm_cache.h"
#include "sm_path.h"
#include "ult_fs.h"
#include "ultprep.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

static long fsize(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 ? (long)st.st_size : -1;
}

static bool copy(const char *from, const char *to)
{
    FILE *a = fopen(from, "rb"), *b = a ? fopen(to, "wb") : NULL;
    char buf[65536];
    size_t k;
    bool ok = a && b;
    while (ok && (k = fread(buf, 1, sizeof buf, a)) > 0) ok = fwrite(buf, 1, k, b) == k;
    if (a) fclose(a);
    if (b) ok &= fclose(b) == 0;
    return ok;
}

static void rm_rf(const char *dir)
{
    char cmd[1400];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", dir);
    if (system(cmd) != 0) printf("note: could not remove %s\n", dir);
}

// (its usage, printed when run without arguments, lists the subcommand)
static bool ultx_has_consts(const char *ultx)
{
    char cmd[1200], line[512];
    snprintf(cmd, sizeof cmd, "'%s' 2>&1", ultx);
    FILE *pp = popen(cmd, "r");
    bool has = false;
    while (pp && fgets(line, sizeof line, pp)) has |= strstr(line, "ultx consts") != NULL;
    if (pp) pclose(pp);
    return has;
}

static void progress(void *user, f32 p, const char *step)
{
    (void)user;
    printf("  %.2f %s\n", (double)p, step);
}

int main(void)
{
    const char *base = getenv("ULTPREP_TEST_DIR");
    if (!base || !*base) base = getenv("TMPDIR");
    if (!base || !*base) base = "/tmp";
    char root[1024], labels[1100], acmd[1100], p[1300], q[1300], err[600];
    snprintf(root, sizeof root, "%s/frontend_ultprep.%d", base, (int)getpid());
    snprintf(labels, sizeof labels, "%s/labels", root);
    snprintf(acmd, sizeof acmd, "%s/acmd", root);
    sm_cache_mkdirs(labels);
    setenv("ULT_LABELS_DIR", labels, 1);
    setenv("ULT_ACMD_DIR", acmd, 1);
    // (nothing here may reach the network: a proxy on a closed port makes any HTTP client that tried fail)
    const char *proxies[] = { "HTTPS_PROXY", "HTTP_PROXY", "ALL_PROXY", "https_proxy", "http_proxy", "all_proxy" };
    for (size_t i = 0; i < sizeof proxies / sizeof proxies[0]; i++) setenv(proxies[i], "http://127.0.0.1:9", 1);

    snprintf(p, sizeof p, "%s/ultimate_labels/Hashes", sm_data_dir());
    bool hashes_bundled = fsize(p) > 0;

    // 1. the copy, and the missing list's error (an archive that isn't there: the preparation stops before it reads one)
    err[0] = 0;
    int rc = ultprep_run("/nonexistent/data.arc", progress, NULL, err, sizeof err);
    printf("1: rc %d: %s\n", rc, err);
    CHECK(rc != 0, "the preparation succeeded without an archive");
    const char *bundled[][2] = { { "ParamLabels.csv", "ParamLabels.csv" }, { "lua_const.rs", "ultimate_labels/lua_const.rs" } };
    for (size_t i = 0; i < 2; i++) {
        snprintf(p, sizeof p, "%s/%s", labels, bundled[i][0]);
        snprintf(q, sizeof q, "%s/%s", sm_data_dir(), bundled[i][1]);
        CHECK(fsize(q) > 0, "the app doesn't carry data/%s", bundled[i][1]);
        CHECK(fsize(p) == fsize(q), "%s not copied from data/ (%ld vs %ld bytes)", bundled[i][0], fsize(p), fsize(q));
    }
    if (!hashes_bundled)
        CHECK(strstr(err, "missing data/ultimate_labels/Hashes") != NULL, "the error doesn't name the missing list: %s", err);
    CHECK(ultprep_needed("/nonexistent/data.arc"), "nothing needed after a failed preparation");

    // 2. the whole preparation from the bundled lists, offline
    const char *arc = getenv("ULT_ARC");
    char ultx[1024];
    ult_ultx_path(ultx, sizeof ultx);
    const char *hs = getenv("ULT_HASHES");
    char hcache[1100] = "";
    if (!hashes_bundled && (!hs || !*hs)) {
        snprintf(hcache, sizeof hcache, "%s/Hashes", sm_cache_default_dir(0, "ultimate/labels"));
        hs = hcache;
    }
    if (!arc || !*arc || fsize(arc) <= 0) {
        printf("2: SKIP (no $ULT_ARC)\n");
    } else if (fsize(ultx) <= 0) {
        printf("2: SKIP (no ultx at %s)\n", ultx);
    } else if (!ultx_has_consts(ultx)) {
        CHECK(false, "the ultx at %s predates `ultx consts`: rebuild it (cargo build --release in tools/import/ultimate)", ultx);
    } else if (!hashes_bundled && fsize(hs) <= 0) {
        printf("2: SKIP (Hashes is not bundled and there is no earlier copy at %s)\n", hs);
    } else {
        if (!hashes_bundled) {
            snprintf(p, sizeof p, "%s/Hashes", labels);
            CHECK(copy(hs, p), "cannot seed Hashes from %s", hs);
        }
        err[0] = 0;
        rc = ultprep_run(arc, progress, NULL, err, sizeof err);
        printf("2: rc %d %s\n", rc, err);
        CHECK(rc == 0, "the preparation failed: %s", err);
        snprintf(p, sizeof p, "%s/const_value_table.csv", labels);
        FILE *f = fopen(p, "r");
        CHECK(f != NULL, "no %s", p);
        int n = 0, named = 0, bad = 0;
        char line[256], first[256] = "";
        while (f && fgets(line, sizeof line, f)) {
            if (!n) snprintf(first, sizeof first, "%s", line);
            n++;
            char *c = strchr(line, ',');
            bad += !(line[0] == '0' && line[1] == 'x' && c == line + 18);
            named += c && c[1] && c[1] != '\n';
        }
        if (f) fclose(f);
        printf("2: const_value_table.csv: %d entries, %d named; first %s", n, named, first);
        CHECK(n == 19469, "%d entries (13.0.2 has 19469)", n);
        CHECK(named >= 19300, "only %d named", named);
        CHECK(bad == 0, "%d malformed lines", bad);
        CHECK(!strcmp(first, "0x60fefa703bdc5050,LUA_SCRIPT_LINE_MAX\n"), "entry 0 is %s", first);
        snprintf(p, sizeof p, "%s/common.acmd", acmd);
        CHECK(fsize(p) > 0, "no %s", p);
        snprintf(p, sizeof p, "%s/fox.acmd", acmd);
        CHECK(fsize(p) > 0, "no %s", p);
        CHECK(!ultprep_needed(arc), "the preparation is still needed after it ran");
        err[0] = 0;
        CHECK(ultprep_run(arc, NULL, NULL, err, sizeof err) == 0, "a second run failed: %s", err);
    }
    rm_rf(root);
    if (s_fail) {
        printf("frontend_ultprep: %d failure(s)\n", s_fail);
        return 1;
    }
    printf("frontend_ultprep: ok\n");
    return 0;
}
