#include "ansa_bch.h"
#include "ansa1_bch38429_tables.h"

#define ANSA_BCH_T ANSA1_BCH_T
#define ANSA_BCH_ECC_BITS ANSA1_BCH_ECC_BITS
#define ANSA_BCH_ECC_BYTES ANSA1_BCH_ECC_BYTES
#define ANSA_BCH_DATA_BITS ANSA1_BCH_DATA_BITS
#define ANSA_BCH_DATA_BYTES ANSA1_BCH_DATA_BYTES
#define ANSA_BCH_CODE_BYTES ANSA1_BCH_CODE_BYTES
#define ANSA_BCH_PAYLOAD_MAX_BYTES ANSA1_BCH_PAYLOAD_MAX_BYTES

#define ANSA_BCH_TAB_A_POW ansa1_bch_a_pow_tab
#define ANSA_BCH_TAB_MOD8 ansa1_bch_mod8_tab
#define ANSA_BCH_TAB_MOD8_BASIS ansa1_bch_mod8_basis_tab

#define ANSA_BCH_FUNC_INIT ansa1_bch_init
#define ANSA_BCH_FUNC_ENABLE_DIT ansa1_bch_enable_dit
#define ANSA_BCH_FUNC_38429_ENCODE ansa1_bch38429_encode
#define ANSA_BCH_FUNC_38429_DECODE ansa1_bch38429_decode
#define ANSA_BCH_FUNC_38429_DECODE_CHECKED ansa1_bch38429_decode_checked
#define ANSA_BCH_FUNC_38429_HAS_ERROR_CT ansa1_bch38429_has_error_ct
#define ANSA_BCH_FUNC_38529_ENCODE ansa1_bch38529_encode
#define ANSA_BCH_FUNC_38529_DECODE ansa1_bch38529_decode
#define ANSA_BCH_FUNC_38529_HAS_ERROR_CT ansa1_bch38529_has_error_ct

#ifdef ANSA1_BCH_LIGHT_TABLES
#define ANSA_BCH_LIGHT_TABLES
#endif

#include "../com_lib/ansa_bch_impl.h"

static void ansa1_bch_secure_clean(void *ptr, size_t size) {
  typedef void *(*ansa1_bch_memset_fn)(void *, int, size_t);
  static ansa1_bch_memset_fn volatile secure_memset = memset;

  secure_memset(ptr, 0, size);
}

static uint32_t ansa1_bch_nonzero_u32(uint32_t x) {
  return (x | (0U - x)) >> 31;
}

static void ansa1_bch_rotate_stage(
    uint8_t out[ANSA1_BCH_CODE_BYTES],
    const uint8_t in[ANSA1_BCH_CODE_BYTES], uint32_t distance,
    uint32_t select) {
  uint32_t mask = ct_mask_u32(select);
  uint32_t source_index = ANSA1_BCH_CODE_BITS - distance;
  uint32_t out_byte;

  for (out_byte = 0; out_byte < ANSA1_BCH_CODE_BYTES; out_byte++) {
    const uint32_t original = in[out_byte];
    uint32_t rotated;

    if (source_index <= ANSA1_BCH_CODE_BITS - 8U) {
      const uint32_t source_byte = source_index >> 3;
      const uint32_t offset = source_index & 7U;

      rotated = (uint32_t)in[source_byte] << offset;
      if (offset != 0U) {
        rotated |= (uint32_t)in[source_byte + 1U] >> (8U - offset);
      }
    } else {
      const uint32_t offset =
          source_index - (ANSA1_BCH_CODE_BITS & ~7U);
      const uint32_t tail = ANSA1_BCH_CODE_BITS - source_index;

      rotated = (uint32_t)(in[ANSA1_BCH_CODE_BYTES - 1U] & 0xfeU)
                << offset;
      rotated |= (uint32_t)in[0] >> tail;
    }
    out[out_byte] = (uint8_t)(original ^ ((original ^ rotated) & mask));
    source_index += 8U;
    if (source_index >= ANSA1_BCH_CODE_BITS) {
      source_index -= ANSA1_BCH_CODE_BITS;
    }
  }
  out[ANSA1_BCH_CODE_BYTES - 1U] &= 0xfeU;
  ansa1_bch_secure_clean(&select, sizeof(select));
  ansa1_bch_secure_clean(&mask, sizeof(mask));
}

