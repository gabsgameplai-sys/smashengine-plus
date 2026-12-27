// ult_eff.h — Smash Ultimate's effect packages (.eff), read from the user's data.arc at run time.
// Render-side (library ultimaterender); nothing here touches the sim.
//
// Container (claim ult.eff.container; tier 3: ultimate-research/eff_lib, read here and checked on every
// package): "EFFN", u32 0x00020000, i16 handle count, i16 model count, i16 group-element count, i16
// resource alignment (x 0x1000), the handles (16 bytes: u32 flags, i32 emitter set (1-based, 0 none), i32
// effect model, i16 group start, i16 group count), the group elements, the model entries, then the names
// (0-terminated: the handles', the models', the group elements' joints), and at the alignment the
// resource: Nintendo's particle container "VFXB" (the NintendoWare VFX format of Switch games).
// A handle's name, lower-cased, is what the effect scripts hash: hash40("fox_final_jet") = the h:0x...
// of macros::EFFECT*.
//
// VFXB (claim ult.eff.vfxb; tier 3 for the section tree: Switch Toolbox PCTL.cs and the ZeldaMods wiki's
// PTCL page, tier 4 for the emitter fields, our own reading of the data, ult_eff.c lists them):
// a 0x40 header (version 0x16 at +0x0A, first section at +0x16), then sections of a 0x20-byte header
// (sig, size, child offset, next offset, attribute offset, binary data offset, ..., child count) linked
// by relative offsets: ESTA (emitter sets: ESET, each with its EMTR emitters as children), GRTF (a BNTX
// texture archive; its GTNT child maps u64 ids (crc32 of the name) to texture names), PRMA/G3PR (particle
// primitive models, a BFRES), GRSN (compiled shaders).
#pragma once
#include "rmodel.h"
#include "sm_types.h"

#define ULT_EFF_NAME 64
#define ULT_EFF_EXTRA 3

typedef struct UltEffHandle {
    char name[ULT_EFF_NAME];
    u64 hash;            // hash40 of the lower-cased name
    u32 flags;
    s32 set;             // index into UltEff.set, -1 none
    u16 grp_start, grp_count;
    // PB-E2-CL (claim ult.eff.handle-group): the emitter sets the handle's group elements name (word k of the group table, 1-based from grp_start: the set + 1 in
    // its high half). A handle without a set of its own takes the first as its set (Cloud's Cross Slash strokes, SYS_BOMB_A .. D, SYS_DEAD2_GROUND); the rest
    // start beside it (`extra`).
    s32 extra[ULT_EFF_EXTRA];
    u8 nextra;
    // PB-W-UFX-MODELS (claim ult.eff.handle-model): the handle's effect model, an index into UltEff.mname (the third word, 1-based; -1 none). A model is a
    // model folder of its own beside the package (effect/<kind>/<owner>/model/<name lower-cased>/c00), played with or without an emitter set.
    s32 model;
} UltEffHandle;

#include "ult_vfx_rules.h"   // ULT_EA_*

typedef struct UltEffTexture {
    u64 id;
    char name[ULT_EFF_NAME];
    s32 index;           // in the BNTX, -1 if it isn't there
} UltEffTexture;

typedef struct UltEffEmitter {
    char name[ULT_EFF_NAME];
    const u8 *d;         // the emitter's fixed record (0xAC0 bytes) inside the package
    u32 sec;             // the offset of its EMTR section in the package (header, children)
    u32 set;
    const u8 *ea[ULT_EA_N];   // the emitter animations' data (ULT_EA_*), NULL where the field is not animated
    u8 stripe;           // its ribbon section (ULT_STRIPE_*: EP01 joins the emitter's particles, EP02 / EP03 trail each particle; claim ult.vfx.stripe-kinds), 0 none
    const u8 *ep;        // that section's words (EP01 10, EP02 11, EP03 33), NULL none
    const u8 *csdp;      // the custom shader parameters (CSDP: 32 floats, the effect programs' fragment buffer 13), NULL none (claim ult.vfx.custom-params)
    s32 parent;          // a child emitter (an EMTR section inside another's): the index of its parent in UltEff.em, -1 for a set's own emitters. Children
                         // stand after the set's own emitters in its range (claim ult.vfx.child-emitter)
} UltEffEmitter;

