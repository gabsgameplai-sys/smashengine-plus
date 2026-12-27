# Bowser Jr. — mechanics brief

> **Tier 4 (DESIGN §3): unverified, summarised from community wikis.** Claims to check against the
> game files and traces at port time, never facts. Frame numbers are approximate.
> Engine ids: `bowser_jr` (data/fighters.toml); sm4sh kind `koopajr`, ultimate kind `koopajr`.

## Smash 4 (target 1.1.7)

### Unique systems

**Koopalings are costumes.** Larry, Roy, Wendy, Iggy, Morton, Lemmy and Ludwig are alternate
costumes 2–8 of the same fighter (kind `koopajr`): same moveset and stats, own models and voice
clips and announcer call. No mechanical difference; a costume slot only picks model/voice/name.

**Junior Clown Car damage split.** Jr. is always in the car. Hurtboxes on the car take ~0.88×
damage; hurtboxes on Jr. himself take ~1.15×. In SSB4, when a hitbox overlaps both, **Jr.'s
hurtbox wins**, so the bad multiplier applies more often than not. Port: per-hurtbox damage
multipliers plus a priority rule when several of the victim's hurtboxes are hit at once.

**The car as a state.** Jr. loses the car during Abandon Ship and is a small, car-less fighter
(hammer only) until it comes back.

### Specials

