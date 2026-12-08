#!/usr/bin/env sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
SAMPLES=${SAMPLES:-5000}
TRIALS=${TRIALS:-3}
PIN_CPU=${PIN_CPU:-}
STAMP=$(date -u +%Y%m%dT%H%M%SZ)
OUT_DIR=${OUT_DIR:-"$ROOT/results/exact-wsr-comparison-$STAMP"}

if [ -e "$OUT_DIR" ]; then
  echo "refusing to reuse existing output directory: $OUT_DIR" >&2
  exit 2
fi
mkdir -p "$OUT_DIR/audit"
make -C "$ROOT" benchmark-wsr-exact
"$ROOT/scripts/capture-platform.sh" "$OUT_DIR/audit"

run_command() {
  if [ -n "$PIN_CPU" ]; then
    command -v taskset >/dev/null 2>&1 || {
      echo "PIN_CPU requires taskset" >&2
      exit 2
    }
    taskset -c "$PIN_CPU" "$@"
  else
    "$@"
  fi
}

run_command "$ROOT/baselines/wsr-exact-ansa/build/correctness_harness" \
  > "$OUT_DIR/correctness.txt"
run_command "$ROOT/baselines/wsr-exact-ansa/build/benchmark_harness" \
  "$SAMPLES" "$TRIALS" > "$OUT_DIR/benchmark.csv"

{
  echo "repetitions_per_trial=$SAMPLES"
  echo "trials=$TRIALS"
  echo "pin_cpu=${PIN_CPU:-unbound}"
  echo "execution=sequential"
  echo "scope=exact-parameter checked-decoder diagnostic"
} > "$OUT_DIR/audit/campaign.txt"

if command -v sha256sum >/dev/null 2>&1; then
  find "$ROOT/baselines/wsr-exact-ansa" -type f \
    ! -path '*/build/*' -print0 | sort -z | xargs -0 sha256sum \
    > "$OUT_DIR/audit/source-sha256.txt"
  sha256sum "$ROOT/baselines/wsr-exact-ansa/build/correctness_harness" \
    "$ROOT/baselines/wsr-exact-ansa/build/benchmark_harness" \
    > "$OUT_DIR/audit/binary-sha256.txt"
fi

echo "$OUT_DIR"
