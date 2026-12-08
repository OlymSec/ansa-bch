#!/usr/bin/env bash
set -euo pipefail

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
BUILD_DIR=${BUILD_DIR:-"$ROOT/backend-build"}
CC=${CC:-cc}
CFLAGS=${CFLAGS:--O3 -march=armv8-a+crypto -std=c11 -Wall -Wextra -Werror}

case "$(uname -m)" in
  arm64|aarch64)
    ;;
  *)
    echo "skipping PMULL/NEON execution checks on non-AArch64 host"
    exit 0
    ;;
esac

mkdir -p "$BUILD_DIR"

for variant in 1 3; do
  case "$variant" in
    1)
      name=c384
      include="$ROOT/c384/src/ansa1"
      selftest="$ROOT/c384/src/ansa1_bch_selftest.c"
      source="$ROOT/c384/src/ansa1/ansa_bch.c"
      ;;
    3)
      name=c320
      include="$ROOT/c320/src/ansa1536"
      selftest="$ROOT/c320/src/ansa3_bch_selftest.c"
      source="$ROOT/c320/src/ansa1536/ansa_bch.c"
      ;;
  esac

  "$CC" $CFLAGS -DANSA_VARIANT="$variant" \
    -DANSA_BCH_BACKEND=ANSA_BCH_BACKEND_ARM_PMULL \
    -DANSA_BCH_TEST_FIELD_BACKENDS -DANSA_BCH_TEST_VECTOR_BACKENDS \
    -I"$include" "$ROOT/backend_selftest.c" \
    -o "$BUILD_DIR/$name-backend-selftest"
  "$CC" $CFLAGS -DANSA_BCH_BACKEND=ANSA_BCH_BACKEND_ARM_PMULL \
    -I"$include" "$selftest" "$source" \
    -o "$BUILD_DIR/$name-pmull-selftest"
  "$BUILD_DIR/$name-backend-selftest"
  "$BUILD_DIR/$name-pmull-selftest"
done
