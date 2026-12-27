# The games' menu backdrops

What each game draws behind its menus, as found in its own data, its code and its GPU draw calls, and how
`engine/frontend/app/backdrop_<game>_<name>.c` reproduces it (interface: `engine/frontend/app/backdrop.h`). `backdropshot`
(`engine/frontend/tools/backdropshot.c`) renders a backdrop headless at chosen times
(`--backdrop ID --out DIR --shot-at T1,T2 [--mask own|none|N]`; `--test` for the ctest). All data is read from the user's own
files at run time and cached through sm_cache. One heading per backdrop: the files, the draw calls, the timing, and how the port
differs.

Each port is checked against emulator frames and GPU draw logs from the probes (Dolphin's GX log, Cemu's draw log, Eden's draw
log), compared pixel for pixel over the area the backdrop shows. Differences are small and listed per backdrop.

## Melee: the main menu (`melee:menu`, backdrop_melee_menu.c)

The animated scene behind the main menu's panels: dark blue streaks, translucent "screens" and wireframe shapes drifting past a
camera, an 800-frame loop.

**Files.** All in `MnMaAll.usd` (`.dat` on a Japanese disc), loaded by `mnMain_Scene_OnEnter` (ref: melee src/melee/mn/mnmain.c):

| symbol | what |
|---|---|
| `MenMainBack_Top_joint` / `_animjoint` / `_matanim_joint` | the backdrop: 102 joints, 86 DObjs (mostly textured quads), 105 small I4 / I8 / IA4 / IA8 textures |
| `ScMenMain_cam_int1_camera` | perspective camera: eye (0, 0, 51), interest (0, 0, 0), fovy 41.539, aspect 4:3, near 1, far 5000 |
| `ScMenMain_scene_lights` | an ambient (never shown) and two point lights with no distance falloff |
| `ScMenMain_fog` | linear fog from 60 to 250, colour 0x000019, also the erase colour |

The menu's other models in the archive (`MenMainPanel_Top`: the panel frame, grid and rings; `MenMainCon*`, `MenMainCursor*`) are
not the backdrop.

**Code** (mnmain.c). `mn_80229B2C` makes the backdrop's GObj on GX link 2 (`HSD_JObjAddAnimAll`, `HSD_JObjReqAnimAll(0)`); its proc
calls `HSD_JObjAnimAll` every frame; tracks are 799 frames with AOBJ_LOOP. `mn_8022BE34` is the camera (erase to the fog colour, then
GX links 0-6). `mn_8022BCF8` sets the fog before the backdrop, so every backdrop draw is fogged. `mn_8022C304` / `fn_8022C128` colour
the first point light by the hovered item (1P 0x5A73FF, VS 0xFF5A41, Trophies 0x0ED241, Options 0xF0C85A, lerped over 16 frames); the
menu opens on 1P, so the port uses 1P's blue. `mn_8022BA1C`'s C-stick tilt is not reproduced.

**Draw calls.** 87 a frame: the erase quad, then the 86 DObjs in joint order. Z test LEQUAL without Z writes; 72 alpha-blended
(SRCALPHA, INVSRCALPHA), 14 additive (SRCALPHA, ONE); channel 0 lit by both lights for 84 of them; HSD's own material and texture TEV
stages (2 to 5 each).

**Timing.** The backdrop's animation frame is T mod 799 at game tick T, drawn after `AnimAll` (so tick T shows frame T + 1).
`backdrop.h`'s t is seconds since creation, so the game's tick T pairs with t = (T + 1) / 60, animation frame t x 60.

**The port.** `hsd_model_open` / `hsd_anim_compile` / `hsd_model_dobj` import the joint tree, its animation set and every image a
texture track can show; each draw evaluates `hsd_anim_pose` and `hsd_anim_material` at frame t x 60 and draws through the model
pass (`mesh_draw`) with the camera, the two point lights (`melee_lights_load`) and the fog, after clearing to the fog colour. A
viewport wider than 4:3 keeps the vertical field of view; a narrower one keeps the horizontal.

