# Use the LR2021 in HDSDR

[Guides](README.md) / HDSDR

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="media/tbeam-1w2-line-dark.png">
  <img src="media/tbeam-1w2-line.png" width="480" alt="LilyGO T-Beam 1W2, front and back">
</picture>

A LilyGO T-Beam 1W2 on a Windows PC, picked as the receiver in
[HDSDR](https://www.hdsdr.de/): waterfall, AM, FM, SSB and recording, from
100 MHz to 2.14 GHz. No SoapySDR, no server to run. Receive only.

```mermaid
flowchart LR
    HDSDR --> ExtIO[ExtIO_LR2021.dll]
    ExtIO -->|USB| FW[T-Beam 1W2 bridge firmware]
    FW --> Chip[LR2021]
```

## Three steps

1. **Flash the board.** Download
   [`lr2021-sdr-tbeam1w2-full.bin`](https://github.com/SAMS0N1TE/lr2021-sdr/releases/download/v0.4.0/lr2021-sdr-tbeam1w2-full.bin)
   and write it at `0x0` from the browser with
   [esptool-js](https://espressif.github.io/esptool-js/) (Connect, add the file
   at `0x0`, Program). Details and the esptool command:
   [firmware README](../firmware/esp32s3-tbeam1w2/README.md).
2. **Add the driver to HDSDR.** Download
   [`ExtIO_LR2021.dll`](https://github.com/SAMS0N1TE/lr2021-sdr/releases/download/v0.4.0/ExtIO_LR2021.dll)
   and copy it next to `HDSDR.exe`, usually `C:\Program Files (x86)\HDSDR`
   (Windows asks for administrator rights there).
3. **Start HDSDR** with the board plugged in. If HDSDR finds more than one
   ExtIO DLL, it asks which to use: pick **ExtIO_LR2021**. Press **Start**.

The driver finds the board by its USB ID, so there is no COM port to set.

## Settings in HDSDR

| Control | What it does |
| --- | --- |
| Sample rate (**Bandwidth**, F6) | 250000 or 125000 samples/s |
| **RF** gain button / MGC | levels 1 to 20: 1 to 13 are the chip's gain steps, 14 to 20 add its boost stage at step 13. Default 13 |
| **AGC** list | *Chip AGC* hands gain to the LR2021; *Manual* goes back to the level |
| LO | 100 MHz to 2.14 GHz |

Tips:

- **Keep the signal near the middle.** The chip's filter rolls off toward
  both edges of the 250 kHz window.
- **A noisy-looking waterfall is the display.** Lower the two sliders beside
  *Waterfall* until the noise floor is dark, and raise the spectrum's **Avg**
  to 8 or more. What matters is how far a signal rises over the floor in the
  spectrum.
- **Weak signals:** try levels 13 to 18 and watch the signal-to-floor gap, not
  the brightness.
- **Retuning** restarts the stream, so a short band of noise across the
  waterfall at each retune is expected.

## More than one board, or another bridge

To name the device yourself, put `ExtIO_LR2021.ini` next to the DLL:

```ini
[LR2021]
device=serial=COM5,format=cs12
```

`device` takes the same `key=value` list as the
[host client](host-sdr.md#find-and-open-a-device), so `host=192.168.4.1`
reaches an ESP32-P4 bridge over Wi-Fi. Only the T-Beam 1W2 on USB has been run
with HDSDR so far.

## If something goes wrong

- **HDSDR says no LR2021 bridge was found:** the board is not plugged in, is
  still running other firmware, or another program (a serial terminal,
  `lr2021_tcp`) holds its port.
- **Every open and retune is logged** to `%TEMP%\ExtIO_LR2021.log`.
- **Other programs:** the same board works with SDR++, SDR# and other rtl_tcp
  clients through [`lr2021_tcp`](rtl-tcp.md):
  `lr2021_tcp -d serial=COM5,format=cs12`, then RTL-TCP at `127.0.0.1:1234`,
  sample rate 250000. rtl_tcp carries 8-bit samples, so the ExtIO keeps more
  dynamic range.

## Build the driver

Visual Studio 2019 or later with C++ (x86): run `extio\build.bat`.
`extio\build.bat test` also builds `test_extio.exe`, which loads the DLL the
way HDSDR does (settings first, then InitHW, OpenHW, StartHW) and checks the
stream, retuning, sample rate and gain against a connected board. See
[extio/README.md](../extio/README.md).
