#!/usr/bin/env bash
# ship.sh — the ready-to-ship bundles: the app, its data/, the player's media and the content folder (tools/ship/README.md).
#
#   tools/ship/ship.sh [mac|windows|linux|all]...      (default: mac)
#
#   mac      a Release build (no developer tools) into $SM_SHIP_WORK/mac-build, then smashengine.app: the programs in Contents/MacOS,
#            data/ and content/ in Contents/Resources, the dylibs in Contents/Frameworks (relinked, otool -L checked), Info.plist,
#            signed ad hoc; zipped (ditto) as smashengine-macos-<arch>.zip
#   windows  tools/windows/build.sh (its stages: the cross toolchain, deps, ultx, the engine, the package of tracked data/), then
#            the media step on a copy of its package folder, zipped as smashengine-windows-x64.zip
#   linux    the media step on a Linux app/ folder (tools/linux/build.sh's package stage). It builds on the Linux machine over ssh, so:
#            SM_SHIP_LINUX_APP=DIR stages a local copy of such a folder; SM_SHIP_LINUX_BUILD=1 runs tools/linux/build.sh first and
#            fetches its app/ (rsync from $SM_LINUX_HOST:$SM_LINUX_DIR/app). Without either, linux is skipped (said so).
#   all      mac, windows, linux in turn (one at a time: each platform's staging folder is removed after its zip)
#
# Every bundle: data/ (and data_night/, the night pack's) as git tracks it, less tools/package_exclude.py's list and tools/ship/leave_out.txt's; plus the player's
# media (the git-ignored folders of $SM_SHIP_MEDIA_ROOT/data); plus content/ (the content folder: songs.toml, songs/,
# playlist.toml, the themes, rhythm/ charts, less leave_out.txt's charts and scratch). Then the slim step (ship.py slim: the music as
# Opus, WEEB TRASH's photos re-saved, then its pictures packed into data_night/themes/weeb_trash/media.smpack) and the check step (ship.py check): the contents by kind, the left-out paths asserted absent,
# every sound a list names there, the converted files decoded and timed, and on the Mac the bundled app started headless.
#
# Environment:
#   SM_SHIP_OUT         where the bundles go (default $SM_CACHE_DIR/ship; never the repo)
#   SM_SHIP_WORK        build trees and staging (default $SM_CACHE_DIR/build/ship)
#   SM_SHIP_MEDIA_ROOT  the checkout whose git-ignored media folders are copied (default: this one)
#   SM_SHIP_CONTENT     the content folder (default: $SM_THEMES_DIR, else the settings' themes_dir, else $SM_CACHE_DIR/themes)
#   SM_SHIP_WEEB        1 (default): the WEEB TRASH theme's media in (the files its tables name); 0: left out
#   SM_SHIP_SLIM        1 (default): the bundle's .mp3/.ogg music above 140 kbps as Opus 128 kbps, WEEB TRASH's photos re-saved at
#                       quality 92 when smaller (ship.py slim; the player's own files never change); 0: the originals ship
#   SM_SHIP_PACK        1 (default): WEEB TRASH's pictures in one pack file (ship.py slim; sm_filepack.h); 0: loose
#   SM_SHIP_CACHE       the converted files, by source hash and settings, and the pack (default $SM_CACHE_DIR/ship_cache)
#   SM_SHIP_NIGHT       split (default): the night pack (FRONTEND "The night pack": the night-only themes, night menu songs, night
#                       victory tables and voices, night-only library songs) leaves the bundle for smashengine-night-pack.zip
#                       (one for every platform: the files are the same), whose top folder data_night/ the player puts beside data/;
#                       in: the bundle carries data_night/ beside its data/ (night mode on out of the box), no night zip
#   SM_SHIP_VERSION     the night zip's version (default: CHANGELOG.md's latest "## X.Y.Z")
#   SM_SHIP_KEEP        1: keep the staged folder (the .app, the Windows folder) next to its zip
#   SM_SHIP_NO_LAUNCH   1: the check step doesn't start the app
#   SM_MAC_FFMPEG       the LGPL FFmpeg tools/macos/ffmpeg.sh builds (default $SM_CACHE_DIR/build/macos/ffmpeg; built when missing)
#   SM_MAC_MIN          the macOS deployment target (default 15.0: Homebrew's dylibs are built for it)
#   ULTX                a built ultx for the Mac (default: tools/import/ultimate/target/release/ultx, else cargo builds one)
#   JOBS                parallel build jobs
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="${SM_SHIP_OUT:-${SM_CACHE_DIR:?set SM_SHIP_OUT or SM_CACHE_DIR}/ship}"
WORK="${SM_SHIP_WORK:-${SM_CACHE_DIR:-/tmp/smashengine}/build/ship}"
MEDIA_ROOT="${SM_SHIP_MEDIA_ROOT:-$ROOT}"
JOBS="${JOBS:-$(sysctl -n hw.ncpu 2>/dev/null || nproc 2>/dev/null || echo 8)}"
PY=(python3 "$ROOT/tools/ship/ship.py")
NIGHT_DIR=data_night
VERSION="${SM_SHIP_VERSION:-$(sed -n 's/^## \([0-9][0-9.]*\)$/\1/p' "$ROOT/CHANGELOG.md" | head -1)}"
NIGHT_ARGS=()

