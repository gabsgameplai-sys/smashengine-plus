// netplay.h — the frontend's netplay driver (FRONTEND §3.1, §3.8 M3): a whole FSession (menus
// plus Sim) behind engine/session's rollback Session, in a room a player's app hosts (hostrelay.h; the relay_client
// protocol, which is slosh's relay's) or over direct UDP between two peers.
//
// Headless (no SDL): the SDL app and the smpeer tool drive the same code, so the e2e test runs
// what ships. One call per 60 Hz tick (netplay_frame) does everything for the current phase:
//
//   LOBBY      relay: CREATE (host, slot 0) or JOIN(code) until the relay's START (seed, lanes,
//              occupied streams); direct: the socket (the host learns its peer from the first
//              datagram).
//   HANDSHAKE  HELLO per peer: build id (engine/session/assets.h).
//   CONTENT    the content negotiation's round 0 (below): every peer's games and fighters,
//              intersected, so peers with different libraries play what they all have.
//   PLAYING    the rollback session over the FSession. Each match's assets are handled outside
//              the tick, during the session's LOADING window (fsession.h):
//              every peer builds them from its own game data, and once the descriptor's tick
//              is confirmed the peers exchange their MatchAssets hash (a HELLO keyed by
//              that tick); a mismatch stops the match with the peer named. No peer streams game
//              data to another: a game someone lacks is simply not offered (the content rounds).
//              The all-ready barrier (FRONTEND §3.10) waits for them: while this peer's view shows a
//              barrier open, its stream sends a ready frame once the phase's tick is confirmed and
//              (LOADING) the assets are present and agreed and the caller's side is ready
//              (netplay_set_ready: the app's models), a neutral frame before that. The session
//              itself is never held for them.
//   GAPS       a peer whose input stops (its network died, or its app is stuck in a long frame) stalls everyone once
//              the rollback window is spent; after NETPLAY_GAP_MS every machine shows who it waits for and why
//              (netplay_gap: no packets at all, or the peer's "still here" datagrams say it is busy or loading). When
//              its input comes back the room counts down NETPLAY_RESUME_MS before anything advances (each machine
//              that waited, and the one that was away, says so to the others, so they resume together). A peer
//              that does not come back within the room's drop timeout (NetplayConfig.drop_s, stream 0's counts) is
//              dropped; the host may drop it sooner (netplay_drop).
//   LEAVING    a peer that leaves says BYE (netplay_leave), goes silent, or is dropped (above); the
//              others agree on the tick its stream is retired at (the "SMLV" REPORTs, FRONTEND §3.10)
//              and the session removes its player there. The host (stream 0) leaving closes the room:
//              NP_CLOSED, with the reason in `status`. A peer that finds itself retired by the others (their
//              REPORTs name it) closes too: it was dropped.
//   WATCHING   a JOIN on a room already playing (FRONTEND §3.11): no stream. NP_CATCHUP while it gets a
//              seated peer's snapshot (or, on a relay that can't route to it, replays the relay's log from
//              tick 0), then NP_PLAYING with `watching` set: it steps confirmed ticks only (spectate.c),
//              never rolls back, and its input never reaches the sim. netplay_request_seat asks the host for
//              a lane; it is seated at the next character select and becomes a player there.
//   SPECTATORS every seated peer (spectate.c): answers HELLO with INFO, feeds each spectator its confirmed
//              ticks' inputs (FEED, every 4 ticks), answers gaps (GAPREQ) and snapshot requests (SNAPREQ);
//              the host grants seats (SEATREQ, a seat frame on its stream); every peer admits a seated lane's
//              stream FSESSION_SEAT_TICKS after the confirmed tick its seat took effect.
//
// Content negotiation (normal mode; FRONTEND §3.8 "Game library"). A round is three all-to-all exchanges
// (cxchg.h): (A) each peer's summary of its content parts (session_content_summary: the games it has,
// their fighters and stages); the filter every summary allows
// is assembled from each peer's own parts (session_content_assemble), so fighters or games not everyone
// has are hidden; (B) per game, the MatchAssets hash of a reference match (its first runnable fighter on
// its default stage): a game whose copies differ between peers is left out, with a note, instead of
// refusing the connection; (C) the agreed content table's hash, which must match everywhere. The UI themes
// (research/ui/party_flow.md) ride the same rounds: (A) also carries each peer's themes (by definition hash)
// with a bit per file it has, and the host's first theme; the room offers the themes every peer has, each
// with the files every peer has; (B) also carries, per such theme, a hash of those files' content hashes: a
// theme whose files differ somewhere is left out, with a note. The agreed themes are in the content table
// (C), so spectators get the same set with the room's table. The host's stage picks (picks.h) ride beside
// stage A in NP_PICKS_CHUNKS exchanges of their own: every peer applies stream 0's to the content it assembles,
// so the stage list in the agreed table is the host's (a client's own picks file is not used). The round runs once, before the
// session: the games a room offers are fixed when it is created or joined (a game imported later is used by leaving
// and creating or joining the room again).
//
// Artificial network conditions (latency, jitter, loss, an uplink's bandwidth) apply to every outgoing
// datagram, so a loopback run exercises rollbacks and the session sees a real link's limits.
#pragma once
#include "assets.h"
#include "cxchg.h"
#include "fsession.h"
#include "netsock.h"
#include "hostrelay.h"
#include "relay_client.h"
#include "replay.h"

// The content rounds' exchanges: A, B, C, then the host's stage picks (picks.h: picks_encode's bytes, split in
// chunks of up to CX_MAX_PAYLOAD - 1 bytes; the other peers send empty ones), exchanged beside A.
#define NP_PICKS_CHUNKS 24   // (the games' picked tracks with their copies: ~8 KB for the player's 194 picks)
#define NP_CX_PACK (3 + NP_PICKS_CHUNKS)   // the exchange in which every player says it holds the room's pack
#define NP_CX_STAGES (4 + NP_PICKS_CHUNKS)

// Changelog note: the entries below that name mod packs, Smash Crusade (SSBC) or developer-mode streams describe features
// removed on the release branch (still on master); the build ids stay as they were.
// "SMFNET" v7 (compressed developer-mode streams: asset transfer v2, codecs in the HELLO): bump with
// the wire, the sim's inputs or the snapshot layout (0x09: the core's projectile interface; 0x0A: Brawl's
// articles, Smash 4's MSC state, weapons and electric stop in Sm4shExt and its character stream's MSC
// bytecode; 0x0B: all of them merged, with SSB64's and Ultimate's weapons; 0x0C: developer-mode
// resource requests, assetreq.h's "SERQ" packets; 0x0D: players with several bodies: World.players,
// MatchRules.body_kos, MatchSlot.flags, 32 entity slots, the content table's flags, MatchKey's eight kinds).
// 0x0E: the tiebreak match rule in MenuState, MatchDesc and World.rules. 0x0F: mixed-game matches
// (M7a: the select screen starts Melee + Brawl on a Melee stage; the cross-game rules in MenuState.xg,
// MatchDesc.xg and World.rules.xg_*; World.xhits).
// 0x10: every game's audio: Brawl's and SSB64's sound state in their fighter blocks, sound scripts
// in Smash 4's and Ultimate's MatchAssets.
// 0x11: approximate specials in every game (new sim behaviour, BrawlExt/Sm4shExt state, SSB64's second
// weapon in its character stream, Smash 4's simple weapons in the asset streams).
// 0x12: M7b mixed matches of all five games (the select screen's mixed strip, the SSB64 / Smash 4 /
// Ultimate boundary halves and their ext state, stage views per game, cross-game jostle and ledge
// trumps, xgame.size, Hitbox.sound).
// 0x13: players with several bodies in Brawl, Smash 4 and Ultimate (companion state in Sm4shExt/UltExt).
// 0x14: taunts in every game (new statuses, the D-pad's side bits, SSB64's D-pad-up taunt), cosmetic sound
// state (Brawl's article sfx thread in BrawlExt, Smash 4's sound-thread condition) and their events.
// 0x15: M7c grabs and projectiles across games (World.xholds, the games' grab and article halves of the
// boundary, xgame.grab_priority acting on the select screen).
// 0x16: SSBC's common rules (SsbcWorld's match flow and ledges, the shield, grab, hurt and homing boxes,
// SsbcFighter/SsbcBox fields, 96 dynamic variables).
// 0x17: the shell's session flow (FRONTEND §3.10): the stage select phase (SESSION_STAGE, FsState.stagesel),
// the all-ready barrier (FsState.room, ready frames), players leaving (gone frames, net_retire, the "SMLV"
// leave REPORT/BYE packets, MatchStats.gone).
// 0x18: the game library (FRONTEND §3.8 "Game library"): content negotiation (cxchg.h "SMCX" rounds: summaries,
// reference hashes, the agreed table) instead of a content id in the HELLO; (in-session content
// changes, added with it, were removed again in 0x76).
// 0x19: spectators and late joiners (FRONTEND §3.11): RoomState.seat and the seat frame (PAD_SYS_SEAT), the
// "SMSP" spectator packets (snapshot, confirmed-input feed, seats), the relay log's FEED records, asset
// transfers by address (spectators 8..15), a seated stream's first stamp at its delay (session_frame).
// 0x1A: (reserved for the CSS port's branch; it landed as 0x1C.)
// 0x1B: the party flow (research/ui/party_flow.md): FsState.party (the room's UI theme, the stage select's one
// picker, the stage-track / victory-song / next-theme popups), the themes in the content table (v8) and in the
// content rounds' summaries and reference hashes, developer-mode theme files ("th/..." presentation requests).
// 0x1C: the character select from the cssmock mockup (FRONTEND §3.13): the synced hex lattice, roster order and
// placement (SessionContent.css), hovering through the lenses, MenuState.hover (its padding byte), the rules bar.
// 0x1D: the CSS lens is a weaker fisheye (magnification 1.6) and cells bend under it; a cell's hover size is
//       its warped area's (csslattice.h).
// 0x1E: (reserved for the video branch.)
// 0x1F: mod packs (FRONTEND §3.15): MenuState.pick is an s16 (512 cells), costumes per fighter from the content
//       (SessionFighter.ncostumes, up to 64), the content table v9 (packs, new fighters, costumes), the packs'
//       hashes in the content rounds' stage B.
// 0x20: the character select's slices layout (FRONTEND §3.13): a cell per fighter per game in a slice per game
//       (SessionCell.game, the lattice's bands), the layout a content flag (SESSION_CONTENT_CSS_MERGED: the host's
//       in the round's summary), hovering a slices cell picks its game, 1024 cells.
// 0x21, 0x22: (reserved for the parallel stage branches.)
// 0x23: Brawl's moving stage collision (Smashville's platform: the stage's motions in the Brawl asset stream,
//       World.stage driven by brawl_ground_step) and the ground movement energy (new sim behaviour); WarioWare;
//       SSBC's Tetris (the stage's background instances, with depth and alpha, in the SSBC asset stream).
// 0x24: the stage picks (data/picks.toml, picks.h; FRONTEND §3.16): the host's picks in the content rounds (the
//       NP_PICKS_CHUNKS exchanges beside stage A), the content table v10 (each stage's own tracks), the stage-track
//       popup's PARTY_TRACK_GAME options per own track; Smash 4's Omega stages (Flat Zone X, Boxing Ring,
//       Miiverse) and Ultimate's Battlefield in the stage lists.
// 0x25: playable mod fighters (FRONTEND §3.15 "Playing mod fighters"): the content table v11 (a new fighter's index
//       in its pack), MatchKey.mods and packs (the "SMAB" v3 stream header, the spectators' asset requests), the
//       packs' play hashes in the content rounds' stage B, the pack hash covering its layer's files.
// 0x26: picked stages B: Meta Crystal (SSB64), Kongo Jungle and Poke Floats (Melee): StageState holds 128 objects
//       and 4096 game bytes (MeleeGrState keeps each object's last transform, Kongo Jungle's bridge and floats,
//       Poke Floats' hidden joints), the Melee stage contact callback (melee_ground_contact).
// 0x27: 0x25 and 0x26 together (merged).
// 0x28: the character select places each franchise as one blob (csslattice.c: seeds from the order file's map,
//       Mario top-left, mod fighters in their franchise) and the order file's y is rescored (overlap with
//       Nintendo's audience): every cell's place changes.
// 0x2A: Smash 4 / Ultimate: the statuses' ground correction (rolls, guard, attacks, grabs stop at a floor's end, held
//       0.11 in; an airborne ground status falls), the push only between bodies that overlap in height (UltExt /
//       Sm4shExt.jtop; other games' bodies from a shared floor), Ultimate's directional air dodge (escape_air_slide:
//       UltExt.landing_frame / landing_slide, once per airtime), REVERSE_LR / Reverse_Direction in game scripts,
//       Ultimate's KineticModule::change_kinetic script op, CliffJump2's air group.
// 0x29: Brawl's tilts (requirements 0x34 / 0x35) and catch boxes on bones (Falco's, Yoshi's, Samus's ...) change
//       vanilla Brawl matches; Brawl's mod fighters play (GameModule.mod_fighter_add, brawl_modfighter.h): their
//       character stream carries name and module.
// 0x2B: 0x29 and 0x2A together (merged).
// 0x2C: Smash Crusade in mixed matches (research/crossgame.md §13): the character select lets SSBC fighters mix
//       (the strip then offers the stages without moving parts, SSBC's three among them), SSBC's asset stream carries
//       another game's stage as collision instances and its own stage's traced segments, and SSBC fighters meet the
//       other games' through the boundary (kSsbcXgRules; SSBC's GameModule now has hit rules and a blast-top rule).
// 0x2D: Melee's, SSB64's and Ultimate's mod fighters play (GameModule.mod_fighter_add: melee_modfighter.h,
//       ssb64_modfighter.h, ult_match.c's host baseline): Melee's and SSB64's character streams carry name and camera
//       box (Melee) or name and motions (SSB64); the sweep's script changed (Melee's and SSB64's ledge, the N64 and
//       Ultimate pads); vanilla matches are unchanged.
// 0x2E: Smash Crusade's grabs and throws across games (XC3, research/crossgame.md §14): SSBC grabbers hold another
//       game's fighters through a stand-in instance (SSBC_K_PROXY) and throw them as XHits, another game's grabbers
//       hold SSBC fighters; SSBC's projectiles hit other games' fighters; a GameCube pad's stick reaches SSBC's full
//       tilt (its dash).
// 0x2F: 0x2D and 0x2E together (merged).
// 0x30: Ultimate's mod fighters play their own data (ult_remap.h): the host's bones on their skeletons (bone aliases
//       in the character stream, hit and catch boxes and hurtboxes through them), the host's scripts for motions
//       whose plugin scripts the ACMD lacks, skeletons past 200 bones cut for the sim, the pack's param files and
//       ARCropolis patches (a pack's extra layer, in its hash); the sweep's Ultimate ledge and KO steps changed.
//       Vanilla matches are unchanged.
// 0x31: dropping through soft platforms in Brawl and Ultimate (new sim behaviour): Brawl's Squat exec arms the
//       drop, Pass's script ignores the platform line (08 07) and adds its fall speed (0E 01), BrawlExt.correct
//       (08 00 / the status data's ground correct kind), requirement 0x06 (Guard's shield drop); Ultimate's Pass
//       (0x74) out of Squat / SquatWait, the passed floor's ignore line.
// 0x32: the victory song and the next theme are drawn at random with no popup unless the content sets
//       SESSION_CONTENT_PARTY_CHOOSE (synced menu behaviour).
// 0x33: (reserved for a parallel branch.)
// 0x34: song metadata (FRONTEND §3.12 "Song metadata"): the content table v12 (each theme's song titles, artists
//       and art files, its songs offered on unfeatured stages; each stage track's title, artist and art flag), the
//       host's picks bytes v2 (the tracks' metadata), the stage-track popup's options (a theme's stage songs) and
//       layout (artist lines, the album-art square).
// 0x35: the select screen's costumes (FRONTEND §3.13 "Costumes", §3.18 "The theme costume"): players start on the
//       default costume and hovering another fighter (or game) puts them back on it (MenuState.costume
//       CSS_COSTUME_DEFAULT, X cycling it first); the room theme's costume (MenuState.theme_costume from its padding,
//       copied from the party's theme every tick; MSLOT_THEME on costume 0 in MatchDesc); each theme's costume flag
//       (SessionTheme.costume).
// 0x36: 0x34 and 0x35 together (the content table v13: v12's song metadata, then the themes' costume flags).
// 0x37: the roster rules (data/css/roster.toml, fsession.h SessionRosterRules): packs' new fighters hidden by name and
//       duplicates across packs kept from one pack by priority, so a content with packs assembles a different roster.
// 0x38: B on the stage-track popup (its chooser's) closes it and goes back to the stage select (party_back); the
//       popup's rows span the panel, each with its own small cover (party_art_rect takes the option).
// 0x39: the match start (sm_start.h): every fighter's entrance and the stage game's countdown before the fighters take
//       input (World.game_status / go_tick, GameModule.entry / match_hold, SESSION_CONTENT_NO_COUNTDOWN), the
//       narrator's calls as SM_EV_NARRATE events; Smash Crusade's entrances and countdown in mixed matches too.
// 0x3A: the character select's Random button (FRONTEND §3.13 "Random"): its hexagon takes roster slots at the bottom
//       right (every cell's place can change; the players' row moves left of it when it must), A on it locks in a
//       fighter drawn from the session's seed and tick (css_step's seed), MenuState.rnd_hover / rnd_pick (from its
//       padding).
// 0x3B: runtime collision pieces (sm_piece.h, research/crossgame.md §15): World.pieces, StageState.obj grown by the
//       pieces' objects, every stage's piece slots; Steve's neutral special (mining, Create Block) and his materials
//       in UltExt; carry on moving floors for SSB64, Smash 4 and Ultimate fighters, and Melee's on pieces.
// 0x3C: SSB64's effects as cosmetic events (ssb64_effect.h): its translated motion scripts gain the effect, colour
//       animation, flag and sword-trail ops (SSB64_SOP_EFFECT / _COLANIM / _FLAG / _AFTERIMAGE), so ScriptThread.pc values in
//       snapshots move.
// 0x3D: the next theme (drawn, or chosen in the results' popup) waits in PartyState.next_theme (PartyState grows to 32
//       bytes) and becomes the room's theme when the results are left, not when it is drawn: the victory clip and the
//       results screen stay on the match's theme.
// 0x3E: the character select's Y in the slices layout cycles the player's costume back (css_step; was unused there).
// 0x3F: Ultimate's Mii fighters load (their default outfit's model and skeleton: ult_mii_outfit) and are offered: the
//       content table's Ultimate cells and the fighters' skeletons (hurtboxes) change.
// 0x40: Fox's blaster and reflector run the shared fighter code (engine/games/shared, research/crossgame.md §16) in
//       Smash 4 (byte-identical to the bytecode) and Ultimate, where they gain what the lua does and the port didn't:
//       the reflector's turn, the landing rule's order, the air cancel groups, the buffer clear into the end, the
//       attack clear. No layout changes.
// 0x41: every stage hosts mixed matches (research/crossgame.md §17): a floor that's gone holds nobody, every game's
//       fighters ride another game's moving floors by its rule (env_floor_carry; Smash 4 and Ultimate through a stop
//       too), its remap and links through scaled views, its scripts hear every game's landings, Smash 4's and
//       Ultimate's revivals start inside a foreign stage; the select screen's mixed strip lists every stage. No
//       layout changes.
// 0x42: more mod fighters playable (FRONTEND §3.15 "More of them playable"): the sweep's version 3 (Ultimate's 4)
//       offers 28 more of the 208 shown (which fighters a pack offers is in the content table and the play hash);
//       Brawl's grabbers that leave a hold without a throw let their victim go (brawl_grab.c). No layout changes.
// 0x43: the stage's track popup off (party_open_track draws the track: SALT_TRACK); the three Mii fighters not playable
//       (data/fighters.toml), so off the Smash 4 and Ultimate rosters.
// 0x44: CPU players (FRONTEND §3.13 "CPU players", cpu.h): MenuState grows to 88 bytes (cpu, cpu_level, carry), FsState
//       gains the CPUs' brains (CpuBrain cpu[4]), MatchSlot.flags carries MSLOT_CPU and the level; a CPU slot's input
//       is its CPU's, computed inside the tick.
// 0x45: the stage's track popup back on by default (--no-track-popup draws the track instead). No layout changes.
// 0x46: developer-mode streams of mod fighters and baked portraits (FRONTEND §3.8 M3 "mod fighters and baked
//       portraits"): new resource names (sm_remote.h "bs", "bc/", "c/", "t/", "b/ssb64/@<pack>/"), the host's pictures,
//       portrait parameters, import-cache entries and SSB64's and Melee's pack tables. Presentation only: no synced
//       state or layout changes.
// 0x47: developer-mode streams' read lists and recovery (FRONTEND §3.8 M3 "read lists and recovery"): the host info
//       ("i") lists six games (SSBC's select-screen art, "c/ssbc/..."); read lists ("r/<game>/..."); a client gives up
//       a stalled transfer (AQ_NONE_STALLED) and asks again; the host streams the match the stage select rests on
//       ahead of LOADING. Presentation and asset transport only: no synced state or layout changes.
// 0x48: MatchAssets from the source files (FRONTEND §3.8 M3 "MatchAssets from the source files", srcbuild.h): asset
//       transfer v3 (an OFFER carries a hint, the match-assets blob's header with its MatchKey; a receiver may HOLD
//       a transfer while it builds the blob itself from the host's files, then supplies it or releases the hold);
//       match read lists ("r/<game>/m/..."), Ultimate's ACMD and lua_const.rs as "lab/ultimate/..." names. Asset
//       transport only: the assets' bytes, the handshake's ids and synced state are unchanged.
// 0x49: Steve's specials (ult_ft_pickel.c, ult_pickel_obj.c): UltExt's Steve block (tools, crafting, the overlay,
//       cart / anvil handles, the catch's clatter) and UltArticle's pkw/pkf work change layout; the piece flag
//       SM_PIECEF_NOTOP; new Ultimate weapon kinds (minecart, anvil, the TNT's blast) and pieces (TNT, plate, table).
// 0x4A: Steve's second pass (research/fighters/steve.md): UltExt grows MotionModule's partial motion (part_*), PostureModule
//       rot, and Steve's swing / walk-back / glide / fishing-line / lava work; the jab, tilts, neutral and up airs as swings
//       over the movement statuses; new Ultimate weapon kinds (the down tilt's fire, the down smash's lava).
// 0x4B: split matches (sm_split.h, research/crossgame.md §18): World grows SplitState (the line, the swaps, the other
//       side's stage state), MatchDesc the split's fields (24 + 8 per slot), MatchKey side B's stage, the assets
//       blob's header (v4) and MatchAssets' bytes side B's stage (only in a split; other matches hash as before).
// 0x4C: split matches swap in hitstun, tumble, landing lag and jump squat and carry a respawn's timers (the twin's
//       own state with the frames left; research/crossgame.md §18.11): a split's sim differs from 0x4B's.
// 0x4D: hybrid fighters (research/crossgame.md §19): World.hybrid, MatchDesc.hybrid and FsState.hybrid (the
//       definitions), Melee's motion change asks the hybrid first: the World's and the session's bytes differ.
// 0x4E: to-the-beat matches (research/crossgame.md §20): World.beat, MatchDesc.beat / rot and FsState.beat / rot (the
//       settings and the rotations); a split's swap carries SSB64's and Melee's KO credit (SplitWake.source).
// 0x4F: the video-mask stage (research/crossgame.md §21): World.vmask, MatchDesc.vmask and FsState.vmask (the mask's
//       hash and the hysteresis), BeatRule.mode SM_BEAT_VIDEO.
// 0x50: game variants (Brawl's Project+, research/brawl/pplus): MatchKey.variants (the key on the wire grew),
//       FsState.variant and MSLOT_VARIANT, CharData.variant; a P+ fighter's sim differs from a Brawl one's.
// 0x51: Brawl specials (docs/porting/brawl.md): BrawlExt's turn module and attack power multiplier, BrawlArtExt.pow_mul,
//       Fox's reflector turn and replayed blaster: a Brawl fighter's sim differs from 0x50's.
// 0x52: Brawl jostle (brawl_jostle.c): BrawlExt's jostle and 365 halving fields, the IC block's jostle words, the hit's
//       lr kind (Hitbox.part) and the repeated damage motion's draw; article models and motions (Pikachu's Thunder
//       Jolt and Thunder), trips (MatchRules.no_trips, in its padding), the transition check on hitlag frames, Fox's throw lasers and
//       CapturePulled's Lw motion: a Brawl
//       fighter's sim differs from 0x51's.
// 0x53: Brawl aerial landings: Landing_Attack_Air's uniq process, the motion energy cleared leaving AttackAir,
//       BrawlExt.rot_lr (Posture's rotYLr): a Brawl fighter's sim differs from 0x52's.
// 0x54: Melee fixes from the verify sessions: the rapid jab (MeleeHit.rapid_count), throws across kinds (MeleeAction.clip_parts
//       in the MatchAssets stream, MeleeAnimPlayer.parts), Peach's forward smash and Toad's spores (MeleeChar.articles[8]):
//       a Melee fighter's sim and assets differ from 0x53's.
// 0x55: Brawl multi-jumps, Throw_Kirby and the top KO, the cape's slash: BrawlExt (kinetic_asked, turn_tab, shape_pos,
//       mo_lr, hidden, local terms' 02 05 requirement), BrawlChar's multi-jump block, Brawl's ko / ko_top_own: a Brawl
//       fighter's sim differs from 0x53's.
// 0x56: Melee Peach's Toad is an item entity attached to her part 109 (MeleeItemDef.draw_anim, MIT_HIDDEN in MeleeItem.flags,
//       its animation frames and the hitlag hold): an entity and an item serial where Toad was only a cosmetic serial, so a
//       Melee Peach's sim differs from 0x55's.
// 0x57: Captain Falcon / Ganondorf's effect flag (MeleeHit.throw_flags bit 8, x2219_b0: the punch's and the kick's own
//       flame is out): their state differs from 0x56's by that bit; the effects themselves are presentation.
// 0x58: SSB64 Mario, Luigi, Donkey Kong and Samus specials hand-ported (ssb64_ft_mario.c, ssb64_ft_donkey.c,
//       ssb64_ft_samus.c): their statuses, the fireball's and the bomb's weapons (SSB64Weapon.phase, in the padding: the
//       bomb's explosion swaps its procs), Luigi's translate_scales on his shared animations (the hitboxes on joints
//       11 and 12 and the TransN velocity): an SSB64 Mario, Luigi, DK or Samus sim differs from 0x57's.
// 0x59: Melee Mario, Dr. Mario and Luigi's specials are their own code (melee_ft_mario.c): the fireball / Megavitamin /
//       Luigi's fireball are item entities collided on the core resolver (MeleeItem.coll_cur, spin, spin_speed; a spawned
//       item's ECB starts empty), Luigi's Green Missile keeps its charge and misfire roll in the motion vars, and a
//       motion change with Ft_MF_UpdateCmd no longer lets the script set cmd_vars (melee_game.c): a Melee fighter's
//       sim differs from 0x58's.
// 0x5A: Brawl Mario and Luigi's specials (BrawlExt.cape_hide, the articles' connected / aim_on / accel / touch_n / scale /
//       hip / kb_add, 6 article slots, the Luigi / Mario uniq state): their state differs from 0x59's.
// 0x5B: SSB64 Donkey Kong's cargo hold (the Shouldered victim, ThrowFWait .. ThrowAirFF, ThrowFDamage; a hit on him while
//       carrying): his and a shouldered fighter's behaviour differs from 0x5A's.
// 0x5C: Melee item catching (melee_helditem.c: a thrown turnip is caught by A on the ground or Z in the air):
//       MeleeExt.catch_window / air_item_used, MeleeChar.pickup, the turnip's spin (MeleeItem.spin) in its phys:
//       a Melee fighter's sim differs from 0x5B's.
// 0x5D: SSB64 Captain Falcon's and Jigglypuff's specials (Falcon Punch / Kick, Pound / Sing / Rest), FuraSleep, a stop
//       at an edge zeroing the depth: those fighters' and sleepers' behaviour differs from 0x5C's.
// 0x5E: SSB64 Ness's and Yoshi's specials hand-ported (PK Fire's pillar, PK Thunder and Jibaku, Egg Lay, Egg Throw,
//       Yoshi Bomb; new weapon kinds, passive vars, is_invisible): their behaviour differs from 0x5D's.
// 0x5F: Melee Bowser's specials and Samus's Screw Attack (Bowser's fuel, MeleeItem.ignore_id, MeleeSpecials.per_frame,
//       grab-timeout floor snap, thrown air collision): Melee fighters' behaviour differs from 0x5E's.
// 0x60: Melee Donkey Kong's Headbutt / Spinning Kong / Hand Slap and cargo hold, the buried status (MeleeHit.no_react), a
//       Ground hit on a grounded fighter, Melee air landings at the standing height: Melee's sim differs from 0x5F's.
// 0x61: Brawl tether grabs
// 0x62: Melee Zelda's and Sheik's specials hand-ported (Din's Fire, Nayru's Love, Farore's Wind, the Chain, Vanish): new item kinds and
//       vars, MeleeItem.vars_ext, MeleeHit.hb_world, MeleeExt.invisible, a KO callback; behaviour differs from 0x61's.
// 0x63: Brawl Thunder Jolt's run follows every kind of line (walls, undersides) round corners
// 0x64: Melee Ness's PK Flash, PK Fire and PK Thunder hand-ported (their articles, MeleeItem.vars2 / jscale, the fighter's
//       Ness vars): Ness's behaviour differs from 0x63's.
// 0x65: Brawl fighters run their subactions' effect threads for the graphic-effect events (BrawlSub, BrawlExt; cosmetic,
//       the match assets' format grew a field)
// 0x66: Brawl Snake ported (grenade, missile, Cypher, C4, mine, mortar, RPG-7): BrawlArtExt, BrawlExt and BrawlWorld grew (partial
//       animation, article links, item serial), more articles per fighter; Snake's behaviour differs from 0x65's.
// 0x67: Melee's exploded Samus missile / bomb set MIT_HIDDEN (item flags), items play their throw / drop sounds
// 0x68: SSB64 Kirby's Inhale, copies, Final Cutter and Stone hand-ported (SSB64Char.kirby_attr, SSB64PassiveVars.kirby),
//       Kirby/Jigglypuff multi-jumps and rapid jabs: their behaviour differs from 0x67's.
// 0x69: Brawl Ike ported (BrawlExt grew: atk_add_status, armor), a new article class; Ike's behaviour differs from 0x68's.
// 0x6A: Brawl Zero Suit Samus ported (Paralyzer, Plasma Whip and Wire, Flip Jump, her whip grab, the Paralyze element): BrawlArtExt and
//       BrawlExt grew (an article's own hitlag, a hitlag hidden from the trace), up to 16 subactions per article, the article id
//       count; her behaviour differs from 0x69's.
// 0x6B: Melee Ice Climbers ported (Ice Shot, Squall Hammer, Belay, Blizzard: the Ice Climbers' vars in sm.inst, the hitlag link, items
//       on the ground move, a sub fighter's z push); behaviour differs from 0x6A's.
// 0x6C: Brawl Ness and Lucas ported (PK Flash / Freeze, PK Fire, PK Thunder, PSI Magnet, the yo-yo, Rope Snake; BrawlUniq common-status
//       hooks, frame-0 events before the loops): their behaviour differs from 0x6B's.
// 0x6D: Melee Yoshi ported (Egg Throw, Yoshi Bomb, Egg Roll, Egg Lay, the double jump's armor): MeleeHit grew (armor1, dmg_scale,
//       take_dmg_2_cb, a hurtbox with offsets), MeleeInput.sticky_lx; Yoshi's behaviour differs from 0x6C's.
// 0x6E: SSB64 Link ported (ssb64_ft_link.c): the Boomerang, Spin Attack and Bomb (SSB64Weapon grew the item fields and a 96-byte
//       vars block, SSB64Ext.item, SSB64PassiveVars.link, the item throw / pick-up gates and LightGet / LightThrow statuses):
//       an SSB64 sim differs from 0x6D's.
// 0x6F: Melee Mewtwo's and Mr. Game & Watch's specials hand-ported (Shadow Ball and its item, Confusion's catch, Disable and the
//       DamageBind stun, the flat model, Chef / Judgement / Fire Rescue / Oil Panic and their items; MeleeItem.bone2, MeleeHit.reflect_keep):
//       Mewtwo's and G&W's behaviour differs from 0x6E's.
// 0x70: Brawl Captain Falcon / Ganondorf specials hand-ported (BrawlExt grew: cling, move scale, ledge allow; game_ext 4096 bytes).
// 0x71: Melee Kirby's specials hand-ported (Inhale/Swallow/Spit and the copy abilities, Final Cutter, Stone, Hammer): KbVars, the
//       Kirby hat's articles (MELEE_ARTICLES 32), MeleeHit.hp_armor / x2225_b1 and new callback ids; Kirby's behaviour differs from 0x70's.
// 0x72: Melee Link and Young Link ported (bow, boomerang, Spin Attack, bomb, Hookshot and Z-air): MeleeItem grew (root_pos, frame_rate,
//       desc_override), MeleeSpecials hooks, the hookshot's chain in vars_ext, Link's vars; their behaviour differs from 0x71's.
// 0x73: Melee Peach's parasol animation (PeVars.parasol_rate / parasol_t0) and Samus's Grapple Beam (the item's links in
//       MeleeItem.vars_ext, now 2300 bytes; SamusVars.x223C / used_tether; MeleeHit.hb_tip; the air catch's states): a
//       Melee Peach's and Samus's state differs from 0x71's.
// 0x74: release branch: mod packs and Smash Crusade removed (SmGame / ManifestGame lose SSBC, the content table is v14 without
//       packs, mod fighters or costume packs, the assets blob header is v5, MatchKey has no mods / packs, CharData no mod
//       kinds, the devlist and stage-B rounds carry no pack hashes), so a release build's wire and state differ from 0x73's.
// 0x75: release branch: developer mode removed (no host-streamed content table or match assets, no presentation
//       streams; the room INFO's developer byte is reserved zero, the spectator packets lose the table / asset requests).
// 0x76: release branch: no content change inside a room (the content round runs once, before play: its summary's
//       switch tick word is reserved zero, the spectator FEED's epoch word is reserved zero, CONTREQ has no body and
//       the content blob has no epoch or switch tick).
// 0x77: Snake: BrawlExt.mterm_pc is [8][3], a new article code BRAWL_ARTC_BOX.
// 0x78: Brawl matches carry the stage's camera block (BRAWL_WORD_CAMERA) in their assets.
// 0x79: Brawl: the cliff check kind (PSA 0C 09 argument) replaces the BrawlExt cliff_any flag.
// 0x7a: Zero Suit Samus's entrance armor is simulated (eight article entities, the pieces' skeletons in BrawlArticleDef).
// 0x7b: Brawl matches carry the stage's by-material effect table (BRAWL_WORD_MATFX) in their assets.
// 0x7c: Bowser: BrawlExt node-override rotation replaces the whole rotation (nov_full), new article code BRAWL_ARTC_KBREATH.
// 0x7d: Yoshi: BrawlExt (nov[2] replaces the single node override, keep_air, egg and entry fields), BrawlChar.spf is 96 floats, new article codes (TAMAGO, STAR).
// 0x7e: Yoshi: flutter and tongue-grab state (BrawlExt gained fields).
// 0x7f: Samus: article codes (Charge Shot, bomb, missiles), BRAWL_ART_ACTIONS 4 -> 10, the launch vector uses its own sin / cos (hit results differ in the last float bits).
// 0x80: Link: BrawlExt.inflict_status (requirement 0x3D), his arrow / boomerang / bomb article codes.
// 0x82: Samus (samus2): the grapple pull's frames and path, the air tether's lengths (LA-Basic 70), Z-air hitbox, Neutral B turn rule, TopN catch box lr, side taunt pad bits.
// 0x81: Link: BrawlExt.vis_ev (Model Changer state), Link's bow is an article entity (article serials / entity slots), the combo kind of the forward smash.
// 0x83: Brawl: the script IR carries a parameter source tag in word a2 of its literal-bearing ops (sim results unchanged; match_assets_hash differs from 0x82 builds).
// 0x84: Brawl: Jigglypuff ported (BrawlExt: a second clatter, ra_float[20], the Rollout's kept hitbox and fields); the sleep and flower rules, the run brake's sum.
// 0x85: Brawl: Wario ported (the bike article: BrawlArtExt/BrawlArticleDef layout, BRAWL_ART_ACTIONS 20 / SUBS 24, kinetic types 81 and 100, Slip element, bitten statuses).
// 0x86: Brawl: (reserved by an earlier branch, unused).
// 0x87: Brawl: Kirby ported (BrawlExt: mo_ymul, sw_star / sw_drink / sw_vel / sw_lr; the swallowed statuses, kinetic type 12).
// 0x88: Brawl: King Dedede ported (BrawlExt sw_kb; BrawlArtExt ra_int[12] / ra_float[12] / ftype, BrawlArticleDef rec[27], BRAWL_ART_ACTIONS 26 / SUBS 32, the Waddle minions, stars, flame and beam articles, the Inhale's victim statuses beside Kirby's).
// 0x89: Brawl: the effect thread sets / clears bits (12 0A / 12 0B: Kirby's StoneStart sparkle), Kirby's stone hides his model, the throws' invincibility flash, Kirby's article defs name their model groups.
// 0x8A: Brawl: Peach ported (BrawlArtExt article codes for the umbrella, Toad, spores and the turnip item; her group script's terms, kinetic types 100..110, item throws and holds).
// 0x8B: Brawl: the flower item on a hit fighter's head (BrawlExt flw_*, BrawlChar anchored item positions; Rest's flower now has a body that is traced), the Sing rings.
// 0x8C: Brawl (resetfx): the fighters' own work variables (LA-Basic 57 and up) restart at a rebirth; Samus's glow handle (LA-Basic 64), Mario's F.L.U.D.D. put-away countdown
//       (LA-Basic 65) and single pack, Pit's shot arrow leaves the owner's article lookup, Wario's bike goes at the KO and when it rolls off the floor, F.L.U.D.D.
//       goes at Standby, Ganondorf's / Falcon's throw drops the model pin.
// 0x8D: Brawl: Samus's bomb blast throws her while she lays another (status 0x11E), only on the blast's first frame; the ground morph's prior-status test skips the start status (hop already asked for after a crouch).
// 0x8E: Brawl (lypvis): Link's shot arrow leaves the owner's article lookup (a second arrow drawn while the first flies or sticks now fires and is removed with the bow).
// 0x8F: Melee: Yoshi's grab (the tongue's pull starts at the retract frame, the held fighter hidden with the egg hurtbox pinned to his TransN2, thrown intangible).
// 0x90: Brawl: King Dedede's Waddle minions are hit by fighters and Doo beams (BrawlArtExt.wall, la_float[2] their damage, hit reaction statuses 7 / 16, the bounce of a thrown minion), the throw at the cap sends the oldest away, a cut-off throw drops or removes the minion in the hand, the spat star spins (ra_float[2]).
// 0x91: Brawl: Sheik ported (BrawlExt sh_* the Chain's rope, BrawlArtExt codes for her needles, the held needle, the Chain and the Vanish's smoke, her kinetic types 100..103).
// 0x92: Brawl: Mr. Game & Watch ported (BrawlExt frame_set / gw_stop / gw_stop_on / gw_hold_pose, article codes for the Chef's food and his props, the Oil Panic's absorber and catches, kinetic types 100..102, no pose blending).
// 0x93: Brawl: Diddy Kong's moves (his Popgun / Monkey Flip cling / Rocketbarrel / Banana Peel statuses, the peanut and banana items, the clung victims' statuses 0xD6-0xD8, a Slip-element hit slips a grounded victim).
// 0x94: Brawl: Lucario (the Aura multiplier of his element-21 attacks from LA-Float 19, the Aura Sphere and Force Palm burst articles with BrawlArtExt.switch_value / switch_done for
// the article scripts' Switch, ExtremeSpeed's rush in the stop energy, Double Team's counter part and reappearance).
// 0x95: merge of Sheik (0x91, reserved: no build carried that value alone) with 0x92 and 0x94.
// 0x96: merge of Diddy Kong (0x93) with release (0x95).
// 0x9B: Brawl: Lucas (BrawlThrowSpec.hitlag / hitlag_mul: Lucas's down throw puts its victim in hitlag; the Rope Snake's pull length and node by the victim's distance (BrawlArtExt.la_float[1]); the DI after an electric shake is a frame later).

