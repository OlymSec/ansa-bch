#!/usr/bin/env bash
set -euo pipefail

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
AUDIT="$ROOT/audit/wsr-native-comparison"
RESULTS="$ROOT/results/wsr-native-comparison"

mkdir -p "$AUDIT/disassembly" "$AUDIT/symbols"

for name in bch392-wsr-native-corrected bch392-wsr bch392-core \
            bch392-complete bch264-wsr-native-corrected bch264-wsr \
            bch264-core bch264-complete; do
  objdump -drwC -Mintel "$ROOT/build/$name" \
    > "$AUDIT/disassembly/$name.objdump.txt"
  nm -an "$ROOT/build/$name" > "$AUDIT/symbols/$name.nm.txt"
done

sha256sum "$ROOT"/build/bch392-{wsr-native-corrected,wsr,core,complete} \
          "$ROOT"/build/bch264-{wsr-native-corrected,wsr,core,complete} \
  > "$AUDIT/binary-sha256.txt"
find "$ROOT/source/wsr-native-corrected-lac128" \
     "$ROOT/source/wsr-native-corrected-lac192" -type f -print0 \
  | sort -z | xargs -0 sha256sum > "$AUDIT/native-corrected-source-sha256.txt"
find "$RESULTS" -type f -print0 | sort -z | xargs -0 sha256sum \
  > "$AUDIT/results-sha256.txt"
cc --version > "$AUDIT/compiler.txt"
uname -a > "$AUDIT/uname.txt"
