# Night victory screen: variations (plan, 2026-11-20)

The user's list (verbatim intent): every night victory screen is one VARIATION, picked per match by weight. Two main ones show most; the
rest are exotic and rare. Each variation has its own parameters ("sub variations"), such as which songs may play on it.

## Built so far

- **Framework** (`engine/frontend/app/nightvar.c/.h`). The variations (`NV_*`), each with a weight (0: never) and an allowed-jingle list
  (empty: any), in `data/victory/night/variations.toml`. The per-match pick is a function of the session seed, the match counter and the
  studio's reroll, so netplay peers with the same files agree. It only picks variations that can show now: built, weight > 0, and for the
  scenes a recording. Audio picks the jingle from the variation's list. Main routes the screen (`results_night_scenes` per frame). The
  studio's Night → variations table holds the weights, the odds, the jingle filters, and a "PLAY shows" override (`SM_VS_VARIATION=<key>`).
- **picture**: the current night screen (nightpic.cpp).
- **scenes**: the experimental mode (nightscene.c): replayed clips around the match's busiest moments, a tracking camera, the bump stage.
- **solitaire** (built 2026-11-20, nightsol.c): item 6 below. The busiest 720-tick stretch of the match (most percent gained, from `nightrec_pct`), stepped 2 ticks a frame from `nightrec_sim_at`, fighters only (`models_draw_scene_world` layer 2 with the mesh suppress on so the stage and its background stay out) into an RGBA32F target that `mesh_target_begin_load` (new, render layer: colour loaded, depth cleared) never clears; drawn every 3rd frame. Settings (studio "solitaire: settings", `sol_*` keys): every Nth, background (black / felt green), speed, window, zoom, frame-the-stage. Camera: square on to the box of where the fighters go in the window (a scratch Sim scans it once), optionally with the stage's extent.

## Live-play recording (built 2026-11-20: `engine/frontend/app/nightrec.c`)

The scenes, and every exotic mode but the light sphere, replay the match's inputs. Every match (local or netplay) now keeps a log through
fsession's pad tap: each tick's pads, lap flag, percents and last landed hits, plus a `sim_save` snapshot every 5 s. The ring holds at most
24 snapshots of ~0.9 MB (when full, every other one goes and the spacing doubles). A rollback truncates the log to the re-stepped tick, so
at the decision it holds the confirmed match. After the victory lap, `nightscene_choose` picks the windows from the log's hits, and
`nightscene_take` builds one per frame: from the nearest snapshot, stepped to the window (4–13 ms each, about 0.03 ms a tick), ready
before the results open.

Verified:
- **Local:** a `--quick` CPU match built 4 scenes and showed them.
- **Loopback netplay:** both peers chose the same scenes, with ~1000 rollbacks each and 0 desyncs.
- **Replay accuracy:** every rebuilt scene ends with exactly the match's percents.

## Variations still to build (recommended order after the recording)

1. **picture: image playlists** (BUILT: nightplaylist.c, nightpic.cpp, studio panel; fighter "frames" count not done, only pictures) (main mode, the most configuration). A playlists file (several playlists, one picked per match) where each
   playlist holds images, how many pictures and fighter frames the screen shows, and its music (the variation's jingle filter, moved per
   playlist). Per image, in a sidecar file (`images/<name>.toml` + `<name>.mask.png`):
   - the bounds the fighters may occupy (a rect: position + scale, applied where nightpic places the pose);
   - an occlusion mask painted in the studio (white: the image covers the fighters; composited over the fighter layer);
   - the snapshot camera angle (yaw / pitch of the capture camera);
   - the fighters' render: normal or the metallic bump (today's).

   Studio: an image editor panel with a brush for the mask, drag handles for the bounds, and live preview on the last PLAY's pose.
