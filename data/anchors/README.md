# Eyeline anchors

`data/anchors/<game>.toml` (`ssb64`, `melee`, `brawl`, `sm4sh`, `ultimate`): per fighter, where a face accessory goes, for
costume code to use (the sunglasses in the skin studio's **eyeline** tab are the first). Written by the studio
(`--eyeline-auto GAME`, the tab's save), edited by hand for tuning. Presentation only: nothing here reaches the sim.
Code: `engine/frontend/app/eyeline.[ch]`, `skineyeline.inc`; FRONTEND.md §3.18 "Eyeline anchors".

## Format

Keys are the studio's fighter names (the folder names of `data/skins/<game>/`). `[name]` is costume 0's anchor and applies
to every costume of the fighter unless a costume has its own, `[name.cNN]` (written only for a costume whose model differs:
another vertex count, a Koopaling, Alph, a male/female variant). A costume block's `off`, `rot` and `scale`, when left out or
at identity, are the fighter's, so a correction to `[name]` carries into its costumes. `inherit = false` in a costume block
turns that off (another character's face, such as the Koopalings).

```toml
[mario]
slot = 41                    # palette slot of the fighter's skeleton (RmVertex.bone) the frame lives in
pos = [0.0, 1.2, 3.4]        # the glasses' origin (the midpoint between the eyes) in slot S's space
fwd = [0.0, 0.0, 1.0]        # out of the face, in slot S's space
up = [0.0, 1.0, 0.0]
width = 2.6                  # the eye span, in slot S's units: the glasses' scale (they are 1.86 wide in units of it)
drift = 0.03                 # quality: the mean drift of the anchor over the sampled poses / width (auto writes it)
eyes = 2                     # eyes the detector found: 0 none, 1 one eye or a merged blob, 2 two
how = "auto"                 # auto | manual | none
off = [0.0, 0.05, 0.0]       # hand tweak, in the glasses' frame (x right, y up, z forward), units of width
rot = [0.0, 0.0, 0.0]        # pitch (about x), yaw (y), roll (z), degrees
scale = 1.0
```

- `how = "auto"`: detected from the eye-labelled vertices (below). `"none"`: nothing found (Game & Watch, flat-colour
  fighters, eyes that are texture swaps): a fallback guess, the highest part of the model with the face turned the way the
  root bone faces. `"manual"`: edited by hand or in the studio; **the batch never overwrites** an entry that is `manual` or
  has tweaks (non-identity `off` / `rot` / `scale`, or a `world` placement).
- The glasses' world matrix is `pal[slot] o T_anchor o T_tweak`: `T_anchor` has rows `right * width`, `up * width`,
  `fwd * width` (`right = up x fwd`) and translation `pos`; the glasses mesh (`eye_glasses_build`) is in units of the eye
  span with lens centres at x = +-0.5, +y up, +z out of the face. Use `eye_anchor_matrix` and `mat43_mul`. The round glasses
  (`eye_glasses_build_style(rm, EYE_GLASSES_ROUND)`) use the same units and frame, so one anchor places either style.
- **A placement in world terms**, for headless tuning: `world = [x, y, z]` at the wait pose, frame 0, with an optional
  `world_fwd = [x, y, z]` and `slot = N` (else the slot the surface around the point moves with: the slots of the vertices
  near it, each carrying the neighbourhood through sampled poses, least drift wins); `width` is taken from the detection
  unless given. The studio converts it into slot space on load and the batch writes the conversion back, as `how = "manual"`.
  A costume block's `world` is converted against the costume's own model.
- **`reslot = N`** (or `"auto"`) moves an entry onto another slot without moving the glasses: the batch takes the drawn
  glasses' world placement at the wait pose, frame 0 (tweaks included), and converts it onto slot N, or with `"auto"` onto
  the slot the surface around that point moves with (searched within 1-4 eye spans). For glasses that sit right in the wait
  pose but drift off the face in other motions. The key is consumed on save and the entry becomes `manual`.
- **Levelled at the bind pose** (SSB64 and Melee): every bind pose faces +z, centred on x = 0, while the waits turn the head
  off the root's way, so a frame measured at the wait pose can leave the glasses turned on the face. These games' anchors
  are made at the bind pose (`eye_bind_level`): level, facing +z, on the midline (when within an eye span of it), just in
  front of the face at their height, the slot kept, the tweaks cleared. The prop studio's **level at the bind pose**
  (`$SM_PROP_EDIT` `bind`) does it to any entry; `off` / `rot` / `scale` are then tweaks in that clean frame.
- Other keys and comments in a section are kept when the studio writes the file; a section whose values the save didn't
  change is written back byte for byte.

The **prop studio** (`--prop-studio`, FRONTEND.md "The prop studio") is the quick way to correct these by eye: every costume
of a game with its mark, the glasses drawn as a match draws them, a gizmo and knobs for the tweaks, the reslot picker, copy
to every costume or from costume 0, reset to the detection; it saves through the same writer.

## Detection (`eye_detect`)

17 sampled poses (the wait motion at 8 frames, three more motions at 3 frames each), only the parts shown in each. The eye
vertices are those whose triangle's UV lands on an `eye.*` label cell. Every slot used by a vertex within 1.5 eye spans of
the first pose's eye centroid is a candidate; the one whose point (fixed in its space) stays closest to the eye centroid found
in each pose (the least drift) is the slot, ties to the slot with more head vertices. A wide drift (>= 0.15) means the eyes
move relative to every slot nearby (a deforming face, or wrong labels): tune by hand.

One eye found, or both merged into one blob (`eyes = 1`): the face's midline is found beside it (the head's vertices at eye
height). A lone eye sits half the eye span from the midline and the glasses centre on the midline; a blob the midline runs
through is both eyes. The span is kept within 0.2-0.38 of the head's extent.

**Smash 4: the bind pose's front.** Every Smash 4 model faces +z in its bind pose, and its palette is world x inverse bind,
so a slot's space is the bind pose's model space whichever slot it is. The wait poses turn the head off the body by up to
~60 degrees, so neither the root's axes nor the eyes' normals at the wait pose say where the face looks. The detection takes
the front and the up from the head's slot (the one most of the vertices around the eyes use: `eye_bind_front`), so a Smash 4
anchor's `fwd` is `[0, 0, 1]` and its `up` `[0, 1, 0]`, and `pos` is the glasses' centre at the bind pose. Changing a Smash 4
entry's `slot` moves nothing at the bind pose. `--studio-motion rest` shows the bind pose in the studio (with `--studio-yaw 0
--studio-zoom head`: the face's front). The CPU-skinned vertices the detection reads can sit a unit or so off the drawn face
on some models (Pikachu, Giga Bowser): place by eye in the studio's views, not by those numbers alone.

## Carried from another game (`--eye-xfer SRC:DST`)

`--eye-xfer sm4sh:ultimate` carries Smash 4's glasses onto Ultimate's skeletons: per fighter in both games (the same studio
name; Smash 4's `lizardon` is Ultimate's `plizardon`), costume 0 of each, both at the **bind pose**. Both games' bind poses
face +z, level, standing on y = 0 at x = 0, so world space there is a common frame without any turn. The source's glasses as
drawn (`eye_world_matrix`, tweaks applied) are taken relative to the head joint (names compared case folded with Smash 4's
trailing `N` dropped), scaled by the ratio of that joint's height above the floor (the models' heights when either has no head
joint) and put at the destination's head joint; the axes stay as they are in world. The destination's anchor is that world
matrix in the slot space of the palette slot bound to the head joint alone (weight 1), else the destination's current anchor
slot, else the slot the surface around the glasses moves with; `off` and `rot` zero, `scale` 1, `how = "manual"`. Costume
blocks (`[name.cNN]`) are not written.

The converted blocks go into `<--eyeline-out>/<DST>_xfer.toml`, not the anchors file; `tools/anchors_xfer_apply.py XFER TARGET
[--skip a,b] [--skip-edited] [--dry-run]` puts them in: each fighter's `[name]` block replaced (with a comment line saying
where it came from), every other block and byte left as it is; `--skip-edited` leaves every fighter whose blocks the target's
uncommitted git diff touches. Per fighter the run logs an `xfer row` line: the ratio, the joint, the slot and why, the round
trip (the new anchor drawn against the world matrix it was made from: ~0), the face gap in both games, and the slot's surface
drift through the destination's motions.

## Commands

All headless; every run carries `SDL_AUDIO_DRIVER=dummy` and `SMASHENGINE_SETTINGS=<a scratch settings file>`.

```
smashengine --headless --games GAME [--ult-arc ""] --library LIB --no-pads --skin-studio --cache-dir CACHE --studio-game GAME \
    --studio-tab eyeline --studio-fighter NAME [--studio-costume N] [--studio-motion M] [--studio-frame F] [--studio-yaw DEG] \
    [--studio-zoom head[,points]] --screenshot out.png
smashengine ... --eyeline-auto GAME|all [--eyeline-out DIR]                      # detect, write data/anchors, contact sheets
smashengine ... --eyeline-sheet GAME [--studio-grid a,b,c] [--eyeline-out DIR]   # the sheet alone, from the file
smashengine --headless --games sm4sh,ultimate ... --eye-xfer sm4sh:ultimate [--studio-grid a,b,c] --eyeline-out DIR
tools/anchors_xfer_apply.py DIR/ultimate_xfer.toml data/anchors/ultimate.toml --skip-edited   # put them in
```

`--eyeline-dir DIR` points at another anchors folder (default `data/anchors` beside `data/skins`).

Debugging switches (environment, on the same command line):
- `EYE_DEBUG=1`: the glasses' world matrix and the anchor's world position at the shown pose, the root's axes, the detected
  forward, and the near slots with their surface drift when a world placement is converted.
- `EYE_DEBUG_BOX=x0,y0,z0,x1,y1,z1` (with `EYE_DEBUG`): the shown vertices inside a world box (count, centroid, bounds).
- `EYE_DEBUG_YMIN=y` (with `EYE_DEBUG`): the detected eye points above a height, to tell two characters' eyes apart.
- `EYE_FACING=1` on `--eyeline-sheet` / `--eyeline-auto`: each entry's glasses at the bind pose (`facing NAME cNN yaw .. pitch
  .. roll ..`, `SIDEWAYS` past 25 degrees) and at the wait pose against its slot's turn, and the slot the surface around the
  glasses moves with (`head slot N`, `RESLOT` when it isn't the entry's).
- `EYE_REVIEW=1` on `--eyeline-sheet` / `--eyeline-auto`: review tiles instead of the inset sheet, four panels per fighter at
  the same zoom: the wait pose in three-quarter view and in profile, then two other motions, to check that the glasses follow
  the head. Costumes with their own block, or whose model differs from costume 0's by 3% of its vertices, get their own tile.
- `EYE_STATS=1` on `--eyeline-auto`: per hand-tuned entry, the detection's facing, width and position against it (`truth`
  and `offstat` log lines), to re-measure the detector after a change.
