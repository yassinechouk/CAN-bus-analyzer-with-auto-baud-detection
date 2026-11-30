# Analyzer Firmware (Project A) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Turn the STM32 test code into the analyzer of the design: auto-baud over the 9-rate table, optional bench ACK, timestamped interrupt capture, and the text protocol to the PC.

**Architecture:** HAL-free logic modules (`autobaud`, `host_link_format`, `ringbuf`, `timebase` extension) tested on the Pi with gcc; thin hardware modules (`can_hw`, UART transport) tested on the bench with the Pi as traffic source. `main.c` only calls `app_init()`/`app_loop()` from its USER CODE blocks.

**Tech Stack:** C11, STM32 HAL (L4), STM32CubeIDE makefile + STM32CubeProgrammer CLI, host gcc 13 on the Raspberry Pi 5, SocketCAN `can-utils` on the Pi.

**Spec:** `docs/superpowers/specs/2026-11-30-analyzer-design.md`

## Global Constraints

- Generated CubeMX files: edit only inside `USER CODE BEGIN/END`; `.ioc` changes only by or with approval of Yassine (spec section 10).
- New modules: `Core/Src/<name>.c` + `Core/Inc/<name>.h`; test-only code in `tests/` (CubeIDE compiles only `Core/` and `Drivers/`).
- Headers used by host tests include no HAL: `can_frame.h`, `can_hw.h`, `autobaud.h`, `host_link_format.h`, `ringbuf.h`, `timebase.h` declare only plain C.
- Host build, from the repo copy on the Pi (`~/can-tests`, refreshed with `scp` before each run): `gcc -std=c11 -Wall -Wextra -Werror -ICore/Inc -Itests <files> -o <test> && ./<test>`; expected last line `N checks, 0 failures`, exit code 0.
- Target build: `make -C Debug -j4 all` with CubeIDE's bundled toolchain on PATH, 0 warnings; flash with `STM32_Programmer_CLI -c port=SWD mode=UR -w Debug/can-analyzer.elf -v -rst`.
- Learning workflow for every task: explain the idea, ask Yassine one or two design questions, write the code in small parts with explanations, run the tests, record bench results in `docs/MEASUREMENTS.md`, ask before each commit and push.
- Commits as `yassinechouk <yassine.chouk@insat.ucar.tn>`, no AI attribution lines.
- Values from the spec: lock after 3 clean frames; window = max(50 ms, 5 x 135 bits at the candidate rate); confirm timeout 2 s; silence timeout when locked 2 s; retry delay after `N`/`X` 1 s; ring buffer 256 frames; boot line `B 1.0 <mode>`.

## Review Focus

- A bus whose rate is a multiple or divisor of a candidate (500k bus seen at 250k or 1M) must be rejected, never locked: autobaud host test `test_rejects_wrong_rates` (Task 3) and bench check in Task 4.
- Silence while locked (Pi stops, or rate changed with sparse traffic) must unlock after 2 s, not stay locked forever: `test_silence_unlocks` (Task 3).
- Extended IDs and remote frames from the Pi must print as 8-hex-digit ids and `R`: `test_frame_ext_and_rtr` (Task 2) and a bench `cansend can0 18DAF110#11` check in Task 6.
- Bursts larger than the ring buffer or the UART must show non-zero drop counters in `H`, never hang or crash: `test_full_counts_drop` (Task 6) and the load check in Task 8.
- Timestamps across the 53 s wrap of the 80 MHz cycle counter must stay increasing: `test_extend_across_wrap` (Task 6).

---

### Task 1: `can_hw`, the only CAN module that uses HAL

**Files:**
- Create: `Core/Inc/can_frame.h`, `Core/Inc/can_hw.h`, `Core/Src/can_hw.c`
- Modify: `Core/Src/main.c` (USER CODE blocks only: the silent-mode test uses `can_hw` instead of HAL calls)

