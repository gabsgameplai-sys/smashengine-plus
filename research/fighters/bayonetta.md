# Bayonetta — mechanics brief

> **Tier 4 (DESIGN §3): unverified, summarised from community wikis.** Claims to check against the
> game files and traces at port time, never facts. Frame numbers are approximate.
> Engine ids: `bayonetta` (data/fighters.toml); sm4sh kind `bayonetta`, ultimate kind `bayonetta`.

Smash 4 movement is trace-verified (tests/sm4sh/movement_bayonetta.txt, recorded on 1.1.7). Her
attacks are not.

## Smash 4 (target 1.1.7)

### Unique systems

**Bullet Arts.** For most normals and specials, holding the attack (or special) button at the end
of the move stretches it, and she fires guns from wherever her hands and heels are: up to about
10 shots depending on how long the button is held. The exceptions fire fewer or none.
- The shots reach far (about half of Final Destination) but deal tiny damage and **no hitstun
  except point-blank**.
- They are **disjointed hitboxes attached to Bayonetta, not projectiles**, so reflectors and
  absorbers ignore them. Model them as extra hitboxes in the move's held extension, not as
  articles. This matters for porting.
- Aerial extensions have almost no end lag.
- Bullet colour depends on the costume (cosmetic).

**Air-recovery budget.** Witch Twist and After Burner Kick (ABK) share a small per-airtime budget.
Juggling with them ("ladder combos": f-air or ABK into Witch Twist and back) is her core combo
game. Getting hit in the air refunds the budget, which lets her recover again.

### Specials

#### Neutral — Bullet Climax
She fires guns forward, a long-range stream of low-hitstun shots at a slight angle. Holding
charges *Charge Bullets*: stronger, but only for the first two shots. The charge can be cancelled
with a shield or a roll (Smash 4). She can fire in the air.

#### Side — Heel Slide (ground) / After Burner Kick (air)
- **Heel Slide:** a low sliding kick. Holding the button adds gunshots and a cartwheel flip that
  launches upward (a combo starter).
- **Upward ABK** (no direction): flies diagonally up with a kick. Usable **once per airtime, or a
  second time within ~60 f after the first ends if the first connected**.
- **Downward ABK:** press down before the move (the input window is the first ~5 f in Ultimate) for
  a diving kick that bounces off opponents.
- Not helpless after either. A hit from an opponent while airborne refunds the uses.
- 1.1.6: ABK's SDI multiplier doubled and upward ABK got more knockback growth, both making her
  combos easier to escape.

#### Up — Witch Twist
A rising corkscrew pistol-whip that hits several times. ~f4 startup, her fastest move. Little
vertical distance, and **no helpless state** afterwards.
- The looping hits have high base knockback: if only one connects, it can KO ~10% off the top
  blast line.
- **Uses:** with a double jump in between she gets two per airtime. Doing Witch Twist right
  after a double jump (3-frame window in Smash 4, 4 in Ultimate 8.0.0+) seems to refund the
  double jump, but Witch Twist uses aren't refunded that way, so the total number of double
  jumps is capped (the wiki says up to three). This is an odd rule; read it from the status
  script before porting.
- Holding the button fires bullets up and down (Bullet Arts).
- 1.1.6 doubled its SDI multiplier.

#### Down — Witch Time
A counter: from ~f5, getting hit slows the attacker down instead.
- **Slowdown:** the attacker moves at **1/8 speed**. Bayonetta has full intangibility for ~61 f
  after it triggers, and can act ~f39 into that.
- **Duration (Smash 4):** `(180 − n) × b + 0.1 × p` frames.
  - `p` is a damage percent, not the attacker's (Fox at 100% is slowed 180 frames as at 0%: PB-SLOWMO's recordings); hers is unchecked.
  - `b` = 0.67 if Bat Within also triggered on the same hit.
  - The result is capped at 240 f, with a floor of 20 f.
- **Staling `n`:** each use adds 75, and a successful activation adds 20 more (50 and a 30 f
  floor before 1.1.5). The penalty decays 0.06/frame (0.08 before 1.1.5): ~1250 f to recover
  from one use, ~2500 f from the maximum.
- **Projectiles** can trigger it. The shooter is only slowed if near enough.
- **Bat Within:** if the hit comes just too late for Witch Time, she bursts into bats instead,
  taking no knockback and less damage. Holding a direction moves her a short way. Rolls and dodges
  also have Bat Within at their end: frame-1 air dodge and sidestep, frame-3 roll. The two
  windows overlap by ~5 f, and both triggering gives the 0.67× duration and half damage taken.

### Notable normals and throws
- **Grounded startup is slow:** most ground attacks come out ~f7 or later. Up tilt, down tilt and
  up throw start combos. 1.1.6 cut down tilt's range (3.5 → 2.8).
- **Forward air** is a three-part string on repeated presses. Its first hit leads into ABK. 1.1.6
  added end lag.
