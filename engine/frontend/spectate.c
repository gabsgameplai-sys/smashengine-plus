// spectate.c — see spectate.h and FRONTEND §3.11.
#include "spectate.h"
#include "packlib.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SPEC_INFO_BODY 112
#define SPEC_DROP_MS 5000u        // a spectator not heard from this long is dropped (its transfer too)
#define SPEC_XFER_IDLE_MS 3000u   // a transfer nobody has acked this long is cancelled
#define SPEC_SOURCE_IDLE_MS 2000u // a snapshot whose chunks stopped this long: ask another source
#define SPEC_BURST 64             // snapshot chunks a spectator per 1/60 s (the snapshot is small)

// netplay.c's
void np_send(Netplay *np, s32 dest, const u8 *buf, u32 len);
void np_fail(Netplay *np, const char *msg);
void np_closed(Netplay *np, const char *why);
Session *np_session_new(Netplay *np, const SessionConfig *c);
const MatchAssets *np_get_assets(void *user, const MatchKey *k);
bool np_ref_hashes(Netplay *np, const SessionContent *c, u64 out[MGAME_COUNT]);
bool np_own_content(Netplay *np, SessionContent *c);
void np_content_seated(Netplay *np);

#define SPEC_CONTENT_MAGIC 0x54434D53u   // "SMCT": the room's content blob (see content_blob)
#define SPEC_PACK_MAGIC 0x4B504D53u      // "SMPK": a param pack blob: u32 magic, u64 pack hash, the pack's text
#define SPEC_CONTENT_HDR (4 + 8 * MGAME_COUNT + 8)   // the content blob's header: magic, the reference hashes, the room's pack hash

static void rx_settle(Netplay *np);

static void hdr(u8 *b, u8 kind, u8 from, u8 to)
{
    ss_w32(b, SPEC_MAGIC);
    b[4] = SPEC_VER;
    b[5] = kind;
    b[6] = from;
    b[7] = to;
}

// A FEED's own header after the spectator header: u8 lanes, u8 ticks, u8 flags, u64 first tick.
#define SPEC_FEED_HDR 11

// Ticks a FEED carries: all lanes must fit 512 B with the header, the first tick and the checksum.
static u32 feed_width(s32 lanes)
{
    if (lanes < 1) lanes = 1;
    u32 w = (u32)(NET_MAX_PACKET - SPEC_HDR - SPEC_FEED_HDR - 8) / ((u32)lanes * PAD_WIRE_SIZE);
    return w > SPEC_FEED_MAX ? SPEC_FEED_MAX : w;
}

static s32 np_lanes(const Netplay *np) { return np->lanes > SESSION_MAX_PLAYERS ? SESSION_MAX_PLAYERS : np->lanes; }

bool spec_init(Netplay *np)
{
    np->conf = calloc(NP_SPEC_RING, sizeof *np->conf);
    np->conf_sum = calloc(NP_SPEC_RING, sizeof *np->conf_sum);
    np->cconf = calloc(NP_SPEC_RING, sizeof *np->cconf);
    NpWatch *w = &np->w;
    w->store = calloc(NP_SPEC_RING, sizeof *w->store);
    w->cstore = calloc(NP_SPEC_RING, sizeof *w->cstore);
    w->tag = calloc(NP_SPEC_RING, sizeof *w->tag);
    w->sum_tag = calloc(NP_SPEC_RING, sizeof *w->sum_tag);
    w->sum = calloc(NP_SPEC_RING, sizeof *w->sum);
    w->seat_lane = -1;
    w->source = -1;
    return np->conf && np->conf_sum && np->cconf && w->store && w->cstore && w->tag && w->sum_tag && w->sum;
}

static void xfer_end(NpSpecOut *o)
{
    free(o->tx);
    free(o->blob);
    free(o->wire);
    o->tx = NULL;
    o->blob = o->wire = NULL;
    o->what = NP_XFER_NONE;
}

void spec_free(Netplay *np)
{
    for (s32 i = 0; i < NET_MAX_SPECS; i++) xfer_end(&np->spec[i]);
    free(np->conf);
    free(np->conf_sum);
    free(np->cconf);
    free(np->w.store);
    free(np->w.cstore);
    free(np->w.tag);
    free(np->w.sum_tag);
    free(np->w.sum);
    free(np->w.snap);
    free(np->w.ct_blob);
    np->w.ct_blob = NULL;
    free(np->w.pk_blob);
    np->w.pk_blob = NULL;
    np->conf = NULL;
    np->conf_sum = NULL;
    np->w.store = NULL;
    np->w.tag = np->w.sum_tag = np->w.sum = NULL;
    np->w.snap = NULL;
}

u8 spec_room_mask(const Netplay *np)
{
    if (!np->s) return (u8)((1u << np->streams) - 1u);
    u8 m = 0;
    for (s32 s = 0; s < NET_MAX_STREAMS; s++)
        if (np->s->net.occupied[s] && !np->s->net.gone_from[s]) m |= (u8)(1u << s);
    return m;
}

// --- INFO (and the log's boundary, which carries the same body) ------------------------------------

static void info_write(const Netplay *np, u8 *p)
{
    const NetState *n = np->s ? &np->s->net : NULL;
    u8 occ = 0, gone = 0;
    for (s32 s = 0; s < NET_MAX_STREAMS && n; s++) {
        if (n->occupied[s]) occ |= (u8)(1u << s);
        if (n->gone_from[s]) gone |= (u8)(1u << s);
    }
    if (!n) occ = (u8)((1u << np->streams) - 1u);
    ss_w64(p, NETPLAY_BUILD_ID);
    ss_w64(p + 8, np->seed);
    ss_w64(p + 16, np->last_confirmed_tick);
    p[24] = (u8)np->lanes;
    p[25] = occ;
    p[26] = (u8)np->delay;   // the room's input delay (a spectator taking a seat plays it)
    p[27] = asset_codecs();
    p[28] = np->leaving;
    p[29] = gone;
    p[30] = p[31] = 0;
    ss_w64(p + 32, np->hs.content.hash);
    ss_w64(p + 40, np->hs.content.len);
    for (s32 s = 0; s < NET_MAX_STREAMS; s++) ss_w64(p + 48 + 8 * s, n ? n->gone_from[s] : 0);
}

static void info_read(const u8 *p, u8 from, NpSpecInfo *i)
{
    memset(i, 0, sizeof *i);
    i->from = from;
    i->build_id = ss_r64(p);
    i->seed = ss_r64(p + 8);
    i->confirmed = ss_r64(p + 16);
    i->lanes = p[24];
    i->occupied = p[25];
    i->delay = p[26];
    i->codecs = p[27];
    i->leaving = p[28];
    i->gone = p[29];
    i->content.hash = ss_r64(p + 32);
    i->content.len = ss_r64(p + 40);
    for (s32 s = 0; s < NET_MAX_STREAMS; s++) i->gone_tick[s] = ss_r64(p + 48 + 8 * s);
}

static void send_info(Netplay *np, u8 addr)
{
    u8 b[SPEC_HDR + SPEC_INFO_BODY];
    hdr(b, SP_INFO, (u8)np->me, addr);
    info_write(np, b + SPEC_HDR);
    np_send(np, addr, b, sizeof b);
}

// --- FEED ------------------------------------------------------------------------------------------

