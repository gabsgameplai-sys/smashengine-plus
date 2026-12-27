# Shulk — mechanics brief

> **Tier 4 (DESIGN §3): unverified, summarised from community wikis.** Claims to check against the
> game files and traces at port time, never facts. Frame numbers are approximate.
> Engine ids: `shulk` (data/fighters.toml); sm4sh kind `shulk`, ultimate kind `shulk`.

## Smash 4 (target 1.1.7)

### Unique systems

**Monado Arts** (on neutral special). Five Arts, each a set of stat multipliers applied to Shulk
for a while. Only one Art at a time; none is active by default.

- Selecting: each neutral-special press advances the displayed Art (Jump → Speed → Shield →
  Buster → Smash → back round). The shown Art is activated after a short pause with no further
  press; holding the button instead cancels the current Art. Exact timing of the "commit" is a
  port-time question (read it from the status script).
- Activation plays a short pose with ~14 frames of intangibility.
- Duration ~16 s each. After an Art ends (expires or is cancelled) all Arts go on a cooldown of
  ~10 s, shown by the Monado's glow; the wiki doesn't say whether early cancel shortens it.
- Activation (and cancel) can interrupt aerial landing lag and non-tumble hitstun. Using it in
  landing lag cuts the lag to ~5 frames ("MALLC"), the core of his advanced play. A buffered
  deactivation could also keep dash momentum (SSB4 only; removed in Ultimate).
- Arts stay active through Chain Attack and scale it.

Multipliers (SSB4), all ~:

| Art | Buffs | Debuffs |
|---|---|---|
| Jump | jump height ×2, air speed ×1.5, Air Slash height ×1.3 | damage taken ×1.22, gravity ×1.3, fall/fast-fall ×1.22 |
| Speed | walk/run/initial dash ×1.7, air speed ×1.3, traction ×1.5 | damage dealt ×0.8, jump height ×0.77 |
| Shield | damage taken ×0.67, knockback taken ×0.78, shield HP/regen ×1.5 | jump/air speed/movement ×0.6, damage dealt ×0.7 |
| Buster | damage dealt ×1.4 | damage taken ×1.13, knockback dealt ×0.68 |
| Smash | knockback dealt ×1.18 | damage dealt ×0.5, knockback taken ×1.07 |

In SSB4 the damage multiplier also feeds the knockback formula (damage dealt goes into knockback),
which is why Speed and Buster lose KO power beyond their listed knockback factor. Ultimate dropped
that (see below). Check which damage number (pre- or post-multiplier) knockback uses.

### Specials

#### Neutral — Monado Arts
See above. Customs (Decisive: ~21 s, stronger, can't cancel; Hyper: ~5 s, stronger both ways,
~15 s cooldown) are out of scope unless customs are ever supported.

