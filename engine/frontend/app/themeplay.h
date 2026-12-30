// themeplay.h — the room's UI theme, presentation side (research/ui/party_flow.md): its menu music, the
// stage track as the synced flow chose it, the chooser's local previews, the sound
// replacement map, and the CSS background. Reads the session, never writes it: like the renderer, a
// function of what the session shows each frame. Its own mixer (music and clips), summed with the games'.
//
// Music, decided each frame from the displayed state:
//   menus (character select, stage select, LOADING, results)   the theme's menu music
//   a match                                 its stage track (PartyState.track): the menu music, a theme
//                                           track, or the stage's own (the game's adapter; the theme is quiet)
//   the game decided                        the games' music is muted (their jingle is replaced): the menu
//                                           music, through the results
//   a preview (X in a popup)                only on the chooser's machine (a local stream), for a few seconds
//
// Rollback. A misprediction can flip the displayed phase for a frame or two. The music follows at once, as
// a sound would be spawned, but what it switched away from is held, not closed: it keeps its place (read
// silently, its picture's clock running) until the switch's tick is confirmed (final_tick), and if the
// rollback takes the switch back, it resumes in step instead of restarting (au_voice_duck's idea). The
// sound replacement is keyed by the event like the games' own sounds (audio.c routes the fx queue's spawn
// and cancel here), so a rollback cancels a replaced sound exactly as it would the original.
//
// Video (FRONTEND §3.14). Music, a track or the background may be a video (theme.h): its
// sound is the music (the same bus, loudness gain and mute), a preview's picture is
// shown by the app (themeview.c, themeplay_picture), the background's goes to the CSS (css_bg_set_video), and the
// Random button's art (random_art: an image or a video, looped and muted) to the button (css_random_set_*).
// A video plays only when this build has video (video_available) and it decodes. Otherwise its [fallbacks] play:
// the still image is shown where the picture would be, the audio file plays as its sound.
//
// Lifecycle (FRONTEND §3.14 "Lifecycle"). A clip decodes pictures only where they can be on screen. The CSS's two
// (the background, the Random button's art) are open on the character select, the stage select (the CSS's out
// transition plays over it, and B goes back) and the results (reopened ahead of the return, so the CSS comes back on
// its picture); LOADING, the match and no session at all close them ("parked": the CSS lets go first, the place is
// kept and the same file resumes there). Music from a video opens its sound alone (the picture stream is discarded by
// the demuxer, no picture decoder exists); only a preview, which is shown, decodes pictures. A
// clip is reused only for the same file (theme, index, content): a theme switch closes the old clips and opens the
// new theme's.
//
// Files come from this machine's theme folders (theme.h).
// Each file's level is normalised (au_clip.h: loudness to AU_CLIP_TARGET_DB, peak under -1 dBFS; a video's
// audio is measured through libav); the gain is kept in the import cache by the file's content hash
// ("themes/gain"), never written into the user's files.
#pragma once
#include "au_mix.h"
#include "fsession.h"
#include "theme.h"

typedef struct ThemePlayer ThemePlayer;
typedef struct Video Video;

