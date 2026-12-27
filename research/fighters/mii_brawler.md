# Mii Brawler — mechanics brief

> **Tier 4 (DESIGN §3): unverified, summarised from community wikis.** Claims to check against the
> game files and traces at port time, never facts. Frame numbers are approximate.
> Engine ids: `mii_brawler` (data/fighters.toml); sm4sh kind `miifighter`, ultimate kind `miifighter`.

## Smash 4 (target 1.1.7)

### Unique systems
- **Special loadout.** Each special slot has three options, picked before the match and written as a
  four-digit code (neutral, side, up, down), e.g. `1111` = all defaults. In Smash 4 these are the
  same mechanism as every fighter's custom specials (slot numbers 1/2/3), so a port needs the
  loadout as match setup input, not a runtime toggle.
- **Body size.** The Mii's height and weight sliders scale the fighter: bigger Miis get more range,
  power and weight but move and attack slower; smaller ones move faster and combo better but hit
  softer. The exact mapping from slider values to attributes isn't documented on SSBWiki (take it
  from the game code/params; check).
- **Competitive rules:** after EVO 2015, customs were banned and Miis had to be default size, so the
  tournament Brawler is `1111` at default size. SSBWiki and community sources say Mii Fighters were
  also unavailable in Smash 4's random online modes (For Glory/For Fun) (check).
- The head is built from the player's Mii (our engine uses a stand-in; data/fighters.toml).
- Attributes at default size: above-average walk, dash and fall speed; high air speed but low air
  acceleration; can wall jump. Always turns to face the screen.

### Specials
#### Neutral
1. **Shot Put** (default): throws an iron ball in an arc that bounces twice (~15% on the throw).
2. **Ultimate Uppercut**: chargeable uppercut with armor while charging, ~8–22% by charge. 1.0.6–1.1.1
   made it charge faster.
3. **Exploding Side Kick**: slow, very strong flaming kick (~25–27%) with super armor.

#### Side
1. **Onslaught** (default): a lunging flurry ending in an uppercut; **helpless** afterward in the air.
2. **Burning Dropkick**: chargeable dropkick, ~10–18%; not helpless. A patch raised its base knockback.
3. **Headache Maker**: leaping chop that meteor smashes (~4–13%), with an extra mid-air rise.

#### Up
1. **Soaring Axe Kick** (default): rising multi-hit flip (~4%) then a downward axe kick.
2. **Helicopter Kick**: diagonal spinning flurry (~3–6%), the best horizontal recovery.
3. **Piston Punch**: rapid rising punches (~3/2%), the best vertical distance.

#### Down
1. **Head-On Assault** (default): backflip into a diving headbutt (~4–8%); **buries** grounded foes.
2. **Feint Jump**: backflip with an optional divekick (~10%) whose direction can be reversed; also a
   recovery aid. The kick was 8% → 10% in a patch.
3. **Foot Flurry**: rapid kicks (~1–6%) that move forward and can carry a foe offstage.

### Notable normals and throws
- Jab: two punches, then a rapid punch loop ending in a side kick.
- F-air: two-hit kick with an autolink first hit; the main combo starter (damage lowered in patches).
- Forward smash got extra hitboxes in 1.0.6–1.1.1.

### Final Smash
Omega Blitz: an uppercut launches the target, then a burst of ~28 small hits and a downward finisher
(~5% + ~0.8% × 28 + ~15%). Hit check at the start.

Sources: https://www.ssbwiki.com/Mii_Brawler_(SSB4), https://www.ssbwiki.com/Mii_Fighter

## Ultimate (target 13.0.x)

### Changes from Smash 4
- **Fixed size and attributes**: the height/weight sliders no longer change anything. A middleweight
  fast faller. Outfits, headgear and voices are cosmetic only.
- Loadouts are still chosen per Mii (three per slot). Four options were **replaced**:

