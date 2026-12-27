// css_bg.h — the character select's background, as the UI theme sets it (research/ui/party_flow.md).
//
// The interface the CSS view (app/css/cssview.c, FRONTEND §3.13) exposes: a preset by name (kThemeBgNames in
// fsession.h: "default", "rainbow", "night", "sunset", "grid"), an image (a file or its bytes) or a video
// clip (app/video.h). The theme player (app/themeplay.c) calls it when the room's theme changes. Presentation
// only: a machine's background never reaches synced state (the synced screens that tint by theme read
// SessionTheme.bg instead). Requests apply from the next frame.
#pragma once
#include <stdbool.h>
#include <stddef.h>

typedef struct Video Video;

// A preset by name (unknown names fall back to the default).
void css_bg_set(const char *preset);
// The cell windows (theme.toml `cell_window`): a game backdrop name ("ultimate_flame"; "" none) shown through the select screen's cells over the
// background (a game backdrop too), drawn once whole and cut by the cells' hexagons. A set background (css_bg_set) leaves it as it was.
void css_bg_set_window(const char *bg);
// The disco box (theme.toml `css_disco`): one of the shown player boxes at a time, a random one, gets a turning rainbow inside its outline
// behind the fighter and the text for a few seconds, fading in and out, then another box does. Local presentation (its own clock and
// seed, not synced: two machines' boxes need not agree).
void css_disco_set(bool on);
// The active theme's folder and name ("" none): its look.toml / style.txt override the select screen's look and style while it is active, and
// only then (FRONTEND 3.13 "Per-theme look").
void css_theme_look_set(const char *dir, const char *name);
// An image file (PNG/JPEG, the theme's; an absolute path), or NULL to go back to the preset.
void css_bg_set_image(const char *path);
// An image's bytes (PNG/JPEG; copied): a file streamed from the host.
void css_bg_set_image_bytes(const unsigned char *bytes, size_t len);
// A playing clip (VIDEO_PICTURE, ideally VIDEO_LUMA | VIDEO_LOOP | VIDEO_AUTO_PAUSE) covers the window in place
// of the preset and the image; the grid's waves read its luminance map. The caller ticks it (video_tick) and
// must set NULL before closing it. NULL: back to the image or the preset.
void css_bg_set_video(Video *v);
// The last requests (tests, the log): the preset and the image ("" none; "(bytes)" for an image's bytes).
void css_bg_current(const char **preset, const char **image);

// The Random button's art (FRONTEND §3.13 "Random"; theme.toml `random_art`), shown on the button's right, cropped
// to fit: an image file (PNG/JPEG; NULL: none), an image's bytes (copied: a file streamed from the host), or a
// playing clip (VIDEO_PICTURE | VIDEO_LOOP | VIDEO_AUTO_PAUSE, muted; the caller ticks it and must set NULL before
// closing it; NULL: back to the image). With neither the button draws its own default (a "?" pattern in the
// background's colours). Requests apply from the next frame.
void css_random_set_image(const char *path);
void css_random_set_image_bytes(const unsigned char *bytes, size_t len);
void css_random_set_video(Video *v);
// The TV channel's clip (app/tvchan.h): drawn on the Random button in place of the theme's art while set (NULL: the theme's again).
void css_random_set_tv(Video *v, bool live);   // live: hovered with its sound in (else a held, tinted still under static)
