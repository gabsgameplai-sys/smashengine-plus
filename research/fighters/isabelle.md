# Isabelle (Ultimate) — mechanics brief

> **Tier 4** (DESIGN §3): community sources, unverified against the game. Not a claims.toml entry. Frame
> numbers are approximate; exact values come from the game files at port time. Engine kind: `shizue`
> (data/fighters.toml; no specials column yet). Written 2026-10-04.

## At a glance

Semi-clone of Villager (Smash 4 newcomer; briefed separately), not an echo: shares Pocket and Balloon Trip
in a lightly altered form, but has her own side B (a **fishing rod command grab / tether**), her own down B
(a **planted Lloid trap** that drags its victim upward), and her own smash attacks and jab. Several normals
(dash attack, fair, bair) are classed as **projectiles** (they can be reflected/pocketed). Light, floaty.

## Unique systems

- **Pocket storage** (shared with Villager): one stored item/projectile, released later with a damage
  multiplier (wiki: 1.9× for released projectiles — check the per-pocketed-kind values at port).
- **Balloon fuel** (Up B): a limited-flight resource per airtime; popping the balloons leaves her helpless;
  after cancelling, the next use before landing has only one balloon.
- **Lloid**: a deployable trap (article) with HP, lifetime and a proximity trigger.
- No meters.

Sources: https://www.ssbwiki.com/Isabelle_(SSBU), https://ultimateframedata.com/isabelle

## Specials

### Neutral B — Pocket
- Startup ~8, total ~50. Invulnerable ~frames 5–23; pockets projectiles/items on ~8–23.
- Pressing again releases the stored thing (pocketed projectiles get a damage boost). Identical to Villager's
  per the wiki; reuse Villager's port.

### Side B — Fishing Rod
- Startup ~21. Casts a bobber: a **hit-grab** (grabs airborne fighters too; blocked by shields; can't catch a
  fighter in a reflect or counter state except Counter Throw, Witch Time and Revenge; passive shields block it).
- **Smash input** casts faster and farther.
- If it misses, the line stays out and can still catch someone as she reels it in (earliest reel ~frame 50).
- Caught opponents are reeled in and thrown in **one of four directions** (forward by default). Damage rises with
  the bobber's speed at the catch (up to ~5.5% spread): best with a smash input at mid-to-long range. Down throw
  makes a hitbox in front that hits bystanders.
- Also **picks up items** and works as a **tether** to ledges.
- Turned around mid-cast, the hook keeps going her original way. Simultaneous grabs resolve by port order.

Sources: https://www.ssbwiki.com/Fishing_Rod

### Up B — Balloon Trip
- Flies with balloons, flapping on each press; slightly less distance than Villager's.
- Attack cancels it; getting the balloons popped leaves her **helpless**; a second use before landing has one
  balloon. Landing lag ~20 during the flight, ~30 from special fall.

### Down B — Lloid Trap
- Startup ~9 to 51 (staged), total ~49 (placing) / 26. Plants Lloid in the ground.
- Triggers when an opponent **walks over it** (proximity active from ~frame 51) or when Isabelle presses down B
  again. Lloid shoots **straight up**, carrying the victim with multiple hits, and explodes at the top.
- Lifetime **10 s**; destroyed after **8%** damage, which makes a small explosion that can hurt Isabelle.
- Glyroid: a precise stick sequence (19-frame window) slides her during the launch animation — a quirk, not
  needed for the port.
- On-screen limit and air behaviour aren't stated on the wiki; check at port.

Sources: https://www.ssbwiki.com/Lloid_Trap, https://ultimateframedata.com/isabelle

## Notable normals and throws

- **Jab**: 3-frame startup, loops into itself (~frame 13); the basis of the "Wobbelle" ledge trap since 4.0.0.
- **Smash attacks** (her own): forward = party popper (17% / 8%, startup ~14), up = do-not-enter sign
  (2% + 12%; the first hit has no hitlag for Isabelle), down = bucket splash (10% / 8%).
