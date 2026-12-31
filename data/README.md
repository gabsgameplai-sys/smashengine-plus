# data/

Shipped data the engine reads at run time (game assets may also be committed here). Most files document their own format in a header
comment; this page covers the ones you are meant to override from your **content folder** (the UI themes' folder:
the `themes_dir` setting, else `$SM_THEMES_DIR`, else `<import cache>/themes`), where `songs.toml` lives too.

## ui_sounds.toml: the menus' sounds

Which sound each menu action plays (FRONTEND.md §3.19). `data/ui_sounds.toml` is the default (Brawl's own menu
sounds). Put a `ui_sounds.toml` in your content folder to change any of them: each action you name there replaces
the default's, the others stay. The app logs the map it uses at start (`uisound:` lines).

```toml
version = 1
volume = 1.0          # optional: every menu sound (0..2), on top of the effects volume
players = "all"       # optional: whose actions this machine hears, "all" (every player's, as on one console)
                      # or "local" (this machine's players only; the screen's own sounds always play)

[sounds]
css_hover = "melee:sfx_174"                                        # a game's sound
css_select = ["brawl:snd_se_system_Plate_Off", "name"]            # layers: the coin and the fighter's name
css_ready = "ultimate:se_system_r2f"
stage_move = { sound = "brawl:snd_se_system_cursor", volume = 0.8 }
confirm = "sounds/ready.ogg"                                       # your own file (WAV, OGG or MP3)
stage_select = "sm4sh:snd_se_system_fixed"
back = "none"                                                      # silence
```

### Actions

| key | plays when |
|---|---|
| `css_hover` | the cursor moves onto another fighter on the character select |
| `css_select` | a fighter is locked in |
| `css_costume` | the costume changes (X); not set: `cursor`'s sound |
| `css_ready` | every joined player is locked in (the "ready to fight" banner) |
| `confirm` | START on the ready character select (to the stage select); a popup's choice |
| `stage_move` | the stage select's cursor moves onto another stage, or another page |
| `stage_select` | a stage is picked (and the match is on its way) |
| `stage_pick` | a stage is picked that opens the music choice (its pick then plays `confirm`); not set: `stage_select`'s |
| `forward` | a player joins; a popup opens; the results go on |
| `back` | a player leaves or unlocks; backing out of the stage select or a popup |
| `cursor` | other cursor moves: a popup's options, the stock count; not set: `stage_move`'s sound |
| `pause` | the match is paused; not set (the default): the paused match's own game's pause sound |
| `unpause` | the match goes on after a pause; not set: the paused game's own (silent: none of them plays one we know of) |

The high-level menu (the shell) has no menu sounds; only the game's screens do.

### Sounds

- **A game's sound**: `"<game>:<name>"`, game one of `ssb64`, `melee`, `brawl`, `sm4sh`, `ultimate`. The
  names are the extraction's: run `sysaudio` (build/sysaudio; `--ui-only` for just these), then
  `python3 tools/ui_sounds.py page` and open `<import cache>/ui_sounds/index.html` to listen to every game's
  candidates per action; the line under each clip is what to paste. Any clip `sysaudio` extracted works too
  (`"brawl:snd_se_system_Page_Change"`, `"melee:main/sample_0119"`). The app also extracts a game's catalogued menu
  sounds the first time a map names one the cache lacks (the game must be in your library).
- **Your own file**: a path to a `.wav`, `.ogg` or `.mp3`, relative to the folder of the `ui_sounds.toml` naming
  it (or absolute). It plays at its own level; use `volume` to balance it.
- **`"none"`**: that action is silent (no fallback).
- **`"name"`**: the narrator calling the player's fighter, in its own game's voice (from the `sysaudio` extraction's
  `names/`). Useful as a layer with `css_select`.
- **Layers**: a list plays several at once, up to 4: `confirm = ["brawl:snd_se_system_fixed", { sound =
  "brawl:snd_se_audience_suddendeath", volume = 0.7, delay = 0.1 }]`. Each entry is a sound or a table with `sound`,
  `volume` and `delay` (seconds, 0 to 5).
- `volume` per sound (a table: `{ sound = "...", volume = 0.5 }`) and for the whole map multiply; 1 plays the sound
  as the game does. The effects volume and sound on/off in the settings apply on top.

A file that doesn't parse is ignored whole (the log says which line); an unknown action or key is ignored with a
warning.

## packs/: param packs (tuned values)

A param pack is a named set of tuned values for the engine's parameters (`data/packs/pm_lite.toml` is a Brawl example). Put
`.toml` files in `packs/` of your **content folder** (next to `songs.toml`), or in `data/packs/` for packs shipped with the
engine. `--pack ID|NAME|HASH` plays a local match with one, or hosts a room with one (the other players are sent it before the
room plays). A pack is identified by the hash of its values and its controller rules,
so two files with the same values and rules are the same pack; a name or description never matters to the match.

```toml
version = 1
name = "Brawl tuned"              # shown in the pack list
description = "..."               # optional
game = "brawl"                    # optional: the game it is for (the list's filter; it does not restrict)

[values]
"xg.hit.kb_mul@0302" = 1.5        # an engine parameter by its registry name; "@" and the owner: a hex pair, or "common"
"ssb64.hitlag.add" = 12.0         # no owner: every owner
"melee.attr.walk_max_vel@fox" = 2.1   # a game's own parameter, its owner as the game names it

[controls]                        # optional: the controller options the pack takes over
buffer = true                     # each player plays their "in a pack" buffer (Brawl's BUFFER IN A PACK, default off)
```

`[controls]` names options by their controls-profile names (`engine/core/sm_inopts.h`), each `true` (the pack takes it
over) or `false`. Taking an option over means every player plays their own "in a pack" value for it instead of their usual
one: for `buffer`, a Brawl player's BUFFER IN A PACK (the Brawl tab of the controls screen; off by default, the game's own,
or a number of frames) replaces their BUFFER FRAMES. A room's input rule over the option still wins. Only the buffer can be
taken over; any other name is skipped like an unknown value entry. The section is part of the pack's hash.
`data/packs/pm_lite.toml` takes the buffer over, so it plays without an input buffer unless a player or the room says
otherwise (research/ui/controls_plan.md §4.3.1).

An entry whose name this build does not know is skipped (a pack for another build or a fork); a value outside its range is
clamped; NaN, a repeated entry and a malformed line fail the load. The lab mode panel's edits are read over the pack. The
names are the registry's (`engine/core/sm_params.def`) and the games' (`melee.attr.<field>` is a field of a fighter's
attribute block, the owner the fighter's name).
