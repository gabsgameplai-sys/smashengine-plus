# The victory motions' effects and objects on the character select

Code: `engine/frontend/uisound/vicfxindex.{c,h}` (the events and their index), `engine/frontend/app/vicfx.{c,h}` (the
player), `engine/frontend/app/vicfx_<game>.c` (a game's backend), `models.c` (`models_set_fx`, `models_seq_draw`),
`tools/portraitbake.c` (`bake_fx`); FRONTEND §3.19 ("The victory motions' own effects"). The sound half of the same
scripts: `docs/ui/victory_sounds.md`.

## Why

The select screen's live fighter (the locked player's model playing its select motion) and the baked portraits (a still
at a motion frame) play victory poses. The poses' scripts spawn effects (dust, fire, sparkles, glows), sword trails and
objects, switch model parts, hide the body and change the eyes at set frames. The sounds are read from the same scripts;
this layer reads the rest, with the same walk on the same clock (`vic_walk` over the importers' script IR), and draws it
with each game's own match effect code driven on the posed skeleton.

## What is where

| piece | file | what |
|---|---|---|
| events | `uisound/vicfxindex.h` | `VicFxEv`: motion, frame, kind (effect, effect_stop, prop, prop_hide, part, part_revert, part_remove, face, vis, trail, colour, marker), the game's id / name, bone, offset, rotation, scale, follow, end, two kind-specific ints, the command's raw words |
| collectors | `uisound/vicfxindex.c`, `vicfx_collector(game)` | per fighter, every motion the poses can name: the walk, its events |
| index | `<cache>/<game>/victory_fx/index.tsv` | one file per game, versioned (`VICFX_INDEX_VERSION`: a stale one is extracted again); format in `vicfxindex.h` |
| extraction | `vicfx_extract_game`, `sysaudio --victory-fx [FIGHTER]` | the app extracts a missing index itself on a worker thread, portraitbake at its first bake of the game |
| player | `app/vicfx.h` | per slot (the select screen's ports, the pose studio's two views, the bake): (re)start, fast-forward, fire, step, draw |
| backends | `kVicFxBackends[MGAME_COUNT]` in `app/vicfx.c` | one per game, `vicfx_<game>.c` |
| body parts, faces | the game's model code | drawn by `models.c` with the body |
| bake | `portraitbake.c` `bake_fx` | the still's effects into the layers (below) |

## The per-game table

| game | source of the events | commands read | backend |
|---|---|---|---|
| SSB64 | the demo motion scripts of `dFT<F>SubMotionDescs[0..5]` (wait, Win1..Win4, Lose); walked from the decomp into `engine/games/ssb64/gen/ssb64_demo_events.h` by `tools/sounds/ssb64_victory_fx_gen.py` | 38 / 39 MakeEffect, 40-42 model parts and 43 texture parts (hands, eyes), 44 / 45 colour, 48 HideItem, 51 sword trail (listed) | `vicfx_ssb64.c`: the match's `Ssb64Vfx` with a puppet owner |
| Melee | ftData.x14's demo rows in Pl<Xx>.dat: 8 wait, 7 selected, 0 win1, 1 win1_wait, 2 win2, 3 win2_wait, 5 win3, 6 win3_wait, 9 lose; the row's +0xC script, `melee_script_translate` | 0A GFX, 31 sword trail, 1F / 20 / 21 model parts, 28 eye / mouth texture, 23 / 24 / 25 visibility (25: body hidden), 29 part animation, 2E / 2F colour animation (listed) | `vicfx_melee.c`: `MeleeVfx` with a puppet owner |
| Brawl | the demo subactions of Fit<Name>.pac (Win1 .. Win3Wait, Lose, Wait1 by animation name, the taunts by 0x1BC / 0x1BE / 0x1C0), their main, gfx and other threads (`vicfxindex_brawl.c`) | 11 00 / 01 / 02 / 19 / 1A..1C graphic effects, 11 15 terminate, 11 03-05 Sword Glow, 11 1E and 21 xx flashes, 0B 00 / 01 model changer, 10 00 / 03 / 05 articles | `vicfx_brawl.c`: `BrawlVfx` with a puppet entity. Effects and trails drawn; articles listed |
| Smash 4 | `fighter/<f>/script/animcmd/body/{effect,game,expression}.bin` by `sm4sh_crc32_lower("win1")`, `"win1wait"`, .., `"lose"`, `"wait1"`, `"appealhir"` (`vicfxindex_sm4sh.c`) | effect.bin: Graphic_Effect*, External_Graphic*, EFFECT_FOLLOW*, EFFECT_FLIP*, Terminate_Graphic_Effect, Sword_Glow, overlays; game / expression: article generate / action / remove, visibility, Model_Changer (listed) | `vicfx_sm4sh.c`: `Sm4shVfx` with a puppet. Effects and trails drawn; articles listed |
| Ultimate | the lua2cpp module's `effect_` / `game_` / `expression_` `win1..3`, `win1wait..win3wait`, `appealhir/sr/lwr` from `ultx acmd` (`vicfxindex_ult.c`) | EFFECT* / FOOT_ / LANDING_EFFECT and their forms, EFFECT_OFF_KIND / DETACH_KIND, AFTER_IMAGE4_ON / OFF, FLASH* / BURN_COLOR* (listed), ArticleModule generate / visibility / change_motion / remove (props), VisibilityModule (listed) | `vicfx_ult.c`: `UltVfx` with a puppet owner. Props: `models.c ult_bake_props` |

## Melee: what the demo motions do

Melee's win poses spawn GFX, sword trails, model parts (35 switches: Mr. Game & Watch's bell and chef pan, Link's and
Marth's drawn swords, Roy's sheath), part animations, eye / mouth changes and a few visibility switches. No motion spawns
an article or item or runs a colour animation. Examples: Mario's win2 fire from the palm (GFX 0x411 + 0x3FA every 6
frames), Link's and Marth's and Roy's sword trails, Falco's win2 (body hidden while he leaps out of the picture). The
`selected` and `wait` rows run nothing visible.

