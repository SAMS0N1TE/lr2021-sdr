# ExtIO_LR2021 for HDSDR

`ExtIO_LR2021.dll` lets HDSDR (and other 32-bit ExtIO hosts) receive with an
LR2021 behind the bridge firmware, through the host client. It delivers 16-bit
I/Q at 125000 or 250000 samples/s. Receive only.

Build with Visual Studio 2022 (x86): `build.bat`. `test_extio.c` (`build_test.bat`)
loads the DLL the way HDSDR does and checks the stream, retune, rate and gain.

Install: copy `ExtIO_LR2021.dll` next to `HDSDR.exe`. With several ExtIO DLLs
there, HDSDR asks which one to use at start.

Device: the first USB serial port with ID 303A:1001 or 303A:4001, with
`format=cs12` (ESP32-S3 USB Serial/JTAG carries 250000 pairs/s only in 12-bit
packing). To name one, put `ExtIO_LR2021.ini` next to the DLL:

```ini
[LR2021]
device=serial=COM5,format=cs12
```

Gain: MGC levels 1 to 20 (1 to 13 are the gain steps, 14 to 20 are step 13
with boost 1 to 7; default 13), or Chip AGC in the AGC list. A log goes to
`%TEMP%\ExtIO_LR2021.log`.
