# BCH source and experiment restart kit

This source-only kit accompanies the TCHES artifact for *Table-Free
Constant-Work BCH Decoding by Algebraic Index Elimination*. It contains the BCH
implementations and test programs needed to establish correctness first and
then collect new native data on ARM32, x86-64, or AArch64. Historical results,
measured binaries, and disassemblies remain in the claim-specific directories
at the root of the complete companion.

No result in this kit qualifies an untested compiler or processor. Build and
run the tests on the target itself, preserve the generated environment record,
and inspect the target binary before making a constant-time claim. Run all
benchmark campaigns sequentially.

## Quick start

The minimum dependencies are a GCC- or Clang-compatible C compiler, GNU Make,
Python 3, and standard Unix tools.

```sh
./scripts/preflight.sh
make check
SAMPLES=2000 RUNS=1 ./scripts/run-primary-timing.sh
SAMPLES=200 TRIALS=3 ./scripts/run-exact-comparison.sh
```

After the smoke run succeeds, collect the intended campaign:

```sh
SAMPLES=100000 RUNS=3 PIN_CPU=2 ./scripts/run-primary-timing.sh
SAMPLES=100000 RUNS=3 PIN_CPU=2 ./scripts/run-broad-input.sh
SAMPLES=5000 TRIALS=3 PIN_CPU=2 ./scripts/run-exact-comparison.sh
```

`PIN_CPU` is optional. On Linux it is applied through `taskset`; elsewhere the
scripts run unpinned and record that fact. The portable scripts create
timestamped directories below `results/`. The two historical x86 campaign
wrappers preserve their original result layout and refuse to overwrite it.

The portable timing builds do not change PSTATE.DIT by default. This is the
appropriate profile for ARM32, x86-64, and AArch64 targets without DIT. On a
supporting AArch64 target whose primary backend is intentionally qualified
with DIT, set `PRIMARY_DEFINES=-DENABLE_DIT`; the harness writes the requested
state and verifies its readback before sampling. Do not use that option on
ARM32 or x86-64.

## Random-coin and compiler contracts

The complete wrapper's blind buffer has a fixed public layout. The first `k/8`
bytes are the codeword-mask message. The final two bytes are the canonical
little-endian encoding of a coordinate in `[0,510]`. Generate that coordinate
by drawing a nine-bit candidate and rejecting 511; reducing an unrestricted
integer modulo 511 would be biased. The timing harnesses implement this
rejection sampler, and the decoder's defensive reduction is the identity on
every valid coin string.

On x86, the compiler-opaque mask primitive declares the `cc` clobber because
`neg` modifies condition flags. A new target build must still be inspected:
the inline-assembly constraint protects this primitive, not every surrounding
selection or address calculation.

## Platform matrix

| Component | ARM32 | x86-64 | AArch64 |
| --- | --- | --- | --- |
| Scalar C384/C320 implementation and self-tests | yes | yes | yes |
| Boundary and broad-input timing harnesses | yes | yes | yes |
| Exact-ANSA WSR-style masked-table check/benchmark | yes | yes | yes |
| WSR reference-parameter comparison | no packaged ARM32 timer | yes | yes |
| Original-WSR four-parameter paper campaign | no | yes | no |
| PMULL/NEON affine fallback | no | no | yes, crypto extension required |
| DIT state control | unavailable | unavailable | target-dependent |

The portable ARM32 scripts target Linux and use `clock_gettime`. The exact
STM32F407 DWT measurement, collection, and build-configuration snapshot is in
`embedded/stm32f407/`; it requires integration into a libopencm3 board project
as documented there.

ARM32 uses the scalar backend and `clock_gettime` in the portable timing
harnesses. It does not use or emulate Arm Data Independent Timing (DIT). The
final fallback is not an ARM32 implementation: it uses AArch64 PMULL/NEON and
must be treated as a separate target-specific backend. Its build defaults to
`-march=armv8.4-a+crypto`; override `FALLBACK_ARCH_CFLAGS` only with flags that
still enable PMULL on the target.

## Directory map

- `primary/`: current scalar/PMULL C384 and C320 release sources, exhaustive
  codec self-tests, and aggregate and stage timing programs.
- `baselines/wsr-exact-ansa/`: WSR-style masked-table ports for the exact C384
  and C320 layouts, with reference encoders and a 1,521-check conformance test.
