# Provenance

Collection date: 2026-08-10.

The native WSR trees were extracted from the repository-level
`Constant_BCH-master.zip`, SHA-256
`1b60d4480b971816cb6d4682781bb316868eaca0bed227fdd2526fb2920f0ea2`.
`audit/wsr-native-comparison/native-exact-decoder-sha256.txt` records the exact
decoder hashes. The minimally corrected trees differ only by the two scan-bound
changes recorded in the adjacent patches; the nonzero `diff.status` files
confirm that a difference exists and the patches give its complete content.

The enhanced WSR and table-free sources are the same snapshots used by
`x86-four-parameter-comparison-20260810`. The measured host was a physical
Intel Core i7-13700. The harness checked and pinned CPU 3, warmed every
implementation/case for one second, and retained 5,000 per-call
`CLOCK_MONOTONIC_RAW` observations. The three repetitions used forward,
reverse, and mixed orders. No sample was rejected.

The returned campaign archive had SHA-256
`f72ddaddd443716b77caf2e0b407768b3cf1440cb25ddb0c9058619d59eb1d82`.
It contains the measured binaries, raw and derived results, exact/corrected
native sources, correctness records, symbols, disassemblies, and collection
scripts. The enhanced and table-free source dependencies were copied from the
already archived sibling campaign after transfer so this directory can be
rebuilt independently; those files are byte-identical to that sibling.
