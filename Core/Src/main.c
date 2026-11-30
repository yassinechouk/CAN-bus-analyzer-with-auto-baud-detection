/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <stdio.h>   /* snprintf, to build text lines */
#include <string.h>  /* strlen, to know how many bytes to send */
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
#define TX_ID         0x123U  /* standard 11-bit identifier of our test frame */
#define TX_PERIOD_MS  1000U   /* one frame per second */
#define RX_TIMEOUT_MS 100U    /* a looped-back frame arrives in microseconds; 100 ms means "lost" */
/* Test mode: CAN_MODE_LOOPBACK (B1, internal only), CAN_MODE_NORMAL (B2, real transceiver)
 * or CAN_MODE_SILENT (B3, listen only, never drives the bus).
 * Chosen here, not in the .ioc, so CubeMX regeneration cannot change it. */
#define CAN_TEST_MODE CAN_MODE_SILENT
/* Bit rate = 80 MHz / (prescaler * 16 TQ): 5 = 1 Mbit/s, 10 = 500k, 20 = 250k, 40 = 125k.
 * Only the prescaler changes between rates, as in the auto-baud table of ARCHITECTURE.md. */
#define CAN_TEST_PRESCALER 10U
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
CAN_HandleTypeDef hcan1;

UART_HandleTypeDef huart2;

