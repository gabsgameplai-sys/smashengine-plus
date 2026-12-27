# Richter (Ultimate) — mechanics brief

> **Tier 4** (DESIGN §3): community sources, unverified against the game. Not a claims.toml entry. Frame
> numbers are approximate; exact values come from the game files at port time. Engine kind: `richter`
> (data/fighters.toml, `echo_of = "simon"`). Written 2026-10-04.

## At a glance

Echo of Simon. Read **`simon.md`** for the moveset: the whip, dangle, tether aerials, Axe, Cross, Uppercut and
Holy Water all work the same. Per the wiki, Richter's frame data, damage and attributes are identical to
Simon's; the one gameplay difference is the Holy Water's flame type.

## Differences from Simon

| | Simon | Richter |
|---|---|---|
| Holy Water flames | red, **fire** effect | blue, **aura** effect |
| Explosives (Link's/Young Link's/Toon Link's bombs, Steve's TNT) | the flames detonate them | don't detonate them (aura isn't fire) |
| Olimar's red Pikmin | resists the fire | takes it normally (no fire resistance applies) |
| Grand Cross parameters | — | separate until 3.0.0, identical since |
| Barrel Cannon launch point | — | slightly nearer the opening (slightly different trajectories) |

Cosmetic only: taunts, victory poses, a more restless idle, earlier down-air effects, pink foot trails on edge
and floor attacks, voice lines ("Go!" vs "Begone!" on Cross).

For porting: the Holy Water's attack attribute (fire vs aura) is a per-fighter parameter of the shared code;
the element matters to any item/article that reacts to fire (explosives, red Pikmin, Steve's TNT, burnable
things). Diff the two fighters' ACMD at port time rather than trusting "identical": echoes often differ in
small hitbox values that the wiki doesn't list.

## Verify checklist

1. Holy Water flames are blue and use the aura effect (hit sparks, sounds).
2. Richter's Holy Water doesn't detonate Steve's TNT or a Link bomb on the stage; Simon's does.
3. Red Pikmin aren't fire-immune to Richter's Holy Water.
4. Everything else matches Simon: compare the frame of the whip's active hitbox on ftilt, Axe release and
   Cross throw side by side.
5. Grand Cross damage equals Simon's.

## Sources

- https://www.ssbwiki.com/Richter_(SSBU)
- https://www.ssbwiki.com/Holy_Water
- https://www.ssbwiki.com/Cross

## Mechanics audit 2026-12
(SSBWiki Richter (SSBU) page fetched 2026-12-02; Tier 4; statuses checked against our code on 2026-12-02. Ultimate only. Everything in simon.md's audit applies: the same lua and articles under Richter's weapon kinds.)

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Shared Simon kit (Axe, Cross, Holy Water, whip tether, Uppercut) | Ultimate | IMPLEMENTED | Richter's weapon kinds in the same code (claims ult.simon.*, ult.tether.whip-air); sp_richter_* mirror Simon's | H |
| Holy Water flames are aura instead of fire: no bomb detonation, they hurt Red Pikmin, Hotheads grow slower | Ultimate | MISSING | Simon's fire detonation is not modelled either, so the two act the same here; Pikmin elements and Hotheads are not in our sim | L |
| Slightly different barrel-cannon exit | Ultimate | N/A | stage hazard, not in our stages | L |
| Different idle stance, taunts, down-air effect, foot trail | Ultimate | IMPLEMENTED | presentation from his own model and effect files | L |
| Grand Cross | Ultimate | N/A | Final Smash | L |

Sources: https://www.ssbwiki.com/Richter_(SSBU)
