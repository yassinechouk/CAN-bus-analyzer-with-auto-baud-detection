/**
 * Unit tests for bitrate_meter, on simulated falling-edge streams.
 *
 * Build and run from the repo root:
 *   gcc -std=c11 -Wall -Wextra -Werror -ICore/Inc -Itests tests/test_bitrate_meter.c Core/Src/bitrate_meter.c -o test_bitrate_meter
 *   ./test_bitrate_meter
 */
#include "bitrate_meter.h"
#include "check.h"

#define TICK_HZ 80000000U
#define MAX_TS  4096

static uint32_t ts[MAX_TS];
static uint32_t seed;

static uint32_t rnd(void)
{
  seed = seed * 1103515245U + 12345U;
  return (seed >> 16) & 0x7FFFU;
}

typedef struct
{
  uint32_t rate;
  int      frames;
  int      bits_per_frame;
  int      gap_bits;     /* idle bits between frames */
  int      jitter;       /* +- ticks on every edge */
  int      min_pair;     /* shortest dominant+recessive pair in bits: 2 (normal) or 3 */
} stream_t;

/* Falling-edge timestamps of a bus at s->rate: each frame starts with SOF and the pattern
 * 1 0 1 0 (when min_pair is 2), then random runs of 1 to 5 equal bits, as bit stuffing allows. */
static size_t make_edges(const stream_t *s)
{
  double t_bit = (double)TICK_HZ / (double)s->rate;
  double bit = 1000.0;  /* start a little after 0 */
  size_t n = 0;

  for (int f = 0; f < s->frames && n < MAX_TS; f++)
  {
    int used = 0;
    if (s->min_pair == 2)
    {
      /* SOF(0) 1 0 1 : falling edges at bits 0 and 2; the next falling edge comes at bit 4 at
       * the earliest, after the recessive bit 3 */
      ts[n++] = (uint32_t)(bit + 0.5);
      ts[n++] = (uint32_t)(bit + 2.0 * t_bit + 0.5);
      bit += 4.0 * t_bit;
      used = 4;
    }
    while (used < s->bits_per_frame && n < MAX_TS)
    {
      int low = 1 + (int)(rnd() % 5U);   /* dominant run, starts with a falling edge */
      int high_min = (s->min_pair == 3) ? 2 : 1;
      int high = high_min + (int)(rnd() % (uint32_t)(6 - high_min));
      int j = s->jitter ? (int)(rnd() % (uint32_t)(2 * s->jitter + 1)) - s->jitter : 0;
      ts[n++] = (uint32_t)(bit + j + 0.5);
      bit += (double)(low + high) * t_bit;
      used += low + high;
    }
    bit += (double)s->gap_bits * t_bit;
  }
  return n;
}

static int within_permille(uint32_t got, uint32_t want, uint32_t permille)
{
  uint32_t diff = (got > want) ? got - want : want - got;
  return (uint64_t)diff * 1000U <= (uint64_t)want * permille;
}

static void test_every_rate(void)
{
  static const uint32_t rates[] = {10000, 20000, 33333, 50000, 83333, 100000, 125000, 250000, 500000, 800000, 1000000};
  for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++)
  {
    stream_t s = {rates[i], 8, 100, 20, 0, 2};
    bm_result_t r;
    seed = 7U + (uint32_t)i;
    size_t n = make_edges(&s);
    int rc = bm_estimate(ts, n, TICK_HZ, &r);
    CHECK(rc == BM_OK, "rate %u: rc %d", (unsigned)rates[i], rc);
    CHECK(rc == BM_OK && within_permille(r.rate, rates[i], 5), "rate %u estimated as %u", (unsigned)rates[i], (unsigned)r.rate);
  }
}

static void test_jitter(void)
{
  stream_t s = {1000000, 10, 100, 20, 2, 2};  /* +-2 ticks = +-25 ns on a 1 us bit */
  bm_result_t r;
  seed = 99;
  size_t n = make_edges(&s);
  CHECK(bm_estimate(ts, n, TICK_HZ, &r) == BM_OK && within_permille(r.rate, 1000000, 5),
        "1M with jitter estimated as %u", (unsigned)r.rate);
}

