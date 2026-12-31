# Suits

A costume gag in the spirit of the sunglasses (`data/anchors/`): every fighter in a "dumb suit". The
fighter's shirt region (torso and arms down to the wrists) and pants region (hips and legs down to the
ankles) get a shell, a copy of their surface pushed out along smoothed normals and skinned to the same
palette slots, so it moves with the fighter; matte black by default. Details drawn by the player (ties,
bows, buttons, lapels, belts, cuffs) are projected onto the shell in frames anchored to the body. Cloth
that would poke through (capes, dresses, tabards) is hidden while the suit is on, and fighters who wear
a skirt get a generated one, simulated around the hips.

Presentation only: nothing here reaches the sim, the session or netplay. Code:
`engine/frontend/app/suit.[ch]` (regions, files, shell, details, skirt), `skinsuit.inc` (the skin
studio's **suit** tab, the batch, the contact sheets) and `suitdraw.[ch]` (the suits in a match). Game
data comes from the user's own already-extracted files; extracted game assets may be committed in the repo when needed.

## In a match

A room theme with `[[props]] kind = "suit"` (and `set = "<a set below>"`, default `plain`) puts every
fighter in a suit; `kind = "sunglasses"` adds the glasses at the eyeline anchor; `kind = "shirt"`
(`art = "media"`, `oversize = 1.5`) puts an oversized white t-shirt on every fighter that has a picture
for its game (WEEB TRASH, `data/themes/README.md`). For each fighter and costume a worker re-reads the
game model, takes the regions the studio worked out (the **regions bake**) and builds the shell with the
set's colour and details while the match loads; the fighter's draw then hides its cloth, draws the shell
with the body's own pose and the skirt, stepped once a tick from the hips and legs.

The regions bake holds what the match can't work out alone (the skeleton's shape, the eyeline, the
texture labels, the facing). The studio writes one per fighter and costume into the cache
(`<cache>/suits/<game>/<fighter>.s<slot>.bin`) whenever it sets a suit up (the tab, `--suit-auto`,
`--suit-sheet`). Run `--suit-sheet all` once, and again after editing this folder's files by hand or
changing a facing rule; a fighter without a bake plays without a suit (the log says so). The select
screen's live fighter in the player boxes wears the theme's props too (FRONTEND §3.13 "Themed
portraits"); the grid keeps the plain portraits (`portraitbake --theme-props` bakes a themed variant).

### The tee

The shirt prop is the suit's shirt region alone, white, pushed out by the theme's `oversize`, the
theme's picture of the fighter's costume (`media/art.toml`) cover-fit on the chest, cropped toward its
top centre (a portrait's face, 40% down), on the facing the studio worked out. By body shape (`body`,
below):

- **A humanoid without a skirt** wears it long: one piece from just above the waist over the hips and
  both legs (never narrower going down) to `tee_hem` of the way from the waist to the floor (default
  0.30), the picture running from the collar to the hem. No trousers, no generated skirt. The hem rides
  the hips' own palette slot and is built from the body inside the suit's regions only. Where trousers
  flare wider than the hem, lengthen it.
- **A humanoid with a skirt** (`skirt = true`: Peach, Zelda, Palutena, ...) keeps its own skirt or
  dress; the tee stops at the waist over it. Cloth hung from above the waist (a cape, a mantle) is
  still taken off. A fighter marked `skirt` without one to keep (Zero Suit Samus, the Wii Fit Trainer)
  gets the long tee with an explicit `tee_hem`.
- **A band body** (Kirby, Jigglypuff, Meta Knight, King Dedede, ...) gets a band, and the picture's
  long side follows the band's: a tall picture on a wide band is turned 90 degrees.

Per fighter (or costume block) in `<game>.toml`:

```
tee_front = [0.0, 0.1, 0.9, 90]   # the picture's frame: x, y (in the frame's size; y up), scale, a turn (0, 90, 180, 270)
tee_hem = 0.4                     # the hem, a fraction of the waist's height above the floor (-1: none; 0: default)
tee_oversize = 1.2                # x the theme's oversize
tee_band = [0.08, 0.55]           # the tee's own cuts (cut_below, cut_above as fractions of the height)
facing = 180                      # degrees the studio's facing is turned about the vertical
```

`tee_front` is apart from `shirt_front` (the suit's detail); a turn there wins over the band rule.
`facing` moves the suit's details too, except in Brawl, where the details go by the torso's own front
and `facing` turns the tee alone.

The facing the studio works out is the face's (the eyeline anchor's forward at the wait pose, flattened)
for Brawl's tee and Ultimate. For SSB64, Melee and Smash 4 it is the chest's: the bind pose's +z (every
bind pose faces it) carried to the wait pose through the slots of the torso's vertices (skinsuit.inc
`suit_chest_facing`), because those waits turn the chest away from the head and the face's way put the
ties on the fighters' sides. It is written into the regions bake (`fwd`). `SUIT_DEBUG=1` logs it.

