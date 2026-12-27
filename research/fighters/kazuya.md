# Kazuya (Ultimate) — mechanics brief

> **Tier 4** (DESIGN §3): community sources, unverified against the game. Not a claims.toml entry. Frame numbers are approximate; exact values come from the game files at port time. Engine kind: `demon` (data/fighters.toml). Written 2026-10-04.

## At a glance

Heavy (weight 113) Tekken fighter with a slow air game, a **7-frame jumpsquat** (the only one in the game),
and **Tough Body**, passive armor against low knockback. Porting him is mostly **input parsing**. On top of
the usual moves he has directional tilts (up-forward, down-forward, down-back, up-back), stick-motion
commands with a just-frame variant (EWGF), a crouch-dash state with its own follow-ups, and a Rage meter
spent by Rage Drive. Like Ryu, Ken and Terry he **auto-faces his opponent in 1v1**, but he doesn't face the
camera.

## Unique systems

### Tough Body
Passive armor on (almost) everything: he doesn't flinch from hits under about **14 units of knockback**. It
is knockback-based, not damage-based, so the game's knockback formula decides. Port it as a per-fighter
armor rule, not per move.

### Auto-facing
With one opponent left, he always faces them on the ground, as Ryu, Ken and Terry do.

### Rage
- **Starts** at **100%** damage (in Stamina, at 25% of HP or less). It gives ×1.1 damage.
- **Ends** when `110 × (missed grabs) + 17.6 × (damage taken) ≥ 650`, about 37% more damage if he never
  whiffs a grab. Using **Rage Drive** also ends it. Once per stock.

### Rage Drive
- Only while in Rage. Ways to get it: the command motion **→ ↓ ↘ + attack or special, held**; grabbing an
  opponent while in Rage (by default the grab goes into Rage Drive, but buffering a throw out of the grab
  throws normally and keeps Rage); and a grounded Heaven's Door. Dragon Uppercut also triggers it while in
  Rage. The command version is the strongest.
- **Super armor about f5–12**, Special Zoom. Rage is spent **when it's used**, not when it hits.
- The input list varies between sources. Confirm in the game what turns into Rage Drive.

### Command inputs (in numpad notation, facing right; 6 = →, 2 = ↓, 3 = ↘)

| Move | Input | Startup | Properties |
|---|---|---|---|
| Crouch Dash | 6 2 3 (623) | about 19 | upper-body invincible, intangible to projectiles. A state with follow-ups |
| Wind God Fist | 623 + A | about 8 | upper-body intangible, launches straight up (about 13.5–14.5%) |
| **Electric Wind God Fist** | 623 + A on the just frame (a **3-frame window**) | about 8 | full-body intangible before the hit, **paralysis**, big hitstun, breaks shields open |
| Dragon Uppercut | 623 + A held | about 5 after the input | about 22% clean. Upper-body intangible about f2–17, full-body about f7–14. Rage Drive while in Rage |
| Spinning Demon to Left Hook | 623 + B | about 10 | 6% then a 14.5% hook, intangible before the first hit |
| Gates of Hell | 3 2 3 + grab | 7 (grab) | command throw, about 10 + 13 + 1 = 24%, sends behind him at a semi-spike angle |
| Demon God Fist | up + A coming out of crouch | about 13 | uncrouching attack |
| Left Splits Kick | dash attack during the second dash | about 13 | "double dash attack" |
| Flash Punch Combo / 10-hit combo | jab strings (A A A / continued presses) | jab about f6 | 15% / 38% total. The 10-hit is easy to SDI out of (SDI ×3.5–5 on hits 3–8) |

The EWGF is the textbook **just-frame input**: the parser has to tell 623+A with A inside a 3-frame window
apart from a late A. Model it on the buffer and frame counts the game uses (in the MSC/lua code), not on
the wiki's description.

Sources: https://www.ssbwiki.com/Kazuya_(SSBU) · https://www.ssbwiki.com/Rage_Drive ·
https://www.ssbwiki.com/Electric_Wind_God_Fist · https://ultimateframedata.com/kazuya

## Specials

### Neutral B — Devil Blaster
- A laser from his forehead, about f27, about 10–12% (the ground and air versions and the angles differ).
  Can be **angled up or down**.
