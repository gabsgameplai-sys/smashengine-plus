// challenger_art.h — a silhouette of one of Brawl's trophies, as the "challenger approaching" screen draws the unlockable fighters
// (challenger.h): a flat mask, made on the CPU from the user's own model. Brawl ships one mask per unlockable fighter
// (menu/cmnwindow/challenger/Challenger<NN>.pac, an I4 texture, white on black) and none for Tabuu, so his is drawn from his trophy.
//
// No renderer and no window needed; Brawl's importer lock is the caller's (an importer worker has it).
#pragma once
#include "rmodel.h"

// The view of trophy `file` (toy/fig/<file>.brres), orthographic: turned about y by yaw (radians), then its solid parts' box, `zoom` times
// the size that fits the mask, centred at (cx, cy) of it (fractions from the top left). What falls outside is cut.
typedef struct ChallengerPose {
    const char *file;
    f32 yaw, zoom, cx, cy;
} ChallengerPose;

// Tabuu hovering in profile, his wings behind him: on the screen's disc (his body fills it as the game's fighters do and the wings run past
// its edge, where the plate is black anyway), and on the stage select's tile.
extern const ChallengerPose kChallengerTabuu, kChallengerTabuuTile;

// out: w x h, the mask in every channel (r = g = b = a = coverage, as the importer decodes an I4 texture). False without the trophy.
bool challenger_silhouette(const ChallengerPose *pose, u16 w, u16 h, RmImage *out);
