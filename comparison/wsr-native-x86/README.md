# Native, enhanced, and table-free BCH comparison on physical x86-64

This campaign investigates the exact WSR source before using it as a latency
baseline, then compares a minimally corrected native build, the
compiler-preserved enhanced masked-table build, and the table-free method at
WSR's two distributed parameter sets.

## Source validation

The native directories are exact copies of `Common/Standalone BCH/Blinded
Table Scan` from `Constant_BCH-master.zip`, SHA-256
`1b60d4480b971816cb6d4682781bb316868eaca0bed227fdd2526fb2920f0ea2`.
They match WSR artifact commit `6a77357a830ffa5135a36293d2bb5ad53b7c584f`.

The exact source fails a full-coordinate correctness test under both `-O0` and
`-O3`:

| Configuration | First failing systematic bit |
| --- | ---: |
| BCH(511,392,27), radius 13 | 112 |
| BCH(511,264,59), radius 29 | 240 |

The correction loop calls `data_read` and `data_write` with `MAX_ERROR+1` as
the scanned byte count, although the selected coordinate may lie anywhere in
the `DATA_LEN`-byte systematic region. The two files in
`audit/wsr-native-comparison/native-corrected-*.patch` change only those two
arguments to `DATA_LEN`. The corrected builds pass all 509 and 507 active
single-error coordinates and 2,936 and 3,952 total checks, respectively.

The minimally corrected native build is only a performance calibration. Its
parity recomputation still indexes `mod8_tab` with received data and therefore
does not meet the fixed-address objective. The enhanced WSR build protects
those remaining accesses and is the compiler-preserved fixed-address
performance baseline. It has not received the target-specific timing
qualification needed for a security baseline. On the measured i7, enhancement
costs 8.0--8.2% for the radius-13 code and 5.4--5.5% for the radius-29 code,
showing that the table-free speedup is not caused by a large hardening penalty.

## Matched result

Values are medians of three run-level means in microseconds. The last column
uses enhanced WSR divided by the complete table-free wrapper.

| Configuration | Case | Native corrected | Enhanced WSR | Table-free core | Complete wrapper | Enhanced/complete |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| (392,13) | clean | 840.454 | 908.096 | 11.030 | 12.863 | 70.60x |
| (392,13) | one error | 840.265 | 908.982 | 11.031 | 12.853 | 70.72x |
| (264,29) | clean | 2,165.748 | 2,283.810 | 63.928 | 66.451 | 34.37x |
| (264,29) | one error | 2,167.437 | 2,285.030 | 63.645 | 66.343 | 34.44x |

The physical Intel i7-13700 experiment used GCC 12.2,
`-O3 -march=native`, a pinned P-core under the performance governor,
`CLOCK_MONOTONIC_RAW`, a one-second warm-up per block, and 5,000 retained calls
per case. Three repetitions used forward, reverse, and mixed orders. The 24
compressed raw files retain 240,000 calls; no sample was filtered.

`results/wsr-native-comparison` contains the measurements and derived tables.
`audit/wsr-native-comparison` contains correctness failures and passes,
patches, source and binary hashes, compiler records, symbols, and complete
disassemblies. `source/wsr-native-*` preserves the exact and minimally
corrected WSR trees; the remaining source snapshot rebuilds the enhanced WSR
and table-free binaries.
