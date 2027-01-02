// fsession.h — the frontend session: the unit that rolls back (FRONTEND §3.1). Synced menus, the
// match descriptor and a Sim (engine/core/sm_sim.h), stepped only by PadFrames.
//
// fsession_step is sim code: deterministic, fed only by PadFrames, immutable content and
// MatchAssets. The character select runs inside it, and so does the CSS -> match handoff, so a
// start on a predicted tick rolls back like any other input (slosh RELAY §6.1a).
//
// Games (FRONTEND §3.6, §3.7, M6). The content holds every game whose data this peer has (SSB64
// from the ROM, Melee and Brawl from their discs, Smash 4 from its archive, Ultimate from its data.arc). The character
// select's cells (FRONTEND §3.13) are, by default, one per fighter per game laid out as a vertical slice per game
// (Melee's Fox and Brawl's Fox are two cells); the merged layout (SESSION_CONTENT_CSS_MERGED) keeps one cell per
// canonical fighter (data/fighters.toml) and each player picks which game's Fox with the game picker on their
// panel. A match mixes games only as far as the engine runs the mix
// (match_key_mixed_ok, §3.7; M7a: Melee and Brawl fighters on a Melee stage, with the cross-game
// rules of MatchDesc.xg); the select screen refuses to start any other mix.
//
// Assets and the handoff. A match's MatchAssets are a pure function of its descriptor (the stage
// and the distinct fighters: assetcache.h's MatchKey), but building them is disc I/O and
// allocation, which a tick may not do (ARCHITECTURE §2.1 rule 2). So the handoff is two-phase:
//   1. START on the character select latches the MatchDesc and enters LOADING for
//      FSESSION_LOAD_TICKS ticks. The World is not touched yet.
//   2. Outside the tick, each peer sees LOADING (fsession_pending_key) and makes the assets
//      present: builds them from its own game data, or receives the host's bytes. The driver may
//      hold the session back on the last LOADING tick until they are (fsession_can_enter_match);
//      holding is only "don't advance", which rollback already tolerates.
//   3. The last LOADING tick binds the Sim to the assets (FSessionAssets.get, a lookup), runs
//      sim_init + sim_start_match + sim_rules_enable + sim_set_tiebreak (the descriptor's tiebreak
//      rule and seed), sets the cross-game rules (World.rules.xg_*), and the match begins.
// FSESSION_LOAD_TICKS exceeds the session's input delay plus its prediction cap, so by the tick
// that binds, the descriptor's tick is confirmed: a resim can no longer change which assets it needs.
//
// Snapshots (FRONTEND §3.3). The state is FsState (a padding-free POD) plus the Sim's World up to
// FSESSION_ENTITY_CAP entities: fsession_state_size bytes, fixed. Loading a snapshot rebinds the
// Sim's step context (its MatchAssets) from the loaded descriptor, by the same lookup.
//
// Entities. The fighters take the first slots (sim_start_match: each active port's fighter, in port
// order, followed by the other bodies its game gives it, ARCHITECTURE §2.9: Melee's Nana, the sleeping
// half of Zelda/Sheik; then the double-fruit partners of MSLOT_PARTNER slots) and keep them all match;
// what they spawn (SM_KIND_ARTICLE: projectiles and articles, every game's, sm_article.h) comes and
// goes in the slots after them. A player is a port: its HUD row, stocks and stats follow its active
// body (fsession_player_entity), every body of it scores for it (fsession_body_entity), and a hit by
// an article is credited to its owner (Link.owner, and Melee's damage event tag, since a projectile is
// gone by the time its victim is KO'd).
#pragma once
#include "dayhit.h"
#include "ui/vtrans.h"
#include "assetcache.h"
#include "killframe.h"
#include "manifest.h"
#include "pad.h"
#include "session.h"
#include "sm_player.h"
#include "sm_sim.h"
#include "ui/csslattice.h"
#include "ui/ui.h"

#define SESSION_MAX_PLAYERS UI_MAX_PLAYERS
#define SESSION_MAX_ROSTER 1024    // (game, fighter kind) entries over every game
#define SESSION_MAX_CELLS 1024     // character-select cells: (fighter, game) or canonical fighters (MenuState.pick is an s16)
// Costumes: a roster entry's costumes are its game's own; MenuState.costume and MatchSlot.costume index them (s8).
#define SESSION_MAX_COSTUMES 64    // per fighter
#define SESSION_MAX_COSTUME_TOTAL 8192
#define SESSION_MAX_STACKS 64     // the stage select's stacks (SessionContent.stacks)
#define SESSION_MAX_STAGES 256    // every game's (157 today: Smash 4's 56 Omega forms, Ultimate's 75 with its forms); stage indices are s16 everywhere
                                  // (MenuState, StageSelState, MatchDesc, SessionTheme). A content past it is an error (session_content_assemble).
#define SESSION_STAGE_TRACKS 6     // a stage's own tracks from data/picks.toml (SessionStage.tracks)
#define SESSION_TRACK_ID 48        // a track id's bytes, the terminator included
// A match's music (FRONTEND §3.12 "Music (2026-12-23)"): by day the stage's game music, its picked tracks by the game's odds (each
// track's share in thousandths, MUSIC_W_ONE together: data/music/game_songs.toml through picks_set_music; all 0, equal shares),
// else the game's own pick; at night a coin between that and one song of the night playlist (the content folder's playlist.toml).
// Synced: the shares ride the content table (v25) and the host's picks, the playlist the content table's themes.
#define MUSIC_W_ONE 1000u
// A song's metadata as the popups show it (FRONTEND §3.12 "Song metadata"): its title and its artist or source,
// folded to what the UI font draws (upper-case Latin, other scripts kept as UTF-8: theme_song_text), and whether it has album art. It rides
// the content table, so every peer and spectator shows the same text and layout; the art's pixels stay each
// machine's own (a theme's art is one of its files, agreed like the others; a game track's is the local file).
#define SONG_TEXT 40
typedef struct SessionSong {
    char title[SONG_TEXT];
    char artist[SONG_TEXT];
    s8 art;           // a theme song: the art's file index; a game track: 0 when it has art; -1 none
} SessionSong;
// Entity slots a match may use: the fighters (up to two bodies a player: Popo and Nana, Zelda and
// Sheik, a fighter and its partner), then a pool for what they spawn (projectiles, items, articles:
// SM_KIND_ARTICLE entities, world_spawn). The pool holds four fighters' worst case of the moves the
// games simulate: Sheik's six needles each (a full charge), more than a Fox's or Falco's lasers in
// flight (3 at once from one mashing on the ground) plus an illusion afterimage; a reflected shot
// keeps its slot (frontend_melee_items measures these). Melee itself has no cap for fighter articles
// (Item_802674AC gives them hold kind 8, which Item_8026784C doesn't limit). The two share the World's
// SM_MAX_ENTITIES (a third body of a player, a partner of a Zelda, takes an item slot). Each slot is a
// whole Entity in every snapshot (FRONTEND §2.3).
#define FSESSION_FIGHTER_SLOTS (2 * SESSION_MAX_PLAYERS)
#define FSESSION_ITEM_SLOTS (SM_MAX_ENTITIES - FSESSION_FIGHTER_SLOTS)
#define FSESSION_ENTITY_CAP (FSESSION_FIGHTER_SLOTS + FSESSION_ITEM_SLOTS)
_Static_assert(FSESSION_ENTITY_CAP == SM_MAX_ENTITIES, "the frontend's match uses every entity slot");
#define FSESSION_LOAD_TICKS 30     // > delay 2 + max prediction 8, with room for a round trip
// A seated lane's stream is admitted this many ticks after the tick C its seat took effect (FRONTEND
// §3.11): a peer first sees C confirmed at most max prediction + 1 ticks past it, so the admission is
// always in its future.
#define FSESSION_SEAT_TICKS 30
#define FSESSION_STOCKS 4
// "GAME!" before the results screen: the victory lap and the transition (ui/vtrans.h VT_GAME_TICKS: 133)
#define FSESSION_GAME_TICKS VT_GAME_TICKS
// The GAME! window of the decided match's presentation (FsState.end_kind: vtrans_end_ticks; FSESSION_GAME_TICKS for the engine's own).
#define FSESSION_GAME_TICKS_OF(st) vtrans_end_ticks((st)->end_kind, (st)->end_full)
// The results screens are the victory screens' pool (ui/results_pool.h): each takes START from its own tick.

// The flow (FRONTEND §3.10): CSS -> STAGE (the stage select) -> LOADING -> MATCH -> RESULTS -> CSS.
// SESSION_STAGE is last so the older phases keep their numbers.
// SESSION_EVENT: a special event's screen between the stage select and LOADING (sevent.h).
typedef enum SessionPhase { SESSION_CSS, SESSION_LOADING, SESSION_MATCH, SESSION_RESULTS, SESSION_STAGE, SESSION_EVENT } SessionPhase;

// What a match is made of: small and pointer-free, so it can ride the wire and a replay header.
typedef struct MatchSlot {
    u8 active;
    u8 game;          // ManifestGame
    s16 fighter;      // manifest index (canonical id), -1 if the manifest lacks it
    s16 kind;         // the game's own fighter kind (SSB64 nFTKind, Melee FighterKind, Brawl ftKind,
                      // Smash 4 1.1.7 kind, Ultimate fighter_param_table index)
    s8 costume;       // the roster entry's costume (SessionFighter.ncostumes); the theme costume's is 0
    u8 flags;         // MSLOT_*
    // The player's sim-side input options (sm_inopts.h, research/ui/controls_plan.md §2, §6): their controls profile
    // resolved for this slot's game (FsState.inopts[p][game], staged by their stream's PAD_SYS_OPTS frames), with the
    // room's rules (FsState.inrule) applied, when the descriptor is made (fsession_desc_from_menus). A CPU's are the
    // game's defaults under the room's rules. At the match's start, under a pack that takes the buffer over, the buffer
    // becomes the buffer in a pack (fsession_slot_apply_pack); then bound to the Sim (sim_set_input_opts). All zero:
    // every game's defaults.
    SmInputOpts input;
    // A Mii's special-move loadout (sm_mii.h, packed: two bits a slot, 0 the default 1111): the player's pick for the match's fighter
    // (MenuState.mii), derived with the rest of the descriptor (fsession_desc_from_menus); a variant the game's module doesn't run is
    // the first. Bound to the Sim at the match's start and on a snapshot load (sim_set_loadout); 0 for every other fighter and a CPU.
    u8 loadout;
    u8 _pad[3];
} MatchSlot;
// MSLOT_PARTNER: the player's fighter gets a partner copy that follows it as Nana follows Popo (the
// double-fruit testbed, ARCHITECTURE §2.9; the content's SESSION_CONTENT_PARTNER sets it for everyone).
// MSLOT_THEME: the player chose the room theme's costume (ui.h CSS_COSTUME_DEFAULT with a theme that has
// [[costume]] rules; costume is then 0): presentation recolours costume 0 by the room theme's rules, whichever
// theme the room is on when it draws (FRONTEND §3.18). Nothing in the sim reads it.
// MSLOT_CPU: a CPU player (FRONTEND §3.13 "CPU players"): its input comes from the session's CPU (cpu.h), inside the
// tick, never from its stream; its level (1..9) is in the top four bits (MSLOT_CPU_LEVEL).
enum { MSLOT_PARTNER = 1 << 0, MSLOT_THEME = 1 << 1, MSLOT_CPU = 1 << 2 };
#define MSLOT_CPU_LEVEL(flags) ((s32)((u32)(flags) >> 4))
static inline bool mslot_cpu(const MatchSlot *s) { return s->active && (s->flags & MSLOT_CPU); }

// A to-the-beat match's rotation for one slot (sm_beat.h, research/crossgame.md §20): its fighters in order, the slot's
// own first (game[0], kind[0] are the slot's), each of any game. n < 2: none.
#define MATCH_ROT_MAX 4   // == SM_BEAT_FIGHTERS
typedef struct MatchRot {
    u8 n;
    u8 game[MATCH_ROT_MAX];     // ManifestGame
    s8 costume[MATCH_ROT_MAX];  // -1: the presentation picks (0, or 1 apart from another player's same fighter)
    u8 _pad;
    s16 kind[MATCH_ROT_MAX];    // the game's own fighter kind (MatchSlot.kind)
    u8 _pad2[2];
} MatchRot;

#define MATCH_CYCLE_MAX 8   // == SM_CYCLE_MAX
typedef struct MatchCycle {
    u8 n;
    u8 _pad[3];
    u32 every, defer;
    s16 stage[MATCH_CYCLE_MAX];
    u32 _pad2;
} MatchCycle;