// A FEED of the confirmed ticks first..last (clipped to what the ring holds) to `dest`.
static void send_feed(Netplay *np, s32 dest, u64 first, u64 last)
{
    s32 lanes = np_lanes(np);
    u32 wmax = feed_width(lanes);
    if (last > np->conf_thru) last = np->conf_thru;
    u64 lo = np->conf_thru >= NP_SPEC_RING ? np->conf_thru - NP_SPEC_RING + 1 : 1;
    if (lo < np->conf_first) lo = np->conf_first;
    if (first < lo) first = lo;
    while (first <= last) {
        u32 n = (u32)(last - first + 1) > wmax ? wmax : (u32)(last - first + 1);
        // the commits stamped on these ticks ride after the checksum; fewer ticks when they would not fit 512 B
        u32 nc;
        for (;;) {
            nc = 0;
            for (u32 i = 0; i < n; i++)
                for (s32 l = 0; l < lanes; l++) nc += np->cconf[(first + i) % NP_SPEC_RING][l].valid ? 1u : 0u;
            u32 size = SPEC_HDR + SPEC_FEED_HDR + n * (u32)lanes * PAD_WIRE_SIZE + 8 + (nc ? 1 + nc * SPEC_FEED_COMMIT : 0);
            if (size <= NET_MAX_PACKET || n == 1) break;
            n--;
        }
        u8 b[NET_MAX_PACKET];
        hdr(b, SP_FEED, (u8)np->me, dest < 0 ? 0xFFu : (u8)dest);
        u8 *p = b + SPEC_HDR;
        p[0] = (u8)lanes;
        p[1] = (u8)n;
        p[2] = nc ? 1 : 0;   // flags: bit 0, commits follow the checksum
        ss_w64(p + 3, first);
        p += SPEC_FEED_HDR;
        for (u32 i = 0; i < n; i++)
            for (s32 l = 0; l < lanes; l++, p += PAD_WIRE_SIZE) pad_write(p, &np->conf[(first + i) % NP_SPEC_RING][l]);
        ss_w64(p, np->conf_sum[(first + n - 1) % NP_SPEC_RING]);
        p += 8;
        if (nc) {
            *p++ = (u8)nc;
            for (u32 i = 0; i < n; i++)
                for (s32 l = 0; l < lanes; l++) {
                    const NetCommit *c = &np->cconf[(first + i) % NP_SPEC_RING][l];
                    if (!c->valid) continue;
                    p[0] = (u8)i;
                    p[1] = (u8)l;
                    ss_w32(p + 2, c->key);
                    ss_w32(p + 6, c->owner);
                    ss_w32(p + 10, c->value);
                    p += SPEC_FEED_COMMIT;
                }
        }
        np_send(np, dest, b, (u32)(p - b));
        first += n;
    }
}

// A FEED's frames into this machine's store (a spectator, or a new player still catching up).
static void take_feed(Netplay *np, const u8 *b, u32 len)
{
    NpWatch *w = &np->w;
    if (len < SPEC_HDR + SPEC_FEED_HDR || !w->store) return;
    const u8 *p = b + SPEC_HDR;
    s32 lanes = p[0];
    u32 n = p[1];
    u64 first = ss_r64(p + 3);
    u32 base = SPEC_HDR + SPEC_FEED_HDR + n * (u32)lanes * PAD_WIRE_SIZE + 8;
    if (lanes < 1 || lanes > NET_MAX_STREAMS || first == 0 || len < base) return;
    // the commits (flag bit 0): a count, then { tick index, lane, key, owner, value }; a malformed list drops the packet
    u32 ncommits = 0;
    const u8 *crec = b + base + 1;
    if (p[2] & 1u) {
        if (len < base + 1) return;
        ncommits = b[base];
        if (ncommits == 0 || len < base + 1 + ncommits * SPEC_FEED_COMMIT) return;
        for (u32 i = 0; i < ncommits; i++)
            if (crec[i * SPEC_FEED_COMMIT] >= n || crec[i * SPEC_FEED_COMMIT + 1] >= (u32)lanes) return;
    }
    p += SPEC_FEED_HDR;
    // Only what the store can hold without overwriting a tick not yet stepped (before the snapshot loads:
    // anything recent; its tick picks the frontier then).
    u64 lo = w->frontier + 1, hi = np->fs ? np->fs->st.tick + NP_SPEC_RING - 1 : ~0ull;
    for (u32 i = 0; i < n; i++, p += (u32)lanes * PAD_WIRE_SIZE) {
        u64 t = first + i;
        if (t < lo || t > hi || w->tag[t % NP_SPEC_RING] == t) continue;
        PadFrame *f = w->store[t % NP_SPEC_RING];
        memset(f, 0, sizeof(PadFrame) * NET_MAX_STREAMS);
        for (s32 l = 0; l < lanes; l++) pad_read(p + (u32)l * PAD_WIRE_SIZE, &f[l]);
        NetCommit *cs = w->cstore[t % NP_SPEC_RING];
        memset(cs, 0, sizeof(NetCommit) * NET_MAX_STREAMS);
        for (u32 k = 0; k < ncommits; k++) {
            const u8 *r = crec + k * SPEC_FEED_COMMIT;
            if (r[0] != i) continue;
            cs[r[1]] = (NetCommit){ 1, ss_r32(r + 2), ss_r32(r + 6), ss_r32(r + 10) };
        }
        w->tag[t % NP_SPEC_RING] = t;
    }
    u64 last = first + n - 1;
    if (n && last > w->frontier) {
        w->sum_tag[last % NP_SPEC_RING] = last;
        w->sum[last % NP_SPEC_RING] = ss_r64(p);
    }
    if (n && last > w->newest) w->newest = last;
    w->heard_any_ms = np->now;
    while (w->tag[(w->frontier + 1) % NP_SPEC_RING] == w->frontier + 1) w->frontier++, w->frontier_ms = np->now;
}

// --- seated: serving spectators ---------------------------------------------------------------------

void spec_session_started(Netplay *np, u8 present)
{
    np->conf_present = present;
    np->conf_first = 1;
    np->bnd_ms = np->now;
    np->bnd_sent = 0;
    np->log_thru = 0;
}

void spec_commits(Netplay *np, u64 tick, const SessionCommit *c, s32 n)
{
    if (n > NET_MAX_STREAMS) n = NET_MAX_STREAMS;
    np->commit_stage_tick = tick;
    np->ncommit_stage = n > 0 ? n : 0;
    for (s32 i = 0; i < np->ncommit_stage; i++) np->commit_stage[i] = c[i];
}

void spec_confirmed(Netplay *np, u64 tick, u64 sum, const PadFrame *in, s32 lanes)
{
    if (!np->conf) return;
    PadFrame *f = np->conf[tick % NP_SPEC_RING];
    memset(f, 0, sizeof(PadFrame) * NET_MAX_STREAMS);
    for (s32 l = 0; l < lanes && l < NET_MAX_STREAMS; l++) f[l] = in[l];
    NetCommit *cc = np->cconf[tick % NP_SPEC_RING];
    memset(cc, 0, sizeof(NetCommit) * NET_MAX_STREAMS);   // (the slot held the tick NP_SPEC_RING ago)
    if (np->ncommit_stage && np->commit_stage_tick == tick)
        for (s32 i = 0; i < np->ncommit_stage; i++)
            if (np->commit_stage[i].lane >= 0 && np->commit_stage[i].lane < NET_MAX_STREAMS)
                cc[np->commit_stage[i].lane] = (NetCommit){ 1, np->commit_stage[i].key, np->commit_stage[i].owner, np->commit_stage[i].value };
    np->ncommit_stage = 0;
    np->conf_sum[tick % NP_SPEC_RING] = sum;
    np->conf_thru = tick;
    // A seat that took effect at this tick: every peer admits its stream FSESSION_SEAT_TICKS later.
    const u8 *snap = np->s ? snap_get(&np->s->ring, tick) : NULL;
    if (!snap) return;
    RoomState r = fsession_snap_room(snap);
    u8 fresh = (u8)(r.present & ~np->conf_present);
    for (s32 k = 0; k < NET_MAX_STREAMS && fresh; k++)
        if (((fresh >> k) & 1u) && !np->s->net.occupied[k] && np->nadmit < NET_MAX_STREAMS)
            np->admit[np->nadmit++] = (struct NpAdmit){ k, tick + FSESSION_SEAT_TICKS };
    np->conf_present = r.present;
}

static void xfer_send(void *user, s32 dest, const u8 *buf, u32 len) { np_send((Netplay *)user, dest, buf, len); }

