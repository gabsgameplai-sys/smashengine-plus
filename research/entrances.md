# Entrances: what each game does at the match start, what ours does

Every game opens a match with an entrance: fighters appear one after another, some with a prop (a pipe, a vehicle, a barrel) and effects.
Status words: **drawn** = shown in the app and compared with frames of the game; **partial** = drawn with known differences;
**todo** = not done. Entrances are presentation plus a short Entry status; the props are drawn from the fighter's state and own no sim
entity (claim brawl.entry.prop), so traces that start at tick 0 are unaffected.

## What each game does

| Game | The start | Length | Ours |
|---|---|---|---|
| SSB64 | Entry status 5 (invisible), then a focus thread gives each fighter its `Appear` status in turn (22 / 15 ... ticks apart; variant 2 adds a 30-tick camera zoom). The Appear motion is an `AObjEvent32` stream on the fighter, with an entrance effect. | 120 ticks per fighter, then Wait | **done** (`ssb64_entry.c`, claim ssb64.entry.flow); the 16 `tests/ssb64/entry_*.txt` traces agree with the game's (they run on the game's own schedule, `World.countdown_own`); live play trims the schedule (below) |
| Melee | Entry (322) invisible, EntryStart (323, 30 ticks: the fighter rises on a trophy stand), EntryEnd (324, 30 ticks), then Wait. No per-fighter prop. | 5 x (slot + 1) + 60 ticks | **done** (`melee_entry.c`, the stand drawn by `melee_vfx.c`; claim melee.entry.flow) |
| Brawl | Entry status 0x10E (EntryR / EntryL, 121 frames) for every fighter; the prop of `Fit<Name>Entry.pac` plays its own clip beside it; many fighters add effects from the Entry subaction's gfx thread; ports enter one after another (port 1 about 89 ticks after port 0). | 121 ticks, then Wait; GO at tick 211 | **done**, props below; stagger is divergence brawl.entry.stagger |
| Smash 4 | Entry 0x14F (`motion/bodyentry/main.pac`, 120 frames) plus an entrance **weapon** made by the fighter's entry script. | 120 ticks | status and motion done (claim sm4sh.entry.flow); 31 fighters' weapons are made with it (claim sm4sh.entry.weapons, `sm4sh_weapon_entry`) |
| Ultimate | DEMO, then ENTRY 0x1D9 (entry_r / entry_l, 120 frames) and, for some fighters, a `WEAPON_*_STATUS_KIND_ENTRY` weapon. | 120 ticks | status and motion done (claim ult.entry.flow); 29 props in live play (claims ult.entry.props, ult.entry.props-gate-luma, ult.mariod.entry-capsuleblock, ult.entry.props-b: Palutena's gate and Dr. Mario's pill stack added, Rosalina's model-only Luma removed (her Luma is her companion body), Isabelle's office, Steve's stone blocks, Greninja's Poke Ball and Pac-Man's 2D card added 2026-12-28, `ult_article_entry_defs.inc`), Captain Falcon's Blue Falcon (ult.captain.*), Inkling's squid (ult.inkling.squid-entry); Villager's house turned and its doors swapped (ult.entry.house-turn, ult.entry.house-door); props that ride an entry clip keep its Trans (Wario's bike, the Ice Climbers' condor: ult.entry.clip-trans); a prop with one side's clip (entry_r alone, or "entry") drawn mirrored for an owner facing left (Greninja's ball, Pac-Man's card: ult.entry.side-mirror) and the card's mouth chomping by its material clip (ult.entry.bigpac-mouth), the Poke Balls drawn at half their model size (ult.entry.ball-scale), the Pokemon Trainer playing his entry motion from the first Trainer point (ult.ptrainer.entry), Young Link's shield on his back (ult.model.visibility-set-blank), Olimar's Pikmin facing their way (ult.pikmin.pull-land-turn, ult.pikmin.model-mirror), R3-ULT-LOOKS; props and Nana loaded and posed before the first frame, a slow load hides rather than draws at rest (ult.model.unposed-hidden) |

## The match start's timing

Measured 2026-12-29 (PT-ENTRY64; `frontend_countdown`, two players on the game's own stage, port 1 entering last; ticks from the
match's first; "stands" is the first tick out of the entrance, when the player's pad would reach the fighter). The decomps give
SSB64's and Melee's numbers too (ifcommon.c, gmvs.c / ft_0C31.c).

| Game | GO (control) | P1 stands | P2 stands | Notes |
|---|---|---|---|---|
| SSB64, the game's own | 390 | 232 / 315 / 270 | 254 / 330 / 330 | focus variant 0 / 1 / 2 (Appear at 112, 195, 150, then 22 / 15 / 60 later); four players up to 390 |
| SSB64, ours | 240 | 121 | 143 / 136 / 151 | the idle sleeps trimmed (Appear at 0, then 22 / 15 / 30); four players by 211 (divergence ssb64.start.short-countdown) |
| Melee | 85 | 65 | 70 | 5 x (slot + 1) + 30 + 30 |
| Brawl | 211 | 120 | 209 | the second player enters at 89 |
| Smash 4 | 228 | 133 | 164 | ENTRY at 12 and 43 |
| Ultimate | 217 | 124 | 155 | ENTRY at 4 and 35 |

Every Appear motion of SSB64 is 120 ticks and moves to its last frame (Ness's three and Captain Falcon's two statuses together);
their hidden first frames (Mario and Luigi 25, Samus 20, Fox and Donkey Kong 60, Yoshi 61) are the effect bringing the fighter in,
so nothing in the motions is idle: the 6.5 seconds were the schedule's sleeps (the fighter unseen in Entry) and the countdown's.

In a mixed match every entrance begins together and the stage game's GO stays its own; an entrance longer than the time to GO is
pre-rolled before the first shown tick so that it ends at GO (FRONTEND.md "The shared start"). Measured in frontend_countdown: on
Melee's stage (GO 85) every 120-tick entrance (SSB64, Brawl, Smash 4, Ultimate) is pre-rolled 35-36 ticks and stands at 84-85,
Melee's own stands at 65 unchanged; on SSB64's (240), Brawl's (211), Smash 4's (228) and Ultimate's (217) stages nothing is
pre-rolled and everyone stands by 121 (four SSB64 fighters, together, by 121 too).

## Brawl, per fighter

Entry files (`Fit<Name>Entry.pac`): type 3 child = textures, type 2 index 0 = the model (10 its shadow), type 4 index 0 / 1 = the
EntryL / EntryR clip BRRES (CHR0, with a VIS0 for the barrel). Fox, Falco, Captain Falcon, Peach and Wario keep the model in their Etc
file. Ours: `engine/games/brawl/brawl_entry.[ch]` (the table and what the fighter's state says), `brawl_entry_model_load` in
brawl_model.c, `brawl_draw_entry_props` in models.c.

**Rule** (claim brawl.entry.prop): EntryR is the right-hand fighter's clip (facing left); the prop's root is the fighter's place turned
by the facing the other way round from the fighter's own root. The app draws the start points as the game does (either side, claim
brawl.stage.spawn-order), so the clip follows the side each player starts on. Props end where their script says
(claim brawl.entry.prop-hide: Mario's pipe at 81, the barrel at 41, Wario's bike at 68). Every prop takes its fighter's model scale (claim brawl.entry.prop-scale: Olimar's ship
0.95, Wolf's Wolfen 1.28). Which props are `turned` was settled from the game's own node places (the probe's BRAWL_PROBE_SIMPLE +
BRAWL_PROBE_NODES=133:N; claim brawl.entry.prop-nodes; ctest brawl_entry_props).

| Fighter | The game's entrance | Ours |
|---|---|---|
| Mario, Luigi | green pipe, the fighter jumps out, the pipe sinks | drawn |
| Donkey Kong, Diddy Kong | barrel bursting into planks (VIS0 hides them from frame 41) | drawn |
| Samus | glass capsule she steps out of | drawn; its UV scroll (SRT0) not applied |
| Kirby | Warp Star crashing in (the other side's clip, `turned`: with his own side's the star came in on his far side; frames of misc_entry_kirby_samus) | drawn |
| Fox, Falco | Arwing flying in, the fighter hops out (Falco's `turned`: his two clips are not mirrors) | drawn; burner SRT0 not applied |
| Pikachu, Jigglypuff | Poke Ball thrown in, cyan rays (the effect model ef_common 25, claim brawl.fx.mball-model) | drawn; rings unwarped (brawl.fx.mball-ring-warp) |
| Captain Falcon | Blue Falcon drives in, he jumps off | drawn; burner glow missing |
| Peach | parasol and her descent with hearts (`turned`) | drawn |
| Ice Climbers | the condor carries and drops both (`turned`: with Popo's own side's clip it flew 40 units off) | drawn |
| Wario | his bike, with exhaust, wheel dust and a burst (claim brawl.wario.entry-bike-fx) | drawn |
| Olimar | the Hocotate ship (at his model scale 0.95; its front faces the camera in the game too) | drawn |
| Lucas, King Dedede, Wolf | table, shrine carried by Waddle Dees, Wolfen (scale 1.28) | drawn (turned props like the bike; Wolf's since R2-OLD: it came in on the far side of him; Lucas's table at the game's node places, both facings, R3-MISC) |
| Game & Watch | outline figure; the model is drawn | drawn; his afterimage trail and floor shadow are not (brawl.shadow.model-projection) |
| Meta Knight | cape swirl plus the mantle clips animating his own Dimensional Cape (claim brawl.metaknight.entry-mantle) | drawn |
| Snake | stealth-camouflage figure: a second copy of his model posed by the Entry clips while the script hides him (claim brawl.snake.entry-article) | partial: a dark blue overlay, not the game's see-through refraction (brawl.snake.entry-camo) |
| the others | no Entry file: the entrance is the Entry subaction's gfx thread (effects) and code | effects only |

**Effects.** The game requests the Entry's effects at tick 0 and makes them from the first frame; ours does likewise, with the request's
own clock (claims brawl.entry.fx-start, brawl.fx.entry-first-frame-nodes). Effects on node -2 follow the fighter's body points (claims
brawl.fx.body-points, brawl.fx.body-points-follow). Wario's bike and the Blue Falcon make their own effects on the prop's nodes
(`entry_prop_fx_step` in brawl_vfx.c; claims brawl.wario.entry-bike-fx, brawl.captain.entry-car-fx). The Tag Display command is run from
the other thread, so no P1 tag shows over an empty spot (claim brawl.entry.tag-display). Sounds match for all fighters
(claim brawl.entry.tick0-sound). The off-screen magnifier is off during the countdown. `tools/fxrec.sh -t 0-215 entry_<a>_<b>`
records an entrance's effects (scenarios `tests/brawl_fx/entry_*.txt`; frames `tests/brawl/misc_entry_*.txt`; nobody acts).

Ness's PK teleport hole opens beyond the stage's edge on his side, as in the game's frames (misc_entry_ness_sonic / sonic_ness,
the 2026-12-28 playtest's "black hole in the wrong spot" checked: same place both sides). Sonic's eyes in his entrance: the yellow-eyed
model is shown only under its If (claim brawl.model.changer-cond; it drew yellow rings round his pupils before).

R4-OLD checked the three Brawl notes again on the game's frames (tools/sidebyside.py, the game's camera): Olimar's ship matches the
game's pose at ticks 20, 40, 50 and 90 of misc_entry_pikmin_lucas (the difference image shows edges only), so no rotation is missing;
what differs in the app is our match camera at the start (`--own-camera`: ours is close on the first player where the game's frames
show the overview at those ticks), which changes how the ship is seen. Ness's hole is in the game's place on both sides; as the second
entrant (misc_entry_sonic_ness, port 1 from tick 89) ours makes it a tick late (the game requests it on its Entry's first tick, 89,
the trace's soEffectModuleImpl::req draws; brawlsim's --fx-out logs ours at 90; as port 0 it is on time) and its outer white ring
lasts about two ticks longer. Both left open (presentation; the lag may be the trace harness's spawn, not the app's). Sonic's eyes:
green in ours and the game's.

Known differences: Marth's and Ike's gold pillars and streak fans are fainter than the game's (divergence brawl.fx.entry-gold-columns);
the Poke Ball's purple shards and some smoke colours differ; Toon Link's smoke rises slowly (brawl.toonlink.entry-smoke-rise).

## SSB64

The Appear motions are `AObjEvent32` streams, parsed by `ssb64_clip_load_animjoint` (`ssb64_anim.c`: `gcParseDObjAnimJoint`'s
opcodes over each joint's stream into the figatree segment form; a DObj hidden at frame 0 is kept in `Clip.game_flags`). All 29 such
motions of the ROM are the Appear ones (2 per fighter, Captain Falcon 4, Ness 5), none loops. `ssb64_entry.c` runs Entry status 5,
the focus thread's schedule (variant drawn by `rng_gameplay`), the Appear statuses with the TransN physics, the entrance effect events
at the Appear's start, the flags (Poke Ball rays), the hidden model, and Ness's and Falcon's chains.

| Fighter | Draws |
|---|---|
| Mario, Luigi | Dokan pipe (collar rises, fighter hidden until 25, the pipe sinks after 75) |
| Fox | Arwing (R / L stream, burner glow), Fox hidden until 60 |
| Donkey Kong | barrel, breaks at 56 with a sparkle and BoxSmash planks, DK hidden until 60 |
| Samus | capsule (the entry point), hidden until 20 |
| Link | wave and beam, model parts swap, sword draw |
| Yoshi | egg, `EggBreak` at 60 |
| Kirby | the Warp Star (R / L by facing) |
| Pikachu, Jigglypuff | Poke Ball thrown, opens at 40, rays |
| Captain Falcon | the car, turned 180 degrees facing left |
| Ness | PK teleport: AppearStart 40, AppearWait 50 with colour animation and flames, AppearEnd 30 |

Kirby's arms (R4-OLD, sidebyside --game ssb64 entry_kirby_captain 340, 370 at 3x): the shape and place match the game's since
R2-OLD's vertex-cache fix; ours shades the arm a little darker and rounder. Meta Crystal: the draw order matches (claim
ssb64.stage.variant-heads); the background is not lighter on average (ours 3-6 % darker, lower contrast: its dark facets lighter, the
purple ones dimmer), and some crystal facets still take other colours than the game's (claims ssb64.gbi.texgen-origin,
ssb64.gbi.texgen-linear). The KO blast now has the player's colours (claim ssb64.fx.dead-explode-colour).

