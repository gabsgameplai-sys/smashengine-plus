# The sounds' labels (AUDIO-LABELS, 2026-12-20)

Every game sound the five adapters play now carries a rough label and an element on its mixer voice (`AuVoice.label`,
`AuVoice.element`; `engine/audio/au_label.h`). Same vocabulary in SSB64, Melee, Brawl, Smash 4 and Ultimate. It only labels
sounds: what plays and how loud are unchanged, and nothing synced reads it. This doc covers how a label is chosen, the tables
for each game, the numbers measured, what it gets wrong, and how the labels could be used later.

## 1. The vocabulary

Labels (a flat enum, `AuLabel`):

| group    | labels |
|----------|--------|
| contact  | `hit_small`, `hit_big`, `shield_hit`, `shield_break`, `clank`, `item_hit`, `explosion` |
| moves    | `charge`, `fire` (a shot's release), `swing` (an attack's whoosh), `projectile` (a projectile's own sound) |
| body     | `step`, `land`, `jump`, `dodge`, `ledge` |
| big      | `ko`, `final_smash`, `hit_extra` (the launch whoosh, a critical hit's ping) |
| voices   | `voice` (kind unknown), `voice_attack`, `voice_hurt`, `voice_ko`, `voice_taunt`, `narrator`, `crowd` |
| world    | `stage`, `item`, `ui`, `other` |

Elements (`AuElement`): `physical`, `slash`, `fire`, `electric`, `ice`, `water`, `magic` (darkness, PSI, aura, magic), `wind`,
`grass` (flower), `explosive`, `none`. `au_element_is_magic` groups them coarsely: fire, electric, ice, water, magic, wind and
grass count as magic; physical, slash and explosive count as physical. Only contact, move and big labels get an element.
Voices, steps, the UI and the stage get `none`.

## 2. How a label is decided

The adapter takes the event's cause when it spawns the event (`au_cause_take`, right after the step that emitted it), and
labels the voice when the voice starts (`au_label_apply`). The first rule that gives an answer wins:

1. **Override.** `data/audio_labels.toml`, `[<game>]` with `"<id or name>" = "<label>[,<element>]"`. These are the player's
   corrections. The keys use the same ids the log prints.
2. **The adapter's hint**, for what it knows for certain:
   - the narrator (`SM_EV_NARRATE`);
   - footsteps and landings (Melee's `MSFX_F_STEP` with its kind, Smash 4's `S4SE_F_STEP`, Ultimate's `USE_F_STEP` /
     `USE_F_LANDING`);
   - the stage's own schedule (Ultimate's `stage()` sounds);
   - Smash 4's common clank;
   - a voice (the voice flags and banks);
   - a hit sound (`SSB64_SFX_F_HIT`, `MSFX_F_HIT`, `BRAWL_EV_HIT_SFX`, `S4_EV_HIT_SE`, `ULT_EV_HIT_SE`).
3. **The cause**, read off the World (`au_cause_from_world`):
   - the entity's kind (fighter, article, item, stage);
   - its fighter's action state, mapped to a shared group by that game's own table (§3);
   - this tick's contact in the hit log (hit, shield, clank) and the knockback;
   - the hitbox's element and sound attribute;
   - whether one of the fighter's articles has just appeared.

   The rules:
   - A **hit** with a shield contact is `shield_hit`; with a clank contact it is `clank`.
   - Otherwise a hit is **big** if any of these holds:
     - the event's level is L or LL (the top level of SSB64's and Melee's three);
     - the hit launched into tumble (knockback 80 or more, every game's threshold);
     - the attacker was in a smash attack or a Final Smash.
   - A hit is **small** if its level or knockback is known and none of the above holds. Only when nothing at all is known
     does loudness decide (rule 5).
   - The event's level alone isn't enough: it is the move's sound, not its strength. Mario's forward smash plays M in Brawl,
     and a jab at high percent can launch.
   - A **voice** gets its kind from its fighter's group:
     - damage, guard hit, shield break → `voice_hurt`;
     - dead → `voice_ko`;
     - taunt, entry → `voice_taunt`;
     - attacks, specials, throws, jumps, ledge, dodges → `voice_attack`.
   - **Other sounds**, by owner:
     - a stage's → `stage`;
     - an item's → `item`, or `item_hit`, or `explosion`;
     - an article's → `fire` on its first frame, `projectile` after.
   - **Other sounds of a fighter**, by its group:
     - dead → `ko`; final → `final_smash`; smash hold → `charge`;
     - a special → `fire` when one of its articles has just appeared, `charge` when the sound loops, `swing` otherwise;
     - attack, smash, throw → `swing` (`fire` with a new article);
     - jump, land, dodge, ledge → the same label; move → `step`;
     - guard hit → `shield_hit`; shield break → `shield_break`; item → `item`.
4. **The name** (Brawl's, Smash 4's and Ultimate's banks are named):
   - `narration`, `vc_`, `voice`, `audience` / `cheer`;
   - `clank` / `sousatu` / `offset` (as an override);
   - `bomb` / `explo`, `critical`, `blowaway`, `nodamage`, `final`, `kill` / `dead`;
   - `swing`, `_hit` / `hit_` / `damage`, `charge`, `shot` / `shoot`, `step`, `landing`, `jump`, `escape`, `cliff`, `item`,
     `stage`, `menu` / `system`.

   Some names say more than the state does. A voice, the narrator, the crowd, an explosion, a clank, a KO, a step and a
   landing are therefore read from the name *before* the cause: a footstep plays inside a dash attack, a "voice" plays on
   the SFX bus.
5. **Loudness**, only for a hit whose strength nothing else gave. The measure is the RMS over the first 150 ms of the sound's
   PCM, in dBFS, plus 20·log10 of the level the adapter plays it at (`au_label_measure`). A hit at or above the game's
   `split_db` is big.
6. `other`.

Elements:
- **Hits.** The element comes from the contact's hitbox (`Hitbox.element`, else its sound attribute), mapped by the game's
  table. If there is none, it comes from the hit sound's own type.
- **Swings, charges, shots and projectiles.** The element comes from the entity's first active hitbox. If none is active, it
  comes from the slot it used last: its fields stay after it goes off, because a swing's whoosh comes before its hitbox. If
  neither is known, it comes from what the same entity's same state had before.
- A hitbox of another game's entity (a mixed match) isn't read with this game's tables.

## 3. Per-game tables (in each adapter, beside the game's numbering)

| game | state numbering | groups from | element |
|------|-----------------|-------------|---------|
| SSB64 | nFTCommonStatus (`SSB64_ST_*`) | dead 0..3, entry 5, move 11..19, jump 20..25, land 31/32/59/214..219, damage 37..57 / 67..81 / 171..188, ledge 84..99 (attacks 92..95), items 100..151, guard 152..155 (155 guard hit), dodge 156/157, shield break 158..165, throw 166..170, taunt 189, smash 202..208, attack 190..213, specials 220+ | `SSB64_ELEMENT_*` (1 fire, 2 electric, 3 slash, 5 freezing), else the hitbox's sound kind; a hit FGM's kind and level from `dFTMainHitCollisionFGMs` inverted (coin and fan have one sound for all levels: no level) |
| Melee | ftCommon_MotionState (`MS_*`) | the enum's ranges; items 92..177; specials 341+ (MS_COUNT); no smash-charge state, no Final Smash | the shared `SM_EL_*` (Melee's own); a hit's severity from `lbColl_803B9880` inverted |
| Brawl | Fighter.pac action ids (`BST_*`) | Smash 4's numbering one lower from the guard to the air attack (holds 0x2B/0x2E/0x31), ledge 0x73..0x7B, shield break 0x56..0x5A, dead 0xBD, specials 0x112+ | `BRAWL_ELEMENT_*` (2 slash, 3 electric, 4 ice, 5 fire, 14/17 flower/grass, 18 water, 19/21 darkness/aura); a hit's sound type (1 punch, 3 sword, 7 electric, 8 fire, 9 water, 11 bomb, 16 magic) |
| Smash 4 | the MSC status ids (`S4ST_*`) | the enum's ranges; items 0x8A..0xA2; dead 0xB1, taunt 0x14D, entry 0x14F, specials 0x152+ | Brawl's element numbering, else the hitbox's sound type (`Hitbox.sound` >> 8: Ultimate's COLLISION_SOUND_ATTR numbering) |
| Ultimate | FIGHTER_STATUS_KIND (`UST_*`) | the enum's ranges; sleeps 0x1A3..0x1AA as damage; taunt 0x1D7, entry 0x1D9, specials 0x1DC+ (fighters' own from 0x1E0) | COLLISION_SOUND_ATTR (`Hitbox.sound` & 0xFF and the hit event's attr: punch/kick physical, cutup slash, elec, fire, water, grass, bomb, magic, the blasters electric) |

Where a game lacks the information, the label falls back to the bank, the name and the loudness:
- No Final Smash state is told apart in Brawl, Smash 4 or Ultimate; the sounds' names say "final".
- Brawl's taunt states aren't mapped.
- Ultimate's shield-break states aren't mapped.
- Melee has no smash-charge state.
- SSB64 and Melee have no names, so a sound with no cause reads `other`.

## 4. Numbers

**The hits' measured level by event level.** dB is RMS over 150 ms × the play level. The source is `build-fe/hitloud` (every
common hit sound through its adapter) with the label log on, checked against the matches below with
`tools/audio_labels.py split`:

