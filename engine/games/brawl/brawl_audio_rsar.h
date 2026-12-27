// brawl_audio_rsar.h — Brawl's sound data formats, presentation side (research/survey/audio.md §2
// "Brawl"): the sound archive (RSAR 1.3, sound/smashbros_sound.brsar), its wave sounds (RWSD 1.2 over
// raw wave data: Wii DSP ADPCM, au_dsp), the streams (RSTM, sound/strm/*.brstm) and the My Music
// lists (sound/bgmdata/snd_bgm.dat). Readers only: no playback here (brawl_audio.c plays them).
//
// Layout (tier 1 for the library: ogws src/nw4r/snd, CC0, the same NW4R snd as Brawl's disc;
// BrawlCrate's RSAR/RWSD/RSTM nodes as a cross-check). Everything big-endian.
//   RSAR  header {"RSAR", u16 bom, u16 version 0x0103, u32 size, u16 header size, u16 blocks} then
//         {u32 offset, u32 size} of SYMB, INFO and FILE. Block data starts 8 bytes in; a DataRef is
//         {u8 ref type, u8 data type, u16, u32 value}, the value an offset from its block's data.
//     SYMB  {u32 string table, sound/player/group/bank trees}; the table {u32 count, u32 offsets[]}.
//     INFO  DataRefs to the tables of sounds, banks, players, files, groups (each {u32 count,
//           DataRef items[]}):
//           sound  {u32 name, u32 file, u32 player, DataRef 3D param {u32 flags, u8 curve, u8 ratio},
//                   u8 volume, u8 player priority, u8 type (1 sequence, 2 stream, 3 wave), u8 remote
//                   filter, DataRef detail (wave: {s32 index in the RWSD, u32 tracks, u8 channel
//                   priority, u8 release fix}), u32 user[2], u8 pan mode, u8 pan curve}
//           player {u32 name, u8 sounds it plays at once, u32 heap}
//           file   {u32 size, u32 wave size, s32 entry, DataRef external path, DataRef positions
//                   {u32 count, DataRef {u32 group, u32 index}[]}}
//           group  {u32 name, s32 entry, DataRef path, u32 offset, u32 size, u32 wave offset, u32 wave
//                   size, DataRef items {u32 count, DataRef {u32 file, u32 offset, u32 size, u32 wave
//                   offset, u32 wave size}[]}}; a group's offsets are the archive's, its items' are
//                   the group's (ogws SoundArchivePlayer::detail_GetFileWaveDataAddress).
//   RWSD  header then {u32 offset, u32 size} of DATA and WAVE. DATA (refs from DATA + 8): {u32 count,
//         DataRef wsd[]}, each wsd {DataRef info {f32 pitch, u8 pan, ...}, DataRef tracks, DataRef
//         notes {u32 count, DataRef note[]}} (info: f32 pitch, u8 pan, u8 surround pan, u8 fx sends A, B,
//         C, u8 main send, each /127: ogws WaveSoundInfo), a note {s32 wave, u8 attack, decay, sustain, release,
//         u16 hold, u16, u8 key, u8 volume, u8 pan, u8 surround pan, f32 pitch, ...}. WAVE {u32 count,
//         u32 offsets[]} (from WAVE) to wave infos {u8 format (0 PCM8, 1 PCM16, 2 ADPCM), u8 loop, u8
//         channels, u8 rate >> 16, u16 rate, u16, u32 loop start, u32 loop end (DSP addresses: nibbles
//         for ADPCM), u32 channel table (from the info), u32 data offset}; a channel {u32 data offset,
//         u32 ADPCM info offset, volumes}; the ADPCM info {s16 coef[16], u16 gain, u16 ps, s16 yn1,
//         s16 yn2, loop ps/yn1/yn2}. The samples are the group's wave data at the item's wave offset
//         + data offset + channel offset (ogws WaveFileReader::ReadWaveParam). Brawl's every RWSD
//         sound is 1 track, 1 note, no randomizer (the survey).
//   RSTM  header then {offset, size} of HEAD, ADPC, DATA. HEAD (refs from HEAD + 8): DataRef stream
//         info {u8 format, u8 loop, u8 channels, u8 rate >> 16, u16 rate, u16 block header offset,
//         u32 loop start, u32 loop end (samples), u32 data offset (the file's), u32 blocks, u32 block
//         size, u32 block samples, u32 last block size, u32 last block samples, u32 last block padded
//         size, ...}, DataRef tracks, DataRef channels {u8 count, DataRef channel[] -> DataRef ADPCM
//         info}. Block b of channel c at data offset + b * (block header + block size * channels) +
//         block header + c * block size (the last block's stride is its padded size); ADPC holds
//         {u16 yn1, u16 yn2} per block and channel (ogws StrmPlayer, StrmFileLoader::ReadAdpcBlockData).
//   snd_bgm.dat  a 0x20-byte header then 12-byte rows {u8 list, u8[3], u32 song (brsar index), u8
//         default frequency, u8, u16} to a row {list 0xFF}; list k's first row is its main song.
#pragma once
#include "au_mix.h"

