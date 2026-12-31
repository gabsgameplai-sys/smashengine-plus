// sm_imagepath.h — where tests and developer tools find the user's own game data when no flag names it.
//
// Each game has an environment variable; it wins when set and non-empty. Otherwise, when
// $SM_GAMEDATA_DIR names a folder, the game's conventional file name inside it (Brawl: its extracted
// folder under $SM_CACHE_DIR). With neither, "" (opening it fails, and a test without its data skips).
// There is no compiled-in location. The app resolves images through gamedata.h (--rom, --iso, ...,
// the per-game variables, the game library) and never through this folder convention.
// Game data is the user's own already-extracted files; extracted assets may be committed in the repo.
#pragma once
#include <stdio.h>
#include <stdlib.h>

#define SM_IMAGE_NAME_SSB64 "smash_64.z64"
#define SM_IMAGE_NAME_MELEE "melee_usa.iso"
#define SM_IMAGE_NAME_SM4SH "smash_wiiu_dlc.wua"
#define SM_IMAGE_NAME_ULT "ultimate_work/romfs_patched/data.arc"
#define SM_IMAGE_NAME_BRAWL "brawl_extract"   // an extracted game folder, under $SM_CACHE_DIR

// $env when set and non-empty, else "$base_env/name" when base_env is set, else "". The result for a
// given slot (0..5) stays valid until the next call with that slot.
static inline const char *sm_image_path(int slot, const char *env, const char *base_env, const char *name)
{
    static char buf[6][1024];
    const char *v = getenv(env);
    if (v && *v) return v;
    const char *b = base_env ? getenv(base_env) : NULL;
    if (!b || !*b) return "";
    if (!name) return b;
    snprintf(buf[slot], sizeof buf[slot], "%s/%s", b, name);
    return buf[slot];
}

#define SM_IMAGE_DIR() sm_image_path(0, "SM_GAMEDATA_DIR", NULL, NULL)   // the folder holding the images ("" if unset)
#define SM_IMAGE_SSB64() sm_image_path(1, "SSB64_ROM", "SM_GAMEDATA_DIR", SM_IMAGE_NAME_SSB64)
#define SM_IMAGE_MELEE() sm_image_path(2, "MELEE_ISO", "SM_GAMEDATA_DIR", SM_IMAGE_NAME_MELEE)
#define SM_IMAGE_BRAWL() sm_image_path(3, "BRAWL_ISO", "SM_CACHE_DIR", SM_IMAGE_NAME_BRAWL)
#define SM_IMAGE_SM4SH() sm_image_path(4, "SM4SH_WUA", "SM_GAMEDATA_DIR", SM_IMAGE_NAME_SM4SH)
#define SM_IMAGE_ULT() sm_image_path(5, "ULT_ARC", "SM_GAMEDATA_DIR", SM_IMAGE_NAME_ULT)
