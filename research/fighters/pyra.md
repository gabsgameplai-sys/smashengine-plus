# Pyra (Ultimate) — mechanics brief

> **Tier 4** (DESIGN §3): community sources, unverified against the game. Not a claims.toml entry. Frame numbers are approximate; exact values come from the game files at port time. Engine kind: `eflame` (data/fighters.toml). Written 2026-10-04.

Pyra and Mythra are one fighter slot with two bodies. This file covers the **shared system** and **Pyra's
moves**. Mythra's moves and her Foresight are in [mythra.md](mythra.md).

## At a glance

Pyra is the slow, heavy-hitting half: middleweight (weight 98), sixth-slowest dash, long disjointed sword,
strong smash attacks, poor recovery. The porting problem is the **swap**. Down B exchanges the current body
for the other one mid-match, with shared damage and no cooldown. Our engine already models it as a form body:
`ult_players.c` spawns the other kind with role `SM_BODY_FORM`, and data/fighters.toml lists `mythra` as
`forms_of = "pyra"`.

## Unique systems

### Swap (down special, both forms)
- Swaps Pyra ↔ Mythra. The new form is **intangible about f6–18**. That is not frame 1, unlike Pokémon
  Trainer's switch. The move is fully over around f32.
- **Works in the air.** It keeps some of the momentum it started with and allows horizontal drift.
- **No cooldown**: they can swap back right away.
- **Damage is shared** (in Stamina mode, HP too). The swap doesn't reset or heal anything.
- Which form a stock starts in, and whether the form carries across a KO, isn't in the sources we read.
  Check in a playtest.
- **Rex** (their Driver) is only cosmetic: he shows up in the Final Smash, taunts and the victory screens,
  and is never a hitbox.

### Form differences
- Pyra: power, weight 98, slow ground speed, slightly below-average air acceleration but above-average air
  speed, poor up B distance.
- Mythra: speed, weight 92, fastest initial dash, high gravity and fall speed, weak knockback, and her dodges
  trigger Foresight ([mythra.md](mythra.md)).

Sources: https://www.ssbwiki.com/Pyra_(SSBU) · https://www.ssbwiki.com/Mythra_(SSBU) ·
https://ultimateframedata.com/pyra

## Specials

### Neutral B — Flame Nova
- A chargeable spin that hits in front and behind, but **not above**. Three charge levels, each adding hits,
  damage and size (about 3–13% total).
- The hits come out about f13 when uncharged. Charged versions run through later hit frames (listed about
  f27–94 depending on level).

### Side B — Blazing End
- Pyra **throws the Aegis**. It travels forward, spins in place as a multi-hit, then flies back to her. Her
  arm also has a hitbox about f14–15 before the throw.
- About 6–10.3% depending on how far it gets and the input.
- **She can't attack until the sword returns**, which takes about 101 frames if it hits nothing.
- The sword is a projectile article: it can be reflected and pocketed. Port it as an article with an
  outbound phase, a spin phase and a return-to-owner phase.

### Up B — Prominence Revolt
- A rising sword slash (about 4%), then a drop (about 5%) and a fire pillar on landing (about 9%, landing
  hits about f1, 2–6 and 7–11).
- Rises high but covers almost **no horizontal distance** (about half a Battlefield platform). She **can't
  sweetspot a ledge from behind**. Helpless if it ends in the air.

### Down B — Swap
See above.

## Notable normals and throws

- Jab 1 at about **f3** (fast for her), 3-hit or rapid jab, and the jab finisher KOs very late.
- F-smash: about f20 startup with about 44 frames of endlag. KOs middleweights from the middle of FD around
  76% uncharged.
- U-tilt: wide arc, KOs around 130%.
- **Dair meteors** (Mythra's doesn't).
- Her pummel is among the strongest. Her throws are weak (about 7–9%) and mostly for position.

## Final Smash — Burning Sword (Pyra)

