#ifndef ANSA_BCH_X64_BENCHMARK_ADAPTER_H
#define ANSA_BCH_X64_BENCHMARK_ADAPTER_H

#include <stddef.h>
#include <stdint.h>

#define BENCH_CODE_BYTES 64U
#define BENCH_MAX_DATA_BYTES 49U

const char *bench_code_label(void);
const char *bench_implementation_label(void);
unsigned int bench_data_bytes(void);
unsigned int bench_radius(void);
int bench_init(void);
int bench_encode(uint8_t codeword[BENCH_CODE_BYTES], const uint8_t *message);
int bench_decode(uint8_t *message,
                 const uint8_t codeword[BENCH_CODE_BYTES]);

#endif
