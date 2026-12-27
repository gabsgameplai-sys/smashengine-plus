// sm4sh_fighter.h — everything the importer reads for one fighter, loaded together:
//   param/fighter/fighter_param.bin              (all kinds; this fighter's entry)
//   param/fighter/fighter_param_vl_<name>.bin    (per-motion table + move-specific groups)
//   fighter/<name>/script/animcmd/body/{motion.mtable, game.bin, effect.bin, sound.bin, expression.bin}
//   fighter/common/script/animcmd/{game,effect,sound,expression}.bin  (scripts fighters CALL)
//   fighter/<name>/motion/body/main.pac          (animations)
//   fighter/<name>/model/body/c00/model.vbn      (skeleton)
#pragma once
#include "sm4sh_anim.h"
#include "sm4sh_fs.h"
#include "sm4sh_motion.h"
#include "sm4sh_param.h"
#include "sm4sh_script.h"

enum { SM4SH_ACMD_GAME, SM4SH_ACMD_EFFECT, SM4SH_ACMD_SOUND, SM4SH_ACMD_EXPRESSION, SM4SH_ACMD_NCAT };
extern const char *const kSm4shAcmdCategory[SM4SH_ACMD_NCAT];

typedef struct Sm4shKinds Sm4shKinds;

typedef struct Sm4shFighter {
    int kind;
    const char *name;
    const Sm4shKinds *kinds;     // the build's kind table (sm4sh_fighters.h)
    Sm4shParams fp;              // fighter_param.bin (all kinds)
    Sm4shParams vl;              // fighter_param_vl_<name>.bin (may be empty)
    bool have_vl;
    u8 *jtb_bytes;               // model/body/c00/model.jtb: joint numbers -> VBN joints (may be NULL)
    u32 jtb_size;
    u8 *ik_bytes;                // model/body/c00/model.ik: the legs' IK chains (may be NULL)
    u32 ik_size;
    u8 *mtable_bytes, *pac_bytes, *vbn_bytes, *acmd_bytes[SM4SH_ACMD_NCAT], *common_bytes[SM4SH_ACMD_NCAT];
    u32 mtable_size, pac_size, vbn_size, acmd_size[SM4SH_ACMD_NCAT], common_size[SM4SH_ACMD_NCAT];
    Sm4shPack pac;
    Sm4shAcmdFile acmd[SM4SH_ACMD_NCAT];
    bool have_acmd[SM4SH_ACMD_NCAT];
    Sm4shAcmdFile common[SM4SH_ACMD_NCAT];   // fighter/common/script/animcmd/<cat>.bin
    bool have_common[SM4SH_ACMD_NCAT];
    Sm4shSkeleton skel;
    bool have_skel;
    Sm4shMotionSet motions;
    // part animation packs beside main.pac (<name>pt1, lhand, rhand, ...: claim sm4sh.anim.parts)
    u32 nparts;
    u8 *part_bytes[16];
    Sm4shPack part[16];
    // the entrance's animations (motion/bodyentry/main.pac: EntryR, EntryL; its own part packs are among part[])
    u8 *entry_bytes;
    Sm4shPack entry_pac;
    bool have_entry;
    u8 *vl_rows;                 // vl group 0 as bytes (6 per motion)
    // Kirby's copies: motion/<fighter>body/main.pac (and its kirbypt1 / kirbypt2 part packs) animate the motions
    // "<Fighter><Name>" (FoxSpecialNStart, kind 799; claim sm4sh.kirby.copy-motions); a motion's pack n is copy[n - 1]
    u32 ncopy;
    struct Sm4shCopyPack {
        char kind[24];           // the copied fighter's folder ("fox")
        u8 *bytes, *part_bytes[2];
        Sm4shPack pac, part[2];
        u32 nparts;
    } *copy;
    char err[256];
} Sm4shFighter;

// The archive's kind table (from fighter_param.bin's entry count), NULL if unreadable/unknown.
const Sm4shKinds *sm4sh_fs_kinds(Sm4shFs *fs);
// Load by folder name ("mario"). False (with f->err) if a required file is missing.
bool sm4sh_fighter_load(Sm4shFs *fs, const char *name, Sm4shFighter *f);
void sm4sh_fighter_free(Sm4shFighter *f);
// This fighter's fighter_param.bin value at field k (NULL if out of range).
const Sm4shParamValue *sm4sh_fighter_param(const Sm4shFighter *f, u32 field);
f32 sm4sh_fighter_paramf(const Sm4shFighter *f, u32 field);
// A script of category cat (SM4SH_ACMD_*) by hash, with calls resolved into the common file.
const Script *sm4sh_fighter_script(const Sm4shFighter *f, int cat, u32 hash, const char *name, Sm4shScriptDiag *diag);
// Clip for a motion kind (NULL if it has no animation). Free with sm4sh_clip_free.
const Clip *sm4sh_fighter_clip(const Sm4shFighter *f, u32 kind, Sm4shClipInfo *info);
