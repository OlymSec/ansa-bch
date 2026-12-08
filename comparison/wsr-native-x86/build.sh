#!/usr/bin/env bash
set -euo pipefail

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
CC=${CC:-cc}
CFLAGS=${CFLAGS:--O3 -march=native -std=c11 -Wall -Wextra}
EXPECTED_CPU=${EXPECTED_CPU:-10}
BENCH_CPU_FLAG="-DEXPECTED_CPU=$EXPECTED_CPU"
SRC="$ROOT/source"
BUILD="$ROOT/build"

mkdir -p "$BUILD"

build_original_wsr() {
  local parameter=$1
  local code=$2

  "$CC" $CFLAGS "$BENCH_CPU_FLAG" -D_DEFAULT_SOURCE -fcommon "$parameter" \
    -I"$SRC" -I"$SRC/original-wsr" \
    "$SRC/method_benchmark.c" "$SRC/adapter_original_wsr.c" \
    "$SRC/original-wsr/bch.c" "$SRC/original-wsr/ecc.c" \
    -o "$BUILD/$code-wsr"
}

build_native_wsr() {
  local native_dir=$1
  local code=$2

  "$CC" $CFLAGS "$BENCH_CPU_FLAG" -D_DEFAULT_SOURCE -fcommon \
    -I"$SRC" -I"$native_dir" \
    "$SRC/method_benchmark.c" "$SRC/adapter_native_wsr.c" \
    "$native_dir/bch.c" "$native_dir/ecc.c" \
    -o "$BUILD/$code-wsr-native"

  "$CC" $CFLAGS -D_DEFAULT_SOURCE -fcommon \
    -I"$native_dir" "$SRC/original-wsr-correctness.c" \
    "$native_dir/bch.c" "$native_dir/ecc.c" \
    -o "$BUILD/validation-$code-wsr-native"
}

build_native_corrected_wsr() {
  local native_dir=$1
  local code=$2

  "$CC" $CFLAGS "$BENCH_CPU_FLAG" -D_DEFAULT_SOURCE -fcommon \
    '-DWSR_IMPLEMENTATION_LABEL="wsr-native-corrected-masked-table"' \
    -I"$SRC" -I"$native_dir" \
    "$SRC/method_benchmark.c" "$SRC/adapter_native_wsr.c" \
    "$native_dir/bch.c" "$native_dir/ecc.c" \
    -o "$BUILD/$code-wsr-native-corrected"

  "$CC" $CFLAGS -D_DEFAULT_SOURCE -fcommon \
    -I"$native_dir" "$SRC/original-wsr-correctness.c" \
    "$native_dir/bch.c" "$native_dir/ecc.c" \
    -o "$BUILD/validation-$code-wsr-native-corrected"
}

build_original_new() {
  local parameter=$1
  local code=$2
  local mode=$3
  local suffix=$4

  "$CC" $CFLAGS "$BENCH_CPU_FLAG" -D_DEFAULT_SOURCE -fcommon \
    -Dhtobe32=__builtin_bswap32 "$parameter" -DBENCH_NEW_MODE="$mode" \
    -I"$SRC" -I"$SRC/original-new" \
    -I"$SRC/original-new/wsr-full" \
    "$SRC/method_benchmark.c" "$SRC/adapter_original_new.c" \
    "$SRC/original-new/new_method.c" \
    "$SRC/original-new/wsr-full/bch.c" \
    "$SRC/original-new/wsr-full/ecc.c" \
    -o "$BUILD/$code-$suffix"
}

