# Chrom (Ultimate) — mechanics brief

> **Tier 4** (DESIGN §3): community sources, unverified against the game. Not a claims.toml entry. Frame numbers are approximate; exact values come from the game files at port time. Engine kind: `chrom` (data/fighters.toml). Written 2026-10-04.

## At a glance

Echo of **Roy** (Melee veteran). Same frame data and attributes as Roy, with three real differences:
no tipper/hilt sweetspots (even damage along the blade), a different up special (**Soaring Slash**), and
Lucina-style **Double-Edge Dance**. No flame effects anywhere (blue/white slash trails instead).

## Base fighter recap (Roy, shared)
- Roy's sword is an **inverse tipper**: strongest near the hilt, weakest at the tip. Chrom drops this.
- Neutral B **Flare Blade**: chargeable sword slash; holding to full charge makes it explode with
  recoil damage to the user (Roy's; Chrom's version looks like a wind vortex — whether Chrom keeps the
  self-damage isn't stated on the wiki: verify).
- Side B **Double-Edge Dance**: up to four hits, each continued with another B press; the stick direction
  (up / neutral / down) on hits 2–4 chooses the branch.
- Down B **Counter**: parries a hit and counterattacks scaled by the incoming damage.

## Differences from Roy

| | Roy | Chrom |
|---|---|---|
| Blade damage | hilt strong, tip weak | uniform along the blade |
| Effects | fire (some hitboxes are fire element) | slash/stab element, no flames |
| Double-Edge Dance | Roy's branches, fire on the final hit | **Lucina/Marth's** version, no fire hitboxes, even damage |
| Up B | **Blazer**: rising flaming slash with good horizontal drift | **Soaring Slash**: rises almost straight up (more height than Blazer), then plunges with a slash |
| Up B ledge | snaps on the way up | **doesn't snap to a ledge until he's descending**; the plunge is a strong **meteor smash** (knockback cut in 2.0.0) — offstage it can drag both fighters down (sacrificial) |
| Counter | fixed multiplier | weaker against weak hits, stronger against strong hits (different base/growth) |
| Final Smash | Critical Hit | **Awakening Aether**: more knockback, better range |
| Jab / ftilt / utilt | reverse grip | normal grip (cosmetic) |
| Attributes | — | identical |

Sources: https://www.ssbwiki.com/Chrom_(SSBU) , https://www.ssbwiki.com/Soaring_Slash , https://www.ssbwiki.com/Roy_(SSBU)

## Verify checklist
1. Hit a target with Chrom's forward tilt at the tip and at the hilt: same damage (Roy: different).
2. Soaring Slash from just below the ledge: goes nearly straight up, grabs the ledge only on the way down.
3. Soaring Slash offstage onto a fighter: meteor, Chrom falls with them.
4. Soaring Slash horizontal drift is tiny compared with Blazer.
5. Double-Edge Dance follows Lucina's up/neutral/down branching and damage.
6. Counter a 3% jab and a 20% smash with Chrom and Roy: Chrom's counter is weaker on the jab, stronger on the smash.
7. Full-charge Flare Blade: check whether Chrom takes recoil like Roy.
8. No hitbox carries a fire effect.

## Sources
- https://www.ssbwiki.com/Chrom_(SSBU)
- https://www.ssbwiki.com/Roy_(SSBU)
- https://www.ssbwiki.com/Soaring_Slash

## Mechanics audit 2026-12
(SSBWiki Chrom (SSBU) page fetched 2026-12-02; Tier 4; statuses checked against our code on 2026-12-02. Ultimate only.)

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Even damage along the blade (no tipper / sourspot), down air's meteor sweetspot the exception | Ultimate | IMPLEMENTED | his own game scripts (hitboxes as written); sp_chrom_nrm_tilts / _smash / _air2 | H |
| Soaring Slash: tall, nearly vertical, ledge snap only on the descent, multi-hit | Ultimate | IMPLEMENTED | lua on the interpreter; sp_chrom_uphit, _ledge, _back. The final hit names a different box than the game's, with equal knockback (specials_audit_swordsmen.md) | H |
| Soaring Slash super armour (longer than Roy's) | Ultimate | IMPLEMENTED | PB-ARMOR-U: the scripts' ALWAYS armour (claims ult.armor.*); not recorded | M |
| Flare Blade: wind charge, full-charge recoil | Ultimate | PARTIAL | sp_chrom_neutral_charge, sp_chrom_w39b_flare_max (victim flight windowed); the jostle-box blend is open (claim ult.chrom.flare-blade-jostle) | M |
| Double-Edge Dance: equal blade damage, no flame finisher | Ultimate | IMPLEMENTED | sp_chrom_dance_up / _dance_dn; the hurtbox index of the down variant is windowed | M |
| Counter: 1.35x, its own knockback (45 / 100) | Ultimate | IMPLEMENTED | sp_chrom_counter, _counter_early, _ctr_jab whole | M |
| Awakening Aether | Ultimate | N/A | Final Smash | L |

Sources: https://www.ssbwiki.com/Chrom_(SSBU)
