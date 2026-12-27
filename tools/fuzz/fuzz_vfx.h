// fuzz_vfx.h — the fuzzer's headless effects (tools/fuzz/smfuzz.c, docs/FUZZ.md): the app's effect adapters fed the
// match's cosmetic events and drawn into a draw list, so the oracles can look at what would be on screen.
// Presentation only: it reads the World and the events the sim emits, and the sim never reads either back.
#pragma once
#include "sm_sim.h"
#include "vfx.h"

typedef struct FuzzVfx FuzzVfx;

// The adapters for a match of these fighters (each one's game and kind; every game among them gets its own), bound to sim `s` (its event sink), with a camera on
// (cx, cy) from `dist` away (the game's units). NULL never: a game without its data gets the house effects alone.
FuzzVfx *fuzz_vfx_create(Sim *s, const s32 *games, const s32 *kinds, s32 n, f32 cx, f32 cy, f32 dist);
void fuzz_vfx_free(FuzzVfx *f, Sim *s);
// Events reach the adapters (false while the fuzzer probes: its branches are not the match).
void fuzz_vfx_enable(FuzzVfx *f, bool on);
// Around each step of the match: the session's hooks (FSessionPresent), then one display frame.
void fuzz_vfx_step_begin(FuzzVfx *f, u64 tick);
void fuzz_vfx_step_end(FuzzVfx *f, const World *w, u64 tick);
// This frame's draw list (world-space triangles and model draws, the stage's units).
const VfxDrawList *fuzz_vfx_draw(FuzzVfx *f, const World *w);
u32 fuzz_vfx_live(const FuzzVfx *f);
// The running effect instances where the game's adapter can name them (Brawl: its instances by group id; Ultimate: by
// effect name; the others: none): what, the entity it belongs to (-1 none), its age in display frames. The names stay
// valid until the next call. Returns the count (at most `max`, 256).
typedef struct FuzzFxInst { const char *name; s32 ent; u32 age; bool follow; } FuzzFxInst;
u32 fuzz_vfx_instances(FuzzVfx *f, FuzzFxInst *out, u32 max);
