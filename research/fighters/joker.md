# Joker (Ultimate) — mechanics brief

> **Tier 4** (DESIGN §3): community sources, unverified against the game. Not a claims.toml entry. Frame numbers are approximate; exact values come from the game files at port time. Engine kind: `jack` (data/fighters.toml). Written 2026-10-04.

## At a glance

Fast, light-ish rushdown (weight ~93, jumpsquat 3) with a **comeback resource**: the Rebellion Gauge.
When it fills, the Persona **Arsène** appears for a fixed time; every special is replaced by a stronger
version and most normals gain damage/knockback. Porting needs: a per-fighter gauge with match-context
multipliers (stock deficit, player count, teams), a timed buff state that drains faster when hit, a second
set of specials, and a counter/reflector pair keyed on that state.

## Unique systems

### Rebellion Gauge (fill)
- Out of 100 units (inferred: ~77% damage taken at 1.3× fills it).
- **Passive:** ~0.00925 units/frame (~3 minutes from empty on its own).
- **Taking damage:** 1.3 × damage received.
- **Comeback multiplier** on the damage fill: ×1.625 when one stock behind, ×1.95 when two or more behind.
- **Player count** also scales the fill (the wiki has a 2–8 player table; read it from param at port time).
- **Rebel's Guard** (down B without Arsène): absorbed damage fills m × 0.4 × 6.7368 × damage
  (m = the stock/player multiplier); in 1v1, guarding ~28.6% fills it outright.
- **Teams:** a teammate taking damage fills it (less than Joker taking it); a teammate's KO adds 4 units.
- **On KO** Joker respawns with 20 units (25 if two stocks behind, 30 if three or more; player-count scaled).
- Home-Run Contest: starts full and never drains (mode-specific, low priority).

### Arsène (the buffed state)
- Summoned automatically when the gauge is full; the summon animation is intangible.
- Lasts **1800 frames (30 s)**; the gauge then drains as a timer.
- Each hit taken removes **16 × damage frames** in 2–3 player matches (15% → 240 frames). The multiplier
  drops with more players (10.2× at 4 … 6.3× at 8). It was 12× before 7.0.0.
- When the timer ends Arsène leaves; Joker is invincible during the dismissal.
- While present: more damage and knockback on all attacks **except** throws, pummels and getup/ledge attacks;
  many normals gain an extra Arsène hitbox (the blue slashes; move damage is often listed "Joker% / Arsène%");
  down air's Arsène hitbox meteors; all four specials change (below).
- Fixed in 12.0.0: character-swap tricks (Pokémon Trainer, later Pyra/Mythra) used to boost the gauge.

Sources: https://www.ssbwiki.com/Rebellion_Gauge , https://www.ssbwiki.com/Joker_(SSBU)

## Specials

### Neutral B — Gun / Gun Special
- Fires repeatedly while B is held. Damage falls off with distance (~5 / 3 / 1% close/mid/far; the far
  band has no knockback).
- Tilting horizontally during the volley makes him **dodge-step** between shots.
- Air: fires forward; holding up spins and fires in a circle; holding down fires below in a corkscrew
  (stalls his fall; its range was cut hard in 7.0.0).
- Firing during a grounded jump uses its own damage table (~3–0.8%).
- **Gun Special (Arsène):** three bullets per shot (two for the downward air version); first bullet ~6%.

### Side B — Eiha / Eigaon
- **Eiha:** small projectile travelling diagonally down; on hit applies a **curse** that deals damage over
  time (~11% total). Joker hovers slightly on each use (an air stall). Ending lag up in 11.0.0.
- **Eigaon (Arsène):** faster, farther, multi-hit with an area burst on contact (~17% total), more curse
  damage, ~10 more frames of ending lag. 3.1.0: hits 2–4 send backwards so the hits link.

### Up B — Grappling Hook / Wings of Rebellion
- **Grappling Hook:** tether fired up-diagonally; grabs ledges (tether recovery). On the ground it can
  **grab** an opponent (but shields stop it), pulling them in and launching them above him (~11%); in the
  air it's a ~5% hit with low vertical knockback.
- **Wings of Rebellion (Arsène):** non-damaging winged flight like Pit's up B with far more height;
  intangible frames ~1–25 grounded / ~3–25 aerial; no hitbox; ends helpless.