/* Rotate right by a secret distance without secret-indexed memory accesses. */
static void ansa1_bch_rotate_secret(
    uint8_t out[ANSA1_BCH_CODE_BYTES],
    const uint8_t in[ANSA1_BCH_CODE_BYTES], uint32_t distance) {
  uint8_t state0[ANSA1_BCH_CODE_BYTES];
  uint8_t state1[ANSA1_BCH_CODE_BYTES];
  uint8_t *src = state0;
  uint8_t *dst = state1;
  uint32_t stage;

  memcpy(state0, in, sizeof(state0));
  state0[ANSA1_BCH_CODE_BYTES - 1U] &= 0xfeU;
  for (stage = 0; stage < 9U; stage++) {
    uint8_t *tmp;

    ansa1_bch_rotate_stage(dst, src, 1U << stage,
                           (distance >> stage) & 1U);
    tmp = src;
    src = dst;
    dst = tmp;
  }
  memcpy(out, src, ANSA1_BCH_CODE_BYTES);
  ansa1_bch_secure_clean(state0, sizeof(state0));
  ansa1_bch_secure_clean(state1, sizeof(state1));
  ansa1_bch_secure_clean(&distance, sizeof(distance));
}

/* Compute alpha^exponent without secret-indexed table accesses. */
static uint16_t ansa1_bch_alpha_pow_secret(uint32_t exponent) {
  uint32_t result = 1U;
  uint32_t base = 2U;
  uint32_t product;
  unsigned int i;

  for (i = 0; i < 9U; i++) {
    product = gf_mul(result, base);
    result = ct_select_u32(result, product, (exponent >> i) & 1U);
    base = gf_square(base);
  }
  ansa1_bch_secure_clean(&base, sizeof(base));
  ansa1_bch_secure_clean(&product, sizeof(product));
  ansa1_bch_secure_clean(&exponent, sizeof(exponent));
  return (uint16_t)result;
}

static void ansa1_bch_rotate_syndromes(
    uint32_t syn[2U * ANSA1_BCH_T], uint32_t distance) {
  uint32_t distance_nonzero = ansa1_bch_nonzero_u32(distance);
  uint32_t inverse_distance =
      (ANSA1_BCH_CODE_BITS - distance) & ct_mask_u32(distance_nonzero);
  uint32_t step = ansa1_bch_alpha_pow_secret(inverse_distance);
  uint32_t factor = step;
  unsigned int i;

  /* A right shift by r maps S_j to alpha^(-r*j) S_j. */
  for (i = 0; i < 2U * ANSA1_BCH_T; i++) {
    syn[i] = gf_mul(syn[i], factor);
    factor = gf_mul(factor, step);
  }
  ansa1_bch_secure_clean(&distance_nonzero, sizeof(distance_nonzero));
  ansa1_bch_secure_clean(&inverse_distance, sizeof(inverse_distance));
  ansa1_bch_secure_clean(&step, sizeof(step));
  ansa1_bch_secure_clean(&factor, sizeof(factor));
  ansa1_bch_secure_clean(&distance, sizeof(distance));
}

