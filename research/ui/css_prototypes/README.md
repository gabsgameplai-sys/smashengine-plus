# Character select layout prototypes

> Removed on release, still on master: mod packs, Smash Crusade (SSBC) and developer-mode streaming are described below as they were; see "Release branch" in DESIGN.md.

Exploration from 2026-09-28 for a character select that holds ~216 cells (every vanilla and mod
character, `research/mods_roster.md`). Throwaway code: nothing here is engine code. The scripts
write their images to `/tmp/smashengine/css_mockup/` (or `/tmp/smashengine/franchise/`).

## Where it landed
- **Layout:** the player panels move from the bottom row into a column on the left (~13% of the
  width). The grid takes the rest of the screen and bleeds past the edges. Cells cut off by an edge
  or under the panels stay empty (drawn as dim slots), so any cell size fills to exactly the roster
  count. There's no right margin and no title; stage select moves to its own screen or a pop-over.
- **Grid:** angled hexes (lattice rotated ~10°) were the favourite. The wide diamond grid is the most
  striking alternative, but portraits fit a diamond worse.
- **Magnifier (`hexflow.html`):** a fisheye lens under the cursor enlarges the hovered cell and its
  neighbours and shrinks the ring around them. It's applied to the tessellation's vertices, so the
  grid stays gapless. Wanted for the real CSS.
- **Flow (`hexflow.html`):** each cell is a point carried by an incompressible flow on a torus slightly
  larger than the screen, drawn as the points' Voronoi diagram, so there are never gaps; at rest the
  diagram is exactly the hex grid. Horizontal bands slide and wrap, plus column slides and swirls,
  and "rewind" plays the flow backwards until everything reassembles.
  **Not for idle.** The intended use is an in/out transition: crank the flow up with most slots
  empty, then let the characters replace the empty slots as the grid settles (and the reverse on the
  way out).
- **Franchise grouping:** place franchises on two axes, x = relative popularity, y = relevance to
  Nintendo (`franchise_score.py`, `franchise_plot.py`). The map splits into a Nintendo band
  (y 82-100) and a guest band (y 0-28) with an empty middle, which suggests two blocks with a gutter,
  sorted by popularity within each. The scores are rough estimates; the method is in the script's
  comments. Deathborn (REX) is unplaced.

## In the engine (2026-09-30)
The mockup is the engine's character select now: FRONTEND §3.13 (synced lattice, order and lenses in
`engine/frontend/ui/csslattice.c`, the look in `engine/frontend/app/css`). The mockup stays the place to
try things; the engine keeps its own copies of the background code, presets (`data/css/bg`), fonts
(`data/fonts`) and roster order (`data/css/roster_order.txt`).

## The C mockup (`tools/cssmock`, 2026-09-29)
A standalone SDL3 + GL 3.3 program built from `MOCKUP_BRIEF.md`: the full 216-fighter roster
(`tools/cssmock/gen_roster.py` → `roster.h`, from `data/fighters.toml`, the mods draft and this folder's
scorer), four players on the GameCube adapter, SDL pads, keyboard (P1 arrows, P2 WASD) and mouse,
with keys for every variable (F1 lists them). Build with `SM_FRONTEND=ON`, target `cssmock`.
`--script` renders headless 2x-supersampled PNGs to `/tmp/smashengine/cssmock/`, and `--bench` times it.
The notes below are from screenshots only; they still need judging live.

- **Cost:** ~470 lattice points at 1080p with the fitted cell (~48 px). A whole frame takes 0.4-0.8 ms of
  CPU+GPU at rest, with four lenses, or with the flow's Voronoi running, and the transition's timeline
  precomputes in ~7-11 ms. The Voronoi is per-cell half-plane clipping on a wrapping bucket grid
  (exact, O(n), no Delaunay). At rest it draws the hexes directly.
- **Lens combination: compose** (apply the lenses in player order, each centred on its cell as the
  earlier ones displaced it). A composition of monotone radial maps stays gapless and never folds,
  even at 3.4x with adjacent cursors. **Blend** (summed displacements) looks almost the same at
  2.2x but overlaps cells when two strong lenses are neighbours. **Strongest-wins** tears the grid
  where two lenses' influence is equal: rejected. Players on the same cell must share one lens,
  or the magnification compounds to (d+1)². Lenses fade out when their player locks in and during
  transitions. Default 2.2x, radius 5 cells.
