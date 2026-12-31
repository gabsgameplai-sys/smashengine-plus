# The night pack: what only night mode uses (2026-12-30)

Night mode's own files are a separate download, `data_night/` beside `data/` (FRONTEND.md §3.10 "The night pack" for how the
app finds and reads it, tools/ship/README.md "The night pack" for how the bundles are split). This is the inventory behind
the split: what is night-only, what stays in the day bundle though night mode uses it too, and the sizes.

## What is night-only

| what | repo (tracked, `data_night/`) | checkout media (git-ignored) | in the shipped pack (macOS arm64 build of 2026-12-30) |
|---|---|---|---|
| the night-only themes (`night_only = true`): Downward Spiral DMCA, MLG 420 BLAZE IT, Rhythm Game, WEEB TRASH | `themes/<theme>/theme.toml` (+ WEEB TRASH's `look.toml`, MLG's `pack.toml`) | `themes/mlg/media` 100 files 78 MB, `themes/mlg/art` 3 files 0.5 MB, `themes/downward_spiral_dmca/media` 32 files 16 MB, `themes/weeb_trash/media` 3482 files 104 MB | MLG 105 files 40.5 MB; DMCA 33 files 12.7 MB; WEEB TRASH 6 files 71.0 MB (its pictures in `media.smpack`); Rhythm Game 1 file |
| the night victory screen's tables | `victory/night/night.toml`, `playlists.toml`, `variations.toml` | `victory/night/images` 102 files 12 MB, `jingles` 17 files 6.2 MB (both left out of bundles: leave_out.txt) | 3 files, 30 KB |
| the narrator voices (Daniel: MLG's winner lines; Fred: the night screen's fallback, left out of bundles) | `victory/voice/lines.toml` (a developer file: package_exclude.py) | `victory/voice/<voice>/` 227 files 8.1 MB | 118 files 3.8 MB (Daniel) |
| the night menu songs (`menu_music.txt`'s `night` group) | none (the table stays in `data/`) | `menu_music/steel_plant`, `tubes`, `try_it` (`.ogg` + `.jpg`): 15.2 MB | 6 files 13.3 MB |
| the content folder's songs only night mode plays | none | (the content folder, not the checkout) | `content/songs/` 74 files 120.2 MB |
| the manifest | `night.toml` (`format = 1`) | | `night.toml`, `README_NIGHT.txt` |

The pack zip, `smashengine-night-pack-<version>.zip`: 348 files, 261.6 MB of files, 261.2 MB zipped (its media is already
compressed: stored, not deflated).

**Which library songs are night-only.** By day a match plays the stage's game music or the stage's game's picked tracks
(FRONTEND §3.12 "Music (2026-12-23)"), both from the games' own data; the library's songs play only at night (the night
playlist, `content/playlist.toml`), in a night-only theme (its menu, music and victory songs), in the night victory screen
(the variations' jingle lists) and in the Rhythm Game (its charts). `ship.py night_inventory` takes a song as night-only when
every one of its users (`song_users`, as the content step) is one of those; on the 2026-12-30 content folder that is all 74
songs the bundle carried. `songs.toml` itself stays whole in the day bundle's `content/`, its night songs' files absent.

## What stays in the day bundle (night mode uses it too)

- `data/menu_music.txt` (its `night` lines name the pack's songs; the day ones stay in `data/menu_music/`: launcher, door,
  awakening).
- `data/css/bg/*.bgp`: a night-only theme's backdrop preset (Rhythm Game's `10_flame_tunnel_noir`) stays with the presets,
  a few KB each (package_exclude.py reads the night themes too, so it isn't dropped as unreached).
- `data/bumper.toml`, `data/tv/media` (the TV and its videos play by day and night), `data/ui_sfx`, the fonts.
- `content/rhythm/` (the Rhythm Game's charts and `studio.toml`: text, 0.1 MB; the song select lists a chart only when its
  song is there, so without the pack it lists none) and the track art of `songs.toml`'s `[track.*]` tables.
- The themes the README files group with the weird ones but that aren't `night_only` (Half n Half, Subspace): day themes.

## Sizes

| | before (0.3.1's macOS arm64 zip, 2026-12-27) | after (2026-12-30) |
|---|---|---|
| day bundle, zipped | 356.2 MB | 102.6 MB |
| day bundle, files | 410.5 MB | 155.4 MB (469 files) |
| night pack zip | | 261.2 MB |

## Moving a checkout's media

git moved the tracked files. A checkout's git-ignored night media stays at its old `data/` paths until
`tools/ship/night_move.py --apply` moves it (it lists without `--apply`, never overwrites). Until then the app finds the
night menu songs there (`sm_night_path` falls back to `data/`) but not the night-only themes' media; the ship step's media
copy reads either place.
