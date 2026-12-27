// costname.h — a costume's own name, where its game gives the costume one (Bowser Jr.'s Larry ... Ludwig, Olimar's
// Alph, Steve's Alex / Zombie / Enderman), for everything that shows a fighter's name: the select screen, the HUD's
// name plate, the results and the victory screens (FRONTEND §3.13 "Costume names").
//
// The names are the games' own UI text, read at run time from the user's data (nothing is copied into the repo):
//   Ultimate  ui_chara_db's per-costume name entry (ult_costume.h) -> ui/message/msg_name.msbt nam_chr1_<NN>_<name_id>;
//   Smash 4   ui_character_db's (sm4sh_costume.h) -> ui/message/melee.msbt MmelCharaN_<NN>_<Folder>;
//   SSB64, Melee, Brawl: none (a costume is a colour; the Pokemon Trainer's are separate fighters already).
// A costume whose entry reads the same as the fighter's first (Hero's four, the female Robin's) has none. The
// narrator's per-costume calls go with them (SM_EV_NARRATE's and SM_EV_UI's costume argument; sysaudio's
// names/<id>_c<NN>.wav).
//
// Presentation only: each peer reads its own data, the synced state carries the kind and the costume. Main thread.
#pragma once
#include "sm_types.h"

// The costume's own name, upper case like SessionFighter.label ("LARRY"); NULL when it has none (or the game's
// data isn't open). game: ManifestGame; kind: the game's fighter kind; slot: the game's own costume number
// (SessionCostume.slot).
const char *costname_label(s32 game, s32 kind, s32 slot);
// The suffix of the costume's own narrator clip in the sysaudio cache ("_c01": names/<fighter>_c01.wav), written
// into out (at least 8 bytes): `slot` as two digits, whatever the game (sysaudio writes one where the call differs
// from the fighter's).
void costname_call_suffix(s32 slot, char *out, size_t n);
// The costume whose icon art (face, stock) stands for `costume`: the Miis' DLC costumes have none of their own and show the default
// one's (0); every other costume its own.
s32 costname_icon_costume(s32 game, s32 kind, s32 costume);
