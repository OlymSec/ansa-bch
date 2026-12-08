#include "ansa_bch.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

static uint32_t rng_state = 0x12345678U;

static uint32_t xorshift32(void) {
  uint32_t x = rng_state;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  rng_state = x;
  return x;
}

static void flip_live_bit(uint8_t cw[ANSA1_BCH_CODE_BYTES], unsigned int pos) {
  cw[pos >> 3] ^= (uint8_t)(0x80U >> (pos & 7U));
}

static int decode_matches(const uint8_t cw[ANSA1_BCH_CODE_BYTES],
                          const uint8_t msg[ANSA1_BCH_DATA_BYTES]) {
  uint8_t out[ANSA1_BCH_DATA_BYTES];

  memset(out, 0xa5, sizeof(out));
  if (ansa1_bch38429_decode_checked(out, ANSA1_BCH_DATA_BYTES, cw) != 0) {
    return 0;
  }
  return memcmp(out, msg, ANSA1_BCH_DATA_BYTES) == 0;
}

static int decode_blinded_matches(
    const uint8_t cw[ANSA1_BCH_CODE_BYTES],
    const uint8_t msg[ANSA1_BCH_DATA_BYTES],
    const uint8_t blind[ANSA1_BCH_BLIND_BYTES]) {
  uint8_t out[ANSA1_BCH_DATA_BYTES];

  memset(out, 0xa5, sizeof(out));
  if (ansa1_bch38429_decode_blinded(out, sizeof(out), cw, blind) != 0) {
    return 0;
  }
  return memcmp(out, msg, sizeof(out)) == 0;
}

static int is_all_zero(const uint8_t *buf, size_t len) {
  uint8_t acc = 0;
  size_t i;

  for (i = 0; i < len; i++) {
    acc |= buf[i];
  }
  return acc == 0;
}

