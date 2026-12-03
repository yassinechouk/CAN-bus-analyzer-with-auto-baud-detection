# Bit-rate measurement Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Find the bus rate by measuring the bit time on PB8 (TIM4_CH3), confirm in silent mode, fall back to the scan.

**Architecture:** Pure estimator and timing calculator (host-tested), a register-level TIM4 edge capture driver, a measuring phase in autobaud before the existing scan, an `M` line to the dashboard.

**Tech Stack:** C (HAL + CMSIS registers on STM32L476 at 80 MHz), gcc host tests on the Pi, Python dashboard.

**Spec:** docs/superpowers/specs/2026-12-03-bitrate-measurement-design.md

## Global Constraints

- Generated files: only inside USER CODE blocks; no `.ioc` change (TIM4 configured by registers).
- Timestamps in 80 MHz ticks (`BIT_TIMING_CAN_CLOCK_HZ`).
- Lock decision unchanged: 3 clean frames in silent mode.
- Repo default stays `APP_BENCH_ACK 0`. Commits only after asking Yassine.

## Review Focus

- Long idle gaps between frames must not alias into short intervals (32-bit extended timestamps) — `test_idle_gaps_ignored`.
- A bus whose shortest pattern is 3 bits must fail the estimate, not lock at 2/3 of the rate — `test_three_bit_minimum_fails`.
- Glitches shorter than a bit must not set the minimum — `test_glitches_ignored`.
- No traffic during the window: measurement fails fast and the scan / N behaviour is unchanged — `test_no_edges_falls_back_to_scan`.
- Measured rate not confirmed (errors): fall back to the scan, never lock — `test_wrong_measure_falls_back`.

---

### Task 1: bitrate_meter
Files: `Core/Inc/bitrate_meter.h`, `Core/Src/bitrate_meter.c`, `tests/test_bitrate_meter.c`.
Produces: `typedef struct { uint32_t bit_ticks_x16; uint32_t rate; uint16_t edges; uint16_t fitted; } bm_result_t;` and `int bm_estimate(const uint32_t *ts, size_t n, uint32_t tick_hz, bm_result_t *out)` returning `BM_OK 0`, `BM_TOO_FEW -1` (< 16 edges), `BM_NO_MINIMUM -2`, `BM_INCONSISTENT -3`, `BM_OUT_OF_RANGE -4`.
Tests: every table rate and 83333, 33333 within 0.5 %; ±20 ns jitter; glitches; idle gaps; 3-bit minimum fails; too few edges.

### Task 2: bit_timing compute / nearest
`int bit_timing_compute(uint32_t clock_hz, uint32_t rate, bit_timing_t *out)` (0 if error <= 1 %), `const bit_timing_t *bit_timing_nearest(uint32_t rate, uint32_t tol_permille)`.
Tests: 83333 -> 60 x 16 exact; 33333 valid; table rates reproduce table entries' actual rate; 499000 -> nearest 500k at 15 permille; 600000 -> none.

### Task 3: `M` line
`size_t hl_format_measure(char *buf, size_t n, uint32_t bit_ns, uint32_t rate, uint32_t edges)`; tests for success and `M 0 0 5`.

### Task 4: edge_capture driver + can_hw_stop
`int edge_capture_start(void)`, `void edge_capture_stop(void)`, `size_t edge_capture_count(void)`, `const uint32_t *edge_capture_data(void)`, `void can_hw_stop(void)`. Bench: Pi at 500k, print the estimate.

### Task 5: autobaud measuring phase
Before each scan cycle: capture 256 edges / 300 ms, estimate, `AB_EV_MEASURE` event, confirm candidate (silent), lock or fall back. Fake bus generates edges. Tests: Review Focus items + `test_measure_locks_fast` (< 400 ms at 500k) + `test_measure_locks_83k`.

### Task 6: dashboard + demo + bench validation
Parse `M` (test), show the measurement, demo measures; bench: lock time per rate before/after, 83.3k; MEASUREMENTS, README, ask before commit.
