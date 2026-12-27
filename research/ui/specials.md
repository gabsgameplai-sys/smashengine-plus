# The specials table: what each fighter's special moves are like

*2026-12-20. Tools: `tools/specials/smspecials.c` (the measuring), `tools/specials.py` (the classifying), `data/specials_corrections.toml`
(hand corrections and the strength thresholds). Reader: `engine/frontend/specials.[ch]`. Test: `frontend_specials`.*

The presentation's directors pick shots and timing by what a move is like: the MLG final blow (`app/mlgdirector.*`,
[mlg_theme.md](mlg_theme.md)), the rhythm fight's conductor ([rhythm_fight.md](rhythm_fight.md)), the pause and hit cameras. A
multi-hit loop that ends in a launcher wants a held close-up and a cut on the last hit; a charged punch wants the build-up; a
projectile wants the camera on the victim, not the thrower. This table says which is which, for every special of every fighter in
the five games, measured in our own sim.

## 1. Build it

```sh
tools/specials.py run all          # measure every fighter of every game (a few seconds per game, Ultimate ~40 s on 6 processes)
tools/specials.py run melee --fighters mario,samus
tools/specials.py build all        # classify again from the measured runs (after editing data/specials_corrections.toml)
tools/specials.py show ultimate samus
tools/specials.py check all        # the disagreements with the wiki tables
tools/specials.py summary all      # coverage and the classes' spread
```

`smspecials` must be built (`cmake --build build-fe --target smspecials`). It needs each game's data like the app (the usual
`$SSB64_ROM`, `$MELEE_ISO`, `$BRAWL_ISO`, `$SM4SH_WUA`, `$ULT_ARC`); a game without it is skipped. Nothing opens a window or makes a
sound. The table is derived from the game data, so it lives in the import cache, never in the repo:

- `$SM_CACHE_DIR/specials/raw/<game>/<fighter>.jsonl`: smspecials' runs, one JSON line per special and situation;
- `$SM_CACHE_DIR/specials/<game>.json`: the table the reader loads.

Rebuild it after a sim change to a fighter's specials (the numbers are the sim's).

## 2. How it is measured

