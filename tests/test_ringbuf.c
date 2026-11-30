/**
 * Unit tests for ringbuf and for the 64-bit extension of timebase.
 *
 * Build and run from the repo root:
 *   gcc -std=c11 -Wall -Wextra -Werror -DHOST_TEST -ICore/Inc -Itests tests/test_ringbuf.c Core/Src/ringbuf.c Core/Src/timebase.c -o test_ringbuf
 *   ./test_ringbuf
 */
#include <string.h>
#include "ringbuf.h"
#include "timebase.h"
#include "check.h"

static rx_item_t item(uint32_t n)
{
  rx_item_t it;
  memset(&it, 0, sizeof(it));
  it.cycles = n;
  it.f.id = n & 0x7FFU;
  it.f.dlc = 1;
  it.f.data[0] = (uint8_t)n;
  return it;
}

static void test_empty_pop(void)
{
  rx_item_t out;
  ringbuf_reset();
  CHECK(ringbuf_pop(&out) == 0, "pop on an empty queue must return 0");
}

static void test_push_pop_order(void)
{
  rx_item_t out;
  ringbuf_reset();
  for (uint32_t n = 1; n <= 10; n++)
  {
    rx_item_t in = item(n);
    CHECK(ringbuf_push(&in) == 1, "push %u refused", (unsigned)n);
  }
  for (uint32_t n = 1; n <= 10; n++)
  {
    CHECK(ringbuf_pop(&out) == 1 && out.cycles == n && out.f.data[0] == (uint8_t)n,
          "item %u out of order", (unsigned)n);
  }
  CHECK(ringbuf_pop(&out) == 0, "queue should be empty after 10 pops");
}

static void test_wraparound(void)
{
  rx_item_t out;
  int ok = 1;
  ringbuf_reset();
  for (uint32_t n = 0; n < 600; n++)  /* more than twice the size: indexes wrap */
  {
    rx_item_t in = item(n);
    ok &= ringbuf_push(&in) == 1;
    ok &= ringbuf_pop(&out) == 1 && out.cycles == n;
  }
  CHECK(ok, "push/pop pairs failed across the index wrap");
  CHECK(ringbuf_drops() == 0, "no drop expected");
}

static void test_full_counts_drop(void)
{
  rx_item_t out;
  ringbuf_reset();
  for (uint32_t n = 0; n < RINGBUF_SIZE; n++)
  {
    rx_item_t in = item(n);
    CHECK(ringbuf_push(&in) == 1, "push %u refused before full", (unsigned)n);
  }
  rx_item_t extra = item(999);
  CHECK(ringbuf_push(&extra) == 0, "push into a full queue must return 0");
  CHECK(ringbuf_drops() == 1, "the refused frame must be counted, got %u", (unsigned)ringbuf_drops());
  CHECK(ringbuf_pop(&out) == 1 && out.cycles == 0, "oldest frame must still be first");
}

static void test_extend_across_wrap(void)
{
  timebase_reset();
  /* Walk to just before the wrap in steps below 2^31 cycles (26.8 s), as the main loop does. */
  (void)timebase_extend_us(0x7FFFFFFFU);
  uint64_t a = timebase_extend_us(0xFFFFFF00U);
  uint64_t b = timebase_extend_us(0x00000100U);  /* 512 cycles later, after the wrap */
  CHECK(b > a, "time went backwards across the wrap");
  CHECK(b - a == 6U, "512 cycles at 80 MHz = 6.4 us, expected 6, got %llu", (unsigned long long)(b - a));
}

static void test_earlier_timestamp_not_a_wrap(void)
{
  timebase_reset();
  (void)timebase_extend_us(80000000U);            /* now = 1 s */
  uint64_t earlier = timebase_extend_us(79999200U);  /* a frame stamped 10 us before */
  CHECK(earlier == 999990U, "an earlier count must give an earlier time, got %llu", (unsigned long long)earlier);
  uint64_t later = timebase_extend_us(80000800U);
  CHECK(later == 1000010U, "time must continue after an earlier count, got %llu", (unsigned long long)later);
}

static void test_long_run(void)
{
  timebase_reset();
  uint64_t t = 0;
  uint32_t c = 0;
  for (int i = 0; i < 300; i++)  /* 300 steps of 1 s: more than five wraps */
  {
    c += 80000000U;
    t = timebase_extend_us(c);
  }
  CHECK(t == 300000000U, "after 300 s expected 300000000 us, got %llu", (unsigned long long)t);
}

int main(void)
{
  test_empty_pop();
  test_push_pop_order();
  test_wraparound();
  test_full_counts_drop();
  test_extend_across_wrap();
  test_earlier_timestamp_not_a_wrap();
  test_long_run();
  return check_report();
}
