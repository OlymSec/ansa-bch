# WSR-style masked-table decoders for ANSA BCH codes

This artifact ports the protected decoder structure of Walters and Sinha Roy
(WSR) to the two BCH instances used by the paper:

| instance | systematic bits | parity bits | radius | serialized layout |
|---|---:|---:|---:|---|
| C384 | 384 | 127 | 14 | 64 bytes; final low bit reserved |
| C320 | 320 | 191 | 21 | 64 bytes; final low bit reserved |

The public entry points are `ansa_wsr_c384_decode_checked` and
`ansa_wsr_c320_decode_checked` in `ansa_wsr_masked_table.h`. Their signatures
and success convention match the archived ANSA checked decoders: zero denotes
successful bounded-distance decoding and `-1` denotes failure.

## What was ported

The decoder retains WSR's ConSiBMA locator construction, log-domain Chien
search, seven-way packed masked selection over the complete 512-entry GF(2^9)
domain, and masked reads/writes for secret dynamic indices. All locator and
Chien loops run to public compile-time bounds.

The checked boundary also recomputes parity. Its byte-dependent generator-table
lookup scans all 256 candidate rows, so the encoder does not reintroduce a
secret-indexed address before the WSR decoder. This is important for an
end-to-end ANSA-IBKEM comparison.

The adaptation deliberately fixes unsafe or nonportable details in the public
WSR artifact:

- data correction scans the full 48- or 40-byte systematic region instead of
  using the upstream `MAX_ERROR+1` bound;
- parity sizes and packing come from the exact archived ANSA generators;
- the complete 511 live coordinates are searched and the reserved storage bit
  is rejected;
- signed-shift tests are expressed with unsigned constant-work primitives;
- compiler-opaque masks preserve full scans under optimization; and
- decoder state is erased before return.

C320 is a systematic subcode of the relevant parent BCH code. Its additional
generator constraints do not change the parent-root syndromes used by the
bounded-distance locator, while its exact 191-bit generator is retained by the
parity encoder.

Because the parameters, serialization, checked wrapper, and hardening repairs
differ from the published implementation, this artifact is labeled
**WSR-style masked-table**, not an unchanged WSR implementation.

## Build and validation

Run:

```sh
make check
make benchmark
make audit
```

`make check` compares against the embedded archived ANSA snapshots. The current
campaign performs 1,521 checks covering:

- all 512 packed power values and all 512 packed logarithm values;
- byte-for-byte encoder equivalence at multiple message lengths;
- clean decoding and every one of the 511 active single-error coordinates;
- deterministic and random patterns at every weight from zero through `t`;
- maximum-radius restoration of the complete systematic message;
- reserved-bit and unused-systematic-byte rejection; and
- 32 selected beyond-radius patterns per code (all rejected in this run).

The recorded GCC 11.4 AArch64 objects retain the complete masked scans. See
`audit/aarch64-vm/REVIEW.md` and the adjacent disassemblies. This object audit
must be repeated for every compiler/target combination used in the paper.

## Preliminary timing only

`results/aarch64-vm` is a DIT-off implementation smoke test on the local
virtual AArch64 machine, not a paper result. Medians of three 200-call means
were 79.976x/79.015x for C384 clean/one-error words and
57.789x/57.097x for C320. These ratios compare this WSR-style baseline with the
archived table-free decoder at identical ANSA parameters and inputs. The
planned x86-64 and physical Raspberry Pi campaigns remain necessary.

The benchmark times the complete checked decode call, including protected
parity recomputation, but excludes codeword construction, randomization, and
ANSA-IBKEM work outside BCH decoding.

## Provenance

The packed GF tables and decoder structure derive from the exact WSR
masked-table source embedded as `reference/wsr/bch.c`, with SHA-256
`43b95a8ca0083002cf095a86f024a75df8cd4c30db438ed1cb1c7591954a4c85`.
The embedded ANSA reference sources and tables come from
`deterministic-core-cost-20260809`:

```text
8e1ecb699636a5df7bc584492d080d04318993477807a9e126dc01424d82bf0c  C384 ansa_bch.c
cc58a9ab9d28e0261b7bc91266f1d83d64d7072bfd50ff0c18a5b7ba01674ddd  C384 tables
88c87c08c1229b430ad779911360a4596cc509ae5d94baeece51d2477d55d0e8  C320 ansa_bch.c
a3de8804d2acfd511f64918dc90824ec7b5dd313a3c2c1e30148d83d97b2001d  C320 tables
59301788000471f61c2b6527fb6233a90439617822e028ad99bd20838fe305b3  shared reference core
```
