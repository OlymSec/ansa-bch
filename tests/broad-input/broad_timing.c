#include "ansa_bch.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if ANSA_VARIANT == 1
#define LABEL "C384"
#define DATA_BYTES ANSA1_BCH_DATA_BYTES
#define CODE_BYTES ANSA1_BCH_CODE_BYTES
#define CODE_BITS ANSA1_BCH_CODE_BITS
#define BLIND_BYTES ANSA1_BCH_BLIND_BYTES
#define bch_encode ansa1_bch38429_encode
#define bch_decode_blinded ansa1_bch38429_decode_blinded
#elif ANSA_VARIANT == 3
#define LABEL "C320"
#define DATA_BYTES ANSA3_BCH_DATA_BYTES
#define CODE_BYTES ANSA3_BCH_CODE_BYTES
#define CODE_BITS ANSA3_BCH_CODE_BITS
#define BLIND_BYTES ANSA3_BCH_BLIND_BYTES
#define bch_encode ansa3_bch32043_encode
#define bch_decode_blinded ansa3_bch32043_decode_blinded
#else
#error "ANSA_VARIANT must be 1 or 3"
#endif

typedef struct {
  uint64_t n;
  long double mean;
  long double m2;
} online_stats;

typedef enum {
  WORD_CLEAN,
  WORD_UNIFORM,
  WORD_QUARTER,
  WORD_HALF,
  WORD_THREE_QUARTER
} word_kind;

static uint32_t label_rng_state;
static uint32_t input_rng_state;
static uint32_t blind_rng_state;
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
#elif defined(__x86_64__)
  uint32_t hi;
  uint32_t lo;
  __asm__ volatile("lfence; rdtsc; lfence"
                   : "=a"(lo), "=d"(hi)
                   :
                   : "memory");
  return ((uint64_t)hi << 32) | lo;
#elif defined(__arm__)
  struct timespec value;
  if (clock_gettime(CLOCK_MONOTONIC_RAW, &value) != 0) {
    abort();
  }
  return (uint64_t)value.tv_sec * UINT64_C(1000000000) +
         (uint64_t)value.tv_nsec;
#else
#error "add a serialized timer for this architecture"
#endif
}

static void update(online_stats *stats, long double value) {
  const long double delta = value - stats->mean;
  stats->n++;
  stats->mean += delta / (long double)stats->n;
  stats->m2 += delta * (value - stats->mean);
}

static long double variance(const online_stats *stats) {
  return stats->m2 / (long double)(stats->n - 1U);
}

static uint8_t position_mask(unsigned int position) {
  return (uint8_t)(0x80U >> (position & 7U));
}

static void flip(uint8_t word[CODE_BYTES], unsigned int position) {
  word[position >> 3] ^= position_mask(position);
}

static unsigned int kind_weight(word_kind kind) {
  if (kind == WORD_QUARTER) {
    return (CODE_BITS + 2U) / 4U;
  }
  if (kind == WORD_HALF) {
    return (CODE_BITS + 1U) / 2U;
  }
  if (kind == WORD_THREE_QUARTER) {
    return CODE_BITS - (CODE_BITS + 2U) / 4U;
  }
  return 0U;
}

static const char *kind_name(word_kind kind) {
  switch (kind) {
  case WORD_CLEAN:
    return "clean";
  case WORD_UNIFORM:
    return "uniform-511-bit";
  case WORD_QUARTER:
    return "weight-near-n/4";
  case WORD_HALF:
    return "weight-near-n/2";
  case WORD_THREE_QUARTER:
    return "weight-near-3n/4";
  }
  return "invalid";
}

static void make_word(uint8_t out[CODE_BYTES], const uint8_t clean[CODE_BYTES],
                      word_kind kind) {
  unsigned int position;
  memcpy(out, clean, CODE_BYTES);
  if (kind == WORD_CLEAN) {
    return;
  }
  if (kind == WORD_UNIFORM) {
    unsigned int i;
    for (i = 0; i < CODE_BYTES; i++) {
      out[i] ^= (uint8_t)xorshift32(&input_rng_state);
    }
    /* Position 511 is outside the length-511 code. */
    out[CODE_BYTES - 1U] =
        (uint8_t)((out[CODE_BYTES - 1U] & 0xfeU) |
                  (clean[CODE_BYTES - 1U] & 0x01U));
    return;
  }
  {
    uint8_t selected[CODE_BYTES] = {0};
    unsigned int remaining = kind_weight(kind);
    while (remaining != 0U) {
      uint8_t mask;
      position = xorshift32(&input_rng_state) % CODE_BITS;
      mask = position_mask(position);
      if ((selected[position >> 3] & mask) == 0U) {
        selected[position >> 3] |= mask;
        flip(out, position);
        remaining--;
      }
    }
  }
}

