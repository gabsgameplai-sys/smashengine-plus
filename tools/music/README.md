# Music tool (songs and the theme editor)

Two local pages over your content folder, served by one server:
- **Songs** (`/`): add songs from audio files, give them a title, an artist or source, and album art, choose where each plays,
  and the themes whose menu music it is.
- **Theme editor** (`/themes.html`, "Theme editor" below): everything a theme.toml says, from the background and the Random
  button's art to the music, the sound map and the costume rules.

FRONTEND.md §3.12 "Song metadata" has the formats and the engine side. Styled like the inventory picker
(`tools/inventory/page/`).

```sh
cmake --build build-fe --target smsong          # the engine helper (loudness and checks; optional but recommended)
python3 tools/music/musictool.py                 # then open http://127.0.0.1:8737/
python3 tools/music/musictool.py --content /tmp/my_themes --port 8800 --open
python3 tools/music/musictool.py --open --themes   # opens the theme editor
```

- **`--content DIR`**: the content folder. The default is where the app reads themes: the settings file's `themes_dir`, else
  `$SM_THEMES_DIR`, else `<import cache>/themes` (cache root: `$SM_CACHE_DIR`, else `<repo>/cache`).
- **`--picks FILE`**: the stage and track picks (default `data/picks.toml`). Their game tracks are listed for overrides.
- **`--inventory DIR`**: the inventory's data (default `<cache>/inventory/data`): the stage list (`_engine.tsv`), game track
  titles and preview clips.
- **`--smsong PATH`**: the engine helper (default `build-fe/smsong` or `build/smsong`).

The server is Python's standard library only. It binds to 127.0.0.1, serves the page, and reads and writes the content
folder. It refuses writes whose `Origin` isn't local.

## What you can do

- **Songs tab.**
  - **Add songs**: pick or drop audio or video files. WAV, Ogg Vorbis and MP3 (with no video) are copied as they are to
    `songs/<id>.<ext>`. Anything else ffmpeg reads (a music video, Opus, AAC/M4A, FLAC) has its first audio stream converted
    to a stereo MP3 (`libmp3lame`, VBR quality 2) at `songs/<id>.mp3`. That needs `ffmpeg` and `ffprobe` on PATH (or
    `--ffmpeg DIR`); without them only the three native formats are accepted. Uploads are capped at 1 GB.
  - **Automatic art.** With ffmpeg, a song added without art gets one from the upload: an audio file's embedded cover, else a
    video's representative frame. It goes through the same 1:1 crop as picked art. Replacing a song's audio never replaces art
    it already has.
  - **Title and artist/source.** Enter saves.
  - **Art**: click the square and pick an image. It is centre-cropped to a square of at most 1024 px: a JPEG stays a JPEG
    (`songs/<id>.jpg`), anything else becomes a PNG (`songs/<id>.png`); a square PNG or JPEG within 1024 px is copied as is.
    ffmpeg reads WebP, GIF, BMP, TIFF, AVIF and an audio file's embedded cover; macOS's `sips` (HEIC) and then ImageMagick
    (`magick`) are the fallbacks.
  - **Starts at**: where the song starts playing in the game, as seconds (`83.5`) or `m:ss` (`1:23.5`); empty is the
    beginning. The game seeks there, so nothing is cut, and a looping song comes back around to its start. **Use playhead**
    sets it to where the preview is playing. Written as `start = <seconds>`.
  - **Ends at**: where it stops, typed the same way; empty is the file's end. In the game it fades out over its last half
    second there, or, where the song loops (the menu music, a theme track in a match, the results screen's music), goes back
    to its start with a short fade across the seam. Nothing is cut from the file (the theme editor's clip is the way to cut
    one). Written as `end = <seconds>`. An end at or before the start is refused, and so is one past the file's end (the
    engine's check, `smsong parse`, on every write); the error names the line.
  - **Night playlist**: whether the song is on it (the music page edits it). A song's `stages`, `weight`, `day` and `night`
    keys are neither edited nor read; the page keeps them in songs.toml as written.
  - **Menu music of**: the themes whose menu music it is (`menu_music`): a chip each and "+ theme...".
  - **Delete**: removes the song from the library, the night playlist and every theme, and deletes its copied files.
- **Themes tab.** The shipped themes (`data/themes`, keyed `sample:<folder>`), and a content-folder theme only where its
  folder is a shipped theme's. Each theme with its own audio files (menu music, `[[song]]` files): their title, artist, art
  (copied to `<theme>/art/`), start and end, written as `[[song]]` blocks. **Shipped themes are edited in place**, as the skin
  studio does: the change is in the repo's `data/themes/<folder>` (`git diff` shows it). A shipped theme that names a library
  song works only where that library has it.
- **Game tracks tab.** The picked game tracks (`stage_tracks` of the games whose audio plays them), with the inventory's title
  as the placeholder. A title, artist or art you set is written as `[track."<game>:<id>"]` in `songs.toml`; art is copied to
  `art/<game>_<id>.<ext>`.
- **Preview**: a song plays in the browser only when you click its play button, one at a time.

## Music

`/pool.html` (the "Music (night playlist)" link on the songs page; `--open --pool` opens it). The rule (FRONTEND §3.12 "Music
(2026-12-23)"), the same under every normal theme: **by day** a match plays the stage's game music (its picked tracks in
`data/picks.toml` by the game's odds in `data/music/game_songs.toml`, else the game's own pick); **at night** a coin toss: half
the time the game music, half the time one song of the night playlist, each as likely. An empty playlist: the game music at
night too.
- **The night playlist** (top): one list of library songs, `playlist.toml` beside `songs.toml` in the content folder
  (`version = 1`, `night = ["<song id>", ...]`, at most 32). Add any library song, remove one, move one up or down; each change
  writes the whole list, checked by the engine's parser first (`smsong parse --playlist`). An id the library lacks shows
  flagged (the engine leaves it out). Deleting a song from the library takes it off.
- **Every stage on offer**, grouped by game: its game tracks with their chance by day and at night.
- **Weird themes' set stages** (read only): each shipped weird theme with a set stage and its own `music`, its stages
  (`stage`, then `stage_alt`) and its songs, one drawn evenly per match. Edit them in theme.toml.
- songs.toml's `stages`, `weight`, `day`, `night` and game_songs.toml's `weight`, `day`, `night`, `"*"` stay readable (their
  syntax is checked) and mean nothing; the tool keeps songs.toml's as written and doesn't edit game_songs.toml.
- **The numbers are the engine's**: the server runs `smsong pool` (the content assembled as the app's, then `party_music_pool`,
  the function a match draws with) for every view and after every change. It needs smsong built and the games' data.

