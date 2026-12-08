#!/bin/sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
RESULTS="$ROOT/results-masked"

mkdir -p "$RESULTS"
for parameter in lac128 lac192; do
  repetition=1
  while [ "$repetition" -le 3 ]; do
    "$ROOT/build/wsr-masked-$parameter" 5000 \
      "$RESULTS/$parameter-r$repetition-raw.csv" \
      > "$RESULTS/$parameter-r$repetition-summary.csv"
    repetition=$((repetition + 1))
  done
done
