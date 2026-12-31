# Stage and music picker

A local page listing every stage and music track of each game in the library, with preview art,
30-second preview clips and the engine's support, so you can choose which stages and songs the program offers
(the stage select, the stage-track popup, the themes). FRONTEND.md §3.16 describes it.

Open `index.html` in a browser via `file://`. It needs no server and no network. Never publish it: the art and
clips come from the games and packs.

- **Stages** and **Music** tabs, filtered by game or pack, status (vanilla, new, replacement), "playable now",
  art and preview, and a search over titles, ids, files and notes.
- A stage row shows its preview image, whether the engine plays it today ("playable now" or "not yet"), and its
  tracks, each with a play button and a checkbox of its own.
- A track row has a play button. Audio plays only when you click it, one clip at a time.
- Picks are saved in the browser (`localStorage`). **Export** downloads `picks.toml`; **Import** loads one back
  (it replaces the current picks).

Regenerate with `python3 tools/inventory/inventory.py` (see its docstring). The page's files are copied from
`tools/inventory/page/`; `inventory.js` holds the data.

## picks.toml, version 1

A small TOML file the engine's `data/` loader can read into the stage list and the themes. It uses a strict
subset of TOML: comments, `[table]` and `[table.sub]` headers, `key = value` with strings, integers and arrays of
strings (arrays may span lines). Keys are bare (`A-Za-z0-9_-`) or double-quoted.

```toml
# smashengine picks: stages and music chosen in the inventory picker (FRONTEND §3.16)
version = 1

[melee]                          # a source: a game
stages = ["battle", "last"]      # stage ids picked (shown in the stage select)
tracks = ["menu3"]               # tracks picked on their own (a match's day music on the game's stages)

[melee.stage_tracks]             # per stage: the tracks to offer in its stage-track popup
battle = ["battle", "ace:smash_battlefield"]
```

- **`version`** is `1`. A reader rejects any other value.
- **Sources** are top-level tables named by the inventory's source ids: `ssb64`, `melee`, `brawl`, `sm4sh`,
  `ultimate`. A reader ignores, with a warning, a source it doesn't have.
- **`stages`** lists stage ids, **`tracks`** track ids, each unique within its source. Ids are the games' own
  internal names where they have one: Melee `battle`, Brawl's pac names, Ultimate's `ui_stage_db` names, a song's
  file name. They never contain whitespace, `"`, `\` or `:`.
- **`stage_tracks`** is a sub-table of a source keyed by that source's stage ids. Each value lists track refs: a
  bare id is a track of the same source; `"<source>:<id>"` names another source's track (a pack stage that uses
  a vanilla song). A stage may have track picks without being in `stages`; that means "if this stage is offered,
  offer these tracks", which a theme's featured stage can use.
- Both keys may be empty or absent. Order carries no meaning; the page writes them sorted.

The inventory's own records (`inventory.js`, `data/<source>.json`) give each id's title, file, format, and, for a
stage, the engine's key (`"<game>:<engine stage name>"`, the one theme.toml's `featured` entries resolve), so a
loader maps picks to content stages without the page. A pick whose stage the engine can't play yet stays in the
file and is skipped by the loader until the engine supports it.

`tracks` are each game's picked music (FRONTEND §3.12 "Picked tracks by day"): by day half the matches on that game's stages
play one of them, each as likely. A pick's copies in the other games, and the titles of every picked track and of every song
the picked stages play, are in the table `data/music/track_equiv.toml`, which `tools/inventory/track_equiv.py` writes from the
inventory's records (run it again after changing the repo's picks, so their titles are in it; `--report` lists the matches it
made, the candidates it rejected and any track left with only a code; ctest `tools_track_equiv` checks it is up to date).
