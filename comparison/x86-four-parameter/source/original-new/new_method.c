#include "new_method.h"

#include "wsr-full/bch.h"

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define BCH_N 511U
#define BCH_M 9U
#define ENCODER_WORDS ((MAX_ERROR * BCH_M + 31U) / 32U)
#define SYNDROME_WORDS ((ECC_BITS + 31U) / 32U)
#define BCH_SYNDROMES (2U * MAX_ERROR)
#define ACTIVE_BITS (8U * DATA_LEN + ECC_BITS)
#define SHORTENED_BITS (BCH_N - ACTIVE_BITS)
#define ECC_UNUSED_BITS (8U * ECC_LEN - ECC_BITS)

extern uint16_t a_pow_tab[512];
extern uint32_t mod8_tab[];

static void secure_clean(void *ptr, size_t size) {
  typedef void *(*memset_fn)(void *, int, size_t);
  static memset_fn volatile clean = memset;

  clean(ptr, 0, size);
}

static int random_fill(void *out, size_t size) {
#if defined(__APPLE__)
  arc4random_buf(out, size);
  return 0;
#else
  return getentropy(out, size);
#endif
}

static uint32_t ct_nonzero(uint32_t x) {
  return (x | (0U - x)) >> 31;
}

static uint32_t ct_zero(uint32_t x) {
  return ct_nonzero(x) ^ 1U;
}

static uint32_t ct_equal(uint32_t x, uint32_t y) {
  return ct_zero(x ^ y);
}

static uint32_t ct_less(uint32_t x, uint32_t y) {
  return (x - y) >> 31;
}

static uint32_t ct_mask(uint32_t bit) {
  uint32_t mask;
  const uint32_t normalized = bit & 1U;

#if defined(__aarch64__)
  __asm__ volatile("neg %w0, %w1" : "=r"(mask) : "r"(normalized));
#elif defined(__x86_64__) || defined(__i386__)
  mask = normalized;
  __asm__ volatile("neg %0" : "+r"(mask) : : "cc");
#else
  {
    volatile uint32_t opaque = normalized;
    mask = 0U - opaque;
  }
#endif
  return mask;
}

static uint32_t ct_select(uint32_t old_value, uint32_t new_value,
                          uint32_t select_new) {
  const uint32_t mask = ct_mask(select_new);
  return old_value ^ (mask & (old_value ^ new_value));
}

static uint32_t reduce_mod_511(uint32_t x) {
  uint32_t ge;

  x = (x & BCH_N) + (x >> BCH_M);
  x = (x & BCH_N) + (x >> BCH_M);
  ge = ct_less(x, BCH_N) ^ 1U;
  x -= BCH_N & ct_mask(ge);
  ge = ct_less(x, BCH_N) ^ 1U;
  x -= BCH_N & ct_mask(ge);
  return x;
}

static uint16_t gf_mul(uint32_t a, uint32_t b) {
  uint32_t result = 0;
  unsigned int i;

  a &= 0x1ffU;
  b &= 0x1ffU;
  for (i = 0; i < BCH_M; i++) {
    result ^= a & ct_mask(b & 1U);
    b >>= 1;
    a = (a << 1) ^ (0x211U & ct_mask(a >> (BCH_M - 1U)));
    a &= 0x1ffU;
  }
  return (uint16_t)(result & 0x1ffU);
}

static uint16_t gf_square(uint32_t a) {
  uint32_t high;

  a &= BCH_N;
  a = (a | (a << 8)) & 0x00ff00ffU;
  a = (a | (a << 4)) & 0x0f0f0f0fU;
  a = (a | (a << 2)) & 0x33333333U;
  a = (a | (a << 1)) & 0x55555555U;
  high = a >> BCH_M;
  a = (a & BCH_N) ^ high ^ (high << 4);
  high = a >> BCH_M;
  a = (a & BCH_N) ^ high ^ (high << 4);
  return (uint16_t)(a & BCH_N);
}