### Down B — Rebel's Guard / Tetrakarn / Makarakarn
- **Rebel's Guard:** guard stance (startup ~4f), held at least ~1.5 s; Joker still takes hits but at ×0.4
  damage without flinching, and each absorbed hit fills the gauge strongly. Ends with a weak backhand
  swipe (~2.4%). It is not a counter.
- **With Arsène the same input is a counter plus reflector:**
  - **Tetrakarn** (melee): counterattack at ×1.6 the incoming damage, minimum ~12%; a huge hitbox around
    him; the fastest counter startup and lowest ending lag in the game.
  - **Makarakarn** (projectiles): reflects at ×1.6 damage and ×1.9 speed.
  - Which one fires depends on what touches him (verify that both are live in one window).

Sources: https://www.ssbwiki.com/Joker_(SSBU) , https://www.ssbwiki.com/Gun_(Joker) , https://www.ssbwiki.com/Rebel%27s_Guard

## Notable normals and throws
- Jab: three hits from frame ~8; the first two can jab-lock.
- Forward tilt: two hits, angleable. Down tilt: long baseball slide with no weaker late hit and a low
  hurtbox that slips under mid attacks and projectiles.
- Forward smash: lunging knife stab with poor reach. Up smash: he crouches to half height while charging.
- Back air: frame ~7, the only aerial that auto-cancels from a short hop. Up air: looping hits on the
  autolink angle. Down air: stomp; with Arsène his hitbox meteors.
- Grab: among the best grab frame data in the game. Throws ignore Arsène's buff.

Sources: https://www.ssbwiki.com/Joker_(SSBU) , https://ultimateframedata.com/joker

## Final Smash
**All-Out Attack**: a trapping lunge, then a Phantom Thieves cinematic (~33.6%); an opponent at 100% or
more after the cinematic is KO'd outright. Ending lag cut by 10 frames in 13.0.0.

## Version notes
- 7.0.0: Arsène time lost per damage 12× → 16×; downward air gun range cut.
- 11.0.0: Eiha's and Rebel's Guard's ending lag up.
- 12.0.0: character-swap gauge exploit fixed.
- 13.0.0: Final Smash ending lag down.

## Verify checklist
1. Take ~77% in a 1v1 at equal stocks: Arsène appears at that moment (1.3× fill).
2. Same test one stock behind: Arsène appears sooner (≈ 47%).
3. Idle with an empty gauge: roughly 3 minutes to fill passively.
4. Hold Rebel's Guard and get hit: ×0.4 damage, no flinch, the gauge jumps (~29% guarded fills it).
5. Arsène lasts 30 s untouched; taking 15% shortens it by ~4 s.
6. The summon and dismissal animations are intangible.
7. Gun: shots weaken with distance; stick left/right dodges between shots; the air up/down variants.
8. Eiha's curse keeps ticking damage after the hit; Eigaon multi-hits and is laggier.
9. Grounded Grappling Hook grabs a standing opponent but is stopped by a shield; the tether grabs ledges.
10. Wings of Rebellion: big rise, intangible early, no hitbox, helpless after.
11. With Arsène, down B counters a punch (×1.6, ≥12%) and reflects a laser (faster, ×1.6).
12. Arsène's down air meteors; without him it doesn't.
13. Throws deal the same damage with and without Arsène.
14. A KO'd Joker respawns with 20 units in the gauge.

## Sources
- https://www.ssbwiki.com/Joker_(SSBU)
- https://www.ssbwiki.com/Rebellion_Gauge
- https://ultimateframedata.com/joker

