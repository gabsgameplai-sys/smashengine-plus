// ssb64_romload — a missing, odd or damaged SSB64 ROM never crashes the loader (ssb64_rom.c).
//
// With no ROM open, file loads and stage loads fail cleanly (2026-12-30: frontend_cache crashed in file_load when only
// Smash 4's data was present: the content asked for SSB64's stages with no ROM open). Files that aren't the US ROM (missing,
// empty, a folder, too small, another console's image, the right size with another game code) are refused and leave nothing
// open. With the ROM ($SSB64_ROM or $SM_GAMEDATA_DIR's smash_64.z64): it opens in z64 and v64 byte orders, every file of
// the table loads, and copies with a garbage file table or garbage file data load what they can and fail the rest, without
// a crash. Scratch files under $TMPDIR, removed at the end. The ROM parts SKIP without the ROM.
//
//   build/ssb64_romload
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "gen/ssb64_data.h"
#include "sm_imagepath.h"
#include "ssb64_rom.h"
#include "ssb64_stage.h"

static int s_fail;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); s_fail++; } } while (0)

static char s_dir[1024];

static const char *scratch(const char *name)
{
    static char p[1100];
    snprintf(p, sizeof p, "%s/%s", s_dir, name);
    return p;
}

static void write_file(const char *path, const uint8_t *data, size_t n)
{
    FILE *f = fopen(path, "wb");
    if (!f) { printf("FAIL cannot write %s\n", path); s_fail++; return; }
    if (n) fwrite(data, 1, n, f);
    fclose(f);
}

// Nothing open: every load fails, nothing crashes.
static void none_open(const char *what)
{
    char err[256];
    Stage st;
    CHECK(ssb64_rom_source() == 0);
    CHECK(ssb64_file_load(0) == 0);
    CHECK(ssb64_file_size(0) == 0);
    uint8_t b[4];
    CHECK(!ssb64_rom_read(0, 4, b));
    for (int g = 0; g < SSB64_GR_COUNT_VS; g++) {
        bool ok = ssb64_stage_load(&st, g, err, sizeof err) == 0;
        CHECK(!ok);
        if (ok) ssb64_stage_free(&st);
    }
    ssb64_rom_reset_arena();
    printf("ok   nothing open (%s): loads fail\n", what);
}

static void refused(const char *what, const char *path)
{
    char err[256] = "";
    int r = ssb64_rom_open(path, err, sizeof err);
    CHECK(r != 0);
    printf("%s %s: %s\n", r ? "ok  " : "FAIL", what, r ? err : "opened");
    if (!r) ssb64_rom_close();
    none_open(what);
}

// Every stage and every file of the open ROM's table, loaded into fresh arenas; how many loaded.
static int load_all(int *nfiles_ok, int *nstages_ok)
{
    char err[256];
    *nfiles_ok = *nstages_ok = 0;
    for (int g = 0; g < SSB64_GR_COUNT_VS; g++) {
        ssb64_rom_reset_arena();
        Stage st;
        if (ssb64_stage_load(&st, g, err, sizeof err) == 0) {
            ssb64_stage_free(&st);
            ++*nstages_ok;
        }
    }
    for (uint32_t id = 0; id < lLBRelocTableFilesNum; id++) {
        ssb64_rom_reset_arena();
        *nfiles_ok += ssb64_file_load(id) != 0;
    }
    ssb64_rom_reset_arena();
    return *nfiles_ok;
}

static uint8_t *read_rom(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = sz > 0 ? malloc((size_t)sz) : NULL;
    if (b && fread(b, 1, (size_t)sz, f) != (size_t)sz) { free(b); b = NULL; }
    fclose(f);
    *n = b ? (size_t)sz : 0;
    return b;
}

// xorshift: the same garbage on every run
static uint32_t s_rng = 0x1234567u;
static uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 17; s_rng ^= s_rng << 5; return s_rng; }

