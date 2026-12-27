#!/bin/bash
# s4_11_build.sh: build sm4shsim of this worktree into the S4-11 cache build directory (errors only).
B=${B:-$SM_CACHE_DIR/s4_11}
cmake --build "$B/build" --target sm4shsim -j3 2>&1 | grep -E 'error|Linking C executable' | head -20
