# Windows build

The Windows x64 app is cross-built on the Mac with [llvm-mingw](https://github.com/mstorsjo/llvm-mingw)
(clang targeting `x86_64-w64-mingw32`, UCRT) and only run on Windows. Clang is the same compiler
family as the macOS build, so the flags the sim relies on (`-ffp-contract=off -fno-fast-math`,
CMakeLists.txt) mean the same thing on both; x86-64's SSE2 float math is IEEE single precision like
arm64's. Nothing is installed system-wide: the toolchain, the dependencies, a private rustup and every
build tree live under `$SM_WIN_WORK` (default `$SM_CACHE_DIR/build/windows`, else `/tmp/smashengine/build/windows`; about 2.5 GB).

| Script | What it does |
|---|---|
| `build.sh [toolchain deps ultx engine package]` | The toolchain (pinned, sha256-checked); zlib, zstd, libusb, SDL3 (its sources from `$SM_SDL3_SRC`, libusb linked into `SDL3.dll` for the GameCube adapter), and for video a trimmed shared LGPL FFmpeg 9.0.2 with dav1d linked in (decoders h264, hevc, vp8, vp9, av1, aac, mp3, opus, vorbis, flac, pcm; demuxers mov, matroska, ogg, mp3, wav; D3D11VA/DXVA2 hwaccels; no protocols, network, encoders, muxers, filters or devices; about a minute, intermediates deleted); `ultx.exe` (Rust, `x86_64-pc-windows-gnullvm`); the CMake project with `-DSM_FRONTEND=ON` (app, tools, tests); the zip. Each stage skips work already done. |
| `test.sh [HOST] [regex]` | Copies the test programs and the fixtures (`data/ tests/ research/ engine/render/tests/data/`) to `$SM_WIN_DIR` on HOST (default `$SM_WIN_HOST`, `C:/smashengine-build`; build with the same `SM_WIN_DIR`, which the tests bake in) and runs the ctest list there, with each test's ENVIRONMENT, SKIP_RETURN_CODE (77: SKIP, so a test without its game data doesn't count as a failure) and PASS/FAIL expressions. |
| `publish.sh [--dry-run] [--keep N] [ZIP]` | Puts the package zip where playtesters download it: `$SERVER:/var/www/dl/<secret>/` (`SERVER=user@host`: required, no default) as `smashengine-win64-<date>.zip` and `-latest.zip`, each with a `.sha256` (checked on the server after the upload). The folder's name is `$SM_DL_SECRET` or the first line of `tools/windows/.dl-secret` (gitignored). It writes only inside that folder (each file as a `.part`, then renamed; `/var/www/dl` itself must exist and belongs to another site) and deletes nothing outside it; `--keep N` prunes its own dated zips. |

The package (`$SM_WIN_WORK/smashengine-windows-x64.zip`): `smashengine.exe`, `SDL3.dll`, `ultx.exe`,
`data/`, `smcache.exe`, `smlibrary.exe`, `portraitbake.exe` (a developer build's, `SM_WIN_DEV_TOOLS=ON`, also the headless netplay peers `smpeer.exe` and `sessionpeer.exe`) and `README.txt` (the user's notes: game paths,
keys, the import cache, Zadig for the GameCube adapter). The exes import only system DLLs, the UCRT
and `SDL3.dll` (checked by the package stage), plus, in an `SM_VIDEO=ON` build (the default; `SM_VIDEO=OFF build.sh` builds without), FFmpeg's `avcodec-63.dll`, `avformat-63.dll`, `avutil-61.dll`, `swscale-10.dll` and `swresample-7.dll` (11 MB, 4 MB zipped), whose own imports are checked the same way.

Windows specifics in the code: every file of the Windows build force-includes `engine/core/sm_wincompat.h`
(CMakeLists.txt, `if(MINGW)`), which gives the POSIX calls with an exact Windows equivalent their POSIX names and
behaviour: `mkdir(path, mode)`, `setenv`/`unsetenv`, `localtime_r`, `strcasestr`, and `rename` replacing an existing file
(the C runtime's fails when the target exists). Calls without an equivalent (`alarm`, `open_memstream`, signals Windows
lacks) are guarded where they are used. The executables reserve an 8 MB main-thread stack, as macOS gives (Windows' default
is 1 MB). The Windows build has no SDL_GPU backend (`SM_GPU` off: glslang and SPIRV-Cross aren't cross-built), so it draws
with GL and the shell's animated flag background is off. The import cache defaults to `%LOCALAPPDATA%\smashengine\cache` and
replaces entries with a POSIX-semantics rename (readers open entries with `FILE_SHARE_DELETE`);
`data/` and `ultx.exe` are found next to the exe (`engine/core/sm_path.h`); `ultx` runs through
`cmd.exe` quoting. `SM_RUNTIME_SOURCE_DIR` (CMake) is the source tree path the tests read fixtures from.
