# Two LR2021s on one host

[Research index](../../docs/research.md) / Two LR2021s on one host

Two Ebyte E80-900MBL-02 kits (LR2021 ROM 1.24, 32 MHz TCXO) on one Waveshare
ESP32-P4-NANO: radio A on SPI2, radio B on SPI3, nothing shared. Wiring and
build: [Ebyte E80 kit](../../docs/ebyte-e80.md#two-kits-on-one-p4-nano).

Unless a report says otherwise, the two radios sit a few cm apart on 915 MHz
whips (2.4 GHz antennas for the HF tests) and transmit at -9 dBm in the
902-928 MHz ISM band.

| Topic | Report | Console command |
| --- | --- | --- |
| UAT 978 in the chip's GFSK packet engine | [UAT_GFSK](UAT_GFSK.md) | `uat` |
| Live linear transponder: A receives, B re-sends | [TRANSPONDER](TRANSPONDER.md) | `xpond` |
| LTE cell search and a two-radio cell watch | [CELL](CELL.md) | `cell`, `cellscan`, `cellwatch` |
| Classic Bluetooth LAP search on the raw bitstream | [BT_CLASSIC](BT_CLASSIC.md) | `btraw`, `btself`, `bthunt` |
| DECT 6.0 base scanning | [DECT](DECT.md) | |
| Burst capture, classing and replay | [URH](URH.md) | |
| FLRC links between the two radios | [FLRC](FLRC.md) | |
| Hardware event timestamps on one host clock | [TIMESTAMPS](TIMESTAMPS.md) | |
| Round-trip time-of-flight ranging | [RANGING](RANGING.md) | |
| Analog NFM and AFSK APRS by synthesizer writes | [ANALOG_FM](ANALOG_FM.md) | |
| Transmit frequency over the receive-side crystal value | [TX_OFFSET](TX_OFFSET.md) | |
| Samples lost at an on-chip RX FIFO buffer switch | [FIFO_SWITCH](FIFO_SWITCH.md) | |

The console commands are in [firmware/esp32p4](../../firmware/esp32p4) and
need the two-radio build. The other reports were measured with host code that
is not part of this repository; each one lists the radio commands it used.
