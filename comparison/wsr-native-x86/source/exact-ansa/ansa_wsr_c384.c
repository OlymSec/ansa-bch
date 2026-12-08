#include "ansa_wsr_masked_table.h"
#include "ansa1_bch38429_tables.h"

#define ANSA_WSR_T ANSA_WSR_C384_T
#define ANSA_WSR_ECC_BITS 127U
#define ANSA_WSR_ECC_BYTES ANSA_WSR_C384_ECC_BYTES
#define ANSA_WSR_DATA_BYTES ANSA_WSR_C384_DATA_BYTES
#define ANSA_WSR_MOD8_TAB ansa1_bch_mod8_tab
#define ANSA_WSR_A_POW_TAB ansa1_bch_a_pow_tab
#define ANSA_WSR_ENCODE_FUNC ansa_wsr_c384_encode
#define ANSA_WSR_DECODE_FUNC ansa_wsr_c384_decode_checked

#include "ansa_wsr_masked_impl.h"
