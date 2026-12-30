# Super Smash Bros. for Wii U: RAM and code map (Cemu probe)

Everything the Cemu probe (`sm4sh_probe.c`, `sm4sh_menu.c`, `sm4sh_layout.h`) relies on, with
how each address was established. There is no decomp and the executable has no symbols
(Cemu finds one: `__preinit_user`). Every entry here comes from this project's own work in the
emulator. No community memory map or cheat list was consulted: the web survey for them was
stopped before it reported. Cross-checking this map against them is still to do.

Two builds are supported, picked at load time by cross_f's checksum (`sm4sh_layout.c`): **v16**
(the base game, below) and **v304 = 1.1.7** (the target; see [v304 (1.1.7)](#v304-117) for
every value that differs and how it was re-found). The tables below give v16 values.

## Build this applies to (v16)

| | |
|---|---|
| Copy | `Super Smash Bros. for Wii U (USA) (En,Fr,Es) (Rev 9)`, disc image MD5 `7e8f57b7c0b2a5d99855b272cbf10f88`, as an NKit2 `.wux` (compressed WUD), the user's own copy, which Cemu reads |
| Title | `00050000-10144F00`, title version **v16** (base game as shipped on this disc revision). No update (`0005000E-10144F00`) or DLC is installed, so this is **not 1.1.7**; the 1.1.x roster additions (Mewtwo, Lucas, Roy, Ryu, Cloud, Corrin, Bayonetta) are absent |
| Executable | `cross_f.rpx`, Cemu RPX hash `df40dcd0`, Cemuhook module checksum `0x776ABB2B` |
| Load | text `0x02000000` (size `0x028FBDA0`), data `0x10000000` (size `0x00C84404`), both fixed under Cemu |
| Heap | MEM2 `0x10000000..0x50000000`. The heap layout from boot to a match was identical across all runs made here, but nothing below depends on a heap address; everything is reached from statics |

The probe refuses to hook any other `cross_f` checksum. Addresses shift with updates; the
method below (and `devserver.c`) is how to find them again.

## Method

- **Research server** (`devserver.c`, probe arg `dev=<port>`, client `dev.py`): read, write
  and dump guest memory, override the GamePad, freeze/step the game at VPAD reads, and set
  code hooks that record registers and a stack back-chain.
- **Snapshot diffing**: 1 GB MEM2 dumps before/after a controlled change (walk right, then
  left; move the CSS cursor; take a hit), searched with numpy for values that follow the change.
- **Pointer walking**: from a found object, search the dumps for pointers to it until a
  static (`0x10000000..0x10C84404`) or a known object is reached.
- **Call-chain walking**: hook a function found this way, read LR, find the caller's
  function start, repeat; call rates per second separate per-object from per-frame code.
- **Per-tick raw dumps** (probe arg `raw=`): the whole fighter object and the first 0x400
  bytes of every module, every tick, correlated offline against known events (status changes,
  jump counts, hits).
- Disassembly with Capstone on a dump of the text section.
- Where the layout matches Ultimate's (module accessor, status ids, kinetic energies,
  button bits), the names come from Ultimate's public `smash` crate constants cited in
  `research/survey/sm4sh_ultimate.md` [SS-const], and every such identification was checked
  against behaviour in this game.

## Code (hook sites)

| Address | What | How found |
|---|---|---|
| `0x0286A4BC` | Scene base-class update, vfunc `+0x54`; `r3` = scene. Called once per frame for each live scene; for the battle scene each call is one game tick (`anim_frame` advances by exactly `anim_rate` per call) | Walked up from the control module update (`0x02BEF6BC`, 2 calls per frame with 2 fighters) to a function called once per frame |
| `0x031225F8` | The main loop's `bctrl` into the current scene's `+0x54` | Caller of the above; `r12` there is the scene vtable |
| `0x02BEF6BC` | Fighter control module per-tick update; copies the fighter's input source into the module (`bl 0x02003528`) and then zeroes the stick for some statuses | Hooked every vfunc of the control module's vtable (`0x100FAE74`) and counted calls: the only one at 2x60/s |
| `0x02003528` | Pad copy: calls the input source's vfuncs `+0x1C` (refresh from the controller or AI), `+0x24` stick, `+0x2C` C-stick, `+0x34` buttons, `+0x3C` triggers | Disassembly |
| `0x020035C0`, `0x02003624` | The instruction after the source refresh `bctrl` on the two branches of the pad copy (`r31` = source). The probe overwrites the source here | Disassembly |
| `0x02EC4EF0` | Scene factory (switch over scene id `0..0x6C`); at the end it seeds RNG 2 from GameInfo `+0x84` with `sead::Random::init` (`0x02EC598C..0x02EC59F0`) | Found by searching the text for the constant `0x6C078965` |
| `0x02D70128` | Returns the GameInfo singleton (`0x104180C0 + 0x30`) | Called from the factory right before the seed read |
| `0x030E412C` | Input system update: `VPADRead(0, 0x104FDC08, 16, …)` at `0x030E4168`, then per-device updates | Hooked the `VPADRead` import stub (`0x00E07A1C`) and read LR |
| `0x030E59E8` | Updates the 26 controller device objects listed at `0x104FF2C4`. Object 0 (`0x10CCA140`) is the GamePad: its processed stick is at `+0x48`. The others are not identified | Caller of the above |

## Static data

| Address | What | How found |
|---|---|---|
| `0x102C06B0` | → battle object pool manager. Entries of `0x18` bytes from `+0x28`: `{base, id list, capacity, (live<<16)\|high-water}`. Entry 0 is fighters (`capacity 8`), entry 4 items (`capacity 0x40`) | Pointer walk up from a fighter object; item entry seen counting up when a crate spawned and staying 0 with items off |
| `0x102C83B0` | `char *[58]` fighter names by kind (`miifighter`, `miiswordsman`, `miigunner`, `mario`, `donkey`, …, `rockman`, `koopag`, …) | Strings search for `"mario\0"`, then the pointer table |
| `0x104FF470` | Three `sead::Random` xorshift128 states, 16 bytes each (see RNG) | Found from the seeding code in the scene factory |
| `0x104180F0` | GameInfo: battle settings | Getter `0x02D70128` |
| `+0x3C` | u32 time limit in frames (`0x1C20` = 2:00) | Value matches the 2-minute default |
| `+0x4C` | Two 24-byte item on/off bitmasks | All ones except a few bits by default (items that are locked); zeroing both stops item spawns (70 s run, item pool never above 0; a crate spawned within 60 s without it) |
| `+0x84` | Seed copied into RNG 2 when a scene is created; the game changes it per match | Scene factory disassembly |
| `0x104FDC08` | The game's VPAD sample buffer (16 samples) | `VPADRead` argument |
| `0x104180D4` | u32 battle scene frame counter. The probe numbers ticks by it (tick = frame + 3) and starts the trace at tick 4, the first counted frame: the fighters exist 4 or 5 scene updates before the counter starts, depending on host timing (seen with four Cemus running at once), while the game state at each counted frame is the same in every run | Snapshot pair 63 ticks apart: counters that advanced by exactly 63; two runs compared frame by frame |
| `0x1041F184` | u32 match clock: 0 through the entrances and countdown, then +1 per tick from GO (tick 228 in the movement scripts). The on-screen timer is 7200 minus this (a heap f32 at `0x112074C0` holds the remaining frames). Where GO falls relative to the frame counter varies by one frame between runs, so the trace doesn't log it | Same snapshot pair; checked per tick in a trace |

## Fighter

`fighter(slot) = *(*(0x102C06B0) + 0x28) + slot * 0x75A0`, 8 slots. Slot `n` is port `n`
(P1 = slot 0). A slot is live once `+0x08 == slot` and `+0x0C == fighter + 0x230`; during
match loading the slots hold garbage for ~16 ticks.

| Offset | Type | What | How found |
|---|---|---|---|
| `+0x00` | u32 | `(slot << 16) \| slot` | Compared slots |
| `+0x04` | u32 | fighter kind (index into the name table) | Mario = 3, Fox = 9, Kirby = 8, Luigi = 11, Bowser (`koopa`) = 15, Marth = 18 in matches with those fighters |
| `+0x08` | u32 | slot | |
| `+0x0C` | ptr | → module accessor (`+0x230`) | |
| `+0x230` | | module accessor, embedded (below) | Many modules point back at it at their `+0x04` |
| `+0x688` | u32 | jumps used (0 grounded, 1 after the first jump, 2 after the double jump) | Per-tick raw dump, correlated with jumps |
| `+0x77C` | u32 | hitstun: damage reaction frames left; set on hit, held through hitlag, then counts down; the damage status ends when it reaches 0 | Raw dump around two hits (13 and 25 frames) |
| `+0x1B14` | f32 | damage percent. Writing it sets the fighter's damage (the probe's `percent` directive): knockback then scales with it (hits_smash_*). The game zeroes it while it sets the fighter up for the entrance, so a match-start value is written once the fighter has left its entrance | Before/after snapshots around hits: 0 → 17.85 with 17% on screen; per tick 0 → 3.15 → 17.85 |
| `+0x500` | f32 | shield health: 50 full, −0.13 a tick while held, drops on a shield hit, regrows after release | Raw dumps while Fox shielded, got hit and let go |
| `+0x6D00` | f32[3] | shield bubble scale (9.6 at full health, shrinking with it); updated only while the shield is up | Same dumps |
| `+0x1470` | | hurtbox descriptors, `0x40` each, same order as the list at `+0x1980` (see Hits) | Pointer search for the hurtbox collision objects found in a heap dump |
| `+0x1980` | ptr[16] | → hurtbox collision objects, 0-terminated (Mario 10, Fox 8) | Same |
| `+0x1BFC` | | hitbox slots, `0x80` each; slot `k` is hitbox id `k` (10 slots) | Searching the fighter for Mario's jab damage (2.5) while the jab was active |

### Module accessor (`fighter + 0x230`)

Module pointers at these offsets (same order as Ultimate's `BattleObjectModuleAccessor`
starting from posture):

| Offset | Module | Established |
|---|---|---|
| `+0x14` | posture | Position found by snapshot diffing while walking; module points back to the accessor |
| `+0x1C` | status | Status ids match Ultimate's for every movement status exercised |
| `+0x20` | control | Stick values found by injecting distinctive stick values |
| `+0x24` | work | Its `+0x08` points into the fighter object (work variables live there) |
| `+0x28` | ground | Air flag at `+0x24` |
| `+0x30` | kinetic | Energies below |
| `+0x40` | motion | Frame counter advancing by the rate each tick |
| `+0x44` | stop (hitlag) | Hitlag counter |
| `+0x4C` | attack | Holds the current attack's active flag and per-tick contact bits (see Hits) |
| `+0x50` | damage | Rewritten with the knockback, hitstun, hitlag and damage of every hit taken |
| `+0x54` | hit (hurtbox status) | Body status changes through a spot dodge |
| `+0x7C` | shield | Active flag follows the shield exactly |

