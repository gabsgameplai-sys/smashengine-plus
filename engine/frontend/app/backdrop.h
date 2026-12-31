// backdrop.h — the games' own menu backdrops, drawn from the user's files: SSB64's character-select stone wallpaper,
// Melee's main-menu backdrop, Brawl's character-select backdrop, the flame backdrops Smash 4 and Ultimate draw inside
// their character-select grid, Ultimate's Smash-mode triangles; and the trophy rains (backdrop_trophy_rain.c: a game's trophies falling, through its trophy
// provider, trophy.h).
//
// Graphics code only: each backdrop reads its models / textures / animations / shader constants from the game's
// image at run time (through that game's importer, cached with sm_cache; extracted assets may also be committed in the repo) and
// reproduces the game's own draw calls. How the menus use them (themes, presets, where the grid sits) is the UI's
// business, not this file's: a caller creates one, steps it, and draws it into a rectangle.
//
// Presentation only, render thread: a current GL context, or (SDL_GPU) a render pass open. Each backdrop is its own .c under
// engine/frontend/app/ (backdrop_<game>_<name>.c) and adds itself to kBackdrops in backdrop.c; tools/backdropshot renders frames
// headless ($SM_GFX=gpu for SDL_GPU).
#pragma once
#include "sm_types.h"

typedef struct Backdrop Backdrop;   // a backdrop's own state (opaque)

// A colour look over a backdrop's own picture (a night variant of a light one; css_bg's `bd_*` parameters). on false: the
// picture as the game draws it. Local presentation. How each backdrop applies it is its own:
//  - Brawl's character select (backdrop_brawl_css.c): a dark mode made per material. The field becomes `base`; every shape's colour c
//    becomes base + ink * 0.45 * lum(c)^gain, so the shapes keep their own shading (highlights lighter, shadows darker) on the dark field.
//  - Ultimate's Smash triangles (backdrop_ult_smash.c): its own, see there.
typedef struct BackdropLook {
    bool on;
    f32 base[3], ink[3], gain;   // gain 1..4 (Brawl: the shading's contrast)
} BackdropLook;

// Brawl's character-select backdrop settings (css_bg's `bb_*` parameters), over the look above; all-default = the picture as it was.
// Parts: 0 the field, 1 the floor plane and discs, 2 the outline frames and inner ring, 3 the gold ring, small ovals and glass boxes (see backdrop_brawl_css.c). Local presentation.
typedef struct BackdropBrawl {
    f32 glow;                // the dark look's shape glow (0.45)
    f32 tint[4][3];          // per part: colour the part's ink is multiplied by (1,1,1)
    f32 mul[4];              // per part: brightness (1; the dark look's glow, the light look's colour)
    f32 gain[4];             // per part: the shading contrast, 0 = bd_gain (dark look only)
    f32 alpha[4];            // per part: opacity multiplier (1)
    f32 outline;             // lift of the glass boxes' faint outlines and streaks (0)
    f32 speed;               // the ring's turning, 1 = the game's
    f32 zoom, pan[2];        // the camera: 1 = the game's field of view; its shift in scene units (0)
} BackdropBrawl;

typedef struct BackdropDesc {
    const char *id;            // "ssb64:css", "melee:menu", "brawl:css", "sm4sh:css_flame", "ultimate:css_flame",
                               // "ultimate:smash_tri"
    s32 game;                  // ManifestGame
    const char *title;         // a short human name
    // Create from the game's opened image (gamedata.h); NULL with a message in err if the data isn't there.
    Backdrop *(*create)(char *err, size_t errlen);
    // Advance to time t (seconds since create; the game's own 60 Hz frame = t * 60). Deterministic: the same t
    // gives the same picture, so frames can be compared against the game's tick by tick.
    void (*step)(Backdrop *b, f64 t);
    // Draw into the viewport (x, y, w, h in pixels of the current target), the backdrop filling it as the game
    // fills its screen (aspect handled by the backdrop: the game's 4:3 or 16:9 framing, cropped or letterboxed).
    // `mask`: optional, for the grid-inside flames: a caller-drawn stencil value the backdrop draws only where set
    // (0: everywhere). The game's own mask (the grid's cells) can be reproduced by the backdrop itself when asked
    // through `own_mask`.
    void (*draw)(Backdrop *b, s32 x, s32 y, s32 w, s32 h, u8 mask, bool own_mask);
    void (*destroy)(Backdrop *b);
} BackdropDesc;

int backdrop_count(void);
const BackdropDesc *backdrop_at(int i);
const BackdropDesc *backdrop_find(const char *id);   // NULL if unknown
// Give a backdrop a colour look before a draw (the ones that take one: "brawl:css", "ultimate:smash_tri" (its red re-coloured to `ink`); any other ignores it). Kept until set again.
void backdrop_set_look(const BackdropDesc *d, Backdrop *b, const BackdropLook *look);
void backdrop_brawl_defaults(BackdropBrawl *s);   // the game's own picture
// Brawl's character select's settings (BackdropBrawl); any other backdrop ignores them. Kept until set again.
void backdrop_set_brawl(const BackdropDesc *d, Backdrop *b, const BackdropBrawl *s);
// Ultimate's whole select backdrop ("ultimate:css"): whether it draws the mode bar across the top and the dark band behind the grid
// (the game's picture: on). Any other backdrop ignores it. Kept until set again.
void backdrop_set_ult_band(const BackdropDesc *d, Backdrop *b, bool band);

// Shared with the other Melee scenes the app draws (readygo_melee.c): a Melee scene's lights (melee_lights_load) as the
// mesh pass's: an ambient only if it is diffuse, point and spot lights at their places with their attenuation, an
// infinite one as its direction; a light neither diffuse nor specular is left out.
struct MeleeLight;
struct MeshView;
void backdrop_melee_lights(const struct MeleeLight *lights, u32 n, struct MeshView *v);
