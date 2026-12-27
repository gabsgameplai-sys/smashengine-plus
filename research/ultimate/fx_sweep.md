# Ultimate effects sweep: every move of every fighter (2026-12-08)

Made with `tools/ult/fxsweep.py` (how it works and how to run it: docs/porting/fx-sweep.md "Ultimate"). Each of the 86 fighters
ran its whole move list once in the game (Eden, headless, with the effect and sound logs) and once in our sim on the same
inputs, on Final Destination against a standing Mario. 29 moves each: jab, three tilts, dash attack, three smashes, five
aerials, the four specials on the ground and in the air, grab + pummel, four throws, three taunts. Release `c2453e70d`.
The data (game logs, our logs, per-move diffs) is in `$SM_CACHE_DIR/fxsweep/ultimate/`; `fxsweep.py moves FIGHTER --move M`
prints one move's rows.

Run time: 60 minutes of Eden for the whole roster (42-45 s a fighter), about 2 hours wall with our side and the
compression; diff + census + report in under a minute. Nothing was left out for time.

## Totals

| | count |
|---|---|
| moves | 2494 (86 fighters x 29) |
| moves desynced (the sim's status differs from the game's on more than 15 % of the window: left out of the effect causes) | 222 (9 %) |
| moves with no finding at all | 625 (25 %) |
| effect starts the game requested | 23661 |
| ... matched (same effect, within 3 ticks, same joint / place / turn / size) | 15028 (64 %) |
| ... matched but wrong in a field | 4714 (in sync: 4232; of these 2728 the place only, 879 the tick only) |
| ... missing in ours | 3919 (in sync: 2279) |
| effect starts only ours made | 3437 (in sync: 2605) |
| our instances alive but never drawn / never alive / naming no set | 816 / 472 / 188 |
| our instances still alive 120+ ticks, past their move | 42 |
| sounds the game played / matched / missing / ours only | 18809 / 16165 / 2644 / 2235 |
| loop sounds the game stops and ours never does | 41 (4 in windows in sync) |

### Totals 2026-12-19 (R4-UFX-SWEEP: our side re-run for all 86 on release be24d9b53, the same game logs)

The game logs are the 2026-12-08 recordings with PB-W-UFX-CONTACT's 15 re-recorded fighters (game requests 23656, not 23661). "base" is
release as it stood (every group's fixes of 2026-12-08 .. 12-10 and the PT1219 waves in it); "after" is this task's branch.

| | 2026-12-08 | 2026-12-19 base | 2026-12-19 after |
|---|---|---|---|
| moves desynced | 222 | 136 | 136 |
| moves with no finding at all | 625 | 1504 | 1530 |
| effect starts matched | 15028 | 20248 | 20553 |
| ... matched but wrong in a field | 4714 | 1173 (in sync 860) | 868 (in sync 582) |
| ... missing in ours | 3919 | 2235 (in sync 1211) | 2235 |
| effect starts only ours made | 3437 | 1400 (in sync 820) | 1400 |
| our instances alive but never drawn / never alive / naming no set | 816 / 472 / 188 | 43 / 15 / 198 | 43 / 15 / 28 |
| our instances still alive 120+ ticks past their move | 42 | 92 (SYS_DEAD's blast, the respawn platform, the electric flight smoke: legit lives longer than the window) | 92 |
| sounds matched / missing / ours only | 16165 / 2644 / 2235 | 17584 / 1229 / 862 | 17600 / 1213 / 877 |
| loop sounds the game stops and ours never does | 41 | 34 | 34 |

"Moves" below counts fighter-moves (of 2494). A move can be in several groups.

**What was left, ranked (2026-12-19 base, moves / rows):** sound missing 303 / 478 (the slip spark's sound 0x0e6bb056af 86, Pikmin's HARISEN hits 44,
the cliff catch voice 27); a weapon's request missing 173 / 479 (per weapon, the sim's articles); sound ours only 149 / 280; the fighter's own effect
missing 101 / 160; script / status place 89 / 194 and turn 45 / 237 (random ranges, below); ends by kind 82 / 145; SYS_SLIP_SPARK 76 / 82;
still alive 59 / 68; unresolved sets 51 / 176 (swap fighters, below); wrong tick 94 / 216 (the sim's, group 7).

*R4-UFX-SWEEP (2026-12-19), three presentation causes:*
- *Random ranges never applied (script place / turn groups): a placed EFFECT's six random ranges (claim ult.vfx.effect-frame-flag) were parsed into
  the event's words 13 .. 18, but the event carried 13 words, so no request was ever jittered (SYS_ATTACK_IMPACT's 360-degree spin on every jab hit,
  the smash flashes' offsets). EFFECT_FOLLOW_RND's ranges were not read at all; its requests carry the drawn values in the game's log, which put the draw
  at +- half each range (Bowser Jr.'s SYS_SPIN_WIND_S, ranges 3 2 2 / 10 360 10: 12 of 12 angles within +- 5; claim ult.vfx.follow-rnd-range). Both now
  reach the instance; the bury smokes' turn is a 360 range about y the same way. Our rows log the ranges (`rr`) and the diff compares by them. Wrong
  1173 -> 980 (SYS_SPIN_WIND / _S 113 -> 9 rows, SYS_MERIKOMI_SMOKE / 2 77 -> 4).*
- *Swap fighters' packages (unresolved group): Pyra / Mythra and the Pokemon Trainer's Pokemon ask their partners' sets after a swap (ELIGHT_PHOTON_SWORD
  on Pyra's sword, PFUSHIGISOU_TANEMG on Squirtle's slot, PTRAINER_CHANGE_OUT): those packages are loaded with the fighter's now (claim
  ult.vfx.swap-packages). Unresolved 198 -> 28 rows, wrong 980 -> 868. Left: koopa sb 0x0cde172c89, palutena throws 0x1412c95d26, simon / richter sb
  0x0fdcd0814c (in no fighter package), cloud jab 0x031ed91fca (a joint hash read as the effect: an argument shift).*
- *IS_RANDOM in sound scripts (sound group): 131 sound scripts gate a sound on macros::IS_RANDOM(n); the sound thread read it as false, so e.g. every
  fighter's cliff catch voice (vc_<fighter>_cliffcatch, IS_RANDOM(2): the game's Mario spoke on 29 of 50 catches) never played. Now one in n by a stateless
  hash (claim ult.audio.sound-is-random). Sounds matched 17584 -> 17600; the gated plays are a draw on both sides, so about half stay "missing" / "ours only".*
