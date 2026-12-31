# Smash 4 Omega forms: what the backgrounds miss (PB-S4-BGSURVEY, 2026-11-29)

*A survey, not a port. Question (owner): "a lot of the Smash 4 Omega stages are missing lots of background effects; what would it
take to port each of these?" Method: a data census of all 54 forms' folders (`tools/sm4/s4bgcensus.py`, tier 3: the user's own 1.1.7
files), a headless screenshot of every form of ours (two ticks), and the game's side for the stages' normal forms through
Cemu (hidden, muted, behind the lock) at match tick 420, with the draw log for a few. Extracted assets may be committed in the repo; the
contact sheets and frames are under `/tmp/smashengine/pb_s4_bgsurvey/` (listed at the end).*

**Read this first: what the game's side can and cannot say.** The probe cannot ask for an Omega form (claim
`sm4sh.stage.omega-probe`), so the game frames are the stage's *normal* form. That form and its Omega form share the scenery
(the Omega form is the same stage module with the hazards and the stage's own platforms replaced by the FD-shaped body), so a
background that is animated, lit or particle-filled in the normal form's frame is so in the Omega form's, but the cameras differ
(the Omega form's is the wide FD camera, the normal form's is the stage's own, usually closer) and the normal form's hazards and
platforms are not in ours. A frame pair therefore shows *scenery*, not framing. The probe now accepts `stage kindN` (any index N
of the game's enum, direct setup only; `probes/cemu/sm4sh_menu.c`); the enum is not the stage-name table's order (Galaxy is 3,
Mushroom Kingdom U 4, ... Wily Castle 43; the order of the contact sheet below).

## 1. What our engine plays today (the baseline)

`sm4sh_stage_model_import` (engine/games/sm4sh/sm4sh_model.c) reads each model folder `stage/end/<Name>/model/<set>/` (NUD, NUT,
VBN) and its skeletal clip `animation/<set>/<set>.omo`, bakes it to world space and plays the clip, looping, on the match tick
(`sm4sh_stage_eval`, one palette slot per part: 37 of the 54 forms have at least one clip longer than a frame, and those play);
`light.bin` / `light_set_param.bin` light the fighters. **Not read anywhere for stages:**

| file / data | what it holds | status |
|---|---|---|
| `model/<set>/model.mta` (143 sets, 43 forms) | material animations: UV scroll / rotate (`NU_colorSamplerUV`, `NU_normalSamplerA/BUV`, `NU_rotatePivotUV`, `NU_effTransUV`), colour gain (`NU_finalColorGain*`, `NU_effColorGain`), per-mesh visibility tracks | parsed for fighters only (`sm4sh_mta_parse`, `sm4sh_model_uv_at`); not for stages |
| `model/<set>/model.xmb` (every set) | per-model attributes: `shadow caster`, `lightset number`, `draw_range`, `drawing_order`, `directuvtime`, `visibility_anime`, `random_start`, `prog_trigger`, `draw object`, `opaque_sort order/pass`, `action` | not read; the draw order is the list order, far parts first without depth |
| `effect/effect.<id>.ptcl/.efc` + `effect_locator.xmb` (17 forms) | the stage's emitter sets, and where the stage module places them (`effect_name`, `pos`, `rot`, `scale`, `joint` + `model` it follows, `user_data` = the code's handle) | the banks play in the asset browser (`effect_replay`); never in a match |
| `animation/*.bin` other than light (6 forms), `path.bin` | path animations the stage module moves objects along (Wuhu's 19 routes, Mario Circuit's `F_idou`, Skyloft, Umbra, Pilotwings, Orbital Gate) | not read |
| `render/lens_flare/model.*` (3 forms), `render/render_param.bin` (all), `render/lightmap.*` (2) | sun flare sprite; post / render parameters; baked lightmap | not read |
| `animation/light.bin` fog and effect fields (14 forms) | per-frame fog colour and an effect colour + position beside the lights | the lights are read, fog / effect fields are not |
| `param/<Name>_stdat.bin`, `_stprm.bin` | the stage module's data tables (hazard timings, object params) | not read for Omega forms (no hazards) |
| stage module code | what runs when: time-of-day / look selection, which sets show, the objects it spawns | not available (native code); what it does is guessed from names (`kHide`) |

## 2. The shared mechanisms, ranked by forms fixed

Counts are forms of the 54 (the census, `tools/sm4/s4bgcensus.py`; its MTA frame count was the header field, which is not a length:
since PB-S4-BGMTA it reads each track's own length, claim `sm4sh.stage.bg-mta-format`). Effort: S data we already load and just do not play, M a known mechanism to extend, L a new mechanism or
code-driven behaviour.

| # | mechanism | forms | effort | risk / notes |
|---|---|---|---|---|
| A | **Play the stage models' material animations (MTA): UV scroll / rotate and colour gain** on the stage clock. 33 forms have a UV or gain track (27 UV: water, cloud and sky drift, lava flow, light boards; 17 gain: glows, sunsets, blinking lights); 11 of them both. The fighter side already has the parser and the per-draw texture matrix hook (`sm4sh_model_uv_at`, `models.c:3244`); the stage needs the same binding (material hash to draw) kept after bake, a texmtx per draw per frame, and a colour multiplier for gain | 33 | M | the binding by NU_materialHash works for fighters; stage materials of one mesh can share hashes (Skyloft has 11 UV tracks in one set); `directuvtime` in the XMB may change which clock drives it; gain needs a uniform the stage shader may not have (check `material_draw`) |
| B | **Apply MTA visibility tracks** (per-mesh on/off by frame): DuckHunt's HUD digits and sky, Boxing Ring's boards, Gaur Plain's sky layers, Pirate Ship's 91 tracks, Mario Circuit's flags (58), Port Town / Wily / Pilotwings lights, Smashville... 17 forms. Our stage draws every state at once, which is why `kHide` exists and why several frames show wrong colours (DuckHunt's pink box, Gaur Plain's night sky). Replaces most `kHide` entries that are really "a track selects one" | 17 (13 only with A) | S to M | the tracks name meshes; part-to-mesh-name binding is needed in the stage model (`part_bone` exists, mesh names are in the NUD). Which look a code-chosen state shows (day/night) stays a choice |
| C | **Draw order and blending of the stage's own layers** (the XMB `drawing_order`, `opaque_sort`, `draw_range`; far-part list). Found by the contact sheet, not by the census: Mario Circuit's scenery is hidden behind a flat blue plane (the geometry draws: alone it is the cliff), Delfino's water plane and Skyloft's sky look wrong (Skyloft's far terrain is drawn inverted), Town and City's background town does not show, Gaur Plain shows only the night sky | 6 seen, more likely | S to M | a bug hunt first (an hour: SM4SH_STAGE_ONLY per set), then the XMB's order fields; may be several unrelated causes |
| D | **Ambient stage effects**: spawn the stage bank's looping sets at `effect_locator.xmb`'s places (a set follows `joint` of `model` when named; the `dyr_*` carriers with an empty mesh and a long clip are the moving anchors: Jungle birds, Orbital Gate's Arwing jets, Dedede...). The banks' `always_*` sets are the ambient ones (8 forms, 9 with Boxing Ring's twin: leaves, torches and strobes, Great Fox / space particles, waterfall mist, smoke and fire at Castle Siege, the Delfino fountain); `unique_*` sets are the stage code's events (Norfair's embers, waves, Pirate Ship's rain, Umbra's rubble). 17 forms have a bank (14 different ones, Boxing Ring twice) | 17 (9 ambient only) | M | the evaluator exists (FX1 / FX2, `sm4sh_vfx`): this is a new source of requests on the display World under the rollback bookkeeping; whether a `unique_` set runs in an Omega form is the stage code's: guess (tier 4); child particles and the curl field are missing from the evaluator (`sm4sh.fx.partial`) |
| E | **Path- and code-driven scenery**: `path.bin` / `Path*_*.bin` routes (6 forms), dyr sets with no clip (8 forms: clock hands, item icons, trainers, rings, bridge), carriers whose models are elsewhere (Dream Land's Dedede / Bront / Wispy), time-of-day states (Town and City, Smashville, Gaur Plain, Super Mario Maker's four looks), Umbra's staged sequences | 12 | L | the logic is in the stage module; each stage is its own reverse-engineering job, and the result is presentation only (accepted-difference territory) |
| F | **Lens flare** (Orbital Gate, Pilotwings, Wuhu: `render/lens_flare` NUD + NUT, a screen-space sprite at the sun) | 3 | M | the placement / occlusion rule is code; a sprite at the projected sun point, fading by angle is a guess (tier 4) |
| G | **Light.bin fog / effect colour and the render parameters** (`render_param.bin`: bloom, heat haze (Norfair), god rays (Wily, Delfino), tone) | 14 (fog), all (post) | L | the renderer has no stage fog or bloom (research/sm4sh/graphics.md "Post"); `render_param.bin` is unread and unnamed; a research task before an agent task |
| H | **Background characters and cut-in objects** (Wuhu's Mii / dog / disk sets `dys_*`, Pac-Land, Dream Land, the Smashville / Town villagers, Wii Fit trainers, Umbra's boss pieces): sets with clips we play where they are static-posed in the data, others spawned by code | 8 | M to L | per stage |

**A and B landed (PB-S4-BGMTA, 2026-11-29).** `sm4sh_stage_mta_eval` (sm4sh_model.c) plays every stage folder's `model.mta` on the stage
clock (the match tick): colour / second-layer / normal-map UV scroll, colour gain (rgb only), texture patterns (flipbooks: the
Colosseum's flames, Castle Siege's flags, the Pikmin water, the Boxing Ring crowd, the Wuhu audience) and per-mesh visibility tracks, each
looping on its own length (claims `sm4sh.stage.bg-mta-format`, `sm4sh.stage.bg-mta-play`; `SM4SH_STAGE_NOMTA=1` plays none, for
comparing). Draws are bound to tracks by material hash (the fighters' binding), parts to visibility tracks by mesh name. 35 forms have a draw
bound to a UV / gain / pattern track, 16 a visibility track (DuckHunt's pink sky is the blue sky and tree again; Pirate Ship picks its
sky; Mario Circuit's 116 flag meshes are bound (one shows a frame; the scenery they stand in is still under mechanism C's blue plane); Gaur Plain's sky cycles day / evening / night / morning every 7200 ticks from its
tracks, so its three `kHide` entries went; Smashville's city / village backdrops and bus follow their windows). What is **not** played:
`NU_rotatePivotUV` (Skyloft, Umbra, Wii Fit: no consistent reading), `NU_effTransUV`, the third colour layer, the second normal map, the
gain's fourth value as an alpha (a zero there sits on meshes the same tracks show, e.g. Gaur Plain's evening dome), and the code-picked
states (Smashville / Town and City's time-of-day skies, Galaxy's planets, Mario Maker's looks: their `kHide` stay; mechanism E). Handed over by BGDRAW and checked: Pilotwings' runway has no MTA track (its visibility tracks are the props and rings; the runway is a code-picked start state, E) and Delfino's water plane (XDolpic) has no model.mta at all (its colour is not a track: look at light / render parameters, G). Gaur Plain's
terrain is hidden under its sky domes in every state: that is mechanism C (draw order), not the tracks. Before / after sheets:
`/tmp/smashengine/pb_s4_bgmta/` (frames/, s1..s6.jpg, sbs/).

**What the two ports on the other machine will meet** (PB-S4-STG2: normal forms of Midgar, Jungle Hijinxs, Wuhu Island, Kongo
Jungle 64): all of A, B and D. Midgar: `effColorGain` on 3 sets (A), the `PtcMidgarMakoroSmoke` locator `BG__smoke_001` (D), rings with
no clip (E). Jungle Hijinxs: no MTA, no bank (nothing to share). Wuhu: A (water UV, ship gain), the 19 path routes and the Mii / dog sets (E, H),
the lens flare (F). Kongo Jungle 64: two bird carriers with no mesh (D / E). Whoever lands A, B and D first should say so in the
effects lessons so STG2 does not build a second copy.

## 3. Suggested agent order

1. **PB-S4-BGDRAW** (mechanism C, S to M, one agent, one session): find why Mario Circuit, Delfino, Skyloft, Town and City, Gaur Plain and
   DuckHunt look wrong (one by one with `SM4SH_STAGE_ONLY`); fix, then the XMB fields if they are the cause. Cheap, and the
   visible gain per hour is the largest.
2. **PB-S4-BGMTA** (A, then B; M): stage MTA playback, UV and gain first (33 forms), then the visibility tracks (17), retiring
   `kHide` entries a track now selects. Verify with two frames a second apart per stage (the animated ones: the contact sheet).
   Risk: the per-draw binding; the effort estimate is about one fighter-port.
3. **PB-S4-BGFX** (D; M), after BGMTA has settled the clip / mta plumbing: locators and the always-sets first (8 forms), then the
   unique-sets guessed per stage (Norfair, Pirate Ship, Delfino fountain, Castle Siege smoke and fire are the most visible).
4. **PB-S4-BGLENS** (F plus the light.bin fog fields; M): small and separable.
5. **PB-S4-BGPOST** (G; research first): what `render_param.bin` holds and what the game's post pass does (bloom, haze), done once for all five
   games' shared renderer or per game.
6. **PB-S4-BGCODE** (E, H; L), stage by stage in value order: Wuhu (routes), Mario Circuit (karts), Pilotwings, Orbital Gate, Skyloft;
   Umbra last. Not worth a mechanism: each is a record of what the module does.

A, B and D together move 40 of the 54 forms from "static postcard" to "animated" at M effort each; E / H are most of the remaining
visible gap and cost the most per form.

## 4. Where each form stands

Reading the table: **have** = what ours plays or draws from the data; **missing** = what the game's frame (or the data) shows that
ours does not; **driver** = where the game gets it from; **effort** per the letters of section 2 (the form's own list; S/M/L as
there). "Frame" = the contact sheets (ours) and the game sheet (normal form). Forms with nothing to do are marked complete.

| form | stage | what is missing and how the game drives it | have | effort and risk |
|---|---|---|---|---|
| `64Jungle` | Kongo Jungle 64 | two bird carriers (`dyr_Bird_L/R`: no mesh, a 1406-frame clip; the 3D birds are spawned by code); nothing else moves | scenery complete | none (E, carriers only); STG2 meets it |
| `Angeland` | Palutena's Temple | sky, cloud-layer and blend-buffer UV drift (4 sets with `NU_colorSamplerUV` / `normalSamplerAUV`); waterfall fall and splash (bank `always_Fall`, `always_Splash`) | static temple and sky | A (S/M) + D (M) |
| `Assault` | Orbital Gate Assault | Arwing flies a path (`path.bin`, clip 7201 frames, 3 jet carriers that anchor `Arwing_Jet` / `Arwing_Rolling`), gate glow pulses (gain), lens flare, `light.bin` | ship, gate and clips drawn (frame) | A gain, D, E, F: M-L |
| `BattleField_f` | Battlefield | sunset / sky dome colour and UV cycles (10 MTA sets, gain + UV), leaves (`always_leaf`) and fireflies (`unique_hotaru`, locator7) | 11 clips play (clouds, far hills) | A (M) + D (S) |
| `Cave` | The Great Cave Offensive | `stc_ring` has a 1-frame MTA (a UV offset); lava / crystal glow is lighting | complete up to one UV offset | A (S) |
| `Colloseum_f` | Coliseum | 4 sets carry MTA tracks of a kind we do not parse (48 to 201 frames; banners, flames of the braziers in the game's frame are flipbooks) | static arena | A needs a look at the track kinds first (M, unknown) |
| `DKReturns` | Jungle Hijinxs | nothing in the data moves (no MTA, no clip, no bank); the game's barrels and foliage are hazards / code | complete | none |
| `DuckHunt` | Duck Hunt | the 4 HUD sets pick digits and states by visibility tracks (10 each); ours draws every state: **pink sky box instead of the blue sky and tree** | the shape of the screen | B (S/M), high visual gain |
| `DxOnett` | Onett | one cloud clip (plays) | complete | none |
| `DxShrine` | Temple | static | complete | none |
| `DxYorster` | Yoshi's Island | cloud, Lakitu and Killer carriers (clips; the objects are code's) | clouds play | none / E |
| `Galaxy` | Mario Galaxy | ship smoke (`always_Smoke`, carrier `Mario_ship_kemuri_p`), star twinkles (`unique_Star`), planet flybys and the other two planets (code cycles them), ring normal-map scroll | 8 clips play, planet 1 | A (S) + D (M); planet cycling is E |
| `Gamer` | Gamer | TV picture channels (`dyr_TV_Anime`: 5 visibility tracks + 2 UV), window figures (clips on 0K / 1K carriers); a dark room in ours | room | A+B (M) |
| `Gw3` | Flat Zone X | static | complete | none |
| `Hyrule64_f` | Hyrule Castle (64) | static | complete | none |
| `Kalos` | Kalos Pokémon League | the ring's side light scrolls (`BattleRing_SIDE`, UV 124 frames) | static hall | A (S) |
| `MarioKart` | Mario Circuit (Wii U) | **the whole scenery is hidden behind a blue plane in ours** (frame: sky and platform only; `stc_MarioCircuit_set` 2.8 MB alone draws correctly); flags: 2 sets with 58 visibility tracks each; sky UV; the karts follow `path.bin` / `F_idou`; light.bin | platform | C first (S/M), then B, E (karts, L) |
| `MarioMaker_f` | Super Mario Maker | four looks (only the SMB one shown); Lakitu clouds, clowns and Killers fly across (24 carriers, 0K, 801 to 1171 frames), brick breaks (`RengaBreak*`), `KillerJet` | SMB look, static | D (carriers, locators; M), looks are E (L) |
| `MarioU` | Mushroom Kingdom U | cloud drift (`stc_clouds*` normalSamplerAUV) | plants clip plays | A (S) |
| `Metroid` | Pyrosphere | magma flow (`stc_bg_02magma`: 8 UV tracks), ring glow, the lava-fall's sparks (bank `Floor`, `Hinoko`, `Taiki`; `Laser` / `Explosion` are the hazards) | the stream's shape | A (M) + D (M) |
| `Midgar_f` | Midgar | the rings turn (2 sets, no clip: code), `effColorGain` glows (3 sets), the factory's smoke (`MakoroSmoke`, locator `BG__smoke_001`); light.bin | static | A (S/M), D (S), E (rings, M); STG2 meets it |
| `Miiverse` | Miiverse | its own module (`sm4sh_miiverse.c`) | complete | none |
| `Pacland` | PAC-LAND | the scrolling clip plays | complete | none |
| `PeachCastle64_f` | Peach's Castle (64) | static | complete | none |
| `PikminU` | Garden of Hope | water (`stc_water`: colour + normal UV flow), the can clip plays | rest of the garden | A (S) |
| `Pilotwings` | Pilotwings | prop discs (gain + visibility), rocket belts, plane clips play; hantoumei UV; `path.bin`; lens flare; light.bin | clips, planes | A, B, E, F: M-L |
| `PunchOut` / `PunchOut2` | Boxing Ring | ring torches / fire (`always_fire`), strobes (`always_strobeLight`), crowd flipbook (`BG_crowd0_texanm`, UV), neon, light boards' UV; spot and laser clips already play (frame); the big screen shows a live feed (hidden) | lasers, spots, ring body | A (S/M) + D (S/M); identical for both folders |
| `Pupupuland64_f` | Dream Land (64) | Dedede / Bront / Wispy Woods are carriers with 2971 to 3901-frame clips and no mesh (the characters live elsewhere); Wispy's flowers | 8 clips (carriers) play | H (L) |
| `Skyward` | Skyloft | **our frame is inverted at the top (far terrain)**; Skyloft's 11 UV + 7 pivot tracks (cloud, sky, ring glow), blade and ring clips, `path.bin`, light.bin | the island | C first, then A (M) |
| `StreetFighter_f` | Suzaku Castle | four cloud clips play; the volcano (`hurinkazan`: clip + 7 visibility tracks) and its fragments (`unique_fragment`, locator on `dyr_hurinkazan_set`) | clouds | B (S) + D (S) |
| `Umbra_f` | Umbra Clock Tower | a dark void behind the platform in ours: the 12 `dys_*` sets are staged sequences (Affinity, fortitudo, inspired_*: up to 95 bones) the module starts; clock hands (no clip), magic circle, wind (`kazakiri`) gain; `path.bin`; `FortitudoCry` / `RockCrush` / `StoneRubble`; light.bin | platform | E (L), D (unique) |
| `Village2` | Town and City | **background town missing in ours** (BG_city / BG_village clips with a visibility track each; lamps `LIGHT_01..05` and the bus on the clock), clock hands (no clip: real time), the day / dusk looks | sky, platform | C first; then B, E (L) |
| `WiiFit` | Wii Fit Studio | the trainers (`dys_trainer*`, no clip; `trainer_common` 60 bones 201 frames drives them): static in ours; effect set rotates (pivot UV) | studio | H (M/L) + A (S) |
| `Wily` | Wily Castle | blinking lights (`light_tenmetu`: clip + 4 visibility tracks), gear and castle clips play; castle `effColorGain` glow; light shafts are present | castle, beams | A+B (S/M) |
| `Windyhill` | Windy Hill Zone | plants / grass clips play; plant visibility (2 tracks) | most | B (S) |
| `Wrecking` | Wrecking Crew | sky scroll (`stc_sky` UV, 19201 frames) | static sky | A (S) |
| `Wufu` | Wuhu Island | airship and cruiser follow 19 `Path*_*.bin` routes; the `dys_Mii/Dog/Disk/JSK` set clips play but are anchored by code; water UV (5 tracks), gain on the cruiser, lens flare, bloom in the game's frame | island, volcano, board (our frame is close) | A (M), E (L), F (M); STG2 meets it |
| `XDolpic` | Delfino Plaza | **water plane missing in ours** (blue void), the fountain particle at joint `Z_XDolpic_transChikei` (`always_fountain`); the plaza clip (12 nodes) plays; seagulls | plaza pieces | C (S/M), D (S) |
| `XDonkey` | 75 m | DK and fireballs are 0K carriers (code), DK gain | girders | E (L), low value |
| `XEmblem` | Castle Siege | the smoke and fire all over the castle: 12 `always_*` sets (Kemuri*, LampFire, Ishi); flags wave (MTA of a kind we do not parse); the sun clip | tower, flags clip | **D (M), the biggest particle gap per form** |
| `XFzero` | Port Town Aero Dive | the course's visibility states (20 + 30 tracks: ours draws all), normal-map scroll | machines posed | B (S/M) |
| `XHalberd` | Halberd | cloud background scroll (`stc_Background`: 6 UV tracks), jet glow; clips play | ship | A (S) |
| `XKart` | Mario Circuit (Brawl) | the item-icon sets (no clip), Heyho / tree clips play; `Carspin` (unique, car crash event) | track, clips | E (icons: S) |
| `XMansion` | Luigi's Mansion | nothing in the data (rain / lightning would be code or post) | complete | G (post) at most |
| `XNorfair` | Norfair | embers (`Hinoko`, locator `hinoko_eff01`), prominence, smoke, wall, waves (`Wave*` = hazard); heat haze and lava glow in the game's frame are lighting / post | lava columns and floor clips play (frame) | D (M), G |
| `XOldin` | Bridge of Eldin | sky and sunlight UV drift, lightmap | static | A (S) |
| `XPalutena` | Skyworld | cloud floor drift (`Ukishima` + `XPalutena` normal-map UV), sun shaft gain | static | A (S) |
| `XPirates_f` | Pirate Ship | the ship's 91 visibility tracks (parts, cannons, damage), wave and wind UV, rain (`PtcStgPiratesRain`, locator `eff_Rain`), ship spray (`eff_ShipShibuki` carrier, scale 4) | ship, wave clip plays | B (M) + D (M) |
| `XStadium` | Pokémon Stadium 2 | the big screen's colour cycling (`AuroraVision` effColorGain, 47271 frames), search lights clip plays | arena | A (S) |
| `XStarfox` | Lylat Cruise | `always_SpaceEnkei` (a rotating space of particles, carrier `SpaceMainRotate`), `BattleShipEnkei`, explosions (unique); Arwing visibility (18 tracks); the 5 clips play | space, platform | D (M) + B |
| `XVillage` | Smashville | river / water UV (7 tracks, normal B), sky gain, day / night and taxi (code); villagers are code's | day look | A (S) |
| `XenoBlade` | Gaur Plain | **our frame is a night sky only** (the game's day sky with the far Bionis scene; 9 MTA sets with visibility tracks and gain: day / evening / morning / night layers by the clock) | island | B (M) then the time-of-day choice (E, tier 4) |
| `YoshiU` | Woolly World | curtain cloth UV scroll, windmill / grass clips play | most | A (S) |

(`XMarioPast`: not offered, no collision.)


## 5. The game's side: what was measured

Cemu, hidden, muted, behind `tools/cemulock.py`; `probes/cemu/run_probe.py` with a script that has `stage kindN`, two idle
fighters, `--probe-arg shottrigger=PATH@420` and `CEMU_DRAWLOG_*` (`FRAMES`, `STEP=60`: two frames a second apart). One run is 22 to 40 s.
Enum values 3 to 46 are the base game's stages (the sheet's captions are the enum: 3 Galaxy, 4 Mushroom Kingdom U, 5 Mario Circuit
(Wii U), 6 Luigi's Mansion, 7 Delfino, 8 Mario Circuit (Brawl), 9 Jungle Hijinxs, 10 Kongo Jungle 64, 11 Skyloft, 12 Bridge of Eldin,
13 Pyrosphere, 14 Norfair, 15 Woolly World, 16 Yoshi's Island, 17 Great Cave, 18 Halberd, 19 Lylat, 20 Orbital Gate, 21 Kalos, 22 Stadium 2,
23 Port Town, 24 Garden of Hope, 25 Coliseum, 26 Castle Siege, 27 Gamer, 28 Onett, 29 Smashville, 30 Town and City, 31 Palutena's Temple,
32 Skyworld, 33 Wuhu, 34 Pilotwings, 35 Wii Fit Studio, 36 Boxing Ring, 37 Gaur Plain, 38 Temple, 39 Duck Hunt, 40 Wrecking Crew, 41 75 m,
42 Flat Zone X, 43 Wily Castle, 44 Pac-Land, 45 Windy Hill, 46 Miiverse; identified by eye). Values past 46 give a fallback stage
(the sheet's 47 to 95 are one frame of the same place): **the DLC stages (Suzaku, Dream Land 64, Peach 64, Hyrule 64, Pirate Ship, Super Mario
Maker, Midgar, Umbra) cannot be had by the direct setup**, so those nine forms have no game frame in this survey (their rows come from the
data and from ours only).

Draw log (the first logged frame, draws of the TV frame; "instanced" = a draw with more than one instance: the particle emitters, since the
game integrates them on the GPU, `effects.md` section 2):

| stage (normal form) | draws | instanced draws (emitters) | stage's bank |
|---|---|---|---|
| Wuhu Island (33) | 259 | 0 | none |
| Skyworld (32) | 246 | 0 | none |
| Garden of Hope (24) | 272 | 0 | none |
| Norfair (14) | 216 | 4 (2 programs) | 6 sets (embers, smoke, prominence) |
| Delfino Plaza (7) | 360 | 2 | `always_fountain` |
| Castle Siege (26) | 184 | 8 (3 programs) | 12 ambient sets |
| Boxing Ring (36) | 338 | 5 (2 programs) | torches, strobes, dust |

So the bank's own draws are 1 to 4 per cent of a frame; the rest of what is missing is model animation, material animation and
lighting. The attribution is by count and by the stage banks' `always_` sets; individual draws could not be named (the draw log has
content hashes, not set names).

**What it would take to match the camera exactly** (the known slow part): the Omega form's camera is the FD one (camera box
l -180, r 180, t 130, b -60), the normal form's is the stage's own camera parameters in `param/<Name>_stprm.bin` (unread), and the
probe cannot record an Omega form. The honest route is the one the Ultimate lessons use: record the game with the probe on
Final Destination (the only Omega-shaped stage it can ask for, `end`), and for each stage set `SM_MATCH_CAMERA` from
the stage's own recorded camera (`tools/camrec.sh`) on both sides. Not needed for the survey; needed before judging a fix by a pixel
difference. Until the probe can ask for an Omega form, a fix is checked against the normal form's frame by eye (scenery, motion, particles),
not by overlay.

## 6. The census (generated: `tools/sm4/s4bgcensus.py`, tier 3)

Columns: sets by prefix (`stc_` static, `dyr_` / `dys_` animated by the stage clock or code), sets with a clip longer than a frame, of those
the ones with a near-empty mesh (< 1 KB NUD: locator / effect carriers), `dyr` / `dys` sets with no clip (moved by code or static), sets with
UV tracks / with gain tracks / with visibility tracks (and the number of visibility tracks), the stage bank's `always_` sets / other sets,
`animation/*.bin` other than the light (path animations), lens flare.

| form | sets (stc/dyr/dys) | skeletal clips (>1 frame) | locator-only dyr (no mesh) | dyr without clip | MTA: uv / gain / vis | stage effect bank (always / other sets) | path.bin etc | lens flare |
|---|---|---|---|---|---|---|---|---|
| 64Jungle | 3/2/0 | 2 | 2 | 0 | 0 sets / 0 sets / 0 sets (0 tracks) | - | - | - |
| Angeland | 8/0/0 | 0 | 0 | 0 | 4 sets / 0 sets / 0 sets (0 tracks) | 2 / 2 | - | - |
| Assault | 4/5/0 | 5 | 3 | 0 | 0 sets / 2 sets / 1 sets (3 tracks) | 0 / 3 | 1 (path.bin...) | yes |
| BattleField_f | 9/11/0 | 11 | 1 | 0 | 5 sets / 10 sets / 0 sets (0 tracks) | 1 / 1 | - | - |
| Cave | 4/0/0 | 0 | 0 | 0 | 1 sets / 0 sets / 0 sets (0 tracks) | - | - | - |
| Colloseum_f | 5/0/0 | 0 | 0 | 0 | 0 sets / 0 sets / 0 sets (0 tracks) | - | - | - |
| DKReturns | 7/0/0 | 0 | 0 | 0 | 0 sets / 0 sets / 0 sets (0 tracks) | - | - | - |
| DuckHunt | 8/0/0 | 0 | 0 | 0 | 0 sets / 0 sets / 4 sets (24 tracks) | - | - | - |
| DxOnett | 1/1/0 | 1 | 0 | 0 | 0 sets / 0 sets / 0 sets (0 tracks) | - | - | - |
| DxShrine | 3/0/0 | 0 | 0 | 0 | 0 sets / 0 sets / 0 sets (0 tracks) | - | - | - |
| DxYorster | 3/3/0 | 3 | 1 | 0 | 0 sets / 0 sets / 0 sets (0 tracks) | - | - | - |
| Galaxy | 6/8/0 | 8 | 0 | 0 | 2 sets / 0 sets / 0 sets (0 tracks) | 1 / 1 | - | - |
| Gamer | 3/3/0 | 3 | 1 | 0 | 1 sets / 0 sets / 1 sets (5 tracks) | - | - | - |
| Gw3 | 1/0/0 | 0 | 0 | 0 | 0 sets / 0 sets / 0 sets (0 tracks) | - | - | - |
| Hyrule64_f | 2/0/0 | 0 | 0 | 0 | 0 sets / 0 sets / 0 sets (0 tracks) | - | - | - |
| Kalos | 5/0/0 | 0 | 0 | 0 | 1 sets / 0 sets / 0 sets (0 tracks) | - | - | - |
| MarioKart | 16/1/0 | 1 | 0 | 0 | 3 sets / 0 sets / 2 sets (116 tracks) | - | 2 (F_idou_O_OBJ_O_HIR.bin...) | - |
| MarioMaker_f | 5/28/0 | 24 | 16 | 4 | 0 sets / 0 sets / 0 sets (0 tracks) | 0 / 5 | - | - |
| MarioU | 6/1/0 | 1 | 0 | 0 | 3 sets / 0 sets / 0 sets (0 tracks) | - | - | - |
| Metroid | 3/0/0 | 0 | 0 | 0 | 3 sets / 1 sets / 0 sets (0 tracks) | 0 / 11 | - | - |
| Midgar_f | 2/2/0 | 0 | 0 | 2 | 0 sets / 3 sets / 0 sets (0 tracks) | 0 / 1 | - | - |
| Miiverse | 5/3/0 | 3 | 1 | 0 | 0 sets / 0 sets / 2 sets (2 tracks) | - | - | - |
| Pacland | 0/1/0 | 1 | 0 | 0 | 0 sets / 0 sets / 0 sets (0 tracks) | - | - | - |
| PeachCastle64_f | 2/0/0 | 0 | 0 | 0 | 0 sets / 0 sets / 0 sets (0 tracks) | - | - | - |
| PikminU | 4/1/0 | 1 | 0 | 0 | 1 sets / 0 sets / 0 sets (0 tracks) | - | - | - |
| Pilotwings | 7/9/0 | 9 | 2 | 0 | 1 sets / 2 sets / 3 sets (15 tracks) | - | 1 (path.bin...) | yes |
| PunchOut | 17/3/0 | 3 | 0 | 0 | 6 sets / 0 sets / 5 sets (8 tracks) | 3 / 6 | - | - |
| PunchOut2 | 17/3/0 | 3 | 0 | 0 | 6 sets / 0 sets / 5 sets (8 tracks) | 3 / 6 | - | - |
| Pupupuland64_f | 3/7/1 | 8 | 6 | 0 | 0 sets / 0 sets / 0 sets (0 tracks) | - | - | - |
| Skyward | 10/2/0 | 2 | 1 | 0 | 4 sets / 2 sets / 0 sets (0 tracks) | - | 1 (path.bin...) | - |
| StreetFighter_f | 4/5/0 | 5 | 0 | 0 | 0 sets / 0 sets / 1 sets (7 tracks) | 0 / 1 | - | - |
| Umbra_f | 3/3/10 | 12 | 1 | 1 | 1 sets / 2 sets / 0 sets (0 tracks) | 0 / 5 | 1 (path.bin...) | - |
| Village2 | 8/12/0 | 8 | 0 | 4 | 1 sets / 0 sets / 3 sets (8 tracks) | - | - | - |
| WiiFit | 6/0/3 | 1 | 1 | 2 | 1 sets / 0 sets / 0 sets (0 tracks) | - | - | - |
| Wily | 6/6/0 | 6 | 2 | 0 | 0 sets / 1 sets / 1 sets (4 tracks) | - | - | - |
| Windyhill | 4/2/0 | 2 | 0 | 0 | 0 sets / 0 sets / 1 sets (2 tracks) | - | - | - |
| Wrecking | 2/0/0 | 0 | 0 | 0 | 1 sets / 0 sets / 0 sets (0 tracks) | - | - | - |
| Wufu | 9/5/7 | 11 | 0 | 1 | 4 sets / 3 sets / 1 sets (8 tracks) | - | 18 (Path10_1.bin...) | yes |
| XDolpic | 1/3/0 | 3 | 0 | 0 | 0 sets / 0 sets / 0 sets (0 tracks) | 1 / 0 | - | - |
| XDonkey | 1/3/0 | 3 | 3 | 0 | 0 sets / 1 sets / 0 sets (0 tracks) | - | - | - |
| XEmblem | 4/1/0 | 1 | 1 | 0 | 0 sets / 0 sets / 0 sets (0 tracks) | 12 / 4 | - | - |
| XFzero | 1/3/0 | 3 | 0 | 0 | 1 sets / 0 sets / 3 sets (51 tracks) | - | - | - |
| XHalberd | 2/2/1 | 3 | 0 | 0 | 2 sets / 1 sets / 0 sets (0 tracks) | - | - | - |
| XKart | 6/9/0 | 5 | 0 | 4 | 0 sets / 0 sets / 0 sets (0 tracks) | 0 / 1 | - | - |
| XMansion | 2/0/0 | 0 | 0 | 0 | 0 sets / 0 sets / 0 sets (0 tracks) | - | - | - |
| XNorfair | 3/2/1 | 3 | 0 | 0 | 0 sets / 1 sets / 0 sets (0 tracks) | 0 / 6 | - | - |
| XOldin | 3/0/0 | 0 | 0 | 0 | 2 sets / 0 sets / 0 sets (0 tracks) | - | - | - |
| XPalutena | 4/0/0 | 0 | 0 | 0 | 2 sets / 1 sets / 0 sets (0 tracks) | - | - | - |
| XPirates_f | 5/4/0 | 4 | 1 | 0 | 3 sets / 4 sets / 1 sets (91 tracks) | 0 / 11 | - | - |
| XStadium | 4/1/0 | 1 | 0 | 0 | 0 sets / 1 sets / 0 sets (0 tracks) | - | - | - |
| XStarfox | 0/5/0 | 5 | 1 | 0 | 0 sets / 0 sets / 1 sets (18 tracks) | 4 / 1 | - | - |
| XVillage | 9/3/0 | 3 | 0 | 0 | 1 sets / 1 sets / 0 sets (0 tracks) | - | - | - |
| XenoBlade | 12/0/0 | 0 | 0 | 0 | 1 sets / 7 sets / 5 sets (7 tracks) | - | - | - |
| YoshiU | 4/0/4 | 3 | 0 | 1 | 1 sets / 0 sets / 0 sets (0 tracks) | - | - | - |

## 7. Reproduce

```sh
sm4shtool IMG ls stage/end > end_ls.txt                      # the listing; extract the .mta / .omo / .xmb / animation / effect files beside it
tools/sm4/s4bgcensus.py end_ls.txt DATA_DIR [--json OUT]     # the per-form census (section 6)
# game side: probes/cemu/build.sh OUTDIR; probes/cemu/run_probe.py SCRIPT OUT.jsonl --ticks 560 --hidden --build-dir OUTDIR \
#   --probe-arg shottrigger=DIR/go@420   with CEMU_DRAWLOG_DIR=DIR CEMU_DRAWLOG_TRIGGER=DIR/go CEMU_DRAWLOG_FRAMES=2 CEMU_DRAWLOG_STEP=60
#   and a script with "fighters mario fox", "stage kind<N>", "items off" (probe: SM4SH_PROBE_STAGE_TABLE=1 prints the name table).
# ours: smashengine --library EMPTY --log-dir DIR --games sm4sh --no-pads --quick --game sm4sh --stage <Folder> --screenshot out.png --ticks 420 --headless
```

Scratch files, not in the repo (`/tmp/smashengine/pb_s4_bgsurvey/`): `ours_sheet_0..4.jpg` (ours, every form at tick 260, 12 to a sheet,
alphabetical by folder), `sweep/k*.jpg` with `gsheetA_*.jpg`, `gsheetB_*.jpg`, `gsheetC_0.jpg` (the game's normal forms, enum 3 to 46),
`sbs_sheet_1..3.jpg` (game | ours, 17 stages), `census.json`, `perform.txt` (per set), `effdump.txt` (the banks and locators).


## 8. Mechanism D done: the stage effect banks in a match (PB-S4-BGFX, 2026-11-29)

`sm4sh_vfx` (sm4sh_vfx.h, claims sm4sh.stage.ambient-sets and sm4sh.stage.locator-type) now loads the match's stage bank
(`stage/<kind>/<Name>/effect`) with the stage and starts its ambient sets at the places `effect_locator.xmb` gives: a fixed point of
the stage's world, or a bone of a model folder followed on the stage's clock (`sm4sh_stage_joint_*`, the baked parts' own bone
and clip). The sets are requests through the shared effects layer (one event per locator and start, so rollback confirms or
cancels them like any effect); an endless set starts once, a finite one again when it ends; the whole bank goes with the match. Nothing
in the sim changed.

**Which sets run by themselves** (tier 4: the stage module's code decides; this is the rule the data and the game's draw logs support): the locators of
an `_always_` set, and the locators of type 1; only section 00 of a multi-section stage (`Ptc<Stage>_NN_`: Castle Siege's
sections 01 and 02 are later phases); an `_Hi` set is skipped when its base set exists; Midgar's lone smoke set; Boxing Ring's dustA
(no locator: the origin). The stage's own events (the `unique_` sets: hazards, impacts, weather) are not played.

Emitters with a live particle at once, ours / the game's instanced draws (the survey's draw logs and this task's, normal form at match
tick 420; one instanced draw = one emitter with particles):

| form | sets played | ours | game | note |
|---|---|---|---|---|
| Castle Siege `XEmblem` | Ishi, KemuriB, KemuriC (section 00) | 8 | 8 | the 12 ambient sets of the survey were 3 in section 00: the lamps (01) and the smoke (02) are later phases |
| Norfair `XNorfair` | Hinoko, Smoke (named `unique_`, locator type 1) | 4 | 4 | Prominence, Wall, Wave stay the module's |
| Delfino `XDolpic` | fountain, on the carrier's `Z_XDolpic_transChikei` bone | 2 | 2 | |
| Boxing Ring `PunchOut`, `PunchOut2` | 4 fires, dustA | 5 | 5 | strobeLight is not drawn in the game's frame |
| Pyrosphere `Metroid` | Hinoko | 5 | 5 | Taiki is not drawn |
| Mario Galaxy `Galaxy` | ship smoke, on `dyr_Mario_ship_kemuri_p_set` | 4 | 6 | two more draws: a `unique_` set the module started |
| Lylat Cruise `XStarfox` | SpaceEnkei, on `dyr_SpaceMainRotate_set` | 1 | 3 | BattleShipEnkei has no locator and all its emitters start together in ours (8 at once at frame 500): left out |
| Palutena's Temple `Angeland` | 6 Splash locators | 12 | 10 | `always_Fall` has no locator: left out; one splash is not drawn in the game (position, or culled) |
| Battlefield `BattleField_f`, Pirate Ship `XPirates_f`, Midgar `Midgar_f` | leaves, ship wake, factory smoke | 5, 5, 10 | no frame | the DLC stages cannot be had by the probe's direct setup; Midgar's `BG__smoke_001` locator names no model: at the origin, not seen in frames |

No bank names a sound: the effect tables hold flags and set / model indices only, so no ambient set has a sound of its own
(the stages' ambience is the stage module's, as the stage BGM's). Not played (mechanism E): Norfair's Prominence / Wall / Wave,
Pirate Ship's Rain, Umbra's rubble, Castle Siege's later phases, Assault's Arwing jets (carriers on the path clip), Lylat's
explosions, Mario Maker's Killer jets and clouds, Suzaku's fragments, Metroid's lasers and explosions, Galaxy's star twinkles.
Not the normal forms Jungle Hijinxs, Wuhu Island and Kongo Jungle 64 (they have no bank); Midgar's normal form shares the bank.
Frames: `/tmp/smashengine/pb_s4_bgfx/shots/` (`ba_sheet_1/2.jpg` before / after from the same binary with `SM_S4FX_NOSTAGE=1`,
`sbs_sheet_1/2.jpg` game | ours).


## 9. Mechanisms F and G: fog, lens flare, render parameters (PB-S4-BGLENS, 2026-11-29)

**Fog (done, claim sm4sh.stage.fog).** Not the 14 light.bin forms only: 44 of the 54 forms have fogged materials. The rule is the
game's stage vertex program, read from a Cemu draw log (`shaders/d6dfd3c27bf4a4e4_*_vs.glsl`): a material's `NU_fogParams`
{start, end, min, max} (max > 0) gives f = clamp(smoothstep(start, end, eye distance), min, max), and the colour mixes toward the
fog colour of the draw's light set, which is the model folder's `model.xmb` "lightset number" + 1. That colour is light.bin's
per-set fog (animated, flag byte 0 = off) or, without a light.bin, `light_set_param.bin` group 2 (17 HSV fog sets; Forge's "Fog set").
The materials' `NU_fogColor` is not uploaded (Kalos's is 0.4 x the colour the game uses). The fighters' materials have no fog.
Wuhu's {0, 30000, 0.2, 0.4} means a constant 20 % haze toward light blue on everything within a few thousand units, which the
game's frame shows on the far island. Code: `sm4sh_stage_fog_eval` (sm4sh_model.c), `sm4sh_stage_fog_apply` (models.c), the mesh
pass's `MESH_FOG_S4` (per-draw `mesh_set_draw_fog`). `SM4SH_STAGE_NOFOG=1` gives the before frame.

**Lens flare (first pass, claim sm4sh.stage.lens-flare).** `render_param.bin` group 3 field 66 turns it on (Orbital Gate, Pilotwings,
Wuhu: the same in the normal forms), fields 5..7 are the sun's world position, group 4 holds the elements {t, type, width, height};
`render/lens_flare/model.nud` has one 10-unit sprite per element. From the game's draws (Pilotwings, draws 152..161): each element is
a screen-space quad on the line through the screen's centre, `width / 960`, `height / 540` NDC per mesh unit at 16:9, type 1 turned
across the line, colour = texture x vertex colour x 2, alpha x an occlusion result, additive into a half-size buffer that is
composited over the frame. Open: the line's start is not the projected sun (Pilotwings: projected (-1.29, 0.88), flare start
(-1.02, 0.40), constant over 300 ticks while the projection moved): ours starts at the projected sun and fades by its distance
from the screen, with no occlusion. Assault's elements are tiny (0.3 to 1.0), so its flare is near invisible in both.
`SM4SH_STAGE_NOFLARE=1` / `SM4SH_FLARE_LOG=1`.

**Delfino's dark water (cause found, not fixed, claim sm4sh.stage.delfino-water).** Not light and not render_param: the water's two
materials carry `NU_diffuseColor` (0.43, 1.76, 2.85) and (0.84, 1.89, 2.75), multipliers our stage materials never read.
`NU_diffuseColor` is on every form (4.0 on most additive glows), so reading it is a pass of its own with frames per form.

**render_param.bin (research, claim sm4sh.stage.render-param).** One 1043-byte layout on all forms: shadow switches and box, four point
lights, the glare / sun (on, intensities, sizes, position, colour), a per-form look block (likely bloom threshold and a tint), a screen
fog only Mario Circuit and Mario Maker use, the effects buffer size, Skyloft-only fields, the lens flare. Only the flare's fields are read.
The biggest visible post effect in the game's frames is bloom (Wuhu, Pilotwings); we have no Smash 4 post pass: next agent, read the
post passes' shaders and uniforms from a draw log.

Frames (`/tmp/smashengine/pb_s4_bglens/shots/`): `fog_sheet1.jpg`, `fog_sheet2.jpg` (before | after | game's normal form),
`flare_sheet1.jpg` and `zoom_p.jpg` (Pilotwings' flare, before | after).
