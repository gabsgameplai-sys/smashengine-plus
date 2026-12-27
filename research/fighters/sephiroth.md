# Sephiroth (Ultimate) — mechanics brief

> **Tier 4** (DESIGN §3): community sources, unverified against the game. Not a claims.toml entry. Frame numbers are approximate; exact values come from the game files at port time. Engine kind: `edge` (data/fighters.toml). Written 2026-10-04.

## At a glance

Light, fast swordsman with the second-longest reach in the game (only Min Min's arms reach further). Two things set him apart for porting:
a **comeback transformation** (Winged Form) whose start depends on the stock difference and whose end is a
points budget spent by attacking and KOing, and a **charge-only neutral special** that can't be stored and
fires itself at full charge. His down special is a counter that adds the countered hit's damage to its own,
up to a cap that breaks it.

## Unique systems

### Winged Form ("One-Winged Angel")

- **Starts** when his damage passes a threshold set by the stock (or score) difference, capped at ±2, and
  by how far ahead or behind the opponent is on percent. Roughly 80–100% at even stocks (about 90% is
  typical), 40–90% one stock behind, 30–80% two behind, 85–105% one ahead, 90–110% two ahead. The wiki
  gives a formula of the form `90 − 0.2·(100 − diff)` for one even-stocks range; get the real table from the
  game files. In Stamina it starts at 35% or less of starting HP.
- **Lasts** while a points budget holds out. The budget it gets on activation depends on the stock difference
  (from two behind to two ahead: 110, 100, 90, 65, 50). Hitting spends 0.3 × damage dealt (0.15 × with more
  than one opponent). A KO spends 50 and re-bases on the new stock difference. The sources don't say whether
  it also drains over time. Check that at port time.
- **Gives**: ×1.3 damage on all attacks (not items, not the Final Smash); a third jump; dash ×1.2
  (1.92 → 2.304), run ×1.25 (1.86 → 2.325), air speed ×1.2 (0.95 → 1.14); **damage-based armor (20%)** on
  all three smash attacks (f-smash about f10–23, u-smash about f14–22, d-smash about f10–20).
- **Once per stock.** When the budget runs out he loses the wing and can't get it back until he is KO'd.
- Port note: this is per-fighter state that reads match-level data (the opponent's stocks and percent). The
  threshold has to be evaluated every frame against the live stock/score difference.

Sources: https://ssbwiki.com/Winged_Form ·
https://www.ssbwiki.com/Sephiroth_(SSBU) ·
https://ultimateframedata.com/sephiroth

## Specials

### Neutral B — Flare / Megaflare / Gigaflare
- Charged in place, and the **charge can't be stored**. Shield or jump cancels it during the Flare and
  Megaflare stages, which just ends the move. At full charge it fires on its own.
- Release early for **Flare**: a slow, large fireball that travels about two-thirds of FD and explodes on
  contact or at its maximum range (about 13.5% total). Hold it about **31 frames** for **Megaflare**: faster,
  about half Flare's distance, a bigger multi-hit blast. Hold it to full charge (the hitbox comes out around
  **f130**) for **Gigaflare**: a short-range projectile that detonates after about a second into a huge
  explosion (about 22% total; it reaches nearly half of FD and KOs very early near the ledge).
- Usable in the air. Gigaflare's charge outlasts a fall from the top of his double jump, but it still fires
  if he hasn't landed.
- The projectiles can be **reflected and absorbed**. The **explosions are not projectiles**, and
  Gigaflare's can't be absorbed.

### Side B — Shadow Flare
- A short surge (about 1.5–4.5% depending on charge) that **attaches 1–3 dark orbs** to the opponent it
  hits. Charging adds orbs and range, and an opponent can carry at most **5**.
- The orbs circle the victim for about 4–7.5 s, then home in and explode (about 6.5–7% each). This is a
  delayed hitbox that follows the target, so it needs an article that tracks a fighter.
- Startup about f16–42 depending on charge, then about f8–14 after release.

### Up B — Blade Dash / Octaslash
- **Tap**: Blade Dash. One aimed lunge (about 7%), hitbox about f25, short distance, snaps to ledges easily.
- **Hold about 18 frames or more**: Octaslash. A longer lunge followed by eight slashes (about 2.3% × 7,
  then 7%), first hit about f36.
- Aimable with the stick. He is helpless afterwards. 11.0.0 changed the lunge's listed angle (73° → 107°)
  without changing the effective path.

### Down B — Scintilla
- A **frontal-only** counter, detection about f7–27, intangible about f1–11 after a successful counter. It
  doesn't reflect projectiles.
- It **attacks whether or not it counters**: with nothing countered, a weak multi-hit barrier (about 1%
  each).
- When it counters, the incoming hit's damage is **added** to the follow-up (multi-hits about 2–4%, final
  hit about 6.5–18%).
