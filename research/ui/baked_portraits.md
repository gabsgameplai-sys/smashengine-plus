# Baked portraits: a prototype (2026-10-03)

> Removed on release, still on master: mod packs, Smash Crusade (SSBC) and developer-mode streaming are described below as they were; see "Release branch" in DESIGN.md.

Question: can the select screen's portraits be baked from the fighters' own 3D models, for every game, so that one
portrait system covers SSB64 to Ultimate, a theme or custom skin recolours a portrait exactly as it recolours the model,
portraits relight cheaply without loading models, and the 3D panel can take over from the still without a seam?

Answer in short: **the pipeline works for all five games and is cheap**, the recolour is exact, the 3D hand-off lines up
to the pixel. **The quality is "the in-game model, nicely lit", not "official render"**: better than the official art
for SSB64 and Melee, about even for Brawl, clearly below Smash 4's and Ultimate's renders. Recommendation at the end.

## What was built

- **Capture modes in the model pass** (`engine/render/mesh_gl.c`, `mesh.h` `mesh_set_capture`): any model of any game
  draws one layer instead of its colour, into a float target (`mesh_target_create_float`): ALBEDO (lights taken out),
  NORMAL (eye space, normal maps applied), POSITION, REGION (the recolour's region id: map 0's region map, a colour layer
  over it, a flat draw's) and SPECULAR. A uniform branch per draw; a game's own rendering never sets it.
- **A pose for any fighter of any game** (`models.c` `models_bake_begin` / `_draw` / `_labels`): a frame of a demo
  motion (wait, win1..4, win*_wait, lose, selected, the taunts; any Ultimate motion kind), a yaw, and the face of
  another motion (Ultimate's and Smash 4's expression meshes, Brawl's eye textures).
- **The bake** (`engine/frontend/tools/portraitbake.c`): frames the posed silhouette (an orthographic search, then a
  20 degree lens), renders 3x supersampled at 768 x 768, downsamples (albedo averaged, normals averaged, the region by
  majority, the position of the sample nearest the centre), computes **ambient occlusion offline** from 96
  orthographic depth maps of the model itself (cosine weighted, a little PCF), finds the head (eye-labelled pixels on
  named-bone games, else the regions' head zone, else the silhouette's head rule), and writes the import cache.
- **The layered format** (`engine/frontend/import/bakeport.[ch]`, library smuiart, GPU-free):
  albedo RGBA (straight sRGB, coverage), normal + AO, region id + highlight + 16-bit depth, deflated after a
  horizontal delta; the camera; the head and silhouette rects; the costume's recolour regions (labels, profiles, this
  costume's mean colour per region). Cache key: `<game>/bakeport/<kind>/<costume>` by the game image's fingerprint,
  the pose parameters, the label taxonomy and `BAKEPORT_VERSION`. `bakeport_composite` is the CPU reference.
- **Parameters** in `data/css/portrait_bake.toml` (new; `portraits.toml` untouched): `[global]`, `[<game>]`,
  `[<game>.<id>]`, `[<game>.<id>.cN]` with `pose`, `face`, `yaw`, `fov`, `anchor`, `zoom`, `offset`, `costumes`, `skip`.
  The crop fields need no re-bake (the composite crops).
- **Run time** (`engine/frontend/app/bakedart.[ch]`): reads a bake, puts its three layers on the GPU, and a small
  shader composites them into a texture when the theme or the light changes (never per frame): the theme's rules
  through `sk_transforms` on the bake's own regions (the same transforms the 3D recolour uses, applied to the albedo
  per pixel by region, before the light), then a key, a fill, a sky/ground ambient times AO, the highlight layer, a rim
  and an optional outline from depth steps, a soft shoulder. Four presets: studio, warm, rim, flat.
- **The select screen** (`app/css/cssview.c`): `--portrait-style official|baked` (settings `css.portrait_style`,
  default official) and `--portrait-light studio|warm|rim|flat` (`css.portrait_light`). Cells crop the bake by its cell
  rect, hexagons show the silhouette's box; a fighter without a bake keeps its official art. The theme costume's cell
  is costume 0's bake under the theme's rules (replacing recolor2d's approximation for baked fighters).
- **The 3D hand-off** (`models.c` `models_css_handoff`, `css_scene` with `UI_MODELF_HANDOFF`; `cssview.c` `handoff`):
  Brawl, Smash 4 and Ultimate hexagons, after 0.5 s on a fighter, start the live panel in the square the still was
  cut from, at the bake's camera and pose (Ultimate's and Smash 4's face too), fade the still out over 0.3 s above
  it, hold 6 frames, then blend bones and camera into the panel's own framing, wait loop and turntable over 24 frames.
  `SM_BAKED_HANDOFF="u,a"` freezes the fade and the blend for screenshots.
- Tools: `tools/bakeport/sheets.py` and `cells.py` (Pillow) compose the comparison sheets from `portraitbake --dump`.
  Test: `uiart_bakeport` (the parameters file, the payload's round trip, the composite, the theme's recolour, the crop).
- Presentation only: nothing reaches the sim, `MenuState` or the content table. `NETPLAY_BUILD_ID` unchanged (0x39).

## Results

The prototype set: Mario in all five games, Kirby in all five, Bowser in Melee to Ultimate, Cloud in Smash 4 and
Ultimate, costume 0 and one or two alternates each (33 bakes), and the "I'm Blue" sample theme on costume 0.
Sheets in `/tmp/smashengine/bakeport/sheets/` (per game and fighter: official render and cell, the model under the
game's own light from the same camera, the composite under the four lights, the cell, the framing, the theme), the
cells of every bake side by side (`cells_all.png`), the poses tried (`poses_*.png`), and select-screen screenshots in
`/tmp/smashengine/bakeport/css/` (1280x720 and 2560x1440, official and baked, a warm-light run, close-up comparisons,
and the hand-off frames).

**Per game, against the official art:**

| Game | Verdict | Notes |
|---|---|---|
| SSB64 | **better than official** | The official cells are 45x43 sprites with baked-in names. The bake is the real model at any size, low-poly and faceted (SSB64 vertex-coloured parts have no normals: the face normal is used), charming and true to the game. Eyes are its default texture. |
| Melee | **better than official** | Melee's CSPs are small and soft; the bake is crisp and lit, colours right after the albedo fix below. Bowser's automatic crop needed an override. |
| Brawl | **about even** | Very close to Brawl's own look (Kirby's pink, Mario's denim). Brawl's renders have more dynamic poses; its cells are tiny. |
| Smash 4 | **below official** | Clean, but the official renders' poses, cloth detail and lighting are far richer. Kirby comes out brown: the Smash 4 renderer itself draws him brown (a material colour it ignores), not a bake bug. |
| Ultimate | **below official** | The model is excellent and the faces live (win-pose expressions), but next to the official renders it reads as "in-game model": stiffer poses, less colour pop (Kirby is paler), no GI or subsurface. Cloud's automatic crop on his long-coat alternate is poor. |

**What worked**
- One pipeline for all five games, with no per-game code beyond posing (each game's demo motions).
- The theme recolour is exact: the bake keeps the costume's regions, so `sk_transforms` gives the same transform per
  region as the 3D model, applied per pixel to the albedo (I'm Blue turns Mario's face and hands blue, eyes, brows and
  the M kept; Kirby's body blue; Bowser's scales blue, his belly and horns kept). Every game, not only Ultimate.
- Relighting needs no model once baked: a light change is one full-screen pass per portrait at 768 x 768 (not timed).
- Faces: the win pose's end carries Ultimate's and Smash 4's expression meshes and Brawl's eye textures, so
  expressions come for free and look alive (Mario's grin, Bowser's roar, Kirby's open mouth). Melee and SSB64 show
  their default eyes (their expression is a texture swap tied to actions, not demos: not wired).
- The 3D hand-off: the live model at the bake's camera lands on the still's silhouette with no visible offset at
  2560x1440 (checked by eye: `handoff_still_fade_live.png`, still, 50% fade, live; no doubling). The still is drawn without the select
  screen's palette grade when a hand-off can follow, so the fade doesn't change the grading.
- Automatic framing: the eyes (on games with named bones), else the head zone, else the head rule; Kirby uses the
  body anchor. Mario, Kirby and Cloud's default needed nothing; Bowser in every game needed a zoom/offset override.

**What didn't, and rendering gaps found**
- *Albedo is a definition, not a fact, on GameCube/Wii.* Lit channels there aren't "texture times light": Brawl's Kirby
  adds a constant after the light and owes his pink to the clamp, Melee's Bowser to his ambient. The capture takes the
  channel at an average light (N.L 0.5) clamped as the game clamps, and the bake stores the scale to undo (`gain`).
  Right for these four fighters; a material that blends to a shadow colour would still be off.
- *Lighting difference at the hand-off.* The still uses the composite's studio light, the live model the game's menu
  light: the fade hides it but doesn't remove it. A composite preset per game matching its menu light (or the live
  model lit like the composite) would.
- *Materials*: metal and glossy parts only get the key's highlight (no environment reflection), emissives are drawn
  unlit by label (`glow.*`, `eye.gloss`), translucent hair cards and fringes are cut at 50% coverage in the data layers.
- *Smash 4*: Kirby's material colour (existing renderer gap). *SSB64*: faceted shading on unlit parts. *Melee/SSB64*:
  no expression control. *Ultimate*: the official renders' grading isn't reproduced (paler colours).
- Head finding on regions alone fails where a region's commonest zone lies (Cloud's shirt on head bones); the eyes fix
  it on Brawl, Smash 4 and Ultimate, Melee and SSB64 use zones by position, which hold.
- The app's screenshot session carries no room theme with costume rules, so the themed cells are shown on the sheets
  only (the live select screen picks them up from the room theme, as the 3D recolour does).

**Cost**
- Bake time (this Mac, the model import included, labels already cached): SSB64 0.22 s, Melee 0.25 s, Brawl 0.25 s,
  Smash 4 0.28 s, Ultimate 0.34 s per fighter costume (worst 0.47 s, Ultimate Cloud). AO is about half of it.
- Cache: 0.49 MB (SSB64) to 0.75 MB (Ultimate) per costume at 768 x 768, average 0.70 MB; the prototype's 33 bakes are
  25 MB.
- Run time: a cache read and upload is a few ms (two a frame at most); a composite is one full-screen pass at 768 x 768.
  GPU memory is the problem as built: about 10 MB per portrait (three layers kept for relighting plus the output with
  mipmaps).

## Recommendation

**Go, scoped**: adopt baked portraits as the one portrait system for SSB64 and Melee (better than their art), for every
theme costume and recoloured skin (exact, where recolor2d only approximates), for mod skins and fighters without art,
and as an option elsewhere. **Keep the official renders as the default for Smash 4 and Ultimate** (and Brawl's
hexagon) until poses are curated; the hand-off makes the 3D panel the place where the model shows at its best.
A wholesale replacement of Smash 4 and Ultimate art is **no-go** on looks today.

What a full rollout would cost:
- Bakes: about 210 vanilla fighters x 8 costumes, about 1,700 bakes x 0.3 s = 9 minutes and 1.2 GB of cache; the
  user's mod packs roughly double it. Better as an importer job (needs a GL context: the main thread within a frame
  budget, or a shared context) than the offline tool, so new costumes bake on demand.
- Run-time memory: composite once, keep only the output (and a 256 px cell crop), reload layers only for the hovered
  fighter's relight: about 2 MB per portrait.
- Curation: a pose, face and crop per fighter (win1's end is a good default; about one in four fighters needs an
  override). A "bake" tab in the portrait studio (pose scrubber, face picker, the four lights, live crop) would make it
  a few minutes per fighter.
- Rendering work for the remaining gaps: Smash 4's material colour, Melee/SSB64 expression textures for demos, an
  environment term for metals, a composite light per game to match the hand-off, optional per-theme lights.

## Decisions for the user

1. The scope above (baked for SSB64, Melee, theme costumes, skins and mods; official default for Smash 4 and Ultimate),
   or baked everywhere, or official everywhere with baked only for theme costumes.
2. Poses: accept win1's end as the default and curate exceptions, or curate every fighter.
3. Bake offline (portraitbake, as now) or on demand in the app (an importer job with a GL context).
4. Lights: one preset for all, or a preset per theme (the composite makes either free).
5. The 3D hand-off for Brawl, Smash 4 and Ultimate hexagons: keep (it's new behaviour: today those hexagons show the
   official render only), and whether the live model should be lit like the still.

## Follow-up: hand-picked poses and the live fighter (2026-10-03)

The user's decisions on the five questions above: baked portraits everywhere (every game), every fighter hand-picked,
baked offline, one light preset for now, the 3D hand-off kept. What was added for the hand-picking (FRONTEND §3.13
"The live fighter after the still", "The pose studio"):
- `data/css/portrait_bake.toml` grew the pose studio's keys: `still` (the prototype's `pose`), `camera` (an orbit: the
  bake's camera and the live panel's, so the hand-off is the same picture), `still_play`, `idle`, `select`,
  `select_frames`, `blend`, and `[global] spin`. The camera enters the bake's key only when set, so the prototype's
  bakes stay valid; the animation keys never do.
- The select screen's hexagon, every game: the still at once, the model asked for at once; once drawable it takes over at
  the still's exact pose and camera, plays the still's motion on, blends into idle; a press blends into the select
  motion and back; SSB64's turntable on request (`import/bakeseq.h`, `models.c` `seq_scene`).
- The pose studio (`--pose-studio`): browse and scrub any motion the engine can pose, set the still, face, idle, select
  and blends, orbit the camera, preview the cell and the hexagon as the select screen draws them, re-bake one fighter,
  save only the edited tables.
- Gaps: Brawl, Smash 4, Melee and SSB64 offer their demo motions only (the results' and select screen's: wait, selected,
  victories, lose, taunts), not every move; the live model is lit by the game's light and the still by the composite's
  (the fade hides the difference, the other agent's lighting work addresses it); a camera close enough to cut the
  fighter off cuts the still's silhouette box too (the hexagon shows what the bake saw).

## Rollout: everywhere, every fighter (2026-10-03)

The user's go: baked portraits everywhere (SSB64 to Ultimate and the mod packs' fighters; Smash Crusade has no models),
baked offline, one light for now, the hand-off kept; "if we can get Smash 4 and Ultimate to look a bit better". Sheets in
`/tmp/smashengine/bakeport2/` (before/after `sheets/ba_<game>.png`, the rosters `sheets/contact_<game>.png`, the select
screen `css/`).

**What was wrong in Smash 4 and Ultimate** (the renderer's, so matches change too):
- *Smash 4's Kirby brown*: his body's texture is a mauve (140, 92, 101); the game makes him pink with
  `NU_softLightingParams` (3.0, 0.3, 0.7), soft lighting that tints the ambient with the colour's own saturation pushed
  3x, stretches the lambert, and (his material's flags 0x..81....) brightens 1.5x. The renderer ignored the parameter.
  Now `mesh_gl.c soft_light` (claim sm4sh.model.soft-light): the tint, normalised to the colour's luminance, where the
  light doesn't reach, the stretched lambert, the brightening. Also `NU_aoMinGain` over the normal map's occlusion tints
  skin cavities warm (claim sm4sh.model.ao-min-gain; small).
- *Ultimate's skin pale*: the scattering colour (CustomVector11: Bowser (0.18, 0.045, 0), Kirby (0.2, 0.04, 0.04), Mario
  (0.25, 0.033, 0)) was an additive tint of the light; ssbh_wgpu blends the albedo itself toward it (linear) by PRM red x
  CustomVector30.x. Now so, before the recolour (claim ult.model.pbr).
- *The composite*: the prototype's per-channel shoulder (white at 2) desaturated every bright colour and pulled the mid
  tones down, and its studio light was flat (a grey ambient over everything).
- *The select screen's faded cells*: the baked cells had a transparent background, so the hexagon's light glass showed
  through every gap (Bowser's crop was mostly glass); and the composite's mipmaps were generated while its framebuffer was
  still bound. Cells now carry an opaque backdrop (the figure's own colours blurred and dimmed, lighter at the top) and
  composites are premultiplied with mipmaps made from an unbound target.

**The light** (`portrait`, the default; the prototype's studio, warm, rim and flat stay for `--portrait-light`): a key
from the upper left front (1.25), a cool fill from the right (0.2), a sky/ground ambient (0.30 / 0.10) times the baked
occlusion (0.75), a cool rim from the upper right behind, the highlight layer at 0.7; tone linear to 0.8 then a shoulder
on the brightest channel (hue and saturation kept). Per game a grade (`bakeport_light_game`), measured over every vanilla
fighter's costume 0 against its official render (`portraitbake --measure`, `tools/bakeport/calibrate.py`: OKLab
lightness and chroma of the opaque pixels) and set part of the way, by eye, since poses differ:

| Game | Saturation | Exposure | Residual (official / baked): chroma, lightness^3 |
|---|---|---|---|
| SSB64 | 1.00 | 1.00 | (no renders) |
| Melee | 1.10 | 1.00 | 1.19, 1.03 |
| Brawl | 0.95 | 0.80 | 0.95, 0.64 (Brawl's renders are darker and moodier; matching them dulled the cells) |
| Smash 4 | 1.10 | 1.00 | 1.06, 1.05 |
| Ultimate | 1.20 | 1.25 | 0.97, 1.05 |

The official renders still span more contrast (their 10th / 90th lightness percentiles 0.30 / 0.87 against 0.36 / 0.81
for Smash 4 and Ultimate): offline renders with GI and grading. Ultimate's Bowser is yellower than his render's orange;
Smash 4's Kirby deeper pink than his render; Melee's Mario's skin browner (its lit channels as captured).

**GPU memory** (`bakedart.c`): only composites stay. A shared scratch (the three layers and the full-size composite at
1152 x 1152: 22 MB) takes each bake read from the cache; the composite is downsampled into a 160 x 152 cell (0.13 MB with
mipmaps) for every cell shown and, for the players' hexagons, a 512 x 512 portrait (1.4 MB; at most 8 kept, least
recently shown out). The whole select screen (about 440 baked cells, 2 hexagons) holds about 60 MB of composites. A light
or theme change composites again from the cache, the old picture shown meanwhile, within 6 ms a frame.

**The batch** (`portraitbake --out DIR --all`): every fighter and costume of every game present, the library's 10 mod
packs included (433 fighters, 208 of them packs'; 4,985 bakes). On this Mac, after the frame change: 4,871 baked in
35 minutes (0.28 s each, 0.71 MB each), 4,930 in the cache in all, 3.3 GB (`<game>/bakeport/` in the import cache).
A second run checks everything in 5 minutes (mostly the one pack fighter whose model never loads, 30 s a costume) and
bakes nothing. The cache key folds in the game image, the pack's hash and slot, the pose and camera, the label taxonomy,
the quality and `BAKEPORT_VERSION` (3). Fallbacks: a fighter without the still's motion, or whose still ends out of sight
(Brawl's Meta Knight in his cape), is baked in its wait, else its first victory's end, else its select motion (293 bakes,
mostly packs'). Failures, 55, none fixable by a pose: Ultimate's three Miis (8 costumes each: their models don't load;
the Mii parts aren't imported), USP's Meiling (9: draws nothing), Brawl's Mr. Game & Watch costumes 1-3 (no costume
files: Brawl recolours him), the Meme pack's Madara (10: no demo motions at all) and Baphomet (9: its model never loads).

**Candidates for curation** (the automatic framing poor: the head crop misses or the cell mostly empty; the roster sheets
show the rest): Ultimate: Mr. Game & Watch (flat black), Olimar, Pichu, Meta Knight, Mewtwo, Isabelle, Little Mac, Pit,
Terry, Bayonetta, Banjo & Kazooie, Bowser (the prototype's crop override now misses), Byleth, Sephiroth and Hero (the
back or the hair of the head), Bandana Dee; Smash 4: Bowser Jr., Greninja, Little Mac, Lucario, Marth, Meta Knight, Mewtwo,
the Miis, Mr. Game & Watch, Olimar, Pit, Toon Link, Villager; Melee: Jigglypuff, Marth, Mr. Game & Watch, Pichu, Roy,
Young Link; Brawl: Ivysaur, Lucario, Lucas, Meta Knight, Olimar; and about fifty pack fighters (Remix's, ACE's, the Meme
and REX packs', USP's).

**The hexagon's frame** (the user's, during the rollout): see FRONTEND §3.13 "The hexagon's frame". Checked: the hexagon
inside its frame at any turn and stretch, the box's fill and rise for an automatic, a far and a close camera
(`uiart_bakeport`); at 2560 x 1440 the still half faded over the live model held at the still's pose shows no doubling in
Melee, Brawl, Smash 4 and Ultimate (`css/handoff_grid_still_vs_halffade.png`), and a select motion reaching past the old
box (Cloud's raised sword, Smash 4) stays whole inside the hexagon (`css/handoff_select_motion.png`). SSB64's faces double
at the hand-off (the eyes' and mouth's textures differ between the still and the live model; the silhouettes match): the
live panel's SSB64 face, not the frame.

**Left**: per-theme lights; the live model lit like the still (the hand-off fades between the composite's light and the
game's); an environment term for metals in the composite (metals show only what the capture's highlight layer caught);
SSB64's and Melee's expressions for the stills; the pose studio draws the premultiplied portraits through ImGui's straight
blend (slightly dark edges in its previews).

## Smash 4 under the studio light (2026-10-04)

Smash 4's highlight layer held the shader's whole gamma-space screen term (fresnel included), which washed its portraits
out under the composite's linear add; fixed in the capture (Smash 4's bakes re-key). Its textures are also darker by
design (the game's gamma-space lights clamp past 1): its [grade] wants about saturation 1.35, exposure 1.45. Details,
numbers and sheets: research/sm4sh/graphics.md "Smash 4's baked portraits under the studio light". `portraitbake --dump
--look FILE` (repeatable) dumps the composite under a look file as the app makes it (look.h css_look_bake_light, shared
with app/bakedart.c).

## Smash 4 and Ultimate against their renders (2026-11-30)

The goal: Smash 4's and Ultimate's baked portraits closer to their games' official renders (Smash 4's chr_13, Ultimate's
chara_3, read from the user's files at run time; never copied). Light and look only: the bakes' layers are unchanged.

**The sheet** (`tools/portraitlight.sh NAME=LOOK.toml ...`, Pillow and numpy): for each look file, the look studio's
lineup (stage 1, full portraits, the original twelve of every game on its neutral grey, controls hidden) and, for Smash 4
and Ultimate, each fighter's composite under that look (`portraitbake --dump-lean --look`, the app's arithmetic on the
CPU) beside its render, both cropped to their alpha and fitted to the same box (`tools/bakeport/lightsheet.py`). The
measures, on each picture's own mask: OKLab lightness (mean, spread, percentiles, highlight and shadow shares), chroma
overall and per lightness band, the main colour, the skin (skin hues on Mario, Link, Luigi, Ness and Falcon), the
silhouette's rim band. Poses differ, so per-fighter gaps are noisy; the decision measure is the **pooled distance** over
the twelve (the lightness and chroma distributions' 1-Wasserstein distances and the chroma per lightness band), with the
skin's hue and chroma beside it. `lineup_rows.txt` checks the other games' rows pixel for pixel against the first look.

**New terms** (look keys, `[grade]` per game, all identity by default; CPU composite and both GPU paths):
`outline`, `spec`, `ao` (x), `wrap` (+), `contrast` (a power on the luminance about mid grey 0.18, before the shoulder),
`sss` (skin regions: per-channel wrap 0.6 / 0.22 / 0.10, the occlusion softened), `skin` (skin regions: green and blue
absorbed 0.22 / 0.36 at the same luminance), `bounce` (the ambient tinted by the surface's own chroma: coloured
shadows). Bake-only: matches never read `[grade]`, so the match renderer is unchanged.

**Method**: one idea at a time on the sheet first (outline off, contrast, sss, spec, rim, bounce, AO, wrap,
saturation), then a coordinate search of the per-game keys (each key stepped up and down, the improving steps combined
and checked), then exposure set between the pooled and per-fighter measures by eye.

| idea | Smash 4 | Ultimate | kept? |
|---|---|---|---|
| outline off (the renders have none; their rim band is brighter than the interior, ours darker) | rim band gap 0.079 -> 0.052 | 0.067 -> 0.040 | Smash 4 yes; Ultimate no (the search put it back: the contrast reads better with it) |
| contrast 1.2 | pooled worse (too many bright pixels already) | highlight share 0.05 -> 0.10 (renders 0.14), spread 0.169 -> 0.189 (0.190) | Ultimate (1.166) |
| ao x1.3 (the renders' shadows are deeper: share of L < 0.3 0.079 against our 0.045) | yes | yes | both |
| fill and ambient down (Smash 4's light was flat: the shading spread inside the main colour 0.076 against 0.101) | fill 2.55 -> 1.82, ambient 1.55 -> 1.08 | n/a | Smash 4 |
| spec down (the baked highlight layer's broad sheens wash colours) | x0.67 | x0.30 | both |
| rim down | x0.625 | x0.625 | both |
| sss 0.4, skin (the baked skin is yellower: hue 66 / 63 against the renders' 56 / 58) | sss 0.4, skin 0.4: hue 66.1 -> 63.1 | skin 0.3: hue 63.4 -> 62.5 (more over-saturates, chroma 0.077 against 0.072) | both |
| wrap +0.15 | small gain | none | Smash 4 |
| bounce 0.15-0.6 (the renders' shadows keep their chroma: 0.049-0.051 against our 0.040) | raises the mid tones' chroma past the renders' too | same | dropped (0) |
| saturation | x1.07 (0.951 -> 1.018) | none | Smash 4 |
| exposure | 0.80 by the pooled measure, 0.88 chosen (per fighter the mean lightness fell to 0.594 against the renders' 0.627) | 1.183 -> 1.25 (the code's own grade) | both |

Result (the shipped look, `data/css/look.toml` `[grade]`), before -> after, renders in brackets:

| | pooled distance | per-fighter mean L / spread | skin hue / chroma |
|---|---|---|---|
| Smash 4 | 0.070 -> 0.051 | 0.636 / 0.188 -> 0.608 / 0.181 (0.627 / 0.189) | 66.1 / 0.080 -> 63.1 / 0.090 (56.5 / 0.087) |
| Ultimate | 0.055 -> 0.031 | 0.626 / 0.169 -> 0.625 / 0.191 (0.647 / 0.190) | 63.4 / 0.071 -> 62.5 / 0.077 (57.8 / 0.072) |

SSB64, Melee and Brawl: their lineup rows identical before and after (0.00% of pixels). With the look file empty, the GPU
composite against the parent commit's: 1 pixel of the 2560 x 1440 lineup by 1/255 (in a Smash 4 portrait: the shader's
new branch; the default path keeps its arithmetic), the CPU composite and the default light exactly (test `app_look`).
The bakes' layers and keys are unchanged (no version bump); `portraitbake --all --games sm4sh,ultimate` checked all 1,208
(626 baked that the cache lacked, 582 up to date, none failed, 431 s).

**Left**: the gaps the light can't close. Ultimate's Pikachu (and some yellows) stay pale: the albedo itself (the
game's look comes from its grading); a per-region colour fix, not the light. The renders' rim band stays brighter
(+0.005 / +0.024 against our -0.025 / -0.048): a front-facing fresnel light from the environment, which the rig's rim
(from behind, by the normal) doesn't give; an image-based or spherical-harmonic environment fill was not tried (the
hemisphere, key and fill already span the first order; the gain would be in a second-order term fitted to the renders,
which needs the renders' normals). The renders' highlight share (0.12-0.14 against 0.04-0.09): their glossy specular
(cap fabric, Pikachu's fur), where our highlight layer only holds the capture's highlight and lowering it measured
better. Eye highlights: the textures' own; not changed. Poses and framing differ from the renders (the pose studio's).

## The pop-out (2026-11-30)

The edge expansion (`expand`: a cell's hexagon with edges pushed out, the figure stretched into them) is replaced by a
**pop-out** picked on the model (FRONTEND §3.13 "The pop-out"): bones by name, each with its subtree, and recolour regions
added or removed on top. Why bones and not vertices or regions: a bone's subtree is a wide, stable piece (the head with its
hat and hair, a neck with the head on it) that holds across a game's costumes by name, where the skin studio's regions are
fragments and vertices are per model. The mask is depth-correct by construction: it is the front surface's skin per pixel, so
the parts behind the selected ones (Bowser's shell behind his head, Ridley's wings behind his neck) are never in it.

Design choices against the brief:
- The mask is **composite-time**, not a baked layer: the bake keeps the skin per pixel (the bone layer: a slot code per pixel,
  each slot's joints and weights, the joints' names and parents), and bakedart computes the mask from the spec. A selection
  edit in the pose studio shows at once with no re-bake, and the spec hash (the bake's key) is unchanged.
- The bone layer is an optional last section of the bake's payload, not a `BAKEPORT_VERSION` bump: every bake made before
  still reads (no pop-out: the fighter keeps its expansion), every build before reads the new bakes (it stops at the aux
  layer), so the shared import cache serves both. `portraitbake --rebuild` adds the layer.
- The capture is one more mesh capture mode (`MESH_CAPTURE_SLOT`: a flat varying of the palette slot and a per-draw tag),
  decoded on the CPU per game (`models_bake_slot`: SSB64's rigid slots, the RmSkin blends of Melee, Brawl and Ultimate,
  Smash 4's palette groups), so no per-game skinning was written twice. A triangle takes its provoking vertex's slot: the
  boundary inside a blended neck follows triangle edges, softened by the slot's weight share (eased), the 2 x 2 samples and
  the mask's feather.
- The cell's picture window grows to the mask's rect (at most 0.6 crops each way) and the pop-out is a second cell-sized
  picture; the select screen draws it past the cell's own art polygon, so any hexagon shape works.

Costs (not measured closely): the bone layer is one more deflated plane per bake (its codes are flat runs off the figure);
the mask is a few passes over the bake's pixels on the main thread per composite of a fighter with a pop-out (the cell cache
keeps the result, so a start with a warm cache does none). The re-bake of the 107 fighters (every costume): 133 Brawl, 288
Ultimate bakes at about 0.35 s each; SSB64, Melee and Smash 4's Bowser likewise; failures only Brawl's Mr. Game & Watch
costumes 1-3 (no costume files, as before).

### The pop-out's seeds (2026-11-30)

Every fighter with an `expand` (106: SSB64 11, Melee 25, Brawl 34, Ultimate 36) was scored by `portraitbake --popout-seed`
on costume 0 under the default lattice: T, the figure's pixels the expansion shows past the hexagon; per bone (an ancestor of a
joint T shows) its subtree's miss of T plus twice what it would add past the hexagon outside T; the best bone, and the best pair.
A best scoring at most 0.35 of T was seeded; the rest were drawn (`--popout-png`: the pop-out magenta, the hexagon red, the
expansion yellow) with the head bone instead (Ultimate `Head`, Brawl `HeadN`) or the best, and kept when the picture showed the
head (the score charges a head that stands past more of the hexagon than the expansion did, which is the point). The head-by-name
rule (`sk_zone_of_bone`) was no help: it finds eye and mouth bones first. Every seed's line says it was seeded; its `expand`
stays as the fallback (a bake without the bone layer).

- Seeded: SSB64 9, Melee 25, Brawl 33, Ultimate 36, and Smash 4's Bowser (`HeadN`, new: Smash 4 had no expansions).
- Kept on expand: SSB64 Jigglypuff (the expansion shows nothing past the hexagon), SSB64 Samus (no single joint stands for
  it), Brawl Kirby (no head bone; his best a shoulder).
- To check (seeded, but the whole body or more than the head): SSB64 Kirby and Yoshi and Melee Pichu (the root: the figure
  unclipped wherever it lies past the hexagon), Melee Samus (head and arm cannon side), Brawl Mario (`BustN`), Falco, Sonic,
  Toon Link, Yoshi (`WaistN`), Meta Knight (cape), Wario (`LShoulderN`), Ultimate Dr. Mario and Samus (`Waist`), Yoshi
  (`Bust`), Meta Knight (`ClavicleL` + `LegL`), and the pairs with an arm (Ultimate Mario, Fox, Captain Falcon, Young Link;
  Melee Mario, Dr. Mario, Ganondorf, Link, Sheik, Yoshi, Young Link).


### The pop-out's seams, the ring, the expansion off, the level framing (2026-12-01)

- **The flicker at the pop-out's edges**: holes, not z-fighting. `draw_pop` cut each piece out of the picture's rect on its own
  (past edge k and not past edge k + 1, two half-plane clips), so a piece's corner lay in the middle of its neighbour's edge and
  the intersection points were computed twice from different segments. The rasterizer left single pixels uncovered at those
  T-junctions (the background through Melee Bowser's horn in one frame of three), and they moved as the wave and the lens moved
  the cell. `bake_pop_pieces` now builds the pieces from shared points: each polygon vertex's ray from the centre out to the
  rect is computed once and used by both pieces beside it, the rect's corners and the polygon's vertices are the same floats
  in every piece and in the art's own fan, so the tiling is watertight (uiart_bakeport checks the areas sum to the rect's and
  neighbours share their points bit for bit, both windings, a plain and a subdivided hexagon).
- **The ring**: the frame's 2D vertices measured by writer (`ring_report`, docs/sdl_gpu_port.md). All five games under a lens
  at 3840x2160: 2.57 MB before (ui_render 1.14 MB: the outline fade cut every cell's outline in eight per edge, so a lens's
  24-point cell took 192 segments; the portraits 0.79 MB, the pop-out's ~20 pieces a cell 0.35 MB of it), 1.42 MB after (the
  outline cut only where it crosses the ramp's start, exact for a ramp linear in y; the pop-out's pieces only over the mask's
  rect, fanned from a vertex: 117 KB for Ultimate's 36 pop-outs against 351 KB). The 8 MB the user hit "when zoomed in" was not
  reproduced headless (the worst measured, Ultimate alone under a lens, 2.85 MB before); the warning now names the writers.
- **The expansion off** and **the level layout's framing**: FRONTEND §3.13.

## Light arrangements and the face's softening (2026-12-22)

The player's round: "what's the lighting setup currently? experiment with something like a second fill light and/or try
different lighting arrangements for each game", and for Ultimate's humanoid faces "harsh black shadows". Composite-time
only: the bakes are unchanged, every new term is off by default (look keys below), `NETPLAY_BUILD_ID` unchanged.

**The setup as it stands** (the `portrait` preset, `bakeport_light_preset`, under the look's `[bake]` and `[grade]`):
a key from the upper left front (1.29, 1.25, 1.19), a cool fill from the right at about level (0.20, 0.21, 0.23), a
sky/ground ambient by the normal's up-ness (0.30 / 0.10) times the baked occlusion (weight 0.75; the diffuse lights get
half that weight), a cool rim from the upper right behind (0.55, power 3), the highlight layer at 0.7, wrap 0.25,
exposure 1, a tone linear to 0.8 then a shoulder on the brightest channel. The skin terms (`sss`: red wraps further on
skin regions; `skin`: green and blue absorbed at the same luminance; `bounce`: coloured ambient) are 0 in the preset. The
player's look file at the time multiplied the ambient by 2.5, the occlusion's weight by 1.5 and the rim by 0.3, added a
full outline, and per game: Brawl key x0.58 and ambient x0.24 (mostly key-lit, the darkest ambient of the five), Smash 4
key x3, fill x1.8, occlusion x1.3, wrap +0.15, sss 0.4, skin 0.4, exposure 0.88, no outline; Ultimate occlusion x1.3,
contrast 1.166, skin 0.3, exposure 1.25, spec x0.3.

**Why Ultimate's faces had black shadows.** Under that look the occlusion's weight is 0.75 x 1.5 x 1.3 = 1.46 on Smash 4
and Ultimate: past 1, an occluded pixel's ambient goes to zero at a baked occlusion of 0.32 and negative below it (it
subtracts light), and with the ambient now the larger share of the light (0.76 against the key's 1.29) the hair fringe's,
the brow's and the nose's occlusion become black bands; the contrast 1.166 deepens them, and the weak fill (0.2) leaves the
key's terminator side dark. The normal maps are not the cause (the faces' normals are smooth; checked on the face crops).

**The new terms** (`BakeLight`, `bakeport_composite`, `app/bakedart.c`'s shader for both GPU backends):
- *A second fill*: `[bake] fill2` (x the preset's fill colour; 0 none), its direction `fill2_x`, `fill2_y`, `fill2_z`
  (default low and in front: a bounce card under the camera; a negative z puts it behind as a kicker), `[grade] fill2`
  per game. Diffuse, the rig's wrap, the occlusion's half weight like the key and fill.
- *The face's softening*: `[grade] face` per game (0 off, 1 full), on skin-labelled regions near the bake's head (its head
  rect grown by a quarter of its size, faded out over a third more: `bakeport_face_box`), so a skin-labelled body
  (Bowser's scales) keeps its light. The occlusion's weight is held at 1 and halved, and the light on the skin is
  compressed toward the rig's half-lit level, `mid x (light / mid)^(1 - 0.5 face)`: the shadows lift and the highlights
  calm at once (Smash 4's x3 key blows out Peach's and Wii Fit Trainer's skin; the compression gives them form back).
  A first try (more wrap and a flat lift on skin) only lifted, and Smash 4's skin got flatter; replaced.

**Arrangements tried** (each on top of the player's look; grids per game in the capture folder): a second fill low in
front (1.5), a second fill low on the left (1.5), a brighter softer fill (fill x2.2, wrap +0.15), a three-point with a
kicker (the second fill x3 from behind on the left, rim x0.5/0.3), a softbox (key x0.8, fill x1.8, wrap +0.3, occlusion
x1.1/1.5, exposure x1.08). The per-game match to each game's menu light is the existing `game` preset (GPU only, needs
the reference stages), not drawn by the CPU tool. Differences between the arrangements are modest in the cell crop;
the face softening is the one that answers the faces.

Tool: `portraitbake --dump-lean --look-crops --look A.toml ...` writes each look's cell at 3x and the head close-up;
`tools/bakeport/lightgrid.py` lays them out as rows by columns.


### Per-fighter fixes from the 2026-12-22 playtest (PORTRAIT-FIX)

Each at its cause; the posing versions in `bakeport_key` were bumped (SSB64 4, Melee 4, Brawl 3, Smash 4 3), so the caches rebake.

- **SSB64 Pikachu's harsh limbs**: his draws are all lit (`RM_LIT`, the normal in the vertex colour), and his limbs carry one
  authored normal per face, so each face was lit flat and the facets read as hard shadows. Flipping the normals toward the eye did
  nothing (they were not backwards). The bake now smooths the normal layer for SSB64 (`smooth_flat_normals`): an edge-aware
  blur in image space, which only averages a neighbour within 75 degrees whose eye position lies on the same surface (its distance
  under a few pixels' worth at that depth), so silhouettes and creases stay. Left: the dark wedge under his chin is recessed
  geometry, darkened by the look's AO and outline.
- **Melee Donkey Kong's shiny fur**: the highlight layer (the GX specular channel) on his `body.fur` regions is scaled by 0.2
  (`kHlScale` in portraitbake.c, which also keeps Peach's skin at 0.25), so the fur keeps a trace of sheen and loses the plastic
  shine on the head and shoulders. The rim's breadth is the player's look.
- **Brawl Jigglypuff, dull and flat**: her body's TEV program never reads colour channel 1, so the highlight layer was empty.
  The table adds a broad gloss on `body.fur` (0.8 times the albedo's luminance times (N.H)^14, H the key's half vector in eye
  space). Most of the flatness is Brawl's grade in the look (a low key and ambient), shared with every Brawl fighter, which
  is the light presets' work.
- **Smash 4 Zero Suit Samus's ponytail**: her swing bones `SWG_shipo*` are keyed in her motions with values that are no pose
  (claim `sm4sh.model.swing-ponytail`), so the ponytail stood out sideways in every pose. Those bones are kept at the
  skeleton's rest for her (`kSwingRest`, sm4sh_model.c). Resetting every fighter's swing bones opened Peach's and Zelda's skirts,
  so the reset is per fighter. A bake of all 58 Smash 4 fighters changed her alone. The small black dash beside her in every
  pose was two pieces of her Paralyzer (on joints cylinderLN / RN, which her skeleton lists before their parents): chained in
  index order they kept the bind pose's place. Fixed by chaining parents first (`anim_joint_order`, claim
  `sm4sh.model.joint-order`; posing version Smash 4 4), which also moved a floating grey piece off her in matches.
- **Smash 4 Mr. Game & Watch's nose**: his model has the open-mouthed head and nose (`HeadM`, `NoseM`) and the closed ones
  (`HeadBM`, `NoseM2`), and no visibility animation picks one, so both drew and the nose doubled. The closed pair is hidden by
  name (`kHide`); the open profile is the one his renders show.
- **Smash 4 Sonic's emerald**: his win2 game script makes article 2 and sets its action; the article is the Chaos Emerald,
  whose own clips `win2` and `win2wait` hold it over his raised hand from his origin (claim `sm4sh.model.pose-articles`).
  `bake_draw` draws the articles a pose holds (`kSm4shPoseArticles`, models.c), so the still and the live 3D panel both show it.
- **Smash 4 Olimar's dim face**: his helmet is two glass shells; the outer one is additive (source alpha onto one). The
  capture layers took an additive draw as an ordinary blend: in the albedo a dark shell (the glass's look is its highlight,
  which the albedo has none of) with full coverage, and in the normal, position and region layers its surface replaced the
  face's, so the face was lit and occluded as the shell. An additive draw now has no surface in the data layers, and in the
  albedo its coverage is its brightness (`mesh_draw_additive`, mesh_priv.h; both backends): a glow over nothing keeps its
  colour, a dark glass adds next to nothing. The inner shell (an ordinary blend at a quarter alpha) stays as the visible glass.

### The final CSS notes' models (CSS-MODELS, 2026-12-22)

Posing versions bumped in `bakeport_key`: **Smash 4 5, Ultimate 3** (those games' bakes are redone). Brawl's change is the live panel's light
only (no bake).

- **Smash 4 Toon Link's missing object**: his win2 (the still's win2_wait) makes article 8, the pig, which he holds over his head, and puts
  his sword and shield on his back (Model_Changer 0 1, 1 1). Neither was drawn: the bake held the sword in his hand, its blade pointing
  away from the camera, and no pig. `kSm4shPoseArticles` (models.c) now lists the articles of every Smash 4 victory whose weapon folder has
  that victory's clip (claim `sm4sh.model.pose-articles-victories`: Toon Link's pig and Wind Waker, Bowser Jr.'s kart, Ryu's sack, ...),
  and a pose's Model_Changer states come from the victory index (`ModelsFxHooks.parts`, vicfx.c `hook_parts`) into the changer table
  (`kSm4shChangers`, Toon Link's sword and shield added: claim `sm4sh.toonlink.model-changer`). Both are in `bake_draw`, so the still and
  the live panel agree. Of 20 Smash 4 fighters baked with and without, Toon Link, Bowser Jr. (out of the Clown Car into his kart in
  win2_wait) and Meta Knight (his mantle) changed; Olimar's own win Pikmin are left out (his spec's props stand for them).
- **Smash 4 Wario's bike**: it is the spec's prop (`props` under `[sm4sh.wario]` in data/css/portrait_bake.toml), which his Smash 4 still
  (win1_wait) doesn't have; the line is to be removed (a patch for the player's file, `portrait_bake_wario.patch` in the captures).
- **Smash 4 Olimar's Pikmin on the live panel**: the spec's props were drawn by the bake only. The live panel now draws them too
  (models.c `seq_props`), placed by the still's pose as the bake places them and turned with the panel's spin. The still's measure is a GPU
  fit with read-backs, which can't run inside the frame's pass: the sequence asks for it and `models_seq_props_pump` makes it between frames
  (models_pump; a capture's frame loop with --wait-portraits). Every fighter with `props` gets them in the live panel (Brawl's Wario his bike).
- **Ultimate Wario's bike**: his win_2 sits him on the bike, an article laid out by its clips; the still leaves laid-out objects out, so he sat
  on nothing and the spec's prop bike stood beside him. A ridden vehicle is now part of the figure (`ult_prop_ridden`: kept in the still,
  drawn with the body in the live panel; claim `ult.model.ridden-article`). The spec's prop bike under `[ultimate.wario]` then doubles it and
  is removed by the same patch.
- **Brawl Pikachu overexposed in the live panel**: Brawl's stand-in light already sums to 1 on a lit face (0.55 + 0.45) and its colour channel
  clamps there; the select screen's lift (key x1.4, ambient +0.32) only flattened the lit side and washed the bright bodies out (Pikachu flat
  yellow, Kirby white). Brawl's lift is now the shadow side's alone (key x1, ambient +0.12; `preview_lift`).
- **Ultimate Pokemon Trainer couldn't be re-baked**: the pose studio writes `expand = []` for an expansion cleared to zero (here Pyra's), and
  the parser refused an empty list, so the working spec failed and every re-bake with it ("line 1994: malformed" in the studio's bake log).
  The parser now takes the empty list (no expansion, overriding an inherited one); test `uiart_bakeport` expand_empty.

### Mr. Game & Watch's colours (SKIN-GW, 2026-12-22)

- **Brawl's costumes 1-3 failed ("no costume file")**: his select screen lists six colours (files 0, 1, 4, 3, 2, 5) and only
  FitGameWatch00 exists. Each colour is the frame of that file's CLR0 FitGameWatchColorAnim numbered as the colour's file (claim
  `brawl.gnw.colours`): the loader reads file 00 and imports at that frame, and his props (pan, food, hammer, Judge's panel) take the
  owner's frame through the article model's group bits. Dolphin frames of the six colours and of the Chef agree with ours (the match, the
  bake, the HUD). The match and the select screen cycle four Brawl costumes for every fighter (fsession `vanilla_costumes`), so his
  green (file 2) and cyan (file 5) are not reachable yet.
- **Melee, Smash 4 and Ultimate** already loaded every colour (Melee: `ftGameWatchAttributes` x4 diffuse; Smash 4 and Ultimate: a model
  folder per costume, the props' too), and the matches agree with the game frames (Melee) and the official renders (Smash 4, Ultimate).
- **Shaded grey in every game's portrait**: the games draw him unlit, but the portrait light shaded his flat body (Melee's torso and
  arms came out grey, every colour dimmed). `BakeSpec.unlit` (set from his id; in the spec hash, so only his keys change) marks every
  region `BAKE_RF_UNLIT`: the cell is the costume's flat colour with its outline, as the `gamelit` dump shows.
- Captures: the cache's `SKIN-GW/` folder (game_brawl, game_melee, app, bake_*).
