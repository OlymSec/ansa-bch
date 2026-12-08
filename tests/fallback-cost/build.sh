#!/usr/bin/env bash
set -euo pipefail

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
SOURCE_ROOT=$(CDPATH= cd -- "$ROOT/../ditoff-affine-syndrome-masked-20260811/source" && pwd)
BUILD_DIR=${BUILD_DIR:-"$ROOT/rebuild"}
CC=${CC:-cc}
COMMON_CFLAGS=${COMMON_CFLAGS:--O3 -std=c11 -Wall -Wextra -Werror}
ARCH_CFLAGS=${ARCH_CFLAGS:--march=armv8.4-a+crypto}
FALLBACK_DEFINES=${FALLBACK_DEFINES:--DANSA_BCH_ARM_MASKED_TABLE_GF -DANSA_BCH_ARM_MASKED_TABLE_CHIEN_LOG -DANSA_BCH_AFFINE_LOCATOR_MASK -DANSA_BCH_AFFINE_SYNDROME_MASK -DANSA_BCH_AFFINE_CYCLIC_MERGE -DANSA_BCH_AFFINE_REFRESH_ROUNDS -DANSA_BCH_AFFINE_UNIFORM_MASK -DANSA_BCH_AFFINE_SCAN_DIRECT}

if [ "$(uname -m)" != aarch64 ]; then
  echo "the archived binaries and DIT control require an AArch64 host" >&2
  exit 2
fi

mkdir -p "$BUILD_DIR"

build_one() {
  name=$1
  variant=$2
  source_dir=$3
  backend=$4
  extra_defines=$5

  # Word splitting of the documented flag variables is intentional.
  "$CC" $COMMON_CFLAGS $ARCH_CFLAGS $extra_defines \
    -DANSA_BCH_BACKEND="$backend" -DANSA_VARIANT="$variant" \
    -I"$source_dir" "$ROOT/harness/timing.c" \
    "$source_dir/ansa_bch.c" -lm -DDISABLE_DIT \
    -o "$BUILD_DIR/$name"
}

build_one c384-generic-dit-off 1 "$SOURCE_ROOT/ansa1" \
  ANSA_BCH_BACKEND_SCALAR ""
build_one c320-generic-dit-off 3 "$SOURCE_ROOT/ansa1536" \
  ANSA_BCH_BACKEND_SCALAR ""
build_one c384-fallback-dit-off 1 "$SOURCE_ROOT/ansa1" \
  ANSA_BCH_BACKEND_ARM_PMULL "$FALLBACK_DEFINES"
build_one c320-fallback-dit-off 3 "$SOURCE_ROOT/ansa1536" \
  ANSA_BCH_BACKEND_ARM_PMULL "$FALLBACK_DEFINES"

{
  echo "cc=$CC"
  echo "common_cflags=$COMMON_CFLAGS"
  echo "arch_cflags=$ARCH_CFLAGS"
  echo "fallback_defines=$FALLBACK_DEFINES"
  "$CC" --version
} > "$BUILD_DIR/compiler.txt"

sha256sum "$BUILD_DIR"/c*-dit-off