/* Run all Chien points and retain the complete rotated correction vector. */
static int ansa1_bch_chien_collect(
    const uint32_t p[ANSA1_BCH_T + 1U], int d,
    uint8_t errors[ANSA1_BCH_CODE_BYTES]) {
  uint16_t terms[ANSA1_BCH_T + 1U] = {0};
  const uint32_t d_as_u32 = (uint32_t)d;
  const uint32_t d_ok = (d_as_u32 >> 31) ^ 1U;
  const uint32_t d_u = d_as_u32 & ct_mask_u32(d_ok);
  const uint32_t p0 = p[0];
  const uint32_t pd = ct_load_u32(p, ANSA1_BCH_T + 1U, d_u);
  const uint32_t inv_pd = gf_inv(pd);
  const uint32_t pd_nonzero = ct_nonzero_u32(pd);
  const uint32_t syn0 =
      ((uint32_t)gf_mul(p0, inv_pd)) &
      ct_mask_u32(ct_nonzero_u32(p0) & pd_nonzero);
  uint32_t count = 0;
  uint32_t stopped = 0;
  int result;
  unsigned int i;

  memset(errors, 0, ANSA1_BCH_CODE_BYTES);
  for (i = 1; i <= ANSA1_BCH_T; i++) {
    const uint32_t active = ct_lt_u32(i, d_u) & d_ok;
    const uint32_t leading = ct_eq_u32(i, d_u) & d_ok;
    const uint32_t pi = p[i];
    const uint32_t nonzero = ct_nonzero_u32(pi) & active;
    const uint32_t coeff =
        ((uint32_t)gf_mul(pi, inv_pd)) &
        ct_mask_u32(nonzero & pd_nonzero);
    const uint32_t coeff_term = gf_mul_alpha_pow(coeff, i);
    const uint32_t leading_term =
        ((uint32_t)ANSA_BCH_TAB_A_POW[i]) & ct_mask_u32(leading);

    terms[i] = (uint16_t)(coeff_term ^ leading_term);
  }

  for (i = 1; i <= ANSA1_BCH_CODE_BITS; i++) {
    const uint32_t converted = i - 1U;
    const uint8_t bit = (uint8_t)(1U << (7U - (converted & 7U)));
    uint32_t syn = syn0;
    uint32_t root;
    unsigned int j;

    for (j = 1; j <= ANSA1_BCH_T; j++) {
      syn ^= (uint32_t)terms[j];
    }
    root = ct_zero_u32(syn) & (stopped ^ 1U) & d_ok;
    errors[converted >> 3] ^= (uint8_t)(bit & ct_mask_u32(root));
    count += root;
    stopped |= ct_eq_u32(count, d_u) & root;

    terms[1] = gf_mul_alpha_pow(terms[1], 1U);
    terms[2] = gf_mul_alpha_pow(terms[2], 2U);
    terms[3] = gf_mul_alpha_pow(terms[3], 3U);
    terms[4] = gf_mul_alpha_pow(terms[4], 4U);
    terms[5] = gf_mul_alpha_pow(terms[5], 5U);
    terms[6] = gf_mul_alpha_pow(terms[6], 6U);
    terms[7] = gf_mul_alpha_pow(terms[7], 7U);
    terms[8] = gf_mul_alpha_pow(terms[8], 8U);
    terms[9] = gf_mul_alpha_pow(terms[9], 9U);
    terms[10] = gf_mul_alpha_pow(terms[10], 10U);
    terms[11] = gf_mul_alpha_pow(terms[11], 11U);
    terms[12] = gf_mul_alpha_pow(terms[12], 12U);
    terms[13] = gf_mul_alpha_pow(terms[13], 13U);
    terms[14] = gf_mul_alpha_pow(terms[14], 14U);
  }

  result =
      (int)(count & ct_mask_u32(ct_eq_u32(count, d_u) & d_ok));
  ansa1_bch_secure_clean(terms, sizeof(terms));
  ansa1_bch_secure_clean(&count, sizeof(count));
  ansa1_bch_secure_clean(&stopped, sizeof(stopped));
  ansa1_bch_secure_clean(&d, sizeof(d));
  return result;
}

static int ansa1_bch_decode_checked_shifted(
    uint8_t msg[ANSA1_BCH_DATA_BYTES],
    const uint8_t codeword[ANSA1_BCH_CODE_BYTES], uint32_t distance) {
  uint8_t data[ANSA1_BCH_DATA_BYTES];
  uint8_t recv_ecc[ANSA1_BCH_ECC_BYTES];
  uint8_t shifted_errors[ANSA1_BCH_CODE_BYTES];
  uint8_t errors[ANSA1_BCH_CODE_BYTES];
  uint32_t calc_ecc[ANSA_BCH_ECC_WORDS];
  uint32_t recv_ecc_words[ANSA_BCH_ECC_WORDS];
  uint32_t syn[2U * ANSA1_BCH_T];
  uint32_t elp_c[ANSA1_BCH_T + 1U];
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
  memcpy(recv_ecc, codeword + ANSA1_BCH_DATA_BYTES, sizeof(recv_ecc));
  bad = (uint8_t)(codeword[ANSA1_BCH_CODE_BYTES - 1U] & 1U);
  recv_ecc[ANSA1_BCH_ECC_BYTES - 1U] &= 0xfeU;
  encode_bch_words(calc_ecc, data);
  load_ecc(recv_ecc_words, recv_ecc);
  for (i = 0; i < ANSA_BCH_ECC_WORDS; i++) {
    calc_ecc[i] ^= recv_ecc_words[i];
  }

  compute_syndromes(calc_ecc, syn);
  ansa1_bch_rotate_syndromes(syn, distance);
  err = compute_error_locator_polynomial(syn, elp_c, &deg);
  nroots = ansa1_bch_chien_collect(elp_c, err, shifted_errors);

  distance_nonzero = ansa1_bch_nonzero_u32(distance);
  inverse_distance =
      (ANSA1_BCH_CODE_BITS - distance) & ct_mask_u32(distance_nonzero);
  ansa1_bch_rotate_secret(errors, shifted_errors, inverse_distance);
  for (i = 0; i < ANSA1_BCH_DATA_BYTES; i++) {
    data[i] ^= errors[i];
  }

  ok = (((uint32_t)err) >> 31) ^ 1U;
  ok &= ct_eq_u32((uint32_t)nroots, (uint32_t)err);
  memcpy(msg, data, ANSA1_BCH_DATA_BYTES);
  result = (int)(ok & ct_zero_u32((uint32_t)bad)) - 1;

  ansa1_bch_secure_clean(data, sizeof(data));
  ansa1_bch_secure_clean(recv_ecc, sizeof(recv_ecc));
  ansa1_bch_secure_clean(shifted_errors, sizeof(shifted_errors));
  ansa1_bch_secure_clean(errors, sizeof(errors));
  ansa1_bch_secure_clean(calc_ecc, sizeof(calc_ecc));
  ansa1_bch_secure_clean(recv_ecc_words, sizeof(recv_ecc_words));
  ansa1_bch_secure_clean(syn, sizeof(syn));
  ansa1_bch_secure_clean(elp_c, sizeof(elp_c));
  ansa1_bch_secure_clean(&deg, sizeof(deg));
  ansa1_bch_secure_clean(&distance_nonzero, sizeof(distance_nonzero));
  ansa1_bch_secure_clean(&inverse_distance, sizeof(inverse_distance));
  ansa1_bch_secure_clean(&ok, sizeof(ok));
  ansa1_bch_secure_clean(&err, sizeof(err));
  ansa1_bch_secure_clean(&nroots, sizeof(nroots));
  return result;
}

