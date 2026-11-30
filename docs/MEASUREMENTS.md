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

## Pending

- B2b: Raspberry Pi + CAN HAT at 500 kbit/s, `candump can0` should show the frames with the counter, LEC=none and TEC falling on the Nucleo. This checks the bit timing on the real bus. (Pi not yet available.)
- B3: silent mode on a bus with traffic.