typedef struct MatchDesc {
    u32 seed;
    u8 stage_game;    // ManifestGame
    u8 tiebreak;      // SM_TIEBREAK_* (sm_world.h): who wins a same-frame tie
    s16 stage;        // index into SessionContent.stages
    // The cross-game rules (research/crossgame.md §9), by CSS_XG_* (ui.h): SM_XG_HITLAG_*,
    // SM_XG_TRUMP_*, SM_XG_SIZE_*, SM_XG_GRAB_* (sm_xhit.h), into World.rules.xg_* at the match's
    // start. Zero is every rule's default. They matter only between two games' fighters, and only
    // xgame.hitlag acts yet (M7a); the others are carried for M7b (ledge trump, size) and M7c (grabs).
    u8 xg[4];
    u8 stocks;        // stocks per player; 0 = FSESSION_STOCKS (a descriptor made without the menus)
    // A split match (sm_split.h, research/crossgame.md §18): the first active slot's fighter is side A's, the second's
    // side B's (two players, two different games), `stage` is side A's and split_stage (of split_stage_game) side
    // B's; split_rule the SplitRule bytes (gain, clamp, ease, band, margin; 0 each default). No menu sets it (the
    // app's --split does).
    u8 split;
    u8 split_stage_game;   // ManifestGame
    u8 wide;               // the wide rule (World.rules.wide, sm_wide.h; 0 off): the room theme's `wide` (was explicit padding: MatchDesc rides FsState, which is checksummed bytewise)
    s16 split_stage;       // index into SessionContent.stages
    u8 split_rule[5];
    u8 pve;                // the Subspace Army mode (World.rules.pve; research/brawl/subspace.md section 30): the room theme's game_mode (was explicit padding, as wide)
    MatchSlot slot[SESSION_MAX_PLAYERS];
    // A hybrid player (sm_hybrid.h, research/crossgame.md §19): the slot's fighter is its base, and this its whole
    // definition (the file's hash included), so a descriptor, a snapshot and a recording carry it. on 0: none. No
    // menu sets it (the app's --players G:hybrid=ID does).
    HybridDef hybrid[SESSION_MAX_PLAYERS];
    // A to-the-beat match (sm_beat.h, research/crossgame.md §20): the beat's settings (BeatRule's bytes, on 0: not
    // one) and each slot's rotation. No menu sets them (the app's --players G:F+G:F... --beat does).
    BeatRule beat;
    MatchRot rot[SESSION_MAX_PLAYERS];
    // A video-mask match (sm_vmask.h, research/crossgame.md §21): the rotations above are each player's white and black
    // fighters, beat.mode SM_BEAT_VIDEO; this names the mask (its hash) and the hysteresis. on 0: not one. No menu
    // sets it (the app's --video does).
    VmaskRule vmask;
    // The match's param pack (packlib.h, sm_pack.h; research/ui/modes_and_transitions.md "Param packs"): the hash of the pack
    // every peer binds to the match (sm_pack_hash), 0 for none. It is the room's agreed pack (SessionContent.pack_hash), so a
    // descriptor, a snapshot and a recording name the pack the match was played with.
    u32 _pad3;             // explicit: keeps `pack` 8-aligned (MatchDesc rides FsState, which is checksummed bytewise)
    u64 pack;
    // A stage cycle (sm_cycle.h, research/crossgame.md §23; FRONTEND.md "Stage cycle"): n stages (content stage indices), stage[0] the match's
    // first; a swap to the next every `every` ticks, each waiting up to `defer` ticks for a safe moment, looping. `stage` /
    // `stage_game` above follow the stage in place (the session sets them at each swap: what draws, sounds and the HUD read),
    // and the match's assets are built from stage[0] with the others (fsession_match_key). n < 2: none. No menu sets it (the
    // app's --stage-cycle does).
    MatchCycle cycle;
} MatchDesc;

// What the results screen shows about the last match, kept as it plays (sim-side reads of the World,
// inside the tick, so it rolls back with the session). Explicit padding only.
typedef struct MatchStats {
    u16 kos[SESSION_MAX_PLAYERS];     // KOs scored (credited to the last attacker, as both games do)
    u16 falls[SESSION_MAX_PLAYERS];   // times KO'd
    u16 sds[SESSION_MAX_PLAYERS];     // KO'd with no attacker to credit (self-destructs)
    s8 last_hit[SESSION_MAX_PLAYERS]; // port whose hit the fighter last took, -1 none
    u8 out_order[SESSION_MAX_PLAYERS];// 1 = first eliminated; 0 = still in
    u8 place[SESSION_MAX_PLAYERS];    // results: 0 = 1st (set when the results screen opens)
    u8 _pad0[SESSION_MAX_PLAYERS];    // (was the removed results pose, SSB64's demo motion: the victory screen shows kill frames)
    u8 nout, nplayers, winner;        // winner: lowest port in 1st
    u8 gone;                          // ports whose player left the room during the match (DISCONNECTED)
    u8 _pad[4];
} MatchStats;

// The room, as the session sees it (FRONTEND §3.10): who is in it and the all-ready barrier. Synced:
// changed only by the input stream's system frames (pad.h), so every peer agrees tick for tick.
typedef struct RoomState {
    u8 present;       // streams the barrier waits for (bit per stream); 0 = no barrier (fsession_set_room)
    u8 ready;         // the open barrier: present streams whose ready frame arrived (latched)
    u8 gone;          // streams that left (their gone frames): never present again
    u8 barrier;       // 1 while the current phase's barrier is open (STAGE's entry, LOADING)
    u8 seat;          // lanes granted to spectators (seat frames, FRONTEND §3.11): present at the next CSS
    // The host's change of the room's param pack after the room began (PAD_SYS_PACK frames, at a character select): `pack_set`
    // says `pack` replaces the content's agreed pack (SessionContent.pack_hash) in the next descriptor; pack_hi holds the high half
    // between the two frames.
    u8 pack_set;
    u8 pack_hi_set;
    u8 night;         // the room's DAY (0) / NIGHT (1) (FRONTEND §3.10 "Day and night"): seeded from the host's content flag, changed only by the
                      // host's night frame (PAD_SYS_NIGHT, stream 0). Read it with session_night().
    u32 pack_hi;
    // Streams whose player's input options are on their way (bit per stream; research/ui/controls_plan.md §8 lock-in timing):
    // set by a PAD_SYS_OPTS frame that says more pieces follow (FS_OPT_MORE), cleared by the last piece or the stream's
    // done frame (FS_OPT_DONE). The character select holds START while a joined human's bit is set, so the descriptor
    // never copies half of a player's options (fsession_opts_pending).
    u8 opts_pending;
    // LOADING's streams that can't load the match (their ready frame's cy 1: a game's files or the import cache can't give its
    // assets, FRONTEND "Game files and cache files going missing"): once the barrier closes with any of them, the room goes back
    // to the character select, still locked, instead of the match. 0 outside a LOADING that one said so in.
    u8 load_cant;
    // The host's theme pick and day / night (PAD_SYS_THEME, PAD_SYS_NIGHT) that arrived while the room may not change them (LOADING,
    // a special event, the match: party_theme_phase), held to the first tick it may (the results, or the select screen after a
    // match left from the pause menu): theme_req 0 none, else content theme + 1; night_req 0 none, 1 day, 2 night. A later
    // frame replaces a held one. FRONTEND §5.22 "The theme switch".
    u8 theme_req;
    u8 night_req;
    u64 pack;
} RoomState;

// The stage select (ui/stagesel.c): one player picks (PartyState.picker); pick[picker] is the stage it
// hovers, locked[picker] set on the tick it picks. The other entries stay -1 / 0.
typedef struct StageSelState {
    s16 pick[SESSION_MAX_PLAYERS];    // content stage index, -1 none
    u8 locked[SESSION_MAX_PLAYERS];
    // Half n Half (MenuState.hnh): two stages are picked, the first (the match's left half: MatchDesc.stage) then the second (the right:
    // MatchDesc.split_stage). `second` set: the first is `stage1` and the pick under the cursor is the second; B takes the first back.
    // `stage2` is the second once picked (the match's), -1 before.
    s16 stage1, stage2;
    u8 second;
    // Ticks left of the tab swipe after an L / R or tab change (STAGESEL_SWIPE_TICKS, the app's TAB_SWIPE_S): the tiles slide under
    // the cursor, and the cursor's moves onto other stages make no sound meanwhile (uisnd.c stage_diff: one tick for the page only).
    u8 swipe;
    u8 _pad[2];
} StageSelState;
#define STAGESEL_SWIPE_TICKS 10

// The party flow (research/ui/party_flow.md; ui/party.c, ui/stagesel.c): the room's UI theme, the stage
// select's picker and the three popups. Synced like the menus: changed only inside the tick, from the
// input stream and the content. A popup has one chooser; everyone sees its options and cursor.
enum { PARTY_POPUP_NONE, PARTY_POPUP_TRACK, PARTY_POPUP_THEME = 3 };   // (2 was the removed victory song's)
#define PARTY_MAX_OPTS 8
#define PARTY_POPUP_TICKS 720      // 12 s to choose; then the default
#define PARTY_LOCK_TICKS 75        // the locked choice stays on screen this long before the flow goes on
#define PARTY_GRACE_TICKS 20       // a popup takes no input for its first ticks (a press meant for the screen before)
#define PARTY_NONE 0xFFu
// A stage-track option (PartyState.opt in a PARTY_POPUP_TRACK, PartyState.track): the kind in the top two
// bits, an index below. MENU: keep the theme's menu music. THEME: one of the theme's files (a featured
// track). GAME: the stage's own music from its game's audio adapter (index 0: the one the game picks). PICK: one of
// the stage's game's picked tracks (data/picks.toml [<game>].tracks; the index: its place among that game's in
// SessionContent.css_picks, party_stage_pick), played by the same adapter.
enum { PARTY_TRACK_MENU = 0x00, PARTY_TRACK_THEME = 0x40, PARTY_TRACK_GAME = 0x80, PARTY_TRACK_PICK = 0xC0 };
#define PARTY_TRACK_KIND(t) ((t) & 0xC0u)
#define PARTY_TRACK_INDEX(t) ((t) & 0x3Fu)
enum { PARTY_DID_THEME = 1u << 1 };   // (bit 0 was the removed victory popup's)
typedef struct PartyState {
    u8 theme;          // the room's theme: SessionContent.themes index, PARTY_NONE without one
    s8 picker;         // the stage select's picker (port), drawn when it opens (party_draw); -1 none
    u8 page;           // the stage list's page the picker shows (the tabs: the tab's game, ManifestGame)
    u8 popup;          // PARTY_POPUP_*
    s8 chooser;        // the popup's chooser (port), -1 none
    u8 cursor;         // the highlighted option
    u8 nopt;           // options in opt[]
    u8 locked;         // the choice is made: opt[cursor] (shown until the timer runs out)
    u16 timer;         // ticks left: to choose, then (locked) to show the choice
    u8 preview;        // the chooser's X presses so far (its machine previews opt[cursor]: local audio only)
    u8 track;          // the stage track of the match being set up or played (PARTY_TRACK_*)
    u8 rot_flags;      // the host's theme rotation (PARTY_ROT_*; PAD_SYS_THEMES frames): set, repeat (was the removed victory clip)
    u8 seq;            // popups opened so far (the presentation keys what it plays on it)
    u8 done;           // PARTY_DID_*: this results screen's theme popup ran
    u8 prev_dir;       // the chooser's last menu direction (1 up, 2 down, 3 left, 4 right): moves are edges
    u8 opt[PARTY_MAX_OPTS];   // the options: PARTY_TRACK_* / a theme index
    u8 next_theme;     // the next theme, drawn or chosen over the results (PARTY_NONE none): it becomes `theme`
                       // when the results are left, so the results stay on the match's theme
    // The results screen's taunt (results_generic.c, fsession.c results_actions): the winner's last taunt input there, for the pose-by-name box (the
    // winner's real fighter in the sandbox, resactor.h, reads the winner's synced pad frames itself). rtaunt 0 none, else
    // 1 up / 2 side / 3 down (RTAUNT_*); rtaunt_at the results tick it began (low 16 bits, little endian), that box plays it from there.
    u8 rtaunt;
    u8 rtaunt_at[2];
    // The room's theme rotation (ship plan "Day and night mode"; party_open_theme): the themes the host lets appear (bit per
    // SessionContent.themes index; meaningful once PARTY_ROT_SET) and those the shuffle has played since its list last ran
    // out (the room's theme counts as played). 24 bits each (SESSION_MAX_THEMES), little endian, like rtaunt_at.
    u8 rot_allow[3];
    u8 rot_played[3];
    // The stage select's special event (sevent.h): what its Random tile is (SEVENT_*, drawn as it opens), and in SESSION_EVENT the clock at the
    // press that ends the screen plus one (little endian, 0 none) and whether a machine said it can't show it.
    u8 event;
    u8 event_skip;
    u8 event_out[2];
    u8 _pad_rot[2];
} PartyState;
// PartyState.rot_flags: SET once the host's PAD_SYS_THEMES frame arrived (before it every theme may appear); REPEAT keeps the
// room on its theme (the host's "repeat one"; without it the room shuffles).
enum { PARTY_ROT_SET = 1u << 0, PARTY_ROT_REPEAT = 1u << 1 };
static inline u32 party_rot_u32(const u8 *b) { return (u32)b[0] | (u32)b[1] << 8 | (u32)b[2] << 16; }
static inline void party_rot_put(u8 *b, u32 v) { b[0] = (u8)v, b[1] = (u8)(v >> 8), b[2] = (u8)(v >> 16); }
enum { RTAUNT_NONE, RTAUNT_UP, RTAUNT_SIDE, RTAUNT_DOWN };
#define RTAUNT_MAX_AGE 1800u   // a taunt older than this many results ticks is over whatever it was (the 16-bit tick wraps)
// The winner's taunt on the results screen at results tick t: the kind (RTAUNT_*, 0 none) and how many ticks it has played (*age).
static inline s32 party_results_taunt(const PartyState *p, u32 t, u32 *age)
{
    u32 at = (u32)p->rtaunt_at[0] | (u32)p->rtaunt_at[1] << 8, a = (t - at) & 0xFFFFu;
    if (age) *age = a;
    return p->rtaunt && a < RTAUNT_MAX_AGE ? p->rtaunt : RTAUNT_NONE;
}

