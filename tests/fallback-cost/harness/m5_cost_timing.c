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
} stats;

static uint32_t label_rng_state;
static uint32_t blind_rng_state;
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
  uint64_t result;
  __asm__ volatile("isb\n\tmrs %0, cntvct_el0\n\tisb"
                   : "=r"(result)
                   :
                   : "memory");
  return result;
}

static uint64_t counter_frequency(void) {
  uint64_t result;
  __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(result));
  return result;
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

static void fresh_blind(uint8_t blind[BLIND_BYTES]) {
  uint32_t distance;
  unsigned int i;

  for (i = 0; i < BLIND_BYTES; i++) {
    blind[i] = (uint8_t)xorshift32(&blind_rng_state);
  }
  do {
    distance = xorshift32(&blind_rng_state) & 0x1ffU;
  } while (distance >= CODE_BITS);
  blind[DATA_BYTES] = (uint8_t)distance;
  blind[DATA_BYTES + 1U] = (uint8_t)(distance >> 8);
}

static int check_decode(const uint8_t word[CODE_BYTES],
                        const uint8_t message[DATA_BYTES]) {
  uint8_t blind[BLIND_BYTES];
  uint8_t decoded[DATA_BYTES];
  int result;

  fresh_blind(blind);
  result = bch_decode_blinded(decoded, DATA_BYTES, word, blind);
  if (result < 0 || memcmp(decoded, message, DATA_BYTES) != 0) {
    return -1;
  }
  output_sink ^= (uint32_t)result ^ decoded[0];
  return 0;
}

int main(int argc, char **argv) {
  uint8_t message[DATA_BYTES];
  uint8_t words[2][CODE_BYTES];
  uint8_t blind[BLIND_BYTES];
  uint8_t decoded[DATA_BYTES];
  stats groups[2] = {{0, 0, 0}, {0, 0, 0}};
  uint8_t *labels;
  uint64_t *observations;
  uint64_t samples = 5000U;
  uint64_t total;
  uint64_t i;
  uint64_t frequency;
  uint32_t seed = UINT32_C(0x6d5a56e9);
  FILE *raw;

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
  label_rng_state = seed ^ UINT32_C(0x8f6a5d39);
  blind_rng_state = seed ^ UINT32_C(0x31b7c4e2);

#if defined(ENABLE_DIT) && defined(DISABLE_DIT)
#error "ENABLE_DIT and DISABLE_DIT are mutually exclusive"
#endif
#if !defined(ENABLE_DIT) && !defined(DISABLE_DIT)
#error "the M5 cost campaign requires an explicit DIT state"
#endif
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

  for (i = 0; i < DATA_BYTES; i++) {
    message[i] = (uint8_t)(17U + 29U * i);
  }
  if (bch_encode(words[0], message, DATA_BYTES) != 0) {
    fputs("encoding failed\n", stderr);
    return 1;
  }
  memcpy(words[1], words[0], CODE_BYTES);
  flip(words[1], 0U);
  if (check_decode(words[0], message) != 0 ||
      check_decode(words[1], message) != 0) {
    fputs("decoder conformance check failed\n", stderr);
    return 1;
  }

  total = 2U * samples;
  labels = malloc((size_t)total);
  observations = malloc((size_t)total * sizeof(*observations));
  if (labels == NULL || observations == NULL) {
    free(labels);
    free(observations);
    fputs("sample allocation failed\n", stderr);
    return 1;
  }
  for (i = 0; i < total; i++) {
    labels[i] = (uint8_t)(i >= samples);
  }
  for (i = total - 1U; i > 0U; i--) {
    const uint64_t j = (uint64_t)xorshift32(&label_rng_state) % (i + 1U);
    const uint8_t tmp = labels[i];
    labels[i] = labels[j];
    labels[j] = tmp;
  }

  for (i = 0; i < 512U; i++) {
    const unsigned int group = xorshift32(&label_rng_state) & 1U;
    fresh_blind(blind);
    output_sink ^=
        (uint32_t)bch_decode_blinded(decoded, DATA_BYTES, words[group], blind);
  }

  raw = fopen(argv[1], "w");
  if (raw == NULL) {
    perror("open raw output");
    free(observations);
    free(labels);
    return 2;
  }
  fputs("sequence,label,ticks\n", raw);
  for (i = 0; i < total; i++) {
    const unsigned int group = labels[i];
    uint64_t begin;
    uint64_t end;
    int result;

    fresh_blind(blind);
    begin = ticks();
    result = bch_decode_blinded(decoded, DATA_BYTES, words[group], blind);
    end = ticks();
    observations[i] = end - begin;
    output_sink ^= (uint32_t)result ^ decoded[0];
    update(&groups[group], (long double)observations[i]);
    fprintf(raw, "%llu,%u,%llu\n", (unsigned long long)i, group,
            (unsigned long long)observations[i]);
  }
  if (fclose(raw) != 0) {
    perror("close raw output");
    free(observations);
    free(labels);
    return 2;
  }

  frequency = counter_frequency();
  {
    const long double v0 = variance(&groups[0]);
    const long double v1 = variance(&groups[1]);
    const long double denom = sqrtl(v0 / (long double)groups[0].n +
                                    v1 / (long double)groups[1].n);
    const long double t = (groups[0].mean - groups[1].mean) / denom;
    puts("code,pair,n_per_class,counter_hz,mean_clean_ticks,"
         "mean_one_error_ticks,sd_clean_ticks,sd_one_error_ticks,welch_t");
    printf("%s,complete-fresh:clean-vs-one-at-0,%llu,%llu,%.6Lf,%.6Lf,"
           "%.6Lf,%.6Lf,%.6Lf\n",
           LABEL, (unsigned long long)samples, (unsigned long long)frequency,
           groups[0].mean, groups[1].mean, sqrtl(v0), sqrtl(v1), t);
  }

  free(observations);
  free(labels);
  return output_sink == UINT32_C(0xffffffff);
}