static uint16_t gf_mul_alpha_pow(uint32_t a, unsigned int exponent) {
  uint64_t value = (uint64_t)(a & BCH_N) << exponent;
  unsigned int i;

  for (i = 0; i < (MAX_ERROR + 4U) / 5U; i++) {
    const uint64_t high = value >> BCH_M;
    value = (value & BCH_N) ^ high ^ (high << 4);
  }
  return (uint16_t)(value & BCH_N);
}

static uint16_t gf_inv(uint32_t a) {
  uint16_t a3;
  uint16_t a15;
  uint16_t a255;
  uint16_t result;
  unsigned int i;

  result = gf_square(a);
  a3 = gf_mul(result, a);
  result = gf_square(a3);
  result = gf_square(result);
  a15 = gf_mul(result, a3);
  result = a15;
  for (i = 0; i < 4U; i++) {
    result = gf_square(result);
  }
  a255 = gf_mul(result, a15);
  return gf_square(a255);
}

static uint32_t ct_load(const uint32_t *array, size_t length,
                        uint32_t index) {
  uint32_t result = 0;
  size_t i;

  for (i = 0; i < length; i++) {
    result |= array[i] & ct_mask(ct_equal((uint32_t)i, index));
  }
  return result;
}

static void fixed_mod8_lookup(uint32_t out[ENCODER_WORDS], uint32_t index) {
  unsigned int bit;
  unsigned int word;

  memset(out, 0, ENCODER_WORDS * sizeof(out[0]));
  for (bit = 0; bit < 8U; bit++) {
    const uint32_t mask = ct_mask((index >> bit) & 1U);
    const uint32_t row = 1U << bit;

    for (word = 0; word < ENCODER_WORDS; word++) {
      out[word] ^= mod8_tab[row * ENCODER_WORDS + word] & mask;
    }
  }
}

static void fixed_encode_words(uint32_t ecc[ENCODER_WORDS],
                               const uint8_t data[DATA_LEN]) {
  uint32_t table_value[ENCODER_WORDS];
  unsigned int position;

  memset(ecc, 0, ENCODER_WORDS * sizeof(ecc[0]));
  for (position = 0; position < DATA_LEN; position++) {
    const uint32_t index =
        ((ecc[0] >> 24) ^ (uint32_t)data[position]) & 0xffU;
    unsigned int word;

    fixed_mod8_lookup(table_value, index);
    for (word = 0; word + 1U < ENCODER_WORDS; word++) {
      ecc[word] =
          ((ecc[word] << 8) | (ecc[word + 1U] >> 24)) ^
          table_value[word];
    }
    ecc[ENCODER_WORDS - 1U] =
        (ecc[ENCODER_WORDS - 1U] << 8) ^
        table_value[ENCODER_WORDS - 1U];
  }
  secure_clean(table_value, sizeof(table_value));
}

int new_method_encode(uint8_t codeword[CODE_LEN],
                      const uint8_t data[DATA_LEN]) {
  uint32_t ecc[ENCODER_WORDS];
  unsigned int i;

  fixed_encode_words(ecc, data);
  memcpy(codeword, data, DATA_LEN);
  memset(codeword + DATA_LEN, 0, CODE_LEN - DATA_LEN);
  for (i = 0; i < ECC_LEN; i++) {
    codeword[DATA_LEN + i] =
        (uint8_t)(ecc[i >> 2] >> (24U - 8U * (i & 3U)));
  }
  secure_clean(ecc, sizeof(ecc));
  return 0;
}

static void compute_syndromes(uint32_t ecc[ENCODER_WORDS],
                              uint32_t syndromes[BCH_SYNDROMES]) {
  int remaining = ECC_BITS;
  unsigned int word;

  memset(syndromes, 0, BCH_SYNDROMES * sizeof(syndromes[0]));
  for (word = 0; word < SYNDROME_WORDS; word++) {
    const uint32_t poly = ecc[word];
    const unsigned int start_bit =
        (remaining > 32) ? 0U : (unsigned int)(32 - remaining);
    unsigned int bit;

    remaining -= 32;
    for (bit = start_bit; bit < 32U; bit++) {
      const uint32_t bit_set = (poly >> bit) & 1U;
      const uint32_t exponent = (uint32_t)(remaining + (int)bit);
      unsigned int j;

      for (j = 0; j < BCH_SYNDROMES; j += 2U) {
        const uint32_t index = reduce_mod_511((j + 1U) * exponent);
        syndromes[j] ^=
            ((uint32_t)a_pow_tab[index]) & ct_mask(bit_set);
      }
    }
  }
  for (word = 0; word < MAX_ERROR; word++) {
    syndromes[2U * word + 1U] = gf_square(syndromes[word]);
  }
}