typedef struct Brsar {
    u8 *meta;                 // the archive's first bytes: header, SYMB and INFO (owned)
    u32 size;
    u32 symb, info;           // their data (block + 8)
    u32 nsounds, nplayers, nfiles, ngroups;
    u32 sounds, players, files, groups;   // the tables' offsets
    u32 file_image;           // FILE's offset in the archive
} Brsar;

enum { BRSAR_SEQ = 1, BRSAR_STRM = 2, BRSAR_WAVE = 3 };

typedef struct BrsarSound {
    u32 file, player;
    u8 volume, player_prio, type, chan_prio;
    s32 wsd;                  // a wave sound's index in its RWSD
    u32 flags3d;              // the 3D parameters the sound opts out of (PARAM_UPDATE_*: 2 = pan)
    const char *name;
} BrsarSound;

// Takes `meta` (the archive's first bytes, at least up to FILE). False if it isn't an RSAR 1.x.
bool brsar_parse(Brsar *r, u8 *meta, u32 size);
void brsar_free(Brsar *r);
// The FILE block's offset from an archive's header (to know how much brsar_parse needs), 0 if not one.
u32 brsar_meta_size(const u8 *head, u32 size);
bool brsar_sound(const Brsar *r, u32 id, BrsarSound *out);
const char *brsar_string(const Brsar *r, u32 id);
s32 brsar_find_sound(const Brsar *r, const char *name);   // -1 none
s32 brsar_find_group(const Brsar *r, const char *name, bool ignore_case);
u32 brsar_player_max(const Brsar *r, u32 player);
// A file's places: the k-th (group, item index); false past the last.
bool brsar_file_pos(const Brsar *r, u32 file, u32 k, u32 *group, u32 *index);
const char *brsar_file_path(const Brsar *r, u32 file);   // an external file's path ("strm/X05.brstm"), NULL none
// A group's span in the archive: its files and its wave data.
bool brsar_group(const Brsar *r, u32 g, u32 *off, u32 *size, u32 *woff, u32 *wsize, u32 *nitems);
// A group's item: the file and its offsets inside the group's span and wave data.
bool brsar_group_item(const Brsar *r, u32 g, u32 i, u32 *file, u32 *off, u32 *size, u32 *woff, u32 *wsize);

// A wave sound decoded (16-bit PCM, interleaved when stereo) with its RWSD parameters.
typedef struct BrsarWave {
    s16 *pcm;                 // heap
    u32 frames, rate, loop_start;
    u8 channels, loop;
    u8 pan, note_pan;         // 0..127, 64 centre (the sound's and its note's)
    u8 attack, decay, sustain, release, note_volume;
    f32 pitch;                // the sound's pitch x its note's
    u8 fx_send[3], main_send; // the aux A/B/C sends and the main send, 0..127 (ogws WsdPlayer::UpdateChannel: /127)
} BrsarWave;
// Decode sound `index` of an RWSD (`rwsd`, `size` bytes) whose samples are at `wave` (`wsize` bytes).
bool brsar_rwsd_decode(const u8 *rwsd, u32 size, const u8 *wave, u32 wsize, s32 index, BrsarWave *out);

// A stream (RSTM) decoded block by block as an AuStream (the file stays in memory, compressed).
typedef struct BrstmStream {
    const u8 *f;
    u32 size;
    u32 rate, channels, loop, loop_start, end;
    u32 data, adpc, block_header, nblocks, block_size, block_samples, last_size, last_samples, last_padded;
    s16 coef[2][16];
    s16 *buf;                 // the current block, stereo
    s16 *mono;                // one channel's decode
    u32 buf_frames, at, block, pos;   // pos: the sample the buffer starts at
} BrstmStream;
bool brstm_open(BrstmStream *s, const u8 *f, u32 size);
void brstm_close(BrstmStream *s);
u32 brstm_read(void *user, s16 *out, u32 frames);   // AuStream.read: loops at the loop point

// snd_bgm.dat: list `list`'s main song (its first row's brsar index), -1 none.
s32 brawl_bgm_list_main(const u8 *dat, u32 size, u32 list);

// The release (key-off) time of an NW4R envelope's release value (ogws EnvGenerator::CalcRelease: the
// level falls by that many 0.1 dB per ms), as output frames to -60 dB, 0 for an instant one.
u32 brsar_release_frames(u8 release);
