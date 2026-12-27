# Mythra (Ultimate) — mechanics brief

> **Tier 4** (DESIGN §3): community sources, unverified against the game. Not a claims.toml entry. Frame numbers are approximate; exact values come from the game files at port time. Engine kind: `elight` (data/fighters.toml, `forms_of = "pyra"`). Written 2026-10-04.

Mythra is the second form of the Pyra/Mythra slot. The swap, shared damage and Rex are in
[pyra.md](pyra.md).

## At a glance

Fast and light with weak knockback: weight 92, the fastest initial dash (2.45), dash 2.41, high gravity
(0.137) and fall speed (1.87, fast fall 2.99). The porting problem is **Foresight**: her dodges start
intangibility late, and a hit that lands in the gap before it triggers a Witch Time-like slow on the
attacker. That needs a hook on "hurtbox hit during this dodge's pre-intangible frames".

## Unique systems

### Foresight
- **Trigger**: an attack connects while she is in an early dodge, from frame 2 to the last frame before
  intangibility. That is about f2–6 for spot dodge and forward roll, f2–7 for back roll, and f2–5 for neutral
  and directional air dodges.
- **Effect**: she takes **half the damage and no knockback**. The attacker is **slowed for 36 frames**.
  A Foresight dodge isn't added to the dodge staling queue.
- **Doesn't trigger** on grabs, unblockable attacks or Final Smashes. Diddy's Banana Peel slips her without
  triggering it.
- **Window shrinks with dodge staling**: repeated dodges without a Foresight shorten the window.
- In the air it pushes her **downward**, which hurts her recovery.
- Cost: her dodges are the slowest in the game, so intangibility starts at f6/7/8, not the usual
  f3–4. The rest of the dodge timings stay normal: air dodge intangibility runs f6–21 after 12.0.0, which
  shortened it from 6–24.

Sources: https://www.ssbwiki.com/Foresight · https://www.ssbwiki.com/Mythra_(SSBU)

## Specials

### Neutral B — Lightning Buster
- Chargeable. While she charges, the sword carries a hitbox, a "bustersaw" grind that can combo into
  d-tilt. On release she dashes forward through the target for up to **5 hits** fully charged (about 17% on
  the final hit).
- Hits around f9 uncharged and around **f69** at full charge. She can turn around mid-charge and is briefly
  intangible on release. Transcendent priority.
- 12.0.0: knockback became weight-dependent.

### Side B — Photon Edge
- She blinks forward "at light speed" and slashes up to 6 times, starting about f18.
- It can't be reflected (no projectile). **Helpless if used in the air.** High endlag, unsafe on shield.
- Her main horizontal recovery.

### Up B — Ray of Punishment / Chroma Dust
- A rising slash (about 7%, f10), then **Ray of Punishment**: one beam fired diagonally down (about 2–4.5%).
  The alternative input gives **Chroma Dust**: five beams in a fan (about 2.5% each). The sources don't say
  how the input picks between them. Check in a playtest.
