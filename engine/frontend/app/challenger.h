// challenger.h — a special event's screen (sevent.h, SESSION_EVENT): Brawl's "challenger approaching", with Tabuu as the challenger.
//
// Everything on it is the game's own, from the user's files (research/brawl/challenger.md): the two models, their animations, the camera,
// the siren and the button's sound. One thing isn't: the game has no picture of Tabuu, so the fighter's white mask in the model is swapped
// for one made from his trophy (import/challenger_art.h); the game's own materials then make it the black silhouette and its red copy.
//
// Presentation: a function of the synced clock (sevent_clock). Loaded on an importer worker from the moment the stage select offers the
// event, so it is there when it is picked; the phase's barrier waits for it otherwise.
#pragma once
#include "au_mix.h"
#include "fsession.h"
#include "importer.h"

// Once a frame (main thread): loads what the session is about to need, uploads what arrived.
void challenger_frame(Importer *imp, const FSession *s);
// This machine's side of the event's barrier: true once the screen is up or known not to be (challenger_cant).
bool challenger_ready(Importer *imp, const FSession *s);
bool challenger_cant(void);   // it can't be shown here (logged): the room goes straight to the match
// SESSION_EVENT's picture over the whole viewport (black before the screen's first frame).
void challenger_draw(const FSession *s, u32 w, u32 h);
// Its sounds on the app's mixer, kept to the displayed clock (a misprediction cuts them, as the games' adapters do).
void challenger_audio(AuMixer *mix, const FSession *s);
void challenger_shutdown(void);
