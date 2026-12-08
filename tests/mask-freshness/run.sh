#!/usr/bin/env bash
set -euo pipefail

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
BUILD_DIR=${BUILD_DIR:-"$ROOT/results/audit/build"}
OUT_DIR=${OUT_DIR:-"$ROOT/results"}
SAMPLES=${SAMPLES:-100000}
RUNS=${RUNS:-3}

modes="codeword-fresh_locator-fresh codeword-fixed_locator-fresh codeword-fresh_locator-fixed codeword-fixed_locator-fixed"
mkdir -p "$OUT_DIR/raw" "$OUT_DIR/audit"

run=1
while [ "$run" -le "$RUNS" ]; do
  case "$run" in
    1) order="$modes"; codes="c384 c320" ;;
    2) order="codeword-fixed_locator-fresh codeword-fresh_locator-fixed codeword-fixed_locator-fixed codeword-fresh_locator-fresh"; codes="c320 c384" ;;
    *) order="codeword-fresh_locator-fixed codeword-fixed_locator-fixed codeword-fresh_locator-fresh codeword-fixed_locator-fresh"; codes="c384 c320" ;;
  esac
  mode_index=0
  for mode in $order; do
    for code in $codes; do
      code_offset=0
      [ "$code" = c320 ] && code_offset=17
      seed=$((1000 * run + 100 * mode_index + code_offset + 7))
      raw="$OUT_DIR/raw/$code-$mode-r$run.csv"
      echo "start $code $mode repetition $run"
      "$BUILD_DIR/$code-mask-freshness-stage" "$raw" "$mode" \
        "$SAMPLES" "$seed"
      gzip -9 "$raw"
      echo "done $code $mode repetition $run"
    done
    mode_index=$((mode_index + 1))
  done
  run=$((run + 1))
done

uname -a > "$OUT_DIR/audit/uname.txt"
cc --version > "$OUT_DIR/audit/cc-version.txt"
if command -v sysctl >/dev/null 2>&1; then
  sysctl -n machdep.cpu.brand_string > "$OUT_DIR/audit/cpu.txt" 2>/dev/null || true
  sysctl hw.optional.arm.FEAT_DIT > "$OUT_DIR/audit/dit-support.txt" 2>&1 || true
fi
"$BUILD_DIR/read-counter-frequency" > "$OUT_DIR/audit/counter-frequency.txt"
mkdir -p "$OUT_DIR/audit/bin"
cp "$BUILD_DIR"/c*-mask-freshness-stage "$OUT_DIR/audit/bin/"
cp "$BUILD_DIR"/read-counter-frequency "$OUT_DIR/audit/bin/"
cp "$BUILD_DIR"/c*-mask-freshness-stage.*.txt "$OUT_DIR/audit/" 2>/dev/null || true
cp "$BUILD_DIR/compiler.txt" "$OUT_DIR/audit/compiler.txt"
if command -v sha256sum >/dev/null 2>&1; then
  find "$OUT_DIR/audit/bin" -type f -perm -111 -exec sha256sum {} \; \
    > "$OUT_DIR/audit/binary-sha256.txt"
else
  find "$OUT_DIR/audit/bin" -type f -perm -111 -exec shasum -a 256 {} \; \
    > "$OUT_DIR/audit/binary-sha256.txt"
fi
