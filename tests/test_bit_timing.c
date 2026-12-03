/**
 * Unit tests for bit_timing. They run on a PC (host gcc), not on the STM32:
 * bit_timing has no HAL dependency, so the same source file is tested here.
 *
 * Build and run from the repo root:
 *   gcc -std=c11 -Wall -Wextra -Werror -ICore/Inc -Itests tests/test_bit_timing.c Core/Src/bit_timing.c -o test_bit_timing
 *   ./test_bit_timing
 */
#include "bit_timing.h"
#include "check.h"

/* 1. Every entry produces exactly its nominal rate: catches a prescaler or segment typo. */
static void test_exact_bitrate(void)
{
  for (size_t i = 0; i < bit_timing_count(); i++)
  {
    const bit_timing_t *bt = bit_timing_get(i);
    uint32_t actual = bit_timing_actual_bitrate(bt, BIT_TIMING_CAN_CLOCK_HZ);
    uint32_t tq_per_bit = 1U + bt->bs1_tq + bt->bs2_tq;

    CHECK(actual == bt->bitrate, "%lu bit/s entry gives %lu bit/s",
          (unsigned long)bt->bitrate, (unsigned long)actual);
    /* Exact means no remainder, not only "equal after rounding down". */
    CHECK(BIT_TIMING_CAN_CLOCK_HZ % ((uint32_t)bt->prescaler * tq_per_bit) == 0U,
          "%lu bit/s entry is not an exact divisor of the clock", (unsigned long)bt->bitrate);
  }
}

/* 2. Sample point between 75 % and 90 %: catches BS1 and BS2 swapped. */
static void test_sample_point(void)
{
  for (size_t i = 0; i < bit_timing_count(); i++)
  {
    const bit_timing_t *bt = bit_timing_get(i);
    uint32_t sp = bit_timing_sample_point_permille(bt);

    CHECK(sp >= 750U && sp <= 900U, "%lu bit/s: sample point %lu per mille out of 750..900",
          (unsigned long)bt->bitrate, (unsigned long)sp);
  }
}

/* 3. Every value fits the bxCAN registers, and SJW <= BS2 as the CAN standard requires. */
static void test_hardware_limits(void)
{
  for (size_t i = 0; i < bit_timing_count(); i++)
  {
    const bit_timing_t *bt = bit_timing_get(i);

    CHECK(bt->prescaler >= 1U && bt->prescaler <= 1024U, "%lu bit/s: prescaler %u out of 1..1024",
          (unsigned long)bt->bitrate, bt->prescaler);
    CHECK(bt->bs1_tq >= 1U && bt->bs1_tq <= 16U, "%lu bit/s: BS1 %u out of 1..16",
          (unsigned long)bt->bitrate, bt->bs1_tq);
    CHECK(bt->bs2_tq >= 1U && bt->bs2_tq <= 8U, "%lu bit/s: BS2 %u out of 1..8",
          (unsigned long)bt->bitrate, bt->bs2_tq);
    CHECK(bt->sjw_tq >= 1U && bt->sjw_tq <= 4U && bt->sjw_tq <= bt->bs2_tq,
          "%lu bit/s: SJW %u must be 1..4 and <= BS2 %u",
          (unsigned long)bt->bitrate, bt->sjw_tq, bt->bs2_tq);
  }
}

/* 4. Sorted from slowest to fastest with no duplicate: auto-baud relies on this order. */
static void test_sorted_no_duplicate(void)
{
  for (size_t i = 1; i < bit_timing_count(); i++)
  {
    CHECK(bit_timing_get(i - 1)->bitrate < bit_timing_get(i)->bitrate,
          "entries %u and %u are not strictly increasing", (unsigned)(i - 1), (unsigned)i);
  }
}

/* 5. Lookup functions: right entry when present, NULL when absent or out of range. */
static void test_lookup(void)
{
  CHECK(bit_timing_count() == 9U, "expected 9 entries, got %u", (unsigned)bit_timing_count());

  for (size_t i = 0; i < bit_timing_count(); i++)
  {
    const bit_timing_t *bt = bit_timing_get(i);
    CHECK(bit_timing_find(bt->bitrate) == bt, "find(%lu) does not return its own entry",
          (unsigned long)bt->bitrate);
  }
  CHECK(bit_timing_get(bit_timing_count()) == NULL, "get(count) must be NULL");
  CHECK(bit_timing_find(83333U) == NULL, "83.3 kbit/s is not in the table, find must return NULL");
  CHECK(bit_timing_find(0U) == NULL, "find(0) must return NULL");
}

