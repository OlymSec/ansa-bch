#include "ansa_bch.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if ANSA_VARIANT == 1
#define LABEL "C384"
#define DATA_BYTES ANSA1_BCH_DATA_BYTES
#define CODE_BYTES ANSA1_BCH_CODE_BYTES
#define CODE_BITS ANSA1_BCH_CODE_BITS
#define BLIND_BYTES ANSA1_BCH_BLIND_BYTES
#define LOCATOR_OFFSET ANSA1_BCH_LOCATOR_MASK_OFFSET
#define LOCATOR_BYTES ANSA1_BCH_LOCATOR_MASK_BYTES
#define bch_encode ansa1_bch38429_encode
#define bch_decode_blinded ansa1_bch38429_decode_blinded
#elif ANSA_VARIANT == 3
#define LABEL "C320"
#define DATA_BYTES ANSA3_BCH_DATA_BYTES
#define CODE_BYTES ANSA3_BCH_CODE_BYTES
#define CODE_BITS ANSA3_BCH_CODE_BITS
#define BLIND_BYTES ANSA3_BCH_BLIND_BYTES
#define LOCATOR_OFFSET ANSA3_BCH_LOCATOR_MASK_OFFSET
#define LOCATOR_BYTES ANSA3_BCH_LOCATOR_MASK_BYTES
#define bch_encode ansa3_bch32043_encode
#define bch_decode_blinded ansa3_bch32043_decode_blinded
#else
#error "ANSA_VARIANT must be 1 or 3"
#endif

#define EXPECTED_MARKS 6U
#define MAX_MARKS 6U

typedef struct {
  uint64_t total;
  uint64_t pre_core;
  uint64_t syndrome;
  uint64_t syndrome_blind;
  uint64_t locator;
  uint64_t chien;
  uint64_t correction;
  uint64_t post_core;
  uint8_t label;
} observation;

typedef struct {
  const char *name;
  int fresh_codeword;
  int fresh_locator;
} mask_mode;

static const mask_mode modes[] = {
    {"codeword-fresh_locator-fresh", 1, 1},
    {"codeword-fixed_locator-fresh", 0, 1},
    {"codeword-fresh_locator-fixed", 1, 0},
    {"codeword-fixed_locator-fixed", 0, 0},
};

static uint64_t stage_marks[MAX_MARKS];
static unsigned int stage_mark_count;
static uint32_t label_rng_state;
static uint32_t codeword_rng_state;
static uint32_t locator_rng_state;
static volatile uint32_t output_sink;

static uint32_t xorshift32(uint32_t *state) {
  uint32_t value = *state;
  value ^= value << 13;
  value ^= value >> 17;
  value ^= value << 5;
  *state = value;
  return value;
}

static uint64_t ticks(void) {
#if defined(__aarch64__)
  uint64_t result;
  __asm__ volatile("isb\n\tmrs %0, cntvct_el0\n\tisb"
                   : "=r"(result)
                   :
                   : "memory");
  return result;
#else
#error "the physical-M5 ablation requires AArch64"
#endif
}

void ansa_bch_stage_mark(unsigned int stage) {
  const uint64_t now = ticks();
  if (stage < MAX_MARKS) {
    stage_marks[stage] = now;
    if (stage_mark_count < stage + 1U) {
      stage_mark_count = stage + 1U;
    }
  }
}

static void flip(uint8_t codeword[CODE_BYTES], unsigned int position) {
  codeword[position >> 3] ^= (uint8_t)(0x80U >> (position & 7U));
}

static void fill_region(uint8_t *region, size_t length, uint32_t *state) {
  size_t i;
  for (i = 0; i < length; i++) {
    region[i] = (uint8_t)xorshift32(state);
  }
}

static void initialize_blind(uint8_t blind[BLIND_BYTES]) {
  fill_region(blind, DATA_BYTES, &codeword_rng_state);
  blind[DATA_BYTES] = 0U;
  blind[DATA_BYTES + 1U] = 0U;
  fill_region(blind + LOCATOR_OFFSET, LOCATOR_BYTES, &locator_rng_state);
}

