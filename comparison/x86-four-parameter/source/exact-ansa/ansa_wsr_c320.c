#include "ansa_wsr_masked_table.h"
#include "ansa3_bch32043_tables.h"

#define ANSA_WSR_T ANSA_WSR_C320_T
#define ANSA_WSR_ECC_BITS 191U
#define ANSA_WSR_ECC_BYTES ANSA_WSR_C320_ECC_BYTES
#define ANSA_WSR_DATA_BYTES ANSA_WSR_C320_DATA_BYTES
#define ANSA_WSR_MOD8_TAB ansa3_bch_mod8_tab
#define ANSA_WSR_A_POW_TAB ansa3_bch_a_pow_tab
#define ANSA_WSR_ENCODE_FUNC ansa_wsr_c320_encode
#define ANSA_WSR_DECODE_FUNC ansa_wsr_c320_decode_checked

#include "ansa_wsr_masked_impl.h"
