// ult_audio_data.h — Ultimate's sound files, parsed (presentation side; research/survey/audio.md §2
// Ultimate). No decoding policy here, only the formats (claims ult.audio.*):
//
//   .nus3audio (little-endian; tier 4: nus3audio-rs, checked on the banks we read): "NUS3", u32 size,
//     "AUDIINDX" u32 4, u32 count; "TNID" (ids), "NMOF" (u32 name offsets), "ADOF" (u32 offset, u32 size
//     per entry: the entry's bytes, absolute), "TNNM" (names, NUL-terminated), "JUNK", "PACK".
//     Sound banks hold IDSP entries (au_idsp.h); the songs (stream:/sound/bgm) one "OPUS" entry.
//   .tonelabel: u32 1, u32 count, count x {u32 CRC-32, u8 length, u16 index (LE), u8 0}, sorted by
//     hash40 = length << 32 | CRC-32 (the label's). An ACMD sound label -> the bank's entry index.
//   .sqb (sound sequences): "SQB\0", u16 1, u16 count, u32 0x14, count u32 offsets from 0x20 (in the
//     layout the files show: +0x0C), each sequence {u32 CRC-32, u32 length, u16 2, u16 n, u32 0} then n
//     x {u32 CRC-32, u32 length, u16 1, u16 weight, u32 0, u32 0}: PLAY_SEQUENCE's label and its weighted
//     choices (a choice that names no sound is silence).
//   "OPUS" (Namco, big-endian): 0x08 samples, 0x0C channels, 0x10 rate, 0x14 loop start, 0x18 loop end
//     (0 = no loop), 0x20 the offset of the Switch Opus header (from the entry's start): 0x80000001 {0x09
//     channels, 0x0C rate, 0x10 data chunk offset, 0x1C pre-skip}, and at that offset 0x80000004 {u32
//     size} then packets {u32 BE size, u32 BE final range, size bytes of Opus}. (vgmstream opus.c
//     init_vgmstream_opus_nus3 / init_vgmstream_opus.)
#pragma once
#include "sm_types.h"

typedef struct UltNus3Audio {
    u32 n;
    const u8 *file;
    u32 size;
    u32 *off, *len;        // each entry's bytes
    const char **name;     // each entry's name (into file), "" if none
} UltNus3Audio;

bool ult_nus3audio_parse(const u8 *b, u32 size, UltNus3Audio *out);
void ult_nus3audio_free(UltNus3Audio *a);

typedef struct UltToneLabel {
    u32 n;
    u64 *hash;             // sorted
    u16 *index;
} UltToneLabel;

bool ult_tonelabel_parse(const u8 *b, u32 size, UltToneLabel *out);

// .nus3bank (little-endian; tier 3, read off the files: claim ult.audio.nus3bank-tone-volume): "NUS3", u32 size, "BANKTOC ",
// u32 toc size, u32 n, n x {4cc, u32 size}; the chunks follow in that order, each {4cc, u32 size, data}. TONE: u32 count, count x
// {u32 offset, u32 size} from the chunk's data; a tone: +0x0C u8 name length (with its NUL), +0x0D the name, padded to 4, then
// 16 bytes, then the tone's volume (f32, dB: Mario's steps -5.5, Final Destination's thunder +12). A tone under 0x20 bytes is an
// empty slot. Fills hash (hash40 of the tone's name) and db; returns how many.
u32 ult_nus3bank_volumes(const u8 *b, u32 size, u64 *hash, f32 *db, u32 cap);
// A tone's playback parameters (tier 3, read off the files: claim ult.audio.nus3bank-tone-params). After the volume (v, as above):
// v + 8 f32 the pitch in cents (multiples of 100, -600 .. +600 in the fighters' banks), v + 32 u32 the fade-in in ms (0 for 97% of the
// tones), v + 36 u32 the release (the fade-out on a stop) in ms (20 for 94%). Piranha Plant's se_packun_special_H01 / H03 / H04 are one
// looping recording at -2.8 / -10.9 / -8.4 dB, -200 / -600 / -600 cents, in 100 / 100 / 300 ms, out 500 / 20 / 600 ms. Fills out[i]
// for TONE i < n (ok 0: an empty slot, a container, out of range); returns the chunk's tone count (0 none).
typedef struct UltToneParam {
    f32 db, cents;
    u16 attack_ms, release_ms;
    u8 ok;
} UltToneParam;
u32 ult_nus3bank_params(const u8 *b, u32 size, UltToneParam *out, u32 n);
// Container tones (tier 3, read off the files: claim ult.audio.nus3bank-containers): a tone whose flags byte (+7) lacks 0x80 has its
// name at +0x08 (u8 length with its NUL, the name; a stream tone's at +0x0C), then, aligned to 4: u32 kind, u32 size, and for kind 1
// (layered: every child plays at once) u32 -1, u32 n, for kind 3 (random: one child by weight) u32 n, u32 (0 .. 3, not read); then
// n x {u32 next, u32 a, u32 b, u32 tone}: kind 1 a = 0, b = f32 1.0; kind 3 a = f32 the child's chance among those after it,
// b = u32 its weight. The tone indexes the bank's TONE list, which is the .nus3audio's entry order. Children may be containers
// (65 of the 272 in the fighters' banks): Link's se_link_landing02 layers _ft with _soubi, which picks one of _soubi_01 .. 03;
// Joker's VC_JACK_RND_ATTACK_S picks vc_jack_attack01 .. 03 (weight 1) or vc_jack_silent_01 / 02 (weight 2).
#define ULT_TONE_LAYERED 1
#define ULT_TONE_RANDOM 3
typedef struct UltToneTree {
    u32 n;                 // tones
    u8 *kind;              // per tone: 0 a stream or an empty slot, ULT_TONE_LAYERED, ULT_TONE_RANDOM
    u32 *first;            // per tone: its first child in child / weight
    u8 *nchild;
    u16 *child, *weight;   // a child's tone (0xFFFF: out of range) and weight (1 for layered)
} UltToneTree;
bool ult_nus3bank_tree(const u8 *b, u32 size, UltToneTree *out);
void ult_tonetree_free(UltToneTree *t);
// The tones a tone plays for a roll: itself if it is no container, a random tone's pick, every child of a layered one, nested
// containers in turn (depth 4). Writes at most cap and returns how many (0: a pick out of range). A tree with no tones passes
// the tone through.
u32 ult_tonetree_resolve(const UltToneTree *t, u32 tone, u32 roll, u32 *out, u32 cap);
void ult_tonelabel_free(UltToneLabel *t);
// The entry index of a label, -1 if absent.
s32 ult_tonelabel_find(const UltToneLabel *t, u64 hash40);

#define ULT_SQB_MAX_CHOICES 16
typedef struct UltSeq {
    u64 hash;
    u32 n;
    u64 choice[ULT_SQB_MAX_CHOICES];
    u16 weight[ULT_SQB_MAX_CHOICES];
} UltSeq;

// Append the sequences of an .sqb to *seqs (realloc'd). Returns how many were added, -1 if malformed.
s32 ult_sqb_parse(const u8 *b, u32 size, UltSeq **seqs, u32 *nseqs);
// A weighted choice for a roll (u32), the sequence's own weights: its label (0 = none).
u64 ult_seq_pick(const UltSeq *s, u32 roll);

typedef struct UltOpusHead {
    u32 samples, channels, rate;
    bool loop;
    u32 loop_start, loop_end;
    u32 preskip;
    u32 data, data_size;   // the packets' bytes (from the entry's start)
} UltOpusHead;

bool ult_opus_head(const u8 *e, u32 size, UltOpusHead *out);