// A CPU player's memory between ticks (cpu.c): what it decided and how long that holds. Synced (in FsState), so every
// peer, spectator and resimulation runs the same CPU. Explicit padding only.
typedef struct CpuBrain {
    u8 plan;          // CPU_PLAN_* (cpu.c)
    u8 left;          // ticks the plan still holds
    u8 age;           // ticks since it was decided
    s8 dir;           // the plan's direction (-1 left, 1 right)
    u8 offstage;      // ticks spent off the stage this time (recovery), or on the ledge
    u8 upb;           // the up special went out this time off the stage
    u16 seq;          // decisions made (salts its draws)
    s16 ground_y;     // canonical height it last stood at (where recovering aims)
    u8 held;          // ticks held still against a wall in the air (a wall cling: cpu.c lets go of it)
    u8 _pad[5];
} CpuBrain;

// The snapshotted part besides the World. Explicit padding only: its bytes are checksummed.
typedef struct FsState {
    u64 tick;
    u64 phase_tick;   // tick the current phase began (LOADING: the descriptor's tick)
    u32 phase;        // SessionPhase
    u32 timer;        // LOADING: ticks left; MATCH: ticks since the game was decided (0 = playing)
    u32 seed;         // session seed (START's)
    u32 match_count;  // matches begun
    RoomState room;
    StageSelState stagesel;
    u32 content_epoch;// which content the session runs on (fsession_schedule_content); 0 = fsession_init's
    u8 _pad_v[SESSION_MAX_PLAYERS + 4];   // (was the removed game variant; padding to 8 bytes: RoomState grew by the seats, FRONTEND §3.11)
    PartyState party; // the theme, the stage picker and the popups (research/ui/party_flow.md)
    MenuState menus;
    MatchDesc desc;
    MatchStats stats;
    CpuBrain cpu[SESSION_MAX_PLAYERS];   // the CPU players' (MSLOT_CPU), reset when a match begins
    // The players' hybrid definitions (sm_hybrid.h, research/crossgame.md §19), set before the session runs (the
    // app's --players G:hybrid=ID; no menu sets them): a match's descriptor takes a player's while its pick is the
    // definition's base. on 0: none.
    HybridDef hybrid[SESSION_MAX_PLAYERS];
    // A to-the-beat match's settings and the players' rotations (sm_beat.h, research/crossgame.md §20), set before the
    // session runs (the app's --beat and --players G:F+G:F...): a match's descriptor takes them while each pick is its
    // rotation's first fighter. beat.on 0: none.
    BeatRule beat;
    MatchRot rot[SESSION_MAX_PLAYERS];
    VmaskRule vmask;  // a video-mask match's (sm_vmask.h), set with beat (mode SM_BEAT_VIDEO) and rot; on 0: none
    // The last match's kill frames (killframe.h: the candidates, the KOs credited, the winner's last hit, the decision),
    // kept as it plays like MatchStats; the victory screen's scene is a pure function of it (kf_shot_at).
    KillLog kills;
    // Each player's sim-side input options per game (sm_inopts.h, research/ui/controls_plan.md §2): their controls
    // profile resolved for each game, as their own stream's PAD_SYS_OPTS frames last said (fsession_opts_frame; the
    // app's --input-opts before a local session runs). A match's descriptor copies the one of the player's fighter's game
    // into its slot. Cleared when the stream leaves the room. All zero: every game's defaults.
    SmInputOpts inopts[SESSION_MAX_PLAYERS][MGAME_COUNT];
    // The room's rules over those options (sm_inopts.h SmInputRule: per option players choose / everyone game default /
    // forced value): SM_INRULE_NEW_ROOM at fsession_init, changed by the host's PAD_SYS_INRULE frames (stream 0;
    // fsession_inrule_frame) or, before a local session runs, the app's --room-input-rule. Applied over every slot
    // when a descriptor is made.
    SmInputRule inrule;
    u8 end_kind;      // MATCH, decided: the match end's presentation (ui/vtrans.h VTE_*: the engine's, or the stage game's own),
                      // chosen at the decision from synced state (vtrans_end_kind_for); it paces the victory lap and the GAME! window
    u8 end_full;      // MATCH, decided: VTE_ULT's records at full pace after the decision (vtrans_end_full)
    u8 end_lead;      // MATCH, decided: the ticks the stage game's GAME! sign was up before the decision (the final blow's close-up)
    u8 closeup_kind;  // MATCH, not decided: the final blow's close-up (ui/vtrans.h VTC_*; VTC_NONE: none), set at the hit from
                      // synced state (the victim's game's GameModule.ko_predict, the stage's game, the room's day / night)
    u16 closeup;      // its tick (1 on the tick after the hit's step; ui/vtrans.h): the sim is stepped on its schedule
    s16 closeup_victim, closeup_attacker;   // the two fighters' entity indices at the hit (the camera's subjects)
    u8 closeup_stop;  // the hit's stop (Smash 4's zoom holds through it)
    u8 cine_end;      // the match was decided while the MLG cinematic ran (set at the decision, valid through the results, cleared at the next match;
                      // app/mlgdirector.h mlgdir_ended_with_cine); a byte of the former explicit pad: MatchDesc holds a u64 now (its pack), so the state is a multiple of 8
    // The MLG final blow nobody predicted: the REWIND (ui/mlgcine.h "the rewind"; PB-MLG-REWIND).
    u32 hit_tick[SESSION_MAX_PLAYERS];   // MATCH: each player's last damaging hit by an opponent: the World tick after its step (0: none this stock)
    u32 closeup_hit;  // a rewind: the World tick of the hit it plays back from (the KO's is World.tick, frozen through the hold)
    u16 closeup_rw;   // a rewind: the close-up counter's last held tick (the sim does not step through it; ui/mlgcine.h mlgcine_rw_hold), 0: not a rewind
    s16 hit_body[SESSION_MAX_PLAYERS];   // the entity that hit landed on, and the attacker's body (a KO puts the victim's body out: read at the hit), -1 none
    s16 hit_by[SESSION_MAX_PLAYERS];
    u8 cine_ran;      // the MLG cinematic started in this match (a predicted one that gave up counts: it plays once)
    u8 hit_stop[SESSION_MAX_PLAYERS];    // the hitlag of that hit
    u8 _pad_rw[5];
    DayHitPlan dh;    // RESULTS, day: the finishing blow's plan (dayhit.h), made when the scene's World is built (fsession.c day_scene_begin)
} FsState;

// Immutable content every peer must agree on before play. The sim-visible part (games, roster
// kinds and ok flags, cells, stages, the defaults) is fsession_content_table; labels are
// presentation only.
typedef struct SessionFighter {  // one fighter of one game
    s32 game;         // ManifestGame
    s32 kind;         // the game's own fighter kind (SSB64 nFTKind, Melee FighterKind, Brawl ftKind)
    s32 fighter;      // manifest index or -1
    char label[24];   // upper-case display name
    bool ok;          // offered: the game module runs it (manifest status for Melee and Brawl)
    bool avail;       // this copy of the game has the fighter's data (a part's; an assembled content
                      // holds available fighters only: the others' cells are hidden)
    u8 status;        // ManifestStatus: the select screen marks unverified fighters
    u8 specials;      // ManifestSpecials: the select screen marks trace-checked special moves
    u8 ncostumes;     // its costumes: 1..SESSION_MAX_COSTUMES
    u16 costume0;     // its first costume in SessionContent.costume
} SessionFighter;

// One costume of a roster entry.
typedef struct SessionCostume {
    s16 slot;         // the game's own costume number (Ultimate c104 -> 104)
    s16 ui;           // the UI's colour number for its art, -1 = slot
} SessionCostume;

typedef struct SessionCell {     // one character-select cell: a fighter of one game (slices), or a canonical fighter (merged)
    s32 fighter;                 // manifest index or -1
    char label[24];
    s16 entry[MGAME_COUNT];      // its roster entry in each game, -1 = not in that game (slices: only its own game's)
    s8 game;                     // slices: its game (ManifestGame); merged: -1 (derived: session_cell_game)
    u8 _pad[3];
} SessionCell;

typedef struct SessionStage {
    s32 game;         // ManifestGame
    s32 gkind;        // the game's stage id: SSB64 ground kind; Melee index for match_melee_stage;
                      // Brawl index for match_brawl_stage; Smash 4 index for match_sm4sh_stage;
                      // Ultimate index for match_ult_stage
    char label[32];
    bool ok;          // it imports
    // its own tracks (data/picks.toml's stage_tracks, picks.h): the stage-track popup's PARTY_TRACK_GAME
    // options 1..ntracks, played by its game's audio adapter (track ids of that game)
    u8 ntracks;
    char tracks[SESSION_STAGE_TRACKS][SESSION_TRACK_ID];
    SessionSong tmeta[SESSION_STAGE_TRACKS];   // each one's metadata (empty title: the id is shown)
    // each track's share of the stage's game music in thousandths (the game's odds normalised, MUSIC_W_ONE together; all 0: equal
    // shares): data/music/game_songs.toml through picks_set_music (v25)
    u16 tw[SESSION_STAGE_TRACKS];
} SessionStage;
// A stage only a special event's match is played on (Brawl's MATCH_BRAWL_STAGE_TABUU, Tabuu's arena): in the content (the event's match names it), kept
// whatever the picks govern, never offered by the stage select (its strip, its grid, Random) or a mix
static inline bool session_stage_event_only(const SessionStage *st) { return st->game == MGAME_BRAWL && st->gkind == MATCH_BRAWL_STAGE_TABUU; }

// A UI theme as the synced flow sees it (research/ui/party_flow.md; theme.h reads the definitions). Themes
// are presentation: nothing here reaches the World. What the synced screens read (which stages are featured,
// the stage tracks there are to choose from, the labels they show) rides the content
// table, so every peer and spectator offers the same options; the files themselves stay each machine's own
// (theme.h, the app's theme player). A theme is named by `id`, its definition's hash: two peers have "the
// same theme" when their definitions are byte-identical, and a file when its content hash agrees.
#define SESSION_MAX_THEMES 24          // (the content exchange's summary carries 16 bytes a theme, as many as fit cxchg.h's 480)
#define THEME_MAX_FILES 64             // files one definition names (a bit each in SessionTheme.files)
#define THEME_MAX_FEATURED 8
#define THEME_LABEL 16
#define THEME_MAX_SONGS 32             // songs with metadata a theme carries (its menu music, tracks, clips)
#define THEME_MAX_PLAYLIST 32          // songs of the night playlist a theme carries (the content folder's playlist.toml, the same for every theme)
#define THEME_MUSIC_MENU 100           // a weird theme's `music = ["menu"]`: the match plays the menu's song (SessionTheme.music[], a "file index" past every real one)
#define THEME_SET_TRACKS 8             // a weird theme's set tracks (theme.toml `music`)
#define THEME_MAX_SET 8                // a weird theme's set stage and its alternatives (theme.toml `stage`, `stage_alt`)
// Background presets (theme.toml `background`): the CSS agent's css_bg_set takes the name; the synced
// screens (stage select, popups) tint by the id. THEME_BG_IMAGE: an image file of the theme's.
enum { THEME_BG_DEFAULT, THEME_BG_RAINBOW, THEME_BG_NIGHT, THEME_BG_SUNSET, THEME_BG_GRID, THEME_BG_IMAGE, THEME_BG_FLAG, THEME_BG_MELEE_MENU, THEME_BG_BRAWL_CSS, THEME_BG_BRAWL_SUBSPACE,
       THEME_BG_SSB64_CSS, THEME_BG_SM4SH_FLAME, THEME_BG_ULTIMATE_FLAME,
       THEME_BG_TROPHY_MELEE, THEME_BG_TROPHY_BRAWL, THEME_BG_TROPHY_SM4SH, THEME_BG_MLG, THEME_BG_DMCA, THEME_BG_ROSTER_SSB64,
       THEME_BG_ULTIMATE_SMASH, THEME_BG_SM4SH_CSS, THEME_BG_SM4SH_SKY, THEME_BG_ULTIMATE_CSS, THEME_BG_COUNT };   // (new ones last: the older ids keep their numbers)
extern const char *const kThemeBgNames[THEME_BG_COUNT];   // "default", "rainbow", "night", "sunset", "grid", "image", "flag", "melee_menu", "brawl_css", "brawl_subspace",
                                                          // "ssb64_css", "sm4sh_flame", "ultimate_flame", "trophy_rain:melee", "trophy_rain:brawl", "trophy_rain:sm4sh", "mlg", "dmca", "roster_spin:ssb64",
                                                          // "ultimate_smash", "sm4sh_css", "sm4sh_sky", "ultimate_css"
