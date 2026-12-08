# Handoff for a new experiment session

## Objective

Qualify and benchmark the table-free BCH decoder on a new ARM32 or x86-64
target. Establish BCH correctness and target-binary timing behavior before
attempting an ANSA-IBKEM encapsulation/decapsulation benchmark. Run every
campaign sequentially. For a bare-metal STM32F407 campaign, first read
`embedded/stm32f407/README.md`; the portable commands below target hosted
systems.

## First commands

```sh
cd source-code
./scripts/preflight.sh
make check
SAMPLES=2000 RUNS=1 ./scripts/run-primary-timing.sh
SAMPLES=2000 RUNS=1 ./scripts/run-broad-input.sh
SAMPLES=200 TRIALS=3 ./scripts/run-exact-comparison.sh
```

If these pass, inspect the optimized binaries and run three full repetitions:

```sh
SAMPLES=100000 RUNS=3 PIN_CPU=<quiet-core> ./scripts/run-primary-timing.sh
SAMPLES=100000 RUNS=3 PIN_CPU=<quiet-core> ./scripts/run-broad-input.sh
SAMPLES=5000 TRIALS=3 PIN_CPU=<quiet-core> ./scripts/run-exact-comparison.sh
```

## Scientific comparison plan

On ARM32 and x86-64, compare the primary scalar table-free C384/C320 decoder
with the exact-parameter WSR-style masked-table port. The latter is a repaired
port, not unchanged upstream WSR. Use the same host, compiler flags, pinning,
input cases, and thermal policy.

On x86-64, additionally run:

```sh
SAMPLES=5000 PIN_CPU=<quiet-core> ./scripts/run-four-parameter-x64.sh
SAMPLES=5000 PIN_CPU=<quiet-core> ./scripts/run-wsr-native-x64.sh
```

The second command distinguishes exact upstream WSR, minimally corrected WSR,
the compiler-preserved enhanced WSR baseline, and the table-free method. The
unmodified upstream source has a known correction-bound failure and must not be
reported as a conforming latency baseline. Preserve disassembly and hashes.

## Architecture rules

- ARM32 and x86-64 use the scalar backend. Neither has an Arm DIT state.
- The portable timing scripts change DIT only when
  `PRIMARY_DEFINES=-DENABLE_DIT` is supplied on supporting AArch64.
- The fixed-scan affine fallback is AArch64-only and requires PMULL/NEON. It is
  not an ARM32 fallback.
- AArch64 PMULL alone is not a DIT-off guarantee. Use the documented affine
  fallback when the primary target binary fails its DIT-off screen.
- Coordinate randomization is optional. It is a physical-trace decorrelation
  heuristic, not the source of the table-free algorithm or a proved power/EM
  countermeasure.
- A no-alert timing screen qualifies only the measured binary, target, input
  families, and conditions. It is not a portable proof of constant timing.

## Evidence to retain

Keep every scheduled raw sample, online and recomputed summaries, compiler
version and flags, CPU/OS/virtualization metadata, pinning policy, source and
binary hashes, symbols, and complete disassembly. Do not filter samples or
report only a favorable repetition. Include same-distribution controls,
clean/single-error, endpoint, radius-`t`/`t+1`, uniform-word, and high-weight
families as supplied by the scripts.

Do not run BCH, WSR, or KEM benchmarks concurrently. Do not make an x86
ANSA-IBKEM throughput claim until the BCH runs are complete and the intended
x86 NTT and SHAKE/SHA-3 implementations are confirmed in that KEM build.

## Package status

See `VERIFICATION.md`. The source archive was extracted independently on
AArch64 and on the physical i7-13700. The primary and WSR conformance checks
passed on both, and a sequential x86-64 timing smoke campaign completed. A new
ARM32 or x86-64 build remains a new native-target run; do not infer its result
from either packaging host.