2. **scenes: materials (built).** The user leans to a generic shiny / metallic stage material instead of the image behind. Add `NS_MAT_*` kinds:
   - chrome (the image or a procedural gradient as an environment map, no visible plane);
   - brushed metal (anisotropic highlight);
   - the bump (today's).

   Plus a per-variation material list the pick draws from.
3. **rewind** (BUILT 2026-11-20: app/nightrewind.c, FRONTEND §3.10 "The rewind"; cheap on the scene infrastructure). The stationary game camera at the stage's centre, the match backwards from its end, sped
   up (2–4×). Backwards play needs a state per shown tick: snapshots every N ticks, forward-simulate a chunk into a ring of N states, then
   draw them in reverse.
4. **ant's view** (BUILT 2026-11-20, `app/nightant.c`; FRONTEND §3.10 "ant's view") (cheap). A camera on the floor at the front, wide FOV, looking up, stationary, with slow motion. The windows are chosen
   from the recorded body centres so the fighters are in frame and near the camera; the scene picker gets a camera-aware score.
5. **void.** *(built 2026-11-20: `nightvoid.c`, FRONTEND §3.10 "The void"; the split is the game's own background passes plus a per-stage override table, no geometry heuristic.)* A stationary camera at the stage's centre, a bit in front, turned toward an edge, at normal speed. Needs the stage split into
   "the stage" and "the background" per stage: a per-stage table of mesh / joint ids marked background (a fixed stage set, so authored
   once, with a studio picker that clicks meshes to toggle them). The void is everything past the stage's edge with the background hidden.
6. **solitaire.** A stationary camera, no stage. The fighters draw into a persistent colour target that is never cleared, so they trail
   like Windows Solitaire's win cascade. Needs a mesh pass into an accumulation target (load, not clear) and a composite.
7. **light sphere** (in the picture's pipeline, no recording needed). The picture mode's pose, a sphere at the fighters' midpoint (the
   distance logic nightpic already uses), and a point light at its centre with hard shadows (a depth cube map rendered from the centre).
   Only what its rays reach is lit; everything else is black.
   **Built** (nightsphere.cpp): a CPU deferred shade over GPU captures (albedo/position/normal of the fighters and the stage), a six-face depth cube from the
   light (models_kf_camera_override), 3x3 lookups; optional shafts marched on a quarter-size grid. Stage receives shadows but does not cast.

## Added after the roadmap

8. **flat** (BUILT 2026-11-20, `nightflat.c`; the user's ask: "a straight on view of the fighters and stage, no perspective, using the mesh of
   just the stage without the bg"). An orthographic game camera (`models_set_ortho`) on the void's stage split, the scenes' windows replayed.
9. **shadow** (BUILT 2026-11-20, `nightshadow.cpp`; the user's ask: stills of just the fighters with a light in front casting a shadow, the picture
   mode's frame picking, placed centre / left / right, the camera from above, the fighters hidden: only the shadow). The picture's pose, a
   shadow map from a point light in front, an orthographic top-down view of the floor.
10. **wire close-up** (`nightwcu.c`, key `wire_closeup`, weight 0; THE DEFAULT since 2026-12-22, `default = "wire_closeup"` in variations.toml, with the player's victory songs `song:victory_*` and no narration: FRONTEND §3.10 "The default and its songs"; FRONTEND §3.10 "The wire close-up" and its follow-ups). Built 2026-12-18 as one
   still of a hit in wireframe; since 2026-12-21 a sequence of 10 scenes, each animating out on the top-left-first sweep while the next animates in.
   Five types dealt by a tunable mix (`SM_WCU_W1..W5`, default 3,2,2,2,1, or `SM_WCU_ORDER`), never two on one moment: the pair at a hit (the
   first version), the victor after a strong hit, the victim launched by one, a dutch (rolled) angle with the fighters drawn apart when they
   overlap, and an ant's view at most 12 degrees off straight up. Types 1-3 shed 75 % of the victim's extremities (a skeleton rule shared by every
   game), each piece moving with its own animated motion plus the launch; the body keeps playing, with holes where the pieces left. Open: the
   standalone ant's view keeps its floor camera (a steep lean with the stage drawn looks up through the floor; opt-in `ant_tilt`); scenes are not
   cut on the results music's beats.

## The user's answers (2026-11-20)

- The jingle filter goes per playlist as well as per variation.
- The log plus a snapshot ring per live match is fine.
- Rewind plays the whole match, backwards from its end, sped up. It works from the match log's snapshots: step a chunk forward from one,
  keep the chunk's states, draw them in reverse, then move to the snapshot before.

## The user's second round (2026-11-21): playlists, bump songs, beats, new themes

Verbatim intent, condensed. Files: the user's own picture folder, and a folder of bump videos `bumps/<year>/` (each year has
`metadata.json` / `metadata.csv`: id, file, artist, song). Bump ids below are the bumpworthy ids (the file names start with the zero-padded id).

- **Music:** every bump referenced below goes into the song library (songs.toml: "our music") with its song title and artist from the metadata,
  and the bump's first video frame as its art. In the night filters a library song is named `song:bump_<id4>` (e.g. `song:bump_0053`).
- **Beats (BUILT 2026-11-21, `nightbeat.[ch]`, FRONTEND §3.10 "Beats"):** each night song gets beat markers: moments where something on the victory screen changes (a picture cut, a scene cut) land on
  a beat, like the rhythm mode. Auto-detected BPM and beat grid (reuse rhythm_beats.c), plus an interactive waveform UI to view and edit the
  beats (reuse the rhythm studio's beat UI, rhstudio.cpp, or its pieces).
- **Playlist "cityscapes"** (images are big: several 4:3 crops per image, zooming in fine; the buildings MASKED so the fighters go behind
  them; vary the fighters' size per entry small / medium / large):
  EQ072.JPG two crops (left centre, right centre); EQ074.JPG two crops of the buildings (left, right); EQ078.JPG 3 crops (left, middle,
  right) and maybe a 4th of the bottom left corner with the fighters in front of the windows; EQ079.JPG 4-5 crops; EQ081.JPG 3-4 crops;
  EQ085.JPG 2-3 crops; EQ086.JPG 3-4 crops, two with the fighters at street level below.
- **Playlist "nintendo e3 2005"** (empty E3 2005 setups, NOT cropped; be creative in where the fighters stand and their scales):
  58.jpg 51.jpg 49.jpg 21.jpg 10.jpg 11-1.jpg 11.jpg 13.jpg 14.jpg 12.jpg 9.jpg.
- Each playlist shows probably 3-4 images a screen.
- **Songs per variation ("theme"):**
  - 5: BUILT 2026-11-21 (`nightcutout.[ch]`, FRONTEND §3.10 "Cutout"): NEW "cutout": stills of normal screenshots at dynamic angles (like the scenes' cameras), the fighters a solid colour with maybe a
    texture (a paper cutout look), the stage unchanged. Its song: 5.
  - 10: scenes (maybe rewind). 16, 22, 61: scenes.
  - 32: NEW "netstats", netplay only: everyone's networking / rollback stats in a techy terminal look, a list (black background, e.g.
    `cat match_results`), ordered by the NETWORKING winner (best ping / fewest rollbacks / whichever stat is best), text plus silhouettes of
    the fighters' 3D models in idle pose spinning to the right of each row (a fake, like the CSS, no sim). Songs: 32, 41, 91.
  - 53, 55, 116: pictures.
  - 58: ant.
  - 63: NEW "nearmiss": like scenes, but the moves that came CLOSEST without connecting, the opponent not shielding and not invulnerable.
    BUILT (2026-11-21, `nightmiss.[ch]`, FRONTEND §3.10 "Near miss").
  - 64: shadow. 70: rewind. 74: sphere.
  - 66: NEW "streak": plays when a player wins 3 times in a row with the same character. Terminal look like netstats; the text on the left is
    `cat ~/.config/smashengine/consecutive_wins_for_johns_threshold` then a line `3` (a joke, not a real file).
- **Conditional themes:** some themes read the state of the current room (netplay or not, the room's run of results). Only the current room;
  no stored stats across rooms for now.
- More rounds will follow.

**Built (2026-11-21): netstats and streak** (`app/nightterm.[ch]`, FRONTEND §3.10 "The terminals"). The conditions framework is in nightvar.c (`nightvar_condition_ok`): netstats in netplay only, streak (3 in a row, same character, this room) outright before the weights. The room's results history is presentation-side (nightterm.c), since the synced state has none. Each peer shows its own measurements (nothing is exchanged), see the FRONTEND paragraph.
