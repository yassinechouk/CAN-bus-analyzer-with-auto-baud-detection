/**
 * bitrate_meter: estimates the CAN bit rate from the timestamps of falling edges on the bus.
 *
 * A falling edge is a recessive-to-dominant transition, the edge CAN synchronises on. The time
 * between two consecutive falling edges is a whole number of bits, at least 2 (pattern 1010).
 * Measuring falling-to-falling cancels the different rise and fall delays of the transceiver.
 * Method in docs/superpowers/specs/2026-12-03-bitrate-measurement-design.md.
 *
 * Plain C, no HAL: host-tested with simulated edge streams.
 */
#ifndef BITRATE_METER_H
#define BITRATE_METER_H

#include <stddef.h>
#include <stdint.h>

#define BM_OK              0
#define BM_TOO_FEW        -1   /* fewer than BM_MIN_EDGES edges */
#define BM_NO_MINIMUM     -2   /* the shortest interval was not seen often enough */
#define BM_INCONSISTENT   -3   /* the intervals are not whole multiples of one bit time */
#define BM_OUT_OF_RANGE   -4   /* rate outside 5 kbit/s .. 1.05 Mbit/s */

#define BM_MIN_EDGES 16U

typedef struct
{
  uint32_t bit_ticks_x16;  /* one bit time in 1/16 timer tick */
  uint32_t rate;           /* bit rate in bit/s, rounded */
  uint16_t edges;          /* edges used (glitches removed) */
  uint16_t fitted;         /* intervals that fitted a whole number of bits */
} bm_result_t;

/* Estimate the bit rate from n increasing timestamps (in ticks of a tick_hz timer) of falling
 * edges. Returns BM_OK and fills out, or a negative BM_ code (out->edges is always set). */
int bm_estimate(const uint32_t *ts, size_t n, uint32_t tick_hz, bm_result_t *out);

#endif /* BITRATE_METER_H */
