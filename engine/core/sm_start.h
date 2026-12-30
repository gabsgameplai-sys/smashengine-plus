// sm_start.h — the match start: the countdown ("3, 2, 1, GO!") and the fighters' entrances (FRONTEND §3.10
// "The match start").
//
// The countdown is the stage's game's, whoever the fighters are: its timing (when each call is made, when the
// fighters take control) and its narrator (the presentation plays the stage game's voice for the calls). It is
// sim state (World.game_status, World.go_tick), so it is synced, rolls back and replays like the rest:
//   - sim_countdown_enable, after sim_start_match: every fighter body enters its game's entrance
//     (GameModule.entry; without one it stands at its spawn point), at once or, in the games that bring the players
//     in one after another, on its port's tick (GameModule.entry_delay, World.entry_tick: until then the fighter
//     waits unseen, sm_entry_pending), every game in the match holds its GO-started
//     logic (GameModule.match_hold: Melee's stage timers), and the countdown runs;
//   - while it runs (tick < go_tick) the fighters' input reads neutral: every game ignores its pads until GO
//     (each game's own gate is cited in sm_start.c);
//   - on each call's tick the sim emits SM_EV_NARRATE (game = the stage's, entity -1) with the call; at GO the
//     games' holds are released and game_status becomes SM_GS_PLAY.
// A harness that never calls sim_countdown_enable plays at once, as before (game_status SM_GS_PLAY, go_tick 0).
#pragma once
#include "sm_world.h"

// World.game_status (as the frontend's live play sets it; the trace harnesses leave it 0)
enum { SM_GS_PLAY = 0, SM_GS_COUNTDOWN = 1 };

// The narrator's calls (SM_EV_NARRATE's args[0]); the presentation maps them to each game's clips.
//   SM_CALL_NAME   a fighter's name ("Fox!": the character select's and the results' call): args[1] the fighter's
//                  SmGame, args[2] its fighter kind in that game (SessionFighter.kind), args[3] (nargs 4) its costume,
//                  the game's own number + 1 (0 or absent: the fighter's base call; Smash 4 and Ultimate name some
//                  costumes on their own: Larry, Alph, Alex). A game's narrator names its own game's fighters only (a
//                  call for another game's fighter is silent);
//   SM_CALL_WINS   the results' "...wins!" after a name, where the game has one (not emitted: every game's results
//                  say SM_CALL_WINNER_IS then SM_CALL_NAME, fsession.c results_narrate).
typedef enum SmCall {
    SM_CALL_READY, SM_CALL_3, SM_CALL_2, SM_CALL_1, SM_CALL_GO, SM_CALL_GAME, SM_CALL_TIME, SM_CALL_SUDDEN_DEATH,
    SM_CALL_WINNER_IS, SM_CALL_NO_CONTEST, SM_CALL_NAME, SM_CALL_WINS, SM_CALL_COUNT
} SmCall;
extern const char *const kSmCallNames[SM_CALL_COUNT];   // "ready", "3", "2", "1", "go", "game", ..., "name", "wins"

// System events: emitted with entity -1 and game = the stage's game (sim_emit_game). Kinds in a range no game's
// own events use. SM_EV_NARRATE: args[0] SmCall; with SM_CALL_NAME also args[1] the fighter's SmGame and args[2]
// its fighter kind in that game (nargs 3; nargs 4 adds its costume + 1).
#define SM_EV_SYSTEM 0x53590000u   // "SY"
#define SM_EV_NARRATE (SM_EV_SYSTEM | 1u)
static inline bool sm_event_is_system(u32 kind) { return (kind & 0xFFFF0000u) == SM_EV_SYSTEM; }

// A game's countdown, in ticks from the match's first (tick 0).
#define SM_COUNTDOWN_CALLS 5
typedef struct SmCountdown {
    u16 call_tick[SM_COUNTDOWN_CALLS]; // when each call is made (the number or word shows from then on)
    u8 call[SM_COUNTDOWN_CALLS];       // SmCall, in order; SM_CALL_COUNT = unused slot
    u8 ncalls;
    u16 go;                            // the first tick the fighters' input is read
    u16 go_show;                       // ticks "GO!" stays on screen
    const char *ref;                   // where the timing comes from (decomp function or claim id)
} SmCountdown;

// The countdown a match on game `stage_game`'s stage runs (never NULL: a game without one known gets the generic).
const SmCountdown *sm_countdown(GameId stage_game);
// The countdown this match runs: its stage game's, or the game's own where ours is shortened when World.countdown_own is set
// (SSB64's 390-tick one, for the trace harnesses).
const SmCountdown *sm_match_countdown(const World *w);

// The countdown's own clock at the World's tick: ticks since World.countdown_at, the tick its table counts from (the match's
// first shown tick: after a mixed match's entrance pre-roll, sim_countdown_enable); negative before it (the pre-roll). Every sign and call
// reads its table at this time.
static inline s64 sm_countdown_time(const World *w) { return (s64)w->tick - (s64)w->countdown_at; }

// The fighter body is still in its entrance (not yet its player's): its port's turn not come (sm_entry_pending) or its game's
// entry statuses (GameModule.entering).
bool sm_entering(const World *w, const Entity *e);

// The countdown is running: the fighters don't take input yet.
static inline bool sm_counting_down(const World *w) { return w->game_status == SM_GS_COUNTDOWN && w->tick < w->go_tick; }

// The staggered entrances (GameModule.entry_delay): fighter body `e`'s port has not begun its entrance yet, so the
// fighter is not in the picture (the presentation draws none of it: in the games it does not exist yet). The state of
// tick entry_tick is still before it: the step from that tick runs the entrance (entry_step), so until then the body
// stands in its spawn pose (drawn, it flashed on its spot for one frame before Fox's Arwing came in).
static inline bool sm_entry_pending(const World *w, const Entity *e)
{
    s32 p = e->fighter.port;
    return w->game_status == SM_GS_COUNTDOWN && p >= 0 && p < SM_MAX_PORTS && w->entry_tick[p] && w->entry_tick[p] >= w->tick;
}

// For the presentation: the call showing at tick `t` of a match with a countdown (World.go_tick != 0), or
// SM_CALL_COUNT for none. *age gets the ticks since it was made.
SmCall sm_countdown_call_at(const SmCountdown *cd, u32 t, u32 *age);
