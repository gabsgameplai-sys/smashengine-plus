# Smash 4 weapons' own sound and effect scripts: the census (PB-S4-WPNFX, 2026-11-29)

What each weapon's `script/animcmd/weapon/<w>/{sound,effect}.bin` does in the sim: `tools/sm4/s4wpncensus.py --sweep` (the `sm4shsim_fx` build, `--fx-out` / `--sfx-out`) over the recorded
scenarios (`tests/sm4sh/{sp,nrm,hits,pk}_*`, `smoke/`) and a generated roster sweep (every fighter's neutral / side / up / down special on the ground and in the air, a held neutral and down
special, jab, forward tilt, three smashes, five aerials, grab: `sw_<fighter>_<move>` on the match flow of `hits/hits_jab.jsonl`, 720 ticks, Final Destination, one standing Fox). Commands are
counted in the weapon's scripts (all motions): sound = Sound_Effect, PLAY_SE_REMAIN, Transient_Sound_Effect, unk_5FC8FA49, PLAY_SE_NO_3D; effect = Graphic_Effect*, External_Graphic*, EFFECT_*,
Terminate_Graphic_Effect. "Sound plays" and "requests" are what the sim emitted over all runs (a play may be one weapon's many spawns). Requests before (approximate: the larger of two partial runs of the earlier build) = the effect layer as PB-S4-FX1 left it
(a weapon's effect script keyed by motion 0 of its motion table; the effects of a simple weapon's flight motion were never reached); sounds before = 0 for every weapon.

## Summary

- Weapon folders with a script file: 226; with a sound command: 137; with an effect command: 180.
- Made by the sim in some run: 82 (of them with sound commands: 47, playing: 34; with effect commands: 54, requesting after: 38, before: 32).
- Sound plays by weapons: 0 before, 482 after. Effect requests by weapons: 964 before, 1555 after (the rest of the change is the Terminate_Graphic_Effect requests, which end effects).
- Made, with sound commands, but no play in any run (13): captain/bluefalcon, diddy/peanuts, lucario/auraball, murabito/house, pikmin/blue, pikmin/dolfin, pikmin/violet, pikmin/white, pikmin/yellow, szerosuit/gunship, wario/wariobike, wiifit/sunbullet, zelda/dein.
- Made, with effect commands, but no request (16): diddy/peanuts, duckhunt/can, falco/blaster_bullet, fox/blaster_bullet, kamui/waterdragon, mariod/drcapsule, murabito/flowerpot, murabito/house, pacman/esa, pikmin/blue, pikmin/violet, pikmin/white, pikmin/yellow, rockman/rockmanx, sonic/gimmickjump, toonlink/bowarrow.
- Not made by the sim in any run: 144 folders (90 with a sound command, 126 with an effect command): Final Smash and landmaster articles, the entrance-less props, most
  specials the approximate MSC does not make (Samus's missiles and bombs, Sheik's needles, PK Thunder / Flash, Palutena's, Robin's tomes, Mii Gunner's, Villager's ...), the Pikmin's
  generic "pikmin" folder (the colour folders stand for it) and effects-only helpers (Bayonetta's hair / Gomorrah, Shulk's, Ness's yoyo head). They have no sound or effect at all.

## Why a made weapon is silent or without requests

- the motion the sound or effect lives in is never entered by the sim: a simple weapon (no MSC) has only its flight phase, so hit / vanish / bounce motions' scripts do not run (the
  motion hashes of 7 common phases were not found by name; claim sm4sh.weapon.fly-motion). Pikmin colours other than the lead: their motions (walk, wait, latch) have no sound or the
  sim enters few of them in these runs.
- the weapon's effects are asked by its status code (EffectModule, sys 0x1C: unbound for every fighter and weapon): Fox's and Falco's blaster tracer, Samus's charge shot, Mewtwo's Disable,
  Pac-Man's bonus fruit, the Mii Swordsman's tornado, Gekkouga's shuriken.
- requests that name a model-only entry (the common table's model effects, `sm4sh.fx.partial`) or none: counted as requests, not drawn.

## Table

| weapon | sound cmds | sound plays | effect cmds | requests before | requests after | note |
|---|---:|---:|---:|---:|---:|---|
| bayonetta/bat | 4 | - | 16 | - | - | not made by the sim in any run |
| bayonetta/gomorrah | 0 | - | 7 | - | - | not made by the sim in any run |
| bayonetta/hair | 0 | - | 15 | - | - | not made by the sim in any run |
| bayonetta/specialn_bullet | 0 | 0 | 2 | 20 | 20 |  |
| bayonetta/wickedweavearm | 4 | - | 22 | - | - | not made by the sim in any run |
| bayonetta/wickedweaveleg | 3 | - | 12 | - | - | not made by the sim in any run |
| captain/bluefalcon | 2 | 0 | 49 | 189 | 210 | sound script runs in a motion the sim never enters (hit / vanish phase); 21 requests are model-only / no entry |
| cloud/wave | 6 | 6 | 10 | 60 | 60 |  |
| dedede/bomb | 0 | - | 6 | - | - | not made by the sim in any run |
| dedede/gordo | 0 | 0 | 13 | 12 | 16 |  |
| dedede/jethammer | 0 | - | 48 | - | - | not made by the sim in any run |
| dedede/shrine | 0 | 0 | 0 | 0 | 0 |  |
| dedede/star | 0 | 0 | 3 | 4 | 8 | 8 requests are model-only / no entry |
| dedede/starmissile | 0 | - | 3 | - | - | not made by the sim in any run |
| diddy/barreljet | 9 | - | 9 | - | - | not made by the sim in any run |
| diddy/dkbarrel | 0 | 0 | 0 | 0 | 0 |  |
| diddy/explosion | 0 | - | 1 | - | - | not made by the sim in any run |
| diddy/peanuts | 1 | 0 | 1 | 0 | 0 | sound script runs in a motion the sim never enters (hit / vanish phase); effect script in a motion the sim never enters, or only commands the layer does not read |
| donkey/dkbarrel | 0 | 0 | 0 | 0 | 0 |  |
| donkey/soundeffect | 0 | - | 2 | - | - | not made by the sim in any run |
| duckhunt/can | 0 | 0 | 3 | 0 | 0 | effect script in a motion the sim never enters, or only commands the layer does not read |
| duckhunt/clay | 8 | 12 | 3 | 0 | 6 |  |
| duckhunt/duck | 0 | 0 | 0 | 0 | 0 |  |
| duckhunt/finalenemy | 0 | - | 9 | - | - | not made by the sim in any run |
| duckhunt/finalgunman | 0 | - | 25 | - | - | not made by the sim in any run |
| duckhunt/gunman | 60 | - | 60 | - | - | not made by the sim in any run |
| falco/arwing | 0 | 0 | 2 | 21 | 21 |  |
| falco/blaster_bullet | 5 | 6 | 3 | 0 | 0 | effect script in a motion the sim never enters, or only commands the layer does not read |
| falco/illusion | 0 | - | 9 | - | - | not made by the sim in any run |
| falco/landmaster | 12 | - | 105 | - | - | not made by the sim in any run |
| falco/landmaster_shell | 0 | - | 1 | - | - | not made by the sim in any run |
| fox/arwing | 0 | - | 2 | - | - | not made by the sim in any run |
| fox/blaster_bullet | 3 | 41 | 4 | 0 | 0 | effect script in a motion the sim never enters, or only commands the layer does not read |
| fox/illusion | 0 | - | 6 | - | - | not made by the sim in any run |
| fox/landmaster | 12 | - | 105 | - | - | not made by the sim in any run |
| fox/landmaster_shell | 0 | - | 1 | - | - | not made by the sim in any run |
| gamewatch/food | 12 | - | 0 | - | - | not made by the sim in any run |
| gamewatch/octopus | 3 | - | 0 | - | - | not made by the sim in any run |
| ganon/beast | 3 | - | 15 | - | - | not made by the sim in any run |
| gekkouga/bunshin | 0 | - | 41 | - | - | not made by the sim in any run |
| gekkouga/monsterball | 0 | 0 | 0 | 0 | 0 |  |
| gekkouga/shuriken | 10 | 4 | 0 | 0 | 0 |  |
| gekkouga/water | 0 | 0 | 9 | 12 | 20 |  |
| ike/sword | 0 | - | 15 | - | - | not made by the sim in any run |
| kamui/dragonhand | 0 | 0 | 0 | 0 | 0 |  |
| kamui/ryusensya | 3 | 7 | 0 | 0 | 0 |  |
| kamui/spearhand | 0 | 0 | 0 | 0 | 0 |  |
| kamui/waterdragon | 0 | 0 | 6 | 0 | 0 | effect script in a motion the sim never enters, or only commands the layer does not read |
| kamui/waterstream | 0 | - | 8 | - | - | not made by the sim in any run |
| kirby/finalcutter | 0 | 0 | 3 | 2 | 2 |  |
| kirby/rosettaticomissile | 3 | - | 4 | - | - | not made by the sim in any run |
| kirby/stone | 0 | - | 3 | - | - | not made by the sim in any run |
| kirby/ultrasword | 0 | - | 3 | - | - | not made by the sim in any run |
| kirby/warpstar | 0 | 0 | 0 | 0 | 0 |  |
| koopa/breath | 5 | - | 0 | - | - | not made by the sim in any run |
| koopag/breath | 0 | - | 1 | - | - | not made by the sim in any run |
| koopajr/batten | 2 | - | 0 | - | - | not made by the sim in any run |
| koopajr/cannonball | 23 | - | 2 | - | - | not made by the sim in any run |
| koopajr/kart | 72 | - | 58 | - | - | not made by the sim in any run |
| koopajr/remainclown | 5 | - | 16 | - | - | not made by the sim in any run |
| koopajr/shadowmario | 4 | - | 0 | - | - | not made by the sim in any run |
| link/boomerang | 7 | 8 | 24 | 0 | 87 | 22 requests are model-only / no entry |
| link/bowarrow | 6 | 12 | 12 | 0 | 12 |  |
| link/navy | 0 | - | 1 | - | - | not made by the sim in any run |
| littlemac/throwsweat | 0 | 0 | 0 | 0 | 0 |  |
| lizardon/breath | 4 | - | 4 | - | - | not made by the sim in any run |
| lizardon/daimonji | 2 | - | 3 | - | - | not made by the sim in any run |
| lizardon/explosion | 0 | - | 2 | - | - | not made by the sim in any run |
| lizardon/lizardonm | 9 | - | 3 | - | - | not made by the sim in any run |
| lizardon/monsterball | 0 | 0 | 0 | 0 | 0 |  |
| lizardon/rock | 3 | - | 0 | - | - | not made by the sim in any run |
| lucario/auraball | 36 | 0 | 6 | 0 | 10 | sound script runs in a motion the sim never enters (hit / vanish phase) |
| lucario/qigong | 0 | - | 3 | - | - | not made by the sim in any run |
| lucariom/auraball | 36 | - | 6 | - | - | not made by the sim in any run |
| lucariom/qigong | 0 | - | 3 | - | - | not made by the sim in any run |
| lucas/doseitable | 0 | 0 | 18 | 189 | 189 |  |
| lucas/pkfire | 3 | 4 | 2 | 2 | 2 |  |
| lucas/pkfreeze | 5 | - | 0 | - | - | not made by the sim in any run |
| lucas/pkstarstorm | 0 | - | 1 | - | - | not made by the sim in any run |
| lucas/pkthunder | 1 | - | 1 | - | - | not made by the sim in any run |
| lucina/mask | 0 | 0 | 0 | 0 | 0 |  |
| luigi/dokan | 0 | 0 | 0 | 0 | 0 |  |
| luigi/fireball | 8 | 12 | 8 | 6 | 6 |  |
| luigi/obakyumu | 0 | - | 20 | - | - | not made by the sim in any run |
| mario/dokan | 0 | 0 | 0 | 0 | 0 |  |
| mario/fireball | 5 | 7 | 8 | 4 | 7 |  |
| mario/hugeflame | 0 | - | 1 | - | - | not made by the sim in any run |
| mario/pump | 0 | - | 15 | - | - | not made by the sim in any run |
| mario/pumpwater | 4 | - | 9 | - | - | not made by the sim in any run |
| mariod/capsuleblock | 0 | 0 | 0 | 0 | 0 |  |
| mariod/drcapsule | 4 | 7 | 3 | 0 | 0 | effect script in a motion the sim never enters, or only commands the layer does not read |
| metaknight/mantle | 0 | 0 | 0 | 0 | 0 |  |
| mewtwo/bindball | 1 | 22 | 0 | 0 | 0 |  |
| mewtwo/mewtwom | 1 | - | 4 | - | - | not made by the sim in any run |
| mewtwo/psychobreak | 3 | - | 3 | - | - | not made by the sim in any run |
| mewtwo/search | 1 | - | 1 | - | - | not made by the sim in any run |
| mewtwo/shadowball | 3 | 10 | 4 | 0 | 10 |  |
| miienemyg/attackairf_bullet | 1 | - | 1 | - | - | not made by the sim in any run |
| miifighter/ironball | 0 | - | 1 | - | - | not made by the sim in any run |
| miigunner/attackairf_bullet | 1 | - | 1 | - | - | not made by the sim in any run |
| miigunner/bottomshoot | 1 | - | 0 | - | - | not made by the sim in any run |
| miigunner/flamepillar | 2 | - | 2 | - | - | not made by the sim in any run |
| miigunner/fullthrottle | 0 | - | 11 | - | - | not made by the sim in any run |
| miigunner/grenadelauncher | 1 | - | 2 | - | - | not made by the sim in any run |
| miigunner/groundbomb | 1 | - | 1 | - | - | not made by the sim in any run |
| miigunner/gunnercharge | 4 | - | 0 | - | - | not made by the sim in any run |
| miigunner/laser | 1 | - | 3 | - | - | not made by the sim in any run |
| miigunner/miimissile | 3 | - | 2 | - | - | not made by the sim in any run |
| miigunner/rapidshot_bullet | 1 | - | 0 | - | - | not made by the sim in any run |
| miigunner/stealthbomb | 1 | - | 2 | - | - | not made by the sim in any run |
| miigunner/stealthbomb_s | 3 | - | 1 | - | - | not made by the sim in any run |
| miigunner/supermissile | 3 | - | 3 | - | - | not made by the sim in any run |
| miiswordsman/chakram | 6 | - | 0 | - | - | not made by the sim in any run |
| miiswordsman/lightshuriken | 1 | - | 0 | - | - | not made by the sim in any run |
| miiswordsman/tornadoshot | 2 | 12 | 0 | 0 | 0 |  |
| murabito/balloon | 4 | - | 3 | - | - | not made by the sim in any run |
| murabito/bowlingball | 1 | - | 1 | - | - | not made by the sim in any run |
| murabito/clayrocket | 16 | - | 23 | - | - | not made by the sim in any run |
| murabito/firework | 1 | - | 0 | - | - | not made by the sim in any run |
| murabito/flowerpot | 2 | 16 | 3 | 0 | 0 | effect script in a motion the sim never enters, or only commands the layer does not read |
| murabito/house | 3 | 0 | 4 | 0 | 0 | sound script runs in a motion the sim never enters (hit / vanish phase); effect script in a motion the sim never enters, or only commands the layer does not read |
| murabito/sprinkling_water | 1 | - | 3 | - | - | not made by the sim in any run |
| murabito/timmy | 0 | - | 4 | - | - | not made by the sim in any run |
| murabito/tommy | 0 | - | 4 | - | - | not made by the sim in any run |
| murabito/tomnook | 4 | - | 6 | - | - | not made by the sim in any run |
| murabito/tree | 12 | - | 19 | - | - | not made by the sim in any run |
| ness/pkfire | 9 | 4 | 8 | 2 | 2 |  |
| ness/pkflash | 12 | - | 2 | - | - | not made by the sim in any run |
| ness/pkstarstorm | 0 | - | 1 | - | - | not made by the sim in any run |
| ness/pkthunder | 3 | - | 4 | - | - | not made by the sim in any run |
| ness/yoyohead | 0 | - | 6 | - | - | not made by the sim in any run |
| pacman/bigpacman | 1 | 55 | 0 | 0 | 0 |  |
| pacman/esa | 0 | 0 | 1 | 0 | 0 | effect script in a motion the sim never enters, or only commands the layer does not read |
| pacman/firehydrant | 5 | - | 10 | - | - | not made by the sim in any run |
| pacman/firehydrantwater | 6 | - | 2 | - | - | not made by the sim in any run |
| pacman/trampoline | 3 | - | 3 | - | - | not made by the sim in any run |
| palutena/autoaimbullet | 2 | - | 1 | - | - | not made by the sim in any run |
| palutena/autoreticle | 1 | - | 1 | - | - | not made by the sim in any run |
| palutena/blackhole | 0 | - | 2 | - | - | not made by the sim in any run |
| palutena/explosiveflame | 1 | - | 2 | - | - | not made by the sim in any run |
| palutena/explosiveflame_reserve | 0 | - | 1 | - | - | not made by the sim in any run |
| palutena/fireworks | 3 | - | 2 | - | - | not made by the sim in any run |
| palutena/gate | 0 | 0 | 0 | 0 | 0 |  |
| palutena/reflectionboard | 1 | - | 2 | - | - | not made by the sim in any run |
| peach/kassar | 0 | 0 | 0 | 0 | 0 |  |
| pikachu/cloud | 0 | - | 4 | - | - | not made by the sim in any run |
| pikachu/dengekidama | 3 | 8 | 4 | 8 | 8 |  |
| pikachu/kaminari | 3 | - | 2 | - | - | not made by the sim in any run |
| pikachu/monsterball | 0 | 0 | 0 | 0 | 0 |  |
| pikachu/vortex | 2 | - | 1 | - | - | not made by the sim in any run |
| pikmin/blue | 32 | 0 | 11 | 0 | 0 | sound script runs in a motion the sim never enters (hit / vanish phase); effect script in a motion the sim never enters, or only commands the layer does not read |
| pikmin/dolfin | 6 | 0 | 12 | 42 | 90 | sound script runs in a motion the sim never enters (hit / vanish phase) |
| pikmin/pikmin | 32 | - | 11 | - | - | not made by the sim in any run |
| pikmin/red | 32 | 18 | 11 | 10 | 13 |  |
| pikmin/violet | 32 | 0 | 11 | 0 | 0 | sound script runs in a motion the sim never enters (hit / vanish phase); effect script in a motion the sim never enters, or only commands the layer does not read |
| pikmin/white | 32 | 0 | 11 | 0 | 0 | sound script runs in a motion the sim never enters (hit / vanish phase); effect script in a motion the sim never enters, or only commands the layer does not read |
| pikmin/yellow | 32 | 0 | 11 | 0 | 0 | sound script runs in a motion the sim never enters (hit / vanish phase); effect script in a motion the sim never enters, or only commands the layer does not read |
| pit/bowarrow | 6 | 8 | 18 | 8 | 82 |  |
| pit/chargeshot | 1 | - | 2 | - | - | not made by the sim in any run |
| pit/lightarrow | 4 | - | 8 | - | - | not made by the sim in any run |
| pit/lightpillar | 1 | - | 2 | - | - | not made by the sim in any run |
| pit/three | 0 | - | 46 | - | - | not made by the sim in any run |
| pitb/bowarrow | 6 | 8 | 18 | 8 | 82 |  |
| purin/monsterball | 0 | 0 | 0 | 0 | 0 |  |
| reflet/book | 0 | 0 | 0 | 0 | 0 |  |
| reflet/chrom | 31 | - | 53 | - | - | not made by the sim in any run |
| reflet/elwind | 12 | - | 0 | - | - | not made by the sim in any run |
| reflet/gigafire | 9 | - | 3 | - | - | not made by the sim in any run |
| reflet/thunder | 28 | - | 0 | - | - | not made by the sim in any run |
| robot/beam | 12 | - | 6 | - | - | not made by the sim in any run |
| robot/finalbeam | 0 | - | 2 | - | - | not made by the sim in any run |
| robot/hugebeam | 0 | - | 1 | - | - | not made by the sim in any run |
| robot/widebeam | 0 | - | 1 | - | - | not made by the sim in any run |
| rockman/airshooter | 1 | - | 1 | - | - | not made by the sim in any run |
| rockman/blackhole | 1 | - | 2 | - | - | not made by the sim in any run |
| rockman/chargeshot | 2 | 4 | 1 | 2 | 2 |  |
| rockman/crashbomb | 9 | 14 | 11 | 11 | 20 |  |
| rockman/hardknuckle | 1 | - | 1 | - | - | not made by the sim in any run |
| rockman/leafshield | 12 | - | 54 | - | - | not made by the sim in any run |
| rockman/rockbuster | 1 | 14 | 1 | 7 | 14 |  |
| rockman/rockmandash | 0 | - | 3 | - | - | not made by the sim in any run |
| rockman/rockmanexe | 0 | - | 3 | - | - | not made by the sim in any run |
| rockman/rockmanx | 0 | 0 | 3 | 0 | 0 | effect script in a motion the sim never enters, or only commands the layer does not read |
| rockman/rushcoil | 9 | 4 | 7 | 2 | 4 |  |
| rockman/shootingstarrockman | 0 | - | 5 | - | - | not made by the sim in any run |
| rosetta/meteor | 1 | - | 1 | - | - | not made by the sim in any run |
| rosetta/pointer | 0 | - | 9 | - | - | not made by the sim in any run |
| rosetta/powerstar | 2 | - | 3 | - | - | not made by the sim in any run |
| rosetta/starpiece | 5 | - | 7 | - | - | not made by the sim in any run |
| rosetta/tico | 47 | 21 | 78 | 21 | 21 |  |
| roy/roysword | 0 | 0 | 0 | 0 | 0 |  |
| ryu/hadoken | 6 | 34 | 9 | 12 | 17 |  |
| ryu/shinkuhadoken | 1 | - | 3 | - | - | not made by the sim in any run |
| samus/bomb | 6 | - | 4 | - | - | not made by the sim in any run |
| samus/cshot | 15 | 4 | 0 | 0 | 0 |  |
| samus/gbeam | 0 | - | 9 | - | - | not made by the sim in any run |
| samus/gbeamall | 0 | - | 11 | - | - | not made by the sim in any run |
| samus/laser | 0 | - | 1 | - | - | not made by the sim in any run |
| samus/missile | 7 | - | 9 | - | - | not made by the sim in any run |
| samus/supermissile | 7 | - | 7 | - | - | not made by the sim in any run |
| samus/transportation | 0 | 0 | 2 | 21 | 30 |  |
| sheik/fusin | 3 | - | 0 | - | - | not made by the sim in any run |
| sheik/needle | 8 | - | 11 | - | - | not made by the sim in any run |
| shulk/dunban | 0 | - | 9 | - | - | not made by the sim in any run |
| shulk/riki | 0 | - | 8 | - | - | not made by the sim in any run |
| sonic/gimmickjump | 0 | 7 | 3 | 0 | 0 | effect script in a motion the sim never enters, or only commands the layer does not read |
| sonic/supersonic | 7 | - | 0 | - | - | not made by the sim in any run |
| szerosuit/cockpit | 2 | - | 2 | - | - | not made by the sim in any run |
| szerosuit/gunship | 2 | 0 | 6 | 42 | 60 | sound script runs in a motion the sim never enters (hit / vanish phase) |
| szerosuit/laser | 5 | - | 0 | - | - | not made by the sim in any run |
| szerosuit/paralyzer_bullet | 6 | 4 | 16 | 4 | 4 |  |
| szerosuit/whip | 0 | - | 191 | - | - | not made by the sim in any run |
| toonlink/boomerang | 6 | 8 | 9 | 0 | 77 | 77 requests are model-only / no entry |
| toonlink/bowarrow | 7 | 11 | 8 | 0 | 0 | effect script in a motion the sim never enters, or only commands the layer does not read |
| toonlink/fairy | 0 | - | 4 | - | - | not made by the sim in any run |
| wario/wariobike | 12 | 0 | 99 | 126 | 189 | sound script runs in a motion the sim never enters (hit / vanish phase) |
| warioman/wariobike | 0 | - | 66 | - | - | not made by the sim in any run |
| wiifit/balanceboard | 0 | 0 | 0 | 0 | 0 |  |
| wiifit/sunbullet | 12 | 0 | 6 | 4 | 4 | sound script runs in a motion the sim never enters (hit / vanish phase) |
| yoshi/firebreath | 1 | - | 1 | - | - | not made by the sim in any run |
| yoshi/firecannon | 1 | - | 2 | - | - | not made by the sim in any run |
| yoshi/star | 0 | - | 2 | - | - | not made by the sim in any run |
| yoshi/tamago | 4 | 15 | 5 | 25 | 29 |  |
| zelda/dein | 1 | 0 | 4 | 2 | 2 | sound script runs in a motion the sim never enters (hit / vanish phase) |
| zelda/dein_s | 5 | - | 2 | - | - | not made by the sim in any run |
| zelda/phantom | 57 | 55 | 131 | 86 | 119 |  |