**How close.** Mean absolute difference 1.9 to 2.4 of 255 per channel against the game's 640x480 frames. The differences are the thin
wireframe lines' rasterisation, a 4x32 "scanline" texture's filtering, and ours slightly bluer. Open: the hovered item's light colour
and the C-stick tilt need menu state the backdrop does not carry.

**Capturing it.** `probes/dolphin/run_probe.py --iso <melee> --menu [bare] --ticks N --frames LIST` boots as a console does
(melee_probe.c "Menu mode"); `DOLPHIN_GXLOG=<file>` writes the draw log. Keep `--ticks` near a thousand: longer unthrottled menu
runs have crashed Dolphin's Metal backend.

## Brawl: the character select (`brawl:css`)

The off-white field with a slowly turning ring of glass panels, discs and a tilted dais behind the character grid.

**Files.** `menu2/sc_selcharacter_en.pac` (an ARC): BRRES child 30 holds the menu's models and animations, child 10 the scene
`CharacterSelect` (SCN0, 4:3) and child 11 `CharacterSelectWide` (16:9). The backdrop is one model, `MenSelchrBg_TopN` (34 draws, 7
textures), posed by its CHR0 `MenSelchrBg_TopN__0`: 999 frames, looping, 35 bone tracks (the ring turns; nothing else moves; no
VIS0, CLR0, SRT0 or PAT0). Everything else on the screen is the menu's own.

**Camera.** Both scenes: position (0, 0, 142), aim (0, 0, 0), vertical field of view 20 degrees, near 1, far 5000; aspect 1.31 (4:3) or
1.65 (16:9). The scenes' lights do not reach the backdrop: its materials are unlit.

**Draws.** After the hand cursor, the backdrop draws a 1000 x 1000 white quad (the field) at eye depth -645, a 232-vertex ball of
radius 250 at -272, then the ring's parts at about -235 turned 60 degrees about x, the panel quads and the discs. Every draw: lighting
off, colour and alpha from the material register, one TEV stage (TEXC x RASC, alpha TEXA x RASA), blend SRC_ALPHA / INV_SRC_ALPHA,
depth test LEQUAL without depth writes, textures I4 / I8 / C4 / CMPR. That is exactly the MDL0's own materials as the Brawl stage
importer reads them, so the port draws the model through it: `brawl_menu_scene_load` (brawl_model.h) loads named models of a menu
archive with named animations and a scene as a `BrawlStageModel`; `brawl_stage_eval` poses it and `brawl_stage_camera` reads the SCN0
camera.

**Timing.** The CHR0 runs at 60 Hz from frame 0 and wraps at 999; the game's animation frame is its character-select scene frame
count minus 32 (the scene counts its loading frames first). `step(t)` is the animation's frame t x 60.

**Framing.** The game fills its 4:3 or 16:9 screen with the scene's camera. The port picks the camera by the viewport's aspect (wide
past the midpoint of the two), fills the viewport and crops to its aspect (the field reaches far past the screen, so it never
letterboxes).

**How close.** About 0.6 of 255 mean absolute difference in 16:9 and 0.8-0.9 in 4:3, over the backdrop the UI leaves uncovered; the
rest is edge antialiasing. Identical on the gl and gpu backends. Not reproduced: the `mask` / `own_mask` arguments (this backdrop
fills the screen) and the menu's fade-in.

## Smash 4: the character select's flame (`sm4sh:css_flame`)

