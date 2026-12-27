# Probe trace format (all games)

Every probe (`probes/<platform>/`) produces the same two things, so `tools/tracediff.py` and the
engine's trace export work for every game.

## 1. Input script (what to play)

Plain text, one directive per line, `#` comments. It's the format `probes/n64/ssb64_probe.c`
already implements, extended where a game needs more:

```
fighters <p0> [<p1> [<p2> [<p3>]]]   game's own fighter names, lowercase; "-" = empty port
stage <name>                          game's own stage name, lowercase
skip_entry                            fighters start in their idle/fall state, no entrance animation
items off                             (default) no items; probes should force items off
items on                              (Smash 4) the match's item switch as the demo route leaves it (every item, frequency 2)
items only <switch> ...               (Smash 4) items on with only these item switches (param/ui/ui_item_switch_db.bin's switch
                                      numbers: 36 Beam Sword, 40 Home-Run Bat, 46 Bob-omb, 56 Smart Bomb, 31 Ray Gun, 10 Maxim
                                      Tomato, 11 Heart Container, 12 Food, 4 the containers)
items freq <n>                        (Smash 4) the rules' item frequency byte (GameInfo +0x48; the demo's 2)
percent <port> <value> [<tick>]       set the fighter's damage, in the game's own units, at the start of
                                      <tick> (default 0, before the first tick runs), before that tick's inputs
dummy <port>                          the port is a no-input dummy: controller held neutral every tick, no
                                      input lines allowed for it, and no CPU control where the game has one
human <port>                          (Smash 4, Ultimate) the port is a human player where the probe's route would
                                      make it a CPU (their demo routes); in a Smash 4 or Ultimate trace its input lines
                                      drive it as port 0's do, with no CPU AI behind them (Ultimate: Eden's player 2
                                      connected, probes/switch/NOTES.md "Stock matches")
gamepad                               (Smash 4) port 0's input lines are the GamePad's raw sample, read through the
                                      game's own controls mapping instead of written after it (claim
                                      sm4sh.input.gamepad-probe): GamePad letters (Z and l = ZL, r = ZR, S = +), raw
                                      sticks; lands 1-2 ticks after the line, hold every input 2 ticks or more
tapjump off <port>                    (Smash 4) the port's input source loses its tap-jump bit (0x8000) every tick
place <tick> <port> <x> <y> <facing>  (Ultimate) the playtest's place (docs/PLAYTEST.md "place") of that fighter in
                                      <tick>'s frame, after that tick's record: record <tick>+1 shows it standing at
                                      (x, y) facing ±1; ultimatesim applies it through our app's sim_place_fighter
<tick> <port> <buttons> <stick_x> <stick_y> [<cstick_x> <cstick_y> [<l_analog> <r_analog>]]
```

Match options, for `tools/emu_match.sh` (§4; traces leave them out and keep each probe's defaults, but for Ultimate's
`stocks`, which a trace may carry: the probe records each fighter's `x.ultimate.stocks` and `standing` and ultimatesim
plays the stock rules; probes/switch/NOTES.md "Stock matches"):

```
stocks <n>                            stock count (default: the probe's own: 4 Melee, 3 Brawl, SSB64's boot state,
                                      Ultimate's timed rule set)
time <minutes>                        time limit, 0 = none
cpu <port> [<level>]                  the port is a CPU, level 1-9 (default 3)
costume <port> <n>                    the port's costume, the game's colour index
items on                              leave the items as the game has them (default off)
```

A probe that can't apply one accepts it and says so in `emu_match.sh` (§4).

- `<tick>` counts game ticks from the first gameplay tick the probe observes in the match
  (countdown included). Inputs hold until the next line for that port. Input lines go in tick order
  (the SSB64 probe refuses a script whose ticks go back, as it does an unknown directive such as
  `ticks`: "probe init failed"; give the length with `smdev trace --ticks`).
- `<buttons>`: `-` or letters. `A B X Y Z R L S` (start), `U D l r` (C-up/down/left/right,
  64 only), `d u` (d-pad down/up); on Brawl and Ultimate `l r` are the d-pad's left/right. Probes ignore buttons their controller lacks.
- Sticks use the game's own raw range, e.g. ±80 for SSB64 or −128..127 for GameCube. The probe
  writes them into the game's own controller state at the start of each game tick, so the game
  reads exactly these values on exactly this tick.

## 2. Trace (what happened)

JSONL, one object per game tick, written at the **start** of each tick and describing the state
the previous tick left:

```json
{"tick": 412, "game": "melee", "rng": [{"site": "...", "value": 123}], "game_status": 1,
 "fighters": [ {
   "port": 0, "char": "fox",
   "state": 20, "state_name": "Dash", "state_frame": 3,
   "anim_frame": 3.0, "anim_rate": 1.0,
   "pos": [x, y, z], "facing": 1, "ground": true,
   "vel": {"self": [x, y], "knockback": [x, y], "ground": x, "...": "..."},
   "jumps_used": 0, "percent": 0.0, "hitlag": 0, "hitstun": 0,
   "stick": [x, y], "buttons": 0,
   "ecb": {"top": y, "bottom": y, "left": x, "right": x},
   "x": { "...game-specific fields..." }
 } ] }
```

