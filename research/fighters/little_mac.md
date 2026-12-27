# Little Mac — mechanics brief

> **Tier 4 (DESIGN §3): unverified, summarised from community wikis.** Claims to check against the
> game files and traces at port time, never facts. Frame numbers are approximate.
> Engine ids: `little_mac` (data/fighters.toml); sm4sh kind `littlemac`, ultimate kind `littlemac`.

## Smash 4 (target 1.1.7)

### Unique systems
- **Power Meter** (a bar under his damage display), 0–100 units:
  - Damage **taken**: +1 unit per 1% (×1.0). Damage **dealt**: ×0.3 (10% dealt = 3 units). Damage
    dealt to **shields** counts too.
  - At 100 a bell rings and neutral B becomes **KO Uppercut** (until used or lost).
  - Lost: on pressing neutral B (hit or whiff), on KO (meter resets each stock), or if he's put
    into **tumble** after holding a full meter for 4 s (a "grace" window: tumble in the first 4 s
    doesn't lose it).
- **Super armor on smash attacks** (he takes the damage but doesn't flinch): forward smash ~f8–15,
  down smash ~f7–10 and ~f15–17, up smash only around its sweetspot frames.
- **Ground/air asymmetry by design.** His aerials are the game's weakest (low damage, little range,
  high landing lag); air versions of his specials go about half as far and lose intangibility.
  Poor recovery is part of the character, not a port bug.
- He can **wall jump** but not wall cling.

### Specials
#### Neutral — Straight Lunge / KO Uppercut
- **Straight Lunge:** chargeable lunging punch; slow, big ending lag; full charge ~25% on the
  ground, armored at full charge (per community; verify). Releases automatically at max charge.
- **KO Uppercut** (meter full): ground ~35%, KOs most fighters around ~30%; super armor ~f8–9;
  big ending lag either way. The air version is far weaker (~13%, no KO on airborne foes below
  ~150%).
#### Side — Jolt Haymaker
- A hop-forward punch that goes over low attacks. Intangible ~f5–8 if hit early, ~f5–14 on the
  late version. Leaves him **helpless** (Smash 4) — the air version loses half its momentum and its
  intangibility.
#### Up — Rising Uppercut
- Multi-hit spinning uppercut, ~3 frames of startup intangibility; much less height in the air.
  Helpless afterwards.
#### Down — Slip Counter
- Counter, ~f5 (the fastest counter window in Smash 4); retaliates with an uppercut at ×1.3 the
  countered damage, minimum ~10%.

### Notable normals and throws
- Neutral attack: a short combo ending in a rapid-punch flurry and finisher (jab-cancel options).
- Forward smash can be angled; the up and down angles behave very differently (TBD from files).
- Smash attacks are his main KO tools along with the KO Uppercut — armor makes them trade through
  attacks.

### Final Smash
Giga Mac: he transforms into Giga Mac for a timed period — controllable, larger, armored,
roughly double damage on most moves; some charged moves become one-hit KOs.

Sources: https://www.ssbwiki.com/Little_Mac_(SSB4), https://www.ssbwiki.com/Power_Meter

## Ultimate (target 13.0.x)

### Changes from Smash 4
- Mobility: more air speed (1.0 → ~1.21), higher jump, faster fall (1.8 → 1.95), weight 82 → 87.
- **Jolt Haymaker no longer leaves him helpless**; air version travels further.
- KO Uppercut air version gets more knockback. Rising Uppercut slightly more knockback scaling.
- **Slip Counter** multiplier ×1.3 → ×1.5.
- Smash attacks keep (and per wiki "gained") super armor; exact frames TBD from files.
- Aerials have much less landing lag (neutral air auto-cancel ~f25 → ~f16).
- Jab weaker but jab-cancel works; up tilt weaker (~9 → ~6.5%) but combos; longer grab.
- Power Meter rules: the wiki notes no documented change.

### Final Smash
Giga Mac Rush: a cinematic Final Smash (a trap punch, then a Giga Mac flurry, like DK's Jungle
Rush). No controllable transformation.

Sources: https://www.ssbwiki.com/Little_Mac_(SSBU), https://www.ssbwiki.com/Power_Meter

## Verify checklist
- [ ] Take 10% → meter +10; deal 10% → meter +3; hitting a shield also fills it.
- [ ] At 100 the bell plays and neutral B becomes KO Uppercut; pressing it (hit or miss) empties the meter.
- [ ] Full meter, launched into tumble within 4 s: meter kept; launched after 4 s: meter lost.
- [ ] The meter resets on KO.
- [ ] Grounded KO Uppercut KOs a mid-weight at ~30% on FD; the air version doesn't.
- [ ] Forward smash armor: an opponent's jab during ~f8–15 doesn't interrupt it; Mac still takes damage.
- [ ] Straight Lunge charges and auto-releases at full charge.
- [ ] (Smash 4) Jolt Haymaker ends helpless; (Ultimate) it doesn't.
- [ ] Rising Uppercut from the air goes about half as high as from the ground.
- [ ] Slip Counter ~f5 window; returns ×1.3 (Smash 4) / ×1.5 (Ultimate), minimum ~10%.
- [ ] Wall jump works; no wall cling.
- [ ] (Smash 4) Final Smash turns him into a controllable Giga Mac; (Ultimate) it's a cinematic rush.

## Mechanics audit 2026-12
SSBWiki pages fetched 2026-12-02 (summaries only, Tier 4); statuses checked against our code on 2026-12-02.

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| KO Punch replaces Straight Lunge when the meter is full | Ultimate | IMPLEMENTED | the KO gauge maximum set in `ult_game.c` fighter_init (claim ult.littlemac.ko-gage-max); the KO Punch equals the game in sp_littlemac_ko3 (status_interpreter.md §50h) | H |
| Power Meter fill (damage dealt and taken at different rates), loss after ~4 s when tumbled | Ultimate | PARTIAL | the gauge's own steps are not compared (§50h) and no fill or loss rule was located in our C; the HUD gauge items (kinds 244, 245) are not modelled | H |
| Power Meter and KO Uppercut | Smash 4 | IMPLEMENTED | PB-W-S4-METERS: `sm4sh_meters.c` fills instance float 0x2F by damage taken (x1) and dealt (x0.3), empties it at the rebirth; his MSC picks the KO Uppercut at 100 and empties it (claims `sm4sh.meter.littlemac-fill`, `-ko`; meter_littlemac_taken / _dealt / _ko); the HUD's KO meter in `hudgame_sm4sh.c` (labels ours, `sm4sh.hud.ko-meter`) | H |
| KO Uppercut unblockable; air version weaker (blockable in Ultimate) | Ultimate | IMPLEMENTED | from the game scripts (ground and air KO Punch, specials_audit_macnessganonwario_w42g.md) | M |
| Super armour on the smash attacks | Ultimate | IMPLEMENTED | PB-ARMOR-U: the scripts' ALWAYS armour (claims ult.armor.*); sp_littlemac_armor_fsmash (his own hit right after an armoured one stops short in the game: divergence ult.armor.trade-stop) | H |
| Super armour on the smash attacks | Smash 4 | MISSING | no armour model in `engine/games/sm4sh` | H |
| Jolt Haymaker: no helpless in Ultimate, once per airtime, ground intangibility | Ultimate | IMPLEMENTED | sp_littlemac_w42g_sideair_hit, _side_hit, _side_long; claims ult.littlemac.haymaker-hop, haymaker-end-control | H |
| Jolt Haymaker: helpless after it in Smash 4 | Smash 4 | PARTIAL | the hop runs (claim sm4sh.s4m.haymaker-hop); its hit and the armour against a jab differ (divergence sm4sh.littlemac.haymaker-hit) | H |
| Slip Counter: window, slide, the attacker slowed (Ultimate), counter damage | Ultimate | IMPLEMENTED | `ult_brave.c` / `ult_damage.c` Slip slow (claim ult.littlemac.slip-slow); sp_littlemac_counter whole; the slowed tilt's motion energy open (divergence ult.littlemac.slip-slow-script) | M |
| Slip Counter | Smash 4 | PARTIAL | counter table in `sm4sh_msc_sys_s4l.c` with Mac's own damage (claim sm4sh.s4m.counter-own-damage); its timing a tick early (divergence sm4sh.littlemac.counter-timing) | M |
| Rising Uppercut: start intangibility, about half height in the air | Ultimate | IMPLEMENTED | claims ult.littlemac.uppercut-start / -turn / -fall; the fall after a KO open (divergence ult.littlemac.uppercut-fall-death) | M |
| Rising Uppercut | Smash 4 | PARTIAL | ground takeoff equal (claim sm4sh.s4m.rising-uppercut-takeoff); the air root motion differs (divergence sm4sh.littlemac.hi-air-root) | M |
| Giga Mac / Final Smash | both | N/A | Final Smashes are out of scope (PORTING §9.1) | L |

Sources: https://www.ssbwiki.com/Little_Mac_(SSB4), https://www.ssbwiki.com/Little_Mac_(SSBU)
