# Sora (Ultimate) — mechanics brief

> **Tier 4** (DESIGN §3): community sources, unverified against the game. Not a claims.toml entry. Frame numbers are approximate; exact values come from the game files at port time. Engine kind: `trail` (data/fighters.toml). Written 2026-10-04.

## At a glance

A floaty lightweight (weight 85, gravity about 0.064, Kirby-like) with a weak first jump and a high, delayed
double jump. The porting problems: a neutral special that **cycles three spells in a fixed order**, with the
position kept per fighter for the whole match; **chained aerials and jabs** that continue on hold or repeated
presses; a special-to-special cancel (up B → side B); and a counter that **reflects projectiles backwards**.

## Unique systems

### Magic cycle (neutral special state)
- Fixed order: **Firaga → Thundaga → Blizzaga → Firaga …**. Each use moves to the next spell. You can't pick
  one or skip one.
- The position **persists across stocks**, so it is fighter state for the whole match, not per stock.
- **Air stall**: each airborne use stops his vertical momentum, at most 3 stalls per airtime. A fourth use
  doesn't stall.

### Chained moves
- **Nair and fair are three-hit chains**. Press once for hit 1; hold the button or press again for the next.
  The next hit is allowed about f20–23 after the previous one. **Fast-falling during fair 1** cancels his
  upward momentum, so it confirms into a grounded follow-up.
- **Jab** is 3 hits (slash, thrust, spin), first hit about f5. **F-tilt** is a 1 → 2 combo with a third
  part; **u-tilt** is a multi-hit.

Sources: https://www.ssbwiki.com/Sora_(SSBU) · https://ultimateframedata.com/sora

## Specials

### Neutral B — Magic
- **Firaga**: tap to fire fireballs, one about every **36 frames** (first about f16), about 5.6% clean falling
  to 4.8% late. **Each fireball is one cast**, so it advances the cycle (check in a playtest).
- **Thundaga**: three bolts strike **in front of him in sequence** (about f30, 44, 58). They can combo into
  each other, and the last KOs.
- **Blizzaga**: a short-range spray of ice crystals with a windbox from about f13 and hits from about f15
  (about 1.8–3.6% per part). A **high chance to freeze** at mid to high %. The freeze is %-dependent and not
  random as far as the sources say; check whether there is an RNG roll.

### Side B — Sonic Blade
- Up to **three lunges** (hits about f17, 45, 73). The second and third are optional, triggered by pressing
  again.
- Each lunge can be **aimed with the stick**. Holding special instead **locks on** to the nearest opponent
  automatically, and its last hit has slightly more knockback.
- About 5.2% on the first hit, 3% on the others. **Helpless at the end**, even on the ground.

### Up B — Aerial Sweep
- A rising multi-hit spin (about f9) with strong knockback on its last hit. It rises the same from the ground
  or the air.
- From about **f50**, near its apex, it can **cancel into Sonic Blade** for more distance. Otherwise he is
  helpless.

### Down B — Counterattack
- Counters only from the **front**, about f8–25 (move starts about f7).
- Melee hits put the attacker into a **rebound** state, and it **interrupts even intangible or invincible
  moves**. The wiki says the counter deals ×1.5 the countered damage. Check whether that comes from Sora's
  own strike or applies to the attacker's hit.
- **Projectiles are reflected backwards**, out behind Sora (×1.4 damage). Nearly every other reflector sends
  them forward, so the reflect direction has to be a parameter.

## Notable normals and throws

- **Dash attack** about f7, lower legs intangible about f7–18.
- **D-smash** hops before it hits, about f20, fully intangible about f3–6 and lower body about f7–10. It
  vaults over low attacks.
- **U-smash** has more forward reach than it looks and is among the strongest u-smashes. **F-smash** is
  strong but slow (about f16).
- **Dair (Hurricane Blast)**: a long-lasting stall-then-fall (about 9.8%) plus a landing hit (about 5.5%).
- **Uair** has a scoop hit about f10–11.
- Throws: d-throw and b-throw start combos. B-throw KOs middleweights around 120% at the edge and has a
  collateral hitbox (about f11–31) that can hit bystanders.