enum { THEME_CINE_NONE, THEME_CINE_MLG, THEME_CINES };   // SessionTheme.cine (MLG: ui/mlgcine.h)
// SessionTheme.mode: the theme is a special mode (theme.toml `game_mode`): HALF, Half n Half (every player picks two fighters and the room two stages, a split
// match: ui/css.c "Half n Half", research/crossgame.md §18); PVE, the Subspace Army (waves of Brawl's Subspace enemies, MatchDesc.pve / MatchRules.pve; research/brawl/subspace.md
// section 30). Another mode's value is added here (the content table's v21 byte).
enum { THEME_MODE_NONE, THEME_MODE_HALF, THEME_MODE_PVE, THEME_MODES };
typedef struct SessionTheme {
    u64 id;                            // the definition's hash
    char label[24];                    // its name, upper case
    u64 files;                         // the files every peer has (bit per file index of the definition)
    u64 fhash[THEME_MAX_FILES];        // each file's content hash (0 absent): the exchange's check, not in the table
    u8 bg;                             // THEME_BG_*
    u32 requires;                      // ManifestGame bits a content must have to offer it (theme.toml `requires`; 0 any):
                                       // session_content_attach_themes leaves it out of a content without them
    s8 menu;                           // the menu music's file index, -1 none
    s8 menu_alt;                       // theme.toml `menu_alt`: the song a share of the visits to the select screen play instead (file index, -1 none)
    u16 menu_alt_pm;                   // ... and its share in thousandths (menu_alt_chance 0.2 -> 200); party_menu_file draws between the two
    u8 nfeatured;
    s16 featured[THEME_MAX_FEATURED];  // featured stages: content stage index (resolved; -1 not in this content)
    u8 costume;                        // the definition has [[costume]] rules: the select screen offers a "theme"
                                       // costume, every fighter's default (ui.h CSS_COSTUME_DEFAULT)
    // featured stage keys as the definition names them, resolved against a content's stages by
    // session_content_attach_themes ("melee:battlefield": the game key and the stage's label or id)
    u8 fgame[THEME_MAX_FEATURED];
    char fkey[THEME_MAX_FEATURED][20];
    char flabel[THEME_MAX_FILES][THEME_LABEL];   // the files' display names (the popups' option labels)
    // song metadata (theme.toml [[song]], the content folder's songs.toml): the files that have some
    u8 nsongs;
    s8 sfile[THEME_MAX_SONGS];
    SessionSong song[THEME_MAX_SONGS];
    // the night playlist (the content folder's playlist.toml; every theme carries the same songs in the same order, FRONTEND §3.12
    // "Music (2026-12-23)"): its songs' file indices, those every peer has
    u8 nplay;
    s8 play[THEME_MAX_PLAYLIST];
    // A weird theme (theme.toml `night_only`, `stage`, `stage_alt`, `music`; data/themes/README.md "Weird themes"): offered at
    // night only (session_theme_offered), and with a set stage the room skips the stage select and goes straight to it
    // (party_weird_stage) with one of the set tracks. The stage keys (the set stage, then the alternatives in order) are
    // resolved by session_content_attach_themes into set_stages (content stage indices, -1 where this content lacks one);
    // music holds the set tracks every peer has (file indices, -1 none).
    u8 night_only;
    u8 nset;
    s16 set_stages[THEME_MAX_SET];
    u8 sgame[THEME_MAX_SET];
    char skey[THEME_MAX_SET][20];
    s8 music[THEME_SET_TRACKS];
    u8 cine;                           // theme.toml `ko_cinematic` (THEME_CINE_*): the final blow's cinematic, paced by the session
    u8 wide;                           // theme.toml `wide` (World.rules.wide: 0 or 101 .. 250; v22)
    u8 mode;                           // theme.toml `game_mode` (THEME_MODE_*): the room's special mode (v21)
                                       // (FsState.closeup_kind), so every peer has it
} SessionTheme;
// A machine's themes before a content takes them: theme.h fills one from its folder; netplay narrows it to
// what every peer has. `first`: the theme the room starts on (the host's pick), by id (0: the first).
typedef struct SessionThemeSet {
    s32 n;
    SessionTheme t[SESSION_MAX_THEMES];
    u64 first;
} SessionThemeSet;

// SessionContent.flags: match rules every peer must agree on (they ride the content table).
// SESSION_CONTENT_CSS_MERGED: the character select's merged layout (one cell per canonical fighter, a game picker on
// each player's hexagon); without it (the default) a cell per fighter per game, in a vertical slice per game
// (FRONTEND §3.13). It decides the cells and the lattice, so it rides the content (`--css-layout`, settings
// `css_layout`; in netplay the host's).
// SESSION_CONTENT_PARTY_CHOOSE: the next-theme popup lets a player choose; without it (the
// default for now) it is drawn at random with no popup. The stage-track popup is unaffected.
// SESSION_CONTENT_XG_BAR: the cross-game rules' toggles on the select screen, above the stock count (off it by default for now).
// SESSION_CONTENT_NO_COUNTDOWN: matches start at once, without the entrances and the countdown (sm_start.h): tests
// that script a match tick by tick from its first.
// SESSION_CONTENT_CSS_POSTER: the character select's poster layout (csslattice.h "The poster layout"): one game's fighters as tall
// rectangles round a central block, the room's UI theme asking for it (theme.toml `character_select`). Only with the slices
// layout and a content of one game's cells; otherwise the flag has no effect and the hex lattice is built.
// SESSION_CONTENT_CSS_TRAIN: the character select's train layout (csslattice.h "The train layout"): every cell's full-body render
// standing in overlapping rows, the room's UI theme asking for it (`character_select = "train"`, or --css-train). Any content; the
// poster wins when both are set and the poster applies.
// SESSION_CONTENT_CSS_PROFILE: the character select's profile layout (ui/cssprofile.h; `character_select = "profile"`, --css-profile): a tall
// rectangle per joined player with a games list and a fighters list (each player's own) beside the live model in profile. Presentation AND input
// mapping over the same MenuState (D-pad and stick walk the lists instead of a free cursor). Any slices content; wins over the train flag.
// SESSION_CONTENT_NIGHT: the room starts at night (the shell's day / night button, LocalSettings.night); it only seeds RoomState.night in
// fsession_init, the host's in netplay (the content rounds take the flags of stream 0). Later changes are night frames, not the table's.
enum { SESSION_CONTENT_PARTNER = 1 << 0, SESSION_CONTENT_CSS_MERGED = 1 << 1, SESSION_CONTENT_PARTY_CHOOSE = 1 << 2,
       SESSION_CONTENT_XG_BAR = 1 << 3, SESSION_CONTENT_NO_COUNTDOWN = 1 << 4, SESSION_CONTENT_CSS_POSTER = 1 << 5,
       SESSION_CONTENT_CSS_TRAIN = 1 << 6,
       SESSION_CONTENT_NIGHT = 1 << 7,
       SESSION_CONTENT_CSS_PROFILE = 1 << 8,
       SESSION_CONTENT_SSS_CLASSIC = 1 << 9 };   // SSS_CLASSIC: the stage select's earlier layout (a close-up on the left, the tiles in pages: ui/stagesel.c) instead of the stacks' grid   // PROFILE: the profile layout (ui/cssprofile.h): a tall rectangle per player, two lists and the live model in profile   // NIGHT: the room starts at night (RoomState.night; netplay: the host's, as the other rules)

// The games' picked tracks (data/picks.toml [<game>].tracks, picks.h; FRONTEND §3.12 "Picked tracks by day"): a match on a stage of
// that game may play one by day (party_music_pick). A track is a game's own, played by that game's sound from the user's files.
#define SESSION_CSS_PICKS 256
typedef struct SessionCssTrack {
    u8 game;                            // ManifestGame: the copy that plays
    u8 list;                            // ManifestGame: whose picked list it is in (the game of the stages that draw it)
    char id[SESSION_TRACK_ID];
} SessionCssTrack;

typedef struct SessionContent {
    const Manifest *manifest;           // may be NULL
    u32 games;                          // bit per ManifestGame whose data this content has
    u32 flags;                          // SESSION_CONTENT_*
    s32 default_game;                   // ManifestGame the select screen starts players on
    s32 css_cols;                       // character-select grid columns
    s32 nroster;
    SessionFighter roster[SESSION_MAX_ROSTER];
    // every roster entry's costumes
    s32 ncostume;
    SessionCostume costume[SESSION_MAX_COSTUME_TOTAL];
    s32 ncells;
    SessionCell cells[SESSION_MAX_CELLS];  // grid order
    s32 nstages;
    SessionStage stages[SESSION_MAX_STAGES];
    s32 default_stage[MGAME_COUNT];     // per game, -1 without that game
    // The stage select's stacks (data/stage_select.toml, stagelist.h; FRONTEND §3.12 "The stacks"): its tiles in screen order, each
    // the same stage in several games, as content stage indices in the file's order (the first one the match can be played on is
    // the tile's), -1 past the last. None (nstacks 0): every offered stage is a tile of its own. Rides the content table (v17) and
    // the host's picks (picks.h), so every peer and spectator has the host's.
    s32 nstacks;
    s16 stacks[SESSION_MAX_STACKS][MGAME_COUNT];
    // the UI themes the room offers (session_content_attach_themes), sorted by (label, id); the session
    // starts on theme_first
    s32 nthemes;
    SessionTheme themes[SESSION_MAX_THEMES];
    s32 theme_first;
    // The room's param pack (the host's choice, agreed in the content round: netplay.h): its hash, 0 for none. Every match the
    // session starts uses it (MatchDesc.pack). A machine that lacks the pack is sent it before the room plays.
    u64 pack_hash;
    u32 events;                         // the special events the room may draw (sevent.h, 1 << SEVENT_*): every peer's files can show them
    // The games' picked tracks (session_content_apply_picks; party_music_pick draws among the stage's game's by day): the host's
    // picks in list order, each as the copy of its song a game of this content has (the agreed content: every peer has the game),
    // with the list it came from. Rides the content table (v26; the list since v27).
    s32 ncss_picks;
    SessionCssTrack css_picks[SESSION_CSS_PICKS];
    CssLattice css;                     // derived from the cells (css_lattice_build): the select screen's lattice
} SessionContent;

// Assets for the handoff and for rebinding after a snapshot load: a lookup, never a build that
// could differ between peers (assetcache.h). NULL = not present.
typedef struct FSessionAssets {
    const MatchAssets *(*get)(void *user, const MatchKey *k);
    void *user;
} FSessionAssets;

// Presentation hooks (the audio layer, engine/audio/au_fx.h; the visual effects, engine/fx/vfx.h): the
// Sim's cosmetic events, bracketed by the step that emitted them (keyed by st.tick before the step),
// and every snapshot load (with the next tick it will simulate). Context only: never snapshotted,
// never hashed, and nothing here changes what the session computes; NULL functions are skipped. A
// session without them (the tests, smpeer, a peer without audio) runs the same bytes. Each presenter
// has its slot (FSESSION_PRESENT_*); every one sees every event.
enum { FSESSION_PRESENT_AUDIO, FSESSION_PRESENT_VISUAL, FSESSION_PRESENT_TRIP /* app/tripfx.h */, FSESSION_PRESENTERS };
struct FSession;   // (FSessionPresent.gone: the session, before its typedef)
typedef struct FSessionPresent {
    void *user;
    void (*step_begin)(void *user, u64 tick);
    void (*event)(void *user, const SimEvent *ev);
    void (*step_end)(void *user, u64 tick);
    void (*loaded)(void *user, u64 next_tick);
    // The session is being freed (fsession_free, before anything goes): the presenter lets go of every pointer into it
    // (the app's audio and effects kept the session and read it on their next frame: a freed session read there
    // crashed the Windows build after a match). NULL: nothing to let go of.
    void (*gone)(void *user, struct FSession *s);
} FSessionPresent;

// Content epochs kept for a rollback or a rewind across a content change (fsession_schedule_content).
#define FSESSION_EPOCHS 4
typedef struct FSessionEpoch { const SessionContent *c; u32 epoch; u64 at_tick; } FSessionEpoch;

