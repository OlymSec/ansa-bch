#include "bch.h"
#include "ecc.h"

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef IMPLEMENTATION_LABEL
#error "IMPLEMENTATION_LABEL is required"
#endif

#ifndef WSR_WARMUP_DIVISOR
#define WSR_WARMUP_DIVISOR 1U
#endif

static volatile uint32_t sink;

static void disable_dit(void) {
  uint64_t state;
  __asm__ volatile(".inst 0xd503405f\n\tisb\n\tmrs %0, S3_3_C4_C2_5"
                   : "=r"(state)
                   :
                   : "memory");
  if ((state & (UINT64_C(1) << 24)) != 0U) {
    fputs("failed to disable DIT\n", stderr);
    exit(2);
  }
}

static uint64_t ticks(void) {
#if defined(__aarch64__)
  uint64_t value;
  __asm__ volatile("isb\n\tmrs %0, cntvct_el0\n\tisb"
                   : "=r"(value)
                   :
                   : "memory");
  return value;
#else
#error "This matched harness currently supports AArch64 only"
#endif
}

static uint64_t tick_frequency(void) {
  uint64_t value;
  __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(value));
  return value;
}

static int compare_u64(const void *left, const void *right) {
  const uint64_t a = *(const uint64_t *)left;
  const uint64_t b = *(const uint64_t *)right;
  return (a > b) - (a < b);
}

/* The artifact's ecc_dec() injects test errors internally. This is its decode
 * path with only that benchmark-only mutation removed. */
static int wsr_decode(uint8_t data[DATA_LEN], const uint8_t code[CODE_LEN]) {
  uint32_t ecc_buffer[ECC_BITS / 32 + 2];
  uint8_t received_ecc[ECCBUF_LEN];

  memcpy(data, code, DATA_LEN);
  memcpy(received_ecc, code + DATA_LEN, ECC_LEN);
  memset(received_ecc + ECC_LEN, 0, ECCBUF_LEN - ECC_LEN);
  encode_bch(ecc_buffer, data, DATA_LEN, NULL);
  prepare_ecc_buff(ecc_buffer, received_ecc);
  return decode_bch_const(data, ecc_buffer, DATA_LEN);
}

static void flip(uint8_t code[CODE_LEN], unsigned int bit) {
  code[bit >> 3] ^= (uint8_t)(1U << (bit & 7U));
}

static void measure_case(const char *case_name, const uint8_t code[CODE_LEN],
                         uint64_t count, FILE *raw) {
  uint64_t *samples = malloc((size_t)count * sizeof(*samples));
  uint8_t decoded[DATA_LEN];
  long double sum = 0;
  uint64_t i;

  if (samples == NULL) {
    fputs("allocation failed\n", stderr);
    exit(2);
  }
  {
    const uint64_t warmup_start = ticks();
    do {
      sink ^= (uint32_t)wsr_decode(decoded, code) ^ decoded[0];
    } while (ticks() - warmup_start <
             tick_frequency() / WSR_WARMUP_DIVISOR);
  }
  for (i = 0; i < count; i++) {
    const uint64_t begin = ticks();
    const int result = wsr_decode(decoded, code);
    const uint64_t end = ticks();
    samples[i] = end - begin;
    sum += (long double)samples[i];
    sink ^= (uint32_t)result ^ decoded[0];
    if (raw != NULL) {
      fprintf(raw, "%s,%s,%" PRIu64 ",%" PRIu64 "\n",
              IMPLEMENTATION_LABEL, case_name, i, samples[i]);
    }
  }
  qsort(samples, (size_t)count, sizeof(*samples), compare_u64);
  printf("%s,%s,%" PRIu64 ",%.6Lf,%" PRIu64 ",%" PRIu64 ",%" PRIu64
         ",%" PRIu64 "\n",
         IMPLEMENTATION_LABEL, case_name, count, sum / (long double)count,
         samples[count / 20U], samples[count / 2U],
         samples[(count * 19U) / 20U], tick_frequency());
  free(samples);
}

int main(int argc, char **argv) {
  uint64_t count = 5000U;
  uint8_t message[DATA_LEN];
  uint8_t clean[CODE_LEN] = {0};
  uint8_t one_error[CODE_LEN];
  uint8_t decoded[DATA_LEN];
  FILE *raw = NULL;
  unsigned int i;

  disable_dit();
  if (argc > 3) {
    fprintf(stderr, "usage: %s [samples [raw.csv]]\n", argv[0]);
    return 2;
  }
  if (argc >= 2) {
    count = strtoull(argv[1], NULL, 10);
    if (count < 20U) {
      return 2;
    }
  }
  if (argc == 3) {
    raw = fopen(argv[2], "w");
    if (raw == NULL) {
      perror("raw output");
      return 2;
    }
    fputs("implementation,case,sequence,ticks\n", raw);
  }
  for (i = 0; i < DATA_LEN; i++) {
    message[i] = (uint8_t)(13U + 37U * i);
  }
  if (ecc_enc(message, clean) != 0) {
    return 1;
  }
  memcpy(one_error, clean, sizeof(one_error));
  flip(one_error, 0U);
  if (wsr_decode(decoded, clean) < 0 ||
      memcmp(decoded, message, DATA_LEN) != 0 ||
      wsr_decode(decoded, one_error) < 0 ||
      memcmp(decoded, message, DATA_LEN) != 0) {
    fputs("correctness check failed\n", stderr);
    return 1;
  }
  puts("implementation,case,n,mean_ticks,p05_ticks,median_ticks,p95_ticks,tick_frequency");
  measure_case("clean", clean, count, raw);
  measure_case("one-error", one_error, count, raw);
  if (raw != NULL) {
    fclose(raw);
  }
  return sink == UINT32_C(0xfeedface);
}
