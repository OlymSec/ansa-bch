#!/usr/bin/env bash
set -euo pipefail

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
CAMPAIGN="$ROOT/comparison/wsr-native-x86"
SAMPLES=${SAMPLES:-5000}
PIN_CPU=${PIN_CPU:-}

case "$(uname -m)" in
  x86_64|amd64) ;;
  *) echo "the WSR-native campaign requires x86-64" >&2; exit 2 ;;
esac
command -v taskset >/dev/null 2>&1 || {
  echo "the WSR-native campaign requires Linux taskset" >&2
  exit 2
}

if [[ -z "$PIN_CPU" ]]; then
  allowed=$(taskset -pc $$ | sed 's/.*: //')
  PIN_CPU=${allowed%%,*}
  PIN_CPU=${PIN_CPU%%-*}
fi

export EXPECTED_CPU=$PIN_CPU
export CPU=$PIN_CPU
export SAMPLES
export CFLAGS=${CFLAGS:--O3 -march=native -std=gnu11 -Wall -Wextra}

if [[ -e "$CAMPAIGN/results" || -e "$CAMPAIGN/audit" ]]; then
  echo "refusing to overwrite existing WSR-native results or audit" >&2
  exit 2
fi

"$CAMPAIGN/build.sh"

# Exact upstream trees are retained to reproduce their known failures. Only
# corrected and enhanced sources must pass before timing.
taskset -c "$PIN_CPU" \
  "$CAMPAIGN/build/validation-bch392-wsr-native-corrected"
taskset -c "$PIN_CPU" \
  "$CAMPAIGN/build/validation-bch264-wsr-native-corrected"
taskset -c "$PIN_CPU" "$CAMPAIGN/build/validation-bch392-wsr"
taskset -c "$PIN_CPU" "$CAMPAIGN/build/validation-bch264-wsr"
"$CAMPAIGN/build/validation-bch392-new" 20
"$CAMPAIGN/build/validation-bch264-new" 20

"$CAMPAIGN/run_wsr_native_comparison.sh"
python3 "$CAMPAIGN/analyze_wsr_native_comparison.py"
"$CAMPAIGN/collect_wsr_native_audit.sh"

echo "$CAMPAIGN/results/wsr-native-comparison"
