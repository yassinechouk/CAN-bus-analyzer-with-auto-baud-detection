# Architecture: standalone CAN bus analyzer with auto-baud detection

Status: implemented and measured on the bench (see MEASUREMENTS.md, C1 to C9). Items still marked **planned** are extensions.

## 1. Goal

A small passive tool that is attached to a classic CAN bus whose bit rate is unknown. It must:

1. find the bit rate by itself without ever disturbing the bus,
2. decode and timestamp every frame it sees,
3. forward the frames to a PC without losing any, even at full bus load,
4. report bus statistics (frame rate, bus load, error counters).

Out of scope for the first version: transmitting frames, CAN-FD (planned as an extension on an STM32G4).

## 2. Hardware (test bench)

| Role | Board | CAN transceiver |
|---|---|---|
| Analyzer (device under development) | NUCLEO-L476RG (bxCAN, classic CAN) | SN65HVD230 module A |
| Traffic generator and reference (second node, also provides the ACK) | Raspberry Pi 5 (Ubuntu 24.04) + Waveshare RS485 CAN HAT (MCP2515 with 12 MHz crystal, SPI0 CE0, interrupt GPIO25, SocketCAN `can0`; CAN on screw terminals H and L, A/B is RS485 and unused) | transceiver on the HAT |

The two nodes are required: a lone transmitter gets no ACK and retransmits forever, and the analyzer itself never acknowledges (silent mode).

### Wiring

| Signal | Nucleo-L476RG | Raspberry Pi + CAN HAT |
|---|---|---|
| CAN TX to transceiver CTX | PB9 (D14), CAN1_TX | on the HAT (SPI to the MCP2515) |
| CAN RX from transceiver CRX | PB8 (D15), CAN1_RX | on the HAT |
| Supply | 3V3 | from the Pi |
| Ground | GND | GND (grounds of both boards tied together) |

