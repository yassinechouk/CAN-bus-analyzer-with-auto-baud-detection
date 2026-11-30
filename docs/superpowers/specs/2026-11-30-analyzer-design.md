# Design: project A, the CAN analyzer firmware (STM32L476RG)

Date: 2026-11-30. Status: draft for approval.

## 1. Intent

Yassine (INSAT RT4 student, moving toward embedded hardware) builds a standalone CAN bus analyzer with automatic bit-rate detection. It is a learning project: every part is built step by step together, explained, tested, and recorded in `docs/MEASUREMENTS.md`.

The bench has no hardware beyond what exists now: a NUCLEO-L476RG with one SN65HVD230 transceiver, and a Raspberry Pi 5 with one Waveshare RS485 CAN HAT (one MCP2515 channel). Later projects build on this one:

- **Project B**: the Pi simulates a whole network of ECUs that react to each other (engine, gearbox, ABS, body, cluster), with sleep/wake, fault injection and variable load.
- **Project C**: a dashboard, for Yassine only, showing side by side what is really on the bus (from the Pi) and what the analyzer captured, the live scan of candidate rates, health counters, a check against the truth, and buttons to change the network bit rate.

Project A is the analyzer firmware. Its output must be rich enough for project C: not only frames, but every step of the auto-baud scan, lock and loss of lock.

## 2. Goals

1. Find the bit rate of a classic CAN bus by itself, among the 9 rates of `bit_timing` (10 kbit/s to 1 Mbit/s), without disturbing a real bus.
2. When the rate changes while running, notice it, scan again and lock on the new rate.
3. Capture every frame with a timestamp, and count every loss (FIFO overrun, ring buffer full, host link too slow) so that loss is visible, never silent.
4. Report scan steps, lock, loss of lock, frames and health to the PC as text lines readable in PuTTY and easy to parse by the dashboard.
5. Work on the bench where the only other node is the Pi (see section 5, bench ACK mode).

## 3. Non-goals (version 1)

- Transmitting application frames. The analyzer never sends a data frame.
- CAN-FD (planned later on an STM32G4).
- Rates outside the table (33.3, 83.3 kbit/s...). They must be reported as unknown, not guessed.
- A lossless host link at full load at 1 Mbit/s over the ST-LINK UART. At high load the loss counters show the limit; USB CDC is the planned fix, later.
- Decoding signals (RPM, speed). That belongs to the dashboard (project C).

## 4. Anti-goals

- In the default mode, the analyzer must never drive the bus: no ACK, no error frame.
- Locking on a wrong rate and reporting it as found. A doubtful case must stay "scanning" or "unknown".
- Losing frames without counting them.
- Editing generated CubeMX code outside `USER CODE` blocks, or the `.ioc` file, without asking Yassine first.

## 5. The ACK problem on the bench, and the chosen approach

All simulated ECUs share the Pi's single MCP2515, and a CAN node never acknowledges its own frames. With the analyzer silent, nobody acknowledges: the Pi retransmits its first pending frame forever (measured in B3: about 3700 copies per second) and the simulated network freezes. The Linux `mcp251x` driver does not support one-shot mode (tested).

Approaches considered:

| Approach | Trade-off | Decision |
|---|---|---|
| Second CAN interface on the Pi (USB-CAN or 2-channel HAT) to provide ACKs | Analyzer stays 100 % passive; needs new hardware | Rejected: Yassine does not want new hardware |
| Analyzer acknowledges after lock ("bench ACK" mode) | No hardware; a few frames are destroyed each time the bus rate changes | **Chosen**, as a build option, off on a real bus |
| Pure silent, change nothing | Simple; simulated network frozen on one frame | Rejected |
| Patch the kernel driver for one-shot | No disturbance; big detour, no internet on the Pi | Rejected for now |

Two modes, selected at build time (`#define` in one place):

- **REAL_BUS (default)**: always silent mode. Never drives the bus.
- **BENCH_ACK**: scan in silent mode. Once locked, re-initialize in normal mode at the locked rate: the bxCAN then acknowledges the frames it receives correctly. It still never transmits a frame. At the first error while in normal mode, re-initialize in silent mode immediately and scan again. Between the rate change and that switch, the hardware sends a few error frames; the number is reported (section 8, `U` line) and documented as the accepted cost (Yassine agreed on 2026-11-30).

Bootstrap on the bench: during the scan nobody acknowledges, so the Pi repeats its first frame; that repetition is enough to lock (B3 showed clean frames at the right rate). After the lock, BENCH_ACK acknowledges and the whole simulated network flows.

## 6. Constraints

