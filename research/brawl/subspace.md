# Brawl's Subspace Emissary enemies, and a PvE mode built on them

*2026-11-28 (PB-B-SSE, PB-B-SSE2, PB-B-SSE3, PB-B-SSE4), 2026-11-29 (PB-B-SSELVL: the levels' placement data, §11; PB-B-SSEFX: the sound / effect audit of every enemy and weapon, §16). Research, a design proposal, and one enemy (the plain Primid, and the Metal Primid) imported and in play as a World entity (§8), run from its own scripts with its sounds and effects (§10). Everything about game data
is from the user's own extracted files (BRAWL_ISO); extracted assets may be committed in the repo. Names and behaviour of the enemies from SSBWiki are a
secondary source (CC BY-SA, https://www.ssbwiki.com/Subspace_Army and each enemy's page; cited, not copied), below the game's code and data.
Status words as in research/README.md: "read" = from the files or the lifted code, "inferred" = fitted or guessed, nothing here is traced yet.*

## 1. Summary

- The enemies' code is `module/sora_enemy.rel` (module id 41, 2730 functions, ~80 per-enemy classes). The lifter reads it once it is in a
  RAM image: `tools/brawl_relimg.py` (new) lays any REL from the user's files into a probe dump (applies its relocations, links its header),
  so `tools/brawl_lift.py` lists, lifts and cross-references it like a loaded module. No SSE level boot is needed.
- The data is moveset-format: each enemy is a Sakurai archive of subactions with PSA-style scripts and a model with ~70 CHR0 motions, the same
  containers as a fighter's, not a new format. The Primid is in `stage/adventure/adventure_common.arc`; most other enemies sit in each level's
  `.pac` (`/1.0/1.<2k>` and `/1.0/1.<2k+1>` for enemy kind k).
- The cross-game layer needs no new mechanism for hitting: an enemy that is a Brawl article hits any game's fighter through the existing
  article path (`brawl_art_xg_out`), and it is hit through runtime pieces (`sm_piece.h`: any entity's hitboxes of any game against a
  hittable box; a piece's hit gets only damage today, §5 says what to add).
- Built: the importer and a rollback-safe enemy sim core (`engine/games/brawl/brawl_enemy.[ch]`), `brawltool GAME enemy`, a ctest; and (PB-B-SSE2, §8) the enemy as a World
  entity (`brawl_art_enemy.c`, `BRAWL_ARTC_ENEMY`), hit through a hittable piece, drawn, behind the debug flag `--pve-enemy brawl:primid --pve-count N`, with a cross-game ctest
  (`frontend_enemy`). Not built: waves, score, the other enemies, a Dolphin trace (§6, §7).

## 2. The code

### 2.1 Lifting sora_enemy.rel

`tools/brawl_lift.py` needs a RAM dump with the module loaded; match dumps hold sora_melee and the fighters', not the SSE modules. The REL
file is a standard Nintendo REL (header, section table, imports with per-module relocation lists). `brawl_relimg.py [--at ADDR] DUMP OUT
REL...` does what the game's OSLink does: sections laid out, relocations against the DOL (module 0), itself and the modules in the dump
(ADDR32/24/16/HA/LO/HI, REL24/14), header linked into the list at 0x800030C8. `--at 0x8067406c` puts it in MEM1 over the menu modules (ids 1,
10, 11, 16, 17, 18 leave the list) because the lifter and tools/brawl_xref.py read vtables and code only below 0x81800000; a marker word in
the header ('RELI') makes the lifter drop BrawlFuncMap's names inside the module (the map names the menu modules that used to load there).
Two lifter fixes: `funcs` clamps a function's end to the text section; the map filter above. Result: 2398 functions found, 480 vtables
(classes and bases from RTTI), `func m41:3fab0` etc. lift at the usual 7x compression. Recipe:

    D=<cache>/brawllift; E=$BRAWL_ISO/DATA/files/module
    python3 tools/brawl_relimg.py --at 0x8067406c $D/foxmarth $D/sse $E/sora_enemy.rel
    python3 tools/brawl_lift.py $D/sse funcs m41           # then: func m41:ADDR, xref data 0xVTABLE, vtable 0xVTABLE

(The same recipe lifts every `sora_adv_*.rel`, the SSE's menu and stage modules, and a stage's own module; ids 41 and the sora_adv ones are free in match dumps.)

### 2.2 Class layout (read)

- `Enemy` is a StageObject (gfTask vtable pointer at +0x3C) with the fighters' module set behind the accessor at +0x1B4: status, motion, kinetic,
  ground, area, link, team, resource, stop, damage, collision-hit, turn, switch-decide, territory, AI, general-term-decide, value and extend-param accessers. The
  enemy-specific ones are `emStatusModuleImpl`, `emKineticModuleImpl` (+ `emKineticEnergy`), `emGroundModuleImpl`, `emDamageModuleImpl`,
  `emCollisionHitModuleImpl`, `emAIModuleImpl`, `emTerritoryModuleImpl`, `emTurnModuleImpl`, `emSwitchDecideModuleImpl`, `emTargetSearchUnit`. Managers: `emManager`, `emInfo`,
  `emCreate`, `emWeaponManager` (enemies' shots: `wnemSimple`, `wnemSwHolder`).
- One class per enemy, `em<Name>`, 23 vtable slots (the Enemy base's plus its own processUpdate / processHit / processFixPosition / processDead...), a
  `em<Name>ParamAccesser`, and a mediator `soArticleMediatorImpl<... emX ..., soKindInfoGeneric<1, N>>` that fixes the **enemy kind N** (Primid
  23). Per-enemy weapon logic is `wnem<Name>Proc` (strings: `wnemPrimProc::BoomerangFly`).
- Statuses are **PSA scripts, not C++ uniq-process classes**: the Sakurai archive carries `statusAnimCmd_*` / `gameAnimCmd_*` roots and the
  common AI checks (`CommonAICheckDamageGround`, `CommonAICheckDeath`, `...CheckGroundCliffOverFront`, `...TerritoryTouchFront`) as external
  calls into the common enemy archive (`EnmCommon`, adventure_common child 300). The enemy's C++ supplies requirements and the module set; the
  behaviour (walk, turn, notice, attack) is data. That is why one importer covers them all, and why a PSA-driven enemy could run on the existing interpreter (§5).
- Damage: `emDamageModuleImpl::storeDamage` = `soDamageModuleImpl::storeDamage(damage * IC[3066])` (enemies take the fighters' damage module; each damage point adds 1.5 percent, which only
  feeds the knockback) and enemy hitboxes use the same collision-attack module. **Enemies have hit points** (§9: HP = parameter word 0 + word 1 x a difficulty-table entry; each hit's
  damage comes off; at zero the enemy is launched by a kill blow and defeated when its reaction ends; claims brawl.enemy.hp, brawl.enemy.death). Weapons (`wnemSimple`, "hp: %f / %f damage: %f",
  the `HpZero` proc) have their own.
- Spawning: `emCreate` / `emManager` make an enemy by kind from a level's generator record (the stage archive's `BLOC` / `GENE` data, `ItmXXXGen`, `genParamSet`).
  The level files (271 in stage/adventure, 505 MB) place enemies with spawn points, doors and triggers in BLOC records, read since PB-B-SSELVL (§11); ADPM is not decoded.

## 3. The data

### 3.1 Where (read)

`stage/adventure/adventure_common.arc` (ARC, compressed): children by index. Enemy kind k: `2k` is the **parameter / script archive** `Enm<Name>`
(one moveset-format child), `2k+1` is `Enm<Name>Brres` (the model, textures, ~70 motions, and a group-1 child `ef_<name>`: REFF/REFT effects). The Primid
(k = 23: indices 46, 47) has variants as extra script archives that reuse its Brres (redirect entries): Metal, Big, Boomerang, Fire, Superscope, Sword (56..71);
`WpnPrimFaceNNBrres` (200..219) are the 20 faces. Other kinds are in the level `.pac`s: `/1.0/1.<2k>/1.0` (script archive, strings such as `Collapses`, `Damage`, `Fall`) and
`/1.0/1.<2k+1>/{2.0 model, 3.0 textures, 4.N motions, 8.0 effects}` (Goomba, kind 0 in 060001.pac; Koopa Paratroopa, kind 25 in the same file). `ItmFigureEnemy.pac` holds the
trophies, `effect/enemy/ef_*.pac` the effects, `menu/msg/adv_enemy_name_en.msbin` the names, `sora_enemy.rel` the code.

### 3.2 The Primid's archive (read)

Sakurai archive (brawl_moveset.h): sections `data`, `HitDataSet`, `SetableNodeData`, `cameraRangeSet`, `CameraClipSphereData`, 30 external calls to EnmCommon. The `data`
root's word 0 is the subaction table (`{u8 blend, u8 flags, u16, u32 name}`, 93 entries named after the motion: Wait1..3, Walk, Turn, RunLoop, Punch, Kick, Push, HardPunch*, Rush*,
HeadButtHi*, Sliding, Damage1..3, FallRoll, DownBound, Down, DownStand, BulletMode, Capture, then the variants' own: Boomerang*, Flame*, Scope*, Sword*...). Word 7 points at the parameter block (45 words before the name strings; its first 24 are listed) (10, 1.4, 25, 10, 20, 8, 15, ... 90, 450, 90; named in §9: HP base and scale, the AI's choice weights, the flinch limit). Words 10..18 are script tables in threes of 93 entries; table 10 holds the main
scripts. The motion for subaction i is the Brres child CHR0 named `EnmPrim<name>` (frame counts: Wait1 101, Walk 51, Punch 31, Kick 42).

### 3.3 The enemies' hitbox event (read; the lift confirms its head, PB-B-SSE2)

The Primid's blows use `06 19` (47 arguments), not 06 00. The lifted handler (`soCollisionAttackModuleImpl::notifyEventAnimCmd`, types 0 / 21 / 25 / 26 share one hitbox set; type 25 =
06 19 is the **ramping** form) reads the hitbox id, part and bone as ints, the damage as an int, then the size and four per-frame ramp rates as scalars, adding rate x frames to the
damage / angle / growth / size. The importer's layout (value arguments 0 id, 2 bone, 3 damage, 4 size, 5 angle, 6 knockback growth, 8 base knockback, 12 / 14 / 16 the offset's y / x / z)
agrees with that head and with the geometry: posing the skeleton by the Punch's CHR0 puts bone 17's hitbox 13.9 ahead of the body and 11.8 up. Punch: 8% (hitboxes on bones 17, 15, 39; angle
30 / 30 / 45, kbg 100, bkb 24), hitbox 2 deleted by `06 03` at frame 12, the others by `06 04` at frame 16; Kick 9% (angle 40, kbg 16); HardPunch 15%. **The blows sit in an If** on IC-Basic
21007 == 31: the true branch is the three 8% hitboxes, the else the two 4% ones (the importer used to read both as one sequence); IC-Basic 21007 is the kind (§10), so the true branch
is the Big Primid's and the plain Primid runs the else (claim brawl.enemy.hitbox-branch). kbg / bkb positions are a fit (not read from the lifted stack).

### 3.4 Constants in the sim: what the lifter settled, what stays inferred (PB-B-SSE2)

Read with the lifter (`brawl_relimg.py` + `brawl_lift.py`, §2.1) and the files:
- **The module holds no behaviour constants.** `emPrimParamAccesser` (`m41:41628 / 416f0 / 4175c`) only returns pointers into the resource's parameter data (ids 4000..4008, 24000, 44000..44033:
  the block's 34 parameter sets, offsets `0xd80`, `0xf0c`, ... from the data start); `emKineticEnergy::update` (`m41:1dc70`) is a generic speed / acceleration / limit energy; `emAIModuleImpl`
  (`m41:29cf8`) executes AI events (group `0x6A`) of the status scripts. Walk, turn, notice and attack are the scripts', which read the 24-word block (word 7: 10, 1.4, 25, 10, 20, 8, 15, ...,
  25, 90, 450, 90, 1, 1.3: unnamed; the scripts' reads were not followed).
- **Walk speed 0.3999 a frame**: Walk's TransN travel over its 51 frames (Walk carries the character-moving flag 0x04); replaces the guessed 0.55.
- **Reach**: the farthest forward point the posed Punch hitboxes reach (13.9); replaces the guessed 11.
- **Blows**: each hitbox's place on every frame it is up is the skeleton posed by the motion (`BrawlEnemyHb.trk`), the window the script's own `06 03 / 06 04`; replaces "offset + 8 up, four frames".
- **Death** (claim brawl.enemy.death): its hit points run out (§9), the dead area (`m41:5e74`: `soGroundUtil::checkDeadArea` sets RA-Bit[8] / LA-Bit[2], read by `CommonAICheckAreaOut`) or a link
  message (`m41:6d04`, a `soLinkModule` event callback that sets RA-Bit[3] / LA-Bit[0] on the linked enemy: a parent's death takes its children; it is not the trigger manager's). **There is no
  percent threshold**: the percent (`storeDamage(damage * IC[3066])`) only feeds the knockback. (Earlier text here said no stamina value exists: that was read of the module's C++ strings alone;
  the hit points are a work float, `LA-Float[1]`, set at creation from the parameter block, so no string names them.)
Still inferred, each marked in `brawl_enemy.c` (claim brawl.enemy.primid-constants): notice distance 60, weight 95, gravity 0.1, fall limit 1.8, the normal launch's speed (0.03 per knockback unit)
and hitstun (0.4 per knockback unit; the game's are VAL[3000] x 0.03 x 0.5 and the frames of `m41:fd44`, §9), and the hittable box (9 x 15 from the five hurt capsules of `HitDataSet`: radius 3.1 body, 1.3 arms, 1.7 legs). They are fit targets for
a trace.

## 4. Roster (ported cost)

Cost classes: **W** walker (ground AI, melee, ~1 fighter-sized scripted moveset), **F** flier, **S** shooter (adds a weapon article), **P** spawner / trap, **B** boss (multi-part, scripts of
its own). Class names are the module's; the wiki name is the likely match (the message file's order is the exact one; the 93-word names are the motions'). "Kind" is the mediator's id where it
was read (25 of 80); the rest follow from the pac index. Costs assume the Primid path (importer + PSA scripts + the generic enemy entity) exists; the first of a family costs more.

| Class (kind) | Enemy (wiki) | Behaviour | Cost |
|---|---|---|---|
| emPrim (23) | Primid, Scope, Sword, Boom, Metal, Fire, Big | walks, jabs / kicks; variants carry a weapon (boomerang, flames, super scope, sword) | W first; variants S |
| emKuribo, emDekakuribo, emKokkon, emPatapata, emHammerbros, emKiller | Goomba, Giant Goomba, Koopa Troopa, Paratroopa, Hammer Bro, Bullet Bill | Bowser's army: walkers, a flier, a thrower, a cannon shot | W / F / S |
| emRobobeam, emRobodistance, emRobohoming, emRobopunch (37..39) | R.O.B. Squad (Sentry, Launcher, Blaster) | stationary or slow shooters | S |
| emSpar, emCymal, emRoada, emPopperam (1), emFeyesh?, emMite (...), emTeckin, emTautau, emShelly, emBitan, emFaulong, emBombhead (27), emNgagog, emFlows, emGhamgha (36), emJdus, emBucyulus, emBotron (9), emGyraan (11), emAroaros, emPacci, emCataguard (41), emArman (42), emSiralamos (12), emJyakeel, emBoobas, emGalfire | the ~30 originals: Spaak, Cymul, Roader, Poppant, Mite, Ticken, Towtow, Shellpod, Bytan, Floow, Bombed, Nagagog, Glunder, Gamyga, Bucculus, Roturret, Armight, Auroros, Puppit, Greap, Armank, Trowlon, Jyk, Borboras, Glire... | walkers, hoppers, rollers, turrets, flyers, bombers | W (most), S (Spaak, Roturret, Glunder), F (Feyesh, Bytan, Floow), P (Mite swarms, Jyk) |
| emDeathpod (6) | Generator / Quark Mine traps | spawners and hazards | P |
| emBosspackun (46), emGalleom (51), emRayquaza (53), emDuon (54), emPorky (55), emMetaridley (56), emRidley, emFalconflyer, emTaboo (58), emMasterhand (59), emCrazyhand (60) | Petey Piranha, Galleom, Rayquaza, Duon, Porky, Meta Ridley, Ridley, Tabuu, (Master / Crazy Hand are the classic-mode bosses) | multi-part bosses with weapon classes (`wnemDuon*`, Galleom's arms) | B (several weeks each; later) |

Order of ports and what each needs is §7.

## 5. Design: a PvE mode beyond Multi-Man (a proposal; the owner decides)

### 5.1 The mode

**Smash Horde** (name open): up to four players, fighters of any game, one stage of any game; enemies come in **waves from spawn points** (the stage's respawn / item points, ledge-safe
floors) drawn from **mixes by difficulty tier** (Primids and Goombas first; flyers, shooters and R.O.B. units in the middle tiers; originals later); a **boss** at milestones (every 10th wave); rewards are a
**score** (damage x enemy tier, combos, no-damage bonus) and **stickers-like drops** (cosmetic collectibles or temporary items; the existing item layer carries them). Fighters keep their games'
rules; enemies are Brawl's rules. Rules choices (owner): friendly fire, revives, whether enemy hits scale to the fighter's game (the `xg.hit.*` parameters already exist).
Frontend: a mode entry next to Beat swap (`--pve ...` as the flag; FRONTEND §), with `--pve-enemy brawl:primid --pve-count N` the debug form that spawns N of one enemy.

### 5.2 The engine shape

Enemies are **articles of the Brawl module** (`SM_KIND_ARTICLE`, `BrawlArtExt.code = BRAWL_ARTC_ENEMY`, `Article.credit = -1`), run in the same phases as Brawl's other articles (act / move / collide / place /
detect / resolve), so the fighters' and articles' existing paths do the cross-game work:

- **Enemy hits a fighter**: `art_vs_fighter` for Brawl fighters; `brawl_art_xg_out` / `xg_back` for other games' (XHit: damage, kbg/bkb/wkb, angle, element, hitlag), the victim's game applying
  its own knockback. The enemy's hitboxes are `Hitbox`es placed on its model's bones (the 06 19 event).
- **A fighter (any game) hits an enemy**: through a **hittable piece** (`SM_PIECEF_HITTABLE | SM_PIECEF_NOTOP`) that follows the enemy's hurt box each frame; `pieces_detect` already tests every live
  entity's hitboxes of every game against it, once per attacker and group. `PieceHit` carries only damage today; the addition is the hitbox's `angle, kbg, bkb, wkb, element, hitlag_mul` and the attacker's side
  (all in `Hitbox`), appended to the struct (behaviour of existing pieces unchanged). The enemy's own game (`PieceRules.hit`) then computes knockback by the fighters' formula with its weight
  (`brawl_knockback_weight`, already in brawl_damage.c) and enters its damage subaction. Damage and credit go to `article_credit`, so score and KOs stay per player.
- **Spawning** is sim state: a `PveState` in `World.game_ext[SM_GAME_BRAWL]` (the wave number, the spawn timer, the remaining count and a seed) so a snapshot has it; spawn points and wave timing draw from
  `rng_gameplay` (or `sm_tiebreak_draw`-style keyed draws, which consume no stream: preferred, so a rollback re-draws the same wave). The enemies are entities in the existing array: snapshots
  carry them (the entity cap's 24 item slots are the budget; waves cap at ~12 live; bosses take more slots for parts).
- **Determinism / rollback / netplay**: enemy AI reads fighters' positions (sim state) and its own POD (the `BrawlEnemy` struct is POD, f32, no libm, no statics; the test proves two runs and a restore agree
  byte for byte). The mode is a match rule: peers agree on it in the match setup like the beat rule; the spawn seed is the match seed. Enemy data (parameter blocks, hitboxes, clip lengths)
  belongs in `MatchAssets` (the data arena, like `BRAWL_WORD_ITEMS`), built at setup and hashed in `match_assets_hash`, so peers with different files refuse to play.
- **Core vs Brawl split** (DESIGN §2): the core gains only the `PieceHit` fields, a `MatchRules.pve` word and the generic entity cap handling; every enemy rule (AI, statuses, knockback, death)
  stays in `engine/games/brawl/brawl_enemy*.c`. A later game's enemies (Smash 4's Subspace-like, Ultimate's Spirits battles) would be their module's own articles on the same two seams.
- **Frontend**: players, HUD, camera and results keep treating fighter bodies only; an enemy's KO credit is a `HitEvent.owner` event, like a laser's. The camera should not track enemies; the HUD gets a wave / score
  strip. The mode starts from the CSS like Beat swap and falls back to the debug flag until then.

### 5.3 For DESIGN.md / FRONTEND.md (short, not merged)

> **PvE (bonus).** Brawl's Subspace enemies run as Brawl articles on any stage; fighters of every game hit and are hit by them through the cross-game boundary (articles out, hittable pieces in). Waves,
> milestones and score are a match rule with sim-state spawn data, so the mode is rollback-safe. Out of scope for accuracy: the adventure's levels and story (DESIGN §1.1 "Out"); in scope: the enemies' own rules (Tier 2/3).
> FRONTEND: a `--pve` mode entry; debug `--pve-enemy brawl:primid --pve-count N`; the HUD's wave strip; results with score.

## 6. The prototype, and what was traced

Built (`engine/games/brawl/brawl_enemy.[ch]`, `brawltool GAME enemy [KIND]`, ctest `brawl_enemy_test`, SKIPs without BRAWL_ISO):

- **Importer** (from the user's files at run time): the Primid's 93 subactions (names, blend, flags, motion frame counts from the CHR0s), its parameter words and its Punch / Kick hitboxes from the
  `06 19` events. `brawltool $BRAWL_ISO enemy 23` prints them.
- **Sim core**: a POD `BrawlEnemy` (wait, notice, walk, punch with the script's frames, damage / fly / down, KO on the blast zone), a `BrawlEnemyHit` shaped like an XHit (what a fighter of any game's hit becomes: damage,
  kbg, bkb, wkb, angle, side, hitlag), the fighters' knockback formula, and `brawl_enemy_hitboxes` describing the blow. The test: two runs and a save at tick 90 resumed give identical bytes; the enemy walks to a fighter
  and its blow lands; a hit launches it.
- **Then (PB-B-SSE2)**: the enemy as a World entity, hit and hitting across games, drawn, behind a debug flag: §8.
- **Not traced**: the sim's numbers are not compared with Dolphin: no SSE level boots in our probe, and a Primid trace needs the probe's SSE start (a save with Subspace unlocked, a stage chosen through
  the adventure menu or the debug menu) and a Primid's state logged like a fighter's (the probe's article walk covers `Weapon`, not `Enemy`: `probes/dolphin/brawl_layout.py` needs `emManager`'s list;
  the module's names come from `tools/brawl_relimg.py` / the lifter). Until then every number marked inferred in §3.4 is a fit target.

## 7. Next steps

1. A Dolphin trace of a Primid, then fit §3.4's inferred constants and settle the If branch of §3.3. It needs what §6 says (the SSE start, `emManager`'s list in the probe's article walk),
   and `sora_enemy.rel` / `sora_adv_stage.rel` names for the probe's `BrawlFuncMap`. Not cheap: the probe boots a match, not the adventure's menu flow.
2. Run the Primid's PSA statuses (the scripts, not the sim core's state machine): the common AI scripts (`CommonAICheck*`, `EnmCommon`) as an interpreter over the existing article script
   machinery; then Wait2 / Wait3, Turn, Kick, Push, HardPunch, Damage 1..3, the down states and the variants (Metal, Big, Boomerang, Fire, Super Scope, Sword) come from data.
3. Waves and score: `PveState` in `World.game_ext[SM_GAME_BRAWL]` (BrawlWorld has 20 spare bytes), spawn points by keyed draws, `MatchRules.pve`, the HUD strip, the CSS entry. The debug flag
   spawns once and a KO'd enemy returns to its spawn point after 180 frames; that is the whole of "waves" so far.
4. Next enemies by cost: Goomba, Koopa Troopa (shells), Hammer Bro (thrown hammers: `wnem` weapon), Bullet Bill (a shot), Giant Goomba; then R.O.B. Squad (shooters), then the originals family by
   family; the generators; bosses last (Petey, Galleom, Ridley).
5. The level data: the BLOC records are decoded (§11, which lists what playing a level needs next); ADPM, EPBM / EPSP are not.
6. NETPLAY_BUILD_ID: PB-B-SSE2 grew no World or snapshot layout (below), so no bump is needed for it. The mode is local only: `--pve-enemy` is a session option (`FSession.pve_enemy`), not in the
   match descriptor, so a netplay peer would not agree on the assets; a netplay mode would carry it in `MatchDesc` (a layout change: bump then).

## 8. As built: the enemy in play (PB-B-SSE2, 2026-11-28)

**The entity** (`engine/games/brawl/brawl_art_enemy.c`): an `SM_KIND_ARTICLE` of the Brawl module, `BrawlArtExt.code = BRAWL_ARTC_ENEMY` (appended to the enum), no owner (`Article.credit -1`),
its sim core in `BrawlArtExt.en` (`BrawlEnemy`, 56 bytes of POD, its own LCG stream: nothing is drawn from a World stream, so a rollback re-draws the same wave). Hooks into
`brawl_article.c`: `brawl_art_act_inner` runs the enemy's whole frame (nearest fighter of any game in Brawl units through `xg_unit_ratio`, the floor under it and ahead of it through
`env_floor_below`, the core's step, its place, its hitboxes, its piece); move / collide / late do nothing for it; `brawl_art_resolve_inner` clears its outcome; `art_vs_fighter`
lets it through (a Brawl fighter's own reflector / shield / hurt-part path: its hitboxes are shieldable, not reflectable); `brawl_art_xg_out` lists it (another game's fighter gets an XHit
from its hitbox, the victim's game applies its own knockback: `brawl_art_xg_back` records it); `brawl_art_draw_info` is false for it (its model is the frontend's own,
`brawl_enemy_view`). The countdown holds it (`sm_counting_down`).

**Being hit**: `Piece` (`SM_PIECEF_HITTABLE | SM_PIECEF_NOTOP`, kind 0x50, 9 x 15, following the enemy each frame) and `PieceRules.hit` (`kBrawlPieceRules`, the Brawl module's first):
`pieces_detect` tests every live entity's hitboxes of every game against it; `PieceHit` now carries `angle, element, kbg, bkb, wkb, hitlag_mul` beside the damage (appended; existing pieces
ignore them), and the enemy takes the hit by the fighters' formula with its weight (`brawl_enemy_take_hit`), turning to the attacker and entering Damage1 / Damage2. Enemies don't hurt each other.

**Data**: `BrawlEnemyData` (importer output, ~100 KB: subactions, frame counts, hitboxes with their posed tracks, parameter block) is built from the user's files into Brawl's data arena at match
setup (`BRAWL_WORD_ENEMY`; `MatchKey.enemies`, `brawl_match_add_enemies`), so it is in the assets hash; a match with no Brawl fighter gets Brawl's module and the enemy's data through
`MatchKey.enemies` alone (the key's `used` set and the builder).

**Drawing**: `brawl_draw_enemies` (models.c) with `brawl_enemy_model_*` (brawl_model.c: `Enm<Name>Brres`'s model and one CHR0 per subaction, the skeleton, the pose with TransN kept at rest
for character-moving motions); its piece's debug box is hidden over models.

**Flag**: `--pve-enemy brawl:primid --pve-count N` (default 1, at most 12; off without the flag) spawns N at the match's start around the fighters, alternately left and right, standing on the first
floor under each spot (`brawl_enemies_spawn`: positions a function of the match seed alone), on any stage of any game. A KO'd one returns to its spawn point after 180 frames.

**Cross-game result** (`frontend_enemy`): a Primid and, alone with it on Brawl's Final Destination, an SSB64, Melee, Brawl, Smash 4 and Ultimate fighter (and Melee's Fox on SSB64's Dream Land, Ultimate's
Mario on Melee's Final Destination): the Primid walks up and its 8% punch lands on each (the victim's game applies its own knockback to the XHit; `Brawl` through `art_vs_fighter`); each one's jabs
reach its piece and it takes the attacker's damage and is knocked about; an idle fighter does not damage it; a restore-and-resim of 200 ticks across two spawns, jabs and the punch is
byte-identical at every tick (with a negative control).

**Layout**: nothing in World or any snapshot grew. `BrawlArtExt` is inside `Entity.game_ext` (same size: its static assert holds), `PieceHit` is a call argument, `MatchKey` and `FSession` are
frontend context (not snapshotted, not hashed), `MatchAssets.game_words` has the same size (a new index, 0 when off). Off, no byte of any match changes. No `NETPLAY_BUILD_ID` bump.

## 9. Hit points and defeat (PB-B-SSE3, 2026-11-28)

The owner remembered Subspace enemies having HP; they do. Read with the lifter (`brawl_relimg.py` + `brawl_lift.py`, §2.1), not traced against a running game.

**The rule.** `Enemy`'s init (`m41:3e50`) sets two work floats, `LA-Float[1]` (hit points left) and `[3]` (the maximum), to
`HP = VAL[3060] + VAL[3061] * D` (just `VAL[3060]` when `VAL[3061]` is 0; `VAL[3060] == -1` leaves it at -1, "no HP": only the blast zone defeats it). `VAL[3060]` / `[3061]` are the first two floats of
the enemy archive's header word 7 block (`emValueAccesser`, `m41:22480`: ids 3060 / 3061 read `resource+0x28`, which `m41:1f57c` / `m41:1f798` set to header word 7): the Primid has 10 and 1.4.
`D` is `m41:3678`: a table indexed by the SSE difficulty (1..5) and the placement's tier (0..14), 5 x 15 floats at `EnmCommon.commonData` word 3 (IC 43002; two more tables, IC 43038 / 43039,
are chosen by two stage flags). The Primid's first row (lowest difficulty) has 0, 0.3, **0.5**, **1.7**, 2.1 ..., so HP 10.7 at tier 2 and 12.38 at tier 3; the last row's tiers 11 and 12 are 9 and
10, so 22.6 and 24: exactly the SSBWiki Primid page's lowest-difficulty range (10.7 to 12.38) and its highest (22.6 to 24; secondary source, https://www.ssbwiki.com/Primid). The wiki's middle rows are
other entries of the three tables.

**A hit.** `m41:12100` (the enemy's damage update, after `soDamageModuleImpl::check` has stored the percent) takes the damage log's float at +4, the hit's damage before the 1.5 scale, and
`m41:11cbc` subtracts it from `LA-Float[1]` (unless that is -1); at or under 1e-5 the float is zeroed, `LA-Bit[0]` (hit points spent) and `LA-Bit[15]` set, and `stTriggerMng::enemyMessageCallback(1)`
tells the level. Then the reaction is chosen from the log's knockback value `k`: **a flinch** (`m41:118d0`: hitstop, the Damage status, no launch) when `k <= 13 + 0.9 * D` (header words 43 / 44, IC 43037,
via `m41:11b48`) and the hit points were not spent; **a launch** (`m41:108f8`) when `k` is above it; **the kill blow** (also `m41:108f8`, its `LA-Bit[0]` branch, for a player's hit on an
enemy: not one by another enemy) when they were spent: the knockback is `k * VAL[3000] (3.33) * VAL[3004] (1.3)` held to 100..200 (`VAL[3005]`, `[3006]`), the speed that times `VAL[3027] (0.03) * VAL[3007] (0.9)`
held to 2..5 (`VAL[3008]`, `[3009]`), the reaction time x `VAL[3002]` (0.4), and the enemy's team becomes the attacker's (`LA-Bit[1]`: it hurts other enemies as it flies). A spent enemy that is hit again is launched again
(the first branch of `m41:12100`).

**Defeat.** `statusAnimCmd_CommonDamageProcEnd` (EnmCommon) runs when the Damage status ends: if `LA-Bit[0]` is set it sets `RA-Bit[3]`, which `statusAnimCmd_CommonAICheckDeath` (`RA-Bit[3]` and `LA-Bit[0]`)
turns into the AI's death result, and the enemy enters its dying status (`statusAnimCmd_CommonDyingInit / DyingProc`: effects, then it is removed). So it is defeated when the kill blow's reaction ends, not at the hit.
The kill message `m41:6d04` sets the same two bits without hit points (see §3.4: it is the link system's, not the trigger manager's). There is no HP bar or number in the enemy code (no gauge or
HUD strings in `sora_enemy.rel`; the wiki mentions none), so none is drawn.

**Parameter block, named** (claims brawl.enemy.params, brawl.enemy.common): word 0 HP base, 1 HP per D, 2..9 the AI's action-choice weights (`m41:29008`: a slot is drawn with `randi` over the sum of
`IC[43032][slot]`; Primid 25 10 20 8 15 0 0 0), 43 / 44 the flinch limit. Words 10..11, 14..18, 19..41 are module setup tables (`m41:27780`, `m41:22ee8`), unnamed. `EnmCommon`'s value block (ids 3000..3072)
is imported too (`BrawlEnemyData.common`): the id to offset table is `m41:22480`'s, the values the launch uses are above. Ids 3047..3059 read a second block through header word 6, which the Primid's file
leaves empty, so the kill blow's hitstun and speed scale (`VAL[3050..3052]`) are unread (taken as 1).

**As built.** `BrawlEnemy` gains `hp`, `spent`, `difficulty`, `tier` (the debug spawn: Normal, tier 5, so a Primid has 10 + 1.4 x 3.3 = 14.62 HP); `brawl_enemy_take_hit` subtracts the hit's damage, flinches below the
limit, launches above it, and on the hit that spends the HP does the kill blow; the enemy is defeated when that reaction's frames end (then the debug rule respawns it after 180 frames); the blast
zone still defeats it. The percent now adds `IC[3066] = 1.5` per damage point (it was 1). Off by default (`--pve-enemy`). Tests: `brawl_enemy_test` (the HP values against the wiki's, the three reactions, the
kill blow's speed, defeat, `-1`, determinism and restore), `frontend_enemy` (a Primid with 8 HP left is defeated by jabs of a fighter of each game: each jab's damage comes off its HP, then it is removed).
Not built: the kill blow's team switch (the defeated enemy hurting others), the dying effects and drops (divergence brawl.enemy.defeat-presentation), the level's placement data choosing difficulty and tier, the
other Primid variants' own blocks (Metal, Big: larger word 0 / 1 in their archives).

## 10. The enemy run from its own scripts (PB-B-SSE4, 2026-11-28)

The hand-written state machine of §6 / §8 is gone: the Primid is its archive's scripts, run by `brawl_enemy_psa.c` on the core script VM the fighters and articles use
(`brawl_script_translate`, external calls resolved by name into EnmCommon; `brawl_art_script_flow` hands an enemy's ops over). Read with the lifter (§2.1), not traced
(claims brawl.enemy.machine, brawl.enemy.ai-records).

**What runs.**
- **Statuses**: data root word 21 (run at the change), 19 (the status's per-frame loop, with its 0D 00 concurrent loops) and 20 (run when it ends), one per subaction slot (93). The
  scripts pick the motion (`04 09 n`), enable AI records (`6A 00`; `6A 02` resets them to their defaults, `6A 03` drops the lock), add transition terms (`02 02 group, status, requirement`),
  set variables (the enemy's own LA / RA banks in `BrawlEnemy`), play sounds and effects.
- **The AI** (word 22, 92 records `{priority, slot mask, check, exec, status, enabled, lock}`; checks and execs are mostly EnmCommon's `statusAnimCmd_CommonAICheck*`): each update
  `emStatusModuleImpl` (m41:2b1b0) runs the arbitration (m41:29008) in the window [-100, -100], the terms, then [-50, 250] ([-250, -150] while in a reaction: RA-Bit 0 / LA-Bit 4). Slots
  0..3 are the fighters in play by port (the adventure's two players and partners), 4 the enemy itself; the parameter block's words 2..9 weigh them. The checks set RA-Bit 4 to fire;
  the lowest priority wins; its exec runs (the Primid's record 62: the target's distance zone 25 / 90 / 450 (words 14..16) and quadrant pick a weighted switch: at close range
  Punch 50 + 10 D, Rush 1 + D, HardPunch 15 + 5 D, ..., at mid range a run toward it, ...), its status is asked for or its exec's term takes it.
- **Motions**: subaction i plays Brres motion i (RunLoop is `EnmPrimRun`); the frame runs at the scripts' rate (IC 4006 = 1.1); the main (table 10 and 12), effect (13) and sound (16)
  threads step on it. The 06 19 blows go up and down by the script (their places: the importer's posed tracks); their hit sound is their arguments 24 / 25.
- **Requirements**: the base ones (motion end / loop, ground, compare, bits, facing) and the enemy's (emGeneralTermDisideModuleImpl m41:13878): 10008 / 10009 side, 10010 has a target,
  10012 / 10013 distance zone, 10014 / 10015 quadrant, 10016 the slots its blows hit, 10050 the slot is in play; isFoundTarget (0x12) by fitted ranges (claim brawl.enemy.search).
- **Kinetic**: two energies from the 54 records at IC 44000 (claim brawl.enemy.kinetic): the gravity's acceleration (energy 4) and a directed push (energy 5: the Sliding's 1.2 a frame).
- **A hit** sets RA-Bit 2 (1 in the air), LA-Bit 4 and LA-Basic 0 (its frames); the AI's damage records take it to Damage (2 / 3), CommonDamageProc counts down, then Wait / Fall, or
  the dying status (5) when the hit points were spent; the blast zone takes it to the area-out status (6). Its hits play the attacker's hit sound and spark.

**Sounds and effects now played** (the app's `SM_SFX_LOG=1` / `SM_FXLIFE_LOG=1`; WAVs and montages under the cache, PB-B-SSE4's report): the run's steps
(`snd_se_enemy_Prim_C_RUN_A/B`), brake, slide, punch, kick, push, hard punch, rush (`RUSH_A/B`), jump / landing / down, the waits' (`Prim_32`, `Prim_34`), the defeat
(`snd_se_ADVstage_common_39`, 0A 05) and the area-out (71); effects: ef_common 26 / 28 / 13 / 11 / 7 / 41 (dust, landing, the kick's 15), ef_prim 20 / 41..44 (the Rush's, the HardPunch's),
ef_advcommon 10 (the defeat's burst, at its root); the hit sounds and sparks both ways. The Metal Primid (`--pve-enemy brawl:metalprimid`, kind 28) runs the same scripts with its archive:
metal steps, 22 + 2.2 D hit points (claim brawl.enemy.metal). `--demo-pve` has P1 jab at them (sound / effect checks).

**Fitted constants gone**: the notice distance 60 (the zones and searches of the data), the hand-written walk / punch choice (the AI's records and switch weights), the blows' windows
(the script's 06 19 / 06 03 / 06 04), the walk speed (each motion's TransN), the "true branch" (8%) blows (the plain Primid's are 4% / 5%: claim brawl.enemy.hitbox-branch), the flat
gravity (the status's record, where one is set). **Still fitted**: weight 95, gravity 0.1 without a record, fall limit 1.8, the launch speed / reaction frames per knockback unit,
Damage1/2/3's cut points, the search areas, the hip and centre heights (claim brawl.enemy.primid-constants).

**Not run** (divergences brawl.enemy.kinetic, brawl.enemy.defeat-presentation, brawl.enemy.metal-look): the other kinetic energies, the area / search / territory shapes, the link and trigger
messages, the kill blow's team switch, effects on bones (they stand at the root), the Metal look, the Big Primid (its scale is not found), the other variants' weapons, drops (the level's:
claim brawl.enemy.drops). A Dolphin trace still needs §6's SSE start and the probe's enemy walk: not reached (§7 item 1).

**Tools**: `brawltool GAME enemyscripts [KIND [ai | @W | =OFF,.. | SECTION | SUBNAME]]` prints the archive's scripts (subactions' tables, status tables by data-root word, the AI records
with their external names, a script at an offset, an EnmCommon section); `brawlefls GAME effect/enemy/ef_prim.pac` an effect file's EFLS.

## 11. The levels' placement data (PB-B-SSELVL, 2026-11-29)

The level files' BLOC records are decoded from the module that reads them, `module/sora_adv_stage.rel` (module 40; lifted as §2.1 says, with
`sora_enemy.rel` laid in MEM2 first so module 40's calls into it resolve: `brawl_relimg.py DUMP enm sora_enemy.rel`, then `--at 0x8067406c enm adv
sora_adv_stage.rel`). Reader: `engine/games/brawl/brawl_adventure.[ch]` (GL-free, sim-free); tool: `brawltool GAME adventure [LEVEL [TAG|-a|--svg OUT]]`;
test: `brawl_adventure_test`. Claims brawl.adv.bloc, brawl.adv.gimmick-fields, brawl.adv.enemy-generator, brawl.adv.step-jump.

**Where** (read). A level file `<LLSSPP>[a-c].pac` has two children: 0 the level's enemies (Enm<Name> pairs, §3.1), 1 the level's ARC. In it, type-2 children are
the models by model data index (0 the terrain, 2 respawn points, 9 the step-jump points "stepjump", 100 on the gimmicks and motion paths), type-1 child 2 the
collision (brawl_stage.h's format), 5 / 7 / 8 the BLOCs, 10 ADPM (level parameters: not decoded), 9 STBG in three files. `stAdventure2` (m40:2b6c) reads
BLOC 5 (gimmicks: m40:38c0 calls one create per tag), BLOC 7 (GET1 area triggers, GET2 camera triggers, GEG1 enemy generators with their EPBM / EPSP
records, GFG1) and BLOC 8 (GSND, GASD sounds).

**BLOC** (traced): `"BLOC"`, u32 n, u32 0x80, u32 0, u32 offset[n] to blocks `{tag[4], u32 count, u32 offset[count]}`, each record of the tag's fixed size.
The module's tag table (copied to globals by m40:d724) has 75 tags; m40:38c0 dispatches 63 of them; every record on a US disc is of a known tag and of
its tag's size (270 files, 9465 records).

**Per tag** (`kBrawlAdvTypes` in brawl_adventure.c, each with its create function cited): the class the create makes, the record byte it passes as model data
index (traced for every class it creates: GDOR +0x36, GIB2 +0x2C, GMOV / GMV4 / GSHT / GMVA / GMCA / GFRK / GKNG +0x44, GMOT / GMOA / GMTA / GFPR +0x3C, GBC1/2
+0xCC, GMWA / GMWO +0x11, GBLK / GSBK +0x2C, GMIN +0x85, GENC +0x7C, GSTG +0x18, GSPR +0x48, ...), the collision index next to it where the class collides,
and the position where the class's startup calls setPos / setRot with record floats (traced for GDOR, GIB2, GBC1/2, GSPR, GSAV, GENC, GFPR, GSTG, GMOA, GELA,
GTIK, GMWA; the doors' kinds and GMWO by the shared layout, inferred). The other gimmicks (moving grounds, animated grounds, blocks, mines) are placed by their
model's own data and motion path model. A motion path header `{f32 rate, u8, u8, u8 path model, u8}` starts many records (GEG1 +6 and GCAM +6 traced;
the others inferred). Second models only the data shows (inferred): GBLK / GSBK +0x29 the block, GMIN +0x84 the mine, GELE +0x32 the stops, GLAD +0x30,
GCAT +0x50, GMPS +0x0E the rail.

**Enemy generators** (GEG1, traced: m40:2b6c, m40:12278, m40:126f4, m40:12850, m40:12f14): enemy kind +0x1C, spawn position +0x28 (x, y, z), how many
+0x66, from which difficulty tier +0x65, chance +0x48, delay +0x4C / +0x50 / +0x54, respawn +0x58 / +0x5C, the trigger that starts it +0x7C and the one it
sets when all are defeated +0x80, a motion path +0x06, EPBM / EPSP indices +0x08 / +0x0A (per-spawn enemy data: not decoded). 2392 generators on the disc.
Kinds missing from a level's own file are adventure_common.arc's (the Primid family).

**Doors and step jumps** (GDOR / GDBF / GDTP / GDBS +0x30, traced; ADSJ, layout traced, meaning inferred): the door's word is a step-jump id; adventure_common.arc's
"jump" archive has one ADSJ per level number mapping it to the destination id (whose bytes name the next file: 06000200 -> 060002.pac) and the destination's
step-jump point name (`sj_02_start`, a node of its model data 9). 390 doors.

**Catalogue**: research/assets.md "Brawl": the Subspace levels' meshes not understood went from 1088 to 17, each level object named by the record that
places it. **Picture**: `brawltool GAME adventure 060001 --svg out.svg` draws the collision lines and every placed record (gimmicks green, enemy generators red,
doors blue); the Jungle's 060001 and the Factory's 360001 show the pieces standing on the floors (the decode's check; render it with any SVG viewer).

### 11.1 What playing a level needs next

The data to place a level is read; running one needs, in order:
1. **The level as a stage**: the terrain (model data 0) and its collision (type-1 child 2, the same format brawl_stage.c loads) as a `Stage`, the start points
   (model data 9's `sj_*` nodes, the ADSJ name of the entry) and respawn points (model data 2). The stage loader takes `stage/melee` files today; a level path
   and its far-wider bounds (a level is 3000+ units across) are the first change.
2. **Cameras and scrolling**: GET2 camera areas (stTrigger::setCameraTrigger) bound the camera per region, GCMP camera paths and GCAM demo paths drive it,
   ADPM holds the level's parameters (not decoded). The match camera (brawl_cam.c) frames fighters inside a stage box; a level needs the area-bounded
   follow camera (cmAdventureController in the module).
3. **Triggers**: stTriggerMng's ids (the 4-byte trigger data in each record) join GET1 areas, switches, generators and doors: a small trigger table in the
   World with set / test, and the edge vs level callbacks (+0x75 on GEG1). Without it every generator would fire at once.
4. **Enemy spawns**: GEG1 drives emCreate with a kind, position, count and tier: the PvE runner's spawn (brawl_art_enemy.c) takes these instead of the debug
   spawn, one enemy kind at a time as each is ported (§4). Generators riding motion paths need the path model's animation.
5. **Doors and sub-level jumps**: a door's step jump loads the destination file and places the fighters at its `sj_*` node; that is a scene change in the
   session (a new stage, keeping the fighters), not a sim feature yet.
6. **Gimmicks**: each class's behaviour (moving grounds on motion paths, barrel cannons, item boxes, blocks, springs) is module code to port class by class;
   drawing them at rest needs only what the catalogue already has.

## 12. Variants, the launch, effects on bones (PB-B-SSE5, 2026-11-29)

Read with the lifter (§2.1) and the files; nothing here is traced.

**Several kinds per match.** `BRAWL_WORD_ENEMY` now names a `BrawlEnemySet` (up to four kinds, each its own `BrawlEnemyData`); `MatchKey.enemies` and the debug spawn pack the kinds a
byte each (`BEN_UNPACK`; since §20 a byte list of up to 32 kinds). `--pve-enemy brawl:NAME[,NAME..]` takes up to four (`brawl:list` names them: `kBrawlEnemyNames`); the spawn takes the kinds in turn, so `--demo-pve`
mixes them. The frontend loads one model per kind.

**The variants** (claim brawl.enemy.variants). Metal 28, Big 31, Boom 32, Fire 33, Scope 34, Sword 35 are archives at adventure_common 2k with the Primid's Brres; their scripts are
the Primid's and branch on the kind (IC-Basic 21007), so the runner of §10 plays them unchanged: the Sword Primid draws its sword (Wait1_Sword, its glow ef_prim 32 on bone 19, the
swing 9569) and swings SwordAttackN / F / Dash / Hi, the Big Primid walks, runs and punches with its *_Big motions and BigFlameBreath, each with its own hit points (words 0 / 1:
Sword 12 + 1.4 D, Big 28 + 3.6 D, Metal 22 + 2.2 D) and value block. Offered: `primid`, `metalprimid`, `swordprimid`, `bigprimid`. Not offered: Boom, Fire and Scope, whose
boomerang, flames and shots are weapons (wnemSimple, 65 0E from a descriptor IC 44028..44033, scripts in `s_wpnAnmCmdDataSet`, models in the Brres's groups 11..13): not run
(divergence brawl.enemy.weapons). The Sword's and Big's blows fall short of where their AI swings (divergence brawl.enemy.variant-reach: the Big Primid's size is not in its
archive or the module's code, claim brawl.enemy.big-scale; the Sword's 06 19 carries arguments the importer doesn't read).

**The launch** (claim brawl.enemy.launch, m41:108f8): a floor of VAL[3067] x the enemy's own VAL[3050] knockback units, reaction frames x 0.143, speed x 0.015; the kill blow's 120
frames (VAL[3051]) and speed x 0.7 (VAL[3052]); the damage motion from m41:fd44 (10 / 21 / 32 reaction frames). The enemy's own value block (ids 3047..3059, 3070: header word 6,
the data's first 0xB0 bytes; claim brawl.enemy.own-values) was read as empty before: it holds them.

**The statuses' situations** (claim brawl.enemy.status-situation): data root word 9's descriptors; a ground status is refused in the air, LA-Basic 4 holds the status's situation,
CheckToFall fires on a ground status left in the air. Before, a Primid in the air re-entered its Fall status every frame. Enemy's init values of the work variables (m41:3e50).

**Presentation.** Effects on bones: the frontend poses the enemy's model for its effects (`brawl_enemy_set_pose_fn`, registered when the models are made, so a headless run that steps
effects without drawing gets them too); the defeat's burst rides bone 6, the Sword's glow its hand. The Metal and Fire Primids import their CLR0 looks (MetalAnime / FireAnime:
colour animations, not motions; claim brawl.enemy.variant-look). The Sword Primid's beam sword (group 10) is drawn at rest on bone 19 (claim brawl.enemy.held-model).

**Fitted constants.** Gone: the launch's 0.03 speed and 0.4 frames per knockback unit, the Damage1/2/3 cut points (40 / 80), the kill blow's unread scales (3050..3052 taken as 1).
Still fitted: weight 95 (the log's knockback is the fighters' formula), gravity 0.1 without a record, fall limit 1.8, the launch's air decay 0.98 and floor brake 0.08, the flinch's
frames, the search areas, the hip and centre heights (claim brawl.enemy.primid-constants).

**Tests.** `brawl_enemy_test`: the launch floor and frames, the kill blow's 120 frames and speed, the value block (Primid, Big), the statuses' situations, the damage levels.
`frontend_enemy`: the Primid rows of §8..10 (the defeat case walks back to a launched Primid and retries once from the other side when its own slide carries it off), plus a
`variants` row per fighter of each game: the Sword, Big and Metal Primids in one match, their own motions, hit points, sounds and effects (the Sword's glow and swing), the
fighter's jabs reaching each, the Metal's blows hurting it (the Sword's and Big's are reported), and a byte-identical restore-and-resim with all three.
`SM_ENEMY_LOG=1` prints each enemy's status changes and how it ended (stderr).

**Not done** (next): the weapon runner (Boom, Fire, Scope: then Spaak, Roturret, Glunder...), the Big Primid's size and the Sword's blade reach, the other kinetic energies
(the Sliding's push runs 80 units), new enemy kinds from the level `.pac`s (each class has its own ParamAccesser offsets for IC 44000 + k: `kSwOff` is the Primid's).

## 13. The enemy weapon runner (PB-B-SSE6, 2026-11-29)

Read with the lifter (§2.1) and the files; nothing here is traced. Claims brawl.enemy.weapon-descriptor / -spawn / -flight / -hit / -messages / -model; divergence brawl.enemy.weapons-partial.

**What a weapon is.** `wnemSimple` (utStageObjectPool, 39 of them) generated by the 65 0E event (`Enemy::notifyEventAnimCmd` m41:70b8 case 14) from a descriptor, IC-Basic
44028 + k: a 31-word block at data root word 8 + 0x13b0 + 0x7c k (`emPrimParamAccesser` m41:4175c). The words (life 4, scale 5, activation script 6, bone 7 and its offset 24 / 25,
flag bytes 9, speed ranges 14..17, angle ranges 18..21, acceleration 22, the anim-cmd pack 28) are in the claim; `brawltool GAME enemy 32` prints them and each subaction's weapon
places. The activation (m41:3091c) copies the launch (m41:47a2c: `cos, sin` of the angle times a speed drawn between the two ends of the range by the level D, m41:6ad8; the
facing's sign on x; the acceleration along the same direction), runs the activation script at once (it calls a subroutine that holds the 06 19 hitbox), puts the model of group 10 +
word 1 at the bone with its offset (m41:47470) and the scale of word 5, and starts the frame counter that ends it at the life (m41:322f0). The Primid's own throw statuses
carry the sounds and the events (65 0E at the frames 49 / 29 for the boomerang, 40 for the flames, 18 / 26 / 34 for the Scope's three shots).

**As built.** `brawl_ewpn_make` (brawl_art_enemy.c) makes an enemy-coded article (`BrawlEnemy.wp` set: the sim core is the enemy's, in the snapshot, every hook the enemies have
-- hitting fighters of every game, the sounds, the effects -- applies) at the place the importer posed (`BrawlEnemySub.wpos`: the descriptor's bone at the event's frame of the
subaction's clip, in the model's space); `brawl_ewpn_act` flies it (`pos += v; v += a`), runs its scripts (the activation script on the main thread, the pack's entry 0 -- its
effects -- on the effect thread; `brawl_enemy_wpn_*` in psa.c), puts the hitbox at its centre, and ends it at its life, on the floor (the shots: flag byte 1), in the blast zone,
on a hit unless the descriptor's flag byte 2 is set (the boomerang), and by the 6E 5101 catch. Offered: `boomprimid`, `fireprimid`, `scopeprimid` (`--pve-enemy brawl:NAME`,
`brawl:list`, `--demo-pve` mixes them). The frontend draws the weapon models (`brawl_enemy_wpn_pose`, groups 11 / 13 / 14: the boomerang with the model file's own motion, the
shots at rest; the flames have no model, they are the effects).

**What it plays.** Boom Primid: the throw's sound 9554 (its sound thread), the boomerang's two effect scripts (11 01 ef_prim 3 and 4 at the activation), the weapon's hit sound
(cut, level 1: its hitbox flags) and spark; Fire Primid: the breath's sound 9552, ef_common 25 (PtcCommonFlame) on the flame, its hit as a fire hit (type 8); Scope Primid: its
rapid-fire sounds and the muzzle effects (ef_prim 7 / 11 / 12 from the enemy's own effect thread) and the shot's hit sound. `SM_SFX_LOG=1` / `SM_FXLIFE_LOG=1` list them.

**Hit points / damage.** A weapon has none (it cannot be hit: divergence). Its damage: boomerang 8% (angle 60, kbg 35, radius 2.2), flame 4% (45, 14, 1.4), Scope shot 3% (45, 50
+ bkb 10, 0.2), charge shot 14% (60, 40, 3); the enemy's own hit points are the rule of §9.

**Messages.** 6E 00 02 / 00 03 are messages to the weapons: 5101 (the Catch statuses and AI record 78's exec) ends the owner's weapons; 5102 / 5103 (a throw's value 1 / 49) are not
run. The Catch (status 64 / 65) is taken by AI record 77's exec after record 78's check (IC-Basic 20000 against LA-Float 7 = 300 with LA-Bit 12): IC 20000 is not implemented, so
the boomerang ends at its life behind the thrower (divergence).

**Tests.** `brawl_enemy_test`: the descriptors of kinds 32 / 33 / 34 (life, scale, bone, speed and angle ranges, acceleration, flags, the hitboxes, each throw's frame and place).
`frontend_enemy` `weapons`: per fighter of each game, beside each of the three Primids: it throws, the weapon flies (the boomerang out and back over its 110 frames, the others
straight), hurts the fighter, ends, its sounds and effects (the throw's sound, the weapon's effect id) come, and a restore-and-resim from the weapon's first tick is byte-identical
at every tick.

**SSE5's reach rows.** The Big Primid's size is still not found (claim brawl.enemy.big-scale-search: the archives, the shared Brres and the module's code hold none; the level's
generator records name the kind and an EPBM / EPSP record that was not decoded: the next place to look). The Sword's 06 19 arguments (10 = 70, 11 = -1.5, 15 = 5) were not read:
the weapons' hitbox, which shares the event, uses the importer's reading only (divergence brawl.enemy.variant-reach stays open).

**New kinds (not done).** The level files hold their own enemy archives (kind k at the first ARC's children 2k / 2k + 1: Pacci 4 / 5, Roada 28 / 29, Bitan 40 / 41, Mite 32 / 33 in
level 400004) with their own accessor offsets; counted over the 270 level files' generators: Mite 135, Jyakeel 102, Patapata 97, Kuribo 93, Pacci 91, Killer 84, Bitan 73,
Aroaros 71, Flows 68, Robopunch 65, Spar 60, Kokkon 56, Botron 53, Boobas 48, Hammerbros 44, Bombhead 43, Teckin 40, Galice 38 (divergence brawl.enemy.new-kinds). The loader
(`brawl_enemy_load`) reads adventure_common.arc only; a second source (the level file's first ARC) and one accessor's offsets are the first change for the next kind.

**Not done** (next): the weapon's status machine (the proc functions: the catch, the second hitbox, the effects on hit), the receivers of 5102 / 5103, the hurt part, the Big
Primid's size, the new kinds.

## 14. Enemy kinds from the level files: the Goomba and the Mite (PB-B-SSE7, 2026-11-29)

Read with the lifter (§2.1) and the files; nothing here is traced. Claims brawl.enemy.level-archives / accessors / counters / energies / statuses-by-record / stride-axis / epbm /
ef-prim-flames; divergences brawl.enemy.new-kinds-run, counters-catch, big-scale-epbm, boomerang-spin.

**The loader.** `brawl_enemy_home_open` (brawl_enemy.c) finds where a kind's archives are: adventure_common.arc when its child 2k is an `Enm*` ARC (the Primid family; kind 0's index is
another child there), else the child 1.0 of the smallest level file that holds the kind (a hint table of the 270 files, then a smallest-first search). The data loader, the script
loader (`brawl_enemy_psa.c`), the model loader (`brawl_model.c`) and `brawltool enemy / enemyscripts` all take the archive from it. Every level holds its own copy of its enemies: the Goomba
is in 060002a, the Mite in 400008. A kind is stored in `MatchKey.enemies` as kind + 1 a byte (`BEN_K`; kind 0 would read as the end of the list).

**Per-class accessors.** Each class has its own `ParamAccesser` offsets (IC 4000 / 24000 / 44000 + k). `tools/brawl_enemy_acc.py` runs the three virtuals of all 52 classes from
the lifted image (a small PowerPC interpreter over the lifter's decoder) and writes `brawl_enemy_acc.c` (`brawl_enemy_acc(kind)`; the Primid's variants share the Primid's). The loader
reads the floats (`icf`, now 16), ints (`ici`), the kinetic records (up to the next table) and the switch tables from it; the Primid's constants it used to hard-code are in the table.

**What the engine learned to run for them** (claims above): the four frame counters (`65 04 n`, IC 21000..2 / 21008: the AI's timers; SSE6 read the boomerang record 78's check as IC 20000,
it is counter 0, so that check now works); kinetic energies 3..7 as directed speeds (a third argument is the direction, 35789 a gravity-like acceleration, 35790 a brake on energy 3), the
energy requirements 10000 / 10002 / 10003 and the ground-touch ones, `69 01 / 02` (the angle to a slot) and `69 07..0A`; each kind's statuses for damage, death and area-out from its AI
records (the Goomba's are 0 / 1 / 3 / 4); a stride along x for side-on models; no inferred gravity for kinds but the Primids (a flier has none).

**Enemies.**
- *Goomba* (Kuribo, kind 0, 16 subactions, 4 floats' worth of constants: IC 4000 = 0.6, int 210): notices, walks and runs (WalkL / RunL by TransN along x), runs into the fighter (its
  RunL has one 06 19 hitbox), brakes; hit points 4 + 0.8 D; the defeat's sound (8830) and burst (ef_advcommon 10) from the dying status. Sounds 9265..9269 (its steps: RunHold / Run / RunBrake) and
  effects ef_common 26 / 28 (dust) from its own scripts. Read from the files, untraced.
- *Mite* (kind 16, 20 subactions; IC 4000..4002 = 76 / 21 / 20, int 2): waits, runs and turns, and jumps at the fighter: JumpKickHold takes `69 01`'s angle, JumpKick sets energy 3 (record 37,
  speed 2.2 at that angle), 4 (gravity -0.16) and 5 (brake); the JumpKick's three 06 19 hitboxes (2% each) hurt the fighter; hit points 4 + 0.6 D. Sounds 9412..9416 and the
  Landing's effect from its scripts. Untraced.

Both: the fighters of every game hit them and are hit (`frontend_enemy kinds`), a restore-and-resim of 300 ticks is byte-identical, `audio_brawl_enemy_render` renders each enemy's sounds
(WAVs under /tmp/smashengine/sse7/wav, copied to the cache), `--pve-enemy brawl:goomba,mite` / `--demo-pve` mix them with the Primids; `brawl:kN` loads any kind by number.

**Not done.** The fliers (Paratroopa 25, Pacci 2, Jyakeel 3, Killer 13, Bitan 20 ...): they load and their scripts run, but they hover or leave, as the energy the AI aims with
(`66 02` with a target, IC-Basic 41000 as its direction) and the territory / contact-area requirements (0x10, 0x11, 0x2747) are not run (divergence brawl.enemy.new-kinds-run): one
fresh agent per class. The Catch (record 77 is enabled by the 5102 / 5103 messages), the boomerang's real spin (a proc function) and the Big Primid's size (not in EPBM / EPSP: those are
per-placement copies of the parameter block and the kinetic records, claim brawl.enemy.epbm) stay open. ef_prim 8 / 9 are the Big Primid's BigFlameBreath's (claim brawl.enemy.ef-prim-flames),
not the Fire Primid's.

## 15. The fliers: the Paratroopa and the Pacci (PB-B-SSE8, 2026-11-29)

Read with the lifter (§2.1) and the files; nothing here is traced. Claims brawl.enemy.status-count / path-energy / kinetic-ops / search-units / start-status / contact-area /
boomerang-catch / mite-size; divergences brawl.enemy.path-flight, search-shapes, contact-area-run (new), new-kinds-run (updated), counters-catch (now accepted).

**What `66 02` is.** `66 02 / 03 (energy, record, IC-Basic 41000, flag)` (m41:18414 cases 2 / 3 -> m41:1627c -> m41:1b0c0) sets an energy of type 21 / 22: it rides a gimmick
motion path (`grGimmickMotionPath::setFrame / getTRS`, the energy's frame in [+0x78]), and IC-Basic 41000 is that path: emValueAccesser m41:2240c answers 41000 with [Enemy + 0xc8],
which is [creation parameter + 0x44], the generator's own motion path (GEG1 +0x06). So the Paratroopa's status 5 (and the Killer's and the Jyakeel's flights) follow a path the level
places; a spawn without one (the debug spawn) never runs them. The requirements 0x10 / 0x11 (Territory) and 0x2747 stay false: 0x2747 is m41:27688, a contact-log entry of a group-13
area of the enemy's area module (the stomp areas), and the territory is the placement's. The Paratroopa and the Pacci therefore run their free statuses.

**What was wrong before.** (1) The loader took one status a subaction (the Primid's 93); the other kinds number more (the Paratroopa 29 on 18 subactions, the descriptor table ends with a
0x70001000 entry): its Fall 24 / Landing 25 / stomp 26 were refused, so a Paratroopa in the air stayed in a Nokonoko status, hovering or "leaving". (2) A status descriptor's word 3
top nibble is 0 for the ground statuses (0x02.., 0x01..: the Paratroopa's 7 is the take-off from the floor) and 2 for the air ones (0x25..); its AI starts in 6 (the swoop and bite records
on). (3) `66 0B` only exchanges the record of an energy that is on (m41:17614): a flier that starts without a gravity energy holds its height; the walkers keep taking 66 0B on their gravity energy (their damage statuses stop it with 66 07 -1 and their Fall statuses begin with 66 0B 4, inferred).
(4) `66 04 / 05` hold and release energies (the Bite stands still), `66 0C` sets the direction, requirement 0x2725 / 0x2726 compares the record in force.

**The units.** `TargetSearch.isFoundTarget(unit, slot)` is a collision area of the enemy in contact with the fighter (m41:28a8c -> m41:23550). A kind has a fixed number of units
(m41:f5a8's table: Goomba 2, Pacci 3, Paratroopa 3, Mite 7, Primid 12 ...); their 44002 records hold the id and a search interval, not the shape (claim brawl.enemy.search-units).
The shapes are the next thing every new kind needs: until then the Paratroopa's units are circles of 12.5 (bite) / 40 (swoop) / 80 (jump) and the Pacci's 45 / 70 / 24 around the enemy.

**Enemies.**
- *Paratroopa* (Patapata, kind 25, 18 subactions; started in status 6 in the air, 7 on the floor): hovers on its bob (energy 5's records 23 / 24, a vertical swing of +-1 that ends at its
  limit), drifts forward (energy 3 record 26), swoops at a fighter within its unit 1 (status 12: `69 01`'s angle into energy 3, record 27, up to 0.7 a frame), bites within unit 0 (status 13: the
  two 4% hitboxes; `66 04 -1` holds it), jumps within unit 2; a hit takes it to the damage statuses (the Nokonoko mode, Fall, Landing, Walk, the jump: it is a Koopa on foot afterwards); hit
  points 6 + 1 D (param word 0); sounds 9270..9274, 8832, 8830 (defeat), 71 (area-out); WAV `$SM_CACHE_DIR/pb_b_sse8/wav/paratroopa.wav`, montage `shots/montage_paratroopa.png`.
  Not run: the path flight (status 5), the stomp (area 9, status 26), the territory.
- *Pacci* (kind 2, 14 subactions; floats in status 4): notices within unit 0 (status 7, FlyChase: `69 01`'s angle into energy 3 record 17, the chase motions FlyChaseUp / Down / Turn by the
  angle), attacks within unit 2 (status 9, Attack: six 1% hitboxes from frame 29, reach 22 forward), gives the chase up when the target leaves unit 1; hit points 6 + 1.2 D; sounds
  9378 / 9379, 8832, 8830, 71 and the attack's trail effects; WAV `.../wav/pacci.wav`, montage `shots/montage_pacci.png`.
Both: the fighters of every game hit them and are hit (`frontend_enemy kinds`), a restore-and-resim of 300 ticks is byte-identical, `--pve-enemy brawl:paratroopa,pacci` / `--demo-pve` mix
them with the others (the Paratroopa is made 22 units over the floor: `brawl_enemy_air_height`).

**Leftovers of §14.** The Mite's "tiny" look is the game's size (claim brawl.enemy.mite-size: its blows sit at y 4, reach 5.7). The boomerang's Catch runs: the Boom Primid's record 77 is
switched on when the boomerang is back within 12 units of its thrower after half its life, the Catch status 64 / 65 plays and its 5101 ends the weapon (claim brawl.enemy.boomerang-catch;
`frontend_enemy weapons` checks it). The Big Primid's BigFlameBreath plays ef_prim 8 / 9 (status 71 of the Primid; `frontend_enemy`'s `bigflame` row).

**Not done** (what each needs, from `SM_ENEMY_LOG=1 SM_ENEMY_KINDS=K frontend_enemy`): Jyakeel 3 (a path creature: `66 02` with the path), Killer 13 (a heading energy: record types 2 with the direction words
35785 / 35788 turn it toward the fighter 1.2 degrees a frame and the move follows the heading; the model would have to turn with it, and the flight before it is the path's),
Bitan 20 (CopyBirth makes other enemies; its units), Aroaros 4 and Spar 15 (units, the contact areas 8 / 9), Flows 21, Robopunch 40 (units). Each needs its units' shapes first (the area
data in the archive's data root word 3 block is the place to read: floats that look like radii and offsets follow its first five words).


## 16. Sounds and effects of every enemy and weapon: the audit (PB-B-SSEFX, 2026-11-29)

Read with the lifter (§2.1) and the files; the game was not recorded (below). Claims brawl.enemy.weapon-procs / bound / sound-stops / weapon-model (updated); divergences
brawl.enemy.weapons-partial / boomerang-spin (accepted) / defeat-presentation (updated).

**Method.** The game's side: every sound (0A xx) and graphic (11 xx) event an enemy's archive can play, from `brawltool GAME enemyscripts KIND` (the subactions' tables
10..18), `KIND @19 / @20 / @21` (each status's loop, exit and init, EnmCommon's sections inlined), `KIND aiscripts` (new: every AI record's check and exec script --
the Primids' landing effect ef_common 7 and sound are an AI exec's, record 12) and `KIND wpn` (new: each weapon descriptor's activation script and anim-cmd pack). Each
script is walked from its start with the Primid family's kind branch (If IC-Basic 21007 == N) decided and every other If taken both ways; a subaction's own threads count
only where the kind plays that subaction (the variants' Wait1_* subactions are each one variant's). Ours: `SM_ENEMY_AUDIT=FILE frontend_enemy` writes every event each
enemy and its weapons emit -- a natural run beside the idle fighter (900 ticks), the fighter's jabs, a launch into the floor in the air reaction, a kill blow, and
every status forced at the start, facing away so its weapons reach their ends (120 ticks each). `tools/enemy_fx_audit.py DUMPDIR AUDIT [--rows] [--timing]` compares
them; `--timing` checks each subaction-thread event against the frame its script's waits put it at. The module's own calls besides the scripts: the hit's sound and spark
both ways (`brawl_sound_hit` / `BRAWL_EV_HIT_FX` on a fighter's hit of an enemy, the enemy's hitbox flags on its hit of a fighter: unchanged since §10, present in every
kind's jabs run), the weapons' procs (below); the defeat and area-out are the dying / area-out statuses' scripts.

**Totals** (events the game has / ours before this pass / ours now; "before" is the same audit run with the engine as on release, so an event emitted at the wrong
moment counts as present there -- the Fire Primid's ef_common 25 came at the flame's start):

| Kind | game | ours before | ours now |
|---|---|---|---|
| Primid (23) | 75 | 73 | 74 |
| Metal Primid (28) | 74 | 70 | 71 |
| Big Primid (31) | 75 | 72 | 73 |
| Boom Primid (32) | 78 | 75 | 77 |
| Fire Primid (33) | 77 | 75 | 76 |
| Scope Primid (34) | 76 | 73 | 74 |
| Sword Primid (35) | 77 | 75 | 76 |
| Goomba (0) | 19 | 16 | 17 |
| Mite (16) | 14 | 12 | 13 |
| Paratroopa (25) | 18 | 11 | 11 |
| Pacci (2) | 20 | 18 | 19 |

**Primid (kind 23)**

| event | game (where) | ours | status |
|---|---|---|---|
| sound 0A05 8832 | status loop 2; status loop 3 | yes | FIXED |
| sound 0A05 8829 | status loop 4 | no | game only |
| 110B: 110B ef_common 0@16973828 | 1 (sub 1) | 1 | ok |
| effect: 1100 ef_advcommon 10@6, 1100 ef_advcommon 13@6, 1100 ef_common 13@0, 1100 ef_common 30@0, 1100 ef_common 7@0, 1100 ef_common 9@0 | 6 (ai 1, exit 1, init 1, loop 1, sub 5) | 6 | ok |
| effect (follow): 1101 ef_common 11@0, 1101 ef_common 13@0, 1101 ef_common 15@0, 1101 ef_common 26@0, 1101 ef_common 27@0, 1101 ef_common 28@0, 1101 ef_common 41@0, 1101 ef_common 7@0, 1101 ef_prim 12@19, 1101 ef_prim 13@19, 1101 ef_prim 15@19, 1101 ef_prim 16@19, 1101 ef_prim 17@19, 1101 ef_prim 18@19, 1101 ef_prim 20@0, 1101 ef_prim 31@19, 1101 ef_prim 41@19, 1101 ef_prim 42@19, 1101 ef_prim 43@0, 1101 ef_prim 44@0, 1101 ef_prim 61@0, 1101 ef_prim 63@0, 1101 ef_prim 7@19, 1101 ef_prim 8@0, 1101 ef_prim 9@0 | 25 (sub 25) | 25 | ok |
| effect (ground): 111A ef_common 26@0, 111A ef_common 28@0, 111B ef_common 11@0, 111B ef_common 14@0, 111B ef_common 7@0 | 5 (sub 10) | 5 | ok |
| sound: 0A00 9534, 0A00 9535, 0A00 9536, 0A00 9538, 0A00 9543, 0A00 9547, 0A00 9548, 0A00 9549, 0A00 9550, 0A00 9551, 0A00 9552, 0A00 9553, 0A00 9555, 0A00 9556, 0A00 9557, 0A00 9558, 0A00 9559, 0A00 9561, 0A00 9563, 0A00 9564, 0A00 9565, 0A00 9566, 0A01 9532, 0A01 9533, 0A05 71, 0A05 8830, 0A05 8836, 0A09 9536, 0A0A 9537 | 29 (ai 1, exit 2, init 2, loop 1, sub 34) | 29 | ok |
| sound (transient): 0A02 9554, 0A02 9560 | 2 (sub 3) | 2 | ok |
| trail: 1103 24@19 | 1 (sub 3) | 1 | ok |
| trail end: 1105 1, 1105 10, 1105 18, 1105 7 | 4 (sub 3) | 4 | ok |

**Metal Primid (kind 28)**

| event | game (where) | ours | status |
|---|---|---|---|
| sound 0A05 8832 | status loop 2; status loop 3 | yes | FIXED |
| effect (follow) 1101 ef_prim 41 bone 19 | sub 19 HardPunchHold table 13 | no | game only |
| sound 0A00 9562 | sub 47 Wait1_Metal table 16 | no | game only |
| sound 0A05 8829 | status loop 4 | no | game only |
| 110B: 110B ef_common 0@16973828 | 1 (sub 1) | 1 | ok |
| effect: 1100 ef_advcommon 10@6, 1100 ef_advcommon 13@6, 1100 ef_common 13@0, 1100 ef_common 30@0, 1100 ef_common 7@0, 1100 ef_common 9@0 | 6 (ai 1, exit 1, init 1, loop 1, sub 5) | 6 | ok |
| effect (follow): 1101 ef_common 11@0, 1101 ef_common 13@0, 1101 ef_common 15@0, 1101 ef_common 26@0, 1101 ef_common 27@0, 1101 ef_common 28@0, 1101 ef_common 41@0, 1101 ef_common 7@0, 1101 ef_prim 12@19, 1101 ef_prim 13@19, 1101 ef_prim 15@19, 1101 ef_prim 16@19, 1101 ef_prim 17@19, 1101 ef_prim 18@19, 1101 ef_prim 20@0, 1101 ef_prim 31@19, 1101 ef_prim 42@19, 1101 ef_prim 43@0, 1101 ef_prim 44@0, 1101 ef_prim 61@0, 1101 ef_prim 63@0, 1101 ef_prim 7@19, 1101 ef_prim 8@0, 1101 ef_prim 9@0 | 24 (sub 23) | 24 | ok |
| effect (ground): 111A ef_common 26@0, 111A ef_common 28@0, 111B ef_common 11@0, 111B ef_common 14@0, 111B ef_common 7@0 | 5 (sub 10) | 5 | ok |
| sound: 0A00 9534, 0A00 9535, 0A00 9536, 0A00 9543, 0A00 9546, 0A00 9547, 0A00 9548, 0A00 9549, 0A00 9550, 0A00 9551, 0A00 9552, 0A00 9553, 0A00 9555, 0A00 9556, 0A00 9557, 0A00 9558, 0A00 9559, 0A00 9561, 0A00 9563, 0A00 9565, 0A00 9566, 0A01 9545, 0A05 71, 0A05 8830, 0A05 8836, 0A09 9546, 0A0A 9546 | 27 (ai 1, exit 2, init 2, loop 1, sub 32) | 27 | ok |
| sound (transient): 0A02 9554, 0A02 9560 | 2 (sub 3) | 2 | ok |
| trail: 1103 24@19 | 1 (sub 3) | 1 | ok |
| trail end: 1105 1, 1105 10, 1105 18, 1105 7 | 4 (sub 3) | 4 | ok |

**Big Primid (kind 31)**

| event | game (where) | ours | status |
|---|---|---|---|
| sound 0A05 8832 | status loop 2; status loop 3 | yes | FIXED |
| effect (follow) 1101 ef_prim 41 bone 19 | sub 19 HardPunchHold table 13 | no | game only |
| sound 0A05 8829 | status loop 4 | no | game only |
| 110B: 110B ef_common 0@16973878 | 1 (sub 1) | 1 | ok |
| effect: 1100 ef_advcommon 10@6, 1100 ef_advcommon 13@6, 1100 ef_common 13@0, 1100 ef_common 30@0, 1100 ef_common 7@0, 1100 ef_common 9@0 | 6 (ai 1, exit 1, init 1, loop 1, sub 5) | 6 | ok |
| effect (follow): 1101 ef_common 11@0, 1101 ef_common 13@0, 1101 ef_common 15@0, 1101 ef_common 26@0, 1101 ef_common 27@0, 1101 ef_common 28@0, 1101 ef_common 41@0, 1101 ef_common 7@0, 1101 ef_prim 12@19, 1101 ef_prim 13@19, 1101 ef_prim 15@19, 1101 ef_prim 16@19, 1101 ef_prim 17@19, 1101 ef_prim 18@19, 1101 ef_prim 20@0, 1101 ef_prim 31@19, 1101 ef_prim 42@19, 1101 ef_prim 43@0, 1101 ef_prim 44@0, 1101 ef_prim 61@0, 1101 ef_prim 63@0, 1101 ef_prim 7@19, 1101 ef_prim 8@0, 1101 ef_prim 9@0 | 24 (sub 23) | 24 | ok |
| effect (ground): 111A ef_common 26@0, 111A ef_common 28@0, 111B ef_common 11@0, 111B ef_common 14@0, 111B ef_common 7@0 | 5 (sub 13) | 5 | ok |
| sound: 0A00 9535, 0A00 9536, 0A00 9541, 0A00 9543, 0A00 9544, 0A00 9547, 0A00 9548, 0A00 9549, 0A00 9550, 0A00 9551, 0A00 9552, 0A00 9553, 0A00 9555, 0A00 9556, 0A00 9557, 0A00 9558, 0A00 9559, 0A00 9561, 0A00 9563, 0A00 9565, 0A00 9566, 0A00 9567, 0A01 9539, 0A01 9540, 0A05 71, 0A05 8830, 0A05 8836, 0A09 9543, 0A0A 9544 | 29 (ai 1, exit 2, init 2, loop 1, sub 32) | 29 | ok |
| sound (transient): 0A02 9554, 0A02 9560 | 2 (sub 3) | 2 | ok |
| trail: 1103 24@19 | 1 (sub 3) | 1 | ok |
| trail end: 1105 1, 1105 10, 1105 18, 1105 7 | 4 (sub 3) | 4 | ok |

**Boom Primid (kind 32)**

| event | game (where) | ours | status |
|---|---|---|---|
| effect 1100 ef_common 34 bone 0 | weapon 1 (IC 44029) pack entry 2; weapon 2 (IC 44030) pack entry 2 | yes | FIXED |
| sound 0A05 8832 | status loop 2; status loop 3 | yes | FIXED |
| sound 0A05 8829 | status loop 4 | no | game only |
| 110B: 110B ef_common 0@16973828 | 1 (sub 1) | 1 | ok |
| effect: 1100 ef_advcommon 10@6, 1100 ef_advcommon 13@6, 1100 ef_common 13@0, 1100 ef_common 30@0, 1100 ef_common 7@0, 1100 ef_common 9@0 | 6 (ai 1, exit 1, init 1, loop 1, sub 5) | 6 | ok |
| effect (follow): 1101 ef_common 11@0, 1101 ef_common 13@0, 1101 ef_common 15@0, 1101 ef_common 26@0, 1101 ef_common 27@0, 1101 ef_common 28@0, 1101 ef_common 41@0, 1101 ef_common 7@0, 1101 ef_prim 12@19, 1101 ef_prim 13@19, 1101 ef_prim 15@19, 1101 ef_prim 16@19, 1101 ef_prim 17@19, 1101 ef_prim 18@19, 1101 ef_prim 20@0, 1101 ef_prim 31@19, 1101 ef_prim 3@3, 1101 ef_prim 41@19, 1101 ef_prim 42@19, 1101 ef_prim 43@0, 1101 ef_prim 44@0, 1101 ef_prim 4@3, 1101 ef_prim 61@0, 1101 ef_prim 63@0, 1101 ef_prim 7@19, 1101 ef_prim 8@0, 1101 ef_prim 9@0 | 27 (sub 24, weapon 2) | 27 | ok |
| effect (ground): 111A ef_common 26@0, 111A ef_common 28@0, 111B ef_common 11@0, 111B ef_common 14@0, 111B ef_common 7@0 | 5 (sub 10) | 5 | ok |
| sound: 0A00 9534, 0A00 9535, 0A00 9536, 0A00 9538, 0A00 9543, 0A00 9547, 0A00 9548, 0A00 9549, 0A00 9550, 0A00 9551, 0A00 9552, 0A00 9553, 0A00 9555, 0A00 9556, 0A00 9557, 0A00 9558, 0A00 9559, 0A00 9561, 0A00 9563, 0A00 9565, 0A00 9566, 0A00 9571, 0A01 9532, 0A01 9533, 0A05 71, 0A05 8830, 0A05 8836, 0A09 9536, 0A0A 9537 | 29 (ai 1, exit 2, init 2, loop 1, sub 35) | 29 | ok |
| sound (transient): 0A02 9554, 0A02 9560 | 2 (sub 4) | 2 | ok |
| trail: 1103 24@19 | 1 (sub 3) | 1 | ok |
| trail end: 1105 1, 1105 10, 1105 18, 1105 7 | 4 (sub 3) | 4 | ok |

**Fire Primid (kind 33)**

| event | game (where) | ours | status |
|---|---|---|---|
| sound 0A05 8832 | status loop 2; status loop 3 | yes | FIXED |
| sound 0A05 8829 | status loop 4 | no | game only |
| 110B: 110B ef_common 0@16973828 | 1 (sub 1) | 1 | ok |
| effect: 1100 ef_advcommon 10@6, 1100 ef_advcommon 13@6, 1100 ef_common 13@0, 1100 ef_common 25@0, 1100 ef_common 30@0, 1100 ef_common 7@0, 1100 ef_common 9@0 | 7 (ai 1, exit 1, init 1, loop 1, sub 5, weapon 2) | 7 | ok |
| effect (follow): 1101 ef_common 11@0, 1101 ef_common 13@0, 1101 ef_common 15@0, 1101 ef_common 26@0, 1101 ef_common 27@0, 1101 ef_common 28@0, 1101 ef_common 41@0, 1101 ef_common 7@0, 1101 ef_prim 12@19, 1101 ef_prim 13@19, 1101 ef_prim 15@19, 1101 ef_prim 16@19, 1101 ef_prim 17@19, 1101 ef_prim 18@19, 1101 ef_prim 20@0, 1101 ef_prim 2@0, 1101 ef_prim 31@19, 1101 ef_prim 41@19, 1101 ef_prim 42@19, 1101 ef_prim 43@0, 1101 ef_prim 44@0, 1101 ef_prim 61@0, 1101 ef_prim 63@0, 1101 ef_prim 7@19, 1101 ef_prim 8@0, 1101 ef_prim 9@0 | 26 (sub 24, weapon 1) | 26 | ok |
| effect (ground): 111A ef_common 26@0, 111A ef_common 28@0, 111B ef_common 11@0, 111B ef_common 14@0, 111B ef_common 7@0 | 5 (sub 10) | 5 | ok |
| sound: 0A00 9534, 0A00 9535, 0A00 9536, 0A00 9538, 0A00 9543, 0A00 9547, 0A00 9548, 0A00 9549, 0A00 9550, 0A00 9551, 0A00 9552, 0A00 9553, 0A00 9555, 0A00 9556, 0A00 9557, 0A00 9558, 0A00 9559, 0A00 9561, 0A00 9563, 0A00 9565, 0A00 9566, 0A00 9568, 0A01 9532, 0A01 9533, 0A05 71, 0A05 8830, 0A05 8836, 0A09 9536, 0A0A 9537 | 29 (ai 1, exit 2, init 2, loop 1, sub 33) | 29 | ok |
| sound (transient): 0A02 9554, 0A02 9560 | 2 (sub 3) | 2 | ok |
| trail: 1103 24@19 | 1 (sub 3) | 1 | ok |
| trail end: 1105 1, 1105 10, 1105 18, 1105 7 | 4 (sub 3) | 4 | ok |

**Scope Primid (kind 34)**

| event | game (where) | ours | status |
|---|---|---|---|
| sound 0A05 8832 | status loop 2; status loop 3 | yes | FIXED |
| effect 1100 ef_common 25 bone 0 | weapon 1 (IC 44029) pack entry 1; weapon 2 (IC 44030) pack entry 1 | no | game only |
| sound 0A05 8829 | status loop 4 | no | game only |
| 110B: 110B ef_common 0@16973828 | 1 (sub 1) | 1 | ok |
| effect: 1100 ef_advcommon 10@6, 1100 ef_advcommon 13@6, 1100 ef_common 13@0, 1100 ef_common 30@0, 1100 ef_common 7@0, 1100 ef_common 9@0 | 6 (ai 1, exit 1, init 1, loop 1, sub 5) | 6 | ok |
| effect (follow): 1101 ef_common 11@0, 1101 ef_common 13@0, 1101 ef_common 15@0, 1101 ef_common 26@0, 1101 ef_common 27@0, 1101 ef_common 28@0, 1101 ef_common 41@0, 1101 ef_common 7@0, 1101 ef_prim 12@19, 1101 ef_prim 13@19, 1101 ef_prim 15@19, 1101 ef_prim 16@19, 1101 ef_prim 17@19, 1101 ef_prim 18@19, 1101 ef_prim 20@0, 1101 ef_prim 31@19, 1101 ef_prim 41@19, 1101 ef_prim 42@19, 1101 ef_prim 43@0, 1101 ef_prim 44@0, 1101 ef_prim 61@0, 1101 ef_prim 63@0, 1101 ef_prim 7@19, 1101 ef_prim 8@0, 1101 ef_prim 9@0 | 25 (sub 25) | 25 | ok |
| effect (ground): 111A ef_common 26@0, 111A ef_common 28@0, 111B ef_common 11@0, 111B ef_common 14@0, 111B ef_common 7@0 | 5 (sub 10) | 5 | ok |
| sound: 0A00 9534, 0A00 9535, 0A00 9536, 0A00 9538, 0A00 9543, 0A00 9547, 0A00 9548, 0A00 9549, 0A00 9550, 0A00 9551, 0A00 9552, 0A00 9553, 0A00 9555, 0A00 9556, 0A00 9557, 0A00 9558, 0A00 9559, 0A00 9561, 0A00 9563, 0A00 9565, 0A00 9566, 0A00 9570, 0A01 9532, 0A01 9533, 0A05 71, 0A05 8830, 0A05 8836, 0A09 9536, 0A0A 9537 | 29 (ai 1, exit 2, init 2, loop 1, sub 34) | 29 | ok |
| sound (transient): 0A02 9554, 0A02 9560 | 2 (sub 3) | 2 | ok |
| trail: 1103 24@19 | 1 (sub 3) | 1 | ok |
| trail end: 1105 1, 1105 10, 1105 18, 1105 7 | 4 (sub 3) | 4 | ok |

**Sword Primid (kind 35)**

| event | game (where) | ours | status |
|---|---|---|---|
| sound 0A05 8832 | status loop 2; status loop 3 | yes | FIXED |
| sound 0A05 8829 | status loop 4 | no | game only |
| 110B: 110B ef_common 0@16973828 | 1 (sub 1) | 1 | ok |
| effect: 1100 ef_advcommon 10@6, 1100 ef_advcommon 13@6, 1100 ef_common 13@0, 1100 ef_common 30@0, 1100 ef_common 7@0, 1100 ef_common 9@0 | 6 (ai 1, exit 1, init 1, loop 1, sub 5) | 6 | ok |
| effect (follow): 1101 ef_common 11@0, 1101 ef_common 13@0, 1101 ef_common 15@0, 1101 ef_common 26@0, 1101 ef_common 27@0, 1101 ef_common 28@0, 1101 ef_common 41@0, 1101 ef_common 7@0, 1101 ef_prim 12@19, 1101 ef_prim 13@19, 1101 ef_prim 15@19, 1101 ef_prim 16@19, 1101 ef_prim 17@19, 1101 ef_prim 18@19, 1101 ef_prim 20@0, 1101 ef_prim 31@19, 1101 ef_prim 32@19, 1101 ef_prim 41@19, 1101 ef_prim 42@19, 1101 ef_prim 43@0, 1101 ef_prim 44@0, 1101 ef_prim 61@0, 1101 ef_prim 63@0, 1101 ef_prim 7@19, 1101 ef_prim 8@0, 1101 ef_prim 9@0 | 26 (sub 27) | 26 | ok |
| effect (ground): 111A ef_common 26@0, 111A ef_common 28@0, 111B ef_common 11@0, 111B ef_common 14@0, 111B ef_common 7@0 | 5 (sub 10) | 5 | ok |
| sound: 0A00 9534, 0A00 9535, 0A00 9536, 0A00 9538, 0A00 9543, 0A00 9547, 0A00 9548, 0A00 9549, 0A00 9550, 0A00 9551, 0A00 9552, 0A00 9553, 0A00 9555, 0A00 9556, 0A00 9557, 0A00 9558, 0A00 9559, 0A00 9561, 0A00 9563, 0A00 9565, 0A00 9566, 0A00 9569, 0A01 9532, 0A01 9533, 0A05 71, 0A05 8830, 0A05 8836, 0A09 9536, 0A0A 9537 | 29 (ai 1, exit 2, init 2, loop 1, sub 35) | 29 | ok |
| sound (transient): 0A02 9554, 0A02 9560 | 2 (sub 3) | 2 | ok |
| trail: 1103 24@19 | 1 (sub 4) | 1 | ok |
| trail end: 1105 1, 1105 10, 1105 18, 1105 30, 1105 7 | 5 (sub 4) | 5 | ok |

**Goomba (kind 0)**

| event | game (where) | ours | status |
|---|---|---|---|
| sound 0A05 8832 | status loop 0; status loop 1 | yes | FIXED |
| effect (ground) 111B ef_common 0 bone 0 | sub 3 Landing table 13 | no | game only |
| sound 0A05 8829 | status loop 2 | no | game only |
| 110B: 110B ef_common 0@16973828 | 1 (sub 1) | 1 | ok |
| effect: 1100 ef_advcommon 10@3, 1100 ef_advcommon 13@3, 1100 ef_common 10@0, 1100 ef_common 28@0 | 4 (exit 1, init 1, loop 2, sub 3) | 4 | ok |
| effect (ground): 111A ef_common 26@0, 111B ef_common 7@0, 111B ef_common 8@0 | 3 (ai 1, sub 4) | 3 | ok |
| sound: 0A00 9267, 0A00 9268, 0A00 9269, 0A01 9265, 0A01 9266, 0A05 71, 0A05 8830, 0A05 8836 | 8 (exit 3, init 3, loop 4, sub 8) | 8 | ok |

**Mite (kind 16)**

| event | game (where) | ours | status |
|---|---|---|---|
| sound 0A05 8832 | status loop 2; status loop 3 | yes | FIXED |
| sound 0A05 8829 | status loop 4 | no | game only |
| 110B: 110B ef_common 0@16973876 | 1 (sub 1) | 1 | ok |
| effect: 1100 ef_advcommon 10@3, 1100 ef_advcommon 13@3, 1100 ef_common 7@0 | 3 (ai 1, exit 1, init 1, loop 2) | 3 | ok |
| sound: 0A00 9412, 0A00 9413, 0A00 9414, 0A01 9415, 0A01 9416, 0A05 71, 0A05 8830, 0A05 8836 | 8 (exit 2, init 2, loop 3, sub 8) | 8 | ok |

**Paratroopa (kind 25)**

| event | game (where) | ours | status |
|---|---|---|---|
| effect (ground) 111B ef_common 0 bone 0 | sub 8 Landing table 13 | no | game only |
| effect (ground) 111B ef_common 7 bone 0 | AI record 12 exec (own) | no | game only |
| sound 0A00 9274 | status exit 50; status exit 51 | no | game only |
| sound 0A01 9272 | AI record 20 exec (own) | no | game only |
| sound 0A05 8829 | status loop 2 | no | game only |
| sound 0A05 8832 | status loop 0; status loop 1 | no | game only |
| sound 0A0A 9272 | AI record 12 exec (own) | no | game only |
| 110B: 110B ef_common 0@16973828 | 1 (sub 1) | 1 | ok |
| effect: 1100 ef_advcommon 10@5, 1100 ef_advcommon 13@5, 1100 ef_common 94@5, 1100 file 7e 1@0 | 4 (exit 1, init 1, loop 3, sub 1) | 4 | ok |
| sound: 0A00 9270, 0A00 9271, 0A00 9273, 0A05 71, 0A05 8830, 0A05 8836 | 6 (exit 2, init 2, loop 4, sub 3) | 6 | ok |

**Pacci (kind 2)**

| event | game (where) | ours | status |
|---|---|---|---|
| sound 0A05 8832 | status loop 0 | yes | FIXED |
| sound 0A05 8829 | status loop 1 | no | game only |
| 110B: 110B ef_common 0@16973828 | 1 (sub 1) | 1 | ok |
| effect: 1100 ef_advcommon 10@3, 1100 ef_advcommon 13@3, 1100 ef_common 19@15, 1100 ef_common 19@18, 1100 ef_common 19@21, 1100 ef_common 19@9, 1100 ef_common 94@3 | 7 (exit 1, init 1, loop 3, sub 1) | 7 | ok |
| sound: 0A00 9378, 0A00 9379, 0A05 71, 0A05 8830, 0A05 8836 | 5 (exit 2, init 2, loop 4, sub 3) | 5 | ok |
| trail: 1103 7@14, 1103 7@17, 1103 7@20, 1103 7@8 | 4 (sub 1) | 4 | ok |
| trail end: 1105 10 | 1 (sub 1) | 1 | ok |

**Fixed** (each with its cause):
- *The weapons' own effects* (claim brawl.enemy.weapon-procs). A weapon's behaviour after its activation is a chain of proc functions registered by id (m41:2ca7c); the
  throw's `6E 00 03 slot 5103 proc` is the link event that picks the first (the boomerangs 1, the flames and shots 49: ShellFly). The procs run the anim-cmd pack's entries:
  the boomerang's Fly entry 0 on entering (its glow), its life-zero BoomerangErase entry 2 (ef_common 34, the erase smoke: was missing); a shot's ShellErase entry 0 at
  its life's end and its ground-touch ShellHitGround entry 1 (the flame's and the Scope shots' ef_common 25: the flame played it at its start instead, the shots never).
  The Fire Primid's flame itself is its activation script's own call, ef_prim 2 (PtcPrimFireball) on bone 0: it was already emitted, and the frontend test now checks
  it (it checked ef_common 25). ef_prim 8 / 9 are the Big Primid's BigFlameBreath's (frames 38 / 140 of its effect thread, §15's `bigflame` row): checked, they play.
- *The boomerang's spin* (claim brawl.enemy.weapon-model): its motions are the group's own type-4 children (0 WpnPrimBoomerangBoomerangRot, 1 ...Stop), not inside the
  model file, so the loader found none and drew the fitted 30 degrees a frame. The Have proc changes the weapon's motion to 0; the flight procs only set its speed. Now
  motion 0 plays; the model's root orientation (+x along the travel) stays inferred.
- *Effects on a weapon's bones*: the effects' pose hook posed only enemies, so the boomerang's glow (ef_prim 3 / 4 on its bone 3) stood at the weapon's centre. The hook
  now poses a weapon's own model as drawn (`ewpn_world`, models.c).
- *Transient sounds* (claim brawl.enemy.sound-stops): an enemy's 0A 02 sounds (the Boom Primid's throw 9554, the Big Primid's 9560) never stopped: nothing emitted the
  subaction-change stop for enemies. `brawl_enemy_change_motion` now emits it (BSTOP_MOTION, as a fighter's motion change does).
- *The bound sound* (claim brawl.enemy.bound): every kind's damage statuses play 8832 when the launched enemy meets the floor moving into it while still in the air
  reaction (requirement 0x2714, m41:164ec, under "If air"). Ours never held: 0x2714 was only the jumps' "energy 3 still pushing", and the floor snap made the enemy
  grounded before its scripts looked. Now the frame it meets the floor in a reaction is a bound, kept in the air for that update (`BrawlEnemy.bound`, a former pad byte).

**Left, and why**:
- 8829 (and its quake) is the bullet status's: entered only with the kill blow's team switch (LA-Bit 1), which is not run (divergence brawl.enemy.defeat-presentation).
- The Paratroopa: 8832 / 8829 (its damage statuses are a flier's; not reached in the runs), its AI records 12 / 20's landing 9272 and ef_common 7 (the Koopa mode's
  landings after a hit: not reached in 400 ticks), 9274 (status 20's init under LA-Bit 7: a flag only another status sets).
- ef_prim 41 on the Metal and Big Primids' HardPunchHold: their hold ends in the update it starts in our runs (the main thread changes the motion before the effect
  thread's first step); the plain Primid plays it. The Metal's Wait1_Metal 9562 is at frame 98 of a 101-frame wait: never reached. The Goomba's and Paratroopa's
  Landing `11 1B 0` is ef_common's empty entry 0: the game requests nothing either.
- BoomerangTurn's entry 1 (the 4% return hitbox) and its homing toward the thrower's node: gameplay, not run (divergence brawl.enemy.weapons-partial).
- *Timing*: `--timing` puts 98 % or more of each Primid's subaction-thread events on their script frames (1309 of 1331 for the Primid; the Mite, Paratroopa and Pacci 100 %);
  the rest are loops' later passes the checker does not unroll (checked by hand: the Push's 11 01 26 at 29 and 39) and events logged after a same-tick motion change.
- *No game recording.* No Subspace level boots in the probe (§6, §7 item 1: the adventure's menu flow and `emManager`'s list in the probe's walk), and no other mode
  shows these enemies, so there are no game frames for `tools/sidebyside.py` and no game audio. The checks are against the archives' scripts and the lifted procs.

**WAVs and frames** (never audible: rendered into buffers). `audio_brawl_enemy_render --events AUDIT --out DIR` (new) renders each kind's natural run from the sim's
own sound events and stops, on their ticks: `$SM_CACHE_DIR/pb_b_ssefx/wav/run_k<kind>.wav` (the per-sound list, as before, beside them).
Frames: `$SM_CACHE_DIR/pb_b_ssefx/shots/` -- the boomerang in flight at ticks 836 / 838 / 840 (`--pve-enemy brawl:boomprimid --demo-pve`: it
turns by its own motion, its glow on its tips), the Fire Primid's breath at 352 (ef_prim 2 at its mouth).

**Tests.** `frontend_enemy` `fxrows` (Brawl's and Melee's fighter): each of the eleven kinds' dying status plays 8830 and ef_advcommon 10 on its script's bone (the
Primids' 6, the Goomba's, Mite's and Pacci's 3, the Paratroopa's 5) on its first frame, its area-out status 71, its subaction changes stop its transient sounds, and a
launch into the floor in its air reaction plays 8832; the boomerang's glow on bone 3 on its first frame and its erase smoke at its life's end (frame 109 of 110), the
flame's ef_prim 2 on its first frame and ef_common 25 at its end, a Scope shot's ef_common 25 on the floor. The `weapons` row checks the flame's ef_prim 2.

## 17. The units' areas, motion paths and the Jyakeel (PB-B-SSE9, 2026-11-29)

Read with the lifter (§2.1) and the files; nothing here is traced (no level could be recorded in Dolphin: the probe has no SSE start). Claims brawl.enemy.area-records /
fighter-area / path-model / path-energy; divergences brawl.enemy.search-shapes, area-reach, path-flight, kinetic-types, jyakeel-move, new-kinds-run (updated).

**The units' shapes (read).** An enemy's area module has a fixed number of areas per kind (m41:f4f8's table); areas 0..5 are built in, areas 6.. are the 36-byte records of
IC-Basic 44001 (m41:2343c -> 23328): `{group, shape << 24, node, x, y, width, width scale, height, height scale}`, and the unit ids of IC-Basic 44002 name them (unit u is area
`su_id[u]`, record `su_id - 6`). `soAreaInstance::update` puts a shape-0 area as a box of that size centred `(x * facing, y)` from the enemy's position (group 11's flag word
mirrors x by the facing; a scale times LA-Float[12], the level's D, grows the size), shape 1 as a circle of radius `width`. `brawltool GAME enemy KIND` prints them. The units are
now the game's for every kind: the Pacci notices inside a 240 x 200 box centred 15 ahead (chases while the target stays in 250 x 210, attacks in 44 x 19 at (15, 16)), the
Paratroopa bites in 17 x 22 at (8, 9), swoops in 175 x 80 at (30, 12), jumps in 30 x 15 at (12, 6), the Goomba's second box is 120 (+ 8 D) x 195, the Primid's units 5 / 7 / 11
are the whole screen (1280 x 960) and unit 6 (the Rush) a 20 x 25 box 60 ahead. The fighter's side is its jostle box (claim brawl.enemy.fighter-area, inferred). Tests:
`brawl_enemy_test` (the records), `frontend_enemy`'s `notice` row (the Pacci chases at 100, not at 160; the Paratroopa swoops at 60, not at 150).

**What the real areas showed.** The attack boxes start an attack from further out than the blows reach (the Primid braking at the hip distance 25 punches about 20 out; the Pacci's
swing reaches 27 against an area 37 deep; the Paratroopa's bite about 11 against 16): a standing fighter is not always hit (divergence brawl.enemy.area-reach, the same gap as
the Sword's and Big's). The tests walk the fighter toward the enemy now and then. The Paratroopa's bite area starts 14 over its feet, so the debug spawn puts it 12 up
(`brawl_enemy_air_height`; it was 22).

**Motion paths (read, run).** A generator's path (GEG1 +0x06) is a path model of its level's ARC: a bone `path_locator` whose CHR0 translation is the path, looped or played once
by the CHR0's policy (claim brawl.enemy.path-model). `brawl_enemy_load` reads the path of the first generator of its kind in the kind's level file (the Paratroopa's from
060001, its own file places none; a kind without one gets a 240-frame sway). `66 02 / 03` (and any energy a type 21 / 22 record is set on) make a path energy (m41:1b0c0 / 1dc70):
its record's speed is path frames a tick, the enemy moves by the path's displacement between frames (`BrawlEnemy.pframe`, `en_path`), off the floor. Records of types above 1 (the
turning energies of types 2 / 6 / 7) are no longer run as scalar speeds: the Jyakeel's energies 2..6 had sent it off at 12 a frame (divergence brawl.enemy.kinetic-types).
`brawl_enemy_make_on_path` starts a Paratroopa in its status 5 (the path flight; the territory that ends it is not run); `frontend_enemy`'s `notice` row checks that it rides the
Jungle's bob (40 up and down) and stays on its x.

**The Jyakeel (kind 3, inferred from the files).** One motion (Wait, 161 frames, three 5% hitboxes at its body), status 1 flies the path (`66 02 7 21 path true`), status 0 hovers;
its hit points word is -1: the enemy takes no damage and no reaction (CommonAICheckDamageInvalidity fires on RA-Bit 7, which the hit sets with RA-Bit 0 to open the AI's
reaction window; its exec plays the spark effects ef 10092553 / 10092554); it is only removed by the area-out status (3). Sounds: 9372 (snd_se_enemy_Jyakeel_MOVE, silent in the render:
divergence brawl.enemy.jyakeel-move), 8830 and 71; effects its scripts' (ef ids 10092545 / 49 on its Wait, the damage sparks). WAV
`$SM_CACHE_DIR/pb_b_sse9/wav/jyakeel.wav`; no montage (no visual check of its effects or rotations was made). `--pve-enemy brawl:jyakeel`, `brawl:list`,
`--demo-pve` take it. Its wobble (the swing energies) is not run.

**Not done** (what each needs): the Killer 13 (a type 22 path energy that also turns the model along the path; the homing is energy 2 of type 2 turning 1.2 degrees a frame toward
the target with energy 3 moving along the heading, direction words 35785 / 35788; 66 1D / 1E, the requirements 0x2714 / 0x2716 / 0x4B, the stomp area 8; the model and its hitboxes
would turn with the heading), Bitan 20 (CopyBirth makes enemies), Aroaros 4 / Spar 15 (their areas are read; the contact areas 8 / 9 are not run), Flows 21, Robopunch 40; the
Mite's drawn scale, the boomerang Catch's messages (5102 / 5103 not readable) and a Dolphin check of a notice distance. The Big Primid's flames play in the run (`frontend_enemy`'s
`bigflame` row: ef_prim 8 and 9 with their sounds).

## 18. A game recording, the counters and range records, the sound / effect gaps (PB-B-SSE10 part AV, 2026-12-01)

Read with the lifter (§2.1) and the files; for the first time a Subspace level was run in the game (below). Claims brawl.enemy.counters (updated) / range-records /
jyakeel-move-volume / paratroopa-shell / big-scale-search (updated), brawl.adv.probe-start; divergences brawl.enemy.jyakeel-move (closed), metal-look (updated),
paratroopa-shell (new).

**The game recording (§6, §7 item 1: reached).** `probes/dolphin/run_probe.py --adventure FIELDS [--adventure-level AABBCCDD] [--no-music] --frames-out DIR
--adventure-every N [--dump-audio DIR]` boots the Subspace Emissary headlessly in the probe: the boot goes on to `sqAdventure` instead of `sqTitle`, the probe
presses up / A / Start through the name, the file list (the cursor starts on the empty Previous Data: up, then A, is a new game), Normal difficulty and the
opening movie, and with `--adventure-level` moves `sqAdventure`'s step index (+0x10) from the movie's step to two before that level's, so the level is set up as
its own (claim brawl.adv.probe-start; writing only the stage file's level id under level 1's setup hangs on its loading screen). In the level the probe's player
jabs now and then. Level 030001 (step 10: the stadium arena, Mario, Zelda, Peach and Kirby in turn against Primids, Boom Primids, Spaaks and the shadow-bug
cannons) runs: 786 frames, one every 10 fields (`$SM_CACHE_DIR/pb_b_sse10_av/rec030001/adv_<F>.png`, the level from field ~3600), and
200 s of its sound without the music (`.../rec030001/game_030001_nomusic.wav`, the DSP's mix; nothing audible during the run). What the frames show that the
engine does not: the level's interface keeps the last enemy hit in a top-left panel (its name -- "Primid", "Boom Primid", "Spaak" -- a card, and its hit
points as two rows of red segments; §21: those are the stadium's enemies left, the hit points are a bar under the card) under a running score (1200, 2400 ...), and defeated enemies go up in the purple-black shadow-bug cloud with trophies /
stickers dropping: the adventure's presentation (divergence brawl.enemy.defeat-presentation; the panel is the level's `if_adv_mngr`, out of scope as the
adventure's HUD). Not done with it: a tick-paired comparison (`tools/sidebyside.py` needs the enemies in the probe's trace: `emManager`'s list in its walk),
other levels (a sub-level such as 400004, the Big Primids', has no step of its own: a door's step jump from its level would be the way).

**The frame counters and range records.** Enemy's init starts all four frame counters and every status change restarts counter 2 (m41:3e50, m41:a2a4; claim
brawl.enemy.counters): IC-Basic 21002 is the frames in the status. `65 06 / 07 / 08 / 09` read a class table (IC-Basic 44000 + k) as a range record: 08 / 09
`base + per D x D`, 06 / 07 a draw between `{low, high}` with their D terms (claim brawl.enemy.range-records). None of them ran before, so every timer whose
deadline a script draws fired at once: the Primids' HardPunchHold now holds 57 frames (Metal 48.5, Big 70.2 at the debug spawn's D) and plays its ef_prim 41 on
bone 19 for every variant; their waits take their drawn lengths; the Jyakeel's swing timers and the Paratroopa's hover records have their values.

**The Paratroopa.** A hit in the air is an air reaction (RA-Bit 1 also when the enemy is in the air, not only when launched upward), and once its wings are off
(LA-Bit 6, its status 14) it is a Koopa on foot whose Fall takes its gravity record (66 0B 4, which the fliers' rule had refused). Its landing after a hit (AI
record 12's exec: 9272 as 0A 0A and ef_common 7) and its bound (8832 in its damage status's loop) now play (the audit's new `launch2` phase: wings off, then a
spike). Left: 9274 is the shell hit as an item (m41:50cb4 sets LA-Bit 7: claim brawl.enemy.paratroopa-shell), record 20's 9272 is a take-off that lands
again (status 8 on the floor), 8829 the bullet status (PART RUN's team switch).

**Sounds.** The Jyakeel's move hum is silent in the game: its archive's volume is 0 and no enemy code changes a volume (claim brawl.enemy.jyakeel-move-volume).

**Looks.** The Metal and Fire CLR0s are constant colours (MetalAnime: TevKColor3's alpha 0 on the body and limbs), nothing to animate (divergence
brawl.enemy.metal-look). The Big Primid's size: still not found, more ruled out (claim brawl.enemy.big-scale-search: no posture 05 05, the *Big CHR0s scale only the
shadow bone, the Primid's constructor, no posture or model setScale from m41).

**Audit totals** (game / ours before this pass / ours now; `SM_ENEMY_AUDIT` + `tools/enemy_fx_audit.py`; the forced Sword statuses now play further on the other
Primids, which adds SwordAttackHi's 1105 30 to their "game" side):

| Kind | game | before | now |
|---|---|---|---|
| Primid (23) | 75 / 76 | 74 | 74 |
| Metal Primid (28) | 74 / 75 | 72 | 72 (+ ef_prim 41) |
| Big Primid (31) | 75 / 76 | 73 | 73 (+ ef_prim 41; its RunLoop_Big 9540 at frame 55 not reached in this run) |
| Goomba (0) | 19 | 17 | 17 |
| Mite (16) | 14 | 13 | 13 |
| Paratroopa (25) | 18 | 11 | 14 |
| Pacci (2) | 20 | 19 | 19 |
| Jyakeel (3, new in the audit) | 24 | 13 | 13 (the 11 others are its other variants' branches, IC-Basic 24000 0 / 1) |

**Visual pass.** Montages of every kind (`--pve-enemy brawl:KIND --demo-pve`, World ticks 250..725 every 25: `$SM_CACHE_DIR/pb_b_sse10_av/montages/`).
Tests: `frontend_enemy` fxrows checks each Primid's HardPunchHold time and glow; the audit adds the Jyakeel and the Paratroopa's second launch;
`audio_brawl_enemy_render --events` renders the Jyakeel's run too.
## 19. The runner's coverage: turns, the bullet, CopyBirth, and six more kinds (PB-B-SSE10 part RUN, 2026-12-01)

Read with the lifter (§2.1, the image of PB-B-SSEFX) and the files; nothing here is traced (no Subspace level boots in the probe: §6 / §7 item 1). Claims brawl.enemy.rotation /
axis-terms / epsp / team-switch / copy-birth / weapon-tables / motion-value / contact-area; divergences brawl.enemy.kinetic-types / new-kinds-run /
defeat-presentation (updated), copy-birth-trigger / killer-debug-path / jostle (new). Merged with part AV (§18), whose range records (65 06..09) run for every kind.

**Mechanisms now run.**
- *Turns* (kinetic types 2..7, m41:1d1f8 -> 1e768): the model's orientation is a rotation (`BrawlEnemy.rot`, applied before the facing's quarter turn) that the turning energies
  rotate by their speed in degrees a frame, about the world's z / x / y (types 2..4, against the facing) or the model's own axes (5..7); type 20 turns another energy's direction (the
  Floow's circling); a type 22 path energy turns the model along the path. Speeds whose direction word names a node axis (35782..35787) move along it: the Killer flies along its nose.
  The hitboxes' posed places and the drawn model turn with it (`brawl_enemy_view_orient`). 05 04 after a Reverse Direction keeps the world orientation (inferred), 66 0E / 0F turn a
  turning energy's speed / acceleration round.
- *Node axes against the target* (switches 1001..1053, requirements 10006 / 10030..10047, claim brawl.enemy.axis-terms), the surface a crasher touches (the Killer and the Floow are swept
  against the stage's lines; IC-Basic 1027 the angle they meet it at), 0x17 (a floor near under it), 0x2711 (an energy held), IC-Basic 1000..1025 and 20000 (the motion in force).
- *The kill blow's team switch* (LA-Bit 1, m41:108f8): the damage statuses take the bullet status (BulletMode via 04 14, the bound 8829 and the 1A 05 quake event), which falls as
  a launch and deals the hit that launched it to the other enemies its body meets.
- *CopyBirth* (65 17 / 18, m41:b034) with 65 19 and requirements 0x2744 / 0x2745: the copy rides inside its maker (not drawn or hit) until it is born on the Birth's frame 69; an
  unborn copy goes with its maker; at most four of a kind (the level's trigger manager is not run: divergence brawl.enemy.copy-birth-trigger).
- *Contact areas* (0x2747: a group-13 area against the fighter's feet), *weapon tables of any class* (`wpn_tab`: the Spaak's 44007..44009), *placement variants* (`BEN_PLACED + kind`: a generator's EPSP over the archive; `homingkiller`), byte
  constants in the accessor table (lbz; tools/brawl_enemy_acc.py).

**Kinds** (`--pve-enemy brawl:NAME`, `brawl:list`, `--demo-pve`; frontend_enemy's `kinds` rows per fighter of each game, its `sse10` rows):
- *Killer* (13, `killer`): flies its generator's course (status 4, a type 22 path: the debug spawn its horizontal course toward the fighters), its 3% body hurts the fighter it
  passes, explodes (status 7: 6%, sound 9279, ef 35) where it meets the stage steeply, is stomped by its contact area 8 (status 9), dies by its hit points (4 + 0.7 D) or flies off.
  *Homing* (`homingkiller`, the five placements whose EPSP sets IC 24000 = 1): notices the fighter in unit 0, takes FlightHoming (status 5) and turns at 1.2 degrees a frame toward it,
  holding the turn when it points at it, looping up when it is behind; its nose, hitbox and travel follow (the `sse10` row: it pitches 21.6 degrees down onto a fighter 30 below).
- *Bytan* (20, `bytan`): waits, moves, multiplies by CopyBirth (status 11, copies in 12 / 13 / 14 / 15), jumps at the fighter (AttackJump) when it reaches it moving; 6 + 0.5 D.
- *Auroros* (4, `auroros`): floats, dives on a fighter under it (AttackStart / AttackLoop: 5 a frame down), sticks in the floor (PierceStart / Loop / End); its pierce grab is not run.
- *Spaak* (15, `spaak`): patrols the air, chases, fires its three weapon descriptors (its shot and the sparks its ball throws); they fly over a standing fighter (left).
- *Floow* (21, `floow`): drifts in circles (energy 2 of type 20 turning energy 3's direction 1 degree a frame), chases; its curse attack (status 6) needs the search area its 06 20 sets
  (left). *Robopunch* (40, `robopunch`): walks / runs up and punches (RunPunch, PunchAttack).

**Sounds and effects** (the §16 audit: `SM_ENEMY_AUDIT` now runs these kinds too; `tools/enemy_fx_audit.py` lists them; game = the events the archive can play in the subactions
the run reached, ours = the ones emitted):

| Kind | game | ours | left (game only) |
|---|---|---|---|
| Killer (13) | 13 | 13 | -- |
| Bytan (20) | 32 | 25 | CopyBorn 9308 / AttackJump 9309 / the landings' 9310 (the jump not reached in the audit), BulletMode's 110B, CopyBirth's 11 14 |
| Auroros (4) | 15 | 14 | Fly's 9362 (its path flight, status 5: no path in the audit) |
| Spaak (15) | 25 | 21 | its weapons' pack entries 1 / 8 (9393 / 9394, ef 10747923 / 4: the weapon procs) |
| Floow (21) | 16 | 15 | the bound 8832 (a flier's launch does not meet the floor) |
| Robopunch (40) | 25 | 25 | -- |

The earlier kinds after this part and part AV (merged): Primid 79 of 80 (left: the bullet's 8829, which the `sse10` row plays but this audit's kill run does not reach),
Goomba 18 of 19, Mite 14 of 14, Pacci 20 of 20, Paratroopa 13 of 18 (the audit's game side counts the subactions each run reached, so totals differ from §16's). The audit's launch phase
no longer spends the hit points (the kill blow is its own phase: since this pass it takes the bullet status), and its air statuses start 20 over the floor.

**WAVs** (never audible: rendered into buffers, `audio_brawl_enemy_render --events AUDIT`): `$SM_CACHE_DIR/pb_b_sse10_run/run_k13.wav`, `run_k20.wav`,
`run_k15.wav`, `run_k21.wav`, `run_k40.wav` (the Auroros' natural run plays no sound: it floats until a fighter is under it).

**Captures.** The app's headless `--screenshot` showed the loading screen through tick 1300 in this tree, the Primid alone too (not this pass's change), so no frames of the turned
Killer were taken; the turn is checked by the `sse10` row's numbers (its heading's pitch) and brawl_enemy_test's (the rotation's axes).

**Synced state.** `BrawlEnemy` grew (the rotation, the energies' types, what it touched, the team switch and the bullet's hit, CopyBirth's link): it lives in `Entity.game_ext`
(BrawlArtExt, 2088 of 6656 bytes before, well under), so no World or snapshot size changed, but the bytes of an enemy's state did: a netplay build id bump is the coordinator's call.

**Not done** (next): the Spaak's weapon procs (its ball's sparks reach no fighter), the Floow's 06 20 area, the Auroros' grab, the Killer's reflected return (0x4B, 66 1D / 1E), the
turns' node and frame limit, the range events for the earlier kinds (refit their rows), the fighters' jostle with enemies, a Dolphin recording (§6).

## 20. A random draw from the pool (2026-12-01)

`--pve-enemy brawl:random[:SEED]` loads the whole pool (every kind `kBrawlEnemyNames` offers less the Jyakeel, which takes no damage: 18 kinds) and the match starts
with `--pve-count` enemies (6 unless given, at most 12), each of a kind drawn on its own: `ben_draw(match seed, SEED, its number, 18)` (brawl_enemy.h), a hash of the
seeds and the index alone (no World stream, as the spawn's positions are), so a rollback's resim and every run with the same seeds re-make the same wave. The app logs
the SEED (`--pve-enemy brawl:random:4242: 18 kinds, each enemy's drawn from them`; an unseeded draw picks one from the clock), the spawn logs the wave (`pve: 12 of 12
Subspace enemies in play, drawn from 18 kinds (match seed 7, draw seed 4242): spaak,bytan,metalprimid,...`). `brawl:random:SEED` with the same session `--seed`
repeats it. Like the named form it is a local session option.

**Every kind in one match** (PB-B-PVE-KINDS, 2026-12-01). The four-kind limit was only the packing (the kinds' data is in the immutable data arena, never snapshotted).
A kind list is now `BEN_KINDS` (32) bytes in order, each a kind + 1 (so kind 0, the Goomba, is not the end; the placement variants, 100 + k, fit a byte), a 0 byte ending
it: `MatchKey.enemies` is `u8[MATCH_KEY_ENEMIES]` (an all-zero key, as a memset builds, holds none), `BrawlEnemySet` names up to 32 kinds, `FSession.pve_enemy` and the
app keep the same list (`ben_list_add` / `ben_list_kind` / `ben_list_len`). A named list (`brawl:primid,goomba,...`) takes any number up to 32, the enemies taking them
in the named order in turn as before. 32 covers the 19 names with room for `kN` kinds beside them. The debug spawn also tries a spot past the stage's edge on both sides
again nearer in (halving its distance, up to three times) before skipping it, so Final Destination holds 12 (it held 10).

Measured (Brawl's Mario on Final Destination, RelWithDebInfo, the frontend_enemy `pool` row): all 19 kinds build in 268 ms (a second build 262 ms) into a 4.3 MB Brawl
arena with 7242 scripts; the Primid alone takes 28 ms (26) and 0.5 MB, 2481 scripts (each `BrawlEnemyData` is 216 KB). In the app the whole pool's match assets take
~275 ms on the importer's worker, inside the LOADING window (the match started 480 ms after the stage was drawn either way). A cached key is the asset cache's
lookup (no rebuild). The GPU side was already lazy: a kind's model is loaded and uploaded on its first sight (only spawned kinds), 5-7 ms of model build and 0.2-0.7 ms of
upload each, 0.2-0.4 MB of vertices and textures per kind (logged: `models: Subspace enemy kind N on first sight`); a 12-enemy draw of 8 kinds makes one ~48 ms frame
when they first appear. The per-kind slot (`BrawlEnemyGpu`, 5.8 KB) grew `Models` by 160 KB. Loading every kind is not slow; if the first-sight frame matters, the next
step is building the spawned kinds' models during LOADING (the spawn is known then) rather than loading the data on demand.

Synced state: none changed. `MatchKey` is local (compared bytewise, never sent as bytes), `World` and the snapshot layout are untouched (an enemy's kind was already an
`s32` in its entity), and the PvE options are session context.

## 21. The enemy panel: name, card and hit points (PB-B-SSE-HP, 2026-12-01)

Claims brawl.adv.zako-panel / zako-bar / zako-rules, divergence brawl.adv.zako-panel. Read with the lifter (§2.1: the DOL's `IfAdvMngr` and `IfAdvZako` from a
match dump; `sora_adv_stage.rel` laid at 0x81000000 over an image that holds `sora_enemy.rel` at 0x8067406c, so its calls into m41 resolve) and the files.

**A correction to §18.** The recording's red segments in rows of ten are not the enemy's hit points: they are `InfAdvCrowd0000_TopN` (50 places, rows of 10
offset 0.2 a row), the stadium's enemies left (`IfAdvGauge::drawCrowd`). The enemy's hit points are one red bar under its card, which the frames show
shrinking after each jab (rec030001 fields 3810, 3820, 3860). The recording was made with the game in 16:9 squeezed into 640x480: the card is 0.75 as wide as
a 4:3 projection gives and the panels sit at the 16:9 places.

**What the files hold** (`menu2/if_adv_mngr_en.pac`, BRRES 1): `InfAdvEnemy0000_TopN` is the panel: under `enemyN` (2.1 below its root) the card's frame
(`enemyBaseMat`: the 16x16 `AdvMenuEnemyBase1` corner, mirrored by a 2x texture matrix into a rounded 4.2 x 4.2 box) and the card (`enemyMat`, 3.2 x 3.2, its
placeholder `AdvMenuEnemy.001` swapped for the enemy's own), both slanted 0.19 left at the top, and `pos00` where the bar starts. `InfAdvEnemy0001 / 0002` are
players 1 and 2's bars (`AdvMenuEnemyGage0`, red over a dark stripe, stretched from `leftN` to `rightN`). `InfAdvPos_TopN` places player k's panel at
`pos0(k+1)`: its CHR0 `__0` has the 4:3 places at frame 0 and the 16:9 ones at frame 1. The camera (SCN0 `Info`) is 136.5 from the panels' plane, 20 degrees.
The card is in each enemy's own archive (the kind's child 2k + 1: `AdvMenuEnemy.049` the Primid's in `adventure_common.arc`; 53 cards over the level files);
the name is message `VAL[23019]` (the header word 6 block's word 24) of `menu/msg/adv_enemy_name_en.msbin` (70 names: Primid 37, Boom Primid 58, Spaak 27).
The bosses' panel is `InfAdvBoss*` (drawn for Tabuu: tabuu.md §18); the score above (`InfAdvScore*`, `MenAdventureScore.0..9`) is the level's points, a separate count (not done).

**The rules** (claim brawl.adv.zako-rules): a hit credited to a player (its fighter, or the owner of the weapon or item) puts the enemy on that player's
panel and plays the hit animation (`__1`, 10 frames: the card shakes and flashes white); every frame the bar is set from the enemy's hit points,
`hp tan(rad(int(45 hp / max))) / 1.5` long, shown while hp > 0 (no drain); the enemy's death plays `__0` (31 frames: flashes, then the card flies off left as it
fades) and the panel goes; 300 frames without a hit and it goes at once. Ten kinds are never shown (46, 51..56, 58..60).

**As built.** `brawl_advinfo.[ch]` (brawlrender) reads the layout, the two animations (enemyN's track from the CHR0s, the colours from the CLR0s), the bar's
texture, each kind's card (rasterized with the frame from the panel model into one image, slant included) and the names; the UI images
`UI_IMG_BRAWL_ZAKO_*` go through the import cache. `app/hud_sse.c` draws a panel per player in the PvE mode, top left as the game does (the game's two places;
players 3 and 4 continue the column at the same spacing, clear of our player boxes along the bottom; a port tag beside the name with more than one player),
placed through the scene camera's numbers at the 16:9 places on a wide view. It reads the World only: a hit is an enemy's hit points dropping between rendered
frames, credited to the player its hittable piece's newest hit record maps to. Without the files it draws the same arrangement in plain shapes and "ENEMY".
Checks: headless captures against the recording's frames (`/tmp/smashengine/ssehp/`, not kept): the card, its frame, the bar's colour and length at the
same hit points, the flash, the shake and the defeat.

## 22. The audit of every enemy in (PB-M-SSEAUDIT, 2026-12-08)

research/brawl/subspace_audit.md: each running kind against the game (Dolphin frames of the stadium 030001, the Jungle 060001 and a Sea of
Clouds part 050102: which levels start in the probe and which show enemies) and against our own headless runs, one row per kind, then
the ranked fixes by shared cause (the enemies in the probe's trace first; the Primids that never wait; the jostle with fighters; the
two-sided turn; the Goomba's size; the Bytan's hovering copies; the Spaak's missing cloud). Fixed in it: the AI's record of the slots its
blows hit is cleared at each status change (m41:a2a4 -> m41:2a40c), so the Primid family's Punch -> Kick -> Push combo plays its Kick.

## 23. The enemies in the probe's trace, and the Primids that wait (PB-M-SSEPROBE, 2026-12-08)

**The trace (audit F1).** `run_probe.py --adventure N --adventure-level AABBCCDD --out FILE [--adventure-stick X]` now writes one line per game frame of the level:
the fighters (player, position, facing, status) and every Subspace enemy (task id, class from its RTTI, kind, position, facing, status, motion and motion frame,
situation, hit points, its four frame counters `ctr`, each target-search unit's `[interval, counter]` as `su`, and with `BRAWL_PROBE_EMVARS=ID,..` any work
variables as `vars`). The enemies are found by walking gfTaskScheduler's lists for tasks whose vtable lies in sora_enemy.rel (claim brawl.enemy.probe-trace). The
stadium 030001 takes 13 s for 9000 fields. `--adventure-stick 100` holds the stick right in the level (a scrolling level's enemies come on screen; the player still
jabs every 48 pad reads). `tools/brawl_enemy_runs.py GAME.jsonl [OURS.log] [--kind K] [--seq N]` cuts the game's trace and our `SM_ENEMY_LOG=1` stderr into
status runs and prints, per kind and status, count, shortest / median / longest and the 1-frame runs: the two setups differ (a level's placement against the debug
spawn), so it pairs statistics, not frames. No suite scenario: our engine does not play a level, so there is no tick-paired trace to compare against.

**What the trace showed and what changed (audit C1 and C3).** In the stadium a Primid's Wait (status 7) lasts 1..164 frames (median 14) and its standing
Wait (14) 2..942 (median 169); ours left 7 after 1 tick and 14 after 1..93. Five causes, each now run (claims brawl.enemy.search-interval / target-slots /
ai-preferred-slot / status-order / same-motion / loop-length):
- a target-search unit with an interval finds its target only on the frame its counter starts over (once every interval frames, from the enemy's activation):
  record 62 (the Wait's choice of what to do, on unit 7) fired every frame;
- the arbitration asks the records only for the preferred fighter slot (and slots 4..7), drawn among slots 0..3; ours asked every slot and drew slot 4 too;
- the slots are entry 0's fighter / sub fighter, entry 1's fighter / sub fighter: a second player is slot 2, not 1;
- the status loop runs before the AI, and an `04 09` to the looping motion in force keeps it running: the standing Wait (14) ends only at a motion loop whose
  draw kept the motion, not at every loop;
- a looping motion wraps at its frame count - 1 (Wait1 every 100 frames, not 101).

Survey (two Marios, one enemy, the audit's 970 ticks): the Primid's Wait 1..17 ticks (median 5), status 14 156..530; the Boom Primid's turns 25 -> 3, the Fire
Primid's 31 -> 8, the Sword Primid's 9 -> 1, their 1-tick statuses 47 / 51 / 22 -> 2 / 7 / 2. Left: in a level the Primids' units 5..8 carry per-enemy intervals (unit
7: 21..45 frames) that are not the archive's 25 - 2.2 D (divergence brawl.enemy.search-interval-level); the trace's other enemies (the Spaak's cruising
height, the Boom Primid's throw rate) are recorded but not compared yet.


## 24. The jostle and the jumps (PB-M-SSEJOSTLE, 2026-12-09)

**The jostle (audit C2; claim brawl.enemy.jostle).** Enemy's constructor (m41:108) makes a soJostleModuleImpl with area VAL[23023], priority VAL[23024] and data
IC[43031], all from the enemy's own value block (words 14, 15 and the four floats at +0x48): area 0, priority 7, {0.1, 0.1, 0.1, 1.4} in every archive read. With
the fighters' 8, a fighter pushes an enemy at 0.1 a frame and is not pushed back; enemies push each other; a status takes part by its descriptor's bit 1.
brawl_jostle.c registers the enemies on the layer of their situation with their hittable box as the area (inferred), and the enemy moves by the push in its next
update. The push is slow against a run (0.85 and more): a running enemy passes through a standing fighter, and is pushed out once it stands or turns.

**The jumps (audit C5; claim brawl.enemy.hop).** Two traces of the probe (section 23) hold jumps: level 060001's Goomba notices Donkey Kong and hops (status 9,
RunHold: 5.59 high, 18 frames, backward), level 030001's Primids jump at the player (status 22 after 16 / 21: 15..23 high, 29..36 frames). Neither lives in a motion
track: an upward push on energy 5, a gravity-like energy 3 exchanged by 66 0B while it carried the walk's own travel, and a brake record on energy 4 (35790)
that, against the gravity-like energy 3, falls with it (the Goomba's 0.04 + 0.109 = 0.149 a frame, the trace's 0.1476). The hop never happened because the
status change did not set the situation: RunHold's descriptor is an air status (soSituationModuleImpl::notifyEventChangeStatus sets it), and on the floor its
loop's first step stopped every energy (66 07 -1). Now: the Goomba rises 5.53 in 18 ticks and holds on the floor after; the Primid's status 22 rises 20.4 in 33
(frontend_enemy `motions`). Left: the horizontal part (divergence brawl.enemy.jump-horizontal); the Mite's jumps are not traced.

## 25. Model scale, the 06 19 layout, the Spaak's cloud, the Bytan's copies (PB-M-SSELOOKS, 2026-12-09)

**The probe.** The adventure trace's enemy rows take three more switches (probes/dolphin brawl_probe.c adv_enemies): `BRAWL_PROBE_EMNODES=N` adds the drawn
model's first N node matrices as `nodes` ([x, y, z, and the lengths of the matrix's three columns]: the node's world scale; module slot 1's ScnMdl, +0xec);
`BRAWL_PROBE_EMHITS=1` adds the attack parts as the fighters' `hitboxes` (the enemy's soCollisionAttackModule sits in the fighters' slot); `BRAWL_PROBE_EMWEAPONS=1`
adds the enemies' weapons (wnem*) as `{task, class, pos}` rows (a weapon's modules through its StageObject's accesser, +0x60 / +0xD8). Recordings on the cache
drive (`PB-M-SSELOOKS/`): 060001 (Goomba), 030001 (stadium: scale, hits, weapons), 070001 (Pacci, Boobas, Teckin), 080101 (Goomba), with frames.

**Scale (audit C4).** Every node carries the kind's own value 3047 as its scale (claim brawl.enemy.model-scale). brawl_enemy_model_scale gives it; the frontend
scales the model's root by it, and the importer places the blows' bones at it (the offset along the bone unscaled, as the fighters'), and the weapons' spawn
places. TransN travel is not scaled. The Big Primid's value is the Primid's 1.4: its size stays open (brawl.enemy.big-scale).

**06 19 (audit C8).** Read off 155 traced attack parts (claim brawl.enemy.hitbox-event): 3 damage + 4 per D, 5 angle, 6 kbg + 7 per D, 8 set knockback + 9 per D,
10 base knockback + 11 per D (each truncated: brawl_enemy_hb_power, with the enemy's or the weapon's LA-Float 12), 12 size, 14 / 15 / 16 offset x / y / z. Left:
the importer does not follow a script's loops (the Rush, brawl.enemy.script-loops), the boomerang's first place (brawl.enemy.weapon-spawn-place).

**The Spaak's cloud (C7)** is billboard cards: the enemy draw now applies brawl_mdl_billboard (claim brawl.enemy.billboard). **The Bytan's copies (C6)**
fall and land: a gravity record (direction 35789) is taken by 66 0B on an energy that is off for a walker, and the brake word acts on every pushing energy.


## 26. The kinetic direction words, a Bytan level in the probe, the audit's small rows (PB-M-SSEFIX3, 2026-12-09)

**Reaching a level's enemies.** `--adventure-level` takes a step's id in hex; the file name prints each byte in decimal (step 179's 0x16000300 is 220003.pac,
step 193's 0x18000100 240001.pac), which is why the audit's 22000200, 14010100 ... were "not steps" (claim brawl.adv.probe-start). The level steps (index: id = file)
of the step table at 0x806F9E8C up to index 259: 3 010001, 10 030001, 13 030101, 26 040001, 29 040101, 31 040201, 39 050001, 45 050102, 51 060001, 57 070001,
64 080001, 66 080101, 67 080201, 68 080301, 76 090001, 78 090101, 80 090201, 88 100001, 90 100101, 91 100201, 93 100205, 105 120001, 120 140001, 122 140101,
131 160001, 133 160101, 138 160002, 140 160102, 142 160201, 144 160301, 152 180001, 154 180101, 165 200001, 176 220001, 179 220003, 180 220101, 193 240001,
196 240101, 203 250001, 212 260001, 218 270001, 220 270101, 222 270201, 234 280002, 236 280101, 238 280201, 240 280301, 247 290001, 249 300001, 256 310001,
259 310101 (a level's later rooms are other files, reached through its doors). The Bytan (kind 20) is placed by 090202, 140105, 140106, 220002, 220003, 240001,
260002, 330101, 370003, 400004, 410003 and five 42xxxx files (`brawltool GAME adventure FILE | grep 'kind 20 '`); of these 220003 and 240001 are steps. The
probe's player only jabs, so a new switch carries it: `BRAWL_PROBE_ADVWARP=F:X,Y[;X,Y..]` (with `BRAWL_PROBE_ADVWARP_SPEED`, 2 units a frame by default) moves
the fighters along those points in the air from the level's frame F, as the versus place command does, then lets them fall. A jump of hundreds of units in one
frame is undone by the game, and a carry faster than the camera dies in its blast zone. 220003's first room is an arena whose camera holds until its enemies
are beaten, so the Bytans past it are out of reach; 240001's four Bytans at (-570, -590) are reached in 2400 frames with
`BRAWL_PROBE_ADVWARP='300:-1150,40;-520,40;-520,-560;-540,-585' BRAWL_PROBE_ADVWARP_SPEED=0.8` (the points read off `brawltool GAME adventure 240001 --svg`;
the recording is on the cache drive, `PB-M-SSEFIX3/bytan_b.jsonl` and its frames). The four multiply (CopyBirth), the copies fall and land, and they leap at the
player (AttackJump, status 26), which the audit had never seen.

**The direction words (claim brawl.enemy.travel-gravity).** The Bytan copy's CopyBorn, the Goomba's hop and the Primid's jump fit one reading to 1e-4 a frame:
35790 is down (a gravity, its acceleration added to the fall), 35789 is the enemy's travel when the record is set (the energy takes the speed and direction of
the pushes, the carried walk and the fall so far, which stop, and brakes along that fixed direction to its floor). The engine had them the other way round
(35789 a gravity-like vertical acceleration, 35790 a brake on the pushes), which matched the steep jumps' vertical part only: the Bytan copy's CopyBorn now
follows the game's frame for frame (after a one-frame shift every status start has: ours runs a new status's energies on its first update, the game from the
next), its CopyFall keeps the travel's direction (-15.9 degrees) for its 0.01 brake, and the leap of its AttackJump goes along its aimed push instead of
straight up (its type 1 record on energy 5 was read as a 1.975 push at 90 degrees; a type 1 record is the motion's speed, divergence brawl.enemy.type1-rate).
Left: the AttackJump's aim (69 01 with its last argument set: the game's 0..45 degrees, ours 0..15, divergence brawl.enemy.attackjump-aim).

**The audit's small rows.**
- The Paratroopa's defeat: the kill blow (a jab at 0 hit points) launches it in its BulletMode (status 2) through the blast zone before its reaction ends, and the
  area-out status (4) ends it without the dying sound: what frontend_enemy accepts as the game's. Not compared to a game frame (no Paratroopa kill recorded).
- The Spaak's height: the game's Spaaks in 030001 keep at least 10 over the floor (median 19..27 by status: 5 22.2, 6 22.9, 7 19.2, 8 26.7, 9 18.9); ours from
  the debug spawn sit on the floor (0.6) in their statuses 6 and 8, before this pass and after. Not found: what holds it up (its own value words 25 / 26, 174 / 61,
  are set only for it among the kinds read). Its shots over a standing fighter were not looked at again.
- The Floow's curse: its status scripts carry `06 20 0A (4 0 3 14 0 -25 0 0 15 0)` (word 19 entries 26 / 30 / 31 / 32), not decoded; its CurseAttack's 06 19
  ring (sizes 17..25 around bone 5) runs.
- The Goomba's RunHold: the game draws 67.5 into LA-Float 2 at D 2.5 (`BRAWL_PROBE_EMVARS`, level 060001: the hold ends at 68 frames); the script's 65 09 reads
  IC-Basic 44003, the record {60, -5} (the next one, {50, 8}, is 44004), which m41:6724 makes 60 - 5 D = 47.5. The two archives (060001, 060002a) are byte-equal;
  where 67.5 comes from is open, and with it the level's search intervals (divergence brawl.enemy.search-interval-level): both look like per-placement values.

**Survey before / after** (every kind's debug spawn, two Marios, seed 7, 1200 ticks; `SM_ENEMY_POS=1` prints each enemy's place every tick): only the kinds
whose records use 35789 / 35790 in the statuses reached changed. The Bytan: before, 129 statuses dominated by JumpMove / its landing (19 / 20, 20 each) and never
above 19 units; after, it multiplies and leaps (AttackJump) and its flat leaps carry it and its copies off Final Destination's sides (x -233..135: the aim,
divergence brawl.enemy.attackjump-aim). The Mite: its jumps now rise to 43.6 (before 15.1): its JumpKick / JumpTackle brake along their travel and fall by the
0.0545 gravity; no level recorded holds a Mite, so this is the rule's reading, not a trace. The others' ranges and status counts are unchanged.

## 27. The next kinds: the Giant Goomba, the Hammer Bro, the R.O.B. Blasters (PB-M-SSENEW, 2026-12-09)

**What was not in** (kinds with a class in sora_enemy.rel and no name in `kBrawlEnemyNames`, by the game's own names, `adv_enemy_name_en.msbin` at each kind's
value 23019): walkers and hoppers Poppant 1, Cymul 5, Borboras 7, Giant Goomba 8, Bucculus 10, Armight 12, Roader 14, Ticken 17, Towtow 18, Hammer Bro 19, Puppit 22,
Shellpod 24, Shaydas 26, Bombed 27, Nagagog 29, Trowlon 30, Gamyga 36 / its base 47, Autolance 41, Armank 42, Glire 43; shooters and turrets Roturret 6, Buckot 9,
Greap 11, the R.O.B. Blasters 37 (on treads) / 38 (flying), the R.O.B. Launcher 39; bosses 46, 51..60. (The names show three earlier labels to be other enemies: kind 2
is the Feyesh, kind 3 the Jyk, kind 40 the R.O.B. Sentry, not the Pacci, the Jyakeel / Glunder and the Launcher.) Ported now, §7's order (Bowser's army, then the
R.O.B. Squad): the Giant Goomba, the Hammer Bro and both R.O.B. Blasters (`--pve-enemy brawl:giantgoomba,hammerbro,robblaster,robblasterair`; in the random pool).
The Launcher loads and fires but its missile is inert (divergence brawl.enemy.robohoming-missile).

**Traces.** The probe's step table is hex level ids whose bytes are the file name in decimal (claim brawl.adv.step-ids; the probe now prints the steps for an id that is
none). Level 140101 (`--adventure-level 0e010100`) and 280201 (`1c020100`) with the stick held right record R.O.B. Blasters of both kinds and Sentries
(`$SM_CACHE_DIR/PB-M-SSENEW/lv*.jsonl`, frames in `rec*`). No step level brought a Hammer Bro or a Giant Goomba on screen (080101 stops at a
breakable wall; 080201, 200001, 270001 tried).

**What the kinds needed** (each from its own scripts, as the earlier kinds):
- *Giant Goomba* (8): its start status (16, the walk; its 7 is the stomp's Collapses, which used to kill it at once); requirement 0x2740 (its eyes' target). It walks, notices
  in its unit 0 (100 x 40), stands in AttackRunStart, runs and hurts the fighter with its RunL's two hitboxes; 18 + 6 D hit points. Sounds / effects 28 of 28.
- *Hammer Bro* (19): a speed word 35790 is a draw between the record's floor and ceiling (claim brawl.enemy.speed-draw, m41:1b0c0: its jump 3.2 .. 4.5 up); a walker's
  rising push survives the change between air statuses (claim brawl.enemy.jump-carry: its Jump hands over to the Fall at once); a weapon's word 23 is its fall (claim
  brawl.enemy.weapon-gravity: the hammer arcs and lands). It waits, throws, jumps high and throws at the top; 6 + 0.9 D. Sounds / effects 13 of 15 (its Wait's 9275 at a frame its
  Wait never reaches, the Landing's 111B). Untraced (divergence brawl.enemy.hammerbro-untraced); the hammer's spin is not run (brawl.enemy.hammer-spin).
- *R.O.B. Blasters* (37 on treads, 38 flying): 10 0D, the article's rest number (claim brawl.enemy.article-rest: their shot record waits for no beam in flight), the
  flying one's start (6) and flight (no gravity), the shot procs' ends with the pack's entries 0..8 (claim brawl.enemy.shot-procs: the beam's erase smoke and 9590). Against
  the traces (`brawl_enemy_runs.py`): BeamAttack 39 (game 39), Turn 34 (34), the head statuses 24 (24), DistanceBeamStart / Hold / Shot 9 / 35 / 30 (game 9 / 35 / 30) once
  the end of a motion was seen in its last frame (claim brawl.enemy.motion-end, all kinds: one frame shorter). Sounds / effects 22 of 22 and 21 of 21. The game's frame of
  level 280201 (field 4680) and ours show the same model.

**Shared changes and their effect on the earlier kinds**: every motion-ended status is a frame shorter (traced); the Primid's jump starts 0 .. 0.2 faster (the draw); the
Bytan's copies keep their birth push into CopyFall (claim brawl.enemy.jump-carry's notes); the Primid family's and the Spaak's shots play their pack entries 3 / 6 where present.
frontend_enemy passes with every game's fighter. Sim change: an enemy's statuses, energies and weapons (no layout change: `BrawlEnemyWpn` is import data).

## 28. The motion's speed, the TransN curve, and the next kinds: the Ticken, the Autolance, the Roturret (PB-M-SSE-NEXT, 2026-12-09)

**Which kinds.** §7's order after the R.O.B. Squad is the originals family by family; of the walkers and shooters not in (§27's list) the ones with a game
recording already on the cache drive were taken first: the Ticken (17, level 070001, PB-M-SSELOOKS `lv07000100.jsonl`, four of them) and the Autolance (41,
level 220003, PB-M-SSEFIX3 `lv220003.jsonl`, six), then the Roturret (6, a turret that shoots: no recording, see below). `--pve-enemy brawl:ticken,autolance,roturret`;
all three are in the random pool. The Borboras (7, traced in 070001) runs its statuses as the game's (WindStart 25 / 27, Wind 183..229 / 3..250, WindEnd
40 / 40) but its wind (14 03, an area that pushes fighters) is not run, so it never threatens anyone: left out of the list. The R.O.B. Launcher's missile (39)
stays inert (divergence brawl.enemy.robohoming-missile).

**The motion's speed (claim brawl.enemy.motion-speed; divergence brawl.enemy.type1-rate closed).** A kinetic record of type 1 is the motion's speed. The
probe's traces show it on six kinds at once (the motion frame's step per game frame, by kind, status and motion; the traces are named in the claim's
source): the Ticken's Walk 0.55 and Tackle 0.675 (records 14 / 23 at D 2.5), the Autolance's Walk 0, 0.03, 0.06 .. 0.6 (record 19's acceleration to its
ceiling), the Bytan's AttackSquat 0.5 and AttackJump 1.975, the Primid's Punch 0.4925 rising 0.0145 a frame, the R.O.B. Launcher's run. Now the energy that
takes a type 1 record sets the motion's step (speed plus its per-D term, then its acceleration up to its ceiling); the walk's TransN travel and the motion's
threads go with it. Status runs against the traces moved toward the game's: the Bytan's 23 (9 -> 18, game 18) and 25 (40 -> 50, game 49..52), the R.O.B.
Launcher's run 10 (81 -> 140, game 115..188), the Goomba's 10 (61 -> 54, game 52). The Primid's Kick plays at its record 40 (0.2 rising to 1.1; no Kick is
recorded), so frontend_enemy's frame window for its events takes the slower step.

**The TransN curve (claim brawl.enemy.transn-curve).** A moving motion carried the enemy at its mean travel a frame; the game's Ticken stands through its
Tackle's 45-frame wind-up and then charges 38 units in 20 frames (trace, level 070001). The importer keeps each moving motion's TransN at every whole frame
(up to 192 frames) and the enemy moves by the curve between the frames the motion stepped. Every walker's stride now has its shape.

**Table 15 (claim brawl.enemy.table15).** The subactions' table 15 is a further effect thread (the Roturret's sights on bone 7, the Autolance's exhaust): it
runs on the spare script thread. The Roturret's presence audit went from 18 to 21 of 21.

**The kinds** (each from its own scripts; `SM_ENEMY_LOG=1` survey with two Marios, seed 7, and frontend_enemy's rows with each game's fighter):
- *Ticken* (17, Teckin): walks at 0.566 (D 3.3), notices, tackles (Tackle 13: wind-up, charge, its three 14 + 2.4 D blows from frame 49 to 93) and ends it at
  its motion's end; in the game its Tackles end against a wall (status 9, Crash) and last 162..172 frames, ours 147..153 on Final Destination (the debug arena
  has no wall: it runs off the edge or into the fighter). Ours also takes its JumpFly attack (14..16) at a fighter above it, which the traced level never
  showed. Its defeat is its BulletMode flight (17 / 18) and then status 5 (65 00 at once, no burst). 20.5 hit points at the trace's tier. Sounds / effects 23 of 23.
- *Autolance* (41, Cataguard): walks (0 rising to 0.6), rolls at a fighter it finds (Move2 15), thrusts (Attack1 16, AttackHi 17), and Launching (18..20). In the
  traced level it walked 170 frames from its start and launched 6 times; in the debug arena its target is always near, so it walks a few frames before
  Move2. Its LaunchingEnd's weapon is not made (divergence brawl.enemy.autolance-launch). Sounds / effects 32 of 33 (its dying status ends at once: the
  Damage subaction's 0A 05 9486 on that frame is not reached).
- *Roturret* (6, Deathpod): starts in its Float (4) and holds its place (its statuses are air ones; claim brawl.enemy.roturret-start), locks on (6, 7: 74 ticks),
  fires its four shots in Rapid (8: 33 ticks at its record 19's 2.495) and RapidEnd (10). Its shots fly along its facing, not along its turned barrels
  (divergence brawl.enemy.roturret-aim). Sounds / effects 21 of 21.

**Recordings.** Level 040201 (step 31, `--adventure-level 04020100`) starts the player in a closed room at (-1610, 857), far from its Roturret at (150, -10);
the stick held right does not leave it and `BRAWL_PROBE_ADVWARP` along (-900, 700), (-300, 200) did not move the player (walls in between). Level 220001
(step 176) left the player at (-500, 1500). Their traces are on the cache drive (`PB-M-SSE-NEXT/lv040201*.jsonl`, `lv220001.jsonl`: Galthunders only).

**Sounds** (rendered, never played: `audio_brawl_enemy_render --events AUDIT` now takes the newer kinds): `PB-M-SSE-NEXT/wav/run_k17.wav`, `run_k41.wav`,
`run_k6.wav` on the cache drive.

**Shared changes and the earlier kinds.** The motion speed and the TransN curve change every walker that has a type 1 record or a moving motion (the Primid
family, the Goomba, the Bytan, the Giant Goomba, the R.O.B. Launcher): their paces and frame-timed events follow their records. frontend_enemy passes with
each game's fighter (its jump rig holds off the Primid's air attack, its bullet rig holds the second Primid where the first comes down). Sim change: an
enemy's motion timing and travel (BrawlEnemy grew inside Entity.game_ext; no World or snapshot size changed); the data (BrawlEnemySub) grew with the TransN curve.

## 29. The Buckot, the Armight, the Roader, the Trowlon; the per-D kinetic terms; the Generators (PB-M-SSE-NEXT2, 2026-12-10)

**Which kinds.** The next walkers and shooters not in (§27's list) were taken by the recordings that hold them: the Buckot (9, Botron: three traced levels,
240001 from PB-M-SSEFIX3's `bytan_b.jsonl` and two new ones, 090001 and 100205), the Armight (12, Siralamos: level 220003, PB-M-SSEFIX3's `lv220003.jsonl`, ten
of them), the Trowlon (30, Faulong: level 240001, four) and the Roader (14, Roada: level 100205, one, killed after 230 frames). `--pve-enemy
brawl:buckot,armight,roader,trowlon`; all four are in the random pool. New recordings (cache drive, `PB-M-SSE-NEXT2/lv*.jsonl`, frames in `rec*`): 100205
(step 93, `0a020500`, stick right: two Buckots, a Roader), 090001 (step 76, `09000100`: two Buckots), 290001 (step 247: its Roaders are past the probe's reach) and
050102 (step 45: its Poppants and Towtow too). The Poppant, the Towtow and the others of §27's list still have no recording.

**What the kinds needed** (each from its own scripts; `SM_ENEMY_LOG=1` survey with two Marios, seed 7; `tools/brawl_enemy_runs.py` against the traces):
- *Start statuses and heights* (claim brawl.enemy.start-status; `brawl_enemy_air_height`): the Buckot starts in 4 (Float), the Armight in 4 (ScreenIn, 119
  frames, then its Float), the Trowlon in 5 (its patrol flight), each the traces' first status; they used to start in 7, where the Trowlon waited for ever
  (its TurnAir's motion-end record is off) and the Armight flew off. The debug spawn makes them at their traced height over the fighter's floor: the Buckot 35,
  the Armight 8, the Trowlon 90.
- *Buckot*: hovers over its target and attacks from there: its Fly aims 32 over the target (IC 4000) and brakes once its target's x less IC-Basic 3 is within
  8. IC-Basic 3 / 4 read as floats are the enemy's place (claim brawl.enemy.ic-pos, lifted); they read 0 before, so it flew at x = 0. Runs against the traces:
  TurnAir 29 (game 29), AttackStart 29 (29), Attack 37..48 (33..48), AttackEnd 29 (29). Its weapons' end effect (pack entry 0) is not played (divergence
  brawl.enemy.buckot-weapons). 16 of 17 sounds / effects.
- *Armight*: ScreenIn 120 (game 119), TurnAir 44 (44 / 88), Fly 2..75 (8..117), SwordAttack 124 (124..133), RollingFly 59 (59). It rarely takes its Shoots:
  the trace's are with the fighter level with it, which a 4 x 14 fighter box never puts in its search area 10 (divergence brawl.enemy.armight-shoots).
  18 of 18 sounds / effects.
- *Roader*: its blows are in a subroutine of each subaction's main script, which the importer did not follow (claim brawl.enemy.subroutine-blows): it ran over
  the fighter unhurt. Now its Move and AttackMove hurt (3 / 8 + 2.4 D). Its AccelTurnHiStart turns the wheel round when its brake has stopped it: requirement
  0x2727, an energy at speed 0 (claim brawl.enemy.energy-stopped, lifted). It rolls back and forth over a fighter (its record 22 turns it once the fighter is
  behind it within its unit 1). Its subaction scripts also call a box with no damage (and so do the Giant Goomba's, the Bytan's and the Big Primid's): left out
  (divergence brawl.enemy.zero-blows). 33 of 33.
- *Trowlon*: cruises, dives at a fighter under it (unit 0: 3..133 below), skims, hits it and rises again. The trace's rise fitted only with the records' per-D
  terms: a type 0 kinetic record takes them too (claim brawl.enemy.kinetic-per-d: 0.1461 on its first frame, 0.0205 a frame more, to 1.92 at D 3.3, as the
  game). Its dive ends on the floor itself, the game's 25 over it (divergence brawl.enemy.trowlon-dive). 14 of 15 (the damage loops' bound 8832, as the other
  fliers).

**Shared changes and the earlier kinds.** The per-D terms of type 0 records change every kind whose records carry one (most brakes and pushes: their decay and
ceilings grow with D); IC-Basic 3 / 4 change the Spaak's aim (its height in the debug arena did not change); a subroutine's damaging blows are now imported for
any kind (only the Roader's subactions and the Buckot's weapon activations hold one). frontend_enemy passes with each game's fighter; its Roader rows hold the
Roader in its Wait for the jab and defeat checks (it drives at once and keeps a fighter with a short jab in hitstun).

**The Generators (claim brawl.adv.enemy-creator).** The dark boxes that release enemies are GENC records (grAdventureEnemyCreator, 25 in 13 level files), read
from the lift of their class (m40:35acc .. 36a68 on an image with sora_adv_stage.rel and sora_enemy.rel laid over a match dump). A Generator does not name a
kind: it holds a trigger (+0xA0) that it sets while its box (its place +-50) meets the camera and clears when it leaves or breaks, and the GEG1 generators on that
trigger spawn at its place (+0x70 / +0x74 from it): what (their kind), how many (+0x66 at once), when (the first after +0x4C frames, each defeated one refilled
after +0x58 frames with chance +0x5C). It plays its sound / effect 0 as each enemy appears. A hit takes its damage off its hit points (+0x90); at 0 it breaks,
clears the spawn trigger and sets +0x9C (a door or a camera lock waits on it). Every disc record's +0x90 is 0: the first hit breaks it (read, untraced: none of
the 13 files is an sqAdventure step, so the probe cannot start one). `brawltool GAME adventure LEVEL` now prints each Generator with the generators it drives
(390001: Boom Primids two at a time refilled 90 frames after a defeat, Primids, a Borboras, Fire and Metal Primids two at a time refilled after 300). Not built:
the PvE mode has no level triggers yet (§11.1 item 3); with them a Generator is a hittable object that switches its GEG1s on and off.

**Sounds** (rendered, never played): `PB-M-SSE-NEXT2/wav/run_k9.wav`, `run_k12.wav`, `run_k14.wav`, `run_k30.wav` on the cache drive.

Sim change: the enemies' kinetic records, IC-Basic 3 / 4, requirement 0x2727 and the imported blows (no World, snapshot or BrawlEnemy layout change).

## 30. The Subspace Army: the PvE mode as a theme (PB-SSE-MODE, 2026-12-17)

Picking the "Subspace Army" theme (night, a room with Brawl) and starting a match plays this mode: theme.toml `game_mode = "subspace"` is `THEME_MODE_PVE` (SessionTheme.mode,
synced with the content), `party_pve` copies it into `MatchDesc.pve`, the match start into `MatchRules.pve`. The theme sets the stage `brawl:final` (Final Destination: flat, wide,
no hazards, the stage the debug spawn is run on; `melee:last`, `ultimate:end`, `sm4sh:endf` as fallbacks) so the stage select is skipped. Fighters may be of any game; the enemies are Brawl's.

**Hook.** `sim_step` / `sim_step_pads` call `pve_step` after the tick's step (sm_sim.c): while `rules.pve` is set and the countdown is over, Brawl's `GameModule.pve_step`
(`brawl_pve_step`, brawl_art_enemy.c) runs. Its state is `BrawlWorld` (pve_phase / wave / left / spawned / waves_cleared / at), so snapshots, rollback and every peer have it.
The match's assets hold the pool's enemy data through `fsession_key_enemies` (MatchKey.enemies: `--pve-enemy`'s list, else `brawl_pve_pool` when `MatchDesc.pve`); peers whose
Brawl files differ refuse to play by the assets hash, as for any match.

**Waves.** 150 ticks of play, then wave 1; a wave has `2 + 2 wave` enemies (16 from wave 8), one made every 40 ticks while fewer than `3 + wave/2 + players` (at most 8) are
alive, each on the floor 60..92 units from the players' centre, on a side drawn from the seed; once all are made and all are down (or 3600 ticks after the last came) there are
150 ticks of break, then the next wave. A kind is `ben_draw(match seed, wave, enemy number)` over the tiers open for the wave: waves 1-2 tier 0, 3-4 tiers 0-1, 5+ all three.
Hit points tier up with the waves (`BEN_DEF_TIER + (wave-1)/2`, at most +4). Nothing draws from a World stream: a rollback re-makes the same wave.

| tier | kinds |
|---|---|
| 0 | Goomba, Primid, Mite, Pacci |
| 1 | Paratroopa, Killer, Fire Primid, Scope Primid, Boom Primid, Spaak, Ticken |
| 2 | Metal Primid, Big Primid, Hammer Bro, Roturret, Buckot, Giant Goomba, Roader, Floow |

Left out (audit, §22 / subspace_audit.md): the Jyakeel (takes no damage), the Bytan (copies never land), the Sword Primid (its blade falls short), the R.O.B.s, the Auroros, the
Autolance, the Armight, the Trowlon (untraced, or fly off the view). Bosses are not in.

**End.** Stocks as usual; the players are one side: the match is decided when every player is out (`game_decided`, like the boss fight's loss), the winner screen is the usual
one. Players still hit each other (no team rule yet). The enemy panel (§21) shows by itself (it draws when the match holds enemy data). Not done: a score or "wave N" on the
results and the HUD (`brawl_pve_wave` reads the wave and the cleared count for it).

Test: `frontend_enemy`'s `waves` row (SM_ENEMY_ONLY_WAVES=1): enemies in play within 400 ticks (wave 1, kinds from the pool), two fresh runs agree, with every enemy defeated
the waves advance (wave 2 by tick 900, wave 3+ by 2400, never over the cap), a restore-and-resim across the spawns is byte-identical; `frontend_party` checks the theme's mode.

## 31. The enemies with any fighter, every enemy's effect file, the pool's next kinds (R9-SSE-ENEMIES, 2026-12-20)

**Sounds and effects whatever the fighters' and the stage's games** (the player's report: fighting the enemies with a non-Brawl fighter or on a non-Brawl stage, no
enemy sound or effect). research/crossgame.md §2.13's rule (the game that owns the thing making the sound plays it; an article is its game's entity) covers them: an
enemy is a Brawl entity. The rule held in the sim's events, but the app built Brawl's sound adapter only for a Brawl fighter or stage and Brawl's effect adapter only for a
Brawl fighter, so with an Ultimate and an SSB64 Mario on Final Destination every enemy effect was dropped, and on Ultimate's Battlefield every enemy sound too.
`fsession_has_enemies` (the debug list, the Subspace Army's pool, the Tabuu fight) now asks for both (app/audio.c game_setup, app/effects.c build_match / build_brawl).
Checked headless (rendered WAVs, never played; `--pve-enemy brawl:boomprimid --demo-pve`): Ultimate + SSB64 Mario on Battlefield, enemy sounds 1 -> 19 events and Brawl
effects none -> 5 started; on FD, 0 -> 20 effects (the sound adapter was there through the stage).

**Every enemy's effect file** (claim brawl.enemy.effect-banks). Graphic file numbers 0x7D (ef_kuribo) .. 0xC4 (ef_falconflyer) are the enemies' own files, one per enemy in
the game's resource order (engine/games/brawl/brawl_fx_banks.h; the names checked against every file in effect/enemy/ and against the EFLS names the scripts' ids reach).
Only 0xB2 (the Primid's) and 0xC1 (Tabuu's) were mapped: the Floow's (0x97), the R.O.B.s' thrusters and beams (0xB7), the Roturret's (0xA2), the Spaak's (0xA4), the
Bytan's (0x8D), the Trowlon's (0xA1), the Roader's exhaust (0x90), Bullet Bill's (0x80), the Jyk's (0x9A) and the Paratroopa's (0x7E) were dropped ("N not played" in
the app's effect stats: 4..6 per 300 ticks of a R.O.B., the Floow, the Roturret; now 0 for every named kind). Survey (every named kind, Ultimate + SSB64 Mario on FD,
1200 ticks, SM_FXLIFE_LOG / SM_SFX_LOG): every kind's effects start, none unplayed; every sound asked for resolves.

**The kinds left out of the pool (§30)**, each against a Dolphin trace (the earlier ones on the cache drive, two new: R9-SSE-ENEMIES/lv090201.jsonl, the Auroros, step 80,
stick right; lv100205h.jsonl, the Sword Primid with its attack parts, `BRAWL_PROBE_EMHITS=1`):
- *Sword Primid* (35): its blade was short because a subaction that puts the same hitbox ids up again (SwordAttackF: ids 0..2 at frame 13, again at 15) kept the
  first set (claim brawl.enemy.hitbox-replace). The game's parts at motion frame 16.5 are 19.5 / 26 / 31 ahead, ours were 7 / 14 / 19, now 16 / 23 / 28.
  frontend_enemy's standing fighter: hurt NO -> yes. **In the pool (tier 1).**
- *R.O.B. Blaster* (37, 38), *R.O.B. Sentry* (40), *Autolance* (41), *Armight* (12): their status runs agree with the traces (levels 280201 / 220003: the Blasters'
  BeamAttack 39 / 39, Turn 34 / 34; the Sentry's 1 / 3 / 15 statuses 8..29 / 28..30 / 11..59, ours 2..29 / 20..21 / 49; the Autolance's 16 / 18 / 19 / 20: 44 / 15 / 81..92 / 29, ours
  44 / 15 / 83 / 29; the Armight's ScreenIn, TurnAir, SwordAttack 120 / 44 / 124, game 119 / 44 / 124..133), they hurt and they can be beaten. **In the pool: the Sentry
  tier 1, the others tier 2.** Left: the Autolance's launch weapon, the Armight's Shoots (divergences brawl.enemy.autolance-launch, armight-shoots).
- *Jyk* (kind 3, named "jyakeel" in the engine; §27: the Jyakeel is another kind): takes no damage, as the game's (an invincible path creature): out, since a wave
  would not clear.
- *Bytan* (20): its copies land since §26; its AttackJump's flat aim (divergence brawl.enemy.attackjump-aim) leaps it and its copies off FD's sides (survey: x -203..239,
  most end in the blast zone). Out until the aim is read.
- *R.O.B. Launcher* (39): its missile is inert (divergence brawl.enemy.robohoming-missile). Out.
- *Auroros* (4): the trace (level 090201) shows it floating 40 over the floor it dives into: our spawn put it on the floor (fixed, brawl_enemy_air_height); its
  AttackStart / AttackLoop / PierceStart / PierceLoop / PierceEnd now run 34 / 6 / 59 / 87 / 44 (game 34 / 7..8 / 59 / 87..137 / 44). After the pierce the game goes
  Float -> 6 (34 frames) -> Float, rising from the floor to 47 in 140 frames, and dives again; ours stays in Float on the floor: its Float's 66 0B 4 21 (the rise) is
  ignored because energy 4 is off (the 66 07 -1 of PierceStart stopped it, and 66 0B leaves an off energy off, m41:17614). What keeps or turns energy 4 on in the
  game is not read. Out.
- *Trowlon* (30): the game's dive ends 25 over the floor and its ShiftFlyHigh (15) lasts 3 frames before record 21 (CheckToFall) takes it to 16 and ShiftFlyUp (13),
  in which it leaves (level 240001). Ours dives to the floor itself (divergence brawl.enemy.trowlon-dive), so ToFall never fires; record 18 (its blow hit) takes it
  to 17, where it hovers at 90 for the rest of the run, out of reach. Out until its ground shape is read.

**The HUD.** In the waves mode (MatchRules.pve SM_PVE_WAVES) the HUD shows WAVE N / CLEARED K / ENEMIES L at the top (app/hud.c draw_pve, from brawl_pve_wave). Not done:
the wave and the cleared count on the results screen.

**Seen, not fixed.** The Mite (16, tier 0) is drawn as the debug skeleton in every run (its model loads, "0.0 MB"): it was so on release too.

Sim change: the enemies' hitbox in force (every kind whose subaction puts an id up twice), the Auroros's spawn height, the pool (which kinds a wave draws). No World,
snapshot or wire layout change.

## 32. The camera, the stage, the victory screen (SSE-CAM, 2026-12-22)

The Subspace Army plays on Brawl's Final Destination for every roster (§30's `stage_alt` fallbacks are no longer used: a Melee-only roster went to
Melee's Final Destination); the enemies near the players are subjects of the game camera (70 across / 60 up or down of a player, kept 25 further,
at most four); their hits and KOs are moments of the night victory screens and the wire close-up draws them as wires. The rules and where they
live: FRONTEND.md "The Subspace Army and the Tabuu fight: camera, stage, victory screen". Presentation only, no sim change.