- **Cap: 25%.** A countered hit stronger than that breaks the barrier: the damage is negated but Sephiroth
  staggers.
- 11.0.0 made the final hit's hitbox bigger.

## Notable normals and throws

- Every Masamune move has a **sweetspot**. On stabs (u-tilt, d-smash, fair, dair) it is the blade tip; on
  slashes (f-tilt, f-smash, u-smash, bair, uair) it is the upper-middle of the blade.
- **U-tilt** (about f10) reaches through Battlefield's top platform, with arm and upper-body intangibility
  about f13–15. **D-tilt** is his fastest tilt and lowers his hurtbox a lot.
- **Dair (Hell's Gate)**: stall-then-fall that meteors, with a landing hitbox on landing frame 1.
- Smash attacks are slow (about f21–24) and get armor only in Winged Form (above).
- Throws: d-throw combos into aerials. B-throw sets up a bair KO confirm (around 50%). F-throw sends at a
  semi-spike angle.

## Final Smash — Supernova

A rising slash; anyone it hits goes into a cinematic as Safer∙Sephiroth (up to 3 opponents), about 7 + 10 + 15%.
Each victim also gets a **random status**: shield break, slow, reversed controls, sleep or darkness.
Porting needs that random status roll from the shared RNG.

## Version notes

- 11.0.0: Blade Dash angle value changed; Scintilla's last hit enlarged; a Shadow Flare visual bug fixed.
  Read the numbers from the game files of the version we import (13.0.2, ult.version).

## Verify checklist

1. At even stocks against a 0% opponent, note the % at which the wing appears (expected about 80–90%).
2. Repeat one stock down, then one stock up, and compare the thresholds.
3. In Winged Form: a third jump; dash and air speed visibly faster.
4. In Winged Form, hit him with an attack of 20% or less during f-smash startup: he keeps going. Over 20%:
   the armor breaks.
5. Hit a lot while winged and see the wing go. Then confirm it doesn't return before the next KO.
6. Flare: tap fires a slow ball, hold about half a second for Megaflare, and full charge fires Gigaflare on its
   own (no storing). Shield during Megaflare charge cancels it.
7. Reflect a Flare with Fox's reflector, then confirm the explosion itself can't be reflected.
8. Shadow Flare: charged, it attaches 3 orbs. Stack 5 or more with repeated uses: the count caps at 5, and
   the orbs home in after a few seconds.
9. Up B: a tap gives one lunge; holding gives Octaslash (8 hits). Helpless after both.
10. Scintilla with no attack: it still swings. Countering a 10% move gives a much stronger follow-up.
    Countering a hit over 25%: the barrier breaks and he staggers.
11. Scintilla from behind: no counter.
12. Dair: meteor on the stall hit, plus the landing hitbox.
13. Supernova: each victim gets one of the five statuses after the cinematic.

## Sources

- https://www.ssbwiki.com/Sephiroth_(SSBU)
- https://ssbwiki.com/Winged_Form
- https://www.ssbwiki.com/Gigaflare
- https://ultimateframedata.com/sephiroth

## Mechanics audit 2026-12

(SSBWiki's Sephiroth (SSBU) page fetched; Tier 4 leads; statuses checked against our code on 2026-12-02. Smash 4: N/A, Sephiroth is Ultimate only.)

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| One-Winged Angel trigger (damage against a threshold moved by the stock / damage standing, once per stock) | Ultimate | IMPLEMENTED | `ult_edge_owa.c` (claim ult.edge.owa-activate, fitted; scenarios sp_edge_owa_fx, sp_edge_owa_move) | H |
| One-Winged Angel end (the "timer": a point filled by damage he deals, drained by damage he takes, +50 per KO) | Ultimate | PARTIAL | `ult_edge_owa.c` deactivate point (claim ult.edge.owa-deactivate, unverified); the KO term is not modelled (no KO credit in the sim) | H |
| Form boosts: 1.3x power, extra jump, light-weight stat table | Ultimate | IMPLEMENTED | `ult_edge_owa_power` (claim ult.edge.owa-power, verified), owa-light-weight, owa-jump | H |
| Smash attacks' damage-based armour (about 20%) in the form | Ultimate | IMPLEMENTED | PB-ARMOR-U: the smash scripts' DAMAGE_POWER 20 (claims ult.armor.*; the scripts carry it whatever the form); not recorded | M |
| Form under stamina, teams, handicap, the last 20% of a timed match, Sudden Death | Ultimate | PARTIAL | not modelled (divergence ult.edge.owa-rules); the sim has none of those rules yet | L |
| Flare / Megaflare / Gigaflare charge levels | Ultimate | IMPLEMENTED | interpreted; claims ult.edge.fire-flight, -fire-life; sp_edge_flare_charge verified | H |
| Shadow Flare: one orb orbits the target, then strikes | Ultimate | IMPLEMENTED | `ult_ft_edge_art.inc` (claims ult.edge.flaredummy, -flare2, -flare1-speed; sp_edge_scin_hit) | H |
| Shadow Flare: orbs per charge, up to 5 on one target, the timer extended by re-hits, reflect / absorb of an orb | Ultimate | PARTIAL | a second dummy and the POWER growth on a second hit are not modelled (claim ult.edge.flaredummy notes) | M |
| Blade Dash direction (the stick picks the angle) | Ultimate | PARTIAL | the decided direction always reads straight up (claim ult.edge.wing-dir, `ult_lua.c`); the neutral-stick rush is verified (sp_edge_wing) | H |
| Octaslash (held up special) | Ultimate | PARTIAL | the game's statuses run on the interpreter, but no held recording exists and the direction above is fixed | M |
| Scintilla counter: barrier, damage-scaled burst, attacker slowed | Ultimate | IMPLEMENTED | claims ult.edge.scintilla-counter, -flash-hit, -flash-stop, -counter-slow; sp_edge_ctr_d verified to 380 | H |
| Scintilla barrier breaks past 25% absorbed; front-only coverage | Ultimate | PARTIAL | the break path is the game's code but unrecorded; the barrier capsule is tested as a sphere at its middle (claim ult.edge.scintilla-counter) | L |
| Forward air wall cling (up to 3 stabs) | Ultimate | PARTIAL | claim ult.edge.fair-wall (partial): the blade line is fitted, ledge corners / platform sides untested (divergence ult.edge.fair-wall-rays) | L |
| Down smash pierces the floor (bigger, stronger) | Ultimate | IMPLEMENTED | `ult_game.c` attack_lw4_ray_check (claim ult.edge.lw4-floor) | M |

Notes: several of our claims and audit rows call Shadow Flare's orbs "Octaslash's flame" and list it as the side
special. The weapons (edge_flare1 / flaredummy / flare2) are Shadow Flare's, and Octaslash is the held up special.
The wiki puts the even-score trigger at about 90%. The param base is 80, plus the score term, so the two agree only
through that term. The trigger is fitted from recordings, so leave it as is.

Sources: https://www.ssbwiki.com/Sephiroth_(SSBU)
