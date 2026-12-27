# Networking and FFmpeg audit (2026-12-24, NET-FF-AUDIT)

What ships is LAN play: a player hosts a room on their own computer (the embedded relay, `engine/session/hostrelay.c`) and the
others join it by its address (`--join - --relay ADDRESS[:PORT]`, or HOME's PLAY LAN page). The internet relay server (`relay/`,
Go) does not ship. "Release" here means a build with `SM_DEV_TOOLS` off (`CMAKE_BUILD_TYPE=Release`, which `tools/windows/build.sh`
and `tools/linux/build.sh` use) and `SM_RELAY` off (the default everywhere). There is no macOS package script yet.

**Update 2026-12-26 (SRC-NORELAY):** the relay server is out of the source: `relay/`, `tools/server/smashserver.sh`, the
`SM_RELAY` option with everything it guarded (the RELAY SERVER page, `--host`, `$SM_RELAY`, the report upload and
`report_url`), and the PORTTEST constants. The rows below that name them are history; every build is now what the
release build was (LAN / VPN / forwarded-port rooms a player's app hosts, reports saved only).

## 1. Where the networking code lives

| File | What it does | In the LAN flow | Release app | How it is switched off |
|---|---|---|---|---|
| `engine/session/netsock_udp.c`, `netsock.h` | the one UDP socket seam (BSD sockets, Winsock) | yes | linked | - |
| `engine/session/relay_wire.c` | the relay envelope (12-byte header) and its control payloads | yes | linked | - |
| `engine/session/relay_client.c` | a client of a relay: CREATE/JOIN, PING, ECHO round trips, direct probes between joiners | yes (host to its own relay on loopback, joiners to the host) | linked | room codes: see main.c |
| `engine/session/hostrelay.c` | the relay inside the host's app, on its own thread, only while hosting | yes | linked | - |
| `engine/session/netaddr.c` | this machine's IPv4 addresses for the room screen (getifaddrs / GetAdaptersAddresses; no server is asked) | yes | linked | - |
| `engine/session/net.c`, `session.c`, `assets.c`, `asset_codec.c` | the rollback protocol, the handshake, the blob transfer (spectators, packs) | yes | linked | - |
| `engine/frontend/netplay.c`, `spectate.c`, `cxchg.c` | the frontend's netplay driver, spectating and seat taking, the content rounds | yes | linked | `--direct` (NP_DIRECT_*): refused by the release app; kept for smpeer and the e2e |
| `engine/frontend/app/shell_online.c`, `main.c` (SHELL_ACT_CONNECT, the CLI) | the PLAY LAN pages and `--host-room` / `--join` | yes | linked | the RELAY SERVER page, `--host`, `$SM_RELAY`: `SM_RELAY` off; `--join CODE`: refused without `SM_RELAY` (new) |
| `engine/frontend/app/reportsend.c`, `engine/frontend/report.c` | problem reports; the upload runs `curl` to a relay's HTTP port | upload: no | the zip is saved only | `SM_RELAY` off (`report_url` stays: a string function) |
| `engine/frontend/app/prclient.c`, `engine/frontend/padlock.c`, `padlink.c` | the pad router's client (loopback UDP) and the tick lock | no | no socket | without `SM_DEV_TOOLS` prclient opens no socket and the tick lock is stubbed (new); `--padrouter`, `--tick-lock` were refused already |
| `engine/frontend/app/shellcredits.c` via `SDL_OpenURL` | a credit card's link, opened in the system browser on a click | no traffic of the app's own | linked | - |
| `engine/frontend/tools/smpeer.c`, `engine/session/tools/sessionpeer.c` | headless peers (any relay, direct UDP) for the e2e scripts | no | separate exes | built in every config (the e2e runs on a release-configured tree), no longer in the Windows package unless `SM_WIN_DEV_TOOLS=ON` (new) |
| `tools/padrouter/` (padrouter, prcpu, m64input, padlock_client), `tools/playtest/playtest.cpp` | the playtest router (UDP on loopback, DSU) and its launcher | no | not built | only with `SM_DEV_TOOLS` (new); m64probe/m64input need a local mupen64plus |
| `probes/cemu/devserver.c`, `probes/` | the emulators' probe servers (loopback TCP) | no | not built here | the emulator patches' own builds |
| `relay/` (Go), `tools/server/smashserver.sh` | the standalone relay and its deploy script | no | not shipped | not part of the CMake build (`relay_report` test only, when Go is here) |
| `engine/frontend/tools/*_e2e.sh`, `engine/session/tools/relay_e2e.sh`, `tools/test_*.py` | tests over loopback | no | not shipped | - |
| `tools/**/*.py` (wiki and media fetchers, emulator drivers) | developer tools; some fetch over HTTP | no | not shipped | the packages copy exes and `data/` only |
| FFmpeg's protocols | none built on Windows or by `tools/macos/ffmpeg.sh`; the app opens clips through its own AVIO with `protocol_whitelist=none` and `io_open` denied | - | - | see §4 |

SDL3 has no networking; the app links no HTTP library. `nm -u` of the release app before and after (macOS, build-rel):
`bind getaddrinfo getifaddrs getsockname inet_ntop inet_pton recvfrom recvmsg select sendto setsockopt socket` stay (the LAN
flow); `connect`, `send`, `recv` and `poll` are gone with the pad router's tick lock (`pllock_*` no longer linked). The netplay
families still defined: `net_*`, `netplay_*`, `netsock_*`, `netaddr_*`, `hostrelay_*`, `relay_*`, `prclient_*` (local hotkeys
only), `pl_*` (the router's datagram format, parsed only by prclient).

## 2. What listens, and when

- At idle (menus, local play) the release app has no socket at all (`lsof -i` on a headless run: none).
- Hosting (`--host-room` or HOST A ROOM): the embedded relay binds UDP `*:PORT` (43434 by default, the next free one up to 16
  tries) on every interface, as a LAN/VPN/forwarded host must; the host's own client of it now binds `127.0.0.1` (it was
  `*:ephemeral`). Both close when the room closes.
- Joining: one UDP socket, `*:ephemeral` (the kernel binds it on the first send), to the host's address. A 3-4 player room's
  joiners also send 12-byte direct probes to each other's addresses as the host's ECHO lists them (the LINKS list).
- Nothing contacts a server: no relay is set in a release build, reports are only saved, netaddr reads local interfaces only.

## 3. Received-packet validation (what ships)

Fixed:
- **hostrelay: a stack buffer overflow.** The relay read datagrams up to 2048 bytes and retained a DATA-to-LOG payload of any
  length; `send_log` copied it back into a 516-byte stack buffer when a spectator asked for it (AddressSanitizer:
  stack-buffer-overflow). Any room member, spectators included, could trigger it on the host. Datagrams over
  `RELAY_MAX_PACKET` are now dropped whole (the Go relay reads no more), and `retain` refuses an oversize record.
- **Transfers sized by the sender.** A single OFFER made a receiver allocate up to ~544 MB (`ASSET_MAX_BLOB` 512 MB plus the wire
  form). A spectator's receiver now takes at most its largest blob (snapshot, content blob or pack) and a player's pack receiver
  `SM_PACK_MAX_FILE`.
- **SEAT lane.** A spectator took any lane byte 0..254; shifts by it past 31 were undefined. It must be `< NET_MAX_STREAMS`.

Tests: `session_hostrelay` gains `oversize_datagram_dropped` and `garbage_never_breaks_the_relay` (3000 random datagrams and
random envelopes from members and a stranger, the room still routes), clean under `-fsanitize=address,undefined`. Checked and
sound: the relay envelope and control parsers, the relay client, `net_recv_packet`, the HELLO, the asset OFFER/CHUNK/ACK and
the codecs' bounded decode, the content rounds and picks, the spectator FEED/GAPREQ/INFO/SNAPMETA paths, the leave reports.

Left (questions 1-2): a spectator (or a seat taker catching up) loads the snapshot a seated peer sends as a raw memory image;
only its length and the sender's own checksum are checked, so a malicious seated player could hand a spectator a state with
out-of-range counts (`World.nentities` and the many indexes in each game's sim). The fix is a validator over every count and
index in FsState and World (large: five games' state), or taking the snapshot's checksum from a second peer. And the relay
client accepts relay datagrams from any source address (the envelope has no source); checking that they come from the dialed
address is easy but would break a multi-homed host whose reply leaves from another address.

## 4. FFmpeg

Used by `engine/frontend/app/video.c` only (theme videos, CSS backgrounds, the TV channel, video music): libavformat,
libavcodec, libavutil, libswscale, libswresample. It opens clips through its own AVIO (`AVFMT_FLAG_CUSTOM_IO`, `io_open` denied,
`protocol_whitelist=none`, `enable_drefs=0`) with format and codec whitelists, a size, length and 4K cap. Nothing encodes in the
app; `--frames-out` and the video mask pipe to an external `ffmpeg` CLI (developer captures; the mask's `--video` is refused in
release).

| Platform | FFmpeg | Set | Size |
|---|---|---|---|
| Windows (`tools/windows/build.sh`) | 9.0.2 built by the script, shared, LGPL, dav1d static | decoders h264 hevc vp8 vp9 av1 libdav1d aac aac_latm mp3 mp3float opus vorbis flac pcm_*; demuxers mov matroska ogg mp3 wav; their parsers; D3D11VA/DXVA2 hwaccels; no protocols, network, encoders, muxers, filters, devices, autodetect | 11.5 MB of DLLs (unchanged); the stage now also fails on any protocol or `CONFIG_NETWORK` |
| macOS (dev builds) | Homebrew's 9.0.1: GPL-3.0, x264/x265/SvtAv1/lame/vpx, OpenSSL, every protocol | everything | 13 MB of dylibs plus their dependencies |
| macOS (`tools/macos/ffmpeg.sh`, new) | 9.0.2, the Windows set with VideoToolbox hwaccels, shared `@rpath` dylibs, LGPL and no-protocol checks | as Windows | 7.2 MB; `PKG_CONFIG_PATH=$SM_MAC_FFMPEG/lib/pkgconfig cmake ...` links it |
| Linux (`tools/linux/build.sh`) | none: `-DSM_VIDEO=OFF` | - | 0 (themes show their fallbacks) |

`app_video` and `app_tvchan` pass on the release app linked against the macOS minimal build: H.264/AAC (mp4), VP9/Opus (webm),
HEVC/AAC (mp4), AV1/Opus (mkv) decode with VideoToolbox; HLS and ffconcat lists and a truncated clip are refused. The VP8/Vorbis
and Ogg fixtures SKIP on this Mac (Homebrew's CLI lacks the encoder that makes them), with either library. That covers
`tools/themes/tv_import.py`'s output (HEVC + Opus in .mkv) and data/themes/README.md's list.

## 5. Changes (branch NET-FF-AUDIT)

- `hostrelay.c`: oversize datagrams dropped (the overflow above); tests.
- `app/prclient.c`: no pad router socket or tick lock without `SM_DEV_TOOLS`.
- `app/main.c`: `--direct` refused in release; `--join CODE` refused without `SM_RELAY`.
- `CMakeLists.txt`: padrouter, padlock_client and playtest only with `SM_DEV_TOOLS`.
- `netsock_udp.c`: a client of a relay on 127.x binds loopback.
- `netplay.c`, `spectate.c`: receivers bounded; SEAT lane checked.
- `tools/windows/build.sh`, its READMEs: smpeer/sessionpeer only in a developer package (-10.4 MB unzipped); FFmpeg
  protocol/network check.
- `tools/macos/ffmpeg.sh`: the minimal LGPL FFmpeg for the Mac.

No wire format change (an oversize datagram was never sent by a client): `NETPLAY_BUILD_ID` unchanged.

## 6. Questions for the player

1. The spectator snapshot validator (§3): worth the work before release, or accept "spectators trust the room's players"?
2. Relay datagrams from another source address than the one dialed: drop them (safer, may break an unusual multi-homed host)?
3. Linux ships without video. Build the same minimal FFmpeg there (it needs the laptop) or keep it off?
4. A macOS package: should it link `tools/macos/ffmpeg.sh`'s build (Homebrew's is GPL, so it can't be distributed with the app)?
5. The artificial network switches (`--latency`, `--jitter`, `--loss`, `--bandwidth`) and `--frames-out` still work in release
   builds (outgoing only / an external encoder). Refuse them too?
6. One of the HTTP-fetching developer scripts under `tools/` appears to carry a personal contact address (the audit's tooling
   refused to read those scripts for that reason; not opened here). Worth checking before the repo is public.
