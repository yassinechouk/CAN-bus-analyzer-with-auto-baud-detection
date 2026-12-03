/**
 * host_link_format: the text lines the analyzer sends to the PC (design section 8).
 *
 * One event or frame per line, ASCII, fields separated by one space, ending with "\r\n".
 * Every function writes one complete line into buf and returns its length, or returns 0 and
 * writes nothing usable if n is too small: a cut line would be misread by the dashboard.
 * Plain C, no HAL, tested on the host.
 */
#ifndef HOST_LINK_FORMAT_H
#define HOST_LINK_FORMAT_H

#include <stddef.h>
#include <stdint.h>
#include "can_frame.h"
#include "can_hw.h"

typedef enum
{
  HL_STEP_REJECT,  /* errors at this rate */
  HL_STEP_QUIET,   /* no frame and no error during the window */
  HL_STEP_OK       /* clean frames, no error */
} hl_step_t;

typedef struct
{
  uint32_t rx_total;   /* frames received since boot */
  uint32_t fifo_ovr;   /* FIFO0 overrun events */
  uint32_t ring_drop;  /* frames dropped because the ring buffer was full */
  uint32_t link_drop;  /* lines dropped because the UART buffer was full */
  uint8_t  rec;
  uint8_t  tec;
} hl_health_t;

/* "B <version> REAL_BUS|BENCH_ACK" */
size_t hl_format_boot(char *buf, size_t n, const char *version, int bench_ack);

/* "S <rate> REJECT|QUIET|OK <ms> <detail>": detail is the error name for REJECT (detail is a
 * can_lec_t), "-" for QUIET, the number of clean frames for OK. */
size_t hl_format_step(char *buf, size_t n, uint32_t rate, hl_step_t result, uint32_t ms, uint32_t detail);

/* "L <rate> <scan_ms>" */
size_t hl_format_lock(char *buf, size_t n, uint32_t rate, uint32_t scan_ms);

/* "M <bit_ns> <rate> <edges>": result of a bit-time measurement ("M 0 0 <edges>" if it failed) */
size_t hl_format_measure(char *buf, size_t n, uint32_t bit_ns, uint32_t rate, uint32_t edges);

/* "U <reason> <error_frames>" */
size_t hl_format_lost(char *buf, size_t n, const char *reason, uint32_t error_frames);

/* "N" and "X" */
size_t hl_format_no_traffic(char *buf, size_t n);
size_t hl_format_unknown_rate(char *buf, size_t n);

/* "F <time_us> <id> <dlc> <data>": id with 3 hex digits (standard) or 8 (extended); data as
 * contiguous hex bytes, "R" for a remote frame, "-" for a data frame with dlc 0. */
size_t hl_format_frame(char *buf, size_t n, uint64_t t_us, const can_frame_t *f);

/* "H <rx_total> <fifo_ovr> <ring_drop> <link_drop> <rec> <tec>" */
size_t hl_format_health(char *buf, size_t n, const hl_health_t *h);

#endif /* HOST_LINK_FORMAT_H */