| game | S (0) | M (1) | L (2) | split_db (the medians' midpoint, small vs big) |
|------|-------|-------|-------|------|
| SSB64 | -17.1 | -19.0 | -15.6 | -16.4 |
| Melee | -19.1 (matches -22.7) | -17.7 | -14.9 (matches -12.7) | -17.0 |
| Brawl | -16.4 | -15.8 | -16.0 | -16.1 (loudness barely tells Brawl's levels apart) |
| Smash 4 | -10.9 | -9.9 | -8.0 | -9.1 |
| Ultimate | -14.3 (matches -14.5) | -10.7 (-10.1) | -9.1 | -11.0 |

Loudness is a weak split: within a game the levels are a few dB apart, and Brawl's barely differ. That is why it only decides
a hit nothing else describes. In these runs that was one voice in Ultimate and none elsewhere.

**Counts from the verification runs.** These are headless app runs with `--screenshot --audio-wav` (offline audio, dummy
driver):
- Mario vs Link, `--demo-long-match`;
- Captain Falcon vs Marth, `--demo-long-match`;
- Samus vs Fox on a script (a charge shot, the blaster, a roll, a taunt, a shield);
- SSB64 Mario vs Mario on a jab, tilt and smash script, plus `ssb64sim --wav-out` over the suite's `hits_*` scenarios (SSB64's
  demo fight never connects).

| game | voices | by cause / hint / override | by name / loudness | other |
|------|--------|-------------------|-------------------|-------|
| SSB64 | 268 | 97% | 0% | 3% |
| Melee | 355 | 96% | 0% | 4% |
| Brawl | 604 | 41% | 54% (the footsteps and landings are named and the name wins) | 5% |
| Smash 4 | 402 | 72% | 22% | 6% |
| Ultimate | 453 | 90% | 7% | 3% |

Labels per game:
- **SSB64:** swing 107, voice_attack 51, hit_big 20, charge 19, step 12, hit_small 10, narrator 8, voice_ko 8, ko 8, other 8,
  fire 5, land 4, voice_hurt 3, dodge 2, jump 2, voice_taunt 1.
- **Melee:** swing 110, land 58, step 54, hit_small 48, voice_attack 37, other 15, hit_big 8, narrator 6, voice_ko 4, ko 4,
  fire 4, voice_hurt 2, dodge 2, jump 2, voice_taunt 1.
- **Brawl:** step 193, swing 191, hit_small 76, land 57, other 30, voice_attack 13, narrator 12, fire 7, hit_big 6, jump 4,
  voice_hurt 3, ko 3, voice_ko 3, voice_taunt 1, ledge 1, voice 1, shield_hit 1, dodge 1, charge 1.
- **Smash 4:** swing 122, step 111, hit_small 47, other 28, land 22, voice_attack 18, narrator 15, fire 13, hit_big 8,
  voice_hurt 5, dodge 5, jump 3, clank 3, voice_taunt 1, shield_hit 1.
- **Ultimate:** swing 152, step 68, hit_small 48, stage 44, voice_attack 34, land 22, other 15, narrator 14, hit_big 10,
  hit_extra 7, ko 7, fire 7, jump 6, voice_hurt 6, voice_ko 5, dodge 3, clank 2, voice_taunt 1, voice 1, charge 1.

Elements per game (none / physical / slash / fire / electric):

| game | none | physical | slash | fire | electric |
|------|------|----------|-------|------|----------|
| SSB64 | 130 | 126 | 0 | 4 | 8 |
| Melee | 194 | 111 | 45 | 4 | 1 |
| Brawl | 332 | 195 | 69 | 5 | 3 |
| Smash 4 | 230 | 100 | 69 | 0 | 3 |
| Ultimate | 250 | 131 | 60 | 8 | 4 |

The fighters in these runs have no ice, water, magic or explosive moves.

Spot checks:
- Jabs and tilts read small: Ultimate punch_hit_s / sword_hit_s, Brawl punch_hit_s, SSB64 FGM 0x28.
- Smashes read big: SSB64 0x25 at L from AttackS4; Melee severity 2.
- KO hits read big from their knockback: Brawl and Smash 4 *_hit_m at knockback 89..135; Ultimate kick_hit_m at 90..137.
- Voice clips get their kind: `vc_*_attack*` → voice_attack, `*_damage*` → voice_hurt, `*_missfoot*` → voice_ko, the entry
  line → voice_taunt.
- The narrator's calls → narrator.
- Final Destination's thunder and ambience → stage.

## 5. Misses seen, and what's rough

- **Samus's charge shot in Brawl, Smash 4 and Ultimate.** Its start reads `fire`, because the charging ball is an article that
  appears at the charge's start. In SSB64 the charge loop reads `charge`.
- **Fox's reflector loop** reads `charge` (a looping sound in a special). His blaster's holster sounds (Special_N02/N03) read
  `swing`.
- **A special's sounds** are `swing`, `charge` or `fire` by loop and by new articles only. A per-fighter state table (which
  special statuses are charges) would fix both of the above.
