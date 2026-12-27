# Mii Gunner — mechanics brief

> **Tier 4 (DESIGN §3): unverified, summarised from community wikis.** Claims to check against the
> game files and traces at port time, never facts. Frame numbers are approximate.
> Engine ids: `mii_gunner` (data/fighters.toml); sm4sh kind `miigunner`, ultimate kind `miigunner`.

## Smash 4 (target 1.1.7)

### Unique systems
- **Special loadout** of three options per slot, written as a four-digit code; default `1111`. In
  Smash 4 this is the custom-special mechanism (slots 1/2/3).
- **Body size**: height/weight sliders scale range, power, weight and speed. The mapping isn't
  documented; take it from the game.
- **Competitive rules:** customs were banned after EVO 2015 and Miis had to be default size, so the
  tournament Gunner is `1111` at default size. Reportedly not available in Smash 4's random online
  modes (check).
- **Charge storing:** Charge Blast stores its charge like Samus's Charge Shot (shield or roll out of
  the charge, fire later). Assumed from its Samus lineage and the wiki's "stores energy"; confirm the
  cancel options and that the charge persists across stock loss.
- Many normals are gun shots: the jab is a 4-hit gun combo, and f-air fires a blast whose recoil
  pushes the Gunner (momentum adjustment). D-air has a meteor hitbox from its first active frame.

### Specials
#### Neutral
1. **Charge Blast** (default): chargeable energy sphere, storable (see above).
2. **Laser Blaze**: rapid laser pellets with no charge (Falco-blaster-like).
3. **Grenade Launch**: an explosive fired in an arc; chargeable for distance and aimable in Smash 4.

#### Side
1. **Flame Pillar** (default): a shot that hits the ground and raises a lingering pillar of fire.
2. **Stealth Burst**: hold to send an invisible charge farther, release to detonate it.
3. **Gunner Missile**: tap = slow homing missile, smash input = fast straight "super" missile.

#### Up
1. **Lunar Launch** (default): a downward blast propels the Gunner upward (a pure recovery move);
   **helpless** after.
2. **Cannon Uppercut**: a rising uppercut fired from the arm cannon; meteor smash potential.
3. **Arm Rocket**: horizontal-leaning rocket flight; no damage.

#### Down
1. **Echo Reflector** (default): a reflector.
2. **Bomb Drop**: drops a bomb that sits on the ground as a trap.
3. **Absorbing Vortex**: an energy-projectile **absorber** that heals.

### Notable normals and throws
- Jab: a 4-hit gun combo (unique in the series).
- Forward smash and up air reach farther than Shulk's moves.
- 1.0.6–1.1.0 cut lag on several specials and changed projectile shield damage.

### Final Smash
Full Blast: a large multi-hit laser beam with small orbiting lasers; the angle is adjustable.

Sources: https://www.ssbwiki.com/Mii_Gunner_(SSB4), https://www.ssbwiki.com/Mii_Fighter

## Ultimate (target 13.0.x)

### Changes from Smash 4
- **Fixed size and attributes**; the sliders and outfits are cosmetic.
- Loadout (one option replaced, others changed):

| Slot | 1 (default) | 2 | 3 |
|---|---|---|---|
| Neutral | Charge Blast (charges better in the air) | Laser Blaze (flinching pellets) | Grenade Launch (**no longer chargeable or aimable**; fixed arc) |
| Side | Flame Pillar (multi-hit; sets up combos) | Stealth Burst (distance-controlled detonation) | Gunner Missile (homing / super) |
| Up | Lunar Launch (the blast hits opponents in the opposite direction) | **Cannon Jump Kick** (new; strong out-of-shield kick, replaced Cannon Uppercut) | Arm Rocket (flight angle now adjustable) |
| Down | Echo Reflector (~1.5× reflect) | Bomb Drop (bouncing bombs, manual detonation) | Absorbing Vortex (heals; hitbox on startup) |

- F-air range much shorter; u-air completes within a short hop.
- Patches: 3.0.0 lowered projectile shield damage; 11.0.0 removed a f-smash blind spot; 12.0.0 widened
  Laser Blaze's angle window and extended Cannon Jump Kick's intangibility.

### Final Smash
Full Blast: main laser plus two small orbiting cannons; aimable during the move.

Sources: https://www.ssbwiki.com/Mii_Gunner_(SSBU)

## Verify checklist
- [ ] The loadout code reaches the match; every slot fires the chosen option (both games).
- [ ] (Smash 4) Size sliders change reach, weight and speed; the default size matches the reference.
- [ ] Charge Blast: shield or roll cancels the charge and keeps it; the next B fires the stored charge.
- [ ] Charge Blast and Laser Blaze are reflected by a reflector and absorbed by an absorber (energy).
- [ ] Echo Reflector reflects; Absorbing Vortex absorbs energy shots and heals.
- [ ] Gunner Missile: tilt input = homing, smash input = straight super missile.
- [ ] Flame Pillar's fire lingers where the shot lands.
- [ ] Stealth Burst travels farther the longer B is held and detonates on release.
- [ ] Lunar Launch leaves him helpless; the blast below him hits anyone underneath.
- [ ] (Smash 4) Grenade Launch charges and aims; (Ultimate) fixed arc.
- [ ] Jab is the 4-hit gun combo; f-air recoil changes his momentum.
- [ ] D-air meteors on its first active frame.
- [ ] (Ultimate) Arm Rocket's angle can be steered mid-flight.

## Mechanics audit 2026-12
SSBWiki read (Mii Fighter page; the per-game Gunner pages were not fetched), Tier 4; statuses checked against our code on 2026-12-02.

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Special slot choice (three options per slot) | Smash 4 | MISSING | one fixed set runs (the first; sm4sh_match.c kApproxSpecials, claim sm4sh.mii.specials-status); no way to pick another | H |
| Special slot choice | Ultimate | MISSING | the customize work ints stay 0 (ult_work.c cust_no; only Joker sets them), so one set runs; the Miis are a reserved, unplayable select slot (engine/frontend/ui/csslattice.c kUltReserve) | H |
| Body height and weight change stats (Smash 4) | Smash 4 | MISSING | only the default body is built (sm4sh_model.c, c00/c01); no size input, no scaling of params | M |
| Body size has no effect (Ultimate) | Ultimate | IMPLEMENTED | nothing to model: one param set per class, which is what the sim reads | L |
| Up special | Smash 4 | MISSING | not enabled for any Mii (kApproxSpecials 0xb: B with the stick up is a jump); with it on the rise never happened (sm4sh.mii.specials-status) | H |
| Specials run from the game code | Ultimate | PARTIAL | the interpreter enters them (status_interpreter.md §21b), but no recording exists (a Mii match never starts in the probe, §28e / §29b) and the frontend does not offer the Miis | H |
| Final Smash | both | N/A | out of scope (docs/PORTING.md §9.1) | L |
| Charge Blast, Flame Pillar, Absorbing Vortex (first set) | Smash 4 | PARTIAL | motions only: none of them hits, the shots and flames are articles not made (data/fighters.toml, sm4sh.mii.specials-status) | H |
| Charge Blast keeps a stored charge | Smash 4 | MISSING | the shot is not made at all, so there is nothing to store | M |
| Charge Blast keeps a stored charge | Ultimate | PARTIAL | would live in the interpreted lua's instance work, which persists; untraced (no Mii recording) | M |

Notes: the first seven rows are shared with the other two Mii pages.

Sources: https://www.ssbwiki.com/Mii_Fighter
