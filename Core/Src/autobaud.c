/**
 * autobaud: bit-rate detection state machine. See autobaud.h and design section 9.
 */
#include <stddef.h>
#include "autobaud.h"
#include "can_hw.h"
#include "bitrate_meter.h"
#include "edge_capture.h"

#define AB_LOCK_FRAMES        3U         /* clean frames needed to lock */
#define AB_WINDOW_FRAMES      5U         /* window covers at least this many longest frames */
#define AB_FRAME_BITS         135U       /* longest classic frame with stuffing, in bits */
/* Floor of the listening window. It must exceed the gap between two frames on the bus:
 * the candidate before the right one is rejected at a frame, so the right one starts just
 * after a frame and needs the next one inside its window (design value 50 ms, raised to
 * 500 ms so buses sending every few hundred ms still lock; see MEASUREMENTS.md). */
#define AB_WINDOW_FLOOR_US    500000U
#define AB_CONFIRM_TIMEOUT_US 2000000U   /* after each clean frame, time to get the next one */
#define AB_SILENCE_TIMEOUT_US 2000000U   /* locked with no frame for this long: lock lost */
#define AB_RETRY_DELAY_US     1000000U   /* wait after NO_TRAFFIC or UNKNOWN_RATE */
#define AB_MEASURE_WINDOW_US  300000U    /* edge capture ends at EDGE_CAPTURE_MAX or after this */
#define AB_SNAP_PERMILLE      15U        /* a measured rate this close to a table rate uses it */
#define AB_CONFIRM_TRIES      3U         /* measure + confirm attempts before the slow scan */

static autobaud_mode_t   mode;
static autobaud_event_fn on_event;
static autobaud_state_t  state;

static size_t   idx;             /* current candidate (SCAN) or locked entry (LOCKED) */
static uint64_t step_start_us;   /* when the current candidate was started */
static uint64_t window_us;       /* listening window of the current candidate */
static uint32_t clean_frames;    /* clean frames seen at the current candidate */
static uint64_t confirm_end_us;  /* deadline once the first clean frame arrived */
static int      any_reject;      /* in this cycle */
static int      any_ok;          /* in this cycle */
static uint64_t scan_start_us;   /* start of the scan that will lead to the lock */
static uint64_t last_frame_us;   /* LOCKED: time of the last frame */
static uint64_t retry_at_us;     /* NO_TRAFFIC / UNKNOWN_RATE: when to scan again */
static int      measure_on = 1;  /* measure the bit time before scanning */
static uint64_t measure_start_us;
static int      confirming;      /* the current candidate comes from a measurement */
static uint32_t confirm_fails;   /* failed confirmations since the last begin_scan */
static const bit_timing_t *cur;  /* candidate being tried, or the locked timing */
static bit_timing_t measured;    /* timing computed for a measured rate not in the table */

static void emit_full(autobaud_event_type_t type, uint32_t rate, hl_step_t step, uint32_t ms,
                      uint32_t detail, const char *reason, uint32_t error_frames, uint32_t bit_ns)
{
  if (on_event != NULL)
  {
    autobaud_event_t ev = {type, rate, step, ms, detail, reason, error_frames, bit_ns};
    on_event(&ev);
  }
}

static void emit(autobaud_event_type_t type, uint32_t rate, hl_step_t step, uint32_t ms,
                 uint32_t detail, const char *reason, uint32_t error_frames)
{
  emit_full(type, rate, step, ms, detail, reason, error_frames, 0U);
}

static uint32_t elapsed_ms(uint64_t from_us, uint64_t now_us)
{
  if (now_us < from_us)
  {
    return 0;  /* a frame stamped just before the step started: never wrap */
  }
  return (uint32_t)((now_us - from_us) / 1000U);
}

/* Error seen since the last (re)start: any receive error or a protocol error code. */
static int has_error(const can_hw_status_t *st)
{
  return st->rec > 0U || (st->lec >= CAN_LEC_STUFF && st->lec <= CAN_LEC_CRC);
}

static void start_candidate(uint64_t now_us)
{
  const bit_timing_t *bt = cur;
  uint64_t frames_window = (uint64_t)AB_WINDOW_FRAMES * AB_FRAME_BITS * 1000000U / bt->bitrate;

  (void)can_hw_start(bt, CAN_HW_SILENT);  /* full re-init: error counters back to 0 */
  step_start_us = now_us;
  window_us     = (frames_window > AB_WINDOW_FLOOR_US) ? frames_window : AB_WINDOW_FLOOR_US;
  clean_frames  = 0;
  confirm_end_us = 0;
}

