# Controls and competitive input options: plan (2026-12-06)

*A planning document for the work, not a spec of something built. Started from the player's requests of 2026-12-05 / 06
(buffer toggles, Ultimate's hold buffer and short-hop macro, a controls screen per game, SSB64's GameCube layout, the C-stick
smash hold). Items marked **verify** needed a recording or a code read before they are built (done 2026-12-06, §8 step 1); **decide** needs the player.*

## 1. Goals

- One **Controls** screen with **six tabs**: first an **All games** tab, then one per game (SSB64, Melee, Brawl, Smash 4, Ultimate). The All games tab holds the player's base layout and the options every game shares;
  **each game's tab is an override on top of it** (2026-12-06, the player's: "if you like jump as L you only have to set it
  once"). A game tab shows every setting as inherited until the player changes it there; "reset to All games" undoes it.
- The competitive and "controllery" options for every game live there, in the player's profile, whether they are a local
  remap or something the sim must know.
- Defaults are each game as it shipped (and as the traces check). The only planned default change is SSB64's GameCube
  layout (§4.1).

## 2. Two kinds of option, one screen

Where an option shows in the UI is independent of how its value travels (FRONTEND §3.2).

| Kind | Examples | Where it applies | Synced? |
|---|---|---|---|
| **Local** | button remaps, keyboard layout, deadzone / calibration, rumble | before the wire: device -> `PadFrame` | no: rooms never see it |
| **Sim** | buffer frames, hold buffer, short-hop macro, tap jump, C-stick mode and smash hold, A+B smash, stick sensitivity, UCF | inside the sim: each game's input policy (ARCHITECTURE §4.1) | **yes**: copied into the player's match slot at lock-in |

- **Profile.** A per-player controls profile (named, like a Smash name), stored locally with the settings. It stores the All
  games tab in full and, per game, only the settings overridden there (both kinds). A player picks a profile when they join (CSS), as a name in Smash.
- **Into the match.** When the player locks in on the select screen, the sim options of **the game of their fighter** are
  copied from the profile into their `MatchSlot` (fsession.h: today `active, game, fighter, kind, costume, flags`; the flag byte
  is full: CPU level in its top four bits). A new compact field (an `InputOpts`: a few bytes, §6) carries them. The slot rides
  the wire and the replay header, so every peer and every replay applies the same options. A player with several bodies
  (Pokemon Trainer, Pyra / Mythra, Ice Climbers) uses one game's page: all bodies are that game's.
- **Room rules override.** Per sim option the room's rules say: *players choose* / *everyone game default* / *forced value*.
  The controls screen shows "set by room" next to an overridden option. Ranked rooms would force defaults or a value.
- **Changing it mid-match**: not planned (it would have to be a synced event in the input stream). Pre-match only.
- **Mixed matches**: each fighter applies its own game's options under its own game's rules; nothing crosses games.
- **Traces and suites always run the game defaults.** The options are never on in trace tests.

## 3. The All games tab (the base every game inherits)

The settings every game has, set once here; a game tab overrides any of them for that game only. Resolution: the game tab's
value if it overrides, else the All games value, else the game's own default ("game default" is itself a value here, so an
All games setting can be left to each game).

| Option | Values | Default | Notes |
|---|---|---|---|
| Button mapping | any physical button -> a common action (attack, special, jump, shield, grab, taunt, C-stick) | the GameCube layout the games share | local. A game tab remaps only what differs (SSB64 classic N64, a game-only action) |
| C-stick | smash / tilt / special / off (game-dependent list) | the game's own | sim. SSB64's new default: directional smash (§4.1) |
| **C-stick smash hold** | hold charges the smash / no hold | **the game's own**: Melee no hold, Ultimate hold (claim `ult.input.cstick-hold`), Brawl no hold (recorded: `brawl.input.cstick-smash-hold`), Smash 4 hold (recorded through the GamePad, 2026-12-07: `sm4sh.input.cstick-smash-hold`) | sim. The player's request: "toggle whether holding the c stick holds a smash attack or doesn't, with the default being each game's current default" |
| **Tap jump** | on / off | **on** (every game ships it on) | sim, every game (FRONTEND notes Brawl's "a toggle would be a synced MatchDesc option"); off = jumping only by the jump buttons. Brawl's is always on today: needs the toggle; SSB64, Melee, Smash 4, Ultimate likewise |
| Buffer frames | game default, or 1-30 (1 = none: a press counts only on its own frame) | game default | sim. Not for SSB64 / Melee (no buffer of their own); §4 |

The "buffer frames = N" definition: a press counts if it was made within the last N frames, the current frame included. 1 is
Project+'s "no buffer"; 3 is P+'s Input Assistance; 10 is Smash 4's and Ultimate's default; Brawl's default is its 10-frame
controller log.

**The buffer leaves the param packs (decided 2026-12-06, done 2026-12-07 by PB-CTL-BRAWL).** Brawl's buffer was a pack rule,
`rule.buffer.frames@brawl` (research/rules/knobs.md Group 1; `data/packs/pm_lite.toml` set it to 0). Base Brawl uses its buffer
too, so it belongs to the player, not to a pack: the rule is removed from `sm_params.def`, the Brawl transition check reads the
player's `SmInputOpts.buffer` instead (§4.3), `pm_lite.toml` drops its line (a room that wants no buffer forces 1 through the room
rule, §2), and knobs.md records the move. The registry entry had not shipped, so removing it was allowed.

## 4. Per-game pages

### 4.1 SSB64

**Built (2026-12-07, PB-CTL-SSB64).** The options are read by `ssb64_game.c input_from_pad` (the layout, the C-stick mode)
and the input stage (`input_latch` / `cstick_smash`: the C-stick smash and its hold; `ssb64_states.c tap_jump`), from the
port's `SmInputOpts`; with every option at 0 the GameCube layout plays (below), and the trace harnesses pin the classic one.

- **Default layout: GameCube-style, like the other games** (`SmInputOpts.layout` 0 or `gamecube`). A attack, B special,
  X / Y jump (the N64 C-up), **L / R shield** (the N64 Z), **Z grab**, **C-stick = directional smash attacks**, D-pad up
  taunt. **Classic N64** (`layout=n64`) is today's mapping exactly: Z and L the N64 Z (shield), R the N64 R (grab), the
  C-stick the C-buttons. An N64 pad's C-buttons pass through in both (`ssb64_layout_n64`, `ssb64_cstick_mode`, ssb64_game.h).
- **Z as grab**: SSB64's grab is Z held with A tapped, and the N64 R adds A and Z to the held buttons (claim
  `ssb64.input.grab-macro`, decomp + recording: R tapped grabs, R held grabs then shields). The GameCube Z is the N64
  **R**, so a Z tap grabs and a Z hold grabs then shields, as R does; in the air it is R's A + Z too (the neutral air,
  as Z in Melee, and a Z-cancel press; the GameCube layout Z-cancels with L / R).
