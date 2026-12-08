#include "new_method.h"
#include "wsr-full/bch.h"
#include "wsr-full/ecc.h"

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__x86_64__) || defined(__i386__)
#include <x86intrin.h>
#endif

#define ACTIVE_BITS (8U * DATA_LEN + ECC_BITS)

static volatile uint32_t sink;

static void enable_dit(void) {
#if defined(__aarch64__) && defined(__APPLE__)
  uint64_t state;
  __asm__ volatile(".inst 0xd503415f\n\tisb\n\tmrs %0, DIT"
                   : "=r"(state)
                   :
                   : "memory");
  if ((state & (UINT64_C(1) << 24)) == 0U) {
    fputs("failed to enable DIT\n", stderr);
    exit(2);
  }
#endif
}

static uint64_t ticks(void) {
#if defined(__aarch64__)
  uint64_t value;
  __asm__ volatile("isb\n\tmrs %0, cntvct_el0\n\tisb"
                   : "=r"(value)
                   :
                   : "memory");
  return value;
#elif defined(__x86_64__) || defined(__i386__)
  _mm_lfence();
  {
    const uint64_t value = __rdtsc();
    _mm_lfence();
    return value;
  }
#else
#error "unsupported benchmark architecture"
#endif
}

static uint64_t tick_frequency(void) {
#if defined(__aarch64__)
  uint64_t value;
  __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(value));
  return value;
#else
  return 0;
#endif
}

static int compare_u64(const void *left, const void *right) {
  const uint64_t a = *(const uint64_t *)left;
  const uint64_t b = *(const uint64_t *)right;
  return (a > b) - (a < b);
}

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

static void flip_active_bit(uint8_t code[CODE_LEN], unsigned int position) {
  code[position >> 3] ^=
      (uint8_t)(1U << (7U - (position & 7U)));
}

static void set_distance(uint8_t blind[NEW_METHOD_BLIND_BYTES],
                         unsigned int distance) {
  blind[DATA_LEN] = (uint8_t)distance;
  blind[DATA_LEN + 1U] = (uint8_t)(distance >> 8);
}

static int self_test(void) {
  uint8_t message[DATA_LEN];
  uint8_t clean[CODE_LEN] = {0};
  uint8_t fixed_encoded[CODE_LEN] = {0};
  uint8_t damaged[CODE_LEN];
  uint8_t decoded[DATA_LEN];
  uint8_t blind[NEW_METHOD_BLIND_BYTES];
  unsigned int i;

  for (i = 0; i < DATA_LEN; i++) {
    message[i] = (uint8_t)(13U + 37U * i);
    blind[i] = (uint8_t)(91U + 53U * i);
  }
  if (ecc_enc(message, clean) != 0) {
    return -1;
  }
  if (new_method_encode(fixed_encoded, message) != 0 ||
      memcmp(fixed_encoded, clean, CODE_LEN) != 0) {
    fputs("fixed-address encoder equivalence self-test failed\n", stderr);
    return -1;
  }
  if (new_method_decode_core(decoded, clean) != 0 ||
      memcmp(decoded, message, DATA_LEN) != 0) {
    fputs("deterministic-core clean self-test failed\n", stderr);
    return -1;
  }
  for (i = 0; i < 511U; i++) {
    set_distance(blind, i);
    memcpy(damaged, clean, sizeof(damaged));
    flip_active_bit(damaged, (17U * i + 3U) % ACTIVE_BITS);
    if (new_method_decode_fixed(decoded, damaged, blind) != 0 ||
        memcmp(decoded, message, DATA_LEN) != 0) {
      fprintf(stderr, "rotation self-test failed at distance %u\n", i);
      return -1;
    }
    if (new_method_decode_core(decoded, damaged) != 0 ||
        memcmp(decoded, message, DATA_LEN) != 0) {
      fprintf(stderr, "deterministic-core position failure at bit %u\n", i);
      return -1;
    }
  }
  set_distance(blind, 173U);
  for (i = 0; i < ACTIVE_BITS; i++) {
    memcpy(damaged, clean, sizeof(damaged));
    flip_active_bit(damaged, i);
    if (new_method_decode_fixed(decoded, damaged, blind) != 0 ||
        memcmp(decoded, message, DATA_LEN) != 0) {
      fprintf(stderr, "position self-test failed at bit %u\n", i);
      return -1;
    }
    if (new_method_decode_core(decoded, damaged) != 0 ||
        memcmp(decoded, message, DATA_LEN) != 0) {
      fprintf(stderr, "deterministic-core position failure at bit %u\n", i);
      return -1;
    }
  }
  for (i = 0; i <= MAX_ERROR; i++) {
    unsigned int j;

    memcpy(damaged, clean, sizeof(damaged));
    for (j = 0; j < i; j++) {
      flip_active_bit(damaged, (31U * j + 7U * i + 11U) % ACTIVE_BITS);
    }
    set_distance(blind, (43U * i + 19U) % 511U);
    if (new_method_decode_fixed(decoded, damaged, blind) != 0 ||
        memcmp(decoded, message, DATA_LEN) != 0) {
      fprintf(stderr, "weight self-test failed at weight %u\n", i);
      return -1;
    }
    if (new_method_decode_core(decoded, damaged) != 0 ||
        memcmp(decoded, message, DATA_LEN) != 0) {
      fprintf(stderr, "deterministic-core weight failure at weight %u\n", i);
      return -1;
    }
  }
  memcpy(damaged, clean, sizeof(damaged));
  damaged[CODE_LEN - 1U] ^= 1U;
  if (new_method_decode_fixed(decoded, damaged, blind) == 0) {
    fputs("unused-bit rejection self-test failed\n", stderr);
    return -1;
  }
  if (new_method_decode_core(decoded, damaged) == 0) {
    fputs("deterministic-core unused-bit rejection failed\n", stderr);
    return -1;
  }
  if (new_method_decode_fresh(decoded, clean) != 0 ||
      memcmp(decoded, message, DATA_LEN) != 0) {
    fputs("fresh-randomness self-test failed\n", stderr);
    return -1;
  }
  puts("self-test: ok");
  return 0;
}

