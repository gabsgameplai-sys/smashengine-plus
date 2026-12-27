// ult_audio_opus.h — Ultimate's songs: the Namco "OPUS" entry of a stream:/sound/bgm .nus3audio
// (ult_audio_data.h), decoded with libopus (BSD-3, a system library; research/survey/audio.md §1) as a
// looping pull stream for the mixer's music (au_mix.h AuStream). Without libopus at build time
// (ULT_HAVE_OPUS unset) every song is silent: ult_opus_open returns NULL.
//
// Looping: the decoder passes the loop start on its way through the song the first time; the
// packet it was in and a copy of the decoder's state then are kept (libopus's state is one flat
// block, opus_decoder_get_size), so each loop resumes from there with no seek.
#pragma once
#include "sm_types.h"

typedef struct UltOpusStream UltOpusStream;

bool ult_opus_available(void);
// entry: the OPUS entry's bytes (kept by the caller for the stream's life).
UltOpusStream *ult_opus_open(const u8 *entry, u32 size);
u32 ult_opus_rate(const UltOpusStream *s);
// Interleaved stereo frames (mono doubled); fewer only at the end of an unlooped song or a bad packet.
u32 ult_opus_read(UltOpusStream *s, s16 *out, u32 frames);
void ult_opus_close(UltOpusStream *s);
// Packets decoded so far, and the song time (samples, the pre-skip removed) of the next sample (tests).
u32 ult_opus_packets(const UltOpusStream *s);
s64 ult_opus_tell(const UltOpusStream *s);
