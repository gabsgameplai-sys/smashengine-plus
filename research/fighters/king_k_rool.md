# King K. Rool (Ultimate) — mechanics brief

> **Tier 4** (DESIGN §3): community sources, unverified against the game. Not a claims.toml entry. Frame
> numbers are approximate; exact values come from the game files at port time. Engine kind: `krool`
> (data/fighters.toml). Written 2026-10-04.

## At a glance

Super-heavyweight with three unusual systems: **belly super armor** with its own HP that cracks, breaks and
regenerates; a **crown boomerang** that becomes an item opponents can pick up if he doesn't catch it; and a
**cannon** whose kannonball he can vacuum back and refire, or suck in an opponent. Plus a counter that is
also a reflector, and a down throw that buries.

## Unique systems

### Belly super armor
- On specific frames of specific moves the belly carries **super armor** (not damage-threshold armor): hits
  to the belly don't flinch K. Rool.
- The armor has **~18 HP**. Damage taken by the belly while armored is **split 50/50** between K. Rool and the
  armor, so it effectively absorbs ~36% of incoming damage before breaking.
- When it breaks, K. Rool is **stunned (dizzy)** like a shield break, briefly. The belly shows cracks as it wears.
- Regenerates slowly (~0.3 HP per second). Check at port whether it resets on respawn (likely).
- Only hits that land on the **belly** hurtbox are armored; head/limbs flinch normally. Some of the same moves
  have head intangibility.
- Armored frames (frame data): ftilt 5–11, dash attack 7–28, up smash 6–19 (head intangible 6–11), down smash
  8–21, nair 6–30, uair 7–20 (head intangible 7–13), dair 14–25.
- Gut Check is separate: countering doesn't wear the armor, and it can counter hits that would break it.

Sources: https://www.ssbwiki.com/King_K._Rool_(SSBU), https://ultimateframedata.com/king_k_rool

## Specials

### Neutral B — Blunderbuss
- Startup ~25, total ~65. Fires a **kannonball** straight ahead; it slows and vanishes after ~2 s (about 3/4 of
  FD). 13%, KOs ~130–150%. **One kannonball at a time**, re-available ~2.5 s after the last vanishes.
