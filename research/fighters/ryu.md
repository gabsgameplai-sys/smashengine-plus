# Ryu — mechanics brief

> **Tier 4 (DESIGN §3): unverified, summarised from community wikis.** Claims to check against the
> game files and traces at port time, never facts. Frame numbers are approximate.
> Engine ids: `ryu` (data/fighters.toml); sm4sh kind `ryu`, ultimate kind `ryu`.

Ryu is a port of a Street Fighter character, and three of his systems exist nowhere else in Smash 4:
attacks that change with how long the button is held, command inputs, and cancels. The engine marks
him `broken` in both games because his jab and tilts use his own light/strong motion kinds, which
aren't simulated, so he has no normals. That system comes first below.

## Smash 4 (target 1.1.7)

### Unique systems

**Light vs strong (tap vs hold) normals.** For the jab and the three tilts, a short press gives
the *light* version (fast, weak, combos into itself) and holding the attack button gives the
*strong* version (slower, harder-hitting, sometimes a different animation). In the game data the
move begins as one status and branches to the light or strong motion depending on whether the
button is still held a few frames in. **No page we read gives the threshold frame count.** Read
it from Ryu's status script (MSC in Smash 4, lua2cpp in Ultimate) at port time and record it as a
claim. The two halves are two separate motions (the motion-kind table has a light and a strong
entry for each), and they stale independently, so a light tilt doesn't weaken the strong one.

| Move | Tapped (light) | Held (strong) |
|---|---|---|
| Jab | quick multi-punch string, first hit ~f2–3 | single heavier strike (the wiki calls it a spinning hook kick; check against the animation) |
| Forward tilt | side kick, ~f8–11, foot intangible ~f6–11 | Collarbone Breaker: 2 hits ~f13 / ~f15–16, very high shield damage |
| Up tilt | elbow, ~f3–6, low damage, combos into itself | uppercut, upper body intangible ~f4–10 |
| Down tilt | low ankle kick, the classic cancel starter | heavier ankle kick, cancellable on hit |

Smash attacks, aerials, dash attack and throws do not have the split in Smash 4.

**Command inputs.** Each special has a plain version (stick direction + B, like anyone else) and a
stronger "command" version from a Street Fighter stick motion finished with the special button.
The direction is relative to the way Ryu faces:

| Special | Motion | Effect vs plain |
|---|---|---|
| Hadoken | ↓↘→ (quarter circle forward) | ~1.25× damage, faster projectile |
| Shakunetsu Hadoken | ←↙↓↘→ (half circle forward) | multi-hit flame fireball; motion only, no plain version |
| Tatsumaki Senpukyaku | ↓↙← (quarter circle back) | ~1.16× damage |
| Shoryuken | →↓↘ (dragon punch) | ~1.2× damage, more knockback, intangible ~f1–6 (plain ~f3–5), roughly half the landing lag. Players call this "True Shoryuken" |

Input leniency (how many frames each motion step may take, whether the attack button also
finishes it) is not on the pages we read. Find the motion buffer in the game data rather than
guessing. Patch 1.1.0 raised his turnaround animation from 2 to 5 frames so that motions which
pass through the back direction don't flip him by accident.

**Special cancels.** Some normals can be cancelled into any special before they end: the first
hit of the light jab, light and strong down tilt, and light and strong up tilt. Smash 4 lets him
cancel on hit or on shield; check whether a whiff can be cancelled. The cancel also works into
Focus Attack (below), which is how players link Focus after a normal.

**Facing the opponent.** In 1-on-1 he always turns to face the remaining opponent, as in Street
Fighter. Both wikis describe this for Ultimate explicitly; check it in Smash 4. It matters for
back aerial usage and for which way the command motions read.

### Specials

#### Neutral — Hadoken / Shakunetsu Hadoken
A fireball. One Hadoken on screen at a time. It can be reflected and absorbed. Plain ~6–8%, the
command version a bit stronger and faster. Shakunetsu only comes from the half-circle motion and
hits several times. Grounded and aerial versions exist; the air one comes out on a slight downward
angle (check).

