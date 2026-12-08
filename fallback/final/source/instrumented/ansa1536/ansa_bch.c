#include "ansa_bch.h"
#include "ansa3_bch32043_tables.h"

#ifdef ANSA_BCH_STAGE_PROFILE
extern void ansa_bch_stage_mark(unsigned int stage);
#define ANSA_BCH_PROFILE_MARK(stage) ansa_bch_stage_mark(stage)
#else
#define ANSA_BCH_PROFILE_MARK(stage) ((void)(stage))
#endif

#define ANSA_BCH_T ANSA3_BCH_T
#define ANSA_BCH_ECC_BITS ANSA3_BCH_ECC_BITS
#define ANSA_BCH_ECC_BYTES ANSA3_BCH_ECC_BYTES
#define ANSA_BCH_DATA_BITS ANSA3_BCH_DATA_BITS
#define ANSA_BCH_DATA_BYTES ANSA3_BCH_DATA_BYTES
#define ANSA_BCH_CODE_BYTES ANSA3_BCH_CODE_BYTES
#define ANSA_BCH_PAYLOAD_MAX_BYTES ANSA3_BCH_PAYLOAD_MAX_BYTES

#define ANSA_BCH_TAB_A_POW ansa3_bch_a_pow_tab
#define ANSA_BCH_TAB_A_LOG ansa3_bch_a_log_tab
#define ANSA_BCH_TAB_MOD8 ansa3_bch_mod8_tab
#define ANSA_BCH_TAB_MOD8_BASIS ansa3_bch_mod8_basis_tab

#define ANSA_BCH_FUNC_INIT ansa3_bch_init
#define ANSA_BCH_FUNC_ENABLE_DIT ansa3_bch_enable_dit
#define ANSA_BCH_FUNC_38429_ENCODE ansa3_bch32043_encode
#define ANSA_BCH_FUNC_38429_DECODE ansa3_bch32043_decode
#define ANSA_BCH_FUNC_38429_DECODE_CHECKED ansa3_bch32043_decode_checked
#define ANSA_BCH_FUNC_38429_HAS_ERROR_CT ansa3_bch32043_has_error_ct
#define ANSA_BCH_FUNC_38529_ENCODE ansa3_bch38429_encode
#define ANSA_BCH_FUNC_38529_DECODE ansa3_bch38429_decode
#define ANSA_BCH_FUNC_38529_HAS_ERROR_CT ansa3_bch38429_has_error_ct

#ifdef ANSA3_BCH_LIGHT_TABLES
#define ANSA_BCH_LIGHT_TABLES
#endif

#include "../com_lib/ansa_bch_impl.h"

static void ansa3_bch_secure_clean(void *ptr, size_t size) {
  typedef void *(*ansa3_bch_memset_fn)(void *, int, size_t);
  static ansa3_bch_memset_fn volatile secure_memset = memset;

  secure_memset(ptr, 0, size);
}

static uint32_t ansa3_bch_nonzero_u32(uint32_t x) {
  return (x | (0U - x)) >> 31;
}

static void ansa3_bch_rotate_stage(
    uint8_t out[ANSA3_BCH_CODE_BYTES],
    const uint8_t in[ANSA3_BCH_CODE_BYTES], uint32_t distance,
    uint32_t select) {
  ansa_bch_rotate_stage_backend(out, in, distance, select);
}

/* Rotate right by a secret distance without secret-indexed memory accesses. */
static void ansa3_bch_rotate_secret(
    uint8_t out[ANSA3_BCH_CODE_BYTES],
    const uint8_t in[ANSA3_BCH_CODE_BYTES], uint32_t distance) {
  uint8_t state0[ANSA3_BCH_CODE_BYTES];
  uint8_t state1[ANSA3_BCH_CODE_BYTES];
  uint8_t *src = state0;
  uint8_t *dst = state1;
  uint32_t stage;

  memcpy(state0, in, sizeof(state0));
  state0[ANSA3_BCH_CODE_BYTES - 1U] &= 0xfeU;
  for (stage = 0; stage < 9U; stage++) {
    uint8_t *tmp;

    ansa3_bch_rotate_stage(dst, src, 1U << stage,
                           (distance >> stage) & 1U);
    tmp = src;
    src = dst;
    dst = tmp;
  }
  memcpy(out, src, ANSA3_BCH_CODE_BYTES);
  ansa3_bch_secure_clean(state0, sizeof(state0));
  ansa3_bch_secure_clean(state1, sizeof(state1));
  ansa3_bch_secure_clean(&distance, sizeof(distance));
}