R5-SND-OLD: the screen flash is drawn now, the KO blast's white one and a hard hit's (claim `ssb64.fx.screen-flash`, on the
tick against rebirth_metal, items_bat and the new rebirth_4p_walkoff), and the blast's colours for ports 1-3 match the game's
(rebirth_4p_walkoff: Donkey Kong as port 2 and Samus as port 3 walk off Dream Land). Left: the blast's column runs one to two frames
ahead of the game's and its stars are brighter (divergence `ssb64.fx.dead-explode-onset`). Meta Crystal's rock under the stage is an
unlit draw (geometry mode 0x200405, texel x shade, no texgen, no lighting), so the texgen claims do not cover it: ours is about 30
levels brighter in its dark tones (rebirth_metal 760: the rock's top face 75/87/85 against the game's 45/51/58) while the bright
facets match, which points at the vertex colours or the texture rather than the light; the crystal under the right platform's
bottom facet is orange-gold in ours, tan in the game's frame at 760. Kirby (entry_kirby_captain 370 at 3x): his shaded side is darker
and the arm's fold darker in ours, where the game's has a light edge; fighters take the view's tuned light (models.c light_view,
0.72 diffuse and 0.42 ambient) in place of their lists' white light and ambient, so this is the shared fighter lighting, not
Kirby's model. Neither was changed.

