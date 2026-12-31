// nightplaylist.h — the night picture's IMAGE PLAYLISTS (research/ui/night_variations.md item 1; FRONTEND §3.10). <night pack>/victory/night/
// playlists.toml holds several playlists, one picked per match (weighted, deterministic from the synced seed, the match counter and the
// studio's reroll, as nightvar_pick): each names the images it shows, how many pictures (KO scenes) the screen cycles, and the jingles it
// may play (intersected with the night variation's filter; empty intersection: the playlist's own list). No file (or none in it): one
// implicit playlist of every switched-on image, today's behaviour. Per image a sidecar images/<stem>.toml (fighter bounds, snapshot camera
// offset, normal or bump render) and an occlusion mask images/<stem>.mask.png (white: the image covers the fighters). Presentation only.
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "fsession.h"
#include "nightpool.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NP_MAX_PLAYLISTS 16
#define NP_MAX_IMAGES 64
#define NP_MAX_JINGLES 32

typedef struct NpPlaylist {
    char name[64];
    f32 weight;                                   // relative to the others (0: never)
    s32 pictures;                                 // KO scenes the screen cycles (0: all of them)
    s32 nimages;                                  // the images it shows (0: every switched-on one)
    char images[NP_MAX_IMAGES][NIGHT_NAME_MAX];
    s32 njingles;                                 // the jingles it may play (0: any)
    char jingles[NP_MAX_JINGLES][NIGHT_NAME_MAX];
} NpPlaylist;

typedef struct NpImage {
    bool has_bounds;       // false: the fighters are framed as before
    f32 bx, by, bscale;    // the box the fighters fit in: its centre and its size, as fractions of the (4:3) picture
    f32 yaw, pitch;        // the capture camera's offset from the shot's own, degrees
    bool has_crop;         // false: the whole image shows
    f32 cx, cy, cw;        // the crop: its top-left corner and its width, as fractions of the source image (the height follows: 4:3 in pixels)
    bool only;             // true: shown only by playlists that list it (never by the "every image" ones): the sidecar's `only_playlists = true`
    bool bump;             // the fighters' render: the metallic bump (today's) or normal (the studio-lit fighters as they are)
} NpImage;

// The file (loaded on first use, again after nightpl_reload / a save).
s32 nightpl_count(void);                 // 0: no file (the implicit playlist)
NpPlaylist *nightpl_get(s32 i);
s32 nightpl_add(const char *name);       // a new empty-listed playlist; its index, or -1
void nightpl_remove(s32 i);
void nightpl_save(void);                 // writes the file and bumps nightpool_version (cached shots rebuild)

// This match's playlist: the weighted pick among the ones that can show; the implicit one (all images, any jingle) when there are none.
const NpPlaylist *nightpl_pick(u32 seed, u32 match_count);
// true when p lists the image / jingle (an empty list lists everything)
bool nightpl_has_image(const NpPlaylist *p, const char *name);
bool nightpl_has_jingle(const NpPlaylist *p, const char *name);
// This match's image for a KO scene, from its playlist; false when no image is there.
bool nightpl_pick_image(const NpPlaylist *p, u32 seed, u32 match_count, u32 scene, char *path, size_t n, char *name, size_t nn);

// Playlist entries are image file names, optionally with a crop: "EQ079.JPG#2" is crop 2 of EQ079.JPG, so one big photo can appear in
// several entries, each with its own sidecar (images/EQ079.crop2.toml: the [crop] rect, bounds, camera) and mask (EQ079.crop2.mask.png).
// A plain entry's sidecar is as before (images/EQ079.toml) and may hold a [crop] too. nightpl_has_image(p, file) is true when any entry
// of the list is that file (with or without a crop).
bool nightpl_entry_split(const char *entry, char *file, size_t n, s32 *crop);   // false: no crop (*crop 0)

// Sidecars. name (an image file name or a playlist entry): the image's file name ("x.jpg"); defaults when no file (no bounds, no offset, bump).
bool nightpl_image_load(const char *name, NpImage *out);
bool nightpl_image_save(const char *name, const NpImage *in);
void nightpl_mask_path(const char *name, char *out, size_t n);   // <stem>.mask.png beside the image

#ifdef __cplusplus
}
#endif
