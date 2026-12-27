// ssb64_rom.h — the SSB64 ROM and its relocatable data files.
//
// Files are loaded exactly as the game loads them (decomp: src/lb/lbreloc.c) into one arena,
// staying big-endian. Where the game relocates a pointer to a RAM address, we relocate it to
// a 32-bit arena address ("vaddr"); ssb64_ptr() turns a vaddr into a host pointer. Fields are
// read through the generated accessors in gen/ssb64_data.h.
#pragma once
#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

#define SSB64_VADDR_BASE 0x10000000u   // arena vaddrs start here; 0 stays NULL

typedef uint32_t vaddr32;

// Loads the ROM (z64/v64/n64 byte orders accepted) and checks it is the US release.
// Returns 0 on success; on failure writes a message to err.
int ssb64_rom_open(const char *path, char *err, size_t errlen);
void ssb64_rom_close(void);

// The ROM's file count (lLBRelocTableFilesNum for vanilla) and raw bytes.
// The open ROM's identity for import-cache keys (sm_cache_fingerprint_file of its file), 0 if none.
uint64_t ssb64_rom_source(void);

// Load a file (and, recursively, the files it references) into the arena. Idempotent:
// a file already loaded returns its existing address. Returns 0 on error.
vaddr32 ssb64_file_load(uint32_t file_id);

// Host pointer for an arena vaddr (NULL for 0). Aborts on an address outside the arena.
// This is the loader's arena: importers and match setup read it, the sim never does (it reads
// the match's copy through MatchAssets).
const uint8_t *ssb64_ptr(vaddr32 v);

// Start a fresh, empty arena (nothing loaded), so what a match setup loads lands at addresses
// that depend only on what it loads. Frees the current arena.
void ssb64_rom_reset_arena(void);
// Hand the arena's contents to the caller (a malloc'd block of `*used` bytes, whose first byte
// is SSB64_VADDR_BASE), and start a fresh empty one.
uint8_t *ssb64_rom_take_arena(uint32_t *used);

// Decompressed size in bytes of a file, from the ROM table.
uint32_t ssb64_file_size(uint32_t file_id);

// Raw ROM bytes [off, off + len) into out: what isn't a relocatable file (the sound banks and the
// FGM tables, ssb64_audio.c). False if the range is outside the ROM.
bool ssb64_rom_read(uint32_t off, uint32_t len, uint8_t *out);
