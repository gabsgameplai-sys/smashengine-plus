# The stage select: stacks on one screen (first revamp, 2026-12-10)

*Replaced on 2026-12-20 by one tab per game (the player's playtest; FRONTEND §3.12 "The tabs"). The list below still rides the picks
and keeps its stages in the content; the screen no longer draws stacks.*

Ship plan item: "Redesign the stage select screen" (research/ui/ship_plan.md). The player asked to try: every stage on one screen,
each as large as fits (no half-screen preview on the left), a render of each stage instead of the games' own low-resolution
thumbnails, the same stage from several games stacked into one tile, Smash 4 limited to 5-6 of its own stages, about 30-40 tiles in
all. How a stacked stage is chosen is decided later. This is a test layout: the earlier screen stays one setting away
(`stage_select_classic=1` in settings.ini, or `--sss-classic`).

## The list (data/stage_select.toml)

The file is the screen: one `[[stack]]` per tile, in screen order, each listing `"<game>:<id>"` keys (the ids data/picks.toml uses;
case and punctuation ignored, a stage's label also works). Within a stack the oldest game comes first. Stages the engine doesn't
play yet, or of a game the room lacks, drop out quietly (a log line); a stack with nothing left isn't shown; a stack left with one
game shows as a single stage. Edit freely: the order of the stacks is the order of the tiles.

39 stacks today; with all five games about 38 tiles plus Random (Brawl's two Pokémon Stadiums don't play yet).

| # | Stack | Games (in stack order) | Why |
|---|-------|------------------------|-----|
| 1 | Battlefield | Melee, Brawl, Smash 4, Ultimate | the staple, in every game the engine plays from Melee on |
| 2 | Final Destination | Melee, Brawl, Smash 4, Ultimate | the staple |
| 3 | Small Battlefield | Ultimate | Ultimate's own tournament staple |
| 4 | Dream Land | 64, Melee (its Past Stages copy), Ultimate | 64's main stage, legal in every game that has it |
| 5 | Pokémon Stadium | Melee, Brawl (Melee's copy), Ultimate | competitive staple; Brawl's copy waits for its transformations |
| 6 | Pokémon Stadium 2 | Brawl, Ultimate | competitive staple |
| 7 | Smashville | Brawl, Ultimate | competitive staple |
| 8 | Town and City | Ultimate | competitive staple (Smash 4's is an Omega form only here) |
| 9 | Yoshi's Story | Melee, Ultimate | competitive staple |
| 10 | Fountain of Dreams | Melee, Ultimate | competitive staple |
| 11 | Lylat Cruise | Brawl, Ultimate | competitive staple |
| 12 | Kalos Pokémon League | Ultimate | competitive staple |
| 13 | Peach's Castle | 64, Ultimate | 64's roster of stages |
| 14 | Congo Jungle | 64, Smash 4 (Kongo Jungle 64), Ultimate | a 64 stage in three games; one of Smash 4's picks |
| 15 | Hyrule Castle | 64, Ultimate | 64 |
| 16 | Yoshi's Island (64) / Super Happy Tree | 64, Ultimate | 64 |
| 17 | Saffron City | 64, Ultimate | 64 |
| 18 | Mushroom Kingdom | 64, Ultimate | 64 |
| 19 | Sector Z | 64 | 64 |
| 20 | Planet Zebes | 64 | 64 |
| 21 | Kongo Jungle (Melee) / Kongo Falls | Melee, Ultimate | Melee |
| 22 | Jungle Japes | Melee | Melee |
| 23 | Corneria | Melee | Melee |
| 24 | Poké Floats | Melee | Melee |
| 25 | Green Greens | Ultimate | Ultimate's copy of Melee's |
| 26 | Yoshi's Island (Brawl) | Brawl, Ultimate | Brawl |
| 27 | WarioWare, Inc. | Brawl, Ultimate | Brawl |
| 28 | Norfair | Brawl, Ultimate | Brawl |
| 29 | Delfino Plaza | Brawl | Brawl |
| 30 | Luigi's Mansion | Brawl | Brawl |
| 31 | Green Hill Zone | Brawl | Brawl |
| 32 | Hanenbow | Brawl | Brawl |
| 33 | PictoChat | Brawl | Brawl |
| 34 | Midgar | Smash 4 | Smash 4 (its own stages' normal forms only) |
| 35 | Jungle Hijinxs | Smash 4 | Smash 4 |
| 36 | Wuhu Island | Smash 4 | Smash 4 |
| 37 | Unova Pokémon League | Ultimate | Ultimate |
| 38 | Flat Zone X | Ultimate | Ultimate |
| 39 | Boxing Ring | Ultimate | Ultimate |

Smash 4 contributes six stages: Battlefield, Final Destination, Kongo Jungle 64, Midgar, Jungle Hijinxs, Wuhu Island (the normal
forms the engine plays; none of its 54 Omega forms).

Wanted when the engine plays them (not in the file yet: their stage ids aren't in the engine's tables, so a key would only log):
Onett (Melee, Brawl's copy), Frigate Orpheon (Brawl), Halberd (Brawl, Smash 4's Omega, Ultimate), Castle Siege (Brawl, Ultimate),
Skyloft (Smash 4, Ultimate), Duck Hunt (Smash 4, Ultimate), Brinstar (Melee, Brawl's copy), Great Bay, Temple, Mute City, Rainbow
Cruise, Princess Peach's Castle, Big Blue (Melee); Bridge of Eldin, Port Town Aero Dive, Shadow Moses Island, Spear Pillar (Brawl);
Prism Tower, Gaur Plain, Wily Castle, Lylat Cruise's Smash 4 form (Smash 4). Each slots into an existing stack or a new one.

## The layout

- **No close-up, no pages.** Every stack is a 16:9 tile; the grid picks the column count that makes the tiles largest in the area
  between the top line and the bottom line (38 + Random tiles: 7 columns of about 41 x 23 UI units, an eighth of the screen's
  width each; Melee alone: 4 columns, about 74 x 42). The last row is centred.
- **Why 16:9 rectangles, not hexagons.** The goal is the most stage per tile, and stage pictures are wide: a hexagon crops a third of
  a 16:9 render away (the edges of the stage, where its ledges are). The select screens' angled-hex language comes in through the
  cuts instead: the label's tab and the game chips are parallelograms leaning like the hex grid's edges.
- **On a tile.** The picture (the stage render, over the game's own thumbnail, over the placeholder card: each covers the last once
  it resolves), the stage's label on a dark band along the bottom with a tab in the picked game's colour, a chip per game in the
  stack along the top (the game the tile picks lit, those the match can't be played on dimmed), and a card per other game fanned
  up and to the right behind the tile in that game's colour. The theme's featured stages keep their star. The tile under the
  cursor is drawn last, 8% larger, with a gold frame.
- **Lines.** Top: STAGE SELECT, who picks, and the stage under the cursor with its game. Bottom: the fighters coming, the room's
  theme, the controls.
- **Random** is the last tile (the game's Random art when the match is one game's).

## Picking a stack

For now a stack's tile picks its first stage the match can be played on (stagesel.c `stack_version`: the stack's order, filtered
by `css_stage_offered`, so a Melee match picks Melee's Battlefield and a Smash 4 match Smash 4's). That function is the hook: the
choice between a stack's games (a second press, a flick on the chips, a per-player default...) is state for the synced
`StageSelState`, read there; the pick, Random and the bots' rects all go through it.

## Stage renders

`tools/stagebake/stagebake.py` bakes a render of every listed stage from the user's own files: the app, headless (a hidden window,
offscreen frames, no audio, its own empty library list), a match with `$SM_STAGE_ONLY` (no fighters, no HUD; the plain camera framed
on the stage's collision extent with a margin, looking down 10 degrees, no entrance camera) at tick 240, 1920x1080. The PNG goes to
the import cache, `<cache root>/stage_render/<game>/<id>.png` (never the repo); `--rebuild` replaces, `--sheet OUT.png` makes a
labelled contact sheet. Its `FRAMING` table holds per-stage zooms and ticks where the collision extent frames a stage badly (Poké
Floats: its collision is a small part of the float; 4x wider). The app reads a render off the main thread and fits it to 960x540.

Known: the framing is the collision extent's, so a stage whose model is much larger than its floor (Poké Floats) or whose collision
reaches far below (Yoshi's Story's pillar) needs a FRAMING entry; moving stages are caught at one tick.

**Smash 4's eight (2026-12-21, the player: "lets limit it to these stages for simplicity").** Smash 4 now contributes Battlefield, Final
Destination and the Omega forms of Flat Zone X, Miiverse, Boxing Ring, Kongo Jungle 64, Wuhu Island and Jungle Hijinxs (Midgar and the
normal forms are out): `data/picks.toml` [sm4sh] lists exactly those, and their keys in `data/stage_select.toml` name the Omega forms
(`sm4sh:64JungleOmega`, `sm4sh:DKReturnsOmega`, `sm4sh:WufuOmega`, `sm4sh:Gw3`, `sm4sh:PunchOut`, `sm4sh:Miiverse`). This replaces the
six-stage paragraph above (research/sm4sh/stages.md "The player's eight").
