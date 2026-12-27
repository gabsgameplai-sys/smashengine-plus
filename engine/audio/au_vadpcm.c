// au_vadpcm.c — the N64's VADPCM decoder (see au_vadpcm.h). Presentation code.
#include "au_vadpcm.h"

#include <string.h>

static s16 clamp16(s32 v) { return (s16)(v < -32768 ? -32768 : v > 32767 ? 32767 : v); }

bool au_vadpcm_book_read(AuVadpcmBook *b, const u8 *p, u32 size)
{
    if (size < 8) return false;
    s32 order = (s32)((u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]);
    s32 npred = (s32)((u32)p[4] << 24 | (u32)p[5] << 16 | (u32)p[6] << 8 | p[7]);
    if (order < 1 || order > AU_VADPCM_MAX_ORDER || npred < 1 || npred > AU_VADPCM_MAX_PRED) return false;
    u32 n = (u32)order * (u32)npred * 8;
    if (8 + 2 * n > size) return false;
    b->order = order;
    b->npred = npred;
    for (u32 i = 0; i < n; i++) b->book[i] = (s16)((u16)p[8 + 2 * i] << 8 | p[9 + 2 * i]);
    return true;
}

u32 au_vadpcm_decode(const AuVadpcmBook *b, const u8 *data, u32 size, s16 hist[AU_VADPCM_MAX_ORDER], s16 *out, u32 max)
{
    const s32 order = b->order;
    u32 done = 0;
    for (u32 f = 0; f + AU_VADPCM_FRAME_BYTES <= size && done < max; f += AU_VADPCM_FRAME_BYTES) {
        const u8 *fr = data + f;
        u32 scale = fr[0] >> 4, pred = fr[0] & 0xF;
        if ((s32)pred >= b->npred) pred = 0;   // a corrupt header: the first predictor
        const s16 *book = b->book + pred * (u32)order * 8;
        u32 rshift = scale < 12 ? 12 - scale : 0;
        s32 r[16];
        for (u32 i = 0; i < 8; i++) {
            r[2 * i] = (s32)(s16)(u16)((u32)(fr[1 + i] & 0xF0) << 8) >> rshift;
            r[2 * i + 1] = (s32)(s16)(u16)((u32)(fr[1 + i] & 0x0F) << 12) >> rshift;
        }
        s16 s[16];
        for (u32 half = 0; half < 2; half++) {
            const s32 *rh = r + 8 * half;
            const s16 *h = hist + AU_VADPCM_MAX_ORDER - order;   // oldest first
            for (u32 j = 0; j < 8; j++) {
                s32 acc = rh[j] * 2048;   // rh[j] << 11, as a multiply: rh can be negative (a left shift of it is UB)
                for (s32 k = 0; k < order; k++) acc += (s32)h[k] * book[k * 8 + (s32)j];
                for (u32 m = 0; m < j; m++) acc += rh[m] * book[(order - 1) * 8 + (s32)(j - 1 - m)];
                s[8 * half + j] = clamp16(acc >> 11);
            }
            memmove(hist, hist + 8, sizeof(s16) * (AU_VADPCM_MAX_ORDER - 8));
            memcpy(hist + AU_VADPCM_MAX_ORDER - 8, s + 8 * half, sizeof(s16) * 8);
        }
        u32 k = max - done < 16 ? max - done : 16;
        memcpy(out + done, s, sizeof(s16) * k);
        done += k;
    }
    return done;
}