- **Dash attack, forward air, back air**: projectile attacks (fair 7/4/2.5, bair 9/5/3).
- **Grab**: a normal grab (~14 startup). Throws ~15–20 startup.

## Final Smash — Dream Town Hall

A trap hit; Tom Nook, Timmy and Tommy build a town hall around the caught opponents, then it explodes for high
damage and knockback.

## Version notes

4.0.0 made her jab able to chain repeatedly (Wobbelle). Other balance patches touched her; check SSBWiki's
version history. Data is 13.0.2.

## Verify checklist

1. Pocket a Fox laser and release it: it comes back stronger.
2. Fishing Rod tilt vs smash input: smash cast goes farther and faster.
3. The rod grabs an airborne opponent; against a shield it's blocked.
4. Reel-in catch: miss the cast, then walk the opponent into the returning line.
5. The four throw directions; down throw's hitbox hits a bystander.
6. Fishing Rod hooks a ledge (tether) and pulls in an item.
7. Balloon Trip: attack cancels; pop the balloons → helpless; a second use before landing has one balloon.
8. Lloid trap triggers when an opponent walks over it and carries them straight up.
9. Press down B again to fire Lloid manually.
10. Lloid disappears after 10 s; 8% of damage destroys it, the explosion can hurt Isabelle.
11. Jab chains into itself repeatedly.
12. Fair/bair/dash attack are reflected by Fox's reflector (projectile type).
13. Up smash first hit doesn't freeze Isabelle (no hitlag on her).

## Sources

- https://www.ssbwiki.com/Isabelle_(SSBU)
- https://www.ssbwiki.com/Fishing_Rod
- https://www.ssbwiki.com/Lloid_Trap
- https://ultimateframedata.com/isabelle

## Mechanics audit 2026-12
(SSBWiki Isabelle (SSBU) page fetched 2026-12-02; Tier 4; statuses checked against our code on 2026-12-02. Ultimate only.)

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Lloid Trap: planted on the floor, launched by a second press, gone after `erase_time` | Ultimate | IMPLEMENTED | `ult_article_tier1.inc` (mrocket, Isabelle's branch); claims ult.shizue.villager-models, -lloid-erase; sp_shizue_down_hit, _down_shield, _down_air whole | H |
| Lloid Trap set off by an opponent stepping on it | Ultimate | MISSING | no touch trigger in the article: READY ends on the shot or the erase only | H |
| Lloid's 8 HP: destroyed by attacks | Ultimate | MISSING | no damage path for the planted trap | M |
| Fishing Rod: cast (smash input farther), miss, auto reel, shield stops it | Ultimate | IMPLEMENTED | claims ult.shizue.rod-place, -rod-events, -rod-shield, -rod-reel-empty, -rod-reel-lag | H |
| Fishing Rod catch, reel-in and four-way throw | Ultimate | PARTIAL | claims ult.shizue.rod-hook, -rod-pull, -rod-throw are fitted; the rope's physics are open (ult.shizue.rod-open) | H |
| Fishing Rod hooking items; tether recovery on a ledge | Ultimate | PARTIAL | no item pickup in Ultimate; the ledge cast is listed whole in data/fighters.toml | L |
| Pocket: catches projectiles and releases them as her own | Ultimate | IMPLEMENTED | claims ult.shizue.pocket-search, ult.murabito.pocket-catch, -pocket-pull, -pocket-takeout, -pocket-whole | H |
| Pocketing items (into her hand) | Ultimate | MISSING | no item pickup | L |
| Balloon Trip: rise on press, cancel with attack (one balloon after), popped balloons leave her helpless | Ultimate | PARTIAL | the balloons attach, detach and fly (claims ult.shizue.swing, -balloon-places, -balloon-detach; sp_shizue_air); popping a balloon with a hit is not traced | M |
| Dream Town Hall | Ultimate | N/A | Final Smash | L |

Sources: https://www.ssbwiki.com/Isabelle_(SSBU)