static bool xfer_start(Netplay *np, NpSpecOut *o, u8 addr, u8 what, u8 *blob, size_t len)
{
    u8 codec = asset_codec_pick((u8)(o->codecs & asset_codecs()));
    u8 *wire = NULL;
    size_t wn = 0;
    if (!asset_encode(codec, 0, blob, len, &wire, &wn)) {
        free(blob);
        return false;
    }
    AssetSender *tx = calloc(1, sizeof *tx);
    if (!tx) {
        free(blob);
        free(wire);
        return false;
    }
    asset_sender_init_wire(tx, np->me, content_id(blob, len), codec, wire, wn);
    tx->send = xfer_send;
    tx->user = np;
    tx->burst = SPEC_BURST;
    asset_sender_add(tx, addr);
    o->tx = tx;
    o->blob = blob;
    o->wire = wire;
    o->what = what;
    o->started_ms = o->last_ack_ms = np->now;
    o->meta_ms = 0;
    printf("SPECTATOR %d: sending the %s, %zu bytes as %zu (%s)\n", (int)addr,
           what == NP_XFER_SNAP ? "snapshot" : "content", len, wn,
           asset_codec_name(codec));
    fflush(stdout);
    return true;
}

static void send_meta(Netplay *np, NpSpecOut *o, u8 addr)
{
    u8 b[SPEC_HDR + 36];
    hdr(b, SP_SNAPMETA, (u8)np->me, addr);
    u8 *p = b + SPEC_HDR;
    ss_w32(p, o->nonce);
    ss_w64(p + 4, o->snap_tick);
    ss_w64(p + 12, o->snap_sum);
    ss_w64(p + 20, o->snap_id.hash);
    ss_w64(p + 28, o->snap_id.len);
    np_send(np, addr, b, sizeof b);
    o->meta_ms = np->now + 250;
}

// The room's content blob (normal mode): u32 'SMCT'  MGAME_COUNT x u64 its reference-match hashes  the agreed
// table. NULL while the hashes are still building, or (*gone) when this peer holds no agreed content.
static u8 *content_blob(Netplay *np, size_t *len, bool *gone)
{
    *gone = false;
    const SessionContent *c = np->agreed;
    if (!c) {
        *gone = true;
        return NULL;
    }
    u64 refs[MGAME_COUNT];
    if (!np_ref_hashes(np, c, refs)) return NULL;
    size_t hn = SPEC_CONTENT_HDR;
    u8 *b = malloc(hn + sizeof np->table);
    if (!b) return NULL;
    ss_w32(b, SPEC_CONTENT_MAGIC);
    for (s32 g = 0; g < MGAME_COUNT; g++) ss_w64(b + 4 + 8 * g, refs[g]);
    ss_w64(b + 4 + 8 * MGAME_COUNT, c->pack_hash);   // the room's param pack (0 none)
    size_t tn = session_content_table(c, b + hn, sizeof np->table);
    if (tn > sizeof np->table) {
        free(b);
        *gone = true;
        return NULL;
    }
    *len = hn + tn;
    return b;
}

// A param pack for a spectator: u32 'SMPK', u64 its hash, its text. NULL when this peer does not hold it.
static u8 *pack_blob(Netplay *np, u64 hash, size_t *len)
{
    size_t tl = 0;
    u8 *text = np->cfg.packs ? packstore_text(np->cfg.packs, hash, &tl) : NULL;
    if (!text) return NULL;
    u8 *b = malloc(12 + tl);
    if (b) {
        ss_w32(b, SPEC_PACK_MAGIC);
        ss_w64(b + 4, hash);
        memcpy(b + 12, text, tl);
        *len = 12 + tl;
    }
    free(text);
    return b;
}

// The next transfer for a spectator, in order: the room's content if it asked for it, then its param pack, then its snapshot.
static void xfer_next(Netplay *np, NpSpecOut *o, u8 addr)
{
    if (o->what != NP_XFER_NONE) return;
    if (o->cont_wanted) {
        size_t n = 0;
        bool gone;
        u8 *b = content_blob(np, &n, &gone);
        if (b && xfer_start(np, o, addr, NP_XFER_CONTENT, b, n)) {
            o->cont_wanted = false;
            return;
        }
        if (gone) o->cont_wanted = false;
        if (!gone) return;   // (its reference matches building: the next frame)
    }
    if (o->pack_wanted) {
        size_t n = 0;
        u8 *b = pack_blob(np, o->pack_wanted, &n);
        if (b && xfer_start(np, o, addr, NP_XFER_PACK, b, n)) {
            o->pack_wanted = 0;
            return;
        }
        o->pack_wanted = 0;   // (this peer does not hold it, or could not start: the spectator asks another)
    }
    if (o->snap_wanted && np->s && np->conf_thru) {
        u64 t = np->conf_thru;
        const u8 *snap = snap_get(&np->s->ring, t);
        if (!snap) return;   // (not in the ring this frame: the next)
        size_t n = np->s->ring.size;
        u8 *b = malloc(n);
        if (!b) return;
        memcpy(b, snap, n);
        o->snap_tick = t;
        o->snap_sum = np->conf_sum[t % NP_SPEC_RING];
        if (xfer_start(np, o, addr, NP_XFER_SNAP, b, n)) {
            o->snap_id = o->tx->id;
            printf("SNAPSHOT for %d at tick %llu checksum %016llx\n", (int)addr, (unsigned long long)t,
                   (unsigned long long)o->snap_sum);
            fflush(stdout);
            send_meta(np, o, addr);
        } else {
            o->snap_wanted = false;
        }
        return;
    }
}

static void xfer_poll(Netplay *np, NpSpecOut *o, u8 addr)
{
    xfer_next(np, o, addr);
    if (!o->tx) return;
    asset_sender_poll(o->tx, np->now);
    if (o->what == NP_XFER_SNAP && np->now >= o->meta_ms) send_meta(np, o, addr);
    if (asset_sender_done(o->tx)) {
        if (o->what == NP_XFER_SNAP) o->snap_wanted = false;
        printf("SPECTATOR %d: %s delivered in %.1f s\n", (int)addr,
               o->what == NP_XFER_SNAP ? "snapshot" : o->what == NP_XFER_PACK ? "param pack" : "content",
               (double)(np->now - o->started_ms) / 1000.0);
        fflush(stdout);
        xfer_end(o);
        xfer_next(np, o, addr);
        return;
    }
    if (np->now > o->last_ack_ms + SPEC_XFER_IDLE_MS) { // it asked someone else, or it's gone
        printf("SPECTATOR %d: %s transfer cancelled (no ack for %u ms)\n", (int)addr, o->what == NP_XFER_SNAP ? "snapshot" : "a",
               SPEC_XFER_IDLE_MS);
        fflush(stdout);
        if (o->what == NP_XFER_SNAP) o->snap_wanted = false;
        xfer_end(o);
    }
}

static s32 lowest_bit(u8 m)
{
    for (s32 i = 0; i < 8; i++)
        if ((m >> i) & 1u) return i;
    return -1;
}

void spec_serve(Netplay *np)
{
    if (!np->s || !np->conf) return;
    // admissions of seated lanes (their tick is always ahead: FSESSION_SEAT_TICKS)
    for (s32 i = 0; i < np->nadmit; i++) {
        s32 k = np->admit[i].lane;
        u64 at = np->admit[i].at;
        if (k == np->me || np->s->net.occupied[k]) continue;
        if (!session_admit(np->s, k, at, false)) {
            char m[96];
            snprintf(m, sizeof m, "cannot admit the seated lane %d at tick %llu", (int)k, (unsigned long long)at);
            np_fail(np, m);
            return;
        }
        if (k + 1 > np->streams) np->streams = k + 1;
        np->admitted_at[k] = at;
        np->heard_ms[k] = np->now + SPEC_DROP_MS;   // (it is still catching up: give it time)
        printf("SEAT lane %d admitted at tick %llu (sim tick %llu)\n", (int)k, (unsigned long long)at, (unsigned long long)np->s->tick);
        fflush(stdout);
    }
    np->nadmit = 0;
    u64 c = np->conf_thru;
    // the relay's log: FEED records from the lowest stream still in the room
    if (np->relay && c && lowest_bit(spec_room_mask(np)) == np->me && c >= np->log_thru + SPEC_FEED_EVERY) {
        u32 wd = feed_width(np_lanes(np));
        send_feed(np, -1, c >= wd ? c - wd + 1 : 1, c);
        np->log_thru = c;
    }
    // the host publishes the room at tick 0 as the relay's boundary (the log fallback's start)
    if (np->relay && np->host && np->bnd_sent < 6 && np->now >= np->bnd_ms) {
        u8 b[12 + SPEC_INFO_BODY];
        ss_w64(b, 0);
        ss_w32(b + 8, SPEC_BOUNDARY_MAGIC);
        info_write(np, b + 12);
        ss_w64(b + 12 + 16, 0);                               // (its confirmed tick: the boundary is tick 0)
        b[12 + 25] = (u8)((1u << np->streams) - 1u);         // the streams at tick 0
        relay_client_boundary(&np->rc, b, sizeof b);
        np->bnd_sent++;
        np->bnd_ms = np->now + 1000;
    }
    for (s32 i = 0; i < NET_MAX_SPECS; i++) {
        NpSpecOut *o = &np->spec[i];
        u8 addr = (u8)(NET_SPEC_BASE + i);
        if (!o->active) continue;
        if (np->now > o->heard_ms + SPEC_DROP_MS) {
            printf("SPECTATOR %d gone quiet: dropped\n", (int)addr);
            fflush(stdout);
            xfer_end(o);
            o->active = false;
            if (!np->grant[i].stamped) np->grant[i].active = false;   // (a stamped seat is the room's now)
            continue;
        }
        if (np->now >= o->info_ms + 1000) {
            send_info(np, addr);
            o->info_ms = np->now;
        }
        if (c && (c >= o->fed_thru + SPEC_FEED_EVERY || np->now >= o->feed_ms + 250)) {
            u32 wd = feed_width(np_lanes(np));
            send_feed(np, addr, c >= wd ? c - wd + 1 : 1, c);
            o->fed_thru = c;
            o->feed_ms = np->now;
        }
        xfer_poll(np, o, addr);
    }
}