static uint16_t ansa3_bch_alpha_pow_secret(uint32_t exponent) {
  uint32_t result = 1U;
  uint32_t base = 2U;
  uint32_t product;
  unsigned int i;

  for (i = 0; i < 9U; i++) {
    product = gf_mul(result, base);
    result = ct_select_u32(result, product, (exponent >> i) & 1U);
    base = gf_square(base);
  }
  ansa3_bch_secure_clean(&base, sizeof(base));
  ansa3_bch_secure_clean(&product, sizeof(product));
  ansa3_bch_secure_clean(&exponent, sizeof(exponent));
  return (uint16_t)result;
}

static void ansa3_bch_blind_syndromes(
    uint32_t syn[2U * ANSA3_BCH_T], uint32_t distance) {
  uint32_t distance_nonzero = ansa3_bch_nonzero_u32(distance);
  uint32_t inverse_distance =
      (ANSA3_BCH_CODE_BITS - distance) & ct_mask_u32(distance_nonzero);
  uint32_t step = ansa3_bch_alpha_pow_secret(inverse_distance);
  uint32_t factor = step;
  unsigned int i;

  /* A right shift by r maps S_j to alpha^(-r*j) S_j. */
  for (i = 0; i < 2U * ANSA3_BCH_T; i++) {
    syn[i] = gf_mul(syn[i], factor);
    factor = gf_mul(factor, step);
  }
  ansa3_bch_secure_clean(&distance_nonzero, sizeof(distance_nonzero));
  ansa3_bch_secure_clean(&inverse_distance, sizeof(inverse_distance));
  ansa3_bch_secure_clean(&step, sizeof(step));
  ansa3_bch_secure_clean(&factor, sizeof(factor));
  ansa3_bch_secure_clean(&distance, sizeof(distance));
}