- **She can grab a ledge while rising, even from behind** (Pyra can't).

### Down B — Swap to Pyra
Intangible about f6, otherwise the same as Pyra's ([pyra.md](pyra.md)).

## Notable normals and throws

- **Jab** at about **f2**, her fastest move: 3 hits or a rapid jab. 12.0.0 improved how the hits connect.
- **D-tilt** about f5: tiny knockback even at high %, and true-combos into almost anything (into d-smash
  around 130%).
- **U-smash** about f9, 5 hits (Pyra's has 2). Her fastest out-of-shield option.
- **Nair**: 3 hits plus a landing hit, about f8, covers all around.
- **Dair** about f13: **no meteor** (Pyra's meteors). It launches at about 50°.
- Throws are weak. D-throw (about 7%) combos into aerials and up B at low to mid %; f-throw (about 5.5%) into
  dash attack at low %.

## Final Smash — Sacred Arrow (Mythra)

Rex's rising slash. If it connects, a rain of light beams falls from the sky (up to about 10% per direct hit
plus the multi-hit barrage). It deals the most damage of the two Final Smashes in free-for-all, but Pyra's
Burning Sword launches harder.

## Version notes

- 12.0.0: air dodge intangibility f6–24 → f6–21; jab connects better; Lightning Buster knockback became
  weight-dependent.
- 13.0.1: f-smash knockback growth 65 → 62.

## Verify checklist

1. Spot dodge just as a slow attack lands (dodge frames 2–6): Foresight. Half damage, no knockback, the
   attacker slowed for about 36 frames.
2. Spot dodge early so the hit lands inside intangibility: plain dodge, no Foresight.
3. Grab her during a dodge: no Foresight.
4. Spam spot dodge with no hits, then test again: the window is shorter (staling).
5. Foresight with an air dodge offstage: she drops.
6. Lightning Buster: a charge hitbox on the sword while charging, 5 hits at full charge, and she can reverse
   mid-charge.
7. Photon Edge in the air: helpless at the end. On the ground: up to 6 hits.
8. Up B: the rising slash, then beams downward. Find the Chroma Dust input.
9. Up B toward a ledge while facing away: she still grabs it.
10. D-tilt into d-smash on Mario around 130%.
11. Dair hits sideways at about 50°, no meteor.
12. U-smash has 5 hits.
13. Final Smash as Mythra: Sacred Arrow beams.

## Sources

- https://www.ssbwiki.com/Mythra_(SSBU)
- https://www.ssbwiki.com/Foresight
- https://ultimateframedata.com/mythra

## Mechanics audit 2026-12

(SSBWiki's Mythra (SSBU) and Swap pages fetched; Tier 4 leads; statuses checked against our code on 2026-12-02. Smash 4: N/A. The Final Smash is out of scope, PORTING 9.1.)

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Foresight: a hit in an early dodge deals half damage, no knockback, and slows the attacker (1/10, 36 frames) | Ultimate | IMPLEMENTED | PB-SLOWMO: `ult_slow_dodge.c` ult_elight_foresight_hit (claim ult.elight.foresight); sp_elight_fs_spot4, _spot5, _spot6, _spot4p. Rolls and air dodges run on their rows' params, unrecorded | H |
| Swap to Pyra (no cooldown, intangible from frame 6, keeps drift) | Ultimate | IMPLEMENTED | `ult_players.c` (claims ult.elight.enable-change, ult.elight.swap, -swap-slide); sp_elight_art, sp_elight_w42a_swapdash | H |
| Swap in the air | Ultimate | PARTIAL | gravity speed reset at the status start (divergence ult.elight.air-start) | M |
| Lightning Buster (charge, extra hits, stalls her fall when it hits in the air) | Ultimate | IMPLEMENTED | claims ult.elight.charge-power, -attack-offset; the air hit's fall terms in `ult_damage.c` (SPECIAL_N FLAG_HIT_ATTACK); sp_elight_hold, sp_elight_w42a_chargehit | H |
| Photon Edge (clone per slash, extra slashes on repeated presses, helpless in the air) | Ultimate | IMPLEMENTED | claims ult.elight.bunshin-article, -bunshin-lag, -esword-clone-hand; sp_elight_w42a_chain | H |
| Ray of Punishment (tap: one shot that bursts on the floor) | Ultimate | IMPLEMENTED | claims ult.elight.explosive-shot, -ray-article, -finish-mul; sp_elight_uphit, sp_elight_w42a_airup | H |
| Chroma Dust (held / mashed: five spread shots) | Ultimate | PARTIAL | runs on the interpreter but no recording covers the held variant | M |
| Reflecting or absorbing Explosive Shot | Ultimate | PARTIAL | unrecorded (specials_audit_pyra_mythra_w42a.md) | L |

Notes: divergence ult.elight.photon-edge ("not modelled") is out of date: the clones and their hits are claimed
and verified in sp_elight_w42a_chain. Foresight is the biggest gap for this fighter. Its window (from dodge frame
2 until intangibility starts), the window shrinking with dodge staling, and the downward push in the air are
listed under Foresight at the top of this page.

Sources: https://www.ssbwiki.com/Mythra_(SSBU) · https://www.ssbwiki.com/Swap · https://www.ssbwiki.com/Foresight (cited earlier on this page, not re-fetched in this pass)
