// tvchan.h — the TV channel on the character select's Random button (FRONTEND §3.13 "The TV").
//
// A fixed playlist of short clips (data/tv/playlist.toml; the clips themselves are the player's, in data/tv/media/, never committed)
// plays on the Random button in place of the theme's art, muted, as a channel that keeps airing: what is on is a function of the wall
// clock (the playlist's loop length, `tv_schedule`), so leaving the screen and coming back finds the channel where it would have got to.
// A cursor resting on the button for TV_HOVER_MS makes the channel's sound rise over TV_FADE_IN_MS while the music falls away over the
// same time (equal power), and a card (credits.h) names the clip and links to it; leaving the button brings the music back over
// TV_FADE_OUT_MS and takes the card away. A clip with no sound track goes live and shows its card the same way, but the music
// isn't faded out (tv_music_gain stays 1). Without the playlist or its files nothing here is active: the theme's art shows as before.
// Presentation only, local: nothing here reaches the sim, a replay or the wire.
#pragma once
#include "sm_types.h"
#include "video.h"

#define TV_MAX 16
#define TV_HOVER_MS 1000u      // a cursor on the button this long turns the channel's sound on
#define TV_FADE_IN_MS 3000u    // music out, channel's sound in
#define TV_FADE_OUT_MS 1500u   // and back

typedef struct TvItem {
    char file[64];             // in data/tv/media/
    char title[96], uploader[64], url[200];
    f32 duration;              // seconds, as declared (the schedule's length of it)
    f32 gain;                  // the clip's own level (1 = as encoded)
} TvItem;

typedef struct TvPlaylist {
    s32 n;
    TvItem it[TV_MAX];
} TvPlaylist;

// Parse the playlist's text: `[[video]]` blocks of `key = "string"` / `key = number` (file, title, uploader, url, duration, gain).
// A block without a file, a title or an http(s) url is dropped; names with a path part are refused. Pure.
void tv_playlist_parse(TvPlaylist *pl, const char *text);

// The channel's schedule: the item on air `now_s` seconds into the epoch, among those whose bit is set in `present`, and how far into it
// (`*offset`). -1 when none is present. The cycle is the present items' durations in playlist order, end to end. Pure.
s32 tv_schedule(const TvPlaylist *pl, u32 present, f64 now_s, f64 *offset);

typedef struct TvChan TvChan;
// dir: data/tv. audio: the clips' sound is decoded (an app with a mixer); offline: reads wait for the decoders (a render's clock is its frames).
TvChan *tv_create(const char *dir, bool audio, bool offline);
void tv_destroy(TvChan *t);
// Whether the playlist has at least one clip on this machine.
bool tv_available(const TvChan *t);

// Once a frame. screen: the select is on screen (the clip is open only then); hover: a local cursor is on the Random button.
// now_ms: the caller's clock (real, or an offline render's frames).
void tv_frame(TvChan *t, u64 now_ms, bool screen, bool hover);
// The clip now on the button's picture (NULL: closed or none).
Video *tv_video(const TvChan *t);
// Whether the channel is on in full (the cursor has rested, the sound is coming in): the button shows it live and in colour. Otherwise
// the button holds a still frame, tinted, under static (cssview.c rnd_art).
bool tv_live(const TvChan *t);
// The music's gain (1 .. 0) the channel's sound takes over from, and the channel's own (0 .. 1).
f32 tv_music_gain(const TvChan *t);
f32 tv_sound_gain(const TvChan *t);
// The clip the card is for while the cursor has rested and the sound is coming in (NULL otherwise).
const TvItem *tv_card(const TvChan *t);
// Mix the channel's sound into `out` (stereo f32, `frames` frames at AU_RATE) at `vol` (the master and music volumes).
// Always reads what the open clip decodes, so its picture keeps time muted.
void tv_render_add(TvChan *t, f32 *out, u32 frames, f32 vol);
