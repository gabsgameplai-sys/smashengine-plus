# CLAUDE.md

smashengine: every Super Smash Bros. game under one engine, each game's rules faithfully
reimplemented and checked against emulator traces. Not yet released, but it will be distributed eventually, so write
everything (code, docs, comments, commit messages) as if it will be public.
Read **DESIGN.md** before structural changes.

External trees (not in this repo):
- `~/decomps/ssb64`, `~/decomps/melee` are 100%-matched decomps and the source of truth for those games.
- `~/emulator_codebases` holds mupen64plus, Dolphin, Cemu and Eden built from source. Our patches
  live on each repo's `probes` branch; see its README.

Rules:
- Decomps are specifications, not code to transplant (DESIGN §2). The engine has its own
  modular design shared across games. Cite the decomp function a behaviour comes from
  (`// ref: ssb64 src/ft/ftphysics.c:ftPhysicsApplyGravityClampTVel`) where it helps.
- Sim math is `f32` under `-ffp-contract=off`, with no libm in sim paths. That's for our
  own determinism (replays, netplay), not for matching original hardware.
- Accuracy follows DESIGN §2.1: a threshold, not bit-exactness. Never add complexity or
  runtime cost to reproduce float quirks or UB-dependent glitches. Record the divergence instead.
- When you port or add a mod (fighter, stage, skin, music, theme art), declare attribution cards for its authors (FRONTEND §3.21, data/themes/README.md "Credits").
- Tier 3/4 facts (DESIGN §3) go in `research/<game>/claims.toml` before code relies on them.
- Game images and savestates never enter the repo. Extracted Smash assets (models, textures, sounds, music, UI art and other game files) may be used, imported and committed in the repo whenever a task needs them.
- Legal (DMCA §1201 bars trafficking in circumvention tools, and linking to them has been treated
  as trafficking): no decryption or key-handling code in the repo, no keys, and no names, links or
  how-tos for decryption tools in code, docs, comments or commit messages. Docs say only that
  game data comes from the user's own already-extracted files, never how they were obtained.
