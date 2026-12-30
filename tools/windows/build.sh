#!/usr/bin/env bash
# build.sh — cross-build the Windows x64 frontend (smashengine.exe), its tools and tests on macOS,
# and package it as a zip. Nothing is installed system-wide: the toolchain, the dependencies, a
# private rustup and every build tree live under $SM_WIN_WORK (default $SM_CACHE_DIR/build/windows).
#
#   tools/windows/build.sh [stage...]
#
# Stages (default: all, in order; each skips work already done):
#   toolchain  llvm-mingw (clang for x86_64-w64-mingw32, UCRT), pinned release, sha256-checked
#   deps       zlib, zstd, xz's liblzma and libopus (static), glslang, SPIRV-Tools and SPIRV-Cross (static: the SDL_GPU
#              backend's shader chain; `spv` rebuilds just these),
#              libusb (static, into SDL3.dll) and SDL3 (SDL3.dll) from
#              $SM_SDL3_SRC (default ~/sync/extern/sdl3-libusb-src), configured with SDL_HIDAPI_LIBUSB
#   ultx       tools/import/ultimate as ultx.exe (Rust, x86_64-pc-windows-gnullvm, a private rustup
#              under $SM_WIN_WORK/rust; the C parts of its crates build with the same clang)
#   engine     the whole CMake project with -DSM_FRONTEND=ON: the app, the headless tools, the tests
#   package    $SM_WIN_WORK/smashengine-windows-x64/ and $SM_WIN_WORK/smashengine-windows-x64.zip
#
# Needs: cmake, ninja, curl, python3 (for zip) on the Mac. Environment overrides:
#   SM_WIN_WORK, SM_SDL3_SRC, SM_IMGUI_DIR, SM_WIN_BUILD_TYPE (default Release), JOBS,
#   SM_WIN_DEV_TOOLS (ON: the developer tools in the build, FRONTEND "Developer tools and the release build"; default OFF
#   for a Release build, ON otherwise),
#   SM_WIN_DIR (the Windows machine's scratch directory the tests run from, tools/windows/test.sh),
#   SM_WIN_BUILD_DIR (the engine's build tree, default $SM_WIN_WORK/build: another checkout's needs a tree of its own),
#   SM_WIN_TARGETS (the engine stage's targets, default all; the package needs smashengine smcache smlibrary portraitbake),
#   SM_WIN_PACKAGE_DIR (where the package stage writes its folder and zip, default $SM_WIN_WORK), SM_WIN_PACKAGE_ZIP (0: the folder
#   only; tools/ship/ship.sh zips its own after adding the media).
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
W="${SM_WIN_WORK:-${SM_CACHE_DIR:-/tmp/smashengine}/build/windows}"
SDL3_SRC="${SM_SDL3_SRC:-$HOME/sync/extern/sdl3-libusb-src}"
IMGUI_DIR="${SM_IMGUI_DIR:-$HOME/sync/extern/imgui-1.92.5}"
BUILD_TYPE="${SM_WIN_BUILD_TYPE:-Release}"
if [ "$BUILD_TYPE" = Release ]; then DEV_TOOLS="${SM_WIN_DEV_TOOLS:-OFF}"; else DEV_TOOLS="${SM_WIN_DEV_TOOLS:-ON}"; fi
JOBS="${JOBS:-$(sysctl -n hw.ncpu 2>/dev/null || echo 8)}"
# The Windows machine's scratch directory (tools/windows/test.sh copies the tests there): the tests
# find the source tree's fixtures (data/, tests/, research/) under its src/.
WIN_DIR="${SM_WIN_DIR:-C:/smashengine-build}"   # (no user name: the build bakes it in as SM_RUNTIME_SOURCE_DIR's parent)