Not done: the camera follow and zoom (`ssb64.entry.camera`), the altitude warning (`ssb64.entry.alt-warning`), Fox's glow size and the
car's hood (`ssb64.entry.presentation`), Master Hand's entrance. Focus variant 1 (the 15-tick step) never came out of the probe on any
stage. `SSB64Ext` holds `entry_pos`, `entry_start`, `entry_lr` and `entry_floor`.

## Smash 4 and Ultimate weapons

Smash 4's weapon folders that read as entrance props (`fighter/<f>/motion/<weapon>/`): `bluefalcon`, `shrine`, `dkbarrel`, `arwing`,
`warpstar`, `doseitable`, `dokan`, `mantle`, `kassar`, `monsterball`, `dolfin`, `transportation`, `gunship`, `wariobike`, `bigpacman`,
`dunban` / `riki`, `tico`, `waterdragon`. They are made from the entry script's `generate_weapon` calls (`kEntryArticles` in
sm4sh_match.c). Open: the fighter's visibility while a vehicle carries it, the weapons' sounds and effect scripts, the stagger between
ports (sm4sh.entry.stagger).

Ultimate's entrance weapons (`WEAPON_*_STATUS_KIND_ENTRY`): Blue Falcon, Element Diver, the Arwing, Joker's Doyle, Villager's house,
Pac-Man's big Pac-Man, Olimar's Dolfin, the condor, the Pokemon Trainer's ball and the Trainer, Rosalina's Luma, Shulk's three,
Zero Suit Samus's gunship, Trail's flower, Wario's bike, Inkling's squid. Each goes through the article machinery (`ult_article*.inc`,
`ult_entry_at(.., article = true)`) and needs its definition, its ENTRY status and the weapon agent's `game_entry*` script.

