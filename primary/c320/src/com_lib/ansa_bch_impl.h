#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define ANSA_BCH_BACKEND_SCALAR 1
#define ANSA_BCH_BACKEND_ARM_PMULL 2

#ifndef ANSA_BCH_BACKEND
#define ANSA_BCH_BACKEND ANSA_BCH_BACKEND_SCALAR
#endif

#if ANSA_BCH_BACKEND != ANSA_BCH_BACKEND_SCALAR && \
    ANSA_BCH_BACKEND != ANSA_BCH_BACKEND_ARM_PMULL
#error "ANSA_BCH_BACKEND must select SCALAR or ARM_PMULL"
#endif

#if ANSA_BCH_BACKEND == ANSA_BCH_BACKEND_ARM_PMULL
#if !defined(__aarch64__) || !defined(__ARM_FEATURE_CRYPTO)
#error "ARM_PMULL requires AArch64 with the crypto extension enabled"
#endif
#include <arm_neon.h>
#endif

#if defined(__aarch64__)
#include <stdatomic.h>
#if defined(__linux__)
#include <sys/auxv.h>
#elif defined(__APPLE__)
#include <sys/sysctl.h>
#endif
#endif

#if !defined(ANSA_BCH_T) || !defined(ANSA_BCH_ECC_BITS) || \
    !defined(ANSA_BCH_ECC_BYTES) || !defined(ANSA_BCH_DATA_BITS) || \
    !defined(ANSA_BCH_DATA_BYTES) || !defined(ANSA_BCH_CODE_BYTES) || \
    !defined(ANSA_BCH_PAYLOAD_MAX_BYTES)
#error "ANSA BCH constants are not bound"
#endif

#if !defined(ANSA_BCH_TAB_A_POW) || !defined(ANSA_BCH_TAB_MOD8) || \
    !defined(ANSA_BCH_TAB_MOD8_BASIS)
#error "ANSA BCH table symbols are not bound"
#endif

#if !defined(ANSA_BCH_FUNC_INIT) || \
    !defined(ANSA_BCH_FUNC_ENABLE_DIT) || \
    !defined(ANSA_BCH_FUNC_38429_ENCODE) || \
    !defined(ANSA_BCH_FUNC_38429_DECODE) || \
    !defined(ANSA_BCH_FUNC_38429_DECODE_CHECKED) || \
    !defined(ANSA_BCH_FUNC_38429_HAS_ERROR_CT) || \
    !defined(ANSA_BCH_FUNC_38529_ENCODE) || \
    !defined(ANSA_BCH_FUNC_38529_DECODE) || \
    !defined(ANSA_BCH_FUNC_38529_HAS_ERROR_CT)
#error "ANSA BCH function symbols are not bound"
#endif

#define ANSA_BCH_M 9U
#define ANSA_BCH_FIELD_N ((1U << ANSA_BCH_M) - 1U)
#define ANSA_BCH_ECC_WORDS ((ANSA_BCH_ECC_BITS + 31U) / 32U)
#define ANSA_BCH_SYNDROMES (2U * ANSA_BCH_T)

#if defined(__aarch64__)
#define ANSA_BCH_DIT_UNINITIALIZED 0U
#define ANSA_BCH_DIT_UNSUPPORTED 1U
#define ANSA_BCH_DIT_SUPPORTED 2U
#define ANSA_BCH_DIT_INITIALIZING 3U

static atomic_uint ansa_bch_dit_state;

static unsigned int ansa_bch_detect_dit(void) {
#if defined(__linux__)
  /* HWCAP_DIT is bit 24 in Linux's stable arm64 userspace ABI. */
  return (getauxval(AT_HWCAP) & (1UL << 24)) != 0UL;
#elif defined(__APPLE__)
  int supported = 0;
  size_t supported_size = sizeof(supported);

  if (sysctlbyname("hw.optional.arm.FEAT_DIT", &supported, &supported_size,
                   NULL, 0) != 0) {
    return 0U;
  }
  return supported != 0;
#else
  return 0U;
#endif
}
#endif

/* Keep cleanup local to this macro-instantiated implementation. */
static void ansa_bch_secure_clean_internal(void *ptr, size_t size) {
  typedef void *(*ansa_bch_memset_fn)(void *, int, size_t);
  static ansa_bch_memset_fn volatile secure_memset = memset;

  secure_memset(ptr, 0, size);
}

static uint32_t ct_nonzero_u32(uint32_t x) {
  return (x | (0U - x)) >> 31;
}

static uint32_t ct_zero_u32(uint32_t x) {
  return ct_nonzero_u32(x) ^ 1U;
}

static uint32_t ct_eq_u32(uint32_t x, uint32_t y) {
  return ct_zero_u32(x ^ y);
}

static uint32_t ct_lt_u32(uint32_t x, uint32_t y) {
  return (x - y) >> 31;
}

