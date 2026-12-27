# Normals, throws and specials audit: Lucario, Villager, Rosalina, Duck Hunt, Sephiroth, Ganondorf (wave 51, task 67e)

The six fighters with the fewest `sp_*` scenarios that waves 42 .. 50 had not covered (Lucario, Villager, Rosalina 18; Duck Hunt, Sephiroth, Ganondorf 19). 66 scripts (54 `sp_<fighter>_nrm_<moves>.txt` from
`tools/ult/ultnrm.py --strict --ptrace`, 12 `sp_<fighter>_w51e_<special>.txt` by hand) recorded in ONE Eden session (31 minutes of lock) after one 4-minute hold for the six idle pair recordings. Sephiroth's
stand-off search needed `ultnrm --brake 80` (his run brake is 55 ticks); Rosalina's scripts carry `#! bodies`.

First comparison: 14 of 66 equal, 12263 differing ticks; after the fixes 15 equal, 11358 differing (suite windows removed); with the arms of tools/suite.sh ("wave 51e") all 66 pass.

Specials level proposed (data/ is not edited): no change for any of the six. The twelve new specials scripts: Ganondorf's Wizard's Foot against a spot dodge and Flame Choke after it equal the game outright (0 differing);
Villager's shielded Pocket equals; the others differ in a named way (below).

| Scenario group | Differing ticks | Cause | State |
|---|---|---|---|
| Sephiroth's four grabs (sp_edge_nrm_grab_*) | 217 / 154 / 241 / 170 -> 26 / 0 / 1 / 28 | the capture motions are the high ones and the pummel / throw stop both fighters (claims ult.sword.capture-hi, ult.w51e.edge-grab-hitlag) | fixed; the rest is the jostle and the thrown fighter's facing |
| Villager's grabs (sp_murabito_nrm_grab_*) | 153 / 76 / 71 / 71 -> 148 / 71 / 66 / 66 | capture motions fixed; the pull target is 4.4 / 4.9 off (ult.w51e.murabito-grab-pull) | windowed |
| Rosalina (10 scenarios) | 3979 | the Luma's own place, clip and hit (ult.w51e.luma-attack) | windowed to the record before the first Luma hit |
| Villager's weeds and firework (2) | 915 | two articles missing (ult.w51e.murabito-articles) | windowed |
| Hit pick on a launched Fox (4) | 960 | ult.w51e.hit-pick | windowed |
| Tumble catching the ledge (3 Lucario scripts) | 242 | ult.w51e.tumble-ledge | windowed |
| Duck Hunt's smashes (2), tilts (1), shield articles (2) | 965 / 430 / 722 | ult.w51e.duckhunt-smash-box, -tilt-launch, -shield-article | windowed |
| Shields: Aura Sphere, Force Palm, Shadow Flare, Octaslash, Timber | 356 / 327 / 321 / 2 / 11 | ult.w51e.aura-sphere-shield, palm-shield, flare-shield, article-lifetime, timber-place | windowed |
| Finish-camera event, jostle first, facing, one-record steps, ghost hit, hitstun float | 258 / 506 / 625 / 1 / 100 / 35 | ult.w51e.grab-end, jostle-first, ult.w50e.victim-facing, stop-step, ghost-hit, hitstun-float | windowed |

Not covered (ultnrm found no clear stand-off, strict rule): Lucario's dash attack (best margin 0.27), up air and back air; Villager's dash attack, forward smash, up tilt, up air and back air; Rosalina's up tilt, up air and back air;
Sephiroth's forward smash; Ganondorf's forward tilt and the throws (the older sp_ganon_* scenarios have none; ultnrm found no grab stand-off). The specials of the older scenarios were not re-recorded.
