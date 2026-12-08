# Four-parameter BCH comparison on physical x86-64

This artifact performs a matched standalone comparison of three decoder
boundaries on four binary BCH configurations over GF(2^9):

| label | systematic bits | parity bits | radius | active coordinates |
|---|---:|---:|---:|---:|
| BCH511-392-t13 | 392 | 117 | 13 | 509 |
| BCH511-384-t14 | 384 | 127 | 14 | 511 |
| BCH511-320-t21 | 320 | 191 | 21 | 511 |
| BCH511-264-t29 | 264 | 243 | 29 | 507 |

The measured methods are the compiler-preserved enhanced WSR masked-table
decoder, the deterministic table-free core, and the complete table-free
wrapper. The complete wrapper includes fresh operating-system randomness,
valid-codeword masking, coordinate randomization, restoration, and cleanup.

For the two ANSA configurations, the artifact also builds a deliberately leaky
clean-word fast path.  `run_fast_safe_wsr.sh` measures that path, the complete
table-free wrapper, and WSR masked-table selection in one sequential,
order-permuted campaign.  Its results are kept under
`results/fast-safe-wsr/`; it does not overwrite the four-parameter campaign.

All three focused builds recompute parity.  The safe and WSR-style builds then
use a fixed-round locator and a complete parent-code Chien scan.  The fast
build returns immediately when parity matches; a one-error word falls through
to the same deterministic table-free decoder used by the core build.  Every
build decodes the same encoded word and the same word with its first active
coordinate flipped.

## Protocol

- physical Intel Core i7-13700, a checked P-core under the performance
  governor (CPU 10 by default; the measured CPU is recorded in the audit);
- GCC 12.2 with `-O3 -march=native -std=c11 -Wall -Wextra`;
- `CLOCK_MONOTONIC_RAW` around every decoder call;
- one-second warm-up before each method/case block;
- 5,000 retained samples per block;
- clean and one-error cases;
- three repetitions in forward, reverse, and mixed orders;
- no sample rejection or outlier filtering.

Run `build.sh`, `validate.sh`, `run.sh`, `analyze.py`, and
`collect_audit.sh` in that order. Build with `EXPECTED_CPU=N` and run the
remaining scripts with `CPU=N`. The harness requires `taskset` and aborts if
the measured thread is not executing on the selected CPU.

For the focused ANSA comparison, replace `run.sh` and `analyze.py` with
`run_fast_safe_wsr.sh` and `analyze_fast_safe_wsr.py` after the common build
and validation steps.  The retained physical-i7 campaign used logical CPU 8;
see `results/fast-safe-wsr/PROVENANCE.md` and
`audit/fast-safe-wsr-i7-13700/`.

End-to-end ANSA-IBKEM benchmarking is intentionally outside this artifact.
The current x86-64 IBKEM tree does not yet contain the intended optimized NTT
and SHA-3 paths, so such measurements would not support a representative
decapsulation claim.

See `PROVENANCE.md` for source lineage and transfer verification, `results/`
for the retained measurements and derived tables, and `audit/` for correctness,
environment, compiler, hash, symbol, and disassembly records.