- Hardware: NUCLEO-L476RG, CAN1 on PB8 (RX) / PB9 (TX), SN65HVD230 at 3.3 V; CAN clock 80 MHz (APB1); USART2 to the ST-LINK virtual COM port (COM10 on the PC).
- CubeMX rules: user code only inside `USER CODE BEGIN/END` blocks of generated files; new modules are new files in `Core/Src` and `Core/Inc` (compiled by CubeIDE, which compiles only `Core/` and `Drivers/`). The `.ioc` file is changed only with Yassine's approval; changes needed by this design are listed in section 10.
- Build and flash: STM32CubeIDE's generated makefile in `Debug/` and STM32CubeProgrammer CLI, or CubeIDE itself. No new build system.
- Host tests: plain C files in `tests/`, built with gcc on the Pi 5 (no PC compiler installed), like `tests/test_bit_timing.c`.
- Learning: each module is built in small steps (understand, design together, code, test, record), with Yassine's approval before each change and before each commit.
- Git: commits as yassinechouk, no AI attribution lines.

## 7. Architecture

Layers, each talking only to the one below (as in `docs/ARCHITECTURE.md`):

| Module | Files | Role | Testable on host |
|---|---|---|---|
| `bit_timing` | done (C1) | table of 9 rates, checks | yes, done |
| `can_hw` | `can_hw.c/.h` | only module using HAL for CAN: init at a table index in a mode (silent / normal), start, accept-all filter, read one frame without blocking, read status (REC, TEC, LEC, bus-off, error-passive), RX interrupt enable | no (a fake replaces it in host tests) |
| `timebase` | `timebase.c/.h` | microsecond timestamps from the DWT cycle counter (80 MHz), extended to 64 bits in software across the 53 s wrap; no `.ioc` change needed | partly |
| `ringbuf` | `ringbuf.c/.h` | single-producer (RX interrupt) / single-consumer (main loop) queue of timestamped frames, power-of-two size (256 frames to start), drop counter when full | yes |
| `autobaud` | `autobaud.c/.h` | state machine of section 9; calls only `can_hw` and `bit_timing`; emits events | yes, with `tests/fake_can_hw.c` linked instead of `can_hw.c` |
| `host_link` | `host_link.c/.h` | formats events and frames as text lines (section 8) into a TX buffer and sends them over USART2 without blocking the main loop; counts lines dropped when the buffer is full | formatting yes; UART no |
| `stats` | inside `app` at first | frames/s, totals, drops, error counters, emitted once per second | yes |
| `app` | `app.c/.h` | `app_init()` and `app_loop()`, called from the `USER CODE` blocks of `main.c` | no |

The existing test code in `main.c` (loopback / normal / silent tests, `CAN_TEST_MODE`) is replaced by calls to `app`. The B1 to B3 tests stay available in git history.

Host-test seam: `autobaud.c` includes `can_hw.h`; on the target it links with `can_hw.c`, in host tests with `tests/fake_can_hw.c`, which simulates a bus at a chosen rate (frames when the candidate matches, errors when it does not, silence for an empty bus, errors on every candidate for an unknown rate).

## 8. Host link protocol (STM32 to PC), text lines

One event or frame per line, ASCII, fields separated by one space, ending with `\r\n`. The dashboard ignores lines it does not know (forward compatibility). Times are microseconds since boot unless stated.

| Line | Meaning | Example |
|---|---|---|
| `B <version> <mode>` | boot banner, mode REAL_BUS or BENCH_ACK | `B 1.0 BENCH_ACK` |
| `S <rate> <result> <ms> <detail>` | one scan step: result REJECT (errors), QUIET (no traffic in the window) or OK (frames, no error); detail = last error code or frame count | `S 250000 REJECT 3 form` |
| `L <rate> <scan_ms>` | locked on rate, total scan time | `L 500000 812` |
| `U <reason> <error_frames>` | lock lost (reason: errors or silence); in BENCH_ACK, error frames sent before going back to silent (best estimate from the transmit error counter) | `U errors 2` |
| `N` | full scan cycle with no traffic on any rate | `N` |
| `X` | full scan cycle with errors but no rate accepted: rate not in the table | `X` |
| `F <time_us> <id> <dlc> <data>` | captured frame; id 3 hex digits for standard, 8 for extended; `R` instead of data for a remote frame | `F 12345678 0C0 8 1F40003C00000000` |
| `H <rx_total> <fifo_ovr> <ring_drop> <link_drop> <rec> <tec>` | health, once per second | `H 7458 0 0 0 0 0` |

UART speed: raised from 115200 baud to the fastest rate measured as reliable through the ST-LINK virtual COM port (to be measured, target about 2 Mbit/s). At 115200 baud a frame line limits the link to about 300 frames/s, far below the 4500 frames/s of a full 500 kbit/s bus.

## 9. Auto-baud state machine

States: `SCAN`, `LOCKED`, `NO_TRAFFIC`, `UNKNOWN_RATE`.

