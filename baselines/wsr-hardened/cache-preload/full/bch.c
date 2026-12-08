/*
 * Based on original BCH library by Ivan Djelic. 
 *
*/
# define _BSD_SOURCE
# include <stdint.h>
# include <stdio.h>
# include <stdlib.h>
# include <string.h>
# include "bch.h"
# include "ecc.h"
# define MODULE_LICENSE(s)
# define MODULE_AUTHOR(s)
# define MODULE_DESCRIPTION(s)
# define EXPORT_SYMBOL_GPL(x)
# define GFP_KERNEL
# define kmalloc(size, flags) malloc(size)
# define kzalloc(size, flags) memset(malloc(size), 0, size)
# define kfree(ptr) free(ptr)
# define DIV_ROUND_UP(a, b) ((a + b - 1) / b)
# define ARRAY_SIZE(arr) (sizeof(arr) / sizeof(*(arr)))
# if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
#  define cpu_to_be32(x) __builtin_bswap32(x)
# else
#  define cpu_to_be32(x) (x)
# endif
# define fls(x) ({ \
	unsigned int __tmp = x; \
	unsigned int __count = 0; \
	while (__tmp >>= 1) \
		__count++; \
	__count + 1; \
})

#define EINVAL  100
#define EBADMSG 74
#if defined(CONFIG_BCH_CONST_PARAMS)
#define GF_M(_p)               (CONFIG_BCH_CONST_M)
#define GF_T(_p)               (CONFIG_BCH_CONST_T)
#define GF_N(_p)               ((1 << (CONFIG_BCH_CONST_M))-1)
#else
#define GF_M(_p)               ((_p)->m)
#define GF_T(_p)               ((_p)->t)
#define GF_N(_p)               ((_p)->n)
#endif

#define BCH_ECC_WORDS(_p)      DIV_ROUND_UP(GF_M(_p)*GF_T(_p), 32)
#define BCH_ECC_BYTES(_p)      DIV_ROUND_UP(GF_M(_p)*GF_T(_p), 8)

#ifndef dbg
#define dbg(_fmt, args...)     do {} while (0)
#endif

#include <inttypes.h>

#if defined(__GNUC__) || defined(__clang__)
#define WSR_TABLE_ALIGNED __attribute__((aligned(128)))
#else
#define WSR_TABLE_ALIGNED
#endif

#if defined(LAC128)
//bch(511,256,61)
#include "bch128.h"
#endif

#if defined(LAC192)
//bch(511,384,29)
#include "bch192.h"
#endif

#if defined(LAC256)
//bch(1023,512,115)
#include "bch256.h"
#endif

unsigned int mod_val;

#define WSR_ECC_WORDS ((MAX_ERROR * LOG_CODE_LEN + 31U) / 32U)

#define WSR_PRELOAD_VECTOR 1
#define WSR_PRELOAD_CACHE_LINES 2

#ifndef WSR_PRELOAD_MODE
#error "WSR_PRELOAD_MODE must select vector or cache-line preloading"
#endif

#ifndef WSR_CACHE_LINE_BYTES
#define WSR_CACHE_LINE_BYTES 64U
#endif

#ifndef WSR_CACHELINE_UNROLL
#define WSR_CACHELINE_UNROLL 4U
#endif

#ifndef WSR_SPECIALIZE_GF512
#define WSR_SPECIALIZE_GF512 0
#endif

#ifndef WSR_SPECIALIZE_MOD8
#define WSR_SPECIALIZE_MOD8 0
#endif

#ifndef WSR_INLINE_GF512
#define WSR_INLINE_GF512 0
#endif

#ifndef WSR_INLINE_GF_ACCESS
#define WSR_INLINE_GF_ACCESS 0
#endif

#ifndef WSR_INLINE_GENERIC_PRELOAD
#define WSR_INLINE_GENERIC_PRELOAD 0
#endif

#if (WSR_CACHE_LINE_BYTES == 0U) || \
	((WSR_CACHE_LINE_BYTES & (WSR_CACHE_LINE_BYTES - 1U)) != 0U)
#error "WSR_CACHE_LINE_BYTES must be a power of two"
#endif

#if (WSR_CACHELINE_UNROLL != 1U) && (WSR_CACHELINE_UNROLL != 2U) && \
	(WSR_CACHELINE_UNROLL != 4U) && \
	(WSR_CACHELINE_UNROLL != 8U) && (WSR_CACHELINE_UNROLL != 16U)
#error "WSR_CACHELINE_UNROLL must be 1, 2, 4, 8, or 16"
#endif

#if defined(__GNUC__) || defined(__clang__)
#define WSR_NOINLINE __attribute__((noinline))
#define WSR_OPAQUE(value) \
	__asm__ volatile("" : "+r"(value) : : "memory")
#define WSR_MEMORY_BARRIER() __asm__ volatile("" : : : "memory")
#else
#define WSR_NOINLINE
#define WSR_OPAQUE(value) do { volatile uint64_t copy = (uint64_t)(value); \
	(value) = copy; } while (0)
#define WSR_MEMORY_BARRIER() do { } while (0)
#endif

static inline void preload_one_byte(const uint8_t *address)
{
#if defined(__aarch64__)
	__asm__ volatile("ldrb wzr, [%0]" : : "r"(address) : "memory");
#elif defined(__x86_64__) || defined(__i386__)
	uint8_t value;
	__asm__ volatile("movb (%1), %0"
			 : "=q"(value)
			 : "r"(address)
			 : "memory");
	(void)value;
#else
	(void)*(const volatile uint8_t *)address;
#endif
}

/* Materialize every byte of the object with wide architectural loads. */
#if WSR_PRELOAD_MODE == WSR_PRELOAD_VECTOR
static WSR_NOINLINE void preload_vector(const void *array, size_t bytes)
{
	const uint8_t *cursor = array;

#if defined(__aarch64__)
	while (bytes >= 128U) {
		__asm__ volatile(
			"ldp q0, q1, [%0]\n\t"
			"ldp q2, q3, [%0, #32]\n\t"
			"ldp q4, q5, [%0, #64]\n\t"
			"ldp q6, q7, [%0, #96]"
			:
			: "r"(cursor)
			: "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7",
			  "memory");
		cursor += 128U;
		bytes -= 128U;
	}
	while (bytes >= 64U) {
		__asm__ volatile(
			"ldp q0, q1, [%0]\n\t"
			"ldp q2, q3, [%0, #32]"
			:
			: "r"(cursor)
			: "v0", "v1", "v2", "v3", "memory");
		cursor += 64U;
		bytes -= 64U;
	}
	while (bytes >= 16U) {
		__asm__ volatile("ldr q0, [%0]"
				 :
				 : "r"(cursor)
				 : "v0", "memory");
		cursor += 16U;
		bytes -= 16U;
	}
#endif
	while (bytes != 0U) {
		preload_one_byte(cursor++);
		bytes--;
	}
	WSR_MEMORY_BARRIER();
}
#endif

