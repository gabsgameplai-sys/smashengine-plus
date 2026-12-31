// trophy.h — trophies of every game that has them (Melee, Brawl, Smash 4): a list, their text, and the model on its
// stand, for a gallery in our app (a bonus feature; research/trophies.md).
//
// The data is the user's own: each game's provider reads its trophies from that game's image (gamedata.h) through
// the game's own importer and model code; extracted assets may be committed in the repo, the text and models are read at
// run time (cached through sm_cache like other imports). One provider per game registers itself; the gallery and the
// `--trophy GAME:ID` viewer ask the registry and draw through the provider, so they never know a game's format.
//
// Presentation only: trophies are not sim state and nothing here runs inside a match.
#pragma once
#include "manifest.h"
#include "sm_types.h"

#define TROPHY_ID_MAX 48
#define TROPHY_NAME_MAX 96
#define TROPHY_SERIES_MAX 64
#define TROPHY_DESC_MAX 1536

typedef struct TrophyInfo {
    char id[TROPHY_ID_MAX];           // stable within its game: the game's own file or entry name ("TyMario", "Achamo")
    char name[TROPHY_NAME_MAX];       // the display name, from the game's text (UTF-8); "" if the game has none
    char series[TROPHY_SERIES_MAX];   // the franchise / series line, if the game gives one
    char desc[TROPHY_DESC_MAX];       // the description text (UTF-8), "" if not read yet
    s32 game;                         // ManifestGame
} TrophyInfo;

// What the viewer hands a provider to draw one trophy: the camera, and the turntable angle about the trophy's up axis.
typedef struct TrophyView {
    f32 view[16], proj[16];   // column-major, the renderer's convention (engine/render)
    f32 yaw;                  // radians, applied to the trophy and its stand together
    f32 fit;                  // the provider scales the trophy so its height is `fit` world units (0: the game's own size)
    bool stand;               // draw the game's stand / base under it
} TrophyView;

typedef struct TrophyProvider {
    s32 game;                                                       // ManifestGame
    void *ctx;                                                      // the provider's own state
    // The trophies the opened image has (0 if the game isn't open or has none). Cheap: no model loading.
    int (*count)(void *ctx);
    bool (*info)(void *ctx, int index, TrophyInfo *out);
    // Prepare trophy `index` for drawing (load / upload its model, may take a while; false: it can't be drawn) and draw it.
    // Both run on the render thread with a current GL context (engine/frontend/app).
    bool (*load)(void *ctx, int index);
    void (*draw)(void *ctx, int index, const TrophyView *v);
    void (*unload)(void *ctx, int index);                           // free what load made (optional: NULL)
} TrophyProvider;

// The registry: providers register once at start-up (one per game; a second one for a game replaces the first).
void trophy_register(const TrophyProvider *p);
const TrophyProvider *trophy_provider(s32 game);   // NULL if no provider for that game
int trophy_count(s32 game);                         // 0 without a provider
bool trophy_info(s32 game, int index, TrophyInfo *out);
int trophy_find(s32 game, const char *id);          // the index of the trophy with that id, or -1
