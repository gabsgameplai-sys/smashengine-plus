# Trophies

A bonus feature: the trophies of Melee, Brawl and Smash 4 (3D models on a stand, with a name, a series and a description) in the app's
trophy screen (FRONTEND §3.10 "The trophy screen"). Each game has a provider behind `engine/frontend/trophy.h` (list, text, model on its
stand). All data is the user's own and is read at run time; extracted assets may also be committed in the repo. Each game's section below says
where its trophies live and what is known to draw wrong.

## Melee

Reader: `engine/games/melee/melee_trophy.[ch]` (library meleerender); provider `engine/frontend/app/trophy_melee.c`.
Tests: `melee_trophy` (list, text, placement, a sample model; `--all` loads every model, the stand and the lights) and
`app_trophy_melee` (registry and provider); both skip without the game files.

**Where.** 293 `Ty*.dat` files are trophies (ids 0..292, `TyDataf.dat`'s `tyModelFileTbl`: id, archive name, joint symbol;
`tyModelFileUsTbl` swaps in five files for the US release). The rest are tables, the stand (`TyStand`), lights (`TyLight`), the screen's
panels and the info screen's models (not drawn).

**Format.** Each trophy file is an HSD archive with one public root, `Toy<Name>Model_TopN_joint`: a rigid, textured joint tree with no
animation. `melee_static_model_load` (melee_model.c) bakes it at its rest pose.

**Placement.** `TyDatai.usd` `tyInitModelTbl`: 0x24 bytes per id, `X Y Z MS SS MD` as floats at +8 .. +0x1C: the root joint's
translation, the model's scale, the stand's scale and the model's Y rotation in degrees. The stand is `TyStand.dat`'s
`ToyStandModel_TopN_joint` at scale SS, 0.25 up, with its material animation `..._ACTION_action2_matanim_joint` at frame 10 (the gold
ring). The viewer turns the parent of both. Our view does not use the game's framing: `TrophyView.fit` rescales trophy and stand to a
common height (or width, for wide ones) on y = 0.

**Lights.** `TyLight.dat`'s `ScToyLightMaster0_scene_lights`: an ambient (192) and three infinite lights, through the mesh pass's light
list. The clear colour is ours.

