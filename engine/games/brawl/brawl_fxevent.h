// brawl_fxevent.h — the cosmetic event the graphic-effect commands of the scripts (PSA module 11) leave the sim as.
// Presentation reads it (brawl_vfx.c); the sim never reads it back and nothing here is state.
//
// The event's kind is the command (module << 8 | code: 0x1100 / 0x1101 / 0x1102 External Graphic Effect, 0x111A..0x111C
// Graphic Effect (the stage material's effect), 0x1115 Terminate Graphic Effect) and its args, parameters resolved
// (a variable read at the command):
//   [BGFX_WORD]   the command word
//   [BGFX_ID]     the graphic: file << 16 | EFLS index (file 0 ef_common, a fighter's ftKind + 1; claim brawl.fx.file-id)
//   [BGFX_BONE]   the bone it follows (a model node, the same index hitboxes use)
//   [BGFX_POS..]  offset x, y, z in the bone's frame (f32 bits)
//   [BGFX_ROT..]  rotation x, y, z in degrees (f32 bits)
//   [BGFX_SCALE]  scale (f32 bits)
//   [BGFX_FLAGS]  bit 0: the command's last boolean (the effect ends with the action: claim brawl.fx.status-end)
//                 bit 4: placed by the node's position only, no rotation (PSA 11 19, emitted as 0x1101: claim brawl.fx.follow-19); bits 1-3 below
//   [BGFX_APOS..] an ARTICLE's world position when the command ran (f32 bits; BGFX_FLAGS bit 2 says it is there, bit 3 that it faces -x): the
//                 article may be gone by the time presentation reads the event (the water drop's splash is asked for on the tick it ends)
//   [BGFX_RPOS..] random offset ranges x, y, z; [BGFX_RROT..] random rotation ranges (0x1100 only)
// Terminate (0x1115): [BGFX_ID] the graphic, [BGFX_POS] its first boolean, [BGFX_POS+1] its second.
// Colour flash (module 0x21; claim brawl.fx.flash-overlay): 0x2100 Terminate {word}, 0x2101 Flash Overlay Effect {word, r, g, b, a}, 0x2102 Change Flash
// Overlay Color {word, frames, r, g, b, a}, 0x2110 a common-effect script's flash {word, index} (brawl_gfx_common_flash); 0x2105 Flash Light Effect
// {word, r, g, b, a, x, y}, 0x2107 Change Flash Light Color {word, frames, r, g, b, a} (claim brawl.fx.flash-light).
// Weapon trails (PSA 11 03 / 11 04 Sword Glow, 11 05 Terminate Sword Glow; brawl_trail.h, claims brawl.trail.*): 0x1103 / 0x1104
//   {word, type, count, node1, off1 x y z, node2, off2 x y z, flags, sides, axis, radius}: the trail texture (EFLS-independent type id), the sample count, the
//   two edge points (a bone and an offset each, f32 bits), flags bit 0 = the command's boolean (the trail ends with the action), the tube trails' (11 04)
//   side count, axis and radius, the attached glow effect's graphic (or 0). 0x1105 {word, fade frames}. A Sword Glow with an effect (its glow particles) also emits a 0x1101 for it.
// Claims brawl.fx.events, brawl.fx.args.
#pragma once
#include "sm_types.h"

enum {
    BGFX_WORD = 0, BGFX_ID = 1, BGFX_BONE = 2, BGFX_POS = 3, BGFX_ROT = 6, BGFX_SCALE = 9, BGFX_FLAGS = 10, BGFX_RPOS = 11,
    BGFX_RROT = 14, BGFX_APOS = 17, BGFX_NARGS = 20,
};
enum { BTR_TYPE = 1, BTR_COUNT = 2, BTR_NODE1 = 3, BTR_OFF1 = 4, BTR_NODE2 = 7, BTR_OFF2 = 8, BTR_FLAGS = 11, BTR_SIDES = 12, BTR_AXIS = 13, BTR_RADIUS = 14, BTR_ATTACH = 15, BTR_NARGS = 16 };

struct World;
struct Entity;
// Emit the event for command word `ev` of module 0x11 with its parameters (`f` as floats, `iv` as integers, `n` of them).
void brawl_gfx_event(struct World *w, const struct Entity *e, u32 ev, const f32 *f, const s32 *iv, u32 n);
// The same from a script's raw (type, value) pairs `pr` (the fighter's variables resolved): brawl_psa.c; false for a command that isn't module 11.
bool brawl_gfx_op(struct World *w, struct Entity *e, u32 ev, const u32 *pr, u32 np);
// Effects the game's code asks for (not scripts): brawl_psa.c.
void brawl_gfx_world(struct World *w, const struct Entity *e, u32 id, Vec3 pos, Vec3 rot, f32 scale);   // 0x1102, BGFX_FLAGS bit 1: world placed
void brawl_gfx_attach(struct World *w, const struct Entity *e, u32 id, f32 scale);   // 0x1101 on the root, ends with the status (attachEffect)
void brawl_gfx_follow(struct World *w, const struct Entity *e, u32 id, s32 bone, Vec3 off, f32 scale);   // 0x1101 on a bone with an offset, ends with the status
void brawl_gfx_bit_op(struct World *w, struct Entity *e, u32 ev, const u32 *pr, u32 np);   // 12 0A / 12 0B from the effect thread
void brawl_gfx_quake(struct World *w, const struct Entity *e, u32 kind);   // 0x2111: a camera quake of cmQuake kind 1..5 (brawl_quake.h)
void brawl_gfx_common_flash(struct World *w, const struct Entity *e, u32 index);
void brawl_gfx_common_flash_keep(struct World *w, const struct Entity *e, u32 index);   // a kept script: it runs through status changes until removed
void brawl_gfx_kill_all(struct World *w, const struct Entity *e);   // 0x2113: every effect the entity still has stops (the KO's rebirth start)
void brawl_gfx_common_remove(struct World *w, const struct Entity *e, u32 index);   // 0x2112: removeCommon(index)
void brawl_gfx_continual_end(struct World *w, const struct Entity *e, u32 id);   // 0x1120: removeContinual (the entity's continual of graphic `id` stops)
void brawl_gfx_continual(struct World *w, const struct Entity *e, u32 id, s32 bone, f32 dist);          // 0x110B: puffs every `dist` units of the bone's path
