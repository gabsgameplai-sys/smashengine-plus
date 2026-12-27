#!/bin/bash
# s4_11_family.sh [REGEX]: tools/suite.sh on the S4-11 scenarios (default ryu_|pikmin_) with the cache build, output on the cache drive.
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
B=${B:-$SM_CACHE_DIR/s4_11}
rm -rf "$B/suite"
SUITE_ONLY="^(${1:-ryu_|pikmin_}).*" SUITE_DIFFS=1 "$ROOT/tools/suite.sh" -j 3 -b "$B/build" -o "$B/suite" sm4sh 2>&1 | tail -${TAILN:-70}
