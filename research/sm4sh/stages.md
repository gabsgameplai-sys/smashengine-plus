# Smash 4 stages

## stage_forms: the Omega forms

*Surveyed 2026-11-29 (PB-S4-OMEGA) from the user's 1.1.7 + DLC image with `sm4shtool stage end/<Name>`, `sm4shtool ls stage/end` and
the stage select's own listing. Claims `sm4sh.stage.omega-*`; the test `sm4sh_omega` (engine/games/sm4sh/tests/omega.c) holds
the numbers below as a table and fails on a missing, extra or changed form.*

**What the data holds.**
- `stage/end/` has 55 folders, one per stage, and each is that stage's Omega form (the Final Destination-shaped form every stage has
  in Smash 4). 54 have a collision file; `XMarioPast` (Mario Bros., not offered on Wii U) has models and no `.lvd`.
- Smash 4 has **no Battlefield-style forms**. Ultimate added those; the Wii U game's only alternative to a stage's normal form is
  its Omega form. `BattleField_f` and `End_f` are stages of their own in `stage/melee`; `stage/end/BattleField_f` is Battlefield's
  Omega form (a flat body under Battlefield's own scenery; the engine's Battlefield, `BattleField_f`, is the normal form).
  `stage/final/` (Final Smash scenes) and `stage/other/` (mode stages) are not forms.
- The collision file is `param/Z_<Name>_00.lvd`, except the `_f` DLC stages (`param/<Name>00.lvd`, and Hyrule64_f's
  `Z_Hyrule64_f00.lvd`) and `PunchOut2` (`Z_PunchOut_00.lvd`, the same name as Boxing Ring's). `sm4sh_stage_load` tries the first two
  spellings, then the folder's only `.lvd`.
- Every body is one collision object with 3 floor segments (7 on Galaxy and Pyrosphere), 2 ledge segments (bit 0x40 on the left one, 0x80 on the right) and 2
  cliffs, FD-shaped: the floor is at y 0 (a few hundredths off on some), x ±86.9 (Gaur Plain ±87.3), with an underside or walls that
  differ per stage (the lowest vertex is the drawn rock's depth, −16 to −405; Mansion's walls go to −405). No object is bone-bound, so
  no Omega form moves.
- Blast zone l −240 r 240 t 180 b −115 and camera l −180 r 180 t 130 b −60 on every form except `Hyrule64_f` (t 179.29 b −115.71, camera
  129.29 / −60.71) and `PeachCastle64_f` (−239.86 / 240.37 / 179.98 / −115.32; camera −180.00 / 179.37 / 129.93 / −59.89): the two N64
  stages' were authored by hand.
- Spawns and respawns: 8 and 8 on 47 forms, 4 and 4 on Boxing Ring (both folders), Coliseum, Mario Circuit, Skyward Sword's Skyloft, Wuhu
  Island and Miiverse. Spawn 0 is at x −60 (y = the floor + 0 to 0.8).
- Models: each folder has 1 (Flat Zone X) to 33 (Super Mario Maker) model sets plus their animations; 14 have `animation/light.bin`, 38
  `render/light_set_param.bin` only (the importer reads either: `sm4sh_stage_light_from_params`), 2 neither. Every form shows its own
  scenery (`stc_` static, `dyr_` animated by the stage clock) over its FD-shaped platform; the platform is a set of its own in a few
  (`stc_Z_<Name>_set`, `dyr_ZGdiff_set`, `stc_Ring…`).
- Several folders hold every state of something the game switches between (a time of day: Town and City `stc_SKY_01..05`, Smashville
  `stc_Sky1/2/3/45`, Gaur Plain's four skies; Mario Maker's four looks `_M1 _M3 _MU _MW`; Galaxy's three planets; Boxing Ring's four
  light boards). Drawn together they overlap, so `sm4sh_stage_model_shown` keeps one (claim `sm4sh.stage.omega-models`).
- Music: an Omega form plays its stage's My Music list (`bgm_mymusic.mmb`, claim `sm4sh.audio.mymusic-stages`), as in the game's
  stage select where the form is a toggle on the stage; the lists are the stage's, there is no Omega list (claim
  `sm4sh.audio.omega-music`). `data/picks.toml`'s `stage_tracks` still override.
