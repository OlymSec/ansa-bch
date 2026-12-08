#!/usr/bin/env bash
set -euo pipefail

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
EXPERIMENT_ROOT=$(CDPATH= cd -- "$ROOT/.." && pwd)
SOURCE_ROOT="$EXPERIMENT_ROOT/ditoff-affine-syndrome-masked-20260811/source"
BUILD_DIR=${BUILD_DIR:-"$ROOT/results/audit/build"}
CC=${CC:-cc}
COMMON_CFLAGS=${COMMON_CFLAGS:--O3 -std=c11 -Wall -Wextra -Werror -march=armv8.4-a+crypto}
FALLBACK_DEFINES="-DANSA_BCH_ARM_MASKED_TABLE_GF -DANSA_BCH_ARM_MASKED_TABLE_CHIEN_LOG -DANSA_BCH_AFFINE_LOCATOR_MASK -DANSA_BCH_AFFINE_SYNDROME_MASK -DANSA_BCH_AFFINE_CYCLIC_MERGE -DANSA_BCH_AFFINE_REFRESH_ROUNDS -DANSA_BCH_AFFINE_UNIFORM_MASK -DANSA_BCH_AFFINE_SCAN_DIRECT -DANSA_BCH_BACKEND=ANSA_BCH_BACKEND_ARM_PMULL"

case "$(uname -m)" in
  aarch64|arm64) ;;
  *) echo "the mask-freshness campaign requires AArch64" >&2; exit 2 ;;
esac

mkdir -p "$BUILD_DIR"

build_code() {
  variant=$1
  code=$2
  source_dir=$3
  "$CC" $COMMON_CFLAGS $FALLBACK_DEFINES \
    -DANSA_VARIANT="$variant" -DANSA_BCH_STAGE_PROFILE \
    -I"$source_dir" "$ROOT/harness/mask_freshness_stage.c" \
    "$source_dir/ansa_bch.c" -lm -o "$BUILD_DIR/$code-mask-freshness-stage"
}

build_code 1 c384 "$SOURCE_ROOT/instrumented/ansa1"
build_code 3 c320 "$SOURCE_ROOT/instrumented/ansa1536"
"$CC" $COMMON_CFLAGS "$ROOT/harness/counter_frequency.c" \
  -o "$BUILD_DIR/read-counter-frequency"

{
  echo "cc=$CC"
  echo "common_cflags=$COMMON_CFLAGS"
  echo "fallback_defines=$FALLBACK_DEFINES"
  "$CC" --version
} > "$BUILD_DIR/compiler.txt"

for binary in "$BUILD_DIR"/c*-mask-freshness-stage; do
  nm -an "$binary" > "$binary.nm.txt"
  if command -v otool >/dev/null 2>&1; then
    otool -tvV "$binary" > "$binary.otool.txt"
  elif command -v objdump >/dev/null 2>&1; then
    objdump -drwC "$binary" > "$binary.objdump.txt"
  fi
done
