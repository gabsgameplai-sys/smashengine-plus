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
