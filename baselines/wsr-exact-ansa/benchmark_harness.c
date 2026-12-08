#define _POSIX_C_SOURCE 200809L

#include "ansa_wsr_masked_table.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef int (*encode_function)(uint8_t *, const uint8_t *, size_t);
typedef int (*decode_function)(uint8_t *, size_t, const uint8_t *);

int ansa1_bch38429_encode(uint8_t codeword[64], const uint8_t *msg,
                          size_t msg_bytes);
int ansa1_bch38429_decode_checked(uint8_t *msg, size_t msg_bytes,
                                  const uint8_t codeword[64]);
int ansa3_bch32043_encode(uint8_t codeword[64], const uint8_t *msg,
                          size_t msg_bytes);
int ansa3_bch32043_decode_checked(uint8_t *msg, size_t msg_bytes,
                                  const uint8_t codeword[64]);

struct method {
  const char *code;
  const char *implementation;
  unsigned int data_bytes;
  encode_function encode;
  decode_function decode;
};

static volatile uint32_t benchmark_sink;

static int current_dit(void) {
#if defined(__aarch64__)
  uint64_t value;
  __asm__ volatile("mrs %0, S3_3_C4_C2_5" : "=r"(value));
  return (int)((value >> 24) & 1U);
#else
  return -1;
#endif
}

static uint64_t monotonic_nanoseconds(void) {
  struct timespec value;

#ifdef CLOCK_MONOTONIC_RAW
  if (clock_gettime(CLOCK_MONOTONIC_RAW, &value) != 0) {
#else
  if (clock_gettime(CLOCK_MONOTONIC, &value) != 0) {
#endif
    perror("clock_gettime");
    exit(1);
  }
  return (uint64_t)value.tv_sec * UINT64_C(1000000000) +
         (uint64_t)value.tv_nsec;
}

static unsigned int parse_repetitions(const char *text) {
  char *end = NULL;
  unsigned long value;

  errno = 0;
  value = strtoul(text, &end, 10);
  if (errno != 0 || end == text || *end != '\0' || value == 0UL ||
      value > 100000000UL) {
    fprintf(stderr, "invalid repetition count: %s\n", text);
    exit(2);
  }
  return (unsigned int)value;
}

static void flip_coordinate(uint8_t codeword[64], unsigned int coordinate) {
  codeword[coordinate >> 3] ^=
      (uint8_t)(1U << (7U - (coordinate & 7U)));
}

static void benchmark_case(const struct method *method,
                           const uint8_t codeword[64], const char *case_name,
                           unsigned int repetitions, unsigned int trial) {
  uint8_t output[48];
  uint64_t start;
  uint64_t finish;
  unsigned int i;

  for (i = 0; i < 8U; i++) {
    const int result =
        method->decode(output, method->data_bytes, codeword);
    benchmark_sink ^= (uint32_t)result ^ output[i % method->data_bytes];
  }

  start = monotonic_nanoseconds();
  for (i = 0; i < repetitions; i++) {
    const int result =
        method->decode(output, method->data_bytes, codeword);
    benchmark_sink ^= (uint32_t)result ^ output[i % method->data_bytes];
  }
  finish = monotonic_nanoseconds();

  printf("%s,%s,%s,%d,%u,%u,%llu,%.3f,%u\n", method->code,
         method->implementation, case_name, current_dit(), trial, repetitions,
         (unsigned long long)(finish - start),
         (double)(finish - start) / (double)repetitions,
         (unsigned int)benchmark_sink);
}

int main(int argc, char **argv) {
  const struct method methods[] = {
      {"C384", "table-free-archived", ANSA_WSR_C384_DATA_BYTES,
       ansa1_bch38429_encode, ansa1_bch38429_decode_checked},
      {"C384", "wsr-style-masked-table", ANSA_WSR_C384_DATA_BYTES,
       ansa_wsr_c384_encode, ansa_wsr_c384_decode_checked},
      {"C320", "table-free-archived", ANSA_WSR_C320_DATA_BYTES,
       ansa3_bch32043_encode, ansa3_bch32043_decode_checked},
      {"C320", "wsr-style-masked-table", ANSA_WSR_C320_DATA_BYTES,
       ansa_wsr_c320_encode, ansa_wsr_c320_decode_checked}};
  const unsigned int repetitions =
      argc > 1 ? parse_repetitions(argv[1]) : 200U;
  const unsigned int trials =
      argc > 2 ? parse_repetitions(argv[2]) : 3U;
  uint8_t message[48];
  uint8_t clean[64];
  uint8_t one_error[64];
  unsigned int method_index;
  unsigned int trial;

  if (argc > 3) {
    fprintf(stderr, "usage: %s [REPETITIONS [TRIALS]]\n", argv[0]);
    return 2;
  }

  printf("code,implementation,case,dit,trial,repetitions,total_ns,mean_ns,sink\n");
  for (trial = 0; trial < trials; trial++) {
    for (method_index = 0;
         method_index < sizeof(methods) / sizeof(methods[0]);
         method_index++) {
      const struct method *method = &methods[method_index];
      unsigned int i;

      for (i = 0; i < method->data_bytes; i++) {
        message[i] = (uint8_t)(7U + 29U * i + 53U * trial);
      }
      if (method->encode(clean, message, method->data_bytes) != 0) {
        fprintf(stderr, "%s %s encoding failed\n", method->code,
                method->implementation);
        return 1;
      }
      memcpy(one_error, clean, sizeof(one_error));
      flip_coordinate(one_error, 173U);
      benchmark_case(method, clean, "clean", repetitions, trial);
      benchmark_case(method, one_error, "one-error", repetitions, trial);
    }
  }
  return 0;
}
