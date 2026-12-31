// miihead.h — the Mii fighters' head, ours, render-side only.
//
// In both games a Mii fighter's head is not in the game's files: the game builds it at run time from the
// player's Mii through the console's Mii library (Wii U: FFL with its resource file FFLResHigh.dat; Switch:
// nn::mii with the MiiModel system archive). The body, outfit and headgear are the game's own models (claims
// sm4sh.mii.head, ult.mii.head). Decision (the owner, 2026-11-29): no Mii libraries are used or read at all.
// The Miis get a head of our own instead, built in code from one smooth shape, nothing from any game or console:
//   MII_HEAD_BLANK   the default: a featureless head in a neutral skin tone (no eyes, nose, mouth or hair);
//   MII_HEAD_BAG     a joke: a paper bag with two eye holes;
//   MII_HEAD_SMILEY  a joke: a smiley-faced ball.
// MII_HEAD_FACE, the default, is a fake Mii face made from images the user supplies (tools/import/mii_faces.py writes
// <cache>/mii_faces/<game>_<class>.face, else a shipped package's data/mii_faces; the images are the user's and may be committed in the repo): a flat, very slightly curved
// textured quad of the face and the hair's front on the head bone, and a half sphere behind it in the hair colour. Without
// the asset it is the blank head. The style is chosen by the environment variable SM_MII_HEAD ("bag", "smiley", "blank";
// anything else is the face when its asset exists).
//
// Geometry is in "head units" (Smash 4's fighter units: the head ~7 tall, chin at the origin, +y up, +z
// the face's front), scaled and placed in the fighter's model space at rest; the caller binds it to the head
// bone through a palette slot (the vertices' `bone`), so it follows the head. The hats sit on it.
#pragma once
#include <stdbool.h>

#include "rmodel.h"

typedef enum MiiHeadStyle { MII_HEAD_BLANK, MII_HEAD_BAG, MII_HEAD_SMILEY, MII_HEAD_FACE } MiiHeadStyle;

// The style SM_MII_HEAD asks for (read each call; presentation only).
MiiHeadStyle mii_head_style(void);

// face_id names the face asset ("ssb4_brawler", "ssbu_gunner" ...; NULL: none). Append the head's draw to rm (into the part the caller has open: rm_part_begin / rm_part_end): one draw, vertices
// in model space at rest: head point `origin` (the head bone's rest position), head units times `scale`, every
// vertex naming palette slot `slot`. The draw copies `shade` (a draw of the body, for its lighting model: Smash 4's
// s4 flags, Ultimate's PBR) with its textures and program replaced by ours. Returns the number of draws added.
u32 mii_head_append(RmModel *rm, u16 slot, Vec3 origin, f32 scale, const RmDraw *shade, MiiHeadStyle style, const char *face_id);
// The identity of the face asset face_id would draw (the cache's, else the package's): 0 when there is none. Folded into the Miis'
// portrait keys (bakeport.c), so a face added, replaced or shipped later bakes them again.
u64 mii_head_face_source(const char *face_id);

// A hat (headgear, a one-bone model in the head's own space: Smash 4's model/miihat/<name>, Ultimate's miihat/<name>): src's
// draws copied into dst's open part, every vertex rigid on palette slot `slot` at `origin` (the head bone's rest position)
// plus its own times `scale`. Returns the draws added.
u32 mii_hat_append(RmModel *dst, const RmModel *src, u16 slot, Vec3 origin, f32 scale);
// The same for chosen draws of src (draws[0..ndraws-1]; NULL: every draw), placed at origin + scale * rot (p - src_origin) with their
// normals turned by rot (NULL: unturned): a part cut from a posed model (Smash 4's trophies' Mii heads, sm4sh_model.c).
u32 mii_part_append(RmModel *dst, const RmModel *src, const u32 *draws, u32 ndraws, u16 slot, const f32 rot[3][3], Vec3 src_origin,
                    Vec3 origin, f32 scale);

// A game's own Mii head supplied from outside the game that draws it (Ultimate has no pre-made head in its files; the frontend lends it
// Smash 4's trophy heads when Smash 4 is present: models.c): a model in the head's space (the head bone's rest point at the origin, +y up,
// +z the face's front; the hats' space), for Mii class `cls` (SM_MII_*), `other` the class's other guest (costume 1: the other sex), and
// without its hair when `hair` is false (under headgear). The provider fills `out` (rm_init'd by it) and says whether it did; the caller
// rm_frees it. NULL: none (the default).
typedef bool (*MiiHeadProvider)(s32 cls, bool other, bool hair, RmModel *out);
void mii_head_set_provider(MiiHeadProvider p);
// The provider's head (false: no provider, or it has none).
bool mii_head_provided(s32 cls, bool other, bool hair, RmModel *out);
