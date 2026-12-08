#!/usr/bin/env bash
set -euo pipefail

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
CPU=${CPU:-10}
SAMPLES=${SAMPLES:-5000}
RESULTS="$ROOT/results"
RAW="$RESULTS/raw"
SUMMARY="$RESULTS/summary.csv"

mkdir -p "$RAW"
printf 'repetition,code,radius,implementation,case,n,mean_ns,p05_ns,median_ns,p95_ns,cpu,sink\n' > "$SUMMARY"
date -u +%Y-%m-%dT%H:%M:%SZ > "$RESULTS/started-at.txt"

run_one() {
  local repetition=$1
  local name=$2
  local raw_csv="$RAW/$name-r$repetition.csv"
  local run_summary="$RESULTS/.$name-r$repetition-summary.csv"

  taskset -c "$CPU" "$ROOT/build/$name" "$SAMPLES" "$raw_csv" \
    > "$run_summary"
  awk -v repetition="$repetition" 'NR > 1 { print repetition "," $0 }' \
    "$run_summary" >> "$SUMMARY"
  gzip -9 "$raw_csv"
  rm -f "$run_summary"
}

run_one 1 bch392-wsr
run_one 1 bch392-core
run_one 1 bch392-complete
run_one 1 c384-wsr
run_one 1 c384-core
run_one 1 c384-complete
run_one 1 c320-wsr
run_one 1 c320-core
run_one 1 c320-complete
run_one 1 bch264-wsr
run_one 1 bch264-core
run_one 1 bch264-complete

run_one 2 bch264-complete
run_one 2 bch264-core
run_one 2 bch264-wsr
run_one 2 c320-complete
run_one 2 c320-core
run_one 2 c320-wsr
run_one 2 c384-complete
run_one 2 c384-core
run_one 2 c384-wsr
run_one 2 bch392-complete
run_one 2 bch392-core
run_one 2 bch392-wsr

run_one 3 bch392-core
run_one 3 c384-complete
run_one 3 c320-wsr
run_one 3 bch264-core
run_one 3 bch392-complete
run_one 3 c384-wsr
run_one 3 c320-core
run_one 3 bch264-complete
run_one 3 bch392-wsr
run_one 3 c384-core
run_one 3 c320-complete
run_one 3 bch264-wsr

date -u +%Y-%m-%dT%H:%M:%SZ > "$RESULTS/finished-at.txt"
