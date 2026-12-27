// audio_ssb64_data — SSB64's sound data read from the ROM (ssb64_audio.c), offline.
//
//   audio_ssb64_data [--rom smash_64.z64]      (SKIPs, and passes, without the ROM; $SSB64_ROM)
//
// Checks:
//   1. the bank (B1_sounds2.ctl): 322 sounds, all VADPCM, 26 of them looping; the FGM tables' sizes
//      (695 scripts, 464 articulations, 100 LFOs);
//   2. VADPCM: five waves against a reference decode (the decomp's tools/audio_codec.py, an
//      independent implementation of the same formula, with scale 12 as the RSP decodes it) by
//      frame count, sum and hash, the loops' starts; every wave decodes;
//   3. the FGM scripts: every one of the 695 parses to its end (or its loop back) with every
//      articulation it names, and every index in range; the guard's script as the ROM has it.
#include "sm_imagepath.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ssb64_audio.h"
#include "ssb64_rom.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

static u32 hash_pcm(const AuPcm *p, s64 *sum)
{
    u32 h = 0;
    *sum = 0;
    for (u32 i = 0; i < p->frames; i++) {
        h = h * 31u + (u16)p->data[i];
        *sum += p->data[i];
    }
    return h;
}

int main(int argc, char **argv)
{
    const char *rom = getenv("SSB64_ROM");
    if (!rom) rom = SM_IMAGE_SSB64();
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--rom") && i + 1 < argc) rom = argv[++i];
    char err[256];
    if (ssb64_rom_open(rom, err, sizeof err)) {
        printf("SKIP: no SSB64 ROM (%s)\n", err);
        return 0;
    }
    static AuMixer mix;
    au_mix_init(&mix);
    Ssb64Audio *a = ssb64_audio_create(&mix, NULL);
    CHECK(a != NULL, "ssb64_audio_create");
    if (!a) return 1;

    // 1. the bank and the tables
    Ssb64AudioInfo in = ssb64_audio_info(a);
    printf("  bank: %u sounds (%u loop, bank rate %u); FGM: %u scripts, %u articulations, %u LFOs\n", in.nsounds, in.nloops,
           in.bank_rate, in.nscripts, in.narts, in.nlfos);
    CHECK(in.nsounds == 322 && in.nloops == 26, "sounds %u, loops %u", in.nsounds, in.nloops);
    CHECK(in.nscripts == 695 && in.narts == 464 && in.nlfos == 100, "tables %u %u %u", in.nscripts, in.narts, in.nlfos);

    // 2. VADPCM against the reference
    // (audio_codec.py zeroes the frames whose scale is 12, which 153 of the 322 waves have; the RSP
    // shifts them by 12. The reference is that script with this one line as the RSP does it.)
    static const struct { s32 sound; u32 frames; s64 sum; u32 hash; s32 loop; } kRef[] = {
        { 0, 25137, -3593476, 0x3dd18b34u, 20868 },
        { 3, 13348, -151673, 0xa480b2a7u, 48 },
        { 25, 12863, -210376, 0x05d4a708u, 209 },   // 274 frames of scale 12
        { 100, 28560, -12040817, 0xbdad8f8du, -1 },
        { 321, 28928, -30364, 0xfb52e09cu, -1 },
    };
    for (u32 i = 0; i < sizeof kRef / sizeof *kRef; i++) {
        const AuPcm *p = ssb64_audio_wave(a, kRef[i].sound);
        CHECK(p != NULL, "wave %d", kRef[i].sound);
        if (!p) continue;
        s64 sum;
        u32 h = hash_pcm(p, &sum);
        printf("  wave %3d: %5u frames at %u Hz, sum %lld, hash %08x, loop %d\n", kRef[i].sound, p->frames, p->rate,
               (long long)sum, h, p->loop ? (s32)p->loop_start : -1);
        CHECK(p->frames == kRef[i].frames && sum == kRef[i].sum && h == kRef[i].hash, "wave %d decode", kRef[i].sound);
        CHECK((kRef[i].loop < 0 && !p->loop) || (p->loop && (s32)p->loop_start == kRef[i].loop), "wave %d loop", kRef[i].sound);
    }
    u32 decoded = 0, frames = 0;
    for (u32 i = 0; i < in.nsounds; i++) {
        const AuPcm *p = ssb64_audio_wave(a, (s32)i);
        if (p) decoded++, frames += p->frames;
    }
    printf("  every wave: %u of %u decode, %u frames (%.1f s at 32 kHz)\n", decoded, in.nsounds, frames, frames / 32000.0);
    CHECK(decoded == in.nsounds, "%u waves decode", decoded);

    // 3. the FGM scripts
    u32 ok = 0, notes = 0, forks = 0, arts = 0, grouped = 0;
    for (u32 id = 0; id < in.nscripts; id++) {
        Ssb64ScriptInfo si;
        if (!ssb64_audio_script_info(a, (s32)id, &si)) {
            if (s_fail < 20) printf("FAIL script %u doesn't parse\n", id);
            s_fail++;
            continue;
        }
        ok++;
        notes += si.notes;
        forks += si.forks;
        arts += si.arts;
        grouped += si.group != 0;
    }
    printf("  scripts: %u of %u parse (%u notes, %u forks, %u articulations named, %u in an exclusion group)\n", ok,
           in.nscripts, notes, forks, arts, grouped);
    Ssb64ScriptInfo g;
    CHECK(ssb64_audio_script_info(a, 13, &g) && g.prio == 20 && g.group == 0 && g.arts == 1 && g.notes >= 1,
          "GuardOn's script: prio %u group %u arts %u notes %u", g.prio, g.group, g.arts, g.notes);
    CHECK(!ssb64_audio_script_info(a, 695, &g), "no script 695 (nSYAudioFGMVoiceEnd)");

    ssb64_audio_destroy(a);
    ssb64_rom_close();
    if (s_fail) {
        printf("audio_ssb64_data: %d failure(s)\n", s_fail);
        return 1;
    }
    printf("audio_ssb64_data: ok\n");
    return 0;
}
