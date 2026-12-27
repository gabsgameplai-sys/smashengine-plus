// ultprep.c — see ultprep.h.
#include "ultprep.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "sm_cache.h"
#include "sm_importreport.h"
#include "sm_path.h"
#include "ult_fs.h"

#ifdef _WIN32
#define popen _popen
#define pclose _pclose
#define PQ "\""   // cmd.exe: the whole command line in one more pair of quotes
#else
#include <unistd.h>
#define PQ ""
#endif

// The label lists (names only, never game data; ultprep.h): copied from the app's data/ folder into the labels directory.
// The constant table's names (const_value_table.csv) are made from the game's own module and lua_const.rs (step 1b).
static const struct { const char *name, *bundled, *what; } kLists[] = {
    { "ParamLabels.csv", "ParamLabels.csv", "the param label list" },
    { "lua_const.rs", "ultimate_labels/lua_const.rs", "the lua constant list" },
    { "Hashes", "ultimate_labels/Hashes", "the archive's file-name list" },
};
#define CONSTS_FILE "const_value_table.csv"
#define CONSTS_STAMP ".const_value_table.source"

static bool is_file(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0;
}

const char *ultprep_labels_dir(void)
{
    const char *e = getenv("ULT_LABELS_DIR");
    return e && *e ? e : sm_cache_default_dir(5, "ultimate/labels");
}

const char *ultprep_acmd_dir(void)
{
    const char *e = getenv("ULT_ACMD_DIR");
    return e && *e ? e : sm_cache_default_dir(6, "ultimate/acmd");
}

static void stamp_text(const char *arc, char *out, size_t n)
{
    u64 fp = sm_cache_fingerprint_file(arc);
    if (!fp) fp = sm_cache_fingerprint_content(arc);
    snprintf(out, n, "arc 0x%016llx\nextractor %d\n", (unsigned long long)fp, ULTPREP_ACMD_VERSION);
}

static long file_size(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && S_ISREG(st.st_mode) ? (long)st.st_size : -1;
}

// A list is in place when the labels directory has it as the app bundles it (same size: an app update that brings a newer
// list replaces the old copy). A list the app doesn't carry is in place when the directory has it (a developer's own copy).
static bool list_ready(size_t i)
{
    char have[1200], src[1200];
    snprintf(have, sizeof have, "%s/%s", ultprep_labels_dir(), kLists[i].name);
    snprintf(src, sizeof src, "%s/%s", sm_data_dir(), kLists[i].bundled);
    long h = file_size(have), b = file_size(src);
    return h > 0 && (b <= 0 || h == b);
}

// const_value_table.csv was made by `ultx consts` from this archive (its stamp).
static bool consts_ready(const char *arc)
{
    char p[1200], want[128], have[128] = "";
    snprintf(p, sizeof p, "%s/" CONSTS_FILE, ultprep_labels_dir());
    if (!is_file(p)) return false;
    snprintf(p, sizeof p, "%s/" CONSTS_STAMP, ultprep_labels_dir());
    stamp_text(arc, want, sizeof want);
    FILE *f = fopen(p, "rb");
    if (!f) return false;
    size_t k = fread(have, 1, sizeof have - 1, f);
    have[k] = 0;
    fclose(f);
    return !strcmp(have, want);
}

static bool labels_ready(const char *arc)
{
    for (size_t i = 0; i < sizeof kLists / sizeof kLists[0]; i++)
        if (!list_ready(i)) return false;
    return consts_ready(arc);
}

static s32 count_acmd(const char *dir)
{
    DIR *d = opendir(dir);
    if (!d) return 0;
    s32 n = 0;
    for (struct dirent *e; (e = readdir(d));) {
        size_t k = strlen(e->d_name);
        n += e->d_name[0] != '.' && k > 5 && !strcmp(e->d_name + k - 5, ".acmd");
    }
    closedir(d);
    return n;
}

// The ACMD directory holds this archive's extraction (its stamp), or an unstamped complete one from the
// Python extractor, which is adopted (stamped) when `adopt`.
static bool acmd_ready(const char *arc, bool adopt)
{
    char p[1200], want[128], have[128] = "";
    snprintf(p, sizeof p, "%s/.source", ultprep_acmd_dir());
    stamp_text(arc, want, sizeof want);
    FILE *f = fopen(p, "rb");
    if (f) {
        size_t k = fread(have, 1, sizeof have - 1, f);
        have[k] = 0;
        fclose(f);
        return !strcmp(have, want);
    }
    char c[1200];
    snprintf(c, sizeof c, "%s/common.acmd", ultprep_acmd_dir());
    if (!is_file(c) || count_acmd(ultprep_acmd_dir()) < 90) return false;
    if (adopt && (f = fopen(p, "wb"))) {
        fputs(want, f);
        fclose(f);
    }
    return true;
}

bool ultprep_needed(const char *arc) { return !labels_ready(arc) || !acmd_ready(arc, false); }

static bool copy_file(const char *from, const char *to)
{
    FILE *a = fopen(from, "rb");
    if (!a) return false;
    char tmp[1300];
    snprintf(tmp, sizeof tmp, "%s.part", to);
    FILE *b = fopen(tmp, "wb");
    if (!b) {
        fclose(a);
        return false;
    }
    char buf[65536];
    size_t k;
    bool ok = true;
    while ((k = fread(buf, 1, sizeof buf, a)) > 0) ok &= fwrite(buf, 1, k, b) == k;
    fclose(a);
    ok &= fclose(b) == 0;
    if (ok) {
        remove(to);
        ok = rename(tmp, to) == 0;
    }
    if (!ok) remove(tmp);
    return ok;
}

