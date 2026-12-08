#include "ansa_bch.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if ANSA_VARIANT == 1
#define LABEL "ANSA1"
#define DATA_BYTES ANSA1_BCH_DATA_BYTES
#define CODE_BYTES ANSA1_BCH_CODE_BYTES
#define CODE_BITS ANSA1_BCH_CODE_BITS
#define BLIND_BYTES ANSA1_BCH_BLIND_BYTES
#define BCH_T ANSA1_BCH_T
#define EXPECTED_MARKS 6U
#define bch_encode ansa1_bch38429_encode
#define bch_decode_blinded ansa1_bch38429_decode_blinded
#elif ANSA_VARIANT == 2
#define LABEL "ANSA2"
#define DATA_BYTES ANSA2_BCH_DATA_BYTES
#define CODE_BYTES ANSA2_BCH_CODE_BYTES
#define CODE_BITS ANSA2_BCH_CODE_BITS
#define BLIND_BYTES ANSA2_BCH_BLIND_BYTES
#define BCH_T ANSA2_BCH_T
#define EXPECTED_MARKS 4U
#define bch_encode ansa2_bch38429_encode
#define bch_decode_blinded ansa2_bch38429_decode_blinded
#elif ANSA_VARIANT == 3
#define LABEL "ANSA1536"
#define DATA_BYTES ANSA3_BCH_DATA_BYTES
#define CODE_BYTES ANSA3_BCH_CODE_BYTES
#define CODE_BITS ANSA3_BCH_CODE_BITS
#define BLIND_BYTES ANSA3_BCH_BLIND_BYTES
#define BCH_T ANSA3_BCH_T
#define EXPECTED_MARKS 6U
#define bch_encode ansa3_bch32043_encode
#define bch_decode_blinded ansa3_bch32043_decode_blinded
#else
#error "ANSA_VARIANT must be 1, 2, or 3"
#endif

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

static uint64_t stage_marks[MAX_MARKS];
static unsigned int stage_mark_count;
static uint32_t label_rng_state = UINT32_C(0x6d2b79f5);
static volatile uint32_t output_sink;

static uint32_t xorshift32(void) {
  uint32_t x = label_rng_state;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  label_rng_state = x;
  return x;
}

static uint64_t ticks(void) {
#if defined(__aarch64__)
  uint64_t result;
  __asm__ volatile("isb\n\tmrs %0, cntvct_el0\n\tisb"
                   : "=r"(result)
                   :
                   : "memory");
  return result;
#elif defined(__x86_64__)
  uint32_t hi;
  uint32_t lo;
  __asm__ volatile("lfence; rdtsc; lfence"
                   : "=a"(lo), "=d"(hi)
                   :
                   : "memory");
  return ((uint64_t)hi << 32) | lo;
#elif defined(__arm__)
  struct timespec ts;
  if (clock_gettime(CLOCK_MONOTONIC_RAW, &ts) != 0) {
    abort();
  }
  return (uint64_t)ts.tv_sec * UINT64_C(1000000000) + (uint64_t)ts.tv_nsec;
#else
#error "add a serialized timer for this architecture"
#endif
}

