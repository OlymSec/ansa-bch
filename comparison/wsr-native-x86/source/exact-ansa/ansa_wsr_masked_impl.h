/*
 * Compile-time template for a WSR-style masked-table BCH decoder.
 *
 * The locator and Chien stages follow the ConSiBMA/log-domain structure of
 * Walters--Sinha Roy. Secret field-table and dynamic-array indices are
 * resolved by full-domain masked selection. The parity encoder is protected
 * by the same fixed-address rule so the checked decode boundary is complete.
 */

#include "ansa_wsr_masked_field.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#if !defined(ANSA_WSR_T) || !defined(ANSA_WSR_ECC_BITS) || \
    !defined(ANSA_WSR_ECC_BYTES) || !defined(ANSA_WSR_DATA_BYTES) || \
    !defined(ANSA_WSR_MOD8_TAB) || !defined(ANSA_WSR_A_POW_TAB) || \
    !defined(ANSA_WSR_ENCODE_FUNC) || !defined(ANSA_WSR_DECODE_FUNC)
#error "WSR-style BCH template parameters are not bound"
#endif

#define ANSA_WSR_FIELD_N 511U
#define ANSA_WSR_CODE_BITS 511U
#define ANSA_WSR_CODE_BYTES 64U
#define ANSA_WSR_WORDS ((ANSA_WSR_ECC_BITS + 31U) / 32U)
#define ANSA_WSR_SYNDROMES (2U * ANSA_WSR_T)

#if ANSA_WSR_DATA_BYTES * 8U + ANSA_WSR_ECC_BITS != ANSA_WSR_CODE_BITS
#error "The WSR-style instances require a full 511-coordinate codeword"
#endif

#if ANSA_WSR_ECC_BYTES != ANSA_WSR_WORDS * 4U
#error "The serialized parity must occupy complete 32-bit words"
#endif

#if defined(__GNUC__) || defined(__clang__)
#define ANSA_WSR_LOCAL_NOINLINE __attribute__((noinline))
#define ANSA_WSR_LOCAL_OPAQUE(value) \
  __asm__ volatile("" : "+r"(value) : : "memory")
#else
#define ANSA_WSR_LOCAL_NOINLINE
#define ANSA_WSR_LOCAL_OPAQUE(value) \
  do {                               \
    volatile uint32_t copy = value; \
    value = copy;                    \
  } while (0)
#endif

static void ansa_wsr_secure_clean(void *ptr, size_t size) {
  typedef void *(*ansa_wsr_memset_fn)(void *, int, size_t);
  static ansa_wsr_memset_fn volatile secure_memset = memset;

  secure_memset(ptr, 0, size);
}

static uint32_t ansa_wsr_ct_nonzero(uint32_t x) {
  return (x | (0U - x)) >> 31;
}

static uint32_t ansa_wsr_ct_zero(uint32_t x) {
  return ansa_wsr_ct_nonzero(x) ^ 1U;
}

static uint32_t ansa_wsr_ct_eq(uint32_t x, uint32_t y) {
  return ansa_wsr_ct_zero(x ^ y);
}

static uint32_t ansa_wsr_ct_lt(uint32_t x, uint32_t y) {
  return (x - y) >> 31;
}