static void begin_cycle(uint64_t now_us)
{
  state      = AB_SCAN;
  idx        = 0;
  any_reject = 0;
  any_ok     = 0;
  confirming = 0;
  cur        = bit_timing_get(0);
  start_candidate(now_us);
}

/* The controller lets go of PB8 and TIM4 timestamps the falling edges of the bus. */
static void begin_measure(uint64_t now_us)
{
  can_hw_stop();
  edge_capture_start();
  state = AB_MEASURE;
  measure_start_us = now_us;
}

static void begin_scan(uint64_t now_us)
{
  scan_start_us = now_us;
  confirm_fails = 0;
  if (measure_on)
  {
    begin_measure(now_us);
  }
  else
  {
    begin_cycle(now_us);
  }
}

/* Estimate the bit rate from the edges; confirm it like a scan candidate, or fall back to the
 * scan. The lock decision itself is unchanged: 3 clean frames in silent mode. */
static void finish_measure(uint64_t now_us)
{
  bm_result_t r;
  const bit_timing_t *t = NULL;

  edge_capture_stop();
  int rc = bm_estimate(edge_capture_data(), edge_capture_count(), EDGE_CAPTURE_TICK_HZ, &r);
  uint32_t bit_ns = (rc == BM_OK)
    ? (uint32_t)(((uint64_t)r.bit_ticks_x16 * 1000000000U + 8U * EDGE_CAPTURE_TICK_HZ) / (16U * (uint64_t)EDGE_CAPTURE_TICK_HZ))
    : 0U;
  emit_full(AB_EV_MEASURE, (rc == BM_OK) ? r.rate : 0U, HL_STEP_QUIET, elapsed_ms(measure_start_us, now_us),
            r.edges, NULL, 0, bit_ns);
  if (rc == BM_OK)
  {
    t = bit_timing_nearest(r.rate, AB_SNAP_PERMILLE);
    if (t == NULL && bit_timing_compute(BIT_TIMING_CAN_CLOCK_HZ, r.rate, &measured) == 0)
    {
      t = &measured;  /* a rate outside the table, e.g. 83.3 kbit/s */
    }
  }
  if (t == NULL)
  {
    begin_cycle(now_us);
    return;
  }
  state = AB_SCAN;
  any_reject = 0;
  any_ok = 0;
  confirming = 1;
  cur = t;
  start_candidate(now_us);
}

static void end_of_cycle(uint64_t now_us)
{
  if (any_ok)
  {
    /* Clean frames at some candidate, but too few to confirm (sparse bus): try again at once.
     * This wins over rejects at other candidates, which a sparse bus also produces. */
    begin_cycle(now_us);
  }
  else if (any_reject)
  {
    state = AB_UNKNOWN_RATE;
    retry_at_us = now_us + AB_RETRY_DELAY_US;
    emit(AB_EV_UNKNOWN_RATE, 0, HL_STEP_QUIET, 0, 0, NULL, 0);
  }
  else
  {
    state = AB_NO_TRAFFIC;
    retry_at_us = now_us + AB_RETRY_DELAY_US;
    emit(AB_EV_NO_TRAFFIC, 0, HL_STEP_QUIET, 0, 0, NULL, 0);
  }
}

static void next_candidate(uint64_t now_us)
{
  if (confirming)
  {
    /* Not confirmed. On the bench a lone transmitter damages its first unacknowledged frames
     * (active error flags) until it turns error-passive: measure and confirm again a few
     * times, then scan as before. */
    confirm_fails++;
    if (confirm_fails < AB_CONFIRM_TRIES)
    {
      begin_measure(now_us);
    }
    else
    {
      begin_cycle(now_us);
    }
    return;
  }
  idx++;
  if (idx >= bit_timing_count())
  {
    end_of_cycle(now_us);
  }
  else
  {
    cur = bit_timing_get(idx);
    start_candidate(now_us);
  }
}