- **Transition: settle**, 1.8 s, flow amount 2.5, bands + swirl. The flow ramps up over empty
  slots. From u = 0.45 each point is matched to a nearby slot (greedy, nearest pairs first) and eased
  in over a window that grows with its distance, so the slots fill from near to far between u ≈ 0.5
  and 0.8 and the grid is exact by 0.9. **Rewind** (retrace the flow) has a visible stop-and-reverse,
  and every point decelerates home together, so its characters all land in the last ~10%.
  Characters "pop" in (overshoot scale). Fade, drop (bounce) and a sweep in placement order are the
  alternatives. Out is the same timeline played backwards.
- **Flow artefact:** a point caught in the shear between two sliding bands gets a sliver cell. It's
  inherent to the flow (hexflow.html has it too). Slivers are drawn without an outline so they don't
  read as stray lines.
- **Grouping: columns.** The Nintendo block (136 fighters, Nintendo relevance ≥ 50) takes the top rows
  and the guests (80) the rest, with the row split balancing each block's spare room. Within each block
  franchises are sorted by popularity and fill column by column (rank within the row, then row),
  so x reads as popularity and franchises form compact patches. **Rows** (reading order) makes
  horizontal franchise strips. **The gutter needs 2 rows:** one tilted row of empty slots is easy to miss.
- **Panels** at 13% width: the tall layout (model area, costume swatches down its right edge, name,
  franchise, game or mod tabs) reads best. The split layout wraps long names onto two small lines.
- **Carry into the real CSS:** the lattice, placement and navigation (six neighbours, stick → nearest
  one, vertical input zigzagging under the x where it started) belong to synced state. Lenses, flow and
  landings are local presentation, driven by the synced cursor and lock state, so the draw list stays
  a pure function of synced state.

