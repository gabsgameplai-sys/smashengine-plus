#!/bin/sh
# export.sh [EMU_DIR]: write the probe patches of the emulator checkouts (each on a local `probes` branch, its upstream as
# `origin`) into this folder: one plain diff per emulator against the upstream commit the branch starts from, and
# BASES.txt (each emulator's upstream and that commit). EMU_DIR: the checkouts (default $SM_EMU_DIR, else ~/emulator_codebases).
# Plain `git diff`: no commit authors or messages in the files. See README.md.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
emu=${1:-${SM_EMU_DIR:-$HOME/emulator_codebases}}
bases="$here/BASES.txt"
printf '# name  upstream  base commit (the patch applies to it with `git apply`)\n' > "$bases"

one() {   # one NAME DIR
    name=$1 dir=$emu/$2
    [ -d "$dir/.git" ] || { echo "export.sh: $dir: not a git checkout" >&2; exit 1; }
    if [ -n "$(git -C "$dir" status --porcelain --untracked-files=no)" ]; then
        echo "export.sh: $dir has uncommitted changes: commit them on probes first" >&2; exit 1
    fi
    base=
    for up in origin/HEAD origin/master origin/main master main; do
        base=$(git -C "$dir" merge-base probes "$up" 2>/dev/null) && break || base=
    done
    [ -n "$base" ] || { echo "export.sh: $dir: no upstream branch to diff probes against" >&2; exit 1; }
    url=$(git -C "$dir" remote get-url origin)
    printf '%s  %s  %s\n' "$name" "$url" "$base" >> "$bases"
    if git -C "$dir" diff --quiet "$base" probes; then
        rm -f "$here/$name.patch"
        echo "$name: unmodified ($base)"
        return
    fi
    git -C "$dir" -c core.quotepath=off diff --no-color --no-ext-diff "$base" probes > "$here/$name.patch"
    echo "$name: $(git -C "$dir" diff --shortstat "$base" probes)"
}

one dolphin dolphin
one cemu cemu
one eden eden
one gliden64 n64/GLideN64
one mupen64plus-core n64/mupen64plus-core
one mupen64plus-ui-console n64/mupen64plus-ui-console
one mupen64plus-rsp-hle n64/mupen64plus-rsp-hle
one mupen64plus-input-sdl n64/mupen64plus-input-sdl
one mupen64plus-audio-sdl n64/mupen64plus-audio-sdl
