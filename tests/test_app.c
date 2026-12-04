/**
 * Unit tests for the main loop (app.c) under a frame flood.
 *
 * Found on the bench (MEASUREMENTS.md C13): on a real bus with a lone node that nobody
 * acknowledges, the node repeats its frame back to back. Frames then arrived faster than the
 * main loop formatted them, the frame loop never ended, and host_link_pump(), the health line
 * and autobaud_poll() were never reached: the UART went idle with 4 kB queued and the PC saw
 * nothing for 12 s. These tests feed one new frame into the ring for every line written, which
 * is that flood.
 *
 * Build and run from the repo root:
 *   gcc -std=c11 -Wall -Wextra -Werror -DHOST_TEST -ICore/Inc -Itests tests/test_app.c Core/Src/app.c Core/Src/ringbuf.c Core/Src/host_link_format.c Core/Src/timebase.c -o test_app
 *   ./test_app
 */
#include <string.h>
#include "app.h"
#include "autobaud.h"
#include "can_hw.h"
#include "host_link.h"
#include "ringbuf.h"
#include "timebase.h"
#include "check.h"

#define FLOOD_LIMIT 20000U  /* the fake flood stops after this many lines (the old loop ends) */

/* ---- fakes ---- */
static uint32_t cycles;          /* fake cycle counter: +1 ms at every read */
static uint32_t flood_left;      /* frames still to inject, one per written line */
static uint32_t lines, f_lines, h_lines, pumps, polls;
static uint32_t lines_at_first_pump, lines_at_first_h, lines_at_first_poll;

void timebase_init(void) {}
uint32_t timebase_cycles(void) { cycles += 80000U; return cycles; }

void autobaud_init(autobaud_mode_t m, autobaud_event_fn fn, uint64_t t) { (void)m; (void)fn; (void)t; }
void autobaud_on_frame(const can_frame_t *f, uint32_t e, uint64_t t) { (void)f; (void)e; (void)t; }
void autobaud_poll(uint64_t t)
{
  (void)t;
  if (polls++ == 0U) lines_at_first_poll = lines;
}

void can_hw_status(can_hw_status_t *st) { memset(st, 0, sizeof(*st)); }
uint32_t can_hw_fifo_overruns(void) { return 0; }

static void inject(void)
{
  rx_item_t it;
  memset(&it, 0, sizeof(it));
  it.cycles = cycles;
  it.f.id = 0x504;
  it.f.dlc = 8;
  ringbuf_push(&it);
}

void host_link_init(void) {}
void host_link_write(const char *line, size_t len)
{
  (void)len;
  lines++;
  if (line[0] == 'F') f_lines++;
  if (line[0] == 'H' && h_lines++ == 0U) lines_at_first_h = lines;
  if (flood_left > 0U)
  {
    flood_left--;
    inject();  /* a new frame arrived while this one was being formatted */
  }
}
void host_link_pump(void)
{
  if (pumps++ == 0U) lines_at_first_pump = lines;
}
uint32_t host_link_drops(void) { return 0; }

static void setup(uint32_t flood)
{
  ringbuf_reset();
  timebase_reset();
  cycles = 0;
  lines = f_lines = h_lines = pumps = polls = 0;
  lines_at_first_pump = lines_at_first_h = lines_at_first_poll = 0;
  flood_left = 0;
  app_init();       /* writes the B line */
  flood_left = flood;
  inject();         /* the first frame of the flood */
}

/* ---- tests ---- */

/* The UART goes idle whenever its queue runs empty; only the pump restarts it. */
static void test_pump_runs_during_flood(void)
{
  setup(FLOOD_LIMIT);
  for (int i = 0; i < 100 && pumps == 0U; i++) app_loop();
  CHECK(pumps > 0U, "the pump never ran");
  CHECK(lines_at_first_pump <= 64U, "first pump after %u lines: the UART sat idle meanwhile",
        (unsigned)lines_at_first_pump);
}

/* The health line and the lock supervision must keep running during a flood. */
static void test_health_and_poll_run_during_flood(void)
{
  int passes = 0;

  setup(FLOOD_LIMIT);
  while (passes < 1100 && h_lines == 0U)
  {
    app_loop();
    passes++;
  }
  CHECK(polls > 0U && lines_at_first_poll <= 64U, "first autobaud_poll after %u lines",
        (unsigned)lines_at_first_poll);
  /* the fake clock moves 1 ms per read (one read per pass): the 1 s health period is
   * about 1000 passes, while the flood is still running */
  CHECK(h_lines > 0U, "no health line in %d passes", passes);
  CHECK(flood_left > 0U, "the flood ended before the health line: the test proves nothing");
}

/* Bounding the loop must not lose frames: every queued frame is reported, in a few passes. */
static void test_every_frame_still_reported(void)
{
  setup(0);  /* no flood: 1 frame from setup + 99 more */
  for (int n = 0; n < 99; n++) inject();
  for (int i = 0; i < 20; i++) app_loop();
  CHECK(f_lines == 100U, "%u F lines for 100 frames", (unsigned)f_lines);
}

int main(void)
{
  test_pump_runs_during_flood();
  test_health_and_poll_run_during_flood();
  test_every_frame_still_reported();
  return check_report();
}