- Passes through **two opponents** with less damage each time and stops on the third. It is a projectile,
  so it can be blocked and reflected.

### Side B — Devil Fist
- A lunging punch, about f16. A clean hit near him (about 11%) **crumples** a grounded opponent; a late hit
  (about 6%) or an aerial hit launches upward instead.
- In the air: a short forward boost, **not** helpless, but high endlag.
- 13.0.0 removed the footstool infinite after a crumple. That is his only nerf.

### Up B — Devil Wings
- Flies up on wings with directional control, about f12. About 18% on a clean body hit, falling to about 7%
  late.
- **Doesn't leave him helpless**, but its endlag is high, so he can't follow up in the air.

### Down B — Heaven's Door
- A **command grab** in an arc: an uppercut with heavy armor, a leap whose apex hits (about 10%), then a
  drop. Its momentum is steerable. A caught opponent is slammed for about 17%; the fall itself hits for
  about 10%.
- In Rage, a grounded Heaven's Door becomes **Rage Drive** and spends Rage.

## Notable normals and throws

- **Directional tilts** (all lean on leg or upper-body intangibility, so port intangibility per body part):
  - F-tilt **Oni Front Kick** (about f12, 14.5%, lower-leg intangible, steps forward).
  - B-tilt **Flash Tornado** (about f11, 15%).
  - Up-forward **Roundhouse to Triple Spin Kicks** (4 hits, 22%).
  - Down-forward **Tsunami Kick** (2 hits, heavy shield damage).
  - Down-back **Stature Smash** (about f13, **always trips**).
  - Up-back **Jump Side Kick** (13.5%, hops backward).
  - U-tilt **Twin Pistons** (2 hits, upper-body intangible).
  - D-tilt **Nejiri Uraken** (about f16, 15%).
- **Smash attacks all have heavy armor** before the hit:
  - F-smash **Glorious Demon God Fist** (about f25, 26% on the sweetspot, Special Zoom).
  - U-smash **Devil Twister**.
  - D-smash **Lion Slayer** (meteor sweetspot, low knockback growth).
- Aerials:
  - **Nair** meteors, the only nair that does.
  - **Uair** about f4, his fastest aerial.
  - **Dair** is a stall-then-fall whose first hit meteors.
  - **Bair** turns him around automatically.
- Throws:
  - D-throw **Stonehead**: his only combo throw.
  - U-throw **Air Inferno**: the throw fires a beam that can hit others; KOs around 145% at the ledge.
  - B-throw **Steel Pedal Drop**: 14%.
  - Gates of Hell: above.

## Final Smash — Final Blaster

It opens with a Devil Blaster. If that hits, he fires a volley of lasers into anyone caught. It KOs early near
the ledge.

## Version notes

13.0.0: the Devil Fist crumple → footstool loop removed. There were no other balance changes. Read every value
from 13.0.2 (ult.version).

## Verify checklist

1. Jump: a 7-frame jumpsquat (count frames with the frame-advance tool).
2. Jab Mario with a weak jab or a Fox laser: Kazuya doesn't flinch (Tough Body). A strong hit still launches.
3. 1v1: run past the opponent and he turns to face them without input.
4. 623+A fast (just frame): EWGF, with an electric effect, paralysis and a shield break-open. A sloppy input
   gives plain WGF.
5. 623 alone: Crouch Dash. Shoot a projectile at it: it passes through.
6. 623 + held A: Dragon Uppercut. 623+B: Spinning Demon (2 hits).
7. 323 + grab: Gates of Hell sends the opponent behind him.
8. At 100%: the Rage aura appears. Take about 37% more: it ends. Whiff grabs: it ends sooner.
9. In Rage, Rage Drive: super armor through a hit, Special Zoom, and Rage is gone afterwards even if it
   missed.
10. In Rage, grab then buffer a throw: a normal throw, and Rage is kept.
11. Devil Fist on a grounded opponent up close: crumple.
12. Up B offstage: not helpless afterwards, but slow to act.
13. Devil Blaster through three lined-up opponents: it stops on the third.
14. Down-back tilt trips at every %.

## Sources