**Interfaces:**
- Consumes: `bit_timing_t`, `bit_timing_find()` from `bit_timing.h`.
- Produces:
  - `can_frame.h`: `typedef struct { uint32_t id; uint8_t ext; uint8_t rtr; uint8_t dlc; uint8_t data[8]; } can_frame_t;`
  - `can_hw.h`:
    - `typedef enum { CAN_HW_SILENT, CAN_HW_NORMAL } can_hw_mode_t;`
    - `typedef enum { CAN_LEC_NONE, CAN_LEC_STUFF, CAN_LEC_FORM, CAN_LEC_ACK, CAN_LEC_BIT1, CAN_LEC_BIT0, CAN_LEC_CRC, CAN_LEC_SW } can_lec_t;`
    - `typedef struct { uint8_t rec; uint8_t tec; can_lec_t lec; uint8_t error_passive; uint8_t bus_off; } can_hw_status_t;`
    - `int can_hw_start(const bit_timing_t *bt, can_hw_mode_t mode);` returns 0 on success; de-init, init with the entry's prescaler/BS1/BS2/SJW, accept-all filter, start; error counters must read 0 afterwards.
    - `int can_hw_read(can_frame_t *f);` returns 1 if a frame was read from FIFO0, 0 if empty; never blocks.
    - `void can_hw_status(can_hw_status_t *st);`
    - `uint32_t can_hw_fifo_overruns(void);` counts FOV0 events since boot (checked and cleared inside `can_hw_read`).

- [ ] **Step 1: Explain and ask.** Layering, register codes `(value - 1) << pos` (`CAN_BTR_TS1_Pos` 16, `TS2_Pos` 20, `SJW_Pos` 24), why `can_hw.h` stays HAL-free. Ask Yassine the three C2 questions already posed (functions needed, blocking vs non-blocking read, modes).
- [ ] **Step 2: Write the headers** exactly as in Interfaces.
- [ ] **Step 3: Implement `can_hw.c`.** Conversion with the CMSIS position macros; reuse `hcan1` from `main.c` via `extern`. After `HAL_CAN_Init`, if REC/TEC are not 0, add `__HAL_RCC_CAN1_FORCE_RESET()` / `__HAL_RCC_CAN1_RELEASE_RESET()` before init (B3b showed REC stuck at 255; whether init alone clears it is verified in Step 6).
- [ ] **Step 4: Rewrite the silent test in `main.c`** (USER CODE 2 and 3) with `can_hw_start(bit_timing_find(500000), CAN_HW_SILENT)`, `can_hw_read`, `can_hw_status`, `can_hw_fifo_overruns`; same output format as B3.
- [ ] **Step 5: Build and flash.** Expected: 0 warnings, `Download verified successfully`.
- [ ] **Step 6: Bench check.** Run the B3 Pi script (`pi_b3.sh`: one unacknowledged `321#CAFE000000000001` for 3 s). Expected: about 3700 frames/s, `fifo_overruns=0`, REC 0. Then start at 250k (`bit_timing_find(250000)`), flood, and call `can_hw_start` again at 500k from a button-free test (restart after 5 s in code): REC must read 0 right after the restart.
- [ ] **Step 7: Record and commit** (after approval): `docs/MEASUREMENTS.md` section "C2 can_hw", message `Add can_hw module (C2)`.

### Task 2: `host_link_format`, the text lines of spec section 8

**Files:**
- Create: `Core/Inc/host_link_format.h`, `Core/Src/host_link_format.c`, `tests/check.h`, `tests/test_host_link_format.c`
- Modify: `tests/test_bit_timing.c` (use `tests/check.h` instead of its own macro)

