#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef ANSA_VARIANT
#error "ANSA_VARIANT must be 1 or 3"
#endif

#if ANSA_VARIANT == 1
#include "source-snapshot/ansa1/ansa_bch.h"
#define CODE_LABEL "C384"
#define DATA_BYTES ANSA1_BCH_DATA_BYTES
#define CODE_BYTES ANSA1_BCH_CODE_BYTES
#define CODE_BITS ANSA1_BCH_CODE_BITS
#define BLIND_BYTES ANSA1_BCH_BLIND_BYTES
#define BCH_T ANSA1_BCH_T
#define bch_init ansa1_bch_init
#define bch_encode ansa1_bch38429_encode
#define bch_decode_blinded ansa1_bch38429_decode_blinded
#elif ANSA_VARIANT == 3
#include "source-snapshot/ansa1536/ansa_bch.h"
#define CODE_LABEL "C320"
#define DATA_BYTES ANSA3_BCH_DATA_BYTES
#define CODE_BYTES ANSA3_BCH_CODE_BYTES
#define CODE_BITS ANSA3_BCH_CODE_BITS
#define BLIND_BYTES ANSA3_BCH_BLIND_BYTES
#define BCH_T ANSA3_BCH_T
#define bch_init ansa3_bch_init
#define bch_encode ansa3_bch32043_encode
#define bch_decode_blinded ansa3_bch32043_decode_blinded
#else
#error "ANSA_VARIANT must be 1 or 3"
#endif

#if defined(__GNUC__) || defined(__clang__)
#define NOINLINE __attribute__((noinline))
#define COMPILER_BARRIER() __asm__ volatile("" : : : "memory")
#else
#define NOINLINE
#define COMPILER_BARRIER() ((void)0)
#endif

/* Lackey records the two stores to this symbol. Only events between them
 * belong to the fixed-coins protected wrapper. */
volatile uint64_t trace_marker;
static volatile uint32_t result_sink;

static uint32_t xorshift32(uint32_t *state) {
  uint32_t x = *state;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  *state = x;
  return x;
}

static void flip_live_bit(uint8_t codeword[CODE_BYTES], unsigned int position) {
  codeword[position >> 3] ^= (uint8_t)(0x80U >> (position & 7U));
}

static void add_distinct_random_errors(uint8_t codeword[CODE_BYTES],
                                       unsigned int weight,
                                       uint32_t seed) {
  uint8_t used[CODE_BITS];
  unsigned int count = 0;

  memset(used, 0, sizeof(used));
  while (count < weight) {
    const unsigned int position = xorshift32(&seed) % CODE_BITS;
    if (used[position] == 0U) {
      used[position] = 1U;
      flip_live_bit(codeword, position);
      count++;
    }
  }
}

static unsigned int prepare_case(uint8_t test[CODE_BYTES],
                                 const uint8_t clean[CODE_BYTES],
                                 unsigned int case_id, char label[32]) {
  unsigned int i;
  unsigned int weight;

  memcpy(test, clean, CODE_BYTES);
  switch (case_id) {
    case 0:
      strcpy(label, "clean");
      return 0;
    case 1:
      strcpy(label, "single-0");
      flip_live_bit(test, 0U);
      return 1;
    case 2:
      strcpy(label, "single-510");
      flip_live_bit(test, CODE_BITS - 1U);
      return 1;
    case 3:
      strcpy(label, "structured-t");
      for (i = 0; i < BCH_T; i++) {
        flip_live_bit(test, (37U * i + 11U) % CODE_BITS);
      }
      return BCH_T;
    case 4:
      strcpy(label, "structured-t-plus-1");
      for (i = 0; i < BCH_T + 1U; i++) {
        flip_live_bit(test, (37U * i + 11U) % CODE_BITS);
      }
      return BCH_T + 1U;
    case 5:
      strcpy(label, "reserved-bit");
      test[CODE_BYTES - 1U] ^= 1U;
      return CODE_BITS + 1U;
    case 6:
      strcpy(label, "low-cluster-t");
      for (i = 0; i < BCH_T; i++) {
        flip_live_bit(test, i);
      }
      return BCH_T;
    case 7:
      strcpy(label, "high-cluster-t");
      for (i = 0; i < BCH_T; i++) {
        flip_live_bit(test, CODE_BITS - 1U - i);
      }
      return BCH_T;
    case 8:
      strcpy(label, "random-t");
      add_distinct_random_errors(test, BCH_T, UINT32_C(0x87654321));
      return BCH_T;
    case 9:
      strcpy(label, "random-t-plus-1");
      add_distinct_random_errors(test, BCH_T + 1U, UINT32_C(0x13579bdf));
      return BCH_T + 1U;
    default:
      weight = 1U + ((7U * case_id + 3U) % (BCH_T + 1U));
      snprintf(label, 32, "random-%u", weight);
      add_distinct_random_errors(
          test, weight,
          UINT32_C(0x9e3779b9) ^ (UINT32_C(0x85ebca6b) * case_id));
      return weight;
  }
}