- **The C-stick** (`cstick`): the layout's own (0: smash on the GameCube layout, C-buttons on the N64 one), `smash`,
  `cbuttons` or `off`; the other games' modes (tilt, special, ...) read as the layout's own. `cbuttons` is the old mapping
  (the dominant axis past half, |c| >= 64, x on a tie); `smash` passes the C-stick on in `InputRaw.cstick_x / _y` and the
  input stage makes the smash:
  - On the tick the C-stick is pushed into a direction (its dominant axis past half, from neutral or from another
    direction), the stick reads 80 that way (the other axis 0) and A is tapped **on the same tick**, so on the ground it is
    SSB64's own smash input (claim `ssb64.input.smash-tap-window`: A with |x| >= 56 / |y| >= 53 while the axis's tap count
    is small; the push sets the count to 1 as a stick passing 20 does, even with the main stick already out). The stick is
    written only with the A and only on that tick (a stick out without A would start a Dash or a Turn); the main stick is
    back the next.
  - In the air the same write picks the aerial of that direction (|stick| >= 20, ftCommonAttackAirCheckInterruptCommon);
    the axis's tap count is left spent, so a C-stick down doesn't also fast-fall and a C-stick up doesn't also jump
    (the hold count is fresh: an item's smash throw, as the stick's).
  - In hitlag the C-stick waits: a push made in hitlag smashes on its first tick out.
  - Checked: the suite's `ctl_cstick_smash` (ctl_smash_grab's three tap-1 smash trials made by the C-stick alone) against
    the game's own stick smash recording, frame for frame (only the input fields the tick after differ: the recording held
    the stick and A two ticks); `frontend_ssb64ctl` every direction on the ground and in the air against the stick snapped
    with A.
- **C-stick smash hold** (`cstick_hold`, default **no hold**, decided 2026-12-06): a held C-stick makes one smash and A
  only on its first tick; on, A stays held while the C-stick stays out. In SSB64 that changes almost nothing: smashes don't
  charge, the jab and the rapid jab go on by taps or releases (ftcommonattack1.c, ftcommonattack100.c); the only reader of
  a held A is the Fire Flower, which keeps firing (ftCommonFireFlowerShootProcAccessory).
- **Tap jump** (`tapjump`, default on): off, the stick up never jumps (the ground's KneeBend, the air jump, Kirby's and
  Jigglypuff's later air jumps); X / Y and the C-buttons still do.
- **Traces**: SSB64's scenarios feed N64 input to the fighters as it is (ssb64sim's scripts), so the layout never reaches
  them; the harnesses that feed canonical pads (xgamesim, `ssb64sim --bench`) are pinned to the classic layout by
  `sm_inopts_pin_recorded` (sm_inopts.h, with Melee's UCF), unless `--input-opts` names it.
- **Elsewhere**: the CPU (cpu.c) grabs with Z, or R when its slot's layout is N64 (a room rule); the bots shield with L
  (either layout); the keyboard's grab key sends Z for every game (a keyboard player on the classic layout gets the N64 Z:
  the controls profile's layout isn't known to the keyboard mapping yet); sndaudit grabs with Z. padlink, which drives
  the real game in the emulator, still maps a GameCube pad as the classic layout (the C-stick smash there would need the
  push's edge outside the game).
- An old settings file's C-stick value (`p<n>.cstick`, including its C-buttons default) moves into the profile as the
  SSB64 tab's `cstick` (below), so a player who used the app before keeps the C-buttons on the C-stick (with the GameCube
  buttons) until they change it on the controls screen.
