# Min Min (Ultimate) — mechanics brief

> **Tier 4** (DESIGN §3): community sources, unverified against the game. Not a claims.toml entry.
> Frame numbers are approximate; exact values come from the game files at port time.
> Engine kind: `tantan` (data/fighters.toml; currently "broken": her arms are articles, not
> simulated, so no jab, tilts or grab). Written 2026-10-04.

## At a glance

Long-range zoner whose forward/neutral/back attacks throw **extendable ARMS**: separate article
objects on a spring "arm" that fly out, can be **steered**, and bounce back off shields and walls.
Left ARM (attack button) is always **Dragon**; right ARM (special button) is one of three and is
swapped with down B. Several ground attacks let her **walk and jump while the arm is out**. Porting
work: the arm article (its own position, steering, retraction, no hurtbox on the extended arm), the
per-arm hitbox table, the Power Dragon timed buff, and the two-arm "press both" behaviour.

## Unique systems

**Two arms, two buttons.**
- Attack (A) drives the **left ARM = Dragon** (fixed).
- Special (B) drives the **right ARM**: Ramram, Megawatt or Dragon, changed with down B.
- On the arm moves (forward tilt, forward smash, forward/back/neutral air, the B punches) she can
  press the other button during the move to throw the other arm too (f-tilt can fire the second arm
  from ~f17); each arm has its own damage and speed.

**The three right ARMS** (as the community describes them):
| ARM | Speed | Power | Charged (hold ≥ ~15 frames / smash) |
|---|---|---|---|
| Ramram (chakram) | fastest | weakest; curves upward | catches fire |
| Dragon | middle | middle | on forward smash it fires a homing-ish **laser**; charged: stronger laser |
| Megawatt | slowest | strongest; heavy armor-like weight | electrified |
Example damages on forward tilt: Dragon ~8, Power Dragon ~9.2, Ramram ~5, Megawatt ~11.

**Arm behaviour.**
- Hitboxes are **only on the fist/weapon**, not along the extended arm; the extended arm has **no
  hurtbox** (fully disjointed). Grab ARMS lack hurtboxes ~f18–38.
- Arms can be **angled** up/down when thrown and steered slightly in flight.
- An arm that hits a **shield, wall or floor bounces back** (retracts early).
- Lasers can't be reflected.
- She can walk slowly and jump while a tilt arm is out.
- Smash input on forward/back air makes a slower, longer, stronger arm ("aerial smash attacks").

**Power Dragon**: after she **throws** an opponent (or while she has the Final Smash meter/aura —
verify), her left Dragon ARM is powered for ~20 s: flames on it, more damage and KB (~×1.15 by the
numbers above), stronger laser.

Sources: https://www.ssbwiki.com/Min_Min_(SSBU), https://ultimateframedata.com/min_min

## Specials

### Neutral B — Punch (right ARM)
Throws the right ARM straight ahead; holding charges it (Ramram ignites, Megawatt electrifies,
Dragon fires the laser on smash-like charge). Usable in the air.

### Side B — Punch (right ARM)
Same right-arm punch, thrown at an angle (community: works like the neutral one; verify any
difference in the files).

### Up B — ARMS Jump (ground) / ARM Hook (air)
- Grounded: **ARMS Jump**, a springboard leap; can be charged for height and angled; intangible
  ~f8–13 of the ascent.
- Airborne: **ARM Hook**, a Dragon-arm tether from ~f5 that grabs the ledge; it retracts when she
  presses up or any button. If it hits an opponent it does damage and can KO near the edge ~110%
  (~95% powered).

### Down B — ARMS Change
Swaps the right ARM to the next one (Ramram → Megawatt → Dragon → …, verify the order). Active on
frame 1, no end lag, can attack immediately.

## Notable normals and throws
- Jab: three hits into a rapid jab.
- Up tilt: kick, ~f5. Down tilt: ~f10, leg intangible ~f10–14.
- Up smash: ~f8, **reflects projectiles** ~f6–15, leg intangibility. Down smash: ~f6.
- Forward smash: the Dragon laser option (~12–16; powered ~15–20); Megawatt ~19–21.
- Neutral air: swings the arm around her; arm intangible.
- Grab: arm grab (long range); throws ~9 / 14 / 10 / 8 (f/b/u/d); any throw gives Power Dragon.

## Final Smash
**ARMS Rush**: a left-ARM reach that traps whoever it hits, then a cinematic where other ARMS
fighters pile in and Min Min finishes with a Dragon laser.

## Version notes
Released 8.1.0 (DLC). Several later tweaks to arm speeds and laser; numbers here are 13.0.x-era
community data.

