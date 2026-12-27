// themesnd.h — a theme's sound replacement map (theme.toml [sounds]; research/ui/party_flow.md), over the
// audio layer's own sound events: every game's cosmetic SimEvents (ssb64_sound.h, melee_sound.h,
// brawl_sound.h, sm4sh_sound.h, ult_sound.h).
//
// Keys, most specific first:
//   "<game>:<id>"  one sound of one game, by that game's own id: SSB64's FGM id (SSB64_SFX_ID), Melee's sound
//                  id (bank * 10000 + index, MSFX_ID), Brawl's brsar index (BSFX_ID; a hit: its sound type),
//                  Smash 4's sound id (args[0]: row << 16 | entry; a hit: its SFX type), Ultimate's label's
//                  hash40 low word (USE_LABEL; a hit: its sound attribute); decimal or 0x hex
//   hit            every hit sound (SSB64_SFX_F_HIT, Melee's shared hit track, BRAWL_EV_HIT_SFX, S4_EV_HIT_SE,
//                  ULT_EV_HIT_SE)
//   voice          the fighters' voices (the games' voice flags and events)
//   step           footsteps and landings
//   sfx            every other sound effect
//   all            anything not matched above
// The replacement is a presentation mapping on the output side, like au_fx's confirm and cancel: the
// app's audio takes the event instead of the game's adapter and plays the clip, keyed by the event, so a
// rollback cancels it as it would the original. Stops and the games' music aren't replaced. Headless.
#pragma once
#include "sm_sim.h"
#include "theme.h"

typedef enum ThemeSoundClass { TSND_NONE, TSND_HIT, TSND_VOICE, TSND_STEP, TSND_SFX } ThemeSoundClass;
extern const char *const kThemeSoundClassNames[5];   // "", "hit", "voice", "step", "sfx"

// A sound event's class and its "<game>:<id>" key; TSND_NONE for an event that doesn't start a sound.
ThemeSoundClass theme_sound_classify(const SimEvent *ev, char *key, size_t n);
// The file a definition's map plays for the event instead, -1 for none. `files`: the agreed file bits
// (SessionTheme.files: a clip some peer lacks is never played).
s32 theme_sound_lookup(const ThemeDef *d, u64 files, const SimEvent *ev);
