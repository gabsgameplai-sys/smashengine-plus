# Daisy (Ultimate) — mechanics brief

> **Tier 4** (DESIGN §3): community sources, unverified against the game. Not a claims.toml entry. Frame numbers are approximate; exact values come from the game files at port time. Engine kind: `daisy` (data/fighters.toml). Written 2026-10-04.

## At a glance

Echo of **Peach**. Since 3.0.0 she plays identically: the only gameplay difference left is the hurtbox
shape from her idle (slight crouch, raised arms) and her wider running pose. Porting Daisy = porting
Peach with Daisy's motion/model data. Peach isn't a newcomer, so her systems are summarised here.

## Peach's systems (shared)

- **Float:** hold jump in the air to hover at a fixed height for up to ~2.5 s (≈150 frames). Once per
  airborne period; refreshed on landing. Ground float: hold down + jump (or jump from a crouch) to float
  just off the floor. Aerials can be used during float and she keeps floating afterward; float-cancelled
  aerials have no landing lag in practice.
- **Vegetable (down B, ground only):** pulls an item from the floor. Turnip odds out of 58: smiley 35,
  bored 6, sleepy 5, shocked 3, laughing 3 (all 5% base), **winking 4 (10%)**, **dot-eyes 1 (16%)**,
  **stitch-face 1 (24%)**. Separately, **Bob-omb 1/100**, **Mr. Saturn 1/100**; the Beam Sword can't
  appear in Ultimate. Turnip damage scales with throw speed. (Daisy's turnip knockback matched Peach's
  in 3.0.0: base 25, growth 45.)
- **Neutral B Toad:** a counter (Toad sprays spores). Daisy's Toad is blue and not scared (cosmetic).
- **Side B Daisy Bomber:** hip-attack dash; identical to Peach Bomber.
- **Up B Daisy Parasol:** jump with parasol, then a slow parasol descent (not helpless while the parasol
  is open); identical.
- **Forward smash:** golf club / frying pan / tennis racket chosen in rotation (racket looks different
  for Daisy; same properties).
- **Final Smash Daisy Blossom:** puts nearby opponents to sleep, damages them, and drops healing items
  (daisies instead of peaches). Same mechanics.

## Differences from Peach

| | Peach | Daisy |
|---|---|---|
| Idle hurtbox | upright | slightly crouched, arms raised: shorter but wider |
| Run hurtbox | normal | wider |
| Toad | red, frightened | blue, smiling |
| Vegetable knockback | 25/45 | 25/45 since 3.0.0 (was 30/35) |
| Everything else | — | same numbers |

Sources: https://www.ssbwiki.com/Daisy_(SSBU) , https://www.ssbwiki.com/Vegetable , https://www.ssbwiki.com/Float

## Verify checklist
1. Float lasts ~2.5 s and can't be reused before landing; ground float from a crouch.
2. An aerial during float doesn't end the float.
3. Vegetable: pull several hundred turnips in a tool run and compare face frequencies with the 58 table.
4. Bob-omb and Mr. Saturn appear around 1 in 100 pulls; never a Beam Sword.
5. Toad counters a hit and the spores hit the attacker.
6. Forward smash cycles club → pan → racket.
7. Parasol: after up B she floats down with the parasol open and can act.
8. Compare idle hurtboxes against Peach: a high horizontal hit that hits Peach should miss Daisy (and the reverse for a wide one).

## Sources
- https://www.ssbwiki.com/Daisy_(SSBU)
- https://www.ssbwiki.com/Peach_(SSBU)
- https://www.ssbwiki.com/Vegetable
- https://www.ssbwiki.com/Float

## Mechanics audit 2026-12
(SSBWiki Daisy (SSBU) page fetched 2026-12-02; Tier 4; statuses checked against our code on 2026-12-02. Ultimate only. Daisy runs Peach's lua under her own params.)

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Float (about 2.5 s), the float's air control | Ultimate | IMPLEMENTED | claim ult.peach.float-energy; sp_daisy_float | H |
| Vegetable faces drawn from `daikon_N_prob`, with power by face; Daisy's own param group | Ultimate | IMPLEMENTED | `ult_ft_peach_art_veg.inc` p31_veg_make / p31_vgroup; the draw uses our gameplay RNG stream (key ult.peach.veg-face) | H |
| Rare pulls: Mr. Saturn, Bob-omb (Beam Sword) | Ultimate | MISSING | the pull draws only the eight faces; items are not simulated in Ultimate | L |
| Daisy Bomber: search sphere, rebound, shield case | Ultimate | IMPLEMENTED | claims ult.peach.bomber-search, -bomber-hitlag, -bomber-shield; sp_daisy_hit | H |
| Toad counter (guard shield) | Ultimate | IMPLEMENTED | `ult_game.c` shield! with ult_toad_counter; claim ult.peach.toad-counter | M |
| Parasol ledge grab and glide | Ultimate | IMPLEMENTED | Peach's up special lua under Daisy's motions; sp_daisy_air | M |
| Wider idle / run hurtbox | Ultimate | IMPLEMENTED | from her own motion data | L |
| Forward throw knockback, tilt launch, smash details | Ultimate | PARTIAL | divergences ult.daisy.throw-kb, -dtilt-launch, -smash-misc | M |
| Daisy Blossom | Ultimate | N/A | Final Smash | L |

Sources: https://www.ssbwiki.com/Daisy_(SSBU)
