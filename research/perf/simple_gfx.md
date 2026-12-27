# SIMPLE graphics: the stage as flat shapes

An opt-in way to draw a match for machines that can't hold 60 fps on the full look, and for players who want a high refresh
rate (2026-12-24, branch SIMPLE-GFX). SETTINGS > VIDEO > GRAPHICS: FULL / SIMPLE (`gfx.simple` in the settings file,
`--graphics full|simple` or `$SM_GRAPHICS` for a run). The quality governor and AUTO never choose it; it is presentation only.
The design and its rules are in FRONTEND §3.9 "Simple graphics"; this file holds the measurements.

## What SIMPLE draws

The same for all five games, because every importer produces the same `Stage` (sm_stage.h). `simplegfx.c` reads the World's
stage view each frame (`world_stage_view`: moving platforms where they are, objects that are off left out) and draws:

- solid ground: each closed loop of collision lines (floor, wall, ceiling, wall, linked by `prev` / `next`) filled as a
  polygon (ear clipping, collinear corners dropped), shaded from a cool grey at its top to a darker one at its bottom;
- a floor not on a closed loop: a slab down to the ceiling under it, or a fixed depth;
- drop-through floors (`SM_SURF_PASS`): a thin teal slab with a light top edge;
- the floors' tops as light bands, walls as lighter edges (darker where there's no wall jump), ceilings as darker undersides;
- ledges (`SM_SURF_LEDGE_L/R`) as small yellow squares;
- the blast zone as four faint red lines;
- stage entities that have hitboxes (`SM_KIND_STAGE`): a cross at their root and their hurt and hit boxes, as the debug
  view draws them (`debug_draw_stage_entities`).

Sizes are fractions of the stage's collision width, so every game's units read the same. One tri2d batch (the program the HUD's
movies already use); no pipeline of its own.

Not drawn: the stage's models, backgrounds, its effects (`app_effects_set_stage_hidden_fn`), lights' look, reflections, fog,
shadows (`PERF_SHADOWS_OFF`), bloom, the theme's stage silhouette, the stage cycle's wipe. Fighters, items, projectiles, the
fighters' effects and the HUD are unchanged.

The stage is still imported, uploaded and animated on the CPU (its animation drives collision objects in some games, and a
player can switch back to FULL in a match). What changes for loading: the stage's meshes are uploaded with
`mesh_set_lazy_programs` on, so their material programs are not queued for the loading screen's build; they would be compiled
on first draw, which never happens in SIMPLE.

Where it does not apply (FULL is drawn): the look presets, stage-only views, the victory mask, split screen, the day scene and
the MLG theme's own stage.

## The sim is unaffected

`--seed 7`, Mario vs Fox, CPU level 9, 1500 ticks, each game (SSB64 Dream Land, the others Battlefield): a match recorded
in FULL (`--record`) replayed in SIMPLE (`--replay`) reports no divergence in any game, every one of the 1500 ticks' checksums
the same (and the tick-0 snapshot); SSB64's SIMPLE recording replayed in FULL likewise. A recording with 16 bytes flipped is
caught (diverged at tick 712), so the check is live. Two recordings of the "same" match in FULL and SIMPLE are byte-identical
in Melee; in the other games they differ, and so do two FULL recordings of Ultimate: an input on lane 0 lands on a different
tick near the start (a wall-clock-timed event in a CPU-only headless run, `--no-pads`), not anything the graphics do. The
replays settle it. `NETPLAY_BUILD_ID` is unchanged.

## The Mac (Apple M-series, SDL_GPU, headless, vsync off)