LLVM_MINGW_VER=20260922
LLVM_MINGW_SHA256=52e5f5a7b131021d0c39a37a38fa380a1da7885cd04bd61afd0cd4ecfb8bc1f3
ZLIB_VER=1.3.2
ZSTD_VER=1.5.7
LIBUSB_VER=1.0.30
# Video playback (SM_VIDEO, engine/frontend/app/video.c): a trimmed, shared, LGPL FFmpeg with dav1d (BSD)
# linked statically into avcodec. The sha256s are of the release tarballs (dav1d's matches its .sha256).
FFMPEG_VER=9.0.2
FFMPEG_SHA256=8c3850283eb25fa026482078a04051e0be17347b09ef81a0849bec15a96e002e
DAV1D_VER=1.5.4
DAV1D_SHA256=686616b7c69eb88d44459391ab25cac13b6647a3b288835c5784e71c1514a5c5
# Bump when the FFmpeg configuration below changes: the marker holds it, so a new one rebuilds.
FFMPEG_CONFIG_REV=1
XZ_VER=5.6.3
# Ultimate's music and the themes' .opus files (CMakeLists.txt finds it as on the Mac; without it they are silent)
OPUS_VER=1.5.2
OPUS_SHA256=65c1d2f78b9f2fb20082c38cbe47c951ad5839345876e46941612ee87f9a7ce1
RUST_TARGET=x86_64-pc-windows-gnullvm
# The SDL_GPU backend's run-time shader chain (CMakeLists.txt SM_GPU, docs/sdl_gpu_port.md "Windows and Linux"): glslang (GLSL ->
# SPIR-V), SPIRV-Tools' optimizer and SPIRV-Cross (reflection; SPIR-V -> HLSL for D3D12), static, all four from one Vulkan SDK
# release. GitHub's tag tarballs, sha256-pinned (tools/linux/build.sh pins the same ones).
SPV_SDK=vulkan-sdk-1.4.341.0
GLSLANG_SHA256=18cdf7d40a39001dde842c6a1338b2c9321ac5e487139b9d52b4b9c666da3c86
SPIRV_CROSS_SHA256=b2665ac9ddb65ff75a7ca2f6d410e73da443692742a1e3a5b7728ca6069a400c
SPIRV_HEADERS_SHA256=cab0a654c4917e16367483296b44cdb1d614e3120c721beafcd37e3a8580486c
SPIRV_TOOLS_SHA256=15bfb678138cdf9cd1480dfb952547bbb66b763a735b6d5582578572f5c2e6f9