bool spec_seat_frame(Netplay *np, PadFrame *f)
{
    if (!np->host || !np->fs) return false;
    const FSession *fs = np->fs;
    if (fs->st.phase == SESSION_MATCH || fsession_barrier_kind(fs)) return false;   // not over a match's input
    for (s32 i = 0; i < NET_MAX_SPECS; i++) {
        struct NpGrant *g = &np->grant[i];
        if (!g->active || g->stamped) continue;
        g->stamped = true;
        g->stamped_tick = np->s->tick;
        // (the lane's night pack is now this spectator's: its HELLO said; netplay_night_blocked)
        const u8 lb = (u8)(1u << g->lane);
        np->night_lane_set |= lb;
        if (np->spec[i].flags & HS_FLAG_NIGHT_PACK) np->night_lane_lack &= (u8)~lb;
        else np->night_lane_lack |= lb;
        *f = pad_sys_seat(g->lane);
        printf("SEAT frame for lane %d (address %d) stamped at tick %llu\n", (int)g->lane, (int)(NET_SPEC_BASE + i), (unsigned long long)np->s->tick);
        fflush(stdout);
        return true;
    }
    return false;
}

static void seated_recv(Netplay *np, u8 kind, u8 from, const u8 *b, u32 len)
{
    if (!np->s || from < NET_SPEC_BASE || from >= NET_MAX_ADDRS) return;
    NpSpecOut *o = &np->spec[from - NET_SPEC_BASE];
    const u8 *p = b + SPEC_HDR;
    if (kind != SP_HELLO && !o->active) return;
    switch (kind) {
    case SP_HELLO:
        if (len < SPEC_HDR + 12) return;
        if (!o->active) {
            memset(o, 0, sizeof *o);
            o->active = true;
            o->fed_thru = 0;
            printf("SPECTATOR %d joined (tick %llu)\n", (int)from, (unsigned long long)np->s->tick);
            fflush(stdout);
        }
        o->heard_ms = np->now;
        o->codecs = p[8];
        o->flags = p[9];   // (HS_FLAG_*: the night pack, netplay_night_blocked)
        if (np->now >= o->info_ms + 200) {
            send_info(np, from);
            o->info_ms = np->now;
        }
        break;
    case SP_SNAPREQ: {
        if (len < SPEC_HDR + 6) return;
        u32 nonce = ss_r32(p);
        o->heard_ms = np->now;
        o->codecs = p[4];
        if (nonce == o->nonce) { // asked again: its SNAPMETA was lost (the transfer may be done already)
            if (o->snap_id.len) send_meta(np, o, from);
            return;
        }
        o->snap_id = (ContentId){ 0, 0 };
        o->nonce = nonce;
        if (o->what == NP_XFER_SNAP) xfer_end(o);
        o->snap_wanted = true;
        break;
    }
    case SP_GAPREQ: {
        if (len < SPEC_HDR + 10) return;
        u64 first = ss_r64(p);
        u32 count = ss_r16(p + 8);
        if (count > 1024) count = 1024;
        if (!first || !count) return;
        o->heard_ms = np->now;
        send_feed(np, from, first, first + count - 1);
        break;
    }
    case SP_SEATREQ: {
        if (!np->host) return;
        o->heard_ms = np->now;
        struct NpGrant *mine = &np->grant[from - NET_SPEC_BASE];
        s32 lane = mine->active ? mine->lane : -1;
        if (lane < 0) {
            for (s32 l = 0; l < np_lanes(np) && lane < 0; l++) {
                bool taken = np->s->net.occupied[l] || (np->fs && (((np->fs->st.room.present | np->fs->st.room.seat) >> l) & 1u));
                for (s32 i = 0; i < NET_MAX_SPECS; i++) taken |= np->grant[i].active && np->grant[i].lane == l;
                if (!taken) lane = l;
            }
            if (lane >= 0) {
                *mine = (struct NpGrant){ true, false, (u8)lane, 0 };
                printf("SEAT granted lane %d to address %d at tick %llu\n", (int)lane, (int)from, (unsigned long long)np->s->tick);
                fflush(stdout);
            }
        }
        u8 r[SPEC_HDR + 1];
        hdr(r, SP_SEAT, (u8)np->me, from);
        r[SPEC_HDR] = lane < 0 ? SPEC_FULL : (u8)lane;
        np_send(np, from, r, sizeof r);
        break;
    }
    case SP_CONTREQ: {
        o->heard_ms = np->now;
        if (o->cont_wanted || o->what == NP_XFER_CONTENT) return;
        o->cont_wanted = true;
        break;
    }
    case SP_PACKREQ: {   // the room's param pack, named by its hash
        o->heard_ms = np->now;
        if (len < SPEC_HDR + 8) return;
        u64 h = ss_r64(b + SPEC_HDR);
        if (!h || o->pack_wanted == h || o->what == NP_XFER_PACK) return;
        o->pack_wanted = h;
        break;
    }
    default: break;
    }
}

// --- the spectator ---------------------------------------------------------------------------------

static void watch_send(Netplay *np, u8 kind, s32 dest, const u8 *body, u32 n)
{
    u8 b[NET_MAX_PACKET];
    hdr(b, kind, np->w.addr, (u8)dest);
    if (n) memcpy(b + SPEC_HDR, body, n);
    np_send(np, dest, b, SPEC_HDR + n);
}

static void send_hellos(Netplay *np)
{
    u8 body[12];
    ss_w64(body, NETPLAY_BUILD_ID);
    body[8] = asset_codecs();
    body[9] = np->cfg.no_night_pack ? 0u : HS_FLAG_NIGHT_PACK;   // (the night pack: netplay_night_blocked)
    body[10] = body[11] = 0;
    s32 n = np->w.have_room && np->w.room.lanes ? np->w.room.lanes : NET_MAX_STREAMS;
    for (s32 s = 0; s < n && s < NET_MAX_STREAMS; s++) {
        if (s == np->me) continue;   // (a new player's own lane)
        if (np->w.have_room && !((np->w.room.occupied >> s) & 1u)) continue;
        if (np->w.have_room && ((np->w.room.gone >> s) & 1u)) continue;
        watch_send(np, SP_HELLO, s, body, sizeof body);
    }
}

