#!/usr/bin/env bash
set -euo pipefail

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
CC=${CC:-cc}
CFLAGS=${CFLAGS:--O3 -std=c11 -Wall -Wextra -Werror -march=armv8.4-a+crypto}
DEFINES="-DANSA_BCH_ARM_MASKED_TABLE_GF -DANSA_BCH_ARM_MASKED_TABLE_CHIEN_LOG -DANSA_BCH_AFFINE_LOCATOR_MASK -DANSA_BCH_AFFINE_SYNDROME_MASK -DANSA_BCH_AFFINE_CYCLIC_MERGE -DANSA_BCH_AFFINE_REFRESH_ROUNDS -DANSA_BCH_AFFINE_UNIFORM_MASK -DANSA_BCH_AFFINE_SCAN_DIRECT -DANSA_BCH_BACKEND=ANSA_BCH_BACKEND_ARM_PMULL"

case "$(uname -m)" in
  aarch64|arm64) ;;
  *) echo "the fallback self-tests require AArch64" >&2; exit 2 ;;
esac

"$CC" $CFLAGS $DEFINES -DANSA_VARIANT=1 -I"$ROOT/source/ansa1" \
  "$ROOT/selftest/c384_selftest.c" "$ROOT/source/ansa1/ansa_bch.c" \
  -o "$ROOT/c384-selftest"
"$CC" $CFLAGS $DEFINES -DANSA_VARIANT=3 -I"$ROOT/source/ansa1536" \
  "$ROOT/selftest/c320_selftest.c" "$ROOT/source/ansa1536/ansa_bch.c" \
  -o "$ROOT/c320-selftest"

{
  echo "cc=$CC"
  echo "cflags=$CFLAGS"
  echo "defines=$DEFINES"
  "$CC" --version
} > "$ROOT/selftest/compiler.txt"
