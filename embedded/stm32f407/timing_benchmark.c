#include "hal.h"
#include "randombytes.h"
#include "timing_profile.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <libopencm3/cm3/dwt.h>
#include <libopencm3/stm32/usart.h>

#ifndef STM32_CPU_HZ
#define STM32_CPU_HZ 168000000ULL
#endif

#ifndef BCH_SECTION5_TIMING_SAMPLES
#define BCH_SECTION5_TIMING_SAMPLES 100000U
#endif

#ifndef BCH_SECTION5_TIMING_REPETITIONS
#define BCH_SECTION5_TIMING_REPETITIONS 3U
#endif

#ifndef BCH_SECTION5_TIMING_TABLE9
#define BCH_SECTION5_TIMING_TABLE9 0U
#endif

#ifndef BCH_SECTION5_TIMING_TABLE9_ONLY
#define BCH_SECTION5_TIMING_TABLE9_ONLY 0U
#endif

#ifndef BCH_SECTION5_TIMING_CODE_MASK
#define BCH_SECTION5_TIMING_CODE_MASK 3U
#endif

#define TIMING_PACKET_MAGIC UINT32_C(0x54494d31)
#define TIMING_ACK UINT8_C(0x06)
#define TIMING_NAK UINT8_C(0x15)
#define TIMING_CLASS_COUNT 11U
#define TIMING_VARIANT_CORE 0U
#define TIMING_VARIANT_PREPARED 1U
#define TIMING_VARIANT_FRESH_RNG 2U
#define TIMING_VARIANT_LEAKY_CORE 3U
#define TIMING_ACK_TIMEOUT_MS 3000U
#define TIMING_MAX_RETRANSMITS 32U
#define TIMING_MAX_TIMEOUT_RETRIES 5U

typedef int (*encode_fn)(uint8_t *, const uint8_t *, size_t);
typedef int (*decode_fn)(uint8_t *, size_t, const uint8_t *);
typedef int (*decode_blinded_fn)(uint8_t *, size_t, const uint8_t *,
                                 const uint8_t *);

int ansa1_bch38429_encode(uint8_t *, const uint8_t *, size_t);
int ansa1_bch38429_decode_checked(uint8_t *, size_t, const uint8_t *);
int ansa1_bch38429_decode_blinded(uint8_t *, size_t, const uint8_t *,
                                  const uint8_t *);
int ansa3_bch32043_encode(uint8_t *, const uint8_t *, size_t);
int ansa3_bch32043_decode_checked(uint8_t *, size_t, const uint8_t *);
int ansa3_bch32043_decode_blinded(uint8_t *, size_t, const uint8_t *,
                                  const uint8_t *);

typedef struct {
  const char *name;
  unsigned int code_id;
  unsigned int data_bytes;
  unsigned int blind_bytes;
  unsigned int radius;
  encode_fn encode;
  decode_fn core;
  decode_blinded_fn complete;
} timing_config;

typedef struct __attribute__((packed)) {
  uint32_t magic;
  uint8_t code_id;
  uint8_t variant;
  uint8_t class_id;
  uint8_t repetition;
  uint32_t sample_index;
  uint32_t total_cycles;
  uint32_t stage_cycles[ANSA_BCH_STAGE_COUNT];
  uint32_t crc32;
} timing_packet;

static volatile uint32_t timing_sink;
static uint32_t timing_rng = UINT32_C(0x243f6a88);

static const char *const timing_class_names[TIMING_CLASS_COUNT] = {
    "clean",       "one-error", "endpoint-error", "weight-t",
    "weight-t+1",  "uniform",   "weight-128",     "weight-256",
    "weight-383",  "same-control-a", "same-control-b"};

static int timing_code_enabled(unsigned int code_id) {
  return ((BCH_SECTION5_TIMING_CODE_MASK >> code_id) & 1U) != 0U;
}

static uint32_t timing_xorshift32(void) {
  uint32_t x = timing_rng;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  timing_rng = x;
  return x;
}

static void timing_seed_rng(void) {
  uint32_t seed = 0U;

  if (ansa1_randombytes((unsigned char *)&seed, sizeof(seed)) != 0) {
    seed = DWT_CYCCNT ^ UINT32_C(0x9e3779b9);
  }
  timing_rng ^= seed;
  if (timing_rng == 0U) {
    timing_rng = UINT32_C(0x243f6a88);
  }
}

static void timing_fill(uint8_t *out, size_t len) {
  size_t i;
  for (i = 0; i < len; i++) {
    out[i] = (uint8_t)timing_xorshift32();
  }
}

static void timing_measurement_barrier(void) {
  __asm__ volatile("dsb\nisb" ::: "memory");
}

