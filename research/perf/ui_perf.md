# Menus and select screens on slow machines (PERF1229 UI-PERF, 2026-12-29)

What the select screen, the stage select and the shell's pages cost per theme, what was fixed without changing a pixel,
what the LOW quality tier now draws more cheaply, and what is left. The tier itself is in FRONTEND "Quality: the tier and
the governor"; the laptop's earlier match profile is in research/perf/lowend_linux.md.

## How it was measured

`tools/dev/uiperf.py BIN --out DIR [--gl] --cache-dir CACHE --themes ... --screens css,stage,home,games,settings` runs the app
headless once per theme and screen (dummy audio, scratch settings, `$SM_GPU_PROF=1`, `--bench-frames 300` after the screen
settles) and prints one row each; `--json` keeps them, `--compare A B` diffs the two folders' screenshots (`magick compare -metric
AE -fuzz 2%`, a `.diff.png` beside each).

- Select screen: `--css-demo --shot-at 240` (four players, two of them with a fighter picked and a live model in the panel, a
  cursor over the grid). Stage select: `--quick --stage-select --shot-at 120`. Shell: `--shell-screen home|games|settings`.
- The room's theme comes from `$SM_THEME_AT=css:0:2:<theme>` (the screenshot run applies the room's look only with the theme
  player on, so every run also renders its audio to a WAV: `--audio-wav`). `$SM_CSS_CLOCK=12.5` (new) freezes the select
  screen's own clock so two runs draw the same frame; what still differs run to run is wall-clock driven (the panels' live
  models, the random panel's stripes) and the stage select's random preview.
- gpuprof's new sections split the select screen: `css backdrop` (the screen's update and its background), `css grid` (roster,
  backing, windows, cells and their pop-outs, labels), `css panels`, `css cursors`, `css post`, `text` (every text flush, wherever
  it happens), `shell bg` (the shell's own backdrop). CPU times per section come from either backend; GPU times only from GL
  (timer queries: SDL_GPU has none).
- Mac: Apple silicon, 2560x1440 headless target, other agents' builds and sweeps running beside it (load 10-17), so single
  rows move by ±10%; the trends below held in every repeat. "Before" is the branch point (6b2b3cfc4, with only the
  instrumentation added), "after" the branch's head.
- The low-end Linux laptop: its own section below.

## Mac, SDL_GPU (the default backend): CPU ms, before -> after

Frame = the bench's ms per frame (render submit plus swap). "other (shell)" is the shell section (the shell's pages' own drawing).

| screen | theme | frame ms | backdrop cpu | grid cpu | panels cpu | text cpu | other (shell) cpu |
|---|---|---|---|---|---|---|---|
| css | default | 5.34 -> 4.58 | 0.30 -> 0.32 | 2.72 -> 1.98 | 0.42 -> 0.42 | 0.10 -> 0.10 | 0.02 -> 0.02 |
| css | brawl | 5.46 -> 4.66 | 0.30 -> 0.31 | 2.94 -> 2.13 | 0.42 -> 0.41 | 0.10 -> 0.10 | 0.03 -> 0.03 |
| css | melee | 5.42 -> 4.68 | 0.41 -> 0.44 | 2.71 -> 1.99 | 0.40 -> 0.40 | 0.10 -> 0.10 | 0.03 -> 0.03 |
| css | ssb64 | 6.13 -> 5.65 | 1.31 -> 1.42 | 2.70 -> 2.03 | 0.40 -> 0.44 | 0.09 -> 0.10 | 0.03 -> 0.03 |
| css | sm4sh | 5.25 -> 4.86 | 0.29 -> 0.33 | 2.85 -> 2.28 | 0.41 -> 0.46 | 0.09 -> 0.11 | 0.03 -> 0.03 |
| css | ultimate | 5.72 -> 5.06 | 0.31 -> 0.33 | 2.96 -> 2.24 | 0.42 -> 0.43 | 0.10 -> 0.11 | 0.03 -> 0.03 |
| css | trophy_rain_brawl | 5.82 -> 5.16 | 0.38 -> 0.40 | 2.69 -> 1.96 | 0.40 -> 0.42 | 0.10 -> 0.10 | 0.03 -> 0.03 |
| css | trophy_rain_melee | 5.86 -> 5.08 | 0.40 -> 0.41 | 2.71 -> 1.94 | 0.41 -> 0.41 | 0.10 -> 0.10 | 0.03 -> 0.03 |
| css | trophy_rain_sm4sh | 5.88 -> 5.27 | 0.84 -> 0.91 | 2.88 -> 2.18 | 0.45 -> 0.47 | 0.11 -> 0.11 | 0.03 -> 0.03 |
| css | half_n_half | 5.51 -> 4.48 | 0.32 -> 0.31 | 2.82 -> 1.92 | 0.44 -> 0.41 | 0.10 -> 0.10 | 0.02 -> 0.02 |
| css | mlg | 5.32 -> 4.63 | 0.31 -> 0.33 | 2.74 -> 1.99 | 0.43 -> 0.44 | 0.10 -> 0.10 | 0.02 -> 0.02 |
| css | downward_spiral_dmca | 5.36 -> 4.78 | 0.31 -> 0.34 | 2.76 -> 2.08 | 0.44 -> 0.45 | 0.10 -> 0.11 | 0.02 -> 0.03 |
| css | weeb_trash | 5.44 -> 4.81 | 0.32 -> 0.34 | 2.78 -> 2.07 | 0.45 -> 0.46 | 0.10 -> 0.11 | 0.02 -> 0.02 |
| css | subspace | 5.71 -> 4.77 | 0.36 -> 0.36 | 2.81 -> 1.96 | 0.42 -> 0.40 | 0.10 -> 0.10 | 0.03 -> 0.03 |
| css | rhythm_game | 5.31 -> 4.47 | 0.31 -> 0.31 | 2.73 -> 1.92 | 0.43 -> 0.41 | 0.10 -> 0.10 | 0.02 -> 0.02 |
| stage | default | 1.82 -> 1.58 | 0.33 -> 0.32 | 0.54 -> 0.35 | - -> - | 0.04 -> 0.03 | 0.02 -> 0.01 |
| stage | brawl | 1.72 -> 1.52 | 0.30 -> 0.30 | 0.53 -> 0.35 | - -> - | 0.04 -> 0.03 | 0.02 -> 0.02 |
| stage | melee | 1.98 -> 1.75 | 0.45 -> 0.43 | 0.56 -> 0.37 | - -> - | 0.04 -> 0.03 | 0.02 -> 0.02 |
| stage | ssb64 | 2.66 -> 2.47 | 1.23 -> 1.20 | 0.57 -> 0.39 | - -> - | 0.04 -> 0.04 | 0.03 -> 0.02 |
| stage | sm4sh | 1.42 -> 1.26 | 0.29 -> 0.29 | 0.51 -> 0.36 | - -> - | 0.03 -> 0.03 | 0.02 -> 0.02 |
| stage | ultimate | 1.81 -> 1.63 | 0.30 -> 0.29 | 0.54 -> 0.37 | - -> - | 0.04 -> 0.04 | 0.02 -> 0.02 |
| stage | trophy_rain_brawl | 2.31 -> 2.21 | 0.29 -> 0.30 | 0.55 -> 0.40 | - -> - | 0.04 -> 0.04 | 0.02 -> 0.03 |
| stage | trophy_rain_melee | 2.40 -> 2.24 | 0.32 -> 0.32 | 0.58 -> 0.40 | - -> - | 0.04 -> 0.04 | 0.03 -> 0.03 |
| stage | trophy_rain_sm4sh | 1.94 -> 1.70 | 0.68 -> 0.65 | 0.56 -> 0.36 | - -> - | 0.04 -> 0.03 | 0.02 -> 0.02 |
| stage | half_n_half | 3.60 -> 1.63 | 0.34 -> 0.33 | 0.55 -> 0.36 | - -> - | 0.04 -> 0.03 | 0.02 -> 0.02 |
| stage | mlg | 1.84 -> 1.63 | 0.34 -> 0.33 | 0.55 -> 0.36 | - -> - | 0.04 -> 0.03 | 0.02 -> 0.02 |
| stage | downward_spiral_dmca | 1.81 -> 1.61 | 0.33 -> 0.33 | 0.54 -> 0.36 | - -> - | 0.04 -> 0.03 | 0.02 -> 0.02 |
| stage | weeb_trash | 1.79 -> 1.64 | 0.32 -> 0.34 | 0.52 -> 0.37 | - -> - | 0.03 -> 0.03 | 0.02 -> 0.02 |
| stage | subspace | 2.05 -> 1.93 | 0.36 -> 0.37 | 0.52 -> 0.37 | - -> - | 0.03 -> 0.03 | 0.02 -> 0.02 |
| stage | rhythm_game | 1.73 -> 1.60 | 0.32 -> 0.33 | 0.51 -> 0.36 | - -> - | 0.03 -> 0.03 | 0.01 -> 0.02 |
| home | - | 1.21 -> 1.21 | - -> - | - -> - | - -> - | - -> - | 0.18 -> 0.07 |
| games | - | 4.55 -> 1.25 | - -> - | - -> - | - -> - | - -> - | 3.42 -> 0.12 |
| settings | - | 1.15 -> 1.19 | - -> - | - -> - | - -> - | - -> - | 0.08 -> 0.09 |

Every shell page also spends 0.70-0.83 ms of CPU a frame on its animated flag backdrop (`shell bg`), on both backends (the flag has a GL path too).

## Mac, GL (what the laptop runs): CPU ms, plus GPU ms where GL can time it

| screen | theme | frame ms | backdrop cpu | grid cpu | panels cpu | text cpu | gpu ms | grid gpu | other (shell) cpu |
|---|---|---|---|---|---|---|---|---|---|
| css | default | 11.70 -> 5.89 | 0.56 -> 0.62 | 7.91 -> 3.03 | 1.16 -> 0.90 | 1.66 -> 1.03 | 10.88 -> 2.24 | 8.15 -> 1.04 | 0.07 -> 0.07 |
| css | brawl | 10.63 -> 5.66 | 0.53 -> 0.58 | 7.67 -> 3.01 | 0.96 -> 0.83 | 1.12 -> 0.95 | 8.20 -> 2.13 | 7.09 -> 1.04 | 0.07 -> 0.07 |
| css | melee | 11.41 -> 5.79 | 0.58 -> 0.60 | 8.17 -> 3.01 | 1.06 -> 0.88 | 1.22 -> 0.99 | 8.85 -> 2.18 | 7.66 -> 1.04 | 0.07 -> 0.07 |
| css | ssb64 | 11.83 -> 5.62 | 0.60 -> 0.59 | 8.48 -> 2.92 | 1.08 -> 0.84 | 1.27 -> 0.97 | 9.13 -> 2.15 | 7.93 -> 1.04 | 0.07 -> 0.07 |
| css | sm4sh | 11.23 -> 5.78 | 0.56 -> 0.60 | 8.07 -> 3.06 | 1.03 -> 0.84 | 1.19 -> 0.97 | 8.65 -> 2.16 | 7.47 -> 1.05 | 0.07 -> 0.07 |
| css | ultimate | 11.18 -> 5.70 | 0.57 -> 0.59 | 8.05 -> 3.04 | 1.03 -> 0.84 | 1.17 -> 0.95 | 8.68 -> 2.13 | 7.51 -> 1.04 | 0.07 -> 0.07 |
| css | trophy_rain_brawl | 11.13 -> 5.48 | 0.56 -> 0.58 | 7.98 -> 2.85 | 1.03 -> 0.82 | 1.19 -> 0.93 | 8.70 -> 2.11 | 7.51 -> 1.02 | 0.07 -> 0.07 |
| css | trophy_rain_melee | 10.86 -> 5.63 | 0.54 -> 0.60 | 7.76 -> 2.91 | 1.02 -> 0.85 | 1.18 -> 0.96 | 8.50 -> 2.15 | 7.32 -> 1.03 | 0.07 -> 0.07 |
| css | trophy_rain_sm4sh | 10.78 -> 6.11 | 0.54 -> 0.64 | 7.72 -> 3.15 | 1.00 -> 0.92 | 1.16 -> 1.06 | 8.44 -> 2.27 | 7.28 -> 1.05 | 0.07 -> 0.07 |
| css | half_n_half | 11.32 -> 5.66 | 0.56 -> 0.60 | 8.11 -> 2.92 | 1.06 -> 0.86 | 1.24 -> 0.97 | 8.80 -> 2.21 | 7.59 -> 1.04 | 0.07 -> 0.07 |
| css | mlg | 11.30 -> 5.76 | 0.57 -> 0.61 | 8.10 -> 3.02 | 1.05 -> 0.85 | 1.22 -> 0.98 | 8.79 -> 2.19 | 7.61 -> 1.04 | 0.07 -> 0.06 |
| css | downward_spiral_dmca | 11.47 -> 5.54 | 0.59 -> 0.59 | 8.19 -> 2.89 | 1.07 -> 0.83 | 1.25 -> 0.94 | 8.91 -> 2.13 | 7.68 -> 1.03 | 0.07 -> 0.06 |
| css | weeb_trash | 11.78 -> 5.61 | 0.62 -> 0.60 | 8.34 -> 2.93 | 1.11 -> 0.84 | 1.32 -> 0.95 | 9.06 -> 2.14 | 7.81 -> 1.03 | 0.07 -> 0.06 |
| css | subspace | 12.44 -> 5.49 | 0.64 -> 0.58 | 8.78 -> 2.87 | 1.21 -> 0.83 | 1.40 -> 0.92 | 9.55 -> 2.12 | 8.21 -> 1.04 | 0.08 -> 0.07 |
| css | rhythm_game | 11.06 -> 5.43 | 0.57 -> 0.57 | 7.93 -> 2.83 | 1.02 -> 0.82 | 1.18 -> 0.92 | 8.64 -> 2.11 | 7.45 -> 1.03 | 0.06 -> 0.07 |
| stage | default | 3.38 -> 1.96 | 0.61 -> 0.56 | 1.67 -> 0.67 | - -> - | 0.31 -> 0.22 | 1.76 -> 0.91 | 0.87 -> 0.13 | 0.07 -> 0.05 |
| stage | brawl | 3.56 -> 1.88 | 0.63 -> 0.55 | 1.76 -> 0.63 | - -> - | 0.32 -> 0.21 | 1.82 -> 0.88 | 0.91 -> 0.12 | 0.08 -> 0.06 |
| stage | melee | 3.98 -> 1.89 | 0.70 -> 0.55 | 1.96 -> 0.64 | - -> - | 0.37 -> 0.21 | 2.38 -> 0.88 | 1.10 -> 0.12 | 0.08 -> 0.06 |
| stage | ssb64 | 3.89 -> 1.93 | 0.70 -> 0.55 | 1.90 -> 0.65 | - -> - | 0.35 -> 0.22 | 2.34 -> 0.90 | 1.07 -> 0.13 | 0.09 -> 0.06 |
| stage | sm4sh | 3.85 -> 1.71 | 0.70 -> 0.50 | 1.88 -> 0.57 | - -> - | 0.36 -> 0.20 | 2.42 -> 0.83 | 1.07 -> 0.10 | 0.08 -> 0.05 |
| stage | ultimate | 3.71 -> 1.77 | 0.67 -> 0.52 | 1.82 -> 0.60 | - -> - | 0.35 -> 0.20 | 2.20 -> 0.85 | 1.01 -> 0.11 | 0.08 -> 0.05 |
| stage | trophy_rain_brawl | 3.56 -> 1.74 | 0.63 -> 0.52 | 1.77 -> 0.58 | - -> - | 0.31 -> 0.19 | 1.98 -> 0.83 | 0.95 -> 0.10 | 0.08 -> 0.05 |
| stage | trophy_rain_melee | 3.21 -> 1.83 | 0.58 -> 0.54 | 1.61 -> 0.61 | - -> - | 0.27 -> 0.21 | 1.85 -> 0.87 | 0.87 -> 0.11 | 0.07 -> 0.05 |
| stage | trophy_rain_sm4sh | 3.41 -> 1.79 | 0.60 -> 0.52 | 1.70 -> 0.60 | - -> - | 0.30 -> 0.20 | 2.05 -> 0.85 | 0.97 -> 0.11 | 0.07 -> 0.05 |
| stage | half_n_half | 3.22 -> 1.84 | 0.57 -> 0.53 | 1.60 -> 0.62 | - -> - | 0.27 -> 0.21 | 1.72 -> 0.88 | 0.84 -> 0.12 | 0.06 -> 0.05 |
| stage | mlg | 3.43 -> 1.79 | 0.61 -> 0.53 | 1.70 -> 0.60 | - -> - | 0.30 -> 0.20 | 1.76 -> 0.85 | 0.88 -> 0.10 | 0.07 -> 0.05 |
| stage | downward_spiral_dmca | 3.39 -> 1.86 | 0.61 -> 0.53 | 1.66 -> 0.63 | - -> - | 0.30 -> 0.21 | 1.78 -> 0.88 | 0.87 -> 0.12 | 0.07 -> 0.05 |
| stage | weeb_trash | 3.29 -> 1.75 | 0.59 -> 0.51 | 1.63 -> 0.58 | - -> - | 0.29 -> 0.20 | 1.75 -> 0.84 | 0.86 -> 0.11 | 0.07 -> 0.05 |
| stage | subspace | 3.38 -> 1.75 | 0.60 -> 0.52 | 1.68 -> 0.58 | - -> - | 0.29 -> 0.19 | 1.76 -> 0.84 | 0.87 -> 0.11 | 0.07 -> 0.05 |
| stage | rhythm_game | 3.23 -> 1.79 | 0.58 -> 0.53 | 1.60 -> 0.60 | - -> - | 0.28 -> 0.20 | 1.71 -> 0.85 | 0.84 -> 0.11 | 0.07 -> 0.05 |
| home | - | 1.23 -> 1.07 | - -> - | - -> - | - -> - | - -> - | 0.16 -> 0.18 | - -> - | 0.32 -> 0.16 |
| games | - | 4.28 -> 1.14 | - -> - | - -> - | - -> - | - -> - | 0.19 -> 0.21 | - -> - | 3.27 -> 0.22 |
| settings | - | 1.19 -> 1.06 | - -> - | - -> - | - -> - | - -> - | 0.17 -> 0.19 | - -> - | 0.23 -> 0.18 |

## What changed (same pixels at HIGH and MEDIUM)

Screenshots before and after differ only where the run-to-run noise does: the panels' live fighters and the random panel's
stripes on the select screen (1-2.5% of pixels, the grid itself identical), the stage select's random pick on half the
themes, a 0.15% sliver of the home page's flag. The games and settings pages are identical to the pixel on both backends.

- **The UI's vertex uploads on GL** (`render/ui_render_gl.c`, `render/ddraw_gl.c`): each draw orphaned the whole
  131072-vertex buffer (1.5 MB) before writing its few vertices, and the select screen makes ~220 such draws a frame (every
  text and image breaks the batch). The driver found a fresh 1.5 MB store each time. Now each draw gets a store of its own
  size. GL select screen GPU 8.2-10.9 ms -> 2.1-2.3 ms, the grid's CPU 7.7-8.8 -> 2.8-3.2 ms, the frame about halved.
- **The portrait and text programs on GL** (`css/draw.c`, `css/text_gl.c`): uniform locations looked up once per program
  instead of by name per flush; unchanged uniforms (the transform, composite settings) not sent again.
- **The baked pictures' bookkeeping** (`app/bakedart.c`): the select screen asks for every cell's spec several times a frame,
  and each ask walked portrait_bake.toml's chain by string (`bake_spec_resolve`, then 1.6 KB copied out). Results are now
  memoised (two slots per hash, checked against the specs' generation, the layout's framing, the games and the tilt), the
  entry lookup keeps a per-key hint instead of walking all entries, and the baked pose string is parsed once per change, not
  per cell per frame. The grid's CPU on SDL_GPU 2.7-3.0 -> 1.9-2.3 ms, on every theme.
- **The shell's vector icons** (`render/ui_render.c`): a layer (overlapping strokes drawn as one anti-aliased shape) was
  rasterized into its 16-sample coverage mask every frame. A layer drawn again with the same commands at the same target size
  now copies the runs it emitted last time (an 8 MB LRU of emitted vertices, keyed by the commands' bytes and verified in full).
  The games page 4.3-4.6 -> 1.1-1.3 ms a frame; its section 3.3-3.4 -> 0.1-0.2 ms. An oversized layer's fallback, which tried
  every suffix in turn, now finds the part that fits in one backward pass.

## What GL skips (backend-only, left as they are)

Comparing the Mac's SDL_GPU and GL screenshots of the same runs (`mac_a2/` and `macgl_a2/`):

- **The game themes' own backdrops** (`themebd.h`: Melee's dark navy lines, SSB64's textured ground, Brawl's white stage,
  Smash 4's pastel and Ultimate's rainbow backdrops, the trophy rains' falling trophies, Subspace's clouds): GL draws the
  theme's preset flame backdrop (`css/bg.c`) in their place, so the GL select screen is darker or a plain swirl on those
  themes. Their colours still follow the theme's look.
- The appear/reveal hex stencils, the TV layer and the cell windows' backdrop capture are SDL_GPU passes; on GL the grid
  appears without them.
- The Default, MLG, WEEB TRASH, Downward Spiral DMCA and Rhythm Game themes look nearly the same on both (they use a preset
  backdrop either way).

Because of that the GL "backdrop" column is the preset backdrop on every theme, and the SDL_GPU column is each theme's real
backdrop (SSB64's and Smash 4 trophy rain's are the heaviest on CPU, 0.8-1.4 ms).

## LOW tier: the lighter menus

At LOW (the menus' level 4 or worse: `PerfKnobs.menu_lite`; HIGH and MEDIUM and every capture are unchanged):

- the pop-out pictures' soft drop shadow is left out (`pop_shadow`: one more blurred draw of each popped-out picture);
- the shell's flag backdrop builds its strands every other frame (the laptop section below);
- on GL, a preset backdrop is drawn at half the window's size and scaled up (the laptop section);
- a preset backdrop redraws its flames, 3D scene and bloom every other frame (`update_every` 2; the grade, with its grain,
  still every frame) with its scene at no more than the window's resolution (supersample 1).

The look change is small: the pop-outs lose their shadow on the neighbouring cells, and the flames move at 30 updates a
second. Mac GL, level 0 (after) -> LOW, select screen (`macgl_a2/` vs `macgl_low/`; 5-8% of pixels differ, mostly the
shadows' soft edges):

| screen | theme | frame ms | backdrop cpu | grid cpu | panels cpu | text cpu | gpu ms | grid gpu | other (shell) cpu |
| css | default | 5.89 -> 4.64 | 0.62 -> 0.52 | 3.03 -> 2.29 | 0.90 -> 0.75 | 1.03 -> 0.84 | 2.24 -> 1.62 | 1.04 -> 0.41 | 0.07 -> 0.05 |
| css | brawl | 5.66 -> 4.88 | 0.58 -> 0.53 | 3.01 -> 2.45 | 0.83 -> 0.77 | 0.95 -> 0.86 | 2.13 -> 1.66 | 1.04 -> 0.43 | 0.07 -> 0.06 |
| css | melee | 5.79 -> 5.03 | 0.60 -> 0.56 | 3.01 -> 2.47 | 0.88 -> 0.80 | 0.99 -> 0.92 | 2.18 -> 1.71 | 1.04 -> 0.42 | 0.07 -> 0.07 |
| css | ssb64 | 5.62 -> 5.03 | 0.59 -> 0.55 | 2.92 -> 2.48 | 0.84 -> 0.80 | 0.97 -> 0.92 | 2.15 -> 1.71 | 1.04 -> 0.43 | 0.07 -> 0.06 |
| css | sm4sh | 5.78 -> 5.30 | 0.60 -> 0.58 | 3.06 -> 2.64 | 0.84 -> 0.83 | 0.97 -> 0.96 | 2.16 -> 1.80 | 1.05 -> 0.46 | 0.07 -> 0.07 |
| css | ultimate | 5.70 -> 5.42 | 0.59 -> 0.59 | 3.04 -> 2.70 | 0.84 -> 0.86 | 0.95 -> 0.96 | 2.13 -> 1.77 | 1.04 -> 0.44 | 0.07 -> 0.07 |
| css | trophy_rain_brawl | 5.48 -> 5.19 | 0.58 -> 0.57 | 2.85 -> 2.54 | 0.82 -> 0.82 | 0.93 -> 0.95 | 2.11 -> 1.76 | 1.02 -> 0.43 | 0.07 -> 0.07 |
| css | trophy_rain_melee | 5.63 -> 5.42 | 0.60 -> 0.60 | 2.91 -> 2.61 | 0.85 -> 0.87 | 0.96 -> 1.03 | 2.15 -> 1.83 | 1.03 -> 0.44 | 0.07 -> 0.07 |
| css | trophy_rain_sm4sh | 6.11 -> 6.05 | 0.64 -> 0.64 | 3.15 -> 2.71 | 0.92 -> 0.99 | 1.06 -> 1.15 | 2.27 -> 3.76 | 1.05 -> 0.73 | 0.07 -> 0.09 |
| css | half_n_half | 5.66 -> 6.36 | 0.60 -> 0.69 | 2.92 -> 2.96 | 0.86 -> 1.03 | 0.97 -> 1.27 | 2.21 -> 2.40 | 1.04 -> 0.52 | 0.07 -> 0.07 |
| css | mlg | 5.76 -> 5.72 | 0.61 -> 0.63 | 3.02 -> 2.75 | 0.85 -> 0.91 | 0.98 -> 1.10 | 2.19 -> 1.92 | 1.04 -> 0.45 | 0.06 -> 0.07 |
| css | downward_spiral_dmca | 5.54 -> 5.86 | 0.59 -> 0.62 | 2.89 -> 2.77 | 0.83 -> 0.97 | 0.94 -> 1.14 | 2.13 -> 2.17 | 1.03 -> 0.49 | 0.06 -> 0.07 |
| css | weeb_trash | 5.61 -> 5.61 | 0.60 -> 0.60 | 2.93 -> 2.54 | 0.84 -> 0.95 | 0.95 -> 1.01 | 2.14 -> 3.61 | 1.03 -> 0.69 | 0.06 -> 0.08 |
| css | subspace | 5.49 -> 5.60 | 0.58 -> 0.60 | 2.87 -> 2.60 | 0.83 -> 0.92 | 0.92 -> 1.05 | 2.12 -> 2.88 | 1.04 -> 0.61 | 0.07 -> 0.08 |
| css | rhythm_game | 5.43 -> 5.48 | 0.57 -> 0.61 | 2.83 -> 2.63 | 0.82 -> 0.90 | 0.92 -> 1.04 | 2.11 -> 1.84 | 1.03 -> 0.44 | 0.07 -> 0.06 |

The grid's GPU time falls by more than half (1.0 -> 0.4 ms on most themes). The backdrop barely moves on the Mac: its
full-resolution grade, which still runs every frame, is most of its cost there; the laptop's fill rate is where the halved
flame passes should show. The rows from trophy_rain_sm4sh on were measured while other agents' load peaked and are noisy
(the stage select, re-measured quietly, is 0.85 -> 0.81 ms GPU at LOW). On SDL_GPU the tier is HIGH unless the player picks
LOW (no probe there), and its LOW select screen's grid CPU is 2.0 -> 1.7 ms.

## The low-end laptop (GL, 1366x768)

Haswell Celeron 2957U and HD Graphics (Mesa 21.3.2, GL 4.5 core: `SM_GFX=gl`), the app built there with `SM_DEV_TOOLS=ON`
(the bench options are developer options) by `tools/linux/build.sh sync engine`, run headless by uiperf.py through a wrapper
with run.sh's environment. "Before" is release at dbf150cec (the commit before this branch's merge) with only the
instrumentation commit (6b2b3cfc4) applied; "after" is release with the merge; LOW is "after" with `$SM_PERF_TIER=low`; "LOW (half-size backdrop)" adds commit 552efae02. The
panel was switched off (DPMS) throughout; the benches never wait on a swap (swap 0.00 ms in every row), so DPMS doesn't
change these numbers. A windowed run's vsync pacing was not tried (the captures never open a window).

The game files and the import cache are on its SD card (`/mnt/smash_stuff`, `/mnt/smashengine_cache_linux`; uiperf's output
went there too, the internal disk being nearly full). The select and stage screens ran with all five games over the 15 room
themes (one warm-up run first, so Ultimate's import wasn't in anyone's numbers). The panels' live models hadn't loaded by the
capture (the laptop's loads are slower than the 240 ticks), so the panels are their placeholders in every column.

### Select and stage screens

Select screen: frame ms / GPU ms / backdrop GPU ms / grid CPU ms

| theme | before | after | LOW (first) | LOW (half-size backdrop) |
|---|---|---|---|---|
| default | 17.1 / 16.2 / 9.9 / 12.3 | 15.7 / 14.8 / 9.7 / 9.8 | 15.7 / 14.9 / 9.7 / 10.1 | 14.9 / 14.0 / 5.3 / 10.5 |
| brawl | 18.1 / 16.8 / 9.9 / 13.0 | 16.4 / 15.2 / 9.7 / 10.4 | 16.5 / 15.3 / 9.7 / 10.5 | 14.5 / 13.3 / 5.0 / 10.6 |
| melee | 17.6 / 16.6 / 9.9 / 12.8 | 15.6 / 14.7 / 9.7 / 9.8 | 15.6 / 14.7 / 9.7 / 9.8 | 13.8 / 13.0 / 4.9 / 9.8 |
| ssb64 | 17.4 / 16.4 / 9.9 / 12.5 | 15.6 / 14.8 / 9.7 / 9.8 | 15.6 / 14.7 / 9.7 / 9.8 | 13.5 / 12.7 / 4.8 / 9.6 |
| sm4sh | 18.3 / 17.0 / 9.9 / 13.2 | 16.4 / 15.2 / 9.7 / 10.3 | 16.5 / 15.3 / 9.6 / 10.5 | 14.3 / 13.1 / 4.9 / 10.5 |
| ultimate | 17.3 / 16.4 / 9.9 / 12.5 | 15.6 / 14.7 / 9.7 / 9.7 | 15.6 / 14.8 / 9.6 / 9.9 | 13.6 / 13.0 / 4.9 / 9.7 |
| trophy_rain_brawl | 17.4 / 16.4 / 9.9 / 12.5 | 15.5 / 14.6 / 9.7 / 9.6 | 15.6 / 14.7 / 9.7 / 9.8 | 13.3 / 12.7 / 4.8 / 9.6 |
| trophy_rain_melee | 17.3 / 16.4 / 9.9 / 12.5 | 15.7 / 14.8 / 9.7 / 9.9 | 15.7 / 14.8 / 9.7 / 9.9 | 13.7 / 12.9 / 4.9 / 9.8 |
| trophy_rain_sm4sh | 17.5 / 16.5 / 9.9 / 12.6 | 15.7 / 14.9 / 9.7 / 10.0 | 15.8 / 14.9 / 9.7 / 10.0 | 13.9 / 13.2 / 5.0 / 10.0 |
| half_n_half | 17.2 / 16.4 / 10.2 / 12.1 | 16.0 / 15.1 / 10.0 / 10.1 | 15.8 / 15.0 / 10.0 / 9.8 | 13.7 / 13.0 / 4.9 / 9.7 |
| mlg | 17.2 / 16.3 / 9.9 / 12.3 | 15.7 / 14.9 / 9.7 / 10.0 | 15.6 / 14.7 / 9.6 / 9.8 | 13.5 / 12.9 / 4.9 / 9.8 |
| downward_spiral_dmca | 17.2 / 16.3 / 9.9 / 12.3 | 15.7 / 14.9 / 9.7 / 10.0 | 15.6 / 14.7 / 9.7 / 9.7 | 13.7 / 13.1 / 5.0 / 9.9 |
| weeb_trash | 17.2 / 16.4 / 9.9 / 12.3 | 15.6 / 14.7 / 9.7 / 9.8 | 15.7 / 14.8 / 9.7 / 9.9 | 13.2 / 12.6 / 4.8 / 9.5 |
| subspace | 17.3 / 16.4 / 9.8 / 12.6 | 15.7 / 14.8 / 9.7 / 9.9 | 15.7 / 14.8 / 9.7 / 10.0 | 13.5 / 12.8 / 4.7 / 9.8 |
| rhythm_game | 17.4 / 16.5 / 9.9 / 12.6 | 15.7 / 14.8 / 9.7 / 9.8 | 15.7 / 14.9 / 9.7 / 10.0 | 13.9 / 13.2 / 5.0 / 9.9 |

Stage select: frame ms / GPU ms / backdrop GPU ms / grid CPU ms

| theme | before | after | LOW (first) | LOW (half-size backdrop) |
|---|---|---|---|---|
| default | 13.2 / 12.0 / 9.7 / 4.0 | 13.0 / 11.9 / 9.6 / 3.3 | 12.9 / 11.9 / 9.6 / 3.2 | 7.0 / 5.9 / 3.5 / 2.8 |
| brawl | 13.1 / 11.9 / 9.6 / 3.9 | 12.9 / 11.9 / 9.6 / 3.2 | 12.9 / 11.9 / 9.6 / 3.3 | 7.4 / 6.3 / 3.7 / 2.9 |
| melee | 13.2 / 11.9 / 9.6 / 3.9 | 12.9 / 11.9 / 9.6 / 3.3 | 12.8 / 11.8 / 9.6 / 3.2 | 7.2 / 6.1 / 3.6 / 2.8 |
| ssb64 | 13.2 / 11.9 / 9.7 / 3.9 | 12.9 / 11.9 / 9.6 / 3.2 | 12.9 / 11.9 / 9.6 / 3.3 | 7.0 / 5.9 / 3.5 / 2.7 |
| sm4sh | 13.2 / 11.9 / 9.7 / 4.0 | 12.9 / 11.9 / 9.6 / 3.2 | 12.9 / 11.9 / 9.6 / 3.3 | 7.1 / 6.0 / 3.6 / 2.8 |
| ultimate | 13.3 / 11.9 / 9.7 / 3.9 | 13.0 / 11.9 / 9.6 / 3.3 | 12.9 / 11.9 / 9.6 / 3.3 | 7.2 / 6.1 / 3.6 / 2.9 |
| trophy_rain_brawl | 13.2 / 11.9 / 9.7 / 3.9 | 13.0 / 11.9 / 9.6 / 3.3 | 12.9 / 11.9 / 9.6 / 3.3 | 7.2 / 6.2 / 3.7 / 2.9 |
| trophy_rain_melee | 13.2 / 11.9 / 9.6 / 3.9 | 12.9 / 11.9 / 9.6 / 3.3 | 12.9 / 11.9 / 9.6 / 3.4 | 7.1 / 6.1 / 3.6 / 2.8 |
| trophy_rain_sm4sh | 13.1 / 11.9 / 9.6 / 3.8 | 12.9 / 11.9 / 9.6 / 3.3 | 13.0 / 11.9 / 9.6 / 3.3 | 7.2 / 6.1 / 3.6 / 2.8 |
| half_n_half | 13.3 / 12.2 / 9.9 / 3.9 | 13.1 / 12.2 / 9.9 / 3.2 | 13.0 / 12.2 / 9.9 / 3.2 | 7.2 / 6.1 / 3.7 / 2.8 |
| mlg | 13.2 / 11.9 / 9.7 / 3.9 | 12.9 / 11.9 / 9.6 / 3.3 | 12.9 / 11.9 / 9.6 / 3.3 | 7.1 / 6.1 / 3.6 / 2.8 |
| downward_spiral_dmca | 13.1 / 11.9 / 9.6 / 3.9 | 12.9 / 11.9 / 9.6 / 3.3 | 12.9 / 11.9 / 9.6 / 3.3 | 7.1 / 6.0 / 3.6 / 2.8 |
| weeb_trash | 13.3 / 12.0 / 9.7 / 3.9 | 12.9 / 11.9 / 9.6 / 3.3 | 12.8 / 11.9 / 9.6 / 3.3 | 7.1 / 6.0 / 3.6 / 2.8 |
| subspace | 13.3 / 12.0 / 9.7 / 4.0 | 13.0 / 11.9 / 9.7 / 3.4 | 13.0 / 11.9 / 9.6 / 3.4 | 7.1 / 6.0 / 3.6 / 2.8 |
| rhythm_game | 13.2 / 12.0 / 9.7 / 3.9 | 13.0 / 11.9 / 9.6 / 3.3 | 12.8 / 11.9 / 9.6 / 3.2 | 7.2 / 6.2 / 3.6 / 3.0 |

- **The frame is about half GPU-bound, half CPU-bound.** After the GL upload fix the grid's CPU is 9.6-10.6 ms (12.1-13.2
  before), and the GPU 14.6-15.3 ms (16.2-17.0 before). The select screen went from 17.1-18.3 to 15.5-16.4 ms a frame.
- **The preset backdrop was the largest single cost**: 9.6-10.2 ms of GPU on every theme. On GL every theme draws a preset
  backdrop, so its cost barely depends on the theme. The stage select is mostly backdrop: 9.6-9.9 of its 11.9-12.3 ms of GPU.
- **The first LOW changed nothing on the laptop.** Same frame times and the same pixels. The clock is frozen in captures,
  so flames redrawn every other frame look the same. The scene was already at or under supersample 1. And no pop-out shadow
  was drawn in these captures.
- **So LOW now draws the preset backdrop at half the window's size on GL** and scales it up with a linear blit
  (`bg_render_small`; commit 552efae02). The backdrop's GPU time falls 9.7 -> 4.7-5.3 ms on the select screen and 9.7 ->
  3.5-3.7 ms on the stage select. The stage select goes from 12.9-13.1 to 7.0-7.4 ms a frame, and the select screen from
  15.5-16.4 to 13.3-14.9. The rest of the select screen's GPU time moves into the grid's timer (from 3.0 to 4.9-5.4 ms:
  the same work, now measured where the GPU catches up), so its GPU total falls by about 2 ms, not 5. The look: the
  backdrop is softer, and its grain is coarser (12.6% of the default select screen's pixels differ by more than 2%).
  HIGH and MEDIUM, SDL_GPU and captures are unchanged.

### Shell pages

The shell pages ran before the SD card was mounted, with no games in the library (GAMES 0).

| page | before: frame / GPU ms | after | LOW | shell bg CPU / GPU ms (before, after, LOW) |
|---|---|---|---|---|
| home | 8.90 / 5.45 | 8.27 / 5.42 | 4.88 / 4.25 | 7.09 / 4.42, 7.09 / 4.41, 3.69 / 3.46 |
| games | 20.05 / 13.96 | 8.44 / 5.61 | 5.17 / 4.43 | 7.08 / 10.24, 7.15 / 4.04, 3.74 / 3.20 |
| settings | 8.99 / 8.01 | 9.16 / 5.77 | 5.64 / 4.81 | 7.14 / 6.17, 7.14 / 4.45, 3.66 / 3.68 |

- The games page's icon layers (the layer cache above) were 12.5 ms of the laptop's CPU frame: 20.1 -> 8.4 ms.
- What's left on every shell page is the flag backdrop: 7.1 ms of CPU building its strands and about 4.4 ms of GPU drawing
  them, most of the frame. So at LOW the flag now builds its strands every other frame and draws the kept vertices between
  (on GL from a buffer of their own, no upload; `flag_set_lite`): 7.1 -> 3.7 ms CPU, the frame 8.3-9.2 -> 4.9-5.6 ms. The
  strands move at 30 updates a second instead of 60; HIGH and MEDIUM and captures are unchanged.

## What's left

- **The laptop's select screen is still CPU-heavy**: the grid's 10 ms of CPU is most of its frame. It goes to the pop-out
  clipping, the per-picture draws and the GL driver's submission. Batching the cells' pictures into fewer draws is the next
  step there.
- **The grid's remaining CPU** (SDL_GPU ~2 ms, GL ~3 ms at 2560x1440): the pop-outs' convex clipping (`clip_convex`,
  `bake_pop_pieces`, about 10% of the select screen's main thread), the per-picture portrait draws, outlines and rotated name
  text. Caching each cell's pop-out pieces while the layout holds would take the clipping out.
- **GL text** still costs ~1 ms of CPU a frame on the select screen (the batch breaks at every text flush).
- **The results screen** wasn't measured: it needs a played match (`$SM_SHOT_RESULTS` counts ticks into it, but a match must
  end first).