// 0x9C: Brawl: Ness's PK Fire pillar hits by its posture scale (BrawlArtExt.ra_float[5] holds the tick before's), Ness's yo-yo head holds through its hit's hitlag and its swing reaches 3/4 of its size.
// 0x9D: Brawl: Diddy Kong's burst barrel starts without a motion (its action's script changes the subaction), the peanut / banana end states ask for item smoke.
// 0x9E: Brawl: Sheik's effects round (a needle article starts with no motion until its action's Change Subaction; her KO clears the stored needle count and removes the held needle and the Chain; the Transform's blank ends the out-animation's flash).
// 0x9F: Brawl: Zero Suit Samus's Paralyzer gun is an article in her hand (made by her update hook), the Paralyzer shot starts with no motion, a Normal-reaction hit ends the victim's running body effect script.
// 0xA1: Brawl: Ness's effects round (an article started on a subaction it is already in does not run the old gfx thread's first step: PK Fire / PK Thunder asked for their effect twice; the PK Fire pillar's gfx thread steps on the tick of the hit; a KO removes PK Thunder's trail units the same tick)
// 0xA2: Brawl: Sonic's moves (his kinetic types 100..117 and uniq processes, the spring article), the damage energy's composition of a weaker airborne hit, the gravity stall (RA-Bit 0), the motion energy's x limit for a non-moving animation, requirement 0x0C without arguments, the Jump launch for RA-Bit 12.
// 0xA3: Brawl: Sonic effects (the spring is shown by its 10 09; a Model Changer's state is reset by the status data bit, not the specials rule).
// 0xAC (was 0xA4 on its branch): Brawl: the Freeze status (Ice / Ice_Jump, the ice element), Kirby's released swallow victim no longer held, Ness's PK Thunder head ends on a hit, the PK Flash / Freeze bang ends on a hit.
// 0xA5: Brawl: Sheik's Chain rope after the shot is a particle rope (BrawlExt.sh_rearm), the swing sets its parts up again, Sheik's stored needles survive a Transform and go with a KO of either form, the teleports' body shows in the arrival's init.
// 0xA7: Brawl: Peach's Toad counters weapon hits, the closed Parasol can be opened again, the turnip's sounds; Wario's bike falls over with its rider and is left as an item Chomp can eat.
// 0xA8: Brawl: the article defs carry each armor piece's bone count (ZSS's lying armor items no longer draw their extra bone at the stage origin), Link's / Toon Link's held bomb, bow and nocked arrow go with a KO.
// 0xAC: Brawl: the shared Ice (freeze) status for element-4 hits (Lucas's PK Freeze, Game & Watch's Judge 8), Kirby's released swallow victim, Ness's PK Thunder head removed on a hit, the PK Flash / Freeze bang removed on a fighter hit.
// 0xAD (was 0xA6 on its branch): Brawl: any fighter picks up, holds and throws a lying Banana Peel (the pickable-item requirements 0x21 / 0x22 / 0x2719, Pickup Item 1F 00, IC-Basic 1032, the banana's throw speeds and jostle).
// (0xAD is the Banana pickup above)
// 0xB3: Brawl: Peach's held turnip waits out her hitlag (its animation frame held, as the probe's), Toad hangs by node 2, the hit sound table is the game's (sound only).
// 0xAE: Brawl: King Dedede's Waddle minion jumps (Change Action Status terms and the jump's launch, 0E 00 39) and its motion-less actions end at once (a Dee that picked the attack no longer stands to the end of its life), the Game & Watch food keeps its flight time for the spin drawn.
// 0xB9: Brawl: a thrown turnip, banana or Remote Bomb can be caught in the air by a fighter standing before (or just behind) it (Item_Get, brawl_item_reach), held and thrown again (a caught bomb bounces off its maker); the turnip's hitlag factor is the probe's 0.4; item throws scale the event's offset by the thrower's model scale; Peach's Parasol reopens in the helpless fall by the stick up alone (her Fall_Special term, article state requirement 0x18).
// 0xC0: Brawl: the Ice Climbers (Nana as a partner of her own: her close-in follow, delay 5, attributes of the sub-fighter, the Ice Shot article, kinetic types 100..106, Squall Hammer's link events; BrawlExt.nana_armed, GameModule.follow_delay).
// 0xD8: Brawl: R.O.B.'s specials (Robo Beam, Arm Rotor, Robo Burner, Gyro: his uniq process, the beam and Gyro articles, BrawlWorld.spawn_seq, BrawlExt.rfl_tpos, the reflector shape's trace point, the node-sweep hitbox flag, the fuel and charge counters in LA-Float 19..21).
// 0xD9 (was 0xC8 on its branch): Brawl: the Pokemon Trainer set (brawl_ft_poke.c, brawl_art_poke.c): the Pokemon's stamina, Pokemon Change as a blank of the ball's time, a KO sending out the next Pokemon, the motion energy's pending TransN (BrawlExt.poke_acc), Squirtle's Withdraw kinetic types, the Water Gun, Ivysaur's seed / leaf / vine, Charizard's flames, rock and stones.
// 0xE0: Brawl: the Ice Climbers' Blizzard ice (wnPopoBlizzard article), Nana's close-in after her kinetics (BrawlUniq.moved; BrawlExt.nana_armed bit 1), Nana's own subaction scripts (header words 31..34) and Popo's blows against the victim's previous hurt places (Hurtbox.pwa / pwb).

