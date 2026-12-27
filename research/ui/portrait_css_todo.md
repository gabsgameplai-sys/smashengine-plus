# Portrait and select-screen fighter fixes (saved for later)

*The player's list, 2026-12-08: things to fix in the fighters' portraits (baked_portraits.md) and their select-screen
models / idle animations. Not scheduled yet. Names as the player wrote them, corrected where a transcription/typo was clear.*

## General

- **Ground clipping:** some fighters have objects sunk into the ground (Brawl Ike, Ultimate Olimar, Ultimate Piranha Plant).
  Clip geometry below the ground the fighter stands on.
- **Clip region:** some fighters step too far back, out of the clip region, so parts of their bodies are clipped to black
  (Ultimate Toon Link, Ultimate Snake, Ultimate Ness).

## Melee

- **Donkey Kong:** his fur looks gray in his portrait instead of brown; find why.
- **Kirby, Peach:** remove the sheen / specular on their faces; rotate the light for them if needed.
- **Bowser:** his orange hair is wrong and juts forward; probably his in-game hair physics.
- **Fox:** missing gun model.

## Brawl

- **Meta Knight:** looks like a missing cape or model toggle between flicking his cape and idling.
- **Diddy Kong:** missing the Peanut Popgun and its projectiles.
- **Toon Link:** may be missing the conducting stick (Wind Waker).
- **Fox:** missing gun.
- **Ice Climbers:** Nana should be mirrored so they can do the high five.
- **Lucario:** maybe missing his aura.

## Smash 4 and Ultimate

- **Per-skin voices:** fighters whose skins have different voices (Wii Fit Trainer, Robin, Corrin, Bowser Jr.) use only the
  default voice in their animations.

## Ultimate

- **All effects:** check that effects render in general.
- **Zelda:** the knight she spawns (Phantom) is missing its body.
- **Dr. Mario:** missing pills (visible in his portrait too).
- **Peach:** missing heart effect.
- **Rosalina:** missing Luma (maybe); it would be nice to position Luma in her portrait.
- **Piranha Plant:** Mario is stuck with his legs up in the idle animation.
- **Captain Falcon:** his left arm looks wrong in his portrait and idle pose; verify it against the game (could be a helper
  bones issue).
- **Fox:** missing gun.
- **Samus:** missing blaster effects.
- **Pyra, Mythra:** missing swords, and missing Rex, who appears in their animation too.

## Status: General and Melee (PB-W-CSS-GENERAL, 2026-12-08)

- **Ground clipping**: done. `MeshView.clip_below` (mesh.h): nothing under the floor (y 0) is drawn, in the bakes
  (portraitbake `view_set`) and the select screen's live fighter (`models_seq_draw`). Ultimate Olimar's select motion showed a
  Pikmin and his body below the floor line, now cut there; Brawl Ike's planted sword is cut at his feet. Existing bakes of other
  games take it when next made (`portraitbake --rebuild` for a fighter, or the next `--all --rebuild`).
- **Clip region**: done. The live panel reused the bake's near and far planes, which hug the still; Ultimate Snake's win3
  walks far back and vanished entirely (Ness and Toon Link likewise at moments). The live panel now has a deep slab round them
  (`seq_scene`).
- **Melee Donkey Kong's grey fur** and **Kirby's face sheen**: done, one cause. The bake's highlight layer held GX channel 1
  (the specular light) raw, where the stage program scales it down before adding it; the capture now keeps what the program
  adds (`mesh_gl.c g_hl`). Peach's face also had it; her skin's highlight is further scaled to 0.25 in the bake
  (`portraitbake skin_highlight`, a code table). Melee's bakes re-key (posing version 3; every Melee bake re-made on this Mac).
- **Melee Bowser's hair**: done. The demo poses kept the animation's rotations of the dynamics joints; the game runs its chain
  dynamics on demo fighters too (ref: ftdemo.c `ftDemo_CreateFighter` sets up `Fighter_procDynamics`). `melee_hair_settle` settles
  every chain against the still pose (`melee_clip_pose`), for Bowser only (melee_model.c `kSettle`). Every fighter's chains
  settle plausibly (Fox's tail, Marth's cape, Peach's skirt), but the curated crops in portrait_bake.toml were set on the old
  silhouettes: with all of them on, Marth's cell missed his head. A fighter joins the list with its crop re-checked in the pose
  studio.
- **Melee Fox's gun**: not done. In the game the results screen's Fox is given his blaster on his right thumb when his demo
  starts (ref: ftdemo.c `on_create_fighter` [0], [1], [5], [6] -> ft_0BEC.c `ftCo_800BECB0`, `ftCo_800BED88`, ft_0BF0.c
  `ftCo_800BF034`, `ftCo_800BF108`: `it_802AE994` on FtPart_RThumbNb, Dr. Mario's pills and Ness's bat alike), but which demo
  motions those modes are, and when the gun shows, needs a Dolphin frame of the results screen. Then: draw the blaster prop
  (models.c `melee_prop_entry` PROP_GUN, `melee_draw_prop`) in the bake and the live panel for those motions.

## Status: Brawl (PB-W-CSS-BRAWL, 2026-12-08)

Checked against Dolphin frames of the game's results screen (probes/dolphin/run_probe.py: Mario walks off Final Destination
with one stock, the winner holds A for Win2, B for Win1, X for Win3 from tick 400; frames every 4 ticks from 560).

