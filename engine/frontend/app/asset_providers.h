// asset_providers.h — the games' asset providers (asset.h), registered once at start-up by the app (after the trophy
// providers: asset_register_trophies wraps those).
#pragma once

void asset_melee_register(void);   // asset_melee.c
void asset_brawl_register(void);   // asset_brawl.c
void asset_sm4sh_register(void);   // asset_sm4sh.c (a no-op without the Smash 4 importer)
void asset_ult_register(void);     // asset_ult.c
// Ultimate's effect replay (asset_ult.c), for assetshot's --test-effects / --measure: the last replay's draw list (vertices, ops), and an
// effect's measured replay (its length, its fully formed frame, endless) once loaded.
#include <stdbool.h>
#include "sm_types.h"
void asset_ult_fx_last(u32 *verts, u32 *ops);
void asset_ult_fx_measured(const char *id, u32 *frames, u32 *peak, bool *endless);