### The decal tee

`mode = "decal"` on the shirt prop (or `SM_SHIRT_MODE=decal`, which overrides the theme's; `tee` is
the default) draws no shell: the fighter keeps its own clothes and the picture goes on as a flat,
upright, camera-facing projected texture clipped to a mask (suit.h `suit_mask_build`, suitdraw.c
`sd_decal_draw`). `mask` on the prop (or `SM_SHIRT_MASK`) picks the mask and `finish` (or
`SM_SHIRT_FINISH`) the finish:

- **`mask = "upper"`** (default): from the crotch up: the body but the head, hands, feet and legs, the
  arms faded out just past the elbows, so the picture reads as a short-sleeved shirt.
- **`mask = "body"`**: every triangle but the head's, hands' and feet's (by the regions bake's joint
  classes), faded where it meets them. A round body whose face is its body (Kirby) is covered whole.
- **`mask = "chest"`**: a print on the chest's box only: the tee's front frame at the reference pose
  (down to half the hem), the body's own triangles inside it, each corner weighted so the picture fades
  at the box's edges. It needs a frame from the tee's build (Ultimate's Steve has none).

Placement (every mask): the picture is placed in the fighter's own frame, not refitted to the mask each
frame, held in the skeleton's root joint's space (it follows position, facing and scale but not pose),
upright and facing the camera. The whole face box (`faces.toml`, below) goes inside the shirt region
with a margin (suitdraw.c `sd_decal_place`):

- **The region**: the mask's corners at the reference pose that are mostly in it. Its width is the
  tee's front frame's (else the corners' spread at mid height); its top and bottom are the longest
  unbroken run of heights of triangles crossing a column through the chest.
- **The face**: at most 0.50 of the region's height tall (`SM_SHIRT_DECAL_FIT_H`) and 0.62 of its width
  (`_FIT_W`), never taller than 0.30 H (`_FACE`, H the rest-pose height); its top 0.08 of the region's
  height below the region's top (`_MARGIN`), centred. The picture is at most 2.0 H tall (`_MAX`). With
  no face found the face box is taken as 0.2..0.8 across, 0.1..0.6 down.
- **Round bodies** (`body = "band"`) keep an older rule: the face box's centre at the chest, 40% down
  the tee's front frame (`SM_SHIRT_DECAL_CHEST`), the face 0.30 H tall, the picture between 0.80 H and
  2.0 H. `SM_SHIRT_DECAL_OLDPLACE=1` puts every fighter on it (comparisons).
- **Exceptions**: `decal_place = [x, y, scale]` in the fighter's block moves the face (in the region's
  heights, y up) and scales it over the rule.

Past the picture's edges nothing is drawn, and its frame fades out over its outer 6%
(`SD_DECAL_FADE`), so the fighter's own model shows there. The `print` look takes a little of the
body's shape: `SM_SHIRT_DECAL_SHADE` (default 0.45) of its diffuse light and `SM_SHIRT_DECAL_BULGE`
(default 0.3) magnification where the body comes toward the viewer. `SUIT_DECAL_XRAY=1` draws the
whole mask through the body and `SUIT_DECAL_DBG=1` prints each draw's root, chest and picture size.

#### Finishes

`finish` is how the picture is laid on the clothes. Each is a grade of the picture made once when the
fighter's tee is built (toward the clothes' own mean colour under the mask, sampled unlit at the mask's
triangles) and a way the mask's draw lays it on the body. No per-frame CPU work. Default `print`.

