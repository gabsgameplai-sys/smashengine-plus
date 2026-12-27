// vicfxindex.h — the victory (and select-screen) motions' own EFFECTS and OBJECTS, read from the same motion scripts as
// their sounds (victoryx.h) and indexed in the import cache: what the select screen's live fighter and the baked portraits
// show beside the body (app/vicfx.h plays them; docs/ui/victory_fx.md; FRONTEND §3.19). Presentation and tools only.
//
// Per game a collector walks a fighter's motion scripts on the motion's own clock (vic_walk, the walk the sounds use) and
// lists, per motion, the events that put something on screen besides the body's bones:
//   effect        an effect spawned (the game's own effect id / name), on a bone with an offset, rotation and scale;
//   effect_stop   an effect ended by the script (id 0 / name "": every effect of the fighter);
//   prop          an object shown: an article or held prop (the game's article / item id or model name), on a bone;
//   prop_hide     an object put away (id as prop);
//   part          a model part switched: a = the part group (Melee's FtPartsDesc model), b = its variant (-1 none);
//   part_revert   every part group back to the fighter's default; part_remove: every group off;
//   face          an expression: a = the texture / face slot, b = its frame (Melee's eye and mouth TObjs);
//   vis           a visibility switch: a = what (the game's: Melee 0 held item, 1 article, 2 the fighter), b = on;
//   trail         a sword trail on (b 1) or off (b 0), a = the game's trail kind;
//   colour        a colour animation / flash: id the game's colour id, a = its argument;
//   marker        the motion exists and the collector found nothing to show (one row, frame 0).
// Where an effect ends besides `effect_stop`: `end` (0 the effect's own life, 1 at the motion's change (Melee's "destroy on
// state change"), 2 with the motion only while it plays (a loop held by the script)). `follow`: 1 it rides the bone, 0 it is
// placed where the bone was when it spawned and stays, 2 the game's own rule for that id (the backend knows it).
// raw[] keeps the command's words as the game has them, so a game's backend replays the command itself (Melee's 0x0A GFX
// goes through the match's ftCo_8009F834 arithmetic in melee_vfx.c), the decoded columns are for the docs and for checks.
//
// The index: <cache>/<game>/victory_fx/index.tsv, one file per game (a game's collector writes only its own; another game's
// agent adds rows to its file without touching this one's). First line "# smashengine victory fx index <version> <game>" (another
// version: stale, extracted again), "#" comments, then one row per event, tab separated:
//   fighter gkind motion frame kind id name bone ox oy oz rx ry rz scale follow end a b raw
// fighter the manifest id, gkind the game's own fighter kind (what the models and the player know it by); motion the pose name the live model and the bake play (bakeseq.h bake_seq_motion: Melee "wait",
// "selected", "win1", "win1_wait", .., "lose"; the others' as their poses name them); frame the motion's frame (60 per second,
// rate 1); name "-" none; bone the game's bone / part index (-1 the root / none); rot in radians; raw comma separated hex words
// ("-" none).
#pragma once
#include <stdio.h>

#include "sm_types.h"

#define VICFX_INDEX_MAGIC "# smashengine victory fx index"
#define VICFX_INDEX_VERSION 2
#define VICFX_MOTION 24
#define VICFX_NAME 48
#define VICFX_RAW 8

enum { VICFX_EFFECT, VICFX_EFFECT_STOP, VICFX_PROP, VICFX_PROP_HIDE, VICFX_PART, VICFX_PART_REVERT, VICFX_PART_REMOVE,
       VICFX_FACE, VICFX_VIS, VICFX_TRAIL, VICFX_COLOUR, VICFX_MARKER, VICFX_KINDS };
extern const char *const kVicFxKindNames[VICFX_KINDS];
enum { VICFX_END_LIFE, VICFX_END_CHANGE, VICFX_END_MOTION };
enum { VICFX_PLACED, VICFX_FOLLOW, VICFX_FOLLOW_GAME };

