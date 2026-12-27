# smashengine

One engine that plays every Super Smash Bros. game: Smash 64, Melee, Brawl, Smash for Wii U and Ultimate, each
game's own rules reimplemented and checked against traces of the original running in an emulator. Fighters from
different games can play in one match, and rooms play directly between machines over the network
(peer-to-peer, rollback).

No game data is included. The engine reads your own copies of the games, already extracted to files on your
computer, and builds its caches from them on first use.

## Building

Needs CMake 3.20 or later, a C11 compiler (Clang or GCC), Ninja (recommended), SDL3, zlib, and FFmpeg's
libraries for music and video (optional). zstd is used when found. Ultimate's importer (`tools/import/ultimate`)
is a Rust crate built with Cargo.

```sh
cmake -S . -B build-fe -G Ninja -DCMAKE_BUILD_TYPE=Release -DSM_FRONTEND=ON -DSM_VIDEO=ON
cmake --build build-fe --target smashengine
./build-fe/smashengine
```

`-DSM_DEV_TOOLS=OFF` leaves out the developer tools (studios, demo drivers, lab switches), as the packaged
builds do. The packaged builds themselves come from `tools/ship/ship.sh mac|windows` (`tools/ship/README.md`);
`tools/windows/build.sh` cross-builds Windows and `tools/linux/build.sh` builds Linux.

Point the app at your games in SETTINGS > FOLDERS, or with environment variables (`SSB64_ROM`, `MELEE_ISO`,
`BRAWL_ISO`, `SM4SH_WUA`, `ULT_ARC`, or one folder with `SM_GAMEDATA_DIR`); `tools/windows/README-windows.txt`
lists the formats each game takes.

## Tests

`ctest` in the build folder runs the unit and frontend tests (`-LE emulator` leaves out the ones that need an
emulator). `tools/suite.sh` runs the per-game trace scenarios, which compare the engine with recorded traces of
the original games.

## Where things are

- `DESIGN.md`: the design and its rules (start here); `ARCHITECTURE.md`: how the games map onto one engine.
- `engine/`: the core, each game's rules (`engine/games`), the session and netplay (`engine/session`), the
  frontend (`engine/frontend`, documented in `FRONTEND.md`), rendering and audio.
- `research/`: what is known about each game and where it comes from (`research/<game>/claims.toml`).
- `tests/`: the trace scenarios. `tools/`: importers, trace tools, the suite, packaging.
- `probes/`: the probes that record traces from emulators; `probes/emulators/` has the emulator patches they need.
- `docs/`: porting guides, netplay (`docs/ONLINE.md`), fuzzing, playtests.

Super Smash Bros. is a trademark of Nintendo. This project is not affiliated with or endorsed by Nintendo.
