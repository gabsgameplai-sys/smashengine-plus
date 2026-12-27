# Shakunetsu Hadoken, Ken's held jabs and the run command: Ryu and Ken (wave 48, task 64d)

Leftovers of wave 47a (specials_audit_w47a.md): the six recorded specifications that the suite skipped (`sp_ryu_w47a_b41236 / _c41236 / _c41236h / _slow41236`, `sp_ken_w47a_jab3h`,
`sp_ken_w47a_speed632`) and the windows of the air 623 and the slow half circle. No new recordings were needed: every question was answered by the existing traces, the lifted lua of
`lua2cpp_ryu` / `lua2cpp_ken` and the sim's own lua call trace (`--lua2cpp-trace`, `ULT_LUA_CALLTRACE=1`). Every scenario ignores `hurtboxes.*` as the 46a / 47a family does. "Open" counts
below are `tools/ult/ultdiff --open` (all windows removed), the second number is what the suite compares.

| scenario | what it covers | before (open) | after (open) | window left / divergence |
|---|---|---|---|---|
| sp_ryu_w47a_c41236 | Ryu 41236 + A tap: Shakunetsu Hadoken (W): four 1.1 hits and the closing 9.3 | 195 | 194 (hurtboxes + Fox's motion draw) | Fox from 476, launch events 478 .. (ult.ryu.shakunetsu-motion-draw) |
| sp_ryu_w47a_c41236h | the same with A held 44 ticks (S: a hit every tick) | 237 | 237 (same causes) | Fox from 475, launch events (ult.ryu.shakunetsu-motion-draw) |
| sp_ryu_w47a_b41236 | 41236 + B twice, 180 ticks apart | 343 | 32 (the draw and a launch step at 428) | vel.damage / launch 428, Fox from 619 (ult.ryu.shakunetsu-motion-draw) |
| sp_ryu_w47a_slow41236 | 41236 + A at 4 and 6 ticks a step after a run | 324 | 150 (the draw) | Fox from 486 and its events (ult.ryu.shakunetsu-motion-draw) |
| sp_ken_w47a_slow41236 | Ken's equal inputs (ATTACK_COMMAND2) | windowed 463 .. 480 and 619 .. 640 | 0, whole, no window | closed: ult.ryu.back-dash-steer |
| sp_ken_w47a_jab2h | second jab held (Ken) | windowed state_frame / prev_state | 0, whole, no window | closed: ult.ken.jab-restart-whiff |
| sp_ken_w47a_jab3h | third jab held (Ken) | 230 (skipped) | 0, whole | closed: ult.ken.jab-restart-whiff |
| sp_ken_w47a_speed632 | 632 + A out of a run (6 ticks a step), the dash attack, then an aerial | 334 (skipped) | 247 open; compared to 716 | dash attack's hit depth 579 .. 606 (ult.ryu.dashatk-depth), the aerial out of the fast fall from 717 (ult.ken.fastfall-aerial) |
| sp_{ryu,ken}_w47a_aircmd / _aira | air 236 / 214 / 623 with B / A | to tick 812 (169 open from 813) | whole (1020 ticks) | the jump's first x step 813 and the hitboxes' 813 .. 823 (ult.ryu.air-hi-command) |

## What was found (claims in claims.toml)

- **ult.ryu.shakunetsu.** The half circle's article is the Hadoken weapon with TYPE_SYAKUNETU (the lua main of SPECIAL_N2_COMMAND sets it: `fn_1a0b0` of lua2cpp_ryu, the SPECIAL_N main plus two
  `set_int`s). The article's lifted main (`ryu_hadoken MOVE main`) plays `movesp_<strength>`; `fn_4cc60` counts the life and, on LAST_HIT, changes the motion to `movesp_<strength>_last` once.
  The ACMD scripts are `game_movesp<s|m|w>` (two boxes of 1.1, ATTACK's rehit 2 / 1, add_reaction_frame 10, then 4 at frame 10 / 9 / 8) and `game_movesp<s|m|w>_last` (clear, the 9.3
  box at frame 3). `param_hadoken`'s `_sp` keys give the speeds and lives (0.8 / 1.3 / 1.8, 77 / 61 / 46), `hit_speed_mul` 0.6 slows it at its first hit, `max_hit_num` 5 is read as four
  small hits and the closing one. The hits take the freshness of the article's making (1.201 twice in b41236) and no command power. The native that counts the hits and raises LAST_HIT is
  not read: the count is fitted.
- **ult.ryu.shakunetsu-strength.** The lua starts the status at STRENGTH_S; the game's hold rule makes a tap W and a held press S (either button). The sim's hold rule only lowered an
  initial W: the N2 status resets to W first.
- **ult.ryu.back-dash-steer.** The back dash ignores a stick toward the facing (0.11 a tick, not 0.14) and holds its speed while the stick is back. One rule closes both the Ryu and the
  Ken half-circle dash windows (ult.ryu.slow-dash is deleted).
- **ult.ken.jab-restart-whiff.** The common whiff chain of the first jab (a hack of the sim's `is_infliction_status`) is not the Ryu family's: their lifted jab main restarts the first jab
  as a new ATTACK from a press and a release or a held press, and chains only on a contact. Ken's far stand-off jab2h / jab3h run whole (ult.ken.jab-hold-restart is deleted).
- **ult.ryu.command-run.** In a RUN the A press makes the dash attack (the run's group check shuts the command term) and the dash attack's first-frame cancel must not find the command:
  the game stays in ATTACK_DASH. The sim spends the command at the entry (tier 3: what spends it in the game is not read).
- **ult.ryu.air-hi-command.** The air command Shoryuken lands inside its status and jumps from the floor with the air start's rules: no carried fall, the air multiplier on the second step.
  y matches to the end; the first x step of the jump (half the sim's) stays open.

## Not closed

- ult.ryu.shakunetsu-motion-draw: in the chain of hits Fox's air damage motion is picked by `sv_math::rand(fighter stream, 2)` (damage_air_1 or _3 when the current one is _2); the draws
  of the game's fighter stream are not replayable (ult.rng.streams), and the pull of the next hit reads the new pose's hip, so every Fox value follows. Windowed from the first draw.
- ult.ken.fastfall-aerial (new): an aerial out of a fast fall starts at the normal fall speed and brakes the carried air speed in the game; shared aerial start code, not touched.
- ult.ryu.dashatk-depth (new): the hit boxes' z of the dash attack at its contact (0.5 against 0.3), the jostle depth family.
- The four 46a windows (ult.ryu.aerial-depth, smash-depth, ko-hip, throw-box-tick) were not touched: each is a one-tick depth step or a pose-blend case of the shared families.

## Proposed specials level

Unchanged by this task (data/ is not edited): Ryu's `approximate` -> `partial` proposal of 46a / 47a stands, and the half circle's article now exists with its multi-hit shape, speeds, lives and
damage verified against four recordings up to the draw of Fox's reaction pose.

## NETPLAY_BUILD_ID

A bump is needed (sim behaviour: the Shakunetsu article and its hit hook, the strength hold of the N2 status, the back dash's stick rule, the whiffed jab chain of Ryu and Ken, the dash attack
out of a run, the air Shoryuken's jump). Not edited here. UltExt and the entity layouts are unchanged (the article's `pkw` words are used).
