#include <stddef.h>
#include <stdint.h>
#include <string.h>

#if defined(ANSA_BCH_LOCATOR_PROFILE)
extern void ansa_bch_locator_mark(unsigned int phase);
#define ANSA_BCH_LOCATOR_MARK(phase) ansa_bch_locator_mark(phase)
#else
#define ANSA_BCH_LOCATOR_MARK(phase) ((void)(phase))
#endif

#define ANSA_BCH_BACKEND_SCALAR 1
#define ANSA_BCH_BACKEND_ARM_PMULL 2

#ifndef ANSA_BCH_BACKEND
#define ANSA_BCH_BACKEND ANSA_BCH_BACKEND_SCALAR
#endif

#if ANSA_BCH_BACKEND != ANSA_BCH_BACKEND_SCALAR && \
    ANSA_BCH_BACKEND != ANSA_BCH_BACKEND_ARM_PMULL
#error "ANSA_BCH_BACKEND must select SCALAR or ARM_PMULL"
#endif

#if ANSA_BCH_BACKEND != ANSA_BCH_BACKEND_ARM_PMULL
#undef ANSA_BCH_ARM_MASKED_TABLE_CHIEN_LOG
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

#if defined(ANSA_BCH_ARM_MASKED_TABLE_GF) && !defined(ANSA_BCH_TAB_A_LOG)
#error "ANSA_BCH_ARM_MASKED_TABLE_GF requires the field log table"
#endif

#if defined(ANSA_BCH_ARM_MASKED_TABLE_CHIEN_LOG) && \
    !defined(ANSA_BCH_ARM_MASKED_TABLE_GF)
#error "ANSA_BCH_ARM_MASKED_TABLE_CHIEN_LOG requires masked-table field access"
#endif

#if defined(ANSA_BCH_ARM_MASKED_TABLE_CHIEN_LOG) && \
    defined(ANSA_BCH_AFFINE_CHIEN_MASK)
#error "log-domain Chien terms and affine Chien encoding are incompatible"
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

#if defined(ANSA_BCH_NEON_CT_PRIMITIVES) && \
    ANSA_BCH_BACKEND == ANSA_BCH_BACKEND_ARM_PMULL

static uint32_t ct_nonzero_u32(uint32_t x) {
  uint32_t result;

  __asm__ volatile("dup v31.2s, %w1\n\t"
                   "cmtst v31.2s, v31.2s, v31.2s\n\t"
                   "umov %w0, v31.s[0]\n\t"
                   "lsr %w0, %w0, #31"
                   : "=r"(result)
                   : "r"(x)
                   : "v31");
  return result;
}

static uint32_t ct_zero_u32(uint32_t x) {
  uint32_t result;

  __asm__ volatile("dup v31.2s, %w1\n\t"
                   "cmeq v31.2s, v31.2s, #0\n\t"
                   "umov %w0, v31.s[0]\n\t"
                   "lsr %w0, %w0, #31"
                   : "=r"(result)
                   : "r"(x)
                   : "v31");
  return result;
}

static uint32_t ct_eq_u32(uint32_t x, uint32_t y) {
  uint32_t result;

  __asm__ volatile("dup v31.2s, %w1\n\t"
                   "dup v30.2s, %w2\n\t"
                   "cmeq v31.2s, v31.2s, v30.2s\n\t"
                   "umov %w0, v31.s[0]\n\t"
                   "lsr %w0, %w0, #31"
                   : "=r"(result)
                   : "r"(x), "r"(y)
                   : "v30", "v31");
  return result;
}

static uint32_t ct_lt_u32(uint32_t x, uint32_t y) {
  uint32_t result;

  __asm__ volatile("dup v31.2s, %w1\n\t"
                   "dup v30.2s, %w2\n\t"
                   "cmhi v31.2s, v30.2s, v31.2s\n\t"
                   "umov %w0, v31.s[0]\n\t"
                   "lsr %w0, %w0, #31"
                   : "=r"(result)
                   : "r"(x), "r"(y)
                   : "v30", "v31");
  return result;
}

static uint32_t ct_mask_u32(uint32_t bit) {
  uint32_t result;
  const uint32_t normalized = bit & 1U;

  __asm__ volatile("dup v31.2s, %w1\n\t"
                   "neg v31.2s, v31.2s\n\t"
                   "umov %w0, v31.s[0]"
                   : "=r"(result)
                   : "r"(normalized)
                   : "v31");
  return result;
}

static uint32_t ct_select_u32(uint32_t oldv, uint32_t newv, uint32_t bit) {
  uint32_t result;
  const uint32_t normalized = bit & 1U;

  __asm__ volatile("dup v31.2s, %w1\n\t"
                   "neg v31.2s, v31.2s\n\t"
                   "dup v30.2s, %w2\n\t"
                   "dup v29.2s, %w3\n\t"
                   "bsl v31.8b, v30.8b, v29.8b\n\t"
                   "umov %w0, v31.s[0]"
                   : "=r"(result)
                   : "r"(normalized), "r"(newv), "r"(oldv)
                   : "v29", "v30", "v31");
  return result;
}
#else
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
#endif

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

#if ANSA_BCH_BACKEND == ANSA_BCH_BACKEND_ARM_PMULL && \
    defined(ANSA_BCH_ARM_MASKED_TABLE_GF)
