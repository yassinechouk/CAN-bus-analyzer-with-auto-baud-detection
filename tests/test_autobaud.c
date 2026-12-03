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

static void start_m(autobaud_mode_t mode, uint32_t bus_rate, uint64_t period_us, int measure)
{
  fake_reset();
  event_count = 0;
  fake_bus_set(bus_rate, period_us);
  autobaud_enable_measure(measure);
  autobaud_init(mode, record, fake_now());
}

/* The scan tests run with the measurement off, so the scan itself stays covered. */
static void start(autobaud_mode_t mode, uint32_t bus_rate, uint64_t period_us)
{
  start_m(mode, bus_rate, period_us, 0);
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

/* A heartbeat bus (one frame per second, like CANopen) locks and is never reported as an
 * unknown rate: clean frames at a candidate outweigh rejects at its neighbours. */
static void test_one_second_bus_locks(void)
{
  start(AB_REAL_BUS, 250000, 1050000);  /* 1 Hz with a little jitter */
  fake_bus_run_until(60 * S_US);

  int lock = find_event(AB_EV_LOCK, 0);
  CHECK(lock >= 0 && events[lock].rate == 250000U, "1 s heartbeat bus at 250k did not lock within 60 s");
  int x = find_event(AB_EV_UNKNOWN_RATE, 0);
  CHECK(x < 0 || (lock >= 0 && x > lock), "1 s heartbeat bus reported as unknown rate before the lock");
}

/* Frames queued before the controller was restarted belong to the previous rate: they must
 * not count for the new candidate. A late stamp must not wrap the step time. */
static void test_stale_frames_ignored(void)
{
  can_frame_t f;
  memset(&f, 0, sizeof(f));
  f.dlc = 1;

  start(AB_REAL_BUS, 0, 0);
  fake_bus_run_until(600000);  /* 10k QUIET at 0.5 s, 20k candidate running */
  uint32_t old_epoch = can_hw_epoch() - 1U;
  for (int i = 0; i < 3; i++)
  {
    autobaud_on_frame(&f, old_epoch, fake_now());
  }
  CHECK(count_events(AB_EV_LOCK) == 0, "frames from the previous rate locked the new candidate");

  for (int i = 0; i < 3; i++)
  {
    autobaud_on_frame(&f, can_hw_epoch(), 400000);  /* stamped before the step started */
  }
  int ok = find_event(AB_EV_LOCK, 0);
  CHECK(ok >= 0 && events[ok].rate == 20000U, "current-epoch frames did not lock");
  ok = (ok > 0) ? ok - 1 : 0;
  CHECK(events[ok].type == AB_EV_STEP && events[ok].ms < 1000U, "step time wrapped: %u ms", (unsigned)events[ok].ms);
}

/* ---- measuring the bit time ---- */

static void test_measure_locks_fast(void)
{
  start_m(AB_REAL_BUS, 500000, 10000, 1);
  fake_bus_run_until(1 * S_US);
  int m = find_event(AB_EV_MEASURE, 0);
  int lock = find_event(AB_EV_LOCK, 0);
  CHECK(m >= 0 && events[m].rate >= 495000U && events[m].rate <= 505000U, "measured %u", m >= 0 ? (unsigned)events[m].rate : 0U);
  CHECK(m >= 0 && events[m].detail >= 64U && events[m].bit_ns >= 1990U && events[m].bit_ns <= 2010U, "edges / bit_ns wrong");
  CHECK(lock >= 0 && events[lock].rate == 500000U && events[lock].ms < 400U, "no fast lock at 500k (%u ms)", lock >= 0 ? (unsigned)events[lock].ms : 0U);
  CHECK(lock >= 0 && find_event(AB_EV_STEP, 0) >= 0 && events[find_event(AB_EV_STEP, 0)].step == HL_STEP_OK, "the only step must be the confirmation");
}

static void test_measure_locks_83k(void)
{
  start_m(AB_REAL_BUS, 83333, 10000, 1);
  fake_bus_run_until(2 * S_US);
  int lock = find_event(AB_EV_LOCK, 0);
  CHECK(lock >= 0 && events[lock].rate == 83333U, "83.3k (not in the table) did not lock");
  CHECK(autobaud_locked_rate() != NULL && autobaud_locked_rate()->prescaler == 60U, "83.3k must use 60 x 16 quanta");
}

static void test_no_edges_falls_back_to_scan(void)
{
  start_m(AB_REAL_BUS, 0, 0, 1);
  fake_bus_run_until(8 * S_US);
  int m = find_event(AB_EV_MEASURE, 0);
  CHECK(m >= 0 && events[m].rate == 0U, "an empty bus must give a failed measurement");
  CHECK(find_event(AB_EV_STEP, m) >= 0, "the scan must run after a failed measurement");
  CHECK(find_event(AB_EV_NO_TRAFFIC, 0) >= 0, "empty bus must still end in NO_TRAFFIC");
}

static void test_wrong_measure_falls_back(void)
{
  start_m(AB_REAL_BUS, 500000, 10000, 1);
  fake_bus_edge_rate(250000);  /* the edges lie: they say 250k, the frames are at 500k */
  fake_bus_run_until(6 * S_US);
  int m = find_event(AB_EV_MEASURE, 0);
  int rej = find_event(AB_EV_STEP, m);
  int lock = find_event(AB_EV_LOCK, 0);
  CHECK(m >= 0 && events[m].rate >= 247500U && events[m].rate <= 252500U, "measure should say 250k");
  CHECK(rej >= 0 && events[rej].rate == 250000U && events[rej].step == HL_STEP_REJECT, "250k must be rejected by the confirmation");
  CHECK(lock >= 0 && events[lock].rate == 500000U, "the scan must then find 500k");
  for (int i = 0; i < event_count; i++)
  {
    CHECK(!(events[i].type == AB_EV_LOCK && events[i].rate == 250000U), "never lock on the wrong measurement");
  }
}

/* Bench ACK: right after a rate change the lone Pi damages its first frames with active error
 * flags. A good measurement whose confirmation fails is measured and confirmed again (3 tries)
 * before the slow scan. */
static void test_confirm_retries_measure(void)
{
  start_m(AB_REAL_BUS, 500000, 10000, 1);
  fake_bus_damage_next(1);
  fake_bus_run_until(2 * S_US);
  int lock = find_event(AB_EV_LOCK, 0);
  int measures = 0;
  for (int i = 0; i < (lock < 0 ? event_count : lock); i++)
  {
    measures += events[i].type == AB_EV_MEASURE;
    CHECK(!(events[i].type == AB_EV_STEP && events[i].rate == 10000U), "no slow scan after one damaged frame");
  }
  CHECK(lock >= 0 && events[lock].rate == 500000U && events[lock].ms < 1000U, "500k not locked quickly after a retry");
  CHECK(measures == 2, "expected 2 measurements, got %d", measures);
}

static void test_confirm_gives_up_after_three(void)
{
  start_m(AB_REAL_BUS, 500000, 10000, 1);
  fake_bus_damage_next(1000);
  fake_bus_run_until(4 * S_US);
  int first_scan = -1, measures = 0;
  for (int i = 0; i < event_count; i++)
  {
    if (events[i].type == AB_EV_STEP && events[i].rate == 10000U)
    {
      first_scan = i;
      break;
    }
    measures += events[i].type == AB_EV_MEASURE;
  }
  CHECK(first_scan >= 0 && measures == 3, "the scan must start after 3 failed confirmations (%d)", measures);
}

static void test_measure_again_after_lost(void)
{
  start_m(AB_REAL_BUS, 500000, 10000, 1);
  fake_bus_run_until(1 * S_US);
  fake_bus_set(250000, 10000);
  fake_bus_run_until(3 * S_US);
  int lost = find_event(AB_EV_LOST, 0);
  int m2 = (lost >= 0) ? find_event(AB_EV_MEASURE, lost) : -1;
  int lock2 = (m2 >= 0) ? find_event(AB_EV_LOCK, m2) : -1;
  CHECK(m2 >= 0 && lock2 >= 0 && events[lock2].rate == 250000U, "after a rate change the new rate must be measured and locked");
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
  test_one_second_bus_locks();
  test_measure_locks_fast();
  test_measure_locks_83k();
  test_no_edges_falls_back_to_scan();
  test_wrong_measure_falls_back();
  test_measure_again_after_lost();
  test_confirm_retries_measure();
  test_confirm_gives_up_after_three();
  test_stale_frames_ignored();
  test_empty_bus();
  test_unknown_rate();
  test_rate_change_relocks();
  test_silence_unlocks();
  test_bench_ack_modes();
  test_real_bus_never_normal();
  return check_report();
}
