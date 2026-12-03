/**
 * fake_can_hw: simulated bus for autobaud host tests. See fake_can_hw.h.
 */
#include <string.h>
#include "fake_can_hw.h"
#include "autobaud.h"
#include "edge_capture.h"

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
static uint32_t      epoch;
static uint32_t      edge_rate;
static int           capturing;
static uint32_t      edges[EDGE_CAPTURE_MAX];
static size_t        edge_count;
static uint32_t      lcg = 1U;
static uint32_t      damage_left;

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
  epoch = 0;
  edge_rate = 0;
  damage_left = 0;
  capturing = 0;
  edge_count = 0;
}

void fake_bus_set(uint32_t rate, uint64_t period_us)
{
  bus_rate = rate;
  bus_period_us = period_us;
  next_frame_us = now_us + period_us;
  clean_left = UINT32_MAX;
  edge_rate = rate;
}

void fake_bus_damage_next(uint32_t n)
{
  damage_left = n;
}

void fake_bus_edge_rate(uint32_t rate)
{
  edge_rate = rate;
}

static uint32_t rnd(void)
{
  lcg = lcg * 1103515245U + 12345U;
  return (lcg >> 16) & 0x7FFFU;
}

/* Falling edges of one frame of about 100 bits at edge_rate, starting now. */
static void frame_edges(void)
{
  uint64_t t_bit_x16 = (uint64_t)EDGE_CAPTURE_TICK_HZ * 16U / edge_rate;
  uint64_t start = now_us * (EDGE_CAPTURE_TICK_HZ / 1000000U);
  uint32_t bit = 0;
  uint32_t at[64];
  size_t k = 0;

  at[k++] = 0U;  /* SOF */
  at[k++] = 2U;  /* 1 0 1 0 */
  bit = 4U;
  while (bit < 100U && k < 64U)
  {
    at[k++] = bit;
    bit += 2U + rnd() % 9U;  /* dominant run 1..5 + recessive run 1..5 */
  }
  for (size_t i = 0; i < k && edge_count < EDGE_CAPTURE_MAX; i++)
  {
    edges[edge_count++] = (uint32_t)(start + (at[i] * t_bit_x16) / 16U);
  }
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
  if (capturing)
  {
    if (edge_rate != 0U)
    {
      frame_edges();
    }
    return;
  }
  if (started_rate == 0U)
  {
    return;  /* controller not started: it sees nothing */
  }
  if (started_rate == bus_rate && damage_left > 0U)
  {
    damage_left--;
    if (status.rec < 255U)
    {
      status.rec++;
    }
    status.lec = CAN_LEC_FORM;
  }
  else if (started_rate == bus_rate)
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
    autobaud_on_frame(&f, epoch, now_us);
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
  epoch++;
  started_rate = bt->bitrate;
  started_mode = mode;
  memset(&status, 0, sizeof(status));  /* like the RCC reset in can_hw.c */
  return 0;
}

void can_hw_status(can_hw_status_t *st)
{
  *st = status;
}

void can_hw_stop(void)
{
  started_rate = 0;
  epoch++;
}

/* ---- edge_capture.h implementation ---- */

void edge_capture_start(void)
{
  capturing = 1;
  edge_count = 0;
}

void edge_capture_stop(void)
{
  capturing = 0;
}

size_t edge_capture_count(void)
{
  return edge_count;
}

const uint32_t *edge_capture_data(void)
{
  return edges;
}

uint32_t can_hw_epoch(void)
{
  return epoch;
}

uint32_t can_hw_fifo_overruns(void)
{
  return 0;
}
