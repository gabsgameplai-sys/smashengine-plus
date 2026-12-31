// sm4sh_miiverse.h — the Miiverse stage's posts, drawn our own way (render-side; presentation only, never
// synced, never in the sim).
//
// How the game shows them (claims sm4sh.stage.miiverse-*; FRONTEND §3.17): the stage's
// data holds no posts and no layout for them. Its code clones a template card for each post it shows: a board
// quad (stc_messageboard_set: 51.2 x 19.2 units, 8:3 like a 320 x 120 Miiverse memo, a white placeholder
// texture the post replaces) inside a frame (stc_frame_set: a 1.2-unit light-grey rim and a soft drop shadow
// behind it, down and to the left). The cards stand behind the stage at the slots Miiverse_stdat.bin lists
// (ten (x, y) pairs, two depths, a scale of 1.25), pop in with dyr_FighterCallMotion's scale (0.90 -> 1.31 at
// frame 5 -> 1.0 at 11) and shake with dyr_shootDownMotion's decaying jitter when a fighter is KO'd. The
// service is gone, so there are no posts to fetch.
//
// Ours: posts from a text file (data/miiverse_posts.txt: "nickname | message" lines; "{name}" in a message
// is a player of the match, "P1 FOX"), rasterized with stb_truetype into a card texture each (a Mii-icon
// stand-in, the nickname, the message on white), on the template's geometry. The slots cycle through the
// posts on the match clock (a hash of the slot and its cycle picks the post); each card pops in, stays 9 to 13
// seconds, shrinks away, and comes back with another post.
#pragma once
#include "rmodel.h"
#include "sm_hit.h"

#define SM4SH_MIIVERSE_SLOTS 10
#define SM4SH_MIIVERSE_MAX_POSTS 48
#define SM4SH_MIIVERSE_PLAYERS 8

typedef struct Sm4shMiiverse {
    RmModel rm;      // one part per post: its frame (shadow, rim) and its board, every vertex on palette slot 0
    u32 nposts;
} Sm4shMiiverse;

// Build the cards: the posts from `posts_path` (missing or empty: a few built-in ones), the text in the TrueType
// font at `font_path` (unreadable: cards without text), names[0..7] the players ("P1 FOX"; NULL or "" for an
// empty port) and colors[0..7] their colours (RGBA, r in the low byte) for "{name}" and the icon. False with err
// if nothing could be built.
bool sm4sh_miiverse_build(Sm4shMiiverse *mv, const char *posts_path, const char *font_path,
                          const char *const names[SM4SH_MIIVERSE_PLAYERS], const u32 colors[SM4SH_MIIVERSE_PLAYERS], char *err, size_t errlen);
void sm4sh_miiverse_free(Sm4shMiiverse *mv);

// The cards to draw at `frame` of the match clock: each a part of mv->rm and its transform (palette slot 0).
// `ko_age`: frames since the last KO (the cards shake for 34 after one), < 0 none. Returns how many (at most
// SM4SH_MIIVERSE_SLOTS).
typedef struct Sm4shMiiverseCard { u32 part; Mat43 xf; } Sm4shMiiverseCard;
u32 sm4sh_miiverse_cards(const Sm4shMiiverse *mv, f32 frame, f32 ko_age, Sm4shMiiverseCard *out);
