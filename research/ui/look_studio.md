# The select screen's look: the pipeline, its knobs, and the look studio (2026-10-03)

> Removed on release, still on master: mod packs, Smash Crusade (SSBC) and developer-mode streaming are described below as they were; see "Release branch" in DESIGN.md.

The user's question: "there's a lot going on in our post processing on the css and lighting of models, it's kind of hard
to fathom." This note lists every step between a fighter's model and the select screen's pixels, every knob on the way
and where it lived, and what the look studio (`smashengine --look-studio`, FRONTEND §3.13 "The look studio") and the look
file (`data/css/look.toml`, `engine/frontend/app/css/look.h`) now expose. Presentation only: nothing here is synced,
`NETPLAY_BUILD_ID` is unchanged.

## The pipeline, in order

```
 OFFLINE (portraitbake; a re-bake: the pose studio)
 ─────────────────────────────────────────────────────────────────────────────────────────────────────────────────
 model + pose/face/camera (data/css/portrait_bake.toml) ──► bake layers in the import cache (1152², 2x2 SS):
     albedo (lights out; GC/Wii gain) · normal + AO · region ids · specular · depth           [import/bakeport.c]

 COMPOSITE (app/bakedart.c, a GPU pass per portrait, only when the light / theme / look changes)
 ─────────────────────────────────────────────────────────────────────────────────────────────────────────────────
 1 recolour per region (the room theme's [[costume]] rules)                                       theme.toml
 2 albedo → linear × gain
 3 light preset: key · fill · sky/ground ambient · rim · wrap · AO · spec · outline · exposure ·
   saturation · knee                                       --portrait-light / settings · bakeport.c presets
 4 per-game grade: saturation × [1, 1.1, .95, 1.1, 1.2], exposure × [1, 1, .8, 1, 1.25]
                                                           bakeport.c kBakeGameSat/Exp  ►LOOK [grade]
 5 the look's factors on the preset                        (new)                        ►LOOK [bake]
 6 lit (unlit regions: glow, eyes skip it) · depth outline · tone: exposure → saturation about luma →
   knee shoulder to white → sRGB, premultiplied
 7 downsample: the cell crop (portrait_bake.toml anchor/zoom) → 160×152 cell, OVER its own backdrop
   (the figure's colours blurred: × 0.78 at the top − 0.30 toward the bottom + 0.05)
                                                           bakedart.c kDownGLSL         ►LOOK [tile] backdrop*
   and the whole bake → 512² full portrait (the players' hexagons), no backdrop

 THE SELECT SCREEN (app/css/cssview.c + draw.c + text.c, every frame)
 ─────────────────────────────────────────────────────────────────────────────────────────────────────────────────
 8 background: bg_render(.bgp: palette, composition, fractal flames, post: exposure, bloom, glow,
   vignette, grain) or the theme's image / video                 data/css/bg/*.bgp, theme   (studio: preset +
                                                                                             a few params, live)
 9 the background blurred to an eighth (for the rim light) when the composite's rim > 0
10 per cell (the lattice, lenses and waves are synced / the background's):
   a slice tint (the game's hue × slice_tint)                   style.txt / CssStyle  ►LOOK [tile] slice_tint
   b fill under the art (new, off)                                                    ►LOOK [tile] fill_*
   c border: width, alpha empty → landed, colour fg             style.txt, .bgp fg    ►LOOK [tile] outline*, border_*
   d the art clipped to the hexagon (0.9 inset), 1.9 R tall     cssview.c             ►LOOK [tile] art_zoom
   e THE COMPOSITE SHADER (draw.c kPortraitGLSL), in this order:
       unpremultiply → levels (black, white, gamma) → brightness, contrast about mid grey →
       grade onto the palette's tritone (dark = the palette's darkest, mid = accent, bright = brightest;
       half the art's own colour kept) → duotone (not where a lens / a player brings colour back) →
       inner shadow (inside the silhouette's edge and the cell's; strength, depth px, tint toward dark) →
       rim from the blurred background behind (hue of the background, brighter where it is bright) →
       premultiplied over                                       .bgp comp_* (defaults:  ►LOOK [composite]
                                                                bg_params_default)
   f glass sheen over the art (new, off)                                              ►LOOK [tile] glass
   g the name: body font (Rajdhani; Orbitron by the CSS panel), 0.2 R × name_scale, fg at 0.9,
     over a shadow of 4 diagonal copies in paper at 0.8, 0.09 × cap height apart; blend mode (new)
                                                                cssview.c, style.txt  ►LOOK [name]
11 game labels, lock / hover outlines (player colours), the players' hexagons: glow 0.18, paper fill
   0.8, outline 3 px; their still drawn plain (no grade: the live 3D model takes over with its own
   light), names, statuses, swatches                            cssview.c             ►LOOK [panel]
12 the Random button: paper fill 0.82, the theme's art plain     cssview.c             ►LOOK [panel] random_fill
13 the rules bar, the cursors
```