/* 6. The values written in docs/ARCHITECTURE.md and used on the bench. */
static void test_known_values(void)
{
  const struct { uint32_t bitrate; uint16_t prescaler; } expected[] =
  {
    { 1000000U, 5U }, { 500000U, 10U }, { 250000U, 20U }, { 125000U, 40U },
  };

  for (size_t i = 0; i < sizeof(expected) / sizeof(expected[0]); i++)
  {
    const bit_timing_t *bt = bit_timing_find(expected[i].bitrate);
    CHECK(bt != NULL && bt->prescaler == expected[i].prescaler,
          "%lu bit/s should use prescaler %u", (unsigned long)expected[i].bitrate,
          expected[i].prescaler);
  }
  CHECK(bit_timing_sample_point_permille(bit_timing_find(500000U)) == 875U,
        "500 kbit/s sample point should be 87.5 %% as on the bench");
}

/* A timing computed for any measured rate: valid for the bxCAN, rate error <= 1 %, sample point
 * near 87.5 %. */
static void check_computed(uint32_t rate, uint32_t want_err_permille)
{
  bit_timing_t bt;
  CHECK(bit_timing_compute(BIT_TIMING_CAN_CLOCK_HZ, rate, &bt) == 0, "no timing for %u", (unsigned)rate);
  uint32_t actual = bit_timing_actual_bitrate(&bt, BIT_TIMING_CAN_CLOCK_HZ);
  uint32_t diff = (actual > rate) ? actual - rate : rate - actual;
  CHECK((uint64_t)diff * 1000U <= (uint64_t)rate * want_err_permille, "%u: actual %u", (unsigned)rate, (unsigned)actual);
  CHECK(bt.prescaler >= 1U && bt.prescaler <= 1024U, "%u: prescaler %u", (unsigned)rate, (unsigned)bt.prescaler);
  CHECK(bt.bs1_tq >= 1U && bt.bs1_tq <= 16U && bt.bs2_tq >= 1U && bt.bs2_tq <= 8U, "%u: segments %u/%u", (unsigned)rate, (unsigned)bt.bs1_tq, (unsigned)bt.bs2_tq);
  CHECK(bt.sjw_tq >= 1U && bt.sjw_tq <= bt.bs2_tq, "%u: sjw", (unsigned)rate);
  uint32_t sp = bit_timing_sample_point_permille(&bt);
  CHECK(sp >= 800U && sp <= 900U, "%u: sample point %u", (unsigned)rate, (unsigned)sp);
  CHECK(bt.bitrate == actual, "%u: bitrate field must be the real rate", (unsigned)rate);
}

static void test_compute(void)
{
  bit_timing_t bt;
  check_computed(83333, 0);   /* 80 MHz / (60 x 16) exactly: the rate is rounded down */
  CHECK(bit_timing_compute(BIT_TIMING_CAN_CLOCK_HZ, 83333, &bt) == 0 && bt.prescaler * (1U + bt.bs1_tq + bt.bs2_tq) == 960U,
        "83.3k must be 960 clocks per bit");
  check_computed(33333, 1);
  check_computed(47619, 10);
  check_computed(500000, 0);
  check_computed(1000000, 0);
  check_computed(10000, 0);
  CHECK(bit_timing_compute(BIT_TIMING_CAN_CLOCK_HZ, 0, &bt) != 0, "rate 0 must fail");
  CHECK(bit_timing_compute(BIT_TIMING_CAN_CLOCK_HZ, 3000000, &bt) != 0, "3 Mbit/s must fail (fewer than 8 quanta)");
}

static void test_nearest(void)
{
  const bit_timing_t *bt = bit_timing_nearest(499000, 15);
  CHECK(bt != NULL && bt->bitrate == 500000U, "499 kbit/s must snap to 500k");
  bt = bit_timing_nearest(1010000, 15);
  CHECK(bt != NULL && bt->bitrate == 1000000U, "1.01 Mbit/s must snap to 1M");
  CHECK(bit_timing_nearest(83333, 15) == NULL, "83.3k is not near any table rate");
  CHECK(bit_timing_nearest(600000, 15) == NULL, "600k is not near any table rate");
  CHECK(bit_timing_nearest(509000, 15) == NULL, "509k is 1.8 %% away from 500k: too far");
}

int main(void)
{
  test_exact_bitrate();
  test_sample_point();
  test_hardware_limits();
  test_sorted_no_duplicate();
  test_lookup();
  test_known_values();
  test_compute();
  test_nearest();

  return check_report();
}
