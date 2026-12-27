# Super Smash Bros. Ultimate probe (Switch, Eden + Skyline)

A Skyline plugin (`plugin/`, Rust, `skyline` + `skyline_smash` crates) that runs inside the game
under Eden, turns the title's attract-demo launch into the scripted VS match (or drives the menus
there, `--menu`), feeds the script's inputs and writes the `probes/TRACE.md` JSONL to the emulated
SD card. `run_probe.py` does the rest from the host.

```sh
probes/switch/run_probe.py tests/ultimate/movement_mario.txt /tmp/mario.jsonl          # one script
probes/switch/run_probe.py --session /tmp/out tests/ultimate/*.txt                     # many (one launch each)
probes/switch/run_probe.py --menu tests/ultimate/movement_mario.txt /tmp/m.jsonl       # menu route (fallback)
probes/switch/run_probe.py --headless tests/ultimate/hits_jab.txt /tmp/h.jsonl         # no window, nothing audible (Headless)
probes/switch/run_probe.py --headless A.txt /tmp/a.jsonl & probes/switch/run_probe.py --headless B.txt /tmp/b.jsonl  # in parallel (Slots)
python3 tools/tracediff.py --exact-all a.jsonl b.jsonl                                 # determinism
```

## Build this applies to

| | |
|---|---|
| Game | Super Smash Bros. Ultimate `01006A800016E000`, **13.0.2** (base `ultimate_13.0.2.nsp` plus the update in Eden's NAND) |
| Executable | `main` NSO build id `CBD5A9B56EA859BA11CA069B19B666101AE56F5A` (Eden logs it at boot; the plugin's offsets are only valid for it) |
| Executable dump | `~/emulator_codebases/dumps/ultimate_13.0.2/` (outside the repo, user-approved 2026-09-26): `exefs/` (main, sdk, subsdk0, rtld, main.npdm), the user's own already-extracted executable of the 13.0.2 update; `main.bin` flat image (text `0x0`, rodata `0x39C8000`, data `0x4F17000`) and `main.syms` (4918 exported symbols) made by `nso.py`; `main.reloc.bin` = `main.bin` with the relative relocations applied. `nro/` holds lua2cpp modules extracted by the importer lane |
| Emulator | Eden `probes` branch (`~/emulator_codebases/eden`), Qt app `build/bin/eden.app` |
| Skyline | loader `subsdk9` + `main.npdm` from `skyline-dev/skyline` release `beta` (skyline.zip), installed as an ExeFS mod in `~/.local/share/eden/load/01006A800016E000/skyline/exefs/` |
| nro_hook | `libnro_hook.nro` v0.4.0 from `ultimate-research/nro-hook-plugin` (tells the plugin when `lua2cpp_common` loads) |
| Plugins | `sdmc/atmosphere/contents/01006A800016E000/romfs/skyline/plugins/` (Skyline reads them as `rom:/skyline/plugins`) |
| Toolchain | cargo-skyline 3.5.0, `skyline-v3` toolchain (`cargo skyline update-std`); build dir `~/emulator_codebases/probe-build/switch/target` |

Downloads, the save backup and research helpers live in `~/emulator_codebases/probe-build/switch/`
(`dl/`, `save_backup/`, `venv/` with lz4/capstone/numpy, `adis.py`, `xref.py`, `xrange.py`,
`callers.py` for the dump). Nothing from the game enters the repo; `nso.py` prints names and offsets.

## Eden changes (branch `probes`)

`src/yuzu/main_window.cpp`: with `EDEN_PROBE_DIR` set, a file `shot.req` in that directory makes Eden
save the emulated screen to `shot.png` there (`dev.py shot`). Screenshots of the host window don't
work (Metal content), and Eden's own capture only renders while the Mac's screen is unlocked.
The same timer takes `mute.req` (`1` or `0`): the `audio_muted` setting set live, the file deleted, the state written
to `mute.state` (2026-11-18; the playtest's live mute, docs/PLAYTEST.md §2.3, written by tools/padrouter), and with
`EDEN_PROBE_PARK_WINDOW` (2026-11-21, the warm pool) the window is shown invisible and inert until `window.req` "show" ("Warm pool").
`src/input_common/drivers/gc_adapter.cpp`: with `EDEN_NO_GC_ADAPTER` set, Eden doesn't scan for the
Wii U GameCube adapter (otherwise it claims it through libusb at startup, whatever the input config;
`emu_match.sh --no-pads`). The trace mode and the paced null audio sink (2026-11-19) are in "Slots" below; the offscreen
platform, the window-less Vulkan surface, the draw log and SMASH_NO_HID in their own sections. Input, timing and logging
all happen in the plugin.

## Headless (`run_probe.py --headless`): no window, nothing audible

```sh
python3 probes/switch/build_headless_eden.py            # once (and after rebuilding Eden): ~1 min, needs no Eden source change
probes/switch/run_probe.py --headless tests/ultimate/hits_jab.txt /tmp/h.jsonl
```

The trace needs no rendering, only a game that keeps running, so the run is the Qt app on **`QT_QPA_PLATFORM=offscreen`** (Qt's
own offscreen platform: the Cocoa plugin isn't loaded, so no NSWindow, Dock icon or focus change can exist) with the **Null GPU
renderer** (`[Renderer] backend=2`) and the audio sink on **SDL with `SDL_AUDIODRIVER=dummy`** at volume 0 (the dummy driver
still pulls samples at real time, which the null sink does not, so the match loads). Settings are private
(`emu_bg.eden_qt_headless_config`, a muted copy of the user's qt-config.ini in the build cache, as `--bg` does).
`hits_jab` records 600 ticks in 24 s (the headed runs take ~27 s), and its trace equals the existing headed one under
`tracediff.py --exact-all` (0 of 600 ticks differ; a second headless run too).

The one Eden change it needs is `eden-offscreen.patch` (`src/qt_common/qt_common.cpp`, `GetWindowSystemInfo`): on the offscreen
platform `winId()` is not an NSView and the startup Vulkan probe (`VkDeviceInfo::PopulateRecords`) sent it `layer` and crashed;
the patch returns an empty window-system info there. **It is on Eden's `probes` branch since 2026-10-26** (commit 30ba125, "probes: Qt offscreen platform ...") and the normal
`~/emulator_codebases/eden/build/bin/eden.app` was rebuilt with it (`ninja eden`; the build directory had to be re-configured first, `cmake -DOPENSSL_ROOT_DIR=/opt/homebrew/opt/openssl@3
-DOPENSSL_CRYPTO_LIBRARY=... -DOPENSSL_SSL_LIBRARY=... -DOPENSSL_INCLUDE_DIR=... .`, because Homebrew had moved openssl from 3.6.3 to 3.5.9 under its cached paths and ninja could not link; the old
cache is at `$SM_CACHE_DIR/switch_headless/CMakeCache.txt.bak`; a full rebuild took about 25 minutes). `run_probe.py --headless` now uses that binary when it exists
(`--eden-headless` overrides) and its trace equals the scratch bundle's (`tracediff --exact-all`: 0 of 520 ticks differ on hits_jab_chain_tap). Without the rebuilt binary `build_headless_eden.py`
still applies the patch to a scratch copy of the file, recompiles that one object with ninja's recorded command, relinks the Qt app and copies `eden.app` to
`$SM_CACHE_DIR/switch_headless/EdenHL.app` (Eden's tree and build dir stay untouched).

**Since 2026-11-19 `--headless` runs in an isolated slot with the trace mode** ("Slots" below): the null audio sink instead of
SDL's dummy driver, no frame limiter, about 18 s instead of 30 s for a 960-tick script; `--shared` gives the setup described
above (the shared profile, SDL's dummy driver, the frame limiter on).

**Window check.** While a headless run is going, `winwatch` (`winwatch.c`, read-only `CGWindowListCopyWindowInfo` by PID) is
polled every 0.1 s; the run kills its own PID and fails if the process ever owns a window on screen. It also prints the most
windows it saw: 0 on every offscreen run.

What was tried and does not work (so nobody repeats it):
- **`eden-cli` (SDL3 frontend, `SDL_VIDEODRIVER=dummy`, Null renderer)**: boots, but the game hangs for good at the same place
  as the old note says (right after `InitializeSevenSixAxisSensor`, two `Unmapped Read32 @ 0xc` in the log, all guest threads
  idle, 0 FPS). Not the renderer: the same hang with Vulkan and a hidden window (below), single-core, and at trace log level.
  Cause not found (the CLI sets no `FrontendAppletSet` and has no emu thread; otherwise the same Core). Use the Qt app.
- **`eden-cli` with the Vulkan renderer on a hidden window** (`SDL_WINDOW_HIDDEN` when `EDEN_PROBE_HEADLESS` is set; `winwatch`
  saw one window, none on screen): needs two more fixes (`emu_window_sdl3_vk.cpp` passes the NSView, MoltenVK wants the
  `CAMetalLayer`, `SDL_Metal_GetLayer(view)`; and `LIBVULKAN_PATH=.../eden.app/Contents/Frameworks/libMoltenVK.dylib`), then
  runs into the same CLI hang. Only worth it if real rendering without a window is ever wanted.
- Qt offscreen without the patch: segfault in `QtCommon::GetWindowSystemInfo` at startup.
- A separate user session / virtual display: not tried (needs a second login session; the offscreen platform makes it moot).

## Slots: parallel headless runs, the trace mode, the paced null sink (2026-11-19, PB-EDEN-FAST)

**Rules for agents.** `run_probe.py --headless` (with or without `--gpu`) takes an isolated **slot** by itself: do NOT take
`/tmp/smashengine/eden.lock.d` for it and don't wait for other Edens; up to `EDEN_SLOTS` (default 3) such runs go at once, a fourth
waits for a free slot (`--slot-wait`, 30 min). The global lock and "one Eden at a time" still hold for everything on the
**shared** profile (`~/.local/share/eden`): `--bg`, the plain windowed run, `--headless --shared`, `--keep-open` research with
`dev.py`, `tools/ult_fxshot.py`, `tools/test_eden_mute.py`, an emu_match play session. Never kill an Eden you did not start (the
owner's interactive Eden is on the shared profile; a slot's Eden belongs to whoever holds that slot). `tools/ult/edenwait --slots`
lists the taken slots.

**A slot** (`tools/emu_bg.py` `eden_slot_*`) is a user profile of its own under
`~/emulator_codebases/probe-build/switch/slots/<n>/` (the Data volume, beside the shared NAND, so the clone below is a clone):
`XDG_DATA_HOME` / `XDG_CONFIG_HOME` / `XDG_CACHE_HOME` point there; the NAND is an APFS clone of the shared one (`cp -c -R`, no
blocks copied until written; re-cloned when the shared NAND's installed content changes, `nand.sig`); `keys` is a symlink to the
shared keys folder (never copied); the SD card (plugins, `smashprobe/run`, `debug.log`), load folder (Skyline's ExeFS), dump
folder, pipeline cache (its own, started empty: "Load time" below), log and qt-config.ini are the slot's own (the config is
`eden_qt_headless_config`'s with the slot's folders, no Vulkan check, no cemuhook client). `du` counts the 3.7 GB NAND clone in
full for each slot; the disk holds it once. The probe's save is restored into the
slot's NAND every run, as before. The gdb stub of `--gdb` listens on 6581 + n. The lock is
`/tmp/smashengine/eden.slot<n>.lock.d` (`pid` = the run_probe process, `eden` = its Eden, `owner` = command line and time); a lock
whose owner died is taken over only once its Eden is gone too, so an orphaned Eden is never killed by the next run. The plugin
build and its copy into the slot's SD card hold a flock on the cargo target dir, so parallel runs from different worktrees can't
swap each other's `.nro` (they did on the shared SD card). `stop_eden` kills the run's own Eden by pid only (it used to `pkill`
every eden.app process after a plain windowed run). `--slot N` picks one; `--keep-open` needs `--slot N` (or `--shared`).

**The trace mode** (Eden `probes` branch, a84ad3d): `EDEN_TRACE_FAST=1` (set for `--headless` without `--gpu` when the build has
it, `emu_bg.eden_has_fast`) skips the Vulkan check child, the Vulkan device probe, SDL video and the game list scan at startup,
and at boot forces the null renderer, the null audio sink and no frame limiter (`use_speed_limit=false`: the vsync event runs
unlocked, so the match runs as fast as the guest CPU goes). The GPU still processes the command lists (the null rasterizer
signals the fences and syncpoints the game waits on). `--gpu` keeps the Vulkan headless surface and the frame limiter (shots and
the draw log keep their timing) but also takes the null sink. `--no-fast`: a slot with the old settings (SDL's dummy driver,
frame limiter on), for comparisons. `--eden-set Section/key=value` adds settings to the slot's config (experiments).

**The null sink** (`audio_core/sink/null_sink.h`): upstream's dropped every buffer and never counted a sample as played, so the
audio-out buffers were never released and the game stalled for good at the match load (why the headless runs used SDL's dummy
driver). Each stream now queues buffers like a device and a thread consumes them at 48 kHz of wall-clock time (what SDL's dummy
driver does), so the renderer and audio out are paced as on hardware; nothing reaches the host's audio system. With the frame
limiter on it loads and traces like SDL's (jab_whiff_mario: 30 s, equal trace).

**Measured** (2026-11-19, `tests/ultimate/jab_whiff_mario.txt`, Dream Land 64, Mario vs Fox, 960 ticks; 12-core M-series, 24 GB;
times are run_probe's boot-to-done; CPU and max RSS from `/usr/bin/time -l` over the whole run_probe):

| | wall | CPU (user+sys) | max RSS |
|---|---|---|---|
| before: `--headless` on the shared profile (SDL dummy, frame limiter) | 30 s (two runs) | 29.1-33.7 s | 4.5-4.7 GB |
| null sink alone, frame limiter on (slot, `--no-fast --eden-set Audio/output_engine=3`) | 30 s | 28.1 s | 4.8 GB |
| trace mode (slot, default) | 18-20 s (four runs) | 35.7-41.9 s | 4.4-4.9 GB |
| trace mode, single-core CPU (`--eden-set Core/use_multi_core=false`) | 31 s | 33.0 s | 4.8 GB |
| 3 at once (3 slots) | 21.2 s for all three | | 6.4 GB summed (ps), free memory 76% -> 63% |
| 6 at once (`EDEN_SLOTS=6`) | 39.6 s for all six | | 7.7 GB summed (ps), free memory -> 42%, load 15.5 |

Of the 18 s, about 14 s are boot, title and match load (Eden's threads mostly wait; one or two cores busy: JIT and the game's
own loading), the 960 ticks about 3.5 s (270 ticks a second, 4.5x real time; they took 16 s with the limiter). Three slots give
3 traces in 21 s (7.1 s each) against 57 s one after another (and 90 s before the trace mode); six give 6.6 s each, the CPU is
saturated from about four, so 3 stays the default (it leaves cores for suites). Memory is not the limit: the instances' summed
resident size (ps) peaked at 6.4 GB for three and 7.7 GB for six (macOS compresses idle guest pages; the 4.5 GB max RSS of one
run counts pages touched once). Every trace of these runs equals the single run outside
`x.ultimate.atk_raw`: that field dumps raw guest heap (pointers and words past the attack data) and differs between any two runs,
the old mode's included, so no two Ultimate traces are byte-identical; all other fields of all 960 ticks match. Single-core
skips idle time but serialises the guest cores: slower.

## Load time: where boot goes, the pipeline caches (2026-11-19, PB-EDEN-LOAD)

Measured with `tests/ultimate/jab_whiff_mario.txt` (Dream Land 64, Mario vs Fox, 960 ticks), one instance, M4 Pro; seconds
from Eden's start (host times of the plugin's `debug.log` lines and the trace's growth), `wall` = the whole `run_probe.py`.

| | trace mode before | trace mode now | `--gpu` before | `--gpu` now (cold / warm) |
|---|---|---|---|---|
| Eden up, game loaded, plugin in (`smashprobe: main`) | 0.9 | 0.9 | 2.8 | 1.1 / 1.4 |
| game init until the plugin's first poll (`run:`) | 5.6 | 5.5 | 7.5 | 5.7 / 6.1 |
| startup scenes until the title (demo taken over) | 8.2 | 7.8-8.1 | 9.4 | 7.6 / 8.0 |
| match load until `match seed` | 12.5 | 12.2-12.5 | 13.6 | 11.4 / 11.9 |
| first tick | 13.2 | 12.9-13.2 | 14.0 | 12.0 / 12.4 |
| 960 ticks | 3.7 | 3.7 | 16.6 (frame limiter) | 16.8 / 16.7 |
| last tick to Eden killed | 0.55 | 0.06-0.11 | 0.6 | 0.06-0.12 |
| wall | 17.7 | 16.9-17.1 | 31.4 | 28.9 / 29.3 |

**Trace mode: the guest's own work.** `sample` of the Eden process: from 1 s to the plugin's first poll one guest core
(CPUCore_0) is busy 88% of the time, 78% of it in JIT-compiled game code and about 5% compiling it (dynarmic `GetOrEmit`);
the other cores, the GPU thread (null renderer), FS and audio sit idle. During the match load two to three guest cores run
the game's code the same way. Nothing on the host waits: the boot is the game's single-threaded start-up and loading at
JIT speed. A persistent JIT cache would save at most the ~5% compile share; Eden has no savestates. The host side was
already small (slot preparation, save restore, plugin copy: 0.1 s; `cargo skyline build` with nothing to do: 0.3 s, but
a full plugin rebuild, about 4 s, whenever another worktree built last in the shared target dir). What was cut: run_probe
waited 0.5 s after `done_<k>` and polled for it every 0.5 s (the plugin closes the trace before it writes `done_<k>`; the
wait now only covers a trace still short of its ticks), and `emu_match.py --shot` on Ultimate slept 14 s after "player
entries fixed at MeleeScene" where the first tick comes 4.6-4.9 s later (now 7 s; the windowed path itself was not run
here, headless only). The only big remaining win is fewer boots: more than one scenario per boot (proposal below).

**The pipeline caches (`--gpu` and the owner's interactive Eden; the null renderer has none).** Eden keeps two per title in
`$XDG_CACHE_HOME/eden/shader/01006a800016e000/`: `vulkan.bin`, its own (each pipeline's guest shader code and state,
appended once per new pipeline), and `vulkan_pipelines.bin`, the driver's `VkPipelineCache` (MoltenVK keeps the converted
shaders there). Below both sits macOS's Metal compiler cache. The caches ARE reused from one launch to the next and nothing
in our configs disables them (`use_disk_shader_cache` and `use_vulkan_driver_pipeline_cache` are on in every copy of
qt-config.ini, slots included). An Eden rebuild does not invalidate them: `vulkan.bin` is keyed by a constant
(`CACHE_VERSION`), the driver cache by MoltenVK's version and the GPU. What costs time:
- **Every boot builds every pipeline in `vulkan.bin`** before the game starts (Eden's design: translation to SPIR-V again,
  then the driver; the loading bar). The owner's cache holds 12232 pipelines (89 MB): 1.9 s per boot with every cache
  warm, 7.9 s without the driver cache, and 65-66 s when the Metal compiler cache is cold for the executable. That last
  one was measured twice, each time on the first boot of a copy of `eden.app` at a new path; the second boot of the same
  path took 1.9 s, and a rebuilt binary at the same path (new inode) stayed warm (so the cache follows the executable's
  path as far as these runs show; the bundle copies `EdenHL.app` and the `--bg` copy pay this once each).
- **A killed Eden could break the cache.** `run_probe.py` ends Eden with SIGKILL. A kill while `vulkan.bin` was being
  appended left a torn entry, and every later boot of that profile aborted (`std::terminate`: the loader's read past the
  end of the file threw where nothing caught it; reproduced by cutting 700 bytes off a slot's `vulkan.bin`: three
  launches, exit -6 each, timeout). A kill while the driver cache was being rewritten would have truncated it (the 7.9 s
  case). And the boot rewrote the 89 MB driver cache every time.
- **Slots were seeded with a clone of the owner's 12232 pipelines**, so every `--gpu` run built all of them (1.9 s, or
  about 65 s after a new bundle path) though one probe scenario draws about 450.

Fixes: Eden `probes` (commit "probes: pipeline caches that survive a killed Eden ..."): the loader cuts a torn tail off and
keeps the entries before it (10 ms on the reproduction; the run then traced normally), each `vulkan.bin` entry goes out in
one write, the driver cache is written to a temporary file and renamed, and it is not rewritten at boot when building
added nothing to it. `emu_bg.eden_slot_prepare`: a slot's pipeline cache is its own and starts empty (slots made before
drop their clone once, `SLOT_SHADER_LAYOUT`, under the slot lock); the first `--gpu` run builds what it draws when first
drawn (28.9 s, no slower than with a warm cache: the frame-limited ticks hide it), later runs load ~450 pipelines in 0.3 s.
A warm-up run per slot or a cache shared between slots would buy nothing measurable on top. Tried and dropped: `--gpu`
without the frame limiter (`--eden-set Core/use_speed_limit=false`) ran in 18.9 s, but the game then renders fewer frames
than ticks (the draw log's scene clock no longer advances one second per 60 frames), so draw logs and `--shot-at` keep the
limiter. Every trace above equals the first trace-mode run outside `atk_raw` (the PB-EDEN-FAST comparison: all fields of
all 960 ticks), `--gpu` runs and the new run_probe included; `sp_fox_ground` from the new and the old run_probe agree too.

**Proposal (not built): several scenarios per boot.** In trace mode 13 of the 17 s is boot (8 s to the title) and match
load (4.4 s), all guest work. The menu route already restarts a match from the pause menu between scripts with the same
fighters and stage (`--session --menu`); a demo-route equivalent (back to the title, take over the demo again with the next
script's fighters and stage) would cost the match load plus a few seconds instead of 13 s per further scenario.

## Warm pool: a match held at its start (2026-11-21, PB-WARM-POOL; docs/PLAYTEST.md §11)

The playtest launcher keeps the next fighters' Edens booted, each waiting at its match's start, so the next session starts at
once. What the probe side does and what was measured:

**Where an Ultimate playtest boot goes** (play route, `emu_match.py ultimate --headless --park`: the offscreen Qt app, null
renderer, frame limiter on; seconds after Eden's launch, from the time each line first shows in the plugin's debug.log, which
`--park` prints as `park: boot: ...`; three runs, machine load 5-7):

| step (debug.log line) | s |
|---|---|
| Eden up, plugin loaded (`smashprobe: main`) | 1.1-1.2 |
| game init until the system scenes (`scene+ [SystemInitSaveScene ...]`; lua2cpp_common loads right after) | 5.7 |
| system scenes (save init, startup, save load: polls 3 to 114, 1.9 s at 60 frames) until the title (`scene+ [TitleScene`) | 7.6-8.7 |
| demo taken over, match built (`launch taken over`, `player entries fixed at MeleeScene`) | +0.1, +0.2 |
| match load until the first fighter frame (`park: waiting`) | 12.7-14.8 |

emu_match's own setup before the launch is 0.05 s (plugin up to date, slot ready). A windowed session on the shared profile adds
the pipeline build of its 12232-pipeline cache (1.9 s warm, "Load time"). Nothing here is a menu or input wait the probe could
skip: the demo route already takes the title's first idle frame (6 frames after it appears), and the rest is the game's own
start-up and loading at JIT speed ("Load time": one guest core busy). The system scenes load the save, which the match needs.
Cut without a pool: smdev's fixed 0.5 s wait for the router before starting the emulator (now: until the router's control port
answers, a few ms; every game's sessions). Everything else is the pool's job.

**The hold** (`plugin/src/park.rs`, run flag `park`): the first `sys_line_system_control_fighter` call of the match writes
`sd:/smashprobe/parked` and sleeps in 20 ms steps until `run/park.go` exists, then returns into the frame. Checked: a traced run
(`run_probe.py --headless --park-secs 20 tests/ultimate/jab_whiff_mario.txt`) equals a cold one under `tracediff --exact-all
--ignore x.ultimate.atk_raw` (960 ticks, 0 differing; without the ignore only that field differs, as between any two runs).
Claim `ult.probe.park-match-start`. A held headless Eden used 2.8 s of CPU in 10 s (about a quarter of a core: Eden's own
threads, the null sink's pacing) with 2.2-2.4 GB resident; the CPU total of the 20 s-held trace run was the same as the cold run's.

**Pool slots** (`tools/emu_bg.py` `eden_pool_slots`, default 3-5; `EDEN_POOL_SLOT_BASE` / `EDEN_POOL_SLOTS` move them, e.g.
to a spare slot while a pool runs on 3-5): isolated profiles like the trace slots, numbered above them; `emu_match.py --park`
takes the first free one (waiting at most 20 s, for a slot being freed), refuses with 20 GB or less free on their volume, writes
`--slot-file` (slot, probe folder, Eden pid) for smdev, and ends by itself when its parent is gone. Its log is
`/tmp/smashengine/emumatch/ultimate.slot<n>.log` (every slot run now has its own).

**The windowed pool stuck "loading forever" (2026-11-21, PB-POOL-FIX).** The owner's first windowed pool session: the pooled
Edens took 39 s and 126 s to "park: ready" (headless: 13-15 s), one crashed 2 s after its launch, and a session taken while its
Eden still booted sat on a loading emulator. Where the time went, from emu_match's own step times: the plugin came in at 26.6 s
and 112.3 s after the launch (headless: 1.1 s), and from there on every step took what it takes headless (system startup +4.9,
title +6.9, first fighter frame +12.2 s). So the game ran at full speed once it started; everything was lost before it, in
Eden's build of the 12232 pipelines of the seeded cache, that is in macOS's Metal compiler cache, which was cold:
- **The Metal compiler cache is per bundle identifier and per concurrent process.** It lives in
  `$(getconf DARWIN_USER_CACHE_DIR)/<bundle id>/com.apple.metal/` and a second process of the same identifier running at the
  same time gets its own file (`functions1.data`, `libraries1.data`, then 2, 3, ...), built from nothing. The pool ran every
  slot from one bundle (`com.yuzu-emu.yuzu.pool`) and booted three at once: after that session its cache held four sets of
  files, each a partial build. Which one a boot got depended on how many pooled Edens were up, so most boots compiled the
  pipelines again (65-110 s, more with three compiling at once).
- **Not the parking.** The `qt.gui.metal: Timed out waiting for display lock` lines are two per launch, at the swapchain's
  creation, and the post-plugin step times above equal the headless ones: the parked window presented at full speed. But the
  off-screen park did not hide the window: macOS keeps a titled window partly on a display, and both pooled windows sat at
  x = 2520 on the 2560-point display, a 40-point strip on screen (read-only `CGWindowListCopyWindowInfo`).
- **The crash** (`.ips` report, 2026-11-21 12:08): SIGABRT in `GameListWorker::ProcessEvents` (a `std::mutex::lock` throwing
  while the game list reloads at boot, "Change detected in the games directory"), an Eden race unrelated to the pool; the boot
  watch below relaunches such a boot.
- **The launcher**: Start pressed again replaced the queue without stopping its warm items, so their smdevs went on holding
  slots (Captain Falcon's Eden stayed parked in slot 3 for the rest of the session, no item knowing it), and nothing showed how
  far a boot was.

Fixes and what they measure (one Eden at a time, spare slot 6, machine load 7-8 while the owner's two parked Edens ran):
- **One bundle per slot** (`emu_bg.eden_pool_slot_bundle`): `EdenPool-slot<n>.app`, a copy of the pool's Eden with the bundle id
  `<id>.pool.slot<n>`, at a path that never changes (refreshed only when the Eden binary does). A slot runs one Eden at a time
  (its lock), so it always gets the first cache file of its own identifier. A slot's first boot: 72.4 s to the plugin, 84.8 s to
  ready; every boot after it: plugin 3.5-4.3 s, ready 14.3-16.1 s (five boots), the same as headless. Seeding a new identifier's
  cache with copies of a warm one (eden.app's) did not help (72 s): the cache is built once per slot.
- **The warm-up** (`emu_match.py ultimate --prewarm`): each pool slot whose cache is cold (no `metal.warm` in the slot's folder,
  written when a windowed boot of the slot's bundle gets to the plugin, i.e. past the pipeline build; removed when the bundle is
  refreshed) is booted alone until its pipelines are built, then ended: 6.5 s for a warm slot, about 75 s for a cold one. The
  launcher runs it when the pool is turned on, before a fighter is picked, and stops it when a queue starts.
- **The boot watch** (`emu_match.py` `Park`): an Eden that dies, or is not at the match's first frame 90 s after its launch (240 s
  on a cold slot; `--boot-timeout`), is killed by its exact pid and launched again in its slot, once; a second failure ends
  emu_match (exit 3). Each boot step is printed as it shows (`park: step NAME T s`), so the launcher can say where a boot is.
  Checked windowed on slot 6 with a frozen first launch (`EMU_MATCH_TEST_BOOT=stall`, `--boot-timeout 30`): killed at 30 s,
  the relaunched Eden ready 15.3 s later.

**The window** (`eden-window-park.patch`, Eden `probes` commit f7129ff, `build_pool_eden.py`): a windowed pooled Eden needs a window
that exists and presents but is never seen until its turn. Ruled out: Qt's offscreen platform (fixed for the process, so never
promotable to a window), a hidden launch (`open -j`: Eden crashes at its first frame, tools/emu_bg.py) and the first park, the
window moved 400 points right of every display (0cc075e: macOS kept 40 points of it on screen, above). Now, with
`EDEN_PROBE_PARK_WINDOW`, the main window is shown at its restored geometry (the emulator frame of the playtest layout) with
opacity 0, transparent for mouse input (`Qt::WindowTransparentForInput`), never focused or activated
(`Qt::WindowDoesNotAcceptFocus`, `WA_ShowWithoutActivating`, the LSUIElement bundle launched with `open -g`), all set before its
first `show()`, and ordered behind every window (`lower()`). `window.req` "show" makes it an ordinary window with Eden's own
sequence for leaving full screen (`hide`, the flags cleared, opacity 1, `showNormal`, `raise`, `activateWindow`) and writes
`window.state` ("shown X Y W H"). Measured on the owner's display, read-only (`winwatch --visible`, every 0.1-0.2 s, the Eden to
be killed by its pid the moment a window of it could be seen): on screen at opacity 0 from its first frame on, never visible,
across ten parked boots; frames keep presenting while parked (the boot steps above at headless speed; after a go without the
show, two emulated-screen shots 2 s apart differ and show the running match on Final Destination). The audio boots muted
(`audio_muted` true; volume 0 with `--mute`) and is unmuted only at the go. The show itself was not run here (it would have put a
window on the owner's screen): docs/PLAYTEST.md §11 says how to check it. `build_pool_eden.py` compiles main_window.cpp (from
the tree when it has the current park, else patched; a tree with only the old park is refused) with ninja's recorded command
and relinks into `$EMU_MATCH_CACHE/build/EdenPool.app` (`--out` for another path; it refuses to replace a bundle an Eden runs
from), leaving Eden's build dir untouched; `emu_bg.eden_pool_bundle` takes EdenBG.app instead once eden.app has the current park
(`ninja eden` on the probes branch), `EDEN_POOL_BUNDLE` overrides both. The pool's offscreen runs use the same binary, run
directly. The match after the go is the cold start's: rechecked 2026-11-21 (`run_probe.py --headless --park-secs 20
tests/ultimate/jab_whiff_mario.txt` against a cold run, `tracediff --exact-all --ignore x.ultimate.atk_raw`: 960 ticks, 0
differing).

Open: the show on a real display (the window's frame, raise and focus; docs/PLAYTEST.md §11), a hold of many minutes with the
Vulkan presenter and the audio renderer running, Mission Control (an opacity-0 window of an agent app may still get a blank
thumbnail there).

## Run flow

1. `run_probe.py` builds and installs the plugin, restores the save (`save_backup/`, taken before the
   first probe run), writes `sdmc/smashprobe/run/` (`args.txt`, `script_<k>.txt`, and for the demo
   route the flag `demo` and `vs_patch.bin`; for the menu route `menu.txt`, `rematch.txt`) and boots
   `eden -g <nsp>`.
2. The plugin (`state.rs`) reads them; without `args.txt` it stays in research mode (`dev.py`).
3. Demo route (default, below): on the first idle-title frame the plugin launches the attract demo
   and turns it into the scripted VS match. Menu route (`--menu`): `pad.rs` plays `menu.txt` through
   player 1's pad (the `[pre]`, `[stage]`, `[p1]`, `[cpu_token]`, `[cpu]`, `[post]` sections of
   `menu_ultimate.txt`), waiting on scene registrations where it can.
4. The match loads; the plugin pins the match seed, then traces from the first fighter frame.
5. After `ticks` records it writes `done_<k>`; `run_probe.py` copies the trace out and kills Eden.
   Demo route: one Eden launch per script. Menu route with `--session`: scripts with the same
   fighters and stage share a boot, the match being quit from the pause menu and restarted
   (`[rematch]` + `[p1]` + `[post]`) between them.

Timing on this Mac (the match itself runs near full speed):

| | per 960-tick script | per 600-tick script |
|---|---|---|
| demo route (default) | **~33 s** (boot ~10 s, title + launch ~2 s, loading ~5 s, 960 ticks ~16 s) | ~27 s |
| menu route | ~72 s (boot and menus ~40 s) | |
| menu route, further scripts in a session | ~45 s | |

## Demo route (default)

Left idle, the title plays the intro, the how-to-play video and then random CPU demo battles (like
Smash 4). The demo launch goes straight from the title into the in-game sequence, no menus; the plugin
triggers it on the first title frame and makes it the scripted VS match (`plugin/src/direct.rs`).
Traces through this route equal the menu route's exactly (`tracediff.py --exact-all`, 0 differing
fields for movement_mario, movement_fox and hits_jab, whose falling jab damage shows stale-move
negation), and two runs of each agree.

**Title state machine** (the TitleScene object, found by hooking its handlers):
- Handlers are member-function pointers stored in the scene object by main+0x2363468: +0x30
  main+0x235A700, +0x40 0x235AA10, +0x50 0x235AA20, +0x60 0x235AA60, +0x70 0x235BF10, +0x80 0x235C110,
  +0x90 0x235C310, +0xA0 0x235C690, +0xB0 0x235C920 (index k at +0x30 + 0x10·k).
- +0x10C is the state; +0xC0 + 4·state the handler index for it; +0x114 counts frames in the
  current handler. Seen: 3 idle title ("Press any button"), 5 how-to-play video (after ~145 s),
  6 attract demo (after ~90 s more).
- Handler 6 (main+0x235C310) launches the demo on its first frame (+0x114 = 0, path at
  main+0x235C3E8): it writes 0x01010000 to the mode word (below) and calls the scene manager's
  sub-scene change, main+0x3725D20(manager, next = "IngameCallSequenceScene", previous, parameter),
  with the parameter's +0x50 = 0x01010000 as well.
- Trigger: `title_idle` (inline hook at handler 3's entry, main+0x235AA60) sets
  +0xC0 + 4·state = 6 and +0x114 = 0 on the first idle-title frame; the next frame runs the launch.
  This is ~2 s after boot (poll ~120); nothing earlier is needed.

**Scene names**: the scene framework passes names as {u32 hash, u32 length, char[64]}, hash
FNV-style: h = 0x811C9DC5, then h = (h·0x89) ^ c per byte (main+0x2360314).

**Game mode word**, main+0x53050F0 (u32): 0x01000000 at the title, 0x01010000 in the attract demo,
0x02010000 in a Smash (VS) match (the Smash menu writes it); main+0x53050F0+0x32D8 is 0x101 in VS and
0 in the demo. The match builder (main+0x1787830) and the rules read it.

**Takeover** (`demo_change`, inline at main+0x3725D20 when called from main+0x235C54C with
"IngameCallSequenceScene"), before the in-game sequence builds the match:
1. apply `vs_patch.bin` to the game-settings global (main+0x52C5180): every byte where the menu
   route's global, at its own hand-over to the match (the same call, from the character select),
   differs from the global at the title's demo launch, minus the menu route's live heap pointers
   (character-select UI objects). This carries the mode word 0x02010000, +0x32D8, the rule set and
   the stage select's results. It is made from the game's memory, so it lives outside the repo:
   `run_probe.py` makes it once (`make_vs_patch.py`: one menu run with a dump at the hand-over, one
   demo run with a dump at the launch; ~75 s) into `probe-build/switch/vs_patch.bin`;
2. write each player's character-select records from the script (`write_records`): record i at
   settings +0x43620 + 0x1C8·i and a copy at +0x444C0 + 0x240·i, each with the fighter's
   `hash40("ui_chara_<name>")` at +0x8 and +0x10, each followed by (fighter kind + 1). So the patch
   is not tied to one matchup (Fox/Mario through a patch made from a Mario/Fox menu run matches
   the Fox/Mario menu route exactly);
3. set the scene parameter's mode (+0x50) to 0x02010000 as well. (With the parameter left at the
   demo value the traces are identical too, but the match then ends the demo's way.)

**At the MeleeScene change** (`demo_melee_scene`, main+0x3725D20 with "MeleeScene", after the
in-game sequence built the match descriptor and before anything loads): the demo's own setup leaves
values in the player entries (melee settings +0x5B0 + 0x260·i) that the character select doesn't:
the plugin rewrites each entry's `ui_chara` hash40 from the script (an empty slot gets 0) and zeroes
entry +0x228 (per-slot values 1, 2, 3 in the demo, 0 after the character select).

**VS-rule differences restored**, and how they were checked:
- The mode word (demo 0x01010000 → VS 0x02010000) and +0x32D8 (0 → 0x101), from the patch. Stale-move
  negation follows them: in hits_jab Fox takes 2.772, 2.4024, 2.1768, 1.9752, 1.7960 % from five first
  jabs (1.05 fresh bonus, then staling, x 1.2 for 1v1), the same on both routes.
- Rules, stage and items: the patch carries the ruleset (2:30 time, from the save) and the stage
  select's results; items are off the same way on both routes ("Items and the 1v1 multiplier"); the
  demo's own rules (items "highest", random stage and fighters, no time limit) are gone. A trace
  script's `stage` other than `end` is written as in play mode below (`direct.rs play_stage`; the
  Final Destination traces leave the patch's settings untouched): `tests/ultimate/platforms_jostle_mario`
  on Battlefield, where the default seed puts player 1 on spawn 1 (x 40, the right platform).
- Player entries: `ui_chara` hashes and +0x228 (above).
- Checked by dumping the melee settings (+0..+0x2000) at tick 0 on both routes: they now differ only
  where two menu runs also differ (+0xC8 the game's own seed copy, +0x478 the randomly picked music,
  +0x462/+0x483/+0x531 heap pointers, +0x4D0).
- Not restored: the in-game sequence object itself is the title's, not the Smash menu's. After a
  match it goes through sudden death and the results screen and then shows a black screen (it has
  no character select to go back to). Not needed: each script gets its own launch.

## Play mode (`tools/emu_match.sh`, probes/TRACE.md §4)

The run flag `play` (sd:/smashprobe/run/play, next to `demo`) makes the plugin set the match up on
the demo route and then stay out of it: phase `Play` from boot, so the host pad passes through
`h_full` (and `fim` writes nothing), the CPU-control hook leaves the AI alone, the tracer never
starts, and `seed=keep` leaves the match seed. Player 1 is Eden's player 1, player 2 the CPU the
patch makes. What else it writes, at the MeleeScene change (`direct.rs play_rules`):

- `stage <name>`: melee settings +0x450 the StageID (names.rs `stage_name`) and +0x458
  `hash40("stage/<name>/normal")`. Checked on Battlefield (id 0) and Final Destination.
- `time <minutes>`: +0x78, frames (minutes x 3600). Checked: a 4-minute match.
- The character select's ui_chara names differ from the kind names for three fighters (`popo` →
  `ice_climber`, `eflame` → `flame_first`, `elight` → `light_first`; ParamLabels); `write_records`
  and the MeleeScene fix use the select name.

Tried and dropped (the match then never leaves its loading screen, 0 FPS): a third fighter written
into its player entry alone (kind +0x8 and type +0xA at the MeleeScene change; it needs the records:
"More than two players" below, traces only so far), and a colour byte at entry +0x9. Not done: the CPU's
level. Stocks: below, "Stock matches" (traces and play mode alike).

Eden's null audio sink (`output_engine` 3) stalls the game at the same point, the match loading
forever; `emu_match.sh --mute` keeps the output engine and mutes it at volume 0 instead.

## Human player 2 (play mode, `--human 2`; claim `ult.probe.human-player2`)

`smdev verify ultimate ... --human-port 2` ("P2 is pad 2" in the launcher) makes Eden's player 2 a human on
the router's pad 2, like SSB64/Melee/Brawl. The default (no flag) is unchanged: player 2 is the demo's CPU.
`emu_match.py ultimate --human 2` writes a `human 1` line (0-based port) into the match script, and:

- **Eden's input config** (`emu_match.py ultimate()`, our private `CACHE/eden-padrouter-config`, never the user's):
  with `--padrouter` player 2 (`player_1_*`) is a Pro Controller (`player_1_type=0`, `player_1_connected=true`) bound
  to the router's DSU pad index 1 (`pad:1`, the same cemuhookudp bindings as player 1's `pad:0`,
  `eden_padrouter_bindings(dsu_port, pad)`). Without the flag `player_1_connected=false`, as before. Eden's UDP
  client asks the router for all four pads; the game reads it as `nn::hid::GetNpadState(NpadFullKeyState*, id 1)`.
- **The player entry** (`direct.rs demo_melee_scene`, play mode only, after the demo's setup): the demo's CPU entry
  differs from the human entry 0 in these words (entry = melee settings +0x5B0 + 0x260·i; human / CPU, measured
  Fox vs Mario): +0xA type 0 / 1; +0x1C, +0x40, +0xA0 controller 0 / -1; +0x48 1 / 0; +0x78 0xFF / 0x15FF (CPU level
  word); +0xA4 0x10001 / 0x01010000; +0xC, +0x10, +0x14, +0x24 are slot numbers. Setting only the type to 0 gives
  a human entry the game does not read a controller for: Mario stood still for the whole match although Eden's
  id 1 delivered the pad (run2). Setting the type and the words above (+0x1C/+0x40/+0xA0 = the port index, +0x48,
  +0x78, +0xA4 copied from entry 0) makes the entry a controller-driven player (runs 4, 5). Which of the words is
  the one that matters is not bisected (one of the three -1 words is almost certainly the controller index).
- **The match still loads** with three entries' types [0, 0, 2, 2]; the two-player count and the 1v1 multiplier are
  unchanged (CPUs counted before too).
- **Evidence** (`playlog` lines in debug.log every 15 polls when the script has a human port): the entry types, the
  last raw `GetNpadState` of ids 0 and 1 (reads/buttons/left-stick x), each fighter's x, y and status. With a fake
  scripted pad on the router's port 2 (padrouter `--fake`, 3 s stick right, 3 s neutral, 3 s stick left, looping;
  pad 1 idle; router ports 26770-26772) Mario (player 2, human) walks right while id 1 reads buttons 0x40000 /
  lx +25813 (x 29.2 -> 41.8, 0.5 -> 85.5, status 1 = walk) and left while it reads 0x10000 / lx -25422 (x 19.3 -> -45.7),
  standing (status 0) in the neutral phases; Fox (pad 1, idle) only moves when Mario pushes it. The default run
  (no `--human`) logs types [0, 1, 2, 2] as before.
- Not done: Smash 4 (`--human-port 2` there still leaves the emulator's P2 a CPU); the CPU's level.

## Stock matches (a script's `stocks N`; claims `ult.probe.stock-match`, `ult.info.standing`)

The save's rule set is timed (2:30). A script's `stocks N` makes the match a stock match, in traces and in play mode:

- **The rule set** (`rules.rs rules_apply`, the hook that already turns the items off): before the in-game sequence applies the
  rule set (main+0x1785D30 from main+0x2310C70) the plugin writes its rule (+0x3: 0 time, 1 stock, 2 stamina) = 1, its stock
  count (+0x8) = N and its time limit (u16 +0x6, seconds; 0 none) = the script's `time` or none. The function derives the melee
  settings from them: +0x32 the rule, +0x7C the stock count (0 under the time rule), +0x78 the time limit in frames.
- **Each fighter's stocks**: the player entry's signed byte +0x18 (settings +0x5B0 + 0x260 i), which the character select writes
  from the rule and the timed menu run behind the VS patch left at 0. The battle's setup hands it to the fighter information's
  stock setter (main+0x14EC384 reads it as [x26 - 0x240], x26 = settings +0x808 + 0x260 i; the setter main+0x6600F0, vtable slot
  +0x28, stores min(n, 99) at [obj + 0xF8], the info pointer being obj + 0x20). With the settings alone the information said 1
  stock (0 after the first KO, which ended the match). `direct.rs demo_melee_scene` writes N there for every scripted fighter.
- **The check** (`trace.rs start_match`): the settings' rule 1 with N stocks and each fighter's information at N, or the run fails.
- **The record**: for a stock script each fighter's `x.ultimate` gets `stocks` (the information's +0xD8) and `standing` (+0x370,
  the value Lucario's aura and Joker's handicap read; FighterManager `*(*(main+0x52B94F8))` +0x20 + 8 entry -> +0xF8). Timed
  scripts are recorded as before.
- **Two humans.** The game keeps the standing between human players only: with the demo's CPU as player 2 it stays 0 for both
  (an exploration run, Lucario KO'd twice). A trace's `human 1` makes player 2 a human entry (NOTES "Human player 2"); for
  a trace it needs Eden's player 2 connected (`run_probe.py --eden-set Controls/player_1_connected=true --eden-set
  Controls/player_1_type=0`: without it the match halts at the controller prompt, the trace stops near tick 210), and the input
  mapping hook (`pad.rs fim`) writes its controller from the script's port-1 lines as it does port 0's (no CPU block behind it).
  Its record shows the pad a tick late (`buttons` 0x8000 from 218, port 0's from 217); its status acts on it as port 0's does.
- **KOs**: `place <tick> <port> 0 -260 1` puts a standing fighter below the blast zone (Dead the next record); a stick down a
  few ticks after Rebirth drops it off the platform. The victory screen (both fighters DEMO) comes some 25 .. 45 records after the last
  stock's KO (below, "The match's end").
- **Finding the writer of the standing**: a `--gdb` write watch on `M/+52b94f8/*/*/+20/*/+f8/*/+370 4` at a tick after a KO
  stopped at main+0x1581FE8 (the field is scratch for the step's float temporaries too: many hits a frame), the match's step
  that computes every player's target (research/ultimate/claims.toml ult.info.standing).
- **The last stock**: Dead (one record), then Standby with 0 stocks and no revival; the victory screen 27 records after the KO's
  (stock_jack_rebel: Dead 1401, Standby 1402 .. 1427, both fighters DEMO from 1428, the loser at (1100, 0, 300)); Joker's
  gauge 0 from 1402.
- **The match's end** (PB-W-GAMEEND, claim `ult.rules.game-sequence`; tests/ultimate/stock_last_place.txt): GAME! shows at the KO (the
  sign zooming in on the first Standby record after a placement KO; after a hit that KOs, the final blow's close-up comes during the
  stop and GAME! before the blast). Records are fighter frames, not screen frames: under GAME! the game slows the fighters, so a stock
  script's debug.log has `rec: tick T poll P (+d)` for every record that did not come one poll after the last (`trace.rs on_tick`):
  the close-up's stop 8 polls a record, then 4 polls a record for the last 25 records, then ~150 polls (an ink wipe, the series card)
  before the first DEMO record. Hence the 27 records of stock_jack_rebel against 43 for a placement KO at 200 (17 at full pace first).
  The victory screen: the winner at (0, 0, 0) in win_N (win_N_wait 130 records later), the loser at (1100, 0, 300) in lose. Frames:
  `--headless --gpu --shot-at` (the shots are of the screen when the trace reaches the tick). With three players an eliminated one stays in Standby while the match goes on (stock_three_standing).
- **More players** (below): the standing counts an eliminated human (its score 0); the CPU mark is the fighter entry's byte
  +0x34 (1 for a CPU; +0x5920 is 6 for every player). A stock script's records carry both bytes as
  `x.ultimate.standing_marks` [+0x5920, +0x34] (FighterManager +0x20 + 8 entry; `rules.rs entry_obj`).
- **Play mode** with `stocks` (`emu_match.py ultimate --stock N`): the same two writes as a trace's (`stocks:` and `rules:` lines in debug.log), and a stock
  script's play log (`playlog` every 15 polls, now also without a human port) shows each fighter's stocks left. Checked
  (2026-12-09, Mario idle on the router's fake pad, `padrouter --fake idle` on ports 27990-27992, Fox the level 9 CPU, 2
  stocks): both start at 2, Mario's first KO Standby with 1, the revival platform, his second KO Standby with 0, and the
  match's end (both DEMO, Mario at (1100, 0)) about 14 log lines (~210 polls) later: a CPU's hit KO, where the trace's
  placement KO took 27 records (the final blow's slow zoom: polls are screen frames, records fighter frames; see "The match's end").
- Recordings: tests/ultimate/stock_lucario_aura.txt, stock_lucario_ahead.txt, stock_jack_rebel.txt, stock_three_standing.txt
  (their headers give the run_probe line).

## More than two players (traces; PB-W-U-STOCKEND)

A script's third and fourth `fighters` play: `direct.rs write_records` copies player 2's character-select records (the
patch's, the demo's CPU: +0x43620 + 0x1C8 i and +0x444C0 + 0x240 i, whole) to the player's own before writing its fighter.
The patch, made from a two-player menu run, marks records 2 .. 7 empty (+0x0 = 3); with the copy the in-game sequence makes
the players CPUs (entry types [0, 1, 1, 2] with three) and the match loads as any other (`1v1: setup counts 3 players`, the
1v1 multiplier 1.0). `human <port>` makes any of them human as it does player 2, with Eden's player connected
(`--eden-set Controls/player_2_connected=true --eden-set Controls/player_2_type=0` for player 3; `player_3_*` for 4). In a
trace the probe's CPU hook holds a CPU still. Records are written for every fighter in port order. Seen: Mario, Fox, Link,
Pikachu (three humans and a CPU) on Final Destination, 1000 ticks; Mario, Fox, Link (three humans) for 2000
(tests/ultimate/stock_three_standing.txt). Not tried: other stages, a team battle, play mode (`emu_match.py` still takes two).

## Place (the playtest's reposition; `plugin/src/place.rs`, claims `ult.playtest.place-*`, docs/PLAYTEST.md "place")

Every fighter to its mark (data/playtest/marks.toml `[ultimate]`), standing, speeds zero, facing set, as Melee's and Brawl's probes
and our app (`sim_place_fighter`) do. Two triggers, both off unless the run asks for them (a trace without them is unchanged:
sp_samus_grapple and ledge_grab recorded before and after, every field equal outside `x.ultimate.atk_raw`):
- **play mode with the router** (`emu_match.py --padrouter`): `run/place.txt` holds the marks (`x,y,facing;...`); the plugin has no
  socket, so `emu_match.py`'s `PlaceBridge` thread holds the router subscription for it (a `PL_ROLE_EMU_CPU` client, as
  tools/padrouter/prcpu.c) and writes the count of place commands since it subscribed to `smashprobe/place.seq` (the SD card's,
  renamed into place); the plugin reads that file once a game frame and places when the count grew. `run/placelog` (emu_match
  `--placelog`, the tests) logs every fighter for 40 frames after a place (`placelog tick N: P1 status ...`, N = the play frames counted);
- **a trace script's `place <tick> <port> <x> <y> <facing>` line**: that fighter in tick `tick`'s frame, after that tick's record, so
  record tick + 1 shows it placed (ultimatesim applies the same line through `sim_place_fighter` before the step that writes tick + 1).

How (each fighter in its own `sys_line_system_control_fighter`, before its frame's kinetic and ground steps; all game calls, the plugin
writes no game structure by hand): `GroundModule::leave_cliff` on the ledge, `CatchModule::catch_cut` when it holds someone (the held
fighter is let go), `PostureModule::set_pos` and `GroundModule::set_shape_safe_pos` (the ground shape's sweep then starts at the mark:
nothing is pulled onto a platform it passed), `set_lr` + `update_rot_y_lr`, `KineticModule::clear_speed_all` plus the damage energies
(4, 9) one by one (`clear_speed_all` leaves the damage energy's launch speed: a fighter placed out of a flinch slid on in Wait), the hitstun
frame zeroed, the situation and the ground correction set to the ground, and `StatusModule::change_status_request(WAIT)`. The status
change, the old status's exit (which takes a tether, the move's articles and the catch's links away) and Wait's setup are the game's own.
Seen (tools/test_emu_place.py --game ultimate-specials): standing, running, mid-jump, out of a grab (both fighters), out of Egg Lay's
capture, off the ledge, out of Samus's grapple beam and Link's bow charge; the next record is Wait on the floor at the mark with jump
count 0, and the game's own next requests work (Super Jump Punch lands, the second egg ends by itself, a regrab and throw, the same ledge
caught again on the same tick, an arrow). A held item (Link's bomb) stays held. A mark above the floor: Wait's own air check makes it
Fall the next record, then Landing_Light, Wait. In hitlag: placed the frame after the one the hitlag counter first reads 0 (on that
frame the game gives a flinch its knockback speed after the fighter's line). Left alone: Dead, Standby, Rebirth, Entry, Demo, Win, Lose.

`emu_match.py ultimate --headless` without `--shot` now runs the Qt app on Qt's offscreen platform in its slot (null renderer, the paced
null sink when the build has it, the window watcher of run_probe.py), as `run_probe.py --headless` does; a `--shot` keeps the background
agent copy. No Eden change is needed for any of this.

## Match setup (menus)

The plugin presses buttons; it never writes the match setup. `menu_ultimate.txt` explains the steps.

- **Boot to rulesets**: tap A every 90 polls until the game registers the scene table containing
  `MeleeRuleScene` (entering Smash). That skips the opening movie, passes the title, main menu and
  Smash menu, and dismisses first-play pop-ups (a milestone, an unlock, a random spirit).
- **Ruleset**: the first entry (2:30 time, the save's last used). Its item frequency is "normal"; the
  plugin sets it to "none" as the match is set up ("Items and the 1v1 multiplier").
- **Stage select** (comes before the character select in Ultimate): cursor starts on Random; right
  50 frames then left 20 lands on Final Destination.
- **Character select**: only the eight starters are unlocked on this save. Cursor paths start by
  holding into a screen corner ("home", where the cursor stops), then move in segments of ≤20 frames
  separated by 5 neutral frames, where the hand moves ~5.2 px (960×540) per frame; longer holds
  accelerate. P1 picks its fighter from the top-left home; the CPU's token (initially on the random
  tile at ~(705, 240)) is reached from the top-right home, picked up and dropped on the CPU's fighter.
  Calibrated with screenshots for Mario and Fox in either role.
- **Start**: + at "Ready to fight".
- **Check** (tick 0, `trace.rs start_match`): fighter kinds (FighterManager entries), stage
  (`app::sv_information::stage_id`) and item frequency must match the script, or the run fails with
  a message instead of tracing the wrong match.
- **Scene registrations** (`scene.rs`): main+0x37230E0 is called with a list of
  `{scene name, factory}` pairs whenever a sequence registers the UI scenes it moves between, and
  main+0x37234C0 removes them. Found from the code that uses the `"TitleScene"` string
  (main+0x2363400, `bl 0x37230E0` with the name list). Seen: Boot/Menu sequences at boot,
  `TitleScene MainMenuScene ...` at the title, `CharaSelectScene StageSelectScene MeleeRuleScene ...`
  on entering Smash, `PracticeScene MeleeScene ...` as a match starts loading,
  `IngameCallSequenceScene CharaSelectScene ...` when returning from a match.
- **Items**: melee settings +0x84 (below) is the item frequency index (0 none, 1 low, 2 normal,
  3 high, 4 highest; `sv_global_parameter::melee_melee_info_item_appear` maps it to
  `hash40("itemappear_s8::…")`, names from ParamLabels). The game writes it from the rule set; the
  `items_off` step arms the plugin to set the rule set's own item frequency to "none" when that happens
  ("Items and the 1v1 multiplier").

### Melee settings (main+0x52C5180)

The global the match is built from, found from `sv_global_parameter::melee_rule_mode` /
`melee_melee_info_item_appear` (main+0x2284780 / +0x22846F0), which read fields of a function-local
static at main+0x52C5180. Fields seen by dumping it before and after a match starts:

| Offset | What |
|---|---|
| `+0x30` | rule mode (u8) |
| `+0x84` | item frequency index (u8), see Items |
| `+0x78` | time limit in frames (u32; 0x2328 = 2:30) |
| `+0x450` | stage id (u32, `StageID` enum: 3 = `End`, Final Destination) |
| `+0x458` | hash40 of the stage's resource path (`stage/end/normal`) |
| `+0x478` | hash40 of the music (`ui_bgm_…`) |
| `+0x5B0 + 0x260·i` | player entry `i`: +0 hash40 `ui_chara_<name>`, +8 u8 fighter kind, +0xA u8 type (0 human, 1 CPU, 2 none), +0xB4 UTF-16 display name |

On the menu route the probe writes nothing here (the item frequency comes from the rule set, below);
the demo route writes the player entries' `ui_chara` hashes and +0x228 (see "Demo route").

## Items and the 1v1 multiplier

Ultimate's 1v1 multiplier (claim `ult.hit.1v1-damage`): a match that starts with exactly two players
and items off makes every fighter's percent take 1.2x the damage. Where the game decides it (13.0.2):

1. **Rules → melee settings.** main+0x1785D30 (x0 = a rule set) fills the melee settings from the rules.
   The item frequency is copied from the rule set's +0x30 (main+0x1786B4C..0x1786B60, into settings
   +0x84); the per-item switches go from the rule set's bitfield at +0x34 into settings +0x88.., and when
   no item is switched on the frequency is forced to 0 (main+0x17870B0). So "items off" to the game is
   frequency "none" in settings +0x84, reached either by the frequency or by switching every item off.
   The in-game sequence calls this from main+0x2310C70 on both routes, after the hand-over
   (IngameCallSequenceScene) and before the MeleeScene change.
2. **The match setup** (main+0x14D91A0, called from main+0x135DD70 with the battle's rule block, a copy of
   the melee settings from +0x30, so its +0x54 is settings +0x84) counts the players: every player entry
   whose type (+0xA) isn't "none" (2) and whose +0x1B6 byte is 0 (main+0x14DE3B0..0x14DE4F8; CPUs
   count; +0x1B6 not identified). If the rule block's mode byte (+1) is in the bitmask 0x2331C07F (VS is
   0), n ≥ 2 and the item frequency (+0x54, signed) is not > 0, main+0x14DE5AC stores FighterManager
   +0xF0 = table[min(n, 8) − 2]; otherwise 1.0. The table (`*(*(*(main+0x52B8540)) + 0x2F8)`, a param
   object whose source file isn't identified) reads 1.2, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0 at run time: 1.2
   for two players only. The same code sets FighterManager +0xEA/+0xEB to (n == 2).
3. **The value**: `FighterManager::one_on_one_ratio` (lua_bind main+0x21410B0) returns FighterManager
   +0xF0 (the instance is `*(*(main+0x52B94F8))`). It is set once as the match is built; nothing in the
   match recounts, so it holds when a player is eliminated. Direct users multiply a damage by it before
   `DamageModule::add_damage` (vtable +0xC0), e.g. `sv_animcmd::FT_ADD_DAMAGE` (main+0x22AFEC0) and some
   fighter specializers; `add_damage` itself doesn't (the probe's `percent` directive, which calls it,
   sets exactly 50). The hit path's multiplication wasn't located; its effect is read off the traces.
4. **Training**: another writer (main+0x155C1F0..0x155C248, a function that reacts to a changed
   opponent count held at +0x19C) stores table[0] when that count is 1 and 1.0 otherwise, with no item
   check, which fits the wiki's description of Training. Not checked in-game.

**Why the probe used to miss it.** Both routes had the ruleset's "normal" items: the menu route wrote
settings +0x84 = 0 on every poll after the `items_off` step, and the VS patch carries 0 there, but step 1
rewrites +0x84 from the rule set just before the match setup reads it, so the setup saw 2 and stored 1.0
(the log showed "setup counts 2 players, item frequency 2"). Only afterwards did the poll write 0 again,
which is why the tick-0 item check passed and no item appeared.

**The fix** (`rules.rs`): with items off scripted (the default; the menu route's `items_off` step or the
demo takeover arms it), an inline hook at main+0x1785D30, when called from the in-game sequence
(lr main+0x2310C74), sets the rule set's item frequency (+0x30) to 0 before the game applies it, the
same as choosing "Off" for the ruleset's items. The game then derives settings +0x84 = 0, the rule
block's +0x54 = 0 and the 1v1 ratio itself. The item switches are left as the ruleset has them (all on).
The VS patch needs no change (its +0x84 is overwritten by step 1 either way). The per-poll write is gone.

**Checks.** The plugin logs the setup's player count, item frequency and the ratio it stores (`1v1:` lines
in the log), writes the ratio to the tick-0 record (`x.ultimate.one_on_one_ratio`), and with items off
fails the run if the setup saw an item frequency above 0. `items on` in a script leaves the ruleset's
"normal" (and items do spawn).

**Measured** (hits_jab, both routes identical under `--exact-all`): the ratio is 1.2 with items off and
1.0 with `items on`. With 1.2 the percent and the damage log (+0x58, the hit and damage events) take
1.2x the stale damage (jab 2.2 x 1.05 x 1.2 = 2.772); the knockback is computed from the percent before
the hit plus the unmultiplied damage (the first jab's 25.632025 is the same both ways; the second's
25.869053 fits 2.772 + 2.002, not 5.1744); the hitstop from the unmultiplied damage (Mario's 15.435
forward smash: 16 frames both ways, where 18.522 would give 18); shield damage, shield stun and the
shield event are unchanged (hits_shield: 43.951065 either way). The traces recorded before the fix
(items on to the game) are kept outside the repo as `build-sim/ultimate/**/<name>.itemson.jsonl`.

## Input

Script sticks are -1..1, buttons are the TRACE.md letters.

- **Player 1** (a human port, Eden's player 1 = Pro Controller). In the match the plugin writes the
  script's pad into the game's controller state as it enters the final input mapping
  (main+0x1750F70, `pad.rs fim`, claim `ult.probe.input-mapping`): current/previous/just-pressed/
  just-released buttons (+0x8, +0xC, +0x88, +0x8C), sticks (+0x10, +0x20, floats -1..1) and
  triggers, so the game's own mapping (button layout, tap jump, deadzones) processes it. It runs once
  per player per game tick. In menus the plugin instead replaces what
  `nn::hid::GetNpadState(NpadFullKeyState*, id 0)` returns (`pad.rs h_full`, sticks `round(v·32767)`).
  The raw pad read is not tied to ticks when the host is loaded, which is why the match uses the
  mapping. Letters map to Ultimate's default Pro Controller layout: A→A, B→B, X→X, Y→Y, Z (grab)→R,
  R/L (shield)→ZR/ZL, S→+, u/d→d-pad up/down.
- **The demo route keeps player 1 human**: the patch and records make slot 0 the human player as on
  the menu route (the traces are identical), so player 1 takes the same controller path there.
- **CPU ports** (`dummy` or scripted): main+0x2DA180 (claim `ult.probe.cpu-controls`), after the AI
  wrote the CPU's control block; the plugin overwrites buttons (A attack 0x1, B special 0x2, X/Y jump
  0x4, R/L guard 0x8, Z catch 0x10) and both stick fields. `dummy` = all zero.
- **Tick alignment** (measured on both routes): the input mapping for tick *t* runs before tick
  *t*'s fighter updates, so stick and buttons scripted on tick *t* both appear in the tick-*t*
  record's `stick`/`buttons`, and the status they cause starts in the *t*+1 record (Walk after a
  tilt on 300, JumpSquat after X on 520 or a tap-jump stick on 800). (An earlier version injected at
  the raw pad read and saw the stick a tick later than the buttons; that is gone.)
- `buttons` is `ControlModule::get_button`, the game's command bits (0x8000 is set from the first
  input on; not identified).

## Trace fields and where each comes from

Records are written at the start of each tick, from `sys_line_system_control_fighter` of the first
fighter the game processes that frame (claim `ult.probe.opff`; a new frame is detected when a
fighter comes round again). Tick 0 is the first frame the fighters exist (status `DEMO`, 263);
`ENTRY` starts at tick 4, both fighters are in `WAIT` by ~155, inputs start at 300.

| Field | Source | Verified |
|---|---|---|
| `state` | `StatusModule::status_kind` | Status sequences match every scripted action (walk, dash, run, run brake, turn dash, jump squat 3 frames for Mario, jump, jump aerial, fall aerial, landing, landing light, squat, squat wait, squat rv) |
| `state_name` | skyline-smash `FIGHTER_STATUS_KIND_*` / `FIGHTER_<FIGHTER>_STATUS_KIND_*` names (`gen_names.py` → `names.rs`) | the game's lua constant names |
| `state_frame` | the fighter's lua global table slot 0xE (a float; claim `ult.probe.status-frame`), read raw from `L2CFighterBase.global_table` (+0xC8: `{u64 type, u64 value}`; table array at `*(value+8)`, 16 bytes per entry) | 0 when a status begins, +1 per tick. (Indexing the table through the crate's `L2CValue` index function hangs the game; the raw read is bounds-checked.) |
| `anim_frame`, `anim_rate` | `MotionModule::frame`, `rate` | frame advances by the rate each tick |
| `pos` | `PostureModule::pos` (x, y, z) | Final Destination floor y = 0.01026; run distances follow the control speed |
| `facing` | `PostureModule::lr` | flips on TURN / TURN_DASH |
| `ground` | `StatusModule::situation_kind == SITUATION_KIND_GROUND`; raw value in `x.ultimate.situation` (0 ground, 1 cliff, 2 air) | air through jumps, ground on landing |
| `vel.<energy>` | `KineticModule::get_energy(id)` + `KineticEnergy::get_speed_x/y` for the 11 fighter energy ids (claim `ult.probe.work-ids`); `vel.sum` = `KineticModule::get_sum_speed_x/y(MAIN)`; which are enabled: `x.ultimate.energy_enabled` bitmask (`is_enable_energy`) | control carries walk/run speed, gravity the jump impulse, fall and fast fall, motion the dash |
| `jumps_used` | `WorkModule::get_int(FIGHTER_INSTANCE_WORK_ID_INT_JUMP_COUNT)`; max in `x.ultimate.jumps_max` | 0 → 1 → 2 through a double jump, 0 on landing (it reads 1 during the entrance) |
| `percent` | `DamageModule::damage(0)` | 0 in movement; `percent` directive uses `DamageModule::add_damage` |
| `hitlag` | the larger of StopModule's two counters (+0x10 the damage stop, +0x48 the hit stop) | counts n-1 .. 0 from the hit's record, both sides (hits_*) |
| `hitstun` | `WorkModule::get_float(FIGHTER_INSTANCE_WORK_ID_FLOAT_DAMAGE_REACTION_FRAME)` | floor(knockback x 0.4) on the hit, down by 1 (or the speed-up) a frame out of the stop |
| `stick`, `buttons` | `ControlModule::get_stick_x/y`, `get_button`; C-stick in `x.ultimate.cstick` | scripted values appear (0.4 → 0.375 after the game's own quantization) |
| `x.ultimate.motion` | `MotionModule::motion_kind` (hash40), `motion_end` = `end_frame` | |
| `x.ultimate.kinetic_type`, `prev_state` | `KineticModule::get_kinetic_type`, `StatusModule::prev_status_kind(0)` | |
| `rng` | per-tick count of draws from each of the nine RNG states (below), `site` = `state<i>` | |
| tick 0 `x.ultimate.rng_state` | the nine states (x, y, z, w, count) after seeding | |
| `x.ultimate.cliff` | ledge work and the ground shape (below, "Ledges"; TRACE.md §2) | the catch, hang and getup ticks of the ledge traces |

Not logged yet: the top-level `ecb` (the ground shape's points are in `x.ultimate.cliff.ecb`), the stale queue (`stale`: the
queue's storage wasn't found; the attack's power multiplier is in the events instead).

## Hits (plugin/src/hits.rs, TRACE.md §2.1)

Logged from the first tick a fighter is in play. Module offsets are 13.0.2's, read from the lua_bind
`*_impl` bodies (`ldr x0, [x0, #off]` off the module accessor): Stop +0x90, Attack +0xA0, Damage +0xA8,
Hit +0xB0, Shield +0x100, Grab (catch) +0x158. A collision part's shape object is
`*(parts + part x 0x2D0 + 0x30 + 8 x id)`: +0x10 the world centre (a capsule: its first end), +0xA0 the
radius, +0xB0 the vector to the capsule's other end (a sphere: its last centre minus this one), +0x40 /
+0x50 the bounding box, +0x60 the last contact point.

| Field | Source | Verified |
|---|---|---|
| `body.state`, `body.x.ultimate.whole/timed` | HitModule +0x60 group 0: +0x1C whole status, +0x20 timed status (0 normal, 1 invincible, 2 xlu, 3 off); `intangible`/`invincible` +0x28/+0x2C frames | spot dodge xlu frames (hits_dodge), the throw's invincibility, Dead's off (hits_grab, hits_smash_100) |
| `hurtboxes` | HitModule +0x70 entries (0x50 each: +0 status, +0x20 size, +0x28 node) and their shapes (`a` = +0x10, `b` = +0x10 + +0xB0); `state` from `HitModule::get_status` | the sim's hurtboxes (vl.prc hit_data on the bones, after the legs' IK) match to 1e-4 but for the divergences in research/ultimate/divergences.toml |
| `hitboxes` | AttackModule +0x68 slots (0x130: AttackData +0 offset, +0x10 offset2, +0x20 power, +0x24 size, +0x28 angle, +0x2C kbg, +0x30 fkb, +0x34 bkb, +0x38 trip, +0x3C hitlag mul, +0x40 SDI mul, +0x48 node, +0x50 check/situation, +0x58 attr; +0x108 active, +0x110 the part = `group`), `AttackModule::is_attack`; `pos` = shape +0x10, `pos_prev` = +0x10 + +0xB0 (a capsule: its other end); `hit` = the part's contact history (+0x278 list, node +0x24 the victim's battle object id) | every ATTACK of Mario's jab, forward smash, Fox's forward smash, their positions to 1e-5 (hits_jab, hits_smash_*, hits_clank) |
| `grabboxes` | Grab (catch) module +0x18 entries (0x50: +0x40 active, +0x20 size), shapes of part +0x70 | Mario's CATCH boxes (hits_grab) |
| `shield` | `health` = WorkModule GUARD_SHIELD; `active` = the shield module's entry +0x40; `size` = half the shape's box width (a unit sphere under a scale); `x.ultimate.pos` its centre | size = (0.15 + 0.85 x health/50) x shield_radius x scale on the throw node, a frame late (hits_shield, hits_stale) |
| events `hit` | a fighter whose AttackModule +0x1D4 has the hit bit (2) while another's damage log changed; `hitbox` = the slot whose shape holds the log's hitbox centre (log +0x20; the lowest id wins a tie, a capsule by its segment), `hurtbox` = the entry whose contact point equals the slot's | the sim's detection names the same pair on every hit |
| events `shield` | the attacker's shield bit (4) while the other guards; `hitbox` = the lowest touched slot (contact point moved) that reaches the shield sphere | hits_shield, hits_stale |
| events `clank` | two fighters with the attack bit (1); lower port first; `x.ultimate.hitlag` both sides | hits_clank |
| events `damage` | the damage log (+0x80: +0 reaction, +4 level, +8 height, +0x10 speed_vec, +0x40 angle, +0x44 lr, +0x48 reaction frame, +0x4C hitstop, +0x50 attr, +0x58 damage) changed and the percent or stop did; `source: throw` when the attacker is in Throw; `x.ultimate.power_mul` = AttackModule +0x20C | knockback, launch and hitstun to the float (claims ult.hit.*) |
| events `di` | the first frame after the damage stop in a damage status: the stick, the damage energy's speed (after the speed-up), CORRECT_DAMAGE_VECTOR_ANGLE and DAMAGE_SPEED_UP_MAG | hits_di_* |
| events `grab` | the grabber enters CatchPull as the other enters CapturePulled | hits_grab |

Every hits_* test is recorded twice (build-sim/ultimate/hits/a and b): identical under tracediff
--exact-all. Changes after the first recordings: the sphere's `pos_prev` sign, the tie rule (lowest id),
the shield event's slot (a new slot's contact point moves on its first frame without a contact), and
an unused word (`w54`, nondeterministic) dropped. Re-recorded twice on 2026-09-27 with items off to the game
(the 1v1 multiplier on; "Items and the 1v1 multiplier"): identical under `--exact-all`, ratio 1.2 in
every tick-0 record. The earlier recordings are kept as `<name>.itemson.jsonl` next to them.

## Weapons (plugin/src/items.rs, TRACE.md §2.2)

- Weapon battle object ids are `0x10000000 | index << 16` (the low half stayed 0): P1 Fox's gun
  0x10000000, his bullets 0x10010000, 0x10020000; P2 Fox's gun 0x10210000 (the indices look
  partitioned per fighter, 0x20 each). A shot bullet is released from its fighter's ArticleModule
  (get_active_num still counts it, get_article_from_no returns null), so the probe checks indices
  0..0x100 with `sv_battle_object::is_active` each tick; ids the ArticleModules hold (`get_article`,
  `Article::get_battle_object_id`) are logged once to debug.log and followed if they fall outside
  that pattern.
- A weapon's `hitlag` is StopModule +0x10 while `StopModule::is_stop` (its +0x48 isn't a counter).
- The owner is the fighter with the weapon's TeamModule team_no (a reflect gives it the
  reflector's); ACTIVATE_FOUNDER_ID stays the shooter.
- ReflectorModule is module accessor +0x108 (the ShieldModule class); Fox's reflector is id 0 in
  group FIGHTER_REFLECTOR_GROUP_EXTEND (3): `is_shield(b, 0, 3)`, `get_center_pos`, and its radius
  from the shape's box as for the shield. Its multipliers are the group's
  (`get_attack_mul/speed_mul/life_mul`, which return floats; the crate declares them u64).
- A weapon's hit, shield and clank are read from its AttackModule's contact bits (+0x1D4: 1 attack,
  2 hit, 4 shield, 8 reflector) like a fighter's; the reflect is the frame bit 8 sets (the reflector
  named is the nearest fighter whose reflector is up) (it turns and its team changes the
  same frame). A hit of no knockback (Fox's laser) leaves the damage log alone: the event comes from
  the victim's percent.
- Fox's status code is in `lua2cpp_fox.nro` (the `status_funcs.py` / `lua_status.py` /
  `nro_dis.py` tools list and read its registrations; offsets in research/ultimate/claims.toml
  ult.fox.*). Scenarios: tests/ultimate/proj_*.txt, traces in build-sim/ultimate/projectiles/.
- The six proj_* scenarios were recorded twice with the final plugin (2026-09-28): identical under
  `tracediff --exact-all`.
- Build note: cargo's fingerprint can miss a change (the build then keeps the old plugin silently):
  touch `plugin/src/lib.rs` before building and check the .nro with `strings` for a new field.

- **Items and unnamed weapons (2026-10-27).** An ITEM-category object (battle object 0x4xxxxxxx; Mega Man's Metal Blade, kind 0x8E in this build, article 0x10, which lua_const.rs does not name; Link's bomb,
  ITEM_KIND_LINKBOMB 0x78, article 8) is not in the scanned weapon id pattern: `items.rs` `article_ids` follows the id the fighter's ArticleModule holds (`ArticleModule::get_article`), and the weapon fields
  (founder, spawner, life) read as unset for it. A weapon kind without a `weapon_kind_name` is skipped, and now logged once to debug.log ("weapon kind 0x.. (battle object 0x..) has no name"): read that log
  first when a scenario's `items` list is empty. Toon Link's bow (0xC2, cosmetic) and arrow (0xC3) were named this way.

- **More articles named (2026-10-29, research/ultimate/status_interpreter.md 18b).** `weapon_kind_name` has Buddy's bullet / bomb, Sephiroth's fire / flash / flares, Pac-Man's Big Pac-Man / trampoline / hydrant / water and Pyra / Mythra's
  sword / bunshin; ITEM-category objects (0x4xxxxxxx) are scanned (64 ids) and looked up in their own table first (`object_kind_name`: ITEM_KIND_* numbers overlap WEAPON_KIND_*, 0x85 is Falco's laser and Pac-Man's cherry), a held item
  (slots 0 .. 2) is followed too. A damage event without `attacker` in a trace means the weapon was skipped as unnamed: read `<out>.log` for "weapon kind 0x.. has no name".

## RNG and determinism

- `app::sv_math::rand` (main+0x2275300, exported) picks one of nine xorshift128 states by the caller's
  hash and steps it inline. The states are a vector at `**(main+0x52C35B0)`, 0x14 bytes each:
  x, y, z, w and a u32 count of draws (incremented on every draw, so per-tick counts are exact
  without hooking the many inlined callers).
- The match seed: main+0x13454B0, in the match setup, loads `[x21+0xF8]` and seeds all nine
  states from it (sead::Random init: `x = s ^ (s>>30) * 0x6C078965 …`). The plugin's inline hook
  there replaces the value with the run's seed (`--seed`, default 0x5EED5EED). Found from the stores
  to the RNG pointer (main+0x1344E1C allocates the nine states) and the 0x6C078965 constant.
  Without it the start positions (which side each fighter starts on) and the entrance animation
  differ run to run; they are drawn while the match loads, before tick 0.
- At tick 0 the plugin writes the nine states again from the same seed (splitmix64) and zeroes the
  counts, so loading time can't change the in-match stream.
- With seed 0x5EED5EED Mario (P1) starts at x = −36 facing right when he is P1, and Fox at x = +36
  facing left when he is P1 (the scripts are written for that).

**Correction (wave 39m, research/ultimate/status_interpreter.md 55m, claim ult.rng.streams).** The nine states the trace logs at tick 0 (`x.ultimate.rng_state`) are the plugin's own splitmix write and
are NOT what the game draws from: the game re-initialises all nine states when the match starts, every one to the SAME state, the MT-style init of the match seed `s` (x = 1812433253 (s ^ s >> 30), then
each next word 1812433253 (prev ^ prev >> 30) + 1, + 2, + 3; seed 0x5EED5EED gives 2749808412, 136475863, 2348820437, 474138326). The vector is `***(main+0x52C35B0)` (three dereferences; `--rdump '1 0 M/+52c35b0/*/*/* b4 rng'`
shows the real states at tick 1, each with count 0; `--gdb` on `M/+52c35b0/*/*/*/+28 10` watches the weapon stream). Streams by hash: default 0, fighter 1, weapon 2, stage 3, ai 4, enemy 5, item 6, sound 7, camera 8;
`randf` is `word * max * 2^-32`. Replaying the logged `count` per tick from the REAL state reproduces the draws (the Balloon Trip balloons’ r = 0.5421, 0.5677, 0.1129, 0.0883; Mario’s wait choices).
The earlier “does not replay” findings (ult.rng.wait-motion, ult.rng.judge-draws) came from replaying the logged tick-0 states.

Result: two runs of each movement script are identical under `tracediff.py --exact-all`
(960 ticks, 0 differing fields), and a session's rematches reproduce the fresh-boot trace.

## Save

The menu paths assume the save in `probe-build/switch/save_backup/` (copied from Eden's NAND
`user/save/0000000000000000/E664EF6C3EE7C5E9407CEED33065AE41/01006A800016E000/save_data` before the
first probe run). Every run restores it, so rulesets, unlocks and first-play pop-ups are the same.
The game writes the save during a run (spirits, milestones); the next run overwrites that again.

## Research tools

- `dev.py start|stop|shot|send|log`: boot without a run (research mode), take screenshots, and send
  pad input or memory dumps through `sdmc/smashprobe/ctl.txt`
  (`"<polls> <letters> [x y]"`, `"<polls> raw:<hid bits hex>"`, `"dump m+<off>|<addr> <len hex> <name>"`).
- `run_probe.py --keep-open` leaves Eden running after the last trace (the pad is then free for `dev.py`).
- `run_probe.py --rdump FILE` copies guest memory each tick (`plugin/src/research.rs`; lines
  `<tick>[-<tick>] <port> <expr> <len hex> <name>`, e.g. `370-420 1 B/+160/* 100 slope` for the
  SlopeModule) into `<out>.rd/`.
- `run_probe.py --wlog NAMES` logs, into `<out>.log`, every `WorkModule::get_param_float` the lua makes for these param names (space separated; `*` = every distinct
  (object, hash, hash2, value)) with the value the game *got back*, the tick, the port and the caller (`wl.pf`), and every write of the AttackModule's power_mul_status (`wl.pms`, main+0x3E0E40;
  claim ult.adjust.points: only ever 1.0). Only reads that go through the lua binding are seen; the engine's own C++ reads of the param table are not (`plugin/src/wlog.rs`). `SMASHPROBE_TARGET=dir` makes
  `run_probe.py` build and install the plugin from a private cargo target dir (parallel agents). `--wlog @natives` (alone or among the names) also hooks single-call natives whose
  returns the status interpreter needed (wave 7): `ControlModule::get_attack_air_stick_dir / _x / _y` (main+0x2001740 / 0x2001720 / 0x2001730; floats; `wl.asd` / `wl.asx` / `wl.asy`
  with the tick and port) and `GroundModule::get_rhombus` (main+0x2029910; `wl.rh`: the eight floats at the returned Rhombus2, the fighter's position and the caller). Claims
  ult.input.attack-air-stick, ult.probe.wlog-natives.
- `run_probe.py --wlog "@dbg=T0-T1"` (wave 39l, `plugin/src/wlog.rs`) logs, for the ticks T0 to T1 and the fighters' ports, the game's own answers to the status code: `wl.fl` (WorkModule on_flag / off_flag / is_flag of the Attack status flags 0x0D ENABLE_COMBO, 0x12 CONNECT_COMBO, 0x13, 0x1A, main+0x208DC70 / 0x208DC80 / 0x208DC60), `wl.tt` (is_enable_transition_term for the terms 0x31 and 0x32, main+0x208DD40), `wl.sx` / `wl.fx` (ControlModule::get_stick_x / get_flick_x, main+0x2001240 / 0x2001280), `wl.cc` (get_command_flag_cat when nonzero: CMD_CAT1..4, main+0x2001610) and `wl.bt` (check_button_trigger / _on when true, main+0x20013F0 / 0x2001410). The plugin tick is the trace tick minus 1 for the status code (the script's pad input of tick T is read in game frame T + 1). It settled Sephiroth's third jab (the command buffer counts through a hit stop) and Kazuya's back dash in one 140 s batch of five scripts; claims ult.input.buffer-stop, ult.demon.walk-back-dash.
- `run_probe.py --wlog @car` (wave 50a, `plugin/src/wlog.rs`) logs every call of `FighterSpecializer_Tantan::check_attack_reverse` (main+0x12281C0; Min Min's turn after a behind arm, called from the owner's handler of the weapon's link events): `wl.car {"t","port","flags_L_R_chk_rev","after","kind_l","kind_r"}` with the work flags ATTACK_BEHIND_L / _R, ATTACK_CHECK_REVERSE_LR, ATTACK_REVERSE_LR before and after and the two ATTACK_MOTION_KIND int64s. `@dbg=T0-T1` now also lists those four flags' ids (0xE7 / 0xE8 / 0xF5 / 0xF6) in `wl.fl` (the lua's reads; the C++'s own writes go around the hooked lua_bind functions). `--rdump '574-582 0 B/+88/*/+1b8/* 2000 mm'` dumps all 128 joint matrices of a fighter per tick (see Model joint matrices above). Two `run_probe.py` runs in a row without a plugin source change fail in the NRO step (linkle InvalidMagic): touch `plugin/src/lib.rs` between sessions.
- `run_probe.py --wlog "@watch=SPEC"` (PB-U-METERS, `plugin/src/wlog.rs`) logs, every traced record, the fighters' work values named in SPEC when they change: `wl.w {"t","port","v":[...]}` (comma-separated `f<hex>` work float, `i<hex>` work int, `b<hex>` work flag, `ink` = InkPaintModule::ink from entries 0 and 1, read through the lua_bind getters; `t` is the trace's tick). It shows meters the trace does not carry: Joker's gauge `f4d`, Hero's points `f53`, Kazuya's rage frame `i100000c9`, Robin's tome counts, Banjo's feathers `i100000be`, the ink on a fighter. Claims ult.jack.rebel-*, ult.demon.rage-end, ult.reflet.tome-recharge, ult.buddy.feather-count, ult.inkling.ink-fade.
- `run_probe.py --wlog "@rand=T0-T1"` (wave 52e, `plugin/src/wlog.rs`) logs every call of the exported `app::sv_math::rand` (main+0x2275300) and `randf` (+0x22756a0) between the plugin ticks T0 and T1: `wl.rand {"t","fn","h","max","r","lr"}` with the stream's hash, the argument, the answer and the caller (`common+0x107184` is the flinch motion's re-pick, `mario+0x424c` Mario's up special's randf). Only the lua side calls these two functions; the C++ callers of the fighter stream (the nineteen listed in research/ultimate/divergences.toml, ult.murabito.dair-turnip-draw) inline the xorshift and show only in the per-tick `rng` counts. The plugin tick is the trace tick minus 1. Findings: research/ultimate/claims.toml ult.w52e.fighter-stream-draws. A `--gdb` write watch on the fighter stream's count (`M/+52c35b0/*/*/*/+24 4`, armed at tick 440 of sp_ryu_w47a_c41236) hung the run after the client's first `stop T05` (no `gdbmark.txt` ever written, 5 minutes): kill the Eden by its PID and take the nineteen call sites with a breakpoint or an inline hook per function instead. `--wlog @dbg=T0-T1` reads `wl.cc` for the special commands: down 0x840840, up 0x400440, side 0x110200, a tilted stick 0x200 (claim ult.w52e.special-stick).
- `run_probe.py --soundlog` (PB-FD-SND, `plugin/src/soundlog.rs`) also installs, at load, inline hooks on the stage's sounds: `stg {"t","sf","op":"ev","ev","slot","em"}` (Final Destination's sound object's event handler, main+0x2429EC0), `stg {..,"op":"play","label","em","lr"}` (the shared stage sound play, main+0x2404F40: every stage's labels, e.g. Battlefield's ambience), `stg {..,"op":"pos","em","p","lr"}` (an emitter's position set from FD's world controller, main+0x3736340 filtered by caller) and `stg {..,"op":"stop","h","fade","lr"}` (main+0x373AB90 called from the stage sound classes). `t` is the trace tick (-1 before the match), `sf` counts FD's world controller steps (main+0x2838040): the stage frame, which is the trace tick + 2 and the engine's match tick. Pass `--ticks 9400 --timeout 1800` for a whole match (the default stops at 960 ticks). research/ultimate/stage_exe.md section 10.

- `run_probe.py --ik T0-T1` logs the legs' IK (`plugin/src/ik.rs`) to the run's `.log`: every call of
  the two-bone operator's apply (main+0x36C8310) on those ticks, with the operator's fields and the
  three joints' world matrices before and after (`ik>` / `ik<` lines; `ik-` for a disabled operator).
  A call logged at tick t shows in record t+1. Each operator runs twice a frame; the second call
  changes nothing.

- `run_probe.py --rsearch FILE` (wave 15): lines `<tick> <port> <x> <y> <z> <tol> <depth> <scan hex>` walk the fighter's accessor (`B`) breadth first, `scan` bytes per object and `depth` levels of
  plausible heap pointers (8-aligned, 0x1_0000_0000 .. 0x20_0000_0000), for three consecutive floats within `tol` of (x y z); each hit and each level's size go to `<out>.log` (`rsearch hit B/+88/*/+1b8/*/+770 ...`).
  Depth 3 over 0x800 bytes is about 10 000 objects and finishes inside the tick. Use it to find where a world position the sim already knows lives.
- Model joint matrices (wave 15, claim ult.grab.thrown-offset): `B/+88/*/+1b8/*` (also +1c8, +1d8: three buffers) is an array of 64-byte entries per joint, in the skeleton file's order (the sim's order
  swaps some left / right pairs: compare by name hash): 3 rows of basis (scale included), the w column 0, translation in row 3 (w 1), world space. `--rdump '424 1 B/+88/*/+1b8/* 1800 mm'` dumps 79 joints.

### Leg IK (claims ult.anim.*)

- Operators: ik.prc in `fighter/<name>/motion/body/c00/`; parsed at main+0x36C6400..0x36C8300. Fields:
  +0x24/+0x28/+0x2C joints, +0x30 pole negated, +0x40 pole, +0x50/+0x54 limits (radians), +0x58 limit
  flag, +0x59 swivel, +0x5A interpolate, +0x5C/+0x60 start/middle weights, +0x70 target (world),
  +0x80 weight, +0x90 on. The apply works on world matrices (the call's x2, 64 bytes per joint).
- SlopeModule: boma +0x160 (vtable main+0x4F73420; +0x48 queues a slope! command). Object: +0x10 /
  +0x14 / +0x40 the status (bits: 1 top, 2 left leg, 4 right), +0x44 the last command's frames,
  +0x5c/+0x60 and +0x64/+0x68 each leg's blend total/left, +0x9c/+0xa0 floor_diff_l/r (-0.01 on FD).
- `nso.py image|syms` decompresses the main NSO and lists its dynamic symbols.
- `tools/ultimate_lift.py` (read its docstring) is the cheap way to read a fighter's code: `status NRO` lifts
  every status function of a lua2cpp module (all agents, registrations found symbolically) into a compact
  if/loop text, ~10x smaller than the disassembly; `native 'app::FighterSpecializer_Pickel::*' --follow 1` does
  the same, less well, for main's C++. Dumps go to `<cache>/ultimate/status/`. `lua_status.py` and `nro_dis.py`
  remain for single functions and for the `?(.. @addr)` spots it leaves.
- `gen_names.py` regenerates `plugin/src/names.rs` from the smash crate.

### Ledges (claims ult.cliff.*, ult.rebirth.*)

- Scenarios: `tests/ultimate/ledge_*.txt`, `rebirth*.txt` (Mario, and `_fox` variants; `ledge_trump`
  has Fox as a scripted CPU in port 1), one Eden launch each via the demo route, traces in
  `build-sim/ultimate/ledge/<name>.jsonl`. Final Destination.
- Status code: `lua_status.py <function>` runs a lua2cpp_common status function (e.g.
  `status_CliffWait_Main`, `sub_transition_group_check_air_cliff`, `status_Rebirth_Main`) through
  `tools/ultimate_acmd_extract.py`'s symbolic interpreter and prints its calls and conditions; the
  fighter's lua global table slots are named (STICK_Y, SITUATION_KIND, ...). Sub-calls are shown, not
  followed: run them by name.
- Catch geometry is in main, not lua: GroundModule's cliff check (main+0x460900 can_entry_cliff,
  0x52F850, 0x533760: the box from vl.prc cliff_hang_data tested as an ellipse). The trace's
  `x.ultimate.cliff.box` dumps that check's inputs from the ground collision object (boma+0x58 → +0x28;
  offsets in trace.rs); only useful for research.
- The ground shape's four points: `GroundModule::get_up_pos` etc. return `float32x4_t` (hence
  `#![feature(simd_ffi)]` in lib.rs).
- Hanging: `GroundModule::hang_cliff_pos` is the held ledge's point; the fighter's position is that
  point plus the motion's Trans offset (claim ult.cliff.hang-pos).
- Status work ints 0x11000004-7 are the cliff statuses' own counters (CliffWait's rest time etc.);
  the instance work (INT_CLIFF_COUNT, INT_CLIFF_NO_CATCH_FRAME, FLAG_CLIFF_XLU, INT_FRAME_IN_AIR)
  carries across statuses.