static void watch_recv(Netplay *np, u8 kind, u8 from, const u8 *b, u32 len)
{
    NpWatch *w = &np->w;
    const u8 *p = b + SPEC_HDR;
    switch (kind) {
    case SP_INFO: {
        if (len < SPEC_HDR + SPEC_INFO_BODY || from >= NET_MAX_STREAMS) return;
        struct NwPeer *pe = &w->peer[from];
        info_read(p, from, &pe->info);
        if (!pe->heard) {
            printf("INFO from stream %d: confirmed tick %llu, lanes %d, streams %02x\n", (int)from,
                   (unsigned long long)pe->info.confirmed, (int)pe->info.lanes, (unsigned)pe->info.occupied);
            fflush(stdout);
        }
        pe->heard = true;
        pe->heard_ms = np->now;
        w->heard_any_ms = np->now;
        if (!w->first_info_ms) w->first_info_ms = np->now;
        if (!w->have_room || pe->info.confirmed >= w->room.confirmed) w->room = pe->info;
        w->have_room = true;
        break;
    }
    case SP_SNAPMETA:
        if (len < SPEC_HDR + 36 || from != w->source || ss_r32(p) != w->nonce) return;
        if (!w->meta) {
            w->meta = true;
            w->snap_tick = ss_r64(p + 4);
            w->snap_sum = ss_r64(p + 12);
            w->snap_id.hash = ss_r64(p + 20);
            w->snap_id.len = ss_r64(p + 28);
            w->progress_ms = np->now;
        }
        break;
    case SP_FEED:
        if (from < NET_MAX_STREAMS) w->peer[from].heard_ms = np->now;
        take_feed(np, b, len);
        break;
    case SP_SEAT:
        if (len < SPEC_HDR + 1 || from != 0) return;
        if (p[0] == SPEC_FULL) {
            if (!w->seat_full) printf("SEAT refused: the room is full\n"), fflush(stdout);
            w->seat_full = true;
            w->want_seat = false;
        } else if (w->seat_lane < 0 && p[0] < NET_MAX_STREAMS) {   // (a lane: the shifts and tables below are NET_MAX_STREAMS wide)
            w->seat_lane = p[0];
            printf("SEAT granted: lane %d, at the next character select\n", (int)w->seat_lane);
            fflush(stdout);
        }
        break;
    default: break;
    }
}

void spec_recv(Netplay *np, const u8 *b, u32 len)
{
    u8 kind = b[5], from = b[6], to = b[7];
    if (np->w.addr && to == np->w.addr && kind != SP_HELLO && kind != SP_SNAPREQ && kind != SP_GAPREQ && kind != SP_SEATREQ &&
        kind != SP_CONTREQ && kind != SP_PACKREQ) {
        watch_recv(np, kind, from, b, len);
        return;
    }
    if (!np->watching && np->me >= 0 && to == (u8)np->me) seated_recv(np, kind, from, b, len);
}

bool spec_asset_recv(Netplay *np, const u8 *b, u32 len)
{
    if (len < 16) return false;
    u8 src = b[6], dest = b[7];
    NpWatch *w = &np->w;
    if (w->addr && dest == w->addr && np->watching) {
        // to us as a spectator: from the snapshot's source
        if ((s32)src == w->source) {
            if (b[5] == ASSET_OFFER) rx_settle(np);   // (a new blob resets the receiver: keep the last first)
            asset_receiver_recv(&np->rx, b, len, np->now);
        }
        return true;
    }
    if (src >= NET_SPEC_BASE && src < NET_MAX_ADDRS && np->me >= 0 && dest == (u8)np->me) {
        NpSpecOut *o = &np->spec[src - NET_SPEC_BASE];
        if (o->tx) {
            asset_sender_recv(o->tx, b, len, np->now);
            o->last_ack_ms = np->now;
            o->heard_ms = np->now;
        }
        return true;
    }
    return false;
}

// The source for the snapshot: the lowest seated stream but the host that answered and isn't known to be
// leaving (the host has the room's other duties); the host when nobody else can.
static s32 pick_source(const NpWatch *w)
{
    u8 out = (u8)(w->room.leaving | w->room.gone);
    for (s32 s = 1; s < NET_MAX_STREAMS; s++)
        if (w->peer[s].heard && !w->peer[s].bad && !((out >> s) & 1u)) return s;
    return w->peer[0].heard && !w->peer[0].bad && !(out & 1u) ? 0 : -1;
}

static void ask_snapshot(Netplay *np)
{
    NpWatch *w = &np->w;
    u8 body[6];
    ss_w32(body, w->nonce);
    body[4] = asset_codecs();
    body[5] = 0;   // (reserved)
    watch_send(np, SP_SNAPREQ, w->source, body, sizeof body);
    w->asked_ms = np->now;
}

static u32 np_seed32(u64 seed) { return (u32)(seed ^ (seed >> 32)) | 1u; }

// Adopt the room the INFOs (or the boundary) describe: its shape, and the checks that we can watch it.
static bool adopt_room(Netplay *np, const NpSpecInfo *r)
{
    if (r->build_id != NETPLAY_BUILD_ID) {
        char m[160];
        netplay_build_mismatch(r->build_id, true, m, sizeof m);
        np_fail(np, m);
        return false;
    }
    np->seed = r->seed;
    np->lanes = r->lanes ? r->lanes : 2;
    np->streams = 0;
    for (s32 s = 0; s < NET_MAX_STREAMS; s++)
        if ((r->occupied >> s) & 1u) np->streams = s + 1;
    return true;
}

void spec_watch_begin(Netplay *np, u8 addr)
{
    NpWatch *w = &np->w;
    np->watching = true;
    np->me = -1;
    np->host = false;
    w->addr = addr;
    w->seat_lane = -1;
    w->source = -1;
    w->want_seat = np->cfg.want_seat;
    w->log_mode = np->cfg.spectate_log || !addr;
    w->state = w->log_mode ? NW_LOG : NW_HELLO;
    np->phase = NP_CATCHUP;
    if (addr) {
        asset_receiver_init(&np->rx, addr, NULL, 0);
        // The largest blob a spectator takes (the snapshot, the content blob, a pack: rx_settle), not ASSET_MAX_BLOB: an OFFER's
        // length is the sender's word, and the receiver allocates it before the first chunk.
        u64 cap = fsession_state_size();
        if (cap < SPEC_CONTENT_HDR + sizeof np->table) cap = SPEC_CONTENT_HDR + sizeof np->table;
        if (cap < 12u + SM_PACK_MAX_FILE) cap = 12u + SM_PACK_MAX_FILE;
        np->rx.max_len = cap;
        np->rx.send = xfer_send;
        np->rx.user = np;
    }
    snprintf(np->status, sizeof np->status, "room %s: catching up (spectating)", np->room_code);
    printf("SPECTATING address %d%s\n", (int)addr, w->log_mode ? " (the room's log)" : "");
    fflush(stdout);
}

void netplay_request_seat(Netplay *np)
{
    if (!np || !np->watching || np->w.seat_lane >= 0) return;
    np->w.want_seat = true;
    np->w.seat_full = false;
    np->w.seatreq_ms = 0;
}

// A transfer to this spectator that completed: its snapshot (kept until it loads) or the room's content. Run each frame and before a new OFFER resets
// the receiver, so nothing complete is lost.
static void rx_settle(Netplay *np)
{
    NpWatch *w = &np->w;
    if (!w->addr) return;
    asset_receiver_poll(&np->rx, np->now);
    if (!asset_receiver_done(&np->rx) || np->rx.id.hash == np->harvested) return;
    if (w->meta && content_eq(np->rx.id, w->snap_id)) {
        if (w->state != NW_SNAP) return;
        if (np->rx.id.len != fsession_state_size()) {
            np_fail(np, "the snapshot's size differs from this build's state");
            return;
        }
        free(w->snap);
        w->snap = malloc((size_t)np->rx.id.len);
        if (!w->snap) return;
        memcpy(w->snap, np->rx.data, (size_t)np->rx.id.len);
        np->harvested = np->rx.id.hash;
        return;
    }
    if (np->rx.id.len > 12 && ss_r32(np->rx.data) == SPEC_PACK_MAGIC && !w->pk_blob) {
        w->pk_blob = malloc((size_t)np->rx.id.len);
        if (!w->pk_blob) return;
        memcpy(w->pk_blob, np->rx.data, (size_t)np->rx.id.len);
        w->pk_len = (size_t)np->rx.id.len;
        np->harvested = np->rx.id.hash;
        return;
    }
    if (np->rx.id.len >= SPEC_CONTENT_HDR && ss_r32(np->rx.data) == SPEC_CONTENT_MAGIC && !w->ct_blob) {
        w->ct_blob = malloc((size_t)np->rx.id.len);
        if (!w->ct_blob) return;
        memcpy(w->ct_blob, np->rx.data, (size_t)np->rx.id.len);
        w->ct_len = (size_t)np->rx.id.len;
        np->harvested = np->rx.id.hash;
    }
}

