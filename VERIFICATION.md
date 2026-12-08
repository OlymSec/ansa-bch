# Packaging verification status

Date: 2026-09-02

The source restart archive was extracted into fresh temporary directories on
an AArch64 Linux VM and a physical Intel i7-13700 and tested without access to
the original workspace.

Passed checks:

- source-manifest preflight;
- current scalar C384 and C320 exhaustive self-tests;
- exact-parameter WSR-style C384/C320 conformance: 1,521 codec checks;
- primary aggregate and stage timing smoke campaigns;
- uniform/high-weight broad-input timing smoke campaign;
- exact-parameter WSR/table-free comparison smoke campaign;
- WSR reference-parameter self-tests for both distributed parameter sets; and
- final PMULL/NEON affine-fallback exhaustive C384 and C320 self-tests.

On the i7-13700 with GCC 12.2, the corrected archive passed the primary C384
and C320 exhaustive self-tests and all 1,521 exact-parameter WSR conformance
checks. A sequential 2,000-sample-per-class aggregate-and-stage smoke campaign
also completed. Controlled rebuilds with and without the x86 `cc` clobber
declaration produced byte-identical C384 and C320 aggregate and stage
executables; the separate reviewer evidence records their hashes.

The source-only checks also confirmed that no generated binary, object, raw
measurement, result directory, or local identity string entered the restart
kit. ARM32 scripts were not rerun during this packaging check. A new result
must be collected on its intended target. ARM32 qualification begins with
`make check` and an optimized binary audit as described in
`RESTART-CHECKLIST.md`.
