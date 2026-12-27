// melee_iso.h — read files from a GameCube disc image (GCM/ISO) by path.
#pragma once
#include "sm_types.h"

typedef struct GcIso GcIso;

// Open an uncompressed GameCube image. On failure returns NULL and writes err.
GcIso *gciso_open(const char *path, char *err, size_t errlen);
void gciso_close(GcIso *iso);
// Game ID from the disc header ("GALE01") and revision byte.
const char *gciso_game_id(const GcIso *iso);
int gciso_revision(const GcIso *iso);
// Read a whole file by its path in the disc's file table (e.g. "PlCo.dat"). Caller frees.
u8 *gciso_read(const GcIso *iso, const char *path, u32 *size);
// Whether a file is there, and its size (may be NULL).
bool gciso_stat(const GcIso *iso, const char *path, u32 *size);
// Every file in the file table, in entry order: its path ("audio/1am.hps"), disc offset and size.
void gciso_each(const GcIso *iso, void (*fn)(void *user, const char *path, u64 off, u32 size), void *user);
// The boot program (main.dol), whole (caller frees).
u8 *gciso_read_dol(const GcIso *iso, u32 *size);
// A virtual address's bytes inside a DOL image (all `len` of them in one section), NULL if not.
const u8 *gcdol_at(const u8 *dol, u32 size, u32 addr, u32 len);
