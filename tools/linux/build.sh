#!/usr/bin/env bash
# build.sh — build the Linux x86_64 app (smashengine) natively on a Linux machine over ssh, from this Mac.
# The sources go over with rsync; the Linux machine compiles with its own gcc, against its own X11, GL,
# libarchive, zstd, liblzma and zlib (the Linux distributions' packages). Nothing is installed system-wide
# and nothing needs root: a standalone CMake, SDL3 and every build tree live under $SM_LINUX_DIR there.
#
#   tools/linux/build.sh [stage...]
#
# Stages (default: cmake sync sdl3 spv ultx engine package, in order; each skips work already done where it can):
#   cmake    the official CMake Linux x86_64 binary (only bin/cmake, bin/ctest and its modules), fetched
#            on the Mac (into $SM_LINUX_WORK) and copied to $SM_LINUX_DIR/tools/cmake
#   sync     the repo's build inputs (CMakeLists.txt, engine/, data/, tools/, tests/; no research/, no
#            build trees, no caches) to $SM_LINUX_DIR/src, SDL3's sources from $SM_SDL3_SRC (default
#            ~/sync/extern/sdl3-libusb-src, as the Windows build) to sdl3-src, and Dear ImGui's few files
#   sdl3     SDL3, static, into $SM_LINUX_DIR/deps: X11 + OpenGL/EGL video and SDL_GPU on Vulkan (the loader is opened at run
#            time: a machine without a Vulkan driver falls back to GL), the dummy audio driver only
#            (no ALSA/PulseAudio/PipeWire: this build never makes a sound), no Wayland, no libusb
#   spv      glslang, SPIRV-Tools (the library and its optimizer only) and SPIRV-Cross, static, into $SM_LINUX_DIR/deps: the
#            SDL_GPU backend's shader chain. The tag tarballs (the Windows build's pins) are fetched and checked on the Mac and
#            built there one at a time, each build tree deleted after its install (the laptop has little disk)
#   engine   the CMake project with -DSM_FRONTEND=ON -DSM_VIDEO=OFF, Release (no -g), target smashengine
#            only (SM_LINUX_TARGETS to add others), make -j$JOBS
#   ultx     tools/import/ultimate (Ultimate's data.arc reader, Rust) cross-built ON THE MAC for x86_64-unknown-linux-musl, static
#            (the Linux machine needs no Rust): a private rustup (the Windows build's under $SM_WIN_WORK/rust when there, else
#            $SM_LINUX_WORK/rust) and zig as the C compiler and linker (pinned, sha256-checked, into $SM_LINUX_WORK/zig);
#            copied to $SM_LINUX_DIR/ultx
#   package  $SM_LINUX_DIR/app/: smashengine (stripped), ultx when built, and data/ (the app finds both next to itself)
#   clean    removes everything under $SM_LINUX_DIR but app/ and the scripts: the toolchain, the sources,
#            SDL3 and the build tree (a later build starts over from the cmake stage)
#
# The machine is tested as Artix Linux (early 2022: gcc 11.1, glibc 2.33, Mesa 21.3), which needs no
# packages beyond the X11/GL development files every desktop install has. Environment overrides:
#   SM_LINUX_HOST (user@host of the Linux machine; required), SM_LINUX_DIR (default smashengine-perf, relative to its home),
#   SM_LINUX_WORK (the Mac's scratch, default $SM_CACHE_DIR/build/linux), SM_SDL3_SRC, SM_IMGUI_DIR,
#   SM_LINUX_BUILD_TYPE (default Release), SM_LINUX_TARGETS (default smashengine), JOBS (default: its cores),
#   SM_LINUX_NOPERMS=1 (sync into a folder on a FAT/exFAT card: no permissions, no links; SM_LINUX_DIR a link to it in the home).
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
HOST="${SM_LINUX_HOST:?set SM_LINUX_HOST to the Linux machine (user@host)}"
D="${SM_LINUX_DIR:-smashengine-perf}"
W="${SM_LINUX_WORK:-${SM_CACHE_DIR:-/tmp/smashengine}/build/linux}"
SDL3_SRC="${SM_SDL3_SRC:-$HOME/sync/extern/sdl3-libusb-src}"
IMGUI_DIR="${SM_IMGUI_DIR:-$HOME/sync/extern/imgui-1.92.5}"
BUILD_TYPE="${SM_LINUX_BUILD_TYPE:-Release}"
# The developer tools (FRONTEND "Developer tools and the release build"): off in a Release build unless SM_LINUX_DEV_TOOLS=ON
if [ "$BUILD_TYPE" = Release ]; then DEV_TOOLS="${SM_LINUX_DEV_TOOLS:-OFF}"; else DEV_TOOLS="${SM_LINUX_DEV_TOOLS:-ON}"; fi
TARGETS="${SM_LINUX_TARGETS:-smashengine}"
# The shader libraries: the same release and pins as tools/windows/build.sh
SPV_SDK=vulkan-sdk-1.4.341.0
GLSLANG_SHA256=18cdf7d40a39001dde842c6a1338b2c9321ac5e487139b9d52b4b9c666da3c86
SPIRV_CROSS_SHA256=b2665ac9ddb65ff75a7ca2f6d410e73da443692742a1e3a5b7728ca6069a400c
SPIRV_HEADERS_SHA256=cab0a654c4917e16367483296b44cdb1d614e3120c721beafcd37e3a8580486c
SPIRV_TOOLS_SHA256=15bfb678138cdf9cd1480dfb952547bbb66b763a735b6d5582578572f5c2e6f9
CMAKE_VER=3.31.8
ZIG_VER=0.17.1
ZIG_SHA256_ARM64=75f1bc7a1e9852f17ec9a0c1895f767c4ec56d46bc8a834920eece1d0359dd8d   # zig-aarch64-macos-$ZIG_VER.tar.xz
RUST_TARGET=x86_64-unknown-linux-musl

