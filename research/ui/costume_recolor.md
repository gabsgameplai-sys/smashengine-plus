# Generated costume colours — notes for later (2026-09-30)

> Removed on release, still on master: mod packs, Smash Crusade (SSBC) and developer-mode streaming are described below as they were; see "Release branch" in DESIGN.md.

Goal: a menu theme (say pink) brings a matching costume for every fighter, generated where the game has
none, learned from the palette swaps the developers and modders already made.

**Now partly in the engine (2026-10-02).** The render path (mask from swaps, k-means groups, A2) is ported to C as
`engine/frontend/import/recolor2d.[ch]` and draws the theme costume's 2D art on the select screen (FRONTEND §3.18
"The theme costume in 2D"): renders and the portrait cells cropped from them, cached per colour in the import cache.
Differences from the prototype: deterministic farthest-first k-means seeds on a strided sample, centres within 0.05
in every swap merged, a fallback tint for fighters with no swaps (skin-like tones kept), the theme rule's colour as the
target (its hue; the scheme B and the texture transfer stay here). The 3D models use the texture labels and the
themes' rules instead (FRONTEND §3.18), so the texture half of this prototype is superseded.

## Where it is
- `tools/cssmock/portraits/recolor_proto.py` — renders (Ultimate chara_3, decoded to straight sRGB in
  `/tmp/smashengine/cssmock/portraits/raw`). `--fighters a,b` writes per-fighter sheets (costume 0, mask,
  real alts, A, A2, B); `--grid 350,200` every fighter in A2 at those hues. Needs numpy + Pillow (a venv:
  `python3 -m venv /tmp/smashengine/cssmock/venv && .../pip install numpy pillow`).
- `tools/cssmock/portraits/recolor_tex.py TEX_DIR fighters` — the same on the in-game model textures, from
  `ultmodeltool --png TEX_DIR --costumes --fighter F` (needs `ULTX` pointing at the main checkout's
  `tools/import/ultimate/target/release/ultx`).
- Output under `/tmp/smashengine/cssmock/recolor/` (purged with /tmp; rerun to see it).

## Method
1. Palette swaps: costumes on costume 0's canvas whose silhouette matches it (IoU > 0.9). Remodels,
   Koopalings and Alph, other canvas sizes drop out.
2. Recolourable mask: pixels whose OKLab colour changes in at least two swaps. Gets fur/body right
   (Pokémon, Donkey Kong, Kirby) and leaves out one-off exotic skins (Toon Link, Dark Pit), eyes, faces.
3. Colour groups: k-means (4) on each pixel's a, b across all swaps, so parts that change together group.
4. Recolour in OKLab, keeping each pixel's lightness and its offset from its group (texture, shading).

Ways to choose the new colours:
- A — rotate the whole palette so the main group lands on the target hue; neutrals kept.
- A2 (best) — main group to the target; a group in its family (within 30°) moves with it; one already
  analogous / complementary / split-complementary keeps its hue; others move the short way to the
  nearest such hue. Mario: pink cap, purple overalls.
- B — learned schemes (median colours of real alts near the hue): worse, collapses to one dusty colour.
  Would need groups by role (main, accent, trim), not by area. Colour theory wins for now.

Textures: decide on the render, then transfer. Each texture group takes the move (hue rotation, chroma
scale) of the render group whose colours across the costumes ("signature") it follows (within 0.06 in
a, b). Only textures that vary across costumes are touched (Mario: the colour map; eyes, skin, normals
shared). Parts that follow nothing recoloured stay (Samus's emissives, Bowser's shell).

## Known problems
- Steve: alts are other characters on the same blocky model, pass the alignment test, so skin is masked.
  Needs a stricter swap test (e.g. most of the silhouette's pixels must keep their lightness).
- Toon Link's hair is in the mask (two alts change it).
- Mostly black fighters (Cloud, Joker, Snake) barely change; little chroma to move.
- One part split across two texture groups that match different render groups recolours in stripes
  (Mario's cap pink/orange). Fix: merge texture groups with near signatures before matching, or label
  pixels by part rather than k-means group.
- Fighters with one costume (many mod characters) have no swaps to learn a mask from.
- No way yet to see a recoloured model: the engine would need replacement textures (an ARCropolis
  overlay with a nutexb encoder, or a debug hook in the model loader).

## Next
Fix the stripes, a stricter swap test, then a viewer; then the mod sources (USP, REX, SSBC) and a
"theme" hook in the CSS mockup (the portraits recoloured with the menu).
