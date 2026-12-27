# Incineroar (Ultimate) — mechanics brief

> **Tier 4** (DESIGN §3): community sources, unverified against the game. Not a claims.toml entry. Frame numbers are approximate; exact values come from the game files at port time. Engine kind: `gaogaen` (data/fighters.toml). Written 2026-10-04.

## At a glance

Slow super-heavyweight grappler with huge throws. Unusual for porting: **Revenge**, a counter that
doesn't hit back so much as *stores* a multiplier for the next connecting attack; **Alolan Whip**, a
command grab with a timed follow-up input and wrestling ropes; and **Cross Chop**, an up special that
isn't helpless unless it lands. Darkest Lariat carries partial intangibility and transcendent priority.

## Unique systems

### Revenge buff (stored multiplier)
- Set by countering with down B (below). The first counter gives `1.5 + 0.075 × d` (d = the absorbed
  hit's damage), capped at **3.0×** (reached at 20%). Minimum 1.5×.
- Further counters while buffed stack: `m + (0.5 + 0.075 × d) × (1 − 0.25 × (m − 1))` — several small
  counters beat one big one. Before 8.0.0 the constants were weaker (1.25 minimum, 0.25 terms).
- What it multiplies: the wiki's Revenge page says the stored multiplier boosts the attack and that each
  attack class then gets an extra knockback multiplier that scales from 1× toward a cap as the buff nears
  3×: tilts/aerials up to 1.15×, smashes 1.2×, throws 1.1×. The Incineroar page says a maxed smash deals
  ~70%, i.e. damage is boosted too. **Treat "damage × m, plus the class knockback multiplier" as the
  working reading and check it against param/ACMD.**
- Hitting a **shield** with a buffed attack only applies ~0.2× of the boost (more shield damage/hitlag)
  and does **not** consume it.
- Lasts up to **60 s**. Whiffed attacks shave 2–5 s each (by attack type). Lost entirely when Incineroar
  takes 36% cumulative damage, is thrown (normal throws and special-move throws, except an opposing
  Incineroar's Alolan Whip), or lands a boosted hit (consumed).
- Edge cases from the wiki: an incomplete jab (only the first hit) consumes it; the failed Alolan Whip
  collision does not.
- Visual: Incineroar glows/flames while buffed (cosmetic).

Sources: https://www.ssbwiki.com/Revenge , https://www.ssbwiki.com/Incineroar_(SSBU)

## Specials

### Neutral B — Darkest Lariat
- Spinning multi-hit lariat. Fast startup. Each hit launches (they don't link) and gets weaker:
  ~17% clean first hit down to ~8% on hits 7–8. Clean early hit KOs ~108% at the ledge.
- Intangibility: whole body frames ~5–6, head and arms frame 7, arms only frames ~8–57. The arms'
  hitbox has **transcendent priority** (doesn't clank) — it plows through attacks and weak projectiles.
- Holding left/right drifts slowly; in the air it slows his descent.
### Side B — Alolan Whip
- Command grab: short lunge (startup frame ~16 since 8.0.0, FAF 58). On grab, ropes appear behind the
  victim and they're thrown into them; they rebound back toward Incineroar.
- **Timed input (press B/A again):**
  - pressed just as the victim reaches him → **Lariat** (~20%, horizontal, KOs ~72% at the ledge);
  - pressed any time after the rebound starts but before contact window → **Back Body Drop** (~12%, vertical);
  - too late / no press → the victim **collides** with his head, 4% to both, weak knockback.
- Heavy armor during the throw (withstands ~11.99%).
- Not helpless: usable off stage to extend recovery; the collision version off stage is a known gimp.
- 7.0.0 changed the collateral knockback when the lariat hits bystanders.
- Hits Revenge: the lariat is one of the moves that benefits most.
### Up B — Cross Chop
- Fixed-angle leap up in flames (multi-hit rising set-knockback hits), then a diagonal dive forward with
  a cross chop. Direction can be reversed right after starting.
- Damage-based armor around frames ~4–15.
- Landing while the dive hitbox is active creates an **explosion** (close ~10.8%, far ~5.5%).
- **Not helpless** unless it lands on nothing (i.e. Incineroar can act after the move ends in the air);
  but the fixed descent makes it a self-destruct if started below and away from the ledge.
- Descent body hitbox has very high base knockback (sacrificial gimp at 0%), KOs ~75% at the ledge.
- 2.0.0: more travel distance; 13.0.0: chop 13%, close explosion 10.8%.
### Down B — Revenge
- Counter stance, window frames ~3–27. When hit he takes ×0.4 damage, flames burst (~2.4%, set
  knockback; the burst is intangible frames ~1–19) and the buff (above) is stored.
- "Impact Revenge": being hit by an aerial exactly on frame 3 lets momentum carry into a combo (wiki).

Sources: https://www.ssbwiki.com/Incineroar_(SSBU) , https://www.ssbwiki.com/Alolan_Whip , https://www.ssbwiki.com/Cross_Chop

## Notable normals and throws
- Jab: three hits (2.5 / 2.8 / 6.7%), not a rapid jab.
- Forward smash: enzuigiri, frame ~16; **foot sweetspot 20%** KOs ~39% at the ledge (the leg sourspot
  takes priority where they overlap).
- Up smash: frame ~13, arms/hands intangible during active frames (~13–18).
- Down smash: a hopping body splash — he leaves the ground (dodges low hits).
- Throws are among the game's strongest: forward throw is a giant swing (hits bystanders, KOs ~103%);
  back throw German suplex KOs ~90% at the ledge; up throw KOs ~139%; down throw chokeslam is the combo
  throw. Throws also take Revenge's 1.1× throw knockback.
- Taunt: the side taunt is the "flex" (cosmetic).

## Final Smash
**Max Malicious Moonsault**: lunging grab; the first fighter caught goes into a wrestling-ring cinematic
(several hits, ~30% total), KOs from very low percent.

## Version notes
- 2.0.0: Cross Chop distance up.
- 7.0.0: Alolan Whip bystander knockback adjusted.
- 8.0.0: new Revenge formula; Alolan Whip startup 18 → 16; up smash knockback up; forward throw up.
- 13.0.0: Cross Chop damage up.

## Verify checklist
1. Counter a 10% hit: ×0.4 damage taken, flame burst, buff = 2.25×.
2. Counter a 20%+ hit: buff caps at 3×; counter three small hits and compare to one big one.
3. The buff isn't spent on shield; it is spent on the first clean hit.
4. Whiff attacks repeatedly: the buff shortens and eventually disappears; being thrown removes it.
5. Darkest Lariat beats a jab/projectile head-on (intangible arms, no clank); hits get weaker each spin.
6. Darkest Lariat drifts with the stick and slows his fall in the air.
7. Alolan Whip: early press = lariat (horizontal), later press = back body drop (vertical), no press =
   head collision with 4% to both.
8. Alolan Whip off stage doesn't leave him helpless.
9. Cross Chop: armor early; landing during the dive makes an explosion; check exactly when it leaves him
   helpless (the wiki's wording is ambiguous: "not helpless unless it lands during its descent and
   touches no solid ground").
10. Cross Chop started from below the ledge plane misses the ledge (fixed angle).
11. Forward smash foot vs leg: 20% vs 16%.
12. Forward throw's swing hits bystanders.

## Sources
- https://www.ssbwiki.com/Incineroar_(SSBU)
- https://www.ssbwiki.com/Revenge
- https://ultimateframedata.com/incineroar

## Mechanics audit 2026-12
(SSBWiki Incineroar (SSBU) page fetched 2026-12-02; Tier 4; statuses checked against our code on 2026-12-02. Ultimate only.)

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Revenge counter: 0.4 of the hit taken, no reaction, the flame burst | Ultimate | IMPLEMENTED | `ult_damage.c` revenge_hit; `ult_lua_nat.c` n_no_reaction_mode / n_dmg_mul_2nd; claim ult.gaogaen.revenge; sp_gaogaen_counter, _ctr_ftilt | H |
| Revenge buff: next-hit multiplier stacking with the damage countered (up to 3x), its timer, its loss on throw, consumed only on a connecting hit | Ultimate | MISSING | the revenge rate (param `special_lw_revenge_rate_*`) is not read and no attack power multiplier is applied (claim ult.gaogaen.revenge notes) | H |
| Revenge glow and Special Zoom on a buffed hit | Ultimate | MISSING | the buff is missing (the belt fire mesh only is listed in `ult_model.c`) | L |
| Alolan Whip catch, ropes, rebound | Ultimate | IMPLEMENTED | claims ult.gaogaen.rope-flow, -rope-node, -rope-failure, -whip-catch-model; sp_gaogaen_whip_rope to 431 | H |
| Alolan Whip lariat / back body drop / failure by input timing | Ultimate | PARTIAL | the holder's choice equals the game's (claims ult.gaogaen.lariat-rate, -lariat-log verified), but the held fighter's swing is fitted (ult.gaogaen.rope-swing, -follow-*) | H |
| Alolan Whip armour (absorbs up to ~12%) | Ultimate | IMPLEMENTED | PB-ARMOR-U: the scripts' DAMAGE_POWER 11.99 (claims ult.armor.*); not recorded | M |
| Cross Chop: rise, armour, dive, landing explosion, no helplessness | Ultimate | PARTIAL | the flight and the landing run (claims ult.gaogaen.uphit-gravity, -crosschop-land); the start's DAMAGE_POWER 11.99 armour is in since PB-ARMOR-U (claims ult.armor.*, not recorded) | M |
| Darkest Lariat: early intangibility, arm intangibility, slow drift | Ultimate | IMPLEMENTED | the script's HIT_NODE / WHOLE_HIT go through `ult_hit.c` (ULT_SOP_HURTBOX); sp_gaogaen_hit, _lariat_air whole. No trace hits Incineroar inside the window | H |
| Taunt / pose crowd cheers | Ultimate | N/A | presentation (crowd audio) | L |
| Max Malicious Moonsault | Ultimate | N/A | Final Smash | L |

Sources: https://www.ssbwiki.com/Incineroar_(SSBU)
