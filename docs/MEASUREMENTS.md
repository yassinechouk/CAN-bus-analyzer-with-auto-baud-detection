# Measurements and bench results

Date format: YYYY-MM-DD. Firmware: STM32L476RG, CAN1 on PB8/PB9, 500 kbit/s (prescaler 10, BS1 13, BS2 2, SJW 1, sample point 87.5 %).

## B1: loopback self-test (2026-11-30) - pass

`CAN_TEST_MODE = CAN_MODE_LOOPBACK`. One frame per second (ID 0x123, DLC 8, last byte = counter), read back from RX FIFO0.

```
CAN loopback test, 500 kbit/s
RX id=0x123 dlc=8 data=DE AD BE EF 00 00 00 00
RX id=0x123 dlc=8 data=DE AD BE EF 00 00 00 01
...
```
Counter increments without gaps, no timeouts. Shows that the controller, filter, TX mailbox, RX FIFO and UART path work. It does not use the transceiver or the pins.

## B2a: normal mode, transceiver wired, bus without a second node (2026-11-30) - pass

`CAN_TEST_MODE = CAN_MODE_NORMAL`. SN65HVD230 module on 3V3/GND, CTX to PB9, CRX to PB8.

- Idle bus with a multimeter: CANH and CANL about 2.5 V to GND, about 0 V between them (recessive).
- Serial output: `RX timeout` every second (a lone node does not receive its own frames), `LEC=ACK`, TEC rises 8, 16 ... 128 then stays at 128 with the error-passive flag, REC = 0, no bus-off.

Meaning: the TX bits leave through the transceiver and the RX pin reads them back unchanged (no bit error). Only the acknowledge from a second node is missing.

## Bus resistance (2026-11-30)

CANH to CANL, power off: about 60 ohm measured at the HAT terminals (H, L) and at the transceiver module. Both 120 ohm terminations are present and the wiring is not shorted.

## B2b: Nucleo to Raspberry Pi 5 over a real bus, 500 kbit/s (2026-11-30) - pass

Second node: Raspberry Pi 5 (Ubuntu 24.04, kernel 6.8 raspi) with the Waveshare RS485 CAN HAT (MCP2515, 12 MHz crystal, SPI0 CE0, interrupt GPIO25).

Pi setup (`/boot/firmware/config.txt`):
```
dtparam=spi=on
dtoverlay=mcp2515-can0,oscillator=12000000,interrupt=25,spimaxfrequency=2000000
```
```
sudo ip link set can0 up type can bitrate 500000 restart-ms 100
candump -ta -e can0
```

- Pi alone, MCP2515 loopback (`loopback on`): frame sent and received back. SPI, MCP2515 and its clock work.
- Nucleo in normal mode, Pi in normal mode, `candump` on the Pi:
```
can0  123   [8]  DE AD BE EF 00 00 00 00
can0  123   [8]  DE AD BE EF 00 00 00 01
...
can0  123   [8]  DE AD BE EF 00 00 00 09
```
  One frame per second, no gap in the counter, 0 RX errors on the Pi, `can0` ERROR-ACTIVE.
- Nucleo status: `TEC=0 REC=0 LEC=none` (the Pi now acknowledges every frame; compare B2a where LEC=ACK).

Meaning: the 500 kbit/s bit timing is correct on the wire. Two different controllers with independent clocks (bxCAN at 80 MHz, 16 TQ, sample point 87.5 %; MCP2515 at 12 MHz, 12 TQ, sample point 83.3 %) agree on every bit. This replaces the planned logic-analyzer check of B2.

### Problems met and their causes

| Symptom | Cause | Fix |
|---|---|---|
| `MCP251x didn't enter in conf mode after reset`, probe error -110, no `can0`; HAT PWR LED off | HAT not seated correctly on the 40-pin header, so no 3.3 V | Reseat the HAT on all 40 pins |
| Ethernet link between PC and Pi dropping every few minutes | Pi NetworkManager waits 45 s for DHCP on a direct cable, then resets the port; Realtek power saving on the PC made it worse | Pi `eth0` set to IPv6 link-local only, IPv4 disabled; Energy-Efficient Ethernet, Green Ethernet and Power Saving Mode disabled on the PC |
| Nucleo silent, `TEC=248 REC=255 LEC=bit0 BUS-OFF`, HAL `TX error 0x00200000` (no free mailbox) | Bus disturbed while the HAT was reseated and the Pi rebooted; `AutoBusOff = DISABLE` so the bxCAN never leaves bus-off | Reset the Nucleo |

