# Meshnology W16 (LR2021)

[Research index](../../docs/research.md) / W16

First look at the Meshnology W16: an LR2021 RF module (W16-LR2021-MOD-V0.1)
on Meshnology's ESP32-S3 board. All results come from one board, USB powered,
indoors. For the measurements on this page there was **no antenna on either
LR2021 socket** (both are I-PEX MHF III; see [antennas](antenna.md)). The later
pages on [odd harmonics](../odd-harmonics/README.md) and
[reception below 100 MHz](../below-100mhz/README.md) used the same board with
antennas on both. Signal levels are relative. Nothing here is a
calibrated sensitivity figure.

Firmware: the console capture firmware from
[`firmware/esp32p4`](../../firmware/esp32p4), compiled for the ESP32-S3 with the
pins below. For a radio on a PC, use the
[W16 build of the bridge firmware](../../firmware/esp32s3-tbeam1w2/README.md#meshnology-w16).

## Summary

| Question | Result |
| --- | --- |
| Radio | LR2021, ROM 1.24, TCXO 1.8 V, `errors=0000`, `clock=tcxo` |
| Tunes | **104.00 to 2758 MHz** with the ROM's own tuning ([below 100 MHz](../below-100mhz/README.md) needs the frequency word written by hand). 103.98 MHz and 2760 MHz are refused; 2758.5 to 2759.5 MHz tune but 1 in 3 captures fails |
| I/Q FIFO capture | 125 ksample/s, 10 of 10 three-second checks PASS at 155, 915 and 2440 MHz, no loss, service gap about 100 us |
| Radio SPI clock | **16 MHz** for commands. 20 MHz streams cleanly but a radio reset at 20 MHz fails; 26.67 MHz fails its end-of-capture recovery; 40 MHz is refused by the SPI driver |
| Two-speed bus (commands 16 MHz, FIFO sessions 26.67 MHz) | 500 ksample/s IQ16 and 1 Msample/s IQ8 (both routes): 5 of 5 three-second checks PASS at 915 and 2440 MHz |
| Recovery after a failed fast clock | `rxrestore` at 16 MHz brings the radio back. No S3 reset needed |
| On-chip programs (lr2021-re PRAM) | Load; `pram sweep` runs (1010 points, 104 MHz to 2.74 GHz) |
| Sub-GHz receive floor | -105 to -118 dBm (chip RSSI) by band; 700 MHz LTE and S3 clock harmonics show through the open socket |
| 2.4 GHz receive floor | About -124 dBm, flat. No LNA on this module; no Wi-Fi visible with the socket open |
| Transmit | Works as a bench sender with antennas on: an unmodulated carrier at 915 and 2440 MHz and FLRC packets at 915 MHz, chip setting -9.5 to +8 dBm. Output power was not measured |

## Board

| Part | What |
| --- | --- |
| SoC | ESP32-S3R8 (QFN56 rev 0.2, 8 MB octal PSRAM in package), 16 MB quad flash |
| USB | One USB-C on the S3's own USB Serial/JTAG (VID 303A, PID 1001). No USB-UART bridge |
| Radio module | W16-LR2021-MOD-V0.1: LR2021, 32 MHz TCXO fed from the chip's VTCXO pin, DC-DC inductor on LXA/LXB |
| RF | Sub-GHz and 2.4 GHz each have their own MHF III socket behind a passive match and an ESD diode. **No RF switch, no LNA, no PA** |
| Module interface | 30-pin board-to-board connector (DF40HC(3.5)-30DS-0.4V) or castellated pads |
| Bus resistors | 220 ohm on NSS, SCK and MOSI; 0 ohm on MISO; 470 ohm on NRESET, BUSY and DIO7/8/9 |
| Power | The module runs from the board's 3.3 V; it has no power switch of its own |
| Other | WS2812 RGB LED, BOOT key |

### Pins

| Signal | GPIO |
| --- | --- |
| SPI SCK / MOSI / MISO | 12 / 10 / 11 |
| Radio NSS / RESET / BUSY | 47 / 39 / 21 |
| Radio DIO7 (IRQ) / DIO8 / DIO9 | 42 / 40 / 41 |
| RGB LED (WS2812) | 48 |
| BOOT key | 0 |

The module's connector pin n mates the S3 board's socket pin 31 - n. That
gives the GPIO numbers above, and they match the pins in Meshnology's Arduino
demos. DIO5, DIO6, DIO10 and DIO11 are not connected. DIO8 and DIO9 are radio
outputs: leave GPIO40 and GPIO41 as inputs.

Firmware for the T-Beam 1W2 drives GPIO40 high and GPIO41 low, against the
radio's DIO8 and DIO9. Do not run it on a W16.

Limits from Meshnology: sub-GHz chip power up to +22 dBm, 2.4 GHz up to
+12 dBm. Connect an antenna to the socket for the band before any transmit.

### Stock firmware

The board shipped with Meshnology's factory test program (W16 Factory Test
v1.3.0): Arduino ESP32 core with RadioLib, carrier and receive tests at 868
MHz, 915 MHz and 2.4 GHz, and a BLE advertiser. It is not Meshtastic or MeshCore.

## Tuning range

`tune` then a 20 ms capture, three times per frequency
(`data/tune_edge_repeat.jsonl`):

