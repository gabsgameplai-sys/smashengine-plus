# MLG 420 BLAZE IT: the theme's design (2026-12-14)

A weird theme (night only, no stage select: data/themes/README.md "Weird themes"), and the first with a cinematic final blow. This page is
the design and where each part lives; status notes go at the end. All media is the player's own: `tools/themes/mlg_import.py SRC` converts
it into `data/themes/mlg/media/` (never committed); `theme.toml` and `pack.toml` are committed.

## Look

- One background for the select screen and the set stage (`background = "mlg"`): a swirling rainbow gradient with the theme's pictures
  raining over it, among them a short looping clip keyed from its black ground.
- The set stage is, for now, a plain silhouette of an existing stage against that background (`[stage_mod] silhouette`): collision is the
  game's own, only the drawing changes.
- Everyone wears the sunglasses.

## Sound

- Menus: the menu track from 1:30. Matches: one of the set tracks at random. The final blow's track belongs to the cinematic; the victory
  screen's is only for a match that ends without it.
- The sound pack (`pack.toml`): clips layered over the games' own sounds (only the menus' accept and back replace theirs): hits by
  strength, whiffed swings by strength, jumps, dodges, grabs, deaths, KOs, respawns, the match's start, and stray ones.
- A hit also flashes the hit marker at the point of contact.
- The pack's event cues and markers are silent through the cutscenes: the final blow's cinematic from its first tick (the final hit's own cues and marker
  included), the lap after the decision and the winner's scene (audio.c pack_emit: FsState.closeup_kind == VTC_MLG, FsState.cine_end). The scenes' own
  scripted cues (the crowd, quickscope, the blast, the winner's jump) are not events and play. The rewind's intro (the KO's blast) keeps its event cue.
- From the freeze to the shot only the song is heard (the player, 2026-12-21: "the hit crowd cheer audio still plays in the buildup scenes"): the stills'
  contacts no longer play the pack's hit_medium (a crowd clip from the same video as the crowd_long ones), the crowd no longer starts at the run-up, and
  whatever the match's cues left playing (a rewind's KO cheer, a hit's crowd clip) fades over 0.25 s as the song starts (packplay_release_all).
  Over it, on the hit that starts the cinematic (a rewind's KO), the pack's quickscope plays once (the player, 2026-12-26: the hit had gone silent
  since its own cues were gated on 2026-12-14); a seek into the cinematic's middle doesn't play it.
- The crowd (crowd_long: one of the player's three long hype clips, by the match's seed) starts as the scope comes into focus (MLG_POV, 42.00 s), plays to
  the pause (MLG_RETURN), is silent through it and goes on from where it was at the resume (audio.c mlg_crowd: its place a pure function of the close-up
  tick, so a seek restarts it in the right place), then plays out. At 2.2 times the cue's level, about 4 dB under the song.

## Chaos: the match itself (MLG-CHAOS, 2026-12-20)

`[chaos]` in theme.toml (`shake`, `hue`, `blasts`, 0..2; the keys are listed in engine/frontend/theme.h), drawn by `app/mlgchaos.[ch]`, presentation only (no sim, snapshot or
netplay change). The hits come from the pack's detector (packtrig.h, its own PackTrig) run in effects.c's step hook, kept in a ring keyed by the World's
tick (a resimulated tick rewrites its entry; one hit a victim a tick, the strongest). Strength k = max(knockback / the game's KO knockback, damage / 30),
0..1.5; a KO counts 1.9. Off through the final blow's cinematic, the rewind and the winner's scene (`FsState.closeup`, `cine_end`).
- Camera (`mlgchaos_camera`, main.c after the close-up camera, stacked on the KO rumble and the games' own quakes; not under the pause camera): three
  slow sines a channel (1.6 % of the half height, 0.7 degree roll), a kick per hit in a direction of its own rattling out over ~7 ticks (7.5 % x k), a
  punch-in for k >= 0.5 (lens narrowed up to 22 % in 2 ticks, eased back over ~10, pulled 30 % toward the hit). Capped: 16 % offset, 5 degrees, 0.68 lens.
- Rainbow (`mlgchaos_hue` through `app_effects_overlay` into `MeshOverlay.hue`; mesh_gl.c `ov_hue`, both backends): the shaded colour's OKLab
  chroma plane turned, its chroma x1.35 and a wash of the hue's own colour (so white and grey bodies cycle too), 36 + 84 k ticks, 0.11 + 0.2 k radians a
  tick, eased out. Every game's fighters (all five draw paths take the overlay source).
- Blasts (`mlgchaos_derive`): each hit's effects into the attacker's game's adapter (the victim's when the attacker's game has none), at the contact,
  pushed back 0.9 of the victim's height (depth-tested behind the fighters). None of them carries a sound (sounds are separate events). At most 4
  hits blasted in 30 ticks. A tier starts up to 3 effects together (a flash and a burst). small k < 0.25, medium < 0.55, big (sizes at k 0 .. 1.5):
  - SSB64: SparkleWhiteMultiExplode (the Bob-omb's) 1.1 .. 2.6 / 1.4 .. 3.2 / 1.7 .. 3.5, big + SparkleWhiteDead 2.5 .. 3.7 (the white star).
  - Melee (no size argument): gfx 0x40E / 0x40F (the largest common explosion) / 0x40F + 0x410 (the Bob-omb's, with its white flash).
  - Brawl: ef_common 76 PtcCommonClackerBomb (a flash and a blue sphere) / 77 PtcCommonBombE (white flash, fireball) / both, BombE 0.9, Clacker 1.0.
  - Smash 4: common 76 PtcCommonBombE 0.45 + 136 HitNormalA3 / BombE 0.8 + 172 HitMagic / 174 PtcCommonDead2 (the KO's white starburst) 0.95 + BombE.
  - Ultimate: sys_hit_fire 0.8 + sys_explosion_flash 0.5 / sys_hit_critical 1.05 + sys_hit_fire / sys_hit_critical 1.4 + sys_hit_fire 1.4 +
    sys_dead_flash 0.4 (the KO flash spans the screen at 1).
  Rejected (MLG-BLASTS2, 2026-12-20; the candidates' strips): Smash 4 PtcCommonTogezoshellBomb (175, the blue shell's blast: a black sphere, at the
  old 0.5 + 0.9 k a large black ball over the fighters: the "black plume"), PtcCommonSmartBomb (100: a slow sphere that lingers), BombA..D and
  Ultimate sys_bomb_a..d (a fireball that ends in a dark smoke cloud as big as the blast), Ultimate sys_boss_finishhit (screen-wide red and black
  lightning, ~1 s, dark puffs), Melee 0x409 (a smoke column that never ends at a world place), Brawl SmartBomb (101, lingers), Smash 4 Dead /
  Brawl Dead (a column along the KO's line).
- Dev: `SM_CHAOS_DEBUG=1` logs each hit (tick, k, the blast chosen); captures with `SM_SHOT_WORLD_TICK=1 --shot-at`. `SM_CHAOS_BENCH="G:ID:SIZE[+G:ID:SIZE]|..."`
  (G the GameId number, ID a number or Ultimate's effect name) spawns each entry through the blast path between the first two fighters, one every
  `SM_CHAOS_BENCH_STEP` World ticks (90) from `SM_CHAOS_BENCH_T0` (240), whatever the fighters do: run it with idle fighters (no --cpus) and the
  theme's [chaos] at shake 0, hue 0, blasts 0.001 for a still camera.
- Not done: Final Smash / KO-blast effects as blasts (Melee 0x42B, Brawl ef_common 23 would need the launch angle and look too long); a per-hit sound.

## The final blow

Starts on the hit the game's own KO check says will KO the last opponent's last stock (GameModule.ko_predict). The session paces it
(FsState.closeup, VTC_MLG); `ui/mlgcine.h` is the one timeline, fitted to the song and, from FALL to the shot, to the player's own beats (two clusters of nine,
marked in the rhythm studio on 2026-12-21; `mlgcine_beat`, constants copied from the chart "GET BLAZED (cinematic)", never read at run time):

| Song | Shot | What shows |
|---|---|---|
| 18.00 | FREEZE | the hit in near-stopped time: colour drains, red and green rims, the camera creeps in, right and up |
| 22.50 | STILLS | 6 slow-motion moments of the match from dynamic cameras, graded differently; never the final blow or the seconds round it |
| 34.07 | FALL | beat 1, the 7th, staged, in the stills' grade: the victim falling in slow motion, three tilted angles cut on beats 1, 2, 3 (34.07, 34.76, 35.47) |
| 36.17 | RUN | beat 4: the winner running, three angles cut on beats 4, 5, 6 (36.17, 36.88, 37.57): straight at a close telephoto, from the side tracking, low and wide at three quarters in front; each follows one number (the run's distance), never a bone |
| 38.28 | RUNUP | beat 7: a camera close on the ledge corner and the legs, tracking the runner in and settling at the corner; one jump leaving the ground on beat 8 (38.96), a short shake and a dust ring, then time slows so the winner is still rising at the cut |
| 39.70 | SPIN | beat 9: from straight behind the winner in the double jump; the world turns about it, winding up; the close-in to the eyes keeps its old clock (from 40.50) |
| 42.00 | POV | through the winner's scope (graded), turning once a beat: the victims in the crosshair on each of beats 10 .. 18, easing as they pass, whipping round between; the crowd starts |
| 44.95 | NOSCOPE | beat 18: the shot, still turning fast: hit marker and flash on the frame, the scope gone by 0.15 s, the blast `MLG_BLAST_TICKS` after the sound (the audio reads the same constant); the full rainbow returns with the flash |
| 45.65 | REPLAY | two beats on: three moments of the winner's (hits landing on beats 46.35, 47.75, 49.15; else the final blow again, landing on 48.45), under the overlays (below, "The replay", "The moments") |
| 50.00 | RETURN | the freeze again, held: the pause (the crowd silent; the replay's overlays cleared over its first 0.17 s) |
| 51.28 | RESUME | colour and speed return; the launch, then at the KO a huge rumble and the stage bursting into its faces; the crowd goes on (no overlays) |

Then the winner: a worm's eye camera tilts up and closes in on their select pose to "This game's winner is..."; as the pose settles the
camera snaps to their face with another shot, and half a second later the name.

A KO that never comes (the prediction was wrong, or a time limit) goes back to play, and the match ends as usual.

## Adding a shot (the director, app/mlgdirector.[ch])

main.c calls only the director. `mlgdir_observe` / `mlgdir_frame` read the shot from `mlgcine_at(closeup - 1)`. FREEZE, RETURN and RESUME draw the live match
(`MLG_ROUTE_LIVE`: the director replaces the camera and the grade, the pose is interpolated across the sim's gap). STILLS and FALL..NOSCOPE are `MLG_ROUTE_OWN`:
a module draws the whole frame. Until a module is registered the director draws a placeholder card (the shot's name, song seconds, a progress bar).

To add a shot:
1. Write `app/mlg_<shot>.c` defining `const MlgShotModule mlg_<shot>_module` (`name`, `pre_frame`, `draw`, `release`; see mlgdirector.h for the `MlgShotCtx`:
   the shot's tick, length, progress, the live Sim and its previous copy, the aspect). `pre_frame` runs before `gfx_frame_begin` (offscreen targets go here, as
   nightcutout.c does); `draw` returns false to fall back to the placeholder; `release` frees GL/GPU objects (called on the match's end and at shutdown).
2. Add the file to the frontend's source list and one `case MLG_<SHOT>: return &mlg_<shot>_module;` line in `mlgdir_modules()` (commented examples are there).
3. State is derived from the tick (a seek or a rollback lands anywhere): never keep a timeline in the module; keep only caches keyed by the match count.
   No rand() and no clock: derive from synced values (the tick, the victim's slot).

Dev commands (also at the top of mlgdirector.h): `$SM_MLG=1` forces the cinematic whatever the theme; `--demo-final-blow` scripts a lead-in on P2's first stock
(jabs and up smashes for the replay's moments, +200% at 12 s so the next hit takes the stock), then a last-stock smash at 300%;
`--mlg-at 18.1,19,50.2,51.3,k20` takes `<stem>_<sec>.png` at each song second (`k<N>` is N ticks into the KO/GAME! timer). In the scripted match the decision comes
about 7 ticks after the resume, so 51.4 is not reachable: use 51.3. SSB64 needs `--stage 2` without a theme; with the theme `--theme "MLG 420 BLAZE IT"`, `SM_NIGHT=1`.

Status: the song plays from the pack's `[music] cinematic` (read in audio.c until the pack player lands), locked to the close-up tick; stage music and game sounds are
off from the hit to the resume. `FsState.cine_end` (was `_pad_end`) marks a match that ended with the cinematic. Not done: the KO's flat-shaded face burst; the
rim lights are in (postfx.c `rim_draw`, gpu backend) and show on SSB64 only as far as checked.

## The trickshot (app/mlg_trick.c: FALL .. NOSCOPE, song 33.75 to 50.00 s)

Second revision (the owner's notes on the first video): the stills' grade (`mlg_stills_grade`, the same strength as the stills, orange and teal or the
`MLG_GRADE` preset) carries through FALL, RUN, RUN-UP, SPIN and the scope and ends at the noscope's flash. The stills' letterbox is kept in FALL and RUN
and dropped from RUN-UP on. RUN's camera follows `x_start - v_run * steps` (v_run is the dry run's mean speed), so it does not bob with the body; it is framed by
the run pose's own box measured in the dry run. RUN-UP (round 2): a stationary camera close and low at the ledge corner (knee height, fov 50), its frame height `ru_V` from the fighter's drawn box
(1.7 boxes; 1.25 at the least for a short jump), the corner near the middle, the take-off's shake and a dust ring sized to the frame. The dry run
gives the first jump's height table; the shot's time map follows a *screen* height instead of a rate: a pop `H1 (1 - e^(-w/2.5))` plus a constant rise `vf w`
(w in real ticks since the take-off), inverted through the table, reaching 0.55 of the frame (at most 0.93 of the jump's height) at the cut. So the feet rise at
about 0.5 % of the frame a tick to the last frame for every fighter (0.4 % for Bowser, whose jump is short). RUN: telephoto (fov 28), level at chest height, the
frame about 1.25 run-pose boxes high. SPIN: starts 1.35 boxes behind the winner (fov 50), holds square behind for SPIN_HOLD (0.13 s) before turning and before
closing in. The jump's press (Trick.n_press) is set by the dry run so the take-off lands on beat 8 (a first pass with N_PRESS 14 measures the squat, up to three
more correct it: 41 ticks after RUNUP's cut in all five games' Marios), so the runner starts further off than the frame and RUNUP's camera tracks it in. SPIN and the scope draw no stage.
`--mlg-at` takes `t<N>` (session tick N) next to `k`, `r`, `j`, `c`; `SM_TRICK_DEBUG` prints one line per frame.

One module for the five shots (so nothing is released between them). It is fake: the match's own characters live in a small Sim of their own (the
match's assets, built from the hit's World the director hands over, never the session's), stepped from its start to the tick the cinematic's time asks for
(FALL: 0.035 step a tick, super slow motion; from RUNUP one step a tick), the draw interpolating between two worlds. A seek or a rollback restarts it.
- The winner runs, jumps and double jumps by pad input through its game's real fighter code (so each game's own clips play); a dry run on a copy
  measures the run's length and where the double jump's apex is, so the jump point sits at the stage's left edge whatever the game's speed.
- Nobody is ever moved: a game's pose matrices carry the place they were made at, so each actor is drawn in a pass of its own (the others parked as
  SM_KIND_DORMANT for the pass) with the camera shifted by (where the sim has it - where the shot wants it). The victims really fall (nothing but their own
  clip matters), the winner hangs after its apex; both are placed by script (victim_pos, winner_want).
- Camera: FALL telephoto-close on the victim; RUNUP whip (a damped spring with overshoot, shake) to a wide low view; SPIN/POV an orbit of the winner whose
  yaw (`spin_phi`) winds up from rest over a whole number of turns to beat 10, then turns once a beat, a cubic between beats whose speed at each beat is half the
  turn's mean (the victims hold in the crosshair a few frames), so it is still turning at about 1.4 turns a second at the shot, running out over 0.06 s after
  it, while the radius closes to the eyes (the close-in on its old clock: ZOOM_AT 40.50); NOSCOPE kick, the scope opens
  away (iris), a hit marker, the explosion (flash, lobes, shock rings, smoke, debris; all tri2d), bursts on 1.15 + 1.1 n s, glints on the glasses, the camera
  swinging round the blast.
- The stage is the silhouette (stagemod.c's look, redrawn here with near-plane clipping: stagemod_silhouette_draw drops a quad with a corner behind the camera),
  copies at other depths while spinning.
- Dev: `SM_TRICK_DEBUG=1` prints the geometry and the camera each frame; `SM_TRICK_FOV=n` overrides the lens and drops the scope; `SM_TRICK_NOGRADE=1`.
  `--mlg-at A:B:S` is a range (a video's frames, S = 1/60).
- Not done: the scope's lens distortion; the winner turning transparent (it is hidden near the camera: no per-fighter alpha); the raining pictures blown
  outward (the background has no hook); FALL's grade is my own warm one, to swap for STILLS'.
## The stills (app/mlg_stills.[ch], MLG_STILLS: 22.50 to 33.75 s)

Six impacts of the match, each in super slow motion (the speed 1 -/+ 0.3 of its mean of 1/14: about 1/20 at the contact to 1/10 at the ends; nine sim ticks over
the shot, the pose interpolated between ticks), a hard cut between them with a two-frame white flash, a chromatic split and a zoom punch, from a camera of its own
that keeps moving (low hero, high, dutch wide, over the shoulder, close on the victim's face, wide orbit: all six in a rotation from the session's seed), on the
silhouette stage over the theme's background, black bars.
- Which: from the match log only (nightrec_hits): damage, KO, the victim's percent, a trade; greedy, spaced 180 ticks (relaxed to 36 for a short match),
  penalties on repeating an attacker, a victim or a pair; nothing within 240 ticks before the final blow; the match's order. Fewer than six: the best ones again
  from other cameras. None: an orbit of the last stretch before the exclusion (six arcs). No log: the frozen final moment orbited.
- How: a snapshot per impact (the log's Sim at the window's start) built over the FREEZE's frames by the module's `prepare` (one still a frame, at most 120 steps);
  playing steps a pair of Sims from it. About 6 MB, freed with the shot (or when the cinematic is dropped). The game's own effects can't be replayed (the
  session's adapters run only on its own events), so the burst at the contact is this module's own. The hit marker is not drawn (SFX's drawing isn't on release).
- The cuts (ui/mlgcine.c mlgcine_still_start): moved from the even division to the strong onsets of get_blazed.ogg (24.26, 26.37, 28.13, 29.89, 32.00 s),
  each within 0.25 s of its even place; tests/resultspool.c checks the order and the distance.
- The grade: four looks in one block (mlg_stills.c kGrade), `$SM_MLG_GRADE=orange|pink|fried|green` (default orange and teal): the background desaturated to
  5 to 25%, then its luminance mapped to a colour ramp (PostGradeX shadow / light multipliers: teal to orange, magenta to cyan, red to yellow, green); the bodies
  are told apart by the scene's depth (gpu backend only) and keep most of their own colours, lifted (fsat / fgain / ftone); sharpening, the cut's chromatic
  split, the roll, the vignette, a 1.5/255 dither. Hue check on an orange frame: 83% of the saturated pixels are orange or teal (fighters included).
- Framing: each frame fits both bodies (box with room for hats and reach) into the picture by projecting them, backing off by the preset's slack; the camera's
  side is chosen once a shot among +-0..54 degrees of yaw for the least screen overlap. The face shot fits the victim's head alone.
- The hit marker (the pack's picture) is drawn at the contact on the slow clock. No sound (the pack's hit cue played at the contact until 2026-12-21: only the song now).
- Warm-up: during the FREEZE mlgdir_warm draws the tri2d pipelines and the marker invisibly, so the first still is never an empty frame.
- Dev (CPU matches): `SM_MLG=2 --quick --players G:F,G:F --cpus 1,2 --cpu-level 9 --stocks 2 --seed N` (SM_MLG=1 predicted start, 3 the rewind alone); also `--demo-long-match` (a brawl with a rising percent: `$SM_DEMO_RAMP` a step, 14 by default, 45 works for the games whose fighters don't KO as quickly) with
  `--mlg-at`; `$SM_MLG_STILLS_TRACE=1|2` logs the plan and each frame's camera.

Round 2 (FREEZE2) status:
- Rim lights: a fighters-only position capture (models_draw_scene_world_sc, which 3: no articles) and a stage-only one, taken IN render() after the frame's camera is
  known and before the scene pass opens (mlgdir_rim_capture), at the frame's camera, scale, stage window, pose and aspect (the mesh viewport is put back after).
  postfx.c kRimFS lights only a thin band inside the mask's edge (8 texels at 1280x720, a soft falloff inward): red where the outside is to the left, green
  to the right, inner edges where depth jumps. Known defect: Ultimate's capture includes parts of the fighter model the real shading draws invisible
  (a thin limb-like loop beside the pair at 22.3); the cause is not found (not the articles, not the pose interpolation, not the unit scale).
- Camera: the push is to the distance at which the two fighters fill about half the frame height (and at most ~70% of its width), eased over the 4.5 s,
  still turning 12 degrees round and 6 up (mlgdirector.c posed/push_at). The rumble has a true roll (CameraPersp.up, camera_persp_matrices).
- Background: mlgdir_bg_time slows the theme background's clock to a twentieth over the first 0.3 s, holds it to the resume and runs on from there.
- KO: for a match that ended with the cinematic victoryfx stays live (no wireframe transition: the theme's background stays) and the stage bursts into
  ~220-560 rainbow flat faces (stagemod_burst_draw) from the KO's point over the burst window (VT_START on).
- Song lock, measured (offline WAV, melee and ultimate): the song sits a constant 16.5 ms (one tick) early at song seconds 19, 22.5, 33.75, 39, 44.95, 50, 51.28
  (correlation 0.6 to 0.96 per 0.5 s window; the early "5 s" was the hit's own session time). The pack's reader is still audio.c's (themepack.[ch] is not on release).

## The narrator (PB-MLG-VOICE)

`narrator = "Daniel"` in theme.toml (presentation only, never synced, not among the agreed files) names a voice folder under
`data/victory/voice/` (gitignored: rendered on the owner's machine from macOS's `say`, `tools/voice/render_voice.py --voice Daniel`, calls
included). `app/narrator.[ch]` loads a voice (lead, names, `calls/<call>.wav`) and plays it; `app/audio.c` routes every `SM_EV_NARRATE`
the voice has a clip for to it instead of the game's announcer (same rollback queue: a mispredicted call is cancelled), the select
screen's name call on lock-in too (`uiplayer_set_name_replaced`), and ducks the pack's event cues under it (`packplay_duck`). A call
without a clip keeps the game's. The victory scene's two lines: `app_audio_narrator(a)` then `narrator_lead` / `narrator_lead_done` /
`narrator_name`; the night victory screen's `night_voice` uses the same module (its own Fred voice where a theme names none), so
dropping that mechanic leaves the theme's narrator alone. Countdown overlaps with the pack's cues (match_intro 2.0 s from tick 1, go 2.6 s on GO):
Melee's "Ready" (tick 0) sits wholly inside the intro, Brawl / Smash 4 / Ultimate's first two numbers (ticks 31..91, 48..108, 37..97) inside
its tail, and every game's "Go" starts with the go cue (Melee's 10 ticks after it).
Tests: `frontend_party` (the parser), `app_narrator` (the module, rollback through the real queue, Daniel's clips against every
game's countdown), `tools_app_narrator` (a quick match of each game: every call by the narrator, none by a game's announcer; clips missing
falls back).

## The rewind: a final blow nobody predicted (2026-12-14, PB-MLG-REWIND)

The predictor is conservative on purpose (it starts the cinematic on only a minority of final blows), so a KO that decides the match, on the last stock of one of the last two
players in, whose victim's last damaging hit by an opponent (a fighter's attack or throw, or an article or item owned by one) came at most `MLG_REWIND_TICKS` (180) World ticks
earlier, gets the cinematic started AT THE KO: `rewind_check` in fsession.c. A self-destruct, or a hit long before, ends as usual; the cinematic plays once, so a predicted one that
gave up (`FsState.cine_ran`) takes the rewind away.
- Synced: `FsState.hit_tick[]` / `hit_stop[]` (the last such hit), `hit_body[]` / `hit_by[]` (the two bodies, read at the hit: a KO puts the victim's out), `closeup_hit` (the hit's World tick), `closeup_rw` (the close-up counter's last held tick, 0: not a rewind),
  `cine_ran`. The session's sim is NOT rolled back or re-stepped: it holds at the KO through `closeup_rw` ticks (`mlgcine_rw_hold`: the intro, the cinematic to its resume, then the
  ticks the launch takes to reach the KO again, the freeze's records counted), and the decision the KO's step held is made at the hold's end (`decision()`): the same World tick,
  stats and kill log as without the cinematic.
- Timeline: `mlgcine_clock(c, rw)` maps the drawn close-up tick to the cinematic's (the song starts as the freeze does, `MLG_RW_INTRO` = 28 ticks in: 8 of the KO's blast, 20 of the
  smear); the sim's pacing, the director and the audio all use it.
- Pictures (app/mlgdirector.c `observe_rewind`): the blast is the KO's own World (the effects' clock runs for it, then stands); the smear steps back through five poses (the KO, 3/4,
  1/2, 1/4 of the way, the hit) built from the match log one a frame (`nightrec_sim_at`), the colour dipping in turn; then the cinematic's worlds are the copy from the hit, stepped
  with the logged pads as `mlgcine_replayed` says. main.c swaps the copy's World in for the session's for the frame's draws (`mlgdir_rewind_world`). No log (a late-joining spectator,
  a log not reaching back, `$SM_MLG_NOLOG=1`): the KO's own World throughout, the timing identical. The copy is silent: the launch's game sounds are not replayed (song and pack cues only).
- Dev: `SM_MLG=3` plays only the rewind (the predicted start off); `--demo-final-blow` with it is a KO nobody predicted; `--mlg-at c<N>` is the close-up's drawn tick N (the intro).
- Not done: the smear's true chromatic split (it is a colour tint and flash per pose), its scratch sound, the replay's game sounds.

### Trickshot, second pass (FALL to NOSCOPE)

- The backdrop has a camera (`backdrop_mlg.h`, `MlgSky`): yaw, pitch, roll, fov, a blur span and a rain time. The spiral is mapped from camera rays, the pictures sit on a cylinder, and a directional blur averages up to 32 yaw samples. `backdrop_mlg_set_sky(NULL)` gives the flat backdrop back.
- The winner fades during the way in through `models_set_view_alpha` (the tint alpha every model path already blends on). It is set only for the winner pass.
- After the shot: a screen-space explosion (fire lobes, dark smoke, core, rings, chunk and spark debris) and four bursts at fixed times, drawn before the fighters so the winner stays in front; the pictures are pushed away by the blast.
- The first frame: the gradient pipeline compiles asynchronously, so `themebd_prepare` and `mlg_trick_prewarm` build the actors and the backdrop in the shots before FALL. `SM_MLG_COLD=1` renders one frame per tick with no warm-up to prove it.
- The victims face -1 so the sunglasses sit on the visible side.
- Known gaps: no scope lens distortion; the bursts are not measured beats.

### The replay (MLG-AFTER, 2026-12-21)

The player: "the MLG victory screen after the scope is a bit underwhelming ... after the quickscope jump just before the kill move that the pause is at and
play back that footage, but overlay a ton of annoying effects on top". MLG_REPLAY (45.65 to 50.00 s) replaces the shot's long aftermath (the explosion, the bursts
and the cut back to the winner now end with the cut, 0.70 s after the shot).
- The footage: the match's log (nightrec) from just before the kill move to the freeze's moment, played into the session's World's place for the frame's draws
  (`mlgdir_rewind_world`, as the rewind does). Its start: the hit's World tick (a rewind's `closeup_hit`; a predicted one's World less the stop's records the
  freeze spent) less the kill move's age at the hit (the attacker's `sm.frame`) and 24 ticks, between 50 and 100 ticks, never into the log's first 240 ticks
  (the countdown's sign) unless that leaves less than 20. Its time map (`replay_pos`): eased slow motion (1.6 to 0.4 times the mean speed) landing the hit on
  MLG_REPLAY_HIT (48.45 s, a beat), then the hit's stop creeping to the pause, where the session's own frozen World takes over (the same tick). No log (a late
  spectator): the frozen World stands in. Presentation only: no sim, snapshot or netplay change; the pacing (mlgcine_steps, the close-up's length) is unchanged.
- The look: full colour, saturation 1.45, contrast 1.18, a white flash on the cut, each beat and the hit; the pause's framing pushed in (0.92, a punch of 8 % on each
  beat), under a heavy hand-held shake (3.4 % of the distance always, kicked on each beat and harder at the hit; a roll of up to 4.5 degrees, four times at the hit).
- The overlays (`app/mlg_hype.[ch]`, drawn after the scene and its effects, under the HUD): seven of the theme's pictures (its image pool, `media/img` as the
  backdrop's rain loads it, the frog sheet included) jittering every tick and swapped every two beats; the pack's hit marker, 24 a second round the victim and
  anywhere (34 after the hit) with a burst of 18 as it lands; a word a beat from a list of MLG lines, rainbow letter by letter, flashing (the hue jumps every tick),
  black-edged, popped in; "OOOOHHHHHH" huge as the hit lands. The words' face: the player's own Impact where the system has one
  (macOS /System/Library/Fonts/Supplemental/Impact.ttf), else Anton (SIL OFL, data/fonts/Anton-Regular.ttf, credited by a card when it is drawn), else Rajdhani
  Bold (`tx_impact_face`; `$SM_NO_SYSTEM_IMPACT=1` shows the shipped face). The clock (`mlgdir_hype`) is the replay's.
- The pause clears them (MLG-CLEAR, 2026-12-22; the player: "have the mlg effects and text in the quickscope sequence clear away in the pause portion of the
  victory screen"): at RETURN the overlays' clock holds and every piece (pictures, hit markers, words) swells a little and shrinks to nothing about its own
  place as it fades, over `HYPE_EXIT_S` (0.17 s, ten ticks; mlgdirector.c), so the frozen picture stands alone through the pause. None come back at the
  resume (the "GET REKT" there and the run-out at the KO are gone). The replay's shake and hot grade already ended at the cut to RETURN. What stays in the
  pause is the freeze's own look and the theme's always-on pieces: the drained grade with the red and green rims, the backdrop's slowed rain behind the
  stage, the fighters' sunglasses.
- Dev: `$SM_MLG_REPLAY_DEBUG=1` logs the footage's ticks; `$SM_MLG_NO_SONG=1` renders the cinematic's sound without the song (the crowd's level by part);
  `SM_TRICK_DEBUG=1` prints the scope's aim error ("mlg: aim T .. off .. deg") each frame.
- Measured (Melee, the scripted final blow, offline WAV, RMS dBFS; the song -18 to -16): the pack's sounds alone are silent from the freeze's first half second to
  the shot (before: the stills' contacts -30, the run-up's crowd -36), the crowd -22 in the scope, -19 in the replay, -58 in the pause (the 80 ms fade's tail),
  -17.5 after the resume. The scope's aim at the tick nearest each of beats 10 .. 18: 1.4 to 4.1 degrees off the victims' middle (the turn's speed times the

### The moments (MLG-MOMENTS, 2026-12-22)

The player: "instead of the trickshot sequence being the scene before the freeze, have it be 3 unrelated moments of the victor doing damage or kos (not
including the freeze scene), you can reuse one of the many pickers we have for this". MLG_REPLAY (45.65 to 50.00 s) now plays up to three moments of the match's
winner instead of the final blow again (mlgdirector.c "MLG_REPLAY"). Nothing else in the timeline moved: the freeze, the stills, the trickshot, the pause (and
MLG-CLEAR's clearing of the overlays at it) and the resume are where they were.
- The picker: the night victory screen's scene picker, `nightscene_choose`, over the log's landed hits (`nightrec_hits`) filtered to the winner's own (the final
  blow's attacker's port; a hit on itself never), each hit's impact at least `RP_EXCLUDE` (180 ticks, 3 s) before the final blow's, after the log's first 240 ticks
  (the countdown's sign) and with 150 ticks of log after it. It suits this best of the pickers: it scores each hit over the cluster round it (the damage of the
  hits 90 ticks before it and 30 after, a flurry, a KO), so a combo counts as one moment, spaces its picks apart (112 ticks with the scenes' lead and tail), and
  always takes the latest KO. The stills' picker (mlg_stills.c) wants six moments of anyone's; the wire close-up's (nightwcu.c) is built around its own cuts.
- The ranking (of nightscene_choose's up to four): a KO first (+1000), then the cluster's damage plus 4 a further hit; the best three at least `RP_APART` (120
  ticks, 2 s) apart. Their kinds: a KO, a combo (two or more of the winner's hits in the cluster), a hit. They play in rising order: the best is last, just
  before the pause, and is the quickscope's.
- The timing, on the beat grid after the shot (`MLG_BEAT_PERIOD` 0.351 s from beat 18): the replay's 12.4 beats split into three of four beats, each cut in on a
  beat and its hit two beats in: cuts 45.65, 47.05, 48.45; hits 46.35, 47.75, 49.15; the last runs on to the pause at 50.00. Two moments: six beats each, the hits
  three in (46.70, 48.80). One: all of it, the hit eight beats in (48.45, the old replay's). Each moment's footage is the log stepped from the nearest snapshot
  (`nightrec_sim_at`): before the hit the kill move's age at the hit plus 24 ticks, between 0.75 and 1.6 times the lead's time on screen (31 to 67 ticks for
  three), eased into slow motion at the hit as the old replay was (1.6 to 0.4 times the mean speed); after it 1.1 times the tail's time (1.5 for a KO, so the
  launch is carried off), speeding up again (0.4 to 1.6). The sections' first Worlds are built one a frame from FALL on, so the replay's cuts carry none.
- The dressing, each moment as the final blow's was: the hot grade with a white flash on each cut and each hit, the camera on the moment's own two fighters (the
  match camera's angle moved onto them, pushed in on the beats under the hand-held shake, harder at the hit; the push restarts each cut), the theme's pictures,
  the hit markers (a stream round the moment's victim, a burst at its hit), a word a beat, and the hit's big word by its kind: OOOOHHHHHH a KO, WOMBO COMBO a
  combo (OH BABY A TRIPLE for three hits), OH MY GOD a single hit. The best moment's hit: the pack's quickscope and hit-marker sounds, half again as many markers
  in its burst and a red scope reticle (a ring, four hairs, a dot, black-edged) closing on the victim over 0.35 s before the hit, snapping on it, flashing white
  and swelling away over 0.45 s. The other moments' hits play the hit marker's sound alone. (The trickshot's own quickscope at the shot, 44.95 s, is unchanged.)
- Fallbacks: fewer than three moments (a short match, a winner who barely hit, everything near the final blow): those there are, stretched over the same time
  (above). None, or no winner fighter: the final blow again, as MLG-AFTER made it (`RP_FINAL`, no cue). No log (a late spectator): the frozen World, as before.
  `$SM_MLG_REPLAY_FINAL=1` forces the old replay for comparison; `$SM_MLG_REPLAY_DEBUG=1` lists the log's hits and each section's footage.
- The demo (`--demo-final-blow`) now has moments: two stocks each; on P2's first P1 jabs and up smashes (P2 steps back toward the middle so it is not pushed off),
  P2 +200% at 12 s so the next hit takes the stock; on its last, once it is down from the revival platform and 4 s have passed, 300% and P1's forward smash. In
  all five games it plays three moments (two combos and the KO, the KO the quickscope's). The demo's distance check was in mixed units for SSB64 (P1 swung from its
  spawn); it is canonical now.
- Presentation only: the plan derives from the confirmed log and the close-up (the same on every peer); no sim, snapshot or netplay change.
  tick's distance from the beat); the take-off on beat 8 to the tick in all five games.

### The rewind's opening at the KO (MLG-KOCAM, 2026-12-24)

The player: "for the mlg victory screen, if it doesnt trigger from the immediate hit and instead the opponent getting koed at the last stock, don't zoom in on
the rewound moment to the hit, instead just have it zoom in on the victor the same but the current slowed game state", and "by this i mean the initial buildup,
the cutback after the quickscope is unchanged". This replaces the intro (the blast held, the smear) and the freeze's pictures described in "The rewind" above.
- No intro: the rewind's cinematic starts with the freeze on the KO's step, as a predicted one's starts on the hit's (`MLG_RW_INTRO`, `mlgcine_intro`,
  `mlgcine_clock`, `mlgcine_at_rw`, `mlgcine_rw_smear` and `mlgcine_resume_at` are gone: the close-up's drawn tick is the cinematic's own in both). The song, the
  grade, the rims, the camera's move and the freeze's 4.5 s are the predicted freeze's, the KO step's pack cues gated as the hit step's are. Sim side: the hold
  (`FsState.closeup_rw`, `mlgcine_rw_hold`) is 28 ticks shorter; the decision's World tick, stats and kill log are unchanged (NETPLAY_BUILD_ID 0x33D).
- The freeze's pictures: the KO's own World, slowed. The session's sim holds at the KO and must not step (its pacing and the decision are synced), so the
  director keeps a presentation copy of it (`D.ko`), stepped silently (no event sink: no sounds, no effects) with neutral pads at `mlgcine_steps(c, MLG_KO_SLOW)`,
  the freeze's slowest pace (a twelfth of real time, 22 records over the 4.5 s; at the KO there is no hit stop to spend), the pose interpolated between records
  as the predicted freeze's is. It derives from the session's World and the tick alone, so every peer, a seek and a rollback show the same. The camera frames the
  victor alone (the victim is at the blast line). The KO's effects (its blast) are drawn held through the freeze and hidden from the first cut to the hold's end
  (as before); their clock resumes at the KO's own tick when the hold ends, so the blast plays as the launch's replay reaches the KO.
- Unchanged from the first cut on: the shots' modules are given the copy from the hit, stepped as `mlgcine_replayed` says, as before (the stills plan from it
  over the freeze; the trickshot's actors are built on the first frame from the KO's World, as they were in the intro). The pause (RETURN) shows the match at the
  hit, framed on both fighters, and the resume plays the launch from the hit to the KO: the pause is now the first time the hit itself is seen, a cut back in
  time from the freeze's KO picture rather than "the freeze again" (the player asked for this part to stay as it was).
- Dev: `SM_MLG=3 --demo-final-blow` is a rewind; `--mlg-at 18.1,...` song seconds now land on the same picture as a predicted run's (`c<N>` is the same tick).
