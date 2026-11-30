/**
 * app: the analyzer application. main.c calls app_init() once and app_loop() forever.
 */
#ifndef APP_H
#define APP_H

/* Build option (design section 5):
 * 0 = REAL_BUS: always silent, never drives the bus (default, for a real network).
 * 1 = BENCH_ACK: acknowledges once locked, for a bench where the only other node is the Pi.
 *     Set it to 1 for the Pi bench; keep 0 in the repository so a board flashed for a real bus
 *     can never drive it by accident (design section 4). */
#define APP_BENCH_ACK 0

#define APP_VERSION "1.0"

void app_init(void);
void app_loop(void);

#endif /* APP_H */
