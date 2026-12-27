// n64seq.h — an N64 sequence player: libultra's n_audio (the compressed-MIDI "CSP" sequence player over the
// synth's voices, envelopes and effect unit), reimplemented from the decomp for the games that sequence their music
// the N64 way. Written for SSB64 (S1_music.sbk on B1_sounds1.ctl/.tbl), which is its only user, but nothing here knows
// that game: it takes the three files as bytes.
//
// What it is (ref: ssb64 src/libultra/n_audio: n_env.c n_csplayer / n_csq / n_event / the synth, n_seqplayer.c,
// src/sys/audio.c syAudioInitOsc; research is not read):
//   - N64Bank: an ALBankFile (.ctl) over its wave table (.tbl): instruments, sounds (envelope, key map, pan, volume) and
//     VADPCM waves decoded once to PCM (a wave's loop start/end/count kept);
//   - N64Seq: one sequence (ALCMidiHdr + compressed track events: running status, backup references, loop start and end
//     with counts, note-on with a duration) played by the CSP: tempo, the controllers the game uses (volume 7, pan 10,
//     priority 16, sustain 64, effect send 91, bend range 20, master volume 21, the wet and dry sends 22 and 23, priority
//     25), program change, pitch bend, channel pressure (SSB64 scales the vibrato by it), polyphonic pressure; per note
//     an attack / decay / release envelope, the instrument's tremolo and vibrato oscillators (syAudioInitOsc), the
//     key map's base key and detune; end of sequence and its tail;
//   - the synth: up to 16 physical voices (n_alSynAllocVoice's priority stealing, a stolen voice ramped out and the new
//     one started 512 samples later), each a resampled wave at its pitch ratio with the envmixer's exponential volume
//     ramps (_getRate), its equal-power pan table, a dry and a wet send, and the effect unit (n_alFxPull) with the delay
//     sections SSB64's AL_FX_CUSTOM parameters give (dSYAudioCustomFXParams);
//   - output: stereo s16 at N64SEQ_RATE (32 kHz, the synth's rate), pulled in chunks (AuStream.read's shape).
//
// Approximations: the resampler is linear (the RSP's is a 4-tap polyphase); a voice's volume ramps run per sample, not
// per 8; events are processed at 16-sample boundaries as the lib's updates are; the effect unit runs per sample, not per
// 184-sample block (the same result: every delay is longer than a block); the event queue holds 256 events where the game
// holds 64; the synth's voices are the music's alone (the game shares 16 with the sound effects). Deterministic: no
// randomness, no clock, the same bytes give the same samples.
//
// Presentation only (audio): libm is used. Never touches a sim.
#pragma once
#include "sm_types.h"

#define N64SEQ_RATE 32000
#define N64SEQ_MAX_CHANNELS 16
#define N64SEQ_VOLUME_FULL 0x7FFF

typedef struct N64Bank N64Bank;
typedef struct N64Seq N64Seq;

// A parsed bank: copies what it needs, keeps no pointer into ctl or tbl. NULL (nothing allocated) if the files don't parse.
N64Bank *n64bank_new(const u8 *ctl, u32 ctl_size, const u8 *tbl, u32 tbl_size);
void n64bank_free(N64Bank *b);
typedef struct N64BankInfo {
    u32 rate;              // the ALBank's sample rate
    u32 ninst;             // instrument slots (some are empty)
    u32 ninst_used;
    u32 nsounds;           // sounds in all instruments (a percussion's too)
    u32 nwaves;            // distinct wavetables
    u32 nloops;            // of them with a loop
    bool percussion;
} N64BankInfo;
N64BankInfo n64bank_info(const N64Bank *b);

// An ALSeqFile (.sbk): its sequence `index` (the ALCMidiHdr-prefixed bytes) as a range of `sbk`. False if out of range.
u32 n64sbk_count(const u8 *sbk, u32 size);
bool n64sbk_seq(const u8 *sbk, u32 size, u32 index, u32 *off, u32 *len);

typedef struct N64SeqConfig {
    u32 max_voices;        // the sequence player's virtual voices (the game: 24), 0: 24
    u32 max_pvoices;       // the synth's physical voices (the game: 16, shared with its sound effects), 0: 16
    u32 volume;            // the player's volume, 0..0x7FFF (0: 0x7FFF; a match plays it at 0x7800)
    bool reverb;           // the effect unit (SSB64 runs AL_FX_CUSTOM)
    f32 gain;              // the output's gain on the synth's scale, 0: N64SEQ_DEFAULT_GAIN
    f32 speed;             // tempo multiplier (D_8003D318), 0: 1
} N64SeqConfig;
#define N64SEQ_DEFAULT_GAIN 1.0F

// A player over `bank` (which must outlive it) for the compressed sequence bytes cseq[0..len) (copied: the player writes its
// loop counters into its copy, as the game does into RAM). It starts playing at once. NULL if the sequence doesn't parse.
N64Seq *n64seq_new(const N64Bank *bank, const u8 *cseq, u32 len, const N64SeqConfig *cfg);
void n64seq_free(N64Seq *s);

// Interleaved stereo s16 at N64SEQ_RATE: up to `frames`, returns the frames written (fewer: the sequence ended, its tail
// included; then 0 for good).
u32 n64seq_render(N64Seq *s, s16 *out, u32 frames);
// The sequence has ended and its voices are gone (AL_STOPPED after playing): the cue for whatever follows a jingle.
bool n64seq_stopped(const N64Seq *s);
// The player's volume (n_alCSPSetVol), 0..0x7FFF; live voices follow.
void n64seq_set_volume(N64Seq *s, u32 volume);
// Once a loop end has gone back: the sequence time (seconds from its start) of the first loop start and of that loop end: what a stage theme
// repeats. False before then, and for a sequence that doesn't loop.
bool n64seq_loop_info(const N64Seq *s, f32 *start_s, f32 *end_s);
// Live synth voices now, the notes refused (no free voice), and the events dropped (queue full).
u32 n64seq_voices(const N64Seq *s);
u32 n64seq_refused(const N64Seq *s);
u32 n64seq_dropped(const N64Seq *s);
