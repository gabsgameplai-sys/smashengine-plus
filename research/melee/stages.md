# Melee stages

Per-stage notes for the stages ported after the competitive set. Claims are in `claims.toml`, the accepted differences in
`divergences.toml`; the how-to is docs/porting/melee.md "B. Port a stage".

## PB-M-STG2 (2026-11-29): Corneria and Jungle Japes

Both are offered (stage ids 8 and 9 in `kMeleeStages`, appended after Poke Floats; the picks and labels "CORNERIA" and "JUNGLE JAPES"),
with their music from the stage file's own row (the Corneria and Jungle Japes songs), the stage select's icons (`mnStageSel_803F06D0`
x9 0x0C and 0x03) and the stage sound bank (the sounds the stage's logic plays go out as `MELEE_EV_SFX` events with no entity,
`melee_sfx_stage`).

### Corneria (`GrCn.dat`, gr/grcorneria.c)

- **Frame.** The map GObjs hang under a root the stage translates by (0, 250) plus a drift offset; every dat position is 250 lower than
  the game's world. The importer keeps the dat's lines (the collision joints' objects carry the 250) and adds it to the points, the
  blast zones, the camera range and the extent (`melee.corneria.root`).
- **Moving.** Collision joints 3 and 4 follow GObj 3's root: after GO the offset random-walks by +-22.5 (`melee.corneria.drift`,
  fed `rng.corneria_walk` from `grCorneria_801E1970`). The blast zones, the camera range and centre and the revival points ride the same
  offset (`melee_ground_range_offset`). Traced: the hull's vertices, both fighters through two KOs (`stage_corneria_drift`,
  `stage_corneria_blast`; Dolphin 0 differing ticks up to 680).
- **Scenery.** The Great Fox is GObj 3's model; the backgrounds 8 (city), 9 (forest) and 4 (ocean) scroll (`melee.corneria.background`),
  the sky is GObj 7. Checked against a Dolphin screenshot after ~750 frames (the forest behind the ship).
- **Cannons (PB-M-CORNERIA).** Two Yaku items on GObj 3's joints 2 and 3 with the barrels' damage script (state 2) and a hurtbox; the cycle
  of `grCorneria_801E1348` (charge 160, cooling 180, a laser every 10 frames from alternating barrels, a wait of 1200 + Randi(1200)) with the
  game's draws (`rng.corneria_cannon`) and sounds (0x55739 / 0x5573A at the start, 0x55735 per laser); 200 damage shoots them down (0x76,
  the quake, collision joint 4 off). The Great Fox's laser (item 235, article 1 of the stage file's `itemdata`) follows its firing point on
  the ship through its 7 animation frames (the hitbox on the model's last joint, which the animation scales out along the beam), then flies at
  -20 for 60 frames; no blast-zone check. Traced: positions, hitboxes, events of a fighter hit by a laser (`stage_corneria_laser`).
- **Arwings.** The schedule, types and groups with the game's draws, GObj 1's path (an animation set of a five-joint chain, joint 4 the Arwing),
  the near Arwings' platform (collision joints 0, 1, 2, 5), the whoosh sounds and a near Arwing's three lasers (item 234: the main one and two
  side ones) are simulated; traced through a whole flyby (`stage_corneria_platform`: the platform's vertices for 750 frames, the lasers' hitboxes
  every tick). The far Arwings' aimed lasers, the Star Fox chatter, the ship's dive and the decals are not (`melee.corneria.arwings`, `.dive`,
  `.presentation`).
- **What the decomp does that is easy to miss.** `grCorneria_801DD2C0` (hides GObj 3's model, resets the backgrounds) is not the VS
  start: the ship is visible all match. GObjs 13..18 of `grCn_803E1D38` are bare GObjs without model data in the file, so their
  collision joints (0..2, 5..7) are never placed here and stay off.

### Jungle Japes (`GrGd.dat`, gr/grgarden.c)

- **Static collision**, 21 lines, 4 spawns, 4 respawn points; nothing of the stage's collision moves.
- **Klaptrap** (GObj 3 plus a Yaku item): `melee_item_stage_spawn` makes the ownerless item (kind 160), `melee_item_stage_state` plays
  the stage file's own state script (`ALDYakuAll[2]`: the hitbox, damage 30), the item follows joint 8 of the animated chain. Traced
  over 1300 ticks (state, position, hitbox every tick) and a test where a fighter standing in it is hurt (`melee_stages2`).
- **River current**: the wind hook of the fighters' move (`melee_ground_wind`, ftColl_GetWindOffsetVec) carries a fighter below y -40
  by -3 a frame from GO, a splash sound where it crosses downward. Traced: a Fox running off the platform to the KO, every tick.
- **Cranky Kong's window** cycles four animation sets with random waits (sim state, drawn by the render side).
- **Not done**: the water's particle spray and the splash effect (`melee.garden.presentation`).

### Lessons (Corneria's hazards, PB-M-CORNERIA)

- **Procs run in creation order.** The Arwing's three GObjs (path 1, Arwing 2, platform 13) run in that order each frame; the first frame's pose
  (the path's animation without the controller's -349 on joint 1, the ship's height already on the root) and the platform going the frame the path
  ends came out of the Dolphin trace of the platform's vertices, not the decomp.
- **A stage's items are its own articles.** The lasers' data are in the stage file's `itemdata` ({ kind, Article } records) and register under the
  kinds 234 / 235; the importer keeps them as `MeleeArticle` records in the arena (`melee_ground_article`) and the item layer reads them through
  article index `MELEE_ART_STAGE + n`. The item's own state callbacks, the script and the animation come from the generic item code.
- **The hitbox is on a joint the animation moves**: `melee_gr_cn_items.c:beam_end` lays the state's animation over the model's joints and takes
  the last one (root rotation, scale and position from the item); a root turned a quarter about Y by its facing is why the beam grows along X.
- **Read a struct field's type before its use**: `yakumono_param` x74 / x78 / x7C / x80 are s32, not f32 (`yaku_i`); a modulo by their bits read as a
  float was zero and the fire dice never came.
- **A recorded scenario decides what a first frame does**: two traces of the same stage had different Arwing types at tick 683 (the draws depend on the
  whole game's RNG state), so the near and the far cases were each checked in their own recording.

### Lessons

- The probe's tick 0 is not the stage's first frame: its `camera.x.melee.stage.blast` is read before the stage's first proc, and the
  trace's fighters showed the +250 the file's dat positions do not (compare the fighters' world y with the stage's lines first).
- A stage's Yaku item hitboxes live in the stage file (`ALDYakuAll`), not in the common item file; the cannons' and the Klaptrap's
  items differ only by those scripts.
- The `rng` records name the stage's draws by function and offset (`grGarden_80203250+0xb8` vs `+0x1f4`): two purposes may share a
  caller when they occur on different ticks.
- A fed RNG site that is missing from `kRngSites` fails silently (the sim draws its own values, a few ticks off): add the sites
  before judging the timing.
