# Bench dashboard and ECU network simulation

The Raspberry Pi simulates a small car network; the STM32 analyzer finds its bit rate and reports every frame; a page on the PC shows both side by side and checks the analyzer against what really went on the bus. Design: [superpowers/specs/2026-11-30-dashboard-design.md](superpowers/specs/2026-11-30-dashboard-design.md).

```
 Pi 5: tools/pi/ecusim  --TCP 5555-->  PC: tools/dashboard/server.py  --HTTP 8080-->  browser
 can0 (MCP2515)                         COM10 2 Mbaud <-- STM32 analyzer
```

![Dashboard overview](img/dashboard.png)

## Setup (once)

1. Flash the analyzer with the **bench ACK build**: set `APP_BENCH_ACK` to 1 in `Core/Inc/app.h`, build, flash. On this bench the Pi is the only other node; without the analyzer's acknowledgement no frame would ever complete.
2. PC Python environment (pyserial is the only dependency):
   ```
   python -m venv tools\dashboard\.venv
   tools\dashboard\.venv\Scripts\python -m pip install -r tools\dashboard\requirements.txt
   ```
   If pip fails with `CERTIFICATE_VERIFY_FAILED` (the Espressif Python on this PC has no certificate store), download `pyserial-3.5-py2.py3-none-any.whl` from PyPI with a browser or `curl`, check its SHA-256 on the PyPI page, and `pip install` the file.
3. The Pi needs nothing beyond Python 3 (standard library only; it has no internet).

## Run

```
.\tools\dashboard\run.ps1
```

It copies `tools/pi` to the Pi, asks for the Pi sudo password (needed to change the bit rate; it is not stored), starts the simulator, starts the server and opens http://127.0.0.1:8080. Stop with Ctrl+C. To restart only the PC side: `run.ps1 -NoPi`.

## Demo mode (no hardware)

```
.\tools\dashboard\run.ps1 -Demo
```

The PC simulates the whole bench: the same ECU model as the Pi, and a stand-in analyzer that answers with the real text protocol (scan slowest first, QUIET far below the bus speed, ERROR near it, lock at the bus speed, then every frame). Its lines go through the same parser and comparison as the real ones; a **DEMO** lamp in the header says so. Useful for working on the page, or for showing the project without the bench.

## The page

One dark instrument face, read from top to bottom. Colours carry meaning: **amber** = the bus and what you set, **green** = healthy or matched, **red** = a fault or a real loss.

| Zone | What it shows |
|---|---|
| The bus | The bus speed set on the Pi (large), the analyzer's state (locked / searching / no traffic / unknown speed) and "frames caught" against the frames really sent. The tuning dial: the needle sweeps the 9 speeds during a scan; under each speed, what the analyzer found there (QUIET, ERROR, LOCKED). The keys under it change the bus speed (83.3k and 33.3k are not among the 9 table speeds: the analyzer finds them by measuring the bit time and the dial shows a MEASURED marker where they fall; OFF switches the bus off). |
| The car | Rpm and speed gauges, gear, coolant, the cluster's warning lamps, and the five ECUs with their state (awake, asleep, killed, limp...) and a KILL / REVIVE button. Driver and faults: ignition, automatic drive, throttle and brake pedals (drag them), doors (click them on the car), impossible rpm, babbling node, extra load. |
| The capture | The analyzer's own counters (FIFO overruns, ring and link drops, REC, TEC, bad lines) and "what happened": analyzer events, Pi messages and your actions in plain sentences. |
| Folded | Frames side by side (on the bus / caught by the analyzer) and the per-message check with recent losses and "reset the counters". |

**How the comparison works.** The Pi reports a frame only when its controller confirms the transmission (the SocketCAN echo), so the "on the bus" list is exactly what went on the wire. Each frame carries an alive counter, so a frame is matched with the analyzer's copy by identifier and data. A frame on the bus that the analyzer did not report within 1.5 s is *missed* (counted separately while scanning and while locked); a frame from the analyzer that never was on the bus is *unexpected*; the analyzer reporting the same frame again is a *repeat* (the retransmission of a frame nobody acknowledged yet, seen during the scan).

![Auto-baud scan locked at 1 Mbit/s](img/scan-locked.png)

## What to try

- Ignition on and the automatic drive cycle: rpm, speed and gears move; the analyzer locks.
- Change the rate: the analyzer loses the lock (one error frame), scans, and locks on the new rate; the ECUs lose each other for that time and the cluster lights its lamps.
- 83.3k or 33.3k: speeds outside the table, found by measuring the bit time in about 0.1 s. Bus off: no traffic, the measurement fails and the scan ends in "no traffic".
- Kill the brakes ECU: gearbox in limp mode, ABS lamp. Babbling idiot: the other ECUs are starved off the bus.
- Ignition off: the network goes to sleep after 2 s and the analyzer loses the lock on silence.

## Tests

```
cd tools\pi;        python -m unittest discover -s tests     # ECU model, 19 tests
cd tools\dashboard; python -m unittest discover -s tests     # parser, scan tracker, comparison, 18 tests
```
