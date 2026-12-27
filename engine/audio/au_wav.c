// au_wav.c — 16-bit PCM WAV writer (see au_wav.h).
#include "au_wav.h"

#include <stdio.h>
#include <stdlib.h>

static void le32(u8 *p, u32 v) { p[0] = (u8)v, p[1] = (u8)(v >> 8), p[2] = (u8)(v >> 16), p[3] = (u8)(v >> 24); }
static void le16(u8 *p, u16 v) { p[0] = (u8)v, p[1] = (u8)(v >> 8); }

bool au_wav_write_s16(const char *path, const s16 *frames, u32 nframes, u32 channels, u32 rate)
{
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    u32 bytes = nframes * channels * 2;
    u8 h[44] = { 'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ' };
    le32(h + 4, 36 + bytes);
    le32(h + 16, 16);
    le16(h + 20, 1);
    le16(h + 22, (u16)channels);
    le32(h + 24, rate);
    le32(h + 28, rate * channels * 2);
    le16(h + 32, (u16)(channels * 2));
    le16(h + 34, 16);
    h[36] = 'd', h[37] = 'a', h[38] = 't', h[39] = 'a';
    le32(h + 40, bytes);
    bool ok = fwrite(h, 1, 44, f) == 44;
    for (u32 i = 0; ok && i < nframes * channels; i++) {
        u8 b[2];
        le16(b, (u16)frames[i]);
        ok = fwrite(b, 1, 2, f) == 2;
    }
    return fclose(f) == 0 && ok;
}

bool au_wav_write_f32(const char *path, const f32 *frames, u32 nframes, u32 channels, u32 rate)
{
    s16 *s = malloc(sizeof(s16) * (size_t)nframes * channels + 1);
    if (!s) return false;
    for (u32 i = 0; i < nframes * channels; i++) {
        f32 v = frames[i] * 32767.0F;
        s[i] = (s16)(v > 32767.0F ? 32767 : v < -32768.0F ? -32768 : (s32)v);
    }
    bool ok = au_wav_write_s16(path, s, nframes, channels, rate);
    free(s);
    return ok;
}
