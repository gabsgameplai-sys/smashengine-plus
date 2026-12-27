// brawl_reff.h — Brawl's effect files (ef_<fighter>.pac inside Fit<Name>.pac, effect/ef_common.pac): the EFLS id
// table, the REFF emitters (NW4R "ef" particle system, resource version 7) and the REFT textures. Presentation
// only: nothing here reaches a World. Tier-3 formats (claims brawl.fmt.efls, brawl.fmt.reff, brawl.fmt.reft,
// brawl.fmt.reff-curves); the layouts are read off BrawlCrate's REFF/EFLS/REFT types, doldecomp/ogws nw4r/ef and
// the lifted game code (nw4r::ef::AnimCurveExecute*).
//
// An effect file is an ARC of: [0] EFLS, [1] REFF, [2] REFT, then BRRES (type 3: the models' textures, type 2: effect
// models). A script's graphic id is file << 16 | EFLS index (file 0 ef_common, fighter ftKind + 1: claim brawl.fx.file-id).
// EFLS (big endian): "EFLS", u16 entries, u16 brres count, 8 bytes 0; from 0x10 16-byte entries
//   { s16 brres_a (-1: none, else the effect model's ARC type 2 index), s16 brres_b (a count: 0 where there is no model; unused), u32 name offset (0: none),
//     u32 re3d offset, u32 0 }; the REFF emitter named by the entry is the effect's root emitter.
// REFF / REFT: NW4R header (magic, BOM, version 7, size, 0x10, 1) and a block { magic, u32 length, u32 data offset,
//   u32 0, u32 0, u16 name length, u16 0, name }; at the table: u32 length, u16 entries, u16 0, then per entry
//   { u16 name length, name, u32 offset, u32 size } (offsets from the table). A REFF entry is an emitter:
//   { u32 0, u32 header size (0x140), EmitterDesc, u32 size, particle parameters (0x88 bytes + three length-prefixed
//   texture names), { u16 particle tracks, u16 of them init tracks, per track u32 0 + u32 size }, the same for emitter
//   tracks, the tracks' bytes }. A track is an animation curve: 0x20-byte header { 0xAC, kind, curve type, enabled
//   channels, process flags, loops, u16 seed, u16 frames, u16 0, key/range/random/name/info table sizes } then the
//   tables. A REFT entry is an image: 0x20-byte header { u32, u16 w, u16 h, u32 size, u8 format, u8 palette format,
//   u16 palette entries, u32 palette size, u8 mipmaps, u8 min, u8 mag, u8, f32 lod bias } then the GX texture, then
//   its palette.
#pragma once
#include "sm_types.h"

#define BRF_MAX_TRACKS 24
#define BRF_MAX_NAMES 12

typedef struct BrfTex {
    char name[48];
    u16 w, h;
    u8 fmt, mip, min_filt, mag_filt;
    u8 *rgba;              // decoded level 0 (owned), NULL if the format couldn't be decoded
    u8 opaque;             // 0 not looked at, 1 every texel is opaque, 2 not (brawl_ptcl.c: a mask texture supplies the alpha)
    u32 gpu;               // the renderer's handle (BrfFile users keep it; 0 none)
} BrfTex;

// One animation curve (a track). Points into the file's REFF bytes.
typedef struct BrfCurve {
    const u8 *hdr;         // 0x20-byte header
    u8 kind, type, enable, proc, loops;
    u16 seed, frames;
    u8 top;                // highest enabled channel + 1
    u32 stride;            // bytes per key
    const u8 *keys;        // first key (after the 4-byte table header)
    u16 nkeys;
    const u8 *range;       // range table entries (after its header), nranges of them
    u16 nrange;
    const u8 *rnd;         // random table entries, nrnd of them
    u16 nrnd;
    const u8 *info;        // the info table (field parameters), may be NULL
    u32 info_size;
    const struct BrfFile *namef[BRF_MAX_NAMES];   // the file that texture is in (texture curves; NULL: this one)
    s32 name[BRF_MAX_NAMES];   // the name table's entries resolved: texture index (texture curves) or emitter index (child)
    char names[BRF_MAX_NAMES][48];
    u8 nnames;
} BrfCurve;

typedef struct BrfEmitter {
    char name[64];
    const u8 *desc;        // EmitterDesc (0x140 bytes: 0x94 emitter + 0xAC draw setting)
    const u8 *pdesc;       // particle parameters (0x88 + names)
    u32 pdesc_size;
    s32 tex[3];            // the particle parameters' textures (index into BrfFile.tex, -1: none)
    const struct BrfFile *texf[3];   // the file a texture is in (NULL: this one: ef_common holds the shared ones)
    char texname[3][48];
    BrfCurve ptcl[BRF_MAX_TRACKS], emit[BRF_MAX_TRACKS];
    u8 nptcl, nptcl_init, nemit, nemit_init;
} BrfEmitter;

typedef struct BrfEfls {
    s16 brres_a, brres_b;
    char name[64];
    s32 emitter;           // index into BrfFile.em, -1: none (a model-only effect)
    // The entry's RE3D block (u32 at +8; eight entries of the game's 1568 use it): emitters that ride the effect model's nodes, { u32 node name, 7, 0x10000, u32 emitter name }
    // after a 16-byte header (the count in byte 4), offsets from the block's start; the third word's high half is the model frame the emitter starts on
    // (the Falcon Punch eagle's 52, the frame its nodes show; Kirby's Hammer 15, 23 and 32; the others 1 or 0). The emitters of the model's root node
    // (TopN) are placed with the effect (re3d_em); those of its other nodes ride them (node_em / node / node_start: the eagle's five PtcCaptainFPFlare on
    // EffN_1..5). Claims brawl.fx.re3d, brawl.fx.re3d-nodes
    u8 nre3d, nnode;
    s32 re3d_em[4];
    s32 node_em[8];
    u16 node_start[8];
    char node[8][16];
} BrfEfls;

typedef struct BrfFile {
    u8 *reff, *reft, *efls_raw;
    u32 reff_size, reft_size, efls_size;
    BrfEfls *efls;
    u32 nefls;
    BrfEmitter *em;
    u32 nem;
    BrfTex *tex;
    u32 ntex;
    u16 version;
} BrfFile;

// Parse the three blobs (copied). NULL if the REFF isn't a version-7 file or nothing parses.
BrfFile *brf_load(const u8 *efls, u32 efls_size, const u8 *reff, u32 reff_size, const u8 *reft, u32 reft_size);
void brf_free(BrfFile *f);
// The emitter named so, or -1.
s32 brf_find(const BrfFile *f, const char *name);
// Resolve the textures a file names but doesn't hold (a fighter's effects use ef_common's) against `common`.
void brf_link(BrfFile *f, const BrfFile *common);

// --- EmitterDesc / draw setting accessors (big-endian fields) ---
u32 brf_u32(const u8 *p);
u16 brf_u16(const u8 *p);
f32 brf_f32(const u8 *p);
// the draw setting inside an emitter's desc
static inline const u8 *brf_draw(const BrfEmitter *e) { return e->desc + 0x94; }
