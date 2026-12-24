# LilyGO T-Beam 1W2 (LR2021)

[Research index](../../docs/research.md) / T-Beam 1W2

First look at the LilyGO T-Beam 1W2: an ESP32-S3 board with an LR2021 module,
a 1 W sub-GHz PA and a 2.4 GHz PA+LNA. All results come from one board, USB
powered (no battery pack), stock 868/915 antenna on the sub-GHz SMA, indoors. Signal levels are relative. Nothing here is a
calibrated sensitivity figure.

Firmware: the console capture firmware from
[`firmware/esp32p4`](../../firmware/esp32p4), compiled for the ESP32-S3. For a
radio on a PC, use the [bridge firmware](../../firmware/esp32s3-tbeam1w2/README.md),
which reaches 250 ksample/s with a two-speed bus.

## Summary

| Question | Result |
| --- | --- |
| Radio | LR2021, ROM 1.24, TCXO 3.0 V, `errors=0000` |
| Tunes | **104 to 2750 MHz** with the ROM's own tuning. 103 MHz and 2756 MHz are refused. [Down to 84 MHz](../below-100mhz/README.md) with the frequency word written by hand |
| I/Q FIFO capture | 125 ksample/s, 10 of 10 three-second checks PASS at 155, 915 and 2440 MHz, no loss, service gap about 100 us |
| Radio SPI clock | **16 MHz** stable. 20 MHz fails some 3 s checks, 26.67 MHz fails, and both then wedge the radio until a reboot |
| On-chip programs (lr2021-re PRAM) | Load and verify (781 words). `pram sweep` runs; chip waterfall streams over USB |
| Sub-GHz receive floor | Flat, about -117 to -121 dBm (chip RSSI) from 104 MHz to 1.5 GHz |
| 2.4 GHz receive | LNA path works: 2.4 GHz Wi-Fi raises the floor about 20 dB |
| SD card | 64 GB exFAT card mounts; 1.3 MB/s write, 0.7 MB/s read on the shared bus |
| GNSS | Quectel L76K answers at 9600 baud, `ANTENNA OK`, no fix indoors |
| Transmit | **Not tested** (no receiver or dummy load on the bench) |

## Board

| Part | What |
| --- | --- |
| SoC | ESP32-S3, QFN56 rev 0.2, 16 MB quad flash, 8 MB PSRAM |
| USB | One USB-C on the S3's own USB Serial/JTAG. No USB-UART bridge |
| Radio module | XY16E3A: LR2021 + TCXO, sub-GHz PA (HM06S006P) through an SP2T, 2.4 GHz CB5337 PA+LNA |
| Sub-GHz receive path | Antenna, LPF, SP2T, match, RFI_LF. **No LNA and no band-pass filter** |
| 2.4 GHz receive path | Antenna, LPF, MLPF, CB5337 LNA (+15 dB, max input +5 dBm), RFI_HF |
| Power | 7.4 V 2S pack (NP-F sled) or USB-C 3.9..6 V. No charger. Pack must deliver 2 A |
| Other | SH1106 OLED (I2C 0x3C), L76K GNSS, microSD, NTC by the PA, fan header, two keys, LED |

### Pins

| Signal | GPIO |
| --- | --- |
| SPI SCK / MOSI / MISO | 13 / 11 / 12 (radio and SD share the bus) |
| Radio NSS / RESET / BUSY | 15 / 3 / 38 |
| Radio DIO10 (IRQ) / DIO11 | 1 / 21 (DIO11 is a radio output: leave GPIO21 an input) |
| Radio power enable | 40, high = module and PA supply on |
| SD CS | 10, no pull-up: hold high |
| GNSS RX / TX / PPS / wake | 5 / 6 / 7 / 16 |
| Battery ADC / NTC ADC | 4 (VBAT / 3) / 14 |
| Keys / LED / fan | 0 and 17 / 18 / 41 |
| I2C SDA / SCL | 8 / 9 |

### RF switch

| Mode | DIO6 | DIO7 | DIO8 |
| --- | --- | --- | --- |
| Sub-GHz RX | 0 | 0 | 0 |
| Sub-GHz TX | 0 | 0 | 1 |
| 2.4 GHz RX | 1 | 0 | 0 |
| 2.4 GHz TX | 0 | 1 | 0 |

Unlike the T-Display-P4 table, DIO8 must stay low in sub-GHz
receive: high points the antenna at the PA output.