ThemePlayer *themeplay_create(void);
void themeplay_destroy(ThemePlayer *tp);
// This machine's theme folders (the app's library; may be NULL). Kept by pointer.
void themeplay_set_lib(ThemePlayer *tp, const ThemeLib *lib);
// The streams this machine plays (bit per stream): its previews are the ones heard here.
void themeplay_set_local(ThemePlayer *tp, u8 streams);
// An offline render (--audio-wav, tests): videos wait for their decoders, so every run is the same.
void themeplay_set_offline(ThemePlayer *tp, bool on);
// The audio output's latency (seconds): a video's pictures wait that long for its sound.
void themeplay_set_latency(ThemePlayer *tp, f32 seconds);
// Once a frame, before rendering: the session (NULL none) decides the music, the background and the map.
// final_tick: the newest confirmed tick (a local session's is its tick): what was switched away from before
// it is let go.
void themeplay_frame(ThemePlayer *tp, const FSession *s, u64 final_tick, u64 now_ms);
// The room theme's look alone (its background, its Random art, cell window, disco, look and style, and what themeplay_def returns), applied
// at once: the app calls it after the frame's ticks and before the frame is drawn, so the frame a switch lands on is drawn in the new theme
// (themeplay_frame, after the draw, applies it again: nothing then changes). NULL session: nothing. FRONTEND "The theme switch".
void themeplay_apply(ThemePlayer *tp, const FSession *s);
// The song heard now, as the UI shows it (title and artist folded to the UI font): what the theme's player has open (the menu
// music, a theme track). False: the theme plays nothing (silence, no theme, or the stage's own music,
// which the game's adapter plays: app_audio_game_music).
// *theme_id: the song's theme (its cover is that theme's file out->art when that is >= 0).
// The room theme in effect now (SessionTheme id; 0: none yet).
u64 themeplay_theme_id(const ThemePlayer *tp);
bool themeplay_now_playing(const ThemePlayer *tp, const FSession *s, SessionSong *out, u64 *theme_id);
// The room theme's definition (this machine's, or the host's once it arrived), NULL none: what the renderer
// reads for its costume rules (models_set_costume_theme).
const ThemeDef *themeplay_def(const ThemePlayer *tp);
// The definition (this machine's) of the theme the session's displayed state is on right now, NULL when it has none here: unlike
// themeplay_def it doesn't wait for themeplay_frame to have seen a changed theme.
const ThemeDef *themeplay_room_def(ThemePlayer *tp, const FSession *s);
// The room theme's folder on this machine (false: the theme isn't here, or none): where its sound pack's files are.
bool themeplay_folder(const ThemePlayer *tp, char *out, size_t n);
// The games' music is muted now (the theme's plays).
bool themeplay_mutes_game_music(const ThemePlayer *tp);
// The theme's music has a source playing now (a file, a video's sound, a game's track; false: silence or none).
bool themeplay_music_on(const ThemePlayer *tp);
// The results screen's music is the game's own (the winner's victory jingle, then the results theme: frontend/resmusic.h, set by
// audio.c each frame before themeplay_frame): the theme plays none there and mutes nothing. Off: its menu music plays as before.
void themeplay_yield_results(ThemePlayer *tp, bool yield);
// Another song has the room (the MLG final blow's): the theme's own music fades out over a few frames and waits at its place until this is off again.
void themeplay_hush(ThemePlayer *tp, bool hush);
// The bus volumes and master (the local settings), applied to its mixer.
void themeplay_volumes(ThemePlayer *tp, f32 master, f32 sfx, f32 voice, f32 music);
// Add `frames` stereo frames of its mix into out.
void themeplay_render_add(ThemePlayer *tp, f32 *out, u32 frames);

// The sound replacement (themesnd.h): the clip for an event under the room theme's map, -1 none (or not
// decoded yet: the game's own sound then plays). Start / cancel it as a voice on the theme's mixer.
s32 themeplay_replace(ThemePlayer *tp, const SimEvent *ev);
u32 themeplay_clip_start(ThemePlayer *tp, s32 file, bool voice);
void themeplay_clip_cancel(ThemePlayer *tp, u32 handle);

// The picture to show over the screen now (the app's themeview.c draws it): the
// chooser's preview (preview = true, shown by the popup). A video (video_picture), or a fallback still's
// bytes (PNG/JPEG, key names them for a texture cache). False when there is none.
typedef struct ThemePicture {
    Video *video;
    const u8 *still;
    size_t still_len;
    u64 still_key;
    bool preview;
} ThemePicture;
bool themeplay_picture(ThemePlayer *tp, ThemePicture *out);
// The theme's image background as a still (an image file's bytes, or a video background's fallback still), for the match's set stage
// behind its silhouette (themeview_backdrop). Only `still*` is set. False: the theme has no image background, or its file isn't here.
bool themeplay_bg_still(ThemePlayer *tp, u64 theme_id, ThemePicture *out);

// What it plays now (logs, tests): the theme id and file of the music (-1 none), whether it is a preview.
typedef struct ThemePlayStatus {
    u64 theme;
    s32 file;
    bool preview, owned;
    u32 musics_started, previews, clips, replaced;
    const char *bg;
    // video: whether the music is a video, or its fallback (and which files: the fallback's sound, its still)
    bool video, fallback;
    s32 sound, still;
    bool held;                  // something switched away from, not confirmed yet
    u32 videos_opened, fallbacks, video_failures, resumed;
    const char *random_art;     // the Random button's (theme.toml random_art): "video", "parked", "still", "image" or "none"
    bool music_picture;         // the music's clip decodes pictures (only a preview: shown)
    u32 css_videos_open;        // the CSS's clips open now (the background, the Random button's art): none outside css_screens
    bool windowed;              // the music has a window (its `end`, or a game track's `start`: theme.h)
    u32 seams;                  // ... the times it looped back from its end to its start
    bool win_done;              // ... it played to its end (a song that doesn't loop: silent after)
} ThemePlayStatus;
ThemePlayStatus themeplay_status(const ThemePlayer *tp);