## Metalheart background (`tools/cssmock/bg*.c`, 2026-09-29)
The animated abstract art the CSS sits in front of, after the inspiration pieces in the user's
Downloads/metalheart folder (not in the repo). The CSS foreground is hidden by default (C shows it).
- Parts: a focal burst of blades/needles radiating from a sculpted liquid-metal core (the "sculpt
  spikes" video), lofted ribbons that orbit or swoop past the focus (the "bridge/loft" video),
  fractal flames generated on the CPU with the chaos game and stacked, airbrushed in and erased
  by noise masks (the "export fractals and airbrush" video), plus airbrushed clouds, radial zoom blur,
  bloom, grain, and a HUD garnish layer.
- The palette is a mapping: layers render tone, light, accent and coverage, and the grade maps
  them onto the background gradient, an ink ramp and highlight and accent colours. One scene works
  as dark-with-light-highlights or as white-with-dark-ink.
- Six presets in `tools/cssmock/bgpresets/`, one per inspiration piece. Tab opens a panel with every
  parameter. F2/F3 cycle presets, F4 randomizes shapes. Saved presets land in the same folder.
- About 2.5 ms a frame at 1080p for the background and mockup together.
- Pure fractal presets (7-11): only the flame layers, at full resolution. Flames can morph (their
  coefficients drift; a worker thread renders each step and the shader cross-fades), take Apophysis-style
  rotational symmetry (mandalas: `flame_sym`), zoom in as a looping tunnel (`frac_zoom`), and spread
  their orbit colour over the ink ramp or into the accent. Changing a flame seed at 1024² stalls about a second.
- Flame tunnel recolours (`10_flame_tunnel_*`, 2026-09-30): the same tunnel under eight palettes.
  Light grounds (paper, bone, blush, acid) need two switches. `glow_ink` lays highlights and bloom on
  as their colour instead of adding light, so a dark `light` colour darkens the densest filaments.
  `grid_src` makes the grid's displacement read contrast against the ground instead of luminance,
  otherwise the whole light screen counts as bright. Dark grounds (crimson, gold, violet) and a mid
  one (slate, white filaments on grey) are plain recolours. The knockout CSS takes its lines, type
  and silhouettes from the palette's `fg`, and the player hexagons' fill from `paper`.
- Sky variants (`10_flame_tunnel_sky_*`: noon, cirrus, dawn, golden, pastel): white filaments glowing
  additively in a sky gradient, bright at the sun and deeper at the edges. The sky has to stay mid-toned
  (first tries with pale skies washed out to white haze). Sharper filaments (`frac_sharp` 1.7) and
  gentler bloom keep them reading as strands. White type still fades where it crosses the brightest core.
  The layers used to go over the ground as a lerp by coverage, which dims a bright sky wherever a
  filament is faint. `frac_add` adds them as light instead, with an emissive ramp that starts at black.
  `glow` is a soft unthresholded halo off everything the layers draw, summed over the five blur sizes
  of the bloom chain; `glow_size` weights it towards the wider ones. The sky presets use both.

## Real portraits (`tools/cssmock/portraits/`, 2026-09-30)
To judge the grid with real art in it, `portraits/make_portraits.sh` decodes Ultimate's full renders
(chara_3, all costumes, from the extraction cache) with the engine's BNTX decoder, trims each to its
silhouette, pads it into a square (88% of the tile) and packs 216 of them into an atlas, every fighter's
default costume first, then random alternates, shuffled over the roster. The atlas lives in
/tmp/smashengine/cssmock/portraits; the mockup loads it at start if present (`--portraits PATH`), and
I toggles it. Each cell draws its portrait upright and clipped to the hexagon, with the name over it on
a paper-coloured shadow; the player hexagons show the hovered fighter's. The art may be committed in the repo.
Cost: none measurable (5.6 ms a frame at 1080p either way).
The cells show faces, the player hexagons the full render. A face is cropped out of the full render
where the game's own select-screen icon (chara_0, 128x128) sits in it, so it keeps the game's framing at
the render's resolution: facefind.c template-matches the icon (premultiplied RGBA, coarse 12x12 over
all positions and sizes, then 32x32 around the best; about 1 s a render). 691 of 694 renders match
(median error 0.0013); Banjo & Kazooie, Pyra, Palutena and Byleth's male costumes have icons in another
pose (errors 0.03-0.37) and take hand-picked centres in prep.py; the three Mii costumes without an icon
crop the top of the silhouette.
Cell shape and framing (2026-09-30): `cell_aspect` (the panel's Grid section; width over height, area
kept) stretches the lattice along its rows, so the cells come out wider (1.2: towards
Ultimate's wide roster cards) or taller (0.85: towards Brawl's). `face_zoom` zooms the cells' portraits out
from the game's icon framing (1) to show the shoulders and chest (1.4 default, up to 1.8); the face atlas is
cropped 1.8 icons wide about a point a quarter-icon below the icon, and the view slides down with the zoom.
A stretched lattice's own Voronoi cells come out nearly regular again (aspect 1.2 moves a cell's
width/height from 0.87 to only 0.94), so the cells are the Voronoi cells of the unstretched points,
stretched back: exactly the stretched hexagons at rest, a clean tiling in the flow. Portraits are also
clipped to the cell's own hexagon, so the big cells mid-transition don't show a face tile's square.
Portrait compositing (the panel's Composite section): `comp_rim` lights the silhouette's inner edge and
the cell's own edge with the background behind them (the frame blurred to an eighth, its hue at full
value, brighter where the background is), so fighters near a filament catch its colour. `comp_grade`
maps each portrait onto the palette's tritone (darkest colour, accent, brightest), keeping half its own
chroma. `comp_duo` draws resting cells in that tritone; the magnifier's lift brings colour back, so the
lens is a colour lens and the hovered or locked fighter is in full colour. The tritone follows the preset:
cyan on the flame tunnel, cream-blue on the sky, sepia-red on bone.
Before those, levels (input black and white points, gamma, then brightness and contrast about mid grey);
after the grade and duotone, an inner shadow (`comp_ishadow`, width `comp_ishadow_size` px, black to the
palette's darkest by `comp_ishadow_tint`) inside the silhouette's edge (three rings of alpha samples, a soft
falloff) and the cell's, so the rim light sits on a dark edge.
The art is stored as linear colour premultiplied by alpha (claims ult.art.premultiplied, ult.art.linear).
Shown as stored it was too dark and saturated, with a dark fringe on every edge; against the official
Mario render the mean colour went from (98, 58, 62) to (149, 111, 116) against the reference's (146, 110, 115).
ult_ui_art_to_srgb divides the alpha out and encodes sRGB, for bntx2png (before resizing) and for
ult_art_load (the engine's UI); the mockup premultiplies the atlas again on load and blends premultiplied.

## Crops for every game's art (`tools/cssmock/portraits/make_crops.py`, 2026-09-30)
For the mod art index (mod_art/index.json, outside the repo) every source but the N64 ones (no 2D renders)
gets where its select-screen portrait sits in its render, in mod_art/crops.json, so cells can crop the
render to the portrait's framing and the player hexagons show it whole. SSBC's target is its per-costume
bust (extra_bust), its render having the default costume only.
- Matching (crop_match.h, shared with facefind.c): a template search over positions and sizes, the portrait's
  aspect kept. Portraits with transparency compare premultiplied RGBA; opaque ones (Brawl's, Meme's painted
  backgrounds) compare colour only where the render has the fighter. Melee's frame and name plate are left
  out. Each portrait is also tried mirrored: some games mirror them (Meme's Bomberman: 0.60 -> 0.95).
- Quality: normalized cross-correlation of the result (-1..1), comparable across sources; 0.85 and up is a
  match. Smash 4, USP, TR4SH and Ultimate correlate at about 0.98-0.999, SSBC, Brawl and Meme about 0.9.
  P+, REX, 4XM and Melee/Ace mostly don't: their portraits are other art than their renders.
- Fallbacks, for the rest: a face from Apple's Vision (visionface.swift; humanoid faces only, small images
  upscaled), placed as measured on renders that matched (medians: about 2 face boxes wide, centred a little
  above the face); else a dumb crop to correct by hand (method=dumb): centred on the silhouette, flush with
  its top, as wide as its shorter side. Of 6467: 2637 matched, 907 by face, 2923 dumb (mostly P+ and REX,
  whose portraits are other art). --refallback places the unmatched again without redoing the matches.

## The roster's own art (`tools/cssmock/portraits/build_atlas.py`, 2026-09-30)
The mockup's atlases now hold each roster fighter's own art (tile i is kFighter[i]) instead of random
Ultimate renders: the best source that has the fighter (Ultimate, USP, TR4SH, Smash 4, 4XM, SSBC, Brawl,
P+, Meme, REX, Melee, Ace), matched by id or name, its first costume (--costumes random: seeded). The face tile is the render cropped
at crops.json's rectangle (zoomed out as before); the body tile the whole render. 201 of 216 have art: 89
Ultimate, 48 USP, 33 REX, 26 SSBC, 3 Ace, 2 Meme. The rest (Remix/EXTRA only, Peppy, the Wireframes) keep
the placeholder until we render the N64 fighters ourselves.
- The mod art's Ultimate PNGs (and TR4SH's, the same renders) were extracted raw, linear and premultiplied
  (Mario's opaque mean 94, 56, 61 against the official render's 146, 110, 115); build_atlas converts them
  (cropfind --unlinear, as ult_ui_art_to_srgb) to 145, 110, 115. USP's renders are sRGB already and are
  left alone. The index's own extraction still has Ultimate's raw colours.
- make_crops.py also rejects matches narrower than 0.12 of the render: the reliable sources are all 0.13 and
  up, while masked matches (Meme, Brawl, P+) could settle on a few pixels of an empty corner at the search's
  smallest size and correlate by accident (Meme's Zero: a 15x11 rectangle at 0.999).

## Roster order (`tools/cssmock/roster_order.txt`, `order.c`, 2026-09-30)
The x axis now follows popularity as a video-game franchise, not overall reach: the scorer's reach counts
other media, which put Pokemon left of Mario and Marvel near the front. gen_order.py scores game sales only
(overriding the reach where it counts other media) and scales down franchises that didn't begin as games
(Dragon Ball, Marvel, Demon Slayer, Digimon, KonoSuba, The Witcher), which land at the right. The order
lives in roster_order.txt (a franchise a line, left to right, its fighters best first) and the panel's
Roster order section edits it: drag franchises and the selected franchise's fighters, save or reload;
the roster relayouts live (fighters glide). Each franchise is also a point (x: video-game popularity,
y: Nintendo relevance, both saved in the file as `Name (x, y): ids`): the section's graph window shows
them, the grid's left to right, a line at y = 50 between the Nintendo block and the guests, and dragging a
point reorders or moves its franchise between blocks, live.
- Columns fill by where a slot lies along the rows, not its index within its row: rows start at different
  places (the tilt, the player hexagons' cells), so a franchise filled by index scattered (Luigi and Pikachu
  ended up right of their series).
- Within each franchise's run of cells, its best fighter takes the run's top-left cell and the rest follow in
  reading order: Mario left of and above Petey Piranha, even where the run's first column starts low.

## Generated costume colours (`tools/cssmock/portraits/recolor_proto.py`, 2026-09-30, prototype)
Learning from Ultimate's palette swaps how to make a costume that doesn't exist (a pink one for everyone).
Costumes on costume 0's canvas with its silhouette (IoU > 0.9) are palette swaps; pixels that change in at
least two of them form the recolourable mask; k-means on each pixel's colours across them gives 4 groups.
- The mask works: Charizard's body, Donkey Kong's fur and Kirby are in it, Toon Link's and Pit's skin out
  (their exotic-skin alts change it once only), Mario's face, gloves and buttons out.
- A, colour theory (the palette rotated so the main group lands on the hue, neutrals kept, shading kept in
  OKLab) gives plausible costumes: Charizard, Donkey Kong, Bowser, Sonic and Samus look like real alts;
  Mario and Link keep their second colour's relation (a teal under a pink).
- B, a scheme learned from real alts near the hue (62 alts for pink), is worse: the medians collapse every
  group onto one dusty pink at mid lightness, flattening the costume to a monochrome. Kept for comparison;
  a learned scheme would need per-group roles (main, accent, trim) rather than ranks by area.
- A2 adds harmony for the other groups: a group in the main one's family (within 30 degrees) moves with it;
  one already analogous, complementary or split-complementary to the target keeps its hue; any other moves
  the short way to the nearest such hue (Mario: pink cap, purple overalls). Over all 89 fighters in pink
  and teal (recolor_proto.py --grid 350,200) most read as real alts. Misses: Steve (his alts, other characters
  on the same blocky model, pass the alignment test, so his skin is in the mask); Toon Link's hair (two alts
  change it); mostly black fighters (Cloud, Joker, Snake) barely change.
- Model textures (recolor_tex.py, on ultmodeltool --png --costumes): the costumes share UVs, so a texture
  that differs across them is a palette swap in UV space and the same method applies. Only the textures that
  vary are touched (Mario: the 1024x512 colour map; the eye, skin and normal maps are shared). The main group
  is ranked by texture area, which can differ from screen area (Mario's overalls outweigh the cap in UV
  space, so his texture gets purple overalls and a kept red cap where the render got a pink cap): the main
  group should come from the render. Samus's emissive maps vary per costume too.
  Fixed by deciding on the render and transferring: each texture group takes the move (hue rotation,
  chroma scale) of the render group whose colours across the costumes it follows (OKLab a, b per costume;
  within 0.06), which identifies a costume part where one costume's hue doesn't (the render's main group
  mixed cap and shoes, hue 44, nearer the shoes). Mario's texture now gets the render's pink shirt and cap
  and purple overalls, Charizard's a pink body; texture groups that follow no recoloured part (Samus's
  emissive maps, Bowser's shell) are kept. Left: a part split across two texture groups that match
  different render groups recolours in stripes (Mario's cap: pink and orange).

## Type (`tools/cssmock/text.c`, `fonts/`, 2026-09-30)
The stroke font gave way to real faces through SDL_ttf: Rajdhani SemiBold for the UI and small text,
Michroma for titles (the player hexagons' names, P1-P4, READY), M PLUS 1 Code for Japanese (any glyph
the Latin faces lack falls back to it) and for the debug overlays, whose columns want a fixed pitch.
Orbitron is the alternative body face (the panel's CSS section, or script font:orbitron). All OFL, in fonts/ with their licences. Glyphs are rasterized once per face and size bucket into an
atlas; text is sized by measured width now, so names fill their cells. Latin stays in capitals.
SDL3_ttf has to be built against the project's SDL3 (~/sync/extern/sdl3-libusb): Homebrew's links
Homebrew's SDL3 and the process then loads two SDLs. It is built from the 3.2.2 release (system
FreeType and HarfBuzz) into ~/sync/extern/sdl3_ttf (CSSMOCK_SDL3_TTF_DIR); without it, the stroke font.

## Files
| File | What it is |
|---|---|
| `../../../tools/cssmock/` | The C mockup (above). |
| `MOCKUP_BRIEF.md` | Handoff for a fleshed-out C mockup (a separate session the user drives): what is decided and what to build. |
| `hexflow.html` | The flow + magnifier prototype, open in a browser. Sliders for bands, columns, swirl, speed, flow time, cell size, magnification and lens radius; space pauses, R resets, H hides the panel. `?t=4` jumps into the flow; `?mx=800&my=380` fakes a cursor (for headless screenshots). Loads d3-delaunay from jsdelivr. |
| `hexwarp.html` | The earlier version: fractal-noise displacement of the hex corners, ramping in strength. Stays gapless but can't move regions far. |
| `mock.py` | Square grid mockups: today's layout vs a left panel column at 10/13/16/20% margins (mirrored right column). |
| `hex.py` | Hex grid mockups (pointy, flat, angled 10° and 18°) with side margins. |
| `diamond.py` | Diamond grids: squares at 45° and wide 1.4:1. |
| `bleed.py` | Diamond and angled hexes with no right margin or title, bleeding past the edges. |
| `franchise_score.py` | Franchise scores and character counts (vanilla + mods). |
| `franchise_plot.py` | The popularity × Nintendo-relevance bubble chart (run after the scorer). |
| `nintendo_overlap.py` | The y axis rescored as overlap with Nintendo's audience (its rubric at the top); rewrites y in `data/css/roster_order.txt`. |
| `y_rescore.md` | Old y against new, with a reason per franchise (written by `nintendo_overlap.py`). |