#if defined(BCH_SECTION5_TIMING_FRONTEND_PAD)
static void timing_frontend_pad(const timing_config *config) {
  uint8_t pad_message[48];
  uint8_t pad_codeword[64];
  unsigned int i;

  for (i = 0; i < config->data_bytes; i++) {
    pad_message[i] = (uint8_t)(0xA5U + (17U * i));
  }
  (void)config->encode(pad_codeword, pad_message, config->data_bytes);
  timing_measurement_barrier();
}
#endif

static void timing_flip(uint8_t codeword[64], unsigned int coordinate) {
  codeword[coordinate >> 3] ^=
      (uint8_t)(1U << (7U - (coordinate & 7U)));
}

static void timing_flip_masked(uint8_t codeword[64], unsigned int coordinate,
                               uint32_t select) {
  const uint8_t bit = (uint8_t)(1U << (7U - (coordinate & 7U)));
  const uint8_t mask = (uint8_t)(0U - (select & 1U));
  codeword[coordinate >> 3] ^= (uint8_t)(bit & mask);
}

static void timing_add_errors(uint8_t codeword[64], unsigned int weight,
                              unsigned int offset) {
  unsigned int i;
  for (i = 0; i < weight; i++) {
    timing_flip(codeword, (offset + 37U * i) % 511U);
  }
}

static void timing_make_sample(const timing_config *config,
                               unsigned int class_id,
                               uint8_t codeword[64]) {
  uint8_t message[48];
  unsigned int weight;
  unsigned int offset;

  timing_fill(message, config->data_bytes);
  (void)config->encode(codeword, message, config->data_bytes);
  switch (class_id) {
  case 0U:
  case 1U:
  case 2U:
    timing_flip_masked(codeword, timing_xorshift32() % 511U,
                       class_id == 1U);
    timing_flip_masked(codeword, 510U, class_id == 2U);
    break;
  case 3U:
    timing_add_errors(codeword, config->radius, timing_xorshift32() % 511U);
    break;
  case 4U:
    timing_add_errors(codeword, config->radius + 1U,
                      timing_xorshift32() % 511U);
    break;
  case 5U:
    timing_fill(codeword, 64U);
    codeword[63] &= 0xfeU;
    break;
  case 6U:
    weight = 128U;
    offset = timing_xorshift32() % 511U;
    timing_add_errors(codeword, weight, offset);
    break;
  case 7U:
    weight = 256U;
    offset = timing_xorshift32() % 511U;
    timing_add_errors(codeword, weight, offset);
    break;
  case 8U:
    weight = 383U;
    offset = timing_xorshift32() % 511U;
    timing_add_errors(codeword, weight, offset);
    break;
  case 9U:
    /* A separate clean draw is the same-distribution control. */
    timing_fill(message, config->data_bytes);
    (void)config->encode(codeword, message, config->data_bytes);
    break;
  case 10U:
    /* Keep both same-distribution controls on the same pre-timing path. */
    timing_fill(message, config->data_bytes);
    (void)config->encode(codeword, message, config->data_bytes);
    break;
  default:
    break;
  }
}

#if !BCH_SECTION5_TIMING_TABLE9_ONLY
static void timing_make_blind(const timing_config *config, uint8_t *blind) {
  uint32_t distance;

  timing_fill(blind, config->data_bytes);
  do {
    distance = timing_xorshift32() & 0x1ffU;
  } while (distance >= 511U);
  blind[config->data_bytes] = (uint8_t)distance;
  blind[config->data_bytes + 1U] = (uint8_t)(distance >> 8);
}
#endif

static int timing_make_hardware_blind(const timing_config *config,
                                      uint8_t *blind) {
  uint32_t distance;

  if (ansa1_randombytes(blind, config->data_bytes) != 0) {
    return -1;
  }
  do {
    if (ansa1_randombytes((unsigned char *)&distance, sizeof(distance)) != 0) {
      return -1;
    }
    distance &= 0x1ffU;
  } while (distance >= 511U);
  blind[config->data_bytes] = (uint8_t)distance;
  blind[config->data_bytes + 1U] = (uint8_t)(distance >> 8);
  return 0;
}

static void timing_send_bytes(const uint8_t *data, size_t len) {
  size_t i;
  for (i = 0; i < len; i++) {
    usart_send_blocking(USART1, data[i]);
  }
}

static uint32_t timing_crc32(const uint8_t *data, size_t len) {
  uint32_t crc = UINT32_C(0xffffffff);
  size_t i;

  for (i = 0; i < len; i++) {
    unsigned int bit;
    crc ^= data[i];
    for (bit = 0; bit < 8U; bit++) {
      uint32_t mask = (uint32_t)-(int32_t)(crc & 1U);
      crc = (crc >> 1) ^ (UINT32_C(0xedb88320) & mask);
    }
  }
  return ~crc;
}

