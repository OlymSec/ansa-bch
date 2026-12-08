#include "ansa_bch.h"

#include <math.h>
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
#define bch_encode ansa1_bch38429_encode
#define bch_decode_plain ansa1_bch38429_decode_checked
#define bch_decode_blinded ansa1_bch38429_decode_blinded
#elif ANSA_VARIANT == 2
#define LABEL "ANSA2"
#define DATA_BYTES ANSA2_BCH_DATA_BYTES
#define CODE_BYTES ANSA2_BCH_CODE_BYTES
#define CODE_BITS ANSA2_BCH_CODE_BITS
#define BLIND_BYTES ANSA2_BCH_BLIND_BYTES
#define BCH_T ANSA2_BCH_T
#define bch_encode ansa2_bch38429_encode
#define bch_decode_plain ansa2_bch38429_decode_checked
#define bch_decode_blinded ansa2_bch38429_decode_blinded
#elif ANSA_VARIANT == 3
#define LABEL "ANSA1536"
#define DATA_BYTES ANSA3_BCH_DATA_BYTES
#define CODE_BYTES ANSA3_BCH_CODE_BYTES
#define CODE_BITS ANSA3_BCH_CODE_BITS
#define BLIND_BYTES ANSA3_BCH_BLIND_BYTES
#define BCH_T ANSA3_BCH_T
#define bch_encode ansa3_bch32043_encode
#define bch_decode_plain ansa3_bch32043_decode_checked
#define bch_decode_blinded ansa3_bch32043_decode_blinded
#else
#error "ANSA_VARIANT must be 1, 2, or 3"
#endif

typedef struct {
  uint64_t n;
  long double mean;
  long double m2;
} stats;

static uint32_t label_rng_state = UINT32_C(0x8f6a5d39);
static uint32_t blind_rng_state = UINT32_C(0x31b7c4e2);
static volatile uint32_t output_sink;

static uint32_t xorshift32(uint32_t *state) {
  uint32_t x = *state;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  *state = x;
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

static void update(stats *s, long double x) {
  const long double delta = x - s->mean;
  s->n++;
  s->mean += delta / (long double)s->n;
  s->m2 += delta * (x - s->mean);
}

static long double variance(const stats *s) {
  return s->m2 / (long double)(s->n - 1U);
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
    const unsigned int weight = BCH_T + (pattern - 3U);
    for (j = 0; j < weight; j++) {
      flip(out, (11U + 37U * j) % CODE_BITS);
    }
  }
}

static void fresh_blind(uint8_t blind[BLIND_BYTES], int randomize_coordinate) {
  unsigned int i;
  uint32_t distance;
  for (i = 0; i < BLIND_BYTES; i++) {
    blind[i] = (uint8_t)xorshift32(&blind_rng_state);
  }
  distance = 0U;
  if (randomize_coordinate) {
    do {
      distance = xorshift32(&blind_rng_state) & 0x1ffU;
    } while (distance >= CODE_BITS);
  }
  blind[DATA_BYTES] = (uint8_t)distance;
  blind[DATA_BYTES + 1U] = (uint8_t)(distance >> 8);
}

static void run_pair(const char *name, unsigned int pattern0,
                     unsigned int pattern1, uint64_t samples_per_class,
                     const uint8_t clean[CODE_BYTES], int blinded,
                     int vary_blind, int randomize_coordinate, FILE *raw) {
  stats groups[2] = {{0, 0, 0}, {0, 0, 0}};
  uint8_t words[2][CODE_BYTES];
  uint8_t blind[BLIND_BYTES];
  uint8_t decoded[DATA_BYTES];
  uint8_t *labels;
  uint64_t *observations;
  uint64_t total = 2U * samples_per_class;
  uint64_t i;

  make_word(words[0], clean, pattern0);
  make_word(words[1], clean, pattern1);
  fresh_blind(blind, randomize_coordinate);
  labels = malloc((size_t)total);
  if (labels == NULL) {
    fputs("label allocation failed\n", stderr);
    exit(1);
  }
  observations = malloc((size_t)total * sizeof(*observations));
  if (observations == NULL) {
    free(labels);
    fputs("observation allocation failed\n", stderr);
    exit(1);
  }
  for (i = 0; i < total; i++) {
    labels[i] = (uint8_t)(i >= samples_per_class);
  }
  for (i = total - 1U; i > 0U; i--) {
    const uint64_t j = (uint64_t)xorshift32(&label_rng_state) % (i + 1U);
    const uint8_t tmp = labels[i];
    labels[i] = labels[j];
    labels[j] = tmp;
  }

  for (i = 0; i < 2000U; i++) {
    const unsigned int group = xorshift32(&label_rng_state) & 1U;
    if (vary_blind) {
      fresh_blind(blind, randomize_coordinate);
    }
    if (blinded) {
      output_sink ^=
          (uint32_t)bch_decode_blinded(decoded, DATA_BYTES, words[group], blind);
    } else {
      output_sink ^= (uint32_t)bch_decode_plain(decoded, DATA_BYTES, words[group]);
    }
  }

  for (i = 0; i < total; i++) {
    const unsigned int group = labels[i];
    uint64_t begin;
    uint64_t end;
    int result;

    if (vary_blind) {
      fresh_blind(blind, randomize_coordinate);
    }
    begin = ticks();
    if (blinded) {
      result = bch_decode_blinded(decoded, DATA_BYTES, words[group], blind);
    } else {
      result = bch_decode_plain(decoded, DATA_BYTES, words[group]);
    }
    end = ticks();
    observations[i] = end - begin;
    output_sink ^= (uint32_t)result ^ decoded[0];
    update(&groups[group], (long double)observations[i]);
  }

  {
    const long double v0 = variance(&groups[0]);
    const long double v1 = variance(&groups[1]);
    const long double denom = sqrtl(v0 / (long double)groups[0].n +
                                    v1 / (long double)groups[1].n);
    const long double t = (groups[0].mean - groups[1].mean) / denom;
    printf("%s,%s,%llu,%.6Lf,%.6Lf,%.6Lf,%.6Lf,%.6Lf\n", LABEL, name,
           (unsigned long long)samples_per_class, groups[0].mean,
           groups[1].mean, sqrtl(v0), sqrtl(v1), t);
  }
  if (raw != NULL) {
    for (i = 0; i < total; i++) {
      fprintf(raw, "%s,%s,%llu,%u,%llu,%s\n", LABEL, name,
              (unsigned long long)i, (unsigned int)labels[i],
              (unsigned long long)observations[i],
              blinded ? (vary_blind ? "fresh" : "fixed") : "plain");
    }
    fflush(raw);
  }
  free(observations);
  free(labels);
}

