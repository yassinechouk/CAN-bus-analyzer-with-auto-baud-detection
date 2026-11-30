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

## Pending

- Auto-baud: bit_timing table, state machine (tested on the PC first), then on the bench at each candidate rate.
