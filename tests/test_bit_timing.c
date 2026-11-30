/**
 * Unit tests for bit_timing. They run on a PC (host gcc), not on the STM32:
 * bit_timing has no HAL dependency, so the same source file is tested here.
 *
 * Build and run from the repo root:
 *   gcc -std=c11 -Wall -Wextra -ICore/Inc tests/test_bit_timing.c Core/Src/bit_timing.c -o test_bit_timing
 *   ./test_bit_timing
 */
#include <stdio.h>
#include "bit_timing.h"

static int checks;
static int failures;

/* Minimal test macro: count every check, print file:line and a message for each failure. */
#define CHECK(cond, ...)                                    \
  do                                                        \
  {                                                         \
    checks++;                                               \
    if (!(cond))                                            \
    {                                                       \
      failures++;                                           \
      printf("FAIL %s:%d: ", __FILE__, __LINE__);           \
      printf(__VA_ARGS__);                                  \
      printf("\n");                                         \
    }                                                       \
  } while (0)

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

int main(void)
{
  test_exact_bitrate();
  test_sample_point();
  test_hardware_limits();
  test_sorted_no_duplicate();
  test_lookup();
  test_known_values();

  printf("%d checks, %d failures\n", checks, failures);
  return (failures == 0) ? 0 : 1;
}