- **Folded in (2026-12-07, PB-CTL-PAD)**: the app's per-player "C-stick acts as N64 C-buttons" setting (settings.ini
  `p<n>.cstick`, C-buttons / smash / off, a local remap before the wire) is gone. The C-stick goes on the wire as it is and
  `ssb64_game.c input_from_pad` reads the port's `SmInputOpts.cstick`: the game's own (0), `cbuttons` and, until the
  C-stick smash above is built, `smash` make the C-stick's dominant axis past half (|c| >= 64, x on a tie) the matching
  C-button, exactly as the remap did; `off` ignores it. The layout field is not read yet (today's mapping is the default).
  An old settings file's `p<n>.cstick` is ignored, not migrated (nothing shipped with it; decided 2026-12-07), so every
  player starts on the default. The settings overlay's per-player C-STICK row went with it (the controls screen, §5, shows it).

### 4.2 Melee

- Layout: Melee's own (Z grab, L / R analog shield with light shield, C-stick smash).
- Options: C-stick (smash / tilt?: **decide** whether a tilt-stick mode is wanted; vanilla has smash only, nothing to record),
  C-stick smash hold (default no hold), tap jump (default on), **UCF** (§4.2.1; a synced per-player choice, FRONTEND §3.2,
  default on: built 2026-12-07), analog trigger behaviour (light shield on / off: a local
  remap, checked by code read: `PadFrame` carries the analog `l` / `r` (engine/session/pad.h) and Melee reads the light
  shield from that value, so rewriting it before the wire needs no sim knowledge).
- No buffer option (Melee has no buffer; adding one would be a new mechanic: out of scope here, note for later).
- **Tap jump: built (2026-12-07, PB-CTL-MELEE).** A sim option (`SmInputOpts` `SM_INF_TAP_JUMP`, on by default as the game
  ships; Melee itself has no setting). Off, the main stick never stands for the jump button: `melee_tap_jump` is asked by
  every stick-up jump test the module has (claim `melee.input.tap-jump-sites`): `ftCo_Jump_GetInput` (the ground jump,
  out of shield, off the ledge, CargoJump, the tumble's and Kirby's mouthful jumps), `fn_800CAF78` (the relaxed threshold
  of Dash / Run), `ft_did_jump` (the double jump), `ftCo_800D730C` (Kirby's and Jigglypuff's held multi-jump), Peach's
  float held, the jump when a grab runs out (CaptureWait, Thrown) and the split twin's KneeBend. X / Y work as before. The
  up smash: with tap jump on a stick flick starts KneeBend and A in it is the jump-cancelled up smash; off, the flick and
  A are an up smash straight from Wait. The JC grab (Z in KneeBend) is unchanged. Not gated: the C-stick's jump out of
  shield (`ftCo_800DF910` in `ftCo_800CB024`: its own input, `JumpInput_CStick`, not the main stick standing for the jump
  button, so it is always on, decided 2026-12-07; built by PB-M-CSTICK-OOS with the C-stick's roll and spot dodge out of
  shield, claims `melee.input.cstick-oos-jump` / `-roll` / `-spotdodge`, ctest `melee_tapjump` guard_c and suite entry
  hits_oos_cstick_jump.tapoff), Kirby's inhaled victim's stick hop (an escape). Default
  unchanged in every trace (no pin needed). Test: ctest `melee_tapjump` (each case with the default, on, off and a room
  forcing it off).
- **Light shield off: built (2026-12-07, PB-CTL-MELEE),** a local remap (`CTL_F_LIGHT_SHIELD`, default on).
  `gcpad_light_shield_off` (engine/frontend/gcpad.h) sends a trigger travel Melee reads as a press (43 and up: 0.3 of
  HSD's 140, claim `melee.input.light-shield-travel`) as the full 255. Chosen over "a partial press reads 0": every shield
  is a full shield, as a press to the end of the travel gives, and every other analog action (the shield grab, the tech,
  the item throw, the powershield window's start) still comes on the same frame; the air dodge still takes the click.
  Reading a partial press as 0 would
  instead remove those analog actions and start the powershield window at the click (an easier powershield than the
  controller gives). It runs in `ctlmap_apply` for a Melee fighter, after the button remap (PB-CTL-SCREEN's marked spot).
  Test: frontend_gcpad (A2: the same 43 press reads 1.0 on its first tick with the remap, 42 still nothing, the threshold
  checked against the disc).

#### 4.2.1 UCF (Universal Controller Fix): match Slippi's 0.84

**Version.** Slippi's Dolphin carries **UCF 0.84** in its *Required: General Codes* (always on in Slippi play), NTSC 1.02
(`project-slippi/dolphin` `Data/Sys/GameSettings/GALE01r2.ini`, checked 2026-12-06). We match 0.84. Its source is Altimor's C++
(`AltimorTASDK/ucf`: `src/`, built to gecko codes by `cpp2gecko`, symbol maps for 1.00 / 1.01 / 1.02 / PAL). The repository
has **no licence**, so it is a specification only: read it (and its published description) and write our own, citing the
hook and the rule (DESIGN §2, as with the decomps). Never copy its code.

**The parts, and where Slippi hooks them** (the gecko injection addresses in that ini, all NTSC 1.02):

| Part | Hook | Rule (UCF 0.84's description) |
|---|---|---|
| Pad buffer + 1.0 cardinals | `0x8006B460` | Keeps the last frames' stick (every other part reads it). 1.0 cardinals: the centre half of the 0.9875 band around a 1.0 coordinate (6 units each side) also gives 1.0 when that axis is >= 80 units out, so 1.0 is reachable on worn or off-centre notches. Zelda's grounded side up B is excepted (edge-cancel setups need 0.9875) |
| Dashback | `0x800C9A44` | Tilt intent: a dashback read in the tilt-turn zone (23..63 units) becomes a dashback if the stick moved more than 75 units over that frame and the next. Ice Climbers: Nana is given the matching controller state |
| Shield drop | `0x800998A4` | Axe / Sung method only (shield angled fully sideways long enough that rolling that way is disabled, stick on the rim): the spot dodge's start moves from y -0.7 to -0.8, so the shield-drop band's bottom goes from -0.6875 to -0.7875. 0.84: platforms only (on solid ground the same motion still spot dodges). Nana: matching state |
| Shield drop extended | `0x8009A0B8` | Same setup, stick at y -0.6125..-0.65 with vertical speed over 44 units across the last 2 frames and still in that band the next frame: the band's top moves to -0.6125 and the shield drop fires (for notches above the vanilla -0.6625). Nana: matching state |
| Wiggle out of tumble | `0x800908F4` | The tilt-intent rule applied to the tumble wiggle |
| SDI frame 1 | `0x8008E54C` | The first SDI frame ignores the previous frame's non-deadzone, non-SDI stick (vanilla drops a frame-1 SDI when the stick was outside the deadzone on the hit frame) |
| Shield SDI frame 1 | `0x80093294` | The same for shield SDI |
| Dash out of crouch | `0x800D65EC` (SquatRv) | The three rim coordinates (±0.7875, -0.6), (±0.7875, -0.6125), (±0.775, -0.6125) keep the crouch one frame instead of standing, so a dash / dashback out of crouch proceeds |
| UCF text | `0x802662D0` | The on-screen "UCF" indicator (presentation; ours would be a HUD tag) |

**Built (2026-12-07, PB-CTL-UCF).** `engine/games/melee/melee_ucf.c`, read from the fighter's `SmInputOpts` flag
`SM_INF_UCF` (`melee_ucf_on`: the game default is **on**, so a zeroed slot plays UCF as Slippi does). Its rules come from
UCF's source read as a specification (claim `melee.input.ucf084-rules`), each at the game's own check:
- the pad buffer (`MeleeInput.ucf_raw`: the raw stick of this frame and the two before) and the 1.0 cardinals (stick and
  C-stick; not while Zelda is in SpecialHiStart, state 349) in the input latch after the stick timers (`melee_ucf_pad`,
  Fighter_procInput + 0x750), with the extended shield-drop band count (`MeleeInput.ucf_sdrop`);
- the dashback in Turn's interrupt after its first facing flip (`melee_ucf_dashback`), handing Nana the matching input
  through the newest frame of the player's follow queue;
- the Axe / Sung shield drop in both spot-dodge checks (`melee_ucf_no_spotdodge`, platforms only) and the extended band in
  Guard's drop-through check (`melee_ucf_sdrop_extended`);
- the tumble wiggle's timer test (`melee_ucf_wiggle`), SDI and shield SDI's first frame (`melee_ucf_sdi`; the vanilla
  `active_sticky.lstick.y` it reads is now kept too, `MeleeInput.sticky_ly`), the dash out of crouch's SquatRv threshold
  (`melee_ucf_squatrv_threshold`).
A partner (Nana, a CPU fighter to UCF) keeps no buffer: its tilt-intent and band tests read its leader's, as the game's
per-port data makes them. Not built: the on-screen "UCF" text (presentation; a HUD tag stays optional).

The trace harnesses pin it **off** (`sm_inopts_pin_recorded` in `harness_run`: every port runs vanilla unless
`--input-opts` names the option), so every existing scenario and melee-xr stay vanilla. Tests: the `tests/melee/ucf/`
scenarios are suite entries both ways (off against `*.vanilla.jsonl`, `--input-opts P1:ucf=on` against `*.ucf084.jsonl`);
ctest `melee_ucf` checks the default (on), set off / on, a room forcing off and forcing the default, and the harness pin.
Needs the controls work's `NETPLAY_BUILD_ID` bump (MeleeInput grew: sim state).

**Verification.** UCF is gecko codes, so the Dolphin probe can record Melee with the same 0.84 codeset applied: the same
scenarios with and without it, as two trace sets; ours with the flag on must equal the UCF traces, with it off the vanilla
ones (the suites' default stays vanilla). Scenarios per part: a dashback from standing with the stick read at 30 / 50 units,
the Axe shield drop on a platform with diagonal notches at -0.66, -0.72, -0.76 and on solid ground, the extended range at
-0.63, a tumble wiggle through the tilt zone, frame-1 SDI and shield SDI after an off-deadzone hit frame, the three crouch
coordinates, a 1.0 cardinal at 4 units off-axis (and Zelda's up B).

**Recorded (2026-12-06).** `tests/melee/ucf/` (13 scenarios), each traced vanilla and with Slippi's 0.84 codeset applied by
the Dolphin probe (`run_probe.py --gecko FILE`; the codes are kept in the cache dir, never in the repo):
`build-sim/melee/ucf/<name>.vanilla.jsonl` and `<name>.ucf084.jsonl`. Findings, claims `melee.input.ucf084-*`: the dashback
from standing through 30 / 50 units is a Dash on the full-flick tick with UCF, a slow Turn then a Dash 5 ticks later without
(out of a dash both equal); on the platform the -0.725 and -0.7625 notches drop with UCF and spot dodge without, -0.6625
drops in both, the extended -0.625 drops with UCF only; on solid ground all four equal; the tilt-zone tumble wiggle is taken
with UCF only; the three crouch coordinates keep the crouch and dash with UCF, stand up (SquatRv) without; the 1.0
cardinals read 1.0 for (80, 4) and (-90, -5) with UCF only.

**Settled (2026-12-07, PB-CTL-UCF)** from the source, with new pairs `ucf_sdi_f1`, `ucf_sdi_f2`, `ucf_shield_sdi_f1`,
`ucf_shield_sdi_f2`, `ucf_ic_dashback`, `ucf_ic_shielddrop`: frame-1 SDI is a stick that left the deadzone at most one
tick before the first hitlag tick (the hit stamps the vanilla timers), under the SDI magnitude on the hit tick, then a raw
move over 62 units in two polls (`melee.input.ucf084-sdi`; the extra shield SDI of `ucf_shield_sdi` is UCF's signed
compare); Zelda's exception is SpecialHiStart alone, already in `ucf_zelda_upb` (0.9875 in both through state 349, 1.0
with UCF from 350: `-cardinal`); with the Ice Climbers, Nana dashes back and shield drops with Popo (`-ic`).

**Default: on** (decided 2026-12-06, as Slippi; the traces still run vanilla, the option off).

### 4.3 Brawl (and Project+)

- Layout: Brawl's GameCube layout (the current `pad_input`: X / Y jump, L / R shield, Z = attack + guard, C-stick smash).
- Options: C-stick (the game's controls screen assigns any of Attack, Jump, Shield, Grab, Taunt, Special, Smash to an input,
  plus the Tap Jump toggle: claim `brawl.ui.controls-options`, from its strings; the per-input lists are not in the text),
  C-stick smash hold (default **no hold**, recorded: `brawl.input.cstick-smash-hold`), tap jump, **buffer frames**, shield /
  grab button choices. (P+'s model of 1 / 3 / 1-30 is the reference for the values; the P+ variant itself is to be removed
  from the release, see the release checklist.)
- **Built (2026-12-07, PB-CTL-BRAWL)**: the two sim options, read from the fighter's `SmInputOpts`:
  - **Buffer frames** (`SmInputOpts.buffer`; engine/games/brawl/brawl_game.c `brawl_buffer_entries`, read by
    `brawl_check_transition`): buffer N replays the newest N - 1 entries of the controller log after the current input (§3's
    count: the current frame included), so 1 is no buffer and N takes a press up to N - 1 frames before the interrupt. The
    default (0) is Brawl's own log of 10 entries: a press 10 ticks before an interrupt is taken, 11 is not
    (`brawl.input.buffer-length`, the recorded ctl_buffer_escape, which the sim matches at the default), which is **11 in the
    option's count**; buffer 11 is byte-identical to the default, buffer 10 one frame shorter. The log is kept 29 entries
    long (`BRAWL_PAD_LOG_MAX`) so buffers past Brawl's own reach their full length; at the default only the newest 10 are
    read. The P+ variant reads the same option (it had no buffer code of its own: it used Brawl's log unless a pack set the
    rule).
  - **Tap jump** (`SM_INF_TAP_JUMP`, default on): Brawl's own setting is the controller bit 0x8000 (button slot 16) that the
    pad config holds while tap jump is on (`brawl.input.gc-mapping`); off, `pad_input` never sets it
    (`brawl.input.tap-jump-bit`). Every stick jump the game gates on it follows: the ground jump and the jump out of shield
    (the transition terms' requirement 0x2725, tap jump on), the midair jump (the jump terms' 0x2725 and requirement 0x2710's
    stick branch for the multi-jumpers). The stick flicked up with A is the up smash either way. Stick-up actions the game does
    not gate on the bit stay as they are: the ledge's flick up, a ledge jump (Cliff_Jump1; Cliff_Wait's execStatus reads the
    stick only, `brawl.input.tap-jump-ungated`), Diddy Kong's Monkey Flip cling jump, R.O.B.'s Robo Burner thrust, Peach's
    Parasol. A partner (Nana) keeps tap jump on: she plays her own controller (`brawl.input.tap-jump-partner`,
    unverified).
  - Tests: frontend_brawlrules part 5 (buffer 1 .. 12 and 30 over Fox's spot dodge, a step per frame, the default equal to
    11; an aerial landing's buffered jump dropped at 1; a room's forced buffer 1; tap jump off: no stick jump from standing,
    out of shield or in the air, the jump button still jumps, the up smash and the ledge's flick-up jump the same either way;
    tap jump set on and buffer 11 byte-identical to the default).
    `brawlsim --input-opts P2:buffer=N` over tests/brawl/controls/ctl_buffer_escape.txt gives N jabs of the 15 trials
    (the default 11, as recorded).
- Competitive rules that are not controls but players ask for together (§7): tripping off.

#### 4.3.1 The buffer in a pack (built 2026-12-08, PB-CTL-PACKBUF)

The player's decision (2026-12-08): PM-lite plays with no input buffer, as Melee does, for every fighter, without changing what
a player's BUFFER FRAMES does in base Brawl. So a param pack can carry **controller rules**, and Brawl's tab has a second
buffer row used only under a pack that takes the buffer over.

- **The pack's side**: an optional `[controls]` section naming the options it takes over (`buffer = true`; sm_pack.h,
  data/README.md "packs/"). Generic over the option names (sm_inopts.h); an option can be taken over only when it has an
  "in a pack" value (`sm_inopt_pack_option`: the buffer's is `SM_INOPT_PACK_BUFFER`), any other name is skipped and counted.
  `SmPack.controls` holds a bit per option; the section is in the pack's hash (a pack without it hashes as before), in
  `sm_pack_write`, and so in what a room sends and the receiver checks against the hash. `data/packs/pm_lite.toml` takes the
  buffer over.
- **The player's side**: BUFFER IN A PACK, right under BUFFER FRAMES on the Brawl tab (`CTL_F_PACK_BUFFER`, profile key
  `pack_buffer`, stored and resolved like the other options with the All games / Brawl layering; the All games tab does not
  show it). Values: OFF (the default, 0: one frame, no buffer), THE GAME'S OWN (`SM_INOPT_PACKBUF_GAME`: Brawl's 10-frame
  log), 2..30 frames. It travels in `SmInputOpts.pack_buffer` (the struct's first padding byte), so it rides the existing
  `PAD_SYS_OPTS` pieces and `MatchSlot.input` unchanged in size.
- **Resolution**, in order: (1) the descriptor fills each slot with the player's options for their fighter's game (a CPU's
  are zero: BUFFER IN A PACK at its default, off); (2) the room's rules go over the slot, and a rule over the buffer sets
  the buffer in a pack too (EVERYONE: GAME DEFAULT makes it the game's own, a forced N makes it N), so the room still wins;
  the buffer in a pack has no rule of its own (`sm_inrule_own`), and "set by room" shows on its row through the buffer's
  rule; (3) at the match's start (`begin_match`), if the match's pack takes the buffer over, each active **Brawl** slot's
  buffer becomes its buffer in a pack (`fsession_slot_apply_pack` / `sm_inopts_take_pack`), written into the descriptor
  itself, then bound to the Sim. Another game's fighter in such a match keeps its BUFFER FRAMES (only Brawl's tab has the
  row). Step 3 happens at the match boundary rather than at lock-in because a peer may still be receiving the pack then
  (a pack chosen mid-room is sent while the players pick); `begin_match` already refuses to start without it, and the
  pack's hash covers `[controls]`, so every peer resolves the same buffer from the same synced state. The step is
  idempotent (`pack_buffer` is kept), so a restart or a replay gets the same.
- **Layout changes** (the build id is bumped at merge): `SmInputOpts._pad[0]` became `pack_buffer` (still 8 bytes);
  `SmInOpt` gained `SM_INOPT_PACK_BUFFER` (`SM_INOPT_COUNT` 11), so `SmInputRule` holds 11 modes and values and two padding
  bytes (still 24) and `FsOptStamp.sent` one more entry; `SmPack` gained `controls`. A pack with `[controls]` has a new hash.
- Tests: core_inopts (the values, the rule over it, `sm_inopts_take_pack`), core_pack (`[controls]` parsed, skipped names,
  write then parse, the hash), frontend_inopts B (no pack, pm_lite, a pack without the section, CPUs, another game, the
  room's force and default over the pack, the pack received against its hash), frontend_ctlmap (the row, its values and
  words, the profile file), frontend_brawlrules part 5 (a Brawl match bound under such a pack and under pm_lite).
- **Input delay (2026-12-18)**: `SmInputOpts.delay` (the last padding byte, 0..10 ticks, `SM_INOPT_DELAY`, profile key
  `delay`), an INPUT DELAY row on every game tab (after the buffer rows; not on All games). Opt-in per player and game;
  no room rule over it. Applied by the sim for every game (`sim_step_pads`, a ring per port in `World.indelay`); see
  FRONTEND.md "Input delay". `SmInputRule`'s two padding bytes went to the new option's entries (still 24 bytes).

### 4.4 Smash 4

- Layout: Smash 4's GameCube layout.
- Options: C-stick (smash / tilt / special; the game's screen offers Attack, Special Move, Jump, Shield, Grab, Smash Attack,
  Up / Side / Down Smash, Taunts and the Tap Jump toggle, and has no A + B smash: claim `sm4sh.ui.controls-options`), C-stick
  smash hold (default **hold**, recorded 2026-12-07 through the GamePad: the C-stick smash charges while the stick stays out
  and releases by itself at the charge's end as with A, `sm4sh.input.cstick-smash-hold`; the mapping writes the C-stick into
  the source's stick and buttons, `sm4sh.input.cstick-pad-word`), tap jump (default on; the ledge's flick-up jump stays on
  with it off, recorded: `sm4sh.input.cliff-flick-jump-trace`), A+B smash (default **on**: the game makes A + B a smash with
  no option for it, recorded: `sm4sh.input.ab-smash`), **buffer frames** (default: the command lifetime, ~10).
- Recording through the game's own mapping: a probe script with the line `gamepad` drives port 0 as the GamePad's raw
  sample (`sm4sh.input.gamepad-probe`; inputs land 1-2 ticks after their line, hold each 2 ticks or more), and
  `tapjump off <port>` clears the source's tap-jump bit. The controls screen itself is not reached by the probe.
- Smash 4 has no hold buffering (recorded: claim `sm4sh.input.no-held-buffer`), so no hold-buffer option.
- **Built (2026-12-07, PB-CTL-S4):**
  - **Buffer frames** (claim `sm4sh.input.buffer-option`): the player's N replaces the command life (fighter_param_common 0,
    11, which shows a press on its own tick and the nine after: the 10-frame buffer) with N + 1 in every place the pad makes
    a command (`sm4sh_cmd_life`, sm4sh_game.c: the C-side commands, the MSC's command words, the trigger buffer). N = 10 is
    the game byte for byte; N = 1 takes a press only on its own tick. No hold extension at any N.
  - **Tap jump** (claim `sm4sh.input.tap-jump-option`): the game's own Tap Jump setting is the input source's 0x8000 bit,
    which gates the stick jump command and the MSC's jump checks (sys 0xE 0x271C); off clears the bit, so the stick never
    jumps on the ground or in the air. As in the game, CliffWait's flick up still jumps from the ledge (its script reads no
    tap-jump setting: claim `sm4sh.input.cliff-flick-jump`).
  - Tests: the smoke scenarios `tests/sm4sh/smoke/ctl_buffer_*` and `ctl_tapjump_*` (each value against the default; a
    `# opts:` line passes the harness's `--input-opts`), in ctest `sm4sh_smoke`.

### 4.5 Ultimate

- Layout: Ultimate's GameCube layout.
- Options: C-stick (smash / tilt / special / attack / jump?: the game's own list), C-stick smash hold (default hold), tap
  jump (default on), A+B smash, stick sensitivity (the game's high / medium / low), and the three buffer options:
  - **Buffer frames** (default 10). **Built** (PB-CTL-ULTBUF, `pad_commands` in ult_game.c): N makes a press count for the N
    ticks from its own (the command's counter starts at N + 1; the game's own counter is precede + 4 = 11, a 10-tick life, so
    `buffer=10` is a byte-identical run). The movement commands (dash, turn, turn dash, the CAT2 stick escapes) keep the game's shorter life
    (precede + 1 = 8) and are only cut to N + 1 when N is smaller: lengthening them would turn a stick flick into stray dashes
    many ticks later. The specials have the same counter as the other commands (`ult.input.buffer-life` superseded the extra
    tick of `ult.input.special-buffer`); the one tick more that the status scripts read of a special's life
    (`ult_pad_cmd_life`) follows the counter, so it scales with N. The side special's smash-dash flag (precede + 1,
    `ult.input.special-smash`) and Ryu's / Ken's command inputs are not buffer commands and are left alone.
  - **Hold buffer** on / off (default on). **Built**: off, no command gets a hold (the jump button and the stick jump, the
    attacks, grab, the four specials and the air dodge, with the air dodge's release extension); a press lives its N ticks and
    goes, Smash 4's rule (`sm4sh.input.no-held-buffer`). What reads a button's state is not a command and is untouched: the
    smash charge, the full hop's height and the held shield, which is taken by the button being down on the cancel's tick
    (`ult.input.held-guard`: R tapped and released 1 .. 5 ticks before a roll's or a landing lag's end gives no shield, R held
    does; the same run with the option off). Off removes "up B twice" (`ult.input.held-landing`: the stick up, X, A and B held
    through Up B's landing lag do nothing at its end).
  - **Short-hop macro** on / off (default on). **Built**: the jump squat's status code (common `status_JumpSquat`, run on the
    interpreter) takes an attack pressed with the jump or in the squat by raising `JUMP_FLAG_RESERVE_ATTACK_BUTTON_ON`
    (0x21000015, the aerial at the take-off) and `RESERVE_JUMP_MINI` (0x21000003) together (claim
    `ult.input.shorthop-macro-flags`). Off, the RESERVE_JUMP_MINI write is refused while the jump's own test says full hop
    (`ult_jump_mini_allowed`, ult_game.c: a button jump still held, a stick jump still above `jump_neutral_y`); the status
    code's own release check reserves the short hop later if the button is let go within the squat. So the aerial still comes
    out at take-off with its direction from the stick on the last squat tick (`ult.input.squat-aerial-dir`, the same motion as
    with the macro on), the jump's height follows the jump button as in Smash 4 / Brawl, and a full-hop aerial takes no 0.85.
    The attack-start jump cancels (`ult.input.attack-jump-cancel`) let go of the jump in the squat and run unchanged. The
    sim's own gaps there, before and after (the jab's cancel and the aerial the game makes out of a cancelled tilt or a
    landing, ctl_jumpcancel_mario / ctl_dj_*), are not this option's.
  - **The 0.85 short-hop aerial damage multiplier** (`mini_jump_attack_mul`, claim `ult.attack.power-mul`) is a separate rule
    and **not** a controls option: **built** as the lab parameter `ult.attack.mini_jump_mul` (sm_params.def, "Ultimate hits",
    default 0.85, read where the aerial's status begins; Olimar's Pikmin copy the fighter's multiplier, so they follow it)
    (decided 2026-12-06).
  - Tests: `tools_ult_inopts` (tools/test_ult_inopts.py: each option on and off on recorded scenarios through ultimatesim's
    `--input-opts`, the defaults byte-identical, the parameter by `SM_PARAM_OVERRIDE`).
    Recorded (2026-12-06): the short-hop aerial's direction is the stick on the last jump-squat tick, not at the press
    (claim `ult.input.squat-aerial-dir`); a jump cancels a jab only when pressed 1 tick after the A, a forward tilt or smash 1
    or 2 ticks after, and the attack press then makes a neutral air at take-off whether A was tapped or held
    (`ult.input.attack-jump-cancel`); a double-jump aerial buffered out of an aerial takes Mario's stick at the cancel but Meta
    Knight's at the press, the reported exception (`ult.input.dj-aerial-dir`).

#### A + B smash, tap jump and stick sensitivity (Ultimate, Smash 4): built 2026-12-07 (PB-CTL-ULTIN)

Each reads the fighter's `SmInputOpts` in the game's controller update (not in `input_from_pad`); every option at 0 is the
game's own. Two default behaviours changed with it, both toward the game: Ultimate's forward smash window and Smash 4's chord.
- **Ultimate tap jump** (default on). Off: the stick makes no CAT1 JUMP command (`pad_commands`) and
  `ControlModule::is_enable_flick_jump` answers false, the two places the game asks (exec_command gates its stick-jump test
  on the setting; the status code asks before its own stick jumps: the air jump, the item-shoot jumps). The ledge's flick up
  still jumps: its input check never asks (claim `ult.input.tap-jump-option`, read from the code; not recorded with the
  setting off).
- **Ultimate stick sensitivity** (high / medium / low; default the game's, medium). It sets the smash commands' flick
  windows: common.prc has a plain, an `_easy` and a `_hard` entry for `dash_s4_frame` (6 / 7 / 5, the forward smash's
  window, standing or in a dash), `attack_hi4_flick_y` and `attack_lw4_flick_y` (4 / 5 / 3), and exec_command and the
  `get_param_*` reads pick by the controller's sensitivity. High takes the easy set, low the hard one (claim
  `ult.input.stick-sensitivity`; the labels' mapping is inferred from the names). Reading it corrected the sim's forward
  smash window: dash_s4_frame's 6, not the up smash's 4.
- **A + B smash**, Ultimate (default on, the recorded chord `ult.input.smash-chord`) and Smash 4 (default on: the game has it
  with no option, `sm4sh.input.ab-smash`; the sim had no chord before). Smash 4 uses Ultimate's rule (the special button
  pressed with the attack button down, pressed that tick or the tick before; B first is the special; the stick picks the
  smash): claim `sm4sh.input.ab-smash-rule`. Off: A and B are two presses. Smash 4's off is an addition.
- Tests: ctests `tools_ult_ctlin` (tests/ultimate/controls/opt_input_mario.txt, opt_ledge_flick_mario.txt) and
  `tools_sm4sh_ctlin` (tests/sm4sh/controls/opt_ab_mario.txt): each option on and off, and the defaults spelt out byte-identical.

## 5. Screen

- Six tabs: **All games** first, then one per game. The All games tab has the base layout and the shared options; each game
  tab marks every inherited setting (greyed, "from All games") and its overrides (highlighted, with "reset to All games"). Each
  tab has: the layout (a controller picture with each button's action, remappable), then the
  game's options grouped as **Buttons** (local) and **Gameplay** (synced; a small "sent to the room" marker), with "set by
  room" shown when a room overrides one.
- A profile list (new / copy / rename / delete). "Copy this game's overrides to another game" for players who want two games
  alike beyond the shared base.
- Keyboard and each controller kind (GameCube adapter, Switch / Xbox / PlayStation pads) map onto the canonical pad before
  the page's mapping applies (the current local mapping); the page maps canonical buttons to actions.
- Reached from the main menu and from the select screen (per player, as Smash's names). Built: the select screen's way in
  is the shell over it (HOME's PLAYERS' PROFILES, §8 step 4), since profiles are this machine's files and the select
  screen is synced state; the screen shows each local player's profile on a line of its own.
- **Built (2026-12-07, PB-CTL-SCREEN)**: `engine/frontend/app/ctlscreen.[ch]` (FRONTEND §3.10 "The controls screen"), from
  HOME's CONTROLS and a pad's device page; the select screen's per-player picker is PB-CTL-ROOMUI's (it reuses the widgets
  `ctlw_tabs`, `ctlw_pad`, `ctlw_option`). The rows of every tab come from one table, `engine/frontend/ctltable.[ch]`: the
  All games tab §3's (deadzone and rumble local; C-stick, C-stick smash hold, tap jump, buffer synced), SSB64 §4.1's (layout,
  C-stick with its C-buttons, smash hold, tap jump), Melee §4.2's (the light shield local; C-stick smash / tilt, smash hold,
  tap jump, UCF), Brawl §4.3's (C-stick from its controls screen's list, smash hold, tap jump, buffer, and since 2026-12-08 the buffer in a pack, §4.3.1), Smash 4 §4.4's (plus
  A+B smash), Ultimate §4.5's (plus stick sensitivity, hold buffer, short-hop macro), each with the game's own default in
  words. The canonical buttons map to actions before the wire (`engine/frontend/ctlmap.[ch]`, applied per local player in
  input.c); the C-stick's row on the picture shows the sim option C-STICK (`map_cstick` stays stored, unused). Light shield
  and rumble are stored and resolved; the light shield's rule is PB-CTL-MELEE's (`ctlmap_apply`), rumble has no output yet.
  The old device screen's pad remap and deadzone moved into the profiles once (settings version 6). Tests:
  `frontend_ctlmap`, `tools_app_controls` (the screen driven headless by `--shell-nav`).

## 6. Data

- `InputOpts` in `MatchSlot` (a few bytes): buffer frames (u8, 0 = game default), flags (hold buffer, short-hop macro, tap
  jump, C-stick smash hold, A+B smash), C-stick mode (u8), stick sensitivity (u8), layout id (SSB64), UCF (Melee). One layout
  for every game, read by the slot's game only; unused fields 0 = default.
- **NETPLAY_BUILD_ID bump** (the slot's wire format changes); replays carry it in the header like the rest of the slot.
- Room rules: per option a mode (choose / default / force) and a forced value, in the room's rules block.
- The profile file: the settings dir: an `[all]` table (the All games tab, complete) and one table per game holding only its
  overrides. The match slot gets the resolved values (§3), never the layering.

## 7. Related competitive rules (not controls; listed so they're designed together)

Match rules rather than per-player options, so they belong on the rules screen: Brawl's tripping off, Melee's frozen stages,
ledge-grab limits, the stage list. Not part of this plan's work; noted so the rules screen grows alongside.

## 8. Work order (proposal)

1. **Verification recordings** (done 2026-12-06, PB-CTL-VERIFY: the claims cited above; scenarios in `tests/<game>/controls/`
   and `tests/melee/ucf/`, traces under `build-sim/<game>/controls/` and `build-sim/melee/ucf/`, none in the suites; the UCF
   ones are suite entries since PB-CTL-UCF). Left open then, settled since: Smash 4's C-stick smash hold (recorded through
   the GamePad route by PB-CTL-S4PROBE: hold, claim `sm4sh.input.cstick-smash-hold`), Melee's frame-1 SDI case and Zelda's
   up B exception under UCF (read from UCF's source and recorded by PB-CTL-UCF, §4.2.1).
2. **Data and sync**: `InputOpts` in the slot, the copy at lock-in, room rules and "set by room", replays; the bump.
   **Built (2026-12-06, PB-CTL-DATA)**, plumbing only (no game reads an option yet; with every option at its default
   nothing changes):
   - `SmInputOpts` (engine/core/sm_inopts.h, 8 bytes: buffer, a set mask and a value mask for the six flags, C-stick mode,
     sensitivity, layout; every field's 0 the game's default) in `MatchSlot.input`. The Sim holds each port's for the match in
     its step context (`Sim.input_opts`, like the pack: never in the World or its snapshots); a game module reads a fighter's
     with `sm_entity_input_opts(w, e)` and the effective values with `sm_inopts_flag` / `sm_inopts_buffer`.
   - The profiles (engine/frontend/ctlprofile.h): `<settings folder>/controls/profiles/<name>.toml`, the All games tab
     complete and each game's overrides, resolution as §3; the default profile per port in `controls/ports.toml`.
   - The way in: each machine stamps its player's profile resolved for all five games on its stream as `PAD_SYS_OPTS`
     system frames (`fsession_opts_frame`), every session latches them in `FsState.inopts`; the descriptor copies the
     fighter's game's into the slot (a CPU: the defaults). The room's rules (`SmInputRule`: per option choose / default /
     force + value; a new room `SM_INRULE_NEW_ROOM`, players choose) live in `FsState.inrule`, set by the host's
     `PAD_SYS_INRULE` frames, applied over every slot when the descriptor is made; `fsession_inrule_sets` is "set by room".
   - Command line: `--input-opts P<n>[.GAME]:buffer=3,hold=off,...` and `--room-input-rule NAME=force:V|default|choose,...`
     (the app; smpeer's `--input-opts LIST` / `--room-input-rule LIST`), the harnesses' `--input-opts P<n>:LIST`.
   - Tests: core_inopts, frontend_ctlprofile, frontend_inopts (a local session, its replay, two netplay peers with and
     without forced rules, a spectator joining mid-match). Needs a `NETPLAY_BUILD_ID` bump (FsState and MatchSlot grew).
3. **Engine options per game**: C-stick smash hold (all five), tap jump (all five), buffer frames (Brawl / P+, Smash 4,
   Ultimate), Ultimate's hold buffer and short-hop macro, SSB64's C-stick smash and Z grab, A+B smash, stick sensitivity.
   One agent per game or per option family; each with tests that the option takes effect and is off in traces.
   **The hook (2026-12-07, PB-CTL-PAD)**: `GameModule.input_from_pad(const SmPad *pad, const SmInputOpts *opts, InputRaw *out)`
   (sm_world.h). Every caller passes the port's options for the match (`sm_port_input_opts(w, port)` /
   `sm_entity_input_opts(w, e)`, i.e. `Sim.input_opts[port]`): `sim_step_pads`, the split swap, the partner stand-in, the
   harnesses (ssb64sim's bench, xgamesim). `opts` may be NULL (a test calling a module directly); NULL and all zero are the
   game's own. A module reads a field as `opts ? opts->cstick : 0` or with `sm_inopts_flag(opts, SM_INF_..., game_default)` /
   `sm_inopts_buffer(opts, game_default)` after a NULL check. The conversion is pure (pad + options -> InputRaw, no per-entity
   state): an option that needs the previous frame (a C-stick flick's edge, a hold) belongs in the game's input stage, which
   reads the fighter's options with `sm_entity_input_opts`. Melee, Brawl, Smash 4 and Ultimate take the argument and ignore it;
   SSB64 reads the C-stick mode (§4.1). Tests: frontend_inopts U (the conversion) and L / P / N / R (each port's options
   reaching it in a local session, its replay, two netplay peers, under room rules), frontend_ctlprofile.
   **SSB64 (2026-12-07, PB-CTL-SSB64)**: the GameCube layout (the default) and the classic N64 one, the C-stick smash, Z as
   grab, the C-stick smash hold and tap jump (§4.1); the trace harnesses pin the classic layout (`sm_inopts_pin_recorded`).
   Tests: frontend_ssb64ctl, frontend_inopts U, the ssb64 suite's ctl_* scenarios.
   Brawl's buffer frames and tap jump: built (PB-CTL-BRAWL, §4.3).
   - Smash 4 buffer frames and tap jump: built (PB-CTL-S4, §4.4).
   **C-stick smash hold and C-stick modes, Melee / Brawl / Smash 4 / Ultimate (2026-12-07, PB-CTL-CSTICK)**, read in each
   game's input stage (the C-stick's previous frame is needed), never in `input_from_pad`:
   - **Smash hold** (`cstick_hold`): on, the attack stays down while a C-stick smash's stick stays out, so it charges until
     the stick goes back, as a held A; off, the attack is pressed on the stick's first tick only. Defaults, one constant per
     game: Melee no hold (`MELEE_CSTICK_HOLD_DEFAULT`, melee_attack.c; its charge reads A alone, claim
     `melee.input.cstick-no-hold`: with hold the C-stick past a smash flick's threshold counts as A held), Brawl no hold
     (`BRAWL_CSTICK_HOLD_DEFAULT`, `brawl.input.cstick-smash-hold`), Smash 4 **hold** (`SM4SH_CSTICK_HOLD_DEFAULT`, recorded
     through the GamePad: `sm4sh.input.cstick-smash-hold`; the sim had no hold before), Ultimate hold
     (`ULT_CSTICK_HOLD_DEFAULT`, `ult.input.cstick-hold`). Smash 4's mapping also writes the C-stick into the main stick
     with the bits 0x20 / 0x40 / 0x80 (`sm4sh.input.cstick-pad-word`); not modelled: nothing reads those bits and the
     statuses come out the same (divergence `sm4sh.input.cstick-pad-word`).
   - **Modes** (`cstick`), Brawl, Smash 4 and Ultimate: smash is the game's own (also for 0 and SSB64's `cbuttons`); tilt and
     attack, special, jump, shield and grab make the C-stick that button (`sm_cstick_button`, sm_sim.h: A, B, X, R, Z) held
     while it is out, through the game's own button mapping; a tilt / attack or special press also points the stick the
     C-stick's way on its first tick along its larger axis (a tilt at 0.5 with no fresh flick, so no smash, dash or stick
     jump; a special at the smash stick's reach); off ignores the C-stick. Tier 4 (the games' words in those modes are not
     recorded): claims `brawl.input.cstick-modes`, `sm4sh.input.cstick-modes`, `ult.input.cstick-modes`. Melee reads no
     mode (its C-stick stays the smash stick; a tilt mode is §9's open decision).
   - Test: ctest `tools_cstick_opts` (tools/test_cstick_opts.py; needs the game data and SM_TRACES): each game's hold on and
     off, its default byte-identical to the options spelled out, and every mode's status on the recorded C-stick scenarios
     (Brawl and Smash 4 `controls/ctl_cstick_hold`, Ultimate `mv_cstick_hold_mario`, Melee `controls/ctl_cstick_hold_opt`).
   - Ultimate's buffer frames, hold buffer and short-hop macro, and the 0.85 multiplier as a lab parameter: **built**
     (PB-CTL-ULTBUF, §4.5).
4. **Controls screen and profiles** (can run alongside 3 once 2's fields exist). **Built (2026-12-07, PB-CTL-SCREEN)**: §5.
   **The select screen's picker, the room input rules page, lock-in timing: built (2026-12-07, PB-CTL-ROOMUI)**: two shell
   pages (`engine/frontend/app/ctlroom.[ch]`, FRONTEND §3.10 "The select screen's controls"): each local player's profile
   (the port's default unless picked; EDIT opens the controls screen on it) and the room's rules (per option choose /
   default / force, the host's or a local session's; "set by room" on both pages and the controls screen). Lock-in timing:
   PB-CTL-DATA measured that a player's options took about 10 ticks to arrive, so a match started inside that window gave
   that human the defaults. Fixed at the root: the options are stamped when a player joins and on every change (a pick,
   an edited profile), each piece says whether more follow, the session marks the stream pending until the last, and the
   select screen holds START while a joined human is pending (FRONTEND §3.2 "Lock-in timing"). Tests: `frontend_inopts` K
   (locally, START on the change's first tick: held until the last piece, the descriptor holds all of it; an unlock
   cancels) and J (two netplay peers, the host's START landing while the guest's change arrives), `tools_app_roomui`.
5. **Playtest** with the player's voice notes (docs/PLAYTEST.md §14).

## 9. Open decisions

Decided 2026-12-06: Melee's UCF default on (Slippi's 0.84); SSB64's C-stick smash hold default is no hold; the 0.85 short-hop multiplier is a lab parameter, not an
option; an All games tab first, the game tabs override it; tap jump in every game, default on.

Decided 2026-12-07: CPU players play their game's defaults with the room's rules over them, except UCF, which is always off
for a CPU (it fixes a human's controller; Slippi skips CPUs too): `fsession.c` where the descriptor fills the slot.

Decided 2026-12-08: a new room's rule for every option is "players choose" (`SM_INRULE_NEW_ROOM` in `sm_inopts.h`); the
host can still set any option to the game's default or force a value.

Decided 2026-12-08: PM-lite plays with no input buffer, as Melee, for every fighter: a pack can take controller options over
(`[controls]`), pm_lite takes the buffer, and Brawl's tab has BUFFER IN A PACK (default OFF) used under such a pack in place
of BUFFER FRAMES, the room's buffer rule still winning (§4.3.1). CPUs follow the 2026-12-07 rule above: they play the
defaults, so under such a pack a CPU's buffer is the row's default, off (one frame), unless the room's buffer rule says
otherwise.

Nothing is open.
