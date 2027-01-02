// ultimate_fs_misses — the extraction cache's miss file (ult_fs.c MISS_FILE; docs/PLAYTEST.md "Our app's load"): a file the
// archive lacks costs one ultx run, once for every process using the cache, and again only for another archive or another
// ultx. No game data: a stand-in archive (an empty file) and a stand-in ultx (a shell script that counts its runs and extracts
// nothing, or one file).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "ult_fs.h"

static int s_fail;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); s_fail++; } } while (0)

#ifndef _WIN32
static char s_dir[256], s_count[300];

static int runs(void)
{
    FILE *f = fopen(s_count, "r");
    if (!f) return 0;
    int n = 0;
    for (int c; (c = fgetc(f)) != EOF;) n += c == '\n';
    fclose(f);
    return n;
}

static void write_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    if (f) fputs(text, f), fclose(f);
}

// One read of `path` through a freshly opened UltFs (a new process's view), true when it was found.
static bool read_once(const char *arc, const char *cache, const char *path)
{
    char err[256];
    UltFs *fs = ult_fs_open(arc, cache, err, sizeof err);
    CHECK(fs != NULL);
    if (!fs) return false;
    u32 n = 0;
    u8 *b = ult_fs_read(fs, path, &n);
    free(b);
    ult_fs_close(fs);
    return b != NULL;
}
#endif

int main(void)
{
#ifdef _WIN32
    printf("SKIP ultimate_fs_misses (POSIX shell)\n");
    return 0;
#else
    snprintf(s_dir, sizeof s_dir, "%s/ult_fs_misses.XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    if (!mkdtemp(s_dir)) {
        printf("FAIL mkdtemp\n");
        return 1;
    }
    char arc[300], cache[300], ultx[300], script[1200];
    snprintf(arc, sizeof arc, "%s/data.arc", s_dir);
    snprintf(cache, sizeof cache, "%s/cache", s_dir);
    snprintf(ultx, sizeof ultx, "%s/ultx", s_dir);
    snprintf(s_count, sizeof s_count, "%s/runs", s_dir);
    write_file(arc, "");
    // extract-many ARC CACHE < list: one line per run; the archive "has" present/one.bin only; every request answered, as ultx does
    // (the UltFs keeps one running: ult_fs.c srv_fetch)
    snprintf(script, sizeof script,
             "#!/bin/sh\necho run >> '%s'\nwhile read p; do if [ \"$p\" = present/one.bin ]; then mkdir -p \"$3/present\"; "
             "echo x > \"$3/present/one.bin\"; echo \"ok $p 2\"; else echo \"missing $p\"; fi; done\n",
             s_count);
    write_file(ultx, script);
    chmod(ultx, 0755);
    setenv("ULTX", ultx, 1);

    // a missing file: one run, then none in later "processes"
    CHECK(!read_once(arc, cache, "stage/x/missing.nuanmb"));
    CHECK(runs() == 1);
    CHECK(!read_once(arc, cache, "stage/x/missing.nuanmb"));
    CHECK(!read_once(arc, cache, "stage/x/missing.nuanmb"));
    CHECK(runs() == 1);
    // a present file is extracted once and read from the cache after
    CHECK(read_once(arc, cache, "present/one.bin"));
    CHECK(runs() == 2);
    CHECK(read_once(arc, cache, "present/one.bin"));
    CHECK(runs() == 2);
    // a missed file that turns up in the cache (another tool extracted it) is found: the cache is looked at first
    char later[400];
    snprintf(later, sizeof later, "%s/stage", cache);
    mkdir(later, 0755);
    snprintf(later, sizeof later, "%s/stage/x", cache);
    mkdir(later, 0755);
    snprintf(later, sizeof later, "%s/stage/x/missing.nuanmb", cache);
    write_file(later, "y");
    CHECK(read_once(arc, cache, "stage/x/missing.nuanmb"));
    CHECK(runs() == 2);
    remove(later);
    // another archive (its size changed): asked again, once
    write_file(arc, "another archive");
    CHECK(!read_once(arc, cache, "stage/x/missing.nuanmb"));
    CHECK(runs() == 3);
    CHECK(!read_once(arc, cache, "stage/x/missing.nuanmb"));
    CHECK(runs() == 3);
    // another ultx (its size changed): asked again, once
    FILE *f = fopen(ultx, "a");
    if (f) fputs("# another build\n", f), fclose(f);
    CHECK(!read_once(arc, cache, "stage/x/missing.nuanmb"));
    CHECK(runs() == 4);
    CHECK(!read_once(arc, cache, "stage/x/missing.nuanmb"));
    CHECK(runs() == 4);
    // the kept ultx: one run serves every read of an UltFs (the archive's tables read once), misses and files alike
    {
        char err[256];
        const int r0 = runs();
        UltFs *fs = ult_fs_open(arc, cache, err, sizeof err);
        CHECK(fs != NULL);
        if (fs) {
            u32 n = 0;
            const char *many[3] = { "stage/k/a.bin", "stage/k/b.bin", "stage/k/c.bin" };
            CHECK(ult_fs_fetch(fs, many, 3) == 0);
            u8 *b = ult_fs_read(fs, "stage/k/d.bin", &n);
            CHECK(!b);
            free(b);
            ult_fs_idle(fs, 0);   // (stopped: the next read starts it again)
            b = ult_fs_read(fs, "stage/k/e.bin", &n);
            CHECK(!b);
            free(b);
            ult_fs_close(fs);
        }
        CHECK(runs() == r0 + 2);
    }
    // a scheme path through the kept ultx: its cache name after a tab, written there, no run of its own
    {
        char sch[1400];
        snprintf(sch, sizeof sch,
                 "#!/bin/sh\necho run >> '%s'\nT=$(printf '\\t')\nwhile IFS= read -r p; do case \"$p\" in *\"$T\"*) "
                 "rel=${p#*$T}; req=${p%%%%$T*}; mkdir -p \"$3/$(dirname \"$rel\")\"; echo z > \"$3/$rel\"; echo \"ok $req 2\";; "
                 "*) echo \"missing $p\";; esac; done\n",
                 s_count);
        write_file(ultx, sch);
        chmod(ultx, 0755);
        const int r0 = runs();
        CHECK(read_once(arc, cache, "prebuilt:/nro/release/k.nro"));
        CHECK(runs() == r0 + 1);
        char got[400];
        snprintf(got, sizeof got, "%s/prebuilt/nro/release/k.nro", cache);
        struct stat st;
        CHECK(stat(got, &st) == 0);
    }
    // a failed ultx run is no miss: asked again next time
    write_file(ultx, "#!/bin/sh\necho run >> \"$0.runs\"\nexit 3\n");
    chmod(ultx, 0755);
    CHECK(!read_once(arc, cache, "stage/y/other.nuanmb"));
    CHECK(!read_once(arc, cache, "stage/y/other.nuanmb"));
    char failruns[320];
    snprintf(failruns, sizeof failruns, "%s.runs", ultx);
    snprintf(s_count, sizeof s_count, "%s", failruns);
    CHECK(runs() == 2);

    char cmd[400];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", s_dir);
    if (system(cmd) != 0) printf("note: %s left behind\n", s_dir);
    if (s_fail) return 1;
    printf("ultimate_fs_misses: ok\n");
    return 0;
#endif
}
