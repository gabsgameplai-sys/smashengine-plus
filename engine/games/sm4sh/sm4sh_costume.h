// sm4sh_costume.h — the costumes Smash 4 gives a name of their own (Bowser Jr.'s Koopalings, Olimar's Alph; the
// female Villager's and Wii Fit Trainer's calls), from the game's param/ui/ui_character_db.bin (claim
// sm4sh.ui.costume_names). Presentation only: read once from the data the match loader opened (sm4sh_loader_fs).
//
// The file is a PARAM table (sm4sh_param.h) of one 53-value entry per select-screen character: field 6 its fighter
// kind (the 1.1.7 table), field 7 its colour count, fields 37..52 each costume's name entry (1-based):
// ui/message/melee.msbt "MmelCharaN_<NN>_<Folder>" names it, and the narrator's call follows it (the base call
// for 1, sm4sh_audio_name_tone_costume otherwise).
#pragma once
#include "sm_types.h"

// The name entry (1..16) of costume `slot` (the game's own number) of fighter kind `kind`; 0 when Smash 4's data
// isn't open, the kind has no entry or the slot is past its colours.
s32 sm4sh_costume_name_index(s32 kind, s32 slot);