typedef struct FSession {
    FsState st;
    // --- context: never snapshotted, never hashed ---
    const SessionContent *content;          // epochs[st.content_epoch % FSESSION_EPOCHS].c
    FSessionEpoch epochs[FSESSION_EPOCHS];   // by epoch % N
    u64 switched_at;                         // the tick (st.tick at its step) the latest content change took effect
    u32 switched_epoch;                      // its epoch (0: none yet)
    FSessionAssets assets;
    FSessionPresent present[FSESSION_PRESENTERS];
    bool assets_missing;     // the handoff found no assets (a driver bug: see fsession_can_enter_match)
    UiDrawList dl;           // the synced surfaces' draw list for the latest tick (the UI's pose)
    // The pause menu's local state (ui/pausemenu.h), set by the app: whether this machine's lab panel is up (LAB MODE's ON / OFF) and the
    // row under its mouse plus one (0 none). Presentation only: drawn, never read by the tick's logic.
    bool lab_shown;
    u8 pause_hover;
    // A room's session (netplay.c, spectate.c; set after fsession_init): the same on every peer of the room, so the pause menu's
    // rows that depend on it (pausemenu_has_lab) agree. False for a local match.
    bool networked;
    // --- the World lives in the Sim (last: large) ---
    Sim sim;
    // A video-mask match's mask (sm_vmask.h; fsession_set_vmask): the Sim reads it while the descriptor's hash is its.
    const VMask *vmask;
    // The kill frames' poses (killframe.h KfStore: presentation, never snapshotted or hashed; made on the first match
    // step, released by fsession_free; kept across fsession_init).
    KfStore *kf;
    // The snapshot ring's extent (fsession_iface's save and load, netplay's): the most entity slots the World has had in use
    // over this FSession's life (Sim.entity_hw, the loads' too). The World's slots from here up are all zeros, so a ring slot
    // (zeroed when made, written only by these saves) holds the same bytes whether they are copied or not. Kept across
    // fsession_init. Context: never snapshotted or hashed.
    s32 snap_hw;
    struct ResActor *actor;   // the results screen's winner as a real fighter (resactor.h): context, never snapshotted or hashed
    // The results' LIVE winner (reslive.h): the match's own World runs on into the results (fsession.c results_handoff). rflat: the match's assets with the
    // very long flat floor in place of the stage (built when the handoff needs it, for rflat_src: the match's assets it copies); rlive: the winner box's camera.
    // Context, never snapshotted or hashed: both are functions of the synced state (World.rules.results) and the pad frames.
    struct MatchAssets *rflat;
    const struct MatchAssets *rflat_src;
    struct ResLive *rlive;
    // The machine's packs (packlib.h; fsession_set_packs): a match whose descriptor names a pack binds it from here, and cannot
    // start without it (fsession_can_enter_match). NULL: no packs on this machine.
    struct PackStore *packs;
    // Debug PvE (the app's `--pve-enemy brawl:primid[,..]|brawl:random[:SEED] --pve-count N`; research/brawl/subspace.md §20): the Subspace enemy kinds (Brawl's kind list,
    // brawl_enemy.h: a byte each, kind + 1; all zero none) and how many the match's start brings, taken in turn or (pve_draw) each drawn from the list by the match seed and
    // pve_seed. Context, not match state: every match this session starts adds Brawl's enemy data to its assets (MatchKey.enemies) and puts the enemies in play after the
    // fighters. Off (all zero) it changes nothing. Local only (a netplay peer that doesn't set it would not agree on the assets).
    u8 pve_enemy[MATCH_KEY_ENEMIES];
    s32 event_force;   // dev: every stage select offers this special event (sevent.h; the app's --event). Local only, like pve_enemy.
    u8 pve_count;
    bool pve_draw;
    u32 pve_seed;
    // Debug boss fight (the app's `--boss melee:masterhand [--boss-hp N] [--boss-level L]`; research/melee/boss.md): the boss's Melee fighter kind + 1 (0 none), its difficulty
    // (0..5, the stamina table's index) and its stamina when the app sets one (0: the table's). Context like pve_enemy: local only, off by default.
    s32 boss_kind;
    s8 boss_level;
    s32 boss_hp;
    s32 boss_force;   // --boss-attack: the attack state (kStates of melee_ft_masterhand.c) the hand starts whenever it waits, 0 none (debug: to look at one attack)
    // Ports (a bit each) whose CPU slot is steered from outside the session: the Rhythm Game's conductor (rhgmode.c) writes their pads and
    // the engine's CPU (cpu_think) leaves them alone. Context like pve_enemy: local only, 0 by default (every CPU slot thinks for itself).
    u32 cpu_external;
} FSession;

// The engine's game id (sm_assets.h SmGame) for a ManifestGame.
static inline GameId fsession_sm_game(s32 mgame) { return (GameId)(mgame + 1); }
// A ManifestGame's module (GameModule.bodies: what a player of a fighter brings), NULL none.
const GameModule *fsession_game_module(s32 mgame);

// One of a player's fighter bodies: in play, dormant (a sleeping Nana, the inactive half of
// Zelda/Sheik), or put out by the stock rules (sim_rules turns an eliminated player's bodies to
// SM_KIND_NONE but keeps their port; a despawned article's slot is marked freed).
static inline bool fsession_body_entity(const Entity *e)
{
    return (e->kind == SM_KIND_FIGHTER || e->kind == SM_KIND_DORMANT || (e->kind == SM_KIND_NONE && !e->link.freed)) &&
           e->fighter.port >= 0 && e->fighter.port < SESSION_MAX_PLAYERS;
}
// A player's entity: its active body (the HUD's, the stock's; sm_player.h).
static inline bool fsession_player_entity(const World *w, const Entity *e)
{
    return fsession_body_entity(e) && player_is_active(w, e);
}
// Half n Half: which of its player's pair (MatchDesc.rot, n = 2) a body is: 0 the first pick (the slot's, side A's: the left
// stage's), 1 the second (side B's); -1 outside a pair split. It is the body's side, not its body index: a player that starts on
// side B (the second, fourth, ...) leads with its second pick (research/crossgame.md §18.12). The HUD's art and the bodies'
// costumes follow it.
static inline s32 fsession_split_pick(const MatchDesc *d, const World *w, const Entity *e)
{
    const s32 port = e->fighter.port;
    if (!w->split.on || !d->split || port < 0 || port >= SESSION_MAX_PLAYERS || d->rot[port].n != 2) return -1;
    return split_side_of(w, e) ? 1 : 0;
}
// The port a hit by entity `i` scores for: a fighter's own; an article's owner's, through its Link
// (a reflected shot names its reflector), -1 when that is gone or not a player.
s32 fsession_attacker_port(const World *w, s32 i);
// The port a logged hit scores for: its HitEvent.owner (the fighter its attacker was credited to at
// the hit, sm_article.h), valid after the article is gone; -1 when not a player.
s32 fsession_credit_port(const World *w, const HitEvent *ev);
// The stage game's GAME! sign's own timer (1 on its first tick shown, 0: not up): the GAME! timer after the decision, plus the ticks it
// was up before it when the final blow's close-up put it up during the hit's stop (FsState.end_lead; ui/vtrans.h VTC_ULT).
u32 fsession_end_sign_timer(const FsState *st);

// Load the content of every game in `games` (bits of ManifestGame) whose data is open: SSB64
// needs ssb64_rom_open, Melee melee_open, Brawl brawl_open. Fighters and stages that don't run or import are kept
// but marked !ok. Returns 0, or -1 with err if no game has a usable fighter and stage.
int session_content_load(SessionContent *c, const Manifest *m, u32 games, char *err, size_t errlen);
static inline int session_content_load_ssb64(SessionContent *c, const Manifest *m, char *err, size_t errlen)
{
    return session_content_load(c, m, 1u << MGAME_SSB64, err, errlen);
}
// One game's part of the content (FRONTEND §3.8 "Game library"): what session_content_load does for that
// game alone, with every fighter the game's module knows kept, `avail` saying whether this copy has its
// data (Ultimate: its files in data.arc and its extracted move scripts). The game's bit in part->games is
// set when it has a usable fighter and default stage. Needs the game's data open (gamedata_open), and
// its domain lock (sm_lock.h) when importer threads exist.
void session_content_part_load(SessionContent *part, const Manifest *m, s32 game);
// Which of the parts' fighters and stages a content keeps (bits by the game's own fighter kind and by
// the part's stage index): the intersection of every netplay peer's (session_content_summary).
typedef struct SessionContentFilter {
    u32 games;                                  // ManifestGame bits
    u8 stages[MGAME_COUNT][SESSION_MAX_STAGES / 8];   // part stage index bits (bit i & 7 of byte i >> 3)
    u8 kinds[MGAME_COUNT][32];                  // fighter kind bits (kinds 0..255)
    u32 events;                                 // special events (SessionContent.events)
} SessionContentFilter;
static inline bool session_filter_stage(const SessionContentFilter *f, s32 g, s32 i)
{
    return i >= 0 && i < SESSION_MAX_STAGES && (f->stages[g][i >> 3] >> (i & 7) & 1);
}
static inline bool session_filter_kind(const SessionContentFilter *f, s32 g, s32 kind)
{
    return kind >= 0 && kind < 256 && (f->kinds[g][kind >> 3] >> (kind & 7) & 1);
}
// A content from the games' parts (NULL: that game is absent) in game order: every part's available
// fighters and its stages, cells and labels, as session_content_load builds them; with `f`, only what it
// keeps (a game with no kept, runnable fighter or no usable default stage is left out). Returns 0, or -1
// with err when no game is left.
int session_content_assemble(SessionContent *c, const Manifest *m, const SessionContent *const parts[MGAME_COUNT],
                             const SessionContentFilter *f, u32 flags, char *err, size_t errlen);
// This peer's summary of its parts for the netplay content exchange: per game whether it has it, the
// fighter kinds it has (available) and the stages that load, plus the content flags. Canonical bytes;
// SESSION_SUMMARY_MAX at most.
#define SESSION_SUMMARY_MAX 384   // (fsession.c asserts the largest fits; the content exchange's payload is 480)
size_t session_content_summary(const SessionContent *const parts[MGAME_COUNT], u32 flags, u8 *out, size_t cap);
// The filter every summary allows (the intersection; stream 0's flags win): false on a malformed one.
bool session_content_filter(const u8 *const summaries[], const size_t lens[], s32 n, SessionContentFilter *f, u32 *flags);
// The layout flags at once (the POSTER, TRAIN and PROFILE bits of `flags`), one rebuild.
void session_content_set_css_layout(SessionContent *c, u32 flags);
void session_content_attach_themes(SessionContent *c, const SessionThemeSet *set);
// Normalised for matching stage names in theme definitions: lower-case letters and digits only.
void theme_stage_norm(const char *in, char *out, size_t n);
// The sim-visible content as canonical bytes (hashing, the content rounds and a spectator's content epoch).
#define SESSION_TABLE_MAX 262144
size_t session_content_table(const SessionContent *c, u8 *out, size_t cap);
// Rebuild content from a peer's table (a spectator's epoch; tests). Labels
// come from the static tables and the manifest.
int session_content_from_table(SessionContent *c, const Manifest *m, const u8 *b, size_t n, char *err, size_t errlen);
void session_content_free(SessionContent *c);
// Roster index of a game's fighter kind, -1 if absent.
s32 session_roster_find(const SessionContent *c, s32 game, s32 kind);
// Cell index of a canonical fighter id ("fox"), -1 if absent. Slices: its cell in the content's default game,
// else in the first game that has it.
s32 session_cell_find(const SessionContent *c, const char *id);
// The cell that picks fighter `id` in `game`: merged, the fighter's cell (when that game has it); slices, the
// fighter's cell in that game's slice. -1 if absent.
s32 session_cell_find_in(const SessionContent *c, const char *id, s32 game);
// The slices layout (FRONTEND §3.13): a cell is (fighter, game) and has no game picker.
static inline bool session_css_slices(const SessionContent *c) { return !(c->flags & SESSION_CONTENT_CSS_MERGED); }
// A slices cell's game, -1 for a merged cell (or none).
static inline s32 session_cell_game(const SessionContent *c, s32 cell)
{
    return cell >= 0 && cell < c->ncells ? c->cells[cell].game : -1;
}
// A cell's roster entry for `game`, -1 if the fighter isn't in that game.
static inline s32 session_cell_entry(const SessionContent *c, s32 cell, s32 game)
{
    return cell >= 0 && cell < c->ncells && game >= 0 && game < MGAME_COUNT ? c->cells[cell].entry[game] : -1;
}
// The bodies a group's one cell picks between in `game` (FRONTEND §3.13 "Zones"): Pyra and Mythra (Pyra's cell), the Pokemon
// Trainer's Squirtle, Ivysaur and Charizard (his cell), their roster entries in that order into out. 0 for any other cell, or
// one with fewer than two of them in that game (Smash 4's Charizard alone).
#define SESSION_CELL_FORMS 3
s32 session_cell_forms(const SessionContent *c, s32 cell, s32 game, s16 out[SESSION_CELL_FORMS]);
// Which of them fighter `id` (a manifest id, or the game's kind name) is: its index, -1 none (session_cell_find finds their cell).
s32 session_cell_form_of(const SessionContent *c, s32 cell, s32 game, const char *id);
// Costume k of roster entry r (k past its costumes: costume 0).
static inline SessionCostume session_costume(const SessionContent *c, s32 r, s32 k)
{
    SessionCostume z = { 0, -1 };
    if (r < 0 || r >= c->nroster) return z;
    const SessionFighter *f = &c->roster[r];
    if (k < 0 || k >= f->ncostumes) k = 0;
    if (!f->ncostumes || f->costume0 + k >= c->ncostume) return z;
    return c->costume[f->costume0 + k];
}
// The display name of a game's fighter kind ("?" if unknown).
const char *session_fighter_label(const SessionContent *c, s32 game, s32 kind);
// The name roster entry r shows in its costume k: the costume's own (costname.h: "LARRY" for Bowser Jr.'s second)
// where its game gives one, else the fighter's label ("?" if r is unknown).
const char *session_costume_label(const SessionContent *c, s32 r, s32 k);
// A match slot's fighter's name in the slot's costume (session_costume_label).
const char *session_slot_label(const SessionContent *c, const MatchSlot *sl);
// A short game name for the UI ("64", "MELEE", "BRAWL").
const char *session_game_label(s32 game);

