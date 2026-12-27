# Ken (Ultimate) — mechanics brief

> **Tier 4** (DESIGN §3): community sources, unverified against the game. Not a claims.toml entry. Frame numbers are approximate; exact values come from the game files at port time. Engine kind: `ken` (data/fighters.toml). Written 2026-10-04.

## At a glance

Echo of **Ryu** (Smash 4's newcomer; another agent briefs Ryu), so everything Ryu has — tap/hold normals,
close/far normals, light/medium/heavy specials, command inputs, special cancels, auto-turnaround, Focus
Attack — Ken has too. Ken trades Ryu's single big hits for multi-hit combo moves and adds two command
normals. **Engine status:** `broken` — his jab and tilts are separate light/strong motion kinds that we
don't simulate, so he has no normals at all yet. That shared system is the first thing to port (it serves
Ryu as well).

## Unique systems (shared with Ryu)

### Light vs strong normals (tap vs hold)
- Jab, forward tilt, up tilt and down tilt each have a **light** (tapped A) and a **strong** (held A)
  version: different animations, hitboxes and statuses, chosen by how long A is held at the start of the
  move. The wiki gives no frame threshold; read it from the status script at port time.
- Some also change with distance: a **close** version replaces the normal one when the opponent is near
  (Ryu's "close held jab", "close forward tilt"). Ken's held jab is the **Inazuma Kick**-style double axe
  kick (16% total) instead of Ryu's single kick.
- Light moves are fast and chain into themselves; strong ones are KO/finishers. Ken's tapped jab and down
  tilt come out on frame ~3.

### Light / medium / heavy specials
- How long B is held at the start picks light, medium or heavy strength (distance, speed, damage, hits).

### Command inputs
- 236 (↓↘→) + B → Hadoken; 623 (→↓↘) + B → Shoryuken; 214 (↓↙←) + B → Tatsumaki Senpukyaku.
  The input can be followed by A or B (verify; in Smash 4 both worked).
- An input version is stronger (~1.2× damage; Shoryuken gets more intangibility). Works on the ground and
  in the air where the move exists in the air.
- Ken-only command normals: **Nata Otoshi Geri** (→↘↓ + A, per the wiki's notation) and
  **Oosoto Mawashi Geri** (←↙↓↘→ + A). Both can be followed by **Inazuma Kick** (a two-hit axe kick,
  ~12%, heavy shield damage) with a further A press.
- Port note: needs a stick-history buffer per fighter with directions relative to facing. Leniency/buffer
  window: not documented by the wiki; take it from the game's command parameters.

### Special cancels
- On hit or shield contact, certain normals cancel into specials: the first two jab hits, close held jab,
  close forward tilt, down tilts, down smash and all aerials (Ryu's list; Ken's should match).

### Auto-turnaround
- In 1v1, while grounded, he always faces his only opponent. Side effect: back air needs a reverse aerial
  rush.

Sources: https://www.ssbwiki.com/Ken_(SSBU) , https://www.ssbwiki.com/Ryu_(SSBU)

## Specials (differences from Ryu)

### Neutral B — Hadoken
- Weaker (~4.5–6.9% vs Ryu's 9–12%), less speed variation. No **Shakunetsu Hadoken** (Ryu's →↘↓↙← input
  multi-hit fireball doesn't exist for Ken).
### Side B — Tatsumaki Senpukyaku
- Multi-hit spinning kick (Ryu's is one big hit): safer on shield, less total damage/knockback, a combo
  tool.
### Up B — Shoryuken
- Hits once, twice or three times for light / medium / heavy. The **input heavy Shoryuken** is a flaming
  multi-hit uppercut: ~1.2× damage, arm intangibility frames ~1–14, less landing lag. Helpless after.
### Down B — Focus Attack
- Shared mechanics: hold to charge (levels at ~0.5 s and ~1.0 s; released automatically at full), absorbs
  **one** hit under a damage threshold that scales ~7%→14% with charge; level 2 crumples, level 3 is
  unblockable; double-tap left/right to dash-cancel (also from a connecting normal or special).
- Ken's strike is a spinning kick launching at ~45° (Ryu's punch: 60°).

## Notable normals
- Held forward tilt: straight punch (10%), faster, less range than Ryu's two-hit Collarbone Breaker.
- Forward smash: a kick (16% foot), faster, less reach and less forward movement than Ryu's.
- Neutral air: kick with more range, frame ~6 (Ryu's frame 4). Up air: one hit (6.5%).
- Movement: walk/dash 1.1× Ryu's; slightly lower jumps.

## Final Smash
Two versions, picked by distance to the nearest opponent: **Shinryuken** (far: a giant flaming uppercut
pillar) and **Shippu Jinraikyaku** (near: a hurricane-kick cinematic). Ryu has the same split
(Shin Shoryuken / Shin Shinku Hadoken).

## Version notes
Ken has had several balance passes (Shoryuken, Inazuma Kick and tilts touched across 3.x–13.x);
check his SSBWiki page's update list against our 13.0.2 data.

## Verify checklist
1. Tap vs hold jab, forward tilt, up tilt, down tilt: two different moves each.
2. Close held jab vs far held jab differ by distance.
3. Hold B briefly vs long: light vs heavy Hadoken speed/distance.
4. 236B Hadoken, 623B Shoryuken, 214B Tatsumaki come out stronger than button versions.
5. Input heavy Shoryuken: flaming, multi-hit, intangible arms from frame 1.
6. Nata Otoshi Geri and Oosoto Mawashi Geri come out from their inputs; A again → Inazuma Kick.
7. Down tilt on hit/shield cancels into Shoryuken; a whiffed down tilt doesn't.
8. Grounded Ken turns to face the opponent when they cross over (1v1 only).
9. Focus Attack absorbs one weak hit, not a second; level 3 breaks shield; dash cancel works.
10. Tatsumaki: multi-hit on shield, low knockback.
11. Final Smash: near vs far gives the two different animations.

## Sources
- https://www.ssbwiki.com/Ken_(SSBU)
- https://www.ssbwiki.com/Ryu_(SSBU)
- https://primagames.com/eguides/prima-games-8-eguide/ken/brawler-arsenal
- https://ultimateframedata.com/ken

## Mechanics audit 2026-12
(SSBWiki Ken (SSBU) and Ryu (SSBU) pages fetched 2026-12-02; Tier 4; statuses checked against our code on 2026-12-02. Ultimate only. The rows Ken shares with Ryu (auto-turn, tap / hold normals, strength, the quarter-circle commands, Focus Attack, special cancels, hitstun additions) have the same status as in ryu.md's audit: the code and claims are the same, and sp_ken_* mirror sp_ryu_*.)

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Shared Ryu kit (see ryu.md audit) | Ultimate | IMPLEMENTED | claims ult.ryu.* name Ken too; sp_ken_* | H |
| Command Hadoken x1.25 (Ryu's x1.2) | Ultimate | IMPLEMENTED | param_hadoken command_power_mul read from Ken's own table (claims ult.ryu.command-input, ult.ken.hadoken) | M |
| Nata Otoshi Geri (632 + A) | Ultimate | IMPLEMENTED | ATTACK_COMMAND1 482 from the CAT4 flag 0x40 (claim ult.ryu.command-attack); sp_ken_w47a_c632 | M |
| Oosoto Mawashi Geri (41236 + A) | Ultimate | IMPLEMENTED | ATTACK_COMMAND2 483 (claim ult.ryu.command-attack); sp_ken_w47a_c41236; with B the 236 inside it gives the command Hadoken (sp_ken_w47a_b41236) | M |
| Inazuma Kick out of Nata Otoshi / Oosoto Mawashi by holding A | Ultimate | IMPLEMENTED | attack_command3 (claim ult.ryu.command3-start); sp_ken_w47a_c632h, _c41236h | M |
| Inazuma Kick as the held far jab | Ultimate | IMPLEMENTED | strong jab with the near flag off (claims ult.ryu.weak-branch, ult.ryu.near-opponent); sp_ken_w46_jabhold | M |
| 632 + A typed slowly out of a run | Ultimate | PARTIAL | the game reads a dash attack, the sim the command (divergence ult.ryu.command-run; sp_ken_w47a_speed632 skipped) | L |
| Shoryuken one / two hits by tap speed, Heavy Shoryuken (three flaming hits) by hold | Ultimate | IMPLEMENTED | strength W / M / S (claim ult.ryu.strength-hold); sp_ken_strength, sp_ken_uphit, sp_ken_shoryuair | H |
| Command Shoryuken: arm intangibility 1-14, two thirds the landing lag | Ultimate | IMPLEMENTED | the lua's command status SPECIAL_HI_COMMAND 500 (claim ult.ryu.air-hi-command); sp_ken_cmd | M |
| Tatsumaki multi-hit, SDI x0.5 (3.1.0) | Ultimate | IMPLEMENTED | Ken's own scripts; sp_ken_hit, sp_ken_tatsuair (SDI is not simulated for anyone) | M |
| Focus Attack (Ken's) | Ultimate | IMPLEMENTED | sp_ken_focus, sp_ken_focustap (windowed from 565: divergence ult.ken.w42f-focus-tap) | H |
| Shinryuken | Ultimate | N/A | not a Shoryuken variant: Ken's Final Smash (with Shippu Jinraikyaku at point blank) | L |
| Held second / third jab | Ultimate | PARTIAL | sp_ken_w47a_jab2h windowed, _jab3h a skipped specification (ult.ken.jab-hold-restart) | L |

Sources: https://www.ssbwiki.com/Ken_(SSBU), https://www.ssbwiki.com/Ryu_(SSBU)
