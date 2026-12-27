# Villager — mechanics brief

> **Tier 4 (DESIGN §3): unverified, summarised from community wikis.** Claims to check against the
> game files and traces at port time, never facts. Frame numbers are approximate.
> Engine ids: `villager` (data/fighters.toml); sm4sh kind `murabito`, ultimate kind `murabito`.

## Smash 4 (target 1.1.7)

### Unique systems
- **Pocket storage.** One slot. Neutral B stores a projectile or item; the stored object lives
  outside the stage (no physics, no timer drawn) until Villager pulls it out with neutral B again.
  In Smash 4 the stored object is discarded after ~30 s, if Villager goes through a door, or on KO.
- **Many moves spawn their own objects** (articles): Lloid, sapling/tree, watering can spray,
  axe, slingshot pellets, bowling ball, fireworks, turnips, Balloon Trip balloons. Most of the
  kit is article logic, not hitboxes on Villager's body; several are pocketable/reflectable by
  others (pellets, Lloid, bowling ball is a hitbox-carrying article too).
- **Ownership transfer.** An opponent who fells Villager's tree owns the falling-tree hitbox.

### Specials
#### Neutral — Pocket
- A short-range grab-box in front of Villager that catches projectiles and items in range; a few
  frames of intangibility on activation (so it beats incoming hits that land in that window).
- Release: the stored object comes back out. A projectile is re-fired forward with **×1.9 damage**
  (and more speed per wiki); an item appears in Villager's hand to use normally.
- Teammates' projectiles: an extra ×0.25 on top (≈ ×0.475 net) after patch 1.1.3.
- Can't pocket: Assist Trophies, Poké Balls, Smash Ball, Sandbag, Final Smashes, and projectiles
  without their own article/model. Heavy items (crates, barrels) can't be pocketed from someone's
  hands.
- Works in the air.
#### Side — Lloid Rocket
- **Tap:** fires Lloid forward; slows, then explodes on contact or after travelling slightly under
  an FD's length. ~7% early, ~5% late. Firing it immediately cancels Villager's own momentum (both
  axes) — a known recovery/knockback-survival trick.
- **Hold:** Villager rides Lloid. Stick adjusts speed; he can jump off. Collision ~16% (KOs ~120%).
  Helpless after jumping off, hitting a wall, or riding to the auto-explosion; if Lloid hits an
  opponent/object with a hurtbox he bounces up **without** going helpless. Riding does not cancel
  momentum.
- One Lloid per Villager on stage. Lloid can be reflected or destroyed, even while ridden.
#### Up — Balloon Trip
- Two balloons; mash B to flap upward, release to drift down; steer horizontally. Balloons detach
  after a few seconds.
- Balloons are separate hurtable objects: one popped → much weaker lift; both popped → helpless.
  Hits that would pop them usually hit Villager instead (and knock him out of helpless).
- Pressing attack cancels into helpless. Popping releases a small upward pop that allows a ledge
  grab.
- Since 1.0.8, re-use within a short time gives ~50% of the flight (a recharge, "helium").
#### Down — Timber
Three-state move driven by what Villager has on the field:
1. **No sapling:** plants a sapling at his feet (fails with a dud sound in the air or on steep
   slopes). Sapling lifespan ~14 s. One sapling per player.
2. **Sapling present:** watering can — a short push windbox (water, reflectable), grows the tree.
   A sprouting tree carries a hitbox (~18%, strong vertical, KOs ~85%).
3. **Tree present:** axe swing (~14%, KOs ~125%). The tree falls after being cut through (the wiki
   describes cuts per side; exact count TBD from files). Falling tree ~25% sweetspot (KOs ~60%),
   ~15% sourspot. Tree lifespan ~14 s, no stump.
- Felled trees can drop wood chips (~48.5%) or fruit (~1.5%).
- Any fighter can chop the tree with attacks and takes ownership of the fall.

### Notable normals and throws
- Forward/back air: slingshot pellets (projectile articles, ~2–7% by distance), reflectable and
  pocketable.
