#!/bin/sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
CC=${CC:-cc}
CFLAGS=${CFLAGS:--O3 -march=native -Wall -Wextra -std=c99}

mkdir -p "$ROOT/build"

build_one() {
  parameter=$1
  output=$2
  "$CC" $CFLAGS -D_DEFAULT_SOURCE -fcommon -Dhtobe32=__builtin_bswap32 \
    "$parameter" -I"$ROOT" -I"$ROOT/wsr-full" \
    "$ROOT/same_code_bench.c" "$ROOT/new_method.c" \
    "$ROOT/wsr-full/bch.c" "$ROOT/wsr-full/ecc.c" \
    -o "$ROOT/build/$output"
}

build_one -DLAC128 same-code-lac128
build_one -DLAC192 same-code-lac192

{
  echo "cc=$CC"
  echo "cflags=$CFLAGS"
  "$CC" --version
} > "$ROOT/build/build-environment.txt"
