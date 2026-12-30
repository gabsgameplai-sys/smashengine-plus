#!/usr/bin/env bash
# ffmpeg.sh — the trimmed LGPL FFmpeg for the macOS app's theme videos (SM_VIDEO, engine/frontend/app/video.c): the
# same decoders, demuxers and parsers as tools/windows/build.sh's stage_ffmpeg, with VideoToolbox's hwaccels in place of
# D3D11VA/DXVA2 and dav1d (BSD) linked statically into avcodec. Shared dylibs with an @rpath install name, so a packaged
# app carries them next to itself. No protocols, no network, no encoders, muxers, filters or devices; LGPL (checked).
# Research: research/release/network_ffmpeg_audit.md.
#
#   tools/macos/ffmpeg.sh            builds into $SM_MAC_FFMPEG (default $SM_CACHE_DIR/build/macos/ffmpeg)
#   then: PKG_CONFIG_PATH=$SM_MAC_FFMPEG/lib/pkgconfig cmake ... -DSM_VIDEO=ON
#         (the app then links these instead of Homebrew's, whose FFmpeg is a GPL build with every protocol)
#
# Needs: curl, meson, ninja, pkg-config, Xcode's clang. The tarballs and their sha256s are tools/windows/build.sh's.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PREFIX="${SM_MAC_FFMPEG:-${SM_CACHE_DIR:-/tmp/smashengine}/build/macos/ffmpeg}"
WORK="${SM_MAC_WORK:-${SM_CACHE_DIR:-/tmp/smashengine}/build/macos}"
JOBS="${JOBS:-6}"
pin() { sed -n "s/^$1=//p" "$ROOT/tools/windows/build.sh" | head -1; }
FFMPEG_VER=$(pin FFMPEG_VER) FFMPEG_SHA256=$(pin FFMPEG_SHA256) DAV1D_VER=$(pin DAV1D_VER) DAV1D_SHA256=$(pin DAV1D_SHA256)
SRC="$WORK/src" B="$WORK/build"
mkdir -p "$SRC" "$B" "$PREFIX"
fetch() {   # fetch URL FILE SHA256: once into $SRC (the Windows build's download is reused when it is there)
    local w="${SM_WIN_WORK:-${SM_CACHE_DIR:-/tmp/smashengine}/build/windows}/src/$2"
    [[ -f "$SRC/$2" ]] || { [[ -f "$w" ]] && cp "$w" "$SRC/$2"; } || curl -fL --retry 3 -o "$SRC/$2" "$1"
    echo "$3  $SRC/$2" | shasum -a 256 -c - >/dev/null
}

fetch "https://downloads.videolan.org/pub/videolan/dav1d/$DAV1D_VER/dav1d-$DAV1D_VER.tar.xz" "dav1d-$DAV1D_VER.tar.xz" "$DAV1D_SHA256"
rm -rf "$B/dav1d-$DAV1D_VER" && tar -xf "$SRC/dav1d-$DAV1D_VER.tar.xz" -C "$B"
meson setup "$B/dav1d-$DAV1D_VER/build" "$B/dav1d-$DAV1D_VER" --prefix="$PREFIX" --libdir=lib --buildtype=release \
      --default-library=static -Denable_tools=false -Denable_tests=false -Denable_examples=false >/dev/null
ninja -C "$B/dav1d-$DAV1D_VER/build" >/dev/null && ninja -C "$B/dav1d-$DAV1D_VER/build" install >/dev/null
rm -rf "$B/dav1d-$DAV1D_VER"

fetch "https://ffmpeg.org/releases/ffmpeg-$FFMPEG_VER.tar.xz" "ffmpeg-$FFMPEG_VER.tar.xz" "$FFMPEG_SHA256"
rm -rf "$B/ffmpeg-$FFMPEG_VER" && tar -xf "$SRC/ffmpeg-$FFMPEG_VER.tar.xz" -C "$B"
hw="" && for c in h264 hevc vp9 av1; do hw+="${c}_videotoolbox,"; done
(cd "$B/ffmpeg-$FFMPEG_VER" &&
 PKG_CONFIG_PATH="$PREFIX/lib/pkgconfig" PKG_CONFIG_LIBDIR="$PREFIX/lib/pkgconfig" ./configure --prefix="$PREFIX" \
     --pkg-config=pkg-config --pkg-config-flags=--static --install-name-dir='@rpath' \
     --enable-shared --disable-static --enable-stripping --disable-debug --disable-doc --disable-programs \
     --disable-autodetect --enable-pthreads --enable-videotoolbox \
     --disable-network --disable-avdevice --disable-avfilter \
     --disable-everything --enable-swscale --enable-swresample --enable-libdav1d \
     --enable-decoder=h264,hevc,vp8,vp9,av1,libdav1d,aac,aac_latm,mp3,mp3float,opus,vorbis,flac \
     --enable-decoder=pcm_s16le,pcm_s16be,pcm_s24le,pcm_s32le,pcm_f32le,pcm_u8,pcm_alaw,pcm_mulaw \
     --enable-demuxer=mov,matroska,ogg,mp3,wav \
     --enable-parser=h264,hevc,vp8,vp9,av1,aac,aac_latm,mpegaudio,opus,vorbis,flac \
     --enable-hwaccel="${hw%,}" >"$B/ffmpeg-configure.log" &&
 make -j "$JOBS" >/dev/null 2>&1 && make install >/dev/null) ||
    { echo "FFmpeg failed: see $B/ffmpeg-configure.log, $B/ffmpeg-$FFMPEG_VER/ffbuild/config.log" >&2; exit 1; }
grep -qE '^CONFIG_GPL=yes|^CONFIG_NONFREE=yes' "$B/ffmpeg-$FFMPEG_VER/ffbuild/config.mak" &&
    { echo "FFmpeg was configured non-LGPL" >&2; exit 1; }
grep -qE '^CONFIG_NETWORK=yes|^CONFIG_[A-Z0-9_]+_PROTOCOL=yes' "$B/ffmpeg-$FFMPEG_VER/ffbuild/config.mak" &&
    { echo "FFmpeg was configured with a protocol or the network" >&2; exit 1; }
rm -rf "$B/ffmpeg-$FFMPEG_VER" "$PREFIX/share/ffmpeg"
du -ch "$PREFIX"/lib/lib{avcodec,avformat,avutil,swscale,swresample}.*.*.*.dylib | tail -1
