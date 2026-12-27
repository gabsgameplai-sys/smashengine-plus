# Up airs, Terry's back air and super specials (wave 47, task 63f)

Wave 44e / 46e could not cover up air for Lucas, Bowser Jr, Ness, Terry (Dolly), Banjo and Kazooie (Buddy) and Joker (Jack), nor Terry's back air and super
specials: `ultnrm.py --strict` found no clear stand-off against an idle Fox on the floor. This wave adds a victim mode, `tools/ult/ultnrm.py --foe FIGHTER`
(the same generator against another victim fighter; the scenario is named `sp_<fighter>_vs_<foe>_nrm_<move>`), and `--ptrace FILE` (see "What the comparison found").
Ganondorf (taller and heavier than Fox) gave a clear stand-off for the up air of Lucas, Ness, Banjo and Kazooie, Terry and Joker. 9 scenarios were recorded in
three Eden sessions (the first for the generated scripts, a second for three that missed, a third for two short pair recordings used as the sizing trace).

| Scenario | Move | Result |
|---|---|---|
| sp_lucas_vs_ganon_nrm_uair | Lucas up air | whole (0 differing, hurtboxes left out as in every normals scenario) |
| sp_koopajr_vs_ganon_nrm_bair | Bowser Jr back air | whole |
| sp_ness_vs_ganon_nrm_uair | Ness up air | the hop and the hit equal; the landing a record late (float's edge): compared to 519 (ult.w47f.landing-edge) |
| sp_buddy_vs_ganon_nrm_uair | Banjo and Kazooie up air | the first hit equal; the second part's hitbox 1.0 high from 456, the second hit (6.21) missed: compared to 455 (ult.w47f.buddy-uair-box) |
| sp_dolly_vs_ganon_nrm_uair | Terry up air | whole but the hitbox's z (jostle depth, ult.w46e.jostle-depth, 12 records) and the landing's energy mask (ult.w47f.landing-energy-mask, 8 records) |
| sp_dolly_vs_ganon_nrm_bair | Terry back air | whole but the hitbox's z (ult.w46e.jostle-depth, 16 records) |
| sp_jack_vs_ganon_nrm_uair | Joker up air (two hits) | both hits and the hop equal; the landing's creep differs: compared to 490 (ult.w47f.landing-creep) |
| sp_dolly_w47f_buster / _geyser | Terry's Buster Wolf (236236 + B) / Power Geyser (214236 + B), 130 percent | not built: compared to the command's last tick (361); ult.w47f.super-special, claim ult.dolly.super-special-lift |

Specials level proposed (data/ is not edited): no change. Terry's up air and back air now compare (his normals set is complete but for the super specials);
Joker's and Lucas's, Ness's and Banjo and Kazooie's up airs compare with the windows above. Bowser Jr's up air found no stand-off against Fox or, in this wave, Ganondorf,
Donkey Kong, Dedede or Bowser (3 hop grids each); the move stays without a scenario. Ness's up smash and down smash found no hit at
any stand-off against Ganondorf and Donkey Kong (0 hitting candidates), so they stay uncovered.

## What the comparison found

| Cause | Scenarios | State |
|---|---|---|
| The sim takes the match flow (entrances, the GO tick, idle motions) from the trace it is given; ultnrm used one fixed trace (Pit B's) for every pair, so a stand-off could land a record off the game's: Terry's and Joker's first scripts hit in the sim at 0.89 overlap where the game's recording shows the hitbox's first record at no overlap and the hit at 0.17 (the sim hit, the game missed) | dolly uair / bair, jack uair (first versions) | fixed in the tool: `--ptrace` sizes against a short recording of the same pair; the three agree after it (100 / 112 / 114 differing records -> 18 / 14 / 80, then windows). Claim ult.w47f.pair-trace |
| Terry's super specials need native command detection, a gauge flag and the SUPER_SPECIAL statuses | sp_dolly_w47f_buster, _geyser | not built; the lift read: ult.w47f.super-special, claim ult.dolly.super-special-lift |
| A hit on the way down: the second part of Banjo and Kazooie's up air sits on a bone whose pose the sampler gives 1.0 high | sp_buddy_vs_ganon_nrm_uair | open (ult.w47f.buddy-uair-box) |
| Joker's landing lag after a stop: the motion energy's creep takes the next frame's step in the game | sp_jack_vs_ganon_nrm_uair | open (ult.w47f.landing-creep) |
| A float's edge at the floor | sp_ness_vs_ganon_nrm_uair | accepted (ult.w47f.landing-edge) |

## Not done

- The wave 46e leftovers (Buddy dair_bair 619, dsmash 514, jab 484, usmash 456, grab_d 541; Joker dashatk_fsmash 544; Terry dashatk 487 and usmash_dsmash 728): none has a
  cause shared with this wave's findings (the KO placement, the multi-hit stall, the jab buffer, the thrown place are all shared hit-code families that earlier
  waves recorded as open); Buddy's up air shows another open multi-hit pose, not the stall of ult.w46e.multihit-stall.
- Bowser Jr's up air: no stand-off against Fox, Ganondorf, Donkey Kong, Dedede or Bowser.
- Ness's up and down smash, a crouching / platform / airborne victim: not tried (the generator's second victim state would need the dummy to hold a stick or sit on a
  platform; `dummy 1` scripts may not carry port-1 input lines).