#### Side — Back Slash
Leaping overhead slash forward. ~10–16% depending on where it hits; hitting the opponent's
**back** deals more (backside sweetspot, so the hitbox must know the victim's facing). Startup
~f22 since 1.1.0 (was ~f31). Cannot grab a ledge once started, so it is a suicide risk offstage.

#### Up — Air Slash
Two-part rising slash: first hit ~6% carries Shulk up; pressing special again during it adds a
second slash (~5.5%) with more height and high knockback growth. Jump Art raises its height
(×1.3). Ends helpless. Ledge snapping is late, so edge recoveries can fail without spacing.

#### Down — Vision
Counter. Successful counter deals ×1.3 the countered damage (minimum ~10%). Default counter-attack
is a slow, long-range dash slash forward; holding forward during the counter gives a fast dash that
passes through and hits backward with more knockback growth. Counter window is long when fresh and
**shrinks with repeated use**, recovering over time (a per-fighter decay state to track).

### Notable normals and throws
- Most normals use the Monado's blade: long disjointed range, slow frames. Jab ~f5, 3 hits.
- Forward smash is a two-hit beam stab (third-longest non-projectile fsmash).
- Forward air is his only auto-cancelling aerial; other aerials have heavy landing lag (hence
  MALLC). Back air has a sweetspot at the blade (~12.5%).
- Buster turns up/down throw into strong 0% combos; balance tests should use Buster.

### Final Smash
**Chain Attack**: short-range flash in front; on hit, Dunban and Riki (and Shulk) perform a
multi-hit cinematic (~3% + ~2%×11 + ~12% finisher). Scaled by the active Art; if the Art expires
during the cutscene the rest uses base stats.

Sources: https://www.ssbwiki.com/Shulk_(SSB4), https://www.ssbwiki.com/Monado_Arts

## Ultimate (target 13.0.x)

### Changes from Smash 4
- **Input**: tapping special still cycles; holding special opens an Art wheel where a stick
  direction picks any Art directly (also usable in hitstun). There is also a reverse cycle and a
  way to switch the Art off (wiki: three quick presses — verify).
- **Per-Art duration / cooldown** replaces the flat 16 s/10 s: Jump 6 s/18 s, Speed 8 s/16 s,
  Shield up to 6 s (shortened by damage taken)/18 s, Buster 10 s/14 s, Smash 8 s/16 s.
- **Multipliers** (~): Jump: jump ×2, air speed ×1.7, Air Slash height ×1.5, gravity ×1.4,
  fall ×1.4, damage taken ×1.3. Speed: ground speeds ×2, dash attack travel ×1.5, air speed ×1.4,
  traction ×2, gravity ×1.2, damage dealt ×0.7, jump ×0.7. Shield: damage taken ×0.5, knockback
  taken ×0.6 (0.5 before 9.0.0), shield HP ×2, movement ×0.6, damage dealt ×0.5, knockback dealt
  ×0.8. Buster: damage dealt ×1.4, damage taken ×1.3, knockback dealt ×0.65. Smash: knockback
  dealt ×1.25, damage dealt ×0.3, knockback taken ×1.2.
- Art damage multipliers no longer enter the knockback formula (Smash Art kills earlier, Speed
  keeps knockback).
- Back Slash snaps ledges after ~f49 and its distance can be adjusted mid-move.
- Air Slash: first hit grabs ledge much earlier (~f21/f31 vs ~f41); second hit comes out faster.
- Vision: bigger hitboxes, less endlag; aerial version intangible from ~f1 (extended to ~f1–40 in
  8.0.0); knockback scaling buffed in 9.0.0; window still decays with use.
- Jab weaker overall (~12.3% → ~8.5%) but connects better; dash attack ~f12 (was ~f15); back air
  lost its body hitbox.
- 2.0.0 fixed an "infinite Monado Arts" glitch; 9.0.0 up smash hit 1 got a hitstun modifier.

### Final Smash
**Chain Attack** again, with Dunban, Riki and Fiora; still short range and scaled by the active Art.

Sources: https://www.ssbwiki.com/Shulk_(SSBU), https://www.ssbwiki.com/Monado_Arts

## Verify checklist
- [ ] Tap special repeatedly: the Art display cycles in order Jump→Speed→Shield→Buster→Smash and the
      last shown one activates after the pause (both games).
- [ ] (Ultimate) Hold special + stick direction picks an Art from the wheel without cycling.
- [ ] Each Art lasts the right time and the cooldown blocks reactivation (SSB4 16 s/~10 s; Smash 4: the length recorded, the cooldown's block not;
      Ultimate per-Art, e.g. Buster 10 s/14 s); time it with the frame counter.
- [ ] (Ultimate) Shield Art ends early when Shulk takes damage.
- [ ] Jump Art: full hop clearly about twice normal; Air Slash goes higher.
- [ ] Speed Art: run speed visibly faster; damage of the same jab is ×0.8 (SSB4) / ×0.7 (Ult).
- [ ] Buster vs no Art: same move deals ×1.4 damage; check knockback distance difference per game.
- [ ] Activate an Art during aerial landing lag: lag cut short (MALLC) and pose intangible.
- [ ] Activate an Art while in weak (non-tumble) hitstun: it cancels.
- [ ] Back Slash from behind an opponent deals more than from the front; can't grab ledge (SSB4).
- [ ] Air Slash second press gives the second hit and extra height; helpless afterwards.
- [ ] Vision: counter a hit for ×1.3; hold forward for the dash version; spam it and the window
      shortens.
- [ ] Chain Attack damage differs with Buster vs Smash Art active.

## Mechanics audit 2026-12
SSBWiki read (Monado Arts, Shulk (SSBU)), Tier 4; statuses checked against our code on 2026-12-02.

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Art choice: each press moves to the next art | Smash 4 | IMPLEMENTED | PB-W-S4-BODYCOL `sm4sh_monado.c`: no status on the press, the art 46 frames after the last, status 0x152's pose (claim sm4sh.shulk.art-choice); meter_shulk_art1 .. 5 | H |
| Art multipliers (movement, damage, knockback) | Smash 4 | IMPLEMENTED | vl group 12 by column (claim sm4sh.shulk.art-factors: the recorded ones Tier 3, walk / double jump / fast fall / knockback taken Tier 4); meter_shulk_art1 .. 5 | H |
| Art duration (~15 s) and shared cooldown (~10 s) | Smash 4 | PARTIAL | 960 frames recorded and simulated, the 600-frame cooldown counts but blocks nothing (one press in it made Jump; claim sm4sh.shulk.art-time, div sm4sh.shulk.art-open); meter_shulk_speed_len | H |
| Vision counter | Smash 4 | MISSING | the Smash 4 counter rules cover Marth, Lucina, Roy and Little Mac only (sm4sh_msc_sys_s4l.c); nothing turns a hit on Vision into the counter | H |
| Vision window shrinks with repeated use | Smash 4 | MISSING | no counter at all | M |
| Back Slash bonus on the target's back | Smash 4 | MISSING | no rear-hit rule | M |
| Air Slash follow-up on a second press | Smash 4 | PARTIAL | approximate MSC; not traced | M |
| Art wheel: hold B, stick picks | Ultimate | IMPLEMENTED | ult_shulk.c (ult_shulk_frame, wheel sectors); claims ult.shulk.art-wheel, ult.shulk.menu-held-status, ult.shulk.menu-air; sp_shulk_artsel_* | H |
| Repeated taps cycle through the arts; triple press cancels | Ultimate | MISSING | a tap always activates Jump (ult_shulk_entered: no pick -> ART_JUMP); no cycle position or cancel is kept | H |
| Movement multipliers (Jump, Speed, Shield) | Ultimate | IMPLEMENTED | ult_shulk.c ult_shulk_art_mul; claims ult.shulk.art-params, -jump-art-hops, -shield-air-accel, -art-air-accel, -art-launch-gravity, -jump-art-fall-cap | H |
| Damage and knockback taken under an art | Ultimate | IMPLEMENTED | ult_shulk_taken_mul / ult_shulk_blown_mul in ult_damage.c; claim ult.shulk.art-damage (verified for the taken side) | H |
| Damage and knockback dealt under an art | Ultimate | PARTIAL | ult_shulk_power reads the params by name; not traced (claim ult.shulk.art-damage) | H |
| Art durations | Ultimate | IMPLEMENTED | ult_shulk_entered sets active_time_* x 60, ult_shulk_tick counts down outside hit stop; Jump traced (ult.shulk.jump-art-time), the others read from params | H |
| Per-art cooldown after an art ends | Ultimate | MISSING | unavailable_time_* is never read: an art can be picked again at once | M |
| Shield art's duration shrinks when hit | Ultimate | MISSING | ult_shulk_tick only counts time | L |
| Activation pose intangible, cancels landing lag | Ultimate | PARTIAL | SPECIAL_N_ACTION runs intangible (divergence ult.shulk.monado-menu); the landing-lag cancel is not recorded | L |
| Vision counter (1.3x, minimum) | Ultimate | IMPLEMENTED | ult_hit.c counter shield, ult_damage.c 0x1E6 path; claim ult.shulk.vision-counter; sp_shulk_vision_hit_b / _c | H |
| Vision window shrinks with repeated use, recovers over time | Ultimate | PARTIAL | the shield time is the lua's instance float, which the interpreter keeps; never recorded with repeated use | M |
| Vision's forward-held dash strike | Ultimate | PARTIAL | lua runs it; no recording | L |
| Back Slash bonus on the target's back | Ultimate | MISSING | the damage log's back_slash key always reads false (ult_lua_nat.c n_sv_damage_log_value); no rear-hit rule. sp_shulk_back_hit hits from the front | M |
| Air Slash and its follow-up | Ultimate | PARTIAL | sp_shulk_air windowed to 556 (the rise's first step), out of a dash the take-off is a record late (divergence ult.shulk.vault-open) | M |
| Final Smash | both | N/A | out of scope (docs/PORTING.md §9.1) | L |

Notes:
- data/fighters.toml's Ultimate comment ("no Monado arts") is out of date: the arts run through ult_shulk.c.
- Leads from the wiki, not facts: Ultimate durations Jump 6 / Speed 8 / Shield 6 / Buster 10 / Smash 8 s, cooldowns 18 / 16 / 18 / 14 / 16 s, a KO clears them; Smash 4 15 s each and one 10 s cooldown.

Sources: https://www.ssbwiki.com/Monado_Arts, https://www.ssbwiki.com/Shulk_(SSBU)