static uint16_t alpha_pow_secret(uint32_t exponent) {
  uint32_t result = 1U;
  uint32_t base = 2U;
  uint32_t product = 0;
  unsigned int i;

  for (i = 0; i < BCH_M; i++) {
    product = gf_mul(result, base);
    result = ct_select(result, product, (exponent >> i) & 1U);
    base = gf_square(base);
  }
  secure_clean(&base, sizeof(base));
  secure_clean(&product, sizeof(product));
  secure_clean(&exponent, sizeof(exponent));
  return (uint16_t)result;
}

static void rotate_syndromes(uint32_t syndromes[BCH_SYNDROMES],
                             uint32_t distance) {
  const uint32_t nonzero = ct_nonzero(distance);
  const uint32_t inverse = (BCH_N - distance) & ct_mask(nonzero);
  const uint32_t step = alpha_pow_secret(inverse);
  uint32_t factor = step;
  unsigned int i;

  for (i = 0; i < BCH_SYNDROMES; i++) {
    syndromes[i] = gf_mul(syndromes[i], factor);
    factor = gf_mul(factor, step);
  }
  secure_clean(&factor, sizeof(factor));
  secure_clean(&distance, sizeof(distance));
}

static int compute_locator(const uint32_t syndromes[BCH_SYNDROMES],
                           uint32_t locator[MAX_ERROR + 1U],
                           uint32_t *degree) {
  uint32_t previous[2U * MAX_ERROR + 1U] = {0};
  uint32_t saved[2U * MAX_ERROR + 1U] = {0};
  uint32_t update[MAX_ERROR + 1U] = {0};
  uint32_t discrepancy = syndromes[0];
  uint32_t temporary = 0;
  uint32_t previous_discrepancy = 1;
  uint32_t factor = 0;
  uint32_t locator_degree = 0;
  uint32_t previous_degree = 1;
  int previous_index = -1;
  int result;
  unsigned int i;

  memset(locator, 0, (MAX_ERROR + 1U) * sizeof(locator[0]));
  previous[0] = 1;
  locator[0] = 1;

  for (i = 0; i < MAX_ERROR; i++) {
    const uint32_t in_bounds = ct_less(locator_degree, MAX_ERROR + 1U);
    const uint32_t discrepancy_nonzero =
        ct_nonzero(discrepancy) & in_bounds;
    const int shift =
        (int)(((uint32_t)((int)(2U * i) - previous_index)) &
              ct_mask(discrepancy_nonzero));
    uint32_t replace_previous;
    unsigned int j;

    for (j = 0; j <= MAX_ERROR; j++) {
      const uint32_t active = ct_less(j, locator_degree + 1U);
      saved[j] = ct_select(saved[j], locator[j],
                           discrepancy_nonzero & active);
    }

    factor = ct_select(
        factor, gf_mul(discrepancy, gf_inv(previous_discrepancy)),
        discrepancy_nonzero);

    for (j = 0; j <= MAX_ERROR; j++) {
      const uint32_t active =
          ct_less(j, previous_degree + 1U) & discrepancy_nonzero;
      update[j] = gf_mul(factor, previous[j]) & ct_mask(active);
    }
    for (j = 0; j <= MAX_ERROR; j++) {
      uint32_t value = locator[j];
      unsigned int k;

      for (k = 0; k <= MAX_ERROR; k++) {
        const uint32_t destination = (uint32_t)((int)k + shift);
        value ^= update[k] & ct_mask(ct_equal(j, destination));
      }
      locator[j] = value;
    }

    temporary = (previous_degree - 1U + (uint32_t)shift) &
                ct_mask(discrepancy_nonzero);
    replace_previous =
        ct_less(locator_degree, temporary) & discrepancy_nonzero;
    previous_degree = ct_select(previous_degree, locator_degree + 1U,
                                replace_previous);
    for (j = 0; j <= MAX_ERROR; j++) {
      const uint32_t active = ct_less(j, locator_degree + 1U);
      previous[j] = ct_select(previous[j], saved[j],
                              replace_previous & active);
    }
    locator_degree =
        ct_select(locator_degree, temporary, replace_previous);
    previous_discrepancy = ct_select(previous_discrepancy, discrepancy,
                                     replace_previous);
    previous_index = (int)ct_select((uint32_t)previous_index, 2U * i,
                                    replace_previous);

    replace_previous = ct_less(i, MAX_ERROR - 1U) & in_bounds;
    discrepancy = ct_select(
        discrepancy,
        (i < MAX_ERROR - 1U) ? syndromes[2U * i + 2U] : 0U,
        replace_previous);
    locator_degree++;
    for (j = 1; j <= MAX_ERROR; j++) {
      const uint32_t active =
          ct_less(j, locator_degree) & replace_previous;
      const uint32_t syndrome_index =
          (j <= 2U * i + 2U) ? (2U * i + 2U - j) : 0U;
      const uint32_t syndrome_value = syndromes[syndrome_index];
      const uint32_t locator_value = locator[j];
      const uint32_t nonzero = ct_nonzero(locator_value) &
                               ct_nonzero(syndrome_value) & active;

      discrepancy ^=
          gf_mul(locator_value, syndrome_value) & ct_mask(nonzero);
    }
    locator_degree--;
  }

  *degree = locator_degree;
  result = (int)ct_select(locator_degree, (uint32_t)-1,
                          ct_less(MAX_ERROR, locator_degree));
  secure_clean(previous, sizeof(previous));
  secure_clean(saved, sizeof(saved));
  secure_clean(update, sizeof(update));
  secure_clean(&discrepancy, sizeof(discrepancy));
  secure_clean(&temporary, sizeof(temporary));
  secure_clean(&previous_discrepancy, sizeof(previous_discrepancy));
  secure_clean(&factor, sizeof(factor));
  secure_clean(&locator_degree, sizeof(locator_degree));
  secure_clean(&previous_degree, sizeof(previous_degree));
  secure_clean(&previous_index, sizeof(previous_index));
  return result;
}