/* Touch one byte in every cache line intersecting the object. */
#if WSR_PRELOAD_MODE == WSR_PRELOAD_CACHE_LINES
#if WSR_INLINE_GENERIC_PRELOAD && (defined(__GNUC__) || defined(__clang__))
#define WSR_GENERIC_PRELOAD_ATTR static inline __attribute__((always_inline))
#else
#define WSR_GENERIC_PRELOAD_ATTR static WSR_NOINLINE
#endif
WSR_GENERIC_PRELOAD_ATTR void preload_cache_lines(const void *array, size_t bytes)
{
	const uint8_t *base = array;
	size_t offset;

	if (bytes == 0U)
		return;

	preload_one_byte(base);
	offset = WSR_CACHE_LINE_BYTES -
		((uintptr_t)base & (WSR_CACHE_LINE_BYTES - 1U));
	for (; offset < bytes &&
	       bytes - offset > (WSR_CACHELINE_UNROLL - 1U) * WSR_CACHE_LINE_BYTES;
	     offset += WSR_CACHELINE_UNROLL * WSR_CACHE_LINE_BYTES) {
		preload_one_byte(base + offset);
#if WSR_CACHELINE_UNROLL == 2U
		preload_one_byte(base + offset + WSR_CACHE_LINE_BYTES);
#endif
#if WSR_CACHELINE_UNROLL >= 4U
		preload_one_byte(base + offset + WSR_CACHE_LINE_BYTES);
		preload_one_byte(base + offset + 2U * WSR_CACHE_LINE_BYTES);
		preload_one_byte(base + offset + 3U * WSR_CACHE_LINE_BYTES);
#endif
#if WSR_CACHELINE_UNROLL >= 8U
		preload_one_byte(base + offset + 4U * WSR_CACHE_LINE_BYTES);
		preload_one_byte(base + offset + 5U * WSR_CACHE_LINE_BYTES);
		preload_one_byte(base + offset + 6U * WSR_CACHE_LINE_BYTES);
		preload_one_byte(base + offset + 7U * WSR_CACHE_LINE_BYTES);
#endif
#if WSR_CACHELINE_UNROLL >= 16U
		preload_one_byte(base + offset + 8U * WSR_CACHE_LINE_BYTES);
		preload_one_byte(base + offset + 9U * WSR_CACHE_LINE_BYTES);
		preload_one_byte(base + offset + 10U * WSR_CACHE_LINE_BYTES);
		preload_one_byte(base + offset + 11U * WSR_CACHE_LINE_BYTES);
		preload_one_byte(base + offset + 12U * WSR_CACHE_LINE_BYTES);
		preload_one_byte(base + offset + 13U * WSR_CACHE_LINE_BYTES);
		preload_one_byte(base + offset + 14U * WSR_CACHE_LINE_BYTES);
		preload_one_byte(base + offset + 15U * WSR_CACHE_LINE_BYTES);
#endif
	}
	for (; offset < bytes; offset += WSR_CACHE_LINE_BYTES)
		preload_one_byte(base + offset);
	WSR_MEMORY_BARRIER();
}
#undef WSR_GENERIC_PRELOAD_ATTR
#endif

#if WSR_PRELOAD_MODE == WSR_PRELOAD_VECTOR
#define preload_bytes(array, bytes) preload_vector((array), (bytes))
#elif WSR_PRELOAD_MODE == WSR_PRELOAD_CACHE_LINES
#define preload_bytes(array, bytes) preload_cache_lines((array), (bytes))
#else
#error "unsupported WSR_PRELOAD_MODE"
#endif

#define preload_u8(array, size) \
	preload_bytes((array), (size) * sizeof(*(array)))
#define preload_u16(array, size) \
	preload_bytes((array), (size) * sizeof(*(array)))
#define preload_u32(array, size) \
	preload_bytes((array), (size) * sizeof(*(array)))
#define preload_int(array, size) \
	preload_bytes((array), (size) * sizeof(*(array)))

#if WSR_PRELOAD_MODE == WSR_PRELOAD_CACHE_LINES && WSR_SPECIALIZE_GF512
#if WSR_INLINE_GF512 && (defined(__GNUC__) || defined(__clang__))
#define WSR_GF_PRELOAD_ATTR static inline __attribute__((always_inline))
#else
#define WSR_GF_PRELOAD_ATTR static WSR_NOINLINE
#endif
WSR_GF_PRELOAD_ATTR void preload_gf512_table(const uint16_t table[512])
{
	const uint8_t *base = (const uint8_t *)table;

#if WSR_CACHE_LINE_BYTES == 128U
	preload_one_byte(base + 0U);
	preload_one_byte(base + 128U);
	preload_one_byte(base + 256U);
	preload_one_byte(base + 384U);
	preload_one_byte(base + 512U);
	preload_one_byte(base + 640U);
	preload_one_byte(base + 768U);
	preload_one_byte(base + 896U);
#elif WSR_CACHE_LINE_BYTES == 64U
	preload_one_byte(base + 0U);
	preload_one_byte(base + 64U);
	preload_one_byte(base + 128U);
	preload_one_byte(base + 192U);
	preload_one_byte(base + 256U);
	preload_one_byte(base + 320U);
	preload_one_byte(base + 384U);
	preload_one_byte(base + 448U);
	preload_one_byte(base + 512U);
	preload_one_byte(base + 576U);
	preload_one_byte(base + 640U);
	preload_one_byte(base + 704U);
	preload_one_byte(base + 768U);
	preload_one_byte(base + 832U);
	preload_one_byte(base + 896U);
	preload_one_byte(base + 960U);
#else
	preload_cache_lines(table, 512U * sizeof(*table));
#endif
	WSR_MEMORY_BARRIER();
}
#define preload_gf512(table) preload_gf512_table((table))
#undef WSR_GF_PRELOAD_ATTR
#else
#define preload_gf512(table) preload_u16((table), ARRAY_SIZE(table))
#endif

