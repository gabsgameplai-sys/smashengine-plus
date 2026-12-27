// brawl_itemparam.h — the items' own parameters: item/ItmParam.pac's "allParam" (claim brawl.item.param-block, research/brawl/structs.toml ItmParam*).
//
// Every item kind of the game (itKind 0..177, itManager::getItemKindName) has one record of 42 floats (BaseItem::getParam ids 3401..3442) and 14 ints (ids 23400..23413);
// all kinds share one common block of 16 floats (3001..3016) and 8 ints (23001..23008). The importer copies them into the match's data arena (BRAWL_WORD_ITEMS) so
// the sim reads them from the world and nothing else of the disc: u32 nkinds, then the common block (16 f32, 8 s32), then nkinds x (42 f32, 14 s32), all big-endian.
//
// What the code reads of them (BaseItem::reset, ::activate, itKineticModuleImpl::initializeNormal, soItemManageModuleImpl::haveItem, the throw):
//   f[1]  throw scale s (the fighter's throw table row's speed: x * s squared, y * s)       f[7] gravity            f[8] fall speed limit     f[9] the same, falling in water
//   f[10] y max, f[11] y min, f[12] x min, f[13] x max of the item's own hurt rectangle        f[19] its centre over the floor it rests on
//   f[15..18] the pickup area (soAreaInstance record floats) that a fighter's item-get area must meet
//   f[34] air friction on x   f[41] its life (BaseItem::reset sets LA-Float[6]; itDamageTransactorImpl::damageItem takes the hit's damage off it)
//   i[1]  size class: 0 light (the A throw), 1 heavy (the heavy lift and walk)               i[2] the hold kind     i[3] the trait word (8 A-throw, 4 A-swing)
#pragma once
#include "sm_types.h"

typedef struct World World;
typedef struct BrawlFs BrawlFs;

#define BRAWL_ITM_KINDS 178
#define BRAWL_ITM_NF 42
#define BRAWL_ITM_NI 14
enum {   // f[] indices read by name in the sim
    BIF_THROW_SCALE = 1, BIF_GRAVITY = 7, BIF_FALL = 8, BIF_HURT_YMAX = 10, BIF_HURT_YMIN = 11, BIF_HURT_XMIN = 12, BIF_HURT_XMAX = 13,
    BIF_PICK_A = 15, BIF_PICK_B, BIF_PICK_C, BIF_PICK_D, BIF_REST_Y = 19, BIF_FRICTION = 34, BIF_LIFE = 41,
};
enum { BII_SIZE_CLASS = 1, BII_HOLD = 2, BII_TRAIT = 3 };

// Importer: the block from item/ItmParam.pac (malloc'd; NULL when the file is missing or malformed)
u8 *brawl_itemparam_build(const BrawlFs *fs, u32 *size);
// Whether the world has the block
bool brawl_itm_have(const World *w);
// A record's float / int; `dflt` when the world has no block or the kind is out of range
f32 brawl_itm_f(const World *w, s32 itkind, s32 idx, f32 dflt);
s32 brawl_itm_i(const World *w, s32 itkind, s32 idx, s32 dflt);
// The common block
s32 brawl_itm_common_i(const World *w, s32 idx, s32 dflt);   // (i[0] 180: the frames of life left from which an item blinks)
