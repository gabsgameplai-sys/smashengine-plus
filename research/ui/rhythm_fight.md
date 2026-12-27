# The rhythm fight: CPU exchanges whose contacts land on the beat

*Built 2026-12-01 (`engine/frontend/rhythmfight.[ch]`, `engine/frontend/app/rfaudio.[ch]`, `--rhythm-fight BPM`, test `frontend_rhythmfight`;
FRONTEND.md "The rhythm fight"); on a chart's notes instead of a BPM grid, in the rhythm studio's preview, since 2026-12-08 (§10, test `app_chartfight`).* A demo of a hybrid rhythm fighting game: two fighters, both driven by a conductor, trade normals, shields and
dodges live in the sim, and every exchange's contact lands on a beat of a BPM grid. It replaces the old direction of `rhythm_mode.md` (pre-baked TAS
scenes whose presses never enter the sim): here the sim plays the match as it happens, and the only steering is (a) which inputs each fighter
gets and when, chosen by looking ahead, and (b) a lab-mode parameter pack for the match. The game's speed is never changed (60 ticks a second).

## 1. The game: Melee

Melee has the best footing: the 100%-matched decomp behind the engine's Melee, the beat combo's lookahead planner (`beatcombo.c`), Project M's
Turbo Mode as a Melee rule (`World.rules.turbo`), the lab's Melee parameter keys (`melee.attr.*`, `rule.*@melee`) and a hit log that records every
contact (`World.hitlog`: `SM_HEV_HIT`, `SM_HEV_SHIELD`, `SM_HEV_CLANK`).

Clanks and trades for normals, as the engine's hit rules have them (`HitRules` in each game's `*_hit.c`):

| game | clanks | notes |
|---|---|---|
| SSB64 | yes, both fighters grounded (`clank_grounded_only`) | aerials never clank: they trade |
| Melee | yes, both grounded (`clank_grounded_only`, `clank_later_only`) | within 9 % both rebound (`melee_rebound_enter`); a bigger gap cancels the weaker hitbox only. Aerials trade |
| Brawl | yes (`clank = 1`, no grounded-only rule in `HitRules`) | which hitboxes clank is the hitbox's own data |
| Smash 4 | yes (`clank = 1`) | as Brawl |
| Ultimate | yes (`clank = 1`) | as Brawl |

Trades (both hit on the same tick) exist in every game. The demo plans clanks with grounded normals only (Melee's rule).

## 2. The conductor

A function of the World and the seed: no wall clock, no live input. The plan for each exchange is found from a DECISION STATE (both fighters free on
the ground: Wait, walk or crouch, out of hitlag; with Turbo Mode a move that connected counts as free once out of hitlag) and played live from it.

1. **Kind and attacker.** The kind comes from a shuffled bag of the enabled kinds (hit, trade, clank, shield, spot dodge, roll), so each comes up once
   a round; the attacker alternates. A kind with no plan falls back to a hit (and comes up again next time).
2. **The attack.** Candidates for the attacker: the normals where it stands (jab, ftilt, utilt, dtilt, the smashes by C-stick, short-hop nair / fair /
   bair / dair; a standing turn first when the other fighter is behind), dash attacks of four dash lengths, and dashes of the lengths the distance allows
   (3 to 32 ticks) into ftilt, dtilt, jab, fsmash, nair or fair. Each is rolled out in a scratch Sim loaded from the decision state's snapshot
   (`sim_save` / `sim_load`, ~20 us a tick) with the defender standing still. The first `SM_HEV_HIT` from attacker to defender is its natural contact
   tick c0; the target beat is the first beat at or after c0 (or the beat `--rf-every N` asks for); the idle wait before the first input is target - c0,
   verified by a second rollout (re-adjusted up to twice). That gives a list of attacks that land on a beat against a standing defender.
3. **The order.** Earliest beat first; ties by a variety score (the last three moves count against, dashes and aerials for). A plan whose rollout ends with a
   fighter beyond 40 units counts up to a beat and a half later (it would bring a repositioning reset: a teleport).
4. **The defender's response,** searched against the attacks in that order (up to 8):
   - *shield:* L held from 5, 8, 11 or 14 ticks before the contact to 10 after. The bubble meets the hitbox a tick or two before the body would, so the
     attack's wait moves by the difference and the shield contact (`SM_HEV_SHIELD`) is verified on the beat, with no hit.
   - *spot dodge / roll:* L with the stick down (or away; through, behind the attacker, when away would head for the ledge from beyond 25 units) pressed
     2 to 11 ticks before the contact. The dodge's contact is the tick the attack would have hit: kept when no hit lands at all, the defender is
     intangible on that tick and the attacker's hitbox is out.
   - *trade / clank:* the defender's own normal (ftilt, jab, dtilt, fsmash, dsmash, utilt, usmash), started its measured startup (the first tick its
     hitbox is out from a standing start, measured once per port and move) before the beat, -2..+2 ticks. A trade wants both hits on the beat; a clank wants
     the hit log's clank on the beat with no hit before it (a clank that comes early or late shifts both fighters' timing once and is checked again).
5. **Settle.** Every accepted plan is played on in the lookahead past its contact until both fighters are free again (a downed fighter gets up); a plan that
   puts a fighter off the stage or never frees them is refused. That end state is the next decision state, predicted exactly: the conductor checks the live
   checksum against it when it gets there (0 misses in every run). A fighter beyond +-58 units or the pair farther than 85 apart there puts both back
   (`sim_place_fighter` at +-16, facing each other); a percent past 50 resets both to 0, staling cleared (nobody moves). Both patches go on the snapshot and
   on the live world at that tick.
6. **Budget.** The next plan is searched while the current exchange plays: `RfConfig.budget` rollout ticks a game tick (400 by default, more when it is due
   soon), all of it at once only for the very first plan. About 2,600-3,000 rollout ticks a plan (55-60 ms of work spread over the 25-50 ticks an exchange
   lasts); the first plan is one hitch of ~60-95 ms.

The exchange log (`--beat-report`) gives, per exchange, the beat tick, the live contact tick, the offset in ticks and ms, the kind planned and the kind the
live sim showed at the planned tick, the attacker and the moves.

## 3. What works

At 120 BPM with the pack (2400 ticks, seed 7, the test): 32 exchanges, all 32 contacts on their beat tick, every kind shown as planned (hit, trade, clank,
shield, spot dodge and roll, 5-7 each), 0 checksum misses, 0 plan misses, 3 repositioning resets (one at the start: the spawn points are past +-58); the same
seed gives the same exchange log. Over 4 seeds x 3600 ticks at 90, 120 and 150 BPM, with and without the pack and each of its groups (tables below): every
exchange on its beat tick, about 190-210 exchanges a run of 4, 0 checksum misses. The first goal (every exchange within +-1 tick of its beat at 120 BPM) is met
with 0 ticks of error.

`/tmp/smashengine/rhythmfight/strip_120.png` (not in the repo): one frame of each kind at its contact tick (hit, roll, trade, shield, clank, spot dodge).

Doesn't work / not yet:
- About 10-15 % of the picked kinds fall back to a hit (no response found against the first 8 attacks; the log does not yet say which kind was asked for).
  The hard ones by construction: a clank needs the two hitboxes to meet before either reaches a body, and a trade or clank needs the defender to face the
  attacker (it stands still until its own move).
- An exchange takes 2.3-3 beats at 120-150 BPM (`--rf-every 1`, an exchange on every beat, misses most beats): the cycle is ~22 ticks from the decision state
  to the contact (half of it the wait that puts the contact on the beat) and ~45-50 from the contact to both fighters free again (hitstun, the dodge's or
  shield's end, the move's end lag). The pack shortens the second part only a little.
- No sub-tick timing: a contact is on a tick; a beat at a fraction of a tick (e.g. 128 BPM) is rounded.

## 4. Tuning instead of speed

The pack (`RfConfig.pack_params`, `pack_groups`; lab-mode commits to `World.params` at the match's first decision tick, so every snapshot and rollout has
them): per fighter `dash_initial_velocity` x1.3, `dash_max_velocity`, `ground_max_horizontal_velocity`, `walk_max_vel`, `walk_accel_base` x1.35 (SPEED);
`jump_startup_time` - 1, at least 2 (JUMPSQUAT); `normal_landing_lag` and the five `landingair*_lag` x0.5 and `rule.landing.lag_mul` 0.5 (LANDING). Turbo
Mode (`pack_turbo`): `World.rules.turbo = 1 | 2` (a hit or a shield hit frees the attacker at once).

