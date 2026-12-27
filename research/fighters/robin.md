# Robin — mechanics brief

> **Tier 4 (DESIGN §3): unverified, summarised from community wikis.** Claims to check against the
> game files and traces at port time, never facts. Frame numbers are approximate.
> Engine ids: `robin` (data/fighters.toml); sm4sh kind `reflet`, ultimate kind `reflet`.

## Smash 4 (target 1.1.7)

### Unique systems

**Weapon durability.** Robin carries five consumables, each with its own counter. A move that
needs a depleted weapon/tome either falls back (sword) or fizzles (tome: a puff of smoke, no
effect). When a counter hits zero Robin discards the object, which drops as a **throwable item**
anyone can pick up and throw (high damage) until it disappears after a few seconds; the weapon
comes back after a recharge timer.

| Resource | Durability | Cost | Recharge (~) | Used by |
|---|---|---|---|---|
| Levin Sword | 8 | 1 per move | 10 s (one wiki page says ~6 s: verify) | smash attacks, aerials |
| Thunder tome | 20 | 1 / 3 / 5 / 8 per tier | 12 s | neutral special |
| Arcfire tome | 6 | 1 per cast | 12 s | side special, jab finisher |
| Elwind tome | 18 | 1 per wind blade (2 per cast → 9 casts) | 8 s | up special, rapid jab |
| Nosferatu tome | 4 | 1 per cast | 40 s | down special |

- **Bronze Sword** is the fallback: tilts, dash attack etc. always use it, and smashes/aerials use
  it while the Levin Sword is recharging (much weaker, no electric effect).
- The rapid jab drains Elwind (~1 point per second of jabbing); with Elwind empty only the Arcfire
  finisher is available.
- Per-weapon state (count, recharge timer, the dropped item) is fighter state; it resets on
  stock loss (verify). No HUD display in SSB4.

### Specials

#### Neutral — Thunder (charge tiers)
Hold to charge; release fires the current tier. Tiers by charge time (~): Thunder (instant, cost 1,
~4.5%), Elthunder (~0.5 s, cost 3, ~10.5%, a faster mid-range bolt reaching ~3/4 of FD),
Arcthunder (~2 s, cost 5, an orb that bursts into an X-shaped multi-hit trap ~3%+1%×n+1%),
Thoron (~3.5 s, cost 8, a long fast piercing multi-hit beam ~2.6% per hit). Charge can be stored
by shielding or rolling (air: air dodge / double jump cancels). Being hit while charging loses the
stored charge. In SSB4 Thoron can be extended by holding. Open question: what happens when the
tome has fewer points than the tier costs (falls back a tier? breaks early?) — read the script.

#### Side — Arcfire
Fireball angled diagonally downward; on contact with ground or a foe it becomes a flame pillar
that multi-hits (~10% total) and traps. Cost 1 of 6.

#### Up — Elwind
Two wind blades fired downward, each propelling Robin up (the second harder); the first can meteor
at point-blank (~5%). Cost 1 per blade. Helpless after; with the tome empty the move does nothing
useful and Robin is helpless.

#### Down — Nosferatu
Short-range command grab (works on grounded and airborne foes, beats shields). Drains ~0.8% per
tick over ~155 frames (max ~15%) and heals Robin by `damage×0.8 + diff×0.02` per tick (diff =
the damage difference; ×1.25 healing if caught from behind). Robin floats until it ends; helpless if
it ends in the air. 4 casts per tome, 40 s recharge.

### Notable normals and throws
- **Jab**: two Bronze Sword hits, then either an Arcfire finisher (costs Arcfire) or a rapid
  Elwind flurry (drains Elwind).
- **Smashes and aerials** use the Levin Sword (electric, much stronger) while it has durability,
  else the Bronze Sword. Each such move costs 1.
- Slowest dash in SSB4: worth checking the run speed param once.

### Final Smash
**Pair Up**: a forward beam; on hit, Chrom and Robin perform a multi-hit cinematic combo.

Sources: https://www.ssbwiki.com/Robin_(SSB4), https://www.ssbwiki.com/Levin_Sword,
https://www.ssbwiki.com/Thunder_(Robin), https://www.ssbwiki.com/Elwind, https://www.ssbwiki.com/Arcfire,
https://www.ssbwiki.com/Nosferatu

## Ultimate (target 13.0.x)

### Changes from Smash 4
- **Durability meter** shown above Robin's damage display for the weapon in use.
- Levin Sword: 8 uses, ~10 s recharge (wiki mentions a reduction per KO: verify). Thunder: 20 /
  12 s, same tier costs. Arcfire: 6 / 12 s. **Elwind: 10 points (5 casts), ~6 s recharge.**
  **Nosferatu: 3 casts, ~30 s recharge.**
- **Levin Sword aerials by input**: aerials done with a smash input (or attack+special) use the
  Levin Sword; tilt-input aerials use the Bronze Sword. This is an input-dependent branch the port
  must carry (the input layer has to tell smash vs tilt in the air).
- Thunder: all tiers charge faster; jump cancels the charge; Arcthunder much stronger (~6% +
  ~2.4%×n + ~8%); Thoron has a fixed ~92 frame duration (no hold extension).
- Arcfire: the fireball travels farther; the pillar has a hurtbox and pops after taking ~10%;
  ~15% total. Jab's Arcfire finisher costs half what it did.
- Elwind blades are angled for directional control. With the tome empty, Elwind gives a small
  upward boost and does **not** leave him helpless.
- Nosferatu: shorter (~80 frames), 2% ticks with intervals depending on player count, heal
  `damage×0.5 + diff×0.028` per tick (max ~25%).

### Final Smash
**Pair Up** with Chrom; per the wiki it also restores all weapon durability on hit (verify).

