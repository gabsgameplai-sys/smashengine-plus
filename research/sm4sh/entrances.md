# Smash 4 entrances against the game

The match-start entrances (status ENTRY, motion EntryR for port 0 facing right from tick 12, EntryL for port 1 facing left from tick 43,
120 frames each), checked against Cemu: the game's frames every 4th TV frame from tick 8, its effect / sound / item rows, and ours from the
same trace drawn by the app headless (`sm4shsim_fx --entry-weapons --world-feed`, then `SM_WORLD_FEED` with a fixed camera). Captures stay
on the cache drive (`smashengine_cache/S4-ENTRY1/<fighter>`), not in the repo.

## S4-ENTRY1: Bayonetta to Little Mac (2026-12-20)

Shared causes, fixed once (each fixes several rows below):

- `Visibility(0/1)` hides the whole fighter (claim sm4sh.model.visibility).
- The entrance's part packs `bodyentry/<f>pt2.pac`, `pt3.pac` and the body's `pt3.pac` are loaded (claim sm4sh.anim.parts).
- The entrance's TransN is shown: the fighter's place stays still while his model and effects ride the root (claim sm4sh.entry.root-motion).
- Entrance props: they turn with their owner (sm4sh.entry.weapon-root), hold their clip's last frame, take Smash 4's article numbers so the
  scripts' `IS_EXIST_ARTICLE` and `Article_Visibility` reach them (sm4sh.entry.article-ids), and carry their own effects on joints 2000+k
  (sm4sh.entry.weapon-joints).
- Static props: Duck Hunt's grass and Mr. Game & Watch's line of outlines (sm4sh.entry.static-props).

Ticks are port 0's (entrance frame = tick - 12); k is the game sheet's frame index (about tick - 8).

| Fighter | Result | Game vs ours |
|---|---|---|
| Bayonetta | partly | Bats, seal and overlay match; hidden to frame 15 as the game. Left: a solid white disc at frames 15 .. 18 (ticks 27 .. 30, `PtcBayonettaEntry`'s flare emitters) the game does not draw (k12 .. k24 show the bats forming her). |
| Captain Falcon | fixed | The Blue Falcon parked tail-first with him beside it; now it lands nose first and he rides in the cockpit (k28 .. k60), exhausts on the craft. |
| Cloud | was right | Extra ground smoke for port 1 at 71 (divergence sm4sh.entry.ground-smoke-side); an extra ClimhazzardLine at 40, not explained. |
| King Dedede | was right | Extra LandingSmoke for port 0 at 107 (same divergence). |
| Diddy Kong | fixed | The barrel now takes article 4 and goes at frame 44 as it bursts; pieces as the game's. |
| Donkey Kong | fixed | The barrel (article 2), as Diddy's. |
| Duck Hunt | fixed | No grass and no duck before; now the grass stands until the closing smoke (frame 113) and the dog holds the duck up (bodyentry pt3, k60 .. k120). |
| Falco | fixed | Hidden under his Arwing until he drops (Visibility); the Arwing turned as the game's. |
| Fox | fixed | No Arwing at all before (the MSC loader made none); now it flies in from the upper right with its burner, Fox hidden to frame 38; sounds 6 / 6. |
| Mr. Game & Watch | fixed | His line of five outlines (item 236 in the game, none in ours) now stands through the entrance and he walks along it (root motion). |
| Ganondorf | not done | Portal and aura effects start as the game's; the game's body is black inside the portal (k24 .. k64), ours pale. The aura `PtcGanonEntryAura` is asked on joint -2 five times; what -2 means for it is not known. |
| Greninja | was right | Ball, glow and burst match (k16 .. k28 against ticks 24 .. 36); the game's single item row was the probe keying both ports' balls alike. |
| Ike | was right | |
| Corrin | fixed | The dragon now ends on the script's `Article_Event` (63 / 94 in the game, 62 / 93 ours) and its follow effects (`unk_D4FC6AC3`) start. Left: the sword's passive glow 0x03390000 (asked by fighter init code at tick 3, not the entrance) is missing. |
| Kirby | fixed | He stood on the stage from frame 0 and the Warp Star landed alone at 36; now he rides it down from the upper left (k12 .. k24). The star blinks every other frame as decoded (claim sm4sh.kirby.warpstar-strobe). |
| Bowser | was right | |
| Bowser Jr. | fixed | The Clown Car now flies in (root motion); extra landing smoke for port 1 at 75 (divergence). |
| Link | not done | The game hides him inside the tornado until about frame 60; ours shows him beside it from frame 19 (Visibility(1) at 19 in the script, so something else hides him: `unk_AE994DAF` / `Morph_Model_Event` at 0 .. 25, unread). His Model_Changer 0 (sword and shield on the back, frames 0 .. 73) is not in the table. |
| Little Mac | fixed | He now jogs in wearing the pink sweatsuit (Model_Changer 0, claim sm4sh.littlemac.sweat-changer) and throws it off at frame 70; the towel article as before. |

Left side (port 1, EntryL): Captain Falcon, Fox, Falco, Kirby, Duck Hunt, Mr. Game & Watch, Little Mac and Bowser Jr. checked mirrored at one
mid-entrance tick each.

# Smash 4 on-stage entrances against the game

Each section is one pass over a set of fighters: the game's entrance recorded in Cemu (headless, muted) beside ours
(`tools/sidebyside.py`, scenarios `tests/sm4sh/gfx_entry_<a>_<b>.txt`: fighter a on the left facing right, b on the right
facing left, Final Destination, items off). Game effect and sound requests come from the FX sweep's logs of the same
fighters (their entrance is the first thing in every run).

Reading the game's frames: during the entrances the fighters stand still, so sidebyside can't place the emulator's frames
by the trace's positions, and its tick labels run up to about 40 ahead of the real tick there (the countdown's "3",
tick 48, shows at labels 62 .. 88). Compare sequences, not ticks. The camera has no recorded position for ticks before
about 36 (54 in some pairs); asking sidebyside for them starts a fresh emulator capture. Ours were looked at with a
fixed camera of our own (`SIDEBYSIDE_CAM`, `SIDEBYSIDE_OURS_ONLY`), which needs no emulator.