// The machine's pack store (not owned; it must outlive the session). Call before the first match.
void fsession_set_packs(FSession *s, struct PackStore *packs);
// The pack the next match plays with: the host's mid-room choice (RoomState.pack) when it made one, else the content's agreed pack.
u64 fsession_room_pack(const FSession *s);
// Fresh session in the character select, tick 0. `s` must be zeroed (calloc) or a session inited before: a re-init frees its live resources and keeps its pose store.
void fsession_init(FSession *s, const SessionContent *c, FSessionAssets assets, u32 seed);
// What the session holds besides its struct (the kill frames' poses): call before freeing it. Idempotent.
void fsession_free(FSession *s);
// The last match's assets (its descriptor's, through FSessionAssets.get), whatever the phase: the victory screen's
// kill frames are drawn with them. NULL when they aren't present.
const MatchAssets *fsession_match_assets(const FSession *s);
// A content change (a game imported during a local session; FRONTEND §3.8 "Game library"): content `c`
// becomes epoch `epoch` (st.content_epoch + 1) and replaces the current one inside the step of the first
// tick >= at_tick that begins in the character select, never during a match. The menus are remapped by
// canonical fighter (session_menus_remap), so the synced state stays consistent; st.content_epoch says
// which content a snapshot ran on, so a rollback or rewind across the change steps the old one. `c` must
// stay alive while its epoch or the next FSESSION_EPOCHS - 1 may be restored. Local play only: a
// netplay room's content is fixed once it is agreed.
void fsession_schedule_content(FSession *s, const SessionContent *c, u32 epoch, u64 at_tick);
// The select screen's state carried from one content to another: each player's hovered or locked cell by
// its canonical fighter (Mario's cell, unlocked, when the new content lacks it), their game (the content's
// default when it lacks that game; a lock that doesn't run there comes undone), the cursor onto the cell,
// and the stage by (game, stage id). Deterministic: a function of the menus and the two contents only.
void session_menus_remap(MenuState *m, const SessionContent *from, const SessionContent *to);
// The room's streams (bit per stream) the all-ready barrier waits for, set once before the first
// tick, the same on every peer (netplay: the occupied streams; local play: stream 0). Without it
// (0: the tools and tests that drive no barrier) LOADING lasts FSESSION_LOAD_TICKS and binds, and
// the driver holds the binding tick itself (fsession_can_enter_match).
void fsession_set_room(FSession *s, u8 present);
// The RoomState inside a snapshot's bytes (fsession_save's layout): the netplay driver reads the
// confirmed ring's seats without loading a snapshot.
static inline RoomState fsession_snap_room(const void *snap)
{
    RoomState r;
    memcpy(&r, (const u8 *)snap + offsetof(FsState, room), sizeof r);
    return r;
}
// The current phase waits on the barrier and not every present stream is ready: a driver sends
// pad_sys(PAD_SYS_READY) for its streams once its side is ready (fsession_want_ready), a neutral
// frame until then, instead of the pad.
bool fsession_barrier_waiting(const FSession *s);
void fsession_open_barrier(FSession *s);   // (the phases' own: every present stream reports again)
// What the open barrier loads, for a driver deciding its readiness: 1 = the stage select (nothing
// yet), 2 = LOADING (this match's MatchAssets and models), 3 = a special event's screen (its models; a machine
// that can't show it sends pad_sys_ready_cant and everyone goes straight on); 0 = no barrier open.
s32 fsession_barrier_kind(const FSession *s);
// The room's day / night (RoomState.night): the one value every peer, spectator and resimulation agrees on. THE reader for what night gates (the
// themes the room draws, the ending screens): a pure function of the synced state.
static inline bool session_night(const FsState *st) { return st->room.night != 0; }
// The present streams the open barrier still waits for (bit per stream).
static inline u8 fsession_barrier_missing(const FSession *s) { return (u8)(s->st.room.present & ~s->st.room.ready); }
// One tick. `in` has SESSION_MAX_PLAYERS frames (neutral for absent streams). The synced
// surfaces' draw list for this tick is left in s->dl.
void fsession_step(FSession *s, const PadFrame *in);

// The descriptor the character select would start right now.
MatchDesc fsession_desc_from_menus(const FSession *s);

// --- the players' input options and the room's rules (sm_inopts.h, research/ui/controls_plan.md §2, §3, §6) ---
// The flow: each player's controls profile (ctlprofile.h, local, never on the wire) is resolved per game on their own machine;
// the machine's driver stamps the five games' values on the player's stream as PAD_SYS_OPTS frames (fsession_opts_frame),
// which every session latches into FsState.inopts[stream][game]; when a descriptor is made the slot takes the one of its
// fighter's game (the lock-in copy), then the room's rules (FsState.inrule, set by the host's PAD_SYS_INRULE frames) go
// over every slot. The slot rides the state, the replays and the spectators' snapshots; begin_match binds it to the Sim.
// The room rule over one slot (sanitizing it; an inactive slot's options are zeroed) and over every slot of a descriptor
// made without the menus (the app's --players matches).
void fsession_slot_apply_inrule(MatchSlot *sl, const SmInputRule *r);
// The match's pack over one slot (research/ui/controls_plan.md §4.3.1): when the pack's [controls] take the buffer over
// (sm_pack.h), a Brawl slot's buffer becomes its buffer in a pack (sm_inopts_take_pack: the player's BUFFER IN A PACK, a
// CPU's default OFF, or what the room's buffer rule made of it). Other games' slots, an inactive slot and no pack (NULL)
// are left as they are. begin_match applies it to every slot of the descriptor (FsState.desc), where every peer holds the
// pack (the match cannot start without it) and the pack's hash covers its [controls]; idempotent, so a restart or a replay
// that applies it again gets the same.
void fsession_slot_apply_pack(MatchSlot *sl, const struct SmPack *pack);
// Before a local session runs (never in netplay: a peer's state would differ): player p's options for game `mgame`
// (-1: every game) and the room's rules. In a room the frames below carry them.
void fsession_stage_input_opts(FSession *s, s32 p, s32 mgame, const SmInputOpts *o);
void fsession_set_inrule(FSession *s, const SmInputRule *r);
// The room's rule sets option `opt` (DEFAULT or FORCE): the controls screen's "set by room".
bool fsession_inrule_sets(const FSession *s, SmInOpt opt);
// The next system frame a stream owes to bring the session's copy of its options to `want` (its profile resolved per game,
// MGAME_COUNT of them), false when the state already holds them, a match is on (a frame there would take a tick of play) or
// every differing piece is in flight. The host's for the room's rules likewise. A piece is resent FS_OPT_RESEND_TICKS after
// it was stamped if the state still lacks it (a frame lost to a phase change). The caller puts the frame on its stream
// in place of the pad, outside a barrier (as the night frame).
//
// Lock-in: the pieces of one change go out on consecutive ticks, each saying whether more follow (FS_OPT_MORE in cy); the
// session marks the stream pending (RoomState.opts_pending) from the first until the last, and the character select holds
// START while a joined human is pending, so a match started on the very tick a player's profile changed still gets all of
// it. A stream whose last piece went out still marked "more" (its state lagged: netplay's input delay) owes a done frame
// (cy FS_OPT_DONE), stamped by the same call once its state holds every piece.
#define FS_OPT_PIECES (MGAME_COUNT * 2)
#define FS_OPT_RESEND_TICKS 90
#define FS_OPT_MORE 0x40   // PAD_SYS_OPTS cy: more pieces of this change follow
#define FS_OPT_DONE 0x3F   // PAD_SYS_OPTS cy: no piece; the stream's change is complete
typedef struct FsOptStamp {
    u64 sent[FS_OPT_PIECES + SM_INOPT_COUNT];   // the tick each piece was last stamped
    u64 done_sent;                              // the tick the last done frame was stamped
} FsOptStamp;
bool fsession_opts_frame(const FSession *s, s32 stream, const SmInputOpts want[MGAME_COUNT], FsOptStamp *st, PadFrame *f);
bool fsession_inrule_frame(const FSession *s, const SmInputRule *want, FsOptStamp *st, PadFrame *f);
// The host's theme rotation (PartyState.rot_*; ship plan "Day and night mode"): a PAD_SYS_THEMES frame for the host's stream while the
// state lacks `allow` (bit per content theme) and `repeat`, never in a match; `sent` keeps the tick it was last stamped (one in flight
// is not stamped again for FS_OPT_RESEND_TICKS). False: nothing to stamp.
bool fsession_rot_frame(const FSession *s, u32 allow, bool repeat, u64 *sent, PadFrame *f);
// A joined human player's options are still arriving (RoomState.opts_pending): the character select holds its START.
bool fsession_opts_pending(const FSession *s);
MatchKey fsession_match_key(const SessionContent *c, const MatchDesc *d);
// The assets the session needs now or next: true in LOADING and MATCH, with the key.
bool fsession_pending_key(const FSession *s, MatchKey *k);
// The debug enemies (FSession.pve_enemy): `kinds` is Brawl's kind list (MATCH_KEY_ENEMIES bytes; NULL or all zero turns them off); `draw` draws each enemy's kind from it
// with `draw_seed` (brawl:random) instead of taking them in turn. Set before the match loads.
// The kind list (BEN_KINDS bytes) the match's assets must hold for this descriptor: --pve-enemy's, else the Subspace Army's pool.
void fsession_key_enemies(const FSession *s, const MatchDesc *d, u8 *out);
// Whether the match holds Brawl's Subspace enemies (the debug list, the Subspace Army, the Tabuu fight): then Brawl's sound and effect
// adapters are built whatever the fighters' and the stage's games, as an enemy is a Brawl entity (research/crossgame.md §2.13: the game
// that owns the thing making the sound plays it).
bool fsession_has_enemies(const FSession *s, const MatchDesc *d);
void fsession_set_pve(FSession *s, const u8 *kinds, s32 count, bool draw, u32 draw_seed);
// The debug boss (FSession.boss_kind): the Melee fighter kind + 1 (0 turns it off), the difficulty level 0..5 and the stamina (0: by level). Set before the match loads.
void fsession_set_boss(FSession *s, s32 kind_plus_1, s32 level, s32 hp);
// False when the next tick would bind the match and the assets aren't present yet: the driver
// should not advance (in netplay, pass want_advance = false) until they are.
bool fsession_can_enter_match(const FSession *s);
// Skip the character select (local --quick): latch `d` and enter LOADING now.
void fsession_start_loading(FSession *s, const MatchDesc *d);
// A playtest's rotation of the opponents (docs/PLAYTEST.md "Rotating the opponents"): from a running match, clear the world and
// load the match again with another descriptor (the same stage and rules, other fighters), as the next match after the results
// loads. A local session only, called between two ticks: nothing in the sim calls it, and a recording or a netplay room has no
// such frame, so the callers refuse there. The tick, the menus and every other state of the session go on; the new match counts
// as another (match_count). False when no match runs.
bool fsession_restart_match(FSession *s, const MatchDesc *d);
// A video-mask match's mask (sm_vmask.h, research/crossgame.md §21; owned by the caller, outliving the session's
// matches): a match whose descriptor names its hash binds it; another (or none) plays with every point white.
void fsession_set_vmask(FSession *s, const VMask *m);
// Skip the character select into the stage select with `d`'s fighters (local --quick --stage-select).
void fsession_open_stage_select(FSession *s, const MatchDesc *d);
// Screenshots and tools only (local sessions): open a popup now (PARTY_POPUP_*). TRACK on the stage select
// (for its hovered stage); THEME in a match (P1 the winner, P2 out: the game decided), then straight to the
// results; NONE in a match decides it the same way and lets GAME!, the transition and the results follow. False when the rules give no popup.
// Tests: 1 forces the old sandbox winner (no handoff), 0 the live path, -1 back to the environment's ($SM_RES_SANDBOX).
void fsession_debug_results_sandbox(s32 mode);
bool fsession_debug_popup(FSession *s, s32 kind);
// The game player `port` plays or has picked (ManifestGame): the match's slot in a match, else the
// select screen's game picker. Local input remaps read it (a keyboard's grab key differs by game).
s32 fsession_player_game(const FSession *s, s32 port);

