// ult_costume.h — the costumes Ultimate gives a name or a narrator call of their own (Bowser Jr.'s Koopalings,
// Olimar's Alph, Steve's Alex / Zombie / Enderman, the female Villager's, Robin's... call), from the game's own
// ui/param/database/ui_chara_db.prc (claim ult.ui.costume_names). Presentation only: read once from the data the
// match loader opened (ult_loader), never sim state.
//
// A ui_chara_db row lists per costume c00..c07 (up to color_num):
//   n<NN>_index        the costume's name entry: msg_name.msbt "nam_chr1_<index>_<name_id>" (0: the fighter's own);
//   c<NN>_index        the costume's call: characall_label_c<index> (an empty label: the fighter's c00 one).
// Steve's row points every costume at c00 although its narration bank has calls for Alex, Zombie and Enderman,
// named <c00 label>_c<name index> (vc_narration_characall_pickel_c01 / _c06 / _c07): the second candidate
// (call_alt) a player tries when the costume has a name of its own and no call (claim ult.ui.costume_names).
#pragma once
#include "sm_types.h"

typedef struct UltCostumeInfo {
    char name_id[32];    // the row's name_id ("koopajr"): msg_name.msbt's nam_chr1_<NN>_<name_id>
    s32 name_index;      // the costume's name entry (n<slot>_index); 0 = the fighter's own name
    u64 call;            // the costume's narrator label (hash40) when it isn't the fighter's base call, else 0
    u64 call_alt;        // the <base>_c<name_index> candidate (see above), 0 none
} UltCostumeInfo;

// Costume `slot` (the game's own number, 0..7) of fighter kind `kind` (kUltKindNames): false when Ultimate's data
// isn't open, the kind has no row or the slot is past its colours. The Pokemon Trainer's Pokemon take their calls
// from the Trainer's row, the Ice Climbers from theirs (as ult_audio_name_label's base calls do).
bool ult_costume_info(s32 kind, s32 slot, UltCostumeInfo *out);
