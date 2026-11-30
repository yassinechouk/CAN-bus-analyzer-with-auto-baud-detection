/**
 * fake_can_hw: simulated bus for autobaud host tests. See fake_can_hw.h.
 */
#include <string.h>
#include "fake_can_hw.h"
#include "autobaud.h"

#define TICK_US 100U

static uint64_t      now_us;
static uint32_t      bus_rate;
static uint64_t      bus_period_us;
static uint64_t      next_frame_us;
static uint32_t      clean_left;
static uint32_t      started_rate;  /* 0 = never started */
static can_hw_mode_t started_mode;
static can_hw_status_t status;
static uint32_t      frame_counter;

void fake_reset(void)
{
  now_us = 0;
  bus_rate = 0;
  bus_period_us = 0;
  next_frame_us = 0;
  clean_left = UINT32_MAX;
  started_rate = 0;
  started_mode = CAN_HW_SILENT;
  memset(&status, 0, sizeof(status));
  frame_counter = 0;
}

void fake_bus_set(uint32_t rate, uint64_t period_us)
{
  bus_rate = rate;
  bus_period_us = period_us;
  next_frame_us = now_us + period_us;
  clean_left = UINT32_MAX;
}

void fake_bus_limit_clean(uint32_t frames)
{
  clean_left = frames;
}

uint64_t fake_now(void)
{
  return now_us;
}

can_hw_mode_t fake_last_mode(void)
{
  return started_mode;
}

uint32_t fake_last_rate(void)
{
  return started_rate;
}

/* One frame time on the bus. */
static void bus_frame(void)
{
  if (started_rate == 0U)
  {
    return;  /* controller not started: it sees nothing */
  }
  if (started_rate == bus_rate)
  {
    if (clean_left == 0U)
    {
      return;
    }
    if (clean_left != UINT32_MAX)
    {
      clean_left--;
    }
    can_frame_t f;
    memset(&f, 0, sizeof(f));
    f.id = 0x100;
    f.dlc = 1;
    f.data[0] = (uint8_t)frame_counter++;
    autobaud_on_frame(&f, now_us);
  }
  else
  {
    if (status.rec < 255U)
    {
      status.rec++;
    }
    status.lec = CAN_LEC_FORM;
  }
}

void fake_bus_run_until(uint64_t to_us)
{
  while (now_us < to_us)
  {
    now_us += TICK_US;
    if (bus_rate != 0U && bus_period_us != 0U && now_us >= next_frame_us)
    {
      next_frame_us += bus_period_us;
      bus_frame();
    }
    autobaud_poll(now_us);
  }
}

/* ---- can_hw.h implementation ---- */

int can_hw_start(const bit_timing_t *bt, can_hw_mode_t mode)
{
  if (bt == NULL)
  {
    return -1;
  }
  started_rate = bt->bitrate;
  started_mode = mode;
  memset(&status, 0, sizeof(status));  /* like the RCC reset in can_hw.c */
  return 0;
}

int can_hw_read(can_frame_t *f)
{
  (void)f;
  return 0;  /* frames are pushed with autobaud_on_frame() by bus_frame() */
}

void can_hw_status(can_hw_status_t *st)
{
  *st = status;
}

uint32_t can_hw_fifo_overruns(void)
{
  return 0;
}
