/**
 * timebase: microsecond timestamps from the Cortex-M4 DWT cycle counter (80 MHz).
 *
 * The 32-bit counter wraps every 53.7 s. timebase_cycles() is safe in an interrupt;
 * timebase_extend_us() runs in the main loop only and turns raw counts into a 64-bit time.
 * Counts may arrive slightly out of order (a frame stamped in the interrupt is converted after
 * a newer "now"), so the extension uses the signed difference to the last count: it stays
 * correct as long as two converted counts are less than 26.8 s apart.
 */
#ifndef TIMEBASE_H
#define TIMEBASE_H

#include <stdint.h>

#define TIMEBASE_CYCLES_PER_US 80U  /* CPU clock 80 MHz (SystemClock_Config) */

/* Start the cycle counter (target only). */
void timebase_init(void);

/* Raw cycle count, for timestamps taken in interrupts (target only). */
uint32_t timebase_cycles(void);

/* 64-bit microseconds since start for a raw cycle count. Main loop only. */
uint64_t timebase_extend_us(uint32_t cycles);

/* Restart the extension at count 0 (start-up and tests). */
void timebase_reset(void);

#endif /* TIMEBASE_H */
