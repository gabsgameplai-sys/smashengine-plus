#!/bin/sh
# Plays the candidate sounds in order, each announced; forward ones first, then back ones. Usage: tools/sfx/audition.sh [name-prefix]
d="$(dirname "$0")/../../data/sfx/candidates"
for f in "$d"/${1:-}*.wav; do
    echo "$(basename "$f" .wav)"
    afplay "$f"
    sleep 0.6
done
