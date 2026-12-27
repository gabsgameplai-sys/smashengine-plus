// wire.c — byte-level formats and the native transport.
//
// The relay envelope is defined three times now (slosh relay_wire.c, slosh relay/wire.go, and
// engine/session/relay_wire.c), so a round trip proves nothing about interoperability: pinning the
// actual bytes does. The golden vector and the code "DSM6S2S" are copied verbatim from slosh's
// selftest and relay/wire_test.go. The live relay is reached only if these hold.
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "../net.h"
#include "../netsock.h"
#include "../relay_client.h"
#include "../relay_wire.h"

static int fails;
static void check(const char *what, bool ok) {
    printf("wire: %-64s %s\n", what, ok ? "ok" : "FAIL");
    if (!ok) fails++;
}

static void sleep_ms(int ms) {
    struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

static void test_envelope(void) {
    static const u8 golden[RELAY_HDR_SIZE] = { 0x53, 0x4C, 0x52, 0x4C, 0x03, 0x00, 0x01, 0x00, 0xEF, 0xBE, 0xAD, 0xDE };
    u8 buf[RELAY_MAX_PACKET];
    check("envelope golden vector matches slosh (SLRL v3, DATA, dest 1, room DEADBEEF)",
          relay_pack(buf, sizeof(buf), RELAY_DATA, 1, 0xDEADBEEFu) == RELAY_HDR_SIZE && memcmp(buf, golden, RELAY_HDR_SIZE) == 0);
    char code[RELAY_CODE_LEN + 1];
    relay_code_encode(0xDEADBEEFu, code);
    bool ok = strcmp(code, "DSM6S2S") == 0;
    relay_code_encode(0, code);
    ok = ok && strcmp(code, "AAAAAAA") == 0;
    check("room code golden (DEADBEEF = DSM6S2S)", ok);
    ok = true;
    u64 x = 0x9E3779B97F4A7C15ULL;
    for (int i = 0; i < 20000; ++i) {
        x ^= x << 13; x ^= x >> 7; x ^= x << 17;
        u32 room = (u32)x, back = 0;
        relay_code_encode(room, code);
        ok = ok && relay_code_decode(code, &back) && back == room;
    }
    relay_code_encode(0x0BADCAFEu, code);
    for (int i = 0; i < RELAY_CODE_LEN; ++i) if (code[i] >= 'A' && code[i] <= 'Z') code[i] = (char)(code[i] - 'A' + 'a');
    u32 back;
    ok = ok && relay_code_decode(code, &back) && back == 0x0BADCAFEu;
    ok = ok && !relay_code_decode("ABC", &back) && !relay_code_decode("ABCDEFGH", &back) && !relay_code_decode("ABCDEF0", &back);
    check("room codes round-trip, case-insensitive, reject bad length/char", ok);

    RelayHdr h;
    relay_pack(buf, sizeof(buf), RELAY_PING, 0, 7);
    ok = relay_unpack(buf, RELAY_HDR_SIZE, &h) && !relay_unpack(buf, RELAY_HDR_SIZE - 1, &h);
    buf[7] = 1; ok = ok && !relay_unpack(buf, RELAY_HDR_SIZE, &h); buf[7] = 0;
    buf[4] = RELAY_PROTO_VER + 1; ok = ok && !relay_unpack(buf, RELAY_HDR_SIZE, &h); buf[4] = RELAY_PROTO_VER;
    buf[0] ^= 1; ok = ok && !relay_unpack(buf, RELAY_HDR_SIZE, &h);
    check("envelope rejects short, flags, version, magic", ok);
    u8 big[RELAY_MAX_PAYLOAD + 1] = {0};
    check("wrap refuses a payload the relay would truncate (>512 B)",
          relay_wrap(buf, sizeof(buf), RELAY_DATA, 0, 1, big, RELAY_MAX_PAYLOAD) == RELAY_MAX_PACKET &&
              relay_wrap(buf, sizeof(buf), RELAY_DATA, 0, 1, big, RELAY_MAX_PAYLOAD + 1) == 0);

    // control payload layouts, as relay/main.go writes them
    u8 start[RELAY_HDR_SIZE + 10];
    u8 sp[10] = { 4, 2, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11 };
    relay_wrap(start, sizeof(start), RELAY_START, 0, 5, sp, 10);
    RelayStart st;
    ok = relay_unpack(start, sizeof(start), &h) && relay_parse_start(&h, &st) && st.cap == 4 && st.occupied == 2 &&
         st.seed == 0x1122334455667788ULL;
    u8 act[RELAY_HDR_SIZE + 10];
    u8 ap[10] = { 2, 1, 220, 0, 0, 0, 0, 0, 0, 0 };
    relay_wrap(act, sizeof(act), RELAY_ACTIVATE, 0, 5, ap, 10);
    RelayActivate a;
    ok = ok && relay_unpack(act, sizeof(act), &h) && relay_parse_activate(&h, &a) && a.slot == 2 && a.mine && a.at == 220;
    check("START [cap, occupied, u64 seed] and ACTIVATE [slot, mine, u64 T] parse", ok);
}

static void test_pad_and_packet(void) {
    PadFrame f = { -128, 127, -1, 64, 0, 255, 0xA5C3 };
    u8 b[8];
    pad_write(b, &f);
    static const u8 golden[8] = { 0x80, 0x7F, 0xFF, 0x40, 0x00, 0xFF, 0xC3, 0xA5 };
    PadFrame g;
    pad_read(b, &g);
    check("PadFrame wire golden and round trip", memcmp(b, golden, 8) == 0 && pad_eq(&f, &g));

    NetState *a = (NetState *)calloc(1, sizeof(NetState)), *z = (NetState *)calloc(1, sizeof(NetState));
    net_init(a, 2, 0, 2, 8);
    net_init(z, 2, 1, 2, 8);
    net_local_input(a, 0, &f);
    net_note_checksum(a, 1, 0x0123456789ABCDEFULL);
    u8 pkt[NET_MAX_PACKET];
    u32 n = net_make_packet(a, 0, 1, 7, pkt, sizeof(pkt));
    static const u8 hdr[12] = { 'S', 'E', 'N', 'P', 2, 0, 1, 1, 1, 0, 0, 0 };
    bool ok = n == NET_HDR_SIZE + 8 + NET_CK_SIZE && memcmp(pkt, hdr, 12) == 0 && ss_r64(pkt + 12) == 3 &&
              ss_r64(pkt + 28) == 7 && memcmp(pkt + NET_HDR_SIZE, golden, 8) == 0;
    check("protocol packet header golden (SENP v2, src 0, dest 1, 1 frame, ck)", ok);
    net_recv_packet(z, pkt, n);
    ok = z->st_bad_pkt == 0 && z->have_thru[0] == 3 && pad_eq(&z->ring[0][3], &f) && z->peer_tick[0] == 7;
    pkt[4] = 1;   // the previous protocol version
    net_recv_packet(z, pkt, n);
    pkt[4] = NET_PROTO_VER;
    net_recv_packet(z, pkt, n - 1);
    ok = ok && z->st_bad_pkt == 2;
    check("protocol packet delivers; wrong version and short are dropped whole", ok);
    // a commit's bytes: flag 2, then ncommits, then { back, key, owner, value } little-endian, after the frame and ck
    {
        NetState *c = (NetState *)calloc(1, sizeof(NetState));
        net_init(c, 2, 0, 2, 8);
        NetCommit cm = { 1, 0x01000058, 0xFFFFFFFFu, 0x40400000 };
        net_local_input_commit(c, 0, &f, &cm);   // tick 3
        u8 cp[NET_MAX_PACKET];
        u32 cn = net_make_packet(c, 0, 1, 7, cp, sizeof(cp));
        static const u8 rec[1 + NET_COMMIT_WIRE] = { 1, 0, 0x58, 0x00, 0x00, 0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x40, 0x40 };
        bool cok = cn == NET_HDR_SIZE + 8 + (1 + NET_COMMIT_WIRE) && cp[8] == NET_FLAG_COMMIT && cp[NET_HDR_SIZE + 8] == 1 &&
                   cp[NET_HDR_SIZE + 9] == 0 && memcmp(cp + NET_HDR_SIZE + 8, rec, 2) == 0 && cp[NET_HDR_SIZE + 10] == 0x58 &&
                   cp[NET_HDR_SIZE + 13] == 0x01 && memcmp(cp + NET_HDR_SIZE + 14, rec + 6, 8) == 0;
        check("commit record golden (flag 2, count, back, key, owner, value)", cok);
        NetState *z2 = (NetState *)calloc(1, sizeof(NetState));   // (z already holds tick 3: a duplicate would be ignored)
        net_init(z2, 2, 1, 2, 8);
        net_recv_packet(z2, cp, cn);
        check("a commit packet delivers the commit on its tick", z2->cring[0][3 % NET_RING].valid && z2->cring[0][3 % NET_RING].key == 0x01000058 &&
                                                                 z2->cring[0][3 % NET_RING].owner == 0xFFFFFFFFu && z2->cring[0][3 % NET_RING].value == 0x40400000);
        free(z2);
        free(c);
    }
    // the largest packet fits the relay's payload cap with room to spare
    for (int i = 0; i < 40; ++i) net_local_input(a, 0, &f);
    a->acked_thru[1][0] = 0;
    n = net_make_packet(a, 0, 1, 50, pkt, sizeof(pkt));
    check("largest protocol packet (16 frames + ck) fits under the relay cap",
          n == NET_HDR_SIZE + NET_SEND_WINDOW * 8 + NET_CK_SIZE && n <= RELAY_MAX_PAYLOAD);
    free(a);
    free(z);
}

static void test_udp_loopback(void) {
    NetSock host, join;
    u16 port = 0;
    for (u16 p = 47001; p < 47100 && !port; ++p)
        if (netsock_open_direct(&host, p, NULL, 0)) port = p;
    bool ok = port != 0 && netsock_local_port(&host) == port && !netsock_ready(&host) &&
              netsock_open_direct(&join, 0, "127.0.0.1", port) && netsock_ready(&join);
    if (ok) {
        u8 msg[3] = { 1, 2, 3 }, rx[64];
        netsock_send(&join, msg, 3);
        s32 got = -1;
        for (int i = 0; i < 200 && got < 0; ++i) { got = netsock_recv(&host, rx, sizeof(rx)); if (got < 0) sleep_ms(2); }
        ok = got == 3 && memcmp(rx, msg, 3) == 0 && netsock_ready(&host); // learned the joiner
        netsock_send(&host, msg, 2);
        got = -1;
        for (int i = 0; i < 200 && got < 0; ++i) { got = netsock_recv(&join, rx, sizeof(rx)); if (got < 0) sleep_ms(2); }
        ok = ok && got == 2;
        netsock_close(&join);
    }
    if (port) netsock_close(&host);
    check("UDP loopback: direct host learns its joiner, datagrams both ways", ok);
}

// The lobby against a scripted stand-in relay on loopback: checks the bytes the client sends and
// that it survives the relay answering out of order.
static void test_relay_client(void) {
    NetSock relay, cli;
    u16 port = 0;
    for (u16 p = 47101; p < 47200 && !port; ++p)
        if (netsock_open_direct(&relay, p, NULL, 0)) port = p;
    char ps[8];
    snprintf(ps, sizeof(ps), "%u", port);
    bool ok = port && netsock_open_relay(&cli, "127.0.0.1", ps);
    RelayClient rc;
    relay_client_init(&rc, &cli);
    relay_client_create(&rc, 1, 4, 2);
    u8 rx[RELAY_RX_BUFFER];
    RelayHdr h;
    bool saw_create = false;
    u64 now = 0;
    for (int i = 0; i < 100 && !saw_create; ++i, now += 50) {
        relay_client_poll(&rc, now);
        sleep_ms(2);
        s32 n = netsock_recv(&relay, rx, sizeof(rx));
        if (n > 0 && relay_unpack(rx, (u32)n, &h) && h.kind == RELAY_CREATE)
            saw_create = h.payload_len == 3 && h.payload[0] == 1 && h.payload[1] == 4 && h.payload[2] == 2 && h.room == 0;
    }
    ok = ok && saw_create;
    // START before JOINED (reordered): ignored; JOINED seats; the next START starts
    u8 b[64];
    u8 sp[10] = { 4, 2, 1, 0, 0, 0, 0, 0, 0, 0 };
    u32 n = relay_wrap(b, sizeof(b), RELAY_START, 0, 0x1234, sp, 10);
    netsock_send(&relay, b, n);
    u8 jp[3] = { 0, 1, 4 };
    n = relay_wrap(b, sizeof(b), RELAY_JOINED, 0, 0x1234, jp, 3);
    netsock_send(&relay, b, n);
    for (int i = 0; i < 50 && rc.state != RC_SEATED; ++i, now += 10) { sleep_ms(2); relay_client_poll(&rc, now); }
    ok = ok && rc.state == RC_SEATED && rc.room == 0x1234 && rc.joined.base == 0 && rc.joined.cap == 4;
    n = relay_wrap(b, sizeof(b), RELAY_START, 0, 0x1234, sp, 10);
    netsock_send(&relay, b, n);
    for (int i = 0; i < 50 && rc.state != RC_STARTED; ++i, now += 10) { sleep_ms(2); relay_client_poll(&rc, now); }
    ok = ok && rc.state == RC_STARTED && rc.start.seed == 1 && rc.start.occupied == 2;
    // DATA goes out wrapped with our room and the dest slot
    u8 payload[4] = { 9, 8, 7, 6 };
    ok = ok && relay_client_send_data(&rc, 1, payload, 4);
    bool saw_data = false;
    for (int i = 0; i < 100 && !saw_data; ++i) {
        sleep_ms(2);
        s32 m = netsock_recv(&relay, rx, sizeof(rx));
        if (m > 0 && relay_unpack(rx, (u32)m, &h) && h.kind == RELAY_DATA)
            saw_data = h.dest == 1 && h.room == 0x1234 && h.payload_len == 4 && memcmp(h.payload, payload, 4) == 0;
    }
    check("relay client: CREATE bytes, reordered START ignored, seated, started, DATA wrapped", ok && saw_data);
    netsock_close(&cli);
    netsock_close(&relay);
}

int main(void) {
    test_envelope();
    test_pad_and_packet();
    test_udp_loopback();
    test_relay_client();
    printf("%s (%d failure%s)\n", fails ? "FAIL" : "PASS", fails, fails == 1 ? "" : "s");
    return fails ? 1 : 0;
}
