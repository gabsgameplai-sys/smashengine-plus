// brawl_files.h — locate a fighter's animation BRRES and skeleton on the disc (or a variant's overlay).
#pragma once
#include "brawl_anim.h"
#include "brawl_arc.h"
#include "brawl_brres.h"
#include "brawl_disc.h"
#include "brawl_fighters.h"

// The "AnmChr(NW4R)" BRRES of Fit<Name>MotionEtc.pac (the Fit<Name>Motion ARC inside it) or
// Fit<Name>Motion.pac: of all BRRES children (nested one ARC deep) the one with the most CHR0s
// (the Etc half also has a few article animations). Owns its buffers.
typedef struct BrawlMotionFile {
    char path[256];
    u8 *file, *inner_owned;
    BrawlArc outer, inner;
    BrawlBres bres;
} BrawlMotionFile;

bool brawl_motion_open(const BrawlFs *fs, const BrawlFighterFiles *ff, BrawlMotionFile *out);
void brawl_motion_close(BrawlMotionFile *m);
// The CHR0 named `anim` (a subaction's animation name), or NULL.
const u8 *brawl_motion_chr0(const BrawlMotionFile *m, const char *anim, u32 *size);

// The skeleton of costume 00 (Fit<Name>00.pac, else .pcs): the first MDL0 of the ARC's first
// model BRRES.
bool brawl_fighter_skeleton(const BrawlFs *fs, const BrawlFighterFiles *ff, BrawlSkeleton *out, char *path,
                            size_t pathlen);

// An article's model and animations (brawl_article.c): the Etc half of Fit<Name>MotionEtc.pac (the ARC
// "Fit<Name>Etc", or Fit<Pac>Etc.pac on its own) holds each article's files under the ARC group its moveset id
// names: a model-data BRRES (type 2: its MDL0) and an animation BRRES (type 4: its CHR0s, one per motion kind in
// order). Pikachu: group 1 WpnPikachuDengekidama (Thunder Jolt), 2 WpnPikachuDengeki (its run along the floor),
// 3 WpnPikachuKaminari (Thunder's bolt). Claim brawl.fmt.article-files. Owns its buffers.
#define BRAWL_ART_ANIMS 64   // (Olimar's Pikmin have 59 motions, one animation file each in costume 00's group 1)
typedef struct BrawlArtFiles {
    u8 *file, *etc_owned, *model_owned, *anim_owned;
    BrawlArc outer, etc;
    BrawlBres model, anim;
    bool have_model, have_anim;
    // an article held in the costume file (F.L.U.D.D.: Fit<Pac>00.pac, group 3): one animation BRRES per motion kind, by index
    // (also a group of several one-CHR0 animation files in the Etc ARC: Zero Suit Samus's whip, anims[index])
    BrawlBres anims[BRAWL_ART_ANIMS];
    u8 *anims_owned[BRAWL_ART_ANIMS];
    bool have_anims[BRAWL_ART_ANIMS];
} BrawlArtFiles;
// the group number that names an item's own files rather than an Etc group (Link's Remote Bomb)
#define BRAWL_ART_GROUP_ITEM 250
#define BRAWL_ART_GROUP_ITEM2 248    // a fighter's second item file (Diddy Kong's Banana Peel: ItmBananaBrres in item/ItmCommonBrres.pac)
// the three uncommon items of Peach's Vegetable (brawl_art_items.c): children of item/ItmCommonBrres.pac whoever's article list names them
#define BRAWL_ART_GROUP_ITEM_SATURN 247     // ItmDoseisanBrres (Mr. Saturn, itKind 19)
#define BRAWL_ART_GROUP_ITEM_BOMBHEI 246    // ItmBombheiBrres (the Bob-omb, itKind 6)
#define BRAWL_ART_GROUP_ITEM_SWORD 245      // ItmBeamSwordBrres (the Beam Sword, itKind 4)
#define BRAWL_ART_GROUP_ITEM_FOOD 244       // ItmTabemonoBrres (food, itKind 64: one picture model, its PAT0 picks the variation; brawl_art_food.c)
#define BRAWL_ART_GROUP_FLOWER 249   // the flower item (ItmRipStickFlowerBrres in item/ItmCommonBrres.pac; brawl_damage.c brawl_flower_prop)
bool brawl_art_files_open(const BrawlFs *fs, const BrawlFighterFiles *ff, int group, BrawlArtFiles *out);
// Just the Etc ARC (out->etc, its children by BrawlArc), for what lives in it besides the articles (the secondary
// motion's Havok files, brawl_hair.h). Close with brawl_art_files_close.
bool brawl_etc_open(const BrawlFs *fs, const BrawlFighterFiles *ff, BrawlArtFiles *out);
// The same from costume 00's file (Fit<Pac>00.pac: its model-data child of that group and its animation children by index).
bool brawl_art_files_open_costume(const BrawlFs *fs, const BrawlFighterFiles *ff, int group, BrawlArtFiles *out);
void brawl_art_files_close(BrawlArtFiles *f);
// A mod fighter (Project REX) is offered only when its moveset file (Fit<Pac>.pac) is actually present
// in the mod's image; vanilla fighters are always present when the disc is.
bool brawl_fighter_available(const BrawlFighterFiles *ff);