static __attribute__((noinline)) uint16_t ansa_bch_masked_table_select(
    const uint16_t table[ANSA_BCH_FIELD_N + 1U], uint32_t index) {
  uint16x8_t candidates =
      {0U, 1U, 2U, 3U, 4U, 5U, 6U, 7U};
  const uint16x8_t step = vdupq_n_u16(8U);
  uint16x8_t selected = vdupq_n_u16(0U);
  uint16x4_t folded;
  unsigned int offset;

  index &= ANSA_BCH_FIELD_N;
  __asm__ volatile("" : "+r"(index) : : "memory");
  for (offset = 0; offset <= ANSA_BCH_FIELD_N; offset += 8U) {
    const uint16x8_t match =
        vceqq_u16(candidates, vdupq_n_u16((uint16_t)index));
    selected = vorrq_u16(
        selected, vandq_u16(vld1q_u16(table + offset), match));
    candidates = vaddq_u16(candidates, step);
  }
  __asm__ volatile("" : "+w"(selected));
  folded = vorr_u16(vget_low_u16(selected), vget_high_u16(selected));
  folded = vorr_u16(folded, vext_u16(folded, folded, 2));
  folded = vorr_u16(folded, vext_u16(folded, folded, 1));
  return vget_lane_u16(folded, 0);
}

static inline uint16_t gf_mul_masked_table(uint32_t a, uint32_t b) {
  const uint32_t field_a = a & ANSA_BCH_FIELD_N;
  const uint32_t field_b = b & ANSA_BCH_FIELD_N;
  const uint32_t log_a =
      ansa_bch_masked_table_select(ANSA_BCH_TAB_A_LOG, field_a);
  const uint32_t log_b =
      ansa_bch_masked_table_select(ANSA_BCH_TAB_A_LOG, field_b);
  const uint32_t exponent = ct_reduce_mod_511(log_a + log_b);
  const uint32_t product =
      ansa_bch_masked_table_select(ANSA_BCH_TAB_A_POW, exponent);
  const uint32_t nonzero =
      ct_nonzero_u32(field_a) & ct_nonzero_u32(field_b);

  return (uint16_t)(product & ct_mask_u32(nonzero));
}

static inline uint16_t gf_square_masked_table(uint32_t a) {
  const uint32_t field_a = a & ANSA_BCH_FIELD_N;
  const uint32_t log_a =
      ansa_bch_masked_table_select(ANSA_BCH_TAB_A_LOG, field_a);
  const uint32_t exponent = ct_reduce_mod_511(2U * log_a);
  const uint32_t square =
      ansa_bch_masked_table_select(ANSA_BCH_TAB_A_POW, exponent);

  return (uint16_t)(square & ct_mask_u32(ct_nonzero_u32(field_a)));
}

static inline uint16_t gf_mul_alpha_pow_masked_table(
    uint32_t a, unsigned int exponent) {
  const uint32_t field_a = a & ANSA_BCH_FIELD_N;
  const uint32_t log_a =
      ansa_bch_masked_table_select(ANSA_BCH_TAB_A_LOG, field_a);
  const uint32_t product = ansa_bch_masked_table_select(
      ANSA_BCH_TAB_A_POW, ct_reduce_mod_511(log_a + exponent));

  return (uint16_t)(product & ct_mask_u32(ct_nonzero_u32(field_a)));
}

