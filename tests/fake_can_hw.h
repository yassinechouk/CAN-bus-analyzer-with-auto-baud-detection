/**
 * fake_can_hw: a simulated CAN bus that implements can_hw.h for host tests of autobaud.
 *
 * The bus has a real rate and sends one frame every period. When the frame time comes:
 * - if the controller was started at the bus rate, the frame is delivered with
 *   autobaud_on_frame() (the job of the application on the target);
 * - otherwise the controller sees an error (REC 1, LEC form), as measured on the bench (B3b).
 * Rate 0 = empty bus. A rate that is not in the table gives errors at every candidate.
 */
#ifndef FAKE_CAN_HW_H
#define FAKE_CAN_HW_H

#include <stdint.h>
#include "can_hw.h"

/* Change the bus: real rate (0 = no traffic) and frame period in microseconds. The next
 * frame comes one period after the current simulated time. */
void fake_bus_set(uint32_t rate, uint64_t period_us);

/* Limit the number of frames delivered at the matching rate (errors at other rates continue).
 * UINT32_MAX = unlimited (default after fake_bus_set). */
void fake_bus_limit_clean(uint32_t frames);

/* Run the simulation from the current time up to to_us, in 100 us ticks, calling
 * autobaud_poll() at every tick. */
void fake_bus_run_until(uint64_t to_us);

/* Current simulated time. */
uint64_t fake_now(void);

/* Reset time to 0 and the controller to "never started". */
void fake_reset(void);

/* Mode and rate of the last can_hw_start(), and how many times it was called. */
can_hw_mode_t fake_last_mode(void);
uint32_t fake_last_rate(void);

#endif /* FAKE_CAN_HW_H */
