#ifndef ANSA3_BCH_H
#define ANSA3_BCH_H

#include "param.h"

#include <stddef.h>
#include <stdint.h>

#define ANSA3_BCH_N 511U
#define ANSA3_BCH_T 21U
#define ANSA3_BCH_ECC_BITS 191U
#define ANSA3_BCH_ECC_BYTES 24U
#define ANSA3_BCH_DATA_BITS 320U
#define ANSA3_BCH_DATA_BYTES 40U
#define ANSA3_BCH_CODE_BITS 511U
#define ANSA3_BCH_CODE_BYTES 64U
#define ANSA3_BCH_PAYLOAD_MAX_BYTES 40U
#define ANSA3_BCH_COORDINATE_BLIND_BYTES 2U
#define ANSA3_BCH_LOCATOR_MASK_BYTES (2U * ANSA3_BCH_T)
#define ANSA3_BCH_LOCATOR_MASK_OFFSET                                      \
  (ANSA3_BCH_DATA_BYTES + ANSA3_BCH_COORDINATE_BLIND_BYTES)
#define ANSA3_BCH_BLIND_BYTES                                               \
  (ANSA3_BCH_LOCATOR_MASK_OFFSET + ANSA3_BCH_LOCATOR_MASK_BYTES)

#if ANSA3_MSG_BYTES > ANSA3_BCH_PAYLOAD_MAX_BYTES
#error "Current BCH(511,320,43) backend supports at most 40 message bytes"
#endif

int ansa3_bch_init(void);
void ansa3_bch_enable_dit(void);

int ansa3_bch32043_encode(uint8_t codeword[ANSA3_BCH_CODE_BYTES],
                          const uint8_t *msg, size_t msg_bytes);

int ansa3_bch32043_decode(uint8_t *msg, size_t msg_bytes,
                          const uint8_t codeword[ANSA3_BCH_CODE_BYTES]);

int ansa3_bch32043_decode_checked(
    uint8_t *msg, size_t msg_bytes,
    const uint8_t codeword[ANSA3_BCH_CODE_BYTES]);

/*
 * Randomize decoded data and BCH coordinates during decoding. The caller must
 * supply a fresh, secret random blind for every invocation. The first data
 * bytes mask the codeword. The next two bytes must canonically encode an
 * accepted nine-bit coordinate value in [0, 510]: sample nine bits, reject
 * 511, then store the low byte and single high bit. Rejection sampling occurs
 * before this call. The final locator-mask bytes independently remask the
 * error-locator state. Set the coordinate bytes to zero to disable only
 * coordinate randomization. This is not a formally masked BCH decoder and
 * does not mask error weight, success state, or downstream KDF processing.
 */
int ansa3_bch32043_decode_blinded(
    uint8_t *msg, size_t msg_bytes,
    const uint8_t codeword[ANSA3_BCH_CODE_BYTES],
    const uint8_t blind[ANSA3_BCH_BLIND_BYTES]);

int ansa3_bch32043_has_error_ct(
    const uint8_t codeword[ANSA3_BCH_CODE_BYTES]);

/* Compatibility aliases for older local callers. */
int ansa3_bch38429_encode(uint8_t codeword[ANSA3_BCH_CODE_BYTES],
                          const uint8_t *msg, size_t msg_bytes);

int ansa3_bch38429_decode(uint8_t *msg, size_t msg_bytes,
                          const uint8_t codeword[ANSA3_BCH_CODE_BYTES]);

int ansa3_bch38429_decode_checked(
    uint8_t *msg, size_t msg_bytes,
    const uint8_t codeword[ANSA3_BCH_CODE_BYTES]);

int ansa3_bch38429_has_error_ct(
    const uint8_t codeword[ANSA3_BCH_CODE_BYTES]);

int ansa3_bch38529_encode(uint8_t codeword[ANSA3_BCH_CODE_BYTES],
                          const uint8_t *msg, size_t msg_bytes);

int ansa3_bch38529_decode(uint8_t *msg, size_t msg_bytes,
                          const uint8_t codeword[ANSA3_BCH_CODE_BYTES]);

int ansa3_bch38529_has_error_ct(
    const uint8_t codeword[ANSA3_BCH_CODE_BYTES]);

#endif