#if WSR_PRELOAD_MODE == WSR_PRELOAD_CACHE_LINES && WSR_SPECIALIZE_MOD8
static WSR_NOINLINE void preload_mod8_table(void)
{
	const uint8_t *base = (const uint8_t *)mod8_tab;
	const size_t bytes = sizeof(mod8_tab);
	size_t offset;

	for (offset = 0U; bytes - offset >= 16U * WSR_CACHE_LINE_BYTES;
	     offset += 16U * WSR_CACHE_LINE_BYTES) {
		preload_one_byte(base + offset);
		preload_one_byte(base + offset + WSR_CACHE_LINE_BYTES);
		preload_one_byte(base + offset + 2U * WSR_CACHE_LINE_BYTES);
		preload_one_byte(base + offset + 3U * WSR_CACHE_LINE_BYTES);
		preload_one_byte(base + offset + 4U * WSR_CACHE_LINE_BYTES);
		preload_one_byte(base + offset + 5U * WSR_CACHE_LINE_BYTES);
		preload_one_byte(base + offset + 6U * WSR_CACHE_LINE_BYTES);
		preload_one_byte(base + offset + 7U * WSR_CACHE_LINE_BYTES);
		preload_one_byte(base + offset + 8U * WSR_CACHE_LINE_BYTES);
		preload_one_byte(base + offset + 9U * WSR_CACHE_LINE_BYTES);
		preload_one_byte(base + offset + 10U * WSR_CACHE_LINE_BYTES);
		preload_one_byte(base + offset + 11U * WSR_CACHE_LINE_BYTES);
		preload_one_byte(base + offset + 12U * WSR_CACHE_LINE_BYTES);
		preload_one_byte(base + offset + 13U * WSR_CACHE_LINE_BYTES);
		preload_one_byte(base + offset + 14U * WSR_CACHE_LINE_BYTES);
		preload_one_byte(base + offset + 15U * WSR_CACHE_LINE_BYTES);
	}
	for (; offset < bytes; offset += WSR_CACHE_LINE_BYTES)
		preload_one_byte(base + offset);
	WSR_MEMORY_BARRIER();
}
#define preload_mod8() preload_mod8_table()
#else
#define preload_mod8() preload_u32(mod8_tab, ARRAY_SIZE(mod8_tab))
#endif

static uint32_t ct_nonzero_u32(uint32_t x)
{
	return (x | (0U - x)) >> 31;
}

static uint32_t ct_eq_u32(uint32_t x, uint32_t y)
{
	return ct_nonzero_u32(x ^ y) ^ 1U;
}

static uint32_t ct_lt_u32(uint32_t x, uint32_t y)
{
	return (x - y) >> 31;
}

