# Mii Swordfighter — mechanics brief

> **Tier 4 (DESIGN §3): unverified, summarised from community wikis.** Claims to check against the
> game files and traces at port time, never facts. Frame numbers are approximate.
> Engine ids: `mii_swordfighter` (data/fighters.toml); sm4sh kind `miiswordsman`, ultimate kind `miiswordsman`.

## Smash 4 (target 1.1.7)

### Unique systems
- **Special loadout** of three options per slot, written as a four-digit code (neutral, side, up,
  down). In Smash 4 this is the custom-special mechanism (slots 1/2/3), so it's match setup input.
- **Body size**: height/weight sliders scale range, power, weight and speed (bigger = longer reach and
  heavier but slower). The slider-to-stat mapping isn't documented; take it from the game.
- **Competitive rules:** after EVO 2015, customs were banned and Miis had to be default size. SSBWiki
  calls the tournament set "2111" while also naming Gale Strike as the default neutral. The digit
  order of the neutral options is uncertain: confirm the slot numbering from the game's tables.
  Reportedly not available in Smash 4's random online modes (check).
- The only sword fighter with a reflector option (Reversal Slash). Sword hitboxes are disjointed but
  shorter than Cloud's or Shulk's. Slow grab for the cast.

### Specials
#### Neutral
- **Gale Strike** (default): a slow-moving tornado projectile with a push effect; it cancels other
  projectiles.
- **Shuriken of Light**: a fast shuriken whose damage scales with distance.
- **Blurring Blade**: a multi-hit flurry that does heavy shield damage; not a projectile.

#### Side
- **Airborne Assault** (default): a rolling dash with extreme horizontal reach; **helpless** after.
- **Slash Launcher**: charge to travel farther, then dash through and hit several foes; no projectile.
- **Chakram**: a thrown blade; the input chooses the angle/speed, and it can stick in terrain.

#### Up
- **Stone Scabbard** (default): a rising slash, then a plunge that meteors (self-destruct risk offstage).
- **Skyward Slash Dash**: an aimed dash with multiple hits, aimed by the stick.
- **Hero's Spin**: a spinning slash (Link-like). Grounded it's a strong KO move; in the air it rises.

#### Down
- **Blade Counter** (default): counter; it doesn't reflect projectiles.
- **Reversal Slash**: a slash that **reflects** projectiles and turns opponents around (reverse
  effect); slight air stall.
- **Power Thrust**: a rushing stab/kick with sourspot and sweetspot; moves him (recovery utility).

### Notable normals and throws
- Up air and back air KO at good percents; down throw combos into up air.
- 1.1.0 broadly cut lag and raised damage, including on Shuriken of Light and Chakram.

### Final Smash
Final Edge: rapid slashes that emit shockwaves. They behave like stationary hitboxes that grow
outward, not travelling projectiles.

Sources: https://www.ssbwiki.com/Mii_Swordfighter_(SSB4), https://www.ssbwiki.com/Mii_Fighter

## Ultimate (target 13.0.x)

### Changes from Smash 4
- **Fixed size and attributes**; the sliders and outfits are cosmetic.
- Loadout (Ultimate's numbering; one option replaced):

| Slot | 1 (default) | 2 | 3 |
|---|---|---|---|
| Neutral | Gale Strike (now **set knockback** with high hitstun: a combo starter) | Shuriken of Light (speeds up as it travels; can lock at mid range) | Blurring Blade (now chargeable, flaming, high knockback, reversible) |
| Side | Airborne Assault (chargeable dash; stops at ledges) | **Gale Stab** (new chargeable rushing stab that slows on hit; replaced Slash Launcher) | Chakram (tilt input = boomerang-like, smash input = fast straight shot) |
| Up | Stone Scabbard | Skyward Slash Dash (fastest startup of the three) | Hero's Spin (strong final hit) |
| Down | Blade Counter (vertical launch, combos at low %) | Reversal Slash (reflector, ~1.8× multiplier) | Power Thrust (tipper sweetspot) |

- Patches: 9.0.0 fixed Hero's Spin connectivity; 12.0.0 buffed Airborne Assault, Stone Scabbard,
  Blade Counter and Power Thrust.

### Final Smash
Final Edge: rapid slashes releasing coloured shockwaves; the damage rises with distance.

Sources: https://www.ssbwiki.com/Mii_Swordfighter_(SSBU)

## Verify checklist
- [ ] The loadout code reaches the match; every slot fires the chosen option (both games).
- [ ] (Smash 4) Size sliders change reach, weight and speed; the default size matches the reference.
- [ ] Gale Strike cancels an incoming projectile and pushes; (Ultimate) set knockback at any percent.
- [ ] Shuriken of Light damage rises with travel distance (Smash 4) / speeds up as it travels (Ultimate).
- [ ] Airborne Assault leaves him helpless; (Ultimate) it stops at the ledge.
- [ ] Chakram: the input chooses the variant; (Smash 4) it sticks in terrain.
- [ ] Stone Scabbard meteors on the way down and can carry him past the blast zone offstage.
- [ ] Skyward Slash Dash follows the stick direction.
- [ ] Reversal Slash reflects projectiles and turns the opponent around.
- [ ] Blade Counter triggers on a melee hit; it does not reflect projectiles.
- [ ] (Ultimate) Gale Stab charge, rush, and slow-down on hit.
- [ ] Final Edge shockwaves expand in place rather than travelling.

## Mechanics audit 2026-12
SSBWiki read (Mii Fighter page; the per-game Swordfighter pages were not fetched), Tier 4; statuses checked against our code on 2026-12-02.

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Special slot choice (three options per slot) | Smash 4 | MISSING | one fixed set runs (the first; sm4sh_match.c kApproxSpecials, claim sm4sh.mii.specials-status); no way to pick another | H |
| Special slot choice | Ultimate | MISSING | the customize work ints stay 0 (ult_work.c cust_no; only Joker sets them), so one set runs; the Miis are a reserved, unplayable select slot (engine/frontend/ui/csslattice.c kUltReserve) | H |
| Body height and weight change stats (Smash 4) | Smash 4 | MISSING | only the default body is built (sm4sh_model.c, c00/c01); no size input, no scaling of params | M |
| Body size has no effect (Ultimate) | Ultimate | IMPLEMENTED | nothing to model: one param set per class, which is what the sim reads | L |
| Up special | Smash 4 | MISSING | not enabled for any Mii (kApproxSpecials 0xb: B with the stick up is a jump); with it on the rise never happened (sm4sh.mii.specials-status) | H |
| Specials run from the game code | Ultimate | PARTIAL | the interpreter enters them (status_interpreter.md §21b), but no recording exists (a Mii match never starts in the probe, §28e / §29b) and the frontend does not offer the Miis | H |
| Final Smash | both | N/A | out of scope (docs/PORTING.md §9.1) | L |
| Gale Strike, Shuriken of Light (first set's projectiles) | Smash 4 | PARTIAL | straight "simple weapons" (sm4sh_match.c kSimpleWeapons tornadoshot, lightshuriken): guessed speed and life, no curve or slow-down | M |
| Up special from the floor | Ultimate | PARTIAL | the interpreted status left him floating on the floor line (claim ult.mii.swordfighter-hi-ground-fall, unverified) | M |

Notes: the first seven rows are shared with the other two Mii pages.

Sources: https://www.ssbwiki.com/Mii_Fighter
