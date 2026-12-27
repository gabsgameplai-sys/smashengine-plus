# Dark Samus (Ultimate) — mechanics brief

> **Tier 4** (DESIGN §3): community sources, unverified against the game. Not a claims.toml entry. Frame numbers are approximate; exact values come from the game files at port time. Engine kind: `samusd` (data/fighters.toml). Written 2026-10-04.

## At a glance

Echo of **Samus**. Same moves and damage; the differences are the **electric** element instead of fire
and a set of animation/hurtbox differences (she hovers, never morph-balls in rolls), plus a few movement
frame counts. Porting Dark Samus = Samus's specials with Dark Samus's motion data and element.

## Base fighter recap (Samus, shared)
- Neutral B **Charge Shot**: hold to charge (storable: shield/roll cancels and keeps the charge), release
  to fire; full charge is a big projectile.
- Side B **Missile**: tap = homing missile, smash input = straight **Super Missile**.
- Up B **Screw Attack**: multi-hit spinning jump, helpless after.
- Down B **Bomb**: morph-ball bomb, bomb-jump stalls/recovers.
- Grab: grapple beam tether (also a ledge tether in the air).

## Differences from Samus

| | Samus | Dark Samus |
|---|---|---|
| Element | fire on several hitboxes (Charge Shot, missiles, bombs, smashes…) | **electric** in the same places (affects electric-weak/strong interactions, e.g. bombs, some items) |
| Charge Shot firing pose | two-handed, higher | one-handed, **slightly lower** shot: hits crouchers more, easier to jump over |
| Homing Missile | hunched | less hunched (bigger hurtbox) |
| Aerial Super Missile | 61 frames | **82 frames** total |
| Screw Attack landing | normal | curled hovering twirl (smaller hurtbox); no aerial shockwave effect |
| Rolls | Morph Ball | no Morph Ball (bigger hurtbox during rolls) |
| Back/double jump | somersault | no somersault (easier to hit) |
| Idle | grounded stance | hovering, upright |
| Roll FAF | 35 forward / 40 back | **32 / 37** |
| Initial dash turnaround | 3 frames | **2** |
| Dash-turn transition | 12 frames | **15** |
| Forward smash | — | unangled slightly shorter; angled slightly longer |
| Final Smash | Zero Laser (thruster hitboxes behind) | **Phazon Laser**: no back hitboxes |

Sources: https://www.ssbwiki.com/Dark_Samus_(SSBU) , https://www.ssbwiki.com/Samus_(SSBU)

## Verify checklist
1. Every move that burns as Samus shocks as Dark Samus (hit effect and element).
2. Charge Shot hits a crouching Mario that Samus's misses (and is jumped over more easily).
3. Aerial Super Missile: 82-frame animation vs Samus's 61.
4. Rolls end on frame 32/37.
5. Dash turnaround timing differs (2 / 15 frames).
6. Screw Attack landing twirl and no aerial shockwave.
7. Charge Shot storage and shield-cancel behave exactly like Samus's.
8. Phazon Laser has nothing behind her.

## Sources
- https://www.ssbwiki.com/Dark_Samus_(SSBU)
- https://www.ssbwiki.com/Samus_(SSBU)

## Mechanics audit 2026-12
(SSBWiki Dark Samus (SSBU) page fetched 2026-12-02; Tier 4; statuses checked against our code on 2026-12-02. Ultimate only.)

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Electric attributes on her Phazon moves: 1.5x hitlag | Ultimate | IMPLEMENTED | `ult_damage.c` attr_stop_mul (`hitstop_elec_mul`); `ult_hit.c` element table | M |
| Electric hits can't set off bombs; Pikmin element interactions | Ultimate | N/A | our sim has no fire-sets-off-bombs rule and no Pikmin elements | L |
| Rolls without the Morph Ball, shorter end lag, larger hurtbox | Ultimate | IMPLEMENTED | common ESCAPE statuses on the interpreter with her own motion data; no Dark Samus dodge trace | M |
| Taller, higher shield; arm briefly intangible at shield on/off | Ultimate | PARTIAL | the shield size comes from her params; the arm intangibility at GUARD_ON / OFF is not traced | L |
| Charge Shot: one-handed, lower muzzle | Ultimate | IMPLEMENTED | sp_samusd_charge, _chargehit, _store | H |
| Missiles (homing / super), bombs, bomb jump | Ultimate | IMPLEMENTED | claims ult.samusd.bomb, -bomb-jump, -bomb-fall; sp_samusd_homing, _bomb, _bombhit | H |
| Screw Attack: no air shockwave, hovering landing | Ultimate | IMPLEMENTED | claim ult.samusd.screw-first-step; sp_samusd_uphit | M |
| Grab (Z-air tether) | Ultimate | IMPLEMENTED | `ult_ft_grapple.c` air lasso; sp_samusd_m_grab_* | M |
| Phazon Laser | Ultimate | N/A | Final Smash | L |

Sources: https://www.ssbwiki.com/Dark_Samus_(SSBU)