static int ansa3_bch_chien_collect(
    const uint32_t p[ANSA3_BCH_T + 1U], int d,
  uint8_t errors[ANSA3_BCH_CODE_BYTES]) {
  uint16_t terms[ANSA3_BCH_T + 1U] = {0};
  uint16_t term_masks[ANSA3_BCH_T + 1U] = {0};
#if defined(ANSA_BCH_ARM_MASKED_TABLE_CHIEN_LOG)
  uint16_t term_logs[ANSA3_BCH_T + 1U];
  uint16_t term_nonzero[ANSA3_BCH_T + 1U];
#endif
  const uint32_t d_as_u32 = (uint32_t)d;
  const uint32_t d_ok = (d_as_u32 >> 31) ^ 1U;
  const uint32_t d_u = d_as_u32 & ct_mask_u32(d_ok);
  const uint32_t p0 = p[0];
  const uint32_t pd = ct_load_u32(p, ANSA3_BCH_T + 1U, d_u);
  const uint32_t inv_pd = ansa_bch_chien_inv_internal(pd);
  const uint32_t pd_nonzero = ansa_bch_chien_nonzero_internal(pd);
  uint32_t syn0 = ansa_bch_chien_mul_selected_internal(
      p0, inv_pd, ansa_bch_chien_nonzero_internal(p0) & pd_nonzero);
  uint32_t syn0_mask;
  uint32_t count = 0;
  uint32_t stopped = 0;
  int result;
  unsigned int i;

  ansa_bch_chien_prepare_internal();
  for (i = 0; i <= ANSA3_BCH_T; i++) {
    terms[i] = (uint16_t)ansa_bch_chien_zero_internal();
  }
  memset(errors, 0, ANSA3_BCH_CODE_BYTES);
  for (i = 1; i <= ANSA3_BCH_T; i++) {
    const uint32_t active = ct_lt_u32(i, d_u) & d_ok;
    const uint32_t leading = ct_eq_u32(i, d_u) & d_ok;
    const uint32_t pi = p[i];
    const uint32_t nonzero = ansa_bch_chien_nonzero_internal(pi) & active;
    const uint32_t coeff = ansa_bch_chien_mul_selected_internal(
        pi, inv_pd, nonzero & pd_nonzero);
    const uint32_t coeff_term =
        ansa_bch_chien_mul_alpha_pow_internal(coeff, i);
    const uint32_t leading_term =
        ((uint32_t)ANSA_BCH_TAB_A_POW[i]) & ct_mask_u32(leading);

    terms[i] = (uint16_t)(coeff_term ^ leading_term);
  }
  ansa_bch_chien_trajectory_prepare_internal(terms, &syn0, term_masks,
                                             &syn0_mask);
#if defined(ANSA_BCH_ARM_MASKED_TABLE_CHIEN_LOG)
  ansa_bch_chien_log_prepare_internal(terms, term_logs, term_nonzero);
#endif

  for (i = 1; i <= ANSA3_BCH_CODE_BITS; i++) {
    const uint32_t converted = i - 1U;
    const uint8_t bit = (uint8_t)(1U << (7U - (converted & 7U)));
    uint32_t syn;
    uint32_t evaluation_mask =
        ansa_bch_chien_evaluation_mask_start_internal(syn0_mask);
    uint32_t root;
    unsigned int j;

    ansa_bch_chien_refresh_internal(terms, &syn0);
    syn = syn0;
    for (j = 1; j <= ANSA3_BCH_T; j++) {
#if defined(ANSA_BCH_ARM_MASKED_TABLE_CHIEN_LOG)
      syn ^= ansa_bch_chien_log_term_internal(term_logs[j],
                                               term_nonzero[j]);
#else
      syn = ansa_bch_chien_add_internal(syn, (uint32_t)terms[j]);
      evaluation_mask = ansa_bch_chien_evaluation_mask_add_internal(
          evaluation_mask, (uint32_t)term_masks[j]);
#endif
    }
    root = ct_zero_u32(syn ^ evaluation_mask) & (stopped ^ 1U) & d_ok;
    errors[converted >> 3] ^= (uint8_t)(bit & ct_mask_u32(root));
    count += root;
    stopped |= ct_eq_u32(count, d_u) & root;

#if defined(ANSA_BCH_ARM_MASKED_TABLE_CHIEN_LOG)
    ansa_bch_chien_log_advance_internal(term_logs);
#elif defined(ANSA_BCH_AFFINE_CHIEN_TRAJECTORY_MASKS)
    ansa_bch_chien_trajectory_advance_internal(terms, term_masks);
#else
    terms[1] = ansa_bch_chien_mul_alpha_pow_internal(terms[1], 1U);
    terms[2] = ansa_bch_chien_mul_alpha_pow_internal(terms[2], 2U);
    terms[3] = ansa_bch_chien_mul_alpha_pow_internal(terms[3], 3U);
    terms[4] = ansa_bch_chien_mul_alpha_pow_internal(terms[4], 4U);
    terms[5] = ansa_bch_chien_mul_alpha_pow_internal(terms[5], 5U);
    terms[6] = ansa_bch_chien_mul_alpha_pow_internal(terms[6], 6U);
    terms[7] = ansa_bch_chien_mul_alpha_pow_internal(terms[7], 7U);
    terms[8] = ansa_bch_chien_mul_alpha_pow_internal(terms[8], 8U);
    terms[9] = ansa_bch_chien_mul_alpha_pow_internal(terms[9], 9U);
    terms[10] = ansa_bch_chien_mul_alpha_pow_internal(terms[10], 10U);
    terms[11] = ansa_bch_chien_mul_alpha_pow_internal(terms[11], 11U);
    terms[12] = ansa_bch_chien_mul_alpha_pow_internal(terms[12], 12U);
    terms[13] = ansa_bch_chien_mul_alpha_pow_internal(terms[13], 13U);
    terms[14] = ansa_bch_chien_mul_alpha_pow_internal(terms[14], 14U);
    terms[15] = ansa_bch_chien_mul_alpha_pow_internal(terms[15], 15U);
    terms[16] = ansa_bch_chien_mul_alpha_pow_internal(terms[16], 16U);
    terms[17] = ansa_bch_chien_mul_alpha_pow_internal(terms[17], 17U);
    terms[18] = ansa_bch_chien_mul_alpha_pow_internal(terms[18], 18U);
    terms[19] = ansa_bch_chien_mul_alpha_pow_internal(terms[19], 19U);
    terms[20] = ansa_bch_chien_mul_alpha_pow_internal(terms[20], 20U);
    terms[21] = ansa_bch_chien_mul_alpha_pow_internal(terms[21], 21U);
#endif
  }

  result =
      (int)(count & ct_mask_u32(ct_eq_u32(count, d_u) & d_ok));
  ansa3_bch_secure_clean(terms, sizeof(terms));
  ansa3_bch_secure_clean(term_masks, sizeof(term_masks));
  ansa3_bch_secure_clean(&syn0_mask, sizeof(syn0_mask));
#if defined(ANSA_BCH_ARM_MASKED_TABLE_CHIEN_LOG)
  ansa3_bch_secure_clean(term_logs, sizeof(term_logs));
  ansa3_bch_secure_clean(term_nonzero, sizeof(term_nonzero));
#endif
  ansa3_bch_secure_clean(&count, sizeof(count));
  ansa3_bch_secure_clean(&stopped, sizeof(stopped));
  ansa3_bch_secure_clean(&d, sizeof(d));
  return result;
}

