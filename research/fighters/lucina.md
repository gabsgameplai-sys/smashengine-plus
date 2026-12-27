# Lucina — mechanics brief

> **Tier 4 (DESIGN §3): unverified, summarised from community wikis.** Claims to check against the
> game files and traces at port time, never facts. Frame numbers are approximate.
> Engine ids: `lucina` (data/fighters.toml); sm4sh kind `lucina`, ultimate kind `lucina`.

A clone of Marth (`marth`). In Smash 4 she's a full clone (originally planned as a Marth costume).
Ultimate makes her an *echo fighter* (#21ε). One rule defines her: **no tipper**. Port Marth's
specials, then swap in her hitbox tables.

## Smash 4 (target 1.1.7)

### Unique systems
**Uniform blade damage.** Marth's Falchion has a strong tip (tipper) and a weak base. Lucina's
Parallel Falchion does the **same damage and knockback along the whole blade**, about the average
of Marth's tip and non-tip values. The one exception is her down air, which keeps a sweetspot.
Mechanically there's no special code: her move scripts just set one value per hitbox where
Marth's set two. A port only needs her own scripts read, but **the verify pass should confirm
no tipper logic leaks in from Marth**. In Smash 4 she is also a bit smaller than Marth.

### Specials (shared with Marth: behaviour only, values are hers)

#### Neutral — Shield Breaker
A chargeable forward thrust with very high shield damage. Release early for a quick stab, or hold
for full power. In Smash 4 it can't be angled.

#### Side — Dancing Blade
Up to four slashes, each from another side-B press:
- The first is always neutral.
- The second can be forward or up.
- The third and fourth can be up, forward or down. The down fourth hit is a multi-hit; the up
  fourth launches upward.
- 18 combinations in all. Since Brawl the press timing doesn't matter (each press just needs to
  land in its window).
- In the air, the follow-ups past the first are unavailable if she has too much sideways momentum
  (a Melee-to-Smash 4 rule).
- Smash 4's hitstun makes the string fairly easy to escape.

#### Up — Dolphin Slash
A fast rising slash, intangible on its first frames. The earliest hit is strongest. Helpless
afterwards. Can be slightly angled sideways.

#### Down — Counter
Parries an attack in the counter window and strikes back for a multiple of the countered damage
(about 1.2×, with a minimum; read both from her data, since this is Marth's counter and the
numbers aren't on the page we read). Projectiles trigger it.

### Notable normals and throws
- **Down air:** the one move with a sweetspot (a meteor in its sweetspot window).
- Throws are Marth's.

### Final Smash
**Critical Hit:** a dash. The first fighter hit is caught in a cinematic strike with huge
knockback (instant KO above some percent). Same as Marth's but with her values.

Sources: https://www.ssbwiki.com/Lucina_(SSB4), https://www.ssbwiki.com/Dancing_Blade

## Ultimate (target 13.0.x)

### Changes from Smash 4
- Echo fighter. Now **the same size as Marth**. Mobility is still Marth's: very fast walk, quick
  initial dash, average air speed, low gravity.
- Uniform damage is the same rule, still ~the weighted average of Marth's hitboxes.
- **Shield Breaker** can be angled up or down and does ~1.15× damage against the head
  (head-hurtbox damage).
- **Dancing Blade** has much faster transitions between slashes, and the presses buffer, so all
  hits connect more often. She steps forward less after each slash.
- **Counter:** the counterattack gets frame-1 intangibility.
- **Aerials:** landing lag cut across the board (~7–14 f).

### Final Smash
**Critical Hit:** effectively can't be teched (Ultimate's tech rules changed).

Sources: https://www.ssbwiki.com/Lucina_(SSBU), https://www.ssbwiki.com/Dancing_Blade

## Verify checklist
- [ ] Forward smash with the tip and with the base at the same percent: same damage and launch (with Marth the two differ clearly).
- [ ] Down air sweetspot vs sourspot: this one *does* differ.
- [ ] Each tilt, aerial and smash hit at the tip vs near the hilt: the numbers match everywhere except down air.
- [ ] Dancing Blade: run all four hits with up, forward and down on hits 3 and 4. Each direction plays its own animation.
- [ ] Dancing Blade in the air with strong sideways momentum: only the first slash comes out (Smash 4).
- [ ] Shield Breaker fully charged into a full shield: heavy shield damage, close to a break. (Ultimate) Angle it up and down.
- [ ] Dolphin Slash: intangible start, helpless after, grabs a ledge.
- [ ] Counter a 10% hit: the counterattack does ~1.2×. A projectile triggers it too.
- [ ] (Smash 4) Lucina's model is a little smaller than Marth's. (Ultimate) The same size.
- [ ] Critical Hit catches the first fighter hit into the cinematic.

## Mechanics audit 2026-12
SSBWiki read (Lucina (SSBU), which also compares her with Marth in Smash 4), Tier 4; statuses checked against our code on 2026-12-02.

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| No tipper: one damage along the blade | Smash 4 | IMPLEMENTED | comes from her own scripts; nrm_lucina_* scenarios | H |
| No tipper | Ultimate | IMPLEMENTED | her own scripts; sp_lucina_nrm_* | H |
| Marth's specials with her values | Smash 4 | PARTIAL | traced (tests/sm4sh/sp_lucina_*), specials = "partial"; her sword article is not simulated | H |
| Marth's specials with her values | Ultimate | IMPLEMENTED | interpreter; specials_audit_swordsmen.md lists Lucina verified (ground, air, Dancing Blade variants, ledge, shield) | H |
| Counter (about 1.2x) | Smash 4 | IMPLEMENTED | sm4sh_msc_sys_s4l.c counter rules for Marth / Lucina / Roy; sp_lucina_lw_* | M |
| Counter | Ultimate | IMPLEMENTED | claim ult.counter.hit; sp_lucina_counter, _counter_early, _ctr_ftilt | M |
| Counter against a projectile | Ultimate | PARTIAL | no recording (specials_audit_swordsmen.md, "not covered") | L |
| Size: smaller than Marth in Smash 4, the same in Ultimate | both | IMPLEMENTED | read from her own model and hurtbox data | L |
| Final Smash | both | N/A | out of scope (docs/PORTING.md §9.1) | L |

Sources: https://www.ssbwiki.com/Lucina_(SSBU)
