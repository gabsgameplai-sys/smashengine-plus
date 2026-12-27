#!/bin/sh
# build.sh [outdir]: build the Cemu probe library (default ~/emulator_codebases/probe-build/cemu)
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-$HOME/emulator_codebases/probe-build/cemu}
mkdir -p "$out"
cc -O2 -Wall -Wextra -Wno-unused-parameter -shared -fPIC -o "$out/sm4sh_probe.dylib" \
   "$here/sm4sh_probe.c" "$here/sm4sh_menu.c" "$here/sm4sh_layout.c" "$here/devserver.c"
echo "$out/sm4sh_probe.dylib"
