#!/bin/sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
CC=${CC:-cc}
CFLAGS=${CFLAGS:--O3 -march=native -Wall -Wextra -std=c99}
CACHE_LINE_BYTES=${CACHE_LINE_BYTES:-128}
WARMUP_DIVISOR=${WARMUP_DIVISOR:-1}

mkdir -p "$ROOT/final-build"

build_one() {
  name=$1
  mode=$2
  code=$3
  parameter=$4
  extra_flags=${5:-}

  common_flags="-D_DEFAULT_SOURCE -fcommon -Dhtobe32=__builtin_bswap32
    -DWSR_PRELOAD_MODE=$mode -DWSR_CACHE_LINE_BYTES=$CACHE_LINE_BYTES
    -DWSR_WARMUP_DIVISOR=$WARMUP_DIVISOR
    $parameter $extra_flags"

  # shellcheck disable=SC2086
  "$CC" $CFLAGS $common_flags \
    -DIMPLEMENTATION_LABEL=\"WSR-full-$name-BCH511-$code\" \
    -I"$ROOT/full" "$ROOT/performance_harness.c" \
    "$ROOT/full/bch.c" "$ROOT/full/ecc.c" \
    -o "$ROOT/final-build/$name-$code"

  # shellcheck disable=SC2086
  "$CC" $CFLAGS $common_flags \
    -I"$ROOT/full" "$ROOT/correctness_harness.c" \
    "$ROOT/full/bch.c" "$ROOT/full/ecc.c" \
    -o "$ROOT/final-build/correctness-$name-$code"
}

build_one vector 1 264 -DLAC128
build_one vector 1 392 -DLAC192
build_one cacheline-optimized 2 264 -DLAC128 \
  '-DWSR_CACHELINE_UNROLL=1 -DWSR_SPECIALIZE_GF512=1 -DWSR_INLINE_GF512=1 -DWSR_INLINE_GF_ACCESS=1'
build_one cacheline-optimized 2 392 -DLAC192 \
  '-DWSR_CACHELINE_UNROLL=1 -DWSR_SPECIALIZE_GF512=1 -DWSR_INLINE_GF512=1 -DWSR_INLINE_GF_ACCESS=1'

{
  printf 'cc=%s\n' "$CC"
  printf 'cflags=%s\n' "$CFLAGS"
  printf 'cache_line_bytes=%s\n' "$CACHE_LINE_BYTES"
  printf 'warmup_divisor=%s\n' "$WARMUP_DIVISOR"
  "$CC" --version
  uname -a
} > "$ROOT/final-build/build-environment.txt"

