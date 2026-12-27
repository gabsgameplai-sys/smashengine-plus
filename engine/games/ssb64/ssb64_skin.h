// ssb64_skin.h — SSB64's side of the texture labels (engine/render/skinbuild.h, FRONTEND §3.18): what an SSB64
// fighter model gives the labeller, the fighter's labels in the import cache, and a loaded costume's skin for the
// recolour. Render-side (library ssb64render), under SSB64's lock; never sim.
//
// SSB64 names nothing, and its costumes are the material animation at frame = costume (ssb64_model.h): a costume
// swaps the colour-indexed textures' palettes and the materials' primitive colours. So:
//   - a texture (each tile 0 is decoded through its costume's palette) is keyed by the first part drawing it,
//     "j<joint>[m<model part>][t<texture part>]", the same in every costume; its palette entries are the colours
//     its texels take across the costumes, which the colour clusters follow (an entry's texels change together);
//   - a draw coloured by its primitive or environment colour, or (unlit) by its vertex colours, is the flat source
//     "@j<joint>m<part>t<tex>d<draw>": one colour per costume, recoloured through that constant;
//   - a lit draw with neither (white under the light) has nothing to recolour and isn't labelled.
// Every draw is SK_DRAW_ANON (colour and the costumes' variance decide) and the zones come from the rest pose's
// shape (skb_zone_at). The labels are built from the fighter's four costumes, kept as "ssb64/skins/<name>", keyed
// by the ROM, the taxonomy, the species table's entry and the overrides (data/skins/ssb64/<name>.toml), under
// SSB64_SKIN_VERSION.
#pragma once
#include "skinbuild.h"
#include "ssb64_model.h"

#define SSB64_SKIN_VERSION 3
#define SSB64_SKIN_COSTUMES 4

typedef struct SSB64SkinIn {
    SkbModelIn in;
    SkbDraw *draw;
    const char **texname;
    char (*names)[16];
    char (*flat)[24];
    struct Mat43 *rest;
} SSB64SkinIn;
void ssb64_skin_in(const SSB64FighterModel *m, SSB64SkinIn *out);
void ssb64_skin_in_free(SSB64SkinIn *s);

const char *ssb64_skin_name(s32 kind);
SkLabels *ssb64_skin_fighter(s32 kind, bool build, bool full, char *err, size_t errlen);
SkSkin *ssb64_skin_attach(const SSB64FighterModel *m, s32 kind, u64 pack, s32 costume, bool build, char *err, size_t errlen);