**Interfaces:**
- Consumes: `can_frame_t`, `can_lec_t`.
- Produces (`host_link_format.h`), each writes one line ending in `\r\n` into `buf`, returns its length, or 0 if `n` is too small:
  - `size_t hl_format_boot(char *buf, size_t n, const char *version, int bench_ack);`
  - `size_t hl_format_step(char *buf, size_t n, uint32_t rate, hl_step_t result, uint32_t ms, uint32_t detail);` with `typedef enum { HL_STEP_REJECT, HL_STEP_QUIET, HL_STEP_OK } hl_step_t;` (detail: `can_lec_t` for REJECT printed as `stuff form ack bit1 bit0 crc`, frame count for OK, `-` for QUIET)
  - `size_t hl_format_lock(char *buf, size_t n, uint32_t rate, uint32_t scan_ms);`
  - `size_t hl_format_lost(char *buf, size_t n, const char *reason, uint32_t error_frames);`
  - `size_t hl_format_no_traffic(char *buf, size_t n);` and `size_t hl_format_unknown_rate(char *buf, size_t n);`
  - `size_t hl_format_frame(char *buf, size_t n, uint64_t t_us, const can_frame_t *f);`
  - `size_t hl_format_health(char *buf, size_t n, const hl_health_t *h);` with `typedef struct { uint32_t rx_total, fifo_ovr, ring_drop, link_drop; uint8_t rec, tec; } hl_health_t;`
  - `tests/check.h`: the `CHECK(cond, ...)` macro and `int check_report(void)` (prints `N checks, M failures`, returns exit code).

- [ ] **Step 1: Explain and ask.** Why text, why `\r\n`, why "0 if too small" instead of truncating. Ask Yassine to write by hand the expected line for frame 0x0C0 at t = 12.345678 s.
- [ ] **Step 2: Move the macro to `tests/check.h`**, update `test_bit_timing.c`, rerun it on the Pi. Expected: `89 checks, 0 failures`.
- [ ] **Step 3: Write the failing tests** in `tests/test_host_link_format.c`:
  - `test_boot`: `"B 1.0 BENCH_ACK\r\n"` and `"B 1.0 REAL_BUS\r\n"`.
  - `test_step`: REJECT form 3 ms gives `"S 250000 REJECT 3 form\r\n"`; QUIET gives `"S 10000 QUIET 68 -\r\n"`; OK 3 frames gives `"S 500000 OK 12 3\r\n"`.
  - `test_lock_lost`: `"L 500000 812\r\n"`, `"U errors 2\r\n"`, `"N\r\n"`, `"X\r\n"`.
  - `test_frame_std`: id 0x0C0, dlc 8, data 1F 40 00 3C 00 00 00 00, t 12345678 gives `"F 12345678 0C0 8 1F40003C00000000\r\n"`.
  - `test_frame_ext_and_rtr`: ext id 0x18DAF110 dlc 1 data 11 gives `"F 5 18DAF110 1 11\r\n"`; rtr std 0x123 dlc 0 gives `"F 5 123 0 R\r\n"`.
  - `test_health`: `"H 7458 0 0 0 0 0\r\n"`.
  - `test_too_small`: `hl_format_frame` with `n = 10` returns 0.
- [ ] **Step 4: Run on the Pi to see them fail** (link error: functions not defined).
- [ ] **Step 5: Implement `host_link_format.c`** with `snprintf`; 64-bit time printed with `%llu` and a cast.
- [ ] **Step 6: Run.** Expected: `... checks, 0 failures`.
- [ ] **Step 7: Commit** (after approval): `Add host_link_format with host tests`.

### Task 3: `autobaud` state machine, tested with a fake controller

**Files:**
- Create: `Core/Inc/autobaud.h`, `Core/Src/autobaud.c`, `tests/fake_can_hw.c`, `tests/fake_can_hw.h`, `tests/test_autobaud.c`

