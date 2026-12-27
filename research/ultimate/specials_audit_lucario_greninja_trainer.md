# Specials audit: Lucario, Greninja, Pokemon Trainer (Squirtle, Ivysaur, Charizard) - wave 33c (status_interpreter.md 49c)

Method: `tools/ult/ultdiff SCEN --open` (suite windows removed), differing ticks of the whole script. "Whole" = no suite window; "windowed" = the suite window and what it hides; "open" = known blocker.
Differing ticks are before (start of wave) -> after (end of wave) where the wave changed them.

## Lucario (kind lucario) - 5 old + 9 new scenarios (recorded this wave)
| move | scenario | open ticks before -> after | verdict |
|---|---|---|---|
| Aura Sphere ground (tap, hold, mid, c1..c3) | sp_lucario_aurasphere(+_mid,_c1..c3) | 158/316/316/316/316 -> 112/305/287/274/295 | held ball now at the game's place (START, CHARGE, throw draw-back); open: hitbox z (-3.18 in the game, 0 here), the bob of the ball at full charge (y +-0.15), the dummy's hit slide (shared jostle family). Suite: START positions now compared, held (state 1) positions windowed |
| Aura Sphere air / Force Palm air | sp_lucario_air, sp_lucario_palmair | 494 / 446 | windowed to 766 / 353 |
| Force Palm (side B) | sp_lucario_ground, _away, _palmhit | | whiff equal; **open: the game damages Fox 23 units away at 350 (9.88, a `damage` event with no hit and no attacker) - reach/attacker not found**; windowed to 349 |
| Extreme Speed (up B) | sp_lucario_uphit, _ground, _air | 373/294/494 -> 345/266/458 | was **missing** (the interpreted check read the instance flag MACH_VALIDITY, never raised): now starts; rush speed rush_speed + 3 x aura (5.03) equal; **open: the rush's brake (game -0.2405 a tick from frame 7 = 0.17 x sqrt 2), so the rush runs 18 units too far**; windowed to 347 / 766 |
| Double Team (down B) | sp_lucario_counter | 2 | whole (xlu of one tick differs; windowed) |
| aura damage scaling | sp_lucario_smash, _aura100 | 915 -> 275 | **every Lucario attack lacked the aura power** (13.3056 at 0% for a 16 smash): fixed in ult_attack_power; aura100 compared to 428; open: the smash hitbox damage field (9 against 14 on one usmash/dsmash hitbox, 641), uair gravity 988 |
Other: ledge/charge-cancel/turn variants not recorded.

## Greninja (gekkouga) - 13 scenarios, unchanged this wave
Counter, Hydro Pump (up and down) equal whole. Shuriken (tap, half, full charge), Shadow Sneak ground/air, away/art: open only on known divergences (ult.gekkouga.hold-brake-rate 369, dash-jostle 921 in sp_gekkouga_smash, max-shuriken-flinch, air-sneak-gravity, the shuriken hitbox pos_prev at its first tick). No missing move found.

## Squirtle (pzenigame)
| move | scenario | open before -> after | verdict |
|---|---|---|---|
| Water Gun | sp_pzenigame_water, _sidehit | 372 -> compared to 535 equal | **was missing** (no article): drops, pop, END, flinchless push (2.693746) in; open: the 4th drop is made a tick early (relative wait(4) at rate 1/0.85, 536 against 537), Fox leaves the floor with the full launch vector (551) |
| Withdraw ground / air / hit | sp_pzenigame_ground, _air, _sidehit, _away | 322 / 389 / 317 / 421 | ground to 632 whole (Pokemon Change garbage hitlag in the probe after), air stop first brake 0.023 (ult.pzenigame.withdraw-air), sidehit from 483 Fox flinch pose pick |
| Waterfall | sp_pzenigame_uphit | 79 -> 89 (more fields now listed, positions equal) | first Trans step fixed (air -0.047/0.121, floor 0); open: multi-hit pull vector 0.7093 against 0.8515 from hitbox bone pose (0.05-0.13) |
## Ivysaur (pfushigisou)
Bullet Seed / Razor Leaf / Vine Whip: seed and razor 2 ticks open, vine equal; ground/art/away open from the Pokemon Change garbage and the Razor Leaf's unnamed attacker; vinefar: the 0x184 model article missing (divergence ult.pfushigisou.vine-rope); new `_uphit`, `_hit` equal to 523 (leaf first-box sweep 524: pos_prev). No missing move.
## Charizard (plizardon)
Flamethrower (flame 347, flamehold 164), Flare Blitz (307), Rock Smash (26), Fly (3): only known divergences (breath-floor, flinch-pose-reach, fsmash-adjust, dair-after-fall) and probe garbage after Pokemon Change. New `_airhit` equal to 348, open: second breath hit timing.