- **The cause of four of the six**: the results screen's props were never drawn. Most live in `Fit<Pac>Result.pac` (model,
  textures, one clip per win motion); Fox's blaster is his costume file's group 1. Now `brawl_model.c kResultProps` /
  `brawl_result_model_load` and `models.c brawl_draw_result_props` (called from `bake_draw`, so the bakes and the live
  fighter both have them). Claim brawl.art.result-props.
- **Meta Knight**: done. His Win2 hides his cape and wings at 39 (0B 01 switch 2 group 2) and shows the Dimensional Cape's
  mantle instead (10 05 Article Visibility), playing the Result file's J02Win2 clip: the cape swirl, then the cape wrapped
  on his head as his Win2Wait has it. Without it he had no cape from 39 to Win2's end, then it popped back in the wait.
- **Diddy Kong**: done (the guns). One Peanut Popgun in each hand from Win1's start through Win1Wait (his still), the flared
  barrel of the model's three. The peanuts in flight are effects / articles of the shot, not drawn (Win1's smoke too).
- **Toon Link**: done. The Wind Waker (WpnToonLinkTakt) in his left hand through Win1 and Win1Wait (his still), and the pig
  of Win2, Win2Wait and Win3 (laid out by its clips: it runs off in Win3).
- **Fox**: done on the live fighter. The blaster is in his right hand in Win1 (frames 3..87) and Win2 (0..87), the select
  screen's press; his still (Win2Wait) has it in its holster in the game too, as the bake already had.
- **Ice Climbers**: done. Nana plays her own results motions (Win1Nana .., her own script tables) from Popo's place, so they
  meet for the high five; Brawl's group place for her is x 0 (bakeport.c kGroups). Claim brawl.popo.nana-demo.
- **Lucario**: not done. The game's results show a faint glow on his paws (Win1 and Win3 most), from his own code, not his
  win scripts (they have no effect rows but Win3's body effects); the match does not draw that aura either. Needs
  ft_lucario's aura effect read (which effect, on which nodes, how its size follows the aura).
- **Not done, same mechanism**: the Result props of Wario (his bike), King Dedede (a Waddle Dee), Olimar (Pikmin), Lucas
  (the needle) and Sonic (a Chaos Emerald): one table row each once a frame of their results is taken.
- The changed fighters were re-baked on this Mac (Meta Knight, Diddy Kong, Toon Link, the Ice Climbers, every costume);
  Brawl's posing version was not bumped, so another machine's bakes of them change only with `portraitbake --rebuild`
  for those fighters.

## Status: Smash 4 and Ultimate per-skin voices (PB-W-CSS-VOICES, 2026-12-08)

- **Per-skin voices**: done for the select screen. The victory index (the select motions' sounds) was extracted as costume
  0 hears it; now each costume whose sounds differ gets a set of its own (`<fighter>@c<NN>`, index version 2) and the
  locked costume plays it. The list per game is in docs/ui/victory_sounds.md ("Costumes with voices of their own").
  Matches already played the costume's banks (claims sm4sh.audio.costume-bank, ult.audio.costume-bank); the victory
  screen's live winner now gets its costume through the owner lookup too (it was asked only during the match). Portraits
  are stills (no sound). Left: the Pokemon Trainer's own lines and Nana's are not in any set (their agents' scripts aren't
  walked by the collectors).

## Status: Ultimate (PB-W-CSS-ULT, 2026-12-09)

Checked against Eden's results screen (headless, `--gpu`, an isolated slot): a time match on Final Destination where Mario walks
off over and over and the dummy fighter wins at time; Eden is kept open past the trace (`run_probe.py --keep-open --slot N`) and its
screen saved every ~0.6 s through the results screen (`shot.req` in the slot's probe folder), then that Eden stopped by its PID.
About 4 minutes a run; the victory pose is the game's random pick (the full body shows for about 2 s, then the close-up holds the
wait). Runs taken: Zelda (win1/2), Captain Falcon (win2), Pyra (win3), Dr. Mario (win1), Piranha Plant twice (win1, win3).

- **All effects**: the select screen's live fighter draws its motion's effects (vicfx). Two gaps were found: (1) a spec naming one of
  Ultimate's motion kinds (`select = "win_3"`, `still = "win_2_wait@-1"`) found no effects or objects, the victory index naming
  them `win3`, `win2_wait` (vicfx.c `index_motion` now maps them): **Peach's heart** (her win_3) and **Samus's blaster effects** (her
  win_2) were this. (2) The portraits draw effects only on the spec's opt-in `fx = true`, which no fighter has
  (data/css/portrait_bake.toml): a curation choice, left as it is.
- **Zelda's Phantom**: done. The bake's far plane hugged Zelda; the Phantom stands 28 behind her, so only its sword reached the
  picture. The bake's depth range now holds the objects (portraitbake `dmn` / `dmx`; the framing stays the body's).
- **Dr. Mario's pills**: done. His win1 and win1_wait put a Megavitamin on each palm (status code, no script row). Drawn on HaveL /
  HaveR (models.c `kUltStatusProps`); win1's clip throws those joints off and back. Ours are both red, the game's one blue and one
  red (divergence ult.mariod.win1-capsule-colour).
- **Rosalina's Luma**: done (tico's own win clips lay him out beside her). Positioning him in her cell is a crop in
  data/css/portrait_bake.toml (the pose studio), not done here (data/css is read-only for this task).