## Final Smash — Sealing the Keyhole

A beam opens a giant Keyhole. Anyone it catches is sealed behind a door that explodes (about 16 + 24%).
**Any opponent at 100% or more when it explodes is KO'd outright**, a rule-based KO, not a knockback one.

## Version notes

Sora got no balance changes. 13.0.1 only aligned his jab-reset animation with the rest of the cast. Read the
values from 13.0.2 (ult.version).

## Verify checklist

1. Use neutral B four times: Fire, Thunder, Blizzard, Fire. Lose a stock in between: the cycle keeps its
   place.
2. Mash Firaga: each fireball advances the cycle? Note the result.
3. In the air, neutral B four times: the first three stall the fall and the fourth doesn't.
4. Blizzaga on Mario at 0% and again at 120%: does it freeze, and is the result the same every time at a
   given %?
5. Thundaga: three bolts in sequence in front of him, chaining into each other.
6. Nair: a tap gives 1 hit, holding gives all 3. Same for fair. Fair 1 plus a fast fall lands quickly.
7. Sonic Blade: three presses aimed up, forward, down. Hold special: it tracks the opponent. Helpless at the
   end.
8. Up B, then side B near the apex: it cancels into Sonic Blade.
9. Counterattack against Fox's laser from the front: the laser goes out behind Sora. From behind: no
   counter.
10. Counterattack against a melee hit: the attacker rebounds.
11. D-smash dodges a low attack (Kazuya's down-back tilt, or a d-tilt).
12. Double jump: a delayed, high rise after a weak first jump.
13. Final Smash on a 100%+ opponent: KO'd when the door explodes. On one at 50%: survives.

## Sources

- https://www.ssbwiki.com/Sora_(SSBU)
- https://ultimateframedata.com/sora

## Mechanics audit 2026-12

(SSBWiki's Sora (SSBU) page fetched; Tier 4 leads; statuses checked against our code on 2026-12-02. Smash 4: N/A, Sora is Ultimate only. The Final Smash is out of scope, PORTING 9.1.)

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Magic cycle Fire, Thunder, Blizzard (advances on each cast) | Ultimate | IMPLEMENTED | `ult_lua_nat.c` `n_trail_change_magic` (claim ult.trail.magic-cycle; sp_trail_magic3 verified) | H |
| The spell order kept through a KO | Ultimate | PARTIAL | the instance int is never reset on purpose, but no recording checks it across a rebirth | L |
| Air stall on the first air cast of each spell (3 per airtime) | Ultimate | PARTIAL | `ult_lua.c` `trail_air_hop` hops for Fire only (status 484), once per airtime (claim ult.trail.air-hop); Thunder's and Blizzard's air casts follow their own code (sp_trail_airmagic), the 3-stall limit is untested | M |
| Thunder (cloud, bolts), Blizzard (shards, freeze) | Ultimate | IMPLEMENTED | claims ult.trail.thunder-*, -ice-*; sp_trail_thun_*, sp_trail_thunder_hit | H |
| Sonic Blade: up to three thrusts, stick redirect | Ultimate | IMPLEMENTED | interpreted; sp_trail_side_a / _b verified | H |
| Sonic Blade lock-on (special held: aims at the nearest foe) | Ultimate | PARTIAL | the target search diverges from tick 384 of sp_trail_side_c; Sonic Blade in the air next to a fighter is unrecorded | M |
| Aerial Sweep (rises from the floor, links into Sonic Blade near the top) | Ultimate | PARTIAL | the takeoff from the floor isn't modelled (claim ult.trail.sweep-takeoff: the sim falls into FALL a record late) | H |
| Counterattack (counter, reflection sent behind him, turns on a hit from behind) | Ultimate | PARTIAL | the game's status code runs on the interpreter, but nothing is recorded (an idle dummy can't trigger it); reflection direction unverified | M |
| Floaty air physics (gravity 0.064, fall 1.44) | Ultimate | IMPLEMENTED | fighter_param values through the shared air physics | H |
| Air dodge differences | Ultimate | N/A | the wiki lists none; his air dodge is the universal one | - |

Sources: https://www.ssbwiki.com/Sora_(SSBU)