**What it is.** The orange field behind the fighter portraits of the character select (1.1.7). It is not a model or a particle
effect but part of the screen's Lumen movie (Namco's Flash-like UI format), `ui/lumen/chara/chara.lm`, with atlases
`img-00000..2.nut` (list `texlist.lst`). The draw log (`CEMU_DRAWLOG_DIR`, Cemu's probes branch; off unless set) records per draw
the shaders, textures, blend and depth-stencil registers, render target, viewport, vertex data and uniforms; the Smash 4 probe's
`cssstay=N csstrigger=PATH` args (sm4sh_menu.c) stop on the character select and start the log there.

**The movie.** Tags follow the community Lumen reference (claim `sm4sh.fmt.lumen`): symbols, colours (4 x s16 / 256), matrices
(a, b, c, d, tx, ty), positions, bounds, atlases, shapes (atlas, fill type, quads of x, y, u, v) and sprites (labels, frames of
PlaceObject / RemoveObject / DoAction). The root (character 816, 60 fps, 1920x1080) places `face_bg_group` (612) at (960, 370); inside
it, `face_bg` > `anim` (frame `off`; `on` is a blue variant) > `face_bg` is a 240-frame loop where every frame re-states the moving
placements (a baked animation, nothing procedural). Its 13 depths:
- 0: a white atlas square scaled to 1920x460, tinted (1, 0.8, 0.2): the base orange;
- 1, 3, 5, 7, 9, 11: masks (the PlaceObject's clip depth, Flash's ClipDepth), each clipping the next depth: rectangles by y 130..590;
- 2, 4, 6, 8: a radial gradient (four mirrored quadrants of the atlas's light cone) scaled 2-5x and drifting, tinted orange, pink,
  salmon and pale blue;
- 10, 12: the hex pattern (atlas 1's top strip, mirrored to 1920x460), additive, its alpha and scale animated.

`face_cover` > `anim` draws the dark cell borders (colour (0.12, 0.12, 0.12), frame `num_048` for the 48-slot grid).

**Draw calls.** One Lumen program, six-vertex quads with the colour transform baked into the vertex colours on the CPU. The pixel
shader gives rgb = (c0 + c1) / 2 and alpha = c0.a x texture.r (the game renders at half scale, its HDR range of 2,
research/sm4sh/graphics.md), so in screen terms rgb = mult + add, alpha = mult.a x coverage. Blend: normal (SRC_ALPHA,
1 - SRC_ALPHA), add (SRC_ALPHA, ONE); masks leave colour untouched and write stencil, the clipped quads test it.

**Timing.** The game shows frame k + 33 of the loop at the k-th TV frame after the screen's 30th update; exact against the captures.

**The port** (`engine/frontend/app/backdrop_sm4sh_flame.c`). Reads `chara.lm` and `img-00001.nut` from the opened image (cached,
kind `backdrop`); a small Lumen player (place / move / remove, clip depths, matrices, colour transforms) for `face_bg_group`'s
`face_bg` and, with `own_mask`, `face_cover`'s borders; the masks are axis-aligned rectangles and become scissor rectangles (the
caller's stencil stays free for `mask`); frame = floor(t x 60) mod 240. The viewport is the game's 1920x1080 screen scaled to cover.

**How close.** Positions and timing are exact; over the flame pixels the mean absolute difference is R 2.0, G 5.7, B 4.4 of 255
(ours slightly brighter: the game's half-scale 8-bit rounding or final copy pass). The blue variant (`anim` frame `on`) and the
screen's in / out transitions are not exposed.

## Smash 4: the character select's sky (`sm4sh:css_sky`, `sm4sh:css`)

Behind the flame band the select shows a bright pastel sky (lavender to peach, a sun burst of rays at (957, 494) of the 1920x1080
screen, drifting mist). It is its own movie, `ui/lumen/com_bg02/com_bg02.lm` (+ `img-00000..2.nut`, `texlist.lst`), drawn first: the
picture (BC3, normal blend), mist (BC5, add), blocks (BC3, normal), rays (BC4, add), then the flame's draws.

**The movie.** The root (25 frames; labels in, in_end 12, out 13, out_end 24) holds one sprite (alpha 0 -> 1 over frames 1..12, the
steady state after) which places the sky quad (atlas 0's top 1024x576 at 1920x1080), four mist sprites (200 frames, add, a puff of
atlas 1 born at 0 and again at 120), a block sprite (170 frames; tinted atlas-0 pieces born at 0, 90, 150) and 26 ray sprites (wide:
108x1748; narrow: 278x900; 302 frames, alpha ramping 0 -> 0.6 -> 0, the last two frames empty), each rotated about (-3, -46) from the
centre. The movie's action table (AVM1 bytecode, decoded) scripts the rays: a ray's light is scaled to a random 50..99 percent (wide)
or 50..449 percent (narrow); at a ray's end a 2 % roll sends it back to "start" for the light's 300-frame fade, else it takes a new
alpha of 5..34 percent and loops. Positions, matrices and ramps are the movie's own.

**The port** (`engine/frontend/app/backdrop_sm4sh_sky.c`). Movie and atlases are read from the user's image and cached
(`sm4sh/backdrop/css_sky`); the Lumen player runs at the root's in_end frame. The five top sprites run on the clock (frame + 33: the
select's first presented frame is already 33 frames in, as the flame's); a holding sprite is frozen at its last frame while its
children run; each ray runs its script (`sky_ray_advance`: idle on its empty frame 300, entering 301 a 2 % roll sends it to "start",
else a new alpha; its frame 0, which jumps to "loop" at once, is never drawn). The scripts' random draws are replaced by a hash of the
ray, the tick and the draw. Every graphic goes through `tri2d.h` (identical on GL and SDL_GPU) as `tex x mul + add`. `sm4sh:css` draws
the sky then `sm4sh:css_flame` in its true band over the whole rectangle (theme `sm4sh_css`).

**How close.** Over the sky-only pixels the mean absolute error is about 3-4 of 255 with rays, about 2.5-3 without. The rays cost
error because their alpha and size are random per instance and the game's draw cannot be reproduced (the fan's angles, fade and
brightness level are right). The blocks differ in detail.

## Ultimate: the character select's grid flame (`ultimate:css_flame`)

**Files.** `ui/layout/menu/chara_select/chara_select/layout.arc` (13.0.2), a SARC: `blyt/chara_select.bflyt` (FLYT v9, 1920x1080),
`anim/chara_select_bg_anime.bflan`, `timg/__Combined.bntx` and the archive shader `bgsh/__ArchiveShader.bnsh` (the detailed combiners).
The other CSS archives hold the player panels and buttons, not the backdrop.

**Panes** (layout coordinates: centre origin, y up):

| pane | rect | material | blend |
|---|---|---|---|
| `black_base_com` | (0,180) 1920x632 | `com_white32` x 1/255, vertex colours (44,101,156) top / (159,197,227) bottom | opaque |
| `black_base_def` | same | `com_mode_bg00_melee_06` (BC4 grunge) x 5/255 x the same vertex colours | additive |
| `mask_root/masking/set_parts_chr_bg_s_00..90` | 13 x 7 cells, 144x80 | white | the grid's mask |
| `chara_bg_hd_00` | (0,164) 1920x632 | `chara_select_bg_13` + 2 x `com_charaselect_bg_00` | opaque |
| `chara_bg_hd_01` | same | `chara_select_bg_14` + 2 x `com_charaselect_bg_01` | alpha |
| `chara_bg_hd_02` | same, pane alpha 220 | `com_charaselect_bg_03` (BC4 mask), `chara_select_bg_13`, `com_charaselect_bg_00` | additive |

`chara_select_bg_13/14` are 512x128 colour strips (blue - cyan - white - yellow - white - cyan - blue; 14 with violet);
`com_charaselect_bg_00/01` 512x512 grey noise with alpha blotches; `com_charaselect_bg_03` sparse specks. The animation
`chara_select_chara_bg_color_00` is the normal CSS; `_01` swaps in pink / violet strips for another mode (not ported). The five
`locus` streaks (additive, alpha at most 6/255) are invisible and not ported.

**Draw calls** (Eden draw log). Base panes, the nine cell masks (colour unchanged, alpha written), `hd_00` opaque, `hd_01` alpha,
`hd_02` additive, then the portraits and names. The render target is sRGB, so blending is in linear light. The log's texture hashes
of the UI textures match no file's (GPU memory differs from the file); textures were identified by size, format and material order.

**Vertex program** (nn::ui2d's): position = unit quad x (1920, -632) + (-960, 316), the pane's model matrix, the 1/960, 1/540
projection. Each texture uses a pane-based projection p = (x / tex_w + 0.5, 0.5 - y / tex_h) of the pane-local position, then the
material's texture matrix rows, which are nn::ui2d's SRT matrix: a0 = cos r sx, a1 = -sin r sy, a2 = -(a0 + a1)/2 + 0.5 + tx,
b0 = sin r sx, b1 = cos r sy, b2 = -(b0 + b1)/2 + 0.5 + ty (r in degrees); the second row's output is 1 - (b . p). The matrices equal
the bflyt SRTs with the bflan's Hermite curves.

**Fragment programs** (decoded from the SPIR-V), constants: white - black, black (here 1 and 0), and the indirect matrix M:
- hd_00: i1, i2 = the two noise lookups; o = overlay((i1 - 0.5) x 2, (i2 - 0.5) x 2) per x / y channel; colour = bg_13 at uv0 + 0.5 x M o.
- hd_01: o = max of the two lookups' (x - 0.5) x 2; colour = bg_14 at uv0 + 0.5 x M o; alpha = min(i1.a x i2.a, bg_14.a).
- hd_02: k = noise at uv2; offset = M (k.xy - 0.5); A = bg_03, B = bg_13 at their uvs + offset; colour = clamp(1 - (1.00001 - A) / B)
  (colour burn; A's rgb is 1: the BC4 texture's channel selectors are One One One R) x the vertex colour; alpha = min(min(k.a, A.a),
  min(k.a, B.a)) x 220/255.
- M = 2 x the material's indirect scale, rotated by its indirect rotation (hd_00 0.06, hd_01 0.08 / 0.02, hd_02 0.02).

**Timing.** `chara_select_bg_anime` is 1600 frames, looped, from the layout's creation; scrolls are linear (a colour band crosses the
screen at about 3 px a frame, the whole strip cycles in 26.7 s), scales wobble on Hermite keys.

**The port** (`engine/frontend/app/backdrop_ult_flame.c`). Reads the archive through ult_fs, parses the bflyt / bflan, decodes the
seven textures with `ult_bntx_decode` (cached as `ultimate/backdrop/css_flame`, uploaded as SRGB8_ALPHA8). Two passes: the base (both
base panes in one program) and the flame (all three layers in one program, composed in linear light and written sRGB-encoded; opaque
because hd_00 is), the flame behind the caller's stencil value or the game's 13 x 7 cells (`own_mask`). The 1920x1080 screen covers
the viewport (centred, cropped).

**How close.** The base is pixel-aligned (row means within about 1 level). The flame's mean colour is within a few levels of the game's;
per pixel the mean absolute error is 11-33 per channel, since the fine noise never aligns (the fit of the frame is only known to about
30 frames and the noise decorrelates in under 10).

## Ultimate: the Smash mode's triangles (`ultimate:smash_tri`)

The screen after "Smash" on the main menu (the rule-set list, scene `MeleeRuleScene`) draws a red field of large, faint triangles
drifting right and slowly up while they tumble in 3D. Theme key `ultimate_smash`. The draw log is taken by holding the menu on the
screen (`probes/switch/run_probe.py --menu-hold rules --hold-shots ...`, probes/switch/NOTES.md "Holding a menu screen").

**Files.** `ui/layout/menu/com_bg_melee/com_bg_melee/layout.arc` (13.0.2), a SARC:
- `blyt/com_bg_melee.bflyt`: the root; one parts pane `set_parts_bg_melee` (layout `melee_bg`); user data `persp_mode` = 1.
- `blyt/melee_bg.bflyt` (2000x2000 layout): picture `bg` 4000x1080, `com_white32` with vertex colours (24,0,0) top and (138,0,1) bottom;
  a null pane `emitters` holding two parts panes `tri_emitter_00` / `_01`, both the layout `melee_bg_emitter_00`.
- `blyt/melee_bg_emitter_00.bflyt`: 130 pictures `pic_000..129`, 246x421, material white (255,0,0,255), black 0, texture
  `melee_bg_triangle_00`, blend (SrcAlpha, One).
- `timg/__Combined.bntx`: `com_white32` (32x32 BC4) and `melee_bg_triangle_00` (264x412 BC5, channel selectors R R R G: the colour is
  the red channel, a hard triangle silhouette; the alpha is the green, up to 117/255 at the tip, fading to the base, with bright edges).

**Draws.** The base panes (alpha blend), then 260 triangles (2 emitters x 130 pictures) in pane order (blend Add: SrcAlpha, One), then
the list's UI. The UI target is sRGB, so blending is in linear light; the final copy pass writes pow(x, 0.99495), a near-identity. Net
effect: **vertex colour bytes are linear values**, the gradient is linear in light, and each triangle adds R x (G x alpha) of pure red
in linear light.

Fragment program: rgb = (texture x (white - black) + black) x vertex colour, alpha = clamp((texture.a x (white.a - black.a) + black.a)
x vertex alpha). Vertex constants: projection 1.35804, 2.41421 (fovy 45 degrees at 16:9), the model-view (z translation -1303.68 =
540 / tan 22.5, so the z = 0 plane is at 1:1) and the vertex colour scale.

**Motion.** No animation moves the triangles; the game's code does (the parts are named emitters). Measured from the model-views of 631
consecutive frames (translation, uniform scale and R = Rz(c) Ry(b) Rx(a)):
- per triangle, constant for its life: x speed uniform 1..7 px / frame, y speed 1..2 (up), scale 0.3..1.8, alpha an integer 60..139 of
  255, rotation rates a 0..0.3, b -0.3..0.3, c 0..0.3 degrees / frame (each angle linear in the frame); initial angles uniform;
- each frame x += vx, y += vy; a triangle whose x is past 1500 is next at x = -1500 with a new y uniform in -800..800 (rotation, scale
  and alpha carry on); y never wraps;
- at the screen's creation x is uniform in -1500..1500 and y in -800..800.

The game's random generator is not known; the ranges are the observed minima and maxima (claim `ult.ui.smash-bg`).

**The port** (`engine/frontend/app/backdrop_ult_smash.c`). Reads the three layouts and the texture from the user's own files (gradient
colours and size, emitter and picture counts, material colours; the texture decoded with `ult_bntx_decode`, cached as
`ultimate/backdrop/smash_tri`). Each triangle's state is a closed form of the frame (`tri_at`, a hash per triangle and per crossing for
the random draws), so the picture is a function of t alone. One pass: the gradient (linear mix, written sRGB), then each visible
triangle's quad through its model-view and the camera, the fragment adding what the triangle's light does to the encoded gradient as a
screen blend (ONE, ONE_MINUS_SRC_COLOR) of s = (enc(bg + add) - enc(bg)) / (1 - enc(bg)). That is exact for one triangle over the
gradient; overlaps are approximated, with a mean error of 0.05-0.07 of 255 against an exact linear-light composite (a plain additive
blend: 0.2-0.26). No offscreen target. The 1920x1080 screen covers the rectangle (centred, cropped). `backdropshot --ult-smash-pose FILE`
draws a logged frame's triangles instead (13 numbers a triangle: the model-view rows and the alpha).

**How close.** Over the pixels where the backdrop shows, the mean absolute error is about 2.2 of 255 in red (0 in green, 0.2 in blue);
the 95th percentile is 11 (triangle edges, a pixel off). The game's gradient reads about 2 darker in the top strip than linear mixing
of the vertex colours gives. The live animation uses the same law with our own random draws: the same look and speeds, not the
game's exact layout. Not ported: the list, panels and title (UI, not backdrop).