1280x720 window size, 1800 session ticks, Mario vs Fox on Final Destination (SSB64: Dream Land), and Mario, Fox, Link and Samus
on Battlefield (SSB64: Dream Land). Match frames only, the first 120 skipped (tools/linux/benchsum.py). The machine was
shared with other work (the numbers are noisy; the first pass, before the lazy programs, had runs with 25 ms stalls from
elsewhere). Load: "match start" ms after the process started, warm caches (the driver's program cache and the import cache),
and the programs built by the match's start.

| game | players | FULL fps | SIMPLE fps | FULL p50 / p99 ms | SIMPLE p50 / p99 ms | programs built FULL / SIMPLE | load FULL / SIMPLE ms |
|---|---|---|---|---|---|---|---|
| SSB64 | 1v1 | 1867 | 3236 | 0.5 / 0.8 | 0.3 / 0.5 | 13 / 6 | 359 / 322 |
| SSB64 | 4P | 1069 | 2300 | 0.9 / 1.5 | 0.4 / 0.7 | 16 / 9 | 332 / 332 |
| Melee | 1v1 | 658 | 1475 | 1.4 / 2.8 | 0.6 / 1.2 | 51 / 38 | 415 / 402 |
| Melee | 4P | 606 | 813 | 1.6 / 2.2 | 1.2 / 1.9 | 55 / 43 | 450 / 402 |
| Brawl | 1v1 | 568 | 980 | 1.7 / 2.5 | 1.0 / 1.8 | 50 / 22 | 446 / 412 |
| Brawl | 4P | 417 | 701 | 2.4 / 3.2 | 1.4 / 2.1 | 61 / 27 | 494 / 471 |
| Smash 4 | 1v1 | 618 | 1135 | 1.6 / 2.4 | 0.9 / 1.4 | 16 / 4 | 741 / 717 |
| Smash 4 | 4P | 260 | 837 | 3.8 / 5.4 | 1.2 / 2.0 | 25 / 5 | 906 / 907 |
| Ultimate | 1v1 | 140 | 908 | 7.2 / 9.8 | 1.0 / 2.4 | 41 / 13 | 1179 / 970 |
| Ultimate | 4P | 118 | 488 | 8.5 / 11.7 | 1.9 / 4.4 | 34 / 15 | 1782 / 1592 |

Mesh draws a frame (SM_MESH_STATS) FULL -> SIMPLE: SSB64 1v1 99 -> 49, Melee 1v1 253 -> 109, Brawl 4P 292 -> 107, Smash 4 4P
232 -> 76, Ultimate 4P 692 -> 131.

GPU time: the SDL_GPU backend has no timer queries (gpuprof.c: CPU phases only), so it was measured on the GL backend
(`SM_GFX=gl`, the same runs at 1200 ticks); see "GPU sections" below.

With the driver's program cache cold (the first pass, before the stage's programs were lazy: the stage's programs were still
built but nothing else changed), the shader-program share of the load was FULL -> SIMPLE: Brawl 4P 914 -> 5 ms, Smash 4 4P
1367 -> 5 ms, Ultimate 1v1 708 -> 0 ms, Melee 4P 751 -> 293 ms (that pass's "match start": Brawl 4P 1418 -> 471 ms, Smash 4
4P 2221 -> 896 ms, Ultimate 1v1 1991 -> 1032 ms). The stage's programs are the bulk of a cold first match in the HD games.

## The laptop (2014 Celeron 2957U, Haswell HD, Mesa i965, GL)

The laptop of research/perf/lowend_linux.md. Its SD card (the game images and its import cache) was not mounted this time
(the card is there, mounting it needs the owner), and the internal disk has 1.2 GB free, so only SSB64 ran: its ROM copied
to the laptop for the run and removed after, a scratch import cache. The four other games are not measured here.

60 Hz with vsync, quality level 0 pinned (`SM_PERF_LEVEL=0`, `SM_PERF_DIV=1`: the governor can't step the scale or the frame
rate), `SM_GPU_PROF=1`, 2400 session ticks, Dream Land.

| run | fps | frame p50 / p99 ms | frames over 25 ms | max frame ms | GPU ms a frame (avg / worst) | load ms |
|---|---|---|---|---|---|---|
| 1v1 FULL | 58.6 | 16.7 / 19.1 | 3 | 933 | 3.88 / 7.78 | 7961 |
| 1v1 SIMPLE | 60.0 | 16.7 / 18.8 | 1 | 34.5 | 1.20 / 3.42 | 628 |
| 4P FULL | 51.4 | 16.7 / 19.9 | 6 | 2317 | 4.23 / 8.52 | 6842 |
| 4P SIMPLE | 60.0 | 16.6 / 20.3 | 1 | 34.6 | 2.55 / 9.50 | 666 |

GPU sections, 1v1: FULL clear 0.57, stage bg 1.78, stage 0.11, shadows 0.02, fighters 0.24, stage fg 1.00, effects 0.13, HUD
0.04 ms; SIMPLE clear 0.52, stage (the flat shapes) 0.21, fighters 0.28, effects 0.14, HUD 0.04 ms. SSB64 already ran near 60
in FULL on this machine; SIMPLE takes two thirds of its GPU time away and holds 60 in 1v1 and 4P with no hitches. FULL's long
frames are its first shadow (a 660 ms program compile in the match) and the stage's background programs; SIMPLE has neither.

