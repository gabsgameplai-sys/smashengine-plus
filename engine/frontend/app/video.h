// video.h — video clips for the UI themes (research/ui/party_flow.md, FRONTEND §3.14): libav (FFmpeg) when
// the build has it (CMake SM_VIDEO, default ON), else every open fails and the themes play their fallbacks.
// Presentation only: nothing here reaches synced state, and nothing here is sim code.
//
// Ported from the foxserver player (src/av_play.c, docs/reference/40-av-player.md): one demux thread and one
// decode thread per stream, packet queues tagged with a generation that a seek bumps (a decoder flushes when
// it sees a new one, stale frames are dropped), VideoToolbox decode on the Mac (D3D11VA on Windows when the
// trimmed FFmpeg has it), swscale/swresample. What differs:
//   - The audio is not an SDL stream: it is a pull source for our mixer (video_audio, an AuStream), so the
//     theme mixer's buses, the dummy driver, --audio-wav renders, the loudness gain and the music mute apply.
//   - The clock is the caller's: video_tick(now_ms) with real milliseconds, or an offline render's (its
//     frames), so a WAV render and a screenshot see the same picture every run (video_set_blocking makes
//     the reads wait for the decoders instead of dropping).
//   - Pictures come out as RGBA at a capped size (VideoOpen.max_w/max_h) for a GL texture (the app's
//     themeview.c, cssview.c), with an optional small luminance map (the character select's waves).
//   - Loops are seamless: at the end the demuxer rewinds and every packet of the next pass carries the
//     pass's length, so pictures and samples keep one continuous timeline (the audio is padded to the pass).
//   - Dropped: the read-ahead ring, the chunked/encrypted sources, track and language pickers, the iOS
//     audio path, the unwatched-wall logic (replaced by VIDEO_AUTO_PAUSE below) and the stall trace.
//
// Hardening (every open, video_probe and video_decode_audio alike):
//   - bytes come only through our own AVIO callbacks over a memory buffer or one file; libav's protocols are
//     never used (protocol_whitelist "none", and io_open refuses any nested open: no HLS segments, no concat
//     entries, no mov data references);
//   - the demuxers are format_whitelist'ed to mov/mp4, matroska/webm, ogg, mp3 and wav (no playlists), and the
//     decoders to h264, hevc, vp8, vp9, av1, aac, mp3, opus, vorbis, flac and PCM (by codec id, too);
//   - caps: VIDEO_MAX_BYTES, VIDEO_MAX_W x VIDEO_MAX_H, VIDEO_MAX_SECONDS;
//   - any decode or read error marks the clip failed (video_failed): the caller shows its fallback.
#pragma once
#include "au_mix.h"
#include "sm_types.h"

#define VIDEO_MAX_BYTES ((u64)256 << 20)   // a clip's file
#define VIDEO_MAX_W 3840                   // 4K
#define VIDEO_MAX_H 2160
#define VIDEO_MAX_SECONDS 600.0
#define VIDEO_LUMA_W 160                   // the luminance map (the CSS's BG_LUM_W x BG_LUM_H)
#define VIDEO_LUMA_H 90

typedef struct Video Video;

// Whether this build plays video (SM_VIDEO), and the libav versions it runs ("" without).
bool video_available(void);
const char *video_version(void);

// Where the bytes come from: a memory buffer (borrowed: it must outlive the clip) or a file.
typedef struct VideoSource {
    const u8 *bytes;
    size_t len;
    const char *path;   // used when bytes is NULL
} VideoSource;

enum {
    VIDEO_PICTURE = 1 << 0,     // decode the picture (else the audio only: a music track)
    VIDEO_AUDIO = 1 << 1,       // decode the audio (else a muted picture: a background)
    VIDEO_LOOP = 1 << 2,
    VIDEO_LUMA = 1 << 3,        // keep a VIDEO_LUMA_W x VIDEO_LUMA_H luminance map of each picture
    VIDEO_AUTO_PAUSE = 1 << 4,  // pause while nobody asks for pictures (a background behind other screens)
};
typedef struct VideoOpen {
    u32 flags;
    u32 max_w, max_h;           // the pictures fit inside (0: 1280 x 720)
    f32 gain;                   // the audio's gain (the loudness normalisation)
    f32 picture_delay;          // seconds the pictures wait for the audio's output latency
} VideoOpen;

// Open a clip and start decoding. NULL (and err) when it can't be played: not a file the whitelists take,
// over a cap, no stream of the kinds asked for, or a build without video.
Video *video_open(const VideoSource *src, const VideoOpen *o, char *err, size_t errlen);
void video_close(Video *v);

// What a clip holds without playing it (tests, the log): whether it opens, its streams and size.
typedef struct VideoInfo {
    bool picture, audio;
    u32 w, h;
    f64 duration;               // seconds (0 unknown)
    char format[24], vcodec[24], acodec[24];
} VideoInfo;
bool video_probe(const VideoSource *src, VideoInfo *out, char *err, size_t errlen);

// The audio track decoded whole (at most max_seconds of it): stereo s16 at AU_RATE, heap; NULL without one.
// For the loudness measure (au_clip_loudness).
s16 *video_decode_audio(const VideoSource *src, f64 max_seconds, u32 *frames);

// --- playback (the caller's thread: the app's main thread) ---
// Advance the clock to now_ms (the first call starts it, once the decoders have something) and take the
// picture that is due. Once a frame, before video_picture.
void video_tick(Video *v, u64 now_ms);
void video_pause(Video *v, bool paused);
void video_seek(Video *v, f64 seconds);
void video_set_loop(Video *v, bool loop);
void video_set_gain(Video *v, f32 gain);
// Offline renders: the reads wait (bounded) for the decoders, so every run sees the same frames.
void video_set_blocking(Video *v, bool on);
// The picture due now: RGBA (w x h, rows top-down), a serial that changes with every new picture; NULL
// before the first. Marks the clip watched (VIDEO_AUTO_PAUSE).
const u8 *video_picture(Video *v, u32 *w, u32 *h, u32 *serial);
// The current picture's luminance map (VIDEO_LUMA), rows top-down, 0..1; NULL before the first picture.
const f32 *video_luma(Video *v, u32 *serial);
f64 video_position(const Video *v);
f64 video_duration(const Video *v);
bool video_has_picture(const Video *v);
bool video_has_audio(const Video *v);
// A clip without VIDEO_LOOP that has played out (its pictures shown and its audio consumed).
bool video_ended(Video *v);
// A read or decode error: the clip is no use (the caller's fallback plays instead).
bool video_failed(Video *v);
// The audio as the mixer's music source: stereo s16 at AU_RATE, the gain applied, silence until the clip
// starts and while it is paused. The stream reports its end (fewer frames) once a non-looping clip's
// audio has played out.
AuStream video_audio(Video *v);

typedef struct VideoStats {
    u32 pictures, dropped;      // pictures shown, pictures skipped (late or stale)
    u64 audio_frames;           // audio frames the mixer read
    u32 underruns;              // reads the decoder hadn't filled
    u32 loops, seeks;
    bool hardware;              // the first picture came from the hardware decoder
    char decoder[24];
} VideoStats;
VideoStats video_stats(Video *v);
