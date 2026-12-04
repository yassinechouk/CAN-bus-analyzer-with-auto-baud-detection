/**
 * app: analyzer main loop. Takes frames from the ring buffer, feeds autobaud, queues the host
 * link lines (events, frames, and one health line per second).
 */
#include "app.h"
#include "autobaud.h"
#include "can_hw.h"
#include "host_link.h"
#include "host_link_format.h"
#include "ringbuf.h"
#include "timebase.h"

#define HEALTH_PERIOD_US 1000000U  /* one H line per second */
/* Frames taken from the ring buffer per pass of the main loop. Without a limit, a flood (a lone
 * node repeating an unacknowledged frame back to back) refills the ring faster than the loop
 * empties it, and the loop never reaches the UART pump, the health line or the lock
 * supervision (MEASUREMENTS.md C13). 16 frames are about 600 bytes: one pass stays short. */
#define FRAMES_PER_PASS 16U

static uint32_t rx_total;         /* frames taken from the ring buffer since boot */
static uint64_t next_health_us;

/* Queue a line for the PC; never waits for the UART (host_link sends it by interrupt). */
static void send(const char *line, size_t len)
{
  host_link_write(line, len);
}

/* Every loss counter in one line, so a loss is always visible (design goal 3). */
static void send_health(void)
{
  can_hw_status_t st;
  hl_health_t h;
  char line[64];

  can_hw_status(&st);
  h.rx_total  = rx_total;
  h.fifo_ovr  = can_hw_fifo_overruns();
  h.ring_drop = ringbuf_drops();
  h.link_drop = host_link_drops();
  h.rec       = st.rec;
  h.tec       = st.tec;
  send(line, hl_format_health(line, sizeof(line), &h));
}

/* Microseconds since boot, from the 80 MHz cycle counter. */
static uint64_t now_us(void)
{
  return timebase_extend_us(timebase_cycles());
}

static void on_event(const autobaud_event_t *ev)
{
  char line[64];
  size_t len = 0;

  switch (ev->type)
  {
    case AB_EV_STEP:         len = hl_format_step(line, sizeof(line), ev->rate, ev->step, ev->ms, ev->detail); break;
    case AB_EV_LOCK:         len = hl_format_lock(line, sizeof(line), ev->rate, ev->ms); break;
    case AB_EV_LOST:         len = hl_format_lost(line, sizeof(line), ev->reason, ev->error_frames); break;
    case AB_EV_NO_TRAFFIC:   len = hl_format_no_traffic(line, sizeof(line)); break;
    case AB_EV_UNKNOWN_RATE: len = hl_format_unknown_rate(line, sizeof(line)); break;
    case AB_EV_MEASURE:      len = hl_format_measure(line, sizeof(line), ev->bit_ns, ev->rate, ev->detail); break;
  }
  send(line, len);
}

void app_init(void)
{
  char line[32];

  timebase_init();
  ringbuf_reset();
  host_link_init();
  send(line, hl_format_boot(line, sizeof(line), APP_VERSION, APP_BENCH_ACK));
  autobaud_init(APP_BENCH_ACK ? AB_BENCH_ACK : AB_REAL_BUS, on_event, now_us());
  next_health_us = now_us() + HEALTH_PERIOD_US;
}

void app_loop(void)
{
  rx_item_t it;
  char line[64];
  uint32_t n = 0;

  /* Frames were stamped by the RX interrupt; convert the stamp here, in the main loop.
   * At most FRAMES_PER_PASS per pass; the rest wait in the ring for the next pass. */
  while (n < FRAMES_PER_PASS && ringbuf_pop(&it))
  {
    n++;
    uint64_t t = timebase_extend_us(it.cycles);
    rx_total++;
    autobaud_on_frame(&it.f, it.epoch, t);
    /* Every valid frame is reported, also during the scan (design section 9). */
    send(line, hl_format_frame(line, sizeof(line), t, &it.f));
  }
  uint64_t t_now = now_us();
  autobaud_poll(t_now);
  if (t_now >= next_health_us)
  {
    next_health_us += HEALTH_PERIOD_US;
    send_health();
  }
  host_link_pump();
}
