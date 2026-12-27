#!/bin/bash
# Builds the SDL_GPU spike programs into $OUT (default /tmp/smashengine/gpuspike/bin). Self-contained: no CMake.
#   SDL3         ~/sync/extern/sdl3-libusb          (3.4.10, the engine's)
#   shadercross  ~/sync/extern/SDL_shadercross/build (its dylib links /opt/homebrew's libSDL3, so a COPY is repointed
#                                                    at the engine's SDL3: two SDL3 images in one process would break)
#   glslang      /opt/homebrew (C API, libglslang + default resource limits)
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="${OUT:-/tmp/smashengine/gpuspike/bin}"
SDL="$HOME/sync/extern/sdl3-libusb"
SC="$HOME/sync/extern/SDL_shadercross"
BREW=/opt/homebrew
mkdir -p "$OUT"

# repointed shadercross
cp -f "$SC/build/libSDL3_shadercross.0.0.0.dylib" "$OUT/libSDL3_shadercross.dylib"
chmod u+w "$OUT/libSDL3_shadercross.dylib"
install_name_tool -id @rpath/libSDL3_shadercross.dylib "$OUT/libSDL3_shadercross.dylib"
install_name_tool -change "$BREW/opt/sdl3/lib/libSDL3.0.dylib" @rpath/libSDL3.0.dylib "$OUT/libSDL3_shadercross.dylib"
codesign -f -s - "$OUT/libSDL3_shadercross.dylib" 2>/dev/null

CFLAGS=(-O1 -g -std=gnu11 -Wall -Wno-unused-function -I"$SDL/include" -I"$SC/include" -I"$BREW/include" -I"$HERE")
LIBS=(-L"$SDL/lib" -L"$OUT" -L"$BREW/lib" -lSDL3 -lSDL3_shadercross -lglslang -lglslang-default-resource-limits
      -Wl,-rpath,"$SDL/lib" -Wl,-rpath,"$OUT" -Wl,-rpath,"$BREW/lib" -framework Foundation -lpthread)

# SPIRV-Tools optimizer (C++ API) behind a C function
c++ -O1 -std=c++17 -I"$BREW/include" -c "$HERE/spvopt.cpp" -o "$OUT/spvopt.o"
for p in basic chain pipes state; do
    [ -f "$HERE/$p.c" ] && cc "${CFLAGS[@]}" "$HERE/$p.c" "$OUT/spvopt.o" -o "$OUT/$p" "${LIBS[@]}" -lSPIRV-Tools-opt -lSPIRV-Tools -lc++
done
echo "built into $OUT"

# Q7: Dear ImGui + imgui_impl_sdlgpu3 (no platform backend, no window)
IMGUI="${IMGUI:-$HOME/sync/extern/imgui-1.92.5}"
c++ -O1 -std=c++17 -I"$SDL/include" -I"$IMGUI" "$HERE/imgui_spike.cpp" "$IMGUI/imgui.cpp" "$IMGUI/imgui_draw.cpp" "$IMGUI/imgui_tables.cpp" \
    "$IMGUI/imgui_widgets.cpp" "$IMGUI/backends/imgui_impl_sdlgpu3.cpp" -o "$OUT/imgui_spike" -L"$SDL/lib" -lSDL3 -Wl,-rpath,"$SDL/lib" -framework Foundation
echo "built imgui_spike"