Lesson: a transmitting node without bus-off recovery goes silent for good after a disturbance. The analyzer itself only listens (silent mode) so it cannot go bus-off, but test firmware that transmits should enable `AutoBusOff` or re-init on bus-off.

## B3: silent mode, Pi transmits, Nucleo only listens (2026-11-30) - pass

`CAN_TEST_MODE = CAN_MODE_SILENT`. The Nucleo never transmits and drives no bit on the bus (no ACK, no error flag). It drains RX FIFO0 as fast as possible and prints a summary once per second (a UART at 115200 baud cannot print thousands of frames per second).

Pi: `can0` up at 500 kbit/s, quiet for 3 s, then a single `cansend can0 321#CAFE000000000001`, then `can0` down after 3 s. The MCP2515 driver does not support `one-shot`, so the Pi retransmits the unacknowledged frame until `can0` is brought down.

```
rx=0 frames/s  fifo_overruns=0            (Pi quiet)
rx=3054 frames/s  fifo_overruns=0         (frame sent mid-second)
  last RX id=0x321 dlc=8 data=CA FE 00 00 00 00 00 01
rx=3703 frames/s  fifo_overruns=0
rx=3702 frames/s  fifo_overruns=0
rx=615 frames/s  fifo_overruns=0          (can0 down mid-second)
rx=0 frames/s  fifo_overruns=0
  TEC=0 REC=0 LEC=none (all along)
```
Pi after 3 s: `ERROR-PASSIVE`, error-warn 1, error-pass 1.

Meaning:
- The Nucleo receives real traffic while never acknowledging: the Pi gets no ACK (in B2b it did). The analyzer can be attached to a bus without disturbing it.
- One frame was repeated about 11 000 times: a lone transmitter without ACK retransmits forever, so real use needs at least one other receiver on the bus.
- About 3700 attempts/s = 270 us = about 135 bit times per attempt at 2 us/bit: an 8-byte frame with stuffing, the passive error flag and delimiter, intermission, and the 8-bit suspend-transmission pause of an error-passive transmitter.
- The few receive errors expected during the Pi's first, error-active attempts are not visible: REC decreases by 1 for each valid frame and was back to 0 within the first second.
- No FIFO overrun with polling at 3700 frames/s (full load at 500 kbit/s is about 4500 frames/s).

## B3b: silent mode at the wrong bit rate (2026-11-30) - pass

Nucleo silent at 250 kbit/s (`CAN_TEST_PRESCALER 20`), Pi at 500 kbit/s, same Pi script as B3 (one unacknowledged frame retransmitted for 3 s).

```
CAN silent-mode listen test, 250 kbit/s
rx=0 frames/s  fifo_overruns=0
  TEC=0 REC=0 LEC=none                   (Pi quiet)
rx=0 frames/s  fifo_overruns=0
  TEC=0 REC=255 LEC=form error-passive   (during the flood and after it)
```
Pi: `ERROR-PASSIVE` from the missing ACK only, bus-errors 0, RX errors 0.

Meaning:
- At a wrong rate no frame is accepted and the receive errors rise immediately (form errors: a bit that must be recessive is read as dominant).
- The Pi does not notice the Nucleo at all: in silent mode a wrong guess sends no error flag and is harmless.
- Compared with B3 at the right rate (about 3700 frames/s, REC 0) this is the auto-baud decision signal.
- REC stays at 255 after the traffic stops, because it only decreases on valid frames. Auto-baud must re-initialize the controller before judging each candidate rate.

## C2: can_hw module on the bench (2026-11-30) - pass after one fix

`can_hw_start()` re-initializes the bxCAN at a `bit_timing` entry in silent or normal mode; `can_hw_read()` never blocks; `can_hw_status()` reads REC, TEC, LEC and the error flags. Test firmware: silent at 250 kbit/s, restart at 500 kbit/s after 8 s; the Pi floods at 500 kbit/s at 3-6 s and 12-15 s.

First run: after the restart at 500 kbit/s, `REC=255 LEC=form error-passive` stayed. **A HAL de-init + init does not clear the error counters.** REC only fell back to 0 once valid frames arrived. For auto-baud this would make every candidate after a wrong one look faulty.

Fix: reset the CAN block through RCC (`__HAL_RCC_CAN1_FORCE_RESET()` / `RELEASE_RESET()`) between de-init and init. Second run:

