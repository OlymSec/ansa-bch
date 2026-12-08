#ifndef NEW_METHOD_H
#define NEW_METHOD_H

#include <stdint.h>

#include "wsr-full/ecc.h"

#define NEW_METHOD_BLIND_BYTES (DATA_LEN + 2U)

int new_method_encode(uint8_t codeword[CODE_LEN],
                      const uint8_t data[DATA_LEN]);

int new_method_decode_core(uint8_t out[DATA_LEN],
                           const uint8_t codeword[CODE_LEN]);

int new_method_decode_fixed(
    uint8_t out[DATA_LEN], const uint8_t codeword[CODE_LEN],
    const uint8_t blind[NEW_METHOD_BLIND_BYTES]);

int new_method_decode_fresh(uint8_t out[DATA_LEN],
                            const uint8_t codeword[CODE_LEN]);

#endif
