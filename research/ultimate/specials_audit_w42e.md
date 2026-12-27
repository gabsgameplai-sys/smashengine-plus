# Specials audit: Jigglypuff, Pichu, Lucario, Lucas, Falco, Dr. Mario (wave 42e)

Method as the earlier audits: every existing scenario of the six was run with `ultdiff SCENARIO --open` (the suite's windows dropped) and the first open difference read; the
specials no scenario covered were written as input scripts, recorded in ONE Eden batch (15 scripts + one `--pair` research run, 11:26 .. 11:50, behind a 2 hour lock queue)
and diffed. Baseline before this wave: the 77 existing sp_(purin|pichu|lucario|lucas|falco|mariod)_* scenarios and hits_smash_pichu all pass (with windows).

Finding that shaped the batch: the existing `sp_purin_*_hit` scenarios never touch Fox (the dash of 22 ticks leaves her 38 units short): Rest, Sing and Pound were compared with
no hit at all. Jigglypuff's hits are covered by the new `sp_purin_w42e_*` scenarios.

## New scenarios (differing ticks: first run of the unmodified sim -> now; the suite's windows in brackets)

| scenario | what | before -> now | windows / what they hide |
|---|---|---|---|
| sp_lucario_w42e_palmgrab | dash, Force Palm point blank (catch, hold, throw, KO) | 427 -> 0 | pos 401 .. 520 (the thrown fighter's flight is 0.88 off in x) |
| sp_lucario_w42e_aura40 / _aura150 | Aura Sphere charged + Force Palm at 40 / 150 % own damage | 395 / 395 -> 0 | to 598 (the Force Palm of the script is covered by palmgrab), box depth, one float step of Fox's percent |
| sp_lucas_w42e_thunder_steer | PK Thunder steered left / left-down along the floor into Fox | 502 -> 0 | to 407 only: the head's hit at 408 and what follows (attacker stop 463, the trail's hit) |
| sp_pichu_w42e_grab | dash, grab, 2 pummels, forward throw (zaps), dash, ftilt | 252 -> 0 | to 496; events 481 .. 496 (zap log format) |
| sp_pichu_w42e_air | dash, fair, bair (whiff), dair (self damage on a whiff too) | 528 -> 0 | to 382 (the fair's second hit on the airborne Fox) |
| sp_purin_w42e_sing_pct / _sing_pct130 | Sing on Fox at 60 / 130 % | 430 -> 0 | jostle 349 .. 430, hitbox depth; the length at 130 % is not in the 800 recorded ticks |
| sp_purin_w42e_rest_pct | Rest out of a run into Fox at 90 % (KO) | 452 -> 0 | to 605; item kind 56, stop creep (see divergence) |
| sp_purin_w42e_roll_mid | Rollout charged 18 ticks (misses), then 70 ticks (hits) | 228 -> 0 | to 677 (the second contact is a tick early) |
| sp_purin_w42e_pound_hit | Pound out of a run into Fox at 40 %, twice | 6 -> 0 | the entry window only |
| sp_falco_w42e_blaster_air | air Blaster that lands in the move, then a short hop Blaster | 464 -> 0 | the two spawn pos_prev records |
| sp_falco_w42e_reflect_close | Reflector point blank (its box hits Fox) | 4 -> 0 | 355 .. 358 (the slide's owner) |
| sp_mariod_w42e_capsule_shield | capsules into Fox's shield | 5 -> 0 | shield.active 446 .. 450 |
| sp_mariod_w42e_sheet_hit | Super Sheet point blank | 432 -> 0 | Fox's wait loop one frame ahead from 368 |

## Existing scenarios changed

| scenario | before -> now (open, no windows) | window change |
|---|---|---|
| sp_lucario_uphit | 345 -> 10 | `--to-tick 347` -> to 371 + three 8-tick ground / jumps_used / situation windows |
| sp_lucario_smash | 272 -> 0 | `--to-tick 987` removed: whole 1260 ticks |
| sp_lucario_aura100 | 371 -> 1 (Fox's percent float step) | to 428 -> to 598 |

## Fixes (claims in research/ultimate/claims.toml)

Lucario: the Extreme Speed rush brake (ult.lucario.rush-brake), the down air speed (a `get_float` result into SET_SPEED_EX, run after the energy step; ult.lucario.dair-speed),
the Aura Sphere's hit-stop slide (ult.hit.knock-back-weapon), the Force Palm catch (SPECIAL_S_THROW 485, no grab event, THROWN keeps the held place; ult.lucario.palm-catch).
Jigglypuff: Sing is the DAMAGE_SONG family 98 / 99 / 101, silent hit, no attacker stop (ult.purin.sing-song). Falco: the air Blaster that lands does not fire again
(ult.falco.blaster-landing). Lucas: the PK Thunder head pierces a fighter (ult.lucas.thunder-pierce). Pichu: an electric pummel stops 1.5 x as long (ult.pichu.pummel-elec).

## Per fighter

| fighter | verified (whole script or named window) | open | proposed level |
|---|---|---|---|
| Jigglypuff | Pound (ground, air, hit), Rollout (charge levels, shield, edge, turn), Rest (air, shield, hit at 90 %: KO), Sing (hit at 60 %; air) | Sing's length at other percents (one sample), Rest's stop creep, the 70-tick Rollout's contact tick, the entry's first steps (window) | partial, close |
| Pichu | Thunder Jolt, Skull Bash (air, ledge, long, hit, shield), Quick Attack, Thunder, self damage on pummel / throw / ftilt / aerials | the throw zaps' log format, the fair's second hit on an airborne victim | partial, close |
| Lucario | Aura Sphere (charges, hit, slide, scaling at 0 / 40 / 100 / 150 %), Extreme Speed (rush, brake), Double Team, Force Palm catch and throw, smashes and aerials | the Force Palm's damage at a distance (palmhit / palmair), the held ball's place in the air, Extreme Speed's air tick | partial, close |
| Lucas | PK Fire, PK Thunder (steered, pierce, zip into himself to 360), PSI Magnet | the head's hit stop and follow-up, the zip's tie at a stick straight down | partial |
| Falco | Blaster (ground, air, landing), Reflector (and close), Phantasm (ground, air), Fire Bird | the spawn pos_prev records (shared) | verified for the recorded set |
| Dr. Mario | Megavitamins (ground, air, shield, percent), Super Sheet (point blank, reflect), Super Jump Punch, Doctor Tornado | Doctor Tornado at the edge (not recordable), the smash's hit-stop jostle | verified for the recorded set |

## What cost time / first next time

(1) A `-hit` scenario that never shows a hit event is not a hit test: check `events` of the recording before trusting a name. (2) The sim needs the trace of the SAME stick values for
its axis calibration (`ultimatesim --inputs X --trace OTHER` flips an unseen stick sign): run a new script against a trace that holds its stick values. (3) A move whose victim
statuses the sim guessed (Sing as the sleep family) shows only when the move actually hits. (4) `ultimate_lift.py status lua2cpp_<f>.nro` names the work floats and statuses
(Lucario's dair, the song clatter) in one call; the instance float ids are in `labels/lua_const.rs`.

## Wave 43e follow-up

Force Palm range damage = the lucario_qigong article (closed); Extreme Speed air tick (closed); Pichu throw zaps (closed); Sing length linear in percent (closed). Still open: Lucas PK Thunder head hit stop, Pichu fair second hit, Rest creep, Pichu throw release place. See status_interpreter.md 59e.
