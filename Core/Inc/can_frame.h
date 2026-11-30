/**
 * can_frame: one classic CAN frame as the analyzer sees it. Plain C, no HAL, shared by the
 * firmware and the host tests.
 */
#ifndef CAN_FRAME_H
#define CAN_FRAME_H

#include <stdint.h>

typedef struct
{
  uint32_t id;       /* 11-bit (standard) or 29-bit (extended) identifier */
  uint8_t  ext;      /* 1 = extended identifier */
  uint8_t  rtr;      /* 1 = remote frame (no data bytes on the bus) */
  uint8_t  dlc;      /* data length code, 0..8 */
  uint8_t  data[8];  /* only the first dlc bytes are meaningful, all zero for a remote frame */
} can_frame_t;

#endif /* CAN_FRAME_H */
