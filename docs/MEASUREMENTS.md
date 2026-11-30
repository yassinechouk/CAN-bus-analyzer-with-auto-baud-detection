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

## Pending

- B3: silent mode. The Pi sends with `cangen`, the Nucleo only listens (no ACK, never drives the bus) and prints what it receives.
