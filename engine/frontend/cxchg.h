// cxchg.h — a reliable all-to-all exchange of one small payload per peer, keyed by its stage: the
// netplay content negotiation's transport (netplay.h, FRONTEND §3.8 "Game library").
//
// Each peer sends its payload to every other peer until that peer's packet for the same stage
// shows ours was heard (the HELLO's scheme, engine/session/assets.h), and answers at once a packet from a
// peer that hasn't heard it yet, also after it has itself finished (the other side may still be waiting
// for that answer). Done when every peer was heard and every peer heard us. Nothing here is sim state.
//
// Wire ("SMCX" v2, little-endian): u32 magic  u8 ver  u8 src  u8 heard_mask  u8 acked_mask (whose
// packets showed our bit)  u8 stage  u16 len  u8[len] payload (len <= CX_MAX_PAYLOAD, so a
// packet fits the relay's 512-byte payload). A peer answers a packet whose sender hasn't heard it or
// hasn't seen that it was heard, so neither side is left waiting and neither answers forever.
#pragma once
#include "net.h"

#define CX_MAGIC 0x58434D53u   // "SMCX"
#define CX_MAX_PAYLOAD 480
static inline bool cx_is_packet(const u8 *b, u32 n) { return n >= 4 && ss_r32(b) == CX_MAGIC; }

typedef struct CxExchange {
    bool active;
    s32 me;
    u8 peers;                                   // the streams we exchange with (not us)
    u8 stage;
    u8 payload[CX_MAX_PAYLOAD];
    u16 len;
    u8 heard, acked_us;
    u8 their[NET_MAX_STREAMS][CX_MAX_PAYLOAD];
    u16 their_len[NET_MAX_STREAMS];
    u64 next_ms;
    void *user;
    void (*send)(void *user, s32 dest, const u8 *buf, u32 len);
} CxExchange;

// Begin (or restart) an exchange of `payload` with the streams of peers_mask other than `me`.
void cx_start(CxExchange *x, s32 me, u8 peers_mask, u8 stage, const void *payload, u16 len, u64 now_ms);
// A packet: taken when it is for this exchange's stage and from one of its peers (true).
bool cx_recv(CxExchange *x, const u8 *buf, u32 len);
// Resend where a peer hasn't heard us (every 100 ms).
void cx_poll(CxExchange *x, u64 now_ms);
static inline bool cx_done(const CxExchange *x) { return x->active && x->heard == x->peers && x->acked_us == x->peers; }
// A packet's stage, false if it isn't one.
bool cx_peek(const u8 *buf, u32 len, u8 *stage);
