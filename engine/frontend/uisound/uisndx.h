// uisndx.h — the games' own menu sounds (FRONTEND §3.19): the catalogue of candidates per UI action and game
// (where each comes from: research/<game>/claims.toml "<game>.ui.*"), and their extraction from the game's data
// into the import cache through the games' audio adapters, as sysaudio extracts the narrator:
//
//   <cache>/<game>/sysaudio/ui/<action>/<name>.wav   each candidate, as the game plays it (SSB64's FGM scripts and
//                                                    Melee's sound ids rendered through the adapter, 48 kHz
//                                                    stereo; the others' entries decoded as their data has them)
//   <cache>/<game>/sysaudio/ui/index.tsv             action, name, file (relative to ui/), frames, rate, channels,
//                                                    peak, source, what, ref
//
// A clip is named in the map (uisnd.h) as "<game>:<name>". Names: SSB64 "fgm_<id>" (the FGM id), Melee "sfx_<id>"
// (the sound id, bank * 10000 + index), Brawl the RSAR sound's name, Smash 4 the nus3bank entry's, Ultimate the
// nus3audio entry's. Extracted assets may be committed in the repo.
// Presentation and tools only: never sim code. Needs the game open (gamedata) and its lock held by the caller
// when other threads use the game (sm_lock.h).
#pragma once
#include <stdio.h>

#include "au_mix.h"
#include "sm_types.h"

typedef struct UiSndClipDef {
    u8 game;             // ManifestGame
    u8 action;           // UiSndAction
    const char *name;    // the clip's name (above)
    const char *src;     // where the extractor finds it: a bank or folder ("" for SSB64's and Melee's ids)
    const char *what;    // what it is in the game
    const char *ref;     // the decomp function or the claim it comes from
} UiSndClipDef;

extern const UiSndClipDef kUiSndCatalog[];
extern const u32 kUiSndCatalogCount;
// The catalogue's entry for a game's clip name (the first action that lists it), NULL none.
const UiSndClipDef *uisndx_find(s32 game, const char *name);

// Write the game's catalogued clips under dir (<root>/<game>/sysaudio): ui/<action>/<name>.wav and ui/index.tsv.
// The game must be open. Returns the clips written (each action's copy counted); log may be NULL.
u32 uisndx_extract_game(s32 game, const char *sysaudio_dir, FILE *log);

// An event rendered through a game's adapter to silence (tools): stereo s16 at AU_RATE, heap, *frames 0 when silent.
// busy: the adapter's own sound engine still running something (NULL none).
struct AuGame;
struct SimEvent;
s16 *uisndx_render_event(AuMixer *m, const struct AuGame *g, const struct SimEvent *ev, s32 (*busy)(const void *self), u32 *frames);
// A mixer ready for uisndx_render_event: every bus and master at 1, the music muted, the start-up fade past.
void uisndx_prepare_mixer(AuMixer *m);
