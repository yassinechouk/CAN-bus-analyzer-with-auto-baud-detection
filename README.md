# Standalone CAN bus analyzer with auto-baud detection

![The bench: NUCLEO-L476RG with its CAN transceiver on the left, Raspberry Pi 5 with the CAN HAT on the right, joined by a twisted pair](docs/img/bench.jpg)

*The prototype. Left: the analyzer, a NUCLEO-L476RG wired to an SN65HVD230 transceiver (blue board). Right: the second node, a Raspberry Pi 5 with the Waveshare CAN HAT. The CAN bus between them is the orange and yellow twisted pair (CANH, CANL). The USB cable carries the analyzer's output to the PC; the yellow Ethernet cable links the Pi to the PC for the dashboard.*

A passive CAN analyzer on an STM32L476RG (NUCLEO-L476RG) that finds the bus bit rate by itself and captures frames with microsecond timestamps. It listens in silent mode while it scans, so it never disturbs the bus, and every frame it cannot keep up with is counted, never lost silently.

**Status:** firmware complete and measured on the bench (project A). An ECU network simulation on the Raspberry Pi (project B) and a live dashboard that checks the analyzer against the bus truth (project C) are working: see [docs/DASHBOARD.md](docs/DASHBOARD.md).

## Live bench dashboard

The Raspberry Pi simulates a small car network (engine, brakes, gearbox, body, cluster); the dashboard changes the bus bit rate and shows the analyzer finding it again, and checks every frame the analyzer reports against what really went on the bus ([docs/DASHBOARD.md](docs/DASHBOARD.md)). Without hardware, `.\tools\dashboard\run.ps1 -Demo` simulates the whole bench on the PC.

**The bus was just switched to 83.3 kbit/s, a speed outside the analyzer's table:** the analyzer timed the edges on the bus, measured one bit = 11.999 µs, confirmed it with 3 clean frames and locked in 47 ms. Every frame sent since was caught.

![Bit time measured: 83.3 kbit/s locked in 47 ms](docs/img/measured.png)

**Any speed, set by hand:** type a speed (allowed: 5 000 to 1 000 000 bit/s) and the Pi runs the nearest one its CAN chip can make. Here 700 000 was asked; the chip makes 666 666; the analyzer measured 666 667 bit/s (one bit = 1.500 µs) and locked in 6 ms. The measurement shows what is really on the wire, not what was asked.

![700k asked, 666 666 on the wire, 666 667 measured](docs/img/set-speed.png)

**Bench ACK or real-bus build?** "Frames caught" compares the analyzer with the frames the Pi confirms it sent. The Pi confirms a frame only when another node acknowledges it, and on this bench the analyzer is the only other node. With the bench ACK build (`APP_BENCH_ACK 1`) the analyzer acknowledges once locked: every frame is compared, as above. With the default real-bus build it only listens. The Pi then gets no ACK, confirms nothing and repeats the same frame without end. The analyzer still measures the speed and sees every repeat, so the page shows "Frames seen" and "no comparison in REAL_BUS mode" instead of a comparison. This is expected and not a fault. On a real network the other nodes acknowledge.

**When there is nothing to measure,** it falls back to scanning its 9 speeds slowest first. Here the scan locked on 1M: 500k and 800k were rejected at the first bus error, 1M locked after 3 clean frames, 3.0 s in total; every frame sent since was caught.

![Auto-baud scan locked at 1 Mbit/s](docs/img/scan-locked.png)

**The whole panel:** the bus on top, the car in the middle (gauges, warning lamps, the five ECUs, driver and fault controls), the analyzer's health and a plain-language log of what happened at the bottom; frame lists and the per-message check are folded away.

![Dashboard overview](docs/img/dashboard.png)

**Fault injection:** the brakes ECU is killed; the gearbox, with no more speed, goes to limp mode (gear 3) and the cluster lights the ABS lamp.

![Brakes ECU killed](docs/img/faults.png)

## What it does

- **Auto-baud by measuring the bit time:** TIM4 timestamps the falling edges of the bus on the CAN receive pin itself (PB8 doubles as TIM4_CH3). Intervals between falling edges are whole numbers of bits; the shortest one (2 bits, or 3 to 5 when the traffic has no `1010` pattern) gives the bit time, so any rate from 5 kbit/s to 1 Mbit/s is found in milliseconds. The measured rate is then confirmed with 3 clean frames in silent mode before locking, so a wrong measurement can never lock.
- **Fallback scan:** if the measurement fails, the analyzer scans 9 standard rates (10k to 1M) slowest first: rejected at the first bus error, locked after 3 clean frames. It measures again by itself when the rate changes or the bus goes quiet for 2 s.
- **Capture:** CAN RX interrupt, cycle-counter timestamp, 256-frame ring buffer, 64-bit microsecond time.
- **Output:** one text line per event over the ST-LINK virtual COM port at 2 Mbaud, never blocking the capture.
- **Two modes:** `REAL_BUS` (always silent, the default) and `BENCH_ACK` (acknowledges frames after lock, for a bench where the analyzer is the only other node).