enum method {
  METHOD_WSR,
  METHOD_NEW_FIXED,
  METHOD_NEW_FRESH
};

static int decode(enum method method, uint8_t out[DATA_LEN],
                  const uint8_t code[CODE_LEN],
                  const uint8_t blind[NEW_METHOD_BLIND_BYTES]) {
  if (method == METHOD_WSR) {
    return wsr_decode(out, code);
  }
  if (method == METHOD_NEW_FIXED) {
    return new_method_decode_fixed(out, code, blind);
  }
  return new_method_decode_fresh(out, code);
}

static void measure_case(const char *implementation, enum method method,
                         const char *case_name, const uint8_t code[CODE_LEN],
                         const uint8_t blind[NEW_METHOD_BLIND_BYTES],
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
    const uint64_t frequency = tick_frequency();
    const uint64_t duration =
        frequency == 0U ? UINT64_C(2000000000) : frequency;
    const uint64_t warmup_start = ticks();
    do {
      sink ^= (uint32_t)decode(method, decoded, code, blind) ^ decoded[0];
    } while (ticks() - warmup_start < duration);
  }
  for (i = 0; i < count; i++) {
    const uint64_t begin = ticks();
    const int result = decode(method, decoded, code, blind);
    const uint64_t end = ticks();
    samples[i] = end - begin;
    sum += (long double)samples[i];
    sink ^= (uint32_t)result ^ decoded[0];
    if (raw != NULL) {
      fprintf(raw, "%s,%s,%" PRIu64 ",%" PRIu64 "\n",
              implementation, case_name, i, samples[i]);
    }
  }
  qsort(samples, (size_t)count, sizeof(*samples), compare_u64);
  printf("%s,%s,%" PRIu64 ",%.6Lf,%" PRIu64 ",%" PRIu64 ",%" PRIu64
         ",%" PRIu64 "\n",
         implementation, case_name, count, sum / (long double)count,
         samples[count / 20U], samples[count / 2U],
         samples[(count * 19U) / 20U], tick_frequency());
  free(samples);
}

int main(int argc, char **argv) {
  uint64_t count = 5000U;
  uint8_t message[DATA_LEN];
  uint8_t clean[CODE_LEN] = {0};
  uint8_t one_error[CODE_LEN];
  uint8_t blind[NEW_METHOD_BLIND_BYTES];
  FILE *raw = NULL;
  unsigned int i;

  enable_dit();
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
  if (self_test() != 0) {
    return 1;
  }
  for (i = 0; i < DATA_LEN; i++) {
    message[i] = (uint8_t)(13U + 37U * i);
    blind[i] = (uint8_t)(91U + 53U * i);
  }
  set_distance(blind, 173U);
  if (ecc_enc(message, clean) != 0) {
    return 1;
  }
  memcpy(one_error, clean, sizeof(one_error));
  flip_active_bit(one_error, 0U);

  puts("implementation,case,n,mean_ticks,p05_ticks,median_ticks,p95_ticks,tick_frequency");
  measure_case("WSR-full-scan", METHOD_WSR, "clean", clean, blind, count,
               raw);
  measure_case("WSR-full-scan", METHOD_WSR, "one-error", one_error, blind,
               count, raw);
  measure_case("new-syndrome-fixed", METHOD_NEW_FIXED, "clean", clean, blind,
               count, raw);
  measure_case("new-syndrome-fixed", METHOD_NEW_FIXED, "one-error", one_error,
               blind, count, raw);
  measure_case("new-syndrome-fresh", METHOD_NEW_FRESH, "clean", clean, blind,
               count, raw);
  measure_case("new-syndrome-fresh", METHOD_NEW_FRESH, "one-error", one_error,
               blind, count, raw);
  if (raw != NULL) {
    fclose(raw);
  }
  return sink == UINT32_C(0xfeedface);
}
