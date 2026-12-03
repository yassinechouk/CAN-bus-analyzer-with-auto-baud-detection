/**
 * bit_timing: table of candidate CAN bit rates for a 80 MHz CAN clock. See bit_timing.h.
 */
#include "bit_timing.h"

/* Sorted from the slowest to the fastest rate: auto-baud tries them in this order.
 * 16 time quanta per bit (1 + 13 + 2, sample point 87.5 %) wherever the prescaler comes out
 * whole. 800 kbit/s cannot use 16 TQ (80 MHz / (800k * 16) = 6.25), so it uses 10 TQ
 * (1 + 7 + 2, sample point 80 %, the value CANopen recommends for that rate).
 * SJW = 1 TQ everywhere: enough for crystal oscillators, and never more than BS2. */
static const bit_timing_t table[] =
{
  /* bitrate   prescaler  bs1  bs2  sjw */
  {   10000U,  500U,      13U,  2U,  1U },
  {   20000U,  250U,      13U,  2U,  1U },
  {   50000U,  100U,      13U,  2U,  1U },
  {  100000U,   50U,      13U,  2U,  1U },
  {  125000U,   40U,      13U,  2U,  1U },
  {  250000U,   20U,      13U,  2U,  1U },
  {  500000U,   10U,      13U,  2U,  1U },
  {  800000U,   10U,       7U,  2U,  1U },
  { 1000000U,    5U,      13U,  2U,  1U },
};

/* Number of rows, computed by the compiler: adding a row needs no other change. */
#define TABLE_SIZE (sizeof(table) / sizeof(table[0]))

size_t bit_timing_count(void)
{
  return TABLE_SIZE;
}

const bit_timing_t *bit_timing_get(size_t index)
{
  return (index < TABLE_SIZE) ? &table[index] : NULL;
}

const bit_timing_t *bit_timing_find(uint32_t bitrate)
{
  for (size_t i = 0; i < TABLE_SIZE; i++)
  {
    if (table[i].bitrate == bitrate)
    {
      return &table[i];
    }
  }
  return NULL;
}

uint32_t bit_timing_actual_bitrate(const bit_timing_t *bt, uint32_t can_clock_hz)
{
  uint32_t tq_per_bit = 1U + bt->bs1_tq + bt->bs2_tq;

  /* Largest divisor is 1024 * 25 TQ, far from overflowing 32 bits. */
  return can_clock_hz / ((uint32_t)bt->prescaler * tq_per_bit);
}

uint32_t bit_timing_sample_point_permille(const bit_timing_t *bt)
{
  uint32_t tq_per_bit = 1U + bt->bs1_tq + bt->bs2_tq;

  /* Multiply before dividing, otherwise integer division would round 14/16 down to 0. */
  return (1000U * (1U + bt->bs1_tq)) / tq_per_bit;
}

const bit_timing_t *bit_timing_nearest(uint32_t rate, uint32_t tol_permille)
{
  const bit_timing_t *best = NULL;
  uint64_t best_diff = 0;

  for (size_t i = 0; i < bit_timing_count(); i++)
  {
    const bit_timing_t *bt = bit_timing_get(i);
    uint64_t diff = (bt->bitrate > rate) ? bt->bitrate - rate : rate - bt->bitrate;
    if (diff * 1000U <= (uint64_t)bt->bitrate * tol_permille && (best == NULL || diff < best_diff))
    {
      best = bt;
      best_diff = diff;
    }
  }
  return best;
}

int bit_timing_compute(uint32_t can_clock_hz, uint32_t rate, bit_timing_t *out)
{
  int found = 0;
  uint64_t best_err = 0;
  uint32_t best_dist = 0;

  if (rate == 0U)
  {
    return -1;
  }
  /* Try every bit length from 8 to 25 quanta; keep the smallest rate error, then the length
   * closest to 16 quanta (the table's choice). */
  for (uint32_t n = 8U; n <= 25U; n++)
  {
    uint64_t presc = ((uint64_t)can_clock_hz + (uint64_t)rate * n / 2U) / ((uint64_t)rate * n);
    if (presc < 1U || presc > 1024U)
    {
      continue;
    }
    /* sample point near 87.5 %: BS2 = N / 8 rounded, at least what BS1 <= 16 needs */
    uint32_t bs2 = (n + 4U) / 8U;
    if (n > 17U + bs2)
    {
      bs2 = n - 17U;
    }
    uint32_t bs1 = n - 1U - bs2;
    if (bs2 < 1U || bs2 > 8U || bs1 < 1U || bs1 > 16U)
    {
      continue;
    }
    bit_timing_t cand = {0U, (uint16_t)presc, (uint8_t)bs1, (uint8_t)bs2, 1U};
    uint32_t sp = bit_timing_sample_point_permille(&cand);
    if (sp < 800U || sp > 900U)
    {
      continue;
    }
    uint32_t actual = bit_timing_actual_bitrate(&cand, can_clock_hz);
    uint64_t err = (actual > rate) ? actual - rate : rate - actual;
    uint32_t dist = (n > 16U) ? n - 16U : 16U - n;
    if (!found || err < best_err || (err == best_err && dist < best_dist))
    {
      cand.bitrate = actual;
      *out = cand;
      best_err = err;
      best_dist = dist;
      found = 1;
    }
  }
  if (!found || best_err * 100U > rate)
  {
    return -1;  /* nothing within 1 % */
  }
  return 0;
}
