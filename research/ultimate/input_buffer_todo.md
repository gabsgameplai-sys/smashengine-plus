# Ultimate input buffer: what is done, what is open

Written 2026-11-02 after the first Ultimate playtest and wave 41b (status_interpreter.md section 41b; claims
`ult.input.buffer-life`, `ult.input.dodge-cancel`, `ult.input.buffer-stop`); updated 2026-11-03 by wave 26a (section 42a;
claims `ult.input.held-buffer`, `ult.input.smash-chord`, `ult.input.jumpsquat-keeps-attack`, `ult.input.guard-lock`,
`ult.input.priority`, `ult.input.hitstun-buffer`, open: `ult.escape.penalty-decay`, `ult.input.jab-restart-end`).
The user's playtest note: rolling one direction and inputting a roll the other way during the roll buffers in Ultimate and
did not in ours. Fixed in 41b (the dodges open their cancels before their motion ends).

## Done (measured against Switch recordings, Mario / Fox / Donkey Kong)

| input | alive | cleared by |
|---|---|---|
| jump, A, B (specials), grab, spot dodge | 10 ticks (ages 0..9: a press 9 ticks before a cancel frame is taken, 10 is not); **kept alive while the button is held** (42a) | change_status with clear, special start, `clear_command_one`; a whiffed jab drops an older A; the jump squat keeps an A press (42a) |
| roll (guard held + sideways flick) | 10 (11 when the press is held two ticks) | same |
| dash, turn, turn dash | 8 (9 for a turn dash made in TurnDash) | unchanged |
| CAT2 stick escapes | 8 | unchanged |
| air dodge, techs | not buffered | |

A hit stop pauses the count. Cancel frames (last record the status stays in): roll 28 / 25 / 29, spot dodge 24 / 22 / 25,
spot dodge attacks and specials 19 / 17 / 20, shield drop about 6.4 (Mario), jab 18 (Mario), the freefall landing lag opens
every action 30 ticks into its 34 (Mario, 42a). Scenarios `tests/ultimate/input_buffer_*` (41b: `mario_0..3`, `fox_0..1`,
`donkey_0..1`; 42a: `held`, `held2`, `jump`, `jump2`, `priority`, `dodge`, `dodge2`, `hitflinch`, `hitlong`, `grab*`, Mario and Fox).

## The open list, after 45d (wave 29d)

Closed in 45d (status_interpreter.md section 45d):

- **Dodge staleness** (`ult.escape.penalty-decay`): the forward roll's count falls one at 60 frames, one more at 71, then one per 120, runs one past the cap (6),
  and a roll's end raises both roll counts; the back roll / spot dodge / air dodge keep the 60-frame window. `input_buffer_dodge2_mario`, `_dodge3a_mario`,
  `_dodge3b_mario` (new recordings) and the single-dodge trials of `_dodge_{mario,fox}` equal, with no window left.
- **The jab pressed again** (`ult.input.jab-restart-end`) was the second jab: a fresh A press during a whiffed first jab chains into attack_12 without a contact.
- **The facing after a dodge with the stick let go** (`ult.input.stick-lr`, mario_2 2360) and the roll direction out of a jab / landing (`ult.input.roll-first`,
  mario_3 2930 and 3243, Jigglypuff purin_2 4284): equal, the windows of `input_buffer_mario_{1,2,3}` are gone.
- **The A + B chord in the air** (`ult.input.air-chord`): the aerial; `input_buffer_chord_mario` equal (14 trials, the landing included).
- **Other fighters**: Wii Fit and Pac-Man (`input_buffer_{wiifit,pacman}_1`, the mario_1 script: dodge, shield-drop and jab cancels with buffered presses) equal; Jigglypuff
  (`input_buffer_purin_0 .. 3`, the 41b recordings with their inputs rebuilt from the traces): `_2` and `_3` equal, `_0` / `_1` differ in her roll counts
  (`ult.escape.penalty-purin`, skipped).

Still open:

