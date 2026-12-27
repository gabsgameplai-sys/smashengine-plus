# Terry (Ultimate) — mechanics brief

> **Tier 4** (DESIGN §3): community sources, unverified against the game. Not a claims.toml entry.
> Frame numbers are approximate; exact values come from the game files at port time.
> Engine kind: `dolly` (data/fighters.toml). Written 2026-10-04.

## At a glance

Fatal Fury rushdown fighter built like Ryu/Ken: **auto-faces** his opponent in 1v1, specials have
**tap/hold** strength variants, **command inputs** give stronger versions with extra intangibility,
normals can be **special-cancelled** on hit, and at 100% damage he gets **GO!** — two Super Special
Moves done only by motion input. Porting needs a motion-input reader with a history buffer (shared
with Ryu/Ken), the "which side is the opponent" rule, and the GO! condition per rule mode.

## Unique systems

**Auto-turn**: in a 1-on-1, Terry always turns to face his opponent (like Ryu/Ken), so side B
toward the opponent and away from him are different moves (see Side B). Not in free-for-alls with
more than one opponent (verify what decides "the opponent" then).

**Motion inputs** (numpad notation, facing right; mirrored when facing left), with attack or special:
| Move | Input | Command bonus |
|---|---|---|
| Power Wave | 236 | stronger |
| Burn Knuckle | 236 + A | arm intangibility, stronger |
| Crack Shoot | 214 + A | stronger |
| Rising Tackle | hold 2 (charge ~24 frames), then 8 + A within ~10 frames | full-body intangible ~f5–17 then lower body ~f18–25; 9 hits instead of 5 |
| Power Dunk | 623 + A | intangible early (~f6–12), meteor on the descent |
| Buster Wolf (GO! only) | 236236 + A/B (or 2626) | super |
| Power Geyser (GO! only) | 21416 + A/B (or 2426) | super |
The B-button versions (no motion) still work; the motion versions are the strengthened ones. Input
leniency/buffer windows must come from the game code (Ryu/Ken share this machinery).

**Tap vs hold**: on several specials (Power Wave, Burn Knuckle, Crack Shoot, Rising Tackle) tapping
gives the weak version and holding the button the strong one (more damage, more distance).

**Special cancels**: if the hit connects, jab 1–2, all three tilts, neutral air, up air and down air
can be cancelled into a special (and a super when GO! is on) before their animation ends.

**GO!**: in stock and time matches, when Terry is grounded at 100% damage or more, a "GO" icon shows
on his damage meter and the two supers become available — **unlimited uses** while the condition
holds. In Stamina, below 100 HP or 30% of max HP, whichever is lower. Supers can only be started on
the ground.

Sources: https://www.ssbwiki.com/Terry_(SSBU), https://www.ssbwiki.com/Super_Special_Move,
https://www.ssbwiki.com/Rising_Tackle

## Specials

### Neutral B — Power Wave
Grounded: an energy wave that runs along the ground (stops at the stage edge — verify), ~frame 18
(21 for the strong version), ~8–9%. Airborne: Terry punches the ground direction and makes a short
burst with a brief hover; ~10–11%, shorter range.

### Side B — Burn Knuckle (toward) / Crack Shoot (away)
- **Burn Knuckle**: a lunging fist; strong version travels further and hits harder (~13–14%), starts
  ~f15 (weak) / ~f19 (strong). Command version has arm intangibility.
- **Crack Shoot**: input away from the opponent; Terry flips over with a heel kick; holding increases
  distance; high-profiles low attacks; ~3–10% by distance and strength.
- Air use: verify whether either leaves him helpless (community notes say Burn Knuckle can be used for
  recovery).

### Up B — Rising Tackle
Upside-down spinning kick going straight up, multi-hit, ~f10 (weak) to later (strong); lower-body
intangible ~f9–20. Command (charge down) version: full-body intangibility and 9 hits. Helpless after.

### Down B — Power Dunk
A rising knee, then a downward punch. Command version is intangible early and meteors. Usable in
the air as recovery-ish; helpless after (verify).

### Supers (GO!)
- **Buster Wolf**: dashing grab-like punch into a big explosion; KOs very early near the edge (~35%);
  heavy armor around f1–15.
- **Power Geyser**: a huge pillar of energy in front; vertical KO; heavy armor around f1–14.

Sources: https://ultimateframedata.com/terry, https://www.ssbwiki.com/Power_Geyser,
https://www.ssbwiki.com/Buster_Wolf

## Notable normals and throws
- Forward tilt depends on distance to the opponent (close vs far version, ~12/13%).
- Down smash is quick to charge; jab and tilts are the cancel starters above.
- His normals are mostly conventional; the special cancels are what makes them unusual.

## Final Smash
**Triple Wolf**: three Power Geysers in a row, then a cinematic of Power Dunk and a Max Buster Wolf
for those caught. 8.0.0 improved its knockback slightly.

## Version notes
Terry arrived in 7.0.0; 8.0.0 Final Smash KB. Many small frame/damage tweaks since — take numbers
from 13.0.x files.

