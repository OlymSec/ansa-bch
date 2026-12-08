# Experiment restart checklist

Use this checklist when moving the source kit to a new ARM32 or x86-64 target.

1. Verify `SOURCE-MANIFEST.sha256` and run `./scripts/preflight.sh`.
2. Record the processor, operating system, compiler, flags, and whether the
   host is physical or virtual.
3. Run `make check`. Do not benchmark a build that fails either primary or
   WSR-style conformance.
4. Run a small sequential boundary campaign with `SAMPLES=2000 RUNS=1`.
5. Inspect optimized decoder binaries for received-word-driven branches and
   addresses. Source regularity alone is insufficient because a compiler can
   synthesize branches from ordinary C masks.
6. Run the full boundary campaign with three independent repetitions on a
   quiet, fixed target configuration.
7. Run the broad-input campaign for uniform words and weights near one
   quarter, one half, and three quarters of the code length.
8. Run the exact-parameter WSR comparison using the same compiler, flags,
   pinning, and thermal policy.
9. On x86-64, run the four-parameter and WSR-native campaigns when those paper
   comparisons are required. Do not substitute VM results for a claimed
   physical-host result.
10. Archive complete timestamped result directories, including raw CSVs,
    environment records, source hashes, and binary hashes.

For ARM32, use the scalar backend. A possible native starting point is:

```sh
ARCH_CFLAGS='-mcpu=cortex-a7 -mfpu=neon-vfpv4' make check
```

Choose flags for the actual board; this example is not universal. A successful
cross-build does not replace native execution. Transfer the complete kit and
rerun `make check` on the target.

For STM32F407 bare metal, use `embedded/stm32f407/` rather than the hosted
`clock_gettime` harness. Its README identifies the required board-support,
libopencm3, toolchain, and collection dependencies and records the exact DWT
campaign configuration.

For x86-64, a typical native start is:

```sh
ARCH_CFLAGS='-march=native' make check
SAMPLES=100000 RUNS=3 PIN_CPU=2 ./scripts/run-primary-timing.sh
```

Never run the primary, broad-input, WSR, or KEM benchmarks concurrently.
