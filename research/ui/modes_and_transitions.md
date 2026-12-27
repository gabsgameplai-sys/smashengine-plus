# Gamemode UIs, themes and the transition screen (design note, 2026-10-21)

Status: agreed direction, nothing built. Decisions come from the owner's description; open questions are at the end.

## Vocabulary

* **Gamemode**: a rule set plus its own UI module (select screens, results). Listed to the user as the first grouping.
* **Theme**: a named look *of one gamemode's UI module*, the second grouping. Default has nine (Default, Smash 64, Melee,
  Brawl, Smash 4, Ultimate, Pink, Industrial, Twilight) that all use the hex-tiles module with different data. Half n half,
  Crew battle, "Character picking", "Build-a-fighter", Money and Rhythm have one theme each, with their own module.
* **UI module**: code (select states, screens, draw) plus a declared **pipeline manifest**. A skin is data on top of a
  module. Switching skins of one module loads no shader.
* The app's high-level UI (the shell: home, device, relay, settings) is not themed. It adopts the default theme's fonts and
  look, and stays separate from the in-game UI.
* A theme is picked from a flat list grouped by gamemode (the user's layout). A gamemode's themes are the only choice
  for it; one-theme gamemodes show a one-entry group.

## Flow

The in-game UI has two halves: **select** (fighters, parameters, song) and **play** (the match and its results).
The **transition screen** covers every move between them and between themes:

* select -> play (after the music/stage popup), results -> select (a new theme's), host-set theme change.
* Three parts: **animate-in** (empty -> covered), **wait** (covered; shows loading information or theme quirks),
  **animate-out** (covered -> reveals the new content).
* A special kind: the select UI *is* the transition. Hex tiles: animate-in = two walls of hexes press together; wait = the
  empty cells and the fractal background fade in; animate-out-to-select = the cells fly to the roster; animate-out-to-play =
  the inverse of animate-in. A module may offer both kinds.

A theme swap (results popup -> `next_theme`, or the host from the shell) resets all user state: picks, ready flags,
cursors. A host-set swap is applied at the next boundary (never mid-match).

## Rules this note fixes

1. **Animate-in and wait take no user input.** They are presentation state like music and effects: not rolled back, not
   synced, and each peer sees them at its own time. Only the barrier below is shared.
2. **Two loads, one handshake.** On the theme decision (synced `PartyState`, as now) every peer loads the transition's
   animate-in/wait assets locally, with **no barrier** (a peer that is late draws a plain cover and swaps in the real thing;
   it never blocks the room). During the wait every peer loads the select UI or the match; the existing all-ready barrier
   (LOADING's ready frames) is the one handshake. Gameplay starts when the barrier closes, never when an animation does.
3. **Animate-out is a local, tick-driven overlay** on the first ticks after the barrier. Its length is capped by the match's
   pre-GO countdown, so nobody has live input under a cover. Wall-clock never decides sim timing.
4. **Themes are first-party code.** Everyone who connects has the same installed content (like installed games today);
   forks and mods ship their own executables. There is no theme file transfer and no shader from the network.
5. **Pipelines are declared, never compiled in a frame.** Three tiers: engine core (~25, built or loaded from the pipeline
   cache at launch); module (the module's manifest, built when its theme is decided, before animate-in starts, with the old
   UI still showing); match (the pipeline audit: ~40 per match, ~110-150 for the whole Brawl game, built in LOADING).
   A draw that asks for a pipeline outside its manifest logs a `stutter: pipeline miss <key>` and draws a fallback.
6. Shaders are compiled offline at build time (SPIR-V / MSL / DXIL per platform): no runtime shader compiler.

## Follow-ups this implies

* **Theme streaming goes.** `cxchg` still intersects the peers' themes by definition hash (keep: it tells the room which
  installed themes everyone has, and refuses a mismatch with a note) but the presentation-stream fetch
  (`remote_serve_set_themes`, `th/<id>/<file>`) is to be removed. Same for songs and clips fetched from the host.
* **Roster limits are a gamemode setting.** The game-themed skins (Smash 64, Melee, ...) are looks; a roster limit, if wanted,
  is a gamemode parameter that the skin requests. A swap resets picks either way.
* **Balance config / lab mode** (below) is the one exception to "no transferred files".

## Balance config ("patch sheet") and lab mode

Goal: tune fighter balance over rollback, with live sliders on the pause screen in a "lab mode" (default gamemode only for now).

* Data only: numbers keyed by (game, fighter, parameter id), bounded per parameter (min/max), rejecting NaN/Inf. No code, no
  scripts. It is the only content a peer may send.
* The **editing UI is not in rollback.** The lab panel is a set of immediate-mode debug widgets (imgui-style) driven by
  mouse and keyboard. Putting it in the rollback timeline would mean every input frame carries pointer position, buttons and
  key/text state, which is large and variable-size, and would be re-sent and re-simulated on every resim. Rollback input
  frames stay fixed-size controller state. Widget input is consumed locally, and the widget state (the adjustable values and
  who is editing what) syncs over a separate out-of-band reliable channel between peers.
* A **committed** change is still **sim input**: a small event (parameter id, value) with a tick number, applied identically
  by every peer at that tick, in the rollback timeline (a resim replays it), in replays, and in the desync hash. Dragging a
  slider does not touch the sim; only the commit becomes an event. Not a settings value read at draw time.
* The commit **rides the input frame and behaves like an input**, not like a proposal for a future tick (which would add
  latency: a slider change followed at once by the affected move might not have applied yet). The frame carries one small
  optional commit slot (param id, value). The sender applies the commit at its current tick, subject to the same input
  delay as its other inputs, so it sees the effect immediately and ordering against its own presses is preserved. Other
  peers predict "no commit", and when the frame arrives they roll back and resim exactly like a mispredicted input. The
  event is resent with the input redundancy window, so delivery needs no extra mechanism. (The wire design, with the
  commit as an optional record travelling beside its frame rather than a field of the 8-byte `PadFrame`:
  `research/ui/lab_commit_wire.md`.)
* Consequences: the override table is part of the rollback snapshot (a rollback before the commit must undo it); every
  receiver validates deterministically (clamp to min/max, reject NaN/Inf); one commit slot per player per tick keeps the
  frame fixed-size, and simultaneous commits to the same parameter resolve by player index.
* **When a slider commits:** on release, and also when the held pointer settles (movement under about 2 px per frame for
  about 150 ms, both tunable), so a value can be tried while the slider is still held. Never per tick during a drag: the
  player's hands are on the mouse, not the controller, so there is nothing to test mid-drag, and per-tick commits would
  force a rollback on every peer for each one. A commit is skipped when the value equals the last committed one. Typed or
  keyboard entry commits on Enter.
* **The panel is Dear ImGui**, already part of the frontend build (`sm_imgui`, GL and SDL GPU backends), not a new widget
  toolkit. Lab mode ships in release builds, so ImGui becomes a required dependency of the release frontend. The
  frontend's rule that a local surface never writes sim state (FRONTEND §1.4) is reworded accordingly: a local surface
  never writes sim state directly; its only way in is an input event (the commit slot above).
* **Built (first slice, 2026-11-09):** `labctl.[ch]` (the commit policy and the commit queue, headless; test `frontend_labctl`),
  `app/labpanel.cpp` (the ImGui window: a Parameters tab of sliders over the engine registry, grouped, with filter and reset,
  and a Pending changes tab listing the match's edits with revert), the shell's LAB MODE: ON/OFF row over a session (since 2026-12 the LAB MODE row of the match's pause menu, ui/pausemenu.h), and the
  app's sink (`netplay_commit` in a room, the local session otherwise). **The Melee attribute browser** (same day): a tab for the Melee fighters in the match (a fighter picker, a filter, the 93 tunable
  fields of the attribute block as sliders running from 0 to three times the shipped value, a reset to the shipped value, a
  tooltip with shipped and now, an asterisk on a changed one). Commits are keyed by the field's byte offset and the fighter's
  kind (`SM_PK(SM_PK_MELEE_ATTR, offset)`), so they land in the pack the Packs tab saves too. Verified on the real disc by
  `frontend_meleetune`: an edit committed in play moves Fox farther, the same value in a pack puts him in exactly the same
  place, an edit beats the pack, Falco's block is untouched, and a rollback that replays the commit gives the same bytes.
  The slider ranges are `lab_attr_range` (tested).
  **Hitbox arguments** (the execute-time lookup, same day): Melee's action scripts are translated into IR with every argument
  decoded and fixed, so the hitbox commands (0B create, 0C set damage, 0D set size) now carry the command's own arena address as
  their last argument, and the op handlers (`melee_hit.c`) ask `melee_move_arg` for each tunable argument as the command runs:
  an edit in the World, else the match's pack, else the decoded value. The parameter is keyed by the fighter's kind, the
  command's byte offset in its Pl<Xx>.dat (the same on every machine) and the argument's slot (damage, size, the three offsets,
  angle, knockback growth, weight and base, shield damage), named `melee.move.<offset, hex>.<slot>` in a pack. The ranges are the
  bit fields'. A "Melee moves" tab lists a fighter's actions that have hitbox commands (filterable) and each command's
  arguments as sliders around the shipped values. Verified on the real disc by `frontend_meleetune`: Fox's first jab (a command at
  file offset 0x4538: damage 4, angle 70, knockback growth 100), a higher damage committed in play makes Falco take more, a pack
  with the same value gives exactly the same match, an edit for another command changes nothing, and a rollback that replays the
  commit gives the same bytes. Not yet for Melee: the special attributes (`ext_attr`), throw and other move data (the 22 throw
  hitbox op, projectile and article parameters), and moves that run from a file other than the fighter's own (Kirby's copies).
* **Ultimate (2026-11-28, `ult_tune.c`, `frontend_ulttune`, `ultimate_tune`).** Three key spaces, owner = the fighter's kind (`fox`, in
  packs): `SM_PK_ULT_FP` (12) a `fighter_param_table` value (`ult.fp.walk_speed_max`: an allow-list of 71 physics and timing values, each with
  its own range, a float or a count; the index is the position in `kFp`, appended to, never reordered); `SM_PK_ULT_VL` (13) any numeric value
  of the fighter's own `vl.prc` (`ult.vl.param_special_n.speed`, `ult.vl.<group>.r<row>.<name>` for a list's row; the index is a 24-bit fold
  of `ult_vl_key`, a multiplier chosen so no two of 13.0.2's 67237 values collide within a fighter; the loader notes each entry's names in a
  registry that only the panel and pack files read); `SM_PK_ULT_MOVE` (14) a literal argument of a script's `macros::ATTACK` (and of a
  throw's `ATTACK_ABS`: damage, angle, knockback): `ult.move.<ordinal hex>.<damage|angle|kbg|wkb|bkb|size|x|y|z|x2|y2|z2|hitlag|sdi|
  shield_damage|trip>`. The ordinal numbers the ATTACK events of every game script a fighter's motions and weapons run, sorted by
  (script name, script id, position), found at run time by the pointer the script op hands out, so an event several moves run is one parameter.
  **Reads covered:** `ult_fp` / `ult_fp_raw` / the `fighter_param` branches of `ult_param_hash_def` (so the interpreter's
  `WorkModule::get_param_float / int` and `get_default_fighter_param_*`), `ult_vl` / `ult_vl_at` / the vl branches of `ult_param_hash_def`
  (Kirby's donor reads with the donor's kind), and `ult_attack_op` (fighters' and weapons' ATTACK) and `ult_throw_attack_abs`. Each hands
  back the data's value unless the World's commit table or the match's pack has one (a commit first); with neither it is two compares.
  **Not covered, so a commit has no effect there:** `common.prc`, `param_motion` and `battle_object.prc` (the shared tables), values read once at
  load (the ledge box, jostle and hurtbox nodes, `param_adjust`'s Dr. Mario scaling: a fighter_param commit replaces the scaled value
  whole), the hand-written weapon hitboxes of `ult_article.c` (fixed tables, the bow's and the ink's power overwritten from their own
  params), and an ATTACK argument that is a variable (a charge, a get_int result) is shown greyed. **When a commit applies:** at the read.
  Kinetic energies are set up when a status starts (`run_speed_max` reads at the dash's start), so a physics edit shows from the next state
  that sets the value up; a hitbox made after the edit uses it, one already out does not. Verified on the real data by `frontend_ulttune`:
  `run_speed_max` doubled in play sends Fox farther, the same value in a pack gives the identical match, an edit over a pack wins, Mario is
  untouched, a restore and a resim that replays the commit gives the same bytes; Fox's first jab (`game_attack11`: damage 1.8, angle 361,
  growth 35) with a higher damage makes Mario take more, in a pack exactly as much; a `param_blaster_bullet` value reads back through
  `ult_vl`. The panel has "Ultimate fighters" (the allow-list, then the fighter's `vl.prc` values) and "Ultimate moves" (a script's events and
  their slots) tabs; the Recent list shows the reads, grouped by the status the fighter was in (`ult_tune_action`).
* **Mechanic rules (2026-11-29, PB-RULES; research/rules/knobs.md).** Besides numbers, a pack can move a game's mechanics: the
  `rule.*` entries of the engine registry (L-cancel window and factor, aerial landing lag, tripping, hitstun-cancel frames, the
  air dodge's mode, shieldstun formula, shield release, ledge frames and regrab limit, input buffer, DI below tumble, tech window),
  owned by the game they apply to (`"rule.lcancel.window@brawl"`). Every default is "the game's own", so no pack plays every
  game unchanged. The lab panel lists them under "Rules: ..." headings with the other engine parameters. Shipped demo:
  `data/packs/pm_lite.toml` (a Project M-flavoured Brawl). Tests `frontend_brawlrules` (its last part plays pm_lite on two
  machines and through a resim), `frontend_meleerules`, `frontend_ssb64rules`.
* **The Packs tab** (same day): the pack list (name, game, entries, shipped / yours / received), what this match plays,
  a "use next" pick for the next local game or the room you host (`LabCtl.next_pack`, which the app takes into `pack_hash`), and
  "Save as a pack": the match's edits folded over the pack it played with, written to your packs folder under a name you give it
  (`lab_save_pack`, tested headlessly), then selected for the next game. A room's pack is the host's and fixed for the room, so
  there the pick is for what you start next. Not yet: per-owner sliders for the pair parameters
  (every slider commits to all owners), a fighter and attribute browser for Melee (it needs each field's shipped value for
  its range), packs (a tab to load and save them, the CSS pick). (The "recently used" list is built: "Recently read
  parameters" below.) Edits last for the match; carrying them into the next match of the same room needs the pack to
  change mid-room (a new hash for every peer): that change is built (the host's pick, "Mid-room change" below), carrying the edits into it is not: save them as a pack and the host picks it.
* **The lab on/off toggle is local UI visibility only.** It is always a toggle on the pause screen (a later special
  condition may disable it), and the panel stays up after unpausing. It is not an input event and costs no network. Commits
  are accepted from any peer whether or not that peer's panel is showing; this is a casual project and cheating is not
  a design concern.
* The sim must read tunables through an override layer. Only values that live in data tables can be tuned that way; constants
  hardcoded in a game module's C need a refactor first. The first step is a census per game of what is tunable.
* **Read timing (`SmParamWhen`).** `SM_PW_LIVE`: read at the point of use, so an edit applies on the tick it commits.
  `SM_PW_MATCH`: read once at match setup and kept in per-match state, so an edit applies from the next match; the panel
  greys such a parameter out mid-match ("applies next match"). The tag is a promise by the code that reads the value,
  nothing enforces it. Today the registry has 36 LIVE and 2 MATCH entries (`match.partner.behind`, which is in fact read
  at the point of use and could be LIVE, and `ult.damage.1v1_mul`, read once at match setup in `ult_damage.c`).
* **Override table in the rollback snapshot.** Fixed capacity, so the snapshot size is constant; a cap on simultaneous
  overrides. Late joiners and spectators receive the current table. The lookup must be a hash or sorted array, not a scan:
  move-level parameters are read on every script event.
* **Melee audit (2026-11-09).** Melee has no tunable layer yet (only `melee_rebirth.c` calls `sm_param`).
  Fighter attributes are read through one macro, `ATTR(w, e, field)` (338 uses, 72 fields) straight from the loaded data
  with nothing cached at spawn, so one override check inside `ATTR` makes them all tunable and LIVE. Built (`melee_tune.c`): with commits in the World, `melee_attr()` returns a patched copy of the attribute block, keyed by byte offset and the fighter's kind; the game's data is never written. Special attributes
  (`ext_attr`, about 14 sites, some reading raw offsets such as `melee_hit.c:1531`) need a named accessor per fighter.
  Move scripts are different: `melee_script_translate` decodes every action's hitbox, momentum and other arguments into IR
  when a character is loaded (`melee_game.c`), so those values are baked at load, MATCH-like. The IR is a static match
  asset, not rollback state, so an override must never patch it; it has to be looked up when the op executes.
* **Recently read parameters (built 2026-11-17; grouped and retained 2026-11-17, see "Action groups" below).** The panel's
  first tab, **Recent**, first listed the parameters the sim read in the last 1 to 10 seconds of match time, newest first. It
  now shows the action-grouped chart (below); the old flat list is its "flat" checkbox, retained like the chart (no window:
  every parameter read this match, newest first, with its owner, value, edit state, how long ago and the ticks read on). A row
  picked in either opens an editor under the list (slider, ctrl+click to type, reset to shipped) that commits through the same
  queue as the other tabs. Rows with no commit path yet say so. `--lab` starts the app with the panel up (so a `--screenshot`
  shows it).
  * The source is the parameter recorder (`sm_param.h`), the same one the census uses: each read path calls
    `sm_param_note(id, tick, value)` behind one global flag, `sm_param_on`, which only the panel sets (while it is up in a
    match). Off, a read costs that one branch. The recorder is a process table outside the World: not in a snapshot, not in
    the checksum, never read by a step, so it cannot change a result (`frontend_labrecent`: the same Melee match with it off
    and on ends in the same session bytes).
  * Rollback: a resim reads again for ticks already played. A record keeps the newest tick it was read on (an older one never
    moves it back) and counts a tick only when it is newer than that, so the list after a rollback equals the straight run's
    (tested); the per-window count is kept in one-second buckets (16 of them, still kept for a windowed view, unused by the
    panel now). A new match, a world tick that went back (a loaded state) or the panel's Clear button empties it.
  * What each game notes today. **Melee:** every `ATTR()` read (the attribute block, by field name: `melee.attr.walk_max_vel`;
    the tunable ones are editable, the few others greyed) and every hitbox command argument as the command runs
    (`melee.move.<offset>.<slot>`, labelled with the action: "Attack11 damage"), all editable. Fox's (and Falco's, the same
    file) special attributes through the `DA()` accessor (`melee.ext.<field>`, SM_PK_MELEE_EXT ids; listed, not editable: no
    key space and no patched read for `ext_attr` yet). Not noted: other fighters' special attributes, the reflector's
    ReflectDesc (read as a struct, `melee_reflect_desc`), PlCo common data, items and articles (the blaster shot's own
    attributes), throws' release values (the gaps the tuning layer has too).
    **Brawl:** (`engine/games/brawl/brawl_tune.c`, test `frontend_brawltune`) the IC-Basic reads (`brawl_ic_basic_f/_i`, `brawl_icf/_ici`,
    the specials' constants articles read from their owner) and the literal arguments of executed hitbox events, all editable
    through three key spaces: `SM_PK_BRAWL_IC_F` / `_IC_I` (index = the IC number, owner = the ftKind, or `SM_PARAM_COMMON` for the
    common parameters 2002.., 3117.., 22001.., 23030..) and `SM_PK_BRAWL_MOVE` (06 00 / 06 15 / 06 2C arguments and 06 01's damage:
    damage, angle, weight / growth / base knockback, shield damage, size, offsets, trip, hitlag and SDI multipliers, rehit; index =
    variant << 23 | event slot << 4 | argument, so an event is a parameter of the archive that holds it and every move that runs
    it changes). Names: `brawl.attr.<field>` for a fighter's attribute (3001.. / 23001..: the k-th float / int of its attribute
    block), `brawl.ic.<f|i><number>` for the rest, `brawl.move.<offset hex>.<argument>` (`p` before the offset: Project+'s own
    archive). The reads see a patched value, never a written one: an IC read asks `brawl_tune_f/_i` (World.params, then the pack),
    a hitbox event runs on a patched copy of its arguments (`brawl_tune_args`), so an edit applies from the tick of the commit (a
    hitbox: the next time its event runs) and a rollback restores what every read sees. Not tunable by design: what the game copies
    out of the data when a fighter loads (absorber, reflector and cliff shapes, ECB, jump and glide blocks, article parameters,
    the character constants 23180.., the jostle / throw / swing tables read straight from the common block), state (variables
    1000.., 20000..), the node index 23014 and the throw flags 23026, and hitboxes code makes without a script event. The floor is
    +-100000 for an IC value (an int rounded), each hitbox argument's own range. The Recent tab lists them with their names and edits
    them through the same queue; "Brawl fighters" lists a fighter's attributes and specials' constants; `--lab-tab NAME` opens a tab
    for a screenshot. The Brawl reads carry no player context yet, so the grouped chart shows them under "Shared / no player".
    **Engine registry** (`sm_params.def`, every game): `brawl.kb.*`, `ssb64.kb.*`/`hitlag`/`stale`, `sm4sh.kb.*`/`hitlag`,
    `xg.hit.*` per game pair in a cross-game match, `xg.hold.*`, `match.partner.behind`; editable. **SSB64, Smash 4,
    Ultimate:** only those registry reads; a single-game Ultimate match lists nothing in a few seconds' window
    (`ult.damage.1v1_mul` is read once at match start). To list their fighters' parameters each needs one accessor at its
    read sites with an id per parameter. SSB64 already reads `FTAttributes` through one macro, `ATTR` in `ssb64_game.h`, the
    same shape as Melee's: the same noting variant lists them, once the generator also emits a field table (name, offset,
    kind) for `FTAttributes` as it does for Melee's block.
    Smash 4 and Ultimate read their fighter parameter tables (Ultimate's `fighter_param` / common prc values, by name through
    `ult_fighter_param` and the status interpreter's param calls): a note in that lookup, keyed by the name's hash, and the
    move arguments where their ACMD calls build hitboxes. Editing any of them then needs a key space each.
* **Action groups (built 2026-11-17; the owner's request: a clean, retained "recently used" chart where a move pre-lists its
  parameters, Fox in Melee first).** The Recent tab's chart groups the parameters by the move that uses them. Per player
  (header "P1 fox"), one group per move the fighter has started this match, the newest first; under each, every parameter of
  that move as a row: short label (raw key on hover), value, default (the shipped value), edit state ("edit", "pack",
  "read-only") and last read ("0.4s", or "not yet"). A group is listed, with all its rows, the moment the fighter ENTERS one
  of its states, before the sim has read each one, so a move's values can be edited as soon as it has been done once.
  Hitbox arguments sit under one node per subaction ("AttackS4 hitboxes, damage 15 15 15 12 12 12"), the shared physics
  (ground friction, air drift, gravity) after the move's own fields. After a player's groups comes their **Other (not
  grouped)** section: what their fighter read that none of their listed groups holds, each row with the actions it was read
  in, so nothing read is hidden; the reads with no player (the engine's constants, Brawl's) are in a last "Shared / no
  player" section. **Retained**: nothing expires; a row not read for 3 s, and a group not entered for 3 s, is dimmed. The
  chart empties on a new match, a loaded state and the Clear button. The newest move's group opens as it starts and the one
  before it closes ("quiet" groups such as standing do not take the focus; the "all" checkbox opens every group); filters
  by player and by text. **Log** writes, per fighter and action, the reads that action's group does not list
  (`lab_ungrouped_<tick>.tsv` in the log folder: fighter, player, action, group, key, last value, ticks), the list to extend
  the table from.
  * **The table** is data: `data/lab/groups_melee.toml` (format in `engine/frontend/labchart.h`). A group has a name, the
    states that trigger it (the game's motion-state names), the attribute fields and special-attribute fields it uses, and
    `hitboxes` (default on: every hitbox command's arguments in its states' subactions, found in the fighter's scripts). A
    group with `fighter = "fox"` is that fighter's and wins over a common one for the same state (Fox's specials, and his
    throws, which fire the blaster); `[set.<name>]` lists (`ground`, `air`) are pulled in with `include`; `[label]` gives
    short names. 53 groups today: every common motion state the sim defines (movement, defence, ground attacks, aerials with
    their landing lag, grabs and throws, damage, knockdown, ledge, entrance, respawn) plus Fox's four specials and throws.
    Each group cites the decomp file its reads come from (`ref`). A few states the game has are named although the sim
    does not define them yet (RunDirect, the wall and ceiling techs, the knockdown attack and roll, FallSpecialF/B,
    CaptureDamage): they trigger once implemented. Extending to another fighter: add `fighter = "<name>"` groups for its
    specials (its special-attribute table needs a noting accessor like Fox's `DA()`, `melee_ext_noted`), drive its moves and
    read the Log. Other games: the same file format per game once their reads carry a context (below).
  * **The recorder** (`sm_param.h`, presentation only like the rest): while it is on it also keeps (1) the actions each
    player's fighter entered (`sm_param_action`, called by Melee's `melee_change_motion_src` under `sm_param_on`: game, player,
    fighter kind, state id and name, newest tick, entry count) and (2) the context of each read (`sm_param_note_in`: the
    player and the state its fighter was in), per (parameter, context) pair the newest tick, ticks and value. The rollback
    rule is the reads': an entry for a tick older than the player's newest entry, or one already recorded on that tick, is a
    resim's replay and changes nothing (tested: the chart after a rollback and resim equals the straight run's, groups,
    entry counts, rows, ticks and values). `labchart.c` builds the chart from these tables and the World (the fighter's shipped
    and current values for rows not read yet); it never writes either. Cost with lab off: the same one branch per read site,
    plus one at each state change.
  * **A state's entry code runs before the state changes** (a special's entry reads its attributes while the fighter is still
    in Dash or KneeBend; an aerial's landing lag is read as it lands, still in the aerial), so for the sweep and the log a read
    on the tick a fighter changes state counts for either state's group. In the panel this needs no rule: a read is in Other
    only when no listed group of that player holds it.
  * **Fox sweep** (`frontend_labgroups`, the real disc, one fresh match per move against a standing Falco): 57 scripted moves,
    all of which enter their state: stand, walk, dash, run, turn, run turn and brake, crouch, jump, short hop, back jump,
    double jump (forward and back), fall, fast fall, landing, shield, rolls, spot dodge, air dodge, jab 1/2/3, rapid jab,
    the three tilts, dash attack, the three smashes (forward also charged), the five aerials, blaster and Fire Fox, Illusion
    and Reflector each on the ground and in the air, grab, dash grab, pummel, the four throws, taunt, being jabbed, being
    launched (Falco forward-smashes him into tumble), and the ledge: catch and wait, climb, attack, roll and jump (Fox
    back-jumps off Final Destination's edge and drifts onto it). For each it checks the move's group is in the chart and
    prints the group's rows (read, pre-listed) and what was read outside the group of the action it was read in: nothing,
    across the whole sweep (the reads the first draft left out, now in their groups: `dash_max_velocity` in Wait and
    Attack100Start, which `Fighter_ChangeMotionState` reads when a root-motion animation hands over; the specials' attributes
    read in the state before). The only ungrouped reads left are `model_scaling` read at spawn (no state entered yet) for
    both fighters. It also checks a group is pre-listed two ticks into a jump (full hop speed listed, not yet read, editable,
    the shipped value), that a jab ten seconds old is still listed under the newer groups, and that the match ends in the
    same session bytes with the recorder off and on. Not driven: the knockdown and tech states, shield break, teeter,
    platform drop, being grabbed or thrown, helpless landing other than after Fire Fox, Falco's own moves (no Falco groups:
    his specials go to Other).
  * Screenshots: `smashengine --quick --game melee --fighter fox --fighter2 falco --lab --demo-lab --screenshot out.png
    --ticks N` (`--demo-lab`: a full jump, the midair jump, a forward smash, a blaster shot; at N = 200 the midair jump's group
    is open with the jump, landing, fall and Other (the entrance's and spawn's reads) below; 300 the forward smash with its
    hitboxes; 360 the blaster with its special attributes).
* **Execute-time override for move-level parameters.** Brawl interprets its scripts and already gives each literal
  argument an id (fighter, event byte offset, argument position) and notes it when the event runs, but that is only a
  recorder (the census and "recently used" list); it does not override anything yet. The override step is: when the event
  runs, look the id up in the override table and use that value instead. For Melee the translator must also record each
  op's source offset so an id is stable, and the hitbox-type op handlers do the lookup. Cost: one lookup per executed
  event, only when the table is non-empty.
* **Smash 4 (built 2026-11-28, `sm4sh_tune.c`).** Three key spaces: 9 `SM_PK_SM4SH_FP` (fighter_param.bin field k; or, bit 23 set, a
  fighter_param_vl value: group << 16 | flat index in the group), 10 `SM_PK_SM4SH_CP` (fighter_param_common.bin field k, owner common) and
  11 `SM_PK_SM4SH_MOVE` (an ACMD hitbox or throw command's argument: command byte offset / 4 << 5 | slot, bit 23 for a command of the
  common script file). Owners are the fighter's kind in the 1.1.7 table taken by name (the 58- and 65-fighter builds number them
  differently); a weapon's boxes add the weapon def + 1 in the next byte. One accessor per kind of read, patched-value semantics
  (commit, then pack, then loaded; derived from the World's table only): `sm4sh_fp` / `sm4sh_cp` (every field read, the MSC's work
  floats and ints included), `sm4sh_vl` (the specials' parameter rows, the Cape reflector, Sonic's and Yoshi's tables, the weapons'
  groups, the flowerpot's block), `sm4sh_move_arg` (`op_hitbox`, `weapon_hitbox`, Throw_Specifier). The ACMD translator leaves each
  hitbox and throw command's source position (file << 31 | byte offset) in its otherwise unused branch-target word; that is the
  command's name. Names: `sm4sh.fp.<k>[.label]`, `sm4sh.vl.<group>.<flat>`, `sm4sh.cp.<k>[.label]`, `sm4sh.move.[common.]<offset hex>.<slot>`
  (the label after a number is Smash Forge's, a courtesy not read back). Refused: fp 0 (the kind) and the stance flip (read once at
  load), vl group 0 (the motion table, baked into the motion defs), a slot past the 16 hitbox arguments, non-finite values; bounded
  tighter than +-1e4: weight, size, jump count, jump squat, gravity, fall speeds, landing lags, the three common values that are
  divisors. Not reached (baked when the match's characters load): the motion table's timing columns, the hurtboxes, jostle and
  ledge boxes, the weapons' flight speed and life, a fighter's jump count after spawn; their vl values are accepted and inert.
  The recorder lists reads with the player and the fighter's status (names from `sm4sh_status_name`); the chart shows them under
  "Other (not grouped)" (no Smash 4 group file yet), and the editor's default is the value the recorder saw the data hold.
* **Param packs (decided 2026-11-09).** A pack is a named, file-backed set of (key, owner, value) entries: the "sheet" above,
  and for example a Project M-style set for Brawl. It can be thousands of entries (Brawl's move-level parameters are one per
  script argument), so it is not rollback state.
  * The **host picks the pack on the CSS**, as a synced menu choice like the stage, and sends it to the other peers before
    the match (a room-level transfer; it is the only content a peer may send). Every peer must agree on its hash at the
    barrier, like content. A pack changes only between matches.
  * A pack is **static for the match**, like `MatchAssets`: not in the World, not in the snapshot ring. `World.params` (cap
    256, about 3 KB a snapshot) holds only the **match edits** made in play. A read checks the match edits, then the pack,
    then the developer override, then the default.
  * Because the pack is fixed at match start it can be **applied at load**: Melee's attribute block gets one patched copy per
    fighter when the match loads, and hitbox script arguments are applied when `melee_script_translate` runs. Only match
    edits need the per-read patch (`melee_tune.c`) and the execute-time lookup.
  * Each received entry goes through the same key-space checker as a commit; a pack has size and entry-count limits, and
    unknown ids are skipped with a note.
  * **Pending changes.** The lab window has a tab listing the room's working copy of the selected pack: the pack plus
    everything edited since. At match end every peer holds the same match edits (the sim is deterministic), so each folds
    them into its own working copy; nothing is sent, and the next barrier hash catches any disagreement. The working copy
    carries into the next match in the same room, and is discarded when the room closes unless saved. The tab offers Save
    (update the pack's file), Save as new pack, Discard all, and a per-entry revert. Any peer may save, since each has the
    identical data. Packs are TOML files under `data/`, like the skins: engine parameters keyed by name, game-specific ones
    by id with the label as a comment. "Commit" is the in-match event; the tab's word is "pending".
  * **Who may edit:** any peer, in any match with the lab panel shown; only the pack choice is the host's.
  * **Built (2026-11-09):** `core/sm_pack.[ch]` (format, hash, bind), `frontend/packlib.[ch]` (the library of folders and the
    `PackStore` a machine holds), `MatchDesc.pack` and `SessionContent.pack_hash`, the pack bound to the `Sim` at match start
    (a match cannot start without it: `fsession_can_enter_match`), Melee's attribute block baked once per (pack, fighter), and
    the transfer: the host's choice rides the reserved 8 bytes of content stage A (stream 0's wins), is part of the agreed
    table's hash, and a new phase before the room plays has the host send the pack over the asset transfer to every player
    (a player holding the identical text answers at once), each player verify it against the named hash and keep it in its
    cache folder, and every player say (an exchange) that it holds it. `--pack ID|NAME|HASH` picks it for a local match or the
    room you host. Test `frontend_packroom` (two real netplay drivers: a pack sent and played with matching checksums, both
    holding it, one the host lacks, and a file changed after the round named it). **Spectators** (2026-11-09): the content blob names the room's pack (its header grew by the hash), a spectator that lacks it
    asks a seated peer with a new PACKREQ (`SPEC_VER` 3), gets it as an `SMPK` blob (magic, hash, text) over the same transfer,
    checks it against the hash, keeps it, and only then loads the snapshot (the store is set before the load, which binds
    the match's pack); a seated spectator's session already has it. `frontend_packroom` run E: a spectator joining mid-match
    in a pack room receives it, binds it, and its checks against the feed's checksums pass. **Mid-room change** (2026-11-09): the host
    changes the pack at a character select (the Packs tab, `netplay_set_pack`). The choice is synced state, not a driver message:
    two `PAD_SYS_PACK` system frames on the host's stream (high half, then low half of the hash) that every session latches into
    `RoomState.pack` (only stream 0's, only at the CSS), and the next descriptor names it (`fsession_room_pack`). The host serves
    the text to every player over the room-start transfer; a player starts receiving as soon as its state names a pack it lacks;
    a match whose descriptor names a missing pack cannot start (`match_assets`, `fsession_can_enter_match`), so the LOADING barrier
    waits for it. A spectator fetches it with PACKREQ as its state names it (a joining one from the snapshot's room state).
    `frontend_packroom` run F: two matches in one room, the pack A then B. **Not yet:** a CSS widget for the pick (the panel's
    Packs tab is the control), carrying pending edits into the new pack, a spectator test of a mid-room change, the relay's log mode
    in a pack room (no peer to ask: the watch ends with a message), the pack tab and the carry-over of pending changes in the panel, a
    Brawl and Ultimate read path (only the engine registry and Melee's attributes read a pack), and a pack's size limit
    over the relay (1 MB of text; the transfer is paced, not measured).
* Every peer must agree on the pack's hash at the barrier, like content. Lab mode is a room setting, off in other modes.
* Open: how a sheet addresses a mod fork's fighters (ids are per fork; unknown ids are ignored with a note).

## Open questions

* Lab mode scope and which parameters count as tunable per game.
* The pre-GO countdown per game (the cap in rule 3).
* Whether a module's manifest is generated (a build step records the pipelines a module used in a test run) or written by hand.
