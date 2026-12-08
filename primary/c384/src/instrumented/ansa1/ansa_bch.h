#ifndef ANSA1_BCH_H
#define ANSA1_BCH_H

#include "param.h"

#include <stddef.h>
#include <stdint.h>

#define ANSA1_BCH_N 511U
#define ANSA1_BCH_T 14U
#define ANSA1_BCH_ECC_BITS 127U
#define ANSA1_BCH_ECC_BYTES 16U
#define ANSA1_BCH_DATA_BITS 384U
#define ANSA1_BCH_DATA_BYTES 48U
#define ANSA1_BCH_CODE_BITS 511U
#define ANSA1_BCH_CODE_BYTES 64U
#define ANSA1_BCH_PAYLOAD_MAX_BYTES 48U
#define ANSA1_BCH_BLIND_BYTES (ANSA1_BCH_DATA_BYTES + 2U)

#if ANSA1_MSG_BYTES > ANSA1_BCH_PAYLOAD_MAX_BYTES
#error "Current BCH(511,384,29) backend supports at most 48 message bytes"
#endif

int ansa1_bch_init(void);
void ansa1_bch_enable_dit(void);

int ansa1_bch38429_encode(uint8_t codeword[ANSA1_BCH_CODE_BYTES],
                          const uint8_t *msg, size_t msg_bytes);

int ansa1_bch38429_decode(uint8_t *msg, size_t msg_bytes,
                          const uint8_t codeword[ANSA1_BCH_CODE_BYTES]);

int ansa1_bch38429_decode_checked(
    uint8_t *msg, size_t msg_bytes,
    const uint8_t codeword[ANSA1_BCH_CODE_BYTES]);

/*
 * Randomize decoded data and BCH coordinates during decoding. The caller must
 * supply a fresh, secret random blind for every invocation. The first
 * ANSA1_BCH_DATA_BYTES bytes are the data mask. The final two bytes must be the
 * canonical little-endian encoding of a rejection-sampled nine-bit coordinate
 * in [0, 510]; draw again when the candidate is 511. This randomizes
 * syndrome/locator values and physical error coordinates, but does not mask
 * error weight, success state, or downstream KDF processing. It is not a
 * formally masked BCH decoder.
 */
int ansa1_bch38429_decode_blinded(
    uint8_t *msg, size_t msg_bytes,
    const uint8_t codeword[ANSA1_BCH_CODE_BYTES],
    const uint8_t blind[ANSA1_BCH_BLIND_BYTES]);

int ansa1_bch38429_has_error_ct(
    const uint8_t codeword[ANSA1_BCH_CODE_BYTES]);

int ansa1_bch38529_encode(uint8_t codeword[ANSA1_BCH_CODE_BYTES],
                          const uint8_t *msg, size_t msg_bytes);

int ansa1_bch38529_decode(uint8_t *msg, size_t msg_bytes,
                          const uint8_t codeword[ANSA1_BCH_CODE_BYTES]);

int ansa1_bch38529_has_error_ct(
    const uint8_t codeword[ANSA1_BCH_CODE_BYTES]);

#endif
