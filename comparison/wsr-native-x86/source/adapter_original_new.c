#include "benchmark_adapter.h"

#include "original-new/new_method.h"

#ifndef BENCH_NEW_MODE
#error "BENCH_NEW_MODE must be 1 (core) or 2 (complete)"
#endif

#if defined(LAC128)
#define CODE_LABEL "BCH511-264-t29"
#define CODE_RADIUS 29U
#elif defined(LAC192)
#define CODE_LABEL "BCH511-392-t13"
#define CODE_RADIUS 13U
#else
#error "LAC128 or LAC192 must select a WSR parameter set"
#endif

const char *bench_code_label(void) { return CODE_LABEL; }

const char *bench_implementation_label(void) {
#if BENCH_NEW_MODE == 1
  return "table-free-core";
#elif BENCH_NEW_MODE == 2
  return "table-free-complete";
#else
#error "BENCH_NEW_MODE must be 1 or 2"
#endif
}

unsigned int bench_data_bytes(void) { return DATA_LEN; }

unsigned int bench_radius(void) { return CODE_RADIUS; }

int bench_init(void) { return 0; }

int bench_encode(uint8_t codeword[BENCH_CODE_BYTES], const uint8_t *message) {
  return new_method_encode(codeword, message);
}

int bench_decode(uint8_t *message,
                 const uint8_t codeword[BENCH_CODE_BYTES]) {
#if BENCH_NEW_MODE == 1
  return new_method_decode_core(message, codeword);
#else
  return new_method_decode_fresh(message, codeword);
#endif
}
