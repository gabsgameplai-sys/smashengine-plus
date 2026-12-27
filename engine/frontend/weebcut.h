// weebcut.h — a WEEB TRASH cut-out joined from its picture and its mask (data/themes/README.md "WEEB TRASH", tools/themes/weeb_cutout.py).
// cut.toml names each picture's cut-out. The cut-out is either an RGBA PNG (the picture with the character's matte as alpha, the old form)
// or a mask: an 8-bit grey PNG of the matte alone, the picture's own size (`cut/img/<name>.mask.png`, about 30 times smaller). A mask's
// picture is put back together here: the picture's colour where the matte is at least half (alpha >= 128), and under the rest the
// colour weeb_cutout.py's bleed() gave the RGBA form (the nearest character's colour: a normalised Gaussian blur of the solid texels at
// sigma 1, 2, 4..., the first that reaches the texel), so a filtered edge shows no background fringe.
// Pure C (no decoder, no SDL): the app's loader (suit.h suit_cut_load) decodes the two files and calls this.
#pragma once
#include <stdbool.h>

#define WEEBCUT_VERSION 1   // the join's: in the themed bakes' key (weebart.h weebart_hash), so a change to it rebakes them

// The cut-out at `path` is a mask by its name (".mask.png"). The app's loader also takes a grey PNG under any name as a mask.
bool weebcut_is_mask_name(const char *path);
// rgba: the picture decoded as RGBA8 (w x h); mask: its matte, 8-bit grey (w x h). Sets the alpha from the mask and the colour under
// alpha < 128 from the solid texels around it (bleed), for the texels a loader can show: those with any alpha and their eight
// neighbours (a bilinear sample's support). The clear texels further out keep the picture's colour (no loader shows them: each
// spreads its own colour there), as does one the blur reaches only past sigma WEEBCUT_MAX_SIGMA. Returns how many texels were
// left so (the shown ones past the limit; 0 on every cut-out the theme had when the format came in).
#define WEEBCUT_MAX_SIGMA 32
int weebcut_join(unsigned char *rgba, const unsigned char *mask, int w, int h);
