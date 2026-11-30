/**
 * app: analyzer main loop. Reads frames, feeds autobaud, prints the host link lines.
 */
#include "main.h"
#include "app.h"
#include "autobaud.h"
#include "can_hw.h"
#include "host_link_format.h"

extern UART_HandleTypeDef huart2;

/* Blocking output at 115200 baud for now; replaced by a non-blocking link in plan Task 7. */
static void send(const char *line, size_t len)
{
  if (len > 0U)
  {
    HAL_UART_Transmit(&huart2, (const uint8_t *)line, (uint16_t)len, HAL_MAX_DELAY);
  }
}

/* Microseconds since boot. Millisecond resolution for now; plan Task 6 adds a cycle-counter
 * time base. */
static uint64_t now_us(void)
{
  return (uint64_t)HAL_GetTick() * 1000U;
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
  }
  send(line, len);
}

void app_init(void)
{
  char line[32];

  send(line, hl_format_boot(line, sizeof(line), APP_VERSION, APP_BENCH_ACK));
  autobaud_init(APP_BENCH_ACK ? AB_BENCH_ACK : AB_REAL_BUS, on_event, now_us());
}

void app_loop(void)
{
  can_frame_t f;
  char line[64];

  while (can_hw_read(&f))
  {
    uint64_t t = now_us();
    autobaud_on_frame(&f, t);
    /* Every valid frame is reported, also during the scan (design section 9). */
    send(line, hl_format_frame(line, sizeof(line), t, &f));
  }
  autobaud_poll(now_us());
}
