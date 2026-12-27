# Entrances: what each game does at the match start, what ours does

Every game opens a match with an entrance: fighters appear one after another, some with a prop (a pipe, a vehicle, a barrel) and effects.
Status words: **drawn** = shown in the app and compared with frames of the game; **partial** = drawn with known differences;
**todo** = not done. Entrances are presentation plus a short Entry status; the props are drawn from the fighter's state and own no sim
entity (claim brawl.entry.prop), so traces that start at tick 0 are unaffected.

## What each game does

| Game | The start | Length | Ours |
|---|---|---|---|
| SSB64 | Entry status 5 (invisible), then a focus thread gives each fighter its `Appear` status in turn (22 / 15 ... ticks apart; variant 2 adds a 30-tick camera zoom). The Appear motion is an `AObjEvent32` stream on the fighter, with an entrance effect. | 120 ticks per fighter, then Wait | **done** (`ssb64_entry.c`, claim ssb64.entry.flow); the 16 `tests/ssb64/entry_*.txt` traces agree with the game's |
| Melee | Entry (322) invisible, EntryStart (323, 30 ticks: the fighter rises on a trophy stand), EntryEnd (324, 30 ticks), then Wait. No per-fighter prop. | 5 x (slot + 1) + 60 ticks | **done** (`melee_entry.c`, the stand drawn by `melee_vfx.c`; claim melee.entry.flow) |
| Brawl | Entry status 0x10E (EntryR / EntryL, 121 frames) for every fighter; the prop of `Fit<Name>Entry.pac` plays its own clip beside it; many fighters add effects from the Entry subaction's gfx thread; ports enter one after another (port 1 about 89 ticks after port 0). | 121 ticks, then Wait; GO at tick 211 | **done**, props below; stagger is divergence brawl.entry.stagger |
| Smash 4 | Entry 0x14F (`motion/bodyentry/main.pac`, 120 frames) plus an entrance **weapon** made by the fighter's entry script. | 120 ticks | status and motion done (claim sm4sh.entry.flow); 31 fighters' weapons are made with it (claim sm4sh.entry.weapons, `sm4sh_weapon_entry`) |
| Ultimate | DEMO, then ENTRY 0x1D9 (entry_r / entry_l, 120 frames) and, for some fighters, a `WEAPON_*_STATUS_KIND_ENTRY` weapon. | 120 ticks | status and motion done (claim ult.entry.flow); 24 props in live play (claim ult.entry.props, `ult_article_entry_defs.inc`), Captain Falcon's Blue Falcon (ult.captain.*), Inkling's squid (ult.inkling.squid-entry) |

## Brawl, per fighter

Entry files (`Fit<Name>Entry.pac`): type 3 child = textures, type 2 index 0 = the model (10 its shadow), type 4 index 0 / 1 = the
EntryL / EntryR clip BRRES (CHR0, with a VIS0 for the barrel). Fox, Falco, Captain Falcon, Peach and Wario keep the model in their Etc
file. Ours: `engine/games/brawl/brawl_entry.[ch]` (the table and what the fighter's state says), `brawl_entry_model_load` in
brawl_model.c, `brawl_draw_entry_props` in models.c.

**Rule** (claim brawl.entry.prop): EntryR is the right-hand fighter's clip (facing left); the prop's root is the fighter's place turned
by the facing the other way round from the fighter's own root. The app draws the start points as the game does (either side, claim
brawl.stage.spawn-order), so the clip follows the side each player starts on. Props end where their script says
(claim brawl.entry.prop-hide: Mario's pipe at 81, the barrel at 41, Wario's bike at 68).

| Fighter | The game's entrance | Ours |
|---|---|---|
| Mario, Luigi | green pipe, the fighter jumps out, the pipe sinks | drawn |
| Donkey Kong, Diddy Kong | barrel bursting into planks (VIS0 hides them from frame 41) | drawn |
| Samus | glass capsule she steps out of | drawn; its UV scroll (SRT0) not applied |
| Kirby | Warp Star crashing in (from the fighter's own side) | drawn |
| Fox, Falco | Arwing flying in, the fighter hops out | drawn; burner SRT0 not applied |
| Pikachu, Jigglypuff | Poke Ball thrown in, cyan rays (the effect model ef_common 25, claim brawl.fx.mball-model) | drawn; rings unwarped (brawl.fx.mball-ring-warp) |
| Captain Falcon | Blue Falcon drives in, he jumps off | drawn; burner glow missing |
| Peach | parasol and her descent with hearts | drawn |
| Ice Climbers | the condor carries and drops both | drawn |
| Wario | his bike, with exhaust, wheel dust and a burst (claim brawl.wario.entry-bike-fx) | drawn |
| Olimar | the Hocotate ship | drawn |
| Lucas, King Dedede, Wolf | table, shrine carried by Waddle Dees, Wolfen | drawn (turned props like the bike) |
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
- **Melee.** Fighters `MeleeFighterEntry`, items `MeleeItemEntry`; the entrance stand goes through the effect path (`melee_vfx.c`).
- **SSB64.** Fighters `ssb64_model`, weapons one `WpEntry` path, effects their own `ssb64fx` path.
