# UAT 978 in the LR2021's GFSK packet engine

[Two LR2021s](README.md) / UAT 978

Console command: `uat [1..600 s] [down|up] [a|b] [g0..g7] [fMHz] [self]`
([uat.c](../../firmware/esp32p4/main/uat.c)).

## Settings that work

- SetPacketType 0x02 (GFSK).
- SetGfskModulationParams: 1041667 bps, no shaping, RX filter code 8
  (1538 kHz), deviation 312500 Hz.
- SetGfskPacketParams: 8-bit preamble on TX, preamble detector off, fixed
  length (48 downlink, 552 uplink), no CRC, no whitening.
- SetGfskSyncword with a **36-bit** length: the word right-aligned in the 8
  sync bytes, last byte `0x80 | 36`. Downlink 0xEACDDA4E2, uplink 0x153225B1D.
  The chip matches all 36 bits, so the FIFO starts on the first data bit.
- SetRx 0xFFFFFF. Poll the RX FIFO level and drain while receiving (a
  552-byte uplink does not fit one 255-byte read). RX_DONE (IRQ bit 18) closes
  the frame; then ClearIrq, ClearRxFifo and SetRx again.
- Packet loops use raw frames that only wait for BUSY
  ([rawlr.h](../../firmware/esp32p4/main/rawlr.h)). The library's status
  check refuses any reply taken in RX or TX or with an IRQ pending, which is
  the normal state of a packet session.

## Radio-to-radio self test

Radio A sends long downlink frames (RS(48,34), GF(256) polynomial 0x187,
first root alpha^120) at 915 MHz every 100 ms. Radio B receives at 915 MHz.

| Frames sent | RS-clean | RSSI at sync | sync_ok | sync_fail | Length errors |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 97 | 97 | -39 dBm | 97 | 0 | 0 |

## Noise floor across the band

GetRssiInst, filter code 8, boost 7, indoors, 915 MHz whip, averaged.

| MHz | Radio B dBm | Radio A dBm |
| ---: | ---: | ---: |
| 433 | -114.6 | |
| 868 | -101.0 | |
| 915 | -83 | |
| 940 | -95.8 | |
| 960 | -89.2 | |
| 970 | -97.4 | |
| 978 | **-85.4** | **-101.7** |
| 985 | -98.7 | |
| 1000 | -88.7 | |
| 1030 | -103.0 | |
| 1090 | -111.1 | -111.3 |

Board B sits 16 dB noisier than board A at 978 MHz while the two match at
1090 MHz. That is self-noise on board B, with bumps at 915, 960, 978 and
1000 MHz (1000 MHz is the 5th harmonic of the 200 MHz PSRAM clock). Give 978
to the quieter board.

## Limits

- No UAT frames were received over the air in 90-150 s windows indoors with
  no ground station in view. Not conclusive.
- `self` transmits in the ISM band only and is refused at 978 MHz.