- **Fox's gun**: done for his select motion: the blaster (made unlinked by game_win1, no win clip) is now held at its grip; his still
  (win1_wait) has it holstered, as the scripts' visibility rows say.
- **Pyra / Mythra**: done. Rex's model and motions are in fighter/element (claim ult.element.diver-folder; he never loaded); the
  swords are held through their wins (Eden: Pyra's win3); Rex is drawn once in their two-body group.
- **Piranha Plant's Mario**: not changed. His win2_wait is his own clip (fighter/packun/motion/mario j02win2wait), which holds him
  still on his back, legs up, after win2's knock-off; neither Eden run drew win2, so it is not compared.
- **Captain Falcon's left arm**: compared, not fixed. In the game's win2 wait his left forearm stands up with the index finger
  pointing up beside his head; ours points forward at chest height with the fingers curled. His helper bones (model.nuhlpb: 2 aim,
  8 orient constraints) are symmetric left / right and only turn the H_ wrist / elbow bones, so the helper bones are not the
  cause; the clip's arm and hand tracks against the game's joints (an `--rdump` of the results screen is not possible: no trace
  there) are the next step.
- Also: the pose studio's screenshots wait for the objects' models (`posestudio_busy`).
- Re-baked on this Mac: Zelda, Rosalina, Pyra, Mythra and Dr. Mario, the costumes the spec bakes (10 bakes). Ultimate's posing version was not bumped:
  another machine's bakes of them change with `portraitbake --rebuild --fighters zelda,rosalina,pyra,mythra,dr_mario`.

## Status: props left over (PB-W-CSS-PROPS, 2026-12-09)

Checked against Dolphin frames of each game's results screen (headless probe runs; Mario walks off Final Destination with one
stock). Brawl picks the win by the **D-pad** held from tick 400 (up Win2, left Win1, right Win3; the trace's motion kinds 452..457
show which), not by A / B / X: those gave whatever the game picked. Melee by the face button held from tick 200 (Fox: B Win1, Y Win2,
A / X Win3); its probe trace logs the demo fighters' state and anim frame.

- **Brawl Result props**: done, one `kResultProps` row each (brawl_model.c), all laid out from TopN by their clips: Wario's bike
  (Win2, Win2Wait), King Dedede's Waddle Dee (Win2, Win2Wait), Sonic's Chaos Emerald (Win2, Win2Wait), Lucas's needle (Win1 to frame
  66: pulled from the ground, flies up), Olimar's Pikmin (one model of several Pikmin per win: Win1, Win2 + Win2Wait, Win3; the
  Win1Wait row holds the win clip's last frame, a show entry's new `hold`). Claim brawl.art.result-props.
- **Melee Fox's gun**: done. The blaster on FtPart_RThumbNb (through PlCo's parts table: `melee_ftpart_joint`) in Win1 to frame 90
  (he holsters it; gone from 91 in the frames) and through Win2 / Win2Wait. **Ness's bat**: done, the same path (Win3, Win3Wait, 0.8
  of his scale). **Dr. Mario's pills**: not done, not the same path (two pill items in their own animated motion states from his
  position, not on a bone). melee_model.c `kDemoProps`, models.c `melee_draw_demo_prop`; claim melee.demo.held-props. Fox's and
  Ness's stills (win1@-5, win2@99.5) show no prop, as the game's; the live select fighter's motions do.