#### Side — Tatsumaki Senpukyaku
A spinning hurricane kick that travels forward and hits several times. In the air it carries him
sideways and doesn't leave him helpless, so it's part of his recovery. The command version does
more damage.

#### Up — Shoryuken
A rising uppercut. The first frames are intangible and the early hit is strongest. Leaves him
helpless, with heavy landing lag if it lands on stage (plain ~18 f, command ~12 f in Smash 4).
Holding forward vs back during the move changes how far it travels sideways (check).

#### Down — Focus Attack
A charged punch with one-hit armor.
- **Armor:** absorbs a single hit, up to a damage cap of ~22–39% depending on charge frame. A
  multi-hit move, a grab, a Final Smash or anything stronger than the cap goes through.
- **Charge levels:** release early for level 1 (~12%, little hitstun). Level 2 at ~0.5 s makes the
  target crumple (~10%). Level 3 at ~1 s fires automatically, can't be blocked, and gives a long
  crumple (~17%). A crumple on an airborne target becomes a brief paralysis.
- **Dash cancel:** tapping left or right twice during the charge, or as the punch hits, dashes
  him a set distance and ends the move. This works in the air too. FADC means dashing out of a
  special cancelled into Focus.
- Startup ~10 f (Ken's ~11 f, Ultimate only).

### Notable normals and throws
- The strong forward tilt (Collarbone Breaker) is a shield breaker.
- His aerials don't have the tap/hold split in Smash 4.

### Final Smash
**Shinku Hadoken / Shin Shoryuken.** Point-blank, he does Shin Shoryuken, a locked cinematic
uppercut series. At any other range he fires Shinku Hadoken, a huge multi-hit beam that pulls
nearby fighters in. The version used depends on distance when it starts. (Smash 4 already had
both, though one Ultimate summary said otherwise.)

Sources: https://www.ssbwiki.com/Ryu_(SSB4), https://www.ssbwiki.com/Ryu_(SSB4)/Forward_tilt,
https://www.ssbwiki.com/Focus_Attack

## Ultimate (target 13.0.x)

### Changes from Smash 4
- **Proximity normals.** On top of tap/hold, some normals pick a different animation when the
  opponent is close: for example the close held jab (a low-knockback combo hit, ~14% total) and a
  close forward tilt modelled on SF2's close medium punch. So a normal now depends on press
  length *and* distance to the opponent. Find the distance test in lua2cpp.
- **Auto-turnaround in 1-on-1** is stated explicitly.
- **Hadoken:** every version does more damage (plain ~9–10%, command ~10.8–12%). Travel speeds
  were retuned.
- **Tatsumaki:** his arm is intangible ~f6–11. More damage.
- **Shoryuken:** more landing lag (plain 22 f, command 15 f, up from 18/12). Command intangibility
  is now ~f4–6 for the body and ~f1–14 for the arm.
- **Focus Attack:** the armor cap fell (~16.8–33.6%, or 14–28% on another page; active on armor
  frames ~1–20 only). Otherwise the same.
- Command versions are still ~1.2–1.25× the plain ones. Ken (an Ultimate echo, research covered
  by the other agent) shares the whole system.

### Final Smash
Same two-version Smash: Shin Shoryuken up close (cinematic), Shinku Hadoken beam otherwise.

Sources: https://www.ssbwiki.com/Ryu_(SSBU), https://www.ssbwiki.com/Focus_Attack

## Verify checklist
- [ ] Tap the attack button for jab, f-tilt, u-tilt and d-tilt, then hold it for each: the light and strong motions both appear, and the switch happens at the same held frame count as the game.
- [ ] (Ultimate) Strong jab and f-tilt pressed point-blank vs at range: the close variants appear only up close.
- [ ] ↓↘→+B gives the stronger Hadoken (faster, more damage). Plain B gives the plain one. A second Hadoken can't be fired while one is out.
- [ ] ←↙↓↘→+B gives the multi-hit Shakunetsu.
- [ ] →↓↘+B Shoryuken: more damage and longer startup intangibility than ↑B, and less landing lag.
- [ ] Light d-tilt into Hadoken or Shoryuken cancels before d-tilt's own end lag. Strong f-tilt can't be cancelled.
- [ ] Focus Attack armors one jab but not a multi-hit or a grab. Level 2 and 3 crumple, level 3 can't be shielded.
- [ ] Double-tap forward during Focus to dash-cancel it, both before the punch and after it hits.
- [ ] Aerial Tatsumaki doesn't leave him helpless. Shoryuken does.
- [ ] 1-on-1: jump over the opponent and Ryu turns to face them without input. 3-player: he doesn't.
- [ ] Final Smash point-blank gives Shin Shoryuken, at range Shinku Hadoken pulls targets in.
- [ ] (Smash 4) Light and strong tilts stale separately: repeat the light u-tilt, and the strong u-tilt's damage doesn't drop.

## Mechanics audit 2026-12
(SSBWiki Ryu, Ryu (SSB4) and Ryu (SSBU) pages fetched 2026-12-02; Tier 4; statuses checked against our code on 2026-12-02.)

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Auto-turn to face the lone opponent (Wait) | Ultimate | IMPLEMENTED | ult_special_command.c TURN_AUTO 484 (claim ult.ryu.turn-auto, fitted; sp_ryu_away) | H |
| Auto-turn out of walk / crouch / dash-back loops, and after a perfect shield (4.0.0) | Ultimate | PARTIAL | Wait only; the walk / crouch variants and the perfect-shield turn are not modelled (ult.ryu.turn-auto notes) | M |
| Auto-turn in 1-on-1 | Smash 4 | MISSING | no code; the fetched Smash 4 pages do not describe it (they mention only the 1.1.0 turnaround change), so whether Smash 4 has it is unconfirmed | H |
| Tap vs hold jab and tilts (light / strong motions) | Ultimate | IMPLEMENTED | ult_ft_ryu.c (claims ult.ryu.weak-branch verified, ult.ryu.weak-window; sp_ryu_w46_*hold, sp_ryu_jab, _ftilt) | H |
| Tap vs hold jab and tilts | Smash 4 | IMPLEMENTED | his MSC + sm4sh_attack.c (claims sm4sh.ryu.hold-window, .jab-series-recorded, .jab3-window); reaction details are divergences sm4sh.ryu.* | H |
| Near / far jab and forward tilt | Ultimate | IMPLEMENTED | NEAR_OPPONENT flag in ult_ft_ryu.c (claim ult.ryu.near-opponent, fitted from 12 gaps) | M |
| Special strength by hold (W / M / S) | Ultimate | IMPLEMENTED | claim ult.ryu.strength-hold (fitted); sp_ryu_strength | H |
| Special strength by hold | Smash 4 | IMPLEMENTED | sm4sh_msc_sys_s4r.c kHoldLimits (claim sm4sh.ryu.strength-hold, fitted); sp_ryu_n_hold*, _s_hold*, _hi_hold* | H |
| Command inputs 236 / 214 / 623 (either button, air too) with the stronger power | Ultimate | IMPLEMENTED | claims ult.ryu.command-input, .command-attack, .air-s-command, .air-hi-command; command_power_mul 1.2 / 1.16 / 1.2 from params; sp_ryu_cmd, sp_ryu_w47a_* | H |
| Command inputs | Smash 4 | MISSING | the sim recognises none; 17 recorded stick motions never gave a command in the game either (claim sm4sh.ryu.command-open) | H |
| Shakunetsu Hadoken (41236) | Ultimate | IMPLEMENTED | SPECIAL_N2_COMMAND 492 (claims ult.ryu.shakunetsu, .shakunetsu-strength, fitted); a victim pose draw is divergence ult.ryu.shakunetsu-motion-draw | M |
| Shakunetsu Hadoken | Smash 4 | MISSING | needs the command input | M |
| Focus Attack levels, armor, crumple | Ultimate | IMPLEMENTED | claims ult.ryu.focus-release, .focus-crumple (verified), .focus-kb, .focus-stun; sp_ryu_focus1 / _focus / _focus3 | H |
| Focus Attack levels, armor, crumple | Smash 4 | IMPLEMENTED | his MSC (sp_ryu_lw_tap, _hold20, _hold60, _armor, _hit, _hit_hold); levels beyond the recordings are open (data/fighters.toml) | H |
| Focus Attack dash cancel (double tap) | Ultimate | PARTIAL | the statuses run on the interpreter, but no recording covers the step | M |
| Focus Attack dash cancel | Smash 4 | IMPLEMENTED | his MSC; sp_ryu_lw_dashcancel (the trace shows the step status after the release) | M |
| Special cancels of jab 1-2, close jab, tilts, down smash, aerials | Ultimate | PARTIAL | the hit check is the real contact flag (ult_lua_nat.c, x->inflicted) and the lua decides, but no recording cancels a normal into a special | H |
| Special cancels (jab 1, light / strong up and down tilt) | Smash 4 | PARTIAL | his MSC runs; listed open in data/fighters.toml, no recording | H |
| Per-move hitstun additions (light down tilt +1, Shakunetsu hits) | Ultimate | IMPLEMENTED | set_add_reaction_frame read for fighters' hitboxes (ult_damage.c, ult_hit_react_add; claim ult.hit.add-reaction); Ryu's own value is not isolated by a recording | L |
| "True combo" bonus | Smash 4 | N/A | no such rule: the pages describe combos that work, not a damage or hitstun bonus | L |
| One Hadoken on screen | both | IMPLEMENTED | Ultimate: the lua's article check; Smash 4: ArticleModule is_exist in sm4sh_msc_sys_s4r.c | L |
| Shin Shoryuken / Shinku Hadoken | both | N/A | Final Smash | L |

Notes: the Ultimate special-cancel and dash-cancel rows are the cheapest gaps to close (record one script each; the code is the game's lua). Claim ult.hit.add-reaction's notes still say fighters' calls are ignored; ult_damage.c reads them now (Hero's jab), so the note is stale.

Sources: https://www.ssbwiki.com/Ryu, https://www.ssbwiki.com/Ryu_(SSB4), https://www.ssbwiki.com/Ryu_(SSBU)

## Shared Smash 4 mechanics audited here (rage, Lucario aura)
(SSBWiki Rage and Aura pages fetched 2026-12-02; Tier 4; checked against our code on 2026-12-02.)

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Rage: knockback x1 at 35% up to x1.15 at 150% (the attacker's own percent), set knockback included | Smash 4 | IMPLEMENTED | sm4sh_damage.c sm4sh_rage_mul (common params 163 .. 165) applied after the formula for set knockback too (claim sm4sh.kb.formula); no recording isolates an attacker above 35% | H |
| Rage: x1 at 35% up to x1.1 at 150%, not on set knockback | Ultimate | IMPLEMENTED | ult_damage.c ult_rage_mul (damage_reaction_mul_*), 1 for a set-knockback box (claim ult.hit.knockback) | H |
| Rage boosts Terry's supers | Ultimate | IMPLEMENTED | through the same multiplier (no special case needed) | L |
| Lucario's Aura: damage x0.66 at 0%, x1 at 70%, x1.7 at 190% on all his attacks; Aura Sphere, Force Palm and Extreme Speed scaling | Smash 4 | MISSING | sm4sh has no aura term (sm4sh_damage.c; Lucario's specials run on his MSC with natives that do not supply it) | H |
| Stock Aura (the rank term, clamp 0.6 .. 1.8, humans only) | Smash 4 | MISSING | no code | L |
| Lucario's Aura (0.66 / 1 at 65% / 1.67 at 190%) | Ultimate | IMPLEMENTED | ult_article.c ball_aura from param_aurapower, ult_damage.c (claim ult.lucario.aura-power, verified; sp_lucario_w42e_aura40 / _aura150) | H |

Sources: https://www.ssbwiki.com/Rage, https://www.ssbwiki.com/Aura