- **SCAN**: for each table entry, slowest first (Yassine's choice, also the table order): re-initialize `can_hw` in silent mode at that rate (this also resets REC/TEC, lesson of B3b), start, then listen during a window.
  - any error (LEC not "none" or REC > 0): REJECT at once, next rate;
  - 3 valid frames and no error: lock (`LOCKED`);
  - window over with no frame and no error: QUIET, next rate.
  - Window per rate: at least 5 times the longest frame at that rate (about 135 bits with stuffing), with a floor of 50 ms. Example: 10 kbit/s, 135 bit x 100 us x 5 = 67.5 ms. Exact values tuned and recorded in `MEASUREMENTS.md`.
  - *(Tuned in Task 3)* The floor is **500 ms**, not 50 ms: the candidate before the right one is rejected at a frame, so the right one starts just after a frame and must still be listening when the next one comes. A 50 ms floor made buses with frames every 100 ms or more never lock (host test with the floor at 50 ms: 5 failures). Cost: an empty bus takes 4.5 s per cycle instead of 0.45 s.
  - *(Builder's call, after review)* The first clean frame **extends** the window: the step then keeps listening until 3 clean frames (lock), an error (REJECT), or a confirm timeout of 2 s with no error. A step that ends on that timeout with 1 or 2 clean frames reports `S <rate> OK <ms> <n>` and is not a lock. This lets sparse real buses (one frame every few hundred ms) lock instead of looping on `N`.
  - *(Builder's call)* A step that locks also prints its `S <rate> OK <ms> 3` line, then the `L` line.
  - After a full cycle: all QUIET gives `NO_TRAFFIC`; some REJECT but no lock gives `UNKNOWN_RATE`; *(builder's call)* OK steps without any lock start a new cycle at once, since the bus has traffic but too little to confirm yet. *(changed after the final review)* This wins over REJECT steps: a 1 Hz heartbeat bus also gives REJECTs at the neighbouring rates and was wrongly reported as `UNKNOWN_RATE`. Each clean frame restarts the 2 s confirmation time (not only the first), and frames received before the last controller restart (epoch) are ignored.
- **LOCKED**: frames go to capture. In BENCH_ACK, re-initialize in normal mode at the same rate first. Any error, or no frame for a silence timeout (default 2 s), means the lock is lost: `U` line, back to `SCAN` (in silent mode).
- **NO_TRAFFIC** and **UNKNOWN_RATE**: wait 1 s, then scan again; report each new cycle.

The state machine does not block: `autobaud_poll(now_us)` is called from the main loop and advances by itself; it reports events through `host_link`.

*(Builder's calls, after review)*
- **Who owns the RX FIFO.** `autobaud` never reads the FIFO. The app loop takes each received frame (polled through `can_hw` until step 4, then from the ring buffer filled by the RX interrupt) and passes it to `autobaud_on_frame()`. `autobaud_poll()` reads only the error status. So step 4 changes where frames come from without touching `autobaud`.
- **Frames during the scan are reported.** Every valid frame, including the confirming frames and the frames during the switch to normal mode, gets its `F` line. Nothing real on the bus is hidden from the dashboard's check against the truth.
- **Reaction to the first error in BENCH_ACK.** Start with main-loop polling of the error status (the loop never blocks: the UART is non-blocking from step 5). Measure the error frames per rate change on the bench. If it is more than 2, propose the CAN1 SCE (error) interrupt as an extra CubeMX change, to be approved by Yassine. Without any reaction the hardware would send up to about 16 error flags before going error-passive.

## 10. CubeMX changes needed (Yassine makes or approves them)

1. CAN1 RX0 interrupt enabled in NVIC (for capture by interrupt).
2. USART2 baud rate raised after measurement, and its interrupt enabled (or DMA on USART2 TX), so that sending never blocks the main loop.

If an interrupt is enabled in CubeMX, its handler is generated in `stm32l4xx_it.c`; the analyzer code goes in HAL callbacks or `USER CODE` blocks there, never by hand outside the markers.

## 11. Tests and validation

Host tests (on the Pi, gcc):
- `ringbuf`: fill, empty, wrap, full gives a counted drop.
- `autobaud` with `fake_can_hw`: locks on each of the 9 rates; finds the new rate after a change; `NO_TRAFFIC` on an empty bus; `UNKNOWN_RATE` for 83.3 kbit/s; never reports a lock with fewer than 3 clean frames; in BENCH_ACK switches to normal after lock and back to silent at the first error.
- `host_link` formatting: each line type matches section 8 exactly.

Bench tests (Pi + Nucleo), each recorded in `MEASUREMENTS.md`:
- detection at each rate the MCP2515 supports, with detection time;
- rate change while locked: re-lock time and error frames reported;
- empty bus gives `N`; Pi at a non-table rate gives `X`;
- load: compare frames sent by the Pi with frames reported; all losses appear in `H`;
- UART speed measurement.

## 12. Build order (each step taught and tested before the next)

1. `can_hw` (replace direct HAL use; B3 test gives the same result).
2. `autobaud` with host tests and `fake_can_hw`, then on the bench in REAL_BUS mode.
3. BENCH_ACK mode on the bench.
4. `timebase` + `ringbuf` + RX interrupt (CubeMX change 1).
5. `host_link` with the protocol of section 8, UART speed measurement (CubeMX change 2).
6. `stats` and the `H` line; full validation (section 11).

## 13. Left to the builder

Names of internal functions and variables; ring buffer size beyond the starting 256; how `fake_can_hw` scripts its bus; exact text of comments. Each choice is explained to Yassine as it is made.