## Mechanics audit 2026-12
(SSBWiki Joker (SSBU) and Rebellion Gauge pages fetched 2026-12-02; Tier 4; statuses checked against our code on 2026-12-02. Ultimate only, Joker is not in Smash 4.)

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Rebellion Gauge: passive fill (0.00925 a frame while Arsene is away), summon at 100 | Ultimate | IMPLEMENTED | `ult_ft_jack.c` ult_jack_frame / rebel_add / summon_dispatch (lifted FighterSpecializer_Jack::add_rebel_gauge, check_doyle_summon_dispatch); claims ult.jack.rebel-gauge, ult.jack.summon-status; sp_jack_arsene_appear | H |
| Rebellion Gauge: fill from damage taken (1.3x the percent) and from Rebel's Guard (0.4 x 6.7368 x damage) | Ultimate | MISSING | `ult_ft_jack.c` header: rebel_gauge_damage_rate / _add are not read; the recordings force the fill with ULT_REBEL_FILL (tests only, claim ult.jack.rebel-fill). In live play Arsene comes only after ~10800 quiet ticks | H |
| Rebellion Gauge: the losing boost (x1.625 one stock behind, x1.95 two or more) and the player-count table | Ultimate | MISSING | no stock or player-count term anywhere in `ult_ft_jack.c`; depends on the damage fill above | M |
| Rebellion Gauge: team fills (0.2x a teammate's damage, 4 per ally KO) | Ultimate | MISSING | as above | L |
| Rebellion Gauge after a KO (20 units, more when behind) | Ultimate | MISSING | the gauge float is not reset or set on rebirth in our code; whether the game's lua calls add_rebel_gauge there was not checked | M |
| Arsene's duration: 1800 frames, minus 16x (2-3 fighters; 10.2 .. 6.3 for more) the percent Joker takes; dismissal | Ultimate | IMPLEMENTED | `ult_ft_jack_art.inc` dy_act / dy_late; claim ult.jack.doyle-damage; sp_jack_arsene_end, sp_jack_arsene_hit | H |
| Arsene's drain paused in stuns, sleep, barrels, cutscene Final Smashes | Ultimate | PARTIAL | the life stands still in the fighter's hit stop during a special's stance only; the other pauses are not modelled | L |
| Summon / dismissal intangibility | Ultimate | IMPLEMENTED | `ult_ft_jack.c` (summon_dispatch_xlu_frame), claim ult.jack.summon-status | M |
| Arsene joining normals (extra boxes, meteor down air) | Ultimate | PARTIAL | the fighter's boxes with Arsene's added; two boxes in one hit (ult.hit.two-groups) and the air follow differ (specials_audit_joker_hero.md: sp_jack_arsene_normals, _smash, _air partial) | H |
| Gun Special (neutral with Arsene) | Ultimate | PARTIAL | sp_jack_arsene_gun equal to 571, the launch after it open (claim ult.jack.doyle-customize) | M |
| Eigaon (side with Arsene) | Ultimate | PARTIAL | the fighter equal to the fire2 article; Arsene's own fire2 script open (specials_audit_joker_hero.md) | M |
| Wings of Rebellion (up with Arsene) | Ultimate | PARTIAL | the fighter equals the game (claim ult.jack.doyle-hi2); the wing article is not modelled | M |
| Tetrakarn / Makarakarn (down with Arsene): counter x1.6 (min 12), reflect x1.6 | Ultimate | IMPLEMENTED | `ult_ft_jack.c` ult_jack_guard / ult_jack_reflecting, `ult_hit.c`, `ult_ft_fox.c`; claims ult.jack.guard-counter, -guard-reflect, -guard-end | M |
| Rebel's Guard (no Arsene): held guard, reduced damage, no reaction, the swipe | Ultimate | IMPLEMENTED | interpreter; sp_jack_guard, sp_jack_ground whole. The air start's first gravity step is open (claim ult.jack.guard-air-start) | M |
| Grappling Hook: ground grab and pull, air hit, ledge tether | Ultimate | PARTIAL | the fighter verified (sp_jack_up_hit, sp_jack_tether via `ult_cliff.c` lasso hang); the rope article jack_wirerope is not modelled (divergence ult.jack.wirerope), so the air hook's boxes on the rope differ (sp_jack_air 1006 .. 1009) | H |
| Grappling Hook hooking a wall (hang on the wall) | Ultimate | N/A | the game's hook only finds ledges (or a fighter to pull to): fired beside Yoshi's Story's wall 45 under the ledge it catches the ledge (sp_jack_hook_wall, claim ult.wall.no-wall-tether); the stand-in's reach from that far is short (divergence ult.tether.long-reach). His wall jump is the common one (ult_wall.c) | L |
| Gun as an indirect attack (passes Link's / Hero's shield, not reflectable) | Ultimate | PARTIAL | the shots are the fighter's boxes, which no reflector turns; the shield-item interaction was not checked | L |
| All-Out Attack | Ultimate | N/A | Final Smash (PORTING §9.1) | L |

Notes: the wiki's Rebellion Gauge page gives both 1800 and 108000 frames for Arsene's time; the game's param_private doyle_frame (1800) and the traces agree on 1800.
The brief for this audit mentioned the gauge filling from damage dealt: the wiki lists only damage taken (and team events), so damage dealt is not a source.

Sources: https://www.ssbwiki.com/Joker_(SSBU), https://www.ssbwiki.com/Rebellion_Gauge
