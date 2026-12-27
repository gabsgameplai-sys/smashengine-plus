# Linux build

The Linux x86_64 app is built natively on a Linux machine, driven from the development machine over ssh: the sources go over
with rsync and the machine compiles them with its own gcc against its own X11, GL (Mesa), libarchive, zstd, liblzma and zlib.
Nothing is installed system-wide and nothing needs root: a standalone CMake, SDL3 (static) and every build tree live under
`$SM_LINUX_DIR` (default `~/smashengine-perf`) on that machine. The setup is also used to measure the games on low-end
hardware (research/perf/lowend_linux.md).

| Script | What it does |
|---|---|
| `build.sh [cmake sync sdl3 engine package clean]` | Fetches CMake's Linux binary (checksum-checked; only `cmake`, `ctest` and its modules), syncs the build inputs (`CMakeLists.txt engine/ data/ tools/ tests/`), SDL3's sources (`$SM_SDL3_SRC`) and Dear ImGui's few files; builds SDL3 static with X11 + OpenGL/EGL and only the dummy audio driver (no Wayland, Vulkan or libusb); builds the project with `-DSM_FRONTEND=ON -DSM_VIDEO=OFF`, Release, target `smashengine` (`SM_LINUX_TARGETS` for more); `app/` = the stripped binary and `data/`. `clean` deletes all but `app/` and the scripts. |
| `run.sh NAME [app options]` | Runs the app silent (`SDL_AUDIO_DRIVER=dummy`) on `DISPLAY=:0`, with `XDG_*_HOME` (the app's settings, Mesa's shader cache) and the import cache under `$SM_LINUX_DIR`; stamps each log line with the time since launch and samples RSS, CPU and the GPU and CPU clocks every 0.5 s. |
| `benchsum.py NAME.csv [NAME.rss]` | Per screen of a run's stutter CSV (`$SM_STUTTER_CSV`): frames, fps, frame-time p50 / p95 / p99 / max, the sim's ms per tick, render and swap; with run.sh's samples, the peak RSS and the app's CPU. |
| `sampler.c`, `sampsum.py` | A main-thread CPU profiler for a machine with no `perf` and ptrace limited to ancestors: LD_PRELOADed, a timer on the main thread's CPU clock records call stacks; `sampsum.py` resolves them with `nm` (self and inclusive time, `--callers F`, a time window). SIGUSR1 dumps every thread's stack (`--stacks`), which diagnoses a hang. |

Linux specifics in the code: `data/` is found next to the binary (`/proc/self/exe`, `sm_path.c`); SDL's pref path (settings,
library) follows `$XDG_DATA_HOME`. GCC needed two portability fixes: `-Wpadded` is Clang-only, and C++ sees `_Static_assert`
as `static_assert`.

A target machine with a wrong clock is handled: sync copies files with the Linux machine's time (`--no-times --checksum`) so
make doesn't see every source in the future, CMake is copied the same way, and the project is configured with CMake's own
dependency scanner (`CMAKE_DEPENDS_USE_COMPILER=OFF`). `sync` leaves out what git ignores; `SM_LINUX_SYNC_IGNORED=1` sends it.
`SM_RUN_CACHE` puts run.sh's import cache on a bigger disk (a full import can outgrow a small one).
