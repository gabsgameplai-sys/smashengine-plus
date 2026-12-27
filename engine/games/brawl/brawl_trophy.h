// brawl_trophy.h — Brawl's trophies (the collection's "figures") from the disc: the list, their names and
// descriptions, and each one's model. Render side only (library brawlrender); nothing here is sim state. The disc
// must be open (brawl_open). Notes: research/trophies.md, claims brawl.fmt.trophy-*.
//
// Where they live: toy/fig/<File>.brres is one BRRES per trophy (one static MDL0 "Dol<File>" and its textures, no
// animation; a few have a texture-pattern animation), toy/fig/Stand.brres the base they stand on. The list is
// toy/fig/ty_fig_data_<lang>.dat: a sectioned file (header: size, relocation table offset and count, root count;
// data from byte 0x20) whose root "tyDataList" is a u32 (1) followed by 0x60-byte records, one per trophy in the
// collection's order. A record's words: [1] a pointer to the file name (a string), [4] the name's and [5] the series
// line's index in toy/fig/ty_fig_name_list_<lang>.msbin, [6] the description's index in ty_fig_ext_list_<lang>.msbin.
// The .msbin files are a table of big-endian offsets followed by UTF-8 strings with a few control codes
// (0x12 + 6 bytes: a colour, 0x13 the end of the colour run). toy/figdisp holds only the info panel's pictures.
#pragma once
#include "brawl_model.h"

typedef struct BrawlTrophy {
    char file[48];       // toy/fig/<file>.brres (the id)
    char name[96];       // UTF-8
    char series[64];     // the series lines joined with " / "
    char *desc;          // UTF-8, reflowed (single line breaks are spaces); owned by the list
} BrawlTrophy;

// The number of trophies the open disc has (0 without a disc or its list); loads and caches the list on the first
// call (and again when the open disc changes).
int brawl_trophy_count(void);
const BrawlTrophy *brawl_trophy(int index);
// A trophy's model (stem: the file name without folder and extension; "Stand" is the base), its bones at rest in
// mdl.bone[].bind (draw with brawl_article_model_palette over those). Render thread only; free with
// brawl_article_model_free.
bool brawl_trophy_model_load(BrawlArticleModel *m, const char *stem);
