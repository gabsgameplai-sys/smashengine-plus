# Mega Man — mechanics brief

> **Tier 4 (DESIGN §3): unverified, summarised from community wikis.** Claims to check against the
> game files and traces at port time, never facts. Frame numbers are approximate.
> Engine ids: `mega_man` (data/fighters.toml); sm4sh kind `rockman`, ultimate kind `rockman`.

## Smash 4 (target 1.1.7)

### Unique systems
- **Mega Buster ("lemons").** Jab, forward tilt and neutral air all fire the same small pellet
  instead of a melee hit (~2% each). Forward tilt fires while **walking**; holding the button keeps
  firing. On-screen pellet cap (community: 3) — further presses do nothing until one expires.
  Pellets are ordinary projectiles: reflectable, absorbable, pocketable. Lifetime ~18 frames (short
  range). Our sm4sh sweep notes the jab is this article and is not simulated yet.
- **Weapon articles everywhere.** Nearly every move is a Robot Master weapon, many of them
  projectiles: Metal Blade, Crash Bomber, Leaf Shield, Charge Shot (fsmash), Air Shooter (uair),
  Hard Knuckle (dair). Port effort is mostly article logic.
- **Metal Blade is an item.** Once thrown and landed it becomes a pickup any fighter can grab and
  throw (Ultimate: damage differs between spawn throw and item throw, see below).
- **Rush is a stage object** others can bounce on while he's out.

### Specials
#### Neutral — Metal Blade
- Saw blade thrown in any of **8 directions** (stick at release; down-angles work on the ground
  too). One blade per Mega Man at a time; while one exists the move can't make another.
- On hitting a surface/expiring it lies on the ground as an item; re-thrown blade does more damage
  (Smash 4: ~3% spawn, ~5% re-throw — Ultimate reverses this). Blade pierces/multi-hits? — TBD.