Synced, so not in the look: the lattice (cell aspect, sizes, placement), the lens (×1.6, radius 4 cells, lean 0.4),
the hover rule (`ui/csslattice.h`). The transitions' and lenses' easing stay in the style (`data/css/style.txt`, the
F3 inspector's CSS panel).

## The knobs and where they lived

| look key | stage | what it does | default (today's) | lived in |
|---|---|---|---|---|
| bake.key / fill / ambient / rim | composite (bake) | × the preset's key, fill, sky+ground, rim colour | 1 | bakeport.c presets |
| bake.rim_power, ao, spec, exposure, saturation | composite | × the preset's | 1 | bakeport.c presets |
| bake.wrap, outline, knee | composite | + the preset's (knee only on presets with one, kept in 0.05..0.99) | 0 | bakeport.c presets |
| grade.saturation, grade.exposure | composite | per game × (presets with a knee) | 1 1.1 .95 1.1 1.2 / 1 1 .8 1 1.25 | bakeport.c `bakeport_light_game` |
| grade.key, fill, ambient, rim | composite | per game × the preset's (after [bake]) | 1 | (the studio rig per game) |
| grade.outline, spec, ao / wrap | composite | per game × the outline, the highlight layer, the occlusion / + the wrap | 1 / 0 | new (2026-11-30, baked_portraits.md "Smash 4 and Ultimate against their renders") |
| grade.contrast | composite | per game: the luminance's contrast about mid grey (0.18 linear), a power before the shoulder (presets with a knee) | 1 (off) | new (2026-11-30) |
| grade.sss, skin | composite | per game, skin regions only: red wraps further round the terminator (softer occlusion); green and blue absorbed at the same luminance | 0 (off) | new (2026-11-30) |
| grade.bounce | composite | per game: the ambient tinted by the surface's own colour (coloured shadows) | 0 (off) | new (2026-11-30) |
| tile.backdrop, backdrop_dim, _fall, _lift | composite (cell) | the cell's own backdrop: amount (0 = the figure on a transparent cell), brightness, darkening down, grey lift | 1, .78, .30, .05 | bakedart.c downsample shader |
| composite.black, white, gamma, brightness, contrast | screen | levels, then brightness / contrast | the preset's comp_* (0, 1, 1, 0, 1) | .bgp `comp_*` |
| composite.grade, duotone | screen | onto the palette's tritone; duotone outside the lens | the preset's (.2, 0) | .bgp |
| composite.rim | screen | rim lit by the blurred background | the preset's (.8) | .bgp |
| composite.inner_shadow, _size, _tint | screen | strength, depth (px at 1080 lines), black → shadow colour | the preset's (.6, 12, .5) | .bgp |
| composite.inner_shadow_color, tone_dark / mid / bright | screen | the shadow's colour, the tritone | the palette's darkest / accent / brightest | derived in cssview.c |
| tile.gap, outline, empty_outline, outline_dim, outline_lit, slice_tint | screen | the hexagon's inset, border widths and alphas, per-game tint | the style's (.93, 2, 1.5, .22, .7, .12) | style.txt / CssStyle |
| tile.border_color, border_alpha | screen | the border's colour and × alpha | fg, 1 | cssview.c (fg) |
| tile.fill_color, fill_alpha | screen | a fill under the art | paper, 0 (off) | new |
| tile.art_zoom, glass | screen | the art's size in the hexagon; a sheen over the top | 1, 0 (off) | cssview.c 1.9 R; new |
| name.size, font, color, alpha | screen | the cell names | style's 1, body, fg, .9 | style.txt, cssview.c |
| name.blend | screen | normal, add, multiply, screen, overlay, soft_light, difference (the ink; the shadow stays normal) | normal | new (text.c) |
| name.shadow_color, shadow_alpha, shadow_offset, shadow_ring, show | screen | the shadow copies (none / four diagonal / eight), names on or off | paper, .8, .09, four, on | cssview.c |
| panel.fill, outline, glow, random_fill | screen | the players' hexagons and the Random button | .8, 3, .18, .82 | cssview.c |

Not in the look file (other homes, unchanged): the light preset itself (settings `css.portrait_light`,
`--portrait-light`), the portrait style (baked / official), the pose, camera and crop (`portrait_bake.toml`, the pose
studio; `portraits.toml`, the portrait studio), the background preset and its own parameters (`.bgp`; the theme picks
the preset), the theme's costume rules and Random art, the live 3D model's light (`models.c`).

## The look file

`data/css/look.toml`, read at start (`--look FILE` for another), written by the studio's save. Sparse: a key left out
keeps today's value, so the shipped file (the header alone) and a missing one are today's look exactly. Tables
`[bake] [grade] [composite] [tile] [name] [panel]`; numbers, `"#rrggbb"` colours (or `[r, g, b]`), quoted names for the
font / blend / shadow ring / show, `[ssb64, melee, brawl, sm4sh, ultimate]` for the grade. Unknown keys and bad values
are reported and skipped, the rest applies. A save writes the header and only the set keys, group by group, each
float in its shortest exact form (a round trip is byte-exact: test `app_look`).

```toml
[composite]
inner_shadow = 0.35
inner_shadow_color = "#1a0830"

[tile]
backdrop = 0          # the baked cells without their own backdrop: the slice tint / fill show round the figure
fill_alpha = 0.6

[name]
blend = "screen"
color = "#ffe08a"
```

## The game look (2026-10-03)

The user: "a bunch of sliders to control the look of each game in the looks studio for me to experiment in, with the looks
carrying both to the portrait renders and in-game; let's not care about the studio lighting for now." So each game has
its own look (`engine/render/meshlook.[ch]`), saved in the same file as `[game.ssb64] [game.melee] [game.brawl]
[game.sm4sh] [game.ultimate]` tables, applied to that game's fighters in every match and to its portraits, which are now
lit the way its match lights them.

**The keys** (per game; defaults change nothing):

| key | default | range | games | match (where) | portraits (game-lit) |
|---|---|---|---|---|---|
| exposure | 1 | .25..4 | all | x linear light, last (mesh_gl.c `lk_grade`) | the same function, last |
| contrast | 1 | 0..2 | all | about mid grey, last | same |
| gamma | 1 | .3..3 | all | > 1 lifts the mid tones | same |
| saturation | 1 | 0..2.5 | all | x OKLab chroma | same |
| temperature, tint | 0 | -1..1 | all | white balance gains (amber/blue, magenta/green) at the same luminance | same |
| black, white | 0, 1 | | all | input levels | same |
| key | 1 | 0..3 | all | x the view's directional lights (SSB64's one light, GX channel lights, light.bin's, LightChr): `models.c look_lights` | x the reference lights |
| ambient, ambient_color | 1, white | 0..3 | all | x the channel ambient, Smash 4's sky/ground hemisphere, Ultimate's probe harmonics | same |
| rim, rim_color | 1, white | 0..4 | Smash 4, Ultimate | x Smash 4's fresnel hemisphere, Ultimate's scene rim (and the stand-in rim) | x the composite's fresnel / rim |
| spec | 1 | 0..4 | Melee..Ultimate | x GX specular-only lights; x the per-pixel GGX and reflection | x the bake's highlight layer |
| ao | 1 | 0..2 | Smash 4, Ultimate | x how far the occlusion (PRM, maps) darkens | x the baked AO (at half the strength: the games have no geometric AO) |
| wrap | 0 | -.5..1 | all | + the diffuse wrap: per pixel (Smash 4, Ultimate) and in the GX/N64 vertex light | same |
| lut, lut_gain | 1, 1 | 0..1, .5..2 | Ultimate | the stage LUT's strength (0 off), a gain before it | the reference stage's LUT, the same |
| time | -1 | -1..7200 | Smash 4 | light.bin's tick: -1 the match's, else fixed (dawn at 0, day ~2400, sunset ~3600 on Battlefield) | -1: tick 400 (a match's start, as the emulator references); else that tick (96 samples of the cycle) |

The grade and the per-pixel factors are shader uniforms (`mesh_set_look`, set around each game's fighters in
`draw_fighters_all`, off otherwise: the shader's branch is skipped and the pixels are today's). Key and ambient scale the
view's light colours on the CPU. Not done (not cheap in a per-draw pass): an outline / edge darkening and bloom in the
match; the stage and effects aren't graded by the game look (only its fighters, and their articles and items).

**Game-lit portraits** (`--portrait-light game`, the default now; `portrait` is the studio rig, kept): no re-bake. The
composite (`bakedart.c game_lit`) relights the cached layers with the game's reference light (`models.c
models_game_light`: the view `models_draw_world_*` gives the game's fighters on Battlefield, Dream Land for SSB64, from
the stage's own data: Dream Land's light angles, Melee's map_plit, Brawl's scene light set 20, Smash 4's light.bin set 0
and hemispheres, Ultimate's LightChr, probes, rim and LUT, with the stage gains; built once by loading the stage, then
read from the import cache, `<game>/gamelight/<stage>`), turned into the bake's eye space, through the game's model:
SSB64 and GameCube/Wii the channel `clamp(ambient + sum light x N.L)` times the albedo (the bake's GC/Wii gain in; Brawl
clamps at 2: its materials double channel 0), Smash 4 in gamma space with the hemisphere and a mid fresnel, Ultimate in
linear light with the harmonics, LightChr, the rim and the LUT; then the look's grade. A slider re-composites only that
game's portraits. Until the stage's light arrives, the game's stand-in light. Limits: materials' own parameters aren't in
the bake (a white material colour, a mid fresnel and rim; Melee's material ambient), GX lights are evaluated per pixel
(the game per vertex), point lights as directions from the stage's middle, the camera's orbit turns the lights with it.

**The look studio**: a "Game look" panel with a tab per game (only the keys that game has; the grade, the light, the
game's own; `*` when set; right-click resets; "reset this game", "copy grade to every game"), the portrait light combo,
live in all three stages, in the undo / A/B / save of the rest. **Stage 3, in-match**: a live match of the tab's game on
its reference stage, four of the twelve at a time, standing, drawn by the real match renderer, with the same fighters'
game-lit portraits beside it.

```toml
[game.sm4sh]
time = 2400              # Battlefield's midday instead of the match's dawn
rim = 2

[game.ultimate]
lut = 0.3
saturation = 1.25
rim_color = "#ffc070"
```

## Checks

- Default look = today's: with the look file empty, a select-screen screenshot of this branch and of e1742b9 on a
  static background differ only where the two runs of the old build differ from each other (P2's hover pulse, the
  players' hexagons' live models, the Random button's drifting stripes: 1.16% against 1.12% of the pixels, the same
  blocks). The defaults are the code's constants bit for bit (`app_look`: bakeport's table, the style's, the
  background's), and the shader paths keep the same arithmetic when the keys are unset (×1, +0, the same colours).
- `app_look` (both build trees): the defaults, resolution against a background and a style, a write / parse round trip
  of every key, hand-written input, the errors, equality and the composite-time equality, the group reset, the shipped
  file = what a save of the default writes. The game look's part: its defaults (the identity, the shader off; a light gain
  alone stays off the shader), every key of every game written and read back byte-exact, hand-written tables among the
  CSS ones, its errors, the current look's generation.
- The game look's defaults = today's (2026-10-03): with an empty look file, Mario/Kirby matches of all five games on
  Battlefield (Dream Land) and the lineup with `--portrait-light portrait` (cells and full portraits, grey) are
  byte-identical to the parent commit's (691491b). With game keys set, only the fighters' pixels change (0.2-0.6% of
  the frame). Screenshots of the studio's three stages: `/tmp/smashengine/gamelook/demo/`.

## Gaps

- The bake light's keys re-composite every portrait from the cache (no re-bake; about 3 ms each with the decoded layers
  kept, 10 ms without): a drag shows the change a few frames late. The studio keeps up to 1.25 GB of decoded layers.
- Fighters the manifest marks broken in a game have no cell there (Melee's Yoshi, Brawl's Link and Samus) and Crusade
  has no Jigglypuff: their columns stay empty in both stages, as on the select screen.
- Bake problems the lineup makes visible (not the studio's): Melee's Jigglypuff cell crop misses the figure (an empty
  cell on the select screen too), SSB64 Yoshi's bake is mostly white.
- Crusade has no bakes: its cells are the official art through the same composite.
- The background's own parameters are previewed live but saved as a preset (`save preset as`), not in the look file.
- The hexagons' still is drawn plain (no grade) as before, so the composite keys don't reach the players' hexagons.
- The game look doesn't reach the select screen's live 3D hexagon models (they keep each game's menu stand-in light), so the
  hand-off fades from a game-lit still to the menu-lit model; Crusade has no game look (sprites).
- Stage 3's match: four fighters at most (the session's players); the camera's own limits keep the stage in frame.
