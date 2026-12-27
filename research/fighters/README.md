# Fighter mechanics briefs

Short pre-scans of the newcomers whose moves ride on hidden systems (meters, resources, stances, partners, command
inputs), so a port knows what a move is meant to do before reading code, and the user's verify session has a
checklist (docs/PLAYTEST.md; the memory note "fighter-mechanics-prescan"). One file per character, a section per
game it's in.

**Evidence: Tier 4** (DESIGN §3). Community sources (SSBWiki mostly, ultimateframedata.com), summarised in our own
words with links. Written 2026-10-04 by two agents that fetched only some of the pages they cite (about 15 tool
calls for some 20 fighters each), so much of the text is from general knowledge and every number is a lead, not a
value: exact values come from the game files at port time, and a fact code relies on goes in
`research/<game>/claims.toml` once checked. Each brief lists its own gaps ("verify", "read from data").

Shared machinery several of them need (from the agents' notes): a stick-history / motion-input parser and tap-vs-hold
normals (Ryu, Ken, Terry, Kazuya); the sim's seeded RNG for random moves (Hero's menu and crits, Ridley's Plasma
Breath, Peach-like draws); per-hurtbox intangibility and armour with its own HP (Kazuya, King K. Rool); a
configurable reflect direction (Sora); effects stored on the victim (Inkling's ink); match-state-dependent meters
(Joker, Sephiroth, Cloud, Little Mac); articles that become items (Robin's tomes, Mega Man's Metal Blade, Villager's
Pocket, Pac-Man's fruit, King K. Rool's crown).

**Second pass (2026-12):** every page below ends with a "Mechanics audit 2026-12" section (SSBWiki read again, each
mechanic checked against our code as implemented / partial / missing); the rows are collected and ranked in
[newcomer_audit_2026-12.md](newcomer_audit_2026-12.md).

## Smash 4 newcomers (21)
- [Bayonetta](bayonetta.md)
- [Bowser Jr.](bowser_jr.md)
- [Cloud](cloud.md)
- [Corrin](corrin.md)
- [Dark Pit](dark_pit.md)
- [Duck Hunt](duck_hunt.md)
- [Greninja](greninja.md)
- [Little Mac](little_mac.md)
- [Lucina](lucina.md)
- [Mega Man](mega_man.md)
- [Mii Brawler](mii_brawler.md)
- [Mii Gunner](mii_gunner.md)
- [Mii Swordfighter](mii_swordfighter.md)
- [Pac-Man](pac_man.md)
- [Palutena](palutena.md)
- [Robin](robin.md)
- [Rosalina & Luma](rosalina.md)
- [Ryu](ryu.md)
- [Shulk](shulk.md)
- [Villager](villager.md)
- [Wii Fit Trainer](wii_fit_trainer.md)

## Ultimate newcomers (24)
- [Banjo & Kazooie](banjo_and_kazooie.md)
- [Byleth](byleth.md)
- [Chrom](chrom.md)
- [Daisy](daisy.md)
- [Dark Samus](dark_samus.md)
- [Hero](hero.md)
- [Incineroar](incineroar.md)
- [Inkling](inkling.md)
- [Isabelle](isabelle.md)
- [Joker](joker.md)
- [Kazuya](kazuya.md)
- [Ken](ken.md)
- [King K. Rool](king_k_rool.md)
- [Min Min](min_min.md)
- [Mythra](mythra.md)
- [Piranha Plant](piranha_plant.md)
- [Pyra](pyra.md)
- [Richter](richter.md)
- [Ridley](ridley.md)
- [Sephiroth](sephiroth.md)
- [Simon](simon.md)
- [Sora](sora.md)
- [Steve](steve.md)
- [Terry](terry.md)