- Hazards: none (the Omega rule); animated backgrounds are drawn as presentation at the stage clock.

**The table** (`sm4sh_omega` checks every column but the last four; y in game units; floor top = the highest floor vertex; low = the
lowest vertex; spawn 0 as (x, y); b/c = blast zone / camera when not the standard ones above; models = sets / animated sets).

| folder | stage | collision | segs | floors | spawns / respawns | floor top | low | spawn 0 | blast, camera | models | light | My Music list |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| `Gw3` | Flat Zone X | Z_Gw3_00.lvd | 10 | 3 | 8 / 8 | 0.00 | -27.5 | (-60, 0.00) | std | 1 / 0 | light_set | 28 |
| `PunchOut` | Boxing Ring | Z_PunchOut_00.lvd | 9 | 3 | 4 / 4 | 0.54 | -215.0 | (-60, 0.64) | std | 20 / 3 | light_set | 36 |
| `Miiverse` | Miiverse | Z_Miiverse_00.lvd | 8 | 3 | 4 / 4 | 0.00 | -16.1 | (-60, 0.00) | std | 8 / 3 | light_set | 85 |
| `64Jungle` | Kongo Jungle 64 | Z_64Jungle_00.lvd | 6 | 3 | 8 / 8 | 0.00 | -27.0 | (-60, 0.00) | std | 5 / 2 | light_set | 10 |
| `Angeland` | Palutena's Temple | Z_Angeland_00.lvd | 10 | 3 | 8 / 8 | -0.16 | -33.6 | (-60, -0.16) | std | 8 / 0 | light_set | 29 |
| `Assault` | Orbital Gate Assault | Z_Assault_00.lvd | 14 | 3 | 8 / 8 | 0.00 | -43.5 | (-60, 0.82) | std | 9 / 5 | light.bin | 21 |
| `BattleField_f` | Battlefield | Z_BattleField_f_00.lvd | 14 | 3 | 8 / 8 | 0.75 | -49.3 | (-60, 0.75) | std | 20 / 11 | light.bin | 0 |
| `Cave` | The Great Cave Offensive | Z_Cave_00.lvd | 15 | 4 | 8 / 8 | 0.00 | -86.3 | (-60, 0.00) | std | 4 / 0 | light_set | 19 |
| `Colloseum_f` | Coliseum | Z_Colloseum_f_00.lvd | 17 | 3 | 4 / 4 | -0.25 | -215.0 | (-60, -0.25) | std | 5 / 0 | light_set | 26 |
| `DKReturns` | Jungle Hijinxs | Z_DKReturns_00.lvd | 17 | 3 | 8 / 8 | 0.64 | -215.0 | (-60, 0.64) | std | 7 / 0 | light_set | 9 |
| `DuckHunt` | Duck Hunt | Z_DuckHunt_00.lvd | 5 | 3 | 8 / 8 | 0.64 | -215.0 | (-60, 0.64) | std | 8 / 0 | light_set | 39 |
| `DxOnett` | Onett | Z_DxOnett_00.lvd | 5 | 3 | 8 / 8 | 0.60 | -215.0 | (-60, 0.60) | std | 2 / 1 | light_set | 25 |
| `DxShrine` | Temple | Z_DxShrine_00.lvd | 17 | 3 | 8 / 8 | 0.64 | -56.5 | (-60, 0.64) | std | 3 / 0 | light_set | 13 |
| `DxYorster` | Yoshi's Island | Z_DxYorster_00.lvd | 5 | 3 | 8 / 8 | 0.00 | -215.0 | (-60, 0.64) | std | 6 / 3 | light_set | 18 |
| `Galaxy` | Mario Galaxy | Z_Galaxy_00.lvd | 17 | 7 | 8 / 8 | 0.00 | -90.9 | (-60, 0.00) | std | 14 / 8 | light_set | 4 |
| `Gamer` | Gamer | Z_Gamer_00.lvd | 5 | 3 | 8 / 8 | 0.51 | -215.0 | (-60, 0.51) | std | 6 / 3 | light_set | 31 |
| `Hyrule64_f` | Hyrule Castle (64) | Z_Hyrule64_f00.lvd | 9 | 3 | 8 / 8 | 0.00 | -254.1 | (-60, 0.75) | b -240/240/179.291/-115.707 c -180/180/129.292/-60.7076 | 2 / 0 | light_set | 89 |
| `Kalos` | Kalos Pokémon League | Z_Kalos_00.lvd | 9 | 3 | 8 / 8 | 0.73 | -215.0 | (-60, 0.73) | std | 5 / 0 | light_set | 23 |
| `MarioKart` | Mario Circuit | Z_MarioKart_00.lvd | 8 | 3 | 4 / 4 | 0.00 | -20.7 | (-60, 0.00) | std | 17 / 1 | light.bin | 6 |
| `MarioMaker_f` | Super Mario Maker | Z_MarioMaker_f_00.lvd | 14 | 3 | 8 / 8 | -0.00 | -49.3 | (-60, 0.00) | std | 33 / 25 | light_set | 91 |
| `MarioU` | Mushroom Kingdom U | Z_MarioU_00.lvd | 11 | 3 | 8 / 8 | 0.00 | -215.0 | (-60, 0.00) | std | 7 / 1 | light_set | 3 |
| `Metroid` | Pyrosphere | Z_Metroid_00.lvd | 25 | 7 | 8 / 8 | 0.00 | -215.0 | (-60, 0.00) | std | 3 / 0 | light_set | 14 |
| `Midgar_f` | Midgar | Z_Midgar_f_00.lvd | 16 | 3 | 8 / 8 | 0.11 | -50.2 | (-60, 0.75) | std | 4 / 0 | light.bin | 92 |
| `Pacland` | PAC-LAND | Z_Pacland_00.lvd | 11 | 3 | 8 / 8 | 0.00 | -215.0 | (-60, 0.00) | std | 1 / 1 | light_set | 46 |
| `PeachCastle64_f` | Peach's Castle (64) | PeachCastle64_f00.lvd | 12 | 3 | 8 / 8 | 0.00 | -47.8 | (-60, 0.75) | b -239.86/240.373/179.982/-115.32 c -180.003/179.373/129.925/-59.8867 | 2 / 0 | light_set | 88 |
| `PikminU` | Garden of Hope | Z_PikminU_00.lvd | 14 | 3 | 8 / 8 | 0.00 | -237.5 | (-60, 0.00) | std | 5 / 1 | light_set | 32 |
| `Pilotwings` | Pilotwings | Z_Pilotwings_00.lvd | 8 | 3 | 8 / 8 | 0.00 | -17.9 | (-60, 0.00) | std | 16 / 9 | light.bin | 42 |
| `PunchOut2` | Boxing Ring (second folder) | Z_PunchOut_00.lvd | 9 | 3 | 4 / 4 | 0.54 | -215.0 | (-60, 0.64) | std | 20 / 3 | light_set | 37 |
| `Pupupuland64_f` | Dream Land (64) | Pupupuland64_f00.lvd | 8 | 3 | 8 / 8 | 0.04 | -35.9 | (-60, 0.64) | std | 11 / 8 | light_set | 87 |
| `Skyward` | Skyloft | Z_Skyward_00.lvd | 8 | 3 | 4 / 4 | 0.64 | -22.3 | (-60, 0.64) | std | 11 / 2 | light.bin | 11 |
| `StreetFighter_f` | Suzaku Castle | StreetFighter_f00.lvd | 11 | 3 | 8 / 8 | 0.64 | -215.0 | (-60, 0.00) | std | 9 / 5 | light_set | 86 |
| `Umbra_f` | Umbra Clock Tower | Umbra_f00.lvd | 10 | 3 | 8 / 8 | 0.75 | -30.1 | (-60, 0.75) | std | 16 / 12 | light.bin | 93 |
| `Village2` | Town and City | Z_Village2_00.lvd | 8 | 3 | 8 / 8 | 0.64 | -20.4 | (-60, 0.64) | std | 20 / 8 | - | 33 |
| `WiiFit` | Wii Fit Studio | Z_WiiFit_00.lvd | 5 | 3 | 8 / 8 | 0.00 | -215.0 | (-60, 0.00) | std | 8 / 1 | light_set | 35 |
| `Wily` | Wily Castle | Z_Wily_00.lvd | 5 | 3 | 8 / 8 | 0.00 | -215.0 | (-60, 0.00) | std | 10 / 6 | light_set | 45 |
| `Windyhill` | Windy Hill Zone | Z_Windyhill_00.lvd | 9 | 3 | 8 / 8 | 0.64 | -215.0 | (-60, 0.64) | std | 6 / 2 | light_set | 44 |
| `Wrecking` | Wrecking Crew | Z_Wrecking_00.lvd | 5 | 3 | 8 / 8 | 0.00 | -215.0 | (-60, 0.00) | std | 2 / 0 | light_set | 41 |
| `Wufu` | Wuhu Island | Z_Wufu_00.lvd | 12 | 3 | 4 / 4 | 0.00 | -22.3 | (-60, 0.00) | std | 21 / 11 | light.bin | 43 |
| `XDolpic` | Delfino Plaza | Z_XDolpic_00.lvd | 8 | 3 | 8 / 8 | 0.00 | -16.9 | (-60, 0.00) | std | 4 / 3 | light.bin | 5 |
| `XDonkey` | 75 m | Z_XDonkey_00.lvd | 8 | 3 | 8 / 8 | 0.00 | -33.7 | (-60, 0.00) | std | 4 / 3 | light_set | 40 |
| `XEmblem` | Castle Siege | Z_XEmblem_00.lvd | 11 | 3 | 8 / 8 | 0.64 | -215.0 | (-60, 0.64) | std | 5 / 1 | light_set | 27 |
| `XFzero` | Port Town Aero Dive | Z_XFzero_00.lvd | 14 | 3 | 8 / 8 | 0.00 | -36.3 | (-60, 0.00) | std | 4 / 3 | light_set | 16 |
| `XHalberd` | Halberd | Z_XHalberd_00.lvd | 12 | 3 | 8 / 8 | -0.07 | -22.3 | (-60, -0.07) | std | 5 / 3 | light.bin | 20 |
| `XKart` | Mario Circuit (Brawl) | Z_XKart_00.lvd | 8 | 3 | 8 / 8 | 0.00 | -16.9 | (-60, 0.00) | std | 15 / 5 | light_set | 7 |
| `XMansion` | Luigi's Mansion | Z_XMansion_00.lvd | 27 | 3 | 8 / 8 | 0.64 | -405.6 | (-60, 0.64) | std | 2 / 0 | light_set | 8 |
| `XNorfair` | Norfair | Z_XNorfair_00.lvd | 12 | 3 | 8 / 8 | 0.00 | -43.3 | (-60, 0.00) | std | 6 / 3 | light.bin | 15 |
| `XOldin` | Bridge of Eldin | Z_XOldin_00.lvd | 15 | 3 | 8 / 8 | 0.00 | -215.0 | (-60, 0.00) | std | 3 / 0 | light_set | 12 |
| `XPalutena` | Skyworld | Z_XPalutena_00.lvd | 10 | 3 | 8 / 8 | 0.00 | -35.3 | (-60, 0.00) | std | 4 / 0 | light_set | 30 |
| `XPirates_f` | Pirate Ship | XPirates_f00.lvd | 11 | 3 | 8 / 8 | 0.00 | -31.8 | (-60, 0.03) | std | 9 / 4 | light.bin | 90 |
| `XStadium` | Pokémon Stadium 2 | Z_XStadium_00.lvd | 13 | 3 | 8 / 8 | 0.82 | -215.0 | (-60, 0.82) | std | 5 / 1 | light_set | 24 |
| `XStarfox` | Lylat Cruise | Z_XStarfox_00.lvd | 8 | 3 | 8 / 8 | 0.64 | -27.0 | (-60, 0.64) | std | 5 / 5 | light.bin | 22 |
| `XVillage` | Smashville | Z_XVillage_00.lvd | 8 | 3 | 8 / 8 | 0.00 | -17.3 | (-60, 0.64) | std | 12 / 3 | - | 34 |
| `XenoBlade` | Gaur Plain | Z_XenoBlade_00.lvd | 22 | 3 | 8 / 8 | 0.00 | -247.6 | (-60, 0.00) | std | 12 / 0 | light.bin | 38 |
| `YoshiU` | Woolly World | Z_YoshiU_00.lvd | 21 | 3 | 8 / 8 | 0.00 | -215.0 | (-60, 0.00) | std | 8 / 3 | light_set | 17 |

