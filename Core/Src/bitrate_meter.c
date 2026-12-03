/**
 * bitrate_meter: bit-rate estimate from falling-edge timestamps. See bitrate_meter.h.
 *
 * 1. Intervals shorter than BM_GLITCH_TICKS are glitches: the edge is dropped (the next real
 *    edge is measured from the last real one).
 * 2. m = shortest interval; it must appear at least BM_MIN_HITS times within +-6 %.
 * 3. Hypothesis: m is j bits (j = 2, the pattern 1010, then 3, 4, 5), so T0 = m / j. Every
 *    interval I with k = round(I / T0) in j..10 and |I - k T0| <= 15 % of T0 "fits".
 * 4. The first hypothesis where at least 80 % of those intervals fit (and at least 8 do) wins:
 *    the largest bit time that explains the bus. T = sum(I) / sum(k) over the fitting
 *    intervals (averages away the timer resolution). A bus repeating one frame with no 1010
 *    in it (seen on the bench) has a 3-bit minimum: j = 2 fails, j = 3 fits.
 * Work is done in 1/16 tick fixed point, integers only (same result on PC and STM32).
 */
#include "bitrate_meter.h"

#define BM_GLITCH_TICKS_AT_80MHZ 120U  /* 1.5 us: shorter than 2 bits at 1 Mbit/s */
#define BM_MIN_HITS              3U
#define BM_MAX_MIN_BITS          5U    /* hypotheses for the shortest interval: 2..5 bits */
#define BM_MIN_CONSIDERED        8U    /* intervals needed to judge a hypothesis */
#define BM_MIN_RATE              5000U
#define BM_MAX_RATE              1050000U

/* Calls fn(interval) for each interval between kept edges; returns the number of kept edges. */
typedef void (*interval_fn)(uint32_t interval, void *ctx);

static size_t walk(const uint32_t *ts, size_t n, uint32_t glitch, interval_fn fn, void *ctx)
{
  if (n == 0U)
  {
    return 0U;
  }
  size_t kept = 1U;
  uint32_t last = ts[0];
  for (size_t i = 1; i < n; i++)
  {
    uint32_t d = ts[i] - last;  /* unsigned: correct across a 32-bit wrap */
    if (d < glitch)
    {
      continue;  /* glitch: ignore this edge */
    }
    fn(d, ctx);
    last = ts[i];
    kept++;
  }
  return kept;
}

typedef struct { uint32_t min; } min_ctx_t;
static void find_min(uint32_t d, void *c)
{
  min_ctx_t *m = (min_ctx_t *)c;
  if (d < m->min)
  {
    m->min = d;
  }
}

typedef struct { uint32_t limit; uint32_t hits; } hit_ctx_t;
static void count_hits(uint32_t d, void *c)
{
  hit_ctx_t *h = (hit_ctx_t *)c;
  if (d <= h->limit)
  {
    h->hits++;
  }
}

typedef struct
{
  uint64_t t0_x16;
  uint32_t k_min;
  uint32_t considered;
  uint32_t fitted;
  uint64_t sum_i_x16;
  uint32_t sum_k;
} fit_ctx_t;

static void fit(uint32_t d, void *c)
{
  fit_ctx_t *f = (fit_ctx_t *)c;
  uint64_t d_x16 = (uint64_t)d * 16U;
  uint64_t k = (d_x16 + f->t0_x16 / 2U) / f->t0_x16;
  if (k < f->k_min || k > 10U)
  {
    return;  /* idle gap or end of frame: not informative */
  }
  f->considered++;
  uint64_t ideal = k * f->t0_x16;
  uint64_t err = (d_x16 > ideal) ? d_x16 - ideal : ideal - d_x16;
  if (err * 100U <= f->t0_x16 * 15U)
  {
    f->fitted++;
    f->sum_i_x16 += d_x16;
    f->sum_k += (uint32_t)k;
  }
}

int bm_estimate(const uint32_t *ts, size_t n, uint32_t tick_hz, bm_result_t *out)
{
  /* the glitch threshold is a time: scale it to the timer frequency */
  uint32_t glitch = (uint32_t)((uint64_t)BM_GLITCH_TICKS_AT_80MHZ * tick_hz / 80000000U);
  min_ctx_t mc = {UINT32_MAX};
  size_t kept = walk(ts, n, glitch, find_min, &mc);

  out->bit_ticks_x16 = 0U;
  out->rate = 0U;
  out->edges = (uint16_t)((kept > UINT16_MAX) ? UINT16_MAX : kept);
  out->fitted = 0U;
  if (kept < BM_MIN_EDGES)
  {
    return BM_TOO_FEW;
  }

  hit_ctx_t hc = {mc.min + mc.min * 6U / 100U, 0U};
  (void)walk(ts, n, glitch, count_hits, &hc);
  if (hc.hits < BM_MIN_HITS)
  {
    return BM_NO_MINIMUM;
  }

  fit_ctx_t fc;
  int ok = 0;
  for (uint32_t j = 2U; j <= BM_MAX_MIN_BITS && !ok; j++)
  {
    fit_ctx_t c = {(uint64_t)mc.min * 16U / j, j, 0U, 0U, 0U, 0U};  /* T0 = m / j, in 1/16 tick */
    (void)walk(ts, n, glitch, fit, &c);
    fc = c;
    ok = c.sum_k != 0U && c.considered >= BM_MIN_CONSIDERED &&
         (uint64_t)c.fitted * 100U >= (uint64_t)c.considered * 80U;
  }
  out->fitted = (uint16_t)((fc.fitted > UINT16_MAX) ? UINT16_MAX : fc.fitted);
  if (!ok)
  {
    return BM_INCONSISTENT;
  }

  uint64_t t_x16 = (fc.sum_i_x16 + fc.sum_k / 2U) / fc.sum_k;
  uint64_t rate = ((uint64_t)tick_hz * 16U + t_x16 / 2U) / t_x16;
  out->bit_ticks_x16 = (uint32_t)t_x16;
  out->rate = (uint32_t)rate;
  if (rate < BM_MIN_RATE || rate > BM_MAX_RATE)
  {
    return BM_OUT_OF_RANGE;
  }
  return BM_OK;
}
