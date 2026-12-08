#!/usr/bin/env bash
set -euo pipefail

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
CPU=${CPU:-10}
OUT="$ROOT/audit/correctness.txt"

: > "$OUT"
run_check() {
  local label=$1
  shift
  printf '[%s]\n' "$label" >> "$OUT"
  taskset -c "$CPU" "$@" >> "$OUT" 2>&1
}

run_check exact-ansa "$ROOT/build/validation-exact"
run_check wsr-bch392 "$ROOT/build/validation-bch392-wsr"
run_check wsr-bch264 "$ROOT/build/validation-bch264-wsr"
run_check table-free-bch392 "$ROOT/build/validation-bch392-new" 20
run_check table-free-bch264 "$ROOT/build/validation-bch264-new" 20

printf 'all validation programs passed\n' >> "$OUT"
