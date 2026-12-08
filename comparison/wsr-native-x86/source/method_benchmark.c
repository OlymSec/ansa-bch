#define _GNU_SOURCE

#include "benchmark_adapter.h"

#include <errno.h>
#include <inttypes.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef EXPECTED_CPU
#define EXPECTED_CPU 10
#endif

static volatile uint32_t benchmark_sink;

static uint64_t monotonic_nanoseconds(void) {
  struct timespec value;

  if (clock_gettime(CLOCK_MONOTONIC_RAW, &value) != 0) {
    perror("clock_gettime");
    exit(2);
  }
  return (uint64_t)value.tv_sec * UINT64_C(1000000000) +
         (uint64_t)value.tv_nsec;
}

static void require_expected_cpu(const char *where) {
  const int cpu = sched_getcpu();

  if (cpu != EXPECTED_CPU) {
    fprintf(stderr, "%s: expected CPU %d, observed CPU %d\n", where,
            EXPECTED_CPU, cpu);
    exit(2);
  }
}

static uint64_t parse_samples(const char *text) {
  char *end = NULL;
  unsigned long long value;

  errno = 0;
  value = strtoull(text, &end, 10);
  if (errno != 0 || end == text || *end != '\0' || value < 20U ||
      value > UINT64_C(10000000)) {
    fprintf(stderr, "invalid sample count: %s\n", text);
    exit(2);
  }
  return (uint64_t)value;
}

static int compare_u64(const void *left, const void *right) {
  const uint64_t a = *(const uint64_t *)left;
  const uint64_t b = *(const uint64_t *)right;

  return (a > b) - (a < b);
}

static void flip_one_error(uint8_t codeword[BENCH_CODE_BYTES]) {
  codeword[0] ^= UINT8_C(0x80);
}

static void require_correct(const char *case_name,
                            const uint8_t codeword[BENCH_CODE_BYTES],
                            const uint8_t *expected) {
  uint8_t decoded[BENCH_MAX_DATA_BYTES];
  const unsigned int length = bench_data_bytes();
  const int result = bench_decode(decoded, codeword);

  if (result != 0 || memcmp(decoded, expected, length) != 0) {
    fprintf(stderr, "%s %s correctness failure: result=%d\n",
            bench_code_label(), case_name, result);
    exit(1);
  }
}

static void warm_up(const uint8_t codeword[BENCH_CODE_BYTES]) {
  uint8_t decoded[BENCH_MAX_DATA_BYTES];
  const unsigned int length = bench_data_bytes();
  const uint64_t start = monotonic_nanoseconds();
  uint64_t operations = 0;

  do {
    const int result = bench_decode(decoded, codeword);
    if (result != 0) {
      fputs("decoder failed during warm-up\n", stderr);
      exit(1);
    }
    benchmark_sink ^=
        (uint32_t)result ^ decoded[operations % (uint64_t)length];
    operations++;
  } while (monotonic_nanoseconds() - start < UINT64_C(1000000000));
}

static void measure_case(const char *case_name,
                         const uint8_t codeword[BENCH_CODE_BYTES],
                         uint64_t count, FILE *raw) {
  uint64_t *samples = malloc((size_t)count * sizeof(*samples));
  uint8_t decoded[BENCH_MAX_DATA_BYTES];
  const unsigned int length = bench_data_bytes();
  long double sum = 0.0L;
  uint64_t i;

  if (samples == NULL) {
    fputs("sample allocation failed\n", stderr);
    exit(2);
  }

  require_expected_cpu("before warm-up");
  warm_up(codeword);
  require_expected_cpu("after warm-up");

  for (i = 0; i < count; i++) {
    const uint64_t start = monotonic_nanoseconds();
    const int result = bench_decode(decoded, codeword);
    const uint64_t finish = monotonic_nanoseconds();

    if (result != 0) {
      fprintf(stderr, "decoder failed at sample %" PRIu64 "\n", i);
      exit(1);
    }
    samples[i] = finish - start;
    sum += (long double)samples[i];
    benchmark_sink ^=
        (uint32_t)result ^ decoded[i % (uint64_t)length];
    if (raw != NULL) {
      fprintf(raw, "%s,%s,%s,%s,%" PRIu64 ",%" PRIu64 ",%d\n",
              bench_code_label(), bench_implementation_label(), case_name,
              "CLOCK_MONOTONIC_RAW", i, samples[i], sched_getcpu());
    }
  }
  require_expected_cpu("after measurement");

  qsort(samples, (size_t)count, sizeof(*samples), compare_u64);
  printf("%s,%u,%s,%s,%" PRIu64 ",%.6Lf,%" PRIu64 ",%" PRIu64
         ",%" PRIu64 ",%d,%u\n",
         bench_code_label(), bench_radius(), bench_implementation_label(),
         case_name, count, sum / (long double)count, samples[count / 20U],
         samples[count / 2U], samples[(count * 19U) / 20U], sched_getcpu(),
         (unsigned int)benchmark_sink);
  free(samples);
}

int main(int argc, char **argv) {
  const uint64_t count = argc > 1 ? parse_samples(argv[1]) : UINT64_C(5000);
  uint8_t message[BENCH_MAX_DATA_BYTES];
  uint8_t clean[BENCH_CODE_BYTES];
  uint8_t one_error[BENCH_CODE_BYTES];
  FILE *raw = NULL;
  unsigned int i;

  if (argc > 3) {
    fprintf(stderr, "usage: %s [SAMPLES [RAW.csv]]\n", argv[0]);
    return 2;
  }
  if (bench_data_bytes() == 0U ||
      bench_data_bytes() > BENCH_MAX_DATA_BYTES || bench_init() != 0) {
    fputs("invalid adapter configuration\n", stderr);
    return 1;
  }
  require_expected_cpu("startup");

  if (argc == 3) {
    raw = fopen(argv[2], "w");
    if (raw == NULL) {
      perror("raw output");
      return 2;
    }
    fputs("code,implementation,case,timer,sequence,elapsed_ns,cpu\n", raw);
  }

  for (i = 0; i < bench_data_bytes(); i++) {
    message[i] = (uint8_t)(13U + 37U * i);
  }
  if (bench_encode(clean, message) != 0) {
    fputs("encoding failed\n", stderr);
    return 1;
  }
  memcpy(one_error, clean, sizeof(one_error));
  flip_one_error(one_error);
  require_correct("clean", clean, message);
  require_correct("one-error", one_error, message);

  puts("code,radius,implementation,case,n,mean_ns,p05_ns,median_ns,p95_ns,cpu,sink");
  measure_case("clean", clean, count, raw);
  measure_case("one-error", one_error, count, raw);

  if (raw != NULL && fclose(raw) != 0) {
    perror("close raw output");
    return 2;
  }
  return 0;
}
