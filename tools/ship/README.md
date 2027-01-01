# tools/ship: the shipped bundles

`tools/ship/ship.sh [mac|windows|linux|all]` builds the ready-to-ship app for each platform, with the game's data, the
bundled media and the content folder in it, and checks it. The bundles go to `$SM_SHIP_OUT` (default `$SM_CACHE_DIR/ship/`;
never the repo, which the script refuses):

| platform | what it makes | how |
|---|---|---|
| mac | `smashengine-macos-arm64.zip` (a zipped `smashengine.app`) | a Release build without the developer tools into `$SM_SHIP_WORK/mac-build` (default `$SM_CACHE_DIR/build/ship`, else `/tmp/smashengine/build/ship`); the app bundle; its dylibs copied in and relinked; signed ad hoc |
| windows | `smashengine-windows-x64.zip` | `tools/windows/build.sh` (all its stages; each skips work already done), its package folder written under `$SM_SHIP_WORK/windows`, then the media step |
| linux | `smashengine-linux-x86_64.tar.gz` | the media step on a copy of `tools/linux/build.sh`'s `app/` folder (below) |

`all` makes the three in turn. Each platform's staging folder is deleted once its archive is written (`SM_SHIP_KEEP=1` keeps
it). The script stops when less than 5 GB would be left on the disk.

## What goes in