static void fresh_blind(uint8_t blind[BLIND_BYTES]) {
  unsigned int i;
  uint32_t distance;
  for (i = 0; i < BLIND_BYTES; i++) {
    blind[i] = (uint8_t)xorshift32(&blind_rng_state);
  }
  do {
    distance = xorshift32(&blind_rng_state) & 0x1ffU;
  } while (distance >= CODE_BITS);
  blind[DATA_BYTES] = (uint8_t)distance;
  blind[DATA_BYTES + 1U] = (uint8_t)(distance >> 8);
}

static void initialize_labels(uint8_t *labels, uint64_t samples_per_class) {
  const uint64_t total = 2U * samples_per_class;
  uint64_t i;
  for (i = 0; i < total; i++) {
    labels[i] = (uint8_t)(i >= samples_per_class);
  }
  for (i = total - 1U; i > 0U; i--) {
    const uint64_t j = (uint64_t)xorshift32(&label_rng_state) % (i + 1U);
    const uint8_t temporary = labels[i];
    labels[i] = labels[j];
    labels[j] = temporary;
  }
}

static void run_pair(FILE *raw, const char *name, word_kind kind0,
                     word_kind kind1, uint64_t samples_per_class,
                     const uint8_t clean[CODE_BYTES]) {
  const uint64_t total = 2U * samples_per_class;
  online_stats groups[2] = {{0, 0, 0}, {0, 0, 0}};
  uint8_t *labels = malloc((size_t)total);
  uint8_t *words = malloc((size_t)total * CODE_BYTES);
  uint64_t *observations = malloc((size_t)total * sizeof(*observations));
  uint8_t blind[BLIND_BYTES];
  uint8_t decoded[DATA_BYTES];
  uint64_t i;

  if (labels == NULL || words == NULL || observations == NULL) {
    free(labels);
    free(words);
    free(observations);
    fputs("broad-input allocation failed\n", stderr);
    exit(1);
  }
  initialize_labels(labels, samples_per_class);
  for (i = 0; i < total; i++) {
    make_word(words + (size_t)i * CODE_BYTES, clean,
              labels[i] == 0U ? kind0 : kind1);
  }

  for (i = 0; i < 2000U; i++) {
    const uint64_t index = (uint64_t)xorshift32(&label_rng_state) % total;
    fresh_blind(blind);
    output_sink ^=
        (uint32_t)bch_decode_blinded(decoded, DATA_BYTES,
                                     words + (size_t)index * CODE_BYTES, blind);
  }
  for (i = 0; i < total; i++) {
    const unsigned int label = labels[i];
    uint64_t begin;
    uint64_t end;
    int result;
    fresh_blind(blind);
    begin = ticks();
    result = bch_decode_blinded(decoded, DATA_BYTES,
                                words + (size_t)i * CODE_BYTES, blind);
    end = ticks();
    observations[i] = end - begin;
    output_sink ^= (uint32_t)result ^ decoded[0];
    update(&groups[label], (long double)observations[i]);
  }

  {
    const long double var0 = variance(&groups[0]);
    const long double var1 = variance(&groups[1]);
    const long double denominator =
        sqrtl(var0 / groups[0].n + var1 / groups[1].n);
    const long double welch = (groups[0].mean - groups[1].mean) / denominator;
    printf("%s,%s,%llu,%.6Lf,%.6Lf,%.6Lf,%.6Lf,%.6Lf\n", LABEL, name,
           (unsigned long long)samples_per_class, groups[0].mean,
           groups[1].mean, sqrtl(var0), sqrtl(var1), welch);
  }
  for (i = 0; i < total; i++) {
    fprintf(raw, "%s,%s,%llu,%u,%llu,fresh,%s\n", LABEL, name,
            (unsigned long long)i, (unsigned int)labels[i],
            (unsigned long long)observations[i],
            kind_name(labels[i] == 0U ? kind0 : kind1));
  }
  fflush(raw);
  free(observations);
  free(words);
  free(labels);
}