## Verify checklist
1. In 1v1 Terry turns to face the opponent when they cross over him.
2. Side B toward the opponent = Burn Knuckle; away = Crack Shoot.
3. Tap vs hold Burn Knuckle: the held one goes further and hits harder.
4. 236+A Burn Knuckle has arm intangibility; plain side B doesn't.
5. Hold down ~24 frames then up+A gives the command Rising Tackle (9 hits, full-body intangible
   early); without the charge you get the B version.
6. 623+A Power Dunk meteors on its downward hit.
7. GO! shows at ≥100% while grounded; supers come out with 236236 / 21416 + A or B; they don't come
   out in the air or below 100%.
8. Supers can be used again and again while GO! is on.
9. Stamina: GO! appears at the lower of 100 HP and 30% of max.
10. Jab 1 on hit cancels into Burn Knuckle; on whiff it does not.
11. Grounded Power Wave travels along the floor; aerial one is a short burst.
12. Buster Wolf and Power Geyser have heavy armor at startup.

## Sources
- https://www.ssbwiki.com/Terry_(SSBU)
- https://www.ssbwiki.com/Super_Special_Move
- https://www.ssbwiki.com/Rising_Tackle
- https://www.ssbwiki.com/Power_Geyser
- https://www.ssbwiki.com/Buster_Wolf
- https://ultimateframedata.com/terry

## Mechanics audit 2026-12
(SSBWiki Terry (SSBU) page fetched 2026-12-02; Tier 4; statuses checked against our code on 2026-12-02. Ultimate only.)

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| GO! at 100% enables both super specials (99% does not) | Ultimate | IMPLEMENTED | ENABLE_SUPER_SPECIAL from the percent (claim ult.dolly.super-command; sp_dolly_w48a_buster_p100 / _p99) | H |
| GO! in Stamina (30% HP or less) and the GO! gauge itself | Ultimate | PARTIAL | the gauge without 100% is not modelled (ult.dolly.super-command notes); Stamina is not a mode we run | L |
| Power Geyser (214214 / 21416 / 23634 forms) | Ultimate | IMPLEMENTED | SUPER_SPECIAL 505 on the lifted lua (claims ult.dolly.super-special-lift, .geyser-rhombus, .burst); sp_dolly_w48a_geyser_* | H |
| Buster Wolf (236236 forms): hit grab, follow-through, flame | Ultimate | IMPLEMENTED | SUPER_SPECIAL2 506 / 507 (claims ult.dolly.buster-catch, .buster-capture, .fire); sp_dolly_w48a_buster_* | H |
| Buster Wolf skips a shielding / prone / just-released foe; armor on the supers' first frames | Ultimate | PARTIAL | on the lifted lua, unrecorded (_miss covers a whiff only) | L |
| Mirrored super inputs turn him to the opponent first | Ultimate | IMPLEMENTED | the R flags (claim ult.dolly.super-command; _buster_r, _geyser_r) | M |
| Command inputs 236 / 214 / 623 with command_power_mul | Ultimate | PARTIAL | ground 236 and 214 equal (claim ult.dolly.command-input; sp_dolly_cmd to 586); the Power Dunk command's ending, the air commands and the command Rising Tackle (nine hits) are unrecorded | H |
| Burn Knuckle (stick forward) vs Crack Shoot (stick back), air reverse | Ultimate | IMPLEMENTED | FighterSpecializer_Dolly::check_special_air_b (ult_lua_nat.c n_dolly_check_air_b, claim ult.dolly.air-b-check); sp_dolly_ground, _hit, _crack, _air; the air Crack Shoot's start gravity is open (ult.dolly.air-lw-start) | H |
| Tap vs hold strength (Power Wave, Burn Knuckle, Power Dunk) | Ultimate | IMPLEMENTED | ult_dolly.c ult_dolly_decide (claim ult.dolly.strength, confirmed) | H |
| Rising Tackle charged by holding down 24 frames first | Ultimate | PARTIAL | the specials run on the interpreter, but the charge is unrecorded and the counter it reads was not traced | M |
| Auto-turn to the lone opponent | Ultimate | IMPLEMENTED | update_opponent_lr_1on1 (ult_lua_nat.c) + the lifted Wait (claim ult.dolly.turn-auto-refresh; sp_dolly_nrm_fsmash) | H |
| Special cancels (jab 1-2, tilts, nair, uair, dair; supers too in GO!) | Ultimate | PARTIAL | the lua decides on the real contact flag, unrecorded | H |
| Power Wave ground / air | Ultimate | IMPLEMENTED | claim ult.dolly.wave-flight; sp_dolly_art, sp_dolly_wave_near | M |
| Power Dunk out of the jab | Ultimate | PARTIAL | unrecorded (part of the special-cancel row) | L |
| Triple Wolf | Ultimate | N/A | Final Smash | L |

Sources: https://www.ssbwiki.com/Terry_(SSBU)
