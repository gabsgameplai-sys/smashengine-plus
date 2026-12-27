# Rosalina & Luma — mechanics brief

> **Tier 4 (DESIGN §3): unverified, summarised from community wikis.** Claims to check against the
> game files and traces at port time, never facts. Frame numbers are approximate.
> Engine ids: `rosalina` (data/fighters.toml); sm4sh kind `rosetta`, ultimate kind `rosetta`.
> Luma is already a companion body in the engine (sm4sh_tico.c, ult_tico.c).

## Smash 4 (target 1.1.7)

### Unique systems
- **Luma, a second body driven by Rosalina's inputs** (not an AI partner like Nana). It has its
  own hurtbox, damage and knockback, but its actions are commands from Rosalina's inputs.
- **Luma HP ~50.** Luma is KO'd when its HP runs out *or* it's launched past a blast line / falls.
  It cannot recover: a launched Luma does nothing until it lands, so off-stage Luma is gone.
- **Respawn ~13 s** after Luma is lost (in Smash 4 a respawned Luma may come in a different colour;
  cosmetic). No way to resummon early.
- **Mirroring.** Luma does the same normal attack as Rosalina (jab, tilts, smashes, aerials,
  dash attack), from its own position (by default slightly in front of her), so most normals hit
  twice in two places. Grabs and throws are Rosalina only. Side B is performed by Luma.
- **Separation.** Luma Shot leaves Luma where the shot ended; it stays there and keeps mirroring
  Rosalina's attacks *in place* (a remote hitbox). Pressing neutral B again calls it back. A Luma
  knocked loose (not by Luma Shot) is also called back by down B.
- Luma ignores status effects (sleep, stun) and **can't be grabbed**.
- When Rosalina is KO'd, Luma goes with her. Rosalina alone is light and floaty with weak normals.

### Specials
#### Neutral — Luma Shot
- Chargeable: fires Luma forward; longer distance and more damage with charge. Full charge gives
  Luma intangibility during the shot and KOs near the edge (~100%+).
- Luma stays at the end point. Press neutral B again to recall it. Without Luma the move does
  nothing useful (no projectile).
- Charge storing via shield — TBD from files.
#### Side — Star Bits
- Luma fires three star bits forward in a spread/line (pierces). Requires Luma. In Smash 4 they're
  hitboxes on an article that **can't be reflected or absorbed**.
#### Up — Launch Star
- Rosalina (and Luma, if attached) launches along the stick direction a fixed distance; no real
  hitbox, ends helpless. Weak against meteors/edgeguards.
#### Down — Gravitational Pull
- Short field around Rosalina (Smash 4 ~f2 startup) that pulls in items and projectiles; pulled
  projectiles orbit her and **change ownership to her** (like a reflector, but they're drawn in
  rather than sent back) and can hurt foes. Recalls a loose Luma unless it was sent by Luma Shot.

### Notable normals and throws
- Most normals are slow-moving but large and disjointed; their value comes from Luma's duplicate.
- Up smash, down smash, aerials: each makes Luma attack where it is.

### Final Smash
Power Star: a growing star appears above her, pulling opponents in with multi-hit damage and
firing small stars, ending in an explosion.

Sources: https://www.ssbwiki.com/Rosalina_%26_Luma_(SSB4), https://www.ssbwiki.com/Luma,
https://www.ssbwiki.com/Gravitational_Pull

## Ultimate (target 13.0.x)