**Engine stage ids** (`kSm4shStages`, only ever appended): 0 End_f, 1 BattleField_f, 2..4 `end/Gw3`, `end/PunchOut`, `end/Miiverse`,
then the other 51 forms alphabetically by folder, 5 `end/64Jungle` .. 55 `end/YoshiU`. `XMarioPast` has none.

**Checked against the game.** Nothing yet that is Omega-specific: the probe's direct setup knows only the stage kind (an index of the
game's stage-name table) and has no way to ask for the Omega form, which on the stage select is a toggle (claim
`sm4sh.stage.omega-probe`). Final Destination's own numbers (floor, ledges, blast, camera) are what the probe's traces hold, and every Omega
body is the same shape; the forms' own numbers are tier 3 (the data files), not tier 1.

**How to regenerate the numbers.** `tools/dev/smdev.py stage sm4sh end/<Name>` prints one; `sm4sh_omega` fails with the differing
field when a table row no longer matches the image.

**Backgrounds.** What each form's background lacks against the game, the mechanisms that would fix several at once and the order to do them in: `research/sm4sh/omega_backgrounds.md` (PB-S4-BGSURVEY).

## stage_normal: normal forms with moving parts (PB-S4-STG2)

*2026-11-29, from the user's 1.1.7 + DLC image. Engine ids 56 `Midgar_f`, 57 `DKReturns`, 58 `Wufu`, 59 `64Jungle` (appended after the Omega
forms; their Omega forms keep their ids and are picked as `<Folder>Omega`). Code: `sm4sh_stage.c` (`normal_place`), `sm4sh_stage_dyn.c` (moving
collision), `sm4sh_model.c` (`sm4sh_stage_model_shown`). Tests: `sm4sh_stage_<Folder>` (engine/games/sm4sh/tests/stage_normal.c holds the
numbers). Claims `sm4sh.stage.lvd-start`, `.dynamic-collision`, `.midgar-ring`, `.normal-models`, `.kinds`; divergence
`sm4sh.stage.normal-hazards-off`.*

