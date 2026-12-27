# Cloud — mechanics brief

> **Tier 4 (DESIGN §3): unverified, summarised from community wikis.** Claims to check against the
> game files and traces at port time, never facts. Frame numbers are approximate.
> Engine ids: `cloud` (data/fighters.toml); sm4sh kind `cloud`, ultimate kind `cloud`.

## Smash 4 (target 1.1.7)

### Unique systems

**Limit Gauge.** A 0–100 meter. At 100 Cloud enters *Limit Break*, and his next special is the
powered "Limit" version, which empties the gauge.

- **Filling:**
  - Damage Cloud deals counts at **0.4×** (250% dealt fills it).
  - Damage he takes counts at **1×** (100% taken fills it).
  - Limit Charge (down B) adds **0.25/frame**, a full charge in 400 f (~6.7 s). Before patch 1.1.5
    it was 0.28/frame, 358 f.
  - Shield damage, item damage and damage from stage hurtboxes don't count.
- **While in Limit:**
  - Mobility multipliers: walk 1.15×, dash 1.1×, run 1.1×, traction 1.15×, air accel 1.2×, air
    speed 1.2×, air friction 1.15×, gravity 1.1×, fall speed 1.1×.
  - A blue aura and a glowing sword.
- **Duration:** in Smash 4, Limit lasts until he uses a special or is KO'd. There's no timeout.
- **Lost on KO.** Limit and Omnislash (the Final Smash) don't affect each other.
- The gauge shows above his head while he charges it. (In Ultimate it also sits next to the
  damage meter.)

### Specials (normal / Limit version)

#### Neutral — Blade Beam / Limit Blade Beam
- **Normal:** a slow, long-travelling crescent projectile that gets weaker over its life. Ground
  ~8% clean / 6% late, air ~6.4 / 4.8%. High end lag.
- **Limit:** a much faster beam that hits about 7 times (~19% total) and beats other projectiles.

#### Side — Cross Slash / Limit Cross Slash
- **Normal:** a five-slash string (~4, 3, 3, 3, 6%) that traces the kanji 凶. Each extra slash
  needs another button press, and the string only continues while the hits connect (check the
  whiff rule, since the wikis disagree between games). Weak against shields.
- **Limit:** all five slashes from one press whether they hit or not (~5, 3, 3, 3, 10%). Low end
  lag and heavy shield damage.

#### Up — Climhazzard / Limit Climhazzard
- **Normal:** a rising slash. Pressing B again adds a downward slash whose early sweetspot is a
  meteor. Poor vertical and little horizontal distance. He can't grab a ledge on the way up, only
  after falling some distance. Helpless afterwards. Hits ~3/4/4/3%.
- **Limit:** two hits (~6, 7%), goes much higher and further, and can grab a ledge at any point.

#### Down — Limit Charge / Finishing Touch
- **Limit Charge** (gauge below 100): hold to charge. The partial gauge is kept when he stops, and
  a shield cancels the charge (Smash 4). It can be used in the air (check).
- **Finishing Touch** (gauge full): a spinning slash, 1% damage but huge knockback (KOs ~60–70%
  grounded), plus a large windbox past the blade. Much weaker in the air (KOs ~24–36% later).
  Uses up Limit.

### Notable normals and throws
- **Up air:** a big, long-lasting arc (12% clean / 8.5% late) with little landing lag. It
  autocancels from a short hop.
- **Down air:** an early sweetspot that meteors airborne targets (~15%). The lingering hit sends
  upward.
- Patch 1.1.5 nerfs (up air 13→12%, roll intangibility, Limit Cross Slash and aerial Finishing
  Touch knockback growth, slower Limit Charge) are all in 1.1.7.

### Final Smash
**Omnislash:** rushes forward. On a hit, ~18 strikes (~50% total) end in a big launching slash.
KOs very early (~22%).

Sources: https://www.ssbwiki.com/Cloud_(SSB4), https://www.ssbwiki.com/Limit_Gauge

## Ultimate (target 13.0.x)

### Changes from Smash 4
- **Limit times out:** Limit Break ends **15 s** after the gauge fills if he hasn't used a special.
  There's no on-screen countdown.
- **Faster filling:**
  - Damage dealt counts at **0.667×** (150% fills it).
  - Limit Charge adds 0.3/frame (~334 f) from 7.0.0. Before that it was 0.25/frame, 400 f.
- **Limit Charge:**
  - Cancellable by jump and spot dodge as well as shield. A cancel costs ~7 f of lag.
  - A hit while charging takes away the gauge the hit would have added, so a hit just under 100%
    can empty a nearly full gauge. Encode this as "the hit's damage is subtracted instead of added
    while in the charge status".
- **Climhazzard:** the rising part snaps to a ledge earlier (~f28 → ~f24) and the downward slash
  has a wider ledge-snap window. Still no immediate ledge sweetspot on the way up.
- **Cross Slash:** wider press windows. The follow-ups still need the hits to connect, and the
  Limit version still auto-completes.
- **Blade Beam:** less end lag on the ground. It deals negative shield damage (a shield hit
  *restores* shield HP), so check the shield damage values.
- **Finishing Touch:** less startup and more knockback growth. 13.0.1 cut its end lag a lot.
- 7.0.0 buffed dash attack knockback and up smash startup.