// A match's assets for this spectator: built here (on the importer thread when the cache has one). True when present.
static bool want_assets(Netplay *np, const MatchKey *k) { return asset_cache_want(np->cfg.cache, k, true) != NULL; }

static void write_sum(Netplay *np, u64 t, u64 sum)
{
    np->last_confirmed_tick = t;
    np->last_confirmed_sum = sum;
    if (np->sums_file) fprintf(np->sums_file, "%llu %016llx\n", (unsigned long long)t, (unsigned long long)sum);
    if (np->cfg.on_sum) np->cfg.on_sum(np->cfg.sum_user, t, sum);
}

// Normal mode: the room's content (FRONTEND §3.11), asked of a seated peer (the snapshot's source first),
// checked against this machine's own copies of its games (the round's reference matches), and kept in
// np->agreed like a player's. True once it is here; a copy that differs ends the watch (a spectator needs the
// same games and versions the room has).
static bool content_for(Netplay *np)
{
    NpWatch *w = &np->w;
    if (w->have_content && np->agreed) return true;
    if (!w->addr) { // an older relay: nobody to ask; this machine's own content, unfiltered (FRONTEND §3.11 gaps)
        SessionContent *c = calloc(1, sizeof *c);
        if (!c || !np_own_content(np, c)) {
            free(c);
            np_fail(np, "no content of this machine's own to replay the room with");
            return false;
        }
        np->agreed = c;
        w->have_content = true;
        return true;
    }
    if (w->ct_blob) {
        SessionContent *c = calloc(1, sizeof *c);
        char err[256];
        size_t hn = SPEC_CONTENT_HDR;
        if (!c || session_content_from_table(c, np->cfg.manifest, w->ct_blob + hn, w->ct_len - hn, err, sizeof err)) {
            free(c);
            np_fail(np, "the room's content table doesn't load here");
            return false;
        }
        u64 mine[MGAME_COUNT];
        if (!np_ref_hashes(np, c, mine)) { // (building on the importer: again next frame)
            free(c);
            return false;
        }
        for (s32 g = 0; g < MGAME_COUNT; g++) {
            if (!(c->games & (1u << g)) || mine[g] == ss_r64(w->ct_blob + 4 + 8 * g)) continue;
            char m[160];
            snprintf(m, sizeof m, "your copy of %s %s the room's: you can't watch its content", session_game_label(g),
                     mine[g] ? "differs from" : "is missing, or doesn't build,");
            free(c);
            np_fail(np, m);
            return false;
        }
        c->pack_hash = ss_r64(w->ct_blob + 4 + 8 * MGAME_COUNT);   // the room's param pack
        free(w->ct_blob);
        w->ct_blob = NULL;
        free(np->agreed);
        np->agreed = c;
        w->have_content = true;
        w->cont_asking = false;
        printf("CONTENT from the room (%d cells), checked against this machine's copies\n", (int)c->ncells);
        fflush(stdout);
        return true;
    }
    if (!w->cont_asking || np->now >= w->contreq_ms) {
        s32 dest = w->source >= 0 && !w->peer[w->source].bad ? w->source : -1;
        for (s32 s = 0; s < NET_MAX_STREAMS && dest < 0; s++)
            if (w->peer[s].heard && !w->peer[s].bad && !(((w->room.gone | w->room.leaving) >> s) & 1u)) dest = s;
        if (dest < 0) return false;
        if (w->source < 0) w->source = dest;   // (its transfers are the ones rx takes)
        watch_send(np, SP_CONTREQ, dest, NULL, 0);
        w->cont_asking = true;
        w->contreq_ms = np->now + 500;
    }
    return false;
}

// The room's param pack, once this machine holds it: asked of a seated peer by its hash (the content named it), kept when it
// checks against that hash. True when there is none or it is here.
static bool pack_for(Netplay *np, u64 hash)
{
    NpWatch *w = &np->w;
    if (!np->agreed || !hash) return true;
    PackStore *ps = np->cfg.packs;
    if (ps && packstore_has(ps, hash)) {
        free(w->pk_blob);
        w->pk_blob = NULL;
        w->pack_asking = false;
        return true;
    }
    if (!ps) {
        np_fail(np, "the room plays with a param pack and this machine has nowhere to keep one");
        return false;
    }
    if (w->pk_blob && w->pk_len > 12 && ss_r64(w->pk_blob + 4) != hash) {   // (an answer to an earlier ask: the host changed the pack since)
        free(w->pk_blob);
        w->pk_blob = NULL;
        w->pack_asking = false;
    }
    if (w->pk_blob) {
        char err[200];
        bool ok = w->pk_len > 12 && ss_r64(w->pk_blob + 4) == hash &&
                  packstore_receive(ps, w->pk_blob + 12, w->pk_len - 12, hash, err, sizeof err);
        free(w->pk_blob);
        w->pk_blob = NULL;
        w->pack_asking = false;
        if (!ok) {
            np_fail(np, "the room's param pack doesn't check here");
            return false;
        }
        printf("PACK from the room (%016llx), checked\n", (unsigned long long)hash);
        fflush(stdout);
        return true;
    }
    if (!w->addr) {
        np_fail(np, "the room plays with a param pack this machine doesn't hold, and the room's log can't send it");
        return false;
    }
    if (!w->pack_asking || np->now >= w->packreq_ms) {
        s32 dest = w->source >= 0 && !w->peer[w->source].bad ? w->source : -1;
        for (s32 s = 0; s < NET_MAX_STREAMS && dest < 0; s++)
            if (w->peer[s].heard && !w->peer[s].bad && !(((w->room.gone | w->room.leaving) >> s) & 1u)) dest = s;
        if (dest < 0) return false;
        u8 body[8];
        ss_w64(body, hash);
        watch_send(np, SP_PACKREQ, dest, body, sizeof body);
        w->pack_asking = true;
        w->packreq_ms = np->now + 500;
    }
    return false;
}

// The spectator's view from the snapshot: content present, the match's assets present, then load and check.
static bool load_snapshot(Netplay *np)
{
    NpWatch *w = &np->w;
    FsState st;
    memcpy(&st, w->snap, sizeof st);
    if (!content_for(np)) {
        snprintf(np->status, sizeof np->status, "catching up: the room's content");
        return false;
    }
    if (!pack_for(np, st.room.pack_set ? st.room.pack : np->agreed->pack_hash)) {
        snprintf(np->status, sizeof np->status, "catching up: the room's param pack");
        return false;
    }
    const SessionContent *content = np->agreed;
    if (st.phase == SESSION_MATCH) {
        MatchKey k = fsession_match_key(content, &st.desc);
        if (!want_assets(np, &k)) {
            snprintf(np->status, sizeof np->status, "catching up: this match's assets");
            return false;
        }
    }
    np->fs = calloc(1, sizeof *np->fs);
    fsession_init(np->fs, content, (FSessionAssets){ np_get_assets, np }, np_seed32(np->seed));
    fsession_set_packs(np->fs, np->cfg.packs);   // (before the load: it binds the match's pack)
    fsession_load(np->fs, w->snap);
    u64 sum = fsession_checksum(np->fs);
    if (sum != w->snap_sum) {
        char m[128];
        snprintf(m, sizeof m, "the snapshot of tick %llu doesn't check (%016llx, the room's %016llx)", (unsigned long long)w->snap_tick,
                 (unsigned long long)sum, (unsigned long long)w->snap_sum);
        np_fail(np, m);
        return false;
    }
    free(w->snap);
    w->snap = NULL;
    w->frontier = w->snap_tick;
    while (w->tag[(w->frontier + 1) % NP_SPEC_RING] == w->frontier + 1) w->frontier++;
    w->frontier_ms = np->now;
    if (np->cfg.sums_path && !np->sums_file) np->sums_file = fopen(np->cfg.sums_path, "w");
    write_sum(np, w->snap_tick, sum);
    printf("WATCHING from tick %llu (snapshot %llu bytes from stream %d, checksum %016llx checked) after %llu ms\n",
           (unsigned long long)w->snap_tick, (unsigned long long)w->snap_id.len, (int)w->source, (unsigned long long)sum,
           (unsigned long long)(np->now - w->joined_ms));
    fflush(stdout);
    w->state = NW_WATCH;
    np->phase = NP_PLAYING;
    snprintf(np->status, sizeof np->status, "room %s: spectating", np->room_code);
    return true;
}

