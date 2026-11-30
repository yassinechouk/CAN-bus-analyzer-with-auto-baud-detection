/**
 * Unit tests for autobaud, on a simulated bus (tests/fake_can_hw.c).
 *
 * Build and run from the repo root:
 *   gcc -std=c11 -Wall -Wextra -Werror -ICore/Inc -Itests tests/test_autobaud.c tests/fake_can_hw.c Core/Src/autobaud.c Core/Src/bit_timing.c -o test_autobaud
 *   ./test_autobaud
 */
#include <string.h>
#include "autobaud.h"
#include "fake_can_hw.h"
#include "check.h"

#define MAX_EVENTS 512
#define S_US 1000000ULL

static autobaud_event_t events[MAX_EVENTS];
static int event_count;

static void record(const autobaud_event_t *ev)
{
  if (event_count < MAX_EVENTS)
  {
    events[event_count++] = *ev;
  }
}

static void start(autobaud_mode_t mode, uint32_t bus_rate, uint64_t period_us)
{
  fake_reset();
  event_count = 0;
  fake_bus_set(bus_rate, period_us);
  autobaud_init(mode, record, fake_now());
}

/* Index of the first event of this type from index from, or -1. */
static int find_event(autobaud_event_type_t type, int from)
{
  for (int i = from; i < event_count; i++)
  {
    if (events[i].type == type)
    {
      return i;
    }
  }
  return -1;
}

static int count_events(autobaud_event_type_t type)
{
  int n = 0;
  for (int i = 0; i < event_count; i++)
  {
    n += (events[i].type == type) ? 1 : 0;
  }
  return n;
}

/* Every table rate is found; every step before the lock is a REJECT (busy bus, 10 ms period,
 * 100 ms at the two slowest rates where a frame lasts about 13 ms). */
static void test_locks_on_each_rate(void)
{
  for (size_t i = 0; i < bit_timing_count(); i++)
  {
    uint32_t rate = bit_timing_get(i)->bitrate;
    start(AB_REAL_BUS, rate, (rate <= 20000U) ? 100000U : 10000U);
    fake_bus_run_until(5 * S_US);

    int lock = find_event(AB_EV_LOCK, 0);
    CHECK(lock >= 0 && events[lock].rate == rate, "bus at %lu: no lock on that rate", (unsigned long)rate);
    CHECK(autobaud_state() == AB_LOCKED && autobaud_locked_rate() != NULL &&
          autobaud_locked_rate()->bitrate == rate, "bus at %lu: state not locked on it", (unsigned long)rate);
    for (int e = 0; lock >= 0 && e < lock; e++)
    {
      if (events[e].type == AB_EV_STEP && events[e].rate != rate)
      {
        CHECK(events[e].step == HL_STEP_REJECT, "bus at %lu: step at %lu should be REJECT",
              (unsigned long)rate, (unsigned long)events[e].rate);
      }
    }
  }
}

/* A 500k bus is never reported at another rate (multiples and divisors included). */
static void test_rejects_wrong_rates(void)
{
  start(AB_REAL_BUS, 500000, 10000);
  fake_bus_run_until(10 * S_US);

  for (int i = 0; i < event_count; i++)
  {
    if (events[i].type == AB_EV_LOCK)
    {
      CHECK(events[i].rate == 500000U, "locked on %lu instead of 500000", (unsigned long)events[i].rate);
    }
  }
  CHECK(count_events(AB_EV_LOCK) == 1, "expected exactly one lock, got %d", count_events(AB_EV_LOCK));
}

/* The lock step is reported as OK with 3 frames just before the L event. */
static void test_lock_step_reported(void)
{
  start(AB_REAL_BUS, 250000, 10000);
  fake_bus_run_until(5 * S_US);

  int lock = find_event(AB_EV_LOCK, 0);
  CHECK(lock >= 1 && events[lock - 1].type == AB_EV_STEP && events[lock - 1].step == HL_STEP_OK &&
        events[lock - 1].rate == 250000U && events[lock - 1].detail == 3U,
        "the event before the lock must be S 250000 OK <ms> 3");
}

/* Two clean frames are not enough: step OK with 2, no lock. */
static void test_needs_three_frames(void)
{
  start(AB_REAL_BUS, 125000, 10000);
  fake_bus_limit_clean(2);
  fake_bus_run_until(8 * S_US);

  CHECK(count_events(AB_EV_LOCK) == 0, "locked with only 2 clean frames");
  int ok = -1;
  for (int i = 0; i < event_count; i++)
  {
    if (events[i].type == AB_EV_STEP && events[i].rate == 125000U && events[i].step == HL_STEP_OK)
    {
      ok = i;
      break;
    }
  }
  CHECK(ok >= 0 && events[ok].detail == 2U, "expected S 125000 OK <ms> 2");
}

/* A sparse bus (one frame every 400 ms) still locks. */
static void test_sparse_bus_locks(void)
{
  start(AB_REAL_BUS, 250000, 400000);
  fake_bus_run_until(30 * S_US);

  int lock = find_event(AB_EV_LOCK, 0);
  CHECK(lock >= 0 && events[lock].rate == 250000U, "sparse 250k bus did not lock within 30 s");
}