**Interfaces:**
- Consumes: `can_hw_start`, `can_hw_status`, `can_hw_mode_t`, `can_lec_t`, `can_frame_t`, `bit_timing_count/get`.
- Produces (`autobaud.h`):
  - `typedef enum { AB_REAL_BUS, AB_BENCH_ACK } autobaud_mode_t;`
  - `typedef enum { AB_SCAN, AB_LOCKED, AB_NO_TRAFFIC, AB_UNKNOWN_RATE } autobaud_state_t;`
  - `typedef enum { AB_EV_STEP, AB_EV_LOCK, AB_EV_LOST, AB_EV_NO_TRAFFIC, AB_EV_UNKNOWN_RATE } autobaud_event_type_t;`
  - `typedef struct { autobaud_event_type_t type; uint32_t rate; hl_step_t step; uint32_t ms; uint32_t detail; const char *reason; uint32_t error_frames; } autobaud_event_t;`
  - `typedef void (*autobaud_event_fn)(const autobaud_event_t *ev);`
  - `void autobaud_init(autobaud_mode_t mode, autobaud_event_fn on_event, uint64_t now_us);` starts a scan at table index 0 (10k).
  - `void autobaud_on_frame(const can_frame_t *f, uint64_t now_us);` called by the app for every valid frame.
  - `void autobaud_poll(uint64_t now_us);` reads `can_hw_status`, advances timers and states, emits events.
  - `autobaud_state_t autobaud_state(void);` and `const bit_timing_t *autobaud_locked_rate(void);` (NULL unless locked).
- Constants in `autobaud.c`: `AB_LOCK_FRAMES 3`, `AB_WINDOW_FLOOR_US 50000`, `AB_WINDOW_FRAMES 5`, `AB_FRAME_BITS 135`, `AB_CONFIRM_TIMEOUT_US 2000000`, `AB_SILENCE_TIMEOUT_US 2000000`, `AB_RETRY_DELAY_US 1000000`.
- `tests/fake_can_hw.h`: `void fake_bus_set(uint32_t rate, uint32_t period_us);` (rate 0 = empty bus; a rate not in the table = errors at every candidate); `void fake_bus_run(uint64_t from_us, uint64_t to_us);` drives time: calls `autobaud_on_frame` every `period_us` when the started candidate equals the bus rate, sets REC 1 / LEC form at the first frame time when it differs, and calls `autobaud_poll` every 1 ms; `can_hw_mode_t fake_last_mode(void);`.

- [ ] **Step 1: Explain and ask.** Draw the state diagram of spec section 9 with Yassine; ask him what should happen with 2 clean frames then silence (answer: `S ... OK`, next rate) and why re-init before each rate (B3b).
- [ ] **Step 2: Write the fake and the failing tests** in `tests/test_autobaud.c` (events collected in an array by the callback):
  - `test_locks_on_each_rate`: for each of the 9 table rates, bus at that rate, period 10 ms (100 ms at 10k and 20k): an `AB_EV_LOCK` with that rate within 5 s; every earlier `AB_EV_STEP` is REJECT.
  - `test_rejects_wrong_rates`: bus at 500k: steps for 10k..250k are REJECT, never `AB_EV_LOCK` with a rate other than 500000.
  - `test_needs_three_frames`: bus at 125k sending exactly 2 frames then silence: no lock, step `OK` with detail 2.
  - `test_sparse_bus_locks`: bus at 250k, period 400 ms: locks (confirm window extension).
  - `test_empty_bus`: rate 0: after one cycle an `AB_EV_NO_TRAFFIC`, a new cycle after 1 s.
  - `test_unknown_rate`: rate 83333: `AB_EV_UNKNOWN_RATE`, never a lock.
  - `test_rate_change_relocks`: lock at 500k, then bus at 250k: `AB_EV_LOST` with reason `"errors"`, then lock at 250k.
  - `test_silence_unlocks`: locked at 500k, bus set to 0: `AB_EV_LOST` reason `"silence"` 2 s after the last frame.
  - `test_bench_ack_modes`: mode `AB_BENCH_ACK`: `fake_last_mode()` is `CAN_HW_NORMAL` after lock and `CAN_HW_SILENT` after the rate change.
- [ ] **Step 3: Run on the Pi to see them fail.**
- [ ] **Step 4: Implement `autobaud.c`.** Error = `rec > 0` or `lec` in `CAN_LEC_STUFF..CAN_LEC_CRC`; window per rate `max(50 ms, 5 * 135 * 1e6 / rate us)`; first clean frame extends to `AB_CONFIRM_TIMEOUT_US`; cycle summary per spec section 9.
- [ ] **Step 5: Run.** Expected: all checks pass.
- [ ] **Step 6: Commit** (after approval): `Add autobaud state machine with fake-controller host tests (C3)`.

