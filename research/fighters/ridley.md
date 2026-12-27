# Ridley (Ultimate) — mechanics brief

> Removed on release, still on master: mod packs, Smash Crusade (SSBC) and developer-mode streaming are described below as they were; see "Release branch" in DESIGN.md.

> **Tier 4** (DESIGN §3): community sources, unverified against the game. Not a claims.toml entry. Frame
> numbers are approximate; exact values come from the game files at port time. Engine kind: `ridley`
> (data/fighters.toml). Written 2026-10-04.

## At a glance

The tallest fighter, heavy (weight ~107), with **two midair jumps** and a long disjointed tail. No meter. The
porting work is in the specials: a charged multi-projectile breath with **random spread and bounce** and a
**self-damaging mouth hurtbox**, a command grab that **drags the victim along the floor** at high speed
(wall slam, ledge stop, mash-out), a four-direction recovery, and a tail stab whose tip **crumples** for the
highest single-hit damage in the game. Ridley is also in our SSBC roster (different game, different rules).

## Unique systems

- **Two midair jumps** (three jumps total), average air speed/gravity, ~18th fastest fall speed.
- **Plasma Breath mouth hurtbox** (see Neutral B): a special hurtbox during the charge that punishes Ridley.
- No meter or resources.

Sources: https://www.ssbwiki.com/Ridley_(SSBU)

## Specials

### Neutral B — Plasma Breath
- Hold to charge, release a burst of **1–5 fireballs**, fired one every **8 frames**. Full charge at frame ~42;
  fireballs come out ~14 frames after release. Uncharged: startup ~29, total ~55; charged ~102 total.
- Each fireball 4.5% clean / 3.5% late, scaled by **1 + 0.25 × charged_frames / 26** (≈5.67 / 4.41 full);
  all five ≈28.3%.
- Fireballs leave the mouth at a **random angle range and bounce randomly** off the ground: the port must draw
  from the sim RNG here (and replays depend on it).
- **Mouth hurtbox**: while charging (≈frames 16–45, and ~9 frames after release) any hit to the mouth
  detonates the plasma on Ridley: 8–20% self-damage scaling with charge (max by frame ~41) and a ~52–56-frame
  recoil animation (sources give 52 and 56).
- Aerial behaviour (stall/push-back) isn't stated on the wiki — check in the game.

Sources: https://www.ssbwiki.com/Plasma_Breath, https://ultimateframedata.com/ridley

### Side B — Space Pirate Rush
- Command grab, startup ~22, grounded or aerial.
- **Grounded**: Ridley grabs and **drags the victim along the floor**, faster than Sonic's dash; drag hits every
  ~4 frames (4% slam, then 2% per drag hit). With ~9% damage-based armor (taking 0.75× damage) during the drag.