- **Smash attacks** are Wicked Weaves: a giant summoned fist or heel appears as the hitbox. They
  are long-range and disjointed. Check whether the summoned limb has a hurtbox (we believe it
  doesn't).
- **Jab:** a three-hit string with a Bullet Arts gunfire finisher when held.

### Final Smash
**Infernal Climax:** a stage-wide Witch Time. While it lasts, hits fill a Climax gauge. When the
gauge fills, Gomorrah bites the opponents four times (mashing adds damage) and launches them
(KOs under ~100% near the blast lines).

Version note: 1.1.5 (Witch Time nerf) and 1.1.6 (SDI, ABK and f-air nerfs) are the big balance
patches. The wiki lists no 1.1.7 Bayonetta changes, so the 1.1.6 values stand. Our movement trace
was recorded on v304 (1.1.7).

Sources: https://www.ssbwiki.com/Bayonetta_(SSB4), https://www.ssbwiki.com/Witch_Time,
https://www.ssbwiki.com/After_Burner_Kick, https://www.ssbwiki.com/Witch_Twist

## Ultimate (target 13.0.x)

### Changes from Smash 4
- **Witch Time:**
  - Counter window ~f8–27 (was ~f5–21). More startup and end lag.
  - Duration `(90 − n) × b + 0.3 × p`: half the base, but scales three times faster with percent.
    Max 240 f, floor 22 f (5 in 1.0.0).
  - Each use adds 60 to the penalty and a success adds 40 more. A projectile trigger adds 30
    more (40 before 12.0.0).
  - The penalty decays 0.04/frame.
- **ABK:**
  - Down is read in the first ~5 f.
  - The second ABK is **not** allowed if the first was shielded.
  - Upward ABK on a grounded opponent launches at 80° (was 60°).
  - Less landing lag in most cases.
- **Witch Twist:** startup ~f6 (was ~f4), more end lag, less height, smaller hitboxes, slower to
  grab a ledge from the front.
- **Bullet Climax:** must be fully charged before it can be cancelled, auto-fires after ~80 f
  held, and deals negative shield damage.
- **Bullet Arts** reach much less far on every move.
- **Landing lag grows with specials used:** her landing lag goes up with the special moves used
  in the current airtime, up to ~50 f. This is a new per-airtime counter.

### Final Smash
**Infernal Climax:** same structure, slightly less damage, plus ~10% more damage when the slowed
fighters are released.

Sources: https://www.ssbwiki.com/Bayonetta_(SSBU), https://www.ssbwiki.com/Witch_Time

## Verify checklist
- [ ] Hold A after a jab, a tilt and an aerial: guns fire for as long as it's held, up to ~10 shots. The shots barely flinch at range and stun point-blank.
- [ ] Reflect Bullet Arts with Fox's reflector: nothing is reflected (they aren't projectiles). Bullet Climax shots *are* reflectable.
- [ ] Bullet Climax held: the first two shots are the stronger charge bullets.
- [ ] Upward ABK whiffed: a second use is impossible. Upward ABK that hits: a second one is allowed within ~60 f. (Ultimate) A shielded first ABK also blocks the second.
- [ ] Down + side B in the air gives the diving ABK, which bounces off opponents.
- [ ] Witch Twist leaves her able to act (not helpless). Witch Twist, double jump, Witch Twist works, and a third Witch Twist doesn't.
- [ ] Getting hit offstage refunds ABK and Witch Twist.
- [ ] Witch Time: the attacker slows to 1/8 speed. A second activation soon after is clearly shorter. After ~20 s (Smash 4) it's back to full.
- [ ] Witch Time duration grows with percent: compare 0% and 150% opponents. Ultimate grows much faster.
- [ ] A late hit on Witch Time triggers Bat Within (no knockback, less damage). A hit at the end of a roll or air dodge also triggers it.
- [ ] Witch Time triggered by a far projectile doesn't slow the distant shooter.
- [ ] (Ultimate) Using ABK and Witch Twist then landing gives far more landing lag than landing without specials.
- [ ] Infernal Climax: hits during the slowdown fill the gauge, and Gomorrah's bites launch.