static int timing_wait_ack(uint8_t *response) {
  const uint32_t start = DWT_CYCCNT;
  const uint32_t timeout_cycles =
      (uint32_t)(((uint64_t)STM32_CPU_HZ * TIMING_ACK_TIMEOUT_MS) / 1000U);

  for (;;) {
    if ((USART_SR(USART1) & USART_SR_RXNE) != 0U) {
      uint8_t value = (uint8_t)usart_recv(USART1);
      if (value == TIMING_ACK || value == TIMING_NAK) {
        *response = value;
        return 0;
      }
    }
    if ((uint32_t)(DWT_CYCCNT - start) >= timeout_cycles) {
      return -1;
    }
  }
}

static int timing_send_packet(const timing_config *config, unsigned int variant,
                              unsigned int class_id, unsigned int repetition,
                              unsigned int sample_index, uint64_t total) {
  timing_packet packet;
  uint32_t stages[ANSA_BCH_STAGE_COUNT];
  unsigned int retransmits = 0U;
  unsigned int timeout_retries = 0U;

  packet.magic = TIMING_PACKET_MAGIC;
  packet.code_id = (uint8_t)config->code_id;
  packet.variant = (uint8_t)variant;
  packet.class_id = (uint8_t)class_id;
  packet.repetition = (uint8_t)repetition;
  packet.sample_index = sample_index;
  packet.total_cycles = (uint32_t)total;
  ansa_bch_profile_copy(stages);
  memcpy(packet.stage_cycles, stages, sizeof(stages));
  packet.crc32 = timing_crc32((const uint8_t *)&packet,
                              sizeof(packet) - sizeof(packet.crc32));
  for (;;) {
    uint8_t response;

    timing_send_bytes((const uint8_t *)&packet, sizeof(packet));
    if (timing_wait_ack(&response) != 0) {
      timeout_retries++;
      if (timeout_retries > TIMING_MAX_TIMEOUT_RETRIES) {
        return -1;
      }
      continue;
    }
    if (response == TIMING_ACK) {
      return 0;
    }
    retransmits++;
    if (retransmits > TIMING_MAX_RETRANSMITS) {
      return -1;
    }
  }
}

#if !BCH_SECTION5_TIMING_TABLE9_ONLY
static void timing_shuffle(uint8_t order[TIMING_CLASS_COUNT]) {
  unsigned int i;
  for (i = 0; i < TIMING_CLASS_COUNT; i++) {
    order[i] = (uint8_t)i;
  }
  for (i = TIMING_CLASS_COUNT - 1U; i > 0U; i--) {
    unsigned int j = timing_xorshift32() % (i + 1U);
    uint8_t tmp = order[i];
    order[i] = order[j];
    order[j] = tmp;
  }
}
#endif

static int timing_call(const timing_config *config, unsigned int variant,
                       const uint8_t codeword[64], uint8_t *blind,
                       uint8_t output[48]) {
  if (variant == TIMING_VARIANT_CORE || variant == TIMING_VARIANT_LEAKY_CORE) {
    return config->core(output, config->data_bytes, codeword);
  }
  if (variant == TIMING_VARIANT_FRESH_RNG) {
    if (timing_make_hardware_blind(config, blind) != 0) {
      return -2;
    }
  }
  return config->complete(output, config->data_bytes, codeword, blind);
}

#if !BCH_SECTION5_TIMING_TABLE9_ONLY
static int timing_run_variant(const timing_config *config,
                              unsigned int variant) {
  unsigned int repetition;
  uint8_t codeword[64];
  uint8_t blind[50];
  uint8_t output[48];

  for (repetition = 0; repetition < BCH_SECTION5_TIMING_REPETITIONS;
       repetition++) {
    unsigned int sample_index = 0U;
    while (sample_index < BCH_SECTION5_TIMING_SAMPLES) {
      uint8_t order[TIMING_CLASS_COUNT];
      unsigned int slot;

      timing_shuffle(order);
      for (slot = 0; slot < TIMING_CLASS_COUNT; slot++) {
        const unsigned int class_id = order[slot];
        uint64_t start;
        uint64_t total;
        int result;

        timing_make_sample(config, class_id, codeword);
        if (variant == TIMING_VARIANT_PREPARED) {
          timing_make_blind(config, blind);
        }
#if defined(BCH_SECTION5_TIMING_FRONTEND_PAD)
        timing_frontend_pad(config);
#endif
        ansa_bch_profile_reset();
        timing_measurement_barrier();
        start = hal_get_time();
        result = timing_call(config, variant, codeword, blind, output);
        total = hal_get_time() - start;
        timing_sink ^= (uint32_t)result ^ output[sample_index % config->data_bytes];
        if (result == -2) {
          return -1;
        }
        if (timing_send_packet(config, variant, class_id, repetition,
                               sample_index, total) != 0) {
          return -1;
        }
      }
      sample_index++;
    }
    (void)repetition;
  }
  return 0;
}
#endif

