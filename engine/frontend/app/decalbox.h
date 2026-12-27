// decalbox.h — data/suits/decal_boxes.toml (data/suits/README.md "Decal boxes"): per fighter ([game.fighter]) the box the WEEB TRASH
// decal tee's picture face is fitted into, on the bind pose seen from the front and from the back, which of them the decal goes on, "no
// decal", and the joints kept out of (or in) the projection over their classes. Read by suitdraw.c (the tee's build) and the prop studio
// (skinprop.inc), which writes it: a rewrite keeps the header, every block it doesn't touch byte for byte, and in a block it edits the
// comments (the player's notes) and any key it doesn't know. tools/themes/decal_boxes_import.py writes the same file from the decal boxes
// page. Presentation only: nothing here reaches the sim, a snapshot or netplay. Pure C.
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "sm_hit.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DECALBOX_JOINTS 32

typedef struct DecalBox {
    bool skip;                       // skip = true: no decal on this fighter
    bool has[2];                     // [0] front = [...], [1] back = [...]
    char side;                       // side = "front" 'f', "back" 'b', "both" '2' (as written; decalbox_side resolves a missing box)
    f32 box[2][4];                   // x0, y0, x1, y1: model units from the anchor joint at the bind pose, x the model's +x, y up
    s32 ncut, nkeep;
    char cut[DECALBOX_JOINTS][32];   // cut = ["Name", ...]: these joints (and the joints under them) kept out of the projection
    char keep[DECALBOX_JOINTS][32];  // keep = [...]: these (and under them) kept in, whatever their class
} DecalBox;

typedef struct DecalBoxFile DecalBoxFile;

DecalBoxFile *decalbox_parse(const char *text);   // never NULL
DecalBoxFile *decalbox_load(const char *path);    // a missing file: empty
void decalbox_free(DecalBoxFile *f);
// The block of game.fighter (false: none). The side as written.
bool decalbox_get(const DecalBoxFile *f, const char *game, const char *fighter, DecalBox *out);
// The side a build uses: a side without its box takes the other's ('f', 'b', '2'; 0 when neither box is there).
char decalbox_side(const DecalBox *b);
// The block's keys set from b (side, front, back, skip, cut, keep; a key with nothing to say is taken out); its comments and other keys
// kept; a new block goes in its sorted place (by game in the games' order, then fighter) with an "anchor" comment line when given ("" none).
void decalbox_put(DecalBoxFile *f, const char *game, const char *fighter, const DecalBox *b, const char *comment);
char *decalbox_text(const DecalBoxFile *f);       // malloc'd
bool decalbox_save(const DecalBoxFile *f, const char *path);   // through a temporary file
int decalbox_count(const DecalBoxFile *f);
const char *decalbox_key(const DecalBoxFile *f, int i);   // "game.fighter"
// A number as the import script writes it ("%.4f" with its trailing zeros and point taken off; "0" for zero).
void decalbox_num(char *out, size_t n, f32 v);

#ifdef __cplusplus
}
#endif
