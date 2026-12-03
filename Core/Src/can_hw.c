/**
 * can_hw: bxCAN access through HAL. See can_hw.h.
 */
#include <string.h>
#include "main.h"
#include "can_hw.h"
#include "ringbuf.h"
#include "timebase.h"

/* Handle created by the CubeMX code in main.c. */
extern CAN_HandleTypeDef hcan1;

static volatile uint32_t fifo_overruns;  /* written in the RX interrupt */
static volatile uint32_t epoch;          /* written by can_hw_start, read in the RX interrupt */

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
  /* The old controller is gone (RX interrupt disabled by DeInit): frames from now on belong
   * to the new rate. */
  epoch++;

  /* bit_timing stores real quanta counts; the BTR register stores "value - 1" at a fixed
   * position, which is exactly what the HAL CAN_BS1_xTQ / CAN_BS2_xTQ / CAN_SJW_xTQ codes are. */
  hcan1.Init.Prescaler     = bt->prescaler;
  hcan1.Init.TimeSeg1      = ((uint32_t)bt->bs1_tq - 1U) << CAN_BTR_TS1_Pos;
  hcan1.Init.TimeSeg2      = ((uint32_t)bt->bs2_tq - 1U) << CAN_BTR_TS2_Pos;
  hcan1.Init.SyncJumpWidth = ((uint32_t)bt->sjw_tq - 1U) << CAN_BTR_SJW_Pos;
  hcan1.Init.Mode          = (mode == CAN_HW_SILENT) ? CAN_MODE_SILENT : CAN_MODE_NORMAL;

  /* MspInit (called by HAL_CAN_Init) enables CAN1_RX0_IRQn in the NVIC; this enables the
   * "message pending in FIFO0" source inside the bxCAN. */
  if (HAL_CAN_Init(&hcan1) != HAL_OK || filter_accept_all() != 0 || HAL_CAN_Start(&hcan1) != HAL_OK ||
      HAL_CAN_ActivateNotification(&hcan1, CAN_IT_RX_FIFO0_MSG_PENDING) != HAL_OK)
  {
    return -1;
  }
  return 0;
}

/* RX FIFO0 interrupt (called by HAL_CAN_IRQHandler from CAN1_RX0_IRQHandler). Kept short:
 * stamp, convert, queue. Formatting happens in the main loop (ARCHITECTURE.md design rule). */
void HAL_CAN_RxFifo0MsgPendingCallback(CAN_HandleTypeDef *hcan)
{
  CAN_RxHeaderTypeDef header;
  rx_item_t it;

  if (__HAL_CAN_GET_FLAG(hcan, CAN_FLAG_FOV0))
  {
    fifo_overruns++;  /* the hardware FIFO overflowed before we could empty it */
    __HAL_CAN_CLEAR_FLAG(hcan, CAN_FLAG_FOV0);
  }

  while (HAL_CAN_GetRxFifoFillLevel(hcan, CAN_RX_FIFO0) > 0U)
  {
    it.cycles = timebase_cycles();
    it.epoch  = epoch;
    memset(&it.f, 0, sizeof(it.f));
    if (HAL_CAN_GetRxMessage(hcan, CAN_RX_FIFO0, &header, it.f.data) != HAL_OK)
    {
      break;
    }
    it.f.ext = (header.IDE == CAN_ID_EXT) ? 1U : 0U;
    it.f.id  = it.f.ext ? header.ExtId : header.StdId;
    it.f.rtr = (header.RTR == CAN_RTR_REMOTE) ? 1U : 0U;
    it.f.dlc = (uint8_t)((header.DLC > 8U) ? 8U : header.DLC);
    if (it.f.rtr)
    {
      memset(it.f.data, 0, sizeof(it.f.data));  /* a remote frame carries no data on the bus */
    }
    (void)ringbuf_push(&it);  /* a full queue counts the drop itself */
  }
}

void can_hw_stop(void)
{
  (void)HAL_CAN_Stop(&hcan1);
  (void)HAL_CAN_DeInit(&hcan1);  /* MspDeInit: CAN clock off, PB8/PB9 released, RX IRQ off */
  epoch++;                       /* frames still queued belong to the stopped controller */
}

uint32_t can_hw_epoch(void)
{
  return epoch;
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