## Model loading

- **Brawl.** Fighters: `brawl_fighter_model_load`. Articles: `brawl_article_model_load(kind, group, costume)` loads Etc group `group`;
  special cases (items in `item/Itm*Brres.pac`, costume-file articles, Game & Watch's colour CLR0, the Pokemon Trainer, Kirby's hammer
  and stone, the flower) and the entrance props (group value 247, `brawl_entry_model_load`: the Entry file plus, for five fighters, an
  Etc group). A trap: `mesh_draw` with an empty part list draws every part, so a prop with every part hidden must skip the call.
- **Smash 4 and Ultimate.** One path: `sm4sh_entry_at` / `ult_entry_at(name, slot, article)` for fighters and every weapon or article.
  Ultimate's match LOADING also imports each fighter's article models, fetches its entrance articles' motion files ahead, reads
  the entrance motions (entry_r, entry_l, wait) and imports Nana with Popo (`ult_loading_body`), and a model whose motion is still
  being read is left out instead of drawn at rest at its owner's feet (claim ult.model.unposed-hidden). `SM_ULT_SLOW_LOAD_MS=N` makes
  every Ultimate import and motion fetch N ms slower, to see a slow load's frames on a fast machine (`tools/test_app_ult_entry_load.py`).
- **Melee.** Fighters `MeleeFighterEntry`, items `MeleeItemEntry`; the entrance stand goes through the effect path (`melee_vfx.c`).
- **SSB64.** Fighters `ssb64_model`, weapons one `WpEntry` path, effects their own `ssb64fx` path.

