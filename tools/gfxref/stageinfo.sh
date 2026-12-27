#!/bin/sh
# usage: stageinfo.sh STAGE : model sets and render files of a stage from the label list
H=${SM_CACHE_DIR:?set SM_CACHE_DIR}/ultimate/labels/Hashes
echo "== $1 sets"
grep -E "^stage/$1/normal/model/[a-z0-9_]+$" $H | cut -d/ -f5 | tr '\n' ' '
echo
echo "== $1 render/lut/param"
grep -E "^stage/$1/normal/(render|lut)/[^/]+$" $H | cut -d/ -f3- | tr '\n' ' '
echo