int main(void)
{
    const char *t = getenv("TMPDIR");
    snprintf(s_dir, sizeof s_dir, "%s/ssb64_romload.%ld", t && *t ? t : "/tmp", (long)getpid());
    if (mkdir(s_dir, 0755) != 0) { printf("FAIL cannot make %s\n", s_dir); return 1; }

    // --- no ROM ---
    none_open("never opened");
    refused("missing", scratch("missing.z64"));
    write_file(scratch("empty.z64"), NULL, 0);
    refused("empty", scratch("empty.z64"));
    refused("a folder", s_dir);
    static const uint8_t tiny[8] = { 0x80, 0x37, 0x12, 0x40, 0, 0, 0, 0 };
    write_file(scratch("tiny.z64"), tiny, sizeof tiny);
    refused("too small", scratch("tiny.z64"));
    uint8_t *big = calloc(1, 16u << 20);
    memcpy(big, "\x7f" "ELF", 4);
    write_file(scratch("other.bin"), big, 1u << 20);
    refused("not an N64 image", scratch("other.bin"));
    memcpy(big, "\x80\x37\x12\x40", 4);
    memcpy(big + 0x3B, "NXXE", 4);
    write_file(scratch("othergame.z64"), big, 16u << 20);
    refused("another game's code", scratch("othergame.z64"));
    write_file(scratch("small.z64"), big, 8u << 20);
    refused("an 8 MB N64 image", scratch("small.z64"));

    // --- the ROM, its byte orders and damaged copies ---
    const char *rom = SM_IMAGE_SSB64();
    size_t n = 0;
    uint8_t *img = *rom ? read_rom(rom, &n) : NULL;
    if (!img) {
        printf("skip: no SSB64 ROM (the ROM parts)\n");
    } else {
        char err[256];
        int f0, s0, f, s;
        CHECK(ssb64_rom_open(rom, err, sizeof err) == 0);
        load_all(&f0, &s0);
        ssb64_rom_close();
        printf("%s the ROM: %d of %u files, %d of %d stages\n", f0 == (int)lLBRelocTableFilesNum && s0 == SSB64_GR_COUNT_VS ? "ok  " : "FAIL",
               f0, (unsigned)lLBRelocTableFilesNum, s0, SSB64_GR_COUNT_VS);
        if (f0 != (int)lLBRelocTableFilesNum || s0 != SSB64_GR_COUNT_VS) s_fail++;
        none_open("closed");
        if (be_u32(img) == 0x80371240u && n == (16u << 20)) {
            // v64: 16-bit halves swapped
            uint8_t *v = malloc(n);
            for (size_t i = 0; i + 1 < n; i += 2) v[i] = img[i + 1], v[i + 1] = img[i];
            write_file(scratch("v64.v64"), v, n);
            free(v);
            CHECK(ssb64_rom_open(scratch("v64.v64"), err, sizeof err) == 0);
            load_all(&f, &s);
            ssb64_rom_close();
            CHECK(f == f0 && s == s0);
            printf("ok   v64 byte order: %d files, %d stages\n", f, s);
            unlink(scratch("v64.v64"));

            // garbage over the file table, then garbage over the files' data (the header and game code kept): no crash
            const uint32_t table = lLBRelocTableAddr, tlen = (lLBRelocTableFilesNum + 1) * 12u;
            uint8_t *d = malloc(n);
            memcpy(d, img, n);
            for (uint32_t i = 0; i < tlen; i += 4) {
                uint32_t r = rnd();
                memcpy(d + table + i, &r, 4);
            }
            write_file(scratch("table.z64"), d, n);
            CHECK(ssb64_rom_open(scratch("table.z64"), err, sizeof err) == 0);
            load_all(&f, &s);
            ssb64_rom_close();
            printf("ok   garbage file table: %d files, %d stages loaded, no crash\n", f, s);
            memcpy(d, img, n);
            for (uint32_t i = table + tlen; i + 4 <= n; i += 64) {   // one word in 16 of the files' data
                uint32_t r = rnd();
                memcpy(d + i, &r, 4);
            }
            write_file(scratch("data.z64"), d, n);
            CHECK(ssb64_rom_open(scratch("data.z64"), err, sizeof err) == 0);
            int nf = 0;
            for (uint32_t id = 0; id < lLBRelocTableFilesNum; id++) {   // (files only: a stage reads the garbage files' fields)
                ssb64_rom_reset_arena();
                nf += ssb64_file_load(id) != 0;
            }
            ssb64_rom_close();
            printf("ok   garbage file data: %d files loaded, no crash\n", nf);
            unlink(scratch("table.z64"));
            unlink(scratch("data.z64"));
            free(d);
        } else {
            printf("skip: the ROM isn't a 16 MB z64 file (the byte-order and damage parts)\n");
        }
        free(img);
    }
    free(big);
    char cmd[1200];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", s_dir);
    if (system(cmd) != 0) printf("(could not remove %s)\n", s_dir);
    printf(s_fail ? "ssb64_romload: %d FAILED\n" : "ssb64_romload: ok\n", s_fail);
    return s_fail ? 1 : 0;
}
