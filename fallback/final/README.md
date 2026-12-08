# Syndrome-masked fixed-scan affine fallback

This source snapshot extends the 2026-08-09 fixed-scan affine fallback after a
physical Apple M5 stage campaign found a small DIT-off difference during C384
syndrome accumulation. The historical 2026-08-09 artifact remains unchanged
and its manifest still verifies.

The new `ANSA_BCH_AFFINE_SYNDROME_MASK` path keeps every odd syndrome in an
affine encoding while it is accumulated. For odd-syndrome index `h`, two bytes
from the fresh codeword-mask region define a uniform nine-bit mask `u[h]`.
The stored value is `S xor u[h]`. Even syndromes and their masks are both
squared, so the binary BCH identity is preserved. Coordinate multiplication is
applied to the encoded syndromes and their masks. At locator entry, XOR with
`u[h] xor r` converts a syndrome directly to the locator round's affine mask
`r`; the unmasked syndrome is never materialized at that boundary.

The transformation is algebraically exact because field addition, squaring,
and multiplication by a public field element are linear over `F_2`. It does
not change the BCH recurrence. Both complete C384 and C320 self-tests pass,
including randomized patterns through correction radii 14 and 21.

The syndrome masks reuse fresh bytes already required for valid-codeword
masking, so the random-buffer size and public API are unchanged. Their purpose
is empirical operand-distribution hardening, not probing security; no
independence or composability claim is made for the affine encodings.

The decoder API consumes a fixed-size accepted blind buffer: 78 bytes for C384
and 84 bytes for C320. The two coordinate bytes must canonically encode a value
in `0,...,510`. To construct them without bias, the caller extracts a nine-bit
candidate from two fresh bytes, rejects 511, and stores the accepted value as
its low byte followed by its single high bit. This rejection loop runs before
the protected decoder. If `D` candidates are required, entropy acquisition
reads `k/8 + 2t + 2D` bytes even though the accepted buffer still stores only
`k/8 + 2 + 2t`; `E[D] = 512/511`.

The physical-M5 factorial campaign that evaluates fresh and fixed codeword and
locator regions is in `../mask-freshness-ablation-20260811`. That directory
contains the exact build flags, measured binaries, raw samples, and analysis.
All 192 final aggregate and stage comparisons remained below `|t| = 4.5`,
including every fixed/fresh combination. The experiment therefore validates
the measured final binaries for its clean/one-error contrast, but does not show
that either freshness region is individually necessary for mean-timing
stability. Fresh masks remain the production contract for per-invocation
operand decorrelation.

After the final byte-indexing revision, both complete production self-tests
were rerun successfully. They cover every error and rotation position, random
patterns through radii 14 and 21, the next weight, and rejection boundaries.
The self-test callers use the same rejection-sampled coordinate contract.
