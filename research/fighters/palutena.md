# Palutena — mechanics brief

> **Tier 4 (DESIGN §3): unverified, summarised from community wikis.** Claims to check against the
> game files and traces at port time, never facts. Frame numbers are approximate.
> Engine ids: `palutena` (data/fighters.toml); sm4sh kind `palutena`, ultimate kind `palutena`.

## Smash 4 (target 1.1.7)

### Unique systems
- No meter or stance. Her design was built around **custom specials**: each slot has a default plus
  two customs, and the customs were notably better (Super Speed, Lightweight). Tournaments banned
  customs after EVO 2015, so the 1.1.7 target is the default set (`1111`). The others are listed so a
  port can support the custom loadout if it wants.
- Fast on the ground and strong in the air, but slow frame data overall (Smash 4 tier list: low).

### Specials (default)
#### Neutral — Autoreticle
- Locks onto a fighter **in front of her** within range and fires **three** homing light blasts at the
  reticle (each can hit separately). If no valid target is in range, she plays the animation and
  **nothing is fired**. The lock fails on intangible or invincible targets, or when terrain or items
  block it.
- Blasts home on the reticle position, so a target that moves off the line is missed.

#### Side — Reflect Barrier
- Summons a rectangular purple wall in front of her that **reflects projectiles** and **drifts slowly
  forward**, pushing opponents it touches (~5% with negligible knockback up close).
- Doesn't cover her back. Small or guided projectiles can clip over the top. It shatters after
  reflecting too much cumulative damage, but she can use the move again right away.

#### Up — Warp
- Teleport in the stick's direction; she is invisible and intangible during the travel. No hitbox.
- **Helpless** after (unless it ends on a ledge); landing lag if it ends on the ground.

#### Down — Counter
- Standard counter with a staff thrust. Smash 4 also has a separate reflector (Reflect Barrier), so
  this counter only answers melee hits (assumed; check projectiles).

### Customs (Smash 4 only)
| Slot | 2 | 3 |
|---|---|---|
| Neutral | Explosive Flame (a delayed explosion at a distance) | Heavenly Light (a damaging aura around her while held) |
| Side | Angelic Missile (charge, then fly as a missile; recovery) | Super Speed (charge, then a very fast dash; used for approaches) |
| Up | Jump Glide (a jump into a glide) | Rocket Jump (an explosive launch upward) |
| Down | Lightweight (a temporary buff: faster movement and higher jumps, she takes more knockback) | Celestial Firework (a rising column of explosions) |

The order of each slot's 2 and 3 isn't confirmed; read it from the game's tables.

### Notable normals and throws
- Jab: a slow first hit that leads into a rapid-hit loop with a finisher.
- N-air is a multi-hit spin around her (her main combo tool); u-air is a multi-hit juggle that ends in
  a launcher; b-air is a strong KO move; f-air is a long-reaching disjointed hit.
- Smash 4 aerials had heavy landing lag (n-air ~20 frames).
- Down throw was a combo throw in Smash 4.

### Final Smash
Black Hole Laser: a black hole pulls opponents in and stuns them, then a mega laser multi-hits and
launches.

Sources: https://www.ssbwiki.com/Palutena_(SSB4), https://www.ssbwiki.com/Autoreticle,
https://www.ssbwiki.com/Reflect_Barrier

## Ultimate (target 13.0.x)

### Changes from Smash 4
The specials were **reworked** (the old customs folded in, no customs any more):

#### Neutral — Autoreticle
- Same targeting rules as Smash 4. Shots come out ~f25, ~f31 and ~f37, ~3.5% each, and can lock.
  High ending lag whether or not it hits.

#### Side — Explosive Flame (was a Smash 4 custom)
- A multi-hit explosion placed at a distance in front of her; the input chooses one of two distances.
  Loop hits ~1.5%, then a final hit ~5.5% (~14.5% total), KOs around ~135% from the ground. Safe on
  shield, very laggy on whiff.

#### Up — Warp
- Intangible ~f16–32, decent distance in any direction, no hitbox, **helpless** after unless it
  ledge-cancels.

#### Down — Counter / Reflect Barrier (merged)
- One move: a melee hit during the window (~f7–34) triggers the counter (~1.3×). A reflectable
  projectile instead raises the **Reflect Barrier**, which reflects (~1.4×) and in Ultimate **stays
  still** in front of her until the move ends. Intangible ~f6–12.