#### Side — Crash Bomber
- Fires a slow-ish drill bomb that **sticks** to the first fighter or terrain it touches and blows
  up after ~2 s (multi-hit small explosion, weak diagonal knockback opposite the victim's facing).
- Stuck to a fighter, it **transfers** to anyone who touches that fighter. Hitting a shield deletes
  it. Travel ~60 frames at speed ~2 (Ultimate: speed ~2.4, ~51 frames).
#### Up — Rush Coil
- Rush appears under Mega Man and springs him up. Rush stays on stage for a while; a **second
  bounce** off the same Rush goes higher than the first. Other fighters can bounce on Rush too.
- Mega Man keeps actions after the bounce (not helpless per community knowledge — verify in files);
  Smash 4 has ~30 frames of landing lag on the move (removed in Ultimate).
#### Down — Leaf Shield
- Four leaves orbit Mega Man for ~3 s or until all are used. Each leaf contacting a foe/item/
  projectile damages or blocks it and is spent (Smash 4).
- He can walk, run, jump, **shield, grab and pummel** with it out; any attack or special input
  throws the whole shield forward as a projectile (may vanish before max range).
- Smash 4 activation is very slow (~f50 in Ultimate's comparison data).

### Notable normals and throws
- Up tilt **Mega Upper**: uppercut ~17% clean, ~f6 startup — a tilt with smash-attack power.
- Down tilt: slide. Dash attack: Top Spin (multi-hit).
- Forward smash **Charge Shot**: chargeable buster shot; bigger and longer range when fully charged;
  a projectile (reflectable).
- Up smash **Spark Shock** (multi-hit, ends with a launcher); down smash **Flame Blast** (fire
  pillars on both sides).
- Forward air Flame Sword; back air Slash Claw (multi-hit); up air **Air Shooter** (tornado
  projectile, multi-hit, carries foes up); down air **Hard Knuckle** (fist projectile, meteor on
  clean hit, ~f23 startup).
- Grab uses **Super Arm** imagery; down throw is a low-percent combo starter.

### Final Smash
Mega Legends: fires a Black Hole Bomb (trap hitbox); if it catches someone, a cutscene where four
other Mega Men fire a combined beam.

Sources: https://www.ssbwiki.com/Mega_Man_(SSB4), https://www.ssbwiki.com/Crash_Bomber,
https://www.ssbwiki.com/Leaf_Shield

## Ultimate (target 13.0.x)

### Changes from Smash 4
- Mega Buster pellets last longer (~18 → ~23 frames, more range). Patch 2.0.0 restricted using
  specials out of jab/ftilt chains.
- Metal Blade damage swapped: ~5% when Mega Man fires it, ~3% when thrown as an item.
- Crash Bomber faster (2 → 2.4), shorter life (60 → 51 frames), far less knockback scaling. Stuck
  to **terrain**, it explodes as soon as someone comes near. 13.0.1 raised its damage slightly.
- Rush Coil: no landing lag.
- Leaf Shield: much faster (~f50 → ~f9), less ending lag, and leaves no longer break on hit.
  Patch 3.0.0 cut its shield damage.
- Forward smash: less ending lag, lower max charged damage (~19.5% → ~15%).
- Forward air: much more knockback, less landing lag. Down air landing lag ~24 → ~14. Dash attack
  ~f7, ~12.4% total.

### Final Smash
Mega Legends, same structure (Black Hole Bomb trap then combined beam cutscene).

Sources: https://www.ssbwiki.com/Mega_Man_(SSBU), https://www.ssbwiki.com/Crash_Bomber,
https://www.ssbwiki.com/Leaf_Shield

## Verify checklist
- [ ] Jab, forward tilt and neutral air each fire a pellet; ftilt walks while firing; a pellet cap stops a fourth.
- [ ] Pellets get reflected by Fox's reflector and absorbed by Ness's PSI Magnet.
- [ ] Metal Blade in all 8 directions; a second can't be made while one exists; the landed blade is an item another fighter can pick up and throw.
- [ ] Metal Blade damage: spawn vs re-throw values match the game (they swap between Smash 4 and Ultimate).
- [ ] Crash Bomber sticks to a fighter, explodes ~2 s later; touching the carrier transfers it; hitting a shield deletes it.
- [ ] (Ultimate) Crash Bomber stuck to the floor explodes when someone walks up to it.
- [ ] Rush Coil: second bounce on the same Rush is higher; an opponent can bounce on Rush; check whether Mega Man is helpless after (expect not).
- [ ] (Smash 4) Rush Coil landing lag; (Ultimate) none.
- [ ] Leaf Shield: 4 leaves, ~3 s; Mega Man can walk, jump, shield and grab with it; pressing A or B throws it.
- [ ] (Smash 4) Each leaf breaks when it hits; (Ultimate) leaves persist.
- [ ] Up tilt Mega Upper KOs at tilt-unusual percents; ~f6.
- [ ] Forward smash charge shot is a projectile that grows with charge.
- [ ] Up air tornado and down air Hard Knuckle are projectiles; down air meteors on clean hit.

## Mechanics audit 2026-12
SSBWiki pages fetched 2026-12-02 (summaries only, Tier 4); statuses checked against our code on 2026-12-02.

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Metal Blade: eight-way throw, one blade at a time | Ultimate | IMPLEMENTED | `ult_article.c` (blade_kind); claims ult.rockman.blade, blade-aim; sp_rockman_blade, _bladedir | H |
| Metal Blade as an item anyone can pick up and throw | Ultimate | IMPLEMENTED | PB-U-ITEMS: a blade thrown down sticks in the floor (ult.rockman.blade-stick) and anyone can pick it up with A (ult.item.pickup-status) and throw it as an item (ult.rockman.blade-item-throw); sp_item_rockman_blade_reach, _pickup. The air catch of a blade in flight is open (ult.item.pickup-open) | M |
| Metal Blade | Smash 4 | PARTIAL | PB-S4-MEGAMAN: an item (kind 112) held at his hand, thrown along the stored stick in eight directions, stuck in the floor, its hits (claims sm4sh.rockman.blade-*; sp_rockman_n_* pass); nothing picks it up, Smash 4 has no item module (divergence sm4sh.rockman.blade-pickup) | M |
| Leaf Shield: orbit, block, throw | Ultimate | PARTIAL | orbit and throw equal (claims ult.rockman.leafshield-model, -fly); the leaves' hits on a dashing Fox differ (divergence ult.rockman.w42f-leaf-hit); projectile blocking not traced | H |
| Leaf Shield restrictions (no shield / grab / ledge while held) | Ultimate | IMPLEMENTED | from the lua statuses and the leaf-shield flag (claim ult.rockman.leafshield-fly); not traced separately | M |
| Leaf Shield | Smash 4 | PARTIAL | PB-S4-MEGAMAN: a ported article (orbit, four leaves' boxes, the throw, a hit leaf gone; claims sm4sh.rockman.leaf-*; sp_rockman_lw_hold / _air / _throw pass); the leaves' block of shots is not modelled, a special out of a run's brake is early (divergence sm4sh.rockman.lw-brake) | M |
| Rush Coil: spring, second bounce higher, others can use it | Ultimate | PARTIAL | the coil, squat and spring equal (claims ult.rockman.rush-coil, rush-coil-article); a second bounce and another fighter's bounce are not traced | H |
| Rush Coil | Smash 4 | PARTIAL | ground and air (the rider stopped and lifted, the coil falling below him, the spring's 9 / 9.27; claims sm4sh.rockman.rush-launch, -fall, -air); the second landing on the coil is the shared spring bounce (divergence sm4sh.rockman.rush-open) | H |
| Crash Bomber: stick to a fighter, timer, explode; Ultimate early burst on contact | Ultimate | PARTIAL | flight, stick joint, explosion equal on a still Fox (claims ult.rockman.crashbomb-*); the contact on a moving Fox is a record off (divergence ult.rockman.crashbomb-contact, claim crashbomb-point open) | H |
| Crash Bomber transfer between fighters | both | MISSING | no transfer rule found in either engine | L |
| Crash Bomber | Smash 4 | PARTIAL | sticks with a fixed offset (`sm4sh_damage.c` S4_EFFECT_STICK, `sm4sh_weapon.c`); the explosion hits once where the game hits twice (divergence sm4sh.rockman.crash-explode) | H |
| Mega Buster pellets (jab, forward tilt, neutral air) | Ultimate | IMPLEMENTED | Rock Buster article (claims ult.rockman.buster-flight, buster-merge, arm-article) | H |
| Mega Buster pellets | Smash 4 | PARTIAL | kSimpleWeapons "rockbuster" (claim sm4sh.rockman.buster); walk-fire forward tilt leaves its status (divergence sm4sh.rockman.ftilt-open) | H |
| Three-pellet on-screen limit | both | MISSING | no count limit found | L |
| Forward smash Charge Shot (grows with charge) | Ultimate | MISSING | no rockman charge-shot article in `ult_article.c` | M |
| Forward smash Charge Shot | Smash 4 | PARTIAL | kSimpleWeapons "chargeshot": an approximate straight projectile | M |

Sources: https://www.ssbwiki.com/Mega_Man_(SSB4), https://www.ssbwiki.com/Mega_Man_(SSBU)
