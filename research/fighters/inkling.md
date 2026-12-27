# Inkling (Ultimate) — mechanics brief

> **Tier 4** (DESIGN §3): community sources, unverified against the game. Not a claims.toml entry. Frame
> numbers are approximate; exact values come from the game files at port time. Engine kind: `inkling`
> (data/fighters.toml). Written 2026-10-04.

## At a glance

Fast, light rushdown fighter whose specials and smash attacks run on an **ink tank** (an ammo meter) and who
paints opponents with **ink**, a status that multiplies the damage they take from *anyone*. For porting, two
pieces of state matter: Inkling's own tank (per fighter, refilled by a shield + special hold) and an ink amount
on every other fighter (decays over time). Splat Roller also paints the **floor**, which slows opponents
walking on it, and **buries** grounded opponents. Our row notes "ink and specials aren't simulated" yet.

## Unique systems

### Ink tank (Inkling's ammo)
- Capacity **150 units**. A red line on the tank marks **30 units (1/5)**: the Splat Bomb cost.
- **Refill**: hold special while shielding (grounded only). The refill pose lowers the hurtbox (some attacks
  whiff) but is punishable. FAF after refilling ~25 (13.0.1; was 30). Pressing neutral or down special with
  an empty tank also goes to the refill state. Refill rate per frame not documented on the wiki — read at port.
- Full tank again on respawn.
- Costs (units): neutral infinite 2 per hit, Splattershot 1.5 per hit, forward smash 10, up smash 30, down
  smash 20, forward throw 10, Splat Bomb 30, Splat Roller ~45 per second while rolling on the ground.
- Empty-tank effects: jab infinite/finisher has *no hitboxes*; smash attacks lose damage and knockback (see
  numbers below); Splattershot fires nothing; Splat Roller slows to a harmless push; Splat Bomb fails and
  Inkling turns to look at the tank (vulnerable). The UI tank flashes red with an X when empty.
