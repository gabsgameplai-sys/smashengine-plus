# Simon (Ultimate) — mechanics brief

> **Tier 4** (DESIGN §3): community sources, unverified against the game. Not a claims.toml entry. Frame
> numbers are approximate; exact values come from the game files at port time. Engine kind: `simon`
> (data/fighters.toml). Written 2026-10-04.

## At a glance

Heavy, slow zoner with a long whip (Vampire Killer) and three subweapon projectiles: Axe (arc), Cross
(boomerang), Holy Water (bottle that becomes a fire pillar). No meter. The porting work is the whip: several
moves are **chain-like** (a jointed whip that can be held dangling and steered), three aerials **tether** to
ledges, and the whip tips are sweetspots. Each subweapon has a **one-on-screen limit** of its own. Richter is
his echo (`richter.md`). Recovery is famously poor (Uppercut barely moves sideways).

## Unique systems

### The whip (Vampire Killer)
- Long, disjointed; the **tip** is the sweetspot on ftilt, fair, bair, uair (12% tip vs ~10% / 2% for the chain
  near the hand: data lists 12 / 10 / 2).
- **Whip dangle**: holding the attack button during jab transitions (from ~frame 9 of jab 1) into a held,
  dangling whip that Simon can swing around with the stick (a free chain, like Sheik's old Chain). It can block
  weak projectiles. Neutral air is a whip twirl around the body that also dangles. This is a physics chain,
  not a fixed animation: decide at port whether it's per-joint simulated (read the game's code).
- **Tether aerials**: fair, bair and uair can grab a ledge (tether from ~frame 13). Fair can be angled ~20°
  up/down. Simon also has an air grab (zair) whip.
- **Fsmash** is the longest-range uncharged forward smash in the game.

### Subweapon limits
One Axe? (not stated), **one Cross at a time** (boomerang must return or vanish), **one Holy Water at a time**
(the next throw fails until the first bottle is gone). Check the Axe's limit at port.

Sources: https://www.ssbwiki.com/Simon_(SSBU), https://ultimateframedata.com/simon

## Specials

### Neutral B — Axe
- Throws an axe in a high arc (launch ~frame 30, IASA ~67, 88 frames total). 15%, heavy shield damage.
- Passes through terrain; reflectable, not absorbable. Same on the ground and in the air.

Sources: https://www.ssbwiki.com/Simon_(SSBU)/Neutral_special

### Side B — Cross
- Startup ~19, total ~44. Throws a cross that flies straight (independent of Simon's movement, no angle),
  pierces fighters, then **returns like a boomerang**; it hits going out (stronger: 8%) and coming back (6/5%).
- Bounces back early if it's shielded or hits a solid surface.
- **Smash input** (flick the stick with the press) throws it farther and stronger, like Samus's Super Missile
  input.
- Simon can catch it? (not stated; check). One on screen.

Sources: https://www.ssbwiki.com/Cross

### Up B — Uppercut
- Startup ~6 (grounded) / ~9 (aerial); multi-hit rising uppercut (2 / 1.5 ... / 6% launcher), up and slightly
  forward; intangible ~frames 5–6. Little height and almost no horizontal distance. Special fall after.
- Good out-of-shield option.

Sources: https://www.ssbwiki.com/Uppercut, https://ultimateframedata.com/simon

### Down B — Holy Water
- Startup ~18, total ~45. Throws a bottle in a downward arc (steeper in the air). It **breaks on contact** with
  the ground or a fighter into a fire pillar that multi-hits (~2–2.9% per hit).
- The bottle explodes if it takes **6%+ damage** while in flight.
- If shielded, the bottle bounces off and breaks on the floor. A reflected flame hurts Simon.
- One bottle at a time.
- Simon's flames are a fire effect (detonate explosives like Link's bombs/Steve's TNT; burns red Pikmin
  normally); Richter's are aura (see `richter.md`).

Sources: https://www.ssbwiki.com/Holy_Water, https://ultimateframedata.com/simon

## Notable normals and throws

- **Jab**: 5-frame jab 1 → jab 2 → rapid whip (hold) → finisher; or jab 1 held → whip dangle.
- **Down tilt**: two parts — a low kick (~frame 7) then a slide (~frame 8); 5% then 7%.
- **Ftilt**: whip lash, 12% tip / 10% chain / 2% near; startup ~12.
- **Fsmash**: ~24-frame startup, 14 / 16 / 18 depending on the whip's segment (tip strongest).
- **Down air**: ~13 startup, meteor on the clean hit (12%), 7% late.
- **Throws**: fthrow 7, bthrow 7, uthrow 6 + 4, dthrow 8 (startup ~33).