static int ansa3_bch_decode_checked_shifted(
    uint8_t msg[ANSA3_BCH_DATA_BYTES],
    const uint8_t codeword[ANSA3_BCH_CODE_BYTES], uint32_t distance
#if defined(ANSA_BCH_AFFINE_SYNDROME_MASK)
    , const uint8_t syndrome_mask_bytes[ANSA3_BCH_DATA_BYTES]
#endif
#if defined(ANSA_BCH_AFFINE_LOCATOR_MASK)
    , const uint8_t locator_mask_bytes[ANSA3_BCH_LOCATOR_MASK_BYTES]
#endif
    ) {
  uint8_t data[ANSA3_BCH_DATA_BYTES];
  uint8_t recv_ecc[ANSA3_BCH_ECC_BYTES];
  uint8_t shifted_errors[ANSA3_BCH_CODE_BYTES];
  uint8_t errors[ANSA3_BCH_CODE_BYTES];
  uint32_t calc_ecc[ANSA_BCH_ECC_WORDS];
  uint32_t recv_ecc_words[ANSA_BCH_ECC_WORDS];
  uint32_t syn[2U * ANSA3_BCH_T];
#if defined(ANSA_BCH_AFFINE_SYNDROME_MASK)
  uint32_t syn_masks[2U * ANSA3_BCH_T];
#endif
  uint32_t elp_c[ANSA3_BCH_T + 1U];
  uint32_t deg = 0;
  uint32_t distance_nonzero;
  uint32_t inverse_distance;
  uint32_t ok;
  uint8_t bad;
  int err;
  int nroots;
  int result;
  size_t i;

  memcpy(data, codeword, sizeof(data));
  memcpy(recv_ecc, codeword + ANSA3_BCH_DATA_BYTES, sizeof(recv_ecc));
  bad = (uint8_t)(codeword[ANSA3_BCH_CODE_BYTES - 1U] & 1U);
  recv_ecc[ANSA3_BCH_ECC_BYTES - 1U] &= 0xfeU;
  encode_bch_words(calc_ecc, data);
  load_ecc(recv_ecc_words, recv_ecc);
  for (i = 0; i < ANSA_BCH_ECC_WORDS; i++) {
    calc_ecc[i] ^= recv_ecc_words[i];
  }

  ANSA_BCH_PROFILE_MARK(0U);
#if defined(ANSA_BCH_AFFINE_SYNDROME_MASK)
  compute_syndromes_with_masks(calc_ecc, syn, syn_masks,
                               syndrome_mask_bytes, ANSA3_BCH_DATA_BYTES);
#else
  compute_syndromes(calc_ecc, syn);
#endif
  ANSA_BCH_PROFILE_MARK(1U);
  ansa3_bch_blind_syndromes(syn, distance);
#if defined(ANSA_BCH_AFFINE_SYNDROME_MASK)
  ansa3_bch_blind_syndromes(syn_masks, distance);
#endif
  ANSA_BCH_PROFILE_MARK(2U);
#if defined(ANSA_BCH_AFFINE_LOCATOR_MASK)
  err = compute_error_locator_polynomial_with_masks(
      syn, elp_c, &deg, locator_mask_bytes
#if defined(ANSA_BCH_AFFINE_SYNDROME_MASK)
      , syn_masks
#endif
  );
#else
  err = compute_error_locator_polynomial(syn, elp_c, &deg);
#endif
  ANSA_BCH_PROFILE_MARK(3U);
  nroots = ansa3_bch_chien_collect(elp_c, err, shifted_errors);
  ANSA_BCH_PROFILE_MARK(4U);

  distance_nonzero = ansa3_bch_nonzero_u32(distance);
  inverse_distance =
      (ANSA3_BCH_CODE_BITS - distance) & ct_mask_u32(distance_nonzero);
  ansa3_bch_rotate_secret(errors, shifted_errors, inverse_distance);
  ansa_bch_apply_correction(data, errors);
  ANSA_BCH_PROFILE_MARK(5U);

  ok = (((uint32_t)err) >> 31) ^ 1U;
  ok &= ct_eq_u32((uint32_t)nroots, (uint32_t)err);
  memcpy(msg, data, ANSA3_BCH_DATA_BYTES);
  result = (int)(ok & ct_zero_u32((uint32_t)bad)) - 1;

  ansa3_bch_secure_clean(data, sizeof(data));
  ansa3_bch_secure_clean(recv_ecc, sizeof(recv_ecc));
  ansa3_bch_secure_clean(shifted_errors, sizeof(shifted_errors));
  ansa3_bch_secure_clean(errors, sizeof(errors));
  ansa3_bch_secure_clean(calc_ecc, sizeof(calc_ecc));
  ansa3_bch_secure_clean(recv_ecc_words, sizeof(recv_ecc_words));
  ansa3_bch_secure_clean(syn, sizeof(syn));
#if defined(ANSA_BCH_AFFINE_SYNDROME_MASK)
  ansa3_bch_secure_clean(syn_masks, sizeof(syn_masks));
#endif
  ansa3_bch_secure_clean(elp_c, sizeof(elp_c));
  ansa3_bch_secure_clean(&deg, sizeof(deg));
  ansa3_bch_secure_clean(&distance_nonzero, sizeof(distance_nonzero));
  ansa3_bch_secure_clean(&inverse_distance, sizeof(inverse_distance));
  ansa3_bch_secure_clean(&ok, sizeof(ok));
  ansa3_bch_secure_clean(&err, sizeof(err));
  ansa3_bch_secure_clean(&nroots, sizeof(nroots));
  return result;
}

