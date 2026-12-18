# T-Beam 1W2 bridge firmware (ESP32-S3)

Turns a LilyGO T-Beam 1W2 into an SDR for a computer: the firmware serves the
[bridge protocol](../../docs/bridge-protocol.md) on the board's USB-C port, so
[HDSDR](../../docs/hdsdr.md), [rtl_tcp programs](../../docs/rtl-tcp.md) and the
[host library](../../docs/host-sdr.md) can receive with its LR2021.

**Receive only.** The board's sub-GHz path has a 1 W power amplifier, so this
build has no transmit: it reports no TX capability and refuses TX uploads.

## Flash it

Download `lr2021-sdr-tbeam1w2-full.bin` from the
[latest release](https://github.com/SAMS0N1TE/lr2021-sdr/releases) and write it
at address **0x0**. This replaces the firmware on the board.

**In a browser** (Chrome or Edge): open
[esptool-js](https://espressif.github.io/esptool-js/), click **Connect**, pick
the board's port (*USB JTAG/serial debug unit*), add the file at `0x0`, then
**Program**. If the port does not appear or the connection fails, hold the
board's **BOOT** button while plugging in the USB cable, then try again.

**With esptool:**

```bash
esptool.py --chip esp32s3 write_flash 0x0 lr2021-sdr-tbeam1w2-full.bin
```

Settings saved by the board's previous firmware are left in place. To go back
to another firmware, flash that one the same way.

## Check it

Open the board's serial port at any baud rate and type `hello`:

```text
sdr1w2 0.1.0: LR2021 SDR bridge for the T-Beam 1W2, receive only; radio ready
```

`info` prints the LR2021 ROM version and the radio state. Close the terminal
before starting an SDR program: only one program can hold the port.

## What it does

| | |
| --- | --- |
| Frequency | 100 MHz to 2.74 GHz (the library's range; HDSDR's ExtIO stops at 2.14 GHz) |
| Sample rates | 125,000 and 250,000 samples/s of 16-bit I/Q from source 2 |
| Link | USB Serial/JTAG, the S3's own USB. At 250,000 samples/s use `format=cs12` (12-bit packing): 16-bit packing at that rate loses about 17% of the samples over this USB link. The ExtIO and the examples below set it |
| Gain | steps 1 to 13, boost 1 to 7 at step 13, or the chip AGC |
| Console | `hello`, `info`, `bridge` (the host client sends `bridge` itself) |

Measured on one board (LR2021 ROM 1.24): 250,000 samples/s with 12-bit
packing for 21 s through `lr2021_tcp`, 5,176,800 samples, none lost; a distant
2-FSK sensor at 433.198 MHz seen in every 3 s burst, about 26 dB over the noise
floor.

```bash
lr2021_tcp -d serial=COM5,format=cs12
```

```bash
SoapySDRUtil --probe="driver=lr2021,serial=/dev/ttyACM0,format=cs12"
```

## Build it

ESP-IDF 5.5:

```bash
idf.py -C firmware/esp32s3-tbeam1w2 set-target esp32s3 build merge-bin
python tools/package_firmware.py tbeam1w2
```

`build/merged-binary.bin` is the full image (0x0); the zip in `build/` holds it
with the separate bootloader, partition table and app.

## Hardware notes

- ESP32-S3, 16 MB flash, 8 MB octal PSRAM; LR2021 in the XY16E3A module with a
  3.0 V TCXO.
- Radio pins: SCLK 13, MOSI 11, MISO 12, CS 15, BUSY 38, reset 3. GPIO 40
  powers the radio module and its PA supply; GPIO 10 (the SD card's chip
  select, on the same bus) is held high.
- RF switch: DIO8 high only in sub-GHz transmit, DIO6 in 2.4 GHz receive, DIO7
  in 2.4 GHz transmit. Sub-GHz receive drives none of them.
- Radio SPI at 16 MHz for commands and 26.67 MHz during a stream (GPIO matrix
  pins; 20 MHz and up failed command checks on this board).
