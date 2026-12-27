# Specials audit, wave 42f: Corrin, Mega Man, Ken, Donkey Kong, Palutena (task 58f)

Nineteen scenarios, recorded in one Eden batch (`sp_kamui_lungenear`, `_lungemid`, `_lungeair`, `_upair`, `_ctrsmash`; `sp_rockman_bladedir`, `_leafhit`, `_bladeshield`;
`sp_ken_focustap`, `_tatsuair`, `_hadoshield`, `_shoryuair`; `sp_donkey_punchfull`, `_slaphit`, `_spinair`, `_punchshield`; `sp_palutena_ctrsmash`, `_ctrgrab`, `_flameshield`).
Open = the first differing tick with the scenario's windows removed (`ultdiff --open`).

| Scenario | Covers | Open ticks (first) | Suite compares | What the window hides |
|---|---|---|---|---|
| sp_kamui_lungenear, _lungemid | Dragon Lunge from 45 / 25 units (the lance passes Fox, no contact) | 0 (items/hurtboxes as the other Corrin scenarios) | whole 640 | - |
| sp_kamui_lungeair | air Dragon Lunge | 258 (382) | to 381 | the lance sticks into the floor (SPECIAL_S_WALL 487, 119 ticks at rest, WALL_END 488): not modelled (ult.kamui.w42f-wall) |
| sp_kamui_upair | air Draconic Ascent | 240 (400) | to 399 | the gravity step -0.5 against -0.526 (ult.kamui.w42f-upair-gravity) |
| sp_kamui_ctrsmash | Counter Surge against Fox's forward smash | 361 (394) | to 393 | the smash box z and the slide (ult.kamui.w42f-counter-smash) |
| sp_rockman_bladedir | Metal Blade aimed up / down / forward-down | 613 -> 1 (the held blade, as sp_rockman_art) | to 498 | a blade thrown down rests on the floor in state 66 (modelled since PB-U-ITEMS: ult.rockman.blade-stick, compared over all 960); **fixed: the 8-way aim (ult.rockman.blade-aim)** |
| sp_rockman_leafhit | Leaf Shield against a dashing, jabbing Fox | 365 (373) | to 372 | the leaves' hits (ult.rockman.w42f-leaf-hit) |
| sp_rockman_bladeshield | Metal Blade, Crash Bomber at Fox's shield | 406 (404) | to 403 | shield health taken (ult.weapon.w42f-shield-health) |
| sp_ken_focustap | Focus Attack tapped (level 1) and held 20 ticks | 222 (414) | to 564, hitbox z windowed | pose family (ult.ken.w42f-focus-tap) |
| sp_ken_tatsuair, sp_ken_shoryuair | air Tatsumaki, air Shoryuken after a hop / dash jump | 399 / 321 -> 0 / 1 (wave 43c) | tatsu whole; shoryu to 460 (401 windowed) | **fixed: Ryu and Ken do not scale the air control's stable speed by the stick (ult.ryu.air-control-stable)**; the air Shoryuken's first step is 0.09 short in x (ult.ken.w43c-air-shoryu-first-step) |
| sp_ken_hadoshield | Hadoken and 236 Hadoken at Fox's shield | 338 (422) | to 421 | shield health (ult.weapon.w42f-shield-health) |
| sp_donkey_punchfull | Giant Punch charged until it fires, next to Fox | 0 | whole 800 | - |
| sp_donkey_slaphit | Hand Slap beside Fox, four more presses | 0 | whole 700 | - |
| sp_donkey_punchshield | Giant Punch tapped twice at Fox's shield | 0 | whole 760 | - |
| sp_donkey_spinair | air Spinning Kong next to Fox | 3 | whole, boxes 400-401 and a jostle tick 490 windowed | the air box clock (ult.chrom.air-up-box-clock) |
| sp_palutena_ctrsmash | Counter against Fox's forward smash | 2 | whole 760, 2 ticks windowed | pose family z 0.2 |
| sp_palutena_ctrgrab | Counter against Fox's dash grab | 392 (368) | to 367 | Fox's grab status differs (ult.palutena.w42f-counter-grab) |
| sp_palutena_flameshield | Explosive Flame at Fox's shield | 408 (388) | to 387 | no shield event for the flame (ult.palutena.w42f-flame-shield) |

Proposed `specials` levels (data/ is not edited): Donkey Kong "verified" (every special on the ground, in hits, in the air and at a shield equal or at a named windowed tick);
Corrin "windowed" (the lance stick into the floor, the ground and air lunge contacts do not hit an idle Fox at those distances); Mega Man "windowed" (aim now equal);
Ken "windowed" (the air control brake); Palutena "windowed".

Also looked at, not changed: the air Dragon Fang Shot's dragon hits Fox one record earlier in the game (sp_kamui_air 386 against 387). The dragon's reach would have to be
at least 2.74 against Fox's hurtbox 8 (and below 3.85), where the sim uses 5 x scale 0.45 - 0.22 = 2.03; one sample, the ground samples fit the formula, so it stays windowed.
