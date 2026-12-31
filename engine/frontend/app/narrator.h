// narrator.h — a narrator's voice clips and how they play: the match's calls, a fighter's name, the winner's lead and name.
//
// A voice is a folder under <night pack>/victory/voice/<voice>/ (tools/voice/render_voice.py renders it from a system voice; never
// shipped with the repository):
//     lead.wav               "This game's winner is": the night victory screen's lead (also the winner_is call)
//     names/<fighter_id>.wav the fighter's name (data/fighters.toml ids)
//     calls/<call>.wav       the match's calls, the names of SmCall (engine/core/sm_start.h): ready, 3, 2, 1, go, game, time,
//                            sudden_death, no_contest, winner_is
// Any clip may be missing: a lookup says so and the caller keeps what it would have played.
//
// Who uses it. A theme asks for a voice with theme.toml `narrator = "<voice>"` (the MLG theme: Daniel): audio.c replaces the games'
// announcers with it for every call and name it has a clip for. The night victory screen's own narration (audio.c night_voice) plays
// its lead and the winner's name through the same module, with a voice named by the environment (SM_VICTORY_VOICE, Fred by
// default) where the theme names none. Nothing here reads or writes synced state, and neither user depends on the other: dropping
// the night screen's narration leaves the theme's narrator alone.
//
// For a scene that speaks the winner's two lines on its own schedule (the MLG victory scene, app/mlg_victor): a Narrator is the
// one audio.c owns (app_audio_narrator); then
//     narrator_lead(n)            starts "This game's winner is" (0: this voice has no lead: the caller moves on)
//     narrator_lead_done(n)       the lead has ended, or this voice has no lead; false before narrator_lead (poll it: the name goes ~0.3 s after it)
//     narrator_name(n, id)        starts the fighter's name (a manifest id: "fox"; 0: no clip)
//     narrator_stop(n)            cuts what it started (a scene taken back by a rollback)
// Every function is a no-op without a voice or a mixer.
#pragma once
#include "au_fx.h"
#include "au_mix.h"
#include "sm_start.h"

typedef struct Narrator Narrator;

// The mixer the voices start on (its voice bus). Not owned.
Narrator *narrator_create(AuMixer *mix);
void narrator_destroy(Narrator *n);   // cuts its voices, frees the clips

// Chooses the voice: its clips are decoded now (the lead and the calls; names the first time each is asked for), levelled so a voice
// reads over the music. The voice before it is cut first. NULL or "": none. True when the voice has at least one clip.
bool narrator_set_voice(Narrator *n, const char *voice);
// The same from a folder (tests). The voice's name for narrator_voice is the folder's.
bool narrator_set_dir(Narrator *n, const char *dir);
const char *narrator_voice(const Narrator *n);   // "" none
bool narrator_active(const Narrator *n);         // a voice with at least one clip

bool narrator_has_call(const Narrator *n, SmCall c);    // SM_CALL_NAME and SM_CALL_WINS have no clip of their own: use narrator_has_name
bool narrator_has_name(Narrator *n, const char *id);
u32 narrator_call(Narrator *n, SmCall c);               // the voice handle (0: no clip)
u32 narrator_name(Narrator *n, const char *id);
f32 narrator_name_seconds(Narrator *n, const char *id);   // 0 without a clip
void narrator_cancel(Narrator *n, u32 handle);          // a mispredicted call: gone in a few ms

u32 narrator_lead(Narrator *n);
bool narrator_lead_done(const Narrator *n);
void narrator_stop(Narrator *n);
bool narrator_speaking(const Narrator *n);              // a clip of it is sounding now (audio.c ducks the pack's event cues under it)
f32 narrator_lead_seconds(const Narrator *n);           // 0 without a lead
f32 narrator_call_seconds(const Narrator *n, SmCall c); // 0 without a clip

// The match's calls under rollback (the rollback queue au_fx.h; audio.c routes SM_EV_NARRATE and the select's name call here). An event is
// kept by its queue slot (its index in FxQueue.inst): the voice it started, so a resim that doesn't re-emit it cancels that voice.
//   narrator_event_takes  does the voice have a clip for this event? SM_EV_NARRATE's SmCall; for SM_CALL_NAME the fighter's id (the
//                         caller works it out), else NULL. False: the game's own announcer speaks.
//   narrator_event_spawn  starts it (call it from the queue's on_spawn, with the slot); *seconds gets its length. Returns the voice (0 refused).
//   narrator_event_cancel on_cancel: true when the narrator had this slot's event (its voice is cut)
//   narrator_event_final  on_final: the slot is released (the clip plays out); true when it was the narrator's
bool narrator_event_takes(Narrator *n, const SimEvent *ev, const char *fighter_id);
u32 narrator_event_spawn(Narrator *n, s32 slot, const SimEvent *ev, const char *fighter_id);
bool narrator_event_cancel(Narrator *n, s32 slot);
bool narrator_event_final(Narrator *n, s32 slot);
// The same for the select screen's name call (the slot of an SM_EV_UI event): the narrator says the fighter's name.
u32 narrator_name_event(Narrator *n, s32 slot, const char *fighter_id);
