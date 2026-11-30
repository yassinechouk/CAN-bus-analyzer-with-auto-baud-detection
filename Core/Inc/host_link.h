/**
 * host_link: non-blocking text output to the PC over USART2 (ST-LINK virtual COM port).
 *
 * Lines are copied into a TX ring buffer and sent by interrupt, so the main loop never waits
 * for the UART. A line that does not fit in the buffer is dropped whole and counted.
 */
#ifndef HOST_LINK_H
#define HOST_LINK_H

#include <stddef.h>
#include <stdint.h>

/* UART speed of the link, applied in main.c (USER CODE USART2_Init 2) over CubeMX's 115200.
 * Measured with tools/serial_rate_check.ps1: 2 Mbaud carries about 138 kB/s through the
 * ST-LINK bridge; 4 Mbaud is not supported by the ST-LINK (see MEASUREMENTS.md). */
#define HOST_LINK_BAUD 2000000U

#define HOST_LINK_TX_SIZE 4096U  /* power of two */

void host_link_init(void);

/* Queue one complete line. Never blocks; drops and counts the line if it does not fit. */
void host_link_write(const char *line, size_t len);

/* Start sending queued bytes if the UART is idle. Call from the main loop. */
void host_link_pump(void);

/* Lines dropped because the TX buffer was full. */
uint32_t host_link_drops(void);

#endif /* HOST_LINK_H */
