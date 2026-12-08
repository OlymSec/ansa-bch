#!/usr/bin/env bash
set -euo pipefail

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
OUTPUT_ROOT=${OUTPUT_ROOT:-"$ROOT/physical-m5"}
BUILD_DIR=${BUILD_DIR:-"$OUTPUT_ROOT/audit/bin"}
SAMPLES=${SAMPLES:-5000}
RAW_DIR="$OUTPUT_ROOT/raw"
RESULTS_DIR="$OUTPUT_ROOT/results"

if [ "$(uname -s)" != Darwin ] || [ "$(uname -m)" != arm64 ]; then
  echo "this campaign must run on the physical arm64 macOS host" >&2
  exit 2
fi
mkdir -p "$RAW_DIR" "$RESULTS_DIR" "$OUTPUT_ROOT/audit"

run_case() {
  repetition=$1
  code=$2
  backend=$3
  dit_mode=$4
  seed=$5
  stem="r${repetition}-${code}-${backend}"
  binary="$BUILD_DIR/${code}-${backend}-${dit_mode}"
  raw="$RAW_DIR/${stem}.csv"
  summary="$RESULTS_DIR/${stem}-summary.csv"

  if [ -e "$raw" ] || [ -e "$raw.gz" ] || [ -e "$summary" ]; then
    echo "refusing to overwrite existing result for $stem" >&2
    exit 2
  fi
  echo "running $stem at $(date -Iseconds)"
  if command -v caffeinate >/dev/null 2>&1; then
    caffeinate -i "$binary" "$raw" "$SAMPLES" "$seed" > "$summary"
  else
    "$binary" "$raw" "$SAMPLES" "$seed" > "$summary"
  fi
  gzip -9 "$raw"
}

date -Iseconds > "$OUTPUT_ROOT/audit/campaign-start.txt"
uptime > "$OUTPUT_ROOT/audit/uptime-before.txt"

# Three sequential repetitions with the order reversed and rotated between runs.
run_case 1 c384 primary dit-on 1101
run_case 1 c384 fallback dit-off 1111
run_case 1 c320 primary dit-on 1121
run_case 1 c320 fallback dit-off 1131

run_case 2 c320 fallback dit-off 2131
run_case 2 c320 primary dit-on 2121
run_case 2 c384 fallback dit-off 2111
run_case 2 c384 primary dit-on 2101

run_case 3 c384 fallback dit-off 3111
run_case 3 c320 primary dit-on 3121
run_case 3 c384 primary dit-on 3101
run_case 3 c320 fallback dit-off 3131

uptime > "$OUTPUT_ROOT/audit/uptime-after.txt"
date -Iseconds > "$OUTPUT_ROOT/audit/campaign-end.txt"
python3 "$ROOT/analyze_m5_cost.py" --results "$RESULTS_DIR" \
  --output "$OUTPUT_ROOT/summary.csv"
