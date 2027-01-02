# Piranha Plant (Ultimate) — mechanics brief

> **Tier 4** (DESIGN §3): community sources, unverified against the game. Not a claims.toml entry. Frame numbers are approximate; exact values come from the game files at port time. Engine kind: `packun` (data/fighters.toml). Written 2026-10-04.

## At a glance

Mid-weight zoner/trapper (Ultimate's first DLC, early-purchase bonus). No meter. What's unusual for
porting: **Ptooie**, a projectile that stays *attached* to the fighter as a juggled ball before being
blown off; **Poison Breath**, an auto-charging special that leaves a hitstun-less, multi-hit cloud
article; **Long-Stem Strike**, a charged attack that stretches the head far from the body while the
hurtbox stretches with it and knockback still originates from the pot; and several normals with head
intangibility.

## Unique systems

- **Pot/pipe hurtbox vs head:** many moves make the head intangible during their active frames (up tilt,
  up smash, up air since 8.0.0, Long-Stem Strike's bite). Long-Stem Strike instead *extends* the
  hurtbox along the stem, and any knockback Piranha Plant takes starts from the pot, so a hit on the far
  head can counter/meteor it from a distance.
- Alt costume (Pipe) changes only the visual (pot → pipe).

Sources: https://www.ssbwiki.com/Piranha_Plant_(SSBU) , https://www.ssbwiki.com/Long-Stem_Strike

## Specials

### Neutral B — Ptooie
- Spits a spiked iron ball upward and keeps it **floating on its breath** above its head; the ball is a
  hitbox while held (~14%) with **transcendent priority** (doesn't clank).
- Pressing again blows it away; a direction input picks forward or **backward**. The ball's height at the
  release decides distance: high = short arc, low = far.
  Thrown damage ~18% early, ~13% late.
- In the air, holding the ball **slows the fall** (stall).
- Ending lag is moderate, much shorter if the ball touches something in flight.
- The ball is a projectile once blown off (reflectable/absorbable as such — verify against param).
- Port note: the "held" phase is a fighter-attached article with its own bobbing; check the ACMD for
  any auto-release time.
### Side B — Poison Breath
- **Auto-charging** special: Piranha Plant charges in place until it's fully charged, hit, or the player
  charge-cancels (shield/dodge, as with other storeable charges — the wiki says "charge-cancels", not
  whether the charge is kept). Full charge is signalled by purple clouds from the pot.
- Release breathes a poison cloud that **slowly drifts forward** and lingers, dealing rapid small hits
  **with no hitstun or knockback** (~1.2% centre / 0.6% edge uncharged per tick, up to ~2.7 / 1.6% full).
  Total: ~30% uncharged, ~50%+ full if they stay inside.
- Bigger and stronger with charge. Heavy shield pressure. Can be shielded, countered and reflected.
- Startup ~21 frames, FAF ~46 (after 4.0.0).
- Wind: affected strongly by stage wind (a curiosity).
### Up B — Piranhacopter
- Spins its leaves as a propeller and flies: controllable horizontal drift, long duration, very good
  distance (recovers from near the bottom blast zone). Multi-hit (~1.2% × 8, ~4% final) only around the
  leaves/below; **no hitbox above**, so its head is exposed.
- Ends helpless (verify) and grabs ledges during flight.
### Down B — Long-Stem Strike
- Plant hides in its pot and charges; the longer the charge, the farther the stem stretches when released.
  Direction (left/right) can be set once early; the pot can't turn after that.
- Pressing attack during the charge releases a short **un-extended** bite.
- The pot has **15% damage-based heavy armor** from frame ~9 (26 for the armor start after 13.0.1 per the
  main page — the two pages disagree; check) until shortly after release, then 12%.
- Damage ~8.4% (uncharged close) … ~26% (full charge, far tip): stronger at the far end.
- Head intangible during the bite; stem hurtbox extended (see Unique systems).

Sources: https://www.ssbwiki.com/Piranha_Plant_(SSBU) , https://www.ssbwiki.com/Poison_Breath ,
https://www.ssbwiki.com/Long-Stem_Strike , https://www.ssbwiki.com/Ptooie

## Notable normals and throws
- Up tilt (frame ~6 after 8.0.0) and up smash (two hits, ~3 + 12%): head intangible on active frames.
- Down smash: frame ~10, front 12% / back 14%, semi-spike angle; hitbox smaller than it looks.
- Down tilt: tipper (7% tip), combo starter.
- Up air: fastest aerial, the only one that auto-cancels from a short hop; head+stem intangible (8.0.0).
- Forward air: pot sweetspot 11%. Down air: frame ~9 meteor (clean frames ~9–11), but the sourspot wins
  overlaps.
- Neutral air: multi-hit on the autolink angle.
- Grab: short but among the fastest. Down throw is multi-hit (2.5 × 2 + 3%).

## Final Smash
**Petey Piranha**: Petey appears, swings two cages that trap fighters, stomps and jumps (can carry trapped
fighters off stage), then breathes fire into the cages and slams them (~20% finisher). Not a guaranteed KO.

## Version notes
- 4.0.0: Poison Breath faster.
- 8.0.0: up tilt 8 → 6, down smash 12 → 10, forward air 10 → 7, up air +2% with intangibility.
- 13.0.1: down tilt lag down, Long-Stem Strike armor startup 28 → 26 (by the main page's numbers).

## Verify checklist
1. Ptooie: the ball floats above the head and hurts while held; forward and backward blows.
2. Release timing: a high ball lands close, a low ball goes far.
3. Holding Ptooie in the air slows the fall; ending lag shortens when the ball hits something.
4. Poison Breath charges by itself to full and can be charge-cancelled; full charge shows purple clouds.
5. The cloud drifts forward and lingers; victims take damage with no hitstun (they can act inside it).
6. A shield inside the cloud takes heavy shield damage; a reflector sends the cloud back.
7. Piranhacopter: long controllable flight; hitting it from above isn't blocked by a hitbox.
8. Long-Stem Strike: longer charge → longer reach and more damage at the tip; attack during charge = short bite.
9. Long-Stem Strike: a 10% hit on the pot during charge doesn't flinch it; a 20% hit does.
10. Hitting the extended head knocks Piranha Plant back from the pot's position.
11. Up tilt/up smash/up air: an aerial attacker's hitbox passes through the head on active frames.
12. Down air meteors only on its clean frames.

## Sources
- https://www.ssbwiki.com/Piranha_Plant_(SSBU)
- https://www.ssbwiki.com/Poison_Breath
- https://www.ssbwiki.com/Long-Stem_Strike
- https://ultimateframedata.com/piranha_plant

## Mechanics audit 2026-12
(SSBWiki Piranha Plant (SSBU) page fetched 2026-12-02; Tier 4; statuses checked against our code on 2026-12-02. Ultimate only, Piranha Plant is not in Smash 4.)

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Ptooie: the spike ball rises and hovers while the button is held, falls back into the mouth, is blown by the stick, swallowed on release | Ultimate | IMPLEMENTED | `ult_ft_packun_art.inc` (packun_spikeball START / LOOP / WAIT / SHOOT / HOP), natives n_packun_ball_alive / _pos in `ult_lua_nat.c`; claims ult.packun.ball-model, -start-ride, -wait-limit, -shoot; sp_packun_art, _hold, _blow, _shoot, _shootfwd | H |
| Ptooie: the plant's rise while the ball is blown, and the slower launch after a short hold | Ultimate | PARTIAL | `get_special_n_spikeball_speed_mul` answers 1 (divergence ult.packun.spikeball-rise); the short-hold launch factor is the ball's C++ (divergence ult.packun.spikeball-shoot-speed) | M |
| Ptooie damage: one ball box (14 %), different damage held / blown early / blown late | Ultimate | PARTIAL | the held box is the claimed table row (ult.packun.ball-model); the wiki's early/late blown values were not compared against our shot statuses | M |
| Poison Breath: charge, the cloud's lingering hits, shieldable / reflectable / counterable cloud | Ultimate | PARTIAL | the plant's statuses on the interpreter; PT1231b: the cloud (`packun_poisonbreath`) is a weapon (ult_article_simple.inc, claim ult.packun.poison-breath): place, growth, drift, life, blended multi-hit boxes and their scaled reach equal the game in sp_packun_s_breath (tap and full charge); drawn by `packun_poison_gas`. Its reflect / absorb, the wind energy and the air version's place are not modelled or recorded | H |
| Long-Stem Strike: charge, early release with attack, the stalk lengthening the neck joints and the hurtboxes with them | Ultimate | IMPLEMENTED | interpreter; `ult_skel.c` / `ult_lua.c` neck translation (claim ult.packun.stalk-neck); sp_packun_uphit to 409, the multi-hit pull open (divergence ult.packun.stalk-weak-pair); PT1231b: the tilted ground charge stops at the floor (the 0x3544447ddb ground test, claim ult.packun.lw-hit-ground), sp_packun_lw_tilt whole; the air tilt's second test is not made | H |
| Long-Stem Strike: super armour in the pot phase, 15 % damage-based armour while charging | Ultimate | IMPLEMENTED | PB-ARMOR-U: the charge's set_no_reaction_mode_status(DAMAGE_POWER, 12) with set_damage_mul_2nd 0.8 (a 15.0 hit is 12 after the share), sp_packun_armor_lw; the pot's script armour (DAMAGE_POWER 12) is not recorded (claims ult.armor.*) | M |
| Piranhacopter: rise, steerable glide, hits from the leaves | Ultimate | IMPLEMENTED | interpreter (lua first, the template row in `ult_ft_tmpl.c` is not reached); sp_packun_air whole 1260, sp_packun_hi_airhit | H |
| Head / stem intangible on up tilt, forward smash, up smash, up air; jaws on forward tilt | Ultimate | IMPLEMENTED | ACMD `HIT_NODE` handled as ULT_SOP_HURTBOX (`ult_acmd.c`); sp_packun_m_* scenarios (moveset diffs in divergences ult.w43f.packun-*) | M |
| Footstooled while crouching: an automatic upward bite | Ultimate | MISSING | nothing in `ult_tread.c` or elsewhere reacts to a tread on a squatting plant | L |
| Petey Piranha (Final Smash) | Ultimate | N/A | Final Smash (PORTING §9.1) | L |

Notes: data/fighters.toml still marks the side, up and down specials `approximate`, but the interpreter runs all four (the template is only a fallback). The prior audit
(research/ultimate/specials_audit_krool_ridley_incineroar_plant.md) uses "Prowler" for one of the air specials; the move names there are worth checking against
the game's SPECIAL_S / _HI / _LW before the verdict table is cited.

Sources: https://www.ssbwiki.com/Piranha_Plant_(SSBU)
