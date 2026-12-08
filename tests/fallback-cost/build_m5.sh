#!/usr/bin/env bash
set -euo pipefail

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
SOURCE_ROOT=$(CDPATH= cd -- "$ROOT/../ditoff-affine-syndrome-masked-20260811/source" && pwd)
OUTPUT_ROOT=${OUTPUT_ROOT:-"$ROOT/physical-m5"}
BUILD_DIR=${BUILD_DIR:-"$OUTPUT_ROOT/audit/bin"}
CC=${CC:-cc}
COMMON_CFLAGS=${COMMON_CFLAGS:--O3 -std=c11 -Wall -Wextra -Werror -march=armv8.4-a+crypto}
FALLBACK_DEFINES=${FALLBACK_DEFINES:--DANSA_BCH_ARM_MASKED_TABLE_GF -DANSA_BCH_ARM_MASKED_TABLE_CHIEN_LOG -DANSA_BCH_AFFINE_LOCATOR_MASK -DANSA_BCH_AFFINE_SYNDROME_MASK -DANSA_BCH_AFFINE_CYCLIC_MERGE -DANSA_BCH_AFFINE_REFRESH_ROUNDS -DANSA_BCH_AFFINE_UNIFORM_MASK -DANSA_BCH_AFFINE_SCAN_DIRECT}

if [ "$(uname -s)" != Darwin ] || [ "$(uname -m)" != arm64 ]; then
  echo "this campaign must be built on the physical arm64 macOS host" >&2
  exit 2
fi

mkdir -p "$BUILD_DIR" "$OUTPUT_ROOT/audit"

build_one() {
  name=$1
  variant=$2
  source_dir=$3
  backend=$4
  dit_define=$5
  extra_defines=$6

  # Word splitting of the documented flag variables is intentional.
  "$CC" $COMMON_CFLAGS $extra_defines "$dit_define" \
    -DANSA_BCH_BACKEND="$backend" -DANSA_VARIANT="$variant" \
    -I"$source_dir" "$ROOT/harness/m5_cost_timing.c" \
    "$source_dir/ansa_bch.c" -lm -o "$BUILD_DIR/$name"
}

build_one c384-primary-dit-on 1 "$SOURCE_ROOT/ansa1" \
  ANSA_BCH_BACKEND_SCALAR -DENABLE_DIT ""
build_one c320-primary-dit-on 3 "$SOURCE_ROOT/ansa1536" \
  ANSA_BCH_BACKEND_SCALAR -DENABLE_DIT ""
build_one c384-fallback-dit-off 1 "$SOURCE_ROOT/ansa1" \
  ANSA_BCH_BACKEND_ARM_PMULL -DDISABLE_DIT "$FALLBACK_DEFINES"
build_one c320-fallback-dit-off 3 "$SOURCE_ROOT/ansa1536" \
  ANSA_BCH_BACKEND_ARM_PMULL -DDISABLE_DIT "$FALLBACK_DEFINES"

{
  echo "cc=$CC"
  echo "common_cflags=$COMMON_CFLAGS"
  echo "fallback_defines=$FALLBACK_DEFINES"
  "$CC" --version
} > "$OUTPUT_ROOT/audit/compiler.txt"
uname -a > "$OUTPUT_ROOT/audit/uname.txt"
sw_vers > "$OUTPUT_ROOT/audit/sw-vers.txt"
sysctl -n machdep.cpu.brand_string > "$OUTPUT_ROOT/audit/cpu.txt"
sysctl hw.optional.arm.FEAT_DIT > "$OUTPUT_ROOT/audit/dit-support.txt"
sysctl kern.hv_vmm_present > "$OUTPUT_ROOT/audit/hypervisor-present.txt" 2>&1 || true

for binary in "$BUILD_DIR"/c*-dit-on "$BUILD_DIR"/c*-dit-off; do
  otool -tvV "$binary" > "$binary.otool.txt"
  nm -an "$binary" > "$binary.nm.txt"
done
find "$BUILD_DIR" -type f -perm -111 -exec shasum -a 256 {} \; \
  > "$OUTPUT_ROOT/audit/binary-sha256.txt"
