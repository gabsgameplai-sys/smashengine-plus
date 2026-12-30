// bot.h — a scripted player for tests and unattended runs (smpeer, the app's --bot).
//
// It plays one stream the way a person would: joins the character select, picks its game on the
// game picker (the merged layout; the slices layout's cell is the game's), locks a fighter, (stream 0)
// presses START, picks the round's stage when the session draws it as the picker and chooses in the popups it is given (bot.popup_pick); in a
// match it runs a fixed movement pattern, then pauses and quits back to the select screen; it can also set CPU players
// on the select screen (Bot.cpus), whose input the session computes itself (cpu.h: they are not this bot). Its
// input is a function of the session it reads (this machine's view, possibly predicted) and its
// own frame count. That is fine under rollback: what it sends is what counts, like a person
// reacting to a predicted frame.
#pragma once
#include "fsession.h"

#define BOT_MAX_ROUNDS 8

typedef struct Bot {
    s32 stream;
    const char *fighter;           // canonical id to lock ("mario")
    s32 game;                      // ManifestGame to pick it from (-1: the content's default game)
    s32 rounds;                    // matches to play (stream 0 starts them); 0 = forever
    s32 stages[BOT_MAX_ROUNDS];    // per round, the n-th stage of the match game's strip (-1 default)
    s32 nstages;
    s32 stage_game;                // ManifestGame whose strip `stages` index (-1: the match game's); a mixed
                                   // match's strip lists every game's mixed-match stages, so it names the stage's
    u64 match_ticks;               // play this long, then pause and quit (stream 0); 0 = until decided
    bool specials;                 // Melee, SSB64, Brawl, Ultimate: work special moves into the pattern (lasers, needles, reflectors)
    bool own_stage;                // (kept for the tools' flag: the stage select's picker always picks its own `stages`)
    s32 popup_pick;                // a popup it chooses in (research/ui/party_flow.md): the option to lock (index,
                                   // wrapped), -1 none (the timer's default decides); default 0
    bool popup_preview;            // press X (the chooser's local preview) once before choosing
    bool wait_room;                // stream 0: START only once every stream in the room (FsState.room.present) has
                                   // locked a fighter (a player seated at this character select, FRONTEND §3.11)
    bool fight;                    // close in on the nearest other player and attack (jabs, smashes, a grab) instead
                                   // of the fixed pattern (hits every few seconds: the cross-game e2e); with
                                   // `specials`, a neutral special from a distance now and then (projectiles, M7c)
    u64 hover_until;               // don't lock before this bot frame: rest the cursor on the fighter (screenshots)
    u64 stage_rest;                // the stage select: rest the cursor on the stage this many frames before picking (a
                                   // player looking)
    u64 stage_on;                  // (the frame the cursor reached it, 0 not on it)
    s32 costume;                   // the costume to lock in (X until it shows), -1 any
    u8 cpus;                       // ports (a bit each) it makes CPU players on the select screen (FRONTEND §3.13 "CPU
                                   // players"): A on the port's CPU tag, then the token on cpu_fighter; once each a session
    u8 cpus_added;                 // (those done: a CPU there, or a human holds the port)
    const char *cpu_fighter;       // the CPUs' fighter (canonical id, the bot's game; NULL: the bot's own)
    const char *const *seq_fighter; // nseq > 0: match n (the session's match_count) locks seq_fighter[n % nseq] from game
    const s32 *seq_game;           // seq_game[n % nseq] instead of fighter / game (a playtest's order of matches replayed in one
    s32 nseq;                      // process: tools/dev/backtoback.py --seq)
    s32 items_seen;                // most articles (projectiles) alive at once in any match view it read
    u64 frame;
    u64 start_sent;                // frame the pause START went out (0 = not yet)
    u64 menu_next;                 // the next frame a select-screen press may go out
} Bot;

void bot_init(Bot *b, s32 stream);
PadFrame bot_pad(Bot *b, const FSession *fs);
// Every round played and back on the character select.
bool bot_done(const Bot *b, const FSession *fs);
// The content stage index of the n-th stage of `game`'s strip, -1 if there is none.
s32 bot_stage_index(const SessionContent *c, s32 game, s32 n);
