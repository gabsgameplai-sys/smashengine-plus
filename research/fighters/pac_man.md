# Pac-Man — mechanics brief

> **Tier 4 (DESIGN §3): unverified, summarised from community wikis.** Claims to check against the
> game files and traces at port time, never facts. Frame numbers are approximate.
> Engine ids: `pac_man` (data/fighters.toml); sm4sh kind `pacman`, ultimate kind `pacman`.

## Smash 4 (target 1.1.7)

### Unique systems
Pac-Man's kit is built on **objects that become items**: thrown fruit, the hydrant and the
trampoline all outlive the move that made them and can be used by other fighters. A port needs the
item layer (pick-up, throw, owner, hit-to-launch) working for him, not just hitboxes.

**Bonus Fruit cycle** (the stored resource):
- Holding special cycles through 8 objects in fixed order: Cherry → Strawberry → Orange → Apple →
  Melon → Boss Galaxian → Bell → Key. Reaching the Key stops the cycle (he pockets it, it does not
  wrap). Full cycle to the Key ~142 frames (~2.37 s).
- Releasing throws the currently shown object. Shield, jump or dodge while cycling **stores** the
  current fruit; the next press throws it, and holding resumes cycling from the stored fruit.
- Getting hit while cycling, or while holding a caught fruit, has a high chance to make the
  holder drop it.
- Thrown fruit is an item: opponents (and Pac-Man) can catch it mid-flight and throw it back.

| Object | Dmg SSB4 (~) | Behaviour |
|---|---|---|
| Cherry | 4% | short bouncing arc, very low knockback |
| Strawberry | 6% | like Cherry, a bit farther |
| Orange | 8% | fast straight shot, semi-spike angle |
| Apple | 9% | bouncing arc, vertical knockback |
| Melon | 12% | slow heavy arc, diagonal knockback |
| Galaxian | 9% | quick loop then angled flight; drops as an item if it hits a wall |
| Bell | 8% | high arc, stops short, **paralyses**; passes through ground on its rising arc |
| Key | 15% | fast straight line, strongest (wiki: may pass through targets — verify) |

### Specials

#### Neutral — Bonus Fruit
See the cycle above. The thrown object is a reflectable projectile-item.

#### Side — Power Pellet
Hold to lay a trail of Pac-Dots (up to 6) ending in the Power Pellet; the trail can be steered.
On release Pac-Man (as 2D Pac-Man) chomps along the dots and then the pellet: startup hit ~10%,
travel ~4%, final ~12%; a full trail is a strong edge KO. Wiki mentions armor once the pellet is
eaten (verify). If interrupted, the pellet stays as a small healing pickup (~2%) anyone can eat.
Used for horizontal recovery; ends in a helpless/fall state in the air (verify).

#### Up — Pac-Jump
Places a trampoline under him and bounces; repeated uses bounce off the same trampoline, each
higher; the 3rd bounce is the max and the next one breaks it. Very fast (~f4), unblockable hitbox
while rising. Ends helpless after the jump. Whether opponents can bounce on it in SSB4: verify.

#### Down — Fire Hydrant
Drops a hydrant (one at a time). It sprays water in two directions every so often: no damage,
pushes fighters (good for gimping). Dropped in the air it falls and hits on the way down. It is a
hittable object: an attack of ~13% or more launches it as a ~13% projectile that KOs ~147% at the
edge. It slides down slopes. Whether opponents launch it in SSB4 vs only Pac-Man: verify (the
Ultimate page lists opponent launching as new).

### Notable normals and throws
- **Grab** is a tractor beam (Power Pellet with a hand): long, slow; three short-lived grabboxes
  in sequence, none at full extension. Infamously the worst grab in SSB4.
- **Smashes** use ghosts: fsmash Blinky (~16%), usmash Inky (two hits), dsmash Pinky and Clyde
  on both sides. All high start-up and end lag.
- Note from data/fighters.toml: his long back throw ate the roster sweep's aerial segment.

### Final Smash
**Super Pac-Man**: becomes a huge 2D Pac-Man, chomps (~15% per hit), and wraps around the screen
horizontally; caught foes show as ghost eyes during hitstun.

Sources: https://www.ssbwiki.com/Pac-Man_(SSB4), https://www.ssbwiki.com/Bonus_Fruit

## Ultimate (target 13.0.x)

### Changes from Smash 4
- **Fruit recycling**: if Pac-Man catches a fruit he threw or dropped, it goes back into Bonus
  Fruit and cycling resumes from it. Reflected fruit can be recycled if caught; pocketed (stored)
  fruit can't be "re-caught". Cycling is faster; fruit vanishes sooner after hitting; an item can
  be Z-dropped only once before it becomes uncatchable. Damage tweaks (Cherry ~4.3, Orange ~7.5,
  Apple ~9.5, Bell ~7.5, Key ~16).
- **Power Pellet** travels much farther (full charge ~ the length of FD) and no longer tumbles on
  ground contact; it can continue along the floor.