```sh
python3 tools/music/musictool.py --open --pool      # http://127.0.0.1:8737/pool.html
build-fe/smsong pool --content DIR                  # the same numbers as JSON (any normal --theme gives the same)
```

## Theme editor

`/themes.html` (the "Theme editor" link on the songs page). The themes on the left, each a card with its background (a
preset's colours, an image, or a video's first frame) and its Random button art; the chosen one's editor on the right:
- The list is the Themes tab's. The display name (Enter saves); **Delete theme** (a listed content-folder theme only, after a
  confirmation: the folder moves to `<content>/.trash/<folder>-<time>`; the app skips dot folders). The API
  (`POST /api/themes`, `from`) can still make a theme.
- **Background**: the five presets the engine takes (default = 10_flame_tunnel, rainbow, night = the violet flame tunnel,
  sunset = sky dawn, grid; data/css/bg, cssview.c's map), or an image or video (upload, or one of the theme's files). Only the
  five presets: the preset is a byte of the synced content table, so another would be a wire change (NETPLAY_BUILD_ID).
- **Random button art**: an image or a video (a short loop, 2-10 s, works best), Remove.
- **Music**: the menu music, from the theme's files or the song library ("song:<id>"), or an upload. A stage's music is the
  library's under every theme; a theme's `songs` offer and a featured stage's `tracks` are ignored by the engine and go on the
  next write (and are refused in a request).
- **Featured stages** (8, in order), shown first on the classic stage select. The stage list is the inventory's; "Type a
  stage..." takes any `<game>:<stage>`.
- **Sound replacements**: hit, voice, step, sfx, all, or a game's sound by its id (`melee:12034`), each an audio file.
- **Fallbacks**: for each video the theme names, its still and/or sound.
- **Costume rules** (8): colour, mode (natural, bold, force), keep shading, targets and exceptions from data/skins/labels.toml
  (a group, `group.*` or a part). A simple form: the app's skin studio (its theme tab) is the visual editor.
- **Files**: everything in the theme's folder, used or not; an unused file can be deleted. **[[props]]** are shown read only
  (kept as written); the raw theme.toml at the bottom. `[[song]]` metadata is the songs page's.
- A play button plays a sound, or opens a video in a player, when clicked; nothing plays by itself.

**Uploads** (capped at 1 GB), converted with ffmpeg by role:
- *background / random_art*: an image kept when it is a PNG or JPEG within the box, else scaled into it (1920x1080;
  random_art 640x360) as PNG (a JPEG stays JPEG). A video (or an animated GIF) kept only when it is already H.264 8-bit 4:2:0
  within the box (MP4, M4V, MOV, WebM, MKV; at most 10 min, 256 MB); anything else (HEVC, VP9, AV1, 10-bit, larger) is made
  H.264 MP4, the cheapest to decode (libx264, CRF 23, or 28 for random_art), muted, scaled into the box, cut at 10 minutes. Its
  first frame becomes a JPEG next to it and its `[fallbacks]` still.
- *a clip* (menu music, a track): a sound as on the songs page; a video kept (H.264 within 1920x1080) or made H.264 + AAC, its
  still and its sound (MP3) as its fallbacks.