- Moves cost ink only if they actually come out: verify whether a smash attack drains ink on startup or on
  the hitbox frame (wiki doesn't say).

Sources: https://www.ssbwiki.com/Ink_Tank, https://www.ssbwiki.com/Inkling_(SSBU)

### Ink status (on opponents)
- Each inking hit adds units to the victim's ink (Splattershot 12 per hit, jab infinite 10, forward smash
  120 sweet / 100 sour, Splat Roller 60–120, Killer Wail's last hit 200; bombs 110–170 by charge after 1.1.0).
- Damage taken is multiplied by **1 + ink × 0.5 / 180**, capped at **1.5×** from 180 units up. Ink keeps
  accumulating to **300** (visual 60% vs. full coverage); extra ink above 180 only lengthens duration.
- Decay: after **120 frames** without a new inking hit, ink falls **0.25 units per frame**. Roughly 14 s to clear
  at 180, 22 s from 300 (the wiki's two summaries of these numbers disagree slightly; trust the files).
- Not removed by mashing, damage, water or swimming. Cleared by a KO. A **metal** status removes it for the
  metal's duration.
- The multiplier applies to every source of damage (teammates, items), not just Inkling's.
- Ink colour is cosmetic; only one colour shows; inks from two Inklings don't stack separately (one meter).
- Kirby's copy of Splattershot also inks (12 per hit).

Sources: https://www.ssbwiki.com/Ink_(status), https://ultimateframedata.com/inkling

### Squid form
Inkling turns into a squid for dash, rolls/dodges and some throws (back throw, up throw). Mostly animation;
check whether hurtboxes shrink during the squid parts of the dash at port time.

## Specials

### Neutral B — Splattershot
- Rapid stream of ink projectiles while held; aim up/down. Each shot ~0.3% (above the red line), ~0.2% (below),
  ~0.1% (near empty), with shorter range as the tank drops.
- Flinches only at **close range** (~3 character lengths, a separate close hitbox); further out it only inks.
- Startup ~12 frames (frame data lists 12/16/20/24 for its loop states). With an empty tank, enters refill.
- Projectiles vanish after a fixed distance. 13.0.1: active frames 13 → 14.

### Side B — Splat Roller
- Startup ~16. Inkling pushes the roller forward and accelerates; holding forward keeps speed, back turns
  around, special/attack ends it, jump cancels (doesn't spend the double jump; jump-cancel ~17 frames,
  ground-cancel ~35).
- **Grounded, with ink**: drains ~45 units/s. At speed it **buries** grounded opponents (11%). If the target is
  already buried, airborne, or the roller is slow, it hits with knockback and inks instead.
- **Cannot hit airborne opponents.**
- Leaves **ink on the floor** that slows opponents running over it (duration/slow factor: look up at port).
- **Airborne**: usable once per airtime, drains no ink; driving off a ledge continues as a falling roller.
- Empty tank: slows down, only 2–3% pushes.
- Inkling takes more shieldlag than the defender when it hits shield (frame data note).
- Patches: 2.0.0 changed knockback so bury lasts shorter at low % and longer at high %; hitboxes moved back.
  3.0.0 lowered knockback on the second acceleration (better combo off a buried target).

### Up B — Super Jump
- Startup ~12, total ~40. Launches very high, steerable left/right; a hitbox at startup (8% close / 6% far, few
  frames) and one on landing (8%). Inkling suffers no hitlag on it.
- Linear recovery; generous ledge-grab range on the way down. The startup hitbox can gimp/stage-spike.
- Check: helpless after the jump? (wiki implies the standard special-fall).

### Down B — Splat Bomb
- Hold to charge (startup ~20 → 40): uncharged lobs upward, fully charged throws long and forward.
- Explodes on contact (short delay after touching a fighter) or on a timer (~frame 99–159 after release).
  9.4%–15% scaling with charge; fully charged KOs ~143% at the ledge of FD.
- Always costs 30 units regardless of charge; below the red line it fails (look-at-tank animation).
- Ink applied scales with charge (110–170 since 1.1.0).

Sources: https://www.ssbwiki.com/Inkling_(SSBU), https://ultimateframedata.com/inkling

## Notable normals and throws

- **Jab**: a three-hit jab with an infinite (Splattershot-style) that inks and needs ink: no hitboxes when empty.
- **Forward smash (Inkbrush)**: 16% bristles / 14% handle with ink, 12% without; sourspot takes priority over the
  sweetspot. Startup ~16, charge hold at frame ~5. 13.0.1 moved the sourspot back and extended the sweetspot.
- **Up smash (Blaster)**: a weak first hit from the blaster body pulls into the shot (15% centre / 10% outer with
  ink; 10% / 6% without). Startup ~9. Costs 30 ink.
- **Down smash (Slosher)**: front then back; 12.5% close front with ink, less behind; ink-less values ~2.5%
  lower. Startup ~11. Costs 20.
- **Forward throw**: two Splattershot hits, the second inks; the first needs ink (costs 10). Never KOs.
- **Back throw**: squid giant-swing, 9%; best KO throw (~129% at the FD ledge).
- **Up throw**: toss then squid ram; straight-up launch, combos into nair/uair.
- **Down throw**: body slam, 7%; many follow-ups at low/mid %.
- **Neutral air**: startup ~6, 13.0.1-era edge lockout tweak (2.0.0: 60 → 56 frames).

## Final Smash — Killer Wail

Inkling keeps full control while a Killer Wail fires a stream of sound waves (1% × 32 looping hits), turning into
ink; the 33rd hit (8%) launches and inks heavily (200 units). Last hit KOs from ~60%.

## Version notes

1.1.0 bomb damage/ink up; 2.0.0 Roller knockback and range; 3.0.0 Roller second acceleration; 3.1.0 jab links;
8.0.0 pummel hitbox bigger; 13.0.1 refill FAF 30 → 25, ftilt 9 → 10, utilt extra first-frame hitbox, fsmash
hitbox shift, Splattershot active frames 13 → 14. Our data is 13.0.2, so these are all in.

## Verify checklist

1. Empty the tank with Splattershot: confirm it stops firing and that neutral B with an empty tank refills.
2. Shield + special hold refills only on the ground; time a full refill from empty (record frames).
3. Splat Bomb with the tank just under the red line fails with the look-back animation; just above it throws.
4. Respawn refills the tank to full.
5. Ink an opponent to max with Splattershot, then hit with a known move: damage ≈ 1.5× base; partially inked
   (one bomb) gives the intermediate multiplier.
6. Stop inking and count: ink starts fading ~2 s later and is gone within ~14–22 s.
7. Ink stays on through a dunk in water and through mashing; vanishes on KO.
8. Splat Roller on a grounded opponent at full speed buries; at the start of the roll (slow) it knocks back
   instead; it passes through an airborne opponent.
9. Roller leaves floor ink that slows an opponent running across it.
10. Roller off a ledge: continues falling; air use drains no ink and only works once per airtime.
11. Jump-cancel the roller: Inkling keeps the double jump.
12. Jab infinite with an empty tank: no hitboxes. Smash attacks with empty tank deal the lower values.
13. Super Jump: startup hitbox and landing hitbox both exist; steerable; ends in special fall.
14. Splat Bomb timer vs. contact detonation (short delay after hitting a fighter).
15. Killer Wail: Inkling can move during it; final hit inks.

## Sources

- https://www.ssbwiki.com/Inkling_(SSBU)
- https://www.ssbwiki.com/Ink_Tank
- https://www.ssbwiki.com/Ink_(status)
- https://ultimateframedata.com/inkling

## Mechanics audit 2026-12
(SSBWiki Inkling (SSBU) page fetched 2026-12-02; Tier 4; statuses checked against our code on 2026-12-02. Ultimate only, Inkling is not in Smash 4.)

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Ink tank: 150 units, Splattershot 1.5 a shot, Splat Bomb 30, empty tank blocks the special | Ultimate | IMPLEMENTED | `ult_lua_nat.c` n_inkling_ink_work_id / n_inkling_change_ink / ink_param; claim ult.inkling.ink-natives; sp_inkling_ink_empty | H |
| Refill: holding shield + special, or special on an empty tank (CHARGE_INK) | Ultimate | IMPLEMENTED | the charge status runs from the lua on the interpreter (status_interpreter.md §17d item 5); the empty-tank path is checked by sp_inkling_ink_empty. The shield + special entry has no trace of its own | H |
| Weak bullets on a low tank (last 24 shots) | Ultimate | IMPLEMENTED | claim ult.inkling.ink-low | M |
| Smash attacks, jab finisher, forward throw and Roller weaker or empty without ink | Ultimate | PARTIAL | only `sub_ink_special_n` / `_lw` are bound; nothing in the engine charges ink for smash attacks or applies their no-ink variants (no claim, no scenario) | M |
| Ink on the victim raises the damage of bullet hits (x(1 + ink/360), cap 1.5) | Ultimate | IMPLEMENTED | `ult_damage.c` (ink_on_me, bullets only); `ult_hit.c` event damage; claim ult.inkling.ink-damage | H |
| Ink on the victim raises the damage of her other hits; melee hits add ink | Ultimate | MISSING | divergence ult.inkling.melee-ink: only ink bullets add ink and get the multiplier | H |
| Extra freeze frames on inked victims | Ultimate | MISSING | no ink term in the hitlag formula | L |
| Ink fading off the victim | Ultimate | MISSING | confirmed in play (2026-12-02) that ink fades off gradually, as the wiki's 5–20 s fade says; claim ult.inkling.ink-no-wear saw no wear over 900 ticks, so that probe (coat at its cap, taps in between) missed it: re-probe, then model | M |
| Splat Roller: speed-scaled power, bury on the ground, ink trail, wall stop, turn | Ultimate | IMPLEMENTED | `ult_lua_nat.c` generate_rollerink / check_roller_ground; claims ult.inkling.roller, -power, -ink; trail placement and jostle diverge (ult.inkling.roller-pose, -jostle) | H |
| Roller in the air: once per airtime, no ink cost | Ultimate | PARTIAL | the lua runs, but sp_inkling_roller_air is skipped by the suite (trail place, hit stop) | M |
| Splat Bomb: charge, throw, fuse, one at a time, no throw below the tank line | Ultimate | IMPLEMENTED | claim ult.inkling.splatbomb; sp_inkling_splashbomb; held bomb place diverges (ult.inkling.splatbomb-hold) | H |
| Splattershot: push without hitstun beyond close range, angled shots, random muzzle height | Ultimate | IMPLEMENTED | claims ult.inkling.ink-bullet, -contact; muzzle RNG uses our own stream (divergence ult.inkling.ink-spread) | H |
| Super Jump | Ultimate | IMPLEMENTED | sp_inkling_ground (Inkling's own side equal to 852) | M |
| Squid form: lowered hurtbox in dash, dodges and refill | Ultimate | PARTIAL | the squid article runs (claim ult.inkling.dash-squid, divergence ult.inkling.squid-form); hurtboxes come from the motion data, but no trace checks a dodged hit | M |
| Full tank restored on KO | Ultimate | PARTIAL | the ink lives in instance work float 82; a reset on rebirth was not found or traced | L |
| Killer Wail | Ultimate | N/A | Final Smash (PORTING §9.1) | L |

Notes: the stage paint and the ink drawn on the body are cosmetic (divergence ult.inkling.ink-paint).

Sources: https://www.ssbwiki.com/Inkling_(SSBU)
