# Standalone CAN bus analyzer with auto-baud detection

A passive CAN analyzer on an STM32L476RG (NUCLEO-L476RG) that finds the bus bit rate by itself and captures frames with microsecond timestamps. It listens in silent mode while it scans, so it never disturbs the bus, and every frame it cannot keep up with is counted, never lost silently.

**Status:** firmware complete and measured on the bench (project A). An ECU network simulation on the Raspberry Pi (project B) and a live dashboard that checks the analyzer against the bus truth (project C) are working: see [docs/DASHBOARD.md](docs/DASHBOARD.md).

## Live bench dashboard

The Raspberry Pi simulates a small car network (engine, brakes, gearbox, body, cluster); the dashboard changes the bus bit rate and shows the analyzer finding it again, and checks every frame the analyzer reports against what really went on the bus ([docs/DASHBOARD.md](docs/DASHBOARD.md)). Without hardware, `.\tools\dashboard\run.ps1 -Demo` simulates the whole bench on the PC.

**The bit rate was just changed to 1 Mbit/s:** the needle sweeps the 9 speeds slowest first (QUIET = nothing heard at that speed)...

![Auto-baud scan in progress](docs/img/scan.png)

**...and locks:** 500k and 800k were rejected at the first bus error, 1M locked after 3 clean frames, 3.0 s in total; every frame sent since was caught.

![Auto-baud scan locked at 1 Mbit/s](docs/img/scan-locked.png)

**The whole panel:** the bus on top, the car in the middle (gauges, warning lamps, the five ECUs, driver and fault controls), the analyzer's health and a plain-language log of what happened at the bottom; frame lists and the per-message check are folded away.

![Dashboard overview](docs/img/dashboard.png)

**Fault injection:** the brakes ECU is killed; the gearbox, with no more speed, goes to limp mode (gear 3) and the cluster lights the ABS lamp.

![Brakes ECU killed](docs/img/faults.png)

## What it does

- **Auto-baud:** scans 9 rates (10k, 20k, 50k, 100k, 125k, 250k, 500k, 800k, 1M), slowest first. A rate is rejected at the first bus error and locked after 3 clean frames. The analyzer re-scans by itself when the rate changes or the bus goes quiet for 2 s.
- **Capture:** CAN RX interrupt, cycle-counter timestamp, 256-frame ring buffer, 64-bit microsecond time.
- **Output:** one text line per event over the ST-LINK virtual COM port at 2 Mbaud, never blocking the capture.
- **Two modes:** `REAL_BUS` (always silent, the default) and `BENCH_ACK` (acknowledges frames after lock, for a bench where the analyzer is the only other node).

## Measured results (details in [docs/MEASUREMENTS.md](docs/MEASUREMENTS.md))

| Test | Result |
|---|---|
| Lock time | 125k: 0.86 s, 250k: 1.5 s, 500k: 2.5 s, 1M: 3.0 s |
| Unknown rate (83.3k) | reported as `X`, no false lock |
| Bus off | `N` (no traffic) |
| Maximum load, 500k, bench ACK | 20,080 frames sent by the Pi, 20,080 captured, 0 drops |
| 1M flood (unacknowledged repeats) | 0 FIFO overruns; ring and link drops counted in `H` |
| Rate change in bench ACK mode | 1 error frame, then the new rate is found again |
| Host tests | 477 checks, 0 failures |

## Hardware

- NUCLEO-L476RG with an SN65HVD230 transceiver on CAN1 (PB8 = RX, PB9 = TX).
- Second node: Raspberry Pi 5 with a Waveshare RS485 CAN HAT (MCP2515, 12 MHz crystal), SocketCAN `can0`.
- 120 Ω at each end of the bus (60 Ω measured between CANH and CANL).

## Output protocol

Serial port: ST-LINK VCP, 2,000,000 baud, 8N1, one line per event ending in `\r\n`.

| Line | Meaning |
|---|---|
| `B <version> <mode>` | boot |
| `S <rate> REJECT\|QUIET\|OK <ms> <detail>` | one scan step |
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
