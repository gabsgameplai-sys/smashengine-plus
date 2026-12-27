// au_idsp.h — Namco's IDSP: DSP ADPCM (au_dsp.h) in a small big-endian wrapper. Smash 4 packs it in
// its .nus3bank banks (every sound effect, voice and song), Ultimate in its .nus3audio banks (sound
// effects and voices; its songs are Opus). research/survey/audio.md §1.
//
// Layout (tier 4: vgmstream src/meta/ngc_dsp_std.c init_vgmstream_idsp_namco; checked on both games'
// banks, research/{sm4sh,ultimate}/claims.toml *.audio.idsp):
//   0x00 "IDSP", 0x04 0, 0x08 channels, 0x0C sample rate, 0x10 samples, 0x14 loop start, 0x18 loop end
//   (samples), 0x1C interleave (bytes; 0 = each channel's data whole, its size at 0x2C), 0x20 the first
//   channel's DSP header, 0x24 the spacing of the channel headers, 0x28 the data's start, 0x2C a
//   channel's data size.
//   Each channel's header is the standard 0x60-byte DSP header: 0x00 samples, 0x04 nibbles, 0x08 rate,
//   0x0C loop flag (u16), 0x10 loop start / 0x14 loop end / 0x18 start (nibble addresses), 0x1C 16
//   coefficients, 0x3E the first frame's header byte, 0x40 / 0x42 its history.
//   Data: channel c's bytes k .. k + interleave - 1 of each block sit at
//   start + (block * channels + c) * interleave (interleave 0: at start + c * channel size).
// Decoding is au_dsp's; this only finds the frames.
#pragma once
#include "au_dsp.h"

#define AU_IDSP_MAX_CH 8

typedef struct AuIdsp {
    const u8 *data;        // the whole IDSP (borrowed)
    u32 size;
    u32 channels, rate, samples;
    u32 interleave;        // bytes per channel block, or 0 (each channel's data whole)
    u32 start, chan_size;  // the data's offset; a channel's size (interleave 0)
    bool loop;
    u32 loop_start, loop_end;   // samples (loop_end: the last sample played before the jump back)
    AuDspState init[AU_IDSP_MAX_CH];   // coefficients and the first frame's state
} AuIdsp;

// Parse the header of an IDSP at b (size bytes). False if it isn't one or it is out of bounds.
bool au_idsp_parse(const u8 *b, u32 size, AuIdsp *out);
// The byte offset of channel c's ADPCM frame f (8 bytes), or size if past the data.
u32 au_idsp_frame_offset(const AuIdsp *h, u32 c, u32 f);
// Decode the whole sound: interleaved 16-bit PCM of min(channels, 2) channels (malloc'd; NULL on
// error). *frames gets the sample frames written, *channels the channel count of the output.
s16 *au_idsp_decode_all(const AuIdsp *h, u32 *frames, u32 *channels);

// A streaming decoder (a song): stereo frames on demand, looping as the header says. The IDSP stays
// the caller's (it must outlive the stream).
typedef struct AuIdspStream {
    AuIdsp h;
    AuDspState st[2], loop_st[2];
    bool loop_saved;
    u32 frame;             // the next ADPCM frame to decode
    s16 buf[2][14];        // the current frame's samples
    u32 buf_n, buf_at;     // samples in buf, the next one out
    u32 pos;               // the sample buf[.][0] is
} AuIdspStream;

void au_idsp_stream_init(AuIdspStream *s, const AuIdsp *h);
// Fill `frames` interleaved stereo frames (mono doubled); fewer at the end of an unlooped sound.
u32 au_idsp_stream_read(AuIdspStream *s, s16 *out, u32 frames);
