# ExtIO_LR2021

HDSDR driver (ExtIO DLL, 32-bit) for an LR2021 behind the bridge firmware.
How to install and use it: [docs/hdsdr.md](../docs/hdsdr.md).

| File | |
| --- | --- |
| `extio_lr2021.c` | the driver, on the host client (`include/lr2021_host.h`) |
| `ExtIO_LR2021.def` | export names |
| `build.bat` | Visual Studio x86 build; `build.bat test` adds `test_extio.exe` |
| `test_extio.c` | loads the DLL in HDSDR's call order and checks stream, retune, rate and gain on a connected board |

It delivers 16-bit I/Q (`exthwUSBdata16`) in blocks of 2048 pairs at 125000 or
250000 samples/s. Without `ExtIO_LR2021.ini`, it opens the first USB serial
port with ID 303A:1001 or 303A:4001 with `format=cs12`. Gain: MGC levels 1 to
20 and a chip AGC entry. HDSDR saves the sample rate, level and AGC choice.
Every export takes NULL pointers and out-of-range indexes: HDSDR calls
`ExtIoSetSetting(-1, NULL)` before `InitHW` when it has no saved settings.