- `baselines/wsr-reference-parameters/`: table-free and WSR code for
  `BCH(511,392,13)` and `BCH(511,264,29)`.
- `baselines/wsr-hardened/`: compiler-preserved cache-preload and masked-table
  WSR baselines used by the paper's historical comparisons.
- `comparison/x86-four-parameter/`: source-only physical-x86 campaign for WSR
  reference parameters and exact ANSA parameters.
- `comparison/wsr-native-x86/`: exact upstream, minimally corrected,
  compiler-preserved enhanced WSR, and table-free comparison at WSR's two
  distributed parameter sets.
- `fallback/final/`: final fixed-scan affine fallback and its standalone
  AArch64 correctness tests.
- `embedded/stm32f407/`: exact Cortex-M4 DWT timing harness, serial collector,
  and build-configuration snapshot used for the paper's board campaign.
- `tests/`: broad-input, fallback-cost, mask-freshness, and ordered-trace test
  sources. Target restrictions appear in their local documentation.
- `scripts/`: portable orchestration and host-record collection.
- `SOURCE-MANIFEST.sha256`: hashes of every file in this source kit other than
  the manifest itself.

## Core commands

```sh
make check                  # portable primary + exact-ANSA WSR correctness
make check-primary          # C384 and C320 release self-tests only
make check-wsr-exact        # exact-parameter WSR-style conformance only
make check-wsr-reference    # x86-64/AArch64 reference-parameter self-tests
make check-fallback         # AArch64 PMULL/NEON fallback only
make build-primary-timing   # aggregate and stage timing binaries
make build-broad-input      # arbitrary/high-weight input timing binaries
```

For the physical-x86 comparisons corresponding to the paper, run:

```sh
SAMPLES=5000 PIN_CPU=2 ./scripts/run-four-parameter-x64.sh
SAMPLES=5000 PIN_CPU=2 ./scripts/run-wsr-native-x64.sh
```

These campaigns validate binaries before timing and require x86-64 Linux with
`taskset`. The WSR-native campaign retains exact upstream trees for diagnosis
but does not time them: the unmodified source fails full-coordinate
conformance. It times the minimally corrected native code, the enhanced
compiler-preserved baseline, and the complete table-free wrapper.

## Interpreting a new target run

Correctness is a prerequisite, not a timing result. Retain all scheduled raw
samples, report signed class means and Welch statistics, and include a
same-distribution control. A lack of a mean-timing alert does not prove
noninterference or resistance to power or electromagnetic leakage. Conversely,
a signal on a new compiler or processor disqualifies that binary until its
cause is identified or an applicable target-specific fallback is validated.

The exact-ANSA benchmark compares a table-free checked decoder with a WSR-style
masked-table checked decoder at identical code parameters and serialization.
It is a new-platform diagnostic, not a substitute for the paper's
complete-wrapper comparison. Keep this scope explicit in any report.

See `EXPERIMENT-HANDOFF.md` for a self-contained prompt for a new experiment
session, `RESTART-CHECKLIST.md` for the ordered procedure, `PROVENANCE.md` for
source lineage, and `VERIFICATION.md` for tests already rerun from a clean
extraction.

## Paper

[ansa-bch-ct-tablefree-tches-short.pdf](ansa-bch-ct-tablefree-tches-short.pdf),
*Table-Free Constant-Work BCH Decoding by Algebraic Index Elimination*,
introduces algebraic index elimination, a table-free realization of the paired
constant-work Berlekamp–Massey schedule of Walters and Sinha Roy (WSR) in which
received-word-dependent table selections become fixed circuits over public
addresses. It proves bounded-distance correctness through radius t and
source-level trace regularity, and instantiates the decoder for length-511 BCH
subcodes with (k, t) = (384, 14) and (320, 22), eliminating 5.2 and 7.2 KiB of
received-word-selected tables. With the 384-dimensional subcode, ANSA-IBKEM1
and ANSA-IBKEM2 decapsulation is 25.5× and 10.9× faster than with
fixed-address WSR baselines. This kit contains the paper's C384 and C320
decoders, its WSR baselines, and the correctness and timing harnesses behind
its x86-64, AArch64 and Cortex-M4 measurements.