static int chien_collect(const uint32_t locator[MAX_ERROR + 1U], int degree,
                         uint8_t errors[CODE_LEN]) {
  uint16_t terms[MAX_ERROR + 1U] = {0};
  const uint32_t degree_as_u32 = (uint32_t)degree;
  const uint32_t degree_valid = (degree_as_u32 >> 31) ^ 1U;
  const uint32_t bounded_degree = degree_as_u32 & ct_mask(degree_valid);
  const uint32_t constant = locator[0];
  const uint32_t leading =
      ct_load(locator, MAX_ERROR + 1U, bounded_degree);
  const uint32_t inverse_leading = gf_inv(leading);
  const uint32_t leading_nonzero = ct_nonzero(leading);
  const uint32_t initial =
      gf_mul(constant, inverse_leading) &
      ct_mask(ct_nonzero(constant) & leading_nonzero);
  uint32_t count = 0;
  uint32_t stopped = 0;
  unsigned int i;

  memset(errors, 0, CODE_LEN);
  for (i = 1; i <= MAX_ERROR; i++) {
    const uint32_t active = ct_less(i, bounded_degree) & degree_valid;
    const uint32_t is_leading =
        ct_equal(i, bounded_degree) & degree_valid;
    const uint32_t coefficient = locator[i];
    const uint32_t nonzero = ct_nonzero(coefficient) & active;
    const uint32_t normalized =
        gf_mul(coefficient, inverse_leading) &
        ct_mask(nonzero & leading_nonzero);

    terms[i] = (uint16_t)(gf_mul_alpha_pow(normalized, i) ^
                          (a_pow_tab[i] & ct_mask(is_leading)));
  }

  for (i = 1; i <= BCH_N; i++) {
    const uint32_t converted = i - 1U;
    const uint8_t bit = (uint8_t)(1U << (7U - (converted & 7U)));
    uint32_t value = initial;
    uint32_t root;
    unsigned int j;

    for (j = 1; j <= MAX_ERROR; j++) {
      value ^= terms[j];
    }
    root = ct_zero(value) & (stopped ^ 1U) & degree_valid;
    errors[converted >> 3] ^=
        (uint8_t)(bit & (uint8_t)ct_mask(root));
    count += root;
    stopped |= ct_equal(count, bounded_degree) & root;
    for (j = 1; j <= MAX_ERROR; j++) {
      terms[j] = gf_mul_alpha_pow(terms[j], j);
    }
  }
  errors[CODE_LEN - 1U] &= 0xfeU;
  secure_clean(terms, sizeof(terms));
  secure_clean(&stopped, sizeof(stopped));
  secure_clean(&degree, sizeof(degree));
  return (int)(count &
               ct_mask(ct_equal(count, bounded_degree) & degree_valid));
}

