# Plan: hosting rooms without a public relay (2026-12-08)

*Not scheduled. The player's decision (2026-12-08): the project will not run a public relay. Players either run a relay
themselves or connect peer to peer, over a VPN (Hamachi, Tailscale, ZeroTier, Radmin) or a forwarded port. Both are fully
supported features in the app's UI: a host starts a room from the menus and several players join it.*

*2026-12-26: the player chose peer to peer only. The standalone relay (`relay/`), its deploy script and the app's relay
server support (`SM_RELAY`) were removed (the release checklist, FRONTEND.md "Peer-to-peer rooms only"); what this plan
says about running a relay yourself is history.*

## Where things stand

- **Relay** (`relay/`, Go, "slosh"): rooms with codes, any number of peers, spectators (its catch-up log), the LEAVING agreement,
  report uploads (`/report` on its HTTP port), the browser leg (WebRTC). It never parses a payload: it routes by the 12-byte
  envelope (relay/main.go header). The app defaulted to our server (`RELAY_DEFAULT` in `engine/frontend/app/settings.h`, removed in phase 2;
  `main.c:47`).
- **Direct** (`--direct :PORT` / `--direct HOST:PORT`, `NP_DIRECT_HOST/JOIN`): plain UDP between **two** peers only
  (`netplay.c:82` "one peer"); the host learns its peer from the first datagram. Command line only, no UI, no spectators.
- UI: the shell's "CONNECT TO RELAY" page (`shell.c:1074`, `relay_page`), then host / join by code.

## The design: the host's app is the relay

A host starting a room runs a **relay inside the app** (the slosh routing, in C, on a UDP port) and joins it as stream 0
over loopback. Joiners use the existing relay join (`NP_RELAY_JOIN`) aimed at the host's address. So:

- Multiple joiners, spectators, seats, catch-up, LEAVING and room codes keep working, with **no change to the netplay
  protocol or the sim** (the relay is payload-blind by design).
- The topology is a star around the host. Host-to-joiner traffic takes the direct path (the latency of peer to peer); joiner-to-joiner
  traffic takes two legs through the host. In a 1v1 that is identical to direct. With 3-4 players it adds the host leg for the other
  joiners; a later step (phase 5) makes those links direct as well.
- A self-hosted standalone relay (the Go binary) stays the same protocol, so "connect to a relay" and "join a player's room" are one
  code path with a different address.
- The two-peer `--direct` mode stays as a hidden dev flag (decided 2026-12-08), not in the UI.

Rejected: shipping the Go relay as a subprocess (a second binary per platform, process management, antivirus prompts) and a
full-mesh protocol from the start (new netplay code and tests for every phase, where the star needs none).

## To-do

### Phase 1: the embedded relay (engine/session)
- [x] Port the relay's routing to C (`engine/session/hostrelay.[ch]`): rooms, the envelope routing, CREATE / JOIN / START, the
  catch-up log (catchup.go), the limits (limit.go), the reports agreement (report.go) as far as rooms need it. No WebRTC leg
  (browser peers need a real relay). Payload-blind, as slosh.
- [x] Run it on the app's network thread (never the sim thread); one room per host app; bind address and port configurable
  (default 43434, fall back to the next free port). Done: a thread of its own (`hostrelay_start`), `NetplayConfig.host_room`
  / `host_port` / `host_bind`; `smashengine --host-room [PORT]`, `smpeer --host-room [PORT]`.
- [x] The host joins its own relay over loopback (or an in-process queue if loopback costs measurable latency). Loopback;
  not measured against a queue (the relay thread wakes on the datagram, so the hop is a kernel copy each way).
- [x] Port relay/server_test.go, catchup_test.go and spectate_test.go cases to ctest against `hostrelay`, and run
  `relay_e2e.sh` / `room_e2e.sh` against it (smpeer drives it headless). Done: `session_hostrelay`; `RELAY=embedded
  room_e2e.sh` runs every room case with the host's smpeer as the relay, and the `hostroom` / `kick` cases always do.
- [x] Room access: an optional room password, off by default (decided 2026-12-08; the code is no longer secret enough when the
  address is shared in public chats); the host can kick a peer. Done: `--password`, `hostrelay_kick` / `netplay_kick`
  (`smpeer --kick-at TICK:SLOT`); refusals carry a reason byte (wrong password, kicked, full, no room).
- [x] Bump `NETPLAY_BUILD_ID` only if the wire changes (the password does: a JOIN field). The wire changed (the JOIN /
  CREATE password, JOINED's reason byte; and the dead fields dropped in the same change: cxchg's round word, the FEED's
  reserved word); the bump is the merge's.

### Phase 2: the UI
- [x] Online page replaces "CONNECT TO RELAY" with three entries: **Host a room**, **Join a room**, **Relay server** (settings).
  Done: HOME's PLAY ONLINE opens it (`engine/frontend/app/shell_online.c`).
