# UI themes

A theme is a folder holding a `theme.toml` and the sound and image files it names. Themes are
presentation only: they never change a match (research/ui/party_flow.md, FRONTEND §3.12), with one
exception noted below (`wide`).

## Where they go

- **Your themes:** the user content folder, `<cache>/themes` by default (the import cache's root, or the
  one `--cache-dir` names; `%LOCALAPPDATA%\smashengine\cache\themes` on Windows). The setting `themes_dir`,
  `$SM_THEMES_DIR` or `--themes-dir DIR` points elsewhere. One subfolder per theme. Your files are only read.
- **The shipped list**, in this order with a header per group:
  - **Default** (day and night): **Default** (`default/`, the flame tunnel; first, and the theme a room
    falls back to when it loses its theme's game), the per-game themes **SSB64**, **Melee**, **Brawl**,
    **Smash 4**, **Ultimate**, and the three **Trophy rain** themes.
  - **Your themes**: anything in the user content folder without a `group`.
  - **Weird** (night only): **Downward Spiral DMCA**, **WEEB TRASH**, **MLG 420 BLAZE IT**.
  - **Special modes** (night only): **Half n Half**, **Subspace Army** (offered only with Brawl), **Rhythm Game**.
- **Modes:** a theme's top-level `game_mode` selects a special flow: `rhythm` swaps the stage select for
  the song select (FRONTEND.md "The Rhythm Game mode"); `half_n_half` makes each player pick two
  fighters and the room two stages (research/crossgame.md §18.10); `subspace` is the Subspace Emissary
  PvE mode. A user theme may set it too.
- **Unlisted:** a theme with `unlisted = true` is in no list, but `--theme NAME` still starts a room
  on it (Launch Day, Flag, Profile, one theme per built-in background, Train, Brawl Night variants).
  `rot/` isn't a theme: it holds the menu's banner parameters and the UI fonts.
- **Placeholders:** `placeholder = true` lists a planned theme as SOON, never shuffled to.
- **Making themes:** the theme editor (`python3 tools/music/musictool.py`, then `/themes.html`;
  tools/music/README.md) edits everything below from a page, converts uploads with ffmpeg, and checks
  every write with the engine's parser. `tools/themes/make_samples.py` writes the Default and
  per-game themes; `--fixtures DIR` generates the test themes (CMake's `test_themes` step).

## The default themes

One per game, for day and night, on the standard hex grid and stage select. Each sets the game's own
menu backdrop as the background and its own menu music (`menu_track`), both read from your own game
files when the app runs. A match plays its stage's own music. Each needs its game in the room
(`requires`).

| Theme | Folder | Background | Menu music |
|---|---|---|---|
| SSB64 | `ssb64/` | `roster_spin:ssb64`: the twelve fighters turning over the stone wallpaper | `ssb64:BattleSelect` |
| Melee | `melee/` | `melee_menu`: the main menu's backdrop | `melee:menu01` |
| Brawl | `brawl/` | `brawl_css`: the select's ring of panels | `brawl:X02` |
| Smash 4 | `sm4sh/` | `sm4sh_sky` with `cell_window = "sm4sh_flame"` | `sm4sh:CRS01_Menu` |
| Ultimate | `ultimate/` | `ultimate_css@ultimate_open` with `cell_window = "ultimate_flame"` | `ultimate:crs2_01_menu` |

The Brawl, Smash 4 and Ultimate themes' `look.toml` turn on the look's `[tile] backing` (opacity),
`backing_size` (pixels past the cell's outline) and `backing_color`: a solid hexagon behind every
fighter's cell so neighbours join into one border and the cells read as tiles on a busy backdrop.

Without its game's files a backdrop can't be made, and the select screens show a preset in the game's
colours instead. **Trophy rain** (`trophy_rain_<game>/`, Melee, Brawl, Smash 4): that game's
trophies falling slowly behind the home and select screens, with the game's menu track; offered only in a
room that has the game.

`background = "<id>@<preset>"` takes any `data/css/bg` preset after the `@`: it gives the select
screens' palette and, for `brawl_css`, the backdrop's colour look (`bd_on`, `bd_base`, `bd_ink`,
`bd_gain`; backdrop.h `BackdropLook`). `default@<preset>` draws the flame from that preset. The synced
background id stays the part before the `@`, so a machine without the preset falls back. A preset may
split the tint in two: `split_amt`, `split_left` / `split_right` (colours), `split_soft` (seam half-width
in screen widths, default 0.08).

## theme.toml

```toml
name = "MLG"                         # the display name
background = "rainbow"               # default, rainbow, night, sunset, grid, flag, mlg (game-free); a game's backdrop from
                                     # your files (pair with requires): ssb64_css / melee_menu / brawl_css / brawl_subspace /
                                     # sm4sh_flame / sm4sh_css / ultimate_flame / ultimate_smash / roster_spin:ssb64 /
                                     # trophy_rain:melee|brawl|sm4sh; or an image "bg.png", or a video "bg.mp4" (looped,
                                     # muted; the select screen's grid waves to its brightness)
cell_window = "ultimate_flame"       # optional: a game backdrop shown through the character select's hexagons as windows
                                     # over `background` (SDL_GPU; local presentation)
css_disco = true                     # optional: one random tile on the roster at a time gets a flat fill whose hue cycles,
                                     # 5 s a turn. Local presentation. SM_CSS_DISCO=1 forces it, SM_CSS_DISCO_TIME=<s> sets its clock
menu_music = "menu.mp3"              # the menus' music; a video plays its sound; "game:<game>:<track>" plays a game's own
                                     # track from your files (pair with requires); "shell" keeps the shell's song
                                     # (data/menu_music.txt) playing through the selects (the Default theme)
menu_alt = "menu2.mp3"               # another menu song, drawn instead once per visit to the select screen ...
menu_alt_chance = 0.2                # ... this often (0..1)
menu_track = "melee:menu01"          # a game's own track on the selects: "<game>:<track id>" as data/picks.toml names it.
                                     # menu_music wins when both are given
character_select = "ultimate_launch" # default (hex lattice), ultimate_launch (tall art rectangles; one game's room), train
                                     # (full-body renders in overlapping rows) or profile (FRONTEND §3.13 "The profile layout")
train_scale = "relative"             # the train layout's figures: fit (default) or relative (true sizes against each other)
games = ["ultimate"]                 # the games a room on this theme loads (the host's pick rules); default every game
requires = ["brawl"]                 # the games a room must have for this theme to be offered. A room that loses one moves
                                     # off it to Default
random_art = "rand.mp4"              # the Random button's picture: an image or a looped muted video
wide = 1.4                           # the wide rule (see WEEB TRASH)
group = "weird"                      # "default", "weird" or "special"; without one: under YOUR THEMES
order = 2                            # its place in the group (0..999, default 500), then by name
placeholder = true                   # planned, not made yet
description = "..."                  # a line shown under the theme list when its row is focused

[[featured]]                         # up to 8 stages shown first on the classic stage select
stage = "melee:battlefield"          # <game>:<stage name lower case without spaces or dots, or its number>

[fallbacks]                          # what plays instead of a video that can't (no video build, a peer's file not arrived)
"wow.mp4" = ["wow.png", "wow.ogg"]   # one image and/or one sound; either may be left out

[sounds]                             # sound replacement (audio files only)
hit = "airhorn.wav"                  # every hit sound; also voice, step, sfx and all,
"melee:12034" = "ding.wav"           # or one game's sound by its id

[[costume]]                          # recolour the fighters (Ultimate's, for now); up to 8 rules, the last matching one wins
targets = ["skin", "body"]           # data/skins/labels.toml labels: a group ("skin", "clothing", "hair"), "group.*" or "group.part"
color = "#2f6bff"
mode = "force"                       # natural (as far as the official costumes go), bold (to their extremes), force (the colour)
keep_shading = true                  # default true: keep each pixel's lightness
exclude = ["mark.*"]                 # eyes and logos (eye.*, mark.*) change only under force

[[props]]                            # on every fighter in a match: kind = "suit" (set = a data/suits/sets.toml set), "shirt",
kind = "sunglasses"                  # "partner" (data/suits/README.md), "sunglasses" or "glasses"; style = "shades" or "round"
```

The glasses are drawn at the fighter's eyeline anchor (`data/anchors/README.md`): `shades` are black
wraparound sunglasses, `round` thin round rims with faintly tinted lenses (the default of `kind = "glasses"`).

Unknown keys are errors: the log says which line. Paths are relative to the theme's folder, with no
`..`; a definition names at most 64 files.

Also read by the loader (see theme.h): `victory_screen`, `victory_song`, `victory_bpm`, `victory_beat`,
`victory_pass` (the WEEB TRASH dance, below), `ko_cinematic`, `narrator` and `sound_pack` (MLG, below),
`night_only`, `stage`, `stage_alt`, `music`, `[stage_mod]` (Weird themes).

## Songs: titles, artists, album art

The stage-track popup shows each song's title with its artist under it, and the highlighted song's
album art (FRONTEND §3.12 "Song metadata"). `tools/music/` edits all of this from a page.

A match's music is the same under every theme (FRONTEND §3.12): by day the stage's game music; at
night half the time that, half the time one song of the night playlist (below). A theme doesn't change
it. The one exception is a weird theme's set stage, which plays the theme's own `music`.

A theme gives its own files metadata with `[[song]]` blocks (up to 32):

```toml
[[song]]
file = "menu.ogg"                    # one of the theme's files, or "song:<id>" (then these fields win)
title = "Menu Loop"
artist = "Name - Source"             # UTF-8; the UI shows it upper case, accents folded
art = "art/menu.png"                 # PNG or JPEG, shown as a centred square
start = 83.5                         # optional: seconds into the song where it starts (looping returns to the beginning)
```

A **song library** shared by every theme lives next to the theme folders, in `songs.toml`:

```toml
version = 1

[song.gourmet_race]                  # used as "song:gourmet_race" in any theme.toml
file = "songs/gourmet_race.ogg"      # relative to the content folder
title = "Gourmet Race"
artist = "Name - Source"
art = "songs/gourmet_race.png"
start = 42                           # optional (a theme's [[song]] start wins)
url = "https://example.org/gourmet-race"   # optional: the music display's card opens it on a click
credit = "Arranged by X"             # optional: a free credit line on that card

[track."melee:hyaku"]                # a picked game track (data/picks.toml): your title, artist and art
title = "Multi-Man Melee"
artist = "Super Smash Bros. Melee"
```

The **night playlist**, `playlist.toml` beside `songs.toml` (the music tool's `/pool.html` edits it):

```toml
version = 1
night = ["gourmet_race"]             # library song ids, in order, at most 32
```

Without an override, a game track shows the stage and music inventory's title and the game's name. In
a room every player sees the same text: a theme's library songs and the night playlist are part of its
identity, so a player whose `songs.toml` entry or playlist differs doesn't share that theme.

- Audio: `.wav`, `.ogg` (Vorbis) or `.mp3`. Each file's loudness is measured once and played at a
  common level; the gain is cached and your file is not changed.
- Video: `.mp4`, `.m4v`, `.mov`, `.webm` or `.mkv` holding H.264, HEVC, VP8, VP9 or AV1 with AAC, MP3,
  Opus, Vorbis, FLAC or PCM sound; at most 4K, 10 minutes and 256 MB. Anything else is refused and its
  fallbacks play. Track and menu-music videos play their sound only.

## Credits

A theme can credit the people whose work it uses. Cards appear above the music display on the home
screen; clicking one opens the credit with clickable links (FRONTEND §3.21 has the whole system).
Declare them in `theme.toml`, with images relative to the theme's folder:

```toml
[[credit]]                           # up to 12
title = "Theme pack"                 # required
image = "credits/pack.png"           # thumbnail and the modal's picture
artist = "Name"                      # optional: artist, author, licence, notes, lines (up to 5)
author = "Name"
url = "https://example.org/pack"     # or urls = [...] (up to 3, http or https)
licence = "CC BY 4.0"
notes = "Recoloured."
lines = ["Free-form line."]
for = "shirt_03.png"                 # optional: shown only while that image is on screen; without it the card shows
                                     # while the theme is current
```

**For LLM agents and porters:** when you port or add a mod (a fighter, stage, skin, music, a theme's
art), declare credit cards for its authors with this system, in the same change. For a theme put
`[[credit]]` blocks in its `theme.toml`; for a mod pack put them in its manifest (`credit_decl_parse`,
`credits.h`); code that shows an author's picture pushes a card with `credit_push(owner, id, &card)`.
Fill what you know (the author or artist, the source URL, the licence, a line on what was changed) and
leave the rest out rather than guessing. People may also put their own information there: a card is
theirs to write, and it is shown as they wrote it.

## Weird themes

A weird theme is offered at night only and has no stage select: every match goes straight to a set
stage with set music, the stage's look changed to fit (FRONTEND §3.12).

```toml
night_only = true                    # offered only while the room is at night
stage = "melee:last"                 # the set stage: the character select goes straight to LOADING ("melee:last",
                                     # "brawl:final", "sm4sh:endf", "ultimate:end")
stage_alt = ["ultimate:end", "ssb64:metal"]   # a match that can't be played on it takes the first of these it can (up to 7);
                                     # with none, the stage select as usual
music = ["song:my_song"]             # one of these (up to 8) drawn each match; "menu" carries the select's song into the
                                     # match; with none available, the stage's own music

[stage_mod]                          # what the theme does to the stage's look (each machine draws it)
tint = "#2a1838"                     # a colour laid over the match scene ...
tint_amount = 0.22                   # ... and how much of it (0..1, default 0)
light = 0.72                         # the scene's brightness (0..1.5, default 1)
vignette = 0.6                       # the edges darkened (0..1, default 0)
hide = ["stage"]                     # "stage": the stage and its background are left out
silhouette = true                    # the stage as a flat near-black silhouette with a bright rim on its upper edges over the
                                     # theme's `background` (implies hide = ["stage"])
glass = 0.45                         # with silhouette: how much of the background shows through (0..1, default 0)
rim = "#8dff2e"                      # the rim's colour
sfx_pitch = 0.8                      # the games' sounds on the set stage at this playback rate (0.5..2, default 1)
```

`[stage_mod]` is a grade over the whole scene (under the HUD), the same for every game's stages.
`silhouette` is drawn from the stage's collision (floors become slabs down to the ceiling under them,
drop-through platforms thin slabs, a rim on each floor's top), one path for all five games. Fighters,
items, effects and the HUD draw over it; Ultimate's bloom is off while it is on. A weird theme takes
every other key, so its jokes come from the usual ones: `[[props]]`, `[[costume]]`, `[sounds]`.

`sfx_pitch` is heard, not seen: every sound the games make in a match on the set stage (voices,
hits, swings, steps, items, the stage's own sounds) plays at that rate (au_mix.h `AuVoice.rate`).
Music, narrators, menu sounds and the frontend's own clips are left alone. Local presentation.

### Downward Spiral DMCA

`downward_spiral_dmca/`: Final Destination of the fighters' game (Meta Crystal for SSB64), everyone
in a black business suit with sunglasses (data/suits/). The stage is a flat silhouette with a green
rim over its own background, `dmca`: a purple and green log-polar vortex (backdrop_dmca.c, one
fragment shader). Your pictures of `media/img/` spawn outside the screen, spiral in, shrink and fade
into the hole, every picture once before any repeats, a pure function of time. The select screen has
the same background; the home screen does not.

Tunables (environment): `SM_DMCA_SPIRAL=0` (the older arms gradient), `SM_DMCA_SWIRL`, `_SCALE`,
`_FLOW`, `_WARP`, `_OCTAVES`, `_SAT`, `_CONTRAST`, `_PURPLE` / `_GREEN` (RRGGBB), and for the
pictures `SM_DMCA_PULL`, `SM_DMCA_SPAWN`, `SM_DMCA_PICSPIN`.

Its music is two songs of `media/music/`, one drawn per visit to the select screen (`menu_music` 80
percent, `menu_alt` 20 percent) and carried on into the match (`music = ["menu"]`). The repository
holds only `theme.toml`; the media goes in `data/themes/downward_spiral_dmca/media/` (gitignored).
Without it the theme loads and the log says what is missing. Fill it from a folder of your own:

```
python3 tools/themes/dmca_import.py SRC [--out DIR] [--force]    # needs Python 3 and the ffmpeg binary
```

It converts the pictures of `SRC/images/` to PNGs of at most 640 px (alpha kept, letterbox bars
trimmed) and each song to an Ogg (`dmca.ogg`, `dust_devil.ogg`); safe to rerun.
`tools/themes/check_song_position.py RENDER.wav SONG.ogg` shows where in a song an offline render
(`--audio-wav`) is playing it.

## WEEB TRASH

Every fighter wears an anime character's picture on their body in the match (the decal tee, corrected
per fighter in the prop studio, FRONTEND.md "The prop studio"), and the same character's picture
shows beside them in the character select's box. The pictures are third-party and never part of the
repo: `python3 -I tools/themes/weeb_import.py PLAN MALDIR` reads a plan (a JSON list of characters:
`series`, `era`, `year`, `in_slot_range`, `rank_in_series_era`, `mal_id`, `mal_name`) and a folder of
character pictures (`MALDIR/img/<mal_id>.jpg`; `MALDIR/matches.json` optionally names the series). It
writes `data/themes/weeb_trash/media/` (gitignored): `img/<mal_id>.jpg`, and `art.toml` (one block per
costume: game, fighter id and kind, costume index, character, series, id and picture: what the engine
and the attribution cards read). `tools/themes/weeb_cutout.py` adds `cut/img/<mal_id>.mask.png` and
`cut.toml` (data/suits/README.md "The cut-outs"). Run again whenever the plan changes (`--seed` for the
draw of spares, `--force` copies again).

- **Per costume, select-screen picks only.** Every costume of every pick on a game's select screen gets
  a character (a costume the table lacks takes the fighter's entries in turn). Fighters
  `data/fighters.toml` marks `playable = false` get none; Nana wears Popo's. The Pokemon Trainer's cell
  and Pyra/Mythra's are one pick each: one character per costume, every body of the cell wearing it.
  Games take the plan's characters by era (SSB64 pre-1999, Melee 1999-2004, Brawl 2005-2012, Smash 4
  2013-2018, Ultimate post-2018); a game short of its era's characters takes the other eras' leftovers,
  then spares, then repeats. Characters without a picture in `MALDIR` are skipped.
- **Most popular on top of the grid.** Franchises in `data/css/roster_order.txt`'s grid order (the top
  band first, then the rest, each by x + y); anime series by popularity, each series' characters by
  `rank_in_series_era`. The slots run franchise by franchise and costumes 0..n, and the characters fill
  them in that order.
- **The partner** (`[[props]] kind = "partner"`, `look = "scene"`; data/suits/README.md "The partner"):
  the costume's character cut out and floating beside its fighter on a spring, bobbing, tilting at a
  hit and spinning away at a KO. The theme's look; the shirt block is kept, commented, in `theme.toml`.
- **The shirt** (`[[props]] kind = "shirt"`; data/suits/README.md): the suit shell's shirt region only,
  white, pushed out `oversize` times the suit's offset, the costume's picture on the chest. Shown on the
  live fighters in the select's boxes and in a match.
- **The box's picture** stands on the right of the player's box with the fighter stepped left of it.
- **Wide** (`wide = 1.4`): a match rule (`World.rules.wide`, `MatchDesc.wide`, synced like the other
  rules): every fighter's skeleton stretched along the stage's x and depth z (never up), the neck and
  above carried along unstretched, so hurtboxes and hitboxes are wider with the bones
  (research/ui/weeb_wide.md). Menu poses and portraits draw the same stretch.
- **Cards.** Each picture on the select screen is an attribution card (`weebart_card`: the character,
  the series, a link to the character's page), shown while a box shows it; a click opens the link. A
  picture that isn't on disk means no art for that costume, not an error.
- **The dance** (`victory_screen = "dance"`, `app/weeb_victor.h`, FRONTEND.md "The WEEB TRASH dance"):
  the theme's own night victory screen. The winner dances the opening of their first taunt forward
  and back on a sage-green wall, a forward pass a beat of `victory_song` (a library song, looping).
  `victory_bpm` and `victory_beat` are the song's tempo and first beat (measured with the beat tracker,
  `app/rhythm_beats.h`); `victory_pass` (0.25..4 beats) fixes a pass's length. Without the song the
  screen is silent; without a tempo the dance runs at the motion's own pace.
- `[stage_mod] sfx_pitch = 0.8` lowers the games' sounds about four semitones.
- **In a shipped bundle** the pictures are one file, `media.smpack` beside `media/`
  (tools/ship/README.md); the tables stay in `media/`. A loose file in `media/` wins.

## MLG 420 BLAZE IT

`mlg/` is a weird theme built around a rainbow background with your own pictures raining, the
sunglasses on every fighter, a sound pack of clips layered over the games' sounds, and a cinematic
final blow (`ko_cinematic = "mlg"`; research/ui/mlg_theme.md). The repository holds only `theme.toml`
and `pack.toml`; the media goes in `data/themes/mlg/media/` (gitignored). Without it the theme loads and
the log says what is missing.

`narrator = "Daniel"` names a voice folder (`data/victory/voice/<voice>/`, rendered by
`tools/voice/render_voice.py --voice Daniel`; never committed): its clips replace the games'
announcers (the countdown, "Game!", a fighter's name on the select) and speak the victory screen's
lines. A call the voice has no clip for keeps the game's own. Presentation only (`app/narrator.h`).

Fill the media from a folder of your own holding `images/`, `music/` and `sfx/`:

```
python3 tools/themes/mlg_import.py SRC [--out DIR] [--force]     # needs Python 3 and the ffmpeg binary
```

It converts every file the theme names into plain names: `sfx/*.ogg` (48 kHz Vorbis, leading and
trailing silence cut, each cue group levelled), `music/*.ogg`, `img/*.png` (border trimmed, at most
512 px a side, alpha kept) and `img/frog_sheet.png` with `frog_sheet.txt` (`cols rows frames fps`). It
is safe to rerun, lists anything named that SRC lacks, and writes `sfx_report.txt`.

## Sound packs

`sound_pack = "pack.toml"` in a theme.toml names a sound pack: clips layered over the games' own
sounds, plus the cinematic's and victory screen's music. Local presentation: the pack and its clips
aren't among the theme's agreed files. Paths are relative to the theme's folder:

```toml
[music]
cinematic = "media/music/get_blazed.ogg"   # the final blow's track
victory = "media/music/nokia_dubstep.ogg"  # the victory screen's, for a match that ended without the cinematic
[image]
hit_marker = "media/img/hit_marker.png"    # flashed at the point of contact of a hit
[[cue]]                                    # one per event; any number
on = "hit"                                 # hit, hit_small, hit_medium, hit_big, hit_stun_small, hit_stun_big, swing_small,
                                           # swing_big, jump, dodge, grabbed, upsmash_high, death, respawn, ko_cheer,
                                           # match_intro, go, stray, menu_accept, menu_back, css_pick, quickscope, crowd_long
files = ["media/sfx/a.ogg", "media/sfx/b.ogg"]   # one is picked
chance = 0.1                               # 0..1, default 1
gain_db = -3.0                             # default 0
replace = false                            # true: the game's own sound for that event doesn't play
cooldown = 0.5                             # seconds before the cue may play again, default 0
```

Choices of clips and chances are derived from synced values, so every player hears the same.

## Rhythm Game

`rhythm_game/` is a special mode (night only, `game_mode = "rhythm"`): the character select is the
normal one, and the stage select is replaced by a spinning song select (`app/rhgame.h`), a wheel of
the tracks that have a chart with notes (`<content folder>/rhythm/`, made in the rhythm studio). Picking
one starts a match on a flat stage with that song and its chart; every player's presses are judged
(EXCELLENT / GREAT / GOOD / MISS, a combo, a score). Its look is `background =
"default@10_flame_tunnel_noir"` (the flame in dark monochrome) and `css_disco = true`.

## In a room

The host picks the first theme (PLAY LOCAL, CREATE ROOM, `--theme NAME`). The room offers only the
themes every player has with byte-identical `theme.toml` files, and within a theme only the files
every player has with the same content. Spectators see the same set. A missing theme or file isn't
sent: the room just doesn't offer it.
