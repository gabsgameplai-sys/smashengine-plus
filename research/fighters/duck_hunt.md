# Duck Hunt — mechanics brief

> **Tier 4 (DESIGN §3): unverified, summarised from community wikis.** Claims to check against the
> game files and traces at port time, never facts. Frame numbers are approximate.
> Engine ids: `duck_hunt` (data/fighters.toml); sm4sh kind `duckhunt`, ultimate kind `duckhunt`.

## Smash 4 (target 1.1.7)

### Unique systems

**An off-screen shooter.** The dog and duck are the fighter; the NES Zapper "player" who shoots
cans, pigeons and in the smash attacks is not a body, just hitboxes/effects the moves spawn. Shots
come from the screen, aimed at the object, marked by a target reticle in the player's colour.

**Live objects with follow-up input.** Trick Shot's can and Clay Shooting's pigeon persist after
their move ends. Further neutral/side special presses don't start new moves; they make the
Zapper shoot the existing object (an input routed to an article, the trickiest part to port). The
special can be pressed for this even while Duck Hunt is grabbing, grabbed or otherwise unable
to act (the only projectile with that property, per the wiki). If both a can and a pigeon are out,
a press goes to the pigeon (stated for Ultimate; check SSB4).

### Specials

#### Neutral — Trick Shot
The dog kicks out a can (one at a time). Each further neutral-special press shoots it forward and
up a little; each shot makes it fall faster and arc lower. It explodes on touching an opponent, after
~10 s, or after the 8th shot. Shots near opponents do tiny damage; the blast does ~9–12% (more
shots = more damage), flame effect, KO ~160%. The blast can hurt Duck Hunt. Anyone can hit the can
with attacks or projectiles to push it (a hit from the other side sends it back), and it blocks
incoming projectiles. Owner/credit when an opponent hits it, and whether the blast then counts as
theirs: unclear from the wiki — read the article's owner change in the script.

#### Side — Clay Shooting
The dog throws a clay pigeon that glides slowly (angle set by the smash input), ~2% per contact.
Pressing side special again fires three automatic shots, the third shooting it down (total ~10%
if all connect). Unshot, it eventually falls. Most damaging hitboxes destroy it.

#### Up — Duck Jump
The duck carries the dog up and around; steerable, slow, no hitbox. Ends helpless; no attacks or
air dodge during it in SSB4. Duck Hunt can also wall jump.

#### Down — Wild Gunman
Summons one of five 8-bit gunmen in front, who shoots after his own delay. The five appear in a
shuffled cycle (each once before the cycle resets). Damage (~): short white 4%, tall white 4%,
black 5%, orange "leader" 6% (fastest draw), sombrero 7%. Gunmen are hittable: ~5% damage
before firing disables one. On-screen limit: not stated in the summary — check (believed 2).

### Notable normals and throws
- **All three smashes** are Zapper shots: three successive hitboxes (fsmash in front, usmash
  above, dsmash at both sides). In SSB4 the early hits' knockback often pushes foes out of the
  final hit — that unreliability is how the game behaves, keep it.
- Most other normals are dog/duck physical hits.

### Final Smash
**NES Zapper Posse**: a hit traps foes in a scene where the Wild Gunmen and the Zapper shoot them
repeatedly, then a final blast.

Sources: https://www.ssbwiki.com/Duck_Hunt_(SSB4), https://www.ssbwiki.com/Trick_Shot,
https://www.ssbwiki.com/Clay_Shooting, https://www.ssbwiki.com/Wild_Gunman

## Ultimate (target 13.0.x)