Measured (`frontend_rhythmfight --ablate --seeds 4` and `--table --every 2 --seeds 4`, 3600 ticks each): exchanges in 4 x 3600 ticks, the share on the beat
tick, beats an exchange (the gap from one exchange's beat to the next), fallbacks, and the cycle (decision to contact, the wait in it, contact to free).

Each exchange on the earliest beat it can reach (`--every 0`), each of the pack's groups alone:

| BPM | pack | exchanges | on the beat tick | beats an exchange | fallbacks | `every` misses | cycle: decision->contact / wait / contact->free (ticks) |
|---|---|---|---|---|---|---|---|
| 90 | none | 192 | 192 (100%) | 1.85 | 17 | 0 | 24.6 / 13.3 / 48.7 |
| 90 | speeds | 184 | 184 (100%) | 1.89 | 31 | 0 | 24.8 / 12.9 / 50.2 |
| 90 | jump squat | 190 | 190 (100%) | 1.85 | 17 | 0 | 25.7 / 13.2 / 48.1 |
| 90 | landing lag | 201 | 201 (100%) | 1.76 | 13 | 0 | 25.3 / 13.4 / 44.3 |
| 90 | params | 188 | 188 (100%) | 1.89 | 31 | 0 | 25.7 / 13.2 / 49.2 |
| 90 | turbo | 196 | 196 (100%) | 1.81 | 24 | 0 | 24.3 / 12.3 / 47.4 |
| 90 | params+turbo | 187 | 187 (100%) | 1.89 | 24 | 0 | 26.7 / 14.1 / 47.8 |
| 120 | none | 186 | 186 (100%) | 2.54 | 31 | 0 | 21.7 / 10.0 / 53.1 |
| 120 | speeds | 191 | 191 (100%) | 2.50 | 31 | 0 | 22.0 / 10.3 / 51.8 |
| 120 | jump squat | 191 | 191 (100%) | 2.47 | 22 | 0 | 22.9 / 9.6 / 50.2 |
| 120 | landing lag | 204 | 204 (100%) | 2.32 | 24 | 0 | 21.8 / 9.6 / 46.6 |
| 120 | params | 197 | 197 (100%) | 2.40 | 22 | 0 | 21.0 / 9.7 / 49.9 |
| 120 | turbo | 190 | 190 (100%) | 2.47 | 25 | 0 | 22.8 / 10.3 / 50.8 |
| 120 | params+turbo | 200 | 200 (100%) | 2.36 | 24 | 0 | 22.6 / 10.7 / 47.0 |
| 150 | none | 192 | 192 (100%) | 3.08 | 42 | 0 | 20.1 / 7.9 / 53.3 |
| 150 | speeds | 197 | 197 (100%) | 2.99 | 38 | 0 | 19.4 / 8.2 / 52.5 |
| 150 | jump squat | 206 | 206 (100%) | 2.84 | 21 | 0 | 18.0 / 6.8 / 49.6 |
| 150 | landing lag | 205 | 205 (100%) | 2.86 | 27 | 0 | 19.5 / 7.8 / 48.6 |
| 150 | params | 203 | 203 (100%) | 2.91 | 22 | 0 | 19.7 / 8.6 / 49.3 |
| 150 | turbo | 200 | 200 (100%) | 2.94 | 32 | 0 | 19.6 / 7.1 / 50.5 |
| 150 | params+turbo | 208 | 208 (100%) | 2.84 | 22 | 0 | 19.9 / 8.0 / 47.4 |

An exchange every 2 beats (`--every 2`: the beat two after the previous contact, a miss when it can't be reached, then the earliest):

| BPM | pack | exchanges | on the beat tick | beats an exchange | fallbacks | `every` misses | cycle: decision->contact / wait / contact->free (ticks) |
|---|---|---|---|---|---|---|---|
| 90 | none | 163 | 163 (100%) | 2.16 | 22 | 23 | 35.9 / 23.7 / 49.1 |
| 90 | params | 157 | 157 (100%) | 2.27 | 28 | 30 | 38.4 / 24.9 / 49.7 |
| 90 | turbo | 164 | 164 (100%) | 2.17 | 24 | 22 | 36.7 / 24.6 / 50.1 |
| 90 | params+turbo | 159 | 159 (100%) | 2.23 | 24 | 30 | 40.7 / 27.2 / 46.2 |
| 120 | none | 182 | 182 (100%) | 2.61 | 31 | 76 | 25.2 / 12.9 / 51.1 |
| 120 | params | 188 | 188 (100%) | 2.52 | 28 | 56 | 25.9 / 13.5 / 48.1 |
| 120 | turbo | 181 | 181 (100%) | 2.63 | 25 | 74 | 27.2 / 14.6 / 50.2 |
| 120 | params+turbo | 186 | 186 (100%) | 2.56 | 31 | 58 | 26.7 / 13.9 / 49.1 |
| 150 | none | 198 | 198 (100%) | 2.98 | 31 | 111 | 20.0 / 8.5 / 50.2 |
| 150 | params | 194 | 194 (100%) | 3.04 | 34 | 108 | 21.5 / 9.8 / 50.9 |
| 150 | turbo | 196 | 196 (100%) | 3.02 | 31 | 106 | 20.8 / 8.5 / 50.7 |
| 150 | params+turbo | 196 | 196 (100%) | 3.02 | 40 | 100 | 20.7 / 8.5 / 50.6 |

**What mattered.** Exactness does not need the pack: the search's wait puts every contact on its beat with or without it (100 % in every row). What the
pack changes is how often an exchange can happen, and only a little: the cycle is dominated by the ~45-53 ticks from the contact to both fighters free again
(hitstun, a dodge's or shield's end, the move's end lag), which the pack barely touches. The landing lag is the one group that helps on its own every time
(contact to free 3-6 ticks shorter, beats an exchange 1.85 -> 1.76 at 90 BPM, 2.54 -> 2.32 at 120, 3.08 -> 2.86 at 150; +5 %, +10 %, +7 % exchanges). Faster
movement and a shorter jump squat are within the run-to-run noise (the approach is a small part of the cycle and the search already picks the dash length;
a faster dash overshoots as often as it arrives sooner). Turbo Mode frees the attacker right after its hit, but the defender's hitstun still bounds the
cycle (the next exchange has the other fighter attack), so it helps little. In the `--every 2` pattern the whole parameter pack cuts the missed beats at 120 BPM
(76 -> 56 of ~185) and 150 BPM (111 -> 100 with Turbo) but not at 90 BPM, where two beats (80 ticks) already cover the cycle. The noise is real: one seed's
path diverges from another's at the first different choice, so the tables sum 4 seeds; differences under ~5 % are not a signal.

## 5. Audio: the hit sound's peak on the beat

The beat is a click on each beat's tick (the beat combo's `app_audio_click`, on the match mixer; the stage's own music stays off). An offline run
(`--screenshot ... --audio-wav F`) measures every game sound off the mixer's capture: each voice's dry output, attributed to its sound event (the voice's
start order, `app_audio_set_capture_voice`, tells a voice that began before its event from one the event started: Melee's adapter hands a playing voice to a
reused instance). Per sound id it keeps the LEAD: the frame of its loudest sample after the first frame of its event's tick, cached in
`<cache>/melee/rhythmfight_sounds.txt` (or `$SM_RF_SOUNDS`; derived timing, not audio). The exchange's hit sound is the loudest game sound started at its contact
tick (dodges have none).

Measured at 120 BPM (seed 1, 3600 ticks, `/tmp/smashengine/rhythmfight/measure120.wav`, not in the repo):
- **The onset:** 0 to 6.5 ms after the click. Melee's adapter runs its sound scripts on its own 5 ms clock (`melee_audio.c`), so a voice starts on the next
  script slot after its tick's first frame; a script's later voices come 5 ms apart.
- **The peak:** median +45 ms after the click, 7 of 34 hit sounds within half a tick (8.3 ms), the rest up to +500 ms. The common hit sounds (86, 87, 106, 158, 159, 164,
  165) are layered scripts: a short crack, then a body that is often louder 28-48 ms in (sound 87: 116 ms; 113: 249 ms). When two layers are nearly as loud the
  loudest frame flips between them from one play to the next (sound 165: +0.2 ms once, +40 ms another time, +500 ms a third), so "the peak" of such a sound
  is not one number.

**The correction: the contact plan moves, not the sound** (`--rf-align`, `RfConfig.align_peaks`). The lookahead knows which sounds a contact starts (the scratch
Sim's event sink records the `MELEE_EV_SFX` events of the contact's tick). With the loudest known sound's lead L ms, the plan's contact goes round(L / 16.67)
ticks before the beat: the plan's leading idle ticks are cut by that much and the contact is verified there. The sound is presentation and the contact is sim;
moving the sound instead would mean starting it before the sim emits it (it is not known yet at that tick without the lookahead's events) or skipping its
first 40 ms (its attack). Results, same seed: 27 of 33 hit sounds moved, their peaks a median 0.1 ms and a mean |7.1| ms from the click (-6.7 to +44.9), 23 of 27 within half a tick;
all 33: 26 within half a tick (was 7), median +0.2 ms (was +45). The 4 moved ones outside are the layered sounds whose loudest frame was another layer this
time. 5 could not move (fewer idle ticks at the plan's start than the lead) and stay on the beat, peaks after it.
With alignment on, the contacts are by design 1-15 ticks before the beat (47 % on the beat tick: the dodges, the unmeasured and the unmovable ones), every one on
its planned tick. Without `--rf-align` the contacts are on the beat and the peaks after it, as measured above.

`/tmp/smashengine/rhythmfight/align120.wav`: the aligned render (the clicks and the hit peaks together), its report in `align120.txt`.

## 6. Determinism and rollback

The plan is a function of the decision state's snapshot and the conductor's seeded state (the kind bag, the variety score). The conductor writes the live
world only between ticks and only at a decision tick (the pack once at the start, the percent and position patches), as the beat combo does: local play only.
A session could run it under rollback if the conductor's state became part of the World (or were re-derived from it) and its writes became commits; not done.
The sim itself is untouched: no game code changed, so no synced state changed.

## 7. What's next

- **Player input.** The plans are the chart: each exchange's contact tick and kind are known a few beats ahead. A player's press (attack, shield, dodge) would be
  judged against the planned tick (the timing test's judge), a hit keeping the plan, a miss handing the exchange to a planned whiff (the defender's response
  dropped, or the attacker's input withheld) from the same decision state.
- **Specials and grabs:** more candidates (a grab's contact is the catch; a throw's release a second contact), and the defender's grab out of shield.
- **Denser exchanges:** let the attacker string a second exchange while the victim is in hitstun (the beat combo's true links), or plan from states where only
  the next attacker is free.
- **Other games:** the candidates' inputs are generic, but the free-state tests, the dodge inputs and the sound event kind are Melee's; a per-game table of
  those would let SSB64, Brawl, Smash 4 and Ultimate run it. (Built: §16, the table and SSB64.)
- **Sound:** a perceptual onset (the first frame at half the peak) is likely a better anchor than the loudest frame for layered hit sounds; a per-sound
  measurement averaged over plays; sub-tick alignment by delaying the click by the remaining fraction.

## 8. A contact on every beat (PB-RHYTHM-FIGHT2, 2026-12-01)

The first pass placed every contact exactly but managed one every 2.3-3 beats: it planned only from a decision state (both fighters free on the ground)
and so waited out the 45-53 ticks of hitstun, shield stun, dodge ends and end lag after each contact, the defender stood still in the rollouts, and
fighters past +-58 were teleported back. The second pass changes the mode's rules, the planner and the movement. (§2's decision states, the +-58 reset
and §3's cycle numbers describe the first pass.)

### 8.1 The act-out rules (mode-only parameters)

Six rule parameters (`rule.act.*`, research/rules/knobs.md part 3; Melee's `melee_act_cancel` in pass 3, after Turbo Mode's cancels), committed to
`World.params` at the match's start by the mode only (`RfConfig.rules`, `--rf-rules`): each names the frame of a lag status (frames since entering it,
hitlag included) from which a NEW input leaves it through the gates the status's own IASA runs once the lag is over (Wait's on the ground, Fall's in
the air; ftCo_Damage_IASA runs exactly those when hitstun ends). That is the game's own mechanism moved earlier, not a teleport of state, and the game's
speed is untouched (60 ticks a second). The values the mode sets and why:

| rule | frame | why it's needed |
|---|---|---|
| `rule.act.hitstun` | 12 (`--rf-hitstun`) | the victim counter-attacks, shields or dodges on the next beat; 12 frames from the hit keep the hitlag shake and a few frames of the flinch visible |
| `rule.act.shieldstun` | 0 | a shielded defender attacks back on the next beat (shield stun, the release and the held shield all left at once) |
| `rule.act.landing` | 1 | aerials, wavelands and wavedashes land into an action |
| `rule.act.dodge` | 10 | a dodger acts on the next beat; 10 frames keep the dodge readable |
| `rule.act.getup` | 0 | downed / tech statuses don't eat beats |
| `rule.act.rebound` | 6 | a clank's rebound shows its recoil, then both act |
| end lag | Turbo-always (`World.rules.turbo & 4`, on hit and whiff) | the attacker strings or repositions right after its move |

The cancel needs a new input (a press, a trigger, a stick leaving its deadzone), so the planner places inputs on the tick each fighter can act
(`melee_act_window` reads the World's own edits, so it agrees outside a tick). All rules default to -1 (the game's own): no other mode, trace or
replay sees them.

### 8.2 Planning through the exchange

An exchange's script now ends on its contact tick; the next one starts on the tick after, from the state the lookahead predicted there (both still in
hitlag, the victim in hitstun, the defender in shield stun, the attacker in its end lag). The plans form a chain, up to 3 queued ahead of the live tick,
each checked against the live checksum when it starts (0 misses in every run). From each start the planner:
1. probes when each fighter can first act (left alone), and when it can act on the ground: an airborne fighter wavelands (an air dodge straight down) on
   that tick or at the top of its flight, whichever lands it sooner; their predicted paths are kept;
2. wants the next beat after the previous contact (`--rf-every N`: N beats), a later one only when nothing reaches it (a missed beat);
3. searches BOTH fighters: the defender's movement while the attack comes (toward the stage's centre when it is out by an edge, closer when far, apart
   when on top of each other, otherwise a mix of walk / wavedash / dash back / stand; a short walk first when a trade needs it facing the attacker), and
   against each the attacker's candidates, each fitted so its first hit lands on the target tick (the start shifted, verified, no other contact first);
4. the defender's response (shield, spot dodge, roll, its own normal for a trade or clank) as before, cut in over its movement;
5. finishes each plan that holds through a tail past the contact (nobody leaves the stage) and scores its AFTERMATH: both near the centre, near each
   other, on the ground, and able to act on the ground within 0.6 beat. Up to 5 holding plans are compared; when none is good (both acting on the ground
   within 3/4 beat, nobody past 55) more attacks are fitted (up to 16). Launches are what lose beats, and this keeps them rare;
6. falls back: the planned kind as a hit, the other fighter as attacker, the next beat, and last an idle beat.

### 8.3 Movement instead of teleports

The attacker's candidates: the normals where it stands (a turn when the other is behind), short-hop aerials, aerials at once when airborne, dashes and
runs of 3-34 ticks and targeted dashes (the length that covers the way to where the defender will be at the target on its predicted path, less the move's
reach, from a dash-and-run distance table measured per port at the start), wavedashes in and out (out when too close), walks, full hops with an aerial,
and juggles of an airborne defender (up aerial / nair out of a hop, a dash into usmash or utilt under it). The only remaining position patch is a last
resort (a fighter past +-76 or below the stage at a start, or 4 idle beats in a row); it is logged and counted as a teleport. The percent reset now comes
at 20 % (it moves nobody; lower percents keep launches short).

### 8.4 Measured

`frontend_rhythmfight --rate --seeds 3 --seed 1` (2400 ticks each, seeds 1-3, Fox vs Marth on FD, all rules and the pack). Beats with a contact: from the
first exchange's beat to the last one's, a contact on its planned tick; bars: whole bars by how many of their 4 beats have one.

| BPM | beats with a contact | bars 4/4 / 3/4 / 2/4 / 1/4 / 0/4 | contacts on their planned tick | fallbacks to a hit | missed beats / idle | teleports | checksum misses |
|---|---|---|---|---|---|---|---|
| 90 | 164 / 174 (94.3 %) | 32 / 10 / 0 / 0 / 0 | 164 / 164 | 6 | 10 / 0 | 0 | 0 |
| 120 | 213 / 230 (92.6 %) | 42 / 11 / 3 / 0 / 0 | 213 / 213 | 7 | 12 / 4 | 0 | 0 |
| 150 | 260 / 291 (89.3 %) | 48 / 17 / 7 / 0 / 0 | 260 / 260 | 28 | 13 / 9 | 0 | 0 |

The first pass, for comparison: 2.54 beats an exchange at 120 BPM (~39 % of beats), 1.85 at 90, 3.08 at 150, and repositioning teleports in most runs.
The test's run (120 BPM, seed 7): 69 of 76 beats (91 %), 13 bars 4/4, every kind shown as planned (hit 16, trade 11, clank 10, shield 11, spot dodge 11,
roll 10), approaches stand 28 / walk 5 / dash 26 / wavedash 10, the attacker moving 13.9 units on average to its contact (63 at most), 0 teleports.

**Ablation** (`--ablate --bpm 120 --seeds 3 --seed 1`; each row one change from "all"; the run-to-run noise is about +-3 points):

| change | beats with a contact | fallbacks to a hit |
|---|---|---|
| all | 92.6 % | 7 |
| hitstun rule off | 95.2 % | 45 |
| shield rule off | 89.2 % | 15 |
| landing rule off | 82.7 % | 39 |
| dodge rule off | 91.3 % | 29 |
| getup rule off | 90.9 % | 21 |
| rebound rule off | 87.9 % | 14 |
| end lag (Turbo-always) off | 86.1 % | 58 |
| pack params off | 94.8 % | 14 |
| Turbo off (end lag too) | 86.1 % | 58 |
| everything off (planning through alone) | 75.5 % | 61 |

What mattered: planning through the exchange is most of the gain by itself (75 % of beats with no rule changed, against ~39 % before). Of the rules, the
landing cancel (-10 points), Turbo-always's end-lag cancel (-6.5) and the rebound cancel (-5) carry the rate; the shield rule a little. The hitstun rule
does not raise the rate (the attacker can simply hit the victim again while it is in hitstun: strings) but it is what lets the victim answer: without it
the planned kind falls back to a hit 45 times instead of 7, so trades, shields and dodges on consecutive beats come from it. The dodge and getup rules are
the same story at a smaller scale. The parameter pack (speeds, jump squat, landing lag) is within the noise now: the landing rule supersedes its landing
lag and the targeted dashes pick the length whatever the speed. The hitstun frame (8 / 10 / 12) moves the rate within the noise.

**What still loses beats: launches.** A smash, a dash attack or a trade at even 0-20 % can send a fighter up for 40-60 ticks (Melee's knockback velocity
keeps carrying it through an air dodge); neither fighter can then reach a contact on the next beat, and the beat is missed (most of the fallbacks and
misses at 150 BPM). The aftermath score avoids them when a non-launching plan exists. Untried: a knockback multiplier for the mode (no Melee knob exists),
fast falls, and juggles planned from the victim's side (an aerial out of hitstun at the attacker).

**Audio (`--rf-align`)**, 120 BPM seed 7, 2430 ticks (`/tmp/smashengine/rhythmfight2/plain120.wav`, `align120.wav`, reports beside them, not in the repo):
without it the hit sounds peak +42 ms after the click on average (45 sounds); with it +19 ms (44 sounds), 12 contacts moved before the beat, 5 couldn't
be. Fewer move than in the first pass: the chained plans have little idle time to give back, so alignment refits the same attack and response at the
earlier tick, which often doesn't hold.

**Planning cost:** 4,500-6,700 rollout ticks a plan (~3 ms a game tick on average with the 400-tick budget a tick; the first plan, and a plan the queue
runs out on, is one hitch of up to ~200 ms).

Captures (headless, not in the repo): `/tmp/smashengine/rhythmfight2/strip_120.png` (16 consecutive beats from match tick 180 at 120 BPM, seed 7, each at
its beat tick; two of them are the beats this run missed), `motion_120.png` / `motion_120.gif` (every 3rd tick from match tick 186 to ~280: a roll, a
trade, a shield, a dash in, a clank).

### 8.5 Determinism and synced state

The plan is still a function of the World and the seed (the chain's starts are snapshots; the same seed gives the same exchange log; 0 checksum misses).
The Melee sim gained `melee_act_cancel` (pass 3) and the registry six entries; with the rules at their sentinel nothing changes and the World's layout is
the same. The parameter registry grew, so the coordinator should bump NETPLAY_BUILD_ID.

## 9. Fighting in the air (PB-RHYTHM-FIGHT3, 2026-12-02)

The second pass lost its remaining beats to launches: once a fighter was sent up, neither one had a plan that met on the next beat, and the 20 %
heal limit was what kept launches short. The third pass makes aerial exchanges first-class, chases launched fighters, adds the mode's air params and
raises the heal limit to 80 %.

### 9.1 The planner in the air

- **Air acts** (`MV_AIR`): a short or full hop (or none, when the fighter is already airborne), a running jump (a dash first), the stick held toward
  (or away from) the other fighter, a double jump, a fast fall, then an aerial (neutral, forward, back, up, down: the one the sides call for).
- **Aiming at a flight**: the probe records both fighters' paths left alone (no waveland: a launched fighter's knockback). A grounded attacker picks the
  tick of its jump table (measured per port at the start: a full hop, and a full hop with a double jump) where it reaches the defender's predicted
  height, less the aerial's reach (up air from under it, neutral and forward air level, down air from above); an airborne one drifts, double jumps up
  or fast falls onto it. `fit_air` fixes the aerial's press so its first active frame is the beat and searches the act's start around the aimed one
  (+-3, +-6 ticks; a contact a tick or two off moves the press), since an air act's geometry depends on when it starts.
- **The launched fighter answers**: as the attacker (the conductor alternates) it presses an aerial at the chaser from where it flies; as the defender
  its movement is a fast fall from the top of its flight, a waveland, a double jump toward the attacker, or a double jump back toward the centre when it
  is out by a ledge; its trade answer is an aerial pressed in the air, its dodge an air dodge (the waveland dropped). Melee has no aerial clanks, so
  clanks stay on the ground.
- **The aerial preference** (`RfConfig.aerial_bias`, 1.0): aerials are tried first and an aerial exchange's aftermath scores higher, so about half of the
  exchanges have an aerial in them.
- **Metrics**: a launch is a contact that puts a fighter in tumble (DamageFly) or leaves it more than 15 units up 20 ticks later; a beat lost to a launch
  is an empty beat right after one (before the next contact); `chased` counts contacts on the beat right after a launch.

### 9.2 The mode's air params and the heal limit

All for the match only (`RfConfig.air`, `--rf-air MASK`, each switchable): extra mid-air jumps (+1, `--rf-air-jumps`), air speed and drift acceleration
x1.4 (`--rf-air-speed`), air friction x0.5 (`--rf-air-friction`) as lab commits of each fighter's own attributes (`max_jumps`, `air_drift_max`,
`air_drift_stick_mul`, `aerial_drift_base`, `aerial_friction`), and knockback x0.7 (`--rf-kb`; the new registry rule `rule.kb.mul`, Melee's
knockback_p, 1 the game's own: research/rules/knobs.md part 4). The heal limit is `--rf-heal PCT` (`RfConfig.heal_pct`), 80 by default.

### 9.3 Measured

`frontend_rhythmfight --rate --seeds 3 --seed 1 --fighters F marth` (2400 ticks, seeds 1-3, FD, defaults). Beats with a contact (on its planned tick),
launches, beats lost after a launch / after another contact, the share of exchanges with an aerial, teleports.

| matchup | BPM | before (§8 code, heal 20) | after (heal 80) | launches | lost to launches before -> after | aerial before -> after | teleports |
|---|---|---|---|---|---|---|---|
| Fox vs Marth | 90 | 94.3 % | 100.0 % | 1 | 6 -> 0 | 25 % -> 64 % | 0 |
| | 120 | 92.6 % | 98.7 % | 4 | 8 -> 1 | 20 % -> 45 % | 0 |
| | 150 | 89.3 % | 94.8 % | 11 | 14 -> 11 | 15 % -> 38 % | 0 |
| Bowser vs Marth | 90 | 89.6 % | 93.1 % | 11 | 14 -> 6 | 28 % -> 70 % | 0 |
| | 120 | 77.5 % | 96.1 % | 12 | 43 -> 5 | 22 % -> 46 % | 0 |
| | 150 | 78.1 % | 93.1 % | 28 | 51 -> 17 | 23 % -> 32 % | 1 |
| Peach vs Marth | 90 | 89.7 % | 97.7 % | 13 | 12 -> 2 | 17 % -> 52 % | 0 |
| | 120 | 85.7 % | 93.9 % | 14 | 21 -> 7 | 14 % -> 38 % | 0 |
| | 150 | 82.2 % | 93.1 % | 36 | 39 -> 15 | 16 % -> 33 % | 1 |

("Before" is the §8 planner with its 20 % heal limit; at 60 % with no air work it fell to 85.7 / 76.6 / 78.8 % at 120 BPM.) Every contact is on its
planned tick and there are no checksum misses in any run.

**The heal-limit curve** (120 BPM, 3 seeds; beats with a contact for Fox / Bowser / Peach vs Marth):

| heal limit | kb x0.7 (the default) | kb x1.0 |
|---|---|---|
| 20 % | 99.6 / 96.1 / 98.7 | 99.1 / 90.0 / 90.5 |
| 40 % | 99.6 / 98.3 / 96.5 | 94.4 / 89.1 / 88.7 |
| 60 % | 99.6 / 94.8 / 96.1 | 93.9 / 83.9 / 86.1 |
| 80 % | 98.7 / 96.1 / 93.9 | 90.9 / 80.0 / 87.3 |
| 100 % | 97.8 / 93.1 / 93.9 | 90.9 / 79.2 / 82.7 |
| 150 % | 94.4 / 92.2 / 86.1 | 85.2 / 75.8 / 73.0 |

With the knockback scale the rate holds above 93 % up to 100 %; 80 % is the default (the user asked for 60-80; at 100 % Bowser and Peach start to lose
beats to launches, at 150 % all three do).

**Ablation** (`--ablate --bpm 120 --seeds 3`, each row one change from the defaults; noise about +-3 points):

| change | Fox | Bowser | Peach |
|---|---|---|---|
| all | 98.7 % | 96.1 % | 93.9 % |
| air jumps off | 98.7 | 96.1 | 92.6 |
| air speed off | 98.3 | 94.4 | 93.1 |
| air friction off | 97.8 | 95.2 | 94.4 |
| kb scale off | 90.9 | 80.0 | 87.3 |
| all air params off | 92.2 | 77.5 | 74.0 |
| hitstun rule off | 94.8 | 90.9 | 90.5 |
| shield rule off | 98.3 | 89.2 | 94.4 |
| landing rule off | 95.7 | 90.0 | 92.2 |
| end lag (Turbo-always) off | 90.0 | 71.9 | 86.6 |
| pack params off | 99.1 | 91.3 | 92.6 |
| everything off | 62.2 | 47.2 | 54.6 |

What mattered: the knockback scale carries most of it at an 80 % heal limit (launches 3x rarer); with it off the air planner still chases (15-22 contacts
right after a launch at 120 BPM) but launches past the stage's middle can't be met on the next beat. Air speed and friction help a little together (all
air params off is worse than the kb scale alone off), and the extra jump is within the noise: the planned acts use at most the fighter's own double jump.
The aerial preference (1.0 against 0.5, heal 60) took the aerial share from 24-40 % to 39-53 % at the same rate. The air planner by itself (before the kb scale and the
preference, heal 60) took Bowser from 71 % to 82-84 % at 120 BPM.

**Cost**: 4,400-7,200 rollout ticks a plan, 4-7 ms a game tick on average (Peach's longer floats cost most), the first plan one hitch of ~200 ms.

**What still loses beats**: launches at 150 BPM (a beat is 24 ticks: a tumble's hitstun act-out at frame 12 leaves too little to meet), a fighter sent
past a ledge (rare: 0-1 last-resort teleports in 9 runs at 150 BPM), and kinds that can't happen in the air (shield, clank) falling back to hits.

Captures (headless, not in the repo): `/tmp/smashengine/rhythmfight3/strip_120.png` (16 consecutive beats from match tick 180, Bowser vs Marth at
120 BPM, seed 7, each at its beat tick), `motion_120.gif` / `motion_120.png` (every 3rd tick from match tick 390: a trade, a nair on a jumping Marth,
an air chase), `bowser_marth_120.wav` (the run's sound with the clicks, 2460 ticks; its report beside it in `app_wav.txt`).

## 10. Chart targets: a contact on every note (PB-RH-CHARTFIGHT, 2026-12-08)

The player's request: "let's see how our rhythm-fight test meshes with our rhythm charts now. In the preview window have the option to preview the
fight as well, with fighters (two fighters). Instead of the hits being on BPM, they'll be on every note of the chart. If notes are too close
together (i.e. the chart has you hit multiple buttons at the same time), combine them into one effective hit."

### 10.1 The conductor on a list (`RfConfig.list`, `rhythmfight_set_targets`)

In list mode the beat grid is replaced by an explicit, sorted list of match ticks (beat n is the list's n-th tick); everything that planned for "the
next beat" plans for the next target, unchanged otherwise (the same candidates, responses, act-out rules, pack and air params). What differs:
- **The aftermath's horizon** is the gap from the job's target to the one after it (clamped to 12..60 ticks; 40 after the last), where the grid used
  the beat length: a plan's tail, its "back on their feet in time" score and its `good` test look as far as the next note, not a fixed beat.
- **Skips, not drift.** A target that can't be reached from where the chain is (before both fighters can act) is skipped for the first one that can;
  a target with no plan (both attackers tried) moves the job to the next target; failing that too, both stand to it (an idle plan, a missed target).
  The conductor never aims at a tick that isn't on the list. Past the last target it plans nothing more and both pads go neutral.
- **Rests.** A target more than `RF_REST_GAP` (150) ticks from an exchange's start is preceded by a REST: both stand until `RF_REST_LEAD` (90) ticks
  before it, then it is planned as usual (a plan is at most a script's 420 ticks long; a song's silence can be any length). A rest isn't an exchange: it
  isn't logged or counted and it doesn't count toward the last-resort reset's idle beats.
- **Stats** (`RfStats`): `notes` given, `targets` after merging, `merged` (notes absorbed), `due` (targets whose tick has passed), `landed` (a contact
  on its planned tick) and `targets_missed` (due - landed). `rhythmfight_set_targets` replaces the list at any time: the exchange log and the stats
  start over and the next step plans again from the live state (the fighters stay where they are; the measured tables and sound leads are kept).

The BPM path is untouched: `frontend_rhythmfight`'s checks pass as before and its exchange log at 150 BPM (1500 ticks, `--log`) is identical line for
line to the one before this change.

### 10.2 Merging notes (`rhythmfight_merge_targets`, `RF_MERGE_GAP` = 15 ticks)

**The rule:** deterministic and greedy from the start. The first note is a target; it absorbs every following note less than the gap after ITS OWN
tick; the next note not absorbed starts the next target. So a chord (several lanes on one tick) is one target; a run closer than the gap becomes
targets the gap or more apart (a run 6 ticks apart at gap 15: targets on 0, 18, 36, ...); a note exactly the gap after a target is a target of its own.
The gap is measured from the target's first note, not from the last note it took in, so a long fast run can't chain into one endless target.
**The anchor** is the first note's tick: in a chord or a flam it is the onset the ear hears as the hit, and in a run it is where the burst starts. A
"strongest note" anchor would need a notion of accent the chart doesn't have (notes have lanes and times only); a centre anchor would put the contact
after a note the player has already heard. Notes are converted to ticks as the takes preview's judge does (round(ms x 0.06)), so two notes a few ms
apart usually share a tick anyway.

**The gap: the conductor's measured limit.** `app_chartfight --gaps --seeds 3` runs the conductor on uniform target lists (40 targets, merging off,
Fox vs Marth on FD, seeds 7-9) at each spacing:

| spacing (ticks) | 8 | 9 | 10 | 11 | 12 | 13 | 14 | **15** | 16 | 17 | 18 | 19 | 20 | 22 | 24 | 26 | 28 | 30 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| landed | 67 % | 73 % | 65 % | 74 % | 73 % | 73 % | 79 % | **92.5 %** | 87 % | 92.5 % | 92.5 % | 89 % | 88 % | 94 % | 93 % | 95 % | 97 % | 97.5 % |

Every landed contact was exactly on its target (0 off in every row), and the conductor does chain contacts as close as 8 ticks (strings while the
victim is in hitstun), but below 15 ticks it holds only two targets in three or four: the exchanges after a launch, a shield or a dodge need
15 or more. From 15 up the rate is that of the 120 BPM grid (§9.3), so 15 ticks (250 ms; quarter notes at 240 BPM) is the smallest gap at which a
merged target is about as safe as a beat; it agrees with the BPM demo's fastest tempo that holds (240 BPM: 93 % of beats; 300 BPM, 12 ticks: 66 %).
It is a named constant and a lab-style setting in the studio's fight settings (1..60 ticks), so a charter can trade merged notes for missed ones.

### 10.3 Measured

`app_chartfight --chart PATH --seed S` (the chart only parsed; Fox vs Marth on FD, the conductor's defaults, the song "starting" 3 s after the
conductor's tables are measured, as the studio's lead-in):

| chart | notes | targets (merged) | landed of due, seeds 1 / 2 / 3 | contacts off their target |
|---|---|---|---|---|
| `data/rhythm/fight_test.toml` (the test chart: quarter notes with chords, a 12-tick run, a 6-tick run, a 4 s rest, 20-tick and 15-tick runs, near-chords) | 87 | 63 (24) | 61 / 62 / 61 of 63 (97-98 %) | 0 |
| a player's chart (Flat Zone 2, 125 notes as of the run: 380 ms pulses, chords, STICK + CSTICK pairs 7 ms apart, 180 ms pairs, holds) | 125 | 104 (21) | 102 / 100 / 98 of 104 (94-98 %) | 0 |
| the same, Bowser vs Marth | 125 | 104 (21) | 101 / 98 / 98 of 104 (94-97 %) | 0 |
| the same at gap 1 (only same-tick chords merged) / gap 10, seed 7 (88 notes then) | 88 | 80 / 77 | 74 of 80 (92.5 %) / 75 of 77 (97.4 %) | 0 |

The test (`app_chartfight`, seed 7): 62 of 63 landed, every contact on its planned tick and that tick a merged target, no checksum or plan misses,
no last-resort reset, nothing planned past the last target, the same exchange log twice; and the merge rule's unit checks.

**The studio preview, live** (headless, the dummy audio driver, `$SM_RHS_LV_LIVE` with `$SM_RHS_FIGHT=fox,marth`, a copy of the player's chart, 40 s):
72 of 72 due targets landed, 0 checksum misses; each target's step ran within -8.0..+12.7 ms of its note on the song's render clock (median +0.7 ms,
59 of 72 within half a tick: the step is taken on the frame the clock reaches the tick's nearest start, `$SM_RF_PREVIEW_LOG`).

### 10.4 What doesn't work well

- **Dense passages lose notes to merging, by design:** a run of 8ths at 150 BPM (12 ticks) gives one contact per two notes; 16ths, one per three. The
  fight shows the passage's pulse, not each note. Without merging the conductor lands only about 70 % of such notes and drifts between strings and gaps.
- **15-20 tick runs** land 87-93 %: a launch or a dodge's end at that spacing still costs a target now and then (the §9 launches).
- **Long silences are rests:** both fighters stand from 1.5 s after a contact to 1.5 s before the next target. Movement or taunts there would read better.
- **Holds are taps:** a hold note's start is a target; its length isn't used (a held shield or a charged smash on a hold is an obvious next step).
- **The lane isn't used:** every target is an exchange of whatever kind the bag picks; a chart's A / B / stick notes don't choose the kind or the move.
- **A preview from the playhead** (no lead-in) can miss its first target or two while the first plan (one ~100-200 ms hitch) is made.

## 11. Sound gate (PB-RF-SOUNDGATE, 2026-12-08)

The player's request: "the biggest thing hindering the fight currently is the sound effects that aren't the ones that the algo is trying to target
to line up to the notes, its kinda noisy and not in rhythm with the notes. some of the clashes also have warmup sounds that interfere. ideally we
want to only play sound during and around each click."

**The rule (a time window, nothing else).** In the studio's fight preview each game sound's level is decided once, as its event spawns: full
level if the event's song time is within [target - before, target + after] of one of the conductor's targets (the armed notes merged with the
merge gap, exactly the list the conductor gets), else the "outside" level. Defaults: before 150 ms, after 300 ms, outside -24 dB (the slider's
bottom, -60, mutes). A sound keeps that level for its whole life: one that starts inside plays out whole, past the window's end; one that starts
outside stays down. The targets are known when the preview is armed, so the gate needs no lookahead. The event's song time comes from its match
tick and the armed origin, as the targets' ticks were mapped (`rh_fight_arm`). The note clicks and the fight's "click on every target" are not
game sounds and are never gated. No sound kinds, no planner change, no retiming: the gate is presentation only (nothing reaches the sim, netplay or
`NETPLAY_BUILD_ID`).

**Where.** The mixer has a per-voice `AuVoice.gain` (1 at start; apart from `vol`, which the game's adapter keeps rewriting) and an `on_start`
hook. `app_audio_set_event_shape` (audio.h) asks a callback for each game sound event's level (and, since §12, a start delay) as `fx_spawn` hands
it to the adapter, applies it to the voices the spawn started, and keeps it by the event's cause, so the voices Melee's adapter starts later on
its own 5 ms script clock (the layers of a hit sound, up to half a second in) take it in `on_start` through the adapter's `voice_cause`. The
frontend's own voices (the clicks, the song, the stems) carry tag 0 and are never touched; Melee's voice tags became the instance index + 1 for
that (they were the index, so instance 0 looked like an untagged voice). The app's callback is `rfp_event_shape` (main.c); the studio passes its
settings every frame through `RhStudioMatch.fight_sound`. UI: the fight controls (the Takes bar and the preview toolbar): "sound gate" (on by
default) and its "..." popup with the "before" / "after" ms drags and the "outside" dB slider (inline they overflowed the preview's toolbar);
saved in `<content>/rhythm/studio.toml` (`fight_sound_gate`, `fight_gate_before_ms`, `fight_gate_after_ms`, `fight_gate_outside_db`).

**Measured** (offline, the dummy driver: `$SM_RHS_LV=31500` with `$SM_RHS_FIGHT=fox,marth`, `$SM_RF_PREVIEW_SEED=7` (a fixed fight seed, added
for this), `--audio-wav`, which now renders an offline fight preview's game sounds tick by tick; `$SM_RF_GATE_LOG` logs every sound event's place).
The same fight with the gate off, on (-24 dB) and muted; the WAVs are the game sounds alone (the song doesn't play in an offline run). "Energy
started outside" is off minus muted (the same fight, so exactly the sounds the gate lowers):

| chart | targets | MELEE_EV_SFX events | started outside a window | their share of the game sounds' energy | energy in the time outside the windows, off / on |
|---|---|---|---|---|---|
| `data/rhythm/fight_test.toml` (dense: 63 targets in 28 s) | 63 | 325 | 18 (5.5 %) | 0.8 % | 1.2 % / 1.0 % of the total |
| a note a second (60 BPM, a 4 s rest) | 25 | 160 | 40 (25 %) | 3.0 % | 18.1 % / 17.4 % |

The gate works as specified (the 1.85 s before the first target: 1.5 to 0.01, -21 dB with the rounding; muted, 0), but it removes little: the sounds
that start away from every target are many (a quarter of them on the sparse chart: steps, landings, wind-ups) but quiet, and most of the energy in
the time between targets is the TAIL of sounds that started inside a window (a hit's layers and the victim's voice run well past 300 ms). At
ordinary note densities (500 ms or less apart) the windows (450 ms each) cover most of the song, so nearly every sound starts inside one.

**What's left.** The noise the player hears is mostly sounds that start inside a window: the wind-ups in the 150 ms before a contact, the
attacker's and victim's voices, and long tails. Telling those from the hit sound needs the sound's KIND (idea 2: classify the contact's hit sound
against the rest, e.g. by the rhythm fight's known hit-sound ids or the event's cause), not a wider or narrower window.

## 12. Snap: the hit sound delayed onto the note (PB-RF-SOUNDGATE, 2026-12-08)

The player's follow-up: retime the hit sound onto the note; up to one frame (16.7 ms) of drift between the sound and the picture is fine.

**The rule** (`RfConfig.snap_peaks`, `--rf-snap`; the studio's "snap hits" checkbox, `fight_snap_hits` in studio.toml, off by default). §5's
alignment moves the contact round(L / 16.67) ticks before the target (L: the plan's loudest known hit sound's lead), which leaves the peak up
to half a tick either side. Snap moves it ceil(L / 16.67) ticks, so the peak would come 0..16.7 ms EARLY, and delays that one sound (the plan's
`snap_sfx`, started on the contact tick) by the rest, k x 16.67 - L ms (`snap_ms`), so its peak is on the target's first frame. The delay is a
start delay on every voice of the event (`AuVoice.delay`, silent output frames before its first source frame, through the same event hook as
the gate): the sound shifts whole and its attack is never skipped. The plan is the only sim-side input and stays a function of the World, the
seed and the settings. A contact that can't move (too few idle ticks) is left as it is: no delay. The app asks `rhythmfight_snap_delay(tick, sfx)`
for each MELEE_EV_SFX; the studio turns alignment and snap on together (`rhythmfight_set_align`, from the next plan on).

**Measured** (`--rhythm-fight 120 --seed S --ticks 3600 --audio-wav`, Fox vs Marth on FD, the cached leads copied to `$SM_RF_SOUNDS`; rfaudio's
table of each exchange's loudest sound at its contact against its beat's first frame):

| seed | mode | hit sounds | median | mean abs offset | within 2 ms | within 8.3 ms | early (< -0.5 ms) | contacts moved: median, mean abs |
|---|---|---|---|---|---|---|---|---|
| 1 | no alignment | 77 | +47.1 | 58.9 | 0 | 0 | 0 | - |
| 1 | `--rf-align` (round) | 74 | +22.5 | 34.1 | 0 | 28 | 16 | 41: +2.3, 14.2 |
| 1 | `--rf-snap` | 80 | +27.1 | 31.3 | 13 | 33 | 13 | 57: +3.3, 15.7 |
| 2 | `--rf-align` (round) | 87 | +47.1 | 54.1 | 0 | 14 | 10 | 33: +20.3, 18.2 |
| 2 | `--rf-snap` | 75 | +24.0 | 36.4 | 16 | 29 | 8 | 51: +3.3, 16.9 |

Where the cached lead is right, snap lands the peak within a few ms: sound 106 (lead 9.7 ms) is -6.7 ms with round alignment (one tick early,
nothing to correct it) and +0.3 ms snapped; 112 +1.7 ms. What it can't fix: (1) **layered sounds** whose loudest frame flips between layers
from one play to the next (§5): 166's cached lead is 0.2 ms but it peaked at +31 ms every time here, so it moves one tick and is still 31 ms late;
86 and 158/159 differ from their leads by 3-27 ms the same way; (2) **the plan's sound isn't always the loudest one heard**: the plan delays the
loudest sound by the cached amplitude, the table measures the loudest by this play's peak; (3) **the adapter's 5 ms script clock** starts a
voice 0..5 ms after its tick, a phase that cycles over three ticks, so a fixed lead is good to about ±3 ms at best. Snap is never earlier than
round alignment by design, but the early ones in the table are cases (1) and (2).

**In the studio preview** (the test chart, seed 7, gate on): 29 sounds snapped; the conductor landed 54 of 63 targets with snap on against 62 of 63
without (no alignment): moving contacts earlier costs targets on a dense chart (the earlier tick is harder to reach right after the previous
exchange). That and the mixed accuracy above are why it stays off by default.

**What would make it better:** measured leads that hold (per-layer or median leads over several plays instead of the first play's; the
layered sounds' peak picked by a stable rule), delaying the sound the table actually hears (the loudest by measured peak, not cached amplitude),
and taking the script clock's phase off at the voice's start (the mixer knows the voice's start frame; the delay could be computed there against
the target's frame instead of from the tick).

## 13. The blob: one compact hit sound on each note (PB-RF-SOUNDBLOB, 2026-12-17)

The player's request: "make the sound effects align with the peaks of the hits better instead of being noisy, previously we tried a volume
reduction but it didn't work that well. voice lines are a problem, ideally we only play one 'blob' of a noisy sounds waveform that lands on
or close to the note".

**The rule (the default for `--rhythm-fight` and the studio's fight preview).** Around each note the listener hears one game sound, the
contact's HIT SOUND, cut to one compact burst whose attack is on the note to the output frame. Every other game sound (voice lines, swings,
wind-ups, steps, landings, the other layers' events) is muted.
- *Which sound.* The lookahead's scratch Sim already records the game sounds the contact's tick starts (§5). Voice lines and steps are left
  out (`MELEE_EV_SFX` args[5]: `MSFX_F_VOICE`, `MSFX_F_STEP`); of the rest the loudest one with a measured lead, else the first, is the
  contact's hit sound (`rhythmfight_hit_sound(rf, tick, &target)`, `RfExchange.hit_sfx`; dodges have none). The app's shape callback
  (`rf_blob_shape`, main.c) gives the first event of that id at the contact's tick the blob and every other game sound event gain 0
  (`--rf-others DB` to keep them quietly instead). *Since 13.1 every contact gets a sound: a dodge, or a contact with no sound on its tick,
  takes the loudest one around it (`rhythmfight_blob_pick`).*
- *The envelope.* The mixer's voices got a time envelope (`AuVoice.shape_pos/shape_hold/shape_len`, au_mix.c): full level for 50 ms
  (`RF_BLOB_HOLD_MS`) counted from the sound's FIRST voice's start, then a (1 - x)^2 fall to silence over 130 ms (`RF_BLOB_DECAY_MS`),
  where the voice ends. A later layer of the same sound (Melee's script starts voices on its own 5 ms clock, up to half a second in) starts
  part-way into the envelope, and one starting after it is silent. Long tails and late layers are gone: each note is a 180 ms burst.
- *The anchor.* Per sound id, measured off the shaped capture (rfaudio.c `measure`): the voices of the event summed in 0.5 ms bins from the
  first voice's audible start, the level smoothed over three bins, the ANCHOR the first bin at half the loudest (the attack: stable where
  §5's loudest frame flipped between layers of nearly equal level). Kept as the median of the last 15 plays per id in
  `<cache>/melee/rhythmfight_blobs.txt` (`$SM_RF_BLOBS`; derived timing, no audio), with the loudest bin beside it. Measured: every common
  hit sound's anchor is the same on every play (to the bin): 112 0.25 ms, 106 5.25, 166 9.75, 165 11.25, 86 12.25, 160 27.25, 159 34.75,
  158 36.75 (the heavy hits rise slowly). An id not measured yet uses 2 ms (`RFA_BLOB_DEFAULT_MS`) on its first play.
- *Placing it.* The delay is decided by the mixer when the sound's first voice starts (`shape_voice`, audio.c): the note's output frame minus
  that voice's start frame minus the anchor, so Melee's 5 ms script slot is taken off (§12's "what would make it better"); every voice of
  the sound takes the same delay. The note's frame: the event's tick plus whole ticks in an offline run, the song's render position in the
  studio's live preview.
- *The shift.* A delay can't be negative, so the planner aims each contact one tick BEFORE its note (`RF_BLOB_SHIFT`, `--rf-shift N`;
  the studio arms the conductor with the notes less the shift, `--rhythm-fight`'s click and gate move by it). The picture shows the contact
  a frame before the note, the sound starts up to that frame later than the game would start it: within the frame of drift the player
  accepted for §12. The planner's job is unchanged (all targets move together), so it costs no target.
- *Late anchors.* A sound whose anchor plus the script slot is past the tick of slack (158, 159, 160 and other heavy hits) would land late.
  By default the start of such a blob is TRIMMED: every voice skips the same amount of its source (up to 30 ms, `RF_BLOB_TRIM_MS`,
  `--rf-blob-trim MS`) with a 1 ms rise, so the attack is on the note. With SNAP on (the studio's "snap hits", `--rf-snap` or
  `--rf-blob-align`) such a contact is planned more ticks early instead (`rfaudio_set_blob`: the conductor's lead is the anchor + 5 ms
  - the shift), and the whole sound plays.
- *Burst* (`--rf-sound burst`, the comparison of direction 4): the game's hit sound muted and a synthetic 150 ms burst (filtered noise and a
  95 Hz thump, `app_audio_burst`) started with a frame-exact delay on each note with a hit sound.

**Measured** (`--rhythm-fight 120 --seed S --ticks 3600 --no-click --audio-wav`, Fox vs Marth on FD, the anchors from three calibration
seeds copied to each run; `--rf-chart data/rhythm/fight_test.toml` for the chart, new: `--rhythm-fight` in list mode on a chart's notes, the
same 63 targets as §10). Two measures: rfaudio's of each note's hit sound alone (its anchor vs the note's first frame, printed after the
beat report), and what is HEARD: the whole render's level in 0.5 ms bins around each note with a hit sound, the onset the first bin at half
the loudest from 30 ms before the note (the same rule), and the share of the render's energy outside [note - 25 ms, note + 250 ms] of every
note ("outside"). "Voices" counts the voice-line events heard. "Energy" splits the game sounds' first 300 ms: the notes' hit sounds /
voice lines / everything else.

| run | mode | contacts on target | hit sound's anchor vs note: median, mean abs, within 5 / 10 ms | heard onset: median, within 5 / 10 ms | heard loudest: median | voices heard | energy hit / voice / other | outside |
|---|---|---|---|---|---|---|---|---|
| BPM s1 | all (before) | 112 / 114 beats | +30.5, 27.1, 0 / 4 of 72 | +12.5, 7 / 20 | +43.8 | 76 of 76 | 27 / 12 / 62 % | 21.1 % |
| BPM s1 | gate (before) | 112 / 114 | +30.5, 27.1, 0 / 4 of 72 | +12.5, 7 / 20 | +43.8 | 76 of 76 | 27 / 11 / 62 % | 20.6 % |
| BPM s1 | snap (§12) | 111 / 115 | -2.7, 13.1, 22 / 33 of 70 | -3.0, 26 / 30 | +20.2 | 82 of 82 | 21 / 12 / 68 % | 17.0 % |
| BPM s1 | **blob** | 112 / 114 | +0.0, 4.1, 51 / 59 of 72 | +0.2, 51 / 59 | +20.2 | 0 of 76 | 100 / 0 / 0 % | 0.4 % |
| BPM s1 | blob + snap | 113 / 114 | +0.0, 0.5, 67 / 72 of 72 | +0.2, 52 / 72 | +13.2 | 0 of 84 | 100 / 0 / 0 % | 0.5 % |
| BPM s1 | burst | 112 / 114 | - | +0.8, 72 / 72 | +2.2 | 0 of 76 | - | 0.5 % |
| BPM s2 | all | 113 / 114 | +16.2, 24.1, 0 / 3 of 70 | +14.8, 5 / 18 | +43.0 | 80 of 80 | 20 / 14 / 66 % | 14.1 % |
| BPM s2 | snap | 112 / 114 | -2.7, 15.1, 19 / 28 of 70 | -7.5, 19 / 28 | +20.2 | 89 of 89 | 26 / 12 / 62 % | 21.0 % |
| BPM s2 | **blob** | 113 / 114 | +0.0, 4.8, 50 / 58 of 70 | +0.2, 50 / 58 | +13.2 | 0 of 80 | 100 / 0 / 0 % | 0.4 % |
| BPM s2 | blob + snap | 111 / 114 | +0.0, 0.6, 64 / 67 of 68 | +0.2, 57 / 67 | +13.2 | 0 of 100 | 100 / 0 / 0 % | 0.6 % |
| chart s7 | all / gate | 62 / 63 targets | +16.8, 21.6, 0 / 3 of 40 | +13.5, 3 / 10 | +40.0 | 35 of 35 | 28 / 11 / 61 % | 9.3 / 8.6 % |
| chart s7 | snap | 54 / 63 | +11.2, 16.7, 9 / 11 of 39 | -1.8, 10 / 11 | +20.2 | 35 of 35 | 27 / 11 / 62 % | 16.6 % |
| chart s7 | **blob** | 62 / 63 | +0.0, 0.3, 39 / 40 of 40 | +0.2, 39 / 40 | +18.5 | 0 of 35 | 100 / 0 / 0 % | 0.0 % |
| chart s7 | blob + snap | 58 / 63 | +0.0, 0.2, 36 / 37 of 37 | +0.2, 36 / 37 | +13.2 | 0 of 37 | 100 / 0 / 0 % | 0.2 % |
| chart s7 | burst | 62 / 63 | - | +0.8, 40 / 40 | +2.2 | 0 of 35 | - | 0.0 % |

Reading it:
- **The gate removes nothing here**: at 120 BPM and on the test chart the windows (450 ms each) cover nearly the whole fight, so every
  voice line is heard and the gate's render is the ungated one to within a percent (§11 found the same). The hit sounds are only a fifth
  to a quarter of the game sounds' energy; voice lines are 11-14 %, everything else 60-68 %.
- **Snap** (§12) moves the median onto the note but scatters (mean |offset| 13-17 ms: the peak-from-tick leads flip and the script phase
  isn't taken off), keeps all the noise, and costs 8 of 63 targets on the dense chart.
- **Blob** puts the attack on the note: median 0.0 ms, 70-98 % within 5 ms (the misses: the trimmed heavy hits below), no voice line, no
  other sound (0.0-0.6 % of the energy outside the notes' windows against 14-21 %), and every target the plain fight lands. With snap on
  the heavy hits move instead of being trimmed: 93-97 % within 5 ms and all within 10 ms, but it costs 4 of 63 targets on the dense chart
  (none to two of 114 beats at 120 BPM: within the noise).
- **Trimmed sounds are the blob's misses**: a Melee sound's script keeps running on its own clock while its samples are skipped (its later
  volume, pitch and key-off commands keep their times), so a trimmed heavy hit's attack lands -7 to +30 ms around the note (159: -6.9 ms,
  158: 0 or +12.6 ms) instead of on it. The chart trims fewer of them (14 of 40) than the BPM fight (26-36 of 70).
- **The loudest bin comes 13-20 ms after the attack** (median, heard): the hit sound's own attack-to-loudest time inside the burst. Putting
  the LOUDEST bin on the note instead (`--rf-blob-peak`: the peak anchor) gets 27 of 40 / 31 of 72 peaks within 5 ms but puts the attack
  7-10 ms early and needs bigger trims (peaks up to 50 ms in); a tighter envelope (`--rf-blob-hold 30 --rf-blob-decay 80`) brings the loudest
  bin to +5 ms median by cutting the body. The attack is what the ear takes as the hit's moment, so it stays the anchor.
- **Burst** is exact (all within 5 ms) but is not the game's sound; it is there to compare.

**Switches.** `--rf-sound blob|gate|all|burst` (`--rhythm-fight`; default blob); `--rf-snap` (blob: move the late heavy hits instead of
trimming them; gate/all: §12's snap), `--rf-shift N`, `--rf-blob-hold MS`, `--rf-blob-decay MS`, `--rf-blob-trim MS` (0: never trim),
`--rf-blob-peak`, `--rf-others DB`, `--rf-chart PATH`. The studio's fight preview: the "hit sound" combo before "sound gate" (blob, gate, all,
burst; `fight_hit_sound` in studio.toml, blob by default); the gate's checkbox and settings apply to gate, "snap hits" to blob, gate and all.
A change between blob/burst and gate/all mid-preview changes the notes' shift only from the next preview. `--beat-report`'s offline run
prints the blob measure ("rhythm-fight sound vs the notes": anchor and peak against each note, voice lines heard, the energy split) and
`$SM_RF_NOTES=FILE` writes each note's output frame for waveform tools.

**Presentation only.** The blob is the mixer's (gain, delay, envelope, a skip into the source) and the app's shape callback; the conductor's
plan changes only as before (its targets, a tick earlier, and the snap's move). Nothing reaches synced state, netplay or `NETPLAY_BUILD_ID`.

**Renders** (not in the repo): `/tmp/smashengine/ui5/rf-soundblob/listen/` (the same seed per set: `bpm120_s1_*` and `chart_*`, before
(all, gate, snap) and after (blob, blob + snap, tighter and longer envelopes, burst), and `*_click_*` with the note clicks for judging
alignment by ear); waveforms with the note markers in `wave_bpm120_s1.png`, `wave_chart.png`, `wave_zoom_s1.png`.

**What's left.** The studio's LIVE preview places the note by the song's render position: measured in 13.1 (its notes come 3-71 ms after
the sound's event; no blob is lost there).
The heavy hits' trims (above): a per-sound trim limit, or snapping only the sounds whose anchor is past the slack while keeping the others on
the plain plan (snap does exactly this, at its cost in targets). An id's first play uses the default anchor until it is measured. Folding a
voice line into the blob when it starts with the hit sound was not tried: the voice lines are dropped.

### 13.1 Every note heard (PB-RF-BLOBFIX, 2026-12-17)

The player's report after 13: "a lot of hits in rhythm studio are silent now". Reproduced offline on the studio's own path (the preview
stepped to the song's end, `$SM_RHS_LV` + `$SM_RHS_FIGHT` with `--audio-wav`, a content folder holding a silent song and
`data/rhythm/fight_test.toml` as its chart) and on `--rhythm-fight --rf-chart`: the two gave the same plan and the same silences, 20-23 of
60-62 notes with nothing heard at all.

**Why.** Blob mode muted every game sound that wasn't the contact's hit sound, and a contact without one had nothing left:
- *Dodges* (spot dodge, roll; 16-18 notes a run): `rhythmfight_hit_sound` gives them none by design (no hit lands), so the swing that
  misses and the dodge's own sound were both muted. A third of the notes on the test chart are dodges.
- *Shields* (2-3 a run): Melee often starts no sound on the tick a hit lands on a shield; the attack's swing started 1-5 ticks earlier.
- *A hit whose sounds the lookahead saw elsewhere* (0-6 a run): nothing on the contact's tick in the lookahead's record, or another id.

The studio's live clock wasn't the cause: run live (`$SM_RHS_LV_LIVE`, the dummy audio driver), it picked the same 40 of 62 sounds,
each 4-25 ms before its note, and every one of them played.

**The rule now** (`rhythmfight_blob_pick(rf, tick, sfx, flags, &state, &target)`, rhythmfight.c; the app's `rf_blob_shape` calls it per
game sound event): EVERY planned contact, a dodge too, gets one sound, its blob.
- The lookahead records the sounds started from `RF_BLOB_FAR` (20) ticks before the contact (not before the exchange's first tick) to
  `RF_BLOB_POST` (4) after it, voice lines and steps left out. The pick (`rf_blob_sound`, kept in `RfExchange.blob_sfx`/`blob_dt`/
  `blob_slot`) is the hit sound on the contact's tick as before; else the loudest known sound within `RF_BLOB_PRE` (4) ticks before to 4
  after (a dodge's whiffed swing, 0.25-0.43 against the dodge's own 0.1), the nearest among equals; else the nearest one before that
  (a shielded attack's swing, from its startup).
- Live, a sound is the blob if it is that pick (its tick and id), or another sound in the pick's PLACE on its tick (the live match chose
  another id); once the pick's tick has passed without it (or the lookahead heard none), the first sound within 4 ticks of the contact.
  Nothing is muted for its timing: a blob placed late starts at once (trimmed as in 13), one picked early is delayed onto the note.
- Everything else stays muted, so there is still one compact burst per note.

**Measured** (the test chart, Fox vs Marth on FD, seeds 1, 2 and 7: the WAV's whole mix in 0.5 ms bins from 30 ms before each note to 150 ms after;
a note is silent when its loudest bin is under -50 dBFS; the onset is the first bin at half the window's loudest):

| run | silent notes before | after | heard onset within 5 / 10 ms of the note, before | after | fallbacks |
|---|---|---|---|---|---|
| studio s7 | 22 of 62 (18 dodges, 3 shields, 1 hit) | 0 of 62 | 24 / 36 of 40 | 34 / 58 of 62 | 0 |
| studio s1 | 23 of 61 | 0 of 61 | 23 / 34 of 38 | 28 / 54 of 61 | 0 |
| studio s2 | 22 of 60 | 0 of 60 | 19 / 32 of 38 | 28 / 54 of 60 | 0 |
| `--rf-chart` s7 | 22 of 62 | 0 of 62 | 25 / 32 of 40 | 41 / 53 of 62 | 0 |
| `--rf-chart` s1 | 23 of 61 | 0 of 61 | 27 / 31 of 38 | 40 / 50 of 61 | 0 |
| `--rf-chart` s2 | 20 of 62 | 0 of 62 | 26 / 32 of 42 | 40 / 53 of 62 | 0 |
| studio live s7 | 22 blobs missing | 62 blobs for 62 contacts | - | - | 0 |

No voice line is heard in any run, the median onset stays at +-0.2 ms, and no target changes (the plan is untouched: only the sound's
choice). The lookahead and the live match agreed on every pick in these runs (0 fallbacks); the fallback is exercised by `app_chartfight`,
which feeds the live match's sound events through the same function. It requires a blob for every contact, and still one for every
contact with every id changed (the place fallback). With each pick dropped outright, the time fallback alone covers 40 of 62: the rest
start nothing after their pick.

**Measuring the studio's path.** An offline studio preview with `--audio-wav` now attaches the same measure as `--rhythm-fight` (rfaudio:
"rhythm-fight sound vs the notes" and the blob count when the preview stops; `$SM_RF_NOTES` writes each note's frame, its sound and the
contact's kind). Renders (not in the repo): `/tmp/smashengine/ui5/rf-blobfix/` (`before_*`/`after_*` for the studio and `--rf-chart`,
`*_click` with the note clicks, `wave_before_after_s7.png`).

## 14. Filler: neutral play between the notes (RH-CONTEST, 2026-12-22)

The player: "instead of the cpus being idle in between notes, i'd like them to still move and throw punches as if it's a normal match."

**What drove the fighters before.** In the rhythm studio's takes preview ("fight") and `--rhythm-fight` / `--rf-chart`, the conductor
(this file's planner) wrote both pads; between exchanges it left them neutral: the wait inside an exchange before the attacker's first input
(the contact put on its tick by waiting), a REST before a far target (`RF_REST_GAP` 150 ticks; both stood until `RF_REST_LEAD` 90 ticks
before it), the time after the last target, and the "both stand" plan when no exchange held. In the Rhythm Game mode itself nothing used
the conductor: `rhgmode.c` cut a human's pad down to START at the RHG SEAM (the fighter stood the whole song) and a CPU slot was the
engine's CPU (`fsession.c cpu_inputs` → `cpu_think`) at its level, unrelated to the notes. Since this pass the mode runs the conductor too
(§15.5).

**What fills them** (`rhythmfight.c` "filler"; `RfConfig.filler`: 0 the default, on in list mode and off on a BPM grid; 1 on; -1 off, the
old idle waits: `--rf-idle`, `app_chartfight --idle`):
- A rest, the time after the last target, the time before the first, and the idle plan become SEGMENTS of 20..40 ticks of neutral play,
  each planned from its base like any plan and kept only when nobody touches anybody (no hit, shield hit or clank: an off-note contact
  would muddle the rhythm; whiffs are fine) and both end grounded, able to act, near the middle and each other (within 55 units, or at
  least 4 closer than at the start: a segment brings a stray fighter back). Each fighter starts its filler on its own first free tick.
  Actions: walks and dashes that keep the pair 12..40 apart and inside +-40 (spacing first), dash dances, short hops (an aerial whiffed at
  the top when the other is far), full hops, crouches, shields, wavedashes, turns and whiffed jabs and tilts at 30+ units. Six variants are
  tried; the last walks a fighter out by an edge back toward the middle. A segment with none holding falls back to both standing.
- An exchange's own WAIT (a fighter free with no input for 10+ ticks before its approach or its response) gets filler written into the plan
  (position-keeping actions only: hops in place, crouches, shields, turns, whiffs for the attacker), kept only when the plan still lands its
  contact of its kind on its tick with nothing before it; the attacker's later inputs are shifted (up to +-6 ticks) to make up for a turn
  or a landing. Actions that make a sound end `RF_DECO_QUIET` (22) ticks before the contact, so the blob's pick (§13) never takes a
  filler's whiff.
- Off-note connecting filler is avoided on purpose: a hit between notes would put a hit sound and a flinch off the rhythm, and its
  knockback would change where the next exchange starts (a plan made ahead would miss). Whiffs and movement read as "a normal match" without
  that.
- The filler draws from its own random numbers (`frng`, seeded from the config), so the exchanges' own draws are the same with filler on or
  off, and the run stays deterministic: the same seed gives the same log (`app_chartfight`'s check).

**Measured** (`app_chartfight --chart`, Fox vs Marth on FD, seeds 1-3; the test chart and copies of the player's seven charts; "standing
still": fighter-ticks with a neutral pad in Wait, on the ground, out of hitlag, from the first target to the last; before = `--idle`):

| chart (3 seeds) | landed before | landed after | standing still before (longest) | after (longest) |
|---|---|---|---|---|
| fight_test | 183 / 189 | 180 / 189 | 18.5 % (234 ticks) | 10.4 % (51) |
| 2016_04_29 | 595 / 618 | 594 / 618 | 34.1 % (150) | 17.3 % (77) |
| ashley's song | 240 / 252 | 240 / 252 | 9.7 % (49) | 9.3 % (29) |
| boroboro | 146 / 159 | 148 / 159 | 26.8 % (327) | 13.2 % (37) |
| flat zone 2 | 694 / 720 | 698 / 720 | 23.7 % (117) | 13.5 % (111) |
| musekinin | 286 / 294 | 278 / 294 | 55.1 % (1718) | 27.9 % (72) |
| song | 270 / 294 | 276 / 294 | 69.4 % (1723) | 33.3 % (139) |
| circle of beauty | 35 / 36 | 35 / 36 | 8.8 % (19) | 8.0 % (13) |
| all | 2449 / 2562 (95.6 %) | 2449 / 2562 (95.6 %) | | |

Contacts off their target: 0 before and after; checksum misses 0. The landed rate is unchanged overall (a few per chart either way: the
exchanges start from other states). The standing that remains is mostly inside exchanges: a defender waiting a few ticks for the attack, and
waits under 10 ticks that filler can't fill without moving the contact (most exchanges on dense charts keep their plain wait).

## 15. Contest areas and the critical blow (RH-CONTEST, 2026-12-22)

The player: "a contest area is a span of time where it tracks how well each player is doing. it has two points: score finalized point and
the critical blow point. the score finalized point is when the game calculates/finalizes which player has the highest score in that area.
the critical blow point is where a powerful attack is used by the victor on a loser. the critical blow point is deliberately
separate/later than the score finalized point so we don't need to do rollback prediction for who wins, both players will already know by
the time the move hits."

### 15.1 Chart format 4 (`rhythm_chart.h` RhContest)

```toml
format = 4
[[contest]]
start = "2000.0ms"      # the span's start
end = "6000.0ms"        # its end (optional: the finalize point)
finalize = "6000.0ms"   # the score is finalized here: start < finalize <= end
blow = "7100.0ms"       # the winner's critical blow: strictly after finalize
ko = true               # optional: the blow KOs (else it keeps the loser on the stage)
```

Times as anywhere in a chart (ms, ticks, or beats on a beat map). Areas come in time order and don't overlap (an area starts at or after the
previous one's end; blows in order). Older builds refuse format 4 by its number; format 1-3 charts load unchanged. The studio writes areas
with `rh_chart_contests_text` (after the notes: a chart with areas stays format 4 when its notes are written again).

### 15.2 Scoring (`rhgame.h` rhg_area_score, rhg_area_decide)

- An area's score, per player: the Rhythm Game's own points (combo multiplier included) of the notes with times in [start, finalize],
  judged at or before the finalize tick. A note still open there (pressed after it) doesn't count: the winner is fixed exactly at that tick,
  and every peer can count the same judgments by their ticks.
- Two or more players: the most points. Equal points: the tighter timing (the smaller mean |offset| of the area's hits, to 0.1 ms). Still
  equal (both perfect to the tick, or nothing hit): a DRAW, no blow ("DRAW: NO CRITICAL BLOW"). The timing tie-break is a better rule than
  no blow at all: equal points with different timing are common when two good players hit every note.
- One human player, alone or with a CPU slot: the human against a PAR, accuracy on the area's notes (85 % default, studio.toml
  `contest_par`). At or above it the human's fighter lands the blow ("PAR CLEARED"); below it the other fighter does on the human's
  ("UNDER PAR"). A CPU has no pad and no score; the old 1P map's "the computer's lane always hits" would make the human lose every area.
  No judged notes in the area: no blow. A human alone in the match (one fighter) gets the banner only: there is nobody to hit.

### 15.3 The blow in the conductor (`rhythmfight_set_blows`, `rhythmfight_blow_winner`)

- The blow ticks join the targets. Targets less than `RF_BLOW_NEED` (40 ticks) before a blow, or `RF_BLOW_CLEAR` (20) after it, are dropped
  (its approach; the loser's flight): on the test chart (a note every 30 ticks) 2 a blow. Notes between the finalize point and that stay.
- Until the winner is known the conductor plans neutral play (§14) up to `RF_BLOW_NEED` before the blow, then waits. The mode calls
  `rhythmfight_blow_winner` at the finalize tick; the blow is planned from there: the winner attacks (no swap, no later tick), the candidates
  ordered by power (forward smash, up and down smash, forward and back air, dash attack, forward tilt...).
- Power: the loser's percent is set at the blow exchange's start (a mode-only patch, like the percent reset; in the plan's checksum, done
  live at the same tick) to the strongest level whose flight the check keeps on the stage: 90, 65, 45, 25 or 10 %. A KO blow tries 300,
  240, 190, 150 % and holds only when the loser is KO'd within 110 ticks; none: it falls back to the on-stage levels (a strong hit rather
  than none). The loser may fly to 74 units out (short of the last-resort reset). Hit sound and hitlag are the game's own for that hit; the
  Rhythm Game shows "CRITICAL BLOW!" on its tick. After a KO the conductor holds neutral segments until both are back (a fighter on the
  revival platform drops at once); the targets in between are skipped.
- A tie: the blow target is skipped (filler instead).

**Measured** (`data/rhythm/contest_test.toml`: three areas, blows 1.1 s after their finalize points, the second a KO; every Melee fighter
against Marth, seeds 1 and 2: the winner alternates, 156 blows): 147 landed on their tick (94 %); the KO area KO'd in 39 of 52, fell
back to an on-stage blow in 10 and found no blow in 3. The planning time from the finalize point to the blow's plan made: 4..22 ticks at
the default budget (400 rollout ticks a step; median about 9). So the studio's minimum finalize-to-blow gap is `RF_BLOW_NEED` +
`RF_BLOW_PLAN` = 40 + 24 = 64 ticks, **1067 ms** (`RH_CONTEST_GAP_MS`). A shorter gap is accepted with a warning: the blow is then planned
in one go when the queue runs dry (a frame's hitch) or missed. Fox vs Marth over seeds 1-3 (the `app_chartfight` check): 9 of 9 blows
landed; the other targets 92 of 114 (a KO's revival costs a few).

### 15.4 Netplay (not built: how it fits the plan in research/ui/rhythm_mode.md §6)

Peers exchange judgments with their ticks, not pads. An area's winner is a function of the judgments made by its finalize tick, so every
peer computes the same winner once it holds the remote judgments up to that tick: one-way latency after the finalize point (a no-press miss
is decided 12 ticks after its note; the last notes before the finalize point are the latest to arrive). The blow is 64+ ticks later, so the
winner is known everywhere well before the blow is planned: no prediction and no rollback of the blow itself. The fighters are not peer
input: each peer runs the same conductor on the same chart, seed and judgments-derived winners, so the fight is a function of synced data
(the conductor's determinism is checked by `app_chartfight`). What's still open there: the song clock's drift between peers (the targets
are fixed at the song's start, §15.5) and a late remote judgment past the finalize tick (count it by its tick, as the local one).

### 15.5 In the Rhythm Game mode (`rhgmode.c` fight_tick)

In a Melee match of exactly two fighters on ports 1 and 2 the mode runs the conductor: both fighters (a human's and a CPU slot's: the
session's `cpu_external` keeps the engine's CPU off them) play the chart's notes with filler between them, and each area's winner goes to it
at the finalize tick (one human under the par: the other fighter). Targets are fixed when the song starts (the match tick of song tick 0;
no drift correction against the audio clock). Other matches (another game, three or four fighters) keep the old way, as does studio.toml
`fight = false`. The HUD: "CONTEST n  x.x s" under the highway during an area, each player's area points (one human: accuracy and par)
under their strip, the winner's banner from the finalize point to the blow, then "CRITICAL BLOW!" ("... K.O.!") on the blow.
The stage is the one the song select commits (not necessarily Final Destination), and a KO blow takes a stock (a stock match could end
early on a chart with many KO areas).

## 16. Other games: the per-game table (RF-GAMES, 2026-12-23)

The conductor was written against Melee. Everything it asked of the game now goes through one table per game, `RfGameOps`
(`engine/frontend/rhythmfight_game.h`), one file per game (`rf_melee.c`, `rf_ssb64.c`) and one line per game in the registry (`rf_games.c`).
The planner, the rollouts, list mode, filler, the blob and the blows are unchanged and shared. The conductor binds the game at the match's
first decision tick from the two fighters' `Entity.game`. Both fighters have to be of one game the registry knows; otherwise it stops with an error.
Melee's table reproduces the old code exactly: the `app_chartfight` logs (the test chart, the contest chart) and `frontend_rhythmfight --log`
are byte-identical to the ones before the change.

### 16.1 The table

| field | what it answers | Melee | SSB64 |
|---|---|---|---|
| `name`, `id` | logs / the studio; the cache folder (`<cache>/<id>/rhythmfight_sounds.txt`, `_blobs.txt`) and gamedata's name | Melee, melee | SSB64, ssb64 |
| `game`, `mgame` | `SM_GAME_*` (Entity.game), `MGAME_*` (menus, roster) | | |
| `stage`, `stage_label` | the stage when the caller picks it (`find_stage` key) | fd, Final Destination | dreamland, Dream Land |
| `f1`, `f2` | the default pair | fox, marth | mario, fox |
| `kinds` | the `RFK_*` contact kinds the game can show (the bag is `cfg.kinds & kinds`, or `kinds` if that's empty) | all | all but spot dodge |
| `air_dodge` | L in the air is an air dodge (the waveland down, `MV_WAVEDASH`); false: the wavedash becomes a 6-tick dash and an airborne defender can't dodge | true | false |
| `unit` | canonical units per game unit (`GameModule.unit_scale`) | 1 | 1/30 |
| `stage_k` | the stage-relative limits' scale; 0: measured at the start (main floor's longest flat solid segment, half-length / FD's 85.6) | 1 | 0 (Dream Land: 0.903) |
| `floor_y` | the main floor's height (canonical) the "off stage / in the air" tests measure from | 0 | 0 |
| `sfx_slot_ms` | the audio adapter's script clock (the blob lead's slot) | 5 | 0 (not measured) |
| `is_free`, `can_act` | neutral on the ground (the start); a new input can act this tick (out of hitlag, the act-out rules, Turbo) | `melee_act_window`, MS_ lists | `ssb64_act_window`, status lists |
| `is_alive`, `is_dead`, `is_tumble`, `is_rebirth_wait`, `is_wait` | KO and revival states, tumble, the revival platform, Wait | MS_ | ssb64 status ids |
| `dodge_seen` | the dodge the live sim shows on a contact tick | spot / roll / the plan's for an air dodge | roll |
| `apply_pack` | the mode's rules and parameter pack, committed lab-mode on the live World at the first decision tick | `rule.act.*`, `rule.kb.mul`, attributes, `rule.landing.lag_mul`, Turbo 1/2/4 | the same rules at `SM_PARAM_GAME_SSB64`, the pack's attributes on `SM_PK_SSB64_ATTR`, Turbo 4 |
| `cancels` | act-out / Turbo cancels so far (statistics); NULL: none | `melee_turbo_cancels` | `ssb64_act_cancels` |
| `sfx` | a sound event's id and `RF_SFX_F_VOICE` / `_STEP` flags; false: not a game sound effect | `MELEE_EV_SFX`, args[0], args[5] & 12 | `SSB64_EV_SFX`, args[0], args[2] voice bit |

Every distance in `rhythmfight.c` stays in Melee units on Final Destination. Positions are read through `unit` (`px`/`py`), and the
stage-relative limits (the ledge margins, the reset points `RF_START_X`/`RF_LOST_X`, the walk to the centre, filler's bounds, the blow's edge
tail) go through `RF_SK` (`stage_k`). Movement distances inside an exchange (reach, the approach) are not scaled: those are the fighters' own.

The app side goes through the same table. `--rhythm-fight --game G` plays the game's default pair on its stage. Rhythm mode's
`fight_ok` (`rhgmode.c`) accepts two fighters on ports 1 and 2 of one registered game. The studio's fight lists every registered game's
fighters (Melee's ids plain, the others `ssb64:mario`); P1's game is the fight's and its stage is the table's. rfaudio filters
sound events and picks its cache folder by the table, and main.c's snap and blob shapes take the id and flags from `rhythmfight_sfx`.

### 16.2 Adding a game (the checklist)

1. **`engine/frontend/rf_<game>.c`**: the hooks and a `const RfGameOps rf_game_<game>`. Start from `rf_ssb64.c` (the smaller one).
   - `is_free`: Wait / walk / crouch. `can_act`: false in hitlag; the game's act-out window if it has one (step 3); otherwise every state a new
     input acts from (Wait, walks, crouch, turn, dash, run, jumps, fall). Too narrow a `can_act` shows up as "late" plans; too wide, as plan
     misses (the rollout's input does nothing).
   - `is_dead` / `is_alive` / `is_rebirth_wait`: the KO states and the revival platform's (a fighter that's not alive is left alone).
   - `is_tumble`: the knockback-past-threshold state(s). `is_wait`: plain Wait.
   - `dodge_seen`: what the defender's state is on the contact tick (spot dodge, roll, air dodge) as an `RFK_*`.
   - `sfx`: the game's sound-effect event kind and where its id and flags are (`<game>_sound.h` / the audio adapter's `spawn`).
   - Table: `kinds` without what the game lacks; `air_dodge`; `unit` = the game's `GameModule.unit_scale`; `stage_k = 0` (measured) unless the
     stage is FD-shaped; `floor_y` if the stage's floor isn't at 0; `sfx_slot_ms` from the adapter's script clock if it has one (else 0).
2. **`rf_games.c`**: one line in `kGames[]` (MGAME order), and the `extern` in `rhythmfight_game.h`.
3. **The mode's rules in the game's sim** (this is a sim change: bump `NETPLAY_BUILD_ID` and run the game's suite once). The conductor needs fighters
   that can act soon after a contact. Melee has `rule.act.*` / Turbo; SSB64 has them since this pass (§16.3). For the new game:
   - an act-out window: `rule.act.hitstun / shieldstun / landing / dodge / getup / rebound` (`SM_P_RULE_ACT_*`, read with `sm_rule_f` at the
     game's `SM_PARAM_GAME_*` and committed with `sm_param_committed`): the state's frame ≥ the rule's value → actionable, and on a fresh input
     the game's own interrupt runs (`ssb64_act_cancel` is the pattern; Melee's `melee_act_window`).
   - Turbo-always (`World.rules.turbo` bit 4): an attack's state is actionable from its first frame (the game may already have Turbo bits 1/2;
     `rhythmfight.c` uses only 4 when the game has no hit-gated Turbo).
   - `rule.kb.mul` in the game's knockback (before its cap).
   - All default off (-1 / 1.0 / bit clear), so a plain match is unchanged. Record them in `research/rules/knobs.md` part 3.
4. **`apply_pack`**: commit the act rules, `rule.kb.mul`, Turbo, the pack's attribute groups (speed, jump squat, air jumps, air speed / friction:
   whatever the game's attribute table has, through its `SM_PK_*` key) and `rule.landing.lag_mul`. Copy `rf_melee.c` `kActRules`' frames.
5. **The test**: one line in `app_chartfight`'s `kOthers[]` (`engine/frontend/app/tests/chartfight.c`) with the landed-percent floor. It runs
   the game's default pair on `data/rhythm/fight_test.toml` and SKIPs without the game's data. Check it with `app_chartfight --game G
   [--fighters A B] [--stage S] [--log]`. `RF_DEBUG=1` prints the stage factor, the unit and each refused plan.
6. **Measure** (§10.3's columns): `app_chartfight --game G --fighters A B --seed 7` for a few pairs, plus one headless app run
   (`smashengine --headless --rhythm-fight 120 --game G --rf-chart data/rhythm/fight_test.toml --ticks 1500 --screenshot ... --audio-wav ...`
   with `SDL_AUDIO_DRIVER=dummy`). Write the numbers in a §16.x of your own.
7. **Melee unchanged**: `app_chartfight` and `frontend_rhythmfight` still pass with the same numbers.

Things to expect: a game without a spot dodge or an air dodge just drops those kinds. A game whose units aren't Melee's needs `unit`
right or every ledge check is off by that factor. A long-endlag game lands far fewer targets until step 3 is in (SSB64: 38 % without it).

### 16.3 SSB64

**The stage: Dream Land** (`dreamland`). It's the flattest legal SSB64 stage with a plain main floor. Whispy's wind and face aren't simulated
here (divergence `ssb64.stage.map-objects`), so it's a flat floor with three soft platforms. Measured stage factor 0.903 (the main floor's
half-length against FD's). SSB64's Final Destination isn't a versus stage.

**Inputs**: the canonical GameCube pad through SSB64's GC layout (X: C-up jump, L/R: shield, Z: grab, the C-stick's smash / aerial mode).
SSB64 has no spot dodge and no air dodge, so there's no wavedash or waveland. Its rolls and Z-cancel exist. The conductor's wavedash becomes a
6-tick dash, and an airborne defender's dodge is refused.

**The sim** (bumped `NETPLAY_BUILD_ID` to 0x32B): `ssb64_states.c` gained `ssb64_act_window` / `ssb64_act_cancel` (the `rule.act.*` frames per
state kind: damage → hitstun, the guard set-off → shieldstun, landings → landing, rolls → dodge, the down / getup / passive states → getup,
rebound → rebound; on a fresh input the state's own ground / air interrupt runs). It also has Turbo-always (`rules.turbo` bit 4: an attack
status is actionable from its first frame). `ssb64_hit.c` applies `rule.kb.mul` before the knockback cap. All of them default to off.

**Measured** (`app_chartfight --game ssb64 --fighters A B --chart data/rhythm/fight_test.toml --seed 7`; Dream Land, the pack and the
mode's rules on; 87 notes → 63 targets, 24 merged):

| pair | landed of 63 | missed | off their target | kinds (planned = shown) | teleports | checksum / plan misses |
|---|---|---|---|---|---|---|
| Mario vs Fox | 54 (85.7 %) | 9 | 0 | hit 24, trade 8, clank 7, shield 7, roll 8 | 0 | 0 / 0 |
| Pikachu vs Captain Falcon | 50 (79.4 %) | 13 | 0 | hit 24, trade 6, clank 6, shield 7, roll 7 | 1 | 0 / 0 |
| Donkey Kong vs Link | 53 (84.1 %) | 10 | 0 | hit 24, trade 7, clank 7, shield 8, roll 7 | 0 | 0 / 0 |
| Kirby vs Samus | 44 (69.8 %) | 19 | 0 | hit 17, trade 7, clank 7, shield 6, roll 7 | 0 | 0 / 0 |

For comparison, Melee's Fox vs Marth lands 60-62 of 63. Along the way: with no SSB64 rules, Mario vs Fox landed 24 of 63 (38 %); with the act
rules but no Turbo, 44 (70 %). The misses that remain are mostly late plans: a fighter still in a damage status (SSB64's long hitstun at
these percents) or in an aerial's landing when the next target comes. A few are a shield escalation. `app_chartfight`'s SSB64 check
requires 75 % on Mario vs Fox. It also checks every contact on its planned tick, no checksum or plan misses, the same log for the same seed,
and a blob sound for every contact.

**In the app** (`smashengine --headless --rhythm-fight 120 --game ssb64 --rf-chart data/rhythm/fight_test.toml --seed 7 --ticks 1500`,
dummy audio, a WAV render): 25 of the 27 targets due by then landed, every exchange on its tick, 25 blob sounds, 0 teleports. The render has
sound (RMS -21 dB, peak -1 dB).

**Not done for SSB64**: rfaudio's sound-lead measurement needs the audio adapter's `voice_cause` (Melee's has it, SSB64's doesn't: "game
sounds heard: 0"). So SSB64's blob uses the default anchor (`RFA_BLOB_DEFAULT_MS`) and no `<cache>/ssb64/rhythmfight_sounds.txt` gets
written. `sfx_slot_ms` is 0 until the adapter's start is measured. The rhythm studio's fight preview with an SSB64 pair goes through the same
`rh_fight_start` but wasn't captured in this pass.

### 16.4 Still Melee-only

- `--beat-combo` and `--timing-test` (other modes, not the rhythm fight) are Melee matches.
- `rhythmfight.c`'s constants are Melee/FD numbers, scaled per game by `unit` / `stage_k`. A game whose fighters are much bigger or faster
  than Melee's may want its own reach constants. None is in the table yet.
- The studio fight's default ids are Melee's (`fox`, `marth`); another game's are picked in its popup (`ssb64:mario`).
- `frontend_rhythmfight` (the beat-grid test) runs Melee only. `app_chartfight` covers the other games.

### 16.5 Smash 4 (RF-SM4, 2026-12-23)

**The stage: Final Destination** (`fd`, Smash 4's `End_f`). It's flat with no platforms, and its floor, ledges and blast zones are the ones the
Cemu probe's traces hold. Smash 4 has no Battlefield forms (research/sm4sh/stages.md), and its Battlefield has three platforms. Measured stage
factor 0.957 (the main floor's half-length against Melee FD's 85.6). Unit 1.

**Inputs**: the canonical GameCube pad through Smash 4's controller (`sm4sh_game.c`): X jumps, L/R shield, Z grabs, the C-stick smashes and
picks the aerial. Smash 4 has a spot dodge (Escape), rolls (EscapeF/B) and an air dodge (EscapeAir), so every contact kind is shown. The air
dodge doesn't slide, so there's no wavedash and no waveland. The conductor's wavedash is a short hop's air dodge and its landing, and its
waveland is an air dodge with a fast fall. The table still sets `air_dodge = true`: an airborne defender's air dodge is a real dodge, and over
the four pairs below it landed 220 of 252 targets against 212 with `air_dodge = false` (56 / 55 / 56 / 45; that run had more plain hits, fewer
dodges and shields, and no teleports).

**The sim** (`NETPLAY_BUILD_ID` 0x32E). `sm4sh_status.c` gained `sm4sh_act_window` / `sm4sh_act_cancel`:
- the `rule.act.*` frames per status, counted on `Sm4shExt.status_age` (the game's status counter, hitlag included):
  - hitstun: Damage .. DamageFall (0x45-0x4C: the flinches, DamageFly, its roll and bounces);
  - shieldstun: GuardOn .. GuardDamage;
  - landing: Landing, LandingLight, LandingAttackAir, LandingFallSpecial;
  - dodge: Escape, EscapeF/B (not EscapeAir);
  - getup: DownBound .. DownDamage, without DownAttack, plus Passive and PassiveFB;
  - rebound: ReboundStop, Rebound.
- The cancel runs in `sm4sh_game.c` `collide`, in place of the status's first main of the tick. A fresh input (ControlModule's trigger: a button
  pressed this tick, the stick crossing its flick threshold this tick, or a C-stick smash) runs the groups the status's own end leads to: Wait's
  on the ground (script_39 with nothing off: specials, attacks, guard, jumps, dash, squat, turn, walk) or Fall's in the air (script_49 past the
  landing: the ledge, specials, aerials, air dodge, jumps). Smash 4's commands come from its buffer (`Sm4shPad.cmd`, a few frames of life), so a
  fresh input can start a command buffered a few frames earlier. That's the game's own buffer, so it's left as it is.
- Turbo-always (`rules.turbo` bit 4): a common normal's status (Attack .. AttackAir, 0x25-0x34: jab, dash attack, tilts, smashes with their
  starts and charges, aerials) is actionable from its first frame. A fighter's own MSC statuses (the specials) aren't in it. Smash 4 has no
  hit-gated Turbo.
- `sm4sh_damage.c` `knockback` applies `rule.kb.mul` last (after rage and the crouch's factor). Smash 4's sim has no knockback cap.

All of these default to off, so a plain match is unchanged.

**The pack** is lab commits of fighter_param.bin fields (`SM_PK_SM4SH_FP`), not `rule.landing.lag_mul` (Smash 4 doesn't read it):
- SPEED: walk max, dash initial, run max x1.35 / 1.3 / 1.35;
- JUMPSQUAT: -1, at least 2;
- LANDING: the light and heavy landing and the five aerials' landing lags x0.5;
- the air params: air speed, acceleration x `air_speed`, air friction x `air_friction`.

The air jumps aren't committed: Smash 4 reads the jump count once, when the fighter spawns (`sm4sh_game.c`, `sm4sh_tune.c`'s note), so a
commit at the first decision tick wouldn't reach it.

**Sounds** (`sfx`): `S4_EV_SE` (args[0] the sound id; `S4SE_F_STEP` a step). The hit's sound `S4_EV_HIT_SE` (the box's sound type and level,
played by the fighter hit) and the game code's `S4_EV_COMMON_SE` (the clank, the KO voice) get ids above the sound-id range: `0xF0000000 | type
<< 12 | level` and `0xE0000000 | kind`. Smash 4's events don't say which sound is a voice line: that's the bank's (`sm4sh_audio.c`,
`snd_vc_*`). Only the KO voice is flagged as one, so a fighter's attack voice can be picked as a blob near a contact. As with SSB64, the audio
adapter has no `voice_cause`, so rfaudio measures no sound leads ("game sounds heard: 0") and the blob uses the default anchor.

**Measured** (`app_chartfight --game sm4sh --fighters A B --chart data/rhythm/fight_test.toml --seed 7`; Final Destination, the pack and the
mode's rules on; 87 notes → 63 targets, 24 merged):

| pair | landed of 63 | missed | off their target | kinds (planned : shown) | teleports | checksum / plan misses |
|---|---|---|---|---|---|---|
| Mario vs Fox | 57 (90.5 %) | 6 | 0 | hit 18, trade 7, clank 8, shield 8, spot 8, roll 8:7 | 2 | 0 / 0 |
| Pikachu vs Captain Falcon | 54 (85.7 %) | 9 | 0 | hit 18, trade 7, clank 8, shield 7, spot 7, roll 7 | 0 | 0 / 0 |
| Donkey Kong vs Link | 57 (90.5 %) | 6 | 0 | hit 31, trade 5, clank 6, shield 5, spot 5, roll 5:3 | 0 | 0 / 0 |
| Cloud vs Bayonetta | 52 (82.5 %) | 11 | 0 | hit 32, trade 4, clank 4, shield 4, spot 4, roll 4 | 0 | 0 / 0 |

Melee's Fox vs Marth lands 60-62 of 63 and SSB64's pairs 44-54. Mario vs Fox landed 33 of 63 (52 %) with none of the Smash 4 rules, and 43
(68 %) with the act rules but no Turbo. The roll shown as something else (8:7, 5:3) is a planned roll whose defender wasn't in a roll on the
contact tick. `app_chartfight`'s Smash 4 check requires 80 % on Mario vs Fox, plus the same checks as SSB64's (every contact on its planned
tick, no checksum or plan misses, the same log for the same seed, a blob for every contact).

**In the app** (`smashengine --headless --rhythm-fight 120 --game sm4sh --rf-chart data/rhythm/fight_test.toml --seed 7 --ticks 1500`, dummy
audio, a WAV render): the HUD shows 30 landed and 1 missed by tick 1500. Every exchange in the sound table (24, the dodges not listed) had its contact on its beat
tick, and there were 30 blob sounds (0 fallbacks). The render has sound (RMS -24 dB, peak -3 dB).

**Not done for Smash 4**: the sound leads (no `voice_cause`, as with SSB64), `sfx_slot_ms` 0, and a voice flag for the fighters' voice
lines (it needs the bank's name, which the sim doesn't have). The rhythm studio's fight preview with a Smash 4 pair wasn't captured.

### 16.6 Brawl (RF-BRAWL, 2026-12-23)

**The stage: Final Destination** (`fd`; Brawl's label "FINAL DEST.", so the table's `stage_label` is "Final Dest."). Flat, no platforms, no
hazards. Measured stage factor 0.898 (the main floor's half-length against Melee FD's 85.6). Unit 1 (Brawl's `unit_scale`).

**Inputs**: the canonical GameCube pad through Brawl's own mapping (`brawl_game.c`: A attack, B special, X / Y jump, L / R guard, Z attack + guard
= grab, the C-stick smashes), so the conductor's scripts press Brawl's normals unchanged. Brawl has the spot dodge and both rolls (`kinds` all).
Its air dodge stops the fighter in place (no momentum), so a waveland can't bring an airborne fighter down: the table says `air_dodge = false`
(the wavedash becomes the short dash, an airborne defender doesn't dodge). Brawl's own Melee-style air dodge rule (`rule.airdodge.mode 2`) isn't
committed by the pack.

**The hooks** (`rf_brawl.c`): states are `BrawlExt.status` (Fighter.pac action ids). `is_free`: Wait, Walk, Squat, Squat_Wait, Squat_Rv on the
ground. `can_act`: out of hitlag, and `brawl_act_window` (below), or the action script's Allow Interrupt has run (`BrawlExt.iasa`), or Wait /
walks / Dash / Run / the turns / Jump / the mid-air jumps / Fall / the squats. `is_dead`: Dead, Standby. `is_alive`: none of those, nor
Rebirth or Entry. `is_rebirth_wait`: Rebirth with RA-Bit 16 (the platform arrived; its stick terms are on). `is_tumble`: Damage_Fly,
Damage_Fly_Roll. `dodge_seen`: Escape is the spot dodge, Escape_F / _B the rolls, Escape_Air the plan's.
**`is_intangible`** (a field added to `RfGameOps`, NULL for Melee and SSB64): Brawl's `HitBody.state` / `timed` are the game's numbering (0
normal, 1 invincible, 2 intangible: `brawl_hit.c` brawl_hit_set_body), not `SM_HURT_*` (where 2 is invincible), so the conductor's
`state == SM_HURT_INTANGIBLE` test never saw a Brawl dodge. Without it every roll and spot dodge plan failed and stayed in the bag, so every
exchange was a hit fallback (57 of 63 landed, all hits).
**Sounds** (`sfx`): `BRAWL_EV_SFX` (args[BSFX_ID], the brsar index); `BRAWL_EV_HIT_SFX` (the hit's sound, picked by the adapter from the
hitbox's sound type and level: the id is 0x100000 | type << 4 | level); `BRAWL_EV_VOICE` (a Misc Sound List draw: 0x200000 | list, flagged
voice). Brawl has no footstep flag. As SSB64, rfaudio heard no game sounds for the lead measurement ("game sounds heard: 0"), so the blob uses
the default anchor and `sfx_slot_ms` is 0.

**The sim** (NETPLAY_BUILD_ID 0x32D): `brawl_psa.c` gained `brawl_act_window` and the act-out in `brawl_fix_position`'s transition check. A lag
status (Damage .. Damage_Fall: hitstun; Guard_On .. Guard_Damage: shieldstun; Landing .. Landing_Fall_Special: landing; Escape, Escape_F / _B:
dodge; Down_Bound .. Down_Roll, Down_Bound_Damage, Down_Damage, Passive, Passive_Stand: getup; Rebound_Stop, Rebound: rebound) at or past its
`rule.act.*` frame, on a fresh input (attack, special, jump, guard or smash pressed this frame, or the stick crossing Brawl's ±0.25 flick),
gets the situation's standard interrupt groups (Allow Interrupt's: ground 1..8, air 9..18) for that frame's check, so the way out is Brawl's own
terms; if none takes the input the groups go back. Turbo-always (`rules.turbo & 4`) opens the same window on the common normals (Attack11 ..
Attack_Air) from their first frame. `rule.kb.mul` multiplies the knockback before the cap (`brawl_damage.c` brawl_knockback_weight). All off by
default; with no commit nothing runs past the input test.

**The pack** (`b_apply_pack`): the act-out rules at Melee's frames (`@brawl`), `rule.kb.mul`, Turbo 4 with RFR_ENDLAG, and IC-Basic attribute
commits per fighter through `brawl_tune_rows` (walk max x1.35, dash initial x1.3, run max x1.35, jump squat -1 (at least 2), jumps + the air
jumps, air mobility and max air speed x air_speed, horizontal momentum decay x air_friction), and `rule.landing.lag_mul` 0.5.

**Measured** (`app_chartfight --game brawl --fighters A B --chart data/rhythm/fight_test.toml --seed 7`; FD, the pack and the mode's rules on;
87 notes -> 63 targets, 24 merged):

| pair | landed of 63 | missed | off their target | kinds (planned : shown) | teleports | checksum / plan misses |
|---|---|---|---|---|---|---|
| Mario vs Fox | 62 (98.4 %) | 1 | 0 | hit 34, trade 5, clank 5, shield 6, spot 6:5, roll 6 | 0 | 0 / 0 |
| Meta Knight vs Snake | 55 (87.3 %) | 8 | 0 | hit 35, trade 4, clank 4, shield 4, spot 4:2, roll 4 | 0 | 0 / 0 |
| Kirby vs Samus | 53 (84.1 %) | 10 | 0 | hit 20, trade 7, clank 7, shield 6, spot 6:3, roll 7 | 1 | 0 / 0 |
| Marth vs Ike | 50 (79.4 %) | 13 | 0 | hit 27, trade 5, clank 5, shield 5, spot 4:3, roll 4 | 0 | 0 / 0 |
| Pikachu vs King Dedede | 50 (79.4 %) | 13 | 0 | hit 25, trade 5, clank 5, shield 5, spot 5:4, roll 5 | 1 | 0 / 0 |

Mario vs Fox had 28 hit fallbacks (21 of them trades: a trade on Brawl's FD often finds no simultaneous pair). The heavier and longer-launching
pairs lose beats after launches (Marth-Ike, Pikachu-Dedede: 8 and 11 beats lost after a launch). `app_chartfight`'s Brawl check requires 75 % on
Mario vs Fox, as SSB64's.

**Spot dodges shown as rolls**: about half the planned spot dodges show a forward roll (Escape_F) at the contact. The lookahead agrees with the
live sim (no plan misses), and the plan's test takes either dodge, so the exchange holds. The likely cause is Brawl's 10-frame input log: the
guard's transition check replays logged inputs, and a stick flick from the approach takes the roll term. Not fixed (it would need a neutral
stick before the dodge in the shared planner, or a Brawl-only script change).

**In the app** (`smashengine --headless --rhythm-fight 120 --game brawl --rf-chart data/rhythm/fight_test.toml --seed 7 --ticks 1500
--beat-report`, dummy audio, a WAV render): 30 of the 32 targets due by then landed, every exchange on its tick, 30 blobs (0 fallbacks), 0
teleports, 50 act-out / Turbo cancels. The render has sound (RMS -27.7 dB, peak -3.3 dB).

### 16.7 Ultimate (RF-ULT, 2026-12-23)

**The stage: Final Destination** (`fd`, the label "FINAL DEST."; not its Battlefield form "FINAL DEST. BF"). It is flat with no platforms,
like Melee's. The stage factor is measured at the start (`stage_k = 0`). Ultimate's units are Melee-sized (`unit_scale` 1), so the
conductor's distances work unscaled. `app_chartfight` now prefers a label that equals the stage name over one that only contains it. That
is a one-line change in `make_match`, and other games pick the same stage as before.

**Inputs**: the canonical GameCube pad through Ultimate's controller (`ult_game.c` `controller_update`). Ultimate has every kind the conductor
plays: the spot dodge (ESCAPE), the rolls (ESCAPE_F / _B) and the air dodge (ESCAPE_AIR, the directional ESCAPE_AIR_SLIDE). So `kinds` is
`RFK_ALL` and `air_dodge` is true. The conductor's wavedash and waveland are Ultimate's own, with the air dodge's landing lag
(`escape_air_landing_frame`, halved by the pack). In the four runs below the planner never picked a wavedash (dashes instead).

**The hooks** (`rf_ultimate.c`): they read `UltExt.status` (FIGHTER_STATUS_KIND_*, `ult_game.h`), never `e->sm.id`. Hitlag is
`UltExt.stopped` (the hit stop), not `fighter.hitlag`.
- `is_free`: WAIT, WALK, SQUAT, SQUAT_WAIT, SQUAT_RV on the ground.
- `can_act`: `ult_act_window`, or WAIT, WALK, the squats and crawls, TURN, TURN_DASH, TURN_RUN, DASH, RUN, JUMP, JUMP_AERIAL, FLY, FALL, FALL_AERIAL.
- `is_dead`: DEAD and STANDBY. `is_alive` also leaves out REBIRTH. `is_rebirth_wait`: REBIRTH once the platform is down (`rb_move_end`).
- `is_tumble`: DAMAGE_FLY .. DAMAGE_FLY_REFLECT_D (0x49 .. 0x4E).
- `dodge_seen`: ESCAPE is a spot dodge; ESCAPE_AIR / _SLIDE is the planned kind; anything else is a roll.
- `apply_pack`: there is no engine landing rule, so the landing lags are fighter_param lab commits (`SM_PK_ULT_FP`, `ult_tune.h`):
  `landing_attack_air_frame_*`, `landing_frame(_light)` and `escape_air_landing_frame` x 0.5. The speeds are `walk_speed_max`, `dash_speed`
  and `run_speed_max` x 1.3-1.35. The jump squat is `jump_squat_frame` - 1, at least 2. The air params are `jump_count_max`,
  `air_accel_x_mul`, `air_speed_x_stable` and `air_brake_x`.
- `sfx`: `ULT_EV_SE` gives the label's CRC as the id. A sequence or PLAY_FLY_VOICE counts as a voice, and PLAY_STEP as a step.
  `ULT_EV_HIT_SE`, the common hit sound by attribute and level, gets an id of its own (bit 31 | attr | level << 8).

**The sim** (`NETPLAY_BUILD_ID` 0x32F): `ult_status.c` has `ult_act_window` / `ult_act_cancel`, called from `ult_game.c`
`ult_status_chain` before the first status main of the tick. Each status kind has its rule's frame (research/rules/knobs.md
"RF-ULT"). Ultimate's status frame doesn't count the hit stop, Melee's does, so the same 12 frames act a little later after a hit. On a
fresh input (a button's trigger, or a stick crossing 0.25 this tick), Wait's ground groups (`ult_ground_checks`,
sub_wait_ground_check_common) or Fall's air group (`ult_air_checks`, sub_air_check_fall_common) run. These are the groups the interpreted
statuses' natives already call, and the status they ask for replaces the lag status' main for that tick. Turbo-always (`rules.turbo` bit 4)
covers ATTACK .. ATTACK_AIR, and an attack may restart itself (a jab re-pressed). `rule.kb.mul` is in `ult_damage.c` `knockback`, after
rage and before `reaction_max`. All of them default to off, and a plain Ultimate match is unchanged: the Ultimate suite passes
3335 of 3335 (`tools/suite.sh -j 4 ultimate`).

**Measured** (`app_chartfight --game ultimate --fighters A B --chart data/rhythm/fight_test.toml --seed 7`; Final Destination, the pack and
the mode's rules on; 87 notes → 63 targets, 24 merged):

| pair | landed of 63 | missed | off their target | kinds (planned : shown) | teleports | checksum / plan misses | late plans | ms a tick |
|---|---|---|---|---|---|---|---|---|
| Mario vs Fox | 51 (81.0 %) | 12 | 0 | hit 22, trade 6, clank 6, shield 6, spot 5:4, roll 6 | 0 | 0 / 0 | 4 | 29 |
| Pikachu vs Captain Falcon | 51 (81.0 %) | 12 | 0 | hit 30, trade 4, clank 5, shield 4, spot 4, roll 4 | 0 | 0 / 0 | 3 | 22 |
| Donkey Kong vs Link | 50 (79.4 %) | 13 | 0 | hit 35, trade 3, clank 3, shield 3, spot 3, roll 3 | 0 | 0 / 0 | 2 | 31 |
| Kirby vs Samus | 45 (71.4 %) | 18 | 0 | hit 21, trade 5, clank 4, shield 5, spot 5, roll 5 | 1 | 0 / 0 | 4 | 26 |

The one spot dodge shown as a roll (Mario vs Fox, exchange 40) is the defender out of ESCAPE on the contact tick. `dodge_seen` calls every
other dodge a roll. `app_chartfight`'s Ultimate check (the default pair, Mario vs Fox) requires 75 %. In the check run (60 ticks of tail)
it lands 51 of 63, all on their planned ticks, with a blob for every contact.

**In the app** (`smashengine --headless --rhythm-fight 120 --game ultimate --rf-chart data/rhythm/fight_test.toml --seed 7 --ticks 1500
--beat-report`, dummy audio, a scratch settings file, a WAV render): 28 of the 32 targets due by then landed, every exchange on its beat
tick, 28 blobs (0 fallbacks), 0 teleports and 51 act-out / Turbo cancels. The render has sound (RMS -28.8 dB, peak -4.6 dB over 25 s).

**Not done for Ultimate**:
- **The planner's cost.** Ultimate's sim is much slower to roll out than Melee's or SSB64's: 22-31 ms a tick in `app_chartfight`, against
  about 1-2 ms for SSB64. In the app the average is 15.3 ms a tick and the longest step 1410 ms (a plan's rollouts). That stalls a
  real-time match for about a second at a plan, and only a headless or offline run (a WAV render, the studio's preview) keeps up. Two things
  would fix it: planning on a worker thread ahead of the match, or fewer and shorter rollouts for this game (a per-game rollout budget in
  the table). Both are changes to the shared conductor, so they're left to a later pass.
- rfaudio's sound-lead measurement, the same as SSB64's: Ultimate's audio adapter has no `voice_cause` ("game sounds heard: 0", "no sound
  at the contact" in the beat report). The blob uses the default anchor and no `<cache>/ultimate/rhythmfight_sounds.txt` is written.
  `sfx_slot_ms` is 0.
- The rhythm studio's fight preview with an Ultimate pair (`ultimate:mario`) goes through the same `rh_fight_start` but wasn't captured.

## 17. Deferred to the optimization pass (2026-12-23)

The player: "optimizing ultimate's state and rhythm mode planning will be in the optimization pass. i notice melee also has issues where
occasionally a second long stutter will happen presumably from planning." Recorded, not fixed now:
- Ultimate's rollouts run 22-31 ms a tick in app_chartfight (15-25x SSB64's); a live Ultimate rhythm fight steps up to ~1.4 s on a plan
  (§16.7).
- Melee live: an occasional ~1 s stutter, presumably a plan's rollouts on the frame thread (unmeasured).
- Candidates: planning on a worker thread ahead of the match tick (the plan is a pure function of a snapshot), a per-game rollout budget
  in RfGameOps, cheaper Ultimate state copies / interpreter steps for rollouts.

## 18. The planner without frame stalls (RH-PREDICT, 2026-12-23)

Answers §17. Measured with app_chartfight on data/rhythm/fight_test.toml (63 targets), seed 7 unless said, on a shared machine (load
12-25: wall times are noisy, rollout tick counts are not). The code is engine/frontend/rhythmfight.c; the unfixed findings are in
research/perf/rhythm_planner.md.

### 18.1 Why a plan is long

A plan is a search: candidate scripts rolled out in a scratch Sim from a snapshot of the World. Most plans take 2000-5000 rollout ticks.
A few take far more: a trade or a dodge whose candidates all miss walks every offset and response (Melee's worst plan 18259 rollout
ticks, Ultimate's 51038). Before, each tick gave the planner a fixed 400 rollout ticks, and a plan still unfinished when its beat came was
finished at once on the frame: that is the stutter. Per rollout tick: SSB64 ~0.01 ms, Melee ~0.023 ms, Ultimate ~0.11 ms (before ULT-PERF).

| before (release) | landed | longest step | steps over 20 ms | ms a tick |
|---|---|---|---|---|
| Melee Fox-Marth | 60/63 | 93-118 ms | 11 | 2.8-3.1 |
| SSB64 Mario-Fox | 54/63 | 27-30 ms | a few | 0.70 |
| Ultimate Mario-Fox | 51/63 | 2441 ms | 642 (every slice ~45 ms) | 17-18 |

### 18.2 What changed

- Checkpoints: a rollout whose inputs match an earlier rollout's for its first ticks loads that rollout's saved state and replays the
  observations it recorded (RfCkCache, 24 states). Exactly the same results; 51-54% of rollout ticks skipped.
- The planner thread: the job runs as a coroutine on its own thread in strict turns with the caller (never at once: the games' statics are
  shared), within a wall-time budget a tick (RfConfig.budget_ms: 6 ms, up to budget_max_ms 10 as the queue's slack falls under 60 ticks).
  The queue holds 6 plans (was 3). RF_NOTHREAD=1 plans inline with the old rollout-tick budget.
- Idle turns (rhythmfight_idle_begin / _end): the planner also runs while the app's frame waits for the display (the swapchain image in
  gfx_frame_begin, the swap in gfx_frame_submit; main.c rf_idle). Nothing of the engine runs on the main thread then. With idle turns
  coming, the step's own budget drops to 2 ms.
- Plans independent of timing. The thread makes the planner run a varying distance ahead, so three things that depended on it were made
  fixed: a blow's winner counts as known to a plan only RF_BLOW_NEED..RF_BLOW_PLAN ticks after it is given (blow_known); the conductor's
  random draws and chain state (RfChain) rewind to the first dropped plan's; a relist keeps the plan that is playing (requeue) instead of
  rebasing on the live World. Checked: the threaded, inline, --display-wait and --vsync runs print the same exchanges line for line
  (Melee, Ultimate, SSB64; only timing lines differ).
- Ultimate caps a plan's search at 22000 rollout ticks (RfGameOps.job_cap; RF_JOB_CAP overrides): the best plan so far, else the beat
  left without contact. Counted in rollout ticks, so the same however fast the machine.
- Two older bugs: escalate and job_start's skip could plan an ordinary exchange onto a blow's tick.
- Measuring: the report's "planner wall time" line (longest step and its tick, steps over 16.7 / 20 / 33 ms, the start's measuring,
  the longest plan finished at once), "rollout checkpoints", "planning while the display waited"; RF_STEPLOG=path (tick, ms, queue per
  step); RF_JOBLOG=1 (each plan's rollout ticks). app_chartfight --budget-ms, --display-wait MS, --vsync R (real-time 60 Hz frames with
  R ms of render and the rest an idle turn).

### 18.3 After

| after | landed | longest step | steps over 20 ms | notes |
|---|---|---|---|---|
| Melee Fox-Marth | 62/63 | 9.3 ms | 0 | --vsync 4: longest frame 15.6 ms, 0 past refresh |
| SSB64 Mario-Fox | 58/63 | 6.1 ms | 0 | --vsync 4: 15.9 ms, 0 |
| Brawl | 60/63 | 10.4 ms | 0 | --vsync 4: 16.1 ms, 0 |
| Smash 4 | 57/63 | 8.1 ms | 0 | --vsync 4: 14.6 ms, 0 |
| Ultimate Mario-Fox | 54/63 | 13 ms (--display-wait 8, load 12) | 0 | load 22: 16-21 late plans, 660-790 ms |

Hit rates over seeds (fight_test, landed of 63): Ultimate old 50/54/47/51 (seeds 1/2/3/7), now 53/56/55/54. Melee seeds 1-6, 8, 9: old
60.0, new 58.4 on average before requeue (chance: the rewound draws differ; seeds 10-19 59.6 vs 59.2). Melee contests (seeds 1, 2, 3, 7)
new/old 31/27, 34/35, 35/30, 35/25, 3/3 blows each. SSB64 contests over 12 seeds 28.1 vs 28.3 notes, 29/36 vs 31/36 blows (KO / revival
chance). The live plans differ from release's (other random draws once the rules above made them timing-independent); hit rates are the
same or better.

### 18.4 Left

Ultimate needs about 4.5 ms of planning a tick on average (with checkpoints) and bursts of 1-2 s. On an idle machine the swap's wait
covers it; on a loaded one, plans still come late. ULT-PERF's 2.1-2.3x faster Ultimate tick (not on this branch yet) should cover most
of it: re-measure against release once it lands. The rest is in research/perf/rhythm_planner.md.