```
1s rate=250000 rx=0 ovr=0 REC=255 TEC=0 LEC=form error-passive   (flood at the wrong rate)
restart rate=500000 rx=0 ovr=0 REC=0 TEC=0 LEC=none              (clean state after restart)
1s rate=500000 rx=3701 ovr=1 REC=0 TEC=0 LEC=none                (flood at the right rate)
1s rate=500000 rx=3700 ovr=2 REC=0 TEC=0 LEC=none
```

FIFO overruns: one event per second during the flood, exactly when the test prints its summary line with a blocking UART write (about 5 ms, during which about 18 frames arrive for a 3-message FIFO). It is a limit of polling plus blocking output, made visible by the counter; capture by interrupt with a ring buffer (plan Task 6) removes it.

## C4: auto-baud on the bench, real-bus mode (2026-11-30) - pass

Firmware: `app` + `autobaud` + `can_hw`, `APP_BENCH_ACK 0` (always silent), UART 115200 baud (blocking, temporary). Pi: for each rate, `can0` up, one `cansend can0 0C0#1F40003C00000000` (retransmitted by the Pi for the whole period, nobody acknowledges), 8 s per rate; then bus off 10 s; then 83.333 kbit/s for 10 s.

| Pi bus | Analyzer lines (QUIET runs shortened) | Scan time |
|---|---|---|
| 125k | `S 20000 REJECT 277 stuff`, `S 50000 REJECT 17 stuff`, `S 100000 REJECT 4 crc`, `S 125000 OK 10 3`, `L 125000 808` | 0.81 s |
| 250k | `U errors 0`, ..., `S 125000 REJECT 3 stuff`, `S 250000 OK 10 3`, `L 250000 1515` | 1.5 s |
| 500k | `U errors 0`, ..., `S 250000 REJECT 2 stuff`, `S 500000 OK 9 3`, `L 500000 2511` | 2.5 s |
| 1M | `U errors 0`, ..., `S 800000 REJECT 2 stuff`, `S 1000000 OK 9 3`, `L 1000000 3013` | 3.0 s |
| off | `U silence 0` after 2 s, then 9 x QUIET and `N` every cycle | - |
| 83.3k (not in the table) | slow candidates QUIET, all others REJECT (stuff), `X` at every cycle, never a lock | - |

- Every table rate the MCP2515 supports was found; every wrong candidate was rejected or quiet; no false lock, also at 2x / 0.5x of the real rate.
- `U errors 0`: in real-bus mode the analyzer is silent, it sent no error frame.
- Candidates much slower than the bus (10k, sometimes 20k to 50k, for a 500k or 1M bus) are QUIET instead of REJECT: seen with a long bit time, a short fast frame is not taken for a start of frame, so the controller flags no error. Each such step costs the full 500 ms window; this is why detection takes longer for fast buses. Possible improvement later: start the scan at the last locked or most common rate.
- 1 Mbit/s works on the bench with the HSI-based 80 MHz clock (room temperature).
- 7765 `F` lines were printed during the 62 s run at 115200 baud; with the blocking UART many more frames were lost as FIFO overruns. The link speed and capture are plan Tasks 6 and 7.

## C5: bench ACK mode (2026-11-30) - pass

Firmware with `APP_BENCH_ACK 1`. Pi: `cangen can0 -g 10 -i -I 0C0 -L 8` (random data, `-i` keeps going while nobody acknowledges), 7 s per rate, alternating 500k and 250k, 5 rates.

```
B 1.0 BENCH_ACK
S 500000 OK 9 3
L 500000 2270
U errors 1          (Pi switched to 250k)
S 250000 OK 9 3
L 250000 1514
U errors 1          (Pi switched to 500k)
L 500000 2014
U errors 1
L 250000 1514
U errors 1
L 500000 1517
U silence 0         (Pi stopped)
```

- The simulated network flows after the lock: 2713 `F` lines with 2698 different data payloads (cangen random data), instead of one frame repeated as in real-bus mode.
- Pi after 7 s at each rate: state ERROR-ACTIVE, tx_packets 559 then 1117, tx_errors stays at 26 (the unacknowledged attempts before the first lock).
- Cost of a rate change: 1 error frame each time, measured on 4 changes. The design limit was 2, so the CAN error (SCE) interrupt is not needed.
- `APP_BENCH_ACK` stays 0 in the repository (design section 4: a board flashed for a real bus must never drive it); set it to 1 for the Pi bench.

