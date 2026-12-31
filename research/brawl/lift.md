# Brawl code, lifted: tools/brawl_lift.py

*2026-10-11, revised 2026-10-13. A lossy PowerPC (Gekko/Broadway) lifter for RSBE01 rev 2 RAM dumps. It prints a
function as compact pseudo-C so a porting agent can read a fighter's status code in about a tenth of the tokens of
the disassembly. Usage is in docs/porting/brawl.md step 4 and the tool's docstring. The test is
`tools/test_brawl_lift.py` (ctest `tools_brawl_lift`: hand-encoded words and fake images, no dump). Lifted listings
of game code stay in `$SM_CACHE_DIR/brawllift/` and may be committed in the repo.*

## What it reads

- **The dump** (`BRAWL_PROBE_DUMP`, mem1 + mem2) and **BrawlFuncMap.map**. Vanilla fighters' status code
  (`ft<Name>StatusUniqProcess*`, `ft<Name>Transactor`, `wn<Name>*`) is in sora_melee.rel (module 27), and
  that module loads at the map's addresses. So any match dump holds every fighter's code. The fighter's own
  `ft_<name>.rel` (module 91, 97, 106, 111... in our dumps) holds its builder, copies of the empty default
  methods, and `...Impl` subclasses with extra virtuals (Fox's `ftFoxStatusUniqProcessReflectorImpl` adds
  one at vtable +0x40: the reflector turn). It has no map names, so its functions print as `m97:e824`
  (module id and text offset). Project+'s modified `ft_*.rel` modules will print the same way.
