// melee_colanim.h — Melee's colour animations (ColAnim: a fighter's body flashing, glowing or tinted),
// presentation side. Render-side only (library meleefx): nothing here is sim state or touches it.
//
// What the game does (ref: lb/lb_013B.c, ft/ftcolanim.c, ft/ftmaterial.c): a fighter has two
// ColorOverlay slots, x408 (persistent: damage flashes, the timed invincibility, the hit statuses) and
// x488 (state-bound: reset by a motion change without Ft_MF_SkipColAnim), each running a small script
// from PlCo.dat's table (ftLoadCommonData pData[6]: per id the script, a priority, the slot). A script
// sets a colour the model is lerped toward by its alpha (the TEV stage ftMaterial_800BF6BC adds after the
// material's own), blends it over frames, and may add a directional light (ftMaterial_800BF534,
// ftCo_09F4.c:ftCo_8009F5AC) or run fighter commands (an effect, a sound). The model shows x408's
// overlay while it runs one, else x488's (ftCo_800C0658).
//
// Here the slots are plain structs a presentation layer keeps per fighter and steps once per displayed
// frame (melee_vfx.c: from the sim's cosmetic events and what it reads off the World on display).
#pragma once
#include "sm_data.h"
#include "sm_types.h"

#define MELEE_CA_COUNT 0x7B   // FtColAnim_SpycloakStart: the common table's ids (the cloak's own aren't played)

// The table (PlCo.dat ftLoadCommonData pData[6]): `n` entries of { script, priority u8, slot u8 }.
typedef struct MeleeCaTable {
    const DataArena *a;
    DataAddr table;
} MeleeCaTable;

// One ColorOverlay (lb/types.h), the fields the scripts touch.
typedef struct MeleeCaSlot {
    s32 timer;                // x0
    s32 frames;               // x4: frames left before it ends (0: until its script ends)
    DataAddr pc;              // x8 (0: stopped)
    u32 loop_count;           // xC
    DataAddr ret[8];          // x10: the loop and call stack (return addresses and loop counts)
    s32 id;                   // x28 (0: none)
    u8 col[4];                // x2C: the colour the model is lerped toward by its alpha
    f32 colf[4], cold[4];     // x30, x40: the colour as floats and its per-frame blend
    u8 light[4];              // x50: the light's colour
    f32 lightf[4], lightd[4]; // x54, x64
    f32 rot_x, rot_yz;        // x74, x78: the light's direction (degrees)
    u8 color_on;              // x7C_color_enable
    u8 light_on;              // x7C_flag2
    u8 light_alpha;           // x7C_light_enable: the light only lights the alpha (added after the material)
    u32 group;                // the presentation's: the event that applied it (0: derived from the World)
    u8 hold;                  // ticks it waits before its first step (a start from the fighter's input phase: melee_ca_hold)
} MeleeCaSlot;

typedef struct MeleeCaFighter {
    MeleeCaSlot s[2];         // [0] x408, [1] x488
    bool timed;               // resetColAnimX408's re-apply: the fighter is under a timed invincibility (x1990,
                              // x1994, x2221_b0) — the caller keeps it current
} MeleeCaFighter;

// A fighter command a script runs (ft_800BFF34: 21 the GFX command's 5 words, 22 the sound command's 3;
// 23 ftCo_800C8B60's vibration, 1 word): the caller plays what it can. `skip` scripts (x488's while x408
// runs one: ft_800BFF70) never call it.
typedef void (*MeleeCaCmdFn)(void *user, u32 op, const u32 *words, u32 nwords);

// What the model shows (ftCo_800C0658's slot), as the overlay's terms.
typedef struct MeleeCaLook {
    f32 col[4];               // rgb toward which the colour is lerped by a (0..1); a = 0: none
    f32 light[3];             // the light's colour (0..1) times, for an alpha light, its alpha
    bool light_on, light_alpha;
    f32 rot_x, rot_yz;        // degrees (ftCo_8009F5AC turns rot_x by the fighter's facing)
    s32 id;
} MeleeCaLook;

// Entries in the table (bounded by the arena), priority and slot of an id (-1: not in the table).
s32 melee_ca_priority(const MeleeCaTable *t, s32 id);
s32 melee_ca_slot_of(const MeleeCaTable *t, s32 id);
// ref: ftcolanim.c:ftCo_800BFFD0 (lb_800144C8): start colour animation `id` if its priority is at least the
// running one's in its slot; `frames` ends it after that many frames (0: when its script ends).
bool melee_ca_apply(MeleeCaFighter *f, const MeleeCaTable *t, s32 id, s32 frames, u32 group);
// The slot `id` was just applied to waits `ticks` display ticks before it first steps.
void melee_ca_hold(MeleeCaFighter *f, const MeleeCaTable *t, s32 id, u32 ticks);
// ref: ftcolanim.c:ftCo_800C0200: end the slot `id` belongs to (whatever runs in it), then the persistent
// slot's re-apply (resetColAnimX408)
void melee_ca_reset(MeleeCaFighter *f, const MeleeCaTable *t, s32 id);
// ref: ftcolanim.c:ftCo_800C0134 (a motion change without Ft_MF_SkipColAnim): the state-bound slot ends
void melee_ca_motion(MeleeCaFighter *f);
// ref: lb_80014498 on one slot, and the persistent slot's re-apply after it (resetColAnimX408) for slot 0
void melee_ca_end_slot(MeleeCaFighter *f, const MeleeCaTable *t, u32 slot);
// ref: ftcolanim.c:ftCo_800C0408 (once a frame): both slots' scripts one frame on
void melee_ca_step(MeleeCaFighter *f, const MeleeCaTable *t, MeleeCaCmdFn fn, void *user);
// ref: ftdevice.c:ftCo_800C0658 and the TEV stages' inputs (ftmaterial.c): false when nothing shows
bool melee_ca_look(const MeleeCaFighter *f, MeleeCaLook *out);
// The light's world direction toward it (ftCo_09F4.c:ftCo_8009F5AC: HSD_LObjSetPosition of an infinite light),
// rot_x turned by the fighter's facing (±1: the root's rotation Y over pi/2).
Vec3 melee_ca_light_dir(const MeleeCaLook *l, f32 facing);