// Becoming a player at the tick C the seat took effect (FRONTEND §3.11): a rollback Session from this
// view, the room's retirements, our stream admitted at C + FSESSION_SEAT_TICKS, the relay's lane.
static void become_player(Netplay *np, u64 C)
{
    NpWatch *w = &np->w;
    s32 lane = w->seat_lane;
    const NpSpecInfo *r = &w->room;
    SessionConfig c;
    session_config_defaults(&c);
    c.lanes = np_lanes(np);
    c.local_stream = -1;
    if (r->delay) np->delay = r->delay;   // the room's (every stream's first frames are known neutral through it)
    c.delay = np->delay;
    c.listener_mask = (u8)(r->occupied & ~(1u << lane));
    c.listener_tick = C;
    np->s = np_session_new(np, &c);
    if (!np->s) {
        np_fail(np, "session_create failed");
        return;
    }
    NetState *n = &np->s->net;
    PadFrame gone = pad_sys(PAD_SYS_GONE);
    for (s32 p = 0; p < NET_MAX_STREAMS; p++) {
        if (!n->occupied[p]) continue;
        u64 G = r->gone_tick[p];
        u64 upto = w->frontier;
        if (G && G <= upto + 1) upto = G - 1;
        for (u64 t = C + 1; t <= upto; t++) net_inject_commit(n, p, t, &w->store[t % NP_SPEC_RING][p], &w->cstore[t % NP_SPEC_RING][p]);
        if (G) { // retired: from G on it reads the gone frame, as on every peer
            n->gone_from[p] = G > C + 1 ? G : C + 1;
            n->gone_frame[p] = gone;
        }
    }
    u64 A = C + FSESSION_SEAT_TICKS;
    if (!session_admit(np->s, lane, A, true)) {
        np_fail(np, "cannot admit this machine's lane");
        return;
    }
    np->me = lane;
    np->streams = 0;
    for (s32 s = 0; s < NET_MAX_STREAMS; s++)
        if (n->occupied[s]) np->streams = s + 1;
    for (s32 s = 0; s < NET_MAX_STREAMS; s++) np->heard_ms[s] = np->now;
    np->conf_present = np->fs->st.room.present;
    np->conf_thru = C;
    np->conf_first = C + 1;
    np->watching = false;
    np->host = false;
    w->seated_tick = C;
    w->seated_at = A;
    w->seated_phase = np->fs->st.phase;
    np->admitted_at[lane] = A;
    w->hello_until = A + 60;
    // (its INFO names the room's content as the others' do: a later spectator may take its snapshot)
    hs_init(&np->hs, lane, 0, NETPLAY_BUILD_ID, (ContentId){ 0, 0 });
    np_content_seated(np);
    if (np->relay) relay_client_seat(&np->rc, (u8)lane);
    np->win_start = np->now;
    snprintf(np->status, sizeof np->status, "playing: stream %d of %d (seated)", (int)lane, (int)np->streams);
    printf("SEATED stream %d at tick %llu, its input from tick %llu\n", (int)lane, (unsigned long long)C, (unsigned long long)A + 1);
    fflush(stdout);
}

// Step confirmed ticks: a few behind the frontier, faster while catching up. Returns how many.
static u32 watch_step(Netplay *np)
{
    NpWatch *w = &np->w;
    FSession *fs = np->fs;
    u64 target = np->cfg.spectate_delay ? np->cfg.spectate_delay : SPEC_DELAY;
    u64 lag = w->frontier > fs->st.tick ? w->frontier - fs->st.tick : 0;
    u32 n = lag <= target ? 0 : lag <= target + 4 ? 1 : lag <= target + 20 ? 2 : (u32)(lag - target > 30 ? 30 : lag - target);
    u32 done = 0;
    s32 lanes = np_lanes(np);
    pack_for(np, fsession_room_pack(fs));   // (the host may have changed the room's pack: fetched ahead of the match that binds it)
    for (; done < n; done++) {
        u64 t = fs->st.tick + 1;
        if (fs->st.phase == SESSION_LOADING && !fsession_can_enter_match(fs)) {
            MatchKey k;
            if (fsession_pending_key(fs, &k)) want_assets(np, &k);
            break;
        }
        PadFrame pads[SESSION_MAX_PLAYERS];
        memset(pads, 0, sizeof pads);
        for (s32 l = 0; l < lanes; l++) pads[l] = w->store[t % NP_SPEC_RING][l];
        SessionCommit cm[NET_MAX_STREAMS];
        s32 nc = 0;
        for (s32 l = 0; l < lanes; l++) {
            const NetCommit *c = &w->cstore[t % NP_SPEC_RING][l];
            if (c->valid) cm[nc++] = (SessionCommit){ l, c->key, c->owner, c->value };
        }
        if (nc) fsession_apply_commits(fs, cm, nc);
        fsession_step(fs, pads);
        u64 sum = fsession_checksum(fs);
        if (w->sum_tag[t % NP_SPEC_RING] == t) {
            w->checked++;
            if (sum != w->sum[t % NP_SPEC_RING]) {
                w->mismatches++;
                if (!np->st.desynced) {
                    np->st.desynced = true;
                    np->st.desync_tick = t;
                    printf("DESYNC spectator at tick %llu: %016llx, the room's %016llx\n", (unsigned long long)t, (unsigned long long)sum,
                           (unsigned long long)w->sum[t % NP_SPEC_RING]);
                    fflush(stdout);
                }
            }
        }
        write_sum(np, t, sum);
        w->stepped++;
        np->st.confirmed = t;
        if (w->seat_lane >= 0 && ((fs->st.room.present >> w->seat_lane) & 1u)) {
            become_player(np, t);
            return done + 1;
        }
    }
    if (np->fs && fs->st.phase == SESSION_LOADING) { // the next match's assets, ahead of the binding tick
        MatchKey k;
        if (fsession_pending_key(fs, &k)) want_assets(np, &k);
    }
    return done;
}

// Ask a seated peer for confirmed ticks the feed hasn't brought: after the snapshot (its own transfer
// time), or a stretch the feeds' overlap didn't cover.
static void ask_gaps(Netplay *np)
{
    NpWatch *w = &np->w;
    if (w->newest <= w->frontier || np->now < w->gap_ms) return;
    bool stuck = np->now > w->frontier_ms + 150 || w->newest > w->frontier + SPEC_FEED_MAX;
    if (!stuck) return;
    s32 dest = -1;
    for (s32 k = 0; k < NET_MAX_STREAMS && dest < 0; k++) {
        s32 s = (w->gap_rr + k) % NET_MAX_STREAMS;
        if (w->peer[s].heard && np->now < w->peer[s].heard_ms + 1500 && !(((w->room.gone | w->room.leaving) >> s) & 1u)) dest = s;
    }
    if (dest < 0) return;
    w->gap_rr = dest + 1;
    u8 body[10];
    u64 cnt = w->newest - w->frontier;
    ss_w64(body, w->frontier + 1);
    ss_w16(body + 8, (u16)(cnt > 1024 ? 1024 : cnt));
    watch_send(np, SP_GAPREQ, dest, body, sizeof body);
    w->gap_ms = np->now + 200;
}

// The log fallback: rebuild tick 0 from the relay's boundary, then replay its FEED records.
void spec_on_boundary(Netplay *np, const u8 *payload, u32 len)
{
    NpWatch *w = &np->w;
    if (!np->watching || !w->log_mode || w->log_boundary || w->log_pending || len < 5 + 12 + SPEC_INFO_BODY) return;
    u32 idx = ss_r32(payload);
    const u8 *d = payload + 5;
    if (ss_r64(d) != 0 || ss_r32(d + 8) != SPEC_BOUNDARY_MAGIC) return;
    NpSpecInfo r;
    info_read(d + 12, 0, &r);
    if (!adopt_room(np, &r)) return;
    w->room = r;
    w->have_room = true;
    w->log_idx0 = idx;
    w->log_pending = true;
    w->log_occupied = r.occupied;
    return;
}