// 0xE1 (was 0xDA on its branch): Brawl: Olimar's Pikmin as articles (the Pikmin queue in the owner's Entity.pose; BrawlArtExt pk_* / j_* / la_int[20] / mterm_pc, BrawlArticleDef pk_blk / pk_rec / pk_wait, BRAWL_ART_ACTIONS 66 / SUBS 64, BrawlCatchBox.art; the Pikmin join the jostle; Olimar's Chain, throws, smashes, aerials, grab and hold).
// 0xE8: Brawl: R.O.B.'s effects round (the Robo Burner's flame / lamp requests, thrust bits 20 / 22 and sound, the head lamp's kind in LA-Basic 64 and its start charge, the Gyro picked up, held, thrown and ended by another fighter: BrawlArtExt la_int 2 / 3 / 8 / 9 / 10, la_float 2 / 3; the Gyro item's floor-contact bookkeeping, terminal speed and blast-zone end; the beam landing's catch-up bit rule; IC-Basic 1032 is IC 3003).
// 0xF0: Brawl: Ivysaur's Vine Whip as the air tether (Reach 10 ticks and the 60.45 reach: Air_Lasso_Failure, the swing template of brawl_ft_ivylasso.c, the rewind, the whip kept through the tether's statuses and held through her hitlag, its pose without the fall's lean mix).
// 0x113 (asked for 0xF8: release was at 0x112 when this was merged): Brawl: Olimar's air Pikmin Chain (the air tether's Reach by distance and Pikmin count, the rope's swing templates, Rewind and Cliff_Wait, the Pikmin on it and hidden at the ledge), his KO killing every Pikmin (31 -> 30), 01 04 Wait Random in article scripts, Pikmin hit places on the tether.
// 0x110: Brawl: the shared sound gaps (brawl_sound.c, brawl_damage.c): the KO's sound 71 and voice (a randi draw of the gameplay stream at the Dead status), the voice events' picks drawn from the gameplay stream (the game's randi) instead of the cosmetic one, the launch's crowd sound (BrawlExt.fly_se_dist / fly_se_lv), the running sfx thread stepping after the transition check.
// 0x112 (asked for 0x100..0x107; release was at 0x111 when this was merged): Brawl: the Ice Climbers' round (brawl_ai_nana.c: Nana's CPU from aiInput::child_update with BrawlExt.nai_* and LA-Floats 28..30, GameModule.follow_cpu; the climbers' shared attack log BrawlExt.log_kind / log_cur / pow_own; the Squall Hammer's gravity reset at frame 48; Belay's stop energy; the revival offsets +-3; the Ice Shot's shield turn, late weakening and wall check, BrawlArtExt.la_int[7] / [8]; the sfx thread's start-frame events, BrawlExt.sfx_tick).
// 0x111 (above release's 0x110; my range 0x108..0x10F was passed by the merges before mine): Brawl: the Pokemon Trainer himself as an article (BRAWL_ARTC_TRAINER: Entry, Wait, Move, Turn, Run, Brake, Pchange, Miss, special and taunt reactions, his line from the stage's model 101, BRAWL_ARTICLE_SLOTS 16, stage points BRAWL_PT_*).
// 0x115 (asked for 0x114: release was at 0x114 when this was merged): Brawl: Kirby's copy abilities (BrawlExt.kb_copy / kb_copy_slot / kb_ic, BrawlArtExt.kc, BrawlChar spf 296 / spi 80 / art 64, Kirby's full constants table; the hat is gained at the swallow and lost on KO, taunt and hits; the donors' statuses, constants, articles, motions run under Kirby's ids).
// 0x114: Ultimate: UltExt gains UltLuaPod (the lua2cpp status interpreter's per-entity state, ult_lua.c; behaviour unchanged unless ULT_LUA selects a fighter, so the snapshot layout is what moves).
// 0x118: Ultimate: UltExt gains cancel_forced, dmg_hand / dmg_hand_next and prev_inflicted (the interpreted damage family and jab: ult_damage.c, ult_lua.c), UltArticle the bouncing shots (Mario's fireball, Dr. Mario's capsule, Wolf's bullet); the instance defaults gain INT_FORCE_DAMAGE_MOTION_KIND; behaviour unchanged unless ULT_LUA selects a fighter.
// 0x11A: Ultimate: UltExt gains in_hitstun, mini_jump, power_mul and dmg_mul (the smash charge and the short-hop aerial's damage, DamageAir's top gravity); hits change (DamageAir/Fly launched within fly_top_angle: damage_fly_top gravity, no head start; the command buffer pauses in a hit stop; weapon hits show only as their damage event; the tech reads the air dodge's frame count; the get-ups' and techs' intangibility; is_body_up answers); the bouncing shots rest on the floor, spawn on HandL and the capsule spins.
// 0x11B: Ultimate phase 6: UltExt gains capture_timer (the hold's length: a held fighter breaks free), the grabbed fighter is hittable by its holder's catch-only hitbox (the pummel: CaptureDamage 0x43), CaptureCut 0x44 / CatchCut 0x3E / CatchDashPull 0x3A statuses, kinetic types 50 / 76, TurnRun's control energy without the dash hold; weapon hits take the stored hurtbox size; the damage motion number, damage_frame_min, electric hits along the floor; Falco's laser and Luigi's fireball weapons (UltArticle models).
// 0x11D: Ultimate phase 8: UltExt gains the deferred script commands (dq_*, gen_seen, gen_tick), UltArticle the stuck arrow's node and hit hurtbox, no_stale, the weapon paths join the char hash (UltChar.wpath); EnvRules.land_at_offset for Ultimate (a landing the tick the end point is under the standing height); Pikachu's thunder jolt, Mega Man's Metal Blade, Toon Link's arrow, Link's charge (research/ultimate/status_interpreter.md section 15).
// 0x11E: Ultimate phase 9: UltExt gains the held item (held_item, holds_item), UltArticle touched_hit; Link's and Toon Link's bombs and boomerangs, Samus's homing missile, ITEM_THROW; the stop energy's reset brake, the stick's byte neutral zone, the specials' early cancel, an item's attack power, the exec-phase motion change (research/ultimate/status_interpreter.md section 16).
// (ui branch, merged into 0x247:)
// 0x197: the character select's profile layout (SESSION_CONTENT_CSS_PROFILE, ui/cssprofile.h): the list navigation in css_step, MenuState.prof_focus.
// 0x18E: the character select's train layout (SESSION_CONTENT_CSS_TRAIN, csslattice.h "The train layout"): CssLattice gains train, trows,
// tcols, tpitch, tbase0, and the hover is the front-most figure box under the cursor.
// 0x18F: the victory screens (ui/results_pool.h): one generic results screen for every game dealt from a shuffled bag (the
// per-game screens gone; START from tic 90 for every game), "GAME!" leaves the draw list at tic 75 of the GAME! window
// (ui/vtrans.h VT_TEXT_UNTIL); the theme victory-song pool is gone (SessionTheme loses nvictory/victory, the content
// table its clip list, PartyState.victory is padding, PARTY_POPUP_VICTORY removed).
// 0x190 (uncommitted while the transition was tuned: reused): the victory lap (FRONTEND §3.10 "The victory screen"): after GAME! the sim runs on for VT_LAP_END ticks with the result
// latched (MatchRules.lap from the padding: the stock rules and every game's own blast-zone check KO nobody), the GAME! window is
// VT_GAME_TICKS (133) long, a player leaving during it no longer changes the result. Still uncommitted, reused again for
// the kill frames (killframe.h, FRONTEND §3.10 "The victory screen"): FsState gains KillLog (the candidates, kills, last
// hits, the decided tick), MatchStats.demo is padding, the generic screen's draw list is one UI_MODEL_KILL_FRAME command
// (the UI_MODEL_*_RESULTS_FIGHTER scenes removed) and the panels below it.
// 0x191: the room's day / night (FRONTEND §3.10 "Day and night"): RoomState.night (from the padding), the host's night frame (PAD_SYS_NIGHT, stream 0 only),
// SESSION_CONTENT_NIGHT in the content flags (the host's, seeding it); the camera freeze and the paper victory screen (draw lists only) ride the same bump.
// 0x192: the victory screen's taunt: PartyState.rtaunt / rtaunt_at (from the padding: P1's D-pad on the results screen, fsession.c results_taunt, reset when
// the results open) and the generic screen's UI_MODEL_RESULT_FIGHTER boxes (draw list) that read it.
// 0x193: the results screen's taunt is the WINNER's (not P1's): results_taunt reads the winner's port's D-pad, nobody else's (the record's meaning changed).
// 0x194: the winner's action timeline on the results screen: PartyState grew by RACT_MAX {tick, action} entries (taunts, cancel, crouch on / off: fsession.c results_actions),
// replayed on the winner's real fighter code by resactor.c.
// 0x195: the winner is fully controllable on the results screen: the timeline is gone again (PartyState back to 32 bytes: rtaunt / rtaunt_at only, for the pose-by-name box);
// resactor.c steps the winner's own synced pad frames (a presentation-only sandbox with a ring of its own state for rollbacks).
// 0x196: the results' winner is the match's own World (reslive.h): at the end of the victory lap (GAME! timer 49) the World is cleaned up (the losers put away, the articles
// gone, the flat floor, the winner placed: World.rules.results / res_dpad) and then steps every tick with the winner's pad through the results: synced behaviour after the decision.
// 0x1D9: the room's pack can change between matches: RoomState grows (pack_set, pack_hi_set, pack_hi, pack) and the host's PAD_SYS_PACK system frames set it (netplay_set_pack).
// 0x1DA (above 0x1D9): Ultimate waves 44 / 45 (hit-loop radius curves of Hero, Greninja, Pac-Man, Ness, Bowser, Charizard and Giga Bowser; Charizard's breath recoil; Min Min's grab, arms and aerial left arm; Steve's far blocks and flame boxes; Corrin's lance meeting the floor; Lucas / Ness / Bowser Jr hit fixes (B-check facing, tumble ledge catch, mirrored top-node offset); the sound thread's frame() in a loop and the weapon sound path (presentation only))
// 0x1DB (above 0x1DA): Ultimate wave 46 (Ryu's and Ken's normals: the light/strong branch, near-opponent flag, tilt motions, TURN walk-back, WAIT opponent refresh, the smash combo reset, attackers' jostle depth through hit stop; Corrin's lance meeting a wall; Giga Bowser's breath cap; capsule min depth, air-creep rate and sweep min depth in the hit loop; Min Min's back throw (the ABS lr check, stop, percent term) and Olimar's yellow forward smash; Terry's throw status, turn and high pulled motion, Joker's high pulled motion, Banjo and Kazooie's down air gravity hold and down throw bury)
// 0x1DC (above 0x1DB): Ultimate waves 47 and 48 so far (Ryu and Ken command attacks and the Shakunetsu Hadoken, Min Min's down air gravity, back air kind, free reach, arm swap and Megawatt / Ram Ram arms, Falco's throw native, Zero Suit's down air dive, Pac-Man's throw hitlag, Little Mac and Palutena high capture motions, weak-contact threshold, landing slide limit, Mega Man's Rock Buster and arm articles, the damage pose blend: stop interpolation, reverse playback, no blend for same-motion restarts)
// 0x1DD (above 0x1DC): Ultimate wave 48 rest and wave 49b (Terry's super specials and their articles, the interpreted jab main in the attacker's hit stop and the rapid jab's stop, the finish camera's dry-run event; SM_HURTBOXES 16 -> 20 grows the entity hurtbox state of every game; off hurtboxes hold their place, start-off hurtboxes, Mr. Game & Watch flat joints, joint rotations last one status)
// 0x1DE (above 0x1DD): Ultimate waves 48f and 49a/c/d/e (grounded victims leaving the floor's end, landing slide limit, stop-resume bias and one-frame hit stop stall, Sheik's high capture clips; Drill Rush flinch pick draw; the thrown fighter's place from the constrained joint basis; electric zero-lag hits and Mega Man's capture clips; Ryu's and Ken's air command landing origin, Ken's fast-fall aerial and dash attack depth)
// 0x1DF (above 0x1DE): Ultimate waves 50b/c/d/f (Terry's, Ryu's and Ken's attacker depth held through hit stop; Link's sword beam, Fox's down-throw blaster bullets and Snake's mortar articles; Snake's capture clips and down throw lay, Link's down air hit speed, Sora's aerial hit hop, damage-air re-pick draws, Wolf's wall damage; Dedede's stomach, Rosalina's top-node and Jigglypuff's hair hurtboxes)
// 0x1E0 (above 0x1DF): Ultimate waves 50a and 50e (Min Min's arm partial set from the waist's parent, the rope root at the arm's shoulder joint, the back air's reverse check from the weapon's link event, the down special's swap statuses; Pyra's and Mythra's high capture motions, Wii Fit's capture clips, normals' intangible windows)
// 0x1E1: Ultimate waves 51b/51c/51d/51f (charged Link beam and Snake shell, Steve landing and Sheik rules, cliff catch pose, electric stop and sword shield hits)
// 0x1E2: Smash 4 wave 1 (ACMD conditions evaluated, Ryu light/strong normals, Olimar grab article thread: Sm4shMotionDef/Sm4shExt layout)
// 0x1E3: Ultimate waves 51a-52f (held-stop depth, spawn pos_prev, Min Min up special, box shape restart, shield stops, coverage fixes) and Smash 4 wave 2 (Fox Up B / Side B on bytecode, sword fighters, Ryu / Olimar, probe fields, roll and walk fixes)
// 0x1E4: Smash 4 S4-8 (every damage hit sets the regrab lockout and counts air frames through the stop; DamageFlyTop; launch z; jostle through the attacker stop)
// 0x1E5: Ultimate waves 53a/b/c/e/f (Luma object, Villager articles, jostle edge hold / air band / heavy pair, weapon sweep radius, floor-edge fall) and Smash 4 wave 3 (tumble landing, pummel, command words, Fox Up B, Little Mac / Jigglypuff / Peach, Olimar articles, movement fixes, normals fixes)
// 0x1E6: Ultimate 53d (Luigi grab, K. Rool), the ground DAMAGE edge slide push threshold, ssb64 weapon hits on a dormant owner, Smash 4 S4-19 (aerial auto-cancel, landing lag, air creep, Fly, Mewtwo air jump)
// 0x1E7: Ultimate 54e (throw catch-only box staling), Smash 4 S4-23 (jostle: joint table, air and lying pairs, hit ignore), S4-24 (Duck Hunt resident item and smash boxes, air-frames rehit)
// 0x1E8: Ultimate 54d (the victim turns to the hit direction as its stop ends, wall_damage after a fighter hit)
// 0x1E9: Ultimate 54a (Luma attack clock / hit credit), 54b (Duck Hunt smash delay, held articles, can and clay shield bursts), 54f (weapon spawn centre offsets, vl.prc map node list in UltChar, Inkling previous-tick shape)
// 0x1EA: Ultimate 55a-d (Luma jostle research, Villager net pull / throw facing / firework composition, ledge catch lock and air cliff term, Bowser head pose, six-fighter coverage fixes), Smash 4 S4-25..S4-31 (Fly, Mario, Lucario / Mewtwo / Meta Knight, ACMD momentum, jostle / ECB, grab hold time-out, throw rate, knockdown inputs, Sm4shExt hold_t / hold_limit)
// 0x1EB: Ultimate PB-FIREBALL (a weapon hit turns the victim at the end of its hit stop, ult.pb.weapon-stop-end-lr)
// 0x1EC: Ultimate PB-STAGE-DL (Dream Land (N64) as a stage: its collision, blast zone, camera and spawns; Ultimate stage index 12)
// 0x1ED: Ultimate PB-MARIO-A (WorkModule int64 high-half slots keep the instance default, so damage motions no longer corrupt; APPEAL turn-flag taunts keep the facing; traced d-pad taunt bits)
// 0x1EE: Ultimate PB-NOTES-A (the jab chain counts up without contact, rapid-jab loop checks, Robin work-float test, forward-smash second press with the stick held, the cargo-turn blend)
// 0x1EF: Ultimate PB-NOTES2-A (Yoshi egg throw: air rebase skip and hop count reset, the egg victim released from the grab and hit rules, crawl statuses and inputs for the 24 crawlers, kinetic set_chara_dir)
// 0x1F0: PB-FZ-D (Melee KO timer vars moved inside sm.vars, Kirby throw air physics; SSB64 shared Attack13 for the five third-jab fighters, Captain Falcon rapid jab, wake releases stale grabs; Brawl Damage_Fly_Roll runs the Damage_Fly code, Capture_Cut on a thrower exit)
// 0x1F1: Ultimate PB-FZ-A (ComboModule S3/S4 count restarts past the fighter's combo max, flier aerial_type, Luma motion alias, form-change and swallowed bodies unseen)
// 0x1F2: Smash 4 PB-FZ-B (animation aliases and no-clip hold pose, placed fighters spend the first jump, Cloud's motion-end kind, DK cargo throw release, grabber-hit release)
// 0x1F3: Ultimate PB-FZ-C (about 45 natives bound, Judge panel table kept, is_touch(UP) from this step's contact, BITTEN_WARIO statuses, nested-call VM state restore, Dark Dive throw, Nikita past the blast lines, Fire Fox bounce, Bullet Climax cancel frame, Steve statuses)
// 0x1F4: Ultimate PB-OPEN-G (Dream Land's Whispy wind pushes fighters)
// 0x1F5: Brawl PB-OPEN-E (articles leave through the blast lines by the game's rule, Pokemon Trainer's ball, Olimar's Pikmin at the ledge and throw bits, Pit's arrow, taunt props follow their owner's status; BrawlArtExt sync_owner)
// 0x1F6: Ultimate PB-OPEN-F (UltExt grows: per-id int64 high words; Charizard's flap height, Judge draw, tilt combo native, Lloid Rocket ride, Skewer release, rod reel, Wario's bike removal, electric flag clear)
// 0x210: PB-X-ULTSIM (Ultimate: Nana air offset and couple stop, Meta Knight Cape, Min Min catch/jump, keep-transition, Link bomb bounce power, Zelda reflector hip)
// 0x20F: PB-X-MELEE (Melee: MeleeHit.partner_cut, air_land_frame, PK Fire spin angle, held-item hide re-samples the hand pose, grab parting)
// 0x20E: PB-X-HITFX (Ultimate: UltExt.atk_ref_ax/atk_ref_bone, the attack reference joint kept per status)
// 0x20D: PB-X-SM4BRAWL (Smash 4 prop/shot articles, MSC natives, hold mash, cargo pass; Brawl SDI stops on a floor)
// 0x20C: PB-E2-CL (Ultimate: APPEAL opens the standing checks from the cancel frame)
// 0x20B: PB-E2-LU (Ultimate Lucario: instance work floats 0x4F/0x50 and the shot charge rate 0x1000007 are written)
// 0x20A: PB-M-SPAWN (Melee: the entrance ends at the stand's last height, the fall starts 0.04 higher)
// 0x209: PB-E-IC (Ultimate Ice Climbers: Nana _nana script variants, partner turn, Belay ledge branch)
// 0x208: PB-E-SHZ (Ultimate: Zelda reflector attack multiplier, weapon effect scripts, Phantom)
// 0x207: PB-U-OBJECTS (Ultimate: init_settings air chain, article end rules, place wake_release)
// 0x206: PB-U-PRESENT (Ultimate: UltExt.vis_off for VisibilityModule::set_whole)
// 0x205: PB-E-MT (Ultimate: a victim line with no clip plays the holder's clip of the same hash)
// 0x204: PB-U-TETHER2 (Ultimate: tether script ledge-box select, air lasso first-wait rule, ZSS trans rebase)
// 0x203: PB-M-GFX1 (Melee: item arrow spin, ItemVisible hides the held item and moves the hand pose, Dr. Mario taunt pill states)
// 0x202: PB-M-GFX2 (Melee Game & Watch food spin: MeleeItem.rot.x turns in the sim)
// 0x201: PB-S-MSC (Smash 4 MSC natives bound roster-wide, random draws from the gameplay stream, Ike/Wii Fit motions)
// 0x200: PB-S-CARRY (Smash 4 DK cargo carry, Olimar back throw, side-point shape)
// 0x1FF: Ultimate PB-NOTES (UltPad +2 bytes: C-stick attack bits held through the charge; bury dirt, call_script_single sound/effect categories, bomb bounce)
// 0x1FE: Ultimate PB-MISS-AUDIT (status-code effect/sound requests emit cosmetic events with name-derived handles; FLASH/COL_NORMAL overlays)
// 0x1FD: Brawl PB-LEFTOVERS (tumble roll angle, Capture_Cut damage, ground SDI on the floor and slope, Dolphin Slash root motion, Lucas Rope Snake and Snake box removal, foreign-grab clatter)
// 0x1FC: Smash 4 PB-SM4-FIX (Throw model facing held, Luma capture release, ceiling check from last head height, Peach down special ground-only)
// 0x1FB: PB-X-INTERACT (Brawl Kirby ability article slots 24, foreign-victim guards, Ultimate dash/turn grabs interpreted in mixed matches, GUARD_DAMAGE parry natives, Smash 4 flags past 31, floor_land segment)
// 0x1FA: Ultimate PB-T-TETHER (tether stand-in for ledge hooks, Sephiroth wall stab, Luigi air catch motion, ArticleModule::remove)
// 0x1F9: Ultimate PB-W-I2 (Popo roll rebase, air-dodge platform landing, Joker summon, get_correct air, Steve cart physics, Ridley Skewer/Rush drag, weapons 150 past the blast lines)
// 0x1F8: Ultimate PB-W-I1 (absorber cleared on status change, ITEM_THROW_DASH interpreted, new natives, Hero Hocus Pocus draw)
// 0x211: PB-S-CORRIN (Smash 4 limb articles, Counter Surge, smash flag)
// 0x212: PB-E3-SI (Ultimate Holy Water hitbox sound attributes)
// 0x213: PB-E3-SW (Ultimate Shadow Flare hit motion, hitbox flag ULT_HBF_NO_HITSET)
// 0x214: PB-U-KO (Ultimate blast-zone KO: dead-area-out flag and exit point set, Dead init interpreted)
// 0x215: PB-U-WSND (Ultimate weapon sound threads: UltArticle snd_motion/snd_frame/snd_tick)
// 0x216: PB-U-OWA (Ultimate Sephiroth One-Winged Angel: activation, stat table, extra jump, power)
// 0x217: PB-S-ART2 (Smash 4 Gordo article, Mewtwo Disable bindball and Bind status)
// 0x218: PB-S-ART4 (Smash 4 Yoshi egg, Villager flowerpot, DK escape hit)
// 0x219: PB-U-AIRCANCEL (Ultimate air attack cancel at cancel_frame-1, OWA status-change clears, aerial-from-aerial motion energy)
// 0x21A: PB-S-ART3 (Smash 4 Dedede star, Greninja water, Zelda Phantom, flinchless boxes on grounded fighters)
// 0x21B: PB-S-RES (Smash 4 Yoshi up special turn and rise, Dedede side special, Phantom charge/air, MSC sound requests)
// 0x21C: PB-M-LINK (Melee leg IK on slopes, slope tilt, held-item hand pose; MeleeExt ik fields, MeleeChar leg_ik)
// 0x21D: PB-U-INBUF (Ultimate buffered air escape and appeal commands, landing-attack cancel, UltPad.hold bit mask)
// 0x21E: PB-U-TETHER3 (Ultimate air tether rope model from article params, status floats 32..38, hang rhombus)
// 0x21F: PB-E5-RYU (Ultimate MotionModule::is_flip answers, Hadoken command flag in pkw[2], effect natives; cosmetic)
// 0x220: PB-U-KIRBY (Ultimate Kirby copy: donor weapon sound threads, copy natives, ink tank, pocket value, Luma)
// 0x221: PB-E6-INK (Ultimate EffectModule::is_exist_effect answers true for a live handle)
// 0x222: PB-U-VIS (Ultimate visibility status defaults, UltExt.vis_def, 10 sets), PB-B-DIDDY (Rocketbarrel hits, armor), PB-B-SNAKE (smash charge), PB-U-PACMAN (pellet stop step), PB-U-VILLAGER (Pocket body status, tree staling); Entity.game_ext 6592 -> 6656
// 0x223: PB-M-MOVES (Melee frozen status DamageIce, Link / Young Link AttackS42, LinkVars.milk), PB-M-SHIELD, PB-M-KIRBY, PB-E7-MARIO, PB-B-GFX
// 0x224: PB-M-FX (Melee camera quakes, MELEE_WORD_QUAKE, smash charge flash), PB-B-FAILS (Brawl EnvRules.leave_keeps_move, first-frame catch pull for Fox / Meta Knight), PB-X-ENTRY, PB-PT-ROTATE, PB-GFX-MARIO
// 0x225: PB-B-WARIO (Brawl Wario Bike jump-off, Down, Bump, dropped item, rider hit)
// 0x226: PB-B-PEACH (Brawl Peach rare Vegetable pull: Mr. Saturn, Bob-omb, Beam Sword light items)
// 0x227: PB-B-OLIMAR (Pikmin hurt, air Chain hit), PB-B-DEDEDE (Gordo, minion pickup SpecialSGet), PB-E8-FOX, PB-E9-PIKACHU
// 0x228: PB-B-ITEMS (Brawl throw table in the match IC block, item traits, Beam Sword swings, hand overlay)
// 0x229: PB-B-ITEMPARAM (Brawl ItmParam.pac attribute block BRAWL_WORD_ITEMS, heavy item pickup / throw, the bike as a target)
// 0x22A: Smash 4 ACMD Extended_Grab_Collision2 (Mega Man's grabs connect; from PB-S4-MEGAMAN)
// 0x22B: PB-M-YOSHIFX (Melee Shadow Ball size by charge, Mewtwo charge-sound level, egg-break requests)
// 0x22C: PB-M-KIRBYCOPY (Melee Kirby: ten copies, KbCopyVars in MeleeExt.kind_vars, Kirby RNG oracle sites)
// 0x22D: PB-S4-SONIC (Sonic specials, spring article), PB-S4-PACMAN (Pac-Man specials, gravity fall limit 0 = none), PB-S4-VILLAGER, PB-E10/E11/E12, PB-B-ENTRY2, PB-U-FXFIX
// 0x22E: PB-M-KIRBY2 (Melee Kirby: Ness / Sheik copies, AttackDash 351 / 352, rng.needle_y_kb)
// 0x22F: PB-B-FINISH1 (Brawl Cliff_Catch_Move anchor and tilt, the hand clip), PB-B-FINISH2 (Pikmin cling hitbox, Pokemon Trainer params)
// 0x230: PB-64-ENTRY (SSB64 entrances, SSB64Ext entry fields), PB-LAB-BRAWL / SSB64 / SM4SH (lab key spaces 4-11; builds must agree on them), PB-U-PTCLALL
// 0x231: PB-B-SSE2 (Brawl enemies as articles, PieceHit knockback fields, BRAWL_WORD_ENEMY), PB-LAB-ULT (lab key spaces 12-14)
// 0x232: PB-FUZZ-SWEEP (Brawl thrown heavy items die in the blast zone; Ultimate dodge exit shows the body: UltExt.vis_off)
// 0x233: PB-S4-RYU2, PB-S4-MEGAMAN2 (ported articles, own MSC statuses), PB-B-FINISH3 (Withdraw on slopes, Rock Smash cut), PB-X-ENTRY3 (entrance weapons), PB-GFX-FIGHTER2, PB-POLISH, PB-B-SSE3B, PB-U-DRAWDIFF
// 0x234: PB-FUZZ-FIX (Ultimate: holder hit release, Snake lay-down wake, Steve light landing, Roller / air dodge / bike steps, Dedede spit star, Shulk taunt special, Duck Hunt can at the blast line)
// 0x235: PB-B-SSE4 (Brawl Subspace enemies run from their own scripts: the Primid's statuses, AI records and motion threads; the Metal Primid)
// 0x236: PB-FUZZ-FIX2 (Ultimate: Pac-Jump stale board dip, Steve grounded glide body, Greninja air Shadow Sneak end; Melee: air floor sweep with pass-through asked per line)
// 0x237: PB-B-SSE5 (Brawl Subspace enemies: several kinds per match, Sword / Big / Metal Primids, the launch from the module, statuses' situations)
// 0x238: PB-B-SSE6 (Brawl Subspace enemy weapons: the 65 0E runner, the Boom / Fire / Scope Primids' boomerang, flames and shots)
// 0x239: PB-M-BOSS (Melee Master Hand and the --boss mode: MatchKey.boss, MeleeItem capsule override, the last six Melee kinds' parts-table rows)
// 0x23A: PB-S4-OLIMAR (Smash 4 Olimar's Pikmin as articles: party, Pluck, Throw latch, Winged Pikmin, Order; Sm4shExt pik_* fields)
// 0x23B: PB-U-BUG-MOVE (Ultimate: Game & Watch's Fire lock cleared on floor / ledge / death, the air-time locks in one table; Sonic's spin jumps' energies)
// 0x23C: PB-S4-OMEGA, PB-U-FORMS, PB-U-STG64, PB-U-MODELS (Smash 4's 56 Omega forms; Ultimate's Battlefield / Omega forms and eight SSB64 / Melee stages: stage ids and the content table grew)
// 0x23D: PB-U-BUG-PACKUN (Ptooie's ball shot / hop), PB-B-SSE7 (Goomba, Mite; enemies from level files; BrawlEnemy energies [8], counters; MatchKey.enemies kind+1), PB-U-BUG-LOOK (presentation), PB-S4-WPNFX (weapon sound threads in the entity)
// 0x23E: PB-STAGE-MERGE (Ultimate stages 46..50; stage indices s16, SESSION_MAX_STAGES 256, content table v15, the netplay content summary SMCS v3), PB-S4-FX2 (presentation)
// 0x23F: PB-U-PROPS (Ultimate props as model-only articles: Peach / Daisy parasol, Diddy's popgun; UltWorld.cosm_spawned), PB-U-FX11 (presentation: the rot joint's effect frame)
// 0x240: PB-MII (the Miis playable again; Smash 4 Gunner's specials; Ultimate Swordfighter up special gravity)
// 0x241: PB-M-STG2 (Melee Corneria, Jungle Japes), PB-RULES (rule.* knobs), PB-M-BOSS2 (Crazy Hand, the hands), PB-S4-OLIMAR2, PB-U-FORMS2, PB-B-STG2B (Brawl Norfair, Hanenbow, Green Hill), PB-S4-STG2 (Smash 4 normal forms)
// 0x242: PB-B-STG2A (Brawl Delfino Plaza, Luigi's Mansion, PictoChat: ids 11..13), PB-B-SSE8 (Brawl Subspace enemies part 8), PB-S4-BGDRAW / PB-S4-BGMTA (presentation)
// 0x243: PB-M-CORNERIA (Corneria's cannons, lasers and Arwings: MeleeCnState, MIT_NO_BLAST)
// 0x244: PB-RULES2 (Brawl's meteor cancel on; IC 1005..1009 real; new rule.* registry entries), PB-U-FX12 (presentation)
// 0x245: PB-U-PROPS-A (Ultimate follow props made by the sim: Ike's / Roy's / Chrom's swords, the mantle, the mask, Wii Fit's board and Wii-bo, Little Mac's sweat)
// 0x246: PB-U-PROPS-MERGE (Ultimate held and free props made by the sim: bows, needles, slingshot, umbrella, net, hoop, tether ropes, Rope Snake, vine, fishing line, homing target), PB-KOFX / PB-B-SSEFX (presentation, debug PvE)
// 0x247: PB-B-STG3 (Brawl stage hazards: Luigi's Mansion breaking, Hanenbow), PB-B-SSE9 (enemy motion paths, the Jyakeel), PB-U-STGLOOK-A/B, PB-S4-FX3, PB-S4-BGLENS (presentation)
// 0x248: ui (the night frame PAD_SYS_NIGHT = 5, RoomState night, the results handoff; World turbo / lap / results stay 0 in matches)
// 0x249: theme backgrounds melee_menu / brawl_css (THEME_BG_MELEE_MENU, THEME_BG_BRAWL_CSS: a SessionTheme.bg an older build rejects)
// 0x24A: the select screen lattice: level rows with one or two games (CssLattice.tilt), the cell size capped (CSS_LAT_R_MAX), the roster centred; Ultimate Olimar and Min Min offered
// 0x24B: the select screen lattice takes its layout tune per game set (CssTune; data/css/layout.toml: Melee alone in three wide rows)
// 0x24C: the lattice's defaults for one or two games (CSS_TUNE_FLAT_*: aspect 0.7, largest cell 15, players' row 50)
// 0x24D: theme background brawl_subspace (THEME_BG_BRAWL_SUBSPACE, a SessionTheme.bg an older build rejects) and theme.toml
//        `requires` (SessionTheme.requires: a content without those games doesn't offer the theme)
// 0x24E: the pause menu's rows (MenuState.pause_row / pause_lab / pause_lab_by in the former pad bytes; A, B and the D-pad / stick act)
// 0x24F: the roster order: the Miis at y 60 (data/css/roster_order.txt, compiled-in synced placement)
// 0x250: Melee CaptureDamageHi / Lw entered by a pummel (the held fighter's flinch; the grab breaks after it)
// 0x251: Melee MeleeExt model_set / model_idx (SkipModel carries), Peach's parasol lifetime; SSB64Ext model-part carry, rebirth's
//        passive reset, Yoshi's roll to Guard, Falcon's TransN jabs; Brawl PSI Magnet / PK sound handles (RA-Basic 2)
// 0x252: Brawl a held victim's KO by its HipN, Flame Choke's catch cut, throws' hit sounds (BrawlThrowSpec se_level / se_type)
// 0x253: Brawl Link / Toon Link's air tether and Clawshot KO node, bottom KOs past the line, projectiles' sound threads; Subspace enemies'
//        rotation / CopyBirth / bullet (BrawlEnemy grew); Ultimate CORRECT, LEAVE_NEAR_OTTOTTO, article rates, whip tethers, grab props, SlowModule::clear
// 0x254: the parameter registry's rule.act.* (Melee act-out-of-lag windows, the rhythm fight's; -1 the game's own)
// 0x256: MenuState.form (100 bytes): the select screen's zones inside the Pokemon Trainer's and Pyra's cells (css.c "Zones")
// 0x1F7: PB-W-J (Melee Nana catch exit, Brawl Rock Smash exit and Snake mine, SSB64 placed wake)
// 0x255: the parameter registry's rule.kb.mul (Melee knockback scale, the rhythm fight's; 1 the game's own)
// 0x257: Smash 4 armour (Sm4shExt armor / armor_thr: Set_Armor, Ryu's Focus Attack), Move_Hitbox applied
// 0x258: Ultimate Steve: his swings' upper-body set from the hip (the pose), the dig's swing every 18, the TNT blast article kept 30 records for its smoke
// 0x259: Ultimate ATTACKER_COLOR work int written from the damage log; the tumble statuses read the full speed sum (effect colour / aura turn)
// 0x25A: Ultimate armour (UltExt nr_mode / nr_value, damage / reaction multipliers): no-reaction modes, set_damage_mul_2nd, set_defense_mul_status
// 0x25B: Ultimate item pickup (status_ItemLightPickup, the holder as owner), the Metal Blade stuck in the floor and recalled, Link's bomb thrown down
// 0x25C: Smash 4 specials: Robin's four, Palutena's Warp, Bowser Jr.'s Abandon Ship, Balloon Trip, Gravitational Pull, Deep Breathing; S4_MSC_IINT 8 -> 24
// 0x25D: Ultimate K. Rool's waist shield (param_waist: the belly's life, half damage, the 16-frame stop, the break into SHIELD_BREAK_FLY)
// 0x25E: Ultimate launch trail: the tumble's flight length kept every frame, effect.prc merged into the status code's common params (aura on/off timing)
// 0x25F: Ultimate meters fed: Joker's gauge from damage, Hero's MP from hits, Kazuya's rage pool, Robin's recharge, Banjo's feathers; UltExt ink_hold (the ink's fade)
// 0x260: Ultimate wall cling and wall jump (is_attachable from the LVD not_attach bit, ATTACH_WALL / WALL_JUMP statuses, kinetic types 0x2C..0x2F)
// 0x261: Ultimate slow model (ult_slow_set: Witch Time's slow time, costs and recovery, Bat Within, Mythra's Foresight)
// 0x262: Smash 4: every special of every fighter runs (kApproxSpecials removed), Robin's Thunder / Arcfire / Elwind articles, the veterans' fixes
// 0x263: Brawl leg IK's toe step (updateToeCurve: the foot turned onto the floor; attributes 0x2B4 / 0x2BC): the foot bones and their hurtboxes move
// 0x264: Brawl Nana spawns on Popo for the entrance (GameModule.partner_on_lead)
// 0x265: Ultimate Inkling's per-box ink moved out of the work-int bank into UltExt.ink_box (it overlapped the slow model's SLOW_SET_ID)
// 0x266: Brawl: Sheik's chain article (+4 fields), Kirby's Stone RNG site and copy-loss star, food items and Fire's turn, Yoshi's thrown egg and the Clawshot launcher, counters taking projectiles and reflected articles' life / speed
// 0x267: staggered entrances: World.entry_tick, GameModule.entry_delay (Brawl, Smash 4, Ultimate schedules)
// 0x268: the mini's batch 3 (start points per game, Brawl reflect fixes, Melee arrows in shields, passive shields)
// 0x269: Ivysaur's Vine Whip reach and swing by distance (PB-B-TETHERS)
// 0x26A: Meta Knight's visibility defaults and cape article (BrawlExt.vis_def), Paralyzer re-hits and own-move staling (BrawlExt.pow_hit)
// 0x26B: Charizard's tail flame requested again on Rebirth (PB-B-MODELS-B)
// 0x26C: the mini's brawl5 batch (Ice Shot hit area and reflect rules, Melee counter hitlag, Kirby's four copies and wnKirbyPikmin, banana spin and Power Suit items, pick-up order)
// 0x26D: a Pokemon's saved root movement cleared on every motion change (PB-B-CHARIZARD-REPLAY)
// 0x26E: item throw spin in item work floats and Sonic's spring tumble (PB-B-ITEMS3), Brawl/Melee reflect and hit rules (PB-B-REFLECT3)
// 0x26F: mini brawl6 (Kirby copy 3, entrances 3, smalls, items 4, reflect 4: copy abilities, the entrance tag flag, item jostle and lifetimes, Super Missile hop, let-go rock blast zone)
// 0x270: mini brawl7 (Kirby copy 4, items 5: lying items on slopes and edges, item lives; contact: the shallow-contact rule, model-scaled hurt radii, weapons on this frame's pose)
// 0x271: mini brawl8 (ScriptThread.clock_off for Frame Clear, slope energies, squat-slide specials, grab pull y; the moving-sphere hurt test; Kirby's Chef pan article)
// 0x272: Ultimate's interpreter module cache grows past 16 agents (late-session fighters interpreted, not hand ports) (PB-U-PTRAINER)
// 0x273: Ultimate holds released after spits / throws / drains and a hold safety net (PB-U-KIRBY), the Splat Roller sets ink (PB-U-INKLING)
// 0x274: King K. Rool's crown item and Propellerpack prop (PB-U-KROOL)
// 0x275: Diddy Kong's banana item, Monkey Flip cling pose, the item-count native (PB-U-DIDDY)
// 0x276: Ultimate landing switches replay no script past, Smash 4 Sm4shPad.hold removed (PB-U-UPB2); Olimar's Pikmin queue (PB-U-OLIMAR); the assets hash (PB-U-NOTESTOOL)
// 0x277: Smash 4 Mega Man's Metal Blade item, Leaf Shield, air Rush Coil, unstaled item attacks, damage level edge (PB-S4-MEGAMAN)
// 0x278: Smash 4 Robin's Nosferatu capture statuses, recharge timers, Arcthunder / Thoron, the instance-float slot fix (PB-S4-ROBIN)
// 0x279: Smash 4 PK Thunder / Flash, Wario's bike, Super Missile, Sm4shWeaponExt layout, the undershoot wait rule (PB-S4-VETERANS)
// 0x27A: Smash 4 Villager's Lloid Rocket ride, Pocket, Timber; Sm4shWeaponExt fields (PB-S4-VILLAGER)
// 0x27B: mini ult1 rest (Models A: Luigi aircatch, held bomb place; Models B: DK entry prop id) and brawl9 (ROB gyro throw rows, REFLECT5 BrawlExt reflector / hurt fields, ICECLIMBERS BrawlExt Nana AI fields and shared fixes)
// 0x27C: MatchSlot carries SmInputOpts (16 bytes), FsState input options and room input rules, PAD_SYS_OPTS / PAD_SYS_INRULE frames (PB-CTL-DATA)
// 0x27D: controls options read by every game (PB-CTL wave: PAD, ROOMUI, UCF, SSB64, MELEE, BRAWL, S4, CSTICK, ULTBUF, ULTIN):
//        SSB64 C-stick converted in the sim and the GameCube layout by default, Melee UCF on by default (MeleeInput +8),
//        Brawl controller log 29 entries, Smash 4 A+B smash and C-stick hold, Ultimate flick window 6, PAD_SYS_OPTS pieces
// 0x27E: a CPU slot's UCF is always off (the descriptor sets it)
// 0x27F: Melee shield states take the C-stick jump, roll and spot dodge (PB-M-CSTICK-OOS)
// 0x280: Brawl rule.physics.delay appended to the registry; the P+ variant removed (MSLOT_VARIANT, CharData.variant,
//        MatchKey.variants, FsState.variant, move-key variant bits, BrawlExt layout) (PB-B-NODELAY)
// 0x281: Brawl motion-timing pack keys (SM_PK_BRAWL_TIME) step the animation and script clocks; pm_lite tunes Fox and
//        Marth (PB-PML-PILOT)
// 0x282: SmInputOpts.pack_buffer (was _pad[0]), SM_INOPT_COUNT 11, a pack's [controls] section in its hash; pm_lite takes the
//        buffer over (PB-CTL-PACKBUF)
// 0x283: the rhythm fight's planner takes RfConfig.snap_peaks (ceil instead of round lead, off by default); Melee voice tags are instance + 1
// 0x284: Ultimate throws start from CATCH_PULL too (the throw flags read there: ult.grab.throw-in-pull, PB-W-UFX-SMOKE)
// 0x285: Smash 4 held charge shots (Sm4shWeaponExt.held, Sm4shWeaponDef.hold / release_status), the MSC callFunc3 hand-over, the
//        motion end frame with no kind, AttackS4Start turns to the stick (PB-W-S4-CHARGE)
// 0x286: the relay inside the app (hostrelay; --host-room); relay JOIN / CREATE carry an optional password, a refused JOINED its
//        reason; cxchg drops its round word (SMCX v2), the FEED its reserved word (SPEC_VER 4) (PB-W-NP-RELAY)
// 0x287: Melee wall jump / wall tech / wall-jump tech / ceiling tech and the core's wall and ceiling hug bits (PB-M-MWALLS);
//        PM-lite rule.physics.takeoff_gravity and brawl.time.<sub>.h, BrawlExt's hb_ahead_n / hb_ahead_pc (PB-M-PMLRULES); the Subspace
//        enemy AI's hit-slot record cleared at each status change (PB-M-SSEAUDIT)
// 0x288: Ultimate Steve: UltExt pk_replace / pk_high_frame / pk_jump_backup, the down air's START / LOOP / END and jump-out, the block
//        decay rule, the table respawn timer, the down smash lava's place (PB-W-U-STEVE)
// 0x289: Ultimate UltExt.fly_se_played (the blowaway sound by flight distance), sound.prc merged into the common params (PB-W-UFX-HITSND)
// 0x28A: Smash 4 Link's arrow, boomerang and bomb (Sm4shWeaponExt.hit_any, new article kinds, the simple-weapon kinds shifted) (PB-W-S4-LINK)
// 0x28B: Ultimate Lucas / Ness PK Thunder 2 (link 0xC natives, vec2_distance, kinetic 0x67 / 0x68), set_brake by size for every fighter,
//        PK Flash / Freeze FL_MAX (PB-W-U-LUCAS)
// 0x28C: Smash 4 jab series and rapid jab for every fighter (Attack11/12/13, Attack100; Sm4shExt.combo) (PB-W-S4-MARIO)
// 0x28D: Smash 4 Samus (homing missile, bomb, Charge Shot articles; Sm4shWeaponExt.searched), a frame-keeping motion change starts the
//        new motion's scripts at that frame (sm4sh.acmd.inherit-skip), the energy-limit native (PB-W-S4-SAMUS)
// 0x28E: Smash 4 MSC sound request 0x2710 answers the sound's id, 0x2715 / 0x2717 / 0x2718 sound handles (PB-W-S4FX-REQ)
// 0x28F: Smash 4 Dedede: the previous tick's stick (ControlModule 0x0F 2 / 3), the control energy's stick walk (KineticModule 0x16 /
//        0x17), PostureModule reverse, kinetic type 6 carries ground speed (PB-W-S4-DEDEDE)
// 0x290: Ultimate Byleth's aura work flags (ult_ft_fxnat.c), the status code's MA_MSC_CMD_EFFECT_* commands (PB-W-UFX-MISSING); Dr. Mario's
//        held taunt capsule, ENTRY keeps the facing (PB-W-U-DRMARIO)
// 0x291: Ultimate parry (just shield flag, stops, push, cancel), the status-start turn window (B-reversal / wavebounce), grab mashing
//        (PB-W-U-MECH)
// 0x292: Smash 4 Peach: the parasol's kinetic 0x66, the float, the turnip item, Model_Changer / Item_Visibility state, kinetic type 0
//        (PB-W-S4-PEACH)
// 0x293: Brawl walls (wall touch, jump, cling, wall / ceiling techs and bounces), the footstool and down damage (PB-M-BWALLS,
//        PB-M-BFOOTSTOOL); SSB64 wall / ceiling bounces and shield tilt (PB-M-64BOUNCE); Subspace enemies wait (PB-M-SSEPROBE)
// 0x294: Smash 4 shield options, perfect shield, shield break and dizzy, hitstun cancel, tech rolls, down damage (Sm4shExt guard_hold /
//        guard_just / down_hit) (PB-W-S4-MECH)
// 0x295: Smash 4 Peach's Parasol landing reads the carried speed from the stop energy after type 6 (PB-W-S4-PEACHFIX).
// 0x296: Smash 4 special type 6 leaves the stop energy on (Charge Shot recoil); a weapon's HIT event keeps its hitbox (PB-W-S4FX-FOLLOW).
// 0x297: Smash 4 footstool (Sm4shExt tread_*, statuses 0xB3..0xB7), air B-reverse (mw.start_turn, the command latch), kinetic type 0xA, shield drop (PB-W-S4-MECH2).
// 0x298: the select screen keeps a carried CPU token's hover (MenuState.hover); the asset handshake forgets streams that left (PB-W-FLAKY2).
// 0x299: Ultimate air grab release, Z-drop and falling-item catch, the two-button short hop (UltPad.jump_mini), the shield's start-up slide limit (PB-W-U-MECH2).
// 0x29A: Brawl shield tilt / perfect shield / crouch cancel hitlag (PB-M-BSHIELD); star and screen KOs in SSB64, Melee, Brawl (PB-M-KOS); Subspace enemy
// jostle, hops, model scale and hitbox layout, the Bytan copies' fall (PB-M-SSEJOSTLE, PB-M-SSELOOKS).
// 0x29B: Smash 4 wall touch, wall jump and cling, the ledge caught behind, down damage (jab reset) and its stand-up timer, RunBrake's cancel frame (PB-W-S4-MECH3).
// 0x29C: Ultimate Corrin's lance and dragon-head articles follow her Trans joint (PB-W-U-FOLLOW).
// 0x29D: Ultimate glide toss smash throw (UltPad.item_s4, the no-reset flick), the air dodge's item catch (item.prc in the common table), electric ASDI and the late DI after
// an electric stop, Hero's Speed Up tread jump (PB-W-U-MECH3).
// 0x29E: Smash 4 and Ultimate star and screen KOs (Dead's modes, Standby's wait by mode, etc.prc in Ultimate's common params) (PB-W-KOS-NEW).
// 0x29F: Smash 4 wall and ceiling bounces (Sm4shExt refl_*), the wall techs (guard_age / guard_gap / jump_age), the cling's options and end frame, the aerial
// Sakurai angle, the ledge catch behind by cliff check (PB-W-S4-MECH4).
// 0x2A0: Melee glide toss, tether hang / pull / ledge catch, Brawl tether Z-air (PB-M-TETHERS); Melee Nana's CPU AI, Brawl Nana's floor block (PB-M-NANA,
// PB-M-NANA-BRAWL); Subspace kinetic direction words, speed draws, the jump carry, new kinds (PB-M-SSEFIX3, PB-M-SSENEW).
// 0x2A1: PM-lite's drag rules rule.jump.keep_speed, rule.dash.keep_speed, rule.friction.recheck (PB-W-PML-DRAG).
// 0x2A2: Smash 4 hit trips, floor bounce / ground spike, floor tech in hitstun, crawl, crumple; Hitbox.game holds Smash 4's attack level,
// XHit.native[2] bits 24-26 (PB-W-S4-MECH5).
// 0x2A3: Smash 4 meters (Sm4shExt meter / limit_used) and tethers (teth_*, statuses 0x38 / 0x39, 0xF1-0xF4) (PB-W-S4-METERS, PB-W-S4-TETHERS);
// Melee FlyReflect, SSB64 wall / ceiling bounces (PB-M-WALLS2); Brawl Nana's act mode (PB-M-NANA-ATTACK); Subspace's Ticken, Autolance,
// Roturret, motion-speed records (PB-M-SSE-NEXT); PM-lite's 9 more fighters (PB-M-PML2..4); Ultimate's KO Meter, Limit Gauge, aura stock term
// (PB-W-U-METERS); the room's agreed delay in HELLO / INFO, relay ECHO / PORTTEST, the SMDP link probe (PB-W-NET-DELAY).
// 0x2A4: Smash 4 Body_Collision, Witch Time, Monado Arts (Sm4shExt fields; PB-W-S4-BODYCOL); reverse hits, TurnRun, the squat's group, PK Fire's
// pillar, the boomerang's life (PB-W-S4-MECH6); Ultimate's no-fly-smoke box bit and bury effect data (PB-W-UFX-ENDS).
// 0x2A5: Ultimate's Limit beam rehit, the 366 pull's 2D length, Cloud's weapon gauge add, the inherit skip on takeoff, Limit rows, Shulk's art
// cooldown (PB-W-U-METERS2).
// 0x2A6: Smash 4 Float_Compare evaluated, Lucas's PK Fire article, TurnRun's smash / item terms, the run off a floor's end, the hang's jostle
// box (PB-W-S4-MECH7).
// 0x2A7: Ultimate Byleth's aura-handle work int written at motion starts (PB-W-UFX-WEAPONS).
// 0x2A8: Smash 4 Add_Momentum into the energies the status has on, side points against steep ceilings (EnvRules.ceil_side_slope) (PB-W-S4-MECH8).
// 0x2A9: Ultimate's standing value (UltExt.standing) in stock matches, Lucario's aura and Joker's handicap by it, a KO clears the staleness
// queue (PB-W-U-STOCKPROBE).
// 0x2AA: an Ultimate article's HIT event keeps the hitbox's previous centre in slot 2 (PB-W-UFX-SWEAT; the hit log's content).
// 0x2AB: Smash 4 air Raptor Boost (kinetic 0x11, the search box, STRANS_ON), MissFoot, the late ledge trump (PB-W-S4-MECH9); Sonic's spins,
// PK Thunder pierces, WAIT_LOOP_CLR, throws' own hits, Bayonetta's shot ends (PB-W-S4-SIMGAPS).
// 0x2AC: the shared stock rules keep an eliminated body for a game with GameModule.last_stock_ending (Ultimate: Dead / Standby until GAME)
// (PB-W-U-STOCKEND).
// 0x2AD: Smash 4 CliffCatchMove's end, the ceiling bounce's place, unscaled hitbox offsets, the ground Raptor Boost, AttackLw3's terms, the trip's
// draw (PB-W-S4-MECH10); Ultimate's Blade Beam hit event keeps its attribute and a no-hit-set bit (PB-W-UFX-CONTACT; the hit log's content).
// 0x2AE: Smash 4's inhale, Din's Fire articles, Fox's throw lasers, angle 365, fighters' Special_Hitbox rehit (PB-W-S4-SIMGAPS2).
// 0x2AF: Ultimate's landing stable-fall count with the damage energy, once-per-air locks cleared on landing (PB-W-U-DESYNC).
// 0x2B0: Ultimate's GAME! at the KO; Smash 4's last stock and its own KO check (GameModule.ko_own) (PB-W-GAMEEND); Smash 4's item module,
// MatchRules.items (64 -> 72 bytes), item entities, the spawner timer (PB-W-S4-ITEMS).
// 0x2B1: Smash 4 command grabs (Sm4shGrabBox.action u16, Sm4shExt throw2_*, Sm4shChar.thrown +12 slots), the inhale's escape and star
// (PB-W-S4-CMDGRABS); Ultimate's hit log GHOST_PREV on a weapon's first record and the invincible contact's sound event (PB-W-UFX-CUTSETS).
// 0x2B2: Smash 4 MotionModule 0x26 only in the item swings; Ultimate's air ITEM_THROW interpreted, the flinchless launch's side by
// position (PB-W-U-DESYNC2).
// 0x2B3: the session's end kind (FsState.end_kind) and its lap pacing and GAME! window by kind (PB-W-GAMEEND2).
// 0x2B4: Smash 4 items round 2: the spawner's weights, heavy items, thrown knockback x0.8, the Bob-omb's walk (PB-W-S4-ITEMS2).
// 0x2B5: Smash 4's sys 0x1C effect natives answer a handle the MSC keeps in work ints (PB-W-S4FX-CODE).
// 0x2B6: Smash 4 command grabs round 2: Sm4shExt link_rot / link_off (the held fighter in ThrowN's orientation), Collateral_Hitbox, Egg Lay,
// the flip's cling, Kirby's copy flags (PB-W-S4-CMDGRABS2).
// 0x2B7: Ultimate's article-hit composition, Ivysaur's seed pop, Corrin's lance weapon, the place's turn (PB-W-U-DESYNC3).
// 0x2B8: the final blow's close-up (FsState tail 4 -> 12 bytes, GameModule.ko_predict) (PB-W-KOCAM); Smash 4 items round 3: Sm4shExt part_kind /
// part_frame, 5 script threads, the shoot statuses, catching, fuses, kinetic 0x1C (PB-W-S4-ITEMS3).
// 0x2B9: Brawl sim (PB-M-NANA-ATTACK2 Nana's attack mode, PB-M-SSE-NEXT2 enemy kinetics, PB-M-CHECKS Ottoto / Turn_Dash / techs); the
// themes: CT_VER 16 (weird themes' night_only / set stages / music), SESSION_MAX_THEMES 12 -> 24, new background ids (SSB64 css, Smash 4 /
// Ultimate flames, trophy rains), PartyState 32 -> 40 (the theme rotation's 24-bit masks), PAD_SYS_THEMES.
// 0x2BA: PAD_SYS_THEME (9), the host's pick of the room's theme from HOME's list (PB-W-THEMES-UI).
// 0x2BB: the compiled-in roster order without the mod fighters (data/css/roster_order.txt: the select screen's synced placement).
// 0x2BC: the select screen's fit with the shorter players' row (CssTune.wing_view_h, wing_h 27 / 32: slots and R) (PB-W-WINGROW).
// 0x2BD: no rules bar on the select screen (CSS_BAR_H gone): the stock count's rect (CssLattice.rules), the fit, the boxes (PB-W-NOBAR).
// 0x2BE: the select screen's tune: CssTune.labels (the game-name strip, off by default) and bottom_h (a strip under the players' row).
// 0x2BF: the stage select's stacks (SessionContent.stacks, CT_VER 17, the picks bytes' stacks, SESSION_CONTENT_SSS_CLASSIC) (PB-W-SSS).
// 0x2C0: the select screen's fill (CssLattice.stretch, CssTune.fill: level rows stretch across to the margins) (PB-W-LEVELFILL).
// 0x2C1: the fill reverted (the cells keep the tune's aspect): the select screen's fit is 0x2BF's again.
// 0x2C2: level rows the height limits keep the whole width (no centring) and share the spare column buckets out among the bands.
// 0x2C3: the spread is a tune toggle (CssTune.spread), off by default: level rows centre as before 0x2C2.
// 0x2C4: the players' row 51 and the fighter render 67 by default (every game set): the select screen's fit.
// 0x2C5: the wings' CPU tag and level rects in the box's top left corner (css_cpu_toggle_rect / css_cpu_level_rect: synced hit rects).
// 0x2C6: Ultimate's new articles: Ness's yo-yo head, Villager's flowerpot and bowling ball, Bayonetta's Wicked Weave limbs (PB-W-U-DESYNC4).
// 0x2C7: CT_VER 18: a weird theme's set tracks 3 -> 8, SessionTheme.cine (theme.toml ko_cinematic) and the MLG final blow's pacing (VTC_MLG, ui/mlgcine.h).
// 0x2C8: the theme background id "mlg" (THEME_BG_MLG) (PB-MLG-BG).
// 0x2C9: FsState.cine_end (in the old tail padding) and no pause during the MLG final blow (PB-MLG-KOCINE).
// 0x2CA: GameModule.ko_predict for SSB64, Melee and Brawl (it decides when the MLG final blow starts) (PB-MLG-KOPRED).
// 0x2CB: CT_VER 19 (SessionTheme.menu_alt and menu_alt_pm: a theme's second menu song and its odds; the set track "menu"; background id "dmca") (PB-DMCA).
// 0x2CC: the MLG rewind (FsState.hit_tick, hit_stop, hit_body, hit_by, closeup_hit, closeup_rw, cine_ran; a KO up to 180 ticks after its hit holds the match for the cinematic) (PB-MLG-REWIND).
// 0x2CD: the stage select's special events (PartyState.event, event_skip, event_out; the phase SESSION_EVENT; content summary v4 and CT_VER 20 with the events every side has; a ready frame's cy 1) (PB-TABUU).
// 0x2CE: the theme background id "roster_spin:ssb64" (THEME_BG_ROSTER_SSB64) (PB-SSB64-BG).
// 0x2CF: PB-MII-LOOK (the Miis' DLC costumes: the Mii roster entries' costume counts (SessionFighter.ncostumes) grew, so the content table differs; the costume index is the existing MatchSlot.costume, presentation only)
// 0x2D0: the Miis' special-move loadouts (MatchSlot.loadout, MenuState.mii 100 -> 124 bytes, Sim.loadout; Ultimate runs the variants' status functions, Smash 4's Brawler their entry statuses) (PB-MII-SPECIALS).
// 0x2D1: the Default theme names no menu music of its own (menu_music = "shell"): its SessionTheme.menu is -1, so the theme's summary differs (PB-SHELL-MUSIC).
// 0x2D2: Half n Half (PB-HNH): SplitState.member / homeb replace its two ports (a split of up to 8 players, each with a pair of its own), MenuState 124 -> 148
//        bytes (the second fighter's pick1 / costume1 / game1 / form1, second, hnh, form_pin: the click on a box cycles a group's bodies), StageSelState
//        grew (stage1, stage2, second: two stages picked), CT_VER 21 (SessionTheme.mode), MatchDesc.rot carries a split's second fighter.
// 0x2D3: Half n Half free pairings (PB-HNH2): Entity.side (a split body's side is its own, no longer its game's: u8 in the old padding),
//        SplitState.gmask replaces game[2]; any two fighters of any games on any two stages, players of different games; a Half n Half player
//        starts as its first pick on side A (even-numbered players) or B (odd); one game's pairs across the sides go through the cross-game boundary.
// 0x2D4: the wide rule (PB-WIDE): MatchRules.wide in the old padding, MatchDesc.wide in its old padding, CT_VER 22 (SessionTheme.wide, theme.toml `wide`); a wide match stretches the skeletons, hurtboxes and hitboxes of SSB64 and Melee.
// 0x2D5: the wide rule in Brawl, Smash 4 and Ultimate (PB-WIDE-B/S/U): a wide match now stretches every game's fighters (no layout change; rule-on sims differ).
// 0x2D6: the day victory screen's finishing blow (PB-DAYVIC): FsState.dh (the conductor's plan, dayhit.h) at the end of the state; a day match's results are a scene of the
// session's own World (the pair, the match's stage) in place of the live winner on the flat floor, and by day the match end is the engine's wireframe (not the photo pieces, not
// the Ultimate / Smash 4 stage-game ends: vtrans_end_kind_for).
// 0x2D7: the Boro Boro theme and its background id are cut (2026-12-17; the Steam Summer Sale placeholder theme too): THEME_BG_BORO is gone, so THEME_BG_ROSTER_SSB64 moves
// down one (the content table's theme background byte); the theme list loses two entries (the theme list hash).
// 0x2D8: the Subspace Army mode (PB-SSE-MODE): THEME_MODE_PVE (a SessionTheme.mode an older build rejects), MatchDesc.pve and MatchRules.pve in old padding, BrawlWorld's wave counters
// (pve_phase / pve_wave / pve_left / pve_spawned / pve_waves_cleared / pve_at), GameModule.pve_step run after each tick of a pve match; the match's assets hold the wave pool's enemy data,
// and a pve match is decided when every player is out.
// 0x2D9: the Tabuu fight (PB-TABUU-T1): the special event's match is MatchDesc.pve / MatchRules.pve 2 (SM_PVE_TABUU: Tabuu alone, decided by his defeat or every player out); the
// Brawl enemy runner's switch tables past 40 (BEN_SW_TABLES 72), 65 1E / 1F / 20 (his points), IC-Basic 1026, the 06 19 shield damage, a boss's level / no reaction / no respawn.
// 0x2DA: Tabuu's tier 1, second part (PB-TABUU-T1B): his hurt parts (HitDataSet, posed by his motions, BrawlEnemyData.hurt_*) in his entity's hurtboxes and his piece
// sized to them (piece_set_size, PieceRules.reach); 06 05 / 06 06 / 06 07 and the status change's reset for him; his points scaled onto the stage's floor.
// 0x2DB: per-player input delay (2026-12-18): SmInputOpts.delay (was its _pad byte; SM_INOPT_DELAY, SM_INOPT_COUNT 12, SmInputRule's padding
// gone), World.indelay (each port's delay line, snapshotted) between params and entities; sim_step_pads reads a delayed port's pad from it.
// 0x2DC: the theme background id "ultimate_smash" (THEME_BG_ULTIMATE_SMASH: Ultimate's Smash-mode triangles, backdrop_ult_smash.c) (2026-12-18).
// 0x2DD: the theme background id "sm4sh_css" (THEME_BG_SM4SH_CSS: Smash 4's character-select sky and flame, backdrop_sm4sh_sky.c) (2026-12-18).
// 0x2DE: the theme background id "sm4sh_sky" (THEME_BG_SM4SH_SKY: Smash 4's character-select sky alone, under the cell windows) (2026-12-18).
// 0x2DF: the theme background id "ultimate_css" (THEME_BG_ULTIMATE_CSS: Ultimate's whole character-select backdrop, backdrop_ult_css.c) (2026-12-18).
// 0x2E0: wave PT1219 from a second build machine (Smash 4: the special double jump, own-item Z-drop, Cyclone, Kirby's taunt, Fly's jump gate, the
//        inhale's walk, the absorbers, Judge, Waft, Wario Bike, Meta Knight's Drill Rush and Cape, the Miis' specials, Duck Hunt's can, Ness's
//        air PK Thunder, Peach's FallSpecial, Bayonetta's Witch Twist, Luma, Olimar's latch, Monkey Flip; Ultimate: the Miis' 36 variants) (2026-12-19).
// 0x2E1: PT-U-PTOLIZSS (Ultimate: the top blast line, Pokémon Trainer's KO hand-over, Ivysaur's air hop, Olimar's flight timer and Pikmin
//        facing, ZSS's whip-tip grab box) (2026-12-19).
// 0x2E2: PT-U-DHJRPACMEGA (Ultimate: Mega Man's Leaf Shield and forward smash Charge Shot, Duck Hunt's can burst, ControlModule::reverse_x_frame
//        for Bowser Jr.'s kart turn) (2026-12-19).
// 0x2E3: PT-U-GWWARIOMK (Ultimate: Mr. Game & Watch's Oil Panic, Judge and bomb; Wario's Chomp, Waft and Bike; Meta Knight's Drill Rush and
//        Dimensional Cape; SOP_WAIT_ABS / SOP_CLOCK_CLEAR) (2026-12-19).
// 0x2E4: PT-U-SHARED (Ultimate: kinetic 84, the air item throw / Z-drop natives, air Thunder and Cyclone, the fliers' JUMP_FLY_NEXT gate,
//        Kirby's taunts, Fire Fox's decide, the ground Falcon Dive, Samus's crouch bomb jump, a split match's dormant hold release) (2026-12-19).
// 0x2E5: PT-U-MISC2 (Ultimate: Lucario's Double Team, center_pos_v3, Sonic's spring, Luma free after Luma Shot, Villager's pellet and ball
//        removal, Robin's Thoron, Bayonetta's Witch Twist) (2026-12-19).
// 0x2E6: PT-U-MISC1 (Ultimate: effect handles read non-negative, PK Thunder 2's brake, Peach's FALL_SPECIAL, Disable's front check,
//        Dedede's eat-turn, the shot Shadow Ball's life, PSI Magnet's back turn, Diddy's Monkey Flip cling and SET_SPEED) (2026-12-19).
// 0x2E7: PT-U-LEFTOVERS2, PT-U-UI, PT-U-FXFIGHTERS (Ultimate: a landing that hands over runs none of its own code, Bayonetta's buffered side
//        special; Cloud's Limit work ints counted down) (2026-12-19).
// 0x2E8: wave PT1219 round 2 from a second build machine (Smash 4: Duck Hunt's clay and Wild Gunman, Bowser Jr.'s kart and car, Pac-Man's and Villager's
//        articles, Pikachu's Thunder, Robin's thrown tomes and sword, the Miis' variants; Ultimate: object turns and models) and PT-U-LEFTOVERS
//        (UltArticle.dmg_mul: the snapshot's layout; Pac-Man's fruits, Duck Hunt's clay shot, Wario's bike rehit), PT-U-HUD2 (2026-12-19).
// 0x2E9: R4-U-KOOPAWARIO (Bowser Jr.'s kart throw joint and power, Wario's riderless bike, UltMotionDef.comp_scale: the match assets' bytes) (2026-12-20).
// 0x2EA: wave PT1219 round 4 and 5 (Ultimate: the clinging Pikmin, Robin's sword start and thrown items, Villager's wood; Smash 4: the Wild Gunman,
//        the Mii shots, the Power Pellet, the rare pulls, the Pocket's release, the spat star, the copy hat, Yoshi's egg, Gravitational Pull;
//        Brawl: BrawlExt.mc_ground, the catch cut on a hit grabber) (2026-12-20).
// 0x2EB: R5-U-SIM (Robin's tome revival, the cancel's stop-resume bias, the clinging Pikmin's stops and weapon hits, Hocus Pocus's spells) (2026-12-20).
// 0x2EC: mini merges (R4-U-ARTICLES: the free Luma's moves; R5-S4-TETHERS; R5-S4-PACVILL2: Pac-Man's trampoline, Shulk's art cooldown) (2026-12-20).
// 0x2ED: S4-FRAMEDEBT (Smash 4: a passed frame(N) leaves no wait debt) (2026-12-20).
// 0x2EE: R6-S4-ARTS, R6-S4-MOVES, R6-U-DETERMINISM (Ultimate grabs take body_legs), R6-U-MOVES (gravity hold / SET_SPEED_EX for all, Splat Bomb, natives), R6-U-LOOKS3 (visibility kept across 0x40 statuses) (2026-12-20).
// 0x2EF: R6-U-MIIARTS (the Miis' weapons), R6-S4-MIIS3 (Smash 4 Mii variants, Toon Link's hookshot takes no forearm) (2026-12-20).
// 0x2F0: R6-U-ARTS (Mega Man's, Game & Watch's, Isabelle's, Hero's, Banjo's, Inkling's and Pichu's weapons) (2026-12-20).
// 0x2F1: R7-S4-ARTS2, R7-S4-UNBOUND, R7-MELEE-ITEMS (Melee's item spawner and containers) (2026-12-20).
// 0x2F2: Smash 4's piece rule leaves pieces other than the hydrant's floor alone (2026-12-20).
// 0x2F3: R7-U-HITFX (Isabelle's pot plays its stay sound script on the floor break) (2026-12-20).
// 0x2F4: R8-S4-ARTS3, R8-S4-MIIS4, R8-MELEE-ITEMS2 (the crate, barrel, heavy carry), SHIRT-A (presentation) (2026-12-20).
// 0x2F5: R7-U-MIIARTS2 (Stealth Burst, Gunner Missile), R7-U-MECHAKOOPA, R7-SSB64-ITEMS (the spawner, containers, Tomato, Heart; SSB64World grows) (2026-12-20).
// 0x2F6: R7-U-INKLING (the Super Jump's squid weapon, the own-common-line override rule, the script lets, the throw's ink) (2026-12-20).
// 0x2F7: S4P-G1 (Smash 4 Link, Toon Link, Luigi, Diddy; the dash throw), R9-TABUU-A, R9-SSE-ENEMIES (six more pool kinds, the wave HUD), SHIRT-B-SM4SH (presentation) (2026-12-20).
// 0x2F8: TABUU-JOIN (R9-TABUU-B: Tabuu's arena, giant form, beams, defeat; every scaled enemy's travel at its model scale) (2026-12-20).
// 0x2F9: S4P-G2 (Peach, Sheik, Kirby, Meta Knight, Dedede, Bowser; the forward smash's cancel frame; Sm4shPad trig_prev), S4P-KIRBY (the copies' motions, scripts, params, articles; Sm4shChar copy_vl), SHIRT-DECAL (presentation) (2026-12-20).
// 0x2FA: R9-MELEE-ITEMS3 (Melee's party ball, Beam Sword, Home-Run Bat, the swing states, heavy items pushing apart) (2026-12-20).
// 0x2FB: S4P-G4 (Smash 4 Olimar's Pikmin, Bayonetta's up B and Bat Within, a new armor kind and Pikmin statuses) (2026-12-20).
// 0x2FC: R9-BRAWL-BASE (heavy-item walk, the Aura Sphere on the stage, the throw release, Miss_Foot; BrawlExt miss_step) (2026-12-20).
// 0x2FD: S4P-G3, S4P-FX, S4P-SOUND, S4P-PROPS (Smash 4: R.O.B., Wario's bike, Mechakoopa, the Paralyzer, ZSS, Bowser Jr.; effects, sounds, props) (2026-12-20).
// 0x2FE: R10-MELEE-ITEMS4 (Melee's Fan, Star Rod, Lip's Stick and its flower; item kinds 0x23..0x2A; item animation advance) (2026-12-20).
// 0x2FF: R10-SSB64-ITEMS2 (SSB64 swing items, shooters, the held-item drop on a hit), R10-U-CAM2 and R10-TABUU-FX (presentation) (2026-12-20).
// 0x300: R10-TABUU-ATK (the split copies' bursts, lines, enemy weapon damage scale), R10-U-CHARS (Villager's helmet), R10-U-INKLING2 (Roller end, air Splat Bomb release) (2026-12-20).
// 0x301: R11-MELEE-ITEMS5 (Melee's shooters), R11-SSB64-ITEMS3 (SSB64 heavy items, shells), R11-TABUU-AI (Tabuu's attack order and waits, the Comet, enemy float mul/div) (2026-12-20).
// 0x302: S4-ENTRY1 (Smash 4 entrances: Visibility body-hide, entrance props, part packs), PAUSE-CAM (the pause camera: MenuState grows), R12-MELEE-ITEMS6 (shells, Mr. Saturn, Freezie, landing on items) (2026-12-20).
// 0x303: S4P2-MACCORRIN (Little Mac's lunge, Corrin's leap), S4P2-MEGASHULK (Mega Man's walking buster), R12-SSB64-ITEMS4 (Bob-omb, Motion-Sensor Bomb, bumper, hammer, Starman) (2026-12-20).
// 0x304: R9-S4-ARTS4, R10-ULT-SIM, R10-BRAWL-SLOPES (Brawl slopes), R10-S4-LEFT (Olimar, Bayonetta), S4-ENTRY2/3 (Smash 4 entrances), SONG-ART (2026-12-20).
// 0x305: UI-JPTEXT (song titles and artists keep non-Latin text: the synced song text differs from older builds), UI-CSS (the stage select's tab in PartyState.page), UI-MISC, UI-AUDIO, UI-MENUART (2026-12-20).
// 0x306: WEEB-FIX3 (the wide rule's Melee neck from the parts table's NeckN: the head's joints, its hurtboxes and hit places carried, not stretched) (2026-12-20).
// 0x307: UI-SSSALL (the stage select offers every game's stages whatever the roster and opens on P1's game's tab: the synced stage pick and
//        PartyState.page follow other rules than older builds') (2026-12-20).
// 0x308: ULT-BLASTKO2 (Ultimate owns its KO on every side, GameModule.ko_own: a slow fall past the bottom is KO'd on the hip, some ticks later than the
//        stock rules' feet test, with the blast zone's SYS_DEAD) (2026-12-20).
// 0x309: TABUU-ORBS (Tabuu's SparkBit bits orbit on the attack's own drawn turns at twice their motion's radius: their blows' places differ; BrawlEnemyHb and
//        BrawlEnemyData layouts changed) (2026-12-21).
// 0x30A: the Tabuu fight at Intense (MatchRules.pve_level) (2026-12-21).
// 0x30B: UI-FIXES (the pause camera turns freely, the character select's hover holds its cell (CSS_HOVER_KEEP weighed the right way),
//        StageSelState.swipe: the synced menus step differently from older builds') (2026-12-21).
// 0x30C: STAGE-BRAWL-B (Green Hill's checkpoint post and background runners: new stage state and random draws); STAGE-SM4SH (Smash 4's stage list in the
//        content table) (2026-12-21).
// 0x30D: STAGE-STAND (SSB64's moving platforms move in the sim, their collision with the picture; Melee's split view of a stage runs its floors left to right; another
//        game's moving floor carries a fighter of a game without its own carry rule) (2026-12-21).
// 0x30E: STAGE-ULT (Ultimate's picks without Flat Zone X and Boxing Ring: the content table's stage list) (2026-12-21).
// 0x30F: HANENBOW (Hanenbow's creatures, rings and flower: new stage state and random draws; stage sound events numbered within a step) (2026-12-21).
// 0x310: MSTAND-MORE (tilting floors carry other games' fighters; Brawl lands on a rising floor); MBRAWL-BASE2 (the charged Aura Sphere's stage shape
//        grows with its scale); TRAILER-HEX (World.cycle and MatchDesc's stage cycle: a match changes stage on a schedule) (2026-12-21).
// 0x311: BRAWL-STAGE2 (a Brawl stage's own attacks hit fighters: Green Hill's spinning post; Lylat's background cycle in the stage state, cosmetic
//        draws) (2026-12-21).
// 0x312: XGAME-HITS (command grabs across games: Ultimate's special catches through the move's own statuses, its catch-only boxes on a fighter held
//        across games, Brawl's and Smash 4's special catch statuses; XHold.carry / hide, UltExt.xg_catch_vst / xg_star, BrawlExt.xg_special,
//        Sm4shExt.xg_special; Entity.game_ext 6656 -> 6720) (2026-12-21).
// 0x313: PT1221-SHARED (Peach's float flag cleared on landing; Terry's and Kazuya's opponent side every ground status, Terry's turn redirect; air special
//        locks cleared on the ground) (2026-12-21).
// 0x314: MU-FXB (the hydrant's water hitbox carries a no-hit-effect flag bit in the sim state: checksums differ) (2026-12-21).
// 0x315: PT1221-JOKBANJO (Joker's curse ends by the move's own length, Banjo's Rear Egg bursts on contact; new UltExt / UltArticle fields) (2026-12-21).
// 0x316: PT1221-ISASTEVE (Isabelle's Lloid flight and rod catch; Steve's stuck-status redirect, tower block order, grab box and limb-swing hurtboxes) (2026-12-21).
// 0x317: PT1221-INKKROOL (the Ptooie ball's hitbox flags, K. Rool's suction swallow, Inkling's side special turn) (2026-12-21).
// 0x318: XGAME-HITS2 (counters take other games' hits (Brawl, Smash 4, Ultimate); Melee's reflector and absorber meet other games' shots
//        (XgRules.test_reflect); Brawl's weapons hit other games' fighters; Ultimate's shots turn back off another game's reflector; Melee's
//        thrown items' speed term across games; Brawl's and Smash 4's bombs touch other games' bodies; a throw under way stops the
//        cross-game grab timer; Smash 4's back hits' direction across games) (2026-12-21).
// 0x319: PT1221-BYMINSEPH (Byleth's and Min Min's tether hang, Failnaught's full-charge motion, Min Min's arm partial drop (UltExt part_rm_change, in rb_move_end's padding), Sephiroth's wing off by default) (2026-12-21).
// 0x31A: FUZZ-NEW (Melee Kirby's and Jigglypuff's hand poses for a held item; SSB64's Star Rod spark draws its cosmetic number with no
//        effect sink too; Smash 4's walking Bob-omb turns at a floor's end and falls off one, a rolling heavy item falls off; Ultimate's
//        cross-game special catch cut falls back to Wait or Fall for a fighter without CATCH_CUT) (2026-12-21).
// 0x31B: FUZZ-RERUN (Smash 4's is_touch, held grabber, split wake release, MSC follow-ups; Ultimate's ledge contacts, K. Rool's spit, the shield-break
//        top KO, Donkey Kong's cargo clamp; Melee's grab-break launch; Brawl's Belay break) (2026-12-21).
// 0x31C: FUZZ-FIX-A (Smash 4: Dedede's instance int 0x85 at -1, StopWall, Bayonetta's Bullet Climax end rate, Donkey Kong's Super Lift; Brawl:
//        Delfino's stop carries no one on its first tick, a cross-game special catch ends when the victim's game lets go) (2026-12-21).
// 0x31D: FUZZ-FIX-B (SSB64's Boomerang reflected by another game's fighter; Melee's victim of another game's no-hitlag hit keeps its hitlag;
//        Ultimate's rebound on the hand port for a fighter overriding its pre, Min Min's spiral power-up and Yoshi's kinetic resume natives,
//        Shulk's Monado Arts menu closed while held or hit; Bat Within met by another game's attacker;
//        Melee's Arwing laser turns on a reflect) (2026-12-21).
// 0x31E: ZSS-PARALYZER (Smash 4's bone world matrices chained parents first: Zero Suit Samus's Paralyzer cylinders, Robin's, Ryu's and
//        Mega Lucario's joint listed before its parent no longer read an unwritten matrix) (2026-12-22).
// 0x31F: XENG-FIX (an SSB64 fighter held by another game's fighter is in CapturePulled, its captured pose, for the hold: CaptureWait
//        has no motion of its own and left it in its Wait) (2026-12-22).
// 0x320: SSE-CAM (the Subspace Army always on Brawl's Final Destination: party_weird_stage, a session-setup rule every peer computes).
// 0x321: VICTORY-UI (the day theme's match end, VTE_DAY: no wireframe, the victory lap at a third of the pace through the whole GAME! window,
//        a hard cut into the results on the engine's tick; FsState.end_kind's new value; the window and the results' tick unchanged) (2026-12-22).
// 0x322: CSS-MULTI (data/css/layout.toml: the five-game set's `center = 0` moves the synced lattice's slots) (2026-12-22).
// 0x323: SM4-LUIGICHAR (Smash 4 Luigi's Green Missile misfire flies at its own speeds and turns on a backward side B; Charizard's Flamethrower
//        makes its flames and burns its fuel) (2026-12-22; 0x322 was taken on release meanwhile).
// 0x324: SM4-AUDIO (a Smash 4 blast KO draws the cosmetic stream for its scream (script_220's odds); Sm4shExt's launch sound fields;
//        a KO by the match's rules enters Dead in mode 0) (2026-12-22).
// 0x325: MUSIC-POOL (a match's music drawn from the stage's pool for the room's day / night, party_music_pick on the synced seed; the
//        content table v23 carries each stage's and each theme stage song's weight and modes; the picks bytes' 0x20 music section)
//        (2026-12-22).
// 0x326: STEVE (Ultimate Steve: his first crafting table comes as his entry ends, not 240 frames later; his own strikes and his articles' leave it whole;
//        the crafting panel's effect handle is the 31-bit hash the status code keeps) (2026-12-22; 0x322 was taken on release by CSS-MULTI).
// 0x327: MUSIC-CLEAN (a stage's music pool is the same under every theme: every library song with `stages` offered by every theme in
//        the library's order, a theme's `songs`, featured `tracks` and [[song]] `stages` / pool keys ignored; the content table v24
//        drops the featured stages' tracks) (2026-12-22).
// 0x328: FUZZ-HNH (Half n Half's holds across the seam: one game's two bodies on a split's two sides are the boundary's pair at the capture,
//        the throw and the partner lookups of every game (entity_peer, not the game alone); a split's free hold slots no longer lock entity 0;
//        Brawl and Melee Donkey Kong's cargo holds another game's fighter and is cut when the boundary lets go; Brawl Bowser's Flying Slam
//        landing throws another game's fighter; a split's second stage of one game keeps the first's data (match_assets_more_data); Steve's
//        rod on another game's fighter measures its position) (2026-12-22; 0x327 was taken on release by MUSIC-CLEAN).
// 0x32B: RF-GAMES (SSB64 reads the mode rules rule.act.* (an act-out frame per state kind, ssb64_act_window / ssb64_act_cancel) and
//        rule.kb.mul (before the knockback cap), and Turbo-always (rules.turbo bit 4) lets any attack be cancelled: the rhythm fight on
//        SSB64; all at their defaults off, so a plain SSB64 match is unchanged) (2026-12-23).
// 0x330 (0x32A on its branch): HNH-FIX-B (Half n Half: Ultimate Steve's swing, mining, building and redstone overlays are an attack / special for the split, not
//        the movement status they ride; a hold across games keeps the catch's facing, a carry alone turns with its carrier; an out player's
//        dormant body leaves with its articles) (2026-12-23).
// 0x331 (0x32C on its branch): MUSIC-SIMPLE (a match's music: the stage's game music by the game's odds, at night a synced coin between that and one song of
//        the content folder's night playlist (playlist.toml); the content table v25 carries each theme's playlist and each stage's track
//        shares in place of the pool's stage songs, weights and modes; the picks bytes' 0x40 section, the 0x20 one refused) (2026-12-23).
// 0x332 (0x32E on its branch): RF-SM4 (Smash 4 reads the mode rules rule.act.* (sm4sh_act_window / sm4sh_act_cancel, before the status's main) and rule.kb.mul,
//        and Turbo-always (rules.turbo bit 4) lets a common normal be cancelled: the rhythm fight on Smash 4; all at their defaults off, so a
//        plain Smash 4 match is unchanged) (2026-12-23).
// 0x333 (0x32D on its branch): RF-BRAWL (Brawl reads the mode rules rule.act.* (an act-out frame per status kind: on a fresh input the situation's standard
//        interrupt groups for that frame's transition check, brawl_act_window), rule.kb.mul (before the knockback cap) and Turbo-always
//        (rules.turbo bit 4: the common normals): the rhythm fight on Brawl; all at their defaults off, so a plain Brawl match is unchanged) (2026-12-23).
// 0x334 (0x32F on its branch): RF-ULT (Ultimate reads the mode rules rule.act.* (ult_act_window / ult_act_cancel, before the status's main) and rule.kb.mul
//        (before the knockback's reaction_max), and Turbo-always (rules.turbo bit 4) lets a common normal be cancelled: the rhythm fight on
//        Ultimate; all at their defaults off, so a plain Ultimate match is unchanged) (2026-12-23).
// 0x336: HNH-FIX-C (an SSB64 twin's joints placed where it stands on a Half n Half wake, so effects on the swap tick start at
//        its feet) (2026-12-23).
// 0x337 (0x335 on its branch): HNH-SPAWN (Half n Half: every body starts and revives on its own half's ground, split_revival_point
//        in all five games' revival code; a swap's move over SPLIT_SWAP_VMAX is a teleport, not a speed; no swap into the other
//        half's blast zone; the line's middle from the two stages' start points) (2026-12-23).
// 0x338: FT-NOTES (the 2026-12-23 playtest's notes: Smash 4 Roy's Dancing Blade drops a dash's speed, Ike's Aether dive and air rise,
//        the SpecialAir* motion kinds named from their ground files (Ike, Kirby, Ness, Jigglypuff, Mega Man, Wario, Wii Fit Trainer),
//        Pac-Man's dot handles; Ultimate Pac-Man's Power Pellet steered by the stick and stopped at its dot) (2026-12-23).
// 0x339 (0x338 on its branch): STAGE-ULT (Ultimate's stage collision: Fountain of Dreams' main body's zero lvd normals take the geometric normal (its floor was a
//        ceiling); Kalos's Fire / Water / Steel / Dragon rooms' collisions and Kongo Falls' two log footholds off at rest) (2026-12-23).
// 0x33A: TRAILER-F (Smash 4 Bayonetta's Witch Time triggered by a fighter of another game: its hitbox met through the cross-game
//        boundary (xg_meets_sphere), the slow kept in Fighter.xslow and its Act, Move, Collide and Grab run only on the ticks that
//        complete one of its frames; Fighter layout changed) (2026-12-23).
// 0x33B (0x33A on its branch): STEVE-PISTON (Ultimate Steve's forward / up throw piston: a scripted weapon whose box hits the held fighter for 3 and a bystander, its stop holding
//        the throw; a thrown tumble's DI event shows the launch's head start) (2026-12-23).
// 0x33C: NET-DROP (gaps: the pause screen, the countdown and the room's drop timeout; the HELLO carries the host's drop_s, the "still here"
//        datagram its state (busy, loading, counting down); a peer retired by the others closes) (2026-12-24).
// 0x33D: MLG-KOCAM (the MLG rewind's opening: no intro before the freeze, so FsState.closeup_rw, the hold, is MLG_RW_INTRO (28) ticks shorter; the decision's
//        World tick, stats and kill log unchanged) (2026-12-24).
// 0x33E: Half n Half: a player's first pick is always the left stage's (side A) body and the second the right's; a player starting on side B
//        starts as its second pick (fsession.c) (2026-12-24).
// 0x33F (0x33D on its branch): BAYO-FX (Bayonetta's Witch Time effects and sounds in Smash 4 and Ultimate, Sm4shExt's wt_fx fields; Smash 4: a weapon's box
//        triggers Witch Time; Ultimate: a fighter of another game triggers it) (2026-12-24).
// 0x340: a Smash 4 KO takes one stock (GameModule.ko on Dead's first frame: a star or screen KO held Dead and took a stock a tick); a match with no
//        victory screen of today's (by day no day scene, by night no live winner) goes straight back to the character select (fsession.c open_results) (2026-12-24).
// 0x341: Ultimate's finish camera (the final blow's close-up, VTC_ULT) is off: no Ultimate match end holds for it (vtrans.c) (2026-12-24).
// 0x342: DIDDY-FREEZE: a CPU held still against a wall in the air (a wall cling) jumps off it after a moment (cpu.c); CpuBrain.held, from its
//        padding (2026-12-24).
// 0x343: YOSHI-XEGG: Egg Lay across games (sm_xhit.c xg_egg, XgRules.egg: each Yoshi lays another game's fighter, which its own game puts in its
//        own egg); UltExt.xg_egg from its padding (2026-12-24).
// 0x344: FALCON-DIVE: Brawl's clings (Falcon's and Ganondorf's Dive, Diddy's Monkey Flip) on another game's fighter: the grabber moves onto
//        the victim's hold anchor (xg_hold_anchor_at) and the victim stays put (brawl_xg_hold_point false while clinging) (2026-12-26).
// 0x345: MISSING-DATA: a ready frame's cy 1 in LOADING says the match can't load on that machine (its game's files can't be read, a
//        damaged cache entry): RoomState.load_cant (from its padding), and the room goes back to the character select, still locked, once
//        the barrier closes; every match that loads runs as before (2026-12-26).
// 0x346: VILLAGER-ART: Smash 4 Villager's Balloon Trip makes its balloons and helmet (two entities riding his ThrowN, one his HeadN; the
//        balloons let go at the landing draw two numbers each from the gameplay RNG) (2026-12-27).
// 0x347: GW-FACING: Smash 4's PostureModule facing-from-stick (sys 0x14 selector 5) ignores a stick inside +-0.125 (Mr. Game & Watch's Oil Panic no
//        longer turns on a resting stick); VIS_SET_DEFAULT / VIS_RESET_DEFAULT set the model changers (picture state only) (2026-12-28).
// 0x348: ENTRY-OLD + S4-ENTRY: SSB64's stock rules leave an entering fighter's ghost alone (Captain Falcon lost a stock on his first Appear
//        tick); Smash 4's Luma idle motions loop instead of stopping on their last frame (claim sm4sh.tico.loops) (2026-12-28).
// 0x349: S4-SPECIALS-A: Smash 4 approximate specials run their status's line 8 (Falco's Fire Bird stores its aim there) and an approximate
//        special's kinetic type 0xD runs as itself when its status has turned the stop energy on (the Fire Bird's rush) (2026-12-28).
// 0x34A: S4-SPECIALS-B: Smash 4 Sonic's Spring Jump once per air time (the other specials and the air jump shut until a landing); Bowser Jr.'s
//        kart sound scripts run on his article thread (2026-12-28).
// 0x34B: ULT-ENTRY-PROPS + ULT-ENTRY-FX: Ultimate's live entrance props: Isabelle's office, Steve's stone blocks, Greninja's Poke Ball, Pac-Man's
//        2D card, Dr. Mario's pill stack and Palutena's gate made; Rosalina's second, model-only Luma no longer made (ult_article_entry_defs.inc) (2026-12-28).
// 0x34C: BRAWL-LUIGI: Brawl animation flag 0x10 keeps the bones under HipN at the model's own translations (Luigi's Mario-keyed jumps,
//        falls and damage motions: his hurtboxes, nose included, at his own lengths) (2026-12-28).
// 0x34D: ULT-MOVES: Ultimate's sv_kinetic_energy::friction_off keeps the energy's brake (Link's, Young Link's and Toon Link's down air
//        landing brakes by ground_brake instead of sliding at the air speed; claim ult.kinetic.friction-off) (2026-12-28).
// 0x34E: R2-S4-ARTICLES: Smash 4 Mario's F.L.U.D.D. water is made (its shots, flight, push on the ground and in the air) and his shot's push back;
//        the pump's motion kept for its effect scripts (2026-12-28).
// 0x34F: PIT-ARROW + ORBITARS: Pit's and Dark Pit's down special reflects (claim sm4sh.pit.orbitar-reflect); Smash 4 Pit's and Dark Pit's Palutena Arrow starts 13.9 ahead of him and flies at 3.5667 / 3.7625 a tick, as Cemu's
//        recording does (it was 8 ahead and 4 a tick) (claim sm4sh.pit.arrow-flight) (2026-12-28).
// 0x350: R2-S4-YOSHIZELDA: Yoshi's Egg Roll (hop, roll, edge, air bounce) and the ground Yoshi Bomb's rise and drop run as the game's; Zelda's Farore's Wind
//        (vanish, reappearance, the air start) too; sys 0x3E 0x16 is bound (2026-12-28; the lead renumbers at the merge).
// 0x351: R2-S4-SPECIALS: Smash 4 sys 0xC 6 turns the body (RotN) and Fox's / Falco's up special leans along the flight, its boxes and hurtboxes with
//        it; their end's change_motion honours its own 6 blend frames; Sm4shExt layout changed (2026-12-28).
// 0x34C: R2-S4-SPECIALS: Smash 4 Falco's Blaster shot at 3.8 a tick (kind 31, its place and life); Wario's Bike wheelie (stick up in the drive)
//        (2026-12-28).
// 0x352: CEMU-AUDIO: a Smash 4 script's Loop_Rest the frame test released waits for the next wrap if it comes round again in the same update
//        (Toon Link's full draw plays Special_N02 once a pass, not to the script's iteration guard; claim sm4sh.acmd.loop-rest-once) (2026-12-28;
//        the lead renumbers at the merge).
// 0x353: R2-S4-TOONGW: Smash 4's wait_loop wrap runs once a tick per thread (Toon Link's bow loop played its sound 255 times a pass); Mr. Game & Watch's Parachute falls at 0.62
//        (claims sm4sh.acmd.wait-loop-once, sm4sh.gamewatch.parachute-fall) (2026-12-28).
// 0x354: R3-S4-VILLAGER: Smash 4 Villager's Timber tree takes hits and falls (sm4sh_hit.c, sm4sh_weapon.c, sm4sh_match.c) (2026-12-28).
// 0x355: R3-S4-PIT: Smash 4 Pit's and Dark Pit's Guardian Orbitars and arrow (sm4sh_damage.c, sm4sh_hit.c, sm4sh_weapon.c) (2026-12-28).
// 0x356: R3-S4-YOSHIZELDA: Smash 4 Yoshi's own guard statuses (the Guard motion, the 11-frame minimum hold, the shield's size kept at his param:
//        claim sm4sh.yoshi.guard-egg); Yoshi Bomb's drop sets its frame without restarting its scripts (sm4sh.yoshi.bomb-set-frame) (2026-12-28; the lead
//        renumbers at the merge).
// 0x357: R4-S4-LOOPS: Smash 4's is_end answers 0 at a looping motion's wrap; Wait1 .. 5, SquatWait1, DamageElec and a few specials hold at their end
//        (claims sm4sh.msc.is-end-loop, sm4sh.motion.hold-end); Loop_Rest waits for the reported wrap (sm4sh.acmd.loop-rest-once); the sound script
//        steps after the status main (sm4sh.audio.script-after-main); Toon Link's full-draw sound; weapons' unk_5FC8FA49 plays nothing, weapon boxes keep
//        their hit sound, fire / electric hits add their damage tone, footsteps unflipped (sound events only) (2026-12-28; the lead renumbers at the merge).
// 0x358: R3-ULT-LOOKS: Olimar's Pikmin out of the entrance's pull turn round only when their queue place is behind them, walk straight on when it is ahead,
//        wait when on it, and turn round on their place before waiting facing him (claim ult.pikmin.pull-land-turn) (2026-12-28; the lead renumbers at the merge).
// 0x359: R4-S4-TOONGW: Smash 4 Mr. Game & Watch's motion changes don't blend (his walk into his idle; claim sm4sh.gamewatch.no-blend) (2026-12-28; the lead
//        renumbers at the merge).
// 0x35A: R5-SND-OLD: Smash 4 sounds from the game's own code (Pac-Man's fruit cycle, Charizard's roar and rock, Wario's bike's start and its
//        is-playing test); a partial motion runs its sound script on entity script thread 5 (Villager's watering can); the felled tree counts its
//        trunk motion's starts in its status int 2 (claims sm4sh.pacman.fruit-sound, sm4sh.lizardon.flame-sound, sm4sh.wario.bike-sounds,
//        sm4sh.murabito.tree-chop) (2026-12-28; the lead renumbers at the merge).
// 0x35B: PT-S4-STATE: Smash 4's approximate ground specials out of a dash start at rest (Mario's Cape, Kirby's Hammer; claim
//        sm4sh.kinetic.special-ground-dash-stop) (2026-12-28; the lead renumbers at the merge).
// 0x35C: R5-S4-MOVES: Smash 4's rapid jab rebound and twice-a-tick loop check, a fighter's own stop holds its command lives, looping ground scripts stop
//        plainly, relative waits after absolute ones drop their overshoot, MSC scripts opening on a relative wait lead the motion, Fire Bird's hold
//        turns at once, Wario follows his bike's wheelie on its tick, Mr. Game & Watch's Rescue and Parachute articles (2026-12-28; the lead renumbers
//        at the merge).
// 0x35D: EXT-GETUP: Melee's get-up attack (DownAttackU / DownAttackD, out of DownBound and DownWait), and the jab reset
//        (DownDamage) lifting the fighter with Damage's physics and landing it back instead of floating into Fall
//        (2026-12-28; the lead renumbers at the merge).
// 0x35E: EXT-THROW-OLD: Melee's Kirby up throw keeps both fighters out of the blast zones (x2219_b2) and the stock rules leave the top's
//        KO to the game (x2222_b3 for the frozen and Jigglypuff's shield break); an airborne throw's landing runs its animation callback and
//        steps the thrown fighter (claims melee.throw.kirby-hi-no-blast, melee.throw.aerial-landing) (2026-12-28; the lead renumbers at the merge).
// 0x35F: EXT-THROW-NEW: Smash 4's carrying throws run the common ThrowKirby status (Kirby's forward, back and up throws, Meta Knight's and Charizard's
//        up throws leave the ground with the victim; claim sm4sh.throw.kirby-status), the top of the blast zone kills only a fighter flung up by a hit
//        (claim sm4sh.dead.up-damage) (2026-12-28; the lead renumbers at the merge).
// 0x360: EXT-SHIELDGRAB: Ultimate's attack press with the guard button held is the grab command (shield + A grabs out of a guard, from Wait,
//        out of a dash, Samus's air lasso in the air; claim ult.input.shield-attack-catch) (2026-12-28; the lead renumbers at the merge).
// 0x361: EXT-LEDGE: Ultimate's status pres set their ledge check kind (K. Rool's Propellerpack catches the ledge on the way up), a status-set gravity
//        limit cuts a faster fall, and the super jump's climb turns toward the stick for every fighter (2026-12-28; the lead renumbers at the merge).
// 0x362: R4-LUMA: Rosalina's Luma's follow place: Smash 4's floats 6.7 in front and 5.4 up by the follow law it now shares with Ultimate's
//        (sm_companion_follow_law; Sm4shExt grows its follow fields), its drop, shield, turn clip and entrance path; Ultimate's entrance path, crouch,
//        shield, turn and turn dash (sm4sh_tico.c, ult_tico.c) (2026-12-28; the lead renumbers at the merge).
// 0x363: R4-S4-VILLAGER: Smash 4 Villager's felled tree (its fall, bound and lying, the wood item, hits on articles made general), the stop-change
//        creep, Balloon Trip's flap (y only), the balloons' status 2 and count, the slingshot's held shot (2026-12-28; the lead renumbers at the merge).
// 0x364: R4-S4-PIT: Smash 4 Pit's arrow by its charge (vl group 19), the orbitars' break end, rapid-jab drain and reflect life; flinchless
//        weight-set pushes' weight term; RunBrake's speed without the push; weapons' hit-sound types (2026-12-28; the lead renumbers at the merge).
// 0x365: R6-S4-UPB: Smash 4's up specials started in the air: the stick's diagonal up gives the up special, the turnaround keeps the speed, the
//        super jump's air types (0x41 / 0x42) and its climb's turn, the teleports' start and travel turn, a status's cliff check off / set this tick
//        (2026-12-28; the lead renumbers at the merge).
// 0x366: R6-S4-FOXPIKA: Smash 4 Pikachu's Thunder Jolt is the game's two balls (the air one falling at 58 degrees, the one that runs along the stage;
//        claims sm4sh.pikachu.jolt-*), Fox's / Falco's / Pit's side taunt plays its side-less animation (claim sm4sh.anim.appeal-stage-group)
//        (2026-12-28; the lead renumbers at the merge; release is at 0x364).
// 0x367: R6-S4-DKKIRBY: Smash 4's dash into a forward smash or side special drops the control energy's x (Donkey Kong's Headbutt from a dash),
//        a special's air kinetic set again each tick keeps its motion step (his air Headbutt), GroundModule::is_touch's floor and ceiling bits,
//        Kirby's Hammer Flip motions (2026-12-28; the lead renumbers at the merge).
// 0x368: R6-S4-YOSHI: Smash 4 Yoshi: the air Yoshi Bomb drops on to the floor, each air Egg Throw rises half the last and makes its own egg,
//        the Egg Roll turns round by the stick and stops a tick at the floor's end on a short pass, the air roll keeps a slower speed, a hit on
//        Egg Lay's egg deals 0.66 and shortens it, sound scripts' IS_RANDOM is one in n (2026-12-28; the lead renumbers at the merge).
// 0x369: R7-S4-LANDSPEC: Smash 4 specials landed in: an inherited motion's script catch-up keeps its wait debt, the inherit keeps the charge's
//        transient sound, MotionModule 0xB reads 0 on a status's first tick; Sheik's, Zero Suit Samus's and Diddy Kong's specials once per air
//        time (G35); Brawl Zero Suit Samus's Flip Jump once a flight (2026-12-28; the lead renumbers at the merge).
// 0x36A: R7-S4-NESSLUCAS: Smash 4 Ness's up / down smash yo-yo (a joint-rider article on his ThrowN, its boxes and launch direction), a
//        freezing hit's Ice / IceJump (PK Freeze; air frames counted through its stop), PK Freeze gone on its hit (2026-12-28; the lead
//        renumbers at the merge).
// 0x36B: R7-S4-PEACHZELDA: Smash 4's Peach cycles her forward smash's weapon (club, racket, pan; claim sm4sh.peach.fsmash-cycle), Sheik's Burst
//        Grenade is made, thrown, pulled and bursts (claim sm4sh.sheik.grenade) and her ground side special stands still (sm4sh.sheik.grenade-stand)
//        (2026-12-28; the lead renumbers at the merge).
// 0x36C: R7-S4-OLIDIDDY: Smash 4 Diddy's Rocketbarrel charged in the air (the 0.5 hop, half gravity); Olimar's latched Pikmin knocked off by
//        others' hitboxes and placed on the victim's body, waiting out the victim's own hit's stop; the Pikmin's follow starts, walks back and
//        turns and their waits; a smash's charge held through a stop (2026-12-28; the lead renumbers at the merge).
// 0x36D: R7-S4-ROBTOON: Smash 4's R.O.B.: Arm Rotor's upper-body spin (his hurtboxes and arm boxes), the Gyro's fire motion and the Gyro item
//        it makes (2026-12-29; the lead renumbers at the merge).
// 0x36E: R6-S4-SAMUS: Smash 4 Samus's Screw Attack from the ground leaves the floor on frame 5 with the climb the ground frames held back (claim
//        sm4sh.samus.screw-liftoff), her Charge Shot's held ball carries the charge (claim sm4sh.samus.cshot-glow), the air grab's beam is a
//        counted prop (article 9) (2026-12-28; the lead renumbers at the merge).
// 0x36F: a Smash 4 weapon another game's fighter reflected reads no Smash 4 fields from it (sm4sh_fp: size 1, the rest 0), and Pikachu's
//        Thunder Jolt reflected that way keeps running on the stage (xgame_defend crashed on brawl:wolf) (2026-12-29).
// 0x370: R7-S4-PACMEGA: Smash 4: other fighters bounce on Pac-Man's trampoline (0xC9 / 0xCA, then Fall), his hydrant's water asks its
//        code effects (2026-12-28; the lead renumbers at the merge).
// 0x371: R7-S4-DUCKSHULK: Smash 4 Duck Hunt's second side press shoots the clay (claim sm4sh.duckhunt.clay-side-press), the gunman's sprite and
//        the can's spin kept by the sim (presentation fields); Shulk's ground Air Slash rises (claim sm4sh.shulk.hi-ground-rise) and the Monado
//        Arts sounds; Greninja's Shadow Sneak keeps its status lengths (2026-12-28; the lead renumbers at the merge).
// 0x372: R7-S4-COUNTER: Smash 4's counters (Ike, Palutena, Greninja's Substitute, Shulk's Vision and its slow), Falco's Reflector on its joint,
//        PSI Magnet's absorb end, hum, heal sound and effects, the capes' reverse hit (turn, hold, push; Sm4shExt grows reverse_turn)
//        (2026-12-28; the lead renumbers at the merge).
// 0x373: R7-S4-THROWS: Smash 4 throws: the thrown fighter let go with its HipN on ThrowN (claim sm4sh.grab.throw-release-hip), Throw_Specifier's
//        FacingRestrict 4 (claim sm4sh.hit.throw-lr), R.O.B.'s up-throw lift, Mewtwo's forward-throw Shadow Balls, Falco's throw lasers, rate-1 throws, Dr. Mario's throw damage
//        (2026-12-29; the lead renumbers at the merge).
// 0x374: R7-S4-VICTIM: Smash 4's victim states: sleep (FuraSleep*), bury (Bury / BuryWait / BuryJump), the sleep / bury / paralyze boxes'
//        weight 100, the flower's damage over time, the paralysis length by knockback; Sm4shExt grew (2026-12-29; the lead renumbers at the merge).
// 0x375: R7-S4-INPUT: the 2026-12-28 playtest's input and fall notes: Smash 4's Turn into a due dash and RunBrake's teeter, the air Falcon Dive
//        without gravity and the Falcon Kick's end on the stop energy, Bayonetta's twist jump back / air up-diagonal commands / air Afterburner
//        Kick on its motion, Peach's float from the ground again and her air back and up turnip throws; Brawl Peach's float-used bit cleared on landing.
// 0x376: R7-MATCH: the idle animations as the games pick them: Smash 4 draws over the fighter's own table (fighter_param_vl group 1) at
//        Wait1's end, and Smash 4 and Ultimate go back to the plain wait after a variant (claims sm4sh.rng.wait-motion,
//        ult.rng.wait-after-variant) (2026-12-29; the lead renumbers at the merge).
// 0x377: CSS-CURSOR: the select screen's cursor slows over its own Mii's loadout boxes (CssTune.mii_slow, 0.5; ui/css.c mii_over)
//        (2026-12-29; the lead renumbers at the merge).
// 0x379: R7-S4-GW: Smash 4 Mr. Game & Watch's Parachute and bucket end only by their own mains, their motions wrap, the Parachute's head
//        and hands after the init's air Fall (claim sm4sh.gamewatch.own-end) (2026-12-29; the lead renumbers at the merge).
// 0x37A: R7-S4-MEWMARTH: Smash 4 Mewtwo's Shadow Ball ported (held on the hand's path, the charge's speed / boxes / life, the weave, his push back,
//        the blast zone), Dancing Blade's third and fourth slashes moving by their motion (Marth, Lucina) and a new dance after a dropped chain,
//        Falco's ground Blaster shot from his gun; Sm4shWeaponDef grew (2026-12-29; the lead renumbers at the merge).
// 0x37B: R7-S4-FALCJIGG: Smash 4 Jigglypuff's Rollout spin, roll carry and air fall, her air Pound's lunge (Sm4shMscWork grew), the ground
//        TransN y kept in the pose (Bowser's up smash), a KO ending a capture hold, Jigglypuff's air SpecialAirN animation (2026-12-29).
// 0x37C: R7-S4-ZARDLUC: Smash 4 Charizard's Flare Blitz (the recoil, the blown-back status and its blast, the landing's slide) and
//        Lucario's Force Palm blast (articles of kind S4ART_BLAST), self-damage (claims sm4sh.lizardon.blitz-recoil, sm4sh.lucario.force-palm-blast)
//        (2026-12-29; the lead renumbers at the merge).
// 0x37D: R7-S4-WFTPALU: Smash 4 Robin's Arcfire turns into the pillar on the fighter it hits (claim sm4sh.reflet.arcfire-hit), his thrown sword's
//        tick count for its spin, Palutena hidden through Warp, each status-script effect request its own handle (claim
//        sm4sh.fx.msc-handle-per-request) (2026-12-29; the lead renumbers at the merge).
// 0x37E: R7-S4-SONICROSA: Smash 4 Sonic's Spin Dash turn, hop steering and jump, Spin Charge's mash and release, the spring bounce
//        (status 0xCA), the status floats 8 .. 31 cleared by init_settings; Rosalina's Launch Star kinetics and the Luma's attack restart;
//        Sm4shMscWork grew (2026-12-29; the lead renumbers at the merge).
// 0x37F: R8-S4-GRENINJA: Smash 4 Greninja's Water Shuriken as an MSC article (charge, shot by its length, the full one's multi-hit) and Shadow
//        Sneak's ground hold (the strike at B's release, the travel by the hold, the teleport); the shuriken's generate and shot ticks (2026-12-29;
//        the lead renumbers at the merge).
// 0x380: R8-S4-PACFRUIT: Pac-Man's Bonus Fruit as Smash 4 items (his hold's natives make, hold, throw and put away the fruit; flights,
//        bounces, boxes, hits, pickup by others; claims sm4sh.pacman.fruit-*); a thrown fruit's knockback leaves out the thrown item's 0.8
//        (2026-12-29; the lead renumbers at the merge).
// 0x381: R8-S4-ITEMFX: Smash 4's Banana Peel (Diddy Kong's down special: the peel item, Slip / SlipDamage, its pick-up), R.O.B.'s lying Gyro
//        as a match item (its box, pick-up, throw, loss), the ground flinch's hitstun cancel, Sheik's grenade wire and the items' effect clock
//        (2026-12-29; the lead renumbers at the merge).
// 0x382: R8-S4-MOVEFIX: Smash 4's motion energy after the MSC resets it steps from TransN 0, and a speed the MSC sets is kept with the next
//        steps added (Shulk's second Air Slash; claim sm4sh.kinetic.motion-code-reset; Sm4shEnergy grows mflags) (2026-12-29; the lead renumbers
//        at the merge).
// 0x383: CSS-PICKS: the select screen's picked music (data/picks.toml `tracks`; FRONTEND §3.12 "Picked tracks on the select screen"):
//        the host's picks carry them with their copies in the other games (picks_encode | 0x08, NP_PICKS_CHUNKS 4 -> 24), the
//        content table v26 (SessionContent.css_picks), party_css_pick's draw (2026-12-29; the lead renumbers at the merge).
// 0x384: R7-S4-FXMODEL: Smash 4's smash charges pose the fighter (and its hurtboxes) by the *Charge clips instead of the start motion's
//        frozen frame (claim sm4sh.smash.hold-motion corrected; sm4sh_skel.c sm4sh_pose_local) (2026-12-29; the lead renumbers at the merge).
// 0x385: R7-S4-MINIFIX: Smash 4 Villager's Pocket stays empty after a release (the release's 0x3F0 stores nothing), so a later B opens it again;
//        his axe stays through Timber's chop hit (0x173 -> 0x174 keeps the model changers); the Luma's FollowWaitTurn after a turn
//        (claim sm4sh.tico.wait-turn) (2026-12-29; the lead renumbers at the merge).
// 0x386: R8-S4-THROWAFTER: Smash 4's throws: the launch's hitlag by Throw_Specifier's words 9 / 14, the script boxes' stops in a throw, the thrown
//        fighter held in ThrowN's orientation, ThrowKirby's floor contact, the Mii Gunner's throw shots (claims sm4sh.throw.hitlag,
//        sm4sh.grab.throw-hit-stop, sm4sh.grab.thrown-link; Sm4shExt grows throw_nolag / throw_hitlag) (2026-12-29; the lead renumbers at the merge).
// 0x387: R8-S4-REFLECT: Smash 4 Ness's bat and Lucas's stick reflect in forward smash (claim sm4sh.pk.bat-reflector), a reflected
//        weapon's hit in its spawner's stale queue and the hitting use's own entries taking no place (claim sm4sh.stale.reflected-spawner)
//        (2026-12-29; the lead renumbers at the merge).
// 0x388: R9-S4-PIKMIN: Smash 4: Olimar's Pikmin line trails him in the air, falls off edges and jumps back, starts on the follow state's
//        delay, and is not made anew at his rebirth; Sm4shExt and Sm4shWeaponExt layouts changed (2026-12-29; the lead renumbers at the merge).
// 0x389: R9-S4-ITEMPICK: Smash 4's item past the blast line takes its lost state for a tick before it goes, and an item's lost motion runs
//        its sound thread from frame -1 (claim sm4sh.fx.item-lost-poof) (2026-12-29; the lead renumbers at the merge).
// 0x38A: R7-S4-CLOUDCORBAYO: Smash 4: Cloud's Limit buffs (vl group 16), gauge handle let go, the Blade Beam's wave article and Cross Slash
//        standing still; Corrin's Dragon Lunge sticking to floors and walls; Bayonetta's Climax hold loop, Climax shots and rapid jab speed;
//        Sm4shWeaponExt (limb_lag) and Sm4shMscWork (lunge_x) layouts changed (2026-12-29; the lead renumbers at the merge).
// 0x38B: MATCH-PICKS: the games' picked tracks move from the select screen to the match: by day a coin between the stage's game music
//        and its game's picks (PARTY_TRACK_PICK; party_music_pick's day side), the select screen's draw gone; content table v27
//        (SessionCssTrack.list) (2026-12-29; the lead renumbers at the merge).
// 0x38C: R10-S4-EDGESLIDE: Smash 4: a damage slide runs off a floor's end from 0.9 a frame (was 1.0); LandingFallSpecial stops at it;
//        a Walk with the stick held leaves it as the Run does; FallSpecial's drift scaled by instance float 1; LandingAttackAir carries
//        the landing's speed without its TransN (2026-12-29; the lead renumbers at the merge).
// 0x38D: ULT-STUN: Ultimate's enable_transition_term_group_ex on a single term lifts its forbid and turns it on only if it is on underneath (UltExt.term_masked; a tumble's air dodge waits for
//        damage_fly_escape_frame, claim ult.damage.hitstun-cancel), and an SDI flick up in a floor flinch's stop keeps the victim on the floor
//        (claim ult.hit.sdi), the DI reads the first frame out's stick (claim ult.hit.di) (2026-12-29; the lead renumbers at the merge).
// 0x38E: R10-S4-PIKMIN2: Smash 4: Olimar's line falls and dies after his KO (statuses 31 / 30, AirDeath) and keeps its facing in the air;
//        the line's gaps under a slow walk; TurnDash's brake; the hit-tick jostle depth step; the Pikmin catch's half speed
//        (2026-12-29; the lead renumbers at the merge).
// 0x38F: R10-S4-THROWROOT: Smash 4: a motion moves its fighter by TransN only when the executable's motion table marks it to (claim
//        sm4sh.kinetic.motion-move-flag; Sm4shMotionDef grows no_move) (2026-12-29; the lead renumbers at the merge).
// 0x390: PT-ENTRY64: the shared match start: a mixed match's GO waits for every entrance (World.countdown_at, GameModule.entering);
//        SSB64's countdown at 240 and its entrance schedule trimmed (divergence ssb64.start.short-countdown; World.countdown_own)
//        (2026-12-29; the lead renumbers at the merge).
// 0x391: PT-MUSICFIX: a Melee stage whose match's first fighter is another game's emits Melee's stage music event (MELEE_EV_BGM)
//        itself on tick 0 (melee_sfx_bgm_stage: one cosmetic roll more) (2026-12-29; the lead renumbers at the merge).
// 0x392: PT-ENTRY64b: a mixed match keeps the stage game's own GO; every entrance begins together (World.entry_together) and one
//        longer than the time to GO is pre-rolled before the first shown tick (no countdown_at shift of GO) (2026-12-29; the lead
//        renumbers at the merge).
// 0x393: PT-SKIPRESULTS: START leaves a decided match for the character select from the GAME! window's first tick through the whole
//        victory screen (fsession.c start_leaves; RESULTS_GENERIC_START_TICK 0, was 90) (2026-12-29; the lead renumbers at the merge).
// 0x394: PT-XTHROW64: across games the victim enters its own game's thrown state when the throw starts (XgRules.thrown); SSB64 Kirby's
//        forward throw holds through ThrowF/ThrowFFall/ThrowFLanding and sets is_ignore_dead (SSB64Ext grows is_ignore_dead); a
//        Melee victim released by another game's throw is placed airborne (2026-12-29; the lead renumbers at the merge).
// 0x395: R10-S4-FIGHTLEFT: Smash 4: Greninja's Shadow Sneak held in the air, past 90 ticks, stick back and at the stage's edge; Pac-Man's fruit
//        in hand at a motion change, reflected, the Bell's paralysis, not picked up by him; the Banana Peel's thrown damage; Mega Man's Charge
//        Shot by the smash charge and his buster arm in the forward smash, not the back / forward / down air (2026-12-29; the lead renumbers at
//        the merge).
// 0x396: PT-ULTLUIGI (2026-12-28).
// 0x397: NIGHT-PACK: the HELLO's byte 6 and a spectator's HELLO byte 9 carry HS_FLAG_NIGHT_PACK; a room stays at day (and leaves a night-only
//        theme for the first day theme) while a seated player or a spectator lacks the night pack ("The night pack" below) (2026-12-30).
// 0x398: THEME-SWITCH: the host's theme pick and day / night arriving from LOADING to a match's end are held to the results
// (RoomState.theme_req, night_req); going to day on a night-only theme moves the room to its first day theme at once (party_night_set,
// party_day_theme: the host's first theme, else the Default; NIGHT-PACK's netplay rule uses the same and still gives it back).
// 0x399: PT-MISC: Brawl: Sonic's specials refused in the air while his Spring Jump's LA-Bit 61 is up, Game & Watch's up special while Fire's
//        LA-Bit 62 is up (2026-12-30; the lead renumbers at the merge).
// 0x39A: S4-TURN: Smash 4: a mirroring fighter's turn shows its new motion's pose at once, no blend from the pose drawn at the other facing
//        (its hurtboxes come from the pose) (2026-12-30; the lead renumbers at the merge).
// 0x39B: ULT-LS: the Link bomb blast clears the thrown bomb's hit records; the Links keep the shield on the back while holding an item (2026-12-30).
// 0x39C: ULT-YOSHI: Ultimate Egg Lay's break asks its shell pieces (a cosmetic effect event from the egg's removal, ult_ft_yoshi_art.inc) (2026-12-30).
// 0x39D: S4-CORRIN: Smash 4: Corrin's tapped Dragon Fang Shot flies as the game's; Article_Event ends a limb in any status and a limb holds in
//        its owner's stop; the stuck lance pins its victim (0x147); a special's statuses stale as one move (2026-12-30; the lead renumbers at the merge).
// 0x39E: S4-CLOUD: Smash 4: Cloud's Cross Slash strikes chain as one attack, weight-set hits' knockback weight and fall, Climhazzard's Limit
//        rise and fall, the Limit's fall speed put back at its end (2026-12-30; the lead renumbers at the merge).
// 0x39F: S4-BAYO: Smash 4 Bayonetta: Bullet Arts on her jabs (the hold and the shots' boxes), the air After Burner Kick once a flight (a second
//        after a hit), her suit's share through the smash attacks (Sm4shExt.bat_*, weave_*) (2026-12-30; the lead renumbers at the merge).
// 0x3A0: S4-PAC: Smash 4 Pac-Man: the Power Pellet touches the stage and his chase stays on the floor; the Fire Hydrant pushes fighters, takes
//        hits and is launched (2026-12-30; the lead renumbers at the merge).
// 0x3A1: S4-MEGA: Smash 4: the GameCube stick through the measured curve (dead zone 32, 25 + 100 x over 118); Mega Man's Charge Shot power by
//        its charge, his up tilt on his own status (it rises and lands), his attacks throw a Leaf Shield that is up; one staleness entry per use
//        (2026-12-30; the lead renumbers at the merge).
// 0x3A2: S4-GREN: Smash 4: Greninja holding Shadow Sneak through a turn walks, never dashes (the turn's dash flag taken down, its
//        acceleration 0.6); no turn blends from a pose drawn at the other facing for any fighter (its hurtboxes come from the pose)
//        (2026-12-30; the lead renumbers at the merge).
// 0x3A3: ULT-KIRBY: Ultimate's CameraModule::req_quake from status code now emits a cosmetic camera-quake event (the interpreter's natives);
//        presentation only (2026-12-30; the lead renumbers at the merge).
// 0x3A4: ULT-SORA: Ultimate: Sora's Counterattack and Greninja's Substitute absorb hits (the attacker's TRAIL_REBOUND, the Substitute's warp), a freeze
//        turns its victim to the hit's side (2026-12-30; the lead renumbers at the merge).
// 0x3A5: ULT-ITEMS: Ultimate's item throws from item.prc's item_throw_data and every air attack press with an item a throw (the fliers' FLY too); a human
//        port's air stick flick jumps; Yoshi's grab victims hidden (UltExt grows mouth_held); SSB64 Yoshi's held and thrown victims invisible and
//        intangible; Young / Toon Link pull a bomb while the last is out, Young Link's thrown bomb falls at most 2.3 (2026-12-30; the lead renumbers at the merge).
// 0x3A6: HNH-ART: a split's or a to-the-beat match's swap drops the old body's held item (SplitRules.holds / release); a player's
//        articles and items never hit its other bodies asleep or across the line (hit_other_body_object) (2026-12-30; the lead renumbers at the merge).
// 0x3A7: ULT-ANIM: Ultimate: a turn's blend into the next motion turns the captured pose at Rot's children when the clip left Rot at rest
//        (Byleth's turns, nearly every fighter's turn dash; claim ult.anim.turn-blend-level) (2026-12-30; the lead renumbers at the merge).
// 0x3A8: ULT-SEPH: Ultimate Sephiroth's Shadow Flare charge sets the flame's RATIO and the dummy's POWER (1 to 3 orbs, made in one tick, newest first into the
//        converge); the screen fills are presentation only (2026-12-30; the lead renumbers at the merge).
// 0x3A9: ULT-BYLETH: Ultimate's script compiler keeps WeaponSpecializer_MasterSwordflare::* calls as cosmetic ops (Byleth's sword glow fades,
//        read by the presentation) (2026-12-30; the lead renumbers at the merge).
// 0x3AA: XG-SPAWN: the match start: another game's start point just under its floor goes onto it (sm_sim.c start_at: SSB64's fighters
//        fell through Ultimate's Final Destination); SSB64's spawn grounds only on a floor within 300 units; Melee's objects coming on
//        carry nothing on every stage (Corneria's Arwings) (2026-12-30; the lead renumbers at the merge).
// 0x3AB: S4-CORRIN2: Smash 4 Corrin's charged Dragon Fang Shot (speed, life, scale, motion and box blend by her charge), her lance pin's stand,
//        weight-100 knockback and air frames, her kick's creep and stop-energy step (Sm4shExt grows stop_early, the stop energy's air limit),
//        anchored limbs carry their owner's creep (Sm4shWeaponExt grows owner_creep and charge) (2026-12-30; the lead renumbers at the merge).
// 0x3AC: S4-CLOUD2: Smash 4: the autolink angle 366 (the pull toward the box and the attacker's step, Ultimate's 367 rule), 365 leaves a
//        grounded victim's y at 0; Cloud's Limit aura fades from the Limit special's frame 19; a shield contact takes a hitlag multiplier
//        above 1 x 0.8 (not below 1); Guard drains on its first tick out of GuardDamage and the shield regrows from the tick after the
//        guard ends (2026-12-30; the lead renumbers at the merge).
// 0x3AD: S4-ATTACH: Smash 4: the stuck Crash Bomb and the latched Pikmin ride the victim's virtual hit node (Sm4shWeaponExt.stuck_node); the Leaf
//        Shield thrown from an attack's pre speeds up on the game's tick; Greninja's walk under the Shadow Sneak hold reads 0.6 of its params; a walk's
//        class change holds blend - 2 ticks (2026-12-30; the lead renumbers at the merge).
// 0x3AE: ULT-STEVE: Ultimate: Steve's blocks inside the stage's grid (groundconfig.prc, ULT_WORD_GRID), his ledge release with the stick away
//        sets the no-catch frames (the hand port's common statuses), Wario's side special is SEARCH while his bike is out and for
//        interval_time after it (work ints 0x100000F6 / F7) (2026-12-30; the lead renumbers at the merge).
// 0x3AF: ULT-MINMIN: Ultimate's weapon list holds 32 kinds (Min Min's, Villager's, Isabelle's and Steve's last weapons run their effect and sound scripts; the assets
//        digest changes); Min Min's fist plays its back sound, the arm swap emits its flash and sound, and an air fist sinks with her (2026-12-30; the lead renumbers at the merge).
// 0x3B0: S4-PAC2: Smash 4 Pac-Man: a fighter on the Fire Hydrant goes to MissFoot in his stop as it is launched; the launched hydrant pushes (through
//        the attacker's stop too, Sm4shExt grows j_stop_push); its launch by the box's knockback and angle, its bounce from under the floor; the
//        Power Pellet against walls and FD's ledge corner (2026-12-30; the lead renumbers at the merge).
// 0x3B1: S4-BAYO2: Smash 4 Bayonetta: Bullet Arts on her tilts, smashes and forward / back airs (Sm4shExt's guns grow to four, bat_after),
//        her side special refused 3 ticks after a jump (int 0x10000086) and her air kick's script a frame behind, a Wicked Weave limb on its
//        own clock through her hold and ended when she is hit out of the smash (2026-12-30; the lead renumbers at the merge).
// 0x3B2: ULT-TERRY: Ultimate: special_s_turn in world terms (Terry's Burn Knuckle / Crack Shoot), the command motions of Ryu, Ken, Terry and Kazuya
//        and Terry's super windows from Eden measurements (UltPad.dir_hist a 32-tick nibble history), every SPECIAL_S turns to the stick at its start,
//        Ridley's and Diddy Kong's air side special flags given back on the floor (2026-12-30; the lead renumbers at the merge).
// 0x3B3: ULT-HERO: Hero's Frizz / Zap / Kazap weapons (brave_fireball / _spark / _lightning), Swoosh / Kaswoosh tornados on the floor with their box paths and last hit,
//        the side special's hit stop and staleness, MP refill on revival (2026-12-30; the lead renumbers at the merge).
// 0x3B4: Ultimate Steve's block box on another game's stage reads that stage's camera range in its own units, times k (scaled twice it
//        took no block on SSB64's Dream Land) (2026-12-30).
// 0x3B5: S4-FALCO: Smash 4: a change to kinetic type 0xD (the stop energy alone) lifts the stop energy's air limit, so Falco's Fire Bird rushes at
//        its full speed again (2026-12-30; the lead renumbers at the merge).
// 0x3B6: ULT-SIMFIX: Ultimate: Shadow Flare's last ball launches harder (AttackModule reaction_mul_3rd, a new UltArticle field), its TRY's RATIO by
//        the balls, a second Flare grows the first one's balls and life; Min Min's Megawatt fist stops where its hit finds it (2026-12-31; the lead
//        renumbers at the merge).
// 0x3B7: XG-STARKO: an Ultimate KO takes one stock (GameModule.ko on Dead's first frame, as Smash 4's 0x340: a star or screen KO held Dead
//        and took a stock a tick, on every stage) (2026-12-31; the lead renumbers at the merge).
// 0x3B8: ULT-SORA2: Ultimate: TRAIL_REBOUND plays Sora's clip of the rebound motion (the attacker's slide) with the rebound layer at its own rate, the laser Sora's
//        counter takes handed over to him, Greninja's Substitute slow phased from the stop's end with the damage slide creeping, an interpreted status's
//        correct(GROUND) lands it, set_frame_sync_anim_cmd for every fighter (UltChar.trail_rebound_motion, UltExt.m2_rate) (2026-12-31; the lead renumbers at the merge).
// 0x3B9: XG-SPAWN2: Smash 4: a fighter in its entrance keeps the fixed ground shape in the air (Captain Falcon's car-ride pose put a side point
//        in a far wall over no floor, on Melee's Poke Floats: pushed past the blast zone) (2026-12-31; the lead renumbers at the merge).
// 0x3BA: XG-GRAB: grabs across games: a grabber and the fighter it holds don't push each other; a held victim is kept at or over its
//        grounded holder's floor; SSB64 Donkey Kong carries and throws another game's fighter (XHold's mash-out, xg_hold_mash) (2026-12-31;
//        the lead renumbers at the merge).
// 0x3BB: S4-SHIELD: Smash 4: the shield holds through a stop on the victim counter (a victim's, an attacker's plain stop: Sm4shExt.stop_plain),
//        and a ground special whose script loops its boxes stops its attacker plainly (Fire Fox's charge) (2026-12-31; the lead renumbers at the merge).
// 0x3BC: S4-CORRIN3: Smash 4: a paralyzing box's stop is fitted from its hitlag multiplier, knockback and damage (Corrin's Dragon Fang Shot,
//        Zero Suit Samus's down smash and Paralyzer); Corrin's bite after the shot is one blended box a frame behind its script; her anchored
//        limbs' item rows stand at her model's origin (2026-12-31; the lead renumbers at the merge).
// 0x3BD: S4-TURN2: Brawl: Meta Knight's up taunt holds his ground shape (his module's motion observer sets the Fix flag for AppealHi), the ECB bone
//        list holds 12 (King Dedede's ninth bone, his hat's top: his shape stood 0.9 low; the assets digest changes) (2026-12-31; the lead renumbers at the merge).
// 0x3BE: S4-CLOUD3: Smash 4: Cloud's Limit aura ends at his Limit specials' unk_67E8E687 (Sm4shExt.limit_fade_frame), his Limit Cross Slash runs
//        with script lag (its strikes on the game's ticks), a one-tick attacker stop with creep holds the attacker (Sm4shExt.stop_one), and the
//        autolink angle 367 launches toward the box's centre from the victim's hip (2026-12-31; the lead renumbers at the merge).
// 0x3BF: ULT-STEVE2: Ultimate Steve's air Create Block (the rising speed's 0.75 only out of an aerial jump, the control cap, the N3 jump's 0.8, the common checks
//        from the swing's cancel frame, FALL at the swing's end) and Wario back on his abandoned bike (UltExt.pk_n3_jump) (2026-12-31; the lead renumbers at the merge).
// 0x3C0: XG-FLOATJUMP: Brawl: Ness's and Lucas's aerial and air dodge out of the air jump keep its rise (the inherit-jump processes, as Yoshi's);
//        Smash 4: Mewtwo's, Ness's and Lucas's air dodge out of it the same (kinetic 0x50), and every air dodge's game-script Set_Kinetic_Handler(0)
//        (2026-12-31; the lead renumbers at the merge).
// 0x3C1: XG-LEDGE: mixed matches' ledges: an SSB64 fighter on another game's stage catches its ledge from the whole floor joined to the ledge's
//        short line (it caught only past Brawl's, Smash 4's and Ultimate's 5 .. 8 unit ledge lines: never on Ultimate's Battlefield); Ultimate's and
//        Smash 4's tethers, the Belay and a catch asked but not entered yet are held / taken across games as the plain catch is (2026-12-31; the
//        lead renumbers at the merge).
// 0x3C2: XG-BOUNCE: SSB64's Thunder Jolt walks a foreign floor's or wall's run of segments, Smash 4's meets floors from above and wall ends round,
//        Brawl's touches a line's end; Ultimate Thunder's bolts pass the platforms over the caster and Pichu's cloud and bolts are articles
//        (2026-12-31; the lead renumbers at the merge).
// 0x3C3: PT-OLD: an inert hitbox on another game's fighter is a touch alone (Melee's Raptor Boost and Gerudo Dragon lunge, Peach Bomber stops);
//        SSB64 Kirby's Inhale takes another game's fighter (pull, swallow, spit as a throw, his mash-out timer); Melee Link's bomb rides the floor
//        it rests on and lands through it_8026E15C (2026-12-31; the lead renumbers at the merge).
// 0x3C4: PT-NEW: Ultimate Simon's and Richter's article caps (two axes, one cross: FLAG_CROSS follows it), Steve's up smash magma block (STUFF: its rapid
//        hits, capsules, side check and owner stop) and his forward smash start's turn to the stick; Smash 4 aerials leave through the air group from the
//        motion's cancel frame (2026-12-31; the lead renumbers at the merge).
// 0x3C5: ULT-BAYO: Ultimate Bayonetta's Bullet Arts (A held at an attack's end fires her guns), her air side special limits given back on the
//        floor and its backward turn, the suit's visibility through her smashes (2026-12-31; the lead renumbers at the merge).
// 0x3C6: ULT-ISABELLE: Ultimate Isabelle's Fishing Rod catches past the hook's path (the float's flight and its floor in the air, the line held at 48),
//        the 11-step pull; her air Lloid Trap (and Timber's and Olimar's air failures) drops at the stable speed only once she no longer rises
//        (2026-12-31; the lead renumbers at the merge).
// 0x3C7: SSE-TABOO: Brawl Tabuu's hit opens his AI's late window through RA-Bit 0 (cleared with the status), no longer LA-Bit 4, so a blow that spends him
//        inside an earlier hit's hitlag reaches his Down and ends the fight (2026-12-31; the lead renumbers at the merge).
// 0x3C8: ULT-PIRANHA: Ultimate Piranha Plant's Poison Breath cloud (packun_poisonbreath: place, growth, drift, life, blended multi-hit boxes with a scaled reach)
//        and Long-Stem Strike's ground tilt stopping at the floor (the 0x3544447ddb ground test; joint_global_position_with_offset in the joint's frame;
//        the pot's turn kept into the bite and the fall end) (2026-12-31; the lead renumbers at the merge).
// 0x3C9: ULT-FLAME: Ultimate Ryu's and Ken's special strength is S while the button is down and Shoryuken's jump keeps it (the strong Shoryuken's
//        fire); a hit that lifts a standing victim draws no trip (2026-12-31; the lead renumbers at the merge).
// 0x3CA: ULT-CORRIN: Ultimate Corrin's Dragon Lunge pins the fighter its stab hits (KAMUI_PIERCE, the lance's stab boxes kept, the stab and the wall
//        kicks one move in the stale queue), his sword aura's handle in his work, UltExt.vis_late (the visibility sets' pick order)
//        (2026-12-31; the lead renumbers at the merge).
// 0x3CB: ULT-WHIP: Ultimate Simon's and Richter's held jab makes its whip (a fitted rope swung by the stick, four boxes woken by their joints' speed) (2026-12-31;
//        the lead renumbers at the merge).
// 0x3CC: XG-64KIRBY: SSB64 owns its top blast line (is_ignore_dead keeps Kirby's forward throw in play on every game's stage); Brawl Kirby's
//        Inhale on another game's fighter (the pull to his mouth, the mouthful, the star ride; BrawlExt.xg_star, xg_pull) (2026-12-31; the lead
//        renumbers at the merge).
// 0x3CD: ULT-MEGAMAN: Ultimate Mega Man's Rock Buster runs its motion regular (its shot sound and bullet effect), an air Rush Coil falls to the floor,
//        and his grab holds the fighter up at his arm, the Hard Knuckle turned along its flight (2026-12-31; the lead renumbers at the merge).
// 0x3CE: ULT-PACMAN: Ultimate Pac-Man's Bonus Fruit after a hit on a fighter (the cherry .. melon stop, rebound and end 32 steps on; the Galaxian,
//        the bell and the key fly on, the Galaxian's box forgets its victim 30 updates on), the fruits' hit sounds (2026-12-31; the lead renumbers at the merge).
// 0x3CF: ULT-STEVE3: Ultimate Steve jumps out of his minecart 9 ticks into the ride (param_trolley 0x26203b0ad3, not 90), the jump out's press no double jump; his
//        head bows while he mines (UltExt.pk_head_angle) and his own walks stride (the pose, so his hurtboxes) (2026-12-31; the lead renumbers at the merge).
// 0x3D0: BRAWL-REX: Project REX / Smash REX + movesets imported from the mod's sd.raw overlay (20 fighters registered beside the vanilla 46;
//        P+Ex flat 0x880-byte LA block in BrawlExt, flat LA / signed work indices, Independent Subroutine threads
//        (thr_kind / thr_fresh / thr_init / thr_type in BrawlExt), Entity.game_ext 8192, mod inject GCT writes;
//        BrawlExt.sit_changed for requirement 0x1B, requirements 0x14/0x1B/0x2A/0x37/0x38/0x48; layout change) (2027-01-01).
// 0x3D1: BRAWL-MODFX: Brawl: Project REX movesets' gfx/sfx gameplay threads (script threads 8 and 9, BrawlExt flags, 10-thread script limit);
//        Tails's jump ball shows the eyes while the head is still whole (neck scale track, visibility), visibility reference list count fix (2027-01-02).
#define NETPLAY_BUILD_ID 0x534D464E454403D1ull
// 0xB8 (0xB4 on its branch): Brawl: Sheik's Chain (seven-node rope kept in the article, the loop's two-animation aim blend, the line's end with the air tether, parts a tick late); BrawlExt and BrawlArtExt layouts changed.
// 0xB2: Brawl: King Dedede's minions and their beam run their subactions' sound threads (script thread 7), an article's hitbox keeps its hit sound bits (Hitbox.game), a minion hit by two hitboxes in one frame plays 189 and a SlipSpark for the others.
// 0xB7: Brawl: the frozen fighter (Ice status) turns with its block (ftUtil::setXAngle on XRotN each frame, held through hitlag, reset at the exit); sim pose and hurtboxes change, no state layout change.
// 0xB6 (was 0xB3 on its branch): Brawl: Wario's bike wheelie and tip-over (stick up; BrawlArtExt ra_float[9] / [10] the stick's last two ticks, ra_int[2], la_int[7] / [8]), the rider's fall when the bike becomes an item, Wario Waft's full-charge flash event.