Their vtables (module `+0x00`) are `0x100D22EC` (attack), `0x100FB1F8` (damage), `0x1007D168`
(hit) and `0x100F9428` (shield). The modules at `+0x80` and `+0x84` are sibling classes of the
shield's (`0x100F95B8`, `0x100F9748`: reflector and absorber by Ultimate's order; not checked).

**Posture**: `+0x10` f32[3] position, `+0x1C` f32[3] previous tick's position, `+0x60` f32 facing
(+1 right, −1 left; flips on the turn tick), `+0x64` f32 model yaw (±90).

**Status**: `+0x48` status kind (`+0x4C`, `+0x50` hold the same value in every tick seen),
`+0x84` situation (0 ground, 2 air; `+0x88` the same), `+0x7C` 4 in the air / 0 on the ground.
No per-status frame counter was found anywhere in the fighter object or the first 0x400 bytes
of any module (searched for a counter that resets on every status change), so the trace has
no `state_frame`.

Status ids seen, with behaviour matching Ultimate's `FIGHTER_STATUS_KIND_*` name: `0x00` Wait,
`0x01` Walk, `0x03` Dash, `0x04` Run, `0x05` RunBrake, `0x06` Turn, `0x07` TurnDash, `0x0A`
JumpSquat, `0x0B` Jump, `0x0C` JumpAerial, `0x0F` FallAerial, `0x11` Squat, `0x12` SquatWait,
`0x15` SquatRv, `0x16` Landing (after a fast-fall aerial), `0x17` LandingLight. Also seen but
not named in the trace: `0xFF` (fighter created, before the entrance), `0x13B` (entrance),
`0x46` (hit on the ground), `0x25`, `0x2B`, `0x2D`, `0x34` (Luigi's attacks), `0x0E`, and
`0xB1`, `0x138`, `0xB2` in that order around a KO and respawn.

**Motion**: `+0x38` motion kind, `+0x3C` f32 frame, `+0x40` f32 previous frame, `+0x48` f32 rate,
`+0x58` f32 end frame (5 during Mario's 5-tick JumpSquat).

**Kinetic**: `+0x20 + 0x10*i` → energy `i` (`i` = 0..7). Each energy's `+0x00` is its f32
speed x, `+0x04` speed y. Vtables (at energy `+0x1C`): `0x100FC64C`, `0x100FC538`, `0x100FC44C`,
`0x100FC7C8`, `0x100FC104`, `0x100D7A98`, `0x100D76BC`, `0x100D77C4`. What each one does in the
traces, and the Ultimate energy it matches (confirmed by the movement module, claim
sm4sh.kinetic.energy-ids: the order is Ultimate's `FIGHTER_KINETIC_ENERGY_ID_*`):

| i | Seen | Energy |
|---|---|---|
| 0 | root motion: walk and run speed (TransN's movement x size) | MOTION |
| 1 | y only: jump impulse, gravity, fall and fast-fall speed | GRAVITY |
| 2 | the stick's speed: dash (Mario 1.6, Fox 2.4, braking to run speed), turn, air drift | CONTROL |
| 3 | carried speed decaying through RunBrake | STOP |
| 4 | launch speed after a hit, decaying 0.051 per tick along the launch angle | DAMAGE |
| 5 | always 0 so far | ENV_WIND |
| 6 | always 0 so far | GROUND_MOVEMENT |
| 7 | small pushes when the fighters overlap; `+0x24` holds its brake (0.045, common 162) | JOSTLE |

The trace keeps the keys `energy0`..`energy7`.

**Jostle** (accessor `+0x8C`, 1.1.7): `+0x10` ±0.7, `+0x1C` the depth target, `+0x20` the box
overlap of this tick's solve (claims sm4sh.jostle.box / energy). The box is oriented by the
posture's `+0x64` yaw, which follows the facing one tick late.

**Control**: `+0x10` the fighter's own copy of this tick's input (stick x, y, …), `+0xA0` → input
source.

**Input source** (vtable `0x1007D0DC`, same class for humans and CPUs): `+0x04` port,
`+0x08` buttons, `+0x0C` f32 stick x/y, `+0x14` f32 C-stick x/y, `+0x1C` f32 L/R. Getters are
the vfuncs listed at the pad copy. Button bits (GamePad button → bit, found by pressing each):
A `0x1` attack, B `0x2` special, X/Y `0x4` jump, L/R `0x8` guard, ZL/ZR `0x18` guard|catch, d-pad
up `0x400`, down `0x1000`, left `0x2800`, right `0x4800`. `0x8000` is always set: tap-jump on.
This is Ultimate's `CONTROL_PAD_BUTTON_*` order (attack, special, jump, guard, catch, …,
appeal hi/s/lw/s-l/s-r, flick jump). The source's stick is already processed: GamePad 0.61 →
0.737.

**Stop**: `+0x04` u32 hitlag frames left (6 for Luigi's jab on Mario, 10 for his forward tilt;
the fighter's motion frame stays put exactly that many ticks). That is the victim's count, and
both sides' on a shield hit. An attacker that hit a fighter counts down `+0x1C` instead (6 for
Mario's jab, 10 for his forward smash; its animation advances 1/24 frame a tick meanwhile).
The trace's `hitlag` is `+0x04`, or `+0x1C` when that is 0.

## Hits

Established with the probe's raw per-tick dumps (`raw=`: the fighter object and the first 0x400
bytes of every module) around scripted hits, heap dumps through the research server while
frozen in hitlag, and the `tests/sm4sh/hits_*.txt` traces. Mario's jab (3 hitboxes) and forward
smash (2) on Fox were the reference moves.

**Hitbox slot** (`fighter + 0x1BFC + 0x80·k`):

| Offset | Type | What | How found |
|---|---|---|---|
| `+0x18` | f32 | damage before staleness | 2.5 for each jab hitbox (2.625 dealt = 2.5 × 1.05); 14 and 17 for forward smash (14.7 dealt by hitbox 0) |
| `+0x1C` | f32 | size (radius); −1 in a slot never used | 3, 1.5, 4 for the jab; equals the collision object's radius |
| `+0x20` | u32 | angle, 361 = Sakurai angle | 361, 361, 80 for the jab |
| `+0x24` | u32 | knockback growth | Jab 100, forward smash 103/99 |
| `+0x28` | u32 | weight-based (set) knockback | Jab 15, 10, 15; forward smash 0 |
| `+0x2C` | u32 | base knockback | Jab 0, forward smash 25 |
| `+0x3C` | u16 | bone index (high half of the word) | 15, 13, 16 for the jab: different per hitbox, stable |
| `+0x64` | ptr | → collision object while the hitbox is active, else 0 | Set on the first active tick, cleared when the attack's hitboxes end |

The three knockback words were named by fitting the knockback formula
(research/sm4sh/claims.toml `sm4sh.kb.formula`, `sm4sh.kb.set`): forward smash hitbox 0 as kbg
103, bkb 25 and jab hitbox 0 as set knockback 15, kbg 100 both reproduce the traced knockback
to 1e-4. The slot's first word (1.2, 0, 3.3 for the jab) is probably an x offset; offsets
aren't logged.

**Collision object** (hitbox sphere or hurtbox capsule; world space, updated every tick):
`+0x18` f32 AABB min x, min y, max x, max y (padded, swept); `+0x40` shape vtable (`0x100EF4A8`
hitbox sphere, `0x100EF470` hurtbox capsule); `+0x44` f32[3] centre (hitbox) or one capsule end
(hurtbox); `+0x50` f32 radius; `+0x54` f32[3]: for a hitbox the sweep since last tick (the AABB
covers centre and centre + sweep), for a hurtbox the vector to the capsule's other end (its
length equals the distance between the descriptor's two bone-space offsets: 1.0 for Mario's
hurtbox 0; Fox's are scaled by 1.08, a scale his collision objects also hold).

**Hurtbox descriptor** (`fighter + 0x1470 + 0x40·i`): `+0x00` f32[3] and `+0x0C` f32[3] the
capsule's two ends in bone space, `+0x18` f32 radius, `+0x1C` u32 bone, `+0x24` u32 0..3 (a
body-part class; not identified), `+0x2C` u32 (2 for every hurtbox in every state seen),
`+0x30` → the collision object.

**Attack module** (`+0x4C`): `+0x18` u32 1 while hitboxes are active; `+0x4C` u32 hitboxes of
the current attack; `+0x5C` f32 the attacker's shield pushback speed (−0.117 after the jab met
a shield); `+0xC4` u32 **this tick's contacts**: `1` hitbox met hitbox (clank: both attackers
get it, both go to status 0x23), `2` hit a fighter, `4` hit a shield; cleared the next tick.
`+0xC8` the same bits accumulated over the attack; `+0xF0` f32 the current attack's damage
multiplier from staleness (1.05 fresh; 0.92 = 1 − 0.08 for a jab repeated after one use).

