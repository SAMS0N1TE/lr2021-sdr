# Ebyte E80-900M2212S (LR2021) evaluation kit

The E80-900MBL-02 carrier holds the LR2021 module, an STM32F103C8T6, a
CH340X USB-to-UART bridge and a 3.3 V rail. The stock USB port reaches the
STM32 UART through the CH340X. The vendor demo is a LoRa packet application
at 115200 baud, 8N1.

With the STM32 held in reset, an ESP32-P4 drives the radio over the J2
header and runs the full capture firmware. Two kits on one ESP32-P4-NANO
give a two-radio receiver and transmitter; see
[Two kits on one P4-NANO](#two-kits-on-one-p4-nano) and the
[dual-radio research](../research/dual-lr/README.md).

Test results for the kit (receive streaming, transmit accuracy, RSSI against
a second LR2021 board, noise floor, tuning range, kit-to-kit links):
[E80 test report (PDF)](ebyte-e80-test-results.pdf).

## Reference files

- [Carrier schematic](https://www.ebyte.com/Uploadfiles/Files/2026-4-3/202643163236203.pdf)
- [Module pinout and manual](https://www.ebyte.com/product/2922.html)
- [Ebyte downloads](https://www.ebyte.com/datadown/SPISOC-E80.html) include the
  LR2021 demo, PCB footprint and 3D model. The demo archive includes the
  STM32CubeMX project, LR20xx driver sources and an E80.hex image.
- [Semtech LR2021 documentation](https://www.semtech.com/products/wireless-rf/lora-plus/lr2021)

The E80-xxxMBL-01 documentation and demo are for the LR1121 kit. The
archive named 20241217104127777.zip contains an LR11xx HAL and an E80.hex
with the same filename as the LR2021 demo image. Use the LR2021 archive
for this carrier.

## Direct SPI with the stock MCU held in reset

J2 is the central 2x8 header. The schematic shows the J2 radio signals
connected directly to the STM32 and radio on shared nets. With the board
unpowered, confirm J2 pin numbering and continuity on your PCB revision.
The carrier RST button pulls STM32 NRST low. Hold that net low for the
whole external SPI session so the STM32 releases its GPIOs. Check that
the radio rail stays at 3.3 V and verify signal release before the external
host drives the bus. Keep J4 bridged if it is the fitted module power link.
Use a common ground and one power source. J1 pin 3 or the side header grounds
can provide the ground reference.

| Signal | J2 | Module pad | Stock STM32 |
| --- | ---: | ---: | --- |
| LR2021 NRESET | 3 | 21 | PB0 |
| BUSY | 5 | 7 | PA3 |
| MISO | 7 | 3 | PA6 |
| DIO8 (vendor demo IRQ, optional with polling) | 8 | 23 | PB2 |
| MOSI | 9 | 4 | PA7 |
| SCK | 11 | 5 | PA5 |
| NSS | 13 | 6 | PA4 |

STM32 NRST and LR2021 NRESET are distinct nets. J2 pin 3 goes to
the radio. J1 is the SWD header and provides SWCLK, SWDIO, ground and
3.3 V on schematic pins 1-4 respectively.

### Waveshare ESP32-P4-NANO wiring

Use the [Ebyte board profile](../firmware/esp32p4/sdkconfig.defaults.ebyte-e80)
with a P4 build for the host's chip revision:

```sh
cd firmware/esp32p4
idf.py -B build/ebyte -DSDKCONFIG=build/ebyte/sdkconfig \
  -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.ebyte-e80" build
```

The kit manual counts the power jumper as row 1 of J2. The six radio
signals below are all in the manual's J2-1 column. Identify that column
before connecting a host output. In row 7, for example, J2-1 is SCK and
J2-2 is MCU_TXD.

| Manual J2-1 row, counting from the power jumper | Radio signal | P4-NANO GPIO |
| ---: | --- | ---: |
| 3 | LR2021 NRESET | 23 |
| 4 | BUSY | 5 |
| 5 | MISO | 4 |
| 6 | MOSI | 22 |
| 7 | SCK | 21 |
| 8 | NSS | 20 |

Connect the P4 ground to Ebyte G, keep each board on its own USB supply,
and leave the power jumper in place. Hold the Ebyte STM32 in reset (the RST
button, or its NRST tied to ground) whenever the host drives J2.

At boot the firmware checks each radio wire with the P4's pull-up and
pull-down before the SPI driver takes the pins, then reads GetVersion with a
slow bit-banged frame. `wiring` reboots into that test, and `gpioscan` lists
free GPIOs that something outside the P4 drives. If initialization fails,
run `radio-retry 1000000`. It prints the raw GetVersion frames and attempts
setup again at 1 MHz. The reply includes two status bytes followed by the
two ROM version bytes. Run `check 1500` after a successful setup to check
FIFO servicing.

The module manual specifies a 32 MHz TCXO. Ebyte's demo configures
2.2 V and 64000 ticks. It selects the LR2021 LF or HF receive path
according to the band and does not program a DIO RF switch table.

On a Linux SPI host, use the existing [local SoapySDR backend](host-sdr.md#local-linux-backend).
For example, with BUSY on GPIO 24 and radio reset on GPIO 25:

```sh
SoapySDRUtil --probe="driver=lr2021,spidev=/dev/spidev0.0,gpiochip=gpiochip0,reset=25,busy=24,tcxo=2.2,tcxo_ticks=64000"
```

### Two kits on one P4-NANO

Radio A stays on SPI2 with the pins above. Radio B uses SPI3 and its own
pins, so the two radios share nothing and can stream at the same time from
different cores.

| Radio B signal | P4-NANO GPIO |
| --- | ---: |
| LR2021 NRESET | 1 |
| BUSY | 48 |
| MISO | 6 |
| MOSI | 3 |
| SCK | 32 |
| NSS | 47 |

```sh
cd firmware/esp32p4
idf.py -B build/ebyte-dual -DSDKCONFIG=build/ebyte-dual/sdkconfig \
  -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.ebyte-e80;sdkconfig.defaults.ebyte-dual" build
```

- Tie each carrier's STM32 NRST to ground for the whole session.
- GPIO 39..48 sit in the P4 pad domain fed by internal LDO 4, which is off
  by default. The firmware turns it on at 3.3 V when a radio pin falls in
  that range. Without it, radio B does not answer.
- GPIO 26/27 are USB and are refused.
- `radio` shows both radios; `radio a|b` selects the one every other
  command uses. `board` edits the selected radio's profile, saved
  separately for A and B.
- `dualcheck 3000` runs a checked FIFO capture on both radios at once and
  passes at 125000 pairs/s on each.

## RF connectors

The schematic routes module pad 12 to the Sub-G SMA and pad 15 to the
2.4G SMA through separate matching footprints. With USB at the top, Sub-G
is left and 2.4G is right. The module manual lists the IPEX-1 jacks and
castellated antenna pads as alternative connections for each band. Leave
the IPEX jacks empty while using the carrier SMAs. Confirm the fitted
matching parts and measure response before assuming either connector
performs outside its intended band. The E80-900 modules are matched for
the 900 MHz band.

## Native STM32 port

The [RAM diagnostic](../firmware/ebyte-stm32/README.md) uses the onboard
STM32 and the CH340 serial port to read radio status, collect short checked
I/Q windows and benchmark sustained FIFO servicing. Load it over SWD and
reset the board to return to the stock firmware.

The vendor project uses a 72 MHz APB2 clock. Its checked-in source sets
SPI1 to divide by 8 (9 MHz), while E80.ioc specifies divide by 4 (18 MHz).
Measure SCK to establish the rate of the installed firmware. Its
STM32 UART and packet firmware can serve as a reference for the
[portable capture HAL](porting.md). For a native port, first confirm the
serial transport budget and keep raw FIFO servicing independent of UART
backpressure. Retain a copy of the original flash if readable before
testing replacement firmware.

## Stock UART tuning and capture limits

The stock UART echoes the six-byte vendor frequency command at VHF, 100,
850, 915 and 2740 MHz. The source echoes the request regardless of the
radio command status and does not switch the RX input in this handler.
An echo verifies UART command handling only, not PLL lock, input selection
or reception.

The stock demo forwards LoRa packets. It exposes no raw I/Q stream.
At 115200 baud, 8N1 allows at most 11520 payload bytes/s before framing.
The repository's measured P25 receive path uses 125000 complex samples/s
at four bytes per sample, or 500000 bytes/s. Sending that stream over
UART requires at least 5 Mbaud before framing. A native STM32 port would
need a faster transport or on-device reduction, such as demodulating to
symbols. Its FIFO servicing and DSP budget still need measurement.

For a receive sweep on a new kit, record radio identity and ROM, then
verify a known tone at 915 MHz on LF and a quiet 2.4 GHz test frequency on
HF. Extend to VHF, the 96-106 MHz edge, and the 2740-2760 MHz edge. For each
point record LO settings, RX path, clock and calibration status, FIFO loss,
tone SNR with the source on and off, and whether the tone moves with an LO
offset. Use a band-appropriate antenna or a known-level conducted source.
The [prior range measurements](../research/rx-range-and-gain/README.md)
used a LilyGO carrier and establish a comparison baseline.