### Changes from Smash 4
- Trick Shot: can travels farther, less endlag, can be hit in midair by either side; when hit by
  an attack, the blast launches foes away from the side of the can that hit them (not by Duck
  Hunt's facing).
- Clay Shooting: each press fires **one** shot (more presses, more shots); shots only connect
  while the pigeon is slow enough. A hit holds the foe in place (combo starter). The destroyed
  pigeon's debris is a multi-hit (last hit stronger) flying out in several directions, and can
  hurt Duck Hunt if an opponent destroyed it.
- Duck Jump: after ~50 frames it can be cancelled into an attack or air dodge (still helpless
  afterwards).
- Wild Gunman: more damage each (~8/8/9/10/11%) and real KO power (~148–196%); disabled gunmen keep
  a hurtbox and act as a wall that blocks attacks.
- Smashes: angles and set knockback changed so the hits chain into the last one reliably.

### Final Smash
**NES Zapper Posse** again.

Sources: https://www.ssbwiki.com/Duck_Hunt_(SSBU), https://www.ssbwiki.com/Clay_Shooting,
https://www.ssbwiki.com/Wild_Gunman

## Verify checklist
- [ ] Kick a can; each press shoots it; it explodes on the 8th shot, on touching a foe, or ~10 s.
- [ ] Can arc gets lower with each shot.
- [ ] Only one can at a time; second neutral special shoots instead of kicking.
- [ ] Blast hurts Duck Hunt if he's in it.
- [ ] Opponent hits the can: it moves away from them; see whom the blast hurts and credits.
- [ ] Press special while being grabbed: the Zapper still shoots the can.
- [ ] Clay Shooting: (SSB4) one press = 3 shots, pigeon down; (Ultimate) one shot per press.
- [ ] Attack the pigeon with a normal: it breaks.
- [ ] Duck Jump steerable and helpless after; (Ultimate) attack or air dodge out after ~50 frames.
- [ ] Wild Gunman cycles all five before repeating; hit one for ~5% before it fires: it doesn't.
- [ ] (Ultimate) A disabled gunman blocks a projectile.
- [ ] Fsmash: three shots; SSB4 often drops the last one, Ultimate connects all.

## Mechanics audit 2026-12
SSBWiki read (Duck Hunt (SSBU), with its changes from Smash 4), Tier 4; statuses checked against our code on 2026-12-02.

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| The duck places the smash attacks' boxes, with a delay | Smash 4 | IMPLEMENTED | resident duck weapon (sm4sh_match.c, kind 268); claims sm4sh.duckhunt.resident-item, -smash-duck, -smash-delay, -fsmash-height | H |
| The duck places the smash attacks' boxes | Ultimate | PARTIAL | the smashes compare with windows (ult.w51e.duckhunt-smash-box) | H |
| Trick Shot can (kick, gravity, shot by further presses) | Smash 4 | PARTIAL | the can is a straight "simple weapon" (sm4sh_match.c kSimpleWeapons): no fall, no shot, no hop; traces exist (tests/sm4sh/sp_duckhunt_n_*) but the article is not built | H |
| Trick Shot can (flight, shot, hop, explosion on a shield) | Ultimate | IMPLEMENTED | ult_ft_duckhunt_art.inc; claims ult.duckhunt.can-flight, -can-shot, -air-release, ult.w54b.can-explode; sp_duckhunt_canair whole. Open: the shot also hurting a fighter next to the can (_shoot to 620) | H |
| Can explodes after its last shot or on a timer | Smash 4 | MISSING | no can state | M |
| Can explodes after its last shot or on a timer | Ultimate | MISSING | only the shield contact bursts it; when its life runs out it just ends | M |
| Other fighters hit the can | Ultimate | PARTIAL | the Gunman's shot on the can is fitted (ult.duckhunt.gunman-can); a fighter's attack on it is not recorded | L |
| Clay Shooting (pigeon flight; smash vs tilt throw) | Smash 4 | PARTIAL | straight simple weapon; no arc, no break | M |
| Clay Shooting flight | Ultimate | IMPLEMENTED | ult_ft_duckhunt_art.inc; sp_duckhunt_clayhit whole. The smash-throw test is a guess (stick past 0.5, see the code) | M |
| Second press shoots the pigeon; its fragments | both | MISSING | no shot at the clay and no fragments in either engine | M |
| Wild Gunman (five kinds, own timing, HP, falls when hit) | Smash 4 | MISSING | the gunman article (0) is not made (claim sm4sh.articles.duckhunt-article-numbers) | M |
| Wild Gunman | Ultimate | IMPLEMENTED | ult_ft_duckhunt_art_gunman.inc; claims ult.duckhunt.gunman-*; sp_duckhunt_gunman2, _gunkinds_a / _b whole. In play the kind is drawn from our match RNG, since the game's draw cannot be reproduced | M |
| One Gunman at a time | Ultimate | IMPLEMENTED | ult_article.c:1039 | L |
| Duck Jump | Smash 4 | PARTIAL | approximate MSC; recorded (sp_duckhunt_hi_miss) but not compared | M |
| Duck Jump | Ultimate | IMPLEMENTED | sp_duckhunt_uphit whole | M |
| Duck Jump cancel into an attack or air dodge | Ultimate | PARTIAL | the lua runs it; no recording | L |
| Final Smash | both | N/A | out of scope (docs/PORTING.md §9.1) | L |

Notes: leads from the page, not facts: the can takes up to nine presses before it smokes and bursts, and the burst comes on its own a set time after the eighth shot.

Sources: https://www.ssbwiki.com/Duck_Hunt_(SSBU)