// NP_LOOP: no socket (in-process tests): datagrams go out through NetplayConfig.loop_send and come in
// by netplay_deliver; the room's shape is given (loop_*), as the room's START would give it.
// NP_RELAY_HOST hosts a room on this app (hostrelay.h), NP_RELAY_JOIN joins one by the host's address; the names keep
// the protocol's (relay_wire.h: slosh's relay envelope, which the host's room speaks).
typedef enum NetplayMode { NP_RELAY_HOST, NP_RELAY_JOIN, NP_DIRECT_HOST, NP_DIRECT_JOIN, NP_LOOP } NetplayMode;
typedef enum NetplayPhase { NP_LOBBY, NP_HANDSHAKE, NP_CONTENT, NP_PLAYING, NP_FAILED, NP_CLOSED, NP_CATCHUP } NetplayPhase;

#define NETPLAY_SILENCE_MS 3000u       // a spectator that hears nothing of the room for this long while watching gives up (spectate.c)
#define NETPLAY_AWAY_MS 500u           // netplay_frame not called for this long: the away thread says "still here" (netplay.c)
#define NETPLAY_GAP_MS 1000u           // a stall waited out on a peer this long is a gap: the pause screen (netplay_gap)
#define NETPLAY_RESUME_MS 1500u        // after a gap in a match: the countdown (3, 2, 1, half a second each); nothing advances
#define NETPLAY_DROP_S 15u             // the room's drop timeout by default: no input from a player this long and it is dropped
#define NETPLAY_DROP_S_MIN 2u
#define NETPLAY_DROP_S_MAX 120u
#define NETPLAY_LEAVE_FRAMES 32        // a leave report carries the last this many frames of the leaver
#define NETPLAY_REPLY_MS 5000u       // NetplayConfig.reply_ms's default
#define NETPLAY_BW_QUEUE_MS 250        // the artificial uplink's queue (bandwidth_kbs): longer waits are dropped
#define NETPLAY_DELAY_AUTO (-1)        // NetplayConfig.delay: from the round trips
#define NETPLAY_ECHO_WAIT_MS 500u      // at the START, how long the lobby waits for its first round trip to the relay
#define NETPLAY_LINKS_MS 5000u         // a host's LINKS lines (3-4 player rooms): this often

