# Corrin — mechanics brief

> **Tier 4 (DESIGN §3): unverified, summarised from community wikis.** Claims to check against the
> game files and traces at port time, never facts. Frame numbers are approximate.
> Engine ids: `corrin` (data/fighters.toml); sm4sh kind `kamui`, ultimate kind `kamui`.

Male and female Corrin are costumes of one fighter with identical mechanics (only the model and
voice differ).

## Smash 4 (target 1.1.7)

### Unique systems
Corrin has no meter or stance. The unusual parts are a two-stage neutral special (a shot, then a
bite), a side special that pins Corrin to whatever the spear hits, and a counter that dodges the
hit and then erupts on both sides. Several smashes and aerials turn Corrin's limbs into dragon
parts (spear arm, dragon-fang arms, wings), which shows up as long disjointed reach.

### Specials

#### Neutral — Dragon Fang Shot
A two-stage move, and both stages charge.
1. **Shot:** a dragon-mouth arm fires a water ball that **paralyses** (a freeze, as from an
   electric hit). Holding B charges it, raising damage (~4–11%), knockback, paralysis time and
   range. Releasing fires it.
2. **Bite:** holding on after the shot, or pressing B again, charges and performs a close-range
   bite (~10–17.7% partially charged, ~20% fully charged). The full bite clamps hard. The pages
   suggest a shot that hits an opponent close by leads into the bite automatically. Read the
   exact trigger from the status script.

