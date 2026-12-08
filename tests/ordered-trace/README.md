# Ordered control-flow and address-trace validation

This artifact directly checks the paper's architectural trace objective for
the final protected C384 and C320 BCH wrappers. It uses the final source
snapshots from the 2026-08-07 component-decomposition archive and GCC 11.4 on
the AArch64 VM.

The harness warms the decoder, writes a dedicated start marker, invokes the
complete fixed-coins protected wrapper, and writes an end marker. Valgrind
Lackey records every instruction fetch, load, store, and read-modify-write
event. `extract_trace.py` retains the ordered events between the two marker
stores and hashes the normalized `(operation,address,width)` sequence.

Every process receives a fixed-width two-character case identifier. This keeps
the initial stack layout identical across separate Valgrind invocations, so
the comparison uses raw addresses and does not normalize away stack-address
differences.

The 42 received-word cases per code comprise clean words, errors at coordinates 0 and 510,
structured and random patterns of weights `t` and `t+1`, low- and high-coordinate
clusters, the format-reserved storage bit, and 32 additional deterministic
random patterns spanning weights 1 through `t+1`. Each is tested with three
distinct data masks and rotation distances 0, 173, and 510, for 126
input/coin pairs per code. Correctable cases are also checked for functional
correctness; the reserved-bit case must fail with an all-zero output.

Run:

```sh
./run.sh
```

Each marked invocation is deterministic at fixed coins, while the campaign
varies both the received word and the supplied coins. Entropy acquisition and
rejection sampling are deliberately outside the marked region: their paths may
depend on fresh randomness, but not on the received word or secret-dependent
decoder state.

## Result

All 126 input/coin pairs for each code produced the same raw ordered trace:

| code | input/coin pairs | instructions | loads | stores | total events |
|---|---:|---:|---:|---:|---:|
| C384 | 126 | 241,564 | 12,408 | 5,525 | 259,497 |
| C320 | 126 | 538,508 | 29,163 | 11,388 | 579,059 |

The uncompressed canonical-trace SHA-256 values are
`b878bc186a54035ab3e04774f017f64b2e6ca860837dd9522654ad3b0db17486`
for C384 and
`9adb6bd68061e1492f0d33aa028ecad65486fbb284534ff3f2f96c5470397b37`
for C320. `trace-hashes.csv` reports the same digest for every case within its
code. This is direct dynamic evidence for the tested GCC 11.4 binaries and
input classes; it is not a proof for all inputs, compilers, or processors.