typedef struct NetplayConfig {
    NetplayMode mode;
    const char *relay;        // NP_RELAY_JOIN: the host's address, HOST[:PORT]
    const char *room;         // NP_RELAY_JOIN: the room code (NULL, "" or "-": the host's room, by its address alone)
    const char *password;     // room modes: the room password (NULL or "": none; RELAY_PASSWORD_MAX bytes at most)
    // NP_RELAY_HOST: this app runs the room (hostrelay.h, research/ui/netplay_hosting_plan.md): it listens on UDP
    // host_port (0: HOSTRELAY_DEFAULT_PORT, the next free one if taken) on host_bind (NULL: every interface) and joins its
    // own room over loopback; `relay` is not used. Joiners dial this machine's address (NP_RELAY_JOIN).
    u16 host_port;
    const char *host_bind;
    u8 max_specs;             // NP_RELAY_HOST: spectators the room admits (0: NET_MAX_SPECS)
    // Room modes: the lobby gives up when the host's app has not answered at all after this long, saying
    // so in plain words (0: NETPLAY_REPLY_MS). A room that answered and is only waiting for players waits on.
    u32 reply_ms;
    const char *direct;       // NP_DIRECT_JOIN: HOST:PORT; NP_DIRECT_HOST: [HOST]:PORT to bind
    u8 slots;                 // relay room lanes (default 2)
    u8 wait;                  // relay host: clients that start the room (default 2, at most slots)
    // The room's input delay when this peer is its host (stream 0): N frames (1..HS_DELAY_MAX), NETPLAY_DELAY_AUTO from
    // the members' measured round trips to the room's relay (hs_agreed_delay), 0: NET_DEFAULT_DELAY. Every peer plays
    // the host's choice (the HELLO carries it; Netplay.delay), so a joiner's own value is not used.
    s32 delay;
    // The room's drop timeout when this peer is its host (stream 0): seconds without a player's input before it is dropped
    // (NETPLAY_DROP_S_MIN..MAX; 0: NETPLAY_DROP_S). Every peer uses the host's (the HELLO carries it; Netplay.drop_ms).
    u32 drop_s;
    // The caller paces the time sync itself (the app's net_pace, research/perf/rollback_pacing.md: a smoothed estimate, a tick
    // given back spread over frames), so the session's own hold is off. A peer far behind still stops this one at the
    // prediction cap (a stall). Pacing only; a peer either way plays the same room.
    bool caller_sync;
    u32 latency_ms, jitter_ms, loss_pct;   // artificial, on every outgoing datagram
    u32 bandwidth_kbs;        // artificial: this peer's uplink in KB/s (0: none); datagrams queue behind each other,
                              // and one that would wait more than NETPLAY_BW_QUEUE_MS is dropped (a router's queue)
    u64 mutate_from;          // negative control: flip a lane-0 bit inside every step from this tick
    const char *sums_path;    // write "tick checksum" per confirmed tick
    void (*on_sum)(void *user, u64 tick, u64 sum);   // and/or hear each (a spectator: each tick it steps)
    void *sum_user;
    const char *record_path;  // replay recording (engine/session/replay.h)
    // The playtest's diagnostics (applog.h, report.h): with record_dir and no record_path, every session is
    // recorded there as match_<date-time>_<room>.smrep (the newest APPLOG_KEEP kept; smpeer --replay plays
    // them); with desync_dir, a latched desync writes desync_<date-time>_<room>_s<stream>.smds and its .txt
    // there (desyncdump.h); stats_every_ms > 0 prints a NETSTATS line that often while playing (ping,
    // rollbacks, resims, stalls, packets per peer) and DESYNC when one latches.
    const char *record_dir, *desync_dir;
    u32 stats_every_ms;
    const char *code_path;    // write the room code here once seated (relay host)
    const Manifest *manifest;
    SessionContent *content;  // loaded from the game data
    AssetCache *cache;
    // Spectating (FRONTEND §3.11): a JOIN on a room already playing watches it.
    bool spectate_log;        // replay the relay's log from tick 0 instead of asking for a snapshot
    bool want_seat;           // ask for a lane at once (netplay_request_seat later does the same)
    u32 spectate_delay;       // ticks a spectator stays behind its confirmed frontier (default 6)
    // NP_LOOP (tests)
    void (*loop_send)(void *user, s32 dest, const u8 *buf, u32 len);   // dest: a stream, a spectator
    void *loop_user;                                                    // address, or -1 (the relay log)
    s32 loop_me;              // this machine's stream, or -1: a spectator at address loop_addr
    u8 loop_addr, loop_streams;
    u64 loop_seed;
    // Normal mode: this peer's content parts (MGAME_COUNT entries, NULL = absent) and their revision; NULL
    // uses gamedata's (gamedata_parts). `content` receives the agreement.
    const SessionContent *const *parts;
    // Normal mode: this peer's UI themes (theme.h; research/ui/party_flow.md), NULL = gamedata_themes(). Its
    // `first` is what the room starts on when this peer is the host (stream 0).
    const SessionThemeSet *themes;
    // The room's param pack (packlib.h; research/ui/modes_and_transitions.md "Param packs"). `packs` is this machine's store (NULL:
    // none; a room with a pack cannot play without one). `pack_hash` is the HOST's choice (stream 0), a pack in its store, 0 for
    // none: the content round carries it and the host sends the pack to the players that lack it before the room plays.
    struct PackStore *packs;
    u64 pack_hash;
    // This machine lacks the night pack (sm_path.h; the app: !sm_night_pack()). Its HELLO says so (HS_FLAG_NIGHT_PACK clear), as a
    // spectator's HELLO does, and the room stays at day while it is in it ("The night pack" below). A test sets it per peer.
    bool no_night_pack;
} NetplayConfig;