// Snapshots: the SessionSimIface shape (session.h), with `sim` an FSession*.
size_t fsession_state_size(void);
size_t fsession_world_bytes(void);   // the World inside a session: its entity table's used size (a copy of it for the pause-exit transition, main.c)
void fsession_save(const FSession *s, void *buf);
void fsession_load(FSession *s, const void *buf);
// The snapshot ring's save and load (fsession_iface, netplay.c): the same bytes as fsession_save and fsession_load, the
// World's never-used entity slots (all zeros: FSession.snap_hw) left as they are in `buf`. For a buffer only these saves
// write, zeroed when made (a session's snapshot ring); fsession_save and fsession_load for any other. The save returns the bytes
// it wrote from buf's start (the rest of fsession_state_size it left as they were).
size_t fsession_save_ring(FSession *s, void *buf);
void fsession_load_ring(FSession *s, const void *buf);
// *dst = s->sim (the Sim's context and its World), the World's never-used entity slots left out: the app's copy of the Sim one tick
// earlier (main.c App.prev), read only through the World's live entities.
void fsession_copy_sim(Sim *dst, FSession *s);
// A stage cycle (MatchDesc.cycle, sm_cycle.h) started on the match in play, its schedule counted from now: a replay of a match folder
// (its snapshot holds no cycle) given one by --stage-cycle. cyc->stage[0] must be the match's stage, the assets with the cycle's stages
// built (the descriptor the match loaded with held the cycle). Not synced: changes the state (a replay's checksums differ from then on).
bool fsession_cycle_start(FSession *s, const MatchCycle *cyc);
u64 fsession_checksum(const FSession *s);
// fsession_checksum of the session a snapshot (fsession_save's bytes) was saved from, computed from the snapshot.
u64 fsession_checksum_state(const void *buf);
// The commits stamped on a tick (session.h SessionCommit: key, owner, an f32's bits), applied to the match's committed
// parameters (sm_param.h World.params) in lane order before the tick's step. A commit the checks refuse is ignored; every
// peer reaches the same verdict, so nothing diverges. Outside a match the table is cleared when the match starts.
void fsession_apply_commits(FSession *s, const SessionCommit *commits, s32 n);
// SessionSimIface for an FSession (step = fsession_step on the lanes, the rest neutral).
SessionSimIface fsession_iface(void);
// A presentation tap on the match's sim steps (the victory studio's night scenes, app/nightscene.h): called just before each sim step of
// the match and of its victory lap with the Sim as it stands and the pads it is about to step (the CPUs' included). It only reads. One
// for the process (NULL: none).
// A mode's own stage-select screen (the Rhythm Game's song select, app/rhgame.h): context set by the app (a local session only), never snapshotted
// or hashed. Called with `in` NULL it is a QUERY: does the mode replace the stage select for the room's theme now (true: the character select's
// START opens the stage select phase even for a theme that sets its stage, and the stage select is the hook's). Called with the players' pads
// in the stage select phase, each tick, it draws its screen into s->dl and returns true to say the tick is its own; it ends the phase with
// fsession_stage_commit (the match's loading begins) or fsession_stage_back (the character select). Not for netplay: a room's session runs
// without it (it is only set on a local session).
typedef bool (*FsStageHook)(void *user, FSession *s, const PadFrame *in);
void fsession_set_stage_hook(FsStageHook fn, void *user);
bool fsession_stage_commit(FSession *s);   // the room theme's set stage (else the first one offered) and its LOADING: the stage select's end
void fsession_stage_back(FSession *s);     // B: back to the character select, still locked
// The Rhythm Game ends its match when the song does: `order` the active ports best first (winner first); everyone else is out in reverse order,
// the match is decided as a last-stock KO is (GAME!, the lap, the results). Local sessions only.
bool fsession_end_match(FSession *s, const s32 *order, s32 n);
typedef void (*FsPadTap)(void *user, const FSession *s, const Sim *sim, const SmPad *pads, s32 n);
void fsession_set_pad_tap(FsPadTap fn, void *user);

// --- surfaces (engine/frontend/ui) ---
void css_open(MenuState *m, const SessionContent *c);
// `seed`: the tick's draw (the session's seed and tick, fsession_css_seed): the Random button's pick.
void css_step(MenuState *m, const SessionContent *c, const PadFrame *in, UiDrawList *dl, u32 seed);
// The poster layout's overflow layers (presentation: the app's painted masks, import/artfaces.h): a cell's layer (larger on top) when its
// render's masked part is drawn again over the neighbours, else -1; `slot` is the cell's place in reading order. Not part of the session.
typedef s32 (*CssOverflowFn)(const SessionContent *c, s32 cell, s32 slot);
void css_set_overflow_hook(CssOverflowFn fn);
u32 fsession_css_seed(const FsState *st);
// The Random button (FRONTEND §3.13 "Random"; csslattice.h CssLattice.rnd): its hexagon's six corners in UI space
// (false without one), whether a point is on it, and a square in its middle to steer a scripted cursor to.
bool css_random_poly(const MenuState *m, const SessionContent *c, f32 out[12]);   // (the wings layout's narrows as the row of boxes grows; m NULL: its widest)
bool css_random_hit(const MenuState *m, const SessionContent *c, f32 x, f32 y);
UiRect css_random_aim(const MenuState *m, const SessionContent *c);
// The cells A on the Random button may give player p (placed, runnable, available: every game's in the slices
// layout, the player's game's in the merged one), in cell order; returns how many (out may be NULL).
s32 css_random_candidates(const MenuState *m, const SessionContent *c, s32 p, s32 *out, s32 max);
// The match's game as the select screen sees it (the stage strip's): the joined players' game when
// they agree; for a mix, the first game the content has whose stage can host it (css_host_game);
// for a mix nothing hosts, the lowest joined player's pick; with nobody joined, the picked stage's.
s32 css_match_game(const MenuState *m, const SessionContent *c);
// The game whose stage can host the joined players' picks (match_key_mixed_ok, FRONTEND §3.7): their
// game when they agree, -1 for a mix the engine doesn't run (or nobody joined).
s32 css_host_game(const MenuState *m, const SessionContent *c);
// True when the joined players' games can't share a match (css_host_game -1 with players joined):
// the select screen refuses to start.
bool css_mixed(const MenuState *m, const SessionContent *c);
// Layout (csslattice.h), in UI space. A roster cell's home for the joined players in `m` (a square
// inside its hexagon), and where player p must point now to hover it: its place through the current
// lenses (scripted players and tests steer there, bot.h). A player's game-picker tab sits on its hexagon.
UiRect css_cell_rect(const MenuState *m, const SessionContent *c, s32 cell);
UiRect css_cell_aim(const MenuState *m, const SessionContent *c, s32 p, s32 cell);
// The same inside one zone of a group's cell (css_form_zone; form: session_cell_forms' index), else css_cell_aim's.
UiRect css_cell_aim_form(const MenuState *m, const SessionContent *c, s32 p, s32 cell, s32 form);
// For the renderer (app/cssview.c), all pure functions of the menus and the content:
u32 css_joined_mask(const MenuState *m);                                   // bit per joined player
s32 css_cell_slot(const MenuState *m, const SessionContent *c, s32 cell);   // its lattice slot, -1 none
// The synced lenses (owner[k]: the first player of lens k; may be NULL); returns how many.
s32 css_lenses(const MenuState *m, const SessionContent *c, CssLens out[UI_MAX_PLAYERS]);
s32 css_lenses_owned(const MenuState *m, const SessionContent *c, CssLens out[UI_MAX_PLAYERS], s32 owner[UI_MAX_PLAYERS]);
s32 css_hover_cell(const MenuState *m, const SessionContent *c, s32 p);    // what p's cursor points at now
// Player p's fighter: its pick's roster entry in its game, a group's cell's zone applied (MenuState.form; session_cell_forms).
// -1 none. Use it wherever the pick's fighter is meant (session_cell_entry alone gives the cell's own entry).
s32 css_pick_entry(const MenuState *m, const SessionContent *c, s32 p);
// Half n Half's boxes (the wings layout) are this many times as wide as a plain box: two fighters in each.
#define CSS_HNH_BOX_K 1.5F
// Half n Half (ui.h MenuState.hnh; css.c "Half n Half"): player p's two fighters. Slot 0 is the one picked first, slot 1 the
// second (the pick being made: its cell is -1 until the cursor hovers one). The cell, the game, the costume (the CSS_COSTUME_
// default as for pick) and the group's body of a slot; the roster entry (-1 none). Outside the mode slot 0 is the pick.
void css_slot_pick(const MenuState *m, s32 p, s32 slot, s16 *cell, u8 *game, s8 *costume, u8 *form);
s32 css_slot_entry(const MenuState *m, const SessionContent *c, s32 p, s32 slot);
// The player picks its second fighter (its first is locked) / has both locked.
bool css_hnh_second(const MenuState *m, s32 p);
bool css_hnh_done(const MenuState *m, s32 p);
// Every joined player has a pair of two different games and the pairs are one of each of two games (what START needs).
bool css_hnh_valid(const MenuState *m, const SessionContent *c);
// The two games of the match so far (a bit per ManifestGame; the locked fighters of every player).
u32 css_hnh_games(const MenuState *m);
// The body a click on p's box (or Z) chose: the next of the group's cell's bodies. False when the pick has none.
bool css_cycle_form(MenuState *m, const SessionContent *c, s32 p);
// Why player p's pick (or roster entry e of game g) can't be locked as its next fighter in Half n Half; NULL when it can (or outside the mode).
const char *css_hnh_why(const MenuState *m, const SessionContent *c, s32 p);
const char *css_hnh_why_entry(const MenuState *m, const SessionContent *c, s32 p, s32 e, s32 g);
// The rule under css_hnh_why_entry: why a fighter (menu game g, the game's kind) can't be one of a Half n Half pair, NULL when it can
// (the fuzzer's Half n Half family draws its pairs by it: tools/fuzz/smfuzz.c --hnh-refused).
const char *css_hnh_refuse(s32 g, s32 kind);
// The zone (session_cell_forms' index) point x, y is in for a group's cell of n bodies drawn centred at cx, cy (y down): two,
// the left and the right half; three, a triangle: the top, the bottom left, the bottom right. 0 when n < 2.
s32 css_form_zone(s32 n, f32 cx, f32 cy, f32 x, f32 y);
// p's hexagon at rest. The wings layout's boxes are the joined players' only, centred in the row: they depend on `m` (NULL: the port's
// fixed place, as the other layouts' always are).
void css_debug_extra_boxes(s32 n);   // F3: test boxes after the joined players' (the wings layout), 0 to 4
s32 css_debug_extra_boxes_get(void);
bool css_wing_test_box(const MenuState *m, const SessionContent *c, s32 k, f32 *cx, f32 *cy, f32 *r);   // test box k's place
bool css_panel_hex(const MenuState *m, const SessionContent *c, s32 p, f32 *cx, f32 *cy, f32 *r);
// The game a cell shows: the hovering (else locking) player's when the fighter is in it, else the
// match game's, else the newest game with the fighter; *player that player (-1), *flags UI_PORTRAITF_*.
s32 css_cell_top_game(const MenuState *m, const SessionContent *c, s32 cell, s32 *player, u32 *flags);
const char *css_rule_label(const MenuState *m, s32 rule);                  // -1: TIES; else CSS_XG_*
bool css_rule_live(const MenuState *m, const SessionContent *c);           // the cross-game rules apply (a mix runs)
void css_cursor_to_cell(MenuState *m, const SessionContent *c, s32 p, s32 cell);
// Whether the stage select offers content stage `stage` for the joined players' picks: every game's stage (not the
// event-only ones) that the engine runs their fighters on (match_key_mixed_ok: today all of the five games'), whatever the
// roster; a stage of another game than a one-game roster's makes the match a cross-game one (FRONTEND §3.10).
bool css_stage_offered(const MenuState *m, const SessionContent *c, s32 stage);
// The roster's own strip (what css_stage_offered was before 2026-12-20, still the rule for a weird theme's set stages): the
// match game's stages, or in a mix the engine runs every game's mixed-match stages.
bool css_stage_native(const MenuState *m, const SessionContent *c, s32 stage);
UiRect css_game_tab_rect(const MenuState *m, const SessionContent *c, s32 port, s32 game);   // empty in the slices layout (no picker)
// CPU players (FRONTEND §3.13 "CPU players"): the CPU / OFF toggle on port q's hexagon (a tag at the left edge for an
// empty merged-layout port), and a CPU's level arrows (A on the left half: one lower; right half: one higher).
UiRect css_cpu_toggle_rect(const MenuState *m, const SessionContent *c, s32 q);
UiRect css_cpu_level_rect(const MenuState *m, const SessionContent *c, s32 q);   // empty unless q is a CPU
// The Mii special-move loadout picker (sm_mii.h; FRONTEND §3.13 "Mii specials"): four small boxes stacked at the right edge of a human player's box
// while its pick is a Mii of Smash 4 or Ultimate, neutral, side, up and down from the top. A (a click, or the pad's cursor on one) cycles the slot's
// variant 1 -> 2 -> 3 -> 1, skipping the ones the game's module doesn't run. The memory is per player, per Mii class and game (MenuState.mii), kept
// while the session lasts: picking another fighter and coming back finds the loadout again.
s32 css_mii_class(const MenuState *m, const SessionContent *c, s32 q);                      // the Mii class (SM_MII_*) of q's pick, -1 none
UiRect css_mii_rect(const MenuState *m, const SessionContent *c, s32 q, s32 slot);         // the slot's box; empty when there is none to show
s32 css_mii_hit(const MenuState *m, const SessionContent *c, s32 q, f32 x, f32 y);         // the slot of q's boxes at (x, y), -1 none
u8 css_mii_loadout(const MenuState *m, const SessionContent *c, s32 q);                    // q's packed loadout for its pick (sm_mii.h), 0 when none or default
// A fighter's Mii class by its roster entry (SM_MII_*, -1 when not a Mii of Smash 4 or Ultimate).
s32 session_mii_class(const SessionContent *c, s32 entry);
bool css_panel_hit(const MenuState *m, const SessionContent *c, s32 q, f32 x, f32 y);               // (x, y) on q's hexagon
s32 css_carrier(const MenuState *m, s32 q);                                     // the human carrying CPU q's token, -1
UiRect css_rules_rect(const SessionContent *c);   // the stock count's box (A on its left half: one fewer, right half: one more): the wings' row's left end
// A cross-game rule's toggle (CSS_XG_*), stacked above the stock count; empty when the content has one game or no SESSION_CONTENT_XG_BAR.
UiRect css_xg_rect(const SessionContent *c, s32 rule);
// The stage select (ui/stagesel.c): a synced surface. One player, the picker (party_draw: from the
// session's seed and match count), picks; everyone else watches its cursor. By default one tab per game, its
// offered stages as a grid of tiles, Random last, L / R or the tab bar changing tab (FRONTEND §3.12 "The tabs"); with
// SESSION_CONTENT_SSS_CLASSIC the earlier layout: left, a close-up of the
// highlighted stage and its title; right, the room theme's featured stages and a Random tile on top, the
// other offered stages below in pages with arrows. Opens with the picker's cursor on the last stage (or
// the offered default). stagesel_step returns the content stage picked on the tick the picker picks it,
// else -1 (B with nothing picked, the picker's, takes everyone back to the character select). `barrier`
// true: the screen shows but takes no input (the room is still loading it).
void stagesel_open(FsState *st, const SessionContent *c);
// STAGESEL_EVENT: the Random tile was a special event (PartyState.event), and the picker picked it.
#define STAGESEL_EVENT (-2)
s32 stagesel_step(FsState *st, const SessionContent *c, const PadFrame *in, bool barrier, UiDrawList *dl);
// Layout, for scripted players (bots, tests), in UI space: a stage's tile on the page shown now (an empty
// rect when it isn't there: another page or tab, or not offered), the page a stage is on (the tabs: its game; -1 none), the page
// arrows (dir -1, +1; the tabs: the tab bar's L and R chips, which step to the game before / after) and the Random tile.
UiRect stagesel_cell_rect(const FsState *st, const SessionContent *c, s32 stage);
s32 stagesel_page_of(const FsState *st, const SessionContent *c, s32 stage);
UiRect stagesel_arrow_rect(const FsState *st, const SessionContent *c, s32 dir);
UiRect stagesel_random_rect(const FsState *st, const SessionContent *c);
// The tabs' tiles as drawn now (the stage tiles in order, then Random; the one under the picker's cursor grown as emit_grid draws it), each
// with its frame: the app's per-tile pop-in (main.c stage_present). Returns how many (at most max); 0 for SESSION_CONTENT_SSS_CLASSIC.
s32 stagesel_tile_rects(const FsState *st, const SessionContent *c, UiRect *out, s32 max);
// The stage the Random tile names this match (one of the offered ones, by seed and match count).
s32 stagesel_random_stage(const FsState *st, const SessionContent *c);

