# Dark Pit — mechanics brief

> **Tier 4 (DESIGN §3): unverified, summarised from community wikis.** Claims to check against the
> game files and traces at port time, never facts. Frame numbers are approximate.
> Engine ids: `dark_pit` (data/fighters.toml); sm4sh kind `pitb`, ultimate kind `pitb`.

A clone of Pit (`pit`, kind `pit`). In Smash 4 he's a full clone. Ultimate counts him as an
*echo fighter* (#28ε). Movement, jumps and most normals are Pit's, and the differences are in the
neutral and side specials, a few hitbox values, and the Final Smash. Port Pit first and treat Dark
Pit as a parameter diff, checking his own files for the values.

## Smash 4 (target 1.1.7)

### Shared with Pit (summary)
- **Multiple jumps:** three midair jumps (four in total). No glide in Smash 4.
- **Jab:** a multi-hit (rapid) jab with a finisher. All aerials autocancel from a short hop.
- **Up B, Power of Flight:** a straight-line launch whose angle is set by the stick, lasting ~145 f
  (~2.42 s). No attacks during it. ~9–19 f intangibility (ground/air). Helpless afterwards, but it
  can be used again after being hit. No windbox.
- **Down B, Guardian Orbitars:** shields on both sides that reflect projectiles (~1.5× damage,
  ~1.7× speed). They have their own HP, which regenerates over time; breaking them disables the
  move for ~10 s. They can only be held ~80 f and have high end lag on release.

### Differences from Pit

#### Neutral — Silver Bow (Pit: Palutena Bow)
A charged arrow like Pit's, but stiffer:
- Barely steerable: the arrow flies almost straight. Pit's can be bent up and down a lot.
- Faster when uncharged, more damage (~4.3–10.9% vs Pit's ~3.3–8.6%), more knockback growth
  (88 vs 80).
- One arrow at a time, fired forward or up (like Pit's). Reflectable and absorbable.

#### Side — Electroshock Arm (Pit: Upperdash Arm)
The same forward dash with an arm strike:
- Launches at ~43°, sideways (Pit's goes ~80°, up). KOs near the edge at ~80% (Pit's ~150%).
- ~12% on the ground, ~9.5% in the air. **Electric** effect (more hitlag), so it is safer on shield.
- Shares Upperdash's super armor during the dash and its projectile deflection. Huge end lag in
  the air. Check whether the air use leaves him helpless.

#### Normals
- The jab finisher's hitbox is smaller (6 → 5 units). Forward tilt has much lower base knockback
  (40 → 15).
- Otherwise identical frame data and mobility to Pit.

### Final Smash
**Dark Pit Staff:** a long horizontal sniper beam that pierces several fighters, like Zelda's
Light Arrow. Pit's is Three Sacred Treasures.

Sources: https://www.ssbwiki.com/Dark_Pit_(SSB4), https://www.ssbwiki.com/Pit_(SSB4)

## Ultimate (target 13.0.x)

### Changes from Smash 4
- Echo fighter of Pit. The differences are still just Silver Bow (straight, small up/down
  adjustment, faster and stronger), Electroshock Arm (~40° launch, electric, reflects
  projectiles), small hitbox values, and the Final Smash.
- The Pit changes carry over to him, Guardian Orbitars among them (check each against Pit's
  Ultimate data).

### Final Smash
**Dark Pit Staff:** a horizontal beam that hits up to ~7 fighters, with more range but less power
than Pit's Lightning Chariot.

Sources: https://www.ssbwiki.com/Dark_Pit_(SSBU)

## Verify checklist
- [ ] Silver Bow: up/down on the stick barely bends the arrow (compare Pit, whose arrow bends a lot).
- [ ] Silver Bow uncharged travels faster than Pit's uncharged arrow and does more damage.
- [ ] Electroshock Arm launches at ~40° (sideways), Upperdash Arm at ~80° (up). Both have super armor during the dash.
- [ ] Electroshock Arm has the electric hit effect and longer hitlag. It's safer on shield than Upperdash.
- [ ] Electroshock Arm meets a projectile: deflected, not taken.
- [ ] Three midair jumps, no glide.
- [ ] Power of Flight follows the held angle for ~2.4 s and leaves him helpless. A hit refunds it.
- [ ] Guardian Orbitars reflect on both sides, break after enough damage, and are unusable for ~10 s after breaking.
- [ ] Forward tilt launches noticeably less far at low percent than Pit's.
- [ ] Dark Pit Staff: a long piercing beam that hits several fighters in a line.

## Mechanics audit 2026-12
SSBWiki read (Dark Pit (SSBU), with its notes on Smash 4), Tier 4; statuses checked against our code on 2026-12-02.

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Silver Bow (stronger, faster, steers less) | Smash 4 | PARTIAL | a straight "simple weapon" arrow (sm4sh_match.c kSimpleWeapons pitb bowarrow): no charge, no steering | H |
| Silver Bow | Ultimate | IMPLEMENTED | Pit's arrow code with his params (claims ult.pitb.arrow, -arrow-flight); sp_pitb_aim, _steer. The held arrow's pose is not imported | H |
| Electroshock Arm (electric, sideways launch) | Smash 4 | PARTIAL | approximate MSC (kApproxSpecials 0xf); not traced | M |
| Electroshock Arm | Ultimate | IMPLEMENTED | sp_pitb_hit, sp_pitb_armair equal | M |
| Arm reflects projectiles | Smash 4 | MISSING | the Smash 4 reflectors are Mario's and Dr. Mario's Cape and Fox's only (sm4sh_msc_sys_s4n.c, sm4sh_match.c kMscFighters) | L |
| Arm reflects projectiles | Ultimate | IMPLEMENTED | claim ult.pit.reflector-data; sp_pitb_reflect | L |
| Guardian Orbitars reflect (faster, stronger) | Smash 4 | MISSING | no reflector, as above | M |
| Guardian Orbitars reflect | Ultimate | IMPLEMENTED | reflector multipliers from the params (ult_hit.c), nodes ult.pitb.orbitar-nodes; sp_pitb_reflect, sp_pitb_orbit | M |
| Orbitars' durability (break after enough damage) and shrink while held | Ultimate | PARTIAL | the nodes draw in as the game's (ult.pitb.orbitar-nodes); the break was never recorded; sp_pitb_orbitfox differs in the set weight (as Pit's) | L |
| Orbitars' durability | Smash 4 | MISSING | no guard state | L |
| Power of Flight | Smash 4 | PARTIAL | approximate MSC | M |
| Power of Flight | Ultimate | IMPLEMENTED | sp_pitb_fly | M |
| attack_mul 0.85 applied after staleness | Ultimate | IMPLEMENTED | claim ult.pitb.attack-mul-order | L |
| Final Smash | both | N/A | out of scope (docs/PORTING.md §9.1) | L |

Notes: leads from the page, not facts: Ultimate's Orbitars reflect at 1.5x power and 1.7x speed and hold 15 HP (18 in Smash 4).

Sources: https://www.ssbwiki.com/Dark_Pit_(SSBU)
