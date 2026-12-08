#!/usr/bin/env bash
set -euo pipefail

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
AUDIT="$ROOT/audit"
CPU=${CPU:-10}

mkdir -p "$AUDIT/disassembly" "$AUDIT/symbols"

{
  date -u +%Y-%m-%dT%H:%M:%SZ
  uname -a
  systemd-detect-virt || true
  printf 'expected_cpu=%s\n' "$CPU"
  printf 'online_cpus='
  cat /sys/devices/system/cpu/online
  printf 'performance_governor_cpu%s=' "$CPU"
  cat "/sys/devices/system/cpu/cpu$CPU/cpufreq/scaling_governor"
  printf 'current_frequency_cpu%s_khz=' "$CPU"
  cat "/sys/devices/system/cpu/cpu$CPU/cpufreq/scaling_cur_freq"
  printf 'loadavg='
  cat /proc/loadavg
  printf 'perf_event_paranoid='
  cat /proc/sys/kernel/perf_event_paranoid
} > "$AUDIT/environment.txt"

lscpu > "$AUDIT/lscpu.txt"
cat /proc/cpuinfo > "$AUDIT/cpuinfo.txt"
cat "/sys/devices/system/cpu/cpu$CPU/topology/thread_siblings_list" \
  > "$AUDIT/cpu-siblings.txt"
ps -eLo pid,psr,pcpu,pmem,comm --sort=-pcpu > "$AUDIT/process-snapshot.txt"
cc --version > "$AUDIT/compiler.txt"
objdump --version > "$AUDIT/objdump-version.txt"

find "$ROOT/source" -type f -print0 | sort -z | \
  xargs -0 sha256sum > "$AUDIT/source-sha256.txt"
find "$ROOT/results" -type f -print0 | sort -z | \
  xargs -0 sha256sum > "$AUDIT/results-sha256.txt"
sha256sum "$ROOT"/build/bch*-* "$ROOT"/build/c3*-* \
  > "$AUDIT/measured-binary-sha256.txt"
sha256sum "$ROOT"/build/validation-* > "$AUDIT/validation-binary-sha256.txt"

for binary in "$ROOT"/build/bch*-* "$ROOT"/build/c3*-*; do
  name=$(basename "$binary")
  objdump -drwC "$binary" > "$AUDIT/disassembly/$name.objdump.txt"
  nm -an "$binary" > "$AUDIT/symbols/$name.nm.txt"
done
