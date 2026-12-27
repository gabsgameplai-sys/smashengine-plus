// brawl_adventure.h — the Subspace Emissary's level placement data (research/brawl/subspace.md §11): what each level file's BLOC
// records place (the gimmicks, their models and positions, the doors and where they lead, the enemy generators), and the step-jump
// tables (ADSJ) that join the sub-levels. GL-free and sim-free: the asset catalogue (brawl_assets.c) and `brawltool GAME adventure`
// read it; nothing here runs in a match.
//
// Where (read from the user's own files): a level file stage/adventure/<LLSSPP>[a-c].pac is an ARC whose child 1 is the level's
// archive. Its type-2 children are the models by "model data index" (0 the terrain, 2 respawn points, 9 the step-jump points, 100 on
// the gimmicks), and its type-1 children 5, 7 and 8 are BLOCs (sora_adv_stage.rel m40:2b6c reads gfArchive::getData(arc, 1, 5 / 7 / 8)):
//   5  the gimmicks: one block per record type, each made by its own create function (the dispatcher m40:38c0)
//   7  triggers and the enemy generators: GET1 area triggers, GET2 camera triggers, GEG1 generators (with their EPBM / EPSP blocks)
//   8  sounds: GSND, GASD
// child 10 is ADPM (level parameters, not decoded). The step-jump tables are adventure_common.arc's child 3 ("jump"): type-1 child
// <level number> is an ADSJ (m40:75f0 reads it by the stage parameter's level byte).
//
// BLOC (read): "BLOC", u32 n, u32 (0x80), u32 0, u32 offset[n] from the BLOC's start, each to a block: char tag[4], u32 count,
// u32 offset[count] from the block's start, each to a record of the tag's fixed size. stDataMultiContainer::searchContainer(tag, i)
// finds the i-th block of a tag (a BLOC may hold several); getData(k) its k-th record.
//
// Each record type's layout is in kBrawlAdvTypes (brawl_adventure.c): the class its create function makes and the record bytes it
// passes as the model data index and the collision index (traced: m40:38c0's callees), and, where the class's startup (its vtable
// +0x9c) calls grGimmick::setPos / setRot with record floats, the position (traced) — else the model is drawn where its own data
// puts it (its rest pose and motion path).
#pragma once
#include "brawl_arc.h"
#include "sm_types.h"

enum { BADV_BLOC_GIMMICK = 5, BADV_BLOC_ENEMY = 7, BADV_BLOC_SOUND = 8 };   // the level archive's type-1 child index of each BLOC
enum { BADV_EV_TRACED, BADV_EV_INFERRED };

// A record type (one per BLOC tag the game knows: sora_adv_stage.rel's tag table, 75 entries).
typedef struct BrawlAdvType {
    char tag[5];
    const char *cls;        // the class its create function makes ("grAdventureDoor"), or what reads it ("stTrigger::setAreaTrigger")
    const char *role;       // short role for the browser ("door", "item box", "enemy generator", ...)
    const char *cat;        // the asset catalogue's category (brawl_assets.c kCats): object, platform, moving, hazard, logic, ...
    u16 size;               // the record's size (every record of the tag on a US disc has it); 0 unknown
    s16 model, coll;        // byte offset of the model data index / collision index the create function passes; -1 none
    s16 pos, rot;           // byte offset of the f32 x, y the startup's setPos takes / the f32 z rotation (degrees) its setRot takes; -1
    s16 path;               // byte offset of a motion path model index (0xFF none), -1 none
    u8 model_ev, pos_ev, path_ev;   // BADV_EV_* of each
    const char *ref;        // the code it is read from ("m40:d074 -> m40:24c94")
    s16 part;               // byte offset of a second model the record names (inferred from the data: GBLK's bricks), -1 none
    const char *part_role;
} BrawlAdvType;

const BrawlAdvType *brawl_adv_type(const char *tag);   // NULL for a tag the game does not know
u32 brawl_adv_type_count(void);
const BrawlAdvType *brawl_adv_type_at(u32 i);

// One record of a level.
typedef struct BrawlAdvRec {
    char tag[5];
    u8 bloc;                // BADV_BLOC_*
    u16 index;              // its index among the level's records of its tag (getData order over the tag's blocks)
    const u8 *data;         // the record's bytes (into BrawlAdvLevel's copies)
    u32 size;
    const BrawlAdvType *type;   // NULL for an unknown tag
    s16 model, coll, path;  // model data index / collision index / motion path model, -1 none
    s16 part;               // the type's second model (BrawlAdvType.part), -1 none
    bool has_pos;
    f32 x, y, rot;
} BrawlAdvRec;