## S4-ENTRY2 (2026-12-20): Charizard .. Pikachu

Shared causes, fixed once (commit "Smash 4 entrances: the body's Visibility ..."):

1. `Visibility(0 / 1)` (whole body) wasn't read: the fighter stood in plain sight while his ball or big self came in
   (claim sm4sh.model.body-visibility).
2. Entrance weapons had no article number, so `Article_Visibility(n, 0)` in the Entry scripts never hid them
   (claim sm4sh.entry.weapon-visibility).
3. Their Entry animation's TransN travel was dropped and they were turned the article way, not their owner's
   (claim sm4sh.entry.weapon-travel).
4. Their own `material_anime/*.mta` visibility tracks were not loaded (Dr. Mario's capsule rows).
5. `unk_524EF3F5` is a follow effect request (Mewtwo's glow; claim sm4sh.fx.follow-524ef3f5).

Frames are the Entry motion's (ours), ticks the scenario's (p0's entrance from about tick 12, p1's from 43).

| Fighter | Result | Game vs ours |
|---|---|---|
| Charizard (lizardon) | fixed | Body hidden frames 0 .. 30 while the Poke Ball falls, bounces and opens; ball hidden at 49. Before: Charizard stood beside a ball sunk in the floor that never went away. |
| Lucario | partly | Entrance (aura sphere, rings) matches. His hands' passive aura flames (0x31E0000, game from about tick 138 on) are absent in ours; not an entrance prop. The FX log has an extra 0x31E000C at frame 27 (game frame 12 only), unexplained. |
| Lucas | fixed | Mr. Saturn table ran backwards (right to left under a Lucas moving right); now runs in under him and on. |
| Lucina | was right | Circle, descent, mask thrown; effects and sounds match. |
| Luigi | fixed | Pipe rises, he jumps out, pipe hidden at frame 80 (before: stayed to the end). |
| Mario | fixed | Same pipe fix (art 4), checked on the right (EntryL): pipe gone at frame 80 (tick 123), game's gone by its landing. |
| Dr. Mario (mariod) | fixed | Capsule stack's rows clear as the game's (CpMove / CpStay / CpRing tracks, block gone by frame 60); before, the full stack stood through the entrance. |
| Marth | was right | Descent in the circle; no props. |
| Meta Knight | was right | Cape (mantle) and Model_Changer wings in the tornado; the cape stands wide then folds as the game's. |
| Mewtwo | fixed | Body hidden frames 0 .. 3; the follow glow 0x3330006 at frame 0 (missing before). |
| Mii Brawler / Gunner (miifighter, miigunner) | not done | The game capture shows only the loading screen (1 of 261 frames placed). Script check only; FX log extras (gunner 0x1000014 at 72, 0x10000E1 at 92) not looked at. |
| Mii Swordfighter (miiswordsman) | partly | Body hidden frames 0 .. 7 (script); tornado and sword pose match the game frames. FX extra 0x301001E at 87 not looked at. |
| Villager (murabito) | fixed | House now 10 behind him (SET_OFFSET_ARTICLE(16, 0, 0, -10), claim sm4sh.entry.house-offset): he walks out in front of the door; before, he stood in the doorway and the door closed over him. VIS_SET_ARTICLE groups unread. |
| Ness | was right | Black overlay fading out to frame 83 matches within a few ticks; explosion and smoke. |
| Pac-Man | fixed | Body hidden 0 .. 62, big self hidden at 62, and it chomps toward his facing (claim sm4sh.entry.bigpacman-facing); before, Pac-Man stood beside it and it faced away. |
| Palutena | partly | Gate and light; the gate's fade over frames 100 .. 120 (an NU_finalColorGain track) isn't drawn (divergence sm4sh.entry.article-gain-fade). Our light burst covers her more than the game's. |
| Peach | was right | Parasol descent and the parasol closing match. |
| Pikachu | fixed | Body hidden 0 .. 20, Poke Ball falls, opens and is hidden at 49. |

L / R: the expression scripts of EntryL and EntryR hold the same frames for every fighter here (Mewtwo's 88 / 89 aside);
the pairs show each fighter on one side, Mario on the right only.

Not checked: the fighter on the right standing in his idle pose before his entrance starts (ticks up to 43 in ours); the
game's camera isn't on him then.

### Merge note (lead, 2026-12-20): S4-ENTRY1 and S4-ENTRY2 joined

The two branches fixed the same shared causes separately. Kept from S4-ENTRY1: the body hide (Visibility 0xCB59A07E as `item_hide & S4_HIDE_BODY`,
claim sm4sh.model.visibility-cmd), the entrance weapon's turn and its travel (`sm4sh_article_pose_root`, the clip held at its last frame) and
the article numbers (`kEntryArticleIds` in sm4sh_match.c, now with S4-ENTRY2's Mario 4, Luigi 1, Charizard 4, Pikachu 4, Pac-Man 3, Wario 0).
S4-ENTRY2's duplicates of these (`body_hide`, `entry_art`, `sm4sh_article_pose_travel` / `keep_trans`) were not merged; its claims
sm4sh.model.body-visibility, sm4sh.entry.weapon-visibility and sm4sh.entry.weapon-travel describe the same game behaviour. Kept from
S4-ENTRY2: Pac-Man's big self mirrored along z, Villager's house offset, the article's own material animations (Dr. Mario's capsule rows,
`sm4sh_model_vis_crc`), the unk_524EF3F5 follow command, the --world-feed entrance weapons and the gfx_entry_* references.

# Smash 4 on-stage entrances

The match start's entrance (status ENTRY, the EntryL / EntryR motions, 120 frames; port 0 from tick 12, port 1 from 43) checked
fighter by fighter against the game's frames. Rendering references: `tests/sm4sh/gfx_entry_<a>_<b>.txt` (port 0 the first named,
EntryR; port 1 the second, EntryL; nobody moves). They are not simulation tests: the trace harness keeps the entrance without its
entrance weapons (claim sm4sh.entry.weapons), so the comparison is the live app's headless shots (`SM_SHOT_WORLD_TICK=1 --shot-at`,
World ticks from the match start) against the emulator's TV frames. The emulator drops frames while new effects compile their
shaders, so its frames place appearance, not timing; timing comes from the scripts (`sm4shtool script <fighter> EntryR expression`).

## S4-ENTRY3 (2026-12): pikmin .. zelda

Shared causes, fixed for every fighter with an entrance weapon (the S4-ENTRY1 / S4-ENTRY2 fighters too):

- the weapon's own travel is its Entry animation's TransN translation, which had been put in place as a body motion's is: the Poke
  Ball lay on the floor from the first frame, the bike, the Gunship, the Blue Falcon, the Luma, Olimar's ship and Little Mac's towel
  did not move (claim sm4sh.entry.weapon-root);
- the weapons' animations are laid out as the body motions (+z along the facing) and take the fighter's turn, Wario's bike excepted:
  the Gunship came from behind the camera, Olimar's ship showed its back (claim sm4sh.entry.weapon-facing);
- the entrance scripts' Article_Visibility hides / shows an entrance weapon, and a fighter can have two (claim
  sm4sh.entry.article-visibility);