#### Neutral — Clown Cannon
Chargeable cannonball fired from the car's mouth. Damage/distance grow with charge: ~8.5% close
uncharged to ~20% close fully charged (less at range: ~5.9–14%). Pages disagree on whether the
SSB4 ball drops after its straight travel (the SSB4 fighter page says it falls; the move page says
only Ultimate's does): check the SSB4 article's motion. Reflectable as a normal projectile.

#### Side — Clown Kart Dash
The car becomes a kart. A short wheel-spin delay, then it drives forward; contact damage scales
with current speed (holding forward accelerates faster; top speed after a few seconds). Pressing
attack or the opposite direction triggers a **spinout** (much more knockback). Jump hops out
without becoming helpless (in the air it costs his remaining midair jump); he can air dodge out.
Driving off an edge continues with a hop; hitting a wall in the air bounces him up and keeps his
midair jump. Long horizontal recovery and his main approach.

#### Up — Abandon Ship!
The car launches Jr. high, then falls (~5% while falling) and explodes (~13%, solid knockback).
Jr. is **not helpless**: he can air dodge or swing a hammer (~15%, KOs ~115%). No midair jump
or specials until the car returns. The car returns on landing or ledge grab. If Jr. is hit by a
moderately strong attack while car-less he can press attack to recall the car; weak hits don't
allow it (gimpable).

#### Down — Mechakoopa
Drops a wind-up Mechakoopa that walks forward, turns at ledges (its hurtbox can still knock it
off), and explodes on contact with a foe or after ~5 s (~2% contact + ~7% blast). **One at a
time**; the move fails while one exists. It is an item: Jr. or foes can pick it up and throw it
(picking it up resets its timer; a thrown one explodes on hit).

### Notable normals and throws
- Most normals are car gadgets (drills, forks, boxing glove, spinning blades): disjointed for a
  heavy. Jab ends in a very strong finisher (one of the strongest jab finishers).
- Ground mobility is poor without Kart Dash.

### Final Smash
**Shadow Mario Paint**: Jr. becomes Shadow Mario and paints a big X; fighters caught in it take
damage and the X explodes after a delay.

Sources: https://www.ssbwiki.com/Bowser_Jr._(SSB4), https://www.ssbwiki.com/Abandon_Ship!,
https://www.ssbwiki.com/Mechakoopa, https://www.ssbwiki.com/Clown_Kart_Dash,
https://www.ssbwiki.com/Clown_Cannon

## Ultimate (target 13.0.x)

### Changes from Smash 4
- **Hurtbox priority flipped**: the car's hurtbox now wins over Jr.'s, so most hits take the
  ~0.88× multiplier (same multipliers).
- Clown Cannon: faster startup, **two cannonballs can exist at once**, it spirals/falls after
  travelling, and the falling ball does heavy shield damage (two hits can nearly break a shield).
- Kart Dash: near-instant top speed and contact damage; spinout faster (~f5 → ~f3) and a real KO
  move (~125%). Jumping out early in the air keeps the double jump; air dodge out is gone.
- Abandon Ship: longer, bigger hammer; the car **no longer returns on ledge grab** (landing only).
- Mechakoopa: grabs onto a foe it touches (guaranteed blast); walking into a shield switches it off
  and it becomes an item the defender can take.
- Jab finisher still extremely strong but less total damage; forward tilt got a sourspot.

### Final Smash
**Shadow Mario Paint** again.

Sources: https://www.ssbwiki.com/Bowser_Jr._(SSBU), https://www.ssbwiki.com/Mechakoopa,
https://www.ssbwiki.com/Clown_Kart_Dash, https://www.ssbwiki.com/Clown_Cannon

## Verify checklist
- [ ] Costumes 2–8 are the Koopalings with identical moves and frame data.
- [ ] Hit the car vs Jr.'s head with the same move: ~0.88× vs ~1.15× damage; with a hitbox
      covering both, SSB4 applies Jr.'s ×1.15 and Ultimate the car's ×0.88.
- [ ] Clown Cannon charged vs uncharged damage and range; (Ultimate) two balls on screen at once.
- [ ] Kart Dash damage grows with speed (SSB4 slow ramp, Ultimate instant); reversing spins out.
- [ ] Jump out of Kart Dash in the air: not helpless; (SSB4) midair jump gone; (Ultimate) kept
      if early.
- [ ] Abandon Ship: car falls and explodes on foes; Jr. can hammer and air dodge but not jump.
- [ ] Car returns on landing; (SSB4) also on ledge grab, (Ultimate) not.
- [ ] Hit car-less Jr. with a strong move, press attack: the car comes back; weak hit: it doesn't.
- [ ] Second Mechakoopa while one walks: the move fails.
- [ ] Mechakoopa turns at a ledge; explodes after ~5 s; can be picked up and thrown by a foe.
- [ ] (Ultimate) Mechakoopa walking into a shield shuts off and becomes an item.
- [ ] Jab finisher launches hard.

## Mechanics audit 2026-12
SSBWiki read (Bowser Jr. (SSBU), with its changes from Smash 4), Tier 4; statuses checked against our code on 2026-12-02.

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Clown Car hurtboxes take less damage, Jr.'s more; which wins on overlap | Smash 4 | MISSING | the hurtbox loader keeps no per-hurtbox damage multiplier | H |
| Clown Car / Jr. damage split | Ultimate | MISSING | ult_match.c's hit_data loader reads offsets, size, part, height and status only; no multiplier, no priority rule | H |
| Clown Cannon | Smash 4 | PARTIAL | the motion runs (kApproxSpecials 0xb); the cannonball is not in kSimpleWeapons, so nothing is fired | H |
| Clown Cannon (charge, ball flight, two at once) | Ultimate | IMPLEMENTED | claims ult.koopajr.cannonball, ult.koopajr.cannon-start-mul; sp_koopajr_nhit, _nhold. The two-ball limit is not recorded | H |
| Clown Kart Dash (dash, spin-out, hop, speed-scaled damage) | Smash 4 | PARTIAL | approximate MSC; the kart is a model-only prop (sm4sh_match.c prop articles) | H |
| Clown Kart Dash | Ultimate | PARTIAL | the kart article and the ground dash equal the game (ult.koopajr.kart, -dash-speed, -cliff-jump); the air version is unverified (ult.koopajr.kart-air) and the speed-scaled hit lands a record off (ult.koopajr.kart-damage, open) | H |
| Abandon Ship (car falls and explodes, Jr. on his own with a hammer) | Smash 4 | MISSING | the up special is not enabled (kApproxSpecials 0xb has no Hi bit) | H |
| Abandon Ship | Ultimate | IMPLEMENTED | ult_ft_koopajr_art.inc (remain clown); claims ult.koopajr.abandon-start, -remainclown, -remainclown-model; sp_koopajr_uphit2 | H |
| Mechakoopa (walks, grabs, explodes) | Smash 4 | PARTIAL | the throw motion runs; no Mechakoopa item is made | M |
| Mechakoopa | Ultimate | MISSING | item 0x92 is not modelled (claims ult.koopajr.mechakoopa, ult.koopajr.articles, open) | M |
| One Mechakoopa at a time | both | MISSING | follows from the rows above | L |
| Koopalings as costumes (own voice) | Smash 4 | IMPLEMENTED | sm4sh_audio.c picks the voice bank by costume | L |
| Final Smash | both | N/A | out of scope (docs/PORTING.md §9.1) | L |

Notes: leads from the page, not facts: in Ultimate the car takes 0.88x and Jr. 1.15x, and the car's hurtbox wins an overlap (the reverse of Smash 4).

Sources: https://www.ssbwiki.com/Bowser_Jr._(SSBU)
