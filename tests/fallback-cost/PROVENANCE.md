# Provenance

## Physical-M5 paper campaign

- Collection date: 2026-08-11 (Asia/Manila)
- Measurement host: physical Apple M5 (`kern.hv_vmm_present: 0`)
- Operating system: macOS 26.5.1
- Compiler: Apple Clang 21.0.0
- Compiler flags: `-O3 -std=c11 -Wall -Wextra -Werror -march=armv8.4-a+crypto`
- Timer: `CNTVCT_EL0`; measured `CNTFRQ_EL0`: 1,000,000,000 Hz
- Primary mode: scalar backend, PSTATE.DIT enabled and read back
- Fallback mode: fixed-scan affine backend, PSTATE.DIT cleared and read back
- Samples: 5,000 clean and 5,000 one-error observations per process
- Repetitions: three, sequential, with reversed and rotated process order

Both backends were compiled from
`../ditoff-affine-syndrome-masked-20260811/source`. The timed operation is the
randomized decoder wrapper after coin preparation. Fresh coins are prepared
immediately before each call but outside the `CNTVCT_EL0` interval. Each binary performs
clean and one-error conformance checks and 512 warm-up calls before sampling.
macOS provides no supported core-pinning interface, so the processes were
unpinned; per-run variation is retained in `physical-m5/results` and summarized
in `physical-m5/summary.csv`.

The shared source also exports a DIT-enabling API, so its implementation is
present in both binaries. The measured wrapper does not call that API; the
archived disassemblies show no call from the benchmark path. Thus, the DIT
state written and read back by the harness remains in force throughout each
process.

The archived binaries were built on the measurement host. Their complete
`otool` disassemblies, symbol tables, SHA-256 digests, compiler record, DIT
capability, OS record, and physical-host check are under `physical-m5/audit`.
Every scheduled raw observation is retained under `physical-m5/raw`.

## Earlier VM diagnostic

The `reproduction` directory compares generic and fallback binaries with DIT
disabled on the AArch64 VM. It remains as diagnostic provenance but is not the
source of Table 12 in the compact manuscript.
