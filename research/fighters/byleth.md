# Byleth (Ultimate) — mechanics brief

> **Tier 4** (DESIGN §3): community sources, unverified against the game. Not a claims.toml entry.
> Frame numbers are approximate; exact values come from the game files at port time.
> Engine kind: `master` (data/fighters.toml). Written 2026-10-04.

## At a glance

Slow, long-ranged weapon fighter. No meter: the "system" is that the **input direction picks the
weapon** (four Heroes' Relics), each with its own speed/power profile, plus a **tether** up special
that can also hit opponents and bounce off them. For porting: a weapon-swap on the model per move
(visual only), Areadbhar's **tipper** hitboxes, a tether that grabs ledges and wall-jumps, and a
very slow armored down special.

## Unique systems

**Weapon by direction** (moves are otherwise ordinary; the weapon changes the model and the hitbox
profile):
| Weapon | Used by | Character |
|---|---|---|
| Sword of the Creator (sword / whip) | jab, tilts, up smash, up air, grab/throws, up B | mid speed; the whip form gives reach |
| Areadbhar (lance) | forward smash, forward/back air, side B | long; tip does ~1.5× the shaft |
| Aymr (axe) | down smash, down air, down B | very slow, huge damage, KB and shield damage |
| Failnaught (bow) | neutral air, neutral B | nair swings the bow; neutral B fires arrows |

Sources: https://www.ssbwiki.com/Byleth_(SSBU)

## Specials

### Neutral B — Failnaught
Chargeable arrow. Uncharged ~12% (fires ~f45); full charge ~29%, becomes an energy projectile that
can be absorbed, fires around f114 if held all the way. Can be shield-cancelled from ~f21 (cannot be
stored like Samus's — verify) and turned around from ~f28. Usable in the air.

### Side B — Areadbhar
A slow, wide lance swing (~f20 ground, ~f21 air), tipper ~17%, shaft ~11.5%; the sweetspot becomes
active a frame after the sourspot. Smash input lunges further. In the air Byleth backflips while
moving forward. 11.0.0 gave it big shieldstun multipliers (×1.7 ground, ×2 air).

### Up B — Sword of the Creator
The sword extends as a whip upward-diagonal (~f9 ground, ~f10 air; 11.0.0 sped it up from 11).
- **Tether**: grabs ledges from ~f7; can wall-cling/wall-jump off walls up to 3 times (verify).
- **On an opponent**: Byleth is pulled to them and jumps off them (a footstool-like rebound); against
  an airborne opponent from ~46–50% it becomes an untechable spike.
- Does not cause helplessness after the rebound? (verify; standard tether rules otherwise).

### Down B — Aymr
A long wind-up then an overhead axe slam: ~30% (ground) / ~25% (air), with a weaker outer hit.
Damage-based armor late in the wind-up (around f34–63) on the ground. Breaks a full shield, Special
Zoom on hit. Extremely punishable.

Sources: https://ultimateframedata.com/byleth, https://www.ssbwiki.com/Byleth_(SSBU)

## Notable normals and throws
- Forward smash (Areadbhar): angleable thrust, tip ~19.5% vs shaft ~13%.
- Down smash (Aymr): two-sided, ~23% a side, very high shield damage; among the strongest in the game.
- Down air (Aymr): ~f22, ~19%, the strongest meteor in the game; long landing lag.
- Up air (whip): multi-hit, long vertical reach.
- Neutral air (Failnaught): ~f6, multi-hit, hits both sides.
- Grab is a normal (not tether) grab, ~f6.

## Final Smash
**Progenitor God Kindled**: a trapping hit then a cinematic where Byleth (Sothis-fused form) slashes
through the caught opponents with the Sword of the Creator.

## Version notes
Released 8.0.0. 11.0.0 buffs: up B startup 11 → 9, Areadbhar shieldstun ×1.7/×2, down air shield
damage 6 → 9. Check current files for frame numbers above.

## Verify checklist
1. Each direction shows the right weapon (side moves lance, down moves axe, nair/neutral B bow).
2. Areadbhar tip hit does ~1.5× the shaft hit on f-smash, fair, bair and side B.
3. Failnaught fully charged (~29%) can be absorbed (Ness PSI Magnet) — uncharged can't.
4. Failnaught charge cancels into shield after ~f21.
5. Up B grabs the ledge from a distance; whip can also cling to walls (up to 3 times).
6. Up B on an airborne opponent at ~50% bounces Byleth off and spikes them (untechable).
7. Down B has armor late in its wind-up on the ground; breaks a full shield.
8. Down smash hits both sides and wrecks shields.
9. Down air meteors very hard and has long landing lag.
10. Side B in the air backflips forward; smash-input side B on the ground lunges further.

## Sources
- https://www.ssbwiki.com/Byleth_(SSBU)
- https://ultimateframedata.com/byleth

## Mechanics audit 2026-12
(SSBWiki Byleth (SSBU) page fetched 2026-12-02; Tier 4; statuses checked against our code on 2026-12-02. Ultimate only, Byleth is not in Smash 4.)

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Weapon per input: Sword of the Creator (neutral, tilts, up moves), Areadbhar (side), Aymr (down), Failnaught (neutral air, neutral special) | Ultimate | IMPLEMENTED | each move's own scripts; the props are model-only items (claim ult.master.arrow-hold); sp_master_ftilt, _dsmash, _fsmash, _usmash | H |
| Failnaught: charge, shield cancel before the lock, full charge, turnarounds | Ultimate | IMPLEMENTED | interpreter; claims ult.master.arrow-reach, -arrow-hold; sp_master_nhit, _ncharge, _nfull | H |
| Failnaught full charge as an energy projectile (absorbable, reflectable) and the air push-back | Ultimate | PARTIAL | the arrow article flies and hits; absorb / reflect of it were not recorded | L |
| Aymr: the swing, the blade meeting the floor (SPECIAL_LW_HIT at frame 63), the air version | Ultimate | IMPLEMENTED | `ult_ft_master.c` ult_master_axe_main; claims ult.master.axe-ground, ult.master.axe-air-start; sp_master_dhit, sp_master_ground, sp_master_air | H |
| Aymr: super armour in the grounded start | Ultimate | IMPLEMENTED | PB-ARMOR-U: the generic armour reads his status code's `set_no_reaction_mode_status` (claims ult.armor.*); not recorded | M |
| Areadbhar: tip / shaft damage (x1.5 tip), smash-input lunge | Ultimate | PARTIAL | ground: sp_master_shit (the spear's 7 ticks windowed); air: sp_master_shit_air open to 366 (the jostle depth); the tip boxes ride the weapon bone | H |
| Sword of the Creator: tether to the ledge, catch, pull and the footstool hop, meteor past 50 % | Ultimate | IMPLEMENTED | claims ult.master.sword-catch, -sword-lying, -sword-pull, -sword-overtake; sp_master_uhit, _uhit_n1, _uhit_f1, _hi_far_g; the pull is a fitted table | H |
| Sword of the Creator on a wall (up to three wall jumps) | Ultimate | MISSING | not a wall tether: fired beside a wall it catches the ledge (build-sim sp_master_hook_wall, claim ult.wall.no-wall-tether); the wall contact is SPECIAL_HI_HIT's FLAG_HIT_WALL -> SPECIAL_HI_WALL_JUMP after a catch, which the sim never raises (not recorded) | L |
| Up special cancels all knockback when used in the air | Ultimate | PARTIAL | the status's lua runs; not compared out of hitstun | L |
| Progenitor God Kick (Final Smash) | Ultimate | N/A | Final Smash (PORTING §9.1) | L |

Sources: https://www.ssbwiki.com/Byleth_(SSBU)