| finish | what it does |
| --- | --- |
| `print` | the picture over the clothes, 0.45 of the body's light and a faint sheen |
| `lit` | the same with all of the body's light and shadow |
| `graded` | graded toward the clothes: 30% their tint, saturation 0.75, lifted blacks; 95% opaque |
| `splittone` | a duotone from the clothes' dark to a pale tint of them, 40% of the picture's colour kept |
| `faded` | a washed, worn print: contrast 0.7, saturation 0.5, lifted blacks, ink worn off in specks |
| `screenprint` | contrast 1.15, four inks a channel, dithered by a clustered halftone dot |
| `fabric` | a plain weave shading the print +-9% and thinning it between the threads |
| `multiply` | multiplied into the clothes: their colour, texture and shading through it |
| `softlight` | a soft light over the clothes, the picture's contrast x1.5 |
| `overlay` | a 2x modulate (mid grey leaves the cloth as it is), contrast x1.3 |
| `cloth` | the picture's colour carrying the clothes' shading and texture |

The blending finishes (`multiply` to `cloth`) take the cloth's hue: they read on light, plain clothes
(Peach, Zelda, Villager) and nearly vanish on dark or saturated ones (Mario's overalls).

#### The face boxes

`tools/themes/weeb_faces.py --face-model ONNX --head-model ONNX [--fetch]` runs an anime face detector
over every picture, then a head detector for the ones it misses (the head box turned into a face-like
box), then both again at a lower confidence (noted "unsure"), with onnxruntime. It writes `faces.toml`
beside the pictures (gitignored like them): each picture's face box as fractions of it, `[0.5, 0.5, 0,
0]` for none found, with a comment saying which detector found it. `--chain cascade --model XML` uses an
OpenCV cascade instead; `--sheet DIR` writes contact sheets of the boxes. The models and onnxruntime are
not in the repo (`--fetch` downloads pinned, checksummed models; use a venv outside it). A face box
corrected by hand in the prop studio goes into `faces_fix.toml` beside `faces.toml`, read after it and
over it, so a re-run keeps the fixes.

#### The cut-outs

`tools/themes/weeb_cutout.py --model ONNX [--fetch]` runs an anime-segmentation network over every
picture once and writes `cut/<picture>.mask.png` (the character's matte: an 8-bit grey PNG the picture's
size) and `cut.toml` beside the pictures (gitignored): `"img/1.jpg" = ["cut/img/1.mask.png", 0.41]`, the
matte's share of the picture, `""` for a picture kept whole (no character found, the matte under a
quarter of the picture, or over 99.5% of it). The matte stays soft; specks are removed. The loaders
(`suit_cut_load`, `engine/frontend/weebcut.c`) join the picture's colour with the mask, bleeding the
nearest character colour under the clearer texels so a filtered edge has no background fringe. `--rgba`
writes the joined RGBA picture instead, which the loaders still read; `tools/themes/weeb_masks.py`
converts such files to masks in place. A picture is cut again when it is newer than its cut-out
(`--force`: all). The cut-out's name, size and time are part of the bake hash (`weebart_hash`; a
mask's also `WEEBCUT_VERSION`).

Where the matte is clear the fighter's own model shows through. A picture without a cut-out is drawn
whole.

### Decal boxes

Where the decal tee's picture goes can be drawn by hand, per fighter: a box on its bind pose (the
T-pose) seen from the front and from the back, which the picture's face is fitted into.

- **The renders**: `--suit-sheet GAME|all --decal-boxes DIR` draws each fighter's default costume
  (every body the studio lists) plain, in its bind pose, orthographic and square (1024 px), the game's
  light: `DIR/<game>/<fighter>_front.png`, `_back.png` and `<fighter>.json`, the projection. The front is
  the model's +z. A pixel (px, py) from the top left is the model point `centre + (px + 0.5 - size/2) *
  upp * right + (size/2 - py - 0.5) * upp * up` (`right` is +x in the front view, -x in the back's), at
  any depth. `anchor` is the joint the tee holds the picture in (the skeleton's root), its matrix at the
  bind pose and at the decal's reference pose (the wait's frame 0). With `--shirt [--shirt-theme DIR]` the
  theme's decal tee is drawn on them (a check).
- **The page**: `tools/themes/decal_boxes_page.py --dir DIR` (DIR holding `renders/`) writes
  `DIR/index.html`: game tabs, one fighter at a time, the front and back side by side; drag for a box,
  pick its side (front, back, both), notes, "no decal". It keeps everything in the browser's
  localStorage; Export downloads `decal_boxes.json`, Import loads one.
- **The file**: `tools/themes/decal_boxes_import.py decal_boxes.json [--merge]` writes
  `decal_boxes.toml` here, a block per fighter. It is a file of its own (`<game>.toml` is rewritten by
  `--suit-auto`), read when a fighter's tee is built (suitdraw.c `sd_box_find`); a fighter without a
  block keeps the rule's place. Its fingerprint is part of the bakes' variant hash.

  ```
  [ultimate.mario]
  # anchor Trans at the bind pose (0, 0, 0); height 15.671
  side = "front"                      # front, back or both
  front = [-1.89, 5.33, 1.82, 8.54]   # x0, y0, x1, y1: model units from the anchor at the bind pose, x the model's +x, y up
  back = [...]
  skip = true                         # no decal on this fighter
  ```

- **In the tee** (suitdraw.c `sd_box_measure`, `sd_box_place`): the body's corners inside the box at the
  bind pose, on its side (the front-most or back-most 40% of their depth), give the box's depth and its
  move to the reference pose; there the picture is fitted (suit.c `suit_decal_fit`), held in the root's
  space:
  - a **tall** box (higher than wide): a square around the face box as wide as the box, or as high when
    that is smaller, at the box's top;
  - a **long** box (wider than high, or square): the face box stretched to fill the box exactly;
  - no face found: the same with the portrait's head (`kSuitNoFaceBox`, 0.20..0.80 across, 0.10..0.60 down).

  A front box keeps the whole mask; a back box cuts the mask to the body's back half at the bind pose
  (`SuitShellIn.mask_side`); both: two masks. `skip` builds no mask. `decal_place` and the round-body
  rule don't apply with a box. `SM_DECAL_BOX_BIND=1` leaves out the move to the reference pose.
- **The projection** (suit.h `suit_decal_joints`, suitdraw.c `sd_decal_keep`): with a box, the picture
  prints on the torso only. Each joint of the skeleton is classed torso, head, arm, leg, foot, tail or
  cloth, and each mask corner keeps the share of its skin weight on torso and cloth joints. The head is
  the head root's subtree. Per game:
  - Brawl: the bones' names (`Neck`, `Head`, `Shoulder`, `Arm`, `Hand`, `Leg`, `Knee`, `Foot`, `Toe`,
    `Tail`, `Wing`, `Skirt`, `Cape`, `Mant`...); an unnamed joint takes its parent's class.
  - Melee: the bones are nameless, but the fighter's parts table names them (`melee_part_names`).
    Nameless extras off the torso go by shape (tails); capes stay the torso's.
  - SSB64: no names; the shape (engine/core/sm_wide.h `sm_wide_find_neck_limbs`) gives the head, the
    chain under it the spine, and each branch off the spine is a leg, a tail or an arm by where it reaches.
  - Exceptions: Mr. Game & Watch is printed whole; a fighter with `skirt` keeps the legs and cuts only
    the feet; a round body (`body = "band"`) keeps its body, cutting only true limbs.
  - Smash 4 and Ultimate have no boxes and keep the rule's place and mask.

  `SUIT_DECAL_DBG=1` logs what was cut per fighter, `SUIT_DECAL_JOINTS=1` every joint's class.
- **Per joint, by hand** (`cut` / `keep`): `cut = ["joint12"]` keeps a joint out of the projection
  whatever its class says, `keep = ["Skirt1"]` prints on one it would cut; the nearest joint named, the
  joint itself or one above it, decides for the joints under it. The prop studio (FRONTEND.md "The prop
  studio") draws, edits and saves these blocks over the bind pose and leaves the rest of the file byte
  for byte; `decal_boxes_import.py` carries `cut`, `keep` and any other key it doesn't write over.
- **The wide rule** (WEEB TRASH's `wide`, research/ui/weeb_wide.md "Rendering"): the decal is placed and
  sized on the unstretched model, then stretched with the body. `SM_SHIRT_DECAL_NOSTRETCH=1` draws it
  unstretched. The `--decal-boxes` renders stay unstretched; with `--shirt` they take the theme's rule.

### The partner

Not a suit: `[[props]] kind = "partner"` (`art = "media"`, `look = "..."`) draws each player's picture
(the same pick as the select box's and the shirt's: `weebart_find(game, fighter, costume)`) as an
upright cut-out floating beside its fighter in the match, and leaves the body alone. WEEB TRASH uses it
in place of the shirt; either prop works on any theme. Code: `engine/frontend/app/partner.[ch]` (drawn
from main.c after the scene and its effects, under the hit markers and the HUD). It reads the fighters'
positions, damage, hitlag and the KO count and never writes the sim.

- **The picture**: the cut-out (else the whole picture) cropped to the character: the matte's extent,
  from just over the face box down at most 4.6 face heights, no wider than tall; an edge where the crop
  cuts the character fades out. Never mirrored, never squashed.
- **Size**: 1.1 x its fighter's height on the screen, between 17% and 30% of the screen's height.
- **Place**: beside its fighter's head, its centre a little under the head's top; on the side away from
  the nearest opponent within 45% of the screen's width, else away from the screen's centre, the other
  side when that one runs off the screen (a change of side waits 20 ticks). Kept inside the screen's
  edges and above the damage display's band where it can be; pushed out of another partner's way. Its
  fighter off the screen: clamped to the edge, at 60% opacity.
- **Motion**: a spring toward that place (0.85 Hz, damping 0.8), a bob (3% of its height, ~2.6 s), a
  drift, a slight sway and a lean into its motion (up to 6 degrees). The clock is the match's shown tick:
  a pause freezes it, hitlag keeps it bobbing, a rollback or a seek places it again.
- **A hit** (its fighter's damage went up, or a hitlag began in hitstun): strength = damage / 16 +
  hitlag / 22, clamped 0.2 .. 1. A jolt away from the fighter and up, a tilt kick on a springy tilt
  (at most 22 degrees) that settles in about a second, a brief white flash and a shake during hitlag.
- **A KO** (`MatchRules.kos` went up): it spins away along the way its fighter left, shrinking to 75%
  and fading over 1.1 s; it fades back in once its fighter is inside the blast zone again (never after
  the last stock).
- **Over the action**: how much of it covers a fighter's box sets a smoothed "behind" amount: the look
  takes some opacity off and (scene, ghost) blurs it a little, so the fight shows through.
- **The looks** (`look`, `$SM_PARTNER_LOOK` over it; `$SM_PARTNER=0` turns the partner off): `scene`
  (default: a feathered edge, a soft glow and rim in the colours behind it, a light grade toward them, a
  soft shadow), `plain`, `glow`, `graded`, `shadow`, `fog`, `ghost`, `sticker` (a white die-cut outline
  and a hard shadow).
- **The frame behind** (the gpu backend): every second frame the world's draws go into the screen's
  capture (`gfx_gpu_screen_capture_*`), shrunk to 64 x 36; each partner reads the colours over and around
  its rect from it. Before the first capture, and on the gl backend, the stage's fighter lights stand in
  (`models_fighter_lights`); the gl backend draws the picture upright without the looks.
  `$SM_PARTNER_BG_EVERY=N` captures every N-th frame (0 never).
- Debugging: `SM_PARTNER_LOG=1` logs each hit and KO it reacts to; `SM_PARTNER_KO_SHOT=6,30` (with
  `--shot-prefix`) takes a screenshot that many World ticks after the first KO.

## Files

| file | what | who writes it |
| --- | --- | --- |
| `<game>.toml` (`ssb64`, `melee`, `brawl`, `sm4sh`, `ultimate`) | per fighter: the regions, the hidden cloth, the skirt, the shell's tuning, the details' frame tweaks | `--suit-auto`, the studios' save, you |
| `sets.toml` | the suit sets: a detail picture per slot, the suit's colour; `[tuning]`: the global knobs | you, the prop studio's save |
| `decal_boxes.toml` | the decal boxes (above) | `decal_boxes_import.py`, the prop studio |
| `details/*.png` | the detail pictures | you (templates and examples come from `tools/suits/make_details.py`) |

### `<game>.toml`

Keys are the studio's fighter names (the folder names of `data/skins/<game>/`). `[name]` applies to
every costume; `[name.cNN]` only where a costume's model differs (its empty lists and unset numbers take
the fighter's, unless it says `inherit = false`).

```toml
[mario]
# humanoid: shirt and pants from the joints' names          <- the batch's note: why it chose what it chose
how = "auto"                 # auto | manual: the batch (--suit-auto) never overwrites a manual entry (or one with tweaks)
body = "humanoid"            # humanoid | band | none
shirt = ["WaistN"]           # joints whose subtrees are the shirt ...
pants = ["HipN"]             # ... and the pants ...
none = ["NeckN", "LHandN"]   # ... down to the next joint listed anywhere (none: neither)
hide = ["fullhands#6"]       # draws hidden while the suit is on
bare = ["#35", "#36"]        # draws drawn but never shelled (a prop on a body joint: SSB64's Link's shield)
cut_above = 0.0              # nothing above / below this fraction of the height at the wait pose (0: no cut); the shell is
cut_below = 0.0              #   cut exactly there, with a lip into the body along the cut
skirt = false                # the generated skirt (the pants region turns off under it)
keep_cloth = false           # true: the cloth joints' vertices stay (default: taken off)
offset = 0.012               # the shell's push, a fraction of the fighter's height
smooth = 4                   # smoothing passes over the shell
shirt_front = [0.0, 0.0, 1.0]   # a detail frame's tweak: x, y (in the frame's size; y up) and scale
decal_place = [0.0, -0.06, 0.9]  # the decal tee's face moved and scaled ("The decal tee")
```

- **The regions.** Each joint's region is the nearest listed joint at or above it in the skeleton (an
  unlisted root: none); a vertex takes the region most of its skin weight is in. Joint names are the
  game's (Ultimate's `ArmL`, Brawl's and Smash 4's `LShoulderJ`); SSB64's and Melee's are nameless here
  (`joint<N>`, the model's order).
- **Auto** (`--suit-auto`) reads the joints' names (`head`, `neck`, `hand`/`finger`, `foot`/`toe`,
  `shoulder`/`arm`/`elbow`, `leg`/`knee`, `hip`, `bust`/`spine`/`waist` for the torso, cloth names such
  as `skirt`, `cape`, `mant`, `cloth`, `tabard`, `scarf`, and other: `tail`, `wing`, `sword`...); an
  unknown name takes its parent's. Smash 4's swinging chains (`SWG_..._swing`) are cloth, the head's when
  hung from the head, other for a tail or a bag. A nameless skeleton is read by its shape at the wait
  pose: the spine runs from the root to the head (the eyeline anchor's joint); of the branches off it the
  most alike pair reaching the floor are the legs, then the most alike pair leaving it high the arms; an
  arm's hand is the deepest joint its fingers fork from; other branches hanging toward the floor are
  cloth, the rest other. The texture labels (`data/skins/`) help: eyes, mouths, hair, weapons and glows
  are never shelled; a top's or bottom's cloth on the hand's or foot's joints is the cuff. Flood fill and
  smoothing take speckles out of a region. Every draw is shelled but a shadow; the model's own normals
  say which way a triangle faces.
- **`body`**: `humanoid` the shirt and pants; `band` a torso band between `cut_below` and `cut_above`
  (a creature without arms and legs, or with its face on its body: Kirby, Jigglypuff); `none` no suit.
- **`hide`**: draws by name: the mesh's (`body`), `mesh/material` or `mesh#k` (the mesh's k-th draw),
  `mat:<material>` for a draw without a mesh name, `#<draw>` for one without either. Auto hides what is
  mostly on cloth joints, under a skirt the draws below the waist partly on cloth chains, and a coat whose
  flaps hang from its own draw. A hidden draw is still shelled where it isn't cloth, and its shoes stay.
- **`bare`**: draws by `hide`'s names that stay drawn as they are and are never shelled.
  `SUIT_DEBUG_DRAWS=1` lists each draw's joints and label to find them.
- **The cloth taken off.** Besides the hidden draws, every palette slot a quarter or more on cloth joints
  collapses to a point while suited, so a cape in the body's own draw goes without the body. The collapsed
  slots that share triangles make a piece, and the whole piece goes to the centre of its slot most in
  contact with the body, so it vanishes instead of crumpling. `keep_cloth = true` keeps it.
- **Trim.** Pieces standing off the body inside the regions (a belt, a bow, an apron) are shelled like the
  rest, and the shell also lays a copy of its triangles on the body's own surface (the cover, drawn with
  the decal offset), which paints whatever pokes through in the suit's colour.
- **Costumes.** The batch reads every costume; a costume gets its own block only where its model's
  regions, hidden draws or skirt differ from costume 0's. The batch never overwrites a manual block or
  one with tweaks.
- **`skirt`**: auto turns it on for Peach, Daisy, Zelda, Zero Suit Samus, Palutena, Lucina, Rosalina,
  the Wii Fit Trainer, Bayonetta, Pyra, Mythra and Isabelle (when their skeleton is humanoid). The skirt
  is a ring of chains from the waist, under gravity and damping, pulled toward its rest cone in the hips'
  frame, kept off the legs (capsules from the leg joints) and the floor.

### `sets.toml`

```toml
[set.tux]
shirt_front = "bowtie_red.png"   # a file in details/
cuff = "cuff_white.png"
color = "#1e1e22"                # the suit's colour (default)
```

`plain` (no details) is always there. Pick a set in the studio's suit tab, with `--suit-set NAME`, or a
theme's `[[props]] kind = "suit"`, `set = "NAME"`. A set is global: every fighter wearing it changes.

### Tuning

`sets.toml`'s optional `[tuning]` table holds the knobs every fighter shares: what a fighter's entry
doesn't say, and the generated skirt's motion. A knob left out keeps its default; the prop studio's
suit "global knobs" write only the ones that differ. A match, the select screen's fighter and the
studios read it.

```toml
[tuning]
offset = 0.012           # the shell's push for an entry without its own offset (a fraction of the height)
smooth = 4               # the shell's smoothing passes for an entry without its own
cover = 0.04             # the cover's lift off the body, a fraction of the push
skirt_length = 0.62      # the generated skirt's length, a fraction of the waist's height over the floor
skirt_flare = 21.77      # its rest cone's angle from straight down (degrees)
skirt_gravity = 0.0035   # its pull down each step (a fraction of the fighter's height)
skirt_damping = 0.86     # the share of its motion kept each step
skirt_stiffness = 0.07   # its pull back toward the rest cone each step
```

### The prop studio's suit

The suit is the prop studio's third prop (`smashengine --prop-studio --prop-theme suit`, FRONTEND.md
"The prop studio's suit"): the costume list with its marks, the match's own draw of the suit, and per
fighter or costume the body, a region per joint (on a tree, coloured on the model), the hide and bare
ticks, the cuts (planes in the view), skirt, keep_cloth, offset, smooth, and each detail's frame
(`shirt_front`, ...: `x`, `y`, `scale`, dragged by its dot in the view at the wait pose). An edit marks
the entry `how = "manual"`; **reset to auto** runs the batch's detection again. The set's colour and
pictures, and `[tuning]`, are edited there too. Its save rewrites only the lines of the block it changed
in `<game>.toml` (comments, notes, key order and every other block kept byte for byte) and the set's
lines and `[tuning]` in `sets.toml`, then remakes the costume's regions bake.

### Details: drawing your own

1. Copy the slot's template from `details/` (`template_shirt_front.png`, ...), keeping its size.
   Templates are 512x512 for `shirt_front`, `shirt_back` and `pants_front`, 512x128 for `cuff`, `belt`
   and `skirt_hem`.
2. Draw on it in any paint program. **Magenta `#FF00FF` is see-through**, and so are the templates'
   darker guide lines and labels (any colour with red and blue at 170 or more, green at 70 or less, red
   and blue within 40 of each other). Every other colour shows.
3. Save it as a PNG in `details/` under a name of your own, and name it in a set in `sets.toml`.

What each picture covers:
- `shirt_front`: collar (top) to belt (bottom), shoulder to shoulder; the guides mark the neck point, the
  shoulder line, the centre (the button line) and the belt line.
- `shirt_back`: the same seen from behind.
- `pants_front`: the waist (top) to the ankles (bottom), across both legs; the guides mark each leg's
  middle and the knees.
- `cuff`: wrapped around each sleeve's end: the bottom edge is the sleeve's edge, the top toward the elbow.
- `belt`: wrapped around the waist: the middle is the front (the buckle), the ends the back.
- `skirt_hem`: wrapped around the skirt's lower edge: the middle is the front, the bottom the hem.

The pictures are projected onto the shell only, on the side they face. The front is the face's (the
eyeline anchor's forward at the wait pose, flattened), except in Brawl, where it is the torso's own front
(`suit_body_facing`: the bind pose's +z turned about the vertical as the torso's vertices turn from the
bind pose to the wait pose), because Brawl's waits turn the head away from the chest.
`SUIT_FACE_FACING=1` draws Brawl's by the face again, to compare. A frame that sits wrong on a fighter
is tuned per fighter with the slot's tweak (`shirt_front = [x, y, scale]`).

`details/` is yours: `tools/suits/make_details.py` writes only its templates and examples
(`template_*.png`, `tie_black.png`, `bowtie_red.png`, `buttons_white.png`, `belt_buckle.png`,
`cuff_white.png`) and never overwrites a file that exists unless given `--force`.

## Commands

All headless, like the eyeline's (`data/anchors/README.md`): every run carries `SDL_AUDIO_DRIVER=dummy`
and `SMASHENGINE_SETTINGS=<a scratch settings file>`.

```
smashengine --headless --games GAME [--ult-arc ""] --library LIB --no-pads --skin-studio --studio-game GAME \
    --studio-tab suit --studio-fighter NAME [--suit-set NAME] --screenshot out.png      # the tab
smashengine ... --suit-auto GAME|all [--eyeline-out DIR] [--studio-grid a,b,c]          # auto regions, write <game>.toml, sheets
smashengine ... --suit-sheet GAME|all [--suit-set NAME] [--eyeline-out DIR]             # the sheets alone, from the file
smashengine ... --suit-sheet GAME|all --shirt [--shirt-theme DIR] [--studio-grid a,b] [--eyeline-out DIR]   # the tee's sheets
smashengine ... --suit-sheet GAME|all --decal-boxes DIR [--studio-grid a,b]           # the decal boxes' renders
```

The tee's sheets (`suit_<game>_shirt[_grid].png`) show each fighter wearing the theme's shirt (`--shirt`:
WEEB TRASH's; `--shirt-theme DIR` another theme's folder name) as in a match, the theme's wide rule on,
in four views: the rest pose, the match's idle, the character select's idle, and a straight-on close-up of
the picture's frame. Only costumes whose model differs are drawn.

The contact sheets (`suit_<game>[_grid][_<set>].png`, more pages `_2`, `_3`, ...) show every fighter
suited (and each costume with a block of its own), the wait pose over a mid-attack pose (a victory pose
in the games whose studios have only menu motions). `--suit-dir DIR` points at another suits folder
(default `data/suits` beside `data/skins`).

Debugging switches (environment): `SUIT_COLORIZE=1` draws the regions in colours on the sheets (shirt
blue, pants green); `SUIT_SHEET_SCALE=N` makes the tiles N times the size; `SUIT_DEBUG=1` logs each
fighter's joints with their classes, the draws' cloth shares, the collapsed slots and the shell's counts;
`SUIT_DEBUG_DRAWS=1` logs each draw's regions, classes and first label; `SUIT_COSTUME0_ONLY=1` makes the
batch read costume 0 alone.