log() { printf '\n== %s\n' "$*"; }
die() { echo "ship.sh: $*" >&2; exit 1; }

case "$OUT" in "$ROOT"|"$ROOT"/*) die "SM_SHIP_OUT is inside the repo: $OUT" ;; esac

content_dir() {
    if [ -n "${SM_SHIP_CONTENT:-}" ]; then echo "$SM_SHIP_CONTENT"; return; fi
    if [ -n "${SM_THEMES_DIR:-}" ]; then echo "$SM_THEMES_DIR"; return; fi
    local ini="$HOME/Library/Application Support/smashengine/frontend/settings.ini" t=""
    [ -f "$ini" ] && t="$(sed -n 's/^themes_dir=//p' "$ini" | head -1)"
    if [ -n "$t" ]; then echo "$t"; return; fi
    [ -n "${SM_CACHE_DIR:-}" ] || die "no content folder: set SM_SHIP_CONTENT, SM_THEMES_DIR or SM_CACHE_DIR"
    echo "$SM_CACHE_DIR/themes"
}
CONTENT="$(content_dir)"
[ -f "$CONTENT/songs.toml" ] || die "no songs.toml in the content folder $CONTENT (set SM_SHIP_CONTENT)"

# stage_common DATA CONTENT TAG: data/ already holds the tracked files; the media and the content folder go in, then the slim step
# (the music as Opus, WEEB TRASH's photos re-saved: the bundle's copies only; what it did into $WORK/slim-TAG.json for the check)
stage_common() {
    "${PY[@]}" media "$MEDIA_ROOT" "$1"
    # (the Mii fighters' faces, the player's tools/import/mii_faces.py output: the bundle's data/mii_faces, read when a player's cache
    # has none of their own; never in the repository; $SM_SHIP_MII_FACES, default $SM_CACHE_DIR/mii_faces; none there: plain heads)
    local faces="${SM_SHIP_MII_FACES:-${SM_CACHE_DIR:-}/mii_faces}"
    if compgen -G "$faces/*.face" >/dev/null; then mkdir -p "$1/mii_faces" && cp "$faces"/*.face "$1/mii_faces/"; log "mii faces: $(ls "$1/mii_faces" | wc -l | tr -d ' ') from $faces"
    else log "mii faces: none in $faces (the Miis get the plain head)"; fi
    "${PY[@]}" content "$CONTENT" "$2" "$1"
    "${PY[@]}" slim "$1" "$2" "$WORK/slim-$3.json"
}

# night_split DATA CONTENT TAG: the night pack's share of the staged bundle into $WORK/night-TAG/data_night (ship.py nightsplit), its list
# into $WORK/night-TAG.json; with SM_SHIP_NIGHT=in, then moved back into the bundle beside DATA. Sets NIGHT_ARGS for the check.
NIGHT_ZIPPED=""
night_split() {
    local nd="$WORK/night-$3"
    "${PY[@]}" nightsplit "$1" "$2" "$nd/$NIGHT_DIR" "$WORK/night-$3.json"
    NIGHT_ARGS=(--night "$nd/$NIGHT_DIR" --night-list "$WORK/night-$3.json")
    if [ "${SM_SHIP_NIGHT:-split}" = in ]; then
        rm -f "$nd/$NIGHT_DIR/README_NIGHT.txt"
        mv "$nd/$NIGHT_DIR" "$(dirname "$1")/$NIGHT_DIR"
        NIGHT_ARGS=()
        log "night pack: in the bundle ($(dirname "$1")/$NIGHT_DIR)"
    fi
}
# night_zip TAG: the night pack's zip, once a run (every platform's is the same files); the staging removed
night_zip() {
    local nd="$WORK/night-$1"
    if [ "${SM_SHIP_NIGHT:-split}" != in ] && [ -z "$NIGHT_ZIPPED" ]; then
        local z="$OUT/smashengine-night-pack.zip"   # one name every release: releases/latest/download/smashengine-night-pack.zip stays put
        rm -f "$z"
        "${PY[@]}" nightzip "$nd/$NIGHT_DIR" "$z"
        NIGHT_ZIPPED="$z"
        du -sh "$z"
    fi
    rm -rf "$nd" "$WORK/night-$1.json"
}

check_free() {   # keep 5 GB free on the disk the bundles go to
    local free; free=$(df -k "$OUT" | awk 'NR==2 {print $4}')
    [ "$free" -gt $((5 * 1024 * 1024)) ] || die "less than 5 GB free on $(df -h "$OUT" | awk 'NR==2 {print $1}'): stopping"
}

ship_mac() {
    local arch build="$WORK/mac-build" ff="${SM_MAC_FFMPEG:-${SM_CACHE_DIR:-/tmp/smashengine}/build/macos/ffmpeg}"
    arch="$(uname -m)"
    [ -f "$ff/lib/pkgconfig/libavcodec.pc" ] || SM_MAC_FFMPEG="$ff" "$ROOT/tools/macos/ffmpeg.sh"
    log "mac: Release build -> $build"
    # (no developer tools; the network as the Windows package has it: CMake's defaults; SM_RUNTIME_SOURCE_DIR "." so no path of
    # this machine is baked in: the app finds data/ in its bundle)
    PKG_CONFIG_PATH="$ff/lib/pkgconfig" cmake -S "$ROOT" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DSM_FRONTEND=ON \
        -DSM_DEV_TOOLS=OFF -DSM_VIDEO=ON -DSM_RUNTIME_SOURCE_DIR=. -DCMAKE_OSX_DEPLOYMENT_TARGET="${SM_MAC_MIN:-15.0}" >/dev/null
    cmake --build "$build" -j "$JOBS" --target smashengine smcache smlibrary portraitbake
    local ultx="${ULTX:-$ROOT/tools/import/ultimate/target/release/ultx}"
    # (a prebuilt ultx older than `ultx consts`, which Ultimate's preparation runs, is rebuilt)
    if [ ! -x "$ultx" ] || ! "$ultx" 2>&1 | grep -q "ultx consts"; then
        log "mac: ultx (cargo) -> $WORK/ultx-target"
        cargo build --release --manifest-path "$ROOT/tools/import/ultimate/Cargo.toml" --target-dir "$WORK/ultx-target"
        ultx="$WORK/ultx-target/release/ultx"
    fi

    local app="$OUT/smashengine.app" res
    res="$app/Contents/Resources"
    log "mac: $app"
    check_free
    rm -rf "$app"
    mkdir -p "$app/Contents/MacOS" "$res"
    local t
    for t in smashengine smcache smlibrary portraitbake; do cp "$build/$t" "$app/Contents/MacOS/"; done
    cp "$ultx" "$app/Contents/MacOS/ultx"
    strip -x "$app"/Contents/MacOS/*
    local ver; ver="$(git -C "$ROOT" log -1 --format=%cs | tr -d -)"
    cat > "$app/Contents/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleName</key><string>smashengine</string>
  <key>CFBundleDisplayName</key><string>smashengine</string>
  <key>CFBundleIdentifier</key><string>org.smashengine.app</string>
  <key>CFBundleExecutable</key><string>smashengine</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>0.$ver</string>
  <key>CFBundleVersion</key><string>$ver</string>
  <key>LSMinimumSystemVersion</key><string>${SM_MAC_MIN:-15.0}</string>
  <key>NSHighResolutionCapable</key><true/>
  <key>LSApplicationCategoryType</key><string>public.app-category.games</string>
</dict>
</plist>
EOF
    "${PY[@]}" data "$ROOT" "$res/data"
    stage_common "$res/data" "$res/content" mac
    night_split "$res/data" "$res/content" mac
    "${PY[@]}" macdeps "$app"
    local exe=(--exe "$app/Contents/MacOS/smashengine")
    [ "${SM_SHIP_NO_LAUNCH:-0}" = 1 ] && exe=()
    SM_SHIP_SCRATCH="$WORK" "${PY[@]}" check "$app" "$res/data" "$res/content" --slim "$WORK/slim-mac.json" ${exe[@]+"${exe[@]}"} ${NIGHT_ARGS[@]+"${NIGHT_ARGS[@]}"}
    local zip="$OUT/smashengine-macos-$arch.zip"
    rm -f "$zip"
    (cd "$OUT" && ditto -c -k --keepParent smashengine.app "$zip")
    [ "${SM_SHIP_KEEP:-0}" = 1 ] || rm -rf "$app"
    du -sh "$zip"
    night_zip mac
}

ship_windows() {
    local W="${SM_WIN_WORK:-${SM_CACHE_DIR:-/tmp/smashengine}/build/windows}" pk="$WORK/windows"
    log "windows: tools/windows/build.sh -> $pk"
    check_free
    # the package folder only (the zip is made below, with the media); everything else is build.sh's own
    SM_WIN_PACKAGE_DIR="$pk" SM_WIN_PACKAGE_ZIP=0 "$ROOT/tools/windows/build.sh" ${SM_SHIP_WIN_STAGES:-}
    local out="$pk/smashengine-windows-x64"
    [ -f "$out/smashengine.exe" ] || die "no $out/smashengine.exe"
    # (build.sh's package copies tracked data/ less package_exclude.py; leave_out.txt's data paths go here too)
    "${PY[@]}" data "$ROOT" "$WORK/windows-data.$$" >/dev/null && rm -rf "$out/data" && mv "$WORK/windows-data.$$" "$out/data"
    stage_common "$out/data" "$out/content" windows
    night_split "$out/data" "$out/content" windows
    "${PY[@]}" check "$out" "$out/data" "$out/content" --slim "$WORK/slim-windows.json" ${NIGHT_ARGS[@]+"${NIGHT_ARGS[@]}"}
    echo "(the Windows app is not started here: run it on Windows, as tools/windows/README.md)"
    local zip="$OUT/smashengine-windows-x64.zip"
    rm -f "$zip"
    (cd "$pk" && python3 -m zipfile -c "$zip" smashengine-windows-x64/)
    [ "${SM_SHIP_KEEP:-0}" = 1 ] || rm -rf "$out"
    du -sh "$zip"
    night_zip windows
}

ship_linux() {
    local app="${SM_SHIP_LINUX_APP:-}" stage="$WORK/linux/smashengine-linux-x86_64"
    if [ -z "$app" ] && [ "${SM_SHIP_LINUX_BUILD:-0}" = 1 ]; then
        "$ROOT/tools/linux/build.sh"
        app="$WORK/linux/app-fetched"
        rm -rf "$app" && mkdir -p "$app"
        rsync -a "${SM_LINUX_HOST:?set SM_LINUX_HOST (user@host)}:${SM_LINUX_DIR:-smashengine-perf}/app/" "$app/"
    fi
    if [ -z "$app" ]; then
        log "linux: skipped (it builds on the Linux machine: SM_SHIP_LINUX_APP=<a copy of tools/linux/build.sh's app/> or SM_SHIP_LINUX_BUILD=1)"
        return
    fi
    [ -d "$app" ] || die "SM_SHIP_LINUX_APP: no folder $app"
    log "linux: $app -> $stage"
    check_free
    rm -rf "$stage" && mkdir -p "$stage"
    local f
    for f in "$app"/*; do [ "$(basename "$f")" = data ] || cp -R "$f" "$stage/"; done
    "${PY[@]}" data "$ROOT" "$stage/data"
    stage_common "$stage/data" "$stage/content" linux
    night_split "$stage/data" "$stage/content" linux
    "${PY[@]}" check "$stage" "$stage/data" "$stage/content" --slim "$WORK/slim-linux.json" ${NIGHT_ARGS[@]+"${NIGHT_ARGS[@]}"}
    [ -x "$stage/smashengine" ] || echo "(no smashengine binary in $app: the folder holds data only)"
    local tarball="$OUT/smashengine-linux-x86_64.tar.gz"
    tar -C "$(dirname "$stage")" -czf "$tarball" "$(basename "$stage")"
    [ "${SM_SHIP_KEEP:-0}" = 1 ] || rm -rf "$stage"
    rm -rf "$WORK/linux/app-fetched"
    du -sh "$tarball"
    night_zip linux
}

mkdir -p "$OUT" "$WORK"
echo "content folder: $CONTENT"
echo "media from:     $MEDIA_ROOT/data"
echo "bundles into:   $OUT"
plats=("$@")
[ ${#plats[@]} -gt 0 ] || plats=(mac)
for p in "${plats[@]}"; do
    case "$p" in
        mac) ship_mac ;;
        windows) ship_windows ;;
        linux) ship_linux ;;
        all) ship_mac; ship_windows; ship_linux ;;
        *) die "unknown platform: $p (mac, windows, linux, all)" ;;
    esac
done
log "bundles"
ls -la "$OUT" | grep -E 'smashengine[-.]' || true
[ -n "$NIGHT_ZIPPED" ] && echo "night pack: $NIGHT_ZIPPED (top folder data_night/: beside data/; README_NIGHT.txt in it says where on each OS)"
true
