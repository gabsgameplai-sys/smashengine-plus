# Wii Fit Trainer — mechanics brief

> **Tier 4 (DESIGN §3): unverified, summarised from community wikis.** Claims to check against the
> game files and traces at port time, never facts. Frame numbers are approximate.
> Engine ids: `wii_fit_trainer` (data/fighters.toml); sm4sh kind `wiifit`, ultimate kind `wiifit`.

## Smash 4 (target 1.1.7)

### Unique systems
- **Deep Breathing buff** (down B): a timed self-buff with a cooldown, the main state the port has
  to track — active flag, remaining duration, cooldown timer, and a "stale" level.
- **Self-healing.** Two sources: fully charged Sun Salutation (+2%) and successful Deep Breathing
  (+2%). Partial charges don't heal.
- **Stored charge** on Sun Salutation, like Samus's Charge Shot, with an unusual rule (below).
- Male and female costumes share one moveset.
- Yoga-pose normals have hitboxes on the **back** as well (jab, forward tilt, forward smash), so
  the hitbox placement looks odd but is intended.

### Specials
#### Neutral — Sun Salutation
- Chargeable energy ball that grows with charge; fire early with B, or shield/roll to store the
  charge. Full charge ~18% and heals 2%.
- Unusual: if the move is **interrupted during startup** she keeps her stored charge (most
  chargeable projectiles lose it).
- Projectile: reflectable/absorbable.
#### Side — Header
- Tosses a soccer ball up and heads it forward-down when it falls. Pressing B again heads it
  early (different trajectory); the ball itself is a projectile.
- The headbutt has its own hitbox that can **meteor** at point blank.
#### Up — Super Hoop
- Spins upward in hula hoops; **mashing B** gains height and speed. Hoops deal ~5% and fall away
  when the move ends. Ends in helpless (verify).
#### Down — Deep Breathing
- A blue ring shrinks toward a red circle on her body; press B again (or release, if held) as the
  ring meets the circle. Mistiming, or cancelling with shield/air dodge, gives nothing (she
  slouches).
- **Success:** heal 2%, damage dealt ×~1.16–1.2, damage taken ×~0.9, faster movement and higher
  fall speed/gravity (a few stats ×~1.1–1.2), for ~9.8 s. It does not raise knockback directly —
  only via higher damage.
- **Cooldown:** ~60 s. Using it again before the cooldown ends gives a weaker, shorter buff
  (~7 s). Cooldown resets on KO. Re-applying while active replaces the old buff.

### Notable normals and throws
- Neutral air: two hits, her main combo starter out of short hop + fast fall.
- Up smash has head intangibility (a headstand); several moves hit both sides.

### Final Smash
Wii Fit: she strikes the Warrior pose and fires a stream of pose silhouettes forward that carry
opponents and launch them; silhouettes grow over the duration.

Sources: https://www.ssbwiki.com/Wii_Fit_Trainer_(SSB4), https://www.ssbwiki.com/Deep_Breathing,
https://www.ssbwiki.com/Sun_Salutation

## Ultimate (target 13.0.x)

### Changes from Smash 4
- **Sun Salutation:** full charge ~21% (more base knockback; 8.0.0 raised it further). Charging
  can be cancelled with jump or spot dodge as well as shield/roll.
- **Header:** ball ~50% bigger, faster when headed (2.8 → 3.5), much heavier. She can **air dodge
  right after starting it to drop the ball** without heading it. 11.0.0 cut its landing lag,
  partly reverted in 11.0.1.
- **Super Hoop:** multi-hit (up to 3, ~15% total) but much less height.
- **Deep Breathing:** damage ×~1.2–1.25, more stats buffed (air speed, fall speed, gravity, etc.
  ×~1.17–1.2), duration ~12.2 s, cooldown ~40 s.
- Up smash faster (~f14 → ~f11) with earlier intangibility; down tilt launches at 40° (KO option).

### Final Smash
Wii Fit, same concept.

