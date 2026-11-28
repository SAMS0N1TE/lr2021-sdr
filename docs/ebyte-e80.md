# Ebyte E80-900M2212S (LR2021) evaluation kit

The photographed hardware matches the E80-900MBL-02 layout. The vendor
schematic identifies an STM32F103C8T6, a CH340X USB-to-UART bridge, and a
3.3 V rail. The stock USB port reaches the STM32 UART through the CH340X.
The vendor demo is a LoRa packet application using 115200 baud, 8N1.
The photographed board's CH340 enumerated as COM22 on Windows and opened
at those settings. A brief passive read received no bytes. LR2021-SDR capture on this
carrier is pending a bench test.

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

J2 is the central 2×8 header. The schematic shows the J2 radio signals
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
3.3 V on schematic pins 1–4 respectively.

The module manual specifies a 32 MHz TCXO. Ebyte's demo configures
2.2 V and 64000 ticks. It selects the LR2021 LF or HF receive path
according to the band and does not program a DIO RF switch table.

On a Linux SPI host, use the existing [local SoapySDR backend](host-sdr.md#local-linux-backend).
For example, with BUSY on GPIO 24 and radio reset on GPIO 25:

```sh
SoapySDRUtil --probe="driver=lr2021,spidev=/dev/spidev0.0,gpiochip=gpiochip0,reset=25,busy=24,tcxo=2.2,tcxo_ticks=64000"
```

An ESP32-P4 can also use the existing custom board configuration with the
wired GPIOs, active-low reset, TCXO 2.2 V/64000 ticks and an empty RF switch
table. Start by reading the radio identity and ROM version, then verify
clock startup and capture a finite RX window from a known source. Check
FIFO error counters before attempting continuous capture.

## RF connectors

The schematic routes module pad 12 to the Sub-G SMA and pad 15 to the
2.4G SMA through separate matching footprints. In the photo, Sub-G is
left and 2.4G is right with USB at the top. The module manual lists the
IPEX-1 jacks and castellated antenna pads as alternative connections for
each band. Leave the IPEX jacks empty while using the carrier SMAs.
Confirm the fitted matching parts and measure response before assuming
either connector performs outside its intended band.

## Native STM32 port

The vendor project uses a 72 MHz APB2 clock. Its checked-in source sets
SPI1 to divide by 8 (9 MHz), while E80.ioc specifies divide by 4 (18 MHz).
Measure SCK to establish the rate of the installed firmware. Its
STM32 UART and packet firmware can serve as a reference for the
[portable capture HAL](porting.md). For a native port, first confirm the
serial transport budget and keep raw FIFO servicing independent of UART
backpressure. Retain a copy of the original flash if readable before
testing replacement firmware.

## COM22 tuning and capture limits

On the photographed board, the stock UART echoed the six-byte vendor
frequency command at 915, 154.785, 100, 2740 and 850 MHz, in that order.
The last command returned the requested frequency to the demo's default.
The source echoes the request regardless of the radio command status and
does not switch the RX input in this handler. These results verify UART
command handling only. PLL lock, input selection and RF reception remain
unverified at all five frequencies.

The stock demo forwards LoRa packets. It exposes no raw I/Q stream.
At 115200 baud, 8N1 allows at most 11520 payload bytes/s before framing.
The repository's measured P25 receive path uses 125000 complex samples/s
at four bytes per sample, or 500000 bytes/s. Sending that stream over
UART requires at least 5 Mbaud before framing. A native STM32 port would
need a faster transport or on-device reduction, such as demodulating to
symbols. Its FIFO servicing and DSP budget still need measurement.

Use the external SPI host for the first receive sweep. Record radio
identity and ROM, then verify a known tone at 915 MHz on LF and a quiet
2.4 GHz test frequency on HF. Extend to 154.785 MHz, the 96–106 MHz
edge, and the 2740–2760 MHz edge. For each point record LO settings, RX
path, clock and calibration status, FIFO loss, tone SNR with the source
on and off, and whether the tone moves with an LO offset. Use a
band-appropriate antenna or a known-level conducted source. The
[prior range measurements](../research/rx-range-and-gain/README.md)
used a LilyGO carrier and establish a comparison baseline.

For P25, start with a known Phase 1 C4FM recording or bench source.
Capture at 125 ksample/s and track FIFO loss, service gaps, dropped
blocks and decoded voice frames. Then stress the same path at 250
ksample/s with a tone. The [previous live capture](live-streaming.md)
provides a baseline for the lower rate.
