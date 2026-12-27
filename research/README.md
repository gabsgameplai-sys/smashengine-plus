# research

What the engine is built from: the claims ledger (DESIGN §3), per-game surveys, and the notes behind shared mechanisms. One `claims.toml`
and one `divergences.toml` per game directory (`ssb64/`, `melee/`, `brawl/`, `sm4sh/`, `ultimate/`).

## Claims

```toml
[[claim]]
id = "melee.kb.formula"            # stable; trace tests reference it
statement = "Knockback = ((((p/10 + p*d/20) * 200/(w+100) * 1.4) + 18) * kbg/100) + bkb"
value = ""                         # number or formula when the statement isn't enough
source = "https://www.ssbwiki.com/Knockback"   # URL, research/smashboards/<thread>, or decomp path:function
status = "unverified"              # unverified | from-decomp | confirmed | contradicted
tests = []                         # trace test ids that exercise it
notes = ""
```

- A claim only becomes `confirmed` when a named trace test passes on it.
- `contradicted` claims stay in the file with a note on what the trace showed instead, so the same wrong source doesn't get re-imported.
- `from-decomp` claims need no trace to be believed, but should still be exercised by one.

## Divergences

`divergences.toml` (per game) lists behaviour we deliberately don't reproduce (DESIGN §2.1):

```toml
[[divergence]]
id = "melee.luigi.cyclone-ub"
behaviour = "<what the original does, with the decomp function that shows it>"
ours = "<what we do instead>"
reason = "UB-dependent (glitch policy)"      # or: float quirk not worth the cost, etc.
scenarios = []                     # scenarios that fail because of it
```

## The rest of the tree

- `survey/`: one survey per game (`ssb64.md`, `melee.md`, `brawl.md`, `sm4sh_ultimate.md`) and `audio.md`; `TEMPLATE.md` is the shape.
- `smashboards/`: saved forum pages the agents cannot fetch, plain text named by thread id; `wanted.md` lists the ones still missing.
- `fighters/`, `movesets/`: per-fighter notes and move tables; `rules/`: per-game rule notes; `perf/`, `import/`, `release/`, `ui/`,
  `launch/`: performance, importer, release, frontend and per-game porting notes.
- Shared mechanisms: `crossgame.md` (the cross-game layer), `port_priority.md` (the tiebreak rule and every order-dependent site),
  `param_census_engine.md` (the `sm_param_f` registry and the per-pair multipliers), `assets.md`, `entrances.md`, `trophies.md`
  (Melee, Brawl and Smash 4 trophy formats), `ui_backdrops.md`, `audio_audit.md` (what `sndaudit` reports).