- *Looked at, not fixed. SYS_SLIP_SPARK + its sound 0x0e6bb056af always come together (64 of 3113 hits in the logs): never with a trip-rate box (those
  trip: 8), never on THROWN / tumble / FALL victims; 2.4 % of hits on WAIT, 3.5 % on DAMAGE, 4 % on DAMAGE_AIR. The sound is played by SoundModule's slot
  +0x58 (main 0x4cea90) when byte 0x37 of the structure at its argument's +0x28 is set; the spark is the battle object's virtual 0x3fd310. Who sets that
  byte is not found: a fitted chance would be the fallback. se_common_throw_02 (14) is the soundlog's nested-wrapper count (the throw's play_hit_se on
  port 1 and its play_se on port 0, ours plays it once on port 0). Pikmin's HARISEN hits are the Pikmin's attribute (another task's item).*
- *Level 3 (sidebyside sp_cloud_hit 336-348, /tmp/smashengine/R4-UFX-SWEEP/cloud_after.png): the swooshes, the hit sparks and the smoke are on both
  sides in place; ours shows a long green streak toward the lower left at 336 and 348 that the game does not, and at 348 the game's big yellow-green arc
  is drawn by ours as a smaller burst. Not chased here (a look group for the next round).*

## Cause groups, ranked by moves

Each group: what the rows show, example moves, where the code is, and a fix estimate (S: a day or less, M: a few days,
L: a week or more, ?: needs research first).

### 1. Hit spark place: 974 moves (2849 rows)
Every `SYS_HIT_*` request the hit code makes is placed differently from the game's: median 2.8 units off, 90th percentile
5.7, `SYS_HIT_RUSH` (multi-hits) 7.6. The offset has no bias (mean dx / dy / dz -0.19 / -0.16 / 0.12): it is not a constant
frame error but a different point, the game's contact point (the hitbox / hurtbox overlap, claim ult.vfx.hit-shock: "the
victim with the contact point") against our hitbox-based one. Examples: donkey/dtilt (4.4 units), donkey/ub (Spinning Kong,
4-10), mario/jab (1.6). Code: the house's hit event contact (`HitEvent`, `ULT_EV_GHOST_*`) and `ult_vfx.c` hit start.
Fix: M (compute the contact the way the game's hit code does; the shock / sweat / cut-shock sets follow the same point).
**Done (PB-W-UFX-SPARK, 2026-12-08): 974 -> 136 moves, 2849 -> 263 rows.** Two causes. (1) Our contact was the hitbox sphere's
point toward the hurtbox; the game's is the hit loop's pair contact (claim ult.vfx.hit-contact, main sub_51ee70 / sub_51d780),
now `ult_vfx_hit_contact`. On the probe's own boxes it gives the cut / sting places (no offset) to 0.05 in 561 of 600 hits.
(2) Most of the "no bias" spread was the random offset (claim ult.vfx.hit-rand-ofs, +-2 / rush +-7 in x and y), drawn by an
RNG the sim does not keep: our rows now log the offset (`ofs`) and the diff checks the game's place against our contact inside the
offset's box. Left: SYS_HIT_SWEAT (51 rows, its own place, not this task), weapon hits (Bayonetta's bullets, Mega Man's and
the fireballs' sets) and fighter pairs where the sim's boxes or named pair differ from the game's.
*PB-W-UFX-SWEAT (2026-12-09, our side re-run on release 342811743 before and after, the same game logs): a weapon gone in its hit kept only its box's end
centre, so the spark sat at the end of its sweep: Bayonetta's bullets (15 units a frame) 12 units past the game's. The ghost now keeps the box's previous
centre (HIT event slot 2) and the contact is taken along the sweep (claim ult.vfx.hit-contact): bayonetta/nb 6 -> 0 rows; hit sets' wrong place (sweat
left out) 215 -> 209 rows, 98 -> 97 moves. The sweat's own place is the spark's (below). Left: fighter pairs, chiefly the first hit tick of the forward tilts
(captain, kamui, koopajr, younglink, buddy, dedede at 468 / 469: the game's place 6-11 units further toward the dummy), Luigi's Cyclone's last hit (22),
Squirtle's air Water Gun (8, a push), Pac-Man's pummel (8): not weapon sparks (Mega Man's ftilt lemon is a fighter box in the sim's log too).*
*PB-W-UFX-CONTACT (2026-12-09, private outs, release 64c7633fc + SWEAT; our side run with the same base sim and then the new one): the contact rule was
not the cause of the fighter-pair rows left. The forward tilts' first hits met a dummy that the probe's place had left sliding: placed out of the jab's
tumble, Mario kept the gravity energy's fall speed, which the ground turned into a slide of about 10 units (x -17.3 at the hit against the mark -7), so the
game's ftilt met him with its tip box (Captain Falcon: hitbox 2, 11.34 %) where ours met him at the mark with hitbox 0. The probe's place now clears the
gravity energy too (claim ult.playtest.place-damage-energy) and the 15 fighters whose game run had a slide were run again (buddy captain dedede edge kamui
koopajr littlemac pacman pickel reflet richter ridley simon tantan younglink). Luigi's Cyclone (the 368 pull's side) and Squirtle's air Water Gun (the push)
are sim gaps of the victim's place (divergences ult.luigi.cyclone-pull-side, ult.pzenigame.watergun-air-push); Pac-Man's pummel's dummy stands apart after
the tether's pull. `fxsweep.py diff` now tells these apart: a hit row whose victim stands more than 1 unit from the game's on that record gets `apart` and
its own group ("the victim stands elsewhere in the sim"); `states/` keeps each port's place per tick for it. Counts (in-sync windows, hit sets' wrong place
rows / moves): before 235 / 97; new code on the old game logs 235 / 97 (no place change from the code); new code on the re-run logs 210 rows, of them 41
(13 moves) "victim elsewhere" and 169 (78 moves) left for the contact. Totals before -> after: matched 17411 -> 17425, missing 1502 -> 1487, ours only
1198 -> 1192, wrong 2132 -> 2111, windows with no finding 1099 -> 1106.*
*PB-W-UFX-CUTSETS (2026-12-09, private outs; the shared game logs refreshed with CONTACT's 15 re-runs first; before = release 0cb639ea6 + CONTACT,
after = the same with this change, the same game logs): the 169 rows / 78 moves left were grouped by replaying the contact rule on both sides' own boxes.
Finding first: the game's place is the rule's on the boxes of the record AFTER the fx log's tick (the one-record shift: our row's tick); on those boxes
the rule gives the game's place exactly for every row with fighter boxes, and ours gives ours exactly on our record. So the rule is not the cause: the
boxes are. Groups (rows / moves, by the record's hit events and both traces): a weapon's hit 53 / 27; the victim's motion differs at the hit (a damage
motion's variant, damage_hi_3 against damage_n_3 ..., or a Wait idle variant: the game's Mario plays wait_3 after the window's place) 33 / 13; the same
pair named, the victim's hurtboxes 1-7 units off with the same motion and frame (the pose's blend from the previous motion) 19 / 9, the attacker's or both
13 / 7; the game names another hitbox / hurtbox than the sim's pick 24 / 12; no hit event on our record (our hit a tick apart) 16 / 7, on the game's 11 / 7.
All but the weapons are the sim's (pose, damage motion, pair pick: claim ult.hit.hurtbox-pick), not presentation. Fixed, the largest presentation
part of the weapon group: a weapon's FIRST record was taken unswept, where the game sweeps it from the safe-position point its pos_prev shows (claim
ult.w52b.spawn-pos-prev; the sim's own hit test keeps the point test there). Link's boomerang sweeps 14 units on its first record: the game's spark
-4.86, the sweep's contact -4.09, our unswept box -10.84. Now `ult_hb_contact_from` (ult_hit.h) for live boxes and the ghost's GHOST_PREV. Rows
169 / 78 -> 156 / 71 (duckhunt/sb, edge/nb, gekkouga/nb, koopa/nb, link/sb, link/sb_air, toonlink/sb_air; none new). Left in the weapon group (42 / 21):
weapons whose sim box or damage differs (Link's arrow logs 4.51 against the game's 5.04), the game trace's items without boxes, Snake's / Mega Man's
shells. Totals before -> after: matched 18351 -> 18360, wrong 2492 -> 2485, missing 2813 -> 2811, ours only 1844 -> 1835; sounds matched 17385 -> 17387.*
*PB-W-UFX-SPARK, second pass (2026-12-10, private outs; release 9b54da6a0 before and the same with this change after, the shared game logs, our side of all 86
fighters in 8 shards, 54 s). (1) The rotation: the largest hit-spark group was "wrong rot: hit spark roll", 821 moves / 1347 rows, the game's (0, 0, z) on every
non-framed set against our (0, 0, 0). Lifted: the hit-effect request (main sub_3fb290, from sub_3fd0b0 after the offset's sub_3fd370) takes the effect RNG's
next draw x 2^-32 x 2 pi as the rotation's z (claim ult.vfx.hit-rotz-roll); the cut / sting / shock sets keep their hit frame. Ours drew that turn inside the
instance from its seed; it is now drawn per hit (ult_vfx_hit_rotz, the offset's hash, a fourth axis), logged on the request (`roll`) and used by the hand-made
hit drawer in place of the seed's (the same spread on screen). The diff compares a rolled z by its range as it does the offset: 821 / 1347 -> 0. The
SYS_HIT_ICE_SHOCK rows logged (0, 0, 0) where the set is drawn (0, -+90, 0): the log now says what is drawn ("wrong rot: hit" 78 -> 61 rows, 29 -> 27 moves).
(2) The place, re-split on this base (the contact rule on each side's boxes of record t + 1, tools of CUTSETS): 162 rows / 74 moves in sync windows plus 21 / 10
"victim elsewhere". Sim, not the contact: the victim's damage motion or Wait variant differs 33 rows / 13 moves, the same pair with boxes 0.5+ apart (pose blend,
the attacker's frame) 32 / 15, another hitbox / hurtbox named (ult.hit.hurtbox-pick) 24 / 12, the hit a record apart (no hit event on one side's record) 27 / 15.
Weapons 46 / 22: most are the same pick (the game names hurtbox 7 or 1 where the sim names 0 or 8: sheik nb_air, zelda db, edge db, ness sb, simon / richter db)
or a weapon box the sim moves elsewhere (rockman db, rosetta ftilt, snake db_air); 12 rows / 7 moves (diddy nb, link nb, toonlink nb, sheik nb_air, samusd sb,
pzenigame nb_air, fox uthrow) are projectiles gone in their hit whose boxes the game's trace does not log, ours 1.3-5 units further along the flight: not
decidable from the logs. No presentation cause left in the place group; the sim's are PB-W-U-DESYNC4's side. Totals before -> after: matched 18756 -> 20125,
wrong 2514 -> 1145, missing 2386 -> 2386, ours only 1442 -> 1409, moves with no finding 1005 -> 1503; sounds unchanged (17514 matched). Our traces and hit logs
are byte-equal before and after (samus, the beam's fighter).*

### 2. Our duplicate of a matched start on the same tick: 437 moves (479 rows)
Almost all `SYS_DOWN_SMOKE` (415): on a knockdown the game asks once, ours twice on the same tick (a script request and a
status-code request; `fxreq_dup` in ult_vfx.c does not catch the pair). Also Samus's / Dark Samus's grab beam lightning
(12 + 12). Examples: metaknight/jab (406), bayonetta/dash. Fix: S (widen the duplicate test to this pair).
*Fixed (PB-W-UFX-SMOKE): the hand-made copy is gone (the DOWN motion's script asks it) and a house copy yields to a script start; 437 -> 41 moves
(left: a status-code SYS_FLYROLL_SMOKE a record early on the throw's hit, Samus's beam, MERIKOMI).*
*PB-W-UFX-ENDS (2026-12-09) (our side re-run on release 906e35d88 before and after, the same game logs; counts in moves in sync / rows as `issues()` files them): 41 -> 17 moves, 79 -> 55 rows. The early SYS_FLYROLL_SMOKE (19) was the finish camera's dry-run hit
running the victim's interpreted DAMAGE_FLY with the cosmetic events on (claim ult.grab.finish-camera-quiet); SYS_MERIKOMI (5) the hand copy beside the bury status code's
own (claim ult.vfx.bury-effect-data). Left: Samus's / Dark Samus's beam (12 + 12 + 3 x 4), Byleth's AXEFLARE (3 x 3).*
*PB-W-UFX-SPARK (2026-12-10, the same runs as group 1's second pass): 17 -> 11 moves, 54 -> 21 rows. Samus's / Dark Samus's beam: the sim makes the beam
article since ult.props.grab-articles (2026-12-01), so its effect scripts were walked twice, by the owner's motion window (derive_follow_art, claim
ult.vfx.follow-fx-only) and as a weapon (derive_art_scripts): every throw's GBEAM, _FLASH and four _LIGHTNING on the same tick on the fighter and on the
article. The weapon walk now skips the beam (SM_ULTFX_GBEAMART=1: both): samus / samusd ours-only GBEAM rows 33 -> 0, the 118 matched kept. Left, none
presentation: Byleth's down smash makes two axe articles in the sim (ids 8 and 9 from 1363 / 1365, the game one: both walk effect_attacklw4, 6 rows; the
sim's article count), his down special in the air restarts the axe's looping script a record early (3 rows), Lucas's PK Fire hits a second time in the sim
(the game's next hit is SYS_HIT_NORMAL_S: a sim hit, 2 rows), and single rows (Duck Hunt's gunmen lights, Rosalina's ftilt / dash: the hit pick).*

### 3. Hit sounds: 547 moves missing, 351 ours only, 205 > 3 ticks apart
- `se_common_blowaway_s` (the launch sound): missing outright in 207 rows, more than 3 ticks off in 144: the launch
  threshold or its tick differs.
- The fighter's own hit sound labels the game plays (unnamed hashes 0x0e6bb056af, 0x154fc2b75b, 0x11f7ba6efd ...) where
  ours plays the common `se_common_punch_hit_s / _m / _l` or `slap_hit_s` on the same tick (about 150 pairs); and 200
  `se_common_punch_hit_s` ours plays with no game sound within 3 ticks.
Examples: bayonetta/fthrow, captain/usmash. Code: ult_audio.c / ult_sound hit sound selection (attr / level -> label).
Fix: M.
**Done (PB-W-UFX-HITSND, 2026-12-08): sounds missing 2254 -> 1462, ours only 1987 -> 1060, matched 16555 -> 17347; group 3's
blowaway missing 226 -> 16 rows, > 3 ticks off 144 -> 0.** Two causes. (1) The hit sound is the game's own table of four labels per
sound attribute (claim ult.audio.hit-se-table, now `ult_audio.c kHitSe`): NONE / GRASS / PEACHWEAPON / PACMAN_WATER play nothing, and
the fighters' own attributes have their labels. (2) The blowaway plays once the tumble has flown damage_fly_se_dist (sound.prc, which
the param loader did not read), sized at the tumble's init by the reaction (claim ult.audio.blowaway-dist). Left: 0x0e6bb056af (86
rows, a victim sound a few hits play just before play_hit_se with no state pattern found; maybe random), HARISEN's label in no loaded
bank (44), se_common_throw_02 on throw hits (14), se_common_pitin_move_00 ours only (49).

### 4. Never drawn: 379 moves (764 rows)
Our instance is alive and its draw list holds nothing for it in its whole life. `SYS_HIT_CUT_SHOCK` alone is 586 rows (every
cut hit: its one emitter, shockwave1, is a model emitter with a second sampler and a CADP section); then `SYS_FLYING_PLATE`
(21), `DONKEY_GIANTPUNCH_HOLD` (10: Giant Punch's charge glow; its four emitters are follow-type-1 sprites and a model),
`EFLAME_SWORD_FIRE2` (8), `PALUTENA_BACKLIGHT` (8). Level 3 below checks two of them against the game's frames.
Code: ult_vfx_ptcl.inc (why the emitter emits nothing: emission window, model lookup). Fix: S-M per set, start with
SYS_HIT_CUT_SHOCK (one set, 586 hits).
**Done (PB-W-UFX-NODRAW, 2026-12-08): 379 -> 48 moves, 770 -> 61 rows** (334 / 665 before with the sweep's fixed instance tracking). Three causes:
(1) every `*_SHOCK` set's model emitters were left out of the model path; the cut shock's shockwave1 is drawn now, turned by the hit request's
rotation (claims ult.vfx.cut-shock-drawn, ult.vfx.hit-model-turn; sp_chrom_hit's crescent matches the game's place and facing); (2) a one-shot emitter
under one particle made none (DONKEY_GIANTPUNCH_HOLD; claim ult.vfx.oneshot-min-one); (3) the sweep split an instance whose clock stood in hitlag
into one-tick pieces (EFLAME_SWORD_FIRE*, the swords' SWORD_LIGHT, PALUTENA_BACKLIGHT: drawn all along). Left: SYS_FLYING_PLATE (21) and
SHULK_MONAD_CIRCLE_RED, effect models with no emitter set (no effect-model path in the renderer); refraction-only emitters skipped by design
(METAKNIGHT_MANTLE_*, BAYONETTA_BERETTA_ROTATION); the Illusion afterimages (FOX_ILLUSION_M, FALCO_VISION_M); single weapon trails.
*PB-W-UFX-MODELS (2026-12-09): the handles' effect models are played (claims ult.eff.handle-model, ult.vfx.effect-model; SYS_FLYING_PLATE is the
respawn platform): never drawn 63 -> 38 moves, 87 -> 55 rows on the re-run of our side (SYS_FLYING_PLATE 26 -> 0, PIKMIN_WINGPIKMIN_WING 4 -> 0).
Census: 74 handles in 17 packages name a model (32 with no set), 54 folders, 22 of them a skeleton only whose joints the group sets would follow
(not used yet: divergence ult.vfx.effect-models). SHULK_MONAD_CIRCLE_RED names no model at all.*
*PB-W-UFX-MODELS2 (2026-12-09): the group elements ride their model's joints from their start frame (claim ult.eff.group-joint: Cloud's strokes, the whip, Zelda's
traces); Fox's / Falco's afterimages are drawn by the frontend at the illusion weapons (claim ult.fox.illusion-afterimage). Our side re-run on 59e19b842 with and
without the change gives the same level-1 table: never drawn 31 moves / 42 rows both (the elements drew before, at the request's place; FOX_ILLUSION_M /
FALCO_VISION_M stay listed, the copy not being the set's draw), no new stuck or endless rows.*

### 5. SYS_HIT_SWEAT: 365 moves never alive, 271 ours only, 204 missing
Known: round 31c logs the sweat spark but does not start it (its sheet draws as a white box: divergence ult.vfx.partial,
`SM_W31C_SWEATDRAW=1`), and ours rolls whether to ask it independently of the game's roll, so both "ours only" and
"missing" are mostly the roll. Fix: M (the sprite sheet cells of ef_item_parts00, then the game's condition for the roll).
**Done (PB-W-UFX-SWEAT, 2026-12-09): the rule is lifted (claim ult.vfx.hit-sweat, main 0x6c1590, the fighter's hit-effect callback).** Thirteen collision
attributes (normal, cutup, sting, pierce, rush, grass ...; not fire / elec / purple / ice), a FIGHTER_SKIN_KIND_BIO victim (Samus, Dark Samus, R.O.B., Mega
Man never sweat), then one hit in effect.prc's bio_disp_prob (4) by a draw of the game's effect RNG, at the spark's place (contact + the same random offset),
turned (0, f2 (-pi/2), 0) by the hit's side, size 1. The draw cannot be replayed, so ours is a hash of the hit and every eligible hit is logged as a
`chance` row; the sweep matches the game's sweats against the chances. The set is drawn now (the sheet cells render: sidebyside sp_chrom_hit 338-340 shows
the droplets on both sides). Counts (moves in sync, rows): old diff on the old code: matched 47, wrong 49, missing 286 (242 moves), ours only 336 (284), never
alive 432 (359); new diff on the new code: matched 351 (290 moves), wrong 29 (26 place: the fighter-pair contacts of their sparks; 3 turn), missing 2
(Cloud's Blade Beam: its event carries ULT_ATTR_NO_HIT_SET, not cutup), never alive 0. Rates: the game 382 sweats of our 1670 chances (23 %), ours 448 (27 %).
Totals of the run: matched 17995 -> 18320, missing 3127 -> 2825, ours only 2214 -> 1851, never alive 478 -> 15, moves with no finding 875 -> 982.
*PB-W-UFX-CONTACT (2026-12-09): Cloud's Blade Beam's hit keeps its attribute (cutup) in the event, with the no-set mark as a bit of its own
(ULT_HIT_WEAPON_NO_SET; claim ult.vfx.weapon-no-hit-set): the sweat runs for it and the hit set still does not: cloud/nb_air's 2 missing sweats matched
(sweats matched 353 -> 355, missing 2 -> 0). The callback's first branch is lifted too: a hit on K. Rool's belly (FIGHTER_KIND_KROOL with
WAIST_HIT_FRONT) asks SYS_GUARD_MARK alone at the contact's x / y, z 1.5, size guard_mark_effect_scale (claim ult.vfx.krool-guard-mark; Eden fxlog of
sp_krool_belly_gut 306: the same place and size as ours, no hit set). The sweep never hits K. Rool, so its two SYS_GUARD_MARK rows (ridley/db,
gaogaen/nb_air on Mario, with se_common_hit_nodamage) are another caller's and stay.*
*PB-W-UFX-CUTSETS (2026-12-09): that caller is the invincible contact (claim ult.vfx.invincible-hit-mark). Both Marios were in their getup's timed
invincibility; the game asks SYS_GUARD_MARK at the contact itself (no offset, unrotated, size 1), no hit set, no sweat, and plays
se_common_hit_nodamage on the victim. The request is the battle object's virtual main 0x3fd2b0, two slots after the hit-effect callback in the fighter's
vtable. Ours: ult_vfx_invincible_mark at the HIT event (ult_body_status 1) and the sound from resolve_victim's ignored contact; a box that asks no set
(Dark Pit's Orbitars' push on the same invincible Mario, pitb/db) asks no mark and no sound. Both rows matched (place to 1e-4), both sounds matched.
One new ours-only sound: captain/ub 2886, a desynced window (our Falcon Dive hits a Mario the game never reaches).*

### 6. Moves desynced: 222 moves
The sim's status differs from the game's on more than 15 % of the window (the fighter or the dummy). Their effect rows are
the sim's difference, not the effects': excluded from every other group. Fighters with the most: see the table (demon 5,
ness 4, yoshi 5, mario 4). These belong to the move ports, not the effects.
*PB-W-U-DESYNC (2026-12-09; our side re-run on release 2ed59a521 before and after, the same game traces, the 15 fighters PB-W-UFX-CONTACT re-recorded
taken in their new recordings on both sides; the 85 % rule of `diff`, counted by /tmp scripts over `$OUT/states`): 184 -> 167 moves desynced, 18 rejoined, 1 newly
exposed. Grouped by the first differing status pair:*
- *Tumble into FALL, then LandingLight in the game and Landing in ours (9 moves, all rejoined: chrom / diddy / ganon / ness / roy bthrow, pikachu / wiifit
  fthrow, falco / pacman usmash; lucina / marth usmash with them): the landing's stable-fall count takes the damage energy's y with the gravity's
  (claim ult.landing.speed-y-stable-frame, scenario fxs_chrom_bthrow).*
- *Air special refused, the fighter stays in JUMP (7 of 9 rejoined: sheik / szerosuit db_air, littlemac / gaogaen / inkling sb_air, rockman / buddy ub_air):
  once-per-air locks the lifted lua never clears (claim ult.air-special-locks, scenarios fxs_sheik_db_air, fxs_littlemac_sb_air). Left: Peach's and
  Daisy's db_air (the game throws the held turnip, ITEM_THROW; ours holds none or keeps it into the pummel window: daisy / peach pummel), duckhunt nb_air.*
- *The held Mario lifted off the floor, released by CAPTURE_JUMP in the game, CAPTURE_CUT in ours (7: bayonetta, chrom, dolly, krool, mewtwo, plizardon,
  roy pummel): not made; a rule on our pull's y fixed 5 and broke 12 (claim ult.grab.capture-lift, divergence ult.grab.capture-lift).*
- *Ryu / Ken / Terry / Kazuya at the window's place (6: demon / dolly / ken / ryu uthrow, ryu ub, ryu pummel): ours turns into TURN_AUTO on the place's
  tick from the stale OPPONENT_LR float and ends facing away; the game shows Wait facing the old way, then TURN_AUTO a tick later. A place artifact
  (the probe's and the app's place), not fixed: what the game's Wait does with the float at the place is not read.*
- *A hit on one side only (57) and the reaction kind (fly / air, 3): per move (hitboxes ending a tick early after FT_MOTION_RATE crossings: chrom / roy
  fair, the clear one tick before the game's; articles' boxes not made: kamui fsmash; a head box overlapping Mario's head hurtbox 0.35 deep that the
  game does not hit: mario usmash).*
- *Steve (20) and Mario's dummy KO'd in mario db_air (FLUDD pushes him off; the pummel / fthrow windows after it start with him reviving).*
- *Newly exposed: inkling fthrow (the air roller now runs and spends ink: the throw's INK_SUCCESS box is not made at 4887; the ink tank's use is ours).*

*PB-W-U-DESYNC2 (2026-12-09; our side re-run for all 86 on 341efeaf5 before and after, the same game traces): 167 -> 161 moves desynced, 6 rejoined, none newly
exposed.*
- *Fixed: a light item thrown in the air (peach / daisy db_air and pummel, link fthrow / pummel: the item held across windows). Peach's air down special with the
  Vegetable in hand requests ITEM_THROW; the hand port had the floor's throw only and fell at once. The air throw is now the interpreted status_ItemThrow
  (claim ult.item.air-throw, scenario fxs_peach_db_air).*
- *Fixed, not a desync window: ult.luigi.cyclone-pull-side (the flinchless branch of the launch took the facing, not ATTACK_LR_CHECK_POS: scenario fxs_luigi_db).
  ult.pzenigame.watergun-air-push: first difference found (the game's first water hit on the tumbling Mario has no reaction), cause not found.*
- *One-sided hits (57), read on the corpus (a scan of every record where the dummy stands in WAIT and a p0 sphere box overlaps a hurtbox, all 86 game traces): the
  game hits on every overlap deeper than about 0.75 but for a handful, and misses most overlaps shallower than 0.1 (Mario's / Marth's / Chrom's / Roy's
  usmash / nair / uair at 0.03 .. 0.08 deep): the same capsule test with the record's poses has a band about 0.1 wide where the two sides disagree, with
  no hurtbox, first-record, previous-pose or 2D rule that splits it (tested: the victim's pose of the record before, the box's first record, z dropped).
  Knife-edge contact (PORTING §9.1); not changed. The game-hits-ours-not side (18 + 8 moves) is mostly articles whose boxes ours does not make: Corrin's
  spearhand (fsmash: the article exists, its motion's game script is never run), Ness's yo-yo, Bayonetta's Wicked Weave limbs, Villager's / Isabelle's
  articles (not in the trace at all: the probe has no record of them). Each is a per-article port (Byleth's axe, ult_article_scripted.inc, is the pattern:
  the weapon motion's script plus its model's bone path).*
- *Ryu / Ken / Terry / Kazuya at the place (5): on the place record the game keeps the OLD facing (not the place's) in WAIT, then turns by TURN_AUTO the
  next record (so it ends facing Mario); ours takes the place's facing and its WAIT pre turns it at once (ending facing away). Not every case reverts
  (Kazuya ub / ub_air, Terry pummel keep the place's facing with Mario 9 .. 23 away): the rule is not found; not changed.*
- *Left as they were: the held fighter's lift (7, ult.grab.capture-lift), Steve (20), Inkling's fthrow (the ink level is not in the probe's trace; its ub /
  db hits are also one-sided), Mario's FLUDD window.*

*PB-W-U-DESYNC3 (2026-12-10; our side re-run for all 86 on 6e9377e34 and after each change, the same game traces): 161 -> 152 moves desynced, 9 rejoined, none newly
exposed.*
- *Fixed: the place of Ryu / Ken / Terry / Kazuya (ryu ub / uthrow / pummel, ken uthrow, dolly uthrow). Wait's main of the place's frame still turns him when the side it
  reads is not the mark's facing: Terry / Kazuya compute it from the mark against the not yet placed opponent, Ryu / Ken read the float of the frame before. All 116 places
  of the four equal (claim ult.playtest.place-turn-user, scenarios fxs_ryu_uthrow, fxs_dolly_uthrow). demon uthrow now syncs to the throw's launch, which is short in ours.*
- *Fixed: an article's hit on a fighter in a damage status keeps his launch when its reaction is shorter than the frames left and his damage speed is 2.0 or more (read
  off the 953 hits on damaged victims in the corpus; claim ult.hit.article-compose): pfushigisou nb, wolf nb. The "Water Gun" window (pzenigame nb_air) is Ivysaur's
  Bullet Seed (the sweep's down special changes the Pokemon first); its seeds now pop on their hits (ult.pfushigisou.seed-pop). Scenario fxs_pzenigame_nb_air.*
- *Fixed: Corrin's lance is a scripted weapon like Byleth's axe (its motion's game script, boxes on the lance model's Drag bones without their scale): kamui fsmash,
  kamui sb_air (claim ult.kamui.lance-hit, scenario fxs_kamui_fsmash).*
- *Left: Ness's yo-yo (the YOYO_HEAD article is not in our weapon table and the probe does not trace it; its box rides its Attach bone, wherever its flight puts it),
  Bayonetta's Wicked Weave limbs and Isabelle's dash / usmash (damage events with no attacker: untraced articles), Villager's flowerpot (dash) and bowling ball
  (fsmash) (traced, kinds 248 / 250, never made by ours: two article ports), Corrin's Dragon Fang bite (kamui nb: the dragonhand's boxes on `top` with ATK_LERP by the
  hold rate). Steve (20): 7 windows only differ by his status number (ours reports Wait under the attack overlays, jab / ftilt / nair / fair / bair / db: Mario equal),
  the grab never catches in ours (pummel and the four throws), the smashes launch Mario as DAMAGE_AIR where the game tumbles him; a Steve port of its own. The held
  fighter's lift (ult.grab.capture-lift): no cleaner rule looked for. A seed's tumble shows no balloon speed-up in the game (divergence ult.pfushigisou.seed-speed-up).*

*PB-W-U-DESYNC4 (2026-12-10; our side re-run for all 86 on 9b54da6a0 before and on this branch after, the same game traces): 152 -> 142 moves desynced, 10 rejoined, none newly
exposed. §8 (port -1) on the same base: 177 moves / 497 rows -> 179 / 501 (the rejoined windows' own rows now counted: the new weapons run no effect scripts).*
- *Fixed: Ness's yo-yo (usmash, dsmash). The smash start's notify_event_msc_cmd 0x3182c12213 makes the head; it runs its motion's game script of ness_yoyohead on Ness's Throw joint,
  facing away from him (claim ult.ness.yoyo-hit, scenario fxs_ness_dsmash). Its motions have no animation: load_wpaths keeps one rest sample so the script is found.*
- *Fixed: Villager's flowerpot (dash) and bowling ball (fsmash): carried on HaveR, let go by the script's shoot into their param flights with their own scripts' boxes, stopping
  for the hit and passing on (claims ult.murabito.flowerpot / bowlingball, scenario fxs_murabito_fsmash).*
- *Fixed: Bayonetta's Wicked Weave limbs (fsmash, usmash, dsmash): her motion and the limb agent's script on her place (claim ult.bayonetta.wicked-weave, scenario
  fxs_bayonetta_usmash); the make's tick is one early / four late in two windows (divergence ult.bayonetta.wicked-weave-make).*
- *Steve, the shared cause of 7: his swings and mining are the movement statuses with an overlay in ours, their own status family in the game (divergence ult.pickel.overlay-ids).
  The trace now names the game's id (ATTACK_WAIT 0x1E1 .., SPECIAL_N1_WAIT 0x1EE ..: the family's member by the movement status), trace only: jab, ftilt, nair rejoin (scenario
  fxs_pickel_ftilt); uair / utilt go from 0.90 / 0.88 to 0.99. The grab (pummel and the four throws, 5): the CATCH boxes ride his Throw joint, which the game ties to the fishing
  rod's float (CAPTURE_PULLED_PICKEL catches Mario 16 away); ours has Throw at rest. Mapping the rod model's Float1 (motion catch, root on HaveR) onto Throw did not give the
  game's box places (conventions of the rod's root not found): left. The rest of Steve's (sb / ub / nb_air / smashes' reaction) are each their own.*
- *Left: Isabelle's dash / usmash / db (untraced articles), Villager's others, Corrin's Dragon Fang bite, the held fighter's lift (7), the place / throw windows.*

### 7. Common effects at the wrong tick: 194 moves (1057 rows)
Matched within 3 ticks but 2 or more off, and 141 moves where the same effect is on both sides more than 3 ticks apart:
`SYS_DOWN_SMOKE` (137), `SYS_CROWN` (135), `SYS_FLYROLL_SMOKE` (87), `SYS_SMASH_FLASH_S` (66), `SYS_LANDING_SMOKE` (63),
`SYS_DAMAGE_ELEC` repeats (cadence). The tumble / knockdown / landing family: the status code's own effect timing against
our status_fx copies. Fix: M (one family at a time against the log; status_fx in ult_vfx.c).
*PB-W-UFX-SMOKE: 60 % was the throws, late by the sim (THROW_* flags only in CATCH_WAIT; now read in CATCH_PULL too): this family 212 -> 77 moves.
The rest: the tumble's DOWN entered 2 ticks either way (trajectory), Thunder Jolt's extra hit restarting the electric repeats.*
*PB-W-UFX-ENDS (our side re-run on release 906e35d88 before and after, the same game logs; counts in moves in sync / rows as `issues()` files them): wrong tick 94 -> 92 moves, 246 -> 215 rows; the same effect > 3 ticks apart 120 -> 121 moves, 258 -> 245 rows.
SYS_MERIKOMI_SMOKE (34 rows) and SMOKE2 (16) were the bury: FighterUtil::get_bury_effect_data read 0, the hand copies ran a fitted schedule (now the status code's counters
on effect.prc's rows: every SMOKE on the game's tick on the four recorded buries; the first SMOKE2 put with the first SMOKE, fitted: the game's is 0 .. 2 frames after it). Left, looked at: SYS_DOWN_SMOKE / SYS_CROWN / SYS_LANDING_SMOKE /
SYS_FLYROLL_SMOKE 2-3 ticks off are the sim's (the victim's hitlag one record short, koopajr/ftilt 469: 9 against 10; the knockdown's tick); SYS_HIT_SWEAT and the damage
repeats are groups 5 and 11.*
*PB-W-UFX-TIMING (2026-12-10; our side re-run for all 86 on release 3a333e7d7 before and after, the same game logs; the report's groups): wrong tick 90 -> 89 moves, 203 -> 204 rows;
the same effect > 3 ticks apart 71 -> 65 moves, 166 -> 132 rows (the electric / fire repeats, group 11). Split of what is left (a script over `states/`: the port's
status change next to the request, both sides, 220 rows of SYS_* in the two groups): 113 follow a status change that moved by the same offset in ours (SYS_DOWN_SMOKE /
SYS_CROWN 59, SYS_LANDING_SMOKE 20, SYS_DEAD / SYS_FLYING_PLATE 14: the knockdown, landing and KO ticks are the sim's, PB-W-U-DESYNC3's side), 93 sit at no status
change (SYS_DAMAGE_ELEC 26: the hit's tick or its damage level in the sim, e.g. lucas utilt's second hit is level 1 in ours, 2 in the game; SYS_FLYROLL_SMOKE 17: asked
as the hitlag ends, the sim's hitlag; SYS_SCORE_AURA 6), 9 have no matching status in ours. None is left that the effects' own timing explains.*

### 8. A weapon's / article's request missing (port -1): 190 moves (591 rows)
Zero Suit Samus's Plasma Whip lightning (42), `SYS_ERACE_SMOKE` (27), Olimar's Pikmin hits (22), Rosalina's Luma
(`ROSETTA_TICO_TWINKLE*`, 38), Banjo, Hero. The weapons' own effect scripts / status code that ours does not run or does not
route to the adapter (the missing-request audit has the same class). Fix: L (per weapon), M for the top five.
*PB-W-UFX-MISSING (2026-12-09): 189 -> 169 moves, 590 -> 499 rows (the re-run of our side on release 3a8428168 was 189 / 590). Zero Suit Samus's whip runs its effect scripts as an fx-only follow article (83 -> 29 of her rows), Luma's eye twinkle (38 -> 3 missing, most within 2-3 ticks), the status code's effect(MA_MSC_CMD_EFFECT_*) commands (the weapons' sys_erace_smoke where their lua asks it). Left: Olimar's Pikmin hits, Banjo, Duck Hunt, Wario's bike, most other hand-ported weapons' own scripts.*

*PB-W-UFX-WEAPONS (2026-12-09; our side re-run on this branch's base 51ba224d1 before and after, the same game logs; moves in sync / rows as `issues()` files them): 169 -> 168 moves, 499 -> 488 rows. Olimar's Pikmin hits: a Pikmin's colour's own effect scripts (the motion list's name + _y / _b / _w / _v, claim ult.pikmin.colour-effect-scripts) and a weapon script looping for ever keeps its clock through its motion's wraps (11 PIKMIN_HIT_BLUE matched, 10 extra PIKMIN_ATTACH gone). Left, looked at, each per weapon and most a sim article first: Bowser Jr.'s kart (its own motions, the kart is model-only in the sim), the PK Thunder tail (the C++ keeps a ring of node transforms), Duck Hunt's reticle and Pichu's Thunder (no article in the sim), Wario's bike (status-code sparks / smokes), the Ice Climbers' second blizzard stream (sim), R.O.B.'s air Gyro (the sim lands him), the Trainer's ball 0x156624b8e6 (not in the sim).*

### 9. The fighter's own effect missing: 182 moves (368 rows)
`MASTER_SWORDAURA` (Byleth, 39), `KAMUI_TRANSFORM_DRAGON` (Corrin, 20), `BUDDY_FLYING_01` (Banjo, 16), Sora's hit sets
(`TRAIL_HIT_CUT_S` / `_SHOCK_S`, 14 + 14: his own hit sets, which the hit code asks in place of the common ones), Bayonetta's
Stiletto / Bullet Arts trails. Mostly status-code requests of fighters whose natives are stubs. Fix: M per fighter.
*PB-W-UFX-MISSING: 184 -> 151 moves, 371 -> 272 rows. Kazuya's and Sora's own hit sets (claim ult.vfx.own-hit-sets: 96 -> 16 of their rows), Byleth's aura from his frame code (39 -> 28). Left: Corrin's KAMUI_TRANSFORM_* (names found in no lift, ACMD or code immediate), Banjo's BUDDY_FLYING_* (Wonderwing's table, main+0x891270), Byleth's re-requests at motion changes.*

*PB-W-UFX-WEAPONS (same runs): 152 -> 100 moves, 275 -> 172 rows. Corrin's KAMUI_TRANSFORM_* (31 -> 0: his frame code runs a per-motion effect script on REQ_EFEECT_TRANSFORM_WIND, claim ult.kamui.transform-scripts), Banjo's BUDDY_FLYING_* and Bayonetta's blue / red sets (the EFFECT_KIND works, claim ult.vfx.work-effect-kind), Byleth's aura at every motion that starts from its beginning (28 -> 3, fitted: claim ult.master.sword-aura-motion), the ink hit's INKLING_SPLASHOOTER_HIT on the victim (13, claim ult.inkling.ink-hit-effect). Left: Corrin's 0x180bde1e17 on the rapid jab, Mario's air up special MARIO_SUPERJUMP_LOCALCOIN (sub_3fb290's choice against SYS_S_JUMP), Pac-Man's POWER_ESA, Greninja's, Mewtwo's, Mega Man's.*

### 10. Ends by kind the game asks and ours never does: 160 moves (602 rows)
The game's `kill_kind` / `detach_kind` / `end_kind` for an effect ours started too: `MASTER_SWORDAURA` (78), Falco's
reflector set (`FALCO_REF_LOOP / _FLASH / _START`, 60 each), `ELIGHT_SWORD_BEAM_M` (52). Ours ends them some other way or
by its own clock, so lifetimes can differ (the "stuck" class's source). Fix: S-M (route the status code's kill_kind).
*PB-W-UFX-MISSING: 154 -> 117 moves, 597 -> 222 rows. Status code's effect(MA_MSC_CMD_EFFECT_EFFECT_OFF_KIND, ...) read (Falco's reflector set 180 -> 0, claim ult.lua.msc-cmd-effect); Pyra's / Mythra's beams killed on a motion change (155 -> 6, ult.vfx.esword-beam-kill); Byleth's aura 78 -> 57.*
*PB-W-UFX-ENDS (our side re-run on release 906e35d88 before and after, the same game logs; counts in moves in sync / rows as `issues()` files them): 117 -> 116 moves, 222 -> 221 rows. What is left is per fighter, and 160 of the 221 rows are ends of effects ours never
started (MASTER_SWORDAURA 33 of its 57, the Trainer's swap 0x156624b8e6 18, BUDDY_FLYING_01 10, the weapons' KOOPAJR_KART_JET, POPO_ICESHOT_COLD_B ...): they follow groups 8 /
9. Of the ends of effects ours does start: MASTER_SWORDAURA 24 (the aura's other caller), Pikachu's / Pichu's Thunder hit (the script's branch is a SOP_IF_LOCAL on a let-bound
is_flag, which the walk does not evaluate: ours plays the other branch), Falcon Punch, Chrom's / Link's / Ness's specials 2 each. The walk now keeps a condition's answer from
when the script reached it (claim ult.vfx.script-condition-once): no change in this sweep.*

*PB-W-UFX-WEAPONS (same runs): 117 -> 80 moves, 222 -> 145 rows. MASTER_SWORDAURA 57 -> 6, BUDDY_FLYING_01 10 -> 0, Pikachu's / Pichu's Thunder hit 8 -> 0 (KAMINARI_ATTACK_HIT is the executable's: the status's contact answers it, claim ult.pikachu.kaminari-attack-hit), Bayonetta's 8 -> 1. Left: the Trainer's 0x156624b8e6 (the ball is not in the sim), KOOPAJR_KART_JET (above). Totals of this run: matched 17864 -> 17989, missing 3248 -> 3130, ours only 2239 -> 2219, moves with no finding 860 -> 875; sounds unchanged.*

### 11. Damage repeats (SYS_DAMAGE_*): 67 moves ours only (361 rows), 61 moves missing (333 rows)
Burn / electric / purple / aura repeats: ours asks `SYS_DAMAGE_PURPLE` (129), `SYS_DAMAGE_ELEC` (122), `SYS_DAMAGE_FIRE`
(105) where the game does not, and misses `SYS_DAMAGE_ELEC` (157), `SYS_DAMAGE_AURA` (95, never asked by ours),
`SYS_DAMAGE_FIRE` (78) where it does. The repeat's condition and count (`hit_burn` in ult_vfx.c, round 30b / 32c's
schedule). Fix: M.
*Done (PB-W-UFX-TIMING, 2026-12-10; our side re-run for all 86 on release 3a333e7d7 before and after, the same game logs): ours only 69 -> 14 moves, 369 -> 58 rows;
missing 60 -> 18 moves, 331 -> 115 rows; every SYS_DAMAGE_* row (missing, ours only, wrong; in-sync windows) 836 -> 225; matched starts 18431 -> 18689, missing 2731 -> 2456,
ours only 1804 -> 1436 over the sweep; sounds unchanged. The repeats are common effect kinds (claim ult.vfx.elem-hit-common): the victim's damage-effect callback (main
0x6c1e90, the vtable slot after the hit-effect callback) asks `<elem>_hit_s / m / l / f` by the attribute and the damage log's level, and the kinds' common.acmd
scripts (effect_FireHitS .. F, ElecHitS .. F, PurpleFireHitS .. F, AuraHitS .. F) are the counts the old fits chased (fire 3 / 4 / 8 / 13, electric 5 / 8 / 11 / 16,
purple / aura 2 / 4 / 8 / 12). Priority among them, the damage kind ending a run, pummels (M), hits on the thrown fighter (S) and Nosferatu's captured victim (none)
fitted on the logs. Left: an element throw's launch (ATTACK_ABS: Lucario's forward / up throw 24 rows, Squirtle's down throw 12, Olimar's up / back throw 25; the sim
keeps no attribute for the ABS hit), Samus's / Dark Samus's throws (elec_whip: another caller asks their S run, 30 rows), level differences of the sim (lucas utilt 10,
pikachu / pichu nb_air 9), PK Fire's pillar (lucas sb / sb_air 18: the game asks no repeat for its hits, cause not found), R.O.B.'s up smash (8), Olimar's Pikmin
(fair, sb_air: another Pikmin colour's attribute in ours, 23 rows).*

### 12. Smoke / dust ours asks and the game does not: 145 moves (203 rows)
`SYS_DOWN_SMOKE` (110, beyond the duplicates of group 2), `SYS_FLYROLL_SMOKE` (62), `SYS_LANDING_SMOKE` (19); and the
reverse, 66 moves where the game asks dust ours does not (`SYS_FLYROLL_SMOKE` 20, `SYS_DASH_SMOKE` 12). The house's dust
rules (status_fx) against the status code's own. Fix: M.
*PB-W-UFX-ENDS (our side re-run on release 906e35d88 before and after, the same game logs; counts in moves in sync / rows as `issues()` files them): ours only 53 -> 19 moves, 98 -> 24 rows; the game's ours lacks 64 -> 46 moves, 66 -> 47 rows. SYS_FLYROLL_SMOKE: the multi-hit
up specials' hits (AttackModule::set_no_damage_fly_smoke_all, claim ult.hit.no-fly-smoke), the throws' dry run (above), and the electric launches that asked none (claim
ult.vfx.flyroll-elec-first: 20 missing -> 0). SYS_LANDING_SMOKE (19 -> 2): a damage fall's landing, which LANDING_DAMAGE_LIGHT disables (claim ult.vfx.no-landing-effect).
Left: SYS_DOWN_SMOKE 9, SYS_DASH_SMOKE / RUN_SMOKE / ATK_SMOKE missing (12 / 8 / 7, not looked at).
Totals of this run: ours-only starts 2607 -> 2274, missing 3290 -> 3255, sounds ours only 1054 -> 955 (the bury's se_common_pitin_move every frame), moves with no finding 841 -> 860.*
*PB-W-UFX-TIMING (2026-12-10, release 3a333e7d7, not changed): ours lacks 50 moves / 51 rows, ours only 22 / 29. Looked at, not fixed: the missing SYS_DASH_SMOKE (18) and
SYS_RUN_SMOKE (11) are single requests of the attacker on the record its special's status starts (ike sb 2577 -> 487, lucario nb 2361 -> 482, littlemac nb 2434 -> 484; the
status changes on the same record on both sides), so the fighters' own status code (their init's effect calls, natives answering 0) and not the house dust rules;
per fighter. SYS_DOWN_SMOKE 13 missing / 10 ours only are mostly port -1 or the dummy's knockdown in desync-adjacent windows; SYS_ATK_SMOKE 7 (chrom / roy dsmash,
Min Min's arms: the scripts' or the arms' own).*

### 13. Smaller groups
- Script / status effect placed wrong: 89 moves (`SYS_SPIN_WIND` 22 + 12, Sephiroth's `EDGE_SENKOU_HOLD_ATTACK` 11,
  Greninja's `GEKKOUGA_CATCH` 10, Fox's `FOX_BLASTER_HIT` 9); turned wrong: 41 (`SYS_MERIKOMI_SMOKE` 55); sized wrong: 32.
- `SYS_SLIP_SPARK` (the trip spark) never asked by ours: 76 moves.
  *PB-W-UFX-TIMING (2026-12-10, not changed): its only requester in main is the battle object's virtual 0x3fd310 (vtable 0x4f869e8 slot 7, beside the invincible mark's
  0x3fd2b0): sys_slip_spark at the contact record's place (+0x10), unturned, size 1. In the logs it comes right before the hit set, on a hit of a standing or flinching
  Mario (82 rows: first jabs, down smashes, Falcon's air down special), once with no set at all (daisy dsmash 1367). Which contact calls slot 7 (a trip roll that fails?
  the box's slip value?) is not found: the caller is next.*
- Another hit set than the game's (level or element): 56 moves (`SYS_HIT_CUT` for a normal hit and back: Dedede's moves).
- Requests naming no set in our packages: 49 moves (188 rows; hashes like 0x13c2faaade on Cloud, Daisy, Pyra: sets of
  another package, Kirby-style donors, items).
- The fighter's own effect only ours asks: 52 moves (Olimar's `PIKMIN_HIT_RED` / `PIKMIN_ATTACH`, Mega Man's Leaf Shield).
- Requested every tick by ours: 10 moves (Donkey Kong's Headbutt bury smoke `SYS_MERIKOMI_SMOKE*` every tick for 30 ticks
  where the game asks every 6, from 42 ticks later; Duck Hunt's Gunman light).
- Still alive after the move: 32 moves (`SYS_DEAD` 22: a KO blast that outlives the window in ours; bombs).
- Follow flag against the request kind: 14 moves; joint differs: 9.
- Endless sounds in windows in sync: Wario's bike `se_wario_special_S01` (wario/sb, sb_air), a blowaway on rosetta/dash.
- Hit spark roll (777 moves): not a fault. The game passes a random z roll in the request, ours rolls inside the instance
  from its seed (claim ult.vfx.hit-rotz); the rows only remain because the request fields differ.

### App only: what the sweep cannot see (PB-W-UFX-TINT, 2026-12-10)
The sweep runs ultimatesim, whose host clock is the World's. In the app the session runs about 30 ticks ahead, and the house's events (every hit,
shield, clank, dust, KO) were stamped with the session's tick: every hit-started common kind (the element repeats SYS_DAMAGE_FIRE / _ELEC / _PURPLE /
_AURA and their FLASH / BURN_COLOR body colour) ended before its first frame, and the hit sets read the history 30 ticks off. Fixed in uv_spawn (claim
ult.vfx.house-tick); `ultimatesim --host-tick-offset 30` now offsets the whole effects clock: with the old stamp the effect logs of all 86 fighters
changed, with the fix none. The colour blend is drawn in linear light with the burn on the rim (claim ult.vfx.elem-body-colour). Level 1's counts do
not move (the sweep's host clock was right): our side re-run on this branch with and without the fix (SM_ULTFX_HOSTTICK=1 SM_ULTFX_FLASHENC=1 SM_ULTFX_BODYFIT=1) gives the same report: matched 18756, wrong 2514, missing 2386, ours only 1442; never drawn 27 moves / 35 rows; the fighter's own effect missing 103 moves / 175 rows.

## Level 2: renderer features the requested sets need

2226 effect handles were requested over the sweep. Per feature, the handles using it (an emitter of the set needs it) and our
support, read off ult_vfx_ptcl*.inc and FORMAT.md's open lists (the `FEATURES` table in the tool):

| feature | handles | moves in sync needing it | ours |
|---|---|---|---|
| soft depth fade (record 0x994 = 2, width 0x5F4; PB-W-UFX-SOFT: the first census counted 0x5F4 non-zero, 611 handles / 1984 moves) | 150 | 224 | drawn since PB-W-UFX-SOFT (claim ult.vfx.soft-particle) |
| particle follow type 2 (0x753 = 2) | 164 | 192 | drawn since PB-W-UFX-SOFT: place of now, birth axes (claim ult.vfx.particle-follow-pos) |
| frame-buffer refraction (0x910 = 1) | 79 | 101 | drawn since PB-W-UFX-RENDER as the scene's ripple (claim ult.vfx.refraction-draw); one mask, weaker than the game's on the cape lines |
| ribbons EP03 / EP01 | 45 / 27 | 67 / 46 | partial (other samplers, each point's own axes) |
| ribbon wing kinds 1..3 | 15 | 25 | 1 / 2 were drawn as the game's; 3 fixed in PB-W-UFX-RENDER (claim ult.vfx.stripe-wing) |
| child emitters | 50 | 64 | velocity, rotation, colours, alphas inherited since PB-W-UFX-RENDER (claim ult.vfx.child-inherit); scale not |
| curl noise field FCLN | 50 | 63 | evaluated since PB-W-UFX-NOISE (claim ult.vfx.curl-noise; the table from the user's executable) |
| wave field FRND ("gradient noise" was a guess) | 20 | 44 | evaluated since PB-W-UFX-NOISE (claim ult.vfx.wave-field) |
| collision field FCOL | 1 | 1 | a plane bounce since PB-W-UFX-RENDER (claim ult.vfx.collision-field, no frame) |
| CADP / CSDP custom parameter sections | 906 | - | read in PB-W-UFX-RENDER, not drawn: CSDP is the smoke programs' stage-box fade, CADP 0x38 a point light (claim ult.vfx.custom-params) |
| supported (sprites 1426, models 1698, add / normal / subtract blends, second / third sampler, dissolve 393, velocity stretch 622, size wave 617, fade-out 1122, emitter animations 528, spin / magnet / convergence / position / random fields) | | | yes |

The soft fade reaches 80 % of the moves because the common dust, smoke and flash sets (`SYS_DOWN_SMOKE`, `SYS_LANDING_SMOKE`,
`SYS_SMASH_FLASH`) and most hit sets carry a non-zero 0x5F4: if it is the soft-particle depth fade, every smoke cut by the
floor shows a hard edge in ours. That meaning is inferred (one stage note), so the first step is to confirm it against one
smoke's draw (fxdrawdiff / the fragment program), then it is one shader feature (needs the scene depth in the effect pass).
Follow type 2 (193 moves: Luma's twinkles, Kazuya's Devil aura, `SYS_DAMAGE_AURA`) is the next one; then the noise fields.
PB-W-UFX-NOISE (2026-12-09) did the noise fields: the level-1 counts are the same before and after (2494 moves, matched 17837, wrong
2532, missing 3292, ours only 2609 with and without `SM_ULTFX_NONOISE=1` on the same build): the fields move particles, which level 1 does not
measure; level 2's FCLN (50 handles) and FRND (20) are now supported.

PB-W-UFX-SOFT (2026-12-08) checked both. The knockdown smoke (`SYS_DOWN_SMOKE` smoke2_L / R, 0x5F4 = 3.0) is drawn by a fragment
program that reads no depth: the fade is switched by record byte 0x994 = 2 (the 7 drawn emitters with it all use a soft program, the
11 with a width and 0x994 = 0 none), and no common smoke, flash or hit set has it. With that test the soft fade is 150 handles / 224
moves in sync (DK's spin wind rings, the slashes, Final Destination's ring1, auras, Final Smash backgrounds); it is drawn now, and so
is follow type 2 (the place of now, the birth axes).

## Level 3: frames for a sample

Three samples (`fxsweep.py frames`): the game's frames of the move with and without the named effect (`--fx-suppress`, every
second tick held with `--shots`), the difference measured by tools/ult_fxdiff.py, beside our draw list for the same set and ticks.
Our side is not rendered: this level checks that the game draws something where ours draws nothing, not how it looks.

| move | effect (group) | game: pixels of the effect, tick by tick | ours |
|---|---|---|---|
| marth/ftilt 468-480 | SYS_HIT_CUT_SHOCK (4, never drawn) | 41k at the hit tick, then 106k, 319k, 386k, 151k, 163k, 131k | 0 triangles, 0 models |
| donkey/nb 2268-2290 | DONKEY_GIANTPUNCH_HOLD (4, never drawn) | 7k before it starts, then 19k .. 172k for 16 ticks (centroid on DK, right of centre), 7k when it ends | 0 / 0 |
| master/jab 352-372 | MASTER_SWORDAURA (9, never requested) | 3.6k on its first tick, then 25k .. 251k | 0 / 0 (not requested) |

The noise floor of the subtraction is 4k-40k pixels with a frame-wide box (the backdrop and bloom differ a little between the two
boots), so the boxes and angles above are not the effect's shape; the pixel counts rise ten- to fifty-fold over the floor exactly
while the effect is alive in the game's log. All three confirm the level-1 rows: the game draws a large effect where ours draws
nothing. Frames were deleted after measuring (the numbers are in $SM_CACHE_DIR/fxsweep/ultimate/frames/*.json).

## Per fighter

Counts per fighter (moves 29 each). "wrong" includes the hit spark roll rows; "no draw" and "stuck" are ours only.

| fighter | moves | desynced | clean | game requests | matched | wrong | missing | ours only | no draw | stuck | sound missing | endless sound |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| bayonetta | 29 | 6 | 3 | 292 | 150 | 68 | 74 | 48 | 17 | 0 | 42 | 0 |
| brave | 29 | 4 | 7 | 226 | 148 | 28 | 50 | 12 | 8 | 0 | 41 | 0 |
| buddy | 29 | 3 | 4 | 289 | 145 | 86 | 58 | 34 | 4 | 0 | 23 | 0 |
| captain | 29 | 2 | 7 | 288 | 227 | 48 | 13 | 44 | 2 | 2 | 18 | 0 |
| chrom | 29 | 3 | 7 | 219 | 148 | 54 | 17 | 27 | 26 | 0 | 59 | 0 |
| cloud | 29 | 2 | 7 | 255 | 163 | 28 | 64 | 80 | 17 | 2 | 76 | 0 |
| daisy | 29 | 2 | 10 | 207 | 147 | 37 | 23 | 18 | 5 | 0 | 22 | 0 |
| dedede | 29 | 2 | 6 | 241 | 122 | 74 | 45 | 43 | 0 | 0 | 79 | 3 |
| demon | 29 | 5 | 3 | 413 | 262 | 4 | 147 | 93 | 6 | 0 | 77 | 2 |
| diddy | 29 | 1 | 11 | 245 | 168 | 62 | 15 | 10 | 1 | 0 | 16 | 0 |
| dolly | 29 | 2 | 9 | 210 | 148 | 47 | 15 | 17 | 3 | 0 | 13 | 0 |
| donkey | 29 | 2 | 9 | 239 | 152 | 68 | 19 | 77 | 12 | 0 | 12 | 0 |
| duckhunt | 29 | 2 | 13 | 232 | 134 | 45 | 53 | 32 | 9 | 0 | 32 | 0 |
| edge | 29 | 0 | 7 | 388 | 294 | 87 | 7 | 77 | 9 | 2 | 11 | 0 |
| eflame | 29 | 2 | 2 | 619 | 446 | 132 | 41 | 56 | 36 | 1 | 38 | 0 |
| elight | 29 | 3 | 2 | 437 | 310 | 77 | 50 | 24 | 38 | 1 | 25 | 2 |
| falco | 29 | 3 | 7 | 301 | 195 | 49 | 57 | 29 | 23 | 0 | 31 | 0 |
| fox | 29 | 0 | 9 | 258 | 184 | 66 | 8 | 14 | 8 | 0 | 7 | 0 |
| gamewatch | 29 | 5 | 6 | 167 | 90 | 44 | 33 | 80 | 0 | 0 | 30 | 0 |
| ganon | 29 | 1 | 6 | 327 | 253 | 62 | 12 | 23 | 5 | 3 | 13 | 0 |
| gaogaen | 29 | 3 | 8 | 269 | 195 | 54 | 20 | 22 | 3 | 1 | 50 | 0 |
| gekkouga | 29 | 0 | 9 | 239 | 139 | 64 | 36 | 38 | 10 | 0 | 37 | 0 |
| ike | 29 | 1 | 8 | 237 | 153 | 65 | 19 | 17 | 20 | 0 | 39 | 2 |
| inkling | 29 | 6 | 9 | 294 | 135 | 67 | 92 | 91 | 4 | 1 | 55 | 0 |
| jack | 29 | 0 | 6 | 185 | 124 | 39 | 22 | 20 | 10 | 0 | 4 | 0 |
| kamui | 29 | 3 | 8 | 315 | 161 | 83 | 71 | 33 | 29 | 0 | 26 | 0 |
| ken | 29 | 1 | 9 | 164 | 122 | 32 | 10 | 8 | 0 | 0 | 14 | 0 |
| kirby | 29 | 0 | 8 | 295 | 215 | 54 | 26 | 16 | 7 | 1 | 4 | 0 |
| koopa | 29 | 1 | 7 | 320 | 202 | 104 | 14 | 25 | 21 | 0 | 16 | 0 |
| koopajr | 29 | 7 | 5 | 414 | 160 | 94 | 160 | 26 | 20 | 2 | 76 | 2 |
| krool | 29 | 3 | 7 | 231 | 122 | 77 | 32 | 49 | 0 | 0 | 24 | 0 |
| link | 29 | 2 | 8 | 186 | 143 | 33 | 10 | 33 | 17 | 0 | 13 | 0 |
| littlemac | 29 | 1 | 9 | 279 | 181 | 52 | 46 | 43 | 2 | 0 | 45 | 0 |
| lucario | 29 | 1 | 13 | 319 | 194 | 37 | 88 | 7 | 0 | 0 | 28 | 0 |
| lucas | 29 | 4 | 6 | 316 | 218 | 24 | 74 | 36 | 1 | 0 | 45 | 0 |
| lucina | 29 | 2 | 9 | 158 | 124 | 26 | 8 | 25 | 18 | 0 | 15 | 0 |
| luigi | 29 | 1 | 8 | 199 | 159 | 34 | 6 | 29 | 0 | 0 | 19 | 0 |
| mario | 29 | 4 | 11 | 188 | 128 | 34 | 26 | 48 | 2 | 1 | 29 | 0 |
| mariod | 29 | 3 | 6 | 193 | 133 | 41 | 19 | 51 | 0 | 0 | 19 | 0 |
| marth | 29 | 2 | 9 | 151 | 117 | 28 | 6 | 23 | 16 | 0 | 14 | 0 |
| master | 29 | 0 | 1 | 491 | 373 | 57 | 61 | 47 | 29 | 1 | 14 | 0 |
| metaknight | 29 | 3 | 7 | 348 | 206 | 104 | 38 | 41 | 30 | 2 | 28 | 3 |
| mewtwo | 29 | 3 | 10 | 357 | 234 | 71 | 52 | 35 | 3 | 2 | 19 | 0 |
| murabito | 29 | 6 | 8 | 196 | 106 | 38 | 52 | 41 | 0 | 1 | 41 | 0 |
| ness | 29 | 4 | 7 | 302 | 214 | 49 | 39 | 62 | 0 | 0 | 28 | 2 |
| packun | 29 | 1 | 9 | 283 | 201 | 68 | 14 | 12 | 34 | 0 | 10 | 0 |
| pacman | 29 | 7 | 6 | 264 | 165 | 24 | 75 | 155 | 12 | 1 | 46 | 0 |
| palutena | 29 | 1 | 7 | 239 | 162 | 61 | 16 | 34 | 11 | 0 | 11 | 0 |
| peach | 29 | 2 | 11 | 206 | 148 | 34 | 24 | 18 | 5 | 0 | 22 | 0 |
| pfushigisou | 29 | 1 | 6 | 313 | 177 | 87 | 49 | 33 | 2 | 1 | 21 | 2 |
| pichu | 29 | 1 | 4 | 379 | 240 | 47 | 92 | 81 | 0 | 0 | 40 | 0 |
| pickel | 29 | 20 | 3 | 471 | 109 | 102 | 260 | 88 | 7 | 1 | 136 | 11 |
| pikachu | 29 | 2 | 7 | 365 | 249 | 68 | 48 | 73 | 0 | 0 | 15 | 0 |
| pikmin | 29 | 0 | 9 | 237 | 134 | 22 | 81 | 63 | 0 | 0 | 66 | 0 |
| pit | 29 | 0 | 9 | 253 | 180 | 61 | 12 | 22 | 33 | 0 | 11 | 0 |
| pitb | 29 | 0 | 10 | 270 | 196 | 58 | 16 | 22 | 34 | 1 | 12 | 0 |
| plizardon | 29 | 5 | 8 | 239 | 128 | 62 | 49 | 16 | 7 | 1 | 54 | 0 |
| popo | 29 | 3 | 0 | 364 | 181 | 135 | 48 | 34 | 0 | 1 | 40 | 0 |
| purin | 29 | 4 | 6 | 175 | 132 | 34 | 9 | 28 | 2 | 0 | 16 | 0 |
| pzenigame | 29 | 0 | 7 | 270 | 119 | 111 | 40 | 18 | 1 | 0 | 39 | 0 |
| reflet | 29 | 5 | 6 | 399 | 302 | 42 | 55 | 89 | 18 | 0 | 32 | 0 |
| richter | 29 | 0 | 10 | 260 | 142 | 42 | 76 | 84 | 0 | 0 | 30 | 0 |
| ridley | 29 | 0 | 8 | 221 | 157 | 52 | 12 | 22 | 6 | 1 | 7 | 0 |
| robot | 29 | 3 | 6 | 333 | 234 | 38 | 61 | 52 | 0 | 0 | 20 | 0 |
| rockman | 29 | 5 | 3 | 401 | 207 | 78 | 116 | 63 | 15 | 0 | 67 | 0 |
| rosetta | 29 | 1 | 4 | 311 | 179 | 43 | 89 | 29 | 7 | 5 | 23 | 4 |
| roy | 29 | 3 | 8 | 264 | 181 | 65 | 18 | 27 | 11 | 0 | 23 | 0 |
| ryu | 29 | 3 | 8 | 161 | 114 | 26 | 21 | 9 | 0 | 0 | 25 | 2 |
| samus | 29 | 0 | 11 | 306 | 243 | 27 | 36 | 36 | 0 | 0 | 17 | 0 |
| samusd | 29 | 1 | 11 | 295 | 248 | 21 | 26 | 53 | 0 | 0 | 3 | 0 |
| sheik | 29 | 2 | 5 | 262 | 197 | 51 | 14 | 149 | 5 | 0 | 16 | 0 |
| shizue | 29 | 7 | 10 | 150 | 73 | 17 | 60 | 5 | 0 | 0 | 48 | 0 |
| shulk | 29 | 1 | 7 | 235 | 152 | 62 | 21 | 13 | 14 | 0 | 12 | 0 |
| simon | 29 | 0 | 9 | 262 | 157 | 42 | 63 | 85 | 1 | 0 | 30 | 0 |
| snake | 29 | 5 | 3 | 245 | 155 | 53 | 37 | 27 | 0 | 1 | 12 | 0 |
| sonic | 29 | 4 | 8 | 304 | 186 | 71 | 47 | 48 | 11 | 2 | 40 | 0 |
| szerosuit | 29 | 6 | 6 | 359 | 170 | 45 | 144 | 18 | 1 | 0 | 47 | 0 |
| tantan | 29 | 2 | 5 | 222 | 133 | 44 | 45 | 11 | 4 | 0 | 16 | 0 |
| toonlink | 29 | 0 | 6 | 202 | 142 | 39 | 21 | 14 | 21 | 0 | 50 | 0 |
| trail | 29 | 2 | 5 | 287 | 143 | 54 | 90 | 71 | 22 | 0 | 81 | 2 |
| wario | 29 | 2 | 9 | 201 | 98 | 60 | 43 | 21 | 2 | 2 | 20 | 2 |
| wiifit | 29 | 2 | 11 | 135 | 93 | 15 | 27 | 23 | 0 | 0 | 12 | 0 |
| wolf | 29 | 2 | 12 | 220 | 165 | 29 | 26 | 9 | 10 | 0 | 11 | 2 |
| yoshi | 29 | 5 | 5 | 206 | 123 | 42 | 41 | 14 | 0 | 0 | 47 | 0 |
| younglink | 29 | 1 | 6 | 286 | 167 | 85 | 34 | 17 | 34 | 2 | 8 | 0 |
| zelda | 29 | 2 | 10 | 307 | 202 | 70 | 35 | 47 | 15 | 0 | 41 | 0 |

## Not covered

- Moves that need another target: tethers, counters and reflectors (nothing attacks the fighter), command grabs at range,
  moves that only connect on an airborne target. Charge moves were tapped, not held; multi-part specials ran their first part
  (Pyra / Mythra's and the Trainer's swaps, Hero's menu, Steve's crafting). Entrances, victory poses and Final Smashes were
  not swept.
- The Mii fighters and Giga Bowser (not in the probe's demo route roster).
- Effect lifetimes on the game's side: its log has no handles, so a kill by handle cannot be paired with its start; ours'
  lifetimes are checked only against the window (stuck) and the game's ends by kind.
- Looks: level 1 compares the requests and whether ours draws at all; how an effect looks (colour, shape, size on screen) is
  only sampled in level 3 and otherwise left to fxdrawdiff / sidebyside on single moves.
- Hand-made drawers (smash flash, jump ring, cliff catch, KO star, muzzles ...) draw without a draw-list tag of their own, so
  their triangles count for whatever tag came before: "never drawn" can miss them (no false "never drawn", but a hand-made
  set cannot be proven drawn either).