#define NP_PING_RING 256

#define NP_SPEC_RING 4096   // confirmed ticks of input a seated peer keeps, and a spectator buffers

// One transfer to a spectator at a time (spectate.c): its snapshot, or the room's agreed content table.
enum { NP_XFER_NONE, NP_XFER_SNAP, NP_XFER_CONTENT, NP_XFER_PACK };

// A spectator this seated peer serves, by address (NET_SPEC_BASE + index).
typedef struct NpSpecOut {
    bool active;
    u8 codecs;                 // what it decodes (its HELLO)
    u8 flags;                  // its HELLO's HS_FLAG_* (HS_FLAG_NIGHT_PACK: it has the night pack)
    u64 heard_ms, info_ms, feed_ms, fed_thru;
    // the transfer
    AssetSender *tx;
    u8 *blob, *wire;
    u8 what;                   // NP_XFER_*
    u32 nonce;                 // its SNAPREQ's (a new one replaces the transfer)
    bool snap_wanted;
    bool cont_wanted;          // normal mode: the room's agreed content it asked for (CONTREQ)
    u64 pack_wanted;           // the room's param pack it asked for (PACKREQ's hash; 0 none)
    u64 snap_tick, snap_sum;
    ContentId snap_id;         // the last snapshot's blob (SNAPMETA is answered again from these)
    u64 started_ms, meta_ms, last_ack_ms;
} NpSpecOut;