**Damage module** (`+0x50`), the last hit taken, kept until the next: `+0x6C` f32 knockback;
`+0x70` u32 (1 jab, 2 forward smash at 0%, 3 at 50%+: a reaction class); `+0x74` u32 (1 in
every hit); `+0x78` f32 the launch's x speed; `+0x80` f32[3] contact point, equal bit for bit
to the centre of the attacker's hitbox that hit (so the probe names the hitbox); `+0x98` f32
−1/+1; `+0x9C` f32 hitstun as KB × 0.4 (the fighter's `+0x77C` counter is its floor);
`+0xA0` u32 victim hitlag; `+0xA8` f32 damage dealt, after staleness. Throws write it too.

**Hit module** (`+0x54`): `+0x64` u32 whole-body hurtbox status, 0 normally and 2 through a
spot dodge, during which the jab that connects in hits_jab passes through (hits_dodge); logged
as `body.state` "intangible".

**Shield module** (`+0x7C`): `+0x28` u32 1 from the first GuardOn tick to the last Guard or
GuardDamage tick, 0 from GuardOff on.

**Statuses** seen in the hit tests, with behaviour matching Ultimate's name for the same id:
`0x1B` GuardOn, `0x1C` Guard, `0x1D` GuardOff, `0x1E` GuardDamage, `0x1F` EscapeN, `0x23`
Rebound (both fighters after a clank), `0x25` Attack (jab 1), `0x28` AttackS3, `0x2D`
AttackS4, `0x35` Catch, `0x36` CatchPull, `0x3A` CatchWait, `0x3E` Throw, `0x3F`
CapturePulled, `0x44` Thrown; damage reactions `0x45` (jab), `0x46` (forward smash at 0%, a
throw), `0x47` (launched), not named yet.

**Events** are derived by the probe from these fields each tick (no hit function is hooked):
- `hit` + `damage`: the victim's damage record changed or its percent rose; the attacker is the
  one fighter whose `+0xC4` has bit 2; the hitbox is the attacker's slot whose collision centre
  equals the contact point, or for an extended (capsule) hitbox, whose segment centre ..
  centre + `+0x54` passes through it (within 1e-3). Launch = the damage energy's (4) speed at the end of that tick.
- `shield`: an attack has bit 4 and a fighter with its shield up just got hitlag.
- `clank`: two attacks have bit 1 on the same tick.
- `grab`: one fighter enters CatchPull and another CapturePulled on the same tick.
- throw damage (`source: throw`): the victim was in Thrown last tick; the attacker is the
  fighter in Throw.
- `launch`: the tick a victim's hitlag reaches 0 while in hitstun: the launch the game applies
  (after DI), the stick it read, and the smash-DI displacement over the hitlag (previous-tick
  position minus the position at the hit).

Box positions (`hitboxes`, `hurtboxes`) are logged from 90 ticks after the fighter leaves its
entrance: during the entrance and up to ~36 ticks (v16) or ~64 ticks (v304) into the first idle
animation some leg bones differ between runs by up to 1e-4 units, while everything else is
identical.

## Scenes and menus

The scene object's vtable is at `+0x54`.

| Vtable | Scene | Used for |
|---|---|---|
| `0x100078D0` | character select | `*(scene + 0x148) + 0xF8`: f32 x, y of P1's cursor hand in 1920×1080 space. Writing it moves the hand; A then acts on what is under it |
| `0x100336C8` | stage select | `*(scene + 0x14C) + 0x10`: f32 x, y of the stage cursor. The drawn crosshair lags, but the selection follows the written value |
| `0x1011979C` | VS battle | the tracer only logs while this scene updates |

Character select tiles are at `(3·sx, 3·(sy − 16))` of a 640-wide window capture; the table is
in `sm4sh_menu.c`. The CPU token sits on the Random tile after "None" is clicked to CPU.
Final Destination is at (1350, 111) on the stage select screen.

## RNG

`0x104FF470`, `0x104FF480`, `0x104FF490`: three `sead::Random` states, each four u32 words
`x, y, z, w`, stepped as xorshift128 (`t = x ^ x<<11; x=y; y=z; z=w; w ^= w>>19 ^ t ^ t>>8`,
the new `w` is the drawn value). The step is inlined at every use (hundreds of sites; e.g.
`0x02004BB8` and `0x02005674` for state 1), so there is no function to hook. State 0 is the
one battles draw from: 2 to 6 draws a tick in the movement scripts, all through inline code.
Unseeded, two runs diverge within 200 ticks (Mario picks a different idle animation, and the
jostle pushes differ from then on). Seeding only at the first traced tick is too late: the
spawn sides are drawn while the battle scene loads, so the probe also seeds at scene creation.

Init (`sead::Random::init`, scene factory): `s0 = (seed ^ seed>>30)·0x6C078965`,
`s_k = (s_{k−1} ^ s_{k−1}>>30)·0x6C078965 + k`. The factory reseeds only state 2, so the probe
seeds all three itself (seed, seed+1, seed+2), at every scene creation until the match and again
at tick 0.

With a forced seed the spawn sides follow the parity of state 0's first draw after the seeding (odd: P1 on the left; claim
`sm4sh.rng.spawn-side`), and a match's first hit draws the same values whatever its tick (the trip is the third of a hit's three
draws, claim `sm4sh.damage.slip-draw`): choose `run_probe.py --seed` offline from the init and step above.

## v304 (1.1.7)

| | |
|---|---|
| Image | `smash_wiiu_dlc.wua` (Cemu archive): base `0005000010144f00_v16`, update `0005000e10144f00_v304`, DLC `0005000c10144f00_v96`. Cemu mounts all three from the archive with `-g`; no keys |
| Executable | the update's `cross_f.rpx`: Cemu RPX hash (updated) `c80dd694`, Cemuhook module checksum **`0x63FAA900`** |
| Load | text `0x02000000` (size `0x02BB8670`), data `0x10000000` (size `0x00CFAAD4`) |
| First boot | the update's save migration shows ~220 "trophy / costume acquired" notices before the title screen; the menu driver's periodic A presses get through them (pressing A through the research server is faster). The save keeps them, so later boots go straight to the menus |

How the values were re-found: code and data addresses by matching v16's code in v304's (both
RPX files are in the archive; `.text` from `0x02000020`). Instruction scheduling and register
allocation changed, so plain masked signatures (immediates and branch offsets masked) found
only some functions; vtable slots, references from matched functions to statics (`lis`/`addi`
pairs) and memory searches while the game ran (research server) found the rest. Object
layouts were checked with per-tick raw dumps of `hits_jab`, `hits_shield` and `movement_mario`
correlated against known events, as for v16, then by comparing every traced field of the
v304 runs with the v16 runs of the same scripts. Values not listed are unchanged.

| What | v16 | v304 | How found |
|---|---|---|---|
| Scene update (vfunc `+0x54`) | `0x0286A4BC` | `0x02ABAED0` | Slot `+0x54` of the three scene vtables below |
| Pad copy | `0x02003528` | `0x020035FC` | Masked signature; the copy's own struct offsets moved by 4 (`+0x82` → `+0x86`) |
| After source refresh, branch A / B | `0x020035C0` / `0x02003624` | `0x02003694` / `0x020036F8` | Same instruction (after the `+0x1C` `bctrl`) in the matched function; `r31` is still the source |
| Scene factory | `0x02EC4EF0` | `0x03163B3C` | Masked signature |
| GameInfo getter; singleton | `0x02D70128`; `0x104180C0` | `0x02FFFF4C`; `0x10470D00` | Loose signature (opcodes only); its `lis`/`addi` |
| Input system update, device update | `0x030E412C`, `0x030E59E8` | `0x03370848`, `0x03372104` | Masked signature (not used by the probe) |
| Scene vtables CSS / SSS / battle | `0x100078D0` / `0x100336C8` / `0x1011979C` | `0x100088B8` / `0x10035510` / `0x1014BAC4` | Vtables pointing at the matched v16 vtables' functions, confirmed by the vtable of the scene being updated on each screen |
| Object pool pointer | `0x102C06B0` | `0x102F6C30` | 27 of 27 matched functions referencing it |
| Pool entries | `0x18` bytes from `+0x28` | `0x40` bytes from `+0x2C` | Dump of the manager in a match: `{base, ids, capacity 8, (live << 16) \| high-water}` |
| Fighter names | `char *[58]` at `0x102C83B0` | `char *[65]` at `0x102FF484` | Strings search in the v304 RPX (DLC at 51-57, `koopag` at 58) |
| RNG states | `0x104FF470` | `0x105759C0` | 26 of 26 matched functions |
| Battle frame counter | `0x104180D4` | `0x10470D14` | singleton + `0x14` in both; ticks line up with v16's traces |
| Match clock | `0x1041F184` | `0x10477DD0` | Memory search: five u32s run 223 behind the frame counter from GO; the one nearest v16's singleton + `0x70C4`. Only used as "in play" (nonzero) |
| GameInfo | `0x104180F0` (singleton + `0x30`) | `0x10470D54` (singleton + `0x54`) | Memory search for the 2:00 time limit (`+0x3C` = `0x1C20`) followed by the item masks (`+0x4C`) |
| CSS hands (scene +) | `0x148` | `0x15C` | The pointer whose object's `+0xF8` held the P1 hand position |
| SSS cursor (scene +) | `0x14C` | `0x160` | Same, the crosshair's position at `+0x10` |
| Fighter stride | `0x75A0` | `0x76B0` | Slot 1's `+0x08 == 1`, accessor at `+0x230` |
| Module accessor | posture `+0x14` … shield `+0x7C` | every module from posture on is 4 later: posture `+0x18`, status `+0x20`, control `+0x24`, ground `+0x2C`, kinetic `+0x34`, motion `+0x44`, stop `+0x48`, attack `+0x50`, damage `+0x54`, hit `+0x58`, shield `+0x80` | Module vtables and contents (position, status, motion kind and end frame) |
| Kinetic energy table (kinetic +) | `+0x20`, 0x10 each | `+0x18`, 0x10 each `{ptr, index, ?, -1}` | Kinetic module dump; energies then match v16's traces |
| Control → input source | `+0xA0` | `+0xA4` (`+0xA0` points back into the module) | Control module dump; logged buttons then match v16's |
| Input source class | vtable `0x1007D0DC` | `0x101047E0` | Getter offsets (`+8` buttons, `+0xC` stick, `+0x14` C-stick, `+0x1C` triggers) unchanged |
| jumps used, hitstun, shield HP | `+0x688`, `+0x77C`, `+0x500` | `+0x68C`, `+0x780`, `+0x504` | movement_mario (0/1/2 at the jumps), hits_jab (12 at the hit), float 50.0 |
| percent | `+0x1B14` | `+0x1B70` | hits_jab: the only float going 0 → 2.625 at the hit besides two copies |
| hurtbox descriptors, list | `+0x1470`, `+0x1980` | `+0x14CC`, `+0x19DC` | Pointer run of Mario 10 / Fox 8 capsules (shape vtable `0x1011F640`); descriptor `+0x30` points at the first |
| hitbox slots | `+0x1BFC`, `0x80` each, collision `+0x64` | `+0x1C5C`, `0x84` each, collision `+0x68` | Mario's jab 1 values (2.5, 3/1.5/4, 361/361/80, wkb 15/10/15, bones 15/13/16) at `+0x18..+0x3C` of three consecutive slots |
| shield bubble scale | `+0x6D00` | `+0x6DD8` | hits_shield: the only equal f32 triple between 5 and 10 while guarding |
| Attack / damage / hit / shield module classes | `0x100D22EC` / `0x100FB1F8` / `0x1007D168` / `0x100F9428` | `0x10103524` / `0x1012B6C8` / `0x100937B0` / `0x10129854` (siblings `0x101299DC`, `0x10129B64`) | Accessor dump |
| Hit module whole-body status (hit +) | `+0x64` | `+0x68` | hits_grab raw dump: the only word that is 1 exactly where v16's trace logged 1 |
| Entrance status | `0x13B` | `0x14F` | Status sequence at match start. The statuses the traces exercise (0x00-0x45: movement, attacks, guard, grab, damage) keep their ids |
| Motion kinds | | v16 kinds >= 525 are 3 higher | `dummy` x3 inserted at 525 (research/sm4sh/claims.toml `sm4sh.fmt.mtable`) |

