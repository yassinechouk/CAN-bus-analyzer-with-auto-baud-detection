/**
 * autobaud: finds the bit rate of the bus among the bit_timing candidates (design section 9).
 *
 * Non-blocking state machine. The application feeds it every valid frame through
 * autobaud_on_frame() and calls autobaud_poll() often from the main loop; autobaud reads only
 * the error status of the controller (can_hw) and reports what it does through a callback.
 * Plain C, no HAL: host tests link tests/fake_can_hw.c instead of can_hw.c.
 */
#ifndef AUTOBAUD_H
#define AUTOBAUD_H

#include <stdint.h>
#include "bit_timing.h"
#include "can_frame.h"
#include "host_link_format.h"

typedef enum
{
  AB_REAL_BUS,   /* always silent: never drives the bus */
  AB_BENCH_ACK   /* silent while scanning, acknowledges (normal mode) once locked */
} autobaud_mode_t;

typedef enum
{
  AB_MEASURE,   /* timestamping edges to measure the bit time (CAN controller stopped) */
  AB_SCAN,
  AB_LOCKED,
  AB_NO_TRAFFIC,
  AB_UNKNOWN_RATE
} autobaud_state_t;

typedef enum
{
  AB_EV_STEP,          /* one candidate judged: step, ms, detail */
  AB_EV_LOCK,          /* locked: rate, ms = scan time */
  AB_EV_LOST,          /* lock lost: reason, error_frames */
  AB_EV_NO_TRAFFIC,    /* a full cycle with no traffic on any rate */
  AB_EV_UNKNOWN_RATE,  /* a full cycle with errors but no rate accepted */
  AB_EV_MEASURE        /* bit time measured: rate (0 = failed), detail = edges, bit_ns */
} autobaud_event_type_t;

typedef struct
{
  autobaud_event_type_t type;
  uint32_t    rate;          /* candidate or locked rate, bit/s */
  hl_step_t   step;          /* AB_EV_STEP only */
  uint32_t    ms;            /* step duration, or scan time for AB_EV_LOCK */
  uint32_t    detail;        /* can_lec_t for REJECT, clean frame count for OK */
  const char *reason;        /* AB_EV_LOST: "errors" or "silence" */
  uint32_t    error_frames;  /* AB_EV_LOST: error flags sent by the analyzer (0 in AB_REAL_BUS) */
  uint32_t    bit_ns;        /* AB_EV_MEASURE: measured bit time in ns (0 = failed) */
} autobaud_event_t;

typedef void (*autobaud_event_fn)(const autobaud_event_t *ev);

/* Measure the bit time before scanning (default on). Call before autobaud_init; the host tests
 * of the plain scan switch it off. */
void autobaud_enable_measure(int on);

/* Start: measure the bit time, then confirm it or scan from the slowest candidate.
 * on_event may be NULL. */
void autobaud_init(autobaud_mode_t mode, autobaud_event_fn on_event, uint64_t now_us);

/* Give autobaud every valid frame received, with the can_hw_epoch() it was received in and
 * its reception time. Frames from an older epoch (previous rate) are ignored. */
void autobaud_on_frame(const can_frame_t *f, uint32_t epoch, uint64_t now_us);

/* Advance timers and states; reads the controller error status. Call at least every 1 ms. */
void autobaud_poll(uint64_t now_us);

autobaud_state_t autobaud_state(void);

/* The locked timing (a table entry, or one computed for a measured rate), or NULL. */
const bit_timing_t *autobaud_locked_rate(void);

#endif /* AUTOBAUD_H */