static uint32_t ct_mask_u32(uint32_t bit)
{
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

static uint32_t checked_index(int index, size_t size, uint32_t *valid)
{
	const uint32_t candidate = (uint32_t)index;
	const uint32_t nonnegative = (candidate >> 31) ^ 1U;

	*valid = nonnegative & ct_lt_u32(candidate, (uint32_t)size);
	return candidate & ct_mask_u32(*valid);
}

static uint32_t ct_select_u32(uint32_t old_value, uint32_t new_value,
			      uint32_t select_new)
{
	const uint32_t mask = ct_mask_u32(select_new);
	return old_value ^ (mask & (old_value ^ new_value));
}

static int ct_select_int(int old_value, int new_value, uint32_t select_new)
{
	return (int)ct_select_u32((uint32_t)old_value, (uint32_t)new_value,
				  select_new);
}

static uint32_t ct_reduce_mod_511(uint32_t x)
{
	uint32_t ge;

	x = (x & 511U) + (x >> 9);
	x = (x & 511U) + (x >> 9);
	ge = ct_lt_u32(x, 511U) ^ 1U;
	x -= 511U & ct_mask_u32(ge);
	ge = ct_lt_u32(x, 511U) ^ 1U;
	x -= 511U & ct_mask_u32(ge);
	return x;
}

static WSR_NOINLINE uint32_t mod8_select(unsigned int table, uint32_t index,
					 unsigned int word)
{
	const size_t offset =
		((size_t)table * 256U + index) * WSR_ECC_WORDS + word;

	WSR_OPAQUE(index);
	return mod8_tab[offset];
}

/*
 * same as encode_bch(), but process input data one byte at a time
 */
static void encode_bch_unaligned_constant(
				 const unsigned char *data, unsigned int len,
				 uint32_t *ecc)
{
	int i,max_len = 3, lenFlag;
	const int l = (MAX_ERROR * LOG_CODE_LEN + 32 - 1) / 32 -1;
	unsigned int mask = 0x80000000;
	uint32_t index;

	while (max_len--) {
		lenFlag = (int)(((max_len - len) & mask) >> 31); // if max_len < len, execute.
		
		index = ((ecc[0] >> 24)^(*data)) & 0xff;
		data += (1 * lenFlag);
		
		for (i = 0; i < l; i++) {
			const uint32_t selected = mod8_select(0U, index, (unsigned int)i);
			ecc[i] = ct_select_u32(ecc[i],
				((ecc[i] << 8)|(ecc[i+1] >> 24))^selected,
				(uint32_t)lenFlag);
		}

		ecc[l] = ct_select_u32(ecc[l],
			(ecc[l] << 8)^mod8_select(0U, index, (unsigned int)l),
			(uint32_t)lenFlag);
	}
}

/*
* Constant-time copy of arrays with 8-bit elements.
*/
void cmov_8(uint8_t *r, const uint8_t *x, size_t len, unsigned char executeFlag)
{
	size_t i;
  	executeFlag = -executeFlag;
  
  	for(i=0; i < len; i++) {
  		*(r+i) ^= executeFlag & (x[i] ^ *(r+i));
  }
}

/*
* Constant-time copy of arrays with 32-bit elements.
*/
void cmov_32(uint32_t *r, uint32_t *x, size_t len, unsigned char executeFlag)
{
	size_t i;
  	executeFlag = -executeFlag;
  
  	for(i=0; i < len; i++) {
  		*(r+i) ^= executeFlag & (x[i] ^ *(r+i));
  }
}

/*
 * convert ecc bytes to aligned, zero-padded 32-bit ecc words
 */
static void load_ecc8(uint32_t *dst,
		      const uint8_t *src)
{
	uint8_t pad[4] = {0, 0, 0, 0};
	unsigned int i, nwords = (MAX_ERROR * LOG_CODE_LEN + 32 - 1) / 32 -1, nbytes = (MAX_ERROR * LOG_CODE_LEN + 8 - 1) / 8;

	for (i = 0; i < nwords; i++, src += 4)
		dst[i] = ((uint32_t)src[0] << 24)|
			 ((uint32_t)src[1] << 16)|
			 ((uint32_t)src[2] << 8)|(uint32_t)src[3];

	cmov_8(pad,src,(nbytes-4*nwords),1);
	dst[nwords] = ((uint32_t)pad[0] << 24)|
			((uint32_t)pad[1] << 16)|
			((uint32_t)pad[2] << 8)|(uint32_t)pad[3];
}

/*
 * convert 32-bit ecc words to ecc bytes
 */
static void store_ecc8(uint8_t *dst,
		       const uint32_t *src)
{
	uint8_t pad[4];
	unsigned int i, nwords = (MAX_ERROR * LOG_CODE_LEN + 32 - 1) / 32 -1, nbytes = (MAX_ERROR * LOG_CODE_LEN + 8 - 1) / 8;

	for (i = 0; i < nwords; i++) {
		*dst++ = (src[i] >> 24);
		*dst++ = (src[i] >> 16) & 0xff;
		*dst++ = (src[i] >>  8) & 0xff;
		*dst++ = (src[i] >>  0) & 0xff;
	}
	pad[0] = (src[nwords] >> 24);
	pad[1] = (src[nwords] >> 16) & 0xff;
	pad[2] = (src[nwords] >>  8) & 0xff;
	pad[3] = (src[nwords] >>  0) & 0xff;
	cmov_8(dst,pad,nbytes-4*nwords,1);
}

/*
* Encode BCH data to calculate error-correcting parity.
*/
void encode_bch(uint32_t *ecc_buf, const uint8_t *data,
		unsigned int len, uint8_t *ecc)
{
	const unsigned int  l = (MAX_ERROR * LOG_CODE_LEN + 32 - 1) / 32 -1;
	unsigned int i, mlen;
	unsigned long m;
	uint32_t w, r[l+1];
	const uint32_t *pdata;
	uint32_t index0, index1, index2, index3;

	unsigned int mask = 0x80000000, max_len;
	int mFlag, mlenFlag, maxlenFlag, flag;

	/* Preserve the cache-preload strategy for the parity lookup table. */
	preload_mod8();
	
	memset(ecc_buf, 0, sizeof(r));

	/* process first unaligned data bytes */
	m = ((unsigned long)data) & 3;
	mFlag = (int)(((0 - m) & mask) >> 31); // if m > 0
	mlenFlag = (int)(((len - (4-m)) & mask) >> 31); // if len < (4-m)
	mlen = len * mlenFlag + (4-m) * mlenFlag; 
	encode_bch_unaligned_constant(data, mlen * mFlag, ecc_buf);
	data += (mlen * mFlag);
	len  -= (mlen * mFlag);

	/* process 32-bit aligned data words */
	pdata = (uint32_t *)data;
	mlen  = len/4;
	max_len = DATA_LEN / 4;
	data += 4*mlen;
	len  -= 4*mlen;

	for(i = 0; i < l+1; i++)
		r[i] ^= (r[i] ^ ecc_buf[i]);
	
	/*
	 * split each 32-bit word into 4 polynomials of weight 8 as follows:
	 *
	 * 31 ...24  23 ...16  15 ... 8  7 ... 0
	 * xxxxxxxx  yyyyyyyy  zzzzzzzz  tttttttt
	 *                               tttttttt  mod g = r0 (precomputed)
	 *                     zzzzzzzz  00000000  mod g = r1 (precomputed)
	 *           yyyyyyyy  00000000  00000000  mod g = r2 (precomputed)
	 * xxxxxxxx  00000000  00000000  00000000  mod g = r3 (precomputed)
	 * xxxxxxxx  yyyyyyyy  zzzzzzzz  tttttttt  mod g = r0^r1^r2^r3
	 */
	while (max_len--) {
		maxlenFlag = (int)(((max_len - mlen) & mask) >> 31); // if max_len < mlen, execute.
		/* input data is read in big-endian format */
		w = r[0]^cpu_to_be32(*pdata);
		pdata += (1 * maxlenFlag);
		index0 = (w >>  0) & 0xff;
		index1 = (w >>  8) & 0xff;
		index2 = (w >> 16) & 0xff;
		index3 = (w >> 24) & 0xff;

		for (i = 0; i < l; i++) {
			const uint32_t selected =
				mod8_select(0U, index0, i) ^
				mod8_select(1U, index1, i) ^
				mod8_select(2U, index2, i) ^
				mod8_select(3U, index3, i);
			r[i] = ct_select_u32(r[i], r[i+1]^selected,
					     (uint32_t)maxlenFlag);
		}

		r[l] = ct_select_u32(r[l],
			mod8_select(0U, index0, l) ^
			mod8_select(1U, index1, l) ^
			mod8_select(2U, index2, l) ^
			mod8_select(3U, index3, l),
			(uint32_t)maxlenFlag);
	}

	for(i =0; i < l+1; i++)
		ecc_buf[i] ^= (r[i] ^ ecc_buf[i]);
		
	/* process last unaligned bytes */
	flag = (int)(((0 - len) & mask) >> 31); // if len > 0
	encode_bch_unaligned_constant(data, len * flag, ecc_buf);

	/* store ecc parity bytes into original parity buffer */
	if (ecc)
		store_ecc8(ecc, ecc_buf);
}

#if 0
// one entry contains 7 consecutive entries of a_pow_tab.
uint64_t a_pow_tab_packed[] =
{1154048505100108801, 4904706146675589248, 685233360000304177, 7383807872410398796, 3272510108327259939, 1947456885676936042, 7708964539412734168, 6806783619864543047, 5121090276851944675, 387388845576987689, 3849534358727731242, 9016003979346086826, 7465269428114933753, 5265346339920189229, 4534767650140677209, 1433826926772878326, 2948514455809849502, 5652735114764434246, 216384130176355427, 928366071637893144, 5986626653527316582, 5797554678079562889, 8979956955006520467, 2587875434018371573, 6960373171667622686, 6121585445174802197, 3281842496475684023, 8871747916273390444, 9088131977728427977, 7745011565901883361, 1875328820856819531, 7970164513108869328, 8032960191930152805, 793408382726410091, 3380719145040568408, 6337969573201574774, 2407537229748944047, 2885121262750272266, 3344638104560018240, 1721775552801139570, 4174691025730074814, 1009792442031872974, 4291634936353505392, 2776947340744807388, 6193713509994918708, 3020642522779548863, 5337474336157145934, 3606401578502784065, 4679588314046423952, 8691444828731366423, 3669795872148781013, 2371491303846214550, 7816576061757995782, 567727049850613619, 9078833672158771262, 540978397518487551, 6770736661958553660, 856801575785987327, 5688816155244984414, 4832578150576790631, 1469309283707397129, 8438979726796032162, 5012916354712258489, 5616688159008027709, 5760944222214683775, 5147838929184078959, 2695485855777205291, 4111297832670497578, 7934083472628319176, 3416766171529717601, 1406514774193851258, 640417445609631900, 4760450083607091270,1};

// one entry contains 7 consecutive entries of a_log_tab.
uint64_t a_log_tab_packed[] = 
{2369034296372756480, 3841727403853350690, 4720469844662881571, 710113830304077893, 197982856044010276, 1144194614867480055, 2428202733211720774, 8630314529020877326, 6824985906428752677, 8467183051840163015, 381561746342312440, 2596354495139012914, 3065912174325930567, 8993953973730980539, 3905650860909722639, 8213443399426845810, 3203738266086420774, 1472514478554157867, 9182123454816551112, 7924902888345650434, 1738805643746641913, 7728971920079752858, 4775582536435015475, 5787741256437946322, 549400737067057224, 618521208541535996, 7340456005704707260, 8286213008702452201, 2222479099559692304, 4349111221176310628, 771969872880978035, 6375142067861219941, 6124189270684414759, 5716842871834468638, 7981983186293464876, 1876393540994565394, 1225613020768890057, 2341827324877117270, 247888501411824387, 3582344117981096074, 3042643272122232314, 3354092967009670036, 1695461623199837339, 5383443197403488859, 2184174548474233140, 2765593220507820956, 1190682524057231315, 3001749639168394090, 8799594922325161545, 8756110415631983418, 1816750271657801469, 4162589005411629792, 4919502762978231997, 1005174525095918963, 2475242322345212906, 7276021356478946781, 4207496798305430033, 7408311324136350084, 7485734169268161381, 5647033750307255354, 1397744844643139188, 6666851773929935408, 8690168446582463078, 1579723804953657266, 1036533449217506088, 6749375420372858988, 7807431667370886943, 4496795323709639518, 6294194673602813741, 8140126796497710677, 6877092685976229651, 6921234461786718590, 7209519892806805706, 385};

#endif

#if WSR_INLINE_GF_ACCESS && (defined(__GNUC__) || defined(__clang__))
#define WSR_GF_ACCESS_ATTR static inline __attribute__((always_inline))
#else
#define WSR_GF_ACCESS_ATTR WSR_NOINLINE
#endif

/* Full-table cache access with compiler-preserved preload scans. */
WSR_GF_ACCESS_ATTR uint64_t a_log_full_table_access(uint64_t index)
{
#if 0
	uint64_t xorVal, setZero, locIndex, allIndex, anyOnes, res;
	uint64_t one7x = 18049651735527937; //1+2^9+2^(9*2)+2^(9*3)+2^(9*4)+2^(9*5)+2^(9*6)
	uint64_t seven7x = 126347562148695559; //7+7*2^9+7*2^(9*2)+7*2^(9*3)+7*2^(9*4)+7*2^(9*5)+7*2^(9*6)
	uint64_t one = 1;
	uint64_t nine_ones = 511;	

	uint64_t j;
	uint64_t sum = 0;
	WSR_OPAQUE(index);

    // pack index
	uint64_t index_packed = index + (index<<(9*1)) + (index<<(9*2)) + (index<<(9*3)) + (index<<(9*4)) + (index<<(9*5)) + (index<<(9*6));
    // pack iterator
	uint64_t j_packed;
	j = 0;
	j_packed = j + ((j+1)<<(9*1))+ ((j+2)<<(9*2))+ ((j+3)<<(9*3))+ ((j+4)<<(9*4))+ ((j+5)<<(9*5))+ ((j+6)<<(9*6));

	for(j=0; j<511; j=j+7)
	{
		xorVal = j_packed ^ index_packed; // XOR 7 indexed with 7* required index
		setZero = (xorVal>>8)|(xorVal>>7)|(xorVal>>6)|(xorVal>>5)|(xorVal>>4)|(xorVal>>3)|(xorVal>>2)|(xorVal>>1)|(xorVal); // if required index, set first bit to 0, 1 otherwise
		locIndex = (setZero&one7x) ^ one7x;	 // 9-bit chunks of 0s, set first bit of required index to 1
		allIndex = locIndex * nine_ones;  // set all bits of requred chunk to 1
		sum = sum + (allIndex & a_log_tab_packed[j/7]);	// allIndex is 0 in all cases except j=index
		j_packed = j_packed + seven7x;		// increment j by 7 in all positions	
 	}
	
	/* Account for the 64th bit containing index 511 */
	xorVal = nine_ones ^ index;			// for j=511
	// check if any of the 9 bits is non-zero; anyOnes will be either 0 or 1
	anyOnes = (xorVal>>8)|(xorVal>>7)|(xorVal>>6)|(xorVal>>5)|(xorVal>>4)|(xorVal>>3)|(xorVal>>2)|(xorVal>>1)|(xorVal);
	allIndex = (anyOnes&one) - one;	// allIndex = {0} if anyOnes=1 otherwise allIndex = {1}
	sum = sum + (allIndex & a_log_tab_packed[73]);	// allIndex is 0 in all cases except j=index

	// unpacking
	res = (sum & 134217727) | (sum>>27);
	res = (res & 262143) | (res>>18);
	res = (res & 511) | (res>>9);

	return(res);
#endif
	preload_gf512(a_log_tab);
	WSR_OPAQUE(index);
	return a_log_tab[index];
}

WSR_GF_ACCESS_ATTR uint64_t a_pow_full_table_access(uint64_t index)
{
#if 0
	uint64_t xorVal, setZero, locIndex, allIndex, anyOnes, res;
	uint64_t one7x = 18049651735527937; //1+2^9+2^(9*2)+2^(9*3)+2^(9*4)+2^(9*5)+2^(9*6)
	uint64_t seven7x = 126347562148695559; //7+7*2^9+7*2^(9*2)+7*2^(9*3)+7*2^(9*4)+7*2^(9*5)+7*2^(9*6)
	uint64_t one = 1;
	uint64_t nine_ones = 511;	

	uint64_t j;
	uint64_t sum = 0;
	WSR_OPAQUE(index);

    // pack index
	uint64_t index_packed = index + (index<<(9*1)) + (index<<(9*2)) + (index<<(9*3)) + (index<<(9*4)) + (index<<(9*5)) + (index<<(9*6));
    // pack iterator
	uint64_t j_packed;
	j = 0;
	j_packed = j + ((j+1)<<(9*1))+ ((j+2)<<(9*2))+ ((j+3)<<(9*3))+ ((j+4)<<(9*4))+ ((j+5)<<(9*5))+ ((j+6)<<(9*6));

	for(j=0; j<511; j=j+7)
	{
		xorVal = j_packed ^ index_packed; // XOR 7 indexed with 7* required index
		setZero = (xorVal>>8)|(xorVal>>7)|(xorVal>>6)|(xorVal>>5)|(xorVal>>4)|(xorVal>>3)|(xorVal>>2)|(xorVal>>1)|(xorVal); // if required index, set first bit to 0, 1 otherwise
		locIndex = (setZero&one7x) ^ one7x;	 // 9-bit chunks of 0s, set first bit of required index to 1
		allIndex = locIndex * nine_ones;  // set all bits of requred chunk to 1
		sum = sum + (allIndex & a_pow_tab_packed[j/7]);	// allIndex is 0 in all cases except j=index
		j_packed = j_packed + seven7x;		// increment j by 7 in all positions	
 	}
	
	/* Account for the 64th bit containing index 511 */
	xorVal = nine_ones ^ index;			// for j=511
	// check if any of the 9 bits is non-zero; anyOnes will be either 0 or 1
	anyOnes = (xorVal>>8)|(xorVal>>7)|(xorVal>>6)|(xorVal>>5)|(xorVal>>4)|(xorVal>>3)|(xorVal>>2)|(xorVal>>1)|(xorVal);
	allIndex = (anyOnes&one) - one;	// allIndex = {0} if anyOnes=1 otherwise allIndex = {1}
	sum = sum + (allIndex & a_pow_tab_packed[73]);	// allIndex is 0 in all cases except j=index

	// unpacking
	res = (sum & 134217727) | (sum>>27);
	res = (res & 262143) | (res>>18);
	res = (res & 511) | (res>>9);

	return(res);
#endif
	preload_gf512(a_pow_tab);
	WSR_OPAQUE(index);
	return a_pow_tab[index];
}

#undef WSR_GF_ACCESS_ATTR

/* Full-table read: preload the array, then perform the intended lookup. */
WSR_NOINLINE unsigned int elp_read(unsigned int * arr, size_t size, int index) {
	uint32_t valid;
	uint32_t safe_index = checked_index(index, size, &valid);

	preload_u32(arr, size);
	WSR_OPAQUE(safe_index);
	return arr[safe_index] & ct_mask_u32(valid);
}

/* Full-table read for decoded data. */
WSR_NOINLINE uint8_t data_read(uint8_t * arr, size_t size, int index) {
	uint32_t valid;
	uint32_t safe_index = checked_index(index, size, &valid);

	preload_u8(arr, size);
	WSR_OPAQUE(safe_index);
	return arr[safe_index] & (uint8_t)ct_mask_u32(valid);
}

/* Full-table read for the parity buffer. */
WSR_NOINLINE uint32_t ecc_buff_read(uint32_t * arr, size_t size, int index) {
	uint32_t valid;
	uint32_t safe_index = checked_index(index, size, &valid);

	preload_u32(arr, size);
	WSR_OPAQUE(safe_index);
	return arr[safe_index] & ct_mask_u32(valid);
}

/* Full-table write with an explicit no-op for an invalid or disabled write. */
WSR_NOINLINE unsigned int elp_write_flag(unsigned int * arr, size_t size, int index, unsigned int val, int writeFlag) {
	uint32_t valid;
	uint32_t safe_index = checked_index(index, size, &valid);
	uint32_t old_value;
	uint32_t mask;

	preload_u32(arr, size);
	WSR_OPAQUE(safe_index);
	old_value = arr[safe_index];
	mask = ct_mask_u32(valid & ct_nonzero_u32((uint32_t)writeFlag));
	arr[safe_index] = old_value ^ (mask & (old_value ^ val));
	return 0U;
}

/* Full-table write for decoded data. */
WSR_NOINLINE uint8_t data_write(uint8_t * arr, size_t size, int index, uint8_t val) {
	uint32_t valid;
	uint32_t safe_index = checked_index(index, size, &valid);
	uint8_t old_value;
	uint8_t mask;

	preload_u8(arr, size);
	WSR_OPAQUE(safe_index);
	old_value = arr[safe_index];
	mask = (uint8_t)ct_mask_u32(valid);
	arr[safe_index] = old_value ^ (mask & (old_value ^ val));
	return 0U;
}

/* Full-table write for the Chien-search cache. */
WSR_NOINLINE int bch_write(int * arr, size_t size, int index, unsigned int val) {
	uint32_t valid;
	uint32_t safe_index = checked_index(index, size, &valid);
	uint32_t old_value;
	uint32_t mask;

	preload_int(arr, size);
	WSR_OPAQUE(safe_index);
	old_value = (uint32_t)arr[safe_index];
	mask = ct_mask_u32(valid);
	arr[safe_index] = (int)(old_value ^ (mask & (old_value ^ val)));
	return 0;
}

/* Full-table read for the Chien-search cache. */
WSR_NOINLINE int bch_read(int * arr, size_t size, int index) {
	uint32_t valid;
	uint32_t safe_index = checked_index(index, size, &valid);

	preload_int(arr, size);
	WSR_OPAQUE(safe_index);
	return (int)((uint32_t)arr[safe_index] & ct_mask_u32(valid));
}

/*
* BCH decode part 1 - Syndrome Generation
*/
static void compute_syndromes(uint32_t *ecc, unsigned int *syn)
{
	int i, j, s;
	unsigned int m, bit, first_bit;
	uint32_t poly;
	const int t = MAX_ERROR;
	int mFlag; 
	unsigned int synVal;
	unsigned int powVal;
	s = ECC_BITS;

	/* make sure extra bits in last ecc word are cleared */
	m = ((unsigned int)s) & 31;
	mFlag = (int)ct_nonzero_u32(m);
	ecc[s/32] = ct_select_u32(
		ecc[s/32], ecc[s/32] & ~((1u << (32-m))-1),
		(uint32_t)mFlag);
	memset(syn, 0, 2*t*sizeof(*syn));

	/* compute v(a^j) for j=1 .. 2t-1 */
	do {
		poly = *ecc++;
		s -= 32;
		first_bit = s < 0 ? (unsigned int)(-s) : 0U;
		for(bit = first_bit; bit < 32; bit++) {
			i = (poly & (UINT32_C(1) << bit)) >> bit;
			for (j = 0; j < 2*t; j += 2) {
				const uint32_t exponent =
					(uint32_t)((j + 1) * ((int)bit + s));
				syn[j] ^= a_pow_tab[ct_reduce_mod_511(exponent)] &
					  ct_mask_u32((uint32_t)i);
			}
		}
	} while (s > 0);

	/* v(a^(2j)) = v(a^j)^2 */
	for (j = 0; j < t; j++) {
		synVal = syn[j];
		powVal = 2* a_log_full_table_access(synVal);
		mFlag = (int)ct_nonzero_u32(synVal);
		syn[2*j+1] =
			a_pow_full_table_access(ct_reduce_mod_511(powVal)) &
			ct_mask_u32((uint32_t)mFlag);
	}
	
}

/*
* BCH decode part 2 - Error-location polynomial calculation
*/
static int compute_error_locator_polynomial(unsigned int *syn2,unsigned int * elp_c, unsigned int *deg)
{
	unsigned int i, j, l, d, read_write_val;
	unsigned int tmp = 0, pd = 1, it = 0, ELP_SIZE = MAX_ERROR + 1, evalVal = 0, synVal = 0,elpVal = 0, elpDeg = 0, pelpVal = 0, pelpDeg = 0;
	unsigned int pelp_c[2*MAX_ERROR + 1] = {0}, elp_copy_c[2*MAX_ERROR + 1] = {0};
	const unsigned int n = (1 << LOG_CODE_LEN)-1;
	const unsigned int t = MAX_ERROR;
	int k, pp = -1, modu = 0, boundsFlag = 0, dFlag = 0;
	
	/* Flags */
	int v = 0; 
	int x = 0; 
	int a = 0;
	int b = 0;
	int y = 0;

	d = syn2[0];

    pelp_c[0] = 1;
    elp_c[0] = 1;

	elpDeg = 0;
	pelpDeg = 1;

	/* Main SiBMA algorithm  */
	for (i = 0; (i < t); i++) {
		b = (int)ct_lt_u32(elpDeg, t + 1U);
		dFlag = (int)(ct_nonzero_u32(d) & (uint32_t)b);
		k = ((2*i) - pp) * dFlag;
		
		/* Copy elp_c to elp_copy_c */
		for(it = 0; it <= t; it++) {
			boundsFlag = (int)ct_lt_u32(it, elpDeg + 1U);
		    read_write_val = elp_copy_c[it];
			elp_copy_c[it] = ct_select_u32(
				read_write_val, elp_c[it],
				(uint32_t)dFlag & (uint32_t)boundsFlag);
		}
		
		/* e[i+1](X) = e[i](X)+di*dp^-1*X^2(i-p)*e[p](X) */
		tmp = ct_select_u32(
			tmp,
			(uint32_t)(a_log_full_table_access(d) + n -
				a_log_full_table_access(pd)),
			(uint32_t)dFlag);
		
		for (j = 0; j <= t; j++) {
			x = (int)(ct_lt_u32(j, pelpDeg + 1U) & (uint32_t)dFlag);
			a = j;
			pelpVal = pelp_c[a];
			v = (int)(ct_nonzero_u32(pelpVal) & (uint32_t)x);
	
			l = a_log_full_table_access(pelpVal) * v;
			
			modu = (int)ct_reduce_mod_511(tmp + l);
			
			read_write_val = elp_read(elp_c,ELP_SIZE,a+k) ^ (a_pow_full_table_access(modu) * v);
			elp_write_flag(elp_c,ELP_SIZE,a+k,read_write_val,1);
		}
		
		/* compute l[i+1] = max(l[i]->c[l[p]+2*(i-p)]) */
		tmp = (uint32_t)((int)(pelpDeg - 1U) + k);
		v = (int)(ct_lt_u32(elpDeg, tmp) & (uint32_t)dFlag);
		pelpDeg = ct_select_u32(pelpDeg, elpDeg + 1U, (uint32_t)v);
		
		/* Copy elp_copy_c to pelp_c */
		for(it = 0; it <= t; it++) {
			boundsFlag = (int)ct_lt_u32(it, elpDeg + 1U);
			read_write_val = pelp_c[it];
			pelp_c[it] = ct_select_u32(
				read_write_val, elp_copy_c[it],
				(uint32_t)v & (uint32_t)boundsFlag);
		}
		elpDeg = ct_select_u32(elpDeg, tmp, (uint32_t)v);
		pd = ct_select_u32(pd, d, (uint32_t)v);
		pp = ct_select_int(pp, (int)(2U*i), (uint32_t)v);
		
		/* d[i+1] = S(2i+3)+elp[i+1].1*S(2i+2)+...+elp[i+1].lS(2i+3-l) */
		a = (int)(ct_lt_u32(i, t - 1U) & (uint32_t)b);
		// S(2i+3)
		synVal = syn2[2*i+2];
		d = ct_select_u32(d, synVal, (uint32_t)a);
		elpDeg = elpDeg + 1;
		// +elp[i+1}.S(2i+2)+...
		for (j = 1; j <= t; j++) {
			x = (int)(ct_lt_u32(j, elpDeg) & (uint32_t)a);
			synVal = elp_read(syn2,2*t,2*i+2-j);
			elpVal = elp_c[j];
			v = (int)(ct_nonzero_u32(elpVal) & ct_nonzero_u32(synVal) &
				  (uint32_t)x);
			
			synVal = elp_read(syn2,2*t,2*i+2-j);
			evalVal = a_log_full_table_access(elpVal) + a_log_full_table_access(synVal);
			
			d ^= a_pow_full_table_access(
				ct_reduce_mod_511(evalVal)) & ct_mask_u32((uint32_t)v);
		}
		elpDeg = elpDeg - 1;
	}
	*deg = elpDeg;
	y = (int)ct_lt_u32(t, elpDeg);
	return ct_select_int((int)elpDeg, -1, (uint32_t)y);
}

/*
* BCH decode part 3 - Chien Search
*/
static int chien_search(unsigned int len, unsigned int *p, unsigned int *roots, int d)
{
	int m;
	unsigned int i, j, syn, syn0, count = 0;
	const unsigned int n = (1 << LOG_CODE_LEN)-1;
	const unsigned int t = MAX_ERROR;
	int x,v,a,val,z = 0;
	unsigned int pi;
	int bch_cache[2*t];
	(void)len;

	unsigned int p0 = p[0];
	unsigned int pd = elp_read(p,t+1,d);

	unsigned int log_pd_val = a_log_full_table_access(pd);
	int logVal = a_log_full_table_access(p0) + n - log_pd_val;

	v = (int)ct_nonzero_u32(p0);
	syn0 = a_pow_full_table_access(
		ct_reduce_mod_511((uint32_t)logVal)) & ct_mask_u32((uint32_t)v);
	
	int l = n - log_pd_val;

	/* use a log-based representation of polynomial */
	for (i = 0; i <= t; i++) {
		x = (int)(ct_nonzero_u32((uint32_t)(d + 1)) &
			  ct_lt_u32(i, (uint32_t)d));
		pi = p[i];
		v = (int)(ct_nonzero_u32(pi) & (uint32_t)x);

		val = a_log_full_table_access(pi)+l;

		val = (int)ct_reduce_mod_511((uint32_t)val);
		bch_cache[i] = ct_select_int(
			0, ct_select_int(-1, val, (uint32_t)v), (uint32_t)x);
	}

	/* Main Algorithm */
	for (i = 1; i <= n; i++) {
		/* Preserve the reference decoder's complete parent-coordinate scan. */
		a = 1;

		/* Test each potential a^i */
		for (j = 1, syn = syn0; j <= t; j++) {
			x = (int)(ct_nonzero_u32((uint32_t)(d + 1)) &
				  ct_lt_u32(j, (uint32_t)d + 1U) &
				  (ct_nonzero_u32((uint32_t)z) ^ 1U) &
				  (uint32_t)a);
			m = bch_cache[j];
			v = (int)(ct_nonzero_u32((uint32_t)(m + 1)) & (uint32_t)x);

			val = (int)ct_reduce_mod_511((uint32_t)((m + (int)(j * i))*v));
			syn ^= a_pow_full_table_access((uint32_t)val) &
			       ct_mask_u32((uint32_t)v);
		}
		/* Store found roots */
		v = (int)((ct_nonzero_u32(syn) ^ 1U) &
			  (ct_nonzero_u32((uint32_t)z) ^ 1U) & (uint32_t)a);
		elp_write_flag(roots,t,count,n-i,v);
		count = count + (1 * v);
		z = (int)(ct_eq_u32((uint32_t)d, count) & (uint32_t)v);
	}
	z = (int)ct_eq_u32((uint32_t)d, count);
	return (int)(count & ct_mask_u32((uint32_t)z));
}

/*
* Main BCH Decode Process
*/
int decode_bch_const(uint8_t *data, uint32_t *ecc_buff, unsigned int len)
{	
	// Prep
	unsigned int nbits, errlocVal, deg = 0;
	int i, err, nroots, flag, flag2, flag3 = 1, t = MAX_ERROR;
	unsigned int elp_c[MAX_ERROR + 1] = {0};
	
	// 1. Compute Syndromes
	/* The final fixed iteration reads one masked-away dummy syndrome. */
	unsigned int syn2[2*t + 1];
	memset(syn2, 0, sizeof(syn2));

	compute_syndromes(ecc_buff, syn2);

	// 2. Compute Error Location Polynomial
	err = compute_error_locator_polynomial(syn2,elp_c,&deg);

	// 3. Error correction.
	unsigned int errloc[t];
	memset(errloc, 0, sizeof(errloc));
    nroots = chien_search(1,elp_c,errloc,deg);

	flag = (int)(ct_eq_u32((uint32_t)nroots, (uint32_t)err) ^ 1U);
	err = ct_select_int(err, -1, (uint32_t)flag);

	/* post-process raw error locations for easier correction */
	nbits = (len*8)+ECC_BITS;
	for (i = 0; i < t; i++) {
		flag = (int)(ct_nonzero_u32((uint32_t)(err + 1)) &
			  ct_lt_u32((uint32_t)i, (uint32_t)err) &
			  (uint32_t)flag3);
		errlocVal = errloc[i];
		flag2 = (int)(ct_lt_u32(nbits, errlocVal + 1U) & (uint32_t)flag);
		err = ct_select_int(err, -1, (uint32_t)flag2);
		flag3 &= (int)(ct_nonzero_u32((uint32_t)flag2) ^ 1U);

		flag = flag * flag3; // if i < err and !break (flag3)

		errlocVal = ct_select_u32(errlocVal, nbits - 1U - errlocVal,
					 (uint32_t)flag);
		errlocVal = ct_select_u32(
			errlocVal, (errlocVal & ~7U)|(7U-(errlocVal & 7U)),
			(uint32_t)flag);
		errloc[i] = errlocVal;
	}

	uint8_t dataVal;
	unsigned int modVal;
	for (i=0;i<t;i++)
	{
		flag = (int)(ct_nonzero_u32((uint32_t)(err + 1)) &
			  ct_lt_u32((uint32_t)i, (uint32_t)err));
		errlocVal = errloc[i];
		flag2 = (int)(ct_lt_u32(errlocVal, DATA_LEN*8U) & (uint32_t)flag);
		dataVal = data_read(data, DATA_LEN,
			ct_select_u32(1U, errlocVal, (uint32_t)flag2) / 8U);
		modVal = errlocVal & 7U;
		dataVal ^= (uint8_t)((1U << modVal) & ct_mask_u32((uint32_t)flag2));
		data_write(data, DATA_LEN,
			ct_select_u32(1U, errlocVal, (uint32_t)flag2) / 8U,
			dataVal);
	}

	// Return
	flag = (int)ct_nonzero_u32((uint32_t)(err + 1));
	return ct_select_int(-EBADMSG, err, (uint32_t)flag);
}

void prepare_ecc_buff(uint32_t *ecc_buff, const uint8_t *recv_ecc)
{
	const unsigned int ecc_words = (MAX_ERROR * LOG_CODE_LEN + 32 - 1) / 32;
	uint32_t sum;
	int i;
	uint32_t ecc_buff_2[ecc_words];	
	uint32_t eccVal;
	
	// Prep
	load_ecc8(ecc_buff_2, recv_ecc);
	/* XOR received and calculated ecc */
	for (i = 0, sum = 0; i < (int)ecc_words; i++) {
		eccVal = ecc_buff[i] ^ ecc_buff_2[i];
		ecc_buff[i] = eccVal;
		sum |= eccVal;
	}
}
