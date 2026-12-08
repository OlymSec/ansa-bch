#!/usr/bin/env sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
SAMPLES=${SAMPLES:-100000}
RUNS=${RUNS:-3}
PIN_CPU=${PIN_CPU:-}
STAMP=$(date -u +%Y%m%dT%H%M%SZ)
OUT_DIR=${OUT_DIR:-"$ROOT/results/broad-input-$STAMP"}

if [ -e "$OUT_DIR" ]; then
  echo "refusing to reuse existing output directory: $OUT_DIR" >&2
  exit 2
fi
mkdir -p "$OUT_DIR/raw" "$OUT_DIR/summary" "$OUT_DIR/audit"
make -C "$ROOT" build-broad-input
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

run_code() {
  code=$1
  repetition=$2
  raw="$OUT_DIR/raw/$code-r$repetition.csv"
  seed=$((1000 * repetition + 107))
  [ "$code" = c320 ] && seed=$((seed + 17))
  run_command "$ROOT/build/broad-input/$code" "$raw" "$SAMPLES" "$seed" \
    > "$OUT_DIR/summary/$code-r$repetition-online.csv"
  python3 "$ROOT/primary/c384/scripts/analyze-timing.py" "$raw" \
    -o "$OUT_DIR/summary/$code-r$repetition.csv"
  gzip -9 "$raw"
}

run=1
while [ "$run" -le "$RUNS" ]; do
  if [ $((run % 2)) -eq 1 ]; then
    run_code c384 "$run"
    run_code c320 "$run"
  else
    run_code c320 "$run"
    run_code c384 "$run"
  fi
  run=$((run + 1))
done

{
  echo "samples_per_class=$SAMPLES"
  echo "runs=$RUNS"
  echo "pin_cpu=${PIN_CPU:-unbound}"
  echo "execution=sequential"
  echo "inputs=random-control,uniform-511-bit,n-over-4,n-over-2,3n-over-4"
} > "$OUT_DIR/audit/campaign.txt"

if command -v sha256sum >/dev/null 2>&1; then
  sha256sum "$ROOT/tests/broad-input/broad_timing.c" \
    "$ROOT/build/broad-input/c384" "$ROOT/build/broad-input/c320" \
    > "$OUT_DIR/audit/source-and-binary-sha256.txt"
fi

echo "$OUT_DIR"
