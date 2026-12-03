/**
 * can_hw: the only module that talks to the bxCAN through HAL.
 *
 * This header stays free of HAL types so that host tests can link a fake implementation
 * (tests/fake_can_hw.c) instead of can_hw.c.
 */
#ifndef CAN_HW_H
#define CAN_HW_H

#include <stdint.h>
#include "bit_timing.h"
#include "can_frame.h"

typedef enum
{
  CAN_HW_SILENT,  /* listen only: never drives the bus, no ACK, no error flag */
  CAN_HW_NORMAL   /* acknowledges correct frames and signals errors (used only by bench ACK) */
} can_hw_mode_t;

/* Last error code, same order as the LEC field of the bxCAN ESR register. */
typedef enum
{
  CAN_LEC_NONE,
  CAN_LEC_STUFF,
  CAN_LEC_FORM,
  CAN_LEC_ACK,
  CAN_LEC_BIT1,   /* sent recessive, read dominant */
  CAN_LEC_BIT0,   /* sent dominant, read recessive */
  CAN_LEC_CRC,
  CAN_LEC_SW      /* "set by software": no new error since it was written */
} can_lec_t;

typedef struct
{
  uint8_t   rec;            /* receive error counter */
  uint8_t   tec;            /* transmit error counter */
  can_lec_t lec;            /* last error code */
  uint8_t   error_passive;  /* 1 = error passive (a counter above 127) */
  uint8_t   bus_off;        /* 1 = bus off */
} can_hw_status_t;

/* (Re)start the controller at the rate of bt, in the given mode, with an accept-all filter.
 * Always a full re-initialization, so the error counters start again from 0.
 * Returns 0 on success, -1 on failure (bt NULL or HAL error). */
int can_hw_start(const bit_timing_t *bt, can_hw_mode_t mode);

/* Number of the current controller start, incremented by every can_hw_start(). The RX
 * interrupt stores it with each frame, so a frame queued before a restart (previous rate)
 * can be told apart from one received at the current rate. */
uint32_t can_hw_epoch(void);

/* Stop the controller and release its pins (PB8 can then be used by edge_capture).
 * can_hw_start() brings everything back. */
void can_hw_stop(void);

/* Received frames are not read here: the RX FIFO0 interrupt takes every frame, stamps it
 * with the cycle counter and pushes it into ringbuf (see ringbuf.h); the main loop pops them.
 * Reading the FIFO elsewhere would compete with the interrupt. */

/* Current error state. */
void can_hw_status(can_hw_status_t *st);

/* Number of FIFO0 overrun events since boot (a frame arrived while the 3-deep FIFO was full). */
uint32_t can_hw_fifo_overruns(void);

#endif /* CAN_HW_H */
