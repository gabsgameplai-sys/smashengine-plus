# Brief: a fleshed-out C mockup of the new character select

> Removed on release, still on master: mod packs, Smash Crusade (SSBC) and developer-mode streaming are described below as they were; see "Release branch" in DESIGN.md.

This is a handoff for a Claude Code session the user drives directly. It builds a standalone C
mockup of the new character select screen (CSS), a step past the browser prototypes in this
folder, and doesn't touch the real CSS yet. Read `README.md` (same folder) for what was explored and
decided, then this.

## What the screen is (decided, 2026-09-28/29)
- **~216 cells:** every vanilla fighter plus the mod rosters (`research/mods_roster.md`; the draft
  entries are in `research/mods_fighters_draft.toml`). The mockup should cope with any count.
- **Player panels:** four, stacked in a column on the left (~13% of the width). Each panel shows
  the selected fighter (the real app draws a turning 3D model there: `UI_MODEL_*_CSS_FIGHTER`),
  its name, costume, game tab and ready state. There's no right margin and no title; stage select
  lives elsewhere (its own screen or a pop-over).
- **The grid:** angled hexes, with the lattice rotated ~10°. It fills the rest of the screen and
  bleeds past the edges; cells cut off by an edge or under the panels are empty dim slots (drawn
  visibly lighter than the background, `#2c2c40` fill / `#44445e` outline in the prototypes). Any
  cell size fills to exactly the roster count.
- **The magnifier:** a fisheye lens (Sarkar–Brown, `hexflow.html`) under each player's cursor
  enlarges the hovered cell and its neighbours and shrinks the ring around them, applied to the
  tessellation's vertices so the grid stays gapless. With four players there are up to four lenses:
  decide how they combine (compose the maps, or the strongest wins) and try it.
- **The flow transition:** not idle motion. Cells are points carried by an incompressible flow on a
  torus a bit larger than the screen, drawn as their Voronoi diagram, which is exactly the hex grid at
  rest. The **in** transition cranks the flow up over a field of mostly empty slots, then the
  characters fill the slots as it settles back into the grid. The **out** transition is the reverse.
  `hexflow.html` has the flow (bands, column slides, swirl, rewind).
- **Grouping:** franchises go on two axes, x = relative popularity and y = relevance to Nintendo
  (`franchise_score.py` has the scores and character counts per franchise). The data splits into a
  Nintendo block and a guest block with a gutter between them; within each block, sort by
  popularity. The mockup should lay the roster out this way; the hex grid is the canvas.
- **Portraits:** the real app has portrait texture arrays, one per fighter, a layer per skin, with
  hue-cycle / skin-cycle / rim-glow effects (`engine/frontend/import/portrait.[ch]`,
  `engine/render/imgarray*`). In the mockup, use placeholder art (silhouettes, franchise-tinted cells, the
  fighter's name) unless you wire up the real arrays; never copy game art into the repo.

## What the C mockup should do
- A small standalone SDL3 + OpenGL 3.3 program, e.g. `tools/cssmock/` with its own CMake target
  (`SM_FRONTEND=ON` builds already find SDL3 and a GL loader; see `CMakeLists.txt` and
  `engine/render/gl_api.[ch]`). Keep it self-contained: it may reuse `engine/render` helpers but
  must not change the app's CSS, `MenuState` or netplay.
- **Controllers:** up to four players on GameCube pads (the user's WUP-028 adapter) and the keyboard.
  The direct adapter reader is `engine/frontend/app/gcadapter.[ch]` + `engine/frontend/gcpad.[ch]`;
  SDL gamepads work too. Hex navigation has six neighbours: map the stick to the nearest neighbour
  (straight left/right runs along the tilted rows).
- **Things to try, with keys to switch between them:**
  - the magnifier strength and radius, and how several players' lenses combine;
  - the in/out transition (flow strength, duration, how characters "land" in slots);
  - the grouping layout vs plain roster order;
  - cell size, lattice angle, gutter width between the franchise blocks;
  - hover/lock feedback (rim glow in the player colour, lock-in animation);
  - the player panel's layout at the left-column width.
- **Performance:** ~700 lattice points and a Voronoi diagram per frame during the flow; the
  magnifier on the vertices. It must hold 60 fps easily. A small C Delaunay/Voronoi
  (Bowyer–Watson, or a port of the delaunator algorithm, written here) is fine. At rest, skip the Voronoi and
  draw the hexes directly.

## Rules for this session
- Temp files go under `/tmp/smashengine/cssmock/`, not the Claude scratchpad; the user purges it.
  Extracted game assets may be committed in the repo.
- **Don't change the Mac's audio volume or mute state.**
- Other agents are working on master at the same time (audio, specials, the Smash Crusade port,
  the cross-game M7a work), so work on your own branch or worktree and commit there. The
  orchestrating session merges. Keep changes inside `tools/cssmock/` (plus a CMake target) so it
  merges cleanly.
- End commit messages with the session's attribution lines if the user's setup asks for them.
- Take screenshots (`/tmp/smashengine/cssmock/`) and look at them; the user judges by eye.

## When it's done
Write up what worked (which lens combination, which transition timing, the grouping layout) in this
folder's README, so the real CSS (`engine/frontend/ui/css.c`, a synced surface: its draw list must
stay a pure function of synced menu state; lenses, flow and effects are local presentation) can be
rebuilt from it.
