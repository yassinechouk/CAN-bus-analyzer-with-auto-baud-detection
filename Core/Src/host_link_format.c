/**
 * host_link_format: text lines sent to the PC. See host_link_format.h and design section 8.
 */
#include <stdio.h>
#include "host_link_format.h"

/* snprintf returns the length it wanted to write: a value >= n means the line was cut.
 * In that case report 0 and leave an empty string, never a partial line. */
static size_t finish(char *buf, size_t n, int written)
{
  if (written < 0 || (size_t)written >= n)
  {
    if (n > 0U)
    {
      buf[0] = '\0';
    }
    return 0U;
  }
  return (size_t)written;
}

static const char *lec_name(uint32_t lec)
{
  static const char *const names[8] = {"none", "stuff", "form", "ack", "bit1", "bit0", "crc", "sw"};
  return (lec < 8U) ? names[lec] : "?";
}

size_t hl_format_boot(char *buf, size_t n, const char *version, int bench_ack)
{
  return finish(buf, n, snprintf(buf, n, "B %s %s\r\n", version, bench_ack ? "BENCH_ACK" : "REAL_BUS"));
}

size_t hl_format_step(char *buf, size_t n, uint32_t rate, hl_step_t result, uint32_t ms, uint32_t detail)
{
  int written;

  switch (result)
  {
    case HL_STEP_REJECT:
      written = snprintf(buf, n, "S %lu REJECT %lu %s\r\n", (unsigned long)rate, (unsigned long)ms, lec_name(detail));
      break;
    case HL_STEP_QUIET:
      written = snprintf(buf, n, "S %lu QUIET %lu -\r\n", (unsigned long)rate, (unsigned long)ms);
      break;
    default:
      written = snprintf(buf, n, "S %lu OK %lu %lu\r\n", (unsigned long)rate, (unsigned long)ms, (unsigned long)detail);
      break;
  }
  return finish(buf, n, written);
}

size_t hl_format_lock(char *buf, size_t n, uint32_t rate, uint32_t scan_ms)
{
  return finish(buf, n, snprintf(buf, n, "L %lu %lu\r\n", (unsigned long)rate, (unsigned long)scan_ms));
}

size_t hl_format_measure(char *buf, size_t n, uint32_t bit_ns, uint32_t rate, uint32_t edges)
{
  return finish(buf, n, snprintf(buf, n, "M %lu %lu %lu\r\n", (unsigned long)bit_ns, (unsigned long)rate,
                                 (unsigned long)edges));
}

size_t hl_format_lost(char *buf, size_t n, const char *reason, uint32_t error_frames)
{
  return finish(buf, n, snprintf(buf, n, "U %s %lu\r\n", reason, (unsigned long)error_frames));
}

size_t hl_format_no_traffic(char *buf, size_t n)
{
  return finish(buf, n, snprintf(buf, n, "N\r\n"));
}

size_t hl_format_unknown_rate(char *buf, size_t n)
{
  return finish(buf, n, snprintf(buf, n, "X\r\n"));
}

/* Decimal text of a 64-bit value. Written by hand because the firmware links newlib-nano,
 * whose printf family does not support %llu. out needs 21 bytes. */
static void u64_to_dec(uint64_t v, char *out)
{
  char tmp[21];
  int i = 0;

  do
  {
    tmp[i++] = (char)('0' + (int)(v % 10U));
    v /= 10U;
  } while (v != 0U);

  for (int j = 0; j < i; j++)
  {
    out[j] = tmp[i - 1 - j];
  }
  out[i] = '\0';
}

size_t hl_format_frame(char *buf, size_t n, uint64_t t_us, const can_frame_t *f)
{
  /* Build the line in a local buffer large enough for the longest frame line
   * ("F " + 20-digit time + " " + 8-digit id + " 8 " + 16 hex digits + "\r\n" = 52 chars),
   * then copy it only if it fits in the caller's buffer. */
  char line[64];
  char time_text[21];

  u64_to_dec(t_us, time_text);
  int len = snprintf(line, sizeof(line), f->ext ? "F %s %08lX %u " : "F %s %03lX %u ",
                     time_text, (unsigned long)f->id, (unsigned)f->dlc);

  if (f->rtr)
  {
    len += snprintf(line + len, sizeof(line) - (size_t)len, "R");
  }
  else if (f->dlc == 0U)
  {
    len += snprintf(line + len, sizeof(line) - (size_t)len, "-");
  }
  else
  {
    for (uint8_t i = 0; i < f->dlc && i < 8U; i++)
    {
      len += snprintf(line + len, sizeof(line) - (size_t)len, "%02X", f->data[i]);
    }
  }
  len += snprintf(line + len, sizeof(line) - (size_t)len, "\r\n");

  return finish(buf, n, snprintf(buf, n, "%s", line));
}

size_t hl_format_health(char *buf, size_t n, const hl_health_t *h)
{
  return finish(buf, n, snprintf(buf, n, "H %lu %lu %lu %lu %u %u\r\n",
                                 (unsigned long)h->rx_total, (unsigned long)h->fifo_ovr,
                                 (unsigned long)h->ring_drop, (unsigned long)h->link_drop,
                                 (unsigned)h->rec, (unsigned)h->tec));
}