Limits from LilyGO: sub-GHz chip power up to +22 dBm (about +30 dBm at the
antenna); **2.4 GHz chip power must not exceed +8 dBm** or the PA is damaged.
Connect an antenna before any transmit.

## Tuning range

`tune` at 1 MHz steps near each edge (`data/tune_edges.jsonl`): 104.03 MHz
tunes and captures, 103.03 MHz and lower return -4. 2750.03 MHz tunes and
captures, 2756.03 MHz and higher return -4.

## Receive floor

`pram sweep` (on-chip RSSI, 2 MHz steps to 1.5 GHz, 4 MHz above):

| Band | Median | Max |
| --- | --- | --- |
| 104-137 MHz | -117.5 | -111.0 |
| 137-174 MHz | -118.5 | -100.0 |
| 174-300 MHz | -119.5 | -86.0 |
| 300-520 MHz | -118.5 | -103.5 |
| 520-800 MHz | -116.5 | -105.5 |
| 800-870 MHz | -113.0 | -87.5 |
| 870-960 MHz | -118.5 | -115.0 |
| 960-1500 MHz | -121.0 | -106.5 |
| 1500-2000 MHz | -111.5 | -100.5 |
| 2000-2380 MHz | -106.5 | -83.5 |
| 2380-2500 MHz | -102.2 | -80.0 |
| 2500-2740 MHz | -107.0 | -99.5 |

The sub-GHz path has only a low-pass filter, so VHF and UHF reach the chip
as well as 900 MHz does. The 800-870 MHz peaks are cellular downlink.

## Band survey

20 to 100 ms I/Q captures at 125 ksample/s, tuned 30 kHz above each target
(`data/iq_band_survey.jsonl`, `tools/tb_probe.py`). The S3's 40 MHz crystal
harmonics land at the target (-30 kHz in the capture) 30 to 40 dB over the
floor at 120, 160, 200, 600, 880, 960, 1200, 1440 and 1600 MHz: a free test
tone across the whole range. Spurs that do not move with the target: 400 MHz
(-5 kHz, 47 dB), 700 MHz (-49 kHz, 42 dB), 800 MHz (+20 kHz, 47 dB).

## SPI clock

GPIO13 is not the S3's IOMUX clock pin for SPI2, so the bus goes through the
GPIO matrix.

| Clock | 3 s `check` at 125 ksample/s | `spibench` 256-byte FIFO read |
| --- | --- | --- |
| 16 MHz | PASS 10 of 10 | 156 us (1.64 MB/s) |
| 20 MHz | PASS once, then FAIL -3 | 131 us (1.96 MB/s) |
| 26.67 MHz | FAIL -3; input delay 12..37 ns does not help | 105 us when it works |

After a failure at 20 or 26.67 MHz the radio reads version 1.1 and every
command fails until the S3 is reset. 16 MHz is the default. It carries
125 ksample/s (0.5 MB/s) with room to spare; 250 ksample/s would need about
1 MB/s and needs the two-speed bus: commands at 16 MHz, FIFO sessions at
26.67 MHz once the TCXO runs.

## SD card on the radio bus

The SD card shares SPI2 with the radio. `sd` mounts it through the SPI driver
between captures. The test card (SD64G, 59638 MB) is exFAT (MBR type 0x07);
IDF 5.5 ships exFAT off, so the test build turned it on. 2 MiB write 1306 KB/s, read 713 KB/s,
no bad data. FIFO checks before and after the SD test both PASS.

Recording 125 ksample/s I/Q (0.5 MB/s) to the card is within the write rate,
but the radio and card cannot use the bus at the same time: buffer in PSRAM
(8 MB, about 16 s) and write between FIFO reads, or record in bursts.

## Chip waterfall

`wfrun 8 100` at 915 MHz: 100 frames of 256 bins over USB Serial/JTAG. Chip
time per frame about 27.8 ms, so about 36 frames/s. The S3's USB console
needed binary writes split into 128-byte pieces (its driver's TX ring is
256 bytes and refuses a larger write whole).

## Not done

- Transmit, at any power. Needs a receiver and an antenna or dummy load.
- Head-to-head against the T-Display-P4 LR2021 with the same antenna.
- Fixed-gain sensitivity (everything above ran on the chip's AGC).
- Wi-Fi TCP bridge.
- GNSS fix and PPS (indoors, no fix).