- Revival: DEAD (0xB5) one frame, STANDBY (0x1D6) 60, REBIRTH (0xB6); the respawn point is the
  stage's; during Standby a CPU port's controller keeps its last input.

## VS rather than Training

The probe uses a normal Smash match (VS, 1 on 1, time, items off: a competitive 1v1 with the 1v1
multiplier, above), the competitive setting. Training mode has
no timer, no items and a native "Stop" CPU, but it has its own rules layer (training-only damage,
launch-rate and staleness options, its reset), which would need its own check against VS before
traces from it could stand for VS; not done. Each script gets a fresh match (the demo route
relaunches Eden; the menu route can also restart the match from the pause menu, which reproduces a
fresh boot exactly).

## Community sources used

- jugeeya/UltimateTrainingModpack (`src/common/offsets.rs`, `input.rs`, `training/*.rs`): the CPU
  control offset and block layout, the once-per-frame hooks, the `FighterManager` singleton access.
  Its byte patterns were checked against our 13.0.2 main; several of its offsets are for 13.0.3 and
  differ here (e.g. its final-input-mapping function is at main+0x1750F70 in 13.0.2, not used).
- ultimate-research/skyline-smash: bindings and constants. HDR: the opff hook and STATUS_FRAME slot.
- Claims in `research/ultimate/claims.toml` (`ult.probe.*`).

