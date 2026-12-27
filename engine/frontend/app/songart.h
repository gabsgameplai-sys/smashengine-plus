// songart.h — the stage-track popup's album art (FRONTEND §3.12 "Song metadata"): each option's cover, a small
// square at its row's right end, drawn where party_art_rect says (party_emit draws its frame under it).
//
// Presentation only: the synced draw list says whether there is art and where; the picture is this machine's.
// A theme song's art is one of the theme's files (this machine's folder, or the host's stream on a developer-
// mode client, once it has arrived); a picked game track's is the local songs.toml's [track] art. A cover is
// read, decoded, cropped to a centred square and resampled to ART_PX on a worker thread (no hitch on the main
// thread), then uploaded; until then the sleeve shows. The resample runs on premultiplied sRGB texels (a box
// filter, rm_fit_crop, as the derived portraits are) and is made straight again for the UI's image quads.
#pragma once
#include "fsession.h"
#include "theme.h"

typedef struct SongArt SongArt;

SongArt *songart_create(void);
void songart_destroy(SongArt *sa);
// Once a frame, after the UI: the popup's cover, if it has one. `lib` this machine's themes, `songs` its song
// library (either may be NULL). `sync`: decode on the spot (a --screenshot run draws one frame).
void songart_draw(SongArt *sa, const ThemeLib *lib, const SongLib *songs, const FSession *s, u32 fb_w, u32 fb_h, bool sync);

// A cover at an explicit UI rectangle (the shell's audio panel: ShellSession's card; shared cache with the popup's, the same keys
// where the source is the same). `key` identifies the source (0: none); `path_of` fills the file's path and is called only for a
// cover not cached (false: none, or not here yet). Drawn once decoded; until then what is under it shows.
typedef bool (*SongArtPath)(void *user, char *path, size_t n);
void songart_draw_at(SongArt *sa, u64 key, SongArtPath path_of, void *user, f32 x, f32 y, f32 w, f32 h, u32 fb_w, u32 fb_h, bool sync, f32 alpha);

// The cover for `key` as an image, for a surface that draws it through the UI's image commands (the Rhythm Game's song select:
// UI_IMG_APP_PIC, the app's image source). `fetch` (once a frame, outside a draw): decodes finished are uploaded, and a cover not cached is
// started from path_of's file (on a thread unless `sync`; a picture, a video's still, or a song file's embedded cover). `fetch` false (a
// draw's hook): what is cached only. NULL until it is decoded, or when it failed. The same cache as the covers above.
struct MeshImage *songart_image(SongArt *sa, u64 key, SongArtPath path_of, void *user, bool sync, bool fetch);