## Mechanics audit 2026-12
(SSBWiki Bayonetta (SSB4) and Bayonetta (SSBU) pages fetched 2026-12-02; Tier 4; statuses checked against our code on 2026-12-02.)

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Witch Time by the stance (search box, intangibility, attacker at 1/8) | Ultimate | IMPLEMENTED | ult_slow_dodge.c ult_bayo_witch_search, ult_brave.c ult_slow_set (claim ult.bayonetta.witch-search, fitted); sp_bayonetta_wthit, _wtair, _wt40_* | H |
| Witch Time duration: base 90 plus 0.3 x the attacker's percent, max 240 | Ultimate | IMPLEMENTED | PB-SLOWMO: the slow time read from main (`ult_slow_dodge.c` wt_success, `ult_brave.c` ult_slow_set; claim ult.bayonetta.witch-time-duration); sp_bayonetta_wtx_pct (Fox at 100%: 120 frames) | H |
| Witch Time staleness (60 a use, 40 more a success, floor 22, recovering 0.04 a frame) | Ultimate | IMPLEMENTED | PB-SLOWMO: instance float SPECIAL_LW_SLOW_TIME, its costs and recovery (`ult_slow_dodge.c` ult_bayo_witch_frame); sp_bayonetta_wtx_stale (the second use: 23 frames) | H |
| Witch Time by a projectile (owner not slowed, power x0.7, shorter slow) | Ultimate | PARTIAL | the owner, the 0.7 and the base's -30 are modelled (claims ult.bayonetta.witch-search, .witch-time-duration); the owner's 60-unit distance check is unrecorded | M |
| Bat Within (dodge start, late Witch Time): half damage, no stop, slow on the attacker | Ultimate | IMPLEMENTED | ult_slow_dodge.c ult_bayo_batwithin_hit (claims ult.bayonetta.dodge-bat, .dodge-bat-article, .batwithin-inherit); sp_bayonetta_wtdodge*, _wtroll_*, _wtlaser* | H |
| Witch Twist twice per airtime (one per double jump); ABK again only after a connect | Ultimate | PARTIAL | the lua's limits run on the interpreter; no recording uses a second one | H |
| Landing lag growing with the number of air specials (to about 50) | Ultimate | PARTIAL | one special's lag is right (claim ult.bayonetta.landing-lag, confirmed); the stacked case is unrecorded | M |
| Witch Twist one use for staleness; ABK up / down, down-ABK connect hop | Ultimate | IMPLEMENTED | claims ult.bayonetta.twist-one-use, .afterburner-* ; sp_bayonetta_twisthit, _abu, _abd, _abha, _abhb | H |
| Bullet Arts on the neutral special (tap, charge, foot guns) | Ultimate | IMPLEMENTED | ult_article.c (claims ult.bayonetta.bullet-fly, .charge-bullet, .bullet-hit, .foot-guns); sp_bayonetta_art, _hold, _airn | H |
| Bullet Arts on normals (holding the button extends jab, smashes, aerials) | Ultimate | PARTIAL | sp_bayonetta_jab and _smash are recorded but skipped by the suite (the shared run-brake entry, specials_audit_minmin_shulk_bayo.md) | H |
| Bullet Climax auto release after 80 frames held | Ultimate | PARTIAL | the lua; SPECIAL_N_END's cancel frame is an open question (claim ult.bayonetta.n-end-cancel) | L |
| Ladder combos | both | N/A | not a rule: they come from the aerials' knockback and the jump / Witch Twist resets | L |
| Witch Time | Smash 4 | IMPLEMENTED | PB-W-S4-BODYCOL: the stance's search sphere, the attacker at 1/8 for 180 less the penalty, her own 22, her 42 frames of intangibility, Wait4 after it (`sm4sh_slow.c`, core `sm_slow.h`; claims sm4sh.bayonetta.witch-search, .witch-time-slow, .witch-time-duration, .wait4); sp_bayonetta_wt_fsmash, _pct, _stale pass | H |
| Witch Time duration (180 frames; the penalty 75 a use + 20 a success, decaying 0.06 a frame) | Smash 4 | IMPLEMENTED | vl group 15 row 0 columns 9 .. 11, 16 (claim sm4sh.bayonetta.witch-time-duration); the percent term and a floor unrecorded (div sm4sh.bayonetta.witch-time-gaps) | H |
| Bat Within | Smash 4 | MISSING | no code, unrecorded (div sm4sh.bayonetta.witch-time-gaps) | M |
| Witch Twist / ABK air limits and the landing lag they add | Smash 4 | PARTIAL | S4-BAYO: ABK once a flight, a second only after the first connects, never a third (claim sm4sh.bayonetta.afterburner-air-use; sp_bayonetta_s_air_twice, _hit, _jump); Witch Twist's twice per double jump (claim sm4sh.special.own-check); the landing lag unrecorded | H |
| Bullet Climax shots / Bullet Arts on normals | Smash 4 | PARTIAL | the neutral special's bullets are kSimpleWeapons approximate straight shots (sm4sh_match.c); the normals' extensions are hitboxes, not projectiles. S4-BAYO: the jabs' Bullet Arts (the hold, the shots' boxes, the muzzle flash and sounds: claim sm4sh.bayonetta.jab-guns; sp_bayonetta_jab_hold and five more); the other normals not (div sm4sh.bayonetta.bullet-arts-other) | H |
| Infernal Climax | both | N/A | Final Smash | L |

Sources: https://www.ssbwiki.com/Bayonetta_(SSB4), https://www.ssbwiki.com/Bayonetta_(SSBU)