- Z and X on one tick at a roll's cancel (`ult.input.zx-priority`) and a grab button held through a jab or a roll (`ult.input.held-grab-jab`, `ult.input.catch-held-end`): windows kept.
- Fox's shield drop > grab a tick late (fox_1 1375): untouched.
- A grab release's push (the victim's place after the release): not recorded again.
- A tumble in the air as a buffer source: not recorded (a tumble needs a hit from the second fighter at a timed place; an Eden script for it needs a first trial run that
  the queue does not allow in one batch). Everything else of the original list is in.
- Jigglypuff's roll counts (a half per forward roll), her shield swell (`ult.shield.purin-pulse`).
- Fighters whose own roll / dodge scripts were not recorded: Joker, Hero, and the heavies' long dodges.

## Claims from the SSBWiki page https://www.ssbwiki.com/Buffer: tested in 42a

1. The buffer window is **9 frames, down from 10**: true within a tick (alive ages 0..9).
2. A **held input buffers** (holding forward smash in freefall charges it on landing): **true**, for A, B, Z, the shield and
   the jump, and not limited to the window: held from 24 ticks before the cancel it is taken at the cancel. The page's "held
   until the beginning of the window" is too weak: the button has to be down when the action opens, or the press inside the
   10 ticks (released 5 / 9 / 12 / 16 ticks before the cancel it is lost).
3. A **full-hop aerial cannot be buffered**: **true** (the aerial in the jump squat is a short hop's whatever the jump button does);
   an A pressed with or before the jump button is the aerial at the take-off.
4. Priority (Smash 4): **false for Ultimate** at a roll's cancel: special first, A + B (A first) a smash, jump before grab and
   attack, grab before attack, A + a stick flick on one tick the smash of the flick (so stick and button *can* be buffered
   together). Buffering out of hitstun: **true**.
5. Several buffered actions, usually only the first: consistent (one status change clears the buffer).

What the page says about the other games (not tested here; for the other ports):

- **SSB64**: stick actions (dashing, jumping, fast falling) have a 2-3 frame window and only work while the stick is
  held. Bufferable: attacking after a turnaround, a consecutive neutral attack hit (Ness's down tilt included),
  attacking after hitlag from armor if the armor holds. Any action can be buffered when starting a game or unpausing
  (not pause).
- **Melee**: inputs are generally not buffered, apart from a few carried over from 64. Attacking after a turnaround can
  no longer be buffered (attacking during a turnaround cancels it); buffering out of armor hitlag removed;
  out-of-shield buffering after shieldstun only with the C-stick held with a shield input.
- **Brawl**: the first universal buffer, 10 frames at the end of most moves and animations (attacks, jumps, dodges);
  shorter animations give less. Exceptions: any action out of a jump when input on its first frame; aerials or air
  dodges out of non-tumble hitstun; any action out of tumble; any control-stick ledge option; shield after dropping the
  input in the window. Forward tilt, down tilt, non-smash-input side and down special cannot be buffered unless the
  stick is released before the window ends. Advanced: buffering a dash then attacking/grabbing after releasing the
  stick; buffering an up smash after a dash attack.
- **Smash 4**: the universal buffer returns with the priority order above; stick + button cannot be buffered
  together; buffering out of hitstun is new; Brawl's tilt/special restriction removed except down tilt and down special
  on soft or hard landings.

Accuracy of the page: the window length matches our traces. It has no per-input windows (we measured 8 for dash / turn
/ stick escapes, 10 or 11 for the rest), says nothing about dodge cancel frames, air dodge, tech or hit stop, and nothing
about the A + B smash chord.

## Where the Brawl / Melee / SSB64 / Smash 4 ports stand

Not audited against this page. If a playtest of one of them shows a buffer difference, start from the list above and
the game's own recordings (the page is not a spec).

## Next agent

Record the tumble as a buffer source with the dummy's hit timed from a first trial's trace (a Luigi dash attack at Mario at 150 % lands where the two runs cross),
Joker's and Hero's dodges with the mario_1 script, Z + X at the roll's cancel (the lifted ground checks take the grab before the jump; the game jumps), a held grab
button through a jab, and a Jigglypuff roll-count fit (what each roll's end adds). The staleness schedule (60, 71, +120) is fitted on Mario; Fox's single dodges and the
purin counts say the increments are per fighter or per roll.