// What a seated peer says of the room (INFO).
typedef struct NpSpecInfo {
    u64 build_id, seed, confirmed;
    u8 lanes, occupied, codecs, leaving, gone, from;
    u8 delay;                  // the room's input delay (0: an INFO from before the field)
    ContentId content;
    u64 gone_tick[NET_MAX_STREAMS];
} NpSpecInfo;

// This machine as a spectator (spectate.c).
enum { NW_HELLO, NW_SNAP, NW_LOAD, NW_WATCH, NW_LOG };
typedef struct NpWatch {
    u8 addr;                   // its relay address (NET_SPEC_BASE + id)
    u8 state;                  // NW_*
    u64 hello_ms, first_info_ms, joined_ms;
    struct NwPeer { bool heard, bad; u64 heard_ms; NpSpecInfo info; } peer[NET_MAX_STREAMS];
    NpSpecInfo room;           // the freshest INFO
    bool have_room;
    // the snapshot
    s32 source;
    u32 nonce;
    u64 asked_ms, progress_ms, progress;
    bool meta;
    u64 snap_tick, snap_sum;
    ContentId snap_id;
    u8 *snap;                  // the decoded snapshot, until it loads
    // confirmed input: store[t % NP_SPEC_RING][lane] valid when tag[..] == t
    PadFrame (*store)[NET_MAX_STREAMS];
    NetCommit (*cstore)[NET_MAX_STREAMS];   // the commits stamped on those ticks, valid with their tag (a lab-mode edit)
    u64 *tag, *sum_tag, *sum;
    // the room's content (normal mode, FRONTEND §3.11): its agreed table from a seated peer, checked against
    // this machine's own reference matches (a copy that differs ends the watch)
    bool have_content;         // np->agreed is here
    bool cont_asking;
    bool pack_asking;          // the room's param pack: asked for, until it is here (spec_pack_for)
    u64 packreq_ms;
    u8 *pk_blob;               // a received pack blob (SMPK, hash, text) awaiting its check
    size_t pk_len;
    u64 contreq_ms;
    u8 *ct_blob;               // a received content blob awaiting its reference check
    size_t ct_len;
    u64 frontier, newest;      // contiguous confirmed input through frontier; newest tick heard of
    u64 gap_ms, frontier_ms;
    s32 gap_rr;
    u64 heard_any_ms;
    // the log fallback (an older relay, or --spectate-log)
    bool log_mode, log_boundary, log_pending;
    u32 log_idx0;
    u8 log_occupied;
    u32 log_next;
    u64 logreq_ms;
    // taking a seat
    bool want_seat, seat_full;
    s32 seat_lane;             // the host's grant, -1 none
    u64 seatreq_ms;
    u64 seated_tick, seated_at;  // becoming a player: the CSS tick C and the admission tick A
    u32 seated_phase;          // the session's phase at C (the character select)
    u64 hello_until;           // (a new player) keep the feed coming until its own packets flow
    // stats
    u64 stepped, checked, mismatches;
} NpWatch;

