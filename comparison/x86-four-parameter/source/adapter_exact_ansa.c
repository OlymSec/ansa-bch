#include "benchmark_adapter.h"
#include "exact-ansa/ansa_wsr_masked_table.h"

#include <stdint.h>
#include <string.h>
#include <unistd.h>

#ifndef BENCH_EXACT_CODE
#error "BENCH_EXACT_CODE must be 384 or 320"
#endif

#ifndef BENCH_EXACT_MODE
#error "BENCH_EXACT_MODE must be 0 (WSR), 1 (core), 2 (complete), or 3 (fast)"
#endif

#if BENCH_EXACT_CODE == 384
#include "exact-ansa/reference/ansa1/ansa_bch.h"
#define CODE_LABEL "BCH511-384-t14"
#define CODE_RADIUS 14U
#define DATA_BYTES ANSA1_BCH_DATA_BYTES
#define BLIND_BYTES ANSA1_BCH_BLIND_BYTES
#define CODE_BITS ANSA1_BCH_CODE_BITS
#define reference_init ansa1_bch_init
#define reference_encode ansa1_bch38429_encode
#define reference_decode ansa1_bch38429_decode_checked
#define reference_decode_blinded ansa1_bch38429_decode_blinded
#define wsr_decode ansa_wsr_c384_decode_checked
#elif BENCH_EXACT_CODE == 320
#include "exact-ansa/reference/ansa1536/ansa_bch.h"
#define CODE_LABEL "BCH511-320-t21"
#define CODE_RADIUS 21U
#define DATA_BYTES ANSA3_BCH_DATA_BYTES
#define BLIND_BYTES ANSA3_BCH_BLIND_BYTES
#define CODE_BITS ANSA3_BCH_CODE_BITS
#define reference_init ansa3_bch_init
#define reference_encode ansa3_bch32043_encode
#define reference_decode ansa3_bch32043_decode_checked
#define reference_decode_blinded ansa3_bch32043_decode_blinded
#define wsr_decode ansa_wsr_c320_decode_checked
#else
#error "BENCH_EXACT_CODE must be 384 or 320"
#endif

#if BENCH_EXACT_MODE == 2
static void secure_clean(void *pointer, size_t length) {
  typedef void *(*memset_function)(void *, int, size_t);
  static memset_function volatile clean = memset;

  clean(pointer, 0, length);
}

static int sample_blind(uint8_t blind[BLIND_BYTES]) {
  uint32_t distance;

  if (getentropy(blind, BLIND_BYTES) != 0) {
    return -1;
  }
  for (;;) {
    distance = ((uint32_t)blind[DATA_BYTES] |
                ((uint32_t)blind[DATA_BYTES + 1U] << 8)) &
               UINT32_C(0x1ff);
    if (distance < CODE_BITS) {
      blind[DATA_BYTES] = (uint8_t)distance;
      blind[DATA_BYTES + 1U] = (uint8_t)(distance >> 8);
      return 0;
    }
    if (getentropy(blind + DATA_BYTES, 2U) != 0) {
      return -1;
    }
  }
}
#endif

const char *bench_code_label(void) { return CODE_LABEL; }

const char *bench_implementation_label(void) {
#if BENCH_EXACT_MODE == 0
  return "wsr-masked-table";
#elif BENCH_EXACT_MODE == 1
  return "table-free-core";
#elif BENCH_EXACT_MODE == 2
  return "table-free-complete";
#elif BENCH_EXACT_MODE == 3
  return "leaky-clean-fast-path";
#else
#error "BENCH_EXACT_MODE must be 0, 1, 2, or 3"
#endif
}

unsigned int bench_data_bytes(void) { return DATA_BYTES; }

unsigned int bench_radius(void) { return CODE_RADIUS; }

int bench_init(void) { return reference_init(); }

int bench_encode(uint8_t codeword[BENCH_CODE_BYTES], const uint8_t *message) {
  return reference_encode(codeword, message, DATA_BYTES);
}

int bench_decode(uint8_t *message,
                 const uint8_t codeword[BENCH_CODE_BYTES]) {
#if BENCH_EXACT_MODE == 0
  return wsr_decode(message, DATA_BYTES, codeword);
#elif BENCH_EXACT_MODE == 1 || BENCH_EXACT_MODE == 3
  return reference_decode(message, DATA_BYTES, codeword);
#else
  uint8_t blind[BLIND_BYTES];
  int result;

  if (sample_blind(blind) != 0) {
    return -1;
  }
  result = reference_decode_blinded(message, DATA_BYTES, codeword, blind);
  secure_clean(blind, sizeof(blind));
  return result;
#endif
}
