# Ultimate stage forms: Battlefield and Omega

Every stage in Super Smash Bros. Ultimate can be played in its own scenery as a Battlefield form (three platforms) or an Omega
form (the flat main platform). PB-U-FORMS (2026-11-29) surveyed what the archive holds for them, built the collision and the
scenery for the 14 legal stages' forms, and checked nine of them against Eden recordings. Claims: `ult.stage.form-folders`,
`-battle`, `-end`, `-models`, `-ids` in `claims.toml`. Test: `ultimate_stage_forms` (every form's collision), the nine
`forms_*` scenarios of `tools/suite.sh` (`tests/ultimate/forms/`, expected traces in `build-sim/ultimate/forms/`).

## 1. What the archive has (13.0.2, the user's data.arc)

138 stage folders (listing by `ultx names` / `ultx find` against the label list; a script over the archive, not in the repo).

| Folder | Count | Holds |
|---|---|---|
| `stage/<id>/normal` | 137 (all but `common`) | the normal form: collision (`*.lvd`, one per phase for a stage with several), model sets, render (light, shpc probes, cube), lut, stdat/stprm |
| `stage/<id>/battle` | 112 | **the scenery of both forms**: backdrop sets, `main_ring_set`, `floating_plate_set`, its own render folder, one LVD named as the stage's normal one |
| `stage/<id>/end` | 0 | (the game's StageID enum has `end_<id>` for the Omega form of each stage and `battle_<id>` for the Battlefield form, but the archive has no end folder) |
| `stage/common/shared` | 1 | `battle_common.lvd`, `end_common.lvd`, `end_l_common.lvd`, `stageparam_commonbattle/commonend/default.stprm`, `groundconfig.prc`, `collisionattribute.prc`, ... |

- 104 of the 112 battle folders have a `main_ring_set` and 110 a `floating_plate_set` (the platforms); the Omega form draws the
  battle folder without the platforms. Stages with their own extras keep them in the battle folder (`wario_gamer`'s `end_*_loop_set`,
  `pickel_world`'s `ring_endbattle_set`, `ring_end_l_set`, `ink_end_l_set`).
- The battle folder's `render/` has `b_chara*.shpcanim` (the fighters' ambient probes in the Battlefield form) and
  `e_chara*.shpcanim` (Omega form): 111 of the 112 have both (the lighting is a form's own; the light sets `light/light0N.nuanmb`
  are the normal form's names, with fewer of them where the form has one phase: Lylat Cruise's battle folder has only `light03`).
- Stages with no battle folder are their own Battlefield form or have none: Battlefield, Small Battlefield and Battlefield L (their
  normal LVD is the form), Final Destination (`end`; its Omega form is itself), the boss, result and menu stages.
- Music: `ui_stage_db` has one row per stage (`bgm_set_id`, `stage_place_id`): a form has no row of its own, so it plays its stage's.
  Stage ambience (`se_stage_*` banks) is the stage's too.

## 2. Collision rule per kind

| Form | Collision, spawns, zones, camera |
|---|---|
| Battlefield form (`<id>:battle`) | the battle folder's LVD (`stage/<folder>/battle/param/<the stage's normal LVD name>`). For 99 of the 112 stages that file has `battle_common.lvd`'s layout: platforms y 24.119 / 47.189 / 24.119 over the main body (floor y 0.000259508, x -79.9856 .. 79.9893, 5-wide ledge pieces), 8 spawns (the platforms, the middle, +-30, +-60), 8 respawns at y 70 / 98, blast -240 / 240 / 192 / -140, camera -170 / 170 / 130 / -80. `buddy_spiral`, `tantan_spring`, `xeno_alst` have Battlefield's own copy (left platform 0.211 further left); `demon_dojo`, `kirby_cave`, `kirby_fountain`, `mario_castle64`, `mario_galaxy`, `pickel_world`, `spla_parking`, `trail_castle`, `zelda_train` the same platforms over a body of 14 .. 26 segments; `poke_kalos` differs in materials only. |
| Omega form (`<id>:end`) | `battle_common.lvd`'s main body (the object with the two ledges, no platform) under `end_common.lvd`'s 8 spawns (+-36, +-70, +-50, +-20 on y 0), 8 respawns (y 75 / 97.5), blast -240 / 240 / 180 / -140 (the bottom is where Mario is KO'd) and camera -180 / 180 / 130 / -60. Final Destination's own build (claim `ult.stage.fd-floor`), the same for every stage. `end_l_common.lvd` (large: spawns to +-105, blast +-280, camera +-220) goes with `pickel_world_end_l_00.lvd`'s 240-wide floor, Steve's world only. |
| Final Destination `:battle` | `battle_common.lvd` whole (no battle folder). |
| Battlefield `:end`, Small Battlefield `:end` | the Omega build. (Small Battlefield's own form has two platforms at one level and a 180 blast top; it keeps them in `battlefield_s`.) |

No form has a hazard, a moving collision or a phase change: a bone-bound collision stays at its rest pose (`ult_stage_dyn_build` is
not run). A form's backdrop pieces that animate in the game are drawn at their rest frame (presentation).

Engine: `ult_stage_form` / `ult_stage_form_lvd` (`ult_stage.c`), the two builds in `ult_match_set_stage` (`ult_match.c`:
`load_omega` is Final Destination's former `load_fd`). A stage id takes the suffix `:battle` / `:end` or the game's spelling
`battle_<folder>` / `end_<folder>`.

## 3. Scenery

`kForms` in `ult_model.c`: a form's set list replaces the stage's (the masks that index it too) and everything else (light file,
bake fits, probe point) is the stage's own; the probes are `b_` / `e_` + the stage's. The sets per stage are chosen by name and by
look: the battle folder's backdrop sets (the sky, the town, the stage's windows), `main_ring_set`, in the Battlefield form
`floating_plate_set` (+ a stage's platform glow); the props and the phase sets (guests, taxis, Pokemon, Whispy's blows) are not drawn.
Contact sheets of all 25 new forms: see section 5.

## 4. The forms the app offers

`match_ult_stage` 13 .. 37 (assetcache.c), after the 13 stages: `fd:battle`, `battlefield:end`, `battlefield_s:end`, then
`smashville`, `yoshis_story`, `kalos`, `ps2`, `town`, `ps1`, `unova`, `greens`, `norfair`, `dreamland`, `lylat` each `:battle` and
`:end`. (Lylat Cruise's normal form came later as id 46 (PB-U-STGBX); the forms of the twelve stages added after these are
ids 51 .. 74, section 8.) `--stage smashville:battle` / `--stage "SMASHVILLE OMEGA"`, the stage select lists them
(labels `... BF` and `... OMEGA`), the picks id is `<folder>:battle` / `<folder>:end`. `MatchKey.stage` is the index, so the form is in
every asset key, replay and netplay assets hash. The netplay content summary's stage bits were 64 wide for the 38 stages
(`SMCS` v2); v3 carries a counted bitmap per game (`fsession.c`, up to `SESSION_MAX_STAGES`).

## 5. Checks

Collision, against Eden (headless, an isolated slot, dummy audio; `probes/switch/run_probe.py --headless`; StageID `battle_<folder>`
/ `end_<folder>` with the resource path `stage/<folder>/battle` in the melee settings: see the note below):

| Scenario (`tests/ultimate/forms/`) | Script | Ticks | Differing |
|---|---|---|---|
| `smashville_battle`, `greens_battle`, `kalos_battle` | `platforms_pass_mario` (spawn on the right platform, both platforms' heights, a drop through, a hop back up, the main floor) | 700 each | 0 |
| `smashville_end`, `greens_end`, `kalos_end` | `ledge_grab` (spawn +-36, the floor's right edge, a ledge catch and hang) | 600 each | 0 |
| `smashville_end_rebirth`, `greens_end_rebirth`, `kalos_end_rebirth` | `rebirth` (the dash off the edge, the KO at the bottom blast zone, the respawn point and platform) | 960 each | 0 |

Every field of every tick equals the game's (the pose included). What the recordings cannot give: the camera zone (read from the
LVD, as for every stage), the top and side blast zones (the bottom is where the KO happens; the zones are the LVD's), a form's
scenery (compared by eye: headless screenshots only).

Probe note: `+0x458` (the melee settings' resource path hash) decides which folder the game loads. With `stage/<folder>/normal` the
game loads the normal form's collision whatever the StageID says (the first recordings, discarded, showed Green Greens' platforms at
26.26, Kalos' at 35.01 and Smashville's floor at 0.10999). Both forms take the battle folder's path (there is no end folder);
the form (platforms or not) comes from the StageID.

Screenshots (headless `--screenshot`, Mario and Fox, tick 300): `$SM_CACHE_DIR/pbuforms/forms/*.png` (the cache drive) and the contact sheets
`sheet_a.jpg` .. `sheet_d.jpg` there.

## 6. What is left

- Unique collision shapes: nine stages' Battlefield forms have their own body (`demon_dojo`, `kirby_cave`, `kirby_fountain`,
  `mario_castle64`, `mario_galaxy`, `pickel_world`, `spla_parking`, `trail_castle`, `zelda_train`): the loader already builds any
  battle LVD. Two of them (`mario_castle64`, `kirby_fountain`) are in the app since PB-U-FORMS2 (section 8); the other seven stages
  are not offered. Steve's world has its own Omega bodies, large and small.
- The large Omega (`end_l_common`): which stages use it is not known (only `pickel_world` names it).
- Scenery: the sets are chosen by look; the stages' bake fits were fitted on the normal form's materials. The sky islands, birds,
  day / night cycles and the other animated pieces of a form are not drawn (as in the normal form). Lylat Cruise's forms are
  checked against its normal form since PB-U-FORMS2 (section 8): the same space backdrop, the ring and plates standing still.
- Camera and the top / side blast zones are not compared to the game.
- Stage audio: a form plays its stage's music and ambience; the game's own handling (a form's music pick) was not recorded.

## 7. Survey table

Per stage folder in the archive: forms, the battle LVD(s), the battle form's collision against `battle_common.lvd`, the number of
battle-folder model sets (without `transition_temporary`), and the fighter probes' count in the battle render folder. "(normal)"
rows have no battle folder: their normal LVD(s) and its shape are shown.

| Stage folder | Forms | LVD | Collision | Battle sets | Probes |
|---|---|---|---|---|---|
| 75m | normal+battle | xdonkey_00.lvd | battle_common | 5 | b_chara 1 / e_chara 1 |
| animal_city | normal+battle | village2_00.lvd | battle_common | 22 | b_chara 5 / e_chara 5 |
| animal_island | normal+battle | island_00.lvd | battle_common | 3 | b_chara 1 / e_chara 1 |
| animal_village | normal+battle | xvillage00.lvd | battle_common | 19 | b_chara 4 / e_chara 4 |
| balloonfight | normal+battle | balloonfight_00.lvd | battle_common | 3 | b_chara 1 / e_chara 1 |
| battlefield | normal | battlefield_00.lvd (normal) | own: 4 coll, 13 seg | - | - |
| battlefield_l | normal | battlefield_l_00.lvd (normal) | own: 7 coll, 16 seg | - | - |
| battlefield_s | normal | battlefield_s_00.lvd (normal) | own: 3 coll, 12 seg | - | - |
| bayo_clock | normal+battle | umbra_f00.lvd | battle_common | 19 | b_chara 1 / e_chara 1 |
| bonusgame | normal | bonus_game_00.lvd, bonus_game_01.lvd ... (normal) | own: 0 coll, 0 seg | - | - |
| bossstage_dracula | normal | bossstage_dracula00.lvd (normal) | own: 1 coll, 3 seg | - | - |
| bossstage_final1 | normal | bossstage_final1_00.lvd (normal) | own: 1 coll, 10 seg | - | - |
| bossstage_final2 | normal | bossstage_final2_00.lvd (normal) | own: 1 coll, 10 seg | - | - |
| bossstage_final3 | normal | bossstage_final3_00.lvd (normal) | own: 5 coll, 14 seg | - | - |
| bossstage_galleom | normal | bossstage_galleom00.lvd (normal) | own: 1 coll, 3 seg | - | - |
| bossstage_ganonboss | normal | bossstage_ganonboss00.lvd (normal) | own: 1 coll, 3 seg | - | - |
| bossstage_marx | normal | bossstage_marx00.lvd (normal) | own: 1 coll, 3 seg | - | - |
| bossstage_rathalos | normal | bossstage_rathalos00.lvd (normal) | own: 1 coll, 5 seg | - | - |
| brave_altar | normal+battle | brave_altar_00.lvd | battle_common | 39 | b_chara 0 / e_chara 0 |
| buddy_spiral | normal+battle | buddy_spiral_00.lvd | battle_common (same collisions, other attributes) | 22 | b_chara 8 / e_chara 8 |
| campaignmap | normal | blank_00.lvd (normal) | own: 0 coll, 0 seg | - | - |
| demon_dojo | normal+battle | demon_dojo_00.lvd | own: 4 coll, 23 seg | 7 | b_chara 1 / e_chara 1 |
| dk_jungle | normal+battle | 64jungle_00.lvd | battle_common | 4 | b_chara 1 / e_chara 1 |
| dk_lodge | normal+battle | dxgarden_00.lvd | battle_common | 11 | b_chara 1 / e_chara 1 |
| dk_waterfall | normal+battle | dk_waterfall_00.lvd | battle_common | 7 | b_chara 1 / e_chara 1 |
| dolly_stadium | normal+battle | dolly_stadium_00.lvd | battle_common | 31 | b_chara 1 / e_chara 1 |
| dracula_castle | normal+battle | dracula_castle_00.lvd | battle_common | 6 | b_chara 1 / e_chara 1 |
| duckhunt | normal+battle | duckhunt_00.lvd | battle_common | 6 | b_chara 1 / e_chara 1 |
| end | normal | end_00.lvd (normal) | own: 4 coll, 4 seg | - | - |
| fe_arena | normal+battle | colloseum_00.lvd | battle_common | 4 | b_chara 1 / e_chara 1 |
| fe_colloseum | normal+battle | fe_colloseum_00.lvd | battle_common | 5 | b_chara 1 / e_chara 1 |
| fe_shrine | normal+battle | fe_shrine_00.lvd | battle_common | 6 | b_chara 1 / e_chara 1 |
| fe_siege | normal+battle | xemblem00.lvd | battle_common | 6 | b_chara 1 / e_chara 1 |
| ff_cave | normal+battle | ff_cave_00.lvd | battle_common | 35 | b_chara 1 / e_chara 1 |
| ff_midgar | normal+battle | midgar_f00.lvd | battle_common | 5 | b_chara 1 / e_chara 1 |
| flatzonex | normal+battle | gw3_00.lvd | battle_common | 4 | b_chara 1 / e_chara 1 |
| fox_corneria | normal+battle | dxcormeia_00.lvd | battle_common | 4 | b_chara 1 / e_chara 1 |
| fox_lylatcruise | normal+battle | xstarfox_00.lvd | battle_common | 6 | b_chara 1 / e_chara 1 |
| fox_venom | normal+battle | fox_venom_00.lvd | battle_common | 8 | b_chara 1 / e_chara 1 |
| fzero_bigblue | normal+battle | fzero_bigblue_00.lvd | battle_common | 36 | b_chara 1 / e_chara 1 |
| fzero_mutecity3ds | normal+battle | fzerosfc_00.lvd | battle_common | 5 | b_chara 1 / e_chara 1 |
| fzero_porttown | normal+battle | xfzero_00.lvd | battle_common | 6 | b_chara 1 / e_chara 1 |
| homeruncontest | normal | homerun_f_00.lvd (normal) | own: 2 coll, 14 seg | - | - |
| icarus_angeland | normal+battle | angeland_00.lvd | battle_common | 14 | b_chara 1 / e_chara 1 |
| icarus_skyworld | normal+battle | xpalutena_00.lvd | battle_common | 5 | b_chara 1 / e_chara 1 |
| icarus_uprising | normal+battle | uprising_00.lvd | battle_common | 5 | b_chara 1 / e_chara 1 |
| ice_top | normal+battle | xice_00.lvd | battle_common | 3 | b_chara 1 / e_chara 1 |
| jack_mementoes | normal+battle | jack_mementoes_00.lvd | battle_common | 33 | b_chara 3 / e_chara 3 |
| kart_circuitfor | normal+battle | mariokart_00.lvd | battle_common | 24 | b_chara 1 / e_chara 1 |
| kart_circuitx | normal+battle | xkart_00.lvd | battle_common | 17 | b_chara 1 / e_chara 1 |
| kirby_cave | normal+battle | cave_00.lvd | own: 4 coll, 14 seg | 5 | b_chara 1 / e_chara 1 |
| kirby_fountain | normal+battle | kirby_fountain_00.lvd | own: 4 coll, 15 seg | 8 | b_chara 1 / e_chara 1 |
| kirby_gameboy | normal+battle | pupupulamd_00.lvd | battle_common | 3 | b_chara 1 / e_chara 1 |
| kirby_greens | normal+battle | kirby_greens_00.lvd | battle_common | 6 | b_chara 1 / e_chara 1 |
| kirby_halberd | normal+battle | xhalberd_00.lvd | battle_common | 4 | b_chara 1 / e_chara 1 |
| kirby_pupupu64 | normal+battle | pupupuland64_f00.lvd | battle_common | 10 | b_chara 1 / e_chara 1 |
| luigimansion | normal+battle | xmansion_00.lvd | battle_common | 3 | b_chara 1 / e_chara 1 |
| mario_3dland | normal+battle | 3dland_00.lvd | battle_common | 4 | b_chara 1 / e_chara 1 |
| mario_castle64 | normal+battle | peachcastle64_f00.lvd | own: 4 coll, 15 seg | 3 | b_chara 1 / e_chara 1 |
| mario_castledx | normal+battle | mario_castledx_00.lvd | battle_common | 3 | b_chara 1 / e_chara 1 |
| mario_dolpic | normal+battle | xdolpic_00.lvd | battle_common | 11 | b_chara 1 / e_chara 1 |
| mario_galaxy | normal+battle | galaxy_00.lvd | own: 4 coll, 17 seg | 16 | b_chara 1 / e_chara 1 |
| mario_maker | normal+battle | mariomaker_00.lvd | battle_common | 39 | b_chara 4 / e_chara 4 |
| mario_newbros2 | normal+battle | newmario2_00.lvd | battle_common | 3 | b_chara 1 / e_chara 1 |
| mario_odyssey | normal+battle | mario_odyssey_00.lvd | battle_common | 7 | b_chara 1 / e_chara 1 |
| mario_paper | normal+battle | paper_00.lvd | battle_common | 4 | b_chara 1 / e_chara 1 |
| mario_past64 | normal+battle | mario_past64_00.lvd | battle_common | 3 | b_chara 1 / e_chara 1 |
| mario_pastusa | normal+battle | mario_pastusa_00.lvd | battle_common | 4 | b_chara 1 / e_chara 1 |
| mario_pastx | normal+battle | xmariopast_00.lvd | battle_common | 4 | b_chara 1 / e_chara 1 |
| mario_rainbow | normal+battle | mario_rainbow_00.lvd | battle_common | 4 | b_chara 1 / e_chara 1 |
| mario_uworld | normal+battle | mariou_00.lvd | battle_common | 7 | b_chara 1 / e_chara 1 |
| mariobros | normal+battle | mariobros_00.lvd | battle_common | 3 | b_chara 1 / e_chara 1 |
| metroid_kraid | normal+battle | metroid_kraid_00.lvd | battle_common | 3 | b_chara 1 / e_chara 1 |
| metroid_norfair | normal+battle | xnorfair_00.lvd | battle_common | 6 | b_chara 1 / e_chara 1 |
| metroid_orpheon | normal+battle | metroid_orpheon_00.lvd | battle_common | 4 | b_chara 1 / e_chara 1 |
| metroid_zebesdx | normal+battle | dxzebes_00.lvd | battle_common | 5 | b_chara 1 / e_chara 1 |
| mg_shadowmoses | normal+battle | mg_shadowmoses_00.lvd | battle_common | 11 | b_chara 1 / e_chara 1 |
| mother_fourside | normal+battle | mother_fourside_00.lvd | battle_common | 6 | b_chara 1 / e_chara 1 |
| mother_magicant | normal+battle | magicant_00.lvd | battle_common | 12 | b_chara 1 / e_chara 1 |
| mother_newpork | normal+battle | mother_newpork_00.lvd | battle_common | 4 | b_chara 1 / e_chara 1 |
| mother_onett | normal+battle | dxonett_00.lvd | battle_common | 10 | b_chara 1 / e_chara 1 |
| nintendogs | normal+battle | nintendogs_00.lvd | battle_common | 23 | b_chara 1 / e_chara 1 |
| pac_land | normal+battle | pacland_00.lvd | battle_common | 4 | b_chara 1 / e_chara 1 |
| photostage | normal | photostage.lvd (normal) | own: 2 coll, 4 seg | - | - |
| pickel_world | normal+battle | pickel_world_battle_00.lvd, pickel_world_end_00.lvd, pickel_world_end_l_00.lvd | own: 4 coll, 26 seg; own: 1 coll, 23 seg; own: 1 coll, 31 seg | 22 | b_chara 1 / e_chara 1 |
| pictochat2 | normal+battle | pictchat_00.lvd | battle_common | 6 | b_chara 1 / e_chara 1 |
| pikmin_garden | normal+battle | pikminu_00.lvd | battle_common | 8 | b_chara 1 / e_chara 1 |
| pikmin_planet | normal+battle | xpikmin_00.lvd | battle_common | 5 | b_chara 1 / e_chara 1 |
| pilotwings | normal+battle | pilotwings_00.lvd | battle_common | 5 | b_chara 1 / e_chara 1 |
| plankton | normal+battle | plankton_00.lvd | battle_common | 3 | b_chara 1 / e_chara 1 |
| poke_kalos | normal+battle | kalos_00.lvd | battle_common (same collisions, other attributes) | 4 | b_chara 1 / e_chara 1 |
| poke_stadium | normal+battle | poke_stadium_00.lvd | battle_common | 5 | b_chara 1 / e_chara 1 |
| poke_stadium2 | normal+battle | xstadium_00.lvd | battle_common | 8 | b_chara 1 / e_chara 1 |
| poke_tengam | normal+battle | poke_tengam_00.lvd | battle_common | 4 | b_chara 1 / e_chara 1 |
| poke_tower | normal+battle | prism_00.lvd | battle_common | 10 | b_chara 1 / e_chara 1 |
| poke_unova | normal+battle | plasma_00.lvd | battle_common | 5 | b_chara 1 / e_chara 1 |
| poke_yamabuki | normal+battle | poke_yamabuki_00.lvd | battle_common | 4 | b_chara 1 / e_chara 1 |
| punchoutsb | normal+battle | punchout_00.lvd | battle_common | 23 | b_chara 1 / e_chara 1 |
| punchoutw | normal+battle | punchout_00.lvd | battle_common | 23 | b_chara 1 / e_chara 1 |
| resultstage | normal | blank_00.lvd (normal) | own: 1 coll, 1 seg | - | - |
| resultstage_edge | normal | blank_00.lvd (normal) | own: 1 coll, 1 seg | - | - |
| resultstage_jack | normal | blank_00.lvd (normal) | own: 1 coll, 1 seg | - | - |
| rock_wily | normal+battle | wily_00.lvd | battle_common | 11 | b_chara 1 / e_chara 1 |
| settingstage | normal | settingstage.lvd (normal) | own: 2 coll, 4 seg | - | - |
| sf_suzaku | normal+battle | streetfighter_f00.lvd | battle_common | 6 | b_chara 1 / e_chara 1 |
| shamfight | normal | battlefield_00.lvd (normal) | own: 4 coll, 13 seg | - | - |
| sonic_greenhill | normal+battle | xgreenhill_00.lvd | battle_common | 11 | b_chara 1 / e_chara 1 |
| sonic_windyhill | normal+battle | windyhill_00.lvd | battle_common | 11 | b_chara 1 / e_chara 1 |
| sp_edit | normal | level_00.lvd, level_01.lvd ... (normal) | own: 0 coll, 0 seg | - | - |
| spiritsroulette | normal | spiritsroulette.lvd (normal) | own: 1 coll, 1 seg | - | - |
| spla_parking | normal+battle | spla_parking.lvd | own: 4 coll, 17 seg | 38 | b_chara 2 / e_chara 2 |
| staffroll | normal | dummy.lvd (normal) | own: 0 coll, 0 seg | - | - |
| streetpass | normal+battle | steetpass_00.lvd | battle_common | 6 | b_chara 1 / e_chara 1 |
| tantan_spring | normal+battle | tantan_spring_00.lvd | battle_common (same collisions, other attributes) | 24 | b_chara 1 / e_chara 1 |
| tomodachi | normal+battle | tomodachi_00.lvd | battle_common | 4 | b_chara 1 / e_chara 1 |
| trail_castle | normal+battle | trail_castle_00.lvd | own: 4 coll, 17 seg | 63 | b_chara 8 / e_chara 8 |
| training | normal | blank_00.lvd (normal) | own: 6 coll, 22 seg | - | - |
| wario_gamer | normal+battle | gamer_00.lvd | battle_common | 6 | b_chara 1 / e_chara 1 |
| wario_madein | normal+battle | xmadein_00.lvd | battle_common | 3 | b_chara 1 / e_chara 1 |
| wiifit | normal+battle | wiifit00.lvd | battle_common | 8 | b_chara 1 / e_chara 1 |
| wreckingcrew | normal+battle | wrecking_00.lvd | battle_common | 3 | b_chara 1 / e_chara 1 |
| wufuisland | normal+battle | wufu_00.lvd | battle_common | 9 | b_chara 1 / e_chara 1 |
| xeno_alst | normal+battle | xeno_alst_00.lvd | battle_common (same collisions, other attributes) | 20 | b_chara 1 / e_chara 1 |
| xeno_gaur | normal+battle | xenoblade_00.lvd | battle_common | 12 | b_chara 1 / e_chara 1 |
| yoshi_cartboard | normal+battle | yoshi_cartboard_00.lvd | battle_common | 4 | b_chara 1 / e_chara 1 |
| yoshi_island | normal+battle | xcrayon_00.lvd | battle_common | 4 | b_chara 8 / e_chara 8 |
| yoshi_story | normal+battle | yoshi_story_00.lvd | battle_common | 9 | b_chara 1 / e_chara 1 |
| yoshi_yoster | normal+battle | dxyorster_00.lvd | battle_common | 6 | b_chara 1 / e_chara 1 |
| zelda_gerudo | normal+battle | gerudo_00.lvd | battle_common | 4 | b_chara 1 / e_chara 1 |
| zelda_greatbay | normal+battle | zelda_greatbay_00.lvd | battle_common | 9 | b_chara 1 / e_chara 1 |
| zelda_hyrule | normal+battle | hyrule64_f00.lvd | battle_common | 3 | b_chara 1 / e_chara 1 |
| zelda_oldin | normal+battle | xoldin_00.lvd | battle_common | 4 | b_chara 1 / e_chara 1 |
| zelda_pirates | normal+battle | xpirates_f_00.lvd | battle_common | 9 | b_chara 1 / e_chara 1 |
| zelda_skyward | normal+battle | skyward00.lvd | battle_common | 10 | b_chara 1 / e_chara 1 |
| zelda_temple | normal+battle | zelda_temple_00.lvd | battle_common | 7 | b_chara 1 / e_chara 1 |
| zelda_tower | normal+battle | zelda_tower.lvd | battle_common | 6 | b_chara 1 / e_chara 1 |
| zelda_train | normal+battle | train00.lvd | own: 4 coll, 15 seg | 5 | b_chara 1 / e_chara 1 |

## 8. The forms of the stages added later (PB-U-FORMS2, 2026-11-29)

The twelve stages PB-U-STG64 and PB-U-STGBX added (`castle64`, `jungle64`, `hyrule64`, `happytree`, `saffron`, `mk64`, `fountain`,
`kongofalls`, `yoshis_island`, `warioware`, `flatzonex`, `boxing`; Lylat Cruise already had its forms) got theirs by the same rules
as sections 2 and 3. The loader needed no change (it builds any stage's battle LVD; `ultimate_stage_forms` already iterated every
`kUltLegalStages` entry); the work is the survey, the scenery rows and the app's ids. Claims `ult.stage.form-battle2`,
`ult.stage.form-models2`, `ult.stage.form-ids2`.

Survey (battle folders of the 12 and Lylat Cruise; the sets by `ultx find` of every `model.numdlb` against the label list):

| Stage | Folder | Battle LVD | Collision | Battle sets (without `transition_temporary`) |
|---|---|---|---|---|
| `castle64` | mario_castle64 | peachcastle64_f00 | own body, 2 more floor segments (143 lines, 37 floor) | stc_bg, main_ring, floating_plate |
| `jungle64` | dk_jungle | 64jungle_00 | battle_common | background, main_ring, main_ring_plant, floating_plate |
| `hyrule64` | zelda_hyrule | hyrule64_f00 | battle_common | stc_bg, main_ring, floating_plate |
| `happytree` | yoshi_story | yoshi_story_00 | battle_common | hrc_grdoldyoshibg, main_ring, main_ring_sub, floating_plate, ahodori and heyho a-d (props) |
| `saffron` | poke_yamabuki | poke_yamabuki_00 | battle_common | skydome, bg_middle, main_ring, floating_plate |
| `mk64` | mario_past64 | mario_past64_00 | battle_common | bg, main_ring, floating_plate |
| `fountain` | kirby_fountain | kirby_fountain_00 | own body, 2 more floor segments (143 lines, 37 floor) | sky_all, bg1, main_ring (+ glowing_ring, waterfall_all, waterfall_upper, object_only_water), floating_plate |
| `kongofalls` | dk_waterfall | dk_waterfall_00 | battle_common | sky, bg, main_ring, river, rivera, splash_near, floating_plate |
| `yoshis_island` | yoshi_island | xcrayon_00 | battle_common | s63_sky, s63_bg, main_ring, floating_plate (render: the eight seasons' b_chara / e_chara) |
| `warioware` | wario_madein | xmadein_00 | battle_common | stgmadein00e, main_ring, floating_plate |
| `flatzonex` | flatzonex | gw3_00 | battle_common | background, background_screen, main_ring, floating_plate |
| `boxing` | punchoutsb | punchout_00 | battle_common | 21 sets: stc_c01_bg, stc_bg_crowd (+ the crowd's texture-animated rows, the lasers, spotlights, the light boards, the audience screens), main_ring, bottom_ring, floating_plate |

Every battle folder has `b_chara.shpcanim` / `e_chara.shpcanim` (Yoshi's Island: one per season), one `light00.nuanmb` (`light_00` on
Boxing Ring, `light03` on Lylat Cruise) and a `stage.shpcanim`. The two own bodies keep the shared floor's extent
(-79.986 .. 79.989), ledges, platforms (24.119 / 47.189 / 24.119), spawns and zones; they split the main floor into two more pieces
(`ultimate_stage_forms` asserts 143 lines / 37 floor lines for those two, 141 / 35 for the rest, 140 for Small Battlefield).

Scenery (`kForms`, `ult_model.c`): the backdrop sets, `main_ring_set` and `floating_plate_set` by name and by look; the props
(Shy Guys and birds on the Happy Tree, the splash, the spotlights, the lasers and the crowd's texture rows, which drew over the
ring when tried) are left out. Lylat Cruise's forms were compared with its normal form: the same space backdrop, with the ring
and plates standing still where the normal form's ship tilts.

Ids (`match_ult_stage` 51 .. 74, appended after Lylat Cruise's normal form and the Brawl / Smash 4 stages; no existing id moves):
`castle64:battle` 51, `:end` 52, `jungle64` 53 / 54, `hyrule64` 55 / 56, `happytree` 57 / 58, `saffron` 59 / 60, `mk64` 61 / 62,
`fountain` 63 / 64, `kongofalls` 65 / 66, `yoshis_island` 67 / 68, `warioware` 69 / 70, `flatzonex` 71 / 72, `boxing` 73 / 74.
`MATCH_ULT_STAGES` 75. Labels `PEACH CASTLE BF` / `... OMEGA` and so on; the picks id is `<folder>:battle` / `:end`
(`yoshi_story:battle` for Happy Tree). `--stage castle64:battle` works with `--no-picks`; the plain `--stage lylat` matches no
stage (the label is `LYLAT CRUISE`, the id `fox_lylatcruise`), the forms by their id (`lylat:battle`) do.

Checks against Eden (headless, dummy audio, the PB-U-FORMS method of section 5; every field of every tick, hurtboxes included):

| Scenario (`tests/ultimate/forms/`) | Script | Ticks | Differing |
|---|---|---|---|
| `castle64_battle`, `fountain_battle` (the own bodies), `kongofalls_battle`, `yoshis_island_battle` | `platforms_pass_mario` | 700 each | 0 |
| `boxing_end` | `ledge_grab` | 600 | 0 |
| `flatzonex_end` | `ledge_grab` | 600 | 0 without hurtboxes; hurtbox z differs, below |
| `jungle64_end_rebirth`, `warioware_end_rebirth` | `rebirth` (the KO at the bottom blast zone, the respawn) | 960 each | 0 |

Flat Zone X: from tick 124 the game flattens the fighters in z (hurtbox z about 1/14 of ours: Mario's 0.633 is 0.0443 in the game;
x and y equal, every other field equal). The stage's code does it (the normal form too); it is not modelled and is no hit-detection
input. Recorded as divergence `ult.stage.flatzonex-squash`; the scenario ignores `hurtboxes.*`.

Screenshots (headless, Mario and Fox, tick 300) and the contact sheets `sheet_1.jpg` .. `sheet_5.jpg` (rows: the Battlefield form |
the Omega form; Lylat Cruise: its normal form first): `$SM_CACHE_DIR/pbuforms2/forms/` (the cache drive).

Left: the other seven stages with their own Battlefield body (`demon_dojo`, `kirby_cave`, `mario_galaxy`, `pickel_world`,
`spla_parking`, `trail_castle`, `zelda_train`) are not in the app; Flat Zone X's squash; the camera and top / side blast zones of the
new forms are read from the LVDs (not in the traces); Flat Zone X's other scenes (`gw3_01` .. `04`) have no form of their own.
