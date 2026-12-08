#include "ansa_wsr_masked_field.h"
#include "ansa_wsr_masked_table.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef int (*encode_function)(uint8_t *, const uint8_t *, size_t);
typedef int (*decode_function)(uint8_t *, size_t, const uint8_t *);

int ansa1_bch38429_encode(uint8_t codeword[64], const uint8_t *msg,
                          size_t msg_bytes);
int ansa1_bch38429_decode_checked(uint8_t *msg, size_t msg_bytes,
                                  const uint8_t codeword[64]);
int ansa3_bch32043_encode(uint8_t codeword[64], const uint8_t *msg,
                          size_t msg_bytes);
int ansa3_bch32043_decode_checked(uint8_t *msg, size_t msg_bytes,
                                  const uint8_t codeword[64]);

struct configuration {
  const char *name;
  unsigned int data_bytes;
  unsigned int correction_radius;
  encode_function encode;
  decode_function decode;
  encode_function reference_encode;
  decode_function reference_decode;
};

static uint32_t xorshift32(uint32_t *state) {
  uint32_t x = *state;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  *state = x;
  return x;
}

static void fill_message(uint8_t *message, unsigned int length,
                         uint32_t seed) {
  unsigned int i;

  for (i = 0; i < length; i++) {
    message[i] = (uint8_t)xorshift32(&seed);
  }
}

/* Active coordinates are serialized MSB first; byte 63 bit 0 is padding. */
static void flip_coordinate(uint8_t codeword[64], unsigned int coordinate) {
  codeword[coordinate >> 3] ^=
      (uint8_t)(1U << (7U - (coordinate & 7U)));
}

static void add_deterministic_errors(uint8_t codeword[64],
                                     unsigned int weight,
                                     unsigned int offset) {
  unsigned int i;

  for (i = 0; i < weight; i++) {
    flip_coordinate(codeword, (offset + 37U * i) % 511U);
  }
}

static void add_random_errors(uint8_t codeword[64], unsigned int weight,
                              uint32_t seed) {
  uint8_t used[511];
  unsigned int count = 0;

  memset(used, 0, sizeof(used));
  while (count < weight) {
    const unsigned int coordinate = xorshift32(&seed) % 511U;
    if (used[coordinate] == 0U) {
      used[coordinate] = 1U;
      flip_coordinate(codeword, coordinate);
      count++;
    }
  }
}

static int test_field_tables(void) {
  uint16_t logarithm[512];
  uint32_t value = 1U;
  unsigned int exponent;

  memset(logarithm, 0, sizeof(logarithm));
  for (exponent = 0; exponent < 511U; exponent++) {
    if (ansa_wsr_masked_pow(exponent) != value) {
      fprintf(stderr, "field power mismatch at exponent %u\n", exponent);
      return -1;
    }
    logarithm[value] = (uint16_t)exponent;
    value = (value << 1) ^ (0x211U & (0U - (value >> 8)));
    value &= 0x1ffU;
  }
  if (ansa_wsr_masked_pow(511U) != 1U) {
    fprintf(stderr, "field power mismatch at exponent 511\n");
    return -1;
  }
  for (value = 0; value < 512U; value++) {
    if (ansa_wsr_masked_log(value) != logarithm[value]) {
      fprintf(stderr, "field logarithm mismatch at value %u\n", value);
      return -1;
    }
  }
  return 0;
}

static int require_success(const struct configuration *configuration,
                           const uint8_t clean[64],
                           const uint8_t expected[48],
                           const uint8_t test[64], const char *kind,
                           unsigned int detail) {
  uint8_t decoded[48];
  uint8_t reference_decoded[48];
  int result;
  int reference_result;

  (void)clean;
  memset(decoded, 0xa5, sizeof(decoded));
  memset(reference_decoded, 0x5a, sizeof(reference_decoded));
  result = configuration->decode(decoded, configuration->data_bytes, test);
  reference_result = configuration->reference_decode(
      reference_decoded, configuration->data_bytes, test);
  if (result != 0 || reference_result != 0 ||
      memcmp(decoded, expected, configuration->data_bytes) != 0 ||
      memcmp(reference_decoded, expected, configuration->data_bytes) != 0) {
    fprintf(stderr,
            "%s %s failure at %u: result=%d reference=%d\n",
            configuration->name, kind, detail, result, reference_result);
    return -1;
  }
  return 0;
}