## C6: interrupt capture, ring buffer, microsecond timestamps (2026-11-30) - pass

CubeMX: CAN1 RX0 and USART2 global interrupts enabled (`.ioc`, two NVIC lines; code regenerated by STM32CubeMX in script mode; only `stm32l4xx_it.c/h` and `stm32l4xx_hal_msp.c` changed, `main.c` USER CODE kept). The RX FIFO0 interrupt stamps each frame with the DWT cycle counter and pushes it into a 256-frame ring buffer; the main loop pops, converts the stamp to 64-bit microseconds and reports it.

Host tests (Pi gcc): `test_ringbuf` 288 checks pass (order, index wrap after 600 items, full queue counted as a drop, 53 s counter wrap, earlier stamp converted after a newer "now", 300 s run). Mutation "allow one item too many" caught (3 failures).

Bench (bench ACK build, Pi at 500 kbit/s):

```
F 6778242 18DAF110 1 11      cansend can0 18DAF110#11   (extended id, 8 hex digits)
F 6785146 123 0 R            cansend can0 123#R         (remote frame)
F 6785452 7FF 0 -            cansend can0 7FF#          (data frame, dlc 0)
F 6785931 1A0 8 8207856E72E8945A   cangen, timestamps in microseconds
```

- The extended frame appears 36 times, 182 us apart: after 4 s without traffic the analyzer had reported `U silence 0` and returned to silent scanning, so nobody acknowledged and the Pi retransmitted it until the new lock. Each retransmission is a real frame and is reported.
- 861 frames of the 1A0 burst were printed, out of about 3000 sent: the 115200-baud blocking UART cannot keep up; the frames that did not fit are counted as ring-buffer drops (reported by the `H` line, plan Task 8). Plan Task 7 raises the link speed.

## C7: host link speed and non-blocking output (2026-11-30) - pass

### Speed of the ST-LINK virtual COM port

Temporary firmware sending numbered lines `T <n>` as fast as possible; `tools/serial_rate_check.ps1` counts lines, gaps and throughput over 8 s.

| Baud | Throughput | Lost (PC reader every 50 ms) | Lost (reader every 10 ms, 2 runs) |
|---|---|---|---|
| 921 600 | 75 kB/s | 1.7 % | - |
| 1 000 000 | 81 kB/s | 1.8 % | 3.9 %, 2.0 % |
| 2 000 000 | 137-141 kB/s | 13 % | 2.7 %, 2.6 % |
| 4 000 000 | nothing received (not supported by the ST-LINK) | - | - |

- Losses come in one or two bursts per run, about the same size at 1 and 2 Mbaud, and polling the port 5 times faster cut the 2 Mbaud loss from 13 % to 2.7 %: the remaining bursts point to pauses of the PC reader (PowerShell), not to the link. Evidence, not proof. The dashboard must read the port in a dedicated thread.
- Chosen: **2 Mbaud** (exact divisor of 80 MHz), about 138 kB/s, i.e. about 3800 frame lines/s. A fully loaded 500 kbit/s bus (about 4500 frames/s) does not fit; the excess is counted as `link_drop`. USB CDC is the planned fix.

### Non-blocking output

`host_link`: 4 KB TX ring buffer sent by interrupt (`HAL_UART_Transmit_IT` on contiguous chunks, chained in the TX-complete callback); a line that does not fit is dropped whole and counted. The speed is set in `main.c` USER CODE `USART2_Init 2`, over CubeMX's 115200.

Bench (bench ACK build, Pi at 500 kbit/s, `cangen can0 -g 1 -I 1A0 -L 8` for 10 s):

```
Pi frames sent during the burst:      9444
well-formed F lines received for 1A0: 9444
malformed lines from the new firmware: 0
```

No frame lost at about 950 frames/s (the blocking 115200-baud output of C6 lost about 70 % of a similar burst).

## C8: health line and validation run A, real-bus mode (2026-11-30) - pass

`H <rx_total> <fifo_ovr> <ring_drop> <link_drop> <rec> <tec>` once per second. Firmware exactly as committed (`APP_BENCH_ACK 0`, 2 Mbaud). Pi: one held frame per rate at 125k, 250k, 500k, 1M (8 s each), bus off 10 s, 83.333k 10 s.

