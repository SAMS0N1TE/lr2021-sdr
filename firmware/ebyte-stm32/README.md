# Ebyte STM32 RAM diagnostics

This receive-only bench uses the carrier's STM32F103C8 and the
project's LR2021 SPI and checked capture code. It is linked at
0x20000800 in SRAM. An STM32 reset or power cycle returns to the
factory firmware. The loader commands below write SRAM.

## Build and load

Build with a full Arm GNU Cortex-M toolchain and the CMSIS headers from
Ebyte's LR2021 demo ZIP. Run from this directory.

```sh
python build.py --demo /path/to/E80_DEMO\(2021\).zip
```

Keep the Ebyte USB connected for power and serial. Connect SWD to Ebyte
debug pads labeled C (SWCLK), D (SWDIO) and G (GND). This four-pin header is
J1 on the LR2021 schematic and item 10 in the evaluation kit manual.
The manual also uses J1 for a side GPIO header. The debug pad V is the carrier's
3.3 V rail. For an ESP-Prog-2 running CMSIS-DAP SWD firmware, use its JTAG
header pin 4 (TCK) for SWCLK, pin 2 (TMS) for SWDIO and pin 3 for GND.
Power each board from its own USB connection. Leave both power pins
disconnected. [ESP-Prog-2 pinout](https://docs.espressif.com/projects/esp-dev-kits/en/latest/other/esp-prog-2/user_guide.html#jtag-interface)

The carrier RST button asserts STM32 NRST. The LR2021 NRESET on the radio
header is a separate line. ESP USB Bridge's CMSIS-DAP nRESET output is
a no-op, so OpenOCD's hardware connect-under-reset setting cannot drive
the carrier reset through this adapter. Hold the carrier RST button during
connection attempts if testing the debug port before factory firmware runs.

The ESP USB Bridge firmware supports SWD with the CMSIS-DAP USB-bulk
backend. The stock Launchpad build selects JTAG. A build for ESP-Prog-2
can select SWD by adding `sdkconfig.swd.defaults` to the ESP-Prog-2
defaults. [Espressif firmware](https://github.com/espressif/esp-usb-bridge#swd-bridge)

```sh
openocd -f interface/cmsis-dap.cfg -c "cmsis-dap backend usb_bulk" -f target/stm32f1x.cfg -c "reset_config none; adapter speed 500; init; reset halt; load_image build/ebyte-bench.bin 0x20000800 bin; verify_image build/ebyte-bench.bin 0x20000800 bin; resume 0x20000808; shutdown"
```

OpenOCD 0.11 spells the backend command `cmsis_dap_backend usb_bulk`.
Use the matching adapter configuration if you have an ST-Link. The tool
waits for the RAM firmware beacon before writing to the serial port.

## Run the measurements

Install pyserial for serial I/O and NumPy for tone analysis. Pass the
carrier's CH340 port with `--port` (a COM port on Windows, for example
`/dev/ttyUSB0` on Linux). The STM32 SPI clock defaults to 8 MHz.

```sh
python bench.py --port PORT identity
python bench.py --port PORT --log probe.jsonl probe
python bench.py --port PORT --path hf --log probe-hf.jsonl probe 1300000000 1480000000 2440000000
python bench.py --port PORT --spi 16 --log bench.jsonl bench 155000000 --ms 60000
python bench.py --port PORT --spi 16 --rate 250000 --log bench.jsonl bench 915000000 --ms 60000
python bench.py --port PORT --spi 16 --log tones.jsonl tone 915000000 captures/915-source-on
python bench.py --port PORT --spi 16 --log tones.jsonl tone 915000000 captures/915-source-off
```

- Identity reports the ROM and errors. The project permits raw receive only on ROM 1.24.
- Probe exercises receive tuning from 80 MHz to 2.8 GHz and reports radio
  flags, selected path, and instant RSSI. Use a known source and I/Q for
  evidence of usable reception. The I/Q modes use the repository's current
  100 MHz to 2.740 GHz limits.
- Tone captures IQ16LE with the LO on either side of a known signal. For
  evidence of reception, look for a peak that moves by the full LO change
  and drops with the source off. The reported dB above median is relative.
- Bench runs the checked FIFO loop for up to 60 seconds with a counting
  sink. Compare validated pairs/s with the target rate and check FIFO loss
  bits 0x30, maximum service gap, and recovery errors. Repeat at 8 and
  16 MHz to assess margin. The test bypasses UART during acquisition.
- Window buffers one checked I/Q snapshot before dumping it over UART.
  This mode supports up to 7 ms at 125 ksample/s and 3 ms at
  250 ksample/s. Its captures support tone checks. Live P25 decoding would
  require continuous samples or an on-MCU demodulator.