## Verify checklist
1. Attack throws the left Dragon ARM; special throws the right ARM.
2. Down B swaps the right ARM instantly and she can punch on the next frame.
3. During forward tilt, pressing the other button throws the second arm.
4. The extended arm has no hurtbox (an opponent's attack on the arm doesn't hurt her), only the fist
   hits.
5. An arm hitting a shield or wall bounces back early.
6. She can walk and jump while a tilt arm is extended.
7. Arms can be angled up/down on throw.
8. Forward smash with Dragon fires a laser; the laser can't be reflected.
9. After any throw the left ARM flames for ~20 s and hits harder.
10. Up B on the ground is a springboard jump; in the air it's a tether that grabs the ledge.
11. Up smash reflects projectiles during its early active frames.
12. Smash-input fair/bair is slower and longer-ranged than a normal fair/bair.

## Sources
- https://www.ssbwiki.com/Min_Min_(SSBU)
- https://ultimateframedata.com/min_min

## Mechanics audit 2026-12
(SSBWiki Min Min (SSBU) page fetched 2026-12-02; Tier 4; statuses checked against our code on 2026-12-02. Ultimate only, Min Min is not in Smash 4.)

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Two ARMS: left always the Dragon (attack button), right Ram Ram / Megawatt / Dragon (special button); arm partial motions, the combo stance | Ultimate | IMPLEMENTED | interpreter with the arm partials; claims ult.tantan.arm-partial, -attack-interrupt, -partial-set-root, -arm-partial-first-step; sp_tantan_hit, _downhit, _uphit whole | H |
| ARMS Change: the down special cycles the right ARM (2 -> 1 -> 0 -> 2), no status of its own | Ultimate | PARTIAL | `ult_ft_tantan.c` ult_tantan_special_lw (claim ult.tantan.arm-swap, fitted); the cool-down ints and the untraced air statuses are guessed (divergence ult.tantan.arm-swap-open) | H |
| Arm flight: the rope and fist articles, reach, hold on hit, return | Ultimate | PARTIAL | `ult_ft_tantan_art.inc` with reach tables read off the traces (claims ult.tantan.arm-reach, -ram, -megawatt, -fist-box, -ring-flight, -arm-end); the game simulates a spring chain (divergences ult.tantan.arm-articles, -arm-places-open) | H |
| Angling the arms (tilts, forward smash; back air by the smash input) | Ultimate | PARTIAL | the stick reaches the lua; the fitted reach tables cover only the recorded straight shots | M |
| Dragon laser (forward smash held with the Dragon) | Ultimate | MISSING | no beam in the arm articles' code (the wave 32h audit lists the beam statuses as not modelled) | M |
| Charged ARMS by the smash input (flaming Ram Ram, electric Megawatt, stronger laser) | Ultimate | PARTIAL | the held neutral special's short punch is modelled (claim ult.tantan.short-punch); the left fist in the smash hold is not fitted (sp_tantan_smash windowed to 341) | M |
| Powered-up Dragon ARM for ~20 s after a throw, lost on grab / stun / sleep / untech | Ultimate | MISSING | nothing sets or reads a power-up for the left arm | M |
| Arms have no hurtbox; they bounce off shields, walls and floors | Ultimate | PARTIAL | no hurtbox on the arm articles (as in the game); the BOUND status is only answered to the lua (`ult_ft_tantan_art.inc`), nothing sends a fist into it on a shield or a wall | M |
| ARMS clank and trade (an attack knocks the arm back), ARMS not reflectable | Ultimate | MISSING | the fist's clank reaction and the DAMAGE status of the punch articles are not modelled | M |
| ARMS Jump (ground) intangibility; ARM Hook (air) as a tether to the ledge | Ultimate | IMPLEMENTED | interpreter (sp_tantan_uphit whole); the hook's ledge hang through `ult_cliff.c`'s lasso list (sp_tantan_tether) | H |
| Up smash reflector and leg intangibility | Ultimate | PARTIAL | the intangible nodes come from ACMD HIT_NODE; the reflector was not compared | L |
| Grab with the arms (an extended grab, not a tether) | Ultimate | PARTIAL | claims ult.tantan.catch-*; the grab's arms are not articles yet (data/fighters.toml note, divergence ult.tantan.arm-articles) | M |
| ARMS Rush (Final Smash) | Ultimate | N/A | Final Smash (PORTING §9.1) | L |

Notes: the brief for this audit put the arm swap on the neutral special and gave Min Min a "Spring" ARM and a wall jump. The wiki has the swap on the down special
(the neutral special fires the right arm), names the up special ARMS Jump on the ground and ARM Hook in the air, and says nothing about a wall jump, so no row is
given for one.

Sources: https://www.ssbwiki.com/Min_Min_(SSBU)
