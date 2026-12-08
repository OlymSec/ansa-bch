# Provenance

Collection date: 2026-08-10.

The campaign ran on a physical Intel Core i7-13700 host with Debian 12,
Linux 6.8.12, and GCC 12.2. The host reported no virtualization. All measured
binaries used `-O3 -march=native -std=c11 -Wall -Wextra` and were compiled to
abort unless executed on logical CPU 3, a P-core thread under the performance
governor. CPU 10 was rejected before measurement because two independent load
checks found persistent host activity there. The raw `/proc/stat` snapshots
supporting the final CPU choice are retained under `audit/`.

The sources combine three archived experiment lineages:

- compiler-preserved enhanced WSR masked-table sources for the two parameter
  sets distributed with WSR;
- the matched table-free implementation for those same two codes; and
- the exact ANSA C384 and C320 reference decoders plus their WSR-style ports.

Production ANSA-IBKEM sources were not modified or benchmarked. In particular,
this artifact makes no statement about x86-64 NTT, SHA-3, encapsulation, or
decapsulation performance.

The remote completed archive had SHA-256:

```text
3d0a0e989a86f0519c5405464e1e87c60379f6dcd2908afa5bcd755efc110a85
```

That hash was verified after transfer. The source, result, measured-binary,
and validation-binary hashes generated on the measurement host were then
rechecked successfully in the local staging directory. See `audit/` for the
compiler logs, correctness results, topology, process snapshot, symbols, and
full disassembly; see `results/raw/` for all 360,000 retained samples.

## Focused ANSA comparison

A second campaign on the same physical i7 host compares three boundaries at
the exact ANSA C384 and C320 parameters: the deliberately leaky clean-word
fast path, the complete safe table-free wrapper, and the compiler-preserved
WSR-style masked-table port.  It ran on logical CPU 8, a P-core thread under
the performance governor, and retained another 180,000 per-call observations.
The original four-parameter results and audit were not replaced.  The focused
data are under `results/fast-safe-wsr/`, with their separate audit under
`audit/fast-safe-wsr-i7-13700/`.

The transferred focused result archive had SHA-256:

```text
bfd942b3a7d9773a03168ffb1c340e4fe70ed71f0db67341103f3d97645d7802
```

The corresponding source-transfer archive had SHA-256:

```text
1582b05b023294db13fc2a6cfa90e48ff738b08ec4b30d2c933fb85d72434268
```
