#if ANSA_VARIANT == 1
#include "c384/src/ansa1/ansa_bch.c"
#define BCH_T ANSA1_BCH_T
#define BCH_CODE_BYTES ANSA1_BCH_CODE_BYTES
#define BCH_A_POW ansa1_bch_a_pow_tab
#define variant_name "C384"
#elif ANSA_VARIANT == 3
#include "c320/src/ansa1536/ansa_bch.c"
#define BCH_T ANSA3_BCH_T
#define BCH_CODE_BYTES ANSA3_BCH_CODE_BYTES
#define BCH_A_POW ansa3_bch_a_pow_tab
#define variant_name "C320"
#else
#error "ANSA_VARIANT must be 1 or 3"
#endif

#include <stdio.h>

int main(void) {
#if ANSA_BCH_BACKEND != ANSA_BCH_BACKEND_ARM_PMULL
#error "backend_selftest.c must be built with the ARM_PMULL backend"
#endif
  uint8_t input[BCH_CODE_BYTES];
  uint8_t scalar[BCH_CODE_BYTES];
  uint8_t vector[BCH_CODE_BYTES];
  uint32_t a;
  uint32_t b;
  uint32_t sample;

  for (a = 0; a <= ANSA_BCH_FIELD_N; a++) {
    if (gf_square(a) != gf_mul_scalar(a, a)) {
      fprintf(stderr, "%s square mismatch at %u\n", variant_name, a);
      return 1;
    }
    for (b = 0; b <= ANSA_BCH_FIELD_N; b++) {
      if (gf_mul_pmull(a, b) != gf_mul_scalar(a, b)) {
        fprintf(stderr, "%s multiplication mismatch at %u,%u\n",
                variant_name, a, b);
        return 1;
      }
    }
    for (b = 0; b <= BCH_T; b++) {
      if (gf_mul_alpha_pow(a, b) != gf_mul_scalar(a, BCH_A_POW[b])) {
        fprintf(stderr, "%s alpha-power mismatch at %u,%u\n",
                variant_name, a, b);
        return 1;
      }
    }
  }

  for (sample = 0; sample < 256U; sample++) {
    uint32_t i;
    uint32_t stage;
    uint32_t select;

    for (i = 0; i < BCH_CODE_BYTES; i++) {
      input[i] = (uint8_t)(sample * 157U + i * 73U + (i ^ sample));
    }
    input[BCH_CODE_BYTES - 1U] &= 0xfeU;
    for (stage = 0; stage < 9U; stage++) {
      for (select = 0; select < 2U; select++) {
        ansa_bch_rotate_stage_scalar(scalar, input, 1U << stage, select);
        ansa_bch_rotate_stage_pmull(vector, input, 1U << stage, select);
        if (memcmp(scalar, vector, sizeof(scalar)) != 0) {
          fprintf(stderr,
                  "%s rotation mismatch at sample %u, stage %u, select %u\n",
                  variant_name, sample, stage, select);
          return 1;
        }
      }
    }
  }

  printf("%s Arm backend self-test passed\n", variant_name);
  return 0;
}
