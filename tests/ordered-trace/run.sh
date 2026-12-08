#!/bin/sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
RESULTS="$ROOT/results"
CASE_COUNT=${CASE_COUNT:-42}
COIN_COUNT=${COIN_COUNT:-3}

"$ROOT/build.sh"
printf 'code,coin,case,event_count,instructions,loads,stores,modifies,sha256\n' \
  > "$RESULTS/trace-hashes.csv"
printf 'code,coin,case,label,weight,result,sink\n' > "$RESULTS/program-output.csv"

for code in c384 c320; do
  binary="$ROOT/build/trace-$code"
  marker=$(nm -n "$binary" | awk '$3 == "trace_marker" { print $1 }')
  if [ -z "$marker" ]; then
    echo "trace_marker not found in $binary" >&2
    exit 1
  fi

  coin_id=0
  while [ "$coin_id" -lt "$COIN_COUNT" ]; do
    coin_arg=$(printf '%02u' "$coin_id")
    case_id=0
    while [ "$case_id" -lt "$CASE_COUNT" ]; do
      case_arg=$(printf '%02u' "$case_id")
      raw_trace=$(mktemp "/tmp/bch-$code-coin-$coin_id-case-$case_id.XXXXXX")
      program_output=$(mktemp "/tmp/bch-$code-output-$coin_id-$case_id.XXXXXX")
      normalized=$(mktemp "/tmp/bch-$code-normalized-$coin_id-$case_id.XXXXXX")
      trap 'rm -f "$raw_trace" "$program_output" "$normalized"' EXIT HUP INT TERM

      valgrind --quiet --tool=lackey --trace-mem=yes --basic-counts=no \
        "$binary" "$case_arg" "$coin_arg" \
        > "$program_output" 2> "$raw_trace"

      if [ "$coin_id" -eq 0 ] && [ "$case_id" -eq 0 ]; then
        python3 "$ROOT/extract_trace.py" --input "$raw_trace" \
          --marker "$marker" --code "$code" --coin "$coin_id" \
          --case "$case_id" --trace-out "$normalized" \
          >> "$RESULTS/trace-hashes.csv"
        gzip -n -9 -c "$normalized" > "$RESULTS/$code-canonical.trace.gz"
      else
        python3 "$ROOT/extract_trace.py" --input "$raw_trace" \
          --marker "$marker" --code "$code" --coin "$coin_id" \
          --case "$case_id" >> "$RESULTS/trace-hashes.csv"
      fi
      sed -n '1p' "$program_output" >> "$RESULTS/program-output.csv"

      rm -f "$raw_trace" "$program_output" "$normalized"
      trap - EXIT HUP INT TERM
      case_id=$((case_id + 1))
    done
    coin_id=$((coin_id + 1))
  done
done

python3 "$ROOT/summarize.py" "$RESULTS/trace-hashes.csv" \
  > "$RESULTS/summary.txt"
(
  cd "$ROOT"
  sha256sum results/c384-canonical.trace.gz \
    results/c320-canonical.trace.gz results/trace-hashes.csv \
    results/program-output.csv results/environment.txt results/summary.txt \
    results/source-and-binary-sha256.txt results/trace-c384.objdump.txt \
    results/trace-c320.objdump.txt
) > "$RESULTS/result-sha256.txt"
cat "$RESULTS/summary.txt"