- Locks: `L 125000 859`, `L 250000 1502`, `L 500000 2501`, `L 1000000 3001`; `U errors 0` at each rate change (silent, no error frame sent); `U silence 0` then `N` with the bus off; `X` at every cycle at 83.3k; no false lock.
- 28157 `F` lines, 54 `H` lines, 0 malformed lines.
- Losses visible: at 1 Mbit/s the unacknowledged Pi repeats its frame about 7000 times per second, more than the 2 Mbaud link carries (about 3800 lines/s). Last health line: `H 60155 0 15815 32008 0 0`: 60155 frames captured, **0 FIFO overruns** (the RX interrupt keeps up at 1 Mbit/s), 15815 frames dropped in the ring buffer and 32008 lines dropped by the link, all counted.

## C9: validation run B, bench ACK mode under load (2026-11-30) - pass

Firmware built with `APP_BENCH_ACK 1` (the repo keeps 0), 2 Mbaud. Pi: one held frame at 500k, then `cangen -g 0 -i` (as fast as the Pi can send, 8-byte frames, ID 1A0) for 10 s, then 5 s of traffic (ID 2F0, every 5 ms) at 250k, 500k, 250k.

- Maximum load at 500 kbit/s: the Pi sent **20080 frames** in 10 s (counter of `ip -statistics`); the analyzer printed **20080** `F ... 1A0 8 ...` lines. Health counters stayed `0 0 0 0 0` (no FIFO overrun, no ring drop, no link drop, REC and TEC 0). Smallest gap between two frames: 438 us, about 2000 frames/s, so roughly half the bus capacity: the limit is the Pi's MCP2515 over SPI, not the analyzer.
- Rate changes: each change costs **one error frame** (`U errors 1`), then the scan locks again: `L 250000 1502`, `L 500000 2501`, `L 250000 1503`. Frames sent during the re-scan are not printed (the expected cost of bench ACK mode).
- End of run: Pi down, `U silence 0`, then the scan cycles with QUIET at every rate.
- 22090 lines, 0 malformed.

## C10: fixes after the final review (2026-11-30) - pass

An independent review of the whole firmware found two issues, both reproduced by a host test before the fix:

- A heartbeat bus (one frame every 1.05 s at 250k) never locked and was reported as `X`. Fix: each clean frame extends the confirmation time, and clean frames win over rejects at the end of a cycle. Test `test_one_second_bus_locks`.
- A frame queued just before a candidate change could count for the new rate and print a wrapped step time (`4294967 ms`). Fix: an epoch number from `can_hw_start` stored with each frame; frames from an older epoch are ignored; the step time never wraps. Test `test_stale_frames_ignored` (a mutation removing the guard printed `1271310219 ms`).
- Host tests: 482 checks, 0 failures. Bench regression (real-bus mode, same sequence as C8): `L 125000 875`, `L 250000 1502`, `L 500000 2501`, `L 1000000 3001`, `N` with the bus off, `X` at 83.3k, 0 malformed lines.
- A sparse bus cannot be produced on this bench: the Pi alone repeats an unacknowledged frame without pause, so the heartbeat case rests on the host test.

## D1: dashboard and ECU network against the analyzer (2026-11-30) - pass

Analyzer in bench ACK mode; Pi running `tools/pi/ecusim`; PC running `tools/dashboard/server.py`. Bus truth = SocketCAN echo of each frame the Pi really transmitted (checked first: analyzer not acknowledging, 12 frames queued, 0 echoed; acknowledging, 12 queued, 12 echoed).