int ansa3_bch32043_decode_blinded(
    uint8_t *msg, size_t msg_bytes,
    const uint8_t codeword[ANSA3_BCH_CODE_BYTES],
    const uint8_t blind[ANSA3_BCH_BLIND_BYTES]) {
  uint8_t mask_codeword[ANSA3_BCH_CODE_BYTES];
  uint8_t masked_codeword[ANSA3_BCH_CODE_BYTES];
  uint8_t masked_msg[ANSA3_BCH_DATA_BYTES];
  uint32_t distance;
  uint8_t ok_mask;
  uint32_t padding_bad = 0;
  uint32_t ok;
  size_t i;
  int dec_ret;
  int result;

  if (msg == NULL || codeword == NULL || blind == NULL || msg_bytes == 0U ||
      msg_bytes > ANSA3_BCH_PAYLOAD_MAX_BYTES) {
    return -1;
  }

  /* The caller supplies a canonical rejection-sampled value in [0, 510]. */
  distance = (uint32_t)blind[ANSA3_BCH_DATA_BYTES] |
             ((uint32_t)blind[ANSA3_BCH_DATA_BYTES + 1U] << 8);

  /* Linearity masks data; shifted syndromes blind locator coordinates. */
  (void)ansa3_bch32043_encode(mask_codeword, blind,
                              ANSA3_BCH_DATA_BYTES);
  for (i = 0; i < ANSA3_BCH_CODE_BYTES; i++) {
    masked_codeword[i] = codeword[i] ^ mask_codeword[i];
  }
  dec_ret = ansa3_bch_decode_checked_shifted(
      masked_msg, masked_codeword, distance
#if defined(ANSA_BCH_AFFINE_SYNDROME_MASK)
      , blind
#endif
#if defined(ANSA_BCH_AFFINE_LOCATOR_MASK)
      , blind + ANSA3_BCH_LOCATOR_MASK_OFFSET
#endif
  );

  for (i = 0; i < msg_bytes; i++) {
    msg[i] = masked_msg[i] ^ blind[i];
  }
  for (i = msg_bytes; i < ANSA3_BCH_DATA_BYTES; i++) {
    padding_bad |= (uint32_t)(masked_msg[i] ^ blind[i]);
  }
  ok = (((uint32_t)dec_ret) >> 31) ^ 1U;
  ok &= ansa3_bch_nonzero_u32(padding_bad) ^ 1U;
  ok_mask = (uint8_t)ct_mask_u32(ok);
  for (i = 0; i < msg_bytes; i++) {
    msg[i] &= ok_mask;
  }

  result = (int)ok - 1;
  ansa3_bch_secure_clean(mask_codeword, sizeof(mask_codeword));
  ansa3_bch_secure_clean(masked_codeword, sizeof(masked_codeword));
  ansa3_bch_secure_clean(masked_msg, sizeof(masked_msg));
  ansa3_bch_secure_clean(&distance, sizeof(distance));
  ansa3_bch_secure_clean(&padding_bad, sizeof(padding_bad));
  ansa3_bch_secure_clean(&ok, sizeof(ok));
  ansa3_bch_secure_clean(&ok_mask, sizeof(ok_mask));
  ansa3_bch_secure_clean(&dec_ret, sizeof(dec_ret));
  return result;
}

int ansa3_bch38429_decode_checked(
    uint8_t *msg, size_t msg_bytes,
    const uint8_t codeword[ANSA3_BCH_CODE_BYTES]) {
  return ansa3_bch32043_decode_checked(msg, msg_bytes, codeword);
}

int ansa3_bch38529_encode(uint8_t codeword[ANSA3_BCH_CODE_BYTES],
                          const uint8_t *msg, size_t msg_bytes) {
  return ansa3_bch32043_encode(codeword, msg, msg_bytes);
}

int ansa3_bch38529_decode(uint8_t *msg, size_t msg_bytes,
                          const uint8_t codeword[ANSA3_BCH_CODE_BYTES]) {
  return ansa3_bch32043_decode(msg, msg_bytes, codeword);
}

int ansa3_bch38529_has_error_ct(
    const uint8_t codeword[ANSA3_BCH_CODE_BYTES]) {
  return ansa3_bch32043_has_error_ct(codeword);
}