- **Brawl Lucario's paw glow**: done for the posed fighter. It is ef_lucario 1 on his hand nodes 31 and 53 (his onStart's two
  reqFollow 0x220001), scaled 0.4 + 0.6 (1 - (1 - t)^2), t = clamp(aura - 0.6, 0, 1); the four numbers are his data header word 32
  (0.4, 0.6, 1.0, 1.6). Matches already drew it (brawl_vfx.c `lucario_aura_step`, claim brawl.lucario.hand-aura); the effects
  puppet now keeps it too, at the results fighter's 0 damage (aura 0.7, scale 0.514), and the victory-effects player steps a
  motion with no listed event for him (vicfx.c, `vicfx_brawl_code_fx`). The live select fighter shows it; a portrait only with the
  spec's opt-in `fx = true` (data/css/portrait_bake.toml, not set for him; read-only for this task).
- **Found, not fixed**: the pose studio never finishes a screenshot of Brawl Olimar (`posestudio_busy` stays true, before this
  change too); his spec's still asks for win3_wait, which he has no motion of (the bake falls back to win2_wait). portraitbake
  bakes him.
- Re-baked on this Mac: Brawl Wario, King Dedede, Olimar, Lucas and Sonic (costumes 0 and 1; the stills that changed: Olimar's
  Pikmin, Dedede's Waddle Dee). Another machine: `portraitbake --rebuild --games brawl --fighters wario,king_dedede,olimar,lucas,sonic`.
  Melee's stills did not change (no rebuild needed).

## Status: Ultimate follow-ups (PB-W-U-FOLLOW, 2026-12-09)

Eden's results screen as PB-W-CSS-ULT took it, with two changes that make the pose a choice instead of a random pick: the winner
is port 0 (the host pad; Mario on port 1 walks off as a scripted CPU), and from the trace's end the probe's `ctl.txt` holds the
D-pad: **up gives win2** (Captain Falcon's kick-and-point, Piranha Plant's Mario knock-off). One run each, about 4 minutes.

- **Captain Falcon's left arm (win2 / win2_wait)**: not a fault of ours. Ours plays the clip as the file has it (forward kinematics
  of the file's own tracks: at win2's last frame and through win2_wait the left hand is 6 forward of the chest at chest height, the
  index finger up, the other fingers curled). The game's full-body shot (its win2 near frame 105-110) matches ours at those frames
  (forearm upright, index up beside the head); its close-up of the wait is a low, near, wide camera: the hand, 7 nearer the camera
  than the head, looms above it. Ours drawn from a low camera (target y 10.5, yaw -20, pitch -15, distance 24) gives the game's
  picture: the arm rising beside the head, the hand as large as the head. The cause is the results screen's camera, not the clip,
  so no other fighter's win clip has it as a fault. If his portrait should look like the game's close-up, that is a camera in his
  spec (data/css/portrait_bake.toml, the pose studio; `camera = [0.0, 10.5, 0.0, -20, -15, 24]` is that view of win2_wait); his
  default still is win3_wait (bake_default_win), which no table changes.
- **Piranha Plant's Mario (win2 / win2_wait)**: compared, matches. Mario runs in from the left (his Hip x -126 at frame 0), jumps at
  the pot, and is struck about 20 up at frame 87-90 (the game's frame shows him there with effect_win2's flame and spark rows, the
  live select fighter draws them), then is knocked away (x -90, z 24 at frame 140). The wait's own clip lays him on his back at
  x -19, z 21 beside the pot; the game's close-up of the wait frames only the plant and the pot, so his place there is not seen.
- **Corrin's transform**: compared on Eden frames of a new scenario, tests/ultimate/sp_kamui_moves_fx (forward / up / down smash, the
  Dragon Lunge, the Dragon Fang Shot; `tools/sidebyside.py --game ultimate --scenario sp_kamui_moves_fx --ticks
  356,365,455,465,556,648,660,680,832,845`). The body changes (horns, the spear arm and legs of the smashes, the dragon head) match.
  **Fixed**: through the Dragon Lunge ours drew a second lance lying on the floor where she started (the lance article never moved
  from where it was made); it follows her now (claim ult.kamui.limb-follow; a sim change, the match only). Left: the cape hangs by the
  motion where the game swings it (divergence ult.model.swing-physics); the lance's glow is white, the game's pink. No portrait
  changed (the bakes do not run the sim), so no re-bake is needed on any machine.