#### Other changes
- Aerial landing lag much lower (n-air ~20 → 12 frames). N-air: frame ~5, ~6 loop hits plus a
  finisher; 7.0.0 nerfed the penultimate hit's drag-down and the finisher's knockback.
- B-air: ~12%, the upper body is briefly intangible around ~f7; autocancels in a short-hop fast fall.
- Jab: first hit ~f8, infinite loop ~0.6% per hit, finisher ~3.5%; lost the jab-cancel setups.
- Down throw: more knockback growth, so fewer combos. Grab range smaller; 11.0.0 shrank standing grab
  (~11.4u → 9.4u) and gave dash attack more lag.

### Final Smash
Black Hole Laser: the black hole (no damage) pulls opponents within ~45 units into a stunned state,
then the laser multi-hits (~2.4% each) and finishes with ~12%.

Sources: https://www.ssbwiki.com/Palutena_(SSBU), https://www.ssbwiki.com/Reflect_Barrier

## Verify checklist
- [ ] Autoreticle: with a foe in front and in range, three blasts home on the reticle; with nobody in range, no shot at all.
- [ ] Autoreticle doesn't lock on an intangible target (e.g. one mid-roll) or through a platform.
- [ ] (Smash 4) Reflect Barrier reflects a projectile, drifts forward and pushes a fighter walking into it.
- [ ] (Smash 4) Reflect Barrier breaks after reflecting enough damage; the move is reusable right after.
- [ ] (Smash 4) Default loadout `1111` is Autoreticle / Reflect Barrier / Warp / Counter.
- [ ] Warp: intangible during travel, helpless after, no hitbox; snaps to a ledge if it ends there.
- [ ] (Ultimate) Down B: a melee hit → staff counter; a projectile → stationary barrier that reflects.
- [ ] (Ultimate) Explosive Flame appears at two different distances depending on the input; multi-hit, then a launcher.
- [ ] N-air hits several times around her and links into its finisher.
- [ ] Jab: held A gives the rapid loop and a finisher.
- [ ] (Ultimate) Aerial landing lag visibly shorter than Smash 4 (n-air ~12 vs ~20 frames).
- [ ] Black Hole Laser: pull, stun, then laser launch.

## Mechanics audit 2026-12
SSBWiki pages fetched 2026-12-02 (summaries only, Tier 4); statuses checked against our code on 2026-12-02.

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Autoreticle: targets the nearest foe in range, three shots, no fire when blocked or the target is intangible | Ultimate | IMPLEMENTED | reticle and aim bullet articles (`ult_article.c`; claims ult.palutena.target, reticle); the reticle node 0.12 off (divergence ult.palutena.target-node) | H |
| Autoreticle | Smash 4 | PARTIAL | approximate neutral special; no reticle or shot article (no kSimpleWeapons row) | H |
| Explosive Flame (Ultimate side special; a Smash 4 custom) | Ultimate | IMPLEMENTED | flame article (claims ult.palutena.flame, flame-turn); no shield event at a shield (divergence ult.palutena.w42f-flame-shield) | H |
| Reflect Barrier (Smash 4 side special, a separate wall that reflects) | Smash 4 | MISSING | approximate side special; the Smash 4 reflector is wired only for Mario's Cape and Fox (`sm4sh_game.c` SHIELD_ON hook) | M |
| Warp: direction, intangible window, helpless after | Ultimate | IMPLEMENTED | claims ult.palutena.warp, warp-air-start, warp-air-stick; sp_palutena_warpdir, _air, _ledge | H |
| Warp | Smash 4 | MISSING | up special not in kApproxSpecials (palutena 0xb) | H |
| Counter (x1.3 on melee) | Ultimate | IMPLEMENTED | claims ult.palutena.counter-hit, counter-air-fall; sp_palutena_counter, _ctrsmash; the grab case differs (divergence ult.palutena.w42f-counter-grab) | M |
| Reflect Barrier as part of the down special (reflects projectiles at x1.4) | Ultimate | PARTIAL | the body reflector's size is modelled (claim ult.hit.reflector-body); no scenario reflects a projectile | M |
| Counter | Smash 4 | MISSING | not in the counter table (`sm4sh_msc_sys_s4l.c` kCounter): the approximate status cannot take a hit | M |
| Smash 4 custom specials | Smash 4 | N/A | customs are off in normal play | L |

Sources: https://www.ssbwiki.com/Palutena_(SSB4), https://www.ssbwiki.com/Palutena_(SSBU)
