#!/bin/bash
# s4_11_full.sh: the whole sm4sh suite (cache build and output) and the smoke scenarios; prints the summary lines and the failures.
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
B=${B:-$SM_CACHE_DIR/s4_11}
rm -rf "$B/suite"
"$ROOT/tools/suite.sh" -j 3 -b "$B/build" -o "$B/suite" sm4sh 2>&1 | grep -E 'FAIL|== '
SM_TRACES=${SM_TRACES:-$(dirname "$(git -C "$ROOT" rev-parse --path-format=absolute --git-common-dir)")/build-sim} "$ROOT/tests/sm4sh/smoke/run.sh" "$B/build/sm4shsim" "$B/smoke" 2>&1 | grep -E 'FAIL|== '