// The log fallback's tick 0, once the room's first content is here (normal mode).
static bool log_start(Netplay *np)
{
    NpWatch *w = &np->w;
    if (!content_for(np)) return false;
    if (!np->agreed || !pack_for(np, np->agreed->pack_hash)) return false;
    u32 idx = w->log_idx0;
    w->log_pending = false;
    const SessionContent *content = np->agreed;
    np->fs = calloc(1, sizeof *np->fs);
    fsession_init(np->fs, content, (FSessionAssets){ np_get_assets, np }, np_seed32(np->seed));
    fsession_set_packs(np->fs, np->cfg.packs);
    fsession_set_room(np->fs, w->log_occupied);   // (netplay.c start_session: the room's streams at tick 0)
    np->fs->networked = true;
    w->frontier = 0;
    w->frontier_ms = np->now;
    w->log_boundary = true;
    w->log_next = idx;
    relay_client_logreq(&np->rc, idx);
    w->logreq_ms = np->now;
    if (np->cfg.sums_path && !np->sums_file) np->sums_file = fopen(np->cfg.sums_path, "w");
    w->state = NW_WATCH;
    np->phase = NP_PLAYING;
    snprintf(np->status, sizeof np->status, "room %s: spectating (replaying the log)", np->room_code);
    printf("WATCHING from tick 0 (the room's log from record %u)\n", idx);
    fflush(stdout);
    return true;
}

void spec_on_log(Netplay *np, u32 idx, const u8 *payload, u32 len)
{
    NpWatch *w = &np->w;
    if (!np->watching || !w->log_boundary) return;
    if (spec_is_packet(payload, len) && payload[5] == SP_FEED) take_feed(np, payload, len);
    if (idx >= w->log_next) w->log_next = idx + 1;
}

SessionStep spec_watch_frame(Netplay *np)
{
    NpWatch *w = &np->w;
    if (!np->watching) return SESSION_IDLE;
    if (!w->joined_ms) w->joined_ms = w->heard_any_ms = np->now;   // (the caller's clock, from its first frame)
    rx_settle(np);
    if (np->phase == NP_FAILED) return SESSION_IDLE;
    if (!w->log_mode && np->now >= w->hello_ms) {
        send_hellos(np);
        w->hello_ms = np->now + (w->state == NW_WATCH ? 1000 : 400);
    }
    // the host gone (or the whole room quiet): closed, as for the players
    if (w->have_room && ((w->room.gone | w->room.leaving) & 1u)) {
        np_closed(np, "the host left: the room is closed");
        return SESSION_IDLE;
    }
    if (np->now > w->heard_any_ms + (w->state == NW_WATCH ? NETPLAY_SILENCE_MS : 15000u)) {
        np_closed(np, w->state == NW_WATCH ? "the room went quiet: it is closed" : "nobody in the room answers");
        return SESSION_IDLE;
    }
    switch (w->state) {
    case NW_HELLO: {
        // Every stream in the room answers first (so the source is the rule's, not the fastest), or a second passes.
        if (!w->first_info_ms) return SESSION_IDLE;
        bool all = true;
        u8 in_room = (u8)(w->room.occupied & ~(w->room.gone | w->room.leaving));
        for (s32 s = 0; s < NET_MAX_STREAMS; s++)
            if (((in_room >> s) & 1u) && !w->peer[s].heard && !w->peer[s].bad) all = false;
        if (!all && np->now < w->first_info_ms + 1000) return SESSION_IDLE;
        s32 src = pick_source(w);
        if (src < 0) return SESSION_IDLE;
        if (!adopt_room(np, &w->peer[src].info)) return SESSION_IDLE;
        w->source = src;
        w->nonce = w->nonce * 1664525u + 1013904223u + (u32)np->now;
        w->meta = false;
        w->progress = 0;
        w->progress_ms = np->now;
        ask_snapshot(np);
        w->state = NW_SNAP;
        printf("SNAPSHOT asked of stream %d\n", (int)src);
        fflush(stdout);
        return SESSION_IDLE;
    }
    case NW_SNAP: {
        if (!w->meta && np->now >= w->asked_ms + 400) ask_snapshot(np);
        asset_receiver_poll(&np->rx, np->now);
        u64 prog = np->rx.st_chunks_in + (w->meta ? 1 : 0);
        if (prog != w->progress) w->progress = prog, w->progress_ms = np->now;
        if (w->snap) {
            w->state = NW_LOAD;
            return SESSION_IDLE;
        }
        bool src_out = (((w->room.leaving | w->room.gone) >> w->source) & 1u) != 0;
        if (src_out || np->now > w->progress_ms + SPEC_SOURCE_IDLE_MS) {
            printf("SNAPSHOT source stream %d %s: asking another\n", (int)w->source, src_out ? "is leaving" : "went quiet");
            fflush(stdout);
            w->peer[w->source].bad = true;
            w->state = NW_HELLO;
            w->first_info_ms = np->now - 1000;   // (choose now: the others have answered already)
        }
        return SESSION_IDLE;
    }
    case NW_LOAD:
        load_snapshot(np);
        return SESSION_IDLE;
    case NW_LOG:
        if (w->log_pending) {
            if (w->addr && np->now >= w->hello_ms) { // (a relay that routes to us: the peers' INFO, then the content)
                send_hellos(np);
                w->hello_ms = np->now + 400;
            }
            log_start(np);
            return SESSION_IDLE;
        }
        if (np->now > w->joined_ms + 10000) np_fail(np, "no room boundary from the host's room: it can't route to spectators and its log no longer covers the session");
        return SESSION_IDLE;
    case NW_WATCH: break;
    }
    // watching
    if (w->log_mode) {
        if (np->now >= w->logreq_ms + 100 && w->frontier < np->fs->st.tick + NP_SPEC_RING / 2) {
            relay_client_logreq(&np->rc, w->log_next);
            w->logreq_ms = np->now;
        }
        if (w->frontier == 0 && w->newest > SPEC_FEED_MAX && np->now > w->joined_ms + 5000) {
            np_fail(np, "the room's log no longer reaches back to tick 1: nothing to replay from");
            return SESSION_IDLE;
        }
    } else {
        ask_gaps(np);
    }
    if (w->want_seat && w->seat_lane < 0 && !w->seat_full && np->now >= w->seatreq_ms) {
        watch_send(np, SP_SEATREQ, 0, NULL, 0);
        w->seatreq_ms = np->now + 500;
    }
    u32 n = watch_step(np);
    snprintf(np->status, sizeof np->status, "room %s: spectating%s", np->room_code,
             w->seat_lane >= 0 ? " (seated at the next character select)" : "");
    return n ? SESSION_ADVANCED : SESSION_IDLE;
}

// A new player still catching up: the confirmed input it holds goes into its session until the peers'
// own packets carry on (and the feed keeps coming while it says HELLO).
void spec_player_catchup(Netplay *np)
{
    NpWatch *w = &np->w;
    if (!w->seated_at || !np->s) return;
    NetState *n = &np->s->net;
    u64 conf = net_confirmed(n);
    if (conf >= w->hello_until) {
        w->seated_at = 0;   // done: its packets and the peers' carry everything now
        return;
    }
    for (s32 p = 0; p < NET_MAX_STREAMS; p++) {
        if (!n->occupied[p] || n->local[p] || n->gone_from[p]) continue;
        for (u64 t = n->have_thru[p] + 1; t <= w->frontier && w->tag[t % NP_SPEC_RING] == t; t++)
            net_inject_commit(n, p, t, &w->store[t % NP_SPEC_RING][p], &w->cstore[t % NP_SPEC_RING][p]);
    }
    if (np->now >= w->hello_ms) {
        send_hellos(np);
        w->hello_ms = np->now + 500;
    }
    // what neither the feed nor the peers' windows brought
    if (w->newest > w->frontier) ask_gaps(np);
}