### How Melee's are played

Each 0x0A row's raw words go to `melee_vfx_puppet_cmd` (the match's `script_gfx`: bone, offset and random range in the joint's space, then the id's spawn kind, on the joint or placed); trails (0x31) go through the match's `afterimage`. The random streams restart at each (re)start, so a bake and the live model agree. A state change ends what the game ends there. The bake's yaw is taken out of the joints and put back into the camera, so facing arguments are the game's. `melee_parts_demo_at` replays parts, faces and the hidden body, drawn by `models.c`.

## Ultimate: what the win and taunt motions do

The motions are the pose names (`win1`, `win1_wait`, `appeal_hi` ...; `models.c bake_ult_motion` maps them onto `win_1`,
`win_1_wait`, `appeal_hi_r`); a fighter lists only the motions it has scripts for. The scripts spawn effects (88
fighters), sword trails (Link, Marth, Roy, Pit, Ike, Cloud, ...), colour blends, articles (43 fighters: Byleth's
relics, Incineroar's belt, Inkling's roller, Zelda's Phantom, Banjo's jiggy piece, King Dedede's hammer ...) and model
visibility switches.

### How Ultimate's are played

- *Effects and trails*: the backend keeps the fighter's translated scripts and, frame by frame, requests the motion's
  `effect_` commands in (last frame, this frame] through the match's `scan_script` -> `emit_script_cmds` -> `spawn_script`
  (`ult_vfx_puppet_script`), so offsets, joint frames, flips, sizes, random ranges and endless emitters (stopped at the
  motion's change) are the match's. Trails use the match's trail code on the puppet's joints.
- *The puppet*: owner `ULT_VFX_PUPPET` while the World is NULL. Its frame is the model's own (the scripts' offsets are the
  world's), with `top` moved back by the demo pose's removed Trans (`ModelsBakeSkel.root`) so ground effects land at the
  foot (claims `ult.vfx.puppet-frame`, `ult.vfx.puppet-origin`). Size is the model's.
- *Props* (the articles the scripts make): `models.c ult_bake_props`, through `ModelsFxHooks.props` (`vicfx.c hook_props`;
  a `winN_wait` starts with what `winN` left out; a bake waits for them: `models_bake_props_ready`). The match's
  script-article rule applies (claim `ult.model.victory-props`); a stand-in `windummy` is the fighter's own body posed by
  its motions (claim `ult.model.windummy-body`).
- *Not drawn*: articles with no motion of the owner's kind that aren't held (Duck Hunt's win3 gunmen), colour blends,
  `VisibilityModule` switches, left-facing taunts (`appeal*l`), the articles' own effect scripts.

## Brawl: what the demo motions do

Effects are mostly in the win motions; the waits run model changers only, so the bakes (stills at the waits' first
frames) change little, while the live model and the pose studio show the win motions'. No victory motion runs a Sword Glow:
the swords' sparkles are effects (ef_common 16 / 17). Articles appear in the taunts and in Fox's, Diddy Kong's, Snake's,
Zero Suit Samus's and Meta Knight's wins.

### How Brawl's are played

- *Effects*: each row goes back to the event the sim leaves for its command (`brawl_fxevent.h`) and through
  `brawl_vfx_puppet_event` into the match's own `v_spawn`, so follow / placement rules, the seeded random offsets, ends
  with the action and model effects are the match's. The collector packs parameters as `brawl_gfx_event` does and
  resolves nodes (300+k: bone references; 400+k; node -2: the next body point, claim `brawl.fx.body-points`). A variable
  parameter reads 0; a Switch takes its Default.
- *The motion's end*: `change` moves the puppet's status on (what ends with the action ends); `reset` ends everything and
  restarts the particle random stream.
- *The puppet's frame*: the bake's yaw taken out of the nodes and the fighter turned to face right (+90 degrees about y),
  the camera turned back.
- *Parts, eyes*: the model changer and eye texture animations are `models.c`'s (`brawl_model_parts`).

## SSB64: what the demo motions do

Seven demo motions per fighter: `wait`, `selected`, `win1`..`win4`, `lose`. `selected` is the demo the select screen sets
(`mnPlayersVSGetStatusSelected`), so its rows repeat that demo's. The scripts hold effect rows (Samus's and Link's
sparkles at the cannon and sword tips, Ness's landing dust), model part switches (the Lose demo's clapping hands, Fox's
win hand, Link's put-away sword and shield) and eye changes (the waits' blinks to frame 600, the wins' expressions). No
colour animation, item, visibility or sword trail command occurs. Every effect's sound is the same script's command at
the same frame.

### How SSB64's are played

- *Effects*: each 38 / 39 row's four words go to `ssb64_vfx_puppet_cmd`, the match's `ft_effect_words` ->
  `ft_param_effect` on an owner resolved from the puppet's joints (`FtSrc`): joint, offset and scatter, then the kind's
  maker. Every script effect is placed where the joint was. No FTAttributes is read for the puppet.
- *The puppet's frame*: the bake's joints (`ModelsBakeSkel.w43`, Mat43s) with the yaw taken out and put back in the
  camera, facing +1.
- *Parts, eyes*: `ssb64_parts_demo_at` replays the 40..43 rows at the frame, drawn by `models.c` with the body.
  `ssb64_vfx_reset` clears the pools and restarts the particle random stream.

## Smash 4: what the motions do

Effects or trails appear in win1 for most fighters, win2 and win3 for nearly as many; the waits have few. Sword trails:
Link win1, Ike win1 / win3, Lucina win1, Roy win1 / win3, Dark Pit's down taunt. Overlay commands are all Mario's up taunt.
Marth's and Cloud's scripts end a trail none of them starts (their Sword_Glow is elsewhere, not in effect.bin, so the
match doesn't draw it either).

### How Smash 4's are played

- *The rows*: each effect.bin command the match's adapter plays is parsed by the adapter (`sm4sh_vfx_cmd_parse`) into the
  row's columns and raw words (`vicfxindex_sm4sh.h`); the backend replays it through `sm4sh_vfx_puppet_cmd` and the
  match's `s4_spawn` (bank, emitter set, offsets, colour, placed / follow, claim `sm4sh.fx.place-frame`, Sword_Glow).
- *The puppet*: an owner with no World. Joints are the joint numbers (model.jtb VBN indices, claim
  `sm4sh.data.joint-numbers`), the frame the match's for a fighter facing right (`sm4sh_pose_root`).
- *Its clock*: a follow request with the Terminate flag fades at `change`; a trail runs out at a change. The fast-forward
  ends on the frame shown unstepped, so the backend takes that frame's step at the first draw after a (re)start (every
  Smash 4 bake is a `win<N>_wait@0`).
- *Not drawn*: articles (their numbers name weapon folders through native tables known for a few match props only:
  `sm4sh_match.c kPropArticles`), Color_Overlay / Change_Overlay, LAST_EFFECT_SET_RATE / _COLOR / _ALPHA (the match's
  adapter doesn't play them either). Model_Changer and visibility are listed; body visibility comes from the material
  animations' tracks (`models.c`). Sounds come from the sound index (`victory_sounds.md`), the same scripts' sound.bin.

## The player

`vicfx.h`. Per slot, each frame the body is drawn:
- another fighter or costume: the backend's layer made (or reset); another motion: `change`, then a fast-forward from
  frame 0 to the frame shown, the body posed at each frame (`models_bake_begin` of the motion at that frame), the events
  fired at their frames and the effects stepped one 60 Hz frame between them (at most 600 frames);
- the same motion jumping (a loop's wrap, a restart after an idle, a release back to the idle, a scrub in the pose
  studio): everything off (`reset`) and the same fast-forward, so a bake, the pose studio's still and the live model agree
  at every frame;
- otherwise (the still's motion going on in its own idle loop, a pingpong loop's return): the events past the furthest
  frame reached fire, the effects step by the sequence's own clock (`BakeSeq.live`), at most 8 a frame;
- drawn into the viewport and depth the body was drawn in, with its camera.

The fast-forward steps every frame after its commands, the frame drawn too, as the live frames and the match do.
The effects run on their own clock and random streams: nothing reaches the session, the sim or netplay.

The bake (`vicfx_bake_draw`, portraitbake's `bake_fx`): the still's motion simulated from frame 0 to the still's frame,
drawn twice over the body drawn black (once over a black background, once over a white one: the effects' premultiplied
colour, and off the body their coverage), then each pixel they reach becomes the pixel of an unlit region of its own
(BAKE_RF_UNLIT, no recolour): off the body the effect alone, on it the body as the game lights it with the effect added.
The composite then shows it as drawn (under the look's exposure and tone). The framing stays the body's.

## The backend interface

A game's backend is two things, and touches nothing of another game's:

1. **The collector**, in `engine/frontend/uisound/vicfxindex_<game>.c`, declared in `vicfxindex.h` and returned by
   `vicfx_collector(game)` (one `case`): `s32 vicfx_collect_<game>(s32 kind, const char *fid, VicFxList *out, FILE *log)`.
   Walk each motion's script with `vic_walk` (victoryx.h: the same walk and clock the sounds use; the sound collector
   `vic_collect_<game>` shows where the game's scripts are and how they translate) and append a `VicFxEv` per command
   that puts something on screen besides the bones (`vicfx_list_add(out, motion, frame, kind)`), then
   `vicfx_list_mark(out, motion)` for every motion found (a marker says the motion exists and shows nothing). The motion
   names are the pose names the live model and the bake play (`bake_seq_motion`: what `models_bake_begin` takes for that
   game: "win1", "win1_wait", "wait", "appeal_hi"...): the player looks a set up by exactly that name. Fill the decoded
   columns (id or name, bone, offset, rotation, scale, follow, end, a, b) and keep the command's words in `raw` when the
   backend replays the command itself. Bump `VICFX_INDEX_VERSION` only for a format change (every game re-extracts),
   never for a new game's rows.
2. **The backend**, `engine/frontend/app/vicfx_<game>.c` with a `const VicFxBackend kVicFx<Game>`, its entry in
   `kVicFxBackends` (`app/vicfx.c`) and the file in portraitbake's sources (CMakeLists.txt; the app takes `app/*.c`):
   - `create(kind, costume)`: the game's own effect layer (its VfxGame adapter: `<game>_vfx_create` with a GPU from
     `vfx_gl_gpu()` / `vfx_gpu_gpu()`), a private one with no World; NULL when it can't. A slot keeps its layer for the
     next fighter of the same game: `reset`, then `pose` with the new kind, so load what a fighter needs on demand;
   - `pose(self, p)`: `p->skel` is the posed body (`models_bake_skel`: the model's joint world matrices, the game's units,
     the bake's yaw in them; `model` the game's model for joint names / part tables). Give the game's code what it reads
     for an owner's joint: add a *puppet* owner to the adapter (an owner id that resolves to these matrices while the
     World is NULL) rather than a second effect implementation. Take the yaw out and put it back in the camera if the
     game's effects have world directions. (A game whose bake keeps its joints in another form sets an optional field
     instead of `world`: SSB64's Mat43s are `w43`.);
   - `fire(self, ev)`: spawn / stop / show / hide what the row says, through the same code the match runs for that command;
   - `change(self)`: what the game ends at a state change; `reset(self)`: everything off and the random streams at their
     start (a bake replays from frame 0 and must draw the same every time);
   - `step(self, cam)`: one 60 Hz frame (`cam->v` the effects' view: set the particle camera from it); `draw(self, cam)`:
     the adapter's draw list into the current viewport (`vfx_gl_draw` / `vfx_gpu_draw`), props with the mesh renderer;
   - parts, faces and a hidden body belong to the body's draw in `models.c` (the game's own part / visibility replay for
     the motion at the bake's frame), not to the backend. So do props (an article, a held object): `models.c` draws them
     with the body (lit, in the bake's layers) from the index's prop / prop_hide rows, which `ModelsFxHooks.props`
     (optional; `vicfx.c hook_props`) hands it as `ModelsFxProp`s; a bake waits for their models
     (`models_bake_props_ready`) and fits its framing without them (Ultimate's `ult_bake_props`).
   Change the game's posing version in `bakeport.c bakeport_key` (one `sm_cache_mix` line) so its bakes are made again
   with their effects.

**How to test it.** `sysaudio --games <game> --victory-fx` prints every set (`SM_VICFX_DUMP=1`: every command the walk
meets, to see what isn't listed). The pose studio headless (`SM_VICFX_LOG=1` logs the slots' (re)starts;
`SM_VICFX_BOUNDS=1` draw-list bounds): `smashengine --library L --log-dir D --games <game> --no-pads --pose-studio
--studio-game <game> --studio-fighter <id> --studio-view browse --studio-motion win1 --studio-frame F --screenshot out.png`
(`SM_POSE_STUDIO_PANE=animations`; `css,full` with `SM_POSE_STUDIO_GAMES=<game> SM_CSS_SEQ="t,press"` the select screen's
live fighter at a fixed clock). Check that each effect sits on its bone at the frame after it spawns and that the GL and
the gpu backends agree (`SM_GFX=gl`). The bake: `portraitbake --out DIR --games <game> --fighters <id> --costumes 0
--dump --rebuild` writes `DIR/<game>_<id>_c0_fx.png` (the effects alone over black) beside the composites. For every
effect check its rotation and its sound together (docs/porting/effects-lessons.md).

## Divergences / open

- Brawl: the body is posed at scale 1, not at the fighter's model scale (0.95..1.14, Wolf 1.28), so a node request's
  effect (11 00, 1A..1C, whose size is the command's alone) is drawn that much larger beside the body than in the game.
- Brawl: articles (10 00 / 03 / 05) are listed, not replayed (the match draws an article from its sim entity). The win
  motions' props are drawn from a table of their own (`brawl_model.c kResultProps`, `models.c brawl_draw_result_props`;
  claim `brawl.art.result-props`): Fox's blaster, Diddy Kong's guns, Toon Link's baton and pig, Meta Knight's mantle.
  Missing: Snake's and Zero Suit Samus's win articles, the taunts' props, and some Result props. The flash overlay
  (21 xx) is listed, not applied to the body.
- Brawl: the script node is taken as the model's node of that index; a model whose node order differs from the sim's
  (`models.c sim_bone`) would place an effect on another node.
- The demo fighter's facing on Melee's results screen is taken as right (+1); not traced.
- Melee part animations (29: Fox's, Falco's, Captain Falcon's and Ganondorf's hands) are listed but not applied.
- The bake: an effect over the body is taken as added light (its coverage there is unknown from the two renders), so a
  dark smoke over the body brightens it; effects take the look's exposure and tone; the outline look option outlines them
  as part of the silhouette; the framing is the body's (a wide dust cloud is cut by the square).
- The Ice Climbers' second body (and Pokemon Trainer's, Pyra / Mythra's) spawns nothing: the player follows the group's
  first body only.
- Ultimate: Joker's victory poses and Mythra's win2 show no body (the win motions' visibility hides it). Effects of
  Kirby's win1 that sit to his sides belong to stand-ins the scripts make. Script conditions the match cannot evaluate
  without an entity (`ult_vcond_if`: the facing, costume, work flags) are taken as true. An effect script's frame the
  match's scan places one frame off the walk's fires at the next row or pose past it.
- SSB64: a colour animation, HideItem or a sword trail would be listed and not played (none occurs). The demo scripts come
  from the decomp as a generated table, not from the user's ROM; a looping script (the waits' blinks) is listed to frame
  600 and the eyes hold after it.
- Smash 4: the overlays and the LAST_EFFECT_SET_* commands are not played; articles are listed (prop / prop_hide rows).
- Nothing is compared with the game frame by frame (the results screen isn't a match scenario `tools/sidebyside.py` can
  line up): checked by the scripts' frames and positions and by eye.