int ultprep_run(const char *arc, UltPrepProgress fn, void *user, char *err, size_t errlen)
{
    const char *ld = ultprep_labels_dir(), *ad = ultprep_acmd_dir();
    char p[1200], step[300];
    sm_cache_mkdirs(ld);
    // 1. the label lists, from the app's data/ folder (nothing is downloaded)
    for (size_t i = 0; i < sizeof kLists / sizeof kLists[0]; i++) {
        if (list_ready(i)) continue;
        char src[1200];
        snprintf(src, sizeof src, "%s/%s", sm_data_dir(), kLists[i].bundled);
        snprintf(p, sizeof p, "%s/%s", ld, kLists[i].name);
        snprintf(step, sizeof step, "copying the bundled label list %s", kLists[i].name);
        if (fn) fn(user, 0.01F + 0.01F * (f32)i, step);
        bool there = is_file(src), got = there && copy_file(src, p);
        snprintf(step, sizeof step, "%s (%s) copied from data/%s", kLists[i].what, kLists[i].name, kLists[i].bundled);
        importreport_check(got, step, "copied", "%s", got ? "copied" : there ? "the copy failed" : "the app doesn't carry it");
        if (!got) {
            if (there)
                snprintf(err, errlen, "cannot copy %s into %s", src, ld);
            else
                snprintf(err, errlen, "your copy of the app is missing data/%s (%s, names only), which preparing Ultimate needs", kLists[i].bundled,
                         kLists[i].what);
            return -1;
        }
    }
    char ultx[1024], cmd[4096];
    ult_ultx_path(ultx, sizeof ultx);
    if (!importreport_check(is_file(ultx), "the archive tool (ultx) is there", "a file", "%s", is_file(ultx) ? "found" : "not found")) {
        snprintf(err, errlen, "ultx not found at %s (build tools/import/ultimate with cargo, or set ULTX)", ultx);
        return -1;
    }
    // 1b. the constant table's names: the keys from the game's lua2cpp_common.nro, named from lua_const.rs (ultx consts)
    if (!consts_ready(arc)) {
        if (fn) fn(user, 0.05F, "naming the game's lua constants");
        snprintf(p, sizeof p, "%s/" CONSTS_STAMP, ld);
        remove(p);
        snprintf(cmd, sizeof cmd, PQ "\"%s\" consts \"%s\" \"%s/lua_const.rs\" \"%s/" CONSTS_FILE "\"" PQ, ultx, arc, ld, ld);
        FILE *pp = popen(cmd, "r");
        char line[256];
        int n = -1, named = -1;
        while (pp && fgets(line, sizeof line, pp)) sscanf(line, "consts %d %d", &n, &named);
        int rc = pp ? pclose(pp) : -1;
        importreport_note("ultx consts: exit %d, %d constants, %d named", rc, n, named);
        if (!importreport_check(rc == 0 && n > 0, "ultx consts names the game's constant table", "exit 0, constants named", "exit %d, %d of %d named",
                                rc, named, n)) {
            snprintf(err, errlen, "naming the game's lua constants failed (ultx consts exit %d)", rc);
            return -1;
        }
        char stamp[128];
        stamp_text(arc, stamp, sizeof stamp);
        FILE *f = fopen(p, "wb");
        if (f) {
            fputs(stamp, f);
            fclose(f);
        }
    }
    // 2. move scripts
    if (acmd_ready(arc, true)) {
        if (fn) fn(user, 1.0F, "move scripts ready");
        return 0;
    }
    sm_cache_mkdirs(ad);
    snprintf(cmd, sizeof cmd, PQ "\"%s\" acmd \"%s\" \"%s\" \"%s\"" PQ, ultx, arc, ld, ad);
    if (fn) fn(user, 0.1F, "extracting the move scripts from the game's code modules");
    FILE *pp = popen(cmd, "r");
    if (!pp) {
        snprintf(err, errlen, "cannot run %s", ultx);
        return -1;
    }
    char line[512];
    int done = -1;
    while (fgets(line, sizeof line, pp)) {
        int k, n;
        char name[64];
        if (sscanf(line, "acmd %d %d %63s", &k, &n, name) == 3 && n > 0) {
            snprintf(step, sizeof step, "extracting move scripts %d/%d: %s", k, n, name);
            if (fn) fn(user, 0.1F + 0.9F * (f32)k / (f32)n, step);
        } else if (sscanf(line, "done %d", &k) == 1) {
            done = k;
        }
    }
    int rc = pclose(pp);
    importreport_note("ultx acmd: exit %d, %d modules done", rc, done);
    if (!importreport_check(rc == 0 && done > 0, "ultx acmd extracts the move scripts", "exit 0, modules done", "exit %d, %d done", rc, done)) {
        snprintf(err, errlen, "extracting the move scripts failed (ultx acmd exit %d)", rc);
        return -1;
    }
    char stamp[128];
    stamp_text(arc, stamp, sizeof stamp);
    snprintf(p, sizeof p, "%s/.source", ad);
    FILE *f = fopen(p, "wb");
    if (f) {
        fputs(stamp, f);
        fclose(f);
    }
    if (fn) fn(user, 1.0F, "move scripts ready");
    return 0;
}
