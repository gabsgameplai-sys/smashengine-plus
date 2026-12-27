# Playing online

smashengine plays online with rollback: every player's computer runs the whole match, and only the
controller inputs travel between you. A room holds 2 to 4 players, plus spectators. There is no
server: one player **hosts** the room on their own computer and the others **join** it directly, peer
to peer.

Everyone needs their own copy of the games they play, imported into their own library. Only inputs
(and a spectator's catch-up snapshot) are sent between players, and a game that someone in the room
lacks is not offered.

All of it is on HOME's **PLAY LAN** page. A controller works everywhere (A types into a field with the
on-screen keyboard, B closes it); so do the keyboard and mouse.

## Hosting a room

1. **PLAY LAN → HOST A ROOM.**
2. Pick the **UDP PORT** (43434 unless you change it; if it is taken, the next free one is used), an
   optional **PASSWORD**, **MAX PLAYERS** and **MAX SPECTATORS**.
3. **START HOSTING.** Your computer is now the room. The first time, your firewall may ask whether
   smashengine may accept connections: see [The firewall prompt](#the-firewall-prompt).
4. The room screen lists **ADDRESSES TO SHARE**: every network your computer is on, each labelled by
   kind, with a **COPY** button. Send your friends the one that matches how they will reach you (see
   [Which address to share](#which-address-to-share)), and the password if you set one.
5. The room starts by itself when it is full, or when you press **START NOW** (two or more players in).
   Players who join a room that is already playing watch it and take a free seat at its next character
   select. You can **KICK** a player and **CLOSE ROOM**. Each player's round trip to you is shown as
   soon as they are in (and its jitter once the room plays).
6. Before the room starts, pick its **INPUT DELAY**: **AUTO** (the default) works it out from the
   players' round trips when the room starts (the frames that cover half the slowest link, 1 to 4), or
   a fixed number of frames, 1 to 8. Everyone plays the host's choice. More delay means fewer rollbacks
   and a little more input lag.

In a room of three or four players, everything between two joiners passes through the host's computer.
The room screen's **LINKS** list shows, for each pair of joiners, their round trip through the host and
what a direct link between them measured (or NO REPLY when their networks would not allow one).

From a command line: `smashengine --host-room [PORT] [--password PW] [--delay N|auto]`.

## Joining a room

1. **PLAY LAN → JOIN A ROOM.**
2. Type the address the host gave you into **HOST ADDRESS** (`ADDRESS`, or `ADDRESS:PORT` when the host
   doesn't use 43434) and the password if the room has one. Addresses you joined before are buttons
   under the field.
3. **JOIN.** If nothing answers within 5 seconds the page says so (the host's port is not reachable
   from your network). A wrong password, a full room or a kick are also said plainly.

From a command line: `smashengine --join - --relay ADDRESS[:PORT] [--password PW]` (`-` means "the room
at that address").

## When a connection drops

Rollback hides a short hiccup: your computer guesses the other players' inputs for up to 8 frames
(about 133 ms) and corrects itself when the real ones arrive. Past that everyone's game stops on the
same frame and waits. What you see then:

- **Under a second**: the match stands still for a moment and carries on.
- **From one second**: every computer shows **WAITING FOR P2**, with why and the seconds so far:
  **CONNECTION LOST: NOTHING ARRIVES** (nothing comes from P2), **STILL CONNECTED, ITS GAME IS BUSY**
  or **STILL CONNECTED, LOADING** (P2's game is alive but in a long frame), or **CONNECTED, BUT NOT
  HEARING THIS COMPUTER** (P2's packets arrive, yours don't reach them).
- **When the inputs come back**: a **3, 2, 1** countdown on every screen before anything moves.
- **After the room's drop time** (**DROP AFTER**, 15 seconds unless the host changed it under
  SETTINGS → NETWORK): the player is **dropped**. The host can drop them sooner by holding **Y** on the
  pause screen for a second.

A dropped player leaves the match as if they had lost their last stock; the match goes on with everyone
else, and the results mark them **DISCONNECTED**. On the character or stage select a dropped player
simply leaves the room. Their own game tells them so and returns to the menus; they can join the room
again to watch (and take a seat only if the room has a lane nobody has used). If the **host** drops out,
the room closes for everyone.

## Which address to share

The host's computer has to be reachable from each joiner. The room screen labels its addresses:

| Label | What it means | Who can use it |
|---|---|---|
| **LAN** | your home network (192.168.x.x, 10.x.x.x, ...) | players on the same home network |
| **HAMACHI**, **TAILSCALE**, **ZEROTIER**, **RADMIN**, **VPN** | a virtual network adapter | players on the same virtual network as you |
| **PUBLIC \*** | your address on the internet | anyone, but only once the port is forwarded on your router |

Most home connections do not accept incoming connections from the internet, so for friends elsewhere
you need either **a VPN service** that puts you all on one virtual network (the easiest; works behind
any router) or **a forwarded port** on the host's router.

### Using a VPN

Any virtual network that gives each computer an address the others can reach works; smashengine doesn't
depend on a particular one (Hamachi, Tailscale, ZeroTier and Radmin VPN are common choices; this project
is not affiliated with any of them).

1. Every player installs the same VPN service and signs in if it needs an account.
2. One player creates a network; the others join it (by invitation, network ID, or name and password,
   depending on the service). Some services make the owner approve each new member.
3. Check that everyone shows as connected in the VPN's own window.
4. The host starts a room. The room screen shows the VPN's address with its label; share that one.
5. Joiners type it into JOIN A ROOM.

If joining says "no reply", the VPN usually isn't connected on one side, or the host's firewall blocks
the VPN adapter (some systems treat a new adapter as a public network: allow smashengine there too).

### Forwarding a port

1. Find the host computer's LAN address (the room screen shows it as LAN).
2. Open the router's settings page and find **port forwarding** (sometimes "virtual server", "NAT" or
   "applications").
3. Add a rule: protocol **UDP**, external port **43434** (or the port you host on), internal port the
   same, internal address the host's LAN address.
4. Save. Give your friends the address the room screen labels PUBLIC (or look up your public address
   from any "what is my IP" page), with the port if you changed it.

To check it, ask a friend outside your network to join: nothing on your own network can tell whether
the port is reachable from outside. It doesn't work behind carrier-grade NAT (common on mobile and some
fibre and cable connections) or a second router ("double NAT"); if the router's own WAN address differs
from your public address, use a VPN instead. Reserving a fixed LAN address for the host in the router
keeps the rule working after a restart.

## The firewall prompt

The first time you host, your operating system may ask whether smashengine may accept incoming
connections:

- **Windows**: Windows Defender Firewall asks which networks to allow. Allow at least private networks;
  also tick public networks if your VPN adapter is classed as public.
- **macOS**: "Do you want the application smashengine to accept incoming network connections?": click
  Allow.

If you clicked Deny, joiners get "no reply". Allow smashengine in the firewall settings (Windows:
"Allow an app through Windows Firewall"; macOS: System Settings → Network → Firewall → Options) and host
again.

## Problem reports

When something goes wrong (a desync, a crash, a room that won't connect), HOME's **SAVE A REPORT** page
packs this computer's last logs, the last online matches' recordings and any desync dump into one zip.
The logs don't contain your folders or game files: they say `<HOME>`, `<ROM:MELEE>` and so on instead.
Nothing leaves your computer: the zip is saved in the app's reports folder, and **OPEN FOLDER** shows
it, so you can send it by hand. `smashengine --send-report` does the same from a command line.

## Where the networking code lives

- **`engine/session/`**: everything that touches a socket. `netsock_udp.c` (the one UDP socket seam),
  `relay_wire.c` (the 12-byte envelope), `relay_client.c` (hosting and joining a room), `hostrelay.c`
  (the room a host runs, on its own thread, listening only while hosting), `netaddr.c` (this computer's
  addresses for the room screen; it asks no server), `net.c` / `session.c` / `assets.c` (the rollback
  protocol, the handshake, the transfers). The "relay" in these names is the room a host's app runs;
  there is no relay server.
- **`engine/frontend/netplay.c`, `spectate.c`, `cxchg.c`**: the game's side of a room (the session,
  spectators, the content rounds); **`engine/frontend/app/shell_online.c`** and `main.c`: the PLAY LAN
  pages and `--host-room` / `--join`.
- Test peers (`smpeer`, `sessionpeer`) and the developer-only `--direct` are not part of the player's
  game. The video player (`engine/frontend/app/video.c`) uses FFmpeg built with no protocols: it reads
  files only.

At idle the app has no socket open. Hosting opens one UDP port on every network (43434 unless changed)
and closes it with the room; joining opens one outgoing UDP socket.
