# Hero (Ultimate) — mechanics brief

> **Tier 4** (DESIGN §3): community sources, unverified against the game. Not a claims.toml entry.
> Frame numbers are approximate; exact values come from the game files at port time.
> Engine kind: `brave` (data/fighters.toml; currently "approximate specials: neutral, side and up B (no
> command menu)"). Written 2026-10-04.

## At a glance

Sword midweight (weight ~101) whose every special spends **MP** from a 100-point gauge. Three specials
are charge moves with three spell tiers each; down special opens a **menu of four random spells** out
of 21. Smash attacks can randomly **crit**. For porting, the hard parts are RNG (menu draws, crits,
Whack/Thwack instant KO, Hocus Pocus) — all must come from the sim's seeded RNG so replays hold — the
menu as an in-match UI state with its own input handling, and ~21 distinct spell behaviours, several
of which are timed status buffs.

## Unique systems

**MP gauge** (shown under his portrait).
- Max 100; the match/stock starts full (check: also refilled on respawn).
- Regenerates passively at about 1 MP per second (regen pauses while the command menu is open).
- Hitting with normal attacks or throws gives MP equal to ~0.8 × the hitbox's base damage.
- Each special costs MP by tier/spell. Not enough MP: the animation plays with a "fizzle" (failed
  sound) and no spell, no MP spent (Zap still has a 2% sword hit). Frizz can be charged past what he
  can afford and then fails on release.

**Command Selection (down B)** — the menu.
- Draws 4 distinct spells from a weighted pool of 21 (weights sum to 274; table below).
- Spells he can't afford are pushed to the bottom of the list and fail if picked.
- A spell whose status effect is active (e.g. Oomph, Bounce, Acceleratle) is excluded until shortly
  after it ends.
- Menu stays up to ~480 frames; he can scroll with up/down and confirm with special/attack. Shield or
  jump closes it (and the next opening redraws — the "reroll"). Shield is not available while the menu
  is open.
- Context weights: Zoom ×3 when near a blast line; Metal Slash ×4 when a metal opponent exists.
- Heal: max 2 uses per stock (refreshes on losing a stock).

