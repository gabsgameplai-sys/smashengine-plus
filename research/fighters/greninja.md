# Greninja — mechanics brief

> **Tier 4 (DESIGN §3): unverified, summarised from community wikis.** Claims to check against the
> game files and traces at port time, never facts. Frame numbers are approximate.
> Engine ids: `greninja` (data/fighters.toml); sm4sh kind `gekkouga`, ultimate kind `gekkouga`.

## Smash 4 (target 1.1.7)

### Unique systems
- No meter or stance. Movement extras: **crawl, wall cling, wall jump**. Very mobile (high walk/dash,
  2nd-highest jump in Smash 4), on the light side (weight ~94).
- Two specials leave him *not* helpless (Water Shuriken's air stall, Shadow Sneak) and Hydro Pump
  gives two separately aimed bursts, so his recovery is a chain of several states. The porting work
  is mostly in the specials' state machines, not in data.

### Specials
#### Neutral — Water Shuriken
- Hold to charge; the shuriken grows, slows down and gains damage as it charges. Uncharged: a small,
  fast single hit (~3%). Charged: a large slow multi-hit that drags the target and ends with a
  launching hit (sources give different totals; take damage from the files).
- **Charge cannot be stored** (no shield or jump cancel that keeps the charge, unlike Samus).
- Air: the first use per airtime gives a small upward lift (fall break); landing resets it.
- Water, not energy: SSBWiki says PSI Magnet-style absorbers don't take it. Assumed reflectable like
  any projectile (check).
- Customs (Smash 4 only): Stagnant Shuriken (stays in place, always multi-hit), Shifting Shuriken
  (tap = upward launcher, hold = piercing shot that pulls toward Greninja).

#### Side — Shadow Sneak
- Hold to send a **shadow along the ground**; a longer hold sends it farther. On release Greninja
  teleports to the shadow and kicks: forward kick ~10% (handspring in Smash 4), or hold the stick
  **backward** for a back kick ~12% with more knockback. The game can override the input and pick
  whichever kick would hit an opponent near the shadow.
- While charging he can walk, jump and taunt but not dash, attack, shield or grab. SSBWiki says it is
  the only special that can be used while shielding (check what that means in state terms).
- Stops at ledges (never teleports past the edge). On slopes it uses the shadow's x at Greninja's
  current y, which can leave him airborne.
- Not helpless afterward and reusable in the air (the wiki is vague on how often in Smash 4; check).
- Getting hit while charging removes the shadow and cancels the move.
- 1.0.4 removed a glitch that let the move cancel landing lag.
- Customs: Shadow Strike (slower, farther, stronger), Shadow Dash (instant teleport, fixed ~75% of
  the maximum distance).

#### Up — Hydro Pump
- Two water bursts. Each burst's direction is the stick direction at that moment, and Greninja is
  propelled opposite to the jet. The water pushes opponents (slight damage, no flinch); that's the
  gimp tool.
- Helpless after both bursts. Hitting a wall during it makes him tumble and loses his jumps, Shadow
  Sneak and Hydro Pump until he lands, but he can still wall cling and wall jump.
- 1.1.5 fixed odd "headbonk" angles when bursting into a ceiling.
- Customs: High-Capacity Pump (slower, more control, no damage), Single-Shot Pump (one big burst).

#### Down — Substitute
- Counter: if hit during the window (~f8–29), Greninja vanishes, leaving a log or doll, and reappears
  with a flying kick. **The stick picks one of 8 directions** after the counter triggers.
- Smash 4 deals **fixed damage per direction** (~14% vertical, ~13% diagonal, ~11% horizontal), not a
  multiplier. The downward kick is a very strong meteor smash (self-destruct risk offstage).
- No intangibility during the kick in Smash 4, so the attacker can dodge or trade.
- Customs: Exploding Attack (not a counter), Substitute Ambush (longer, more damage).

### Notable normals and throws
- Jab: three hits (~2/1.6/3.5%) that can cancel into f-tilt/d-tilt/f-smash. Mashing goes into a
  rapid-hit chop loop with a water-blast finisher.
- The smash attacks use water blades. Up smash hits twice (stab, then a rising slash); down smash hits
  both sides (semi-spike). Aerials: f-air is a water-katana slash, n-air an exploding water bubble,
  b-air a three-kick multi-hit, u-air a corkscrew drag-down, d-air a stall-then-fall meteor.
- 1.1.0 lowered down throw's ending lag (combo throw).

### Final Smash
Secret Ninja Attack: Mat Block launches the target upward, then a cinematic of slashes and a downward
finisher. Hit check at the start; the rest is a cutscene.

Sources: https://www.ssbwiki.com/Greninja_(SSB4), https://www.ssbwiki.com/Water_Shuriken,
https://www.ssbwiki.com/Shadow_Sneak, https://www.ssbwiki.com/Hydro_Pump, https://www.ssbwiki.com/Substitute

## Ultimate (target 13.0.x)

### Changes from Smash 4
- Attributes: faster walk, dash and air speed; **lighter** (~88).
- Water Shuriken: the full charge travels faster and farther; the uncharged one lost knockback
  growth. 3.0.0 reduced its shield damage.
- Shadow Sneak: faster shadow, usable **multiple times in the air**, less air stall. The forward
  variant is now a crescent kick at a lower angle (~36° vs ~48°).
- Hydro Pump: the water pushes less and has smaller hitboxes; can be ledge-cancelled. 2.0.0 removed
  an instant endlag cancel on moving platforms.
- Substitute: larger window (~f8–34), **intangible during the counterattack**, slows the attacker
  (the generic counter slow-motion), weaker knockback per direction, more lag on whiff.
- Normals: new d-tilt (hand sweep, less lag); d-smash much faster (~f11 vs ~f16); dash attack a
  better combo starter; all aerial landing lag down ~4–6 frames; u-air's last hit uses autolink.
- No customs.

### Final Smash
Secret Ninja Attack, now as Ash-Greninja during the sequence; the finisher's knockback growth is lower.

Sources: https://www.ssbwiki.com/Greninja_(SSBU)

## Verify checklist
- [ ] Crawl, wall cling and wall jump all work (both games).
- [ ] Water Shuriken: tap = small fast single hit; full charge = big slow multi-hit drag ending in a launch.
- [ ] Shielding or jumping while charging Water Shuriken does **not** store the charge.
- [ ] Air Water Shuriken lifts him only on the first use per airtime; resets on landing.
- [ ] Shadow Sneak: shadow distance grows with the hold; stick back = back kick; stops at the ledge.
- [ ] Getting hit during the Shadow Sneak charge cancels it and removes the shadow.
- [ ] Shadow Sneak in the air leaves him actionable (not helpless); repeatable in the air (Ultimate).
- [ ] Hydro Pump: two bursts, each aimed by the stick; helpless after; the jets push foes.
- [ ] Hydro Pump into a wall: tumble, no Shadow Sneak/Hydro Pump until landing, wall cling still works.
- [ ] Substitute: counter in all 8 directions; down = meteor. (Smash 4) fixed damage per direction.
- [ ] (Ultimate) The Substitute kick is intangible and the counter slow-motion plays.
- [ ] Mashing jab goes into the rapid chop loop and ends with the water finisher.
- [ ] (Ultimate) Down smash comes out much faster than Smash 4's.

## Mechanics audit 2026-12
SSBWiki pages fetched 2026-12-02 (summaries only, Tier 4); statuses checked against our code on 2026-12-02.

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Water Shuriken: charge scales size, damage, speed and life; full charge multi-hit | Ultimate | IMPLEMENTED | `ult_article.c` shuriken (charge ratio blend, MAX_SHOT); claims ult.gekkouga.shuriken-*, max-shuriken; sp_gekkouga_art, _half, _charge | H |
| Water Shuriken | Smash 4 | PARTIAL | kSimpleWeapons "shuriken": one approximate straight projectile, no charge scaling or multi-hit | H |
| Shadow Sneak: charge sets the distance, release reappears, the kick chosen by the stick, slow walk while held | Ultimate | IMPLEMENTED | interpreter; claims ult.gekkouga.hold-walk, hold-start, shadow-effect, sneak-air-end; open: divergences ult.gekkouga.hold-brake-rate, air-sneak-gravity | H |
| Shadow Sneak | Smash 4 | PARTIAL | approximate side special (guessed natives) | H |
| Substitute: counter, the kick's direction from the stick (eight ways) | Ultimate | IMPLEMENTED | interpreter; sp_gekkouga_counter equal whole (one direction recorded; the other seven not traced) | M |
| Substitute counter | Smash 4 | MISSING | Greninja is not in the counter table (`sm4sh_msc_sys_s4l.c` kCounter), so the approximate status cannot take a hit | M |
| Hydro Pump: two jets, aimed, push windbox | Ultimate | IMPLEMENTED | water article (claim ult.gekkouga.water); sp_gekkouga_hydro, _hydrodown | H |
| Hydro Pump | Smash 4 | PARTIAL | water article fitted (`sm4sh_match.c` S4ART_WATER; claims sm4sh.gekkouga.water-*); the model lean moves its source (divergence sm4sh.gekkouga.water-lean) | H |
| Wall cling and wall jump | Ultimate | IMPLEMENTED | PB-U-WALLCLING: the lifted cling statuses on `ult_wall.c` (is_attachable, adjust_wall, the flick wall jump, the kinetic types); sp_gekkouga_cling_hold / _jump / _off / _down / _twice equal to the fall into the blast zone (claims ult.wall.*) | L |
| Wall cling | Smash 4 | MISSING | nothing in Smash 4 | L |

Sources: https://www.ssbwiki.com/Greninja_(SSB4), https://www.ssbwiki.com/Greninja_(SSBU)
