// ssb64_rom.c — ROM access, VPK0 decompression and relocatable-file loading for SSB64.
#include "ssb64_rom.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gen/ssb64_data.h"
#include "sm_cache.h"

#define ARENA_SIZE (32u << 20)
#define ROM_SIZE_US (16u << 20)
#define ENTRY_SIZE 12u   // sizeof(LBTableEntry)

// The ROM and its loader state.
typedef struct SSB64Rom {
    uint8_t *rom;
    size_t rom_size;
    uint8_t *arena;
    uint32_t arena_used, arena_cap;
    vaddr32 *loaded;     // file id -> vaddr (0 = not loaded)
    uint64_t source;
    uint32_t table, nfiles;   // the file table's ROM address and file count
} SSB64Rom;
static SSB64Rom s_main = { .arena_cap = ARENA_SIZE, .table = lLBRelocTableAddr, .nfiles = lLBRelocTableFilesNum };
#define R (&s_main)

// Whether ROM bytes [off, off + len) are inside the ROM (none without one open).
static bool rom_has(uint32_t off, uint32_t len) { return R->rom && (size_t)off + len <= R->rom_size; }


bool ssb64_rom_read(uint32_t off, uint32_t len, uint8_t *out)
{
    if (!R->rom || (size_t)off + len > R->rom_size) return false;
    memcpy(out, R->rom + off, len);
    return true;
}

uint64_t ssb64_rom_source(void) { return R->rom ? R->source : 0; }

// --- ROM ---

// Read a ROM file into r->rom, normalized to z64 (big-endian) byte order: v64 swaps 16-bit halves,
// n64 is little-endian words.
// On failure nothing stays open: r->rom is NULL and r->rom_size 0.
static void rom_drop(SSB64Rom *r)
{
    free(r->rom);
    r->rom = NULL;
    r->rom_size = 0;
}

static int rom_read(SSB64Rom *r, const char *path, char *err, size_t errlen)
{
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(err, errlen, "cannot open %s", path); return 1; }
    long size = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    // (a folder, an empty or tiny file: no N64 header to read; anything past 64 MB is no N64 ROM)
    if (size < 0x40 || size > (64L << 20)) {
        fclose(f);
        if (size < 0) snprintf(err, errlen, "cannot read %s", path);
        else snprintf(err, errlen, "not an N64 ROM (%ld bytes)", size);
        return 1;
    }
    fseek(f, 0, SEEK_SET);
    r->rom_size = (size_t)size;
    r->rom = malloc(r->rom_size);
    if (!r->rom || fread(r->rom, 1, r->rom_size, f) != r->rom_size) {
        fclose(f);
        rom_drop(r);
        snprintf(err, errlen, "short read");
        return 1;
    }
    fclose(f);
    uint32_t magic = be_u32(r->rom);
    if (magic == 0x37804012u) {
        for (size_t i = 0; i + 1 < r->rom_size; i += 2) { uint8_t t = r->rom[i]; r->rom[i] = r->rom[i + 1]; r->rom[i + 1] = t; }
    } else if (magic == 0x40123780u) {
        for (size_t i = 0; i + 3 < r->rom_size; i += 4) {
            uint8_t a = r->rom[i], b = r->rom[i + 1];
            r->rom[i] = r->rom[i + 3]; r->rom[i + 1] = r->rom[i + 2]; r->rom[i + 2] = b; r->rom[i + 3] = a;
        }
    } else if (magic != 0x80371240u) {
        snprintf(err, errlen, "not an N64 ROM (magic %08x)", magic);
        rom_drop(r);
        return 1;
    }
    return 0;
}

int ssb64_rom_open(const char *path, char *err, size_t errlen)
{
    SSB64Rom *m = &s_main;
    if (m->rom) ssb64_rom_close();   // (another ROM before it)
    if (rom_read(m, path, err, errlen)) return 1;
    // Game code "NALE" = Smash Bros., US.
    if (m->rom_size != ROM_SIZE_US || memcmp(m->rom + 0x3B, "NALE", 4) != 0) {
        snprintf(err, errlen, "not the US Super Smash Bros. ROM (the decomp's addresses are US-only)");
        rom_drop(m);
        return 1;
    }

    m->arena = calloc(1, m->arena_cap);
    m->arena_used = 0;
    m->loaded = calloc(m->nfiles, sizeof *m->loaded);
    if (!m->arena || !m->loaded) {
        snprintf(err, errlen, "out of memory");
        ssb64_rom_close();
        return 1;
    }
    m->source = sm_cache_fingerprint_file(path);
    return 0;
}

void ssb64_rom_reset_arena(void)
{
    free(R->arena);
    R->arena = calloc(1, R->arena_cap);
    R->arena_used = 0;
    if (R->loaded) memset(R->loaded, 0, sizeof *R->loaded * R->nfiles);
}

uint8_t *ssb64_rom_take_arena(uint32_t *used)
{
    uint8_t *mem = realloc(R->arena, R->arena_used ? R->arena_used : 1);
    *used = R->arena_used;
    R->arena = NULL;
    ssb64_rom_reset_arena();
    return mem;
}

