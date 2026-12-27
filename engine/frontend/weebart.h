// weebart.h — the WEEB TRASH theme's pictures: an anime character's picture per fighter, game and costume (data/themes/README.md "WEEB
// TRASH"). The theme's `[[props]] kind = "shirt"` names the folder (`art = "media"`); the folder holds art.toml, which
// tools/themes/weeb_import.py writes beside the pictures (one picture each, already cropped, for the shirt and the select's box alike).
// A costume's art is the entry of its own game, fighter and costume index; a costume with none takes the fighter's entry at the index
// modulo how many it has; a fighter without any has none (no shirt, nothing beside it in the select's box). A picture missing from disk drops its entry.
// Presentation only, local: nothing here reaches the sim, a snapshot or netplay. Pure C, no SDL.
#pragma once
#include <stdbool.h>

#include "credits.h"
#include "manifest.h"

#define WEEB_MAX 2048

typedef struct WeebArt {
    ManifestGame game;
    char fighter[40];         // the manifest id ("captain_falcon")
    char kind[40];            // the fighter's kind in that game (the studio's fighter name: "captain")
    char character[64];       // "Iwakura Lain"
    int costume;              // the costume's index among the fighter's (0 first)
    char tag[96];             // the character's key ("mal6356": the card's id)
    char series[96];          // "Serial Experiments Lain"
    long mal;                 // the character's MyAnimeList id: https://myanimelist.net/character/<mal>
    char image[CREDIT_PATH];  // the picture (absolute path): on the shirt and beside the fighter in the select's box
    float face[4];            // its face box from faces.toml (x, y, w, h: fractions of the picture; w 0: none found, the centre)
    unsigned char face_src;   // where the face box came from: 0 none (the centre), 1 faces.toml (the detector), 2 faces_fix.toml (a hand fix)
    char cut[CREDIT_PATH];    // its cut-out from cut.toml (absolute path), "" none (drawn whole): the character's matte, a grey PNG (weebcut.h: joined
                              // with the picture by the loaders, suit.h suit_cut_load), or the old form, the picture with the matte as alpha (RGBA)
} WeebArt;

// art.toml's text (tests): the entries whose pictures are in `dir` (the folder their relative paths are under) kept. Returns how many.
int weebart_parse(const char *text, const char *dir, WeebArt *out, int max);
// faces.toml's text (tests): each entry's face box (`"img/1.jpg" = [x, y, w, h]`, tools/themes/weeb_faces.py) set, by its image's
// path relative to the folder; an entry the file doesn't name keeps the centre. Returns how many entries got a box.
int weebart_parse_faces(const char *text, WeebArt *art, int n);
// faces_fix.toml's text, the same format: the prop studio's hand fixes (FRONTEND.md "The prop studio"), read after faces.toml and over
// it, so a re-run of the detector (tools/themes/weeb_faces.py, which writes faces.toml) keeps them.
int weebart_parse_faces_fix(const char *text, WeebArt *art, int n);
// cut.toml's text (tests): each entry's cut-out (`"img/1.jpg" = ["cut/img/1.mask.png", 0.41]`, tools/themes/weeb_cutout.py; "" kept whole)
// set, by its image's path relative to `dir`, when the cut-out's file is there. Returns how many entries got one.
int weebart_parse_cuts(const char *text, const char *dir, WeebArt *art, int n);
// The folder holding art.toml ("" or NULL: none; faces.toml and cut.toml beside it read too): the table replaced when the folder changed. Returns the entries kept.
int weebart_set_dir(const char *dir);
int weebart_count(void);
const char *weebart_dir(void);   // the folder read ("" none)
// A picture's face box set in the table (every entry of that picture; the prop studio's live edit, not written anywhere), its source too
// unless src < 0. False: not an entry.
bool weebart_set_face(const WeebArt *a, const float face[4], int src);
// Who wears a picture: the playable roster only (the fighters the character select offers: the manifest's `playable`). A fighter that is a form
// of a playable one (Nana of the Ice Climbers, Wario-Man of Wario, Giga Mac, Mega Lucario) wears that one's picture, costume for costume; any other
// non-playable fighter (bosses, enemies, Wire Frames, Fighting Alloys and Miis, Sandbag, Giga Bowser) none. A kind the manifest doesn't know keeps
// its own entry. NULL (the default, the tests): every entry is worn by its own fighter. The manifest must outlive the calls.
void weebart_set_manifest(const Manifest *m);
const WeebArt *weebart_find(ManifestGame g, const char *fighter_id, int costume);   // NULL: no art for that fighter in that game
const WeebArt *weebart_find_kind(const char *game_key, const char *kind, int costume);
// The attribution card for a picture: the character, the series and the post's link.
void weebart_card(const WeebArt *a, CreditCard *c);
// What a themed bake is made of for `g`: the entries' pictures (names), face boxes and cut-outs (names, sizes and times; a mask's
// also the join's version, WEEBCUT_VERSION) hashed.
unsigned long long weebart_hash(ManifestGame g);