### Task 4: `app` and auto-baud on the bench (REAL_BUS)

**Files:**
- Create: `Core/Inc/app.h`, `Core/Src/app.c`
- Modify: `Core/Src/main.c` (USER CODE: remove the B1..B3 test code, call `app_init()` in block 2 and `app_loop()` in block 3)

**Interfaces:**
- Consumes: Tasks 1-3. Time base for now: `HAL_GetTick() * 1000ULL` (ms resolution, replaced in Task 6).
- Produces: `void app_init(void); void app_loop(void);` and `#define APP_BENCH_ACK 0` in `app.h` (the build option of spec section 5).

- [ ] **Step 1: Explain and ask.** Main loop shape: read frames, `autobaud_on_frame`, `autobaud_poll`, print. Ask Yassine to predict the `S` lines for a bus at 500k.
- [ ] **Step 2: Implement `app.c`**: UART output with blocking `HAL_UART_Transmit` at 115200 for now; boot line; event callback formats with `host_link_format`; `F` lines only when locked or confirming.
- [ ] **Step 3: Build, flash.**
- [ ] **Step 4: Bench.** For each Pi rate 125k, 250k, 500k, 1M: Pi `can0` up at that rate and `cangen can0 -g 10`; expected `S ... REJECT` lines then `L <rate>`; record scan time. Pi down: expected `U silence 0` then `N` lines. Pi at 83333 (`ip link ... bitrate 83333`): expected `X`.
- [ ] **Step 5: Record and commit** (after approval): `Run auto-baud on the bench in real-bus mode (C4)`.

### Task 5: BENCH_ACK mode on the bench

**Files:**
- Modify: `Core/Inc/app.h` (`APP_BENCH_ACK 1`), `Core/Src/autobaud.c` only if the bench shows a gap not covered by `test_bench_ack_modes`

- [ ] **Step 1: Explain and ask.** Why the Pi's queue unblocks after the lock; ask Yassine what the Pi's `ip -s link` counters should show before and after.
- [ ] **Step 2: Build, flash with `APP_BENCH_ACK 1`.**
- [ ] **Step 3: Bench.** Pi at 500k with `cangen -g 10`: after `L 500000`, `F` lines with changing IDs (the network flows), Pi TX packets rising, Pi state ERROR-ACTIVE. Change Pi to 250k: `U errors <n>` then `L 250000`; record `<n>` for 5 changes. If any `<n>` > 2, propose the CAN1 SCE interrupt to Yassine (spec section 9).
- [ ] **Step 4: Record and commit** (after approval): `Add bench ACK mode and measure re-lock cost`.

### Task 6: timestamps, ring buffer and RX interrupt

**Files:**
- Create: `Core/Inc/timebase.h`, `Core/Src/timebase.c`, `Core/Inc/ringbuf.h`, `Core/Src/ringbuf.c`, `tests/test_ringbuf.c`, `tests/test_timebase.c`
- Modify: `Core/Src/can_hw.c` (RX0 interrupt callback pushes to the ring), `Core/Src/app.c` (pops from the ring)
- CubeMX (Yassine): enable "CAN1 RX0 interrupt" in NVIC, regenerate.

**Interfaces:**
- `timebase.h`: `void timebase_init(void);` (enable DWT CYCCNT), `uint32_t timebase_cycles(void);` (safe in ISR), `uint64_t timebase_extend_us(uint32_t cycles);` (main loop only; extends across the 2^32-cycle wrap, assumes calls less than 53 s apart).
- `ringbuf.h`: `#define RINGBUF_SIZE 256U`; `typedef struct { uint32_t cycles; can_frame_t f; } rx_item_t;`; `int ringbuf_push(const rx_item_t *it);` (ISR side, returns 0 and counts a drop when full), `int ringbuf_pop(rx_item_t *it);`, `uint32_t ringbuf_drops(void);`, `void ringbuf_reset(void);`.

