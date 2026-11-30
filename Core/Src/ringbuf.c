/**
 * ringbuf: single-producer / single-consumer frame queue. See ringbuf.h.
 *
 * head and tail are free-running counters (they wrap at 2^32, which is a multiple of the
 * size), so "head - tail" is always the number of queued items, even after the wrap.
 */
#include "ringbuf.h"

#define MASK (RINGBUF_SIZE - 1U)

/* Compiler barrier: keeps the item copy before the index update that publishes it. On a
 * single-core Cortex-M4 the hardware keeps the order; only the compiler could reorder. */
#define BARRIER() __asm volatile("" ::: "memory")

static rx_item_t items[RINGBUF_SIZE];
static volatile uint32_t head;   /* written by the producer only */
static volatile uint32_t tail;   /* written by the consumer only */
static volatile uint32_t drops;  /* written by the producer only */

int ringbuf_push(const rx_item_t *it)
{
  uint32_t h = head;

  if (h - tail >= RINGBUF_SIZE)
  {
    drops++;
    return 0;
  }
  items[h & MASK] = *it;
  BARRIER();
  head = h + 1U;
  return 1;
}

int ringbuf_pop(rx_item_t *it)
{
  uint32_t t = tail;

  if (t == head)
  {
    return 0;
  }
  *it = items[t & MASK];
  BARRIER();
  tail = t + 1U;
  return 1;
}

uint32_t ringbuf_drops(void)
{
  return drops;
}

void ringbuf_reset(void)
{
  head = 0;
  tail = 0;
  drops = 0;
}
