# Auto-baud by measuring the bit time: design

Date: 2026-12-03. Status: approved by Yassine (option A, "sans fil").

## Intent

Today the analyzer tries 9 rates one after the other: 2.5 s to find 500 kbit/s, 3 s for 1 Mbit/s, and a rate outside the table (83.3 kbit/s) can never be found. Measuring the bit time on the bus (the method of Koppe, iCC 2003, already in the references) finds the rate in tens of milliseconds and works for any rate. It is the main technical contribution of the project.

## Approaches

- **A. Same pin, measure then confirm (chosen).** PB8 (CAN1_RX) is switched to TIM4_CH3 to timestamp edges, then back to CAN to confirm. No wiring change.
- B. Wire PB8 to PA0 (TIM2, 32-bit) and measure while CAN listens. Allows continuous monitoring; costs a wire. Not chosen.
- C. Keep only the scan. Rejected: it is what we want to improve.

## Method

1. **Capture.** PB8 in alternate function TIM4_CH3, TIM4 at 80 MHz, input capture on **falling edges only** (recessive to dominant, the edge CAN itself synchronises on), input filter 8 samples (100 ns) against glitches. Each capture is extended to 32 bits with an overflow count. Window: until 256 edges or 300 ms.
2. **Estimate** (pure C, host-tested). Intervals between consecutive falling edges are whole numbers of bits, at least 2 (pattern `1010`). Falling-to-falling intervals cancel the different rise and fall delays of the transceiver.
   - Ignore intervals under 120 ticks (1.5 µs, shorter than 2 bits at 1 Mbit/s).
   - `m` = smallest interval; it must be seen at least 3 times within ±6 %. First guess `T0 = m / 2`.
   - Refine: for every interval `I` with `k = round(I / T0)` in 2..10 and `|I - k T0| <= 0.15 T0`, `T = ΣI / Σk`.
   - Consistency: at least 80 % of the intervals with `k` in 2..10 must fit; otherwise the guess was wrong (for example the shortest pattern was 3 bits) and the estimate fails.
   - Rate = 80 MHz / T, accepted between 5 kbit/s and 1.05 Mbit/s.
3. **Timing.** If the rate is within 1.5 % of a table rate, use the table entry (known good). Otherwise compute one: total quanta 8..25, prescaler 1..1024, error at most 1 %, sample point nearest 87.5 % (BS1 1..16, BS2 1..8, SJW 1).
4. **Confirm.** PB8 back to CAN, silent mode, 3 clean frames as today (window 500 ms floor, 2 s after a first frame). Nothing changes in how a lock is decided, so a wrong measurement can never produce a false lock.
5. **Fall back.** Estimate failed or confirmation failed: the existing 9-rate scan runs, unchanged. After N or X, the next attempt measures again first.

New line on the host link: `M <bit_ns> <rate> <edges>` after each measurement (`M 0 0 <edges>` if it failed). `L` and `S` keep their meaning; the confirmation step prints `S <rate> OK|REJECT|QUIET ...` like a scan step.

## Modules

- `bitrate_meter.c/.h`: estimate from timestamps (pure, host-tested with simulated edge streams: all table rates, 83.3k, 33.3k, jitter, glitches, few edges, 3-bit minimum).
- `bit_timing`: `bit_timing_compute()` and `bit_timing_nearest()` (host-tested).
- `host_link_format`: `hl_format_measure()` (host-tested).
- `edge_capture.c/.h`: TIM4 and PB8 by registers, its own `TIM4_IRQHandler` (no `.ioc` change). `can_hw_stop()` releases the pin before capture; `can_hw_start()` restores it.
- `autobaud`: new measuring phase before the scan; the fake bus generates falling edges from simulated bit patterns.
- Dashboard: parses `M`, shows "measured X kbit/s in N ms"; the demo analyzer measures too.

## Changes after the first bench run (2026-12-03)

- **Shortest interval 2 to 5 bits.** On the bench in bench ACK mode the Pi repeats one unacknowledged frame; when that frame has no `1010`, the shortest interval is 3 bits and the estimate failed (50k and 83.3k). The estimator now tries 2, 3, 4, 5 bits and keeps the first hypothesis where at least 80 % (and at least 8) of the intervals fit. A wrong guess is still caught by the confirmation.
- **Confirmation retried.** Right after a rate change the lone Pi answers its unacknowledged frames with active error flags (error counter back to 0 after the restart) until it turns error-passive; a confirmation started a few ms after the change saw form errors. A failed confirmation now measures and confirms again, 3 tries in all, before the scan.

## Success criteria (bench)

Lock time per rate before and after; 83.3 kbit/s locks; a sparse or silent bus still ends in the scan or `N` as before; no false lock; host tests green.

## Non-goals

Continuous monitoring while locked (option B), CAN-FD, auto-detection of the sample point.
