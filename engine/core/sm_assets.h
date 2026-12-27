// sm_assets.h — MatchAssets: everything a match reads but never changes (FRONTEND §2.2, §3.1).
//
// A match's game modules, characters, animation clips, move scripts, stage geometry and each
// game's imported data (its DataArena, big-endian, in the game's own layout) are built once at
// match setup, before tick 0, and are immutable from then on. Sim state names them by integer
// handles (GameId, CharId, ClipId, ScriptId) and never by pointer, so World stays
// position-independent. Nothing is loaded while the sim runs.
//
// Every peer builds the same MatchAssets from the same match description: each game's builder
// loads into a fresh arena in a fixed order, so equal game data gives equal bytes.
// match_assets_hash is a content hash of that, for the netplay handshake; match_assets_save turns
// a MatchAssets into opaque bytes (the hash's input; nothing sends them to a peer: no player ever gets another's game
// data).
#pragma once
#include "sm_data.h"
#include "sm_world.h"

// Game ids: MatchAssets.games is indexed by these, and GameModule.id / Entity.game hold them.
enum SmGame {
    SM_GAME_NONE, SM_GAME_SSB64, SM_GAME_MELEE, SM_GAME_BRAWL, SM_GAME_SM4SH, SM_GAME_ULTIMATE, SM_GAME_COUNT
};
_Static_assert(SM_GAME_COUNT <= 8, "World.game_ext has 8 game slots");

#define SM_MAX_CHARS 16
#define SM_GAME_WORDS 8

// The stage as another game's fighters see it (research/crossgame.md §1.2, §1.3), built at match setup
// when fighters of a game other than the stage's are in the match (match_assets_build_views): the
// geometry, points and rectangles in that game's units (times k, the stage's scale over the game's), the
// materials through the shared enum (SM_MAT_*: the stage game's EnvRules.material_out, the fighter game's
// material_in), each line's raw game flags from its shared surface flags (the fighter game's
// surface_in; 0 without one) and, for a game that only knows single segments (EnvRules.polylines off),
// every polyline split into its segments, linked in a chain. Derived from the stage and the game modules
// alone, so every peer builds the same bytes; not serialized.
typedef struct StageView {
    u8 built;                    // a view of its own (else the game sees MatchAssets.stage)
    u8 split;                    // polylines split into segments
    u8 _pad[2];
    f32 k;                       // stage units -> this game's: multiply (1: the same units)
    Stage stage;                 // owned arrays
    s32 *line_orig;              // line -> the stage's own line (a split line names the polyline it came from)
} StageView;
// Views per game and xgame.size rule (SM_XG_SIZE_*: under NORMALISED a game's scale is sm_game_scale's).
#define SM_VIEW_SIZES 2

struct MatchAssets {
    const GameModule *games[SM_GAME_COUNT];            // NULL = not in this match
    DataArena data[SM_GAME_COUNT];                     // each game's imported data (owned)
    u32 game_words[SM_GAME_COUNT][SM_GAME_WORDS];      // the game's per-match values (DataAddrs of
                                                       // its common tables, ...), serialized as-is
    GameId stage_game;                                 // SM_GAME_NONE = no stage
    Stage stage;                                       // geometry and the objects' start state (owned)
    StageView view[SM_GAME_COUNT][SM_VIEW_SIZES];      // the stage as each other game sees it (derived)
    u32 nchars;
    CharData *chars[SM_MAX_CHARS];                     // CharId -> character (owned via char_free)
    u32 nclips, capclips;
    const Clip **clips;                                // ClipId -> clip; [0] = NULL (owned)
    u32 nscripts, capscripts;
    const Script **scripts;                            // ScriptId -> script; [0] = NULL (owned)
    // A split match's side B (sm_split.h, research/crossgame.md §18): the match as side B's code sees it. Everything
    // but its stage, its stage views and its stage game's game_words is this one's (shared, not owned by it);
    // owned by this MatchAssets. NULL: not a split match.
    struct MatchAssets *side_b;
    // A stage cycle's other stages (sm_cycle.h, research/crossgame.md §23): stage k (1..ncycle) is cycle[k - 1], the match as
    // it is with that stage in place. Each is made as side_b is (everything but its stage, its views and its stage game's
    // game_words is this one's); owned by this MatchAssets. ncycle 0: no cycle.
    u32 ncycle;
    struct MatchAssets *cycle[7];   // SM_CYCLE_MAX - 1
};

void match_assets_init(MatchAssets *a);
void match_assets_free(MatchAssets *a);

