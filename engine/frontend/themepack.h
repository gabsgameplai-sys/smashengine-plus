// themepack.h — a theme's sound pack (theme.toml `sound_pack = "pack.toml"`; research/ui/mlg_theme.md "Sound"): clips layered over
// the games' own sounds on named events, the cinematic's and the victory screen's music, and the hit marker's picture.
//
// Local presentation: never one of the room's agreed files, never on the wire, never hashed. This unit only parses the file (no
// SDL, no app dependencies, so the tests link it); the player (app/packplay.h) decodes the clips and plays the cues, and the trigger
// detector (packtrig.h) says when an event happens.
//
//   [music]
//   cinematic = "media/music/cinematic.ogg"    # the final blow's track (ui/mlgcine.h's clock; it starts at MLG_SONG_AT)
//   victory = "media/music/victory.ogg"        # the victory screen's, for a match that ended without the cinematic
//   [image]
//   hit_marker = "media/img/hit_marker.png"
//   [[cue]]                                    # one per event, any number of them
//   on = "hit"                                 # the event (kPackEventNames)
//   files = ["media/sfx/a.ogg", "media/sfx/b.ogg"]   # one is picked (deterministically: packtrig.h pack_pick)
//   chance = 0.1                               # 0..1, default 1
//   gain_db = -3.0                             # default 0
//   replace = false                            # true: the game's own sound for that event doesn't play (the menus' accept and back)
//   cooldown = 0.5                             # seconds before this cue may play again, default 0
//
// Unknown tables, keys and events are errors, reported with their line. A path is relative to the pack's folder, without "..".
#pragma once
#include "sm_types.h"

typedef enum PackEvent {
    PK_HIT, PK_HIT_SMALL, PK_HIT_MEDIUM, PK_HIT_BIG, PK_HIT_STUN_SMALL, PK_HIT_STUN_BIG, PK_SWING_SMALL, PK_SWING_BIG, PK_JUMP, PK_DODGE,
    PK_GRABBED, PK_UPSMASH_HIGH, PK_DEATH, PK_RESPAWN, PK_KO_CHEER, PK_MATCH_INTRO, PK_GO, PK_STRAY, PK_MENU_ACCEPT, PK_MENU_BACK,
    PK_CSS_PICK, PK_QUICKSCOPE, PK_CROWD_LONG, PK_EVENT_COUNT
} PackEvent;
extern const char *const kPackEventNames[PK_EVENT_COUNT];   // "hit", "hit_small", ...

#define PACK_PATH_MAX 128
#define PACK_FILES_MAX 24          // clips one cue picks from
#define PACK_CUES_MAX 40
#define PACK_CLIPS_MAX 160         // distinct clips in a pack (a cue's files, shared by name)

typedef struct PackCue {
    u8 on;                         // PackEvent
    u8 nfiles;
    bool replace;
    u8 _pad;
    f32 chance;                    // 0..1
    f32 gain_db;
    f32 cooldown;                  // seconds
    u16 line;                      // its [[cue]] line
    u16 clip[PACK_FILES_MAX];      // index into ThemePack.clips
} PackCue;

typedef struct ThemePack {
    char music_cinematic[PACK_PATH_MAX];   // "" none
    char music_victory[PACK_PATH_MAX];
    char hit_marker[PACK_PATH_MAX];
    u32 ncues;
    PackCue cue[PACK_CUES_MAX];
    u32 nclips;
    char clips[PACK_CLIPS_MAX][PACK_PATH_MAX];   // every distinct file the cues name, in first-mention order
} ThemePack;

// Parse pack.toml's text. 0, or -1 with "line N: ..." in err.
int themepack_parse(ThemePack *p, const char *text, char *err, size_t errlen);
// The cue index of the first cue for an event at or after `from` (-1 none): several cues may share an event.
s32 themepack_next_cue(const ThemePack *p, PackEvent on, s32 from);
// Whether the pack has any cue for the event, and any that replaces the game's own sound.
bool themepack_has(const ThemePack *p, PackEvent on);
bool themepack_replaces(const ThemePack *p, PackEvent on);