log() { printf '\n== %s\n' "$*"; }
r() { ssh "$HOST" "cd ~ && mkdir -p '$D' && cd '$D' && $*"; }   # run in $SM_LINUX_DIR on the Linux machine
# SM_LINUX_NOPERMS=1: the commands that write the build tree run with nochmod.so preloaded (a chmod refused there reports success)
PRE=""
if [[ -n "${SM_LINUX_NOPERMS:-}" ]]; then PRE="LD_PRELOAD=\$HOME/$D/nochmod.so"; fi
noperms_shim() {
    [[ -n "${SM_LINUX_NOPERMS:-}" ]] || return 0
    rsync --no-perms --inplace --no-times --checksum "$ROOT/tools/linux/nochmod.c" "$HOST:$D/nochmod.c"
    r "gcc -O2 -shared -fPIC -o nochmod.so nochmod.c -ldl"
}

stage_cmake() {
    if r "test -x tools/cmake/bin/cmake"; then return; fi
    log "cmake: $CMAKE_VER (bin/cmake, bin/ctest, modules)"
    mkdir -p "$W"
    local n="cmake-$CMAKE_VER-linux-x86_64"
    [[ -f "$W/$n.tar.gz" ]] ||
        curl -fL --retry 3 -o "$W/$n.tar.gz" "https://github.com/Kitware/CMake/releases/download/v$CMAKE_VER/$n.tar.gz"
    # Kitware's signed checksum list, checked here rather than a pinned hash
    curl -fsL --retry 3 "https://github.com/Kitware/CMake/releases/download/v$CMAKE_VER/cmake-$CMAKE_VER-SHA-256.txt" |
        grep " $n.tar.gz\$" | (cd "$W" && shasum -a 256 -c -)
    rm -rf "${W:?}/$n"
    tar -xzf "$W/$n.tar.gz" -C "$W" "$n/bin/cmake" "$n/bin/ctest" "$n/share/cmake-${CMAKE_VER%.*}"
    rm -rf "$W/$n/share/cmake-${CMAKE_VER%.*}/Help"   # the docs (10 MB)
    r "mkdir -p tools/cmake"
    rsync -rlp --no-times --delete "$W/$n/" "$HOST:$D/tools/cmake/"   # (the machine's own clock: see stage_engine)
    rm -rf "${W:?}/$n"
}