int main(void) {
  uint8_t msg[ANSA1_BCH_DATA_BYTES];
  uint8_t cw[ANSA1_BCH_CODE_BYTES];
  uint8_t test[ANSA1_BCH_CODE_BYTES];
  uint8_t blind[ANSA1_BCH_BLIND_BYTES];
  uint8_t plain_out[ANSA1_BCH_DATA_BYTES];
  uint8_t blind_out[ANSA1_BCH_DATA_BYTES];
  unsigned int trial;
  unsigned int pos;

  if (ansa1_bch_init() != 0) {
    fprintf(stderr, "bch init failed\n");
    return 1;
  }

  for (trial = 0; trial < 256U; trial++) {
    unsigned int i;
    uint32_t distance;
    for (i = 0; i < sizeof(msg); i++) {
      msg[i] = (uint8_t)xorshift32();
    }
    for (i = 0; i < ANSA1_BCH_DATA_BYTES; i++) {
      blind[i] = (uint8_t)xorshift32();
    }
    do {
      distance = xorshift32() & 0x1ffU;
    } while (distance >= ANSA1_BCH_CODE_BITS);
    blind[ANSA1_BCH_DATA_BYTES] = (uint8_t)distance;
    blind[ANSA1_BCH_DATA_BYTES + 1U] = (uint8_t)(distance >> 8);

    if (ansa1_bch38429_encode(cw, msg, sizeof(msg)) != 0) {
      fprintf(stderr, "encode failed at trial %u\n", trial);
      return 1;
    }
    if ((cw[ANSA1_BCH_CODE_BYTES - 1U] & 1U) != 0U) {
      fprintf(stderr, "pad bit set at trial %u\n", trial);
      return 1;
    }
    if (ansa1_bch38429_has_error_ct(cw) != 0) {
      fprintf(stderr, "clean error check failed at trial %u\n", trial);
      return 1;
    }
    if (!decode_matches(cw, msg)) {
      fprintf(stderr, "clean decode failed at trial %u\n", trial);
      return 1;
    }
    if (!decode_blinded_matches(cw, msg, blind)) {
      fprintf(stderr, "clean blinded decode failed at trial %u\n", trial);
      return 1;
    }

    if (trial == 0U) {
      for (pos = 0; pos < ANSA1_BCH_CODE_BITS; pos++) {
        blind[ANSA1_BCH_DATA_BYTES] = (uint8_t)pos;
        blind[ANSA1_BCH_DATA_BYTES + 1U] = (uint8_t)(pos >> 8);
        memcpy(test, cw, sizeof(test));
        flip_live_bit(test, (pos * 73U + 19U) % ANSA1_BCH_CODE_BITS);
        if (!decode_blinded_matches(test, msg, blind)) {
          fprintf(stderr, "blinded rotation failed at distance %u\n", pos);
          return 1;
        }
      }
    }

    for (pos = 0; pos < ANSA1_BCH_CODE_BITS; pos++) {
      memcpy(test, cw, sizeof(test));
      flip_live_bit(test, pos);
      if (ansa1_bch38429_has_error_ct(test) != 1) {
        fprintf(stderr, "single-bit error check failed at trial %u pos %u\n",
                trial, pos);
        return 1;
      }
      if (!decode_matches(test, msg)) {
        fprintf(stderr, "single-bit correction failed at trial %u pos %u\n",
                trial, pos);
        return 1;
      }
      if (!decode_blinded_matches(test, msg, blind)) {
        fprintf(stderr,
                "single-bit blinded correction failed at trial %u pos %u\n",
                trial, pos);
        return 1;
      }
    }

    for (i = 0; i < 128U; i++) {
      uint8_t used[ANSA1_BCH_CODE_BITS] = {0};
      unsigned int weight = 1U + (xorshift32() % ANSA1_BCH_T);
      unsigned int j;

      memcpy(test, cw, sizeof(test));
      for (j = 0; j < weight; j++) {
        unsigned int p;
        do {
          p = xorshift32() % ANSA1_BCH_CODE_BITS;
        } while (used[p] != 0U);
        used[p] = 1U;
        flip_live_bit(test, p);
      }
      if (ansa1_bch38429_has_error_ct(test) != 1) {
        fprintf(stderr, "random error check failed at trial %u weight %u\n",
                trial, weight);
        return 1;
      }
      if (!decode_matches(test, msg)) {
        fprintf(stderr, "random correction failed at trial %u weight %u\n",
                trial, weight);
        return 1;
      }
      if (!decode_blinded_matches(test, msg, blind)) {
        fprintf(stderr,
                "random blinded correction failed at trial %u weight %u\n",
                trial, weight);
        return 1;
      }
    }

    memcpy(test, cw, sizeof(test));
    test[ANSA1_BCH_CODE_BYTES - 1U] ^= 1U;
    if (ansa1_bch38429_has_error_ct(test) != 1) {
      fprintf(stderr, "pad-bit error check failed at trial %u\n", trial);
      return 1;
    }
    if (decode_matches(test, msg)) {
      fprintf(stderr, "pad-bit decode accepted at trial %u\n", trial);
      return 1;
    }
    memset(blind_out, 0xa5, sizeof(blind_out));
    if (ansa1_bch38429_decode_blinded(blind_out, sizeof(blind_out), test,
                                     blind) != -1 ||
        !is_all_zero(blind_out, sizeof(blind_out))) {
      fprintf(stderr, "blinded pad-bit decode accepted or exposed output at trial %u\n",
              trial);
      return 1;
    }

    if (trial < 32U) {
      unsigned int i;
      uint8_t used[ANSA1_BCH_CODE_BITS] = {0};

      memcpy(test, cw, sizeof(test));
      for (i = 0; i < ANSA1_BCH_T + 1U; i++) {
        unsigned int p;
        do {
          p = xorshift32() % ANSA1_BCH_CODE_BITS;
        } while (used[p] != 0U);
        used[p] = 1U;
        flip_live_bit(test, p);
      }
      memset(plain_out, 0xa5, sizeof(plain_out));
      memset(blind_out, 0xa5, sizeof(blind_out));
      {
        const int plain_ret = ansa1_bch38429_decode_checked(
            plain_out, sizeof(plain_out), test);
        const int blind_ret = ansa1_bch38429_decode_blinded(
            blind_out, sizeof(blind_out), test, blind);

        if (plain_ret != blind_ret ||
            (plain_ret == 0 &&
             memcmp(plain_out, blind_out, sizeof(plain_out)) != 0) ||
            (blind_ret != 0 && !is_all_zero(blind_out, sizeof(blind_out)))) {
          fprintf(stderr, "weight-15 blinded/plain mismatch at trial %u\n",
                  trial);
          return 1;
        }
      }
    }
  }

  {
    uint8_t short_msg[32];
    uint8_t padded_msg[ANSA1_BCH_DATA_BYTES] = {0};
    uint8_t short_cw[ANSA1_BCH_CODE_BYTES];
    unsigned int i;
    uint32_t distance;

    for (i = 0; i < sizeof(short_msg); i++) {
      short_msg[i] = (uint8_t)xorshift32();
      padded_msg[i] = short_msg[i];
    }
    for (i = 0; i < ANSA1_BCH_DATA_BYTES; i++) {
      blind[i] = (uint8_t)xorshift32();
    }
    do {
      distance = xorshift32() & 0x1ffU;
    } while (distance >= ANSA1_BCH_CODE_BITS);
    blind[ANSA1_BCH_DATA_BYTES] = (uint8_t)distance;
    blind[ANSA1_BCH_DATA_BYTES + 1U] = (uint8_t)(distance >> 8);
    if (ansa1_bch38429_encode(short_cw, short_msg, sizeof(short_msg)) != 0 ||
        ansa1_bch38429_decode_blinded(blind_out, sizeof(short_msg), short_cw,
                                     blind) != 0 ||
        memcmp(blind_out, short_msg, sizeof(short_msg)) != 0) {
      fprintf(stderr, "short blinded payload failed\n");
      return 1;
    }

    padded_msg[sizeof(short_msg)] = 1U;
    if (ansa1_bch38429_encode(short_cw, padded_msg, sizeof(padded_msg)) != 0) {
      fprintf(stderr, "nonzero-padding encode failed\n");
      return 1;
    }
    memset(blind_out, 0xa5, sizeof(short_msg));
    if (ansa1_bch38429_decode_blinded(blind_out, sizeof(short_msg), short_cw,
                                     blind) != -1 ||
        !is_all_zero(blind_out, sizeof(short_msg))) {
      fprintf(stderr, "short blinded payload accepted nonzero padding\n");
      return 1;
    }
  }

  printf("ANSA1 BCH self-test passed: all error/rotation positions, random weight<=14, weight-15 equivalence, and rejection boundaries\n");
  return 0;
}