static int configure_dit(void) {
#if defined(ENABLE_DIT) && defined(DISABLE_DIT)
#error "ENABLE_DIT and DISABLE_DIT are mutually exclusive"
#endif
#if defined(ENABLE_DIT) || defined(DISABLE_DIT)
#if !defined(__aarch64__)
#error "DIT control is available only in this AArch64 campaign"
#else
  uint64_t dit_state;
#ifdef ENABLE_DIT
  __asm__ volatile("msr DIT, #1\n\tisb\n\tmrs %0, DIT"
                   : "=r"(dit_state)
                   :
                   : "memory");
  if ((dit_state & (UINT64_C(1) << 24)) == 0U) {
    fputs("failed to enable PSTATE.DIT\n", stderr);
    return -1;
  }
#else
  __asm__ volatile("msr DIT, #0\n\tisb\n\tmrs %0, DIT"
                   : "=r"(dit_state)
                   :
                   : "memory");
  if ((dit_state & (UINT64_C(1) << 24)) != 0U) {
    fputs("failed to disable PSTATE.DIT\n", stderr);
    return -1;
  }
#endif
#endif
#endif
  return 0;
}

int main(int argc, char **argv) {
  uint8_t message[DATA_BYTES];
  uint8_t clean[CODE_BYTES];
  uint64_t samples = 100000U;
  uint32_t seed = UINT32_C(1);
  FILE *raw;
  unsigned int i;

  if (argc < 2 || argc > 4) {
    fprintf(stderr, "usage: %s raw.csv [samples_per_class [seed]]\n", argv[0]);
    return 2;
  }
  if (argc >= 3) {
    samples = strtoull(argv[2], NULL, 10);
  }
  if (argc == 4) {
    seed = (uint32_t)strtoul(argv[3], NULL, 0);
  }
  if (samples < 2U || seed == 0U) {
    fputs("samples must be at least two and seed must be nonzero\n", stderr);
    return 2;
  }
  label_rng_state = UINT32_C(0x8f6a5d39) ^ seed * UINT32_C(0x9e3779b9);
  input_rng_state = UINT32_C(0xd1b54a35) ^ seed * UINT32_C(0x85ebca6b);
  blind_rng_state = UINT32_C(0x31b7c4e2) ^ seed * UINT32_C(0xc2b2ae35);
  if (label_rng_state == 0U || input_rng_state == 0U || blind_rng_state == 0U) {
    fputs("derived zero RNG state\n", stderr);
    return 2;
  }
  if (configure_dit() != 0) {
    return 2;
  }
  for (i = 0; i < DATA_BYTES; i++) {
    message[i] = (uint8_t)(17U + 29U * i);
  }
  if (bch_encode(clean, message, DATA_BYTES) != 0) {
    return 1;
  }
  raw = fopen(argv[1], "w");
  if (raw == NULL) {
    perror("open raw output");
    return 2;
  }
  fputs("variant,pair,sequence,label,ticks,blind_mode,input_class\n", raw);
  puts("variant,pair,n_per_class,mean0_ticks,mean1_ticks,sd0_ticks,sd1_ticks,welch_t");
  run_pair(raw, "fresh:random-half-vs-random-half-control", WORD_HALF,
           WORD_HALF, samples, clean);
  run_pair(raw, "fresh:clean-vs-random-uniform", WORD_CLEAN, WORD_UNIFORM,
           samples, clean);
  run_pair(raw, "fresh:clean-vs-random-quarter", WORD_CLEAN, WORD_QUARTER,
           samples, clean);
  run_pair(raw, "fresh:clean-vs-random-half", WORD_CLEAN, WORD_HALF, samples,
           clean);
  run_pair(raw, "fresh:clean-vs-random-three-quarter", WORD_CLEAN,
           WORD_THREE_QUARTER, samples, clean);
  if (fclose(raw) != 0) {
    perror("close raw output");
    return 2;
  }
  return 0;
}
