// gfx_dialect.h — the GL-style GLSL to Vulkan-style GLSL rewrite the SDL_GPU backend needs (docs/sdl_gpu_spike.md Q3).
//
// The engine writes one GLSL body per program in the GL 3.3 dialect: a VERTEX / FRAGMENT split by #ifdef, loose
// `uniform` declarations, unlocated `in` / `out`. glslang's Vulkan target and SDL_GPU want resources in descriptor
// sets and varyings with locations. This module does that mechanically on the text AFTER glslang's preprocessor has
// resolved the #ifdefs (so each stage's source is plain declarations and functions):
//
//   uniform <type> a, b[8];            ->  members of one block per stage:
//                                          layout(std140, set = 1|3, binding = 0) uniform Params { <type> a; <type> b[8]; };
//   uniform sampler2D x;               ->  layout(set = 0|2, binding = n) uniform sampler2D x;   (n in declaration order;
//                                          a sampler array takes one binding per element)
//   [flat|smooth] in|out <type> a, b;  ->  one `layout(location = n) ...` declaration per name. Vertex inputs and
//                                          fragment outputs number in declaration order; vertex outputs likewise; a fragment
//                                          input takes the location of the vertex output of the same NAME (so the two stages
//                                          may declare their varyings in different order or subsets); locations the source
//                                          fixed itself (`layout(location = n)`) are skipped by the automatic ones.
//
// Sets are SDL_GPU's: vertex samplers 0, vertex uniforms 1, fragment samplers 2, fragment uniforms 3.
// Everything else (functions, consts, constant arrays, texelFetch, derivatives, discard) passes through. A pure
// string transform with no dependencies: unit-tested on its own (render/gputests/dialect.c).
#pragma once
#include <stdbool.h>

// Bumped when the rewrite's output changes for the same input: part of the shader cache key.
#define GFX_DIALECT_VERSION 2

#define GFX_DIALECT_MAX 48
#define GFX_DIALECT_NAME 48

typedef struct GfxDialectInfo {
    int nsamplers;                                     // samplers in binding order (an array's base name once)
    char sampler_name[GFX_DIALECT_MAX][GFX_DIALECT_NAME];
    int sampler_binding[GFX_DIALECT_MAX];
    int nvaryings;                                     // this stage's located `out` (vertex) / `in` (fragment) variables
    char varying_name[GFX_DIALECT_MAX][GFX_DIALECT_NAME];
    int varying_location[GFX_DIALECT_MAX];
    int nuniforms;                                     // members moved into the block
    char error[200];                                   // set when the rewrite fails
} GfxDialectInfo;

// Rewrite one stage. `pre`: the stage's preprocessed source (with #version etc.). `fragment`: which stage.
// `vs`: for a fragment stage, the vertex stage's info (to match varyings by name); NULL for a vertex stage.
// Returns malloc'd text (free()), or NULL with out->error set.
char *gfx_dialect_rewrite(const char *pre, bool fragment, const GfxDialectInfo *vs, GfxDialectInfo *out);
