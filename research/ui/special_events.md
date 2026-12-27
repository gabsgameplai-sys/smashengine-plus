# Special events on the stage select

One time in ten the stage select's Random tile is a special event (the ship plan's list). Picking it plays the event's screen, then starts
what the event leads to. One event exists, `tabuu`: Brawl's challenger-approaching screen (research/brawl/challenger.md) with Tabuu in it,
then, for now, an ordinary match with the players' fighters. Boro Boro and Musekinin were cut by the player 2026-12-17 (Boro Boro was built: its theme, stage effects and notes are recoverable from git at commit
c1965d179, the one before its removal; Musekinin was only a plan entry). Tabuu is the only event.

## The draw

- Drawn when the stage select opens, from the session's seed and the match count (`party_hash`), so every peer draws the same and leaving and
  opening the stage select again doesn't draw again.
- Only in an ordinary theme: not a night-only one, nor one with a set stage, nor a session to the beat or with the video mask.
- Only an event that every machine in the room can show. Without Brawl's files the row can't be drawn, forced or not, and the tile stays Random.

## Adding an event

1. `engine/frontend/sevent.h`: its `SEVENT_*` number. `sevent.c`: its row in `kSpecialEvents` (id, label, the games it requires, its check of the files).
2. `sevent_launch`: what it starts.
3. Its tile picture (`ART_EVENT`, import/ui_art.c) and its screen (app/challenger.c is Tabuu's). An event with a screen of another length needs its own clock in `sevent_clock`.

## What is synced

- `PartyState`: `event`, `event_skip` and `event_out[2]`, in four bytes that were padding (the size is unchanged). `SESSION_EVENT` is a new phase, the last.
- The content summary (version 4) and the content table (version 20) each end in a u32 of the events a machine, then the room, can show.
- The screen opens behind an all-ready barrier like a match's. A machine that can't show it after all (a file or a sound that doesn't load) sends its ready
  frame with `cy` 1 (`pad_sys_ready_cant`), and everyone goes straight to the match. The machine's log says why.

## Dev options (local sessions)

- `--event tabuu`: every stage select has the event.
- `--quick --game brawl --event-screen tabuu`: straight to the screen, then its match.

Test: `frontend_sevent` (engine/frontend/tests/sevent.c).

## The fight

Not built. `sevent_launch` (sevent.c) is the one place it plugs in: today it picks Brawl's Final Destination, or a random stage where the match
can't use that one.

**Where he is.** Enemy kind 58, `emTaboo`, all in `stage/adventure/420101.pac`: child 1.0/1.116 his script archive, 1.0/1.117 the model, 14 textures,
34 animation files and his effects (the same as `effect/enemy/ef_taboo.pac`); child 1.1 the arena (model, textures, collision), with one generator that places
him at (40, 30). His code is in `module/sora_enemy.rel` (`emTaboo`, `emTabooParamAccesser`, and `wnemTabooProc`'s two bullets, each with a flight and an explosion).

**What the enemy runner does with him today** (tried by adding his name to its list, not committed):

- Loads: the archive is found, 34 subactions (13 with hitboxes), 45 statuses, 23 AI records, hit points (235 at the second difficulty), the model and its effects.
- Started in status 10 he plays a whole attack from his own scripts: GigantStart, GigantMove, GigantLoop, GigantAttack, TeleportEnd, Wait.
- Then he stands in status 5, where his AI records run every frame and choose nothing: how the game picks his next attack isn't read.
- Nothing hit either fighter in that run, and the picture is wrong: the giant form washes out to white and cyan and fills the screen.
- His death status was found, but no status for being hit, and no weapon was set up.

**What is missing**, with a rough cost in agent rounds:

| Work | Rounds |
|---|---|
| A Dolphin recording of the fight (the probe can start an adventure step; this one is untried) and a lift of `emTaboo` | 1 |
| The attack chooser, the teleports and his start, so that he fights by himself | 1 to 2 |
| Hitboxes and hurtboxes that land, being hit without flinching, the Down state, defeat | 1 |
| His weapons: the two bullets, the chain, the boomerang blade, Off Waves | 1 to 2 |
| Looks and sounds: which parts show (VIS0), materials, the collar and wing animations, effects | 1 to 2 |
| The arena, the rules (players against him, his hit points shown, winning and losing), the choice of him in the match's synced description, rematches | 1 |

About 6 to 9 rounds for a faithful fight. A first playable version, with part of his attacks on Final Destination, is about 3 of them.
