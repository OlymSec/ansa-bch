#include "benchmark_adapter.h"

#include "bch.h"
#include "ecc.h"

#include <string.h>

#ifndef WSR_IMPLEMENTATION_LABEL
#define WSR_IMPLEMENTATION_LABEL "wsr-native-masked-table"
#endif

#if defined(LAC128)
#define CODE_LABEL "BCH511-264-t29"
#define CODE_RADIUS 29U
#elif defined(LAC192)
#define CODE_LABEL "BCH511-392-t13"
#define CODE_RADIUS 13U
#else
#error "The native WSR source must select LAC128 or LAC192"
#endif

const char *bench_code_label(void) { return CODE_LABEL; }

const char *bench_implementation_label(void) {
  return WSR_IMPLEMENTATION_LABEL;
}

unsigned int bench_data_bytes(void) { return DATA_LEN; }

unsigned int bench_radius(void) { return CODE_RADIUS; }

int bench_init(void) { return 0; }

int bench_encode(uint8_t codeword[BENCH_CODE_BYTES], const uint8_t *message) {
  return ecc_enc((uint8_t *)message, codeword);
}

int bench_decode(uint8_t *message,
                 const uint8_t codeword[BENCH_CODE_BYTES]) {
  uint32_t ecc_buffer[ECC_BITS / 32 + 2];
  uint8_t received_ecc[ECCBUF_LEN];
  int result;

  memcpy(message, codeword, DATA_LEN);
  memcpy(received_ecc, codeword + DATA_LEN, ECC_LEN);
  memset(received_ecc + ECC_LEN, 0, ECCBUF_LEN - ECC_LEN);
  encode_bch(ecc_buffer, message, DATA_LEN, NULL);
  prepare_ecc_buff(ecc_buffer, received_ecc);
  result = decode_bch_const(message, ecc_buffer, DATA_LEN);
  return result < 0 ? -1 : 0;
}