| Frequency | Result |
| --- | --- |
| 103.95, 103.98 MHz | `tune` refused (-4) |
| 104.00 to 2758.0 MHz | tune and capture 3 of 3 |
| 2758.5, 2759.0, 2759.5 MHz | tune; captures fail 1 or 2 of 3 (-4) |
| 2760 MHz | `tune` refused (-4) |

The T-Beam 1W2's LR2021 refused 2756 MHz; this one runs about 8 MHz higher.

## SPI clock

MOSI (GPIO10) and MISO (GPIO11) are not the S3's SPI2 IOMUX pins (11 and
13), so the bus goes through the GPIO matrix (`data/spi_clock.jsonl`,
`tools/w16_spi.py`).

| Clock | 3 s `check` at 125 ksample/s | `spibench` 256-byte FIFO read |
| --- | --- | --- |
| 16 MHz | PASS 10 of 10 | 156 us (1.64 MB/s) |
| 20 MHz | PASS 5 of 5 | 131 us (1.96 MB/s) |
| 26.67 MHz | FAIL: all 3 s of data arrive, the recovery after it fails (-2), then the radio reads version 1.1 | 105 us (2.44 MB/s) |
| 40 MHz | refused by the SPI driver | |

Radio reset and restore (`rxrestore` then a 0.5 s check,
`data/restore_clock.jsonl`): 10 of 10 at 16 MHz, fails on the third try at
20 MHz. As on the T-Beam, the LR2021 only follows a fast clock once its TCXO
runs, so commands and recovery stay at 16 MHz.

Two-speed bus, `spiclk 16000000 0 2 26666666` (commands at 16 MHz, FIFO
sessions at 26.67 MHz), `scheck 3000`, five checks per mode:

| Mode | `rxbw` | 915 MHz | 2440 MHz |
| --- | --- | --- | --- |
| 500 ksample/s IQ16 | `rxbw 125000` | PASS 5 of 5, 499954 pairs/s, peak 416 B, gap 204 us | PASS 5 of 5, 499951 to 499954 pairs/s |
| 1 Msample/s IQ8, route 2 code 25 | `rxbw 250000 2 25` | PASS 5 of 5, 999909 pairs/s | PASS 5 of 5, 999901 to 999910 pairs/s |
| 1 Msample/s IQ8, route 1 code 17 | `rxbw 250000 1 17 1000000` | PASS 5 of 5, 999907 pairs/s | PASS 5 of 5, 999904 to 999910 pairs/s |

The first session run in `data/spi_clock.jsonl` carried on after the
26.67 MHz failure without a restore and is marked `void`; the script now
restores at 16 MHz and stops if the radio does not come back.

A 40 MHz session clock is refused at input delays 0, 12 and 25 ns. After any
failure here, `spiclk 16000000` then `rxrestore` brings the radio back; the
T-Beam needed an S3 reset.

## Receive floor

`pram sweep` (on-chip RSSI, 2 MHz steps to 1.5 GHz, 4 MHz above), both
sockets open:

| Band | Median | Max |
| --- | --- | --- |
| 104-137 MHz | -107.5 | -91.0 |
| 137-174 MHz | -113.5 | -103.0 |
| 174-300 MHz | -116.0 | -100.5 |
| 300-520 MHz | -116.5 | -96.0 |
| 520-800 MHz | -116.2 | -89.5 |
| 800-870 MHz | -109.0 | -103.5 |
| 870-960 MHz | -105.0 | -101.5 |
| 960-1500 MHz | -118.5 | -90.5 |
| 1500-2000 MHz | -126.0 | -116.0 |
| 2000-2380 MHz | -125.5 | -113.0 |
| 2380-2500 MHz | -124.2 | -119.5 |
| 2500-2740 MHz | -125.5 | -118.5 |

Against the T-Beam 1W2 (stock antenna on sub-GHz, LNA on 2.4 GHz):

- 2.4 GHz reads about 22 dB lower here. This module has no LNA and the
  socket was open, so no Wi-Fi shows.
- 870-960 MHz reads about 13 dB higher here, flat with no carriers. Not
  explained yet; a matched antenna is the next check.
- The peaks at 720-756 MHz are LTE downlink; 120, 320 and 960 MHz are S3
  40 MHz harmonics.

## Band survey

100 ms I/Q captures at 125 ksample/s, tuned 30 kHz above each target
(`data/iq_band_survey.jsonl`, `../tbeam-1w2/tools/tb_probe.py`). Tones land
on the target (-30 kHz in the capture, within one 15 Hz bin) at every 16 MHz
multiple tried from 1.6 to 2.48 GHz: 1600, 2400, 2432, 2464 and 2480 MHz,
23 to 39 dB over the floor. They do not tell the S3's crystal from the TCXO.
120 MHz shows the same tone pair at -30.1 and -30.7 kHz as the T-Beam.

## Not done

- Output power and harmonics in transmit, and any setting above +8 dBm.
- TCXO voltage margin: only 1.8 V (Meshnology's value) was run.
- Fixed-gain sensitivity (everything above ran on the chip's AGC).
- The 870-960 MHz floor difference against the T-Beam.
- Wi-Fi TCP bridge.