- **Function boundaries in unnamed modules** (`FuncIndex`): the module's own `bl` targets, the code pointers in
  any module's data (vtables, callback tables; jump-table entries, and words that land just after a non-branch
  such as the float 0x80800000, are left out), the module header's prolog/epilog/unresolved; then each function's
  code is followed (branches, jump tables, including a `lis` hoisted far above the `bctr`) to its end, and code
  past that end which nothing reached starts another function. On ft_mario.rel (841 functions), ft_metaknight,
  ft_fox and ft_marth.rel every `stwu r1` prologue lands on a found start and no `bc` leaves its function. The
  relocations that would name them are gone (the loader frees a module's self-relocations; only its table against
  sora_melee survives past .data), so functions are labelled by the vtable slots that hold them (`m91:a244` is
  `ftMarioExtendParamAccesser+0x1c`; a uniq process's slot by name, `ftMarioStatusUniqProcessSpecialS::execStatus`).
  `funcs m91` lists them; `modules` names each small module's classes, and `fighter NAME` says which module is the
  fighter's `ft_<name>.rel`.
- **Static data**: REL section kinds (.text/.rodata/.data/.bss) and the DOL's r2 (.sdata2) and r13 (.sdata)
  small-data areas (from `__init_registers`). A float or double read from initialised data is a literal
  (CodeWarrior put sora_melee's float constants in .data, not .rodata); words read from .data/.bss stay loads, with
  their dump values in `# data` lines.
- **The live fighter** (`g_ftManager` -> entry -> Fighter -> accessor +0xD8): the 51 module slots
  (soModuleEnumeration order) and each module object's vtable. A virtual call through `ma->mods[k]` is named
  from that vtable (`Status.changeStatusRequest`), including calls through a module's second vtable (+8).
  The fighter's kinetic energies (kinetic module +0x14 -> units {energy*, id, attr} of 12 bytes from +0x1C)
  name calls on `Kinetic.getEnergy(id)` results. The status table (soStatusModuleImpl +0x30, a
  soArrayVector whose pointers start at +0xC, indexed by status kind) maps each status to its uniq-process
  object, and so to the class and vtable. All of these were read from the dumps and agree with the
  probe's layout (`probes/dolphin/brawl_layout.py`). Claim `brawl.code.layout`.
- **BrawlHeaders** (declarations): argument counts, float or int argument registers, return kinds and
  parameter names, plus enums (`Fighter::Status::Kind`, the `Instance::Work` LA names of fighters and
  weapons, `Kinetic::Energy::Id`, `TermId`/`TermGroupId`, `SituationKind`). Also `RSBE01.lst` for globals,
  `gen/brawl_data.h` for IC-Basic labels, and `brawltool` (subaction names, and each own status named
  after its action's first Change Subaction).
- **CodeWarrior conventions it relies on**: `this` in r3; 8-byte structs (`Vec2f`) come back in r3:r4,
  larger ones through a hidden pointer in r3; `_savegpr_N`/`_restgpr_N` are frame plumbing; compiled
  switches are compare trees (folded back into `switch`) or `lwzx`/`bctr` tables; `x != 0` is
  `addic/subfe`, `x == 0` is `cntlzw/srwi 5`, int-to-float goes through 0x43300000 on the stack.

## Compression

Output bytes and lines against `tools/brawl_disasm.py` on the same functions (address, word, llvm-mc text,
branch-target names; tokens are about bytes/4):

| Sample (dump) | Functions | Lifted | brawl_disasm.py | Bytes | Lines |
|---|---|---|---|---|---|
| `fighter fox` (foxmarth) | 12 | 14.6 KB / 428 | 107 KB / 1757 | 7.4x | 4.1x |
| `fighter fox --all` | 53 | 46.4 KB / 1631 | 440 KB / 7431 | 9.5x | 4.6x |
| `fighter marth` (foxmarth) | 18 | 17.2 KB / 486 | 170 KB / 3015 | 9.9x | 6.2x |
| `fighter mario --all` (mariomk) | 8 | 5.2 KB / 137 | 47 KB / 827 | 9.1x | 6.0x |
| `fighter metaknight` (mariomk) | 12 | 6.3 KB / 182 | 48 KB / 848 | 7.6x | 4.7x |
| `func ftMetaknightKineticTransactor::` | 7 | 6.7 KB / 226 | 63 KB / 1057 | 9.5x | 4.7x |
| `func m91:` (all of ft_mario.rel, mariomk) | 705 | 202 KB / 7112 | 1497 KB / 25765 | 7.4x | 3.6x |

So it is 7.5-10x by bytes on status code and 4-6x by lines (2026-10-13, second revision). The resolved-call notes
(`/* soStatusModuleImpl @8077f5a8 */`, once per method per function) cost about 15-20% of the bytes against the
first revision (9-12x); lines are unchanged. `fighter fox --all` lifts 53 functions where it lifted 48: the map cuts
names at 57 characters, and the class names it cut short are now completed (5 more `ftFox...` classes match). A whole
fighter module is 7.4x (much of it is constructors and pool plumbing). It runs in under a second per fighter once the
class catalog is cached. A crash sweep (`fighter NAME --all` for 12 fighters on four dumps, and `func m<id>:` over
ft_mario, ft_fox, ft_marth and ft_luigi.rel, 1.15 MB of output) had no lift failures and no block the structurer left
unplaced.

## Classes, cross-references and struct layouts: tools/brawl_xref.py

*2026-10-13.* Recent Brawl ports made about 40 lifter calls but two to three times more trace inspections and sim
runs than Melee ports: the agents found out what a field means by experiment, because the lift printed raw offsets on
`this` and module calls went through vtables they resolved by hand. `tools/brawl_xref.py` (imported by the lifter; run
through `brawl_lift.py DUMP xref ...` and `structs ...`) adds three things.

- **The class catalog**: every vtable in the dump's data ([RTTI {name, bases}][offset to top][methods]), the class
  hierarchy from the RTTI base lists (every base with its offset), and where each class keeps its vtable pointers,
  read from the stores each named ctor makes into `this`. MWCC puts a class's vtable pointer after the members
  declared before its first virtual function: StageObject's (gfTask's) is at **+0x3C**, so a call on a weapon is
  `lwz r12, 0x3C(obj)` and slot +0xB4 of the primary vtable (`updateNodeSRT`), not slot +0xB4 of something at +0. Some
  modules also keep a second pointer 8 bytes before their primary vtable (soGroundModuleImpl +8 holds vtable - 8:
  `Ground.isTouch` is `lwz r12, 8(ground); lwz r12, 0xE4(r12)`, the primary's +0xDC). The catalog completes the map's
  truncated class names (7935 map entries end inside the class name: `execMapCorrection/[wnPikachuThunderJolt2StatusUniqProcess`
  is `wnPikachuThunderJolt2StatusUniqProcessRegular`, the vtable that holds it says so), which also gives those functions
  their `this`/`ma` parameters. About 0.3 s; cached.
- **The index**: one linear pass over every function (DOL and sora_melee by the map, the other modules by
  FuncIndex: 43k functions, 2.2M instructions, 17 s, then cached by the dump's hash in
  `$SM_CACHE_DIR/lift_xref/`, ~11 MB, loaded in 0.5 s). A small register tracker types values:
  `this` from `Class::method` (r4 for a struct-returning one), BrawlHeaders' typed parameters, the uniq process's
  accessor, moves and stack spills, loads of pointer fields whose type is known (`ma+0xD8` the enumeration, slot k a
  module, structs.toml's `C*` fields), calls whose declared return is a class pointer, `__dynamic_cast`, the module
  getters. It records direct calls, virtual calls as (static class, vtable pointer offset, slot), field reads and
  writes per class (with what was stored: a constant, a getter's result), static data reads/writes/address-takes
  (r2/r13-relative, lis-built), `operator new(size)` before a ctor, and ctors run on `this+off`.
- **Struct layouts**: `research/brawl/structs.toml`, regenerated by `brawl_lift.py DUMP structs --write` (64 classes:
  Fighter, StageObject, the accessor and enumeration, the kinetic module and every ftKineticEnergy* / soKineticEnergy*,
  ground module and shapes, status, motion, posture, work (soGeneralWorkSimple holds the LA/RA arrays), attack,
  article, link, Weapon, wnSimple, and the bases they hold; 957 offsets, 425 named: 404 from BrawlHeaders, 16 from
  getters, 4 guesses, 1 by hand). Each offset has its access types, read/write counts, the ctor's write and a writer
  and reader to start from. Names: a BrawlHeaders member (clang's record layout of the headers, moved to MWCC's vptr
  placement, laid out twice for the empty `soNull` base that MWCC sizes 0 or 4, and used only for a class whose
  header fits its accessed offsets with no getter disagreeing; soGeneralWorkSimple's members sit 4 bytes after clang's
  reading and the getters `getIntWorkSize` (+0x10) and `getFlagWorkSize` (+0x20) say so), a BrawlFuncMap getter or
  setter whose whole body is the access (`StageObject::isActive` +0x44), or a guess from what is stored (`lr`: a
  `getLr()` result). The lifter prints a named field as `this->lr/*+0x38*/` wherever it knows the class of the value
  (`this`, `ma`, a module, an owner or cast, a typed parameter, a pointer field, a declared return), and unnamed ones
  as before (`[this+0x34]`).

The lifter itself now resolves virtual calls through the catalog where it has no live object: the value's class
gives the vtable (at the pointer offset the ctors say), an abstract class with one implementation gives that one, and
one with several gives the method name and `/* soX vt+0x2c: 3 targets */`. A weapon's own code takes its modules from
a live instance of the weapon when the dump has one (pooled instances with Null modules are skipped), else from the
fighter, marked `(the fighter's)`. `soModuleAccesser::getXModule()` / `soExternalValueAccesser::getXModule(obj)`
print as the module (`Kinetic.x()`, `t1.ma->Kinetic.x()`). Declarations are now also found through the RTTI bases, so
`ftKineticEnergyMotion::updateEnergy(soModuleAccesser*)` names its accessor `ma` (it printed `a1->Motion...`).

### Worked examples

**1. The roll bug** (Fox/Mario rolls facing the wrong way at the end; the agent found `[this+0x38]`, "the lr at
reset", only through traces). On the foxmarth dump:
```
$ brawl_lift.py $D/foxmarth xref field ftKineticEnergyMotion 0x38
# ftKineticEnergyMotion +0x38 f32 lr (manual): 5 reads, 7 writes
 W f32   @808684e0  stfs f1, 56(r27)         ftKineticEnergyMotion::resetEnergy  <- getLr()
 R f32   @808687c0  lfs f1, 56(r28)          ftKineticEnergyMotion::updateEnergy
     | f1 = this->lr/*+0x38*/
# +0x38 through a soKineticEnergy* (a base: check the object is a ftKineticEnergyMotion)
 W f32   @80841028  stfs f31, 56(r3)         Fighter::notifyEventTurn
     | t5->lr/*+0x38*/ = a2
```
(the ctor's and resetEnergy's `= 1.0` and `Fighter::processFixPosition`'s write are in the full listing). In the lifted
updateEnergy the facing switch now reads `0,1: ... f1 = Posture.getLr()`, `5,7: goto` that, `default: f1 =
this->lr/*+0x38*/`, and `func Fighter::notifyEventTurn` shows the other writer: on an extern turn,
`t5 = cast<soKineticEnergy>(Kinetic.getEnergy(KE_Motion))`, then `if a2!=t5->lr/*+0x38*/ { [t5+0x44].f = -[t5+0x44].f;
t5->lr/*+0x38*/ = a2 }`. One query gives the writer, the reader, the modes that use it, and the turn path that updates
it, which the port had to find from traces.

**2. Pikachu's Thunder Jolt**, `wnPikachuThunderJolt2StatusUniqProcessRegular::execMapCorrection` (0x80A331F4, jolt
dump). Before: the header was `## execMapCorrection` (its class cut off by the map), the accessor was `a1`, and two
calls were `t1.vfb4()` and `.vf230(0)`. Now:
```
## wnPikachuThunderJolt2StatusUniqProcessRegular::execMapCorrection @80a331f4
 t1 = cast<StageObject>(owner)
 if LA_Bit[3] {
  t3 = Ground.isTouch(255,0)  /* soGroundModuleImpl @80732324 */
  ...
   t1.wnPikachuThunderJolt2::setPosition(&{sp40,sp44,sp48},&{sp20,sp24},1,0.0)
   t1.updateNodeSRT()  /* StageObject @8070f340 */
 ...
  cast<StageObject>(owner).deactivate(0)  /* Weapon @808e39dc */
```
The ground calls are the live jolt's modules (the dump was taken mid-move); `--follow 1` lifts isTouch, getCorrectPos,
getTouchNormal and setPosition, where the ground module's own fields print as `this->m_groundShapeArray/*+0x28*/` and
`this->m_moduleAccesser/*+0x54*/->Posture.getPos()`. `xref func soGroundModuleImpl::isTouch` lists its 58 virtual
call sites (all through the +8 pointer).

**3. Luigi's Green Missile travel** (divergence `brawl.luigi.missile-travel`: the ground step is ~0.988 x the stop
speed, "the source of the factor is not found"). Two dumps taken with the headless probe for this
(`BRAWL_PROBE_DUMP=236:...` and `242:...` on `tests/brawl/sp_luigi_missile_tap.txt`, 4 s each; in
`lift_xref/dumps/`). `fighter luigi` lists SpecialSRam; `funcs m99` shows ft_luigi.rel's kinetic dispatcher for types
100-109; kinetic type 102 (`func m99:bfb0`) sets the speed: `f30 = IC[4016]+(float)t5*IC[4017]` (t5 is RA_Basic[0],
the charge; with RA_Bit[18] set it takes IC[4025] instead) into the stop energy, `* Posture.getLr()`. The trace of the same run shows the stop
energy at 1.41667 with no acceleration and a step of exactly 1.4025 = 0.99 x 1.41667, and situation 2 (air): the factor
comes after the energies. The float 0.99 is in .sdata2 four times; `xref data` on them:
```
$ brawl_lift.py $D/luigimissile xref data 0x805a29b8
# 805a29b8:4 (.sdata2): 3 reads, 0 writes, 0 address-takes
 R f32   805a29b8 @80124548  lfs f0, -26984(r2)       grCollisionTest::testCollisionMainAir
     | f1 = (*[[this+0x32c]+0xc])(this,?,0.99*[this+0x8].f)
```
In testCollisionMainAir, `[this+0x8]` is the hit fraction (1.0 before the test); when the air collision test hits, the
object is moved by 0.99 x that fraction of its step. The missile slides along the floor in the air situation and hits
every tick. The divergence now cites it (not ported: the engine change is a port's job, and it is below the threshold).

## What the cross-references and layouts miss

- **Types** come from a linear pass: a nonvolatile register defined once keeps its type everywhere, the others are
  forgotten at branch targets and calls. A value reached through an untyped pointer, an array element
  (`[this+(i>>26&60)+0x1c]`), a container's `at()` or a list walk is not typed, so its fields are not indexed and its
  virtual calls are not resolved (`.vf60` in `soWorkManageModuleImpl::isFlag`).
- **Base pointers**: an access through a `soKineticEnergy*` is indexed under soKineticEnergy; `xref field` lists those
  accesses at the same offset as "through a base", which may be another derived class (the Captain Falcon / Ganondorf
  punch turns above write the energy's +0x38 too). Offsets past a base's size come from code that knows the real class.
- **Undeclared struct returns**: a method that returns a Vec3f through r3 but isn't in BrawlHeaders is recognised only
  when it is a `get`/`calc` method writing floats to r3+0 and +4 without reading through r3; otherwise its stores count
  as fields of the class (soMotionModuleImpl +0x0..+0x8 have stray `f32` accesses).
- **Header names** are tier 4 and laid out by clang, not MWCC. The vptr placement and `soNull` are corrected; a class
  whose header still misfits keeps its offsets unnamed (soArticle, the abstract modules). Names like
  `m_moduleEnumeration.m_resourceModule` are the header's member paths; arrays of pointers or primitives are split
  (`m_generalWorks[1]`), spacers (`_spacer`, `unk9C`) are not names.
- **Guesses** (`src = "guess"`) come from one stored getter result; read `name_ev` before trusting one.
- **The cache** is keyed by the dump's hash, structs.toml's and brawl_xref.py's: editing either rebuilds the index on
  the next query (17 s per dump). `structs --write` needs clang++ and BrawlHeaders (the header layouts are cached too).

## Fox: the lift against the hand port

brawl_article.c's rules, checked against the lifted functions it cites:

| Rule in the hand port | In the lift |
|---|---|
| Bullet at the fire node + (0, IC 4001, IC 4000) on the ground, (0, 4003, 4002) in the air; speed IC 4005 along IC 4004 (activeArticle 0x80A2947C) | yes: `getNodeGlobalPosition(node, &{0,IC[4001],IC[4000]})` and the air branch, then `wnFoxBlasterBullet::activate(.., lr, IC[4005], IC[4004])`; the node 440 comes from the other activeArticle overload |
| The bullet's lr is the fighter's turned round; speed (lr·spd·cos a, spd·sin a) (wnFoxBlasterBullet::activate 0x80A2DF9C) | yes: `Weapon::activate(&{.., -lr, ..})`, motion energy +8 = `lr*(spd*cos)`, +0xC = `spd*sin`, `Attack.setSpeed` |
| wnFoxBlaster::activate is Weapon::activate with its params (0x80A2C994) | yes |
| SpecialLwStart: stop energy x = speed / IC 4026, y 0 (initStatus 0x80A1BDB4) | yes, and more exactly: x = `Kinetic.getSumSpeed(mask 1).x / IC[4026]` (the summed speed, which the port reads off the stop energy), the energy enabled, the control and motion energies cleared |
| The reflector is up in 0x11A and 0x11B | yes: initStatus calls `Reflector.setStatus(0,1,2)` for 0x11A and 0x11B |
| Air: gravity on; while RA-Basic 2 − 1 > 0, speed and accel y 0, else accel −IC 4027; RA-Basic 2 counts down (execStatus 0x80A1BF08) | yes, line for line |
| SpecialLwLoop turns when the stick goes back past IC 3121 (not simulated: divergence `brawl.fox.reflector-turn`) | yes: `Controller.getStickX()*Posture.getLr()<=IC[3121]` and `!Turn.isTurn()` -> the Impl's vtable +0x40 (`m97:e824`, a `Turn.set`) |
| A reflect: speed turned round × the speed multiplier, Int_Life = Int_Init_Life × life multiplier (Weapon::reflect 0x808E56CC) | yes: `Kinetic.mulSpeed(&{-getSpeedMul(), 1.0, 1.0})`, then `mulAccel`, then `LA_Basic[4:Life] = (int)(Init_Life * getLifeMul())` |
| lr flips, the team becomes the reflector's (reflectSettingTeam 0x808E5890) | yes: `reverseLr`, `setTeam`, `setHitTeam`, `setTeamOwnerId` |
| A hit or a shield ends a bullet (notifyEventCollisionAttackCheck 0x808E5994) | yes: flags & 0x13 removes it; flag 4 and the reflect cases branch |
| wnFoxBlasterBullet's params are `<3999, 2, 23999, 1>` (0x80A2EBD0) | yes, in the class name |

Every rule the port implements shows in the lift. The lift also showed three details the first port didn't
follow; all three are now ported (2026-10-11) and two are traced:
- The reflector's uniq process (init and exec) is shared by 0x115, 0x11A, 0x11B **and 0x11C**
  (SpecialLwEnd), so the air gravity rule also runs in SpecialLwEnd (`tests/brawl/proj_shine_air_end`).
- `Weapon::reflect` scales the y speed by 1.0, not by the speed multiplier (claim `brawl.art.reflect-y`,
  untraced: Fox's lasers fly level).
- The SpecialLwLoop turn: `m97:e824` is `Turn.set(fighter +0x1CD30 -> +0x94, 1, 0)`, a 4-entry y-angle table
  (45, 90, 135, 180) that `soTurnModuleImpl::update` plays (claims `brawl.fox.reflector-turn`,
  `brawl.turn.table`; `proj_shine_turn`, `proj_shine_turn_air`).

Following the blaster's action script also gave two rules the lift alone didn't: 0C 1C is
`ftLogTransactor::resetLogActionInfo` (a new attack and its staleness, claim `brawl.hit.stale-at-start`), and a
Change Subaction to the playing subaction with a requirement that holds restarts it (`proj_laser_repeat`).
Fox's throws fire lasers through the same activeArticle (status 0x3C, Throw: along the gun, atan2 between RHaveN
and its offset point, the bullet in its Wait2 motion; claim `brawl.fox.throw-lasers`). That branch used to print
its two getNodeGlobalPosition calls as one garbled line (a Vec3f return taken as 16 bytes wrote over its
neighbour's x); it now reads `t13 = getNodeGlobalPosition(a3,0)`, `t14 = getNodeGlobalPosition(a3,
&{0.0,IC[4001],IC[4000]},0,0)`, `atan2(t14.y-t13.y, (t14.x-t13.x)*getLr())`.

## What is lossy or unresolved

- **A module that calls another module not in the dump** (PB-B-SSELVL, 2026-11-29): `sora_adv_stage.rel`'s calls into `sora_enemy.rel`
  print as one unnamed stub (`m40:48d80(...)`) when only module 40 is laid in, and as wrong DOL addresses (`fn_8000c804`) when module 41 sits
  past MEM2 (a REL24 branch reaches only 32 MB: the target 0x9400c804 wraps). Lay the callee in first (`brawl_relimg.py DUMP enm
  sora_enemy.rel`, no `--at`), then the caller over it with `--at`: the caller's relocations then resolve, and a call whose lift shows
  `fn_8000XXXX` is module 41's `m41:XXXX` (the low bits are its offset). The data its calls are passed (the stores before the `bl`)
  print in `asm`, not in the lift, when the call target is wrong.

- **Names**: virtual calls on objects it can't type print as `obj.vf2c()`: objects returned by unnamed calls,
  array elements, list walks (2026-10-13: `this`, casts, owners, typed fields and declared returns resolve through
  the class catalog, which also fixed calls through StageObject's +0x3C pointer that printed as `vfb4`). When a
  class has no vtable in the dump and no catalogued implementation, the method is guessed from BrawlHeaders'
  declaration order and printed with `?` (`resetEnergy?`). Header order matches the live vtables badly
  (checked on the 51 module classes), so treat `?` names as hints. Functions in REL modules other than
  sora_melee have no names (`m97:e824`); a header gives the vtable slots that hold one, and nothing names a
  non-virtual one but what it calls (`funcs`). Statuses with no Change Subaction in their action print as
  numbers. It reads the code as it is in RAM, so in a Project+ dump a Gecko hook shows up as a branch to an
  unnamed address (`fn_80xxxxxx`) inside the vanilla function it patches.
- **Arguments**: from the declaration when BrawlHeaders has one. Otherwise from the argument registers
  written since the last call, which can add a temporary or drop an argument passed through untouched.
  Without a declaration, the order between int and float arguments is a guess. The accessor `ma` is left
  out of argument lists.
- **Order**: single-use getters are folded into their use, and loads print where they are used, so a
  value read before a store or call can print after it. Assignments at a join print at the end of each
  predecessor (`r31 = t1` inside a branch). Long expressions used twice are named once (`e1 = ...`) where
  they were computed.
- **Return values**: shown when declared, or when an instruction other than a call writes r3/f1 on the
  way out. A function that returns its callee's result can show a bare `ret`. A struct returned through the
  hidden pointer is sized from its type (Vec2f 8, Vec3f 12, Vec4f 16; 16 when unknown).
- **Calls**: every call prints. A getter-named call (`get`, `is`, `check`, `calc`...) whose result is used once is
  folded into that use, which may print after a store or call that ran later. One whose result nothing reads prints
  as a statement: it has an effect, or a float it left in f1 is passed on (`Posture.getLr()` before `Turn.set(..)`,
  whose declaration lacks the float). An `if` whose arms are both empty prints its test when the test calls
  something. Hidden arguments (a float left in f1, a register passed through untouched) don't show.
  CapturePulled's initStatus now shows `this.getMotionKind(126,129,&sp8)` before `RA_Basic[0] = sp8` (it used to
  print the store from nowhere).
- **Bit tricks**: carry chains, `rlwimi` bitfield packing and `mulhw` division print as their operations.
  Signed and unsigned compares print alike.
- **Control flow**: irreducible or shared tails print as `goto L<addr>` / `L<addr>:`. Short-circuit
  conditions become nested `if`s. Nested list walks lift with their bodies: `soJostleManager::processEffect`'s pair
  loops call `t5.soJostle::check(t6,..,1)` (they printed empty while a `check`-named call with an unused result was
  dropped as a pure getter). A loop variable's assignment can print inside the inner loop (`r22 = t5`: the join
  assignment sits at the end of the outer loop's last block, which is the inner loop's test). Unreachable code
  (after an unconditional branch) is not lifted.
- **Data**: `# data` shows 8 elements of a table and 4 words behind an address; a table's length isn't known (read
  more with `data ADDR:LEN`). Values are the dump's: a .data or .bss static the game writes shows its value at the
  dump's tick, and a float in .data taken as a literal could be such a static. Words read from fixed addresses
  print as `[0x...]` rather than inlined for that reason.
- **Function boundaries** in unnamed modules come from `FuncIndex`. A function reached only through a pointer built
  at run time and placed straight after code that ends in a call would merge into the function before it, and
  dead code after a `blr` that something branches into could split one; neither showed in the four fighter
  modules checked. The DOL's few unmapped gaps have no index: `func` on such an address lifts from the address.
- **Stack**: a stack struct passed by address prints as `&{a,b,c}` (its words up to the first gap).
  What the callee writes back reads as `sp28.x`. Locals set on some paths only become `spNN` variables.

## How a porting agent should use it

1. Take a dump in a match with the fighter (docs/porting/brawl.md step 4), on the cache drive.
2. `brawl_lift.py DUMP fighter NAME -o <cache>/NAME.lst`: read the statuses list and each class's init,
   exec, exit and other methods. They are grouped by uniq-process class, with the statuses that share it. Its last
   line names the fighter's `ft_<name>.rel` module.
3. Follow what it calls: `func Class:: --follow 1` (transactors, `wn<Name>*` articles, kinetic
   transactors). For the fighter's own module: `funcs m91` lists every function with the vtable slots that hold
   it, the calls it makes and its callers; `func m91:e60c` (or any address inside a function: a call site, a probe
   trace's LR) lifts the whole function; `func m91:` lifts the module. Constants are already values and tables
   `tbl_ADDR[i]` with `# data` under the function; `data 0xADDR:LEN` (`-t f32` etc.) reads more of a table, a
   static struct or a vtable, so `brawl_disasm.py --words` isn't needed. `vtable 0xADDR` names a vtable's entries.
   When a field's meaning is the question, ask the index before a trace: `xref field CLASS OFF` (every writer and
   reader, through base and derived classes, with the lifted lines), `structs CLASS` (the class's offsets, types,
   names and where each is written), `xref func NAME` (who calls it, including virtual calls through the slots that
   hold it), `xref data 0xADDR` (who reads a static or a constant; a float constant's lifted lines show its value).
   A name in a lift (`this->lr/*+0x38*/`) comes from research/brawl/structs.toml: its `src` says how far to trust it.
   When a port settles what a field is, set its name there with `src = "manual"` and a `note` (regeneration keeps it).
4. Cite the function and address from the `##` header (`// ref: ftFoxStatusUniqProcessReflector::
   execStatus (0x80A1BF08)`). Check `?`-named calls, `vfNN` calls, folded getter order and hidden float arguments (a
   bare getter line just before a call) in the disassembly (`asm 0xADDR:LEN` or `brawl_disasm.py`) before a rule
   depends on them. Every rule still gets a claim and a trace.