- https://www.ssbwiki.com/Kazuya_(SSBU)
- https://www.ssbwiki.com/Kazuya_(SSBU)/Neutral_attack
- https://www.ssbwiki.com/Rage_Drive
- https://www.ssbwiki.com/Electric_Wind_God_Fist
- https://ultimateframedata.com/kazuya

## Mechanics audit 2026-12

(SSBWiki's Kazuya (SSBU) page fetched; Tier 4 leads; statuses checked against our code on 2026-12-02. Smash 4: N/A, Kazuya is Ultimate only. The Final Smash is out of scope, PORTING 9.1.)

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Rage starts when he's hit at 100% or more (param rage_damage; percent alone doesn't start it) | Ultimate | IMPLEMENTED | `ult_ft_demon.c` `ult_demon_damage_taken` (claim ult.demon.rage-start, fitted; sp_demon_w38_rage_hit, _p95) | H |
| Rage power 1.1x | Ultimate | IMPLEMENTED | `ult_demon_rage_on` + attack_dmg_mul (claim ult.demon.rage-power, fitted) | H |
| Rage end (points from damage taken and whiffed grabs / down specials), once per stock | Ultimate | MISSING | the rage frame is held above 0 and never counts down or ends (`ult_ft_demon.c`); whether a landed Rage Drive clears it is unchecked | H |
| Rage Drive (down special, 623 held; grab while raged) | Ultimate | IMPLEMENTED | `ult_ft_demon_hold.c`, `ult_ft_demon.c` (claim ult.demon.rage-drive; sp_demon_w38_rage_lw, _623a / _623b verified); the grab route is unrecorded | H |
| 1v1 auto-turn to face the opponent | Ultimate | IMPLEMENTED | n_opponent_lr_1on1 (claims ult.demon.turn-auto verified, -turn-auto-refresh) | H |
| Crouch Dash (623, no button) and its follow-ups: Wind God Fist (A), Dragon Uppercut (A held), Spinning Demon (B) | Ultimate | IMPLEMENTED | `ult_cmd.c` demon_commands (claims ult.demon.command-inputs, -command-shapes; sp_demon_cmdw_*) | H |
| Electric Wind God Fist just-frame input | Ultimate | PARTIAL | the STRICT window is fitted (press on the down-forward tick or one tick after); the game's detector is native code, unread; a press one tick before the down-forward is untested (wiki: a 3-frame window) | H |
| Wavedash (chained Crouch Dashes) | Ultimate | PARTIAL | the shape is recorded (sp_demon_cmdw_wd); the game's stick lag after tick 392 differs | M |
| Command normals: 6N6AB Flash Tornado, 323 + grab Gates of Hell, 4N4 back dash | Ultimate | IMPLEMENTED | claims ult.demon.command-shapes, -walk-back-dash, -catch-command-adjust; sp_demon_cmdw_6n6ab, _323z, sp_demon_w37_4n4 | M |
| Attack cancels | Ultimate | N/A | unlike Ryu, Ken and Terry he has none (wiki) | - |
| Jab into Flash Punch or the 10-hit combo | Ultimate | PARTIAL | the jab, Flash Punch and the combo's start run on the interpreter (claim ult.demon.flash-punch; sp_demon_jab, sp_demon_jabs verified); the full 10-hit string is unrecorded | M |
| Tough Body (armour against low-knockback hits) | Ultimate | IMPLEMENTED | PB-ARMOR-U: his scripts' DAMAGE_POWER armour (up / down smash 6, forward smash and down special 10, two moves ALWAYS) through the generic armour (claims ult.armor.*); sp_demon_armor_usmash / _fsmash | H |
| Heavy armour on forward / up / down smash and Heaven's Door | Ultimate | IMPLEMENTED | PB-ARMOR-U (claims ult.armor.*): sp_demon_armor_usmash / _fsmash record the smashes; the down special's 10 is not recorded | M |
| Heat / health regained through a grab | Ultimate | N/A | not a mechanic of the game (nothing on the wiki); the 2026 brief's "Rage at 60%" is likewise not the game's figure: rage_damage is 100 | - |

Sources: https://www.ssbwiki.com/Kazuya_(SSBU)