Rules:
- **Values are the game's own**, in its own units, with floats printed `%.9g`. No conversion in
  the probe; the engine's per-game mapping handles units and names.
- `state` is the game's native action or status id. `state_name` uses the community name where
  one exists. `state_frame` is frames since the state began, as the game counts it.
- `vel` holds every velocity component the game keeps separately, named after the game's own
  fields or energies. That's the raw material for the core's kinetic channels.
- `rng` lists **every** call to the game's gameplay RNG during the tick, in order, with a
  `site` (caller address or function name) and the returned value. It's the first oracle
  point (ARCHITECTURE §5.1). If the game's RNG is too hot to log every call, log per-site counts
  and document it.
- Anything else goes in `x`, namespaced so the core never depends on it.
- A field the probe can't read yet is **omitted**, never faked.
- Brawl's `x.brawl` (brawl_probe.c `dump_fighter`) carries the energies' on/off mask, `situation`
  (0 ground, 1 ledge, 2 air, 5 out of play: Dead / Standby), `motion_kind`, the hitlag and hitstun work
  variables, `cliff_no_catch_frame` (Int_Cliff_No_Catch_Frame, LA-Basic 2: the regrab lockout a ledge
  catch needs at 0), the shield, and the ground shape `ecb_rhombus` (`center` = the pre-correction
  position's x and the side points' y, `x18` = full width, `height`). While a fighter's whole body is
  off (state 3: Dead, Standby, the revival platform) `body` and the hurtboxes' `state` are omitted.
- Ultimate's `x.ultimate.cliff` (probes/switch/plugin/src/trace.rs; NOTES.md "Ledges"): `count`
  (INT_CLIFF_COUNT, catches since the ground), `no_catch` (INT_CLIFF_NO_CATCH_FRAME), `catch`
  (FLAG_CATCH_CLIFF), `xlu` (FLAG_CLIFF_XLU: the next CliffWait gets the timed intangibility),
  `air_frame` (INT_FRAME_IN_AIR), `w` (status work ints 0x11000004-7: the cliff statuses' counters,
  e.g. CliffWait's rest time), `ecb` (GroundModule get_up/down/left/right_pos: the ground shape's four
  points, [x, y] each), `box` (the ground module's cliff-check inputs: `org`, `lr`, `kind`, vectors `a`,
  `b`, `c`, `cmode`, `cvec`, `coff`, `found` = a ledge held; raw offsets, research only) and `pos`
  (GroundModule::hang_cliff_pos, only while is_status_cliff). The revival: `state` Dead (0xB5), Standby
  (0x1D6), Rebirth (0xB6); the body's invincibility timer is in `body.invincible`.

## 2.1 Hits (DESIGN §5 step 3)

Hit data extends the same record. Everything is optional per game: a probe logs what it can read
and omits the rest. Positions are world space in the game's units; angles are the game's own
(degrees as stored, 361 = Sakurai angle, etc.); ids are the game's own slot indices.

**Per fighter**, alongside the movement fields:

```json
"hitboxes": [ { "id": 0, "group": 0, "bone": 12, "pos": [x, y, z], "pos_prev": [x, y, z], "size": 120.0,
                "damage": 3, "angle": 361, "kbg": 100, "bkb": 0, "wkb": 0, "element": 0,
                "shield_damage": 0, "flags": ["ground", "air", "clank"], "hit": [1],
                "x": {"<game>": {...}} } ],
"grabboxes": [ same shape as hitboxes, for the game's grab/catch collisions ],
"hurtboxes": [ { "id": 0, "bone": 2, "shape": "capsule", "a": [x, y, z], "b": [x, y, z], "size": 2.5,
                 "state": "normal", "x": {...} } ],
"body":   { "state": "normal", "intangible": 0, "invincible": 0 },
"shield": { "active": false, "health": 60.0, "size": 1.0 },
"stale":  { "queue": [ {"move": 12, "instance": 3}, ... ], "next": 2 }
```

- `hitboxes`: **active** hitboxes only, in slot order. `pos` is the position the game tests this
  tick and `pos_prev` last tick's, when the game sweeps. `size` is the radius (or the game's size
  value). `hit` lists the ports this hitbox (or its group) has already hit and won't hit again.
- `hurtboxes`: `shape` is `capsule` (`a`, `b` world endpoints, `size` radius) or `box` (SSB64:
  joint-space `offset` and `size` plus the joint's world `pos`). `state` is `normal`,
  `invincible` (hit connects, no damage) or `intangible` (no collision).
  Melee stores a capsule's ends lazily (`lbColl_8000805C`, `lbColl_800083C4`): the probe shows
  them as the game last computed them, which is on the first hit test of the tick or at the end
  of procCollResolve, so capsules an attack tested keep the pose before a motion change that
  tick and the rest show the new one. Melee's `shield.x.melee.pos` is likewise the position of
  the last test that reached the shield (0 before any).
  Brawl's capsule ends are the collision parts' clCapsule ends, from the model's world matrices
  after the frame's animation, blend and leg IK (brawl_probe.c `cl_shape`); a hitbox's `pos` /
  `pos_prev` are its clSphere's this-frame and last-frame centres (equal on its first frame and
  in hitlag). A thrown fighter's boxes on the throw's frame are still its thrown pose.
