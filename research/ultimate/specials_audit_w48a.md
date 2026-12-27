# Terry's super specials (wave 48, task 64a)

Terry's Buster Wolf (SUPER_SPECIAL2 506 / 507) and Power Geyser (SUPER_SPECIAL 505) were recorded in wave 47f and not built (the sim read the commands as Power Wave's quarter
circle). The statuses are lifted lua (lua2cpp_dolly, and lua2cpp_common's DollySuperSpecial2Capture for the victim); the work was the native side: the command detector, the gauge
flag, the catch, the stop and the two articles. 13 scenarios were recorded in one Eden session (325 s under the lock) beside the two of wave 47f.

| Scenario | What it records | Result |
|---|---|---|
| sp_dolly_w47f_geyser | 214236 + B at 130 percent, Fox point blank | whole; one record of the pillar's pos_prev (ult.w48a.burst-prev) and the game's garbage attacker lag at the first event |
| sp_dolly_w47f_buster | 236236 + B at 130 percent | whole to the KO's record (552); the held fighter's anim_rate, the pull after the stop and the hitbox depth windowed (ult.w48a.capture-rate, capture-pull, ult.w46e.jostle-depth) |
| sp_dolly_w48a_geyser_a | 214236 + A | as geyser, the attack button works |
| sp_dolly_w48a_geyser_21416 | 21416 + B (short form) | as geyser |
| sp_dolly_w48a_geyser_r / _23634 | 236214 / 23634 + B (the forms behind) | as geyser; Terry turns round, the pillar is made behind |
| sp_dolly_w48a_geyser_miss | Fox out of reach (no dash) | as geyser |
| sp_dolly_w48a_buster_a | 236236 + A | as buster |
| sp_dolly_w48a_buster_p100 / _p99 | 100 / 99 percent | 100: as buster; 99: the game reads the 623 inside the stick as Crack Shoot's command (502): compared to 361 (ult.w48a.command-623-window) |
| sp_dolly_w48a_buster_late / _slow / _nodiag | the button three ticks late / six ticks a step / 2 6 2 6 | as buster |
| sp_dolly_w48a_buster_miss | no dash (Fox 40 units off) | as buster (the punch walks and catches); the flame's motion frame windowed |
| sp_dolly_w48a_buster_r | 214214 + B (mirrored) | equal but the run's DASH_BACK record and its 1.65 step (ult.w48a.dash-back), windows |

Specials level proposed (data/ is not edited): Terry's super specials move from "not built" to approximate-plus: both run whole on the ground against a standing victim; the
airborne victim, the Go! gauge (a full gauge below 100 percent) and an item or enemy target are not built. Terry's specials (neutral, side, up, down, commands, supers) all have
scenarios now.

## What is open

- The Go! gauge: the game's flag follows the gauge or 100 percent damage; the sim has the damage only (no recording of a gauge fill).
- The native step counters were not read: the shapes, the six-tick step gap and the three-tick button window are fitted on the 13 recordings (claim ult.dolly.super-command).
- Buster Wolf on a fighter in the air (offset (0, -2, 0), damage_fly_n): not recorded, `dummy 1` scripts carry no port-1 inputs (ult.w48a.capture-offset).
- The run's DASH_BACK by the stick back (ult.w48a.dash-back) and the longer 623 window (ult.w48a.command-623-window) are Terry's command / run details outside the supers.