void match_assets_add_game(MatchAssets *a, const GameModule *g);
// Take ownership of a heap clip (its tracks, their segments and its name). NULL gives 0.
ClipId match_assets_add_clip(MatchAssets *a, const Clip *c);
// Take ownership of a heap script and its words; the name is copied. NULL gives 0.
ScriptId match_assets_add_script(MatchAssets *a, const Script *s);
// Take ownership of a character (freed through its game's char_free). Returns its CharId.
CharId match_assets_add_char(MatchAssets *a, CharData *c);
// Take ownership of a stage's arrays (verts, lines, objects, points) for `game`.
void match_assets_set_stage(MatchAssets *a, GameId game, const Stage *st);
// Take ownership of `game`'s data arena.
void match_assets_set_data(MatchAssets *a, GameId game, DataArena arena);
// Take ownership of `arena` as more of `game`'s data: with none yet, as match_assets_set_data; else its bytes go
// after what is there, which keeps its addresses (a split's or a stage cycle's second stage of one game, whose loader
// makes an arena of its own). Returns the address `arena`'s base now has: an address v in it is v - base + that.
DataAddr match_assets_more_data(MatchAssets *a, GameId game, DataArena arena);
// More than one game in the match (a mixed match).
bool match_assets_mixed(const MatchAssets *a);
// A game's scale to canonical units in this match: GameModule.unit_scale, times SM_XG_SSB64_SIZE for
// SSB64 in a mixed match under xgame.size NORMALISED
// (research/crossgame.md §1.2, §11.3, §13).
f32 sm_game_scale(const MatchAssets *a, GameId game, u8 xg_size);
#define SM_XG_SSB64_SIZE 1.25F
// The factor from game `game`'s units to the stage's in this match (sm_game_scale's ratio; 1 for the
// stage's own game, a match without a stage or an unknown game). Presentation draws every game's
// positions and sizes in the stage's units through it (research/crossgame.md §11.4).
f32 sm_units_to_stage(const MatchAssets *a, GameId game, u8 xg_size);
// A split match's side B (MatchAssets.side_b): its stage (taken over, as match_assets_set_stage takes one) of
// `game`, with the game_words that game's stage loader wrote for it (`words`, SM_GAME_WORDS of them; NULL: this
// match's). Call after every game, character and stage A are in: side B shares them.
void match_assets_set_side_b(MatchAssets *a, GameId game, const Stage *st, const u32 *words);
// A derived copy of `a` that differs in its stage only (the games, data, characters, clips and scripts are `a`'s, shared, and must outlive it):
// `st` (arrays heap-allocated with malloc and TAKEN OVER, as match_assets_set_stage takes them; its runtime pieces are added and the stage
// views of the other games built, so the stage's game and every game's view of it work as in a match). The results screen's sandbox runs the
// winner on a flat stage this way (frontend/resactor.c). NULL on failure (st is then still the caller's). Free it with
// match_assets_free_with_stage, never match_assets_free.
// A stage cycle's next stage (MatchAssets.cycle): as match_assets_set_side_b. False when the cycle is full.
bool match_assets_add_cycle(MatchAssets *a, GameId game, const Stage *st, const u32 *words);
MatchAssets *match_assets_with_stage(const MatchAssets *a, const Stage *st);
void match_assets_free_with_stage(MatchAssets *d);
// Build the stage views (StageView) for every game in the match but the stage's. Call once every game,
// character and the stage are in (the match builder's last step).
void match_assets_build_views(MatchAssets *a);

// Serialization: a versioned, little-endian byte stream with no host pointers in it. Returns false on
// failure (err says why). There is no loader: a match's assets are always built, never read back.
bool match_assets_save(const MatchAssets *a, u8 **bytes, size_t *len, char *err, size_t errlen);
// Content hash: the hash of the serialized bytes (0 if the assets can't be serialized).
u64 match_assets_hash(const MatchAssets *a);
// The same from match_assets_save's bytes.
u64 match_assets_hash_bytes(const u8 *bytes, size_t len);

// A stage's geometry, points and rectangles in the MatchAssets format (Stage.game is not stored),
// for importers that cache stages (sm_cache.h). sm_stage_load allocates the arrays (free them as the
// game's stage_free does); false on a short or malformed stream.
void sm_stage_save(SmWriter *w, const Stage *st);
bool sm_stage_load(SmReader *r, Stage *st);

// Hash of bytes as little-endian 64-bit words (the checksum and content-hash function).
u64 sm_hash64(const void *p, size_t n, u64 seed);

// --- byte streams for serialization (game modules use them in char_save) ---------
struct SmWriter { u8 *buf; size_t len, cap; };
void sm_put_bytes(SmWriter *w, const void *p, size_t n);
void sm_put_u8(SmWriter *w, u8 v);
void sm_put_u16(SmWriter *w, u16 v);
void sm_put_u32(SmWriter *w, u32 v);
void sm_put_f32(SmWriter *w, f32 v);
void sm_put_str(SmWriter *w, const char *s);            // NULL and "" are distinct

struct SmReader { const u8 *p; size_t len, pos; bool bad; };
void sm_get_bytes(SmReader *r, void *out, size_t n);    // a short read sets bad and zero-fills
u8 sm_get_u8(SmReader *r);
u16 sm_get_u16(SmReader *r);
u32 sm_get_u32(SmReader *r);
f32 sm_get_f32(SmReader *r);
char *sm_get_str(SmReader *r);                          // heap copy (caller frees), NULL if it was NULL