typedef struct UltEffSet {
    char name[ULT_EFF_NAME];
    u32 first, count;    // into UltEff.em
} UltEffSet;

#define ULT_EFF_REC 0xAC0u   // the emitter record's size

// A primitive model of the package's G3PR (claim ult.eff.g3pr-mesh): the triangles of a mesh emitter (torus, ring, flare disc ...), all shapes merged.
typedef struct UltEffMesh {
    u32 id;              // the emitter record's 0x8C8 word
    char name[ULT_EFF_NAME];
    u32 nv, ni;
    f32 (*pos)[3];
    f32 (*uv)[2];
    u8 (*col)[4];        // vertex colour (255 where the model has none)
    u32 *idx;            // triangle list
} UltEffMesh;

typedef struct UltEff {
    u8 *buf;             // the package (owned)
    size_t size;
    u32 base;            // the VFXB's offset
    UltEffHandle *h;
    u32 nh;
    UltEffSet *set;
    u32 nset;
    UltEffEmitter *em;
    u32 nem;
    UltEffTexture *tex;
    u32 ntex;
    const u8 *bntx;      // the texture archive (inside buf), NULL if none
    u32 bntx_size;
    const u8 *g3pr;      // the primitive models
    u32 g3pr_size;
    UltEffMesh *mesh;    // the G3PR's models (ult_eff_mesh loads them on first use)
    u32 nmesh;
    bool mesh_tried;
    u32 g3pr_sec;        // the G3PR section's offset in the package (header, children)
    char (*mname)[ULT_EFF_NAME];   // the effect models' names (UltEffHandle.model), as the package spells them ("M_CmnFlyingPlate")
    u32 nmodel;
    // PB-W-UFX-MODELS2 (claim ult.eff.group-joint): the group table's elements, ng of them (UltEffHandle.grp_start / grp_count index them, 1-based): the set
    // (-1 none), the model frame it starts on (the word's low half) and the joint of the handle's model it rides (the names after the models', "" none)
    u32 ngel;
    s32 *gel_set;
    u16 *gel_frame;
    char (*gel_joint)[ULT_EFF_NAME];
} UltEff;

// A handle whose group elements ride joints of its effect model (Cloud's Cross Slash strokes on kyoR / kyoL, Zero Suit Samus's whip on CatchA1 .. A6,
// Bayonetta's skulls, Zelda's traces): it has a model and at least one element names a joint.
bool ult_eff_handle_rigged(const UltEff *e, u32 h);

// Parse a package. Takes ownership of buf on success only. NULL on failure with err set.
UltEff *ult_eff_parse(u8 *buf, size_t size, char *err, size_t errlen);
void ult_eff_free(UltEff *e);
// Handle index of hash40 `hash` (the script's), -1 if none.
s32 ult_eff_find(const UltEff *e, u64 hash);
// Texture of an emitter's sampler k (0..2): index into e->tex, -1 if the sampler is unused.
s32 ult_eff_emitter_tex(const UltEff *e, const UltEffEmitter *m, u32 k);
// The primitive model a mesh emitter names (its record's 0x8C8 word; 0xFFFFFFFF none), NULL if the package has none by that id.
const UltEffMesh *ult_eff_mesh(UltEff *e, u32 id);
// Decode texture t (UltEff.tex index) to RGBA8; false on failure.
bool ult_eff_tex_decode(const UltEff *e, u32 t, RmImage *out, char *err, size_t errlen);
// Whether texture t is a grey map with an alpha channel of its own: its colour one stored channel, its alpha another (the two-channel maps,
// channel sources R R R G: ef_cmn_grade00), so its alpha is the map's even where it is opaque throughout (claim ult.vfx.grey-alpha-map).
bool ult_eff_tex_grey_alpha(const UltEff *e, u32 t);

// --- the emitter record's fields, as read so far (offsets from the record's start; see ult_eff.c) ---
u32 ult_eff_rd32(const UltEffEmitter *m, u32 off);
