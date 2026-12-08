#!/usr/bin/env bash
set -euo pipefail

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
CAMPAIGN="$ROOT/comparison/x86-four-parameter"
SAMPLES=${SAMPLES:-5000}
PIN_CPU=${PIN_CPU:-}

case "$(uname -m)" in
  x86_64|amd64) ;;
  *) echo "the original-WSR four-parameter campaign requires x86-64" >&2; exit 2 ;;
esac
command -v taskset >/dev/null 2>&1 || {
  echo "the four-parameter campaign requires Linux taskset" >&2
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
  echo "refusing to overwrite existing four-parameter results or audit" >&2
  exit 2
fi
mkdir -p "$CAMPAIGN/audit"

"$CAMPAIGN/build.sh"
"$CAMPAIGN/validate.sh"
"$CAMPAIGN/run.sh"
python3 "$CAMPAIGN/analyze.py"
"$CAMPAIGN/collect_audit.sh"

echo "$CAMPAIGN/results"
