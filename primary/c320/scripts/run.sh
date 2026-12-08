#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$SCRIPT_DIR/.." && pwd)
BUILD_DIR=${BUILD_DIR:-"$ROOT/build"}
SAMPLES=${SAMPLES:-100000}
RUNS=${RUNS:-3}
STAMP=$(date -u +%Y%m%dT%H%M%SZ)
OUT_DIR=${OUT_DIR:-"$ROOT/results/c320-syndrome-$STAMP"}
PIN_CPU=${PIN_CPU:-}

mkdir -p "$OUT_DIR/aggregate" "$OUT_DIR/stage" "$OUT_DIR/audit"

"$BUILD_DIR/ansa1536-syndrome-selftest" > "$OUT_DIR/audit/selftest.txt"

run_command() {
  if [ -n "$PIN_CPU" ] && command -v taskset >/dev/null 2>&1; then
    taskset -c "$PIN_CPU" "$@"
  else
    "$@"
  fi
}

run_aggregate() {
  mode=$1
  binary="$BUILD_DIR/ansa1536-syndrome-timing-$mode"
  run=$2
  raw="$OUT_DIR/aggregate/$mode-r$run-raw.csv"
  summary="$OUT_DIR/aggregate/$mode-r$run-summary.csv"

  run_command "$binary" "$SAMPLES" "$raw" > "$summary"
  "$ROOT/scripts/analyze-timing.py" "$raw" \
    -o "$summary.recomputed.csv"
  gzip -9 "$raw"
}

run_stage() {
  mode=$1
  binary="$BUILD_DIR/ansa1536-syndrome-stage-$mode"
  run=$2
  raw="$OUT_DIR/stage/$mode-r$run-raw.csv"

  run_command "$binary" "$raw" "$SAMPLES"
  "$ROOT/scripts/analyze-timing.py" "$raw" \
    -o "$OUT_DIR/stage/$mode-r$run-summary.csv"
  gzip -9 "$raw"
}

modes=nodit
if [ -x "$BUILD_DIR/ansa1536-syndrome-timing-dit" ]; then
  modes="nodit dit"
fi

run=1
while [ "$run" -le "$RUNS" ]; do
  for mode in $modes; do
    run_aggregate "$mode" "$run"
    run_stage "$mode" "$run"
  done
  run=$((run + 1))
done

cp "$BUILD_DIR"/ansa1536-syndrome-* "$OUT_DIR/audit/"
cp "$BUILD_DIR/build-environment.txt" "$OUT_DIR/audit/"
uname -a > "$OUT_DIR/audit/uname.txt"
if command -v sysctl >/dev/null 2>&1; then
  sysctl hw.optional.arm.FEAT_DIT > "$OUT_DIR/audit/dit-support.txt" 2>&1 || true
fi
if command -v lscpu >/dev/null 2>&1; then
  lscpu > "$OUT_DIR/audit/lscpu.txt"
fi
if command -v sha256sum >/dev/null 2>&1; then
  find "$ROOT/src" -type f -print0 | sort -z | xargs -0 sha256sum \
    > "$OUT_DIR/audit/source-sha256.txt"
  find "$OUT_DIR/audit" -maxdepth 1 -type f -perm -111 -print0 | sort -z | \
    xargs -0 sha256sum > "$OUT_DIR/audit/binary-sha256.txt"
else
  find "$ROOT/src" -type f -exec shasum -a 256 {} \; \
    > "$OUT_DIR/audit/source-sha256.txt"
  find "$OUT_DIR/audit" -maxdepth 1 -type f -perm -111 -exec shasum -a 256 {} \; \
    > "$OUT_DIR/audit/binary-sha256.txt"
fi

for binary in "$OUT_DIR"/audit/ansa1536-syndrome-*; do
  [ -x "$binary" ] || continue
  name=$(basename "$binary")
  if command -v otool >/dev/null 2>&1; then
    otool -tvV "$binary" > "$OUT_DIR/audit/$name.otool.txt"
  fi
  if command -v objdump >/dev/null 2>&1; then
    case "$(uname -m)" in
      x86_64|amd64)
        objdump -drwC -Mintel "$binary" > "$OUT_DIR/audit/$name.objdump.txt"
        ;;
      *)
        objdump -drwC "$binary" > "$OUT_DIR/audit/$name.objdump.txt"
        ;;
    esac
  fi
  if command -v nm >/dev/null 2>&1; then
    nm -an "$binary" > "$OUT_DIR/audit/$name.nm.txt"
  fi
done

echo "$OUT_DIR"
