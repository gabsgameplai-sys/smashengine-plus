// sevent.h — the stage select's special events (research/ui/special_events.md; ship plan "Special events"): one time in ten the
// Random tile is something else, and picking it plays the event's screen (SESSION_EVENT) and starts what the event leads to.
//
// Synced, like the rest of the flow: the draw is a pure function of the session's seed and match count (party_hash), so every peer
// has the same one and backing out of the stage select doesn't draw again; which events a room may draw is the content's
// (SessionContent.events: the events every peer's own game files can show, agreed in the content round). What the screen looks and
// sounds like is each machine's (app/challenger.h), a function of the clock kept here.
//
// The table (kSpecialEvents) is all a new event needs on this side: its id, the games it requires, its check of the files, and a case
// in sevent_launch for what it starts.
#pragma once
#include "sm_types.h"

struct FSession;
struct FsState;
struct SessionContent;
struct PadFrame;

enum { SEVENT_NONE, SEVENT_TABUU, SEVENT_COUNT };   // PartyState.event; SessionContent.events has bit 1 << SEVENT_*
#define SEVENT_ONE_IN 10u   // the draw's odds

typedef struct SpecialEvent {
    const char *id;          // the dev option's name (--event ID), the log's
    const char *label;       // what the tile's label comes to read
    u32 games;               // ManifestGame bits every peer must have
    bool (*files)(void);     // this machine's open game files hold what its screen needs
} SpecialEvent;
// Tabuu's screen: one of the game's own (its fighter's picture swapped for his: app/challenger.c), its camera, his trophy.
#define SEVENT_CHALLENGER_PAC "menu/cmnwindow/challenger/Challenger07.pac"
#define SEVENT_CHALLENGER_CAMERA "menu/defaultcamera/CharacterSelect.brres"
#define SEVENT_TABUU_TROPHY "toy/fig/Taboo.brres"
#define SEVENT_TABUU_LEVEL "stage/adventure/420101.pac"   // the fight: his enemy data and model (research/brawl/tabuu.md)
extern const SpecialEvent kSpecialEvents[SEVENT_COUNT];
s32 sevent_find(const char *id);   // SEVENT_*, SEVENT_NONE for an unknown id

// The events `game`'s open files can show (bits), for that game's content part (session_content_load).
u32 sevent_files(s32 game);

// The room's theme takes events: neither a weird nor a special one (theme.h: both are `night_only`; a weird one has a set stage too), and
// the session isn't set up for a mode of its own (to the beat, a video mask).
bool sevent_theme_ok(const struct FsState *st, const struct SessionContent *c);
// The draw for the stage select opening now (SEVENT_NONE nine times in ten); `force` (a dev option, local sessions only): that event
// whenever the content has it.
s32 sevent_draw(const struct FsState *st, const struct SessionContent *c, s32 force);

// --- the screen's clock (FsState.timer, ticks since the room's barrier let it begin) ---------------------------------------------------
// Brawl's own, from sora_menu_challenger.rel's muChallengerApproachTask and scChallenger, checked against the running game
// (research/brawl/challenger.md; claims brawl.menu.challenger-*): the first animation (60 frames) and the siren start together, a button
// is read from 62 ticks on, the second animation (62 frames) starts 2 ticks after the press, and the siren is cut when it ends.
#define SEVENT_LEAD 24u         // ours: black before the siren (the game's black is its loading: 48 frames from its disc)
#define SEVENT_READ_AT 62u      // first tick, from the siren's, that reads a button
#define SEVENT_OUT_AT 2u        // the second animation, from the press
#define SEVENT_OUT_TICKS 62u    // its length; the siren stops here
#define SEVENT_END_TICKS 3u     // then the scene ends
#define SEVENT_HOLD_MAX 720u    // ours: the screen goes on by itself this long after the first button it would have read (the game waits for ever)

typedef struct SeventClock {
    bool on;        // the screen's phase, its barrier passed
    s32 event;      // SEVENT_*
    s32 in;         // frame of the first animation (clamped to its last), -1 before the siren
    s32 out;        // frame of the second one, -1 until it plays
    bool siren;     // sounding now
    bool pressed;   // a button was read (or the hold ran out)
} SeventClock;
SeventClock sevent_clock(const struct FsState *st);

// This match was started by event `event`'s screen (from LOADING to the end of its results).
bool sevent_started(const struct FsState *st);

// fsession.c's: no event (a stage select opening, a match starting); open the screen for the drawn event; step it; and what the event starts when its screen is over.
void sevent_clear(struct FsState *st);
void sevent_open(struct FSession *s);
void sevent_step(struct FSession *s, const struct PadFrame *in);
void sevent_launch(struct FSession *s);
