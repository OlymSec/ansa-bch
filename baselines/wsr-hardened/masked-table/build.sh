#!/bin/sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
CC=${CC:-cc}
CFLAGS=${CFLAGS:--O3 -march=native -Wall -Wextra -std=c99}

mkdir -p "$ROOT/build"

build_one() {
  code=$1
  parameter=$2

  if [ "$(uname -s)" = Darwin ]; then
    "$CC" $CFLAGS -D_DEFAULT_SOURCE -fcommon \
      -Dhtobe32=__builtin_bswap32 "$parameter" \
      -DIMPLEMENTATION_LABEL=\"WSR-hardened-masked-BCH511-$code\" \
      -I"$ROOT/masked" "$ROOT/performance_harness.c" \
      "$ROOT/masked/bch.c" "$ROOT/masked/ecc.c" \
      -o "$ROOT/build/masked-$code"
  fi

  "$CC" $CFLAGS -D_DEFAULT_SOURCE -fcommon \
    -Dhtobe32=__builtin_bswap32 "$parameter" \
    -I"$ROOT/masked" "$ROOT/correctness_harness.c" \
    "$ROOT/masked/bch.c" "$ROOT/masked/ecc.c" \
    -o "$ROOT/build/correctness-masked-$code"
}

build_one 264 -DLAC128
build_one 392 -DLAC192

{
  printf 'cc=%s\n' "$CC"
  printf 'cflags=%s\n' "$CFLAGS"
  "$CC" --version
  uname -a
} > "$ROOT/build/build-environment.txt"
