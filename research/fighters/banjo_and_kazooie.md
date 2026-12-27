# Banjo & Kazooie (Ultimate) — mechanics brief

> **Tier 4** (DESIGN §3): community sources, unverified against the game. Not a claims.toml entry.
> Frame numbers are approximate; exact values come from the game files at port time.
> Engine kind: `buddy` (data/fighters.toml; "approximate specials: side, up and down B"). Written
> 2026-10-04.

## At a glance

Heavy-ish (weight ~106) zoner-brawler. One fighter (Banjo carrying Kazooie in his backpack), not a
two-body system. What's unusual for porting: a **per-stock resource** (5 Golden Feathers spent by
Wonderwing), Wonderwing's special intangibility that is built to **lose to grabs**, a neutral special
that becomes a **walking firing stance** (Breegull Blaster), and a down special that drops a real
**item** (the Grenade Egg) anyone can catch and throw.

## Unique systems

**Golden Feathers** (shown above the fighter).
- 5 per stock in a normal match; refilled only when a stock is lost (not on landing, not over time).
- One is spent when Wonderwing's dash actually starts. If the move is interrupted during startup, it
  is aborted and the feather is **not** spent.
- With 0 feathers, side B plays a stumble (grounded) / fumble (airborne) instead.
- Sudden Death: 1 feather. Stamina: count depends on HP at the time (5 at 150+ HP, 4 at 100–149,
  3 at 80–99, 2 at 30–79, 1 at 10–29).

**Grenade Egg item** (down B): the egg is an item; opponents can catch and throw it. Only one may
exist at a time.

Sources: https://www.ssbwiki.com/Banjo_%26_Kazooie_(SSBU), https://www.ssbwiki.com/Wonderwing

## Specials

### Neutral B — Egg Firing / Breegull Blaster
- **Tap**: Kazooie spits a blue egg that arcs under gravity (Mario-fireball-like) and breaks after
  travelling roughly half of FD.
- **Hold**: around frame 20 the move turns into **Breegull Blaster** — Banjo holds Kazooie like a gun
  and fires small straight eggs while being able to walk forward and backward. Weak per egg but
  close-range eggs juggle (a "ladder"). Ending lag can be cut short by community technique (the "KFC"
  cancel) — check what input the game actually allows when porting.
- In the air: only the tap egg (verify).

### Side B — Wonderwing
- Kazooie wraps the duo in golden feathers and they dash forward. Spends a Golden Feather (see above).
- Hitbox ~22% clean, ~16% late; KOs near the ledge around 60% clean.
- Special invincibility roughly frames 18–53: immune to attacks and projectiles, **but** it has a
  dedicated front hurtbox that loses to grabs (a grab trade wins against it; damage on a grab ×0.25).
- Unsafe on shield and on whiff; stopping on shield leaves them vulnerable.
- Horizontal recovery: does not put them into helpless fall in the air (verify how many aerial uses
  per airtime).

### Up B — Shock Spring Jump
- Places a Shock Spring pad under them and launches upward; height varies (community: hold for
  more — verify charge vs fixed). Does **not** cause helplessness, so they can still attack/air dodge.
- In the air the pad is dropped and falls as a small projectile hitbox that can hit opponents below
  (edgeguarding/gimping).

### Down B — Rear Egg
- Kazooie lays a Grenade Egg behind them; it bounces erratically and explodes on a fixed timer of
  ~2 seconds (or on contact — verify). One egg at a time: a second press does nothing until it has
  exploded. It's an item, so opponents can catch it and use it against them.

Sources: https://www.ssbwiki.com/Banjo_%26_Kazooie_(SSBU), https://ultimateframedata.com/banjo_and_kazooie

## Notable normals and throws
- Forward tilt (Beak Bayonet): disjointed angled thrust; ~9% sweetspot.
- Down tilt (Beak Barge): low semi-spike, long active (~10 frames), good on ledge-hanging opponents.
- Down air (Beak Buster): stall then fall meteor; landing hit; ~27 frames landing lag.
- Forward air: ~frame 15, ~15%, strong.
- Back throw: ~11% and hits bystanders; their main KO throw (~105% near the edge).
- Down throw: **buries** the opponent, leading to up tilt / up smash at high percent.

## Final Smash
**The Mighty Jinjonator**: a statue lands with a trapping hit (~10%), then a cutscene of the
Jinjonator ramming one caught opponent (~54% total). Only one opponent enters the cutscene.

## Version notes
12.0.0: up tilt KBG 114 → 119, forward smash KBG 94 → 97. Earlier patches mostly QoL; check the
current files for Wonderwing's frame windows.