`smspecials` plays a match of the fighter (port 0) against a dummy (port 1: the game's Mario, standing still at 0%) on the game's
flat stage, the entrances played out and snapshotted once. Every run loads the snapshot, places the two fighters (the playtests'
place, `sim_place_fighter`) and plays a tick-locked script on port 0. Per special (neutral, side, up, down) and situation (on the
ground; in the air, both fighters placed 25 units up):

| run | input | finds |
|---|---|---|
| base | B and the stick tapped (2 ticks), at three spacings: 14, 7 and 50 canonical units | hits, damage, knockback, timing: the spacing that dealt the most is the table's; the move's hitbox data is all three's |
| hold H | B held 20, 45, 90, 150, 240 ticks, then let go (ground) | a charge held to power up (the damage grows with the hold), or a move that lasts while held |
| press P | tapped, tapped again 12, 30, 60, 100, 160 ticks later (ground) | a charge that runs by itself until a second press (a charge shot, a giant punch) |
| store | tapped, shield at 70, tapped at 110 and 135 (ground) | a charge kept for later (the shot at 135 beats a 30-frame charge's) |
| counter | the dummy jabs into the move (a move with no hitbox, reflector or projectile) | a counter: the fighter isn't hurt and the dummy is |

Each tick it reads (never writes) the World: every active hitbox of the fighter, its partner and everything credited to it (damage,
growth, base and set knockback, angle, element, rehit rate), the hits on the dummy (the percent dealt, the knockback and launch angle
each produced), grabs (a GRAB contact, or the dummy held or thrown), the reflector and a counter's shield, a change of body
(transform), invincibility, and the fighter's status as its game names it. The charge's full time is bisected to two frames between
the sweep's holds.

`tools/specials.py` classifies the runs (§3), applies `data/specials_corrections.toml`, and cross-checks against the wiki tables
(`tools/moveset.py`, research/movesets/): a disagreement is flagged in the entry (`wiki_disagrees`), never used. The wiki's move name
is copied for reading (`wiki_name`; not for Smash 4, whose parsed tables carry the custom moves' names).

## 3. The fields

Per fighter (`fighters.<kind>`: the game's kind name; `kind_id`, the game's own fighter id, CharData.kind), a list of entries, one per
special on the ground and one in the air where the air version differs (`air`: `same`, `differs`, `none`):

- **source**: `run` (it hit the dummy), `data` (its hitboxes were seen but never met the dummy: the numbers are its data's), `none`
  (no hitbox at all). `absent`: the fighter has no such special in that situation (`same_as: "n"`: SSB64's side special, which is the
  neutral one).
- **hits**: `count` (hits on the dummy in the run), `gap` (frames between them, the median), `rehit` (a loop's rate from its hitbox
  data), `launcher` (a multi-hit whose last hit launches: it scales with percent where the others are set knockback, or it scores 30%
  over the rest), `from_projectile`.
- **strength**: `total` (percent all hits dealt, the game's multipliers included: Ultimate's 1v1 ×1.2, the freshness bonus), the
  strongest hit's `hit_dmg`, `kb_base`, `kb_growth`, `kb_set`, `angle` (the game's degrees; 361 the Sakurai angle), `kb_at_0` (the
  knockback it produced on the dummy at 0%), `score` and `class`. A charge's strength is its full charge's.
- **score**: the knockback the strongest hit gives a weight-100 victim at 100%, Melee's formula
  (`((p/10 + p·d/20)·1.4 + 18)·kbg/100 + bkb`, p = 100 + d; set knockback with its own) — the base of every game's, so it compares
  across games. "Strongest" prefers a hit that scales with percent over a set-knockback link.
- **class**: WEAK / MEDIUM / STRONG / KILL by `score`, per game (`data/specials_corrections.toml` `[thresholds.<game>]`), set at about
  each game's quartiles of its specials' scores on 2026-12-20:

  | game | WEAK below | MEDIUM below | STRONG below | KILL from |
  |---|---|---|---|---|
  | SSB64 | 75 | 120 | 200 | 200 |
  | Melee | 85 | 125 | 180 | 180 |
  | Brawl | 80 | 120 | 165 | 165 |
  | Smash 4 | 90 | 135 | 170 | 170 |
  | Ultimate | 95 | 140 | 175 | 175 |

- **charge**: `kind` one of `none`; `hold` (held to charge: `max_frames` to full, `dmg_min` / `dmg_max` at the shortest and longest
  hold, `loop_status`, the status that loops while held); `press_again` (charges by itself until pressed again: the same, and
  `storable`; `no_damage` for one that only pushes, FLUDD); `hold_sustain` (lasts while held, no stronger); or the mechanic in its place:
  `counter`, `reflector` (`held` when it also lasts while held), `command_grab`, `stance` (a transformation, a menu, Monado Arts).
- **kind**: `melee`, `projectile`, `recovery`, `counter`, `reflector` (absorbers too), `grab`, `transform`, `other`; `tags` lists every
  kind the move shows. The strongest hit's source decides between projectile and melee; every up special is a recovery.
- **element** (the hitbox attribute as the game names it: `fire`, `electric` / Ultimate `elec`, `slash` / `cutup`, `ice`, `darkness` /
  `purple`, `aura`, `magic`, `water`, `normal` ...), `elements` (all the move's), `nature`: `energy` (fire, electricity, ice, darkness,
  aura, magic, water, poison ...) or `physical` (a body, a blade, a coin).
- **timing**: `first` active frame (1 = the press), `active` frames with a hitbox out, `span`, `length` (frames until the fighter can
  act again: a camera cut's length; past the landing lag, not to the game's earliest interrupt), `helpless`, `end` (the class it ends in).
- **status**: the game's status ids and names the move plays (the generic ones left out): the hit camera maps a status back to its
  special by these.

## 4. Using it in a director

```c
#include "specials.h"

const Entity *atk = ...;                       // the fighter that landed the blow
const CharData *c = entity_char(w, atk);
SpecialInfo sp;
if (specials_by_status(atk->game, c->kind, atk->sm.id, &sp)) {
    if (sp.charge == SPC_HOLD || sp.charge == SPC_PRESS_AGAIN) { /* replay the build-up: sp.charge_frames before the hit */ }
    if (sp.hits > 2 && sp.launcher)            { /* hold the close-up, cut on the last hit (sp.hit_gap frames apart) */ }
    if (sp.kind == SPK_PROJECTILE)             { /* follow the victim, not the thrower */ }
    if (sp.strength == SPS_KILL)               { /* the big freeze */ }
    if (sp.energy)                             { /* grade by element: sp.element */ }
}
specials_find(game, kind, 'u', /*air*/ true, &sp);   // a special by its direction: the air version where listed, else the ground's
```

- `specials_find` answers the air version where the table lists one, else the ground's (marked `air`); `absent` for a special the
  fighter hasn't. False everywhere for a game without a table: the director falls back to its own defaults.
- **Presentation only.** Two peers may have built their tables from different data, or not at all: nothing synced may depend on the
  table (the camera, the grade, the cut timing of the local picture are fine; a sim decision, a synced timeline or the rhythm
  conductor's choice of a move are not, unless the value is first copied into synced state by one peer, e.g. a match parameter).
- The reader loads `<cache>/specials/<game>.json` on its game's first query and keeps it (`specials_reset` forgets them).

## 5. What can't be measured

- **No Final Smash.** The engine's matches have no Smash Ball or Final Smash entry point; the table has none.
- **Counters the probe didn't trigger**, **command grabs that didn't catch the dummy**, **stances and pockets** have no hitbox the runs
  can meet: their kind and mechanic come from `data/specials_corrections.toml` (Smash 4's and Ultimate's counters, Flame Choke, Egg
  Lay, Monado Arts, Limit Charge, the Pocket ...), their strength stays empty.
- **Moves that need more than a tap**: a follow-up (Dancing Blade's later swings, Monkey Flip's kick), a mashed loop, a steered
  projectile (PK Thunder into Ness) and a loadout other than the default are measured as tapped; a follow-up that the press sweep took
  for a charge is corrected in the toml.
- **Objects the engine keeps for a body's hitbox** (Melee's Fox Illusion is an article moving with Fox): a rush is taken for melee when
  the fighter itself crosses 30 units, else such a move may read as a projectile.
- **One dummy, at 0%**: hit counts are against a standing Mario; a loop that launches the dummy early counts fewer hits than the wiki's
  maximum (flagged as a disagreement).
- **A projectile spawned on the dummy** hits and ends inside one step: its hitbox is read from the far spacing's run instead.
- Specials the engine doesn't run yet (fighters marked `approximate` or without specials in data/fighters.toml) are measured as they
  run now: `source: none` where nothing happens.

## 6. Coverage (2026-12-20)

Every playable pick of data/fighters.toml (forms as their own; partners with their leader). Ground specials by source (run = hit the
dummy, data = hitboxes only, none = no hitbox), the air versions listed where they differ, the entries a correction touched (ground and
air) and the ground entries the wiki cross-check flags:

| game | fighters | run | data | none | absent | air versions | corrected | wiki flags |
|---|---|---|---|---|---|---|---|---|
| SSB64 | 12 | 25 | 6 | 5 | 12 (side = neutral) | 9 | 0 | 6 |
| Melee | 26 | 80 | 10 | 14 | 0 | 44 | 4 | 13 |
| Brawl | 39 | 108 | 22 | 26 | 0 | 71 | 2 | 31 |
| Smash 4 | 58 | 164 | 14 | 53 | 1 | 76 | 14 | 52 |
| Ultimate | 89 | 249 | 42 | 64 | 1 | 141 | 28 | 60 |

## 2026-12-23: the reader removed

The engine's reader of the table (engine/frontend/specials.c / .h and its test `frontend_specials`) was removed with the
unused-code audit (the unused-code audit §2): no director had started reading it, so only its own test linked it.
tools/specials.py and smspecials still build the table in the import cache; a director that wants it brings the reader
back from git.
