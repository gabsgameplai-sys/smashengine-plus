# engine/session: netplay (rollback session, transports, transfers, replays)

FRONTEND §3.1's `engine/session/` layer. It sits above the World and never includes `engine/core`. It drives any
simulation through `SessionSimIface`.

Rooms are peer to peer: a player's app hosts the room and the others dial its address; the project runs no server.
"Relay" in this layer's names (`relay_wire`, `relay_client`, `hostrelay`) means that room server embedded in the host's app.
`docs/ONLINE.md` is the player-facing guide; research/ui/netplay_hosting_plan.md has the design.

| File | What |
|---|---|
| `pad.h` | `PadFrame`, the 8-byte integer wire pad (FRONTEND §3.2) |
| `net.[ch]` | the protocol, with frame-advantage time sync |
| `snap.[ch]` | the snapshot ring over opaque state buffers |
| `session.[ch]` | the frame driver: resim, stamp, send, advance, confirmed walk |
| `replay.[ch]` | recording at confirmation, and headless verify |
| `assets.[ch]` | the pre-match handshake and the reliable blob transfer (a spectator's snapshot, content epochs) |
| `asset_codec.c` | a transfer's wire form: raw, deflate (zlib) or zstd, bounded decode |
| `relay_wire.[ch]`, `relay_client.[ch]` | the room envelope and the lobby client (hosting and joining a room) |
| `hostrelay.[ch]` | the room inside a host's app: routing, admission, spectators, the retained log; on its own thread |
| `netaddr.[ch]` | this machine's IPv4 addresses labelled by network (LAN, Hamachi, Tailscale, ZeroTier, Radmin, VPN, public) for the host's room screen |
| `netsock.h`, `netsock_udp.c` | the datagram seam: UDP/Winsock |
| `tools/sessionpeer.c` | a headless peer in a room (hosting it with `--host-room`, or joining it) or over direct UDP, with the mock sim |
| `tools/room_e2e.sh` | two sessionpeers in a room one of them hosts |
| `tests/` | `mesh` (lossy-channel mesh runs), `replay`, `assets`, `wire`, `commit`, `hostrelay`, `netaddr` |

## The contract a simulation must satisfy

```c
typedef struct SessionSimIface {
    size_t state_size;                                        // bytes of one snapshot, fixed
    void (*save)(void *sim, void *buf);                       // all mutable sim state -> buf
    void (*load)(void *sim, const void *buf);                 // buf -> sim, exactly
    void (*step)(void *sim, const PadFrame *in, s32 nlanes);  // one tick, one frame per lane
    u64  (*checksum)(void *sim);                              // optional; NULL = FNV-1a over save()
} SessionSimIface;
```

- `step` is a pure function of (state, inputs): no I/O, no allocation, no wall-clock reads, no reads of the ring. Lane *i*
  is stream *i*; unoccupied lanes get a zero `PadFrame`.
- `save` covers everything `step` reads or writes, which rules out `static` state in sim paths (FRONTEND §3.3). The
  `mut-leaky-sim` mesh run shows a leak being caught.
- `checksum` must be equal on every machine for equal states, so it can't hash pointer values (FRONTEND §2.2 #1). The FNV
  default is only valid for a pointer-free, padding-zeroed POD.
- The session owns the tick number. `PadFrame` to `InputRaw` conversion happens inside `step`, per fighter's GameModule.
- `state_size` sets the ring cost: 16 slots x `state_size`.

The replay rebuild callback (`ReplayRebuild`) builds the tick-0 state from a replay header's descriptor blob and seed.

## Protocol decisions (see `net.h` for the long form)

- Defaults: input delay 2, max prediction 8, a 16-slot ring (FRONTEND §3.3). The send window is 16 frames, with redundant
  carry and no NACKs.
- **The input delay is the room's, agreed in the HELLO.** Every peer must use the same one: `net_init` takes every stream as
  known-neutral through the local delay, so peers on different delays would read each other's first real frames as neutral.
  Stream 0's HELLO carries its choice (fixed N, or AUTO) and every HELLO the sender's round trip to the room server (ECHO);
  `hs_agreed_delay` turns them into one value on every peer (AUTO: the frames covering half the slowest link, the two slowest
  legs added, 1..4). A spectator takes the room's from INFO.
- Prediction repeats the last frame and does no stick decay, because integers compare exactly.
- **Time sync.** Every packet carries the sender's sim tick and its smoothed advantage over the receiver, so one-way latency
  cancels in `(local - remote)/2`. A peer more than one frame ahead holds one frame, at most once per 60 ticks.
- Packets use the inner magic `SENP` (`net.h` has the version).

## Rooms

```sh
sessionpeer --host-room 43434 [--slots 4] [--wait 2]   # prints HOSTING on UDP <port>, ROOM <code>
sessionpeer --relay HOST:43434 --room -                # join the host's room by its address alone
```

`smashengine --host-room [PORT]` (or `smpeer --host-room`, `sessionpeer --host-room`, `NetplayConfig.mode` NP_RELAY_HOST)
starts `hostrelay` on UDP PORT (43434, or the next free one) on a thread of its own, and joins its own room over loopback like
any client. Joiners dial the host's address (`--relay HOST:PORT --join CODE`, or `--join -` for the room by the address
alone: a JOIN for room code 0 takes a host's only room).

The room server provides rooms, CREATE / JOIN / START, the admission exchange and its deadline, listeners, spectator
addresses, SEAT, the boundary and the retained log, and a CREATE rate limit. It never parses a DATA payload.

- **Room password**: CREATE `[streams, cap, wait, pwlen, pw...]` can set it (the host's config sets it); JOIN
  `[streams, pwlen, pw...]` must match.
- **Refusal reasons**: JOINED `[0xFF, 0, cap, addr, reason]`, `RELAY_REFUSE_*` (unknown, no room, full, password, kicked,
  server full).
- **Kick** (`hostrelay_kick`, `netplay_kick`): the member's slots are freed, its datagrams dropped, and it is answered with
  `RELAY_REFUSE_KICKED` (its netplay closes the room); the other peers retire its stream as they would a peer that went silent.
- **ECHO** (control kind 15): the token back, so a client knows its round trip to the host and its address as the host sees
  it (`RelayClient.rtt_ms`, `seen_ip`). In a room of three or more players the ECHO answers also list the other joiners'
  addresses: they probe each other directly (`RELAY_DPROBE_MAGIC`, never the room's traffic) and report it, so the host's room
  screen shows each pair's round trip through the host and direct (`netplay_links`, the LINKS log lines).
- **Spectators**: a listener gets an address (8 + id, JOINED's fourth byte; `NET_MAX_ADDRS`) and receives DATA for as long as
  it stays in the room, seated or not. The **SEAT** control (14) seats a listener in a lane its room agreed on, answered with
  a JOINED for the lane. `HostRelayConfig.max_specs` / `NetplayConfig.max_specs` cap listeners (more are refused FULL).
- **Start early** (`hostrelay_start_room`, `netplay_start_room`): the START goes out with the clients in, the lanes stay the
  room's cap, so a later joiner watches and can take a free seat.
- **Retained log**: 16384 records / 8 MB a room, one FEED record per 4 confirmed ticks (spectate.h).
- A lobby that hears nothing from the address it dialed gives up after `NetplayConfig.reply_ms` (5 s) with a plain reason
  (no reply: forward the port or use a VPN).

`engine/frontend/tools/menu_e2e.sh` drives the menus headless against smpeers on loopback.

### Wire constraints

1. The envelope keeps the `SLRL` magic, version 3, 12 bytes (`u32 magic, u8 ver, u8 kind, u8 dest, u8 flags, u32 room`);
   `tests/wire.c` pins golden bytes. The inner packet has its own magic (`SENP`).
2. A room has up to 8 slots (`NET_MAX_STREAMS`, 8-player Smash). START carries `[cap, occupied, seed]`: lanes = `cap`,
   streams = `occupied`.
3. A client datagram is at most 12 + 512 bytes. The largest protocol packet is 180 B; asset chunks carry 490 B of data (512 B
   total); a resource request's CHUNK carries 494 B, its REQ at most 256 B and its ACK 276 B. The host's LOG and BOUNDARY
   replies can exceed that, so clients receive into 2048 bytes.
4. The handshake and content transfers ride DATA, which is forwarded opaquely to occupied slots as soon as a client has
   JOINED, before START. They are paced by a per-poll burst cap (the frontend's 128 chunks a 60 Hz poll, about 3.7 MB/s) with
   up to 2048 chunks (about 1 MB) in flight.
5. Late join: `sessionpeer` can emit `DEST_LOG` records every 4 frames, which the room retains. The frontend (netplay.c) writes
   FEED records instead and catches spectators up from a peer's snapshot (FRONTEND §3.11). The boundary descriptor is
   `u64 tick` + opaque bytes and fits in 512 B.
6. Slot spoofing inside a room is a known gap: a room trusts its members.

## Running

```sh
cmake -S . -B build && cmake --build build
ctest --test-dir build -R session_          # mesh, replay, assets, wire: all headless
engine/session/tools/room_e2e.sh build      # two sessionpeers in a room one of them hosts
```
