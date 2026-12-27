# Ship plan (the player's final list, 2026-12-10)

What the shipped game contains. The engine work (every fighter of every Smash game in cross-game battles) stays as it is; what's left is
the UI, the presentation and the themes. The tone: groundbreaking features and polished UI, balanced against weird and jokey stuff.
Status notes in *italics* are the coordinator's, from what's in the repo on 2026-12-10; tick a box when an item is done.

## High-level UI

- [ ] Clean up the UI, remove unnecessary buttons.
- [ ] Proper theme selection and management.
- [ ] A better settings page.
- [ ] The high-level UI's background is always the default flag one, never the current theme's. *(the flag background exists: data/themes/flag, engine/frontend/app/flag.c)*
- [ ] Better graphics: controller icons, the games page.
- [ ] Menu music for the high-level UI, played when a game is installed.

## Day and night mode

Night mode gates the memey features and music tracks that might get a streamer copyright-struck.

- [ ] The first time night mode is clicked, a popup says so and points at the on-screen music slider for muting.
      *(built 2026-12-10, to check: app/daynight.c, FRONTEND §3.10)*
- [ ] Day and night are two buttons that set the mode (today it's a toggle), with the theme list under them for the room host.
      *(built 2026-12-10, to check)*
- [ ] By default the room shuffles and picks a random theme at the end of a match; the host can choose which themes can appear and
      whether to repeat one, like a music player. *(built 2026-12-10, to check: SHUFFLE / REPEAT and a tick per theme; night-only
      themes, theme.toml `night_only = true`, listed only at night)*

## Themes

Every shipped theme uses the standard hex grid and stage select, with the few exceptions below.

### Default themes (day and night)

They set the background and the music tracks, nothing fancy.

- [ ] SSB64
- [ ] Melee *(one exists: data/themes/melee_menu)*
- [ ] Brawl *(one exists: data/themes/brawl_select)*
- [ ] Smash 4
- [ ] Ultimate
- [x] Trophy rain, three of them (Melee, Brawl, Smash 4): that game's trophies slowly rain at random. Needs that game in the room.
      *(data/themes/trophy_rain_<game>: background trophy_rain:<game> (backdrop_trophy_rain.c), the game's menu track as
      "game:<game>:<track>" (app/gamesong.c), requires = [game]. Open: the room offers only the first 12 themes by name
      (SESSION_MAX_THEMES), so with 16 shipped, Smash 4 Trophy Rain, Subspace, Sunset and both Trains aren't offered.)*

### Special themes (special game modes; Half n Half and Subspace Army day and night since 2026-12-21, the rhythm game night only)

- [x] Half n half: pick two fighters and two stages; you swap fighters when hit from the left or the right. *(split matches,
      engine/core/sm_split.[ch]; theme `game_mode = "half_n_half"`: a 1.5x CSS box a player holding both fighters, the stage select
      picking stage 1 (left) then stage 2 (right) with an undo; research/crossgame.md §18.10; FRONTEND §3.13 "Half n Half")*
- [ ] Subspace army: fight waves of Subspace enemies. Probably the existing Subspace theme and backdrop. *(data/themes/subspace; the
      PvE enemies: research/brawl/subspace.md)*
- [ ] Rhythm game: about 9 tracks. The song select (spinning wheel, preview) and per-player judgments, score and results are built (FRONTEND.md "The Rhythm Game mode"); open: the fighters' conductor (rhythm_fight.md), netplay, the tracks themselves. *(research/ui/rhythm_mode.md, rhythm_fight.md)*

### Weird themes (night mode only)

No stage select: straight to a set stage with set music, the stage likely modified to fit the theme.

- [ ] Downward Spiral DMCA: everyone gets a suit and glasses. *(suits and glasses in matches: data/suits/, `[[props]] kind = "suit"` /
      `"sunglasses"`)*
- [x] WEEB TRASH: everyone gets an oversized t-shirt with an anime character on it (the suit logic reused), the same art beside them in the select box, per game from the user's picks (2026-12-16; tools/themes/weeb_import.py; the other games' picks still to come).
- ~~Steam Summer Sale: "discounts" on fighters on the CSS, money effects.~~ Cut by the player 2026-12-17 (placeholder theme removed; recoverable from git at commit c1965d179).
- [ ] MLG 420 BLAZE IT: everyone gets sunglasses; MLG-era sound effects in battle and on the menu. Maybe its own victory screen: the game
      ends as soon as a hit is going to KO and can't be SDI'd / DI'd out of (like Ultimate's zoom), then an over-the-top cinematic.
      *(the KO prediction exists: GameModule.ko_predict, the final blow's close-up)*

## CSS

- [ ] Finish the CSS portraits.
- [ ] Finalize the grid and the fighters' places in it.
- [ ] Finalize each fighter's rendering on the CSS.
- [ ] Small tweaks to the CSS and its animations to fit the design language.

## Stage select and victory screen

- [ ] Redesign the stage select screen.
- [ ] Redesign the victory screen, its animations and transitions. Day and night are unified on the day theme's look; night adds its
      music, extra inserts for the top-left image (like the bumper rotation's), and maybe its own transitions.

## Special events (non-special, non-weird themes)

A 1 in 10 chance that the stage select's random button is replaced by a special event that leads to a special stage or mode:

- [ ] "Unlock Tabuu": only with Brawl installed. Brawl's challenger-approaching screen as the transition, then a boss fight with Tabuu.
      *(2026-12-14: the draw, the tile and the screen are in; an ordinary match follows it. The fight is not built: special_events.md)*

Cut by the player 2026-12-17: the other special events, Boro Boro (built: a kaleidoscope stage with effects on the fighters) and the Musekinin stage
(never built). Only Tabuu stays. Boro Boro's code, theme and notes are recoverable from git at commit c1965d179 (its removal is the commit after it).

## Music adder

- [ ] Set both a song's start and its end, to clip unwanted audio. *(the music tool: tools/music/)*

## Optimization (last, after everything else)

The player's call (2026-12-17): performance work waits until the features are done. Collected here as it turns up.

- [ ] The shell's flag backdrop: about 5.3 MB of vertices a frame in one write (`flag.c` `flush_quads`). It is the largest writer to
      the GPU stream ring, which now grows by 8 MB chunks instead of dropping draws (2026-12-17; `gfx_gpu.c` `gfx_gpu_stream_write`,
      settling at 16 MB a slot in the CSS entry). Slim it (instancing, fewer quads, or a cached texture), then see whether the ring
      can go back to one chunk.
- [ ] The rest of the ring's writers at a CSS entry: the hex cells (~1.6 MB), the menu snapshot (~1.4-2 MB), text. The log names
      them whenever a chunk is added.
- [ ] The CSS TV decodes every frame while idle, although it shows a held frame every 2 s (`tvchan.c`, `video.c`): skip or drop
      picture decode while it isn't hovered.
- [ ] A player joining mid-transition rebuilds the CSS flow (u ~0.39 and ~0.71 with two pads); no visible snap seen, but it's
      redundant work.

## Maybe, if there's time

- [ ] Voxel tomfoolery (weird theme): a shader that voxelizes every fighter.
- [ ] Mixed up (special theme): fighters chopped into parts and mixed, each amalgam with moves from several fighters (like the fused /
      hybrid fighters: engine/core/sm_hybrid.[ch]).
- [ ] Skin-studio themes (weird themes).