void ssb64_rom_close(void)
{
    SSB64Rom *m = &s_main;
    free(m->rom); free(m->arena); free(m->loaded);
    m->rom = m->arena = NULL;
    m->loaded = NULL;
    m->rom_size = 0;
    m->arena_used = 0;
}

const uint8_t *ssb64_ptr(vaddr32 v)
{
    if (v == 0) return NULL;
    if (v < SSB64_VADDR_BASE || v - SSB64_VADDR_BASE >= R->arena_used) {
        fprintf(stderr, "ssb64: vaddr %08x outside the arena\n", v);
        abort();
    }
    return R->arena + (v - SSB64_VADDR_BASE);
}

// --- file table (decomp: LBTableEntry, src/lb/lbtypes.h) ---

typedef struct { int compressed; uint32_t data_offset; uint16_t reloc_intern, compressed_words, reloc_extern, decompressed_words; } table_entry;

static table_entry entry(uint32_t id)
{
    const uint8_t *p = R->rom + R->table + id * ENTRY_SIZE;
    uint32_t w = be_u32(p);
    table_entry e = { (int)(w >> 31), w & 0x7FFFFFFFu, be_u16(p + 4), be_u16(p + 6), be_u16(p + 8), be_u16(p + 10) };
    return e;
}

// Data starts after the table's files_num + 1 entries (the extra entry bounds the last file).
static uint32_t data_base(void) { return R->table + (R->nfiles + 1) * ENTRY_SIZE; }

uint32_t ssb64_file_size(uint32_t id)
{
    if (id >= R->nfiles || !rom_has(R->table + id * ENTRY_SIZE, ENTRY_SIZE)) return 0;
    return entry(id).decompressed_words * 4u;
}

// --- VPK0 (decomp: syDmaDecodeVpk0, src/sys/dma.c) ---
// Reads the whole compressed stream from the in-memory ROM rather than through a DMA buffer.
// Shift counts are masked to 5 bits as MIPS sllv/srlv do, so a zero-width read behaves as on hardware.

typedef struct vpk_node { struct vpk_node *left, *right; int32_t value; } vpk_node;

// Bounded by the stream's bytes [src, src_end) and the output's cap bytes: a damaged stream (an odd ROM that passed the header
// checks) fails (false) instead of reading or writing outside them. A good stream decodes exactly as before.
static bool vpk0_decode(const uint8_t *src, const uint8_t *src_end, uint8_t *out, uint32_t cap)
{
    uint32_t temp = 0;
    int32_t bits = 0;
    const uint8_t *csr = src, *const out_start = out;
    vpk_node nodes[64], *next = nodes;

#define READ_USHORT() (csr + 2 > src_end ? (bad = true, bits += 16) : (temp = (temp << 16) | be_u16(csr), csr += 2, bits += 16))
#define GET_BITS(var, n)                                                                  \
    do {                                                                                  \
        uint32_t n_ = (uint32_t)(n);                                                      \
        if (bits < (int32_t)n_) READ_USHORT();                                            \
        bits -= (int32_t)n_;                                                              \
        var = (temp << ((32 - n_ - (uint32_t)bits) & 31)) >> ((32 - n_) & 31);            \
    } while (0)

    bool bad = false;
    READ_USHORT(); READ_USHORT(); bits -= 32;          // "vpk0" magic
    if (bad || temp != 0x76706B30u) return false;
    READ_USHORT(); READ_USHORT(); bits -= 32;
    if (bad || temp > cap) return false;
    uint8_t *out_end = out + temp;                      // decompressed size (bits == 0 here)
    uint32_t sample_method;
    GET_BITS(sample_method, 8);

    vpk_node *trees[2];
    for (int t = 0; t < 2; t++) {
        vpk_node *stack[20] = { 0 };
        int n = 0;
        for (;;) {
            uint32_t v;
            GET_BITS(v, 1);
            if (v && n < 2) break;
            if (bad || next == nodes + SM_ARRAY_COUNT(nodes) || (!v && n == SM_ARRAY_COUNT(stack))) return false;
            vpk_node *node = next++;
            node->left = node->right = NULL;
            node->value = 0;
            if (v) {
                node->left = stack[n - 2];
                node->right = stack[n - 1];
                stack[n - 2] = node;
                n--;
            } else {
                GET_BITS(node->value, 8);
                stack[n++] = node;
            }
        }
        if (!stack[0]) return false;
        trees[t] = stack[0];
    }
    vpk_node *offsets = trees[0], *lengths = trees[1];

    while (out < out_end) {
        if (bad) return false;
        uint32_t v;
        GET_BITS(v, 1);
        if (!v) {
            uint32_t byte;
            GET_BITS(byte, 8);
            *out++ = (uint8_t)byte;
            continue;
        }
        const uint8_t *copy;
        int32_t value;
        if (sample_method != 0) {
            int32_t extra = 0;
            vpk_node *n = offsets;
            while (n->left) { GET_BITS(v, 1); n = v ? n->right : n->left; }
            GET_BITS(value, n->value);
            if (value <= 2) {
                extra = value + 1;
                n = offsets;
                while (n->left) { GET_BITS(v, 1); n = v ? n->right : n->left; }
                GET_BITS(value, n->value);
            }
            copy = out - value * 4 - extra + 8;
        } else {
            vpk_node *n = offsets;
            while (n->left) { GET_BITS(v, 1); n = v ? n->right : n->left; }
            GET_BITS(value, n->value);
            copy = out - value;
        }
        vpk_node *n = lengths;
        while (n->left) { GET_BITS(v, 1); n = v ? n->right : n->left; }
        GET_BITS(value, n->value);
        if (copy < out_start || copy > out || value > out_end - out) return false;   // (a copy from before the output's start, or past its end)
        while (value-- > 0) *out++ = *copy++;
    }
#undef READ_USHORT
#undef GET_BITS
    return !bad;
}

