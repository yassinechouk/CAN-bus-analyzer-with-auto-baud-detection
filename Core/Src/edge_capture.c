/**
 * edge_capture: TIM4 channel 3 input capture on PB8. See edge_capture.h.
 */
#include "main.h"
#include "edge_capture.h"

static uint32_t          ts[EDGE_CAPTURE_MAX];
static volatile uint32_t count;
static volatile uint32_t overflows;

void edge_capture_start(void)
{
  GPIO_InitTypeDef pin = {0};

  count = 0;
  overflows = 0;

  /* PB8 as TIM4_CH3 input (the CAN controller has released it) */
  __HAL_RCC_GPIOB_CLK_ENABLE();
  pin.Pin = GPIO_PIN_8;
  pin.Mode = GPIO_MODE_AF_PP;
  pin.Pull = GPIO_NOPULL;
  pin.Speed = GPIO_SPEED_FREQ_LOW;
  pin.Alternate = GPIO_AF2_TIM4;
  HAL_GPIO_Init(GPIOB, &pin);

  /* TIM4 from a clean reset: 80 MHz (no prescaler), free running over 16 bits */
  __HAL_RCC_TIM4_CLK_ENABLE();
  __HAL_RCC_TIM4_FORCE_RESET();
  __HAL_RCC_TIM4_RELEASE_RESET();
  TIM4->PSC = 0U;
  TIM4->ARR = 0xFFFFU;
  /* CC3 = input on TI3; filter 8 samples at 80 MHz (100 ns) rejects glitches */
  TIM4->CCMR2 = (1U << TIM_CCMR2_CC3S_Pos) | (3U << TIM_CCMR2_IC3F_Pos);
  /* falling edge only: the recessive-to-dominant edge CAN synchronises on */
  TIM4->CCER = TIM_CCER_CC3E | TIM_CCER_CC3P;
  TIM4->EGR = TIM_EGR_UG;  /* load PSC now */
  TIM4->SR = 0U;
  TIM4->DIER = TIM_DIER_CC3IE | TIM_DIER_UIE;
  HAL_NVIC_SetPriority(TIM4_IRQn, 0, 0);
  HAL_NVIC_EnableIRQ(TIM4_IRQn);
  TIM4->CR1 = TIM_CR1_CEN;
}

void edge_capture_stop(void)
{
  TIM4->CR1 = 0U;
  TIM4->DIER = 0U;
  HAL_NVIC_DisableIRQ(TIM4_IRQn);
  __HAL_RCC_TIM4_CLK_DISABLE();
  /* PB8 stays in TIM4 mode until can_hw_start re-initialises the CAN pins */
}

size_t edge_capture_count(void)
{
  return count;
}

const uint32_t *edge_capture_data(void)
{
  return ts;
}

/* Kept short: one capture is at most every 2 us (two bits at 1 Mbit/s). */
void TIM4_IRQHandler(void)
{
  uint32_t sr = TIM4->SR;

  if ((sr & TIM_SR_CC3IF) != 0U)
  {
    uint32_t c = TIM4->CCR3;  /* reading CCR3 clears CC3IF */
    uint32_t ov = overflows;
    if ((sr & TIM_SR_UIF) != 0U && c < 0x8000U)
    {
      ov++;  /* the counter wrapped just before this capture; the wrap is not counted yet */
    }
    if (count < EDGE_CAPTURE_MAX)
    {
      ts[count] = (ov << 16) | c;
      count = count + 1U;
    }
    if (count >= EDGE_CAPTURE_MAX)
    {
      TIM4->DIER &= ~TIM_DIER_CC3IE;  /* enough: stop interrupting the main loop */
    }
  }
  if ((sr & TIM_SR_UIF) != 0U)
  {
    TIM4->SR = ~TIM_SR_UIF;  /* rc_w0: writing 0 clears only this flag */
    overflows = overflows + 1U;
  }
  if ((sr & TIM_SR_CC3OF) != 0U)
  {
    TIM4->SR = ~TIM_SR_CC3OF;  /* an edge was missed: the estimate sees a longer interval */
  }
}