| Spell | MP | Weight /274 | What it does |
|---|---|---|---|
| Sizz | 8 | 16 | fast fireball, erupts on hit |
| Sizzle | 20 | 20 | big fireball, KOs near ledge ~100% |
| Bang | 9 | 16 | small slow explosive |
| Kaboom | 37 | 20 | fast projectile, big explosion with pull-in first hit; ~85% vertical KO |
| Snooze | 16 | 17 | sleep projectile, passes through projectiles; nearer = longer sleep |
| Flame Slash | 12 | 18 | long fire sword slash, KO ~95% |
| Kacrackle Slash | 11 | 18 | frost slash, freezes |
| Metal Slash | 6 | 7 | instant KO on metal targets, 1% otherwise |
| Hatchet Man | 15 | 18 | slow downward slash with Special Zoom; breaks a full shield (sweetspot) |
| Whack | 10 | 8 | dark projectile, chance of instant KO |
| Thwack | 30 | 12 | large dark field with pull, chance of instant KO, lingers |
| Magic Burst | all | 5 | spends all MP; damage × (0.2 + 0.008·MP) |
| Kamikazee | 1 | 5 | self-destruct (Hero is KO'd), big unblockable hit; Hero invincible during it |
| Psyche Up | 14 | 16 | next melee hit ×1.2 dmg, ×1.2 KB, ×1.65 shield dmg (lasts until it connects) |
| Oomph | 16 | 16 | 10 s: ×1.6 damage dealt, ×1.1 KB, ×1.2 damage taken |
| Acceleratle | 13 | 16 | 10 s: movement ~2–2.5× |
| Kaclang | 6 | 5 | ~5 s metal statue: immune to damage and KB, can't act |
| Bounce | 14 | 16 | 12 s: reflects projectiles (Franklin Badge–like) |
| Heal | 7 | 7 | heals 11%, 2 per stock |
| Zoom | 8 | 15 | flies up off-screen and lands at a random spot on stage, intangible |
| Hocus Pocus | 4 | 3 | one of ~27 random outcomes (giant, invincible, MP refill, poison, sleep, tiny, flower, invisible, another spell at 4 MP…) |

**Whack/Thwack KO chance**: 1% while the target is under 20%, rising to ~100% just under 160%; the
user's own damage adds up to +20 points at 300%. Success KOs instantly on contact; failure flinches
(Thwack ~3%). Both are reflectable, absorbable and shieldable. (The wiki's formula text came through
garbled — take the formula from the game code.)

**Critical hits**: each smash attack has a 1/8 chance to crit: ×2 damage, much more KB, Special Zoom
camera; more shieldstun but not more shield damage.

Sources: https://www.ssbwiki.com/Hero_(SSBU), https://www.ssbwiki.com/Command_Selection,
https://www.ssbwiki.com/Whack

## Specials

### Neutral B — Frizz / Frizzle / Kafrizz
Chargeable fireball; the charge tier picks the spell. Frizz 6 MP (9%, slow small fireball), Frizzle
16 MP (bigger, can split into two hits), Kafrizz 36 MP (huge, ~19% first hit, KOs ~60% near the edge).
Charge can be **stored** (shield/dodge/jump to cancel, like Samus). Projectiles; reflectable/absorbable
(Kafrizz's final hit made reflectable in 5.0.0). Same in the air.

### Side B — Zap / Zapple / Kazap
Chargeable sword-raise calling lightning; **cannot be stored**. Zap 8 MP (short bolt), Zapple 18 MP
(longer, multi-hit), Kazap 42 MP (circle of lightning around him, multi-hit, ~15% damage-based armor
during the swing). The lightning is a projectile but **cannot be reflected or absorbed**. Without MP
the sword still hits for 2%.

### Up B — Woosh / Swoosh / Kaswoosh
Chargeable tornado recovery: tier sets height and damage (Woosh 5 MP, minimal; Swoosh 9 MP; Kaswoosh
18 MP, best height, multi-hit, KO ~148%). Leaves a lingering tornado hitbox that is a projectile
(reflectable). Launches foes the opposite way. Hero ends helpless (special fall). Very fast OoS (~frame
7 at the lowest tier).

### Down B — Command Selection
See above. While the menu is open he still moves/falls normally (it's an overlay, not a freeze) —
verify this; the menu is cancelled if he's hit.

Sources: https://www.ssbwiki.com/Frizz, https://www.ssbwiki.com/Zap, https://ultimateframedata.com/hero

## Notable normals and throws
- Forward tilt: shield bash then slash; the bash has upper-body intangibility around frames 9–11.
- Smash attacks: 1/8 crit (above). F-smash ~18% (crit 36%), u-smash ~16%, d-smash ~13% (fastest).
- Dash attack ~frame 21, strong but very unsafe.
- Down air: meteor on the clean hit (~16%), high landing lag.
- Up throw is his strongest throw; down throw is a low-percent combo starter. Throws give MP too.

## Final Smash
**Gigaslash**: a trapping hit (~7%) that leads to a cinematic with the other Dragon Quest heroes
powering the sword (~33%). 13.0.0 cut its end lag (FAF 31 → 16).

## Version notes
5.0.0 Kafrizz's last hit reflectable, Magic Burst more hitstun; 7.0.0 Kaboom's first hit KB 100 → 40;
8.0.0 Kaboom first hit got a hitstun modifier so the explosion can't be shielded/dodged after it;
13.0.0 Gigaslash end lag. Odds table above is the community's current one; check against the files.

## Verify checklist
1. MP starts at 100, regenerates ~1/s, and rises by ~0.8× damage when a jab/tilt/throw lands.
2. Each charge tier of neutral/side/up B costs the right MP; with too little MP the move fizzles and
   spends nothing (side B still does 2% with the sword).
3. Frizz charge can be stored with shield; Zap's cannot.
4. Kafrizz is reflectable; Zap's lightning is not.
5. Woosh tiers: height grows with charge; Hero is helpless afterwards; the tornado lingers.
6. Command menu shows 4 distinct spells; shield/jump cancels; reopening redraws.
7. Unaffordable spells sit at the bottom and fail; Heal can't be cast a third time in one stock.
8. Active buff (Oomph/Acceleratle/Bounce) doesn't reappear in the menu while it lasts.
9. Oomph: more damage dealt and taken for ~10 s; Psyche Up boosts only the next melee hit.
10. Kaclang: immune to damage and KB, can't act, ~5 s.
11. Whack at a low-percent target almost never KOs; at ~160% it almost always does.
12. Zoom near the blast zone shows up more often; it relocates Hero to the stage.
13. Smash attacks crit about 1 in 8 with ×2 damage and the zoom effect; replay of the same inputs
    reproduces the same crits (seeded RNG).
14. Kamikazee KOs Hero and counts as a KO for the opponent in 1v1.
15. Magic Burst's size/damage scales with MP spent and empties the gauge.

## Sources
- https://www.ssbwiki.com/Hero_(SSBU)
- https://www.ssbwiki.com/Command_Selection
- https://www.ssbwiki.com/Whack
- https://www.ssbwiki.com/Frizz
- https://www.ssbwiki.com/Zap
- https://ultimateframedata.com/hero

## Mechanics audit 2026-12
(SSBWiki Hero (SSBU) page fetched 2026-12-02; Tier 4; statuses checked against our code on 2026-12-02. Ultimate only, Hero is not in Smash 4.)

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| MP gauge: 100 max, full at the start, spell costs, a refused cast without enough MP | Ultimate | IMPLEMENTED | `ult_brave.c` ult_brave_add_sp / set_sp / spawn; claims ult.brave.sp-start, ult.brave.fullburst-sp; sp_brave_sp, sp_brave_ground | H |
| MP regeneration: 1 point every 60 frames, held while the menu or a cast runs | Ultimate | IMPLEMENTED | `ult_brave.c` ult_brave_frame recovery clock; claim ult.brave.sp-clock | M |
| MP gain from hits (0.8x the damage of normals on fighters or shields) | Ultimate | MISSING | nothing calls ult_brave_add_sp on a hit; only the clock and the spell costs move the gauge | H |
| Command Selection: four commands drawn per menu, cursor, flick, re-roll by closing | Ultimate | PARTIAL | the menu statuses run on the interpreter (claims ult.brave.menu-*; sp_brave_m0 .. m18 replay the recorded draws). Outside the recorded ticks `ult_brave_open_menu` draws four distinct commands uniformly: the game's weights (lot_prob), the exclusive pairs (Bang / Kaboom, Sizz / Sizzle, Whack / Thwack) and the late-match Kaclang rule are not applied | H |
| Critical hit on the three smash attacks (1 in 8, stronger boxes) | Ultimate | IMPLEMENTED | `ult_game.c` FighterSpecializer_Brave::lot_critical on the gameplay RNG; claim ult.brave.critical-lot; sp_brave_crit_f, sp_brave_crit_ud. The slow-motion and zoom cut (param_critical) are not modelled | H |
| Frizz / Zap / Woosh charge tiers and their MP costs | Ultimate | IMPLEMENTED | interpreter; sp_brave_ground, sp_brave_sp (the tiers the recordings reach) | H |
| Psych Up: the next melee hit x1.2 damage and knockback | Ultimate | PARTIAL | the cast (Charge) runs and equals the game (sp_brave_m12 .. m14); the buff is the C++ special_lw_active_command, which has no stand-in for it | M |
| Oomph: x1.6 damage, x1.1 knockback dealt, x1.2 damage taken for 12 s | Ultimate | IMPLEMENTED | `ult_brave.c` attack-up clock and multipliers; claims ult.brave.attack-up, ult.brave.attack-up-taken, ult.brave.attack-up-weapons; sp_brave_buffhit, sp_brave_buffwpn | M |
| Acceleratle (speed up 10 s) | Ultimate | IMPLEMENTED | claims ult.brave.speedup-params, ult.brave.speedup-blown; sp_brave_speed | M |
| Bounce: a 12 s reflector (x1.5 damage, x1.4 speed) | Ultimate | PARTIAL | the cast equals the game (sp_brave_m8 .. m15); the 12 s reflect buff is not modelled (no reflector for Hero after the cast) | M |
| Kaclang: metal, immune to damage and knockback, cannot act | Ultimate | IMPLEMENTED | Steel status; claims ult.brave.steel-invincible, ult.brave.steel-jostle; sp_brave_steel, sp_brave_cmd9 | M |
| Snooze: sleep projectile, shorter sleep in the air | Ultimate | IMPLEMENTED | WEAPON_KIND_BRAVE_SLEEP and the victim's DAMAGE_SLEEP; claims ult.brave.sleep, -sleep-victim, -sleep-wake, -sleep-reach; sp_brave_snz, sp_brave_airsnz | M |
| Hocus Pocus: the weighted random effect | Ultimate | IMPLEMENTED | `ult_brave.c` various_draw over lot_prob (claim ult.brave.various-draw, unverified) and the kinds (claims ult.brave.various-*); sp_brave_vk_*. The stage kinds that drop Spycloak are not told apart; the flower item is open | M |
| Kamikazee, Magic Burst, Zoom, Heal, Whack / Thwack, slashes, Sizz / Sizzle, Bang / Kaboom | Ultimate | IMPLEMENTED | the commands' statuses and weapons on the interpreter; claims ult.brave.crash-*, -fullburst*, -zoom-*, -menu-cmd; sp_brave_cmd5 .. 9, sp_brave_crash, sp_brave_fullburst | M |
| Whack / Thwack instant-KO chance by the target's percent (and Hero's own) | Ultimate | MISSING | the Deathball weapon and its boxes run (claim ult.brave.deathball2), but the death draw was not found (status_interpreter.md, "The Deathball's death draw: not found"): the sim never KOs by chance | M |
| Gigaslash (Final Smash) | Ultimate | N/A | Final Smash (PORTING §9.1) | L |

Notes: the wiki puts the critical hit on the forward, up and down smashes (the "side smash" of the brief is the forward smash). Kaclang's late-match exclusion and the
exclusive pairs belong to the menu draw and would land with the weighted draw.

Sources: https://www.ssbwiki.com/Hero_(SSBU)
