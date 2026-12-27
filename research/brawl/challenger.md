# Brawl's "challenger approaching" screen

What the game shows before the match that unlocks a hidden fighter: a red disc with the fighter's black silhouette, a siren, "A new foe
has appeared!" and "CHALLENGER APPROACHING". Read from the user's own files and the game's code, then compared with a run of the screen in
Dolphin (probe option `--challenger K`, below). The engine plays it for the special event on the stage select (research/ui/special_events.md).
Claims: `brawl.menu.challenger-*`; where ours differs: `brawl.menu.challenger-ours` (divergences.toml).

## The files

`menu/cmnwindow/challenger/Challenger01.pac` .. `14.pac`, one ARC for each hidden fighter: 01 Luigi, 02 Captain Falcon, 03 Ness, 04 Marth,
05 Mr. Game & Watch, 06 Falco, 07 Ganondorf, 08 Lucario, 09 R.O.B., 10 Jigglypuff, 11 Toon Link, 12 Wolf, 13 Snake, 14 Sonic. Each holds
two BRRES (ARC child type 2):

| Child | Model | Textures | Animations |
|---|---|---|---|
| 0, the same in every file | `MenChallenger0000_TopN`: the background, the disc, the two lines | `MenCharenger00` 384 x 32 (the first line), `MenCharenger01` 432 x 48 (the second) | CHR0, VIS0, CLR0, each `__0` (in, 60 frames) and `__1` (out, 62 frames) |
| 1, the fighter | `MenChallenger00NN_TopN`: two quads of one picture | `GmSimpleChrNN`, an I4 mask | CHR0, CLR0, `__0` and `__1` |

- The text is pictures, so the game's font isn't involved.
- The fighter is the mask drawn twice: black, and a dark red copy 0.1 behind that slides apart from it.
- Colours: red (143, 0, 0), dark red (86, 0, 0), amber (255, 172, 0).
- Camera: `menu/defaultcamera/CharacterSelect.brres` (`CharacterSelect.Wide` in 16:9): at (0, 0, 142) looking at the origin, 20 degrees.

## The timing

`sora_menu_challenger.rel`, `muChallengerApproachTask::process` (module offset 0x204):

1. Start the `__0` animations and the siren, `snd_se_Dispay_challenger_siren` (0x1EEB; the game's own spelling). It is 4.4 s long and doesn't loop.
2. When they have ended, wait for A, B or Start on player 1's pad. There is no time limit.
3. On the press play `SND_SE_SYSTEM_FIXED_L` (0x13), then the `__1` animations.
4. When those end, stop the siren; the scene is over.

There is no announcer call and no music. `sqChallenger` then changes to the match: one on one against the hidden fighter, on that fighter's stage.

Recorded, in frames of the scene: the siren at 49 (the frames before it load), A pressed at 150, its sound at 151, the siren stopped at 215, the
end at 219. So a press counts from about 62 frames after the siren starts, the way out starts 2 after the press and lasts 62, and the scene ends 3 or 4 later.

## Tabuu's silhouette

Tabuu has no such screen. His mask is made when the event loads, from his own trophy (`toy/fig/Taboo.brres`): the model in profile,
rasterised to a coverage mask (engine/frontend/import/challenger_art.c). It takes the place of Ganondorf's picture (Challenger07.pac: the largest quad), so
the game's own model, materials, colours and animations move it. Two large glow cards of the trophy are left out: as a silhouette they are plain rectangles.

## Compared

The way in was compared with the recording frame by frame: the areas of red, amber and white match at one constant offset; the way out is within about 2
frames. The siren correlates with the recording at 0.999; the recording is 3 dB louder than the engine's Brawl sounds.

## The probe

`probes/dolphin/run_probe.py --challenger K [--challenger-press F]` boots straight to the screen with hidden fighter K, presses A at frame F (0: never)
and logs each sound's start and stop.
