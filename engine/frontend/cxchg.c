// cxchg.c — see cxchg.h.
#include "cxchg.h"

#include <string.h>

#define CX_VER 2   // (1 carried a u32 round after the stage, always 0 once a room's content stopped changing)
#define CX_HDR 11
#define CX_RESEND_MS 100
_Static_assert(CX_HDR + CX_MAX_PAYLOAD <= NET_MAX_PACKET, "a content exchange packet fits the relay's payload");

void cx_start(CxExchange *x, s32 me, u8 peers_mask, u8 stage, const void *payload, u16 len, u64 now_ms)
{
    void *user = x->user;
    void (*send)(void *, s32, const u8 *, u32) = x->send;
    memset(x, 0, sizeof *x);
    x->user = user;
    x->send = send;
    x->active = true;
    x->me = me;
    x->peers = (u8)(peers_mask & ~(1u << me));
    x->stage = stage;
    x->len = len > CX_MAX_PAYLOAD ? CX_MAX_PAYLOAD : len;
    memcpy(x->payload, payload, x->len);
    x->next_ms = now_ms;   // first send at the next poll
}

static void send_to(CxExchange *x, s32 dest)
{
    u8 b[CX_HDR + CX_MAX_PAYLOAD];
    ss_w32(b, CX_MAGIC);
    b[4] = CX_VER;
    b[5] = (u8)x->me;
    b[6] = x->heard;
    b[7] = x->acked_us;
    b[8] = x->stage;
    ss_w16(b + 9, x->len);
    memcpy(b + CX_HDR, x->payload, x->len);
    if (x->send) x->send(x->user, dest, b, (u32)(CX_HDR + x->len));
}

bool cx_peek(const u8 *b, u32 n, u8 *stage)
{
    if (n < CX_HDR || ss_r32(b) != CX_MAGIC || b[4] != CX_VER || CX_HDR + (u32)ss_r16(b + 9) > n) return false;
    *stage = b[8];
    return true;
}

bool cx_recv(CxExchange *x, const u8 *b, u32 n)
{
    u8 stage;
    if (!x->active || !cx_peek(b, n, &stage) || stage != x->stage) return false;
    s32 p = b[5];
    if (p >= NET_MAX_STREAMS || !(x->peers & (1u << p))) return false;
    u16 len = ss_r16(b + 9);
    if (len > CX_MAX_PAYLOAD) return false;
    bool first = !(x->heard & (1u << p));
    x->heard |= (u8)(1u << p);
    memcpy(x->their[p], b + CX_HDR, len);
    x->their_len[p] = len;
    bool they_heard = (b[6] >> x->me) & 1u, they_know = (b[7] >> x->me) & 1u;
    if (they_heard) x->acked_us |= (u8)(1u << p);
    // Answer at once when they haven't heard us, or haven't seen that we heard them (our last packet to
    // them was lost; they keep resending until they have), so the exchange ends on both sides.
    if (first || !they_heard || !they_know) send_to(x, p);
    return true;
}

void cx_poll(CxExchange *x, u64 now_ms)
{
    if (!x->active || now_ms < x->next_ms) return;
    for (s32 p = 0; p < NET_MAX_STREAMS; p++)
        if ((x->peers & (1u << p)) && !(x->acked_us & x->heard & (1u << p))) send_to(x, p);
    x->next_ms = now_ms + CX_RESEND_MS;
}