- **Pac-Jump**: the trampoline has a hurtbox (opponents can break it), allows three uses, and any
  fighter can bounce on it.
- **Fire Hydrant**: opponents can launch it with attacks; it loses more height and speed per
  bounce.
- **Grab** much faster, one continuous grabbox.
- Less landing lag on most aerials.

### Final Smash
**Super PAC-MAN**: now moves automatically and loops round the screen, speeding up, rather than
a player-steered dash.

Sources: https://www.ssbwiki.com/Pac-Man_(SSBU), https://www.ssbwiki.com/Bonus_Fruit

## Verify checklist
- [ ] Hold neutral special: the 8 objects cycle in order and stop at the Key (no wrap).
- [ ] Shield/jump during the cycle stores the fruit; the next tap throws it; hold resumes from it.
- [ ] Each fruit's arc: Orange straight, Galaxian loop, Bell high arc that stops short and
      paralyses, Key fast and straight.
- [ ] An opponent catches a thrown fruit and throws it back (works like an item).
- [ ] Hit Pac-Man while cycling: he sometimes drops the fruit as an item.
- [ ] (Ultimate) Catch your own thrown fruit: it returns to the cycle at that fruit.
- [ ] Power Pellet: dot trail steers; interrupted pellet stays as a small heal.
- [ ] Pac-Jump three times in one airtime: heights increase; the 4th use breaks the trampoline;
      helpless after.
- [ ] (Ultimate) Another fighter bounces on the trampoline; attacking it breaks it.
- [ ] Hydrant: only one exists; water pushes without damage; a strong hit launches it as a
      projectile; dropped from the air it damages on the fall.
- [ ] Tractor-beam grab: whiff lag long (SSB4), clearly faster (Ultimate).
- [ ] Super Pac-Man wraps across the screen edge.

## Mechanics audit 2026-12
SSBWiki pages fetched 2026-12-02 (summaries only, Tier 4); statuses checked against our code on 2026-12-02.

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Bonus Fruit cycle by charge (cherry to key), hold, cancel, throw, flight and hit | Ultimate | IMPLEMENTED | sp_pacman_art, _hold, _hit verified (specials_audit_banjo_pacman.md; claims ult.pacman.key-throw, key-scale); the fruits held in his hand are not modelled (divergence ult.pacman.fruits-hydrant-trampoline) | H |
| Bonus Fruit cycle and throw statuses | Smash 4 | IMPLEMENTED | R8-S4-PACFRUIT: the fruit is an item in his hand, thrown, bouncing, lying, hitting and picked up by others (claims sm4sh.pacman.fruit-*; tests/sm4sh/sp_pacman_fruit_*, sp_pacman_n_*); left: divergence sm4sh.pacman.fruit-rest | H |
| Opponent catches the thrown fruit; Pac-Man re-grabbing his fruit continues the cycle; one Z-drop | both | MISSING | no catch of a thrown fruit found (`FighterUtil::is_valid_auto_catch_item` answers no in `ult_lua_nat.c`) | M |
| Fire Hydrant: fall, stand as a floor, water up or to the sides, one at a time, life | Ultimate | IMPLEMENTED | `ult_article.c` hydrant (claims ult.pacman.hydrant-floor, -shoot, -aim, -end, -search, -one) | H |
| Fire Hydrant launched by a hit (about 13%), ownership to the hitter, reflect / pocket | Ultimate | MISSING | the hydrant takes no hits in our code | M |
| Fire Hydrant | Smash 4 | MISSING | neither article made: Pac-Man falls through (divergence sm4sh.pacman.hydrant) | H |
| Power Pellet: steered dot trail, chase, return, cut | Ultimate | IMPLEMENTED | claims ult.pacman.pellet-article, -steer, -eat, -dots, -cut; the air steering height partial (claim pellet-air-height) | H |
| Super armour after eating the pellet | Ultimate | IMPLEMENTED | PB-ARMOR-U: the generic armour reads his status code's `set_no_reaction_mode_status` (claims ult.armor.*); not recorded | L |
| Power Pellet | Smash 4 | PARTIAL | start statuses run; the pellet's steering and the chase are not (divergence sm4sh.pacman.trampoline-pellet) | H |
| Pac-Jump: three bounces rising higher, the break, attack scaling per bounce | Ultimate | IMPLEMENTED | `ult_article_tier2.inc` trampoline; claims ult.pacman.trampoline, -bounce, -third, bounce-jumps, hi-attack-scale | H |
| Trampoline used by other fighters; hurtbox that foes can damage (Ultimate) | Ultimate | PARTIAL | the bounce test takes any fighter falling helpless onto it, but a non-helpless opponent's forced jump and the trampoline's hurtbox are not modelled | M |
| Pac-Jump | Smash 4 | PARTIAL | the rise runs to the apex; no trampoline article (divergence sm4sh.pacman.trampoline-pellet) | H |

Sources: https://www.ssbwiki.com/Pac-Man_(SSB4), https://www.ssbwiki.com/Pac-Man_(SSBU)