/* USER CODE BEGIN PV */
static CAN_TxHeaderTypeDef tx_header;
static CAN_RxHeaderTypeDef rx_header;
static uint8_t  tx_data[8] = {0xDE, 0xAD, 0xBE, 0xEF, 0x00, 0x00, 0x00, 0x00}; /* last byte = counter */
static uint8_t  rx_data[8];
static uint32_t tx_mailbox;  /* filled by HAL: which of the 3 TX mailboxes took the frame */
static uint32_t fifo_overruns; /* frames lost because FIFO0 (3 frames deep) was full: loss must be visible */
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_CAN1_Init(void);
static void MX_USART2_UART_Init(void);
/* USER CODE BEGIN PFP */
static void uart_print(const char *text);
static void can_filter_accept_all(void);
static void can_print_status(void);
static void uart_print_frame(const char *prefix);
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_CAN1_Init();
  MX_USART2_UART_Init();
  /* USER CODE BEGIN 2 */
  /* The generated init uses Loopback. Re-init with the mode chosen in CAN_TEST_MODE;
   * DeInit/Init is the supported way to change the mode of an initialized bxCAN. */
  if (hcan1.Init.Mode != CAN_TEST_MODE || hcan1.Init.Prescaler != CAN_TEST_PRESCALER)
  {
    HAL_CAN_DeInit(&hcan1);
    hcan1.Init.Mode      = CAN_TEST_MODE;
    hcan1.Init.Prescaler = CAN_TEST_PRESCALER;
    if (HAL_CAN_Init(&hcan1) != HAL_OK)
    {
      Error_Handler();
    }
  }

  {
    /* Compute the rate from the real CAN clock (APB1) so the banner cannot lie. 16 TQ = 1 + BS1 13 + BS2 2. */
    char banner[64];
    const char *mode_name = (CAN_TEST_MODE == CAN_MODE_LOOPBACK) ? "loopback test"
                          : (CAN_TEST_MODE == CAN_MODE_SILENT)   ? "silent-mode listen test"
                                                                 : "normal-mode wiring test";
    snprintf(banner, sizeof(banner), "\r\nCAN %s, %lu kbit/s\r\n", mode_name,
             (unsigned long)(HAL_RCC_GetPCLK1Freq() / (hcan1.Init.Prescaler * 16U) / 1000U));
    uart_print(banner);
  }

  /* Filter first, then start: frames received before a filter exists would be lost. */
  can_filter_accept_all();
  if (HAL_CAN_Start(&hcan1) != HAL_OK)  /* leaves init mode, joins the bus (here: internal loop) */
  {
    Error_Handler();
  }

  /* The header never changes, only the data counter does, so fill it once. */
  tx_header.StdId              = TX_ID;
  tx_header.IDE                = CAN_ID_STD;
  tx_header.RTR                = CAN_RTR_DATA;
  tx_header.DLC                = 8;
  tx_header.TransmitGlobalTime = DISABLE;
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
    char line[96];
    uint32_t t_start = HAL_GetTick();

    if (CAN_TEST_MODE == CAN_MODE_SILENT)
    {
      /* Listen only: drain FIFO0 as fast as possible for one second, then print a summary.
       * Printing every frame is impossible: a node retransmitting without ACK sends
       * thousands of frames/s, while the UART at 115200 baud carries about 200 lines/s. */
      uint32_t rx_count = 0;

      while ((HAL_GetTick() - t_start) < TX_PERIOD_MS)
      {
        while (HAL_CAN_GetRxFifoFillLevel(&hcan1, CAN_RX_FIFO0) > 0U &&
               HAL_CAN_GetRxMessage(&hcan1, CAN_RX_FIFO0, &rx_header, rx_data) == HAL_OK)
        {
          rx_count++;
        }
        if (__HAL_CAN_GET_FLAG(&hcan1, CAN_FLAG_FOV0))
        {
          fifo_overruns++;  /* counts overrun events, not exact lost frames */
          __HAL_CAN_CLEAR_FLAG(&hcan1, CAN_FLAG_FOV0);
        }
      }

      snprintf(line, sizeof(line), "rx=%lu frames/s  fifo_overruns=%lu\r\n",
               (unsigned long)rx_count, (unsigned long)fifo_overruns);
      uart_print(line);
      if (rx_count > 0U)
      {
        uart_print_frame("  last ");  /* rx_header/rx_data still hold the last frame read */
      }
      can_print_status();
      continue;  /* silent mode never transmits, skip the TX test below */
    }

    if (HAL_CAN_AddTxMessage(&hcan1, &tx_header, tx_data, &tx_mailbox) != HAL_OK)
    {
      snprintf(line, sizeof(line), "TX error (ErrorCode=0x%08lX)\r\n", (unsigned long)hcan1.ErrorCode);
      uart_print(line);
    }
    else
    {
      /* Poll the FIFO instead of using an interrupt: simplest thing that can work for B1. */
      while (HAL_CAN_GetRxFifoFillLevel(&hcan1, CAN_RX_FIFO0) == 0U &&
             (HAL_GetTick() - t_start) < RX_TIMEOUT_MS)
      {
      }

      if (HAL_CAN_GetRxFifoFillLevel(&hcan1, CAN_RX_FIFO0) > 0U &&
          HAL_CAN_GetRxMessage(&hcan1, CAN_RX_FIFO0, &rx_header, rx_data) == HAL_OK)
      {
        uart_print_frame("");
      }
      else
      {
        uart_print("RX timeout (no frame received)\r\n");
      }
    }

    can_print_status();  /* the error counters show whether the wiring works, see can_print_status() */

    tx_data[7]++;  /* next frame carries the next counter value */

    /* Wait out the rest of the second so the period stays 1 s whatever the RX wait took. */
    while ((HAL_GetTick() - t_start) < TX_PERIOD_MS)
    {
    }
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  if (HAL_PWREx_ControlVoltageScaling(PWR_REGULATOR_VOLTAGE_SCALE1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSI;
  RCC_OscInitStruct.PLL.PLLM = 1;
  RCC_OscInitStruct.PLL.PLLN = 10;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV7;
  RCC_OscInitStruct.PLL.PLLQ = RCC_PLLQ_DIV2;
  RCC_OscInitStruct.PLL.PLLR = RCC_PLLR_DIV2;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_4) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief CAN1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_CAN1_Init(void)
{

  /* USER CODE BEGIN CAN1_Init 0 */

  /* USER CODE END CAN1_Init 0 */

  /* USER CODE BEGIN CAN1_Init 1 */

  /* USER CODE END CAN1_Init 1 */
  hcan1.Instance = CAN1;
  hcan1.Init.Prescaler = 10;
  hcan1.Init.Mode = CAN_MODE_LOOPBACK;
  hcan1.Init.SyncJumpWidth = CAN_SJW_1TQ;
  hcan1.Init.TimeSeg1 = CAN_BS1_13TQ;
  hcan1.Init.TimeSeg2 = CAN_BS2_2TQ;
  hcan1.Init.TimeTriggeredMode = DISABLE;
  hcan1.Init.AutoBusOff = DISABLE;
  hcan1.Init.AutoWakeUp = DISABLE;
  hcan1.Init.AutoRetransmission = DISABLE;
  hcan1.Init.ReceiveFifoLocked = DISABLE;
  hcan1.Init.TransmitFifoPriority = DISABLE;
  if (HAL_CAN_Init(&hcan1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN CAN1_Init 2 */

  /* USER CODE END CAN1_Init 2 */

}

/**
  * @brief USART2 Initialization Function
  * @param None
  * @retval None
  */
static void MX_USART2_UART_Init(void)
{

  /* USER CODE BEGIN USART2_Init 0 */

  /* USER CODE END USART2_Init 0 */

  /* USER CODE BEGIN USART2_Init 1 */

  /* USER CODE END USART2_Init 1 */
  huart2.Instance = USART2;
  huart2.Init.BaudRate = 115200;
  huart2.Init.WordLength = UART_WORDLENGTH_8B;
  huart2.Init.StopBits = UART_STOPBITS_1;
  huart2.Init.Parity = UART_PARITY_NONE;
  huart2.Init.Mode = UART_MODE_TX_RX;
  huart2.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart2.Init.OverSampling = UART_OVERSAMPLING_16;
  huart2.Init.OneBitSampling = UART_ONE_BIT_SAMPLE_DISABLE;
  huart2.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;
  if (HAL_UART_Init(&huart2) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART2_Init 2 */

  /* USER CODE END USART2_Init 2 */

}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */

  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOH_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(LD2_GPIO_Port, LD2_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin : B1_Pin */
  GPIO_InitStruct.Pin = B1_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_IT_FALLING;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(B1_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pin : LD2_Pin */
  GPIO_InitStruct.Pin = LD2_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(LD2_GPIO_Port, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */

/* Blocking send of a C string on USART2 (ST-LINK virtual COM port).
 * Polling is fine for now; an interrupt/ring buffer comes in a later step. */
static void uart_print(const char *text)
{
  HAL_UART_Transmit(&huart2, (const uint8_t *)text, (uint16_t)strlen(text), HAL_MAX_DELAY);
}

/* Print the frame held in rx_header/rx_data as "RX id=0x123 dlc=8 data=DE AD ...". */
static void uart_print_frame(const char *prefix)
{
  char line[96];
  int n = snprintf(line, sizeof(line), "%sRX id=0x%03lX dlc=%lu data=", prefix,
                   (unsigned long)rx_header.StdId, (unsigned long)rx_header.DLC);

  for (uint32_t i = 0; i < rx_header.DLC && i < 8U; i++)
  {
    n += snprintf(line + n, sizeof(line) - (size_t)n, "%02X ", rx_data[i]);
  }
  snprintf(line + n, sizeof(line) - (size_t)n, "\r\n");
  uart_print(line);
}

/* Print the bxCAN error state read straight from the ESR register.
 * LEC = last error code. With a lone node and a correct wiring, the expected value is "ACK":
 * our bits went out through the transceiver and came back on RX unchanged (no bit error),
 * and only the acknowledge from a second node is missing.
 * "bit0"/"bit1" mean the bus level read back differs from what we sent: check TX/RX/power wiring. */
static void can_print_status(void)
{
  static const char *const lec_text[8] = {"none", "stuff", "form", "ACK", "bit1", "bit0", "CRC", "sw"};
  uint32_t esr = hcan1.Instance->ESR;
  char line[80];

  snprintf(line, sizeof(line), "  TEC=%lu REC=%lu LEC=%s%s%s\r\n",
           (unsigned long)((esr & CAN_ESR_TEC) >> CAN_ESR_TEC_Pos),
           (unsigned long)((esr & CAN_ESR_REC) >> CAN_ESR_REC_Pos),
           lec_text[(esr & CAN_ESR_LEC) >> CAN_ESR_LEC_Pos],
           (esr & CAN_ESR_EPVF) ? " error-passive" : "",
           (esr & CAN_ESR_BOFF) ? " BUS-OFF" : "");
  uart_print(line);
}

/* Accept every frame into FIFO0. Without any filter the bxCAN drops all frames. */
static void can_filter_accept_all(void)
{
  CAN_FilterTypeDef filter = {0};

  filter.FilterBank           = 0;
  filter.FilterMode           = CAN_FILTERMODE_IDMASK;
  filter.FilterScale          = CAN_FILTERSCALE_32BIT;
  filter.FilterIdHigh         = 0x0000;
  filter.FilterIdLow          = 0x0000;
  filter.FilterMaskIdHigh     = 0x0000;  /* mask 0 = "don't care" for every bit -> accept all */
  filter.FilterMaskIdLow      = 0x0000;
  filter.FilterFIFOAssignment = CAN_RX_FIFO0;
  filter.FilterActivation     = ENABLE;
  filter.SlaveStartFilterBank = 14;      /* only one CAN here; HAL still wants a value */

  if (HAL_CAN_ConfigFilter(&hcan1, &filter) != HAL_OK)
  {
    Error_Handler();
  }
}

/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