**How a normal form is built.** Its `<Folder>_00.lvd` (`Midgar_f00.lvd`) is the stage. A collision base with use_start set has its vertices
local to its start point, which places it (Wuhu Island's platform excepted). A dynamic collision (flags[1]) names its model set in the subname;
when that set has a clip of its own name the collision follows the set's bone frame by frame (precomputed per match into the data arena,
picked by the tick in `sm4sh_stage_step`, so nothing new enters the snapshot beyond World.stage's objects). The renderer plays the same clip at
the same frame (the stage clock is the tick).

| stage | collisions / segments | spawns / respawns | spawn 0 | blast l r t b | camera l r t b | moving | hazards |
|---|---|---|---|---|---|---|---|
| Midgar (`Midgar_f`) | 10 / 31 (4 drop-through) | 8 / 8 | (-50, 28.04) | -250 250 192.43 -154.07 | -162.3 177.7 128.77 -91.73 | none at rest | summons off |
| Jungle Hijinxs (`DKReturns`) | 5 / 37 (2 drop-through) | 8 / 8 | (-80, 31.89) | -220 240 170 -125 | -148 166 92 -56 | none | barrels, back plane off |
| Wuhu Island (`Wufu`) | 2 / 6 (1 drop-through) | 4 / 4 | (-82.5, 5.44) | -245 245 193 -137 | -165 165 131 -79 | none | the tour off |
| Kongo Jungle 64 (`64Jungle`) | 5 / 11 (4 drop-through) | 8 / 8 | (-52.5, 0) | -250 250 220 -197 | -171.5 171.5 130 -95 | 2 plates (500-frame clips) | barrel off |

**Per stage.**
- *Midgar.* The ring is two bone-bound halves; at rest they meet, the seam walls (`_inner`) are off, the platforms sit at their start points
  (the spawns stand there). Its clips are the summons' (`dyr_ring_set_Ramuh_00..05`, `_Odin_00`, `_Ifrit_00..04`) and `Stay`, which the renderer
  plays. `Midgar_f01.lvd` (no collision, blast bottom -57.61) is a summon's. Off: the materia and all five summons. The platform meshes do not
  show in our renderer (collision only).
- *Jungle Hijinxs.* `DKReturns_00.lvd` is the foreground plane (the ring floors and the two side platforms, all static), `DKReturns_01.lvd` the
  background plane (a big ring with four platforms and two pillars) that the barrels launch fighters to. Only the foreground is played; the
  background is scenery.
- *Wuhu Island.* Thirteen collision files: `Wufu_00` the flying platform (`dyr_Ashiba01_set`), `Wufu_01..12` the stops (`NN_StopPoint`), joined by
  per-leg platform clips (`dyr_Ashiba0N_<from>_<to>.omo`), camera paths (`animation/Path<from>_<to>.bin`, "PATH" files) and a graph with timings
  (`WufuSetting_stdat.bin`). The match is the platform alone; the island drawn from the platform's frame.
- *Kongo Jungle 64.* Static floor and side platforms; the two centre plates follow `dyr_MovePlate_01 / 02` (one bone each, 500 frames). The barrel
  (`dyr_Barrel_*`, its motion `dyr_Barrel_move_set`) is off and not drawn.

**Checked against the game.** The stage kinds are read from the game (claim `sm4sh.stage.kinds`: DKReturns 9, 64Jungle 10, Wufu 43, Midgar_f
92) and the probe's direct setup now takes `dk_returns`, `jungle64`, `wufu`, `midgar`. Idle two-player recordings (Cemu, 2026-11-29; traces
`build-sim/sm4sh/stage_<name>.jsonl`, scripts `tests/sm4sh/stage_<name>.txt`):
- Kongo Jungle 64: the fighters stand at spawns 0 and 1 (+-52.5, 0.01): matches; the suite scenario `stage_jungle64` passes whole.
- Jungle Hijinxs: (-80, 31.905) and (115, -4.605), the side platforms: matches; `stage_dk_returns` passes.
- Wuhu Island: (-66, 0.01) and (66, 0.01) on the flying platform, which does not move in 956 ticks: the platform matches, the spawns are not
  the file's (+-82.5, 5.44): taken from the recording (claim `sm4sh.stage.wufu-spawns`); `stage_wufu` passes.
