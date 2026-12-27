// ui_art.h — the synced surfaces' art (uidl.h UI_IMG_*) imported from each game's data through the
// import cache (sm_cache.h, rm_cache.h). Render-side and GPU-free (library smuiart): the app's model
// cache (models.c) uploads what this returns, and the headless cache tool (smcache prewarm) fills
// the cache with it.
//
// Each piece is keyed "<game>/art/<piece>/<a>/<b>" by the game image's fingerprint (ssb64_rom_source,
// melee_source, brawl_source, sm4sh_source, ult_source) and that importer's art version
// (SSB64/MELEE/BRAWL/SM4SH/ULT_ART_CACHE_VERSION). Smash 4's art is built with SM_HAVE_SM4SH (zlib found).
// Without a source identity (the image isn't open, or a Brawl loose-file overlay is active) a piece
// is imported directly, never cached.
#pragma once
#include "rmodel.h"

// Whether `id` names art this module imports (SSB64's only with `have_ssb64`: the ROM is open).
bool ui_art_known(u32 id, bool have_ssb64);
// Import the art `id` names into *out (zeroed first; rm_image_free it). False if unknown or it
// failed. *hit (may be NULL) says whether it came from the cache.
bool ui_art_load(u32 id, bool have_ssb64, RmImage *out, bool *hit);

// The stage select's art (uidl.h UI_IMG_STAGE, UI_IMG_STAGE_THUMB). This library knows neither the session's
// stage tables nor every game module, so whoever links them (the app: models.c) installs the builder: the
// stage `gkind` of ManifestGame `game` (-1: its Random tile's art) as `which` (rmodel.h STAGE_ART_*), straight
// sRGB. Called on an importer thread with that game's domain lock held. Unset, stage art is unknown here.
// ui_art.c fits what it returns (the close-up's at most 1024x512, the thumbnail's 256x128, scaled down in
// linear light with alpha weighting) and caches it like the other pieces ("<game>/art/stage/<gkind>/<rev>").
typedef bool (*UiArtStageBuild)(s32 game, s32 gkind, s32 which, RmImage *out);
void ui_art_set_stage_builder(UiArtStageBuild build);
// Scale `im` down in place to fit max_w x max_h (aspect kept; never up): an area average in linear light,
// weighted by alpha, back to straight sRGB. False only if memory ran out (the image is left as it was).
bool ui_art_fit(RmImage *im, u32 max_w, u32 max_h);
