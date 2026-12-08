#include "bch.h"
#include "ecc.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define ACTIVE_BITS (DATA_LEN * 8U + ECC_BITS)

static uint32_t xorshift32(uint32_t *state) {
  uint32_t x = *state;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  *state = x;
  return x;
}

static unsigned int active_storage_positions(unsigned int out[ACTIVE_BITS]) {
  const unsigned int remainder = ECC_BITS & 7U;
  const unsigned int first_last_bit = remainder == 0U ? 0U : 8U - remainder;
  unsigned int count = 0;
  unsigned int byte;
  unsigned int bit;

  for (byte = 0; byte < DATA_LEN; byte++) {
    for (bit = 0; bit < 8U; bit++) {
      out[count++] = 8U * byte + bit;
    }
  }
  for (byte = 0; byte < ECC_LEN; byte++) {
    const unsigned int first = byte + 1U == ECC_LEN ? first_last_bit : 0U;
    for (bit = first; bit < 8U; bit++) {
      out[count++] = 8U * (DATA_LEN + byte) + bit;
    }
  }
  return count;
}

static void flip(uint8_t codeword[CODE_LEN], unsigned int storage_bit) {
  codeword[storage_bit >> 3] ^= (uint8_t)(1U << (storage_bit & 7U));
}

static int wsr_decode(uint8_t data[DATA_LEN], const uint8_t code[CODE_LEN]) {
  uint32_t ecc_buffer[ECC_BITS / 32 + 2];
  uint8_t received_ecc[ECCBUF_LEN];

  memcpy(data, code, DATA_LEN);
  memcpy(received_ecc, code + DATA_LEN, ECC_LEN);
  memset(received_ecc + ECC_LEN, 0, ECCBUF_LEN - ECC_LEN);
  encode_bch(ecc_buffer, data, DATA_LEN, NULL);
  prepare_ecc_buff(ecc_buffer, received_ecc);
  return decode_bch_const(data, ecc_buffer, DATA_LEN);
}

static void add_random_errors(uint8_t codeword[CODE_LEN],
                              const unsigned int positions[ACTIVE_BITS],
                              unsigned int weight, uint32_t seed) {
  uint8_t used[ACTIVE_BITS];
  unsigned int count = 0;

  memset(used, 0, sizeof(used));
  while (count < weight) {
    const unsigned int index = xorshift32(&seed) % ACTIVE_BITS;
    if (used[index] == 0U) {
      used[index] = 1U;
      flip(codeword, positions[index]);
      count++;
    }
  }
}

int main(void) {
  unsigned int positions[ACTIVE_BITS];
  uint8_t message[DATA_LEN];
  uint8_t clean[CODE_LEN];
  uint8_t test[CODE_LEN];
  uint8_t decoded[DATA_LEN];
  unsigned int message_id;
  unsigned int position;
  unsigned int weight;
  unsigned int trial;
  unsigned int tests = 0;

  if (active_storage_positions(positions) != ACTIVE_BITS) {
    return 2;
  }
  for (message_id = 0; message_id < 4U; message_id++) {
    unsigned int i;
    for (i = 0; i < DATA_LEN; i++) {
      message[i] = (uint8_t)(7U + 29U * i + 53U * message_id);
    }
    memset(clean, 0, sizeof(clean));
    if (ecc_enc(message, clean) != 0) {
      return 1;
    }
    if (wsr_decode(decoded, clean) != 0 ||
        memcmp(decoded, message, DATA_LEN) != 0) {
      fprintf(stderr, "clean failure for message %u\n", message_id);
      return 1;
    }
    tests++;

    for (position = 0; position < ACTIVE_BITS; position++) {
      memcpy(test, clean, sizeof(test));
      flip(test, positions[position]);
      if (wsr_decode(decoded, test) != 1 ||
          memcmp(decoded, message, DATA_LEN) != 0) {
        fprintf(stderr, "single-bit failure: message=%u position=%u storage=%u\n",
                message_id, position, positions[position]);
        return 1;
      }
      tests++;
    }

    for (weight = 0; weight <= MAX_ERROR; weight++) {
      for (trial = 0; trial < 16U; trial++) {
        memcpy(test, clean, sizeof(test));
        add_random_errors(test, positions, weight,
                          UINT32_C(0x9e3779b9) ^
                              (UINT32_C(0x85ebca6b) * message_id) ^
                              (UINT32_C(0xc2b2ae35) * weight) ^ trial);
        if (wsr_decode(decoded, test) != (int)weight ||
            memcmp(decoded, message, DATA_LEN) != 0) {
          fprintf(stderr,
                  "random failure: message=%u weight=%u trial=%u\n",
                  message_id, weight, trial);
          return 1;
        }
        tests++;
      }
    }
  }
  printf("active_bits=%u tests=%u result=pass\n", ACTIVE_BITS, tests);
  return 0;
}