### Final Smash
**Omnislash** became a cinematic. Advent Children costumes get **Omnislash Ver. 5**, whose last
hit also launches bystanders in the same direction as the main target.

Sources: https://www.ssbwiki.com/Cloud_(SSBU), https://www.ssbwiki.com/Limit_Gauge

## Verify checklist
- [ ] Take 100% with no specials used: Limit Break triggers, the aura appears, and run and air speed rise.
- [ ] Deal damage only: Smash 4 fills at ~250% dealt, Ultimate at ~150%.
- [ ] Hold down B from empty: full in ~400 f (Smash 4) or ~334 f (Ultimate). Release halfway and the partial gauge stays.
- [ ] (Ultimate) Cancel Limit Charge with a jump and with a spot dodge. In Smash 4 only a shield cancels it.
- [ ] (Ultimate) Get hit during Limit Charge: the gauge goes down, not up.
- [ ] (Ultimate) Reach Limit and wait 15 s: it expires. (Smash 4) It never expires.
- [ ] Each Limit special uses up the gauge: Limit Blade Beam hits several times, Limit Cross Slash fires all five slashes on a whiff, Limit Climhazzard goes much higher.
- [ ] Normal Climhazzard can't grab a ledge on the way up but can as he falls. Limit Climhazzard grabs it at any point.
- [ ] Climhazzard's second press does the downward slash, and its early hit meteors.
- [ ] Normal Cross Slash stops after the first slash on a whiff.
- [ ] Finishing Touch: 1% damage but a KO ~60–70% on the ground, weaker in the air, and the windbox pushes beyond the sword.
- [ ] A KO during Limit Break removes the Limit state.
- [ ] Omnislash: hits ~18 times and ends in a launch.

## Mechanics audit 2026-12
(SSBWiki Cloud (SSB4) and Cloud (SSBU) pages fetched 2026-12-02; Tier 4; statuses checked against our code on 2026-12-02.)

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Limit Gauge filled by damage taken (full at 100%) | Ultimate | IMPLEMENTED | the lua on the interpreter; sp_cloud_gauge (Fox's jabs fill it, then Limit Blade Beam; specials_audit_cloud_ike_simon_corrin.md) | H |
| Limit Gauge filled by damage dealt (full at 150%, Smash 4 250%) | Ultimate | PARTIAL | same code path, but no recording fills it by Cloud's own hits | H |
| Limit Charge (down special held, 335 frames to full since 7.0.0) | Ultimate | IMPLEMENTED | sp_cloud_limit, sp_cloud_ground (Limit Break held, whole) | H |
| Limit Charge cancels (jump, dodge, shield, 7 frames of lag) and losing the gain when hit | Ultimate | PARTIAL | on the interpreter, unrecorded | L |
| Limit versions: Blade Beam, Cross Slash, Climhazzard, Finishing Touch | Ultimate | IMPLEMENTED | sp_cloud_limit, sp_cloud_limit_hit (claims ult.cloud.wave-*, ult.cloud.limit-air-fall) | H |
| Any Limit special empties the gauge, hit or miss | Ultimate | IMPLEMENTED | the lua; sp_cloud_limit (each Limit special used in turn) | M |
| 15 s timeout once full | Ultimate | PARTIAL | not recorded; whether the timer is lua (interpreted) or the fighter's C++ is not known | M |
| Limit mobility (air speed, dash, traction, fall speed, gravity) | Ultimate | PARTIAL | not recorded; no movement scenario runs under Limit | M |
| Gauge kept across a KO | Ultimate | PARTIAL | unrecorded (the fetched page does not say) | L |
| Climhazzard ledge snap (rising part from frame 24, Limit any time) | Ultimate | PARTIAL | the common cliff check on the interpreter, unrecorded for Cloud | M |
| Limit Gauge filled by damage taken / dealt | Smash 4 | IMPLEMENTED | PB-W-S4-METERS: `sm4sh_meters.c`, x1 taken, x0.4 dealt, flags 0x78 / 0x7A at 100, empty at the rebirth (claim `sm4sh.meter.cloud-fill`; meter_cloud_dealt, meter_cloud_taken a recorded specification) | H |
| Limit Charge (400 frames, +42 in 1.1.5) | Smash 4 | IMPLEMENTED | PB-W-S4-METERS: 0.25 a frame in 0x15C (400 frames from empty), SpecialLwEnd the frame it fills (meter_cloud_limit_lw, _n; claim `sm4sh.meter.cloud-fill`) | H |
| Limit versions of the four specials | Smash 4 | PARTIAL | PB-W-S4-METERS: the `_LB` motion twins play while flag 0x78 is up and the Limit is spent leaving the special (Finishing Touch and the Limit Blade Beam recorded, claim `sm4sh.meter.cloud-limit`); the Limit Blade Beam's wave is not made (`sm4sh.meter.cloud-limit-wave`), Cross Slash and Climhazzard's unrecorded | H |
| No timeout, Limit kept indefinitely | Smash 4 | IMPLEMENTED | nothing times it out; spent only by a Limit special or the rebirth (PB-W-S4-METERS) | M |
| Limit mobility boost | Smash 4 | MISSING | no code applies the Limit attributes | M |
| Omnislash | both | N/A | Final Smash | L |

Sources: https://www.ssbwiki.com/Cloud_(SSB4), https://www.ssbwiki.com/Cloud_(SSBU)
