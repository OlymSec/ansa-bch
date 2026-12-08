#!/usr/bin/env sh
set -eu

if [ "$#" -ne 1 ]; then
  echo "usage: $0 OUTPUT_DIRECTORY" >&2
  exit 2
fi

OUT=$1
CC_BIN=${CC:-cc}
mkdir -p "$OUT"

date -u +%Y-%m-%dT%H:%M:%SZ > "$OUT/captured-at-utc.txt"
uname -a > "$OUT/uname.txt"
{
  echo "cc=$CC_BIN"
  echo "opt_cflags=${OPT_CFLAGS:--O3 -std=gnu11 -Wall -Wextra}"
  echo "arch_cflags=${ARCH_CFLAGS:--march=native}"
  "$CC_BIN" --version
} > "$OUT/compiler.txt"

if command -v lscpu >/dev/null 2>&1; then
  lscpu > "$OUT/lscpu.txt"
fi
if command -v sysctl >/dev/null 2>&1; then
  sysctl -n machdep.cpu.brand_string > "$OUT/cpu-brand.txt" 2>/dev/null || true
  sysctl hw.optional.arm.FEAT_DIT > "$OUT/dit-capability.txt" 2>&1 || true
fi
if command -v taskset >/dev/null 2>&1; then
  taskset -pc $$ > "$OUT/process-affinity.txt"
else
  echo "taskset unavailable; run was not pinned by the restart scripts" \
    > "$OUT/process-affinity.txt"
fi
