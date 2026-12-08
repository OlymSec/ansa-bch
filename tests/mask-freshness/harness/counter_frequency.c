#include <stdint.h>
#include <stdio.h>

int main(void) {
#if defined(__aarch64__)
  uint64_t frequency;
  __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(frequency));
  printf("%llu\n", (unsigned long long)frequency);
  return 0;
#else
#error "CNTFRQ_EL0 is available only on AArch64"
#endif
}
