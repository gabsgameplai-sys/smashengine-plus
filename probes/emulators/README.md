# Emulator patches

The probes in `probes/` (n64, dolphin, cemu, switch) run inside patched builds of open-source emulators: the
patches add a hook for an external probe library, headless and windowless running, draw logs and a few build
fixes. Nothing here touches how an emulator reads game data; the emulators read the user's own
already-extracted game files, as smashengine does.

| File | Emulator | What the patch adds |
|---|---|---|
| `dolphin.patch` | Dolphin (GameCube / Wii) | `ProbeHost`: loads the module named by `DOLPHIN_PROBE` and gives it HLE hooks on game addresses, guest memory and register access, a per-field callback, frame capture on XFB present, speed control and a clean stop. Qt's offscreen and minimal platforms run headless. |
| `cemu.patch` | Cemu (Wii U) | `Debugger/Probe`: loads the library named by `CEMU_PROBE` (args in `CEMU_PROBE_ARGS`) with memory access, code hooks, a VPAD filter and a clean quit, and forces single-core CPU emulation. `CEMU_AUDIO_WAV` (the game's TV mix to a 16-bit WAV, no audio device opened; the library hears each frame through the optional `cemu_probe_audio`), `CEMU_DRAWLOG_DIR` (a per-draw GPU state log), `CEMU_PROBE_PARK_WINDOW`, `CEMU_CONFIG_DIR`, `CEMU_NO_GC_ADAPTER`, `SMASH_NO_HID`; for the Smash 4 warm pool `CEMU_USER_DIR` / `CEMU_CACHE_DIR` (a slot's own user and cache folders), `CEMU_MUTE_REQ` (the live mute), `CEMU_PROBE_WINDOW_REQ` (the parked window shown at the go, the app then a regular one as a cold Cemu; "ordinary" for tests), `CEMU_GPU_IDLE_NAP` (a parked GPU thread naps) and `CEMU_DSU_KEEPALIVE` (the DSU client asks again while no packet comes); a parked run skips wx's activation at launch. |
| `eden.patch` | Eden (Switch) | `EDEN_HEADLESS_VK` (rendering without a window), the `EDEN_DRAWLOG*` draw log, `EDEN_PROBE_DIR` triggers (screenshot, mute) and `EDEN_PROBE_PARK_WINDOW`, a paced null audio sink and `EDEN_TRACE_FAST`, pipeline caches that survive a killed process, macOS fixes for `eden-cli` and the GameCube adapter, `EDEN_NO_GC_ADAPTER`, `SMASH_NO_HID`. `probes/switch/eden-*.patch` are earlier pieces of it, kept for the scripts there that apply them to a copy of one file. |
| `gliden64.patch` | GLideN64 (N64 video plugin) | A build fix: no `-static` link on macOS. |

mupen64plus (core, ui-console, rsp-hle, input-sdl, audio-sdl) is used unmodified; the core is built with
`DEBUGGER=1` (`probes/n64/m64probe.c` drives it through the debugger API).

`BASES.txt` gives each emulator's upstream repository and the commit its patch applies to. The patches are
plain diffs and are under the licence of the emulator they modify (Dolphin GPL-2.0-or-later, Cemu MPL-2.0,
Eden GPL-3.0-or-later, GLideN64 GPL-2.0).

## Applying

```sh
git clone <upstream> dolphin && cd dolphin
git checkout -b probes <base commit>
git apply /path/to/smashengine/probes/emulators/dolphin.patch
git commit -am "smashengine probes"
```

Then build the emulator as its own documentation says. The probe tools look for the checkouts in
`~/emulator_codebases` by default (each tool takes a path option): `dolphin/`, `cemu/`, `eden/` and `n64/`
(the mupen64plus repositories and GLideN64, installed into `n64/install`). Build notes that differ from the upstream
instructions:

- Dolphin: `-DENABLE_NOGUI=ON` (the probe runs `dolphin-emu-nogui`).
- mupen64plus core: `make all DEBUGGER=1`, installed with the plugins into `n64/install`.
- Eden: `-DVulkanHeaders_FORCE_BUNDLED=ON -DYUZU_TESTS=OFF` on macOS.
- Cemu: Homebrew's MoltenVK works for traces (small rendering differences without logicOp support).

## Updating

With the checkouts on their `probes` branches and everything committed, `probes/emulators/export.sh [EMU_DIR]`
rewrites the patches and `BASES.txt`.