static int timing_run_table9(const timing_config *config) {
#if BCH_SECTION5_TIMING_TABLE9
  unsigned int repetition;
  uint8_t codeword[64];
  uint8_t blind[50];
  uint8_t output[48];

  for (repetition = 0; repetition < BCH_SECTION5_TIMING_REPETITIONS;
       repetition++) {
    unsigned int sample_index;
    for (sample_index = 0; sample_index < BCH_SECTION5_TIMING_SAMPLES;
         sample_index++) {
      unsigned int class_id;
      uint64_t start;
      uint64_t total;
      int result;

      for (class_id = 0; class_id < 2U; class_id++) {
        timing_make_sample(config, class_id, codeword);
#if defined(BCH_SECTION5_TIMING_FRONTEND_PAD)
        timing_frontend_pad(config);
#endif
        ansa_bch_profile_reset();
        timing_measurement_barrier();
        start = hal_get_time();
        result = config->core(output, config->data_bytes, codeword);
        total = hal_get_time() - start;
        timing_sink ^= (uint32_t)result ^
                       output[sample_index % config->data_bytes];
        if (timing_send_packet(config, TIMING_VARIANT_LEAKY_CORE, class_id,
                               repetition, sample_index, total) != 0) {
          return -1;
        }

        ansa_bch_profile_reset();
        timing_measurement_barrier();
        start = hal_get_time();
        result = timing_call(config, TIMING_VARIANT_FRESH_RNG, codeword, blind,
                             output);
        total = hal_get_time() - start;
        timing_sink ^= (uint32_t)result ^
                       output[sample_index % config->data_bytes];
        if (timing_send_packet(config, TIMING_VARIANT_FRESH_RNG, class_id,
                               repetition, sample_index, total) != 0) {
          return -1;
        }
      }
    }
  }
#else
  (void)config;
#endif
  return 0;
}

int bch_section5_timing_run(void) {
  const timing_config configs[] = {
      {"C384", 0U, 48U, 50U, 14U, ansa1_bch38429_encode,
       ansa1_bch38429_decode_checked, ansa1_bch38429_decode_blinded},
      {"C320", 1U, 40U, 42U, 21U, ansa3_bch32043_encode,
       ansa3_bch32043_decode_checked, ansa3_bch32043_decode_blinded}};
  unsigned int i;

  printf("TIMING_CONFIG,cpu_hz,%llu,samples,%u,repetitions,%u,classes,%u,"
         "packet_bytes,%u,code_mask,%u\r\n",
         (unsigned long long)STM32_CPU_HZ, BCH_SECTION5_TIMING_SAMPLES,
         BCH_SECTION5_TIMING_REPETITIONS, TIMING_CLASS_COUNT,
         (unsigned int)sizeof(timing_packet), BCH_SECTION5_TIMING_CODE_MASK);
  printf("TIMING_CLASSES");
  for (i = 0; i < TIMING_CLASS_COUNT; i++) {
    printf(",%u,%s", i, timing_class_names[i]);
  }
  fflush(stdout);
  timing_seed_rng();
  hal_send_str("\nTIMING_STREAM_BEGIN\n");
#if BCH_SECTION5_TIMING_TABLE9_ONLY
  for (i = 0; i < sizeof(configs) / sizeof(configs[0]); i++) {
    if (!timing_code_enabled(configs[i].code_id)) {
      continue;
    }
    if (timing_run_table9(&configs[i]) != 0) {
      printf("\nTIMING_FAIL,%s\n", configs[i].name);
      return -1;
    }
  }
#else
  for (i = 0; i < sizeof(configs) / sizeof(configs[0]); i++) {
    if (!timing_code_enabled(configs[i].code_id)) {
      continue;
    }
    if (timing_run_variant(&configs[i], TIMING_VARIANT_CORE) != 0 ||
        timing_run_variant(&configs[i], TIMING_VARIANT_PREPARED) != 0 ||
        timing_run_table9(&configs[i]) != 0) {
      printf("\nTIMING_FAIL,%s\n", configs[i].name);
      return -1;
    }
  }
#endif
  (void)timing_sink;
  hal_send_str("\nTIMING_STREAM_END\n");
  return 0;
}