- Normal driving at 500k (about 160 frames/s): every frame on the bus matched an analyzer frame.
- 10 live rate changes 500k/250k: 6363 frames on the bus, 6363 matched, 0 missed, 0 unexpected; each change costs one error frame and a re-scan (250k in 1.5 s, 500k in 2.0-2.5 s). Also 83.3k gives "unknown rate", 1M locks in 2.6 s.
- Extra load 2000 frames/s: 2037 frames/s on the bus, 2036 frames/s seen. Babbling idiot: the bus saturates at about 2100 frames/s (the Pi's limit, as in C9); the engine and brake frames are starved and the cluster lights both lamps.
- Whole session: 23188 frames on the bus, 23188 matched; analyzer health `0 0 0 0 0` (no overrun, no drop).
- Found and fixed on the way, each with evidence from a trace of both streams: (1) a frame on the wire when the Pi takes can0 down reaches the analyzer but its echo is lost: the simulator now drains its queue before a rate change (unexpected frames went from 6 in 28 changes to 0 in 22); (2) resetting the counters dropped the analyzer copy of frames whose Pi copy was a few ms behind, which showed as "missed": the reset now keeps frames in flight (test `test_reset_keeps_frames_in_flight`).

## C11: system clock from the ST-LINK MCO (HSE bypass) (2026-12-03) - pass

The 80 MHz system clock now comes from the 8 MHz MCO of the ST-LINK (HSE bypass on PH0, PLL 8 MHz x 20 / 2) instead of the internal HSI oscillator (about +-1 %, borderline for CAN at 1 Mbit/s). Changed in the `.ioc` and regenerated by CubeMX; only `SystemClock_Config` changed.

- Registers read over SWD after flashing: `RCC_CR = 0x03070063` (HSEON, HSERDY, HSEBYP set, HSI off, PLL locked), `RCC_CFGR = 0x0000000F` (system clock = PLL), `RCC_PLLCFGR = 0x01001403` (source HSE, M 1, N 20, R 2).
- Bench (bench ACK build, dashboard): rate changes lock as before (1M in 3.0 s, 250k in 1.5 s, 500k in 2.5 s); 2108 frames/s under extra load; 16131 frames on the bus, 16131 caught, 0 missed, 0 extra; health 0 overruns, 0 drops, REC 0, TEC 0; no malformed serial line on the new clock.

## C12: auto-baud by measuring the bit time (2026-12-03) - pass

Firmware with the measuring phase (bench ACK build); the Pi simulator switched through every rate its 12 MHz MCP2515 can produce; raw lines recorded by the dashboard trace.

| Bus | `M` line (bit ns, rate, edges) | Lock | Scan alone (C4, C8) |
|---|---|---|---|
| 1 Mbit/s | `M 1000 1000000 254` | `L 1000000 3` (3 ms) | 3001 ms |
| 500 kbit/s | `M 2000 500000 256` | `L 500000 5` | 2501 ms |
| 250 kbit/s | `M 4000 250000 256` (x2) | `L 250000 17` | 1502 ms |
| 125 kbit/s | `M 7999 125012 256` (x2) | `L 125000 31` | 859 to 1021 ms |
| 100 kbit/s | `M 9999 100008 256` (x2) | `L 100000 44` | 1023 ms |
| 83.3 kbit/s | `M 11999 83339 256` (x2) | `L 83333 47` | never (`X`) |
| 50 kbit/s | `M 19999 50002 256` (x2) | `L 50000 75` | about 1 s |
| 33.3 kbit/s | `M 29998 33335 256` (x2) | `L 33333 102` | never (`X`) |

- Every measured rate within 0.1 % of the Pi's rate (the Pi's own rounding included). "x2": the first confirmation failed (below) and the second succeeded.
- After the lock at 83.3 kbit/s: 65314 frames on the bus, 65314 caught, 0 missed, 0 extra.
- First run, two problems found and fixed with a failing host test first: (1) the Pi repeats one unacknowledged frame; with no `1010` in it the shortest interval is 3 bits and the estimate failed (50k, 83.3k): the estimator now tries a 2 to 5-bit shortest interval (`test_three_bit_minimum_found`, `test_single_repeated_frame`); (2) right after a rate change the lone Pi damages its frames with active error flags until it turns error-passive, so the first confirmation saw form errors: a failed confirmation now measures again, 3 tries (`test_confirm_retries_measure`, `test_confirm_gives_up_after_three`).
- Mutations caught: no consistency check (a 3-bit-minimum bus read as 333 kbit/s instead of 500k); locking without confirmation (4 checks fail).
- Host tests: 603 checks (bitrate_meter 34, bit_timing 139, host_link_format 24, autobaud 118, ringbuf 288), 0 failures.
- Seen on the way, not caused by this change: with the babbling node at 1 Mbit/s the line rate exceeds what the ST-LINK USB bridge forwards (about 138 kB/s, C7) and the bridge drops bytes inside lines; the dashboard counts them as malformed lines (99). The firmware cannot see these losses.

## C13: measured auto-baud in REAL_BUS mode, any rate (2026-12-04) - pass after two fixes