### No HID: SMASH_NO_HID and the zombie-tolerant waits

If macOS's game-controller daemon (`gamecontrollerd`) is wedged (state `Us`, never answers), SDL's HID init
(`SDL_hid_init` / `SDL_InitJoysticks`) blocks forever inside IOKit and the emulator becomes an unkillable `?E` / `U`
process; `SDL_JOYSTICK_HIDAPI=0` does not help (SDL calls the init before it reads the hint). Probe runs never need a
controller, so the patched Eden (`probes` branch) skips the whole SDL joystick/HID layer when `SMASH_NO_HID=1` is set and
runs with no input devices. `run_probe.py (--headless, --bg and the plain launch)` sets it by default; `--hid` leaves the init on. Checked with the daemon still wedged:
`tests/ultimate/sp_fox_ground.txt --headless` ran in 30 s, 960 ticks, tracediff PASS against the stored trace.

Processes stuck in the kernel (ps state `U` or `E`, parent 1, under 5 s of CPU, older than a minute) cannot be killed
and never go away, so the "no other emulator running" checks (`eden_running` in run_probe.py, `tools/emu_match.py`, `tools/ult_fxshot.py`) ignore them (`emu_bg.live_procs`).
Real, live emulators still count.

## Windowed reference frames and shader dumps (2026-10-26, user-approved for the graphics and effects work)