**Text.** `SdToy.usd` (names) and `SdToyExp.usd` (descriptions) are HSD SIS string tables: a table of offsets, each string a run of
codes ended by `0D 00`. A glyph is two bytes, a page (0x20, 0x21, 0x40) and a code; page 0x20 numbers the digits, then A..Z, then a..z,
with punctuation near its end; `03` is a line break, `01 0C r g b` a colour. Per trophy id: name = SdToy string id + 3; description =
SdToyExp string id + 3; the two info lines (a game and its release, or a fighter's two special moves) = SdToyExp strings id + 0x129 and
id + 0x24F. `TrophyInfo.series` is the two info lines joined with " / ". The Japanese archives use another encoding and are not
decoded; without the `.usd` text the models show without names.

**What draws right.** All 293 load and draw, textured, with their materials (translucent glows, the Game & Watch silhouettes, the
fighters' wireframes) and the stand in gold. **Known gaps:** no per-trophy light preset or panel behind the trophy; lights and materials
go through the same TEV approximations as the fighters, so shine is approximate; the body font has capitals only.

**The entrance's stand.** The entrance's trophy stand comes from `PlCo.dat` `pData[16]`, a different joint from `TyStand.dat`
(divergence `melee.entry.stand`), so the viewer's stand is not shared with it.

## Brawl

Provider: `engine/frontend/app/trophy_brawl.c` over `engine/games/brawl/brawl_trophy.c` (list, text, model loader; library
`brawlrender`). Claims `brawl.fmt.trophy-data`, `brawl.fmt.trophy-model`. Tests `brawl_trophy_test` and `app_trophy_brawl`, both
skipped without the game folder. Headless renders: `brawltrophyshot --out DIR --all` (hidden window, offscreen, no audio).

**Where.** `toy/fig/<File>.brres`: one static MDL0 (`Dol<File>`) and its own textures, no animation. `toy/fig/Stand.brres` is the gold
base. `toy/figdisp/` holds only the info panel's pictures, no models.

**The list and text.** `toy/fig/ty_fig_data_<lang>.dat` is a sectioned file (header: size, relocation offset and count, root count;
data from 0x20; root `tyDataList`): 0x60-byte records in collection order. Word 1 points to the file name, words 4 and 5 are the indices
of the name and series lines in `ty_fig_name_list_<lang>.msbin`, word 6 the description's index in `ty_fig_ext_list_<lang>.msbin` (a
table of big-endian offsets over UTF-8 strings; a colour code `0x12` + 6 bytes opens each description and `0x13` ends it). The provider
reads the English files and reflows the descriptions. A series line is one or two lines joined with " / " (`TrophyInfo.series` holds 64
bytes, so a few long ones are cut). The list names 544 trophies; some files in `toy/fig` (the stand, second-costume `R2` variants and a
few others) load but the list never names them.

**Placement.** The models are authored in the stand's space: stand top at y = 0, radius 6.96, axis at the origin, every trophy within
about 20 units of it. The provider draws trophy and stand with one transform (the turntable yaw about the origin) and one scale, so a
wide trophy overhangs the stand as in the game. `TrophyView.fit` normalises the scale by the trophy's height but never enlarges one
shorter than 12 units past the stand's native size. Lighting is one white directional light and an ambient.

**What draws right.** All 544 trophies and the stand load and draw through the fighters' MDL0 and TEV import: textures, alpha and
additive effect layers, skinned bodies in their authored pose, pixel-art and translucent ones. **Known gaps:** Kyle Hyde's texture-pattern
animation (AnmTexPat) is not applied; the game's trophy-room lighting and background are not drawn; only English text.

## Smash 4

**What they are.** Smash 4's trophies (the game calls them figures) are 3D models: `model/figure/<Id>/body/c00/` with `model.nud`,
`model.nut`, `model.xmb`, `model.hkt`, an (often empty) `model.mta` and, for some, a `model.vbn`. One shared
`model/figure/stand/body/c00` is the stand (the gold base: one mesh, two 128x128 textures, no skeleton). Both are modelled around the
origin with the trophy's feet at the stand's top. Claims `sm4sh.figure.model`, `.billboard`, `.xmb`, `.text`.

**Count.** 743 trophies, the same ids in `model/figure/` and in the text. 157 have a skeleton, 586 do not (the importer adds one root
bone). Variants are separate trophies with a suffix: `_v` the fighter's alternate, `_F` a Final Smash, and forms by name
(`Mario_bee`). `item/figure/fig_<Id>.nut` holds menu pictures (not drawn).

**`.xmb`.** An XMB settings file of one `model` element and no placement or scale: shadow flags (caster for a trophy, receiver for the
stand), `lightset`, offsets 0, `radius` 10. `.hkt` is a Havok tag file (physics, not read).

**Text.** `ui/message/menu.msbt` label `MmenFigN_<Id>` is the name; `ui/message/figure.msbt` has `MfigI_<Id>` (description), `MfigD_<Id>`
(the games it appears in, one per line; shown as the series line, joined with " / ") and `MfigR_<Id>` (release dates). MSBT is the usual
big-endian `MsgStdBn`: `LBL1` (hash groups of `{u8 length, label, u32 index}`) and `TXT2` (`u32 count`, offsets from the section body,
UTF-16 strings). The reader is `sm4sh_msbt_parse` (`engine/games/sm4sh/sm4sh_figure.c`). Descriptions are hard-wrapped at the game's
text width; the provider joins the lines with spaces. Only the one (English) message set is read, and the provider lists by name,
case-insensitively.

**Code.** `sm4sh_fighter_model_import("figure:<Id>")` (and `"figure:stand"`) loads a model through the fighter path; with no VBN a
one-bone skeleton is made, and meshes named `*BILLBOARD*` are hidden. The provider (`engine/frontend/app/trophy_sm4sh.c`) uploads the
trophy and, once, the stand, draws both at the origin with the Smash 4 fighters' stand-in lighting in rest pose, puts the lowest point on
y = 0 and the stand's centre on the vertical axis, and scales the shown set to `TrophyView.fit`.

**What draws right.** All 743 import and draw: characters, items, Pokemon, scenery, the Game & Watch handhelds and the 2D sprites.
**Known gaps:** effect geometry the game animates or hides is shown at rest (stray planes beside a few trophies), and meshes the game
hides through `model.mta` visibility groups are not applied; trophies modelled larger than the stand overhang it, as in the data; rest
pose only; the lighting is ours.

**Tools.** `sm4shmodeltool --figure ID [--png DIR]` dumps the stand and a trophy's NUD and NUT; `--figure all` imports every trophy and
prints the checks. `sm4shtrophyshot --img WUA --out DIR [--ids a,b | --from N --first N | --stride N] [--yaw DEG] [--no-stand]` draws a
contact sheet headless. Test: `app_trophy_sm4sh` (MSBT, list, text, import of five models; skips the image part without game data).
