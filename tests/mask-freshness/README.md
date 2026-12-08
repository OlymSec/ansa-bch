# Mask-freshness ablation

This campaign crosses fixed and fresh valid-codeword masks with fixed and fresh
round-local locator masks in the DIT-off fixed-scan affine backend. The
coordinate shift is zero in every condition. Each comparison uses balanced,
randomly ordered clean and one-error classes; mask generation is outside the
timed interval.

The physical-M5 campaign uses both C384 and C320, three independent
repetitions, and 100,000 observations per class. Runs are sequential. The mode
and code order rotates between repetitions.

The harness reads `CNTVCT_EL0`.  The archived counter-frequency records were
corrected to the 1-GHz value read directly from `CNTFRQ_EL0` on the same host;
an earlier collection script had instead recorded the unrelated 24-MHz Mach
timebase from `hw.tbfrequency`.  This metadata correction does not change any
Welch statistic or other distributional result.

`results/apple-m5` is the reported final campaign. It uses the
syndrome-masked fallback in
`../ditoff-affine-syndrome-masked-20260811`: odd syndromes are accumulated
under affine masks derived from the codeword-mask region, even-syndrome values
and masks are squared together, and both are transformed identically before
the locator recurrence. All 192 aggregate and stage comparisons remained below
`|t| = 4.5`; the global maximum was 2.644 and the largest absolute Hedges mean
effect was 0.01183. The result does not identify either freshness region as
individually necessary for the tested mean contrast.

`results/apple-m5-pre-syndrome-mask` preserves the superseded first campaign.
That binary masked locator state but accumulated unencoded syndromes. C384
syndrome-stage statistics crossed 4.5 in every freshness condition, including
fresh/fresh. Those data motivated the final syndrome encoding and are retained
as design provenance; they are not the paper's validation result.

Build and run on the AArch64 target with:

```sh
./build.sh
./run.sh
```

After transferring the results, derive the per-stage signed Welch statistics,
confidence intervals, and standardized effects with:

```sh
./analyze.py results/apple-m5
```
