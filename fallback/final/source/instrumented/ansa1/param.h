#ifndef ANSA1_PARAM_H
#define ANSA1_PARAM_H

#include <stdint.h>

#define ANSA1_N 1024

#define ANSA1_Q 8380417LL /* ML-DSA modulus, q = 1 mod 2048 */

#define ANSA1_L 1

#ifndef ANSA1_MSG_BYTES
#define ANSA1_MSG_BYTES 48U
#endif

#if (ANSA1_MSG_BYTES == 0U) || (ANSA1_MSG_BYTES > 60U)
#error "ANSA1_MSG_BYTES must be in the range 1..60"
#endif

#define ANSA1_TRAPDOOR_IMPL_FALCON 1
#define ANSA1_TRAPDOOR_IMPL_ANTRAG 2

#define ANSA_QS_LOG 48
#define ANSA1_ANTRAG_R 1.29
#define ANSA1_ANTRAG_R_SQUARE 1.6641
#define ANSA1_ANTRAG_SIGMA1 4369.265007591818

#ifndef ANSA1_TRAPDOOR_IMPL
#define ANSA1_TRAPDOOR_IMPL ANSA1_TRAPDOOR_IMPL_ANTRAG
#endif

#if ANSA1_TRAPDOOR_IMPL != ANSA1_TRAPDOOR_IMPL_ANTRAG
#error "ANSA1 production build supports only the ANTRAG trapdoor"
#endif

/*
 Production ANSA-IBKEM1 line from Section 4:
   alpha = 1.17
   sigma0 = alpha * sqrt(q / (2N)) = 74.8434330346237
   QS = 2^48
   R = 1.29
   sigma1 = 4369.265007591818

72 epsilon^2 n ^2 = 2^{-48}

- epsilon = 2^-24 / ((l+1) ANSA1_N)*sqrt(72)
- eta_epsilon(Z) = (1/pi) * sqrt(ln(2 + 2/epsilon) / 2) = 1.171 
*/
static const double ansa1_sigma_l[ANSA1_L + 1] = {74.8434330346237, ANSA1_ANTRAG_SIGMA1};
/* alpha = 1.17; (sigma0 * sqrt(2N))^2 = alpha^2 * q. */
static const double ansa1_norm_l[ANSA1_L] = {11471952.831299998};

#define ANSA1_REDUCE_K_PREC 256

#endif
