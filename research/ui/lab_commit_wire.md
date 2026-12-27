# Lab mode: how a committed parameter travels

Status: approved 2026-11-09, built through the session, the frontend's session interface, replays and the spectator feed (below). Settles the "rides the input frame" item of `modes_and_transitions.md` ("Balance config and
lab mode").

## What the commit must do

A commit is one (key, owner, value) record from one stream at one tick T, applied by every peer at the start of tick T. It
behaves like an input: the sender applies it at its own tick T (after the same input delay as its pad), the other peers
predict "no commit", and when the record arrives for a tick they already simulated they roll back to T and resim. At most
one per stream per tick. Most ticks have none.

## Why not widen the frame, and why not a system frame

* **`PadFrame` stays 8 bytes.** It is the wire frame every packet, ring, replay and feed carries, one per stream per tick.
  Adding a commit field to it (12 more bytes, mostly empty) would multiply input bandwidth for a rare event and bump every
  format that stores a pad.
* **System frames (`PAD_SYS_*`, pad.h) do not fit.** They replace the tick's pad with neutral (the session ignores the pad
  while one is in flight) and leave about five payload bytes, so a commit would cost the player several neutral ticks of
  input. A slider is released with the hand on the mouse, but the next tick may be a real input.

## Proposal: an optional commit record that travels with its frame

`NetState` keeps, beside `ring[s][t]` and `used[s][t]`, a per-stream commit ring `cring[s][t % NET_RING]` and `cused`: a
`NetCommit { u32 valid, key, owner, value }`. The protocol does not read the three words; they are the sim's. A packet carries the commit records for the same ticks, under the same rule, as its frames:

```
... nframes x PadFrame, then (flags & NET_FLAG_COMMIT):
u8 ncommits, then ncommits x { u8 back, u32 key, u32 owner, u32 value }     // 13 B each, value = an f32's bits
                                 back = latest - tick, so the record names a tick inside the frames' window
```

* **Same reliability as the frames.** A packet already resends every frame from the destination's ack + 1 to the newest.
  Records for those ticks go with them, so a commit is delivered exactly when its tick's frame is, with no new ack. Once a
  tick is acked its record is too, and drops out.
* **Atomic with the frame.** The record for tick T and the pad for tick T arrive in the same packet, so whenever frame T is
  authoritative (`have_thru >= T`) its commit is too. No state where the frame is known and the commit is still in flight.
* **Prediction and rollback are the existing path.** The `used` ring records, per tick, what the sim consumed; it gains the
  commit consumed. A mismatch of either the pad or the commit sets `resim_from`. A predicted tick consumed "no commit";
  an authoritative record for it is a misprediction and rolls back like a wrong stick.
* **Cost.** No commit in the window: the flag is clear and the packet is byte-for-byte what it is today. One commit: 13
  bytes, for as long as its tick is unacked (a few packets).
* **Local stamping.** `net_local_input` stamps a pad for tick `T + delay`; a variant takes an optional commit and stamps it
  at the same tick, so the sender's commit and its next press keep their order.

## Applying it in the sim

The session's advance loop, before `world_step` of tick T, calls `net_commit_for(stream, T)` for every stream in index order
and `sm_param_commit` for each valid record (the registered key-space checker clamps and rejects, so every peer reaches the
same verdict from the key alone). Same-key commits in one tick therefore resolve by stream index, last writer wins. The
loop is the resim loop: a rollback restores `World.params` from the snapshot and replays the commits for the ticks it
resimulates, so a commit is never applied twice and never lost.

## Other formats that carry inputs

* **Packet** (`net.h`): `NET_FLAG_COMMIT`, and `NET_PROTO_VER` 1 to 2 (a peer without the flag would misparse a packet that
  has it). Done. The largest packet is 389 B, under the relay's 512 B cap. A record whose `back` is outside the frames'
  window, a flag with an empty list and a cut-off list are bad packets.
* **Replays** (`replay.c`): done. Format v2 adds a `commit_mask` byte to every record (10 bytes a tick when idle, from 9) and,
  per masked lane, a 12-byte commit after the pads; v1 files are still read. The session's new `confirmed_commits` hook
  fires just before `confirmed` for a tick that had commits, `replay_commits` stages them for the `replay_tick` that follows,
  and `replay_verify` applies them before each step. The real recorder (`netplay.c`) hangs on the hook.
* **Spectator feed and late-join snapshot** (`spectate.c`): done. The snapshot already holds `World.params`. A seated peer
  records each confirmed tick's commits beside its pads (`cconf`, staged by `spec_commits` and settled by `spec_confirmed`);
  a FEED carries them after its checksum when flag bit 0 of its third body byte is set: a count, then 14-byte records
  `{u8 tick index, u8 lane, u32 key, u32 owner, u32 value}`, with fewer ticks per packet when they would not fit 512 B
  (`SPEC_VER` 2). The watcher stores them beside the pads (`cstore`, valid with the pad tag), applies them before each
  step, and passes them to a new player's session when it catches up (`net_inject_commit`). The relay's log mode carries
  protocol packets, which already hold commits.
* **Desync checksum:** `sim_checksum` covers the World, so the table is already inside it.
* `NETPLAY_BUILD_ID` bumps with the World layout change regardless.

## Built

* `net.c`: `net_local_input_commit`, `net_input_commit_for`, the commit rings, the record encoding, and the misprediction
  check (a commit that arrives for a tick consumed without it, `st_commit_miss`, sets `resim_from`; a retire fill has none).
* `session.c`: `session_commit(key, owner, value)` queues one commit for the primary stream's next stamped tick; `simulate`
  hands each tick's commits to `SessionSimIface.apply_commits` in lane order before `step`, on every simulation of the
  tick, so a rollback replays them.
* The frontend: `fsession_apply_commits` runs them through `sm_param_commit` into `World.params`; netplay's interface and
  `fsession_iface` carry it.
* Tests: `session_commit` (two peers over loss, jitter and duplication: matching checksums and byte-identical states, late
  commits roll back, no flag when none queued, a sim that drops commits desyncs, malformed sections), `session_wire` (the
  record's golden bytes).

## Not done

* A leave report (`net_inject`) carries no commits. Other recorders (the playtest launcher, the headless peer and the ssb64
  netplay test) do not hang on the `confirmed_commits` hook; none of them can queue commits today.
* `frontend_spectate` (real `FSession`s over the router with loss and jitter) now has both players commit three edits, one
  before the spectator joins and two after; the spectator's checks against the feed's checksums, which cover the committed
  table, all pass, and removing the watcher's apply step makes it fail (a desync at the first commit).
* No UI queues a commit yet (`netplay_commit` is the call it will use).

## Open

* The key is a u32 (a key space in the top byte, 24 bits of index); Brawl's move-level ids need more, so widening it to 64
  bits is a protocol version bump when those hooks come (pre-release, so free).
* Whether a rejected commit (the checker refuses it) should be reported to the sender's panel. It is silent on the wire; the
  panel can read the table back from the World next tick.