// An enemy generator (GEG1; m40:2b6c makes a stActTriggerEnemyPop of it, m40:12278 copies it, m40:12f14 fills emCreate's parameters).
typedef struct BrawlAdvSpawn {
    u16 rec;                // index into BrawlAdvLevel.rec
    u16 kind;               // +0x1C enemy kind (the level file's child 1.<2k> is Enm<Name>; kind 23 the Primid)
    f32 x, y, z;            // +0x28 the spawn position (when no motion path moves it)
    u8 count;               // +0x66 how many it makes (its enemy slots; the trigger at +0x80 fires when all are defeated)
    u8 min_level;           // +0x65 it spawns only from this difficulty tier - 1 on (the tier 0..14 m40:126f4 computes)
    u8 facing;              // +0x67 0 or 1: picks one of two constants for emCreate's facing (inferred left / right)
    s16 path;               // +0x06 a motion path model (grGimmickMotionPath) the spawn point rides, -1 none
    f32 chance;             // +0x48 the chance per check that it spawns (randf < chance)
    f32 delay, delay_rand;  // +0x4C, +0x50 frames before an enemy appears: delay + delay_rand * randf (+ +0x54 x tier)
    f32 respawn, respawn_chance;   // +0x58 frames between spawns, +0x5C the chance each time
    u32 trigger;            // +0x7C the trigger that starts it (stTriggerMng::createTrigger(9, +0x7C)); +0x80 the one it sets when done
    u32 done;
    u16 epbm, epsp;         // +0x08 / +0x0A index of its EPBM / EPSP record (0xFFFF none): per-spawn enemy data, not decoded
} BrawlAdvSpawn;

// A door (GDOR, GDBF, GDTP, GDBS: grAdventureDoor and its kinds; m40:24c94 / m40:24e58).
typedef struct BrawlAdvDoor {
    u16 rec;
    u32 jump;               // +0x30 the step-jump id it starts (grAdventureDoor vf1c8 keeps it): ADSJ's from id
    f32 x, y;               // +0x38
} BrawlAdvDoor;

#define BADV_MAX_REC 2048
#define BADV_MAX_BLOC 4

typedef struct BrawlAdvLevel {
    u8 *bloc[BADV_MAX_BLOC];    // owned copies of the BLOC children (decompressed)
    u32 nbloc;
    BrawlAdvRec *rec;
    u32 nrec;
    BrawlAdvSpawn *spawn;
    u32 nspawn;
    BrawlAdvDoor *door;
    u32 ndoor;
    u32 unknown_tags;       // records of tags the game's table does not know (0 on a US disc)
    char enemy[64][24];     // enemy kind k's archive name in this file ("EnmKuribo"), "" when the file has none of it
} BrawlAdvLevel;

// Read a level file (the whole .pac, already parsed). False (err) when it has no BLOC data (adventure_common.arc, a menu file).
bool brawl_adv_level_open(const BrawlArc *pac, BrawlAdvLevel *l, char *err, size_t errlen);
void brawl_adv_level_free(BrawlAdvLevel *l);
// The records that use model data index m as their model, their second model or their motion path; writes up to max indices, returns
// the count.
enum { BADV_REF_MODEL, BADV_REF_PART, BADV_REF_PATH };
u32 brawl_adv_level_model_refs(const BrawlAdvLevel *l, s32 m, int how, u16 *out, u32 max);

// A step jump (ADSJ entry, 0x2C bytes): the from id is the door's or the level end's (+0x30 of GDOR; 0xLLSSPPEE: level, ?, sub-level,
// exit), to the destination (its sub-level's file is "<LL><SS><PP>.pac" when it exists) and name the destination's step-jump point
// (a node of the destination's model data 9, "stepjump": "sj_02_start").
typedef struct BrawlAdvJump {
    u32 from, to;
    u8 flags[4];            // +0x04, not decoded
    char name[33];
} BrawlAdvJump;
// Parse an ADSJ block; returns the entry count written (up to max), 0 when it is not one.
u32 brawl_adv_jumps(const u8 *d, u32 size, BrawlAdvJump *out, u32 max);
