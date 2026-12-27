// vmask.h — a video-mask match's mask (research/crossgame.md §21, sm_vmask.h): the user's black-and-white video,
// preprocessed once into a 1-bit low-resolution picture per video frame.
//
// The video is the user's own file, named at run time (--video PATH); it is never copied anywhere. ffmpeg (the CLI:
// $SM_FFMPEG, else on PATH, else /opt/homebrew/bin, /usr/local/bin) decodes it at its own frame rate (ffprobe's
// r_frame_rate, constant), scaled by area averaging to VMASK_W pixels across (the height by the video's aspect, even)
// in grey; a pixel is white when its grey is at least half (128 of 255). The result is kept in the import cache:
// <cache root>/videomask/<key>.smvm, the key the video's content fingerprint (sm_cache_fingerprint_content: its size
// and its bytes, all of them up to 64 MB) mixed with the settings and VMASK_FORMAT, so a run on the same file reads it
// back (a missing, stale or damaged entry is rebuilt). Never under /tmp, never in the repo.
//
// File (little-endian): "SMVM", u32 VMASK_FORMAT, u32 w, h, fps_num, fps_den, nframes, threshold, u64 key, u64 mask
// hash (vmask_hash), then nframes * stride bytes.
//
// Not sim code: it runs at match setup, outside the tick.
#pragma once
#include "sm_vmask.h"

#define VMASK_W 128          // the mask's width in pixels (4:3 video: 128 x 96)
#define VMASK_THRESHOLD 128  // grey >= this is white
#define VMASK_FORMAT 1
#define VMASK_MAX_FRAMES (60 * 60 * 30)   // 30 minutes at 60 fps

// An owned mask (the VMask points into `data`).
typedef struct VMaskFile {
    VMask m;
    u8 *data;
    u64 key;                 // the cache key (the video's fingerprint and the settings)
    char cache_path[1024];   // where it is kept
    bool from_cache;
} VMaskFile;

// progress(user, done, total): frames decoded so far (total the probe's estimate, 0 unknown); may be NULL.
typedef void (*VMaskProgress)(void *user, u32 done, u32 total);

// The mask of the video at `path`: read from the cache, or decoded and written there. False with err (no ffmpeg, a
// file it can't decode, no video stream, too long).
bool vmask_prepare(const char *path, VMaskFile *out, VMaskProgress progress, void *user, char *err, size_t errlen);
// Decode only (no cache): what vmask_prepare does on a miss.
bool vmask_decode(const char *path, VMaskFile *out, VMaskProgress progress, void *user, char *err, size_t errlen);
void vmask_free(VMaskFile *f);
// The cache file's bytes and back (tests).
bool vmask_save(const VMaskFile *f, const char *path);
bool vmask_load(VMaskFile *f, const char *path, u64 key);