CSS on the 1.1.7 save with DLC: a 12 x 4 grid, tile centre x = 140 + 149.3 x column, rows at
y 186 / 300 / 408 / 515; row 4 is Shulk, Pac-Man, Mega Man, Sonic, Mewtwo, Lucas, Roy, Ryu,
Cloud, Corrin, Bayonetta, Random (unlockables still locked on this save). SSS: Final
Destination is row 1, column 3 at (1268, 117). The module-internal offsets (posture, status,
motion, stop, attack, damage, shield, input source) and the hurtbox and collision records are
unchanged; the hit module's status word and the hitbox slot's collision pointer moved.

What the traces show (the same scripts on v16 and v304, every field compared): movement, jab
and forward smash knockback, hitstun, launch and DI are identical. The differences are 1.1.7's
own: Mario's forward smash hitbox 0 is an extended (capsule) hitbox, so the damage module's
contact point is the capsule's midpoint instead of its centre (the probe matches the contact
against the segment `CO_POS .. CO_POS + CO_VEC`); a jab on shield gives the shielding victim 6
frames of hitlag (v16: 5), more shield damage and a longer GuardDamage; RNG draw counts
differ, so the idle animation each fighter picks differs (Fox's Wait2/Wait3, Mario's Wait2 no
longer plays in the movement scripts); Fox's spawn x is 59.9999924 (v16: 59.9999886).
research/sm4sh/claims.toml has the numbers.

Not re-found for v304 (unused by the probe): the main loop's `bctrl`, the VPAD sample buffer
and the controller device list. The item pool counts (`POOL_ITEM_COUNTS`, entry 4 of the new
0x40-byte entries): the low half is the pool's high-water mark of slots used; the item list reads every slot below it
(R8-S4-PACFRUIT: Pac-Man's Bonus Fruit lives alone in slot 1 after a change of kind; claim sm4sh.probe.item-later-slot).

Cemu note: Cemu's game path `$SM_GAMEDATA_DIR` holds both the `.wux` and the
`.wua`, and Cemu resolves the launched title by its id: `-g smash_wiiu.wux` also boots the
`.wua`'s base, update and DLC (checked: the log names the `.wua` for all three and the probe
reports build v304). A v16 run needs the `.wua` out of Cemu's game paths.

## Direct match setup (v304, the default)

`run_probe.py` (probe arg `direct=1`) starts the match without the menus, one Cemu launch per
script (`--batch` loops over scripts). It uses the title screen's demo battle: the title
sequence, left idle, starts a random CPU match on the VS battle scene (after its intro movie and a
how-to video, ~110 s). The probe starts it at once and rewrites its setup into the script's VS
match. `--menu` keeps the menu route (below); v16 has only that.

| Address | What | How found |
|---|---|---|
| `0x10036110` | Title sequence scene vtable (its children: title `0x100366E0`, intro movie, how-to video) | Scene vtables logged from boot |
| `0x0224B094` | The sequence's "start the demo battle" member (`r3` = sequence), reached from its state handler at `0x0224B308`; pushes `SystemIngameCallScene` and changes to `MeleeScene` (strings `0x10036080`, `0x10036098`) | Hooked while the title idled into a demo; the scene-change calls (`0x033B9DD4` push, `0x033BA034` change) logged with their requests |
| `0x0297C7A4` | Demo picker (the start's first call): four random character-select ids, a stage (`0x0297C71C`), a flag (RNG 1 draw % 101 < 30), then `0x03017504(u8 ids[4], u32 per-player[4], count, stage kind, flag)` at `0x0297C8BC`, `0x03014540(0x19)` (demo rules) at `0x0297C8C4`, `0x030177E4` (per-player fill) at `0x0297C8C8` | Disassembly |
| `0x02176C04` | VS rules builder, as the VS menu sequence calls it: default rules block (`0x030144E4`, `0x0301347C`) from the rule settings, +0x24 = 2, +0x2D = 0, mode `0x02176BB4()` (0 = VS; 5/6 for stage kinds 0x31/0x32), then `0x03013858(mode, block)` | Disassembly of the VS path (`0x0217721C` requests `MeleeScene` from the VS sequence `0x10020DB0`) |
| `0x03013858` | Apply rules (mode, block): VS mode 0, demo mode 25 | Logged on both routes |
| `0x10472888` | Player setup records, `0x3A0` each (8): +0 character-select id, +1 kind, +2 type (0 human, 1 CPU, 2 absent), +3/+4 slot, +9 0xFF for CPUs, +0x10 name (UTF-16), +0xE8 display name | Snapshots of VS and demo matches; `0x0300074C` returns this array (singleton `0x10470D00` + `0x1B88`) |
| `0x1041CE18` | Stage kind name table (0 `BattleField_f`, 1 `BattleFieldL_f`, 2 `End_f`, ... 36 `PunchOut`) | Strings search |

What the probe does (every step checked by diffing against a menu-driven match):
1. At the title sequence's first update (scene update hook, vtable `0x10036110`) it sets PC to
   `0x0224B094` and skips that update, so the demo battle starts at boot. No input is pressed.
2. At the setup call (`0x0297C8BC`): writes the script's character-select ids (Mario `0x04`, Fox
   `0x0A`, Bayonetta `0x39`; the game maps them to kinds), zeroes the per-player words, sets the
   count (2) and the stage kind (FD = 2), and sets the flag to 1, which plays the entrances (a
   VS match always has them; demos have them 30% of the time).
3. At the demo-rules call (`0x0297C8C4`): calls the VS rules builder instead (LR = `0x0297C8C8`).
   The builder reads the title's rule settings, so at its apply call the probe sets the block to
   the VS menu's: +1 time 2 minutes (demo 16), +0xC 1, +0x10 0xFF, +0x18 0x18. Mode is 0 (VS),
   which restores the 1.05 freshness bonus (mode 25 has none: damage 2.5 instead of 2.625, 5
   frames of hitlag instead of 6).
4. After the per-player fill (`0x0297C8CC`): the records as the VS menus leave them: every player
   +0x2A 1, +0x2E 21 (the demo randomises it), +0x54 0x80; P1 is the GamePad human (+2 0, +9 0,
   +0xA 0, +0xF 0, +0x29 0x40, +0x50..0x53 0, name "Player 1"; as a CPU it lacked the tap-jump
   bit and its CPU init drew extra RNG values). Items switched off as the script says (the demo
   has them on; the item spawner drew RNG values).

With these, every tests/sm4sh trace (movement, hits, Bayonetta) is bit-identical under
`tracediff.py --exact-all` to the menu-driven trace of the same script, and deterministic across
two runs. The menu route itself has occasional entrance jitter (1 run in 3 for some tests
starts 1-2 ticks late); the direct route had none in 68 runs. Time: boot to first traced tick
~10 s; a 480-tick test ~20 s and a 960-tick one ~28 s per launch (17 tests in 367-370 s, against
~40 s per test booting through the menus).

Leaving a direct-route match to start another in the same boot is not solved (`run_probe.py --batch` starts one Cemu
per script; see "Leaving a direct-route match" below for what was tried). START does nothing in a demo-route match
(a guess, not verified: the real pad is bound to the player by the character select, which the demo route skips;
scripted inputs bypass the pad through the pad copy and have no START), the time limit is copied into the battle in whole minutes (rules +1),
and the match ends through sudden death and results.

**Character-select ids** (the setup's `ids`, v304), read with the probe arg `ui_ids=a,b,c,d` (research:
the four ids go to the setup call as they are, the probe logs each player record's +0 id and +1 kind
at the per-player fill and quits; 18 launches covered 0x01-0x48): 0x01-0x3A are the 58 playable kinds,
0x3B and up give kind 0xFF. The id is kind + 1 except for the Smash 4 roster's late additions, which
follow Shulk: Jigglypuff (35) 0x2E, Lucina (37) 0x2F, Dark Pit (38) 0x30, so Dr. Mario (36) is 0x24 and
Rosalina .. Shulk (39-47) are 0x25-0x2D (`ui_id_of_kind`).

**Play mode** (probe arg `play=1` with `direct=1`; `tools/emu_match.sh`, probes/TRACE.md §4): the same
takeover, then nothing: no tracer hooks, no pad override, no seed, no quit. P1 is the GamePad human,
every other script fighter a CPU at the demo's own level, unless the script says `human <port>`. The script's `time M` sets the rules' +1
(minutes); `items` and `stocks` as for traces; `cpu` and `costume` are accepted and not applied. Play mode also hooks the pad
copy (`SM4SH_PADCOPY_AFTER_REFRESH_A` / `_B`) for its input watch, read-only: player 1's input source against the GamePad's
VPAD samples, logged as `sm4sh probe: play: ...` lines (docs/PLAYTEST.md §15).
Cemu's side (`probes` branch): `CEMU_CONFIG_DIR` puts settings.xml and controllerProfiles/ in another
directory (keys.txt, mlc01 and the caches stay in Cemu's own), `CEMU_NO_GC_ADAPTER` keeps the GameCube
adapter provider from claiming the adapter at startup.

**A second human** (script line `human <port>`, ports 1-3; `tools/emu_match.sh sm4sh --human 2`, PB-S4-CEMU-P2, v304).
The record's `+9` is the controller the player reads: `0xFF` for a CPU, `0` the GamePad, `2` Cemu's first Wii U Pro
Controller (`controllerProfiles/controller1.xml`, WPAD channel 0). The probe makes the n-th record (fighter order) human
as P1's (`+2` 0, `+0x29` 0x40, `+0x50..0x53` 0, name "Player N") with `+9` = n + 1, so port 1 reads WPAD channel 0;
`+0xF` stays the game's (the slot: zeroing it put P2 on P1's spawn point). Channels 1-3 as `+9` 3-5 follow the pattern
but were not tried with a pad. Found by a sweep of `+9` with probe arg `p2pad=N` (research), `padlive=1` (a human
port reads its controller instead of the script) and a test DSU server on a free port feeding the Pro Controller:
`+9` 0 and 2 gave the human pad's tap-jump bit (`0x8000`) with the Pro Controller connected, 1 and 3-8 a source with no
pad (buttons 0); with 2 the DSU stick moved P2 both ways (Cemu takes a DSU pad's first sample as its centre, so a
test server must start neutral). With no Pro Controller connected a human port stands still: Smash 4 itself makes a
port a CPU only when its controller is missing, so `emu_match` writes `controller1.xml` only with `--human 2`.
In a trace, a human port's input lines drive it through the pad override like port 0's, and no CPU AI runs behind it.
A source with no pad lacks the tap-jump bit, so the override sets it for `human` ports: the trace runs
(`emu_bg.cemu_trace_config`) have no Pro Controller, and a 420-tick P2 walk and jump traced identically with and
without one connected, and identically twice.
Recordings made with a CPU P2 are unchanged (no `human` line, no record change). `recdump=1` (research) logs the
first 0x60 bytes of the four records before and after the probe's changes.