static void lock(uint64_t now_us)
{
  const bit_timing_t *bt = cur;

  emit(AB_EV_STEP, bt->bitrate, HL_STEP_OK, elapsed_ms(step_start_us, now_us), clean_frames, NULL, 0);
  state = AB_LOCKED;
  last_frame_us = now_us;
  if (mode == AB_BENCH_ACK)
  {
    /* The rate is confirmed: acknowledge from now on so the bench network can flow. */
    (void)can_hw_start(bt, CAN_HW_NORMAL);
  }
  emit(AB_EV_LOCK, bt->bitrate, HL_STEP_OK, elapsed_ms(scan_start_us, now_us), 0, NULL, 0);
}

void autobaud_enable_measure(int on)
{
  measure_on = on;
}

void autobaud_init(autobaud_mode_t m, autobaud_event_fn cb, uint64_t now_us)
{
  mode = m;
  on_event = cb;
  begin_scan(now_us);
}

void autobaud_on_frame(const can_frame_t *f, uint32_t epoch, uint64_t now_us)
{
  (void)f;

  if (epoch != can_hw_epoch())
  {
    return;  /* queued before the last restart: it belongs to the previous rate */
  }

  if (state == AB_LOCKED)
  {
    last_frame_us = now_us;
    return;
  }
  if (state != AB_SCAN)
  {
    return;
  }

  can_hw_status_t st;
  can_hw_status(&st);
  if (has_error(&st))
  {
    return;  /* autobaud_poll() rejects this candidate */
  }

  clean_frames++;
  /* Each clean frame extends the window, so a bus sending every second (heartbeat) has time
   * to deliver its 3 frames even with some jitter. */
  confirm_end_us = now_us + AB_CONFIRM_TIMEOUT_US;
  if (clean_frames >= AB_LOCK_FRAMES)
  {
    lock(now_us);
  }
}

void autobaud_poll(uint64_t now_us)
{
  can_hw_status_t st;

  switch (state)
  {
    case AB_MEASURE:
      if (edge_capture_count() >= EDGE_CAPTURE_MAX || now_us - measure_start_us >= AB_MEASURE_WINDOW_US)
      {
        finish_measure(now_us);
      }
      break;

    case AB_SCAN:
    {
      uint32_t rate = cur->bitrate;
      can_hw_status(&st);
      if (has_error(&st))
      {
        any_reject = 1;
        emit(AB_EV_STEP, rate, HL_STEP_REJECT, elapsed_ms(step_start_us, now_us), (uint32_t)st.lec, NULL, 0);
        next_candidate(now_us);
      }
      else if (clean_frames > 0U)
      {
        if (now_us >= confirm_end_us)
        {
          any_ok = 1;
          emit(AB_EV_STEP, rate, HL_STEP_OK, elapsed_ms(step_start_us, now_us), clean_frames, NULL, 0);
          next_candidate(now_us);
        }
      }
      else if (now_us - step_start_us >= window_us)
      {
        emit(AB_EV_STEP, rate, HL_STEP_QUIET, elapsed_ms(step_start_us, now_us), 0, NULL, 0);
        next_candidate(now_us);
      }
      break;
    }

    case AB_LOCKED:
      can_hw_status(&st);
      if (has_error(&st))
      {
        /* In bench ACK the controller is in normal mode and has answered each error with an
         * error flag: one per receive error counted. In real-bus mode it is silent. */
        uint32_t error_frames = (mode == AB_BENCH_ACK) ? st.rec : 0U;
        if (mode == AB_BENCH_ACK && error_frames == 0U)
        {
          error_frames = 1U;
        }
        emit(AB_EV_LOST, cur->bitrate, HL_STEP_QUIET, 0, 0, "errors", error_frames);
        begin_scan(now_us);  /* back to silent mode at once */
      }
      else if (now_us - last_frame_us >= AB_SILENCE_TIMEOUT_US)
      {
        emit(AB_EV_LOST, cur->bitrate, HL_STEP_QUIET, 0, 0, "silence", 0);
        begin_scan(now_us);
      }
      break;

    case AB_NO_TRAFFIC:
    case AB_UNKNOWN_RATE:
      if (now_us >= retry_at_us)
      {
        begin_scan(now_us);
      }
      break;
  }
}

autobaud_state_t autobaud_state(void)
{
  return state;
}

const bit_timing_t *autobaud_locked_rate(void)
{
  return (state == AB_LOCKED) ? cur : NULL;
}