- **Hold** special (past ~frame 25; vacuum from ~frame 31, the move transitions at ~50) to **vacuum** for up to
  ~2.5 s. The vortex is a command grab:
  - Sucking in **his own kannonball** reshoots it (can't be cancelled): 17%, more knockback. During frames ~16–21
    of the reshoot he chooses the direction: **forward, up or backward**.
  - Sucking in an **opponent** (prioritised over the ball) shoots them out: 12%, the victim intangible until
    hitstun ends.
  - Other players' projectiles can't be reshot. A reflected kannonball that comes back resets to the base
    damage when reshot.
- K. Rool can move/drop through platforms while vacuuming (ledge-trap tool).
- 6.0.0: faster reshoots and a search box that collects the ball more easily.

Sources: https://www.ssbwiki.com/Blunderbuss

### Side B — Crownerang
- Startup ~27, total ~63. Throws the crown forward as a boomerang that returns.
- **Damage-based armor** frames ~6–63 against hits under 12% (accumulating: prior hits × 1.2 + last hit > 12
  breaks it).
- **Catch**: returning to K. Rool, he catches it (17-frame catch; ~30 frames of leeway to pick it up lag-free).
- **Missed crown**: lands and becomes an **item** opponents can pick up and throw (~9%); K. Rool can't use it as
  a throwing item, only reclaim it (27-frame pickup). It respawns on his head after **~12 s** or when he touches
  it. Without the crown he can't use Crownerang (check what side B does then at port).
- Only a reflector stops its flight; transcendent moves pass through it.
- A giant-crown glitch (via Yoshi's Egg Lay) was fixed in 3.0.0.

Sources: https://www.ssbwiki.com/Crownerang

### Up B — Propellerpack
- Startup ~11; rises for a long time with multi-hit propellers (re-hit every ~14 frames) above him.
- Left/right steers diagonally but shortens the airtime.
- Can't be cancelled; if he misses the ledge he keeps rising to the end. Pressing **down** drops into special fall
  early. Landing lag ~30 (29 when cancelled with down).
- No armor; the propellers don't clash with projectiles/items, so it's gimpable.

Sources: https://www.ssbwiki.com/Propellerpack

### Down B — Gut Check
- Counter and reflector in one. Intangible ~frames 4–15, counter window ~5–28.
- Counter **1.5×** the incoming damage, **minimum 12%**. Reflected projectiles also ×1.5. A point-blank
  projectile both triggers the counter and comes back, hitting twice.
- Only hits to the **stomach** trigger it; head and feet are vulnerable.
- In the air it stops all momentum. ~34 frames of end lag.

Sources: https://www.ssbwiki.com/Gut_Check

## Notable normals and throws

- **Down throw**: ~40 startup; **buries** the opponent, the bury lasting longer at higher % — confirms into
  utilt/dash attack for KOs from ~125%.
- **Up throw**: ~67 startup; launches him up and slams — the most damaging throw (~20% in 1v1), KOs ~160%.
- **Back throw**: KOs ~124% at the ledge.
- Moves listed above with belly armor; fair (~11 startup) has an odd model-scaling quirk in frame data notes.

## Final Smash — Blast-o-Matic

K. Rool fires a blast at the stage; caught opponents go into a cinematic aboard his ship and the Blast-o-Matic
fires, launching them. Details at port.

## Version notes

3.0.0 crown glitch fix; 6.0.0 Blunderbuss reshoot faster and easier to collect. Other balance changes exist
(see SSBWiki's version history). Data is 13.0.2.

## Verify checklist

1. Hit K. Rool's belly during dash attack with a strong move: no flinch, belly cracks, he takes half.
2. Keep hitting the armored belly: after ~36% total, the armor breaks and he's dizzy.
3. Head hit during up smash startup passes through (intangible); a foot hit flinches.
4. Belly armor regenerates over time (cracks disappear).
5. Blunderbuss: only one kannonball at a time; holding vacuums.
6. Vacuum the ball: reshoot forward/up/back chosen with the stick; 17% instead of 13.
7. Vacuum a nearby opponent: sucked in and shot out for 12%.
8. Crownerang returns and is caught; walking away so it lands drops it as an item.
9. An opponent picks up the crown and throws it; K. Rool walks over it to reclaim, or it returns after ~12 s.
10. Crownerang's armor: a jab doesn't interrupt the throw.
11. Propellerpack: down cancels into special fall; steering shortens the flight.
12. Gut Check: hit to the belly counters at 1.5× (min 12); hit to the head doesn't; a projectile reflects.
13. Down throw buries; bury lasts longer at high %.
14. Gut Check vs. a move strong enough to break the belly armor: still counters, armor untouched.

## Sources

- https://www.ssbwiki.com/King_K._Rool_(SSBU)
- https://www.ssbwiki.com/Blunderbuss
- https://www.ssbwiki.com/Crownerang
- https://www.ssbwiki.com/Propellerpack
- https://www.ssbwiki.com/Gut_Check
- https://ultimateframedata.com/king_k_rool

## Mechanics audit 2026-12
(SSBWiki King K. Rool (SSBU) page fetched 2026-12-02; Tier 4; statuses checked against our code on 2026-12-02. Ultimate only. Our code calls the down special "Belly Armor" (SPECIAL_LW, the counter), and this page calls it Gut Check. The passive belly armour on normals is a separate mechanic.)

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Passive belly super armour on f-tilt, dash attack, up/down smash, n-air, up-air, d-air | Ultimate | IMPLEMENTED | PB-U-KROOL-BELLY: the waist shield (FIGHTER_KROOL_INSTANCE_WORK_ID_FLAG_REQUEST_WAIST_SHIELD_ON, eleven scripts incl. the side taunts), a capsule on the belly; a hit on it deals half with no reaction and stops both 16 at least (`ult_krool_waist.c`, `ult_damage.c` waist_hit; claims ult.krool.waist-shield, -shape, -hit; sp_krool_belly_absorb, _usmash, _gut) | H |
| Belly HP (18, half of each hit), regeneration, crack stages, break into a stun | Ultimate | IMPLEMENTED | PB-U-KROOL-BELLY: life 18.01 less each hit's halved damage, 0.08 back every 30 frames, the break's stop and SHIELD_BREAK_FLY (`ult_krool_waist.c`; claims ult.krool.waist-life, -break; sp_krool_belly_break). The cracks' visibility set changes but the crack meshes stay hidden and the flash has no colour (divergence ult.krool.waist-left) | H |
| Gut Check: counter on the belly, 1.5x, chosen side | Ultimate | IMPLEMENTED | `ult_damage.c` (hit_st 495), `ult_hit.c`; claims ult.krool.belly, -belly-end; sp_krool_lw_ctr | H |
| Gut Check reflecting projectiles | Ultimate | PARTIAL | no scenario sends a projectile into it | M |
| Crownerang out and back, hits both ways, staleness | Ultimate | IMPLEMENTED | `ult_ft_krool_art.inc`; claims ult.krool.crown, -crown-stale; sp_krool_s_hit2 | H |
| Crown caught only when K. Rool can take it | Ultimate | PARTIAL | the article always vanishes two frames into the return and is caught only when he stands in WAIT (`ult_ft_krool_art.inc`) | M |
| Missed crown dropped as an item anyone can throw; crown back after 12 s or on touch | Ultimate | MISSING | no dropped state; Ultimate has no item pickup | M |
| Crownerang throw armour | Ultimate | IMPLEMENTED | PB-ARMOR-U: the generic armour reads the status code's `set_no_reaction_mode_status` behind FIGHTER_KROOL_STATUS_SPECIAL_S_FLAG_ENABLE_SUPER_ARMOR (claims ult.armor.*); not recorded | L |
| Blunderbuss: cannonball, one at a time, cooldown | Ultimate | IMPLEMENTED | `ult_article_tier3.h` ironball; claims ult.krool.ironball, -air-ball-spawn; sp_krool_n_hit / _n_hold | H |
| Blunderbuss suction: pulls the ball or a fighter back in and fires it forward, up or back | Ultimate | PARTIAL | the hold status runs on the interpreter (sp_krool_n_hold), but the cannonball article has only SHOOT / HOP / END, so it can't be sucked in and refired, and no trace sucks in a fighter | H |
| Propellerpack flight, steering, fast-fall to helpless | Ultimate | IMPLEMENTED | sp_krool_hi_hit, _s_up whole; the backpack article itself is not made, so the fighter's boxes carry the hit (claim ult.krool.backpack open) | M |
| Blast-o-Matic | Ultimate | N/A | Final Smash | L |

Sources: https://www.ssbwiki.com/King_K._Rool_(SSBU)
