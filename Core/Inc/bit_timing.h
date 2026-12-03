/**
 * bit_timing: table of the CAN bit rates the analyzer can use, and helpers to check them.
 *
 * Plain C, no HAL: the numbers are real time-quanta counts, not register codes, so this module
 * also compiles on a PC for unit tests. can_hw converts them to bxCAN register values.
 *
 * Bit time = (1 + bs1_tq + bs2_tq) time quanta, one time quantum = prescaler / CAN clock.
 * Sample point = (1 + bs1_tq) / (1 + bs1_tq + bs2_tq).
 */
#ifndef BIT_TIMING_H
#define BIT_TIMING_H

#include <stddef.h>
#include <stdint.h>

/* CAN peripheral clock the table is computed for (APB1 = 80 MHz in SystemClock_Config).
 * If the clock changes, every prescaler in the table must be recomputed. */
#define BIT_TIMING_CAN_CLOCK_HZ 80000000U

typedef struct
{
  uint32_t bitrate;    /* nominal bit rate in bit/s, e.g. 500000 */
  uint16_t prescaler;  /* clock divider, 1..1024 on the bxCAN */
  uint8_t  bs1_tq;     /* time segment 1 in time quanta, 1..16 */
  uint8_t  bs2_tq;     /* time segment 2 in time quanta, 1..8 */
  uint8_t  sjw_tq;     /* resynchronization jump width, 1..4 and never more than bs2_tq */
} bit_timing_t;

/* Number of entries in the table. */
size_t bit_timing_count(void);

/* Entry number index, sorted from the slowest to the fastest rate. NULL if index >= count. */
const bit_timing_t *bit_timing_get(size_t index);

/* Entry for an exact nominal bit rate. NULL if the rate is not in the table. */
const bit_timing_t *bit_timing_find(uint32_t bitrate);

/* Bit rate really produced by this entry with the given CAN clock, in bit/s (rounded down).
 * Equal to bt->bitrate when the entry is correct. */
uint32_t bit_timing_actual_bitrate(const bit_timing_t *bt, uint32_t can_clock_hz);

/* Table entry whose rate is within tol_permille of rate (nearest one), or NULL. */
const bit_timing_t *bit_timing_nearest(uint32_t rate, uint32_t tol_permille);

/* Compute a timing for any rate (a measured one, possibly not in the table): 8 to 25 time
 * quanta, sample point as close as possible to 87.5 %, SJW 1, rate error at most 1 %.
 * out->bitrate is set to the rate really produced. Returns 0, or -1 if no timing fits. */
int bit_timing_compute(uint32_t can_clock_hz, uint32_t rate, bit_timing_t *out);

/* Sample point in per mille: 875 means 87.5 %. Integers only, same result on PC and STM32. */
uint32_t bit_timing_sample_point_permille(const bit_timing_t *bt);

#endif /* BIT_TIMING_H */