- [x] Host a room: port, password, max players and spectators; then the room screen shows **the addresses to share**:
  every local interface's address labelled by kind (LAN, VPN adapters recognised by range or name: Hamachi 25.x, Tailscale
  100.64/10, ZeroTier, Radmin 26.x, and "public, needs a forwarded port"), each with a copy button, plus the room code.
  Done: `engine/session/netaddr.[ch]` (getifaddrs / GetAdaptersAddresses; the kinds unit-tested in `session_netaddr`);
  the spectator cap is `HostRelayConfig.max_specs`. macOS names ZeroTier's adapter `feth`, so there it reads as a LAN.
- [x] Join a room: address[:port] plus code or password; a recent-hosts list (saved in settings, per profile).
  Done: the address and the password (the code only through a relay server); `join.recent.N` in settings.ini (the
  user's settings file; passwords are never saved).
- [x] Relay server: optional address of a self-hosted relay; when set, Host / Join use it instead of the embedded one (the
  room code flow as today).
- [x] Room screen: the players and spectators with each one's round-trip ms and jitter, host controls (kick, start, close).
  Done: round trips once the room plays (`NetplayStats.ping_ms` / `jitter_ms`, RFC 3550's estimator); before it
  starts, each member's leg to the host from its ECHOs (below; PB-W-NET-DELAY), with its address and how long it has
  been silent. START is `hostrelay_start_room` (2 or more players in).
- [x] The rollback delay setting on the room screen. Done (PB-W-NET-DELAY): the delay was per peer
  (`NetplayConfig.delay`) and nothing made the peers agree, which was a latent desync, not only unfairness: `net_init`
  takes every stream as known-neutral through the LOCAL delay, so a peer with delay 2 treated a delay-4 peer's real
  frames 3..4 as neutral. Now the host's choice rides its HELLO (`delay_pick`: fixed N frames or AUTO) beside every
  member's round trip to the room's relay (`rtt_ms`, measured by the new relay ECHO), and every peer works out the same
  value (`hs_agreed_delay`): the fixed N, or with AUTO the frames covering half the slowest link (the two slowest legs,
  a link through the relay being both), 1..4. A spectator takes the room's from INFO (its reserved byte). The room
  screen's INPUT DELAY cycler (AUTO, 1..8; the setting `host_delay`) works while the room gathers and shows the auto
  estimate; afterwards it shows the room's ("2 FRAMES (AUTO)"); the net panel says DELAY N AUTO. A joiner's own
  `--delay` is no longer used. Wire change: the HELLO's last three bytes (were zero), INFO byte 26, relay kinds 15 / 16.
  Measured (room_e2e `delay`, loopback with 40 ± 30 ms and 5% loss a datagram): auto picks 4 frames from a 120 ms link
  and the three peers' rollbacks are 16-58 a match (max depth 2-3) against 88-129 (max depth 5) at the old fixed 2.
- [x] Clear failure text: "no reply from HOST:PORT after 5 s: the host's port is not reachable. Use a VPN or forward UDP
  PORT on the host's router" (not a silent spinner). Done: `NetplayConfig.reply_ms`; a failed or refused connection
  goes back to its page with the reason in a box (wrong password, kicked, full, no reply).
- [x] Controller-navigable like every shell page; text entry with an on-screen keyboard. Done: the shell had none, so
  `shell_osk_*` (shown while a text field is typed into: the pad moves over the keys, A types, B closes; the keyboard
  and the mouse still work).
- [x] Remove `RELAY_DEFAULT` (our server) and the `main.c:47` mention; `$SM_RELAY` and the setting stay. Done: the
  setting is empty unless a relay is set (settings version 7 drops an older file's value).
- Checked headless on loopback: `engine/frontend/tools/menu_e2e.sh` (the app hosts from the menus and an smpeer joins
  by address, the host starts early and kicks; the app joins an smpeer's room by address and password; the wrong
  password; no reply).

### Phase 3: reachability help
- No UPnP / NAT-PMP port mapping (decided 2026-12-08: it would help roughly half to two-thirds of home hosts at best, none behind
  CGNAT or double NAT; VPNs work regardless of the router).
- [x] A "test my port" check needs an outside observer; without a public server, offer it only when a relay server is set.
  Done (PB-W-NET-DELAY): HOST A ROOM, with a relay server set, has UDP PORT and TEST MY PORT (`engine/session/porttest.[ch]`).
  The app listens on the port and, from another socket, sends the relay PORTTEST [nonce, port]; the relay (relay/probe.go,
  and the embedded relay too) answers with the address it sees and, from a socket of its own on another port, sends a
  probe to that IP at the port: arriving means reachable. Neither reply is longer than its request; the probes go only to
  the requester's IP, 8 bytes, 3 at once then one per 10 s per IP. A relay on the player's own network (a private address
  seen) is said to test only that network. Tests: relay `TestPortTest*`, `session_hostrelay` `porttest_open_closed_taken`,
  menu_e2e `porttest`.
- [x] Docs: a player-facing page "Playing online": VPN setup per service (generic steps, no affiliate links), port forwarding,
  running your own relay (`relay/` build and flags, a container recipe), what a firewall prompt on first host means.
  Done: `docs/ONLINE.md` (linked from FRONTEND §3.10 and the Windows README; the Windows zip ships it as ONLINE.md).

### Phase 4: things that used our server
- [x] Crash and desync reports (`report.c` posts to the relay's HTTP `/report`): with no public relay, save reports locally
  and offer "open folder"; post only to a configured relay. Done: with no relay (setting, `--relay`, `$SM_RELAY`,
  `$SM_REPORT_URL`) the page is SAVE A REPORT, the zip stays in `<log folder>/reports`, OPEN FOLDER shows it (also after
  a failed upload); `--send-report` prints `REPORT SAVED`. The upload is plain http to an IP address, localhost or a
  .local name (a self-hosted relay over a LAN or VPN has no TLS), https to any other name.
- [x] Discontinue the WebAssembly (browser) build (decided 2026-12-08): remove its CMake branch, the WebRTC transport
  (`engine/session/netsock_rtc.c`, the browser half of `netsock.h`), the relay's browser leg (`relay/rtc.go` and its test, the
  signaling and ICE ports), the `/smash/` web page and its part of `tools/server/smashserver.sh`; update DESIGN / RELAY.md.
  Done (DESIGN "Release branch" lists it); the relay's HTTP port now only takes reports. RELAY.md is slosh's document
  (not in this repo): engine/session/README.md and the relay's comments carry the change here.
- [x] `tools/server/smashserver.sh` and the relay docs: reword from "our server" to "your server". Done: the script
  needs `SERVER=user@host` (no default host) and installs only the relay and its report proxy.

### Phase 5 (later): direct links between joiners
- [ ] Per-link peer to peer as RELAY.md §1 planned: the host relay tells each pair the other's address, both send to it, and a
  link that gets replies swaps its destination from the host to the peer; links that don't stay routed through the host. On a
  VPN every pair is directly reachable, so a 4-player VPN room becomes a full mesh.
- [x] Measure first: whether the extra host leg matters for 3-4 player rooms (log per-link RTT in the room screen).
  Done (PB-W-NET-DELAY), the measurement only (no direct links): in a room the app hosts with 2 or more joiners, the
  embedded relay's ECHO answers list each joiner the other joiners' addresses (as the host sees them); joiners probe
  each other directly (`RELAY_DPROBE_MAGIC`, from their room socket, answered only to a listed address) and report the
  round trips in their ECHOs. The host's room screen lists LINKS: THROUGH YOU / DIRECT per joiner pair, and the log has
  `LINKS p2-p3 via host 40 ms direct 21 ms` every 5 s (`netplay_links`). On loopback through the 60 Hz poll the direct
  link is about half the relayed one (21 vs 40 ms: one poll wait each side instead of two legs'); "no reply" means the
  pair's NATs would not let a direct link through. Joiners' addresses are shared with the other joiners only in such a
  room (they already share the host's). Real numbers need two machines over a VPN and over the internet (below).

### Tests and measurements
- [x] Headless e2e: a host app plus three smpeer joiners plus a spectator, all on loopback, a full match with a late join and a
  leave (`room_e2e.sh` variant). Done: `room_e2e.sh` `hostroom` (the host is an smpeer with `--host-room`: the same
  netplay.c the app runs).
- [ ] Measure RTT, jitter and rollback frames for: the public relay (while it is still up) vs the embedded relay, on the same
  pair of machines (Studio and mini over LAN and over a VPN). Needs the two machines and a player; the NETSTATS lines,
  the room screen's LINKS and the agreed DELAY line now carry what to compare.
- [x] Headless e2e for the delay, the links and the port test (PB-W-NET-DELAY): menu_e2e `host` (INPUT DELAY set to 3 on
  the room screen, both peers DELAY 3 fixed), `links` (a room of three: the joiners' direct link measured, everyone on the
  same automatic delay), `porttest`; room_e2e `delay` (embedded relay, auto, a joiner asking 7) and `delayfix` (Go relay,
  4 fixed).

## Decisions

- 2026-12-08: no UPnP / NAT-PMP; the room password is optional; the WebAssembly (browser) build is discontinued.
- 2026-12-08: `--direct` (two peers, no relay) stays as a hidden dev flag, not in the UI.