- Ends at a **ledge** (throw off: 7%), or Ridley releases with special/attack; on walk-offs it continues to the
  blast line (Ridley can self-KO if he doesn't cancel).
- **Wall/impassable object**: victim is slammed into the wall (12%), a stage-spike-like hit.
- **Aerial**: Ridley grabs and both fall; on landing it becomes the grounded drag; off-stage it can carry both
  into the blast zone. Aerial throw/jump release 7%.
- **Mash out**: escape difficulty depends on the percent difference — harder when the victim has 30%+ more
  damage than Ridley, stepping in 30% intervals.
- Ridley can **jump out** of the throw animation.
- Ledge/aerial throw KOs ~130%+.

Sources: https://www.ssbwiki.com/Space_Pirate_Rush, https://ultimateframedata.com/ridley

### Up B — Wing Blitz
- Ridley flaps, then rockets in one of **four directions** chosen with the stick (up, forward, back, down).
  Startup ~34–37 depending on direction. Ends in special fall.
- Damage 18% up, 16% forward/back, 15% down (meteors aerial targets; can ledge-trump), 5% on landing from the
  down version.
- Wing intangibility during the travel (~frames 34–57 up, 36–59 horizontal).
- Check at port: what happens when the horizontal version meets a wall.

### Down B — Skewer
- Startup ~30; Ridley rears the tail and stabs forward. Total ~96 on a sweetspot hit, ~67 on a miss.
- **Sweetspot** (the barb's centre): 45% on the stab + 10% on retraction (55% total, the game's largest single
  move). Grounded target: **crumple** (stamina-style collapse); the victim acts ~4 frames before Ridley, so
  there's no guaranteed follow-up. Aerial target: launched ~30° with low set knockback; neither fighter has
  gravity during the animation. Causes the Special Zoom. Ridley is invulnerable during the sweetspot
  animation. Ignores most armor (it behaves as a hit-grab).
- **Sourspot** (rest of the tail / graze): ~5–10%, a flinch; Ridley suffers no hitlag on the graze.
- Can pierce two opponents; only the primary target takes the retraction.
- Very low shield damage (8.0.0 raised the sweetspot's to 10%). Doesn't hit through walls; doesn't work on
  the Home-Run Contest sandbag.

Sources: https://www.ssbwiki.com/Skewer, https://ultimateframedata.com/ridley

## Notable normals and throws

- **Jab**: 4-frame startup, three hits plus a rapid finisher (2 / 1.5 / 5 / 2).
- **Down air**: double stomp, startup ~11, 14% meteor on the clean hit (frames ~11–18), 12% late.
- **Forward smash**: 20%, startup ~10–11, KOs under 80% from centre.
- **Up smash**: 17%, startup ~10, leg intangibility ~12–17.
- **Throws**: down throw combos at low/mid %; up throw does the most damage (8% + 4%).

Sources: https://www.ssbwiki.com/Ridley_(SSBU), https://ultimateframedata.com/ridley

## Final Smash — Plasma Scream

Ridley flies forward; anyone caught is carried into a cinematic where Ridley blasts Samus's gunship (Ridley
reference). Victims at **100% or more before the cutscene ends are KO'd outright**.

## Version notes

8.0.0 raised Skewer's damage and shield damage and made grab-invulnerable targets take full damage without
hitstun. Our files are 13.0.2.

## Verify checklist

1. Ridley has two midair jumps (three jumps total).
2. Plasma Breath: tap gives one fireball; full hold gives five, 8 frames apart.
3. Fireball spread and bounce differ between tries (random), and replays reproduce them.
4. Hit Ridley's mouth during the charge: he takes 8–20% (more for longer charges) and a long recoil.
5. Space Pirate Rush on the ground drags the victim along the floor with repeated small hits.
6. Drag into a wall: wall slam hit (12%). Drag to a ledge: it stops and throws off.
7. Aerial Space Pirate Rush grabs, falls, and becomes a ground drag on landing.
8. Mash out of the drag: harder when the victim has much more damage than Ridley.
9. Armor during the drag: a weak hit (<9%) doesn't stop it, Ridley takes 0.75× damage.
10. Wing Blitz goes in each of four directions; down meteors airborne targets; ends in special fall.
11. Skewer tip on a grounded opponent: ~55% total and crumple; with the tail's base: a small flinch.
12. Skewer tip on an airborne opponent: low launch, no gravity during the stab.
13. Down air clean hit meteors; late hit doesn't.
14. Plasma Scream: an opponent at 100%+ is KO'd at the end of the cutscene.

## Sources

- https://www.ssbwiki.com/Ridley_(SSBU)
- https://www.ssbwiki.com/Plasma_Breath
- https://www.ssbwiki.com/Space_Pirate_Rush
- https://www.ssbwiki.com/Skewer
- https://ultimateframedata.com/ridley

## Mechanics audit 2026-12
(SSBWiki Ridley (SSBU) page fetched 2026-12-02; Tier 4; statuses checked against our code on 2026-12-02. Ultimate only.)

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Plasma Breath charge: up to five fireballs, damage rising with the charge | Ultimate | IMPLEMENTED | claim ult.ridley.breath-charge (fitted); sp_ridley_nhold compared to 427 | H |
| Plasma Breath fireball spread (random launch angle) | Ultimate | IMPLEMENTED | claim ult.ridley.breath-angle (our gameplay RNG stream) | M |
| Plasma Breath misfire: a hit to the mouth during the charge hurts Ridley and puts him in recoil | Ultimate | PARTIAL | the charge status runs on the interpreter, but no scenario hits Ridley during the charge and the mouth check is not found in our code | M |
| Space Pirate Rush: command grab, drag, throw off the ledge | Ultimate | PARTIAL | claims ult.ridley.rush, -rush-hit-stop; sp_ridley_hit to 550; the victim's place on the claw is windowed | H |
| Space Pirate Rush: drag along a wall and the wall throw | Ultimate | PARTIAL | the drag statuses (488..493) run from the lua, but no scenario has a wall | M |
| Space Pirate Rush: drag jump / aerial version | Ultimate | PARTIAL | claim ult.ridley.drag-jump-throw unverified; the air catch whiffs differently (claim ult.ridley.air-rush-grabbable, open) | M |
| Space Pirate Rush: armour from frame 22 | Ultimate | IMPLEMENTED | PB-ARMOR-U: the generic armour reads SPECIAL_S_DRAG_F's `set_no_reaction_mode_status` (claims ult.armor.*); not recorded | M |
| Mash-out from the drag | Ultimate | PARTIAL | `ult_lua_nat.c` n_c_start_clatter keeps the timer; mashing is read only for the catches that have a trace | L |
| Skewer tip: impale for 45 + 10 and the crumple | Ultimate | IMPLEMENTED | claims ult.ridley.skewer-hit-flow, -release, -throw-hit; sp_ridley_dwnhit | H |
| Skewer in the air: weak push, shaft hit | Ultimate | PARTIAL | sp_ridley_airdwn to 407: the attacker's hit stop differs (claim ult.ridley.skewer-catch) | M |
| Skewer on grab-immune targets | Ultimate | MISSING | no grab-immunity rule found for the stab | L |
| Wing Blitz: four directions, wall/ceiling bonk without helplessness | Ultimate | IMPLEMENTED | up, forward and air forms checked (sp_ridley_uphit, _uptoward, _airup); the back/down angles and the bonk run from the same lua and are not traced; FighterSpecializer_Ridley request_special_hi_wall_effect is an effect only (no-op) | H |
| Down air stall-then-fall, meteor | Ultimate | IMPLEMENTED | claim ult.ridley.dair-gravity | M |
| Extra jumps (three midair jumps) | Ultimate | IMPLEMENTED | jump count from the fighter's params (common JUMP_AERIAL on the interpreter) | M |
| Plasma Scream | Ultimate | N/A | Final Smash | L |

Sources: https://www.ssbwiki.com/Ridley_(SSBU)