static void rotate_stage(uint8_t out[CODE_LEN], const uint8_t in[CODE_LEN],
                         uint32_t distance, uint32_t select_rotation) {
  const uint32_t mask = ct_mask(select_rotation);
  uint32_t source_index = BCH_N - distance;
  uint32_t out_byte;

  for (out_byte = 0; out_byte < CODE_LEN; out_byte++) {
    const uint32_t original = in[out_byte];
    uint32_t rotated;

    if (source_index <= BCH_N - 8U) {
      const uint32_t source_byte = source_index >> 3;
      const uint32_t offset = source_index & 7U;

      rotated = (uint32_t)in[source_byte] << offset;
      if (offset != 0U) {
        rotated |= (uint32_t)in[source_byte + 1U] >> (8U - offset);
      }
    } else {
      const uint32_t offset = source_index - (BCH_N & ~7U);
      const uint32_t tail = BCH_N - source_index;

      rotated = (uint32_t)(in[CODE_LEN - 1U] & 0xfeU) << offset;
      rotated |= (uint32_t)in[0] >> tail;
    }
    out[out_byte] =
        (uint8_t)(original ^ ((original ^ rotated) & mask));
    source_index += 8U;
    if (source_index >= BCH_N) {
      source_index -= BCH_N;
    }
  }
  out[CODE_LEN - 1U] &= 0xfeU;
}

static void rotate_secret(uint8_t out[CODE_LEN], const uint8_t in[CODE_LEN],
                          uint32_t distance) {
  uint8_t state0[CODE_LEN];
  uint8_t state1[CODE_LEN];
  uint8_t *source = state0;
  uint8_t *destination = state1;
  unsigned int stage;

  memcpy(state0, in, sizeof(state0));
  state0[CODE_LEN - 1U] &= 0xfeU;
  for (stage = 0; stage < BCH_M; stage++) {
    uint8_t *temporary;

    rotate_stage(destination, source, 1U << stage,
                 (distance >> stage) & 1U);
    temporary = source;
    source = destination;
    destination = temporary;
  }
  memcpy(out, source, CODE_LEN);
  secure_clean(state0, sizeof(state0));
  secure_clean(state1, sizeof(state1));
  secure_clean(&distance, sizeof(distance));
}