int ansa1_bch38429_decode_blinded(
    uint8_t *msg, size_t msg_bytes,
    const uint8_t codeword[ANSA1_BCH_CODE_BYTES],
    const uint8_t blind[ANSA1_BCH_BLIND_BYTES]) {
  uint8_t mask_codeword[ANSA1_BCH_CODE_BYTES];
  uint8_t masked_codeword[ANSA1_BCH_CODE_BYTES];
  uint8_t masked_msg[ANSA1_BCH_DATA_BYTES];
  uint32_t raw_distance;
  uint32_t distance;
  uint8_t ok_mask;
  uint32_t padding_bad = 0;
  uint32_t ok;
  size_t i;
  int dec_ret;
  int result;

  if (msg == NULL || codeword == NULL || blind == NULL || msg_bytes == 0U ||
      msg_bytes > ANSA1_BCH_PAYLOAD_MAX_BYTES) {
    return -1;
  }

  raw_distance = (uint32_t)blind[ANSA1_BCH_DATA_BYTES] |
                 ((uint32_t)blind[ANSA1_BCH_DATA_BYTES + 1U] << 8);
  distance = raw_distance % ANSA1_BCH_CODE_BITS;

  /* The valid-codeword mask leaves syndromes unchanged. */
  (void)ansa1_bch38429_encode(mask_codeword, blind,
                              ANSA1_BCH_DATA_BYTES);
  for (i = 0; i < ANSA1_BCH_CODE_BYTES; i++) {
    masked_codeword[i] = codeword[i] ^ mask_codeword[i];
  }
  dec_ret = ansa1_bch_decode_checked_shifted(masked_msg, masked_codeword,
                                             distance);

  for (i = 0; i < msg_bytes; i++) {
    msg[i] = masked_msg[i] ^ blind[i];
  }
  for (i = msg_bytes; i < ANSA1_BCH_DATA_BYTES; i++) {
    padding_bad |= (uint32_t)(masked_msg[i] ^ blind[i]);
  }
  ok = (((uint32_t)dec_ret) >> 31) ^ 1U;
  ok &= ansa1_bch_nonzero_u32(padding_bad) ^ 1U;
  ok_mask = (uint8_t)ct_mask_u32(ok);
  for (i = 0; i < msg_bytes; i++) {
    msg[i] &= ok_mask;
  }

  result = (int)ok - 1;
  ansa1_bch_secure_clean(mask_codeword, sizeof(mask_codeword));
  ansa1_bch_secure_clean(masked_codeword, sizeof(masked_codeword));
  ansa1_bch_secure_clean(masked_msg, sizeof(masked_msg));
  ansa1_bch_secure_clean(&raw_distance, sizeof(raw_distance));
  ansa1_bch_secure_clean(&distance, sizeof(distance));
  ansa1_bch_secure_clean(&padding_bad, sizeof(padding_bad));
  ansa1_bch_secure_clean(&ok, sizeof(ok));
  ansa1_bch_secure_clean(&ok_mask, sizeof(ok_mask));
  ansa1_bch_secure_clean(&dec_ret, sizeof(dec_ret));
  return result;
}