/* Empty bus: NO_TRAFFIC after one cycle, then a new cycle 1 s later. */
static void test_empty_bus(void)
{
  start(AB_REAL_BUS, 0, 0);
  fake_bus_run_until(6 * S_US);

  int n = find_event(AB_EV_NO_TRAFFIC, 0);
  CHECK(n >= 0, "no NO_TRAFFIC event after 6 s of empty bus");
  CHECK(count_events(AB_EV_LOCK) == 0 && count_events(AB_EV_UNKNOWN_RATE) == 0, "empty bus gave a lock or X");
  CHECK(autobaud_state() == AB_NO_TRAFFIC || autobaud_state() == AB_SCAN, "unexpected state");

  fake_bus_run_until(12 * S_US);
  int again = (n >= 0) ? find_event(AB_EV_STEP, n + 1) : -1;
  CHECK(again >= 0 && events[again].rate == 10000U, "no new cycle after NO_TRAFFIC");
}

/* A rate that is not in the table: UNKNOWN_RATE, never a lock. */
static void test_unknown_rate(void)
{
  start(AB_REAL_BUS, 83333, 10000);
  fake_bus_run_until(10 * S_US);

  CHECK(count_events(AB_EV_LOCK) == 0, "locked on a bus at 83.3 kbit/s");
  CHECK(find_event(AB_EV_UNKNOWN_RATE, 0) >= 0, "no UNKNOWN_RATE event for 83.3 kbit/s");
}

/* Rate change while locked: lost on errors, then locked on the new rate. */
static void test_rate_change_relocks(void)
{
  start(AB_REAL_BUS, 500000, 10000);
  fake_bus_run_until(3 * S_US);
  CHECK(autobaud_state() == AB_LOCKED, "not locked at 500k before the change");

  int before = event_count;
  fake_bus_set(250000, 10000);
  fake_bus_run_until(8 * S_US);

  int lost = find_event(AB_EV_LOST, before);
  CHECK(lost >= 0 && strcmp(events[lost].reason, "errors") == 0, "expected U errors after the rate change");
  CHECK(lost >= 0 && events[lost].error_frames == 0U, "real-bus mode must report 0 error frames");
  int lock = (lost >= 0) ? find_event(AB_EV_LOCK, lost) : -1;
  CHECK(lock >= 0 && events[lock].rate == 250000U, "no lock at 250k after the change");
}

/* Silence while locked: lost 2 s after the last frame. */
static void test_silence_unlocks(void)
{
  start(AB_REAL_BUS, 500000, 10000);
  fake_bus_run_until(3 * S_US);
  CHECK(autobaud_state() == AB_LOCKED, "not locked at 500k");

  int before = event_count;
  uint64_t silence_from = fake_now();
  fake_bus_set(0, 0);
  fake_bus_run_until(silence_from + 3 * S_US);

  int lost = find_event(AB_EV_LOST, before);
  CHECK(lost >= 0 && strcmp(events[lost].reason, "silence") == 0, "expected U silence");
  CHECK(autobaud_state() != AB_LOCKED, "still locked after 3 s of silence");
}

/* Bench ACK: normal mode once locked, silent again after the rate change. */
static void test_bench_ack_modes(void)
{
  start(AB_BENCH_ACK, 500000, 10000);
  fake_bus_run_until(3 * S_US);
  CHECK(autobaud_state() == AB_LOCKED && fake_last_mode() == CAN_HW_NORMAL && fake_last_rate() == 500000U,
        "bench ACK: expected normal mode at 500k after the lock");

  int before = event_count;
  fake_bus_set(250000, 10000);
  fake_bus_run_until(3 * S_US + 5000);  /* first error at the next frame, 10 ms later */
  int lost = find_event(AB_EV_LOST, before);
  CHECK(lost < 0, "lost before the first error");
  fake_bus_run_until(3 * S_US + 20000);
  lost = find_event(AB_EV_LOST, before);
  CHECK(lost >= 0 && events[lost].error_frames >= 1U, "bench ACK: lost must report at least one error frame");
  CHECK(fake_last_mode() == CAN_HW_SILENT, "bench ACK: must be silent again right after losing the lock");

  fake_bus_run_until(8 * S_US);
  CHECK(autobaud_state() == AB_LOCKED && fake_last_rate() == 250000U && fake_last_mode() == CAN_HW_NORMAL,
        "bench ACK: expected normal mode at 250k after the new lock");
}

/* Real bus: never normal mode, whatever happens. */
static void test_real_bus_never_normal(void)
{
  start(AB_REAL_BUS, 500000, 10000);
  fake_bus_run_until(3 * S_US);
  CHECK(fake_last_mode() == CAN_HW_SILENT, "real-bus mode switched to normal mode");
}

int main(void)
{
  test_locks_on_each_rate();
  test_rejects_wrong_rates();
  test_lock_step_reported();
  test_needs_three_frames();
  test_sparse_bus_locks();
  test_empty_bus();
  test_unknown_rate();
  test_rate_change_relocks();
  test_silence_unlocks();
  test_bench_ack_modes();
  test_real_bus_never_normal();
  return check_report();
}