1. **data/ as git tracks it** (with `data_night/`'s tracked files, which the night split takes out again: "The night pack" below), less `tools/package_exclude.py`'s list (unlisted themes, background presets no shipped theme
   names, developer files and test fixtures) and the `data` lines of `leave_out.txt`.
2. **The bundled media**: the git-ignored folders of `data/` in `$SM_SHIP_MEDIA_ROOT` (default: this checkout): `tv/media`,
   `menu_music`, `ui_sfx/media`, `themes/mlg/media`, `themes/downward_spiral_dmca/media`, `victory/voice/*/` (the narrator
   clips) and `themes/*/art` (a shipped theme's album art). The WEEB TRASH theme's media goes in too, but only the files its
   tables name: `art.toml`, `faces.toml`, `faces_fix.toml`, `cut.toml`, `bg.png`, and every picture, cut-out or mask those
   tables name. `SM_SHIP_WEEB=0` leaves all of it out.
3. **The content folder** as `content/`: `songs.toml` and the files its songs name (`songs/`), `playlist.toml` (the night
   playlist), the themes, and `rhythm/` (the Rhythm Game's charts, `studio.toml` and `stick.toml`). The folder is
   `$SM_SHIP_CONTENT`, else `$SM_THEMES_DIR`, else the settings' `themes_dir`, else `$SM_CACHE_DIR/themes`, as the app finds it.
4. **The slim step** on what 1-3 staged (below): the music as Opus, WEEB TRASH's photos re-saved, then WEEB TRASH's pictures
   packed into one file.

Windows and Linux keep `data/` and `content/` next to the program; the Mac app keeps them in `Contents/Resources`, its
programs (`smashengine`, `smcache`, `smlibrary`, `portraitbake`, `ultx`) in `Contents/MacOS` and the dylibs in
`Contents/Frameworks`.

**Why content/ is the content folder, not samples.** The song library (`songs.toml`), the night playlist and the Rhythm Game's
charts are read only from the content folder (`theme_user_dir`; the samples folder, `data/themes`, gives themes but no library
and no charts). So a packaged app (`sm_packaged`: its data/ found next to it, or in the app bundle's Resources) takes the
`content/` beside its `data/` as its content folder when neither the `themes_dir` setting nor `$SM_THEMES_DIR` names another.
A build tree never has one and reads the import cache's `themes/`.

**The packaged Mac app's import cache** is `~/Library/Application Support/smashengine/cache` (as Windows' `%LOCALAPPDATA%`),
unless `$SM_CACHE_DIR` or `--cache-dir` says otherwise.

## What is left out

`leave_out.txt` is the one list: add a line there to leave something else out.

- **Rhythm Game charts that are not done** (`chart` lines). Their `rhythm/<key>.toml` and the studio's `<key>.takes` stay out,
  so the song select never lists them. A chart's song is left out too only when nothing else in the bundle uses it: a stage
  pool, the night playlist, a theme (menu song, music, victory song) or a night variation's jingle list.
- **Unused victory-screen material** (`data` lines): `data_night/victory/night/images`, `night/jingles`, `data/victory/stock`. The
  night screen plays the library's songs (`song:victory_*`, `song:bump_*`).
- **The content folder's scratch** (`content` lines): its `.git` and `.gitignore`, the studio's `*.takes`, `.studio_song`, the
  theme player's loudness cache (`gain/`), backups (`*.before_*`, `*.bak`).
- **Never, whatever the folders hold** (the check step fails on them): game images, savestates, archives of game files, the
  import cache's blobs (`.smc`), settings and library files, logs and playtest notes.

## The night pack

Night mode's own files ship apart from the bundles, in `smashengine-night-pack.zip`, one name every release so its GitHub link stays the same (`releases/latest/download/smashengine-night-pack.zip`) (FRONTEND.md "The night pack";
the inventory and sizes: research/ui/night_pack.md). Its top folder is `data_night/`, which the player puts beside the
bundle's `data/` (macOS: inside the app, `smashengine.app/Contents/Resources/`; Windows and Linux: the program's folder); its
`README_NIGHT.txt` says so. Without it the app has no night mode.

- **What goes in it** (`ship.py nightsplit`, after the slim step, so the pack's files are the slimmed ones): the `night_only`
  themes' folders, `victory/night/` and `victory/voice/`, the night menu songs (`menu_music.txt`'s `night` groups, with their
  art), and the content folder's library songs (and their art) whose every use is a night one: the night playlist, a
  night-only theme, the night victory screen's tables, a Rhythm Game chart. They keep `data/`'s sub-paths; content's go under
  `data_night/content/`. The manifest `data_night/night.toml` comes from the repo. Steps 1-2 above read `data_night/` as well
  as `data/` (a checkout's media in either place: `tools/ship/night_move.py` moves it from the old one).
- **One zip for every platform** (the files are the same): written once a run, by the first platform built
  (`ship.py nightzip`); the media stored, the tables deflated. `SM_SHIP_VERSION` names it (default: `CHANGELOG.md`'s
  latest release heading).
- **`SM_SHIP_NIGHT=in`** keeps the pack inside the bundle instead (beside its `data/`: night mode out of the box) and writes
  no night zip.
- **The check** (`--night`, `--night-list`): none of the pack's files are left in the bundle and the inventory run again on the
  day bundle finds none; the pack holds exactly its list (and its manifest and README); the manifest's format is
  `SM_NIGHT_PACK_FORMAT`; WEEB TRASH's pictures are whole in it; the lists' sound files and the library's songs are found in
  either. The launch runs twice: the day bundle alone (its log says `night pack: absent`), then with the pack linked beside
  its `data/` (`night pack: found, N files`).

## The slim step (smaller bundles)

`ship.py slim` converts the bundle's staged copies only: the source media and content folder never change. `SM_SHIP_SLIM=0`
ships the originals.

- **Music as Opus.** Every `.mp3` and `.ogg` of the bundle whose audio stream is above 140 kbps is re-encoded to Opus 128 kbps
  stereo 48 kHz (ffmpeg's libopus, VBR), as `<name>.opus` in place of the original; one at or under 140 kbps stays as it is,
  and so does a clip under 8 s (sound effects). The title and artist tags are carried; cover art inside the file is not (the
  app shows the art file beside it, named in `songs.toml` or `<song>.jpg`, which ships as it was). Every list in the bundle
  naming a converted file is rewritten to the new name: the `.toml` and `.txt` files of `data/` and `content/` (`songs.toml`,
  the themes' `theme.toml` and `pack.toml`, `menu_music.txt`, the charts' `song`), a name resolved as the app resolves it.
  Nothing else changes: `start`, `end`, loops and art stay as written. The loudness gain is measured by the app from the file
  it plays (themeplay.c, keyed by its content), so the bundle ships no `gain/` cache.
- **Timing.** The app's Opus decoder (au_clip.c) drops the stream's pre-skip and trims its end by the last page's granule (RFC
  7845), as dr_mp3 drops an MP3's encoder delay and padding and stb_vorbis a Vorbis stream's: a copy starts on the same sample
  as its source (the check measures this).
- **WEEB TRASH's photos.** `data_night/themes/weeb_trash/media/img/*.jpg` re-saved at quality 92 with each file's own chroma
  subsampling (djpeg | cjpeg -optimize), kept only when smaller; the same name and size, so the grey masks in `cut/` still join
  with them (weebcut.c). A `.jpg` that is a PNG inside stays as it is.
- **WEEB TRASH's pictures in one pack.** A zip of thousands of small files extracts very slowly in Windows Explorer, so after
  the re-save every staged file of `data_night/themes/weeb_trash/media/` but its tables (`bg.png`, `img/`, `cut/`) goes into
  `data_night/themes/weeb_trash/media.smpack` and its loose copy leaves the staging folder; `art.toml`, `faces.toml`,
  `faces_fix.toml` and `cut.toml` stay loose. The pack is the files stored as they are, back to back, after a name index
  (`engine/core/sm_filepack.h`, written by `tools/ship/smpack.py`). The app opens a file missing from `media/` there
  (`smfile_read`: the loose file first, then `<folder>.smpack` beside each folder above it), so a developer checkout, which has
  no pack, works unchanged and the tools keep writing loose files. The pack is cached as `smpack/weeb_trash-<key>.smpack` (the
  key: the files' names, sizes, times and contents). `SM_SHIP_PACK=0` ships the pictures loose; `SM_SHIP_WEEB=0` leaves all of
  it out. `python3 tools/ship/smpack.py build|list|extract|verify` builds, lists, unpacks or checks one by hand.
- **The ship cache.** Each result is kept under `$SM_SHIP_CACHE` (default `$SM_CACHE_DIR/ship_cache/`), keyed by the source's
  SHA-256 and the settings (`audio/<hash>-<settings>.opus` and `.json`, `jpeg/<hash>-<settings>.jpg` or `.keep`), so a rebuild
  converts only what changed. `SM_SHIP_SLIM_JOBS` sets the number of ffmpeg jobs (default 6). Deleting the folder costs only
  time.
- **Online play.** A theme's id and its files' hashes come from its files, so a slim bundle's themes match another slim
  bundle's, not a developer checkout's (or an `SM_SHIP_SLIM=0` bundle's): players in one room should run the same kind of build.

The step writes what it did to `$SM_SHIP_WORK/slim-<platform>.json` for the check.

## The check

(The night pack's own checks: "The night pack" above.)

`ship.py check` lists each bundle's contents by kind and by folder with sizes, fails on any left-out path (`leave_out.txt`,
`package_exclude.py`, the never list), lists the charts the song select will offer, checks every library song has its file and
every sound a list names is there, and that every picture WEEB TRASH's tables name (and `bg.png`) is in the bundle, loose or in
its pack (no picture both loose and packed). With `--slim` (the step's JSON): each converted file decodes (ffmpeg, no error)
and its length is within 50 ms of its source's, no replaced `.mp3`/`.ogg` is left beside its copy, each WEEB TRASH picture with
a mask is still the mask's size, and each Rhythm Game chart on a converted song has its first beat where it was (the copy
within 0.5 ms of the source, correlation at least 0.9). On the Mac it then starts the bundled app headless (`--headless
--screenshot`, `SDL_AUDIO_DRIVER=dummy`, a scratch `SMASHENGINE_SETTINGS`, `$SM_THEMES_DIR` unset; the game data from your own
library) and reads its log: a screenshot is written, and the content folder the app scanned is the bundle's. When a menu song
was converted, it starts the app once more with `$SM_MENU_SONG` on it and `--audio-wav --shell-nav audio:4000`: the log says
the song started, and the 4 s offline render (nothing is heard) isn't silent. The Windows and Linux apps are not started;
`SM_SHIP_NO_LAUNCH=1` skips the start on the Mac too.

## Linux

`tools/linux/build.sh` builds on a Linux machine over ssh, so `ship.sh linux` needs either `SM_SHIP_LINUX_APP=DIR` (a local
copy of its `app/` folder) or `SM_SHIP_LINUX_BUILD=1` (runs the build and fetches `app/`). The bundle's `data/` is made here
from the tracked files, so `app/`'s own `data/` is replaced. Without either, `linux` is skipped with a note.

## Steps by hand

`ship.py data|media|content|slim|macdeps|check` are the steps one at a time (`ship.py` with no arguments lists them).

## The source release

`python3 tools/ship/source.py [--ref REF] [--name NAME] [--out DIR]` writes `smashengine-source-<date>-<hash>.tar.gz` (into
`$SM_CACHE_DIR/ship` by default): `git archive` of the commit, so only tracked, committed files and no history. It refuses
first when the tree holds a kind of file that never ships (ship.py's lists), a file over 16 MB, a conflict marker, a private
pattern (`$SM_SHIP_PRIVATE`, default `$SM_CACHE_DIR/ship/private_patterns.txt`, kept outside the repo), emulator patches older
than the emulator checkouts' `probes` branches (`probes/emulators/README.md`), or no LICENSE at the top (`--allow-no-license`
for a draft).