static void test_glitches_ignored(void)
{
  stream_t s = {1000000, 8, 100, 20, 0, 2};
  bm_result_t r;
  seed = 5;
  size_t n = make_edges(&s);
  /* insert a glitch edge 30 ticks (375 ns) after 12 real edges */
  static uint32_t g[MAX_TS + 16];
  size_t m = 0;
  for (size_t i = 0; i < n; i++)
  {
    g[m++] = ts[i];
    if (i % 20 == 5 && i + 1 < n)
    {
      g[m++] = ts[i] + 30U;
    }
  }
  CHECK(bm_estimate(g, m, TICK_HZ, &r) == BM_OK && within_permille(r.rate, 1000000, 5),
        "glitches changed the estimate: %u", (unsigned)r.rate);
}

static void test_idle_gaps_ignored(void)
{
  stream_t s = {500000, 6, 100, 30000, 0, 2};  /* 60 ms of idle between frames */
  bm_result_t r;
  seed = 11;
  size_t n = make_edges(&s);
  CHECK(bm_estimate(ts, n, TICK_HZ, &r) == BM_OK && within_permille(r.rate, 500000, 5),
        "long idle gaps changed the estimate: %u", (unsigned)r.rate);
}

/* No 1010 anywhere (seen on the bench: the Pi repeating one frame full of zeros): the shortest
 * interval is 3 bits. It must be recognised, never taken as 2 bits (that gave 2/3 of the rate). */
static void test_three_bit_minimum_found(void)
{
  static const uint32_t rates[] = {50000, 83333, 500000};
  for (size_t i = 0; i < 3; i++)
  {
    stream_t s = {rates[i], 8, 100, 20, 0, 3};
    bm_result_t r;
    seed = 3U + (uint32_t)i;
    size_t n = make_edges(&s);
    int rc = bm_estimate(ts, n, TICK_HZ, &r);
    CHECK(rc == BM_OK && within_permille(r.rate, rates[i], 5), "3-bit minimum at %u: rc %d, got %u",
          (unsigned)rates[i], rc, (unsigned)r.rate);
  }
}

/* One frame repeated (no acknowledgement on the bench): few distinct intervals. */
static void test_single_repeated_frame(void)
{
  stream_t s = {83333, 1, 100, 20, 0, 3};
  bm_result_t r;
  seed = 17;
  size_t one = make_edges(&s);
  double frame_ticks = (100.0 + 20.0 + 25.0) * TICK_HZ / 83333.0;  /* frame + error flag + idle */
  size_t n = 0;
  static uint32_t rep[MAX_TS];
  for (int k = 0; k < 10 && n + one < MAX_TS; k++)
  {
    for (size_t i = 0; i < one; i++)
    {
      rep[n++] = ts[i] + (uint32_t)(k * frame_ticks);
    }
  }
  int rc = bm_estimate(rep, n, TICK_HZ, &r);
  CHECK(rc == BM_OK && within_permille(r.rate, 83333, 5), "repeated frame at 83.3k: rc %d, got %u", rc, (unsigned)r.rate);
}

/* Intervals that are not whole multiples of any bit time must be refused. */
static void test_random_intervals_fail(void)
{
  bm_result_t r;
  uint32_t t = 0;
  seed = 31;
  for (size_t i = 0; i < 200; i++)
  {
    ts[i] = t;
    t += 150U + rnd() % 1850U;
  }
  CHECK(bm_estimate(ts, 200, TICK_HZ, &r) != BM_OK, "random intervals must not give a rate (got %u)", (unsigned)r.rate);
}

static void test_too_few_edges(void)
{
  bm_result_t r;
  uint32_t few[5] = {0, 160, 320, 480, 640};
  CHECK(bm_estimate(few, 5, TICK_HZ, &r) == BM_TOO_FEW, "5 edges must be too few");
  CHECK(r.edges == 5, "edges must be reported even on failure");
  CHECK(bm_estimate(few, 0, TICK_HZ, &r) == BM_TOO_FEW, "no edge must be too few");
}

static void test_out_of_range(void)
{
  stream_t s = {2000, 8, 100, 20, 0, 2};  /* 2 kbit/s: slower than any CAN bus we accept */
  bm_result_t r;
  seed = 21;
  size_t n = make_edges(&s);
  CHECK(bm_estimate(ts, n, TICK_HZ, &r) == BM_OUT_OF_RANGE, "2 kbit/s must be out of range");
}

int main(void)
{
  test_every_rate();
  test_jitter();
  test_glitches_ignored();
  test_idle_gaps_ignored();
  test_three_bit_minimum_found();
  test_single_repeated_frame();
  test_random_intervals_fail();
  test_too_few_edges();
  test_out_of_range();
  return check_report();
}
