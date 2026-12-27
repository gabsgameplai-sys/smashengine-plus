# Command attacks audit: Ryu and Ken (wave 47, task 63a)

Leftovers of wave 46a (specials_audit_w46a.md): the command attacks (ATTACK_COMMAND1 / 2) were never triggered, the second and third jab with a hold, the air command inputs and five open
windows. 23 scripts, `tests/ultimate/sp_{ken,ryu}_w47a_*` (inputs only), recorded in two Eden batches (headless, under the lock: 14 scripts, then 9). Every scenario ignores `hurtboxes.*`
as the 46a family does. The new scenarios compare 0 differing ticks after the fixes except where a window is named.

| scenario | what it covers | result | window / divergence |
|---|---|---|---|
| sp_ken_w47a_c632 / _c632h | 632 + A (tap, A held 44 ticks: attack_command3) after a run | whole | |
| sp_ken_w47a_c41236 / _c41236h | 41236 + A (tap, held): ATTACK_COMMAND2 | whole | |
| sp_ken_w47a_b41236 | 41236 + B twice: the 236 inside it, SPECIAL_N_COMMAND | whole | |
| sp_{ken,ryu}_w47a_a236 | 236 / 214 / 623 + A (the quarter circles take A) | whole | prev_state 487 .. 498 (SquatWait in the same tick, as sp_ryu_cmd) |
| sp_ryu_w47a_c632 / _c632h | Ryu has no 632 command: down smash, held | c632 whole; c632h windowed | jostle push of the held down smash (ult.ryu.smash-depth) |
| sp_ken_w47a_slow41236 | 41236 + A at 4 and 6 ticks a step (span 16, 24) | windowed | dash speed under the slow input (ult.ryu.slow-dash) |
| sp_{ken,ryu}_w47a_aircmd / _aira | air 236, 214, 623 with B / A | to tick 812 | the air 623 from 813 (ult.ryu.air-hi-command) |
| sp_ryu_w47a_jab2h / _jab3h | second / third jab with A held | whole | |
| sp_ken_w47a_jab2h | second jab held (Ken) | windowed | state_frame and prev_state 451 .. 520 (ult.ken.jab-hold-restart) |
| sp_ken_w47a_jab3h | third jab held (Ken) | recorded specification (skipped) | ult.ken.jab-hold-restart |
| sp_ryu_w47a_b41236 / _c41236 / _c41236h / _slow41236 | Ryu's half circle: SPECIAL_N2_COMMAND (Shakunetsu Hadoken) | recorded specification (skipped) | ult.ryu.shakunetsu: the status matches, the article does not |
| sp_ken_w47a_speed632 | 632 + A at 1, 6, 8 ticks a step | recorded specification (skipped) | ult.ryu.command-run |

Found (claims `ult.ryu.*`, section 63a): the flags are CAT4 0x2 (N2: the half circle) and 0x40 (ATTACK_COMMAND1: Ken's 632 + A); the game's slot-0x3c function in the lifted fighter module turns
them into statuses (Ken's N2 flag on the ground is ATTACK_COMMAND2, Ryu's is the Shakunetsu); the quarter circles take the attack button; the native air-214 check answered false; the back flick
from a stand-off is WALK_BACK as for Kazuya; the held command attack's motion starts one frame earlier.

Closed from 46a: ult.ryu.dthrow-place (a fitted offset, ult.ryu.dthrow-offset, both throws equal whole now), ult.ryu.attack-command. Still open: ult.ryu.aerial-depth, ult.ryu.smash-depth,
ult.ryu.ko-hip, ult.ryu.throw-box-tick (not touched: each is a one-tick or pose-blend case, see divergences.toml).

Proposed specials level: unchanged (`approximate` -> `partial` as proposed in 46a, data/ is not edited); the command attacks, the half circle for Ken, all three quarter circles with either button and in
the air run; Ryu's Shakunetsu Hadoken article is the one missing piece of his command set.