- *a sound* (the sound map, a fallback's sound) and *an image* (a fallback still): as above.
- Without ffmpeg only the engine's own formats are taken, as they are.

**Clipping** (with ffmpeg). Adding a video or a sound opens the clip dialog: the file plays in the page (nothing plays until
you press play), **Set in here** / **Set out here** (or the keys I and O) take the preview's position, the In and Out fields
take typed times (`83.5`, `1:23.5`), **Play the clip** plays just the range. **Clip and add** imports only that range; **Use the
whole file** imports all of it. ffmpeg cuts the range out of the file it writes (always re-encoded as above, so the cut is
frame-accurate, not snapped to a keyframe): the engine plays the clip as its own file, with no seeking, and the file is
smaller. A file the browser can't preview still takes typed in and out points.

The clip button next to a sound or video of the theme's own re-exports a range to a new file (`<name>_clip.<ext>`); every
reference in theme.toml then names the new file, and the old file stays, marked unused in Files, until you delete it. A
`[[song]]` block's `start` is kept as written (it now counts from the clip's start). The server answers byte ranges
(`Range:`), so the page's player seeks in a theme's files. The songs page asks the same for a video it adds; an audio file is
added whole, and **Starts at** and **Ends at** play a part of it without cutting it.

The API: `POST /api/themes/<folder>/upload?role=...&name=...&start=S&end=E`, `POST /api/songs?name=...&start=S&end=E`,
`POST /api/themes/<folder>/clip` with `{file, start, end}`.

**Every theme.toml write is checked by the engine** (both pages): the new text goes to a temporary file in the theme's folder,
`smsong parse` (theme_parse, the app's own parser) reads it, and only then does it replace the old file. A theme the engine
would refuse never lands; the error (with its line) shows on the page. Without smsong the page says it isn't checked and
Python's TOML reader stands in. The engine's limits are enforced first: 8 featured stages, 32 sounds, 16 fallbacks, 8 costume
rules with 12 tags, names cut to 47 bytes, paths inside the folder. Edits replace only what changed: an unchanged costume rule
or featured stage keeps its text and comments, and so do the other keys and tables.

## What it writes

Every write is atomic (a temporary file, then `os.replace`).
- **`songs.toml`** is rewritten whole, sorted by id. Its values are kept, its comments are not. It lands only when the engine
  parses it (`smsong parse --lib` on a temporary file next to it).
- **`theme.toml`** is edited in place. Only the top-level `menu_music` and `songs` lines and the `[[song]]` blocks change (the
  blocks are rewritten at the end of the file, and on delete a song's ref leaves `[[featured]] tracks`). Everything else
  (comments, `[sounds]`, `[[costume]]`, ...) stays as written.
- **The engine's limits are enforced**: 32 songs and 32 `[[song]]` blocks per theme; 8 stages per song, 256 library songs;
  titles and artists cut to 63 bytes, on one line.
- **Imported audio** is measured with the engine's own code: `smsong gain --store`, the theme player's loudness normalisation
  (-18 dBFS, peaks under -1 dBFS). The gain goes into the import cache under the theme player's key, so the first play doesn't
  measure. The audio file itself is copied unchanged. A file the engine can't decode is refused and removed.

`smsong games [--own] [--fresh] [--store]` lists the games' own stage music as the app normalises it (FRONTEND §3.12 "Game
music loudness"): each picked track of `data/picks.toml` (`--own`: and each stage's own), played through its game's audio
adapter into a silent mixer, with its loudness, the level heard before and the gain. `--store` keeps the measures in the
import cache. Nothing plays.

**The victory songs** (`import_victory_songs.py`, FRONTEND §3.10 "The default and its songs"):
`python3 tools/music/import_victory_songs.py FOLDER` adds every audio or video file of FOLDER to the library as
`song:victory_<file name>` (converted and measured as an upload is here; ffmpeg needed), with its title, artist, `url` and
`credit` line from a `<name>.info.json` beside it when there is one. The night victory screen's default plays one of them per
match. `--content DIR` names another content folder, `--dry-run` only lists what it would add. Running it again updates the
same ids. `url` and `credit` (the now-playing card's link and credit line) are kept by every songs.toml rewrite.

`smsong check DIR` loads a folder as the app does and prints each theme's songs, and stage songs, with the library's track
overrides: the quickest way to see what the engine makes of an edit.

## Testing it

`tools_musictool` (ctest; `SMSONG=build/smsong python3 tools/music/test_musictool.py`) runs the theme editor on a temporary
folder: every key, the refusals (Python's and the engine's), comments kept, the songs page's writes checked, uploads
converted, and clipping (SKIPped without ffmpeg). `smsong parse THEME.TOML` is the engine's verdict on one file (`smsong parse
--lib SONGS.TOML` on a song library), each song's end checked against its audio file.

Never point the tool at your real folder in a test: copy the folder to a temporary one, give the copy with `--content`, and
set `SM_CACHE_DIR` to a temporary cache too.