static uint32_t ansa_wsr_ct_mask(uint32_t bit) {
  uint32_t mask;
  const uint32_t normalized = bit & 1U;

#if defined(__aarch64__)
  __asm__ volatile("neg %w0, %w1" : "=r"(mask) : "r"(normalized));
#elif defined(__arm__)
  __asm__ volatile("rsb %0, %1, #0" : "=r"(mask) : "r"(normalized));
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

static uint32_t ansa_wsr_ct_select(uint32_t old_value, uint32_t new_value,
                                   uint32_t select_new) {
  const uint32_t mask = ansa_wsr_ct_mask(select_new);
  return old_value ^ (mask & (old_value ^ new_value));
}

static int ansa_wsr_ct_select_int(int old_value, int new_value,
                                  uint32_t select_new) {
  return (int)ansa_wsr_ct_select((uint32_t)old_value, (uint32_t)new_value,
                                 select_new);
}

static uint32_t ansa_wsr_reduce_mod_511(uint32_t x) {
  uint32_t ge;

  x = (x & ANSA_WSR_FIELD_N) + (x >> 9);
  x = (x & ANSA_WSR_FIELD_N) + (x >> 9);
  ge = ansa_wsr_ct_lt(x, ANSA_WSR_FIELD_N) ^ 1U;
  x -= ANSA_WSR_FIELD_N & ansa_wsr_ct_mask(ge);
  ge = ansa_wsr_ct_lt(x, ANSA_WSR_FIELD_N) ^ 1U;
  x -= ANSA_WSR_FIELD_N & ansa_wsr_ct_mask(ge);
  return x;
}

static ANSA_WSR_LOCAL_NOINLINE uint32_t ansa_wsr_mod8_select(
    uint32_t index, unsigned int word) {
  uint32_t selected = 0;
  unsigned int candidate;

  ANSA_WSR_LOCAL_OPAQUE(index);
  for (candidate = 0; candidate < 256U; candidate++) {
    const size_t offset =
        (size_t)candidate * (size_t)ANSA_WSR_WORDS + (size_t)word;
    selected |= ANSA_WSR_MOD8_TAB[offset] &
                ansa_wsr_ct_mask(
                    ansa_wsr_ct_eq((uint32_t)candidate, index));
  }
  return selected;
}

static ANSA_WSR_LOCAL_NOINLINE uint32_t ansa_wsr_masked_u32_read(
    const uint32_t *array, size_t size, uint32_t index) {
  uint32_t selected = 0;
  size_t candidate;

  ANSA_WSR_LOCAL_OPAQUE(index);
  for (candidate = 0; candidate < size; candidate++) {
    selected |= array[candidate] &
                ansa_wsr_ct_mask(
                    ansa_wsr_ct_eq((uint32_t)candidate, index));
  }
  return selected;
}

static ANSA_WSR_LOCAL_NOINLINE void ansa_wsr_masked_u32_write(
    uint32_t *array, size_t size, uint32_t index, uint32_t value,
    uint32_t write_flag) {
  size_t candidate;

  ANSA_WSR_LOCAL_OPAQUE(index);
  for (candidate = 0; candidate < size; candidate++) {
    const uint32_t write =
        ansa_wsr_ct_eq((uint32_t)candidate, index) & write_flag;
    array[candidate] =
        ansa_wsr_ct_select(array[candidate], value, write);
  }
}

static ANSA_WSR_LOCAL_NOINLINE uint8_t ansa_wsr_masked_data_read(
    const uint8_t data[ANSA_WSR_DATA_BYTES], uint32_t index) {
  uint8_t selected = 0;
  unsigned int candidate;

  ANSA_WSR_LOCAL_OPAQUE(index);
  for (candidate = 0; candidate < ANSA_WSR_DATA_BYTES; candidate++) {
    selected |= data[candidate] &
                (uint8_t)ansa_wsr_ct_mask(
                    ansa_wsr_ct_eq((uint32_t)candidate, index));
  }
  return selected;
}

static ANSA_WSR_LOCAL_NOINLINE void ansa_wsr_masked_data_write(
    uint8_t data[ANSA_WSR_DATA_BYTES], uint32_t index, uint8_t value) {
  unsigned int candidate;

  ANSA_WSR_LOCAL_OPAQUE(index);
  for (candidate = 0; candidate < ANSA_WSR_DATA_BYTES; candidate++) {
    data[candidate] = (uint8_t)ansa_wsr_ct_select(
        data[candidate], value,
        ansa_wsr_ct_eq((uint32_t)candidate, index));
  }
}

static void ansa_wsr_encode_words(
    uint32_t ecc[ANSA_WSR_WORDS],
    const uint8_t data[ANSA_WSR_DATA_BYTES]) {
  unsigned int position;

  memset(ecc, 0, ANSA_WSR_WORDS * sizeof(ecc[0]));
  for (position = 0; position < ANSA_WSR_DATA_BYTES; position++) {
    const uint32_t index = ((ecc[0] >> 24) ^ data[position]) & 0xffU;
    uint32_t selected[ANSA_WSR_WORDS];
    unsigned int word;

    for (word = 0; word < ANSA_WSR_WORDS; word++) {
      selected[word] = ansa_wsr_mod8_select(index, word);
    }
    for (word = 0; word + 1U < ANSA_WSR_WORDS; word++) {
      ecc[word] = ((ecc[word] << 8) | (ecc[word + 1U] >> 24)) ^
                  selected[word];
    }
    ecc[ANSA_WSR_WORDS - 1U] =
        (ecc[ANSA_WSR_WORDS - 1U] << 8) ^
        selected[ANSA_WSR_WORDS - 1U];
    ansa_wsr_secure_clean(selected, sizeof(selected));
  }
  ecc[ANSA_WSR_WORDS - 1U] &= ~1U;
}

static void ansa_wsr_store_ecc(
    uint8_t output[ANSA_WSR_ECC_BYTES],
    const uint32_t ecc[ANSA_WSR_WORDS]) {
  unsigned int word;

  for (word = 0; word < ANSA_WSR_WORDS; word++) {
    output[4U * word + 0U] = (uint8_t)(ecc[word] >> 24);
    output[4U * word + 1U] = (uint8_t)(ecc[word] >> 16);
    output[4U * word + 2U] = (uint8_t)(ecc[word] >> 8);
    output[4U * word + 3U] = (uint8_t)ecc[word];
  }
  output[ANSA_WSR_ECC_BYTES - 1U] &= 0xfeU;
}

static void ansa_wsr_load_ecc(
    uint32_t output[ANSA_WSR_WORDS],
    const uint8_t input[ANSA_WSR_ECC_BYTES]) {
  unsigned int word;

  for (word = 0; word < ANSA_WSR_WORDS; word++) {
    output[word] = ((uint32_t)input[4U * word + 0U] << 24) |
                   ((uint32_t)input[4U * word + 1U] << 16) |
                   ((uint32_t)input[4U * word + 2U] << 8) |
                   (uint32_t)input[4U * word + 3U];
  }
  output[ANSA_WSR_WORDS - 1U] &= ~1U;
}

static void ansa_wsr_compute_syndromes(
    uint32_t ecc[ANSA_WSR_WORDS],
    uint32_t syndrome[ANSA_WSR_SYNDROMES + 1U]) {
  int remaining = (int)ANSA_WSR_ECC_BITS;
  unsigned int word;

  memset(syndrome, 0,
         (ANSA_WSR_SYNDROMES + 1U) * sizeof(syndrome[0]));
  ecc[ANSA_WSR_WORDS - 1U] &= ~1U;

  for (word = 0; word < ANSA_WSR_WORDS; word++) {
    const uint32_t polynomial = ecc[word];
    const unsigned int first_bit =
        remaining > 32 ? 0U : (unsigned int)(32 - remaining);
    unsigned int bit;

    remaining -= 32;
    for (bit = first_bit; bit < 32U; bit++) {
      const uint32_t bit_set = (polynomial >> bit) & 1U;
      const uint32_t exponent = (uint32_t)(remaining + (int)bit);
      unsigned int j;

      for (j = 0; j < ANSA_WSR_SYNDROMES; j += 2U) {
        const uint32_t power = ansa_wsr_reduce_mod_511((j + 1U) * exponent);
        syndrome[j] ^=
            (uint32_t)ANSA_WSR_A_POW_TAB[power] &
            ansa_wsr_ct_mask(bit_set);
      }
    }
  }

  for (word = 0; word < ANSA_WSR_T; word++) {
    const uint32_t value = syndrome[word];
    const uint32_t exponent =
        ansa_wsr_reduce_mod_511(2U * ansa_wsr_masked_log(value));
    syndrome[2U * word + 1U] =
        ansa_wsr_masked_pow(exponent) &
        ansa_wsr_ct_mask(ansa_wsr_ct_nonzero(value));
  }
}

/* WSR ConSiBMA with fixed-size locator state and masked dynamic accesses. */
static int ansa_wsr_compute_locator(
    const uint32_t syndrome[ANSA_WSR_SYNDROMES + 1U],
    uint32_t locator[ANSA_WSR_T + 1U], uint32_t *degree) {
  uint32_t previous[2U * ANSA_WSR_T + 1U] = {0};
  uint32_t saved[2U * ANSA_WSR_T + 1U] = {0};
  uint32_t discrepancy = syndrome[0];
  uint32_t previous_discrepancy = 1U;
  uint32_t temporary = 0;
  uint32_t locator_degree = 0;
  uint32_t previous_degree = 1U;
  int previous_iteration = -1;
  unsigned int iteration;
  int result;

  memset(locator, 0, (ANSA_WSR_T + 1U) * sizeof(locator[0]));
  previous[0] = 1U;
  locator[0] = 1U;

  for (iteration = 0; iteration < ANSA_WSR_T; iteration++) {
    const uint32_t degree_in_bounds =
        ansa_wsr_ct_lt(locator_degree, ANSA_WSR_T + 1U);
    const uint32_t update_flag =
        ansa_wsr_ct_nonzero(discrepancy) & degree_in_bounds;
    const int shift =
        ((int)(2U * iteration) - previous_iteration) * (int)update_flag;
    unsigned int j;
    uint32_t replace_previous;

    for (j = 0; j <= ANSA_WSR_T; j++) {
      const uint32_t active =
          update_flag & ansa_wsr_ct_lt(j, locator_degree + 1U);
      saved[j] = ansa_wsr_ct_select(saved[j], locator[j], active);
    }

    temporary = ansa_wsr_ct_select(
        temporary,
        ansa_wsr_masked_log(discrepancy) + ANSA_WSR_FIELD_N -
            ansa_wsr_masked_log(previous_discrepancy),
        update_flag);

    for (j = 0; j <= ANSA_WSR_T; j++) {
      const uint32_t previous_value = previous[j];
      const uint32_t active =
          update_flag & ansa_wsr_ct_lt(j, previous_degree + 1U);
      const uint32_t nonzero =
          active & ansa_wsr_ct_nonzero(previous_value);
      const uint32_t logarithm =
          ansa_wsr_masked_log(previous_value) & ansa_wsr_ct_mask(nonzero);
      const uint32_t exponent =
          ansa_wsr_reduce_mod_511(temporary + logarithm);
      const uint32_t index = (uint32_t)((int)j + shift);
      uint32_t value = ansa_wsr_masked_u32_read(
          locator, ANSA_WSR_T + 1U, index);

      value ^= ansa_wsr_masked_pow(exponent) & ansa_wsr_ct_mask(nonzero);
      ansa_wsr_masked_u32_write(locator, ANSA_WSR_T + 1U, index,
                                 value, 1U);
    }

    temporary =
        (uint32_t)((int)(previous_degree - 1U) + shift);
    replace_previous =
        update_flag & ansa_wsr_ct_lt(locator_degree, temporary);
    previous_degree = ansa_wsr_ct_select(
        previous_degree, locator_degree + 1U, replace_previous);
    for (j = 0; j <= ANSA_WSR_T; j++) {
      const uint32_t active =
          replace_previous & ansa_wsr_ct_lt(j, locator_degree + 1U);
      previous[j] = ansa_wsr_ct_select(previous[j], saved[j], active);
    }
    locator_degree = ansa_wsr_ct_select(
        locator_degree, temporary, replace_previous);
    previous_discrepancy = ansa_wsr_ct_select(
        previous_discrepancy, discrepancy, replace_previous);
    previous_iteration = ansa_wsr_ct_select_int(
        previous_iteration, (int)(2U * iteration), replace_previous);

    {
      const uint32_t continue_flag =
          degree_in_bounds &
          ansa_wsr_ct_lt(iteration, ANSA_WSR_T - 1U);
      const uint32_t direct = syndrome[2U * iteration + 2U];

      discrepancy = ansa_wsr_ct_select(
          discrepancy, direct, continue_flag);
      locator_degree++;
      for (j = 1; j <= ANSA_WSR_T; j++) {
        const uint32_t syndrome_index = 2U * iteration + 2U - j;
        const uint32_t syndrome_value = ansa_wsr_masked_u32_read(
            syndrome, ANSA_WSR_SYNDROMES + 1U, syndrome_index);
        const uint32_t locator_value = locator[j];
        const uint32_t active =
            continue_flag & ansa_wsr_ct_lt(j, locator_degree);
        const uint32_t nonzero =
            active & ansa_wsr_ct_nonzero(locator_value) &
            ansa_wsr_ct_nonzero(syndrome_value);
        const uint32_t exponent = ansa_wsr_reduce_mod_511(
            ansa_wsr_masked_log(locator_value) +
            ansa_wsr_masked_log(syndrome_value));

        discrepancy ^=
            ansa_wsr_masked_pow(exponent) & ansa_wsr_ct_mask(nonzero);
      }
      locator_degree--;
    }
  }

  *degree = locator_degree;
  result = ansa_wsr_ct_select_int(
      (int)locator_degree, -1,
      ansa_wsr_ct_lt(ANSA_WSR_T, locator_degree));
  ansa_wsr_secure_clean(previous, sizeof(previous));
  ansa_wsr_secure_clean(saved, sizeof(saved));
  ansa_wsr_secure_clean(&discrepancy, sizeof(discrepancy));
  ansa_wsr_secure_clean(&previous_discrepancy,
                        sizeof(previous_discrepancy));
  ansa_wsr_secure_clean(&temporary, sizeof(temporary));
  ansa_wsr_secure_clean(&locator_degree, sizeof(locator_degree));
  ansa_wsr_secure_clean(&previous_degree, sizeof(previous_degree));
  ansa_wsr_secure_clean(&previous_iteration,
                        sizeof(previous_iteration));
  return result;
}

/* WSR log-domain Chien search over all 511 parent-code coordinates. */
static int ansa_wsr_chien_search(
    const uint32_t locator[ANSA_WSR_T + 1U],
    uint32_t roots[ANSA_WSR_T], int degree) {
  int cache[ANSA_WSR_T + 1U];
  const uint32_t degree_ok =
      ansa_wsr_ct_nonzero((uint32_t)(degree + 1));
  const uint32_t p0 = locator[0];
  const uint32_t pd = ansa_wsr_masked_u32_read(
      locator, ANSA_WSR_T + 1U, (uint32_t)degree);
  const uint32_t log_pd = ansa_wsr_masked_log(pd);
  const uint32_t syn0 =
      ansa_wsr_masked_pow(ansa_wsr_reduce_mod_511(
          ansa_wsr_masked_log(p0) + ANSA_WSR_FIELD_N - log_pd)) &
      ansa_wsr_ct_mask(ansa_wsr_ct_nonzero(p0) & degree_ok);
  const uint32_t normalization = ANSA_WSR_FIELD_N - log_pd;
  uint32_t count = 0;
  uint32_t stopped = 0;
  unsigned int i;

  memset(roots, 0, ANSA_WSR_T * sizeof(roots[0]));
  for (i = 0; i <= ANSA_WSR_T; i++) {
    const uint32_t active =
        degree_ok & ansa_wsr_ct_lt(i, (uint32_t)degree);
    const uint32_t coefficient = locator[i];
    const uint32_t nonzero =
        active & ansa_wsr_ct_nonzero(coefficient);
    const uint32_t exponent = ansa_wsr_reduce_mod_511(
        ansa_wsr_masked_log(coefficient) + normalization);

    cache[i] = ansa_wsr_ct_select_int(
        0, ansa_wsr_ct_select_int(-1, (int)exponent, nonzero), active);
  }

  for (i = 1; i <= ANSA_WSR_FIELD_N; i++) {
    uint32_t evaluation = syn0;
    unsigned int j;

    for (j = 1; j <= ANSA_WSR_T; j++) {
      const uint32_t active =
          degree_ok & ansa_wsr_ct_lt(j, (uint32_t)degree + 1U) &
          (stopped ^ 1U);
      const int logarithm = cache[j];
      const uint32_t nonzero =
          active & ansa_wsr_ct_nonzero((uint32_t)(logarithm + 1));
      const uint32_t exponent = ansa_wsr_reduce_mod_511(
          (uint32_t)((logarithm + (int)(j * i)) * (int)nonzero));

      evaluation ^=
          ansa_wsr_masked_pow(exponent) & ansa_wsr_ct_mask(nonzero);
    }

    {
      const uint32_t root =
          ansa_wsr_ct_zero(evaluation) & (stopped ^ 1U) & degree_ok;
      ansa_wsr_masked_u32_write(roots, ANSA_WSR_T, count,
                                 ANSA_WSR_FIELD_N - i, root);
      count += root;
      stopped |= ansa_wsr_ct_eq(count, (uint32_t)degree) & root;
    }
  }

  {
    const uint32_t valid =
        degree_ok & ansa_wsr_ct_eq(count, (uint32_t)degree);
    const int result = (int)(count & ansa_wsr_ct_mask(valid));
    ansa_wsr_secure_clean(cache, sizeof(cache));
    ansa_wsr_secure_clean(&count, sizeof(count));
    ansa_wsr_secure_clean(&stopped, sizeof(stopped));
    return result;
  }
}

static int ansa_wsr_decode_core(
    uint8_t data[ANSA_WSR_DATA_BYTES],
    uint32_t ecc[ANSA_WSR_WORDS]) {
  uint32_t syndrome[ANSA_WSR_SYNDROMES + 1U];
  uint32_t locator[ANSA_WSR_T + 1U];
  uint32_t roots[ANSA_WSR_T];
  uint32_t degree = 0;
  int errors;
  int root_count;
  uint32_t coordinates_valid = 1U;
  unsigned int i;
  int result;

  ansa_wsr_compute_syndromes(ecc, syndrome);
  errors = ansa_wsr_compute_locator(syndrome, locator, &degree);
  root_count = ansa_wsr_chien_search(locator, roots, errors);
  errors = ansa_wsr_ct_select_int(
      errors, -1,
      ansa_wsr_ct_eq((uint32_t)root_count, (uint32_t)errors) ^ 1U);

  for (i = 0; i < ANSA_WSR_T; i++) {
    const uint32_t error_ok =
        ansa_wsr_ct_nonzero((uint32_t)(errors + 1));
    const uint32_t active =
        error_ok & ansa_wsr_ct_lt(i, (uint32_t)errors) &
        coordinates_valid;
    const uint32_t raw = roots[i];
    const uint32_t in_bounds =
        ansa_wsr_ct_lt(raw, ANSA_WSR_CODE_BITS);
    const uint32_t accepted = active & in_bounds;
    uint32_t converted =
        ansa_wsr_ct_select(raw, ANSA_WSR_CODE_BITS - 1U - raw,
                           accepted);

    coordinates_valid &= (active & (in_bounds ^ 1U)) ^ 1U;
    errors = ansa_wsr_ct_select_int(
        errors, -1, active & (in_bounds ^ 1U));
    converted = ansa_wsr_ct_select(
        converted,
        (converted & ~7U) | (7U - (converted & 7U)), accepted);
    roots[i] = converted;
  }

  for (i = 0; i < ANSA_WSR_T; i++) {
    const uint32_t error_ok =
        ansa_wsr_ct_nonzero((uint32_t)(errors + 1));
    const uint32_t active =
        error_ok & ansa_wsr_ct_lt(i, (uint32_t)errors);
    const uint32_t bit_position = roots[i];
    const uint32_t in_data =
        active &
        ansa_wsr_ct_lt(bit_position, ANSA_WSR_DATA_BYTES * 8U);
    const uint32_t selected_position =
        ansa_wsr_ct_select(0U, bit_position, in_data);
    const uint32_t byte_index = selected_position >> 3;
    const uint32_t bit_index = bit_position & 7U;
    uint8_t value = ansa_wsr_masked_data_read(data, byte_index);

    value ^= (uint8_t)((1U << bit_index) & ansa_wsr_ct_mask(in_data));
    ansa_wsr_masked_data_write(data, byte_index, value);
  }

  result = ansa_wsr_ct_select_int(
      -74, errors,
      ansa_wsr_ct_nonzero((uint32_t)(errors + 1)) & coordinates_valid);
  ansa_wsr_secure_clean(syndrome, sizeof(syndrome));
  ansa_wsr_secure_clean(locator, sizeof(locator));
  ansa_wsr_secure_clean(roots, sizeof(roots));
  ansa_wsr_secure_clean(&degree, sizeof(degree));
  ansa_wsr_secure_clean(&errors, sizeof(errors));
  ansa_wsr_secure_clean(&root_count, sizeof(root_count));
  ansa_wsr_secure_clean(&coordinates_valid,
                        sizeof(coordinates_valid));
  return result;
}

int ANSA_WSR_ENCODE_FUNC(uint8_t codeword[ANSA_WSR_CODE_BYTES],
                         const uint8_t *msg, size_t msg_bytes) {
  uint8_t data[ANSA_WSR_DATA_BYTES];
  uint32_t ecc[ANSA_WSR_WORDS];

  if (codeword == NULL || msg == NULL || msg_bytes == 0U ||
      msg_bytes > ANSA_WSR_DATA_BYTES) {
    return -1;
  }

  memset(data, 0, sizeof(data));
  memcpy(data, msg, msg_bytes);
  ansa_wsr_encode_words(ecc, data);
  memset(codeword, 0, ANSA_WSR_CODE_BYTES);
  memcpy(codeword, data, ANSA_WSR_DATA_BYTES);
  ansa_wsr_store_ecc(codeword + ANSA_WSR_DATA_BYTES, ecc);
  ansa_wsr_secure_clean(data, sizeof(data));
  ansa_wsr_secure_clean(ecc, sizeof(ecc));
  return 0;
}

int ANSA_WSR_DECODE_FUNC(
    uint8_t *msg, size_t msg_bytes,
    const uint8_t codeword[ANSA_WSR_CODE_BYTES]) {
  uint8_t data[ANSA_WSR_DATA_BYTES];
  uint8_t received_ecc[ANSA_WSR_ECC_BYTES];
  uint32_t calculated[ANSA_WSR_WORDS];
  uint32_t received[ANSA_WSR_WORDS];
  uint32_t bad = 0;
  uint32_t ok;
  size_t i;
  int errors;
  int result;

  if (msg == NULL || codeword == NULL || msg_bytes == 0U ||
      msg_bytes > ANSA_WSR_DATA_BYTES) {
    return -1;
  }

  memcpy(data, codeword, ANSA_WSR_DATA_BYTES);
  memcpy(received_ecc, codeword + ANSA_WSR_DATA_BYTES,
         ANSA_WSR_ECC_BYTES);
  bad = (uint32_t)(codeword[ANSA_WSR_CODE_BYTES - 1U] & 1U);
  received_ecc[ANSA_WSR_ECC_BYTES - 1U] &= 0xfeU;

  ansa_wsr_encode_words(calculated, data);
  ansa_wsr_load_ecc(received, received_ecc);
  for (i = 0; i < ANSA_WSR_WORDS; i++) {
    calculated[i] ^= received[i];
  }

  errors = ansa_wsr_decode_core(data, calculated);
  for (i = msg_bytes; i < ANSA_WSR_DATA_BYTES; i++) {
    bad |= (uint32_t)data[i];
  }
  ok = (((uint32_t)errors >> 31) ^ 1U) & ansa_wsr_ct_zero(bad);
  memcpy(msg, data, msg_bytes);
  result = (int)ok - 1;

  ansa_wsr_secure_clean(data, sizeof(data));
  ansa_wsr_secure_clean(received_ecc, sizeof(received_ecc));
  ansa_wsr_secure_clean(calculated, sizeof(calculated));
  ansa_wsr_secure_clean(received, sizeof(received));
  ansa_wsr_secure_clean(&bad, sizeof(bad));
  ansa_wsr_secure_clean(&ok, sizeof(ok));
  ansa_wsr_secure_clean(&errors, sizeof(errors));
  return result;
}

#undef ANSA_WSR_LOCAL_NOINLINE
#undef ANSA_WSR_LOCAL_OPAQUE
#undef ANSA_WSR_SYNDROMES
#undef ANSA_WSR_WORDS
#undef ANSA_WSR_CODE_BYTES
#undef ANSA_WSR_CODE_BITS
#undef ANSA_WSR_FIELD_N
