#!/bin/sh
# ult_fxnames.sh PKG... : `hash name` lines for ult_fxcmp.py --names (ef_common plus the named fighter packages).
#   tools/ult_fxnames.sh common mario fox > /tmp/smashengine/ulteff2/names.txt
# needs ULT_ARC / ULTX as for the app and build-fe/ulteffecttool.
cd "$(dirname "$0")/.."
for p in "$@"; do
  ./build-fe/ulteffecttool "$p" list 2>/dev/null | awk '$3 ~ /^0x/ { print $3, $2 }'
done | sort -u
