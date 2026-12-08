# Source provenance and experimental roles

This kit is generated from `bch-const-experiments`. The generated
`SOURCE-MANIFEST.sha256` fixes the exact copied bytes. The complete TCHES
companion retains paper PDFs, raw evidence, measured binaries, and
disassemblies; this directory contains implementation and test source only.

| Kit path | Repository origin | Role |
| --- | --- | --- |
| `primary/c384` | `bch-const-experiments/code/ours/c384` | current C384 release, self-test, and timing source |
| `primary/c320` | `bch-const-experiments/code/ours/c320` | current C320 release, self-test, and timing source |
| `primary/backend_selftest.c` | `bch-const-experiments/code/ours/backend_selftest.c` | exhaustive scalar/PMULL field and rotation equivalence |
| `baselines/wsr-exact-ansa` | `bch-const-experiments/wsr-ansa-masked-table-20260810` | exact C384/C320 WSR-style port and conformance test |
| `baselines/wsr-reference-parameters` | `bch-const-experiments/code/ours/wsr-parameters` | WSR reference-parameter support |
| `baselines/wsr-hardened` | `bch-const-experiments/code/wsr-hardened` | compiler-preserved WSR cache-preload and masked-table variants |
| `comparison/x86-four-parameter` | `bch-const-experiments/x86-four-parameter-comparison-20260810` | physical-x86 four-parameter campaign source |
| `comparison/wsr-native-x86` | `bch-const-experiments/wsr-native-x86-comparison-20260810` | exact, corrected, and enhanced WSR comparison source |
| `fallback/final` | `bch-const-experiments/ditoff-affine-syndrome-masked-20260811` | final AArch64 DIT-off fallback and correctness tests |
| `tests/fallback-cost` | `bch-const-experiments/ditoff-affine-syndrome-mask-cost-20260811` | qualified-mode cost harnesses |
| `tests/mask-freshness` | `bch-const-experiments/mask-freshness-ablation-20260811` | final fallback mask-factorial stage harness |
| `tests/ordered-trace` | `bch-const-experiments/ordered-trace-validation-20260808` | ordered instruction/address trace harness and source snapshot |
| `tests/broad-input/broad_timing.c` | `bch-const-experiments/broad-input-final-fallback-20260811/harness/broad_timing.c` | uniform/high-weight timing harness, extended here with an ARM32 timer |

The WSR-derived sources originate from the public `Constant_BCH` repository at
commit `6a77357a830ffa5135a36293d2bb5ad53b7c584f`. The original archive has
SHA-256 digest
`1b60d4480b971816cb6d4682781bb316868eaca0bed227fdd2526fb2920f0ea2`.
Third-party notices embedded in those source files remain in place.

Generated build directories, executables, object files, disassemblies, raw
samples, and historical result directories are excluded. This prevents a
binary built for one processor from being mistaken for a valid binary on
another.
