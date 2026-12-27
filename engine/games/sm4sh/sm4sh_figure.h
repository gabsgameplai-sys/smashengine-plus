// sm4sh_figure.h — Smash 4's trophies (the game calls them figures): the list, their text and their model, for the
// frontend's trophy gallery (engine/frontend/trophy.h; research/trophies.md). Render-side only (library sm4shrender):
// nothing here is read by the sim and nothing here is sim state.
//
// A Smash 4 trophy is a 3D model: model/figure/<Id>/body/c00 (model.nud, model.nut, and for 218 of them a model.vbn;
// model.mta for 20; model.xmb and model.hkt are render and physics settings), all 743 ids with the same set in
// model/figure/stand/body/c00 (the stand, one mesh "Cross_Mesh", no skeleton). The importer is
// sm4sh_fighter_model_import with the name "figure:<Id>" ("figure:stand"); a model with no VBN gets one root bone at
// the origin (claim sm4sh.figure.model). item/figure/fig_<Id>.nut (256x256 pictures) are the menus' pictures of the
// trophies and are not drawn.
// Text: ui/message/menu.msbt "MmenFigN_<Id>" is the trophy's name; ui/message/figure.msbt "MfigI_<Id>" its
// description, "MfigD_<Id>" the games it appears in (one per line) and "MfigR_<Id>" its release dates (claim
// sm4sh.figure.text). The files are MSBT (big-endian "MsgStdBn": LBL1 labels, TXT2 UTF-16 strings).
#pragma once
#include "sm4sh_fs.h"
#include "sm4sh_model.h"

#define SM4SH_FIGURE_ID_MAX 40
#define SM4SH_FIGURE_NAME_MAX 96
#define SM4SH_FIGURE_SERIES_MAX 160
#define SM4SH_FIGURE_DESC_MAX 1024

typedef struct Sm4shFigure {
    char id[SM4SH_FIGURE_ID_MAX];         // "Mario", "Samus_v": the file name without "fig_" and ".nut"
    char name[SM4SH_FIGURE_NAME_MAX];     // "" if the text has none
    char series[SM4SH_FIGURE_SERIES_MAX]; // the games, joined with " / "
    char desc[SM4SH_FIGURE_DESC_MAX];     // the description, its hard line breaks turned into spaces
    char released[48];                    // "09/1988, 10/1985"
} Sm4shFigure;

// Every trophy of the image with its text, sorted by name (the game's "Trophy Name Order"). *out is malloc'd (free it);
// returns the count (0 and *out NULL when the image has none).
u32 sm4sh_figure_list(Sm4shFs *fs, Sm4shFigure **out);

// The trophy's own model ("figure:<Id>", "stand" for the stand), in the layout of sm4sh_fighter_model_import (rest pose; rm
// freed by the caller after upload). False (err filled) if the model is missing.
bool sm4sh_figure_import(Sm4shFs *fs, const char *id, Sm4shFighterModel *m, char *err, size_t errlen);

// A message file's strings (the MSBT format above) whose label starts with `prefix`, as UTF-8 with the trailing NUL
// removed. Labels and texts are malloc'd; free with sm4sh_msbt_free.
typedef struct Sm4shMsbtEntry { char *label, *text; } Sm4shMsbtEntry;
typedef struct Sm4shMsbt { u32 n; Sm4shMsbtEntry *e; } Sm4shMsbt;   // sorted by label
bool sm4sh_msbt_parse(const u8 *b, u32 n, const char *prefix, Sm4shMsbt *out);
const char *sm4sh_msbt_find(const Sm4shMsbt *m, const char *label);   // NULL if absent
void sm4sh_msbt_free(Sm4shMsbt *m);
