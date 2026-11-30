/**
 * timebase: microsecond time from the DWT cycle counter. See timebase.h.
 *
 * Host tests build this file with -DHOST_TEST: only the HAL-free extension is compiled.
 */
#include "timebase.h"

#ifndef HOST_TEST
#include "main.h"

void timebase_init(void)
{
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;  /* enable the trace block that holds DWT */
  DWT->CYCCNT = 0;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
  timebase_reset();
}

uint32_t timebase_cycles(void)
{
  return DWT->CYCCNT;
}
#endif /* HOST_TEST */

static uint32_t last_cycles;  /* newest raw count converted so far */
static uint64_t last_abs;     /* the same count as a 64-bit total since start */

uint64_t timebase_extend_us(uint32_t cycles)
{
  /* Signed distance to the newest count: positive = later (also across the 2^32 wrap),
   * negative = a slightly older count (stamped in an interrupt, converted after "now"). */
  int32_t  delta = (int32_t)(cycles - last_cycles);
  uint64_t abs_cycles = (uint64_t)((int64_t)last_abs + delta);

  if (delta > 0)
  {
    last_cycles = cycles;
    last_abs = abs_cycles;
  }
  return abs_cycles / TIMEBASE_CYCLES_PER_US;
}

void timebase_reset(void)
{
  last_cycles = 0;
  last_abs = 0;
}