### Changes from Smash 4
- **Luma HP ~40** (was ~50) and Luma takes much more knockback.
- **Respawn by player count:** ~10 s (1v1), ~7 s (3 players), ~5 s (4+).
- Luma deals ×1.5 damage while separated from Rosalina by Luma Shot (wiki wording: "when launched
  away"; check whether this applies during the shot only or while detached).
- A KO'd Luma that bounces off a ceiling and lands can still attack once before vanishing.
- Luma Shot: less ending lag, shorter travel.
- **Star Bits are now ordinary projectiles** (reflectable).
- Launch Star: easier ledge grab.
- Gravitational Pull: slower (~f5), smaller, less lag; it **auto-equips** pulled items
  (including character items); pulls in all of Olimar's Pikmin (Smash 4: only purple).
- Neutral air reworked (faster, less lag); up air late hit with much more knockback.

### Final Smash
Grand Star: a Grand Star appears, pulling foes in and finishing with an explosion (similar to
Power Star).

Sources: https://www.ssbwiki.com/Rosalina_%26_Luma_(SSBU), https://www.ssbwiki.com/Luma,
https://www.ssbwiki.com/Gravitational_Pull

## Verify checklist
- [ ] Jab, tilts, smashes, aerials: Luma attacks at its own position in sync with Rosalina.
- [ ] Grab and throws: Luma does not grab; Luma can't be grabbed (confirmed in play for Ultimate, 2026-12-02).
- [ ] Luma HP: ~50 (Smash 4) / ~40 (Ultimate) damage removes Luma; respawn after ~13 s (Smash 4) / ~10 s 1v1 (Ultimate).
- [ ] A Luma knocked off stage stays inert until it lands; falling off is a Luma KO.
- [ ] Luma Shot: charge changes distance; Luma stays where it ends and keeps copying attacks remotely; neutral B again recalls it.
- [ ] Full-charge Luma Shot: Luma intangible during the shot.
- [ ] Side B fails/no Star Bits without Luma; (Smash 4) Fox's reflector doesn't reflect them; (Ultimate) it does.
- [ ] Launch Star follows the stick; helpless afterwards.
- [ ] Gravitational Pull pulls a Fox laser in and it becomes Rosalina's (hits Fox).
- [ ] (Ultimate) Gravitational Pull leaves a pulled item in her hand.
- [ ] Down B recalls a Luma knocked loose, not one sent by Luma Shot.
- [ ] Sleep/stun on Luma does nothing; Rosalina's KO takes Luma too.
- [ ] (Ultimate) Luma respawn timer shortens with more players.

## Mechanics audit 2026-12
SSBWiki pages fetched 2026-12-02 (summaries only, Tier 4); statuses checked against our code on 2026-12-02.

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Luma HP (KO at its HP or the blast zone) | Ultimate | IMPLEMENTED | `ult_tico.c` (param_tico hp) | H |
| Luma HP | Smash 4 | PARTIAL | `sm4sh_tico.c` uses Ultimate's 40 (kHp); the wiki gives 50 for Smash 4 (claim sm4sh.tico.params) | H |
| Luma ignores the 1v1 damage multiplier | Ultimate | MISSING | `ult_damage.c` applies the global damage_taken_mul to every body; no companion exception found | M |
| Luma respawn wait | Ultimate | PARTIAL | `ult_tico.c` tico_out indexes rebirth_wait_frame .. _7 by Luma's KO count; the wiki ties the wait to the number of players (about 10 / 7 / 5 s for 2 / 3 / 4+), which matches the 600 / 420 / 300 values better | H |
| Luma respawn wait | Smash 4 | PARTIAL | kRevive uses Ultimate's values (600 first); the wiki gives about 750 frames since 1.0.4 | H |
| Luma out with Rosalina's KO, back on her platform | both | IMPLEMENTED | `ult_tico.c`, `sm4sh_tico.c` (CO_OUT_LEADER) | M |
| Luma Shot: charge, flight, recall | Ultimate | IMPLEMENTED | sp_rosetta_ground / _luma_hit / _luma_air verified; the full charge partial (divergence ult.tico.charged-speedup) | H |
| Luma Shot charge held without limit | Smash 4 | PARTIAL | our charge stops at 60 frames (kFullCharge, ours); the wiki gives 80 frames to full and an indefinite hold | M |
| Independent Luma: stays where it stopped, own AI / mirrored inputs, auto-faces foes, floats back | both | MISSING | no free state, warp or AI (divergences ult.tico.approx, sm4sh.tico.approx) | H |
| Luma cannot be grabbed | Smash 4 | PARTIAL | ours lets Luma be grabbed and thrown (divergence sm4sh.tico.capture, which records the game as allowing it); the wiki says it cannot be grabbed: conflict, no trace | M |
| Luma takes reduced knockback; 1.5x damage while launched by Luma Shot | Ultimate | MISSING | no damage scaling or hit-stop multiplier for Luma (divergence ult.tico.approx) | L |
| Star Bits (three stars from Luma; projectiles in Ultimate, not in Smash 4) | Ultimate | IMPLEMENTED | claim ult.rosetta.starbits; random offsets replayed only by the oracle (divergence ult.rosetta.starbits-random) | M |
| Star Bits | Smash 4 | PARTIAL | approximate side special; Luma plays special_s with its own script | M |
| Launch Star: angle, helpless after | Ultimate | IMPLEMENTED | claims ult.rosetta.launch-kinetic, launch-fall | H |
| Launch Star | Smash 4 | PARTIAL | approximate up special | H |
| Gravitational Pull: pull projectiles / items, take ownership, auto-equip items | Ultimate | MISSING | only the pointer model is made (claim ult.rosetta.pointer); the pull's effect is not simulated (ult_tico.c header) | M |
| Gravitational Pull | Smash 4 | MISSING | down special not in kApproxSpecials (rosetta 0x7) | M |

Sources: https://www.ssbwiki.com/Rosalina_%26_Luma_(SSB4), https://www.ssbwiki.com/Rosalina_%26_Luma_(SSBU)