Cold program cache (Mesa's shader cache removed before the run): both modes spent 21.6 s on 12 programs before the match
(the fighters', effects' and HUD's: about 2 s each on this driver). SSB64's stage shares its programs with its fighters, so
SIMPLE saves nothing there in SSB64; the HD games, whose stages bring their own materials, are where the cold-load saving is
(the Mac's cold numbers above).

## GPU sections (the Mac, GL backend)

`SM_GFX=gl SM_GPU_PROF=1`, vsync off, 1200 session ticks, the same matches. GPU ms a frame (average over the last 300 match
frames), and the sections over 0.1 ms:

| game | players | FULL fps / GPU ms | SIMPLE fps / GPU ms | FULL's big sections | SIMPLE's |
|---|---|---|---|---|---|
| SSB64 | 1v1 | 1158 / 0.81 | 2106 / 0.34 | stage bg 0.17, stage fg 0.10, effects 0.21, HUD 0.22 | effects 0.14, HUD 0.12 |
| SSB64 | 4P | 786 / 0.82 | 1445 / 0.41 | stage bg 0.22, fighters 0.17, stage fg 0.12, HUD 0.15 | fighters 0.18, HUD 0.14 |
| Melee | 1v1 | 540 / 1.09 | 1091 / 0.39 | stage bg 0.39, stage 0.31, shadows 0.21 | fighters 0.21 |
| Melee | 4P | 310 / 1.43 | 616 / 0.82 | stage bg 0.24, stage 0.23, shadows 0.33, fighters 0.29 | fighters 0.33, HUD 0.27 |
| Brawl | 1v1 | 502 / 1.09 | 964 / 0.57 | stage bg 0.62, stage 0.23, shadows 0.14 | fighters 0.18, effects 0.25 |
| Brawl | 4P | 339 / 1.93 | 633 / 0.67 | stage bg 0.53, stage 0.46, shadows 0.23, fighters 0.19 | fighters 0.24, ui 0.23 |
| Smash 4 | 1v1 | 634 / 1.43 | 1310 / 0.50 | stage 0.55, fighters 0.25, HUD 0.27 | fighters 0.24, HUD 0.12 |
| Smash 4 | 4P | 333 / 2.85 | 804 / 0.75 | stage bg 1.26, stage 0.72, shadows 0.26, HUD 0.48 | fighters 0.39, HUD 0.19 |
| Ultimate | 1v1 | 188 / 4.55 | 867 / 0.67 | stage 0.91, effects 1.35, ui 0.84, HUD 0.75 | fighters 0.30, ui 0.14 |
| Ultimate | 4P | 124 / 6.10 | 537 / 1.09 | stage bg 0.87, stage 1.61, effects 1.35, ui 0.79, HUD 0.72 | fighters 0.45, effects 0.27 |

The flat stage costs 0.01-0.06 ms in every game. What SIMPLE leaves is the fighters (0.07-0.45 ms), their effects and the HUD.
Ultimate's FULL "effects" section (1.35 ms) drops to 0.08-0.27 ms with the stage's effects hidden; its "ui/css" and "hud"
sections drop too (0.84 -> 0.14 and 0.75 -> 0.12 ms in 1v1), with bloom off; which passes those sections hold in FULL was not
broken down further. (Smash 4 4P
FULL is from a second run: the first one's match never started, waiting on "assets NOT READY" for the whole run with every
importer job done. Not seen again in that or any other run; FULL is the unchanged path, so it is a separate loading issue,
not this change's.)

## Left

- The laptop's other four games, once its card is mounted: the goal of 60 fps in every game's 1v1 SIMPLE is shown for SSB64
  only. On the Mac every game's SIMPLE frame is under 2.5 ms at p99 in 1v1.
- Fighters keep their normal lighting path: no cheaper shading variant was added (the fighters are not the cost; see the GPU
  sections).
- The fighters' effects are unchanged: gameplay-relevant and decorative alike (Smash 4's smoke and hit flashes still draw).
- Hazards are drawn only when the sim has them as stage entities with hitboxes; most stage hazards are not simulated, and
  Brawl's stage attacks (Green Hill's post) are not drawn.
- The stage is still imported, uploaded and animated; a SIMPLE-only skip of the stage's import would shorten a cold first match
  further but makes switching back to FULL in a match a load.
- The governor's learned levels (`perf.<game>`) are shared between FULL and SIMPLE, so SIMPLE may start a game at a level the
  FULL look needed.
- A stage uploaded in SIMPLE and drawn later in FULL (the player switches mid-match, or the model cache keeps the stage for
  the next match) builds its programs on its first FULL frame: a hitch, as before the loading screen built programs.