- **Shields.** The shield's on/off sounds are `other`; for Brawl and Smash 4 that is an override. SSB64's shield-hit FGMs
  (0xd, 0xe) read `other` in guard states, because a shielded hit sends no hit-sound event there.
- **Entries** (Mario's pipe, Link's appear sounds) are `other`.
- **Melee's and SSB64's ids carry no names**, so the per-game CSV lists ids only.
- **The simulators' `--wav-out` renders** take the cause as the sim emitted the event (mid-step). This World has no
  knockback yet, so a hit's strength there comes from its level and the attacker's group.
- **Elements before the first hit.** A fighter's first swing in a match has no element until one of its hitboxes has been
  out once.

## 6. Tools

- `$SM_AU_LABEL_LOG=1` (stderr) or `=FILE` (appended to): one line per labelled voice.
- The app logs the totals at exit (`audio: labels: ...`).
- `tools/audio_labels.py report LOG...`:
  - counts per game, per label, per element and per rule, plus the coverage;
  - examples per label;
  - writes `<cache>/<game>/audio_labels.csv` (game, id, name, label, element, how, group, plays, median dB) to skim and
    correct.

  The table lists what was heard: a sound's label needs its cause, which only a play has. A table of every sound in the banks
  would only have names and loudness.
- `tools/audio_labels.py split LOG...` prints the hits' levels and a suggested split per game.
- `engine/audio/tests/label.c` (ctest `audio_label`) checks the rules, the overrides file and that the label reaches the voice.

## 7. Later uses (not done: no ducking or priority changes yet)

**Voice stealing across games.** Each game's adapter gives its own priority on its own scale. In a mixed match one `AuPolicy`
(the stage game's) compares them as if they meant the same thing. A shared priority by label would make "which voice gives
way" mean the same in every game:
- the narrator and KO voices first;
- then `hit_big`, `ko`, `final_smash`, `voice_*`;
- then `hit_small`, `clank`, `shield_*`, `fire`, `explosion`;
- then `swing`, `charge`, `projectile`;
- then `step`, `land`, `jump`, `dodge`, `ledge`, `stage`, `other`.

The policy's `steal` would read `AuVoice.label` (already on every voice) instead of, or before, the game's priority. It would
keep the game's own priority to break ties within a label.

**Narrator ducking.** When a `narrator` voice starts, the mixer could lower the others by label:
- `step`, `swing` and `stage` most;
- `hit_*` a little;
- other voices not at all.

That needs a per-voice gain (`AuVoice.gain` exists, the presentation's own) set from a duck envelope keyed by label. The
rhythm fight's hit-sound picks could also filter by label instead of by event kind.