typedef struct VicFxEv {
    char motion[VICFX_MOTION];
    f32 frame;
    u8 kind;                  // VICFX_*
    u8 follow, end;           // VICFX_FOLLOW*, VICFX_END_*
    s32 id;                   // the game's effect / article / colour id (-1 none)
    char name[VICFX_NAME];    // the game's name of it ("" none)
    s32 bone;                 // the game's bone / part index (-1 none)
    f32 off[3], rot[3], scale;
    s32 a, b;                 // kind-specific (above)
    u32 nraw, raw[VICFX_RAW]; // the command's words
} VicFxEv;

typedef struct VicFxList {
    VicFxEv *ev;
    u32 n, cap;
} VicFxList;
void vicfx_list_free(VicFxList *l);
VicFxEv *vicfx_list_add(VicFxList *l, const char *motion, f32 frame, u8 kind);   // NULL out of memory; bone -1, scale 1
void vicfx_list_mark(VicFxList *l, const char *motion);   // a marker unless the motion has rows already

// A game's collector: (the game's kind, the manifest id) -> its motions' events appended. Returns the motions found (>= 0),
// -1 the fighter's data can't be read. The caller holds the game's lock.
typedef s32 (*VicFxCollect)(s32 kind, const char *fid, VicFxList *out, FILE *log);
s32 vicfx_collect_melee(s32 kind, const char *fid, VicFxList *out, FILE *log);
s32 vicfx_collect_ult(s32 kind, const char *fid, VicFxList *out, FILE *log);   // vicfxindex_ult.c
s32 vicfx_collect_brawl(s32 kind, const char *fid, VicFxList *out, FILE *log);   // vicfxindex_brawl.c

s32 vicfx_collect_ssb64(s32 kind, const char *fid, VicFxList *out, FILE *log);   // vicfxindex_ssb64.c

s32 vicfx_collect_sm4sh(s32 kind, const char *fid, VicFxList *out, FILE *log);   // (vicfxindex_sm4sh.c)
VicFxCollect vicfx_collector(s32 game);   // ManifestGame -> its collector, NULL none yet

// One row's text (no newline) / a row parsed (false: not a row). fighter is the row's first column.
size_t vicfx_row_text(const char *fighter, s32 gkind, const VicFxEv *e, char *out, size_t n);
bool vicfx_row_parse(const char *line, char *fighter, size_t fn, s32 *gkind, VicFxEv *e);

// The whole game into its index (every fighter of its roster, or `only`: the other fighters' rows kept). Returns the fighters
// with at least one event besides markers, -1 when the game isn't open, it has no collector or the cache has no root.
s32 vicfx_extract_game(s32 game, const char *only, FILE *log);
bool vicfx_index_path(s32 game, char *out, size_t n);

// --- reading the index (the player's side) ----------------------------------------------------------------------------
typedef struct VicFxSet {
    u8 game;
    char fighter[48], motion[VICFX_MOTION];
    s32 kind;                 // the game's fighter kind
    s32 first, n;             // VicFxTable.ev[first .. first + n), by frame
} VicFxSet;
typedef struct VicFxTable {
    VicFxSet *set;
    s32 n, cap;
    VicFxEv *ev;
    s32 nev, evcap;
    u32 loaded;               // games read (bit per ManifestGame)
} VicFxTable;
void vicfx_table_init(VicFxTable *t);
void vicfx_table_free(VicFxTable *t);
// An index's text for `game` (its earlier sets dropped). The sets read, -1 another version or no header (stale).
int vicfx_table_parse(VicFxTable *t, s32 game, const char *text, size_t len);
// The file: 1 read, 0 none, -1 stale or unreadable.
int vicfx_table_load(VicFxTable *t, s32 game, const char *path);
// A fighter's events of a motion (the pose name as the index has it), NULL none listed.
const VicFxSet *vicfx_table_find(const VicFxTable *t, s32 game, const char *fighter, const char *motion);
// The same by the game's fighter kind.
const VicFxSet *vicfx_table_find_kind(const VicFxTable *t, s32 game, s32 kind, const char *motion);
