#!/usr/bin/env sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
SAMPLES=${SAMPLES:-100000}
RUNS=${RUNS:-3}
PIN_CPU=${PIN_CPU:-}
STAMP=$(date -u +%Y%m%dT%H%M%SZ)
OUT_DIR=${OUT_DIR:-"$ROOT/results/primary-$STAMP"}

if [ -e "$OUT_DIR" ]; then
  echo "refusing to reuse existing output directory: $OUT_DIR" >&2
  exit 2
fi
mkdir -p "$OUT_DIR/raw" "$OUT_DIR/summary" "$OUT_DIR/audit"

make -C "$ROOT" build-primary-timing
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
  aggregate_raw="$OUT_DIR/raw/$code-r$repetition-aggregate.csv"
  stage_raw="$OUT_DIR/raw/$code-r$repetition-stage.csv"

  run_command "$ROOT/build/primary/$code-timing" "$SAMPLES" \
    "$aggregate_raw" > "$OUT_DIR/summary/$code-r$repetition-aggregate-online.csv"
  python3 "$ROOT/primary/c384/scripts/analyze-timing.py" \
    "$aggregate_raw" -o "$OUT_DIR/summary/$code-r$repetition-aggregate.csv"
  gzip -9 "$aggregate_raw"

  run_command "$ROOT/build/primary/$code-stage" "$stage_raw" "$SAMPLES"
  python3 "$ROOT/primary/c384/scripts/analyze-timing.py" "$stage_raw" \
    -o "$OUT_DIR/summary/$code-r$repetition-stage.csv"
  gzip -9 "$stage_raw"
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
  case "$(uname -m)" in
    armv7l|armv6l|arm) echo "timer=clock_gettime" ;;
    x86_64|amd64) echo "timer=serialized-rdtsc" ;;
    aarch64|arm64) echo "timer=cntvct_el0" ;;
  esac
} > "$OUT_DIR/audit/campaign.txt"

if command -v sha256sum >/dev/null 2>&1; then
  find "$ROOT/primary" -type f -print0 | sort -z | xargs -0 sha256sum \
    > "$OUT_DIR/audit/source-sha256.txt"
  find "$ROOT/build/primary" -type f -perm -111 -print0 | sort -z | \
    xargs -0 sha256sum > "$OUT_DIR/audit/binary-sha256.txt"
fi

echo "$OUT_DIR"