static int decode_core_unshifted(uint8_t data[DATA_LEN],
                                 const uint8_t codeword[CODE_LEN]) {
  uint8_t received_ecc[ECCBUF_LEN];
  uint8_t errors[CODE_LEN];
  uint32_t ecc[ENCODER_WORDS];
  uint32_t syndromes[BCH_SYNDROMES];
  uint32_t locator[MAX_ERROR + 1U];
  uint32_t degree = 0;
  uint32_t prefix_bad = 0;
  uint32_t padding_bad;
  uint32_t valid;
  int locator_degree;
  int roots;
  unsigned int i;

  memcpy(data, codeword, DATA_LEN);
  memcpy(received_ecc, codeword + DATA_LEN, ECC_LEN);
  memset(received_ecc + ECC_LEN, 0, ECCBUF_LEN - ECC_LEN);
  padding_bad = received_ecc[ECC_LEN - 1U] &
                ((1U << ECC_UNUSED_BITS) - 1U);
  received_ecc[ECC_LEN - 1U] &=
      (uint8_t)~((1U << ECC_UNUSED_BITS) - 1U);

  fixed_encode_words(ecc, data);
  prepare_ecc_buff(ecc, received_ecc);
  compute_syndromes(ecc, syndromes);
  locator_degree = compute_locator(syndromes, locator, &degree);
  roots = chien_collect(locator, locator_degree, errors);

  for (i = 0; i < SHORTENED_BITS; i++) {
    prefix_bad |=
        (errors[i >> 3] >> (7U - (i & 7U))) & 1U;
  }
  for (i = 0; i < 8U * DATA_LEN; i++) {
    const uint32_t source = SHORTENED_BITS + i;
    const uint8_t correction =
        (uint8_t)((errors[source >> 3] >> (7U - (source & 7U))) & 1U);

    data[i >> 3] ^=
        (uint8_t)(correction << (7U - (i & 7U)));
  }

  valid = (((uint32_t)locator_degree) >> 31) ^ 1U;
  valid &= ct_equal((uint32_t)roots, (uint32_t)locator_degree);
  valid &= ct_zero(prefix_bad);
  valid &= ct_zero(padding_bad);

  secure_clean(received_ecc, sizeof(received_ecc));
  secure_clean(errors, sizeof(errors));
  secure_clean(ecc, sizeof(ecc));
  secure_clean(syndromes, sizeof(syndromes));
  secure_clean(locator, sizeof(locator));
  secure_clean(&degree, sizeof(degree));
  secure_clean(&prefix_bad, sizeof(prefix_bad));
  secure_clean(&padding_bad, sizeof(padding_bad));
  secure_clean(&locator_degree, sizeof(locator_degree));
  secure_clean(&roots, sizeof(roots));
  return (int)valid - 1;
}

int new_method_decode_core(uint8_t out[DATA_LEN],
                           const uint8_t codeword[CODE_LEN]) {
  return decode_core_unshifted(out, codeword);
}

static int decode_masked(uint8_t data[DATA_LEN],
                         const uint8_t codeword[CODE_LEN],
                         uint32_t distance) {
  uint8_t received_ecc[ECCBUF_LEN];
  uint8_t shifted_errors[CODE_LEN];
  uint8_t errors[CODE_LEN];
  uint32_t ecc[ENCODER_WORDS];
  uint32_t syndromes[BCH_SYNDROMES];
  uint32_t locator[MAX_ERROR + 1U];
  uint32_t degree = 0;
  uint32_t prefix_bad = 0;
  uint32_t padding_bad;
  uint32_t inverse;
  uint32_t valid;
  int locator_degree;
  int roots;
  unsigned int i;

  memcpy(data, codeword, DATA_LEN);
  memcpy(received_ecc, codeword + DATA_LEN, ECC_LEN);
  memset(received_ecc + ECC_LEN, 0, ECCBUF_LEN - ECC_LEN);
  padding_bad = received_ecc[ECC_LEN - 1U] &
                ((1U << ECC_UNUSED_BITS) - 1U);
  received_ecc[ECC_LEN - 1U] &=
      (uint8_t)~((1U << ECC_UNUSED_BITS) - 1U);

  fixed_encode_words(ecc, data);
  prepare_ecc_buff(ecc, received_ecc);
  compute_syndromes(ecc, syndromes);
  rotate_syndromes(syndromes, distance);
  locator_degree = compute_locator(syndromes, locator, &degree);
  roots = chien_collect(locator, locator_degree, shifted_errors);

  inverse = (BCH_N - distance) & ct_mask(ct_nonzero(distance));
  rotate_secret(errors, shifted_errors, inverse);
  for (i = 0; i < SHORTENED_BITS; i++) {
    prefix_bad |=
        (errors[i >> 3] >> (7U - (i & 7U))) & 1U;
  }
  for (i = 0; i < 8U * DATA_LEN; i++) {
    const uint32_t source = SHORTENED_BITS + i;
    const uint8_t correction =
        (uint8_t)((errors[source >> 3] >> (7U - (source & 7U))) & 1U);

    data[i >> 3] ^=
        (uint8_t)(correction << (7U - (i & 7U)));
  }

  valid = (((uint32_t)locator_degree) >> 31) ^ 1U;
  valid &= ct_equal((uint32_t)roots, (uint32_t)locator_degree);
  valid &= ct_zero(prefix_bad);
  valid &= ct_zero(padding_bad);

  secure_clean(received_ecc, sizeof(received_ecc));
  secure_clean(shifted_errors, sizeof(shifted_errors));
  secure_clean(errors, sizeof(errors));
  secure_clean(ecc, sizeof(ecc));
  secure_clean(syndromes, sizeof(syndromes));
  secure_clean(locator, sizeof(locator));
  secure_clean(&degree, sizeof(degree));
  secure_clean(&prefix_bad, sizeof(prefix_bad));
  secure_clean(&padding_bad, sizeof(padding_bad));
  secure_clean(&inverse, sizeof(inverse));
  secure_clean(&locator_degree, sizeof(locator_degree));
  secure_clean(&roots, sizeof(roots));
  return (int)valid - 1;
}