Sources: https://www.ssbwiki.com/Robin_(SSBU), https://www.ssbwiki.com/Thunder_(Robin),
https://www.ssbwiki.com/Elwind, https://www.ssbwiki.com/Nosferatu

## Verify checklist
- [ ] Use fsmash 8 times: the Levin Sword breaks, drops as an item, the next smash uses the Bronze
      Sword, and the Levin returns after the recharge time.
- [ ] Pick up the dropped sword/tome with another fighter and throw it.
- [ ] Thunder tiers: tap = Thunder, ~0.5 s = Elthunder, ~2 s = Arcthunder, ~3.5 s = Thoron;
      each spends 1/3/5/8 of 20.
- [ ] Store a Thunder charge with shield, then release: same tier fires.
- [ ] Hit Robin while charging: stored charge lost.
- [ ] Spend Thunder down to 2 points then try Arcthunder: note what happens (fallback vs fizzle).
- [ ] Arcfire 6 times: the 7th fizzles until 12 s pass.
- [ ] Elwind: SSB4 9 casts, Ultimate 5; empty tome is helpless in SSB4, a small boost in Ultimate.
- [ ] Nosferatu heals Robin, works on a shielding foe, ends helpless if airborne.
- [ ] Rapid jab drains Elwind; with Elwind empty, jab ends in the Arcfire finisher only.
- [ ] (Ultimate) Smash-input fair uses the Levin Sword, tilt-input fair the Bronze Sword.
- [ ] (Ultimate) Durability meter appears above the damage display.

## Mechanics audit 2026-12
SSBWiki read (Robin (SSBU), including its list of changes from Smash 4), Tier 4; statuses checked against our code on 2026-12-02.

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| All four specials | Smash 4 | MISSING | `reflet` is not in sm4sh_match.c kApproxSpecials, so B does nothing | H |
| Tome durability and recharge | Smash 4 | MISSING | no tome state at all | H |
| Levin Sword on smash attacks and smash-input aerials, Bronze Sword otherwise | Smash 4 | MISSING | the smashes hit with the bronze values and no electric element (divergence sm4sh.reflet.magic: 9.45 against 15.75) | H |
| Thunder charge levels, Thoron; Arcfire; Elwind; Nosferatu heal | Smash 4 | MISSING | follows from the first row | H |
| Thunder, Elthunder, Arcthunder by charge | Ultimate | IMPLEMENTED | ult_article.c (reflet_thunder), n_reflet_thunder_num; claims ult.tome.thunder, ult.tome.spark-rehit; sp_reflet_thunder, _thunder_lv, _thunder_hit | H |
| Thoron (full charge) | Ultimate | MISSING | ult_article.c:3110 says TRON0 / TRON1 / TRON_VANISH are not modelled; exit_special_n_tron_hold is a no-op | M |
| Arcfire (flight, pillar, burst) | Ultimate | IMPLEMENTED | ult_ft_reflet_art.inc; claims ult.reflet.gigafire-*; sp_reflet_fire_hit. Open: no shield events on a shielding target (ult.w53d.robin-shield-events) | H |
| Elwind (two blades, jump) | Ultimate | IMPLEMENTED | n_reflet_hi_jump_speed, ult_article.c; claims ult.reflet.elwind-*; sp_reflet_wind_hit. Open: the air blade's first records (ult.w53d.robin-elwind) | H |
| Nosferatu catch, drain and heal | Ultimate | IMPLEMENTED | ult_catch_special.c (ult_reflet_catch_diff, _drain_box, _drain_rehit), n_reflet_heal_damage; claims ult.reflet.nosferatu-catch, -drain, -heal, -air-capture | H |
| Tomes and sword start full; uses count down | Ultimate | IMPLEMENTED | ult_game.c:2665 sets the five counters from param_private; the lua spends them (sp_reflet_thunder_use8 equal to 800; claim ult.reflet.tome-points-all) | H |
| Empty tome / broken sword come back on a timer (KOs shorten it) | Ultimate | MISSING | the C++ revival rule is not modelled: RESURRECTION_THUNDERSWORD never starts (divergences ult.tome.resurrection, ult.reflet.sword-resurrection) | H |
| Levin Sword vs Bronze Sword choice | Ultimate | PARTIAL | the sword counter exists and the lua reads it, but no recording covers a breaking or swap (specials_audit_sora_robin_byleth.md); the forward and up smash scenarios part from the game at the hit (ult.w53d.robin-fsmash-spot, ult.w53d.robin-usmash), cause not found | H |
| Discarded tome / sword as throwable items | Ultimate | MISSING | FighterSpecializer_Reflet::change_grimoire is a no-op (ult_lua_nat.c); no item is made | L |
| Third jab needs Arcfire points | Ultimate | IMPLEMENTED | claim ult.reflet.jab-tome | L |
| Rapid jab (Elwind) | Ultimate | MISSING | the sim stays in Wait where the game starts ATTACK_100 (ult.w53d.robin-jab-100) | L |
| Final Smash | both | N/A | out of scope (docs/PORTING.md §9.1) | L |

Notes:
- The fetched page says that in Ultimate the Levin Sword is unavailable at the very start of a match (first stock only). Our recordings show the sword counter full at the start (claim ult.reflet.tome-points-all, verified). Check the probe's match setup before treating this as a contradiction; it may be a misreading of the page.
- Leads from the page, not facts: durability Levin 8 / Thunder 20 / Arcfire 6 / Elwind 10 / Nosferatu 3 uses; recharge roughly 10 / 12 / 12 / 6 / 30 s, each shortened per KO. The counters match our params (sword 8, Thunder 20, Elwind 10, Nosferatu 3, Arcfire 6).

Sources: https://www.ssbwiki.com/Robin_(SSBU)
