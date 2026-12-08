#!/usr/bin/env bash
set -euo pipefail

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
SAMPLES=${SAMPLES:-5000}
BIN_DIR=${BIN_DIR:-"$ROOT/bin"}
OUTPUT_ROOT=${OUTPUT_ROOT:-"$ROOT/reproduction"}
RAW_DIR="$OUTPUT_ROOT/raw"
RESULTS_DIR="$OUTPUT_ROOT/results"

mkdir -p "$RAW_DIR" "$RESULTS_DIR"

run_case() {
  repetition=$1
  code=$2
  backend=$3
  stem="r${repetition}-${code}-${backend}"
  echo "running ${stem} at $(date -Iseconds)"
  taskset -c 2 "$BIN_DIR/${code}-${backend}-dit-off" "$SAMPLES" \
    "$RAW_DIR/${stem}.csv" > "$RESULTS_DIR/${stem}-summary.csv"
  gzip -9 -f "$RAW_DIR/${stem}.csv"
}

run_case 1 c384 generic
run_case 1 c384 fallback
run_case 1 c320 generic
run_case 1 c320 fallback

run_case 2 c320 fallback
run_case 2 c320 generic
run_case 2 c384 fallback
run_case 2 c384 generic

run_case 3 c384 generic
run_case 3 c384 fallback
run_case 3 c320 fallback
run_case 3 c320 generic

echo "campaign complete at $(date -Iseconds)"

if [ "$SAMPLES" -eq 5000 ]; then
  python3 "$ROOT/analyze_cost.py" --results "$RESULTS_DIR" \
    --output "$OUTPUT_ROOT/summary.csv"
fi