int new_method_decode_fixed(
    uint8_t out[DATA_LEN], const uint8_t codeword[CODE_LEN],
    const uint8_t blind[NEW_METHOD_BLIND_BYTES]) {
  uint8_t mask_codeword[CODE_LEN] = {0};
  uint8_t masked_codeword[CODE_LEN];
  uint8_t masked_data[DATA_LEN];
  uint32_t raw_distance;
  uint32_t distance;
  uint32_t valid;
  uint8_t output_mask;
  int decode_result;
  int result;
  unsigned int i;

  raw_distance = (uint32_t)blind[DATA_LEN] |
                 ((uint32_t)blind[DATA_LEN + 1U] << 8);
  distance = reduce_mod_511(raw_distance);
  (void)new_method_encode(mask_codeword, blind);
  for (i = 0; i < CODE_LEN; i++) {
    masked_codeword[i] = codeword[i] ^ mask_codeword[i];
  }
  decode_result = decode_masked(masked_data, masked_codeword, distance);
  valid = (((uint32_t)decode_result) >> 31) ^ 1U;
  output_mask = (uint8_t)ct_mask(valid);
  for (i = 0; i < DATA_LEN; i++) {
    out[i] = (masked_data[i] ^ blind[i]) & output_mask;
  }
  result = (int)valid - 1;

  secure_clean(mask_codeword, sizeof(mask_codeword));
  secure_clean(masked_codeword, sizeof(masked_codeword));
  secure_clean(masked_data, sizeof(masked_data));
  secure_clean(&raw_distance, sizeof(raw_distance));
  secure_clean(&distance, sizeof(distance));
  secure_clean(&valid, sizeof(valid));
  secure_clean(&output_mask, sizeof(output_mask));
  secure_clean(&decode_result, sizeof(decode_result));
  return result;
}

int new_method_decode_fresh(uint8_t out[DATA_LEN],
                            const uint8_t codeword[CODE_LEN]) {
  uint8_t blind[NEW_METHOD_BLIND_BYTES];
  uint16_t candidate;
  int result;

  if (random_fill(blind, DATA_LEN) != 0) {
    return -1;
  }
  do {
    if (random_fill(&candidate, sizeof(candidate)) != 0) {
      secure_clean(blind, sizeof(blind));
      return -1;
    }
  } while (candidate >= 65408U);
  blind[DATA_LEN] = (uint8_t)candidate;
  blind[DATA_LEN + 1U] = (uint8_t)(candidate >> 8);
  result = new_method_decode_fixed(out, codeword, blind);
  secure_clean(blind, sizeof(blind));
  secure_clean(&candidate, sizeof(candidate));
  return result;
}
