#ifndef ANSA3_PARAM_H
#define ANSA3_PARAM_H

#include <stdint.h>

#define ANSA3_N 1536

#define ANSA3_Q 8380417LL /* ML-DSA modulus. For N=1536, Phi_4608(x)=x^1536-x^768+1. */

#define ANSA3_L 1

#ifndef ANSA3_MSG_BYTES
#define ANSA3_MSG_BYTES 40U
#endif

#if (ANSA3_MSG_BYTES == 0U) || (ANSA3_MSG_BYTES > 40U)
#error "ANSA3_MSG_BYTES must be in the range 1..40"
#endif

#define ANSA3_TRAPDOOR_IMPL_FALCON 1
#define ANSA3_TRAPDOOR_IMPL_ANTRAG 2

#define ANSA_QS_LOG 48

#define ANSA3_ANTRAG_R 1.29
#define ANSA3_ANTRAG_R_SQUARE 1.6641
#define ANSA3_ANTRAG_SIGMA1 4369.265007591818

#ifndef ANSA3_TRAPDOOR_IMPL
#define ANSA3_TRAPDOOR_IMPL ANSA3_TRAPDOOR_IMPL_ANTRAG
#endif

#if ANSA3_TRAPDOOR_IMPL != ANSA3_TRAPDOOR_IMPL_FALCON && \
    ANSA3_TRAPDOOR_IMPL != ANSA3_TRAPDOOR_IMPL_ANTRAG
#error "Unsupported ANSA3_TRAPDOOR_IMPL"
#endif

#if ANSA3_TRAPDOOR_IMPL == ANSA3_TRAPDOOR_IMPL_FALCON
static const double ansa3_sigma_l[ANSA3_L + 1] = {75.5896397760157, 3925.46173519324};
/*
 FACCT sampler can only sample with sigma = k sqrt(1/(2ln2))

1. Base (KeyGen) sigma0

- Chosen to minimize the master basis GSO norm:
  - sigma0 ~= 1.1735442 * sqrt(q/(2N))
  According to DLP, sigma0 ~= sqrt(qe/(4N)) = 74.956611

   sigma_0 ~= 1.1735442 * sqrt(q/(2N))
           = 1.1735442 * sqrt(8380417 / (2 * 1024))
           = 75.589640

2. Per-level sampler sigma_l (Extract/Delegate)

- Pick a statistical parameter epsilon so the sampler's KL divergence is <= 2^-48:
  - epsilon = 2^-25.5 / ((l+1) ANSA3_N) = 2^-36.5
- Use the smoothing-parameter bound for Z:
  - eta_epsilon(Z) = (1/pi) * sqrt(ln(2 + 2/epsilon) / 2) = 1.147528535
- Then set (Eq. (17)):
  - sigma_l = eta_epsilon(Z) * sqrt((l+1) ANSA3_N) * sigma_(l-1) = 3925.5
- For ANSA3 (single level, l=1): this gives sigma1 ~= 3925.5.

*/

static const double ansa3_norm_l[ANSA3_L] = {11701849.5788576};
/*
  Alg. 1, line 4
  norm = (sigma0 * sqrt(2N))^2 = 75.5896397760157^2 * 2048 = 11701849.5788576
*/
#else
/*
 Antrag-style candidate for N = 1536, q = 8380417 uses the 3-smooth
 cyclotomic ring R = Z[x] / (x^1536 - x^768 + 1).

 Default Antrag keygen for N = 1536, q = 8380417 uses alpha = 1.17,
 so sigma0 = alpha * sqrt(q / (2N)) = 61.10940717766348.

 The Antrag Extract configuration uses the fixed Qs = 2^48 line and
 sigma1 = R * alpha * sqrt(q). With alpha = 1.17, R = 1.29 and
 sigma1 = 4369.265007591818.

72 epsilon^2 n ^2 = 2^{-48}

- epsilon = 2^-24 / ((l+1) ANSA3_N)*\sqrt{72} = 
- eta_epsilon(Z) = (1/pi) * sqrt(ln(2 + 2/epsilon) / 2) = 1.171 
   
*/
static const double ansa3_sigma_l[ANSA3_L + 1] = {61.10940717766348, ANSA3_ANTRAG_SIGMA1};
// alpha = 1.17; (sigma0 * sqrt(2N))^2 = alpha^2 * q = 11471952.831299998
static const double ansa3_norm_l[ANSA3_L] = {11471952.831299998};
#endif

#define ANSA3_REDUCE_K_PREC 256

#endif