- `body`: the fighter-wide hurtbox state and remaining timers, where the game keeps them.
- `shield.size` is what the game stores (a radius or a scale). `health` in the game's units.
- `stale`: the game's move-staleness queue for this fighter as the attacker, newest last or with
  `next` = the slot written next, as the game keeps it.

**Per tick**, a top-level `events` list (omitted when empty), in the order the game produced them:

```json
"events": [
  {"type": "hit",    "attacker": 0, "victim": 1, "hitbox": 0, "hurtbox": 3, "damage": 3},
  {"type": "clank",  "attacker": 0, "victim": 1, "hitbox": 1, "victim_hitbox": 0},
  {"type": "shield", "attacker": 0, "victim": 1, "hitbox": 0, "damage": 12},
  {"type": "grab",   "attacker": 0, "victim": 1, "hitbox": 0},
  {"type": "damage", "attacker": 0, "victim": 1, "damage": 3, "knockback": 34.2, "angle": 361,
   "launch_angle": 0.698, "hitlag": 6, "hitlag_attacker": 6, "hitstun": 18, "launch": [x, y],
   "di": [sx, sy], "sdi": [dx, dy], "x": {...}}
]
```

- Detection events (`hit`, `clank`, `shield`, `grab`, and game-specific ones such as `reflect`)
  are logged where the game records the contact, before it resolves anything. `damage` is the
  hitbox's damage as it will be applied (after staling where the game stales at that point).
