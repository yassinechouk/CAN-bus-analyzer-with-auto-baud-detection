/**
 * host_link: non-blocking line output over USART2. See host_link.h.
 *
 * TX ring buffer: the main loop writes (head), the UART TX-complete interrupt frees (tail).
 * The bytes between tail and head are sent with HAL_UART_Transmit_IT in contiguous chunks
 * (a chunk stops at the end of the buffer; the next chunk starts again at the beginning).
 * busy = a chunk is in flight: only the interrupt chains the next chunk while busy, only the
 * main loop starts a chunk while idle, so the two never start a transfer at the same time.
 */
#include <string.h>
#include "main.h"
#include "host_link.h"

#define MASK (HOST_LINK_TX_SIZE - 1U)
#define BARRIER() __asm volatile("" ::: "memory")

extern UART_HandleTypeDef huart2;

static uint8_t           tx[HOST_LINK_TX_SIZE];
static volatile uint32_t head;      /* written by the main loop */
static volatile uint32_t tail;      /* written by the TX-complete interrupt */
static volatile uint32_t chunk;     /* length of the chunk in flight */
static volatile uint8_t  busy;
static uint32_t          drops;

/* Start sending the contiguous bytes from tail. Caller ensures the UART is not busy. */
static void start_chunk(void)
{
  uint32_t t = tail;
  uint32_t queued = head - t;
  uint32_t to_end = HOST_LINK_TX_SIZE - (t & MASK);
  uint32_t n = (queued < to_end) ? queued : to_end;

  if (n == 0U)
  {
    busy = 0;
    return;
  }
  chunk = n;
  busy = 1;
  if (HAL_UART_Transmit_IT(&huart2, &tx[t & MASK], (uint16_t)n) != HAL_OK)
  {
    busy = 0;  /* try again at the next pump */
  }
}

void host_link_init(void)
{
  head = 0;
  tail = 0;
  chunk = 0;
  busy = 0;
  drops = 0;
}

void host_link_write(const char *line, size_t len)
{
  uint32_t h = head;
  uint32_t free_bytes = HOST_LINK_TX_SIZE - (h - tail);

  if (len == 0U)
  {
    return;
  }
  if (len > free_bytes)
  {
    drops++;  /* drop the whole line: half a line would be misread by the dashboard */
    return;
  }
  uint32_t first = HOST_LINK_TX_SIZE - (h & MASK);
  if (first > len)
  {
    first = (uint32_t)len;
  }
  memcpy(&tx[h & MASK], line, first);
  memcpy(&tx[0], line + first, len - first);
  BARRIER();
  head = h + (uint32_t)len;
}

void host_link_pump(void)
{
  if (!busy && head != tail)
  {
    start_chunk();
  }
}

uint32_t host_link_drops(void)
{
  return drops;
}

/* Called by HAL from USART2_IRQHandler when a chunk is fully sent. */
void HAL_UART_TxCpltCallback(UART_HandleTypeDef *huart)
{
  if (huart != &huart2)
  {
    return;
  }
  tail = tail + chunk;
  start_chunk();  /* chain the next chunk, or go idle */
}