- Midgar: (-40, 24.24) and (40, 24.24): the side platforms 3.63 lower than the data puts them and the spawns 10 nearer the middle; not
  reproduced (divergence `sm4sh.stage.midgar-start`), so `stage_midgar` is a recorded specification.
Not checked: the blast zones and ledges (nobody leaves the stage in an idle recording) and Kongo Jungle's plate path (the probe does not log
stage objects; a fighter on a plate would show it, but the Cemu probe cannot place fighters).

## The player's eight (STAGE-SM4SH, 2026-12-21)

The player limited Smash 4's rotation to eight stages ("lets limit it to these stages for simplicity"): Battlefield, Final Destination
and the Omega forms of Flat Zone X (`Gw3`), Miiverse, Boxing Ring (`PunchOut`), Kongo Jungle 64 (`64JungleOmega`), Jungle Hijinxs
(`DKReturnsOmega`) and Wuhu Island (`WufuOmega`): `data/picks.toml` [sm4sh] stages and the Smash 4 keys of `data/stage_select.toml`
(a stack's key names the Omega form "<Folder>Omega" where the normal form exists too, `picks_stage_id`). The normal forms of Midgar,
Kongo Jungle 64, Jungle Hijinxs and Wuhu Island stay playable from the command line but are no longer offered.

**Final Destination's phases** (claim `sm4sh.stage.fd-phases`). Two Cemu FD matches (2 and 5 minutes, a frame every 290 / 180 ticks)
show the background cycling every 7200 ticks: the beginning (`dyr_hajimari_*`, a nebula and a core that grows, then flies off), space
(`dyr_space_*`: the sun overhead, then the earth beside it, then the earth's rim above the sun), the mirror sky (`dyr_kagami_*`, a white
flash, then a sunrise over a cloud sea with turning light beams), then dark and the beginning again. The clip lengths fit it: the
beginning's 2600, space's 5166 (on the cycle's clock: its first 2600 frames are off screen), the mirror's 2033; 5166 + 2033 = 7199.
`kStagePhases` (sm4sh_model.c) holds it: each phased folder is shown over its window only (sm4sh_stage_mta_eval) with its clip at the
cycle's frame minus its start. The `_ab` sets (the sun's corona, the earth's blue rim, the nebula's light layer) are the phases' own and
now show. The folder's `ft*` / `fortress` / `barrier` sets are the Master Fortress's (shared folder) and stay hidden. Two material
kinds were missing: the effect programs (b02xxxxx, no diffuse flag: the earth and the corona's disks drew white and grey; claim
`sm4sh.stage.eff-material`) and the multiplication sampler (below). Not done: the beginning's core orb (`dyr_hajimari_core_set`, two
additive planes, not seen in ours), the floor's reflection
(graphics.md to-do 1). `SM4SH_STAGE_CLIPS=1` prints every folder's clip length.