BUILD="${SM_WIN_BUILD_DIR:-$W/build}"
TARGETS="${SM_WIN_TARGETS:-}"
LLVM_MINGW="$W/llvm-mingw"
PREFIX="$W/deps"
SRC="$W/src"
TOOLCHAIN="$ROOT/tools/windows/mingw-toolchain.cmake"
export LLVM_MINGW SM_WIN_PREFIX="$PREFIX"
# pkg-config must only see the cross-built packages, never Homebrew's.
export PKG_CONFIG_LIBDIR="$PREFIX/lib/pkgconfig" PKG_CONFIG_PATH=""
CROSS=(-G Ninja -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" -DLLVM_MINGW="$LLVM_MINGW" -DSM_WIN_PREFIX="$PREFIX"
       -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PREFIX")

log() { printf '\n== %s\n' "$*"; }

fetch() {   # fetch URL FILE: download once into $SRC
    mkdir -p "$SRC"
    if [[ ! -f "$SRC/$2" ]]; then
        curl -fL --retry 3 -o "$SRC/$2.part" "$1"
        mv -f "$SRC/$2.part" "$SRC/$2"
    fi
}

stage_toolchain() {
    [[ -x "$LLVM_MINGW/bin/x86_64-w64-mingw32-clang" ]] && return
    log "toolchain: llvm-mingw $LLVM_MINGW_VER"
    local f="llvm-mingw-$LLVM_MINGW_VER-ucrt-macos-universal"
    fetch "https://github.com/mstorsjo/llvm-mingw/releases/download/$LLVM_MINGW_VER/$f.tar.xz" "$f.tar.xz"
    echo "$LLVM_MINGW_SHA256  $SRC/$f.tar.xz" | shasum -a 256 -c -
    tar -xf "$SRC/$f.tar.xz" -C "$W"
    rm -rf "$LLVM_MINGW"
    mv "$W/$f" "$LLVM_MINGW"
    rm -f "$SRC/$f.tar.xz"
}

stage_deps() {
    mkdir -p "$PREFIX" "$W/deps-build"
    if [[ ! -f "$PREFIX/lib/libz.a" ]]; then
        log "deps: zlib $ZLIB_VER"
        fetch "https://github.com/madler/zlib/releases/download/v$ZLIB_VER/zlib-$ZLIB_VER.tar.gz" "zlib-$ZLIB_VER.tar.gz"
        tar -xzf "$SRC/zlib-$ZLIB_VER.tar.gz" -C "$W/deps-build"
        cmake -S "$W/deps-build/zlib-$ZLIB_VER" -B "$W/deps-build/zlib" "${CROSS[@]}" \
              -DZLIB_BUILD_SHARED=OFF -DZLIB_BUILD_TESTING=OFF >/dev/null
        cmake --build "$W/deps-build/zlib" -j "$JOBS" >/dev/null
        cmake --install "$W/deps-build/zlib" >/dev/null
        # zlib names its static library libzs.a; FindZLIB looks for libz.a.
        [[ -f "$PREFIX/lib/libz.a" ]] || cp "$PREFIX/lib/libzs.a" "$PREFIX/lib/libz.a"
        rm -f "$PREFIX"/lib/libz*.dll.a "$PREFIX"/bin/*zlib*.dll
    fi
    if [[ ! -f "$PREFIX/lib/libzstd.a" ]]; then
        log "deps: zstd $ZSTD_VER"
        fetch "https://github.com/facebook/zstd/releases/download/v$ZSTD_VER/zstd-$ZSTD_VER.tar.gz" "zstd-$ZSTD_VER.tar.gz"
        tar -xzf "$SRC/zstd-$ZSTD_VER.tar.gz" -C "$W/deps-build"
        cmake -S "$W/deps-build/zstd-$ZSTD_VER/build/cmake" -B "$W/deps-build/zstd" "${CROSS[@]}" \
              -DZSTD_BUILD_SHARED=OFF -DZSTD_BUILD_STATIC=ON -DZSTD_BUILD_PROGRAMS=OFF -DZSTD_BUILD_TESTS=OFF >/dev/null
        cmake --build "$W/deps-build/zstd" -j "$JOBS" >/dev/null
        cmake --install "$W/deps-build/zstd" >/dev/null
    fi
    if [[ ! -f "$PREFIX/lib/liblzma.a" ]]; then
        log "deps: xz (liblzma) $XZ_VER"
        fetch "https://github.com/tukaani-project/xz/releases/download/v$XZ_VER/xz-$XZ_VER.tar.gz" "xz-$XZ_VER.tar.gz"
        tar -xzf "$SRC/xz-$XZ_VER.tar.gz" -C "$W/deps-build"
        cmake -S "$W/deps-build/xz-$XZ_VER" -B "$W/deps-build/xz" "${CROSS[@]}" -DBUILD_SHARED_LIBS=OFF \
              -DXZ_TOOL_XZ=OFF -DXZ_TOOL_XZDEC=OFF -DXZ_TOOL_LZMADEC=OFF -DXZ_TOOL_LZMAINFO=OFF -DXZ_TOOL_SCRIPTS=OFF \
              -DXZ_DOC=OFF -DXZ_NLS=OFF -DBUILD_TESTING=OFF >/dev/null
        cmake --build "$W/deps-build/xz" -j "$JOBS" >/dev/null
        cmake --install "$W/deps-build/xz" >/dev/null
    fi
    if [[ ! -f "$PREFIX/lib/libopus.a" ]]; then
        log "deps: libopus $OPUS_VER (static)"
        fetch "https://downloads.xiph.org/releases/opus/opus-$OPUS_VER.tar.gz" "opus-$OPUS_VER.tar.gz"
        echo "$OPUS_SHA256  $SRC/opus-$OPUS_VER.tar.gz" | shasum -a 256 -c - >/dev/null
        tar -xzf "$SRC/opus-$OPUS_VER.tar.gz" -C "$W/deps-build"
        cmake -S "$W/deps-build/opus-$OPUS_VER" -B "$W/deps-build/opus" "${CROSS[@]}" -DBUILD_SHARED_LIBS=OFF \
              -DOPUS_BUILD_TESTING=OFF -DOPUS_BUILD_PROGRAMS=OFF -DOPUS_INSTALL_PKG_CONFIG_MODULE=OFF >/dev/null
        cmake --build "$W/deps-build/opus" -j "$JOBS" >/dev/null
        cmake --install "$W/deps-build/opus" >/dev/null
    fi
    if [[ ! -f "$PREFIX/include/libusb-1.0/libusb.h" ]]; then
        log "deps: libusb $LIBUSB_VER"
        fetch "https://github.com/libusb/libusb/releases/download/v$LIBUSB_VER/libusb-$LIBUSB_VER.tar.bz2" "libusb-$LIBUSB_VER.tar.bz2"
        tar -xjf "$SRC/libusb-$LIBUSB_VER.tar.bz2" -C "$W/deps-build"
        (cd "$W/deps-build/libusb-$LIBUSB_VER" && export PATH="$LLVM_MINGW/bin:$PATH" &&
         ./configure --host=x86_64-w64-mingw32 --prefix="$PREFIX" \
             --enable-static --disable-shared --disable-examples-build --disable-tests-build >/dev/null &&
         make -j "$JOBS" >/dev/null 2>&1 && make install >/dev/null)
    fi
    # SDL3 with our patches (tools/windows/sdl3-*.patch) applied to a copy of $SDL3_SRC; the marker holds their hash, so a new or
    # changed patch rebuilds it. sdl3-d3d12-descriptor-heaps.patch: SDL's D3D12 driver wrote a draw's descriptor tables past the end
    # of its GPU descriptor heaps (docs/sdl_gpu_port.md "The D3D12 hang").
    local sdl_rev
    sdl_rev="$(cat "$ROOT"/tools/windows/sdl3-*.patch | shasum | cut -c1-16)"
    if [[ "$(cat "$PREFIX/.sdl3-done" 2>/dev/null)" != "$sdl_rev" ]]; then
        log "deps: SDL3 from $SDL3_SRC (libusb for the GameCube adapter), patched: $(cd "$ROOT/tools/windows" && echo sdl3-*.patch)"
        rm -rf "$W/deps-build/sdl3-src" "$W/deps-build/sdl3"
        cp -R "$SDL3_SRC" "$W/deps-build/sdl3-src"
        local p
        for p in "$ROOT"/tools/windows/sdl3-*.patch; do patch -s -d "$W/deps-build/sdl3-src" -p1 < "$p"; done
        # libusb is linked into SDL3.dll (not loaded at run time): one DLL fewer next to the exe.
        cmake -S "$W/deps-build/sdl3-src" -B "$W/deps-build/sdl3" "${CROSS[@]}" \
              -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF \
              -DSDL_HIDAPI=ON -DSDL_HIDAPI_LIBUSB=ON -DSDL_HIDAPI_LIBUSB_SHARED=OFF \
              -DLibUSB_INCLUDE_PATH="$PREFIX/include/libusb-1.0" -DLibUSB_LIBRARY="$PREFIX/lib/libusb-1.0.a" \
              -DSDL_VENDOR_INFO="smashengine (libusb)" >/dev/null
        grep -q "define HAVE_LIBUSB 1" "$W/deps-build/sdl3"/include-config-*/build_config/SDL_build_config.h ||
            { echo "SDL3 was configured without libusb (see $W/deps-build/sdl3/CMakeFiles/CMakeConfigureLog.yaml)" >&2; exit 1; }
        cmake --build "$W/deps-build/sdl3" -j "$JOBS" >/dev/null
        cmake --install "$W/deps-build/sdl3" >/dev/null
        echo "$sdl_rev" > "$PREFIX/.sdl3-done"
    fi
    if [[ "$(cat "$PREFIX/.spv-done" 2>/dev/null)" != "$SPV_SDK" ]]; then
        stage_spv
        echo "$SPV_SDK" > "$PREFIX/.spv-done"
    fi
    local ffmark="ffmpeg $FFMPEG_VER dav1d $DAV1D_VER rev $FFMPEG_CONFIG_REV"
    if [[ "$(cat "$PREFIX/.ffmpeg-done" 2>/dev/null)" != "$ffmark" ]]; then
        stage_ffmpeg
        echo "$ffmark" > "$PREFIX/.ffmpeg-done"
    fi
}

# glslang, SPIRV-Tools (with SPIRV-Headers) and SPIRV-Cross, static, into $PREFIX: the SDL_GPU backend's shader chain.
spv_unpack() {   # spv_unpack REPO SHA256: the tag's tarball, checked, unpacked into $W/deps-build/REPO
    fetch "https://github.com/KhronosGroup/$1/archive/refs/tags/$SPV_SDK.tar.gz" "$1-$SPV_SDK.tar.gz"
    echo "$2  $SRC/$1-$SPV_SDK.tar.gz" | shasum -a 256 -c - >/dev/null
    rm -rf "$W/deps-build/$1-$SPV_SDK" && tar -xzf "$SRC/$1-$SPV_SDK.tar.gz" -C "$W/deps-build"
}
stage_spv() {
    local t0=$SECONDS b="$W/deps-build"
    log "deps: glslang, SPIRV-Tools, SPIRV-Cross $SPV_SDK (static)"
    spv_unpack SPIRV-Headers "$SPIRV_HEADERS_SHA256"
    spv_unpack SPIRV-Tools "$SPIRV_TOOLS_SHA256"
    spv_unpack glslang "$GLSLANG_SHA256"
    spv_unpack SPIRV-Cross "$SPIRV_CROSS_SHA256"
    cmake -S "$b/SPIRV-Tools-$SPV_SDK" -B "$b/spvtools" "${CROSS[@]}" -DSPIRV-Headers_SOURCE_DIR="$b/SPIRV-Headers-$SPV_SDK" \
          -DSPIRV_SKIP_TESTS=ON -DSPIRV_SKIP_EXECUTABLES=ON -DSPIRV_WERROR=OFF -DSPIRV_TOOLS_BUILD_STATIC=ON -DBUILD_SHARED_LIBS=OFF \
          -DSPIRV_TOOLS_INSTALL_EMACS_HELPERS=OFF >/dev/null
    cmake --build "$b/spvtools" -j "$JOBS" >/dev/null
    cmake --install "$b/spvtools" >/dev/null
    # glslang without its own optimizer hook (ENABLE_OPT=OFF): the engine runs SPIRV-Tools itself (gfx_spvopt.cpp)
    cmake -S "$b/glslang-$SPV_SDK" -B "$b/glslang" "${CROSS[@]}" -DENABLE_OPT=OFF -DGLSLANG_TESTS=OFF -DENABLE_GLSLANG_BINARIES=OFF \
          -DENABLE_HLSL=OFF -DBUILD_SHARED_LIBS=OFF -DGLSLANG_ENABLE_INSTALL=ON >/dev/null
    cmake --build "$b/glslang" -j "$JOBS" >/dev/null
    cmake --install "$b/glslang" >/dev/null
    cmake -S "$b/SPIRV-Cross-$SPV_SDK" -B "$b/spvcross" "${CROSS[@]}" -DSPIRV_CROSS_SHARED=OFF -DSPIRV_CROSS_STATIC=ON \
          -DSPIRV_CROSS_CLI=OFF -DSPIRV_CROSS_ENABLE_TESTS=OFF -DSPIRV_CROSS_ENABLE_CPP=OFF >/dev/null
    cmake --build "$b/spvcross" -j "$JOBS" >/dev/null
    cmake --install "$b/spvcross" >/dev/null
    rm -rf "$b"/SPIRV-Headers-$SPV_SDK "$b"/SPIRV-Tools-$SPV_SDK "$b"/glslang-$SPV_SDK "$b"/SPIRV-Cross-$SPV_SDK "$b"/spvtools "$b"/glslang "$b"/spvcross
    log "deps: shader libraries built in $((SECONDS - t0)) s"
}

# dav1d (static) and FFmpeg (shared DLLs) for video playback. Only decoding of the codecs and containers the
# themes accept, from memory or a file through the engine's own AVIO: no protocols, no network, no encoders,
# muxers, filters or devices, no external libraries but dav1d, and nothing autodetected but the D3D11/DXVA2
# hwaccels and Win32 threads asked for by name. LGPL (no --enable-gpl/nonfree/version3).
stage_ffmpeg() {
    local t0=$SECONDS b="$W/deps-build"
    log "deps: dav1d $DAV1D_VER (static)"
    fetch "https://downloads.videolan.org/pub/videolan/dav1d/$DAV1D_VER/dav1d-$DAV1D_VER.tar.xz" "dav1d-$DAV1D_VER.tar.xz"
    echo "$DAV1D_SHA256  $SRC/dav1d-$DAV1D_VER.tar.xz" | shasum -a 256 -c - >/dev/null
    rm -rf "$b/dav1d-$DAV1D_VER"
    tar -xf "$SRC/dav1d-$DAV1D_VER.tar.xz" -C "$b"
    cat > "$b/dav1d-$DAV1D_VER/cross.meson" <<EOF
[binaries]
c = '$LLVM_MINGW/bin/x86_64-w64-mingw32-clang'
ar = '$LLVM_MINGW/bin/llvm-ar'
strip = '$LLVM_MINGW/bin/llvm-strip'
windres = '$LLVM_MINGW/bin/x86_64-w64-mingw32-windres'
nasm = '$(command -v nasm)'
[host_machine]
system = 'windows'
cpu_family = 'x86_64'
cpu = 'x86_64'
endian = 'little'
EOF
    meson setup "$b/dav1d-$DAV1D_VER/build" "$b/dav1d-$DAV1D_VER" --cross-file "$b/dav1d-$DAV1D_VER/cross.meson" \
          --prefix="$PREFIX" --libdir=lib --buildtype=release --default-library=static \
          -Denable_tools=false -Denable_tests=false -Denable_examples=false >/dev/null
    ninja -C "$b/dav1d-$DAV1D_VER/build" >/dev/null
    ninja -C "$b/dav1d-$DAV1D_VER/build" install >/dev/null
    rm -rf "$b/dav1d-$DAV1D_VER"

    log "deps: FFmpeg $FFMPEG_VER (trimmed, shared, LGPL)"
    fetch "https://ffmpeg.org/releases/ffmpeg-$FFMPEG_VER.tar.xz" "ffmpeg-$FFMPEG_VER.tar.xz"
    echo "$FFMPEG_SHA256  $SRC/ffmpeg-$FFMPEG_VER.tar.xz" | shasum -a 256 -c - >/dev/null
    rm -rf "$b/ffmpeg-$FFMPEG_VER"
    tar -xf "$SRC/ffmpeg-$FFMPEG_VER.tar.xz" -C "$b"
    local hw="" c
    for c in h264 hevc vp9 av1; do hw+="${c}_d3d11va,${c}_d3d11va2,${c}_dxva2,"; done
    (cd "$b/ffmpeg-$FFMPEG_VER" && export PATH="$LLVM_MINGW/bin:$PATH" &&
     ./configure --prefix="$PREFIX" --enable-cross-compile --target-os=mingw32 --arch=x86_64 \
         --cross-prefix=x86_64-w64-mingw32- --cc=x86_64-w64-mingw32-clang --cxx=x86_64-w64-mingw32-clang++ \
         --ar=llvm-ar --nm=llvm-nm --ranlib=llvm-ranlib --strip=llvm-strip --windres=x86_64-w64-mingw32-windres \
         --x86asmexe=nasm --pkg-config=pkg-config --pkg-config-flags=--static \
         --enable-shared --disable-static --enable-stripping --disable-debug --disable-doc --disable-programs \
         --disable-autodetect --enable-w32threads --enable-d3d11va --enable-dxva2 \
         --disable-network --disable-avdevice --disable-avfilter \
         --disable-everything --enable-swscale --enable-swresample --enable-libdav1d \
         --enable-decoder=h264,hevc,vp8,vp9,av1,libdav1d,aac,aac_latm,mp3,mp3float,opus,vorbis,flac \
         --enable-decoder=pcm_s16le,pcm_s16be,pcm_s24le,pcm_s32le,pcm_f32le,pcm_u8,pcm_alaw,pcm_mulaw \
         --enable-demuxer=mov,matroska,ogg,mp3,wav \
         --enable-parser=h264,hevc,vp8,vp9,av1,aac,aac_latm,mpegaudio,opus,vorbis,flac \
         --enable-hwaccel="${hw%,}" >"$b/ffmpeg-configure.log" &&
     make -j "$JOBS" >/dev/null 2>&1 && make install >/dev/null) ||
        { echo "FFmpeg failed: see $b/ffmpeg-configure.log, $b/ffmpeg-$FFMPEG_VER/ffbuild/config.log" >&2; exit 1; }
    grep -qE '^CONFIG_GPL=yes|^CONFIG_NONFREE=yes' "$b/ffmpeg-$FFMPEG_VER/ffbuild/config.mak" &&
        { echo "FFmpeg was configured non-LGPL" >&2; exit 1; }
    # nor any protocol or the network (video.c reads through its own AVIO; tools/macos/ffmpeg.sh checks the same)
    grep -qE '^CONFIG_NETWORK=yes|^CONFIG_[A-Z0-9_]+_PROTOCOL=yes' "$b/ffmpeg-$FFMPEG_VER/ffbuild/config.mak" &&
        { echo "FFmpeg was configured with a protocol or the network" >&2; exit 1; }
    rm -rf "$b/ffmpeg-$FFMPEG_VER" "$PREFIX/share/ffmpeg"
    log "deps: dav1d + FFmpeg built in $((SECONDS - t0)) s"
}

stage_ultx() {
    local rust="$W/rust"
    export RUSTUP_HOME="$rust/rustup" CARGO_HOME="$rust/cargo"
    if [[ ! -x "$CARGO_HOME/bin/cargo" ]]; then
        log "ultx: private rustup under $rust"
        mkdir -p "$rust"
        local host; host="$(uname -m | sed 's/arm64/aarch64/')-apple-darwin"
        curl -fL --retry 3 -o "$rust/rustup-init" "https://static.rust-lang.org/rustup/dist/$host/rustup-init"
        chmod +x "$rust/rustup-init"
        "$rust/rustup-init" -y --no-modify-path --profile minimal --default-toolchain stable --target "$RUST_TARGET" >/dev/null
        rm -f "$rust/rustup-init"
    fi
    log "ultx: cargo build --target $RUST_TARGET"
    local t="${RUST_TARGET//-/_}"
    # The linker and the C compiler for zstd-sys are llvm-mingw's.
    env PATH="$CARGO_HOME/bin:$LLVM_MINGW/bin:$PATH" \
        "CARGO_TARGET_$(echo "$t" | tr a-z A-Z)_LINKER=x86_64-w64-mingw32-clang" \
        "CC_$t=x86_64-w64-mingw32-clang" "AR_$t=llvm-ar" \
        "CARGO_TARGET_$(echo "$t" | tr a-z A-Z)_RUSTFLAGS=-C target-feature=+crt-static" \
        cargo build --release --manifest-path "$ROOT/tools/import/ultimate/Cargo.toml" \
            --target "$RUST_TARGET" --target-dir "$W/ultx-target"
}

stage_engine() {
    log "engine: cmake ($BUILD_TYPE) -> $BUILD"
    cmake -S "$ROOT" -B "$BUILD" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" -DLLVM_MINGW="$LLVM_MINGW" \
          -DSM_WIN_PREFIX="$PREFIX" -DCMAKE_BUILD_TYPE="$BUILD_TYPE" -DSM_FRONTEND=ON -DSM_VIDEO="${SM_VIDEO:-ON}" \
          -DSM_SDL3_DIR="$PREFIX" -DSM_GPU_PREFIX="$PREFIX" -DSM_GPU=ON -DSM_IMGUI_DIR="$IMGUI_DIR" -DSM_RUNTIME_SOURCE_DIR="$WIN_DIR/src" -DSM_DEV_TOOLS="$DEV_TOOLS" \
          -DZLIB_ROOT="$PREFIX" -DZLIB_USE_STATIC_LIBS=ON \
          -DZSTD_INCLUDE_DIR="$PREFIX/include" -DZSTD_LIBRARY="$PREFIX/lib/libzstd.a" \
          -DOPUS_INCLUDE_DIR="$PREFIX/include/opus" -DOPUS_LIBRARY="$PREFIX/lib/libopus.a" >/dev/null
    # shellcheck disable=SC2086
    cmake --build "$BUILD" -j "$JOBS" ${TARGETS:+--target $TARGETS}
}

stage_package() {
    local name=smashengine-windows-x64 pk="${SM_WIN_PACKAGE_DIR:-$W}"
    local out="$pk/$name"
    mkdir -p "$pk"
    log "package: $out.zip"
    rm -rf "$out" "$out.zip"
    mkdir -p "$out/data"
    cp "$BUILD/smashengine.exe" "$PREFIX/bin/SDL3.dll" "$out/"
    cp "$W/ultx-target/$RUST_TARGET/release/ultx.exe" "$out/"
    # data/ as git tracks it (css/, fonts/, themes/): never the checkout's git-ignored media (themes/*/media, the player's own pictures
    # and songs) or untracked files; SM_WIN_PACKAGE_IGNORED=1 copies the folder as it is
    if [ "${SM_WIN_PACKAGE_IGNORED:-0}" = 1 ] || ! git -C "$ROOT" rev-parse --git-dir >/dev/null 2>&1; then
        cp -R "$ROOT"/data/. "$out/data/"
    else
        (cd "$ROOT" && git ls-files -z data | while IFS= read -r -d '' f; do [ -f "$f" ] && mkdir -p "$out/$(dirname "$f")" && cp "$f" "$out/$f"; done)
    fi
    # Less what the shipped game never reaches: the unlisted themes, the background presets no shipped theme names, the developer
    # files and test fixtures (tools/package_exclude.py; they stay in the repo)
    local x
    python3 "$ROOT/tools/package_exclude.py" --root "$ROOT" | while IFS= read -r x; do [ -n "$x" ] && rm -rf "${out:?}/$x"; done
    # The cache tools: next to the exe, where they find data/ too. The headless netplay peers (smpeer, sessionpeer: test drivers that
    # host or join a room, or dial a direct UDP peer, research/release/network_ffmpeg_audit.md) only in a developer build's package.
    for t in smcache smlibrary; do cp "$BUILD/$t.exe" "$out/"; done
    if [ "$DEV_TOOLS" = ON ]; then for t in smpeer sessionpeer; do cp "$BUILD/$t.exe" "$out/"; done; fi
    # The select screen's portraits are baked from the player's own games on their machine (research/ui/baked_portraits.md,
    # README.txt "Portraits"): the tool beside the exe, where it finds data/ as the app does.
    cp "$BUILD/portraitbake.exe" "$out/"
    cp "$ROOT/tools/windows/README-windows.txt" "$out/README.txt"
    cp "$ROOT/docs/ONLINE.md" "$out/ONLINE.md"   # "Playing online": hosting, VPNs, port forwarding
    # FFmpeg's DLLs (stage_ffmpeg) only when the engine was built with video (SM_VIDEO=OFF builds don't
    # link libav and don't ship them). Their own imports are checked with the exes'.
    local ffdlls=()
    if grep -q '^SM_VIDEO:BOOL=ON' "$BUILD/CMakeCache.txt"; then
        local d
        for d in avcodec avformat avutil swscale swresample; do cp "$PREFIX"/bin/$d-[0-9]*.dll "$out/"; done
        ffdlls=("$out"/av*-[0-9]*.dll "$out"/sw*-[0-9]*.dll)
    fi
    # Nothing but system DLLs, SDL3.dll, FFmpeg's and the UCRT may be imported.
    local bad; bad="$("$LLVM_MINGW/bin/llvm-objdump" -p "$out"/*.exe ${ffdlls[@]+"${ffdlls[@]}"} | awk '/DLL Name:/ {print $3}' |
                     sort -u | grep -viE '^(SDL3|KERNEL32|USER32|GDI32|SHELL32|ADVAPI32|WS2_32|IPHLPAPI|OLE32|OPENGL32|WINMM|bcrypt|bcryptprimitives|ntdll|userenv|ucrtbase|api-ms-win-.*|avcodec-[0-9]+|avformat-[0-9]+|avutil-[0-9]+|swscale-[0-9]+|swresample-[0-9]+)\.dll$' || true)"
    [[ -z "$bad" ]] || { echo "unexpected DLL imports: $bad" >&2; exit 1; }
    if [ "${SM_WIN_PACKAGE_ZIP:-1}" = 1 ]; then (cd "$pk" && rm -f "$name.zip" && python3 -m zipfile -c "$name.zip" "$name/"); fi
    du -sh "$out"
    [ ! -f "$out.zip" ] || du -sh "$out.zip"
}

mkdir -p "$W"
stages=("$@")
[[ ${#stages[@]} -gt 0 ]] || stages=(toolchain deps ultx engine package)
for s in "${stages[@]}"; do
    case "$s" in
        toolchain|deps|ultx|engine|package) "stage_$s" ;;
        spv) mkdir -p "$W/deps-build"; stage_spv; echo "$SPV_SDK" > "$PREFIX/.spv-done" ;;   # (again: the shader libraries only)
        *) echo "unknown stage: $s" >&2; exit 2 ;;
    esac
done
