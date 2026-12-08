#!/bin/sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
BUILD="$ROOT/build"
CC_BIN=${CC:-cc}
CFLAGS="-O3 -march=native -Wall -Wextra -Werror -g -fno-pie -no-pie"

mkdir -p "$BUILD" "$ROOT/results"

"$CC_BIN" $CFLAGS -DANSA_VARIANT=1 \
  "$ROOT/trace_harness.c" \
  "$ROOT/source-snapshot/ansa1/ansa_bch.c" \
  -o "$BUILD/trace-c384"

"$CC_BIN" $CFLAGS -DANSA_VARIANT=3 \
  "$ROOT/trace_harness.c" \
  "$ROOT/source-snapshot/ansa1536/ansa_bch.c" \
  -o "$BUILD/trace-c320"

objdump -d "$BUILD/trace-c384" > "$ROOT/results/trace-c384.objdump.txt"
objdump -d "$BUILD/trace-c320" > "$ROOT/results/trace-c320.objdump.txt"

{
  "$CC_BIN" --version | head -1
  valgrind --version
  uname -a
} > "$ROOT/results/environment.txt"

(
  cd "$ROOT"
  find source-snapshot -type f -print0 | sort -z | xargs -0 sha256sum
  sha256sum README.md trace_harness.c extract_trace.py summarize.py \
    build.sh run.sh build/trace-c384 build/trace-c320
) > "$ROOT/results/source-and-binary-sha256.txt"