## Verify checklist
1. Five feathers shown at the start of a stock; each Wonderwing that starts its dash removes one.
2. Getting hit during Wonderwing's startup aborts it and keeps the feather.
3. With 0 feathers, side B stumbles (ground) / fumbles (air) and has no hitbox.
4. Losing a stock refills to 5; landing or waiting does not.
5. Wonderwing passes through attacks and projectiles in its active window, but a grab beats it.
6. Hitting a shield with Wonderwing leaves them punishable.
7. Holding B turns the egg into Breegull Blaster; they can walk both ways while firing.
8. Tap egg arcs and breaks after about half of FD.
9. Up B doesn't leave them helpless; the airborne pad falls and hits someone below.
10. Only one Grenade Egg at a time; it explodes after ~2 s; an opponent can catch and throw it.
11. Down throw buries; back throw hits bystanders.
12. Down air stalls then drops, meteors, and has a landing hitbox.

## Sources
- https://www.ssbwiki.com/Banjo_%26_Kazooie_(SSBU)
- https://www.ssbwiki.com/Wonderwing
- https://ultimateframedata.com/banjo_and_kazooie

## Mechanics audit 2026-12
(SSBWiki Banjo & Kazooie (SSBU) page fetched 2026-12-02; Tier 4; statuses checked against our code on 2026-12-02. Ultimate only, Banjo & Kazooie are not in Smash 4.)

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Wonderwing: intangible dash from frame 18, beats nearly everything | Ultimate | IMPLEMENTED | interpreter (SPECIAL_S statuses); claims ult.buddy.beakbomb-hit, ult.buddy.beak-air-gravity; sp_buddy_beakhit, sp_buddy_beak_edge, sp_buddy_airhold_art | H |
| Golden Feathers: 5 per stock, a use costs one only once the hitbox starts, refilled on KO | Ultimate | PARTIAL | the counter is instance int 0xBE (FIGHTER_BUDDY_INSTANCE_WORK_ID_INT_SPECIAL_S_REMAIN), set to a guessed 3 in `ult_game.c` fighter_init (claim ult.buddy.beakbomb-remain, unverified); the wiki says 5; fighter_init runs at the match start only, so the count is not refilled on rebirth | H |
| Wonderwing with no feathers left: the failure stumble / fumble | Ultimate | PARTIAL | the lua's failure branch runs when the counter reads 0; not recorded, and reached after 3 uses instead of 5 | M |
| Wonderwing grabbed: the grabber takes 0.25x damage | Ultimate | MISSING | no such rule found in our code | L |
| Breegull Blaster: hold for repeated shots, walk / jump / turn with Kazooie out, no dash | Ultimate | IMPLEMENTED | the SPECIAL_N_SHOOT statuses on the interpreter; claim ult.buddy.bakyun (missile_num cap 3 via n_art_active_num); sp_buddy_egghit, sp_buddy_blaster (to 417: the second egg's floor contact is open, claim ult.buddy.egg-bound-kind) | H |
| Breegull Blaster damage falloff (2.4 / 1.6 / 0.8 % by shot count, recovers after a pause) | Ultimate | MISSING | param_bullet bakyun_power_down_*_num exist in the data, nothing in our code reads them | M |
| Egg Firing (tap) and Egg Throw in the air | Ultimate | IMPLEMENTED | claims ult.buddy.egg-flight, ult.buddy.bakyun; sp_buddy_art, sp_buddy_egg_away; the egg's random spin (divergence ult.buddy.egg-spin-draw) | H |
| Rear Egg / Grenade Egg: laid behind, bounces, fuse, explodes on contact | Ultimate | IMPLEMENTED | claim ult.buddy.bomb-bound; sp_buddy_art; the launch angle is the game's RNG, ours draws its own (divergence ult.buddy.bomb) | H |
| Grenade Egg: one at a time (a second press makes Kazooie shake her head) | Ultimate | IMPLEMENTED | the lua asks ArticleModule::is_generatable, which answers from the live articles (`ult_lua_nat.c` n_art_is_generatable); no recording presses twice | M |
| Grenade Egg as an item others can pick up, throw or pocket | Ultimate | MISSING | the egg is an article; item pickup by other fighters is not modelled | L |
| Shock Spring Jump: charged height, keeps double jumps, the pad as a falling projectile | Ultimate | PARTIAL | interpreter; the first main of the up special differs (divergence ult.buddy.hi-first-main); sp_buddy_air compares only to 369 | M |
| The Mighty Jinjonator (Final Smash) | Ultimate | N/A | Final Smash (PORTING §9.1) | L |

Notes: our code and claims call the side special's counter "Beakbomb" (the internal name); it is Wonderwing in the English release.

Sources: https://www.ssbwiki.com/Banjo_%26_Kazooie_(SSBU)
