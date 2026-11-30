/**
 * can_hw: bxCAN access through HAL. See can_hw.h.
 */
#include <string.h>
#include "main.h"
#include "can_hw.h"

/* Handle created by the CubeMX code in main.c. */
extern CAN_HandleTypeDef hcan1;

static uint32_t fifo_overruns;

/* Accept every frame into FIFO0. Without any active filter the bxCAN drops all frames. */
static int filter_accept_all(void)
{
  CAN_FilterTypeDef filter = {0};

  filter.FilterBank           = 0;
  filter.FilterMode           = CAN_FILTERMODE_IDMASK;
  filter.FilterScale          = CAN_FILTERSCALE_32BIT;
  filter.FilterMaskIdHigh     = 0x0000;  /* mask 0 = "don't care" for every bit */
  filter.FilterMaskIdLow      = 0x0000;
  filter.FilterFIFOAssignment = CAN_RX_FIFO0;
  filter.FilterActivation     = ENABLE;
  filter.SlaveStartFilterBank = 14;      /* single CAN on this chip; HAL still wants a value */

  return (HAL_CAN_ConfigFilter(&hcan1, &filter) == HAL_OK) ? 0 : -1;
}

int can_hw_start(const bit_timing_t *bt, can_hw_mode_t mode)
{
  if (bt == NULL)
  {
    return -1;
  }

  (void)HAL_CAN_Stop(&hcan1);  /* fails harmlessly if not started yet */
  (void)HAL_CAN_DeInit(&hcan1);

  /* HAL init does not clear the error counters (measured: REC stayed at 255 after a restart).
   * A reset of the CAN block through RCC puts every bxCAN register, REC and TEC included,
   * back to its reset value, so each candidate rate is judged from a clean state. */
  __HAL_RCC_CAN1_FORCE_RESET();
  __HAL_RCC_CAN1_RELEASE_RESET();

  /* bit_timing stores real quanta counts; the BTR register stores "value - 1" at a fixed
   * position, which is exactly what the HAL CAN_BS1_xTQ / CAN_BS2_xTQ / CAN_SJW_xTQ codes are. */
  hcan1.Init.Prescaler     = bt->prescaler;
  hcan1.Init.TimeSeg1      = ((uint32_t)bt->bs1_tq - 1U) << CAN_BTR_TS1_Pos;
  hcan1.Init.TimeSeg2      = ((uint32_t)bt->bs2_tq - 1U) << CAN_BTR_TS2_Pos;
  hcan1.Init.SyncJumpWidth = ((uint32_t)bt->sjw_tq - 1U) << CAN_BTR_SJW_Pos;
  hcan1.Init.Mode          = (mode == CAN_HW_SILENT) ? CAN_MODE_SILENT : CAN_MODE_NORMAL;

  if (HAL_CAN_Init(&hcan1) != HAL_OK || filter_accept_all() != 0 || HAL_CAN_Start(&hcan1) != HAL_OK)
  {
    return -1;
  }
  return 0;
}

int can_hw_read(can_frame_t *f)
{
  CAN_RxHeaderTypeDef header;

  /* Check the overrun flag on every read so that no overrun event goes uncounted. */
  if (__HAL_CAN_GET_FLAG(&hcan1, CAN_FLAG_FOV0))
  {
    fifo_overruns++;
    __HAL_CAN_CLEAR_FLAG(&hcan1, CAN_FLAG_FOV0);
  }

  if (HAL_CAN_GetRxFifoFillLevel(&hcan1, CAN_RX_FIFO0) == 0U)
  {
    return 0;
  }

  memset(f, 0, sizeof(*f));
  if (HAL_CAN_GetRxMessage(&hcan1, CAN_RX_FIFO0, &header, f->data) != HAL_OK)
  {
    return 0;
  }

  f->ext = (header.IDE == CAN_ID_EXT) ? 1U : 0U;
  f->id  = f->ext ? header.ExtId : header.StdId;
  f->rtr = (header.RTR == CAN_RTR_REMOTE) ? 1U : 0U;
  f->dlc = (uint8_t)((header.DLC > 8U) ? 8U : header.DLC);
  if (f->rtr)
  {
    memset(f->data, 0, sizeof(f->data));  /* a remote frame carries no data on the bus */
  }
  return 1;
}

void can_hw_status(can_hw_status_t *st)
{
  uint32_t esr = hcan1.Instance->ESR;

  st->rec           = (uint8_t)((esr & CAN_ESR_REC) >> CAN_ESR_REC_Pos);
  st->tec           = (uint8_t)((esr & CAN_ESR_TEC) >> CAN_ESR_TEC_Pos);
  st->lec           = (can_lec_t)((esr & CAN_ESR_LEC) >> CAN_ESR_LEC_Pos);
  st->error_passive = (esr & CAN_ESR_EPVF) ? 1U : 0U;
  st->bus_off       = (esr & CAN_ESR_BOFF) ? 1U : 0U;
}

uint32_t can_hw_fifo_overruns(void)
{
  return fifo_overruns;
}
