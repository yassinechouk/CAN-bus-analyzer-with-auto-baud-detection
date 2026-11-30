# Dashboard and ECU network simulation: design (projects B and C)

Date: 2026-11-30. Status: approved direction from the conversation; builder's calls are marked.

## Intent

A personal test bench view. The Raspberry Pi 5 simulates a small car network of ECUs that react to each other; the STM32 analyzer finds the bit rate by itself and reports what it sees; a dashboard on the PC shows, side by side, what is really on the bus and what the analyzer saw, and lets the user change the bit rate and watch the analyzer re-scan live.

Goals: dynamic network (reactions, sleep/wake, faults, variable load); manual bit-rate change; live scan view; a check of the analyzer against the truth. Non-goals: a production tool, multi-user access, CAN-FD, a DBC editor. Anti-goal: a dashboard that hides losses: every frame the analyzer missed must be visible and explained.

## Architecture

```
 Pi 5 (Ubuntu)                         PC (Windows)                         Browser
 ecusim (Python, root)   TCP 5555     server.py (Python)   HTTP 8080 (SSE)  index.html
  ECU model  -> can0  ------------>    Pi client  ----------------------->   panels
  echo of own frames = bus truth       Serial COM10 2 Mbaud <- STM32 lines
```

- **Bus truth** *(builder's call)*: the Pi socket receives the echo of each of its own frames only once the frame was really transmitted (acknowledged). Measured: analyzer in real-bus mode (no ACK) 12 queued, 0 echoed; bench ACK mode 12 queued, 12 echoed. So the echo stream is exactly what went on the wire.
- The analyzer must run the **bench ACK build** (`APP_BENCH_ACK 1`): the Pi is otherwise the only node and nothing would acknowledge its frames.

## The ECU network (project B), `tools/pi/ecusim`

Five ECUs, 11-bit identifiers, byte 7 of each frame is an alive counter (makes every frame unique for the comparison):

| ID | Message | ECU | Period | Content |
|---|---|---|---|---|
| 0x0C0 | EMS_Engine | engine | 10 ms | rpm, throttle, coolant, torque, running/torque-reduction/limp |
| 0x1A0 | ABS_Speed | brakes | 20 ms | vehicle speed, brake pressure, ABS active, brake lamp |
| 0x1F0 | TCU_Gear | gearbox | 50 ms | gear, limp |
| 0x3B0 | BCM_Body | body | 100 ms | ignition, doors, pedals (driver inputs), door chime |
| 0x420 | IPC_Cluster | cluster | 200 ms | warning lamps, displayed speed |
| 0x500+n | NM | each ECU | 500 ms | network management: node, bus request |
| 0x050 | BABBLE | fault | as fast as possible | babbling-idiot fault |
| 0x600-0x60F | LOAD | load | adjustable | background load |

Reactions: each ECU decodes only frames that really went on the bus (echo), like a real ECU. Throttle -> engine rpm and torque -> ABS speed -> gear; hard brake -> ABS active -> engine torque reduction; door open while moving -> chime; missing ECU (no frame for 0.5 s) -> cluster lamp, gearbox limp (no speed) or engine rpm limit (no gearbox). Sleep/wake *(builder's call, simplified AUTOSAR NM)*: an ECU stays awake while some node requests the bus (ignition on, door activity), then 2 s of ready-sleep, then silence; an NM frame with the request bit wakes the others up. *(changed while building)* NM frames are sent only while requesting: with "any frame wakes up", ECUs falling asleep a few ms apart woke each other forever. Ignition off therefore makes the bus go quiet and the analyzer reports `U silence` then `N`.

Driver: manual (ignition, doors, throttle, brake) or an automatic drive cycle (idle, accelerate, cruise, brake to stop). Faults: kill any ECU, corrupt engine rpm, babbling idiot, background load 0-3000 frames/s. Bit rate: 50k, 100k, 125k, 250k, 500k, 1M, 83.3k (not in the analyzer table) or bus off.

## Dashboard (project C), `tools/dashboard`

- `server.py`: reads the analyzer lines, connects to the Pi, matches truth against analyzer frames, serves the page and a Server-Sent Events stream (snapshot every 100 ms), forwards commands to the Pi.
- Rate change *(found on the bench)*: the simulator stops sending and waits until every queued frame is echoed (at most 200 ms) before taking can0 down; a frame on the wire at that instant reaches the analyzer but its echo is lost, which showed as an "unexpected" frame.
- Comparison *(builder's call)*: per identifier, frames are matched by data (alive counter makes them unique). A truth frame not seen within 1.5 s is **missed** (split into "while scanning" and "while locked"); an analyzer frame with no truth is **unexpected**; an analyzer frame equal to the last matched one is a **repeat** (retransmission of an unacknowledged frame, seen during the scan).
- Panels: links, bit-rate buttons, live scan strip (9 rates: REJECT/QUIET/OK/LOCKED), analyzer events, health counters, ECU cards with signals and sleep state, driver and fault controls, truth-vs-analyzer table per identifier, both frame streams.
- Dependencies: Python standard library plus pyserial on the PC; standard library only on the Pi (no internet there). No front-end framework or CDN: one HTML, one JS, one CSS file.

## Left to the builder

Visual layout, colours, exact physics constants, update rates of the page.