`run_probe.py --bg --shot-at T1,T2 --shot-dir DIR [--dump-shaders] SCRIPT OUT.jsonl`: Eden from the background agent copy
(`emu_bg.eden_bundle`: LSUIElement, launched with `open -g`, never activated) with a REAL renderer and the private muted
settings (`eden_trace_config`, plus `eden_shaderdump_config` for `--dump-shaders`), `SDL_AUDIODRIVER=dummy`. When the trace
has T ticks the screen goes to `DIR/<out>_t<T>.png` (shot.req; waits for the PNG's IEND chunk, Eden writes it slowly).
`--headless` stays the default for traces (its window watcher is untouched). SPIR-V dumps go to `~/.local/share/eden/dump/`
(move them to the cache drive). Findings:
- A locked screen (`ioreg -n Root -d1 -a`: `CGSSessionScreenIsLocked` true) stalls the windowed Eden at the match load
  ("match seed ..." then nothing; 0 ticks, timeout). Frames only work while the Mac's screen is unlocked.
- `run_probe` installs the plugin from the calling worktree each run (`install()`): on the shared profile two agents with
  different plugin sources overwrite each other's `libsmashprobe.nro` in the shared SD card; hold the lock
  (`/tmp/smashengine/eden.lock.d`) before building, and don't start a run while another Eden runs on the shared profile
  (run_probe refuses). `--headless` runs use a slot's own SD card instead ("Slots") and need neither.
- The demo route's fighter swap worked for Mario/Kirby, Peach/Zelda, Marth/Captain, Pikachu/Cloud; Bowser/Link failed ("match
  has fighters mario, link": no menu section for bowser).

## Draw log and constant buffers (2026-10-29, graphics round 6)

The probes build of Eden (`~/emulator_codebases/eden`, `video_core/renderer_vulkan/vk_rasterizer.cpp` PrepareDraw and `vk_graphics_pipeline.h`
DrawLogHash) logs draws for the graphics research (claims ult.probe.eden-drawlog, ult.stage.camera). Environment of the Eden process, passed by
`run_probe.py --bg` (the other launch modes inherit the shell's): `EDEN_DRAWLOG=<file>` one `D f= vs= vsb= fs= n= idx= inst= rt= dt= dw=` line per draw
of every 300th frame (the hashes are the SPIR-V dump files' names); `EDEN_DRAWLOG_FS=<hex,hex,...>` also the constant buffers (`CBFS` then `CB f= s= i=
size=: words`, stage 0 the vertex, 4 the fragment) of the draws using those fragment shaders; `EDEN_DRAWLOG_CAM=1` the main camera block (`CAM f=:`
80 words of vertex buffer 3) every 10th frame. A mesh's material is found by its index count (`SM_ULT_MATLOG=<part>` prints `nidx` per mesh).
Recipe: `EDEN_DRAWLOG=/tmp/x.txt probes/switch/run_probe.py --bg --shot-at 400 --shot-dir D SCRIPT D/out.jsonl` under the Eden lock; frames 600-1200 are
the match, the camera settles about frame 640. The patch itself is `probes/switch/eden-drawlog.patch` (apply on the Eden checkout's probes branch with `git apply`; it is also left uncommitted in ~/emulator_codebases/eden on this machine, built into build/bin/eden.app). The guard of the agent worktrees refuses loops with variables in command position, so wrap runs in a script.

**Headless with the real renderer, and the extended log (2026-11-15, PB-GFX-FD).** The draw log no longer needs a window: `run_probe.py --headless --gpu` runs the
offscreen Qt Eden (no window can exist, the window watcher still runs) with the Vulkan backend (`emu_bg.eden_qt_headless_config(gpu=True)`) and
`EDEN_HEADLESS_VK=1`, which makes the probes build create a `VK_EXT_headless_surface` (MoltenVK has it) instead of failing for want of a window; the
swapchain presents into nothing, the draws and `--shot-at` screenshots are real. The patch (now committed on `probes`, file updated here) also has:
`EDEN_DRAWLOG_EVERY=N` (log frames f % N == 0, default 300), `EDEN_DRAWLOG_FROM` / `_TO` (frame span), `EDEN_DRAWLOG_DETAIL=M` (on frames f % M == 0 each `D`
line also gets `nrt fmt z zaddr df cull cm bl` = colour targets, rt 0 format, depth format / address, depth func, cull face, colour mask, blend of rt 0
as `op:src:dst/op:src:dst` in Maxwell enums, then `t<stage>=tic:WxHxD:format:address:hash` per bound texture of the vertex (0) and fragment (4) stages,
hash = FNV-1a of the first 256 bytes, the same as the importer's `SM_ULT_TEXHASH=1` lines, so a texture is named by its file; `cb=` the bound
constant buffers' sizes), `K f= clk=` once a frame (the scene clock, vertex buffer 11 word 28: frame - 60 x clk = the frame of match tick 0, 425 on the
2026-11-15 boots), and with `EDEN_DRAWLOG_FS` the `VA` lines (each vertex attribute's stream, per-instance flag, format and the first records' bytes).
FD at 2-frame stride over 1500 ticks: 32 MB of log, 42 s. `tools/gfxref/fddiff.py` compares such a log with ours (research/ultimate/graphics_fd_diff.md).
`--headless --gpu --dump-shaders` (2026-11-17) dumps the SPIR-V without a window (a private copy of the headless config with
`gpu_log_shader_dumps`); the files land in `~/.local/share/eden/dump/` as before. Fragment programs decode with `spirv-cross --flatten-ubo --vulkan-semantics`.
The game issues no clears on FD (no `C` lines).

**Holding a menu screen (2026-12-17).** `--menu-hold SCREEN` drives the menus to a screen and stays there (no match): `menu_ultimate.txt`'s
`[hold SCREEN]` section is the whole menu script, and run_probe watches debug.log for the plugin's `scene+ [` line naming the screen's scene
(`HOLD_NEEDLE`: `rules` is `MeleeRuleScene`, the Smash mode's rule-set list). `--hold-shots 8,16,...` takes a screenshot that many seconds
after it (`<--shot-dir>/hold_<screen>_<S>s.png`), `--hold-secs N` keeps Eden up at least N seconds after the registration (for a longer draw log).
For a draw log of every game frame over a span: `--no-fast --eden-set Core/use_speed_limit=true --eden-set Core/speed_limit=33` (else
the log's frames are host frames and one game frame's draws can be split across them), `EDEN_DRAWLOG_EVERY=1 EDEN_DRAWLOG_DETAIL=1
EDEN_DRAWLOG_FS=<hash>` over `EDEN_DRAWLOG_FROM`/`_TO`; with constant buffers that is ~1 GB per 60 frames, so point `EDEN_DRAWLOG` at a
FIFO (`mkfifo`) read by a filter that keeps only the lines wanted. Shots carry no frame number: fit them to the logged frames by content
(research/ui_backdrops.md, "Ultimate: the Smash mode's triangles").

**Effect draws in world space (2026-11-28, PB-U-DRAWDIFF).** `probes/switch/eden-drawlog-fx.patch` (apply after `eden-drawlog.patch`; uncommitted in
`~/emulator_codebases/eden` on the development Mac, built into `build/bin/eden.app`) adds what `tools/gfxref/fxdrawdiff.py` needs
(docs/porting/ult-effects/drawdiff.md): `inst=` is now the draw's real instance count (it was the batching counter, always 0);
`EDEN_DRAWLOG_NINST=K` logs up to K records of each per-instance attribute (default 4, never more than the instances) and `EDEN_DRAWLOG_NVERT=K`
K per-vertex records (default 2) spread over the draw's own vertex range, which a `VR f= first= count=` line gives (an indexed draw: the lowest
and highest index of its index buffer, plus the base vertex); attributes 0 .. 15 are logged (were 0 .. 7: the programs that read locations 8 / 9
evaluate now); `EDEN_DRAWLOG_TFROM / _TTO` limit the log by the scene clock in ticks (60 x the `K` clock) instead of frames.
**A frame is not a tick**: with the log on at full speed the game is late and drops rendered frames (the effect clocks step by 2 between logged
frames), and the frame of a tick differs per boot (the "offset that varies 374 .. 408"). The tick of a frame is `60 x K clock` in the trace's
ticks. At `--no-fast --eden-set Core/use_speed_limit=true --eden-set Core/speed_limit=33` every tick is drawn (25: none missing in 90; 50: 2 of 90).


- **Wave 14e (2026-10-30): 68 more article names.** `items.rs` names the objects the ground specials of ~60 fighters make or hold (research/ultimate/status_interpreter.md 30e). Props and helper objects are `cosmetic(oid, kind)`: ordinals from 1000, left out of `tools/tracediff.py` (`-1` in the Ultimate profile's `ignore_items`); ITEM-category objects are never cosmetic. Sheik's Vanish burst (0x75), Burst Grenade (item 0x82), Mega Man's Crash Bomber / Rush Coil / Leaf Shield list as normal items. The `.log` beside a trace names the kinds still unnamed: keep it.

- **Wave 52b (2026-11-14): weapons in `--rdump` and `--gdb` lines.** A port column `w<hex id>` (for example `w10010000`, the battle object id the probe's weapon scan uses) makes `B` the module accessor of
  that weapon while it is active: `330 w10010000 B/+38/* 100 post` dumps the weapon's PostureModule (position at +0x30, previous position at +0x40), `B/+a0/*` its AttackModule (the element array at +0x68, the
  safe-position flags at +0xC0 / +0xC1), `B/+58/*` its GroundModule (the shape safe position at +0x70); `330 w10010000 B/+58/*/+70 8` as a `--gdb` line puts the write watch on a weapon's
  field. A weapon that dies is made again with the same object id and the same memory (Falco's second laser is `w10010000` again), so a watch armed on the first one catches the creation of the next. Claim
  ult.w52b.spawn-pos-prev. A stub session that never connects (the game halted before the first mark) holds the Eden lock until `run_probe.py` times out: kill its Eden by exact PID and run again.

## GDB stub client (wave 17, 33b): who writes this address, what is at this breakpoint

`run_probe.py --headless --gdb FILE SCRIPT OUT` switches Eden's GDB stub on (a private config copy with `use_gdbstub`, port 6571; `eden -d` crashes: its
getopt string has no argument for `d`) and starts `gdbwatch.py` next to the run. FILE lines `<tick> <port> <expr> <len hex>` (`research.rs tick_gdb`; `expr` as
in `--rdump`) write `sd:/smashprobe/gdbmark.txt` (`addr len tick main-base`) at that tick and hold the game thread until the client has armed (`gdbgo`). The
client then interrupts, sets a **write watchpoint** (`Z2`) on [addr, addr+len) and logs every hit into `OUT.gdb`: pc, lr and the frame-pointer chain as
main-module offsets, the value before and after, x0-x2 (lift the offsets with `tools/ultimate_lift.py native 0x<off>` or `probes/switch/nro_dis.py`; a chain
return address is a call site, find the function by the previous `ret`). Environment: `GDBWATCH_BP=<hex main offset>` sets a **breakpoint** (`Z0`) instead and
logs the registers and the memory `GDBWATCH_BPMEM` names (`x0:400,x22:78*:1b8*:1000` = register, then `+off` with `*` for a dereference, then the length),
`GDBWATCH_BPX1=<hex>` only stops where x1 has that value; `GDBWATCH_X19LOW=<hex>` (wave 44d) arms the `GDBWATCH_WATCH` only at the breakpoint stop whose x19 ends in those hex digits (two fighters pass one per-frame breakpoint; their object addresses repeat their low digits between boots); `GDBWATCH_DUMP=<hex lr>` dumps the caller's frame and x19's object at a watch hit whose lr it is.
`GDBWATCH_BPV=<n>` also logs the float registers v0 .. v<n-1> (`pNN` packets, a float argument of the stopped call is s0); `GDBWATCH_WATCH=<reg>+<hex off>` (with `GDBWATCH_BP`) puts a
4-byte write watch on that register + offset at the first breakpoint stop and logs every writer as `wwrite` (pc, lr, frame chain, value before and after): use it for a stack or heap
place whose address differs from boot to boot (the damage transactor's context). A breakpoint on a stub that many scripts call every tick
(wave 41g: `PostureModule::prev_pos_2d`'s lua_bind impl) runs into the 6000-stop cap after the first stop (the step over it did not return to the breakpoint's flow) and leaves
the frozen game and its run_probe up until the run's timeout: break once, at a place only the code of interest reaches, or read the first stop and stop the run.
Facts learned: (1) Eden's watchpoint stops *before* the store: the client takes the watch off, single-steps and puts it back (otherwise the same store hits
forever); (2) with the stub on, the dynarmic memory check halts on every unmapped access the game makes harmlessly (reads of 0x38 ...): the probes build of
Eden (`arm_dynarmic_64.cpp CheckMemoryAccess`) lets them through while `cpuopt_ignore_memory_aborts` is on (an uncommitted patch in ~/emulator_codebases/eden,
to be committed on `probes`; without it every run stops at the first unmapped read); (3) a hit costs ~10 ms, so arm the watch a tick or two before the event
(`--gdb` with the tick) and keep it to 8 bytes; a watch on a struct that is rewritten every tick hits thousands of times; (4) the client must never die
with the game halted (it writes `OUT.gdb.err` on an exception; kill the Eden by its PID); (5) the main base is printed in the mark file (`base`).

- **Wave 18b (2026-10-31): steering Hero's draws from `--wlog` (wlog.rs).** `@vk=K1,K2,..` replaces the kind Hocus Pocus turns into (the store at main+0x85A580 in `special_lw_decide_command`; -1 keeps the game's own; `wl.vk {"t","drawn","kind"}` logs every draw); `@vkmenu` shows Hocus Pocus (14) as the menu's entry 0 and `@cmd=N1,N2,..` shows command N there (one value per menu opened, the last one repeats; both hook `get_special_lw_command_from_index`, main+0x85C200; `@menu` is needed for the per-menu count); `@crit` logs the Deathball death chance's compare (`wl.crit {"t","u","thr"}`, main+0x855D78) and every entry of `lot_critical` (`wl.lotcrit`), `@critforce` raises the threshold to 2 so the draw would always pass. Only the game's own value is replaced, the rest of its code runs on. Recipe: `run_probe.py --headless --wlog "@menu @vkmenu @vk=6" tests/ultimate/sp_brave_vk_big.txt out.jsonl --ticks 1500` (research/ultimate/status_interpreter.md 34b; claim ult.brave.various-kinds).

- **Wave 36b (2026-11-06): Alolan Whip's rope.** `items.rs` names weapon kind 0x1ba `gaogaen_rope` (Incineroar's rope: made at the catch, 40 behind him, motions 0x66c767e32 / 0x47dee83e5 / 0x44fd60a37; research/ultimate/status_interpreter.md 52b). A weapon kind missing from `weapon_kind_name` is skipped from the trace and only logged once to `<out>.log`: read that log first when an article is absent from the items.