**GamePad route** (script line `gamepad`, PB-CTL-S4PROBE, v304, 2026-12-07). P1 reads the GamePad (record `+9` 0), so
the probe's VPAD filter (`cemu_probe_vpad`, Cemu's `probe_filterVPAD` after every `VPADRead` with samples) can write the
script's port 0 as the raw sample: `hold` / `trig` / `release`, both sticks, and Cemu's stick emulation bits (0.5 on, 0.1
off). The game then maps it through P1's controls as for a player, and the source override leaves port 0 alone. With
P1's defaults the C-stick is Smash Attack: the source gets the C-stick's direction as its main stick (0.89) and buttons
0xA1 / 0xC1 / 0x40 (claim sm4sh.input.cstick-pad-word), never its C-stick field. The game's `VPADRead` (input update at
`0x030E412C`) is not once per battle tick: with `gamepadlog=1` (the tick of every read) about one tick in six had no read
in a match (never two in a row) and some boot ticks had three, so a GamePad input lands 1 or 2 ticks after its line and
a 1-tick input can be lost (claim sm4sh.input.gamepad-probe). Not for suite traces.
Where the source's tap-jump bit (`0x8000`) comes from was not found: the setup record's `+0x29` (0x40 for a human) is not
it, and the source refresh (vfunc `+0x1C` of vtable `0x10093664` → `0x0275F180` → `0x02DF1A68`) reads the device through
further calls not followed. `tapjump off <port>` clears the bit after the refresh instead (claim
sm4sh.input.cliff-flick-jump-trace).

## Stock matches (v304, the direct route; claims `sm4sh.probe.stock-match`, `sm4sh.rules.last-stock-end`)

A script's `stocks N` makes the match a stock match, in traces and in play mode:
- **The rules block** at the VS builder's apply (`SM4SH_RULES_APPLY`, `0x03013858(mode, block)`, disassembled): `+0` the rule (0 time,
  1 stock, 2 stamina); under the stock rule `+2` the stock count and `+0xA` the time limit in minutes (0 none: no clock on screen),
  stored into GameInfo `+0x40` and `+0x3C` (frames); under the time rule `+1` the minutes. The probe writes `+0` 1, `+2` N, `+0xA` the
  script's `time` or 0.
- **Each player's stocks**: the player record's `+5` (the character select writes it). The demo route leaves 0: a stock match with
  every player at 0 ends 97 ticks after GO as a tie and goes on to sudden death (whose records have `+5` = 1 and the u16 `+0x32` = 300,
  the starting damage). The probe writes N there for every present player at the setup's end. Found by MEM2 dumps (probe arg
  `memdump=ADDR:LEN:PATH[@TICK][;...]`, research) before and after a sudden-death KO against a three-stock match before GO, the
  records' differing bytes, then the write.
- **The match's end** (stock_last_fall, stock_last_hit): the last stock's Dead, Standby with no Rebirth; the battle frame (the trace's
  tick) holds for 10 frames on Standby frame 2 (the trace repeats that row), runs a frame a tick to Standby frame 25, then 4 frames a
  tick to 44, holds 33 frames on the next tick (the wipe), and the battle's fighters give way to the victory scene's (status 0xFF; the
  winner at (0, 0, 0), the loser at (100, 0, 300)). The trace's rows are frames, its ticks the battle's frames. Frames for the screen:
  `CEMU_DRAWLOG_DIR`, `_TRIGGER`, `_FRAMES`, `_STEP` (and `_NODRAWS` for the frames alone) with the probe arg `shottrigger=PATH@TICK`.
- Research probe args added with it: `rulesdump=1` (the block at the apply, GameInfo at the first frame), `rulepoke=OFF:VAL,...` (bytes
  of the block at the apply), `memdump=...` (above), `mempoke=ADDR:BYTE@TICK[;...]`.

## Leaving a direct-route match (v304; experimental, does not work yet)

Goal: several scripts in one Cemu boot with `direct=1` (saves the ~10 s boot per further test). `run_probe.py --batch
--one-boot` (probe args `batch=` with `direct=1`) is the code; it stays opt-in because the second match's load crashes.