static int test_configuration(const struct configuration *configuration,
                              unsigned int *test_count) {
  uint8_t message[48];
  uint8_t clean[64];
  uint8_t reference_clean[64];
  uint8_t test[64];
  uint8_t decoded[48];
  unsigned int message_id;
  unsigned int coordinate;
  unsigned int weight;
  unsigned int trial;
  unsigned int failures_beyond_radius = 0;

  for (message_id = 0; message_id < 16U; message_id++) {
    const size_t lengths[3] = {
        1U, configuration->data_bytes / 2U, configuration->data_bytes};
    unsigned int length_index;

    fill_message(message, configuration->data_bytes,
                 UINT32_C(0x9e3779b9) ^
                     (UINT32_C(0x85ebca6b) * message_id));
    for (length_index = 0; length_index < 3U; length_index++) {
      const size_t length = lengths[length_index];
      if (configuration->encode(clean, message, length) != 0 ||
          configuration->reference_encode(reference_clean, message,
                                           length) != 0 ||
          memcmp(clean, reference_clean, sizeof(clean)) != 0) {
        fprintf(stderr, "%s encoder mismatch: message=%u length=%zu\n",
                configuration->name, message_id, length);
        return -1;
      }
      (*test_count)++;
    }
  }

  fill_message(message, configuration->data_bytes, UINT32_C(0x243f6a88));
  if (configuration->encode(clean, message, configuration->data_bytes) != 0 ||
      configuration->reference_encode(reference_clean, message,
                                       configuration->data_bytes) != 0 ||
      memcmp(clean, reference_clean, sizeof(clean)) != 0) {
    fprintf(stderr, "%s base encoder mismatch\n", configuration->name);
    return -1;
  }
  if (require_success(configuration, clean, message, clean, "clean", 0U) !=
      0) {
    return -1;
  }
  (*test_count)++;

  for (coordinate = 0; coordinate < 511U; coordinate++) {
    memcpy(test, clean, sizeof(test));
    flip_coordinate(test, coordinate);
    if (require_success(configuration, clean, message, test,
                        "single-coordinate", coordinate) != 0) {
      return -1;
    }
    (*test_count)++;
  }

  for (weight = 0; weight <= configuration->correction_radius; weight++) {
    memcpy(test, clean, sizeof(test));
    add_deterministic_errors(test, weight, 11U * weight);
    if (require_success(configuration, clean, message, test,
                        "deterministic weight", weight) != 0) {
      return -1;
    }
    (*test_count)++;

    for (trial = 0; trial < 8U; trial++) {
      memcpy(test, clean, sizeof(test));
      add_random_errors(
          test, weight,
          UINT32_C(0xa4093822) ^
              (UINT32_C(0x299f31d0) * weight) ^ trial);
      if (require_success(configuration, clean, message, test,
                          "random weight", 100U * weight + trial) != 0) {
        return -1;
      }
      (*test_count)++;
    }
  }

  memcpy(test, clean, sizeof(test));
  test[63] |= 1U;
  if (configuration->decode(decoded, configuration->data_bytes, test) != -1 ||
      configuration->reference_decode(decoded, configuration->data_bytes,
                                      test) != -1) {
    fprintf(stderr, "%s accepted the serialized padding bit\n",
            configuration->name);
    return -1;
  }
  (*test_count)++;

  memset(message, 0, configuration->data_bytes);
  message[0] = 0x42U;
  message[configuration->data_bytes / 2U] = 0x81U;
  if (configuration->encode(clean, message, configuration->data_bytes) != 0) {
    return -1;
  }
  if (configuration->decode(decoded, configuration->data_bytes / 2U,
                            clean) != -1 ||
      configuration->reference_decode(decoded,
                                      configuration->data_bytes / 2U,
                                      clean) != -1) {
    fprintf(stderr, "%s accepted nonzero unused systematic bytes\n",
            configuration->name);
    return -1;
  }
  (*test_count)++;

  fill_message(message, configuration->data_bytes, UINT32_C(0x13198a2e));
  if (configuration->encode(clean, message, configuration->data_bytes) != 0) {
    return -1;
  }
  for (trial = 0; trial < 32U; trial++) {
    memcpy(test, clean, sizeof(test));
    add_random_errors(
        test, configuration->correction_radius + 1U + (trial & 1U),
        UINT32_C(0x03707344) ^
            (UINT32_C(0xa4093822) * trial));
    if (configuration->decode(decoded, configuration->data_bytes, test) ==
        -1) {
      failures_beyond_radius++;
    }
    (*test_count)++;
  }
  if (failures_beyond_radius == 0U) {
    fprintf(stderr, "%s found no rejected beyond-radius pattern\n",
            configuration->name);
    return -1;
  }

  printf("%s: tests=pass beyond_radius_rejections=%u/32\n",
         configuration->name, failures_beyond_radius);
  return 0;
}

int main(void) {
  const struct configuration configurations[] = {
      {"C384", ANSA_WSR_C384_DATA_BYTES, ANSA_WSR_C384_T,
       ansa_wsr_c384_encode, ansa_wsr_c384_decode_checked,
       ansa1_bch38429_encode, ansa1_bch38429_decode_checked},
      {"C320", ANSA_WSR_C320_DATA_BYTES, ANSA_WSR_C320_T,
       ansa_wsr_c320_encode, ansa_wsr_c320_decode_checked,
       ansa3_bch32043_encode, ansa3_bch32043_decode_checked}};
  unsigned int test_count = 0;
  unsigned int i;

  if (test_field_tables() != 0) {
    return 1;
  }
  for (i = 0; i < sizeof(configurations) / sizeof(configurations[0]); i++) {
    if (test_configuration(&configurations[i], &test_count) != 0) {
      return 1;
    }
  }
  printf("field_tables=pass total_codec_checks=%u result=pass\n", test_count);
  return 0;
}