- Down air: holds 1–3 turnips chosen at random, damage scales with the count (~13% with three).
- Forward smash: drops a bowling ball (~15–17%, KO ~95%); it rolls off ledges and falls.
- Up smash: fireworks, multi-hit (~11% total, six hits). Down smash: shovel, **buries** grounded
  foes.
- Jab: Smash 4's is a simple punch combo (no rapid finisher). Back throw is one of the game's
  strongest; down throw combos at low–mid percent.

### Final Smash
Dream Home: a short-range trigger; Tom Nook's Nooklings build a house over the caught opponents
(~25% during construction), then it explodes (~15%, strong).

Sources: https://www.ssbwiki.com/Villager_(SSB4), https://www.ssbwiki.com/Pocket,
https://www.ssbwiki.com/Lloid_Rocket, https://www.ssbwiki.com/Balloon_Trip_(move),
https://www.ssbwiki.com/Timber

## Ultimate (target 13.0.x)

### Changes from Smash 4
- **Pocket:** no 30 s timeout; kept until used or KO. The pocketed object shows as an icon by the
  damage meter (fire/electric/explosive/etc.). Object timers (bob-omb fuse) freeze while stored.
  Projectiles keep their own trajectory on release (e.g. Pikachu's Thunder still travels down).
  Throw-out startup slower (~f5 → ~f9); less ending lag on catching. Pocketing a fighter-made item
  (R.O.B.'s Gyro, Wario's bike, K. Rool's crown) blocks the owner's redeploy.
- **Lloid Rocket:** steeper launch (~55° → ~60°), more base, less scaling knockback; slightly less
  ending lag.
- **Balloon Trip:** helium refills slower; with low helium only **one** balloon spawns (weaker
  ascent).
- **Timber:** less lag on plant/water; axe stronger on shield but much more ending lag; sprinkler
  windbox weaker.
- **Jab** is now a rapid jab with a finisher. Dash attack much faster (~f13 → ~f9).
- Down air now meteors on clean hit with any turnip count (startup ~f8 → ~f11).
- Down smash buries longer and lost the jab-lock. Forward smash charge multiplier lower.
- Landing lag reduced on all aerials. Patch v8.0.0 buffed jab and Timber; v1.2.0 added intangibility
  to Dream Home's activation.

### Final Smash
Dream Home, same structure; the house rotates during construction and the explosion is delayed.

Sources: https://www.ssbwiki.com/Villager_(SSBU), https://www.ssbwiki.com/Pocket,
https://www.ssbwiki.com/Balloon_Trip_(move)

## Verify checklist
- [ ] Pocket a Fox laser / Samus charge shot and release it: comes back with ~×1.9 damage, re-owned by Villager.
- [ ] Pocket an item (bob-omb): it appears in hand on release. (Ultimate) the fuse froze while stored and an icon showed by the meter.
- [ ] (Smash 4) A pocketed object vanishes after ~30 s.
- [ ] Pocket intangibility: an attack timed into the startup whiffs through Villager.
- [ ] Tap Lloid: travels ~an FD length, explodes on contact; firing it while launched stops Villager's momentum dead.
- [ ] Hold Lloid: ride, steer speed, jump off → helpless; hit an opponent → bounce up, not helpless.
- [ ] Only one Lloid at a time; reflecting a ridden Lloid turns it around with Villager on it.
- [ ] Balloon Trip: mashing ascends, release drifts down; pop one balloon (weaker lift), both (helpless). Immediate reuse gives a shorter trip.
- [ ] (Ultimate) Low helium spawns a single balloon.
- [ ] Timber cycle: plant (fails in air) → water (push windbox, tree grows with a hitbox) → axe → tree falls; an opponent chopping the tree owns the fall.
- [ ] Sapling and tree vanish after ~14 s.
- [ ] Down smash buries a grounded opponent; down air turnip count varies 1–3 and changes damage.
- [ ] Forward smash bowling ball rolls off a ledge and keeps falling.
- [ ] (Ultimate) Jab is a rapid jab with a finisher.

## Mechanics audit 2026-12
SSBWiki pages fetched 2026-12-02 (summaries only, Tier 4); statuses checked against our code on 2026-12-02.

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Pocket: catch a reflectable projectile, store, take out at x1.9 as Villager's own | Ultimate | IMPLEMENTED | `ult_ft_murabito_art_pocket.inc` (search, pull, store, take out); claims ult.murabito.pocket-catch / -pull / -takeout; sp_murabito_pocket, _pocket_mario | H |
| Pocket: catch and store | Smash 4 | MISSING | the MSC's catch window and pose run (`sm4sh_msc_sys_s4v.c`), but the catch box and pull are not built: the laser flies through (divergence sm4sh.murabito.pocket-open) | H |
| Pocket an item (bob-omb, R.O.B.'s Gyro, K. Rool's crown), blocking the owner's redeploy | Ultimate | MISSING | the search only takes reflectable weapons (`ult_ft_murabito_art_pocket.inc`); items are not candidates | M |
| Stored object discarded after ~30 s; teammate projectiles weaker on release | Smash 4 | MISSING | nothing can be stored yet | L |
| Pocket icon by the damage meter | Ultimate | N/A | HUD presentation, not sim | L |
| Lloid Rocket: tap flight, contact burst, fall after its flight time, one at a time | Ultimate | IMPLEMENTED | claims ult.murabito.rocket-reach / -fall / -follow / -shield; sp_murabito_* | H |
| Lloid Rocket: ride (hold B), bounce without helpless on a hit | Ultimate | IMPLEMENTED | claim ult.murabito.rocket-ride; the air take-off 0.027 off (divergence ult.murabito.ride-air-takeoff) | M |
| Lloid Rocket: rocket article and ride | Smash 4 | PARTIAL | Villager's body equals the game to the rocket's first contact; the rocket article and the ride are not made (divergences sm4sh.murabito.articles-open, .ride-open) | H |
| Lloid Rocket stops Villager's momentum on firing | both | IMPLEMENTED (Ult) / PARTIAL (S4) | the status scripts' energies run on the interpreter in Ultimate; in Smash 4 the body's energies equal the trace up to the rocket | M |
| Balloon Trip: two balloons, flap, pop, burst on leaving the move | Ultimate | IMPLEMENTED | claims ult.murabito.balloon-pair / -burst / -decel / -start-x | H |
| Balloon Trip: helium refill and the one-balloon case at low helium | Ultimate | PARTIAL | the balloon count picks the gravity and limit (`ult_kinetic.c` Balloon Trip type), but no refill rule was found in our code and no scenario covers a quick reuse | M |
| Balloon Trip | Smash 4 | PARTIAL | the flight equals the game (claim sm4sh.murabito.balloon-trip, PB-S4-SPECIALS); the balloons and flaps are not (divergence sm4sh.murabito.hi-balloons) | H |
| Timber: plant, water, sprout, tree, chop, fall, bound, stump; opponent chop owns the fall | Ultimate | IMPLEMENTED | claims ult.murabito.plant / sprout-grow / tree-fall / tree-bound / deforest-hit / tree-stale; sp_murabito_timber, _chop, _chopfox2 | H |
| Timber | Smash 4 | PARTIAL | the plant test and the statuses run (claim sm4sh.murabito.plant-test); seed, sprout, water, tree articles not made (divergence sm4sh.murabito.articles-open) | H |
| Down air turnip count (random 1-3) | Ultimate | PARTIAL | the draw is from the fighter random stream; the sim's draw call sites are not matched (divergence ult.murabito.dair-turnip-draw) | M |
| Down air turnip count | Smash 4 | PARTIAL | the ACMD runs; whether its random draw matches the game is unchecked (no claim) | M |
| Wood chip / fruit drop from a felled tree | both | MISSING | no drop item found | L |

Notes: the wiki says Ultimate's axe ending lag rose sharply and the tree bounces once before vanishing; both
come from the game's scripts, which the interpreter runs (tree-bound claim). Pocket's damage multiplier
(1.9) is read from param_special_n, so the wiki value only confirms it.

Sources: https://www.ssbwiki.com/Villager_(SSB4), https://www.ssbwiki.com/Villager_(SSBU)
