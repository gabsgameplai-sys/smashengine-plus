#!/bin/sh
# Developer tool (not part of the app, which never downloads anything): fetch the upstream community label lists into
# a folder and compare them with the copies the app bundles (data/ParamLabels.csv, data/ultimate_labels/; their sources,
# commits and licenses are in data/ultimate_labels/README.md). Refreshing a bundled copy is a manual step: copy the
# newer file over it, update the README's line, run the Ultimate suite.
#   tools/ultimate_fetch_labels.sh <dir>
# Lists (names only, never game data):
#   ParamLabels.csv  ultimate-research/param-labels (MIT; bundled: data/ParamLabels.csv)
#   lua_const.rs     ultimate-research/skyline-smash src/lua_const.rs (MIT; bundled: data/ultimate_labels/lua_const.rs)
#   Hashes           ultimate-research/archive-hashes (no license stated: not bundled; data/ultimate_labels/README.md)
# const_value_table.csv is no longer fetched: `ultx consts` makes it from the game's lua2cpp_common.nro and lua_const.rs.
set -eu
[ $# -eq 1 ] || { echo "usage: $0 <dir>" >&2; exit 2; }
dir="$1"
here="$(cd "$(dirname "$0")/.." && pwd)"
mkdir -p "$dir"
curl -fsSL -o "$dir/ParamLabels.csv" https://raw.githubusercontent.com/ultimate-research/param-labels/master/ParamLabels.csv
curl -fsSL -o "$dir/lua_const.rs" https://raw.githubusercontent.com/ultimate-research/skyline-smash/master/src/lua_const.rs
curl -fsSL -o "$dir/Hashes" https://raw.githubusercontent.com/ultimate-research/archive-hashes/master/Hashes
for pair in "ParamLabels.csv:data/ParamLabels.csv" "lua_const.rs:data/ultimate_labels/lua_const.rs" "Hashes:data/ultimate_labels/Hashes"; do
    f="${pair%%:*}"; b="$here/${pair#*:}"
    if [ ! -f "$b" ]; then echo "$f: not bundled ($b)"
    elif cmp -s "$dir/$f" "$b"; then echo "$f: same as $b"
    else echo "$f: DIFFERS from $b ($(wc -l < "$dir/$f") lines upstream, $(wc -l < "$b") bundled)"; fi
done