Default build (`APP_BENCH_ACK 0`: always silent, never acknowledges). The Pi simulator was set from the dashboard (new "set the bus speed" field) to each rate below, 12 s each; raw lines from the dashboard trace. Nobody acknowledges the Pi, so it repeats one frame back to back (active error flags until it turns error-passive): the analyzer measures and confirms on that repeated frame. The Pi reports the rate its MCP2515 really runs (`ip -details`), shown on the dashboard next to the analyzer's measurement.

| Set on the Pi | Pi really runs | `M` line (bit ns, rate) | Lock |
|---|---|---|---|
| 1 Mbit/s | 1 000 000 | `M 1000 1000000` | `L 1000000 3` |
| 700 000 (out of the chip's reach) | 666 666 | `M 1500 666667` | `L 666666 4` |
| 500 kbit/s | 500 000 | `M 2000 500000` | `L 500000 9` |
| 300 kbit/s | 300 000 | `M 3333 300047` | `L 300751 9` (nearest rate the STM32 can make: +0.25 %) |
| 250 kbit/s | 250 000 | `M 4000 250000` | `L 250000 14` |
| 125 kbit/s | 125 000 | `M 7999 125012` (x2) | `L 125000 34` |
| 100 kbit/s | 100 000 | `M 9999 100008` (x2) | `L 100000 39` |
| 83 333 | 83 333 | `M 11999 83339` (x2) | `L 83333 48` |
| 62 500 | 62 500 | `M 15999 62503` (x2) | `L 62500 63` |
| 50 kbit/s | 50 000 | `M 19999 50002` (x2) | `L 50000 79` |
| 47 619 | 47 619 | `M 20999 47621` (x2) | `L 47619 77` |
| 33 333 | 33 333 | `M 29998 33335` (x2) | `L 33333 111` |
| 20 kbit/s | 20 000 | `M 49998 20001` (x2) | `L 20000 199` |
| 10 kbit/s | 10 000 | `M 99995 10001` (x2-3) | `L 10000 385` |

- Every rate locked by measurement, each change announced by `U errors 0` (a silent analyzer sees no error frame from an error-passive node). Every measurement within 0.02 % of the Pi's real rate. "x2": the first confirmation saw a form error (the Pi's active error flags right after its restart, as in C12) and the second succeeded.
- Last run: 278 952 frame lines and 197 health lines in 3 min, 0 malformed lines, no health line missing.
- **Fix 1, firmware (found by this run).** First run: at 666k and 1M the PC received nothing for 12 s, then the late lines arrived when the bus changed. Read over SWD during a 1M flood: host link `busy = 0`, 4063 bytes queued, USART2 `CR1 = 0x0D` (TX interrupt off), `head`/`tail` frozen while `rx_total` grew 4300/s. Cause: `app_loop` emptied the ring buffer in an unbounded loop; with frames arriving faster than it formatted them it never left the loop, so `host_link_pump()` (the only restart of an idle UART), the health line and `autobaud_poll()` never ran. Fix: at most 16 frames per pass (`FRAMES_PER_PASS`). Test `tests/test_app.c` (a fake flood: one new frame per written line): first pump after 20 002 lines before the fix, after 16 lines with it; a mutation back to an unbounded loop fails 3 checks.
- **Fix 2, dashboard reader.** Second run: the firmware now sent every line (`link_drop` 0) but the dashboard trace had lines with 64-byte holes (whole USB packets lost), which swallowed the `U`/`M`/`L` lines of one change. A raw read of COM10 in PowerShell during the same flood: 27 836 frame lines, 0 bad: the ST-LINK bridge carried 100 kB/s fine. Cause: pyserial `readline()` reads one byte per call and the Windows driver keeps 4 kB. Fix: read everything waiting at once (`LineSplitter`, 4 tests) with a 1 MB driver buffer. Under the same flood afterwards: 53 310 frame lines, 0 bad.
- **Limit found (not fixed).** The Debug build (`-O0`) takes about 2 800 frames/s from the ring. A lone unacknowledged node at 1 Mbit/s produces about 7 250 frames/s, so `ring_drop` grows by about 4 400/s; at 666k about 2 000/s; at 500k and below, no loss. The losses are counted, and the dashboard now says "losing N frames/s" instead of "capturing every frame". A real network at that load is unusual; an optimised build is the next thing to measure.
- Host tests: 609 checks in C (new: `test_app` 6), 62 Python tests (dashboard 40, Pi 22), 0 failures.

## Pending

- Hardware CAN-FD analyzer (STM32G4) and a KiCad board (ARCHITECTURE.md roadmap step 8).
