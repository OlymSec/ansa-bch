#ifndef ANSA_WSR_MASKED_TABLE_H
#define ANSA_WSR_MASKED_TABLE_H

#include <stddef.h>
#include <stdint.h>

#define ANSA_WSR_CODE_BYTES 64U

#define ANSA_WSR_C384_DATA_BYTES 48U
#define ANSA_WSR_C384_ECC_BYTES 16U
#define ANSA_WSR_C384_T 14U

#define ANSA_WSR_C320_DATA_BYTES 40U
#define ANSA_WSR_C320_ECC_BYTES 24U
#define ANSA_WSR_C320_T 21U

int ansa_wsr_c384_encode(
    uint8_t codeword[ANSA_WSR_CODE_BYTES], const uint8_t *msg,
    size_t msg_bytes);

int ansa_wsr_c384_decode_checked(
    uint8_t *msg, size_t msg_bytes,
    const uint8_t codeword[ANSA_WSR_CODE_BYTES]);

int ansa_wsr_c320_encode(
    uint8_t codeword[ANSA_WSR_CODE_BYTES], const uint8_t *msg,
    size_t msg_bytes);

int ansa_wsr_c320_decode_checked(
    uint8_t *msg, size_t msg_bytes,
    const uint8_t codeword[ANSA_WSR_CODE_BYTES]);

#endif