## Ultimate entrance effects (ULT-ENTRY-FX, 2026-12-28)

Compared with Eden frames of each entrance (headless, real renderer) after the 2026-12-28 playtest. The effect and sound requests already
matched the game's for all twelve fighters below (tools/ult_fxcmp.py, tools/ult_sndcmp.py); the differences were in the drawing or the props.

| Fighter | Was | Now |
|---|---|---|
| Dr. Mario | no pill stack | the stack (MARIOD_CAPSULEBLOCK, motion "entry") stands in front of him and clears from the top (ult.mariod.entry-capsuleblock) |
| Samus | the capsule's swirl and her figure lay on their side on the floor; two flat translucent slabs beside the tube | standing in the capsule (ult.vfx.plane-emitter-k6-standing); the slabs gone, the glass flare's uv and vertex alpha read (R3-ULT-FX, ult.eff.g3pr-wide-formats) |
| Meta Knight | the tornado stood ~45 frames past its kill | gone with the kill (ult.vfx.script-kill-placed); its ribbons still denser than the game's: the game's draw log has 8-9 tornado instances a tick over 17 .. 25, ours 10-14 (R5-ULT-FX; cause not found) |
| Ken | lit from the first frame | the game's grey silhouette at the start (ult.vfx.flash-depth-influence) |
| Hero | a solid blue dome over him; the swirl round his feet all but invisible | a soft glow from the floor (ult.vfx.mesh-alpha-red); the swirl drawn from its records (R3-ULT-FX, ult.vfx.brave-flying-models); on frames aligned to the trace (R5-ULT-FX, 30 .. 60) its swirl and ring are close to the game's (the glow at his feet a little dimmer at 30); the "fainter from 40" came from comparing frames about 15 ticks apart |
| Pit, Dark Pit | a wall of white boxes | faint yellow streaks (ult.vfx.sprite-ramp-mask); still dimmer than the game's; the feathers white with a blue rim as the game's (R5-ULT-FX, ult.vfx.combine-mix-linear) |
| Pikachu, Greninja | the Poke Ball burst a tick early; Pikachu's burst again over 47 .. 60 | both on the game's tick (ult.vfx.entry-request-late), once (R5-ULT-FX, ult.vfx.weapon-loop-handle-common) |
| Palutena | no doors; lit; the doorway light in front of her hair | the temple doors (PALUTENA_GATE), her dark silhouette in the light (ult.entry.props-gate-luma, ult.vfx.flash-depth-influence) |
| Banjo-Kazooie | the jigsaw piece see-through | solid (ult.vfx.model-alpha-one) |
| Rosalina | two Lumas | one (the companion body; ult.entry.props-gate-luma) |
| Cloud | "sound twice" | not a bug: the game's file gives two pairs of his four entrance sounds one recording each (ult.audio.cloud-appear-shared) |
| Inkling | the ink dome and splashes missing | the dome a solid orange shell that tears apart, as the game's (R3-ULT-FX, ult.vfx.dissolve-normal-map); narrower on screen than the game's |
| Dr. Mario (port 2) | "faces right" | not a bug: his facing matches the game's frames (R3-ULT-FX, Eden recording `fighters mariod mariod`) |
| Lucario | "the aura at his feet on the first frame" | not a bug now: the aura burst starts on the same tick and side as the game's (R3-ULT-FX, Eden frames 33-62); the hand flames before it are smaller than the game's |

## Player tags in the entrance and while KO'd

Every game: no P1 / P2 / CPU tag while a fighter is in its entrance (its game's split class ENTRY, or a staggered entrance not yet begun)
or KO'd (class DEAD: blast zone, star and screen KOs) until its respawn; Brawl's own tag-off flag as well (claim brawl.entry.tag-display).
One rule, `engine/frontend/playertag.c` `player_tag_shown`, used by the HUD; test `frontend_playertag` (all five games).