build_exact() {
  local code_value=$1
  local code=$2
  local mode=$3
  local suffix=$4
  local reference_dir
  local reference_source
  local wsr_source
  local light_tables
  local object_dir="$BUILD/.objects-$code-$suffix"

  if [[ "$code_value" == 384 ]]; then
    reference_dir="$SRC/exact-ansa/reference/ansa1"
    reference_source="$reference_dir/ansa_bch.c"
    wsr_source="$SRC/exact-ansa/ansa_wsr_c384.c"
    light_tables=-DANSA1_BCH_LIGHT_TABLES
  else
    reference_dir="$SRC/exact-ansa/reference/ansa1536"
    reference_source="$reference_dir/ansa_bch.c"
    wsr_source="$SRC/exact-ansa/ansa_wsr_c320.c"
    light_tables=-DANSA3_BCH_LIGHT_TABLES
  fi

  mkdir -p "$object_dir"
  "$CC" $CFLAGS "$BENCH_CPU_FLAG" -D_DEFAULT_SOURCE -I"$SRC" \
    -c "$SRC/method_benchmark.c" -o "$object_dir/method_benchmark.o"
  "$CC" $CFLAGS -D_DEFAULT_SOURCE \
    -DBENCH_EXACT_CODE="$code_value" -DBENCH_EXACT_MODE="$mode" \
    -I"$SRC" -I"$SRC/exact-ansa" -I"$reference_dir" \
    -c "$SRC/adapter_exact_ansa.c" -o "$object_dir/adapter.o"
  "$CC" $CFLAGS "$light_tables" -I"$reference_dir" \
    -c "$reference_source" -o "$object_dir/reference.o"
  "$CC" $CFLAGS -I"$SRC/exact-ansa" \
    -c "$SRC/exact-ansa/ansa_wsr_masked_field.c" \
    -o "$object_dir/wsr-field.o"
  "$CC" $CFLAGS -I"$SRC/exact-ansa" \
    -c "$wsr_source" -o "$object_dir/wsr-code.o"
  "$CC" $CFLAGS "$object_dir"/*.o -o "$BUILD/$code-$suffix"
}

build_validation() {
  local parameter=$1
  local code=$2

  "$CC" $CFLAGS -D_DEFAULT_SOURCE -fcommon "$parameter" \
    -I"$SRC/original-wsr" "$SRC/original-wsr-correctness.c" \
    "$SRC/original-wsr/bch.c" "$SRC/original-wsr/ecc.c" \
    -o "$BUILD/validation-$code-wsr"

  "$CC" $CFLAGS -D_DEFAULT_SOURCE -fcommon \
    -Dhtobe32=__builtin_bswap32 "$parameter" \
    -I"$SRC/original-new" -I"$SRC/original-new/wsr-full" \
    "$SRC/original-new/same_code_bench.c" \
    "$SRC/original-new/new_method.c" \
    "$SRC/original-new/wsr-full/bch.c" \
    "$SRC/original-new/wsr-full/ecc.c" \
    -o "$BUILD/validation-$code-new"
}

build_original_wsr -DLAC192 bch392
build_native_wsr "$SRC/wsr-native-lac192" bch392
build_native_corrected_wsr "$SRC/wsr-native-corrected-lac192" bch392
build_original_new -DLAC192 bch392 1 core
build_original_new -DLAC192 bch392 2 complete

build_exact 384 c384 0 wsr
build_exact 384 c384 1 core
build_exact 384 c384 2 complete

build_exact 320 c320 0 wsr
build_exact 320 c320 1 core
build_exact 320 c320 2 complete

build_original_wsr -DLAC128 bch264
build_native_wsr "$SRC/wsr-native-lac128" bch264
build_native_corrected_wsr "$SRC/wsr-native-corrected-lac128" bch264
build_original_new -DLAC128 bch264 1 core
build_original_new -DLAC128 bch264 2 complete

build_validation -DLAC192 bch392
build_validation -DLAC128 bch264

validation_objects="$BUILD/.objects-validation-exact"
mkdir -p "$validation_objects"
"$CC" $CFLAGS -I"$SRC/exact-ansa" \
  -c "$SRC/exact-ansa/correctness_harness.c" \
  -o "$validation_objects/harness.o"
"$CC" $CFLAGS -I"$SRC/exact-ansa" \
  -c "$SRC/exact-ansa/ansa_wsr_masked_field.c" \
  -o "$validation_objects/wsr-field.o"
"$CC" $CFLAGS -I"$SRC/exact-ansa" \
  -c "$SRC/exact-ansa/ansa_wsr_c384.c" \
  -o "$validation_objects/wsr-c384.o"
"$CC" $CFLAGS -I"$SRC/exact-ansa" \
  -c "$SRC/exact-ansa/ansa_wsr_c320.c" \
  -o "$validation_objects/wsr-c320.o"
"$CC" $CFLAGS -DANSA1_BCH_LIGHT_TABLES \
  -I"$SRC/exact-ansa/reference/ansa1" \
  -c "$SRC/exact-ansa/reference/ansa1/ansa_bch.c" \
  -o "$validation_objects/reference-c384.o"
"$CC" $CFLAGS -DANSA3_BCH_LIGHT_TABLES \
  -I"$SRC/exact-ansa/reference/ansa1536" \
  -c "$SRC/exact-ansa/reference/ansa1536/ansa_bch.c" \
  -o "$validation_objects/reference-c320.o"
"$CC" $CFLAGS "$validation_objects"/*.o -o "$BUILD/validation-exact"

{
  printf 'cc=%s\n' "$CC"
  printf 'cflags=%s\n' "$CFLAGS"
  printf 'expected_cpu=%s\n' "$EXPECTED_CPU"
  "$CC" --version
} > "$BUILD/compiler.txt"
