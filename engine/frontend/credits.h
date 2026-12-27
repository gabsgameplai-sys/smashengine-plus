// credits.h — attribution cards: who made what the player is seeing or hearing, with where to find it.
//
// Anything in a room can push a card and take it away again: a theme, the character select, the match, a mod. The shell draws the cards
// small, above the music display on HOME; clicking or selecting one opens a modal with the whole credit (artist / author, licence,
// notes, free lines, and the source URLs, which the player can click to open in their browser). The song heard now is a card the same
// way (owner "music", flagged CREDIT_NOW: the shell shows it as the music display itself).
//
// Presentation only, local: the registry is this machine's. Cards never reach the sim, netplay or replays; a room's peers each show
// what their own machine pushed. Pure C, no SDL (opening a URL is the one hook the app installs: credit_set_url_opener).
//
// Static cards a theme declares (theme.toml):
//   [[credit]]
//   title   = "Shirt 03"                 the card's short title (required)
//   image   = "credits/shirt_03.png"     the thumbnail and the modal's picture, relative to the folder that declares it (optional)
//   for     = "shirt_03.png"             optional: shown only while the hooks say this image is showing (credit_image_show); without
//                                        it the card is static, there while the theme is current
//   artist  = "Name"                     optional fields, each shown in the modal when given
//   author  = "Name"
//   url     = "https://example.org/x"    one source URL, or urls = ["...", "..."] (up to CREDIT_URLS)
//   licence = "CC BY 4.0"
//   notes   = "Recoloured."
//   lines   = ["Free-form line.", "Another one."]
// A mod pack's manifest takes the same [[credit]] blocks (credit_decl_parse reads them from any TOML text).
#pragma once
#include <stdbool.h>

#include "sm_types.h"

#define CREDIT_TITLE 48
#define CREDIT_NAME 96
#define CREDIT_URL 200
#define CREDIT_URLS 3
#define CREDIT_LINE 112
#define CREDIT_LINES 5
#define CREDIT_PATH 256
#define CREDIT_OWNER 24
#define CREDIT_ID 48
#define CREDIT_SHOW 4            // cards shown at once on the shell; the rest count in a "+N"
#define CREDIT_MAX 48            // cards held (a push past it is refused)

typedef struct CreditCard {
    char title[CREDIT_TITLE];
    char image[CREDIT_PATH];     // the thumbnail's file: absolute once pushed (a declaration's is relative to its folder), "" none
    char artist[CREDIT_NAME];
    char author[CREDIT_NAME];
    char url[CREDIT_URLS][CREDIT_URL];   // source URLs, the first nurl used
    s32 nurl;
    char licence[CREDIT_NAME];
    char notes[CREDIT_LINE * 2];
    char lines[CREDIT_LINES][CREDIT_LINE];
    s32 nlines;
    bool now;                    // the song heard now (CREDIT_NOW): drawn as the music display, not in the stack
} CreditCard;

// --- the registry ---------------------------------------------------------------------------------------------
// A card is (owner, id): the owner names who pushes ("theme", "css", "match", "mod:<pack>", "music"), the id is the owner's own key.
// Pushing an existing (owner, id) updates it in place and keeps its place in the order. Strings are copied. False: refused
// (empty owner or id, no title, or the registry is full).
bool credit_push(const char *owner, const char *id, const CreditCard *card);
void credit_remove(const char *owner, const char *id);
void credit_clear(const char *owner);                       // every card of that owner
// The cards for the stack, newest first, without the now-playing one: up to `max` pointers (valid until the next push, remove or
// clear); returns how many there are in all, so `n - max` is the "+N".
s32 credit_stack(const CreditCard **out, s32 max);
const CreditCard *credit_find(const char *owner, const char *id);   // NULL: none
const CreditCard *credit_now(void);                          // the now-playing card, NULL none
// The (owner, id) of the stack's i-th card (as credit_stack lists them), for a click to name it.
bool credit_stack_key(s32 i, char *owner, char *id);
u32 credit_revision(void);                                  // counts changes (a thumbnail cache, a redraw)
void credit_reset(void);                                    // everything gone (tests)

// A card's thumbnail key: stable per image path, for the picture cache (0: no image).
u64 credit_image_key(const char *path);
// The file of the card image with that key among the cards held (false: none).
bool credit_image_path(u64 key, char *out, size_t n);

// --- declarations (theme.toml / a pack's manifest) ---------------------------------------------------------------
typedef struct CreditDecl {
    char key[CREDIT_NAME];       // `for`: the image this card is for ("" static)
    CreditCard card;             // card.image still relative to the declaring folder
} CreditDecl;
#define CREDIT_DECL_MAX 12

// One key of a [[credit]] block into `d`: title, image, for, artist, author, url (appends a URL), urls / lines (call it once per list
// entry; it appends), licence, notes. 1: it was a credit key and is stored; 0: not one; -1: a bad value (err filled).
// (theme.c's parser calls this for the keys of its [[credit]] section; credit_decl_parse below reads the blocks out of a whole text.)
int credit_decl_set(CreditDecl *d, const char *key, const char *value, char *err, size_t errlen);
// Every [[credit]] block of a TOML text (other tables are skipped): up to `max` declarations. Returns the count, or -1 with
// "line N: ..." in err.
s32 credit_decl_parse(const char *text, CreditDecl *out, s32 max, char *err, size_t errlen);

// --- the hooks ---------------------------------------------------------------------------------------------------
// The current theme's table: its static cards (no `for`) pushed under owner "theme", its keyed ones kept for credit_image_show.
// `dir` is the declaring folder (images resolve against it; a path leaving the folder is dropped). Replaces the previous table.
void credit_theme_set(const char *dir, const CreditDecl *d, s32 n);
void credit_theme_clear(void);
// "This image is showing" in `slot` (a place that shows one at a time: "css:p0" the first cursor's hovered fighter, "match" the
// match): pushes the card the theme's table keys to that image (matched by file name), or removes the slot's card when the table
// has none. The card's thumbnail is the declaration's `image`, else the shown image itself when `image` is a path that exists.
// True when a card is showing for it.
bool credit_image_show(const char *slot, const char *image);
void credit_image_hide(const char *slot);                   // nothing of that slot is showing now

// --- opening a source URL ---------------------------------------------------------------------------------------
// Only a player's click or select calls credit_open_url. The app installs the opener (SDL_OpenURL); with none installed, or
// $SM_CREDIT_NO_OPEN set, nothing opens and the URL is logged (tests and headless captures never launch a browser). Only
// http and https URLs open.
typedef bool (*CreditUrlOpener)(const char *url);
void credit_set_url_opener(CreditUrlOpener fn);
bool credit_open_url(const char *url);
