/**
 * Unit tests for host_link_format: each line type must match design section 8 exactly,
 * because the dashboard parses these lines.
 *
 * Build and run from the repo root:
 *   gcc -std=c11 -Wall -Wextra -Werror -ICore/Inc -Itests tests/test_host_link_format.c Core/Src/host_link_format.c -o test_host_link_format
 *   ./test_host_link_format
 */
#include <string.h>
#include "host_link_format.h"
#include "check.h"

static char buf[128];

/* Check both the text and the returned length (the length is what gets sent on the UART). */
#define CHECK_LINE(call, expected)                                                         \
  do                                                                                       \
  {                                                                                        \
    memset(buf, 0, sizeof(buf));                                                           \
    size_t len_ = (call);                                                                  \
    CHECK(len_ == strlen(expected) && strcmp(buf, expected) == 0,                          \
          "got \"%s\" (len %u), expected \"%s\"", buf, (unsigned)len_, expected);          \
  } while (0)

static can_frame_t make_frame(uint32_t id, uint8_t ext, uint8_t rtr, uint8_t dlc, const uint8_t *data)
{
  can_frame_t f;
  memset(&f, 0, sizeof(f));
  f.id = id;
  f.ext = ext;
  f.rtr = rtr;
  f.dlc = dlc;
  if (data != NULL)
  {
    memcpy(f.data, data, dlc);
  }
  return f;
}

static void test_boot(void)
{
  CHECK_LINE(hl_format_boot(buf, sizeof(buf), "1.0", 1), "B 1.0 BENCH_ACK\r\n");
  CHECK_LINE(hl_format_boot(buf, sizeof(buf), "1.0", 0), "B 1.0 REAL_BUS\r\n");
}

static void test_step(void)
{
  CHECK_LINE(hl_format_step(buf, sizeof(buf), 250000, HL_STEP_REJECT, 3, CAN_LEC_FORM), "S 250000 REJECT 3 form\r\n");
  CHECK_LINE(hl_format_step(buf, sizeof(buf), 125000, HL_STEP_REJECT, 1, CAN_LEC_STUFF), "S 125000 REJECT 1 stuff\r\n");
  CHECK_LINE(hl_format_step(buf, sizeof(buf), 1000000, HL_STEP_REJECT, 0, CAN_LEC_CRC), "S 1000000 REJECT 0 crc\r\n");
  CHECK_LINE(hl_format_step(buf, sizeof(buf), 10000, HL_STEP_QUIET, 68, 0), "S 10000 QUIET 68 -\r\n");
  CHECK_LINE(hl_format_step(buf, sizeof(buf), 500000, HL_STEP_OK, 12, 3), "S 500000 OK 12 3\r\n");
}

static void test_lock_lost(void)
{
  CHECK_LINE(hl_format_lock(buf, sizeof(buf), 500000, 812), "L 500000 812\r\n");
  CHECK_LINE(hl_format_lost(buf, sizeof(buf), "errors", 2), "U errors 2\r\n");
  CHECK_LINE(hl_format_lost(buf, sizeof(buf), "silence", 0), "U silence 0\r\n");
  CHECK_LINE(hl_format_measure(buf, sizeof(buf), 2000, 500000, 256), "M 2000 500000 256\r\n");
  CHECK_LINE(hl_format_measure(buf, sizeof(buf), 12000, 83333, 140), "M 12000 83333 140\r\n");
  CHECK_LINE(hl_format_measure(buf, sizeof(buf), 0, 0, 5), "M 0 0 5\r\n");
  CHECK_LINE(hl_format_no_traffic(buf, sizeof(buf)), "N\r\n");
  CHECK_LINE(hl_format_unknown_rate(buf, sizeof(buf)), "X\r\n");
}

static void test_frame_std(void)
{
  const uint8_t data[8] = {0x1F, 0x40, 0x00, 0x3C, 0x00, 0x00, 0x00, 0x00};
  can_frame_t f = make_frame(0x0C0, 0, 0, 8, data);

  CHECK_LINE(hl_format_frame(buf, sizeof(buf), 12345678ULL, &f), "F 12345678 0C0 8 1F40003C00000000\r\n");
}

static void test_frame_ext_and_rtr(void)
{
  const uint8_t data[1] = {0x11};
  can_frame_t ext = make_frame(0x18DAF110, 1, 0, 1, data);
  can_frame_t rtr = make_frame(0x123, 0, 1, 0, NULL);

  CHECK_LINE(hl_format_frame(buf, sizeof(buf), 5ULL, &ext), "F 5 18DAF110 1 11\r\n");
  CHECK_LINE(hl_format_frame(buf, sizeof(buf), 5ULL, &rtr), "F 5 123 0 R\r\n");
}

static void test_frame_empty_data(void)
{
  can_frame_t f = make_frame(0x7FF, 0, 0, 0, NULL);

  CHECK_LINE(hl_format_frame(buf, sizeof(buf), 0ULL, &f), "F 0 7FF 0 -\r\n");
}

static void test_frame_large_time(void)
{
  can_frame_t f = make_frame(0x001, 0, 0, 0, NULL);

  /* More than 2^32 us (71 minutes): the 64-bit time must not be cut. */
  CHECK_LINE(hl_format_frame(buf, sizeof(buf), 5000000000ULL, &f), "F 5000000000 001 0 -\r\n");
}

static void test_health(void)
{
  hl_health_t h = {7458, 1, 2, 3, 4, 5};

  CHECK_LINE(hl_format_health(buf, sizeof(buf), &h), "H 7458 1 2 3 4 5\r\n");
}

static void test_too_small(void)
{
  const uint8_t data[8] = {0};
  can_frame_t f = make_frame(0x0C0, 0, 0, 8, data);

  CHECK(hl_format_frame(buf, 10, 12345678ULL, &f) == 0, "a frame line does not fit in 10 bytes");
  CHECK(hl_format_no_traffic(buf, 3) == 0, "\"N\\r\\n\" needs 4 bytes with the terminating zero");
  CHECK(hl_format_no_traffic(buf, 4) == 3, "\"N\\r\\n\" fits in 4 bytes");
}

int main(void)
{
  test_boot();
  test_step();
  test_lock_lost();
  test_frame_std();
  test_frame_ext_and_rtr();
  test_frame_empty_data();
  test_frame_large_time();
  test_health();
  test_too_small();
  return check_report();
}
