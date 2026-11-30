/**
 * ringbuf: queue of received frames between the CAN RX interrupt (single producer) and the
 * main loop (single consumer). Lock-free: the producer only writes head, the consumer only
 * writes tail. Full queue: the frame is dropped and counted, never silently lost.
 * Plain C, no HAL, tested on the host.
 */
#ifndef RINGBUF_H
#define RINGBUF_H

#include <stdint.h>
#include "can_frame.h"

#define RINGBUF_SIZE 256U  /* power of two: index = counter & (size - 1) */

typedef struct
{
  uint32_t    cycles;  /* CPU cycle counter when the frame was taken from the FIFO */
  uint32_t    epoch;   /* can_hw_epoch() when the frame was received */
  can_frame_t f;
} rx_item_t;

/* Producer side (interrupt). Returns 1 if queued, 0 if the queue was full (drop counted). */
int ringbuf_push(const rx_item_t *it);

/* Consumer side (main loop). Returns 1 and fills it if an item was waiting, 0 if empty. */
int ringbuf_pop(rx_item_t *it);

/* Frames dropped because the queue was full, since boot or the last reset. */
uint32_t ringbuf_drops(void);

/* Empty the queue and clear the drop counter (start-up and tests). */
void ringbuf_reset(void);

#endif /* RINGBUF_H */