**Battlefield's cloud bank** (claim `sm4sh.stage.mult-sampler`). The dark slab behind the right platform (graphics.md item 8) was
`stc_o_BG_clouds_set`'s third material (program e4605509): its program samples a `multiplicationSampler` (the cloud texture with its
alpha, second UV set) that we never bound, so the bank drew the grey detail map opaque. Bound as a multiply stage on map 3 (the
model.mta normal-sampler scroll lands there), the bank is a cloud again; the ring's grass (e4605109) takes the same path. Only
alpha-blended draws take it: Final Destination's opaque blue crystals (a6b0560d) went black multiplied by their third map (the veins'
glow mask), so the opaque and additive programs use that sampler some other way (unread). Still open:
the dawn glare (to-do 3), the platforms' reflection (to-do 1), the banners (`dyr_change_*`, hidden as before), bloom.

**Wuhu Island (Omega)**: the giant white turbine across the screen was `stc_Windmill_set`, one turbine modelled at the origin that the
stage's code places along the coast; the Mii, dog, disk, jet ski and rope bridge (`dys_*`) also stand at the origin without their
places (the Mii behind the platform's middle). All left out of the Omega form. The water (`stc_Sae_Tankyu_set`) is darker and flatter
than the normal form's turquoise, sparkling water in the game's frame; the game's water look (light, specular, bloom) is not done.

**The other four, against the normal forms' frames** (`omega_sbs.jpg`): Boxing Ring's lasers and sweeping purple spotlights
(`dyr_laser*`, `dyr_spotlight_anm_set`) were drawn all the time; the game's frame of a match under way shows neither: left out of the
Omega form (the ring itself is the Omega's dark body, the arena's lighting is still darker than the normal form's). Kongo Jungle 64 and
Jungle Hijinxs draw the scenery the normal forms show (their hazards, barrels and platforms are the normal forms' only). Flat Zone X's
normal form is the Game & Watch screen in its beige frame; our Omega form draws a coloured city scene with a GAS sign behind black LCD
blocks; whether the Omega form shows that scene cannot be told without an Omega recording: left as it is. Miiverse matches (its posts
stay off, `MIIVERSE_OWN_POSTS`, the player's call).

**What the game's frames can and cannot say**: the probe still cannot ask for an Omega form (claim `sm4sh.stage.omega-probe`), so the
six Omega stages were compared with their normal forms' frames at tick 420 (Cemu kinds 33 Wuhu, 42 Flat Zone X, 46 Miiverse,
36 Boxing Ring, 10 Kongo Jungle 64, 9 Jungle Hijinxs): scenery by eye, not framing. Frames: `/tmp/smashengine/STAGE-SM4SH/`.

## Wave 2 (S4-STAGE2, 2026-12-21): Battlefield, Final Destination, Wuhu's water

Compared with the cached Cemu frames (`tools/sidebyside.py`: `gfx_bf_mario_fox` t 426 dawn, `gfx_bf_day_mario_fox` t 2420 day,
`sp_mario_n_hit` t 412 Final Destination) and, for Wuhu, the normal form's frame (Cemu kind 33, t 420). Boxes are mean RGB, game | ours.

- **The reflection programs** (graphics.md to-do 1; claim `sm4sh.stage.reflection`): the material's cube (a GX2 cube: six slices,
  `gx2_decode_rgba_slice`) is baked into a sphere map and screen-blended over the colour as the game's pixel program does. By day the
  platforms now match (left platform 0.88 0.84 0.88 | 0.90 0.87 0.91, was 0.84 0.75 0.70; top platform 0.49 0.56 0.62 | 0.47 0.50 0.55,
  was 0.31 0.35 0.40). At dawn they are still ~0.6 x the game's (0.35 0.36 0.54 | 0.21 0.21 0.33): not the reflection; unexplained.
  `SM4SH_STAGE_NOREFL=1` draws them as before.
- **Battlefield's banners** (claim `sm4sh.stage.bf-banners`): 160 baked cloth meshes, one shown a tick; they hang where the game's do.
- **The dawn glare** (graphics.md to-do 3; claim `sm4sh.stage.sun-glare`): light.bin's per-frame tail gives its colour and the sun's
  place; a radial quad is added after the far background (the pink glow box 0.89 0.77 0.89 | 0.87 0.77 0.88, was 0.71 0.67 0.82). By day
  the colour is black and nothing is drawn. Not done: the game's blur along the ray (the streaks towards the sun).
- **Final Destination's floor** (claim `sm4sh.stage.fd-floor`): grey stone with glowing lava veins, as the game, where ours drew a red
  floor (stone and lava swapped). Still ~2x darker and less warm than the game's (0.64 0.50 0.51 | 0.29 0.28 0.33).
- **Final Destination's core orb** (`dyr_hajimari_core_set`): its clip's first frame scales its bone to nothing, so it drew nowhere;
  folders whose first frame is degenerate are now baked at their bind pose. The orb shows at the game's place, but small (~12 px
  against the game's ~60 px blue-violet glow) and orange: its growth and glow (the additive planes' animation) are not done.
- **Bloom** (graphics.md to-do 2): tried and left off. The postfx chain with the game's numbers (threshold 0.5, gain 8, weights 1 2 4 8
  / 15, gamma space) washed the day frame out; even gain 1 lifted the clouds 0.16 over the game, while ours without bloom already
  matches the game's sky and clouds within 0.02 .. 0.04. So the recorded numbers apply to a buffer in other units (most likely one
  where only values over 1 bloom); without reading that, bloom would make the frames worse.
- **Wuhu Island's sea** (claim `sm4sh.stage.water`): drawn from its normal map as a colour, it was deep blue (0.02 0.50 0.87); now the
  material's turquoise, the sky's cube, the light and glints (0.09 0.69 0.88; the game's normal form 0.46 0.80 0.93 at the shore,
  where the game adds a white foam / sparkle layer and bloom that ours lacks). The idle Mii (and dog, disk, jet ski: `dys_*`) still
  have no place: no param or collision file read so far names one; left out.
- **Flat Zone X (Omega)**: no recording of any Omega form can be made (claim `sm4sh.stage.omega-probe`: the probe cannot ask for the
  form, and the stage select that toggles it needs a windowed emulator). Ours draws the Omega folder's own model: the city with the GAS
  sign behind three rows of black LCD blocks, on a pale green-grey; unchanged.