Found (Cemu's `log.txt` writes the guest registers and the PPC stack of a crash; Capstone on a dump of the text section):
| Address | What |
|---|---|
| `*(scene + 0)` | The scene manager of the title sequence and of the battle scene (`0x0E2861F0` in the runs) |
| `0x033BA034(manager, name object)` | Queues a scene change request (a `0x50`-byte copy of the name object appended to the list at `manager+0x2C`, count at `+0x28`, mode `+0x12C = 2`). The title sequence's demo start calls it for `MeleeScene` after `0x033B9DD4` (the push: same queue, no mode) for `SystemIngameCallScene` |
| `0x033FD92C(object, char *)`, `0x033FD918(object, 2)` | Name object constructor and destructor (object: 8 bytes `0`, then a `0x40`-byte buffer; the demo start builds it on its stack at `sp+8`) |
| `0x100046AC` | The string `TitleSequenceScene` (v304) |
| `0x033B9614 / 0x033B9648 / 0x033B967C` | Short manager methods that clear the queue (`0x033B959C`) and set the mode (`+0x12C`) to 5 / 1 / 4 |

What the probe does (`leave=0`): at a test's last tick, from the battle scene's update hook, nested guest calls with the
return address set back to the hooked update entry (a step machine; the registers and `r1` are restored at the end, so
the battle's own update goes on): construct the name, request the change to `TitleSequenceScene`, destroy the name. The game
destroys the battle and builds a fresh title sequence (its updates alternate with its children's); the probe then runs the
demo start (`0x0224B094`) as one more nested call (from the first update after the change, or the first title-sequence
update) and the next script's setup replaces the demo's as before. The second battle scene is created (the scene vtable
log shows it), then Cemu crashes (`signal 10`) or the run hangs: the crashing thread is in `0x02D2A3A4`, a method that
re-creates six members (`+0x2C .. +0x3C`, objects of `0x6C`, `0x20C`, `0x28` bytes ...) and first deletes the old ones through
their virtual destructors. Reading: the changed-away battle scene freed them without clearing the pointers, so the
re-creation deletes freed objects; the game's own way out (the pause menu's "No Contest", then the results scene and back to the
caller) must run a clean-up we skip. Waiting on the title for a while does not help (the title sequence is not updated again until
its children are done; ~110 s) and `leave=1` (the manager's mode-1 request, `0x033B9648`) crashes the update thread. Not
tried: finding the pause menu's quit handler and calling it, or binding the GamePad to player 1 so the pause menu opens.
`scenes=1` logs every scene vtable change (research), `titlewait=N` delays the next start by N scene updates.

## Menu route batch runs (`--menu --batch`: one boot, many tests)

`run_probe.py --batch OUTDIR SCRIPT...` (probe arg `batch=`) runs every script in one Cemu
session. After a test's last tick the probe loads the next script, resets its per-test state
and the menu driver ends the match through the pause menu: START, then hold L + R + A and press
START ("No Contest"; the prompt is on the pause screen), A through the results, then the
character select again as a rematch. The fighters and CPU slots are kept there, so only tokens
whose fighter changes are moved: each token is picked up where it was dropped (tokens are
dropped 30 px left of the tile centre for P1 and right for CPUs, so two tokens on one fighter
don't overlap) and dropped on the new fighter; clicking the fighter a token already sits on
would pick it up instead. The tracer waits until the new battle scene runs. The RNGs are
seeded at tick 0 (and on v16 also when the battle scene is created: the scene factory hook; on
v304 a research-server hook on it saw no call while the menus ran), as in a single run.

Batch traces are bit-identical to single-boot traces of the same scripts (hits_jab,
hits_shield, movement_bayonetta, movement_fox checked, including fighter changes between
tests). Time per test (Cemu at 60 fps on this Mac): a single boot takes 38 s for a 480-tick
test and 46 s for a 960-tick one; in a batch the first test takes 45 s and each later one about
31 s (480 ticks) or 41-43 s (960). What remains is the battle load, the entrances and the
scripts' wait until tick 300. Training mode was not used: its reset would skip the menus and the
load, but training changes rules the hit tests measure (no staling and no freshness bonus in single-player
modes from Brawl on, Training included: https://www.ssbwiki.com/Stale-move_negation) and needs its
own menu path. Cemu has no save states.

## Running probes: the lock, the background copy, the focus

One Cemu at a time. Parallel runs share `~/Library/Caches/Cemu/shaderCache/transferable/*_vkpipeline.bin` and can
corrupt it; Cemu then logs "Cached Vulkan pipeline corrupted" and the game never reaches the menus (the run times out
with an empty trace).

- `tools/cemulock.py`: the lock directory `/tmp/smashengine/cemu.lock.d` (mkdir is the test; `owner` inside holds the
  taker's pid and the scripts), taken by every `run_probe.py` launch for the whole run and removed afterwards, also on
  failure; a lock whose owner pid is gone is stale and is removed. `held()` also waits until no other Cemu process
  exists (the user's own Cemu is never touched or killed: after the wait limit the run gives up with a message).
  `tools/cemuwait --lock` (or `--status`) is the one blocking call that waits for the lock and for no Cemu to run.
  `dev.py` connects to a server inside a Cemu that `run_probe.py --dev PORT` started and still holds the lock for; its
  connection error names the lock owner.
- Cache recovery: if a run does not complete and its log says the pipeline cache is corrupted (`Cached Vulkan pipeline
  corrupted`), `run_probe.py` renames the `*_vkpipeline.bin` files to `*.corrupt-<time>` (Cemu rebuilds them) and runs once
  more. `cemulock.recover_shader_cache(log_text)` is the function; `CEMU_SHADER_CACHE_DIR` redirects it for tests.
- Headless and muted (`--bg` is the default; `--fg` runs the user's own Cemu build with a window): the agent copy
  `CemuBG.app` of `tools/emu_bg.py` (LSUIElement: no Dock icon, no menu bar, started with `open -g`), private settings
  `emu/cemu-trace/settings.xml` with `TVVolume` and `PadVolume` 0 and no fullscreen, `CEMU_NO_GC_ADAPTER=1`. It is not
  windowless: the game window exists behind the others, and **Cemu makes itself the frontmost app for 0.4 to 5 s while it
  starts** (measured with `lsappinfo front` every 30 ms; `open -g`, and `open -j` too, do not prevent it). `cemulock.FocusGuard`
  (on by default, `--no-focus-guard` turns it off) hands the focus straight back to the app that had it (`open -b` of its
  bundle id): the flash is then 0.1 s. Typing during those 0.1 s can still reach Cemu.
- **Parked window (2026-11-28):** the probes build reads `CEMU_PROBE_PARK_WINDOW=1` (run_probe.py sets it for every `--bg`
  run): the main window is shown with `ShowWithoutActivating()` at opacity 0 (`SetTransparent(0)`) and the render canvas takes no
  focus. Measured with the focus guard off: never frontmost (0 of 352 samples of `lsappinfo front` by pid, 50 ms apart), the
  window never visible (winwatch --visible), edges_fox still 0 ticks differing. `emu_match.py` play sessions do not set it.
- `open` now and then fails with "Launchd job spawn failed" (error 162, also for a bundle that worked a minute before);
  `run_probe.py` retries the launch four times. A bundle that keeps failing starts again after it is recreated (move
  `emu/build/CemuBG.app` away; `emu_bg.cemu_bundle()` copies it anew).

### No HID: SMASH_NO_HID and the zombie-tolerant waits

If macOS's game-controller daemon (`gamecontrollerd`) is wedged (state `Us`, never answers), SDL's HID init
(`SDL_hid_init` / `SDL_InitJoysticks`) blocks forever inside IOKit and the emulator becomes an unkillable `?E` / `U`
process; `SDL_JOYSTICK_HIDAPI=0` does not help (SDL calls the init before it reads the hint). Probe runs never need a
controller, so the patched Cemu (`probes` branch) skips the whole SDL joystick/HID layer when `SMASH_NO_HID=1` is set and
runs with no input devices. `run_probe.py` sets it by default; `--hid` leaves the init on. Checked with the daemon still wedged:
`tests/sm4sh/proj_laser_hit.txt` ran in 21 s, 416 ticks, tracediff PASS against the stored trace.

Processes stuck in the kernel (ps state `U` or `E`, parent 1, under 5 s of CPU, older than a minute) cannot be killed
and never go away, so the "no other emulator running" checks (`tools/cemulock.py` `cemu_processes`, so `cemuwait --lock`/`--status` and the lock) ignore them (`emu_bg.live_procs`).
Real, live emulators still count.

## Ledge and revival (v304)

Found with the probe's raw dumps (`raw=`) of ledge and KO runs, correlated with the MSC's work
variables (research/sm4sh/claims.toml `sm4sh.cliff.*`, `sm4sh.rebirth.*`):

| Fighter + | What |
|---|---|
| `0x46C` | status work ints, int n (0x11000000 \| n) at +4n: int 2 is CliffWait's hang frames left |
| `0x688` | instance work ints, int n (0x10000000 \| n) at +4n: int 1 the jumps used (`FT_JUMPS_USED`), int 3 the regrab lockout, int 0x55 the frames in the air |
| `0x948` | instance flags, flag n (0x20000000 \| n) = bit n % 32 of the u32 at +4 (n / 32): flag 0x59 (bit 25 of +0x950) the next ledge catch may be intangible |
| `0x1B54` | u32 3 while dead / on the revival platform |
| `0x1B5C` | u32 whole-body intangibility frames left (a ledge catch) |
| `0x1B60` | u32 whole-body invincibility frames left (after the revival platform) |

The ground module's collision object (the pointer at ground module `+0x134`) holds the ground
shape's centre at `+0x94` / `+0x98` and the frame's push-out at `+0x100`; the shape's extents
weren't found there or in the objects it points at (the probe's raw dump includes them).

## Weapons, the reflector and the MSC (v304)

Found with raw dumps (`raw=` also dumps the weapon pool) of the blaster and reflector runs
(tests/sm4sh/proj_*.txt), the MSC's own work ids (instance int 4 is the bullet's life) and the
systrace (research/sm4sh/claims.toml `sm4sh.weapon.*`, `sm4sh.reflect.*`, `sm4sh.msc.*`):

| Where | What |
|---|---|
| object pool `+0x6C` | pool entry 1, the weapons: `{base, ids, capacity, counts}` |
| weapon, stride `0x1E20` | `+0x00` battle object id `0x10000000 \| slot << 16`; `+0x04` weapon kind (Fox: `0x1A` blaster, `0x1B` bullet); `+0x0C` == weapon + `0xD0`; `+0x1C` `0x10000402` while live (`0x10000300` free); `+0xD0` the module accessor (the fighter's module offsets); `+0x2E4` instance ints (int n at +4n: 3 the life it started with, 4 the life left) |
| weapon posture module `+0x134` | the owner's battle object id (a reflect makes it the reflector's) |
| weapon module (accessor `+0x1C`) | `+0x8C` the spawning port (kept through a reflect); `+0x48` the reflector's object id (`0x50000000` none); `+0x50` f32 damage and speed multipliers of the last reflect |
| attack module | `+0x40` -> the hitbox slots (the fighter's `FT_HITBOX` layout), `+0x44` how many (the bullet: 2); `+0xC4` the hit bits of the tick (2 a hit, 4 a shield, 8 a reflect) |
| accessor `+0x84` | reflector module (vtable `0x101299DC`): `+0x28` 4 while up, `+0x48` bit 24 up, bit 16 the tick it reflected |
| weapon kinetic module `+0x130` | f32 x, y of the flight energy |
| `0x0337C6B8` | the MSC interpreter's `sys` `bctrl` (r3 ctx, r4 `{argv, argc}`, r6 the sys id, r10 argc, r30 the pc); `0x0337C6BC` after it (r3 the result). The opcode switch is at `0x0337B53C` |

**Systrace log** (`run_probe.py --systrace FILE`, or `--batch DIR --systrace auto` for `<trace>.jsonl.sys` per test): one
line `tick ctx code pc sys: args -> result` per native call (hex; ctx, code and the fighter address are heap addresses that
differ between boots, everything else is the same run after run: checked on proj_laser_clank across two boots) and one
`@ tick port status anim_frame fighter` line per fighter per trace line (the status id the trace line shows, so the log is
self-contained). The calls of tick T+1 follow the lines of tick T. `tools/sm4/smsysdiff` compares it with `sm4shsim
--msc-trace` (see its header for the flags).

## Status units, kinetic type, hitbox words, victim record, pools (v304, S4-9)

Found offline from per-tick dumps of whole fighters: `raw=` (the fighter and the first 0x400 bytes of each module) plus
`rawx=` (the next 0xC00 bytes of each module), recorded for `movement_fox`, `hits_jab`, a Mario run through every normal,
smash and aerial against a dummy Fox, and the same with Fox attacking from slot 1; then searched with plain Python for words
that follow a known quantity (a counter that restarts at each status change, the previous status, the type ids of
`sm4sh.kinetic.types`). Heap addresses are the same in every boot of one script, and the offsets below are relative, so
they hold for every fighter (Mario and Fox checked). Nothing here is found for v16 (`0` in the layout table); the probe
leaves those fields out there.

**Status units.** The status module (accessor `+0x20`) is a larger object than its first 0x400 bytes: at status module
`+0x6100` sits a record whose first word is the vtable word `0x104187A0` (`SM4SH_STATUS_UNITS_VT`, checked before every
read) and whose `+0x14` is `0x1019A244`. From `+0x20` it holds seven `(pointer, 1)` pairs, 8 bytes each, to units of
0x238 bytes (unit k at record `+0x20 + 8k`). What the words of the units do, read through status changes and hitlag:

| Unit | Word | What |
|---|---|---|
| 1 | `+0x34` | the status before the current one (`0xFFFFFFFF` before the first change); `+0x24` counts status changes (3, 4, 5 ...) |
| 2 | `+0x24` | counts status changes too (offset by one from unit 1's); `+0x34` 0x33C throughout |
| 3 | `+0x24` | a counter that rises 1 a tick and 2 on a status change (not logged) |
| 4 | `+0x24` | **the status frame**: 0 on the tick a status begins, +1 every tick after, hitlag included (it runs through the victim's and the attacker's stop while the motion frame holds); `+0x34` f32 1.0 in Walk (not logged) |

The trace logs unit 4's counter as `state_frame` and unit 1's word as `x.sm4sh.prev_state` (signed: -1 before the first
change). `state_frame` reads 0, 0, 0, 1, 2 ... on ticks 4 to 8 of the creation status (0xFF): the counter restarts at tick 6.
The sim's own counter (`status_frame`, which the scripts read) holds through hitlag; the trace now shows `status_age`, which
counts as the game does (claim sm4sh.status.frame-counter). The same record exists for every status, native or MSC.

**Kinetic.** Kinetic module `+0x11C`: the module's current type (Ultimate's `FIGHTER_KINETIC_TYPE_*`: Wait 0xF, Walk and
Run 0xE, Dash 0x1B, RunBrake 7, aerial jump 2, **the first jump 0x32** (UNIQ), a damage status 0x20, the entrance 0x33,
creation 0x33): logged as `x.sm4sh.kinetic_type`. The status module's `+0x60` holds the same value on every tick seen.
Each energy object has a u32 at `+0x18` whose top byte is 1 while the energy is enabled; the eight flags are logged as the
mask `x.sm4sh.energy_enabled` (bit i = energy i). Pattern by status (Fox, `movement_fox`): Wait / Walk / Run: MOTION (0) and
the always-on 4 to 7 (mask 0xF1); Dash: CONTROL (2) (0xF4); RunBrake: STOP (3) (0xF8); Jump and JumpAerial: GRAVITY (1) and
CONTROL (2) (0xF6); creation and entrance: only 6 (0x40). Energy 2 is therefore CONTROL (the jump and the dash enable it
and it carries the stick's speed), 3 STOP, and 5, 6 and 7 stay on in every status in play (ENV_WIND, GROUND_MOVEMENT,
JOSTLE; the jostle one is the only that moves a fighter): the ids are Ultimate's order (claim sm4sh.kinetic.energy-ids).

**Hitbox slot words** (fighter `+0x1C5C + 0x84 k`, a weapon's slots where its attack module's `+0x40` points; the first
word of the slot is the ACMD's x offset, then y, z): 

| Offset | What | Matched against |
|---|---|---|
| `+0x30` | f32 trip chance | Mario's down tilt 0.4 (the ACMD `Trip` argument) |
| `+0x34`, `+0x38` | f32 hitlag multiplier, f32 SDI multiplier | 1.0 / 1.0, down air 0.8 |
| `+0x3C` | bone (high half), `0x3F` (low half, a target mask) in every slot seen | the ACMD `Bone` |
| `+0x40` | byte 0 ground / air (`Ground/Air`: 1 ground, 2 air, 3 both), byte 3 the element (`Effect`: 0 normal, 3 electric, 5 fire) | Mario's normals, Fox's shine |
| `+0x44` | byte 0 sound level, byte 1 sound kind (`SFXLevel`, `SFX`), byte 2 the ACMD `Clang` argument, byte 3 the `Rebound` argument (Fox's laser, a weapon's special hitbox, reads 0, 0) | Mario's normals, the shine (clang 0, rebound 0), Mario's up smash fire hitbox (clang 0, rebound 1) |
| `+0x4C` | byte 0 the ACMD `Direct/Indirect` argument | 1 in Mario's and the shine's, 0 in the up smash's fire hitbox |
| `+0x54` | the attack type in byte 1 (`Type`: 4 punch, 6 kick, 1, 0x19 the shine) | all |
| `+0x48`, `+0x6C`, `+0x70` | byte 1 of `+0x48` is 1 in every slot seen, `+0x6C` is 2, `+0x70` bytes 0 and 1 are 1 and (the second varies from slot to slot and tick to tick: not an ACMD argument) | not identified |

The probe logs the decoded fields (`x.sm4sh.trip`, `hitlag_mul`, `sdi_mul`, `ground_air`, `element`, `sfx_level`, `sfx`, `type`,
`clang`, `rebound`, `direct`) and the seven words `x.sm4sh.words` = `[+0x40, +0x44, +0x48, +0x4C, +0x54, +0x6C, +0x70]` on
every hitbox, a fighter's and a weapon's. The sim emits the same decoded fields except `type`, `rebound`, `direct` and the
words (it keeps neither Rebound nor Direct). Not varied by the recordings, so not decoded: reflectable, absorbable, rehit,
no-hitlag and flinchless (the special hitbox's later arguments; the sim reads them from the ACMD).

**Contact bytes** (attack module `+0x120`): a byte array that holds a 1 at index 1 once this attack has made contact with a
fighter or a shield (Mario's jab on Fox, Fox's jab on Mario, a jab on a shield) and is cleared when the attack ends. It is not
a per-victim record: the byte is index 1 whichever slot is hit. The per-victim "already hit" record was not found (every
recording has a single victim: a three-fighter match puts the spawns 40 and 80 apart, out of reach of one attack), so
`hitboxes.*.hit` is not logged. The trace logs the bytes' indices as `x.sm4sh.attack.kinds`. The hit events themselves (attacker,
victim, hitbox, damage) keep being derived as before (`sm4sh.hit.events`); the game's own hit function was not hooked.

**Object pools** (`*SM4SH_OBJPOOL_PTR` + `POOL_FIGHTER_BASE`, 0x40 bytes per entry `{base, ids, capacity, (live << 16) | high-water}`):
entry 0 fighters (capacity 8), 1 weapons (0x190), 2 enemies (0x18, empty in a VS match), 3 stage objects (0x100; 24 live in
Final Destination), 4 items (0x40). The live counts are logged each tick as `x.sm4sh.pool_live` (the weapons' count is higher
than the items list: the game keeps helper weapons the trace does not list). Entries 5 and up are not pool entries.

**Research probe arguments** added with this (they do not change a normal recording): `rawx=FILE` (the module bytes past
0x400, `dump_rawx`), `scanvt=<word>@<tick>` (at that tick: the pool entries, every guest object whose first word equals `word`,
the pointers to them, and a depth-4 pointer walk from fighter 0 to them, all on stderr; this found nothing pointing at the
units record: it is reached as status module `+0x6100`, so the fixed offset is what the probe uses).

## Effects (v304, PB-FXSWEEP-S4)

Found with the research server on a Mario run (dash, jab, smashes, specials against a dummy Fox) and a dump of the text and data
sections disassembled with Capstone; the probe's `fxlog=` logs all of it (sm4sh_probe.c `on_fx_hook`, `fx_scan`; the FX sweep,
docs/porting/fx-sweep.md).

| Where | What | How found |
|---|---|---|
| `0x100FAAB8` .. `0x100FBCF8` | the ACMD command table: 585 sorted `(hash, index)` pairs; `0x02BEE154` looks a hash up, the script loader (`0x02BEE2FC`) replaces each command's hash by its index in place; `0x100FA198` the argument counts by index | the data searched for `Graphic_Effect`'s hash `0xC84B610E` |
| `0x10350ED8` | the ACMD handlers by command index (585 words): `Graphic_Effect` (0xE9) `0x02BE1444`, `EFFECT_FOLLOW_FLIP` (0x85) `0x02BE0710`, `EFFECT_DETACH_KIND` (0x77) `0x02BE4BC0`. Most effect handlers build an argument list and call the effect module's command entry (vtable `+0x2EC`) with a sub-command (`Terminate_Graphic_Effect`: 0x2723) | the handler table at the index of two known commands; the handlers disassembled |
| accessor `+0xA0` | the effect module (vtable `0x10105FE8`, `{adjust, function}` pairs): `+0x04` its accessor (owner), `+0x10` the owner word the manager keeps (low 14 bits name the module) | every module's vtable entries hooked and counted during a dash: only this module's took the dash smoke's id |
| vtable `+0x4C` `0x02C29F50` | `req(id r4, joint r5, pos* r6, rot* r7, rnd pos* r8, rnd rot* r9, flag r10, size f1)`: a placed request (Graphic_Effect, EFFECT_FLIP, dust) | arguments against the scripts' (dash smoke `0x01000009` size 0.9) |
| vtable `+0x64` `0x02C2AF98` | `req_follow(id r4, joint r5, pos* r6, rot* r7, flags r9, size f1)` | EFFECT_FOLLOW_FLIP's handler calls it |
| vtable `+0x44` `0x02C29D10` | the hit sets: called on the victim's module at a hit with `pos* r5, rot* r6, size f1` (a jab on Fox: `0x01000088` and `0x01000001`, size 0.405) | hooked at a hit |
| vtable `+0x6C`, `+0xD4`, `+0xDC`, `+0xCC` | EFFECT_CONTINUAL's entry; kill by kind (id r4); detach by kind (id r4; EFFECT_DETACH_KIND's); `+0xCC` taken at every status change (`r4` 0x4000 / 0x10000) | the handlers' calls; arguments |
| `0x10353CA4` | -> the effect manager: 100 slots of 0x1C0 bytes from `+0x1540`; slot `+0` nonzero while live, `+4` the effect id, `+8` the owner word (module `+0x10` with `0x10000` set). Its kill / detach by owner and kind loops (`0x032F0310`, `0x032F03BC`) walk the 100 slots | `+0xDC`'s callee `0x0334C6C0` -> `0x032F0310` disassembled |
| handlers by index (via `0x100FAAB8` / `0x10350ED8`) | the ACMD sound commands (R4-S4FX-SWEEP): `Sound_Effect` index 433 `0x02BECFB0`, `Sound_Effect2` 439 `0x02BED4B8`, `Sound_Effect3` 431 `0x02BED5B4`, `Sound_Effect4` 429 `0x02BED630`, `Stop_Sound_Effect` 536 `0x02BED1D8`, `Transient_SE` 438 `0x02BED150`, `Play_SE_No_3D` 436 `0x02BED040`, `Low_Voice_Clip` 434 `0x02BED8F0`, `PLAY_FLY_VOICE` 430 `0x02BEDD74`, `PLAY_SE_REMAIN` 437 `0x02BED0C0`, `STOP_SE_STATUS` 539 `0x02BED324`, `STOP_SE_ALL` 537 `0x02BED3B8`, `unk_5FC8FA49` (a weapon's play) 501 `0x02BEDA80`, `unk_01A5A27C` (the footsteps) 440 `0x02BED534`, `PLAY_DAMAGESTOP` 428 `0x02BED974`, `PLAY_SEQUENCE_DAMAGESTOP` 435 `0x02BED9FC`. At a handler's entry r3 is the owner's module accessor (the effect hooks' owner lookup names it), r5 the script runner: `+0` the script, `+4` the command being run (its index word, then its parameters: the sound id first), `+0x18` the motion frame (f32) | looked up by the probe at load (fxlog=: `snd_hooks_install`), the words read against Mario's sound scripts (Sound_Effect(0x005E001A) at his jump, the footsteps' pair) |

The manager's slots are what the probe compares tick to tick for each effect's start and end; a slot whose effect runs out
(its emitters all done) or is killed frees, so its end tick is the game's lifetime of that request.

## Items (v304, PB-W-S4-ITEMS)

| What | Where | How found |
|---|---|---|
| Item kind table | `0x104157B8`: 312 entries of `0x24` bytes, `{char *name, 0, 0, kind + 1, category, 0xF, flags, ...}` (kind 47 `beamsword` at `+47 * 0x24`) | Pointer search for the `"beamsword"` string in a dump of the data section (`dev.py dump 0x10000000 0xCFAAD4`); the stride from `metalblade` (112), `linkbomb` (115), `peachdaikon` (116) |
| Item switch masks | GameInfo `+0x4C` and `+0x64`, two 24-byte masks: switch S (param/ui/ui_item_switch_db.bin's switch number) is bit `S % 32` of big-endian word `S / 32` | `items only 36` spawns Beam Swords only (kind 47); the battle's copy (found by a memory search for the masks' pattern, `0x1279FC98` in one run) is made at the match's start, so a write to GameInfo during a match changes nothing |
| Item frequency | GameInfo `+0x48` (byte; 2 in the demo) | Next to the masks; its effect on the spawn interval is not measured |

The first item of a match with one switch on is born at tick 1011 at (41.7868, 100) on Final Destination whatever its kind, as long as
nothing acted before it: a fighter's run before then changes the game's draws and moves the spawn (to (-62.45, 50) with Mario running
from 400). The item recordings (tests/sm4sh/item_*.txt) therefore act only after the first item has landed.

## Custom specials (v304, PT-S4-MIIS2; claim `sm4sh.mii.custom-set`)

| What | Where | How found |
|---|---|---|
| A fighter's custom set | `0x02E11B08(fighter)`: `[[0x102F7024] + 4 * [fighter + 8] + 0x24] + 0x54`; u32 `+0xCC`, `+0xD0`, `+0xD4`, `+0xD8` the neutral, side, up and down variants (0..2) | The probe's systrace backchain from the G22 variant registration (`0x02E87F98`, r4 `0x152 + slot`, r5 `4 * slot + variant`), then a disassembly of `0x02E14E60 .. 0x02E14EF8`: the four words read, each kept only if under 3, all four 0 when `0x02E69560(kind)` (kinds `0x33 .. 0x3C`) |
| Hook `SM4SH_CUSTOM_SET_LOAD` | `0x02E14E88`, just after `bl 0x02E11B08` (r3 the set, r29 the fighter, `[r29 + 8]` its entry: the n-th fighter of the script) | The probe's `loadout PORT DIGITS` line (four digits 1..3) writes the words there; poking the player record (`+0x50`, `+0xCC`, `+0x1D4`, `+0x1C8`) or the rules bytes before the match changed nothing |

## Match camera (v304, SM4-CAM; claims `sm4sh.camera.*`)

The probe's `cam=1` argument adds a `camera` block to every tick's line (opt-in: the suite's traces are unchanged): the render
camera's `eye`, `at` and `fov` (degrees), the camera controller's own target pose (`teye`, `tat`, `tfov`; in the recordings its
`at` is the current one, not a target), the camera object's own copy (`reye`, `rat`) and `stage`, 20 floats of the stage's camera
block.

| What | Where | How found |
|---|---|---|
| Render camera | `[0x10573CD4]` (`SM4SH_CAMERA_PTR`) -> `{ fovy (rad), aspect 1.7778, near 2, far, eye xyz +0x10, at xyz +0x1C, up }`; a static copy of eye and at at `0x10573CE0` | Memory dumps (the probe's `memdump`) searched for the camera's eye as the draw log gives it, then for a static word holding the object's address |
| Controller's current pose | render camera `- 0x230` eye, `- 0x220` at, `- 0x1BC` fovy, `- 0x1C0` the eye's distance; `- 0x2A0` its view matrix | The same dumps: the floats a tick before the render camera's |
| Second pose | render camera `- 0xE0` eye, `- 0x6C` fovy | Moves with the first; its interest equals the current one tick by tick (not the controller's target) |
| Stage block | render camera `- 0x400`: `0`, min distance, max distance, swing x, swing y, centre xyz, tilt (rad), fov (rad), 1, 1, 1, 40, the vertical offset's four (min distance, its offset, max distance, its offset) | Matches the stage's `_stprm.bin` fields 7, 8, 12, 11, 20 .. 22, 9, 6, 42 .. 45 on every stage recorded, except Final Destination's min distance (71 here, 83 in the file; claim `sm4sh.camera.stage-params`) |

## The sound module and the audio capture (v304, CEMU-AUDIO; claims `sm4sh.audio.sound-module`, `sm4sh.audio.calls-checked`)

A fighter's or weapon's sound requests go through its sound module, `r32(module_accessor + 0xA4)` (`ACC_SOUND` in
sm4sh_layout.h), whose first word is a vtable of `{adjust, function}` pairs. Fighters share vtable `0x10093C64`;
weapons `0x10100E64` and `0x100D3918`. The entries the probe hooks (the offset of the pair):

| offset | entry | arguments | returns |
|---|---|---|---|
| +0x54 | play_se | r4 id, r5.. (flags) | a handle (1, 2, .. per owner), -1 nothing started |
| +0x5C | play_se_no3d | r4 id | as play_se |
| +0x6C | play_transient | r4 id | as play_se |
| +0x7C | play_voice | r4 a sequence id (bit 31) | as play_se; play_se hands sequence ids on to it |
| +0xB4 | play_se2 | r4 id | play_se's own inner call for some fighters (Villager's steps): the same handle |
| +0xD4 | play_fly_voice | r4 id | as play_se |
| +0x11C | stop_se | r4 id | 0 stopped, -1 not playing |
| +0x18C | stop_status_se | | |

Every hit asks a second play_se with id 0xFFFFFFFF after its hit sound; it returns -1. The sound system's start
entries under the module (`0x033EC0D0`, `0x033EC2EC` the 3D one, `0x033EC688`, `0x033EC9D4`) take an archive index
(r5), not a label id. The match's song starts at `0x033EC0D0` from `0x03120D48` at tick 12; giving that call the
id -1 starts nothing and leaves the game running (returning at once crashes it: the caller reads the handle).

`sndlog=FILE` (run_probe.py `--sndlog`) writes `{"ev":"sndmod","fn","off","own","id","a","lr","lr2","ret"}` rows
(the return value read at the call's return site) beside the ACMD sound command rows; `sndvt=1` hooks every
vtable entry (a census), `sndhook=ADDR,..` logs registers at any address (`"ev":"hk"`).

The audio capture: Cemu with `CEMU_AUDIO_WAV=FILE` (run_probe.py `--wav`) writes the TV mix, 48 kHz 16-bit stereo,
3 ms AX frames, header rewritten after every frame so a run cut by the probe's quit is still a valid file; no audio
device is created. The probe's `wavticks=FILE` writes `tick frames` each tick (the frames written when the tick's
update began): the game runs at its own pace, about 800 frames a tick (288 .. 1584 seen). The mix starts a sound
5 .. 10 ms after its call and sits 9 .. 14 dB under ours (its master level). tools/sm4sh_sndcmp.py lines both up
against sm4shsim's `--sfx-out` and `--wav-out`.

## The playtest's place (v304, PT-S4-PLACE; claims `sm4sh.playtest.place-*`)

Found by reading the MSC's change-status request down to the memory it writes, then trying the place in traces
(`tools/test_emu_place.py --game sm4sh-specials`). The interpreter's `sys` handler for id 0x18 (CTR at `SM4SH_MSC_SYS_CALL`) and
the code below were disassembled from a dump of cross_f's text (`memdump=02000000:2bb8670:...`, `llvm-objdump --triple=powerpc`).

| Where | What |
|---|---|
| `0x030B2B98` | sys 0x18's handler: the owner's module accessor (`ctx+4`), its status module (`+0x20`), vfunc `+0x144` with `{argv, argc}` |
| `0x02E882AC` | the fighter status module's (vtable `0x1012D42C`) `+0x144`: selectors 11 and 10003 its own, the rest to `0x0200D6D8` (the base class's switch over the selector, a jump table for 0..13) |
| selector 3 (`0x0200D8FC`) | `(status, clear)`: vfunc `+0x12C` (`0x02E88618`, `stb r4, 0x96(r3)`: the clear flag), then status module `+0x54` = the status: the request. Selector 0xD returns `+0x54` (-1: none) |
| status module `+0x54`, `+0x96` | the request and its clear flag (`ST_REQUEST`, `ST_REQUEST_CLEAR`); the game makes the change in the frame's status step; a status the fighter's own code asks for later in the frame replaces it |
| status module `+0x7C`, `+0x84`, `+0x88` | 4 / 2 / 2 in the air, 0 / 0 / 0 on the ground (`ST_AIR`, `ST_SITUATION` and its copy) |
| ground module `+0x18` | -> the collision shape: `+0x1C0` box (min x, min y, max x, max y), `+0x1D0` position, `+0x1D8` last frame's (the sweep's start), `+0x1E0` the last good one (`GR_SHAPE`, `GS_BOX`, `GS_POS`) |
| ground module `+0x24`, `+0x28` | 4 / 5 in the air, 0 / 3 on the ground (`GR_AIR`); `+0x80` x, y the body centre (`GR_CENTRE`) |
| motion energy (energy 0) `+0x60` | x, y the speed it hands the next status's setup (`EN_MOTION_CARRY`) |

What the place writes, at the battle scene's update start: the posture's position and previous position, the shape's box and
positions and the centre moved with them, the facing and yaw, every energy's `+0x00` speed and energy 0's `+0x60` zero, the
fighter's hitstun (`FT_HITSTUN`) zero, `+0x54` = 0 (Wait) and `+0x96` = 0. A grounded fighter keeps the floor line it stands on
(its y is the line's), so one put at another height is also written airborne (the ground and status fields above) and finds the
floor itself; a fighter on a ledge is held there for the frame by the cliff (the request still ends CliffWait) and is placed again
the next. Not found: the floor line the ground module is attached to.

## Not found yet

- the ECB, a game-state field (pause, end of match)
- grab boxes (the catch collision isn't in the hitbox slots), throw hitboxes, hitbox offsets
  past x, hit groups (which hitboxes share a hit record: only the per-attack victim bytes)
- the sound-and-flag bytes of the hitbox slot that did not vary in the recordings (see the claim)
- per-hurtbox intangible/invincible state (only the whole-body status) and invincibility
- the stale-move queue (only the current attack's multiplier)
- which hitboxes clanked; the shield damage of a hit (the health drop includes decay)
- a way to join a second human on the character select screen with only a GamePad
- the entrance skip
- everything in the S4-9 sections for v16 (the units record, kinetic type, slot words: only v304 was read)

## Warm pool (Smash 4)

Measured 2026-12-28 (PT-S4-POOL) on the Studio (64 GB, 18 cores, load 12-14 from other agents), Cemu from the `probes`
branch, a pooled boot headless (`emu_match.py sm4sh --park --headless --mute --no-pads`) from its slot's copy of the
user folder and caches:
- launch to `[probe] cross_f build` (the game loaded) 3.7 s, `direct: starting the match` 11.5-12 s, the match built and
  `park: waiting` (the first fighter frame) 12.3-12.9 s. A slot's first boot ever took the same 12.3 s (its Metal compiler
  cache is no cold cost here), so there is no prewarm step for Smash 4.
- a parked Cemu: 1.4-1.6 GB resident, 1.9 GB footprint (`footprint`); CPU 0.17-0.20 s per 5 s (about 2-4% of a core) with
  `CEMU_GPU_IDLE_NAP=1`, 0.6 core without it (the GPU thread's command-read loop); running, about 1.6 cores.
- the go (SIGUSR1 to emu_match, `park.go` written) to the match running: under 0.1 s; Next fighter in the launcher to the
  pooled session started: 0.2-0.3 s.
- needed in a slot's user folder: `mlc01` and `sdcard` (without the SD card folder's album file the game stays in its
  early boot scenes, vtables 0x100046C0 / 0x10004F2C / 0x10004C84, and never reaches the title).
- the controller profile's DSU client asks once and then once per packet; the session's router starts at the go, so the
  pool runs Cemu with `CEMU_DSU_KEEPALIVE=1` (asks again every 0.5 s while no packet comes). Without it the pooled session
  read no pad after the go.