int main(int argc, char **argv) {
  uint8_t message[DATA_BYTES];
  uint8_t clean[CODE_BYTES];
  uint64_t samples = 50000U;
  FILE *raw = NULL;
  unsigned int i;

  if (argc > 3) {
    fprintf(stderr, "usage: %s [samples_per_class [raw.csv]]\n", argv[0]);
    return 2;
  }
  if (argc >= 2) {
    samples = strtoull(argv[1], NULL, 10);
    if (samples < 2U) {
      fputs("samples_per_class must be at least 2\n", stderr);
      return 2;
    }
  }
  if (argc == 3) {
    raw = fopen(argv[2], "w");
    if (raw == NULL) {
      perror("open raw output");
      return 2;
    }
    fputs("variant,pair,sequence,label,ticks,blind_mode\n", raw);
  }
#if defined(ENABLE_DIT) && defined(DISABLE_DIT)
#error "ENABLE_DIT and DISABLE_DIT are mutually exclusive"
#endif
#if defined(ENABLE_DIT) || defined(DISABLE_DIT)
#if !defined(__aarch64__)
#error "DIT control is only valid for AArch64"
#else
  {
    uint64_t dit_state;
#ifdef ENABLE_DIT
    __asm__ volatile("msr DIT, #1\n\tisb\n\tmrs %0, DIT"
                     : "=r"(dit_state)
                     :
                     : "memory");
    if ((dit_state & (UINT64_C(1) << 24)) == 0U) {
      fputs("failed to enable PSTATE.DIT\n", stderr);
      return 2;
    }
#else
    __asm__ volatile("msr DIT, #0\n\tisb\n\tmrs %0, DIT"
                     : "=r"(dit_state)
                     :
                     : "memory");
    if ((dit_state & (UINT64_C(1) << 24)) != 0U) {
      fputs("failed to disable PSTATE.DIT\n", stderr);
      return 2;
    }
#endif
  }
#endif
#endif
  for (i = 0; i < DATA_BYTES; i++) {
    message[i] = (uint8_t)(17U + 29U * i);
  }
  if (bch_encode(clean, message, DATA_BYTES) != 0) {
    return 1;
  }

  puts("variant,pair,n_per_class,mean0_ticks,mean1_ticks,sd0_ticks,sd1_ticks,welch_t");
  run_pair("blinded-fresh:same-clean-control", 0U, 0U, samples, clean, 1, 1,
           1, raw);
  run_pair("blinded-fresh:clean-vs-one-at-0", 0U, 1U, samples, clean, 1, 1,
           1, raw);
  run_pair("blinded-fresh:one-at-0-vs-one-at-510", 1U, 2U, samples, clean, 1,
           1, 1, raw);
  run_pair("blinded-fresh:t-vs-t-plus-1", 3U, 4U, samples, clean, 1, 1, 1,
           raw);
  run_pair("blinded-fresh-no-coordinate:clean-vs-one-at-0", 0U, 1U, samples,
           clean, 1, 1, 0, raw);
  run_pair("blinded-fixed:clean-vs-one-at-0", 0U, 1U, samples, clean, 1, 0,
           0, raw);
  run_pair("plain:clean-vs-one-at-0", 0U, 1U, samples, clean, 0, 0, 0, raw);
  if (raw != NULL && fclose(raw) != 0) {
    perror("close raw output");
    return 2;
  }
  return 0;
}