typedef struct NetplayStats {
    f32 ping_ms[NET_MAX_STREAMS];   // round trip, input stamped -> acked by that peer (smoothed)
    f32 jitter_ms[NET_MAX_STREAMS]; // how much that round trip varies: the mean change between samples (RFC 3550's estimator)
    f32 frames_ahead;
    u64 rollbacks, resim_ticks, max_depth, last_depth;
    f32 resim_per_sec, rollbacks_per_sec;
    u64 confirmed, stalls, holds, asset_holds;
    bool desynced;
    u64 desync_tick;
    s32 desync_stream;
} NetplayStats;

typedef struct Netplay {
    NetplayConfig cfg;
    NetplayPhase phase;
    char status[160];         // one line for the overlay (lobby progress or the failure)
    char room_code[16];
    bool relay;
    NetSock sock;
    RelayClient rc;
    char dialed[136];         // relay modes: the address dialed (HOST:PORT), for the lobby's messages
    u64 lobby_ms;             // the lobby's first frame (NetplayConfig.reply_ms counts from it; 0 before)
    f32 ping_last[NET_MAX_STREAMS];   // the last round-trip sample per stream (NetplayStats.jitter_ms)
    HostRelay *hostrelay;     // the room this app hosts (NP_RELAY_HOST), else NULL
    // The room's input delay (NetplayConfig.delay): agreed at the handshake (hs_agreed_delay; a spectator takes the room's
    // INFO), the host's choice; delay_auto: worked out from the round trips, the slowest link being delay_link_ms.
    s32 delay;
    bool delay_auto, delay_agreed;
    u16 delay_link_ms;
    u64 links_ms;             // the last LINKS lines (a host of 3-4 players)
    s32 me, streams, lanes;
    u64 seed;
    bool host;                // stream 0
    u64 now;

    // pre-session
    Handshake hs;
    u8 table[SESSION_TABLE_MAX];   // the content table (every game's roster: ~4 KB with five games; themes ~1 KB each)
    size_t table_len;
    AssetReceiver rx;         // a spectator: the snapshot and the content table it asked a seated peer for
    u64 harvested;            // hash of the last blob taken from rx
    u64 phase_deadline;

    // content negotiation (normal mode): one round, before the session
    CxExchange cx[NP_CX_STAGES];      // (answered after the round ends, for a peer that missed the last packet);
                                      // stages 3.. carry the host's picks (NP_PICKS_CHUNKS of them, beside stage A)
    s32 cstage;               // 0 summaries, 1 reference hashes, 2 agreed table, 3 done
    SessionContentFilter cfilter;
    SessionThemeSet *cthemes;  // the round's UI themes: every peer's (stage A), whose files agree (stage B)
    // the room's param pack: stream 0's choice, from the content round (0: none); the host sends it, the others receive it
    u64 cpack;
    // the host's change of the pack after the room began (netplay_set_pack): the choice, the frames still to stamp (2 high half, 1
    // low), the tick the last went out and whether it has not taken yet; a player's `lpack` is the pack its transfer is for
    u64 pack_want;
    u64 pack_stamp_tick;
    u64 lpack;
    u8 pack_stamp;
    bool pack_want_on;
    AssetSender *pack_tx;          // the host: the transfer to the players (one sender, every player an address)
    u8 *pack_blob, *pack_wire;     // what it sends (wire == blob when raw)
    AssetReceiver pack_rx;         // a player: the pack from the host
    bool pack_rx_on;
    struct SessionPicks *cpicks;   // the round's stage picks: the host's (picks.h; beside stage A), NULL none
    u32 cflags;
    u64 cref[MGAME_COUNT];    // stage B: our reference hashes
    u64 cagreed;              // stage C: the agreed table's hash
    SessionContent *agreed;   // the room's agreed content (also in cfg.content)
    SessionContent *cnext;    // the round's agreement in the making
    char cnote[200];          // what the last round left out and why ("" if nothing)

    // per-match assets
    Handshake mhs;            // normal mode: this match's MatchAssets hash
    bool mhs_active;
    u64 mhs_tick;             // descriptor tick it verifies

    // the session
    FSession *fs;
    SessionSimIface iface;
    Session *s;
    ReplayWriter rec;
    FILE *rec_file, *sums_file;
    bool recording;
    u64 last_confirmed_sum, last_confirmed_tick;

    // stats
    NetplayStats st;
    u64 stamp_ms[NP_PING_RING];
    u64 stamped_thru;
    u64 acked_seen[NET_MAX_STREAMS];
    u64 win_start, win_resim, win_rb;
    // The pacing bench's per-frame counters (netplay_pace_take; research/perf/rollback_pacing.md): since the last take, the
    // session_frame calls that rolled back, the ticks they resimulated, the deepest, and the time in the sim's steps (resims and
    // new ticks apart). pace_hi: the newest session tick simulated, so a step at or below it is a resim.
    struct { u32 rollbacks, resim_ticks, depth_max; u64 resim_ns, step_ns; u8 stall_who, stall_busy; } pace;
    u64 pace_hi;

    // the barrier: whether the caller's side of the open barrier is ready (netplay_set_ready; default true)
    bool app_ready, assets_ready;
    bool event_cant;      // this machine can't show the special event's screen (netplay_set_event_cant): its ready frame says so
    bool load_cant;       // this machine can't load LOADING's match (netplay_set_load_cant): its ready frame says so, the room goes back
    u64 ready_sent_tick;      // the session tick the last ready frame was stamped at (0 none)

    // players leaving (FRONTEND §3.10)
    u64 heard_ms[NET_MAX_STREAMS];   // the last packet from each stream
    u8 leaving;                      // streams whose leave is being agreed (their packets are ignored)
    struct NpLeave {
        bool active, done;
        u8 have;                     // streams whose report is in (bit per stream)
        u64 last[NET_MAX_STREAMS];   // each reporter's last tick of the leaver
        u64 next_send, done_ms, tick;
    } lv[NET_MAX_STREAMS];
    u64 gone_tick[NET_MAX_STREAMS];  // the agreed tick each stream was retired at (0 none)
    bool said_bye;

    // gaps (netplay_gap): a stall waited out on peers, the countdown after it, the drop timeout
    u32 drop_ms;                     // the room's (stream 0's NetplayConfig.drop_s, from the HELLO)
    u64 frame_ms;                    // the previous frame's now (a frame after a long gap: this machine was away)
    u64 stall_ms;                    // the first frame of the current stall (0: advancing)
    u64 block_ms[NET_MAX_STREAMS];   // since when the session has waited for each stream's input (0: it doesn't)
    u64 input_ms[NET_MAX_STREAMS];   // the last input packet from each stream
    struct NpAwayIn { u64 ms; u8 state; u64 resume_until; } away_in[NET_MAX_STREAMS];   // its last "still here" / countdown datagram
    u8 gap_who;                      // the streams the current gap waits for (kept through the countdown, for the screen)
    bool gap_shown;                  // the current stall has lasted NETPLAY_GAP_MS (the pause screen is up)
    bool gap_resumed;                // a peer this gap waits for announced its countdown: no second one here
    u64 resume_until;                // this machine's countdown: no advancing before (0 none)
    u64 resume_sent;                 // its last countdown datagram
    u64 blackout_until;              // a test's network outage (netplay_test_blackout): nothing in or out before
    // spectators (FRONTEND §3.11, spectate.c)
    bool watching;                   // this machine is a spectator (no stream; me = -1)
    NpWatch w;
    NpSpecOut spec[NET_MAX_SPECS];   // seated: the spectators it serves
    PadFrame (*conf)[NET_MAX_STREAMS];  // seated: confirmed input, conf[t % NP_SPEC_RING] (all lanes)
    NetCommit (*cconf)[NET_MAX_STREAMS];   // seated: the commits stamped on those confirmed ticks
    u64 commit_stage_tick;           // the tick the staged commits are for (spec_commits, then spec_confirmed)
    SessionCommit commit_stage[NET_MAX_STREAMS];
    s32 ncommit_stage;
    u64 *conf_sum;
    u64 conf_thru;                   // the newest confirmed tick recorded
    u64 conf_first;                  // the first (a seated spectator's ring starts at its seat)
    u64 log_thru;                    // the newest confirmed tick written to the relay's log
    u8 conf_present;                 // the room's present streams at conf_thru (seats show up here)
    struct NpAdmit { s32 lane; u64 at; } admit[NET_MAX_STREAMS];
    s32 nadmit;
    u64 admitted_at[NET_MAX_STREAMS];   // the tick each seated lane's stream was admitted at (0 none)
    // host: the seat granted to each spectator address (kept while that spectator is here, so a lost SEAT
    // is answered again with the same lane)
    struct NpGrant { bool active, stamped; u8 lane; u64 stamped_tick; } grant[NET_MAX_SPECS];
    u8 night_req;                    // host: the room's day / night asked for and not yet stamped (0 none, 1 day, 2 night); netplay_request_night
    // host: the night pack in the room ("The night pack" below). night_want: the host's chosen mode (-1 not yet: the room's seeded
    // value); night_lane_set / night_lane_lack: lanes a seat grant gave a spectator, and which of those lack the pack (the others'
    // come from the HELLO); night_sent: the tick its last night frame went out at (one in flight); night_theme_back: the night-only
    // theme the room was on when someone without the pack made it day (+1; 0 none), night_theme_day: the day theme it went to.
    s8 night_want;
    u8 night_lane_set, night_lane_lack;
    u64 night_sent, night_theme_sent;
    u8 night_theme_back, night_theme_day;
    u8 theme_req;                    // host: the room's theme picked in the shell's list and not yet stamped (0 none, else content theme + 1); netplay_request_theme
    // The players' input options (sm_inopts.h, research/ui/controls_plan.md §2): this stream's player's profile resolved per game
    // (netplay_set_input_opts) and, the host's, the room's rules over them (netplay_set_input_rule), stamped as system frames
    // until the session's state holds them (fsession_opts_frame / fsession_inrule_frame).
    bool opts_on, inrule_on;
    SmInputOpts opts_want[MGAME_COUNT];
    SmInputRule inrule_want;
    FsOptStamp opt_stamp;
    // host: the room's theme rotation (netplay_set_theme_rotation; PartyState.rot_*), stamped like the room's rules
    bool rot_on, rot_repeat;
    u32 rot_allow;
    u64 rot_sent;
    u64 bnd_ms;
    s32 bnd_sent;

    // diagnostics (NetplayConfig.record_dir, desync_dir, stats_every_ms)
    char rec_path[1024];             // the recording record_dir got ("" none)
    char desync_path[1024];          // the dump written when the desync latched ("" none)
    bool desync_noted;
    u64 stats_ms;                    // the last NETSTATS line
    u64 rx_pkts[NET_MAX_STREAMS];    // input packets heard from each stream, and at the last line
    u64 rx_seen[NET_MAX_STREAMS];
    struct NpStatsMark { u64 rollbacks, resim, stalls, holds, pkt_in, pkt_out, dup, gap, bad; } stats_prev;
    u64 peer_build;                  // a HELLO from another build of this program (0 none)
    s32 peer_build_stream;

    // artificial conditions: outgoing datagrams wait here
    struct NpOut { u64 due; s32 dest; u32 len; u8 buf[NET_MAX_PACKET]; } *outq;
    u32 outq_n, outq_cap;
    u64 rng;
    u64 bw_free_us;                  // the artificial uplink is busy until then (microseconds of np->now)
    u64 bw_dropped;                  // datagrams its queue dropped

    // a thread that keeps the peers hearing from this one through a frame of the app that takes seconds (netplay.c "away")
    struct NpAway *away;
} Netplay;

// Open the transport and start the lobby. NULL with err on failure.
Netplay *netplay_create(const NetplayConfig *cfg, char *err, size_t errlen);
// Normal mode's content id for a content and asset cache (what HELLO carries; hash 0 if a
// reference match can't be built). Exposed so tests can check it doesn't depend on the import cache.
ContentId netplay_content_id(const SessionContent *c, AssetCache *cache);
void netplay_destroy(Netplay *np);

// One 60 Hz frame at wall time now_ms. `pad` is this machine's input (its stream). Before
// NP_PLAYING it only advances the lobby. Returns the session's step result (SESSION_IDLE before play).
SessionStep netplay_frame(Netplay *np, const PadFrame *pad, bool want_advance, u64 now_ms);
// Queue one lab-mode parameter commit (sm_param.h: a key, an owner, a value) from this machine's primary stream. It is stamped
// on the next tick the stream stamps, applied here when that tick is simulated and by every peer, spectator and replay when
// it arrives (research/ui/lab_commit_wire.md). False when one is already waiting, or while not playing; retry next frame.
bool netplay_commit(Netplay *np, u32 key, u32 owner, f32 value);
// The host changes the room's param pack (0: none) for the matches after this one, while the room is at the character select: the
// choice rides two system frames every peer's session latches (RoomState.pack), the host serves the pack's text to the players that
// lack it, and the next match starts once everyone holds it. False for a player, a watcher, outside the character select, or a pack
// the host's store lacks.
bool netplay_set_pack(Netplay *np, u64 hash);
// Pump the transport without a frame (a render loop that runs faster than 60 Hz may call it).
void netplay_pump(Netplay *np, u64 now_ms);

static inline FSession *netplay_fsession(Netplay *np) { return np->phase == NP_PLAYING ? np->fs : NULL; }
// The caller's side of the open barrier (the app: the match's models are loaded). Default true.
static inline void netplay_set_ready(Netplay *np, bool ready) { np->app_ready = ready; }
static inline void netplay_set_event_cant(Netplay *np, bool cant) { np->event_cant = cant; }
static inline void netplay_set_load_cant(Netplay *np, bool cant) { np->load_cant = cant; }
// Leave the room: a BYE to every peer with this stream's last frames, so they agree on its retirement
// at once instead of waiting out the silence. Call before netplay_destroy (which also leaves the relay).
void netplay_leave(Netplay *np);
const char *netplay_phase_name(NetplayPhase p);
// The plain words for a peer on another build (a HELLO or a room INFO with another NETPLAY_BUILD_ID): which side
// is older and who has to update. `host`: the other side is the room's host (stream 0).
void netplay_build_mismatch(u64 theirs, bool host, char *out, size_t n);
// A monotonic millisecond clock for callers without SDL.
u64 netplay_now_ms(void);
u64 netplay_now_ns(void);
void netplay_sleep_ms(u32 ms);
// The pacing counters since the last take (Netplay.pace), cleared.
// stall_who: the streams a stalled step this frame waited for (gap_blocking); stall_busy: those of them that had said they were in a long
// frame of their own (a "still here" datagram in the last NETPLAY_AWAY_MS + 250 ms: their hitch, not the network)
typedef struct NetplayPace { u32 rollbacks, resim_ticks, depth_max; u64 resim_ns, step_ns; u8 stall_who, stall_busy; } NetplayPace;
NetplayPace netplay_pace_take(Netplay *np);

// A gap (FRONTEND §3.10 "Gaps"): the session waits for peers' input. `waiting` once it has waited NETPLAY_GAP_MS (the pause
// screen), `resuming` during the countdown after it (or a peer's), and the streams it waits for with why. Presentation and the
// host's choice only: the sim never sees any of it.
enum { NP_GAP_LOST = 1,      // nothing at all comes from it (its network, or it crashed)
       NP_GAP_BUSY,          // its app is alive but stuck in a long frame (its "still here" datagrams)
       NP_GAP_LOADING,       // the same while it loads a match
       NP_GAP_DEAF,          // its packets come but carry no new input: it doesn't hear this machine
       NP_GAP_RESUMING };    // it is counting down to resume
typedef struct NetplayGap {
    bool waiting, resuming;
    bool spectating;          // a spectator waiting for the players (no streams named)
    u32 waited_ms;            // how long the stall has lasted
    u32 resume_ms;            // the countdown left (resuming)
    u32 drop_in_ms;           // until the first waited-for player is dropped (waiting)
    u32 drop_ms;              // the room's drop timeout
    u8 who;                   // the streams waited for (a bit each)
    u8 why[NET_MAX_STREAMS];  // NP_GAP_* per stream in `who`
    bool can_drop;            // this machine is the host (netplay_drop)
} NetplayGap;
// False when there is no gap to show (playing on, or not in a room).
bool netplay_gap(const Netplay *np, NetplayGap *out);
// The host drops the players it is waiting for (a bit per stream) now instead of at the timeout: their streams are retired as a
// leaver's (and, on its own relay, they are removed from the room). False for anyone but the host, or nothing to drop.
bool netplay_drop(Netplay *np, u8 streams);
// Tests: this machine's network goes dead for `ms` (nothing sent, nothing received; the app goes on), as a cable pulled out.
void netplay_test_blackout(Netplay *np, u32 ms);
// Tests (NP_LOOP has no away thread): send the away thread's "still here" datagram now, as during a long frame (`loading`: as in
// a match's LOADING).
void netplay_test_away(Netplay *np, bool loading);

// The room this app hosts (NP_RELAY_HOST, hostrelay.h): its UDP port (0 when this app is not the relay), and the host removing a
// player (a lane 0..7) or a spectator (an address 8..15) from the room. The removed peer is told (CLOSED on its side);
// the others retire its stream as they would a peer that went silent. False when not the relay or nobody holds it.
u16 netplay_host_port(const Netplay *np);
bool netplay_kick(Netplay *np, u8 slot);
// The host starting its room before every expected player is in (hostrelay_start_room): false when this app is not the
// relay, the room has started, or fewer than 2 players are in.
bool netplay_start_room(Netplay *np);

// The host changing the room's input delay (NetplayConfig.delay's values) while the room gathers: true when it takes
// (this app made the room and the room has not started).
bool netplay_set_delay(Netplay *np, s32 delay);

// The links of a room this app hosts (3-4 players: research/ui/netplay_hosting_plan.md phase 5, "measure first"): each
// pair of players with the round trip through this host (both legs to the relay) and, between two joiners, what their
// direct probes measured. The host's own links are its legs alone (direct already).
typedef struct NetplayLink {
    u8 a, b;                  // lanes
    u16 via_host_ms;          // RELAY_RTT_NONE: a leg not measured yet
    u16 direct_ms;            // RELAY_RTT_NONE: no answer (or not probed: direct_known false)
    bool direct_known;        // a joiner pair whose probes answered or gave up
    bool host_leg;            // a is the host: the link is direct already
} NetplayLink;
s32 netplay_links(Netplay *np, NetplayLink *out, s32 max);
// The automatic delay the room would get now (a host's estimate before the start, from its relay's round trips), 0 none.
s32 netplay_delay_estimate(Netplay *np, u16 *worst_ms);

// Spectators (FRONTEND §3.11).
static inline bool netplay_watching(const Netplay *np) { return np && np->watching; }
// A spectator asks the host for a lane: seated at the room's next character select, then a player.
void netplay_request_seat(Netplay *np);
// The room's day / night (FRONTEND §3.10 "Day and night"; RoomState.night): only the host (stream 0) changes it. The request is stamped as a night
// frame on its stream at the next tick that isn't a match's or a barrier's (a request made in a match waits for it to end), and every peer applies it
// at that tick. False (nothing asked) from a peer that isn't the host.
bool netplay_request_night(Netplay *np, bool night);
// The host picked the room's theme (content theme index) in the shell's theme list: stamped as a PAD_SYS_THEME frame on the host's
// stream at the next tick outside a match; every peer's room changes to it there (party_theme_select), or at the results when it
// lands in LOADING (RoomState.theme_req). False: not the host.
bool netplay_request_theme(Netplay *np, s32 theme);
// The host's theme rotation (ship plan "Day and night mode"; PartyState.rot_*): the themes the room may move to at a match's end (bit
// per content theme) and repeat (stay on one) or shuffle. Stamped as PAD_SYS_THEMES frames on the host's stream outside matches and
// barriers until the session holds it (fsession_rot_frame); every peer draws the next theme from the same state. Call it each frame
// with the host's settings (cheap when nothing changed). False from a peer that isn't the host.
bool netplay_set_theme_rotation(Netplay *np, u32 allow, bool repeat);
// This machine's player's sim-side input options (sm_inopts.h), its controls profile resolved for each game (ctlp_resolve_all;
// MGAME_COUNT of them): stamped on its stream as PAD_SYS_OPTS frames, outside matches and barriers, until every session holds
// them; a match's descriptor copies the one of the player's fighter's game into their slot (research/ui/controls_plan.md §2).
// Call it again when the profile changes. A watcher's are held until it is seated (it stamps nothing before).
bool netplay_set_input_opts(Netplay *np, const SmInputOpts want[MGAME_COUNT]);
// The room rules over the options (SmInputRule): stamped as PAD_SYS_INRULE frames the same way, by the host only (another peer's
// are held and never stamped; may be called before the room is joined).
bool netplay_set_input_rule(Netplay *np, const SmInputRule *want);
// The host's request not yet stamped (true, *night set), for the shell to show the choice at once.
bool netplay_night_pending(const Netplay *np, bool *night);
// The night pack (sm_path.h; FRONTEND §3.10 "The night pack"). Every peer's HELLO says whether it has it (HS_FLAG_NIGHT_PACK; a
// spectator's HELLO too, and a seat grant carries the spectator's to its lane). The rule, the host's alone: while a seated player
// (a lane present in the room or granted a seat) or a spectator lacks it, the room is at DAY; the host's choice (netplay_request_night)
// is kept and applies again once they leave. The host stamps the change as its ordinary night frame (PAD_SYS_NIGHT on stream 0) at
// the next tick outside a match and a barrier, so every peer and spectator changes at the same tick. A night-only theme the room is
// on then goes to the host's first day theme the same way (PAD_SYS_THEME), and back when night returns (unless the host picked
// another theme in between). True on the host while someone lacks it, with who in `who` ("NIGHT: P3 HAS NO NIGHT PACK").
bool netplay_night_blocked(const Netplay *np, char *who, size_t n);
// NP_LOOP: a datagram for this machine (the test's router calls it).
void netplay_deliver(Netplay *np, const u8 *buf, u32 len);