static void refresh_blind(uint8_t blind[BLIND_BYTES], const mask_mode *mode) {
  if (mode->fresh_codeword) {
    fill_region(blind, DATA_BYTES, &codeword_rng_state);
  }
  blind[DATA_BYTES] = 0U;
  blind[DATA_BYTES + 1U] = 0U;
  if (mode->fresh_locator) {
    fill_region(blind + LOCATOR_OFFSET, LOCATOR_BYTES, &locator_rng_state);
  }
}

static void initialize_labels(uint8_t *labels, uint64_t samples_per_class) {
  const uint64_t total = 2U * samples_per_class;
  uint64_t i;

  for (i = 0; i < total; i++) {
    labels[i] = (uint8_t)(i >= samples_per_class);
  }
  for (i = total - 1U; i > 0U; i--) {
    const uint64_t j =
        (uint64_t)xorshift32(&label_rng_state) % (i + 1U);
    const uint8_t temporary = labels[i];
    labels[i] = labels[j];
    labels[j] = temporary;
  }
}

static void split_observation(observation *out, uint64_t begin, uint64_t end) {
  out->total = end - begin;
  out->pre_core = stage_marks[0] - begin;
  out->syndrome = stage_marks[1] - stage_marks[0];
  out->syndrome_blind = stage_marks[2] - stage_marks[1];
  out->locator = stage_marks[3] - stage_marks[2];
  out->chien = stage_marks[4] - stage_marks[3];
  out->correction = stage_marks[5] - stage_marks[4];
  out->post_core = end - stage_marks[5];
}

static const mask_mode *find_mode(const char *name) {
  size_t i;
  for (i = 0; i < sizeof(modes) / sizeof(modes[0]); i++) {
    if (strcmp(name, modes[i].name) == 0) {
      return &modes[i];
    }
  }
  return NULL;
}

static int configure_dit_off(void) {
  uint64_t dit_state;
  __asm__ volatile("msr DIT, #0\n\tisb\n\tmrs %0, DIT"
                   : "=r"(dit_state)
                   :
                   : "memory");
  if ((dit_state & (UINT64_C(1) << 24)) != 0U) {
    fputs("failed to disable PSTATE.DIT\n", stderr);
    return -1;
  }
  return 0;
}