## Final Smash — Grand Cross

Simon traps opponents in a coffin-and-crosses cinematic (Castlevania's Grand Cross item crash), dealing multi-hit
damage and a launch at the end. Richter's had separate parameters until 3.0.0 made them identical.

## Version notes

No major Simon-only changes surfaced in the wiki summary; consult the SSBU version history pages at port time.
Our data is 13.0.2.

## Verify checklist

1. Hold jab 1: Simon enters whip dangle and the whip follows the stick; it blocks a weak projectile.
2. Ftilt/fair tip deals the higher value; hitting with the chain near the hand gives the low value.
3. Fair angles up/down with the stick.
4. Fair, bair and uair each tether to a ledge when aimed at it.
5. Axe arcs high and passes through a platform; reflecting it works, absorbing doesn't.
6. Cross: straight flight out, return; hits both ways (stronger out); bounces back off a shield and a wall.
7. Smash-input Cross travels farther than a tilt input.
8. Second Cross can't be thrown while the first is out (and the same for Holy Water).
9. Holy Water: the bottle breaks on a fighter and on the floor into a multi-hit pillar; deals the pillar hits.
10. Shoot the bottle in flight with ≥6%: it explodes.
11. Uppercut from the ground: multi-hit then launch; little horizontal drift; special fall.
12. Fsmash's range at full extension (record the hitbox's x).
13. Down air clean hit meteors.

## Sources

- https://www.ssbwiki.com/Simon_(SSBU)
- https://www.ssbwiki.com/Simon_(SSBU)/Neutral_special
- https://www.ssbwiki.com/Cross
- https://www.ssbwiki.com/Holy_Water
- https://www.ssbwiki.com/Uppercut
- https://ultimateframedata.com/simon

## Mechanics audit 2026-12
(SSBWiki Simon (SSBU) page fetched 2026-12-02; Tier 4; statuses checked against our code on 2026-12-02. Ultimate only. Richter shares this code: see richter.md.)

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Holy Water: bottle bursts into a flame pillar that traps, one at a time | Ultimate | IMPLEMENTED | `ult_ft_simon_art.inc`; claims ult.simon.holywater-flow, -box, -node, -power, -sink, -lr; sp_simon_water whole | H |
| Holy Water caught mid-flight or picked up and used by an opponent | Ultimate | MISSING | Ultimate has no item pickup (`ult_lua_nat.c` n_item_pickup returns nothing) | L |
| Holy Water reflected / perfect-shielded back | Ultimate | PARTIAL | the item reads `reflect_shield_rot_speed`, but no scenario reflects it | L |
| Flames set off Link's, Young Link's and Toon Link's bombs | Ultimate | MISSING | no fire-attribute detonation of explosives in our item code | L |
| Axe: high arc, angled by holding forward/back, through terrain | Ultimate | IMPLEMENTED | claims ult.simon.axe, -axe-roll; sp_simon_hit, _art | H |
| Cross: straight throw, returns, Simon catches it, one at a time | Ultimate | IMPLEMENTED | claims ult.simon.cross, -cross-catch, -cross-lr; sp_simon_cross | H |
| Cross / Axe caught by an opponent as items | Ultimate | MISSING | no item pickup (as above) | L |
| Whip aerials as tethers (forward, back, up air) | Ultimate | IMPLEMENTED | `ult_cliff.c` whip_hang; claim ult.tether.whip-air; sp_simon_tether_f | H |
| Whip aerials angled up or down | Ultimate | IMPLEMENTED | game scripts on the interpreter; sp_simon_m_air_nf / _b / _d whole | M |
| Down tilt slide with the follow-up kick on a second press | Ultimate | IMPLEMENTED | sp_simon_m_tilt_ud (claim ult.input.attack-flag-consumed) | M |
| Uppercut multi-hit | Ultimate | IMPLEMENTED | claim ult.simon.up-air-start; sp_simon_uphit, _airhit_u | M |
| Grab and down-throw catch stop | Ultimate | IMPLEMENTED | claims ult.simon.capture-hi, -catch-stop | M |
| Grand Cross | Ultimate | N/A | Final Smash | L |

Sources: https://www.ssbwiki.com/Simon_(SSBU)