static inline uint16_t gf_inv_masked_table(uint32_t a) {
  const uint32_t field_a = a & ANSA_BCH_FIELD_N;
  const uint32_t log_a =
      ansa_bch_masked_table_select(ANSA_BCH_TAB_A_LOG, field_a);
  const uint32_t inverse = ansa_bch_masked_table_select(
      ANSA_BCH_TAB_A_POW, ct_reduce_mod_511(ANSA_BCH_FIELD_N - log_a));

  return (uint16_t)(inverse & ct_mask_u32(ct_nonzero_u32(field_a)));
}
#endif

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
static inline uint16_t gf_mul_pmull_raw(uint32_t a, uint32_t b) {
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

#if defined(ANSA_BCH_PMULL_MASKED_OPERANDS)
static _Thread_local uint32_t ansa_bch_pmull_mask_state = UINT32_C(0x6d2b79f5);

static inline uint32_t ansa_bch_pmull_next_mask(void) {
  uint32_t x = ansa_bch_pmull_mask_state;

  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  ansa_bch_pmull_mask_state = x;
  return x & ANSA_BCH_FIELD_N;
}

static inline uint16_t gf_mul_pmull(uint32_t a, uint32_t b) {
  const uint32_t r = ansa_bch_pmull_next_mask();
  const uint32_t s = ansa_bch_pmull_next_mask();
  const uint32_t ar = (a & ANSA_BCH_FIELD_N) ^ r;
  const uint32_t bs = (b & ANSA_BCH_FIELD_N) ^ s;

  return (uint16_t)(gf_mul_pmull_raw(ar, bs) ^
                    gf_mul_pmull_raw(ar, s) ^
                    gf_mul_pmull_raw(r, bs) ^ gf_mul_pmull_raw(r, s));
}
#else
static inline uint16_t gf_mul_pmull(uint32_t a, uint32_t b) {
  return gf_mul_pmull_raw(a, b);
}
#endif
#endif

#if ANSA_BCH_BACKEND == ANSA_BCH_BACKEND_ARM_PMULL && \
    defined(ANSA_BCH_NEON_LOGIC_GF)
static inline uint32x2_t gf_mul_neon_logic_vec(uint32x2_t va,
                                               uint32x2_t vb) {
  const uint32x2_t one = vdup_n_u32(1U);
  const uint32x2_t modulus = vdup_n_u32(0x211U);
  uint32x2_t result = vdup_n_u32(0U);
  unsigned int i;

  for (i = 0; i < ANSA_BCH_M; i++) {
    const uint32x2_t product_mask = vreinterpret_u32_s32(
        vneg_s32(vreinterpret_s32_u32(vand_u32(vb, one))));
    const uint32x2_t reduction_mask = vreinterpret_u32_s32(
        vneg_s32(vreinterpret_s32_u32(vshr_n_u32(va, ANSA_BCH_M - 1U))));

    result = veor_u32(result, vand_u32(va, product_mask));
    vb = vshr_n_u32(vb, 1);
    va = veor_u32(vshl_n_u32(va, 1), vand_u32(modulus, reduction_mask));
  }
  __asm__ volatile("" : "+w"(result));
  return result;
}

static inline uint16_t gf_mul_neon_logic(uint32_t a, uint32_t b) {
  const uint32x2_t va = vdup_n_u32(a & ANSA_BCH_FIELD_N);
  const uint32x2_t vb = vdup_n_u32(b & ANSA_BCH_FIELD_N);
  const uint32x2_t result = gf_mul_neon_logic_vec(va, vb);

  return (uint16_t)(vget_lane_u32(result, 0) & ANSA_BCH_FIELD_N);
}
#endif

static inline uint16_t gf_mul(uint32_t a, uint32_t b) {
#if ANSA_BCH_BACKEND == ANSA_BCH_BACKEND_ARM_PMULL && \
    defined(ANSA_BCH_ARM_MASKED_TABLE_GF)
  return gf_mul_masked_table(a, b);
#elif ANSA_BCH_BACKEND == ANSA_BCH_BACKEND_ARM_PMULL && \
    defined(ANSA_BCH_NEON_LOGIC_GF)
  return gf_mul_neon_logic(a, b);
#elif ANSA_BCH_BACKEND == ANSA_BCH_BACKEND_ARM_PMULL
  return gf_mul_pmull(a, b);
#else
  return gf_mul_scalar(a, b);
#endif
}

static inline uint16_t gf_square(uint32_t a) {
#if ANSA_BCH_BACKEND == ANSA_BCH_BACKEND_ARM_PMULL && \
    defined(ANSA_BCH_ARM_MASKED_TABLE_GF)
  return gf_square_masked_table(a);
#elif ANSA_BCH_BACKEND == ANSA_BCH_BACKEND_ARM_PMULL && \
    defined(ANSA_BCH_NEON_LOGIC_GF)
  return gf_mul_neon_logic(a, a);
#elif ANSA_BCH_BACKEND == ANSA_BCH_BACKEND_ARM_PMULL && \
    !defined(ANSA_BCH_PMULL_SCALAR_SQUARE)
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
#if ANSA_BCH_BACKEND == ANSA_BCH_BACKEND_ARM_PMULL && \
    defined(ANSA_BCH_ARM_MASKED_TABLE_GF)
  return gf_mul_alpha_pow_masked_table(a, exponent);
#elif ANSA_BCH_BACKEND == ANSA_BCH_BACKEND_ARM_PMULL && \
    !defined(ANSA_BCH_PMULL_SCALAR_ALPHA_POW)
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

static inline uint16_t gf_inv(uint32_t a) {
#if ANSA_BCH_BACKEND == ANSA_BCH_BACKEND_ARM_PMULL && \
    defined(ANSA_BCH_ARM_MASKED_TABLE_GF)
  return gf_inv_masked_table(a);
#else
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
#endif
}

#if defined(ANSA_BCH_AFFINE_LOCATOR_MASK)
static _Thread_local uint64_t ansa_bch_affine_mask_state =
    UINT64_C(0x243f6a8885a308d3);
#if defined(ANSA_BCH_AFFINE_CHIEN_MASK)
static _Thread_local uint32_t ansa_bch_affine_active_mask;
static _Thread_local uint16_t
    ansa_bch_affine_alpha_adjust[ANSA_BCH_T + 1U];
#endif

static uint32_t ansa_bch_affine_next_raw_mask(void) {
  uint64_t x;

  ansa_bch_affine_mask_state += UINT64_C(0x9e3779b97f4a7c15);
  x = ansa_bch_affine_mask_state;
  x = (x ^ (x >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
  x = (x ^ (x >> 27)) * UINT64_C(0x94d049bb133111eb);
  x ^= x >> 31;
  return (uint32_t)x & ANSA_BCH_FIELD_N;
}

static uint32_t ansa_bch_affine_normalize_mask(uint32_t mask) {
  mask &= ANSA_BCH_FIELD_N;
#if defined(ANSA_BCH_AFFINE_FIXED_MASK)
  (void)mask;
  return ANSA_BCH_FIELD_N;
#elif defined(ANSA_BCH_AFFINE_UNIFORM_MASK)
  return mask;
#else
  return mask | ct_zero_u32(mask);
#endif
}

static uint32_t ansa_bch_affine_next_mask(void) {
  return ansa_bch_affine_normalize_mask(ansa_bch_affine_next_raw_mask());
}

static uint32_t ansa_bch_affine_round_mask(const uint8_t *mask_bytes,
                                            unsigned int round) {
  uint32_t mask;

  if (mask_bytes == NULL) {
    return ansa_bch_affine_next_mask();
  }
  mask = (uint32_t)mask_bytes[2U * round];
  mask |= (uint32_t)mask_bytes[2U * round + 1U] << 8;
  return ansa_bch_affine_normalize_mask(mask);
}

#if defined(ANSA_BCH_AFFINE_SYNDROME_MASK)
static uint32_t ansa_bch_affine_syndrome_mask(
    const uint8_t *mask_bytes, size_t mask_bytes_len, unsigned int syndrome) {
  const size_t low = syndrome % mask_bytes_len;
  const size_t high = (syndrome + ANSA_BCH_T) % mask_bytes_len;
  const uint32_t mask = (uint32_t)mask_bytes[low] |
                        ((uint32_t)mask_bytes[high] << 8);

  return ansa_bch_affine_normalize_mask(mask);
}
#endif

static uint16_t gf_mul_affine(uint32_t a, uint32_t b, uint32_t mask) {
#if defined(ANSA_BCH_AFFINE_SCAN_DIRECT)
  return (uint16_t)(gf_mul(a ^ mask, b ^ mask) ^ mask);
#elif defined(ANSA_BCH_AFFINE_REFRESH_MUL)
  const uint32_t mask_a = ansa_bch_affine_next_raw_mask();
  const uint32_t mask_b = ansa_bch_affine_next_raw_mask();
  const uint32_t a_masked = a ^ mask ^ mask_a;
  const uint32_t b_masked = b ^ mask ^ mask_b;

  return (uint16_t)(gf_mul(a_masked, b_masked) ^
                    gf_mul(a_masked, mask_b) ^
                    gf_mul(mask_a, b_masked) ^ gf_mul(mask_a, mask_b) ^
                    mask);
#else
  return (uint16_t)(gf_mul(a, b) ^ gf_mul(a, mask) ^ gf_mul(mask, b) ^
                    gf_mul(mask, mask) ^ mask);
#endif
}

/* Direct-scan inversion operates on the decoded value in one protected scan. */
#if !defined(ANSA_BCH_AFFINE_SCAN_DIRECT)
static uint16_t gf_square_affine(uint32_t a, uint32_t mask) {
  return gf_mul_affine(a, a, mask);
}
#endif

static uint16_t gf_inv_affine(uint32_t a, uint32_t mask) {
#if defined(ANSA_BCH_AFFINE_SCAN_DIRECT)
  return (uint16_t)(gf_inv(a ^ mask) ^ mask);
#else
  uint16_t a3;
  uint16_t a15;
  uint16_t a255;
  uint16_t r;
  unsigned int i;

  r = gf_square_affine(a, mask);
  a3 = gf_mul_affine(r, a, mask);
  r = gf_square_affine(a3, mask);
  r = gf_square_affine(r, mask);
  a15 = gf_mul_affine(r, a3, mask);
  r = a15;
  for (i = 0; i < 4U; i++) {
    r = gf_square_affine(r, mask);
  }
  a255 = gf_mul_affine(r, a15, mask);
  return gf_square_affine(a255, mask);
#endif
}
#endif

static inline uint32_t ansa_bch_chien_zero_internal(void) {
#if defined(ANSA_BCH_AFFINE_CHIEN_MASK)
  return ansa_bch_affine_active_mask;
#else
  return 0U;
#endif
}

static inline uint32_t ansa_bch_chien_nonzero_internal(uint32_t a) {
  return ct_nonzero_u32(a ^ ansa_bch_chien_zero_internal());
}

static inline uint32_t ansa_bch_chien_is_zero_internal(uint32_t a) {
  return ct_zero_u32(a ^ ansa_bch_chien_zero_internal());
}

static inline uint16_t ansa_bch_chien_inv_internal(uint32_t a) {
#if defined(ANSA_BCH_AFFINE_CHIEN_MASK)
  return gf_inv_affine(a, ansa_bch_affine_active_mask);
#else
  return gf_inv(a);
#endif
}

static inline uint32_t ansa_bch_chien_mul_selected_internal(
    uint32_t a, uint32_t b, uint32_t bit) {
#if defined(ANSA_BCH_AFFINE_CHIEN_MASK)
  const uint32_t mask = ansa_bch_affine_active_mask;

  return ct_select_u32(mask, gf_mul_affine(a, b, mask), bit);
#else
  return ((uint32_t)gf_mul(a, b)) & ct_mask_u32(bit);
#endif
}

static inline void ansa_bch_chien_prepare_internal(void) {
#if defined(ANSA_BCH_AFFINE_CHIEN_MASK)
  unsigned int i;

  for (i = 0; i <= ANSA_BCH_T; i++) {
    ansa_bch_affine_alpha_adjust[i] =
        (uint16_t)(gf_mul_alpha_pow(ansa_bch_affine_active_mask, i) ^
                   ansa_bch_affine_active_mask);
  }
#endif
}

static inline void ansa_bch_chien_refresh_internal(
    uint16_t terms[ANSA_BCH_T + 1U], uint32_t *syn0) {
#if defined(ANSA_BCH_AFFINE_CHIEN_MASK) && \
    defined(ANSA_BCH_AFFINE_CHIEN_REFRESH_POINTS)
  const uint32_t old_mask = ansa_bch_affine_active_mask;
  const uint32_t new_mask = ansa_bch_affine_next_mask();
  const uint32_t delta = old_mask ^ new_mask;
  unsigned int i;

  *syn0 ^= delta;
  for (i = 0; i <= ANSA_BCH_T; i++) {
    terms[i] = (uint16_t)((uint32_t)terms[i] ^ delta);
  }
  ansa_bch_affine_active_mask = new_mask;
  ansa_bch_chien_prepare_internal();
#else
  (void)terms;
  (void)syn0;
#endif
}

static inline uint16_t ansa_bch_chien_mul_alpha_pow_internal(
    uint32_t a, unsigned int exponent) {
#if defined(ANSA_BCH_AFFINE_CHIEN_MASK)
  return (uint16_t)(gf_mul_alpha_pow(a, exponent) ^
                    ansa_bch_affine_alpha_adjust[exponent]);
#else
  return gf_mul_alpha_pow(a, exponent);
#endif
}

static inline uint32_t ansa_bch_chien_add_internal(uint32_t a, uint32_t b) {
#if defined(ANSA_BCH_AFFINE_CHIEN_TRAJECTORY_MASKS)
  return a ^ b;
#else
  return a ^ b ^ ansa_bch_chien_zero_internal();
#endif
}

static inline void ansa_bch_chien_trajectory_prepare_internal(
    uint16_t terms[ANSA_BCH_T + 1U], uint32_t *syn0,
    uint16_t term_masks[ANSA_BCH_T + 1U], uint32_t *syn0_mask) {
#if defined(ANSA_BCH_AFFINE_CHIEN_MASK) && \
    defined(ANSA_BCH_AFFINE_CHIEN_TRAJECTORY_MASKS)
  const uint32_t common_mask = ansa_bch_affine_active_mask;
  uint32_t new_mask = ansa_bch_affine_next_mask();
  unsigned int i;

  *syn0 ^= common_mask ^ new_mask;
  *syn0_mask = new_mask;
  for (i = 0; i <= ANSA_BCH_T; i++) {
    new_mask = ansa_bch_affine_next_mask();
    terms[i] = (uint16_t)((uint32_t)terms[i] ^ common_mask ^ new_mask);
    term_masks[i] = (uint16_t)new_mask;
  }
#else
  (void)terms;
  (void)syn0;
  (void)term_masks;
  *syn0_mask = ansa_bch_chien_zero_internal();
#endif
}

static inline uint32_t ansa_bch_chien_evaluation_mask_start_internal(
    uint32_t syn0_mask) {
#if defined(ANSA_BCH_AFFINE_CHIEN_TRAJECTORY_MASKS)
  return syn0_mask;
#else
  (void)syn0_mask;
  return ansa_bch_chien_zero_internal();
#endif
}

static inline uint32_t ansa_bch_chien_evaluation_mask_add_internal(
    uint32_t evaluation_mask, uint32_t term_mask) {
#if defined(ANSA_BCH_AFFINE_CHIEN_TRAJECTORY_MASKS)
  return evaluation_mask ^ term_mask;
#else
  (void)term_mask;
  return evaluation_mask;
#endif
}

static inline void ansa_bch_chien_trajectory_advance_internal(
    uint16_t terms[ANSA_BCH_T + 1U],
    uint16_t term_masks[ANSA_BCH_T + 1U]) {
#if defined(ANSA_BCH_AFFINE_CHIEN_TRAJECTORY_MASKS)
  unsigned int i;

  for (i = 1; i <= ANSA_BCH_T; i++) {
    terms[i] = gf_mul_alpha_pow(terms[i], i);
    term_masks[i] = gf_mul_alpha_pow(term_masks[i], i);
  }
#else
  (void)terms;
  (void)term_masks;
#endif
}

#if defined(ANSA_BCH_ARM_MASKED_TABLE_CHIEN_LOG)
static inline void ansa_bch_chien_log_prepare_internal(
    const uint16_t terms[ANSA_BCH_T + 1U],
    uint16_t term_logs[ANSA_BCH_T + 1U],
    uint16_t term_nonzero[ANSA_BCH_T + 1U]) {
  unsigned int i;

  for (i = 0; i <= ANSA_BCH_T; i++) {
    const uint32_t term = terms[i];

    term_logs[i] =
        ansa_bch_masked_table_select(ANSA_BCH_TAB_A_LOG, term);
    term_nonzero[i] = (uint16_t)ct_nonzero_u32(term);
  }
}

static inline uint32_t ansa_bch_chien_log_term_internal(
    uint32_t logarithm, uint32_t nonzero) {
  return ansa_bch_masked_table_select(ANSA_BCH_TAB_A_POW, logarithm) &
         ct_mask_u32(nonzero);
}

static inline void ansa_bch_chien_log_advance_internal(
    uint16_t term_logs[ANSA_BCH_T + 1U]) {
  unsigned int i;

  for (i = 1; i <= ANSA_BCH_T; i++) {
    term_logs[i] =
        (uint16_t)ct_reduce_mod_511((uint32_t)term_logs[i] + i);
  }
}
#endif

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

#if defined(ANSA_BCH_AFFINE_SYNDROME_MASK)
static void compute_syndromes_with_masks(
    uint32_t ecc[ANSA_BCH_ECC_WORDS],
    uint32_t syn[ANSA_BCH_SYNDROMES],
    uint32_t syn_masks[ANSA_BCH_SYNDROMES], const uint8_t *mask_bytes,
    size_t mask_bytes_len) {
  int s = (int)ANSA_BCH_ECC_BITS;
  unsigned int word;

  memset(syn, 0, ANSA_BCH_SYNDROMES * sizeof(syn[0]));
  memset(syn_masks, 0, ANSA_BCH_SYNDROMES * sizeof(syn_masks[0]));
  for (word = 0; word < ANSA_BCH_T; word++) {
    const uint32_t mask =
        ansa_bch_affine_syndrome_mask(mask_bytes, mask_bytes_len, word);

    syn[2U * word] = mask;
    syn_masks[2U * word] = mask;
  }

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
    syn_masks[2U * word + 1U] = (uint32_t)gf_square(syn_masks[word]);
  }
}
#endif

#if defined(ANSA_BCH_AFFINE_LOCATOR_MASK)
static int compute_error_locator_polynomial_with_masks(
    const uint32_t syn[ANSA_BCH_SYNDROMES],
    uint32_t elp_c[ANSA_BCH_T + 1U], uint32_t *deg,
    const uint8_t *locator_mask_bytes
#if defined(ANSA_BCH_AFFINE_SYNDROME_MASK)
    , const uint32_t *syn_masks
#endif
    ) {
  uint32_t pelp_c[2U * ANSA_BCH_T + 1U];
  uint32_t elp_copy_c[2U * ANSA_BCH_T + 1U];
  uint32_t update[ANSA_BCH_T + 1U];
  uint32_t field_mask =
      ansa_bch_affine_round_mask(locator_mask_bytes, 0U);
  uint32_t d = syn[0] ^ field_mask
#if defined(ANSA_BCH_AFFINE_SYNDROME_MASK)
               ^ ((syn_masks == NULL) ? 0U : syn_masks[0])
#endif
      ;
  uint32_t tmp = 0;
  uint32_t pd = 1U ^ field_mask;
  uint32_t factor = field_mask;
  uint32_t elp_deg = 0;
  uint32_t pelp_deg = 1;
  int pp = -1;
  int result;
  unsigned int i;

  for (i = 0; i < 2U * ANSA_BCH_T + 1U; i++) {
    pelp_c[i] = field_mask;
    elp_copy_c[i] = field_mask;
  }
  for (i = 0; i <= ANSA_BCH_T; i++) {
    update[i] = field_mask;
    elp_c[i] = field_mask;
  }
  pelp_c[0] = 1U ^ field_mask;
  elp_c[0] = 1U ^ field_mask;

  for (i = 0; i < ANSA_BCH_T; i++) {
#if defined(ANSA_BCH_AFFINE_REFRESH_ROUNDS)
    if (i != 0U) {
      const uint32_t new_mask =
          ansa_bch_affine_round_mask(locator_mask_bytes, i);
      const uint32_t delta = field_mask ^ new_mask;
      unsigned int remask_index;

      for (remask_index = 0; remask_index < 2U * ANSA_BCH_T + 1U;
           remask_index++) {
        pelp_c[remask_index] ^= delta;
        elp_copy_c[remask_index] ^= delta;
      }
      for (remask_index = 0; remask_index <= ANSA_BCH_T; remask_index++) {
        update[remask_index] ^= delta;
        elp_c[remask_index] ^= delta;
      }
      d ^= delta;
      pd ^= delta;
      factor ^= delta;
      field_mask = new_mask;
    }
#endif
    const uint32_t in_bounds = ct_lt_u32(elp_deg, ANSA_BCH_T + 1U);
    const uint32_t d_flag = ct_nonzero_u32(d ^ field_mask) & in_bounds;
    const int k = (int)(((uint32_t)((int)(2U * i) - pp)) &
                        ct_mask_u32(d_flag));
    unsigned int j;
    uint32_t v;

    ANSA_BCH_LOCATOR_MARK(0U);
    for (j = 0; j <= ANSA_BCH_T; j++) {
      const uint32_t bounds = ct_lt_u32(j, elp_deg + 1U);
      elp_copy_c[j] = ct_select_u32(elp_copy_c[j], elp_c[j],
                                    d_flag & bounds);
    }
    ANSA_BCH_LOCATOR_MARK(1U);

    factor = ct_select_u32(
        factor, gf_mul_affine(d, gf_inv_affine(pd, field_mask), field_mask),
        d_flag);
    ANSA_BCH_LOCATOR_MARK(2U);

    for (j = 0; j <= ANSA_BCH_T; j++) {
      const uint32_t active = ct_lt_u32(j, pelp_deg + 1U) & d_flag;
      const uint32_t pelp_val = pelp_c[j];
      const uint32_t nonzero =
          ct_nonzero_u32(pelp_val ^ field_mask) & active;
      const uint32_t product = gf_mul_affine(factor, pelp_val, field_mask);

      update[j] = ct_select_u32(field_mask, product, nonzero);
    }
    ANSA_BCH_LOCATOR_MARK(3U);
    for (j = 0; j <= ANSA_BCH_T; j++) {
      uint32_t newv = elp_c[j];
      unsigned int m;

      for (m = 0; m <= ANSA_BCH_T; m++) {
#if defined(ANSA_BCH_AFFINE_CYCLIC_MERGE)
        const uint32_t width = ANSA_BCH_T + 1U;
        const uint32_t k_u = (uint32_t)k;
        const uint32_t k_ge = ct_lt_u32(k_u, width) ^ 1U;
        const uint32_t k_mod = k_u - (width & ct_mask_u32(k_ge));
        const uint32_t original_index = m + k_u;
        const uint32_t valid = ct_lt_u32(original_index, width);
        const uint32_t sum = m + k_mod;
        const uint32_t sum_ge = ct_lt_u32(sum, width) ^ 1U;
        const uint32_t index = sum - (width & ct_mask_u32(sum_ge));
        const uint32_t addend =
            ct_select_u32(field_mask, update[m], valid);
        const uint32_t candidate = newv ^ addend ^ field_mask;
#else
        const uint32_t index = (uint32_t)((int)m + k);
        const uint32_t candidate = newv ^ update[m] ^ field_mask;
#endif

        newv = ct_select_u32(newv, candidate, ct_eq_u32(j, index));
      }
      elp_c[j] = newv;
    }
    ANSA_BCH_LOCATOR_MARK(4U);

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
    ANSA_BCH_LOCATOR_MARK(5U);

    v = ct_lt_u32(i, ANSA_BCH_T - 1U) & in_bounds;
    d = ct_select_u32(
        d,
        ((i < ANSA_BCH_T - 1U) ? syn[2U * i + 2U] : 0U) ^ field_mask
#if defined(ANSA_BCH_AFFINE_SYNDROME_MASK)
            ^ ((i < ANSA_BCH_T - 1U && syn_masks != NULL)
                   ? syn_masks[2U * i + 2U]
                   : 0U)
#endif
        ,
        v);
    elp_deg++;
    for (j = 1; j <= ANSA_BCH_T; j++) {
      const uint32_t active = ct_lt_u32(j, elp_deg) & v;
      const uint32_t syn_index =
          (j <= 2U * i + 2U) ? (2U * i + 2U - j) : 0U;
      const uint32_t syn_val = syn[syn_index] ^ field_mask
#if defined(ANSA_BCH_AFFINE_SYNDROME_MASK)
                               ^ ((syn_masks == NULL) ? 0U
                                                      : syn_masks[syn_index])
#endif
          ;
      const uint32_t elp_val = elp_c[j];
      const uint32_t nonzero = ct_nonzero_u32(elp_val ^ field_mask) &
                               ct_nonzero_u32(syn_val ^ field_mask) & active;
      const uint32_t product = gf_mul_affine(elp_val, syn_val, field_mask);
      const uint32_t candidate = d ^ product ^ field_mask;

      d = ct_select_u32(d, candidate, nonzero);
    }
    elp_deg--;
    ANSA_BCH_LOCATOR_MARK(6U);
  }

#if defined(ANSA_BCH_AFFINE_CHIEN_MASK)
  ansa_bch_affine_active_mask = field_mask;
#else
  for (i = 0; i <= ANSA_BCH_T; i++) {
    elp_c[i] ^= field_mask;
  }
#endif
  *deg = elp_deg;
  result = (int)ct_select_u32(elp_deg, (uint32_t)-1,
                              ct_lt_u32(ANSA_BCH_T, elp_deg));
  ansa_bch_secure_clean_internal(pelp_c, sizeof(pelp_c));
  ansa_bch_secure_clean_internal(elp_copy_c, sizeof(elp_copy_c));
  ansa_bch_secure_clean_internal(update, sizeof(update));
  ansa_bch_secure_clean_internal(&field_mask, sizeof(field_mask));
  ansa_bch_secure_clean_internal(&d, sizeof(d));
  ansa_bch_secure_clean_internal(&tmp, sizeof(tmp));
  ansa_bch_secure_clean_internal(&pd, sizeof(pd));
  ansa_bch_secure_clean_internal(&factor, sizeof(factor));
  ansa_bch_secure_clean_internal(&elp_deg, sizeof(elp_deg));
  ansa_bch_secure_clean_internal(&pelp_deg, sizeof(pelp_deg));
  ansa_bch_secure_clean_internal(&pp, sizeof(pp));
  return result;
}

static int compute_error_locator_polynomial(
    const uint32_t syn[ANSA_BCH_SYNDROMES],
    uint32_t elp_c[ANSA_BCH_T + 1U], uint32_t *deg) {
  return compute_error_locator_polynomial_with_masks(
      syn, elp_c, deg, NULL
#if defined(ANSA_BCH_AFFINE_SYNDROME_MASK)
      , NULL
#endif
  );
}
#else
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
    uint32_t in_bounds;
    uint32_t d_flag;
    int k;
    unsigned int j;
    uint32_t v;

    ANSA_BCH_LOCATOR_MARK(0U);
    in_bounds = ct_lt_u32(elp_deg, ANSA_BCH_T + 1U);
    d_flag = ct_nonzero_u32(d) & in_bounds;
    k = (int)(((uint32_t)((int)(2U * i) - pp)) & ct_mask_u32(d_flag));
    for (j = 0; j <= ANSA_BCH_T; j++) {
      const uint32_t bounds = ct_lt_u32(j, elp_deg + 1U);
      elp_copy_c[j] = ct_select_u32(elp_copy_c[j], elp_c[j],
                                    d_flag & bounds);
    }
    ANSA_BCH_LOCATOR_MARK(1U);

    factor = ct_select_u32(factor, gf_mul(d, gf_inv(pd)), d_flag);
    ANSA_BCH_LOCATOR_MARK(2U);

    for (j = 0; j <= ANSA_BCH_T; j++) {
      const uint32_t active = ct_lt_u32(j, pelp_deg + 1U) & d_flag;
      const uint32_t pelp_val = pelp_c[j];
      const uint32_t nonzero = ct_nonzero_u32(pelp_val) & active;

      update[j] = ((uint32_t)gf_mul(factor, pelp_val)) &
                  ct_mask_u32(nonzero);
    }
    ANSA_BCH_LOCATOR_MARK(3U);
    for (j = 0; j <= ANSA_BCH_T; j++) {
      uint32_t newv = elp_c[j];
      unsigned int m;

      for (m = 0; m <= ANSA_BCH_T; m++) {
        const uint32_t index = (uint32_t)((int)m + k);
        newv ^= update[m] & ct_mask_u32(ct_eq_u32(j, index));
      }
      elp_c[j] = newv;
    }
    ANSA_BCH_LOCATOR_MARK(4U);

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
    ANSA_BCH_LOCATOR_MARK(5U);

    v = ct_lt_u32(i, ANSA_BCH_T - 1U) & in_bounds;
    d = ct_select_u32(
        d, (i < ANSA_BCH_T - 1U) ? syn[2U * i + 2U] : 0U, v);
    elp_deg++;
#if ANSA_BCH_BACKEND == ANSA_BCH_BACKEND_ARM_PMULL && \
    defined(ANSA_BCH_NEON_LOGIC_GF) && \
    defined(ANSA_BCH_NEON_LOCATOR_ACCUM)
    {
      uint32x2_t d_vec = vdup_n_u32(d);

      for (j = 1; j <= ANSA_BCH_T; j++) {
        const uint32_t active = ct_lt_u32(j, elp_deg) & v;
        const uint32_t syn_index =
            (j <= 2U * i + 2U) ? (2U * i + 2U - j) : 0U;
        const uint32_t syn_val = syn[syn_index];
        const uint32_t elp_val = elp_c[j];
        const uint32_t nonzero =
            ct_nonzero_u32(elp_val) & ct_nonzero_u32(syn_val) & active;
        const uint32x2_t product = gf_mul_neon_logic_vec(
            vdup_n_u32(elp_val), vdup_n_u32(syn_val));
        const uint32x2_t mask = vdup_n_u32(ct_mask_u32(nonzero));

        d_vec = veor_u32(d_vec, vand_u32(product, mask));
      }
      __asm__ volatile("" : "+w"(d_vec));
      d = vget_lane_u32(d_vec, 0);
    }
#else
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
#endif
    elp_deg--;
    ANSA_BCH_LOCATOR_MARK(6U);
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
#endif

static int chien_search_and_fix(const uint32_t p[ANSA_BCH_T + 1U],
                                uint8_t data[ANSA_BCH_DATA_BYTES], int d) {
  uint16_t terms[ANSA_BCH_T + 1U] = {0};
  uint16_t term_masks[ANSA_BCH_T + 1U] = {0};
#if defined(ANSA_BCH_ARM_MASKED_TABLE_CHIEN_LOG)
  uint16_t term_logs[ANSA_BCH_T + 1U];
  uint16_t term_nonzero[ANSA_BCH_T + 1U];
#endif
  const uint32_t d_as_u32 = (uint32_t)d;
  const uint32_t d_ok = (d_as_u32 >> 31) ^ 1U;
  const uint32_t d_u = d_as_u32 & ct_mask_u32(d_ok);
  const uint32_t p0 = p[0];
  const uint32_t pd = ct_load_u32(p, ANSA_BCH_T + 1U, d_u);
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
  for (i = 0; i <= ANSA_BCH_T; i++) {
    terms[i] = (uint16_t)ansa_bch_chien_zero_internal();
  }
  for (i = 1; i <= ANSA_BCH_T; i++) {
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

  for (i = 1; i <= ANSA_BCH_FIELD_N; i++) {
    uint32_t syn;
    uint32_t evaluation_mask =
        ansa_bch_chien_evaluation_mask_start_internal(syn0_mask);
    unsigned int j;
    uint32_t root;

    ansa_bch_chien_refresh_internal(terms, &syn0);
    syn = syn0;
    for (j = 1; j <= ANSA_BCH_T; j++) {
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
    if (i <= ANSA_BCH_DATA_BITS) {
      const uint32_t converted = i - 1U;
      const uint8_t bit = (uint8_t)(1U << (7U - (converted & 7U)));
      data[converted >> 3] ^= (uint8_t)(bit & ct_mask_u32(root));
    }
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
#if ANSA_BCH_T >= 15U
    terms[15] = ansa_bch_chien_mul_alpha_pow_internal(terms[15], 15U);
#endif
#if ANSA_BCH_T >= 16U
    terms[16] = ansa_bch_chien_mul_alpha_pow_internal(terms[16], 16U);
#endif
#if ANSA_BCH_T >= 17U
    terms[17] = ansa_bch_chien_mul_alpha_pow_internal(terms[17], 17U);
#endif
#if ANSA_BCH_T >= 18U
    terms[18] = ansa_bch_chien_mul_alpha_pow_internal(terms[18], 18U);
#endif
#if ANSA_BCH_T >= 19U
    terms[19] = ansa_bch_chien_mul_alpha_pow_internal(terms[19], 19U);
#endif
#if ANSA_BCH_T >= 20U
    terms[20] = ansa_bch_chien_mul_alpha_pow_internal(terms[20], 20U);
#endif
#if ANSA_BCH_T >= 21U
    terms[21] = ansa_bch_chien_mul_alpha_pow_internal(terms[21], 21U);
#endif
#endif
  }

  result =
      (int)(count & ct_mask_u32(ct_eq_u32(count, d_u) & d_ok));
  ansa_bch_secure_clean_internal(terms, sizeof(terms));
  ansa_bch_secure_clean_internal(term_masks, sizeof(term_masks));
  ansa_bch_secure_clean_internal(&syn0_mask, sizeof(syn0_mask));
#if defined(ANSA_BCH_ARM_MASKED_TABLE_CHIEN_LOG)
  ansa_bch_secure_clean_internal(term_logs, sizeof(term_logs));
  ansa_bch_secure_clean_internal(term_nonzero, sizeof(term_nonzero));
#endif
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