int main(int argc, char **argv) {
  const mask_mode *mode;
  uint8_t message[DATA_BYTES];
  uint8_t words[2][CODE_BYTES];
  uint8_t blind[BLIND_BYTES];
  uint8_t decoded[DATA_BYTES];
  uint8_t *labels;
  observation *observations;
  uint64_t samples = 100000U;
  uint32_t seed = UINT32_C(1);
  uint64_t total;
  uint64_t i;
  FILE *raw;

  if (argc < 3 || argc > 5) {
    fprintf(stderr, "usage: %s raw.csv mode [samples_per_class [seed]]\n",
            argv[0]);
    return 2;
  }
  mode = find_mode(argv[2]);
  if (mode == NULL) {
    fputs("unknown mask mode\n", stderr);
    return 2;
  }
  if (argc >= 4) {
    samples = strtoull(argv[3], NULL, 10);
  }
  if (argc == 5) {
    seed = (uint32_t)strtoul(argv[4], NULL, 0);
  }
  if (samples < 2U || seed == 0U) {
    fputs("samples must be at least two and seed must be nonzero\n", stderr);
    return 2;
  }
  label_rng_state = UINT32_C(0x8f6a5d39) ^ seed * UINT32_C(0x9e3779b9);
  codeword_rng_state =
      UINT32_C(0x31b7c4e2) ^ seed * UINT32_C(0x85ebca6b);
  locator_rng_state =
      UINT32_C(0xd1b54a35) ^ seed * UINT32_C(0xc2b2ae35);
  if (label_rng_state == 0U || codeword_rng_state == 0U ||
      locator_rng_state == 0U) {
    fputs("derived zero RNG state\n", stderr);
    return 2;
  }
  if (configure_dit_off() != 0) {
    return 2;
  }

  for (i = 0; i < DATA_BYTES; i++) {
    message[i] = (uint8_t)(17U + 29U * i);
  }
  if (bch_encode(words[0], message, DATA_BYTES) != 0) {
    return 1;
  }
  memcpy(words[1], words[0], CODE_BYTES);
  flip(words[1], 0U);

  total = 2U * samples;
  labels = malloc((size_t)total);
  observations = calloc((size_t)total, sizeof(*observations));
  if (labels == NULL || observations == NULL) {
    free(labels);
    free(observations);
    fputs("ablation allocation failed\n", stderr);
    return 1;
  }
  initialize_labels(labels, samples);
  initialize_blind(blind);

  for (i = 0; i < 2U; i++) {
    int result;
    refresh_blind(blind, mode);
    stage_mark_count = 0U;
    result = bch_decode_blinded(decoded, DATA_BYTES, words[i], blind);
    if (result != 0 || memcmp(decoded, message, DATA_BYTES) != 0 ||
        stage_mark_count != EXPECTED_MARKS) {
      fprintf(stderr, "%s/%s conformance check failed for class %llu\n",
              LABEL, mode->name, (unsigned long long)i);
      free(observations);
      free(labels);
      return 1;
    }
  }

  for (i = 0; i < 2000U; i++) {
    const unsigned int label = xorshift32(&label_rng_state) & 1U;
    refresh_blind(blind, mode);
    stage_mark_count = 0U;
    output_sink ^=
        (uint32_t)bch_decode_blinded(decoded, DATA_BYTES, words[label], blind);
  }

  for (i = 0; i < total; i++) {
    const unsigned int label = labels[i];
    uint64_t begin;
    uint64_t end;
    int result;

    refresh_blind(blind, mode);
    memset(stage_marks, 0, sizeof(stage_marks));
    stage_mark_count = 0U;
    begin = ticks();
    result = bch_decode_blinded(decoded, DATA_BYTES, words[label], blind);
    end = ticks();
    if (stage_mark_count != EXPECTED_MARKS) {
      fprintf(stderr, "%s: expected %u marks, observed %u\n", LABEL,
              EXPECTED_MARKS, stage_mark_count);
      free(observations);
      free(labels);
      return 1;
    }
    observations[i].label = (uint8_t)label;
    split_observation(&observations[i], begin, end);
    output_sink ^= (uint32_t)result ^ decoded[0];
  }

  raw = fopen(argv[1], "w");
  if (raw == NULL) {
    perror("open raw output");
    free(observations);
    free(labels);
    return 2;
  }
  fputs("variant,pair,sequence,label,total_ticks,pre_core_ticks,"
        "syndrome_ticks,syndrome_blind_ticks,locator_ticks,chien_ticks,"
        "correction_ticks,post_core_ticks\n",
        raw);
  for (i = 0; i < total; i++) {
    const observation *o = &observations[i];
    fprintf(raw,
            "%s,%s:clean-vs-one-at-0,%llu,%u,%llu,%llu,%llu,%llu,%llu,"
            "%llu,%llu,%llu\n",
            LABEL, mode->name, (unsigned long long)i,
            (unsigned int)o->label, (unsigned long long)o->total,
            (unsigned long long)o->pre_core,
            (unsigned long long)o->syndrome,
            (unsigned long long)o->syndrome_blind,
            (unsigned long long)o->locator,
            (unsigned long long)o->chien,
            (unsigned long long)o->correction,
            (unsigned long long)o->post_core);
  }
  if (fclose(raw) != 0) {
    perror("close raw output");
    free(observations);
    free(labels);
    return 2;
  }
  free(observations);
  free(labels);
  return 0;
}
