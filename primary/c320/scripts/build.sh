#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$SCRIPT_DIR/.." && pwd)
BUILD_DIR=${BUILD_DIR:-"$ROOT/build"}
CC=${CC:-cc}
ARCH=$(uname -m)
BCH_BACKEND=${BCH_BACKEND:-auto}

case "$ARCH" in
  arm64|aarch64)
    if [ "$(uname -s)" = Darwin ]; then
      BUILD_DIT=1
      PMULL_ARCH_CFLAGS_DEFAULT="-march=native"
    else
      BUILD_DIT=0
      PMULL_ARCH_CFLAGS_DEFAULT="-march=armv8-a+crypto"
    fi
    ARCH_CFLAGS="-march=native"
    ;;
  x86_64|amd64)
    BUILD_DIT=0
    ARCH_CFLAGS="-march=native"
    ;;
  *)
    echo "unsupported architecture: $ARCH" >&2
    exit 2
    ;;
esac

case "$BCH_BACKEND" in
  auto)
    if [ "$ARCH" = arm64 ] && [ "$(uname -s)" = Darwin ]; then
      BCH_BACKEND=pmull
    else
      BCH_BACKEND=scalar
    fi
    ;;
  scalar|pmull)
    ;;
  *)
    echo "BCH_BACKEND must be auto, scalar, or pmull" >&2
    exit 2
    ;;
esac

if [ "$BCH_BACKEND" = pmull ]; then
  case "$ARCH" in
    arm64|aarch64)
      BACKEND_CFLAGS="-DANSA_BCH_BACKEND=ANSA_BCH_BACKEND_ARM_PMULL"
      ARCH_CFLAGS=${PMULL_ARCH_CFLAGS:-$PMULL_ARCH_CFLAGS_DEFAULT}
      ;;
    *)
      echo "the PMULL backend requires AArch64" >&2
      exit 2
      ;;
  esac
else
  BACKEND_CFLAGS="-DANSA_BCH_BACKEND=ANSA_BCH_BACKEND_SCALAR"
fi

CFLAGS=${CFLAGS_OVERRIDE:--O3 $ARCH_CFLAGS -Wall -Wextra}
mkdir -p "$BUILD_DIR"

"$CC" $CFLAGS $BACKEND_CFLAGS -DANSA_VARIANT=3 -I"$ROOT/src/ansa1536" \
  "$ROOT/src/ansa_bch_timing.c" "$ROOT/src/ansa1536/ansa_bch.c" -lm \
  -o "$BUILD_DIR/ansa1536-syndrome-timing-nodit"

"$CC" $CFLAGS $BACKEND_CFLAGS -DANSA_BCH_STAGE_PROFILE -DANSA_VARIANT=3 \
  -I"$ROOT/src/instrumented/ansa1536" \
  "$ROOT/src/ansa_bch_stage_timing.c" \
  "$ROOT/src/instrumented/ansa1536/ansa_bch.c" -lm \
  -o "$BUILD_DIR/ansa1536-syndrome-stage-nodit"

"$CC" $CFLAGS $BACKEND_CFLAGS -I"$ROOT/src/ansa1536" \
  "$ROOT/src/ansa3_bch_selftest.c" "$ROOT/src/ansa1536/ansa_bch.c" \
  -o "$BUILD_DIR/ansa1536-syndrome-selftest"

if [ "$BUILD_DIT" -eq 1 ]; then
  "$CC" $CFLAGS $BACKEND_CFLAGS -DENABLE_DIT -DANSA_VARIANT=3 -I"$ROOT/src/ansa1536" \
    "$ROOT/src/ansa_bch_timing.c" "$ROOT/src/ansa1536/ansa_bch.c" -lm \
    -o "$BUILD_DIR/ansa1536-syndrome-timing-dit"

  "$CC" $CFLAGS $BACKEND_CFLAGS -DENABLE_DIT -DANSA_BCH_STAGE_PROFILE -DANSA_VARIANT=3 \
    -I"$ROOT/src/instrumented/ansa1536" \
    "$ROOT/src/ansa_bch_stage_timing.c" \
    "$ROOT/src/instrumented/ansa1536/ansa_bch.c" -lm \
    -o "$BUILD_DIR/ansa1536-syndrome-stage-dit"
fi

{
  echo "architecture=$ARCH"
  echo "bch_backend=$BCH_BACKEND"
  echo "cc=$CC"
  echo "cflags=$CFLAGS"
  "$CC" --version
} > "$BUILD_DIR/build-environment.txt"

echo "built C320 syndrome-domain campaign binaries in $BUILD_DIR"
