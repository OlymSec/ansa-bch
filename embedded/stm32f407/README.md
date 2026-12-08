# STM32F407 DWT campaign snapshot

This directory preserves the target-specific pieces used for the Cortex-M4
campaign reported in the paper:

- `timing_benchmark.c` constructs the eleven input classes, invokes the core
  and prepared/fresh wrappers, reads the DWT cycle counter at the aggregate and
  stage boundaries, and transmits CRC-protected records with acknowledgement
  and retransmission.
- `collect-timing.py` receives those records, validates their sequence and CRC,
  writes checkpoints, and derives the signed mean, dispersion, and
  distribution-sensitive statistics.
- `Makefile.snapshot` records the compiler flags, feature macros, object graph,
  flashing commands, and campaign parameters used by the original board
  project.

The snapshot is intentionally not presented as a standalone firmware image.
It requires an STM32F407 board project providing startup code, the linker
script, `hal.h`, `randombytes.h`, `timing_profile.h`, their implementations,
and a configured libopencm3 STM32F4 library. It also requires Arm GNU Toolchain
13.2.Rel1 (or a compatible `arm-none-eabi` toolchain), OpenOCD or st-flash,
and Python 3 with NumPy and pyserial on the collection host. Set
`ANSA_LITE_ROOT`, `OPENCM3DIR`, `PREFIX`, and `SERIAL` in the make invocation
instead of relying on the example project-relative defaults.

Populate `vendor/primary/c384` and `vendor/primary/c320` from the corresponding
directories at the root of this restart kit. The measured build used:

```text
-O3 -mthumb -mcpu=cortex-m4 -mfloat-abi=hard -mfpu=fpv4-sp-d16
TIMING=1 TIMING_SAMPLES=100000 TIMING_REPETITIONS=3
TIMING_CODE_MASK=1 or 2 TIMING_FRONTEND_PAD=1
```

The final campaign ran C384 and C320 on separate STM32F407 boards. Each board
produced 6.6 million accepted records: eleven classes, two protected variants,
three repetitions, and 100,000 observations per class. Collection was
sequential. The final coordinate bytes are produced by nine-bit rejection
sampling, with candidate 511 rejected, in both the prepared and hardware-RNG
paths.

Board firmware, libopencm3, and toolchain components retain their upstream
licenses and are not redistributed in this compact source kit. A new build is
a new binary and must be audited and screened on its target; the historical
STM32 result does not qualify it automatically.

