# Normals audit: Ryu and Ken (wave 46, task 62a)

Both fighters were `broken` in data/fighters.toml because their jab and tilts are their own light / strong statuses; the specials were the part fixed in wave 22a and the normals were
recorded as specifications (sp_ryu_jab / _ftilt / _fsmash, sp_ken_jab / _ftilt) that the suite skipped. This wave made them run, recorded 42 more scripts in one Eden batch (headless,
`tools/ult/ultnrm.py --strict` stand-offs for the moves that hit, hand scripts for the strong versions, the command directions, a jab series at six gaps and the moves with no clear hit) and
compares all 47 with the interpreter. Every scenario ignores `hurtboxes.*` as the pose-blend family does (compared, every one of the 47 differs by 9 .. 135 ticks: the same noise as the rest of the family). rollback-fuzz (12 rollbacks, seed 7) and snapshot-test: 0 mismatches on all 47.

First comparison (before any fix): the five specifications 354 / 354 / 224 / 354 / 354 differing ticks of 700 (the jab string never started). Ken's first 18 recordings: 8 equal, 10 not (jab / tilt
holds 186 .. 192, back and down throws 121 / 217, smashes 160, aerials 48 .. 107, back + A 181). After the fixes all 47 pass: 31 whole, 16 with the windows below.

| scenario | move | result | window / divergence |
|---|---|---|---|
| sp_ryu_jab, sp_ken_jab | jab string, three taps | whole | |
| sp_ryu_ftilt, sp_ken_ftilt | forward, up, down tilt taps | whole | |
| sp_ryu_fsmash | forward smash tap and hold 50 | whole | |
| sp_ryu_nrm_jab, _ftilt, sp_ken_nrm_ftilt | jab / forward tilt at a clear stand-off | whole | |
| sp_{ryu,ken}_nrm_utilt_dtilt | up and down tilt | whole | |
| sp_{ryu,ken}_nrm_fsmash | forward smash from a run | whole | |
| sp_{ryu,ken}_nrm_usmash_dsmash | up and down smash | windowed | ult.ryu.smash-depth (Ken), ult.ryu.ko-hip: Fox's KO a tick later |
| sp_{ryu,ken}_nrm_nair_fair | neutral and forward air | windowed | ult.ryu.aerial-depth (hitbox z, 6 ticks); Fox's hitstun one float step (Ryu) |
| sp_{ryu,ken}_nrm_dair, sp_{ryu,ken}_w46_uair, _bair | down, up, back air | whole | |
| sp_{ryu,ken}_w46_dashatk | dash attack through a run | whole | |
| sp_{ryu,ken}_nrm_grab_f, sp_ryu_nrm_grab_u | forward / up throw | whole | |
| sp_{ryu,ken}_nrm_grab_b | back throw | windowed | ult.sword.catch-stop-event (the tiny-damage event of the catch stop) |
| sp_{ryu,ken}_nrm_grab_d | down throw | windowed | ult.ryu.dthrow-place (Fox 0.609 off in x for 29 ticks) |
| sp_ken_nrm_grab_u | up throw | windowed | ult.ryu.throw-box-tick (two records) |
| sp_{ryu,ken}_w46_jabhold, _ftilthold, _utilthold, _dtilthold | the strong versions (A held 22 .. 28 ticks) | whole | |
| sp_{ryu,ken}_w46_jabseries | jab at gaps 12.1 .. 20.9 (the near flag) | whole | |
| sp_{ryu,ken}_w46_cmd6, _cmd3, _cmd4 | A with the stick held forward / down-forward / back | whole | |

Not covered: the command attacks (ATTACK_COMMAND1 / 2 / 3: no recorded input made them, divergence ult.ryu.attack-command), the second and third jab with a hold, the focus attack's open items
(ult.ryu.focus-release), pummel (one pummel in each grab script, equal), the air command inputs. Ryu's and Ken's items (the grab's model articles) are not in the traces.

Specials level proposed (data/ is not edited): Ryu and Ken `approximate` -> `partial` for the specials as in the 22a / 34h audit (unchanged by this task); their `status` can leave `broken`:
`unverified` (the specials and every normal run, 47 of 47 recordings equal with the windows above).
