# Qualified-path fallback cost

This directory contains the cost experiment for the two qualified Apple-M5
deployment paths: the primary scalar randomized decoder with PSTATE.DIT
enabled and the fixed-scan affine randomized decoder with PSTATE.DIT disabled.
Both are compiled from the final fallback source snapshot. Each process writes
and reads back its required DIT state before warm-up.

The paper-facing campaign is under `physical-m5`. It uses Apple Clang 21,
three sequential repetitions, and 5,000 clean plus 5,000 one-error decodings
per binary and repetition. Fresh wrapper coins are generated outside the timed
interval. The implementation order is reversed and rotated across repetitions.
Raw observations, online summaries, measured binaries, disassemblies, host
metadata, and binary hashes are retained.

`physical-m5/summary.csv` reports medians of the three run-level means:

| Code | Backend and mode | Clean us | One error us | Clean slowdown | Error slowdown |
| --- | --- | ---: | ---: | ---: | ---: |
| C384 | primary, DIT enabled | 10.222 | 10.236 | 1.000 | 1.000 |
| C384 | fallback, DIT disabled | 207.714 | 207.654 | 20.321 | 20.286 |
| C320 | primary, DIT enabled | 17.497 | 17.507 | 1.000 | 1.000 |
| C320 | fallback, DIT disabled | 334.734 | 335.179 | 19.131 | 19.146 |

Rebuild and rerun on an arm64 macOS host with:

```sh
./build_m5.sh
./run_m5.sh
```

The `reproduction` and `bin` directories retain the earlier matched DIT-off
comparison on the AArch64 VM. Those diagnostic measurements are no longer
used in Table 12.