void ansa_bch_stage_mark(unsigned int stage) {
  uint64_t now = ticks();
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

static void make_word(uint8_t out[CODE_BYTES], const uint8_t clean[CODE_BYTES],
                      unsigned int pattern) {
  unsigned int j;
  memcpy(out, clean, CODE_BYTES);
  if (pattern == 1U) {
    flip(out, 0U);
  } else if (pattern == 2U) {
    flip(out, CODE_BITS - 1U);
  } else if (pattern == 3U || pattern == 4U) {
    const unsigned int weight = BCH_T + pattern - 3U;
    for (j = 0; j < weight; j++) {
      flip(out, (11U + 37U * j) % CODE_BITS);
    }
  }
}

static void split_observation(observation *out, uint64_t begin, uint64_t end) {
  out->total = end - begin;
  out->pre_core = stage_marks[0] - begin;
  out->syndrome = stage_marks[1] - stage_marks[0];
#if ANSA_VARIANT == 1 || ANSA_VARIANT == 3
  out->syndrome_blind = stage_marks[2] - stage_marks[1];
  out->locator = stage_marks[3] - stage_marks[2];
  out->chien = stage_marks[4] - stage_marks[3];
  out->correction = stage_marks[5] - stage_marks[4];
  out->post_core = end - stage_marks[5];
#else
  out->syndrome_blind = 0;
  out->locator = stage_marks[2] - stage_marks[1];
  out->chien = stage_marks[3] - stage_marks[2];
  out->correction = 0;
  out->post_core = end - stage_marks[3];
#endif
}

static void run_pair(FILE *raw, const char *name, unsigned int pattern0,
                     unsigned int pattern1, uint64_t samples_per_class,
                     const uint8_t clean[CODE_BYTES],
                     const uint8_t blind[BLIND_BYTES]) {
  uint8_t words[2][CODE_BYTES];
  uint8_t decoded[DATA_BYTES];
  uint8_t *labels;
  observation *observations;
  const uint64_t total = 2U * samples_per_class;
  uint64_t i;

  make_word(words[0], clean, pattern0);
  make_word(words[1], clean, pattern1);
  labels = malloc((size_t)total);
  observations = calloc((size_t)total, sizeof(*observations));
  if (labels == NULL || observations == NULL) {
    free(labels);
    free(observations);
    fputs("stage profile allocation failed\n", stderr);
    exit(1);
  }
  for (i = 0; i < total; i++) {
    labels[i] = (uint8_t)(i >= samples_per_class);
  }
  for (i = total - 1U; i > 0U; i--) {
    const uint64_t j = (uint64_t)xorshift32() % (i + 1U);
    const uint8_t tmp = labels[i];
    labels[i] = labels[j];
    labels[j] = tmp;
  }

  for (i = 0; i < 2000U; i++) {
    const unsigned int group = xorshift32() & 1U;
    stage_mark_count = 0;
    output_sink ^=
        (uint32_t)bch_decode_blinded(decoded, DATA_BYTES, words[group], blind);
  }

  for (i = 0; i < total; i++) {
    const unsigned int group = labels[i];
    uint64_t begin;
    uint64_t end;
    int result;

    memset(stage_marks, 0, sizeof(stage_marks));
    stage_mark_count = 0;
    begin = ticks();
    result = bch_decode_blinded(decoded, DATA_BYTES, words[group], blind);
    end = ticks();
    if (stage_mark_count != EXPECTED_MARKS) {
      fprintf(stderr, "%s: expected %u marks, observed %u\n", LABEL,
              EXPECTED_MARKS, stage_mark_count);
      exit(1);
    }
    observations[i].label = (uint8_t)group;
    split_observation(&observations[i], begin, end);
    output_sink ^= (uint32_t)result ^ decoded[0];
  }

  for (i = 0; i < total; i++) {
    const observation *o = &observations[i];
    fprintf(raw,
            "%s,%s,%llu,%u,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu\n",
            LABEL, name, (unsigned long long)i, (unsigned int)o->label,
            (unsigned long long)o->total,
            (unsigned long long)o->pre_core,
            (unsigned long long)o->syndrome,
            (unsigned long long)o->syndrome_blind,
            (unsigned long long)o->locator,
            (unsigned long long)o->chien,
            (unsigned long long)o->correction,
            (unsigned long long)o->post_core);
  }
  fflush(raw);
  free(observations);
  free(labels);
}

int main(int argc, char **argv) {
  uint8_t message[DATA_BYTES];
  uint8_t clean[CODE_BYTES];
  uint8_t blind[BLIND_BYTES];
  uint64_t samples = 100000U;
  FILE *raw;
  unsigned int i;

  if (argc < 2 || argc > 3) {
    fprintf(stderr, "usage: %s raw.csv [samples_per_class]\n", argv[0]);
    return 2;
  }
  if (argc == 3) {
    samples = strtoull(argv[2], NULL, 10);
  }
  if (samples < 2U) {
    fputs("samples_per_class must be at least 2\n", stderr);
    return 2;
  }
#ifdef ENABLE_DIT
#if !defined(__aarch64__)
#error "ENABLE_DIT is only valid for AArch64"
#else
  {
    uint64_t dit_state;
    __asm__ volatile("msr DIT, #1\n\tisb\n\tmrs %0, DIT"
                     : "=r"(dit_state)
                     :
                     : "memory");
    if ((dit_state & (UINT64_C(1) << 24)) == 0U) {
      fputs("failed to enable PSTATE.DIT\n", stderr);
      return 2;
    }
  }
#endif
#endif

  raw = fopen(argv[1], "w");
  if (raw == NULL) {
    perror("open raw output");
    return 2;
  }
  fputs("variant,pair,sequence,label,total_ticks,pre_core_ticks,"
        "syndrome_ticks,syndrome_blind_ticks,locator_ticks,chien_ticks,"
        "correction_ticks,post_core_ticks\n",
        raw);
  for (i = 0; i < DATA_BYTES; i++) {
    message[i] = (uint8_t)(17U + 29U * i);
    blind[i] = (uint8_t)(211U - 7U * i);
  }
  blind[DATA_BYTES] = 173U;
  blind[DATA_BYTES + 1U] = 0U;
  if (bch_encode(clean, message, DATA_BYTES) != 0) {
    fclose(raw);
    return 1;
  }

  run_pair(raw, "fixed:clean-vs-one-at-0", 0U, 1U, samples, clean, blind);
  run_pair(raw, "fixed:one-at-0-vs-one-at-510", 1U, 2U, samples, clean, blind);
  run_pair(raw, "fixed:t-vs-t-plus-1", 3U, 4U, samples, clean, blind);
  if (fclose(raw) != 0) {
    perror("close raw output");
    return 2;
  }
  return 0;
}
