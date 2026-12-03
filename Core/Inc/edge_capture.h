/**
 * edge_capture: timestamps the falling edges of the CAN receive line, for bitrate_meter.
 *
 * PB8 (CAN1_RX) is also TIM4_CH3: while capturing, the pin belongs to TIM4 (alternate function
 * 2) and the CAN controller must be stopped (can_hw_stop). can_hw_start gives the pin back to
 * CAN. TIM4 runs at 80 MHz; each capture is extended to 32 bits with an overflow count, so long
 * idle gaps between frames never alias into short intervals.
 * TIM4 is configured by registers here (not in the .ioc): this module owns TIM4_IRQHandler.
 */
#ifndef EDGE_CAPTURE_H
#define EDGE_CAPTURE_H

#include <stddef.h>
#include <stdint.h>

#define EDGE_CAPTURE_MAX     256U        /* capture stops by itself after this many edges */
#define EDGE_CAPTURE_TICK_HZ 80000000U   /* timestamp unit */

/* Start capturing falling edges on PB8 (the CAN controller must be stopped). */
void edge_capture_start(void);

/* Stop capturing; the timestamps stay readable until the next start. */
void edge_capture_stop(void);

/* Edges captured so far, and their timestamps (increasing, in EDGE_CAPTURE_TICK_HZ ticks). */
size_t edge_capture_count(void);
const uint32_t *edge_capture_data(void);

#endif /* EDGE_CAPTURE_H */