- the scripts' Visibility hides the body (claim sm4sh.entry.body-visibility).

| Fighter | Result | What (entrance frames; ticks for port 0 = frame + 12, port 1 = frame + 43) |
|---|---|---|
| Olimar (pikmin) | partly | Ship lands facing the camera (was its back). Not done: the game plucks the three Pikmin during the entrance (frames 39, 57, 74: trace states PLUCK_START .. WAIT), ours makes them at Wait after it (sim, sm4sh_pikmin.c) |
| Pit | was right | |
| Dark Pit (pitb) | was right | |
| Jigglypuff (purin) | fixed | Ball thrown in from above, lands at 17 (lay on the floor from frame 0); she is hidden until 20 (stood there from the start). Morph_Model_Event (her squash) not read |
| Robin (reflet) | was right | Traces show no entrance weapon item; the book is in her hand |
| R.O.B. (robot) | was right | VIS_ATTACH_ITEM_GROUP not read: no visible difference found |
| Mega Man (rockman) | fixed | Hidden until his beam lands at 46, flickering to 54 (stood on the stage from frame 2) |
| Rosalina (rosetta) | fixed | The Luma's entrance flight (was in place) |
| Roy | not done | Opening smoke cloud much larger and whiter than the game's (frames 0 .. 30); Model_Changer(0, 7) at 25 (no changer row) |
| Ryu | not done | Opening smoke larger and whiter than the game's (frames 0 .. 30), as Roy's |
| Samus | was right | Capsule, body hidden until 28 (material animation), capsule opens 60 .. 80 |
| Sheik | was right | (32-frame entrance) |
| Shulk | was right | unk_2953BFDE (the Monado's blade, 22 .. ) not read: the blade shows from its meshes |
| Sonic | was right | Morph_Model_Event (the ball form) not read: the ball is an effect |
| Zero Suit Samus (szerosuit) | fixed | Gunship flies in from the back of the stage over her (sat still, then from behind the camera) |
| Toon Link | was right | Leaf cloud a little smaller than the game's |
| Wario | partly | Bike drives in and is gone at 68 as it blows up (stood still, then stayed through the blast). Not done: the blast's smoke stays visibly longer than the game's |
| Wii Fit Trainer (wiifit) | fixed | Her board is swapped at 80 for the kicked one ('wiibo'), which flies off behind her (the board stayed, none flew) |
| Yoshi | not done | The egg's shell pieces (unk_0A539357 at 24, an effect command) are not drawn; ours shows only the smoke |
| Zelda | was right | |

Only one side per fighter was captured (port 0 EntryR, port 1 EntryL); the fixes do not depend on the side (the turn was checked on
right-facing Zero Suit Samus and left-facing Olimar and Wii Fit Trainer).

### Merge note (lead, 2026-12-20): S4-ENTRY3 joined

As with S4-ENTRY2: S4-ENTRY1's body hide, the entrance weapon's turn and its travel were kept; S4-ENTRY3's `body_hide`, its own
`article_pose(.., root)` / `keep_trans_n` were not merged (its claim of the travel is now sm4sh.entry.weapon-travel-transn). Kept from S4-ENTRY3:
several entrance weapons per fighter (Wii Fit Trainer's board and the kicked board: sm4sh_weapon_entry makes each), the article numbers in
the one `kEntryArticles` table (an article per row, every branch's numbers), Wario's bike keeping the weapon root's turn, and the world feed
waiting for the models a shot asks for (main.c feed_warm).

## S4-ENTRY4 (2026-12-28): the playtest's entrance notes

The player's 2026-12-28 round (voice notes, a sanitized build that loads slowly) on the Smash 4 entrances. Captures are headless quick matches
of the normal build (`--quick --frames-out`, port 0 entering from tick 12 facing right, port 1 from 43 facing left; the player's solo matches
start on the right, x = 60: the EntryL side), kept on the cache drive under `scratch/S4-ENTRY/`. The cache has the game's frames only for the
pairs of the earlier passes (Meta Knight, Ness, Pac-Man, Villager, Wario, Mario, Luigi, Pikachu), not for Yoshi, Rosalina, Sonic, Cloud, Diddy
Kong or Zero Suit Samus.

Shared cause, fixed once: **the entrance props were not part of the loading screen's wait** (claim sm4sh.entry.prop-load). The match's model
requests counted the fighters and the stage; a prop was asked for at its first drawn frame (or, from S4-ENTRY1, at the first drawn frame of its
owner), so a slow load brought it in after the entrance was over. Every row of `kEntryArticles` is now a request of the loading screen
(`tools_app_entry_props`).

| Fighter | Result | What |
|---|---|---|
| Mario | partly | The pipe is there on every headless run of the normal build (rises, he jumps out, gone at frame 80); the playtest's missing pipe is the slow-load cause above. Not run on a slow build here. |
| Yoshi | fixed | The egg stood with his face poking out of its top and no shell burst: his face meshes are hidden with the egg (claim sm4sh.yoshi.egg-hide) and `unk_0A539357`, the shell's burst effect (0x3070027), is a follow request now (claim sm4sh.fx.follow-0a539357). Before / after: `y2.png`, `y3.png` (ticks 12 .. 46). |
| Rosalina and Luma | partly | Two Lumas: the partner is not drawn through her entrance any more (claim sm4sh.entry.tico-hidden). The Luma froze on its last idle frame after 160 ticks (motions without loop flags: claim sm4sh.tico.loops, sim change; the idle clip lifts it off the floor, which the frozen last frame did not); its eyes are **not fixed**: the face meshes now follow its material animations but Tico_Openblink draws nothing (claim sm4sh.tico.eyes). |
| Diddy Kong | not reproduced | 150 entrance ticks, every frame compared with its neighbours (also with the display's interpolation, three frames a tick): no frame differs from both neighbours while they agree, the barrel and its pieces go at frame 44 and stay gone. The slow-load cause is the likeliest source of "sometimes" (the barrel's model arriving mid-entrance) and is covered by the wait above. |
| Pac-Man | not reproduced | A frame of an earlier effect at the entrance did not show in a fresh match (frames 10 .. 27). The note says other fighters have it too, which points at a state the player's process carries from the match before (effect or particle pools between matches), not at a fighter; it needs two matches in one process to see and was not done. His eyes' shine is not looked at. |
| Meta Knight | not done | The tornado and the rings differ from the game's frames (gfx_entry_metaknight_mewtwo k40 .. 84): the game's rings are flat and centred on him, ours are wide and shifted to one side from about tick 58. The effect is one request (`Graphic_Effect2(0x3170021 ...)`, frame 0); where its emitters' offsets or its joint go wrong was not found. |
| Villager | partly | His entrance's sounds are the script's nine, in order and on frame; no sound looked wrong against the script. His results pose now shows the shovel (his body's changer 0 state 1, claim sm4sh.murabito.tools-meshes) and a fossil (the `furniture` model's furniture02, drawn in the left hand: placement is a guess, claim sm4sh.murabito.fossil-draw, no Cemu frame of the pose) |

| Meta Knight | not done | The tornado and the rings differ from the game's frames (gfx_entry_metaknight_mewtwo k40 .. 84): the game's rings are flat and centred on him, ours are wide and shifted to one side from about tick 58. The effect is one request (`Graphic_Effect2(0x3170021 ...)`, frame 0); where its emitters' offsets or its joint go wrong was not found. R2-S4-MK (2026-12-28) tried the effect model's skeleton: EffMetaknightEntry's palette at frame 50 has the root scaled (2.4, 0.5, 2.4) and the wind and ring joints translated 5 .. 50 units; playing it with the children not inheriting the parent's scale (Maya-style segment scale compensation) gave a narrower, centred stack of rings but no tall column and no rings at the top; keeping the scale but not scaling the children's translation was worse. Neither matches the game (frames beside ours, ticks 40 .. 64), nothing kept. Still open: the game's column is two to three times taller than ours and its rings are narrow and centred. |
| Villager | not done | His entrance's sounds are the script's nine, in order and on frame (`SM_SFX_LOG`: Appear03, Appear01, jump01, Landing01, step, step, Appear02, step, step); no sound looked wrong against the script. His results pose without the shovel and the fossil: his Win2 makes article 18, which has no folder or clip of its own, and his body's changer 0 (the shovel, scoop, axe meshes) has no row in `kSm4shChangers`; the state order is not known. |
| Wario | not done | The bike's explosion and landing match the game's frames; the frames of the game's arrival (the bike coming in from the side) are not in the cache, so which way it should come from was not judged. |
| Zero Suit Samus | not done | Her boots' effect (0x319000F on joints 11 and 7, offset (-1, -0.7, 0)) stands at her feet in ours; no game frame to say which one the player saw. The ponytail was not looked at. |
| Ness | not done | No look at his effect placement (the game's frames are in `gfx_entry_ness_pacman`; not compared). |
| Cloud | not a bug (script) | Four sounds at frames 15, 28, 37 and 53 (Appear01, Appear01_02, Appear02, Appear03: the script's own); the first two sound alike. Ultimate's is ULT-ENTRY-FX's. |
| Sonic | not done | The ball's effects are 0x3210004 (frame 0, ended at frame 39 by `Terminate_Graphic_Effect(.., 0, 1)`), 0x3210003 (frame 14, never ended by the script) and 0x3210005 (ended, never started); ours ends the blue glow by about tick 54. Whether the game ends them sooner (the Terminate's third argument is read as 'fade') was not settled. |

## R2-S4-ENTRY2 (2026-12-28): round 2, against fresh Cemu captures

Cemu (headless) recorded `tests/sm4sh/gfx_entry_szerosuit_sonic`, `gfx_entry_rosetta_cloud`, `gfx_entry_samus_wario` (frames 8 .. 300 each, in `$SM_CACHE_DIR/sidebyside/sm4sh/`) and, with the effect / sound log (`run_probe.py --fxlog`), those and `gfx_entry_ness_pacman`; `gfx_entry_diddy_mario` is a new scenario with its frames captured. Ours: the app headless (`cap.sh`-style `--frames-out`) and `sm4shsim_fx --entry-weapons --fx-sweep` on the game's trace.

| Fighter | Result | What |
|---|---|---|
| Mario (pipe) | confirmed | `SM_SLOW_LOAD_MS=N` (models.c) delays every Smash 4 import by N ms; at 3 s and at 15 s per import the pipe rises, he jumps out, it goes at frame 80. |
| Sonic | fixed | The blue sphere lingered to the end of the entrance: the off command had no left id (claim sm4sh.fx.off-kind-left), so Terminate_Graphic_Effect never reached a left-facing fighter. The game's slot ends at tick 91, ours at 88 now. Affects every left-facing fighter's terminates. |
| Wario | partly | Same fix (the bike exhaust 0316000A: game ends 101, ours 97). The bike's heading: ours matches the game's frames for port 1 (EntryL, the player's side) and port 0 is its mirror, so no change. Not done: the game's two 0x316001D follows (z +-10 on the bike at tick 43, live to 163), absent in ours. |
| Rosalina | partly | One Luma in the game and in ours (the partner is hidden). Left: ours draws it lower than the game's frames (claim sm4sh.tico.entry-rest has the game's item positions); eyes not fixed. |
| Zero Suit Samus | not fixed | Requests match the game's (0319000F on joints 11 and 7, 0319001D twice on 2000). The game's burner glows sit tight under the Gunship's engines; ours are not drawn (joint 2000 stays at the article's place). Riding the root drew them 0.45 hull widths too low, reverted (claim sm4sh.entry.gunship-burner-joint). The ponytail was not looked at. |
| Ness | not done | Requests not compared beyond the frames: the portal, explosion and smoke match in place; ours' first fireball is whiter and larger. |
| Cloud | not a bug | The game's script sounds (Cemu): 0C630066, 74, 67, 68 at frames 16, 29, 38, 54, each once; ours plays the same four once each at the same spacing. |
| Diddy Kong, Pac-Man (stale frame) | not reproduced | The app has no way to run two matches in one headless run; the session had 15 matches back to back (`match_count`), the effects layer is rebuilt per match (effects.c drop_match / build_sm4sh). Not found. |
| Pac-Man (eyes) | not fixed | The eye meshes (material flags 9ae11165, textures 40180023 / 40180023 / 40180022, second layer from the shader's color2 = 1) draw grey-blue squint shapes, not dark eyes; taking the second layer from another texture slot changed nothing. |
| `gfx_entry_rosetta_pikmin` | fixed | Alone, it failed on the Luma item (kind 154, ticks 12 .. 31) and the idle pose capsules; `sp_rosetta_*` already ignore both. The full suite never ran it (gfx_* only run when SUITE_ONLY names them), so it "passed" there. suite.sh's `gfx_entry_rosetta_*` ignores the same. |

## R3-S4-MK (2026-12-28)

Meta Knight's air Mach Tornado against Cemu (sp_metaknight_n_air ticks 404 .. 470, frames in the cache): the request is the same (follow, joint 1, flag 32768, size 1, 0x03170013 at 416 in the game's log), but the picture differs: the game's wind is soft, translucent horizontal bands with grey dust puffs at its foot and Meta Knight inside it; ours is a wider, opaque striped column with ragged edges, his head and sword above it, and no puffs. Same family as the entrance rings (an effect model whose root is scaled and whose children are translated: EffMetaknightMachTornado's wind meshes are blended, vertex colour alpha 0x2A, texture 128x128 with vertical streaks); not fixed, the effect-model skeleton / material path (sm4sh_vfx.c model_pose, sm4sh_stage_eval) is the next place to look. The jab's doubled sound is the game's own script: its Attack100 loop plays _01 on frame 18 and again on frame 1 of the next loop, 5 ticks apart (Cemu log), and ours plays the same ticks.

## R4-S4-MK (2026-12-28)

Shield bubble: the fighter inside now shows lit (the subtractive emitter's camera pull dropped, claim sm4sh.fx.sub-camera-offset); ports 2-4 have the game's colours (blue, orange, green, from tests/sm4sh/gfx_shield_ports); CPU shields stay untinted. Left: the game's rim has a thin white-hot core and a darker inside (ours' inner swirls are stronger); team colours wait for team battles. Meta Knight's jab sounds match the game call for call up to 471; after that a sim difference (sm4sh.metaknight.jab-ledge-push) moves them. Mach Tornado (sm4sh.metaknight.mach-tornado-look) and Sheik's pale frames before Vanish (sm4sh.sheik.vanish-white-body) are recorded, not fixed. Meta Knight's cape in guard and roll matches the game's frames; his roll's burst differs (the game's is a small star sparkle, ours long white streaks), not looked into.

## R3-S4-ENTRY (2026-12-28): round 3, against the cached Cemu frames

Ours drawn headless by the app (`--quick`, `--frames-out`, a fixed camera through `SM_MATCH_CAMERA` where the game's camera is known) beside the
game's frames of the earlier recordings (`$SM_CACHE_DIR/sidebyside/sm4sh/gfx_entry_*`); no new Cemu run was needed (the frames of R2's pairs
hold what these rows ask). Captures and notes are under `scratch/R3-S4-ENTRY/` on the cache drive.

| Fighter | Result | What |
|---|---|---|
| Pac-Man (eyes) | fixed | Grey-blue squints before, black eyes now. The eye material (9ae11165) is the head's and the body's too; its colour map is one flat 0x13 0x14 0x13, and the shader's highlight (exponent 0.6, nearly constant) was a flat grey sheet over it. A flat dark map takes no highlight (claim sm4sh.model.flat-dark-eye). |
| Zero Suit Samus (burners) | fixed | The green burner glows under the Gunship's engines were not drawn (joint 2000 stayed at the article's place, 60 below the floor): joint 2000 is now the ship's TransN bone for the Gunship, and the request's offset is x 0.1 and its size x 0.5 (claim sm4sh.entry.gunship-burner-joint). Short green cones under the engines as in the game's frames 94 .. 104. Samus's capsule and Wario's bike blast also ask joint 2000 and were left on the article's place (their frames match). |
| Zero Suit Samus (ponytail) | looked at, no change | Ours against the game's frames (k108 .. 120): the ponytail streams up and back as she falls, in the same places; its colour is a little browner than the game's gold (the hair tint, claim sm4sh.model.color-gain; not changed). |
| Rosalina's Luma (place) | fixed | The entrance Luma's clip put its hip about 4 short of the item row's place and bobbing; its HipN now eases onto (6.69 in front, 5.41 up) from frame 38 and holds (claim sm4sh.tico.entry-rest). The follow Luma after the entrance (sim) floats at the game's place since R4-LUMA (below). |
| Rosalina's Luma (eyes) | not a bug | The eyes draw (black ovals with a glint) when its face is seen; at rest it faces away from the camera in the game as well. Claim sm4sh.tico.eyes. |
| Ness (first PK Fire) | not done | One effect, PtcNessEntry (0x30D000C): its 15 emitters. The big smooth white-yellow ball of ours at ticks 20 .. 24 is emitter 11 (NessEntryHaretsuB, additive, scale 20) over emitter 13 (fire1, the 3-texture flame); the game's frame shows the same white core with flame tongues and orange sooner. Where ours is "whiter and bigger" was not pinned to an emitter's colour or scale; nothing changed. |
| Wario (bike) | not done | The two 0x316001D follows (z +-10, tick 43 .. 163) the Cemu fxlog shows are not requested by anything we run (no entrance effect script for EntryL, and `sm4shtool wscripts` shows only the bike's game scripts, not its effect scripts). |
| Diddy Kong flicker, Pac-Man's leftover effect | tool built, see below | `tools/dev/backtoback.py`. |

Back to back: `tools/dev/backtoback.py` (with `$SM_SHOT_MATCH_NAME`, main.c) plays N matches of one fighter pair in one headless `--bot-room` run, takes a picture of
each of every match's first ticks, and reports one-frame flickers and ticks where a later match differs from the first. Diddy Kong against Pac-Man, three matches,
160 ticks each: no flicker, and the later matches' pictures equal the first's apart from the HUD's tick counter and sparks. The player's flicker and leftover effect were NOT
reproduced (so not fixed); the pair, stage and fighters were the bot room's, not the player's 15-match session, which may need other fighters before them.

## R4-LUMA (2026-12-28): the follow Luma's place, Smash 4 and Ultimate

The player asked for the Luma's place to be fixed in both games. Recorded `tests/sm4sh/sp_rosetta_luma_follow` (Cemu, headless) and
`tests/ultimate/sp_rosetta_luma_follow` (Eden, headless): her entrance, standing, walking, dash and run, turn, turn dash, jumps, fast fall,
landings, crouch and shield. `tools/luma_place.py` compares the Luma's item row (Smash 4 kind 154, Ultimate 230) with ours relative to
her; the ctest `tools_luma_place` runs it on both scenarios (sm4shsim spawns the Luma with `#! bodies` and writes its item row).

| Fighter | Result | What |
|---|---|---|
| Rosalina's Luma (Smash 4, follow) | fixed | It was 8 in front at her height, on the floor. Now 6.7 in front and 5.4 up, floating, by the law it shares with Ultimate's (Smash 4's limit 3.0), lower in her dash, run and crouch, still in her shield, carried by its FollowTurn clip in her turn (claims sm4sh.tico.follow-*). 948 ticks, worst 0.11. |
| Rosalina's Luma (Smash 4, entrance) | fixed | The companion's own place through the entrance is the game's recorded path (claim sm4sh.tico.entry-path; the Luma drawn there is still the entrance's prop). |
| Rosalina's Luma (Ultimate) | fixed, two parts left | Its entrance path (7.4 off before), crouch (4.7), shield (0.6) and turn (4.1) are now the game's to 0.09 (claims ult.tico.*); the suite compares the Luma from the entrance on in the sp_rosetta_nrm_* scenarios. Left: its walk start and stop (0.27, 0.62 at one tick: divergence ult.tico.walk-start) and its turn dash after the delay (1.5: ult.tico.turn-dash). |


## R4-S4-ENTRY (2026-12-28): round 4

Captures and notes under `scratch/R4-S4-ENTRY/` on the cache drive (`mk_cmp.png`: game, ours after, ours before; `ness_skip.png`; `vill/villager_win2_fossil.png`).

| Fighter | Result | What |
|---|---|---|
| Meta Knight (rings) | fixed | EffMetaknightEntry's meshes are modelled in their bones' space (binds up to 1459 units off, meshes within 12 of the origin): drawn by the posed bone alone, the column is as tall as the game's and the rings narrow and centred on him (gfx_entry_metaknight_mewtwo 40 .. 80; claim sm4sh.fx.mk-entry-bone-space). Left: ours' column is somewhat wider and more opaque than the game's (material blend; same family as the air Mach Tornado, R4-S4-MK). |
| Ness (first PK Fire) | not fixed | Per-emitter A/B of PtcNessEntry (one emitter left out at a time): the smooth white ball is the sum of three additive emitters (NessEntryHaretsu, NessEntryHaretsuB, fire1), not one; without HaretsuB the flame tongues show as in the game, but the game draws it too. No change made. Next: compare HaretsuB's texture-array slice choice and fire1's distortion (shader mode 2) against the game's frames 35 .. 40. |
| Wario (bike) | fixed | The two PtcWarioBikeSpark (0x0316001D) follows the Cemu log shows at tick 43 (z -10 and +10, the second turned 180 degrees) are the game's code (in no ACMD or MSC): two kWeaponCode rows on the entrance bike only (prop 2). `sm4shsim_fx` asks them at 43 and they live 43 .. 163 as the game's slots do (claim sm4sh.wario.entry-bike-fx). |
| Diddy Kong flicker, Pac-Man leftover | not reproduced | The bot room now plays a sequence (`$SM_BOTROOM_SEQ`, `backtoback.py --seq`): the player's exact orders (Diddy as match 15 after eleven Brawl and three Smash 4 fighters; Pac-Man as match 16 after fifteen Smash 4 fighters), with and without `--slow-load-ms 3000`. No one-frame flicker in matches 11, 15 or 16, and no effect left over in Pac-Man's match. |
| Villager (results fossil) | read from data | Article 18 is the furniture (0x12 in both games' enums); Ultimate's win_2 ACMD shows mesh "02" of it, our furniture02. It rides LHaveN, which Win2 holds about 14 units off (buried) until frame 95 and brings into his raised left hand by 110. The draw already did this; the comment and claim sm4sh.murabito.fossil-draw now cite the data. |
| Traces | recorded | gfx_entry_diddy_mario, gfx_entry_rosetta_cloud, gfx_entry_szerosuit_sonic recorded with Cemu (headless, 296 ticks each), copied to the main checkout's build-sim/sm4sh/. rosetta_cloud passes; diddy_mario and szerosuit_sonic differ on items (the entrance weapons, absent in the harness, as for the other gfx_entry pairs) and a few hurtbox ticks after 224. |