// The party flow (ui/party.c; research/ui/party_flow.md). Pure functions of the synced state and the content.
// A hash of the session seed, the match count and a salt: the same on every peer and every resim.
u32 party_hash(const FsState *st, u32 salt);
// A stage's music with nobody asked: party_music_pick.
u8 party_own_track(const FsState *st, const SessionContent *c, s32 stage);
// A match's music (FRONTEND §3.12 "Music (2026-12-23)"), every normal theme alike (a weird theme's set stage plays its own `music`:
// party_weird_track):
//   - the stage's game music: its picked tracks (data/picks.toml stage_tracks) by the game's odds (SessionStage.tw), else the game's
//     own pick (PARTY_TRACK_GAME | 0);
//   - by day a coin (party_hash SALT_MUSIC, bit 0): heads that, tails one of the stage's game's picked tracks (data/picks.toml
//     [<game>].tracks: SessionContent.css_picks of that list, party_stage_pick), each as likely. No picks for the game, the room's
//     theme the Subspace Army (THEME_MODE_PVE) or a weird one (night_only: the Rhythm Game is one too), or a weird theme's set
//     stage: the game music, no coin;
//   - at night the same coin: heads the game music, tails one song of the room theme's night playlist (SessionTheme.play), each as
//     likely. An empty playlist (or no theme): the game music.
//   The roll's other bits draw within the side the coin took.
// party_music_pool lists the candidates for a mode with each one's chance in millionths (rounded down; the music tool's numbers,
// smsong pool): the game's, then the picks' (by day) or the playlist's (at night). Returns how many (at most PARTY_MAX_POOL).
#define PARTY_STAGE_PICKS 64   // a game's picked tracks a match draws among (PARTY_TRACK_PICK's index): the list's first 64
#define PARTY_MAX_POOL (PARTY_STAGE_PICKS + SESSION_STAGE_TRACKS + 1)   // (PARTY_STAGE_PICKS >= THEME_MAX_PLAYLIST)
s32 party_music_pool(const FsState *st, const SessionContent *c, s32 stage, bool night, u8 *opt, u32 *ppm);
// The draw itself: rolled from the session's seed and match count, so every peer and resimulation picks the same.
u8 party_music_pick(const FsState *st, const SessionContent *c, s32 stage);
// The stage's game's picked tracks a match there may draw now (0: none, or the room's rules say none, as above; `any_time`: by day
// or night, as the stage-track popup offers them), and the k-th of them (NULL past the end).
s32 party_stage_picks(const FsState *st, const SessionContent *c, s32 stage, bool any_time);
const SessionCssTrack *party_stage_pick(const SessionContent *c, s32 stage, s32 k);
// The stage's track popup (party.c): off for now, the track drawn instead; tests turn it on.
extern bool party_track_popup;
// The stage select's picker: one of the joined players (port order), -1 with nobody joined.
s32 party_draw(const FsState *st);
// The room's theme (NULL none).
const SessionTheme *party_theme(const FsState *st, const SessionContent *c);
// Whether the room's theme offers a theme costume (its [[costume]] rules: SessionTheme.costume).
bool party_theme_costume(const FsState *st, const SessionContent *c);
// The room's theme is Half n Half (SessionTheme.mode, offered now): MenuState.hnh, the session's copy each tick.
bool party_hnh(const FsState *st, const SessionContent *c);
// The room theme's wide rule (SessionTheme.wide) while the theme is offered: 0 off, else 101 .. 250.
u8 party_wide(const FsState *st, const SessionContent *c);
// The room theme is the Subspace Army (SessionTheme.mode THEME_MODE_PVE, offered now): MatchDesc.pve.
bool party_pve(const FsState *st, const SessionContent *c);
// Whether content theme i may be offered now: a night-only theme (theme.toml `night_only`) only while the room is at night
// (session_night). The room's theme list, its shuffle and the next-theme draw leave out a theme this says no to.
bool session_theme_offered(const FsState *st, const SessionContent *c, s32 i);
// The weird theme's stage (data/themes/README.md "Weird themes"): the first of the room's theme's set stages (its `stage`,
// then its `stage_alt` in order) that this content has and the match can be played on (css_stage_offered: the picked
// fighters' game, or a mix's stages), when the theme is offered now; -1 otherwise (the stage select as usual). When the
// character select starts a match, the room goes straight to this stage's LOADING, no stage select. The Subspace Army (THEME_MODE_PVE)
// takes its `stage` alone (Brawl's Final Destination) whenever the fighters can play there (any roster, as a cross-game match): its
// `stage_alt` is not used.
s32 party_weird_stage(const FsState *st, const SessionContent *c);
// The weird theme's track for its set stage: one of its set tracks every peer has, drawn from the session's seed and match
// count (PARTY_TRACK_THEME | file); false when it has none (the stage's own music then, as party_open_track draws it).
bool party_weird_track(const FsState *st, const SessionContent *c, u8 *track);
// The theme's menu song now (theme.toml `menu_music`, or `menu_alt` for a share of the visits): a file index, -1 none. The draw is
// per visit to the character select, from the session seed and the count of matches begun then, so every player hears the same
// song and a late joiner too; the match and its results take the visit's draw from before the match began, so the song is the
// same one all through select, LOADING and play (PARTY_TRACK_MENU). A song a peer lacks is never drawn: the room plays the other.
s32 party_menu_file(const FsState *st, const SessionContent *c);
// The stage-track options for content stage `stage` under the room's theme: keep the menu music (when the
// theme has one), the night playlist's songs (playlist.toml; the same under every theme),
// the stage's own music where its game's audio plays one, then its game's picked tracks (PARTY_TRACK_PICK) while they fit; up
// to eight (PARTY_TRACK_*; without the stage's own tracks the playlist's take four at most). Returns how many.
s32 party_track_options(const FsState *st, const SessionContent *c, s32 stage, u8 *opt);
// Whether a game's audio adapter plays its stages' own music (Melee, Brawl, Ultimate).
bool party_game_has_music(s32 game);
// The popups: open (false when there is nothing to choose or the rules say none: no theme, a one-player
// match, a no contest), step (the chooser's input; the timer's default; true while it is still up) and
// draw. The track popup's chooser is the picker; the next-theme popup's a loser at random.
bool party_open_track(FsState *st, const SessionContent *c, s32 stage);
bool party_open_theme(FsState *st, const SessionContent *c);
// The room's theme rotation (ship plan "Day and night mode"; PartyState.rot_*): the themes it may draw (bit per content theme:
// the host's ticked ones once its frame arrived, else all; a night-only one only at night; none of them left: every one that may
// appear), the next theme drawn at a match's end (repeat: the room's own while it may appear; shuffle: one not played since the
// list last ran out, never the room's own while another may appear; marks it played), and the host's PAD_SYS_THEMES frame applied.
u32 party_rot_candidates(const FsState *st, const SessionContent *c);
u8 party_rot_next(FsState *st, const SessionContent *c);
void party_rot_apply(FsState *st, const PadFrame *f);
// The host's PAD_SYS_THEME frame: the room's theme becomes content theme `theme` at once (the shell's theme list), in a phase that
// may change it (party_theme_phase) and when the theme is offered now (a night-only one at night); it counts as played, and a theme
// already drawn or chosen over the results (next_theme) gives way to it. False: ignored (room_frames holds a frame that arrives in
// another phase: RoomState.theme_req).
bool party_theme_select(FsState *st, const SessionContent *c, u8 theme);
// The phases where the room's theme and its day / night may change: the character select, the stage select and the results. Never
// from LOADING to the match's end: the match was set up on the theme and the day / night it had (its stage, track, mode, costumes).
bool party_theme_phase(const FsState *st);
// The theme a room goes to when its theme may not appear by day (a night-only one): the room's first theme (the host's pick) when it
// is a day one, else the theme labelled DEFAULT, else the first that may appear by day in content order; PARTY_NONE without one.
u8 party_day_theme(const SessionContent *c);
// The room's day / night becomes `night` (the host's PAD_SYS_NIGHT frame, in a party_theme_phase). Going to day on a night-only
// theme moves the room to party_day_theme (counted as played), and a night-only theme drawn for after the results to the same one, so
// a room switched to day shows what a room started by day shows.
void party_night_set(FsState *st, const SessionContent *c, bool night);
bool party_step(FsState *st, const SessionContent *c, const PadFrame *in);
// The track popup's chooser pressed B (not locked, past the grace ticks): the popup closes, the track goes
// back to the default and the caller returns to the stage select. False otherwise (nothing changes).
bool party_back(FsState *st, const PadFrame *in);
void party_emit(const FsState *st, const SessionContent *c, UiDrawList *dl);
// The open popup's panel in UI space (party_emit's layout), false with none: the app shows the chooser's
// video preview next to it (app/themeview.c).
bool party_popup_rect(const FsState *st, const SessionContent *c, f32 *x, f32 *y, f32 *w, f32 *h);
// A player left (its gone frame): the picker or chooser passes to another player, or the popup takes its
// default when nobody is left to choose.
void party_player_left(FsState *st, const SessionContent *c, s32 port);
// The popups' rule (research/ui/party_flow.md): a match of two or more players that ended with a winner
// and with at least two of its players still in the room (not a no contest).
bool party_contest(const FsState *st);
// An option's label (a popup's; UI text): the song's title when it has metadata.
void party_option_label(const FsState *st, const SessionContent *c, s32 popup, u8 opt, char *out, size_t n);
// An option's song metadata (the track popup), false when it has none: a theme file's from the
// theme's songs, a picked game track's from its stage (its title, else its id, and its game as the artist).
bool party_option_song(const FsState *st, const SessionContent *c, s32 popup, u8 opt, SessionSong *out);
// Where the popup shows option i's album art (UI space): a small square at its row's right end, false when that
// option has none. The app draws the picture there (app/songart.c); party_emit draws its frame.
// The art's source: a theme file (*theme = the content's theme index, *file its index), or a picked game
// track (*theme = -1, *file = -1, *stage and *track = 1..ntracks).
typedef struct PartyArt {
    s32 theme, file, stage, track;
} PartyArt;
bool party_art_rect(const FsState *st, const SessionContent *c, s32 i, f32 *x, f32 *y, f32 *w, f32 *h, PartyArt *src);
// "WAITING FOR P2  P3" for an open barrier (both barrier screens).
void fsession_emit_waiting(const FsState *st, f32 y, UiDrawList *dl);

