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

## The page

| Panel | What it shows |
|---|---|
| Bus bit rate | The rate set on the Pi, buttons to change it (50k to 1M, 83.3k which is not in the analyzer table, bus off), and the analyzer's status. |
| Auto-baud scan | The 9 candidate rates, coloured as the analyzer tests them: REJECT (error), QUIET (nothing heard), OK (clean frames), LOCKED. The rate being tested blinks. Below: lock, loss, no-traffic and unknown-rate events. |
| Analyzer vs bus truth | Frames per second on both sides, matched frames, losses, the analyzer's own health counters (`H` line), one row per identifier, and the list of recent losses with their data. |
| ECU network | Engine, brakes, gearbox, body, cluster: their signals, awake/asleep, warning lamps. "kill" silences an ECU. |
| Driver, faults and load | Ignition, automatic drive cycle, throttle, brake, doors; impossible rpm, babbling idiot, extra load up to 3000 frames/s. |
| Frame lists | Last frames on the bus (Pi) and seen by the analyzer, decoded. |

**How the comparison works.** The Pi reports a frame only when its controller confirms the transmission (the SocketCAN echo), so the "on the bus" list is exactly what went on the wire. Each frame carries an alive counter, so a frame is matched with the analyzer's copy by identifier and data. A frame on the bus that the analyzer did not report within 1.5 s is *missed* (counted separately while scanning and while locked); a frame from the analyzer that never was on the bus is *unexpected*; the analyzer reporting the same frame again is a *repeat* (the retransmission of a frame nobody acknowledged yet, seen during the scan).

![Auto-baud scan locked at 1 Mbit/s](img/scan-locked.png)

## What to try

- Ignition on and the automatic drive cycle: rpm, speed and gears move; the analyzer locks.
- Change the rate: the analyzer loses the lock (one error frame), scans, and locks on the new rate; the ECUs lose each other for that time and the cluster lights its lamps.
- 83.3k: the analyzer reports an unknown rate. Bus off: no traffic.
- Kill the brakes ECU: gearbox in limp mode, ABS lamp. Babbling idiot: the other ECUs are starved off the bus.
- Ignition off: the network goes to sleep after 2 s and the analyzer loses the lock on silence.

## Tests

```
cd tools\pi;        python -m unittest discover -s tests     # ECU model, 19 tests
cd tools\dashboard; python -m unittest discover -s tests     # parser, scan tracker, comparison, 18 tests
```
