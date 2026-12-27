// au_clip.h — audio files from outside the games (UI themes' music and clips: research/ui/party_flow.md):
// WAV, Ogg Vorbis and MP3, decoded by small vendored single-file decoders (engine/audio/vendor: dr_wav,
// dr_mp3, stb_vorbis; public domain or MIT-0), Ogg Opus (.opus) by libopus (the system's, as Ultimate's music: built
// with AU_HAVE_OPUS; without it an Opus file doesn't decode) under a small Ogg demuxer of its own (streamed a packet at a
// time, as the others are: a song isn't decoded whole when it starts), and a loudness measure so a theme's files play at
// one level.
// Presentation only: headless, no SDL, never sim code (libm is fine here).
#pragma once
#include "au_mix.h"

typedef enum AuClipFormat { AU_CLIP_UNKNOWN, AU_CLIP_WAV, AU_CLIP_OGG, AU_CLIP_MP3, AU_CLIP_OPUS } AuClipFormat;
// The format by its bytes (RIFF/WAVE, OggS (Opus when its first packet is OpusHead, else Vorbis), an ID3 tag or an MPEG
// audio frame sync).
AuClipFormat au_clip_format(const u8 *b, size_t n);

// The whole file decoded: interleaved s16, 1 or 2 channels (more are folded to stereo), at its own rate.
// Heap (free()); NULL when it doesn't decode.
s16 *au_clip_decode(const u8 *b, size_t n, u32 *frames, u32 *channels, u32 *rate);

// Loudness, an approximation of an integrated loudness (ITU-R BS.1770 without its K-weighting filter):
// 400 ms blocks (75% overlap) of the channels' mean square, gated at -70 dBFS and then 10 dB under the
// gated mean. In dBFS (-100 for silence). *peak gets the largest |sample| (0..1).
f32 au_clip_loudness(const s16 *pcm, u32 frames, u32 channels, u32 rate, f32 *peak);
#define AU_CLIP_TARGET_DB (-18.0F)      // what themes are normalised to
#define AU_CLIP_PEAK_CEILING 0.89F      // -1 dBFS: the gain never lifts a peak above it
// The gain that brings a file of that loudness and peak to target_db, held so peak x gain <= ceiling.
f32 au_clip_norm_gain(f32 loudness_db, f32 peak, f32 target_db, f32 ceiling);
// Scale samples in place (clamped).
void au_clip_apply_gain(s16 *pcm, size_t samples, f32 gain);

// A streaming decoder for music (a long file isn't decoded whole): stereo s16 at the file's rate, the gain
// applied, looping when asked. `b` must outlive it.
typedef struct AuClipStream AuClipStream;
AuClipStream *au_clip_stream_open(const u8 *b, size_t n, bool loop, f32 gain);
u32 au_clip_stream_rate(const AuClipStream *s);
// Frames written (fewer: the end, without looping).
u32 au_clip_stream_read(AuClipStream *s, s16 *out, u32 frames);
// Seek to `seconds` into the file (a song's start: no samples are cut, the decoder resumes there). False when the
// file is shorter or the decoder can't: it then plays from the beginning. 0 (or less) is the beginning. A loop still comes
// back around to the file's start.
bool au_clip_stream_seek(AuClipStream *s, f64 seconds);
bool au_clip_stream_ended(const AuClipStream *s);
// The file's length in seconds (0 unknown). An MP3 is scanned for it (its frames parsed from the start, then the decoder
// goes back to where it was): call it before seeking far in.
f64 au_clip_stream_length(AuClipStream *s);
void au_clip_stream_close(AuClipStream *s);
// As the mixer's music source (au_music_play).
AuStream au_clip_stream_au(AuClipStream *s);

#define AU_CLIP_END_FADE_S 0.5          // a song's end (theme.h `end`): the fade out over its last half second, everywhere it plays
// A song's `start` and `end` on a decoded clip (a one-shot: the night victory screen's jingle): the frames before start_s
// dropped, those from end_s on dropped, and the last fade_s before the end faded out (linear). end_s <= 0 or past the end:
// the clip's own end (no fade); a start at or past the end: nothing changes. `pcm` is interleaved, `ch` channels; *frames
// is updated (the buffer isn't reallocated).
void au_clip_window_pcm(s16 *pcm, u32 *frames, u32 ch, u32 rate, f64 start_s, f64 end_s, f64 fade_s);
