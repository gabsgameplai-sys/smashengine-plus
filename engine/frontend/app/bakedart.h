// bakedart.h — the select screen's baked portraits at run time (import/bakeport.h, research/ui/baked_portraits.md):
// a fighter's bake read from the import cache and composited on the GPU (a theme's recolour per region, the light
// from the normals and occlusion) whenever the theme or the light changes, never per frame. The select screen shows
// it in place of the official art when the portrait style is "baked" (the default: settings, --portrait-style); a
// fighter without a bake keeps its official art.
//
// Start-up: the finished pictures are kept between runs in the import cache (import/bakecells.h, the cell cache), read
// at start (bakedart_preload) and shown from the select screen's first frame; what isn't there (a new look, theme, crop
// or bake) is composited, the bakes read and decoded on worker threads, and kept for the next run.
//
// GPU memory: only composited results stay on the GPU. The bake's layers are read from the cache, uploaded into
// shared scratch textures, composited, and downsampled into a cell texture (BAKEDART_CELL_W x _H, every cell shown)
// and, for the few full portraits on screen (the players' hexagons), a BAKEDART_FULL square; both premultiplied with
// mipmaps. A light or theme change composites again from the cache, keeping the old picture until the new is ready.
//
// Local presentation only: nothing here enters the session, the menus or netplay. GL must be current.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "sm_types.h"

struct SkRule;
struct SessionContent;

enum { PORTRAIT_STYLE_OFFICIAL, PORTRAIT_STYLE_BAKED, PORTRAIT_STYLE_COUNT };
extern const char *const kPortraitStyleNames[PORTRAIT_STYLE_COUNT];   // "official", "baked"

#define BAKEDART_CELL_W 256   // (was 160 x 152: a cell under the lens shows x1.6, and the bakes now hold the pixels)
#define BAKEDART_CELL_H 244
#define BAKEDART_FULL 512

typedef struct BakedTex {
    uintptr_t tex;             // GL texture name, or (gpu backend) an SDL_GPUTexture pointer: premultiplied sRGB, rows top first
    bool premul;               // (always: the draw unpremultiplies)
    u32 w, h;
    f32 cell[4];               // the cell's crop (u0, v0, u1, v1) in the picture (a cell's: all of it, unless a margin was composited round it)
    uintptr_t pop;             // a cell's pop-out (bakeport.h popout): the figure's pop-out parts alone, premultiplied, over the same
                               // window as tex (cell its crop in it too); 0 none
    f32 pop_rect[4];           // what the pop-out's picture covers in it (u0, v0, u1, v1, with a margin): nothing is drawn past it
    f32 window[4];             // a cell's: the part of the bake its pictures hold (x0, y0, x1, y1, normalized in the bake's square)
    f32 body[4];               // the silhouette's box with a margin (u0, v0, u1, v1)
    f32 view[16], proj[16];    // the bake's camera (proj for a square), for the 3D panel's take-over
    char pose[96];
    char motion[48], face[48];  // the bake's pose (data/css/portrait_bake.toml), for the 3D panel to start from
    f32 frame, face_frame, yaw;
    // the bake's own rects (normalized in its square), what bakeport_cell_rect crops from: the pose studio's crop editor
    u32 bake_w, bake_h;
    f32 bake_head[4], bake_body[4];
    f32 bake_feet_x;           // the feet's middle (BakePortrait.feet_x; < 0 none): the player's frame (bake_player_frame)
    u8 head_method;            // BAKE_HEAD_*
} BakedTex;

typedef struct BakedArtStats {
    s32 entries, cells, fulls, missing, pending;
    size_t gpu_bytes;          // the composites kept (cells and full portraits, mipmaps included)
    size_t scratch_bytes;      // the shared scratch (the layers and the full-size composite)
    size_t kept_bytes;         // decoded layers kept in memory (bakedart_keep_layers)
    s32 cache_entries;         // the cell cache's pictures (bakecells.h) and their compressed bytes
    size_t cache_bytes;
} BakedArtStats;