Rex and Pyra raise the burning Aegis and come down on the opponents. Up to 3 are caught, multi-hit, about
12–14% on the first hit. Its last hit launches harder than Mythra's Sacred Arrow, though Sacred Arrow deals
more damage in total. Which Final Smash you get depends on the form active when it is used.

## Version notes

Neither source lists notable Pyra balance changes. 12.0.0 and 13.0.1 touched Mythra
([mythra.md](mythra.md)). Read the values from 13.0.2's files (ult.version).

## Verify checklist

1. Down B on the ground: Mythra appears and the % is unchanged. Down B again at once: no cooldown.
2. Swap in the air while drifting: momentum is kept and you can steer.
3. Hit Pyra during swap frames 1–5: she is hit. Around frames 6–18: intangible.
4. Lose a stock as Mythra: which form respawns?
5. Flame Nova uncharged, then at each charge level: count the hits, and check it covers behind but not
   above.
6. Blazing End: try to jab or special while the sword is out (nothing happens). The sword comes back on its
   own.
7. Reflect Blazing End's sword (Fox's reflector) and check what happens to Pyra's lockout.
8. Prominence Revolt from below the ledge, facing away: no ledge grab from behind. Very little horizontal
   distance.
9. Prominence Revolt landing: the fire pillar hits.
10. Dair meteors offstage. Compare with Mythra's dair (no meteor).
11. F-smash KO around 75–80% from the middle of FD on Mario.
12. Final Smash as Pyra gives Burning Sword, and as Mythra gives Sacred Arrow.

## Sources

- https://www.ssbwiki.com/Pyra_(SSBU)
- https://www.ssbwiki.com/Mythra_(SSBU)
- https://ultimateframedata.com/pyra

## Mechanics audit 2026-12

(SSBWiki's Pyra (SSBU) and Swap pages fetched; Tier 4 leads; statuses checked against our code on 2026-12-02. Smash 4: N/A. The Final Smash is out of scope, PORTING 9.1.)

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Swap (down special): the other form wakes, no cooldown, intangible from frame 6 | Ultimate | IMPLEMENTED | `ult_players.c` `ult_can_swap` / `ult_form_swap`, ENABLE_CHANGE each frame (claims ult.elight.enable-change verified, ult.elight.swap); sp_eflame_art, sp_elight_art | H |
| Swap keeps a dash / slide's speed | Ultimate | IMPLEMENTED | claim ult.elight.swap-slide; sp_eflame_w42a_swapdash | M |
| Swap in the air keeps the fall | Ultimate | PARTIAL | the swap status restarts from a reset gravity speed (divergence ult.elight.air-start) | M |
| No swap while Blazing End's sword is away | Ultimate | PARTIAL | `ult_can_swap` doesn't look at the sword; whether the game's status code bars it is unrecorded | L |
| Flame Nova charge (more hits, power by charge) | Ultimate | IMPLEMENTED | claim ult.elight.charge-power (shared path); sp_eflame_hold verified; a charged hit on a fighter is unrecorded | M |
| Blazing End (thrown sword, smash input goes further, spin, return and catch, no actions until the catch) | Ultimate | IMPLEMENTED | interpreted; claims ult.eflame.esword-fly, -esword-back, -esword-rotate; sp_eflame_shit, sp_eflame_w42a_slow (one spin hit 8 ticks late: ult.eflame.rotate-edge) | H |
| Prominence Revolt (rise, dive, fire pillar on landing) | Ultimate | IMPLEMENTED | claims ult.eflame.firepillar, -fall-boxes; sp_eflame_uphit, sp_eflame_airs | H |

Notes: research/ultimate/specials_audit_pyra_rosalina.md swaps the names Blazing End and Prominence Revolt
(the flying sword is Blazing End, the side special; the pillar is Prominence Revolt, the up special). Divergence
ult.elight.swap ("not modelled under the interpreter") is out of date: ENABLE_CHANGE is now set and the swap
is verified.

Sources: https://www.ssbwiki.com/Pyra_(SSBU) · https://www.ssbwiki.com/Swap