static void prepare_blind(uint8_t blind[BLIND_BYTES], unsigned int coin_id) {
  static const unsigned int distances[] = {173U, 0U, CODE_BITS - 1U};
  uint32_t state = UINT32_C(0x6a09e667) ^
                   (UINT32_C(0x9e3779b9) * (coin_id + 1U));
  unsigned int i;

  for (i = 0; i < DATA_BYTES; i++) {
    blind[i] = (uint8_t)xorshift32(&state);
  }
  blind[DATA_BYTES] = (uint8_t)distances[coin_id];
  blind[DATA_BYTES + 1U] = (uint8_t)(distances[coin_id] >> 8);
}

static int all_zero(const uint8_t *buffer, size_t length) {
  uint8_t accumulator = 0;
  size_t i;

  for (i = 0; i < length; i++) {
    accumulator |= buffer[i];
  }
  return accumulator == 0U;
}

static NOINLINE int trace_decode(uint8_t output[DATA_BYTES],
                                 const uint8_t codeword[CODE_BYTES],
                                 const uint8_t blind[BLIND_BYTES]) {
  int result;

  trace_marker = UINT64_C(0x1122334455667788);
  COMPILER_BARRIER();
  result = bch_decode_blinded(output, DATA_BYTES, codeword, blind);
  COMPILER_BARRIER();
  trace_marker = UINT64_C(0x8877665544332211);
  COMPILER_BARRIER();
  result_sink ^= (uint32_t)result ^ output[0];
  return result;
}

int main(int argc, char **argv) {
  uint8_t message[DATA_BYTES];
  uint8_t clean[CODE_BYTES];
  uint8_t test[CODE_BYTES];
  uint8_t blind[BLIND_BYTES];
  uint8_t output[DATA_BYTES];
  char label[32];
  unsigned int case_id;
  unsigned int weight;
  unsigned int i;
  int result;

  unsigned int coin_id;

  if (argc != 3) {
    fprintf(stderr, "usage: %s CASE_ID COIN_ID\n", argv[0]);
    return 2;
  }
  case_id = (unsigned int)strtoul(argv[1], NULL, 10);
  coin_id = (unsigned int)strtoul(argv[2], NULL, 10);
  if (coin_id >= 3U) {
    fputs("COIN_ID must be 0, 1, or 2\n", stderr);
    return 2;
  }

  for (i = 0; i < DATA_BYTES; i++) {
    message[i] = (uint8_t)(7U + 29U * i);
  }
  prepare_blind(blind, 0U);

  if (bch_init() != 0 || bch_encode(clean, message, DATA_BYTES) != 0) {
    fputs("BCH initialization failed\n", stderr);
    return 1;
  }

  /* Resolve library calls and warm the identical decoder path before the
   * marked invocation in every process. */
  memset(output, 0, sizeof(output));
  if (bch_decode_blinded(output, DATA_BYTES, clean, blind) != 0 ||
      memcmp(output, message, DATA_BYTES) != 0) {
    fputs("BCH warm-up failed\n", stderr);
    return 1;
  }

  prepare_blind(blind, coin_id);
  weight = prepare_case(test, clean, case_id, label);
  memset(output, 0xa5, sizeof(output));
  result = trace_decode(output, test, blind);

  if (weight <= BCH_T &&
      (result != 0 || memcmp(output, message, DATA_BYTES) != 0)) {
    fprintf(stderr, "correctable case %u failed\n", case_id);
    return 1;
  }
  if (case_id == 5U && (result != -1 || !all_zero(output, DATA_BYTES))) {
    fputs("reserved-bit case was accepted or exposed output\n", stderr);
    return 1;
  }

  printf("%s,%u,%u,%s,%u,%d,%u\n", CODE_LABEL, coin_id, case_id, label,
         weight, result, (unsigned int)result_sink);
  return 0;
}
