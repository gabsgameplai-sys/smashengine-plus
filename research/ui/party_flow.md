# Party flow: themes, stage pick, track and victory-song popups (decided 2026-09-30)

> Removed on release, still on master: mod packs, Smash Crusade (SSBC) and developer-mode streaming are described below as they were; see "Release branch" in DESIGN.md.

The menus are a meme-adjacent party experience. These are the user's decisions; FRONTEND.md §3.12 describes
the implementation (built 2026-09-30).

## Themes
- A **UI theme** is a synced room choice: background, menu music, featured stages (and featured
  tracks per stage), a victory-song pool, and jokes such as everyone in pink costumes (generated
  colours, `costume_recolor.md` on the cssmock branch), props like sunglasses on every fighter, and
  sound replacement (e.g. airhorns). Examples: "heyayaya" (rainbow background, pink clothes, the
  fabulous secret powers song), "mlg" (sunglasses, airhorn sound effects).
- Themes are **presentation only**: never physics, hitboxes or anything in the sim. A gameplay twist
  belongs to a stage the theme features.
- Themes **don't hide or rearrange characters** (for now).
- No photosensitivity toggle or local opt-out is needed yet.
- Theme content (definition, music, clips, images) lives in a **user content folder**, read at
  runtime, never in the repo (third-party audio). In netplay the room only offers themes and tracks
  every player has (as the library does for games); in developer mode the host streams them.
- Clip loudness is normalised on import.
- The **host picks the first theme** when the room is created.

## Stage select
- One player, drawn at random (from the session seed), picks the stage. Everyone else watches.
- Left: a close-up of the highlighted stage and its title. Right: the stage list, the theme's
  **featured** stages on top, the rest below in pages with arrows. "Random" is a tile.

## Popups (one player chooses, everyone sees it live)
Each has a timer (~10-15 s) and a default when it runs out (random, or "keep the menu music"), and
passes to another player if the chooser leaves. Others see "P2 is choosing...", with the options. A
**preview** button (X) plays an option on the chooser's machine only; the locked choice plays for all.
1. **Stage track:** after the stage is picked, the picker chooses one of four tracks; one option is
   to keep playing the theme's menu music. A theme can feature tracks for a stage as well as the
   stage's own.
2. **Victory song:** when a match ends, before the results, the winner picks one of several short
   meme clips. It **replaces** the game's own victory jingle. In teams, one winner (at random) picks.
3. **Next theme:** on the results screen, a loser (at random) picks the next theme. It takes over when the
   results are left (2026-10-03): the victory song and the results stay on the theme the match was played under.
- No popups after a no contest, a match quit from pause, or a one-player match.
- **For now (2026-10-02), popups 2 and 3 are off:** the victory song and the next theme are drawn at random
  with no chooser. `SESSION_CONTENT_PARTY_CHOOSE` turns the choosing back on; the stage-track popup is unchanged.
- **Backing out (2026-10-02):** B on the stage-track popup (its chooser's) returns to the stage select.
- **Game music while LOADING:** the menu music goes on and the stage's waits muted for the match (Smash 4's and
  Ultimate's adapters start it as they are built, which used to play it under the menu music, even after
  "keep the menu music").
- **Song metadata (2026-10-02):** the stage-track popup shows each song's title with its artist/source under it
  and the highlighted song's album art; songs, art and game-track overrides live in the user content folder
  (`songs.toml`, theme.toml `[[song]]`), edited with `tools/music/`. FRONTEND §3.12 "Song metadata".
- **Weird themes (2026-12-10):** a theme with `night_only = true` is offered at night only; with a set `stage` the room skips
  the stage select and goes straight to that stage (or the first of its `stage_alt` the match can be played on) with one of its set
  `music` tracks, no track popup; `[stage_mod]` darkens or tints the match scene (presentation only). The synced parts
  (night_only, the resolved stage, the tracks) ride SessionTheme and the content table (v16). data/themes/README.md
  "Weird themes"; the first one is Downward Spiral DMCA.