- `damage` events are the resolution on the victim: percent added, knockback magnitude (the
  game's own, after crouch-cancel/armor where it applies them, raw value in `x`), the hitbox
  angle and the resolved launch angle (radians where the game computes it), hitlag frames for
  victim and attacker, hitstun frames, launch velocity, and the DI/SDI inputs the game applied.
  Throws produce `damage` events too, with `"source": "throw"`.
- Games that apply DI when hitlag ends (Melee and later) log it as a `di` event on that tick:
  `di` (the stick the game read), `launch` (velocity after DI), `asdi` (position nudge), and the
  velocity before DI in `x`. Each SDI nudge during hitlag is an `sdi` event with the offset in
  `sdi`. A clank that sends a fighter into its rebound is a `rebound` event on that fighter.
- Melee's inert hitboxes (element Inert: Raptor Boost's catch) deal nothing; the one whose inert
  hitbox touched a fighter's hurtbox or shield keeps it in `Fighter.unk_gobj`, which its
  `hurtbox_detect_cb` reads in procCollResolve. The probe reads it at that resolve's entry and logs
  a `detect` event (`attacker` = the hitbox's owner, `victim` = the fighter touched), after the
  tick's detection events.
- Where the game resolves shield hits per fighter (SSB64's `ftMainProcParams`), the defender's
  outcome is a `shield_resolve` event (shield damage taken, hitlag, health before/after in `x`)
  and the attacker's is `shield_push` (or `rebound` after a clank), with its hitlag.
- SSB64 also logs the match-wide move counter at the top level as `x.ssb64.motion_count`
  (`gFTManagerMotionCount`). Staling compares move instances by it, so a sim starts from it.
- Fields are read when the game computes them. A value only readable at the end of the tick says
  so in the game's `x` (e.g. `"read": "tick_end"`).
- `attacker`/`victim` are ports. A projectile or item attacker (§2.2) adds `attacker_item` (its
  item `id`) and keeps `attacker` as its owner's port; another non-fighter attacker (stage) is
  `{"kind": "weapon", ...}` in `x` with `attacker` omitted.
- Melee's reflector logs a `reflect` event when an item meets a fighter's reflect bubble
  (`attacker_item`, `attacker` = the item's owner before the reflect, `victim` = the reflector,
  `hitbox`), and each fighter carries `"reflect": {"size": r, "x": {"melee": {"pos": [...]}}}`
  while its bubble is up (`Fighter.reflect_hit`, as last computed).
- Melee's absorber logs an `absorb` event when it takes an item (`it_8026FAC4` called with mode 6 by
  `ftColl_8007925C`'s absorb branch): `attacker_item`, `attacker`, `victim` = the absorbing fighter,
  `hitbox`, `damage`.
- Brawl's reflector logs a `reflect` event when a weapon turns on a fighter's reflector
  (`Fighter::notifyEventCollisionReflector`): `attacker_item` the weapon's id, `attacker` its owner
  at the tick's start (before the hand-over), `victim` the reflector, no `hitbox`. A fighter whose
  reflector part is on carries `"reflect": {"active": true, "size": r, "x": {"brawl": {"pos": [...]}}}`
  (the reflector module's clSphere: radius x |scale|, the scale's sign being the facing).

## 2.2 Items (projectiles and articles)

Games whose projectiles and articles are entities of their own (Melee: items; SSB64: weapons;
Brawl: articles) log them per tick in a top-level `items` list, in spawn order (omitted when
empty):

```json
"items": [ { "id": 3, "kind": 54, "kind_name": "fox_laser", "owner": 0, "state": 0,
             "anim_frame": 0, "pos": [x, y, z], "vel": [x, y, z], "facing": 1, "ground": false,
             "lifetime": 12, "hitlag": 0, "hitboxes": [ same shape as a fighter's ],
             "x": {"melee": {"vars": [u32, ...], "damage_dealt": 0}} } ]
```

- `id` is the game's own spawn serial (Melee `Item.x1C`, the match-wide counter `it_804D6D10`),
  so an item keeps its id for its life and events can name it after it's gone. Items the game
  spawns for presentation only still take a serial; a sim that doesn't create them must still
  count them so later ids line up.
- `kind` / `kind_name` are the game's item kind; `owner` the owning fighter's port (-1 none);
  `state` the item's own state index; `lifetime` its life timer (Melee `xD44_lifeTimer`).
- `hitboxes` are the item's active ones (Melee `Item.x5D4_hitboxes`), `hit` listing the ports
  each has recorded (a record with a rehit timer lapses when it runs out).
- `x.melee.vars` is `Item.xDD4_itemVar` as raw big-endian words (floats unconverted, so no NaN
  can reach the JSON); `damage_dealt` is `xC34`.
- tracediff's `melee` profile skips item kinds a sim doesn't model (`ignore_items`); today the
  blaster guns (74, 75), Sheik's held needles and vanish effect (80, 86), Peach's parasol (103) and
  Yoshi's Story's Shy Guys (210, research/melee/divergences.toml melee.story.shyguys).
- Brawl's items are its Weapons (`Weapon::activate` .. `deactivate`), wnSimple (kind 133, effects)
  left out. `id` is the probe's own activation count (the game has no match-wide serial), so a
  sim creates every logged article, presentation ones included (Fox's blaster, kind 30). `kind` is
  the weapon kind (+0xB8), `owner` the team module's owner task's port (a reflect changes it),
  `state` the status, `anim_frame` the motion frame, `lifetime` LA-Int 4 (Life), `hitboxes` the
  attack module's active parts; `x.brawl` has `motion_kind` and `article` (the owner's article id,
  +0xC0). tracediff's `brawl` profile ignores kind 30.
- Melee's `fighters` list leaves out the sleeping half of Zelda / Sheik (`Fighter.is_sleeping`):
  it is not in the match, and its port would repeat the active one's.
- A Melee player with two fighters (ARCHITECTURE §2.9) has a record per fighter in play, in
  `player_slots[port].player_entity[sub]` order: the Ice Climbers are `popo` (`x.melee.sub` 0) then `nana`
  (1), both with the port; Zelda/Sheik keep their creation index as `sub` across transformations (the
  one picked is 0), the sleeping one left out, so a transformation shows as the record's `char` and
  `sub` changing. A sleeping Nana (KO'd while Popo plays on) is left out the same way. Hit events name
  the second fighter with `attacker_sub` / `victim_sub` (absent: 0); the stale-move table is the
  player's and is dumped on sub 0 only. tracediff's `melee` profile compares `char`, `port` and
  `x.melee.sub` exactly. Nana's `stick`, `buttons`, `x.melee.cstick` and `x.melee.trigger` are her CPU
  pad after procInput (an s8 over 127 or 128), which is how meleesim feeds her CPU AI's pad when she is
  out of sync (oracle point `partner.cpu`). The probe needed no change for any of this: it already
  walked every sub fighter of a port (`K_PL_MAX_SUB_FIGHTERS`). The scenario script's `fighters` line
  names the Ice Climbers `poponana` (CKind_PopoNana) and the probe's `percent` directive sets both.
- SSB64's fighter-made items (Ness's PK Fire pillar; `itManagerMakeItem` is hooked) are listed after the weapons with
  `kind` = 0x20 + nITKind (the pillar: 52) and the same serial counter; their hitboxes come from the ITAttack
  records and `ITAttributes` (probes/n64/ssb64_probe.c `dump_item_entry`).
- SSB64's weapons (probes/n64/ssb64_probe.c `dump_items`) are the weapon link's GObjs, in its order
  (spawn order). The game numbers none, so `id` is the probe's own spawn serial: the n-th weapon
  `wpManagerMakeWeapon` returns in the battle is id n (from 0), and the engine counts its weapons the
  same way (SSB64World.weapon_serial). `kind` is nWPKind, `owner` `WPStruct.player` (the reflector's
  after a reflect; -1 for none), `facing` lr, `ground` ga, `hitlag` is_hitlag_weapon. There is no
  `state` (weapons have none) and no top-level `lifetime`: kinds that never set it (the blaster) leave
  the recycled struct's word, so it is only in `x.ssb64.lifetime`. `hitboxes` are `attack_pos[i]` for
  i < attack_count while attack_state isn't Off, `damage` staled (wpMainGetStaledDamage), `hit` the
  fighter ports with a hurt or shield record. `x.ssb64`: the base damage, stale, priority,
  interact_mask, the `can` bits (setoff, rehit_fighter, hop, reflect, absorb, shield),
  motion_attack_id / motion_count, group_id, lifetime, vel_ground, floor_line, the DObj's rotate and
  scale, attack_state and the records (`victim` port or `victim_item`, the GMHitFlags word).
- SSB64's weapon contacts name the weapon's owning port as `attacker` and its id as `attacker_item`,
  logged at the entry of the game's handlers: `hit` (ftMainUpdateDamageStatWeapon), `shield`
  (...ShieldStatWeapon), `reflect` and `absorb` (...ReflectorStatWeapon / ...AbsorbStatWeapon, before
  the owner swap; no `hitbox`, the handler isn't told which; `x.ssb64.damage_resist` is the
  reflector's), `clank` with a fighter's hitbox (...AttackStatWeapon: `hitbox` the weapon's,
  `victim_hitbox` the fighter's) and weapon against weapon (wpProcessUpdateAttackStatWeapon: also
  `victim_item`). A fighter whose reflector is up (`is_reflect`) carries `"reflect": {"active": true,
  "size": ...}` with its FTSpecialColl (kind, joint, offset, joint-space size, damage_resist) in
  `x.ssb64`. tracediff's `ssb64` profile compares the items as `melee` does.

- Ultimate (probes/switch/plugin/src/items.rs) lists its weapons the same way. `id` is the probe's
  spawn ordinal in the run (the game reuses battle object ids); presentation-only kinds (Fox's blaster
  gun, kind 89) count from 1000 so the modelled ones line up; tracediff's `ultimate` profile ignores
  kind 89. `state` is the weapon's status kind, `anim_frame` its motion frame, `lifetime`
  WEAPON_INSTANCE_WORK_ID_INT_LIFE, `owner` the port its hits score for (the fighter of its
  TeamModule team: a reflect changes it). A weapon appears the record after the frame that made it.
  `x.ultimate` carries `object_id`, `spawner` (the port that made it), `motion`, `init_life`,
  `founder`, `link_owner`, `attack_serial`, `team`, `hit_team`, `visible`, `kinetic_type`,
  `situation` and `power_mul` (AttackModule's power multiplier: a reflect's attack_mul lands here, the
  hitbox's `damage` stays unmultiplied).
- Ultimate's reflector: each fighter carries `"reflect": {"active": true, "size": r, "x": {"ultimate":
  {"pos": [...], "group", "attack_mul", "speed_mul", "life_mul", "limit"}}}` while ReflectorModule's
  shield is up; a `reflect` event (`attacker_item`, `attacker` = the item's owner before, `victim` =
  the reflector, `x.ultimate.owner_after`; no `hitbox`) on the frame the weapon turns. A weapon's `hit`, `shield` and `clank`
  events carry `attacker_item`; a hit of no knockback (no damage status, no damage log) is logged from
  the percent with `x.ultimate.no_reaction`.
- Smash 4 (Cemu probe, 1.1.7): the items are the weapon pool's live entries (Fox's blaster gun
  `fox_blaster` 26, his bullet `fox_blaster_bullet` 27, his entrance Arwing 29). `id` is the
  probe's own serial, counted from 0 at the match's first traced tick in the order it first sees
  each weapon (the game's battle object id is `0x10000000 | slot << 16`, reused as slots free up),
  so the entrance Arwing and every blaster gun take ids too; a sim that doesn't create them counts
  them. `owner` is the port of the posture module's owner object (a reflect makes it the
  reflector's); `state` the weapon's status kind; `lifetime` its instance int 4 (frames of life
  left); `hitlag` its stop counter. `x`: `sm4sh.slot` (pool slot), `sm4sh.motion`,
  `sm4sh.situation`, `sm4sh.prev_pos`, `sm4sh.work_int` (instance ints 0..5), `sm4sh.spawner`
  (the port that generated it; a reflect keeps it), `sm4sh.attack` (the attack module's words),
  and after a reflect `sm4sh.reflected_by` (the reflector's port) and `sm4sh.reflect_mul` (its
  damage and speed multipliers). Hitboxes carry `x.sm4sh.radius` and, for a capsule,
  `x.sm4sh.sweep` (the second centre minus the first).
- Smash 4's events: a hit by a weapon names it (`attacker_item`, `attacker` = its owner's port).
  A weapon hit with no knockback (Fox's lasers) doesn't flinch, so the damage module logs nothing:
  the probe reads it from the attack module's hit bits and gives `damage` as the victim's percent
  change. A `reflect` event (`attacker` = the owner before the reflect, `attacker_item`, `victim`
  = the reflector) comes from the reflector module's "reflected this tick" bit, and a fighter
  whose reflector is up carries `"reflect": {"active": true, "x": {"sm4sh.status": n,
  "sm4sh.flags": n}}` (reflector module `+0x28` and `+0x48`, up while bit 24 is set). tracediff's `sm4sh` profile compares items as Melee's and skips the gun and the
  Arwing (`ignore_items` 26, 29).
- Smash 4 status and kinetic fields (v304, S4-9; probes/cemu/ADDRESSES.md "Status units"): `state_frame` is the game's
  status counter (0 on the tick the status begins, +1 a tick, hitlag included: `x.sm4sh.attack` and the motion frame hold
  in a stop, the counter does not); `x.sm4sh.prev_state` the status before (-1 before the first change);
  `x.sm4sh.kinetic_type` the kinetic module's current type; `x.sm4sh.energy_enabled` bit i = energy i enabled. Each
  hitbox's `x` carries `sm4sh.trip`, `sm4sh.hitlag_mul`, `sm4sh.sdi_mul`, `sm4sh.ground_air` (1 ground, 2 air, 3 both),
  `sm4sh.element`, `sm4sh.sfx_level`, `sm4sh.sfx` (the sim emits the same), `sm4sh.type` and `sm4sh.words` (raw slot words,
  probe only); a fighter's `x.sm4sh.attack.victims` lists the slots its attack has hit (the game's per-victim record);
  the top-level `x.sm4sh.pool_live` gives the live objects of the pool entries fighters, weapons, enemies, stage objects, items.
- `systrace=FILE` (run_probe.py `--systrace`) logs every MSC native call the game makes (sys id,
  arguments, result, the calling object and the bytecode's pc): tools/sm4sh_msc_systrace_diff.py
  compares it with `sm4shsim --msc-trace`.

## 2.3 Ledges and the revival (Smash 4)

The Cemu probe (1.1.7 only) adds what the ledge and the revival platform turn on:

- `body.intangible` / `body.invincible`: the whole-body timers' frames left (the hit module's
  intangibility, set by a ledge catch; the invincibility after the revival platform). `body.state`
  names status 0 `normal` and 2 `intangible`, everything else `other` (1 invincible, 3 off), as the
  older traces do.
- `x.sm4sh.situation` 1: on the ledge (0 ground, 2 air, 5 out of play).
- `x.sm4sh.air_frames`: instance int 0x10000055, frames in the air (the catch's intangibility grows
  with it); `x.sm4sh.cliff_no_catch`: instance int 3, the regrab lockout's frames left;
  `x.sm4sh.cliff_xlu`: instance flag 0x20000059, the next catch may be intangible. tracediff's
  `sm4sh` profile compares the three exactly.
- `x.sm4sh.status_int`: status ints 2..4 (CliffWait's hang frames left; Rebirth's descent frames,
  their total and its frames on the platform). Other statuses leave their own values there, so it
  is logged for research and not compared.

## 2.4 Camera

A game's match camera, top level, as the camera's own update left it this tick (optional; omitted
where a probe can't read it):

```json
"camera": { "eye": [x, y, z], "interest": [x, y, z], "fov": 30.0,
            "x": {"<game>": {...}} }
```

- `eye` and `interest` are world space in the game's units, before any shake or other offset the
  game adds only when it hands them to the renderer; `fov` is the vertical field of view in degrees.
- Melee (`x.melee`, melee_probe.c `dump_camera`: `game_camera`, cm/camera.c): `mode` (CameraType,
  0 standard), `target_eye`, `target_interest`, `target_fov` (the transform's targets the smoothing
  moves toward), `translation` (the quake offset Camera_ApplyQuake computed, added to eye and
  interest at the CObj), and `subjects`: every CmSubject in the camera's list, newest first, each
  `{"state", "owner", "flags", "pos", "ext", "target_ext"}` (`state` 0 active, 1 inactive, 2 auto;
  `owner` the fighter's port or -1; `flags` the byte at +0xC: on_ledge 0x80, force_inactive 0x40,
  was_framed 0x20; `ext` = left, right, up, down, forward). Tick 0 adds `stage`: `cam_info` (the 29
  floats of StageInfo.cam_info: bounds relative to the centre, cam_x/y_offset, fov, pan, x20, x24,
  track ratio, fixed zoom, track smooth, zoom rate, max depth, the pause camera's, the fixed
  camera's), `blast` (relative) and `floor` (stage_info.x724).
- The Melee camera's proc runs at priority 18 after the fighters' procCamera, so the record at the
  tick boundary is the camera of the tick it describes. Checked by `meleecam`
  (engine/frontend/tools/meleecam.c); the recorded scenarios are in build-sim/melee/camera/.

## 2.5 Sound

Per tick, a top-level `sfx` list (omitted when empty): every sound the game started or stopped
during the tick, in the order it did (optional; Melee so far):

```json
"sfx": [ {"type": "play", "id": 401, "vol": 254, "pan": 128, "track": 0, "channel": 7, "voice": 990,
          "pitch": 0, "port": 0, "sub": 0, "via": ["ft_PlaySFX+0x3c", "ftAction_80071B50+0x90", ...]},
         {"type": "stop_track", "track": 32, "ids": [44510]} ]
```

- `play`: a sound started, at the game's one entry point (Melee: `HSD_AudioSFXStartParam`, which
  every sound reaches through lbaudio_ax.c's fn_80023750). `id` is the sound id
  (bank * 10000 + index), `vol` and `pan` as the driver gets them (the callers' 0..127 doubled),
  `track` the driver's track (0 none; per-owner tracks are base + 2 * port + sub; the shared hit
  sound tracks 7..0x18), `channel` the volume group (7 the fighters' effects, 5 and 6 the crowd),
  `voice` the handle it returned (-1 refused), `pitch` in cents when the caller set one right after
  (ft_PlaySFX: 0 or its roll). `port`/`sub` name the owner when a fighter-side caller is on the
  stack (ft_PlaySFX and the other ft_0881.c wrappers, the hit sound's ftColl_80078384, the clank's
  ftColl_800784B4, a sound object's lbAudioAx_800263E8), found by walking the caller chain from the
  entry; `via` is that chain (up to four callers, lbaudio_ax's own plumbing skipped), for telling
  sources apart (the countdown's `if_*`, the crowd's `un_*`, an item's `Item_*`).
- `stop_track` / `stop_voice` / `stop_all`: `HSD_AudioSFXKeyOffTrack(track)`, `KeyOff(voice)`,
  `KeyOffAll()`, logged only when they cut a sound still active on the driver's voice list;
  `ids` are those sounds' ids as the driver keeps them (the low 16 bits).
- Compared by `tools/sfxdiff.py` with our sim's events (`meleesim --sfx-out`, one JSON line per
  event: `{"tick", "type": "play" | "stop" | "bgm", "id", "port", "entity", "vol", "pan", "track",
  "pitch", "flags"}`, footsteps resolved by the floor's material): plays by tick, id and owner;
  random picks (flag 32) by tick, owner and track; the interface's, crowd's and unattributed plays
  are listed apart (the engine doesn't make them).

## 2.6 Stages (Melee)

The stage's moving collision and its own logic, in the match-wide `x.melee` (melee_probe.c
`dump_stage`; omitted when the stage has no collision data yet):

```json
"x": {"melee": {"stage": {"on": 7, "joints": {"0": {"flags": 65792, "frame": 1, "v": [x0, y0, x1, y1, ...]}},
                          "iz": [{"state": 1, "timer": 599, "height": 20.0, "target": 20.0}, {...}],
                          "ps": {"state": 0, "timer": 3600, "kind": 5, "prev": -1, "prev2": -1},
                          "randall": {"timer": 14}}}}
```

- `on`: a bit per collision joint the stage has bound to a map GObj's joint (CollJoint.x20, set by
  Ground_InitMapColl) that is enabled and not hidden (CollJoint_Enabled, not CollJoint_Hidden);
  joints never bound (the static main stage) aren't listed.
- `joints`: per joint in `on`, by its id: `v`, every vertex of the joint's range (MapJoint vtx_start,
  vtx_count) in order, flattened x, y, x, y (CollVtx.pos, world units: the joint's matrix times the dat's
  vertex); `frame`, the bound joint's AObj frame where it has one (Randall's path); `flags`, the raw
  CollJoint flags (research only).
- `iz` (Fountain of Dreams): the two platform pillars (map GObj 4, left then right in their GObj
  order), Ground.u.izumi3: `state` (xC4), `timer` (xC6), `height` (xD0, the platform joint's
  translation Y), `target` (xD4).
- `ps` (Pokemon Stadium): the transformation controller, map GObj 2's Ground.u.stadium: `state`
  (xDC: 0 waiting, 1 loading the form's file, 2 the display, 3 its countdown, 4 the old form shrinking,
  5 the new one growing, 6 done), `timer` (xD8), `kind` (xDE: the form in play or coming, 5 neutral,
  3 fire, 4 grass, 6 rock, 9 water), `prev` (xE0) and `prev2` (xE2), the forms before.
- `randall` (Yoshi's Story): Randall's puff effect timer (cosmetic; not compared).
- Each fighter's `x.melee.input_disabled` is Fighter.input_disabled: it clears at GO
  (ftLib_EnableAllInput), when the stage's start callbacks also run (Pokemon Stadium's timer starts
  then), 40 ticks before `match_frame` counts in the probe's boot. meleesim holds the stage's GO-started
  logic until that tick.
- tracediff's melee profile compares `on`, `iz.*.state`, `iz.*.timer` and `ps.*` exactly and the
  vertices, frames and heights as vectors. meleesim feeds the stage's HSD_Rand draws by caller
  (`rng.izumi`, `rng.ps_init`, `rng.ps`) and Pokemon Stadium's load frames (`stage.ps_load`: the
  traced run of `ps.state` 1). The recorded scenarios are in build-sim/melee/stage/.

## 3. Match setup

Preferred: boot straight into a scripted match (fighters, stage, stocks, items off, no entrance)
by writing the game's own match-setup state and forcing the scene transition, as the SSB64 probe
does. Fallback: a savestate at match start plus per-run setup writes. Either way, two runs of
the same script must produce **identical** traces; that is the first thing each probe verifies.

## 4. Playing a match (`tools/emu_match.sh`)

The same setup, played: `tools/emu_match.sh <game> --p1 <fighter> [--p2 ..] [--stage ..] [--cpu 2,3]`
boots the game's emulator, windowed, straight into the match (header of `tools/emu_match.sh` for every
option; `--list` gives a game's fighters and stages). Each probe has a **play mode** that builds the
scripted match exactly as for a trace (fighters, stage, items, plus the match options of §1) and then
does nothing else: no trace, no inputs written, no tick limit, no stop at the match's end, only the
hooks the setup needs. The script is generated into `/tmp/smashengine/emumatch/<game>_match.txt`.

`--engine` opens the same match in smashengine instead (`build-fe/smashengine --quick --no-picks` with the game,
the first two fighters, their costumes and `--stage`, matched by the stage's inventory id or label), to
compare the original with ours. The engine has no CPU AI, so a CPU port is a second player there; stocks and
time keep the game's defaults.

| Game | Emulator, play mode | Ports | Controllers |
|---|---|---|---|
| ssb64 | mupen64plus (GLideN64, audio-sdl) through `m64probe --play`: the VS battle state at the first scene switch | 1-4, humans or CPUs | input-sdl auto-config; `InputAutoCfg.ini` in the config dir adds the Wii U GameCube adapter as SDL's HIDAPI driver shows it (untested on the pad itself), keyboard for P1 when no pad |
| melee | DolphinQt + dprobe `--play`: debug VS mode, `StartMeleeRules` filled (stocks, timer, CPU slot type and level, colour); `--cpu-idle` / `--cpu-router PORT` / `--cpulog`: the CPUs idle (CPU kind 0) and switched by tools/padrouter's CPU commands (docs/PLAYTEST.md §2) | 1-4 | the GameCube adapter on all four ports (Dolphin's passthrough, SIDevice 12); `--no-pads`: standard controllers on Dolphin's default keyboard mapping |
| brawl | DolphinQt + dprobe `--play`: boot redirected to `sqVsMelee`, the character select skipped (m_state 1 = CPU, m_cpuRank, m_colorFileNo, m_timeLimitFrames) | 1-4 | as Melee; no emulated Wii remotes |
| sm4sh | Cemu + the probe library, `direct=1 play=1`: the title's demo battle made the VS match | P1 human (GamePad), P2-4 CPUs; `--human 2`: P2 human (a Pro Controller) | the GamePad profile maps GameCube adapter port 1 (Cemu's GameCube API) or the keyboard (`--no-pads`); `--human 2` adds `controller1.xml`, a Wii U Pro Controller on adapter port 2, the router's DSU pad 2 (`--padrouter`) or, with `--no-pads`, the keyboard with no keys (connected, never pressed) |
| ultimate | Eden + the Skyline plugin, demo route with the run flag `play` | P1 human, P2 CPU (two fighters) | Eden's player 1 on GameCube adapter port 1 (its gcpad engine, Eden's own default mapping), or your keyboard bindings (`--no-pads`) |

Not set up yet: Smash 4 and Ultimate keep the demo route's player layout (one human, two with `--human 2`; Ultimate two
fighters: writing a third player's entry, or a colour, leaves the match loading forever), its timed
rules (`--time` works; `--stock` works for Ultimate, not Smash 4) and its CPU level; neither sets costumes. Smash 4's stages
are the two the probe knows (`end`, `battlefield`). Only Dolphin passes the adapter through natively;
the others read it as a GameCube pad (port 1 for Smash 4 and Ultimate). The adapter mappings were
written from each emulator's source and never tried on the pad (every check here ran `--no-pads`);
if one is off, fix it in the emulator's input dialog, which saves into the private settings and is
kept by later runs.

Settings: a private directory per emulator under `$SM_CACHE_DIR/emu/`
(`mupen64plus/` = m64probe `--config`; `dolphin/` = `-u`; `cemu/` = `CEMU_CONFIG_DIR`, settings.xml and
controllerProfiles; `eden-config/` = `XDG_CONFIG_HOME`), never the user's own; Cemu's and Eden's start
as a copy of yours. Keys and game data stay where the probes use them (Cemu's keys.txt and mlc01, Eden's
`~/.local/share/eden`). The tool keeps the emulators' output in `/tmp/smashengine/emumatch/<game>.log`
and never prints it (Cemu and Eden can log key material).

Music: `--music on|off` (default **off**): the probes' play modes hold the game's own music (BGM) volume at 0 so only
effects and voices play (SSB64 `m64probe --no-music`, Melee/Brawl dprobe `--no-music`; the variables are in
`research/{ssb64,melee,brawl}/claims.toml` `*.audio.bgm-volume`). The hooks exist only in play mode, so traces are
unaffected; Smash 4 and Ultimate ignore the option for now. To capture a play run's sound without playing it:
`EMU_MATCH_AUDIO=1` with `--headless` adds mupen64plus's audio plugin (point `SDL_AUDIODRIVER=disk` and
`SDL_DISKAUDIOFILE` at a file; raw S16LE stereo 44.1 kHz) or, for Dolphin with `--mute`, the DSP dump to
`<user>/Dump/Audio/*dspdump.wav` (tools/test_emu_music.py).

Checks: `--mute` (dummy/muted audio; for Eden muted at volume 0, since its null sink stalls the game
at the match load), `--no-pads` (never opens the adapter: Dolphin gets no SIDevice 12, SDL
`SDL_JOYSTICK_HIDAPI=0`, and the `probes`-branch switches `CEMU_NO_GC_ADAPTER` and
`EDEN_NO_GC_ADAPTER`, which Cemu and Eden otherwise claim at startup) and `--shot S --shot-exit`: a
frame about S seconds into the match in `/tmp/smashengine/emumatch/<game>_shot.png` (mupen64plus's
screenshot, the Dolphin probes' frame capture, Eden's `shot.req`, a capture of Cemu's window), then quit.
