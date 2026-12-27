# Moveset database (SSBWiki)

One TOML per fighter per game: `research/movesets/<game>/<fighter>.toml`, games `ssb64 melee brawl sm4sh ultimate`,
fighter ids as in `data/fighters.toml`. Each lists every move the wiki's `MovesetTable` gives: slot, English name
(plus romaji `name_ja`), damage as the wiki writes it, `damage_numbers` (parsed list), per-direction variants
(`damage_up`, `damage_def`/`damage_c1` for Smash 4 custom specials), and the wiki's one-paragraph description.
Taunts, on-screen appearance, idle poses and victory poses are in `[taunt]`, `[appearance]`, `[idle]`, `[victory]`.
Anything the parser did not recognise lands in `[unparsed]` rather than being dropped.

## Source and tier

Text only, from SSBWiki (ssbwiki.com) wikitext via the MediaWiki API. Licence CC BY-SA 3.0; personal research use, not
distributed. Each file records the page title, revision id, timestamp, URL and fetch date.

This is **DESIGN §3 tier 4, community research**: a claim to check, never a fact. Decomps (tier 1), traces (2) and the
game's own data (3) override it, and the wiki is wrong or stale in places (rounded or uncharged damage, PAL/NTSC
differences folded into one string, "hit 1" labels that disagree with the real hitbox order). If code relies on a number
from here, put it in `research/<game>/claims.toml` first.

## How porting agents should use it

Before touching traces or the lifter for a fighter, `python3 tools/moveset.py brawl pikachu` to learn what to expect:
which moves exist (multi-hit? charge? projectile? tether?), their names for matching to action-script labels, and
rough damage to sanity-check an extracted hitbox table. `moveset.py brawl pikachu down_b` shows one slot;
`moveset.py --diff pikachu melee brawl` shows what changed between games, which is where ported code most often
diverges. Do not copy values into the engine from here; extract them from the game (tier 3) and use this to spot
mistakes (a damage that is off by the 1.0x vs staled value, a missing hit, a wrong move count).

Conventions in the damage strings: `Hit N` = per-hit damage, smash attacks are the **uncharged** value (the wiki's
`ChargedSmashDmg` template is flattened to `N%`), "(clean)/(late)" are hitbox phases, `NTSC/PAL` splits are kept as
written. `damage_numbers` is a best-effort numeric extract of the `N%` tokens (ranges give both ends; "hits 1-4"
counts are not numbers) and is for quick comparison only.

## Slots

`jab jab1..jabN jab_loop ftilt utilt dtilt dash_attack fsmash usmash dsmash nair fair bair uair dair zair grab pummel
fthrow bthrow uthrow dthrow getup_front getup_back getup_trip ledge(_fast/_slow) neutral_b side_b up_b down_b
final_smash`, plus the odd per-fighter extras (glide, taunt attacks). Smash 4 custom specials are variants of the base
slot (`damage_c1`, `damage_c2`). A slot with `@t2` suffix comes from the page's second MovesetTable.

## Status field

- `ok`: table parsed. `alias`: no page of its own (Nana: the file points at `ice_climbers`; the tool follows it).
- `no-table`: page exists but has no moveset table (Wario-Man, Giga Bowser, Pokémon Trainer in Brawl, Master Hand,
  Crazy Hand, Sandbag in Melee). `no-page`: nothing on the wiki under that title (Fighting Miis, Giga Mac, Mega
  Lucario in Smash 4). The `note` field says where to look instead.

## Refreshing

`python3 tools/moveset.py --refresh [GAME [FIGHTER]]` rewrites the TOML from the cache; `--force` re-requests pages (API:
descriptive User-Agent, batches of 50, 1.2 s apart, backoff, stops on a block). The raw API responses are cached in
`$SM_CACHE_DIR/ssbwiki/` (override with `SSBWIKI_CACHE`), never in the repo. `--roster-check`
compares fighters.toml with the wiki's `Characters (GAME)` categories. `tools/test_moveset.py` (ctest `tools_moveset`) checks
that every fighter in fighters.toml has a parsing file for each game it is in, without network.