stage_sync() {
    log "sync: sources -> $HOST:$D/src"
    r "mkdir -p src sdl3-src imgui/backends"
    # The files take the Linux machine's clock, not the Mac's mtimes (--no-times; --checksum skips the ones
    # unchanged): a machine whose clock is behind (a laptop without its RTC battery) would otherwise see every
    # source in the future and make would rebuild everything on every run.
    local RS=(rsync -rlp --no-times --checksum --delete)
    # A folder on a card without Unix permissions or links (the laptop's exFAT SD card under FUSE: rsync's temporary files
    # fail at their chmod there): SM_LINUX_NOPERMS=1 copies links as their files, in place, with no permissions set
    [[ -z "${SM_LINUX_NOPERMS:-}" ]] || RS=(rsync -rL --no-perms --omit-dir-times --inplace --no-times --checksum --delete)
    # The build's inputs only. tools/ holds the import scripts and the Rust ultx sources (not built here).
    # What git ignores stays behind (a checkout's own media under data/themes/*/media, data/tv/media, ...: about
    # 0.5 GB in the main checkout, more than the laptop's free space); SM_LINUX_SYNC_IGNORED=1 sends it too.
    local ign="$W/sync-ignored.txt"
    mkdir -p "$W"
    : >"$ign"
    if [[ -z "${SM_LINUX_SYNC_IGNORED:-}" ]] && git -C "$ROOT" rev-parse --git-dir >/dev/null 2>&1; then
        git -C "$ROOT" ls-files -oi --exclude-standard --directory -- CMakeLists.txt engine data tools tests | sed 's|^|/|' >"$ign"
    fi
    "${RS[@]}" --delete-excluded --exclude-from "$ign" \
        --exclude '.git' --exclude '.claude' --exclude '.DS_Store' --exclude 'build*/' --exclude 'cache/' \
        --exclude 'target/' --exclude '__pycache__/' --exclude '*.pyc' \
        --include '/CMakeLists.txt' --include '/engine/***' --include '/data/***' --include '/tools/***' \
        --include '/tests/***' --exclude '/*' \
        "$ROOT/" "$HOST:$D/src/"
    log "sync: SDL3 from $SDL3_SRC"
    "${RS[@]}" --delete-excluded \
        --exclude '.git' --exclude 'build-out/' --exclude 'Xcode/' --exclude 'VisualC*/' --exclude 'android-project/' \
        --exclude 'docs/' --exclude '/test/' --exclude '/examples/' \
        "$SDL3_SRC/" "$HOST:$D/sdl3-src/"
    log "sync: Dear ImGui from $IMGUI_DIR"
    "${RS[@]}" "$IMGUI_DIR"/imgui.cpp "$IMGUI_DIR"/imgui_draw.cpp "$IMGUI_DIR"/imgui_tables.cpp \
        "$IMGUI_DIR"/imgui_widgets.cpp "$IMGUI_DIR"/imgui_demo.cpp "$IMGUI_DIR"/*.h "$HOST:$D/imgui/"
    "${RS[@]}" "$IMGUI_DIR"/backends/imgui_impl_sdl3.* "$IMGUI_DIR"/backends/imgui_impl_opengl3* "$IMGUI_DIR"/backends/imgui_impl_sdlgpu3* \
        "$HOST:$D/imgui/backends/"
    r "du -sh src sdl3-src imgui"
}

stage_sdl3() {
    if r "grep -qx vulkan deps/.sdl3-done 2>/dev/null"; then return; fi
    log "sdl3: static, X11 + GL + SDL_GPU on Vulkan, dummy audio -> $HOST:$D/deps"
    # SDL's own test/ and examples/ aren't copied: SDL_TESTS/SDL_EXAMPLES off.
    r "PATH=\$HOME/$D/tools/cmake/bin:\$PATH; rm -rf sdl3-build && \
       cmake -S sdl3-src -B sdl3-build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=\$HOME/$D/deps \
         -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF -DSDL_INSTALL_DOCS=OFF \
         -DSDL_X11=ON -DSDL_WAYLAND=OFF -DSDL_KMSDRM=OFF -DSDL_VULKAN=ON -DSDL_GPU=ON -DSDL_RENDER_VULKAN=OFF -DSDL_RENDER_GPU=OFF \
         -DSDL_OPENGL=ON -DSDL_OPENGLES=ON \
         -DSDL_ALSA=OFF -DSDL_PULSEAUDIO=OFF -DSDL_PIPEWIRE=OFF -DSDL_JACK=OFF -DSDL_SNDIO=OFF -DSDL_OSS=OFF \
         -DSDL_DISKAUDIO=OFF -DSDL_DUMMYAUDIO=ON \
         -DSDL_HIDAPI_LIBUSB=OFF -DSDL_DBUS=OFF -DSDL_IBUS=OFF -DSDL_LIBURING=OFF \
         -DSDL_VENDOR_INFO='smashengine (linux)' >sdl3-configure.log && \
       cmake --build sdl3-build -j \$(nproc) >sdl3-build.log && cmake --install sdl3-build >/dev/null && \
       rm -rf sdl3-build && echo vulkan >deps/.sdl3-done"
}

stage_spv() {
    if r "grep -qx '$SPV_SDK' deps/.spv-done 2>/dev/null"; then return; fi
    log "spv: glslang, SPIRV-Tools, SPIRV-Cross $SPV_SDK (static) -> $HOST:$D/deps"
    local repo sha
    mkdir -p "$W/spv"
    r "mkdir -p spv-src"
    for repo in SPIRV-Headers:$SPIRV_HEADERS_SHA256 SPIRV-Tools:$SPIRV_TOOLS_SHA256 glslang:$GLSLANG_SHA256 SPIRV-Cross:$SPIRV_CROSS_SHA256; do
        sha="${repo#*:}" repo="${repo%%:*}"
        [[ -f "$W/spv/$repo.tar.gz" ]] ||
            curl -fL --retry 3 -o "$W/spv/$repo.tar.gz" "https://github.com/KhronosGroup/$repo/archive/refs/tags/$SPV_SDK.tar.gz"
        echo "$sha  $W/spv/$repo.tar.gz" | shasum -a 256 -c - >/dev/null
        rsync -p --no-times "$W/spv/$repo.tar.gz" "$HOST:$D/spv-src/"
    done
    # Each: unpack, configure, build, install, delete. SPIRV-Tools: only its library and the optimizer (the engine's two), installed
    # by hand (its install rules want every target). -O2, no debug info (Release); one job per core.
    local P="\$HOME/$D/deps" C="PATH=\$HOME/$D/tools/cmake/bin:\$PATH cmake" X="-DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF -DCMAKE_POSITION_INDEPENDENT_CODE=ON"
    r "set -e; cd spv-src; for t in *.tar.gz; do tar -xzmf \$t && rm \$t; done; \
       $C -S SPIRV-Tools-$SPV_SDK -B b-tools $X -DSPIRV-Headers_SOURCE_DIR=\$PWD/SPIRV-Headers-$SPV_SDK -DSPIRV_SKIP_TESTS=ON \
         -DSPIRV_SKIP_EXECUTABLES=ON -DSPIRV_WERROR=OFF >../spv-configure.log; \
       time $C --build b-tools -j \$(nproc) --target SPIRV-Tools-static SPIRV-Tools-opt >../spv-build.log; \
       mkdir -p $P/lib $P/include; cp b-tools/source/libSPIRV-Tools.a b-tools/source/opt/libSPIRV-Tools-opt.a $P/lib/; \
       cp -R SPIRV-Tools-$SPV_SDK/include/spirv-tools $P/include/; rm -rf b-tools SPIRV-Tools-$SPV_SDK SPIRV-Headers-$SPV_SDK; \
       $C -S glslang-$SPV_SDK -B b-glslang $X -DCMAKE_INSTALL_PREFIX=$P -DENABLE_OPT=OFF -DGLSLANG_TESTS=OFF \
         -DENABLE_GLSLANG_BINARIES=OFF -DENABLE_HLSL=OFF -DGLSLANG_ENABLE_INSTALL=ON >>../spv-configure.log; \
       time $C --build b-glslang -j \$(nproc) >>../spv-build.log; $C --install b-glslang >/dev/null; rm -rf b-glslang glslang-$SPV_SDK; \
       $C -S SPIRV-Cross-$SPV_SDK -B b-cross $X -DCMAKE_INSTALL_PREFIX=$P -DSPIRV_CROSS_SHARED=OFF -DSPIRV_CROSS_STATIC=ON \
         -DSPIRV_CROSS_CLI=OFF -DSPIRV_CROSS_ENABLE_TESTS=OFF -DSPIRV_CROSS_ENABLE_CPP=OFF -DSPIRV_CROSS_ENABLE_HLSL=OFF >>../spv-configure.log; \
       time $C --build b-cross -j \$(nproc) >>../spv-build.log; $C --install b-cross >/dev/null; rm -rf b-cross SPIRV-Cross-$SPV_SDK; \
       cd .. && rmdir spv-src && echo '$SPV_SDK' >deps/.spv-done && du -sh deps && df -h ~ | tail -1"
}

stage_engine() {
    log "engine: cmake ($BUILD_TYPE) -> $HOST:$D/build, targets: $TARGETS"
    noperms_shim
    local jobs="${JOBS:-\$(nproc)}" t tl=""
    for t in $TARGETS; do tl+=" --target $t"; done
    # -DSM_RUNTIME_SOURCE_DIR: the fallback data/ and cache/ paths (the package has data/ next to the exe).
    # A toolchain file dated after the machine's clock (CMake's modules keep their release dates; a laptop without its
    # RTC battery is years behind) makes every configure regenerate the makefiles newer than every object: a full rebuild
    # (11 minutes there) on each run. Such files are touched to now first. The system headers can be newer than that
    # clock too (a distribution's packages): CMake's own dependency scanner (CMAKE_DEPENDS_USE_COMPILER=OFF) leaves
    # them out, where the compiler's -MD lists name every /usr/include header an object read.
    r "find tools/cmake deps imgui -newermt now -exec touch -h {} + 2>/dev/null; PATH=\$HOME/$D/tools/cmake/bin:\$PATH; ${PRE:+export $PRE; }\
       cmake -S src -B build -DCMAKE_BUILD_TYPE=$BUILD_TYPE -DSM_FRONTEND=ON -DSM_VIDEO=OFF -DCMAKE_DEPENDS_USE_COMPILER=OFF -DSM_DEV_TOOLS=$DEV_TOOLS \
         -DSM_SDL3_DIR=\$HOME/$D/deps -DSM_GPU_PREFIX=\$HOME/$D/deps -DSM_GPU=ON -DSM_IMGUI_DIR=\$HOME/$D/imgui -DSM_RUNTIME_SOURCE_DIR=\$HOME/$D/src \
         >cmake-configure.log && \
       time cmake --build build -j $jobs$tl -- -k 2>&1 | grep -vE '^\\[ *[0-9]+%\\]' | tail -200"
}

stage_ultx() {
    local zdir="$W/zig/zig-aarch64-macos-$ZIG_VER" rust="${SM_WIN_WORK:-${SM_CACHE_DIR:-/tmp/smashengine}/build/windows}/rust"
    [[ "$(uname -m)" == arm64 ]] || { echo "ultx: the zig pin is for an arm64 Mac" >&2; exit 2; }
    if [[ ! -x "$zdir/zig" ]]; then
        log "ultx: zig $ZIG_VER -> $W/zig"
        mkdir -p "$W/zig"
        curl -fL --retry 3 -o "$W/zig/zig.tar.xz" "https://ziglang.org/download/$ZIG_VER/zig-aarch64-macos-$ZIG_VER.tar.xz"
        echo "$ZIG_SHA256_ARM64  $W/zig/zig.tar.xz" | shasum -a 256 -c -
        tar -xf "$W/zig/zig.tar.xz" -C "$W/zig" && rm -f "$W/zig/zig.tar.xz"
    fi
    # zig cc as the target's C compiler (zstd-sys, capstone-sys) and linker; rustc's --target=... is dropped (zig's -target replaces it)
    mkdir -p "$W/zig/wrap"
    printf '#!/bin/sh\nfor a do shift; case "$a" in --target=*) ;; *) set -- "$@" "$a" ;; esac; done\nexec "%s/zig" cc -target x86_64-linux-musl "$@"\n' "$zdir" >"$W/zig/wrap/zcc"
    printf '#!/bin/sh\nexec "%s/zig" ar "$@"\n' "$zdir" >"$W/zig/wrap/zar"
    chmod +x "$W/zig/wrap/zcc" "$W/zig/wrap/zar"
    [[ -x "$rust/cargo/bin/cargo" ]] || rust="$W/rust"
    export RUSTUP_HOME="$rust/rustup" CARGO_HOME="$rust/cargo"
    if [[ ! -x "$CARGO_HOME/bin/cargo" ]]; then
        log "ultx: private rustup under $rust"
        mkdir -p "$rust"
        curl -fL --retry 3 -o "$rust/rustup-init" "https://static.rust-lang.org/rustup/dist/aarch64-apple-darwin/rustup-init"
        chmod +x "$rust/rustup-init"
        "$rust/rustup-init" -y --no-modify-path --profile minimal --default-toolchain stable >/dev/null
        rm -f "$rust/rustup-init"
    fi
    "$CARGO_HOME/bin/rustup" target add "$RUST_TARGET" >/dev/null
    log "ultx: cargo build --target $RUST_TARGET"
    env PATH="$CARGO_HOME/bin:$PATH" CC_x86_64_unknown_linux_musl="$W/zig/wrap/zcc" AR_x86_64_unknown_linux_musl="$W/zig/wrap/zar" \
        CARGO_TARGET_X86_64_UNKNOWN_LINUX_MUSL_LINKER="$W/zig/wrap/zcc" \
        CARGO_TARGET_X86_64_UNKNOWN_LINUX_MUSL_RUSTFLAGS="-C link-self-contained=no -C target-feature=+crt-static" \
        cargo build --release --manifest-path "$ROOT/tools/import/ultimate/Cargo.toml" --target "$RUST_TARGET" --target-dir "$W/ultx-target"
    rsync -p --no-times "$W/ultx-target/$RUST_TARGET/release/ultx" "$HOST:$D/ultx"
}

stage_package() {
    log "package: $HOST:$D/app"
    # data/ less what the shipped game never reaches: the unlisted themes, the background presets no shipped theme names, the
    # developer files and test fixtures (tools/package_exclude.py, run here on the synced tree's source; they stay in src/)
    local rmlist
    rmlist="$(python3 "$ROOT/tools/package_exclude.py" --root "$ROOT" | sed 's|^|app/|' | tr '\n' ' ')"
    r "${PRE:+export $PRE; }rm -rf app && mkdir -p app && cp build/smashengine app/ && strip app/smashengine && { [ ! -f ultx ] || cp ultx app/; } && cp -R src/data app/ && \
       rm -rf $rmlist && \
       du -sh app && ldd app/smashengine | awk '{print \$1}' | tr '\n' ' '; echo"
}

stage_clean() {
    log "clean: everything under $HOST:$D but app/ and the scripts"
    # (and what the perf runs leave: the import cache, the app's settings and Mesa's shader cache, logs, profiles)
    r "rm -rf tools src sdl3-src sdl3-build spv-src imgui deps build sdl3-configure.log sdl3-build.log cmake-configure.log \
       cache xdg out && { [ ! -d prof ] || find prof -name '*.samp*' -delete; } && \
       du -sh . && df -h ~ | tail -1"
}

stages=("$@")
[[ ${#stages[@]} -gt 0 ]] || stages=(cmake sync sdl3 spv ultx engine package)
for s in "${stages[@]}"; do
    case "$s" in
        cmake|sync|sdl3|spv|ultx|engine|package|clean) "stage_$s" ;;
        *) echo "unknown stage: $s" >&2; exit 2 ;;
    esac
done