- [ ] **Step 1: Explain and ask.** Producer/consumer, why a power-of-two size, why `volatile` head/tail. Ask Yassine what happens with a polling loop at 4500 frames/s when the UART blocks.
- [ ] **Step 2: Failing tests:** `test_push_pop_order`, `test_wraparound` (600 push/pop pairs), `test_full_counts_drop` (257th push returns 0, `ringbuf_drops() == 1`), `test_extend_across_wrap` (cycles 0xFFFFFF00 then 0x00000100 give increasing microseconds, difference 6 us at 80 MHz rounded down).
- [ ] **Step 3: Implement**, run on the Pi until all pass.
- [ ] **Step 4: CubeMX change by Yassine, then wire the ISR path** (`HAL_CAN_RxFifo0MsgPendingCallback` in `can_hw.c`, `HAL_CAN_ActivateNotification` in `can_hw_start`).
- [ ] **Step 5: Bench.** Same as Task 4 Step 4 at 500k, plus `cansend can0 18DAF110#11` and `cansend can0 123#R`: lines `F <t> 18DAF110 1 11` and `F <t> 123 0 R`.
- [ ] **Step 6: Record and commit** (after approval): `Capture frames by interrupt with timestamps and ring buffer (C5)`.

### Task 7: non-blocking UART at the measured speed

**Files:**
- Create: `Core/Inc/host_link.h`, `Core/Src/host_link.c`, `tools/serial_rate_check.ps1`
- Modify: `Core/Src/main.c` (USER CODE `USART2_Init 2`: re-init with `HOST_LINK_BAUD`), `Core/Src/app.c`
- CubeMX (Yassine): enable "USART2 global interrupt", regenerate.

**Interfaces:**
- `host_link.h`: `#define HOST_LINK_BAUD <measured>`; `void host_link_init(void);`, `void host_link_write(const char *line, size_t len);` (copies into a 4096-byte TX ring, counts a drop if it does not fit), `void host_link_pump(void);` (starts `HAL_UART_Transmit_IT` on the next contiguous chunk when idle), `uint32_t host_link_drops(void);`.
- `tools/serial_rate_check.ps1 -Port COM10 -Baud <b> -Seconds 10`: reads numbered lines `T <n>` and prints lines received, gaps and bytes/s.

- [ ] **Step 1: Explain and ask.** Bytes per frame line, link budget at 4500 frames/s. Ask Yassine to compute the baud needed for 4500 lines of 36 characters.
- [ ] **Step 2: Measure.** Temporary firmware sending `T <n>\r\n` as fast as possible at 921600, 1000000, 2000000 baud; keep the fastest with 0 gaps over 10 s; record it.
- [ ] **Step 3: Implement `host_link.c`**, switch `app.c` to it.
- [ ] **Step 4: Bench.** Pi `cangen can0 -g 1` at 500k in BENCH_ACK: compare Pi TX count and `F` lines over 10 s; any difference must appear in `H` (`link_drop` or `ring_drop`).
- [ ] **Step 5: Record and commit** (after approval): `Add non-blocking host link at <baud> baud (C6)`.

### Task 8: health line and full validation

**Files:**
- Modify: `Core/Src/app.c` (once per second: `hl_format_health` with `rx_total`, `can_hw_fifo_overruns()`, `ringbuf_drops()`, `host_link_drops()`, REC, TEC)
- Modify: `docs/MEASUREMENTS.md`, `docs/ARCHITECTURE.md` (roadmap status)

- [ ] **Step 1: Implement the `H` line.** Build, flash; expected one `H` line per second.
- [ ] **Step 2: Validation table of spec section 11** on the bench: detection at 125k, 250k, 500k, 1M with times; 5 rate changes in BENCH_ACK with error frames; empty bus `N`; 83.3k `X`; load at `cangen -g 0` with all losses visible in `H`.
- [ ] **Step 3: Record and commit** (after approval): `Validate analyzer firmware (project A)`.
