// sm4sh_audio_data.h — Smash 4's sound files, parsed (presentation side; research/survey/audio.md §2
// Smash 4). Formats only (claims sm4sh.audio.*):
//
//   .nus3bank (little-endian container, big-endian IDSP inside; tier 4: vgmstream nus3bank.c, checked on
//     every bank we read): "NUS3", u32 size, "BANKTOC ", u32 toc size, u32 n, n x {4cc, u32 size}; then
//     the chunks in that order, each {4cc, u32 size, payload}: PROP, BINF {u32 0, u32 3, u8 name length,
//     name (padded to 4), u32 bank id}, GRP, DTON, TONE, JUNK, PACK.
//     TONE: u32 n, n x {u32 offset, u32 size} from TONE's payload; an entry {.., byte 7 flags (0x80: 4 more
//     bytes), then at +8 (+12): u8 name length, the name (1 + length padded to 4), u32 ?, u32 8, u32 the
//     stream's offset in PACK, u32 its size, f32 its volume in dB (claim sm4sh.audio.tone-volume)...}; an
//     entry of size <= 12 or whose +4 isn't 8 has no stream.
//   soundlabeltable.bin (sound/config): "STB\0", u32 1, u32 rows, u32 table size; rows x {u32 bank id
//     (0xFFFFFFFF none), u32 n, u32 offset, u32 0}, then u32 entries (at 0x10 + rows * 16 + offset): row s's
//     entry k is the bank's tone index (0xFFFFFFFF none). A sound id is s << 16 | k.
//   soundseq_<Name>.sqb: "SQB\0", u16 4, u16 the file's index, u32 n, u32 table size (4 n), n u32 offsets
//     (0xFFFFFFFF none) from the table's end; a sequence {u16 2, u16 count, u16 0, u16 ?} then count x
//     {u16 entry, u16 slot, u16 1, u16 weight, u16 0 x 3, u16 volume}: sound id slot << 16 | entry
//     (0xFFFF/0xFFFF: silence). A sequence id is 0x80000000 | the file's index << 16 | the sequence (Mario's
//     file is 0: 0x80000007; Fox's 1: 0x80010005; Marth's 0x28: 0x80280000; claim sm4sh.audio.sound-id).
#pragma once
#include "sm_types.h"

typedef struct Sm4shTone {
    const char *name;      // into the file (NUL-terminated within it)
    u32 off, size;         // the IDSP (absolute in the file); size 0: none
    f32 volume_db;
    f32 cents;             // the pitch it plays at, in cents (the float after the volume's 0.0: Game & Watch's Wave*_Hi / _Mi / _Lo, one wave at
                           // +702 / 0 / -1200; R.O.B.'s step_l / _m / _s, one wave at -884 / -1586 / -1832; claim sm4sh.audio.tone-pitch)
    bool once;             // the entry's flag 0x200 (the u32 after its header's 0x80 bit): played once, the wave's loop not taken
                           // (Robot_step_l_oneshot, the looping step_l's wave; Rosaline's steps; claim sm4sh.audio.tone-once)
} Sm4shTone;

typedef struct Sm4shBank {
    const u8 *file;
    u32 size;
    u32 id;                // BINF's bank id
    char name[64];
    u32 ntones;
    Sm4shTone *tone;
} Sm4shBank;

bool sm4sh_nus3bank_parse(const u8 *b, u32 size, Sm4shBank *out);
void sm4sh_nus3bank_free(Sm4shBank *bk);

typedef struct Sm4shLabelTable {
    u32 nrows;
    u32 *bank, *n, *first;   // per row: bank id, entries, index of its first entry in `entry`
    u32 nentries;
    u32 *entry;
} Sm4shLabelTable;

bool sm4sh_labeltable_parse(const u8 *b, u32 size, Sm4shLabelTable *out);
void sm4sh_labeltable_free(Sm4shLabelTable *t);
// A sound id's bank id and tone index; false if the id names nothing.
bool sm4sh_labeltable_find(const Sm4shLabelTable *t, u32 id, u32 *bank, u32 *tone);

#define SM4SH_SQB_MAX_CHOICES 16
typedef struct Sm4shSeq {
    bool present;
    u32 n;
    u32 id[SM4SH_SQB_MAX_CHOICES];    // sound ids; 0xFFFFFFFF silence
    u16 weight[SM4SH_SQB_MAX_CHOICES];
} Sm4shSeq;

// The sequences of a soundseq file (malloc'd array of *n; absent ones have present = false); *index gets
// the file's index (a sequence id's bits 16..30).
Sm4shSeq *sm4sh_sqb_parse(const u8 *b, u32 size, u32 *n, u32 *index);
// A weighted choice for a roll: a sound id, 0xFFFFFFFF for silence.
u32 sm4sh_seq_pick(const Sm4shSeq *s, u32 roll);
