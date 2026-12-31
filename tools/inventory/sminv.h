// sminv.h — the stage and music inventory's C helper (tools/inventory/inventory.py runs it; FRONTEND §3.16).
// Headless, presentation-side only: it reads the games' data and the packs' files through the engine's own
// readers and decoders and writes preview clips and images (inside or outside the repo). It never plays anything: clips
// are encoded to files (ffmpeg, libopus) and nothing opens an audio device.
//
// The core (sminv.c):
//   sminv stages [GAMES]              every game's stage list as the session loads it (session_content_part_load):
//                                     "game<TAB>gkind<TAB>engine name<TAB>label<TAB>ok" lines
//   sminv clip FORMAT IN OUT.ogg      decode IN (a loose file) with FORMAT's decoder, write a preview clip
//   sminv clip-many FORMAT            the same for "IN<TAB>OUT" lines on stdin (OUT "-": info only, no clip)
//                                     Each prints one JSON object per input:
//                                     {"in":..,"ok":true,"rate":..,"channels":..,"frames":..,"loop_start":..,
//                                      "loop_end":..,"seconds":..,"clip":"OUT"|null,"gain_db":..,"err":..}
//   sminv <family> ...                a family's own commands (sminv_<family>.c), e.g. reading a game image;
//                                     the clip options reach them as $SMINV_SECS, $SMINV_START, $SMINV_KBPS
//
// Clip options (before FORMAT): --secs N (30), --start SEC (0), --kbps N (40). A clip is the first N seconds
// (from --start), loudness-normalised the way UI themes are (au_clip_loudness / au_clip_norm_gain: -18 dBFS,
// peaks under -1 dBFS), faded out over its last 2 s, encoded Ogg/Opus mono-or-stereo at 48 kHz.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "sm_types.h"

// A decoded music stream: stereo interleaved s16 at `rate`.
typedef struct InvAudio {
    u32 rate;
    u32 channels;        // the source's (1 or 2; more are folded by the decoder)
    s64 frames;          // the whole song's length in frames (one pass, no loop), -1 unknown
    s64 loop_start;      // loop points in frames, -1 none
    s64 loop_end;
    void *user;
    u32 (*read)(void *user, s16 *out, u32 frames);   // stereo s16; returns frames written, 0 at the end (never loops)
    void (*close)(void *user);                       // frees user (and anything it holds); may be NULL
} InvAudio;

// A format's decoder over a loose file's bytes. `b` stays valid until close (the core frees it after).
typedef bool (*InvAudioOpen)(const u8 *b, size_t n, InvAudio *out, char *err, size_t errlen);

typedef struct InvFormat {
    const char *name;    // "hps", "brstm", "idsp", "nus3audio", "ffmpeg" (anything ffmpeg reads: ogg, wav, mp3...)
    InvAudioOpen open;
} InvFormat;

typedef struct InvClipOpts {
    f32 secs;            // clip length (30)
    f32 start;           // seconds into the song (0)
    s32 kbps;            // Opus bitrate (40)
} InvClipOpts;

typedef struct InvClipInfo {
    u32 rate, channels;
    s64 frames, loop_start, loop_end;
    f32 gain_db;
    bool clipped;        // a clip file was written
} InvClipInfo;

// Encode a clip of `a` to `out` (NULL: only fill the info). Closes `a`. True on success (err otherwise).
bool inv_clip_encode(InvAudio *a, const char *out, const InvClipOpts *o, InvClipInfo *info, char *err, size_t errlen);
// One JSON line for a result on stdout (the format clip-many prints).
void inv_clip_print(const char *in, const char *out, bool ok, const InvClipInfo *info, const char *err);
// The format by name (NULL unknown).
const InvFormat *inv_format(const char *name);
// A whole file (malloc'd), NULL on failure.
u8 *inv_read_file(const char *path, size_t *size);
// Decode a file ffmpeg reads on its own (ogg, wav, mp3, brstm...) through an ffmpeg pipe (the "ffmpeg" format;
// path-based, so it takes the path rather than bytes).
bool inv_ffmpeg_open(const char *path, InvAudio *out, char *err, size_t errlen);
// A JSON string literal of s (escaped) to f.
void inv_json_str(FILE *f, const char *s);

// --- the families (each file owns its formats and commands) -------------------------------------------
// Each returns its formats (NULL-terminated) and handles "sminv <family> ..." (argv[0] is the family name);
// a family without commands returns 2 ("no such command").
const InvFormat *const *inv_formats_ssb64(void);
const InvFormat *const *inv_formats_melee(void);
const InvFormat *const *inv_formats_brawl(void);
const InvFormat *const *inv_formats_sm4sh(void);
const InvFormat *const *inv_formats_ult(void);
int inv_main_ssb64(int argc, char **argv);
int inv_main_melee(int argc, char **argv);
int inv_main_brawl(int argc, char **argv);
int inv_main_sm4sh(int argc, char **argv);
int inv_main_ult(int argc, char **argv);
