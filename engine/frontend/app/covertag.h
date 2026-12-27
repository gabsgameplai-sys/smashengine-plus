// covertag.h — a song file's embedded cover picture: an MP3's ID3v2 APIC (v2.3, v2.4) or PIC (v2.2) frame, a FLAC file's PICTURE block.
// The Rhythm Game's song select (rhgame.h rhg_track_art) falls back on it when a song has no picture of its own. Presentation only; the
// bytes it returns are the picture file's (PNG or JPEG), decoded by the caller (songart.c). The front cover (picture type 3) wins over others.
#pragma once
#include <stddef.h>

#include "sm_types.h"

// In `b` (the file's first n bytes: the tag or the metadata blocks): the picture's bytes at b + *off, *len long. False: none (or the tag
// is cut short, or unsynchronised).
bool covertag_find(const u8 *b, size_t n, size_t *off, size_t *len);
// The picture of the file at `path`: only the tag is read (at most COVERTAG_MAX_BYTES). The caller frees it. NULL: none.
#define COVERTAG_MAX_BYTES (24u << 20)
u8 *covertag_read(const char *path, size_t *len);