Bus: CANH to CANH, CANL to CANL, one 120 Ω resistor between CANH and CANL at each end (the module on the Nucleo side, the HAT's termination on the Pi side; about 60 Ω measured across the bus when both are fitted).

Pi side: the HAT is enabled with a `dtoverlay=mcp2515-can0,...` line (oscillator value from the HAT manual) and driven with SocketCAN, for example `sudo ip link set can0 up type can bitrate 500000`, `cansend`, `cangen`, `candump` (can-utils).

PA11/PA12 are intentionally left free for native USB later.

## 3. System overview

```
 Raspberry Pi + CAN HAT                      NUCLEO-L476RG (analyzer)
 +----------------+                          +--------------------------------------+
 | cangen/        |                          | bxCAN (silent mode)                  |
 | candump        |                          |   -> RX FIFO / IRQ                   |
 | (SocketCAN)    |                          |   -> capture task + timestamp        |
 +-------+--------+                          |   -> ring buffer                     |
         |                                    |   -> host link (UART now, USB later) |
   [HAT transceiver]                          +------------------+-------------------+
         |                                                       |
         +================== CAN bus (CANH/CANL) ===========[SN65HVD230 A]
                                                                 |
                                                         PC (terminal now, SLCAN-compatible
                                                         tool later)
```

## 4. Firmware architecture (STM32L476RG)

Layers, from the hardware up. Each layer only talks to the one below it.

| Module | Responsibility |
|---|---|
| `can_hw` | Thin wrapper over the bxCAN (HAL): init, bit-timing registers, silent/loopback/normal modes, filters set to accept all, error flags and receive error counter |
| `bit_timing` | Table of candidate bit rates and the bit-timing parameters for each (prescaler, BS1, BS2, SJW); computes sample point |
| `autobaud` | State machine that selects the bit rate (section 5) |
| `capture` | RX interrupt: reads frames from the FIFO, attaches a timestamp, pushes them to the ring buffer |
| `ringbuf` | Lock-free single-producer/single-consumer buffer between interrupt and main loop; counts overruns |
| `stats` | Frame counter, bus-load estimate, error counters, dropped-frame counter |
| `host_link` | Sends frames to the PC (UART through the ST-Link virtual COM port first; USB CDC later) |
| `app` | Initialization and main loop |

Design rules:
- Interrupt handlers do the minimum (read, timestamp, enqueue). All formatting happens in the main loop.
- Anything that can lose data increments a counter, so loss is measurable instead of silent.

## 5. Auto-baud (done) detection

Method: **scan in silent (listen-only) mode**. In this mode the controller never drives the bus (no ACK, no error frames) but its error flags still update, so wrong bit rates can be tried safely. This follows the approach described in Koppe (2003), see references.

Bit timing (implemented in `Core/Src/bit_timing.c`): 80 MHz CAN clock (APB1, confirmed in CubeMX). Wherever the prescaler comes out as a whole number, 16 time quanta per bit, BS1 = 13, BS2 = 2, SJW = 1, sample point 87.5 %, and only the prescaler changes. 800 kbit/s cannot use 16 quanta (80 MHz / (800k x 16) = 6.25), so it uses 10 quanta (BS1 = 7, BS2 = 2, sample point 80 %, as CANopen recommends for that rate). The table is sorted from the slowest to the fastest rate, which is the auto-baud scan order.

| Bit rate | Prescaler | Quanta per bit | BS1 | BS2 | Sample point |
|---|---|---|---|---|---|
| 10 kbit/s | 500 | 16 | 13 | 2 | 87.5 % |
| 20 kbit/s | 250 | 16 | 13 | 2 | 87.5 % |
| 50 kbit/s | 100 | 16 | 13 | 2 | 87.5 % |
| 100 kbit/s | 50 | 16 | 13 | 2 | 87.5 % |
| 125 kbit/s | 40 | 16 | 13 | 2 | 87.5 % |
| 250 kbit/s | 20 | 16 | 13 | 2 | 87.5 % |
| 500 kbit/s | 10 | 16 | 13 | 2 | 87.5 % |
| 800 kbit/s | 10 | 10 | 7 | 2 | 80 % |
| 1 Mbit/s | 5 | 16 | 13 | 2 | 87.5 % |

(CANopen defines 8 quanta at 75 % for 1 Mbit/s; the uniform 16-quanta choice is a deliberate simplification for the bench. 33.3 and 83.3 kbit/s are left out on purpose, to test the "rate not in the table" case.)

The table is checked by host unit tests (`tests/test_bit_timing.c`: exact rate from the clock, sample point 75 to 90 %, bxCAN register limits and SJW <= BS2, sorted without duplicates, lookups, known bench values). Build and run them with any host gcc, from the repo root:

```
gcc -std=c11 -Wall -Wextra -Werror -ICore/Inc tests/test_bit_timing.c Core/Src/bit_timing.c -o test_bit_timing
./test_bit_timing
```

State machine:

```
IDLE -> LOAD_RATE(i) -> LISTEN(timeout) --valid frame, no error--> LOCKED
                            |  error flags / timeout
                            v
                       next rate (wrap around) ; no rate works -> NO_TRAFFIC
```

Decision rules to be fixed during implementation and documented with measurements:
- what counts as "valid": at least N consecutive frames received with no stuff/CRC/form error,
- the listen timeout per rate (at least a few frame times at the slowest candidate),
- re-validation while locked: if errors reappear, return to scanning,
- an explicit `NO_TRAFFIC` state, because detection needs at least one good frame on the bus.
- re-initialize the controller before trying each candidate rate: the receive error counter only decreases on valid frames, so at a wrong rate it stays high (measured: REC = 255 at 250 kbit/s on a 500 kbit/s bus) and would count against the next candidate.

Optional refinement (**planned**): measure the shortest dominant pulse with a timer input capture to narrow the candidate list before scanning.

## 6. Data path and timing budget

- Worst case classic CAN: 111 bits per 8-byte frame without stuffing (up to about 135 with stuffing).
- At 1 Mbit/s that is about 9000 frames/s at full load, one frame every 111 µs; at 500 kbit/s about 4500 frames/s.
- Host link bandwidth must be checked against this. UART through the ST-Link may become the bottleneck at high load; USB CDC is the planned fix.

## 7. Validation plan (**planned**)

| Check | Method |
|---|---|
| Bit timing correct | Compute on paper, then check that the Pi (`candump`) decodes the analyzer's frames at the same rate with no error frames; bit width on the TX/RX pins with a logic analyzer (PulseView) or a timer input capture when available |
| Auto-baud works | Traffic generator (`cangen` on the Pi) at each candidate rate; record detection result and detection time |
| Bad cases | Empty bus, corrupted frames, non-standard rate, a single transmitter |
| No frame loss | Saturated bus, compare received count against transmitted count, report the drop counter |
| Reference comparison | Same traffic seen by `candump` on the Pi (the MCP2515 may drop frames near full load at 1 Mbit/s, so the analyzer's own counters are the reference for loss tests) |

## 8. Roadmap

1. CAN fundamentals (done)
2. Bench wiring and bus check, second node Raspberry Pi 5 + CAN HAT (done)
3. Receive at a known bit rate (loopback, bus, silent mode) (done)
4. Bit-timing calculation and verification (done)
5. Auto-baud (done)
6. Reliable capture: no loss at the Pi's maximum rate, every loss counted (done)
7. PC interface: text protocol at 2 Mbaud (done; dashboard is project C)
8. Extension: STM32G4 with CAN-FD (two bit rates) and a KiCad board

## 9. Planned repository layout

```
docs/            this document, measurements, wiring notes
(repo root)       STM32CubeIDE project (analyzer): Core/, Drivers/, can-analyzer.ioc
tools/pi/        traffic generator scripts (SocketCAN)
tools/           host-side scripts
```

## References

- U. Koppe, "Automatic Baudrate Detection in CANopen Networks", iCC 2003, CAN in Automation (MicroControl GmbH & Co. KG).
- ST, RM0351 reference manual (bxCAN chapter).
- Texas Instruments, SN65HVD230 datasheet.