Sources: https://www.ssbwiki.com/Wii_Fit_Trainer_(SSBU), https://www.ssbwiki.com/Deep_Breathing,
https://www.ssbwiki.com/Sun_Salutation

## Verify checklist
- [ ] Sun Salutation: shield-cancel stores charge; the stored ball fires at that size next time.
- [ ] Only a fully charged ball heals 2%; a partial one doesn't.
- [ ] Get hit during Sun Salutation startup: the stored charge is kept.
- [ ] (Ultimate) Jump and spot dodge also cancel the charge.
- [ ] Header: early B changes the ball's path; point-blank headbutt meteors; ball reflects off Fox's reflector.
- [ ] (Ultimate) Air dodge right after Header drops the ball unheaded.
- [ ] Super Hoop: mashing goes higher than not mashing; hoops fall after; helpless at the end.
- [ ] Deep Breathing perfect timing: +2% heal, damage of a known move rises ~×1.2, she moves faster, buff lasts ~9.8 s (Smash 4) / ~12.2 s (Ultimate).
- [ ] Deep Breathing mistimed: no buff, slouch animation.
- [ ] Re-use within the cooldown: weaker and shorter buff. KO resets the cooldown.
- [ ] Damage taken during the buff is ×~0.9.
- [ ] Jab / forward tilt / forward smash hit an opponent standing behind her.
- [ ] Neutral air two hits connect from a short-hop fast-fall.

## Mechanics audit 2026-12
SSBWiki pages fetched 2026-12-02 (summaries only, Tier 4); statuses checked against our code on 2026-12-02.

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Deep Breathing: timing window (circle), success / failure, heal | Ultimate | IMPLEMENTED | lua statuses on the interpreter; waza rate and its restore in `ult_game.c` (claims ult.wiifit.waza-rate, waza-restore); sp_wiifit_breath_hit whole | H |
| Deep Breathing buff (attack up, damage taken down, speed / fall changes, ~12 s; weaker on early reuse) | Ultimate | MISSING | `AttackModule::set_power_mul` is read for Pac-Man only and the armour / defence natives are no-ops (`ult_lua_nat.c`, divergence ult.interp.armor); no buff timer found | H |
| Deep Breathing | Smash 4 | MISSING | down special not in kApproxSpecials (wiifit 0x7): the press does nothing | H |
| Sun Salutation: charge, fire on a second press, a stored full charge carried to the next use | Ultimate | IMPLEMENTED | claims ult.wiifit.sun-ball, sun-shot (the stored full charge makes a new ball); sp_wiifit_sun_hold / _half / _air whole | H |
| Sun Salutation full-charge heal (2%) | Ultimate | PARTIAL | not traced; whether the native heal is applied was not found | M |
| Sun Salutation | Smash 4 | PARTIAL | approximate neutral special with kSimpleWeapons "sunbullet" (straight projectile); no charge carry or heal | H |
| Header: ball item, press B to strike it early at another angle, ball hits on its own | Ultimate | IMPLEMENTED | `ult_article.c` (ULT_WK_WIIFIT_BALL); claims ult.wiifit.ball-fly, ball-heading, ball-power, ball-reflect, ball-life; sp_wiifit_header_* | H |
| Header ball hit by other fighters' attacks | Ultimate | IMPLEMENTED | item hurt sphere and re-hit window (claim at claims.toml:7255) | M |
| Header | Smash 4 | PARTIAL | approximate side special; no ball article (kSimpleWeapons has only the sun bullet) | H |
| Super Hoop: mash to rise, side hitboxes | Ultimate | IMPLEMENTED | interpreter; sp_wiifit_hoop_hit whole | M |
| Super Hoop | Smash 4 | PARTIAL | approximate up special | M |
| Deep Breathing heal not raised by the 1v1 multiplier | Ultimate | PARTIAL | the heal equals in a 1v1 trace (sp_wiifit_breath_hit) but the rule is not separated | L |

Sources: https://www.ssbwiki.com/Wii_Fit_Trainer_(SSB4), https://www.ssbwiki.com/Wii_Fit_Trainer_(SSBU)