## Measured results (details in [docs/MEASUREMENTS.md](docs/MEASUREMENTS.md))

| Test | Result |
|---|---|
| Lock time, measured | 1M: 3 ms, 500k: 5 ms, 250k: 17 ms, 125k: 31 ms, 100k: 44 ms, 50k: 75 ms (the scan alone: 1 to 3 s) |
| Rates outside the table | 83.3k locked in 47 ms, 33.3k in 102 ms (the scan alone reported `X`) |
| Wrong measurement | never locked: confirmed with 3 clean frames first, else measured again, then scan |
| Bus off | `N` (no traffic) |
| Maximum load, 500k, bench ACK | 20,080 frames sent by the Pi, 20,080 captured, 0 drops |
| Real-bus mode, 14 rates from 10k to 1M (incl. 47 619, 62 500, 666 666) | all locked by measurement, within 0.02 % of the Pi's real rate, 3 ms to 0.4 s |
| 1M flood (unacknowledged repeats) | 0 FIFO overruns; the Debug build takes about 2 800 frames/s, the rest counted as ring drops in `H` and shown on the dashboard |
| Rate change in bench ACK mode | 1 error frame, then the new rate is found again |
| Host tests | 609 checks in C (firmware logic), 62 tests in Python (simulator, dashboard), 0 failures |

## Hardware

- NUCLEO-L476RG with an SN65HVD230 transceiver on CAN1 (PB8 = RX, PB9 = TX). System clock 80 MHz from the ST-LINK's 8 MHz MCO (HSE bypass), not the internal RC oscillator.
- Second node: Raspberry Pi 5 with a Waveshare RS485 CAN HAT (MCP2515, 12 MHz crystal), SocketCAN `can0`.
- 120 Ω at each end of the bus (60 Ω measured between CANH and CANL).

## Output protocol

Serial port: ST-LINK VCP, 2,000,000 baud, 8N1, one line per event ending in `\r\n`.

| Line | Meaning |
|---|---|
| `B <version> <mode>` | boot |
| `S <rate> REJECT\|QUIET\|OK <ms> <detail>` | one scan step |
| `M <bit_ns> <rate> <edges>` | bit-time measurement (`M 0 0 <edges>` = failed, the scan follows) |
| `L <rate> <scan_ms>` | rate locked |
| `U <reason> <error_frames>` | lock lost (`errors` or `silence`) |
| `N` / `X` | no traffic / traffic at no known rate |
| `F <t_us> <id> <dlc> <data\|R\|->` | one frame (3 hex digits = standard id, 8 = extended, `R` = remote) |
| `H <rx_total> <fifo_ovr> <ring_drop> <link_drop> <rec> <tec>` | health, once per second |

## Build and flash

Open the project in STM32CubeIDE, build `Debug` and flash. To build the bench ACK mode, set `APP_BENCH_ACK` to 1 in `Core/Inc/app.h`. Hand-written code lives in `Core/Src/*.c` modules and inside the `USER CODE` blocks of the generated files, so regenerating with CubeMX keeps it.

## Host tests

The logic that does not touch hardware is tested with gcc on a PC or the Pi, for example:

```
gcc -std=c11 -Wall -Wextra -Werror -ICore/Inc -Itests tests/test_autobaud.c tests/fake_can_hw.c Core/Src/autobaud.c Core/Src/bit_timing.c -o test_autobaud && ./test_autobaud
```

Each test file shows its own build command at the top.

## Documents

- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md): architecture, bit timing, roadmap
- [docs/MEASUREMENTS.md](docs/MEASUREMENTS.md): every bench test and its result
- [docs/DASHBOARD.md](docs/DASHBOARD.md): bench dashboard and ECU network simulation
- [docs/superpowers/specs/2026-11-30-analyzer-design.md](docs/superpowers/specs/2026-11-30-analyzer-design.md): firmware design
- [docs/superpowers/plans/2026-11-30-analyzer-firmware.md](docs/superpowers/plans/2026-11-30-analyzer-firmware.md): implementation plan