bool bakedart_init(void);
// The gpu backend's programs and pipelines built ahead (no-op on gl): the select screen's init calls it so the first frame compiles nothing.
void bakedart_warm(void);
// The cell cache (import/bakecells.h: the finished pictures of earlier runs) read and inflated on a thread of its own,
// from the app's start (after --cache-dir), so the select screen's first frame has them; bakedart_init joins it.
void bakedart_preload(void);
// The parameters file bakedart_init reads (default <data>/css/portrait_bake.toml; main.c's --bake-spec FILE).
void bakedart_set_path(const char *path);
void bakedart_shutdown(void);
// The light preset (bakeport.h BAKE_LIGHT_*); every portrait composites again.
void bakedart_set_light(s32 preset);
// The game-lit composite (BAKE_LIGHT_GAME, the default): game's reference light (models_game_light; NULL: the studio rig
// for that game). Its look is the current game look (meshlook.h); a change of either composites that game's portraits
// again (no re-bake: the cached layers relit).
struct GameLight;
void bakedart_set_game_light(s32 game, const struct GameLight *l);
// The light the players' stills (the full portraits the live 3D panel takes over from) are composited in: the live panel's own, a game's
// stand-in (models_game_light_standin), whatever the cells' light preset or the room's theme and background are. NULL: the cells' light.
void bakedart_set_still_light(s32 game, const struct GameLight *l);
// The room theme's costume rules (skinlabel.h SkRule), for the themed portraits; gen changes when they do.
void bakedart_set_rules(const struct SkRule *rules, s32 n, u64 gen);
// The session content the costumes resolve against NULL: the games'
// own costumes only.
void bakedart_set_content(const struct SessionContent *c);
// Once a frame: a time budget of cache reads and composites.
void bakedart_frame(void);
// Portraits asked for that weren't ready yet (put off to a later frame): screenshots wait for 0.
s32 bakedart_pending(void);
// A fighter's baked portrait (game, kind, costume; id: its manifest id, for data/css/portrait_bake.toml). themed:
// costume 0 under the theme's rules. False while it first loads, and when there is no bake (the official art then).
// bakedart_get: the full portrait (BAKEDART_FULL square; cell and body are rects in it); bakedart_get_cell: the cell
// alone (its crop already applied: cell = 0, 0, 1, 1).
bool bakedart_get(s32 game, s32 kind, s32 costume, const char *id, bool themed, BakedTex *out);
// The same, saying why there's no picture: BAKEDART_WAIT, it's being made (the select screen shows a neutral
// placeholder, never the official art it would replace); BAKEDART_NONE, there is no bake (the official art). out may be
// NULL (the state alone).
enum { BAKEDART_NONE, BAKEDART_WAIT, BAKEDART_READY };
s32 bakedart_full(s32 game, s32 kind, s32 costume, const char *id, bool themed, BakedTex *out);
s32 bakedart_cell(s32 game, s32 kind, s32 costume, const char *id, bool themed, BakedTex *out);
// A full portrait asked for ahead (the select screen: the costumes either side of a player's, while it rests on a fighter), so a costume
// cycle finds it made: as bakedart_full, but the ask neither raises the frame's composite budget nor counts as pending.
void bakedart_prefetch_full(s32 game, s32 kind, s32 costume, const char *id, bool themed);
// The full picture of the bake the grid cell is cropped from: the cell's own render (bakeport.h bake_spec_cell, a `cell_*` key set), else
// the still's (bakedart_full). The pose studio's cell previews and its cell-bodies mode crop from it.
s32 bakedart_full_cell(s32 game, s32 kind, s32 costume, const char *id, bool themed, BakedTex *out);
// The relative-scale bake's full picture (bakeport.h "the relative-scale bakes", portraitbake --relative; the train_rel
// theme): a BAKE_REL_RES square through the roster's one camera, the feet on row BAKE_REL_GROUND, the roster's biggest
// fighter BAKE_REL_FILL of its height. BAKEDART_NONE when portraitbake --relative hasn't made it.
s32 bakedart_full_rel(s32 game, s32 kind, s32 costume, const char *id, bool themed, BakedTex *out);
// Whether a GL texture is one of the baked portraits'.
bool bakedart_is_tex(uintptr_t tex);
// The parameters (data/css/portrait_bake.toml) a fighter's costume resolves to (bakeport.h bake_spec_resolve), for the
// live panel's sequence (bakeseq.h). False before bakedart_init.
struct BakeSpec;
struct BakeSpecs;
bool bakedart_spec(s32 game, const char *id, s32 costume, struct BakeSpec *out);
// The same, read in place (no copy: valid until the next bakedart call on this thread).
const struct BakeSpec *bakedart_spec_ref(s32 game, const char *id, s32 costume);
// The pose studio's working parameters in place of the file's: a portrait whose bake key changed (a camera, a pose) is
// asked for again, one whose crop changed (zoom, offset, anchor, head, the globals' crop_*) is cropped again from the
// same bake, its old cell shown meanwhile; and a fighter's portraits forgotten (re-baked: read again).
void bakedart_set_specs(const struct BakeSpecs *s);
void bakedart_forget(s32 game, s32 kind);
// Every entry of a game (-1: every game) forgotten, its pictures out of the cell cache: the storage page deleted that game's bakes
// (storage.h), so nothing shows or reads what was deleted; the cells are asked for again (the official art until their bakes return).
void bakedart_forget_game(s32 game);
// Every portrait forgotten and the parameters file read again (the bakes changed: read again when next asked).
void bakedart_stats(BakedArtStats *s);
// The main thread's time in the portraits' work since start (ns: the cell cache's uploads and the composites' GPU submits), for the
// performance overlay (perfhud.h), which charges each frame its growth.
u64 bakedart_main_ns(void);
// The look's composite-time keys (css/look.h: [bake], [grade], the cell's backdrop): a change composites every portrait
// again from the cache (no re-bake). NULL: the default look.
struct CssLook;
void bakedart_set_look(const struct CssLook *l);
// The look studio's: a frame's time budget for cache reads and composites (ms; 0 the default 6), and the decoded
// layers kept in memory up to this many bytes (0: none, the default) so a look change composites without reading
// the cache again.
void bakedart_set_budget_ms(f32 ms);
void bakedart_keep_layers(size_t bytes);
// How many full portraits stay on the GPU at once (0: the default 16, the players' hexagons and their costumes either side; the look studio's lineup shows
// every one of the twelve).
void bakedart_set_full_max(s32 n);