// --- loading (decomp: lbRelocLoadAndRelocFile, src/lb/lbreloc.c) ---

static vaddr32 file_load(uint32_t id);

vaddr32 ssb64_file_load(uint32_t id) { return file_load(id); }

// A file that failed after its arena space was taken: not left marked loaded (a later load fails again rather than returning half a file).
static vaddr32 file_failed(uint32_t id)
{
    R->loaded[id] = 0;
    return 0;
}

static vaddr32 file_load(uint32_t id)
{
    if (!R->rom || !R->loaded || !R->arena || id >= R->nfiles) return 0;   // (no ROM open)
    if (R->loaded[id]) return R->loaded[id];
    // the entry and the next one (it bounds this file's data: the compressed words, then the u16
    // list of external file ids)
    if (!rom_has(R->table + id * ENTRY_SIZE, 2 * ENTRY_SIZE)) return 0;
    table_entry e0 = entry(id), e1 = entry(id + 1);
    if (e1.data_offset > e0.data_offset && !rom_has(data_base() + e0.data_offset, e1.data_offset - e0.data_offset)) return 0;

    table_entry e = entry(id);
    uint32_t size = e.decompressed_words * 4u;
    uint32_t aligned = (size + 15u) & ~15u;
    if (R->arena_used + aligned > R->arena_cap) {
        fprintf(stderr, "ssb64: arena full loading file %u\n", id);
        return 0;
    }
    uint8_t *dst = R->arena + R->arena_used;
    vaddr32 vaddr = SSB64_VADDR_BASE + R->arena_used;
    R->arena_used += aligned;
    R->loaded[id] = vaddr;   // before externs, so reference cycles terminate as in the game

    uint32_t rom = data_base() + e.data_offset;
    if (e.compressed) {
        // (the stream is the file's compressed words, inside the ROM; its own header gives the decompressed size)
        uint32_t clen = e.compressed_words * 4u;
        if (!rom_has(rom, clen) || !vpk0_decode(R->rom + rom, R->rom + rom + clen, dst, aligned)) {
            fprintf(stderr, "ssb64: file %u: its compressed data does not decode (a damaged ROM?)\n", id);
            return file_failed(id);
        }
    } else {
        if (!rom_has(rom, size)) return file_failed(id);
        memcpy(dst, R->rom + rom, size);
    }

    // Internal relocations: a chain of {u16 next_word, u16 target_word} descriptors through
    // the file, each replaced by a pointer to target_word within this file.
    // (A damaged ROM can chain outside the file or in a loop: the walk stops at the file's end and after one step per word.)
    uint32_t steps = 0;
    for (uint16_t r = e.reloc_intern; r != 0xFFFF;) {
        if (r * 4u + 4u > size || ++steps > size / 4u) {
            fprintf(stderr, "ssb64: file %u: its relocations run outside it or in a loop (a damaged ROM?)\n", id);
            return file_failed(id);
        }
        uint8_t *d = dst + r * 4u;
        r = be_u16(d);
        if (be_u16(d + 2) * 4u > size) {   // (a target past the file's end)
            fprintf(stderr, "ssb64: file %u: a relocation points outside it (a damaged ROM?)\n", id);
            return file_failed(id);
        }
        be_w32(d, vaddr + be_u16(d + 2) * 4u);
    }
    // External relocations: same chain, but the target is in another file whose id is read
    // from the u16 list stored right after this file's compressed data.
    uint32_t ids = rom + e.compressed_words * 4u;
    steps = 0;
    for (uint16_t r = e.reloc_extern; r != 0xFFFF; ids += 2) {
        if (r * 4u + 4u > size || ++steps > size / 4u || !rom_has(ids, 2)) {
            fprintf(stderr, "ssb64: file %u: its relocations run outside it or in a loop (a damaged ROM?)\n", id);
            return file_failed(id);
        }
        uint8_t *d = dst + r * 4u;
        r = be_u16(d);
        uint32_t words = be_u16(d + 2);
        vaddr32 other = file_load(be_u16(R->rom + ids));
        if (!other) return file_failed(id);
        be_w32(d, other + words * 4u);
    }
    return vaddr;
}