Notes:
- The bite released just *before* full charge has more knockback than the full one (the same
  quirk as Roy's Flare Blade). This is a data property, so it reproduces for free.
- The shot doesn't cancel non-projectile hitboxes. It is a projectile, so reflectors and
  absorbers should apply (the wiki didn't say; check).

#### Side — Dragon Lunge
A spear lunge that sticks.
- **Ground:** Corrin hops first (no hitbox). Pressing attack or special again thrusts down at an
  angle; otherwise the thrust happens at the hop's end (check). **Air:** the thrust is immediate,
  angled downward. It does ~7% from the ground start, ~8% from the air, and ~15% at the tip.
- **Pinning:** if the tip meets the floor, a wall, other stage geometry or an opponent, the spear
  sticks and Corrin hangs off it. A pinned opponent can't move for up to ~3 s, less if they mash.
- **Options while pinned:**
  - Forward kick (forward, attack or special): ~12%, carries Corrin forward and can stage-spike
    someone below the ledge.
  - Back kick (back): ~12% normally, ~5% against the pinned opponent.
  - Up: a flip-jump forward. Corrin can't act until its peak.
  - Smash 4: no input lets the pin time out and Corrin falls. (Ultimate adds a down-input cancel.)
- **Not helpless.** Usable once per airtime, refreshed by landing or by being hit. A grounded
  use off a ledge counts as that air use.
- Very safe when it pins into a shield. A short hop straight into a floor pin can't be punished.

#### Up — Draconic Ascent
Corrin grows wings and rises with ~6 hits (~4/3% each), angled up to ~45°. Short distance.
Helpless afterwards. KOs around ~140%.

#### Down — Counter Surge
A counter. The counter window is ~f7–24 after 1.1.5 (longer before). When hit, Corrin *evades*
the attack rather than taking it, turns into a dragon, and water geysers erupt on **both sides**,
launching vertically. Damage is 1.2× the countered hit, at least 10% per target hit (1.3× before
1.1.5). Projectiles that trigger it are not destroyed: they keep going. Infamous for low-percent
vertical KOs on high platforms.

### Notable normals and throws
- **Forward smash:** the arm becomes a long spear. It is the longest non-projectile forward smash.
  The tip does ~16% (KO ~108%), closer hits ~11–15%.
- **Up smash:** both arms become upward fangs. The tip does ~15% (KO ~107%) and the reach is narrow.

### Final Smash
**Torrential Roar:** pillars of light around Corrin. If they connect, Corrin turns into a dragon
and a whirlpool traps everyone hit before launching them (~7–13% depending on position).

Sources: https://www.ssbwiki.com/Corrin_(SSB4), https://www.ssbwiki.com/Dragon_Lunge,
https://www.ssbwiki.com/Dragon_Fang_Shot, https://www.ssbwiki.com/Counter_Surge

## Ultimate (target 13.0.x)

### Changes from Smash 4
- **Dragon Fang Shot:** an uncharged or low-charge shot has more lag and paralyses for less time,
  especially at low percent. The fully charged bite has more knockback, so the near-full bite
  quirk is less noticeable.
- **Dragon Lunge:** the kicks travel less far and have much more end lag. **New:** pressing down
  while pinned cancels and drops Corrin (Smash 4 had to wait). Jumping off is safer. Ultimate's
  changed body-push rules reduce its cross-up use.
- **Dragon Ascent** (renamed): rises higher but now stops at the end instead of carrying sideways.
- **Counter Surge:** no strong late hit, much less knockback, and much more end lag after a
  successful counter. The multiplier stays 1.2× with a 10% minimum.
- **Forward smash** reaches full range at once and has better shieldstun. Ground speed is up a bit.

### Final Smash
**Torrential Roar**, the same concept (trap, then launch). Check whether Ultimate made it a
cinematic.

Sources: https://www.ssbwiki.com/Corrin_(SSBU), https://www.ssbwiki.com/Dragon_Lunge

## Verify checklist
- [ ] Dragon Fang Shot uncharged vs fully charged: the shot's damage, range and paralysis time grow.
- [ ] Keep holding B after the shot: the bite follows. Release just before the bite's full charge and compare knockback with a full bite (the near-full one launches further, mostly in Smash 4).
- [ ] Dragon Lunge from the ground hops first. From the air it thrusts at once, angled down.
- [ ] Dragon Lunge into an opponent pins them. Mashing shortens the ~3 s pin. Forward kick, back kick and up flip each work.
- [ ] Dragon Lunge into a wall or the floor pins Corrin there. A short hop straight into a floor pin.
- [ ] Dragon Lunge doesn't make Corrin helpless but can't be used twice in one airtime unless Corrin is hit.
- [ ] (Ultimate) Pressing down while pinned drops Corrin at once. (Smash 4) Only waiting does.
- [ ] Counter Surge: dodges the hit, geysers on both sides, damage 1.2× the hit with a 10% floor. A projectile that triggers it keeps flying.
- [ ] (Smash 4) Counter Surge's KO percent on a high platform is far lower than in Ultimate.
- [ ] Draconic Ascent can be angled ~45° and leaves Corrin helpless.
- [ ] Forward smash tip vs close hit: different damage, and the tip KOs ~108%.
- [ ] Male and female Corrin behave the same.

## Mechanics audit 2026-12
(SSBWiki Corrin (SSB4) and Corrin (SSBU) pages fetched 2026-12-02; Tier 4; statuses checked against our code on 2026-12-02.)

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Dragon Fang Shot charge (speed, life, size, damage, paralysis) | Ultimate | IMPLEMENTED | claims ult.kamui.charge, .shot-reach (verified); sp_kamui_charge, _chargehit, _art | H |
| Dragon Fang Shot bite (pressed again; charges apart from the shot) | Ultimate | PARTIAL | on the interpreter, but no recording isolates the bite or the separate charges | M |
| Dragon Lunge into the floor / wall: hang, kick left / right, jump off, cancel | Ultimate | IMPLEMENTED | claims ult.kamui.lance-floor, .lance-wall; sp_kamui_w44d_*, sp_kamui_w46d_wall_* (incl. _atkf / _atkb / _jump), whole | H |
| Dragon Lunge pinning a fighter (victim held, mash out) | Ultimate | MISSING | the lance's hit on a fighter is not made by the sim (specials_audit_w46d.md) | H |
| Dragon Lunge auto release after ~2 s, jump-off lag 30 (8.0.0) | Ultimate | PARTIAL | the hang times out in the wall scenarios; the jump-off lag is the lua's, recorded for the wall only | L |
| Counter Surge: window 7-26, x1.2 (min 10), water dragon strike | Ultimate | IMPLEMENTED | claims ult.kamui.counter, .counter-dragon; sp_kamui_counter whole, sp_kamui_ctrsmash windowed | H |
| Counter Surge slows the attacker (x9 for 22 frames) | Ultimate | IMPLEMENTED | ult_brave.c slow scheme (claim ult.kamui.counter-slow, fitted) | M |
| Draconic Ascent (angle, intangibility, multi-hit) | Ultimate | IMPLEMENTED | claim ult.kamui.lance-hop; sp_kamui_uphit (multi-hit pick windowed: ult.hit.sweep-weak-pair), sp_kamui_upair windowed | M |
| Forward smash charging hitbox | Ultimate | PARTIAL | not in this audit's recordings; the shield-stun x1.6 that applies to every box is an engine quirk we would record, not reproduce | L |
| Dragon Fang Shot shot / bite | Smash 4 | PARTIAL | his MSC on approximate natives; the ball's paralysis (claim sm4sh.damage.paralyze), part charges (sp_kamui_n_far_c1 .. c3) and the blended bite are compared whole; the dragonhand's own place and its bite box's place left out (sm4sh.kamui.dragonhand-place, bite-flag) | H |
| Dragon Lunge leap and stab | Smash 4 | OK | leap modelled (claim sm4sh.kamui.lunge-leap; sp_kamui_s_leap, _air, _floor pass); the stab hits a tick early (divergence sm4sh.kamui.stab-tick), sp_kamui_s_attack / _stab windowed to 392 | H |
| Dragon Lunge pin, kicks, jump-off | Smash 4 | MISSING | unrecorded; nothing beyond the approximate MSC | H |
| Counter Surge (window 7-24 after 1.1.5, x1.2 min 10 max 50) | Smash 4 | IMPLEMENTED | sm4sh_msc_sys_s4l.c kCounter + the row's limits (claim sm4sh.kamui.counter, verified; sp_kamui_lw_hit to 416); the attacker's creep afterwards is divergence sm4sh.kamui.counter-after | H |
| Limb articles (dragon hand, spear hand, water dragon) | Smash 4 | IMPLEMENTED | claims sm4sh.kamui.limb-articles, .limb-joints, .limb-stop | M |
| Torrential Roar | both | N/A | Final Smash | L |

Sources: https://www.ssbwiki.com/Corrin_(SSB4), https://www.ssbwiki.com/Corrin_(SSBU)