static uint32_t ct_mask_u32(uint32_t bit) {
  uint32_t mask;
  const uint32_t normalized = bit & 1U;

  /* Keep the mask opaque: Clang otherwise turns masked work into secret TBZ. */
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

static uint32_t ct_select_u32(uint32_t oldv, uint32_t newv, uint32_t bit) {
  const uint32_t mask = ct_mask_u32(bit);
  return oldv ^ (mask & (oldv ^ newv));
}

#if ANSA_BCH_BACKEND == ANSA_BCH_BACKEND_SCALAR || \
    defined(ANSA_BCH_TEST_VECTOR_BACKENDS)
static void ansa_bch_rotate_stage_scalar(
    uint8_t out[ANSA_BCH_CODE_BYTES],
    const uint8_t in[ANSA_BCH_CODE_BYTES], uint32_t distance,
    uint32_t select) {
  uint32_t mask = ct_mask_u32(select);
  uint32_t source_index = ANSA_BCH_DATA_BITS + ANSA_BCH_ECC_BITS - distance;
  uint32_t out_byte;

  for (out_byte = 0; out_byte < ANSA_BCH_CODE_BYTES; out_byte++) {
    const uint32_t original = in[out_byte];
    uint32_t rotated;

    if (source_index <= ANSA_BCH_DATA_BITS + ANSA_BCH_ECC_BITS - 8U) {
      const uint32_t source_byte = source_index >> 3;
      const uint32_t offset = source_index & 7U;

      rotated = (uint32_t)in[source_byte] << offset;
      if (offset != 0U) {
        rotated |= (uint32_t)in[source_byte + 1U] >> (8U - offset);
      }
    } else {
      const uint32_t code_bits = ANSA_BCH_DATA_BITS + ANSA_BCH_ECC_BITS;
      const uint32_t offset = source_index - (code_bits & ~7U);
      const uint32_t tail = code_bits - source_index;

      rotated = (uint32_t)(in[ANSA_BCH_CODE_BYTES - 1U] & 0xfeU)
                << offset;
      rotated |= (uint32_t)in[0] >> tail;
    }
    out[out_byte] = (uint8_t)(original ^ ((original ^ rotated) & mask));
    source_index += 8U;
    if (source_index >= ANSA_BCH_DATA_BITS + ANSA_BCH_ECC_BITS) {
      source_index -= ANSA_BCH_DATA_BITS + ANSA_BCH_ECC_BITS;
    }
  }
  out[ANSA_BCH_CODE_BYTES - 1U] &= 0xfeU;
  ansa_bch_secure_clean_internal(&select, sizeof(select));
  ansa_bch_secure_clean_internal(&mask, sizeof(mask));
}
#endif

#if ANSA_BCH_BACKEND == ANSA_BCH_BACKEND_ARM_PMULL
#if ANSA_BCH_CODE_BYTES != 64U || \
    ANSA_BCH_DATA_BITS + ANSA_BCH_ECC_BITS != 511U
#error "ARM_PMULL correction backend currently requires a 511-bit code"
#endif

static void ansa_bch_rotate_stage_pmull(
    uint8_t out[ANSA_BCH_CODE_BYTES],
    const uint8_t in[ANSA_BCH_CODE_BYTES], uint32_t distance,
    uint32_t select) {
  uint8x16x4_t table;
  const uint8x16_t tail_mask =
      vsetq_lane_u8(0xfeU, vdupq_n_u8(0xffU), 15);
  const uint32x4_t select_words = vdupq_n_u32(select & 1U);
  const uint8x16_t select_mask = vreinterpretq_u8_u32(
      vceqq_u32(select_words, vdupq_n_u32(1U)));
  uint32_t source_index = ANSA_BCH_DATA_BITS + ANSA_BCH_ECC_BITS - distance;
  uint32_t out_byte;

  table.val[0] = vld1q_u8(in + 0U);
  table.val[1] = vld1q_u8(in + 16U);
  table.val[2] = vld1q_u8(in + 32U);
  table.val[3] = vandq_u8(vld1q_u8(in + 48U), tail_mask);

  for (out_byte = 0; out_byte < ANSA_BCH_CODE_BYTES; out_byte += 16U) {
    uint8_t first_index[16];
    uint8_t second_index[16];
    int8_t first_shift[16];
    int8_t second_shift[16];
    uint8x16_t first;
    uint8x16_t second;
    uint8x16_t rotated;
    uint8x16_t selected;
    unsigned int lane;

    for (lane = 0; lane < 16U; lane++) {
      const uint32_t source_byte = source_index >> 3;
      const uint32_t offset = source_index & 7U;
      const uint32_t right =
          ((source_byte == ANSA_BCH_CODE_BYTES - 1U) ? 7U : 8U) - offset;

      first_index[lane] = (uint8_t)source_byte;
      second_index[lane] =
          (uint8_t)((source_byte + 1U) & (ANSA_BCH_CODE_BYTES - 1U));
      first_shift[lane] = (int8_t)offset;
      second_shift[lane] = -(int8_t)right;
      source_index += 8U;
      if (source_index >= ANSA_BCH_DATA_BITS + ANSA_BCH_ECC_BITS) {
        source_index -= ANSA_BCH_DATA_BITS + ANSA_BCH_ECC_BITS;
      }
    }

    first = vqtbl4q_u8(table, vld1q_u8(first_index));
    second = vqtbl4q_u8(table, vld1q_u8(second_index));
    rotated = vorrq_u8(vshlq_u8(first, vld1q_s8(first_shift)),
                        vshlq_u8(second, vld1q_s8(second_shift)));
    selected = vbslq_u8(select_mask, rotated, vld1q_u8(in + out_byte));
    if (out_byte == ANSA_BCH_CODE_BYTES - 16U) {
      selected = vandq_u8(selected, tail_mask);
    }
    vst1q_u8(out + out_byte, selected);
  }
  ansa_bch_secure_clean_internal(&select, sizeof(select));
}
#endif

static inline void ansa_bch_rotate_stage_backend(
    uint8_t out[ANSA_BCH_CODE_BYTES],
    const uint8_t in[ANSA_BCH_CODE_BYTES], uint32_t distance,
    uint32_t select) {
#if ANSA_BCH_BACKEND == ANSA_BCH_BACKEND_ARM_PMULL
  ansa_bch_rotate_stage_pmull(out, in, distance, select);
#else
  ansa_bch_rotate_stage_scalar(out, in, distance, select);
#endif
}

static inline void ansa_bch_apply_correction(
    uint8_t data[ANSA_BCH_DATA_BYTES],
    const uint8_t errors[ANSA_BCH_DATA_BYTES]) {
  size_t i = 0;

#if ANSA_BCH_BACKEND == ANSA_BCH_BACKEND_ARM_PMULL
  for (; i + 16U <= ANSA_BCH_DATA_BYTES; i += 16U) {
    vst1q_u8(data + i,
             veorq_u8(vld1q_u8(data + i), vld1q_u8(errors + i)));
  }
  for (; i + 8U <= ANSA_BCH_DATA_BYTES; i += 8U) {
    vst1_u8(data + i, veor_u8(vld1_u8(data + i), vld1_u8(errors + i)));
  }
#endif
  for (; i < ANSA_BCH_DATA_BYTES; i++) {
    data[i] ^= errors[i];
  }
}

static uint32_t ct_reduce_mod_511(uint32_t x) {
  uint32_t ge;

  x = (x & ANSA_BCH_FIELD_N) + (x >> ANSA_BCH_M);
  x = (x & ANSA_BCH_FIELD_N) + (x >> ANSA_BCH_M);
  ge = ct_lt_u32(x, ANSA_BCH_FIELD_N) ^ 1U;
  x -= ANSA_BCH_FIELD_N & ct_mask_u32(ge);
  ge = ct_lt_u32(x, ANSA_BCH_FIELD_N) ^ 1U;
  x -= ANSA_BCH_FIELD_N & ct_mask_u32(ge);
  return x;
}

#if ANSA_BCH_BACKEND == ANSA_BCH_BACKEND_SCALAR || \
    defined(ANSA_BCH_TEST_FIELD_BACKENDS)
static uint16_t gf_mul_scalar(uint32_t a, uint32_t b) {
  uint32_t r = 0;
  unsigned int i;

  /* Tables use GF(2^9) with primitive polynomial x^9 + x^4 + 1. */
  a &= 0x1ffU;
  b &= 0x1ffU;
  for (i = 0; i < ANSA_BCH_M; i++) {
    r ^= a & ct_mask_u32(b & 1U);
    b >>= 1;
    a = (a << 1) ^ (0x211U & ct_mask_u32(a >> (ANSA_BCH_M - 1U)));
    a &= 0x1ffU;
  }
  return (uint16_t)(r & 0x1ffU);
}
#endif

#if ANSA_BCH_BACKEND == ANSA_BCH_BACKEND_ARM_PMULL
static inline uint16_t gf_mul_pmull(uint32_t a, uint32_t b) {
  uint64x2_t product = vreinterpretq_u64_p128(
      vmull_p64((poly64_t)(a & ANSA_BCH_FIELD_N),
                (poly64_t)(b & ANSA_BCH_FIELD_N)));
  const uint64x2_t field_mask = vdupq_n_u64(ANSA_BCH_FIELD_N);
  uint64x2_t high;

  /* Fold x^9 = x^4 + 1 twice; a 9-by-9 product has degree at most 16. */
  high = vshrq_n_u64(product, ANSA_BCH_M);
  product = veorq_u64(vandq_u64(product, field_mask), high);
  product = veorq_u64(product, vshlq_n_u64(high, 4));
  high = vshrq_n_u64(product, ANSA_BCH_M);
  product = veorq_u64(vandq_u64(product, field_mask), high);
  product = veorq_u64(product, vshlq_n_u64(high, 4));
  return (uint16_t)(vgetq_lane_u64(product, 0) & ANSA_BCH_FIELD_N);
}
#endif

static inline uint16_t gf_mul(uint32_t a, uint32_t b) {
#if ANSA_BCH_BACKEND == ANSA_BCH_BACKEND_ARM_PMULL
  return gf_mul_pmull(a, b);
#else
  return gf_mul_scalar(a, b);
#endif
}

static inline uint16_t gf_square(uint32_t a) {
#if ANSA_BCH_BACKEND == ANSA_BCH_BACKEND_ARM_PMULL
  return gf_mul_pmull(a, a);
#else
  uint32_t high;

  /* Interleave the nine input bits, then reduce modulo x^9 + x^4 + 1. */
  a &= ANSA_BCH_FIELD_N;
  a = (a | (a << 8)) & 0x00ff00ffU;
  a = (a | (a << 4)) & 0x0f0f0f0fU;
  a = (a | (a << 2)) & 0x33333333U;
  a = (a | (a << 1)) & 0x55555555U;
  high = a >> ANSA_BCH_M;
  a = (a & ANSA_BCH_FIELD_N) ^ high ^ (high << 4);
  high = a >> ANSA_BCH_M;
  a = (a & ANSA_BCH_FIELD_N) ^ high ^ (high << 4);
  return (uint16_t)(a & ANSA_BCH_FIELD_N);
#endif
}

static inline uint16_t gf_mul_alpha_pow(uint32_t a, unsigned int exponent) {
#if ANSA_BCH_BACKEND == ANSA_BCH_BACKEND_ARM_PMULL
  /* exponent is a public loop index in 0..ANSA_BCH_T. */
  return gf_mul_pmull(a, ANSA_BCH_TAB_A_POW[exponent]);
#else
  uint32_t high;
  unsigned int i;

  a = (a & ANSA_BCH_FIELD_N) << exponent;
  for (i = 0; i < (ANSA_BCH_T + 4U) / 5U; i++) {
    high = a >> ANSA_BCH_M;
    a = (a & ANSA_BCH_FIELD_N) ^ high ^ (high << 4);
  }
  return (uint16_t)(a & ANSA_BCH_FIELD_N);
#endif
}

static uint16_t gf_inv(uint32_t a) {
  uint16_t a3;
  uint16_t a15;
  uint16_t a255;
  uint16_t r;
  unsigned int i;

  /* Fixed addition chain: a^3, a^15, a^255, then a^510. */
  r = gf_square(a);
  a3 = gf_mul(r, a);
  r = gf_square(a3);
  r = gf_square(r);
  a15 = gf_mul(r, a3);
  r = a15;
  for (i = 0; i < 4U; i++) {
    r = gf_square(r);
  }
  a255 = gf_mul(r, a15);
  return gf_square(a255);
}

static uint32_t ct_load_u32(const uint32_t *arr, size_t len, uint32_t index) {
  size_t i;
  uint32_t acc = 0;

  for (i = 0; i < len; i++) {
    acc |= arr[i] & ct_mask_u32(ct_eq_u32((uint32_t)i, index));
  }
  return acc;
}

static void mod8_lookup(uint32_t out[ANSA_BCH_ECC_WORDS], uint32_t index) {
  unsigned int bit;
  unsigned int w;

  for (w = 0; w < ANSA_BCH_ECC_WORDS; w++) {
    out[w] = 0;
  }
  for (bit = 0; bit < 8U; bit++) {
    const uint32_t mask = ct_mask_u32((index >> bit) & 1U);
#ifndef ANSA_BCH_LIGHT_TABLES
    const uint32_t row = 1U << bit;
#endif
    for (w = 0; w < ANSA_BCH_ECC_WORDS; w++) {
#ifdef ANSA_BCH_LIGHT_TABLES
      out[w] ^= ANSA_BCH_TAB_MOD8_BASIS[bit][w] & mask;
#else
      out[w] ^= ANSA_BCH_TAB_MOD8[row * ANSA_BCH_ECC_WORDS + w] & mask;
#endif
    }
  }
}

static void encode_bch_words(uint32_t ecc[ANSA_BCH_ECC_WORDS],
                             const uint8_t data[ANSA_BCH_DATA_BYTES]) {
  uint32_t tab[ANSA_BCH_ECC_WORDS];
  unsigned int pos;

  memset(ecc, 0, ANSA_BCH_ECC_WORDS * sizeof(ecc[0]));
  for (pos = 0; pos < ANSA_BCH_DATA_BYTES; pos++) {
    const uint32_t index = ((ecc[0] >> 24) ^ data[pos]) & 0xffU;
    unsigned int i;

    mod8_lookup(tab, index);
    for (i = 0; i + 1U < ANSA_BCH_ECC_WORDS; i++) {
      ecc[i] = ((ecc[i] << 8) | (ecc[i + 1U] >> 24)) ^ tab[i];
    }
    ecc[ANSA_BCH_ECC_WORDS - 1U] =
        (ecc[ANSA_BCH_ECC_WORDS - 1U] << 8) ^
        tab[ANSA_BCH_ECC_WORDS - 1U];
  }
  ecc[ANSA_BCH_ECC_WORDS - 1U] &= ~1U;
  ansa_bch_secure_clean_internal(tab, sizeof(tab));
}

static void store_ecc(uint8_t out[ANSA_BCH_ECC_BYTES],
                      const uint32_t ecc[ANSA_BCH_ECC_WORDS]) {
  unsigned int i;

  for (i = 0; i < ANSA_BCH_ECC_WORDS; i++) {
    out[4U * i + 0U] = (uint8_t)(ecc[i] >> 24);
    out[4U * i + 1U] = (uint8_t)(ecc[i] >> 16);
    out[4U * i + 2U] = (uint8_t)(ecc[i] >> 8);
    out[4U * i + 3U] = (uint8_t)ecc[i];
  }
  out[ANSA_BCH_ECC_BYTES - 1U] &= 0xfeU;
}

static void load_ecc(uint32_t out[ANSA_BCH_ECC_WORDS],
                     const uint8_t in[ANSA_BCH_ECC_BYTES]) {
  unsigned int i;

  for (i = 0; i < ANSA_BCH_ECC_WORDS; i++) {
    out[i] = ((uint32_t)in[4U * i + 0U] << 24) |
             ((uint32_t)in[4U * i + 1U] << 16) |
             ((uint32_t)in[4U * i + 2U] << 8) |
             ((uint32_t)in[4U * i + 3U]);
  }
  out[ANSA_BCH_ECC_WORDS - 1U] &= ~1U;
}

static void compute_syndromes(uint32_t ecc[ANSA_BCH_ECC_WORDS],
                              uint32_t syn[ANSA_BCH_SYNDROMES]) {
  int s = (int)ANSA_BCH_ECC_BITS;
  unsigned int word;

  memset(syn, 0, ANSA_BCH_SYNDROMES * sizeof(syn[0]));
  for (word = 0; word < ANSA_BCH_ECC_WORDS; word++) {
    const uint32_t poly = ecc[word];
    const unsigned int start_bit = (s > 32) ? 0U : (unsigned int)(32 - s);
    unsigned int bit;

    s -= 32;
    for (bit = start_bit; bit < 32U; bit++) {
      const uint32_t bit_set = (poly >> bit) & 1U;
      const uint32_t exponent = (uint32_t)(s + (int)bit);
      unsigned int j;

      for (j = 0; j < ANSA_BCH_SYNDROMES; j += 2U) {
        const uint32_t index =
            ct_reduce_mod_511((uint32_t)(j + 1U) * exponent);
        syn[j] ^=
            ((uint32_t)ANSA_BCH_TAB_A_POW[index]) & ct_mask_u32(bit_set);
      }
    }
  }

  for (word = 0; word < ANSA_BCH_T; word++) {
    syn[2U * word + 1U] = (uint32_t)gf_square(syn[word]);
  }
}

static int compute_error_locator_polynomial(
    const uint32_t syn[ANSA_BCH_SYNDROMES],
    uint32_t elp_c[ANSA_BCH_T + 1U], uint32_t *deg) {
  uint32_t pelp_c[2U * ANSA_BCH_T + 1U] = {0};
  uint32_t elp_copy_c[2U * ANSA_BCH_T + 1U] = {0};
  uint32_t update[ANSA_BCH_T + 1U] = {0};
  uint32_t d = syn[0];
  uint32_t tmp = 0;
  uint32_t pd = 1;
  uint32_t factor = 0;
  uint32_t elp_deg = 0;
  uint32_t pelp_deg = 1;
  int pp = -1;
  int result;
  unsigned int i;

  memset(elp_c, 0, (ANSA_BCH_T + 1U) * sizeof(elp_c[0]));
  pelp_c[0] = 1;
  elp_c[0] = 1;

  for (i = 0; i < ANSA_BCH_T; i++) {
    const uint32_t in_bounds = ct_lt_u32(elp_deg, ANSA_BCH_T + 1U);
    const uint32_t d_flag = ct_nonzero_u32(d) & in_bounds;
    const int k = (int)(((uint32_t)((int)(2U * i) - pp)) &
                        ct_mask_u32(d_flag));
    unsigned int j;
    uint32_t v;

    for (j = 0; j <= ANSA_BCH_T; j++) {
      const uint32_t bounds = ct_lt_u32(j, elp_deg + 1U);
      elp_copy_c[j] = ct_select_u32(elp_copy_c[j], elp_c[j],
                                    d_flag & bounds);
    }

    factor = ct_select_u32(factor, gf_mul(d, gf_inv(pd)), d_flag);

    for (j = 0; j <= ANSA_BCH_T; j++) {
      const uint32_t active = ct_lt_u32(j, pelp_deg + 1U) & d_flag;
      const uint32_t pelp_val = pelp_c[j];
      const uint32_t nonzero = ct_nonzero_u32(pelp_val) & active;

      update[j] = ((uint32_t)gf_mul(factor, pelp_val)) &
                  ct_mask_u32(nonzero);
    }
    for (j = 0; j <= ANSA_BCH_T; j++) {
      uint32_t newv = elp_c[j];
      unsigned int m;

      for (m = 0; m <= ANSA_BCH_T; m++) {
        const uint32_t index = (uint32_t)((int)m + k);
        newv ^= update[m] & ct_mask_u32(ct_eq_u32(j, index));
      }
      elp_c[j] = newv;
    }

    tmp = (pelp_deg - 1U + (uint32_t)k) & ct_mask_u32(d_flag);
    v = ct_lt_u32(elp_deg, tmp) & d_flag;
    pelp_deg = ct_select_u32(pelp_deg, elp_deg + 1U, v);
    for (j = 0; j <= ANSA_BCH_T; j++) {
      const uint32_t bounds = ct_lt_u32(j, elp_deg + 1U);
      pelp_c[j] = ct_select_u32(pelp_c[j], elp_copy_c[j], v & bounds);
    }
    elp_deg = ct_select_u32(elp_deg, tmp, v);
    pd = ct_select_u32(pd, d, v);
    pp = (int)ct_select_u32((uint32_t)pp, 2U * i, v);

    v = ct_lt_u32(i, ANSA_BCH_T - 1U) & in_bounds;
    d = ct_select_u32(
        d, (i < ANSA_BCH_T - 1U) ? syn[2U * i + 2U] : 0U, v);
    elp_deg++;
    for (j = 1; j <= ANSA_BCH_T; j++) {
      const uint32_t active = ct_lt_u32(j, elp_deg) & v;
      const uint32_t syn_index =
          (j <= 2U * i + 2U) ? (2U * i + 2U - j) : 0U;
      const uint32_t syn_val = syn[syn_index];
      const uint32_t elp_val = elp_c[j];
      const uint32_t nonzero =
          ct_nonzero_u32(elp_val) & ct_nonzero_u32(syn_val) & active;

      d ^= ((uint32_t)gf_mul(elp_val, syn_val)) & ct_mask_u32(nonzero);
    }
    elp_deg--;
  }

  *deg = elp_deg;
  result = (int)ct_select_u32(elp_deg, (uint32_t)-1,
                              ct_lt_u32(ANSA_BCH_T, elp_deg));
  ansa_bch_secure_clean_internal(pelp_c, sizeof(pelp_c));
  ansa_bch_secure_clean_internal(elp_copy_c, sizeof(elp_copy_c));
  ansa_bch_secure_clean_internal(update, sizeof(update));
  ansa_bch_secure_clean_internal(&d, sizeof(d));
  ansa_bch_secure_clean_internal(&tmp, sizeof(tmp));
  ansa_bch_secure_clean_internal(&pd, sizeof(pd));
  ansa_bch_secure_clean_internal(&factor, sizeof(factor));
  ansa_bch_secure_clean_internal(&elp_deg, sizeof(elp_deg));
  ansa_bch_secure_clean_internal(&pelp_deg, sizeof(pelp_deg));
  ansa_bch_secure_clean_internal(&pp, sizeof(pp));
  return result;
}

static int chien_search_and_fix(const uint32_t p[ANSA_BCH_T + 1U],
                                uint8_t data[ANSA_BCH_DATA_BYTES], int d) {
  uint16_t terms[ANSA_BCH_T + 1U] = {0};
  const uint32_t d_as_u32 = (uint32_t)d;
  const uint32_t d_ok = (d_as_u32 >> 31) ^ 1U;
  const uint32_t d_u = d_as_u32 & ct_mask_u32(d_ok);
  const uint32_t p0 = p[0];
  const uint32_t pd = ct_load_u32(p, ANSA_BCH_T + 1U, d_u);
  const uint32_t inv_pd = gf_inv(pd);
  const uint32_t pd_nonzero = ct_nonzero_u32(pd);
  const uint32_t syn0 =
      ((uint32_t)gf_mul(p0, inv_pd)) &
      ct_mask_u32(ct_nonzero_u32(p0) & pd_nonzero);
  uint32_t count = 0;
  uint32_t stopped = 0;
  int result;
  unsigned int i;

  for (i = 1; i <= ANSA_BCH_T; i++) {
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

  for (i = 1; i <= ANSA_BCH_FIELD_N; i++) {
    uint32_t syn = syn0;
    unsigned int j;
    uint32_t root;

    for (j = 1; j <= ANSA_BCH_T; j++) {
      syn ^= (uint32_t)terms[j];
    }

    root = ct_zero_u32(syn) & (stopped ^ 1U) & d_ok;
    if (i <= ANSA_BCH_DATA_BITS) {
      const uint32_t converted = i - 1U;
      const uint8_t bit = (uint8_t)(1U << (7U - (converted & 7U)));
      data[converted >> 3] ^= (uint8_t)(bit & ct_mask_u32(root));
    }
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
#if ANSA_BCH_T >= 15U
    terms[15] = gf_mul_alpha_pow(terms[15], 15U);
#endif
#if ANSA_BCH_T >= 16U
    terms[16] = gf_mul_alpha_pow(terms[16], 16U);
#endif
#if ANSA_BCH_T >= 17U
    terms[17] = gf_mul_alpha_pow(terms[17], 17U);
#endif
#if ANSA_BCH_T >= 18U
    terms[18] = gf_mul_alpha_pow(terms[18], 18U);
#endif
#if ANSA_BCH_T >= 19U
    terms[19] = gf_mul_alpha_pow(terms[19], 19U);
#endif
#if ANSA_BCH_T >= 20U
    terms[20] = gf_mul_alpha_pow(terms[20], 20U);
#endif
#if ANSA_BCH_T >= 21U
    terms[21] = gf_mul_alpha_pow(terms[21], 21U);
#endif
  }

  result =
      (int)(count & ct_mask_u32(ct_eq_u32(count, d_u) & d_ok));
  ansa_bch_secure_clean_internal(terms, sizeof(terms));
  ansa_bch_secure_clean_internal(&count, sizeof(count));
  ansa_bch_secure_clean_internal(&stopped, sizeof(stopped));
  ansa_bch_secure_clean_internal(&d, sizeof(d));
  return result;
}

static uint32_t decode_bch_const(uint8_t data[ANSA_BCH_DATA_BYTES],
                                 uint32_t ecc[ANSA_BCH_ECC_WORDS]) {
  uint32_t syn[ANSA_BCH_SYNDROMES];
  uint32_t elp_c[ANSA_BCH_T + 1U];
  uint32_t deg = 0;
  uint32_t err_ok;
  uint32_t result;
  int err;
  int nroots;

  compute_syndromes(ecc, syn);
  err = compute_error_locator_polynomial(syn, elp_c, &deg);
  nroots = chien_search_and_fix(elp_c, data, err);

  err_ok = (((uint32_t)err) >> 31) ^ 1U;
  err_ok &= ct_eq_u32((uint32_t)nroots, (uint32_t)err);
  result = err_ok;
  ansa_bch_secure_clean_internal(syn, sizeof(syn));
  ansa_bch_secure_clean_internal(elp_c, sizeof(elp_c));
  ansa_bch_secure_clean_internal(&deg, sizeof(deg));
  ansa_bch_secure_clean_internal(&err_ok, sizeof(err_ok));
  ansa_bch_secure_clean_internal(&err, sizeof(err));
  ansa_bch_secure_clean_internal(&nroots, sizeof(nroots));
  return result;
}

int ANSA_BCH_FUNC_INIT(void) {
#if defined(__aarch64__)
  unsigned int expected =
      atomic_load_explicit(&ansa_bch_dit_state, memory_order_acquire);

  if (expected != ANSA_BCH_DIT_UNINITIALIZED) {
    while (expected == ANSA_BCH_DIT_INITIALIZING) {
      expected =
          atomic_load_explicit(&ansa_bch_dit_state, memory_order_acquire);
    }
    return 0;
  }

  if (atomic_compare_exchange_strong_explicit(
          &ansa_bch_dit_state, &expected, ANSA_BCH_DIT_INITIALIZING,
          memory_order_acquire, memory_order_relaxed)) {
    const unsigned int detected =
        ansa_bch_detect_dit() ? ANSA_BCH_DIT_SUPPORTED
                              : ANSA_BCH_DIT_UNSUPPORTED;

    atomic_store_explicit(&ansa_bch_dit_state, detected,
                          memory_order_release);
  } else {
    while (expected == ANSA_BCH_DIT_INITIALIZING) {
      expected =
          atomic_load_explicit(&ansa_bch_dit_state, memory_order_acquire);
    }
  }
#endif
  return 0;
}

#if defined(__aarch64__)
static inline void ansa_bch_write_dit(void) {
  /* Encoding MSR DIT,#1 directly keeps generic AArch64 builds portable. */
  __asm__ volatile(".inst 0xd503415f" ::: "memory");
}

static void __attribute__((noinline)) ansa_bch_enable_dit_slow(void) {
  (void)ANSA_BCH_FUNC_INIT();
  if (atomic_load_explicit(&ansa_bch_dit_state, memory_order_relaxed) ==
      ANSA_BCH_DIT_SUPPORTED) {
    ansa_bch_write_dit();
  }
}
#endif

void ANSA_BCH_FUNC_ENABLE_DIT(void) {
#if defined(__aarch64__)
  unsigned int state =
      atomic_load_explicit(&ansa_bch_dit_state, memory_order_relaxed);

  if (state == ANSA_BCH_DIT_SUPPORTED) {
    ansa_bch_write_dit();
  } else if (state != ANSA_BCH_DIT_UNSUPPORTED) {
    ansa_bch_enable_dit_slow();
  }
#endif
}

int ANSA_BCH_FUNC_38429_ENCODE(uint8_t codeword[ANSA_BCH_CODE_BYTES],
                               const uint8_t *msg, size_t msg_bytes) {
  uint8_t data[ANSA_BCH_DATA_BYTES];
  uint32_t ecc_words[ANSA_BCH_ECC_WORDS];

  if (codeword == NULL || msg == NULL || msg_bytes == 0U ||
      msg_bytes > ANSA_BCH_PAYLOAD_MAX_BYTES) {
    return -1;
  }

  memset(data, 0, sizeof(data));
  memcpy(data, msg, msg_bytes);
  encode_bch_words(ecc_words, data);

  memset(codeword, 0, ANSA_BCH_CODE_BYTES);
  memcpy(codeword, data, ANSA_BCH_DATA_BYTES);
  store_ecc(codeword + ANSA_BCH_DATA_BYTES, ecc_words);
  ansa_bch_secure_clean_internal(data, sizeof(data));
  ansa_bch_secure_clean_internal(ecc_words, sizeof(ecc_words));
  return 0;
}

int ANSA_BCH_FUNC_38429_DECODE_CHECKED(
    uint8_t *msg, size_t msg_bytes,
    const uint8_t codeword[ANSA_BCH_CODE_BYTES]) {
  uint8_t data[ANSA_BCH_DATA_BYTES];
  uint8_t recv_ecc[ANSA_BCH_ECC_BYTES];
  uint32_t calc_ecc[ANSA_BCH_ECC_WORDS];
  uint32_t recv_ecc_words[ANSA_BCH_ECC_WORDS];
  uint8_t bad = 0;
  uint32_t ok;
  int result;
  size_t i;

#ifdef ANSA_BCH_ALLOW_NON_CT_CLEAN_FASTPATH
  uint32_t diff = 0;
#endif
  if (msg == NULL || codeword == NULL || msg_bytes == 0U ||
      msg_bytes > ANSA_BCH_PAYLOAD_MAX_BYTES) {
    return -1;
  }

  memcpy(data, codeword, ANSA_BCH_DATA_BYTES);
  memcpy(recv_ecc, codeword + ANSA_BCH_DATA_BYTES, ANSA_BCH_ECC_BYTES);
  bad = (uint8_t)(codeword[ANSA_BCH_CODE_BYTES - 1U] & 1U);
  recv_ecc[ANSA_BCH_ECC_BYTES - 1U] &= 0xfeU;

  encode_bch_words(calc_ecc, data);
  load_ecc(recv_ecc_words, recv_ecc);
  for (i = 0; i < ANSA_BCH_ECC_WORDS; i++) {
    calc_ecc[i] ^= recv_ecc_words[i];
#ifdef ANSA_BCH_ALLOW_NON_CT_CLEAN_FASTPATH
    diff |= calc_ecc[i];
#endif
  }

#ifdef ANSA_BCH_ALLOW_NON_CT_CLEAN_FASTPATH
  diff |= (uint32_t)(codeword[ANSA_BCH_CODE_BYTES - 1U] & 1U);
  if (!diff) {
    memcpy(msg, data, msg_bytes);
    result = 0;
    goto cleanup;
  }
#endif
  ok = decode_bch_const(data, calc_ecc);
  for (i = msg_bytes; i < ANSA_BCH_DATA_BYTES; i++) {
    bad |= data[i];
  }
  ok &= ct_zero_u32((uint32_t)bad);
  memcpy(msg, data, msg_bytes);
  result = (int)ok - 1;

#ifdef ANSA_BCH_ALLOW_NON_CT_CLEAN_FASTPATH
cleanup:
#endif
  ansa_bch_secure_clean_internal(data, sizeof(data));
  ansa_bch_secure_clean_internal(recv_ecc, sizeof(recv_ecc));
  ansa_bch_secure_clean_internal(calc_ecc, sizeof(calc_ecc));
  ansa_bch_secure_clean_internal(recv_ecc_words, sizeof(recv_ecc_words));
  ansa_bch_secure_clean_internal(&bad, sizeof(bad));
  ansa_bch_secure_clean_internal(&ok, sizeof(ok));
#ifdef ANSA_BCH_ALLOW_NON_CT_CLEAN_FASTPATH
  ansa_bch_secure_clean_internal(&diff, sizeof(diff));
#endif
  return result;
}

int ANSA_BCH_FUNC_38429_HAS_ERROR_CT(
    const uint8_t codeword[ANSA_BCH_CODE_BYTES]) {
  uint32_t calc_ecc[ANSA_BCH_ECC_WORDS];
  uint32_t recv_ecc_words[ANSA_BCH_ECC_WORDS];
  uint8_t recv_ecc[ANSA_BCH_ECC_BYTES];
  uint32_t diff = 0;
  int result;
  size_t i;

  if (codeword == NULL) {
    return -1;
  }

  encode_bch_words(calc_ecc, codeword);
  memcpy(recv_ecc, codeword + ANSA_BCH_DATA_BYTES, ANSA_BCH_ECC_BYTES);
  recv_ecc[ANSA_BCH_ECC_BYTES - 1U] &= 0xfeU;
  load_ecc(recv_ecc_words, recv_ecc);
  for (i = 0; i < ANSA_BCH_ECC_WORDS; i++) {
    diff |= calc_ecc[i] ^ recv_ecc_words[i];
  }
  diff |= (uint32_t)(codeword[ANSA_BCH_CODE_BYTES - 1U] & 1U);
  result = (int)ct_nonzero_u32(diff);
  ansa_bch_secure_clean_internal(calc_ecc, sizeof(calc_ecc));
  ansa_bch_secure_clean_internal(recv_ecc_words, sizeof(recv_ecc_words));
  ansa_bch_secure_clean_internal(recv_ecc, sizeof(recv_ecc));
  ansa_bch_secure_clean_internal(&diff, sizeof(diff));
  return result;
}

int ANSA_BCH_FUNC_38429_DECODE(uint8_t *msg, size_t msg_bytes,
                               const uint8_t codeword[ANSA_BCH_CODE_BYTES]) {
  return ANSA_BCH_FUNC_38429_DECODE_CHECKED(msg, msg_bytes, codeword);
}

int ANSA_BCH_FUNC_38529_ENCODE(uint8_t codeword[ANSA_BCH_CODE_BYTES],
                               const uint8_t *msg, size_t msg_bytes) {
  return ANSA_BCH_FUNC_38429_ENCODE(codeword, msg, msg_bytes);
}

int ANSA_BCH_FUNC_38529_DECODE(uint8_t *msg, size_t msg_bytes,
                               const uint8_t codeword[ANSA_BCH_CODE_BYTES]) {
  return ANSA_BCH_FUNC_38429_DECODE(msg, msg_bytes, codeword);
}

int ANSA_BCH_FUNC_38529_HAS_ERROR_CT(
    const uint8_t codeword[ANSA_BCH_CODE_BYTES]) {
  return ANSA_BCH_FUNC_38429_HAS_ERROR_CT(codeword);
}