| Slot | 1 (default) | 2 | 3 |
|---|---|---|---|
| Neutral | Shot Put | **Flashing Mach Punch** (new; multi-hit rush with intangibility; replaced Ultimate Uppercut) | Exploding Side Kick (charged, reversible) |
| Side | Onslaught (knockback grows with the damage it has dealt) | Burning Dropkick (fixed-distance) | **Suplex** (new command grab; replaced Headache Maker) |
| Up | Soaring Axe Kick (axe kick on a manual input; ledge sweetspot) | Helicopter Kick (last hit's direction controllable) | **Thrust Uppercut** (new fast multi-hit; replaced Piston Punch) |
| Down | Head-On Assault (corkscrew headbutt, meteor in air) | Feint Jump (divekick auto-meteors on contact) | **Counter Throw** (new short counter that grabs; replaced Foot Flurry) |

- Patches: fall speed was lowered in 3.1.0 and raised back in 4.0.0; 12.0.0 buffed Flashing Mach
  Punch, Onslaught and Head-On Assault.

### Final Smash
Omega Blitz: heel kick launches, a flurry of punches and kicks, then a downward punch (~56% total).

Sources: https://www.ssbwiki.com/Mii_Brawler_(SSBU)

## Verify checklist
- [ ] The loadout selection (e.g. `1111`, `3232`) reaches the match and every slot fires its chosen move (both games).
- [ ] (Smash 4) A large vs small Mii changes size, range, weight and speed; the default size matches the reference.
- [ ] (Ultimate) The size sliders have no gameplay effect.
- [ ] Shot Put arcs and bounces twice before disappearing.
- [ ] Onslaught leaves him helpless in the air; Burning Dropkick doesn't.
- [ ] Head-On Assault buries a grounded opponent (Smash 4) / meteors in the air (Ultimate).
- [ ] Soaring Axe Kick's axe kick follows the rise (Ultimate: only on the extra input).
- [ ] (Smash 4) Ultimate Uppercut and Exploding Side Kick armor holds through hits while charging.
- [ ] (Ultimate) Suplex grabs through shields and Counter Throw grabs the attacker.
- [ ] (Ultimate) Flashing Mach Punch is intangible during the rush.
- [ ] Jab: two punches, rapid loop while held, side-kick finisher.
- [ ] F-air's first hit links into the second.

## Mechanics audit 2026-12
SSBWiki read (Mii Fighter page; the per-game Brawler pages were not fetched), Tier 4; statuses checked against our code on 2026-12-02.

| Mechanic | Game | Status | Where / what's missing | Priority |
|---|---|---|---|---|
| Special slot choice (three options per slot) | Smash 4 | MISSING | one fixed set runs (the first; sm4sh_match.c kApproxSpecials, claim sm4sh.mii.specials-status); no way to pick another | H |
| Special slot choice | Ultimate | MISSING | the customize work ints stay 0 (ult_work.c cust_no; only Joker sets them), so one set runs; the Miis are a reserved, unplayable select slot (engine/frontend/ui/csslattice.c kUltReserve) | H |
| Body height and weight change stats (Smash 4) | Smash 4 | MISSING | only the default body is built (sm4sh_model.c, c00/c01); no size input, no scaling of params | M |
| Body size has no effect (Ultimate) | Ultimate | IMPLEMENTED | nothing to model: one param set per class, which is what the sim reads | L |
| Up special | Smash 4 | MISSING | not enabled for any Mii (kApproxSpecials 0xb: B with the stick up is a jump); with it on the rise never happened (sm4sh.mii.specials-status) | H |
| Specials run from the game code | Ultimate | PARTIAL | the interpreter enters them (status_interpreter.md §21b), but no recording exists (a Mii match never starts in the probe, §28e / §29b) and the frontend does not offer the Miis | H |
| Final Smash | both | N/A | out of scope (docs/PORTING.md §9.1) | L |
| Shot Put, Onslaught, Head-On Assault (the first set) | Smash 4 | PARTIAL | they run on his own MSC with approximate natives; the shot put is an article that is not made, so the neutral special throws nothing | H |
| Suplex grab (side special 3) | Ultimate | PARTIAL | listed among the special catches (ult_match.c, the catch table), but unreachable while the set cannot be chosen; untraced | L |

Notes: the three Mii pages share the first seven rows. Ultimate's Miis cannot be recorded until the probe can start a match with one, so every Ultimate Mii special is at best PARTIAL.

Sources: https://www.ssbwiki.com/Mii_Fighter
